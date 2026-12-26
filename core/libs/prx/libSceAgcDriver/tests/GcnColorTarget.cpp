#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/QueueState.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestArena.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

int failures = 0;

void Check(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", what);
    ++failures;
}

template <typename Function>
std::string Failure(Function function) {
    try {
        function();
    } catch (const std::exception& error) {
        return error.what();
    }
    return {};
}

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 64;
constexpr std::uint32_t Format8888 = 10u;
constexpr std::uint32_t BlendClamp = 1u << 15u;
constexpr std::uint32_t FastClear = 1u << 13u;
constexpr std::uint32_t Compression = 1u << 14u;
constexpr std::uint32_t LinearGeneral = 1u << 7u;
constexpr std::uint32_t CmaskIsLinear = 1u << 19u;
constexpr std::uint32_t Thin1D = 13u;
constexpr std::uint32_t Display2D = 10u;
constexpr std::uint32_t Thin2D = 14u;
constexpr std::uint32_t TiledWidth = 128;
constexpr std::uint32_t TiledHeight = 64;
constexpr std::size_t TiledSliceBytes = TiledWidth * TiledHeight * 4u;
constexpr std::size_t SliceMemoryBytes = 4u * TiledSliceBytes;

constexpr std::size_t ColorBytes = Width * Height * 4u;
constexpr std::size_t CmaskBytes = 512u;
constexpr std::size_t MemoryBytes = 65536u;
constexpr std::size_t FmaskOffset = ColorBytes + 4096u;
constexpr std::size_t MultisampledSliceMemoryBytes = 8u * ColorBytes;
std::byte* colorMemory = nullptr;
std::byte* cmaskMemory = nullptr;
std::byte* fmaskMemory = nullptr;

std::byte* LowMemory(std::size_t bytes) {
#ifdef _WIN32
    auto* block = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, 65536));
    if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
    return block;
#elif defined(__APPLE__)
    constexpr std::uint32_t ReadWriteProtection = 0x04;
    auto* block = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, 65536));
    if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, bytes, ReadWriteProtection, bytes);
    return block;
#else
#ifdef ANYPS5_ENABLE_ASAN
    constexpr std::uintptr_t FirstHint = 0x60000000;
    constexpr std::uintptr_t MinimumStride = std::uintptr_t{1} << 12u;
#else
    constexpr std::uintptr_t FirstHint = std::uintptr_t{1} << 32u;
    constexpr std::uintptr_t MinimumStride = std::uintptr_t{1} << 32u;
#endif
    const std::uintptr_t rounded = (bytes + 0xfffu) & ~std::uintptr_t{0xfffu};
    const std::uintptr_t stride = rounded < MinimumStride ? MinimumStride : rounded;
    static std::uintptr_t next = FirstHint;
    for (std::uintptr_t hint = next; hint < (std::uintptr_t{1} << 40u); hint += stride) {
        void* mapped = mmap(reinterpret_cast<void*>(hint), bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
        if (mapped != MAP_FAILED) {
            next = hint + stride;
            return static_cast<std::byte*>(mapped);
        }
    }
    return nullptr;
#endif
}

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

void SetTarget(AgcDriver::Registers& cx, std::uint32_t samples, std::uint32_t fragments, std::uint32_t flags, bool cmask = true, std::uint64_t fmask = 0) {
    cx[0x318] = static_cast<std::uint32_t>(AddressOf(colorMemory) >> 8u);
    cx[0x319] = Width / 8u - 1u;
    cx[0x31a] = Width * Height / 64u - 1u;
    cx[0x31b] = 0u;
    cx[0x31c] = (Format8888 << 2u) | BlendClamp | flags;
    cx[0x31d] = Thin1D | (static_cast<std::uint32_t>(std::countr_zero(samples)) << 12u) | (static_cast<std::uint32_t>(std::countr_zero(fragments)) << 15u);
    cx[0x31f] = cmask ? static_cast<std::uint32_t>(AddressOf(cmaskMemory) >> 8u) : 0u;
    cx[0x320] = static_cast<std::uint32_t>(CmaskBytes / 128u - 1u);
    cx[0x321] = static_cast<std::uint32_t>(fmask >> 8u);
    cx[0x322] = Width * Height / 64u - 1u;
}

AgcDriver::Graphics::ColorTarget Decode(std::uint32_t samples, std::uint32_t fragments, std::uint32_t flags, bool cmask = true, std::uint64_t fmask = 0) {
    AgcDriver::Registers cx;
    SetTarget(cx, samples, fragments, flags, cmask, fmask);
    return AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
}

void MultisampledTargetsDecode() {
    const auto cleared = Decode(4u, 4u, FastClear | Compression);
    Check(cleared.samples == 4u, "a 4x GCN color target did not decode with 4 samples");
    Check(cleared.cmaskAddress == AddressOf(cmaskMemory) && cleared.cmaskBytes == CmaskBytes, "a 4x GCN color target lost its CMASK address or size");
    Check(cleared.cmaskFastClear, "a 4x GCN color target with FAST_CLEAR is not a CMASK fast clear");
    const auto compressed = Decode(8u, 8u, Compression);
    Check(compressed.samples == 8u && compressed.cmaskAddress == AddressOf(cmaskMemory) && !compressed.cmaskFastClear, "an 8x FMASK-compressed GCN color target decoded wrong");
    const auto plain = Decode(2u, 2u, 0u);
    Check(plain.samples == 2u && plain.cmaskAddress == 0u, "a 2x GCN color target without compression took a CMASK");
    Check(Failure([] { Decode(4u, 4u, FastClear, false); }).find("has no CMASK address") != std::string::npos, "a 4x GCN fast clear without a CMASK address was accepted");
}

void CmaskLinearDecode() {
    const auto tiled = Decode(1u, 1u, FastClear);
    const auto linear = Decode(1u, 1u, FastClear | CmaskIsLinear);
    Check(!tiled.cmaskLinear && linear.cmaskLinear, "CB_COLOR_INFO CMASK_IS_LINEAR did not decode into the color target");
}

void GcnCmaskTileOrder() {
    using AgcDriver::Graphics::GcnCmaskLayout;
    Check(GcnCmaskLayout(896u, 832u).Bytes() == 8192u, "an 896x832 GCN CMASK is not 8192 bytes (CB_COLOR_CMASK_SLICE 0x3f)");
    Check(GcnCmaskLayout(128u, 128u).Bytes() == 2048u && GcnCmaskLayout(512u, 256u).Bytes() == 2048u && GcnCmaskLayout(1024u, 256u).Bytes() == 2048u, "a GCN CMASK of one or two 512x256 macro tiles is not padded to the 2048 bytes of one interleave of every pipe");
    Check(GcnCmaskLayout(1920u, 1080u).Bytes() == 20480u, "a 1920x1080 GCN CMASK is not padded to 2048x1280");
    const GcnCmaskLayout layout(896u, 832u);
    Check(layout.Nibble(0u, 0u) == 0u && layout.Nibble(1u, 1u) == 1u && layout.Nibble(2u, 3u) == 2u && layout.Nibble(3u, 2u) == 3u, "the four pipe 0 tiles of the first 4x4 tile block are not the first four CMASK nibbles");
    Check(layout.Nibble(1u, 0u) == 512u && layout.Nibble(0u, 1u) == 513u, "the first pipe 1 tiles do not start the second 256-byte pipe interleave");
    Check(layout.Nibble(4u, 0u) == 2048u && layout.Nibble(0u, 4u) == 2080u, "a pipe 4 tile is not in the fifth pipe interleave");
    Check(layout.Nibble(8u, 0u) == 4u, "the third 4x4 tile block of pipe 0 does not follow the first in its pipe");
    Check(layout.Nibble(64u, 0u) == 256u && layout.Nibble(65u, 0u) == 768u, "the second macro tile of a row does not start 128 bytes into each pipe interleave");
    Check(layout.Nibble(0u, 32u) == 4096u, "the second row of macro tiles does not start after the first 2048-byte pipe interleave group");
    const GcnCmaskLayout full(1024u, 1024u);
    std::vector<bool> seen(full.Bytes() * 2u);
    bool distinct = true;
    for (std::uint32_t tileY = 0; tileY < full.TilesY(); ++tileY) {
        for (std::uint32_t tileX = 0; tileX < full.TilesX(); ++tileX) {
            const auto nibble = full.Nibble(tileX, tileY);
            if (nibble >= seen.size() || seen[nibble]) distinct = false;
            else seen[nibble] = true;
        }
    }
    Check(distinct, "the GCN CMASK tile order does not give every tile of a 1024x1024 target its own nibble");
}

void SingleSampleFastClearDecode() {
    const auto cleared = Decode(1u, 1u, FastClear);
    Check(cleared.samples == 1u && cleared.cmaskFastClear, "a single-sample GCN color target with FAST_CLEAR is not a CMASK fast clear");
    Check(cleared.cmaskAddress == AddressOf(cmaskMemory) && cleared.cmaskBytes == CmaskBytes, "a single-sample GCN fast clear lost its CMASK address or size");
    const auto compressed = Decode(1u, 1u, Compression);
    Check(compressed.cmaskAddress == 0u && !compressed.cmaskFastClear, "a single-sample GCN color target with only COMPRESSION took a CMASK");
    Check(Failure([] { Decode(1u, 1u, FastClear, false); }).find("has no CMASK address") != std::string::npos, "a single-sample GCN fast clear without a CMASK address was accepted");
}

void FewerFragmentsDecode() {
    const auto fmask = AddressOf(fmaskMemory);
    const auto eqaa = Decode(4u, 2u, Compression, true, fmask);
    Check(eqaa.samples == 4u && eqaa.coverageSamples == 4u && eqaa.eqaaFragments == 2u, "a 4-sample 2-fragment GCN color target did not decode as EQAA at its 4 coverage samples");
    Check(eqaa.fmaskAddress == fmask && eqaa.cmaskAddress == AddressOf(cmaskMemory), "a 4-sample 2-fragment GCN color target lost its FMASK or CMASK base");
    Check(eqaa.gcnFmaskBytes == Width * Height, "the FMASK of a 4-sample 2-fragment GCN color target does not hold 2 bits per sample, one byte per pixel");
    const auto eightTwo = Decode(8u, 2u, Compression, true, fmask);
    Check(eightTwo.samples == 8u && eightTwo.eqaaFragments == 2u && eightTwo.gcnFmaskBytes == Width * Height * 2u, "the FMASK of an 8-sample 2-fragment GCN color target does not hold 2 bits per sample, two bytes per pixel");
    const auto eightFour = Decode(8u, 4u, Compression, true, fmask);
    Check(eightFour.samples == 8u && eightFour.eqaaFragments == 4u && eightFour.gcnFmaskBytes == Width * Height * 4u, "the FMASK of an 8-sample 4-fragment GCN color target does not hold 4 bits per sample, four bytes per pixel");
    const auto oneFragment = Decode(4u, 1u, 0u, true, fmask);
    Check(oneFragment.samples == 1u && oneFragment.coverageSamples == 4u && oneFragment.eqaaFragments == 0u, "a 4-sample 1-fragment GCN color target did not decode as one stored sample with 4 coverage samples");
    Check(oneFragment.fmaskAddress == 0u && oneFragment.gcnFmaskBytes == 0u && oneFragment.cmaskAddress == 0u, "an uncompressed 4-sample 1-fragment GCN color target took an FMASK or CMASK");
    const auto compressedOne = Decode(4u, 1u, Compression, true, fmask);
    Check(compressedOne.samples == 1u && compressedOne.fmaskAddress == fmask && compressedOne.gcnFmaskBytes == Width * Height, "the FMASK of a compressed 4-sample 1-fragment GCN color target does not hold 1 bit for each of 8 samples, one byte per pixel");
    Check(Failure([] { Decode(4u, 2u, 0u, true, AddressOf(fmaskMemory)); }).find("supported only with FMASK") != std::string::npos, "a 4-sample 2-fragment GCN color target without COMPRESSION was accepted");
    Check(Failure([] { Decode(4u, 2u, Compression, true, 0u); }).find("has no FMASK address") != std::string::npos, "a compressed 4-sample 2-fragment GCN color target without an FMASK base was accepted");
    Check(Failure([] { Decode(2u, 4u, 0u); }).find("more fragments than samples") != std::string::npos, "a 2-sample 4-fragment GCN color target was accepted");
    const auto fastClearedOne = Decode(4u, 1u, FastClear | Compression, true, fmask);
    Check(fastClearedOne.samples == 1u && fastClearedOne.coverageSamples == 4u && fastClearedOne.cmaskFastClear && fastClearedOne.cmaskAddress == AddressOf(cmaskMemory) && fastClearedOne.cmaskBytes == CmaskBytes, "a fast-cleared 4-sample 1-fragment GCN color target lost its CMASK fast clear");
    Check(fastClearedOne.fmaskAddress == fmask && fastClearedOne.gcnFmaskBytes == Width * Height, "a fast-cleared compressed 4-sample 1-fragment GCN color target lost its FMASK");
}

AgcDriver::Graphics::ColorTarget DecodeMultisampledSlice(std::uint64_t base, std::uint32_t samples, std::uint32_t fragments, std::uint32_t flags, std::uint32_t slice) {
    AgcDriver::Registers cx;
    SetTarget(cx, samples, fragments, flags, true, AddressOf(fmaskMemory));
    cx[0x318] = static_cast<std::uint32_t>(base >> 8u);
    cx[0x31b] = slice | (slice << 13u);
    return AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
}

void MultisampledSlicesDecode() {
    static std::byte* const memory = LowMemory(MultisampledSliceMemoryBytes);
    const auto base = AddressOf(memory);
    if (memory == nullptr || base + MultisampledSliceMemoryBytes > (std::uint64_t{1} << 40u)) {
        Check(false, "cannot allocate multisampled array slice test memory below 1 TiB");
        return;
    }
    const auto cmask = AddressOf(cmaskMemory);
    const auto fmask = AddressOf(fmaskMemory);
    const auto msaa = DecodeMultisampledSlice(base, 4u, 4u, FastClear | Compression, 1u);
    Check(msaa.address == base + 4u * ColorBytes && msaa.surfaceAddress == msaa.address && msaa.bytes == ColorBytes, "slice 1 of a 4x GCN array does not start one slice of its 4 fragments past the array base");
    Check(msaa.cmaskAddress == cmask + CmaskBytes && msaa.cmaskBytes == CmaskBytes, "the CMASK of slice 1 of a 4x GCN array does not start one CMASK slice past the CMASK base");
    const auto eqaa = DecodeMultisampledSlice(base, 4u, 2u, Compression, 2u);
    Check(eqaa.address == base + 2u * 2u * ColorBytes, "slice 2 of a 4-sample 2-fragment GCN array does not start two slices of its 2 fragments past the array base");
    Check(eqaa.gcnFmaskBytes == Width * Height && eqaa.fmaskAddress == fmask + 2u * eqaa.gcnFmaskBytes, "the FMASK of slice 2 of a 4-sample 2-fragment GCN array does not start two FMASK slices past the FMASK base");
    Check(eqaa.cmaskAddress == cmask + 2u * CmaskBytes, "the CMASK of slice 2 of a 4-sample 2-fragment GCN array does not start two CMASK slices past the CMASK base");
    const auto oneFragment = DecodeMultisampledSlice(base, 4u, 1u, Compression, 3u);
    Check(oneFragment.address == base + 3u * ColorBytes && oneFragment.cmaskAddress == 0u, "slice 3 of a compressed 4-sample 1-fragment GCN array does not start three one-fragment slices past the array base");
    Check(oneFragment.gcnFmaskBytes == Width * Height && oneFragment.fmaskAddress == fmask + 3u * oneFragment.gcnFmaskBytes, "the FMASK of slice 3 of a compressed 4-sample 1-fragment GCN array does not start three FMASK slices past the FMASK base");
    const auto first = DecodeMultisampledSlice(base, 4u, 2u, Compression, 0u);
    Check(first.address == base && first.fmaskAddress == fmask && first.cmaskAddress == cmask, "slice 0 of a 4-sample 2-fragment GCN array does not start at the array, FMASK and CMASK bases");
}

void FastClearedSlicesDecode() {
    static std::byte* const memory = LowMemory(MultisampledSliceMemoryBytes);
    const auto base = AddressOf(memory);
    if (memory == nullptr || base + MultisampledSliceMemoryBytes > (std::uint64_t{1} << 40u)) {
        Check(false, "cannot allocate fast-cleared array slice test memory below 1 TiB");
        return;
    }
    const auto cmask = AddressOf(cmaskMemory);
    const auto single = DecodeMultisampledSlice(base, 1u, 1u, FastClear, 2u);
    Check(single.address == base + 2u * ColorBytes && single.cmaskFastClear && single.cmaskBytes == CmaskBytes && single.cmaskAddress == cmask + 2u * CmaskBytes, "the CMASK of slice 2 of a fast-cleared single-sample GCN array does not start two CMASK slices past the CMASK base");
    const auto oneFragment = DecodeMultisampledSlice(base, 4u, 1u, FastClear | Compression, 1u);
    Check(oneFragment.address == base + ColorBytes && oneFragment.cmaskFastClear && oneFragment.cmaskAddress == cmask + CmaskBytes, "the CMASK of slice 1 of a fast-cleared 4-sample 1-fragment GCN array does not start one CMASK slice past the CMASK base");
    Check(oneFragment.fmaskAddress == AddressOf(fmaskMemory) + oneFragment.gcnFmaskBytes, "the FMASK of slice 1 of a fast-cleared 4-sample 1-fragment GCN array does not start one FMASK slice past the FMASK base");
}

std::string FmaskDecompress(std::uint32_t visibleHeight) {
    AgcDriver::QueueState queue;
    auto& cx = queue.context;
    SetTarget(cx, 4u, 4u, Compression);
    cx[0x202] = 0xcc0000u | (5u << 4u);
    cx[0x010] = 0u;
    cx[0x011] = 0u;
    cx[0x8e] = 0xfu;
    cx[0x292] = 0u;
    cx[0x10f] = std::bit_cast<std::uint32_t>(Width / 2.0f);
    cx[0x110] = std::bit_cast<std::uint32_t>(Width / 2.0f);
    cx[0x111] = std::bit_cast<std::uint32_t>(visibleHeight / 2.0f);
    cx[0x112] = std::bit_cast<std::uint32_t>(visibleHeight / 2.0f);
    cx[0x90] = 0u;
    cx[0x91] = (visibleHeight << 16u) | Width;
    return Failure([&] {
        const auto pass = AgcDriver::Graphics::DecodeColorMetadataPass(queue);
        if (!pass || pass->targets.size() != 1u || pass->targets[0].samples != 4u) throw std::runtime_error("the FMASK decompress did not decode its 4x target");
    });
}

AgcDriver::Graphics::ColorTarget DecodeSlice(std::uint64_t base, std::uint32_t tileIndex, std::uint32_t slice, std::uint32_t samples) {
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(base >> 8u);
    cx[0x319] = TiledWidth / 8u - 1u;
    cx[0x31a] = TiledWidth * TiledHeight / 64u - 1u;
    cx[0x31b] = slice | (slice << 13u);
    cx[0x31c] = (Format8888 << 2u) | BlendClamp;
    const auto log2Samples = static_cast<std::uint32_t>(std::countr_zero(samples));
    cx[0x31d] = tileIndex | (log2Samples << 12u) | (log2Samples << 15u);
    return AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
}

void LaterSlicesDecode() {
    using AgcDriver::Graphics::GcnLayerBankXor;
    using AgcDriver::Graphics::GcnTiling;
    using AgcDriver::Graphics::TextureTileMode;
    static std::byte* const sliceMemory = LowMemory(SliceMemoryBytes);
    const auto base = AddressOf(sliceMemory);
    if (sliceMemory == nullptr || base + SliceMemoryBytes > (std::uint64_t{1} << 40u)) {
        Check(false, "cannot allocate array slice test memory below 1 TiB");
        return;
    }
    const auto third = DecodeSlice(base, Thin2D, 3u, 1u);
    Check(third.surfaceAddress == base + 3u * TiledSliceBytes && third.address == third.surfaceAddress && third.bytes == TiledSliceBytes, "slice 3 of a 2D-tiled GCN array is not at the array base plus three slices");
    Check(third.pipeBankXor == GcnLayerBankXor(GcnTiling(TextureTileMode::kGcnThin2D, 4u), 3u) && third.pipeBankXor == (5u << 11u), "slice 3 of a 2D-tiled GCN array does not take the bank rotation the texture path gives array layer 3, (16 / 2 - 1) * 3 modulo 16 on the bank bits");
    const auto display = DecodeSlice(base, Display2D, 1u, 1u);
    Check(display.surfaceAddress == base + TiledSliceBytes && display.pipeBankXor == GcnLayerBankXor(GcnTiling(TextureTileMode::kGcnDisplay2D, 4u), 1u) && display.pipeBankXor == (7u << 11u), "slice 1 of a display 2D-tiled GCN array does not take the bank rotation of array layer 1");
    Check(DecodeSlice(base, Thin2D, 0u, 1u).pipeBankXor == 0u, "slice 0 of a 2D-tiled GCN array has a bank XOR");
    const auto micro = DecodeSlice(base, Thin1D, 2u, 1u);
    Check(micro.surfaceAddress == base + 2u * TiledSliceBytes && micro.pipeBankXor == 0u, "slice 2 of a 1D-tiled GCN array is not at the base plus two slices without a bank XOR");
    Check(DecodeSlice(base, Thin2D, 0u, 4u).samples == 4u, "slice 0 of a 2D-tiled 4x GCN array did not decode");
    Check(Failure([base] { DecodeSlice(base, Thin2D, 1u, 4u); }).find("multisampled color views of a later slice of a 2D-tiled array") != std::string::npos, "slice 1 of a 2D-tiled 4x GCN array was accepted");
}

void MacroTiledBasesDecode() {
    constexpr std::uint32_t Format16161616 = 12u;
    constexpr std::uint32_t Float = 7u << 8u;
    constexpr std::size_t MacroTileBytes = 65536u;
    constexpr std::size_t BankPeriod = 32768u;
    static std::byte* const memory = LowMemory(2u * MacroTileBytes);
    const auto base = AddressOf(memory);
    if (memory == nullptr || base + 2u * MacroTileBytes > (std::uint64_t{1} << 40u)) {
        Check(false, "cannot allocate macro tile test memory below 1 TiB");
        return;
    }
    const auto decode = [](std::uint64_t address, std::uint32_t slice = 0) {
        AgcDriver::Registers cx;
        cx[0x318] = static_cast<std::uint32_t>(address >> 8u);
        cx[0x319] = TiledWidth / 8u - 1u;
        cx[0x31a] = TiledWidth * TiledHeight / 64u - 1u;
        cx[0x31b] = slice | (slice << 13u);
        cx[0x31c] = (Format16161616 << 2u) | Float;
        cx[0x31d] = Thin2D;
        return AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    };
    const auto target = decode(base + BankPeriod);
    Check(target.address == base + BankPeriod && target.bytes == MacroTileBytes && target.pipeBankXor == 0u, "a 64-bit 2D-tiled GCN target 32 KiB past a macro tile boundary did not decode at its base");
    const auto swizzled = decode(base + BankPeriod + (4u << 11u));
    Check(swizzled.address == base + BankPeriod && swizzled.pipeBankXor == (4u << 11u), "bank 4 in the base of a 2D-tiled GCN target is not a bank swizzle of the surface below it");
    const auto rotated = decode(base + (12u << 11u), 1u);
    Check(rotated.address == base + MacroTileBytes && rotated.pipeBankXor == (3u << 11u), "the bank rotation of slice 1 does not add to the bank swizzle of the base modulo 16");
    const auto piped = decode(base + BankPeriod + (12u << 11u) + (2u << 8u));
    Check(piped.address == base + BankPeriod && piped.pipeBankXor == ((12u << 11u) | (2u << 8u)), "pipe 2 and bank 12 in the base of a 2D-tiled GCN target are not a swizzle of the surface below it");
    const auto rotatedPipe = decode(base + (12u << 11u) + (7u << 8u), 1u);
    Check(rotatedPipe.address == base + MacroTileBytes && rotatedPipe.pipeBankXor == ((3u << 11u) | (7u << 8u)), "the bank rotation of slice 1 changes the pipe swizzle of the base");
    AgcDriver::Graphics::State merged;
    merged.colors.push_back(swizzled);
    merged.colors[0].partialWriteMask = 1u;
    const auto refusal = Failure([&] { static_cast<void>(AgcDriver::Graphics::ExportTargetMerges(merged)); });
    Check(refusal.find("swizzle in its base address is not implemented") != std::string::npos, "a shader-merged write to a 2D-tiled GCN target with a swizzled base was not refused");
}

AgcDriver::Graphics::ColorTarget DecodeLinearGeneral(std::uint32_t format, std::uint32_t pitch, std::uint32_t height, std::uint32_t view, std::uint32_t attrib, std::uint32_t flags) {
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(AddressOf(colorMemory) >> 8u);
    cx[0x319] = pitch / 8u - 1u;
    cx[0x31a] = pitch * height / 64u - 1u;
    cx[0x31b] = view;
    cx[0x31c] = (format << 2u) | BlendClamp | flags;
    cx[0x31d] = attrib;
    return AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
}

void LinearGeneralTargetsDecode() {
    using AgcDriver::Graphics::ColorTileMode;
    constexpr std::uint32_t Format8 = 1u;
    constexpr std::uint32_t Pitch = 24u;
    constexpr std::uint32_t Rows = 8u;
    const auto base = AddressOf(colorMemory);
    const auto offset = DecodeLinearGeneral(Format8888, Width, Height, 0x40u | (3u << 13u), Thin2D, LinearGeneral);
    Check(offset.tileMode == ColorTileMode::GcnLinearGeneral && offset.address == base + 0x40u && offset.surfaceAddress == offset.address && offset.bytes == ColorBytes && offset.pipeBankXor == 0u, "a linear-general GCN target did not decode as a linear surface at CB_COLOR_BASE plus SLICE_START's low byte, whatever its tile mode index");
    const auto narrow = DecodeLinearGeneral(Format8, Pitch, Rows, 0x07u, Thin1D, LinearGeneral);
    Check(narrow.tileMode == ColorTileMode::GcnLinearGeneral && narrow.extent.width == Pitch && narrow.extent.height == Rows && narrow.elementBytes == 1u && narrow.bytes == std::size_t{Pitch} * Rows && narrow.address == base + 7u, "an 8-bit linear-general GCN target with a 24-texel pitch did not decode unpadded at a byte offset");
    Check(Failure([] { DecodeLinearGeneral(Format8, Pitch, Rows, 0u, 8u, 0u); }).find("not padded the way its tile mode pads them") != std::string::npos, "an 8-bit linear-aligned GCN target with a 24-texel pitch was accepted");
    Check(Failure([] { DecodeLinearGeneral(Format8888, Width, Height, 0x100u, Thin1D, LinearGeneral); }).find("SLICE_START bits above its low address byte") != std::string::npos, "a linear-general GCN view with SLICE_START above 0xff was accepted");
    Check(Failure([] { DecodeLinearGeneral(Format8888, Width, Height, 0u, Thin1D | (2u << 12u) | (2u << 15u), LinearGeneral); }).find("multisampled linear-general") != std::string::npos, "a 4x linear-general GCN target was accepted");
    Check(Failure([] { DecodeLinearGeneral(Format8888, Width, Height, 0u, 31u, 0u); }).find("tile mode index 31") != std::string::npos, "GCN tile mode index 31 without CB_COLOR_INFO LINEAR_GENERAL was accepted");
    Check(Failure([] { DecodeLinearGeneral(Format8888, Width, Height, 0u, Thin1D, 1u); }).find("endian-swapped") != std::string::npos, "an endian-swapped GCN target was accepted");
}

void PrtTargetsDecode() {
    using AgcDriver::Graphics::ColorTileMode;
    static std::byte* const prtMemory = LowMemory(SliceMemoryBytes);
    const auto base = AddressOf(prtMemory);
    if (prtMemory == nullptr || base + SliceMemoryBytes > (std::uint64_t{1} << 40u)) {
        Check(false, "cannot allocate PRT test memory below 1 TiB");
        return;
    }
    constexpr std::uint32_t PrtSide = 128u;
    constexpr std::size_t PrtSliceBytes = std::size_t{PrtSide} * PrtSide * 4u;
    const auto decode = [base](std::uint32_t tileIndex, std::uint32_t height, std::uint32_t slice) {
        AgcDriver::Registers cx;
        cx[0x318] = static_cast<std::uint32_t>(base >> 8u);
        cx[0x319] = PrtSide / 8u - 1u;
        cx[0x31a] = PrtSide * height / 64u - 1u;
        cx[0x31b] = slice | (slice << 13u);
        cx[0x31c] = (Format8888 << 2u) | BlendClamp;
        cx[0x31d] = tileIndex;
        return AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    };
    constexpr std::array<std::pair<std::uint32_t, ColorTileMode>, 4> modes{{{11u, ColorTileMode::GcnDisplayPrt}, {12u, ColorTileMode::GcnDisplay2DPrt}, {16u, ColorTileMode::GcnThinPrt}, {17u, ColorTileMode::GcnThin2DPrt}}};
    for (const auto& [index, mode] : modes) {
        const auto first = decode(index, PrtSide, 0u);
        Check(first.tileMode == mode && first.address == base && first.bytes == PrtSliceBytes, ("GB_TILE_MODE " + std::to_string(index) + " did not decode as its PRT color tile mode over one 128x128 macro tile").c_str());
        const auto second = decode(index, PrtSide, 1u);
        Check(second.address == base + PrtSliceBytes && second.pipeBankXor == 0u, ("slice 1 of a GB_TILE_MODE " + std::to_string(index) + " array is not one macro tile past the base without a bank XOR").c_str());
        Check(Failure([&] { decode(index, PrtSide / 2u, 0u); }).find("not padded the way its tile mode pads them") != std::string::npos, ("a GB_TILE_MODE " + std::to_string(index) + " target half a PRT macro tile tall was accepted").c_str());
    }
    Check(Failure([&] { decode(15u, PrtSide, 0u); }).find("tile mode index 15 is not implemented") != std::string::npos, "a GB_TILE_MODE 15 color target was accepted");
}

AgcDriver::Graphics::ColorTarget DecodeTiled(std::uint64_t base, std::uint32_t tileIndex, std::uint32_t samples, std::uint32_t fragments, std::uint32_t flags) {
    AgcDriver::Registers cx;
    SetTarget(cx, samples, fragments, flags, true, AddressOf(fmaskMemory));
    cx[0x318] = static_cast<std::uint32_t>(base >> 8u);
    cx[0x319] = TiledWidth / 8u - 1u;
    cx[0x31a] = TiledWidth * TiledHeight / 64u - 1u;
    cx[0x322] = TiledWidth * TiledHeight / 64u - 1u;
    cx[0x31d] = tileIndex | (static_cast<std::uint32_t>(std::countr_zero(samples)) << 12u) | (static_cast<std::uint32_t>(std::countr_zero(fragments)) << 15u);
    return AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
}

void MultisampledFootprintsAndFills() {
    using AgcDriver::Graphics::MultisampledColorBytes;
    using AgcDriver::Graphics::MultisampledColorFill;
    Check(MultisampledColorBytes(Decode(4u, 4u, 0u)) == 0u, "a 1D-tiled 4x GCN target, whose multisampled layout is not modeled, has a color footprint");
    static std::byte* const tiledMemory = LowMemory(SliceMemoryBytes);
    if (tiledMemory == nullptr || AddressOf(tiledMemory) + SliceMemoryBytes > (std::uint64_t{1} << 40u)) {
        Check(false, "cannot allocate 2D-tiled multisampled test memory below 1 TiB");
        return;
    }
    const auto base = AddressOf(tiledMemory);
    const auto two = DecodeTiled(base, Thin2D, 2u, 2u, 0u);
    Check(two.bytes == TiledSliceBytes && MultisampledColorBytes(two) == 2u * TiledSliceBytes, "the color memory of a thin 2D 2x GCN target is not 2 times the size CB_COLOR_SLICE gives");
    const auto display = DecodeTiled(base, Display2D, 2u, 2u, 0u);
    Check(MultisampledColorBytes(display) == 2u * TiledSliceBytes, "the color memory of a display 2D 2x GCN target is not 2 times the size CB_COLOR_SLICE gives");
    const auto four = DecodeTiled(base, Thin2D, 4u, 4u, 0u);
    Check(MultisampledColorBytes(four) == 4u * TiledSliceBytes, "the color memory of a thin 2D 4x GCN target is not 4 times the size CB_COLOR_SLICE gives");
    const auto eqaa = DecodeTiled(base, Thin2D, 4u, 2u, Compression);
    Check(eqaa.eqaaFragments == 2u && MultisampledColorBytes(eqaa) == 2u * TiledSliceBytes, "the color memory of a thin 2D 4-sample 2-fragment GCN target is not 2 times the size CB_COLOR_SLICE gives");
    MultisampledColorFill whole(four);
    whole.NoteFill(four.address, 4u * TiledSliceBytes, 0x3c003c00u);
    const auto cleared = whole.TakeFill();
    Check(cleared && *cleared == 0x3c003c00u, "a fill of the whole color memory of a 4x GCN target was not taken as a clear");
    MultisampledColorFill firstQuarter(four);
    firstQuarter.NoteFill(four.address, TiledSliceBytes, 0u);
    Check(Failure([&] { firstQuarter.TakeFill(); }).find("partly covers") != std::string::npos, "a fill of the first quarter of the color memory of a 4x GCN target was taken as a clear of all its samples");
    MultisampledColorFill inside(four);
    inside.NoteFill(four.address + TiledSliceBytes, TiledSliceBytes, 0u);
    Check(Failure([&] { inside.TakeFill(); }).find("partly covers") != std::string::npos, "a fill inside the color memory of a 4x GCN target was not refused as partial");
}

void PaddedTargetsAreCovered() {
    Check(FmaskDecompress(Height).empty(), "an FMASK decompress over a whole 4x GCN target was refused");
    const auto padded = FmaskDecompress(Height - 4u);
    Check(padded.empty(), ("an FMASK decompress over the rows of a 4x GCN target its tile padding does not add was refused: " + padded).c_str());
    Check(FmaskDecompress(Height - 16u).find("over part of a color target") != std::string::npos, "an FMASK decompress over part of a 4x GCN target was accepted");
}

}

int main() {
    try {
        AgcDriverUseGcnShaders_nid_postfix();
        colorMemory = LowMemory(MemoryBytes);
        if (colorMemory == nullptr || AddressOf(colorMemory) + MemoryBytes > (std::uint64_t{1} << 40u)) {
            std::fprintf(stderr, "cannot allocate test memory below 1 TiB\n");
            return 1;
        }
        cmaskMemory = colorMemory + ColorBytes;
        fmaskMemory = colorMemory + FmaskOffset;
        MultisampledTargetsDecode();
        SingleSampleFastClearDecode();
        CmaskLinearDecode();
        GcnCmaskTileOrder();
        FewerFragmentsDecode();
        MultisampledSlicesDecode();
        FastClearedSlicesDecode();
        PaddedTargetsAreCovered();
        LaterSlicesDecode();
        MacroTiledBasesDecode();
        LinearGeneralTargetsDecode();
        PrtTargetsDecode();
        MultisampledFootprintsAndFills();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    if (failures != 0) return 1;
    std::puts("GCN multisampled and fast-cleared single-sample color targets decode with their CMASK, EQAA and one-fragment targets with their FMASK base and size, a metadata pass over the visible rows of a padded target is covered, the GCN CMASK tile order and size follow addrlib's P8_32x32_16x16 layout, and PRT targets decode in GB_TILE_MODE 11, 12, 16 and 17, and linear-general targets decode unpadded at CB_COLOR_BASE plus SLICE_START's low byte");
    return 0;
}
