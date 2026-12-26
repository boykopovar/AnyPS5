#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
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
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace {

using namespace AgcDriver::Graphics;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Size = 2048;
constexpr std::uint32_t Levels = 8;
constexpr std::uint32_t MinLodLevel = 2;
constexpr std::uint32_t BaseLevel = 2;
constexpr std::uint32_t BaseLevelShift = 12;
constexpr std::uint32_t SwizzleShift = 20;
constexpr std::uint32_t Swizzle64KbRX = 27;
constexpr std::uint32_t FormatBc1Unorm = 169;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Type2DArray = 13;
constexpr std::size_t BlockAlignment = 65536;
constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t ClampEdge = 2;
constexpr std::uint32_t OutputOffset = 4096;

alignas(256) constexpr std::array<std::uint32_t, 12> SampleCode{
    0x1614008c, 0xe03c1000, 0x8000010a, 0xbf8c3f70, 0xf09c0f08, 0x00820402, 0xbf8c3f70,
    0x34160084, 0xe0781000, 0x8001040b, 0xbf810000, 0xbf810000,
};
alignas(256) constexpr auto SampleArrayCode = [] {
    auto code = SampleCode;
    code[4] = 0xf09c0f28;
    code[5] = 0x00820401;
    return code;
}();

std::array<std::uint32_t, 8> Descriptor(std::uint64_t address, std::uint32_t minLodLevel) {
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | ((minLodLevel * 256u) << 8u) | (FormatBc1Unorm << 20u) | (((Size - 1u) & 3u) << 30u),
        ((Size - 1u) >> 2u) | ((Size - 1u) << 14u),
        0xfacu | ((Levels - 1u) << 16u) | (Type2D << 28u),
        0u,
        (Levels - 1u) << 4u,
        0u,
        0u,
    };
}

std::array<std::uint32_t, 8> BaseLevelDescriptor(std::uint64_t address, std::uint32_t baseLevel) {
    auto words = Descriptor(address, 0u);
    words[3] |= baseLevel << BaseLevelShift;
    return words;
}

std::array<std::uint32_t, 8> SecondSliceDescriptor(std::uint64_t address) {
    auto words = Descriptor(address, 0u);
    words[3] = 0xfacu | (Type2DArray << 28u);
    words[4] = 1u | (1u << 16u);
    words[5] = 0u;
    return words;
}

std::uint64_t ResidentEnd(const SurfaceGeometry& geometry, std::uint32_t firstLevel) {
    std::uint64_t end = 0;
    for (std::size_t level = firstLevel; level < geometry.mips.size(); ++level) end = std::max(end, geometry.mips[level].tiledOffset + geometry.mips[level].tiledSize);
    return end;
}

void CheckResidency() {
    constexpr std::uint64_t Address = 0x10000000ull;
    const auto clamped = DecodeTextureResource(Descriptor(Address, MinLodLevel));
    const auto geometry = DescribeSurface(clamped);
    const auto residency = MinLodResidentLevels(clamped);
    Require(residency.has_value() && residency->levels == MinLodLevel, "min LOD residency: a 2D T# with MIN_LOD 2 and base level 0 does not leave its levels 0 and 1 out");
    Require(residency->bytes == ResidentEnd(geometry, MinLodLevel) && residency->bytes <= geometry.mips[MinLodLevel - 1u].tiledOffset && residency->bytes < geometry.guestBytes, "min LOD residency: the resident bytes are not the levels from 2 on, which end before level 1 starts");
    Require(!MinLodResidentLevels(DecodeTextureResource(Descriptor(Address, 0u))).has_value(), "min LOD residency: a T# without a MIN_LOD clamp left levels out");
    auto based = clamped;
    based.baseLevel = 1;
    Require(!MinLodResidentLevels(based).has_value(), "min LOD residency: a T# with a base level above 0 left levels out");
    auto compressed = clamped;
    compressed.dccAddress = Address + geometry.guestBytes;
    Require(!MinLodResidentLevels(compressed).has_value(), "min LOD residency: a T# with DCC metadata left levels out");
}

void CheckBaseLevelBytes() {
    constexpr std::uint64_t Address = 0x10000000ull;
    const auto based = DecodeTextureResource(BaseLevelDescriptor(Address, BaseLevel));
    const auto geometry = DescribeSurface(based);
    const auto bytes = BaseLevelGuestBytes(based);
    Require(bytes.has_value() && *bytes == ResidentEnd(geometry, BaseLevel) && *bytes <= geometry.mips[BaseLevel - 1u].tiledOffset, "base level bytes: a 2D T# with BASE_LEVEL 2 does not end its guest bytes before level 1 starts");
    Require(!BaseLevelGuestBytes(DecodeTextureResource(BaseLevelDescriptor(Address, 0u))).has_value(), "base level bytes: a T# with BASE_LEVEL 0 left levels out");
    const auto tiled = [&](std::uint32_t baseLevel) {
        auto words = BaseLevelDescriptor(Address, baseLevel);
        words[3] |= Swizzle64KbRX << SwizzleShift;
        return DecodeTextureResource(words);
    };
    const auto tiledGeometry = DescribeSurface(tiled(BaseLevel));
    const auto tiledBytes = BaseLevelGuestBytes(tiled(BaseLevel));
    Require(tiledBytes.has_value() && *tiledBytes == ResidentEnd(tiledGeometry, BaseLevel) && *tiledBytes <= tiledGeometry.mips[BaseLevel - 1u].tiledOffset, "base level bytes: a tiled 2D T# with BASE_LEVEL 2 does not end its guest bytes before level 1 starts");
    Require(tiledGeometry.mips[Levels - 2u].tail && !BaseLevelGuestBytes(tiled(Levels - 1u)).has_value(), "base level bytes: a T# whose base level lies in the mip tail left out the levels that share the tail");
    auto compressed = based;
    compressed.dccAddress = Address + geometry.guestBytes;
    Require(!BaseLevelGuestBytes(compressed).has_value(), "base level bytes: a T# with DCC metadata left levels out");
    auto layered = based;
    layered.dimension = TextureDimension::k2DArray;
    layered.depthOrLastArray = 1;
    Require(!BaseLevelGuestBytes(layered).has_value(), "base level bytes: a T# with two slices, whose second slice lies behind level 0 of the first, left levels out");
}

class GuestBlock {
public:
    explicit GuestBlock(std::size_t requested) : bytes((requested + BlockAlignment - 1u) / BlockAlignment * BlockAlignment) {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, BlockAlignment));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
        void* mapped = mmap(nullptr, bytes + BlockAlignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + BlockAlignment - 1) & ~(static_cast<std::uintptr_t>(BlockAlignment) - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + bytes != begin + bytes + BlockAlignment) munmap(reinterpret_cast<void*>(aligned + bytes), begin + BlockAlignment - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
        }
#endif
        Require(block != nullptr, "min LOD residency: cannot allocate the guest block");
        GuestAllocations::GuestAllocationsInvalidate_nid_postfix(reinterpret_cast<std::uintptr_t>(block), bytes);
        GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, bytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, bytes);
#else
        if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, bytes);
        munmap(block, bytes);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* Data() { return block; }
    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block)); }

private:
    std::uint8_t* block = nullptr;
    std::size_t bytes = 0;
};

void CheckCache(const Context& context, GuestBlock& block) {
    const auto clampedWords = Descriptor(block.Address(), MinLodLevel);
    const auto wholeWords = Descriptor(block.Address(), 0u);
    const auto geometry = DescribeSurface(DecodeTextureResource(clampedWords));
    const auto excluded = static_cast<std::size_t>(geometry.mips[0].tiledOffset);
    const auto lookup = [&](const std::array<std::uint32_t, 8>& words) {
        AgcDriver::GuestMemory::BumpCollectEpoch();
        return CachedSampledTexture(context, words);
    };
    ClearCachedTextures(context.device);
    std::memset(block.Data(), 0x5a, static_cast<std::size_t>(geometry.guestBytes));
    const auto clamped = lookup(clampedWords);
    const auto whole = lookup(wholeWords);
    Require(clamped != nullptr && whole != nullptr && clamped != whole, "min LOD residency: the clamped and the unclamped T# were not sampled as two textures");
    Require(lookup(clampedWords) == clamped && lookup(wholeWords) == whole, "min LOD residency: an unchanged texture was not reused");
    block.Data()[excluded] ^= 0xffu;
    Require(lookup(clampedWords) == clamped, "min LOD residency: a CPU store into level 0, below the T#'s MIN_LOD, replaced the clamped texture, which never samples that level");
    const auto wholeAfter = lookup(wholeWords);
    Require(wholeAfter != nullptr && wholeAfter != whole, "min LOD residency: a CPU store into level 0 did not replace the texture that samples it");
    block.Data()[0] ^= 0xffu;
    const auto clampedAfter = lookup(clampedWords);
    Require(clampedAfter != nullptr && clampedAfter != clamped, "min LOD residency: a CPU store into a level the clamped texture samples did not replace it");
    Require(lookup(clampedWords) == clampedAfter, "min LOD residency: the replaced clamped texture was not reused");
    ClearCachedTextures(context.device);
}

void CheckBaseLevelCache(const Context& context, GuestBlock& block) {
    const auto words = BaseLevelDescriptor(block.Address(), BaseLevel);
    const auto geometry = DescribeSurface(DecodeTextureResource(words));
    const auto lookup = [&] {
        AgcDriver::GuestMemory::BumpCollectEpoch();
        return CachedSampledTexture(context, words);
    };
    ClearCachedTextures(context.device);
    std::memset(block.Data(), 0x5a, static_cast<std::size_t>(geometry.guestBytes));
    const auto first = lookup();
    Require(first != nullptr && lookup() == first, "base level bytes: an unchanged texture was not reused");
    for (std::uint32_t level = 0; level < BaseLevel; ++level) {
        block.Data()[geometry.mips[level].tiledOffset] ^= 0xffu;
        Require(lookup() == first, "base level bytes: a CPU store into level " + std::to_string(level) + ", which a T# with BASE_LEVEL 2 cannot reach, replaced its texture");
    }
    block.Data()[geometry.mips[BaseLevel].tiledOffset] ^= 0xffu;
    const auto second = lookup();
    Require(second != nullptr && second != first, "base level bytes: a CPU store into the base level did not replace the texture");
    ClearCachedTextures(context.device);
}

void CheckBaseLevelChange(const Context& context, GuestBlock& block) {
    const auto narrowWords = BaseLevelDescriptor(block.Address(), BaseLevel);
    const auto wholeWords = BaseLevelDescriptor(block.Address(), 0u);
    const auto geometry = DescribeSurface(DecodeTextureResource(wholeWords));
    const auto narrowBytes = ResidentEnd(geometry, BaseLevel);
    const auto lookup = [&](const std::array<std::uint32_t, 8>& words, std::uint64_t expected, const std::string& step) {
        AgcDriver::GuestMemory::BumpCollectEpoch();
        const auto before = SampledSnapshotBytes();
        const auto texture = CachedSampledTexture(context, words);
        const auto read = SampledSnapshotBytes() - before;
        Require(texture != nullptr && read == expected, "base level change: " + step + " read " + std::to_string(read) + " guest bytes instead of " + std::to_string(expected));
        return texture;
    };
    const auto storeLargestLevel = [&] { block.Data()[geometry.mips[0].tiledOffset] ^= 0xffu; };
    ClearCachedTextures(context.device);
    std::memset(block.Data(), 0x5a, static_cast<std::size_t>(geometry.guestBytes));
    const auto narrow = lookup(narrowWords, narrowBytes, "the first view from level 2");
    storeLargestLevel();
    const auto whole = lookup(wholeWords, geometry.guestBytes, "a view from level 0 after the store into it");
    Require(lookup(narrowWords, 0u, "the view from level 2 after a view from level 0") == narrow, "base level change: going back to level 2 replaced its texture");
    storeLargestLevel();
    Require(lookup(narrowWords, 0u, "the view from level 2 after a second store into level 0") == narrow, "base level change: a store into level 0 replaced the view from level 2");
    const auto wholeAfter = lookup(wholeWords, geometry.guestBytes, "a view from level 0 after its level was stored while level 2 was viewed");
    Require(wholeAfter != whole, "base level change: a view from level 0 kept the texture made before the store into level 0");
    block.Data()[0] ^= 0xffu;
    static_cast<void>(lookup(wholeWords, geometry.guestBytes, "a view from level 0 after a store into the mip tail"));
    Require(lookup(narrowWords, narrowBytes, "the view from level 2 after a store into the mip tail") != narrow, "base level change: a store into the mip tail did not replace the view from level 2");
    ClearCachedTextures(context.device);
}

std::array<std::uint32_t, 4> BufferDescriptor(std::uint64_t address, std::uint32_t bytes) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

ShaderRecompiler::RecompileResult CompileSample(const AgcDriver::VulkanDevice& device, const GuestBlock& buffers, std::span<const std::uint32_t> code, const std::array<std::uint32_t, 8>& texture) {
    std::vector<std::uint32_t> userData(24, 0u);
    const auto input = BufferDescriptor(buffers.Address(), Threads * 12u);
    const auto output = BufferDescriptor(buffers.Address() + OutputOffset, Threads * 16u);
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    userData[16] = ClampEdge | (ClampEdge << 3u) | (ClampEdge << 6u);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void CheckFastReuse(const AgcDriver::VulkanDevice& device, const Context& context, GuestBlock& block, const std::array<std::uint32_t, 8>& texture, const std::string& name) {
    GuestBlock buffers(BlockAlignment);
    std::memset(buffers.Data(), 0, BlockAlignment);
    const auto program = CompileSample(device, buffers, SampleCode, texture);
    const CompiledShader shader{ShaderStage::Compute, &program, 0};
    ClearCachedTextures(context.device);
    AgcDriver::GuestMemory::CollectWritesUncached(block.Address(), static_cast<std::size_t>(DescribeSurface(DecodeTextureResource(texture)).guestBytes));
    const auto first = std::make_shared<ShaderResources>(context, shader);
    const auto& outcomes = ThreadLookupOutcomes().counts;
    const auto before = outcomes[LookupOutcomes::SampledFast];
    const auto second = std::make_shared<ShaderResources>(context, shader);
    Require(first->SampledTextures().size() == 1 && second->SampledTextures().size() == 1 && second->SampledTextures().front() == first->SampledTextures().front(), name + ": two builds over an unchanged texture do not share it");
    Require(outcomes[LookupOutcomes::SampledFast] == before + 1u, name + ": the second build took the full texture lookup instead of the recorded entry");
    ClearCachedTextures(context.device);
}

void CheckViewedSliceStore(const AgcDriver::VulkanDevice& device, const Context& context) {
    const auto geometry = DescribeSurface(DecodeTextureResource(SecondSliceDescriptor(0x10000000ull)));
    GuestBlock block(static_cast<std::size_t>(geometry.guestBytes));
    GuestBlock buffers(BlockAlignment);
    std::memset(block.Data(), 0x5a, static_cast<std::size_t>(geometry.guestBytes));
    std::memset(buffers.Data(), 0, BlockAlignment);
    const auto program = CompileSample(device, buffers, SampleArrayCode, SecondSliceDescriptor(block.Address()));
    const CompiledShader shader{ShaderStage::Compute, &program, 0};
    ClearCachedTextures(context.device);
    AgcDriver::GuestMemory::CollectWritesUncached(block.Address(), static_cast<std::size_t>(geometry.guestBytes));
    const auto first = std::make_shared<ShaderResources>(context, shader);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    block.Data()[geometry.GuestLayerOffset(1u)] ^= 0xffu;
    const auto second = std::make_shared<ShaderResources>(context, shader);
    Require(first->SampledTextures().size() == 1 && second->SampledTextures().size() == 1, "second slice of an array: a build does not sample one texture");
    Require(second->SampledTextures().front() != first->SampledTextures().front(), "second slice of an array: a build after a store into the viewed slice kept the texture made before it");
    ClearCachedTextures(context.device);
}

void CheckBaseLevelGuard(const Context& context, GuestBlock& block) {
    const auto words = BaseLevelDescriptor(block.Address(), BaseLevel);
    const auto geometry = DescribeSurface(DecodeTextureResource(words));
    ClearCachedTextures(context.device);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto texture = CachedSampledTexture(context, words);
    Require(texture != nullptr && CachedSampledTexture(context, words) == texture, "base level guard: an unchanged texture was not reused");
    const auto minLodWords = Descriptor(block.Address(), MinLodLevel);
    const auto minLod = CachedSampledTexture(context, minLodWords);
    Require(minLod != nullptr && CachedSampledTexture(context, minLodWords) == minLod, "base level guard: an unchanged texture with a minimum LOD was not reused");
    ColorTarget target{};
    target.extent = {64, 64};
    target.samples = 1;
    target.coverageSamples = 4;
    target.fmaskAddress = block.Address() + geometry.mips[0].tiledOffset + BlockAlignment;
    GuardOneFragmentFmask(context, target);
    Require(CachedSampledTexture(context, minLodWords) == minLod, "base level guard: a level a minimum LOD hides, held by a multisampled target, ended the reuse of its texture");
    bool refused = false;
    try {
        static_cast<void>(CachedSampledTexture(context, words));
    } catch (const std::runtime_error& error) {
        refused = std::string(error.what()).find("FMASK") != std::string::npos;
        if (!refused) throw;
    }
    Require(refused, "base level guard: a remembered lookup accepted a surface whose level 0 a multisampled target holds only on the host");
    ClearCachedTextures(context.device);
}

}

int main() {
#ifdef _WIN32
    _putenv_s("APS5_PROFILE_DRAW", "1");
#else
    setenv("APS5_PROFILE_DRAW", "1", 1);
#endif
    try {
        CheckResidency();
        CheckBaseLevelBytes();
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto context = device->graphicsContext();
        if (!context.textureCompressionBC || (!context.imageViewMinLod && !context.shaderImageMinLod)) {
            std::puts("skipped, the device has no BC texture compression or minimum LOD clamp");
            return VulkanTestSkipped;
        }
        GuestBlock block(static_cast<std::size_t>(DescribeSurface(DecodeTextureResource(Descriptor(0x10000000ull, 0u))).guestBytes));
        CheckCache(context, block);
        CheckBaseLevelCache(context, block);
        CheckBaseLevelChange(context, block);
        CheckFastReuse(*device, context, block, Descriptor(block.Address(), 0u), "whole texture");
        CheckFastReuse(*device, context, block, BaseLevelDescriptor(block.Address(), BaseLevel), "texture viewed from level 2");
        CheckFastReuse(*device, context, block, Descriptor(block.Address(), MinLodLevel), "texture with a minimum LOD");
        CheckViewedSliceStore(*device, context);
        CheckBaseLevelGuard(context, block);
        std::puts("min LOD residency tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
