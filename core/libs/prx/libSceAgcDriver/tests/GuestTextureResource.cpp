#include "AllocationCounter.hpp"
#include "GraphicsTests.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "RdnaDecoder/RdnaDescriptorFormat.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

using namespace AgcDriver::Graphics;
using Shape = ShaderRecompiler::DescriptorImageShape;

struct Fields {
    std::uint64_t base40 = 0x123456ull;
    std::uint32_t minLod = 0;
    std::uint32_t format = 56;
    std::uint32_t width = 16;
    std::uint32_t height = 16;
    std::uint32_t dstSelX = 4;
    std::uint32_t dstSelY = 5;
    std::uint32_t dstSelZ = 6;
    std::uint32_t dstSelW = 7;
    std::uint32_t baseLevel = 0;
    std::uint32_t lastLevel = 0;
    std::uint32_t tileModeRaw = 0x00;
    std::uint32_t bcSwizzle = 0;
    std::uint32_t typeRaw = 9;
    std::uint32_t depth = 0;
    std::uint32_t baseArray = 0;
    std::uint32_t arrayPitch = 0;
    std::uint32_t maxMip = 0;
    std::uint32_t minLodWarn = 0;
    std::uint32_t perfMod = 0;
    bool cornerSample = false;
    bool mipStatsCntEn = false;
    bool prtDefColor = false;
    std::uint32_t mipStatsCntId = 0;
    bool msaaDepth = false;
    std::uint32_t maxUncompBlkSize = 0;
    std::uint32_t maxCompBlkSize = 0;
    bool metaPipeAligned = false;
    bool writeCompress = false;
    bool metaCompress = false;
    bool dccAlphaPos = false;
    bool dccColorTransf = false;
    std::uint64_t metaAddr = 0;
};

std::array<std::uint32_t, 8> pack(const Fields& f) {
    std::array<std::uint32_t, 8> words{};
    const auto widthMinus1 = f.width - 1u;
    const auto heightMinus1 = f.height - 1u;
    words[0] = static_cast<std::uint32_t>(f.base40 & 0xffffffffull);
    words[1] = static_cast<std::uint32_t>((f.base40 >> 32u) & 0xffull)
        | ((f.minLod & 0xfffu) << 8u)
        | ((f.format & 0x1ffu) << 20u)
        | ((widthMinus1 & 0x3u) << 30u);
    words[2] = ((widthMinus1 >> 2u) & 0xfffu) | ((heightMinus1 & 0x3fffu) << 14u);
    words[3] = (f.dstSelX & 0x7u) | ((f.dstSelY & 0x7u) << 3u) | ((f.dstSelZ & 0x7u) << 6u) | ((f.dstSelW & 0x7u) << 9u)
        | ((f.baseLevel & 0xfu) << 12u) | ((f.lastLevel & 0xfu) << 16u) | ((f.tileModeRaw & 0x1fu) << 20u)
        | ((f.bcSwizzle & 0x7u) << 25u) | ((f.typeRaw & 0xfu) << 28u);
    words[4] = (f.depth & 0x1fffu) | ((f.baseArray & 0x1fffu) << 16u);
    words[5] = (f.arrayPitch & 0xfu) | ((f.maxMip & 0xfu) << 4u) | ((f.minLodWarn & 0xfffu) << 8u)
        | ((f.perfMod & 0x7u) << 20u) | ((f.cornerSample ? 1u : 0u) << 23u) | ((f.mipStatsCntEn ? 1u : 0u) << 25u)
        | ((f.prtDefColor ? 1u : 0u) << 26u);
    words[6] = (f.mipStatsCntId & 0xffu) | ((f.msaaDepth ? 1u : 0u) << 10u) | ((f.maxUncompBlkSize & 0x3u) << 15u)
        | ((f.maxCompBlkSize & 0x3u) << 17u) | ((f.metaPipeAligned ? 1u : 0u) << 19u) | ((f.writeCompress ? 1u : 0u) << 20u)
        | ((f.metaCompress ? 1u : 0u) << 21u) | ((f.dccAlphaPos ? 1u : 0u) << 22u) | ((f.dccColorTransf ? 1u : 0u) << 23u)
        | static_cast<std::uint32_t>((f.metaAddr & 0xffull) << 24u);
    words[7] = static_cast<std::uint32_t>(f.metaAddr >> 8u);
    return words;
}

template<typename TAction>
void reject(TAction action, std::string_view reason) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        Require(std::string_view(error.what()).find(reason) != std::string_view::npos, std::string("unexpected guest texture test error: ") + error.what());
        return;
    }
    throw std::runtime_error(std::string("expected guest texture rejection: ") + std::string(reason));
}

void rejectFields(const Fields& f, std::string_view reason) {
    const auto words = pack(f);
    reject([&] { DecodeTextureResource(words); }, reason);
}

}

static void RunRememberedRejectionTests() {
    Fields invalid;
    invalid.cornerSample = true;
    const auto invalidWords = pack(invalid);
    std::string thrown;
    try {
        DecodeTextureResource(invalidWords);
    } catch (const std::runtime_error& error) {
        thrown = error.what();
    }
    Require(!thrown.empty(), "a corner-sampled T# must be rejected");

    const auto before = RememberedTextureRejectionCount();
    const auto first = TryDecodeTextureResource(invalidWords);
    Require(first.rejection != nullptr && *first.rejection == thrown, "TryDecodeTextureResource must report the decoder's own rejection message");
    const auto remembered = RememberedTextureRejectionCount();
    Require(remembered == (before >= RememberedTextureRejections ? 1u : before + 1u), "a rejected T# must be remembered once");
    const auto repeat = TryDecodeTextureResource(invalidWords);
    Require(repeat.rejection == first.rejection, "a repeated rejected T# must return the remembered rejection");
    Require(RememberedTextureRejectionCount() == remembered, "a repeated rejected T# must not be remembered twice");

    const auto valid = TryDecodeTextureResource(pack(Fields{}));
    Require(valid.rejection == nullptr && valid.resource.baseAddress == DecodeTextureResource(pack(Fields{})).baseAddress, "a valid T# must decode as DecodeTextureResource does");
    Require(RememberedTextureRejectionCount() == remembered, "a valid T# must not be remembered");

    ShaderRecompiler::SetGcnGuestShaders(true);
    const auto gcn = TryDecodeTextureResource(invalidWords);
    ShaderRecompiler::SetGcnGuestShaders(false);
    Require(gcn.rejection != nullptr && gcn.rejection != first.rejection, "the remembered rejection of an RDNA T# must not answer for the same words decoded as a PS4 T#");

    for (std::uint64_t base = 1; base <= RememberedTextureRejections + 1u; ++base) {
        Fields distinct = invalid;
        distinct.base40 = base;
        Require(TryDecodeTextureResource(pack(distinct)).rejection != nullptr, "a corner-sampled T# must be rejected at every base address");
        Require(RememberedTextureRejectionCount() <= RememberedTextureRejections, "remembered T# rejections must stay within their bound");
    }
    const auto again = TryDecodeTextureResource(invalidWords);
    Require(again.rejection != nullptr && *again.rejection == thrown, "a T# rejected again after the remembered rejections were dropped must report the same message");
}

static void RunR128TextureTests() {
    constexpr std::array<std::uint32_t, 8> streamed{0xa0c18800u, 0xcad00000u, 0x01ffc1ffu, 0x905b2facu, 0u, 0u, 0u, 0u};
    const auto view = DecodeTextureResource(streamed);
    Require(view.baseAddress == 0xa0c1880000ull && view.format == 173u && view.tileMode == TextureTileMode::kStandard4KB && view.width == 512u && view.height == 512u && view.baseLevel == 0u && view.lastLevel == 9u && view.mipCount == 10u && view.allocatedMipCount == 10u && view.minLod == 0u,
        "a 128-bit BC3 T# (2048x2048, levels 2..11, words 4-7 zero) must read as the 512x512 chain of its 10 resident levels, got " + std::to_string(view.width) + "x" + std::to_string(view.height) + " levels " + std::to_string(view.baseLevel) + ".." + std::to_string(view.lastLevel) + " of " + std::to_string(view.mipCount));
    for (const auto ignored : {0x00010000u, 0x1fff0000u}) {
        auto layered = streamed;
        layered[4] = ignored;
        const auto layeredView = DecodeTextureResource(layered);
        Require(layeredView.baseAddress == view.baseAddress && layeredView.width == view.width && layeredView.height == view.height && layeredView.baseLevel == view.baseLevel && layeredView.lastLevel == view.lastLevel && layeredView.mipCount == view.mipCount && layeredView.baseArray == 0u,
            "BASE_ARRAY on the streamed 2D T# must still read as its 512x512 chain of resident levels");
        auto oneD = layered;
        oneD[3] = (oneD[3] & ~(0xfu << 28u)) | (8u << 28u);
        oneD[4] |= 2u;
        auto oneDPlain = streamed;
        oneDPlain[3] = oneD[3];
        oneDPlain[2] &= ~(0x3fffu << 14u);
        const auto oneDView = DecodeTextureResource(oneD);
        const auto oneDPlainView = DecodeTextureResource(oneDPlain);
        Require(oneDView.dimension == TextureDimension::k1D && oneDView.width == oneDPlainView.width && oneDView.height == 1u && oneDView.baseLevel == oneDPlainView.baseLevel && oneDView.mipCount == oneDPlainView.mipCount && oneDView.baseAddress == oneDPlainView.baseAddress,
            "BASE_ARRAY, DEPTH and HEIGHT on a streamed 1D T# must decode as the same T# without them");
    }
    auto pitched = streamed;
    pitched[5] = 1u;
    const auto pitchedView = DecodeTextureResource(pitched);
    Require(pitchedView.baseAddress == view.baseAddress && pitchedView.width == view.width && pitchedView.height == view.height && pitchedView.baseLevel == view.baseLevel && pitchedView.lastLevel == view.lastLevel && pitchedView.mipCount == view.mipCount && pitchedView.allocatedMipCount == view.allocatedMipCount,
        "ARRAY_PITCH 1 on the streamed 2D T# must still read as its 512x512 chain of resident levels, since only 3D images read ARRAY_PITCH, got " + std::to_string(pitchedView.width) + "x" + std::to_string(pitchedView.height) + " of " + std::to_string(pitchedView.mipCount));
    auto chainWords = streamed;
    chainWords[3] &= ~(0xfu << 12u);
    chainWords[5] = 11u << 4u;
    const auto full = DecodeTextureResource(chainWords);
    Require(full.width == 2048u && full.mipCount == 12u, "the same surface with MAX_MIP 11 must be the 12-level 2048x2048 chain");
    const auto chain = DescribeSurface(full);
    const auto resident = DescribeSurface(view);
    Require(chain.mips.size() == 12u && resident.mips.size() == 10u, "the chain and the resident levels must have 12 and 10 levels");
    for (std::uint32_t level = 0; level < 10u; ++level) {
        const auto& a = chain.mips[level + 2u];
        const auto& b = resident.mips[level];
        Require(a.tiledOffset == b.tiledOffset && a.tiledSize == b.tiledSize && a.width == b.width && a.height == b.height && a.blocksPerRow == b.blocksPerRow && a.tail == b.tail && a.tailX == b.tailX && a.tailY == b.tailY, "resident level " + std::to_string(level) + " must be level " + std::to_string(level + 2u) + " of the 12-level chain");
    }
    Require(resident.guestBytes <= chain.mips[1].tiledOffset && chain.mips[0].tiledOffset > chain.mips[1].tiledOffset, "the resident levels must end before the chain's levels 1 and 0, which come last in a GFX10 swizzled chain");
    auto levelZero = streamed;
    levelZero[3] &= ~(0xfu << 12u);
    const auto single = DecodeTextureResource(levelZero);
    Require(single.mipCount == 1u && single.lastLevel == 0u, "a T# with words 4-7 zero that starts at level 0 must stay one level");
    auto tailed = streamed;
    tailed[5] = 4u << 20u;
    reject([&] { DecodeTextureResource(tailed); }, "would move the surface's own");

    constexpr std::array<std::uint32_t, 8> tall{0xa0c1de00u, 0xcad00000u, 0x01ffc0ffu, 0x905b4facu, 0u, 0u, 0u, 0u};
    const auto tallView = DecodeTextureResource(tall);
    Require(tallView.width == 64u && tallView.height == 128u && tallView.lastLevel == 7u && tallView.mipCount == 8u, "a 128-bit 1024x2048 T# of levels 4..11 must read as its 64x128 chain of 8 levels");

    Fields clamped;
    clamped.base40 = 0x55ea000ull;
    clamped.format = 20;
    clamped.width = 1024;
    clamped.height = 1024;
    clamped.tileModeRaw = 0x1b;
    clamped.baseLevel = 2;
    clamped.lastLevel = 10;
    clamped.minLod = 2u * 256u + 64u;
    const auto clampedView = DecodeTextureResource(pack(clamped));
    Require(clampedView.width == 256u && clampedView.mipCount == 9u && clampedView.minLod == 64u, "reading a 128-bit T# from its resident levels must move its MIN_LOD clamp with the base level");
    clamped.minLod = 256u;
    Require(DecodeTextureResource(pack(clamped)).minLod == 0u, "a MIN_LOD clamp below the base level must vanish when read from the resident levels");
}

static void RunLevelPastLastMipTests() {
    Fields reported;
    reported.format = 75;
    reported.width = reported.height = 1;
    reported.tileModeRaw = 0x01;
    reported.typeRaw = 13;
    reported.baseLevel = reported.lastLevel = 9;
    const auto describe = [](const Fields& f) {
        return std::to_string(f.width) + "x" + std::to_string(f.height) + " tile " + std::to_string(f.tileModeRaw) + " format " + std::to_string(f.format) + " MAX_MIP " + std::to_string(f.maxMip) + " level " + std::to_string(f.baseLevel);
    };
    const auto requireOwnSurface = [&](const Fields& f, std::uint32_t width, std::uint32_t height) {
        const auto view = DecodeTextureResource(pack(f));
        auto own = f;
        own.width = width;
        own.height = height;
        own.baseLevel = own.lastLevel = own.maxMip = 0;
        own.minLod = f.minLod > f.baseLevel * 256u ? f.minLod - f.baseLevel * 256u : 0u;
        const auto expected = DecodeTextureResource(pack(own));
        Require(view.baseAddress == expected.baseAddress && view.pipeBankXor == expected.pipeBankXor && view.width == width && view.height == height && view.mipCount == 1u && view.allocatedMipCount == 1u && view.baseLevel == 0u && view.lastLevel == 0u && view.minLod == expected.minLod && view.depthOrLastArray == expected.depthOrLastArray && view.baseArray == expected.baseArray && view.dimension == expected.dimension && view.tileMode == expected.tileMode && view.format == expected.format,
            "a level past MAX_MIP must read as its own one-level surface at the surface's address (" + describe(f) + "), got " + std::to_string(view.width) + "x" + std::to_string(view.height) + " levels " + std::to_string(view.baseLevel) + ".." + std::to_string(view.lastLevel) + " of " + std::to_string(view.mipCount));
    };
    requireOwnSurface(reported, 1, 1);
    for (const auto tile : {0x00u, 0x01u, 0x05u, 0x09u}) {
        for (std::uint32_t level = 1; level <= 14u; ++level) {
            auto view = reported;
            view.tileModeRaw = tile;
            view.perfMod = 4;
            view.baseLevel = view.lastLevel = level;
            requireOwnSurface(view, 1, 1);
            view.depth = 3;
            requireOwnSurface(view, 1, 1);
        }
    }

    Fields chain = reported;
    chain.format = 20;
    chain.width = chain.height = 64;
    chain.perfMod = 4;
    for (const auto tile : {0x00u, 0x01u, 0x05u, 0x09u, 0x19u, 0x1bu}) {
        chain.tileModeRaw = tile;
        chain.maxMip = 0;
        for (std::uint32_t level = 1; level <= 8u; ++level) {
            chain.baseLevel = chain.lastLevel = level;
            requireOwnSurface(chain, std::max(64u >> level, 1u), std::max(64u >> level, 1u));
        }
    }
    for (const auto tile : {0x00u, 0x01u}) {
        chain.tileModeRaw = tile;
        chain.maxMip = 2;
        chain.baseLevel = chain.lastLevel = 4;
        requireOwnSurface(chain, 4, 4);
    }
    auto clamped = reported;
    clamped.minLod = 9u * 256u + 1u;
    requireOwnSurface(clamped, 1, 1);

    constexpr auto Refused = "would move the surface's own";
    auto absent = reported;
    absent.baseLevel = absent.lastLevel = 15;
    rejectFields(absent, Refused);
    auto several = reported;
    several.baseLevel = 8;
    rejectFields(several, Refused);
    auto tail = chain;
    tail.width = tail.height = 256;
    tail.tileModeRaw = 0x09;
    tail.maxMip = 1;
    tail.baseLevel = tail.lastLevel = 2;
    rejectFields(tail, Refused);
    auto pitched = chain;
    pitched.width = 129;
    pitched.tileModeRaw = 0x00;
    pitched.maxMip = 0;
    pitched.baseLevel = pitched.lastLevel = 1;
    rejectFields(pitched, Refused);
    auto layered = chain;
    layered.tileModeRaw = 0x01;
    layered.maxMip = 0;
    layered.baseLevel = layered.lastLevel = 2;
    layered.depth = 1;
    rejectFields(layered, Refused);
    auto compressed = reported;
    compressed.metaCompress = true;
    compressed.metaAddr = 0x123456ull;
    rejectFields(compressed, Refused);
    auto volume = reported;
    volume.typeRaw = 10;
    volume.tileModeRaw = 0x09;
    volume.perfMod = 4;
    rejectFields(volume, Refused);
    auto ambiguous = reported;
    ambiguous.tileModeRaw = 0x09;
    rejectFields(ambiguous, Refused);
}

void RunGuestTextureResourceMessageTests() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    Fields linear;
    linear.depth = 4;
    Fields oneDArray;
    oneDArray.typeRaw = 12;
    oneDArray.height = 1;
    oneDArray.depth = 3;
    Fields volume;
    volume.typeRaw = 10;
    volume.height = 4;
    volume.depth = 4;
    Fields multisample;
    multisample.typeRaw = 14;
    multisample.lastLevel = 1;
    multisample.maxMip = 1;
    const std::array<std::array<std::uint32_t, 8>, 4> descriptors{pack(linear), pack(oneDArray), pack(volume), pack(multisample)};
    for (const auto& words : descriptors) static_cast<void>(DecodeTextureResource(words));
    BeginAllocationCount_nid_no_patch();
    for (std::uint32_t pass = 0; pass < 16; ++pass) {
        for (const auto& words : descriptors) static_cast<void>(DecodeTextureResource(words));
    }
    const auto allocations = EndAllocationCount_nid_no_patch();
    Require(allocations == 0, "a guest texture descriptor that decodes must build no failure message: 64 decodes allocated " + std::to_string(allocations) + " times");
#endif
}

static void RunUnmappedArrayViewTests() {
    constexpr std::size_t registeredBytes = 65536;
    std::vector<std::uint8_t> backing(registeredBytes * 2);
    const auto backingAddress = reinterpret_cast<std::uintptr_t>(backing.data());
    auto* const registered = backing.data() + ((registeredBytes - backingAddress % registeredBytes) % registeredBytes);
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(registered, registeredBytes, true, false, true);
    }
    constexpr std::size_t reservedBytes = std::size_t{1} << 37u;
#ifdef _WIN32
    void* const reserved = VirtualAlloc(nullptr, reservedBytes, MEM_RESERVE, PAGE_NOACCESS);
    Require(reserved != nullptr, "the unmapped view test could not reserve its address range");
#else
    void* const reserved = mmap(nullptr, reservedBytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    Require(reserved != MAP_FAILED, "the unmapped view test could not reserve its address range");
#endif
    GuestTextureResource view{};
    view.baseAddress = (reinterpret_cast<std::uintptr_t>(reserved) + 65535u) & ~std::uintptr_t{65535u};
    view.width = 2560;
    view.height = 1440;
    view.format = 20;
    view.mipCount = 1;
    view.dimension = TextureDimension::k2DArray;
    view.tileMode = TextureTileMode::kR64KBX;
    view.baseArray = 2;
    view.depthOrLastArray = 5248;
    Require(SurfaceGuestBytes(view) >= (1ull << 30u), "the unmapped view test needs a view of at least 1 GiB");
    const auto slice = UnmappedArrayViewSlice(view);
    Require(!HoldsViewedLevels(view, SurfaceGuestBytes(view), SurfaceGuestBytes(slice)), "a texture made of an array view's first slice while the rest was unmapped serves the whole view");
    Require(slice.baseAddress == view.baseAddress && slice.baseArray == 2u && slice.depthOrLastArray == 2u, "a huge array view starting in no registered allocation was not read as its first slice");
    auto keyed = view;
    keyed.dccAddress = 0x7f0000000000ull;
    keyed.baseArray = 64;
    const auto layerBytes = DescribeSurface(keyed).layerBytes;
    const auto keyedSlice = UnmappedArrayViewSlice(keyed);
    Require(keyedSlice.baseAddress == keyed.baseAddress + 64u * layerBytes && keyedSlice.baseArray == 0u && keyedSlice.depthOrLastArray == 0u, "a huge DCC array view in no registered allocation was not rebased to its viewed slice");
    Require(keyedSlice.dccAddress == keyed.dccAddress + 64u * DccKeyBytes(layerBytes), "a huge DCC array view read as one slice did not keep the keys of that slice");
    keyed.dccPipeAligned = true;
    const auto alignedKeys = DccKeyCount(keyed.tileMode, BytesPerElement(keyed.format), keyed.width, keyed.height, layerBytes);
    Require(UnmappedArrayViewSlice(keyed).dccAddress == keyed.dccAddress + 64u * alignedKeys, "a huge pipe-aligned DCC array view read as one slice did not keep the keys of that slice");
    auto wide = keyed;
    wide.format = 71;
    wide.depthOrLastArray = 2600;
    Require(UnmappedArrayViewSlice(wide).dccAddress == wide.dccAddress + 64u * 122880u, "a huge pipe-aligned 8-byte DCC array view read as one slice did not step by the console's key extent");
    auto mipped = keyed;
    mipped.mipCount = 2;
    Require(SurfaceGuestBytes(mipped) <= reservedBytes - 65536u, "the unmapped view test reserved less than its largest view");
    const auto mippedSlice = UnmappedArrayViewSlice(mipped);
    Require(mippedSlice.baseAddress == mipped.baseAddress && mippedSlice.baseArray == 64u && mippedSlice.dccAddress == mipped.dccAddress, "a huge DCC array view with mip levels was rebased");
    auto small = view;
    small.depthOrLastArray = 3;
    Require(UnmappedArrayViewSlice(small).depthOrLastArray == 3u, "an array view under 1 GiB in no registered allocation was clamped");
    auto mapped = view;
    mapped.baseAddress = reinterpret_cast<std::uintptr_t>(registered);
    Require(UnmappedArrayViewSlice(mapped).depthOrLastArray == 5248u, "a huge array view starting in a registered allocation was clamped");
#ifndef _WIN32
    auto backed = view;
    backed.depthOrLastArray = 80;
    const auto backedBytes = static_cast<std::size_t>(SurfaceGuestBytes(backed));
    Require(backedBytes >= (1ull << 30u), "the readable unregistered view test needs a view of at least 1 GiB");
    void* const unregistered = mmap(nullptr, backedBytes, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    Require(unregistered != MAP_FAILED, "the unmapped view test could not map its unregistered backing");
    backed.baseAddress = reinterpret_cast<std::uintptr_t>(unregistered);
    const bool kept = UnmappedArrayViewSlice(backed).depthOrLastArray == 80u;
    munmap(unregistered, backedBytes);
    Require(kept, "a huge array view in readable memory with no registered allocation was clamped");
    const auto layerOffset = [&](std::uint32_t layer) { return static_cast<std::size_t>(DescribeSurface(backed).GuestLayerOffset(layer)); };
    const auto clampWithReadable = [&](std::size_t offset) {
        void* const sparse = mmap(nullptr, backedBytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        Require(sparse != MAP_FAILED, "the unmapped view test could not map its sparse backing");
        Require(mprotect(static_cast<std::uint8_t*>(sparse) + offset, 65536, PROT_READ) == 0, "the unmapped view test could not make one block readable");
        auto sparseView = backed;
        sparseView.baseAddress = reinterpret_cast<std::uintptr_t>(sparse);
        const auto last = UnmappedArrayViewSlice(sparseView).depthOrLastArray;
        munmap(sparse, backedBytes);
        return last;
    };
    Require(clampWithReadable(layerOffset(2)) == 2u, "a huge array view readable only in its first slice was not read as that slice");
    Require(clampWithReadable(layerOffset(40)) == 80u, "a huge array view readable only in a later slice was read as its first slice");
#endif
    auto plain = view;
    plain.dimension = TextureDimension::k2D;
    plain.baseArray = 0;
    plain.depthOrLastArray = 0;
    Require(UnmappedArrayViewSlice(plain).depthOrLastArray == 0u, "a 2D view was changed by the unmapped array view clamp");
#ifdef _WIN32
    VirtualFree(reserved, 0, MEM_RELEASE);
#else
    munmap(reserved, reservedBytes);
#endif
    GuestAllocations::Mutation mutation;
    mutation.Remove(registered);
}

void RunGuestTextureResourceTests() {
    RunGuestTextureResourceMessageTests();
    Fields base;
    const auto baseWords = pack(base);
    Require(!IsNullTextureResource(baseWords), "a nonzero 2D texture was classified as null");
    Fields nullBase = base;
    nullBase.base40 = 0;
    Require(IsNullTextureResource(pack(nullBase)), "a zero-base texture was not classified as null");
    Fields nullType = base;
    nullType.typeRaw = 0;
    Require(IsNullTextureResource(pack(nullType)), "a type-0 texture with a nonzero base was not classified as null");
    nullType.typeRaw = 1;
    Require(IsNullTextureResource(pack(nullType)), "a type-1 texture with a nonzero base was not classified as null");
    nullType.typeRaw = 2;
    Require(!IsNullTextureResource(pack(nullType)), "a reserved type-2 texture was classified as null");
    const std::array<std::uint32_t, 8> reportedStorage{0x04efd000u, 0x00040011u, 0x00017a00u, 0x00005204u, 0x0af00000u, 0u, 0x00000612u, 0x00fff000u};
    Require(IsNullTextureResource(reportedStorage), "the type-0 words of a written storage slot were not classified as null");
    reject([&] { static_cast<void>(DecodeTextureResource(reportedStorage)); }, "guest texture descriptor");
    Fields unsetFormat = base;
    unsetFormat.format = 0u;
    unsetFormat.typeRaw = 12u;
    Require(!IsNullTextureResource(pack(unsetFormat)), "a zero-format texture was classified as null for every consumer");
    Require(IsNullSampledTextureResource(pack(unsetFormat)), "a zero-format image-type texture was not classified as null for a sampled consumer");
    reject([] { ResolveTextureFormat(0u); }, "unsupported guest texture format");
    unsetFormat.format = 0x1ffu;
    Require(!IsNullTextureResource(pack(unsetFormat)), "an all-ones-format texture was classified as null for every consumer");
    Require(IsNullSampledTextureResource(pack(unsetFormat)), "an all-ones-format image-type texture was not classified as null for a sampled consumer");
    reject([] { ResolveTextureFormat(0x1ffu); }, "unsupported guest texture format");
    unsetFormat.typeRaw = 2u;
    unsetFormat.format = 0u;
    Require(!IsNullSampledTextureResource(pack(unsetFormat)), "a reserved type-2 texture with a zero format was classified as null for a sampled consumer");
    unsetFormat.format = 0x1ffu;
    Require(!IsNullSampledTextureResource(pack(unsetFormat)), "a reserved type-2 texture with an all-ones format was classified as null for a sampled consumer");
    unsetFormat.typeRaw = 15u;
    Require(!IsNullSampledTextureResource(pack(unsetFormat)), "a type-15 texture with an unset format was classified as null for a sampled consumer");
    auto result = DecodeTextureResource(pack(base));
    Require(result.baseAddress == (base.base40 << 8u), "decoded base address changed");
    Require(result.width == 16 && result.height == 16, "decoded width or height changed");
    Require(result.depthOrLastArray == 0 && result.baseArray == 0, "decoded depth or base array changed");
    Require(result.mipCount == 1 && result.baseLevel == 0, "decoded mip count or base level changed");
    Require(result.tileMode == TextureTileMode::kLinear, "decoded tile mode changed");
    Require(result.dimension == TextureDimension::k2D, "decoded dimension changed");
    Require(result.format == 56, "decoded format changed");
    Fields fmask = base;
    fmask.format = 166u;
    fmask.tileModeRaw = 24u;
    fmask.dstSelY = fmask.dstSelZ = fmask.dstSelW = 0u;
    const auto fmaskResource = DecodeTextureResource(pack(fmask));
    Require(fmaskResource.format == 20u && fmaskResource.dimension == TextureDimension::k2D && fmaskResource.tileMode == TextureTileMode::kZ64KBX, "uncompressed 32-bit FMASK did not use an integer Z surface");
    auto compressedFmask = fmask;
    compressedFmask.metaCompress = compressedFmask.metaPipeAligned = true;
    compressedFmask.metaAddr = 0x123456789aull;
    const auto compressedResource = DecodeTextureResource(pack(compressedFmask));
    Require(compressedResource.fmaskCmaskAddress == compressedFmask.metaAddr << 8u && compressedResource.dccAddress == 0u && compressedResource.dccPipeAligned, "compressed FMASK CMASK was interpreted as color DCC");
    compressedFmask.metaPipeAligned = false;
    rejectFields(compressedFmask, "FMASK CMASK metadata must be pipe aligned");
    Fields fmaskArray = fmask;
    fmaskArray.typeRaw = 13u;
    fmaskArray.depth = 2u;
    fmaskArray.baseArray = 1u;
    const auto fmaskArrayResource = DecodeTextureResource(pack(fmaskArray));
    Require(fmaskArrayResource.format == 20u && fmaskArrayResource.baseArray == 1u && fmaskArrayResource.depthOrLastArray == 2u, "FMASK normalization changed the array view");
    constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 8> narrowFormats{{{156u, 5u}, {157u, 5u}, {158u, 5u}, {159u, 5u}, {160u, 5u}, {161u, 5u}, {163u, 11u}, {165u, 20u}}};
    for (const auto& [format, surface] : narrowFormats) {
        auto narrow = fmask;
        narrow.format = format;
        const auto narrowResource = DecodeTextureResource(pack(narrow));
        Require(narrowResource.format == surface && narrowResource.tileMode == TextureTileMode::kZ64KBX, "FMASK " + std::to_string(format) + " did not use an integer Z surface of its storage width");
        narrow.dstSelX = 4u;
        narrow.dstSelY = 5u;
        narrow.dstSelZ = 6u;
        narrow.dstSelW = 7u;
        Require(DecodeTextureResource(pack(narrow)).format == surface, "an expanded FMASK " + std::to_string(format) + " view with identity selectors was refused");
        auto compressedNarrow = narrow;
        compressedNarrow.metaCompress = compressedNarrow.metaPipeAligned = true;
        compressedNarrow.metaAddr = 0x123456789aull;
        if (format == 159u) Require(DecodeTextureResource(pack(compressedNarrow)).format == surface, "a two-fragment CMASK FMASK was not normalized to its 8-bit storage");
    }
    auto missingFmaskMetadata = fmask;
    missingFmaskMetadata.metaCompress = true;
    rejectFields(missingFmaskMetadata, "FMASK CMASK compression is not implemented");
    for (const auto& [format, surface] : std::array<std::pair<std::uint32_t, std::uint32_t>, 4>{{{162u, 11u}, {164u, 20u}, {167u, 62u}, {168u, 62u}}}) {
        auto wide = fmask;
        wide.format = format;
        Require(DecodeTextureResource(pack(wide)).format == surface, "a 16-sample FMASK format did not use an integer Z surface of its storage width");
        wide.dstSelX = 4u;
        wide.dstSelY = 5u;
        wide.dstSelZ = 6u;
        wide.dstSelW = 7u;
        Require(DecodeTextureResource(pack(wide)).format == surface, "a 16-sample FMASK view with identity selectors was refused");
    }
    Require(result.dstSelX == 4 && result.dstSelY == 5 && result.dstSelZ == 6 && result.dstSelW == 7, "decoded destination selectors changed");

    Fields wide = base;
    wide.width = 8192;
    wide.height = 4096;
    result = DecodeTextureResource(pack(wide));
    Require(result.width == 8192 && result.height == 4096, "wide texture dimensions were split across dwords incorrectly");

    Fields tileModes = base;
    tileModes.tileModeRaw = 0x01;
    Require(DecodeTextureResource(pack(tileModes)).tileMode == TextureTileMode::kStandard256B, "tile mode 0x01 must decode to standard 256B");
    tileModes.tileModeRaw = 0x05;
    Require(DecodeTextureResource(pack(tileModes)).tileMode == TextureTileMode::kStandard4KB, "tile mode 0x05 must decode to standard 4KB");
    tileModes.tileModeRaw = 0x09;
    Require(DecodeTextureResource(pack(tileModes)).tileMode == TextureTileMode::kStandard64KB, "tile mode 0x09 must decode to standard 64KB");
    tileModes.tileModeRaw = 0x1b;
    const auto xorBase = DecodeTextureResource(pack(tileModes));
    Require(xorBase.baseAddress == 0x12340000ull && xorBase.pipeBankXor == 0x5600u, "a 64 KiB XOR swizzle did not split its base into the block base and its pipe/bank XOR");
    tileModes.base40 = 0x120000ull;
    Require(DecodeTextureResource(pack(tileModes)).pipeBankXor == 0u, "an aligned 64 KiB XOR base gained a pipe/bank XOR");
    Require(DecodeTextureResource(pack(tileModes)).tileMode == TextureTileMode::RenderTarget64KB, "tile mode 0x1b must decode to render target 64KB");
    constexpr std::array<std::pair<std::uint32_t, TextureTileMode>, 7> added{{{0x02, TextureTileMode::kD256B}, {0x06, TextureTileMode::kD4KB}, {0x0a, TextureTileMode::kD64KB}, {0x11, TextureTileMode::kS64KBT}, {0x12, TextureTileMode::kD64KBT}, {0x15, TextureTileMode::kS4KBX}, {0x16, TextureTileMode::kD4KBX}}};
    for (const auto& [raw, mode] : added) {
        tileModes.tileModeRaw = raw;
        Require(DecodeTextureResource(pack(tileModes)).tileMode == mode, "tile mode " + std::to_string(raw) + " decoded to the wrong swizzle");
    }
    tileModes.tileModeRaw = 0x16;
    tileModes.base40 = 0x120010ull;
    Require(DecodeTextureResource(pack(tileModes)).tileMode == TextureTileMode::kD4KBX, "a 4 KiB XOR swizzle must accept a 4 KiB aligned base");
    tileModes.base40 = 0x120011ull;
    const auto xor4Kb = DecodeTextureResource(pack(tileModes));
    Require(xor4Kb.baseAddress == 0x12001000ull && xor4Kb.pipeBankXor == 0x100u, "a 4 KiB XOR swizzle did not split its base into the block base and its pipe/bank XOR");
    tileModes.tileModeRaw = 0x12;
    tileModes.base40 = 0x120010ull;
    const auto xorT = DecodeTextureResource(pack(tileModes));
    Require(xorT.baseAddress == 0x12000000ull && xorT.pipeBankXor == 0x1000u, "a 64 KiB T swizzle did not split its base into the block base and its pipe/bank XOR");
    tileModes.tileModeRaw = 0x09;
    const auto standard = DecodeTextureResource(pack(tileModes));
    Require(standard.baseAddress == 0x12001000ull && standard.pipeBankXor == 0u, "a swizzle without XOR addressing split its base");
    tileModes.tileModeRaw = 0x1b;
    tileModes.base40 = 0x56ull;
    rejectFields(tileModes, "null base address");
    tileModes.base40 = base.base40;
    tileModes.tileModeRaw = 0x03;
    rejectFields(tileModes, "unsupported tile mode");

    Fields oneD = base;
    oneD.typeRaw = 8;
    oneD.height = 1;
    result = DecodeTextureResource(pack(oneD));
    Require(result.dimension == TextureDimension::k1D, "1D descriptor did not decode to 1D dimension");
    oneD.baseArray = 1;
    result = DecodeTextureResource(pack(oneD));
    Require(result.dimension == TextureDimension::k1D && result.baseArray == 0 && result.depthOrLastArray == 0, "1D descriptor did not ignore its base array");
    const auto oneDBytes = DescribeSurface(result).guestBytes;
    oneD.height = 4;
    oneD.depth = 2;
    result = DecodeTextureResource(pack(oneD));
    Require(result.dimension == TextureDimension::k1D && result.height == 1 && result.depthOrLastArray == 0 && DescribeSurface(result).guestBytes == oneDBytes, "1D descriptor did not ignore its height and depth");
    ShaderRecompiler::SetGcnGuestShaders(true);
    try {
        rejectFields(oneD, "nonzero height, depth or base array");
    } catch (...) {
        ShaderRecompiler::SetGcnGuestShaders(false);
        throw;
    }
    ShaderRecompiler::SetGcnGuestShaders(false);

    Fields twoD = base;
    twoD.depth = 1;
    result = DecodeTextureResource(pack(twoD));
    Require(result.depthOrLastArray == 0 && result.linearPitch == 0, "linear 2D descriptor with a pitch below its width did not keep the default pitch");
    twoD.tileModeRaw = 0x09;
    rejectFields(twoD, "nonzero depth or base array");
    Fields pitched = base;
    pitched.width = 72;
    pitched.height = 72;
    pitched.depth = 127;
    result = DecodeTextureResource(pack(pitched));
    Require(result.dimension == TextureDimension::k2D && result.width == 72 && result.depthOrLastArray == 0 && result.linearPitch == 0, "linear 2D descriptor with its default pitch in DEPTH decoded incorrectly");
    pitched.width = 8;
    pitched.height = 8;
    pitched.depth = 63;
    result = DecodeTextureResource(pack(pitched));
    Require(result.width == 8 && result.depthOrLastArray == 0 && result.linearPitch == 0, "linear 2D descriptor with a one-unit default pitch decoded incorrectly");
    for (const auto& [depth, pitch] : std::array<std::pair<std::uint32_t, std::uint32_t>, 4>{{{64u, 128u}, {127u, 128u}, {128u, 192u}, {319u, 320u}}}) {
        pitched.depth = depth;
        result = DecodeTextureResource(pack(pitched));
        Require(result.width == 8 && result.depthOrLastArray == 0 && result.linearPitch == pitch, "linear 2D descriptor did not round its DEPTH pitch up to 256 bytes");
        const auto geometry = DescribeSurface(result);
        Require(geometry.mips.size() == 1 && geometry.mips[0].pitchBytes == pitch * 4u && geometry.mips[0].blocksPerRow == pitch && geometry.guestBytes == pitch * 4u * 8u, "linear 2D surface with a custom pitch has the wrong layout");
        auto defaultPitch = result;
        defaultPitch.linearPitch = 0;
        static_cast<void>(EncodeTextureResource(defaultPitch));
    }
    Fields narrow = base;
    narrow.format = 5;
    narrow.width = 300;
    narrow.depth = 511;
    Require(DecodeTextureResource(pack(narrow)).linearPitch == 0, "linear 2D 8-bit descriptor with its default pitch in DEPTH set a custom pitch");
    narrow.depth = 767;
    Require(DecodeTextureResource(pack(narrow)).linearPitch == 768, "linear 2D 8-bit descriptor did not keep its DEPTH pitch");
    narrow.depth = 768;
    Require(DecodeTextureResource(pack(narrow)).linearPitch == 1024, "linear 2D 8-bit descriptor did not round its DEPTH pitch up to 256 bytes");
    pitched.depth = 63;
    pitched.maxMip = 1;
    pitched.lastLevel = 1;
    rejectFields(pitched, "pitch on a block-compressed, mipmapped or base-array surface");
    twoD = base;
    for (const auto baseArray : {1u, 3u, 0x1fffu}) {
        twoD.baseArray = baseArray;
        result = DecodeTextureResource(pack(twoD));
        Require(result.dimension == TextureDimension::k2D && result.baseArray == 0 && result.depthOrLastArray == 0 && DescribeSurface(result).guestBytes == DescribeSurface(DecodeTextureResource(pack(base))).guestBytes, "2D descriptor did not ignore its base array");
    }

    Fields array = base;
    array.typeRaw = 13;
    array.depth = 3;
    array.baseArray = 1;
    result = DecodeTextureResource(pack(array));
    Require(result.dimension == TextureDimension::k2DArray && result.depthOrLastArray == 3 && result.baseArray == 1, "2D array descriptor decoded incorrectly");
    array.baseArray = 5;
    rejectFields(array, "base array past its last array slice");

    Fields oneDArray = base;
    oneDArray.typeRaw = 12;
    oneDArray.height = 1;
    oneDArray.depth = 3;
    oneDArray.baseArray = 2;
    result = DecodeTextureResource(pack(oneDArray));
    Require(result.dimension == TextureDimension::k1DArray && result.height == 1 && result.depthOrLastArray == 3 && result.baseArray == 2, "1D array descriptor decoded incorrectly");
    Require(DescribeSurface(result).layers == 4, "1D array surface does not hold every array slice");
    oneDArray.baseArray = 4;
    rejectFields(oneDArray, "1D array texture descriptor has a base array past its last array slice");
    oneDArray.baseArray = 0;
    oneDArray.height = 2;
    rejectFields(oneDArray, "1D array texture descriptor has a nonzero height");
    oneDArray.height = 1;
    oneDArray.base40 = 0x120000ull;
    oneDArray.tileModeRaw = 0x18;
    Require(DecodeTextureResource(pack(oneDArray)).tileMode == TextureTileMode::kZ64KBX, "1D array in SW_64KB_Z_X decoded incorrectly");
    oneDArray.tileModeRaw = 0x1b;
    Require(DecodeTextureResource(pack(oneDArray)).tileMode == TextureTileMode::kR64KBX, "1D array in SW_64KB_R_X decoded incorrectly");
    oneDArray.tileModeRaw = 0x05;
    rejectFields(oneDArray, "tile mode other than linear, Z or R");
    oneDArray.tileModeRaw = 0x19;
    rejectFields(oneDArray, "tile mode other than linear, Z or R");

    Fields cube = base;
    cube.typeRaw = 11;
    cube.width = 32;
    cube.height = 32;
    cube.depth = 5;
    cube.baseArray = 0;
    result = DecodeTextureResource(pack(cube));
    Require(result.dimension == TextureDimension::kCube, "cube descriptor did not decode to cube dimension");
    for (const auto first : {0u, 5u, 6u}) {
        auto singleCube = cube;
        singleCube.baseArray = first;
        singleCube.depth = first;
        result = DecodeTextureResource(pack(singleCube));
        Require(result.baseArray == first && result.depthOrLastArray == first + 5u, "a single cube descriptor did not expose six faces");
        const auto geometry = DescribeSurface(result);
        Require(geometry.imageLayers == first + 6u, "a single cube allocation omitted faces");
    }
    Fields cubeNotSquare = cube;
    cubeNotSquare.height = 16;
    rejectFields(cubeNotSquare, "not square");
    Fields cubeBadArray = cube;
    cubeBadArray.baseArray = 6;
    rejectFields(cubeBadArray, "base array past its last array slice");
    Fields cubeExtraSlice = cube;
    cubeExtraSlice.depth = 6;
    result = DecodeTextureResource(pack(cubeExtraSlice));
    Require(result.baseArray == 0 && result.depthOrLastArray == 6, "a cube descriptor with a slice past its last whole cube lost a slice");
    Require(DescribeSurface(result).imageLayers == 7, "a cube allocation with a slice past its last whole cube omitted it");
    for (const auto [first, last] : {std::pair{0u, 4u}, std::pair{0u, 1u}, std::pair{2u, 5u}, std::pair{6u, 10u}}) {
        auto shortCube = cube;
        shortCube.baseArray = first;
        shortCube.depth = last;
        result = DecodeTextureResource(pack(shortCube));
        Require(result.baseArray == first && result.depthOrLastArray == first + 5u, "a cube descriptor with fewer than six slices did not expose six faces from its base slice");
        Require(DescribeSurface(result).imageLayers == first + 6u, "a cube allocation with fewer than six slices omitted faces");
    }

    Fields multisampled = base;
    multisampled.typeRaw = 14;
    multisampled.width = 297;
    multisampled.height = 297;
    multisampled.tileModeRaw = 0x1b;
    multisampled.lastLevel = 2;
    multisampled.maxMip = 2;
    result = DecodeTextureResource(pack(multisampled));
    Require(result.dimension == TextureDimension::k2DMsaa && result.samples == 4 && result.width == 297 && result.height == 297, "4x multisampled descriptor decoded incorrectly");
    Require(result.mipCount == 1 && result.allocatedMipCount == 1 && result.baseLevel == 0 && result.lastLevel == 0, "a multisampled descriptor's sample count was decoded as mip levels");
    Require(DecodeTextureResource(pack(base)).samples == 1, "a single-sample descriptor decoded with several samples");
    const std::array<std::uint32_t, 8> canvas{0x021f2000u, 0x03800000u, 0x804a004au, 0xe1b20facu, 0x00000000u, 0x00400020u, 0x00000000u, 0x00000000u};
    result = DecodeTextureResource(canvas);
    Require(result.dimension == TextureDimension::k2DMsaa && result.samples == 4 && result.baseAddress == 0x21f200000ull && result.width == 297 && result.height == 297 && result.format == 56 && result.tileMode == TextureTileMode::kR64KBX, "the 4x canvas descriptor of PPSA99006 decoded incorrectly");
    Require(DescribeSurface(result).guestBytes == 0x190000, "4x render-target geometry must include fragment-aware padding for the PPSA99006 canvas");
    const auto canvasGeometry = DescribeSurface(result);
    const std::array<std::uint32_t, 8> sonic{0x405fc080u, 0xc4700000u, 0x821bc3bfu, 0xe1b30facu, 0x00000000u, 0x00400030u, 0x406b0000u, 0x0040819fu};
    const auto sonicResource = DecodeTextureResource(sonic);
    const auto sonicGeometry = DescribeSurface(sonicResource);
    Require(sonicResource.width == 3840u && sonicResource.height == 2160u && sonicResource.samples == 8u && sonicResource.format == 71u, "the PPSA99902 multisampled color descriptor decoded incorrectly");
    Require(sonicGeometry.guestBytes == 0x1fe00000ull, "the PPSA99902 8x surface footprint omits fragments: " + std::to_string(sonicGeometry.guestBytes));
    Require(canvasGeometry.guestBytes == 0x190000u, "the 297x297 4x surface footprint does not use fragment-aware blocks");
    auto singleSample = sonicResource;
    singleSample.samples = 1u;
    singleSample.dimension = TextureDimension::k2D;
    Require(DescribeSurface(singleSample).guestBytes == 0x3fc0000u, "single-sample surface geometry changed");
    struct FootprintCase {
        TextureTileMode tile;
        VkFormat format;
        std::uint32_t elementBytes, width, height, samples, blocksPerRow;
        std::uint64_t bytes;
    };
    const std::array footprints{
        FootprintCase{TextureTileMode::kR64KBX, VK_FORMAT_R8_UINT, 1u, 129u, 65u, 2u, 2u, 0x20000u},
        FootprintCase{TextureTileMode::kR64KBX, VK_FORMAT_R16_UINT, 2u, 65u, 129u, 4u, 1u, 0x30000u},
        FootprintCase{TextureTileMode::kR64KBX, VK_FORMAT_R32_UINT, 4u, 129u, 65u, 2u, 3u, 0x30000u},
        FootprintCase{TextureTileMode::kR64KBX, VK_FORMAT_R32_UINT, 4u, 65u, 129u, 2u, 2u, 0x40000u},
        FootprintCase{TextureTileMode::kR64KBX, VK_FORMAT_R32_UINT, 4u, 297u, 297u, 4u, 5u, 0x190000u},
        FootprintCase{TextureTileMode::kR64KBX, VK_FORMAT_R32_UINT, 4u, 65u, 129u, 8u, 3u, 0x90000u},
        FootprintCase{TextureTileMode::kR64KBX, VK_FORMAT_R32G32_SFLOAT, 8u, 3840u, 2160u, 8u, 120u, 0x1fe00000u},
        FootprintCase{TextureTileMode::kR64KBX, VK_FORMAT_R32G32B32A32_UINT, 16u, 16384u, 16384u, 8u, 1024u, 0x800000000ull},
        FootprintCase{TextureTileMode::kZ64KBX, VK_FORMAT_R16_UNORM, 2u, 129u, 65u, 2u, 2u, 0x20000u},
        FootprintCase{TextureTileMode::kZ64KBX, VK_FORMAT_R32_SFLOAT, 4u, 65u, 129u, 8u, 3u, 0x90000u},
        FootprintCase{TextureTileMode::kStandard4KB, VK_FORMAT_R32_UINT, 4u, 17u, 33u, 4u, 2u, 0x6000u},
        FootprintCase{TextureTileMode::kStandard64KB, VK_FORMAT_R32_UINT, 4u, 129u, 65u, 2u, 3u, 0x30000u}
    };
    for (const auto& test : footprints) {
        auto resource = sonicResource;
        const auto format = FindGuestTextureFormat(test.format, test.elementBytes);
        Require(format.has_value(), "the multisample footprint test format has no guest encoding");
        resource.format = format.value();
        resource.width = test.width;
        resource.height = test.height;
        resource.samples = test.samples;
        resource.tileMode = test.tile;
        const auto geometry = DescribeSurface(resource);
        const auto linearBytes = static_cast<std::uint64_t>(test.width) * test.height * test.samples * test.elementBytes;
        Require(geometry.guestBytes == test.bytes && geometry.layerBytes == test.bytes && geometry.sliceLinearBytes == linearBytes, "multisampled surface footprint or linear size disagrees with the reference");
        Require(geometry.layers == 1u && geometry.imageLayers == 1u && geometry.imageDepth == 1u && !geometry.thick && geometry.blockDepth == 1u && geometry.mips.size() == 1u, "multisampled surface geometry is not one thin 2D level");
        const auto& mip = geometry.mips.front();
        Require(mip.tiledOffset == 0u && mip.tiledSize == test.bytes && mip.linearOffset == 0u && mip.linearSize == linearBytes && mip.width == test.width && mip.height == test.height && mip.blocksPerRow == test.blocksPerRow && mip.pitchBytes == test.width * test.samples * test.elementBytes && !mip.tail && mip.tailX == 0u && mip.tailY == 0u, "multisampled mip geometry lost its sample pitch or block layout");
    }
    auto unsupportedSurface = sonicResource;
    for (const auto samples : {0u, 3u, 16u}) {
        unsupportedSurface.samples = samples;
        reject([&] { DescribeSurface(unsupportedSurface); }, "fragment count");
    }
    unsupportedSurface = sonicResource;
    unsupportedSurface.mipCount = 2u;
    reject([&] { DescribeSurface(unsupportedSurface); }, "mip levels");
    unsupportedSurface = sonicResource;
    unsupportedSurface.dimension = TextureDimension::k2DArray;
    reject([&] { DescribeSurface(unsupportedSurface); }, "dimension or array");
    unsupportedSurface = sonicResource;
    unsupportedSurface.tileMode = TextureTileMode::kStandard256B;
    reject([&] { DescribeSurface(unsupportedSurface); }, "4 KiB or 64 KiB");
    for (const auto format : {56u, 71u}) {
        for (const auto samples : {2u, 4u, 8u}) {
            for (const auto extent : {std::array{1u, 1u}, std::array{17u, 5u}, std::array{297u, 297u}}) {
                auto linear = sonicResource;
                linear.tileMode = TextureTileMode::kLinear;
                linear.format = format;
                linear.samples = samples;
                linear.width = extent[0];
                linear.height = extent[1];
                auto single = linear;
                single.samples = 1u;
                single.dimension = TextureDimension::k2D;
                const auto expected = DescribeSurface(single);
                const auto actual = DescribeSurface(linear);
                Require(actual.guestBytes == expected.guestBytes && actual.layerBytes == expected.layerBytes && actual.sliceLinearBytes == expected.sliceLinearBytes && actual.mips.size() == expected.mips.size(), "linear multisampled descriptors must retain the existing geometry path");
                const auto& mip = actual.mips.front();
                const auto& baseline = expected.mips.front();
                Require(mip.tiledSize == baseline.tiledSize && mip.linearSize == baseline.linearSize && mip.pitchBytes == baseline.pitchBytes && mip.blocksPerRow == baseline.blocksPerRow, "linear multisampled descriptors changed existing mip geometry");
            }
        }
    }
    Fields fewerFragments = multisampled;
    fewerFragments.maxMip = 1;
    rejectFields(fewerFragments, "same sample count");
    Fields singleSampleType = multisampled;
    singleSampleType.lastLevel = 0;
    singleSampleType.maxMip = 0;
    const auto oneFragment = DecodeTextureResource(pack(singleSampleType));
    Require(oneFragment.dimension == TextureDimension::k2D && oneFragment.samples == 1 && oneFragment.width == 297 && oneFragment.height == 297 && oneFragment.mipCount == 1, "a one-fragment multisampled descriptor did not decode as the single-sample 2D image it describes");
    Fields offsetLevel = multisampled;
    offsetLevel.baseLevel = 1;
    rejectFields(offsetLevel, "same sample count");
    Fields multisampledSlice = multisampled;
    multisampledSlice.depth = 1;
    rejectFields(multisampledSlice, "nonzero depth or base array");
    multisampledSlice.depth = 0;
    multisampledSlice.baseArray = 1;
    rejectFields(multisampledSlice, "nonzero depth or base array");
    Fields multisampledArray = multisampled;
    multisampledArray.typeRaw = 15;
    rejectFields(multisampledArray, "unsupported image type");

    for (const auto format : {7u, 22u}) {
        for (const auto log2 : {1u, 2u, 3u}) {
            auto nativeDepth = base;
            nativeDepth.typeRaw = 14;
            nativeDepth.format = format;
            nativeDepth.tileModeRaw = 24;
            nativeDepth.lastLevel = log2;
            nativeDepth.maxMip = log2;
            nativeDepth.msaaDepth = true;
            const auto decoded = DecodeTextureResource(pack(nativeDepth));
            Require(decoded.iterate256 && decoded.samples == (1u << log2) && decoded.tileMode == TextureTileMode::kZ64KBX && decoded.format == format, "a native multisampled depth descriptor lost ITERATE_256 or its identity");
            Require(decoded.mipCount == 1 && decoded.allocatedMipCount == 1 && decoded.baseLevel == 0 && decoded.lastLevel == 0, "native multisampled depth retained sample counts as mip levels");
            auto wrongTile = nativeDepth;
            wrongTile.tileModeRaw = 27;
            rejectFields(wrongTile, "ITERATE_256");
            auto wrongFormat = nativeDepth;
            wrongFormat.format = 56;
            rejectFields(wrongFormat, "ITERATE_256");
            auto wrongType = nativeDepth;
            wrongType.typeRaw = 9;
            rejectFields(wrongType, "ITERATE_256");
            wrongType.typeRaw = 15;
            rejectFields(wrongType, "ITERATE_256");
            auto mismatchedSamples = nativeDepth;
            mismatchedSamples.maxMip = log2 - 1u;
            rejectFields(mismatchedSamples, "same sample count");
        }
    }
    Fields badType = base;
    badType.typeRaw = 0;
    rejectFields(badType, "unsupported image type");

    Fields badSel = base;
    badSel.dstSelX = 2;
    rejectFields(badSel, "invalid destination channel selector");
    badSel = base;
    badSel.dstSelW = 3;
    rejectFields(badSel, "invalid destination channel selector");

    Fields zeroAddress = base;
    zeroAddress.base40 = 0;
    rejectFields(zeroAddress, "null base address");

    Fields minLod = base;
    minLod.maxMip = 4;
    minLod.baseLevel = 1;
    minLod.lastLevel = 3;
    minLod.minLod = 0x180;
    auto clamped = DecodeTextureResource(pack(minLod));
    Require(clamped.minLod == 0x180 && EffectiveMinLod(clamped) == 1.5f, "MIN_LOD 1.5 over levels 1..3 did not clamp at 1.5");
    minLod.minLod = 0x100;
    clamped = DecodeTextureResource(pack(minLod));
    Require(EffectiveMinLod(clamped) == 0.0f, "MIN_LOD at BASE_LEVEL cannot bind but was applied");
    minLod.minLod = 0x0c0;
    clamped = DecodeTextureResource(pack(minLod));
    Require(EffectiveMinLod(clamped) == 0.0f, "MIN_LOD below BASE_LEVEL cannot bind but was applied");
    minLod.minLod = 0xfff;
    clamped = DecodeTextureResource(pack(minLod));
    Require(EffectiveMinLod(clamped) == 3.0f, "MIN_LOD past the view's last level was not bounded by it");
    minLod.baseLevel = 0;
    minLod.minLod = 0x001;
    clamped = DecodeTextureResource(pack(minLod));
    Require(EffectiveMinLod(clamped) == 1.0f / 256.0f, "the smallest MIN_LOD step above level 0 was lost");
    Require(DecodeTextureResource(pack(base)).minLod == 0 && EffectiveMinLod(DecodeTextureResource(pack(base))) == 0.0f, "an unclamped descriptor gained a MIN_LOD");

    // Streaming feedback fields decode; nothing is reported back.
    Fields feedback = base;
    feedback.minLodWarn = 1;
    feedback.mipStatsCntId = 1;
    feedback.mipStatsCntEn = true;
    static_cast<void>(DecodeTextureResource(pack(feedback)));

    const auto unmodulated = DecodeTextureResource(pack(base));
    for (std::uint32_t perfMod = 0; perfMod < 8; ++perfMod) {
        Fields modulated = base;
        modulated.perfMod = perfMod;
        const auto decoded = DecodeTextureResource(pack(modulated));
        Require(decoded.baseAddress == unmodulated.baseAddress && decoded.width == unmodulated.width && decoded.height == unmodulated.height, "performance modulation changed texture storage");
        Require(decoded.depthOrLastArray == unmodulated.depthOrLastArray && decoded.baseArray == unmodulated.baseArray && decoded.mipCount == unmodulated.mipCount && decoded.baseLevel == unmodulated.baseLevel, "performance modulation changed texture subresources");
        Require(decoded.tileMode == unmodulated.tileMode && decoded.dimension == unmodulated.dimension && decoded.format == unmodulated.format, "performance modulation changed texture format or layout");
        Require(decoded.dstSelX == unmodulated.dstSelX && decoded.dstSelY == unmodulated.dstSelY && decoded.dstSelZ == unmodulated.dstSelZ && decoded.dstSelW == unmodulated.dstSelW, "performance modulation changed texture channel selectors");
        modulated.cornerSample = true;
        rejectFields(modulated, "corner sampling");
    }

    Fields badCorner = base;
    badCorner.cornerSample = true;
    rejectFields(badCorner, "corner sampling");

    Fields badPrt = base;
    badPrt.prtDefColor = true;
    rejectFields(badPrt, "partially resident default color");

    const auto sameDecode = [](const Fields& left, const Fields& right) {
        const auto a = DecodeTextureResource(pack(left));
        const auto b = DecodeTextureResource(pack(right));
        return a.baseAddress == b.baseAddress && a.width == b.width && a.height == b.height && a.depthOrLastArray == b.depthOrLastArray && a.baseArray == b.baseArray
            && a.mipCount == b.mipCount && a.baseLevel == b.baseLevel && a.lastLevel == b.lastLevel && a.tileMode == b.tileMode && a.dimension == b.dimension && a.format == b.format;
    };
    for (std::uint32_t pitch = 1; pitch < 16u; ++pitch) {
        Fields flatPitch = base;
        flatPitch.arrayPitch = pitch;
        Require(sameDecode(flatPitch, base), "ARRAY_PITCH changed a 2D T#, where only 3D images read it");
        Fields arrayPitch = base;
        arrayPitch.typeRaw = 13;
        arrayPitch.depth = 3;
        arrayPitch.baseArray = 1;
        Fields arrayWithPitch = arrayPitch;
        arrayWithPitch.arrayPitch = pitch;
        Require(sameDecode(arrayWithPitch, arrayPitch), "ARRAY_PITCH changed a 2D array T#, where only 3D images read it");
    }

    Fields volume = base;
    volume.typeRaw = 10;
    volume.width = 32;
    volume.height = 32;
    volume.depth = 15;
    volume.maxMip = 5;
    volume.lastLevel = 5;
    Fields uavVolume = volume;
    uavVolume.arrayPitch = 1;
    const auto uav = DecodeTextureResource(pack(uavVolume));
    Require(uav.dimension == TextureDimension::k3D && uav.depthOrLastArray == 15u && uav.baseArray == 0u && uav.baseLevel == 0u, "a 3D T# in UAV mode at level 0 lost its 16 slices");
    Require(sameDecode(uavVolume, volume), "a 3D T# in UAV mode at level 0 and slice 0 must decode as its SRV mode does");
    uavVolume.baseLevel = 1;
    rejectFields(uavVolume, "UAV mode (ARRAY_PITCH 1) binds a level other than 0");
    uavVolume.baseLevel = 0;
    uavVolume.baseArray = 2;
    rejectFields(uavVolume, "nonzero base array");
    uavVolume.baseArray = 0;
    uavVolume.arrayPitch = 2;
    rejectFields(uavVolume, "ARRAY_PITCH other than 0 (SRV) or 1 (UAV)");

    Fields gcnPitch = base;
    gcnPitch.arrayPitch = 1;
    ShaderRecompiler::SetGcnGuestShaders(true);
    try {
        rejectFields(gcnPitch, "nonzero array pitch");
    } catch (...) {
        ShaderRecompiler::SetGcnGuestShaders(false);
        throw;
    }
    ShaderRecompiler::SetGcnGuestShaders(false);

    Fields badMsaa = base;
    badMsaa.msaaDepth = true;
    rejectFields(badMsaa, "ITERATE_256");

    Fields blockSize = base;
    blockSize.maxUncompBlkSize = 1;
    blockSize.maxCompBlkSize = 1;
    Require(DecodeTextureResource(pack(blockSize)).baseAddress == DecodeTextureResource(pack(base)).baseAddress, "DCC block size overrides changed texture storage");

    Fields meta = base;
    meta.metaPipeAligned = true;
    meta.writeCompress = true;
    meta.dccColorTransf = true;
    meta.metaAddr = 1;
    const auto uncompressed = DecodeTextureResource(pack(meta));
    Require(uncompressed.dccAddress == 0 && !uncompressed.dccAlphaOnMsb, "DCC metadata without compression was decoded");
    meta.metaCompress = true;
    meta.dccAlphaPos = true;
    const auto compressed = DecodeTextureResource(pack(meta));
    Require(compressed.dccAddress == 0x100 && compressed.dccAlphaOnMsb, "DCC metadata was decoded wrongly");

    Fields storage = base;
    storage.base40 = 0x1000;
    storage.width = 1920;
    storage.height = 1080;
    storage.tileModeRaw = 27;
    storage.metaCompress = true;
    constexpr std::uint64_t storageBytes = 15u * 9u * 65536u;
    constexpr std::size_t extentKeys = 49152;
    std::vector<std::uint8_t> storageKeys(extentKeys + 256);
    const auto keysAddress = (reinterpret_cast<std::uintptr_t>(storageKeys.data()) + 255u) / 256u * 256u;
    const auto* keys = reinterpret_cast<const std::uint8_t*>(keysAddress);
    storage.metaAddr = keysAddress >> 8u;
    for (const bool pipeAligned : {true, false}) {
        storage.metaPipeAligned = pipeAligned;
        const auto image = DecodeTextureResource(pack(storage));
        const auto expected = pipeAligned ? extentKeys : static_cast<std::size_t>(storageBytes / 256u);
        std::fill(storageKeys.begin(), storageKeys.end(), std::uint8_t{0x00});
        MarkDccUncompressed(image.dccAddress, storageBytes, DccKeyCount(image, storageBytes));
        const auto stored = static_cast<std::size_t>(std::count(keys, keys + extentKeys, std::uint8_t{0xff}));
        Require(image.dccPipeAligned == pipeAligned && stored == expected && std::all_of(keys, keys + expected, [](std::uint8_t key) { return key == 0xff; }), std::string("a 1920x1080 SW_64KB_R_X storage image with ") + (pipeAligned ? "pipe-aligned" : "unaligned") + " DCC stored " + std::to_string(stored) + " uncompressed keys, expected " + std::to_string(expected));
    }

    for (std::uint32_t swizzle = 0; swizzle <= 5u; ++swizzle) {
        Fields borderSwizzle = base;
        borderSwizzle.bcSwizzle = swizzle;
        Require(DecodeTextureResource(pack(borderSwizzle)).bcSwizzle == swizzle, "a texture descriptor lost its BC swizzle " + std::to_string(swizzle));
    }
    for (std::uint32_t swizzle : {6u, 7u}) {
        Fields badSwizzle = base;
        badSwizzle.bcSwizzle = swizzle;
        rejectFields(badSwizzle, "reserved BC swizzle");
    }

    Fields badLevels = base;
    badLevels.baseLevel = 2;
    badLevels.lastLevel = 1;
    badLevels.maxMip = 1;
    rejectFields(badLevels, "base mip level past its last mip level");

    Fields partialMips = base;
    partialMips.lastLevel = 1;
    partialMips.maxMip = 2;
    const auto partial = DecodeTextureResource(pack(partialMips));
    Require(partial.lastLevel == 1 && partial.mipCount == 3, "a view over part of the mip chain decoded wrongly");

    Fields pastLast = base;
    pastLast.base40 = 0x55ea000ull;
    pastLast.format = 71;
    pastLast.width = 1920;
    pastLast.height = 1080;
    pastLast.tileModeRaw = 0x1b;
    pastLast.maxMip = 5;
    pastLast.baseLevel = 6;
    pastLast.lastLevel = 6;
    const auto tailView = DecodeTextureResource(pack(pastLast));
    Require(tailView.baseLevel == 6 && tailView.lastLevel == 6 && tailView.mipCount == 7, "a view one level past the last mip must address that level of the chain");
    auto allocated = tailView;
    allocated.mipCount = 6;
    const auto allocatedSurface = DescribeSurface(allocated);
    const auto viewSurface = DescribeSurface(tailView);
    Require(allocatedSurface.guestBytes == 0x1640000u && viewSurface.guestBytes == 0x1640000u, "a 1920x1080 64 bpp SW_64KB_R_X chain must take addrlib's 0x1640000 bytes with 6 and with 7 levels");
    constexpr std::array<std::uint64_t, 7> addrlibOffsets{0x650000u, 0x1d0000u, 0x90000u, 0x30000u, 0x10000u, 0u, 0u};
    for (std::uint32_t level = 0; level < 7; ++level) {
        Require(viewSurface.mips[level].tiledOffset == addrlibOffsets[level] && viewSurface.mips[level].tail == (level >= 5), "the 7-level chain must place each level at its addrlib offset");
        if (level < 6) Require(allocatedSurface.mips[level].tiledOffset == addrlibOffsets[level] && allocatedSurface.mips[level].tail == viewSurface.mips[level].tail && allocatedSurface.mips[level].tailX == viewSurface.mips[level].tailX && allocatedSurface.mips[level].tailY == viewSurface.mips[level].tailY, "the level past the last mip must not move the allocated levels");
    }
    Require(viewSurface.mips[5].tailX == 64 && viewSurface.mips[5].tailY == 0, "the last allocated level must sit in its addrlib tail slot");
    Require(viewSurface.mips[6].tailX == 0 && viewSurface.mips[6].tailY == 32, "the level past the last mip must sit in its addrlib tail slot");
    pastLast.lastLevel = 8;
    const auto deeperView = DecodeTextureResource(pack(pastLast));
    Require(deeperView.mipCount == 9, "a view past the last mip must cover every level it names");
    const auto deeperSurface = DescribeSurface(deeperView);
    Require(deeperSurface.guestBytes == 0x1640000u && deeperSurface.mips[7].tail && deeperSurface.mips[7].tailX == 32 && deeperSurface.mips[7].tailY == 0 && deeperSurface.mips[8].tail && deeperSurface.mips[8].tailX == 0 && deeperSurface.mips[8].tailY == 16, "levels 7 and 8 must sit in their addrlib tail slots");

    Fields pastLinear = base;
    pastLinear.maxMip = 1;
    pastLinear.baseLevel = 2;
    pastLinear.lastLevel = 2;
    const auto linearLevel = DecodeTextureResource(pack(pastLinear));
    Require(linearLevel.width == 4 && linearLevel.height == 4 && linearLevel.mipCount == 1 && linearLevel.baseLevel == 0, "level 2 of a 16x16 linear chain with MAX_MIP 1 must read as a 4x4 surface at the chain's address");
    auto linearChain = partial;
    linearChain.mipCount = 2;
    const auto linearAllocated = DescribeSurface(linearChain).guestBytes;
    linearChain.mipCount = 3;
    Require(linearAllocated == 0x1800u && DescribeSurface(linearChain).guestBytes == 0x1c00u, "a third level must grow a 16x16 32 bpp linear chain from addrlib's 0x1800 to 0x1c00 bytes");

    Fields pastUntailed = pastLast;
    pastUntailed.maxMip = 0;
    pastUntailed.baseLevel = 1;
    pastUntailed.lastLevel = 1;
    pastUntailed.perfMod = 4;
    const auto untailedLevel = DecodeTextureResource(pack(pastUntailed));
    Require(untailedLevel.width == 960 && untailedLevel.height == 540 && untailedLevel.mipCount == 1 && untailedLevel.baseLevel == 0, "level 1 of a one-level 1920x1080 SW_64KB_R_X surface must read as a 960x540 surface at the same address");
    auto untailedChain = tailView;
    untailedChain.mipCount = 1;
    const auto untailedAllocated = DescribeSurface(untailedChain).guestBytes;
    untailedChain.mipCount = 2;
    Require(untailedAllocated == 0xff0000u && DescribeSurface(untailedChain).guestBytes == 0x1470000u, "a second level must grow a 1920x1080 64 bpp SW_64KB_R_X surface from addrlib's 0xff0000 to 0x1470000 bytes");

    RunR128TextureTests();
    RunLevelPastLastMipTests();

    std::array<std::uint32_t, 4> shortWords{};
    reject([&] { DecodeTextureResource(shortWords); }, "8 dwords");

    Require(MatchesGuestDimension(Shape::Image1D, TextureDimension::k1D), "1D shape must match 1D dimension");
    Require(!MatchesGuestDimension(Shape::Image1D, TextureDimension::k2D), "1D shape must not match 2D dimension");
    Require(MatchesGuestDimension(Shape::Image2D, TextureDimension::k2D), "2D shape must match 2D dimension");
    Require(!MatchesGuestDimension(Shape::Image2D, TextureDimension::k2DArray), "2D shape must not match 2D array dimension");
    Require(MatchesGuestDimension(Shape::Image2DArray, TextureDimension::k2DArray), "2D array shape must match 2D array dimension");
    Require(MatchesGuestDimension(Shape::Image2DMultisample, TextureDimension::k2DMsaa), "multisampled shape must match the multisampled dimension");
    Require(!MatchesGuestDimension(Shape::Image2DMultisample, TextureDimension::k2D), "multisampled shape must not match 2D dimension");
    Require(MatchesGuestDimension(Shape::Image2DMultisampleArray, TextureDimension::k2DMsaa), "multisampled array shape must match the multisampled dimension");
    Require(!MatchesGuestDimension(Shape::Image2DMultisampleArray, TextureDimension::k2DArray), "multisampled array shape must not match 2D array dimension");
    Require(!MatchesGuestDimension(Shape::Image2D, TextureDimension::k2DMsaa), "2D shape must not match the multisampled dimension");
    Require(MatchesGuestDimension(Shape::Image2DArray, TextureDimension::kCube), "a cube must be readable as a 2D array of its faces");
    Require(MatchesGuestDimension(Shape::ImageCube, TextureDimension::kCube), "cube shape must match cube dimension");
    Require(!MatchesGuestDimension(Shape::ImageCube, TextureDimension::k1D), "cube shape must not match 1D dimension");
    Require(!MatchesGuestDimension(Shape::Image3D, TextureDimension::k1D), "3D shape must never match a guest dimension");
    Require(!MatchesGuestDimension(Shape::Image3D, TextureDimension::k2D), "3D shape must never match a guest dimension");
    Require(!MatchesGuestDimension(Shape::Image3D, TextureDimension::k2DArray), "3D shape must never match a guest dimension");
    Require(!MatchesGuestDimension(Shape::Image3D, TextureDimension::kCube), "3D shape must never match a guest dimension");

    const auto layered = [](TextureDimension dimension, std::uint32_t lastLayer, std::uint32_t baseArray = 0) {
        GuestTextureResource resource{};
        resource.dimension = dimension;
        resource.depthOrLastArray = lastLayer;
        resource.baseArray = baseArray;
        return resource;
    };
    const auto twoSlices = layered(TextureDimension::k2DArray, 1);
    Require(ArrayLayersServeView(twoSlices, layered(TextureDimension::k2D, 0)), "a 2D texture must view the first layer of a 2D array color surface (slice-0 view with MIP0_DEPTH 1)");
    Require(ArrayLayersServeView(twoSlices, twoSlices), "a 2D array must view the same 2D array");
    Require(ArrayLayersServeView(layered(TextureDimension::k2DArray, 3), twoSlices), "a 2D array must view the first layers of a larger 2D array");
    Require(!ArrayLayersServeView(twoSlices, layered(TextureDimension::k2DArray, 3)), "a 2D array view must not reach past the surface's layers");
    Require(!ArrayLayersServeView(twoSlices, layered(TextureDimension::k2D, 0, 1)), "a 2D view of a later layer must not be served by the array's first layer");
    Require(ArrayLayersServeView(layered(TextureDimension::k2D, 0), layered(TextureDimension::k2D, 0)), "a 2D texture must view the same 2D surface");
    Require(!ArrayLayersServeView(layered(TextureDimension::k2D, 0), twoSlices), "a 2D surface must not serve a 2D array view");
    Require(ArrayLayersServeView(layered(TextureDimension::k2D, 0), layered(TextureDimension::k2DArray, 0)), "a 2D surface must serve a one-slice 2D array view");
    Require(!ArrayLayersServeView(layered(TextureDimension::k2D, 0), layered(TextureDimension::k2DArray, 1, 1)), "a 2D surface must not serve a 2D array view of a later slice");
    Require(!ArrayLayersServeView(layered(TextureDimension::k2D, 0), layered(TextureDimension::k2DArray, 0, 1)), "a 2D surface must not serve a one-slice 2D array view whose base slice is not 0");
    Require(!ArrayLayersServeView(layered(TextureDimension::k2D, 0), layered(TextureDimension::k1DArray, 0)), "a 2D surface must not serve a one-slice 1D array view");
    Require(!ArrayLayersServeView(layered(TextureDimension::k3D, 1), layered(TextureDimension::k2D, 0)), "a 3D surface's first slice must not serve a 2D texture");
    Require(!ArrayLayersServeView(layered(TextureDimension::kCube, 5), layered(TextureDimension::k2D, 0)), "a cube's first face must not serve a 2D texture");
    Require(StorageDimension(layered(TextureDimension::k2DArray, 0)) == TextureDimension::k2D, "a one-slice 2D array must store as its 2D surface");
    Require(StorageDimension(layered(TextureDimension::k2DArray, 1)) == TextureDimension::k2DArray, "a 2D array of two slices must store as a 2D array");
    Require(StorageDimension(layered(TextureDimension::k2DArray, 1, 1)) == TextureDimension::k2DArray, "a one-slice view of a later slice must store as a 2D array");
    Require(StorageDimension(layered(TextureDimension::k2DArray, 0, 1)) == TextureDimension::k2DArray, "a 2D array whose base slice is not 0 must store as a 2D array");
    Require(StorageDimension(layered(TextureDimension::k1DArray, 0)) == TextureDimension::k1DArray, "a one-slice 1D array must store as a 1D array");
    Require(StorageDimension(layered(TextureDimension::k2D, 0)) == TextureDimension::k2D, "a 2D surface must store as a 2D surface");

    Fields streamed = base;
    streamed.minLodWarn = 0xabc;
    streamed.mipStatsCntEn = true;
    streamed.mipStatsCntId = 0x5a;
    Require(SampledTexturesShareEntry(pack(base), pack(streamed)), "T#s differing only in MIN_LOD_WARN, MIP_STATS_COUNTER_EN and MIP_STATS_COUNTER_ID must share a sampled texture entry");
    for (const auto& field : {&Fields::minLodWarn, &Fields::mipStatsCntId}) {
        Fields one = base;
        one.*field = 1;
        Require(SampledTexturesShareEntry(pack(base), pack(one)), "a T# differing in one streaming-feedback field must share a sampled texture entry");
    }
    Fields layeredTwoD = base;
    layeredTwoD.baseArray = 1;
    Require(SampledTexturesShareEntry(pack(base), pack(layeredTwoD)), "2D T#s differing only in the ignored BASE_ARRAY must share a sampled texture entry");
    Fields line = base;
    line.typeRaw = 8;
    line.height = 1;
    Fields tallLine = line;
    tallLine.height = 4;
    tallLine.depth = 2;
    tallLine.baseArray = 1;
    Require(SampledTexturesShareEntry(pack(line), pack(tallLine)), "1D T#s differing only in the ignored HEIGHT, DEPTH and BASE_ARRAY must share a sampled texture entry");
    Fields slices = base;
    slices.typeRaw = 13;
    slices.depth = 2;
    Fields laterSlice = slices;
    laterSlice.baseArray = 1;
    Require(!SampledTexturesShareEntry(pack(slices), pack(laterSlice)), "2D array T#s with different BASE_ARRAY must not share a sampled texture entry");
    Fields moved = streamed;
    moved.base40 = base.base40 + 1;
    Require(!SampledTexturesShareEntry(pack(base), pack(moved)), "T#s with different base addresses must not share a sampled texture entry");
    Fields reformatted = streamed;
    reformatted.format = 57;
    Require(!SampledTexturesShareEntry(pack(base), pack(reformatted)), "T#s with different formats must not share a sampled texture entry");
    Fields cornered = base;
    cornered.cornerSample = true;
    Require(!SampledTexturesShareEntry(pack(base), pack(cornered)), "T#s differing in a field next to the feedback fields must not share a sampled texture entry");

    Fields arrayFields = base;
    arrayFields.typeRaw = 13;
    arrayFields.depth = 1536;
    arrayFields.baseArray = 3;
    const auto arrayWords = pack(arrayFields);
    std::array<std::uint32_t, 8> narrowed{};
    Require(FirstLayerDescriptor(arrayWords, narrowed), "a 2D array T# naming more than its base slice must narrow to that slice");
    const auto slice = DecodeTextureResource(narrowed);
    const auto whole = DecodeTextureResource(arrayWords);
    Require(slice.dimension == TextureDimension::k2DArray && slice.baseArray == 3 && slice.depthOrLastArray == 3, "a narrowed 2D array T# must name its base slice alone");
    Require(slice.baseAddress == whole.baseAddress && slice.width == whole.width && slice.format == whole.format && slice.mipCount == whole.mipCount && slice.tileMode == whole.tileMode, "narrowing a 2D array T# must keep every other field");
    Require(!SampledTexturesShareEntry(arrayWords, narrowed), "a narrowed 2D array T# must not share the whole array's sampled texture entry");
    Fields single = arrayFields;
    single.depth = 3;
    Require(!FirstLayerDescriptor(pack(single), narrowed), "a 2D array T# of its base slice alone needs no narrowing");
    Require(!FirstLayerDescriptor(baseWords, narrowed), "a 2D T# needs no narrowing");

    const std::array<std::uint32_t, 8> gcnTexture{0x00001000u, 0x00a000c0u, 0x0003c00fu, 0x90800facu, 0x0001e000u, 0u, 0u, 0u};
    auto gcnNullBase = gcnTexture;
    gcnNullBase[0] = 0u;
    ShaderRecompiler::SetGcnGuestShaders(true);
    const auto gcnWords = ShaderRecompiler::GcnImageWords(std::span<const std::uint32_t, 8>(gcnTexture));
    const auto gcnResult = DecodeTextureResource(gcnWords);
    const auto narrowGcn = DecodeTextureResource(R128TextureWords(gcnWords));
    const bool gcnNull = IsNullTextureResource(ShaderRecompiler::GcnImageWords(std::span<const std::uint32_t, 8>(gcnNullBase)));
    const auto gcnAllocation = TextureResourceAllocationAddress(ShaderRecompiler::GcnImageWords(std::span<const std::uint32_t, 8>(gcnTexture)));
    ShaderRecompiler::SetGcnGuestShaders(false);
    Require(narrowGcn.tileMode == gcnResult.tileMode && narrowGcn.gcnPitch == gcnResult.gcnPitch, "R128 normalization changed GCN tiling or pitch");
    Require(gcnResult.baseAddress == 0x100000u, "a PS4 T# took MTYPE_L2 above its 38-bit base as address bits");
    Require(gcnNull, "a PS4 T# with a zero base and MTYPE_L2 set was not classified as null");
    Require(gcnAllocation && *gcnAllocation == gcnResult.baseAddress, "a PS4 T# with MTYPE_L2 set looked up its allocation at an address other than its 38-bit base");

    const auto gcnBase = [](std::uint32_t tilingIndex, std::uint32_t base) {
        const std::array<std::uint32_t, 8> words{base, 0x1cc00000u, 127u | (63u << 14u), 0x90000facu | (tilingIndex << 20u), 127u << 13u, 0u, 0u, 0u};
        const auto converted = ShaderRecompiler::GcnImageWords(std::span<const std::uint32_t, 8>(words));
        ShaderRecompiler::SetGcnGuestShaders(true);
        const auto resource = DecodeTextureResource(converted);
        const auto allocation = TextureResourceAllocationAddress(converted);
        ShaderRecompiler::SetGcnGuestShaders(false);
        Require(allocation == resource.baseAddress, "a PS4 T# looked up its allocation at an address other than its base without the swizzle");
        return std::pair{resource.baseAddress, resource.pipeBankXor};
    };
    Require(gcnBase(14u, 0x000010a0u) == std::pair<std::uint64_t, std::uint32_t>{0x108000u, 4u << 11u}, "a 2D-tiled PS4 T# took the bank swizzle of its base as address bits");
    Require(gcnBase(14u, 0x000010e2u) == std::pair<std::uint64_t, std::uint32_t>{0x108000u, (12u << 11u) | (2u << 8u)}, "a 2D-tiled PS4 T# took the pipe swizzle of its base as address bits");
    Require(gcnBase(14u, 0x00001080u) == std::pair<std::uint64_t, std::uint32_t>{0x108000u, 0u}, "bit 15 of a 2D-tiled PS4 T# base is an address bit, not a bank bit");
    Require(gcnBase(13u, 0x000010a0u) == std::pair<std::uint64_t, std::uint32_t>{0x10a000u, 0u}, "a 1D-tiled PS4 T# has no bank swizzle in its base");

    const std::array<std::pair<std::uint32_t, TextureTileMode>, 4> gcnOneDArrayModes{{{5u, TextureTileMode::kGcnThin1D}, {9u, TextureTileMode::kGcnDisplay1D}, {13u, TextureTileMode::kGcnThin1D}, {14u, TextureTileMode::kGcnThin2D}}};
    for (const auto& [tilingIndex, expectedMode] : gcnOneDArrayModes) {
        const std::array<std::uint32_t, 8> gcnOneDArray{0x00001000u, 0x00a000c0u, 0x0000003fu, 0xc0000facu | (tilingIndex << 20u), 0x000fe000u, 3u << 13u, 0u, 0u};
        auto gcnTwoDArray = gcnOneDArray;
        gcnTwoDArray[3] = (gcnOneDArray[3] & 0x0fffffffu) | 0xd0000000u;
        ShaderRecompiler::SetGcnGuestShaders(true);
        const auto oneD = DecodeTextureResource(ShaderRecompiler::GcnImageWords(std::span<const std::uint32_t, 8>(gcnOneDArray)));
        const auto twoD = DecodeTextureResource(ShaderRecompiler::GcnImageWords(std::span<const std::uint32_t, 8>(gcnTwoDArray)));
        ShaderRecompiler::SetGcnGuestShaders(false);
        Require(oneD.dimension == TextureDimension::k1DArray && oneD.tileMode == expectedMode && oneD.width == 64u && oneD.height == 1u && oneD.depthOrLastArray == 3u && oneD.gcnPitch == 128u, "a PS4 1D array T# with a tiled PS4 tile mode index decoded incorrectly");
        const auto oneDGeometry = DescribeSurface(oneD);
        const auto twoDGeometry = DescribeSurface(twoD);
        Require(oneDGeometry.layers == 4u && oneDGeometry.layers == twoDGeometry.layers && oneDGeometry.layerBytes == twoDGeometry.layerBytes && oneDGeometry.guestBytes == twoDGeometry.guestBytes && oneDGeometry.mips.size() == twoDGeometry.mips.size() && oneDGeometry.mips[0].tiledSize == twoDGeometry.mips[0].tiledSize && oneDGeometry.mips[0].pitchBytes == twoDGeometry.mips[0].pitchBytes, "a PS4 1D array was not laid out like the height-1 2D array the PS4 tile mode table describes");
    }

    GuestTextureResource keyed{};
    keyed.baseAddress = 0x12340000u;
    keyed.width = 2560u;
    keyed.height = 1440u;
    keyed.mipCount = 1u;
    keyed.tileMode = TextureTileMode::kR64KBX;
    keyed.dimension = TextureDimension::k2D;
    keyed.format = 11u;
    keyed.dstSelX = 4u;
    keyed.dstSelY = 5u;
    keyed.dstSelZ = 6u;
    keyed.dstSelW = 7u;
    for (const auto& [alphaOnMsb, pipeAligned] : {std::pair{true, true}, std::pair{false, false}}) {
        keyed.dccAddress = 0xfb6d000000ull + (alphaOnMsb ? 0x1200u : 0x3400u);
        keyed.dccAlphaOnMsb = alphaOnMsb;
        keyed.dccPipeAligned = pipeAligned;
        const auto words = EncodeTextureResource(keyed);
        const auto decoded = DecodeTextureResource(words);
        Require(decoded.dccAddress == keyed.dccAddress && decoded.dccAlphaOnMsb == alphaOnMsb && decoded.dccPipeAligned == pipeAligned && decoded.fmaskCmaskAddress == 0u && decoded.baseAddress == keyed.baseAddress && decoded.width == keyed.width && decoded.height == keyed.height && decoded.format == keyed.format && decoded.tileMode == keyed.tileMode && decoded.dimension == keyed.dimension, "an encoded texture descriptor with DCC keys did not decode to the same keys and surface");
    }
    keyed.dccAddress = 0x12345680u;
    reject([&] { static_cast<void>(EncodeTextureResource(keyed)); }, "DCC key address has no texture descriptor encoding");
    keyed.dccAddress = 0x123400u;
    keyed.dimension = TextureDimension::k2DMsaa;
    keyed.samples = 2u;
    reject([&] { static_cast<void>(EncodeTextureResource(keyed)); }, "single-level multisampled surfaces without metadata");
    keyed.samples = 1u;
    keyed.dimension = TextureDimension::k2DArray;
    keyed.depthOrLastArray = 5u;
    keyed.baseArray = 2u;
    keyed.dccAddress = 0xfb6d005600ull;
    keyed.dccAlphaOnMsb = false;
    keyed.dccPipeAligned = true;
    const auto keyedArray = DecodeTextureResource(EncodeTextureResource(keyed));
    Require(keyedArray.dimension == TextureDimension::k2DArray && keyedArray.depthOrLastArray == 5u && keyedArray.baseArray == 2u && keyedArray.dccAddress == keyed.dccAddress && !keyedArray.dccAlphaOnMsb && keyedArray.dccPipeAligned && keyedArray.baseAddress == keyed.baseAddress, "an encoded 2D array texture descriptor with DCC keys did not decode to the same slices and keys");
    keyed.dimension = TextureDimension::k2D;
    keyed.depthOrLastArray = 0u;
    keyed.baseArray = 0u;
    keyed.mipCount = 4u;
    keyed.baseLevel = 2u;
    keyed.lastLevel = 2u;
    const auto keyedMip = DecodeTextureResource(EncodeTextureResource(keyed));
    Require(keyedMip.mipCount == 4u && keyedMip.baseLevel == 2u && keyedMip.lastLevel == 2u && keyedMip.dccAddress == keyed.dccAddress && keyedMip.width == keyed.width && keyedMip.height == keyed.height && keyedMip.baseAddress == keyed.baseAddress, "an encoded texture descriptor of one mip of a chain with DCC keys did not decode to the same levels and keys");
    keyed.mipCount = 1u;
    keyed.baseLevel = 0u;
    keyed.lastLevel = 0u;
    keyed.dccAddress = 0xfedcba987600ull;
    Require(DecodeTextureResource(EncodeTextureResource(keyed)).dccAddress == keyed.dccAddress, "an encoded texture descriptor with DCC keys above 2^40 did not decode to the same key address");
    keyed.dccAddress = 0x1000000000000ull;
    reject([&] { static_cast<void>(EncodeTextureResource(keyed)); }, "DCC key address has no texture descriptor encoding");

    const auto gcnLayered = [](std::uint32_t type, std::uint32_t depth, std::uint32_t lastArray, bool pow2Pad, std::uint32_t lastLevel) {
        const std::array<std::uint32_t, 8> words{0x00001000u, 0x00a00000u, 63u | (63u << 14u), 0x00d00facu | (lastLevel << 16u) | (pow2Pad ? 1u << 25u : 0u) | (type << 28u), depth | (63u << 13u), lastArray << 13u, 0u, 0u};
        ShaderRecompiler::SetGcnGuestShaders(true);
        const auto resource = DecodeTextureResource(ShaderRecompiler::GcnImageWords(std::span<const std::uint32_t, 8>(words)));
        ShaderRecompiler::SetGcnGuestShaders(false);
        return resource;
    };
    struct GcnLayeredCase {
        const char* name;
        std::uint32_t type;
        std::uint32_t depth;
        std::uint32_t lastArray;
        bool pow2Pad;
        std::uint32_t allocatedSlices;
    };
    std::string gcnLayeredFailures;
    for (const auto& item : {
             GcnLayeredCase{"2D array viewing 4 of 8 slices", 13u, 7u, 3u, false, 8u},
             GcnLayeredCase{"2D array viewing 1 of 8 slices", 13u, 7u, 0u, false, 8u},
             GcnLayeredCase{"cube viewing 1 of 2 cubes", 11u, 1u, 5u, false, 12u},
             GcnLayeredCase{"2D array with DEPTH below LAST_ARRAY", 13u, 1u, 3u, false, 4u},
             GcnLayeredCase{"padded 2D array viewing 3 of 5 slices", 13u, 4u, 2u, true, 8u}}) {
        const auto geometry = DescribeSurface(gcnLayered(item.type, item.depth, item.lastArray, item.pow2Pad, 1u));
        const auto check = [&](const char* what, std::uint64_t actual, std::uint64_t expected) {
            if (actual != expected) gcnLayeredFailures += std::string("; ") + item.name + ": " + what + " is " + std::to_string(actual) + ", expected " + std::to_string(expected);
        };
        check("level 1 offset", geometry.mips[1].tiledOffset, item.allocatedSlices * 16384ull);
        check("guest size", geometry.guestBytes, item.allocatedSlices * (16384ull + 4096ull));
        check("layer count", geometry.layers, item.lastArray + 1u);
    }
    const auto gcnSingleLevel = DescribeSurface(gcnLayered(13u, 7u, 3u, false, 0u));
    if (gcnSingleLevel.guestBytes != 4u * 16384u) gcnLayeredFailures += "; single-level 2D array viewing 4 of 8 slices: guest size is " + std::to_string(gcnSingleLevel.guestBytes) + ", expected 65536";
    if (!SameSurfaceLayout(gcnLayered(9u, 0u, 0u, false, 1u), gcnLayered(13u, 0u, 0u, false, 1u))) gcnLayeredFailures += "; a two-level 2D T# and the same surface as a one-slice 2D array have different layouts";
    Require(gcnLayeredFailures.empty(), "PS4 layered T# layout" + gcnLayeredFailures);
    RunRememberedRejectionTests();
    RunUnmappedArrayViewTests();
}
