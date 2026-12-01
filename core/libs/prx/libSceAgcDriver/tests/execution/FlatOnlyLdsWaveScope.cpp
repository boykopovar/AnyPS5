#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t LdsBytes = 256;
constexpr std::uint32_t PartnerDistance = 8;
alignas(256) std::array<std::uint32_t, 64 * 2> Output{};
std::vector<std::string> Mismatches;

alignas(256) constexpr std::array<std::uint32_t, 21> StoreCode{
    0x34020082u, 0x3a040004u, 0xbe9604ebu, 0x7e080217u, 0x7e060301u,
    0xdc700000u, 0x007d0203u,
    0xbf8c0070u,
    0x4a0a0088u, 0x360a0a05u, 0x340a0a82u, 0x7e0c0217u,
    0xdc300000u, 0x077d0005u,
    0xd8d80000u, 0x08000005u,
    0xbf8c0070u,
    0x34120083u,
    0xe0741000u, 0x80000709u,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 21> AtomicCode{
    0x34020082u, 0x3a040004u, 0xbe9604ebu, 0x7e080217u, 0x7e060301u,
    0xdcc00000u, 0x007d0203u,
    0xbf8c0070u,
    0x4a0a0088u, 0x360a0a05u, 0x340a0a82u, 0x7e0c0217u,
    0xdc300000u, 0x077d0005u,
    0xd8d80000u, 0x08000005u,
    0xbf8c0070u,
    0x34120083u,
    0xe0741000u, 0x80000709u,
    0xbf810000u,
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

void Run(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const char* write, std::uint32_t seed, std::uint32_t waveSize, const ShaderRecompiler::SpirvTarget& target, const std::string& run) {
    Output.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(8, 0u);
    const auto output = BufferDescriptor(Output.data(), waveSize * 8u);
    std::copy(output.begin(), output.end(), userData.begin());
    userData[4] = seed;
    userData[5] = waveSize - 1u;
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{waveSize, 1, 1}, LdsBytes / 4u, {false, false, false}, false, 1};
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
    constexpr std::array<const char*, 2> reads{"flat_load_dword", "ds_read_b32"};
    for (std::uint32_t lane = 0; lane < waveSize; ++lane) {
        const auto partner = (lane + PartnerDistance) % waveSize;
        const auto expected = seed ^ partner;
        for (std::uint32_t read = 0; read < reads.size(); ++read) {
            const auto actual = Output[lane * 2u + read];
            if (actual != expected) {
                Mismatches.push_back(run + " " + write + ": lane " + std::to_string(lane) + " " + reads[read] + " of lane " + std::to_string(partner) + "'s slot is " + Hex(actual) + ", expected " + Hex(expected));
            }
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        std::uint32_t seed = 0x5eed0000u;
        for (const auto& [code, write] : {std::pair{std::span<const std::uint32_t>(StoreCode), "flat_store_dword"}, std::pair{std::span<const std::uint32_t>(AtomicCode), "flat_atomic_swap"}}) {
            Run(*device, code, write, seed += 0x1000u, 32, device->Target(), "wave32");
            Run(*device, code, write, seed += 0x1000u, 64, device->Target(), "wave64");
            Run(*device, code, write, seed += 0x1000u, 64, device->ComputeTarget(32), "wave64 split");
        }
        for (const auto& mismatch : Mismatches) std::cerr << mismatch << '\n';
        Require(Mismatches.empty(), std::to_string(Mismatches.size()) + " cross-lane reads of LDS written only through the flat shared aperture missed the write");
        std::puts("flat-only LDS wave scope tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
