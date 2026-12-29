#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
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
constexpr std::uint32_t Inputs = 8;
constexpr std::uint32_t Results = 16;
constexpr std::uint32_t LdsDwords = 3072;
alignas(256) std::array<std::uint32_t, Threads * Inputs> Input{};
alignas(256) std::array<std::uint32_t, Threads * Results> Output{};

alignas(256) constexpr auto Code = std::to_array<std::uint32_t>({
    0x34020085, 0xe0381000, 0x80000201, 0xe0381010, 0x80000601,
    0x345c0085, 0x4a5c5cff, 0x00000480, 0x345e0083, 0x4a5e5eff, 0x00000880,
    0xbf8c3f70,
    0xd9380301, 0x0004022e, 0xd9b80301, 0x1208062e, 0xd9dc0301, 0x1600002e,
    0xd93c0100, 0x0004022f, 0xd9bc0100, 0x1a08062f, 0xd9e00100, 0x1e00002f,
    0x34020086,
    0xbf8cc07f,
    0xe0781000, 0x80011201, 0xe0781010, 0x80011601, 0xe0781020, 0x80011a01, 0xe0781030, 0x80011e01,
    0xbf810000,
});

alignas(256) constexpr auto CoincidingRun = std::to_array<std::uint32_t>({
    0x34020085,
    0xe0381000, 0x80000201, 0xe0381010, 0x80000601,
    0x345c0085, 0x4a5c5cff, 0x00000480, 0x345e0083, 0x4a5e5eff, 0x00000880,
    0xbf8c3f70,
    0xd9340008, 0x0004022e, 0xd9340200, 0x0004022f,
    0xd9b80101, 0x1208062e, 0xd9bc0101, 0x1a08062f,
    0xd9dc0101, 0x1600002e, 0xd9e00101, 0x1e00002f,
    0x34020086,
    0xbf8cc07f,
    0xe0781000, 0x80011201, 0xe0781010, 0x80011601, 0xe0781020, 0x80011a01, 0xe0781030, 0x80011e01,
    0xbf810000,
});
alignas(256) constexpr auto DestinationOverflow = std::to_array<std::uint32_t>({0xd9b80301, 0xfd08062e, 0xbf810000});

void Fill(std::uint32_t tid, std::uint32_t* words) {
    std::uint64_t seed = (tid + 1u) * 0x9e3779b97f4a7c15ull;
    for (std::uint32_t i = 0; i < Inputs; ++i) {
        seed = seed * 0xbf58476d1ce4e5b9ull + 0x94d049bb133111ebull;
        words[i] = static_cast<std::uint32_t>(seed >> 32u);
    }
}

template<typename TUse>
void Translate(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, TUse&& use) {
    std::vector<std::uint32_t> userData(8, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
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
    for (std::uint32_t tid = 0; tid < Threads; ++tid) Fill(tid, &Input[tid * Inputs]);
    Output.fill(0xdeadbeefu);
    Translate(device, Code, [&](const auto& result) {
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Code.data()));
        device.WaitIdle();
    });
}

void RunCoinciding(AgcDriver::VulkanDevice& device) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) Fill(tid, &Input[tid * Inputs]);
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
    Require(error.find(reason) != std::string::npos, "ds wrxchg2 b64: expected a rejection for \"" + reason + "\", got \"" + error + "\"");
}

void CheckRejections(AgcDriver::VulkanDevice& device) {
    Reject(device, DestinationOverflow, "DS write exchange destination register range overflow");
}

void Check() {
    constexpr std::array<const char*, 2> names{"ds_wrxchg2_rtn_b64", "ds_wrxchg2st64_rtn_b64"};
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const std::uint32_t* in = &Input[tid * Inputs];
        const std::uint32_t* out = &Output[tid * Results];
        for (std::uint32_t op = 0; op < 2u; ++op) {
            for (std::uint32_t i = 0; i < 4u; ++i) {
                const auto returned = out[op * 8u + i];
                const auto stored = out[op * 8u + 4u + i];
                Require(returned == in[i], std::string("ds wrxchg2 b64: lane ") + std::to_string(tid) + " " + names[op] + " returned dword " + std::to_string(i) + " is " + Hex(returned) + ", expected " + Hex(in[i]));
                Require(stored == in[4u + i], std::string("ds wrxchg2 b64: lane ") + std::to_string(tid) + " " + names[op] + " stored dword " + std::to_string(i) + " is " + Hex(stored) + ", expected " + Hex(in[4u + i]));
            }
        }
    }
}

void CheckCoinciding() {
    constexpr std::array<const char*, 2> names{"ds_wrxchg2_rtn_b64", "ds_wrxchg2st64_rtn_b64"};
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const std::uint32_t* in = &Input[tid * Inputs];
        const std::uint32_t* out = &Output[tid * Results];
        for (std::uint32_t op = 0; op < 2u; ++op) {
            const std::array<std::uint32_t, 8> expected{in[0], in[1], in[4], in[5], in[6], in[7], in[6], in[7]};
            for (std::uint32_t i = 0; i < 8u; ++i) {
                const auto actual = out[op * 8u + i];
                Require(actual == expected[i], std::string("ds wrxchg2 b64: lane ") + std::to_string(tid) + " coinciding " + names[op] + " dword " + std::to_string(i) + " is " + Hex(actual) + ", expected " + Hex(expected[i]));
            }
        }
    }
}

void RunCoincidingTwoWave(AgcDriver::VulkanDevice& device, bool memoryBarriers, bool wideSubgroups = false) {
    constexpr std::uint32_t TwoWaveThreads = 64u;
    alignas(256) static std::array<std::uint32_t, TwoWaveThreads * Inputs> input64{};
    alignas(256) static std::array<std::uint32_t, TwoWaveThreads * Results> output64{};
    for (std::uint32_t tid = 0; tid < TwoWaveThreads; ++tid) Fill(tid, &input64[tid * Inputs]);
    output64.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(8, 0u);
    const auto input = BufferDescriptor(input64.data(), static_cast<std::uint32_t>(input64.size() * 4u));
    const auto output = BufferDescriptor(output64.data(), static_cast<std::uint32_t>(output64.size() * 4u));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    alignas(256) static auto code64 = CoincidingRun;
    code64[10] = 0x00001000u;
    const std::span<const std::uint32_t> code(code64);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{TwoWaveThreads, 1, 1}, LdsDwords, {false, false, false}, false, 1};
    auto target = wideSubgroups ? device.Target() : device.ComputeTarget(32u);
    target.waveLdsMemoryBarriers = memoryBarriers;
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    constexpr std::array<const char*, 2> names{"ds_wrxchg2_rtn_b64", "ds_wrxchg2st64_rtn_b64"};
    for (std::uint32_t tid = 0; tid < TwoWaveThreads; ++tid) {
        const std::uint32_t* in = &input64[tid * Inputs];
        const std::uint32_t* out = &output64[tid * Results];
        for (std::uint32_t op = 0; op < 2u; ++op) {
            const std::array<std::uint32_t, 8> expected{in[0], in[1], in[4], in[5], in[6], in[7], in[6], in[7]};
            for (std::uint32_t i = 0; i < 8u; ++i) {
                const auto actual = out[op * 8u + i];
                Require(actual == expected[i], std::string("ds wrxchg2 b64: two-wave lane ") + std::to_string(tid) + " coinciding " + names[op] + " dword " + std::to_string(i) + " is " + Hex(actual) + ", expected " + Hex(expected[i]));
            }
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
        RunCoincidingTwoWave(*device, false);
        RunCoincidingTwoWave(*device, true);
        if (device->Target().subgroupSize > 32u && !device->Target().waveLdsMemoryBarriers) {
            RunCoincidingTwoWave(*device, false, true);
            RunCoincidingTwoWave(*device, true, true);
        }
        CheckRejections(*device);
        std::puts("ds wrxchg2 b64 tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
