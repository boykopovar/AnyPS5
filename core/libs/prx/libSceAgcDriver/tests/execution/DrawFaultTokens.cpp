#include "prx/libSceAgcDriver/Execution/include/DeviceFault.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/CommandCheckpoints.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::FaultStage;
using AgcDriver::FaultTokenEntry;
using AgcDriver::Graphics::Require;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 4;
constexpr std::uint32_t Lanes = 64;
constexpr std::size_t TileBytes = 65536;
constexpr std::uint32_t TiledColor = 0x9000000u | (static_cast<std::uint32_t>(AgcDriver::Graphics::ColorTileMode::RenderTarget) << 14u);

alignas(256) constexpr std::array<std::uint32_t, 20> VertexCode{
    0x7e000d05u, 0x080200f4u, 0x10020300u, 0x100202f4u, 0x060202f3u, 0x060400f3u, 0x10040500u, 0x060404f3u,
    0x7e060208u, 0x7e0802f2u, 0x7e0a02ffu, 0x44800000u, 0xf80000d1u, 0x00000005u, 0xf80008cfu, 0x04030201u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 4> PixelCode{0x7e0002f2u, 0xf800180fu, 0x00000000u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 5> ComputeCode{0x34020082u, 0x4a040081u, 0xe0701000u, 0x80000201u, 0xbf810000u};
std::array<std::byte, 2 * TileBytes> TargetStorage{};
alignas(256) std::array<std::uint32_t, Lanes> Stored{};

struct Header {
    Shader shader{};
    ShaderUserData userData{};
};

alignas(8) Header VertexHeader{};
alignas(8) Header PixelHeader{};
alignas(8) Header ComputeHeader{};

struct Work {
    FaultStage stage;
    std::string text;
    const void* code;
};

template <std::size_t Words>
void Register(Header& header, const std::array<std::uint32_t, Words>& code, std::uint8_t type) {
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18u;
    header.shader.header_size = sizeof(Header);
    header.shader.shader_size = static_cast<std::uint32_t>(sizeof(code));
    header.shader.code = code.data();
    header.shader.type = type;
    header.shader.user_data = &header.userData;
    AgcDriverRegisterShader_nid_postfix(&header.shader);
}

void Append(std::vector<std::uint32_t>& commands, std::uint32_t opcode, std::initializer_list<std::uint32_t> payload) {
    commands.push_back(0xc0000000u | (static_cast<std::uint32_t>(payload.size() - 1) << 16u) | (opcode << 8u));
    commands.insert(commands.end(), payload);
}

std::uint32_t Word(const void* pointer, unsigned shift) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)) >> shift);
}

const void* AlignedTarget() {
    return reinterpret_cast<const void*>((reinterpret_cast<std::uintptr_t>(TargetStorage.data()) + TileBytes - 1) & ~(TileBytes - 1));
}

void AppendDraw(std::vector<std::uint32_t>& commands, std::uint32_t instances) {
    Append(commands, 0x2f, {instances});
    Append(commands, 0x2d, {3, 2});
}

void AppendDispatch(std::vector<std::uint32_t>& commands) {
    Append(commands, 0x76, {0x207, Lanes, 1, 1});
    Append(commands, 0x76, {0x213, 4u << 1u});
    Append(commands, 0x76, {0x240, Word(Stored.data(), 0), Word(Stored.data(), 32) & 0xffffu, static_cast<std::uint32_t>(sizeof(Stored)), 0x31016facu});
    Append(commands, 0x76, {0x20c, Word(ComputeCode.data(), 8), Word(ComputeCode.data(), 40)});
    Append(commands, 0x15, {1, 1, 1, 0x8041});
}

void AppendTargetState(std::vector<std::uint32_t>& commands) {
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> context{
        {0x2d5, 0x2000},
        {0x1b6, 0}, {0x207, 0x01200000}, {0x200, 0}, {0x203, 0x800},
        {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
        {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa},
        {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
        {0x206, 0x43f}, {0x204, 0x80000}, {0x205, 0x240},
        {0x8e, 0xf}, {0x8f, 0xf}, {0x202, 0xcc0010},
        {0x1c4, 0}, {0x1c5, 9}, {0x1c3, 4}, {0x31c, 0x28028},
        {0x31b, 0}, {0x31d, 0}, {0x3b0, ((Width - 1u) << 14u) | (Height - 1u)},
        {0x3b8, TiledColor}, {0x1e0, 0},
        {0xc, 0}, {0xd, 0x40040},
        {0x81, 0x80000000}, {0x82, 0x40040},
        {0x90, 0x80000000}, {0x91, 0x40040},
        {0x94, 0x80000000}, {0x95, 0x40040},
        {0x10f, std::bit_cast<std::uint32_t>(32.0f)}, {0x110, std::bit_cast<std::uint32_t>(32.0f)},
        {0x111, std::bit_cast<std::uint32_t>(-2.0f)}, {0x112, std::bit_cast<std::uint32_t>(2.0f)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0},
        {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)},
        {0x2fe, 0}, {0x302, 0}, {0x306, 0}, {0x30a, 0},
        {0x318, Word(AlignedTarget(), 8)}, {0x390, Word(AlignedTarget(), 40)},
    };
    Append(commands, 0x79, {0x242, 17});
    Append(commands, 0x79, {0x24a, 0});
    for (const auto& [offset, value] : context) Append(commands, 0x69, {offset, value});
    Append(commands, 0x76, {0xc8, Word(VertexCode.data(), 8), Word(VertexCode.data(), 40)});
    Append(commands, 0x76, {0x8b, 1u << 1u, 0});
    Append(commands, 0x76, {0x008, Word(PixelCode.data(), 8), Word(PixelCode.data(), 40)});
    Append(commands, 0x76, {0x00b, 0});
}

std::string Hex(std::uint64_t value) {
    std::ostringstream text;
    text << "0x" << std::hex << value;
    return text.str();
}

std::string Listed(const std::vector<FaultTokenEntry>& entries) {
    std::string text;
    for (const auto& entry : entries) text += '\n' + AgcDriver::DeviceFaultWorkLine("last work", entry);
    return text.empty() ? " nothing" : text;
}

void Submit(std::vector<std::uint32_t>& commands) {
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "the submission failed");
    AgcDriverWaitIdle_nid_postfix();
}

std::vector<FaultTokenEntry> RecordedAfter(AgcDriver::FaultToken earlier) {
    auto entries = AgcDriver::Graphics::RecordedFaultTokens();
    std::erase_if(entries, [earlier](const FaultTokenEntry& entry) { return entry.token <= earlier || entry.stage == static_cast<std::uint32_t>(FaultStage::unknown); });
    return entries;
}

}

int main() {
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        Register(VertexHeader, VertexCode, 2);
        Register(PixelHeader, PixelCode, 1);
        Register(ComputeHeader, ComputeCode, 0);
        std::vector<std::uint32_t> opening;
        AppendDispatch(opening);
        Submit(opening);
        const auto startup = RecordedAfter(0);
        Require(!startup.empty(), "the dispatch that opens the device isn't listed");
        const std::vector<Work> expected{{FaultStage::graphics, "draw c=3 i=1", PixelCode.data()}, {FaultStage::compute, "dispatch 1x1x1", ComputeCode.data()}, {FaultStage::graphics, "draw c=3 i=2", PixelCode.data()}};
        std::vector<std::uint32_t> commands;
        AppendTargetState(commands);
        AppendDraw(commands, 1);
        AppendDispatch(commands);
        AppendDraw(commands, 2);
        Submit(commands);
        const auto listed = RecordedAfter(startup.back().token);
        Require(listed.size() == expected.size(), "expected a draw, a dispatch and a draw, a device-loss report would list" + Listed(listed));
        for (std::size_t index = 0; index < listed.size(); ++index) {
            const auto& entry = listed[index];
            const auto& work = expected[index];
            const auto program = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(work.code));
            Require(entry.stage == static_cast<std::uint32_t>(work.stage) && entry.desc == work.text && entry.programAddress == program && entry.queue == 0 && entry.submitSerial != 0,
                "expected entry " + std::to_string(index) + " to be \"" + work.text + "\" of program " + Hex(program) + " on queue 0 in a numbered batch, a device-loss report would list" + Listed(listed));
        }
        AgcDriverShutdown_nid_postfix();
        std::cout << "a device-loss report lists the draws and the dispatch of queue 0 in recorded order" << Listed(listed) << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { AgcDriverShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
