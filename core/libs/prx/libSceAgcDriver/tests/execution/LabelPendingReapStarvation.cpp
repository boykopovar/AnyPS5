#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#ifndef _WIN32
#include <sys/mman.h>
#endif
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
#include <functional>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static void UseDevice(std::shared_ptr<VulkanDevice> device) { Driver::Get().device = std::move(device); }
};

}

namespace {

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t ScratchOffset = 8192;
constexpr std::uint32_t LabelValue = 7;

struct Slot {
    alignas(256) volatile std::uint32_t label = 0;
    alignas(256) volatile std::uint32_t done = 0;
    alignas(256) volatile std::uint32_t parkedLabel = 0;
};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "pending reap starvation: cannot allocate the guest block");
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

    Slot& Data() { return *reinterpret_cast<Slot*>(block); }
    std::uint64_t Address() const { return reinterpret_cast<std::uint64_t>(block); }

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

bool WaitUntil(const std::function<bool()>& predicate, std::chrono::seconds limit) {
    const auto start = std::chrono::steady_clock::now();
    while (!predicate()) {
        if (std::chrono::steady_clock::now() - start > limit) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return true;
}

}

int main() {
    try {
        const bool deliveryReap = std::getenv("APS5_WAIT_DELIVERY_REAP") != nullptr;
        std::shared_ptr<AgcDriver::VulkanDevice> device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        AgcDriver::DriverDetail::DriverTestAccess::UseDevice(device);
        GuestBlock block;
        auto& slot = block.Data();
        slot.label = 0;
        slot.done = 0;
        slot.parkedLabel = 0;
        bool delivered = false;
        try {
            {
                std::vector<std::uint32_t> words;
                WaitEqual(words, &slot.label, LabelValue);
                WriteData(words, &slot.done, 1);
                Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
                Require(sceAgcDriverSubmitAcb(0x21, &packet) == 0, "the waiting submission failed");
            }
            Require(WaitUntil([] { return AgcDriver::Graphics::Recorder::ParkSleeps() >= 1; }, std::chrono::seconds(10)), "the waiter never reached its park sleep");
            {
                std::vector<std::uint32_t> words;
                WaitEqual(words, &slot.parkedLabel, 0x63);
                Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
                Require(sceAgcDriverSubmitAcb(0x20, &packet) == 0, "the parking submission failed");
            }
            const std::array<std::uint32_t, 4> zero{};
            {
                std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
                Require(device->FillBuffer(block.Address() + ScratchOffset, 256, zero), "the scratch fill was not recorded");
                Slot* const stored = &slot;
                Require(device->AfterRecordedWork([stored] { *reinterpret_cast<volatile std::uint32_t*>(&stored->label) = LabelValue; }, false), "the completion was not held behind the open batch");
                Require(AgcDriver::Graphics::Recorder::PendingCompletionLabels() >= 1, "the pending completion was not counted");
                device->SubmitRecorded(false);
            }
            if (!deliveryReap) {
                Require(!WaitUntil([&slot] { return slot.done != 0; }, std::chrono::seconds(2)), "the starved waiter delivered its label without a reap escape");
                {
                    std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
                    device->ReapRecorded();
                }
            }
            delivered = WaitUntil([&slot] { return slot.done != 0; }, std::chrono::seconds(20));
        } catch (...) {
            slot.parkedLabel = 0x63;
            try {
                AgcDriverWaitIdle_nid_postfix();
            } catch (...) {
            }
            try {
                AgcDriverShutdown_nid_postfix();
            } catch (...) {
            }
            throw;
        }
        slot.parkedLabel = 0x63;
        AgcDriverWaitIdle_nid_postfix();
        AgcDriverShutdown_nid_postfix();
        Require(delivered, "the waiter never woke after the pending completion became reapable");
        Require(slot.label == LabelValue, "the label did not reach memory");
        std::cout << (deliveryReap ? "pending reap starvation delivered with the escape on\n" : "pending reap starvation reproduced; a manual reap delivered it\n");
        return 0;
    } catch (...) {
        std::cerr << "pending reap starvation test failed\n";
        try {
            AgcDriverWaitIdle_nid_postfix();
        } catch (...) {
        }
        try {
            AgcDriverShutdown_nid_postfix();
        } catch (...) {
        }
        return 1;
    }
}