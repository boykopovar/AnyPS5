#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

alignas(256) constexpr std::array<std::uint32_t, 6> Code{0xd7460000u, 0x04010c04u, 0x7e020280u, 0xe0102000u, 0x80000100u, 0xbf810000u};
constexpr std::uint32_t Untouched = 0xcafebabeu;
using Words = std::array<std::uint32_t, 64>;
alignas(256) std::array<Words, 2> Outputs{};
alignas(256) std::array<std::uint32_t, 4> Predicate{};

void Registers(std::vector<std::uint32_t>& words, std::uint32_t first, std::span<const std::uint32_t> values) {
    words.push_back(0xc0007600u | (static_cast<std::uint32_t>(values.size()) << 16u));
    words.push_back(first);
    words.insert(words.end(), values.begin(), values.end());
}

constexpr std::uint32_t Bool64 = 3;
constexpr std::uint32_t Bool32 = 4;

void SetPredication(std::vector<std::uint32_t>& words, std::uint32_t operation, const void* address, bool executeWhenSet) {
    const auto pointer = reinterpret_cast<std::uintptr_t>(address);
    words.insert(words.end(), {0xc0022000u, (operation << 16u) | (executeWhenSet ? 0x100u : 0u), static_cast<std::uint32_t>(pointer), static_cast<std::uint32_t>(pointer >> 32u)});
}

void ClearPredication(std::vector<std::uint32_t>& words) {
    words.insert(words.end(), {0xc0022000u, 0, 0, 0});
}

void WritePredicate(std::vector<std::uint32_t>& words, std::uint32_t value) {
    const auto pointer = reinterpret_cast<std::uintptr_t>(Predicate.data());
    words.insert(words.end(), {0xc0033700u, 0x00100200u, static_cast<std::uint32_t>(pointer), static_cast<std::uint32_t>(pointer >> 32u), value});
}

void PredicatedFill(std::vector<std::uint32_t>& words, const Words& target) {
    const std::array<std::uint32_t, 3> shape{64, 1, 1};
    Registers(words, 0x207, shape);
    const auto address = reinterpret_cast<std::uintptr_t>(Code.data());
    const std::array<std::uint32_t, 2> program{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u)};
    Registers(words, 0x20c, program);
    const std::array<std::uint32_t, 1> resource{(4u << 1u) | (1u << 7u)};
    Registers(words, 0x213, resource);
    const auto output = reinterpret_cast<std::uintptr_t>(target.data());
    const std::array<std::uint32_t, 4> descriptor{static_cast<std::uint32_t>(output), static_cast<std::uint32_t>((output >> 32u) & 0xffffu) | (4u << 16u), static_cast<std::uint32_t>(target.size()), 0x00014204u};
    Registers(words, 0x240, descriptor);
    words.insert(words.end(), {0xc0031501u, 1, 1, 1, 0x41u});
}

void SubmitBehindCommits(std::vector<std::uint32_t>& words) {
    std::unique_lock gpuLock(AgcDriver::GuestMemory::GpuMutex());
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
}

void CheckOutput(const Words& output, bool expectFill, const std::string& failure) {
    AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(output.data()), sizeof(output));
    const auto expected = expectFill ? 0u : Untouched;
    for (std::size_t i = 0; i < output.size(); ++i) Require(output[i] == expected, failure + ", word " + std::to_string(i));
}

void Run(std::uint32_t before, std::uint32_t written, bool expectFill) {
    Outputs[0].fill(Untouched);
    Predicate = {before, 0, 0, 0};
    std::vector<std::uint32_t> words;
    SetPredication(words, Bool32, Predicate.data(), true);
    WritePredicate(words, written);
    PredicatedFill(words, Outputs[0]);
    ClearPredication(words);
    SubmitBehindCommits(words);
    AgcDriverWaitIdle_nid_postfix();
    Require(Predicate[0] == written, "the WRITE_DATA to the predicate did not land");
    CheckOutput(Outputs[0], expectFill, "a predicated dispatch read a predicate that a queued WRITE_DATA had not yet stored: " + std::to_string(before) + " -> " + std::to_string(written));
}

void RunSnapshot(std::uint32_t value) {
    const std::uint32_t opposite = 1u - value;
    for (auto& output : Outputs) output.fill(Untouched);
    Predicate = {opposite, 0, 0, 0};
    std::vector<std::uint32_t> words;
    WritePredicate(words, value);
    SetPredication(words, Bool64, Predicate.data(), true);
    WritePredicate(words, opposite);
    for (const auto& output : Outputs) PredicatedFill(words, output);
    ClearPredication(words);
    SubmitBehindCommits(words);
    AgcDriverWaitIdle_nid_postfix();
    Require(Predicate[0] == opposite, "the WRITE_DATA after SET_PREDICATION did not land");
    for (std::size_t i = 0; i < Outputs.size(); ++i) CheckOutput(Outputs[i], value != 0, "BOOL64 predicated dispatch " + std::to_string(i) + " did not use the value at SET_PREDICATION: " + std::to_string(value));
}

}

int main() {
#ifdef _WIN32
    _putenv_s("APS5_PIPELINED_DRAWS", "1");
#else
    setenv("APS5_PIPELINED_DRAWS", "1", 1);
#endif
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        Run(0, 1, true);
        Run(1, 0, false);
        RunSnapshot(1);
        RunSnapshot(0);
        AgcDriverShutdown_nid_postfix();
        std::puts("pipelined predication read tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
