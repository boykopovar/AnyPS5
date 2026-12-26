#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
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
#include <cstdlib>
#include <sys/mman.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::StorageTexture;
constexpr std::uint32_t Side = 128;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t TileStandard4KB = 0x05;
constexpr std::uint32_t TileR64KBX = 0x1b;
constexpr std::uint32_t Type2D = 9;
constexpr std::size_t Block = 0x10000;
constexpr std::size_t SurfaceBytes = Block;
constexpr std::size_t LargeSurfaceBytes = 0x40000;
constexpr std::size_t LargeSurfaceOffset = 0x2000;
constexpr std::uint32_t Untouched = 0xdeadbeefu;
constexpr std::uint32_t Stored = 0x12345678u;
constexpr std::uint32_t StoredAgain = 0x87654321u;

alignas(256) constexpr std::array<std::uint32_t, 7> StoreCode{
    0x7e040300, 0x7e060280, 0x7e0202ff, Stored, 0xf0200108, 0x00020102, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 7> StoreRowsCode{
    0x7e040300, 0x7e060210, 0x7e0202ff, Stored, 0xf0200108, 0x00020102, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 7> StoreRowsAgainCode{
    0x7e040300, 0x7e060210, 0x7e0202ff, StoredAgain, 0xf0200108, 0x00020102, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 8> LoadRowCode{
    0x7e020280, 0xf0001108, 0x00010300, 0x34080082, 0xbf8c3f70, 0xe0701000, 0x80000304, 0xbf810000,
};

constexpr std::uint32_t RowThreads = 32;
constexpr std::uint32_t LinearWidth = 256;
constexpr std::uint32_t LinearHeight = 64;
constexpr std::uint32_t TileLinear = 0;
constexpr std::uint32_t TgidYEnable = 1u << 8u;

enum class Mode { Enabled, Disabled, Unimported, LargePartialEdge, RepeatedStore };

alignas(256) std::array<std::uint32_t, RowThreads> Output{};

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

std::array<std::uint32_t, 8> TextureDescriptor(const std::uint32_t* texels, std::uint32_t width = Side, std::uint32_t height = Side, std::uint32_t tile = TileR64KBX) {
    const auto address = AddressOf(texels);
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32UInt << 20u) | (((width - 1u) & 3u) << 30u),
        ((width - 1u) >> 2u) | ((height - 1u) << 14u),
        0xfacu | (tile << 20u) | (Type2D << 28u),
        0u,
        0u,
        0u,
        0u,
    };
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = AddressOf(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

void Dispatch(std::vector<std::uint32_t>& words, std::span<const std::uint32_t> code, std::uint32_t threads, std::uint32_t resource, std::span<const std::uint32_t> userData, std::uint32_t groups, std::uint32_t rows = 1) {
    const auto registers = [&](const std::uint32_t first, const std::span<const std::uint32_t> values) {
        words.push_back(0xc0007600u | (static_cast<std::uint32_t>(values.size()) << 16u));
        words.push_back(first);
        words.insert(words.end(), values.begin(), values.end());
    };
    const std::array<std::uint32_t, 3> shape{threads, 1, 1};
    registers(0x207, shape);
    const auto address = AddressOf(code.data());
    const std::array<std::uint32_t, 2> program{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u)};
    registers(0x20c, program);
    const std::array<std::uint32_t, 1> layout{resource};
    registers(0x213, layout);
    registers(0x240, userData);
    words.insert(words.end(), {0xc0031500u, groups, rows, 1, 0x41u});
}

void Store(std::vector<std::uint32_t>& words, const std::uint32_t* texels, std::uint32_t width = Side, std::uint32_t height = Side, std::uint32_t tile = TileR64KBX, std::span<const std::uint32_t> code = StoreCode, std::uint32_t threads = 8, std::uint32_t rows = 1) {
    std::array<std::uint32_t, 16> userData{};
    const auto texture = TextureDescriptor(texels, width, height, tile);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    const auto resource = (static_cast<std::uint32_t>(userData.size()) << 1u) | (rows > 1 ? TgidYEnable : 0u);
    Dispatch(words, code, threads, resource, userData, 1, rows);
}

class Surface {
public:
    explicit Surface(std::size_t bytes = SurfaceBytes, std::size_t offset = 0) : bytes(bytes), allocationBytes(bytes + offset + Block) {
#ifdef _WIN32
        allocation = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(allocationBytes, Block));
        if (allocation != nullptr) GuestArena::GuestArenaCommit_nid_postfix(allocation, allocationBytes, PAGE_READWRITE, allocationBytes);
        region = allocation == nullptr ? nullptr : allocation + offset;
#else
        void* mapped = mmap(nullptr, allocationBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + Block - 1) & ~std::uintptr_t{Block - 1};
            region = reinterpret_cast<std::uint8_t*>(aligned + offset);
            const auto prefix = static_cast<std::size_t>(region - static_cast<std::uint8_t*>(mapped));
            if (prefix != 0) munmap(mapped, prefix);
            const auto suffix = allocationBytes - prefix - bytes;
            if (suffix != 0) munmap(region + bytes, suffix);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(region, bytes);
        }
#endif
        Require(region != nullptr, "label ordered flush: cannot allocate the guest surface");
        texels = reinterpret_cast<std::uint32_t*>(region);
        std::fill(texels, texels + bytes / 4u, Untouched);
        GuestAllocations::Mutation().Add(region, bytes, true, true, true);
    }

    ~Surface() {
        GuestAllocations::Mutation().Remove(region);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(allocation, allocationBytes);
        GuestArena::GuestArenaRelease_nid_postfix(allocation, allocationBytes);
#else
        munmap(region, bytes);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(region, bytes);
#endif
    }

    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;

    std::uint32_t* Texels() const { return texels; }
    std::size_t Bytes() const { return bytes; }

private:
    std::uint8_t* allocation = nullptr;
    std::uint8_t* region = nullptr;
    std::uint32_t* texels = nullptr;
    std::size_t bytes;
    std::size_t allocationBytes;
};

struct LabelReadbacks {
    std::uint64_t occasional;
    std::uint64_t completion;

    static LabelReadbacks Sample() { return {StorageTexture::OccasionalLabelStores(), StorageTexture::CompletionLabelStores()}; }
};

LabelReadbacks LabelAfterStore(const Surface& surface, std::uint32_t* label,
    std::uint32_t width = Side, std::uint32_t height = Side, std::uint32_t tile = TileR64KBX,
    std::span<const std::uint32_t> code = StoreCode, std::uint32_t expected = Stored,
    std::uint32_t threads = 8, std::uint32_t rows = 1, std::size_t minimumStored = 8,
    const std::function<void()>& beforeIdle = {}) {
    std::vector<std::uint32_t> words;
    Store(words, surface.Texels(), width, height, tile, code, threads, rows);
    const auto labelAddress = AddressOf(label);
    words.insert(words.end(), {0xc0064900u, 0x514u, (1u << 29u) | (2u << 24u), static_cast<std::uint32_t>(labelAddress), static_cast<std::uint32_t>(labelAddress >> 32u), 1u, 0, 0});
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::atomic_ref<std::uint32_t>(*label).load() == 0) {
        Require(std::chrono::steady_clock::now() < deadline, "label ordered flush: the label never landed");
        std::this_thread::yield();
    }
    const auto atLabel = LabelReadbacks::Sample();
    if (minimumStored != 0) {
        std::vector<std::uint32_t> landed(surface.Bytes() / sizeof(std::uint32_t));
        std::memcpy(landed.data(), surface.Texels(), surface.Bytes());
        const auto stored = std::count(landed.begin(), landed.end(), expected);
        Require(static_cast<std::size_t>(stored) >= minimumStored, "label ordered flush: the label was visible before the image store it follows (" + std::to_string(stored) + " of " + std::to_string(minimumStored) + " expected texels)");
    }
    if (beforeIdle) beforeIdle();
    AgcDriverWaitIdle_nid_postfix();
    return atLabel;
}

void SubmitWords(std::vector<std::uint32_t>& words) {
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    AgcDriverWaitIdle_nid_postfix();
}

void LoadRow(const Surface& surface) {
    Output.fill(0xdeadbeefu);
    std::array<std::uint32_t, 16> userData{};
    const auto buffer = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * sizeof(std::uint32_t)));
    const auto texture = TextureDescriptor(surface.Texels(), LinearWidth, LinearHeight, TileLinear);
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    std::vector<std::uint32_t> words;
    Dispatch(words, LoadRowCode, RowThreads, static_cast<std::uint32_t>(userData.size()) << 1u, userData, 1);
    SubmitWords(words);
}

void RepeatStoreUnderView(const Surface& surface) {
    const auto begin = AddressOf(surface.Texels());
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{begin, begin + SurfaceBytes}}};
    LoadRow(surface);
    Require(std::all_of(Output.begin(), Output.end(), [](std::uint32_t value) { return value == Untouched; }), "repeated store: the linear view did not read the untouched guest bytes");
    for (int round = 0; round < 6; ++round) {
        const bool again = round % 2 != 0;
        std::vector<std::uint32_t> words;
        Store(words, surface.Texels(), Side, Side, TileR64KBX, again ? std::span<const std::uint32_t>(StoreRowsAgainCode) : std::span<const std::uint32_t>(StoreRowsCode), Side, Side);
        SubmitWords(words);
        for (int read = 0; read < 3; ++read) {
            LoadRow(surface);
            const auto expected = again ? StoredAgain : Stored;
            for (std::uint32_t index = 0; index < RowThreads; ++index) Require(Output[index] == expected, "repeated store: read " + std::to_string(read) + " after store " + std::to_string(round) + " got " + std::to_string(Output[index]) + " at texel " + std::to_string(index) + " instead of " + std::to_string(expected));
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            Require(StorageTexture::AnyPendingOverlaps(range), "repeated store: the store's results did not stay pending under the view converted from them");
        }
    }
}

void RefreshAfterStore(const Surface& surface, Mode mode) {
    LoadRow(surface);
    Require(std::all_of(Output.begin(), Output.end(), [](std::uint32_t value) { return value == Untouched; }), "label ordered flush: the linear view did not read the untouched guest bytes");
    std::array<std::uint32_t, 16> userData{};
    const auto texture = TextureDescriptor(surface.Texels());
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    std::vector<std::uint32_t> words;
    Dispatch(words, StoreRowsCode, Side, (static_cast<std::uint32_t>(userData.size()) << 1u) | TgidYEnable, userData, 1, Side);
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    LoadRow(surface);
    for (std::uint32_t index = 0; index < RowThreads; ++index) Require(Output[index] == Stored, "label ordered flush: the refreshed linear view reads " + std::to_string(Output[index]) + " at texel " + std::to_string(index) + " instead of the tiled store");
    const auto begin = AddressOf(surface.Texels());
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{begin, begin + SurfaceBytes}}};
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        const bool pending = StorageTexture::AnyPendingOverlaps(range);
        if (mode == Mode::Unimported && std::getenv("APS5_NO_GPU_CONVERTED_SAMPLING") == nullptr) Require(pending, "label ordered flush: no storage results stayed pending under the linear view converted on the GPU");
        if (pending) {
            Require(std::all_of(surface.Texels(), surface.Texels() + SurfaceBytes / 4u, [](std::uint32_t value) { return value == Untouched; }), "label ordered flush: guest memory changed while the storage results over it were still pending");
            Require(StorageTexture::FlushPending(begin, SurfaceBytes, nullptr, "label ordered flush test"), "label ordered flush: an explicit flush stored none of the pending storage results");
            Require(!StorageTexture::AnyPendingOverlaps(range), "label ordered flush: storage results stayed pending after an explicit flush");
        }
    }
    for (std::uint32_t index = 0; index < RowThreads; ++index) Require(Output[index] == surface.Texels()[index], "label ordered flush: the refreshed linear view disagrees with guest memory at texel " + std::to_string(index) + " once the storage results are stored");
}

}

int main(int argc, char** argv) {
    try {
#ifdef _WIN32
        Require(_putenv_s("APS5_NO_LABEL_READ_TRAP", "1") == 0, "label ordered flush: the label read traps could not be switched off");
#else
        Require(setenv("APS5_NO_LABEL_READ_TRAP", "1", 1) == 0, "label ordered flush: the label read traps could not be switched off");
#endif
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        struct ShutdownGuard {
            ~ShutdownGuard() { try { AgcDriverShutdown_nid_postfix(); } catch (...) {} }
        } shutdown;
        {
            Surface probe;
            const auto described = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(probe.Texels()))).guestBytes;
            Require(described == SurfaceBytes && described <= StorageTexture::SmallStoreBytes, "label ordered flush: the surface is not a small storage image");
        }
        alignas(256) static std::uint32_t words[64]{};
        GuestAllocations::Mutation().Add(words, sizeof(words), true, true, true);
        struct Unregister {
            ~Unregister() { GuestAllocations::Mutation().Remove(words); }
        } unregister;
        const std::string option = argc > 1 ? argv[1] : "";
        const Mode mode = option == "--disabled" ? Mode::Disabled : option == "--unimported" ? Mode::Unimported : option == "--large-partial-edge" ? Mode::LargePartialEdge : option == "--repeated-store" ? Mode::RepeatedStore : Mode::Enabled;
        if (mode == Mode::LargePartialEdge) {
            Surface surface(LargeSurfaceBytes, LargeSurfaceOffset);
            const auto descriptor = AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(surface.Texels(), 256, 256, TileStandard4KB));
            const auto layout = AgcDriver::Graphics::DescribeSurface(descriptor);
            Require(layout.guestBytes == LargeSurfaceBytes && layout.guestBytes > StorageTexture::SmallStoreBytes && layout.guestBytes <= StorageTexture::OccasionalStoreBytes, "label ordered flush: the edge surface is outside the bounded tiled readback size");
            Require(descriptor.baseAddress % Block == LargeSurfaceOffset && (descriptor.baseAddress + layout.guestBytes) % Block != 0, "label ordered flush: the edge surface does not cross two partial 64 KiB writeback units");
            const auto occasional = StorageTexture::OccasionalLabelStores();
            const auto completion = StorageTexture::CompletionLabelStores();
            auto* label = &words[0];
            *label = 0;
            const auto atLabel = LabelAfterStore(surface, label, 256, 256, TileStandard4KB, StoreRowsCode, Stored, 256, 256, LargeSurfaceBytes / sizeof(std::uint32_t));
            const auto afterIdle = LabelReadbacks::Sample();
            Require(afterIdle.occasional == occasional + 1u && afterIdle.completion == completion,
                    "label ordered flush: the initial store was not counted only as occasional (before/at label/after idle: occasional " +
                    std::to_string(occasional) + "/" + std::to_string(atLabel.occasional) + "/" + std::to_string(afterIdle.occasional) +
                    ", completion " + std::to_string(completion) + "/" + std::to_string(atLabel.completion) + "/" + std::to_string(afterIdle.completion) + ")");
            auto* surfaceBytes = reinterpret_cast<std::uint8_t*>(surface.Texels());
            std::uint8_t firstValue = 0;
            std::memcpy(&firstValue, &Stored, 1);
            constexpr std::uint8_t lastValue = 0x72;
            *label = 0;
            const auto repeatedWriteFlip = StorageTexture::FlipSerial();
            LabelAfterStore(surface, label, 256, 256, TileStandard4KB, StoreRowsAgainCode, StoredAgain, 256, 256, LargeSurfaceBytes / sizeof(std::uint32_t), [&] {
                surfaceBytes[0] = firstValue;
                surfaceBytes[LargeSurfaceBytes - 1] = lastValue;
            });
            Require(StorageTexture::FlipSerial() == repeatedWriteFlip, "label ordered flush: the repeated image store crossed a flip boundary");
            Require(StorageTexture::OccasionalLabelStores() == occasional + 1u && StorageTexture::CompletionLabelStores() == completion + 1u,
                    "label ordered flush: the repeated same-flip store was not counted only as a completion readback");
            AgcDriver::GuestMemory::FlushGpuWrites(AddressOf(surface.Texels()), LargeSurfaceBytes);
            Require(surfaceBytes[0] == firstValue && surfaceBytes[LargeSurfaceBytes - 1] == lastValue, "label ordered flush: a later CPU edge write was replaced by the completed image result");
            std::array<std::uint8_t, sizeof(StoredAgain)> expectedPattern{};
            std::memcpy(expectedPattern.data(), &StoredAgain, sizeof(StoredAgain));
            for (std::size_t index = 1; index + 1 < LargeSurfaceBytes; ++index) {
                Require(surfaceBytes[index] == expectedPattern[index % expectedPattern.size()], "label ordered flush: a later CPU edge write damaged completed GPU image data");
            }
            Surface oncePerFlip(LargeSurfaceBytes, LargeSurfaceOffset);
            auto* oncePerFlipLabel = &words[1];
            *oncePerFlipLabel = 0;
            LabelAfterStore(oncePerFlip, oncePerFlipLabel, 256, 256, TileStandard4KB, StoreRowsCode, Stored, 256, 256, LargeSurfaceBytes / sizeof(std::uint32_t));
            const auto oncePerFlipOccasional = StorageTexture::OccasionalLabelStores();
            const auto oncePerFlipCompletion = StorageTexture::CompletionLabelStores();
            for (int flip = 0; flip < 2; ++flip) {
                StorageTexture::NoteFlip();
                *oncePerFlipLabel = 0;
                LabelAfterStore(oncePerFlip, oncePerFlipLabel, 256, 256, TileStandard4KB, StoreRowsAgainCode, StoredAgain, 256, 256, 0);
                Require(StorageTexture::OccasionalLabelStores() == oncePerFlipOccasional && StorageTexture::CompletionLabelStores() == oncePerFlipCompletion,
                        "label ordered flush: a single write in a new flip selected the completion readback");
            }
            AgcDriver::GuestMemory::FlushGpuWrites(AddressOf(oncePerFlip.Texels()), LargeSurfaceBytes);
            Require(std::all_of(oncePerFlip.Texels(), oncePerFlip.Texels() + LargeSurfaceBytes / sizeof(std::uint32_t), [](std::uint32_t value) { return value == StoredAgain; }),
                    "label ordered flush: explicit flush did not publish the image written once per flip");
            AgcDriverShutdown_nid_postfix();
            std::puts("label ordered partial-edge flush test passed");
            return 0;
        }
        static_cast<void>(StorageTexture::TakeOrderedSkipCounts());
        constexpr int Runs = 8;
        for (int run = 0; run < Runs; ++run) {
            Surface surface;
            auto* label = &words[0];
            *label = 0;
            LabelAfterStore(surface, label);
        }
        const auto labelCounts = StorageTexture::TakeOrderedSkipCounts();
        if (mode == Mode::Enabled) Require(labelCounts.flushes != 0, "label ordered flush: no label store took the GPU-ordered flush over the host import");
        else Require(labelCounts.flushes == 0, "label ordered flush: a label store skipped its writer wait with the ordered flush off or no host import");
        GuestAllocations::Mutation().Add(Output.data(), sizeof(Output), true, true, true);
        struct UnregisterOutput {
            ~UnregisterOutput() { GuestAllocations::Mutation().Remove(Output.data()); }
        } unregisterOutput;
        if (mode == Mode::RepeatedStore) {
            {
                Surface surface;
                RepeatStoreUnderView(surface);
            }
            AgcDriverShutdown_nid_postfix();
            std::puts("repeated store tests passed");
            return 0;
        }
        const int refreshRuns = mode == Mode::Enabled ? 64 : 2;
        StorageTexture::OrderedSkipCounts refreshCounts{};
        {
            Surface surface;
            for (int run = 0; run < refreshRuns; ++run) {
                std::fill(surface.Texels(), surface.Texels() + SurfaceBytes / 4u, Untouched);
                RefreshAfterStore(surface, mode);
                const auto counts = StorageTexture::TakeOrderedSkipCounts();
                refreshCounts.refreshes += counts.refreshes;
                if (refreshCounts.refreshes != 0) break;
            }
        }
        if (mode == Mode::Enabled) Require(refreshCounts.refreshes != 0, "label ordered flush: no storage refresh took the GPU-ordered flush over the pending image");
        else Require(refreshCounts.refreshes == 0, "label ordered flush: a storage refresh skipped its writer wait with the ordered refresh off or no host import");
        AgcDriverShutdown_nid_postfix();
        std::puts("label ordered flush tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
