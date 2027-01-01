#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Inputs = 4;
constexpr std::uint32_t Results = 16;
constexpr std::uint32_t ActiveLanes = 16;
constexpr std::uint32_t LdsDwords = 256;
alignas(256) std::array<std::uint32_t, Threads * Inputs> Input{};
alignas(256) std::array<std::uint32_t, Threads * Results> Output{};

alignas(256) constexpr auto Code = std::to_array<std::uint32_t>({
    0x34020082, 0x34060084, 0x343c0082,
    0xe0302000, 0x80000401, 0xe0302004, 0x80000501, 0xe0302008, 0x80000601, 0xe030200c, 0x80000701,
    0xbf8c3f70,
    0xd8340000, 0x0000041e, 0xd8340080, 0x0000051e, 0xd8340100, 0x0000051e, 0xd8340300, 0x0000041e,
    0xd8340180, 0x0000051e, 0xd8340280, 0x0000041e, 0xd8340380, 0x0000041e, 0xd8340200, 0x0000051e,
    0xbf8cc07f,
    0x7e1c0306, 0x7e1e0307, 0x7e200306, 0x7e220307,
    0xd8b82000, 0x0a07061e,
    0xd8bc0103, 0x0c06071e,
    0xd8b8a060, 0x0e0f0e1e,
    0x7da80090,
    0xd8b880e0, 0x1007061e,
    0xbefe03c1,
    0xbf8cc07f,
    0xd8d80000, 0x1400001e, 0xd8d80080, 0x1500001e, 0xd8d80300, 0x1600001e, 0xd8d80100, 0x1700001e,
    0xd8d80180, 0x1800001e, 0xd8d80280, 0x1900001e, 0xd8d80380, 0x1a00001e, 0xd8d80200, 0x1b00001e,
    0xbf8cc07f,
    0xe0702000, 0x80010a03, 0xe0702004, 0x80010b03, 0xe0702008, 0x80010c03, 0xe070200c, 0x80010d03,
    0xe0702010, 0x80010e03, 0xe0702014, 0x80010f03, 0xe0702018, 0x80011003, 0xe070201c, 0x80011103,
    0xe0702020, 0x80011403, 0xe0702024, 0x80011503, 0xe0702028, 0x80011603, 0xe070202c, 0x80011703,
    0xe0702030, 0x80011803, 0xe0702034, 0x80011903, 0xe0702038, 0x80011a03, 0xe070203c, 0x80011b03,
    0xbf810000,
});

alignas(256) constexpr auto CoincidingRun = std::to_array<std::uint32_t>({
    0x34020082, 0x34060084, 0x343c0082,
    0xe0302000, 0x80000401, 0xe0302004, 0x80000501, 0xe0302008, 0x80000601, 0xe030200c, 0x80000701,
    0xbf8c3f70,
    0xd8340000, 0x0000041e, 0xd8340200, 0x0000051e,
    0xbf8cc07f,
    0xd8b80000, 0x0a07061e, 0xd8bc0202, 0x0c04061e,
    0xbf8cc07f,
    0xd8d80000, 0x1400001e, 0xd8d80200, 0x1600001e,
    0xbf8cc07f,
    0xe0702000, 0x80010a03, 0xe0702004, 0x80010b03, 0xe0702008, 0x80010c03, 0xe070200c, 0x80010d03,
    0xe0702010, 0x80011403, 0xe0702014, 0x80011603,
    0xbf810000,
});
alignas(256) constexpr auto DestinationOverflow = std::to_array<std::uint32_t>({0xd8b82000, 0xff07061e, 0xbf810000});

alignas(256) constexpr auto OverlapRun = std::to_array<std::uint32_t>({
    0x2c020085u, 0x34040284u, 0x360a0083u, 0x34060a82u, 0x34100285u, 0x4a060708u, 0x4a0606ffu, 0x00000100u,
    0x34080a88u, 0x3410028bu, 0x4a080908u, 0x4a0808ffu, 0x00000200u, 0x7e280280u, 0x7e2a0280u, 0x7e2c0280u,
    0x7e2e0280u, 0x7e300281u, 0x7e320280u, 0x7e3402ffu, 0xffffff00u, 0xd8340000u, 0x00001902u, 0xd8340000u,
    0x00001903u, 0xd8340004u, 0x00001903u, 0xd8340000u, 0x00001904u, 0xd8340100u, 0x00001904u, 0xbf8cc07fu,
    0xbf8a0000u, 0xbe880380u, 0xbe8b03ffu, 0x10000000u, 0xbe8c03ffu, 0x20000000u, 0x8f098808u, 0x880a0c09u,
    0x88090b09u, 0x380c0009u, 0x380e000au, 0xd8b80000u, 0x0a070602u, 0xd8b80100u, 0x0c070603u, 0xd8bc0100u,
    0x0e070604u, 0xbf8cc07fu, 0x3624151au, 0x7d84240au, 0x02263119u, 0x4a282913u, 0x3624191au, 0x7d84240au,
    0x02263119u, 0x4a2a2b13u, 0x36241d1au, 0x7d84240au, 0x02263119u, 0x4a2c2d13u, 0xd8d80000u, 0x10000002u,
    0xd8d80004u, 0x11000003u, 0xd8d80100u, 0x13000004u, 0xbf8cc07fu, 0x3624211au, 0x7d84240au, 0x02243318u,
    0x4a2e2f12u, 0x3624231au, 0x7d84240au, 0x02243318u, 0x4a2e2f12u, 0x3624271au, 0x7d84240au, 0x02243318u,
    0x4a2e2f12u, 0xbf8a0000u, 0x80088108u, 0xbf0ac008u, 0xbf85ffd1u, 0x343a0082u, 0xe0702000u, 0x8001141du,
    0xe0702004u, 0x8001151du, 0xe0702008u, 0x8001161du, 0xe070200cu, 0x8001171du, 0xbf810000u,
});

constexpr std::uint32_t MaxOverlapThreads = 128;
constexpr std::uint32_t OverlapLdsDwords = 4096;
alignas(256) std::array<std::uint32_t, MaxOverlapThreads * 4u> OverlapOutput{};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t count) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (4u << 16u), count, 0x11016facu};
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

template<typename TUse>
void Translate(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, TUse&& use) {
    std::vector<std::uint32_t> userData(8, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size()));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size()));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, LdsDwords, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    use(ShaderRecompiler::Recompile(request));
}

void Run(AgcDriver::VulkanDevice& device) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        for (std::uint32_t word = 0; word < Inputs; ++word) {
            Input[tid * Inputs + word] = ((word + 1u) << 28u) | (tid * 0x00010203u + word);
        }
    }
    Output.fill(0xdeadbeefu);
    Translate(device, Code, [&](const auto& result) {
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Code.data()));
        device.WaitIdle();
    });
}

void RunCoinciding(AgcDriver::VulkanDevice& device) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        for (std::uint32_t word = 0; word < Inputs; ++word) {
            Input[tid * Inputs + word] = ((word + 1u) << 28u) | (tid * 0x00010203u + word);
        }
    }
    Output.fill(0xdeadbeefu);
    Translate(device, CoincidingRun, [&](const auto& result) {
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(CoincidingRun.data()));
        device.WaitIdle();
    });
}

void Reject(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::string& reason) {
    std::string error;
    try {
        Translate(device, code, [](const auto&) {});
    } catch (const std::exception& exception) {
        error = exception.what();
    }
    Require(error.find(reason) != std::string::npos, "ds wrxchg2: expected a rejection for \"" + reason + "\", got \"" + error + "\"");
}

void CheckRejections(AgcDriver::VulkanDevice& device) {
    Reject(device, DestinationOverflow, "DS write exchange destination register range overflow");
}

void RunOverlap(AgcDriver::VulkanDevice& device, std::uint32_t threads, std::uint32_t waveSize, bool memoryBarriers, bool spannedWaves, const char* label, bool wideSubgroups = false) {
    OverlapOutput.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(8, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size()));
    const auto output = BufferDescriptor(OverlapOutput.data(), threads * 4u);
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const std::span<const std::uint32_t> code(OverlapRun);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{threads, 1, 1}, OverlapLdsDwords, {false, false, false}, false, 1};
    auto target = wideSubgroups ? device.Target() : device.ComputeTarget(waveSize);
    target.waveLdsMemoryBarriers = memoryBarriers;
    target.spannedWaves = target.spannedWaves && spannedWaves;
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {waveSize, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    for (std::uint32_t tid = 0; tid < threads; ++tid) {
        const std::uint32_t badCoincide = OverlapOutput[tid * 4u];
        const std::uint32_t badStagger = OverlapOutput[tid * 4u + 1u];
        const std::uint32_t badSt64 = OverlapOutput[tid * 4u + 2u];
        const std::uint32_t badFinal = OverlapOutput[tid * 4u + 3u];
        Require(badCoincide == 0u && badStagger == 0u && badSt64 == 0u && badFinal == 0u,
            std::string("ds wrxchg2 overlap ") + label + ": lane " + std::to_string(tid) +
            " bad=(coincide=" + std::to_string(badCoincide) +
            ", stagger=" + std::to_string(badStagger) +
            ", st64=" + std::to_string(badSt64) +
            ", final=" + std::to_string(badFinal) + ")");
    }
}

void Check() {
    constexpr std::array<const char*, Results> names{
        "ds_wrxchg2_rtn_b32 offset0 result", "ds_wrxchg2_rtn_b32 offset1 result",
        "ds_wrxchg2st64_rtn_b32 offset0 result", "ds_wrxchg2st64_rtn_b32 offset1 result",
        "aliased ds_wrxchg2_rtn_b32 offset0 result", "aliased ds_wrxchg2_rtn_b32 offset1 result",
        "masked ds_wrxchg2_rtn_b32 offset0 result", "masked ds_wrxchg2_rtn_b32 offset1 result",
        "ds_wrxchg2_rtn_b32 offset0 memory", "ds_wrxchg2_rtn_b32 offset1 memory",
        "ds_wrxchg2st64_rtn_b32 offset0 memory", "ds_wrxchg2st64_rtn_b32 offset1 memory",
        "aliased ds_wrxchg2_rtn_b32 offset0 memory", "aliased ds_wrxchg2_rtn_b32 offset1 memory",
        "masked ds_wrxchg2_rtn_b32 offset0 memory", "masked ds_wrxchg2_rtn_b32 offset1 memory",
    };
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const std::uint32_t a = Input[tid * Inputs];
        const std::uint32_t b = Input[tid * Inputs + 1];
        const std::uint32_t c = Input[tid * Inputs + 2];
        const std::uint32_t d = Input[tid * Inputs + 3];
        const bool active = tid < ActiveLanes;
        const std::array<std::uint32_t, Results> expected{
            a, b, a, b, b, a, active ? a : c, active ? b : d,
            c, d, d, c, c, d, active ? c : a, active ? d : b,
        };
        for (std::uint32_t j = 0; j < Results; ++j) {
            const auto actual = Output[tid * Results + j];
            Require(actual == expected[j], std::string("ds wrxchg2: lane ") + std::to_string(tid) + " " + names[j] + " is " + Hex(actual) + ", expected " + Hex(expected[j]));
        }
    }
}

void CheckCoinciding() {
    constexpr std::array<const char*, 6> names{
        "ds_wrxchg2_rtn_b32 first result", "ds_wrxchg2_rtn_b32 second result",
        "ds_wrxchg2st64_rtn_b32 first result", "ds_wrxchg2st64_rtn_b32 second result",
        "ds_wrxchg2_rtn_b32 memory", "ds_wrxchg2st64_rtn_b32 memory",
    };
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const std::uint32_t a = Input[tid * Inputs];
        const std::uint32_t b = Input[tid * Inputs + 1];
        const std::uint32_t c = Input[tid * Inputs + 2];
        const std::uint32_t d = Input[tid * Inputs + 3];
        const std::array<std::uint32_t, 6> expected{a, c, b, c, d, a};
        for (std::uint32_t j = 0; j < expected.size(); ++j) {
            const auto actual = Output[tid * Results + j];
            Require(actual == expected[j], std::string("ds wrxchg2: lane ") + std::to_string(tid) + " " + names[j] + " is " + Hex(actual) + ", expected " + Hex(expected[j]));
        }
        for (std::uint32_t j = expected.size(); j < Results; ++j) {
            const auto actual = Output[tid * Results + j];
            Require(actual == 0xdeadbeefu, std::string("ds wrxchg2: lane ") + std::to_string(tid) + " unexpected write to result " + std::to_string(j) + " of " + Hex(actual));
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Run(*device);
        Check();
        RunCoinciding(*device);
        CheckCoinciding();
        RunOverlap(*device, 32u, 32u, false, true, "wave32-1w");
        if (const auto subgroupSize = device->ComputeTarget(32u).subgroupSize; subgroupSize >= 32u) {
            RunOverlap(*device, 64u, 32u, false, true, "wave32-2w");
            RunOverlap(*device, 64u, 32u, true, true, "wave32-2w-membar");
        } else {
            std::printf("skipped, the two-wave wave32 overlap cases need subgroup size 32 or more, device reports %u\n", subgroupSize);
        }
        if (device->Target().subgroupSize > 32u && !device->Target().waveLdsMemoryBarriers) {
            RunOverlap(*device, 64u, 32u, false, true, "wave32-2w-wide", true);
            RunOverlap(*device, 64u, 32u, true, true, "wave32-2w-wide-membar", true);
        }
        RunOverlap(*device, 64u, 64u, false, true, "wave64-1w");
        if (const auto subgroupSize = device->ComputeTarget(64u).subgroupSize; subgroupSize >= 32u) {
            RunOverlap(*device, 128u, 64u, true, true, "wave64-2w-membar");
            RunOverlap(*device, 128u, 64u, true, false, "wave64-2w-membar-unspanned");
        } else {
            std::printf("skipped, the two-wave wave64 overlap cases need subgroup size 32 or more, device reports %u\n", subgroupSize);
        }
        CheckRejections(*device);
        std::puts("ds wrxchg2 tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
