#include "HostImportFailure.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BufferPool.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "WatchedBlock.hpp"
#ifdef APS5_AGC_ALLOCATION_COUNT
#include "AllocationCounter.hpp"
#endif
#ifdef _WIN32
#include "prx/libc/include/GuestArena.hpp"
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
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
    std::map<VkDeviceMemory, std::vector<std::byte>> contents;
    std::uint64_t nextAddress = 0x500000000ull;
    VkResult createBufferResult = VK_SUCCESS;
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
std::array<VkBuffer, 16> copySources{};
std::array<VkBuffer, 16> copyDestinations{};
std::size_t copiesRecorded = 0;

VKAPI_ATTR void VKAPI_CALL mockCmdCopyBuffer(VkCommandBuffer, VkBuffer source, VkBuffer destination, std::uint32_t, const VkBufferCopy*) {
    if (copiesRecorded < copyDestinations.size()) {
        copySources[copiesRecorded] = source;
        copyDestinations[copiesRecorded] = destination;
    }
    ++copiesRecorded;
}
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
    if (mock.createBufferResult != VK_SUCCESS) return mock.createBufferResult;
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
        if (link->sType == VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT) mock.importedMemories[*memory] = info->allocationSize;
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
        {"vkCmdCopyBuffer", reinterpret_cast<PFN_vkVoidFunction>(mockCmdCopyBuffer)},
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

void FailedReconcileWalksAgain() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    constexpr std::uint64_t defaultWindow = std::uint64_t{64} << 20u;
    struct RestoreWindow {
        ~RestoreWindow() { SetHostImportRangeWindow(defaultWindow); }
    } restore;
    std::size_t failed = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        if (failAfter == 4096) {
            Expect(false, "the allocation sweep over a reconciliation did not end");
            return;
        }
        const auto at = "failing allocation " + std::to_string(failAfter) + " of a reconciliation";
        SetHostImportRangeWindow(defaultWindow);
        Heap heap;
        ActiveRecorder active;
        const auto context = mockContext();
        bool reached = false;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            Expect(HostImportFor(context, heap.Address(), 4096) != nullptr, at + ": the first range was not imported");
            heap.Grow();
            SetHostImportRangeWindow(defaultWindow / 2);
            FailAllocationsAfter_nid_no_patch(failAfter);
            try {
                static_cast<void>(HostImportSerial(context, heap.Address(), 4096, true));
            } catch (const std::bad_alloc&) {
            }
            reached = !AllocationFailurePending_nid_no_patch();
            StopAllocationFailures_nid_no_patch();
            if (reached) {
                ++failed;
                Expect(HostImportsIdentity(context).device == VK_NULL_HANDLE, at + ": the imports were reported reconciled with the registry although the walk failed");
            }
            static_cast<void>(HostImportSerial(context, heap.Address(), 4096, true));
            Expect(HostImportsIdentity(context).device == context.device, at + ": a lookup after the failed walk left the imports unreconciled");
            PromoteThroughBuild(context);
            Expect(ExistingHostImportFor(context, heap.Address(), 2 * RangeBytes) != nullptr, at + ": the grown run of a kept import was never promoted after the walk that saw it failed");
        }
        if (!reached) break;
    }
    Expect(failed != 0, "no allocation of a reconciliation failed");
    std::printf("a failed reconciliation: %zu failed allocations left the walk to the next lookup\n", failed);
#endif
}

void FailedWalkKeepsTheGrowthOfAnUntouchedImport() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    constexpr std::uint64_t window = 2 * Alignment;
    struct RestoreWindows {
        ~RestoreWindows() {
            SetHostImportWindow(0);
            SetHostImportRangeWindow(std::uint64_t{64} << 20u);
        }
    } restore;
    std::size_t failed = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        if (failAfter == 4096) {
            Expect(false, "the allocation sweep over a partial walk did not end");
            return;
        }
        const auto at = "failing allocation " + std::to_string(failAfter) + " of a walk retried by an upload";
        Heap heap;
        ActiveRecorder active;
        const auto context = mockContext();
        const auto address = (heap.Address(2 * RangeBytes) + window - 1) & ~(window - 1);
        auto* first = reinterpret_cast<void*>(address);
        auto* second = reinterpret_cast<void*>(address + Alignment);
        bool reached = false;
        struct Registrations {
            void* first;
            void* second;
            bool added = false;
            ~Registrations() {
                try {
                    GuestAllocations::Mutation mutation;
                    if (added) mutation.Remove(second);
                    mutation.Remove(first);
                } catch (...) {
                }
            }
        } registrations{first, second};
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            ClearHostImports(context.device);
            SetHostImportWindow(0);
            SetHostImportRangeWindow(std::uint64_t{64} << 20u);
            {
                GuestAllocations::Mutation mutation;
                mutation.Add(first, Alignment, true, true, true);
            }
            const auto* small = HostImportFor(context, address, 4096);
            Expect(small != nullptr && small->bytes == Alignment, at + ": the first registration was not imported alone");
            if (small == nullptr) return;
            const auto serial = HostImportSerial(context, address, 4096, false);
            Expect(HostImportCounters().growing == 0, at + ": a run was owed growth before the adjacent registration");
            {
                GuestAllocations::Mutation mutation;
                mutation.Add(second, Alignment, true, true, true);
                registrations.added = true;
            }
            SetHostImportWindow(window);
            {
                GuestBufferMemory attempt(context);
                attempt.UploadPrepare(false);
                FailAllocationsAfter_nid_no_patch(failAfter);
                try {
                    attempt.UploadFinish(false);
                } catch (const std::bad_alloc&) {
                }
                reached = !AllocationFailurePending_nid_no_patch();
                StopAllocationFailures_nid_no_patch();
            }
            if (reached) {
                ++failed;
                Expect(HostImportsIdentity(context).device == VK_NULL_HANDLE, at + ": the imports were reported reconciled although the walk failed");
            }
            {
                GuestBufferMemory retry(context);
                retry.Upload(false);
                retry.WriteBack();
            }
            Expect(HostImportsIdentity(context).device == context.device, at + ": the upload after the failed walk left the imports unreconciled");
            Expect(HostImportCounters().growing == 1, at + ": the walk after the failed one did not owe the kept import its grown run");
            Expect(HostImportSerial(context, address, 4096, false) == serial, at + ": the kept import was replaced");
            ClearHostImports(context.device);
        }
        if (!reached) break;
    }
    Expect(failed != 0, "no allocation of a walk retried by an upload failed");
    std::printf("a failed walk retried by an upload: %zu failed allocations kept the growth of an untouched import\n", failed);
#endif
}

constexpr std::uint64_t ShadowUnitBytes = 65536;

struct ShadowedUnit {
    const Context& context;
    const HostImport& import;
    std::uint64_t unit;
    std::shared_ptr<ShadowSlab> slab;

    void Mark(std::uint64_t generation) const {
        const ShadowedRange range{unit, unit + ShadowUnitBytes, slab};
        MarkShadowed(import, std::span(&range, 1), generation);
    }

    bool Live() const { return AnyShadowedOverlaps(unit, ShadowUnitBytes); }

    std::size_t Publish() const { return PublishShadow(unit, ShadowUnitBytes, PublishScope::Whole, PublishReason::Address); }
};

bool shadowSkipped = false;

template<typename Body>
bool WithShadowedUnit(const char* what, const std::string& at, Body body) {
    if (!UnitShadowEnabled()) {
        std::printf("%s: skipped, unit shadows are off\n", what);
        shadowSkipped = true;
        return false;
    }
    void* block = AllocateWatched(RangeBytes, Alignment);
    if (block == nullptr) {
        std::printf("%s: skipped, guest memory is not write-watched\n", what);
        shadowSkipped = true;
        return false;
    }
    struct Release {
        void* block;
        ~Release() {
            try {
                GuestAllocations::Mutation mutation;
                mutation.Remove(block);
            } catch (...) {
            }
            ReleaseWatched(block, RangeBytes);
        }
    } release{block};
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(block, RangeBytes, true, true, true);
    }
    ActiveRecorder active;
    const auto context = mockContext();
    static_cast<void>(GetBufferPool(context));
    const auto unit = reinterpret_cast<std::uint64_t>(block);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto* import = HostImportFor(context, unit, RangeBytes);
    Expect(import != nullptr, at + ": the block was not imported");
    if (import == nullptr) return false;
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> span{{{unit, unit + ShadowUnitBytes}}};
    if (!AgcDriver::GuestMemory::Watched(unit, ShadowUnitBytes)) AgcDriver::GuestMemory::Rewatch(span);
    if (!AgcDriver::GuestMemory::Watched(unit, ShadowUnitBytes)) {
        std::printf("%s: skipped, the imported unit is not write-watched, so it takes no shadow\n", what);
        shadowSkipped = true;
        return false;
    }
    static_cast<void>(AgcDriver::GuestMemory::CollectWritesUncached(unit, ShadowUnitBytes));
    auto destination = ShadowDestinationFor(context, *import, unit, unit + ShadowUnitBytes);
    Expect(destination.has_value(), at + ": no shadow slab was made for a unit of the import");
    if (!destination) return false;
    ShadowedUnit shadowed{context, *import, unit, destination->slab};
    shadowed.Mark(AgcDriver::GuestMemory::TrackerGeneration());
    destination.reset();
    Expect(shadowed.Live(), at + ": the unit was not shadowed");
    body(shadowed);
    active.recorder->Sync();
    return true;
}

void FailedPublishKeepsTheUnitLive() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    std::size_t failed = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        if (failAfter == 4096) {
            Expect(false, "the allocation sweep over a shadow publish did not end");
            return;
        }
        const auto at = "failing allocation " + std::to_string(failAfter) + " of a shadow publish";
        bool reached = false;
        const bool ran = WithShadowedUnit("a failed shadow publish", at, [&](const ShadowedUnit& shadowed) {
            std::size_t published = 0;
            FailAllocationsAfter_nid_no_patch(failAfter);
            try {
                published = shadowed.Publish();
            } catch (const std::bad_alloc&) {
            }
            reached = !AllocationFailurePending_nid_no_patch();
            StopAllocationFailures_nid_no_patch();
            if (reached) {
                ++failed;
                Expect(shadowed.Live(), at + ": a publish that failed marked the unit published, so its results never reach guest memory");
                published = shadowed.Publish();
            }
            Expect(published == 1, at + ": the publish copied " + std::to_string(published) + " units, not the shadowed one");
            Expect(!shadowed.Live(), at + ": the unit was still shadowed after its publish");
        });
        if (!ran) return;
        if (!reached) break;
    }
    Expect(failed != 0, "no allocation of a shadow publish failed");
    std::printf("a failed shadow publish: %zu failed allocations left the unit to the next publish\n", failed);
#endif
}

void FailedCpuPublishKeepsItsBuffer() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    std::size_t failed = 0;
    std::size_t recorded = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        if (failAfter == 4096) {
            Expect(false, "the allocation sweep over a CPU shadow publish did not end");
            return;
        }
        const auto at = "failing allocation " + std::to_string(failAfter) + " of a CPU shadow publish";
        bool reached = false;
        const bool ran = WithShadowedUnit("a failed CPU shadow publish", at, [&](const ShadowedUnit& shadowed) {
            const PublishOnCpuScope onCpu;
            std::size_t published = 0;
            copiesRecorded = 0;
            FailAllocationsAfter_nid_no_patch(failAfter);
            try {
                published = shadowed.Publish();
            } catch (const std::bad_alloc&) {
            }
            reached = !AllocationFailurePending_nid_no_patch();
            StopAllocationFailures_nid_no_patch();
            if (reached) {
                ++failed;
                const auto copied = std::min(copiesRecorded, copyDestinations.size());
                for (std::size_t index = 0; index < copied; ++index) {
                    ++recorded;
                    const auto destination = copyDestinations[index];
                    Expect(Live(destination), at + ": the buffer a recorded copy writes was destroyed while its batch is open");
                    std::vector<std::unique_ptr<Buffer>> probes;
                    for (std::size_t probe = 0; probe < 16; ++probe) {
                        probes.push_back(std::make_unique<Buffer>(shadowed.context, static_cast<std::size_t>(mock.sizes.at(destination)), VK_BUFFER_USAGE_TRANSFER_DST_BIT));
                        Expect(probes.back()->Handle() != destination, at + ": the buffer a recorded copy writes went back to the pool while its batch is open");
                    }
                    Expect(Live(destination), at + ": the buffer a recorded copy writes was taken from the pool and destroyed while its batch is open");
                }
                Expect(shadowed.Live(), at + ": a CPU publish that failed marked the unit published");
                published = shadowed.Publish();
            }
            Expect(published == 1, at + ": the CPU publish copied " + std::to_string(published) + " units, not the shadowed one");
        });
        if (!ran) return;
        if (!reached) break;
    }
    Expect(failed != 0, "no allocation of a CPU shadow publish failed");
    Expect(recorded != 0, "no failed CPU shadow publish had recorded a copy");
    std::printf("a failed CPU shadow publish: %zu failed allocations, %zu after a copy was recorded, kept its buffer\n", failed, recorded);
#endif
}

void FailedPublishKeepsItsSources() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    std::size_t failed = 0;
    std::size_t recorded = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        if (failAfter == 4096) {
            Expect(false, "the allocation sweep over a shadow publish's sources did not end");
            return;
        }
        const auto at = "failing allocation " + std::to_string(failAfter) + " of a shadow publish retired after";
        bool reached = false;
        const bool ran = WithShadowedUnit("a failed shadow publish retired after", at, [&](ShadowedUnit& shadowed) {
            shadowed.slab.reset();
            copiesRecorded = 0;
            FailAllocationsAfter_nid_no_patch(failAfter);
            try {
                static_cast<void>(shadowed.Publish());
            } catch (const std::bad_alloc&) {
            }
            reached = !AllocationFailurePending_nid_no_patch();
            StopAllocationFailures_nid_no_patch();
            if (!reached) return;
            ++failed;
            const auto copied = std::min(copiesRecorded, copySources.size());
            if (copied == 0) return;
            ++recorded;
            void* block = reinterpret_cast<void*>(shadowed.unit);
            {
                GuestAllocations::Mutation mutation;
                mutation.Remove(block);
            }
            Expect(!shadowed.Live(), at + ": the unit stayed shadowed after its memory left the registrations");
            for (std::size_t index = 0; index < copied; ++index) Expect(Live(copySources[index]), at + ": the slab a recorded copy reads was destroyed while its batch is open");
            GuestAllocations::Mutation mutation;
            mutation.Add(block, RangeBytes, true, true, true);
        });
        if (!ran) return;
        if (!reached) break;
    }
    Expect(failed != 0, "no allocation of a shadow publish retired after failed");
    std::printf("a failed shadow publish retired after: %zu failed allocations, %zu after a copy was recorded, kept their slabs\n", failed, recorded);
#endif
}

const ShadowedUnit* duringPublish = nullptr;
std::size_t publishedInside = 0;

void PublishInsidePublish(std::uint64_t, std::uint64_t) {
    SetPublishSelectedHook(nullptr);
    publishedInside = duringPublish->Publish();
}

void ShadowAgainInsidePublish(std::uint64_t, std::uint64_t) {
    SetPublishSelectedHook(nullptr);
    duringPublish->Mark(AgcDriver::GuestMemory::TrackerGeneration() + 1);
}

void UnitChangedDuringItsPublish() {
    WithShadowedUnit("a publish inside a publish", "a publish inside a publish", [](const ShadowedUnit& shadowed) {
        duringPublish = &shadowed;
        publishedInside = 0;
        SetPublishSelectedHook(&PublishInsidePublish);
        const auto published = shadowed.Publish();
        SetPublishSelectedHook(nullptr);
        Expect(published == 1 && publishedInside == 1, "a publish inside the publish of the same unit did not copy it once each");
        Expect(!shadowed.Live(), "the unit was still shadowed after a publish inside its publish");
        shadowed.Mark(AgcDriver::GuestMemory::TrackerGeneration() + 1);
        Expect(shadowed.Live(), "a unit shadowed again after a publish inside its publish is not counted live");
        Expect(shadowed.Publish() == 1 && !shadowed.Live(), "a unit shadowed again after a publish inside its publish was not published");
    });
    WithShadowedUnit("a unit shadowed again during its publish", "a unit shadowed again during its publish", [](const ShadowedUnit& shadowed) {
        duringPublish = &shadowed;
        SetPublishSelectedHook(&ShadowAgainInsidePublish);
        const auto published = shadowed.Publish();
        SetPublishSelectedHook(nullptr);
        Expect(published == 1, "the publish of a unit shadowed again during it did not copy the unit");
        Expect(shadowed.Live(), "a unit shadowed again during its publish was marked published, so its newer results never reach guest memory");
        Expect(shadowed.Publish() == 1 && !shadowed.Live(), "a unit shadowed again during its publish was not published by the next publish");
    });
    duringPublish = nullptr;
}

void PublishedUnitLeavesTheOverlays() {
    WithShadowedUnit("a unit published beside a shadowed one", "a unit published beside a shadowed one", [](const ShadowedUnit& shadowed) {
        const auto beside = shadowed.unit + ShadowUnitBytes;
        const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> span{{{beside, beside + ShadowUnitBytes}}};
        if (!AgcDriver::GuestMemory::Watched(beside, ShadowUnitBytes)) AgcDriver::GuestMemory::Rewatch(span);
        static_cast<void>(AgcDriver::GuestMemory::CollectWritesUncached(beside, ShadowUnitBytes));
        const ShadowedRange range{beside, beside + ShadowUnitBytes, shadowed.slab};
        MarkShadowed(shadowed.import, std::span(&range, 1), AgcDriver::GuestMemory::TrackerGeneration());
        const auto covered = [&](std::uint64_t unit) {
            const auto overlays = CollectShadowBdaOverlays(shadowed.context.device, shadowed.unit, 2 * ShadowUnitBytes, false);
            return std::any_of(overlays.begin(), overlays.end(), [&](const auto& overlay) { return overlay.begin < unit + ShadowUnitBytes && unit < overlay.end; });
        };
        Expect(covered(shadowed.unit) && covered(beside), "two shadowed units are not both read through their slab");
        Expect(shadowed.Publish() == 1, "the publish of one of two shadowed units did not copy it");
        Expect(!covered(shadowed.unit), "a published unit is still read through its slab");
        Expect(covered(beside), "the unit beside a published one is no longer read through its slab");
    });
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

void RemovedRegistrationRewatchesTheRest() {
    if (!RewatchRestoresTheWatch()) {
        std::printf("a removed registration under a joined import: skipped, memory that left the write watch is never watched again here\n");
        return;
    }
    void* block = AllocateWatched(2 * RangeBytes, Alignment);
    if (block == nullptr) {
        std::printf("a removed registration under a joined import: skipped, guest memory is not write-watched\n");
        return;
    }
    auto* bytes = static_cast<std::byte*>(block);
    bool second = false;
    struct Release {
        std::byte* bytes;
        bool& second;
        ~Release() {
            try {
                GuestAllocations::Mutation mutation;
                if (second) mutation.Remove(bytes + RangeBytes);
                mutation.Remove(bytes);
            } catch (...) {
            }
            ReleaseWatched(bytes, 2 * RangeBytes);
        }
    } release{bytes, second};
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(bytes, RangeBytes, true, true, true);
    }
    ActiveRecorder active;
    const auto context = mockContext();
    const auto first = reinterpret_cast<std::uint64_t>(block);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Expect(HostImportFor(context, first, 4096) != nullptr, "a removed registration under a joined import: the first registration was not imported");
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(bytes + RangeBytes, RangeBytes, true, true, true);
        second = true;
    }
    PromoteThroughBuild(context);
    const auto* run = ExistingHostImportFor(context, first, 2 * RangeBytes);
    if (run == nullptr || !run->unwatched || run->ranges.size() != 2) {
        std::printf("a removed registration under a joined import: skipped, the run over both registrations was not imported unwatched\n");
        return;
    }
    Expect(!AgcDriver::GuestMemory::Watched(first, RangeBytes), "a removed registration under a joined import: the registration under an unwatched import is still watched");
    const auto unwatchSerial = AgcDriver::GuestMemory::UnwatchSerial();
    {
        GuestAllocations::Mutation mutation;
        mutation.Remove(bytes + RangeBytes);
        second = false;
    }
    Expect(ExistingHostImportFor(context, first, 4096) == nullptr || ExistingHostImportFor(context, first, 4096)->ranges.size() == 1, "a removed registration under a joined import: the import over the removed registration was kept");
    Expect(AgcDriver::GuestMemory::Watched(first, RangeBytes), "a removed registration under a joined import: the registration that stayed is unwatched after the import over both was retired");
    Expect(!AgcDriver::GuestMemory::Watched(first + RangeBytes, RangeBytes), "a removed registration under a joined import: the removed registration was watched again");
    std::vector<std::pair<std::uint64_t, std::uint64_t>> changes;
    std::uint64_t currentSerial = 0;
    Expect(AgcDriver::GuestMemory::UnwatchChangesSince(unwatchSerial, changes, currentSerial) && currentSerial > unwatchSerial, "a removed registration under a joined import: the unwatch log does not cover the rewatch");
    Expect(std::any_of(changes.begin(), changes.end(), [&](const auto& change) { return change.first <= first && first + RangeBytes <= change.second; }), "a removed registration under a joined import: the unwatch log misses the span the rewatch restored");
    AgcDriver::GuestMemory::Unwatch(first, RangeBytes);
    ClearHostImports(context.device);
    Expect(!AgcDriver::GuestMemory::Watched(first, RangeBytes), "a removed registration under a joined import: a later retirement watched the stayed registration again, so its rewatch was owed twice");
    active.recorder->Sync();
}

void FailedJoinRewatchesTheRetiredImport() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    if (!RewatchRestoresTheWatch()) {
        std::printf("a failed join over an unwatched import: skipped, memory that left the write watch is never watched again here\n");
        return;
    }
    std::size_t failed = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        if (failAfter == 4096) {
            Expect(false, "the allocation sweep over a join that retires an unwatched import did not end");
            return;
        }
        const auto at = "failing allocation " + std::to_string(failAfter) + " of a join over an unwatched import";
        void* block = AllocateWatched(2 * RangeBytes, Alignment);
        if (block == nullptr) {
            std::printf("a failed join over an unwatched import: skipped, guest memory is not write-watched\n");
            return;
        }
        auto* bytes = static_cast<std::byte*>(block);
        bool second = false;
        struct Release {
            std::byte* bytes;
            bool& second;
            ~Release() {
                try {
                    GuestAllocations::Mutation mutation;
                    if (second) mutation.Remove(bytes + RangeBytes);
                    mutation.Remove(bytes);
                } catch (...) {
                }
                ReleaseWatched(bytes, 2 * RangeBytes);
            }
        } release{bytes, second};
        {
            GuestAllocations::Mutation mutation;
            mutation.Add(bytes, RangeBytes, true, true, true);
        }
        ActiveRecorder active;
        const auto context = mockContext();
        const auto first = reinterpret_cast<std::uint64_t>(block);
        bool reached = false;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            Expect(HostImportFor(context, first, 4096) != nullptr, at + ": the first registration was not imported");
            PromoteThroughBuild(context);
            const auto* taken = ExistingHostImportFor(context, first, RangeBytes);
            if (taken == nullptr || !taken->unwatched || AgcDriver::GuestMemory::Watched(first, RangeBytes)) {
                std::printf("a failed join over an unwatched import: skipped, the first registration was not imported unwatched\n");
                ClearHostImports(context.device);
                return;
            }
            {
                GuestAllocations::Mutation mutation;
                mutation.Add(bytes + RangeBytes, RangeBytes, true, true, true);
                second = true;
            }
            FailAllocationsAfter_nid_no_patch(failAfter);
            try {
                PromoteThroughBuild(context);
            } catch (const std::bad_alloc&) {
            }
            reached = !AllocationFailurePending_nid_no_patch();
            StopAllocationFailures_nid_no_patch();
            if (reached) ++failed;
            ClearHostImports(context.device);
            Expect(AgcDriver::GuestMemory::Watched(first, 2 * RangeBytes), at + ": the registration under the unwatched import the join retired stayed unwatched after every import was cleared");
        }
        active.recorder->Sync();
        if (!reached) break;
    }
    Expect(failed != 0, "no allocation of a join over an unwatched import failed");
    std::printf("a failed join over an unwatched import: %zu failed allocations left its rewatch owed\n", failed);
#endif
}

void FailedPromotionRewatchesTheUncoveredTail() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    if (!RewatchRestoresTheWatch()) {
        std::printf("a failed window promotion: skipped, memory that left the write watch is never watched again here\n");
        return;
    }
    void* block = AllocateWatched(3 * RangeBytes, Alignment);
    if (block == nullptr) {
        std::printf("a failed window promotion: skipped, guest memory is not write-watched\n");
        return;
    }
    auto* bytes = static_cast<std::byte*>(block);
    struct Release {
        std::byte* bytes;
        bool registered = false;
        ~Release() {
            SetHostImportRangeWindow(std::uint64_t{64} << 20u);
            try {
                GuestAllocations::Mutation mutation;
                if (registered) {
                    mutation.Remove(bytes);
                    mutation.Remove(bytes + 2 * RangeBytes);
                }
            } catch (...) {
            }
            ReleaseWatched(bytes, 3 * RangeBytes);
        }
    } release{bytes};
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(bytes, RangeBytes, true, true, true);
        mutation.Add(bytes + 2 * RangeBytes, RangeBytes, true, true, true);
        release.registered = true;
    }
    const auto promoted = reinterpret_cast<std::uint64_t>(bytes);
    const auto other = promoted + 2 * RangeBytes;
    const auto middle = promoted + RangeBytes / 2;
    SetHostImportRangeWindow(Alignment);
    std::size_t failed = 0;
    std::size_t beside = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        if (failAfter == 4096) {
            Expect(false, "the allocation sweep over a window promotion did not end");
            return;
        }
        const auto at = "failing allocation " + std::to_string(failAfter) + " of a window promotion";
        ActiveRecorder active;
        const auto context = mockContext();
        bool reached = false;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            ClearHostImports(context.device);
            const auto* window = HostImportFor(context, middle, 4096);
            if (window == nullptr || window->base != middle || window->bytes != Alignment || !window->unwatched || AgcDriver::GuestMemory::Watched(middle, Alignment)) {
                std::printf("a failed window promotion: skipped, the first access did not import one unwatched window\n");
                ClearHostImports(context.device);
                return;
            }
            FailAllocationsAfter_nid_no_patch(failAfter);
            try {
                static_cast<void>(HostImportFor(context, promoted, RangeBytes));
            } catch (const std::bad_alloc&) {
            }
            reached = !AllocationFailurePending_nid_no_patch();
            StopAllocationFailures_nid_no_patch();
            if (reached) ++failed;
            static_cast<void>(HostImportFor(context, other, 4096));
            const auto* kept = ExistingHostImportFor(context, middle, 4096);
            if (kept != nullptr && kept->bytes == Alignment) {
                ++beside;
                Expect(AgcDriver::GuestMemory::Watched(promoted, RangeBytes / 2), at + ": the part of the registration before the window that stayed was left unwatched after the next drain");
                Expect(AgcDriver::GuestMemory::Watched(middle + Alignment, RangeBytes / 2 - Alignment), at + ": the part of the registration past the window that stayed was left unwatched after the next drain");
            } else if (kept == nullptr) {
                Expect(AgcDriver::GuestMemory::Watched(promoted, RangeBytes), at + ": the registration was left unwatched with no import over it after the next drain");
            }
            ClearHostImports(context.device);
        }
        active.recorder->Sync();
        if (!reached) break;
    }
    Expect(failed != 0, "no allocation of a window promotion failed");
    Expect(beside != 0, "no failed window promotion left the window beside the owed promotion");
    std::printf("a failed window promotion: %zu failed allocations, %zu left the window, rewatched the rest\n", failed, beside);
#endif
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


std::uint64_t PhysicalImportBytes() {
    std::uint64_t bytes = 0;
    for (const auto& [memory, size] : mock.importedMemories) bytes += size;
    return bytes;
}

struct RestoreBudget {
    ~RestoreBudget() { SetHostImportBudget(0); }
};

void FailedImportRewatchesWhatItEvicted() {
    if (!RewatchRestoresTheWatch()) {
        std::printf("an import evicted for a failed one: skipped, memory that left the write watch is never watched again here\n");
        return;
    }
    void* block = AllocateWatched(3 * RangeBytes, Alignment);
    if (block == nullptr) {
        std::printf("an import evicted for a failed one: skipped, guest memory is not write-watched\n");
        return;
    }
    auto* bytes = static_cast<std::byte*>(block);
    struct Release {
        std::byte* bytes;
        bool registered = false;
        ~Release() {
            mock.createBufferResult = VK_SUCCESS;
            try {
                GuestAllocations::Mutation mutation;
                if (registered) {
                    mutation.Remove(bytes);
                    mutation.Remove(bytes + 2 * RangeBytes);
                }
            } catch (...) {
            }
            ReleaseWatched(bytes, 3 * RangeBytes);
        }
    } release{bytes};
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(bytes, RangeBytes, true, true, true);
        mutation.Add(bytes + 2 * RangeBytes, RangeBytes, true, true, true);
        release.registered = true;
    }
    const RestoreBudget restore;
    const auto context = mockContext();
    const auto evicted = reinterpret_cast<std::uint64_t>(bytes);
    const auto failing = evicted + 2 * RangeBytes;
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    ClearHostImports(context.device);
    const auto* taken = HostImportFor(context, evicted, 4096);
    if (taken == nullptr || !taken->unwatched || AgcDriver::GuestMemory::Watched(taken->base, static_cast<std::size_t>(taken->bytes))) {
        std::printf("an import evicted for a failed one: skipped, the first registration was not imported unwatched\n");
        ClearHostImports(context.device);
        return;
    }
    const auto base = taken->base;
    const auto size = taken->bytes;
    NoteHostImportFrame();
    NoteHostImportFrame();
    {
        GuestBufferMemory later(context);
        later.Upload(false);
        later.WriteBack();
    }
    SetHostImportBudget(size);
    mock.createBufferResult = VK_ERROR_OUT_OF_HOST_MEMORY;
    Expect(HostImportFor(context, failing, 4096) == nullptr, "an import evicted for a failed one: the import whose buffer could not be made was made");
    mock.createBufferResult = VK_SUCCESS;
    Expect(ExistingHostImportFor(context, evicted, 4096) == nullptr, "an import evicted for a failed one: the budget kept the first import");
    Expect(AgcDriver::GuestMemory::Watched(base, static_cast<std::size_t>(size)), "an import evicted for a failed one: the memory of the import evicted to make room stayed unwatched after the import failed");
    ClearHostImports(context.device);
}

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

int main(int argc, char** argv) {
    const bool shadows = argc == 2 && std::string_view(argv[1]) == "shadows";
#ifdef _WIN32
    _putenv_s("APS5_RELEASE_ON_UNLOCK", "1");
#else
    setenv("APS5_RELEASE_ON_UNLOCK", "1", 1);
    setenv("APS5_WRITE_WATCH_IMPORTS", shadows ? "watch" : "unwatch", 1);
#endif
    try {
        if (shadows) {
            FailedPublishKeepsTheUnitLive();
            FailedCpuPublishKeepsItsBuffer();
            FailedPublishKeepsItsSources();
            UnitChangedDuringItsPublish();
            PublishedUnitLeavesTheOverlays();
            if (failures != 0) {
                std::fprintf(stderr, "%d shadow publish checks failed\n", failures);
                return 1;
            }
            if (shadowSkipped) return 77;
            std::printf("shadow publish tests passed\n");
            return 0;
        }
        WindowPromotionOutlivesTheHold();
        IdleRetireOutlivesTheHold();
        BusyRetireOutlivesALaterBatch();
        FailedRetireKeepsTheImport();
        FailedReconcileWalksAgain();
        FailedWalkKeepsTheGrowthOfAnUntouchedImport();
        FailedDeviceChangeParksEveryImport();
        RemovedRegistrationRewatchesTheRest();
        FailedJoinRewatchesTheRetiredImport();
        FailedPromotionRewatchesTheUncoveredTail();
        RefusedRewatchWaitsForAChange();
        AgcDriver::Tests::RunHostImportFailureTests(mockContext(), false);
        RecentImportFollowsReplacement();
        PinnedBytesBoundTheBudget();
        ReleaseWithoutRoomKeepsTheSpace();
        ReleaseThatFitsTheRunWithItsOwnImportRebuilds();
        ReleaseThatFitsOnlyALaterRangeRebuilds();
        ReleaseThatFitsOnlyAPieceRebuilds();
        ReleaseBesideAFailedPieceKeepsTheSpace();
        ReleaseBesideAMisalignedPieceKeepsTheSpace();
        RepeatedPromotionsStayInTheBudget();
        RetiredBytesReleaseOnce();
        ParkedImportsStayPinned();
        FailedImportRewatchesWhatItEvicted();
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
