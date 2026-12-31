#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static void UseDevice(std::shared_ptr<VulkanDevice> device) { Driver::Get().device = std::move(device); }
    static void Stop() { Driver::Get().stop(); }
    static std::chrono::microseconds LabelIdleDeadline() { return Driver::labelIdleFallbackDeadline(); }
    static std::uint64_t AwaitedAddress(std::uint32_t queue) {
        const auto index = queue == 0 ? 0 : queue - 0x20 + 1;
        return Driver::Get().awaitedSlots[index].address.load(std::memory_order_acquire);
    }
};

}

namespace {

using AgcDriver::DriverDetail::DriverTestAccess;
using AgcDriver::Graphics::Recorder;
using AgcDriver::Graphics::Require;

constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t LabelOffset = 512;
constexpr std::uint32_t LabelValue = 0x13579bdfu;
constexpr std::chrono::seconds WaitLimit{10};
constexpr std::chrono::milliseconds PromptLimit{400};

struct Slot {
    alignas(256) volatile std::uint32_t flag = 0;
    alignas(256) volatile std::uint32_t done = 0;
};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "wait label poll: cannot allocate the guest block");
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
    Slot& Data() { return *reinterpret_cast<Slot*>(block); }
    volatile std::uint32_t* LabelField() { return reinterpret_cast<volatile std::uint32_t*>(block + LabelOffset); }
    std::uint32_t Label() const {
        std::uint32_t value = 0;
        std::memcpy(&value, block + LabelOffset, sizeof(value));
        return value;
    }
    void SetLabel(std::uint32_t value) {
        std::memcpy(block + LabelOffset, &value, sizeof(value));
    }

private:
    std::uint8_t* block = nullptr;
};

std::uint32_t Low(const volatile void* pointer) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

std::uint32_t High(const volatile void* pointer) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)) >> 32u);
}

void WriteData(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0033700u, 0x00100200u, Low(target), High(target), value});
}

void WaitEqual(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0053c00u, 0x13u, Low(target), High(target), value, 0xffffffffu, 0x19u});
}

void OpenBatchWithPendingLabel(AgcDriver::VulkanDevice& device, const GuestBlock& block, bool withCompletion = false) {
    const std::array<std::uint32_t, 4> zero{};
    Require(device.FillBuffer(block.Address(), BlockBytes, zero), "wait label poll: the device must import the test block");
    device.WaitIdle();
    Require(device.FillBuffer(block.Address() + BlockBytes - 16, 16, zero), "wait label poll: the fill was not recorded");
    auto* recorder = Recorder::Active();
    Require(recorder != nullptr && recorder->OpenBatchSerial() != 0, "wait label poll: no batch is open");
    Require(!device.SubmittedWorkRunning(), "wait label poll: submitted work is still running");
    Require(!Recorder::PendingLabelSince().has_value(), "wait label poll: a label is pending before the test made one");
    const std::array<std::byte, 4> bytes{std::byte{LabelValue & 0xffu}, std::byte{(LabelValue >> 8u) & 0xffu}, std::byte{(LabelValue >> 16u) & 0xffu}, std::byte{LabelValue >> 24u}};
    {
        std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
        const int reason = device.WriteLabelOnGpu(block.Address() + LabelOffset, bytes, 4, 1, 0);
        Require(reason == 0, "wait label poll: the label was not recorded on the GPU (reason " + std::to_string(reason) + ")");
        if (withCompletion) {
            recorder->OnComplete([] {});
            Require(recorder->OpenCompletionPending(), "wait label poll: the completion was not attached to the open batch");
        }
    }
    Require(Recorder::PendingLabelSince().has_value(), "wait label poll: the label has no deadline");
    Require(device.OpenWriteOverlaps(block.Address() + LabelOffset, 4), "wait label poll: the open batch does not write the label");
    Require(device.OpenCompletionPending() == withCompletion, "wait label poll: the open completion state does not match the test");
}

void WaitParked(std::uint64_t address) {
    const auto start = std::chrono::steady_clock::now();
    while (DriverTestAccess::AwaitedAddress(0x20) != address) {
        Require(std::chrono::steady_clock::now() - start < WaitLimit, "wait label poll: the guest wait did not start");
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
}

void SubmitWait(Slot& slot, std::uint32_t done) {
    slot.flag = 0;
    slot.done = 0;
    std::vector<std::uint32_t> words;
    WaitEqual(words, &slot.flag, 1);
    WriteData(words, &slot.done, done);
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(0x20, &packet) == 0, "wait label poll: the compute submit failed");
    WaitParked(reinterpret_cast<std::uint64_t>(&slot.flag));
}

void SubmitLabelWait(Slot& slot, GuestBlock& block, std::uint32_t done) {
    slot.done = 0;
    block.SetLabel(0);
    std::vector<std::uint32_t> words;
    WaitEqual(words, block.LabelField(), LabelValue);
    WriteData(words, &slot.done, done);
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitAcb(0x20, &packet) == 0, "wait label poll: the compute submit failed");
}

void ReleaseWait(AgcDriver::VulkanDevice& device, Slot& slot, std::uint32_t done) {
    slot.flag = 1;
    const auto start = std::chrono::steady_clock::now();
    while (slot.done != done) {
        Require(std::chrono::steady_clock::now() - start < WaitLimit, "wait label poll: the guest wait did not finish");
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    {
        std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
        device.SubmitRecorded(false);
    }
    device.WaitIdle();
}

bool WaitDone(Slot& slot, std::uint32_t done, std::chrono::steady_clock::duration limit) {
    const auto start = std::chrono::steady_clock::now();
    while (slot.done != done) {
        if (std::chrono::steady_clock::now() - start >= limit) return false;
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    return true;
}

int Run() {
    std::shared_ptr<AgcDriver::VulkanDevice> device = OpenVulkanTestDevice();
    if (device == nullptr) return VulkanTestSkipped;
    DriverTestAccess::UseDevice(device);
    {
        GuestBlock block;
        auto& slot = block.Data();
        {
            OpenBatchWithPendingLabel(*device, block);
            const auto epoch = device->SubmittedEpoch();
            SubmitWait(slot, 1);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            Require(device->SubmittedEpoch() == epoch && Recorder::PendingLabelSince().has_value(), "wait label poll: a waiter on an unrelated range submitted the open batch at the waiter deadline");
            ReleaseWait(*device, slot, 1);
            Require(block.Label() == LabelValue, "wait label poll: the pending label did not land");
        }
        {
            OpenBatchWithPendingLabel(*device, block);
            const auto pendingSince = Recorder::PendingLabelSince();
            Require(pendingSince.has_value(), "wait label poll: the unrelated label has no pending timestamp");
            auto* recorder = Recorder::Active();
            Require(recorder != nullptr, "wait label poll: no active recorder");
            const auto epoch = device->SubmittedEpoch();
            SubmitWait(slot, 2);
            const auto start = std::chrono::steady_clock::now();
            while (device->SubmittedEpoch() == epoch && std::chrono::steady_clock::now() - start < WaitLimit) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            Require(device->SubmittedEpoch() != epoch && !Recorder::PendingLabelSince().has_value(), "wait label poll: a parked waiter did not submit an unrelated pending label past the idle deadline");
            std::chrono::steady_clock::time_point submittedAt;
            Require(recorder->NewestSubmitted(&submittedAt) != 0u && submittedAt - *pendingSince >= DriverTestAccess::LabelIdleDeadline(), "wait label poll: a parked waiter submitted an unrelated pending label before the idle deadline");
            ReleaseWait(*device, slot, 2);
        }
        {
            OpenBatchWithPendingLabel(*device, block);
            SubmitLabelWait(slot, block, 3);
            if (!WaitDone(slot, 3, PromptLimit)) {
                block.SetLabel(LabelValue);
                WaitDone(slot, 3, WaitLimit);
                AgcDriverWaitIdle_nid_postfix();
                Require(false, "wait label poll: a waiter on a pending label waited for the idle deadline instead of the overlap deadline");
            }
            Require(block.Label() == LabelValue, "wait label poll: the overlapped label did not land");
            AgcDriverWaitIdle_nid_postfix();
        }
        {
            OpenBatchWithPendingLabel(*device, block, true);
            const auto epoch = device->SubmittedEpoch();
            SubmitWait(slot, 4);
            const auto start = std::chrono::steady_clock::now();
            while (device->SubmittedEpoch() == epoch && std::chrono::steady_clock::now() - start < PromptLimit) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            if (device->SubmittedEpoch() == epoch) {
                slot.flag = 1;
                WaitDone(slot, 4, WaitLimit);
                AgcDriverWaitIdle_nid_postfix();
                Require(false, "wait label poll: an open batch with a completion callback did not submit at the waiter deadline");
            }
            ReleaseWait(*device, slot, 4);
        }
        device->WaitIdle();
    }
    device.reset();
    DriverTestAccess::Stop();
    std::cout << "wait label poll test passed\n";
    return 0;
}

}

int main() {
    try {
        return Run();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try {
            DriverTestAccess::Stop();
        } catch (...) {
        }
        return 1;
    }
}
