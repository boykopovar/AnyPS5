#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;
using Words = std::vector<std::uint32_t>;

constexpr std::uint32_t LaneCount = 32u;
constexpr std::uint32_t ScratchDwords = 64u;
constexpr std::uint32_t WaitCnt0 = 0xbf8c0070u;
constexpr std::uint32_t EndProgram = 0xbf810000u;
constexpr std::uint32_t ScratchSegment = 1u << 14u;

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

void EmitSMov(Words& code, std::uint32_t sdst, std::uint32_t value) {
    code.push_back(0xbe8003ffu | (sdst << 16u));
    code.push_back(value);
}

void EmitSScratchLoad(Words& code, std::uint32_t sdst, std::uint32_t sbaseCode, std::uint32_t soffset, std::uint32_t offset) {
    code.push_back(0xf4000000u | (0x05u << 18u) | (sdst << 6u) | sbaseCode);
    code.push_back((soffset << 25u) | (offset & 0x1fffffu));
}

void EmitSScratchStore(Words& code, std::uint32_t sdata, std::uint32_t sbaseCode, std::uint32_t soffset, std::uint32_t offset) {
    code.push_back(0xf4000000u | (0x15u << 18u) | (sdata << 6u) | sbaseCode);
    code.push_back((soffset << 25u) | (offset & 0x1fffffu));
}

void EmitScratchStore(Words& code, std::uint32_t vdata, std::uint32_t vaddr, std::uint32_t offset) {
    code.push_back(0xdc000000u | (0x1cu << 18u) | ScratchSegment | offset);
    code.push_back((0x7du << 16u) | (vdata << 8u) | vaddr);
}

std::uint32_t VMov(std::uint32_t vdst, std::uint32_t source) {
    return 0x7e000000u | (vdst << 17u) | (1u << 9u) | source;
}

std::uint32_t VAdd(std::uint32_t vdst, std::uint32_t source0, std::uint32_t vsrc1) {
    return 0x4a000000u | (vdst << 17u) | (vsrc1 << 9u) | source0;
}

std::uint32_t VShiftLeft(std::uint32_t vdst, std::uint32_t amount, std::uint32_t vsrc) {
    return 0x34000000u | (vdst << 17u) | (vsrc << 9u) | (128u + amount);
}

constexpr std::uint32_t Vgpr(std::uint32_t index) { return 256u + index; }

void EmitBufferStoreDword(Words& code, std::uint32_t vdata, std::uint32_t vaddr, std::uint32_t offset) {
    code.push_back(0xe0701000u | offset);
    code.push_back(0x80000000u | (vdata << 8u) | vaddr);
}

Words Kernel() {
    Words code;
    EmitSMov(code, 8u, 0x100u);
    EmitSMov(code, 9u, 0x200u);
    EmitSMov(code, 10u, 0x300u);
    code.push_back(VAdd(1u, 8u, 0u));
    code.push_back(VAdd(2u, 9u, 0u));
    code.push_back(VAdd(3u, 10u, 0u));
    code.push_back(VMov(5u, 128u));
    EmitScratchStore(code, 1u, 5u, 68u);
    EmitScratchStore(code, 2u, 5u, 132u);
    EmitScratchStore(code, 3u, 5u, 60u);
    code.push_back(WaitCnt0);

    EmitSMov(code, 10u, 4u);
    EmitSMov(code, 11u, 0u);
    EmitSMov(code, 9u, 1u);
    EmitSScratchLoad(code, 12u, 5u, 9u, 0u);

    EmitSMov(code, 10u, 8u);
    EmitSMov(code, 9u, 2u);
    EmitSScratchLoad(code, 13u, 5u, 9u, static_cast<std::uint32_t>(-4));

    EmitSMov(code, 10u, 4u);
    EmitSMov(code, 9u, 1u);
    EmitSScratchLoad(code, 14u, 5u, 9u, static_cast<std::uint32_t>(-8));

    EmitSMov(code, 10u, 0u);
    EmitSMov(code, 9u, 0xffffffffu);
    EmitSScratchLoad(code, 15u, 5u, 9u, 0u);

    EmitSMov(code, 10u, 0xfffffff8u);
    EmitSMov(code, 9u, 1u);
    EmitSScratchLoad(code, 17u, 5u, 9u, 0u);
    code.push_back(WaitCnt0);

    EmitSMov(code, 10u, 0u);
    EmitSMov(code, 9u, 1u);
    EmitSMov(code, 16u, 0xabcd1234u);
    EmitSScratchStore(code, 16u, 5u, 9u, 0u);
    code.push_back(WaitCnt0);
    EmitSScratchLoad(code, 18u, 5u, 9u, 0u);
    code.push_back(WaitCnt0);

    code.push_back(VShiftLeft(5u, 4u, 0u));
    code.push_back(VShiftLeft(6u, 3u, 0u));
    code.push_back(VAdd(5u, Vgpr(6u), 5u));
    const std::array<std::uint32_t, 6> loaded{12u, 13u, 14u, 15u, 17u, 18u};
    for (std::uint32_t component = 0u; component < loaded.size(); ++component) {
        code.push_back(VMov(6u, loaded[component]));
        EmitBufferStoreDword(code, 6u, 5u, component * 4u);
    }
    code.push_back(EndProgram);
    return code;
}

ShaderRecompiler::RecompileResult Compile(AgcDriver::VulkanDevice& device, const Words& code, std::vector<std::uint32_t>& userData) {
    const std::span<const std::uint32_t> codeSpan(code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(codeSpan.data()), std::as_bytes(codeSpan)}}};
    ShaderRecompiler::ShaderComputeStageInfo compute{{LaneCount, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    compute.scratchDwords = ScratchDwords;
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(codeSpan.data()), codeSpan, 0, {}},
        {LaneCount, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void Run(AgcDriver::VulkanDevice& device) {
    std::vector<std::uint32_t> output(LaneCount * 6u, 0xdeadbeefu);
    std::vector<std::uint32_t> userData(8u, 0u);
    const auto descriptor = BufferDescriptor(output.data(), static_cast<std::uint32_t>(output.size() * 4u));
    std::copy(descriptor.begin(), descriptor.end(), userData.begin());
    const auto code = Kernel();
    const auto result = Compile(device, code, userData);
    Require(result.scratchPoolSlotDwords == LaneCount * ScratchDwords, "scalar scratch load: the program got an unexpected scratch pool slot size " + std::to_string(result.scratchPoolSlotDwords));
    device.Dispatch(result, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    for (std::uint32_t lane = 0u; lane < LaneCount; ++lane) {
        const std::array<std::uint32_t, 6> expected{0x100u, 0x200u, 0x300u, 0u, 0u, 0xabcd1234u};
        for (std::uint32_t component = 0u; component < expected.size(); ++component) {
            const auto actual = output[lane * 6u + component];
            char reason[160];
            std::snprintf(reason, sizeof(reason), "scalar scratch load: lane %u component %u read 0x%08x, expected 0x%08x", lane, component, actual, expected[component]);
            Require(actual == expected[component], reason);
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Run(*device);
        std::puts("scalar scratch load tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}