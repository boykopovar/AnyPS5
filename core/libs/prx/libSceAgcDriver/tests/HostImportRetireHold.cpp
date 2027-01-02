#include "HostImportFailure.hpp"
#include "WatchedBlock.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#ifdef _WIN32
#include "prx/libc/include/GuestArena.hpp"
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#ifdef APS5_AGC_ALLOCATION_COUNT
#include "AllocationCounter.hpp"
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using namespace AgcDriver::Graphics;

namespace {

int failures = 0;

void Expect(bool condition, const std::string& what) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    ++failures;
}

constexpr std::size_t Alignment = 65536;
constexpr std::size_t RangeBytes = std::size_t{1} << 20u;

struct MockDevice {
    std::uintptr_t next = 0x1000;
    std::map<VkFence, bool> signaled;
    std::vector<VkFence> submitted;
    std::set<VkBuffer> buffers;
    std::map<VkBuffer, VkDeviceSize> sizes;
    std::set<VkDeviceMemory> memories;
    std::map<VkDeviceMemory, VkDeviceSize> importedMemories;
    std::map<std::uint64_t, unsigned> importsAt;
    std::map<VkDeviceMemory, std::vector<std::byte>> contents;
    std::uint64_t nextAddress = 0x500000000ull;
    std::uint64_t refusedPointer = 0;
    unsigned refusals = 0;
};

MockDevice mock;

bool Live(VkBuffer buffer) {
    return mock.buffers.contains(buffer);
}

VKAPI_ATTR VkResult VKAPI_CALL mockAllocateCommandBuffers(VkDevice, const VkCommandBufferAllocateInfo*, VkCommandBuffer* commands) {
    *commands = reinterpret_cast<VkCommandBuffer>(mock.next++);
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockFreeCommandBuffers(VkDevice, VkCommandPool, std::uint32_t, const VkCommandBuffer*) {}

VKAPI_ATTR VkResult VKAPI_CALL mockCreateFence(VkDevice, const VkFenceCreateInfo*, const VkAllocationCallbacks*, VkFence* fence) {
    *fence = reinterpret_cast<VkFence>(mock.next++);
    mock.signaled[*fence] = false;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockDestroyFence(VkDevice, VkFence fence, const VkAllocationCallbacks*) {
    mock.signaled.erase(fence);
}

VKAPI_ATTR VkResult VKAPI_CALL mockGetFenceStatus(VkDevice, VkFence fence) {
    return mock.signaled.at(fence) ? VK_SUCCESS : VK_NOT_READY;
}

VKAPI_ATTR VkResult VKAPI_CALL mockWaitForFences(VkDevice, std::uint32_t count, const VkFence* fences, VkBool32, std::uint64_t) {
    for (std::uint32_t i = 0; i < count; ++i) mock.signaled.at(fences[i]) = true;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockResetFences(VkDevice, std::uint32_t count, const VkFence* fences) {
    for (std::uint32_t i = 0; i < count; ++i) mock.signaled.at(fences[i]) = false;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockBeginCommandBuffer(VkCommandBuffer, const VkCommandBufferBeginInfo*) {
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockEndCommandBuffer(VkCommandBuffer) {
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockQueueSubmit(VkQueue, std::uint32_t, const VkSubmitInfo*, VkFence fence) {
    mock.submitted.push_back(fence);
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockCmdPipelineBarrier(VkCommandBuffer, VkPipelineStageFlags, VkPipelineStageFlags, VkDependencyFlags, std::uint32_t, const VkMemoryBarrier*, std::uint32_t, const VkBufferMemoryBarrier*, std::uint32_t, const VkImageMemoryBarrier*) {}
VKAPI_ATTR void VKAPI_CALL mockCmdUpdateBuffer(VkCommandBuffer, VkBuffer, VkDeviceSize, VkDeviceSize, const void*) {}
VKAPI_ATTR void VKAPI_CALL mockCmdBeginQuery(VkCommandBuffer, VkQueryPool, std::uint32_t, VkQueryControlFlags) {}
VKAPI_ATTR void VKAPI_CALL mockCmdEndQuery(VkCommandBuffer, VkQueryPool, std::uint32_t) {}
VKAPI_ATTR void VKAPI_CALL mockCmdResetQueryPool(VkCommandBuffer, VkQueryPool, std::uint32_t, std::uint32_t) {}
VKAPI_ATTR void VKAPI_CALL mockCmdCopyQueryPoolResults(VkCommandBuffer, VkQueryPool, std::uint32_t, std::uint32_t, VkBuffer, VkDeviceSize, VkDeviceSize, VkQueryResultFlags) {}
VKAPI_ATTR void VKAPI_CALL mockCmdBindPipeline(VkCommandBuffer, VkPipelineBindPoint, VkPipeline) {}
VKAPI_ATTR void VKAPI_CALL mockCmdPushConstants(VkCommandBuffer, VkPipelineLayout, VkShaderStageFlags, std::uint32_t, std::uint32_t, const void*) {}
VKAPI_ATTR void VKAPI_CALL mockCmdDispatch(VkCommandBuffer, std::uint32_t, std::uint32_t, std::uint32_t) {}

VKAPI_ATTR VkResult VKAPI_CALL mockGetMemoryHostPointerProperties(VkDevice, VkExternalMemoryHandleTypeFlagBits, const void* host, VkMemoryHostPointerPropertiesEXT* properties) {
    if (mock.refusedPointer != 0 && reinterpret_cast<std::uint64_t>(host) == mock.refusedPointer) {
        ++mock.refusals;
        return VK_ERROR_INVALID_EXTERNAL_HANDLE;
    }
    properties->memoryTypeBits = 1;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL mockCreateBuffer(VkDevice, const VkBufferCreateInfo* info, const VkAllocationCallbacks*, VkBuffer* buffer) {
    *buffer = reinterpret_cast<VkBuffer>(mock.next++);
    mock.buffers.insert(*buffer);
    mock.sizes[*buffer] = info->size;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockDestroyBuffer(VkDevice, VkBuffer buffer, const VkAllocationCallbacks*) {
    mock.buffers.erase(buffer);
}

VKAPI_ATTR void VKAPI_CALL mockGetBufferMemoryRequirements(VkDevice, VkBuffer buffer, VkMemoryRequirements* requirements) {
    requirements->size = mock.sizes.at(buffer);
    requirements->alignment = Alignment;
    requirements->memoryTypeBits = 1;
}

VKAPI_ATTR VkResult VKAPI_CALL mockAllocateMemory(VkDevice, const VkMemoryAllocateInfo* info, const VkAllocationCallbacks*, VkDeviceMemory* memory) {
    *memory = reinterpret_cast<VkDeviceMemory>(mock.next++);
    mock.memories.insert(*memory);
    mock.contents[*memory].resize(static_cast<std::size_t>(info->allocationSize));
    for (const auto* link = static_cast<const VkBaseInStructure*>(info->pNext); link != nullptr; link = link->pNext) {
        if (link->sType != VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT) continue;
        mock.importedMemories[*memory] = info->allocationSize;
        ++mock.importsAt[reinterpret_cast<std::uint64_t>(reinterpret_cast<const VkImportMemoryHostPointerInfoEXT*>(link)->pHostPointer)];
    }
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockFreeMemory(VkDevice, VkDeviceMemory memory, const VkAllocationCallbacks*) {
    mock.memories.erase(memory);
    mock.importedMemories.erase(memory);
    mock.contents.erase(memory);
}

VKAPI_ATTR VkResult VKAPI_CALL mockMapMemory(VkDevice, VkDeviceMemory memory, VkDeviceSize offset, VkDeviceSize, VkMemoryMapFlags, void** data) {
    *data = mock.contents.at(memory).data() + offset;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL mockUnmapMemory(VkDevice, VkDeviceMemory) {}

VKAPI_ATTR VkResult VKAPI_CALL mockBindBufferMemory(VkDevice, VkBuffer, VkDeviceMemory, VkDeviceSize) {
    return VK_SUCCESS;
}

VKAPI_ATTR VkDeviceAddress VKAPI_CALL mockGetBufferDeviceAddress(VkDevice, const VkBufferDeviceAddressInfo* info) {
    const auto address = mock.nextAddress;
    mock.nextAddress += (mock.sizes.at(info->buffer) + Alignment - 1) / Alignment * Alignment;
    return address;
}

PFN_vkVoidFunction VKAPI_CALL mockProc(VkDevice, const char* name) {
    static const std::map<std::string_view, PFN_vkVoidFunction> table{
        {"vkAllocateCommandBuffers", reinterpret_cast<PFN_vkVoidFunction>(mockAllocateCommandBuffers)},
        {"vkFreeCommandBuffers", reinterpret_cast<PFN_vkVoidFunction>(mockFreeCommandBuffers)},
        {"vkCreateFence", reinterpret_cast<PFN_vkVoidFunction>(mockCreateFence)},
        {"vkDestroyFence", reinterpret_cast<PFN_vkVoidFunction>(mockDestroyFence)},
        {"vkGetFenceStatus", reinterpret_cast<PFN_vkVoidFunction>(mockGetFenceStatus)},
        {"vkWaitForFences", reinterpret_cast<PFN_vkVoidFunction>(mockWaitForFences)},
        {"vkResetFences", reinterpret_cast<PFN_vkVoidFunction>(mockResetFences)},
        {"vkBeginCommandBuffer", reinterpret_cast<PFN_vkVoidFunction>(mockBeginCommandBuffer)},
        {"vkEndCommandBuffer", reinterpret_cast<PFN_vkVoidFunction>(mockEndCommandBuffer)},
        {"vkQueueSubmit", reinterpret_cast<PFN_vkVoidFunction>(mockQueueSubmit)},
        {"vkCmdPipelineBarrier", reinterpret_cast<PFN_vkVoidFunction>(mockCmdPipelineBarrier)},
        {"vkCmdUpdateBuffer", reinterpret_cast<PFN_vkVoidFunction>(mockCmdUpdateBuffer)},
        {"vkCmdBeginQuery", reinterpret_cast<PFN_vkVoidFunction>(mockCmdBeginQuery)},
        {"vkCmdEndQuery", reinterpret_cast<PFN_vkVoidFunction>(mockCmdEndQuery)},
        {"vkCmdResetQueryPool", reinterpret_cast<PFN_vkVoidFunction>(mockCmdResetQueryPool)},
        {"vkCmdCopyQueryPoolResults", reinterpret_cast<PFN_vkVoidFunction>(mockCmdCopyQueryPoolResults)},
        {"vkCmdBindPipeline", reinterpret_cast<PFN_vkVoidFunction>(mockCmdBindPipeline)},
        {"vkCmdPushConstants", reinterpret_cast<PFN_vkVoidFunction>(mockCmdPushConstants)},
        {"vkCmdDispatch", reinterpret_cast<PFN_vkVoidFunction>(mockCmdDispatch)},
        {"vkGetMemoryHostPointerPropertiesEXT", reinterpret_cast<PFN_vkVoidFunction>(mockGetMemoryHostPointerProperties)},
        {"vkCreateBuffer", reinterpret_cast<PFN_vkVoidFunction>(mockCreateBuffer)},
        {"vkDestroyBuffer", reinterpret_cast<PFN_vkVoidFunction>(mockDestroyBuffer)},
        {"vkGetBufferMemoryRequirements", reinterpret_cast<PFN_vkVoidFunction>(mockGetBufferMemoryRequirements)},
        {"vkAllocateMemory", reinterpret_cast<PFN_vkVoidFunction>(mockAllocateMemory)},
        {"vkFreeMemory", reinterpret_cast<PFN_vkVoidFunction>(mockFreeMemory)},
        {"vkMapMemory", reinterpret_cast<PFN_vkVoidFunction>(mockMapMemory)},
        {"vkUnmapMemory", reinterpret_cast<PFN_vkVoidFunction>(mockUnmapMemory)},
        {"vkBindBufferMemory", reinterpret_cast<PFN_vkVoidFunction>(mockBindBufferMemory)},
        {"vkGetBufferDeviceAddressKHR", reinterpret_cast<PFN_vkVoidFunction>(mockGetBufferDeviceAddress)},
    };
    const auto it = table.find(name);
    return it == table.end() ? nullptr : it->second;
}

Context mockContext() {
    static const auto device = reinterpret_cast<VkDevice>(mock.next++);
    static const auto queue = reinterpret_cast<VkQueue>(mock.next++);
    Context context{};
    context.bufferDeviceAddress = true;
    context.memory.memoryTypeCount = 1;
    context.memory.memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    context.memory.memoryHeapCount = 1;
    context.limits.nonCoherentAtomSize = 64;
    context.limits.minStorageBufferOffsetAlignment = 16;
    context.limits.minMemoryMapAlignment = 64;
    context.limits.maxStorageBufferRange = 0xffffffffu;
    context.limits.maxMemoryAllocationCount = 4096;
    context.limits.bufferImageGranularity = 1;
    context.limits.minUniformBufferOffsetAlignment = 16;
    context.memory.memoryHeaps[0].size = std::uint64_t{1} << 34u;
    context.memory.memoryHeaps[0].flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT;
    context.device = device;
    context.queue = queue;
    context.deviceProc = mockProc;
    context.hostImportAlignment = Alignment;
    return context;
}

bool watchHeaps = false;

struct Heap {
    std::byte* base = nullptr;
    void* raw = nullptr;
    bool watched = watchHeaps;
    bool first = false;
    bool second = false;
    std::size_t split = 0;

    Heap() {
        if (watched) {
#ifdef _WIN32
            raw = GuestArena::GuestArenaAllocate_nid_postfix(4 * RangeBytes, Alignment);
            if (raw != nullptr) GuestArena::GuestArenaCommit_nid_postfix(raw, 4 * RangeBytes, PAGE_READWRITE, 4 * RangeBytes);
            base = static_cast<std::byte*>(raw);
#else
            raw = mmap(nullptr, 4 * RangeBytes + Alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (raw == MAP_FAILED) raw = nullptr;
            base = raw != nullptr ? reinterpret_cast<std::byte*>((reinterpret_cast<std::uintptr_t>(raw) + Alignment - 1) / Alignment * Alignment) : nullptr;
#endif
            if (base != nullptr) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(base, 4 * RangeBytes);
        } else {
#ifdef _WIN32
            base = static_cast<std::byte*>(VirtualAlloc(nullptr, 4 * RangeBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
            base = static_cast<std::byte*>(std::aligned_alloc(Alignment, 4 * RangeBytes));
#endif
        }
        if (base == nullptr) throw std::runtime_error("cannot allocate the test heap");
        GuestAllocations::Mutation mutation;
        mutation.Add(base, RangeBytes, true, true, true);
        first = true;
    }

    void Grow() {
        GuestAllocations::Mutation mutation;
        mutation.Add(base + RangeBytes, split != 0 ? split : RangeBytes, true, true, true);
        if (split != 0) mutation.Add(base + RangeBytes + split, RangeBytes - split, true, true, true);
        second = true;
    }

    std::uint64_t Address(std::size_t offset = 0) const {
        return reinterpret_cast<std::uint64_t>(base) + offset;
    }

    ~Heap() {
        try {
            GuestAllocations::Mutation mutation;
            if (second && split != 0) mutation.Remove(base + RangeBytes + split);
            if (second) mutation.Remove(base + RangeBytes);
            if (first) mutation.Remove(base);
        } catch (...) {
        }
        if (watched) {
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(base, 4 * RangeBytes);
#ifdef _WIN32
            GuestArena::GuestArenaReset_nid_postfix(raw, 4 * RangeBytes);
            GuestArena::GuestArenaRelease_nid_postfix(raw, 4 * RangeBytes);
#else
            munmap(raw, 4 * RangeBytes + Alignment);
#endif
            return;
        }
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        std::free(base);
#endif
    }
};

struct ActiveRecorder {
    std::unique_ptr<Recorder> recorder;

    ActiveRecorder() {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder = std::make_unique<Recorder>(mockContext());
        recorder->Activate();
    }

    ~ActiveRecorder() {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder.reset();
    }
};

void PromoteThroughBuild(const Context& context) {
    GuestBufferMemory promoting(context);
    promoting.AcquireRegistered();
    promoting.Upload(true);
    promoting.WriteBack();
}

void WindowPromotionOutlivesTheHold() {
    struct RestoreWindow {
        ~RestoreWindow() { SetHostImportRangeWindow(std::uint64_t{64} << 20u); }
    } restore;
    SetHostImportRangeWindow(Alignment);
    Heap heap;
    ActiveRecorder active;
    auto& recorder = *active.recorder;
    const auto context = mockContext();
    VkBuffer retired = VK_NULL_HANDLE;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto* taken = HostImportFor(context, heap.Address(), 4096);
        Expect(taken != nullptr && taken->bytes == Alignment, "the first access did not import one window");
        if (taken == nullptr) return;
        retired = taken->buffer;
        const auto* whole = HostImportFor(context, heap.Address(), RangeBytes);
        Expect(whole != nullptr && whole->base == heap.Address() && whole->bytes == RangeBytes && whole->buffer != retired, "a held import window could not be promoted to its whole registered range");
        if (whole == nullptr) return;
        Expect(Live(retired) && taken->buffer == retired && taken->bytes == Alignment, "promotion invalidated the held window or its entry");
        recorder.Commands();
        recorder.Submit();
        recorder.Sync();
        Expect(Live(retired), "a sync inside the promoting hold destroyed its old window");
        recorder.Commands();
        recorder.Submit();
    }
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Expect(Live(retired), "the old window died while its hold's later batch was in flight");
        recorder.Sync();
    }
    Expect(!Live(retired), "the old window survived every batch of the promoting hold");
}

void IdleRetireOutlivesTheHold() {
    Heap heap;
    ActiveRecorder active;
    auto& recorder = *active.recorder;
    const auto context = mockContext();
    VkBuffer retired = VK_NULL_HANDLE;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto* taken = HostImportFor(context, heap.Address(), 4096);
        Expect(taken != nullptr, "the first range was not imported");
        if (taken == nullptr) return;
        retired = taken->buffer;
        Expect(recorder.Idle(), "the recorder is not idle before the drop");
        heap.Grow();
        PromoteThroughBuild(context);
        const auto* grown = HostImportFor(context, heap.Address(RangeBytes), 4096);
        Expect(grown != nullptr && grown->buffer != retired && grown->base == heap.Address() && grown->bytes == 2 * RangeBytes, "the next build did not import the grown run as one import replacing the first");
        Expect(Live(retired), "an import dropped with the recorder idle was destroyed at once, while the hold that took it can still record with it");
        Expect(HostImportCounters().retiredPinnedBytes == RangeBytes, "an import dropped with the recorder active but idle was not counted as pinned, although its hold keeps it");
        if (!Live(retired)) return;
        Expect(taken->buffer == retired && taken->base == heap.Address(), "the dropped import's entry changed under the hold that took it");
        recorder.Commands();
        recorder.Submit();
        recorder.Sync();
        Expect(Live(retired), "an import dropped in this hold was destroyed by a Sync inside the same hold");
        recorder.Commands();
        recorder.Submit();
        Expect(Live(retired), "an import dropped in this hold was destroyed while a batch the hold recorded afterwards is in flight");
    }
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Expect(Live(retired), "an import dropped in a hold was destroyed at the hold's unlock while a batch of that hold is in flight");
    }
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder.Sync();
    }
    Expect(!Live(retired), "the dropped import outlived every batch of its hold");
}

void BusyRetireOutlivesALaterBatch() {
    Heap heap;
    ActiveRecorder active;
    auto& recorder = *active.recorder;
    const auto context = mockContext();
    VkBuffer retired = VK_NULL_HANDLE;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder.Keep(std::make_shared<int>(0));
        const auto* taken = HostImportFor(context, heap.Address(), 4096);
        Expect(taken != nullptr, "the first range was not imported");
        if (taken == nullptr) return;
        retired = taken->buffer;
        heap.Grow();
        PromoteThroughBuild(context);
        Expect(HostImportFor(context, heap.Address(RangeBytes), 4096) != nullptr, "the next build did not import the grown run");
        mock.submitted.clear();
        recorder.Submit();
        recorder.Commands();
        recorder.Submit();
        Expect(mock.submitted.size() == 2, "the hold did not submit the keeping batch and the later one apart");
        if (mock.submitted.size() != 2) return;
        mock.signaled.at(mock.submitted[0]) = true;
        recorder.Reap();
        Expect(Live(retired), "the dropped import was destroyed when the batch open at the drop completed, while a later batch of the hold that may use it is in flight");
    }
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Expect(Live(retired), "the dropped import was destroyed at the hold's unlock, while a later batch of the hold that may use it is in flight");
        mock.signaled.at(mock.submitted[1]) = true;
        recorder.Reap();
    }
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder.Commands();
        recorder.Sync();
    }
    Expect(!Live(retired), "the dropped import outlived every batch of its hold");
}

void FailedRetireKeepsTheImport() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    std::size_t failed = 0;
    std::size_t failAfter = 0;
    for (;; ++failAfter) {
        if (failAfter == 4096) {
            Expect(false, "the allocation sweep over a retiring build did not end");
            return;
        }
        const auto at = "failing allocation " + std::to_string(failAfter) + " of a build that retires an import";
        Heap heap;
        ActiveRecorder active;
        auto& recorder = *active.recorder;
        const auto context = mockContext();
        const auto pinnedBefore = HostImportCounters().retiredPinnedBytes;
        bool reached = false;
        VkBuffer retired = VK_NULL_HANDLE;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            recorder.Keep(std::make_shared<int>(0));
            const auto* taken = HostImportFor(context, heap.Address(), 4096);
            Expect(taken != nullptr, at + ": the first range was not imported");
            if (taken == nullptr) return;
            retired = taken->buffer;
            heap.Grow();
            FailAllocationsAfter_nid_no_patch(failAfter);
            try {
                PromoteThroughBuild(context);
                static_cast<void>(HostImportFor(context, heap.Address(RangeBytes), 4096));
            } catch (const std::bad_alloc&) {
            }
            reached = !AllocationFailurePending_nid_no_patch();
            StopAllocationFailures_nid_no_patch();
            if (reached) {
                ++failed;
                Expect(Live(retired), at + ": the import was destroyed while the hold that took it can still record with it");
            }
            mock.submitted.clear();
            recorder.Submit();
            recorder.Commands();
            recorder.Submit();
            Expect(mock.submitted.size() == 2, at + ": the hold did not submit the batch open at the drop and a later one apart");
            if (mock.submitted.size() != 2) return;
            mock.signaled.at(mock.submitted[0]) = true;
            recorder.Reap();
            Expect(Live(retired), at + ": the import was destroyed when the batch open at the drop completed, while a later batch of the hold that took it is in flight");
        }
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            Expect(Live(retired), at + ": the import was destroyed at the unlock of the hold that took it, while a later batch of that hold is in flight");
            mock.signaled.at(mock.submitted[1]) = true;
            recorder.Reap();
            PromoteThroughBuild(context);
            static_cast<void>(HostImportFor(context, heap.Address(RangeBytes), 4096));
            recorder.Sync();
        }
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            recorder.Sync();
        }
        Expect(!Live(retired), at + ": the import outlived every batch of the holds that could use it");
        Expect(HostImportCounters().retiredPinnedBytes == pinnedBefore, at + ": the import's pinned bytes were still counted once it was released");
        if (!reached) break;
    }
    Expect(failed != 0, "no allocation of a build that retires an import failed");
    std::printf("a failed retirement: %zu failed allocations kept the import alive\n", failed);
#endif
}

bool RewatchRestoresTheWatch() {
    void* block = AllocateWatched(RangeBytes, Alignment);
    if (block == nullptr) return false;
    const auto address = reinterpret_cast<std::uint64_t>(block);
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> span{{{address, address + 4096}}};
    AgcDriver::GuestMemory::Unwatch(address, 4096);
    AgcDriver::GuestMemory::Rewatch(span);
    const bool restored = AgcDriver::GuestMemory::Watched(address, 4096);
    ReleaseWatched(block, RangeBytes);
    return restored;
}

void RefusedRewatchWaitsForAChange() {
    if (!RewatchRestoresTheWatch()) {
        std::printf("a refused rewatch: skipped, memory that left the write watch is never watched again here\n");
        return;
    }
    void* block = AllocateWatched(6 * RangeBytes, Alignment);
    if (block == nullptr) {
        std::printf("a refused rewatch: skipped, guest memory is not write-watched\n");
        return;
    }
    auto* bytes = static_cast<std::byte*>(block);
    struct Release {
        std::byte* bytes;
        bool first = false;
        bool rest = false;
        ~Release() {
            AgcDriver::GuestMemory::SetImportWalkFailureForTest(0);
            SetHostImportRangeWindow(std::uint64_t{64} << 20u);
            try {
                GuestAllocations::Mutation mutation;
                if (first) mutation.Remove(bytes);
                if (rest) {
                    mutation.Remove(bytes + RangeBytes);
                    mutation.Remove(bytes + 3 * RangeBytes);
                    mutation.Remove(bytes + 5 * RangeBytes);
                }
            } catch (...) {
            }
            ReleaseWatched(bytes, 6 * RangeBytes);
        }
    } release{bytes};
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(bytes, RangeBytes, true, true, true);
        mutation.Add(bytes + RangeBytes, RangeBytes, true, true, true);
        mutation.Add(bytes + 3 * RangeBytes, RangeBytes, true, true, true);
        mutation.Add(bytes + 5 * RangeBytes, RangeBytes, true, true, true);
        release.first = true;
        release.rest = true;
    }
    const auto first = reinterpret_cast<std::uint64_t>(bytes);
    const auto second = first + RangeBytes;
    const auto other = first + 3 * RangeBytes;
    const auto spare = first + 5 * RangeBytes;
    ActiveRecorder active;
    const auto context = mockContext();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    ClearHostImports(context.device);
    static_cast<void>(HostImportFor(context, first, RangeBytes));
    static_cast<void>(HostImportFor(context, second, RangeBytes));
    const auto* overFirst = ExistingHostImportFor(context, first, 4096);
    const auto* overSecond = ExistingHostImportFor(context, second, 4096);
    if (overFirst == nullptr || overSecond == nullptr || !overFirst->unwatched || !overSecond->unwatched || AgcDriver::GuestMemory::Watched(first, RangeBytes) || AgcDriver::GuestMemory::Watched(second, RangeBytes)) {
        std::printf("a refused rewatch: skipped, the registrations were not imported unwatched\n");
        ClearHostImports(context.device);
        return;
    }
    AgcDriver::GuestMemory::SetImportWalkFailureForTest(3, first);
    ClearHostImports(context.device);
    Expect(AgcDriver::GuestMemory::Watched(second, RangeBytes), "a refused rewatch: the registration beside a refused one was left unwatched");
    Expect(!AgcDriver::GuestMemory::Watched(first, RangeBytes), "a refused rewatch: the registration was watched again although its walk was refused");
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(other, RangeBytes);
    const auto* overOther = HostImportFor(context, other, RangeBytes);
    if (overOther == nullptr || !overOther->unwatched || AgcDriver::GuestMemory::Watched(other, RangeBytes)) {
        std::printf("a refused rewatch: skipped, the registration past the gap was not imported unwatched\n");
        ClearHostImports(context.device);
        return;
    }
    AgcDriver::GuestMemory::SetImportWalkFailureForTest(3, other);
    ClearHostImports(context.device);
    Expect(!AgcDriver::GuestMemory::Watched(other, RangeBytes), "a refused rewatch: a registration refused after a change over it was watched again");
    Expect(!AgcDriver::GuestMemory::Watched(first, RangeBytes), "a refused rewatch: a later refusal watched an earlier refused registration again");
    SetHostImportRangeWindow(Alignment);
    std::size_t window = 0;
    const auto walks = AgcDriver::GuestMemory::RewatchWalks();
    for (; window < 3; ++window) static_cast<void>(HostImportFor(context, spare + window * Alignment, 4096));
    Expect(AgcDriver::GuestMemory::RewatchWalks() == walks, "a refused rewatch: later drains walked a refused registration again although nothing changed since its refusal");
    AgcDriver::GuestMemory::SetImportWalkFailureForTest(0);
    static_cast<void>(HostImportFor(context, spare + window++ * Alignment, 4096));
    Expect(!AgcDriver::GuestMemory::Watched(first, RangeBytes), "a refused rewatch: a drain watched the refused registration again although nothing changed");
    Expect(!AgcDriver::GuestMemory::Watched(other, RangeBytes), "a refused rewatch: a drain watched a registration refused after a change over it again although nothing changed since");
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(first, RangeBytes);
    static_cast<void>(HostImportFor(context, spare + window++ * Alignment, 4096));
    Expect(AgcDriver::GuestMemory::Watched(first, RangeBytes), "a refused rewatch: the registration was left unwatched after its mapping changed, so the refused rewatch was forgotten");
    Expect(!AgcDriver::GuestMemory::Watched(other, RangeBytes), "a refused rewatch: a change over one refused registration retried another");
    ClearHostImports(context.device);
    SetHostImportRangeWindow(std::uint64_t{64} << 20u);
    const auto* overRefused = HostImportFor(context, other, RangeBytes);
    if (overRefused == nullptr || !overRefused->unwatched) {
        std::printf("a refused rewatch: skipped, the refused registration past the gap was not imported again\n");
        ClearHostImports(context.device);
        return;
    }
    ClearHostImports(context.device);
    Expect(AgcDriver::GuestMemory::Watched(other, RangeBytes), "a refused rewatch: a retired import over a refused registration did not retry its rewatch");
    const auto* again = HostImportFor(context, first, RangeBytes);
    if (again == nullptr || !again->unwatched || AgcDriver::GuestMemory::Watched(first, RangeBytes)) {
        std::printf("a refused rewatch: skipped, the registration was not imported unwatched again\n");
        ClearHostImports(context.device);
        return;
    }
    AgcDriver::GuestMemory::SetImportWalkFailureForTest(3, first);
    ClearHostImports(context.device);
    {
        GuestAllocations::Mutation mutation;
        mutation.Remove(bytes);
        release.first = false;
    }
    const auto removed = AgcDriver::GuestMemory::RewatchWalks();
    static_cast<void>(HostImportFor(context, other, 4096));
    Expect(AgcDriver::GuestMemory::RewatchWalks() == removed, "a refused rewatch: the drain walked the owed rewatch of a registration that is gone");
    ClearHostImports(context.device);
    active.recorder->Sync();
    std::printf("a refused rewatch: the registration beside it was watched again, unchanged drains walked neither of two refusals made at different generations, a change retried only the registration it covered and a removal dropped it\n");
}

void FailedDeviceChangeParksEveryImport() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    static const auto replacementDevice = reinterpret_cast<VkDevice>(mock.next++);
    std::size_t failed = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        if (failAfter == 4096) {
            Expect(false, "the allocation sweep over a device change did not end");
            return;
        }
        const auto at = "failing allocation " + std::to_string(failAfter) + " of a device change";
        Heap heap;
        Heap other;
        const auto context = mockContext();
        auto replacement = context;
        replacement.device = replacementDevice;
        bool reached = false;
        std::array<VkBuffer, 2> old{};
        {
            ActiveRecorder active;
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            const auto* first = HostImportFor(context, heap.Address(), 4096);
            const auto* second = HostImportFor(context, other.Address(), 4096);
            Expect(first != nullptr && second != nullptr, at + ": the ranges were not imported");
            if (first == nullptr || second == nullptr) return;
            old = {first->buffer, second->buffer};
            FailAllocationsAfter_nid_no_patch(failAfter);
            try {
                static_cast<void>(HostImportFor(replacement, heap.Address(), 4096));
            } catch (const std::bad_alloc&) {
            }
            reached = !AllocationFailurePending_nid_no_patch();
            StopAllocationFailures_nid_no_patch();
            if (reached) ++failed;
            static_cast<void>(HostImportFor(replacement, heap.Address(), 4096));
            Expect(HostImportsIdentity(replacement).device == replacement.device, at + ": a lookup after the failed device change left the imports on the old device");
            Expect(Live(old[0]) && Live(old[1]), at + ": an import of the old device was destroyed before its device was cleared");
        }
        ClearHostImports(context.device);
        Expect(!Live(old[0]) && !Live(old[1]), at + ": an import of the old device was never destroyed");
        ClearHostImports(replacement.device);
        if (!reached) break;
    }
    Expect(failed != 0, "no allocation of a device change failed");
    std::printf("a failed device change: %zu failed allocations parked every import of the old device\n", failed);
#endif
}

void RecentImportFollowsReplacement() {
    Heap heap;
    ActiveRecorder active;
    const auto context = mockContext();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto* first = HostImportFor(context, heap.Address(), 4096);
    Expect(first != nullptr, "the first range was not imported");
    if (first == nullptr) return;
    Expect(HostImportFor(context, heap.Address(), 4096) == first, "a repeated lookup did not find the same import");
    const auto retired = first->buffer;
    heap.Grow();
    PromoteThroughBuild(context);
    const auto* grown = HostImportFor(context, heap.Address(RangeBytes), 4096);
    Expect(grown != nullptr && grown->buffer != retired, "the next build did not import the grown run as a new import");
    if (grown == nullptr) return;
    Expect(HostImportFor(context, heap.Address(), 4096) == grown, "a lookup after the replacement served the retired import instead of the one that replaced it");
}

void ImportAtMap(const Context& context, const Heap& heap) {
    const auto range = GuestAllocations::GuestAllocationsLookup_nid_postfix(static_cast<std::uintptr_t>(heap.Address()), false);
    ImportMappedRanges(context, {range}, GuestAllocations::GuestAllocationsGeneration_nid_postfix(), false);
}

void MapImportOutlivesAnOlderLease(bool cached) {
    const std::string build = cached ? "a build over the cached address space" : "a build with its own lease";
    const auto context = mockContext();
    ClearHostImports(context.device);
    mock.importsAt.clear();
    Heap leased;
    ActiveRecorder active;
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Expect(HostImportFor(context, leased.Address(), 4096) != nullptr, "the leased range was not imported");
    if (cached) PromoteThroughBuild(context);
    const auto hits = AddressSpaceCounters().hits;
    GuestBufferMemory older(context);
    older.AcquireRegistered();
    Expect((AddressSpaceCounters().hits != hits) == cached, build + " did not take the lease this case is about");
    Heap mapped;
    ImportAtMap(context, mapped);
    Expect(mock.importsAt[mapped.Address()] == 1 && HostImportCovers(context, mapped.Address(), RangeBytes), "the range mapped after " + build + " was not imported at map");
    older.Upload(true);
    Expect(HostImportCovers(context, mapped.Address(), RangeBytes), build + " dropped the import of a range mapped after its lease");
    older.WriteBack();
    PromoteThroughBuild(context);
    Expect(HostImportCovers(context, mapped.Address(), RangeBytes) && mock.importsAt[mapped.Address()] == 1, "the range mapped after " + build + " was imported " + std::to_string(mock.importsAt[mapped.Address()]) + " times");
}

void OlderLeaseDropsAnImportBeingUnmapped() {
    const auto context = mockContext();
    ClearHostImports(context.device);
    Heap leased;
    ActiveRecorder active;
    std::atomic<bool> unmapped{false};
    std::thread unmap;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Expect(HostImportFor(context, leased.Address(), 4096) != nullptr, "the leased range was not imported");
        GuestBufferMemory older(context);
        older.AcquireRegistered();
        auto mapped = std::make_unique<Heap>();
        const auto address = mapped->Address();
        ImportAtMap(context, *mapped);
        const bool imported = HostImportCovers(context, address, RangeBytes);
        Expect(imported, "the range mapped after the lease was not imported at map");
        if (!imported) return;
        unmap = std::thread([&unmapped, heap = std::move(mapped)]() mutable {
            heap.reset();
            unmapped = true;
        });
        while (!GuestAllocations::GuestAllocationsRetiring_nid_no_patch() && !unmapped) std::this_thread::yield();
        Expect(!unmapped, "the unmap of an imported range did not wait for its import");
        older.Upload(true);
        Expect(!HostImportCovers(context, address, RangeBytes), "a build with an older lease kept the import of a range that is being unmapped");
        older.WriteBack();
    }
    unmap.join();
}

std::uint64_t PhysicalImportBytes() {
    std::uint64_t bytes = 0;
    for (const auto& [memory, size] : mock.importedMemories) bytes += size;
    return bytes;
}

struct RestoreBudget {
    ~RestoreBudget() { SetHostImportBudget(0); }
};

void PinnedBytesBoundTheBudget() {
    constexpr std::uint64_t budget = 8 * RangeBytes;
    const RestoreBudget restore;
    const auto context = mockContext();
    ClearHostImports(context.device);
    const auto baseline = PhysicalImportBytes();
    Heap heaps[3];
    ActiveRecorder active;
    auto& recorder = *active.recorder;
    SetHostImportBudget(budget);
    const auto promoted = [&](Heap& heap) { return ExistingHostImportFor(context, heap.Address(), 2 * RangeBytes) != nullptr; };
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Expect(HostImportCounters().retiredPinnedBytes == 0, "bytes were counted as retired and pinned before any import retired");
        for (auto& heap : heaps) Expect(HostImportFor(context, heap.Address(), 4096) != nullptr, "a first range was not imported");
        for (std::size_t index = 0; index < 2; ++index) {
            heaps[index].Grow();
            PromoteThroughBuild(context);
            Expect(HostImportFor(context, heaps[index].Address(RangeBytes), 4096) != nullptr && promoted(heaps[index]), "a grown run that fits the budget was not imported as one import");
        }
        auto counts = HostImportCounters();
        Expect(counts.retiredPinnedBytes == 2 * RangeBytes, "the replaced imports held by the recorder were not counted as retired and pinned: " + std::to_string(counts.retiredPinnedBytes));
        Expect(PhysicalImportBytes() - baseline == counts.liveBytes + counts.retiredPinnedBytes, "the live and retired bytes differ from the memory the driver holds");
        heaps[2].Grow();
        PromoteThroughBuild(context);
        static_cast<void>(HostImportFor(context, heaps[2].Address(RangeBytes), 4096));
        counts = HostImportCounters();
        Expect(!promoted(heaps[2]), "a grown run that fits the budget only when the imports it replaces and the retired imports are not counted was imported");
        Expect(counts.retiredPinnedBytes == 2 * RangeBytes && PhysicalImportBytes() - baseline == counts.liveBytes + counts.retiredPinnedBytes, "the counts differ from the memory the driver holds after the refused promotion");
        Expect(PhysicalImportBytes() - baseline <= budget, "the imports pin more than the budget");
        recorder.Commands();
        recorder.Submit();
    }
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Expect(HostImportCounters().retiredPinnedBytes == 2 * RangeBytes, "a hold ending released the retired imports while their batch is in flight");
        PromoteThroughBuild(context);
        Expect(!promoted(heaps[2]), "a build promoted the run while the retired imports are still pinned");
        recorder.Sync();
    }
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Expect(HostImportCounters().retiredPinnedBytes == 0, "the retired bytes were not released when the recorder completed");
        Expect(!promoted(heaps[2]), "the run was promoted before a build");
        const auto before = AddressSpaceCounters().rebuiltGrowth;
        const auto releases = AddressSpaceCounters().rebuiltGrowthRelease;
        PromoteThroughBuild(context);
        Expect(promoted(heaps[2]), "the run refused for pinned bytes was not promoted by the next build after the recorder released them, with no registry or budget change");
        Expect(AddressSpaceCounters().rebuiltGrowth == before + 1 && AddressSpaceCounters().rebuiltGrowthRelease == releases + 1, "the release did not wake the cached address space as a growth rebuild");
        Expect(PhysicalImportBytes() - baseline <= budget, "the imports pin more than the budget after the release");
    }
    ClearHostImports(context.device);
}

struct ReleaseOutcome {
    bool promoted = false;
    std::uint64_t hits = 0;
    std::uint64_t rebuiltGrowth = 0;
    std::uint64_t rebuiltGrowthRelease = 0;
    std::uint64_t releasesWithoutRoom = 0;
    bool laterRange = false;
    bool piece = false;
};

struct ReleaseCase {
    bool retireCredit = true;
    std::uint64_t budget = 5 * RangeBytes;
    std::uint64_t pieceWindow = 0;
    std::size_t split = 0;
    bool failedWindow = false;
};

template <std::size_t Heaps>
ReleaseOutcome ReleaseBesideARefusedRun(const ReleaseCase& release) {
    const auto budget = release.budget;
    const RestoreBudget restore;
    struct RestoreCredit {
        ~RestoreCredit() { SetImportRetireCredit(true); }
    } restoreCredit;
    const auto context = mockContext();
    ClearHostImports(context.device);
    Heap heaps[Heaps];
    heaps[1].split = release.split;
    ActiveRecorder active;
    auto& recorder = *active.recorder;
    SetHostImportBudget(budget);
    const auto imported = [&](Heap& heap) { return ExistingHostImportFor(context, heap.Address(), 2 * RangeBytes) != nullptr; };
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        for (auto& heap : heaps) Expect(HostImportFor(context, heap.Address(), 4096) != nullptr, "a first range was not imported");
        heaps[0].Grow();
        PromoteThroughBuild(context);
        Expect(imported(heaps[0]) && HostImportCounters().retiredPinnedBytes == RangeBytes, "a grown run that fits the budget was not imported over a held retired import");
        heaps[1].Grow();
        PromoteThroughBuild(context);
        Expect(!imported(heaps[1]), "a grown run past the budget was imported");
        recorder.Commands();
        recorder.Submit();
    }
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder.Sync();
    }
    ReleaseOutcome outcome;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Expect(HostImportCounters().retiredPinnedBytes == 0, "the retired bytes were not released when the recorder completed");
        SetImportRetireCredit(release.retireCredit);
        if (release.pieceWindow != 0) SetHostImportRangeWindow(release.pieceWindow);
        if (release.failedWindow) {
            struct RestoreBlocks {
                ~RestoreBlocks() { SetHostImportWindow(0); }
            } restoreBlocks;
            SetHostImportWindow(Alignment);
            mock.refusedPointer = heaps[1].Address(RangeBytes);
            mock.refusals = 0;
            Expect(HostImportFor(context, heaps[1].Address(RangeBytes), 4096) == nullptr && mock.refusals == 1, "the import of the grown range's first window was not refused where the mock refuses it");
            Expect(HostImportFor(context, heaps[1].Address(RangeBytes), 4096) == nullptr && mock.refusals == 1, "the grown range's first window was tried again after its import failed");
        }
        const auto before = AddressSpaceCounters();
        PromoteThroughBuild(context);
        PromoteThroughBuild(context);
        const auto after = AddressSpaceCounters();
        outcome = {imported(heaps[1]), after.hits - before.hits, after.rebuiltGrowth - before.rebuiltGrowth, after.rebuiltGrowthRelease - before.rebuiltGrowthRelease, after.releasesWithoutRoom - before.releasesWithoutRoom, ExistingHostImportFor(context, heaps[1].Address(RangeBytes), RangeBytes) != nullptr, ExistingHostImportFor(context, heaps[1].Address(RangeBytes), Alignment) != nullptr};
        mock.refusedPointer = 0;
        Expect(HostImportCounters().liveBytes <= budget, "the live imports exceed the budget after the release");
    }
    ClearHostImports(context.device);
    return outcome;
}

void ReleaseWithoutRoomKeepsTheSpace() {
    const auto counted = ReleaseBesideARefusedRun<4>({});
    Expect(!counted.promoted, "a grown run that does not fit beside the pinned bytes, its own import credited, was imported");
    Expect(counted.rebuiltGrowth == 0 && counted.releasesWithoutRoom == 1 && counted.hits >= 2, "a release that left no room for the refused run rebuilt the address space: " + std::to_string(counted.rebuiltGrowth) + " growth rebuilds, " + std::to_string(counted.releasesWithoutRoom) + " releases without room, " + std::to_string(counted.hits) + " hits in 2 builds");
}

void ReleaseThatFitsOnlyALaterRangeRebuilds() {
    const auto counted = ReleaseBesideARefusedRun<3>({.retireCredit = false});
    Expect(!counted.promoted, "a grown run that fits only with credit for the import it replaces was imported with the retire credit off");
    Expect(counted.laterRange && counted.rebuiltGrowth == 1 && counted.rebuiltGrowthRelease == 1 && counted.releasesWithoutRoom == 0, "a release that left room for the run's new range alone did not wake one growth rebuild that imports it: range imported " + std::to_string(counted.laterRange) + ", " + std::to_string(counted.rebuiltGrowth) + " growth rebuilds, " + std::to_string(counted.rebuiltGrowthRelease) + " after a release, " + std::to_string(counted.releasesWithoutRoom) + " releases without room");
}

struct RestoreWindow {
    ~RestoreWindow() { SetHostImportRangeWindow(std::uint64_t{64} << 20u); }
};

struct WatchHeaps {
    WatchHeaps() { watchHeaps = true; }
    ~WatchHeaps() { watchHeaps = false; }
};

bool HeapsWatched(const char* what) {
#ifdef _WIN32
    const bool watchable = GuestArena::GuestArenaAvailable_nid_postfix() && GuestArena::GuestArenaWriteWatched_nid_postfix();
#else
    const bool watchable = GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix();
#endif
    if (watchable) {
        const WatchHeaps watching;
        Heap probe;
        if (AgcDriver::GuestMemory::Watched(probe.Address(), RangeBytes)) return true;
    }
    std::printf("skipped the %s case: guest memory is not write-watched here\n", what);
    return false;
}

void ReleaseThatFitsOnlyAPieceRebuilds() {
    const RestoreWindow restoreWindow;
    if (!HeapsWatched("piece release")) return;
    const WatchHeaps watching;
    const auto counted = ReleaseBesideARefusedRun<4>({.budget = 5 * RangeBytes + RangeBytes / 2, .pieceWindow = Alignment});
    Expect(!counted.laterRange, "a range larger than the room beside the pinned bytes was imported whole");
    Expect(counted.piece && counted.rebuiltGrowthRelease == 1 && counted.releasesWithoutRoom == 0, "a release that left room for one import window of a watched range did not wake one growth rebuild that imports it: window imported " + std::to_string(counted.piece) + ", " + std::to_string(counted.rebuiltGrowth) + " growth rebuilds, " + std::to_string(counted.rebuiltGrowthRelease) + " after a release, " + std::to_string(counted.releasesWithoutRoom) + " releases without room");
}

void ReleaseBesideAFailedPieceKeepsTheSpace() {
    const RestoreWindow restoreWindow;
    if (!HeapsWatched("failed piece release")) return;
    const WatchHeaps watching;
    const auto counted = ReleaseBesideARefusedRun<4>({.budget = 5 * RangeBytes + RangeBytes / 2, .pieceWindow = Alignment, .failedWindow = true});
    Expect(!counted.piece && !counted.laterRange, "a window whose import keeps failing was imported after the release");
    Expect(counted.rebuiltGrowth == 0 && counted.releasesWithoutRoom == 1 && counted.hits >= 2, "a release that left room only for a window whose import keeps failing rebuilt the address space: " + std::to_string(counted.rebuiltGrowth) + " growth rebuilds, " + std::to_string(counted.releasesWithoutRoom) + " releases without room, " + std::to_string(counted.hits) + " hits in 2 builds");
}

void ReleaseBesideAMisalignedPieceKeepsTheSpace() {
    const RestoreWindow restoreWindow;
    if (!HeapsWatched("misaligned piece release")) return;
    const WatchHeaps watching;
    const auto counted = ReleaseBesideARefusedRun<4>({.budget = 5 * RangeBytes + RangeBytes / 2, .pieceWindow = Alignment, .split = Alignment + Alignment / 4});
    Expect(!counted.promoted && !counted.piece, "a range whose only import window ends off the import alignment was imported after the release");
    Expect(counted.rebuiltGrowth == 0 && counted.releasesWithoutRoom == 1 && counted.hits >= 2, "a release that left room for a window of a range whose last window ends off the import alignment rebuilt the address space: " + std::to_string(counted.rebuiltGrowth) + " growth rebuilds, " + std::to_string(counted.releasesWithoutRoom) + " releases without room, " + std::to_string(counted.hits) + " hits in 2 builds");
}

void ReleaseThatFitsTheRunWithItsOwnImportRebuilds() {
    const auto counted = ReleaseBesideARefusedRun<3>({});
    Expect(counted.promoted, "a grown run that fits once the import it replaces is credited was not imported after the release");
    Expect(counted.rebuiltGrowth == 1 && counted.rebuiltGrowthRelease == 1 && counted.releasesWithoutRoom == 0, "a release that made room for the refused run through its own import did not wake one growth rebuild: " + std::to_string(counted.rebuiltGrowth) + " growth rebuilds, " + std::to_string(counted.rebuiltGrowthRelease) + " after a release, " + std::to_string(counted.releasesWithoutRoom) + " releases without room");
}

#ifndef __APPLE__
struct ReadTrap {
    explicit ReadTrap(std::uint64_t address) : address(static_cast<std::uintptr_t>(address)) {
        static_cast<void>(GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix([](std::uintptr_t begin, std::uintptr_t end) { GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(begin, end - begin); }));
        held = GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(this->address, Bytes);
    }
    ~ReadTrap() { Release(); }
    ReadTrap(const ReadTrap&) = delete;
    ReadTrap& operator=(const ReadTrap&) = delete;
    void Release() {
        if (held) GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(address, Bytes);
        held = false;
    }
    static constexpr std::size_t Bytes = 4096;
    std::uintptr_t address;
    bool held = false;
};

void ReleasedReadTrapWakesTheRefusedRun() {
    if (!HeapsWatched("read trap release")) return;
    const WatchHeaps watching;
    const auto context = mockContext();
    ClearHostImports(context.device);
    Heap heap;
    ActiveRecorder active;
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto promoted = [&] { return ExistingHostImportFor(context, heap.Address(), 2 * RangeBytes) != nullptr; };
    Expect(HostImportFor(context, heap.Address(), 4096) != nullptr, "the first range was not imported");
    ReadTrap blocking(heap.Address());
    ReadTrap elsewhere(heap.Address(3 * RangeBytes));
    if (!blocking.held || !elsewhere.held) {
        std::printf("skipped the read trap release case: read traps are unavailable here\n");
        return;
    }
    heap.Grow();
    PromoteThroughBuild(context);
    Expect(!promoted(), "a run was imported over a read trap");
    PromoteThroughBuild(context);
    const auto refused = AddressSpaceCounters();
    PromoteThroughBuild(context);
    Expect(AddressSpaceCounters().hits == refused.hits + 1 && AddressSpaceCounters().rebuiltGrowth == refused.rebuiltGrowth, "a run refused over a read trap that still stands rebuilt the address space");
    elsewhere.Release();
    PromoteThroughBuild(context);
    Expect(AddressSpaceCounters().hits == refused.hits + 2 && AddressSpaceCounters().rebuiltGrowth == refused.rebuiltGrowth, "a read trap released outside the refused run rebuilt the address space");
    blocking.Release();
    Expect(!promoted(), "the refused run was imported before a build");
    PromoteThroughBuild(context);
    Expect(promoted(), "the run refused over a read trap was not imported by the next build after the trap was released");
    Expect(AddressSpaceCounters().rebuiltGrowth == refused.rebuiltGrowth + 1, "the released read trap did not wake the cached address space as one growth rebuild");
    PromoteThroughBuild(context);
    const auto settled = AddressSpaceCounters();
    PromoteThroughBuild(context);
    Expect(AddressSpaceCounters().hits == settled.hits + 1 && AddressSpaceCounters().rebuiltGrowth == refused.rebuiltGrowth + 1, "the address space was rebuilt again after the refused run was imported");
    ClearHostImports(context.device);
}
#endif

#ifdef _WIN32
struct OpenStore {
    explicit OpenStore(std::uint64_t address) : write(std::make_unique<GuestArena::HostWrite>(reinterpret_cast<void*>(address), 4096)) {
        if (!write->Open()) throw std::runtime_error("cannot open a host store over the test heap");
    }
    void End() { write.reset(); }
    std::unique_ptr<GuestArena::HostWrite> write;
};

void EndedHostStoreWakesTheDeferredRange() {
    if (!HeapsWatched("ended host store")) return;
    const WatchHeaps watching;
    const auto context = mockContext();
    ClearHostImports(context.device);
    Heap heap;
    ActiveRecorder active;
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto imported = [&] { return ExistingHostImportFor(context, heap.Address(), RangeBytes) != nullptr; };
    OpenStore blocking(heap.Address());
    OpenStore elsewhere(heap.Address(3 * RangeBytes));
    PromoteThroughBuild(context);
    Expect(!imported(), "a range was imported under an open host store");
    const auto deferred = AddressSpaceCounters();
    PromoteThroughBuild(context);
    Expect(AddressSpaceCounters().hits == deferred.hits + 1 && AddressSpaceCounters().rebuiltGrowth == deferred.rebuiltGrowth, "a range deferred by a host store that is still open rebuilt the address space");
    elsewhere.End();
    PromoteThroughBuild(context);
    Expect(AddressSpaceCounters().hits == deferred.hits + 2 && AddressSpaceCounters().rebuiltGrowth == deferred.rebuiltGrowth, "a host store that ended outside the deferred range rebuilt the address space");
    blocking.End();
    PromoteThroughBuild(context);
    Expect(imported(), "the range deferred by a host store was not imported by the next build after the store ended");
    Expect(AddressSpaceCounters().rebuiltGrowth == deferred.rebuiltGrowth + 1, "the ended host store did not wake the cached address space as one growth rebuild");
    PromoteThroughBuild(context);
    Expect(AddressSpaceCounters().hits == deferred.hits + 3 && AddressSpaceCounters().rebuiltGrowth == deferred.rebuiltGrowth + 1, "the address space was rebuilt again after the deferred range was imported");
    ClearHostImports(context.device);
}

void EndedHostStoresWakeOneRebuildAFrame() {
    if (!HeapsWatched("one host store rebuild a frame")) return;
    const WatchHeaps watching;
    const auto context = mockContext();
    ClearHostImports(context.device);
    ActiveRecorder active;
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto imported = [&](const Heap& heap) { return ExistingHostImportFor(context, heap.Address(), RangeBytes) != nullptr; };
    const auto defer = [&](const Heap& heap) {
        OpenStore blocking(heap.Address());
        PromoteThroughBuild(context);
        Expect(!imported(heap), "a range was imported under an open host store");
    };
    Heap first;
    defer(first);
    PromoteThroughBuild(context);
    Expect(imported(first), "the first range deferred in a frame was not imported by the next build after its store ended");
    Heap second;
    defer(second);
    const auto deferred = AddressSpaceCounters();
    PromoteThroughBuild(context);
    PromoteThroughBuild(context);
    Expect(!imported(second) && AddressSpaceCounters().hits == deferred.hits + 2 && AddressSpaceCounters().rebuiltGrowth == deferred.rebuiltGrowth, "ended host stores rebuilt the address space more than once in one frame");
    NoteHostImportFrame();
    PromoteThroughBuild(context);
    Expect(imported(second) && AddressSpaceCounters().rebuiltGrowth == deferred.rebuiltGrowth + 1, "the range deferred again was not imported by the first build of the next frame");
    ClearHostImports(context.device);
}

void EndedHostStoreWakesTheDeferredGrowth(bool rebuiltMeanwhile) {
    const auto context = mockContext();
    ClearHostImports(context.device);
    Heap heap;
    std::unique_ptr<Heap> other;
    ActiveRecorder active;
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto promoted = [&] { return ExistingHostImportFor(context, heap.Address(), 2 * RangeBytes) != nullptr; };
    Expect(HostImportFor(context, heap.Address(), 4096) != nullptr, "the first range was not imported");
    OpenStore blocking(heap.Address());
    heap.Grow();
    PromoteThroughBuild(context);
    if (rebuiltMeanwhile) {
        other = std::make_unique<Heap>();
        PromoteThroughBuild(context);
    }
    Expect(!promoted(), "a grown run was imported under an open host store");
    const auto deferred = AddressSpaceCounters();
    PromoteThroughBuild(context);
    Expect(AddressSpaceCounters().hits == deferred.hits + 1, "a grown run deferred by a host store that is still open rebuilt the address space");
    blocking.End();
    PromoteThroughBuild(context);
    Expect(promoted(), std::string("the grown run deferred by a host store was not imported by the next build after the store ended") + (rebuiltMeanwhile ? ", with a rebuild while the store was open" : ""));
    Expect(AddressSpaceCounters().rebuiltGrowth == deferred.rebuiltGrowth + 1, "the ended host store did not wake the cached address space as one growth rebuild for the grown run");
    ClearHostImports(context.device);
}
#endif

void RepeatedPromotionsStayInTheBudget() {
    constexpr std::uint64_t budget = 4 * RangeBytes;
    const RestoreBudget restore;
    const auto context = mockContext();
    ClearHostImports(context.device);
    const auto baseline = PhysicalImportBytes();
    Heap heaps[3];
    ActiveRecorder active;
    auto& recorder = *active.recorder;
    SetHostImportBudget(budget);
    std::uint64_t peak = 0;
    std::uint64_t promoted = 0;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        for (auto& heap : heaps) {
            const auto* taken = HostImportFor(context, heap.Address(), 4096);
            peak = std::max(peak, PhysicalImportBytes() - baseline);
            if (taken == nullptr) continue;
            heap.Grow();
            PromoteThroughBuild(context);
            const auto* grown = HostImportFor(context, heap.Address(RangeBytes), 4096);
            if (grown != nullptr && grown->bytes == 2 * RangeBytes) ++promoted;
            peak = std::max(peak, PhysicalImportBytes() - baseline);
        }
        recorder.Commands();
        recorder.Submit();
    }
    Expect(peak <= budget, "repeated promotions with their old imports held pinned " + std::to_string(peak) + " bytes of a " + std::to_string(budget) + " byte budget");
    Expect(promoted >= 1 && promoted < 3, "the promotions did not fill the budget and then stay queued: " + std::to_string(promoted) + " of 3 promoted");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder.Sync();
    }
    Expect(HostImportCounters().retiredPinnedBytes == 0, "the retired bytes were not all released");
    ClearHostImports(context.device);
}

void RetiredBytesReleaseOnce() {
    const auto context = mockContext();
    ClearHostImports(context.device);
    Heap heap;
    ActiveRecorder active;
    auto& recorder = *active.recorder;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Expect(HostImportFor(context, heap.Address(), 4096) != nullptr, "the first range was not imported");
        heap.Grow();
        PromoteThroughBuild(context);
        Expect(HostImportFor(context, heap.Address(RangeBytes), 4096) != nullptr, "the grown run was not imported");
        Expect(HostImportCounters().retiredPinnedBytes == RangeBytes, "the replaced import was not counted as retired and pinned");
        recorder.Commands();
        recorder.Submit();
    }
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        ClearHostImports(context.device);
        Expect(HostImportCounters().retiredPinnedBytes == RangeBytes && HostImportCounters().liveBytes == 0, "dropping the live imports released a retired import a batch still holds");
        recorder.Sync();
        recorder.Sync();
        recorder.Reap();
    }
    Expect(HostImportCounters().retiredPinnedBytes == 0, "a retired import was released more or fewer than once: " + std::to_string(HostImportCounters().retiredPinnedBytes) + " bytes remain");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        ClearHostImports(context.device);
        recorder.Sync();
    }
    Expect(HostImportCounters().retiredPinnedBytes == 0, "an import dropped after its holder released changed the retired bytes");
}

void ParkedImportsStayPinned() {
    const auto context = mockContext();
    ClearHostImports(context.device);
    Heap heap;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Expect(HostImportFor(context, heap.Address(), 4096) != nullptr, "the first range was not imported");
        auto elsewhere = context;
        elsewhere.device = reinterpret_cast<VkDevice>(mock.next++);
        static_cast<void>(HostImportFor(elsewhere, heap.Address(), 4096));
        Expect(HostImportCounters().retiredPinnedBytes >= RangeBytes, "an import parked by a device change was not counted as pinned");
        ClearHostImports(context.device);
    }
    Expect(HostImportCounters().retiredPinnedBytes == 0, "a parked import destroyed by ClearHostImports left its bytes counted");
}

}

int main() {
#ifdef _WIN32
    _putenv_s("APS5_RELEASE_ON_UNLOCK", "1");
#else
    setenv("APS5_RELEASE_ON_UNLOCK", "1", 1);
    setenv("APS5_WRITE_WATCH_IMPORTS", "unwatch", 1);
#endif
    try {
        WindowPromotionOutlivesTheHold();
        IdleRetireOutlivesTheHold();
        BusyRetireOutlivesALaterBatch();
        FailedRetireKeepsTheImport();
        RefusedRewatchWaitsForAChange();
        FailedDeviceChangeParksEveryImport();
        AgcDriver::Tests::RunHostImportFailureTests(mockContext(), false);
        RecentImportFollowsReplacement();
        MapImportOutlivesAnOlderLease(false);
        MapImportOutlivesAnOlderLease(true);
        OlderLeaseDropsAnImportBeingUnmapped();
        PinnedBytesBoundTheBudget();
        ReleaseWithoutRoomKeepsTheSpace();
        ReleaseThatFitsTheRunWithItsOwnImportRebuilds();
        ReleaseThatFitsOnlyALaterRangeRebuilds();
        ReleaseThatFitsOnlyAPieceRebuilds();
        ReleaseBesideAFailedPieceKeepsTheSpace();
        ReleaseBesideAMisalignedPieceKeepsTheSpace();
#ifndef __APPLE__
        ReleasedReadTrapWakesTheRefusedRun();
#endif
#ifdef _WIN32
        EndedHostStoreWakesTheDeferredRange();
        EndedHostStoreWakesTheDeferredGrowth(false);
        EndedHostStoreWakesTheDeferredGrowth(true);
#endif
        RepeatedPromotionsStayInTheBudget();
        RetiredBytesReleaseOnce();
        ParkedImportsStayPinned();
#ifdef _WIN32
        EndedHostStoresWakeOneRebuildAFrame();
#endif
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    if (failures != 0) {
        std::fprintf(stderr, "%d host import retire checks failed\n", failures);
        return 1;
    }
    std::printf("host import retire tests passed\n");
    return 0;
}
