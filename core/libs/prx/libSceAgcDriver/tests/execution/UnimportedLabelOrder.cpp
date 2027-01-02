#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/SynchronizationStatistics.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#include <SDL_loadso.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t ReleaseMemHeader = 0xc0064900u;

class GuestBlock {
public:
    explicit GuestBlock(bool isolated = false) {
        const std::size_t reserved = isolated ? 3 * BlockBytes : BlockBytes;
#ifdef _WIN32
        allocation = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, reserved, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        allocation = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, reserved));
#endif
        Require(allocation != nullptr, "unimported label order: cannot allocate the guest block");
        block = isolated ? allocation + BlockBytes : allocation;
        std::memset(block, 0, BlockBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(allocation, 0, MEM_RELEASE);
#else
        std::free(allocation);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    volatile std::uint32_t* Words() { return reinterpret_cast<volatile std::uint32_t*>(block); }

    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block)); }

private:
    std::uint8_t* allocation = nullptr;
    std::uint8_t* block = nullptr;
};

class SplitBlock {
public:
    SplitBlock() {
        constexpr std::size_t reserved = 4 * BlockBytes;
#ifdef _WIN32
        allocation = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, reserved, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        allocation = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, reserved));
#endif
        Require(allocation != nullptr, "unimported label order: cannot allocate the split guest block");
        block = allocation + BlockBytes;
        std::memset(block, 0, 2 * BlockBytes);
        GuestAllocations::Mutation().Add(block, 2 * BlockBytes, true, true, true);
        for (std::size_t half = 0; half < 2; ++half) GuestAllocations::Mutation().Protect(block + half * BlockBytes, BlockBytes, true, true, true, [] {});
    }

    ~SplitBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(allocation, 0, MEM_RELEASE);
#else
        std::free(allocation);
#endif
    }

    SplitBlock(const SplitBlock&) = delete;
    SplitBlock& operator=(const SplitBlock&) = delete;

    volatile std::uint32_t* Words() { return reinterpret_cast<volatile std::uint32_t*>(block); }

    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block)); }

private:
    std::uint8_t* allocation = nullptr;
    std::uint8_t* block = nullptr;
};

class SubmitGate {
public:
    explicit SubmitGate(AgcDriver::VulkanDevice& device) : device(device) {
#ifdef _WIN32
        library.reset(SDL_LoadObject("vulkan-1.dll"));
#elif defined(__APPLE__)
        library.reset(SDL_LoadObject("libvulkan.1.dylib"));
#else
        library.reset(SDL_LoadObject("libvulkan.so.1"));
#endif
        Require(library != nullptr, "unimported label order: cannot load Vulkan for the submit gate");
        const auto resolve = reinterpret_cast<PFN_vkGetDeviceProcAddr>(SDL_LoadFunction(library.get(), "vkGetDeviceProcAddr"));
        Require(resolve != nullptr, "unimported label order: cannot resolve vkGetDeviceProcAddr");
        const auto createSemaphore = reinterpret_cast<PFN_vkCreateSemaphore>(resolve(device.Device(), "vkCreateSemaphore"));
        destroySemaphore = reinterpret_cast<PFN_vkDestroySemaphore>(resolve(device.Device(), "vkDestroySemaphore"));
        signalSemaphore = reinterpret_cast<PFN_vkSignalSemaphore>(resolve(device.Device(), "vkSignalSemaphoreKHR"));
        if (signalSemaphore == nullptr) signalSemaphore = reinterpret_cast<PFN_vkSignalSemaphore>(resolve(device.Device(), "vkSignalSemaphore"));
        Require(createSemaphore != nullptr && destroySemaphore != nullptr && signalSemaphore != nullptr, "unimported label order: cannot resolve the timeline semaphore functions");
        VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &type};
        Require(createSemaphore(device.Device(), &info, nullptr, &semaphore) == VK_SUCCESS, "unimported label order: cannot create the submit gate");
    }

    ~SubmitGate() {
        if (watchdog.joinable()) {
            watchdog.request_stop();
            watchdog.join();
        }
        Release();
        try {
            device.WaitIdle();
        } catch (...) {
        }
        destroySemaphore(device.Device(), semaphore, nullptr);
    }

    SubmitGate(const SubmitGate&) = delete;
    SubmitGate& operator=(const SubmitGate&) = delete;

    VkSemaphore Semaphore() const { return semaphore; }

    void ReleaseAfter(std::chrono::seconds timeout) {
        watchdog = std::jthread([this, timeout](std::stop_token stop) {
            const auto deadline = std::chrono::steady_clock::now() + timeout;
            while (!stop.stop_requested() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            if (!stop.stop_requested()) expired = true;
            Release();
        });
    }

    bool Expired() const { return expired; }

    void Release() {
        if (released.exchange(true)) return;
        VkSemaphoreSignalInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO};
        info.semaphore = semaphore;
        info.value = 1;
        signalResult = signalSemaphore(device.Device(), &info);
    }

    bool Released() const { return signalResult == VK_SUCCESS; }

private:
    AgcDriver::VulkanDevice& device;
    std::unique_ptr<void, decltype(&SDL_UnloadObject)> library{nullptr, &SDL_UnloadObject};
    PFN_vkDestroySemaphore destroySemaphore = nullptr;
    PFN_vkSignalSemaphore signalSemaphore = nullptr;
    VkSemaphore semaphore = VK_NULL_HANDLE;
    std::jthread watchdog;
    std::atomic<bool> released{false};
    std::atomic<bool> expired{false};
    VkResult signalResult = VK_NOT_READY;
};

alignas(64) volatile std::uint32_t commandMemory[16] = {};

std::uint64_t AddressOf(volatile const std::uint32_t* word) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(word));
}

int StoreLabel(AgcDriver::VulkanDevice& device, std::uint64_t address, std::uint32_t value, std::uint64_t stamp) {
    const auto bytes = std::as_bytes(std::span(&value, 1));
    const int reason = device.WriteLabelOnGpu(address, bytes, 4, stamp, 0);
    if ((reason >= 1 && reason <= 4) || reason == 7) {
        if (reason != 1 && reason != 7) device.WaitIdle();
        AgcDriver::GuestMemory::Write(address, bytes, 4);
    }
    if (reason == 7) {
        device.ReapAfterEarlyLabel(0);
    }
    return reason;
}

int RunWithoutHostImport(AgcDriver::VulkanDevice& device, GuestBlock& block) {
    auto* recorder = AgcDriver::Graphics::Recorder::Active();
    Require(recorder != nullptr, "the case without host imports has no recorder");
    const std::uint32_t value = 0x0e1du;
    const auto bytes = std::as_bytes(std::span(&value, 1));
    const auto untrackedAddress = AddressOf(&commandMemory[12]);
    recorder->Keep(std::make_shared<int>(0));
    const auto submissions = recorder->Submissions();
    const int untracked = device.WriteLabelOnGpu(untrackedAddress, bytes, 4, 96, 0, false);
    Require(untracked == 3, "a label outside guest allocations did not fall back to the device wait without host imports (reason " + std::to_string(untracked) + ")");
    Require(recorder->Recording() && recorder->Submissions() == submissions, "a label outside guest allocations submitted the recorder without host imports");
    device.WaitIdle();
    AgcDriver::GuestMemory::Write(untrackedAddress, bytes, 4);
    recorder->Keep(std::make_shared<int>(0));
    const auto beforeTracked = recorder->Submissions();
    const int tracked = device.WriteLabelOnGpu(block.Address() + 128, bytes, 4, 97, 0, false);
    Require(tracked == 7, "a label of a guest allocation did not take the early path without host imports (reason " + std::to_string(tracked) + ")");
    Require(!recorder->Recording() && recorder->Submissions() == beforeTracked + 1, "the early label without host imports did not return after submission");
    AgcDriver::GuestMemory::Write(block.Address() + 128, bytes, 4);
    device.ReapAfterEarlyLabel(0);
    device.WaitIdle();
    Require(commandMemory[12] == value && block.Words()[32] == value, "a label of the case without host imports did not land");
    std::puts("unimported label order tests without host imports passed");
    return 0;
}

}

int main() {
#ifdef _WIN32
    _putenv_s("APS5_NO_REPEATED_LABEL_IMPORTS", "1");
#else
    setenv("APS5_NO_REPEATED_LABEL_IMPORTS", "1", 1);
#endif
    try {
        GuestBlock labels;
        GuestBlock temporary(true);
        GuestBlock compute(true);
        GuestBlock held(true);
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        const std::array<std::uint32_t, 4> pattern{0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u};
        if (!device->FillBuffer(labels.Address() + 4096, 4096, pattern)) {
            if (std::getenv("APS5_NO_HOST_IMPORT") != nullptr) {
                return RunWithoutHostImport(*device, temporary);
            }
            std::printf("skipped, the device does not import guest memory\n");
            return VulkanTestSkipped;
        }
        {
            const auto imported = AgcDriver::Graphics::HostImportLiveBytes();
            const std::array<std::uint32_t, 2> value{0x76543210u, 0xfedcba98u};
            const auto bytes = std::as_bytes(std::span(value));
            const auto address = temporary.Address() + 4092;
            const int reason = device->WriteLabelOnGpu(address, bytes, 4, 90, 0);
            Require(reason == 7 && AgcDriver::Graphics::HostImportLiveBytes() == imported, "an eight-byte label did not select its unimported CPU path (reason " + std::to_string(reason) + ")");
            Require(labels.Words()[1024] == pattern[0], "the targeted label returned before preceding GPU work completed");
            device->WaitIdle();
            AgcDriver::GuestMemory::Write(address, bytes, 4);
            Require(labels.Words()[1024] == pattern[0], "the CPU label overtook earlier GPU work");
            Require(temporary.Words()[1023] == value[0] && temporary.Words()[1024] == value[1], "the unimported eight-byte label did not land");
            Require(temporary.Words()[1022] == 0 && temporary.Words()[1025] == 0, "the CPU label changed neighboring words");
            Require(device->FillBuffer(labels.Address() + 4096, 4096, pattern), "cannot record work after the unimported label");
        }
        StoreLabel(*device, AddressOf(&commandMemory[8]), 1, 1);
        StoreLabel(*device, labels.Address() + 4, 2, 2);
        device->SubmitRecorded(true);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (labels.Words()[1] != 2) {
            Require(std::chrono::steady_clock::now() < deadline, "unimported label order: the later label never landed");
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
        const std::uint32_t seen = commandMemory[8];
        commandMemory[8] = ReleaseMemHeader;
        device->WaitIdle();
        const std::uint32_t reused = commandMemory[8];
        std::array<char, 256> message{};
        std::snprintf(message.data(), message.size(), "unimported label order: the label held 0x%08x when a later label had landed, and the guest's reused word holds 0x%08x instead of 0x%08x", seen, reused, ReleaseMemHeader);
        Require(seen == 1 && reused == ReleaseMemHeader, message.data());
        {
            using namespace AgcDriver::DriverDetail;
            const auto synced = syncedUnimportedLabels.load();
            const auto idle = labelFallbacks[1].load();
            const auto notImported = labelFallbacks[3].load();
            countLabelOutcome(7);
            Require(syncedUnimportedLabels.load() == synced + 1 && labelFallbacks[1].load() == idle && labelFallbacks[3].load() == notImported, "an unimported label after a recorder sync was not counted on its own");
        }
        {
            auto* recorder = AgcDriver::Graphics::Recorder::Active();
            Require(recorder != nullptr, "the early label case has no recorder");
            device->WaitIdle();
            recorder->Keep(std::make_shared<int>(0));
            const auto submissions = recorder->Submissions();
            const std::uint32_t early = 0xea51u;
            const auto bytes = std::as_bytes(std::span(&early, 1));
            const int earlyPath = device->WriteLabelOnGpu(temporary.Address() + 256, bytes, 4, 93, 0, false);
            Require(earlyPath == 7, "a label after work that leaves guest memory alone did not take the unimported path (path " + std::to_string(earlyPath) + ")");
            Require(!recorder->Recording() && recorder->Submissions() == submissions + 1 && !recorder->Idle(), "the early label did not return after submission with its batch in flight");
            AgcDriver::GuestMemory::Write(temporary.Address() + 256, bytes, 4);
            const auto reapDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (recorder->SubmittedWorkRunning() && std::chrono::steady_clock::now() < reapDeadline) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            Require(!recorder->SubmittedWorkRunning(), "the early label's batch did not finish");
            device->ReapAfterEarlyLabel(0x20);
            Require(!recorder->Idle(), "a compute-queue label group reaped the batch of a graphics-queue early label");
            device->ReapAfterEarlyLabel(0);
            const bool reapEnabled = std::getenv("APS5_NO_OPPORTUNISTIC_REAP") == nullptr;
            Require(recorder->Idle() == reapEnabled, "the early label's batch did not follow the opportunistic reap setting");
            Require(recorder->Submissions() == submissions + 1, "the early label's batch was submitted twice");
            Require(temporary.Words()[64] == early, "the early unimported label did not land");
            recorder->Keep(std::make_shared<int>(0));
            recorder->NotePendingRead(temporary.Address() + 512, 64, AgcDriver::Graphics::Recorder::ReadKind::DispatchElement);
            const std::uint32_t late = 0x1a7eu;
            Require(StoreLabel(*device, temporary.Address() + 260, late, 94) == 7 && recorder->Idle(), "a label after work reading guest memory in place did not wait for it");
            Require(temporary.Words()[65] == late, "the waiting unimported label did not land");

            recorder->Keep(std::make_shared<int>(0));
            const auto beforeFailure = recorder->Submissions();
            AgcDriver::Graphics::Recorder::FailNextSubmitsForTest(1);
            std::string failure;
            try {
                StoreLabel(*device, temporary.Address() + 264, 0xfa11u, 95);
            } catch (const std::runtime_error& error) {
                failure = error.what();
            }
            AgcDriver::Graphics::Recorder::FailNextSubmitsForTest(0);
            Require(failure == "vkQueueSubmit recorder: injected failure", "the early label case did not reach the injected submit failure");
            Require(recorder->Submissions() == beforeFailure && recorder->Idle(), "the failed early label batch remained recorded");
            Require(temporary.Words()[66] == 0, "an early label was published for a failed submission");

            recorder->Keep(std::make_shared<int>(0));
            const std::uint32_t dropped = 0xd809u;
            const auto droppedBytes = std::as_bytes(std::span(&dropped, 1));
            Require(device->WriteLabelOnGpu(temporary.Address() + 268, droppedBytes, 4, 98, 0, false) == 7, "a label before a dropped reap did not take the early path");
            AgcDriver::GuestMemory::Write(temporary.Address() + 268, droppedBytes, 4);
            const auto droppedDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (recorder->SubmittedWorkRunning() && std::chrono::steady_clock::now() < droppedDeadline) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            Require(!recorder->SubmittedWorkRunning(), "the batch before a dropped reap did not finish");
            device->DropEarlyLabelReap();
            device->ReapAfterEarlyLabel(0);
            Require(!recorder->Idle(), "an early-label reap dropped by a failed label group still ran at the next graphics-queue label");
            device->WaitIdle();
            Require(temporary.Words()[67] == dropped, "the label before a dropped reap did not land");
        }
        {
            Require(device->FillBuffer(labels.Address() + 4096, 4096, pattern), "cannot record work before the compute-queue label");
            auto* recorder = AgcDriver::Graphics::Recorder::Active();
            Require(recorder != nullptr && !recorder->Idle(), "the compute-queue case has no recorded work before its label");
            const auto imported = AgcDriver::Graphics::HostImportLiveBytes();
            const auto submissions = recorder->Submissions();
            const std::uint32_t value = 0x600dc0deu;
            const int reason = device->WriteLabelOnGpu(compute.Address() + 64, std::as_bytes(std::span(&value, 1)), 4, 91, 0x20);
            Require(reason == 0 && recorder->Submissions() == submissions, "a compute-queue label synced the recorder instead of importing its memory (reason " + std::to_string(reason) + ")");
            Require(AgcDriver::Graphics::HostImportLiveBytes() > imported, "the compute-queue label was recorded without importing its memory");
            device->WaitIdle();
            Require(compute.Words()[16] == value, "the compute-queue label did not land");
        }
        if (auto* recorder = AgcDriver::Graphics::Recorder::Active(); recorder != nullptr && recorder->HasTimeline()) {
            SubmitGate gate(*device);
            recorder->HoldNextSubmit(gate.Semaphore(), 1);
            Require(device->FillBuffer(labels.Address() + 4096, 4096, pattern), "cannot record work into the held batch");
            device->SubmitRecorded(false);
            Require(recorder->SubmitHeld(), "the recorder did not report its held batch");
            gate.ReleaseAfter(std::chrono::seconds(5));
            const std::uint32_t value = 0x4e1du;
            const int reason = device->WriteLabelOnGpu(held.Address() + 64, std::as_bytes(std::span(&value, 1)), 4, 92, 0);
            Require(!gate.Expired(), "a label behind a held batch waited for the batch instead of importing its memory");
            Require(reason == 0, "a label behind a held batch was not recorded on the GPU (reason " + std::to_string(reason) + ")");
            gate.Release();
            Require(gate.Released(), "unimported label order: cannot release the submit gate");
            device->WaitIdle();
            Require(!recorder->SubmitHeld() && held.Words()[16] == value, "the label behind the held batch did not land");
        } else {
            std::puts("held-batch case skipped, the recorder has no timeline semaphore");
        }
        {
            GuestBlock settled(true);
            GuestBlock fresh(true);
            const std::uint32_t value = 0x05e771edu;
            const auto bytes = std::as_bytes(std::span(&value, 1));
            const auto label = [&](GuestBlock& block, std::uint64_t stamp) {
                Require(device->FillBuffer(labels.Address() + 4096, 4096, pattern), "cannot record work before a label of a settled mapping");
                const auto imported = AgcDriver::Graphics::HostImportLiveBytes();
                const int reason = device->WriteLabelOnGpu(block.Address() + 128, bytes, 4, stamp, 0);
                const bool grew = AgcDriver::Graphics::HostImportLiveBytes() > imported;
                if (reason == 7) AgcDriver::GuestMemory::Write(block.Address() + 128, bytes, 4);
                return std::pair{reason, grew};
            };
            const auto first = label(settled, 92);
            Require(first.first == 7 && !first.second, "the first label of a new mapping did not take its unimported CPU path (reason " + std::to_string(first.first) + ")");
            for (int flip = 0; flip < 3; ++flip) AgcDriver::Graphics::StorageTexture::NoteFlip();
            const auto later = label(settled, 93);
            Require(later.first == 0 && later.second, "a label of a mapping labelled three flips earlier synced instead of importing its memory (reason " + std::to_string(later.first) + ")");
            const auto other = label(fresh, 94);
            Require(other.first == 7 && !other.second, "the first label of another new mapping imported its memory (reason " + std::to_string(other.first) + ")");
            device->WaitIdle();
            Require(settled.Words()[32] == value && fresh.Words()[32] == value, "a label of the settled-mapping case did not land");
        }
        {
            SplitBlock pool;
            const std::uint32_t value = 0x5711u;
            const auto bytes = std::as_bytes(std::span(&value, 1));
            const auto label = [&](std::uint64_t offset, std::uint64_t stamp) {
                Require(device->FillBuffer(labels.Address() + 4096, 4096, pattern), "cannot record work before a label of a split mapping");
                const int reason = device->WriteLabelOnGpu(pool.Address() + offset, bytes, 4, stamp, 0);
                if (reason == 7) AgcDriver::GuestMemory::Write(pool.Address() + offset, bytes, 4);
                return reason;
            };
            Require(label(128, 95) == 7, "the first label of a protected range took the GPU path");
            Require(label(BlockBytes + 128, 96) == 7, "the first label of the other protected range took the GPU path");
            for (int flip = 0; flip < 3; ++flip) AgcDriver::Graphics::StorageTexture::NoteFlip();
            const auto reason = label(256, 97);
            Require(reason == 0, "a label of a protected range labelled three flips earlier synced after a label of another range of its allocation (reason " + std::to_string(reason) + ")");
            device->WaitIdle();
            Require(pool.Words()[32] == value && pool.Words()[64] == value && pool.Words()[BlockBytes / 4 + 32] == value, "a label of the split-mapping case did not land");
        }
        std::puts("unimported label order tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
