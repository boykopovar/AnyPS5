#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "Recompiler.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::size_t BlockBytes = 65536;
constexpr std::uintptr_t GcnAddressLimit = std::uintptr_t{1} << 44u;
constexpr std::uint32_t InputOffset = 0;
constexpr std::uint32_t OutputOffset = 1024;

// s_buffer_load_dwordx2, buffer_load_dword v2, waitcnt, v_exp_f32 v3 v2, buffer_store_dword v3, waitcnt, endpgm
alignas(256) constexpr std::array<std::uint32_t, 9> Code{
    0x34020082u, 0xe0301000u, 0x80000201u, 0xbf8c0f70u, 0x7e064b02u, 0xe0701000u, 0x80010301u, 0xbf8c0f00u, 0xbf810000u,
};

struct Row {
    std::uint32_t input;
    std::uint32_t expected;
    std::uint32_t tolerance;
};

constexpr std::array<Row, 24> Rows{{
    {0x00000000u, 0x3f800000u, 0u},
    {0x80000000u, 0x3f800000u, 0u},
    {0xb3b8aa3cu, 0x3f7fffffu, 1u},
    {0xb380c374u, 0x3f7fffffu, 1u},
    {0xb3d6bf95u, 0x3f7fffffu, 1u},
    {0xb456bf95u, 0x3f7ffffeu, 1u},
    {0x33800000u, 0x3f800000u, 1u},
    {0xb3800000u, 0x3f7fffffu, 1u},
    {0xbd000000u, 0x3f7a83b3u, 1u},
    {0x3d000000u, 0x3f82cd87u, 1u},
    {0xbd800000u, 0x3f75257du, 1u},
    {0x3d800000u, 0x3f85aac3u, 1u},
    {0xbdffffffu, 0x3f6ac0c7u, 1u},
    {0x3dffffffu, 0x3f8b95c2u, 1u},
    {0xbe000000u, 0x3f6ac0c7u, 1u},
    {0x3e000000u, 0x3f8b95c2u, 1u},
    {0xbe000001u, 0x3f6ac0c7u, 3u},
    {0x3e000001u, 0x3f8b95c2u, 3u},
    {0x3f800000u, 0x40000000u, 3u},
    {0xbf800000u, 0x3f000000u, 3u},
    {0x7f800000u, 0x7f800000u, 0u},
    {0xff800000u, 0x00000000u, 0u},
    {0x7fc00000u, 0x7fc00000u, 0u},
    {0x7f800001u, 0x7f800001u, 0u},
}};

class LowBlock {
public:
    LowBlock() : block(static_cast<std::uint32_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, BlockBytes))) {
        Require(block != nullptr, "exp near zero: cannot allocate the buffer block in the guest arena");
        GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, 0x04u, BlockBytes);
    }

    ~LowBlock() {
        GuestArena::GuestArenaReset_nid_postfix(block, BlockBytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, BlockBytes);
    }

    LowBlock(const LowBlock&) = delete;
    LowBlock& operator=(const LowBlock&) = delete;

    std::uintptr_t Address() const { return reinterpret_cast<std::uintptr_t>(block); }
    bool Addressable() const { return Address() + BlockBytes <= GcnAddressLimit; }
    std::uint32_t* Words(std::uint32_t offset) const { return block + offset / 4u; }

private:
    std::uint32_t* block = nullptr;
};

std::array<std::uint32_t, 4> BufferDescriptor(std::uintptr_t address, std::uint32_t bytes) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x00027facu};
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

std::uint32_t Ordered(std::uint32_t bits) {
    return (bits & 0x80000000u) != 0u ? 0x80000000u - (bits & 0x7fffffffu) : bits | 0x80000000u;
}

std::uint32_t Distance(std::uint32_t actual, std::uint32_t expected) {
    const std::uint32_t a = Ordered(actual);
    const std::uint32_t e = Ordered(expected);
    return a > e ? a - e : e - a;
}

void Run(AgcDriver::VulkanDevice& device, const LowBlock& block) {
    for (std::size_t lane = 0; lane < Rows.size(); ++lane) {
        block.Words(InputOffset)[lane] = Rows[lane].input;
        block.Words(OutputOffset)[lane] = 0xdeadbeefu;
    }
    std::vector<std::uint32_t> userData(8, 0u);
    const auto bytes = static_cast<std::uint32_t>(Rows.size() * 4u);
    const auto input = BufferDescriptor(reinterpret_cast<std::uintptr_t>(block.Words(InputOffset)), bytes);
    const auto output = BufferDescriptor(reinterpret_cast<std::uintptr_t>(block.Words(OutputOffset)), bytes);
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const std::span<const std::uint32_t> code(Code);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{static_cast<std::uint32_t>(Rows.size()), 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {64, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    request.context.floatMode = ShaderRecompiler::ShaderFloatMode{0xc0u, true, false, false};
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void Check(const LowBlock& block) {
    std::array<std::uint32_t, Rows.size()> stored{};
    AgcDriver::GuestMemory::Read(reinterpret_cast<std::uintptr_t>(block.Words(OutputOffset)), std::as_writable_bytes(std::span(stored)), 4);
    for (std::size_t lane = 0; lane < Rows.size(); ++lane) {
        const auto& row = Rows[lane];
        const std::uint32_t actual = stored[lane];
        const float x = std::bit_cast<float>(row.input);
        const std::string label = "exp near zero: v_exp_f32(" + Hex(row.input) + ") is " + Hex(actual) + ", expected " + Hex(row.expected);
        if (std::isnan(x)) {
            Require((actual & 0x7fffffffu) > 0x7f800000u, label + " (NaN)");
            continue;
        }
        Require(Distance(actual, row.expected) <= row.tolerance, label + " (tolerance " + std::to_string(row.tolerance) + " ulp)");
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        ShaderRecompiler::SetGcnGuestShaders(true);
        const LowBlock block;
        if (!block.Addressable()) {
            std::printf("skipped, the guest arena block at 0x%llx lies above the 44-bit GCN V# address range\n", static_cast<unsigned long long>(block.Address()));
            return VulkanTestSkipped;
        }
        Run(*device, block);
        Check(block);
        std::puts("exp near zero tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
