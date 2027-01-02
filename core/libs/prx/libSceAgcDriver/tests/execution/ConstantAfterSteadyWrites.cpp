#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

alignas(256) std::array<std::uint32_t, 7> WriterCode{0xf4080200u, 0xfa000000u, 0xbf8cc07fu, 0x7e000202u, 0xe0700000u, 0x80020000u, 0xbf810000u};
alignas(256) std::array<std::uint32_t, 9> ReaderCode{0xf4000180u, 0xfa000000u, 0xf4080201u, 0xfa000000u, 0xbf8cc07fu, 0x7e000206u, 0xe0700000u, 0x80020000u, 0xbf810000u};

constexpr std::uint32_t Rounds = 40;
constexpr std::uint32_t SteadyRounds = 6;

struct Memory {
    alignas(256) std::array<std::uint32_t, 4> constant{};
    alignas(256) std::array<std::uint32_t, 4> constantDescriptor{};
    alignas(256) std::array<std::array<std::uint32_t, 64>, Rounds> outputs{};
    alignas(256) std::array<std::array<std::uint32_t, 4>, Rounds> outputDescriptors{};
    alignas(256) volatile std::uint32_t done = 0;
};

Memory Shared;

std::uint32_t Low(const volatile void* pointer) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

std::uint32_t High(const volatile void* pointer) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)) >> 32u);
}

std::array<std::uint32_t, 4> Descriptor(const void* pointer, std::uint32_t bytes) {
    return {Low(pointer), High(pointer) & 0xffffu, bytes, 0x31016facu};
}

void SetShaderRegister(std::vector<std::uint32_t>& words, std::uint32_t offset, std::uint32_t value) {
    words.insert(words.end(), {0xc0017600u, offset, value});
}

void Dispatch(std::vector<std::uint32_t>& words, const void* code, std::initializer_list<std::uint32_t> userData) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(code));
    SetShaderRegister(words, 0x20c, static_cast<std::uint32_t>(address >> 8u));
    SetShaderRegister(words, 0x20d, static_cast<std::uint32_t>(address >> 40u) & 0xffu);
    for (const std::uint32_t offset : {0x207u, 0x208u, 0x209u}) SetShaderRegister(words, offset, 1);
    SetShaderRegister(words, 0x212, 0);
    SetShaderRegister(words, 0x213, static_cast<std::uint32_t>(userData.size()) << 1u);
    std::uint32_t offset = 0x240;
    for (const auto value : userData) SetShaderRegister(words, offset++, value);
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, 0x8041u});
}

void WaitForJobs(std::vector<std::uint32_t>& words) {
    words.insert(words.end(), {0xc0004600u, 0x407u});
    words.insert(words.end(), {0xc0065800u, 0u, 0xffffffffu, 0xffu, 0u, 0u, 0xau, 0xc380u});
}

void WriteData(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0033700u, 0x00100200u, Low(target), High(target), value});
}

std::uint32_t ValueOf(std::uint32_t round) {
    return 0x10000u + round / SteadyRounds;
}

void Run() {
    Shared.constantDescriptor = Descriptor(Shared.constant.data(), sizeof(Shared.constant));
    std::uint32_t wrong = 0;
    std::string first;
    for (std::uint32_t round = 0; round < Rounds; ++round) {
        Shared.outputDescriptors[round] = Descriptor(Shared.outputs[round].data(), 16);
        std::vector<std::uint32_t> words;
        Dispatch(words, WriterCode.data(), {Low(Shared.constantDescriptor.data()), High(Shared.constantDescriptor.data()), ValueOf(round)});
        WaitForJobs(words);
        Dispatch(words, ReaderCode.data(), {Low(Shared.constant.data()), High(Shared.constant.data()), Low(Shared.outputDescriptors[round].data()), High(Shared.outputDescriptors[round].data())});
        WriteData(words, &Shared.done, round + 1);
        Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
        Require(sceAgcDriverSubmitAcb(0x20, &packet) == 0, "compute submit failed");
        const auto start = std::chrono::steady_clock::now();
        while (Shared.done != round + 1) {
            Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(10), "round " + std::to_string(round) + " did not finish");
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
        AgcDriverWaitIdle_nid_postfix();
        const auto read = Shared.outputs[round][0];
        Require(Shared.constant[0] == ValueOf(round), "round " + std::to_string(round) + ": the first job's store is missing");
        if (read == ValueOf(round)) continue;
        ++wrong;
        if (first.empty()) first = "round " + std::to_string(round) + " read " + std::to_string(read) + " instead of " + std::to_string(ValueOf(round));
    }
    Require(wrong == 0, std::to_string(wrong) + " of " + std::to_string(Rounds) + " rounds read a constant from before the job that writes it: " + first);
}

}

int main() {
    try {
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        device.reset();
        Run();
        std::cout << "constant after steady writes test passed\n";
        AgcDriverShutdown_nid_postfix();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try {
            AgcDriverShutdown_nid_postfix();
        } catch (const std::exception& shutdownError) {
            std::cerr << shutdownError.what() << '\n';
        }
        return 1;
    }
}
