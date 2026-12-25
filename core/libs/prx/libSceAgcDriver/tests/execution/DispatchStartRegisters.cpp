#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <iostream>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

alignas(256) constexpr std::array<std::uint32_t, 6> GroupIdCode{0xd7460000u, 0x04010c04u, 0x7e020204u, 0xe0702000u, 0x80000100u, 0xbf810000u};
constexpr std::uint32_t StoredFormat = 0x00014204u;
constexpr std::uint32_t Untouched = 0xcafebabeu;
constexpr std::uint32_t GroupThreads = 64;
constexpr std::uint32_t GroupCount = 4;
constexpr std::uint32_t Initiator = 0x41u;
constexpr std::uint32_t ForceStartAtZero = 0x4u;
alignas(256) std::array<std::uint32_t, GroupThreads * GroupCount> Output{};

std::string Groups(std::uint32_t startX, std::uint32_t initiator) {
    Output.fill(Untouched);
    const auto address = reinterpret_cast<std::uintptr_t>(Output.data());
    const auto program = reinterpret_cast<std::uintptr_t>(GroupIdCode.data());
    std::vector<std::uint32_t> words{
        0xc0037600u, 0x204, startX, 0, 0,
        0xc0037600u, 0x207, GroupThreads, 1, 1,
        0xc0027600u, 0x20c, static_cast<std::uint32_t>(program >> 8u), static_cast<std::uint32_t>(program >> 40u),
        0xc0017600u, 0x213, (4u << 1u) | (1u << 7u),
        0xc0047600u, 0x240, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (4u << 16u), static_cast<std::uint32_t>(Output.size()), StoredFormat,
        0xc0031500u, GroupCount, 1, 1, initiator,
    };
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(address, sizeof(Output));
    std::string groups;
    for (std::uint32_t group = 0; group < GroupCount; ++group) {
        const auto first = Output[group * GroupThreads];
        for (std::uint32_t thread = 0; thread < GroupThreads; ++thread) {
            const auto value = Output[group * GroupThreads + thread];
            Require(value == first && (value == group || value == Untouched), "dispatch start registers: group " + std::to_string(group) + " thread " + std::to_string(thread) + " stored " + std::to_string(value));
        }
        if (first == group) groups += (groups.empty() ? "" : " ") + std::to_string(group);
    }
    return groups;
}

void RunsFromZero(std::uint32_t startX, std::uint32_t initiator, const std::string& what) {
    const auto groups = Groups(startX, initiator);
    Require(groups == "0 1 2 3", "dispatch start registers: " + what + " ran groups " + groups + ", expected groups 0 1 2 3");
}

void HonoursOrRefusesStart() {
    std::string groups;
    try {
        groups = Groups(2, Initiator);
    } catch (const std::exception& error) {
        const std::string message = error.what();
        Require(message.find("COMPUTE_START 2,0,0") != std::string::npos, "dispatch start registers: the dispatch failed for another reason: " + message);
        return;
    }
    Require(groups == "2 3", "dispatch start registers: COMPUTE_START_X 2 with FORCE_START_AT_000 clear ran groups " + groups + ", expected groups 2 3 or a refusal");
}

}

int main() {
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        RunsFromZero(0, Initiator, "COMPUTE_START_X 0 with FORCE_START_AT_000 clear");
        RunsFromZero(2, Initiator | ForceStartAtZero, "COMPUTE_START_X 2 with FORCE_START_AT_000 set");
        HonoursOrRefusesStart();
        try { AgcDriverShutdown_nid_postfix(); } catch (const std::exception&) {}
        std::puts("dispatch start registers tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { AgcDriverShutdown_nid_postfix(); } catch (const std::exception&) {}
        return 1;
    }
}
