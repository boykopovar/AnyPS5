#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::byte Kept{0x40};

alignas(256) constexpr std::array<std::uint32_t, 16> VertexCode{
    0x7e000d05u, 0x080200f4u, 0x10020300u, 0x100202f4u, 0x060202f3u, 0x060400f3u, 0x10040500u, 0x060404f3u,
    0x7e060280u, 0x7e0802f2u, 0xf80008cfu, 0x04030201u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 8> PixelCode{0x7e000200u, 0x7e020280u, 0xf800180fu, 0x00010100u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 8> SampleIndexCode{0xd5480000u, 0x02111102u, 0x7e000d00u, 0xf800180fu, 0x00000000u, 0xbf810000u, 0xbf810000u, 0xbf810000u};
alignas(256) std::array<std::byte, 1024> ClearMemory{};
alignas(256) std::array<std::byte, 1024> EnabledMemory{};
alignas(256) std::array<std::byte, 1024> MultisampledMemory{};
alignas(256) std::array<std::byte, 1024> OneSampleMemory{};

using Registers = std::vector<std::pair<std::uint32_t, std::uint32_t>>;

struct Target {
    std::array<std::byte, 1024>& memory;
    Registers context;
};

struct Header {
    Shader shader{};
    ShaderUserData userData{};
};

alignas(8) Header VertexHeader{};
alignas(8) Header PixelHeader{};
alignas(8) Header SampleIndexHeader{};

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

std::vector<std::uint32_t> Draws(std::uint32_t primitive, const std::uint32_t* pixelCode, const Registers& shared, std::initializer_list<Target> targets) {
    const auto vertex = reinterpret_cast<std::uintptr_t>(VertexCode.data());
    const auto pixel = reinterpret_cast<std::uintptr_t>(pixelCode);
    const Registers context{
        {0x2d5, 0x2000},
        {0x1b6, 0}, {0x207, 0}, {0x200, 0}, {0x203, 0x800},
        {0x2dc, 0xaa00}, {0x2f8, 0}, {0x293, 0},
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
        {0x10f, std::bit_cast<std::uint32_t>(32.0f)}, {0x110, std::bit_cast<std::uint32_t>(32.0f)},
        {0x111, std::bit_cast<std::uint32_t>(-2.0f)}, {0x112, std::bit_cast<std::uint32_t>(2.0f)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0},
        {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)},
        {0x2fe, 0}, {0x302, 0}, {0x306, 0}, {0x30a, 0},
    };
    const Registers shader{
        {0xc8, static_cast<std::uint32_t>(vertex >> 8u)}, {0xc9, static_cast<std::uint32_t>(vertex >> 40u)}, {0x8b, 1u << 1u}, {0x8c, 0},
        {0x008, static_cast<std::uint32_t>(pixel >> 8u)}, {0x009, static_cast<std::uint32_t>(pixel >> 40u)}, {0x00b, 1u << 1u}, {0x00c, std::bit_cast<std::uint32_t>(1.0f)},
    };
    std::vector<std::uint32_t> commands;
    Append(commands, 0x79, {0x242, primitive});
    for (const auto& [offset, value] : context) Append(commands, 0x69, {offset, value});
    for (const auto& [offset, value] : shared) Append(commands, 0x69, {offset, value});
    for (const auto& [offset, value] : shader) Append(commands, 0x76, {offset, value});
    for (const auto& target : targets) {
        const auto color = reinterpret_cast<std::uintptr_t>(target.memory.data());
        Append(commands, 0x69, {0x318, static_cast<std::uint32_t>(color >> 8u)});
        Append(commands, 0x69, {0x390, static_cast<std::uint32_t>(color >> 40u)});
        for (const auto& [offset, value] : target.context) Append(commands, 0x69, {offset, value});
        Append(commands, 0x2d, {3, 2});
    }
    return commands;
}

void Submit(std::vector<std::uint32_t>& commands) {
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "the draw submission failed");
    AgcDriverWaitIdle_nid_postfix();
}

void DrawsLikeDisabled(std::uint32_t primitive, const char* name) {
    ClearMemory.fill(Kept);
    EnabledMemory.fill(Kept);
    auto commands = Draws(primitive, PixelCode.data(), {}, {{ClearMemory, {{0x292, 2}}}, {EnabledMemory, {{0x292, 3}}}});
    Submit(commands);
    const auto kept = static_cast<std::size_t>(std::count(ClearMemory.begin(), ClearMemory.end(), Kept));
    Require(kept != 0 && kept != ClearMemory.size(), std::string("the ") + name + " without MSAA_ENABLE covered " + std::to_string(ClearMemory.size() - kept) + " of " + std::to_string(ClearMemory.size()) + " bytes, expected an edge through the target");
    for (std::size_t index = 0; index < ClearMemory.size(); ++index) {
        Require(EnabledMemory[index] == ClearMemory[index], std::string("the ") + name + ": byte " + std::to_string(index) + " is " + std::to_string(static_cast<unsigned>(EnabledMemory[index])) + " with MSAA_ENABLE on a single-sample target and " + std::to_string(static_cast<unsigned>(ClearMemory[index])) + " without it");
    }
}

void MsaaEnableDrawsLikeDisabled() {
    Registered(VertexHeader, VertexCode.data(), sizeof(VertexCode), 2);
    Registered(PixelHeader, PixelCode.data(), sizeof(PixelCode), 1);
    DrawsLikeDisabled(4, "triangle");
    DrawsLikeDisabled(2, "line list");
    DrawsLikeDisabled(3, "line strip");
    DrawsLikeDisabled(1, "point list");
}

void SampleIndexReadsZero(std::uint32_t config, const char* name) {
    MultisampledMemory.fill(Kept);
    OneSampleMemory.fill(Kept);
    const Registers iterated{{0x292, 2}, {0x293, 0x10000}, {0x1b3, 0x2002}, {0x1b4, 0x2002}};
    auto commands = Draws(4, SampleIndexCode.data(), iterated, {{MultisampledMemory, {{0x2f8, config}}}, {OneSampleMemory, {{0x2f8, 0}}}});
    Submit(commands);
    const auto kept = static_cast<std::size_t>(std::count(MultisampledMemory.begin(), MultisampledMemory.end(), Kept));
    Require(kept != 0 && kept != MultisampledMemory.size(), std::string("the triangle under a ") + name + " configuration covered " + std::to_string(MultisampledMemory.size() - kept) + " of " + std::to_string(MultisampledMemory.size()) + " bytes, expected an edge through the target");
    for (std::size_t index = 0; index < MultisampledMemory.size(); ++index) {
        Require(MultisampledMemory[index] == Kept || MultisampledMemory[index] == std::byte{0}, std::string("byte ") + std::to_string(index) + " under a " + name + " configuration is " + std::to_string(static_cast<unsigned>(MultisampledMemory[index])) + ", expected the sample index 0 that PS_ITER_SAMPLE reads from ANCILLARY into a one-sample target");
        Require(MultisampledMemory[index] == OneSampleMemory[index], std::string("byte ") + std::to_string(index) + " is " + std::to_string(static_cast<unsigned>(MultisampledMemory[index])) + " under a " + name + " configuration and " + std::to_string(static_cast<unsigned>(OneSampleMemory[index])) + " under a one-sample configuration");
    }
}

void PsIterSampleReadsSampleZero() {
    Registered(SampleIndexHeader, SampleIndexCode.data(), sizeof(SampleIndexCode), 1);
    SampleIndexReadsZero(0x00100001, "2x");
    SampleIndexReadsZero(0x0020c002, "4x");
    SampleIndexReadsZero(0x00306003, "8x");
}

}

int main() {
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        MsaaEnableDrawsLikeDisabled();
        PsIterSampleReadsSampleZero();
        AgcDriverShutdown_nid_postfix();
        std::puts("MSAA_ENABLE on a single-sample target drew the same triangle, line list, line strip and point list pixels as the state without it, and a PS_ITER_SAMPLE pixel program read ANCILLARY sample index 0 into a one-sample target under 2x, 4x and 8x configurations without MSAA_ENABLE");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
