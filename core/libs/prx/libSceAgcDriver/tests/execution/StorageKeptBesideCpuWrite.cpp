#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ResultWarnings.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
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
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::StorageTexture;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t FormatRgba16Float = 71;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Linear = 0;
constexpr std::uint32_t Standard64KB = 9;
constexpr std::size_t RowBytes = Width * 8u;
constexpr std::size_t BlockBytes = 0x10000;
constexpr std::size_t SurfaceBytes = 2 * BlockBytes;
constexpr std::uint32_t SmallHeight = 8;
constexpr std::uint32_t OverhangingHeight = 136;
constexpr std::size_t BesideOffset = 0x8000;
constexpr std::size_t BesideBytes = 0x100;
constexpr std::uint8_t CpuByte = 0x5a;

alignas(256) constexpr std::array<std::uint32_t, 11> WriteCode{0xd7460004u, 0x0401060eu, 0xd7460005u, 0x0405060fu, 0x7e100d04u, 0x7e120d05u, 0x7e140c0du, 0x7e1602f2u, 0xf0200f08u, 0x00000804u, 0xbf810000u};

std::array<std::uint32_t, 8> Descriptor(const void* texels, std::uint32_t height, std::uint32_t swizzle) {
    const auto address = reinterpret_cast<std::uintptr_t>(texels);
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (FormatRgba16Float << 20u) | (((Width - 1u) & 3u) << 30u),
        ((Width - 1u) >> 2u) | ((height - 1u) << 14u),
        0xfacu | (swizzle << 20u) | (Type2D << 28u),
        0u, 0u, 0u, 0u,
    };
}

void Dispatch(std::uint8_t* texels, std::uint32_t height, std::uint32_t swizzle = Linear) {
    std::vector<std::uint32_t> data;
    const auto texture = Descriptor(texels, height, swizzle);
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
    const auto code = reinterpret_cast<std::uintptr_t>(WriteCode.data());
    const std::array<std::uint32_t, 2> program{static_cast<std::uint32_t>(code >> 8u), static_cast<std::uint32_t>(code >> 40u)};
    registers(0x20c, program);
    const std::array<std::uint32_t, 1> resource{(static_cast<std::uint32_t>(data.size()) << 1u) | (7u << 7u) | (1u << 11u)};
    registers(0x213, resource);
    registers(0x240, data);
    words.insert(words.end(), {0xc0031500u, Width / 8u, height / 8u, 1u, 0x41u});
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    AgcDriverWaitIdle_nid_postfix();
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
    Dispatch(guest, SmallHeight, Standard64KB);
    Require(std::all_of(guest, guest + SurfaceBytes, [](std::uint8_t byte) { return byte == 0; }), "storage kept beside a CPU write: the tiled results reached guest memory before the CPU's write, so none was pending");
    if (unmapped) StorageTexture::NoteUnmapped(reinterpret_cast<std::uint64_t>(guest), SurfaceBytes);
    std::memset(guest, CpuByte, BlockBytes);
    const auto warned = AgcDriver::ResultWarningCount(AgcDriver::ResultWarning::ImageResultsDropped);
    Dispatch(guest, SmallHeight, Standard64KB);
    const bool counted = AgcDriver::ResultWarningCount(AgcDriver::ResultWarning::ImageResultsDropped) != warned;
    Require(unmapped || !requireWarning || counted, "storage kept beside a CPU write: results dropped when a tiled image was bound again were not counted as a warning");
    Require(!unmapped || !counted, "storage kept beside a CPU write: results in unmapped memory, dropped when a tiled image was bound again, were counted as a warning");
}

}

int main(int argc, char** argv) {
    try {
#ifdef _WIN32
        _putenv_s("APS5_NO_IDLE_STORE", "1");
#else
        setenv("APS5_NO_IDLE_STORE", "1", 1);
#endif
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        const std::span<char*> options(argv + 1, static_cast<std::size_t>(argc - 1));
        const auto given = [&](std::string_view option) { return std::ranges::any_of(options, [&](const char* text) { return text == option; }); };
        const bool requireWatch = given("--require-write-watch");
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
            passed = ResultsSurvive(image, Beside::Written, "written beside", requireWatch) && passed;
            passed = ResultsSurvive(image, Beside::NeighbourDispatched, "neighbour written and dispatched", requireWatch) && passed;
            passed = ResultsSurvive(image, Beside::Rewatched, "rewatched", requireWatch) && passed;
            for (const bool unmapped : {false, true}) passed = CpuBytesSurviveOverImage(image, requireWarning, unmapped) && passed;
        }
        for (const bool unmapped : {false, true}) DropsAtNextBind(requireWarning, unmapped);
        AgcDriverShutdown_nid_postfix();
        if (passed) std::puts("storage kept beside a CPU write tests passed");
        return passed ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
