#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::byte Kept{0x40};

alignas(256) constexpr std::array<std::uint32_t, 16> VertexCode{
    0x7e000d05u, 0x080200ffu, 0x40400000u, 0x10020300u, 0x060202f3u, 0x060400f3u, 0x10040500u, 0x060404f3u,
    0x7e060208u, 0x7e0802f2u, 0xf80008cfu, 0x04030201u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 8> PixelCode{0x7e000200u, 0x7e020280u, 0xf800180fu, 0x00010100u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u};
alignas(256) std::array<std::byte, 1024> DirectMemory{};
alignas(256) std::array<std::byte, 1024> IndirectMemory{};
alignas(256) std::array<std::byte, 1024> EmptyMemory{};
alignas(256) std::array<std::byte, 1024> DirectIndexedMemory{};
alignas(256) std::array<std::byte, 1024> IndirectIndexedMemory{};
constexpr std::array<std::uint32_t, 13> RecordWords{4, 1, 0, 0, 0, 1, 0, 0, 4, 1, 0, 0, 0};
constexpr std::size_t RecordBytes = 65536;
std::uint32_t* Records = nullptr;
alignas(256) std::array<std::uint16_t, 4> Indices{0, 1, 2, 2};

struct Header {
    Shader shader{};
    ShaderUserData userData{};
};

alignas(8) Header VertexHeader{};
alignas(8) Header PixelHeader{};

void Registered(Header& header, const std::uint32_t* code, std::size_t bytes, std::uint8_t type) {
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18u;
    header.shader.header_size = sizeof(Header);
    header.shader.shader_size = static_cast<std::uint32_t>(bytes);
    header.shader.code = code;
    header.shader.type = type;
    header.shader.user_data = &header.userData;
    AgcDriverRegisterShader_nid_postfix(&header.shader);
}

void Append(std::vector<std::uint32_t>& commands, std::uint32_t opcode, std::initializer_list<std::uint32_t> payload) {
    commands.push_back(0xc0000000u | (static_cast<std::uint32_t>(payload.size() - 1) << 16u) | (opcode << 8u));
    commands.insert(commands.end(), payload);
}

std::vector<std::uint32_t> DrawQuads() {
    const auto vertex = reinterpret_cast<std::uintptr_t>(VertexCode.data());
    const auto indices = reinterpret_cast<std::uintptr_t>(Indices.data());
    const auto pixel = reinterpret_cast<std::uintptr_t>(PixelCode.data());
    const auto records = reinterpret_cast<std::uintptr_t>(Records);
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> context{
        {0x2d5, 0x2000},
        {0x1b6, 0}, {0x207, 0}, {0x200, 0}, {0x203, 0x800},
        {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
        {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa},
        {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
        {0x206, 0x43f}, {0x204, 0x80000}, {0x205, 0x240},
        {0x8e, 0xf}, {0x8f, 0xf}, {0x202, 0xcc0010},
        {0x1c4, 0}, {0x1c5, 9}, {0x1c3, 4}, {0x31c, 0x28028},
        {0x31b, 0}, {0x31d, 0}, {0x3b0, (63u << 14u) | 3u},
        {0x3b8, 0x9000000}, {0x1e0, 0},
        {0xc, 0}, {0xd, 0x40040},
        {0x81, 0x80000000}, {0x82, 0x40040},
        {0x90, 0x80000000}, {0x91, 0x40040},
        {0x94, 0x80000000}, {0x95, 0x40040},
        {0x10f, std::bit_cast<std::uint32_t>(16.0f)}, {0x110, std::bit_cast<std::uint32_t>(48.0f)},
        {0x111, std::bit_cast<std::uint32_t>(-2.0f)}, {0x112, std::bit_cast<std::uint32_t>(2.0f)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0},
        {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)},
        {0x2fe, 0}, {0x302, 0}, {0x306, 0}, {0x30a, 0},
    };
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> shader{
        {0xc8, static_cast<std::uint32_t>(vertex >> 8u)}, {0xc9, static_cast<std::uint32_t>(vertex >> 40u)}, {0x8b, 1u << 1u},
        {0x008, static_cast<std::uint32_t>(pixel >> 8u)}, {0x009, static_cast<std::uint32_t>(pixel >> 40u)}, {0x00b, 1u << 1u}, {0x00c, std::bit_cast<std::uint32_t>(1.0f)},
    };
    std::vector<std::uint32_t> commands;
    Append(commands, 0x79, {0x242, 19});
    Append(commands, 0x79, {0x24a, 0});
    for (const auto& [offset, value] : context) Append(commands, 0x69, {offset, value});
    for (const auto& [offset, value] : shader) Append(commands, 0x76, {offset, value});
    Append(commands, 0x11, {1, static_cast<std::uint32_t>(records), static_cast<std::uint32_t>(records >> 32u)});
    const auto target = [&](std::array<std::byte, 1024>& memory) {
        const auto color = reinterpret_cast<std::uintptr_t>(memory.data());
        Append(commands, 0x69, {0x318, static_cast<std::uint32_t>(color >> 8u)});
        Append(commands, 0x69, {0x390, static_cast<std::uint32_t>(color >> 40u)});
    };
    target(DirectMemory);
    Append(commands, 0x2d, {4, 2});
    target(IndirectMemory);
    Append(commands, 0x24, {0, 0, 0, 2});
    target(EmptyMemory);
    Append(commands, 0x24, {16, 0, 0, 2});
    Append(commands, 0x2a, {0});
    target(DirectIndexedMemory);
    Append(commands, 0x27, {4, static_cast<std::uint32_t>(indices), static_cast<std::uint32_t>(indices >> 32u), 4, 0});
    Append(commands, 0x26, {static_cast<std::uint32_t>(indices), static_cast<std::uint32_t>(indices >> 32u)});
    Append(commands, 0x13, {4});
    target(IndirectIndexedMemory);
    Append(commands, 0x25, {32, 0, 0, 0});
    return commands;
}

std::size_t Covered(const std::array<std::byte, 1024>& memory) {
    std::size_t pixels = 0;
    for (std::size_t pixel = 0; pixel < memory.size(); pixel += 4) {
        pixels += std::any_of(memory.begin() + static_cast<std::ptrdiff_t>(pixel), memory.begin() + static_cast<std::ptrdiff_t>(pixel + 4), [](std::byte value) { return value != Kept; }) ? 1u : 0u;
    }
    return pixels;
}

std::size_t CoveredLeft(const std::array<std::byte, 1024>& memory) {
    std::size_t pixels = 0;
    for (std::size_t pixel = 0; pixel < memory.size() / 4; ++pixel) {
        if (pixel % 64 >= 32) continue;
        pixels += std::any_of(memory.begin() + static_cast<std::ptrdiff_t>(pixel * 4), memory.begin() + static_cast<std::ptrdiff_t>(pixel * 4 + 4), [](std::byte value) { return value != Kept; }) ? 1u : 0u;
    }
    return pixels;
}

void Same(const std::array<std::byte, 1024>& indirect, const std::array<std::byte, 1024>& direct, const std::string& what) {
    for (std::size_t index = 0; index < direct.size(); ++index) {
        Require(indirect[index] == direct[index], "byte " + std::to_string(index) + " of the indirect " + what + " is " + std::to_string(static_cast<unsigned>(indirect[index])) + ", the direct draw wrote " + std::to_string(static_cast<unsigned>(direct[index])));
    }
}

void IndirectQuadListsDrawAsDirectOnes() {
    for (auto* memory : {&DirectMemory, &IndirectMemory, &EmptyMemory, &DirectIndexedMemory, &IndirectIndexedMemory}) memory->fill(Kept);
    Registered(VertexHeader, VertexCode.data(), sizeof(VertexCode), 2);
    Registered(PixelHeader, PixelCode.data(), sizeof(PixelCode), 1);
    Records = static_cast<std::uint32_t*>(::operator new(RecordBytes, std::align_val_t{RecordBytes}));
    std::copy(RecordWords.begin(), RecordWords.end(), Records);
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(Records, RecordBytes, true, true, true);
    }
    auto commands = DrawQuads();
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "the draw submission failed");
    AgcDriverWaitIdle_nid_postfix();
    const auto direct = Covered(DirectMemory);
    const auto left = CoveredLeft(DirectMemory);
    Require(direct == 128 && left == 0, "the direct quad-list draw covered " + std::to_string(direct) + " of the 256 pixels, " + std::to_string(left) + " of them in the left half, expected the 128 of the right half");
    Same(IndirectMemory, DirectMemory, "quad-list draw");
    const auto empty = Covered(EmptyMemory);
    Require(empty == 0, "the indirect quad-list draw whose record has no vertices covered " + std::to_string(empty) + " pixels, expected none");
    const auto indexed = Covered(DirectIndexedMemory);
    Require(indexed != 0 && indexed < direct, "the direct indexed quad-list draw, whose fourth index repeats the third, covered " + std::to_string(indexed) + " pixels, expected part of the " + std::to_string(direct) + " the full quad covered");
    Same(IndirectIndexedMemory, DirectIndexedMemory, "indexed quad-list draw");
    const auto counts = AgcDriver::Graphics::IndirectDrawCounts();
    std::string paths;
    for (std::size_t path = 0; path < counts.size(); ++path) {
        if (counts[path] == 0) continue;
        if (!paths.empty()) paths += ", ";
        paths += std::to_string(counts[path]) + " " + AgcDriver::Graphics::IndirectDrawPathName(static_cast<AgcDriver::Graphics::IndirectDrawPath>(path));
    }
    const auto skipped = AgcDriver::Graphics::EmptyIndirectDrawCount();
    const bool settledReads = std::getenv("APS5_NO_SETTLED_INDIRECT_READ") == nullptr;
    const auto quadPaths = [](std::uint64_t count) { return std::to_string(count) + " " + AgcDriver::Graphics::IndirectDrawPathName(AgcDriver::Graphics::IndirectDrawPath::QuadList); };
    const bool expected = settledReads ? skipped <= 1u && paths == quadPaths(3u - skipped) : skipped == 0u && paths == quadPaths(3u);
    Require(expected, "the indirect quad-list draws took the paths " + paths + " with " + std::to_string(skipped) + " skipped as empty, expected each draw to read its records on the CPU (" + AgcDriver::Graphics::IndirectDrawPathName(AgcDriver::Graphics::IndirectDrawPath::QuadList) + ") and " + (settledReads ? std::string("at most the empty one skipped by a settled record read") : std::string("none skipped")) + ", as a quad list alone must not mark its vertex program for the empty-record skip");
}

}

int main() {
    try {
#ifdef _WIN32
        _putenv_s("APS5_PROFILE_DRAW", "1");
#else
        setenv("APS5_PROFILE_DRAW", "1", 1);
#endif
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        IndirectQuadListsDrawAsDirectOnes();
        AgcDriverShutdown_nid_postfix();
        std::puts("indirect quad-list draws, plain and indexed, read their records on the CPU and drew what the direct draws did");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
