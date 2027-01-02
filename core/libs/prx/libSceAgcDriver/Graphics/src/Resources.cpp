#include "prx/libSceAgcDriver/Execution/include/DeviceFault.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MemoryAccounting.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BufferPool.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DeferredDestruction.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestWorkMark.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/RunReport.hpp"
#include "prx/libSceAgcDriver/Graphics/include/QueueSubmitter.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <exception>
#include <optional>
#ifdef __APPLE__
#include <cstring>
#endif

namespace AgcDriver::Graphics {
void WriteCheckpointSentinel(const Context& context, VkCommandBuffer commands);

namespace {

std::atomic<std::uint64_t> stalledWaits{0};
std::atomic<std::uint64_t> stalledSlices{0};

#ifdef __APPLE__
void ClearPooledTail(void* mapping, std::size_t size, VkDeviceSize mappedBytes, VkMemoryPropertyFlags properties) {
    if (mapping == nullptr || (properties & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) == 0 || mappedBytes <= size) return;
    std::memset(static_cast<std::byte*>(mapping) + size, 0, static_cast<std::size_t>(mappedBytes - size));
}

#endif
VkResult NoteLoss(const Context& context, VkResult result) {
    if (result != VK_ERROR_DEVICE_LOST) return result;
    const auto* recorder = context.recorder != nullptr ? context.recorder : Recorder::Active();
    if (recorder != nullptr && recorder->Device() == context.device) recorder->NoteDeviceLost();
    return result;
}

bool TransferOnlyUsage(VkBufferUsageFlags usage) {
    return usage != 0 && (usage & ~(VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT)) == 0;
}

VkDeviceSize ClassAllocationBytes(const VkMemoryRequirements& requirements, std::size_t capacity) {
    const auto alignment = std::max<VkDeviceSize>(requirements.alignment, 1);
    return std::max<VkDeviceSize>(requirements.size, (static_cast<VkDeviceSize>(capacity) + alignment - 1) / alignment * alignment);
}

VkDeviceSize CreatedBytes(std::size_t size, VkBufferUsageFlags usage) {
    if ((usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) == 0) return size;
    return (static_cast<VkDeviceSize>(size) + 3) & ~VkDeviceSize{3};
}

VkBuffer BindExactBuffer(const Context& context, std::size_t size, VkBufferUsageFlags usage, VkDeviceMemory memory, VkDeviceSize offset, VkDeviceSize availableBytes) {
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = CreatedBytes(size, usage);
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkBuffer buffer = VK_NULL_HANDLE;
    Check(context.Resolved(&DeviceFunctions::createBuffer, "vkCreateBuffer")(context.device, &info, nullptr, &buffer), "vkCreateBuffer pooled");
    try {
        VkMemoryRequirements requirements{};
        context.Resolved(&DeviceFunctions::getBufferMemoryRequirements, "vkGetBufferMemoryRequirements")(context.device, buffer, &requirements);
        Require(requirements.size <= availableBytes, "pooled buffer memory is smaller than the requested buffer");
        Require(requirements.alignment == 0 || offset % requirements.alignment == 0, "pooled buffer offset breaks the requested buffer's alignment");
        Check(context.Resolved(&DeviceFunctions::bindBufferMemory, "vkBindBufferMemory")(context.device, buffer, memory, offset), "vkBindBufferMemory pooled");
    } catch (...) {
        context.Resolved(&DeviceFunctions::destroyBuffer, "vkDestroyBuffer")(context.device, buffer, nullptr);
        throw;
    }
    return buffer;
}

std::optional<BufferAllocation> TakeDeviceBuffer(BufferPool& cache, const Context& context, std::size_t size, std::size_t capacity, VkBufferUsageFlags usage, VkMemoryPropertyFlags properties, const char* category, bool allowHostFallback) {
    auto pooled = cache.Take(size, usage, properties, category);
    if (!pooled && allowHostFallback) {
        pooled = cache.Take(size, usage, properties, category, true);
        if (pooled && context.DeviceLocalFits(~0u, capacity)) {
            cache.Put(*pooled);
            pooled.reset();
        }
    }
    return pooled;
}

std::uint32_t TypesWithProperties(const Context& context, std::uint32_t types, VkMemoryPropertyFlags properties) {
    for (std::uint32_t type = 0; type < context.memory.memoryTypeCount; ++type) {
        if ((context.memory.memoryTypes[type].propertyFlags & properties) != properties) types &= ~(1u << type);
    }
    return types;
}

std::uint32_t HeadroomSpillTypes(const Context& context, std::uint32_t types, VkDeviceSize bytes) {
    for (std::uint32_t type = 0; type < VK_MAX_MEMORY_TYPES; ++type) {
        if ((types & (1u << type)) != 0 && !context.DeviceLocalHeadroom(type, bytes)) types &= ~(1u << type);
    }
    return types;
}

VkDeviceMemory AllocateDeviceBufferMemory(BufferPool& cache, const Context& context, VkMemoryAllocateInfo& allocation, const VkMemoryRequirements& requirements, VkMemoryPropertyFlags properties, const char* what, const char* operation, bool& hostPlaced) {
    allocation.memoryTypeIndex = context.DeviceMemoryType(requirements.memoryTypeBits, allocation.allocationSize, what);
    const auto deviceType = context.MemoryType(requirements.memoryTypeBits, properties);
    std::uint32_t allocatedType = allocation.memoryTypeIndex;
    const auto memory = cache.AllocateMemory(allocation, operation, context.RefusedDeviceMemoryFallback(requirements.memoryTypeBits, allocation.memoryTypeIndex), &allocatedType, false, requirements.memoryTypeBits);
    allocation.memoryTypeIndex = allocatedType;
    hostPlaced = allocatedType != deviceType;
    return memory;
}

}

Buffer::Buffer(const Context& context, std::size_t size, VkBufferUsageFlags usage, VkMemoryPropertyFlags properties) : Buffer(context, size, usage, properties, false) {}

std::shared_ptr<Buffer> Buffer::WithinDeviceLocalHeadroom(const Context& context, std::size_t size, VkBufferUsageFlags usage, VkMemoryPropertyFlags properties) {
    std::shared_ptr<Buffer> buffer(new Buffer(context, size, usage, properties, true));
    return buffer->ready ? buffer : nullptr;
}

namespace {

struct CreationTag {
    const VkBuffer* handle;
    AgcDriver::BindingReportRing::Creator creator{};
    bool active = false;
    explicit CreationTag(const VkBuffer* buffer) : handle(buffer) {
#ifdef _WIN32
        if (!AgcDriver::BindingReportRing::Requested()) return;
        active = true;
        creator.count = RtlCaptureStackBackTrace(1, static_cast<DWORD>(creator.frames.size()), creator.frames.data(), nullptr);
#endif
    }
    ~CreationTag() {
        if (active && *handle != VK_NULL_HANDLE) AgcDriver::BindingReportRing::Instance().Tag(reinterpret_cast<std::uint64_t>(*handle), creator);
    }
};

}

Buffer::Buffer(const Context& context, std::size_t size, VkBufferUsageFlags usage, VkMemoryPropertyFlags properties, bool headroom) : context(context), size(size), capacity(BufferPool::Capacity(size)), usage(BufferPool::Usage(usage, properties)), properties(properties) {
    const CreationTag creationTag(&buffer);
    Require(size != 0, "zero-sized GPU buffer");
    const bool addressable = (usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) != 0;
    const bool transferOnly = TransferOnlyUsage(usage);
    Require(!addressable || context.bufferDeviceAddress, "buffer device address is not enabled");
    const bool deviceFallback = !headroom && properties == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    cache = GetBufferPool(context);
    if (const auto allocation = TakeDeviceBuffer(*cache, context, size, capacity, this->usage, properties, "vkAllocateMemory buffer", deviceFallback)) {
        hostPlaced = allocation->hostPlaced;
        buffer = allocation->buffer;
        memory = allocation->memory;
        mapping = allocation->mapping;
        deviceAddress = allocation->address;
        allocationBytes = allocation->allocationBytes;
        capacity = allocation->bytes;
        offset = allocation->offset;
        slab = allocation->slab;
        memoryType = allocation->memoryType;
        bufferBytes = allocation->bufferBytes;
#ifdef __APPLE__
        ClearPooledTail(mapping, size, std::min<VkDeviceSize>(capacity, allocationBytes), properties);
#endif
        if (allocation->bufferBytes != size && (!transferOnly || allocation->bufferBytes < size)) {
            context.Resolved(&DeviceFunctions::destroyBuffer, "vkDestroyBuffer")(context.device, buffer, nullptr);
            buffer = VK_NULL_HANDLE;
            deviceAddress = 0;
            try {
                buffer = BindExactBuffer(context, size, this->usage, memory, offset, allocationBytes);
                initializeAddress(usage);
                bufferBytes = size;
            } catch (...) {
                release();
                throw;
            }
        }
        ready = true;
        return;
    }
    try {
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = CreatedBytes(size, this->usage);
        info.usage = this->usage;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        Check(context.Resolved(&DeviceFunctions::createBuffer, "vkCreateBuffer")(context.device, &info, nullptr, &buffer), "vkCreateBuffer");
        VkMemoryRequirements requirements{};
        context.Resolved(&DeviceFunctions::getBufferMemoryRequirements, "vkGetBufferMemoryRequirements")(context.device, buffer, &requirements);
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        const VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, nullptr, VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT, 0};
        if (addressable) allocation.pNext = &flags;
        allocation.allocationSize = ClassAllocationBytes(requirements, capacity);
        allocationBytes = allocation.allocationSize;
        // The CPU reads most of these buffers back (write-back, diffs), which is very slow from
        // write-combined memory, so the default host properties prefer cached host memory.
        const bool useSlab = (properties & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0 && BufferPool::SlabEligible(capacity, requirements.alignment, requirements.size, context.limits.nonCoherentAtomSize);
        if (deviceFallback) {
            memory = AllocateDeviceBufferMemory(*cache, context, allocation, requirements, properties, "buffer", "vkAllocateMemory buffer", hostPlaced);
            memoryType = allocation.memoryTypeIndex;
        } else {
            allocation.memoryTypeIndex = context.BufferMemoryType(requirements.memoryTypeBits, properties, useSlab ? BufferPool::SlabBlockBytes(capacity) : allocation.allocationSize);
            memoryType = allocation.memoryTypeIndex;
            const auto typeBytes = useSlab ? BufferPool::SlabBlockBytes(capacity) : allocation.allocationSize;
            const auto mapped = properties & (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            const auto allowedTypes = headroom ? TypesWithProperties(context, requirements.memoryTypeBits, mapped) : requirements.memoryTypeBits;
            if (headroom && !context.DeviceLocalHeadroom(allocation.memoryTypeIndex, typeBytes)) {
                const auto host = mapped != 0 ? context.HostMemoryTypeWithRoom(allowedTypes, typeBytes) : std::nullopt;
                if (!host) {
                    context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")(context.device, buffer, nullptr);
                    buffer = VK_NULL_HANDLE;
                    return;
                }
                allocation.memoryTypeIndex = *host;
                memoryType = *host;
            }
            const auto spillTypes = headroom ? HeadroomSpillTypes(context, allowedTypes, typeBytes) : requirements.memoryTypeBits;
            if (useSlab) {
                const auto slot = cache->TakeSlot(context, allocation.memoryTypeIndex, capacity, addressable, spillTypes);
                memory = slot.memory;
                offset = slot.offset;
                slab = true;
                memoryType = slot.memoryType;
                allocationBytes = capacity;
                Check(context.Resolved(&DeviceFunctions::bindBufferMemory, "vkBindBufferMemory")(context.device, buffer, memory, offset), "vkBindBufferMemory slab");
                initializeAddress(usage);
                mapping = slot.mapping;
                bufferBytes = size;
#ifdef __APPLE__
                ClearPooledTail(mapping, size, capacity, properties);
#endif
                ready = true;
                return;
            }
            std::uint32_t allocatedType = allocation.memoryTypeIndex;
            memory = cache->AllocateMemory(allocation, "vkAllocateMemory buffer", std::nullopt, &allocatedType, false, spillTypes);
            allocation.memoryTypeIndex = allocatedType;
            memoryType = allocatedType;
        }
        PerformanceTrace::Allocated(AllocationPool::BufferPool, allocationBytes);
        Check(context.Resolved(&DeviceFunctions::bindBufferMemory, "vkBindBufferMemory")(context.device, buffer, memory, 0), "vkBindBufferMemory");
        initializeAddress(usage);
        if ((properties & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0) Check(context.Resolved(&DeviceFunctions::mapMemory, "vkMapMemory")(context.device, memory, 0, VK_WHOLE_SIZE, 0, &mapping), "vkMapMemory");
        bufferBytes = size;
        ready = true;
    } catch (...) {
        release();
        throw;
    }
}

Buffer::~Buffer() {
    release();
}

void Buffer::release() noexcept {
    if (ready && cache) {
        BufferAllocation allocation{buffer, memory, mapping, deviceAddress, allocationBytes, capacity, usage, properties, offset, slab, bufferBytes, memoryType};
        allocation.hostPlaced = hostPlaced;
        cache->Put(allocation);
        return;
    }
    if (slab) {
        if (buffer) context.Resolved(&DeviceFunctions::destroyBuffer, "vkDestroyBuffer")(context.device, buffer, nullptr);
        cache->PutSlot(memory, offset);
        return;
    }
    if (mapping) context.Resolved(&DeviceFunctions::unmapMemory, "vkUnmapMemory")(context.device, memory);
    if (buffer) context.Resolved(&DeviceFunctions::destroyBuffer, "vkDestroyBuffer")(context.device, buffer, nullptr);
    if (memory) {
        MemoryAccounting::Free(context, memory);
        PerformanceTrace::Freed(AllocationPool::BufferPool, allocationBytes);
    }
}

VkBuffer Buffer::Handle() const {
    return buffer;
}

std::span<std::byte> Buffer::Bytes() {
    Require(mapping != nullptr, "device-local buffer has no host mapping");
    return {static_cast<std::byte*>(mapping), size};
}

void Buffer::Invalidate() {
    Require(mapping != nullptr, "cannot invalidate an unmapped GPU buffer");
    VkMappedMemoryRange range{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
    range.memory = memory;
    range.offset = offset;
    range.size = slab ? static_cast<VkDeviceSize>(capacity) : VK_WHOLE_SIZE;
    Check(context.Function<PFN_vkInvalidateMappedMemoryRanges>("vkInvalidateMappedMemoryRanges")(context.device, 1, &range), "vkInvalidateMappedMemoryRanges");
}

DeviceBuffer::DeviceBuffer(const Context& context, std::size_t size, VkBufferUsageFlags usage) : context(context), size(size), capacity(BufferPool::Capacity(size)), usage(BufferPool::Usage(usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
    const CreationTag creationTag(&buffer);
    Require(size != 0, "zero-sized device buffer");
    const bool transferOnly = TransferOnlyUsage(usage);
    cache = GetBufferPool(context);
    if (const auto pooled = TakeDeviceBuffer(*cache, context, size, capacity, this->usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, "vkAllocateMemory device buffer", true)) {
        hostPlaced = pooled->hostPlaced;
        memoryType = pooled->memoryType;
        buffer = pooled->buffer;
        memory = pooled->memory;
        allocationBytes = pooled->allocationBytes;
        capacity = pooled->bytes;
        bufferBytes = pooled->bufferBytes;
        if (pooled->bufferBytes == size || (transferOnly && pooled->bufferBytes > size)) {
            ready = true;
            return;
        }
        context.Resolved(&DeviceFunctions::destroyBuffer, "vkDestroyBuffer")(context.device, buffer, nullptr);
        buffer = VK_NULL_HANDLE;
        try {
            buffer = BindExactBuffer(context, size, this->usage, memory, 0, allocationBytes);
            bufferBytes = size;
        } catch (...) {
            release();
            throw;
        }
        ready = true;
        return;
    }
    try {
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = size;
        info.usage = this->usage;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        Check(context.Resolved(&DeviceFunctions::createBuffer, "vkCreateBuffer")(context.device, &info, nullptr, &buffer), "vkCreateBuffer device");
        VkMemoryRequirements requirements{};
        context.Resolved(&DeviceFunctions::getBufferMemoryRequirements, "vkGetBufferMemoryRequirements")(context.device, buffer, &requirements);
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = ClassAllocationBytes(requirements, capacity);
        allocationBytes = allocation.allocationSize;
        memory = AllocateDeviceBufferMemory(*cache, context, allocation, requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, "device buffer", "vkAllocateMemory device buffer", hostPlaced);
        memoryType = allocation.memoryTypeIndex;
        PerformanceTrace::Allocated(AllocationPool::BufferPool, allocationBytes);
        Check(context.Resolved(&DeviceFunctions::bindBufferMemory, "vkBindBufferMemory")(context.device, buffer, memory, 0), "vkBindBufferMemory device");
        bufferBytes = size;
        ready = true;
    } catch (...) {
        release();
        throw;
    }
}

DeviceBuffer::~DeviceBuffer() {
    release();
}

void DeviceBuffer::release() noexcept {
    if (ready && buffer && memory && cache) {
        BufferAllocation allocation{buffer, memory, nullptr, 0, allocationBytes, capacity, usage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0, false, bufferBytes, memoryType};
        allocation.hostPlaced = hostPlaced;
        cache->Put(allocation);
        return;
    }
    if (buffer) context.Resolved(&DeviceFunctions::destroyBuffer, "vkDestroyBuffer")(context.device, buffer, nullptr);
    if (memory) {
        MemoryAccounting::Free(context, memory);
        PerformanceTrace::Freed(AllocationPool::BufferPool, allocationBytes);
    }
}

VkBuffer DeviceBuffer::Handle() const {
    return buffer;
}

std::size_t DeviceBuffer::Size() const {
    return size;
}

void CopyBuffer(const Context& context, VkCommandBuffer commands, VkBuffer source, VkDeviceSize sourceOffset, VkBuffer destination, VkDeviceSize destinationOffset, VkDeviceSize bytes) {
    PerformanceTrace::Amount("Graphics.Copy", 1);
    PerformanceTrace::Amount("Graphics.Copy.bytes", bytes);
    const VkBufferCopy region{sourceOffset, destinationOffset, bytes};
    context.Resolved(&DeviceFunctions::cmdCopyBuffer, "vkCmdCopyBuffer")(commands, source, destination, 1, &region);
}

void CopyBuffer(const Context& context, VkCommandBuffer commands, VkBuffer source, VkBuffer destination, std::span<const VkBufferCopy> regions) {
    if (regions.empty()) return;
    if (PerformanceTrace::Recording()) {
        VkDeviceSize bytes = 0;
        for (const auto& region : regions) bytes += region.size;
        PerformanceTrace::Amount("Graphics.Copy", 1);
        PerformanceTrace::Amount("Graphics.Copy.bytes", bytes);
    }
    context.Resolved(&DeviceFunctions::cmdCopyBuffer, "vkCmdCopyBuffer")(commands, source, destination, static_cast<std::uint32_t>(regions.size()), regions.data());
}

void RecordMemoryBarrier(const Context& context, VkCommandBuffer commands, VkPipelineStageFlags sourceStage, VkPipelineStageFlags destinationStage, VkAccessFlags sourceAccess, VkAccessFlags destinationAccess) {
    const VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, sourceAccess, destinationAccess};
    context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier")(commands, sourceStage, destinationStage, 0, 1, &barrier, 0, nullptr, 0, nullptr);
}

void FillDeviceFunctions(const Context& context, DeviceFunctions& functions) {
    functions.cmdPipelineBarrier = context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier");
    functions.cmdCopyBuffer = context.Function<PFN_vkCmdCopyBuffer>("vkCmdCopyBuffer");
    functions.cmdUpdateBuffer = context.Function<PFN_vkCmdUpdateBuffer>("vkCmdUpdateBuffer");
    functions.cmdFillBuffer = context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer");
    functions.cmdBindPipeline = context.lookup<PFN_vkCmdBindPipeline>("vkCmdBindPipeline");
    functions.cmdExecuteCommands = context.lookup<PFN_vkCmdExecuteCommands>("vkCmdExecuteCommands");
    functions.cmdBindDescriptorSets = context.Function<PFN_vkCmdBindDescriptorSets>("vkCmdBindDescriptorSets");
    functions.cmdPushConstants = context.Function<PFN_vkCmdPushConstants>("vkCmdPushConstants");
    functions.cmdDispatch = context.Function<PFN_vkCmdDispatch>("vkCmdDispatch");
    functions.cmdDispatchIndirect = context.Function<PFN_vkCmdDispatchIndirect>("vkCmdDispatchIndirect");
    functions.cmdBeginRenderPass = context.Function<PFN_vkCmdBeginRenderPass>("vkCmdBeginRenderPass");
    functions.cmdEndRenderPass = context.Function<PFN_vkCmdEndRenderPass>("vkCmdEndRenderPass");
    functions.cmdSetViewport = context.lookup<PFN_vkCmdSetViewport>("vkCmdSetViewport");
    functions.cmdSetScissor = context.lookup<PFN_vkCmdSetScissor>("vkCmdSetScissor");
    if (context.dynamicColorWriteMask) functions.cmdSetColorWriteMask = context.lookup<PFN_vkCmdSetColorWriteMaskEXT>("vkCmdSetColorWriteMaskEXT");
    if (context.dynamicDepthBiasEnable) functions.cmdSetDepthBiasEnable = context.lookup<PFN_vkCmdSetDepthBiasEnableEXT>("vkCmdSetDepthBiasEnableEXT");
    functions.cmdSetDepthBounds = context.lookup<PFN_vkCmdSetDepthBounds>("vkCmdSetDepthBounds");
    functions.cmdSetDepthBias = context.lookup<PFN_vkCmdSetDepthBias>("vkCmdSetDepthBias");
    if (context.depthBiasControl) functions.cmdSetDepthBias2 = context.lookup<PFN_vkCmdSetDepthBias2EXT>("vkCmdSetDepthBias2EXT");
    if (context.graphicsPipelineLibrary) {
        functions.cmdBeginRendering = context.Function<PFN_vkCmdBeginRenderingKHR>("vkCmdBeginRenderingKHR");
        functions.cmdEndRendering = context.Function<PFN_vkCmdEndRenderingKHR>("vkCmdEndRenderingKHR");
        functions.cmdSetCullMode = context.lookup<PFN_vkCmdSetCullModeEXT>("vkCmdSetCullModeEXT");
        functions.cmdSetFrontFace = context.lookup<PFN_vkCmdSetFrontFaceEXT>("vkCmdSetFrontFaceEXT");
        functions.cmdSetDepthTestEnable = context.lookup<PFN_vkCmdSetDepthTestEnableEXT>("vkCmdSetDepthTestEnableEXT");
        functions.cmdSetDepthWriteEnable = context.lookup<PFN_vkCmdSetDepthWriteEnableEXT>("vkCmdSetDepthWriteEnableEXT");
        functions.cmdSetDepthCompareOp = context.lookup<PFN_vkCmdSetDepthCompareOpEXT>("vkCmdSetDepthCompareOpEXT");
        functions.cmdSetDepthBoundsTestEnable = context.lookup<PFN_vkCmdSetDepthBoundsTestEnableEXT>("vkCmdSetDepthBoundsTestEnableEXT");
        functions.cmdSetStencilTestEnable = context.lookup<PFN_vkCmdSetStencilTestEnableEXT>("vkCmdSetStencilTestEnableEXT");
        functions.cmdSetStencilOp = context.lookup<PFN_vkCmdSetStencilOpEXT>("vkCmdSetStencilOpEXT");
        functions.cmdSetStencilCompareMask = context.lookup<PFN_vkCmdSetStencilCompareMask>("vkCmdSetStencilCompareMask");
        functions.cmdSetStencilWriteMask = context.lookup<PFN_vkCmdSetStencilWriteMask>("vkCmdSetStencilWriteMask");
        functions.cmdSetStencilReference = context.lookup<PFN_vkCmdSetStencilReference>("vkCmdSetStencilReference");
    }
    functions.cmdBindVertexBuffers = context.Function<PFN_vkCmdBindVertexBuffers>("vkCmdBindVertexBuffers");
    functions.cmdBindIndexBuffer = context.Function<PFN_vkCmdBindIndexBuffer>("vkCmdBindIndexBuffer");
    functions.cmdDraw = context.Function<PFN_vkCmdDraw>("vkCmdDraw");
    functions.cmdDrawIndexed = context.Function<PFN_vkCmdDrawIndexed>("vkCmdDrawIndexed");
    functions.cmdDrawIndirect = context.Function<PFN_vkCmdDrawIndirect>("vkCmdDrawIndirect");
    functions.cmdDrawIndexedIndirect = context.Function<PFN_vkCmdDrawIndexedIndirect>("vkCmdDrawIndexedIndirect");
    functions.cmdCopyBufferToImage = context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage");
    functions.cmdCopyImageToBuffer = context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer");
    functions.cmdClearColorImage = context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage");
    functions.updateDescriptorSets = context.Function<PFN_vkUpdateDescriptorSets>("vkUpdateDescriptorSets");
    functions.allocateDescriptorSets = context.Function<PFN_vkAllocateDescriptorSets>("vkAllocateDescriptorSets");
    functions.getFenceStatus = context.Function<PFN_vkGetFenceStatus>("vkGetFenceStatus");
    functions.createBuffer = context.Function<PFN_vkCreateBuffer>("vkCreateBuffer");
    functions.destroyBuffer = context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer");
    functions.getBufferMemoryRequirements = context.Function<PFN_vkGetBufferMemoryRequirements>("vkGetBufferMemoryRequirements");
    functions.bindBufferMemory = context.Function<PFN_vkBindBufferMemory>("vkBindBufferMemory");
    functions.allocateMemory = context.Function<PFN_vkAllocateMemory>("vkAllocateMemory");
    functions.freeMemory = context.Function<PFN_vkFreeMemory>("vkFreeMemory");
    functions.mapMemory = context.Function<PFN_vkMapMemory>("vkMapMemory");
    functions.unmapMemory = context.Function<PFN_vkUnmapMemory>("vkUnmapMemory");
}

RenderTarget::RenderTarget(const Context& context, const ColorTarget& target, bool blending) : context(context) {
    VkFormatProperties properties{};
    context.formatProperties(context.physical, target.format, &properties);
    const VkFormatFeatureFlags required = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT | (blending ? VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT : 0u);
    Require((properties.optimalTilingFeatures & required) == required, "render-target format does not support required operations");
    constexpr auto usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VkImageFormatProperties supported{};
    Check(context.imageFormatProperties(context.physical, target.format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage, 0, &supported), "vkGetPhysicalDeviceImageFormatProperties");
    Require(target.extent.width <= supported.maxExtent.width && target.extent.height <= supported.maxExtent.height && (supported.sampleCounts & VK_SAMPLE_COUNT_1_BIT) != 0 && target.bytes <= supported.maxResourceSize, "render target exceeds device image limits");
    Require(target.extent.width <= context.limits.maxFramebufferWidth && target.extent.height <= context.limits.maxFramebufferHeight, "render target exceeds framebuffer limits");
    try {
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = target.format;
        info.extent = {target.extent.width, target.extent.height, 1};
        info.mipLevels = 1;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = usage;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &image), "vkCreateImage");
        VkMemoryRequirements requirements{};
        context.Function<PFN_vkGetImageMemoryRequirements>("vkGetImageMemoryRequirements")(context.device, image, &requirements);
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = context.MemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        memory = AllocateImageMemory(context, allocation, requirements.memoryTypeBits, "vkAllocateMemory render target", &memoryType);
        memoryBytes = allocation.allocationSize;
        Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, image, memory, 0), "vkBindImageMemory");
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = target.format;
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &view), "vkCreateImageView");
    } catch (...) {
        release();
        throw;
    }
}

RenderTarget::~RenderTarget() {
    release();
}

void RenderTarget::release() noexcept {
    if (view) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, view, nullptr);
    if (image) context.Function<PFN_vkDestroyImage>("vkDestroyImage")(context.device, image, nullptr);
    ReleaseImageMemory(context, memory, memoryBytes, memoryType);
}

VkImage RenderTarget::Image() const {
    return image;
}

VkImageView RenderTarget::View() const {
    return view;
}

void NoteGuestWorkOnCommandBuffer(VkCommandBuffer commands) {
    GuestWorkMark::Note(commands);
}

CommandBatch::CommandBatch(const Context& context) : context(context) {
    // Records into the device's one command pool and submits to its queue: device-lock work only.
    GuestMemory::AssertGpuLockHeld("CommandBatch");
    try {
        VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocation.commandPool = context.pool;
        allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocation.commandBufferCount = 1;
        Check(context.Function<PFN_vkAllocateCommandBuffers>("vkAllocateCommandBuffers")(context.device, &allocation, &commands), "vkAllocateCommandBuffers");
        VkFenceCreateInfo info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VkFence created = VK_NULL_HANDLE;
        Check(context.Function<PFN_vkCreateFence>("vkCreateFence")(context.device, &info, nullptr, &created), "vkCreateFence");
        fence = created;
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        Check(context.Function<PFN_vkBeginCommandBuffer>("vkBeginCommandBuffer")(commands, &begin), "vkBeginCommandBuffer");
        WriteCheckpointSentinel(context, commands);
        // Work recorded so far goes first in queue order, so this batch sees its results.
        if (auto* recorder = Recorder::Active(); recorder != nullptr && recorder->Recording()) recorder->Submit();
        if (context.detiler != nullptr) {
            detiler = context.detiler;
            detiler->BeginStandaloneBatch();
        }
    } catch (...) {
        release();
        throw;
    }
}

CommandBatch::~CommandBatch() {
    release();
}

void CommandBatch::release() noexcept {
    GuestWorkMark::Forget(commands);
    if (pending) {
        auto result = context.Resolved(&DeviceFunctions::getFenceStatus, "vkGetFenceStatus")(context.device, fence);
        if (result == VK_NOT_READY) {
            const QueueAccess access(context.queue);
            result = context.Function<PFN_vkQueueWaitIdle>("vkQueueWaitIdle")(context.queue);
        }
        if (NoteLoss(context, result) != VK_SUCCESS && result != VK_ERROR_DEVICE_LOST) std::terminate();
    }
    if (commands) context.Function<PFN_vkFreeCommandBuffers>("vkFreeCommandBuffers")(context.device, context.pool, 1, &commands);
    if (fence) context.Function<PFN_vkDestroyFence>("vkDestroyFence")(context.device, fence, nullptr);
    ReleaseStandalone();
}

VkCommandBuffer CommandBatch::Handle() const {
    return commands;
}

void CommandBatch::SubmitAndWait() {
    Submit();
    Wait();
}

void CommandBatch::OnValidated(Validation validation) {
    validations.push_back(std::move(validation));
}

void CommandBatch::Keep(std::shared_ptr<void> object) {
    kept.push_back(std::move(object));
}

void CommandBatch::ReleaseStandalone() noexcept {
    if (detiler != nullptr) {
        detiler->EndStandaloneBatch();
        detiler = nullptr;
    }
}

void CommandBatch::Submit() {
    PerformanceTimer timing("Graphics.Submit");
    Require(!submitted, "command batch has already been submitted");
    Check(context.Function<PFN_vkEndCommandBuffer>("vkEndCommandBuffer")(commands), "vkEndCommandBuffer");
    VkSubmitInfo submission{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submission.commandBufferCount = 1;
    submission.pCommandBuffers = &commands;
    timing.Mark("command_end");
    Check(NoteLoss(context, DestroyDeferredAtIdle(context)), "vkQueueWaitIdle before graphics submit");
    {
        const QueueAccess access(context.queue);
        Check(NoteLoss(context, context.Function<PFN_vkQueueSubmit>("vkQueueSubmit")(context.queue, 1, &submission, fence)), "vkQueueSubmit graphics");
    }
    pending = true;
    submitted = true;
    timing.Mark("queue_submit");
    if (GuestWorkMark::Take(commands)) LibcRunReportMilestone_nid_no_patch(2);
}

void CommandBatch::Wait() {
    Require(submitted, "command batch has not been submitted");
    if (!pending) {
        if (validationFailure) std::rethrow_exception(validationFailure);
        return;
    }
    PerformanceTimer timing("Graphics.Wait");
    const auto waitFences = context.Function<PFN_vkWaitForFences>("vkWaitForFences");
    auto result = waitFences(context.device, 1, &fence, VK_TRUE, 5'000'000'000ULL);
    if (result == VK_TIMEOUT) stalledWaits.fetch_add(1, std::memory_order_relaxed);
    for (int waited = 5; result == VK_TIMEOUT; waited += 5) {
        stalledSlices.fetch_add(1, std::memory_order_relaxed);
        std::fprintf(stderr, "[gpu] command batch still running on the GPU after %d s\n", waited);
        result = waitFences(context.device, 1, &fence, VK_TRUE, 5'000'000'000ULL);
    }
    timing.Mark("fence_wait");
    if (result == VK_SUCCESS || result == VK_ERROR_DEVICE_LOST) pending = false;
    Check(NoteLoss(context, result), "vkWaitForFences graphics");
    ReleaseStandalone();
    if (!validationChecked) {
        validationChecked = true;
        for (auto& validation : validations) {
            try {
                validation();
            } catch (...) {
                validationFailure = std::current_exception();
                break;
            }
        }
        validations.clear();
    }
    // Recorded batches preceded this one, so their completions (write-backs) can run now.
    if (auto* recorder = Recorder::Active()) recorder->Reap();
    if (validationFailure) std::rethrow_exception(validationFailure);
}

CommandBatchStalls CommandBatchWaitStalls() {
    return {stalledWaits.load(std::memory_order_relaxed), stalledSlices.load(std::memory_order_relaxed)};
}

}
