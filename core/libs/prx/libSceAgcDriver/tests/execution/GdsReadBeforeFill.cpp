#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/SynchronizationStatistics.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/Shutdown.hpp"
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
#include <exception>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

constexpr std::uint32_t CounterBytes = 16;
constexpr std::size_t BlockBytes = 256 * 1024;
constexpr std::uint32_t CounterOffset = 0x10;
constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Results = 4;

constexpr std::array<std::uint32_t, 25> AppendProgram{
    0x34060082,
    0x7e0c02ff, 0x5eed0001u, 0x7e0e02ff, 0x5eed0002u,
    0xbefc03ff, 0x0000ffff,
    0xd8fa0010, 0x04000000,
    0xd8f60014, 0x05000000,
    0xbf800000, 0xbf800000,
    0xd8fa0018, 0x06000000,
    0xd8f6001c, 0x07000000,
    0xbf8cc07f,
    0xe0702000, 0x80000403, 0xe0702004, 0x80000503, 0xe0702008, 0x80000603,
    0xbf810000,
};

void check(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("GDS read before fill: " + what);
}

std::uint8_t* GuestBlock() {
#ifdef _WIN32
    auto* block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
    auto* block = static_cast<std::uint8_t*>(std::aligned_alloc(65536, BlockBytes));
#endif
    check(block != nullptr, "cannot allocate a guest block");
    std::memset(block, 0, BlockBytes);
    GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    return block;
}

std::uint64_t Address(const void* pointer) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

std::array<std::uint32_t, 7> FillGds(std::uint32_t value, std::uint32_t offset, std::uint32_t bytes) {
    return {0xc0055000u, (2u << 29u) | (1u << 20u), value, 0u, offset, 0u, bytes};
}

std::array<std::uint32_t, 7> CopyGdsTo(std::uint64_t destination, std::uint32_t offset, std::uint32_t bytes) {
    return {0xc0055000u, 1u << 29u, offset, 0u, static_cast<std::uint32_t>(destination), static_cast<std::uint32_t>(destination >> 32u), bytes};
}

template <std::size_t Count>
void Append(std::vector<std::uint32_t>& words, const std::array<std::uint32_t, Count>& packet) {
    words.insert(words.end(), packet.begin(), packet.end());
}

std::array<std::uint32_t, 3> SetShaderRegister(std::uint32_t offset, std::uint32_t value) {
    return {0xc0017600u, offset, value};
}

void Submit(std::vector<std::uint32_t> words) {
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "submission failed");
}

void AppendDispatch(std::vector<std::uint32_t>& words, const void* code, const void* output) {
    const auto program = Address(code);
    const auto out = Address(output);
    Append(words, SetShaderRegister(0x20c, static_cast<std::uint32_t>(program >> 8u)));
    Append(words, SetShaderRegister(0x20d, static_cast<std::uint32_t>(program >> 40u) & 0xffu));
    Append(words, SetShaderRegister(0x207, Threads));
    Append(words, SetShaderRegister(0x208, 1));
    Append(words, SetShaderRegister(0x209, 1));
    Append(words, SetShaderRegister(0x213, 4u << 1u));
    const std::array<std::uint32_t, 4> descriptor{static_cast<std::uint32_t>(out), static_cast<std::uint32_t>((out >> 32u) & 0xffffu) | (4u << 16u), Threads * Results, 0x11016facu};
    for (std::uint32_t i = 0; i < 4; ++i) Append(words, SetShaderRegister(0x240 + i, descriptor[i]));
    Append(words, std::array<std::uint32_t, 5>{0xc0031500u, 1, 1, 1, 0x8041u});
}

class SubmitHold {
public:
    SubmitHold() {
        {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            recorder = AgcDriver::Graphics::Recorder::Active();
        }
        if (recorder == nullptr) throw std::runtime_error("GDS read before fill: no active recorder to hold a batch on the GPU");
        device = recorder->Device();
#ifdef _WIN32
        constexpr const char* libraryName = "vulkan-1.dll";
#elif defined(__APPLE__)
        constexpr const char* libraryName = "libvulkan.1.dylib";
#else
        constexpr const char* libraryName = "libvulkan.so.1";
#endif
        library.reset(SDL_LoadObject(libraryName));
        if (library == nullptr) throw std::runtime_error("GDS read before fill: cannot load Vulkan to hold a batch");
        resolve = reinterpret_cast<PFN_vkGetDeviceProcAddr>(SDL_LoadFunction(library.get(), "vkGetDeviceProcAddr"));
        if (resolve == nullptr) throw std::runtime_error("GDS read before fill: cannot resolve vkGetDeviceProcAddr");
        const auto createSemaphore = function<PFN_vkCreateSemaphore>("vkCreateSemaphore");
        destroySemaphore = function<PFN_vkDestroySemaphore>("vkDestroySemaphore");
        signalSemaphore = reinterpret_cast<PFN_vkSignalSemaphore>(resolve(device, "vkSignalSemaphoreKHR"));
        if (signalSemaphore == nullptr) signalSemaphore = function<PFN_vkSignalSemaphore>("vkSignalSemaphore");
        VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &type};
        if (createSemaphore(device, &info, nullptr, &semaphore) != VK_SUCCESS) throw std::runtime_error("GDS read before fill: cannot create the batch hold");
    }

    SubmitHold(const SubmitHold&) = delete;
    SubmitHold& operator=(const SubmitHold&) = delete;

    ~SubmitHold() {
        Release();
        if (std::uncaught_exceptions() != 0) return;
        try {
            AgcDriverWaitIdle_nid_postfix();
        } catch (...) {
        }
        destroySemaphore(device, semaphore, nullptr);
    }

    void Arm() {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        recorder->HoldNextSubmit(semaphore, 1);
        first = recorder->OpenSerial();
    }

    void AwaitHeldSubmission() const {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline) {
            {
                std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
                if (recorder->Submissions() >= first && !recorder->Recording()) return;
            }
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
        throw std::runtime_error("GDS read before fill: the held submission was not submitted to the GPU");
    }

    void Finish() {
        Release();
        if (releaseResult != VK_SUCCESS) throw std::runtime_error("GDS read before fill: cannot release the held batch");
    }

private:
    template <typename TFunction>
    TFunction function(const char* name) const {
        const auto found = reinterpret_cast<TFunction>(resolve(device, name));
        if (found == nullptr) throw std::runtime_error(std::string("GDS read before fill: cannot resolve ") + name);
        return found;
    }

    void Release() {
        if (released) return;
        released = true;
        VkSemaphoreSignalInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO};
        info.semaphore = semaphore;
        info.value = 1;
        releaseResult = signalSemaphore(device, &info);
    }

    AgcDriver::Graphics::Recorder* recorder = nullptr;
    VkDevice device = VK_NULL_HANDLE;
    std::unique_ptr<void, decltype(&SDL_UnloadObject)> library{nullptr, &SDL_UnloadObject};
    PFN_vkGetDeviceProcAddr resolve = nullptr;
    PFN_vkDestroySemaphore destroySemaphore = nullptr;
    PFN_vkSignalSemaphore signalSemaphore = nullptr;
    VkSemaphore semaphore = VK_NULL_HANDLE;
    std::uint64_t first = 0;
    bool released = false;
    VkResult releaseResult = VK_NOT_READY;
};

std::array<std::uint32_t, CounterBytes / 4> Counters(const std::uint8_t* memory) {
    std::array<std::uint32_t, CounterBytes / 4> counters{};
    AgcDriver::GuestMemory::Read(Address(memory), std::as_writable_bytes(std::span(counters)), 4);
    return counters;
}

std::uint64_t OrderedStores() {
    using namespace AgcDriver::DriverDetail;
    return storesOnGpu.load() + storesBehindCompletions.load() + storesOnCpu.load() + storesSyncedUnimported.load() + storesDrained.load();
}

bool FillLanded(std::uint32_t value) {
    auto* counter = reinterpret_cast<std::uint32_t*>(static_cast<std::uintptr_t>(AgcDriver::Pm4::GdsAddress() + CounterOffset));
    return std::atomic_ref(*counter).load() == value;
}

void Start() {
    std::vector<std::uint32_t> words;
    Append(words, FillGds(500u, CounterOffset, CounterBytes));
    Submit(std::move(words));
    AgcDriverWaitIdle_nid_postfix();
}

}

int main() {
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            if (AgcDriver::VulkanDeviceTestAccess::ContextOf(*device).hostImportAlignment == 0 || std::getenv("APS5_NO_SHARED_GDS") != nullptr) {
                std::puts("skipped, the GPU cannot import the GDS");
                return VulkanTestSkipped;
            }
            if (const auto* active = AgcDriver::Graphics::Recorder::Active(); active == nullptr || !active->HasTimeline()) {
                std::puts("skipped, the device has no timeline semaphores to hold a batch on the GPU");
                return VulkanTestSkipped;
            }
        }
        auto* code = GuestBlock();
        auto* output = GuestBlock();
        auto* expected = GuestBlock();
        auto* copied = GuestBlock();
        std::memcpy(code, AppendProgram.data(), sizeof(AppendProgram));
        AgcDriver::Pm4::RequestImportableGds(true);
        check(AgcDriver::Pm4::GdsImportable(), "the GDS has no shared memory although it was requested before its first use");
        std::vector<std::uint32_t> words;
        Start();
        AppendDispatch(words, code, output);
        Submit(std::move(words));
        AgcDriverWaitIdle_nid_postfix();
        AgcDriver::Pm4::RequestImportableGds(true);
        check(AgcDriver::Pm4::GdsImportable(), "the driver refused the shared GDS when it opened the GPU");
        Start();
        words.clear();
        AppendDispatch(words, code, output);
        Submit(std::move(words));
        AgcDriverWaitIdle_nid_postfix();
        words.clear();
        Append(words, CopyGdsTo(Address(expected), CounterOffset, CounterBytes));
        Submit(std::move(words));
        AgcDriverWaitIdle_nid_postfix();
        const auto counted = Counters(expected);
        check(counted != std::array<std::uint32_t, CounterBytes / 4>{500u, 500u, 500u, 500u}, "the program did not change the counters");

        for (int round = 0; round < 3; ++round) {
            Start();
            std::memset(copied, 0, CounterBytes);
            check(AgcDriver::Pm4::GdsImportable(), "the GDS is not importable, so the copy out of it would not run on the GPU");
            SubmitHold writer;
            writer.Arm();
            words.clear();
            AppendDispatch(words, code, output);
            Submit(std::move(words));
            writer.AwaitHeldSubmission();
            SubmitHold copy;
            copy.Arm();
            words.clear();
            Append(words, CopyGdsTo(Address(copied), CounterOffset, CounterBytes));
            Submit(std::move(words));
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            const auto recorded = [] {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                auto* recorder = AgcDriver::Graphics::Recorder::Active();
                if (!recorder->PendingReadOverlaps(AgcDriver::Pm4::GdsAddress() + CounterOffset, CounterBytes)) return false;
                recorder->Submit();
                return true;
            };
            while (!recorded() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            check(recorded(), "the copy out of the GDS was not recorded on the GPU behind the program");
            writer.Finish();
            const auto written = [] {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                auto* recorder = AgcDriver::Graphics::Recorder::Active();
                static_cast<void>(recorder->Reap());
                return !recorder->PendingWriteOverlaps(AgcDriver::Pm4::GdsAddress() + CounterOffset, CounterBytes);
            };
            while (!written() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            check(written(), "the program's batch never finished");
            words.clear();
            Append(words, FillGds(0x0badf00du, CounterOffset, CounterBytes));
            const auto orderedBefore = OrderedStores();
            Submit(std::move(words));
            const auto ordered = [&] { return OrderedStores() != orderedBefore || FillLanded(0x0badf00du); };
            const auto orderDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (!ordered() && std::chrono::steady_clock::now() < orderDeadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            check(ordered(), "the fill never reached the ordering check while the copy was held");
            copy.Finish();
            AgcDriverWaitIdle_nid_postfix();
            const auto seen = Counters(copied);
            check(seen == counted, "a copy out of the GDS read " + std::to_string(seen[0]) + ", not the counter " + std::to_string(counted[0]) + ": the fill behind it landed first");
            words.clear();
            Append(words, CopyGdsTo(Address(copied), CounterOffset, CounterBytes));
            Submit(std::move(words));
            AgcDriverWaitIdle_nid_postfix();
            check(Counters(copied)[0] == 0x0badf00du, "the fill behind the copy never landed");
        }
        LibcRunShutdown_nid_postfix();
        std::puts("GDS read before fill tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
