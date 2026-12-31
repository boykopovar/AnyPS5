#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/DeferredLabels.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Packets/PacketHistory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/LabelDeadlines.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static void UseDevice(std::shared_ptr<VulkanDevice> device) { Driver::Get().device = std::move(device); }
    static void Stop() { Driver::Get().stop(); }
    static void FlushBetweenPackets() { Driver::Get().flushBetweenPackets(0, 0xc0001000u, false); }
    static std::chrono::microseconds LabelIdleDeadline() { return Driver::labelIdleDeadline(); }
    static std::chrono::microseconds LabelFlushDeadline() { return Driver::labelFlushDeadline(); }
    static void WaitMemory(std::span<const std::uint32_t> packet, std::uint32_t queue, const PacketHistory& context, std::uint64_t received, bool heldAtSubmit) {
        Driver::Get().waitMemory(packet, queue, context, received, heldAtSubmit);
    }
};

}

namespace {

using AgcDriver::DriverDetail::DriverTestAccess;
using AgcDriver::Graphics::Recorder;
using AgcDriver::Graphics::Require;
using std::chrono::microseconds;

constexpr std::size_t BlockBytes = 65536;

struct DriverTestWaiter {
    DriverTestWaiter() { AgcDriver::DriverDetail::AddActiveLabelWaiter(); }
    ~DriverTestWaiter() { AgcDriver::DriverDetail::RemoveActiveLabelWaiter(); }
    DriverTestWaiter(const DriverTestWaiter&) = delete;
    DriverTestWaiter& operator=(const DriverTestWaiter&) = delete;
};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "label deadline selection: cannot allocate the guest block");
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

void OpenBatchWithPendingLabel(AgcDriver::VulkanDevice& device, const GuestBlock& block) {
    const std::array<std::uint32_t, 4> zero{};
    Require(device.FillBuffer(block.Address(), BlockBytes, zero), "label deadline selection: the device must import the test block");
    device.WaitIdle();
    Require(device.FillBuffer(block.Address() + BlockBytes - 16, 16, zero), "label deadline selection: the fill was not recorded");
    auto* recorder = Recorder::Active();
    Require(recorder != nullptr && recorder->OpenBatchSerial() != 0, "label deadline selection: no batch is open");
    Require(!device.SubmittedWorkRunning(), "label deadline selection: submitted work is still running");
    Require(!Recorder::PendingLabelSince().has_value(), "label deadline selection: a label is pending before the test made one");
    {
        std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
        Require(device.AfterRecordedWork([] {}, false), "label deadline selection: the completion was not held behind the open batch");
    }
    Require(Recorder::PendingLabelSince().has_value(), "label deadline selection: the completion did not start the label flush deadline");
}

void RealWaitMemoryCountsWaiter(const GuestBlock& block) {
    const auto address = block.Address() + 512u;
    std::atomic_ref<std::uint32_t> gate(*reinterpret_cast<std::uint32_t*>(address));
    gate.store(0u, std::memory_order_relaxed);
    const std::array<std::uint32_t, 7> packet{0xc0053c00u, 0x13u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 1u, 0xffffffffu, 0x19u};
    const AgcDriver::DriverDetail::PacketHistory history{};
    std::exception_ptr failure;
    std::thread waiter([&] {
        try {
            DriverTestAccess::WaitMemory(packet, 0u, history, 0u, false);
        } catch (...) {
            failure = std::current_exception();
        }
    });
    const auto start = std::chrono::steady_clock::now();
    while (DriverTestAccess::LabelIdleDeadline() != DriverTestAccess::LabelFlushDeadline() && std::chrono::steady_clock::now() - start < std::chrono::seconds(5)) std::this_thread::sleep_for(std::chrono::microseconds(100));
    const bool parked = DriverTestAccess::LabelIdleDeadline() == DriverTestAccess::LabelFlushDeadline();
    gate.store(1u, std::memory_order_release);
    waiter.join();
    if (failure) std::rethrow_exception(failure);
    Require(parked, "label deadline selection: a real waitMemory wait did not select the waiter deadline");
    Require(DriverTestAccess::LabelIdleDeadline() == microseconds(100000), "label deadline selection: a finished waitMemory wait did not return to the idle deadline");
}

int Run() {
    std::shared_ptr<AgcDriver::VulkanDevice> device = OpenVulkanTestDevice();
    if (device == nullptr) return VulkanTestSkipped;
    DriverTestAccess::UseDevice(device);
    {
        GuestBlock block;
        {
            OpenBatchWithPendingLabel(*device, block);
            Require(DriverTestAccess::LabelFlushDeadline() == microseconds(100), "label deadline selection: the default waiter deadline is not 100 us");
            Require(DriverTestAccess::LabelIdleDeadline() == microseconds(100000), "label deadline selection: the idle deadline override was not selected");
            const auto epoch = device->SubmittedEpoch();
            std::this_thread::sleep_for(microseconds(1500));
            DriverTestAccess::FlushBetweenPackets();
            Require(device->SubmittedEpoch() == epoch && Recorder::PendingLabelSince().has_value(), "label deadline selection: an idle packet boundary submitted at the waiter deadline without a parked waiter");
            {
                const DriverTestWaiter waiter;
                Require(DriverTestAccess::LabelIdleDeadline() == DriverTestAccess::LabelFlushDeadline(), "label deadline selection: an active waiter did not select the waiter deadline");
                DriverTestAccess::FlushBetweenPackets();
                Require(device->SubmittedEpoch() == epoch + 1 && !Recorder::PendingLabelSince().has_value(), "label deadline selection: a packet boundary with an active waiter did not submit at the waiter deadline");
            }
        }
        {
            OpenBatchWithPendingLabel(*device, block);
            const auto epoch = device->SubmittedEpoch();
            std::this_thread::sleep_for(microseconds(105000));
            DriverTestAccess::FlushBetweenPackets();
            Require(device->SubmittedEpoch() == epoch + 1 && !Recorder::PendingLabelSince().has_value(), "label deadline selection: a packet boundary did not submit past the idle deadline");
        }
        {
            auto& deferred = AgcDriver::DriverDetail::deferredLabels();
            AgcDriver::DriverDetail::DeferredLabel label{block.Address() + 256u, sizeof(std::uint32_t), sizeof(std::uint32_t), {}};
            constexpr std::uint32_t Value = 0x12345678u;
            std::memcpy(label.bytes.data(), &Value, sizeof(Value));
            deferred.labels.push_back(label);
            deferred.since = std::chrono::steady_clock::now() - microseconds(150);
            const auto epoch = device->SubmittedEpoch();
            DriverTestAccess::FlushBetweenPackets();
            Require(device->SubmittedEpoch() == epoch, "label deadline selection: a queued label at the waiter deadline submitted without a parked waiter");
            if (device->SubmittedEpoch() == epoch) device->SubmitRecorded(false);
            device->WaitIdle();
        }
        RealWaitMemoryCountsWaiter(block);
    }
    device.reset();
    DriverTestAccess::Stop();
    std::cout << "label deadline selection test passed\n";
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
