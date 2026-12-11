#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 64;
constexpr std::uint32_t TextureBytes = Width * Height * 4;
constexpr std::uint32_t Stride = 48;
constexpr std::uint32_t MaxRecords = 40000;
constexpr std::uint32_t DefaultRecords = 1024;
constexpr std::uint32_t Spare = 8;
constexpr std::uint32_t Lanes = 64;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t Type2D = 9;
constexpr std::size_t PageBytes = 65536;

std::uint32_t Records = DefaultRecords;

alignas(256) std::array<std::uint32_t, MaxRecords> Keys{};
alignas(256) std::array<std::uint32_t, Lanes * 4> Output{};
alignas(256) std::array<std::uint32_t, 32> Srt{};

alignas(256) constexpr std::array<std::uint32_t, 28> TableCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu,
    0x3c800000u, 0x7e0402ffu, 0x3c000000u, 0xf09c8f08u, 0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u,
    0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

constexpr std::array<std::uint32_t, 4> PointClamp{0x92u, (4u * 256u) << 12u, 0u, 0u};

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

std::size_t RoundUp(std::size_t value) {
    return (value + PageBytes - 1u) / PageBytes * PageBytes;
}

std::array<std::uint32_t, 4> Image(const void* texels) {
    const auto address = AddressOf(texels);
    return {static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32Float << 20u) | (((Width - 1u) & 3u) << 30u), ((Width - 1u) >> 2u) | ((Height - 1u) << 14u) | (1u << 31u), 0xfacu | (Type2D << 28u)};
}

std::array<std::uint32_t, 4> Buffer(const void* base, std::uint32_t bytes) {
    const auto address = AddressOf(base);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::uint8_t* AllocateLoose(std::size_t bytes) {
#ifdef _WIN32
    return static_cast<std::uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
#else
    void* mapped = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return mapped == MAP_FAILED ? nullptr : static_cast<std::uint8_t*>(mapped);
#endif
}

void ReleaseLoose(std::uint8_t* memory, std::size_t bytes) {
#ifdef _WIN32
    static_cast<void>(bytes);
    VirtualFree(memory, 0, MEM_RELEASE);
#else
    munmap(memory, bytes);
#endif
}

class GuestBlock {
public:
    GuestBlock(bool looseTexels) : tableBytes(RoundUp(static_cast<std::size_t>(Records) * Stride)), texelBytes(RoundUp(static_cast<std::size_t>(Records + Spare) * TextureBytes)), total(tableBytes + (looseTexels ? 0u : texelBytes)) {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(total, PageBytes));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, total, PAGE_READWRITE, total);
#else
        constexpr std::uintptr_t alignment = PageBytes;
        void* mapped = mmap(nullptr, total + alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + alignment - 1) & ~(alignment - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + total != begin + total + alignment) munmap(reinterpret_cast<void*>(aligned + total), begin + alignment - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, total);
        }
#endif
        Require(block != nullptr, "image table large: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, total, true, true, true);
        if (looseTexels) {
            loose = AllocateLoose(texelBytes + PageBytes);
            Require(loose != nullptr, "image table large: cannot allocate the texels outside the guest block");
            texels = reinterpret_cast<std::uint8_t*>((reinterpret_cast<std::uintptr_t>(loose) + PageBytes - 1u) / PageBytes * PageBytes);
        } else {
            texels = block + tableBytes;
        }
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, total);
        GuestArena::GuestArenaRelease_nid_postfix(block, total);
#else
        munmap(block, total);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, total);
#endif
        if (loose != nullptr) ReleaseLoose(loose, texelBytes + PageBytes);
    }

    std::uint32_t* Table() const { return reinterpret_cast<std::uint32_t*>(block); }
    float* Texels(std::uint32_t texture) const { return reinterpret_cast<float*>(texels + static_cast<std::size_t>(texture) * TextureBytes); }

private:
    std::size_t tableBytes;
    std::size_t texelBytes;
    std::size_t total;
    std::uint8_t* block = nullptr;
    std::uint8_t* loose = nullptr;
    std::uint8_t* texels = nullptr;
};

void SetRecord(const GuestBlock& block, std::uint32_t record, std::uint32_t texture) {
    auto* words = block.Table() + static_cast<std::size_t>(record) * (Stride / 4u);
    std::fill(words, words + Stride / 4u, 0u);
    std::copy(PointClamp.begin(), PointClamp.end(), words);
    const auto image = Image(block.Texels(texture));
    std::copy(image.begin(), image.end(), words + 4);
}

void Fill(const GuestBlock& block, std::uint32_t texture, float bias) {
    for (std::uint32_t texel = 0; texel < Width * Height; ++texel) block.Texels(texture)[texel] = bias + static_cast<float>(texture) * 100.0f + static_cast<float>(texel);
}

ShaderRecompiler::RecompileResult Compile(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    const auto srtAddress = AddressOf(Srt.data());
    const std::array<std::uint32_t, 2> userData{static_cast<std::uint32_t>(srtAddress), static_cast<std::uint32_t>(srtAddress >> 32u)};
    const std::span<const std::uint32_t> code(TableCode);
    const std::span<const std::uint32_t> table(block.Table(), static_cast<std::size_t>(Records) * Stride / 4u);
    const std::array<ShaderRecompiler::MemoryRegion, 4> memory{{
        {AddressOf(code.data()), std::as_bytes(code)},
        {srtAddress, std::as_bytes(std::span(Srt))},
        {AddressOf(table.data()), std::as_bytes(table)},
        {AddressOf(Keys.data()), std::as_bytes(std::span(Keys.data(), Records))},
    }};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {true, false, false}, false, 1};
    const ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, AddressOf(code.data()), code, 0, {}},
        {64, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    auto result = ShaderRecompiler::Recompile(request);
    const auto binding = std::find_if(result.bindings.begin(), result.bindings.end(), [](const ShaderRecompiler::DescriptorBinding& candidate) { return candidate.role == ShaderRecompiler::DescriptorRole::ImageTable; });
    Require(binding != result.bindings.end() && binding->guestDescriptor.size() == static_cast<std::size_t>(Records) * 8u, "image table large: the shader does not bind the whole table");
    return result;
}

std::vector<std::uint32_t> Dispatch(AgcDriver::VulkanDevice& device, const ShaderRecompiler::RecompileResult& result, std::uint32_t record, double& milliseconds) {
    Keys[0] = record;
    std::fill(Output.begin(), Output.end(), 0xdeadbeefu);
    const auto start = std::chrono::steady_clock::now();
    device.Dispatch(result, 1, 1, 1, {}, AddressOf(TableCode.data()));
    device.WaitIdle();
    milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::vector<std::uint32_t> red(Lanes);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) red[lane] = Output[lane * 4u];
    return red;
}

std::vector<std::uint32_t> Row(const float* texels) {
    std::vector<std::uint32_t> row(Lanes);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) row[lane] = std::bit_cast<std::uint32_t>(texels[lane % Width]);
    return row;
}

struct Step {
    std::uint64_t compared;
    std::uint64_t used;
};

Step Sample(AgcDriver::VulkanDevice& device, const ShaderRecompiler::RecompileResult& result, std::uint32_t record, const float* expected, const std::string& what) {
    const auto before = AgcDriver::Graphics::ImageTableReuses();
    double milliseconds = 0.0;
    const auto red = Dispatch(device, result, record, milliseconds);
    const auto after = AgcDriver::Graphics::ImageTableReuses();
    Require(red == Row(expected), "image table large: " + what + " sampled the wrong texels");
    std::printf("image table large: %s: %.1f ms, %llu compared ahead, %llu used\n", what.c_str(), milliseconds, static_cast<unsigned long long>(after.precompared - before.precompared), static_cast<unsigned long long>(after.precompareUsed - before.precompareUsed));
    return {after.precompared - before.precompared, after.precompareUsed - before.precompareUsed};
}

void Run(AgcDriver::VulkanDevice& device, bool parallel, bool loose) {
    AgcDriver::Graphics::RuntimeSwitches::Assign(AgcDriver::Graphics::RuntimeSwitch::NoParallelTableCompare, !parallel);
    const std::string mode = std::string(loose ? "outside the write watch" : "inside the write watch") + (parallel ? ", parallel compare" : ", sequential compare");
    std::printf("image table large: %s\n", mode.c_str());
    GuestBlock block(loose);
    for (std::uint32_t texture = 0; texture < Records + Spare; ++texture) Fill(block, texture, 0.25f);
    for (std::uint32_t texture = 0; texture < Records; ++texture) {
        SetRecord(block, texture, texture);
        Keys[texture] = texture;
    }
    const auto srt = Buffer(block.Table(), Records * Stride);
    const auto keys = Buffer(Keys.data(), Records * static_cast<std::uint32_t>(sizeof(std::uint32_t)));
    std::copy(srt.begin(), srt.end(), Srt.begin());
    std::copy(keys.begin(), keys.end(), Srt.begin() + 4);
    const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    std::copy(output.begin(), output.end(), Srt.begin() + 8);
    const auto result = Compile(device, block);

    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto first = Sample(device, result, 5, block.Texels(5), "the first dispatch over the table");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto second = Sample(device, result, 9, block.Texels(9), "the same table in the next epoch");
    if (!parallel) Require(first.used == 0u && second.used == 0u, "image table large: a parallel compare was used with the switch off");
    if (parallel && loose) Require(second.compared != 0u && second.used != 0u, "image table large: the next epoch's build over unwatched memory did not compare its entries ahead and use the results");

    const auto again = Sample(device, result, 11, block.Texels(11), "the same table in the same epoch");
    if (parallel && loose) Require(again.compared != 0u && again.used != 0u, "image table large: the same-epoch build over unwatched memory did not compare its entries ahead and use the results");

    if (loose) {
        Fill(block, 21, 0.625f);
        Sample(device, result, 21, block.Texels(21), "an entry the CPU wrote in the same epoch");
        Sample(device, result, 22, block.Texels(22), "the table again after the same-epoch write");
        Sample(device, result, 21, block.Texels(21), "the written entry once more");
    }

    Fill(block, 33, 0.75f);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto written = Sample(device, result, 33, block.Texels(33), "an entry the CPU wrote since the last build");
    if (parallel && loose) Require(written.used != 0u, "image table large: the build after a CPU write did not use its compares");
    Sample(device, result, 35, block.Texels(35), "the table again after the write");

    const std::uint32_t moved = Records;
    SetRecord(block, 41, moved);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto changed = Compile(device, block);
    Sample(device, changed, 41, block.Texels(moved), "a table with one record pointed elsewhere");

    Fill(block, 43, 0.5f);
    Fill(block, 47, 0.5f);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Sample(device, changed, 43, block.Texels(43), "a table after two entries were written");
    Sample(device, changed, 47, block.Texels(47), "the other written entry");
}

std::uint64_t MoveAddress = 0;
std::uint64_t MoveBytes = 0;
bool MoveUnranged = false;
bool MoveFired = false;

void MoveDuringPass() {
    MoveFired = true;
    if (MoveUnranged) AgcDriver::Graphics::StorageTexture::BumpPendingSerial();
    else if (MoveBytes != 0) AgcDriver::Graphics::StorageTexture::BumpPendingSerial(MoveAddress, MoveBytes);
}

void PendingMoveRun(AgcDriver::VulkanDevice& device) {
    using AgcDriver::Graphics::RuntimeSwitch;
    AgcDriver::Graphics::RuntimeSwitches::Assign(RuntimeSwitch::NoParallelTableCompare, false);
    AgcDriver::Graphics::RuntimeSwitches::Assign(RuntimeSwitch::NoPendingRangeProof, false);
    std::printf("image table large: pending registry moves between the compare ahead and the lookups\n");
    GuestBlock block(true);
    for (std::uint32_t texture = 0; texture < Records + Spare; ++texture) Fill(block, texture, 0.25f);
    for (std::uint32_t texture = 0; texture < Records; ++texture) {
        SetRecord(block, texture, texture);
        Keys[texture] = texture;
    }
    const auto srt = Buffer(block.Table(), Records * Stride);
    const auto keys = Buffer(Keys.data(), Records * static_cast<std::uint32_t>(sizeof(std::uint32_t)));
    std::copy(srt.begin(), srt.end(), Srt.begin());
    std::copy(keys.begin(), keys.end(), Srt.begin() + 4);
    const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    std::copy(output.begin(), output.end(), Srt.begin() + 8);
    const auto result = Compile(device, block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Sample(device, result, 5, block.Texels(5), "pending moves: the first dispatch over the table");
    std::uint32_t record = 9;
    const auto step = [&](const std::string& what, std::uint64_t address, std::uint64_t bytes, bool unranged) {
        MoveAddress = address;
        MoveBytes = bytes;
        MoveUnranged = unranged;
        MoveFired = false;
        AgcDriver::GuestMemory::BumpCollectEpoch();
        AgcDriver::Graphics::SetPrecompareHookForTest(&MoveDuringPass);
        const auto measured = Sample(device, result, record, block.Texels(record), "pending moves: " + what);
        AgcDriver::Graphics::SetPrecompareHookForTest(nullptr);
        record = record == 9 ? 11 : 9;
        Require(MoveFired, "image table large: pending moves: the compare ahead never ran for " + what);
        return measured;
    };
    const auto baseline = step("no move", 0, 0, false);
    Require(baseline.compared >= Records / 2u && baseline.used >= Records / 2u, "image table large: pending moves: the table build did not compare ahead and use most entries");
    const auto outside = step("a move far from every texture", AddressOf(Output.data()), sizeof(Output), false);
    Require(outside.used == baseline.used, "image table large: pending moves: a move far from the table dropped compare results");
    const std::uint32_t target = 400;
    const auto begin = AddressOf(block.Texels(target));
    const auto exact = step("a move over exactly one texture", begin, TextureBytes, false);
    Require(exact.used + 1u == baseline.used, "image table large: pending moves: a move over exactly one texture did not drop exactly that texture's result");
    const auto inside = step("a move of one byte inside one texture", begin + TextureBytes / 2u, 1, false);
    Require(inside.used + 1u == baseline.used, "image table large: pending moves: a one-byte move inside a texture did not drop its result");
    const auto straddle = step("a move over the last byte of one texture and the first of the next", begin + TextureBytes - 1u, 2, false);
    Require(straddle.used + 2u == baseline.used, "image table large: pending moves: a move over two neighbouring bytes did not drop exactly the two textures");
    const auto wide = step("an unranged move", 0, 0, true);
    Require(wide.used == 0u, "image table large: pending moves: an unranged move kept compare results");
    AgcDriver::Graphics::RuntimeSwitches::Assign(RuntimeSwitch::NoPendingRangeProof, true);
    const auto killed = step("a move far from every texture with the range proof off", AddressOf(Output.data()), sizeof(Output), false);
    Require(killed.used == 0u, "image table large: pending moves: with the switch off a move kept compare results");
    const auto quiet = step("no move with the range proof off", 0, 0, false);
    Require(quiet.used == baseline.used, "image table large: pending moves: with the switch off results were dropped although nothing moved");
    AgcDriver::Graphics::RuntimeSwitches::Assign(RuntimeSwitch::NoPendingRangeProof, false);
}

}

int main(int argc, char** argv) {
    try {
        if (argc > 1) Records = static_cast<std::uint32_t>(std::strtoul(argv[1], nullptr, 10));
        Require(Records >= 512u && Records <= MaxRecords, "image table large: the record count is outside 512 to " + std::to_string(MaxRecords));
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!AgcDriver::GuestMemory::WriteWatched()) {
            std::puts("guest memory has no write watch: the large image table test is skipped");
            return VulkanTestSkipped;
        }
        for (const bool loose : {false, true}) {
            for (const bool parallel : {true, false}) Run(*device, parallel, loose);
        }
        PendingMoveRun(*device);
        AgcDriver::Graphics::RuntimeSwitches::Assign(AgcDriver::Graphics::RuntimeSwitch::NoParallelTableCompare, false);
        std::puts("image table large tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
