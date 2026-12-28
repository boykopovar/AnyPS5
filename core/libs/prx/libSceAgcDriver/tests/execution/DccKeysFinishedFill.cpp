#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "BatchHold.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <iostream>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace {

namespace Graphics = AgcDriver::Graphics;
using Graphics::DccKeys;
using Graphics::Require;

constexpr std::size_t BlockBytes = 0x10000;
constexpr std::size_t PartBytes = 0x4000;
constexpr std::uint32_t ClearWord = 0x40404040u;
constexpr std::uint32_t OtherWord = 0x80808080u;
constexpr std::uint32_t UncompressedWord = 0xffffffffu;

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "finished key fill: cannot allocate the guest block");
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

    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(block); }

private:
    std::uint8_t* block = nullptr;
};

bool TryFill(AgcDriver::VulkanDevice& device, std::uint64_t address, std::size_t bytes, std::uint32_t word) {
    const std::array<std::uint32_t, 4> pattern{word, word, word, word};
    return device.FillBuffer(address, bytes, pattern);
}

void Fill(AgcDriver::VulkanDevice& device, std::uint64_t address, std::size_t bytes, std::uint32_t word) { Require(TryFill(device, address, bytes, word), "finished key fill: the device refused a fill of the keys"); }

bool CanFill(AgcDriver::VulkanDevice& device, std::uint64_t address) {
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    return TryFill(device, address, PartBytes, ClearWord);
}

DccKeys Keys(std::uint64_t address) { return Graphics::CurrentDccKeys(address, PartBytes * 256); }

void Check(DccKeys keys, DccKeys expected, const std::string& what) { Require(keys == expected, what + ": the keys were read as " + Graphics::DccKeysName(keys) + ", expected " + Graphics::DccKeysName(expected)); }

void Run(AgcDriver::VulkanDevice& device, std::uint64_t keys, bool byTitle) {
    const std::string how = byTitle ? "keys that the title wrote" : "keys that a finished fill wrote";
    const auto other = keys + PartBytes;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Fill(device, keys, 2 * PartBytes, ClearWord);
        Graphics::NoteKeysFillOnGpu(keys, 2 * PartBytes, DccKeys::Clear0001);
        Check(Keys(keys), DccKeys::Clear0001, "one part of a clear that is not finished");
        Check(Keys(other), DccKeys::Clear0001, "the other part of a clear that is not finished");
        if (!byTitle) Fill(device, keys, PartBytes, UncompressedWord);
    }
    device.WaitIdle();
    if (byTitle) std::memset(reinterpret_cast<void*>(keys), 0xff, PartBytes);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Fill(device, other, PartBytes, OtherWord);
        Require(Graphics::Recorder::Active()->PendingWriteOverlaps(other, PartBytes), how + ": the last fill is not recorded any more");
    }
    Check(Graphics::ReadDccKeys(keys, PartBytes * 256), DccKeys::Uncompressed, how + " after the clear, read without the device lock while the other part is filled");
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Check(Keys(keys), DccKeys::Uncompressed, how + " after the clear, read while the other part is filled");
    Check(Keys(other), DccKeys::Clear1110, how + ": the part that is filled");
}

void Finish(std::uint64_t keys, bool submitted = false) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    for (bool settled = false; !settled; std::this_thread::yield()) {
        Require(std::chrono::steady_clock::now() < deadline, "finished key fill: the device never finished");
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        if (!submitted) Graphics::Recorder::Active()->Submit();
        submitted = true;
        settled = Graphics::Recorder::Active()->PendingWriteSettled(keys, PartBytes);
    }
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Require(Graphics::Recorder::Active()->FinishedWriteOverlaps(keys, PartBytes), "finished key fill: the recorder took the fill from its list at once");
}

void RunListed(AgcDriver::VulkanDevice& device, std::uint64_t keys, bool noted, bool written) {
    const std::string how = std::string(noted ? "a finished clear" : "a finished fill") + (written ? " that the title wrote over" : "");
    const auto expected = written ? DccKeys::Uncompressed : DccKeys::Clear0001;
    const auto refill = [&] {
        device.WaitIdle();
        std::memset(reinterpret_cast<void*>(keys), 0, PartBytes);
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            Fill(device, keys, PartBytes, ClearWord);
            if (noted) Graphics::NoteKeysFillOnGpu(keys, PartBytes, DccKeys::Clear0001);
        }
        Finish(keys);
        if (written) std::memset(reinterpret_cast<void*>(keys), 0xff, PartBytes);
    };
    refill();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Check(Keys(keys), expected, how);
    }
    refill();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto landed = Graphics::LandedDccKeys(keys, PartBytes * 256, PartBytes);
        if (landed != DccKeys::Unreadable) Check(landed, expected, how + ", without a wait");
    }
    refill();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto byte = Graphics::CurrentUniformMetadataByte(keys, PartBytes);
    Require(byte == std::optional<std::uint8_t>(written ? 0xff : 0x40), how + ": its byte was read as " + (byte ? std::to_string(*byte) : "several values"));
}

void RunBeside(AgcDriver::VulkanDevice& device, std::uint64_t keys) {
    const std::string how = "a finished fill that the title wrote over, beside a fill that is not finished";
    const auto other = keys + PartBytes;
    device.WaitIdle();
    BatchHold hold(Graphics::Recorder::Active()->Device());
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Fill(device, keys, 2 * PartBytes, ClearWord);
        hold.Arm(*Graphics::Recorder::Active());
        Graphics::Recorder::Active()->Submit();
        Fill(device, other, PartBytes, OtherWord);
    }
    Require(hold.Release() == VK_SUCCESS, how + ": cannot release the first fill");
    Finish(keys, true);
    std::memset(reinterpret_cast<void*>(keys), 0x80, PartBytes);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Check(Graphics::CurrentDccKeys(keys, 2 * PartBytes * 256), DccKeys::Clear1110, how);
    Require(Graphics::Recorder::Active()->OpenWriteOverlaps(other, PartBytes), how + ": the read waited for the fill that is not finished");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const GuestBlock block;
        if (!CanFill(*device, block.Address())) {
            std::puts("skipped, the device does not import guest memory");
            return VulkanTestSkipped;
        }
        for (const bool byTitle : {true, false}) Run(*device, block.Address(), byTitle);
        for (int kind = 0; kind < 4; ++kind) RunListed(*device, block.Address(), (kind & 1) != 0, (kind & 2) != 0);
        RunBeside(*device, block.Address());
        device->WaitIdle();
        std::puts("finished key fill tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
