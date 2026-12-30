#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "ImageTableAbi.hpp"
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
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <spirv/unified1/spirv.hpp>

namespace {

using AgcDriver::Graphics::CompiledShader;
using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::ShaderResources;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Wide = 64;
constexpr std::uint32_t Narrow = 32;
constexpr std::uint32_t Height = 4;
constexpr std::uint32_t TextureBytes = Wide * Height * 4;
constexpr std::uint32_t Stride = 48;
constexpr std::uint32_t Records = 48;
constexpr std::uint32_t Lanes = 64;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t Type2D = 9;
constexpr std::size_t TexturesOffset = 65536;
constexpr std::size_t BlockBytes = TexturesOffset + 2 * 65536;
constexpr std::uint32_t Largest = 60;
constexpr std::uint32_t Written = 61;
constexpr std::uint32_t Depth = 62;
constexpr std::uint32_t Sized = 59;
constexpr std::uint32_t Tied = 58;
constexpr std::uint32_t Proved = 56;
constexpr std::size_t ArgumentsWord = 4096;

alignas(256) std::array<std::uint32_t, Records> Keys{};
alignas(256) std::array<std::uint32_t, Lanes * 4> Output{};
alignas(256) std::array<std::uint32_t, 32> Srt{};

alignas(256) constexpr std::array<std::uint32_t, 28> TableCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu,
    0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c8f08u, 0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u,
    0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 23> FetchCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e040280u, 0xf0008f08u, 0x00090401u,
    0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 23> FetchPairCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x9312b011u, 0xf42c0902u, 0x24000010u, 0x360200bfu, 0x7e040280u, 0xf1080308u, 0x00090401u,
    0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 23> SizeCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e040280u, 0xf0388308u, 0x00090402u,
    0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 23> MipSizeCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x9312b011u, 0xf42c0902u, 0x24000010u, 0x360200bfu, 0x7e040281u, 0xf0380308u, 0x00090402u,
    0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 7> StoreCode{
    0x7e020d00u, 0x082802f7u, 0x7e3c0300u, 0x7e3e0280u, 0xf0201108u, 0x0001141eu, 0xbf810000u,
};

constexpr std::uint32_t StoredPairBias = 0x200u;

alignas(256) constexpr std::array<std::uint32_t, 7> StorePairCode{
    0x4a2800ffu, StoredPairBias, 0x7e3c0300u, 0x7e3e0280u, 0xf0201108u, 0x0001141eu, 0xbf810000u,
};

constexpr std::array<std::uint32_t, 4> PointClamp{0x92u, (4u * 256u) << 12u, 0u, 0u};

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

std::array<std::uint32_t, 4> Image(const void* texels, std::uint32_t width, std::uint32_t format = Format32Float) {
    const auto address = AddressOf(texels);
    return {static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((width - 1u) & 3u) << 30u), ((width - 1u) >> 2u) | ((Height - 1u) << 14u) | (1u << 31u), 0xfacu | (Type2D << 28u)};
}

std::array<std::uint32_t, 4> Buffer(const void* base, std::uint32_t bytes) {
    const auto address = AddressOf(base);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

class Unreachable {
public:
    Unreachable() {
#ifdef _WIN32
        memory = VirtualAlloc(nullptr, TextureBytes, MEM_RESERVE, PAGE_NOACCESS);
#else
        void* mapped = mmap(nullptr, TextureBytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        memory = mapped == MAP_FAILED ? nullptr : mapped;
#endif
        Require(memory != nullptr, "image table variants: cannot reserve the unreachable surface");
    }

    ~Unreachable() {
#ifdef _WIN32
        VirtualFree(memory, 0, MEM_RELEASE);
#else
        munmap(memory, TextureBytes);
#endif
    }

    const float* Texels() const { return static_cast<const float*>(memory); }

private:
    void* memory = nullptr;
};

class GuestBlock {
public:
    explicit GuestBlock(std::size_t registered = BlockBytes) {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, 65536));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, PAGE_READWRITE, BlockBytes);
#else
        constexpr std::uintptr_t alignment = 65536;
        void* mapped = mmap(nullptr, BlockBytes + alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + alignment - 1) & ~(alignment - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + BlockBytes != begin + BlockBytes + alignment) munmap(reinterpret_cast<void*>(aligned + BlockBytes), begin + alignment - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, BlockBytes);
        }
#endif
        Require(block != nullptr, "image table variants: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, registered, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, BlockBytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, BlockBytes);
#else
        munmap(block, BlockBytes);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, BlockBytes);
#endif
    }

    std::uint32_t* Table() const { return reinterpret_cast<std::uint32_t*>(block); }
    float* Texels(std::uint32_t texture) const { return reinterpret_cast<float*>(block + TexturesOffset + static_cast<std::size_t>(texture) * TextureBytes); }

private:
    std::uint8_t* block = nullptr;
};

void SetRecord(const GuestBlock& table, std::uint32_t record, const float* texels, std::uint32_t width, std::uint32_t format = Format32Float) {
    auto* words = table.Table() + record * (Stride / 4u);
    std::fill(words, words + Stride / 4u, 0u);
    std::copy(PointClamp.begin(), PointClamp.end(), words);
    const auto image = Image(texels, width, format);
    std::copy(image.begin(), image.end(), words + 4);
}

void Fill(float* texels, float bias) {
    for (std::uint32_t texel = 0; texel < Wide * Height; ++texel) texels[texel] = bias + static_cast<float>(texel);
}

void FillTable(const GuestBlock& block) {
    for (std::uint32_t record = 0; record < Records; ++record) {
        Fill(block.Texels(record), 0.25f + static_cast<float>(record) * 100.0f);
        SetRecord(block, record, block.Texels(record), Wide);
    }
}

bool& HeapMode() {
    static bool heap = false;
    return heap;
}

ShaderRecompiler::RecompileResult Compile(AgcDriver::VulkanDevice& device, const GuestBlock& table, std::span<const std::uint32_t> code = TableCode, std::array<std::uint32_t, 3> partialThreads = {}, std::uint32_t pushBytes = 128) {
    const auto srtAddress = AddressOf(Srt.data());
    const std::array<std::uint32_t, 2> userData{static_cast<std::uint32_t>(srtAddress), static_cast<std::uint32_t>(srtAddress >> 32u)};
    const std::span<const std::uint32_t> words(table.Table(), Records * Stride / 4u);
    const std::array<ShaderRecompiler::MemoryRegion, 4> memory{{
        {AddressOf(code.data()), std::as_bytes(code)},
        {srtAddress, std::as_bytes(std::span(Srt))},
        {AddressOf(words.data()), std::as_bytes(words)},
        {AddressOf(Keys.data()), std::as_bytes(std::span(Keys))},
    }};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {true, false, false}, false, 1, partialThreads};
    const ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, AddressOf(code.data()), code, 0, {}},
        {64, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, pushBytes}
    };
    auto result = ShaderRecompiler::Recompile(request);
    const auto binding = std::find_if(result.bindings.begin(), result.bindings.end(), [](const ShaderRecompiler::DescriptorBinding& candidate) { return candidate.role == ShaderRecompiler::DescriptorRole::ImageTable; });
    Require(!HeapMode() || result.bindlessHeap, "image table variants (heap): the shader does not use the bindless heap");
    Require(HeapMode() || (binding != result.bindings.end() && binding->guestDescriptor.size() == static_cast<std::size_t>(Records) * 8u), "image table variants: the shader does not bind the whole table");
    return result;
}

void Store(AgcDriver::VulkanDevice& device, const float* texels, std::uint32_t width, std::span<const std::uint32_t> code = StoreCode, std::uint32_t format = Format32Float) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto image = Image(texels, width, format);
    std::copy(image.begin(), image.end(), userData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{AddressOf(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, AddressOf(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, AddressOf(code.data()));
    device.WaitIdle();
}

std::vector<std::uint32_t> Dispatch(AgcDriver::VulkanDevice& device, const ShaderRecompiler::RecompileResult& result, std::uint32_t record, const void* code = TableCode.data(), std::uint32_t dword = 0u) {
    Keys[0] = record;
    std::fill(Output.begin(), Output.end(), 0xdeadbeefu);
    device.Dispatch(result, 1, 1, 1, {}, AddressOf(code));
    device.WaitIdle();
    std::vector<std::uint32_t> red(Lanes);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) red[lane] = Output[lane * 4u + dword];
    return red;
}

std::vector<std::uint32_t> Row(const float* texels, std::uint32_t width) {
    std::vector<std::uint32_t> row(Lanes);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) row[lane] = std::bit_cast<std::uint32_t>(texels[lane * width / Lanes]);
    return row;
}

struct Variants {
    std::uint64_t surfaces;
    std::uint64_t substituted;
    std::uint64_t rejected;
};

Variants Since(const AgcDriver::Graphics::ImageTableReuseCounts& before) {
    const auto now = AgcDriver::Graphics::ImageTableReuses();
    return {now.variantSurfaces - before.variantSurfaces, now.variantSubstituted - before.variantSubstituted, now.variantRejected - before.variantRejected};
}

void Expect(const AgcDriver::Graphics::ImageTableReuseCounts& before, std::uint64_t surfaces, std::uint64_t substituted, std::uint64_t rejected, const std::string& what) {
    const auto step = Since(before);
    Require(step.surfaces == surfaces && step.substituted == substituted && step.rejected == rejected, "image table variants: " + what + ": " + std::to_string(step.surfaces) + " surfaces, " + std::to_string(step.substituted) + " substituted and " + std::to_string(step.rejected) + " rejected entries, expected " + std::to_string(surfaces) + ", " + std::to_string(substituted) + " and " + std::to_string(rejected));
}

void SetOutput() {
    const auto view = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    std::copy(view.begin(), view.end(), Srt.begin() + 8);
}

void Prepare(const GuestBlock& table) {
    FillTable(table);
    for (std::uint32_t key = 0; key < Records; ++key) Keys[key] = key;
    const auto srt = Buffer(table.Table(), Records * Stride);
    const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
    std::copy(srt.begin(), srt.end(), Srt.begin());
    std::copy(keys.begin(), keys.end(), Srt.begin() + 4);
    SetOutput();
}

void RunLargest(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    Prepare(block);
    SetRecord(block, 0, block.Texels(Largest), Wide);
    SetRecord(block, 1, block.Texels(Largest), Narrow);
    const auto result = Compile(device, block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto before = AgcDriver::Graphics::ImageTableReuses();
    Require(Dispatch(device, result, 1) == Row(block.Texels(Largest), Wide), "image table variants: with no write and no depth surface, the narrow variant did not borrow the largest one");
    Require(Dispatch(device, result, 0) == Row(block.Texels(Largest), Wide), "image table variants: the largest variant sampled the wrong texels");
    Require(Dispatch(device, result, 5) == Row(block.Texels(5), Wide), "image table variants: an entry outside the family sampled the wrong texels");
    Expect(before, 1, 3, 0, "three dispatches of two variants with no write and no depth surface");
}

void RunReused(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    Prepare(block);
    SetRecord(block, 0, block.Texels(Largest), Wide);
    SetRecord(block, 1, block.Texels(Largest), Narrow);
    const auto result = Compile(device, block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto before = AgcDriver::Graphics::ImageTableReuses();
    Require(Dispatch(device, result, 1) == Row(block.Texels(Largest), Wide), "image table variants: the narrow variant did not borrow the largest one");
    Require(Dispatch(device, result, 1) == Row(block.Texels(Largest), Wide), "image table variants: the narrow variant of a reused table did not borrow the largest one");
    const auto reused = AgcDriver::Graphics::ImageTableReuses().reused - before.reused;
    Require(reused != 0u, "image table variants: a table whose borrowing entry shares a cached representative was resolved again instead of reused");
    const auto step = Since(before);
    Require(step.substituted == 2u && step.rejected == 0u, "image table variants: two dispatches of a reused table with a borrowing entry: " + std::to_string(step.substituted) + " substituted and " + std::to_string(step.rejected) + " rejected entries, expected 2 and 0");
}

void RunReusedWritten(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    Prepare(block);
    SetRecord(block, 0, block.Texels(Written), Wide);
    SetRecord(block, 1, block.Texels(Written), Narrow);
    const auto result = Compile(device, block);
    Store(device, block.Texels(Written), Wide);
    std::vector<float> wide(Wide);
    for (std::uint32_t x = 0; x < Wide; ++x) wide[x] = -4.0f - static_cast<float>(x);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(Dispatch(device, result, 1) == Row(wide.data(), Wide), "image table variants: the narrow variant did not borrow the wide one written last");
    Store(device, block.Texels(Written), Narrow);
    std::vector<float> narrow(Narrow);
    for (std::uint32_t x = 0; x < Narrow; ++x) narrow[x] = -4.0f - static_cast<float>(x);
    Require(Dispatch(device, result, 0) == Row(narrow.data(), Narrow), "image table variants: after a write of the narrow variant, the wide variant of a remembered table did not borrow it");
}

std::uint64_t GuestBytes(const void* texels, std::uint32_t width) {
    std::array<std::uint32_t, 8> words{};
    const auto image = Image(texels, width);
    std::copy(image.begin(), image.end(), words.begin());
    return AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(words)).guestBytes;
}

void RunTied(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    Require(GuestBytes(block.Texels(Tied), Narrow) == GuestBytes(block.Texels(Tied), Wide), "image table variants: the narrow and the wide variant no longer have the same guest bytes");
    Prepare(block);
    Fill(block.Texels(Tied), 7000.25f);
    SetRecord(block, 0, block.Texels(Tied), Narrow);
    SetRecord(block, 1, block.Texels(Tied), Wide);
    const auto result = Compile(device, block);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto before = AgcDriver::Graphics::ImageTableReuses();
    const auto wide = Row(block.Texels(Tied), Wide);
    Require(Dispatch(device, result, 0) == wide, "image table variants: with the same guest bytes, the narrow variant ahead of the wide one did not borrow the wide one");
    Require(Dispatch(device, result, 1) == wide, "image table variants: with the same guest bytes, the wide variant behind the narrow one sampled the wrong texels");
    Expect(before, 1, 2, 0, "two dispatches of two variants with the same guest bytes");
}

void RunWritten(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    Prepare(block);
    SetRecord(block, 0, block.Texels(Written), Wide);
    SetRecord(block, 1, block.Texels(Written), Narrow);
    const auto result = Compile(device, block);
    Store(device, block.Texels(Written), Narrow);
    std::vector<float> stored(Narrow);
    for (std::uint32_t x = 0; x < Narrow; ++x) stored[x] = -4.0f - static_cast<float>(x);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto before = AgcDriver::Graphics::ImageTableReuses();
    Require(Dispatch(device, result, 0) == Row(stored.data(), Narrow), "image table variants: the wide variant did not borrow the narrow one written last");
    Require(Dispatch(device, result, 1) == Row(stored.data(), Narrow), "image table variants: the narrow variant written last sampled the wrong texels");
    Expect(before, 1, 2, 0, "two dispatches of two variants, the narrow one written last");
}

std::pair<std::size_t, std::size_t> FetchesAndReplacedColumns(std::span<const std::uint32_t> module) {
    constexpr std::size_t headerWords = 5;
    struct Definition {
        std::uint32_t opcode;
        std::uint32_t firstOperand;
    };
    std::map<std::uint32_t, Definition> definitions;
    std::size_t fetches = 0;
    std::size_t replaced = 0;
    for (std::size_t at = headerWords; at < module.size(); at += module[at] >> 16u) {
        const auto opcode = module[at] & 0xffffu;
        if (opcode == spv::OpSelect || opcode == spv::OpCompositeConstruct) definitions[module[at + 2u]] = {opcode, module[at + 3u]};
        if (opcode != spv::OpImageFetch) continue;
        ++fetches;
        const auto coordinate = definitions.find(module[at + 4u]);
        if (coordinate == definitions.end() || coordinate->second.opcode != spv::OpCompositeConstruct) continue;
        const auto column = definitions.find(coordinate->second.firstOperand);
        if (column != definitions.end() && column->second.opcode == spv::OpSelect) ++replaced;
    }
    return {fetches, replaced};
}

void RunFetch(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    Prepare(block);
    Fill(block.Texels(Sized), 6000.25f);
    SetRecord(block, 0, block.Texels(Sized), Wide);
    SetRecord(block, 1, block.Texels(Sized), Narrow);
    const auto result = Compile(device, block, FetchCode);
    const auto module = result.spirv.Copy();
    const auto [fetches, replaced] = FetchesAndReplacedColumns(module);
    Require(fetches != 0 && replaced == 0, "image table variants: a fetch past a borrowing entry's own extent is issued at another column instead of being left out");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::vector<std::uint32_t> texels(Lanes);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) texels[lane] = std::bit_cast<std::uint32_t>(block.Texels(Sized)[lane]);
    Require(Dispatch(device, result, 0, FetchCode.data()) == texels, "image table variants: a texel fetch from the largest variant read the wrong texels");
    std::fill(texels.begin() + Narrow, texels.end(), 0u);
    Require(Dispatch(device, result, 1, FetchCode.data()) == texels, "image table variants: a texel fetch from a borrowing entry did not read the texels inside its own width and zero past it");
}

void RunFetchPair(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    constexpr std::uint32_t format16Uint = 11u;
    constexpr std::uint32_t storedBias = 0x100u;
    Prepare(block);
    for (std::uint32_t record = 0; record < Records; ++record) SetRecord(block, record, block.Texels(record), Wide, format16Uint);
    SetRecord(block, 0, block.Texels(Sized), Wide, format16Uint);
    SetRecord(block, 1, block.Texels(Sized), Narrow, format16Uint);
    const std::span stored(reinterpret_cast<std::uint16_t*>(block.Texels(Sized)), Wide);
    for (std::uint32_t texel = 0; texel < Wide; ++texel) stored[texel] = static_cast<std::uint16_t>(storedBias + texel);
    const auto result = Compile(device, block, FetchPairCode);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto expectPairs = [&](std::uint32_t record, std::uint32_t width, std::uint32_t bias, const std::string& what) {
        for (std::uint32_t element = 0; element < 2u; ++element) {
            std::vector<std::uint32_t> texels(Lanes);
            for (std::uint32_t lane = 0; lane + 2u <= width; ++lane) texels[lane] = bias + (lane & ~1u) + element;
            Require(Dispatch(device, result, record, FetchPairCode.data(), element) == texels, "image table variants: element " + std::to_string(element) + " of a two-element fetch " + what);
        }
    };
    for (const auto [record, width] : {std::array{0u, Wide}, std::array{1u, Narrow}}) expectPairs(record, width, storedBias, "from the variant " + std::to_string(width) + " texels wide did not stop at its own width");
    Store(device, block.Texels(Sized), Narrow, StorePairCode, format16Uint);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    expectPairs(0u, Narrow, StoredPairBias, "from a wide entry that borrows the narrow one written last did not stop at the texture's width");
}

void RunSize(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    Prepare(block);
    SetRecord(block, 0, block.Texels(Sized), Wide);
    SetRecord(block, 1, block.Texels(Sized), Narrow);
    const auto result = Compile(device, block, SizeCode);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(Dispatch(device, result, 5, SizeCode.data()) == std::vector<std::uint32_t>(Lanes, Wide), "image table variants: an entry outside the family did not report its own width");
    Require(Dispatch(device, result, 0, SizeCode.data()) == std::vector<std::uint32_t>(Lanes, Wide), "image table variants: the largest variant did not report its own width");
    Require(Dispatch(device, result, 1, SizeCode.data()) == std::vector<std::uint32_t>(Lanes, Narrow), "image table variants: a borrowing entry did not report the width in its own T#");
    const auto reused = AgcDriver::Graphics::ImageTableReuses().reused;
    Require(Dispatch(device, result, 1, SizeCode.data()) == std::vector<std::uint32_t>(Lanes, Narrow), "image table variants: a borrowing entry of a reused table did not report the width in its own T#");
    Require(AgcDriver::Graphics::ImageTableReuses().reused != reused, "image table variants: a table whose entries are only asked for their size was resolved again instead of reused");
    Store(device, block.Texels(Sized), Narrow);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(Dispatch(device, result, 0, SizeCode.data()) == std::vector<std::uint32_t>(Lanes, Wide), "image table variants: a wide entry that borrows the narrow one written last did not report the width in its own T#");
}

void SetMipmappedRecord(const GuestBlock& table, std::uint32_t record, std::uint32_t width, std::uint32_t height) {
    SetRecord(table, record, table.Texels(0), Wide);
    auto* image = table.Table() + record * (Stride / 4u) + 4u;
    constexpr std::uint32_t format8Unorm = 1u;
    constexpr std::uint32_t standard64KB = 9u;
    constexpr std::uint32_t lastLevel = 8u;
    image[1] = (image[1] & 0xffu) | (format8Unorm << 20u) | (((width - 1u) & 3u) << 30u);
    image[2] = ((width - 1u) >> 2u) | ((height - 1u) << 14u) | (1u << 31u);
    image[3] = 0xfacu | (lastLevel << 16u) | (standard64KB << 20u) | (Type2D << 28u);
    image[5] = lastLevel << 4u;
}

void RunMipSize(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    Prepare(block);
    SetMipmappedRecord(block, 0, 256u, 256u);
    SetMipmappedRecord(block, 1, 256u, 128u);
    SetMipmappedRecord(block, 2, 64u, 256u);
    const auto result = Compile(device, block, MipSizeCode);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    for (const auto [record, width, height] : {std::array{0u, 128u, 128u}, std::array{1u, 128u, 64u}, std::array{2u, 32u, 128u}}) {
        static_cast<void>(Dispatch(device, result, record, MipSizeCode.data()));
        Require(Output[0] == width && Output[1] == height, "image table variants: mip 1 of variant " + std::to_string(record) + " reported " + std::to_string(Output[0]) + "x" + std::to_string(Output[1]) + ", its own T# holds " + std::to_string(width) + "x" + std::to_string(height));
    }
}

void RunDepth(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    Prepare(block);
    SetRecord(block, 0, block.Texels(Depth), Wide);
    SetRecord(block, 1, block.Texels(Depth), Narrow);
    const auto result = Compile(device, block);
    const auto context = device.graphicsContext();
    AgcDriver::Graphics::DepthSurfaceView(context, AgcDriver::Graphics::DepthTarget{AddressOf(block.Texels(Depth)), 0, {Narrow, Height}, VK_FORMAT_D32_SFLOAT, 1.0f, 0, 0});
    Require(AgcDriver::Graphics::ActiveDepthExtent(device.Device(), AddressOf(block.Texels(Depth))).has_value(), "image table variants: the depth surface is not active");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto before = AgcDriver::Graphics::ImageTableReuses();
    const auto wide = Dispatch(device, result, 0);
    const auto narrow = Dispatch(device, result, 1);
    Require(wide == narrow, "image table variants: the two variants of a surface under a depth surface sampled different texels");
    Require(wide != Row(block.Texels(Depth), Wide), "image table variants: the wide variant sampled guest memory instead of the depth surface");
    for (std::uint32_t lane = Narrow; lane < Lanes; ++lane) Require(wide[lane] == wide[Narrow - 1u], "image table variants: the wide variant under a narrow depth surface did not clamp to the depth surface extent");
    Expect(before, 1, 2, 0, "two dispatches of two variants under an active depth surface");
    AgcDriver::Graphics::ClearDepthSurfaces(device.Device());
}

void RunRejected(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    const Unreachable surface;
    Prepare(block);
    SetRecord(block, 0, surface.Texels(), Wide);
    SetRecord(block, 1, surface.Texels(), Narrow);
    const auto result = Compile(device, block);
    AgcDriver::Graphics::DepthSurfaceView(device.graphicsContext(), AgcDriver::Graphics::DepthTarget{AddressOf(surface.Texels()), 0, {Wide, Height}, VK_FORMAT_D32_SFLOAT, 1.0f, 0, 0});
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto before = AgcDriver::Graphics::ImageTableReuses();
    static_cast<void>(Dispatch(device, result, 1));
    Expect(before, 1, 0, 1, "a narrow variant whose representative is not mapped");
    AgcDriver::Graphics::ClearDepthSurfaces(device.Device());
}

ShaderRecompiler::RecompileResult ProofProgram(const float* variants, const float* other) {
    namespace Abi = ShaderRecompiler::ImageTableAbi;
    using ShaderRecompiler::DescriptorKind;
    using ShaderRecompiler::DescriptorRole;
    constexpr std::uint32_t count = 3;
    constexpr auto bindingCount = static_cast<std::uint32_t>(ShaderRecompiler::RuntimeAbi::Binding::Count);
    ShaderRecompiler::RecompileResult program;
    ShaderRecompiler::DescriptorBinding map{};
    map.kind = DescriptorKind::StorageBuffer;
    map.role = DescriptorRole::ImageTableMap;
    map.binding = static_cast<std::uint32_t>(ShaderRecompiler::RuntimeAbi::Stage::Main) * bindingCount + static_cast<std::uint32_t>(ShaderRecompiler::RuntimeAbi::Binding::ImageTableMap);
    map.count = 1;
    map.guestDescriptor.assign(Abi::HeaderWords + count, 0u);
    map.guestDescriptor[Abi::HeaderVersion] = Abi::Version;
    map.guestDescriptor[Abi::HeaderElementCount] = count;
    map.guestDescriptor[Abi::HeaderElementFaults] = Abi::HeaderWords;
    map.guestDescriptor[Abi::HeaderSamplerFaults] = Abi::HeaderWords + count;
    program.bindings.push_back(map);
    ShaderRecompiler::DescriptorBinding images{};
    images.kind = DescriptorKind::SampledImage;
    images.role = DescriptorRole::ImageTable;
    images.binding = ShaderRecompiler::RuntimeAbi::ImageTableBinding;
    images.count = count;
    const std::array<std::array<std::uint32_t, 4>, count> entries{Image(variants, Narrow), Image(variants, Wide), Image(other, Wide)};
    for (const auto& entry : entries) {
        images.guestDescriptor.insert(images.guestDescriptor.end(), entry.begin(), entry.end());
        images.guestDescriptor.insert(images.guestDescriptor.end(), 4u, 0u);
    }
    images.imageShapes.assign(count, ShaderRecompiler::DescriptorImageShape::Image2D);
    images.imageDepthCompare.assign(count, false);
    images.imageSamplers.assign(count, 0u);
    program.bindings.push_back(std::move(images));
    return program;
}

void RunProof(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    Fill(block.Texels(Proved), 9000.25f);
    Fill(block.Texels(Proved + 1u), 9500.25f);
    const auto program = ProofProgram(block.Texels(Proved), block.Texels(Proved + 1u));
    const CompiledShader shader{ShaderStage::Compute, &program, 0};
    const auto context = device.graphicsContext();
    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::unique_ptr<ShaderResources> resources;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        resources = std::make_unique<ShaderResources>(context, shader);
        Require(resources->Reusable(), "image table variants: a set over a table with a borrowing entry is not reusable");
        Require(resources->SampledTextures().size() == 2u, "image table variants: a set over two surfaces and a borrowing entry holds " + std::to_string(resources->SampledTextures().size()) + " textures");
        const auto entries = AgcDriver::Graphics::TextureCacheUsage().sampledEntries;
        const bool walked = resources->Revalidate(shader);
        Require(AgcDriver::Graphics::TextureCacheUsage().sampledEntries == entries, "image table variants: the full walk looked up the own extent of a borrowing entry");
        Require(walked, "image table variants: the full walk over a table with a borrowing entry failed");
    }
    AgcDriver::Graphics::DepthSurfaceView(context, AgcDriver::Graphics::DepthTarget{AddressOf(block.Texels(Proved)), 0, {Narrow, Height}, VK_FORMAT_D32_SFLOAT, 1.0f, 0, 0});
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(!resources->Revalidate(shader), "image table variants: a set whose borrowing entry moved to another representative proved current");
        resources.reset();
    }
    device.WaitIdle();
    AgcDriver::Graphics::ClearDepthSurfaces(device.Device());
}

void RunThreadDimensions(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    Prepare(block);
    const auto result = Compile(device, block, TableCode, {~0u, ~0u, ~0u}, 0u);
    const auto table = std::find_if(result.bindings.begin(), result.bindings.end(), [](const ShaderRecompiler::DescriptorBinding& binding) { return binding.role == ShaderRecompiler::DescriptorRole::ImageTable; });
    const auto data = std::find_if(result.bindings.begin(), result.bindings.end(), [](const ShaderRecompiler::DescriptorBinding& binding) { return binding.role == ShaderRecompiler::DescriptorRole::ShaderData; });
    Require(data != result.bindings.end() && table < data, "image table variants: the thread-dimension shader does not bind its ShaderData after its image table");
    auto* arguments = block.Table() + ArgumentsWord;
    std::fill(arguments, arguments + 4, 0u);
    for (const std::uint32_t threads : {Lanes, Lanes / 2u + 3u}) {
        arguments[0] = threads;
        arguments[1] = 1u;
        arguments[2] = 1u;
        Keys[0] = 5u;
        std::fill(Output.begin(), Output.end(), 0xdeadbeefu);
        device.DispatchIndirect(result, AddressOf(arguments), {}, AddressOf(TableCode.data()), nullptr, nullptr, {Lanes, 1u, 1u});
        device.WaitIdle();
        const auto expected = Row(block.Texels(5), Wide);
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            const auto red = Output[lane * 4u];
            if (lane < threads) Require(red == expected[lane], "image table variants: a thread-dimension dispatch of " + std::to_string(threads) + " threads sampled the wrong texel in lane " + std::to_string(lane));
            else Require(red == 0xdeadbeefu, "image table variants: a thread-dimension dispatch of " + std::to_string(threads) + " threads ran lane " + std::to_string(lane));
        }
    }
}

void RunRawHeap(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    Prepare(block);
    SetRecord(block, 0, block.Texels(Written), Wide);
    SetRecord(block, 1, block.Texels(Written), Narrow);
    const auto result = Compile(device, block);
    const auto stale = Dispatch(device, result, 0);
    Store(device, block.Texels(Written), Narrow);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto address = AddressOf(block.Texels(Written));
    const auto narrowBytes = GuestBytes(block.Texels(Written), Narrow);
    static_cast<void>(AgcDriver::Graphics::StorageTexture::TakeOrderedSkipCounts());
    const auto fresh = Dispatch(device, result, 0);
    const auto ordered = AgcDriver::Graphics::StorageTexture::TakeOrderedSkipCounts();
    const bool stillPending = AgcDriver::Graphics::StorageTexture::FindPending(address, narrowBytes) != nullptr;
    Require(fresh != stale, "image table variants (heap): the wide entry over a narrow image's pending write read the bytes from before the write");
    Require(stillPending || ordered.flushes != 0u, "image table variants (heap): the wide entry waited for the narrow image's results to be stored back");
    if (stillPending) static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(address, narrowBytes, nullptr, "image table variants heap reference"));
    device.WaitIdle();
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto reference = Dispatch(device, result, 0);
    Require(fresh == reference, "image table variants (heap): the wide entry's texels differ from the stored bytes read through its own layout");
    std::printf("image table variants (heap): a wide entry over a narrow image's pending write reads its bytes through its own layout, fresh and without a CPU wait (%s)\n", stillPending ? "composed on the GPU" : "store-back recorded in GPU order");
}

void RunTests(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    RunTied(device, block);
    RunProof(device, block);
    RunLargest(device, block);
    RunReused(device, block);
    RunWritten(device, block);
    RunReusedWritten(device, block);
    RunFetch(device, block);
    RunFetchPair(device, block);
    RunSize(device, block);
    RunMipSize(device, block);
    RunDepth(device, block);
    RunRejected(device, block);
    RunThreadDimensions(device, block);
}

}

int main(int argc, char** argv) {
    HeapMode() = argc > 1 && std::string_view(argv[1]) == "--heap";
#ifdef _WIN32
    _putenv_s("APS5_NO_FAST_REVALIDATE", "1");
#else
    setenv("APS5_NO_FAST_REVALIDATE", "1", 1);
#endif
    try {
        GuestBlock block;
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (HeapMode() && !device->BindlessImagesEnabled()) {
            const auto& reason = device->BindlessUnsupportedReason();
            Require(!reason.empty(), "image table variants (heap): a supported device failed to initialize the bindless heap");
            std::printf("image table variants (heap): skipped, the device lacks %s\n", reason.c_str());
            return VulkanTestSkipped;
        }
        if (HeapMode() && device->DriverId() == VK_DRIVER_ID_MESA_LLVMPIPE) {
            std::puts("image table variants (heap): skipped, unproven on CPU Vulkan (llvmpipe): it faults on a raw-address load that no invocation takes (issue #29543)");
            return VulkanTestSkipped;
        }
        if (HeapMode()) {
            RunRawHeap(*device, block);
            return 0;
        }
        RunTests(*device, block);
        std::puts("image table variants tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
