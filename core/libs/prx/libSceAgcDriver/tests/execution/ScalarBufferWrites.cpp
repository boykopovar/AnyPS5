#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t BlockBytes = 0x10000u;
constexpr std::uint32_t BufferBytes = 0x100u;
constexpr std::uint32_t DataWords = BufferBytes / 4u + 32u;
constexpr std::uint32_t Results = 5;
constexpr std::uint32_t NullOffset = 0x7du;
constexpr std::uint32_t StoreDword = 0x18u;
constexpr std::uint32_t StoreDwordx2 = 0x19u;
constexpr std::uint32_t StoreDwordx4 = 0x1au;
constexpr std::uint32_t LoadDword = 0x08u;
constexpr std::uint32_t AtomicCmpSwap = 0x41u;
constexpr std::uint32_t AtomicAdd = 0x42u;
constexpr std::uint32_t AtomicAddX2 = 0x62u;
constexpr std::uint32_t NewValue = 0xc0c0c0c0u;

alignas(256) std::array<std::uint32_t, 8> Output{};

using Instruction = std::array<std::uint32_t, 2>;

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint32_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint32_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "scalar buffer writes: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::span<std::uint32_t, DataWords> Words() { return std::span<std::uint32_t, DataWords>(block, DataWords); }

private:
    std::uint32_t* block = nullptr;
};

constexpr std::uint32_t Initial(std::uint32_t offset) {
    return 0xa0000000u + offset;
}

constexpr Instruction Scalar(std::uint32_t opcode, std::uint32_t data, std::uint32_t offset, bool returns = false, std::uint32_t soffset = NullOffset) {
    return {0xf4000000u | (opcode << 18u) | (returns ? 1u << 16u : 0u) | (data << 6u), offset | (soffset << 25u)};
}

constexpr Instruction Move(std::uint32_t sgpr, std::uint32_t value) {
    return {0xbe8003ffu | (sgpr << 16u), value};
}

constexpr Instruction Pair(std::uint32_t first, std::uint32_t second = 0xbf800000u) {
    return {first, second};
}

constexpr std::uint32_t VectorMove(std::uint32_t vgpr, std::uint32_t sgpr) {
    return 0x7e000200u | (vgpr << 17u) | sgpr;
}

constexpr std::uint32_t ReadFirstLane(std::uint32_t sgpr, std::uint32_t vgpr) {
    return 0x7e000500u | (sgpr << 17u) | vgpr;
}

constexpr std::array<Instruction, 4> DescriptorFromMemory{{
    {0xe0380010u, 0x80010200u},
    Pair(0xbf8c3f70u),
    Pair(ReadFirstLane(0u, 2u), ReadFirstLane(1u, 3u)),
    Pair(ReadFirstLane(2u, 4u), ReadFirstLane(3u, 5u)),
}};

constexpr std::array<Instruction, 35> Int64Body{{
    Move(8u, 0x11111111u), Move(9u, 5u), Move(10u, NewValue), Move(11u, Initial(0x70u)), Move(12u, 0x12121212u), Move(13u, 0x13131313u),
    Move(16u, 0x16161616u), Move(17u, 0x17171717u), Move(18u, 0x18181818u), Move(19u, 0x19191919u), Move(20u, 0x30u), Move(22u, 7u), Move(23u, 0u),
    Scalar(StoreDword, 8u, 0x04u),
    Scalar(StoreDword, 8u, 0x21u),
    Scalar(StoreDword, 8u, 0x04u, false, 20u),
    Scalar(StoreDwordx2, 12u, 0x48u),
    Scalar(StoreDwordx4, 16u, 0x50u),
    Scalar(StoreDwordx4, 16u, BufferBytes - 8u),
    Scalar(StoreDword, 8u, BufferBytes),
    Scalar(AtomicAdd, 9u, BufferBytes + 4u),
    Scalar(AtomicAddX2, 22u, BufferBytes + 8u),
    Scalar(AtomicAdd, 9u, 0x44u, true),
    Scalar(AtomicCmpSwap, 10u, 0x70u, true),
    Scalar(AtomicAddX2, 22u, 0x68u, true),
    Scalar(LoadDword, 24u, 0x60u),
    Pair(0xbf8cc07fu),
    Pair(VectorMove(10u, 9u), VectorMove(11u, 10u)),
    Pair(VectorMove(12u, 22u), VectorMove(13u, 23u)),
    Pair(VectorMove(14u, 24u)),
    {0xe0780000u, 0x80010a00u},
    {0xe0700010u, 0x80010e00u},
    {0xf4840000u, 0x00000000u},
    Pair(0xbf810000u),
    Pair(0xbf800000u),
}};

constexpr auto Body32 = [] {
    auto body = Int64Body;
    for (auto& instruction : body) {
        if (((instruction[0] >> 18u) & 0xffu) == AtomicAddX2 && (instruction[0] >> 26u) == 0x3du) instruction = Pair(0xbf800000u);
    }
    return body;
}();

constexpr auto WithLoadedDescriptor(const std::array<Instruction, Int64Body.size()>& body) {
    std::array<Instruction, DescriptorFromMemory.size() + Int64Body.size()> code{};
    std::copy(DescriptorFromMemory.begin(), DescriptorFromMemory.end(), code.begin());
    std::copy(body.begin(), body.end(), code.begin() + DescriptorFromMemory.size());
    return code;
}

alignas(256) constexpr auto DirectCode = Int64Body;
alignas(256) constexpr auto LoadedDescriptorCode = WithLoadedDescriptor(Int64Body);
alignas(256) constexpr auto DirectCode32 = Body32;
alignas(256) constexpr auto LoadedDescriptorCode32 = WithLoadedDescriptor(Body32);

struct Layout {
    const char* name;
    std::uint32_t stride;
    std::uint32_t word1;
    std::uint32_t word3;
};

constexpr std::array<Layout, 7> Layouts{{
    {"raw, OOB_SELECT 3", 0u, 0u, 0x31016facu},
    {"stride 16, OOB_SELECT 0", 16u, 0u, 0x01016facu},
    {"stride 0, OOB_SELECT 0", 0u, 0u, 0x01016facu},
    {"stride 16, OOB_SELECT 3", 16u, 0u, 0x31016facu},
    {"stride 16, swizzled, OOB_SELECT 1", 16u, 0x80000000u, 0x11016facu},
    {"format 0", 0u, 0u, 0x31000facu},
    {"type 1", 0u, 0u, 0x71016facu},
}};

void Run(AgcDriver::VulkanDevice& device, std::span<std::uint32_t, DataWords> data, std::span<const Instruction> instructions, const Layout& layout) {
    const std::span<const std::uint32_t> code(instructions.front().data(), instructions.size() * 2u);
    for (std::uint32_t word = 0; word < DataWords; ++word) data[word] = Initial(word * 4u);
    auto descriptor = BufferDescriptor(data.data(), layout.stride == 0u ? BufferBytes : BufferBytes / layout.stride);
    descriptor[1] |= (layout.stride << 16u) | layout.word1;
    descriptor[3] = layout.word3;
    Output.fill(0u);
    std::copy(descriptor.begin(), descriptor.end(), Output.begin() + 4);
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    std::vector<std::uint32_t> userData(descriptor.begin(), descriptor.end());
    userData.insert(userData.end(), output.begin(), output.end());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{1, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    device.Dispatch(ShaderRecompiler::Recompile(request), 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

std::array<std::uint32_t, DataWords> ExpectedData(bool int64) {
    std::array<std::uint32_t, DataWords> expected{};
    for (std::uint32_t word = 0; word < DataWords; ++word) expected[word] = Initial(word * 4u);
    for (const std::uint32_t offset : {0x04u, 0x20u, 0x34u}) expected[offset / 4u] = 0x11111111u;
    expected[0x48u / 4u] = 0x12121212u;
    expected[0x4cu / 4u] = 0x13131313u;
    constexpr std::array<std::uint32_t, 4> wide{0x16161616u, 0x17171717u, 0x18181818u, 0x19191919u};
    std::copy(wide.begin(), wide.end(), expected.begin() + 0x50u / 4u);
    std::copy(wide.begin(), wide.begin() + 2, expected.begin() + BufferBytes / 4u - 2u);
    expected[0x44u / 4u] += 5u;
    if (int64) expected[0x68u / 4u] += 7u;
    expected[0x70u / 4u] = NewValue;
    return expected;
}

void Check(std::span<const std::uint32_t, DataWords> data, const std::string& pass, bool int64) {
    const auto expected = ExpectedData(int64);
    for (std::uint32_t word = 0; word < DataWords; ++word) {
        Require(data[word] == expected[word], pass + ": byte " + Hex(word * 4u) + " is " + Hex(data[word]) + ", expected " + Hex(expected[word]));
    }
    constexpr std::array<const char*, Results> names{"s_buffer_atomic_add", "s_buffer_atomic_cmpswap", "s_buffer_atomic_add_x2 low", "s_buffer_atomic_add_x2 high", "s_buffer_load_dword"};
    constexpr std::array<std::uint32_t, Results> offsets{0x44u, 0x70u, 0x68u, 0x6cu, 0x60u};
    for (std::uint32_t index = 0; index < Results; ++index) {
        if (!int64 && (index == 2u || index == 3u)) continue;
        Require(Output[index] == Initial(offsets[index]), pass + ": " + names[index] + " returned " + Hex(Output[index]) + ", expected " + Hex(Initial(offsets[index])));
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const bool int64 = TargetHasCapability(device->Target(), spv::CapabilityInt64Atomics);
        const std::span<const Instruction> direct = int64 ? std::span<const Instruction>(DirectCode) : std::span<const Instruction>(DirectCode32);
        const std::span<const Instruction> loaded = int64 ? std::span<const Instruction>(LoadedDescriptorCode) : std::span<const Instruction>(LoadedDescriptorCode32);
        GuestBlock guest;
        for (const auto& layout : Layouts) {
            Run(*device, guest.Words(), direct, layout);
            Check(guest.Words(), std::string("scalar buffer writes, ") + layout.name, int64);
            Run(*device, guest.Words(), loaded, layout);
            Check(guest.Words(), std::string("scalar buffer writes through a loaded V#, ") + layout.name, int64);
        }
        if (!int64) std::puts("skipped s_buffer_atomic_add_x2, the device has no shaderBufferInt64Atomics");
        std::puts("scalar buffer write tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
