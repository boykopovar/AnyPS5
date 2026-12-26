#include "prx/libSceAgcDriver/Graphics/include/DeferredDestruction.hpp"
#include "prx/libSceAgcDriver/Graphics/include/QueueSubmitter.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#ifdef APS5_AGC_ALLOCATION_COUNT
#include "AllocationCounter.hpp"
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <future>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace AgcDriver::Graphics {

struct RecorderTestAccess {
    static bool DeviceLost(const Recorder& recorder) { return recorder.deviceLost.load(); }
};

}

using namespace AgcDriver::Graphics;

namespace {

enum class Mode { Fenceless, Fenced, NoTimeline };

constexpr std::array<Mode, 3> Modes{Mode::Fenceless, Mode::Fenced, Mode::NoTimeline};

const char* Name(Mode mode) {
    return mode == Mode::Fenceless ? "fenceless" : mode == Mode::Fenced ? "fenced timeline" : "no timeline";
}

int failures = 0;

void Expect(Mode mode, bool condition, const std::string& what) {
    if (condition) return;
    std::fprintf(stderr, "FAIL (%s): %s\n", Name(mode), what.c_str());
    ++failures;
}

struct Entry {
    VkFence fence = VK_NULL_HANDLE;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    std::uint64_t signal = 0;
    bool held = false;
    bool done = false;
    bool handled = false;
};

struct MockDevice {
    std::uintptr_t next = 1;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue graphicsQueue = VK_NULL_HANDLE;
    std::thread::id owner;
    std::map<VkFence, bool> signaled;
    std::vector<Entry> queue;
    std::uint64_t timelineValue = 0;
    std::uint64_t fenceCreates = 0;
    std::uint64_t fenceStatusCalls = 0;
    std::uint64_t fenceWaits = 0;
    std::uint64_t counterReads = 0;
    std::uint64_t semaphoreWaits = 0;
    std::uint64_t submits = 0;
    std::uint64_t submitsWithFence = 0;
    std::uint64_t semaphoresCreated = 0;
    std::uint64_t semaphoresDestroyed = 0;
    std::uint64_t allocatedCommands = 0;
    std::uint64_t freedCommands = 0;
    std::uint64_t idleWaits = 0;
    std::uint64_t foreignWaits = 0;
    std::set<VkSemaphore> liveSemaphores;
    bool deadSemaphoreUsed = false;
    std::chrono::milliseconds foreignLinger{0};
    std::chrono::steady_clock::time_point foreignHeldUntil{};
    VkResult submitResult = VK_SUCCESS;
    VkResult createSemaphoreResult = VK_SUCCESS;
    VkResult waitResult = VK_SUCCESS;
    std::uint64_t waitFailures = std::numeric_limits<std::uint64_t>::max();
    VkResult watcherResult = VK_SUCCESS;
    VkResult pollResult = VK_SUCCESS;
    VkResult idleResult = VK_SUCCESS;
    VkResult queryResult = VK_SUCCESS;
    VkResult queueIdleResult = VK_SUCCESS;
    VkResult watcherWaitResult = VK_TIMEOUT;
    VkResult watcherCounterResult = VK_SUCCESS;
    VkResult waiterResult = VK_TIMEOUT;
    std::map<std::pair<VkQueryPool, std::uint32_t>, unsigned> queryWrites;
    std::uint64_t queryRewrites = 0;
    std::function<void()> beforeWaiterResult;
    bool lateHandlers = false;
    std::map<VkQueryPool, VkCommandBuffer> poolWriters;
    std::set<VkQueryPool> occlusionPools;
    std::uint64_t poolsCreated = 0;
    std::uint64_t timestamps = 0;
    std::uint64_t poolsDestroyed = 0;
    std::uint64_t poolsFreedEarly = 0;
};

thread_local bool unlockedWaiter = false;

MockDevice mock;
std::mutex mockLock;
thread_local bool flusherThread = false;

bool Owner() {
    return std::this_thread::get_id() == mock.owner;
}

bool WaitFails() {
    if (mock.waitResult == VK_SUCCESS || mock.waitFailures == 0) return false;
    --mock.waitFailures;
    return true;
}

void RunHandlers(Entry& entry) {
    entry.handled = true;
    if (entry.fence != VK_NULL_HANDLE) mock.signaled.at(entry.fence) = true;
}

void Finish(Entry& entry) {
    entry.done = true;
    if (entry.signal != 0) mock.timelineValue = std::max(mock.timelineValue, entry.signal);
    if (!mock.lateHandlers) RunHandlers(entry);
}

bool WriterUnhandled(VkQueryPool pool) {
    const auto writer = mock.poolWriters.find(pool);
    if (writer == mock.poolWriters.end()) return false;
    return std::any_of(mock.queue.begin(), mock.queue.end(), [&](const Entry& entry) { return entry.commands == writer->second && !entry.handled; });
}

void CompleteUntil(const std::function<bool(const Entry&)>& reached) {
    for (auto& entry : mock.queue) {
        if (entry.done) continue;
        if (entry.held) return;
        Finish(entry);
        if (reached(entry)) return;
    }
}

void Complete(std::size_t count) {
    std::lock_guard lock(mockLock);
    std::size_t remaining = count;
    CompleteUntil([&](const Entry&) { return --remaining == 0; });
}

void CompleteAll() {
    Complete(std::numeric_limits<std::size_t>::max());
}

void ReleaseHeld() {
    std::lock_guard lock(mockLock);
    for (auto& entry : mock.queue) entry.held = false;
}

VKAPI_ATTR VkResult VKAPI_CALL mockAllocateCommandBuffers(VkDevice, const VkCommandBufferAllocateInfo*, VkCommandBuffer* commands) {
    *commands = reinterpret_cast<VkCommandBuffer>(mock.next++);
    ++mock.allocatedCommands;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockFreeCommandBuffers(VkDevice, VkCommandPool, std::uint32_t count, const VkCommandBuffer*) {
    mock.freedCommands += count;
}

VKAPI_ATTR VkResult VKAPI_CALL mockCreateFence(VkDevice, const VkFenceCreateInfo*, const VkAllocationCallbacks*, VkFence* fence) {
    std::lock_guard lock(mockLock);
    *fence = reinterpret_cast<VkFence>(mock.next++);
    mock.signaled[*fence] = false;
    ++mock.fenceCreates;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockDestroyFence(VkDevice, VkFence fence, const VkAllocationCallbacks*) {
    std::lock_guard lock(mockLock);
    mock.signaled.erase(fence);
}

VKAPI_ATTR VkResult VKAPI_CALL mockGetFenceStatus(VkDevice, VkFence fence) {
    std::lock_guard lock(mockLock);
    ++mock.fenceStatusCalls;
    if (mock.pollResult != VK_SUCCESS) return mock.pollResult;
    return mock.signaled.at(fence) ? VK_SUCCESS : VK_NOT_READY;
}

VKAPI_ATTR VkResult VKAPI_CALL mockWaitForFences(VkDevice, std::uint32_t, const VkFence* fences, VkBool32, std::uint64_t) {
    std::lock_guard lock(mockLock);
    ++mock.fenceWaits;
    if (WaitFails()) return mock.waitResult;
    const auto fence = fences[0];
    if (!mock.signaled.at(fence)) CompleteUntil([&](const Entry& entry) { return entry.fence == fence; });
    for (auto& entry : mock.queue) {
        if (!entry.done) break;
        if (entry.handled) continue;
        RunHandlers(entry);
        if (entry.fence == fence) break;
    }
    return mock.signaled.at(fence) ? VK_SUCCESS : VK_TIMEOUT;
}

VKAPI_ATTR VkResult VKAPI_CALL mockResetFences(VkDevice, std::uint32_t count, const VkFence* fences) {
    std::lock_guard lock(mockLock);
    for (std::uint32_t index = 0; index < count; ++index) mock.signaled.at(fences[index]) = false;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockCreateSemaphore(VkDevice, const VkSemaphoreCreateInfo*, const VkAllocationCallbacks*, VkSemaphore* semaphore) {
    std::lock_guard lock(mockLock);
    if (mock.createSemaphoreResult != VK_SUCCESS) return mock.createSemaphoreResult;
    *semaphore = reinterpret_cast<VkSemaphore>(mock.next++);
    mock.liveSemaphores.insert(*semaphore);
    ++mock.semaphoresCreated;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockDestroySemaphore(VkDevice, VkSemaphore semaphore, const VkAllocationCallbacks*) {
    std::lock_guard lock(mockLock);
    mock.liveSemaphores.erase(semaphore);
    ++mock.semaphoresDestroyed;
}

VKAPI_ATTR VkResult VKAPI_CALL mockGetSemaphoreCounterValue(VkDevice, VkSemaphore semaphore, std::uint64_t* value) {
    std::lock_guard lock(mockLock);
    if (mock.liveSemaphores.count(semaphore) == 0) {
        mock.deadSemaphoreUsed = true;
        return VK_ERROR_DEVICE_LOST;
    }
    if (!Owner()) {
        *value = mock.timelineValue;
        return mock.watcherCounterResult;
    }
    ++mock.counterReads;
    if (mock.pollResult != VK_SUCCESS) return mock.pollResult;
    *value = mock.timelineValue;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockWaitSemaphores(VkDevice, const VkSemaphoreWaitInfo* info, std::uint64_t) {
    if (unlockedWaiter) {
        if (mock.beforeWaiterResult) mock.beforeWaiterResult();
        return mock.waiterResult;
    }
    if (!Owner()) {
        if (mock.watcherWaitResult != VK_TIMEOUT) return mock.watcherWaitResult;
        const auto deadline = std::chrono::steady_clock::now() + (flusherThread ? std::chrono::seconds(2) : std::chrono::seconds(0));
        std::optional<std::chrono::steady_clock::time_point> reached;
        for (;;) {
            {
                std::lock_guard lock(mockLock);
                if (mock.liveSemaphores.count(info->pSemaphores[0]) == 0) {
                    mock.deadSemaphoreUsed = true;
                    return VK_ERROR_DEVICE_LOST;
                }
                if (flusherThread) ++mock.foreignWaits;
                if (mock.watcherResult != VK_SUCCESS) return mock.watcherResult;
                if (mock.timelineValue >= info->pValues[0]) {
                    const auto now = std::chrono::steady_clock::now();
                    if (!reached) reached = now;
                    if (!flusherThread || (now >= mock.foreignHeldUntil && now - *reached >= mock.foreignLinger)) return VK_SUCCESS;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            if (std::chrono::steady_clock::now() >= deadline) return VK_TIMEOUT;
        }
    }
    std::lock_guard lock(mockLock);
    if (mock.liveSemaphores.count(info->pSemaphores[0]) == 0) {
        mock.deadSemaphoreUsed = true;
        return VK_ERROR_DEVICE_LOST;
    }
    ++mock.semaphoreWaits;
    if (WaitFails()) return mock.waitResult;
    const auto target = info->pValues[0];
    if (mock.timelineValue < target) CompleteUntil([&](const Entry& entry) { return entry.signal >= target; });
    return mock.timelineValue >= target ? VK_SUCCESS : VK_TIMEOUT;
}

VKAPI_ATTR VkResult VKAPI_CALL mockBeginCommandBuffer(VkCommandBuffer, const VkCommandBufferBeginInfo*) {
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockEndCommandBuffer(VkCommandBuffer) {
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockQueueSubmit(VkQueue, std::uint32_t, const VkSubmitInfo* submissions, VkFence fence) {
    std::lock_guard lock(mockLock);
    if (mock.submitResult != VK_SUCCESS) return mock.submitResult;
    Entry entry;
    entry.fence = fence;
    entry.commands = submissions[0].pCommandBuffers[0];
    entry.held = submissions[0].waitSemaphoreCount != 0;
    if (submissions[0].signalSemaphoreCount != 0) {
        const auto* timeline = static_cast<const VkTimelineSemaphoreSubmitInfoKHR*>(submissions[0].pNext);
        entry.signal = timeline->pSignalSemaphoreValues[0];
    }
    ++mock.submits;
    if (fence != VK_NULL_HANDLE) ++mock.submitsWithFence;
    mock.queue.push_back(entry);
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockDeviceWaitIdle(VkDevice) {
    std::lock_guard lock(mockLock);
    ++mock.idleWaits;
    if (mock.idleResult == VK_SUCCESS) CompleteUntil([](const Entry&) { return false; });
    return mock.idleResult;
}

VKAPI_ATTR VkResult VKAPI_CALL mockQueueWaitIdle(VkQueue) {
    return mock.queueIdleResult;
}

VKAPI_ATTR void VKAPI_CALL mockDestroyBuffer(VkDevice, VkBuffer, const VkAllocationCallbacks*) {}
VKAPI_ATTR void VKAPI_CALL mockFreeMemory(VkDevice, VkDeviceMemory, const VkAllocationCallbacks*) {}
VKAPI_ATTR void VKAPI_CALL mockCmdUpdateBuffer(VkCommandBuffer, VkBuffer, VkDeviceSize, VkDeviceSize, const void*) {}
VKAPI_ATTR void VKAPI_CALL mockCmdPipelineBarrier(VkCommandBuffer, VkPipelineStageFlags, VkPipelineStageFlags, VkDependencyFlags, std::uint32_t, const VkMemoryBarrier*, std::uint32_t, const VkBufferMemoryBarrier*, std::uint32_t, const VkImageMemoryBarrier*) {}
VKAPI_ATTR void VKAPI_CALL mockCmdBeginQuery(VkCommandBuffer commands, VkQueryPool pool, std::uint32_t, VkQueryControlFlags) {
    std::lock_guard lock(mockLock);
    mock.poolWriters[pool] = commands;
}

VKAPI_ATTR void VKAPI_CALL mockCmdEndQuery(VkCommandBuffer, VkQueryPool, std::uint32_t) {}

VKAPI_ATTR void VKAPI_CALL mockCmdResetQueryPool(VkCommandBuffer, VkQueryPool pool, std::uint32_t first, std::uint32_t count) {
    std::lock_guard lock(mockLock);
    for (std::uint32_t query = first; query < first + count; ++query) mock.queryWrites.erase({pool, query});
    if (WriterUnhandled(pool)) ++mock.poolsFreedEarly;
}

VKAPI_ATTR void VKAPI_CALL mockCmdWriteTimestamp(VkCommandBuffer commands, VkPipelineStageFlagBits, VkQueryPool pool, std::uint32_t query) {
    std::lock_guard lock(mockLock);
    mock.poolWriters[pool] = commands;
    if (++mock.queryWrites[{pool, query}] > 1) ++mock.queryRewrites;
    ++mock.timestamps;
}

VKAPI_ATTR VkResult VKAPI_CALL mockCreateQueryPool(VkDevice, const VkQueryPoolCreateInfo* info, const VkAllocationCallbacks*, VkQueryPool* pool) {
    std::lock_guard lock(mockLock);
    *pool = reinterpret_cast<VkQueryPool>(mock.next++);
    if (info->queryType == VK_QUERY_TYPE_OCCLUSION) mock.occlusionPools.insert(*pool);
    ++mock.poolsCreated;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockDestroyQueryPool(VkDevice, VkQueryPool pool, const VkAllocationCallbacks*) {
    std::lock_guard lock(mockLock);
    if (WriterUnhandled(pool)) ++mock.poolsFreedEarly;
    ++mock.poolsDestroyed;
}

VKAPI_ATTR VkResult VKAPI_CALL mockGetQueryPoolResults(VkDevice, VkQueryPool pool, std::uint32_t, std::uint32_t, std::size_t dataSize, void* data, VkDeviceSize, VkQueryResultFlags) {
    std::lock_guard lock(mockLock);
    if (mock.queryResult != VK_SUCCESS) return mock.queryResult;
    if (mock.occlusionPools.count(pool) == 0) return VK_NOT_READY;
    std::memset(data, 0, dataSize);
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockCmdCopyQueryPoolResults(VkCommandBuffer, VkQueryPool, std::uint32_t, std::uint32_t, VkBuffer, VkDeviceSize, VkDeviceSize, VkQueryResultFlags) {}
VKAPI_ATTR void VKAPI_CALL mockCmdBindPipeline(VkCommandBuffer, VkPipelineBindPoint, VkPipeline) {}
VKAPI_ATTR void VKAPI_CALL mockCmdPushConstants(VkCommandBuffer, VkPipelineLayout, VkShaderStageFlags, std::uint32_t, std::uint32_t, const void*) {}
VKAPI_ATTR void VKAPI_CALL mockCmdDispatch(VkCommandBuffer, std::uint32_t, std::uint32_t, std::uint32_t) {}

PFN_vkVoidFunction VKAPI_CALL mockProc(VkDevice, const char* name) {
    static const std::map<std::string_view, PFN_vkVoidFunction> table{
        {"vkAllocateCommandBuffers", reinterpret_cast<PFN_vkVoidFunction>(mockAllocateCommandBuffers)},
        {"vkFreeCommandBuffers", reinterpret_cast<PFN_vkVoidFunction>(mockFreeCommandBuffers)},
        {"vkCreateFence", reinterpret_cast<PFN_vkVoidFunction>(mockCreateFence)},
        {"vkDestroyFence", reinterpret_cast<PFN_vkVoidFunction>(mockDestroyFence)},
        {"vkGetFenceStatus", reinterpret_cast<PFN_vkVoidFunction>(mockGetFenceStatus)},
        {"vkWaitForFences", reinterpret_cast<PFN_vkVoidFunction>(mockWaitForFences)},
        {"vkResetFences", reinterpret_cast<PFN_vkVoidFunction>(mockResetFences)},
        {"vkCreateSemaphore", reinterpret_cast<PFN_vkVoidFunction>(mockCreateSemaphore)},
        {"vkDestroySemaphore", reinterpret_cast<PFN_vkVoidFunction>(mockDestroySemaphore)},
        {"vkGetSemaphoreCounterValueKHR", reinterpret_cast<PFN_vkVoidFunction>(mockGetSemaphoreCounterValue)},
        {"vkWaitSemaphoresKHR", reinterpret_cast<PFN_vkVoidFunction>(mockWaitSemaphores)},
        {"vkBeginCommandBuffer", reinterpret_cast<PFN_vkVoidFunction>(mockBeginCommandBuffer)},
        {"vkEndCommandBuffer", reinterpret_cast<PFN_vkVoidFunction>(mockEndCommandBuffer)},
        {"vkQueueSubmit", reinterpret_cast<PFN_vkVoidFunction>(mockQueueSubmit)},
        {"vkDeviceWaitIdle", reinterpret_cast<PFN_vkVoidFunction>(mockDeviceWaitIdle)},
        {"vkQueueWaitIdle", reinterpret_cast<PFN_vkVoidFunction>(mockQueueWaitIdle)},
        {"vkDestroyBuffer", reinterpret_cast<PFN_vkVoidFunction>(mockDestroyBuffer)},
        {"vkFreeMemory", reinterpret_cast<PFN_vkVoidFunction>(mockFreeMemory)},
        {"vkCmdUpdateBuffer", reinterpret_cast<PFN_vkVoidFunction>(mockCmdUpdateBuffer)},
        {"vkCmdPipelineBarrier", reinterpret_cast<PFN_vkVoidFunction>(mockCmdPipelineBarrier)},
        {"vkCmdBeginQuery", reinterpret_cast<PFN_vkVoidFunction>(mockCmdBeginQuery)},
        {"vkCmdEndQuery", reinterpret_cast<PFN_vkVoidFunction>(mockCmdEndQuery)},
        {"vkCmdResetQueryPool", reinterpret_cast<PFN_vkVoidFunction>(mockCmdResetQueryPool)},
        {"vkCmdWriteTimestamp", reinterpret_cast<PFN_vkVoidFunction>(mockCmdWriteTimestamp)},
        {"vkCreateQueryPool", reinterpret_cast<PFN_vkVoidFunction>(mockCreateQueryPool)},
        {"vkDestroyQueryPool", reinterpret_cast<PFN_vkVoidFunction>(mockDestroyQueryPool)},
        {"vkGetQueryPoolResults", reinterpret_cast<PFN_vkVoidFunction>(mockGetQueryPoolResults)},
        {"vkCmdCopyQueryPoolResults", reinterpret_cast<PFN_vkVoidFunction>(mockCmdCopyQueryPoolResults)},
        {"vkCmdBindPipeline", reinterpret_cast<PFN_vkVoidFunction>(mockCmdBindPipeline)},
        {"vkCmdPushConstants", reinterpret_cast<PFN_vkVoidFunction>(mockCmdPushConstants)},
        {"vkCmdDispatch", reinterpret_cast<PFN_vkVoidFunction>(mockCmdDispatch)},
    };
    const auto it = table.find(name);
    return it == table.end() ? nullptr : it->second;
}

Context mockContext(VkDriverId driver) {
    Context context{};
    context.device = mock.device = reinterpret_cast<VkDevice>(mock.next++);
    context.queue = mock.graphicsQueue = reinterpret_cast<VkQueue>(mock.next++);
    context.deviceProc = mockProc;
    context.queryBatchesNeedFence = QueryBatchesNeedFence(driver);
    return context;
}

void SetBatchFences(bool enabled) {
#ifdef _WIN32
    _putenv_s("APS5_BATCH_FENCES", enabled ? "1" : "");
#else
    if (enabled) setenv("APS5_BATCH_FENCES", "1", 1);
    else unsetenv("APS5_BATCH_FENCES");
#endif
}

std::array<std::byte, 0x20000> memory{};

std::uint64_t Address(int index) {
    return reinterpret_cast<std::uint64_t>(memory.data()) + 0x100u * static_cast<std::uint64_t>(index);
}

constexpr std::size_t Length = 0x100;

void Batch(Recorder& recorder, int index, bool hold = false) {
    recorder.NotePendingWrite(Address(index), Length);
    if (hold) recorder.HoldNextSubmit(reinterpret_cast<VkSemaphore>(std::uintptr_t{0xfeed}), 1);
    recorder.Submit();
}

bool Settled(const Recorder& recorder, int index) {
    return recorder.PendingWriteSettled(Address(index), Length);
}

void Begin(Mode mode) {
    mock = MockDevice{};
    mock.owner = std::this_thread::get_id();
    SetBatchFences(mode == Mode::Fenced);
}

std::unique_ptr<Recorder> Make(Mode mode, VkDriverId driver = VK_DRIVER_ID_MOLTENVK) {
    auto recorder = std::make_unique<Recorder>(mockContext(driver), mode != Mode::NoTimeline);
    SetBatchFences(false);
    Expect(mode, recorder->HasTimeline() == (mode != Mode::NoTimeline), "the recorder's timeline does not match its configuration");
    return recorder;
}

void ExpectNoLeaks(Mode mode) {
    Expect(mode, mock.signaled.empty(), "a batch fence outlived the recorder");
    Expect(mode, mock.allocatedCommands == mock.freedCommands, "a command buffer outlived the recorder");
    Expect(mode, mock.semaphoresCreated == mock.semaphoresDestroyed, "the timeline outlived the recorder");
    Expect(mode, !mock.deadSemaphoreUsed, "a timeline was read or waited on after it was destroyed");
}

std::string Count(std::uint64_t value) {
    return std::to_string(value);
}

void Configuration(Mode mode) {
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        const auto recorder = Make(mode);
        for (int index = 0; index < 20; ++index) {
            Batch(*recorder, index);
            if (index % 3 == 2) CompleteAll();
            recorder->Reap();
        }
        recorder->Sync();
        Expect(mode, recorder->Idle() && recorder->Submissions() == 20 && mock.submits == 20, "twenty batches were not all submitted and completed");
        if (mode == Mode::Fenceless) {
            Expect(mode, mock.fenceCreates == 0 && mock.submitsWithFence == 0, "fenceless batches made " + Count(mock.fenceCreates) + " fences and submitted " + Count(mock.submitsWithFence) + " with one");
            Expect(mode, mock.fenceStatusCalls == 0 && mock.fenceWaits == 0, "fenceless batches polled or waited on a fence");
        } else {
            Expect(mode, mock.fenceCreates != 0 && mock.submitsWithFence == mock.submits, "fenced batches were submitted without a fence of their own");
        }
    }
    ExpectNoLeaks(mode);
}

void ReapCost(Mode mode) {
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        const auto recorder = Make(mode);
        for (int index = 0; index < 8; ++index) Batch(*recorder, index);
        Complete(4);
        mock.counterReads = mock.fenceStatusCalls = 0;
        Expect(mode, !recorder->Reap() && recorder->InFlightBatches() == 4, "a reap with four of eight batches complete did not retire exactly four");
        if (mode == Mode::Fenceless) Expect(mode, mock.counterReads == 1 && mock.fenceStatusCalls == 0, "a fenceless reap made " + Count(mock.counterReads) + " timeline reads and " + Count(mock.fenceStatusCalls) + " fence queries, not one read");
        else Expect(mode, mock.counterReads == 0 && mock.fenceStatusCalls == 5, "a fenced reap made " + Count(mock.counterReads) + " timeline reads and " + Count(mock.fenceStatusCalls) + " fence queries, not five");
        CompleteAll();
        mock.counterReads = mock.fenceStatusCalls = 0;
        Expect(mode, Settled(*recorder, 7) && Settled(*recorder, 4) && Settled(*recorder, 5) && Settled(*recorder, 7), "completed batches are not settled");
        if (mode == Mode::Fenceless) Expect(mode, mock.counterReads == 1, "the settled queries made " + Count(mock.counterReads) + " timeline reads, not one for all four");
        else Expect(mode, mock.fenceStatusCalls == 4, "the settled queries made " + Count(mock.fenceStatusCalls) + " fence queries, not four");
        mock.counterReads = mock.fenceStatusCalls = 0;
        Expect(mode, recorder->Reap() && recorder->Idle(), "a reap with every batch complete did not retire them all");
        if (mode == Mode::Fenceless) Expect(mode, mock.counterReads == 0 && mock.fenceStatusCalls == 0, "a reap after a read that covered every batch read the timeline again");
        else Expect(mode, mock.fenceStatusCalls == 4, "a fenced reap made " + Count(mock.fenceStatusCalls) + " fence queries, not four");
        mock.counterReads = mock.fenceStatusCalls = 0;
        Expect(mode, recorder->Reap() && mock.counterReads == 0 && mock.fenceStatusCalls == 0, "a reap with nothing in flight queried the GPU");
    }
    ExpectNoLeaks(mode);
}

void HeldFirstBatch(Mode mode) {
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        const auto recorder = Make(mode);
        Batch(*recorder, 0, true);
        Batch(*recorder, 1);
        Batch(*recorder, 2);
        CompleteAll();
        Expect(mode, !recorder->Reap() && recorder->InFlightBatches() == 3, "a reap retired a batch behind a submission still waiting on its semaphore");
        Expect(mode, !Settled(*recorder, 0) && !Settled(*recorder, 1) && !Settled(*recorder, 2), "a batch behind a waiting submission counted as settled");
        Expect(mode, recorder->UnsignaledBatches() == 3, "batches behind a waiting submission were not all unsignaled");
        const auto info = recorder->DescribePendingWrite(Address(2), Length);
        Expect(mode, info.has_value() && !info->signaled && info->serial == 3, "the newest batch behind a waiting submission described as signaled");
        ReleaseHeld();
        CompleteAll();
        Expect(mode, Settled(*recorder, 0) && Settled(*recorder, 2) && recorder->UnsignaledBatches() == 0, "released batches are not settled");
        const auto done = recorder->DescribePendingWrite(Address(1), Length);
        Expect(mode, done.has_value() && done->signaled, "a completed batch described as unsignaled");
        Expect(mode, recorder->Reap() && recorder->Idle(), "a reap did not retire the released batches");
        Expect(mode, !recorder->DescribePendingWrite(Address(1), Length).has_value(), "a retired batch still describes a pending write");
    }
    ExpectNoLeaks(mode);
}

void PartialPrefix(Mode mode) {
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        const auto recorder = Make(mode);
        Batch(*recorder, 0);
        Batch(*recorder, 1);
        Batch(*recorder, 2, true);
        Batch(*recorder, 3);
        CompleteAll();
        Expect(mode, Settled(*recorder, 0) && Settled(*recorder, 1), "the batches ahead of a waiting submission are not settled");
        Expect(mode, !Settled(*recorder, 2) && !Settled(*recorder, 3), "the waiting submission or the batch behind it counted as settled");
        const auto ahead = recorder->DescribePendingWrite(Address(1), Length);
        Expect(mode, ahead.has_value() && ahead->signaled && ahead->serial == 2, "the newest batch ahead of a waiting submission did not describe as signaled");
        const auto held = recorder->DescribePendingWrite(Address(2), Length);
        Expect(mode, held.has_value() && !held->signaled && held->serial == 3, "the waiting submission described as signaled");
        Expect(mode, !recorder->Reap() && recorder->InFlightBatches() == 2, "a reap did not stop at the waiting submission");
        Expect(mode, !Settled(*recorder, 2) && !Settled(*recorder, 3) && recorder->UnsignaledBatches() == 2, "the batches from the waiting submission on are not unsignaled");
        ReleaseHeld();
        CompleteAll();
        Expect(mode, recorder->Reap() && recorder->Idle(), "a reap did not retire the rest once the submission was released");
    }
    ExpectNoLeaks(mode);
}

void TimelineWaits(Mode mode) {
    if (mode == Mode::NoTimeline) return;
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        const auto recorder = Make(mode);
        for (int index = 0; index < 5; ++index) Batch(*recorder, index, index == 3);
        recorder->WaitSerial(2);
        recorder->FinishUpTo(2);
        Expect(mode, recorder->InFlightBatches() == 3 && mock.semaphoreWaits == 1, "a wait for serial 2 and the completions up to it left " + Count(recorder->InFlightBatches()) + " batches in flight after " + Count(mock.semaphoreWaits) + " timeline waits");
        Expect(mode, mock.fenceWaits == (mode == Mode::Fenceless ? 0u : 2u), "the completions up to serial 2 made " + Count(mock.fenceWaits) + " fence waits");
        Expect(mode, Settled(*recorder, 0) && Settled(*recorder, 1) && !Settled(*recorder, 3), "the completions up to serial 2 changed what is settled beyond it");
        mock.semaphoreWaits = mock.fenceWaits = 0;
        recorder->SyncThrough(Address(2), Length, true);
        Expect(mode, recorder->InFlightBatches() == 2 && mock.semaphoreWaits == 1, "a sync through serial 3 left " + Count(recorder->InFlightBatches()) + " batches in flight after " + Count(mock.semaphoreWaits) + " timeline waits");
        Expect(mode, mock.fenceWaits == (mode == Mode::Fenceless ? 0u : 1u), "the sync through serial 3 made " + Count(mock.fenceWaits) + " fence waits");
        ReleaseHeld();
        recorder->Sync();
        Expect(mode, recorder->Idle(), "a sync left batches in flight");
    }
    ExpectNoLeaks(mode);
}

void LockedSyncThrough(Mode mode) {
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        const auto recorder = Make(mode);
        for (int index = 0; index < 4; ++index) Batch(*recorder, index, index == 3);
        recorder->SyncThrough(Address(1), Length, false);
        Expect(mode, recorder->InFlightBatches() == 2, "a sync through serial 2 left " + Count(recorder->InFlightBatches()) + " batches in flight");
        Expect(mode, !Settled(*recorder, 2) && !Settled(*recorder, 3), "a sync through serial 2 completed the batches beyond it");
        CompleteAll();
        Expect(mode, Settled(*recorder, 2) && !Settled(*recorder, 3), "the batch ahead of a waiting submission is not settled after the sync");
        ReleaseHeld();
        recorder->Sync();
        Expect(mode, recorder->Idle(), "a sync left batches in flight");
    }
    ExpectNoLeaks(mode);
}

void SubmitFailure(Mode mode) {
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        const auto recorder = Make(mode);
        Batch(*recorder, 0);
        recorder->Activate();
        Recorder::CountRecordedWork();
        mock.submitResult = VK_ERROR_OUT_OF_HOST_MEMORY;
        bool failed = false;
        try {
            Batch(*recorder, 1);
        } catch (const std::exception& error) {
            failed = std::string_view(error.what()).find("vkQueueSubmit recorder") != std::string_view::npos;
        }
        Expect(mode, failed, "a failed submission did not report its Vulkan failure");
        Expect(mode, Recorder::RecordedWorkSinceSubmit() == 0, "a failed submission kept the count of the work it dropped");
        Expect(mode, !recorder->Recording() && recorder->Submissions() == 1 && recorder->InFlightBatches() == 1 && mock.submits == 1, "a failed submission changed the batches in flight");
        mock.submitResult = VK_SUCCESS;
        Batch(*recorder, 2);
        if (mode != Mode::NoTimeline) Expect(mode, mock.queue.size() == 2 && mock.queue.back().signal == 2, "the submission after a failed one did not take the next serial");
        CompleteAll();
        Expect(mode, Settled(*recorder, 0) && Settled(*recorder, 2) && recorder->Reap() && recorder->Idle(), "the batches around a failed submission did not complete");
        if (mode == Mode::Fenceless) Expect(mode, mock.fenceCreates == 0, "a failed submission made a fence");
    }
    ExpectNoLeaks(mode);
}

void SubmitAllocationFailures(Mode mode) {
#ifdef APS5_AGC_ALLOCATION_COUNT
    const std::string what = "a submission whose allocations failed";
    Begin(mode);
    mock.queue.reserve(4096);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    constexpr int Batches = 140;
    std::array<unsigned, Batches> completions{};
    unsigned discarded = 0;
    std::size_t failed = 0;
    {
        const auto recorder = Make(mode);
        for (int index = 0; index < Batches; ++index) {
            recorder->NotePendingWrite(Address(index), Length);
            recorder->OnComplete([&completions, index] { ++completions[index]; });
            recorder->OnDiscard([&discarded] { ++discarded; });
            for (std::size_t failAfter = 0;; ++failAfter) {
                const auto inFlight = recorder->InFlightBatches();
                FailAllocationsAfter_nid_no_patch(failAfter);
                bool threw = false;
                try {
                    recorder->Submit();
                } catch (const std::bad_alloc&) {
                    threw = true;
                }
                const bool reached = !AllocationFailurePending_nid_no_patch();
                StopAllocationFailures_nid_no_patch();
                if (!threw) {
                    Expect(mode, !reached, what + ": batch " + Count(index) + " was submitted past its failed allocation " + Count(failAfter));
                    break;
                }
                ++failed;
                if (recorder->InFlightBatches() != inFlight) break;
                Expect(mode, recorder->Recording() && discarded == 0, what + ": batch " + Count(index) + " was dropped by its failed allocation " + Count(failAfter));
                if (!recorder->Recording()) break;
            }
        }
        CompleteAll();
        Expect(mode, recorder->Reap() && recorder->Idle(), what + ": the batches did not complete");
    }
    Expect(mode, failed != 0, what + ": no allocation of a submission failed");
    Expect(mode, discarded == 0, what + ": " + Count(discarded) + " batches were discarded");
    Expect(mode, std::all_of(completions.begin(), completions.end(), [](unsigned count) { return count == 1; }), what + ": a batch's completion did not run exactly once");
    ExpectNoLeaks(mode);
#else
    static_cast<void>(mode);
#endif
}

struct QueuedSubmits {
    QueuedSubmits() { RuntimeSwitches::Assign(RuntimeSwitch::AsyncSubmit, true); }
    ~QueuedSubmits() {
        QueueSubmitter::RetireDevice(mock.device);
        RuntimeSwitches::Assign(RuntimeSwitch::AsyncSubmit, false);
    }
    static void Drain() {
        if (auto* submitter = QueueSubmitter::Existing(mock.graphicsQueue)) submitter->Drain();
    }
};

void QueuedSubmitFailure(Mode mode, VkResult result, bool sync) {
    const std::string what = std::string(result == VK_ERROR_DEVICE_LOST ? "a queued submission that lost the device" : "a failed queued submission") + (sync ? " before a sync" : " before a teardown");
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    std::array<unsigned, 3> completed{};
    std::array<unsigned, 3> discarded{};
    {
        const QueuedSubmits queued;
        const auto recorder = Make(mode);
        for (int index = 0; index < 3; ++index) {
            if (index == 1) {
                QueuedSubmits::Drain();
                mock.submitResult = result;
            }
            recorder->OnComplete([&completed, index] { ++completed[index]; });
            recorder->OnDiscard([&discarded, index] { ++discarded[index]; });
            Batch(*recorder, index);
        }
        QueuedSubmits::Drain();
        Expect(mode, recorder->InFlightBatches() == 3 && mock.submits == 1, what + ": the batches behind it did not stay in flight");
        Expect(mode, !Settled(*recorder, 1) && !Settled(*recorder, 2), what + ": a batch that never reached the GPU counted as settled");
        if (sync) {
            for (std::size_t left = 2; left-- > 0;) {
                bool named = false;
                try {
                    recorder->Sync();
                } catch (const std::exception& error) {
                    named = std::string_view(error.what()).find("vkQueueSubmit recorder") != std::string_view::npos;
                }
                Expect(mode, named && recorder->InFlightBatches() == left, what + ": a sync did not report it on its own batch");
                Expect(mode, AgcDriver::Graphics::RecorderTestAccess::DeviceLost(*recorder) == (result == VK_ERROR_DEVICE_LOST), what + ": the sync that reported it did not note the device loss");
            }
        }
    }
    Expect(mode, completed == std::array<unsigned, 3>{1, 0, 0}, what + ": the completions ran " + Count(completed[0]) + ", " + Count(completed[1]) + " and " + Count(completed[2]) + " times");
    Expect(mode, discarded == std::array<unsigned, 3>{0, 1, 1}, what + ": the discard actions ran " + Count(discarded[0]) + ", " + Count(discarded[1]) + " and " + Count(discarded[2]) + " times");
    ExpectNoLeaks(mode);
}

void QueuedSubmitFailureSeenByWait(Mode mode, VkResult result, bool timed) {
    if (mode == Mode::NoTimeline) return;
    const std::string what = std::string(timed ? "a timed wait" : "a wait") + " for a batch whose queued submission " + (result == VK_ERROR_DEVICE_LOST ? "lost the device" : "failed");
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    unsigned completed = 0;
    unsigned discarded = 0;
    {
        const QueuedSubmits queued;
        const auto recorder = Make(mode);
        mock.submitResult = result;
        recorder->OnComplete([&completed] { ++completed; });
        recorder->OnDiscard([&discarded] { ++discarded; });
        Batch(*recorder, 0);
        QueuedSubmits::Drain();
        bool threw = false;
        try {
            if (timed) static_cast<void>(recorder->WaitSerialFor(1, 0));
            else recorder->WaitSerial(1);
        } catch (const std::exception&) {
            threw = true;
        }
        Expect(mode, threw, what + " did not report the failure");
        Expect(mode, AgcDriver::Graphics::RecorderTestAccess::DeviceLost(*recorder) == (result == VK_ERROR_DEVICE_LOST), what + ": the recorder's device loss does not match the failure");
    }
    Expect(mode, completed == 0 && discarded == 1, what + ": the batch completed " + Count(completed) + " times and was discarded " + Count(discarded) + " times");
    ExpectNoLeaks(mode);
}

void QueuedSubmitAllocationFailures(Mode mode) {
#ifdef APS5_AGC_ALLOCATION_COUNT
    const std::string what = "a queued submission whose allocations failed";
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    constexpr int Batches = 40;
    std::array<unsigned, Batches> completed{};
    unsigned discarded = 0;
    std::size_t failed = 0;
    {
        const QueuedSubmits queued;
        const auto recorder = Make(mode);
        for (int index = 0; index < Batches; ++index) {
            recorder->NotePendingWrite(Address(index), Length);
            recorder->OnComplete([&completed, index] { ++completed[index]; });
            recorder->OnDiscard([&discarded] { ++discarded; });
            for (std::size_t failAfter = 0; recorder->Recording(); ++failAfter) {
                FailAllocationsAfter_nid_no_patch(failAfter);
                try {
                    recorder->Submit();
                } catch (const std::bad_alloc&) {
                    ++failed;
                }
                StopAllocationFailures_nid_no_patch();
            }
        }
        recorder->Sync();
        Expect(mode, recorder->Idle(), what + ": a sync left batches in flight");
    }
    Expect(mode, failed != 0, what + ": no allocation of a submission failed");
    Expect(mode, discarded == 0 && std::ranges::all_of(completed, [](unsigned count) { return count == 1; }), what + ": a batch was dropped or did not complete exactly once");
    ExpectNoLeaks(mode);
#else
    static_cast<void>(mode);
#endif
}

void SubmitDrainFailure(Mode mode) {
    const std::string what = "a submission whose deferred destruction drain failed";
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    unsigned completed = 0;
    unsigned discarded = 0;
    auto context = mockContext(VK_DRIVER_ID_MOLTENVK);
    context.deviceProc = DeferDestructionToIdle(context.device, mockProc);
    {
        const auto recorder = std::make_unique<Recorder>(context, mode != Mode::NoTimeline);
        SetBatchFences(false);
        recorder->Activate();
        const auto destroyBuffer = context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer");
        for (std::uintptr_t index = 0; index < 512; ++index) destroyBuffer(context.device, reinterpret_cast<VkBuffer>(mock.next++), nullptr);
        recorder->NotePendingWrite(Address(0), Length);
        Recorder::CountRecordedWork();
        static_cast<void>(recorder->NoteGuestWork(recorder->Commands()));
        Recorder::NoteIdleProbe();
        recorder->OnComplete([&completed] { ++completed; });
        recorder->OnDiscard([&discarded] { ++discarded; });
        mock.queueIdleResult = VK_ERROR_OUT_OF_HOST_MEMORY;
        bool threw = false;
        try {
            recorder->Submit();
        } catch (const std::runtime_error&) {
            threw = true;
        }
        mock.queueIdleResult = VK_SUCCESS;
        Expect(mode, threw, what + ": the submission did not report the failed drain");
        Expect(mode, recorder->Recording() && discarded == 0 && recorder->InFlightBatches() == 0, what + ": the batch did not stay open");
        Expect(mode, Recorder::RecordedWorkSinceSubmit() == 1, what + ": the failed submission cleared the count of the work it left open");
        Expect(mode, Recorder::OpenGuestWork() == 1 && !Recorder::IdleProbeDue(1), what + ": the failed submission cleared the guest work or the idle probe of the batch it left open");
        recorder->Submit();
        Expect(mode, DeferredObjects(context.device) == 0, what + ": the submission after it left " + Count(DeferredObjects(context.device)) + " deferred destructions behind");
        Expect(mode, Recorder::RecordedWorkSinceSubmit() == 0, what + ": the submission after it kept the work count");
        Expect(mode, !Recorder::HasOpenWork(), what + ": the submission after it left open work marked");
        CompleteAll();
        Expect(mode, recorder->Reap() && recorder->Idle() && completed == 1 && discarded == 0, what + ": the batch submitted after it did not complete once");
        Expect(mode, mock.queryRewrites == 0, what + ": the batch's end timestamp was written " + Count(mock.queryRewrites + 1) + " times without a reset");
    }
    DestroyDeferredObjects(context.device);
    ExpectNoLeaks(mode);
}

void FailedWait(Mode mode, VkResult result, VkResult idle = VK_SUCCESS) {
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    std::array<unsigned, 2> completions{};
    {
        const auto recorder = Make(mode);
        for (int index = 0; index < 2; ++index) {
            recorder->OnComplete([&completions, index] { ++completions[index]; });
            Batch(*recorder, index);
        }
        mock.waitResult = result;
        mock.waitFailures = 1;
        mock.idleResult = idle;
        const bool lost = result == VK_ERROR_DEVICE_LOST;
        const bool proved = !lost && idle == VK_SUCCESS;
        const bool deviceLost = lost || idle == VK_ERROR_DEVICE_LOST;
        const std::string what = lost ? "a wait that lost the device" : proved ? "a failed wait that a device idle proved complete" : idle == VK_ERROR_DEVICE_LOST ? "a failed wait whose device idle lost the device" : "a failed wait whose device idle failed";
        bool threw = false;
        bool named = false;
        try {
            recorder->Sync();
        } catch (const std::exception& error) {
            threw = true;
            const auto operation = !lost ? "vkDeviceWaitIdle after recorder fence failure" : mode == Mode::Fenceless ? "vkWaitSemaphoresKHR recorder" : "vkWaitForFences recorder";
            named = std::string_view(error.what()).find(operation) != std::string_view::npos;
        }
        if (proved) {
            Expect(mode, !threw, what + " threw");
            Expect(mode, recorder->Idle() && !recorder->Recording(), what + " left " + Count(recorder->InFlightBatches()) + " batches in flight");
            Expect(mode, mock.idleWaits >= 1 && mock.idleWaits <= 2, what + " settled the device " + Count(mock.idleWaits) + " times, not at most once per batch");
            Expect(mode, Settled(*recorder, 1), what + ": the last batch did not count as settled");
        } else {
            const std::uint64_t kept = lost ? 1 : 2;
            Expect(mode, threw && named, what + " did not report its Vulkan failure");
            Expect(mode, recorder->InFlightBatches() == kept && !recorder->Recording(), what + " left " + Count(recorder->InFlightBatches()) + " batches in flight, not the " + Count(kept) + " no wait proved complete");
            Expect(mode, mock.idleWaits == (lost ? 0u : 1u), what + " settled the device " + Count(mock.idleWaits) + " times");
            Expect(mode, !Settled(*recorder, 1), what + ": a batch the GPU never completed counted as settled");
        }
        mock.waitResult = VK_SUCCESS;
        mock.idleResult = VK_SUCCESS;
        bool lossReported = false;
        for (int attempt = 0; attempt < 3 && !recorder->Idle(); ++attempt) {
            try {
                recorder->Sync();
            } catch (const std::exception&) {
                lossReported = true;
            }
        }
        Expect(mode, recorder->Idle(), what + ": a sync after it left batches in flight");
        Expect(mode, lossReported == deviceLost, what + (deviceLost ? ": a sync after the loss did not report it" : ": a sync after it threw"));
        const unsigned ran = deviceLost ? 0 : 1;
        Expect(mode, completions[0] == ran && completions[1] == ran, what + ": the batches' completions ran " + Count(completions[0]) + " and " + Count(completions[1]) + " times, not " + Count(ran) + " each");
        std::size_t missing = 0;
        const auto recorded = recorder->CompletedBatches(0, 2, missing).size();
        Expect(mode, recorded == (deviceLost ? 0u : 2u), what + ": " + Count(recorded) + " batches were recorded as completed");
    }
    ExpectNoLeaks(mode);
}

enum class Loss { Wait, Submit, SerialWait, Poll };

void TeardownAfterLoss(Mode mode, Loss loss) {
    if (loss == Loss::SerialWait && mode == Mode::NoTimeline) return;
    const std::string what = loss == Loss::Submit ? "a teardown after a submit lost the device" : loss == Loss::SerialWait ? "a teardown after a serial wait lost the device" : loss == Loss::Poll ? "a teardown after a poll lost the device" : "a teardown whose wait lost the device";
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    std::array<unsigned, 2> completions{};
    {
        const auto recorder = Make(mode);
        for (int index = 0; index < 2; ++index) {
            recorder->OnComplete([&completions, index] { ++completions[index]; });
            Batch(*recorder, index);
        }
        if (loss == Loss::Submit) {
            mock.submitResult = VK_ERROR_DEVICE_LOST;
            bool threw = false;
            try {
                Batch(*recorder, 2);
            } catch (const std::exception&) {
                threw = true;
            }
            Expect(mode, threw, what + ": the lost submission did not report its failure");
            mock.submitResult = VK_SUCCESS;
        } else if (loss == Loss::SerialWait) {
            mock.waitResult = VK_ERROR_DEVICE_LOST;
            bool threw = false;
            try {
                static_cast<void>(recorder->WaitSerialFor(1, 0));
            } catch (const std::exception&) {
                threw = true;
            }
            Expect(mode, threw, what + ": the lost wait did not report its failure");
            mock.waitResult = VK_SUCCESS;
        } else if (loss == Loss::Poll) {
            mock.pollResult = VK_ERROR_DEVICE_LOST;
            Expect(mode, !recorder->Reap(), what + ": a reap retired batches whose completion could not be read");
            mock.pollResult = VK_SUCCESS;
        } else {
            mock.waitResult = VK_ERROR_DEVICE_LOST;
        }
        mock.idleResult = VK_SUCCESS;
        mock.idleWaits = 0;
    }
    Expect(mode, mock.idleWaits == 1, what + " settled the device " + Count(mock.idleWaits) + " times");
    Expect(mode, completions[0] == 0 && completions[1] == 0, what + " ran the completions " + Count(completions[0]) + " and " + Count(completions[1]) + " times after the device reported success");
    ExpectNoLeaks(mode);
}

bool LossSeen(const Recorder& recorder) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!AgcDriver::Graphics::RecorderTestAccess::DeviceLost(recorder)) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::yield();
    }
    return true;
}

void TeardownAfterWatcherLoss(Mode mode, bool counter) {
    if (mode == Mode::NoTimeline) return;
    const std::string what = counter ? "a teardown after the progress watcher's counter read lost the device" : "a teardown after the progress watcher's wait lost the device";
    Begin(mode);
    mock.watcherWaitResult = counter ? VK_SUCCESS : VK_ERROR_DEVICE_LOST;
    mock.watcherCounterResult = counter ? VK_ERROR_DEVICE_LOST : VK_SUCCESS;
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    std::array<unsigned, 2> completions{};
    {
        const auto recorder = Make(mode);
        for (int index = 0; index < 2; ++index) {
            recorder->OnComplete([&completions, index] { ++completions[index]; });
            Batch(*recorder, index);
        }
        Expect(mode, LossSeen(*recorder), what + ": the recorder did not take the loss");
        mock.idleWaits = 0;
    }
    Expect(mode, mock.idleWaits == 1, what + " settled the device " + Count(mock.idleWaits) + " times");
    Expect(mode, completions[0] == 0 && completions[1] == 0, what + " ran the completions " + Count(completions[0]) + " and " + Count(completions[1]) + " times");
    ExpectNoLeaks(mode);
}

void TeardownAfterUnlockedWaitLoss(Mode mode) {
    if (mode == Mode::NoTimeline) return;
    const std::string what = "a teardown while a sync's unlocked wait lost the device";
    Begin(mode);
    auto& mutex = AgcDriver::GuestMemory::GpuMutex();
    std::mutex gate;
    std::condition_variable changed;
    bool waiting = false;
    bool relocked = false;
    bool waitThrew = false;
    std::array<unsigned, 2> completions{};
    std::unique_lock gpu(mutex);
    std::thread waiter;
    {
        const auto recorder = Make(mode);
        for (int index = 0; index < 2; ++index) {
            recorder->OnComplete([&completions, index] { ++completions[index]; });
            Batch(*recorder, index);
        }
        mock.waiterResult = VK_ERROR_DEVICE_LOST;
        mock.beforeWaiterResult = [&] {
            std::unique_lock lock(gate);
            waiting = true;
            changed.notify_all();
            changed.wait(lock, [&] { return relocked; });
        };
        auto* target = recorder.get();
        waiter = std::thread([&mutex, &waitThrew, target] {
            unlockedWaiter = true;
            std::lock_guard hold(mutex);
            try {
                target->SyncThrough(Address(1), Length, true);
            } catch (const std::exception&) {
                waitThrew = true;
            }
        });
        gpu.unlock();
        bool entered = false;
        {
            std::unique_lock lock(gate);
            entered = changed.wait_for(lock, std::chrono::seconds(10), [&] { return waiting; });
        }
        const auto release = [&] {
            {
                std::lock_guard lock(gate);
                relocked = true;
            }
            changed.notify_all();
        };
        if (!entered) {
            release();
            waiter.join();
        }
        gpu.lock();
        if (entered) release();
        Expect(mode, entered, what + ": the sync did not wait without the GPU mutex");
        Expect(mode, entered && LossSeen(*recorder), what + ": the recorder did not take the loss before the teardown");
        mock.idleWaits = 0;
    }
    gpu.unlock();
    if (waiter.joinable()) waiter.join();
    Expect(mode, waitThrew, what + ": the sync did not report the loss");
    Expect(mode, mock.idleWaits == 1, what + ": the teardown settled the device " + Count(mock.idleWaits) + " times");
    Expect(mode, completions[0] == 0 && completions[1] == 0, what + ": the teardown ran the completions " + Count(completions[0]) + " and " + Count(completions[1]) + " times");
    ExpectNoLeaks(mode);
}

void TeardownAfterDeferredDrainLoss(Mode mode) {
    const std::string what = "a teardown after a deferred destruction drain lost the device";
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    std::array<unsigned, 2> completions{};
    auto context = mockContext(VK_DRIVER_ID_MOLTENVK);
    context.deviceProc = DeferDestructionToIdle(context.device, mockProc);
    {
        const auto recorder = std::make_unique<Recorder>(context, mode != Mode::NoTimeline);
        SetBatchFences(false);
        for (int index = 0; index < 2; ++index) {
            recorder->OnComplete([&completions, index] { ++completions[index]; });
            Batch(*recorder, index);
        }
        const auto destroyBuffer = context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer");
        for (std::uintptr_t index = 0; index < 512; ++index) destroyBuffer(context.device, reinterpret_cast<VkBuffer>(mock.next++), nullptr);
        mock.queueIdleResult = VK_ERROR_DEVICE_LOST;
        Batch(*recorder, 2);
        mock.queueIdleResult = VK_SUCCESS;
        Expect(mode, DeferredObjects(context.device) == 0, what + ": the deferred objects were not drained");
        Expect(mode, AgcDriver::Graphics::RecorderTestAccess::DeviceLost(*recorder), what + ": the recorder did not take the loss");
        mock.idleWaits = 0;
    }
    DestroyDeferredObjects(context.device);
    Expect(mode, mock.idleWaits == 1, what + " settled the device " + Count(mock.idleWaits) + " times");
    Expect(mode, completions[0] == 0 && completions[1] == 0, what + " ran the completions " + Count(completions[0]) + " and " + Count(completions[1]) + " times");
    ExpectNoLeaks(mode);
}

void TeardownAfterHelperBatchDrainLoss(Mode mode) {
    const std::string what = "a teardown after a helper batch's deferred destruction drain lost the device";
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    std::array<unsigned, 2> completions{};
    auto context = mockContext(VK_DRIVER_ID_MOLTENVK);
    context.deviceProc = DeferDestructionToIdle(context.device, mockProc);
    {
        const auto recorder = std::make_unique<Recorder>(context, mode != Mode::NoTimeline);
        context.recorder = recorder.get();
        SetBatchFences(false);
        for (int index = 0; index < 2; ++index) {
            recorder->OnComplete([&completions, index] { ++completions[index]; });
            Batch(*recorder, index);
        }
        const auto destroyBuffer = context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer");
        for (std::uintptr_t index = 0; index < 512; ++index) destroyBuffer(context.device, reinterpret_cast<VkBuffer>(mock.next++), nullptr);
        mock.queueIdleResult = VK_ERROR_DEVICE_LOST;
        {
            AgcDriver::Graphics::CommandBatch helper(context);
            const auto submits = mock.submits;
            bool refused = false;
            try {
                helper.Submit();
            } catch (const std::runtime_error&) {
                refused = true;
            }
            mock.queueIdleResult = VK_SUCCESS;
            Expect(mode, refused && mock.submits == submits, what + ": the helper batch was submitted to the lost device");
        }
        Expect(mode, DeferredObjects(context.device) == 0, what + ": the deferred objects were not drained");
        Expect(mode, AgcDriver::Graphics::RecorderTestAccess::DeviceLost(*recorder), what + ": the recorder did not take the loss");
        mock.idleWaits = 0;
    }
    context.recorder = nullptr;
    DestroyDeferredObjects(context.device);
    Expect(mode, mock.idleWaits == 1, what + " settled the device " + Count(mock.idleWaits) + " times");
    Expect(mode, completions[0] == 0 && completions[1] == 0, what + " ran the completions " + Count(completions[0]) + " and " + Count(completions[1]) + " times");
    ExpectNoLeaks(mode);
}

void TeardownLosingInCompletion(Mode mode) {
    const std::string what = "a teardown whose completion lost the device";
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    std::array<unsigned, 3> completions{};
    {
        const auto recorder = Make(mode);
        auto* self = recorder.get();
        recorder->OnComplete([&completions, self] {
            ++completions[0];
            mock.submitResult = VK_ERROR_DEVICE_LOST;
            Batch(*self, 4);
        });
        recorder->OnComplete([&completions] { ++completions[1]; });
        Batch(*recorder, 0);
        recorder->OnComplete([&completions] { ++completions[2]; });
        Batch(*recorder, 1);
    }
    Expect(mode, completions[0] == 1 && completions[1] == 0 && completions[2] == 0, what + " ran the completions " + Count(completions[0]) + ", " + Count(completions[1]) + " and " + Count(completions[2]) + " times, not 1, 0 and 0");
    ExpectNoLeaks(mode);
}

void QueryLossAfterWait(Mode mode) {
    const std::string what = "a sync whose batch stamp read lost the device after the wait";
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    unsigned completed = 0;
    std::array<unsigned, 2> discarded{};
    bool threw = false;
    {
        const auto recorder = Make(mode);
        recorder->OnComplete([&completed] { ++completed; });
        recorder->OnDiscard([&discarded] { ++discarded[0]; });
        Batch(*recorder, 0);
        recorder->OnDiscard([&discarded] { ++discarded[1]; });
        Batch(*recorder, 1);
        mock.queryResult = VK_ERROR_DEVICE_LOST;
        try {
            recorder->Sync();
        } catch (const std::exception& error) {
            threw = std::string_view(error.what()).find("Vulkan result -4") != std::string_view::npos;
        }
        Expect(mode, threw, what + " did not report the loss");
        Expect(mode, completed == 0 && discarded[0] == 1, what + " ran its completion " + Count(completed) + " times and its discard " + Count(discarded[0]) + " times, not 0 and 1");
    }
    Expect(mode, discarded[1] == 1, what + ": a later batch with only a discard action ran it " + Count(discarded[1]) + " times at the teardown, not once");
    ExpectNoLeaks(mode);
}

void TeardownWithUnsubmittedBatch(Mode mode) {
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    unsigned discarded = 0;
    unsigned lateDiscarded = 0;
    unsigned completed = 0;
    {
        const auto recorder = Make(mode);
        auto* self = recorder.get();
        recorder->OnComplete([self, &lateDiscarded] {
            self->OpenBatch();
            self->OnDiscard([&lateDiscarded] { ++lateDiscarded; });
        });
        Batch(*recorder, 0);
        recorder->OpenBatch();
        recorder->OnComplete([&completed] { ++completed; });
        recorder->OnDiscard([&discarded] { ++discarded; });
        recorder->DeferDispatchBarrier(1, {}, {});
        recorder->AfterRun([](Recorder&) { throw std::runtime_error("injected failure after a dispatch run"); });
    }
    Expect(mode, discarded == 1, "a teardown whose sync failed before submitting the open batch ran its discard actions " + Count(discarded) + " times");
    Expect(mode, completed == 0, "a teardown whose sync failed before submitting the open batch ran its completion");
    Expect(mode, lateDiscarded == 1, "a teardown discarded the batch a completion opened during its drain " + Count(lateDiscarded) + " times");
    ExpectNoLeaks(mode);
}

void FailedPoll(Mode mode) {
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        const auto recorder = Make(mode);
        Batch(*recorder, 0);
        Batch(*recorder, 1);
        CompleteAll();
        mock.pollResult = VK_ERROR_DEVICE_LOST;
        Expect(mode, !recorder->Reap() && recorder->InFlightBatches() == 2, "a reap retired batches whose completion could not be read");
        Expect(mode, !Settled(*recorder, 0) && !Settled(*recorder, 1) && recorder->UnsignaledBatches() == 2, "batches whose completion could not be read counted as settled");
        mock.pollResult = VK_SUCCESS;
        Expect(mode, Settled(*recorder, 1) && recorder->Reap() && recorder->Idle(), "the batches were not retired once their completion could be read");
    }
    ExpectNoLeaks(mode);
}

void TimelineCreationFails() {
    const auto mode = Mode::NoTimeline;
    Begin(mode);
    mock.createSemaphoreResult = VK_ERROR_OUT_OF_HOST_MEMORY;
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        Recorder recorder(mockContext(VK_DRIVER_ID_MOLTENVK), true);
        Expect(mode, !recorder.HasTimeline(), "a recorder whose timeline failed to create still reports one");
        for (int index = 0; index < 3; ++index) Batch(recorder, index);
        Expect(mode, mock.fenceCreates != 0 && mock.submitsWithFence == mock.submits, "batches without a timeline were submitted without a fence");
        Complete(2);
        Expect(mode, !recorder.Reap() && recorder.InFlightBatches() == 1, "a reap without a timeline did not retire the two completed batches");
        recorder.Sync();
        Expect(mode, recorder.Idle(), "a sync without a timeline left batches in flight");
    }
    ExpectNoLeaks(mode);
}

std::vector<std::string> Walk(Mode mode) {
    std::vector<std::string> trace;
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        const auto recorder = Make(mode);
        std::uint32_t state = 20260101;
        const auto next = [&](std::uint32_t bound) {
            state = state * 1664525u + 1013904223u;
            return (state >> 16) % bound;
        };
        int submitted = 0;
        for (int step = 0; step < 400; ++step) {
            std::string line;
            switch (next(8)) {
            case 0:
            case 1:
            case 2:
                if (submitted < 120) Batch(*recorder, submitted++, next(5) == 0);
                line = "submit";
                break;
            case 3:
            case 4:
                Complete(1 + next(3));
                line = "complete";
                break;
            case 5:
                ReleaseHeld();
                line = "release";
                break;
            case 6:
                line = std::string("reap ") + (recorder->Reap() ? "idle" : "busy");
                break;
            default:
                if (next(4) == 0) {
                    ReleaseHeld();
                    recorder->Sync();
                    line = "sync";
                } else {
                    line = "skip";
                }
                break;
            }
            line += " flight=" + std::to_string(recorder->InFlightBatches()) + " unsignaled=" + std::to_string(recorder->UnsignaledBatches()) + " settled=";
            for (int index = std::max(0, submitted - 12); index < submitted; ++index) line += Settled(*recorder, index) ? '1' : '0';
            trace.push_back(line);
        }
        ReleaseHeld();
        recorder->Sync();
        Expect(mode, recorder->Idle(), "the walk left batches in flight");
    }
    ExpectNoLeaks(mode);
    return trace;
}

void ThreadExitWhileArmed() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    const int before = ArmedAllocationThreads_nid_no_patch();
    std::thread counting([] { BeginAllocationCount_nid_no_patch(); });
    counting.join();
    std::thread failing([] { FailAllocationsAfter_nid_no_patch(1000); });
    failing.join();
    std::thread both([] {
        BeginAllocationCount_nid_no_patch();
        FailAllocationsAfter_nid_no_patch(1000);
    });
    both.join();
    const int after = ArmedAllocationThreads_nid_no_patch();
    if (after != before) {
        std::fprintf(stderr, "FAIL: threads that exited while counting or failing left %d armed allocation hooks\n", after - before);
        ++failures;
    }
#endif
}

void BusyCheckFollowsTheWatcher() {
    const auto mode = Mode::Fenceless;
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        auto recorder = Make(mode);
        Batch(*recorder, 0);
        Batch(*recorder, 1);
        mock.counterReads = 0;
        Expect(mode, recorder->SubmittedWorkRunning() && mock.counterReads == 0, "two unfinished batches did not count as running without a timeline read");
        Complete(1);
        Expect(mode, recorder->SubmittedWorkRunning() && mock.counterReads == 0, "a finished first batch hid the unfinished last one");
        Complete(1);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (recorder->SubmittedWorkRunning() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        Expect(mode, !recorder->SubmittedWorkRunning() && mock.counterReads == 0, "the finished last batch was not seen through the progress watcher without a timeline read");
        Expect(mode, recorder->Reap() && recorder->Idle(), "the finished batches were not retired");
    }
    ExpectNoLeaks(mode);
}

void WatcherReportsDeviceLoss() {
    const auto mode = Mode::Fenceless;
    Begin(mode);
    mock.watcherResult = VK_ERROR_DEVICE_LOST;
    std::atomic<bool> entered{false};
    std::atomic<bool> finish{false};
    std::atomic<bool> removed{false};
    std::atomic<int> reports{0};
    SetDeviceLostHook([&] {
        entered.store(true);
        while (!finish.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        reports.fetch_add(1);
    });
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        auto recorder = Make(mode);
        Batch(*recorder, 0);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!entered.load() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        Expect(mode, entered.load(), "a device loss seen only by the progress watcher was not reported");
        std::thread remover([&removed] {
            SetDeviceLostHook({});
            removed.store(true);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        Expect(mode, !removed.load(), "the device-lost hook was removed while the watcher was running it");
        finish.store(true);
        remover.join();
        Expect(mode, reports.load() == 1, "the report the watcher started did not run once to its end");
        CompleteAll();
        bool threw = false;
        try {
            recorder->Sync();
        } catch (const std::exception& error) {
            threw = std::string_view(error.what()).find("Vulkan result -4") != std::string_view::npos;
        }
        Expect(mode, threw, "the sync after the watcher saw the device loss did not report the loss");
        Expect(mode, recorder->Idle(), "the sync after the watcher stopped left a batch in flight");
    }
    ExpectNoLeaks(mode);
}

void WalksAgree() {
    const auto reference = Walk(Mode::NoTimeline);
    for (const auto mode : {Mode::Fenceless, Mode::Fenced}) {
        const auto trace = Walk(mode);
        std::size_t step = 0;
        while (step < trace.size() && step < reference.size() && trace[step] == reference[step]) ++step;
        Expect(mode, step == reference.size() && trace.size() == reference.size(), "the walk of random submissions and completions diverged from the fence-only recorder at step " + std::to_string(step) + (step < trace.size() ? ": " + trace[step] + " against " + (step < reference.size() ? reference[step] : std::string("nothing")) : std::string()));
    }
}

void SampleQueryPoolsOutliveLateHandlers() {
    const auto mode = Mode::Fenceless;
    Begin(mode);
    mock.lateHandlers = true;
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        const auto recorder = Make(mode);
        recorder->CountSamples();
        Batch(*recorder, 0);
        CompleteAll();
        recorder->Reap();
        Expect(mode, !Settled(*recorder, 0), "a batch with an occlusion query retired when the timeline reached it, before the completion handlers that finish its queries ran");
        Batch(*recorder, 1);
        CompleteAll();
        recorder->Sync();
        Expect(mode, recorder->Idle() && Settled(*recorder, 0) && Settled(*recorder, 1), "the sync did not retire the batches with an occlusion query");
    }
    Expect(mode, mock.occlusionPools.size() != 0, "the batches with an occlusion query made no occlusion pool");
    Expect(mode, mock.poolsFreedEarly == 0, Count(mock.poolsFreedEarly) + " query pools were reset or destroyed before the completion handlers of the batch that wrote them ran");
    Expect(mode, mock.poolsDestroyed == mock.poolsCreated, "an occlusion pool outlived the recorder");
    ExpectNoLeaks(mode);
}

void SampleQueryBatchesNeedNoFenceOffMoltenVk() {
    const auto mode = Mode::Fenceless;
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        const auto recorder = Make(mode, VK_DRIVER_ID_MESA_RADV);
        recorder->CountSamples();
        Batch(*recorder, 0);
        CompleteAll();
        recorder->Reap();
        Expect(mode, Settled(*recorder, 0), "the timeline alone did not retire a batch with an occlusion query on a driver other than MoltenVK");
        recorder->Sync();
        Expect(mode, recorder->Idle(), "the sync left a batch with an occlusion query in flight on a driver other than MoltenVK");
    }
    Expect(mode, mock.occlusionPools.size() != 0, "the batches with an occlusion query made no occlusion pool");
    Expect(mode, mock.fenceCreates == 0 && mock.submitsWithFence == 0, "a batch with an occlusion query made " + Count(mock.fenceCreates) + " fences and was submitted " + Count(mock.submitsWithFence) + " times with one on a driver other than MoltenVK");
    Expect(mode, mock.fenceStatusCalls == 0 && mock.fenceWaits == 0, "a batch with an occlusion query polled or waited on a fence on a driver other than MoltenVK");
    ExpectNoLeaks(mode);
}

void TimestampPoolsOutliveLateHandlers() {
    const auto mode = Mode::Fenceless;
    Begin(mode);
    mock.lateHandlers = true;
    Recorder::RequestBatchStamps();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        const auto recorder = Make(mode);
        Batch(*recorder, 0);
        CompleteAll();
        recorder->Reap();
        Expect(mode, !Settled(*recorder, 0), "a batch with timestamps retired when the timeline reached it, before the completion handlers that finish its queries ran");
        Batch(*recorder, 1);
        CompleteAll();
        recorder->Sync();
        Expect(mode, recorder->Idle() && Settled(*recorder, 0) && Settled(*recorder, 1), "the sync did not retire the batches with timestamps");
    }
    Expect(mode, mock.poolsCreated != 0, "the batches with timestamps made no query pool");
    Expect(mode, mock.poolsFreedEarly == 0, Count(mock.poolsFreedEarly) + " timestamp pools were reset or destroyed before the completion handlers of the batch that wrote them ran");
    Expect(mode, mock.poolsDestroyed == mock.poolsCreated, "a timestamp pool outlived the recorder");
    ExpectNoLeaks(mode);
}

void FailedFenceWaitAfterTimeline() {
    const auto mode = Mode::Fenceless;
    Begin(mode);
    mock.lateHandlers = true;
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        const auto recorder = Make(mode);
        Batch(*recorder, 0);
        CompleteAll();
        recorder->Reap();
        mock.waitResult = VK_ERROR_DEVICE_LOST;
        bool failed = false;
        try {
            recorder->Sync();
        } catch (const std::exception& error) {
            failed = std::string_view(error.what()).find("vkWaitForFences recorder") != std::string_view::npos;
        }
        Expect(mode, failed, "a failed fence wait after the timeline reached a batch with timestamps was not reported as vkWaitForFences");
        mock.waitResult = VK_SUCCESS;
        recorder->Sync();
        Expect(mode, recorder->Idle(), "a sync after a failed fence wait left batches in flight");
    }
    ExpectNoLeaks(mode);
}

void ExpectQueryBatchKept(Mode mode, const std::string& what) {
    Expect(mode, mock.signaled.size() == 1, what + ": " + Count(mock.signaled.size()) + " fences outlived the recorder, not the one of the batch whose fence wait failed");
    Expect(mode, mock.allocatedCommands == mock.freedCommands + 1, what + ": " + Count(mock.allocatedCommands - mock.freedCommands) + " command buffers outlived the recorder, not the one of the batch whose fence wait failed");
    Expect(mode, mock.poolsDestroyed < mock.poolsCreated, what + ": the timestamp pool of the batch whose fence wait failed was destroyed");
    Expect(mode, mock.semaphoresCreated == mock.semaphoresDestroyed, what + ": the timeline outlived the recorder");
}

void TimestampPoolsOutliveTeardownAfterFailedSync(bool fenceFails) {
    const auto mode = Mode::Fenceless;
    const std::string what = fenceFails ? "a teardown after a failed sync whose fence wait after the device idle failed" : "a teardown after a failed sync, with the timeline past a batch whose completion handlers had not run";
    Begin(mode);
    mock.lateHandlers = true;
    Recorder::RequestBatchStamps();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        const auto recorder = Make(mode);
        Batch(*recorder, 0);
        CompleteAll();
        recorder->OpenBatch();
        recorder->DeferDispatchBarrier(1, {}, {});
        recorder->AfterRun([](Recorder&) { throw std::runtime_error("injected failure after a dispatch run"); });
        if (fenceFails) mock.waitResult = VK_ERROR_OUT_OF_HOST_MEMORY;
        mock.fenceWaits = 0;
        mock.idleWaits = 0;
    }
    Expect(mode, mock.submitsWithFence == 1, what + ": the batch with timestamps was not submitted with a fence");
    Expect(mode, mock.idleWaits == 1, what + " settled the device " + Count(mock.idleWaits) + " times");
    Expect(mode, mock.fenceWaits == 1, what + " waited " + Count(mock.fenceWaits) + " times on the batch's fence after the device idle, not once");
    Expect(mode, mock.poolsFreedEarly == 0, what + ": " + Count(mock.poolsFreedEarly) + " timestamp pools were reset or destroyed before the completion handlers of the batch that wrote them ran");
    if (fenceFails) {
        ExpectQueryBatchKept(mode, what);
        return;
    }
    Expect(mode, mock.poolsDestroyed == mock.poolsCreated, what + ": a timestamp pool outlived the recorder");
    ExpectNoLeaks(mode);
}

void TimestampPoolsOutliveIdleAfterFailedWait(bool fenceFails) {
    const auto mode = Mode::Fenceless;
    const std::string what = fenceFails ? "a sync whose fence wait failed and whose fence wait after the device idle failed too" : "a sync whose fence wait failed, with the timeline past a batch whose completion handlers had not run";
    Begin(mode);
    mock.lateHandlers = true;
    Recorder::RequestBatchStamps();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        const auto recorder = Make(mode);
        Batch(*recorder, 0);
        CompleteAll();
        mock.waitResult = VK_ERROR_OUT_OF_HOST_MEMORY;
        mock.waitFailures = fenceFails ? 2 : 1;
        mock.fenceWaits = 0;
        bool threw = false;
        bool named = false;
        try {
            recorder->Sync();
        } catch (const std::exception& error) {
            threw = true;
            named = std::string_view(error.what()).find("vkWaitForFences recorder after vkDeviceWaitIdle") != std::string_view::npos;
        }
        Expect(mode, mock.idleWaits == 1, what + " settled the device " + Count(mock.idleWaits) + " times");
        Expect(mode, mock.fenceWaits == 2, what + " waited " + Count(mock.fenceWaits) + " times on the batch's fence, not once before the device idle and once after it");
        if (fenceFails) Expect(mode, threw && named, what + " did not report the failed fence wait after the device idle");
        else Expect(mode, !threw && Settled(*recorder, 0), what + " did not retire the batch once its fence signaled");
        Expect(mode, recorder->Idle(), what + " left the batch in flight");
        mock.waitResult = VK_SUCCESS;
    }
    Expect(mode, mock.submitsWithFence == 1, what + ": the batch with timestamps was not submitted with a fence");
    Expect(mode, mock.poolsFreedEarly == 0, what + ": " + Count(mock.poolsFreedEarly) + " timestamp pools were reset or destroyed before the completion handlers of the batch that wrote them ran");
    if (fenceFails) {
        ExpectQueryBatchKept(mode, what);
        return;
    }
    Expect(mode, mock.poolsDestroyed == mock.poolsCreated, what + ": a timestamp pool outlived the recorder");
    ExpectNoLeaks(mode);
}

void QueryBatchesNeedNoFenceOffMoltenVk() {
    const auto mode = Mode::Fenceless;
    Begin(mode);
    Recorder::RequestBatchStamps();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        const auto recorder = Make(mode, VK_DRIVER_ID_MESA_RADV);
        Batch(*recorder, 0);
        CompleteAll();
        recorder->Reap();
        Expect(mode, Settled(*recorder, 0), "the timeline alone did not retire a batch with timestamps on a driver other than MoltenVK");
        recorder->Sync();
        Expect(mode, recorder->Idle(), "the sync left a batch with timestamps in flight on a driver other than MoltenVK");
    }
    Expect(mode, mock.poolsCreated != 0, "the batches with timestamps made no query pool");
    Expect(mode, mock.fenceCreates == 0 && mock.submitsWithFence == 0, "a batch with timestamps made " + Count(mock.fenceCreates) + " fences and was submitted " + Count(mock.submitsWithFence) + " times with one on a driver other than MoltenVK");
    Expect(mode, mock.fenceStatusCalls == 0 && mock.fenceWaits == 0, "a batch with timestamps polled or waited on a fence on a driver other than MoltenVK");
    ExpectNoLeaks(mode);
}

void QueuesWithoutTimestampsRecordNone() {
    const auto mode = Mode::Fenceless;
    for (const bool supported : {true, false}) {
        Begin(mode);
        Recorder::RequestBatchStamps();
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        {
            auto context = mockContext(VK_DRIVER_ID_MESA_RADV);
            context.queueTimestamps = supported;
            const auto recorder = std::make_unique<Recorder>(context, true);
            for (int index = 0; index < 3; ++index) Batch(*recorder, index);
            CompleteAll();
            recorder->Sync();
            Expect(mode, recorder->Idle() && Settled(*recorder, 2), "the sync left a batch in flight");
        }
        if (supported) Expect(mode, mock.poolsCreated != 0 && mock.timestamps == 6, "three batches on a queue with timestamps wrote " + Count(mock.timestamps) + " timestamps, not six");
        else Expect(mode, mock.poolsCreated == 0 && mock.timestamps == 0, "three batches on a queue without timestamps made " + Count(mock.poolsCreated) + " query pools and wrote " + Count(mock.timestamps) + " timestamps");
        ExpectNoLeaks(mode);
    }
}

void LongPictureKeepsItsCompletionRecords() {
    const auto mode = Mode::Fenceless;
    constexpr int batches = 2000;
    Begin(mode);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    {
        const auto recorder = Make(mode);
        for (int index = 0; index < batches; ++index) {
            Batch(*recorder, index % 256);
            CompleteAll();
            recorder->Reap();
        }
        recorder->Sync();
        std::size_t missing = 0;
        const auto records = recorder->CompletedBatches(0, batches, missing);
        Expect(mode, missing == 0 && records.size() == batches, Count(missing) + " of " + Count(batches) + " finished batches between two presents have no completion record");
        Expect(mode, !records.empty() && records.front().serial == 1 && records.back().serial == batches, "the completion records between two presents are not in the order of their submits");
    }
    ExpectNoLeaks(mode);
}

}

#ifdef _WIN32
using Flush = std::future<void>;

Flush StartFlusher(std::function<void()> body) {
    auto entry = std::make_shared<std::promise<void>>();
    const auto entered = entry->get_future();
    auto flush = std::async(std::launch::async, [entry, body = std::move(body)] {
        flusherThread = true;
        entry->set_value();
        body();
    });
    entered.wait();
    return flush;
}

Flush FlushOnThread(int index) {
    return StartFlusher([index] { AgcDriver::GuestMemory::FlushGpuWrites(Address(index), Length); });
}

bool Returns(Flush& flush, std::chrono::milliseconds within) {
    return flush.wait_for(within) == std::future_status::ready;
}

bool DriveUntilReturned(Flush& flush) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!Returns(flush, std::chrono::milliseconds(1))) {
        if (std::chrono::steady_clock::now() >= deadline) {
            std::fprintf(stderr, "a flush did not return within 10 s; ending the run because its thread cannot be joined\n");
            std::_Exit(1);
        }
        CompleteAll();
    }
    flush.get();
    return true;
}

std::uint64_t ForeignWaits() {
    std::lock_guard lock(mockLock);
    return mock.foreignWaits;
}

bool WaitForFlusher(std::uint64_t before) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (ForeignWaits() == before) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::yield();
    }
    return true;
}

std::unique_ptr<Recorder> MakeActive(Mode mode) {
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    auto recorder = Make(mode);
    recorder->Activate();
    return recorder;
}

void Retire(std::unique_ptr<Recorder>& recorder) {
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    ReleaseHeld();
    recorder->Sync();
    recorder.reset();
}

void FlushSettlesSubmittedWriteWhileTheMutexIsHeld(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Batch(*recorder, 0);
        Batch(*recorder, 1, true);
    }
    CompleteAll();
    Flush written, held;
    {
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        written = FlushOnThread(0);
        Expect(mode, Returns(written, std::chrono::seconds(2)), "a flush of a completed batch's range did not return while another thread held the GPU mutex");
        held = FlushOnThread(1);
        Expect(mode, !Returns(held, std::chrono::milliseconds(200)), "a flush of a held batch's range returned before the batch completed");
        ReleaseHeld();
        CompleteAll();
        Expect(mode, Returns(held, std::chrono::seconds(2)), "a flush did not return once its batch completed while another thread held the GPU mutex");
    }
    Expect(mode, DriveUntilReturned(written) && DriveUntilReturned(held), "a flush did not return after the GPU mutex was released");
    Retire(recorder);
    ExpectNoLeaks(mode);
}

void FlushWaitsOnlyForTheBatchWritingTheRange(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Batch(*recorder, 0);
        Batch(*recorder, 1, true);
    }
    Flush written, held;
    {
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto before = ForeignWaits();
        written = FlushOnThread(0);
        Expect(mode, WaitForFlusher(before), "a flush of a running batch's range did not wait on the timeline while another thread held the GPU mutex");
        Expect(mode, !Returns(written, std::chrono::milliseconds(1)), "a flush returned before the batch writing its range completed");
        CompleteAll();
        Expect(mode, Returns(written, std::chrono::seconds(2)), "a flush did not return once the batch writing its range completed while a later batch was still running");
        held = FlushOnThread(1);
        Expect(mode, !Returns(held, std::chrono::milliseconds(200)), "a flush of the running batch's range returned before it completed");
        ReleaseHeld();
    }
    Expect(mode, DriveUntilReturned(written) && DriveUntilReturned(held), "the flushes did not return once the batches completed");
    Retire(recorder);
    ExpectNoLeaks(mode);
}

void FlushWaitLeavesTheMutexFree(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Batch(*recorder, 0, true);
    }
    const auto before = ForeignWaits();
    Flush held = FlushOnThread(0);
    Expect(mode, WaitForFlusher(before), "the flush of a held batch never waited on the timeline");
    bool recorded = false;
    {
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex(), std::try_to_lock);
        if (gpu.owns_lock()) {
            Batch(*recorder, 2);
            recorded = recorder->Submissions() == 2;
        }
    }
    Expect(mode, recorded, "another thread could not take the GPU mutex and record while a flush waited for the GPU");
    Expect(mode, !Returns(held, std::chrono::milliseconds(1)), "the flush of a held batch returned before it completed");
    ReleaseHeld();
    Expect(mode, DriveUntilReturned(held), "the flush did not return once its batch completed");
    Retire(recorder);
    ExpectNoLeaks(mode);
}

void FlushWithWriteBackTakesTheMutexAndStoresOnce(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    const auto address = Address(2);
    std::atomic<int> stores{0};
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Batch(*recorder, 2);
        recorder->OnWriteComplete(address, Length, [&] {
            stores.fetch_add(1);
            std::memset(reinterpret_cast<void*>(address), 0x5a, Length);
        });
    }
    std::memset(reinterpret_cast<void*>(address), 0, Length);
    CompleteAll();
    const auto sawStore = [&] {
        return std::all_of(reinterpret_cast<const std::byte*>(address), reinterpret_cast<const std::byte*>(address) + Length, [](std::byte value) { return value == std::byte{0x5a}; });
    };
    std::atomic<int> saw{0};
    const auto flushAndRead = [&] {
        AgcDriver::GuestMemory::FlushGpuWrites(address, Length);
        if (sawStore()) saw.fetch_add(1);
    };
    Flush first, second;
    {
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        first = StartFlusher(flushAndRead);
        second = StartFlusher(flushAndRead);
        Expect(mode, !Returns(first, std::chrono::milliseconds(200)) && !Returns(second, std::chrono::milliseconds(1)), "a flush over a pending write-back returned while another thread held the GPU mutex");
    }
    Expect(mode, DriveUntilReturned(first) && DriveUntilReturned(second), "the flushes over a write-back did not return after the GPU mutex was released");
    Expect(mode, stores.load() == 1, "the write-back ran " + Count(static_cast<std::uint64_t>(stores.load())) + " times, not once");
    Expect(mode, saw.load() == 2, Count(static_cast<std::uint64_t>(saw.load())) + " of two flushing threads saw the written-back bytes");
    Retire(recorder);
    ExpectNoLeaks(mode);
}

void FlushOfOpenBatchTakesTheMutex(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    Flush open;
    {
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder->NotePendingWrite(Address(3), Length);
        open = FlushOnThread(3);
        Expect(mode, !Returns(open, std::chrono::milliseconds(200)), "a flush over the open batch's write returned while another thread held the GPU mutex");
    }
    Expect(mode, DriveUntilReturned(open), "a flush over the open batch did not return after the GPU mutex was released");
    Expect(mode, recorder->Submissions() == 1, "the flush over the open batch did not submit it");
    Retire(recorder);
    ExpectNoLeaks(mode);
}
bool FlushBlockedByTheMutex(Mode mode, int index, const std::string& what, std::chrono::milliseconds within = std::chrono::milliseconds(200)) {
    Flush flush;
    bool blocked = false;
    {
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        flush = FlushOnThread(index);
        blocked = !Returns(flush, within);
    }
    Expect(mode, DriveUntilReturned(flush), what + ": the flush did not return after the GPU mutex was released");
    return blocked;
}

void FlushOfBatchWithCompletionsAtSubmitTakesTheMutex(Mode mode) {
    const std::array<std::pair<const char*, std::function<void(Recorder&)>>, 4> works{{
        {"a write-back", [](Recorder& recorder) { recorder.OnComplete([] {}); }},
        {"recorded work", [](Recorder& recorder) { static_cast<void>(recorder.AfterRecordedWork([] {})); }},
        {"a completion label", [](Recorder& recorder) {
             const std::array<std::byte, 4> label{};
             recorder.AfterCompletions(Address(10), label, 4, 1, 0, false);
         }},
        {"a validation", [](Recorder& recorder) { recorder.OnValidated([] {}); }},
    }};
    for (const auto& [name, work] : works) {
        Begin(mode);
        auto recorder = MakeActive(mode);
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            recorder->NotePendingWrite(Address(10), Length);
            work(*recorder);
            recorder->Submit();
        }
        CompleteAll();
        Expect(mode, FlushBlockedByTheMutex(mode, 10, name), std::string("a flush over a batch submitted with ") + name + " returned while another thread held the GPU mutex");
        Retire(recorder);
        ExpectNoLeaks(mode);
    }
}

void FlushOfBatchGivenCompletionsAfterSubmitTakesTheMutex(Mode mode) {
    const std::array<std::pair<const char*, std::function<void(Recorder&)>>, 3> works{{
        {"recorded work", [](Recorder& recorder) { static_cast<void>(recorder.AfterRecordedWork([] {})); }},
        {"a GPU-stored completion label", [](Recorder& recorder) {
             const std::array<std::byte, 4> label{};
             recorder.AfterCompletions(Address(11), label, 4, 1, 0, true);
         }},
        {"a write over its range", [](Recorder& recorder) {
             recorder.OnWriteComplete(Address(11), Length, [] {});
         }},
    }};
    for (const auto& [name, work] : works) {
        Begin(mode);
        auto recorder = MakeActive(mode);
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            Batch(*recorder, 11);
            work(*recorder);
        }
        CompleteAll();
        Expect(mode, FlushBlockedByTheMutex(mode, 11, name), std::string("a flush over a batch given ") + name + " after its submit returned while another thread held the GPU mutex");
        Retire(recorder);
        ExpectNoLeaks(mode);
    }
}

void FlushOfGpuStoredLabelTakesTheMutex(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder->NotePendingWrite(Address(12), Length);
        const std::array<std::byte, 16> label{};
        recorder->AfterCompletions(Address(12), label, 4, 1, 0, true);
        recorder->Submit();
    }
    CompleteAll();
    {
        Flush flush;
        {
            std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
            flush = StartFlusher([] { AgcDriver::GuestMemory::FlushGpuWrites(Address(12) + 12, 4); });
            Expect(mode, !Returns(flush, std::chrono::milliseconds(200)), "a flush over the part of a GPU-stored label a later write-back may still re-store returned while another thread held the GPU mutex");
        }
        Expect(mode, DriveUntilReturned(flush), "a flush over a GPU-stored label did not return after the GPU mutex was released");
    }
    Retire(recorder);
    ExpectNoLeaks(mode);
}

void FlushOfRangeAlsoInTheOpenBatchTakesTheMutex(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Batch(*recorder, 14);
    }
    CompleteAll();
    Flush flush;
    {
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder->NotePendingWrite(Address(14) + Length / 2, Length / 2);
        recorder->NotePendingWrite(Address(12), Length);
        recorder->NotePendingWrite(Address(16), Length);
        recorder->NotePendingWrite(Address(13) + Length / 2, Length);
        flush = FlushOnThread(14);
        Expect(mode, !Returns(flush, std::chrono::milliseconds(200)), "a flush over a range a completed batch and the open batch write returned while another thread held the GPU mutex");
    }
    Expect(mode, DriveUntilReturned(flush), "the flush did not return after the GPU mutex was released");
    Expect(mode, recorder->Submissions() == 2, "the flush did not submit the open batch");
    Retire(recorder);
    ExpectNoLeaks(mode);
}

void FlushOfRangeNotedInBulkTakesTheMutex(Mode mode) {
    for (const int target : {18, 22}) {
        Begin(mode);
        auto recorder = MakeActive(mode);
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            Batch(*recorder, 18);
        }
        CompleteAll();
        Flush flush;
        {
            std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
            const std::array<std::pair<std::uint64_t, std::uint64_t>, 4> ranges{{
                {Address(20), Address(20) + Length},
                {Address(18), Address(18) + Length},
                {Address(24), Address(24) + Length},
                {Address(22), Address(22) + Length},
            }};
            recorder->NotePendingWrites(ranges);
            flush = FlushOnThread(target);
            Expect(mode, !Returns(flush, std::chrono::milliseconds(200)), "a flush over a range noted in bulk in the open batch returned while another thread held the GPU mutex (range " + Count(static_cast<std::uint64_t>(target)) + ")");
        }
        Expect(mode, DriveUntilReturned(flush), "the flush did not return after the GPU mutex was released");
        Expect(mode, recorder->Submissions() == 2, "the flush did not submit the open batch");
        Retire(recorder);
        ExpectNoLeaks(mode);
    }
}

void FlushWaitsForTheNewestBatchWritingTheRange(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Batch(*recorder, 15);
        recorder->NotePendingWrite(Address(20), Length);
        recorder->NotePendingWrite(Address(15), Length / 2);
        recorder->NotePendingWrite(Address(13), Length);
        recorder->NotePendingWrite(Address(12), Length);
        recorder->HoldNextSubmit(reinterpret_cast<VkSemaphore>(std::uintptr_t{0xfeed}), 1);
        recorder->Submit();
    }
    CompleteAll();
    Flush flush;
    {
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        flush = FlushOnThread(15);
        Expect(mode, !Returns(flush, std::chrono::milliseconds(200)), "a flush returned after the older of two batches writing its range completed");
        ReleaseHeld();
        CompleteAll();
        Expect(mode, Returns(flush, std::chrono::seconds(2)), "a flush did not return once the newest batch writing its range completed");
    }
    Expect(mode, DriveUntilReturned(flush), "the flush did not return");
    Retire(recorder);
    ExpectNoLeaks(mode);
}

void FlushUnderTheMutexReapsTheBatch(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Batch(*recorder, 18, true);
        ReleaseHeld();
        CompleteAll();
        Expect(mode, recorder->InFlightBatches() == 1, "the completed batch was reaped before the flush");
        AgcDriver::GuestMemory::FlushGpuWrites(Address(18), Length);
        Expect(mode, recorder->InFlightBatches() == 0, "a flush from a thread holding the GPU mutex did not reap the completed batch writing its range");
    }
    Retire(recorder);
    ExpectNoLeaks(mode);
}

void FlushWithoutTimelineTakesTheMutex() {
    const auto mode = Mode::NoTimeline;
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Batch(*recorder, 16);
    }
    CompleteAll();
    Expect(mode, FlushBlockedByTheMutex(mode, 16, "no timeline"), "a flush without a timeline returned while another thread held the GPU mutex");
    Retire(recorder);
    ExpectNoLeaks(mode);
}

void FlushOfLateLabelOverAnEarlierBatchTakesTheMutex(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Batch(*recorder, 23);
        Batch(*recorder, 24);
        const std::array<std::byte, 4> label{};
        recorder->AfterCompletions(Address(23), label, 4, 1, 0, false);
    }
    CompleteAll();
    Expect(mode, FlushBlockedByTheMutex(mode, 23, "a late label"), "a flush over an earlier batch's range that a later batch was given a completion label for after its submit returned while another thread held the GPU mutex");
    Retire(recorder);
    ExpectNoLeaks(mode);
}

void FlushBehindAnEarlierValidationTakesTheMutex(Mode mode) {
    for (const bool writes : {true, false}) {
        Begin(mode);
        auto recorder = MakeActive(mode);
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            if (writes) recorder->NotePendingWrite(Address(27), Length);
            recorder->OnValidated([] {});
            recorder->Submit();
            Batch(*recorder, 28);
        }
        CompleteAll();
        Expect(mode, FlushBlockedByTheMutex(mode, 28, "an earlier validation"), std::string("a flush returned while another thread held the GPU mutex although an earlier batch ") + (writes ? "with" : "without") + " noted writes still owed a validation");
        Retire(recorder);
        ExpectNoLeaks(mode);
    }
}

void FlushAfterAFailedValidationTakesTheMutex(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder->OnValidated([] { throw std::runtime_error("failed validation"); });
        recorder->Submit();
        Batch(*recorder, 29, true);
    }
    Complete(1);
    bool reported = false;
    Flush flush;
    bool blocked = false;
    {
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        try {
            recorder->Reap();
        } catch (const std::runtime_error&) {
            reported = true;
        }
        flush = FlushOnThread(29);
        blocked = !Returns(flush, std::chrono::milliseconds(200));
        ReleaseHeld();
        CompleteAll();
        blocked = blocked && !Returns(flush, std::chrono::milliseconds(200));
    }
    Expect(mode, reported, "the reap did not report the failed validation");
    Expect(mode, blocked, "a flush settled without the GPU mutex after an earlier batch's validation failed");
    bool failed = false;
    try {
        flush.get();
    } catch (const std::runtime_error&) {
        failed = true;
    }
    Expect(mode, failed, "a flush after a failed validation reported no failure");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        try {
            recorder->Sync();
        } catch (const std::runtime_error&) {
        }
        recorder.reset();
    }
    ExpectNoLeaks(mode);
}

void FlushReportsAFailureLatchedWhileItWaits(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Batch(*recorder, 30);
        recorder->OnValidated([] { throw std::runtime_error("failed validation"); });
        recorder->Submit();
    }
    {
        std::lock_guard lock(mockLock);
        mock.foreignHeldUntil = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    }
    const auto before = ForeignWaits();
    Flush flush = FlushOnThread(30);
    Expect(mode, WaitForFlusher(before), "the flush of a running batch never waited on the timeline");
    bool reported = false;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        CompleteAll();
        try {
            recorder->Reap();
        } catch (const std::runtime_error&) {
            reported = true;
        }
    }
    {
        std::lock_guard lock(mockLock);
        mock.foreignHeldUntil = {};
    }
    Expect(mode, reported, "the reap did not report the failed validation");
    bool failed = false;
    try {
        Expect(mode, DriveUntilReturned(flush), "the flush did not return");
    } catch (const std::runtime_error&) {
        failed = true;
    }
    Expect(mode, failed, "a flush returned although a validation failed while it waited on the timeline");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        try {
            recorder->Sync();
        } catch (const std::runtime_error&) {
        }
        recorder.reset();
    }
    ExpectNoLeaks(mode);
}

void FlushWaitCountsAsAHookWait(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Batch(*recorder, 25, true);
    }
    std::uint64_t waits = 0;
    const auto allWaits = Recorder::HookWaits();
    double waitedMs = 0;
    Flush flush;
    {
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto before = ForeignWaits();
        const auto syncs = Recorder::HookSyncCount();
        flush = StartFlusher([&waits, &waitedMs] {
            const auto start = Recorder::ThreadHookWaits();
            const auto startMs = Recorder::ThreadWaitedMs();
            AgcDriver::GuestMemory::FlushGpuWrites(Address(25), Length);
            waits = Recorder::ThreadHookWaits() - start;
            waitedMs = Recorder::ThreadWaitedMs() - startMs;
        });
        Expect(mode, WaitForFlusher(before), "the flush of a held batch never waited on the timeline");
        Expect(mode, Recorder::HookSyncCount() == syncs + 1, "a flush waiting on the timeline for its batch was not counted as a hook sync while it waited");
        ReleaseHeld();
        CompleteAll();
        Expect(mode, Returns(flush, std::chrono::seconds(2)), "a flush did not return once its batch completed while another thread held the GPU mutex");
    }
    Expect(mode, DriveUntilReturned(flush), "the flush did not return once its batch completed");
    Expect(mode, waits == 1, "a flush that waited on the timeline for its batch counted " + Count(waits) + " hook waits, not one");
    Expect(mode, waitedMs > 0, "a flush that waited on the timeline for its batch added no time to the thread's GPU wait");
    Expect(mode, Recorder::HookWaits() == allWaits + 1, "a flush that waited on the timeline for its batch was not counted in the hook waits of all threads");
    Retire(recorder);
    ExpectNoLeaks(mode);
}

void FlushWithoutSyncThroughTakesTheMutex(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Batch(*recorder, 26);
    }
    CompleteAll();
    Expect(mode, FlushBlockedByTheMutex(mode, 26, "APS5_NO_SYNC_THROUGH"), "a flush with APS5_NO_SYNC_THROUGH set returned while another thread held the GPU mutex");
    Retire(recorder);
    ExpectNoLeaks(mode);
}

void FlushTakesTheMutexWithoutTheSwitch(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Batch(*recorder, 27);
    }
    CompleteAll();
    Expect(mode, FlushBlockedByTheMutex(mode, 27, "the switch unset"), "a flush without APS5_UNLOCKED_HOOK_SETTLE returned while another thread held the GPU mutex");
    Retire(recorder);
    ExpectNoLeaks(mode);
}

void TeardownWhileAFlushWaits(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Batch(*recorder, 17, true);
    }
    {
        std::lock_guard lock(mockLock);
        mock.foreignLinger = std::chrono::milliseconds(500);
    }
    const auto before = ForeignWaits();
    Flush flush = FlushOnThread(17);
    Expect(mode, WaitForFlusher(before), "the flush of a held batch never waited on the timeline");
    Retire(recorder);
    Expect(mode, Returns(flush, std::chrono::seconds(5)), "a flush waiting on a recorder's timeline did not return once the recorder was torn down");
    if (flush.valid()) flush.get();
    ExpectNoLeaks(mode);
}

Flush FlipWaitOnThread(Recorder& recorder, std::uint64_t serial) {
    return StartFlusher([&recorder, serial] {
        recorder.WaitSerial(serial);
        if (recorder.SettleSubmitted(serial)) return;
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder.FinishUpTo(serial);
    });
}

void FlipWaitWithoutCpuWorkLeavesTheMutex(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Batch(*recorder, 0);
    }
    CompleteAll();
    Flush flip;
    {
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        flip = FlipWaitOnThread(*recorder, 1);
        Expect(mode, Returns(flip, std::chrono::seconds(2)), "a flip wait on a signaled batch without CPU work did not return while another thread held the GPU mutex");
        Expect(mode, recorder->InFlightBatches() == 1, "a flip wait that could not take the GPU mutex reaped the batch");
    }
    Expect(mode, DriveUntilReturned(flip), "the flip wait did not return");
    flip = FlipWaitOnThread(*recorder, 1);
    Expect(mode, DriveUntilReturned(flip), "the flip wait with a free GPU mutex did not return");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Expect(mode, recorder->InFlightBatches() == 0, "a flip wait with a free GPU mutex left the completed batch unreaped");
    }
    Retire(recorder);
    ExpectNoLeaks(mode);
}

std::atomic<bool> settleWindowEntered{false};
std::atomic<bool> settleWindowReleased{false};

void HoldSettleWindow() {
    settleWindowEntered.store(true);
    while (!settleWindowReleased.load()) std::this_thread::yield();
}

void SettleSeesWorkMarkedBeforeItsTryLock(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Batch(*recorder, 4);
    }
    std::atomic<bool> ran{false};
    {
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        settleWindowEntered.store(false);
        settleWindowReleased.store(false);
        Recorder::SetSettleHookForTest(HoldSettleWindow);
        std::atomic<bool> settled{true};
        Flush settle = StartFlusher([&] { settled.store(recorder->SettleSubmitted(1)); });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!settleWindowEntered.load() && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
        Expect(mode, settleWindowEntered.load(), "a settle of a batch without CPU work never reached its try_lock");
        recorder->OnWriteComplete(Address(4), Length, [&] { ran.store(true); });
        settleWindowReleased.store(true);
        Expect(mode, DriveUntilReturned(settle), "the settle did not return");
        Recorder::SetSettleHookForTest(nullptr);
        Expect(mode, !settled.load(), "a settle reported a batch settled that was given CPU work before the try_lock failed");
    }
    CompleteAll();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder->FinishUpTo(1);
    }
    Expect(mode, ran.load(), "the locked path left the completion pending");
    Retire(recorder);
    ExpectNoLeaks(mode);
}

void FlipWaitTakesTheMutexWithoutTheSwitch(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Batch(*recorder, 0);
    }
    CompleteAll();
    Flush flip;
    {
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        flip = FlipWaitOnThread(*recorder, 1);
        Expect(mode, !Returns(flip, std::chrono::milliseconds(200)), "a flip wait without APS5_UNLOCKED_FLIP_SETTLE returned while another thread held the GPU mutex");
    }
    Expect(mode, DriveUntilReturned(flip), "the flip wait did not return");
    Retire(recorder);
    ExpectNoLeaks(mode);
}

void FlipWaitReturnsAfterTheCompletionRan(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    std::atomic<bool> ran{false};
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder->NotePendingWrite(Address(1), Length);
        recorder->OnComplete([&] { ran.store(true); });
        recorder->Submit();
    }
    CompleteAll();
    Flush flip;
    {
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        flip = FlipWaitOnThread(*recorder, 1);
        Expect(mode, !Returns(flip, std::chrono::milliseconds(200)) && !ran.load(), "a flip wait on a batch with a completion returned while another thread held the GPU mutex");
    }
    Expect(mode, DriveUntilReturned(flip) && ran.load(), "a flip wait returned before the batch's completion ran");
    Retire(recorder);
    ExpectNoLeaks(mode);
}

void FlipWaitWaitsForACompletionAnotherThreadRuns(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    std::promise<void> entered;
    std::promise<void> release;
    auto released = release.get_future().share();
    std::atomic<bool> ran{false};
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder->NotePendingWrite(Address(2), Length);
        recorder->OnComplete([&, released] {
            entered.set_value();
            static_cast<void>(released.wait_for(std::chrono::seconds(10)));
            ran.store(true);
        });
        recorder->Submit();
    }
    CompleteAll();
    Flush finisher = StartFlusher([&recorder] {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder->Sync();
    });
    Expect(mode, entered.get_future().wait_for(std::chrono::seconds(5)) == std::future_status::ready, "the finishing thread never ran the completion");
    Expect(mode, recorder->OwesCpuWork(1), "a batch whose completion is still running owes no CPU work");
    Flush flip = FlipWaitOnThread(*recorder, 1);
    Expect(mode, !Returns(flip, std::chrono::milliseconds(200)), "a flip wait returned while another thread was still running the batch's completion");
    release.set_value();
    Expect(mode, DriveUntilReturned(flip) && ran.load(), "a flip wait did not return after the completion ran");
    Expect(mode, DriveUntilReturned(finisher), "the finishing thread did not return");
    Expect(mode, !recorder->OwesCpuWork(1), "a finished batch still owes CPU work");
    Retire(recorder);
    ExpectNoLeaks(mode);
}

void FlipWaitOnAValidationTakesTheMutex(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder->OnValidated([] {});
        recorder->Submit();
    }
    CompleteAll();
    Flush flip;
    {
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        flip = FlipWaitOnThread(*recorder, 1);
        Expect(mode, !Returns(flip, std::chrono::milliseconds(200)), "a flip wait on a batch with a validation returned while another thread held the GPU mutex");
    }
    Expect(mode, DriveUntilReturned(flip), "the flip wait on a validation did not return");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder->OnValidated([] { throw std::runtime_error("failed validation"); });
        recorder->Submit();
        Batch(*recorder, 3, true);
    }
    Complete(1);
    bool reported = false;
    {
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        try {
            recorder->Reap();
        } catch (const std::runtime_error&) {
            reported = true;
        }
        ReleaseHeld();
        CompleteAll();
        flip = FlipWaitOnThread(*recorder, 3);
        Expect(mode, !Returns(flip, std::chrono::milliseconds(200)), "a flip wait after a failed validation returned while another thread held the GPU mutex");
    }
    Expect(mode, reported, "the reap did not report the failed validation");
    bool failed = false;
    try {
        Expect(mode, DriveUntilReturned(flip), "the flip wait after a failed validation did not return");
    } catch (const std::runtime_error&) {
        failed = true;
    }
    Expect(mode, failed, "a flip wait after a failed validation reported no failure");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        try {
            recorder->Sync();
        } catch (const std::runtime_error&) {
        }
        recorder.reset();
    }
    ExpectNoLeaks(mode);
}

void SampledBatchesOwe(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder->CountSamples();
        Batch(*recorder, 4);
        Expect(mode, recorder->OwesCpuWork(1), "a batch whose sample counts the CPU reads owes no CPU work");
    }
    CompleteAll();
    Retire(recorder);
    ExpectNoLeaks(mode);
}

void WorkAddedAfterSubmitMakesTheBatchOwe(Mode mode) {
    const std::array<std::pair<const char*, std::function<void(Recorder&)>>, 4> works{{
        {"recorded work", [](Recorder& recorder) { static_cast<void>(recorder.AfterRecordedWork([] {})); }},
        {"a completion label", [](Recorder& recorder) {
             const std::array<std::byte, 4> label{};
             recorder.AfterCompletions(Address(4), label, 4, 1, 0, false);
         }},
        {"a GPU-stored completion label", [](Recorder& recorder) {
             const std::array<std::byte, 4> label{};
             recorder.AfterCompletions(Address(4), label, 4, 1, 0, true);
         }},
        {"a write over its range", [](Recorder& recorder) { recorder.OnWriteComplete(Address(4), Length, [] {}); }},
    }};
    for (const auto& [name, work] : works) {
        Begin(mode);
        auto recorder = MakeActive(mode);
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            Batch(*recorder, 4);
            Expect(mode, !recorder->OwesCpuWork(1), "a batch with only GPU writes owes CPU work");
            work(*recorder);
            Expect(mode, recorder->OwesCpuWork(1), std::string("a submitted batch given ") + name + " owes no CPU work");
        }
        CompleteAll();
        Retire(recorder);
        ExpectNoLeaks(mode);
    }
}

void LedgerSurvivesConcurrentThreads(Mode mode) {
    Begin(mode);
    auto recorder = MakeActive(mode);
    constexpr int Rounds = 300;
    std::atomic<std::uint64_t> submitted{0};
    std::atomic<bool> done{false};
    std::atomic<int> completions{0};
    int added = 0;
    Flush recording = StartFlusher([&] {
        for (int round = 0; round < Rounds; ++round) {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            recorder->NotePendingWrite(Address(round % 8), Length);
            if (round % 5 == 0) {
                recorder->OnComplete([&] { completions.fetch_add(1); });
                ++added;
            }
            recorder->Submit();
            submitted.store(recorder->Submissions());
            CompleteAll();
        }
        done.store(true);
    });
    Flush waiting = StartFlusher([&] {
        while (!done.load()) {
            const auto serial = submitted.load();
            if (serial == 0) continue;
            recorder->WaitSerial(serial);
            if (recorder->SettleSubmitted(serial)) continue;
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            recorder->FinishUpTo(serial);
        }
    });
    Flush writing = StartFlusher([&] {
        for (int round = 0; !done.load(); ++round) {
            static_cast<void>(recorder->OwesCpuWork(submitted.load()));
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            if (round % 3 == 0) {
                recorder->OnWriteComplete(Address(round % 8), Length, [&] { completions.fetch_add(1); });
                ++added;
            }
            recorder->Reap();
        }
    });
    for (auto* flush : {&recording, &waiting, &writing}) {
        if (!Returns(*flush, std::chrono::seconds(20))) {
            std::fprintf(stderr, "a ledger thread did not return within 20 s\n");
            std::_Exit(1);
        }
        flush->get();
    }
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder->Sync();
    }
    Expect(mode, completions.load() == added, Count(static_cast<std::uint64_t>(completions.load())) + " of " + Count(static_cast<std::uint64_t>(added)) + " completions ran");
    Retire(recorder);
    ExpectNoLeaks(mode);
}

int LockViolation(std::string_view kind) {
    std::signal(SIGABRT, [](int) { std::_Exit(3); });
    auto& ledger = AgcDriver::GuestMemory::RecorderMutex();
    if (kind == "order") {
        std::lock_guard held(ledger);
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    } else if (kind == "twice") {
        ledger.lock();
        ledger.lock();
    } else if (kind == "hook") {
        std::lock_guard held(ledger);
        AgcDriver::GuestMemory::AssertRecorderLockNotHeld("a flush hook");
    } else if (kind == "unlocked-write") {
        Begin(Mode::Fenceless);
        auto recorder = Make(Mode::Fenceless);
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            Batch(*recorder, 0);
        }
        CompleteAll();
        recorder->Reap();
    }
    std::printf("lock violation %.*s went unnoticed\n", static_cast<int>(kind.size()), kind.data());
    return 0;
}

#endif

int main([[maybe_unused]] int argc, [[maybe_unused]] char** argv) {
    try {
#ifdef _WIN32
        if (argc == 2 && std::string_view(argv[1]) == "--no-sync-through") {
            for (const auto mode : {Mode::Fenceless, Mode::Fenced}) FlushWithoutSyncThroughTakesTheMutex(mode);
            if (failures != 0) {
                std::fprintf(stderr, "%d recorder batch fence checks failed\n", failures);
                return 1;
            }
            std::printf("recorder batch fence tests passed\n");
            return 0;
        }
        const std::string_view selected = argc == 2 ? argv[1] : "";
        if (selected == "--locked" || selected == "--hook-only" || selected == "--flip-only") {
            for (const auto mode : {Mode::Fenceless, Mode::Fenced}) {
                if (selected == "--hook-only") FlushSettlesSubmittedWriteWhileTheMutexIsHeld(mode);
                else FlushTakesTheMutexWithoutTheSwitch(mode);
                if (selected == "--flip-only") FlipWaitWithoutCpuWorkLeavesTheMutex(mode);
                else FlipWaitTakesTheMutexWithoutTheSwitch(mode);
            }
            if (failures != 0) {
                std::fprintf(stderr, "%d recorder batch fence checks failed\n", failures);
                return 1;
            }
            std::printf("recorder batch fence tests passed\n");
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--ledger-threads") {
            for (const auto mode : {Mode::Fenceless, Mode::Fenced}) LedgerSurvivesConcurrentThreads(mode);
            if (failures != 0) {
                std::fprintf(stderr, "%d recorder batch fence checks failed\n", failures);
                return 1;
            }
            std::printf("recorder batch fence tests passed\n");
            return 0;
        }
        if (argc == 3 && std::string_view(argv[1]) == "--lock-violation") return LockViolation(argv[2]);
#endif
        for (const auto mode : Modes) {
            Configuration(mode);
            ReapCost(mode);
            HeldFirstBatch(mode);
            PartialPrefix(mode);
            TimelineWaits(mode);
            LockedSyncThrough(mode);
            SubmitFailure(mode);
            SubmitAllocationFailures(mode);
            for (const auto result : {VK_ERROR_OUT_OF_HOST_MEMORY, VK_ERROR_DEVICE_LOST}) {
                QueuedSubmitFailure(mode, result, true);
                QueuedSubmitFailure(mode, result, false);
                QueuedSubmitFailureSeenByWait(mode, result, true);
                QueuedSubmitFailureSeenByWait(mode, result, false);
            }
            QueuedSubmitAllocationFailures(mode);
            SubmitDrainFailure(mode);
            FailedWait(mode, VK_ERROR_DEVICE_LOST);
            FailedWait(mode, VK_ERROR_OUT_OF_HOST_MEMORY);
            FailedWait(mode, VK_ERROR_OUT_OF_HOST_MEMORY, VK_ERROR_OUT_OF_HOST_MEMORY);
            FailedWait(mode, VK_ERROR_OUT_OF_HOST_MEMORY, VK_ERROR_DEVICE_LOST);
            TeardownAfterLoss(mode, Loss::Wait);
            TeardownAfterLoss(mode, Loss::Submit);
            TeardownAfterLoss(mode, Loss::SerialWait);
            TeardownAfterLoss(mode, Loss::Poll);
            TeardownLosingInCompletion(mode);
            TeardownAfterWatcherLoss(mode, false);
            TeardownAfterWatcherLoss(mode, true);
            TeardownAfterUnlockedWaitLoss(mode);
            TeardownAfterDeferredDrainLoss(mode);
            TeardownAfterHelperBatchDrainLoss(mode);
            TeardownWithUnsubmittedBatch(mode);
            FailedPoll(mode);
        }
        TimelineCreationFails();
        BusyCheckFollowsTheWatcher();
        WatcherReportsDeviceLoss();
        WalksAgree();
        SampleQueryPoolsOutliveLateHandlers();
        SampleQueryBatchesNeedNoFenceOffMoltenVk();
        TimestampPoolsOutliveLateHandlers();
        FailedFenceWaitAfterTimeline();
        TimestampPoolsOutliveTeardownAfterFailedSync(false);
        TimestampPoolsOutliveTeardownAfterFailedSync(true);
        TimestampPoolsOutliveIdleAfterFailedWait(false);
        TimestampPoolsOutliveIdleAfterFailedWait(true);
        QueryBatchesNeedNoFenceOffMoltenVk();
        QueuesWithoutTimestampsRecordNone();
        LongPictureKeepsItsCompletionRecords();
        ThreadExitWhileArmed();
        Recorder::RequestBatchStamps();
        for (const auto mode : Modes) {
            SubmitDrainFailure(mode);
            QueryLossAfterWait(mode);
        }
#ifdef _WIN32
        for (const auto mode : {Mode::Fenceless, Mode::Fenced}) {
            FlushSettlesSubmittedWriteWhileTheMutexIsHeld(mode);
            FlushWaitsOnlyForTheBatchWritingTheRange(mode);
            FlushWaitLeavesTheMutexFree(mode);
            FlushWithWriteBackTakesTheMutexAndStoresOnce(mode);
            FlushOfOpenBatchTakesTheMutex(mode);
            FlushOfBatchWithCompletionsAtSubmitTakesTheMutex(mode);
            FlushOfBatchGivenCompletionsAfterSubmitTakesTheMutex(mode);
            FlushOfGpuStoredLabelTakesTheMutex(mode);
            FlushOfRangeAlsoInTheOpenBatchTakesTheMutex(mode);
            FlushOfRangeNotedInBulkTakesTheMutex(mode);
            FlushWaitsForTheNewestBatchWritingTheRange(mode);
            FlushOfLateLabelOverAnEarlierBatchTakesTheMutex(mode);
            FlushWaitCountsAsAHookWait(mode);
            FlushBehindAnEarlierValidationTakesTheMutex(mode);
            FlushAfterAFailedValidationTakesTheMutex(mode);
            FlushReportsAFailureLatchedWhileItWaits(mode);
            TeardownWhileAFlushWaits(mode);
            FlushUnderTheMutexReapsTheBatch(mode);
            FlipWaitWithoutCpuWorkLeavesTheMutex(mode);
            SettleSeesWorkMarkedBeforeItsTryLock(mode);
            FlipWaitReturnsAfterTheCompletionRan(mode);
            FlipWaitWaitsForACompletionAnotherThreadRuns(mode);
            FlipWaitOnAValidationTakesTheMutex(mode);
            WorkAddedAfterSubmitMakesTheBatchOwe(mode);
            SampledBatchesOwe(mode);
        }
        FlushWithoutTimelineTakesTheMutex();
#endif
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    if (failures != 0) {
        std::fprintf(stderr, "%d recorder batch fence checks failed\n", failures);
        return 1;
    }
    std::printf("recorder batch fence tests passed\n");
    return 0;
}
