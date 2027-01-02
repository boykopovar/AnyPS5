#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <semaphore>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Width = 32;
constexpr std::uint32_t Height = 8;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Format8888Uint = 60;
constexpr std::uint32_t TexelBytes = 4;
constexpr std::uint32_t IdentitySwizzle = 0xfacu;
constexpr std::size_t BlockBytes = 0x800000;
constexpr std::size_t LabelOffset = 0x8000;
constexpr std::uint32_t LabelValue = 0x5eedf00du;
constexpr std::uint32_t TiledThreads = 8;
constexpr std::uint32_t TiledSide = 16;
constexpr std::uint32_t OccasionalSide = 256;
constexpr std::size_t OccasionalOffset = 0x100000;
constexpr std::size_t OccasionalLabelOffset = 0x8200;
constexpr std::uint32_t LargeSide = 1024;
constexpr std::size_t LargeOffset = 0x400000;
constexpr std::size_t LargeLabelOffset = 0x8300;
constexpr std::size_t ReleasePacketWords = 8;
constexpr std::uint32_t ComputeQueue = 0x30;
constexpr std::uint32_t Format32Uint = 20;
constexpr std::uint32_t TileR64KBX = 0x1b;
constexpr std::size_t TiledOffset = 0x10000;
constexpr std::size_t TiledLabelOffset = 0x8100;
constexpr std::uint32_t Untouched = 0xdeadbeefu;
constexpr std::uint32_t Written = 0x12345678u;
constexpr std::uint32_t Rewritten = 0x0badcafeu;
constexpr std::uint32_t WrittenAgain = 0x600dd00du;

alignas(256) constexpr std::array<std::uint32_t, 24> StoreCode{
    0x4a500081, 0xd5690014, 0x0201ff28, 0x9e3779b1, 0x4a2a28ff, 0x7f4a7c15, 0x4a2c28ff, 0xfe94f82a,
    0x4a2e28ff, 0x7ddf743f, 0x7e3c0300, 0x7e3e0280, 0xf0281f08, 0x0001141e, 0x7e3e0281, 0xf0281508,
    0x0001141e, 0x7e3e0282, 0xf0281a08, 0x0001141e, 0x7e3e0283, 0xf0281808, 0x0001141e, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 7> TiledStoreCode{
    0x7e040300, 0x7e060280, 0x7e0202ff, Written, 0xf0200108, 0x00020102, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 7> RewriteStoreCode{
    0x7e040300, 0x7e060280, 0x7e0202ff, Rewritten, 0xf0200108, 0x00020102, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 7> AgainStoreCode{
    0x7e040300, 0x7e060280, 0x7e0202ff, WrittenAgain, 0xf0200108, 0x00020102, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 10> LoadAndStoreCode{
    0x7e040300, 0x7e060280, 0xf0000108, 0x00000102, 0xbf8c3f70, 0x380202ff, Written, 0xf0200108, 0x00020102, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 10> LoadedDescriptorStoreCode{
    0xf40c0200, 0xfa000000, 0xbf8cc07f, 0x7e040300, 0x7e06028a, 0x7e0202ff, Written, 0xf0200108, 0x00020102, 0xbf810000,
};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "linear readback label: cannot allocate the guest block");
        std::memset(block, 0, BlockBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        std::free(block);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* Data() { return block; }

private:
    std::uint8_t* block = nullptr;
};

std::uint32_t Data(std::uint32_t tid, std::uint32_t index) {
    return (tid + 1u) * 0x9e3779b1u + index * 0x7f4a7c15u;
}

AgcDriver::Graphics::TileMipLayout Layout() {
    return AgcDriver::Graphics::ComputeMipLayout(AgcDriver::Graphics::TextureTileMode::kLinear, Format8888Uint, Width, Height, 1).front();
}

std::vector<std::uint8_t> Expected(const std::vector<std::uint8_t>& initial) {
    const auto mip = Layout();
    auto bytes = initial;
    constexpr std::array<std::uint32_t, 4> Dmasks{0xfu, 0x5u, 0xau, 0x8u};
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        for (std::uint32_t row = 0; row < Dmasks.size(); ++row) {
            std::array<std::uint32_t, 4> words{};
            std::uint32_t next = 0;
            for (std::uint32_t word = 0; word < 4u; ++word) {
                if (((Dmasks[row] >> word) & 1u) != 0u) words[word] = Data(tid, next++);
            }
            std::memcpy(bytes.data() + mip.tiledOffset + static_cast<std::uint64_t>(row) * mip.pitchBytes + static_cast<std::uint64_t>(tid) * TexelBytes, words.data(), TexelBytes);
        }
    }
    return bytes;
}

std::array<std::uint32_t, 16> UserData(const void* texels) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    std::array<std::uint32_t, 16> data{};
    data[4] = static_cast<std::uint32_t>(address >> 8u);
    data[5] = static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format8888Uint << 20u) | (((Width - 1u) & 3u) << 30u);
    data[6] = ((Width - 1u) >> 2u) | ((Height - 1u) << 14u);
    data[7] = IdentitySwizzle | (Type2D << 28u);
    return data;
}

std::array<std::uint32_t, 8> TiledDescriptor(const void* texels, std::uint32_t side = TiledSide) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32Uint << 20u) | (((side - 1u) & 3u) << 30u),
        ((side - 1u) >> 2u) | ((side - 1u) << 14u),
        IdentitySwizzle | (TileR64KBX << 20u) | (Type2D << 28u),
        0u,
        0u,
        0u,
        0u,
    };
}

std::array<std::uint32_t, 16> TiledUserData(const void* texels, std::uint32_t side = TiledSide) {
    std::array<std::uint32_t, 16> data{};
    const auto texture = TiledDescriptor(texels, side);
    std::copy(texture.begin(), texture.end(), data.begin() + 8);
    return data;
}

std::vector<std::uint32_t> Commands(std::span<const std::uint32_t> code, std::uint32_t threads, std::span<const std::uint32_t> userData, const void* label) {
    std::vector<std::uint32_t> words;
    const auto registers = [&](std::uint32_t first, std::span<const std::uint32_t> values) {
        words.push_back(0xc0007600u | (static_cast<std::uint32_t>(values.size()) << 16u));
        words.push_back(first);
        words.insert(words.end(), values.begin(), values.end());
    };
    const std::array<std::uint32_t, 3> shape{threads, 1, 1};
    registers(0x207, shape);
    const auto address = reinterpret_cast<std::uintptr_t>(code.data());
    const std::array<std::uint32_t, 2> program{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u)};
    registers(0x20c, program);
    const std::array<std::uint32_t, 1> resource{static_cast<std::uint32_t>(userData.size()) << 1u};
    registers(0x213, resource);
    registers(0x240, userData);
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, 0x41u | 0x8000u});
    const auto at = reinterpret_cast<std::uintptr_t>(label);
    words.insert(words.end(), {0xc0064900u, 0x514u, (1u << 29u) | (2u << 24u), static_cast<std::uint32_t>(at), static_cast<std::uint32_t>(at >> 32u), LabelValue, 0, 0});
    return words;
}

void SubmitAndWait(std::vector<std::uint32_t> words, std::uint32_t* label, const char* what) {
    *label = 0;
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    const auto start = std::chrono::steady_clock::now();
    while (std::atomic_ref<std::uint32_t>(*label).load(std::memory_order_acquire) != LabelValue) {
        Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(20), std::string(what) + ": the label after the dispatch never landed");
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
}

void ReadAfterLabel(std::uint8_t* block) {
    auto* texels = block;
    auto* label = reinterpret_cast<std::uint32_t*>(block + LabelOffset);
    const auto mip = Layout();
    const auto bytes = static_cast<std::size_t>(mip.tiledOffset + mip.pitchBytes * Height);
    std::vector<std::uint8_t> initial(bytes);
    for (std::size_t index = 0; index < initial.size(); ++index) initial[index] = static_cast<std::uint8_t>(0x80u + 37u * index + 11u * (index >> 4u));
    std::memcpy(texels, initial.data(), initial.size());
    const auto userData = UserData(texels);
    SubmitAndWait(Commands(StoreCode, Threads, userData, label), label, "linear readback label");
    const auto expected = Expected(initial);
    for (std::uint32_t row = 0; row < Height; ++row) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto offset = mip.tiledOffset + static_cast<std::uint64_t>(row) * mip.pitchBytes + static_cast<std::uint64_t>(x) * TexelBytes;
            std::uint32_t actual = 0;
            std::uint32_t wanted = 0;
            std::memcpy(&actual, texels + offset, TexelBytes);
            std::memcpy(&wanted, expected.data() + offset, TexelBytes);
            Require(actual == wanted, "linear readback label: texel (" + std::to_string(x) + ", " + std::to_string(row) + ") read after the label is 0x" + [&] { char text[16]; std::snprintf(text, sizeof(text), "%08x", actual); return std::string(text); }() + ", the dispatch before the label stored a different value");
        }
    }
}

void ReadTiledAfterLabel(std::uint8_t* block) {
    auto* texels = reinterpret_cast<std::uint32_t*>(block + TiledOffset);
    auto* label = reinterpret_cast<std::uint32_t*>(block + TiledLabelOffset);
    const auto bytes = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TiledDescriptor(texels))).guestBytes;
    Require(bytes <= AgcDriver::Graphics::StorageTexture::SmallStoreBytes && bytes <= BlockBytes - TiledOffset, "tiled readback label: the test image is larger than a small image");
    std::fill(texels, texels + bytes / 4u, Untouched);
    const auto userData = TiledUserData(texels);
    SubmitAndWait(Commands(TiledStoreCode, TiledThreads, userData, label), label, "tiled readback label");
    const volatile std::uint32_t* cpu = texels;
    std::uint32_t written = 0;
    for (std::size_t index = 0; index < bytes / 4u; ++index) written += cpu[index] == Written ? 1u : 0u;
    Require(written == TiledThreads, "tiled readback label: " + std::to_string(written) + " texels of a small tiled image read after the label hold the value the dispatch before it stored, expected " + std::to_string(TiledThreads));
}

std::uint32_t CountHolding(const std::uint32_t* texels, std::size_t bytes, std::uint32_t value) {
    const volatile std::uint32_t* cpu = texels;
    std::uint32_t count = 0;
    for (std::size_t index = 0; index < bytes / 4u; ++index) count += cpu[index] == value ? 1u : 0u;
    return count;
}

void ReadOccasionalAfterLabel(std::uint8_t* block) {
    using AgcDriver::Graphics::StorageTexture;
    auto* texels = reinterpret_cast<std::uint32_t*>(block + OccasionalOffset);
    auto* label = reinterpret_cast<std::uint32_t*>(block + OccasionalLabelOffset);
    const auto bytes = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TiledDescriptor(texels, OccasionalSide))).guestBytes;
    Require(bytes > StorageTexture::SmallStoreBytes && bytes <= StorageTexture::OccasionalStoreBytes && bytes <= BlockBytes - OccasionalOffset, "occasional readback label: the test image is not an occasional store's size");
    std::fill(texels, texels + bytes / 4u, Untouched);
    const auto userData = TiledUserData(texels, OccasionalSide);
    const auto stored = StorageTexture::OccasionalLabelStores();
    SubmitAndWait(Commands(TiledStoreCode, TiledThreads, userData, label), label, "occasional readback label");
    Require(CountHolding(texels, bytes, Written) == TiledThreads, "occasional readback label: the first write of an image was not stored before its label");
    Require(StorageTexture::OccasionalLabelStores() == stored + 1u, "occasional readback label: the first write of an image was not chosen for its label");
    SubmitAndWait(Commands(RewriteStoreCode, TiledThreads, userData, label), label, "occasional readback label");
    Require(StorageTexture::OccasionalLabelStores() == stored + 1u, "occasional readback label: a second write with no flip between was chosen for its label");
    StorageTexture::NoteFlip();
    SubmitAndWait(Commands(RewriteStoreCode, TiledThreads, userData, label), label, "occasional readback label");
    Require(StorageTexture::OccasionalLabelStores() == stored + 1u, "occasional readback label: an image written on consecutive flips was chosen for its label");
    for (std::uint64_t flip = 0; flip <= StorageTexture::OccasionalWriteFlips; ++flip) StorageTexture::NoteFlip();
    SubmitAndWait(Commands(AgainStoreCode, TiledThreads, userData, label), label, "occasional readback label");
    Require(CountHolding(texels, bytes, WrittenAgain) == TiledThreads, "occasional readback label: a write after a long gap was not stored before its label");
    Require(StorageTexture::OccasionalLabelStores() == stored + 2u, "occasional readback label: a write after a long gap was not chosen for its label");
}

void ReadLargeFirstAfterLabel(std::uint8_t* block) {
    using AgcDriver::Graphics::StorageTexture;
    auto* texels = reinterpret_cast<std::uint32_t*>(block + LargeOffset);
    auto* label = reinterpret_cast<std::uint32_t*>(block + LargeLabelOffset);
    const auto bytes = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TiledDescriptor(texels, LargeSide))).guestBytes;
    Require(bytes > StorageTexture::OccasionalStoreBytes && bytes <= StorageTexture::FirstStoreBytes && bytes <= BlockBytes - LargeOffset, "large readback label: the test image is not a first store's size");
    std::fill(texels, texels + bytes / 4u, Untouched);
    const auto userData = TiledUserData(texels, LargeSide);
    const auto stored = StorageTexture::OccasionalLabelStores();
    SubmitAndWait(Commands(TiledStoreCode, TiledThreads, userData, label), label, "large readback label");
    Require(CountHolding(texels, bytes, Written) == TiledThreads, "large readback label: the first write of a large image was not stored before its label");
    Require(StorageTexture::OccasionalLabelStores() == stored + 1u, "large readback label: the first write of a large image was not chosen for its label");
    for (std::uint64_t flip = 0; flip <= StorageTexture::OccasionalWriteFlips; ++flip) StorageTexture::NoteFlip();
    SubmitAndWait(Commands(RewriteStoreCode, TiledThreads, userData, label), label, "large readback label");
    Require(StorageTexture::OccasionalLabelStores() == stored + 1u, "large readback label: a later write of a large image was chosen for its label");
}

void StoreAfterHeldRead(std::uint8_t* block) {
    using AgcDriver::DriverDetail::DrawPipeline;
    using AgcDriver::Graphics::StorageTexture;
    auto* texels = reinterpret_cast<std::uint32_t*>(block + LargeOffset);
    const auto bytes = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TiledDescriptor(texels, LargeSide))).guestBytes;
    std::fill(texels, texels + bytes / 4u, Untouched);
    const auto userData = TiledUserData(texels, LargeSide);
    auto words = Commands(TiledStoreCode, TiledThreads, userData, block + LargeLabelOffset);
    words.resize(words.size() - ReleasePacketWords);
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    const auto stored = StorageTexture::OccasionalLabelStores();
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> image{{{address, address + bytes}}};
    std::binary_semaphore release{0};
    DrawPipeline::Queue0().Enqueue([&] { release.acquire(); }, {}, 0, {}, {{address, address + bytes}});
    AgcDriver::Submit(&packet, ComputeQueue);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!StorageTexture::AnyPendingOverlaps(image) && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const bool written = StorageTexture::AnyPendingOverlaps(image);
    const bool held = DrawPipeline::HeldReads(address, bytes);
    StorageTexture::StoreReadbackBeforeLabel("readback before label");
    const auto refused = StorageTexture::OccasionalLabelStores();
    release.release();
    DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Flush);
    Require(written, "held readback label: the compute queue did not write the image behind the queued read");
    Require(held, "held readback label: the queued read of the image is not held");
    Require(CountHolding(texels, bytes, Written) == 0u, "held readback label: the image was stored under a queued read of it");
    StorageTexture::StoreReadbackBeforeLabel("readback before label");
    AgcDriverWaitIdle_nid_postfix();
    Require(CountHolding(texels, bytes, Written) == TiledThreads, "held readback label: a store refused for a queued read was not made before the next label");
    Require(refused == stored && StorageTexture::OccasionalLabelStores() == stored + 1u, "held readback label: a refused store was counted as a store");
}

bool Until(const auto& ready, std::chrono::seconds limit = std::chrono::seconds(10)) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!ready() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return ready();
}

void StoreBesideHeldImage(std::uint8_t* block) {
    using AgcDriver::DriverDetail::DrawPipeline;
    using AgcDriver::Graphics::StorageTexture;
    constexpr std::uint32_t otherQueue = 0x31;
    constexpr std::uint32_t format32Float = 22;
    const auto inRow = [](std::uint32_t row) {
        auto code = TiledStoreCode;
        code[1] = 0x7e060280u + row;
        return code;
    };
    alignas(256) static const auto secondRow = inRow(5);
    alignas(256) static const auto thirdRow = inRow(9);
    auto* texels = reinterpret_cast<std::uint32_t*>(block + LargeOffset);
    const auto bytes = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TiledDescriptor(texels, LargeSide))).guestBytes;
    std::fill(texels, texels + bytes / 4u, Untouched);
    const auto older = TiledUserData(texels, LargeSide);
    auto newer = older;
    newer[9] ^= (Format32Uint ^ format32Float) << 20u;
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> image{{{address, address + bytes}}};
    auto& queue = DrawPipeline::Queue0();
    std::binary_semaphore firstRead{0};
    std::binary_semaphore secondRead{0};
    struct Release {
        std::array<std::binary_semaphore*, 2> reads;
        void Next(std::size_t read) { if (auto* held = std::exchange(reads[read], nullptr)) held->release(); }
        ~Release() {
            for (std::size_t read = 0; read < reads.size(); ++read) Next(read);
            try { DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Flush); } catch (...) {}
        }
    } release{{&firstRead, &secondRead}};
    const auto submit = [&](std::uint32_t id, std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, std::size_t labelOffset) {
        auto* label = reinterpret_cast<std::uint32_t*>(block + labelOffset);
        *label = 0;
        auto words = Commands(code, TiledThreads, userData, label);
        Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
        AgcDriver::Submit(&packet, id);
        return [label] { return std::atomic_ref<std::uint32_t>(*label).load(std::memory_order_acquire) == LabelValue; };
    };
    queue.Enqueue([&] { firstRead.acquire(); }, {}, 0, {}, {{address, address + bytes}});
    static_cast<void>(submit(ComputeQueue, TiledStoreCode, older, LargeLabelOffset));
    Require(Until([&] { return StorageTexture::AnyPendingOverlaps(image); }), "held image: the compute queue did not write the older image behind the queued read");
    const auto stored = submit(ComputeQueue, secondRow, newer, LargeLabelOffset + 0x100);
    Require(Until([&] { return queue.RetirementAwaited(); }), "held image: a dispatch that writes another image over a held one did not wait for the queued read");
    queue.Enqueue([&] { secondRead.acquire(); }, {}, 0, {}, {{address, address + bytes}});
    Require(Until(submit(otherQueue, thirdRow, older, LargeLabelOffset + 0x200)), "held image: another queue did not write the older image again during the wait");
    const auto retired = queue.Retired();
    release.Next(0);
    Require(Until([&] { return queue.Retired() > retired; }), "held image: the first queued read did not end");
    Require(Until([&] { return queue.RetirementAwaited(); }), "held image: the dispatch did not look again after its wait and passed a second queued read");
    release.Next(1);
    Require(Until(stored), "held image: the waiting dispatch did not run after the queued reads");
    queue.Drain(DrawPipeline::DrainReason::Flush);
    AgcDriverWaitIdle_nid_postfix();
    static_cast<void>(StorageTexture::FlushPending(address, bytes));
    Require(CountHolding(texels, bytes, Written) == 3u * TiledThreads, "held image: " + std::to_string(CountHolding(texels, bytes, Written)) + " of " + std::to_string(3u * TiledThreads) + " texels from two images over the same memory are stored");
}

void StoreBesideEmptySlot() {
    using AgcDriver::DriverDetail::DrawPipeline;
    constexpr std::uint32_t formatMask = 0x1ffu << 20u;
    std::array<GuestBlock, 2> blocks;
    for (const std::uint32_t format : {0u, formatMask}) {
        auto* const block = blocks[format == 0u ? 0 : 1].Data();
        auto* texels = reinterpret_cast<std::uint32_t*>(block + LargeOffset);
        const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
        const auto bytes = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TiledDescriptor(texels, LargeSide))).guestBytes;
        std::fill(texels, texels + bytes / 4u, Untouched);
        auto userData = TiledUserData(texels, LargeSide);
        const auto slot = TiledDescriptor(block);
        std::copy(slot.begin(), slot.end(), userData.begin());
        userData[1] = (userData[1] & ~formatMask) | format;
        auto* label = reinterpret_cast<std::uint32_t*>(block + LargeLabelOffset);
        *label = 0;
        auto words = Commands(LoadAndStoreCode, TiledThreads, userData, label);
        Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
        std::binary_semaphore busy{0};
        DrawPipeline::Queue0().Enqueue([&busy] { busy.acquire(); }, {});
        AgcDriver::Submit(&packet, ComputeQueue);
        const bool stored = Until([&] { return std::atomic_ref<std::uint32_t>(*label).load(std::memory_order_acquire) == LabelValue; });
        busy.release();
        DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Flush);
        Require(stored, "empty slot: a dispatch with a sampled slot of format " + std::to_string(format >> 20u) + " did not run while draws were queued");
        AgcDriverWaitIdle_nid_postfix();
        static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(address, bytes));
        Require(CountHolding(texels, bytes, Written) == TiledThreads, "empty slot: the dispatch beside a sampled slot of format " + std::to_string(format >> 20u) + " stored " + std::to_string(CountHolding(texels, bytes, Written)) + " of " + std::to_string(TiledThreads) + " texels");
    }
}

std::uint32_t* RejectedDescriptor = nullptr;
std::array<std::uint32_t, 8> FreshDescriptor{};
std::atomic<bool> RejectedUnderLock{false};

void RejectFirstBuild(bool background) {
    if (background) throw std::runtime_error("the test declines the build ahead");
    if (!AgcDriver::GuestMemory::GpuMutex().HeldByThisThread() || RejectedUnderLock.exchange(true)) return;
    std::copy(FreshDescriptor.begin(), FreshDescriptor.end(), RejectedDescriptor);
    throw std::runtime_error("the test rejects the first build at its use");
}

void RetryRejectedDispatch(std::uint8_t* block) {
    using AgcDriver::DriverDetail::DrawPipeline;
    using AgcDriver::Graphics::StorageTexture;
    using AgcDriver::GuestMemory::GpuMutex;
    constexpr std::uint32_t format32Float = 22;
    auto* texels = reinterpret_cast<std::uint32_t*>(block + LargeOffset);
    const auto older = TiledUserData(texels, LargeSide);
    const auto bytes = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TiledDescriptor(texels, LargeSide))).guestBytes;
    std::fill(texels, texels + bytes / 4u, Untouched);
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> image{{{address, address + bytes}}};
    FreshDescriptor = TiledDescriptor(texels, LargeSide);
    FreshDescriptor[1] ^= (Format32Uint ^ format32Float) << 20u;
    RejectedDescriptor = reinterpret_cast<std::uint32_t*>(block + TiledOffset);
    const auto stale = TiledDescriptor(block + OccasionalOffset, OccasionalSide);
    std::copy(stale.begin(), stale.end(), RejectedDescriptor);
    auto& queue = DrawPipeline::Queue0();
    std::binary_semaphore read{0};
    std::atomic<bool> readRan{false};
    struct Release {
        std::binary_semaphore* read;
        std::thread probe{};
        void Read() { if (auto* held = std::exchange(read, nullptr)) held->release(); }
        ~Release() {
            Read();
            if (probe.joinable()) probe.join();
            try { DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Flush); } catch (...) {}
            AgcDriver::VulkanDevice::SetComputeCreateHookForTest(nullptr);
        }
    } release{&read};
    queue.Enqueue([&] {
        read.acquire();
        readRan = Until([] { return std::unique_lock(GpuMutex(), std::try_to_lock).owns_lock(); }, std::chrono::seconds(5));
    }, {}, 0, {}, {{address, address + bytes}});
    auto olderWords = Commands(TiledStoreCode, TiledThreads, older, block + LargeLabelOffset);
    Packet olderPacket{olderWords.data(), static_cast<std::uint32_t>(olderWords.size()), 0, {}};
    AgcDriver::Submit(&olderPacket, ComputeQueue);
    Require(Until([&] { return StorageTexture::AnyPendingOverlaps(image); }), "rejected dispatch: the compute queue did not write the older image behind the queued read");

    std::atomic<bool> passed{false};
    release.probe = std::thread([&passed] {
        ShaderRecompiler::RecompileResult shader;
        shader.bindings.push_back({.kind = ShaderRecompiler::DescriptorKind::StorageImage, .role = ShaderRecompiler::DescriptorRole::GuestImages, .descriptorSet = 0, .binding = 0, .count = 1, .guestDescriptor = {FreshDescriptor.begin(), FreshDescriptor.end()}});
        const std::lock_guard outer(GpuMutex());
        std::unique_lock inner(GpuMutex());
        passed = !AgcDriver::VulkanDevice::AwaitHeldStore(shader, inner) && inner.owns_lock();
    });
    Require(Until([&] { return passed.load(); }), "rejected dispatch: a thread that holds the GPU lock twice waited for a queued read");

    static std::uint32_t gate = 1;
    const auto gateAddress = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(&gate));
    const auto descriptorAddress = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(RejectedDescriptor));
    const std::array<std::uint32_t, 2> userData{static_cast<std::uint32_t>(descriptorAddress), static_cast<std::uint32_t>(descriptorAddress >> 32u)};
    std::vector<std::uint32_t> words{0xc0053c00u, 0x13u, static_cast<std::uint32_t>(gateAddress), static_cast<std::uint32_t>(gateAddress >> 32u), 1u, 0xffffffffu, 0x19u};
    auto* label = reinterpret_cast<std::uint32_t*>(block + LargeLabelOffset + 0x100);
    *label = 0;
    const auto dispatch = Commands(LoadedDescriptorStoreCode, TiledThreads, userData, label);
    words.insert(words.end(), dispatch.begin(), dispatch.end());
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    const auto adopted = AgcDriverDispatchesAdoptedAhead_nid_postfix();
    AgcDriver::VulkanDevice::SetComputeCreateHookForTest(&RejectFirstBuild);
    AgcDriver::Submit(&packet, ComputeQueue);
    Require(Until([&] { return queue.RetirementAwaited(); }), "rejected dispatch: the second try did not wait for the queued read of the image it writes over");
    Require(RejectedUnderLock && AgcDriverDispatchesAdoptedAhead_nid_postfix() == adopted + 1u, "rejected dispatch: the dispatch was not resolved ahead and rejected under the GPU lock");
    release.Read();
    Require(Until([&] { return readRan.load(); }, std::chrono::seconds(6)), "rejected dispatch: the queued read never got the GPU lock while the second try waited for it");
    Require(Until([&] { return std::atomic_ref<std::uint32_t>(*label).load(std::memory_order_acquire) == LabelValue; }), "rejected dispatch: the second try never ended");
    queue.Drain(DrawPipeline::DrainReason::Flush);
    AgcDriverWaitIdle_nid_postfix();
    static_cast<void>(StorageTexture::FlushPending(address, bytes));
    Require(CountHolding(texels, bytes, Written) == 2u * TiledThreads, "rejected dispatch: " + std::to_string(CountHolding(texels, bytes, Written)) + " of " + std::to_string(2u * TiledThreads) + " texels from two images over the same memory arrived");
}

}

int main(int argc, char** argv) {
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        GuestBlock block;
        if (argc > 1 && std::string_view(argv[1]) == "rejected") {
            RetryRejectedDispatch(block.Data());
            AgcDriverWaitIdle_nid_postfix();
            AgcDriverShutdown_nid_postfix();
            std::puts("rejected dispatch test passed");
            return 0;
        }
        ReadAfterLabel(block.Data());
        ReadTiledAfterLabel(block.Data());
        ReadOccasionalAfterLabel(block.Data());
        ReadLargeFirstAfterLabel(block.Data());
        GuestBlock heldBlock;
        StoreAfterHeldRead(heldBlock.Data());
        StoreBesideHeldImage(heldBlock.Data());
        StoreBesideEmptySlot();
        AgcDriverWaitIdle_nid_postfix();
        AgcDriverShutdown_nid_postfix();
        std::puts("linear readback label tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
