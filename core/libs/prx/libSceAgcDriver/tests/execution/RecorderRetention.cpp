#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BdaResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/QueueSubmitter.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#ifdef APS5_AGC_ALLOCATION_COUNT
#include "../AllocationCounter.hpp"
#endif
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace AgcDriver::Graphics {

struct RecorderTestAccess {
    static bool SegmentMode(const Recorder& recorder) { return recorder.segmentMode(); }
    static void SetSampleCounter(Recorder& recorder, std::uint64_t value) { std::memcpy(recorder.sampleCounter->Bytes().data(), &value, sizeof(value)); }
    static void DestroyParkedChain(std::size_t length) {
        auto head = std::make_unique<Recorder::Batch>();
        for (std::size_t index = 1; index < length; ++index) {
            auto next = std::make_unique<Recorder::Batch>();
            next->parked = std::move(head);
            head = std::move(next);
        }
    }
};

}

namespace {

namespace Graphics = AgcDriver::Graphics;
using Graphics::Require;

std::vector<std::string> failures;

void Fail(std::string failure) {
    failures.push_back(std::move(failure));
}

constexpr std::uint64_t HeldWrite = 0x7f0000000000ull;
constexpr std::uint64_t OuterWrite = 0x7f0000010000ull;
constexpr std::uint64_t InnerWrite = 0x7f0000020000ull;
constexpr std::uint64_t HeldLabel = 0x7f0000050000ull;
constexpr std::size_t HeldKeptBytes = 4096;

VkResult WaitDeviceIdle(const Graphics::Context& context) {
    const Graphics::QueueAccess access(context.queue);
    return context.Function<PFN_vkDeviceWaitIdle>("vkDeviceWaitIdle")(context.device);
}

struct Hold {
    explicit Hold(const Graphics::Context& context) : context(context) {
        try {
            signal = context.Function<PFN_vkSignalSemaphore>("vkSignalSemaphore");
        } catch (const std::runtime_error&) {
            signal = context.Function<PFN_vkSignalSemaphoreKHR>("vkSignalSemaphoreKHR");
        }
        VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        const VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &type};
        Require(context.Function<PFN_vkCreateSemaphore>("vkCreateSemaphore")(context.device, &info, nullptr, &semaphore) == VK_SUCCESS, "the device has no timeline semaphores to hold a batch on the GPU");
    }
    ~Hold() {
        Release();
        static_cast<void>(WaitDeviceIdle(context));
        context.Function<PFN_vkDestroySemaphore>("vkDestroySemaphore")(context.device, semaphore, nullptr);
    }
    Hold(const Hold&) = delete;
    Hold& operator=(const Hold&) = delete;
    void Release() {
        std::lock_guard lock(mutex);
        if (released) return;
        VkSemaphoreSignalInfo signalInfo{VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO};
        signalInfo.semaphore = semaphore;
        signalInfo.value = 1;
        if (signal(context.device, &signalInfo) != VK_SUCCESS) std::terminate();
        released = true;
    }
    const Graphics::Context& context;
    PFN_vkSignalSemaphore signal = nullptr;
    VkSemaphore semaphore = VK_NULL_HANDLE;
    std::mutex mutex;
    bool released = false;
};

struct ReleaseOnExit {
    Hold& hold;
    ~ReleaseOnExit() { hold.Release(); }
};

template <typename Case>
void Timed(const char* name, Case&& run) {
    const auto start = std::chrono::steady_clock::now();
    run();
    std::printf("%s: %.0f ms\n", name, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
}

std::weak_ptr<int> KeepSentinel(Graphics::Recorder& recorder, std::size_t bytes = 0) {
    auto sentinel = std::make_shared<int>(0);
    std::weak_ptr<int> watch = sentinel;
    recorder.Keep(std::move(sentinel), bytes);
    return watch;
}

void RecordMarker(const Graphics::Context& context, Graphics::Recorder& recorder, Graphics::Buffer& marker) {
    auto* commands = recorder.Commands();
    context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, marker.Handle(), 0, 4, 0x5a5a5a5au);
    VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
}

struct Marker {
    explicit Marker(const Graphics::Context& context) : buffer(context, 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT) { std::memset(buffer.Bytes().data(), 0, 4); }
    bool Executed() {
        buffer.Invalidate();
        std::uint32_t value = 0;
        std::memcpy(&value, buffer.Bytes().data(), sizeof(value));
        return value == 0x5a5a5a5au;
    }
    Graphics::Buffer buffer;
};

struct Outcome {
    bool threw = false;
    bool executed = false;
    bool lostWhileHeld = false;
    bool failed = false;
    bool waited = false;
    bool tracked = false;
    bool keptOpen = false;
    unsigned completions = 0;
    std::size_t labels = 0;
    std::size_t keptBytes = 0;
};

void ArmAllocationFailure(std::size_t allocations) {
#ifdef APS5_AGC_ALLOCATION_COUNT
    FailAllocationsAfter_nid_no_patch(allocations);
#else
    static_cast<void>(allocations);
#endif
}

bool DisarmAllocationFailure() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    const bool failed = !AllocationFailurePending_nid_no_patch();
    StopAllocationFailures_nid_no_patch();
    return failed;
#else
    return false;
#endif
}

void Drain(Graphics::Recorder& recorder, const std::string& what) {
    try {
        recorder.Sync();
    } catch (const std::exception& error) {
        Fail(what + ": the recorder did not drain after the case: " + error.what());
    }
    recorder.FlushDeferredReleases();
}

Outcome HeldSubmit(const Graphics::Context& context, std::size_t failAfter) {
    Outcome outcome;
    Hold hold(context);
    Marker marker(context);
    std::weak_ptr<int> watch;
    {
        Graphics::Recorder recorder(context, true);
        ReleaseOnExit release{hold};
        recorder.Activate();
        watch = KeepSentinel(recorder);
        recorder.NotePendingWrite(HeldWrite, 256);
        RecordMarker(context, recorder, marker.buffer);
        recorder.OnComplete([&] { ++outcome.completions; });
        recorder.HoldNextSubmit(hold.semaphore, 1);
        ArmAllocationFailure(failAfter);
        try {
            recorder.Submit();
        } catch (const std::exception&) {
            outcome.threw = true;
        }
        outcome.failed = DisarmAllocationFailure();
        outcome.tracked = recorder.InFlightBatches() == 1;
        outcome.keptOpen = recorder.Recording();
        outcome.lostWhileHeld = watch.expired();
        hold.Release();
        if (WaitDeviceIdle(context) != VK_SUCCESS) Fail("a held submit, failing allocation " + std::to_string(failAfter) + ": the device idle before the marker read failed");
        outcome.executed = marker.Executed();
        Drain(recorder, "a held submit");
    }
    if (!watch.expired()) Fail("a held submit, failing allocation " + std::to_string(failAfter) + ": the kept object outlived its recorder");
    return outcome;
}

bool CaptureTracing() {
    return std::getenv("APS5_CAPTURE_TRACE") != nullptr;
}

void CheckSubmitOutcome(const std::string& at, const Outcome& outcome, std::size_t& failedAfterSubmit) {
    if (!outcome.executed && !outcome.threw) Fail(at + ": the submit neither ran the batch nor reported the failure");
    if (!outcome.executed) {
        if (outcome.keptOpen && outcome.lostWhileHeld) Fail(at + ": the batch kept open by the failed submit lost its kept object");
        const unsigned expected = outcome.keptOpen ? 1u : 0u;
        if (outcome.completions != expected) Fail(at + ": the completion of a batch " + (outcome.keptOpen ? "kept open by the failed submit" : "that never ran") + " ran " + std::to_string(outcome.completions) + " times");
        return;
    }
    if (outcome.lostWhileHeld) Fail(at + ": the kept object was destroyed while the batch was still held on the GPU");
    if (!outcome.tracked) Fail(at + ": the batch reached the GPU without being tracked in flight");
    if (outcome.completions != 1) Fail(at + ": the completion of the submitted batch ran " + std::to_string(outcome.completions) + " times");
    if (outcome.threw) ++failedAfterSubmit;
}

void SubmitSweep(const Graphics::Context& context) {
    const std::string what = "a submit of a batch held on the GPU";
#ifdef APS5_AGC_ALLOCATION_COUNT
    std::size_t cases = 0;
    std::size_t failedAfterSubmit = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        Require(failAfter < 4096, what + ": the allocation sweep did not end");
        const auto outcome = HeldSubmit(context, failAfter);
        if (!outcome.failed) {
            if (outcome.threw || !outcome.executed) Fail(what + " without a failure: the submit " + (outcome.threw ? "threw" : "did not run the batch"));
            CheckSubmitOutcome(what + " without a failure", outcome, failedAfterSubmit);
            break;
        }
        ++cases;
        CheckSubmitOutcome(what + ", failing allocation " + std::to_string(failAfter), outcome, failedAfterSubmit);
    }
    if (cases == 0) Fail(what + ": the submit made no allocation to fail");
    if (CaptureTracing() && failedAfterSubmit == 0) Fail(what + ": with capture tracing on, no failed allocation came after the batch reached the GPU");
    std::printf("%s: %zu allocations failed one at a time, %zu threw after the batch reached the GPU\n", what.c_str(), cases, failedAfterSubmit);
#else
    const auto outcome = HeldSubmit(context, 0);
    if (outcome.threw || outcome.lostWhileHeld || !outcome.executed) Fail(what + ": the batch did not run while keeping its objects, or the submit threw");
    std::printf("%s: skipped the allocation sweep, the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds\n", what.c_str());
#endif
}

#ifdef APS5_AGC_ALLOCATION_COUNT
struct Growth {
    std::size_t submit = 0;
    std::size_t allocations = 0;
};

Growth FindInFlightGrowth(const Graphics::Context& context) {
    Hold hold(context);
    Growth growth;
    {
        Graphics::Recorder recorder(context, true);
        ReleaseOnExit release{hold};
        std::size_t steady = 0;
        for (std::size_t submit = 1; submit <= 1024 && growth.submit == 0; ++submit) {
            KeepSentinel(recorder);
            recorder.HoldNextSubmit(hold.semaphore, 1);
            BeginAllocationCount_nid_no_patch();
            recorder.Submit();
            const auto made = EndAllocationCount_nid_no_patch();
            if (submit == 2) steady = made;
            if (submit > 2 && made > steady) growth = {submit, made};
        }
        hold.Release();
        Drain(recorder, "the in-flight growth probe");
    }
    return growth;
}

Outcome GrowingSubmit(const Graphics::Context& context, std::size_t submits, std::size_t failAfter, std::size_t& earlierLost) {
    Outcome outcome;
    Hold hold(context);
    Marker marker(context);
    std::vector<std::weak_ptr<int>> earlier;
    std::weak_ptr<int> watch;
    {
        Graphics::Recorder recorder(context, true);
        ReleaseOnExit release{hold};
        recorder.Activate();
        for (std::size_t submit = 1; submit < submits; ++submit) {
            earlier.push_back(KeepSentinel(recorder));
            recorder.HoldNextSubmit(hold.semaphore, 1);
            recorder.Submit();
        }
        watch = KeepSentinel(recorder);
        recorder.NotePendingWrite(HeldWrite, 256);
        RecordMarker(context, recorder, marker.buffer);
        recorder.OnComplete([&] { ++outcome.completions; });
        recorder.HoldNextSubmit(hold.semaphore, 1);
        ArmAllocationFailure(failAfter);
        try {
            recorder.Submit();
        } catch (const std::exception&) {
            outcome.threw = true;
        }
        outcome.failed = DisarmAllocationFailure();
        outcome.tracked = recorder.InFlightBatches() == submits;
        outcome.keptOpen = recorder.Recording();
        outcome.lostWhileHeld = watch.expired();
        earlierLost = static_cast<std::size_t>(std::count_if(earlier.begin(), earlier.end(), [](const auto& object) { return object.expired(); }));
        hold.Release();
        if (WaitDeviceIdle(context) != VK_SUCCESS) Fail("a submit growing the in-flight list, failing allocation " + std::to_string(failAfter) + ": the device idle before the marker read failed");
        outcome.executed = marker.Executed();
        Drain(recorder, "a submit growing the in-flight list");
    }
    if (!watch.expired()) Fail("a submit growing the in-flight list: the kept object outlived its recorder");
    return outcome;
}
#endif

void InFlightGrowth(const Graphics::Context& context) {
    const std::string what = "a submit that grows the in-flight list behind held batches";
#ifdef APS5_AGC_ALLOCATION_COUNT
    const auto growth = FindInFlightGrowth(context);
    if (growth.submit == 0) {
        Fail(what + ": no submit grew the in-flight list");
        return;
    }
    std::size_t cases = 0;
    std::size_t failedAfterSubmit = 0;
    for (std::size_t failAfter = 0; failAfter < growth.allocations; ++failAfter) {
        std::size_t earlierLost = 0;
        const auto outcome = GrowingSubmit(context, growth.submit, failAfter, earlierLost);
        const auto at = what + ", failing allocation " + std::to_string(failAfter) + " of submit " + std::to_string(growth.submit);
        if (!outcome.failed) {
            Fail(at + ": the allocation was not reached");
            continue;
        }
        ++cases;
        CheckSubmitOutcome(at, outcome, failedAfterSubmit);
        if (earlierLost != 0) Fail(at + ": " + std::to_string(earlierLost) + " objects kept by earlier held batches were destroyed");
    }
    std::printf("%s: submit %zu grew the list with %zu allocations, each failed in turn, %zu after the batch reached the GPU\n", what.c_str(), growth.submit, cases, failedAfterSubmit);
#else
    static_cast<void>(context);
    std::printf("%s: skipped, the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds\n", what.c_str());
#endif
}

struct WaitProbe {
    std::mutex mutex;
    std::condition_variable changed;
    std::thread::id audited;
    bool waiting = false;
    bool returned = false;
};

PFN_vkGetDeviceProcAddr originalProc = nullptr;
PFN_vkWaitSemaphoresKHR originalWaitSemaphores = nullptr;
PFN_vkWaitForFences originalWaitForFences = nullptr;
std::atomic<WaitProbe*> probe{nullptr};
PFN_vkDestroyImageView originalDestroyImageView = nullptr;
VkImageView watchedView = VK_NULL_HANDLE;
bool watchedViewDestroyed = false;
PFN_vkDeviceWaitIdle originalDeviceWaitIdle = nullptr;
std::atomic<bool> failWaits{false};
std::atomic<bool> missingWait{false};
std::atomic<unsigned> failedWaits{0};
std::atomic<unsigned> idleCalls{0};
std::atomic<bool> idleProves{false};
std::atomic<bool> idleSettled{false};
std::atomic<bool> loseFenceStatus{false};
std::atomic<unsigned> missingLookups{0};
PFN_vkGetQueryPoolResults originalGetQueryPoolResults = nullptr;
PFN_vkGetFenceStatus originalGetFenceStatus = nullptr;
std::atomic<bool> failQueryResults{false};
std::atomic<unsigned> failedQueryResults{0};
std::atomic<std::thread::id> failingThread{};

struct IdleScript {
    unsigned failing = 0;
    Hold* release = nullptr;
    bool lost = false;
    std::function<void()> proved;
    unsigned calls = 0;
};
std::atomic<IdleScript*> idleScript{nullptr};

void SetBatchFences(bool fences) {
#ifdef _WIN32
    _putenv_s("APS5_BATCH_FENCES", fences ? "1" : "");
#else
    if (fences) setenv("APS5_BATCH_FENCES", "1", 1);
    else unsetenv("APS5_BATCH_FENCES");
#endif
}

void NoteWait() {
    if (auto* watched = probe.load(); watched != nullptr && std::this_thread::get_id() == watched->audited) {
        {
            std::lock_guard lock(watched->mutex);
            watched->waiting = true;
        }
        watched->changed.notify_all();
    }
}

VKAPI_ATTR VkResult VKAPI_CALL WaitSemaphores(VkDevice device, const VkSemaphoreWaitInfo* info, std::uint64_t timeout) {
    if (failWaits.load() && std::this_thread::get_id() == failingThread.load()) {
        failedWaits.fetch_add(1);
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    NoteWait();
    return originalWaitSemaphores(device, info, timeout);
}

VKAPI_ATTR VkResult VKAPI_CALL WaitForFences(VkDevice device, std::uint32_t count, const VkFence* fences, VkBool32 waitAll, std::uint64_t timeout) {
    if (failWaits.load() && !idleSettled.load()) {
        failedWaits.fetch_add(1);
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    NoteWait();
    return originalWaitForFences(device, count, fences, waitAll, timeout);
}

VKAPI_ATTR VkResult VKAPI_CALL GetFenceStatus(VkDevice device, VkFence fence) {
    if (!loseFenceStatus.load()) return originalGetFenceStatus(device, fence);
    const auto result = originalWaitForFences(device, 1, &fence, VK_TRUE, 5'000'000'000ull);
    if (result != VK_SUCCESS) Fail("the wait before an injected device loss failed (Vulkan result " + std::to_string(static_cast<int>(result)) + ")");
    return VK_ERROR_DEVICE_LOST;
}

VKAPI_ATTR void VKAPI_CALL DestroyImageView(VkDevice device, VkImageView view, const VkAllocationCallbacks* allocator) {
    if (view == watchedView) watchedViewDestroyed = true;
    originalDestroyImageView(device, view, allocator);
}

VKAPI_ATTR VkResult VKAPI_CALL GetQueryPoolResults(VkDevice device, VkQueryPool pool, std::uint32_t first, std::uint32_t count, std::size_t size, void* data, VkDeviceSize stride, VkQueryResultFlags flags) {
    if (failQueryResults.load()) {
        failedQueryResults.fetch_add(1);
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    return originalGetQueryPoolResults(device, pool, first, count, size, data, stride, flags);
}

VKAPI_ATTR VkResult VKAPI_CALL DeviceWaitIdle(VkDevice device) {
    if (auto* script = idleScript.load()) {
        if (++script->calls <= script->failing) return VK_ERROR_OUT_OF_HOST_MEMORY;
        if (script->release != nullptr) script->release->Release();
        const auto result = originalDeviceWaitIdle(device);
        if (result != VK_SUCCESS) {
            Fail("a scripted device idle failed on the device (Vulkan result " + std::to_string(static_cast<int>(result)) + ")");
            return result;
        }
        if (script->proved) script->proved();
        if (script->lost) return VK_ERROR_DEVICE_LOST;
        idleSettled.store(true);
        return result;
    }
    if (failWaits.load()) {
        idleCalls.fetch_add(1);
        if (!idleProves.load()) return VK_ERROR_OUT_OF_HOST_MEMORY;
        const auto result = originalDeviceWaitIdle(device);
        if (result == VK_SUCCESS) idleSettled.store(true);
        return result;
    }
    return originalDeviceWaitIdle(device);
}

PFN_vkVoidFunction VKAPI_CALL Resolve(VkDevice device, const char* name) {
    if (std::strcmp(name, "vkWaitSemaphoresKHR") == 0 && missingWait.load()) {
        missingLookups.fetch_add(1);
        return nullptr;
    }
    if (std::strcmp(name, "vkDeviceWaitIdle") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&DeviceWaitIdle);
    if (std::strcmp(name, "vkGetQueryPoolResults") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&GetQueryPoolResults);
    if (std::strcmp(name, "vkDestroyImageView") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&DestroyImageView);
    if (std::strcmp(name, "vkGetFenceStatus") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&GetFenceStatus);
    if (std::strcmp(name, "vkWaitForFences") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&WaitForFences);
    if (std::strcmp(name, "vkWaitSemaphoresKHR") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&WaitSemaphores);
    return originalProc(device, name);
}

Graphics::Context Probed(const Graphics::Context& context) {
    originalProc = context.deviceProc;
    originalWaitSemaphores = context.Function<PFN_vkWaitSemaphoresKHR>("vkWaitSemaphoresKHR");
    originalWaitForFences = context.Function<PFN_vkWaitForFences>("vkWaitForFences");
    originalDestroyImageView = context.Function<PFN_vkDestroyImageView>("vkDestroyImageView");
    originalDeviceWaitIdle = context.Function<PFN_vkDeviceWaitIdle>("vkDeviceWaitIdle");
    originalGetQueryPoolResults = context.Function<PFN_vkGetQueryPoolResults>("vkGetQueryPoolResults");
    originalGetFenceStatus = context.Function<PFN_vkGetFenceStatus>("vkGetFenceStatus");
    auto probed = context;
    probed.functions = nullptr;
    probed.deviceProc = &Resolve;
    return probed;
}

Outcome HeldSync(const Graphics::Context& probed, std::size_t failAfter) {
    Outcome outcome;
    Hold hold(probed);
    std::weak_ptr<int> watch;
    WaitProbe watched;
    watched.audited = std::this_thread::get_id();
    {
        Graphics::Recorder recorder(probed, true);
        ReleaseOnExit release{hold};
        recorder.Activate();
        watch = KeepSentinel(recorder, HeldKeptBytes);
        recorder.NotePendingWrite(HeldWrite, 256);
        const std::uint32_t value = 1;
        recorder.NoteLabel(HeldLabel, std::as_bytes(std::span(&value, 1)), 1, 0);
        recorder.OnComplete([&] { ++outcome.completions; });
        recorder.HoldNextSubmit(hold.semaphore, 1);
        recorder.Submit();
        probe.store(&watched);
        std::thread releaser([&] {
            {
                std::unique_lock lock(watched.mutex);
                watched.changed.wait(lock, [&] { return watched.waiting || watched.returned; });
                outcome.waited = watched.waiting;
            }
            outcome.lostWhileHeld = watch.expired();
            hold.Release();
        });
        struct JoinOnExit {
            WaitProbe& watched;
            std::thread& releaser;
            ~JoinOnExit() {
                {
                    std::lock_guard lock(watched.mutex);
                    watched.returned = true;
                }
                watched.changed.notify_all();
                releaser.join();
                probe.store(nullptr);
            }
        };
        {
            JoinOnExit join{watched, releaser};
            ArmAllocationFailure(failAfter);
            try {
                recorder.Sync();
            } catch (const std::exception&) {
                outcome.threw = true;
            }
            outcome.failed = DisarmAllocationFailure();
        }
        Drain(recorder, "a held sync");
        outcome.labels = recorder.PendingLabels();
        outcome.keptBytes = recorder.InFlightKeptBytes();
    }
    if (!watch.expired()) Fail("a held sync, failing allocation " + std::to_string(failAfter) + ": the kept object outlived its recorder");
    return outcome;
}

void CheckHeldSync(const std::string& at, const Outcome& outcome) {
    if (outcome.completions != 1) Fail(at + ": the completion ran " + std::to_string(outcome.completions) + " times");
    if (outcome.labels != 0) Fail(at + ": " + std::to_string(outcome.labels) + " label entries of the finished batch stayed in the table");
    if (outcome.keptBytes != 0) Fail(at + ": " + std::to_string(outcome.keptBytes) + " kept bytes stayed counted in flight");
}

void SyncSweep(const Graphics::Context& probed) {
    const std::string what = "a sync finishing a batch held on the GPU";
#ifdef APS5_AGC_ALLOCATION_COUNT
    std::size_t cases = 0;
    std::size_t waited = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        Require(failAfter < 4096, what + ": the allocation sweep did not end");
        const auto outcome = HeldSync(probed, failAfter);
        CheckHeldSync(what + ", failing allocation " + std::to_string(failAfter), outcome);
        if (outcome.lostWhileHeld) Fail(what + ", failing allocation " + std::to_string(failAfter) + ": the kept object was destroyed while the batch was still held on the GPU");
        if (!outcome.failed) {
            if (outcome.threw || !outcome.waited) Fail(what + ": the sync without a failure " + (outcome.threw ? "threw" : "did not wait for the held batch"));
            break;
        }
        ++cases;
        if (outcome.waited) ++waited;
    }
    if (cases == 0) Fail(what + ": the sync made no allocation to fail");
    std::printf("%s: %zu allocations failed one at a time, %zu of them before the sync waited for the hold\n", what.c_str(), cases, cases - waited);
#else
    const auto outcome = HeldSync(probed, 0);
    CheckHeldSync(what, outcome);
    if (outcome.threw || outcome.lostWhileHeld || !outcome.waited) Fail(what + ": the batch was not waited for while keeping its objects, or the sync threw");
    std::printf("%s: skipped the allocation sweep, the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds\n", what.c_str());
#endif
    SetBatchFences(true);
    const auto fenced = HeldSync(probed, std::numeric_limits<std::size_t>::max());
    SetBatchFences(false);
    CheckHeldSync(what + " with batch fences", fenced);
    if (fenced.threw || fenced.lostWhileHeld || !fenced.waited) Fail(what + ": a sync on a recorder with batch fences did not wait for the held batch while keeping its objects, or threw");
}

void NestedFinish(const Graphics::Context& context) {
    bool outerRan = false;
    bool innerRan = false;
    bool outerSeen = false;
    bool innerSeen = true;
    {
        Graphics::Recorder recorder(context, true);
        recorder.Activate();
        recorder.NotePendingWrite(OuterWrite, 256);
        recorder.OnComplete([&] {
            outerRan = true;
            recorder.Sync();
            outerSeen = Graphics::Recorder::SnapshotWriteOverlaps(OuterWrite, 256);
            innerSeen = Graphics::Recorder::SnapshotWriteOverlaps(InnerWrite, 256);
        });
        recorder.Submit();
        recorder.NotePendingWrite(InnerWrite, 256);
        recorder.OnComplete([&] { innerRan = true; });
        recorder.Submit();
        Require(Graphics::Recorder::SnapshotWriteOverlaps(OuterWrite, 256) && Graphics::Recorder::SnapshotWriteOverlaps(InnerWrite, 256), "the pending-write snapshot does not hold the writes of both submitted batches");
        recorder.Sync();
        if (Graphics::Recorder::SnapshotWriteOverlaps(OuterWrite, 256) || Graphics::Recorder::SnapshotWriteOverlaps(InnerWrite, 256)) Fail("a nested finish: the pending-write snapshot kept the writes of finished batches");
        recorder.FlushDeferredReleases();
    }
    if (!outerRan || !innerRan) Fail("a nested finish: a completion did not run");
    if (!outerSeen) Fail("a nested finish: the outer batch's writes left the snapshot while its completion was running");
    if (innerSeen) Fail("a nested finish: the inner batch's writes stayed in the snapshot after its finish");
    std::printf("a nested finish: the outer batch's writes stayed published through the inner finish\n");
}

void ReserveRetentionLimits(const Graphics::Context& context) {
    Graphics::Recorder recorder(context, true);
    const auto first = KeepSentinel(recorder);
    bool refused = false;
    try {
        recorder.ReserveRetention(std::numeric_limits<std::size_t>::max());
    } catch (const std::length_error&) {
        refused = true;
    }
    if (!refused) Fail("ReserveRetention accepted more objects than a batch can keep");
    if (first.expired()) Fail("a refused ReserveRetention released an object the batch kept");
#ifdef APS5_AGC_ALLOCATION_COUNT
    constexpr std::size_t reserved = 1000;
    recorder.ReserveRetention(reserved);
    std::vector<std::shared_ptr<void>> objects;
    for (std::size_t index = 0; index < reserved; ++index) objects.push_back(std::make_shared<int>(0));
    BeginAllocationCount_nid_no_patch();
    for (auto& object : objects) recorder.Keep(std::move(object));
    const auto made = EndAllocationCount_nid_no_patch();
    if (made != 0) Fail("keeping " + std::to_string(reserved) + " reserved objects made " + std::to_string(made) + " allocations");
#endif
    Drain(recorder, "ReserveRetention");
    std::printf("ReserveRetention: refused an overflowing reservation; reserved keeps made no allocation\n");
}

constexpr std::uint64_t RetiredDepth = 0x7f0000100000ull;

struct RetiredRelease {
    bool failed = false;
    bool threw = false;
    bool destroyedWhileHeld = false;
    bool released = false;
};

RetiredRelease ReleaseRetiredDepth(const Graphics::Context& probed, std::size_t failAfter) {
    RetiredRelease outcome;
    Hold hold(probed);
    {
        Graphics::Recorder recorder(probed, true);
        ReleaseOnExit release{hold};
        recorder.Activate();
        constexpr VkExtent2D extent{64, 64};
        watchedView = Graphics::DepthSurfaceView(probed, {RetiredDepth, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0});
        watchedViewDestroyed = false;
        Graphics::RetireDepthSurfaces(probed.device, RetiredDepth, Graphics::DepthSliceBytes(extent, 4u));
        recorder.OpenBatch();
        recorder.HoldNextSubmit(hold.semaphore, 1);
        recorder.Submit();
        const auto releasedBefore = Graphics::DepthSurfacesReleased();
        ArmAllocationFailure(failAfter);
        try {
            Graphics::DepthSurfaceView(probed, {RetiredDepth + 0x100000u, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0});
        } catch (const std::exception&) {
            outcome.threw = true;
        }
        outcome.failed = DisarmAllocationFailure();
        outcome.destroyedWhileHeld = watchedViewDestroyed;
        outcome.released = Graphics::DepthSurfacesReleased() != releasedBefore;
        hold.Release();
        Drain(recorder, "a retired depth surface release");
        Graphics::ClearDepthSurfaces(probed.device);
    }
    watchedView = VK_NULL_HANDLE;
    return outcome;
}

void RetiredDepthSweep(const Graphics::Context& probed) {
    const std::string what = "the release of a retired depth surface while a batch is held on the GPU";
#ifdef APS5_AGC_ALLOCATION_COUNT
    std::size_t cases = 0;
    std::size_t released = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        Require(failAfter < 4096, what + ": the allocation sweep did not end");
        const auto outcome = ReleaseRetiredDepth(probed, failAfter);
        if (!outcome.failed) {
            if (outcome.threw || !outcome.released || outcome.destroyedWhileHeld) Fail(what + ": without a failure the surface was not released into the open batch, or the release threw");
            break;
        }
        ++cases;
        if (outcome.released) ++released;
        if (outcome.destroyedWhileHeld) Fail(what + ", failing allocation " + std::to_string(failAfter) + ": the surface was destroyed while the batch was still held on the GPU");
        if (!outcome.threw) Fail(what + ", failing allocation " + std::to_string(failAfter) + ": the failure was not reported");
    }
    if (released == 0) Fail(what + ": no failed allocation came after the surface was released");
    std::printf("%s: %zu allocations failed one at a time, %zu of them after the surface was released\n", what.c_str(), cases, released);
#else
    const auto outcome = ReleaseRetiredDepth(probed, 0);
    if (outcome.threw || !outcome.released || outcome.destroyedWhileHeld) Fail(what + ": the surface was not released into the open batch, or the release threw");
    std::printf("%s: skipped the allocation sweep, the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds\n", what.c_str());
#endif
}

void RetiredIntoDiscardedBatch(const Graphics::Context& context) {
    Hold hold(context);
    std::weak_ptr<Graphics::Buffer> retired;
    bool discardedCompletionRan = false;
    {
        Graphics::Recorder recorder(context, true);
        ReleaseOnExit release{hold};
        recorder.Activate();
        auto surface = std::make_shared<Graphics::Buffer>(context, 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        retired = surface;
        RecordMarker(context, recorder, *surface);
        recorder.HoldNextSubmit(hold.semaphore, 1);
        recorder.Submit();
        recorder.ReserveRetention(1);
        recorder.Keep(std::move(surface), 4096);
        recorder.OnComplete([&] { discardedCompletionRan = true; });
        Graphics::Recorder::FailNextSubmitsForTest(1);
        bool threw = false;
        try {
            recorder.Submit();
        } catch (const std::runtime_error&) {
            threw = true;
        }
        if (!threw) Fail("a retired object: the injected submit failure did not happen");
        if (retired.expired()) Fail("a retired object: a discarded batch destroyed it while a batch held on the GPU still used it");
        if (recorder.InFlightKeptBytes() != 4096) Fail("a retired object: the bytes of the parked batch are not counted in flight (" + std::to_string(recorder.InFlightKeptBytes()) + ")");
        hold.Release();
        recorder.Sync();
        if (retired.expired()) Fail("a retired object: the finish destroyed the parked batch under the mutex instead of deferring it");
        if (recorder.InFlightKeptBytes() != 0) Fail("a retired object: the finish left " + std::to_string(recorder.InFlightKeptBytes()) + " bytes in flight");
        recorder.FlushDeferredReleases();
    }
    if (!retired.expired()) Fail("a retired object: it outlived its recorder");
    if (discardedCompletionRan) Fail("a retired object: the completion of the discarded batch ran");
    std::printf("a retired object: kept by the held batch through the discard of its batch, released after its finish\n");
}

void HeldParkedChain(const Graphics::Context& context, std::size_t length) {
    Hold hold(context);
    std::vector<std::weak_ptr<int>> parked;
    {
        Graphics::Recorder recorder(context, true);
        ReleaseOnExit release{hold};
        recorder.OpenBatch();
        recorder.HoldNextSubmit(hold.semaphore, 1);
        recorder.Submit();
        parked.reserve(length);
        Graphics::Recorder::FailNextSubmitsForTest(static_cast<unsigned>(length));
        for (std::size_t index = 0; index < length; ++index) {
            parked.push_back(KeepSentinel(recorder));
            try {
                recorder.Submit();
                Fail("a parked chain: an injected submit failure did not happen");
            } catch (const std::runtime_error&) {
            }
        }
        Graphics::Recorder::FailNextSubmitsForTest(0);
        const auto lost = std::count_if(parked.begin(), parked.end(), [](const auto& object) { return object.expired(); });
        if (lost != 0) Fail("a parked chain: " + std::to_string(lost) + " objects of discarded batches were destroyed while the held batch ran");
        hold.Release();
        Drain(recorder, "a parked chain");
    }
    const auto kept = std::count_if(parked.begin(), parked.end(), [](const auto& object) { return !object.expired(); });
    if (kept != 0) Fail("a parked chain: " + std::to_string(kept) + " objects of discarded batches outlived their recorder");
    std::printf("a parked chain: %zu discarded batches parked behind a held batch\n", length);
}

void LongParkedChain(std::size_t length) {
    Graphics::RecorderTestAccess::DestroyParkedChain(length);
    std::printf("a parked chain of %zu batches was destroyed\n", length);
}

void UnlockHookFailure(const Graphics::Context& context) {
    const std::string what = "a GPU unlock handing over deferred releases while an allocation fails";
#ifdef APS5_AGC_ALLOCATION_COUNT
    auto& mutex = AgcDriver::GuestMemory::GpuMutex();
    std::weak_ptr<int> kept;
    bool failed = false;
    bool deferred = false;
    bool released = false;
    mutex.lock();
    {
        Graphics::Recorder recorder(context, true);
        recorder.Activate();
        kept = KeepSentinel(recorder);
        recorder.Submit();
        recorder.Sync();
        deferred = !kept.expired();
        ArmAllocationFailure(0);
        try {
            mutex.unlock();
        } catch (const std::exception& error) {
            Fail(what + ": the unlock threw " + error.what());
        }
        failed = DisarmAllocationFailure();
        released = kept.expired();
        mutex.lock();
        Drain(recorder, what);
    }
    mutex.unlock();
    if (!deferred) Fail(what + ": the finished batch's objects were not deferred to the unlock");
    if (!failed) Fail(what + ": the unlock made no allocation to fail");
    if (!released) Fail(what + ": the unlock kept the deferred objects after its hand-off failed");
    std::printf("%s: the unlock destroyed the deferred objects itself\n", what.c_str());
#else
    static_cast<void>(context);
    std::printf("%s: skipped, the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds\n", what.c_str());
#endif
}

void NewThreadUnlock() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    const std::string what = "the first GPU unlock of a thread while an allocation fails";
    std::string thrown;
    bool allocated = false;
    std::thread([&] {
        auto& mutex = AgcDriver::GuestMemory::GpuMutex();
        mutex.lock();
        ArmAllocationFailure(0);
        try {
            mutex.unlock();
        } catch (const std::exception& error) {
            thrown = error.what();
        }
        allocated = DisarmAllocationFailure();
    }).join();
    if (!thrown.empty()) Fail(what + ": the unlock threw " + thrown);
    if (allocated) Fail(what + ": the unlock allocated with nothing to release");
#endif
}

void FailedWait(const Graphics::Context& context, const Graphics::Context& probed, bool later, bool missing) {
    const std::string what = std::string(missing ? "a sync whose wait function is missing" : "a sync whose wait and device idle fail") + (later ? ", with a later batch in flight" : ", with no later batch in flight");
    Hold hold(context);
    std::weak_ptr<int> first;
    unsigned completions = 0;
    {
        Graphics::Recorder recorder(probed, missing);
        ReleaseOnExit release{hold};
        recorder.Activate();
        Graphics::BdaResources::NoteFinished(probed.device, 0);
        Graphics::BdaResources user(probed);
        first = KeepSentinel(recorder, 4096);
        recorder.OnComplete([&] { ++completions; });
        recorder.NotePendingWrite(HeldWrite, 256);
        recorder.HoldNextSubmit(hold.semaphore, 1);
        const auto serial = recorder.SubmitAndEpoch();
        user.NoteUse(serial);
        if (later) {
            KeepSentinel(recorder);
            recorder.Submit();
        }
        const auto inFlight = recorder.InFlightBatches();
        const auto keptBytes = recorder.InFlightKeptBytes();
        failedWaits = 0;
        idleCalls = 0;
        missingLookups = 0;
        idleSettled.store(false);
        (missing ? missingWait : failWaits).store(true);
        bool threw = false;
        try {
            recorder.Sync();
        } catch (const std::exception&) {
            threw = true;
        }
        missingWait.store(false);
        failWaits.store(false);
        if (!threw) Fail(what + ": the sync did not report the failure");
        if (missing ? missingLookups.load() != 1 : failedWaits.load() != 1 || idleCalls.load() != 1) Fail(what + ": the failure was not reached (" + std::to_string(missingLookups.load()) + " lookups, " + std::to_string(failedWaits.load()) + " waits, " + std::to_string(idleCalls.load()) + " idles failed)");
        if (first.expired()) Fail(what + ": the batch's objects were destroyed while it was still held on the GPU");
        if (recorder.Idle() || recorder.InFlightBatches() != inFlight || recorder.CompletedThrough() >= serial || recorder.InFlightKeptBytes() != keptBytes) Fail(what + ": the recorder stopped reporting the batch as in flight");
        if (!Graphics::Recorder::SnapshotWriteOverlaps(HeldWrite, 256)) Fail(what + ": the batch's writes left the pending-write snapshot");
        if (completions != 0) Fail(what + ": the completion of a batch no wait proved complete ran");
        {
            std::vector<std::unique_ptr<Graphics::BdaResources>> pressure;
            const auto reclaimed = Graphics::BdaResources::FaultSlots(probed.device).reclaimed;
            while (user.HoldsFaultSlot() && Graphics::BdaResources::FaultSlots(probed.device).reclaimed == reclaimed && pressure.size() < 256) {
                pressure.push_back(std::make_unique<Graphics::BdaResources>(probed));
                pressure.back()->NoteUse(std::numeric_limits<std::uint64_t>::max());
            }
            if (!user.HoldsFaultSlot()) Fail(what + ": the fault slot of a build the batch used was reclaimed while the batch was held on the GPU");
        }
        hold.Release();
        try {
            recorder.Sync();
        } catch (const std::exception& error) {
            Fail(what + ": the sync after the hold was released failed: " + error.what());
        }
        if (completions != 1) Fail(what + ": the completion ran " + std::to_string(completions) + " times once a wait proved the batch complete");
        if (!recorder.Idle() || recorder.InFlightKeptBytes() != 0) Fail(what + ": the batch stayed in flight after a wait proved it complete");
        Drain(recorder, what);
    }
    if (!first.expired()) Fail(what + ": the batch's objects outlived their recorder");
    std::printf("%s: kept in flight until a later wait proved it complete\n", what.c_str());
}

void IdleProvedWait(const Graphics::Context& probed) {
    const std::string what = "a sync whose wait fails while a device idle succeeds";
    std::weak_ptr<int> first;
    unsigned completions = 0;
    {
        Graphics::Recorder recorder(probed, false);
        recorder.Activate();
        first = KeepSentinel(recorder, 4096);
        recorder.OnComplete([&] { ++completions; });
        recorder.NotePendingWrite(HeldWrite, 256);
        const auto serial = recorder.SubmitAndEpoch();
        failedWaits = 0;
        idleCalls = 0;
        idleProves.store(true);
        idleSettled.store(false);
        failWaits.store(true);
        try {
            recorder.Sync();
        } catch (const std::exception& error) {
            Fail(what + ": the sync failed although the idle proved the batch complete: " + error.what());
        }
        failWaits.store(false);
        idleProves.store(false);
        if (failedWaits.load() != 1 || idleCalls.load() != 1) Fail(what + ": the failure was not reached (" + std::to_string(failedWaits.load()) + " waits failed, " + std::to_string(idleCalls.load()) + " idles)");
        if (completions != 1) Fail(what + ": the completion ran " + std::to_string(completions) + " times once the idle proved the batch complete");
        if (!recorder.Idle() || recorder.CompletedThrough() < serial || recorder.InFlightKeptBytes() != 0) Fail(what + ": the batch stayed in flight after the idle proved it complete");
        if (Graphics::Recorder::SnapshotWriteOverlaps(HeldWrite, 256)) Fail(what + ": the batch's writes stayed in the pending-write snapshot");
        Drain(recorder, what);
    }
    if (!first.expired()) Fail(what + ": the batch's objects outlived their recorder");
    std::printf("%s: finished with its completion run once\n", what.c_str());
}

void LossInCommandBatch(const Graphics::Context& context, const Graphics::Context& probed) {
    Graphics::Recorder recorder(context, true);
    recorder.Activate();
    auto detached = probed;
    detached.recorder = nullptr;
    {
        Graphics::CommandBatch batch(detached);
        batch.Submit();
        loseFenceStatus.store(true);
    }
    loseFenceStatus.store(false);
    if (!recorder.DeviceLost()) Fail("a command batch without a recorder in its context: the active recorder did not note the device loss");
    std::printf("a command batch: its device loss reached the active recorder\n");
}

void ProfiledWaitSweep(const Graphics::Context& context) {
    const std::string what = "a profiled sync whose wait report runs out of memory";
#ifdef APS5_AGC_ALLOCATION_COUNT
    const auto tag = AgcDriver::GuestMemory::GpuLockThreadTag();
    std::size_t cases = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        Require(failAfter < 4096, what + ": the allocation sweep did not end");
        unsigned completions = 0;
        bool failed = false;
        {
            Graphics::Recorder recorder(context, true);
            recorder.Activate();
            recorder.OnComplete([&] { ++completions; });
            recorder.Submit();
            AgcDriver::GuestMemory::TagGpuLockThread(0x50000u + static_cast<std::uint32_t>(failAfter));
            ArmAllocationFailure(failAfter);
            try {
                recorder.Sync();
            } catch (const std::bad_alloc&) {
            }
            failed = DisarmAllocationFailure();
            Drain(recorder, what);
        }
        if (completions != 1) Fail(what + ", failing allocation " + std::to_string(failAfter) + ": the completion ran " + std::to_string(completions) + " times");
        if (!failed) break;
        ++cases;
    }
    AgcDriver::GuestMemory::TagGpuLockThread(tag);
    if (cases == 0) Fail(what + ": the sync made no allocation to fail");
    std::printf("%s: %zu allocations failed one at a time without ending the process\n", what.c_str(), cases);
#else
    static_cast<void>(context);
    std::printf("%s: skipped, the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds\n", what.c_str());
#endif
}

constexpr std::uint64_t LabelWord = 0x7f0000030000ull;
constexpr std::uint64_t ReadRange = 0x7f0000040000ull;

void FlipReadSweep(const Graphics::Context& context) {
    const std::string what = "a sync whose read record for the flip check runs out of memory";
#ifdef APS5_AGC_ALLOCATION_COUNT
    Require(Graphics::Recorder::FlipReadCheck(), "the flipread part runs with APS5_FLIP_READ_CHECK set");
    std::size_t cases = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        Require(failAfter < 4096, what + ": the allocation sweep did not end");
        const auto at = what + ", failing allocation " + std::to_string(failAfter);
        unsigned completions = 0;
        bool failed = false;
        std::size_t labels = 0;
        {
            Graphics::Recorder recorder(context, true);
            recorder.Activate();
            const std::uint32_t value = 1;
            recorder.NoteLabel(LabelWord, std::as_bytes(std::span(&value, 1)), 1, 0);
            recorder.NotePendingRead(ReadRange, 256, Graphics::Recorder::ReadKind::GpuCopy);
            recorder.NotePendingWrite(HeldWrite, 256);
            recorder.OnComplete([&] { ++completions; });
            recorder.Submit();
            ArmAllocationFailure(failAfter);
            try {
                recorder.Sync();
            } catch (const std::exception&) {
            }
            failed = DisarmAllocationFailure();
            Drain(recorder, at);
            labels = recorder.PendingLabels();
        }
        if (completions != 1) Fail(at + ": the completion ran " + std::to_string(completions) + " times");
        if (labels != 0) Fail(at + ": " + std::to_string(labels) + " label entries of the finished batch stayed in the table");
        if (!failed) break;
        ++cases;
    }
    if (cases == 0) Fail(what + ": the sync made no allocation to fail");
    std::printf("%s: %zu allocations failed one at a time, each batch finished with its completion and left the label table\n", what.c_str(), cases);
#else
    static_cast<void>(context);
    std::printf("%s: skipped, the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds\n", what.c_str());
#endif
}

void NonStandardCompletion(const Graphics::Context& context) {
    const std::string what = "a sync whose first completion throws a non-standard exception";
    unsigned later = 0;
    {
        Graphics::Recorder recorder(context, true);
        recorder.Activate();
        recorder.OnComplete([] { throw 7; });
        recorder.OnComplete([&] { ++later; });
        recorder.Submit();
        try {
            recorder.Sync();
        } catch (...) {
            Fail(what + ": the sync threw");
        }
        Drain(recorder, what);
    }
    if (later != 1) Fail(what + ": the later completion ran " + std::to_string(later) + " times");
    std::printf("%s: the later completion still ran\n", what.c_str());
}

void CompletionReportSweep(const Graphics::Context& context, bool unaligned) {
    const std::string what = unaligned ? "a sync whose unaligned-access completion failure is reported out of memory" : "a sync whose completion failure is reported out of memory";
#ifdef APS5_AGC_ALLOCATION_COUNT
    std::size_t cases = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        Require(failAfter < 4096, what + ": the allocation sweep did not end");
        const auto at = what + ", failing allocation " + std::to_string(failAfter);
        const std::string message = "the first completion failed with a message no short string holds";
        const auto instruction = static_cast<std::uint32_t>(0x7e000000u + failAfter);
        unsigned later = 0;
        bool threw = false;
        bool failed = false;
        {
            Graphics::Recorder recorder(context, true);
            recorder.Activate();
            if (unaligned) {
                const Graphics::BdaUnalignedAccess failure(message, instruction);
                recorder.OnComplete([failure] { throw failure; });
            } else {
                const std::runtime_error failure(message);
                recorder.OnComplete([failure] { throw failure; });
            }
            recorder.OnComplete([&] { ++later; });
            recorder.Submit();
            ArmAllocationFailure(failAfter);
            try {
                recorder.Sync();
            } catch (const std::exception&) {
                threw = true;
            }
            failed = DisarmAllocationFailure();
            Drain(recorder, at);
        }
        if (later != 1) Fail(at + ": the later completion ran " + std::to_string(later) + " times");
        if (!failed) {
            if (threw) Fail(what + " without a failure: the sync threw");
            break;
        }
        ++cases;
    }
    if (cases == 0) Fail(what + ": the sync made no allocation to fail");
    std::printf("%s: %zu allocations failed one at a time\n", what.c_str(), cases);
#else
    static_cast<void>(context);
    static_cast<void>(unaligned);
    std::printf("%s: skipped, the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds\n", what.c_str());
#endif
}

Graphics::Context WithoutDeviceAddresses(const Graphics::Context& context) {
    auto legacy = context;
    legacy.bufferDeviceAddress = false;
    return legacy;
}

void SampleReadFailure(const Graphics::Context& probed) {
    const std::string what = "a sync whose occlusion sample read fails";
    const auto legacy = WithoutDeviceAddresses(probed);
    unsigned completions = 0;
    std::size_t labels = 0;
    {
        Graphics::Recorder recorder(legacy, true);
        recorder.Activate();
        recorder.CountSamples();
        recorder.OpenBatch();
        const std::uint32_t value = 1;
        recorder.NoteLabel(LabelWord, std::as_bytes(std::span(&value, 1)), 1, 0);
        recorder.OnComplete([&] { ++completions; });
        recorder.Submit();
        failedQueryResults = 0;
        failQueryResults.store(true);
        try {
            recorder.Sync();
        } catch (const std::exception& error) {
            Fail(what + ": the sync failed: " + error.what());
        }
        failQueryResults.store(false);
        if (failedQueryResults.load() == 0) Fail(what + ": the sample read was not reached");
        labels = recorder.PendingLabels();
        Drain(recorder, what);
    }
    if (completions != 1) Fail(what + ": the completion ran " + std::to_string(completions) + " times");
    if (labels != 0) Fail(what + ": the finished batch's label entry stayed in the table");
    std::printf("%s: the batch finished with its completion, the samples were reported lost\n", what.c_str());
}

void SampleSweep(const Graphics::Context& context, bool segments) {
    const std::string what = segments ? "a sync finishing a batch with an occlusion segment pool" : "a sync finishing a batch counting occlusion samples";
#ifdef APS5_AGC_ALLOCATION_COUNT
    const auto counted = segments ? context : WithoutDeviceAddresses(context);
    std::size_t cases = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        Require(failAfter < 4096, what + ": the allocation sweep did not end");
        const auto at = what + ", failing allocation " + std::to_string(failAfter);
        unsigned completions = 0;
        bool failed = false;
        {
            Graphics::Recorder recorder(counted, true);
            recorder.Activate();
            recorder.CountSamples();
            if (Graphics::RecorderTestAccess::SegmentMode(recorder) != segments) {
                std::printf("%s: skipped, the device %s occlusion segments\n", what.c_str(), segments ? "has no" : "only takes");
                return;
            }
            if (segments) recorder.PrepareSampleSlot();
            else recorder.OpenBatch();
            recorder.OnComplete([&] { ++completions; });
            recorder.Submit();
            ArmAllocationFailure(failAfter);
            try {
                recorder.Sync();
            } catch (const std::exception&) {
            }
            failed = DisarmAllocationFailure();
            Drain(recorder, at);
        }
        if (completions != 1) Fail(at + ": the completion ran " + std::to_string(completions) + " times");
        if (!failed) break;
        ++cases;
    }
    if (cases == 0) Fail(what + ": the sync made no allocation to fail");
    std::printf("%s: %zu allocations failed one at a time without ending the process\n", what.c_str(), cases);
#else
    static_cast<void>(context);
    std::printf("%s: skipped, the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds\n", what.c_str());
#endif
}

struct Teardown {
    unsigned completions = 0;
    unsigned idles = 0;
    bool keptUntilProved = false;
    bool outlived = false;
    bool published = false;
    bool waiterReturned = false;
    bool segmented = false;
    bool handshake = true;
    unsigned queryReads = 0;
    std::uint64_t samplesBefore = 0;
    std::uint64_t samplesAfter = 0;
};

constexpr std::uint64_t PoisonedSampleCount = 0x5a5a5a5a5a5a5a5aull;
constexpr auto HandshakeBound = std::chrono::seconds(10);

std::uint64_t PublishedSamples(const Graphics::Context& context) {
    Graphics::Recorder reader(context, false);
    return reader.SamplesTotal();
}

Teardown HeldTeardown(const Graphics::Context& context, const Graphics::Context& probed, bool timeline, bool lost, bool samples) {
    Teardown outcome;
    Hold hold(context);
    ReleaseOnExit releaseLast{hold};
    std::weak_ptr<int> watch;
    IdleScript script;
    script.failing = 1;
    script.release = &hold;
    script.lost = lost;
    script.proved = [&] { outcome.keptUntilProved = !watch.expired(); };
    WaitProbe watched;
    std::thread waiter;
    std::mutex goMutex;
    std::condition_variable goChanged;
    bool go = false;
    outcome.samplesBefore = PublishedSamples(context);
    {
        Graphics::Recorder recorder(probed, timeline);
        recorder.Activate();
        if (samples) {
            recorder.CountSamples();
            outcome.segmented = Graphics::RecorderTestAccess::SegmentMode(recorder);
            if (!outcome.segmented) return outcome;
            recorder.PrepareSampleSlot();
            recorder.NoteSampledDraw(recorder.Commands());
            recorder.EndPassSamples();
        }
        watch = KeepSentinel(recorder, 4096);
        recorder.OnComplete([&] { ++outcome.completions; });
        recorder.NotePendingWrite(HeldWrite, 256);
        recorder.HoldNextSubmit(hold.semaphore, 1);
        const auto serial = recorder.SubmitAndEpoch();
        if (timeline) {
            waiter = std::thread([&] {
                {
                    std::unique_lock lock(goMutex);
                    goChanged.wait(lock, [&] { return go; });
                }
                try {
                    recorder.WaitSerial(serial);
                } catch (const std::exception&) {
                }
                outcome.waiterReturned = true;
                {
                    std::lock_guard lock(watched.mutex);
                    watched.returned = true;
                }
                watched.changed.notify_all();
            });
            watched.audited = waiter.get_id();
            probe.store(&watched);
            {
                std::lock_guard lock(goMutex);
                go = true;
            }
            goChanged.notify_all();
            std::unique_lock lock(watched.mutex);
            outcome.handshake = watched.changed.wait_for(lock, HandshakeBound, [&] { return watched.waiting || watched.returned; }) && watched.waiting;
            lock.unlock();
            if (!outcome.handshake) {
                hold.Release();
                waiter.join();
                probe.store(nullptr);
                return outcome;
            }
        }
        if (outcome.segmented) Graphics::RecorderTestAccess::SetSampleCounter(recorder, PoisonedSampleCount);
        failingThread.store(std::this_thread::get_id());
        idleSettled.store(false);
        failWaits.store(true);
        idleScript.store(&script);
        failedQueryResults = 0;
        failQueryResults.store(samples);
    }
    failQueryResults.store(false);
    outcome.queryReads = failedQueryResults.load();
    idleScript.store(nullptr);
    failWaits.store(false);
    failingThread.store({});
    probe.store(nullptr);
    if (waiter.joinable()) waiter.join();
    outcome.idles = script.calls;
    outcome.outlived = !watch.expired();
    outcome.published = Graphics::Recorder::SnapshotWriteOverlaps(HeldWrite, 256);
    outcome.samplesAfter = PublishedSamples(context);
    return outcome;
}

void TeardownAfterFailedSync(const Graphics::Context& context, const Graphics::Context& probed, bool timeline, bool lost, bool samples = false) {
    const std::string what = std::string("a recorder destroyed after its sync failed") + (timeline ? ", with a timeline waiter" : ", with batch fences") + (samples ? ", counting occlusion segments" : "") + (lost ? ", the device lost" : ", the device idle succeeding");
    const auto outcome = HeldTeardown(context, probed, timeline, lost, samples);
    if (samples && !outcome.segmented) {
        std::printf("%s: skipped, the device has no occlusion segments\n", what.c_str());
        return;
    }
    if (!outcome.handshake) {
        Fail(what + ": the timeline waiter returned before it waited for the held batch, or did not wait within " + std::to_string(HandshakeBound.count()) + " s");
        return;
    }
    if (samples && lost && outcome.queryReads != 0) Fail(what + ": the teardown read the occlusion samples of a lost device");
    if (samples && lost && outcome.samplesAfter != outcome.samplesBefore) Fail(what + ": the teardown published the sample counter of a lost device (" + std::to_string(outcome.samplesAfter) + ", was " + std::to_string(outcome.samplesBefore) + ")");
    if (samples && !lost && outcome.queryReads == 0) Fail(what + ": the teardown did not read the pending occlusion samples");
    if (outcome.idles != 2) Fail(what + ": the teardown made " + std::to_string(outcome.idles) + " device idles, not the failed one and its own");
    if (!outcome.keptUntilProved) Fail(what + ": the batch's objects were destroyed before a device idle proved the batch complete");
    if (outcome.outlived) Fail(what + ": the batch's objects outlived their recorder");
    if (outcome.published) Fail(what + ": the batch's writes stayed in the pending-write snapshot");
    if (outcome.completions != (lost ? 0u : 1u)) Fail(what + ": the completion ran " + std::to_string(outcome.completions) + " times");
    if (timeline && !outcome.waiterReturned) Fail(what + ": the timeline waiter did not return");
    std::printf("%s: the teardown finished the batch after its own device idle, %u completions\n", what.c_str(), outcome.completions);
}

void TeardownSubmittingDuringDrain(const Graphics::Context& context, const Graphics::Context& probed) {
    const std::string what = "a recorder destroyed after its sync failed, a completion submitting a batch during the drain";
    Marker marker(context);
    Hold hold(context);
    Hold late(context);
    IdleScript script;
    script.failing = 1;
    script.release = &hold;
    unsigned lateCompletions = 0;
    bool lateExecuted = false;
    {
        Graphics::Recorder recorder(probed, false);
        recorder.Activate();
        recorder.OnComplete([&] {
            RecordMarker(context, recorder, marker.buffer);
            recorder.OnComplete([&] {
                ++lateCompletions;
                lateExecuted = marker.Executed();
            });
            recorder.HoldNextSubmit(late.semaphore, 1);
            script.release = &late;
            recorder.Submit();
        });
        recorder.HoldNextSubmit(hold.semaphore, 1);
        recorder.Submit();
        failingThread.store(std::this_thread::get_id());
        idleSettled.store(false);
        failWaits.store(true);
        idleScript.store(&script);
    }
    idleScript.store(nullptr);
    failWaits.store(false);
    failingThread.store({});
    if (script.calls != 3) Fail(what + ": the teardown made " + std::to_string(script.calls) + " device idles, not the failed one and one for each round of the drain");
    if (lateCompletions != 1) Fail(what + ": the completion of the batch submitted during the drain ran " + std::to_string(lateCompletions) + " times");
    if (!lateExecuted) Fail(what + ": the batch submitted during the drain was finished before the GPU ran it");
    std::printf("%s: the later batch finished after a device idle that covered it\n", what.c_str());
}

void TeardownWithoutIdle(const Graphics::Context& probed) {
    IdleScript script;
    script.failing = 2;
    {
        Graphics::Recorder recorder(probed, false);
        recorder.Activate();
        KeepSentinel(recorder);
        recorder.Submit();
        failingThread.store(std::this_thread::get_id());
        idleSettled.store(false);
        failWaits.store(true);
        idleScript.store(&script);
    }
    idleScript.store(nullptr);
    failWaits.store(false);
    failingThread.store({});
    std::printf("the recorder teardown returned after %u failed device idles\n", script.calls);
}

int RunPart(const char* self, const char* part) {
#ifdef _WIN32
    const std::string command = "\"\"" + std::string(self) + "\" " + part + "\"";
#else
    const std::string command = "'" + std::string(self) + "' " + part;
#endif
    std::fflush(stdout);
    return std::system(command.c_str());
}

}

void DeviceTeardown(std::unique_ptr<AgcDriver::VulkanDevice>& device, bool lost) {
    const std::string what = lost ? "a device teardown whose idle found the device lost" : "a device teardown";
    unsigned completions = 0;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        auto* recorder = device->graphicsContext().recorder;
        Require(recorder != nullptr, what + ": the device has no recorder");
        recorder->NotePendingWrite(HeldWrite, 256);
        recorder->OnComplete([&completions] { ++completions; });
    }
    if (lost) AgcDriver::VulkanDevice::LoseDeviceAtTeardownForTest();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        device.reset();
    }
    const unsigned expected = lost ? 0u : 1u;
    if (completions != expected) Fail(what + ": the open batch's completion ran " + std::to_string(completions) + " times, not " + std::to_string(expected));
    std::printf("%s: the open batch's completion ran %u times\n", what.c_str(), completions);
}

int main(int argc, char** argv) {
    try {
        const std::string part = argc > 1 ? argv[1] : "submit";
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (const auto* active = Graphics::Recorder::Active(); active == nullptr || !active->HasTimeline()) {
            std::printf("skipped: the device has no timeline semaphores to hold a batch on the GPU\n");
            return VulkanTestSkipped;
        }
        if (part == "device_teardown" || part == "device_teardown_lost") {
            DeviceTeardown(device, part == "device_teardown_lost");
            for (const auto& failure : failures) std::cerr << failure << '\n';
            return failures.empty() ? 0 : 1;
        }
        std::unique_lock lock(AgcDriver::GuestMemory::GpuMutex(), std::defer_lock);
        if (part != "hook") lock.lock();
        const auto context = device->graphicsContext();
        bool ran = false;
        SetBatchFences(false);
        const auto probed = Probed(context);
        if (part == "submit" || part == "capture") {
            ran = true;
            Require(CaptureTracing() == (part == "capture"), "only the capture part runs with APS5_CAPTURE_TRACE set");
            Timed("submit sweep", [&] { SubmitSweep(context); });
            if (part == "submit") Timed("in-flight growth", [&] { InFlightGrowth(context); });
        }
        if (part == "finish") {
            ran = true;
            Timed("sync sweep", [&] { SyncSweep(probed); });
            Timed("nested finish", [&] { NestedFinish(context); });
            Timed("sample read failure", [&] { SampleReadFailure(probed); });
            Timed("non-standard completion", [&] { NonStandardCompletion(context); });
            Timed("completion report sweep", [&] { CompletionReportSweep(context, false); });
            Timed("unaligned completion report sweep", [&] { CompletionReportSweep(context, true); });
        }
        if (part == "retire") {
            ran = true;
            Timed("reserve retention", [&] { ReserveRetentionLimits(context); });
            Timed("retired depth sweep", [&] { RetiredDepthSweep(probed); });
        }
        if (part == "park") {
            ran = true;
            Timed("retired into a discarded batch", [&] { RetiredIntoDiscardedBatch(context); });
            Timed("held parked chain", [&] { HeldParkedChain(context, 64); });
            Timed("long parked chain", [&] { LongParkedChain(200000); });
        }
        if (part == "hook") {
            ran = true;
            Timed("new thread unlock", [] { NewThreadUnlock(); });
            Timed("unlock hook failure", [&] { UnlockHookFailure(context); });
        }
        if (part == "wait") {
            ran = true;
            Timed("failed wait, later batch", [&] { FailedWait(context, probed, true, false); });
            Timed("failed wait, no later batch", [&] { FailedWait(context, probed, false, false); });
            Timed("missing wait function", [&] { FailedWait(context, probed, true, true); });
            Timed("failed wait, idle proves completion", [&] { IdleProvedWait(probed); });
            Timed("device loss in a command batch", [&] { LossInCommandBatch(context, probed); });
        }
        if (part == "profile") {
            ran = true;
            Require(std::getenv("APS5_PROFILE_DRAW") != nullptr, "the profile part runs with APS5_PROFILE_DRAW set");
            Timed("profiled wait sweep", [&] { ProfiledWaitSweep(context); });
        }
        if (part == "flipread") {
            ran = true;
            Timed("flip read sweep", [&] { FlipReadSweep(context); });
        }
        if (part == "samples") {
            ran = true;
            Timed("sample sweep", [&] { SampleSweep(context, false); });
            Timed("segment sweep", [&] { SampleSweep(context, true); });
        }
        if (part == "teardown") {
            ran = true;
            Timed("teardown, fences", [&] { TeardownAfterFailedSync(context, probed, false, false); });
            Timed("teardown, device lost", [&] { TeardownAfterFailedSync(context, probed, false, true); });
            Timed("teardown, submit during the drain", [&] { TeardownSubmittingDuringDrain(context, probed); });
        }
        if (part == "teardown_samples") {
            ran = true;
            Timed("teardown, sample read failing", [&] { TeardownAfterFailedSync(context, probed, false, false, true); });
            Timed("teardown, device lost with samples", [&] { TeardownAfterFailedSync(context, probed, false, true, true); });
        }
        if (part == "teardown_waiter") {
            ran = true;
            Timed("teardown, timeline waiter", [&] { TeardownAfterFailedSync(context, probed, true, false); });
        }
        if (part == "teardown_fails") {
            ran = true;
            if (RunPart(argv[0], "teardown_fails_child") == 0) Fail("a recorder teardown that no device idle proved did not stop the process");
        }
        if (part == "teardown_fails_child") {
            ran = true;
            TeardownWithoutIdle(probed);
        }
        if (!ran) Fail("no test part is named " + part);
        for (const auto& failure : failures) std::cerr << failure << '\n';
        return failures.empty() ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
