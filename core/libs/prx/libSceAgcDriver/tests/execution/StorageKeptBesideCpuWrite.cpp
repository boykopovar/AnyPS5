#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ResultWarnings.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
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
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

namespace DriverDetail {

struct DriverTestAccess {
    static void UseDevice(std::shared_ptr<VulkanDevice> device) { Driver::Get().device = std::move(device); }
};

}

}

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::StorageTexture;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t FormatRg32Float = 64;
constexpr std::uint32_t FormatRgba16Float = 71;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t TileLinear = 0;
constexpr std::uint32_t TileStandard64KiB = 9;
constexpr std::uint32_t TileRenderX64KiB = 27;
constexpr std::size_t TexelBytes = 8;
constexpr std::uint32_t GroupTexels = 8;
constexpr std::size_t RowBytes = Width * TexelBytes;
constexpr std::size_t BlockBytes = 0x10000;
constexpr std::size_t SurfaceBytes = 32 * BlockBytes;
constexpr std::uint32_t SmallHeight = 8;
constexpr std::uint32_t OverhangingHeight = 136;
constexpr std::size_t BesideOffset = 0x8000;
constexpr std::size_t BesideBytes = 0x100;
constexpr std::size_t PageBytes = 0x1000;
constexpr std::size_t WrittenPageOffset = 0x9000;
constexpr std::uint8_t CpuByte = 0x5a;
constexpr std::size_t LateInWrittenPage = WrittenPageOffset + 0x400;
constexpr std::size_t LateInOtherPage = 0x3c00;
constexpr std::size_t LateBytes = 0x40;
constexpr std::size_t LatePageOffset = 0x3000;
constexpr std::uint8_t LateByte = 0xa5;
constexpr std::uint8_t FilledByte = 0x33;

alignas(256) constexpr std::array<std::uint32_t, 11> WriteCode{0xd7460004u, 0x0401060eu, 0xd7460005u, 0x0405060fu, 0x7e100d04u, 0x7e120d05u, 0x7e140c0du, 0x7e1602f2u, 0xf0200f08u, 0x00000804u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 11> AddOneCode{0xd7460004u, 0x0401060eu, 0xd7460005u, 0x0405060fu, 0xf0000f08u, 0x00000804u, 0xbf8c0000u, 0x061010f2u, 0xf0200f08u, 0x00000804u, 0xbf810000u};

struct Surface {
    const char* name;
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t tileMode;
    std::uint32_t format = FormatRgba16Float;
};

std::array<std::uint32_t, 8> Descriptor(const void* texels, const Surface& surface) {
    const auto width = surface.width;
    const auto height = surface.height;
    const auto address = reinterpret_cast<std::uintptr_t>(texels);
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (surface.format << 20u) | (((width - 1u) & 3u) << 30u),
        ((width - 1u) >> 2u) | ((height - 1u) << 14u),
        0xfacu | (surface.tileMode << 20u) | (Type2D << 28u),
        0u, 0u, 0u, 0u,
    };
}

void Dispatch(std::uint8_t* texels, const Surface& surface, std::uint32_t groupsWide, std::uint32_t groupsHigh, std::span<const std::uint32_t> shader = WriteCode) {
    std::vector<std::uint32_t> data;
    const auto texture = Descriptor(texels, surface);
    data.insert(data.end(), texture.begin(), texture.end());
    data.resize(14, 0u);
    data[13] = 7u;
    std::vector<std::uint32_t> words;
    const auto registers = [&](std::uint32_t first, std::span<const std::uint32_t> values) {
        words.push_back(0xc0007600u | (static_cast<std::uint32_t>(values.size()) << 16u));
        words.push_back(first);
        words.insert(words.end(), values.begin(), values.end());
    };
    const std::array<std::uint32_t, 3> shape{8, 8, 1};
    registers(0x207, shape);
    const auto code = reinterpret_cast<std::uintptr_t>(shader.data());
    const std::array<std::uint32_t, 2> program{static_cast<std::uint32_t>(code >> 8u), static_cast<std::uint32_t>(code >> 40u)};
    registers(0x20c, program);
    const std::array<std::uint32_t, 1> resource{(static_cast<std::uint32_t>(data.size()) << 1u) | (7u << 7u) | (1u << 11u)};
    registers(0x213, resource);
    registers(0x240, data);
    words.insert(words.end(), {0xc0031500u, groupsWide, groupsHigh, 1u, 0x41u});
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    AgcDriverWaitIdle_nid_postfix();
}

void Dispatch(std::uint8_t* texels, const Surface& surface) {
    Dispatch(texels, surface, surface.width / GroupTexels, surface.height / GroupTexels);
}

void Dispatch(std::uint8_t* texels, std::uint32_t height, std::uint32_t tileMode = TileLinear) {
    Dispatch(texels, Surface{"small", Width, height, tileMode});
}

class GuestSurface {
public:
    GuestSurface() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(SurfaceBytes, BlockBytes));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, SurfaceBytes, PAGE_READWRITE, SurfaceBytes);
#else
        void* mapped = mmap(nullptr, SurfaceBytes + BlockBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + BlockBytes - 1) & ~(static_cast<std::uintptr_t>(BlockBytes) - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned != begin + BlockBytes) munmap(reinterpret_cast<void*>(aligned + SurfaceBytes), begin + BlockBytes - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, SurfaceBytes);
        }
#endif
        Require(block != nullptr, "storage kept beside a CPU write: cannot allocate the guest surface");
        std::memset(block, 0, SurfaceBytes);
        GuestAllocations::Mutation mutation;
        mutation.Add(block, SurfaceBytes, true, true, true);
    }

    ~GuestSurface() {
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(block);
        }
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, SurfaceBytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, SurfaceBytes);
#else
        munmap(block, SurfaceBytes);
        if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, SurfaceBytes);
#endif
    }

    GuestSurface(const GuestSurface&) = delete;
    GuestSurface& operator=(const GuestSurface&) = delete;

    std::uint8_t* Data() { return block; }

private:
    std::uint8_t* block = nullptr;
};

void Read(const std::uint8_t* from, std::size_t bytes) {
    AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uint64_t>(from), bytes);
}

bool Report(const std::string& name, const std::string& failure) {
    std::cout << "storage kept beside a CPU write, " << name << ": " << (failure.empty() ? "ok" : "FAILED, " + failure) << '\n';
    return failure.empty();
}

std::string FirstDifference(const std::uint8_t* found, const std::uint8_t* expected, std::size_t bytes, const char* what) {
    const auto differs = std::mismatch(found, found + bytes, expected);
    if (differs.first == found + bytes) return {};
    char text[160];
    std::snprintf(text, sizeof(text), "byte 0x%zx %s (0x%02x, expected 0x%02x)", static_cast<std::size_t>(differs.first - found), what, static_cast<unsigned>(*differs.first), static_cast<unsigned>(*differs.second));
    return text;
}

struct Image {
    const char* name;
    std::uint32_t height;
    std::size_t readFrom;

    std::size_t Bytes() const { return RowBytes * height; }
};

enum class Beside { Written, NeighbourDispatched, Rewatched };

#ifdef _WIN32
constexpr bool RewatchSupported = true;
#else
constexpr bool RewatchSupported = false;
#endif

bool ResultsSurvive(const Image& image, Beside beside, const char* name, bool requireWatch) {
    GuestSurface reference;
    Dispatch(reference.Data(), image.height);
    StorageTexture::FlushAllPending("test");
    Read(reference.Data(), SurfaceBytes);
    const auto bytes = image.Bytes() - image.readFrom;
    const auto* expected = reference.Data() + image.readFrom;
    Require(std::any_of(expected, expected + bytes, [](std::uint8_t byte) { return byte != 0; }), "storage kept beside a CPU write: the reference dispatch stored nothing");

    GuestSurface surface;
    auto* read = surface.Data() + image.readFrom;
    const auto address = reinterpret_cast<std::uint64_t>(read);
    Dispatch(surface.Data(), image.height);
    Require(std::all_of(read, read + bytes, [](std::uint8_t byte) { return byte == 0; }), "storage kept beside a CPU write: the results reached guest memory before the read, so none was pending");
    Require(!requireWatch || AgcDriver::GuestMemory::Watched(address, bytes), "storage kept beside a CPU write: the image left the write watch, so no write beside it is seen");
    auto* neighbour = read + BesideOffset;
    if (beside == Beside::Rewatched) {
        const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> block{{{address, address + BlockBytes}}};
        AgcDriver::GuestMemory::Unwatch(address, BlockBytes);
        AgcDriver::GuestMemory::Rewatch(block);
        if (!AgcDriver::GuestMemory::Rewatched(address, BlockBytes)) {
            Require(!requireWatch || !RewatchSupported, "storage kept beside a CPU write: the image was not put back into the write watch");
            std::cout << "storage kept beside a CPU write, " << image.name << ", " << name << ": not run, the image was not put back into the write watch\n";
            return true;
        }
    } else {
        std::memset(neighbour, CpuByte, BesideBytes);
        if (beside == Beside::NeighbourDispatched) Dispatch(neighbour, SmallHeight);
        else AgcDriver::GuestMemory::CollectWritesUncached(address + BesideOffset, BesideBytes);
    }
    Read(read, bytes);
    auto failure = FirstDifference(read, expected, bytes, "of the image lost its result");
    if (failure.empty() && beside == Beside::Written && !std::all_of(neighbour, neighbour + BesideBytes, [](std::uint8_t byte) { return byte == CpuByte; })) failure = "the CPU's bytes beside the image were overwritten";
    return Report(std::string(image.name) + ", " + name, failure);
}

bool CpuBytesSurviveOverImage(const Image& image, bool requireWarning, bool unmapped) {
    GuestSurface surface;
    auto* guest = surface.Data();
    Dispatch(guest, image.height);
    Require(std::all_of(guest, guest + SurfaceBytes, [](std::uint8_t byte) { return byte == 0; }), "storage kept beside a CPU write: the results reached guest memory before the CPU's write, so none was pending");
    const auto bytes = image.Bytes() - image.readFrom;
    if (unmapped) StorageTexture::NoteUnmapped(reinterpret_cast<std::uint64_t>(guest), SurfaceBytes);
    std::memset(guest + image.readFrom, CpuByte, bytes);
    const auto warned = AgcDriver::ResultWarningCount(AgcDriver::ResultWarning::ImageResultsDropped);
    Read(guest + image.readFrom, bytes);
    StorageTexture::FlushAllPending("test");
    Read(guest, SurfaceBytes);
    const bool counted = AgcDriver::ResultWarningCount(AgcDriver::ResultWarning::ImageResultsDropped) != warned;
    Require(unmapped || !requireWarning || counted, "storage kept beside a CPU write: dropping an image's results was not counted as a warning");
    Require(!unmapped || !counted, "storage kept beside a CPU write: dropping the results of an image whose memory was unmapped was counted as a warning");
    const std::vector<std::uint8_t> expected(bytes, CpuByte);
    return Report(std::string(image.name) + (unmapped ? ", unmapped and written over" : ", written over"), FirstDifference(guest + image.readFrom, expected.data(), bytes, "written by the CPU was overwritten"));
}

void DropsAtNextBind(bool requireWarning, bool unmapped) {
    GuestSurface surface;
    auto* guest = surface.Data();
    Dispatch(guest, SmallHeight, TileStandard64KiB);
    Require(std::all_of(guest, guest + SurfaceBytes, [](std::uint8_t byte) { return byte == 0; }), "storage kept beside a CPU write: the tiled results reached guest memory before the CPU's write, so none was pending");
    if (unmapped) StorageTexture::NoteUnmapped(reinterpret_cast<std::uint64_t>(guest), SurfaceBytes);
    std::memset(guest, CpuByte, BlockBytes);
    const auto warned = AgcDriver::ResultWarningCount(AgcDriver::ResultWarning::ImageResultsDropped);
    Dispatch(guest, SmallHeight, TileStandard64KiB);
    const bool counted = AgcDriver::ResultWarningCount(AgcDriver::ResultWarning::ImageResultsDropped) != warned;
    Require(unmapped || !requireWarning || counted, "storage kept beside a CPU write: results dropped when a tiled image was bound again were not counted as a warning");
    Require(!unmapped || !counted, "storage kept beside a CPU write: results in unmapped memory, dropped when a tiled image was bound again, were counted as a warning");
}

std::uint8_t* lateSurface = nullptr;
std::size_t lateOffset = 0;
std::size_t lateBytes = LateBytes;
std::uint8_t lateValue = LateByte;
bool lateStored = false;

void StoreLate(std::uint64_t address, std::size_t bytes) {
    const auto block = reinterpret_cast<std::uint64_t>(lateSurface);
    if (lateSurface == nullptr || address >= block + BlockBytes || address + bytes <= block) return;
    std::memset(std::exchange(lateSurface, nullptr) + lateOffset, lateValue, lateBytes);
    lateStored = true;
}

void (*flushBeforeRead)(std::uint64_t, std::size_t) = nullptr;

void WriteBeforeRead(std::uint64_t address, std::size_t bytes) {
    if (flushBeforeRead != nullptr) flushBeforeRead(address, bytes);
    StoreLate(address, bytes);
}

void WriteAndFlushBeforeRead(std::uint64_t address, std::size_t bytes) {
    StoreLate(address, bytes);
    const bool pending = StorageTexture::AnyPendingInside(address, bytes, nullptr);
    if (flushBeforeRead != nullptr) flushBeforeRead(address, bytes);
    Require(!pending || StorageTexture::AnyPendingInside(address, bytes, nullptr), "a second store of the image ran inside the first one's read of guest memory");
}

void WriteAndCollectBeforeRead(std::uint64_t address, std::size_t bytes) {
    const auto* surface = lateSurface;
    WriteBeforeRead(address, bytes);
    if (surface != nullptr && lateSurface == nullptr) AgcDriver::GuestMemory::CollectWritesUncached(reinterpret_cast<std::uint64_t>(surface) + lateOffset, lateBytes);
}

bool EdgeSurvivesLateNeighbour(const Image& image, bool requireWatch) {
    GuestSurface reference;
    Dispatch(reference.Data(), image.height);
    StorageTexture::FlushAllPending("test");
    Read(reference.Data(), SurfaceBytes);
    GuestSurface surface;
    auto* guest = surface.Data();
    Dispatch(guest, image.height);
    if (!AgcDriver::GuestMemory::Watched(reinterpret_cast<std::uint64_t>(guest), image.Bytes())) {
        Require(!requireWatch, "storage kept beside a CPU write: the image left the write watch, so no write beside it is seen");
        std::cout << "storage kept beside a CPU write, " << image.name << ", neighbour written during the store: not run, the image left the write watch\n";
        return true;
    }
    std::memset(guest + WrittenPageOffset, CpuByte, PageBytes);
    lateOffset = image.readFrom + BesideOffset;
    lateBytes = BesideBytes;
    lateStored = false;
    lateSurface = guest;
    flushBeforeRead = AgcDriver::GuestMemory::CurrentFlushHook();
    AgcDriver::GuestMemory::SetFlushHook(&WriteAndCollectBeforeRead);
    StorageTexture::FlushPending(reinterpret_cast<std::uint64_t>(guest), image.Bytes(), nullptr, "idle");
    AgcDriver::GuestMemory::SetFlushHook(flushBeforeRead);
    lateSurface = nullptr;
    if (!lateStored) {
        if (requireWatch) return Report(std::string(image.name) + ", neighbour written during the store", "the store did not read guest memory, so nothing was written during the store");
        std::cout << "storage kept beside a CPU write, " << image.name << ", neighbour written during the store: not run, the store read no memory\n";
        return true;
    }
    Read(guest, image.Bytes());
    std::vector<std::uint8_t> expected(reference.Data(), reference.Data() + image.Bytes());
    std::fill_n(expected.begin() + WrittenPageOffset, PageBytes, CpuByte);
    auto failure = FirstDifference(guest, expected.data(), image.Bytes(), "of the image is wrong");
    const auto* neighbour = guest + image.readFrom + BesideOffset;
    if (failure.empty() && !std::all_of(neighbour, neighbour + BesideBytes, [](std::uint8_t byte) { return byte == LateByte; })) failure = "the CPU's bytes beside the image were overwritten";
    return Report(std::string(image.name) + ", neighbour written during the store", failure);
}

bool ImportStaysWatched(const AgcDriver::Graphics::Context& context) {
    GuestSurface probe;
    const Surface image{"probe", 128, 128, TileRenderX64KiB};
    const auto bytes = std::size_t{image.width} * image.height * TexelBytes;
    const auto address = reinterpret_cast<std::uint64_t>(probe.Data());
    Dispatch(probe.Data(), image);
    const bool watched = AgcDriver::Graphics::ExistingHostImportFor(context, address, bytes) != nullptr && AgcDriver::GuestMemory::Watched(address, bytes);
    Read(probe.Data(), bytes);
    return watched;
}

std::optional<AgcDriver::Graphics::Context> forcedWatch;

class ComparedImports {
public:
    ComparedImports() {
        if (forcedWatch) AgcDriver::Graphics::SetImportWatch(*forcedWatch, AgcDriver::Graphics::ImportWatch::Unwatch);
    }
    ~ComparedImports() {
        if (forcedWatch) AgcDriver::Graphics::SetImportWatch(*forcedWatch, AgcDriver::Graphics::ImportWatch::Watch);
    }
    ComparedImports(const ComparedImports&) = delete;
    ComparedImports& operator=(const ComparedImports&) = delete;
};

bool WatchImports(const AgcDriver::Graphics::Context& context) {
    if (context.hostImportAlignment == 0 || !AgcDriver::GuestMemory::WriteWatched()) return false;
    if (ImportStaysWatched(context)) return true;
    if (context.driverId != VK_DRIVER_ID_MESA_LLVMPIPE) return false;
    AgcDriver::Graphics::SetImportWatch(context, AgcDriver::Graphics::ImportWatch::Watch);
    forcedWatch = context;
    return ImportStaysWatched(context);
}

enum class NextUse { CpuRead, Dispatch };

bool OtherPagesSurvive(const Surface& image, NextUse use, const char* name, bool requireWatch, std::optional<std::size_t> late = {}) {
    const auto bytes = std::size_t{image.width} * image.height * TexelBytes;
    GuestSurface reference;
    Dispatch(reference.Data(), image);
    StorageTexture::FlushAllPending("test");
    Read(reference.Data(), bytes);
    Require(std::any_of(reference.Data() + WrittenPageOffset, reference.Data() + WrittenPageOffset + PageBytes, [](std::uint8_t byte) { return byte != 0; }), "storage kept beside a CPU write: the reference dispatch stored nothing");
    std::vector<std::uint8_t> expected(reference.Data(), reference.Data() + bytes);
    std::fill_n(expected.begin() + WrittenPageOffset, PageBytes, CpuByte);

    GuestSurface surface;
    Dispatch(surface.Data(), image);
    Require(std::all_of(surface.Data(), surface.Data() + bytes, [](std::uint8_t byte) { return byte == 0; }), "storage kept beside a CPU write: the results reached guest memory before the CPU's write, so none was pending");
    if (!AgcDriver::GuestMemory::Watched(reinterpret_cast<std::uint64_t>(surface.Data()), bytes)) {
        Require(!requireWatch, "storage kept beside a CPU write: the image left the write watch, so no write into it is seen");
        std::cout << "storage kept beside a CPU write, " << image.name << ", one page written, " << name << ": not run, the image is outside the write watch\n";
        return true;
    }
    std::memset(surface.Data() + WrittenPageOffset, CpuByte, PageBytes);
    if (use == NextUse::Dispatch) Dispatch(surface.Data(), image, 1, 1);
    if (late) {
        std::fill_n(expected.begin() + *late, LateBytes, LateByte);
        lateOffset = *late;
        lateBytes = LateBytes;
        lateSurface = surface.Data();
        AgcDriver::GuestMemory::SetStoreGuard(&StoreLate);
        StorageTexture::FlushPending(reinterpret_cast<std::uint64_t>(surface.Data()), bytes);
        AgcDriver::GuestMemory::SetStoreGuard(nullptr);
        if (std::exchange(lateSurface, nullptr) != nullptr) return Report(std::string(image.name) + ", one page written, " + name, "the other pages were not stored by the CPU, so nothing keeps a later CPU write from being overwritten");
    }
    Read(surface.Data(), bytes);
    return Report(std::string(image.name) + ", one page written, " + name, FirstDifference(surface.Data(), expected.data(), bytes, "is neither the CPU's nor the result"));
}

bool SameValuePageSurvives(const Surface& image, bool requireWatch) {
    const auto name = std::string(image.name) + ", one page written, another page stored with its old value during the GPU's work";
    const auto bytes = std::size_t{image.width} * image.height * TexelBytes;
    GuestSurface reference;
    Dispatch(reference.Data(), image);
    StorageTexture::FlushAllPending("test");
    Read(reference.Data(), bytes);
    std::vector<std::uint8_t> expected(reference.Data(), reference.Data() + bytes);
    Require(std::any_of(expected.begin() + LatePageOffset, expected.begin() + LatePageOffset + PageBytes, [](std::uint8_t byte) { return byte != 0; }), "storage kept beside a CPU write: the reference dispatch stored nothing in the late page");
    std::fill_n(expected.begin() + WrittenPageOffset, PageBytes, CpuByte);
    std::fill_n(expected.begin() + LatePageOffset, PageBytes, std::uint8_t{0});

    GuestSurface surface;
    Dispatch(surface.Data(), image);
    const auto address = reinterpret_cast<std::uint64_t>(surface.Data());
    if (!AgcDriver::GuestMemory::Watched(address, bytes)) {
        Require(!requireWatch, "storage kept beside a CPU write: the image left the write watch, so no write into it is seen");
        std::cout << "storage kept beside a CPU write, " << name << ": not run, the image is outside the write watch\n";
        return true;
    }
    std::memset(surface.Data() + WrittenPageOffset, CpuByte, PageBytes);
    lateOffset = LatePageOffset;
    lateBytes = PageBytes;
    lateValue = 0;
    lateSurface = surface.Data();
    StorageTexture::SetCpuStoreHookForTest(&StoreLate);
    StorageTexture::FlushPending(address, bytes);
    StorageTexture::SetCpuStoreHookForTest(nullptr);
    lateValue = LateByte;
    if (std::exchange(lateSurface, nullptr) != nullptr) return Report(name, "the other pages were not stored by the CPU, so nothing was written during the GPU's work");
    Read(surface.Data(), bytes);
    return Report(name, FirstDifference(surface.Data(), expected.data(), bytes, "is neither the CPU's nor the result"));
}

bool DeviceStoresCountAsCpuWrites() {
    GuestSurface probe;
    const Surface image{"probe", 256, 64, TileLinear};
    constexpr std::size_t blocks = 2;
    const auto address = reinterpret_cast<std::uint64_t>(probe.Data());
    Dispatch(probe.Data(), image);
    StorageTexture::FlushPending(address, blocks * BlockBytes);
    const std::vector<std::uint64_t> since(blocks, AgcDriver::GuestMemory::TrackerGeneration());
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::CollectWritesUncached(address, blocks * BlockBytes);
    std::array<std::uint8_t, blocks> changed{};
    std::array<std::uint8_t, blocks> cpu{};
    return AgcDriver::GuestMemory::ChangedBlocks(address, blocks * BlockBytes, since, changed, cpu) && std::any_of(cpu.begin(), cpu.end(), [](std::uint8_t written) { return written != 0; });
}

using Steps = std::vector<std::function<void(std::uint8_t*)>>;

bool StoredOnceWhenWrittenOver(const Surface& image, bool requireWatch) {
    const auto name = std::string(image.name) + ", every page written while an explicit store reads it";
    const auto bytes = std::size_t{image.width} * image.height * TexelBytes;
    GuestSurface surface;
    const auto address = reinterpret_cast<std::uint64_t>(surface.Data());
    Dispatch(surface.Data(), image);
    if (!AgcDriver::GuestMemory::Watched(address, bytes)) {
        Require(!requireWatch, "storage kept beside a CPU write: the image left the write watch, so no write into it is seen");
        std::cout << "storage kept beside a CPU write, " << name << ": not run, the image is outside the write watch\n";
        return true;
    }
    std::memset(surface.Data() + WrittenPageOffset, CpuByte, PageBytes);
    const auto texture = StorageTexture::FindPending(address, bytes);
    Require(texture != nullptr, "storage kept beside a CPU write: the dispatched image has no results pending");
    lateOffset = 0;
    lateBytes = bytes;
    lateStored = false;
    lateSurface = surface.Data();
    flushBeforeRead = AgcDriver::GuestMemory::CurrentFlushHook();
    AgcDriver::GuestMemory::SetFlushHook(&WriteAndFlushBeforeRead);
    std::string failure;
    try {
        texture->WriteBack();
    } catch (const std::runtime_error& error) {
        failure = error.what();
    }
    AgcDriver::GuestMemory::SetFlushHook(flushBeforeRead);
    lateSurface = nullptr;
    if (failure.empty() && !lateStored) failure = "the store did not read guest memory, so nothing was written during the read";
    Read(surface.Data(), bytes);
    const std::vector<std::uint8_t> expected(bytes, LateByte);
    if (failure.empty()) failure = FirstDifference(surface.Data(), expected.data(), bytes, "written by the CPU was overwritten");
    return Report(name, failure);
}

std::uint64_t ImportsMade() {
    std::uint64_t made = 0;
    for (const auto& requester : AgcDriver::Graphics::HostImportCounters().requesters) made += requester.made;
    return made;
}

void ProtectAndRestore(std::uint8_t* block) {
    for (const bool writable : {false, true}) {
        GuestAllocations::Mutation().Protect(block, SurfaceBytes, true, writable, true, [&] {
#ifdef _WIN32
            DWORD prior = 0;
            Require(VirtualProtect(block, SurfaceBytes, writable ? PAGE_READWRITE : PAGE_READONLY, &prior) != 0, "storage kept beside a CPU write: cannot change the surface's protection");
#else
            Require(mprotect(block, SurfaceBytes, writable ? PROT_READ | PROT_WRITE : PROT_READ) == 0, "storage kept beside a CPU write: cannot change the surface's protection");
#endif
        });
    }
}

bool ResultsSurviveNewImport(const Surface& image, const AgcDriver::Graphics::Context* importer, std::span<const std::size_t> writtenPages, const char* name, bool requireImport) {
    const auto bytes = std::size_t{image.width} * image.height * TexelBytes;
    GuestSurface reference;
    Dispatch(reference.Data(), image);
    StorageTexture::FlushAllPending("test");
    Read(reference.Data(), bytes);
    std::vector<std::uint8_t> expected(reference.Data(), reference.Data() + bytes);
    Require(std::any_of(expected.begin(), expected.end(), [](std::uint8_t byte) { return byte != 0; }), "storage kept beside a CPU write: the reference dispatch stored nothing");
    for (const auto page : writtenPages) std::fill_n(expected.begin() + page, PageBytes, CpuByte);

    GuestSurface surface;
    Dispatch(surface.Data(), image);
    Require(std::all_of(surface.Data(), surface.Data() + bytes, [](std::uint8_t byte) { return byte == 0; }), "storage kept beside a CPU write: the results reached guest memory before the new import, so none was pending");
    if (!AgcDriver::GuestMemory::Watched(reinterpret_cast<std::uint64_t>(surface.Data()), bytes)) {
        Require(!requireImport, "storage kept beside a CPU write: the image left the write watch, so no page of it can be told apart");
        std::cout << "storage kept beside a CPU write, " << image.name << ", " << name << ": not run, the image is outside the write watch\n";
        return true;
    }
    ProtectAndRestore(surface.Data());
    const auto made = ImportsMade();
    if (importer != nullptr) Require(AgcDriver::Graphics::HostImportFor(*importer, reinterpret_cast<std::uint64_t>(surface.Data()), bytes) != nullptr, "storage kept beside a CPU write: the surface was not imported again");
    for (const auto page : writtenPages) std::memset(surface.Data() + page, CpuByte, PageBytes);
    Read(surface.Data(), bytes);
    Require(!requireImport || ImportsMade() != made, "storage kept beside a CPU write: the store did not import the surface again");
    return Report(std::string(image.name) + ", " + name, FirstDifference(surface.Data(), expected.data(), bytes, "is neither the CPU's nor the result"));
}

enum class Late { None, DuringStore };

bool StepsAgree(const Surface& image, bool requireWatch, const char* name, const Steps& steps, const Steps& between = {}, Late late = Late::None) {
    const auto bytes = std::size_t{image.width} * image.height * TexelBytes;
    GuestSurface settled;
    {
        const ComparedImports compared;
        for (const auto& step : steps) {
            step(settled.Data());
            StorageTexture::FlushAllPending("test");
            Read(settled.Data(), bytes);
        }
    }
    GuestSurface surface;
    lateStored = false;
    for (std::size_t k = 0; k < steps.size(); ++k) {
        steps[k](surface.Data());
        if (k == 0 && !AgcDriver::GuestMemory::Watched(reinterpret_cast<std::uint64_t>(surface.Data()), bytes)) {
            Require(!requireWatch, "storage kept beside a CPU write: the image left the write watch, so no write into it is seen");
            std::cout << "storage kept beside a CPU write, " << image.name << ", " << name << ": not run, the image is outside the write watch\n";
            return true;
        }
        if (k < between.size() && between[k]) between[k](surface.Data());
    }
    if (late == Late::DuringStore && !lateStored) return Report(std::string(image.name) + ", " + name, "the CPU's write did not fall into the store");
    Read(surface.Data(), bytes);
    return Report(std::string(image.name) + ", " + name, FirstDifference(surface.Data(), settled.Data(), bytes, "is not what the same steps leave one at a time"));
}

bool OrdersAgree(const Surface& image, bool requireWatch) {
    const auto bytes = std::size_t{image.width} * image.height * TexelBytes;
    auto other = image;
    other.format = FormatRg32Float;
    const auto first = [image](std::uint8_t* at) { Dispatch(at, image); };
    const auto second = [other](std::uint8_t* at) { Dispatch(at, other); };
    const auto secondInPart = [other](std::uint8_t* at) { Dispatch(at, other, other.width / GroupTexels, 2); };
    const auto page = [](std::uint8_t* at) { std::memset(at + WrittenPageOffset, CpuByte, PageBytes); };
    const auto pageOfNextBlock = [](std::uint8_t* at) { std::memset(at + BlockBytes + WrittenPageOffset, CpuByte, PageBytes); };
    const auto fill = [](std::uint8_t* at) { std::memset(at, FilledByte, BlockBytes); };
    const auto storeOverCpu = [bytes](std::uint8_t* at) { StorageTexture::FlushPending(reinterpret_cast<std::uint64_t>(at), bytes, nullptr, "idle"); };
    const auto storeFails = [bytes](std::uint8_t* at) {
        StorageTexture::SetStoreFailureForTest(true);
        bool failed = false;
        try {
            StorageTexture::FlushPending(reinterpret_cast<std::uint64_t>(at), bytes);
        } catch (const std::runtime_error&) {
            failed = true;
        }
        StorageTexture::SetStoreFailureForTest(false);
        Require(failed, "storage kept beside a CPU write: the injected failure did not reach the store");
    };
    const auto storeWithLatePage = [bytes](std::size_t offset, bool atRead, const char* reason) {
        return [=](std::uint8_t* at) {
            lateOffset = offset;
            lateBytes = PageBytes;
            lateSurface = at;
            flushBeforeRead = AgcDriver::GuestMemory::CurrentFlushHook();
            if (atRead) AgcDriver::GuestMemory::SetFlushHook(&WriteBeforeRead);
            else AgcDriver::GuestMemory::SetStoreGuard(&StoreLate);
            StorageTexture::FlushPending(reinterpret_cast<std::uint64_t>(at), bytes, nullptr, reason);
            AgcDriver::GuestMemory::SetFlushHook(flushBeforeRead);
            AgcDriver::GuestMemory::SetStoreGuard(nullptr);
            if (std::exchange(lateSurface, nullptr) != nullptr) std::memset(at + lateOffset, LateByte, lateBytes);
        };
    };
    static const bool watchSeesDevice = DeviceStoresCountAsCpuWrites();
    const auto useImage = [image](std::uint8_t* at) {
        if (watchSeesDevice) Dispatch(at, image, 1, 1);
        else Dispatch(at, image, image.width / GroupTexels, image.height / GroupTexels, AddOneCode);
    };
    bool passed = true;
    for (const std::string reason : {"memory access", "idle"}) {
        constexpr auto nextBlock = BlockBytes + LatePageOffset;
        passed = StepsAgree(image, requireWatch, ("the next block written during the store, " + reason).c_str(), {first, page, storeWithLatePage(nextBlock, false, reason.c_str()), useImage}, {}, Late::DuringStore) && passed;
        passed = StepsAgree(image, requireWatch, ("another page written before the store reads it, " + reason).c_str(), {first, page, storeWithLatePage(LatePageOffset, true, reason.c_str()), useImage}, {}, Late::DuringStore) && passed;
        passed = StepsAgree(image, requireWatch, ("the next block written before the store reads it, " + reason).c_str(), {first, page, storeWithLatePage(nextBlock, true, reason.c_str()), useImage}, {}, Late::DuringStore) && passed;
    }
    passed = StoredOnceWhenWrittenOver(image, requireWatch) && passed;
    passed = StepsAgree(image, requireWatch, "a store that fails", {first, page}, {{}, storeFails}) && passed;
    if (image.tileMode == TileLinear && watchSeesDevice) {
        std::cout << "storage kept beside a CPU write, " << image.name << ", another format: not run, the write watch takes this device's own stores for CPU writes\n";
        return passed;
    }
    passed = StepsAgree(image, requireWatch, "another format over a part, no page written", {second, first, secondInPart}) && passed;
    passed = StepsAgree(image, requireWatch, "another format written over a part", {second, first, page, secondInPart}) && passed;
    passed = StepsAgree(image, requireWatch, "another format written over all of it", {second, first, page, second}) && passed;
    passed = StepsAgree(image, requireWatch, "results taken over from another format", {second, pageOfNextBlock, fill, first, secondInPart, page}, {{}, storeOverCpu}) && passed;
    passed = StepsAgree(image, requireWatch, "a page written after a part of another format's results", {second, first, secondInPart, page}) && passed;
    return passed;
}

}

int main(int argc, char** argv) {
    try {
#ifdef _WIN32
        _putenv_s("APS5_NO_IDLE_STORE", "1");
#else
        setenv("APS5_NO_IDLE_STORE", "1", 1);
#endif
        const std::span<char*> options(argv + 1, static_cast<std::size_t>(argc - 1));
        const auto given = [&](std::string_view option) { return std::ranges::any_of(options, [&](const char* text) { return text == option; }); };
        const bool watchedImports = given("--watched-imports");
        std::optional<AgcDriver::Graphics::Context> importer;
        {
            std::shared_ptr<AgcDriver::VulkanDevice> device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            if (watchedImports) {
                AgcDriver::DriverDetail::DriverTestAccess::UseDevice(device);
                if (!WatchImports(AgcDriver::VulkanDeviceTestAccess::ContextOf(*device))) {
                    forcedWatch.reset();
                    AgcDriverShutdown_nid_postfix();
                    std::puts("skipped, the driver compares host imports on this device instead of watching them, so no page was split");
                    return VulkanTestSkipped;
                }
                importer = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
            }
        }
        const bool requireWatch = watchedImports || given("--require-write-watch");
        const bool requireWarning = given("--require-warning");
        if (requireWatch && !AgcDriver::GuestMemory::WriteWatched()) {
            std::puts("skipped, the device lacks a write watch for guest memory");
            return VulkanTestSkipped;
        }
        constexpr std::array<Image, 2> images{{
            {"an image smaller than its block", SmallHeight, 0},
            {"the last block of a larger image", OverhangingHeight, BlockBytes},
        }};
        bool passed = true;
        for (const auto& image : images) {
            if (watchedImports) break;
            passed = ResultsSurvive(image, Beside::Written, "written beside", requireWatch) && passed;
            passed = ResultsSurvive(image, Beside::NeighbourDispatched, "neighbour written and dispatched", requireWatch) && passed;
            passed = ResultsSurvive(image, Beside::Rewatched, "rewatched", requireWatch) && passed;
            for (const bool unmapped : {false, true}) passed = CpuBytesSurviveOverImage(image, requireWarning, unmapped) && passed;
        }
        passed = EdgeSurvivesLateNeighbour(images.back(), requireWatch) && passed;
        constexpr std::array<Surface, 3> surfaces{{
            {"a linear image of two blocks", 256, 64, TileLinear},
            {"a tiled image of two blocks", 128, 128, TileRenderX64KiB},
            {"a tiled image of 32 blocks", 512, 512, TileRenderX64KiB},
        }};
        for (const auto& surface : surfaces) {
            passed = OtherPagesSurvive(surface, NextUse::CpuRead, "read by the CPU", requireWatch) && passed;
            passed = OtherPagesSurvive(surface, NextUse::Dispatch, "dispatched again", requireWatch) && passed;
            passed = OtherPagesSurvive(surface, NextUse::CpuRead, "written again there during the store", requireWatch, LateInWrittenPage) && passed;
            passed = OtherPagesSurvive(surface, NextUse::CpuRead, "another page written during the store", requireWatch, LateInOtherPage) && passed;
            passed = SameValuePageSurvives(surface, requireWatch) && passed;
            passed = OrdersAgree(surface, requireWatch) && passed;
            constexpr std::array<std::size_t, 1> writtenPage{WrittenPageOffset};
            passed = ResultsSurviveNewImport(surface, nullptr, writtenPage, "one page written, imported again by the store", watchedImports) && passed;
            if (!importer) continue;
            passed = ResultsSurviveNewImport(surface, &*importer, {}, "no page written, imported again before the store", true) && passed;
            passed = ResultsSurviveNewImport(surface, &*importer, writtenPage, "one page written after a new import", true) && passed;
        }
        for (const bool unmapped : {false, true}) DropsAtNextBind(requireWarning, unmapped);
        importer.reset();
        forcedWatch.reset();
        AgcDriverShutdown_nid_postfix();
        if (passed) std::puts("storage kept beside a CPU write tests passed");
        return passed ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        forcedWatch.reset();
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
