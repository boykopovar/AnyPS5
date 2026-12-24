#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

alignas(256) constexpr std::array<std::uint32_t, 9> Code{0xd7460004u, 0x04010c08u, 0x7e000204u, 0x7e020205u, 0x7e040206u, 0x7e060207u, 0xe01c2000u, 0x80000004u, 0xbf810000u};
constexpr std::array<std::uint32_t, 4> Pattern{0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u};
constexpr std::uint32_t Untouched = 0xcafebabeu;
constexpr std::uint32_t Records = 512;
alignas(256) std::array<std::uint32_t, Records * 4u> Destination{};

std::vector<std::uint32_t> Commands(std::uint32_t launch, bool threads, std::uint32_t records) {
    std::vector<std::uint32_t> words;
    const auto registers = [&](std::uint32_t first, std::span<const std::uint32_t> values) {
        words.push_back(0xc0007600u | (static_cast<std::uint32_t>(values.size()) << 16u));
        words.push_back(first);
        words.insert(words.end(), values.begin(), values.end());
    };
    const std::array<std::uint32_t, 3> shape{64, 1, 1};
    registers(0x207, shape);
    const auto address = reinterpret_cast<std::uintptr_t>(Code.data());
    const std::array<std::uint32_t, 2> program{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u)};
    registers(0x20c, program);
    const std::array<std::uint32_t, 1> resource{(8u << 1u) | (1u << 7u)};
    registers(0x213, resource);
    const auto base = reinterpret_cast<std::uintptr_t>(Destination.data());
    const std::array<std::uint32_t, 8> data{static_cast<std::uint32_t>(base), static_cast<std::uint32_t>((base >> 32u) & 0xffffu) | (16u << 16u), records, 0x0004bfacu, Pattern[0], Pattern[1], Pattern[2], Pattern[3]};
    registers(0x240, data);
    words.insert(words.end(), {0xc0031500u, launch, 1, 1, threads ? 0x61u : 0x41u});
    return words;
}

void ExecuteTests() {
    struct Case {
        const char* name;
        std::uint32_t launch;
        bool threads;
        std::uint32_t records;
    };
    constexpr std::array<Case, 4> cases{{
        {"2 groups", 2, false, Records},
        {"128 threads", 128, true, Records},
        {"partial last group", 100, true, Records},
        {"records below the partial last group", 100, true, 80},
    }};
    for (const auto& item : cases) {
        Destination.fill(Untouched);
        const auto words = Commands(item.launch, item.threads, item.records);
        Packet packet{const_cast<std::uint32_t*>(words.data()), static_cast<std::uint32_t>(words.size()), 0, {}};
        AgcDriver::Submit(&packet, 0);
        AgcDriverWaitIdle_nid_postfix();
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(Destination.data()), sizeof(Destination));
        const auto written = std::min(item.threads ? item.launch : item.launch * 64u, item.records);
        for (std::size_t i = 0; i < Destination.size(); ++i) {
            const auto expected = i / 4u < written ? Pattern[i % 4u] : Untouched;
            Require(Destination[i] == expected, "fill mismatch at word " + std::to_string(i) + " (" + item.name + "): got " + std::to_string(Destination[i]) + ", expected " + std::to_string(expected));
        }
    }
}

}

int main() {
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        ExecuteTests();
        AgcDriverShutdown_nid_postfix();
        std::puts("partial group fill tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
