#include "prx/libSceAgcDriver/Graphics/include/InlineList.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileSettings.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineJournal.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MemoryAccounting.hpp"
#include "prx/libc/include/RunReport.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetTransfer.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GpuColorTransfer.hpp"
#include "prx/libSceAgcDriver/Graphics/include/VertexInput.hpp"
#include "prx/libSceAgcDriver/Graphics/include/VertexPlanScratch.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/StagedMerge.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RecordingPool.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BindlessTable.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureService.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SampleOrder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SampleZeroColor.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RenderOverride.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/CaptureTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libSceAgcDriver/Execution/include/TracyZone.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileCounter.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/ThreadScratch.hpp"
#include "ThreadOwned.hpp"
#include "prx/libc/include/General.hpp"
#include "Optimization/include/Optimization/ShaderStageInputInfo.hpp"
#include "SpirvBackend/SpirvAnalysis.hpp"
#include "ShaderDiskCache.hpp"
#include "ThreadOwned.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <functional>
#include <optional>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <set>
#include <span>
#include <unordered_map>
#include <type_traits>
#include <utility>
#include <x86intrin.h>

namespace AgcDriver::Graphics {

void WriteCheckpointMarker(const Context& context, VkCommandBuffer commands, std::uint64_t serial, std::uint32_t queue);
void WriteNvCheckpointToken(const Context& context, VkCommandBuffer commands, std::uint64_t token, std::uint32_t queue);

namespace {
enum class VkDrawKind : std::size_t { Direct, Indexed, Indirect, Mesh, Count };
std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(VkDrawKind::Count)> vkDrawCounts{};
void CountVkDraw(VkDrawKind kind) {
    vkDrawCounts[static_cast<std::size_t>(kind)].fetch_add(1, std::memory_order_relaxed);
}


bool DrawFaultTokens() {
    static const bool enabled = std::getenv("APS5_GPU_CHECKPOINTS") != nullptr;
    return enabled;
}

void noteDrawFaultToken(const Context& context, Recorder& recorder, VkCommandBuffer commands, std::span<const CompiledShader> shaders, const Pm4::DrawParameters& draw, std::uint32_t stage, const Pm4::DrawParameters::IndirectDraw* args) {
    try {
        if (!DrawFaultTokens()) return;
        const auto queue = GuestMemory::CurrentPacket().queue;
        if (queue != 0) return;
        const auto faultToken = AgcDriver::FaultTokenRing::Instance().Claim();
        if (faultToken == 0) return;
        AgcDriver::FaultTokenEntry entry;
        entry.submitSerial = recorder.OpenSerial();
        for (const auto& shader : shaders) {
            if (shader.program == nullptr || (entry.variantId != 0 && shader.stage != ShaderRecompiler::ShaderStage::Fragment)) continue;
            entry.variantId = shader.program->variantId;
            entry.programAddress = shader.codeAddress;
        }
        entry.stage = stage;
        entry.queue = queue;
        entry.recorderId = recorder.Id();
        entry.argBuffer = 0;
        entry.argOffset = 0;
        entry.argStride = 0;
        entry.argCount = 0;
        for (auto& word : entry.argWords) word = 0;
        if (args != nullptr) {
            entry.argBuffer = args->arguments;
            entry.argOffset = 0;
            entry.argStride = args->stride;
            try {
                constexpr std::uint32_t argWordLimit = 4;
                const auto first = Pm4::ReadDrawArgumentsUnsynced(*args, 0);
                entry.argWords[0] = first.count;
                entry.argWords[1] = first.instances;
                entry.argWords[2] = first.firstVertexOrIndex;
                entry.argWords[3] = draw.indexed ? first.vertexOffset : first.firstInstance;
                entry.argCount = argWordLimit;
            } catch (...) {
                entry.argCount = 0;
            }
        }
        std::snprintf(entry.desc, sizeof(entry.desc), "draw%s%s c=%u i=%u", draw.indexed ? " indexed" : "", args != nullptr ? " indirect" : "", draw.indexCount, draw.instanceCount);
        if (AgcDriver::FaultTokenRing::Instance().Publish(faultToken, entry)) recorder.NoteFaultToken(faultToken);
        WriteCheckpointMarker(context, commands, faultToken, queue);
        WriteNvCheckpointToken(context, commands, faultToken, queue);
    } catch (...) {
    }
}

struct PixelFunctionLdsPool {
    Context context{};
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkDescriptorSetLayout empty = VK_NULL_HANDLE;
    VkDescriptorSetLayout bufferLayout = VK_NULL_HANDLE;
    std::uint32_t* header = nullptr;
    std::uint32_t subgroupSize = 0;
    std::uint32_t slots = 0;
    bool announced = false;
};

std::mutex& PixelLdsMutex() {
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<VkDevice, PixelFunctionLdsPool>& PixelLdsPools() {
    static std::unordered_map<VkDevice, PixelFunctionLdsPool> pools;
    return pools;
}

struct MeshWindowPool {
    Context context{};
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
};

std::mutex& MeshWindowMutex() {
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<VkDevice, MeshWindowPool>& MeshWindowPools() {
    static std::unordered_map<VkDevice, MeshWindowPool> pools;
    return pools;
}

void DestroyMeshWindow(MeshWindowPool& pool) {
    if (pool.descriptorPool != VK_NULL_HANDLE) pool.context.Function<PFN_vkDestroyDescriptorPool>("vkDestroyDescriptorPool")(pool.context.device, pool.descriptorPool, nullptr);
    if (pool.buffer != VK_NULL_HANDLE) pool.context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")(pool.context.device, pool.buffer, nullptr);
    if (pool.memory != VK_NULL_HANDLE) MemoryAccounting::Free(pool.context, pool.memory);
    if (pool.layout != VK_NULL_HANDLE) pool.context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(pool.context.device, pool.layout, nullptr);
    pool = MeshWindowPool{};
}

void DestroyPixelFunctionLds(PixelFunctionLdsPool& pool) {
    if (pool.header != nullptr) pool.context.Function<PFN_vkUnmapMemory>("vkUnmapMemory")(pool.context.device, pool.memory);
    if (pool.descriptorPool != VK_NULL_HANDLE) pool.context.Function<PFN_vkDestroyDescriptorPool>("vkDestroyDescriptorPool")(pool.context.device, pool.descriptorPool, nullptr);
    if (pool.buffer != VK_NULL_HANDLE) pool.context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")(pool.context.device, pool.buffer, nullptr);
    if (pool.memory != VK_NULL_HANDLE) MemoryAccounting::Free(pool.context, pool.memory);
    if (pool.bufferLayout != VK_NULL_HANDLE) pool.context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(pool.context.device, pool.bufferLayout, nullptr);
    if (pool.empty != VK_NULL_HANDLE) pool.context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(pool.context.device, pool.empty, nullptr);
    pool.header = nullptr;
    pool.descriptorPool = VK_NULL_HANDLE;
    pool.set = VK_NULL_HANDLE;
    pool.buffer = VK_NULL_HANDLE;
    pool.memory = VK_NULL_HANDLE;
    pool.bufferLayout = VK_NULL_HANDLE;
    pool.empty = VK_NULL_HANDLE;
}

}

PixelFunctionLdsLayouts PixelFunctionLdsSetLayouts(const Context& context) {
    std::lock_guard lock(PixelLdsMutex());
    auto& pool = PixelLdsPools()[context.device];
    if (pool.bufferLayout == VK_NULL_HANDLE) {
        pool.context = context;
        VkDescriptorSetLayoutCreateInfo emptyInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        Check(context.Function<PFN_vkCreateDescriptorSetLayout>("vkCreateDescriptorSetLayout")(context.device, &emptyInfo, nullptr, &pool.empty), "vkCreateDescriptorSetLayout pixel function LDS empty");
        const VkDescriptorSetLayoutBinding binding{0u, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1u, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        info.bindingCount = 1u;
        info.pBindings = &binding;
        Check(context.Function<PFN_vkCreateDescriptorSetLayout>("vkCreateDescriptorSetLayout")(context.device, &info, nullptr, &pool.bufferLayout), "vkCreateDescriptorSetLayout pixel function LDS");
    }
    return {pool.empty, pool.bufferLayout};
}

void PreparePixelFunctionLds(const Context& context, VkCommandBuffer commands, std::uint32_t subgroupSize) {
    const auto operations = VK_SUBGROUP_FEATURE_BASIC_BIT | VK_SUBGROUP_FEATURE_BALLOT_BIT;
    Require((context.subgroup.supportedStages & VK_SHADER_STAGE_FRAGMENT_BIT) != 0 && (context.subgroup.supportedOperations & operations) == operations, "pixel function LDS needs fragment subgroup elect, ballot and broadcast");
    Require(subgroupSize != 0u && subgroupSize == context.subgroup.subgroupSize, "pixel function LDS subgroup size does not match the device");
    std::lock_guard lock(PixelLdsMutex());
    auto& pool = PixelLdsPools()[context.device];
    Require(pool.bufferLayout != VK_NULL_HANDLE, "pixel function LDS descriptor set layout was not created");
    if (pool.buffer == VK_NULL_HANDLE) {
        const auto stride = static_cast<std::uint64_t>(subgroupSize) * ShaderRecompiler::FunctionLdsDwordLimit * 4ull;
        const auto budget = std::min<std::uint64_t>(context.limits.maxStorageBufferRange, 2ull << 30);
        Require(budget > 16ull + stride, "pixel function LDS does not fit in the device storage buffer range");
        pool.slots = static_cast<std::uint32_t>((budget - 16ull) / stride);
        pool.subgroupSize = subgroupSize;
        const auto bytes = 16ull + stride * pool.slots;
        VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bufferInfo.size = bytes;
        bufferInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        Check(context.Function<PFN_vkCreateBuffer>("vkCreateBuffer")(context.device, &bufferInfo, nullptr, &pool.buffer), "vkCreateBuffer pixel function LDS");
        VkMemoryRequirements requirements{};
        context.Function<PFN_vkGetBufferMemoryRequirements>("vkGetBufferMemoryRequirements")(context.device, pool.buffer, &requirements);
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = requirements.size;
        constexpr auto hostCoherent = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        constexpr auto deviceLocalHost = hostCoherent | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        std::optional<std::uint32_t> deviceLocalType;
        std::optional<std::uint32_t> hostOnlyType;
        for (std::uint32_t i = 0; i < context.memory.memoryTypeCount; ++i) {
            if ((requirements.memoryTypeBits & (1u << i)) == 0) continue;
            const auto flags = context.memory.memoryTypes[i].propertyFlags;
            const auto heap = context.memory.memoryTypes[i].heapIndex;
            if (!deviceLocalType && (flags & deviceLocalHost) == deviceLocalHost && context.memory.memoryHeaps[heap].size >= requirements.size) {
                deviceLocalType = i;
            }
            if (!hostOnlyType && (flags & hostCoherent) == hostCoherent && (flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) == 0) {
                hostOnlyType = i;
            }
        }
        const auto hostType = hostOnlyType.value_or(context.MemoryType(requirements.memoryTypeBits, hostCoherent));
        allocation.memoryTypeIndex = deviceLocalType.value_or(hostType);
        auto allocated = MemoryAccounting::Allocate(context, allocation, "pixel function LDS", &pool.memory);
        if (allocated != VK_SUCCESS && deviceLocalType && allocation.memoryTypeIndex == *deviceLocalType && hostType != *deviceLocalType) {
            allocation.memoryTypeIndex = hostType;
            allocated = MemoryAccounting::Allocate(context, allocation, "pixel function LDS", &pool.memory);
        }
        if (allocated != VK_SUCCESS) {
            context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")(context.device, pool.buffer, nullptr);
            pool.buffer = VK_NULL_HANDLE;
            pool.memory = VK_NULL_HANDLE;
            Check(allocated, "vkAllocateMemory pixel function LDS");
        }
        Check(context.Function<PFN_vkBindBufferMemory>("vkBindBufferMemory")(context.device, pool.buffer, pool.memory, 0), "vkBindBufferMemory pixel function LDS");
        Check(context.Function<PFN_vkMapMemory>("vkMapMemory")(context.device, pool.memory, 0, 16, 0, reinterpret_cast<void**>(&pool.header)), "vkMapMemory pixel function LDS");
        pool.header[0] = 0u;
        pool.header[1] = 0u;
        pool.header[2] = pool.slots;
        const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1u};
        VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        poolInfo.maxSets = 1u;
        poolInfo.poolSizeCount = 1u;
        poolInfo.pPoolSizes = &size;
        Check(context.Function<PFN_vkCreateDescriptorPool>("vkCreateDescriptorPool")(context.device, &poolInfo, nullptr, &pool.descriptorPool), "vkCreateDescriptorPool pixel function LDS");
        VkDescriptorSetAllocateInfo sets{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        sets.descriptorPool = pool.descriptorPool;
        sets.descriptorSetCount = 1u;
        sets.pSetLayouts = &pool.bufferLayout;
        Check(context.Function<PFN_vkAllocateDescriptorSets>("vkAllocateDescriptorSets")(context.device, &sets, &pool.set), "vkAllocateDescriptorSets pixel function LDS");
        const VkDescriptorBufferInfo buffer{pool.buffer, 0, bytes};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = pool.set;
        write.dstBinding = 0u;
        write.descriptorCount = 1u;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &buffer;
        context.Function<PFN_vkUpdateDescriptorSets>("vkUpdateDescriptorSets")(context.device, 1u, &write, 0u, nullptr);
        std::fprintf(stderr, "[gpu] pixel function LDS pool: %u subgroups, %llu MiB, stride %u lanes\n", pool.slots, static_cast<unsigned long long>(bytes >> 20u), subgroupSize);
        pool.announced = true;
    }
    Require(pool.subgroupSize == subgroupSize, "pixel function LDS subgroup size does not match the pool");
    const VkMemoryBarrier beforeFill{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT};
    context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &beforeFill, 0, nullptr, 0, nullptr);
    context.Resolved(&DeviceFunctions::cmdFillBuffer, "vkCmdFillBuffer")(commands, pool.buffer, 0, 4, 0u);
    const VkMemoryBarrier afterFill{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
    context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &afterFill, 0, nullptr, 0, nullptr);
}

bool UsesMeshWindow(std::span<const CompiledShader> shaders) {
    return std::ranges::any_of(shaders, [](const CompiledShader& shader) { return shader.program != nullptr && shader.program->meshWindowBuffer; });
}

VkDescriptorSetLayout MeshWindowSetLayout(const Context& context) {
    std::lock_guard lock(MeshWindowMutex());
    auto& pool = MeshWindowPools()[context.device];
    if (pool.layout == VK_NULL_HANDLE) {
        pool.context = context;
        const VkDescriptorSetLayoutBinding binding{0u, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1u, VK_SHADER_STAGE_MESH_BIT_EXT, nullptr};
        VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        info.bindingCount = 1u;
        info.pBindings = &binding;
        Check(context.Function<PFN_vkCreateDescriptorSetLayout>("vkCreateDescriptorSetLayout")(context.device, &info, nullptr, &pool.layout), "vkCreateDescriptorSetLayout mesh window");
    }
    return pool.layout;
}

void PrepareMeshWindow(const Context& context) {
    std::lock_guard lock(MeshWindowMutex());
    auto& pool = MeshWindowPools()[context.device];
    Require(pool.layout != VK_NULL_HANDLE, "mesh window descriptor set layout was not created");
    if (pool.set != VK_NULL_HANDLE) return;
    try {
        const auto bytes = (static_cast<std::uint64_t>(ShaderRecompiler::MeshWindowHeaderDwords) + static_cast<std::uint64_t>(ShaderRecompiler::MeshWindowSlots) * ShaderRecompiler::MeshWindowSlotDwords) * 4ull;
        Require(bytes <= context.limits.maxStorageBufferRange, "mesh window pool does not fit in the device storage buffer range");
        VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bufferInfo.size = bytes;
        bufferInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        Check(context.Function<PFN_vkCreateBuffer>("vkCreateBuffer")(context.device, &bufferInfo, nullptr, &pool.buffer), "vkCreateBuffer mesh window");
        VkMemoryRequirements requirements{};
        context.Function<PFN_vkGetBufferMemoryRequirements>("vkGetBufferMemoryRequirements")(context.device, pool.buffer, &requirements);
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = context.MemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        auto allocated = MemoryAccounting::Allocate(context, allocation, "mesh window", &pool.memory);
        if (allocated == VK_ERROR_OUT_OF_DEVICE_MEMORY) {
            if (const auto host = context.RefusedDeviceMemoryFallback(requirements.memoryTypeBits, allocation.memoryTypeIndex)) {
                std::fprintf(stderr, "[gpu] mesh window pool: device-local memory is full, placing its %llu MiB in host memory type %u\n", static_cast<unsigned long long>(requirements.size >> 20u), *host);
                allocation.memoryTypeIndex = *host;
                allocated = MemoryAccounting::Allocate(context, allocation, "mesh window", &pool.memory);
            }
        }
        Check(allocated, "vkAllocateMemory mesh window");
        Check(context.Function<PFN_vkBindBufferMemory>("vkBindBufferMemory")(context.device, pool.buffer, pool.memory, 0), "vkBindBufferMemory mesh window");
        const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1u};
        VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        poolInfo.maxSets = 1u;
        poolInfo.poolSizeCount = 1u;
        poolInfo.pPoolSizes = &size;
        Check(context.Function<PFN_vkCreateDescriptorPool>("vkCreateDescriptorPool")(context.device, &poolInfo, nullptr, &pool.descriptorPool), "vkCreateDescriptorPool mesh window");
        VkDescriptorSetAllocateInfo sets{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        sets.descriptorPool = pool.descriptorPool;
        sets.descriptorSetCount = 1u;
        sets.pSetLayouts = &pool.layout;
        VkDescriptorSet set = VK_NULL_HANDLE;
        Check(context.Function<PFN_vkAllocateDescriptorSets>("vkAllocateDescriptorSets")(context.device, &sets, &set), "vkAllocateDescriptorSets mesh window");
        const VkDescriptorBufferInfo buffer{pool.buffer, 0, bytes};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = set;
        write.dstBinding = 0u;
        write.descriptorCount = 1u;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &buffer;
        context.Function<PFN_vkUpdateDescriptorSets>("vkUpdateDescriptorSets")(context.device, 1u, &write, 0u, nullptr);
        CommandBatch batch(context);
        const auto commands = batch.Handle();
        context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, pool.buffer, 0, ShaderRecompiler::MeshWindowHeaderDwords * 4u, 0u);
        const VkMemoryBarrier afterFill{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &afterFill, 0, nullptr, 0, nullptr);
        batch.SubmitAndWait();
        pool.set = set;
        std::fprintf(stderr, "[gpu] mesh window pool: %u workgroup slots, %llu MiB\n", ShaderRecompiler::MeshWindowSlots, static_cast<unsigned long long>(bytes >> 20u));
    } catch (...) {
        const auto layout = pool.layout;
        pool.layout = VK_NULL_HANDLE;
        DestroyMeshWindow(pool);
        pool.context = context;
        pool.layout = layout;
        throw;
    }
}

void BindMeshWindow(const Context& context, VkCommandBuffer commands, VkPipelineLayout layout) {
    std::lock_guard lock(MeshWindowMutex());
    const auto& pool = MeshWindowPools().at(context.device);
    Require(pool.set != VK_NULL_HANDLE, "mesh window buffer was not prepared");
    context.Resolved(&DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, ShaderRecompiler::MeshWindowDescriptorSet, 1, &pool.set, 0, nullptr);
}

void ReleaseMeshWindow(VkDevice device) {
    std::lock_guard lock(MeshWindowMutex());
    const auto found = MeshWindowPools().find(device);
    if (found == MeshWindowPools().end()) return;
    DestroyMeshWindow(found->second);
    MeshWindowPools().erase(found);
}

std::uint32_t PixelFunctionLdsSubgroup(std::span<const CompiledShader> shaders) {
    std::uint32_t subgroup = 0u;
    for (const auto& shader : shaders) {
        if (shader.program != nullptr && shader.program->functionLdsBuffer) subgroup = shader.program->hostSubgroupSize;
    }
    return subgroup;
}

void BindPixelFunctionLds(const Context& context, VkCommandBuffer commands, VkPipelineLayout layout) {
    std::lock_guard lock(PixelLdsMutex());
    const auto& pool = PixelLdsPools().at(context.device);
    Require(pool.set != VK_NULL_HANDLE, "pixel function LDS buffer was not prepared");
    context.Resolved(&DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, ShaderRecompiler::PixelFunctionLdsDescriptorSet, 1, &pool.set, 0, nullptr);
}

void CheckPixelFunctionLds(const Context& context) {
    std::lock_guard lock(PixelLdsMutex());
    const auto found = PixelLdsPools().find(context.device);
    if (found == PixelLdsPools().end() || found->second.header == nullptr) return;
    const auto exhausted = found->second.header[1] != 0u;
    found->second.header[1] = 0u;
    if (exhausted) throw std::runtime_error("AGC graphics: pixel function LDS subgroup slots exhausted");
}

void ReleasePixelFunctionLds(VkDevice device) {
    std::lock_guard lock(PixelLdsMutex());
    const auto found = PixelLdsPools().find(device);
    if (found == PixelLdsPools().end()) return;
    DestroyPixelFunctionLds(found->second);
    PixelLdsPools().erase(found);
}

std::uint64_t DrawRenderPassKey(const Context& context, const State& state, std::span<const VkImageView> targetViews) {
    std::uint64_t key = 14695981039346656037ull;
    const auto mix = [&](std::uint64_t value) {
        key ^= value;
        key *= 1099511628211ull;
    };
    for (const auto view : targetViews) mix(reinterpret_cast<std::uint64_t>(view));
    if (state.blends.size() != state.colors.size()) {
        mix(state.blends.size());
        for (const auto& color : state.colors) mix(color.exportIndex);
    }
    for (const auto& color : state.colors) {
        if (color.partialWriteMask != 0u) mix(0x6d65726765000000ull | color.exportIndex);
    }
    mix(state.renderExtent.width);
    mix(state.renderExtent.height);
    mix(state.samples);
    mix(state.mergedCoverage);
    mix(state.truncatedCoverage);
    mix(state.customSampleLocations);
    if (state.customSampleLocations) {
        mix(state.sampleLocationGrid);
        for (const auto location : state.sampleLocations) mix(location);
    }
    if (!context.provokingVertexModePerPipeline) mix(state.provokingVertexMode);
    if (state.rasterizerDiscard) mix(0x6469736361726400ull);
    return key;
}

namespace {

bool writesStencilTarget(const State& state) {
    const auto keeps = [](const VkStencilOpState& face) {
        return face.writeMask == 0u || (face.failOp == VK_STENCIL_OP_KEEP && face.passOp == VK_STENCIL_OP_KEEP && face.depthFailOp == VK_STENCIL_OP_KEEP);
    };
    return state.stencilTest && (!keeps(state.stencilFront) || !keeps(state.stencilBack));
}

bool writesDepthTarget(const State& state) {
    return state.depthWrite || writesStencilTarget(state);
}

bool samplesAttachedDepth(const Context& context, const State& state, const ShaderResources& resources, const RenderOverride& renderOverride) {
    if (!state.depth || !SamplesNativeDepthTarget_nid_no_patch(context, *state.depth, resources.SampledTextures())) return false;
    Require(!writesDepthTarget(state) && !renderOverride.forceDepthWrite, "sampling a native multisampled depth target the draw attaches is not implemented while the draw writes it");
    Require(context.graphicsPipelineLibrary, "sampling a native multisampled depth target the draw attaches requires dynamic rendering");
    return true;
}

bool rendersDepthTarget(const State& state) {
    return !state.rasterizerDiscard && writesDepthTarget(state);
}

std::optional<std::uint8_t> overwrittenStencil(const State& state) {
    const auto replaces = [](const VkStencilOpState& face) { return face.compareOp == VK_COMPARE_OP_ALWAYS && face.passOp == VK_STENCIL_OP_REPLACE && face.writeMask == 0xffu; };
    if (!state.depthTest || !state.depthWrite || state.depthCompare != VK_COMPARE_OP_ALWAYS || state.depthBoundsTest || !state.stencilTest) return std::nullopt;
    if (!replaces(state.stencilFront) || !replaces(state.stencilBack) || state.stencilFront.reference != state.stencilBack.reference) return std::nullopt;
    return static_cast<std::uint8_t>(state.stencilFront.reference);
}

std::size_t colorKeyCount(const ColorTarget& color, std::size_t bytes) {
    if (color.mipCount == 1 && color.depth == 1 && color.dccPipeAligned) return DccKeyCount(ColorTextureTileMode(color.tileMode), color.elementBytes, color.extent.width, color.extent.height, bytes);
    if (color.mipCount > 1 && color.depth == 1 && color.dccPipeAligned && ColorTextureTileMode(color.tileMode) == TextureTileMode::kR64KBX) return DccMipKeySlice(color.extent.width, color.extent.height, color.elementBytes);
    return DccKeyBytes(bytes);
}

std::array<std::byte, 16> clearTexel(const ColorTarget& color, DccKeys keys) {
    std::array<std::byte, 16> texel{};
    const auto elementBytes = static_cast<std::size_t>(color.elementBytes);
    Require(elementBytes != 0 && elementBytes <= texel.size(), "unexpected color element size");
    if (keys == DccKeys::ClearRegister) {
        Require(elementBytes <= sizeof(color.clearWords), "the DCC register clear of a texel over 64 bits is not modeled");
        std::memcpy(texel.data(), color.clearWords.data(), elementBytes);
    } else {
        Require(FillDccClear(ColorTargetDccClearFormat(color), keys, color.dccAlphaOnMsb, std::span(texel.data(), elementBytes)), "the target's format has no encoding of its DCC clear code");
    }
    return texel;
}

bool clearToTexel(StorageTexture& image, const std::array<std::byte, 16>& texel, std::uint32_t elementBytes, const char*& refusal, bool allowRegisterClear = false) {
    std::array<std::byte, 16> repeated{};
    for (std::size_t offset = 0; offset + elementBytes <= repeated.size(); offset += elementBytes) std::memcpy(repeated.data() + offset, texel.data(), elementBytes);
    std::array<std::uint32_t, 4> pattern{};
    std::memcpy(pattern.data(), repeated.data(), repeated.size());
    return image.FillClear(std::span<const std::uint32_t, 4>(pattern), StorageTexture::WholeImage, refusal, allowRegisterClear);
}

void writeTexels(const ColorTarget& color, const std::array<std::byte, 16>& texel) {
    const auto elementBytes = static_cast<std::size_t>(color.elementBytes);
    std::vector<std::byte> texels(color.bytes);
    for (std::size_t offset = 0; offset + elementBytes <= texels.size(); offset += elementBytes) std::memcpy(texels.data() + offset, texel.data(), elementBytes);
    GuestMemory::Write(color.address, texels);
}

void storeClearTexels(const Context& context, const ColorTarget& color, const std::array<std::byte, 16>& texel) {
    StorageTexture::FlushPending(color.address, color.bytes, nullptr, "fast-clear materialization");
    const auto keys = ReadDccKeys(color.dccAddress, color.bytes);
    if (!IsDccClear(keys)) return;
    RequireDccKeysWritable(color.dccAddress, color.bytes, colorKeyCount(color, color.bytes));
    writeTexels(color, keys == DccKeys::ClearRegister ? texel : clearTexel(color, keys));
    MarkDccUncompressed(context, color.dccAddress, color.bytes, colorKeyCount(color, color.bytes));
}

void storeSingleTexels(const Context& context, const ColorTarget& color) {
    Require(!ColorTileModeIsLinear(color.tileMode), "comp-to-single DCC keys of a linear color target");
    const ColorTargetLayout surface(color.extent.width, color.extent.height, color.tileMode, color.elementBytes, color.pipeBankXor);
    Require(surface.Bytes() == color.bytes, "comp-to-single DCC keys over a color target whose layout differs from its surface");
    RequireDccKeysWritable(color.dccAddress, color.bytes, colorKeyCount(color, color.bytes));
    StorageTexture::FlushPending(color.address, color.bytes, nullptr, "comp-to-single expansion");
    std::vector<std::byte> texels(color.bytes);
    GuestMemory::Read(color.address, texels, surface.Alignment());
    constexpr std::size_t BlockBytes = 256;
    for (std::uint32_t y = 0; y < color.extent.height; ++y) {
        for (std::uint32_t x = 0; x < color.extent.width; ++x) {
            const auto offset = surface.Offset(x, y);
            const auto first = offset / BlockBytes * BlockBytes;
            if (offset != first) std::memcpy(texels.data() + offset, texels.data() + first, color.elementBytes);
        }
    }
    GuestMemory::Write(color.address, texels, surface.Alignment());
    MarkDccUncompressed(context, color.dccAddress, color.bytes, colorKeyCount(color, color.bytes));
}

bool clearNeedsTargetLayout(const ColorTarget& color, DccKeys keys) {
    return ColorTargetDccClearFormat(color) != color.format && (keys == DccKeys::Clear0001 || keys == DccKeys::Clear1110);
}

void materializeRegisterClear(const Context& context, const ColorTarget& color, StorageTexture& resident) {
    if (color.dccAddress == 0 || resident.Descriptor().dccAddress != color.dccAddress) return;
    const auto provedKeys = ProvedCurrentDccKeys(color.dccAddress, color.bytes, resident.TargetKeyProof());
    const auto keyBytes = static_cast<std::size_t>(color.bytes / 256);
    if (clearNeedsTargetLayout(color, provedKeys)) {
        if (auto* recorder = Recorder::Active(); keyBytes != 0 && recorder != nullptr && recorder->PendingWriteOverlaps(color.dccAddress, keyBytes)) {
            Recorder::CountSync(2);
            recorder->SyncThrough(color.dccAddress, keyBytes);
        }
        storeClearTexels(context, color, clearTexel(color, DccKeys::ClearRegister));
        resident.Refresh();
        return;
    }
    if (provedKeys != DccKeys::ClearRegister) return;
    RequireDccKeysWritable(color.dccAddress, color.bytes, colorKeyCount(color, color.bytes));
    const auto texel = clearTexel(color, DccKeys::ClearRegister);
    const char* refusal = nullptr;
    const bool pendingKeysKnown = KnownPendingDccKeys(color.dccAddress, color.bytes) == DccKeys::ClearRegister;
    bool cleared = clearToTexel(resident, texel, color.elementBytes, refusal, pendingKeysKnown);
    if (!cleared && keyBytes != 0) {
        if (auto* recorder = Recorder::Active(); recorder != nullptr && recorder->PendingWriteOverlaps(color.dccAddress, keyBytes)) {
            Recorder::CountSync(2);
            recorder->SyncThrough(color.dccAddress, keyBytes);
            if (CurrentDccKeys(color.dccAddress, color.bytes) != DccKeys::ClearRegister) return;
            cleared = clearToTexel(resident, texel, color.elementBytes, refusal);
        }
    }
    if (cleared) {
        MarkDccUncompressed(context, color.dccAddress, color.bytes, colorKeyCount(color, color.bytes));
        return;
    }
    storeClearTexels(context, color, texel);
    resident.Refresh();
}

enum class CmaskState { Expanded, Cleared, Partial };

struct CmaskProof {
    std::size_t bytes = 0;
    std::uint64_t generation = 0;
    std::uint64_t tiles = 0;
};

AgcDriver::Mutex& cmaskProofMutex() {
    static AgcDriver::Mutex mutex;
    return mutex;
}

std::unordered_map<std::uint64_t, CmaskProof>& cmaskProofs() {
    static std::unordered_map<std::uint64_t, CmaskProof> proofs;
    return proofs;
}

bool cmaskProved(std::uint64_t address, std::size_t bytes, std::uint64_t tiles = 0) {
    if (GuestMemory::CollectWrites(address, bytes) == 0) return false;
    std::lock_guard lock(cmaskProofMutex());
    const auto found = cmaskProofs().find(address);
    return found != cmaskProofs().end() && found->second.bytes == bytes && (found->second.tiles == 0 || found->second.tiles == tiles) && !GuestMemory::StoredOver(address, bytes, found->second.generation);
}

void proveCmask(std::uint64_t address, std::size_t bytes, std::uint64_t generation, std::uint64_t tiles = 0) {
    std::lock_guard lock(cmaskProofMutex());
    if (generation == 0) cmaskProofs().erase(address);
    else cmaskProofs()[address] = {bytes, generation, tiles};
}

void requireCmaskCodes(std::uint32_t codes) {
    Require((codes & 1u) == 0, "a CMASK fast clear of a DCC color target, whose clear belongs in its DCC keys, was recorded");
}

std::optional<std::vector<std::byte>> cmaskAfterPendingFills(const Recorder& recorder, std::uint64_t address, std::size_t bytes) {
    if (address % 4u != 0 || bytes % 4u != 0) return std::nullopt;
    auto writes = recorder.PendingWritesOver(address, bytes);
    std::sort(writes.begin(), writes.end(), [](const Recorder::PendingWrite& a, const Recorder::PendingWrite& b) { return a.note > b.note; });
    std::vector<std::uint32_t> words(bytes / 4u);
    std::vector<const Recorder::PendingWrite*> landed(words.size(), nullptr);
    for (const auto& write : writes) {
        const auto from = std::max(write.begin, address) & ~std::uint64_t{3};
        const auto to = std::min(write.end, address + bytes);
        for (auto at = from; at < to; at += 4u) {
            const auto index = static_cast<std::size_t>((at - address) / 4u);
            if (landed[index] != nullptr) continue;
            if (write.word < 0 || at < write.begin || at + 4u > write.end) return std::nullopt;
            words[index] = static_cast<std::uint32_t>(write.word);
            landed[index] = &write;
        }
    }
    if (std::ranges::any_of(landed, [](const auto* write) { return write == nullptr || write->finished; })) {
        if (!GuestMemory::Accessible(reinterpret_cast<const void*>(address), bytes)) return std::nullopt;
        GuestMemory::GuardRead(address, bytes);
        const auto* guest = reinterpret_cast<const volatile std::uint32_t*>(address);
        for (std::size_t index = 0; index < words.size(); ++index) {
            if (landed[index] == nullptr || landed[index]->finished) words[index] = guest[index];
        }
    }
    std::vector<std::byte> mask(bytes);
    std::memcpy(mask.data(), words.data(), bytes);
    return mask;
}

std::vector<std::byte> readCmaskBytes(std::uint64_t address, std::size_t bytes, std::size_t alignment) {
    static_cast<void>(Recorder::RecordQueuedLabelsOver(address, bytes));
    const bool locked = GuestMemory::GpuMutex().HeldByThisThread();
    auto* recorder = Recorder::Active();
    if (locked && recorder != nullptr && recorder->PendingWriteOverlaps(address, bytes)) {
        if (address % alignment == 0 && !AnyShadowedOverlaps(address, bytes)) {
            if (auto mask = cmaskAfterPendingFills(*recorder, address, bytes)) return std::move(*mask);
        }
        Recorder::CountSync(2);
        recorder->SyncThrough(address, bytes);
    }
    if (AnyShadowedOverlaps(address, bytes)) {
        Require(locked, "a CMASK under a unit shadow must be read under the device lock");
        PublishShadow(address, bytes, PublishScope::Whole, PublishReason::Keys);
        if (recorder != nullptr) {
            Recorder::CountSync(2);
            recorder->Sync();
        }
    }
    std::vector<std::byte> mask(bytes);
    GuestMemory::Read(address, mask, alignment);
    return mask;
}

CmaskState readCmask(const ColorTarget& color, const CmaskLayout& layout, std::vector<std::uint32_t>& cleared) {
    const auto mask = readCmaskBytes(color.cmaskAddress, layout.Bytes(), CmaskLayout::Alignment);
    const auto uniform = [&](std::byte value) { return std::all_of(mask.begin(), mask.end(), [&](std::byte entry) { return entry == value; }); };
    if (color.coverageSamples > color.samples) {
        for (std::uint32_t tileY = 0; tileY < layout.TilesY(); ++tileY) {
            for (std::uint32_t tileX = 0; tileX < layout.TilesX(); ++tileX) {
                const auto nibble = layout.Nibble(tileX, tileY, color.cmaskSlice);
                const auto code = (std::to_integer<std::uint32_t>(mask[nibble / 2u]) >> ((nibble % 2u) * 4u)) & 0xfu;
                if (code != 0u && (code >> 2u) != 3u) {
                    char text[128];
                    std::snprintf(text, sizeof(text), "AGC graphics: CMASK code 0x%x of a one-fragment color target is not implemented", code);
                    throw std::runtime_error(text);
                }
            }
        }
    }
    if (uniform(std::byte{0xff})) return CmaskState::Expanded;
    if (uniform(std::byte{0})) return CmaskState::Cleared;
    for (std::uint32_t tileY = 0; tileY < layout.TilesY(); ++tileY) {
        for (std::uint32_t tileX = 0; tileX < layout.TilesX(); ++tileX) {
            const auto nibble = layout.Nibble(tileX, tileY, color.cmaskSlice);
            const auto code = (std::to_integer<std::uint32_t>(mask[nibble / 2u]) >> ((nibble % 2u) * 4u)) & 0xfu;
            if (code == 0u) cleared.push_back(tileY * layout.TilesX() + tileX);
        }
    }
    if (cleared.empty()) return CmaskState::Expanded;
    if (cleared.size() == static_cast<std::size_t>(layout.TilesX()) * layout.TilesY()) return CmaskState::Cleared;
    return CmaskState::Partial;
}

void storeCmaskClearTexels(const ColorTarget& color, const ColorTargetLayout& surface, std::uint32_t tilesX, std::uint32_t tilesY, const std::vector<std::uint32_t>* tiles, const std::array<std::byte, 16>& texel) {
    StorageTexture::FlushPending(color.address, color.bytes, nullptr, "fast-clear materialization");
    Require(surface.Bytes() == color.bytes, "CMASK fast clear over a color target whose layout differs from its surface");
    std::vector<std::byte> texels(surface.Bytes());
    GuestMemory::Read(color.address, texels, surface.Alignment());
    const auto fill = [&](std::uint32_t tile) {
        const auto x0 = (tile % tilesX) * 8u;
        const auto y0 = (tile / tilesX) * 8u;
        for (auto y = y0; y < std::min(y0 + 8u, color.extent.height); ++y) {
            for (auto x = x0; x < std::min(x0 + 8u, color.extent.width); ++x) std::memcpy(texels.data() + surface.Offset(x, y), texel.data(), color.elementBytes);
        }
    };
    if (tiles != nullptr) {
        for (const auto tile : *tiles) fill(tile);
    } else {
        for (std::uint32_t tile = 0; tile < tilesX * tilesY; ++tile) fill(tile);
    }
    GuestMemory::Write(color.address, texels, surface.Alignment());
}

void recordCmaskClear(const Context& context, Recorder& recorder, const HostImport& import, const ColorTarget& color, const CmaskLayout& layout, const std::shared_ptr<StorageTexture>& resident, VkImageView view) {
    const auto address = color.cmaskAddress;
    const auto bytes = layout.Bytes();
    StorageTexture::FlushPending(address, bytes, nullptr, "fast-clear materialization");
    if (AnyShadowedOverlaps(address, bytes)) PublishShadow(address, bytes, PublishScope::Whole, PublishReason::Keys);
    recorder.FlushKeyStoresOverlapping(address, bytes);
    recorder.FlushStoresOverlapping(address, bytes);
    const auto commands = recorder.Commands(PassBreak::Metadata);
    if (resident != nullptr && !resident->Cached()) recorder.KeepBytes(resident.get(), static_cast<std::size_t>(resident->HeldBytes()));
    recorder.Keep(resident);
    context.detiler->DispatchCmaskClear(commands, import.buffer, HostImportOffset(import, address), bytes, view, color.extent.width, color.extent.height, color.elementBytes, color.clearWords, color.dccAddress == 0, color.cmaskSlice);
    recorder.NotePendingWrite(address, bytes);
    proveCmask(address, bytes, GuestMemory::MarkWritten(address, bytes));
}

bool gcnCmaskTileCleared(std::uint32_t code, bool oneFragment) {
    if (code == 0u) return true;
    if ((code >> 2u) == 3u) return false;
    if (!oneFragment && (code >> 2u) == 0u) return true;
    char text[128];
    std::snprintf(text, sizeof(text), "AGC graphics: CMASK code 0x%x of a %s GCN color target is not implemented", code, oneFragment ? "one-fragment" : "single-sample");
    throw std::runtime_error(text);
}

bool gcnCmaskTileOrdered(const ColorTarget& color, const GcnCmaskLayout& layout) {
    return (color.tileMode == ColorTileMode::GcnThin2D || color.tileMode == ColorTileMode::GcnDisplay2D) && !color.cmaskLinear && layout.Bytes() <= color.cmaskBytes;
}

std::uint64_t cmaskTileSet(const ColorTarget& color) {
    if (!ColorTileModeIsGcn(color.tileMode) || !gcnCmaskTileOrdered(color, GcnCmaskLayout(color.extent.width, color.extent.height))) return 0;
    return (std::uint64_t{color.extent.width} << 32u) | color.extent.height;
}

std::vector<std::uint32_t> gcnCmaskClearedTiles(const GcnCmaskLayout& layout, std::span<const std::byte> mask, bool oneFragment) {
    std::vector<std::uint32_t> cleared;
    for (std::uint32_t tileY = 0; tileY < layout.TilesY(); ++tileY) {
        for (std::uint32_t tileX = 0; tileX < layout.TilesX(); ++tileX) {
            const auto nibble = layout.Nibble(tileX, tileY);
            const auto code = (std::to_integer<std::uint32_t>(mask[nibble / 2u]) >> ((nibble % 2u) * 4u)) & 0xfu;
            if (gcnCmaskTileCleared(code, oneFragment)) cleared.push_back(tileY * layout.TilesX() + tileX);
        }
    }
    return cleared;
}

std::vector<std::byte> expandGcnCmaskTiles(const GcnCmaskLayout& layout, std::vector<std::byte> mask, const std::vector<std::uint32_t>& cleared) {
    for (const auto tile : cleared) {
        const auto nibble = layout.Nibble(tile % layout.TilesX(), tile / layout.TilesX());
        mask[nibble / 2u] |= static_cast<std::byte>(0xfu << ((nibble % 2u) * 4u));
    }
    return mask;
}

bool storeExpandedCmaskOnGpu(const Context& context, std::uint64_t address, std::span<const std::byte> mask, std::span<const std::byte> expanded) {
    if (address % 4u != 0 || expanded.size() % 4u != 0 || mask.size() != expanded.size()) return false;
    auto* recorder = Recorder::Active();
    if (recorder == nullptr || !GuestMemory::GpuMutex().HeldByThisThread() || !recorder->PendingWriteOverlaps(address, expanded.size()) || AnyShadowedOverlaps(address, expanded.size())) return false;
    std::vector<std::pair<std::size_t, std::size_t>> runs;
    bool open = false;
    for (std::size_t offset = 0; offset < expanded.size(); offset += 4u) {
        const auto word = expanded.subspan(offset, 4u);
        const bool same = std::equal(word.begin(), word.end(), mask.begin() + static_cast<std::ptrdiff_t>(offset));
        const bool ones = std::all_of(word.begin(), word.end(), [](std::byte value) { return value == std::byte{0xff}; });
        if (!ones) {
            if (!same) return false;
            open = false;
            continue;
        }
        if (same) continue;
        if (open) runs.back().second = offset + 4u;
        else runs.emplace_back(offset, offset + 4u);
        open = true;
    }
    if (runs.empty()) return true;
    const auto* import = HostImportFor(context, address, expanded.size());
    if (import == nullptr) return false;
    const VkDeviceSize first = HostImportOffset(*import, address);
    for (const auto& [begin, end] : runs) {
        recorder->QueueKeyStore(import->buffer, first + begin, first + end, nullptr, address + begin, address + end);
        recorder->NotePendingFill(address + begin, end - begin, 0xff);
        GuestMemory::MarkWritten(address + begin, end - begin);
    }
    return true;
}

bool materializeGcnCmaskClear(const Context& context, const ColorTarget& color, const std::shared_ptr<StorageTexture>& resident) {
    constexpr std::size_t cmaskAlignment = 128;
    const GcnCmaskLayout layout(color.extent.width, color.extent.height);
    const bool ordered = gcnCmaskTileOrdered(color, layout);
    const auto bytes = color.cmaskBytes;
    const auto tileSet = cmaskTileSet(color);
    if (cmaskProved(color.cmaskAddress, bytes, tileSet)) return false;
    const auto collected = GuestMemory::CollectWrites(color.cmaskAddress, bytes);
    const auto mask = readCmaskBytes(color.cmaskAddress, bytes, cmaskAlignment);
    const bool oneFragment = color.coverageSamples > color.samples;
    std::vector<std::uint32_t> cleared;
    std::size_t clearedTiles = 0;
    std::size_t tiles = mask.size() * 2u;
    if (ordered) {
        cleared = gcnCmaskClearedTiles(layout, mask, oneFragment);
        clearedTiles = cleared.size();
        tiles = static_cast<std::size_t>(layout.TilesX()) * layout.TilesY();
    } else {
        for (const auto entry : mask) {
            for (const auto shift : {0u, 4u}) {
                if (gcnCmaskTileCleared((std::to_integer<std::uint32_t>(entry) >> shift) & 0xfu, oneFragment)) ++clearedTiles;
            }
        }
    }
    if (clearedTiles == 0) {
        proveCmask(color.cmaskAddress, bytes, collected, tileSet);
        return false;
    }
    const auto texel = clearTexel(color, DccKeys::ClearRegister);
    const auto expanded = ordered ? expandGcnCmaskTiles(layout, mask, cleared) : std::vector<std::byte>(bytes, std::byte{0xff});
    if (clearedTiles != tiles) {
        Require(ordered, "a GCN CMASK that fast clears only some tiles of a color target that is not 2D tiled, through a linear CMASK (CB_COLOR_INFO CMASK_IS_LINEAR), or with a CMASK_SLICE smaller than addrlib's padded CMASK is not implemented");
        const ColorTargetLayout surface(color.extent.width, color.extent.height, color.tileMode, color.elementBytes, color.pipeBankXor);
        storeCmaskClearTexels(color, surface, layout.TilesX(), layout.TilesY(), &cleared, texel);
        if (resident != nullptr) resident->Refresh();
        GuestMemory::Write(color.cmaskAddress, expanded, cmaskAlignment);
        proveCmask(color.cmaskAddress, bytes, GuestMemory::CollectWrites(color.cmaskAddress, bytes), tileSet);
        return false;
    }
    const char* refusal = nullptr;
    const bool filled = color.mipCount == 1 && color.arrayLastSlice == 0 && resident != nullptr && clearToTexel(*resident, texel, color.elementBytes, refusal);
    if (!filled) {
        StorageTexture::FlushPending(color.address, color.bytes, nullptr, "fast-clear materialization");
        const ColorTargetLayout surface(color.extent.width, color.extent.height, color.tileMode, color.elementBytes);
        Require(surface.Bytes() == color.bytes && color.bytes % color.elementBytes == 0, "CMASK fast clear over a color target whose layout differs from its surface");
        std::vector<std::byte> texels(color.bytes);
        for (std::size_t offset = 0; offset < texels.size(); offset += color.elementBytes) std::memcpy(texels.data() + offset, texel.data(), color.elementBytes);
        GuestMemory::Write(color.address, texels, surface.Alignment());
        if (resident != nullptr) resident->Refresh();
    }
    if (!storeExpandedCmaskOnGpu(context, color.cmaskAddress, mask, expanded)) GuestMemory::Write(color.cmaskAddress, expanded, cmaskAlignment);
    proveCmask(color.cmaskAddress, bytes, GuestMemory::CollectWrites(color.cmaskAddress, bytes), tileSet);
    return filled;
}

bool materializeCmaskClearOf(const Context& context, const ColorTarget& color, const std::shared_ptr<StorageTexture>& resident) {
    if (color.cmaskAddress == 0) return false;
    if (ColorTileModeIsGcn(color.tileMode)) return materializeGcnCmaskClear(context, color, resident);
    if (context.detiler != nullptr) requireCmaskCodes(context.detiler->CmaskErrors());
    const CmaskLayout layout(color.extent.width, color.extent.height);
    const auto bytes = layout.Bytes();
    Require(color.cmaskBytes == bytes, "CMASK size differs from the color target's CMASK layout");
    if (cmaskProved(color.cmaskAddress, bytes)) return false;
    if (color.coverageSamples > color.samples) {
        std::vector<std::uint32_t> codes;
        static_cast<void>(readCmask(color, layout, codes));
    }
    auto* recorder = Recorder::Active();
    if (color.dccAddress == 0 && resident != nullptr && context.detiler != nullptr && recorder != nullptr && GuestMemory::GpuMutex().HeldByThisThread()) {
        const auto* import = HostImportFor(context, color.cmaskAddress, bytes);
        const auto view = import != nullptr ? resident->ElementView() : VK_NULL_HANDLE;
        if (view != VK_NULL_HANDLE) {
            recordCmaskClear(context, *recorder, *import, color, layout, resident, view);
            return true;
        }
    }
    const auto collected = GuestMemory::CollectWrites(color.cmaskAddress, bytes);
    std::vector<std::uint32_t> cleared;
    const auto state = readCmask(color, layout, cleared);
    if (state == CmaskState::Expanded) {
        proveCmask(color.cmaskAddress, bytes, collected);
        return false;
    }
    if (color.dccAddress != 0) {
        const auto keys = CurrentDccKeys(color.dccAddress, color.bytes, colorKeyCount(color, color.bytes));
        if (IsDccClear(keys) && std::memcmp(clearTexel(color, keys).data(), clearTexel(color, DccKeys::ClearRegister).data(), color.elementBytes) == 0) {
            const std::vector<std::byte> expanded(bytes, std::byte{0xff});
            GuestMemory::Write(color.cmaskAddress, expanded, CmaskLayout::Alignment);
            proveCmask(color.cmaskAddress, bytes, GuestMemory::CollectWrites(color.cmaskAddress, bytes));
            return false;
        }
        const auto tiles = static_cast<std::size_t>(layout.TilesX()) * layout.TilesY();
        char text[384];
        std::snprintf(text, sizeof(text), "AGC graphics: CMASK fast clear of the DCC color target 0x%llx (%ux%u, %u-byte elements, tile mode %u, %u samples, %zu of %zu tiles cleared, DCC keys %s, clear words 0x%08x 0x%08x), whose clear belongs in its DCC keys", static_cast<unsigned long long>(color.address), color.extent.width, color.extent.height, color.elementBytes, static_cast<unsigned>(color.tileMode), color.coverageSamples, state == CmaskState::Cleared ? tiles : cleared.size(), tiles, DccKeysName(keys), color.clearWords[0], color.clearWords[1]);
        throw std::runtime_error(text);
    }
    const auto texel = clearTexel(color, DccKeys::ClearRegister);
    const char* refusal = nullptr;
    const bool filled = state == CmaskState::Cleared && color.mipCount == 1 && color.arrayLastSlice == 0 && resident != nullptr && clearToTexel(*resident, texel, color.elementBytes, refusal);
    if (!filled) {
        const ColorTargetLayout surface(color.extent.width, color.extent.height, color.tileMode, color.elementBytes, color.pipeBankXor);
        storeCmaskClearTexels(color, surface, layout.TilesX(), layout.TilesY(), state == CmaskState::Cleared ? nullptr : &cleared, texel);
        if (resident != nullptr) resident->Refresh();
    }
    const std::vector<std::byte> expanded(bytes, std::byte{0xff});
    GuestMemory::Write(color.cmaskAddress, expanded, CmaskLayout::Alignment);
    proveCmask(color.cmaskAddress, bytes, GuestMemory::CollectWrites(color.cmaskAddress, bytes));
    return filled;
}

std::uint64_t colorViewBytes(const ColorTarget& color, std::uint64_t layerBytes) {
    if (color.arrayLastSlice == 0 || color.layers <= 1u) return layerBytes;
    const auto sliceBytes = ColorTileModeIsGcn(color.tileMode) ? static_cast<std::uint64_t>(color.bytes) : static_cast<std::uint64_t>(ComputeSurfaceSize(ComputeElementMipLayout(ColorTextureTileMode(color.tileMode), color.elementBytes, color.surfaceExtent.width, color.surfaceExtent.height, color.mipCount), 1));
    return sliceBytes * (color.layers - 1u) + layerBytes;
}

bool materializeCmaskClear(const Context& context, const ColorTarget& color, const std::shared_ptr<StorageTexture>& resident) {
    if (color.cmaskAddress == 0 || color.arrayLastSlice == 0 || color.samples > 1) return materializeCmaskClearOf(context, color, resident);
    const bool gcn = ColorTileModeIsGcn(color.tileMode);
    const auto tileMode = ColorTextureTileMode(color.tileMode);
    const auto cmaskSliceBytes = gcn ? color.cmaskBytes : color.cmaskSliceBytes;
    const auto sliceBytes = gcn ? color.bytes : ComputeSurfaceSize(ComputeElementMipLayout(tileMode, color.elementBytes, color.surfaceExtent.width, color.surfaceExtent.height, color.mipCount), 1);
    GuestMemory::CheckRange(reinterpret_cast<const void*>(color.address), sliceBytes * (color.layers - 1u) + color.bytes, 1, true);
    bool filled = false;
    for (std::uint32_t layer = 0; layer < color.layers; ++layer) {
        auto one = color;
        one.layers = 1;
        one.address += layer * sliceBytes;
        one.arraySlice += layer;
        if (ColorTileModeIsXor(color.tileMode)) one.pipeBankXor ^= ColorSliceXor(color, color.arraySlice + layer);
        if (IsGcnMacroTiled(tileMode)) one.pipeBankXor = GcnLayerBankXor(GcnTiling(tileMode, color.elementBytes), color.arraySlice + layer, color.gcnBaseSwizzle);
        one.cmaskAddress += layer * cmaskSliceBytes;
        if (color.dccAddress != 0) one.dccAddress += layer * (color.dccPipeAligned ? DccKeyCount(ColorTextureTileMode(color.tileMode), color.elementBytes, color.surfaceExtent.width, color.surfaceExtent.height, sliceBytes) : DccKeyBytes(sliceBytes));
        one.cmaskSlice = color.cmaskSlice + layer;
        filled = materializeCmaskClearOf(context, one, resident) || filled;
    }
    return filled;
}

void imageBarrier(const Context& context, VkCommandBuffer commands, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout, VkPipelineStageFlags sourceStage, VkPipelineStageFlags destinationStage, VkAccessFlags sourceAccess, VkAccessFlags destinationAccess, VkImageSubresourceRange subresources = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}) {
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcAccessMask = sourceAccess;
    barrier.dstAccessMask = destinationAccess;
    barrier.oldLayout = oldLayout;
    barrier.newLayout = newLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = subresources;
    context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier")(commands, sourceStage, destinationStage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

void memoryBarrier(const Context& context, VkCommandBuffer commands, VkPipelineStageFlags sourceStage, VkPipelineStageFlags destinationStage, VkAccessFlags sourceAccess, VkAccessFlags destinationAccess) {
    const VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, sourceAccess, destinationAccess};
    context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier")(commands, sourceStage, destinationStage, 0, 1, &barrier, 0, nullptr, 0, nullptr);
}

// The color surface as one untailed SW_64KB_R_X mip for the GPU detiler, with tightly packed linear rows.
TileMipLayout ColorTargetMip(const ColorTarget& color, const ColorTargetLayout& layout) {
    TileMipLayout mip{};
    mip.width = color.extent.width;
    mip.height = color.extent.height;
    mip.blocksPerRow = layout.BlocksPerRow();
    mip.pitchBytes = color.extent.width * color.elementBytes;
    mip.tiledSize = layout.Bytes();
    mip.linearSize = layout.LinearBytes();
    return mip;
}

// APS5_PROFILE_DRAW: per-draw phase timers in microseconds (a recorded draw's phases are far below
// the millisecond the old print rounded to), totalled over 10 s in the [draws] line.
enum DrawPhase : std::size_t { PhaseValidate, PhaseVertex, PhaseSetup, PhaseReadTarget, PhasePrepare, PhaseLookup, PhaseResources, PhasePipeline, PhaseRecord, PhaseKeep, PhaseSync, PhaseWriteBack, PhaseDescribe, PhaseCount };
constexpr std::array<const char*, PhaseCount> DrawPhaseNames{"validate", "vertex", "setup", "readTarget", "prepare", "lookup", "resources", "pipeline", "record", "keep", "sync", "writeBack", "describe"};

// Why a draw did not go into the recorder without a wait (counted in the [draws] line): its targets
// are not all resident, no recorder is active, a switch (APS5_SYNC_DRAWS, APS5_DUMP_TARGETS,
// APS5_SYNC_COMPLETION_DRAWS) forced it, or its completion work writes copied guest buffers or
// releases an address-based build's lease, which the CPU must not outrun (see `recorded` in Draw).
enum SyncReason : std::size_t { SyncNone, SyncNotResident, SyncNoRecorder, SyncDisabled, SyncCopiedWrites, SyncLease, SyncCount };
constexpr std::array<const char*, SyncCount> SyncReasonNames{"none", "non-resident target", "no recorder", "disabled", "copied writes", "lease"};
constexpr std::size_t IndirectPathCount = static_cast<std::size_t>(IndirectDrawPath::Count);
constexpr std::array<const char*, IndirectPathCount> IndirectDrawPathNames{"gpu-side", "patched SGPR not folded", "fetch offset unknown", "non-vertex path", "GE_INDX_OFFSET", "draw index", "start index", "vertex range too large", "feature gap", "pending image results", "pending label or copied write", "not imported", "disabled", "index range not fully readable", "index limit unknown", "records settled", "triangle strip through barycentric patches", "stencil replay", "quad list"};

// What became of one draw, for the totals.
struct DrawOutcome {
    // In the recorder; `waited` when the recorder was synced right after (copied writes or a lease).
    bool recorded = false;
    bool waited = false;
    bool completion = false;
    // A recorded draw began a render pass of its own, or continued the previous draw's.
    bool passBegun = false;
    bool passContinued = false;
    PassBreak passBreak = PassBreak::Continued;
    bool keyStoresFlushed = false;
    bool storesFlushed = false;
    bool addressDraw = false;
    SyncReason reason = SyncNone;
    // Shader validation memo (see CachedFragmentOutputs).
    bool validateMemoized = false;
    bool validateHit = false;
    // A build that acquired the allocation registry lease (BDA), whose cost sits outside the
    // build's own sub-phases.
    bool addressBased = false;
    // Resident target lookups, and those that took a millisecond or more. Whether a slow one
    // re-uploaded the image or just walked its pages under contention is not visible from here
    // (StorageTexture::Version advances on every MarkDirty as well as on an upload, and Generation
    // is stamped afresh by every write-watch walk): the [texture] line's "reused" and "direct
    // uploads" counters and APS5_TRACE_UPLOAD name the actual uploads.
    std::uint64_t targetLookups = 0;
    std::uint64_t slowLookups = 0;
    double slowLookupUs = 0;
    // The lookups by whether the draw's scissor covers the whole target (an area-scoped proof
    // would change nothing for those), the pages their write-watch collects walked and their time.
    std::uint64_t fullScissorLookups = 0;
    std::uint64_t partialLookups = 0;
    std::uint64_t pagesWalked = 0;
    double lookupUs = 0;
    // How the draw's resources came about (DrawKind), for the per-kind averages.
    std::size_t kind = 0;
    // The flush hook's fence waits made inside this draw (index and vertex reads, the target
    // lookups' flushes, the build's texture lookups): nested in the draw's GpuMutex hold, so they
    // are the part of the hold that is waiting rather than working. The draw's own syncs (a
    // recorded-then-waited draw's recorder Sync, a synchronous draw's SubmitAndWait) are kept apart
    // in ownSyncUs: those wait by design and would otherwise count as nested hook waits.
    double hookWaitUs = 0;
    double ownSyncUs = 0;
};

// The resources of a draw: a recipe hit (reserved for the draw recipe step), a resource-cache
// template hit, a build, or an address-based (BDA) build.
enum DrawKind : std::size_t { KindRecipeHit, KindTemplateHit, KindBuild, KindBda, KindCount };
constexpr std::array<const char*, KindCount> DrawKindNames{"recipe hit", "template hit", "build", "BDA"};

struct DrawProfile {
    AgcDriver::Mutex mutex;
    std::array<double, KindCount> kindUs{};
    std::array<std::uint64_t, KindCount> kindCounts{};
    std::uint64_t fullScissorLookups = 0;
    std::uint64_t partialLookups = 0;
    std::uint64_t pagesWalked = 0;
    double lookupUs = 0;
    std::array<double, PhaseCount> totalsUs{};
    std::array<double, PhaseCount> cumulativeUs{};
    std::uint64_t cumulativeDraws = 0;
    // The longest single draw's time per phase, and the longest draw: the [lock] line's 'draw'
    // hold max (tens of ms against an average well under a millisecond) needs a phase name.
    std::array<double, PhaseCount> maxUs{};
    double maxDrawUs = 0;
    double hookWaitUs = 0;
    double maxHookWaitUs = 0;
    double ownSyncUs = 0;
    // The resources build's sub-phases (ShaderResources::Timing) of draws only; dispatches report
    // theirs in the [resources] line. `other` is the rest of the build (prepareAddressBindings:
    // the registry lease and snapshots of an address-based build, the BDA table, the layout
    // lookup), and how much of it address-based builds account for.
    double bindingsUs = 0;
    double uploadUs = 0;
    double descriptorsUs = 0;
    double otherUs = 0;
    double addressOtherUs = 0;
    std::uint64_t addressBuilds = 0;
    std::uint64_t draws = 0;
    std::uint64_t recorded = 0;
    std::uint64_t waited = 0;
    // Recorded draws whose write-back (BDA fault check) runs as a completion action instead of
    // making the draw synchronous (see APS5_SYNC_COMPLETION_DRAWS).
    std::uint64_t completion = 0;
    // Render passes recorded draws began, and draws that continued the previous draw's pass.
    std::uint64_t passesBegun = 0;
    std::uint64_t passesContinued = 0;
    std::array<DrawPassCounts, 2> passTotals{};
    std::array<std::uint64_t, PassBreakCount> passBreaks{};
    std::array<std::uint64_t, PassBreakCount> reportedPassBreaks{};
    std::array<std::uint64_t, SyncCount> reasons{};
    // The CPU inside Graphics::Draw, split by outcome: a synchronous draw costs ten times a recorded
    // one, so one average would only show the synchronous population.
    double recordedUs = 0;
    double waitedUs = 0;
    double synchronousUs = 0;
    std::uint64_t targetLookups = 0;
    std::uint64_t slowLookups = 0;
    double slowLookupUs = 0;
    // Resource cache outcomes: hits, misses (built and inserted when reusable), entries that failed
    // Revalidate, and draws that could not use the cache (synchronous, no variant id, or disabled).
    // Which key words the misses differ in is the cache's own "[rescache] miss churn" line
    // (ResourceCache::noteMiss compares each miss with the last key of the same variants).
    std::uint64_t cacheHits = 0;
    std::uint64_t cacheMisses = 0;
    std::uint64_t cacheInvalidated = 0;
    std::uint64_t uncacheable = 0;
    // Shader validation memo (see CachedFragmentOutputs).
    std::uint64_t validateHits = 0;
    std::uint64_t validateMisses = 0;
    // Draw recipe outcomes (DrawWithRecipe): hits, and misses by DrawRecipeMiss.
    std::uint64_t recipeHits = 0;
    std::array<std::uint64_t, static_cast<std::size_t>(DrawRecipeMiss::Count)> recipeMisses{};
    std::array<std::uint64_t, DrawRecipeSkipCount> recipeSkips{};
    std::array<std::uint64_t, DrawRecipeSkipCount> reportedRecipeSkips{};
    // Indirect draws by path (IndirectDrawPath), the GPU-side ones whose records were rewritten
    // with a constant, and the time of the CPU record reads (their syncs).
    std::array<std::uint64_t, IndirectPathCount> indirect{};
    std::array<std::uint64_t, IndirectPathCount> indirectTotals{};
    std::uint64_t indirectRewritten = 0;
    std::uint64_t indirectEmpty = 0;
    double indirectReadUs = 0;
    // Draw packets that drew nothing, by DrawSkip, and their time.
    std::array<std::uint64_t, static_cast<std::size_t>(DrawSkip::Count)> skips{};
    std::array<double, static_cast<std::size_t>(DrawSkip::Count)> skipUs{};
    AddressDrawReuseCounts addressSeen{};
    std::uint64_t rebasesSeen = 0;
    std::chrono::steady_clock::time_point lastReport = std::chrono::steady_clock::now();
};
constexpr std::array<const char*, static_cast<std::size_t>(DrawSkip::Count)> DrawSkipNames{"nothing to draw", "prechecked", "thrown"};
constexpr std::array<const char*, static_cast<std::size_t>(AddressDrawReuse::Count)> AddressDrawReuseNames{"reused", "built", "not read-only", "not space-only", "snapshot outside the space (copied)", "partial overlap", "snapshot changed", "moved GuestBuffers element", "space or epoch change", "in use", "revalidation"};

std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(AddressDrawReuse::Count)>& addressDrawReuses() {
    static std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(AddressDrawReuse::Count)> counts{};
    return counts;
}

void countAddressDrawReuse(AddressDrawReuse outcome) {
    addressDrawReuses()[static_cast<std::size_t>(outcome)].fetch_add(1, std::memory_order_relaxed);
}

std::atomic<std::uint64_t>& addressDrawReuseVerifications() {
    static std::atomic<std::uint64_t> verifications{0};
    return verifications;
}

std::atomic<std::uint64_t>& addressDrawRebases() {
    static std::atomic<std::uint64_t> rebases{0};
    return rebases;
}

bool rebaseSpace(ShaderResources& resources) {
    static const bool disabled = std::getenv("APS5_NO_SPACE_REBASE") != nullptr;
    if (disabled || !resources.RebaseSpace()) return false;
    addressDrawRebases().fetch_add(1, std::memory_order_relaxed);
    return true;
}

void completeSnapshotWrites(std::span<const GuestMemorySnapshot> snapshots) {
    auto* recorder = Recorder::Active();
    if (recorder == nullptr || Recorder::InCompletion()) return;
    for (const auto& snapshot : snapshots) {
        if (snapshot.bytes.empty() || !recorder->PendingWriteOverlaps(snapshot.address, snapshot.bytes.size())) continue;
        Recorder::CountSync(4);
        recorder->SyncThrough(snapshot.address, snapshot.bytes.size());
    }
}

DrawProfile& Profile() {
    static DrawProfile profile;
    return profile;
}

void reportInputMirrors() {
    if (!Recorder::KeepInputMirrors()) return;
    static Recorder::InputMirrorCounts seen{};
    const auto now = Recorder::InputMirrorTotals();
    const auto delta = [](std::uint64_t current, std::uint64_t previous) { return static_cast<unsigned long long>(current - previous); };
    char line[512];
    int n = std::snprintf(line, sizeof(line), "[draw] input mirrors (10 s): made %llu (%.1f MiB), refused %llu, refreshed %llu in %llu spans (%.1f MiB), unchanged after a store %llu; dropped:", delta(now.made, seen.made), static_cast<double>(now.madeBytes - seen.madeBytes) / 1048576.0, delta(now.refused, seen.refused), delta(now.refreshed, seen.refreshed), delta(now.refreshedSpans, seen.refreshedSpans), static_cast<double>(now.refreshedBytes - seen.refreshedBytes) / 1048576.0, delta(now.unchangedRefreshes, seen.unchangedRefreshes));
    for (std::size_t i = 0; i < now.drops.size() && n > 0 && static_cast<std::size_t>(n) < sizeof(line); ++i) {
        n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), "%s %s %llu", i == 0 ? "" : ",", Recorder::MirrorDropName(static_cast<Recorder::MirrorDrop>(i)), delta(now.drops[i], seen.drops[i]));
    }
    AgcDriver::ProfilePrint_nid_no_patch("%s\n", line);
    seen = now;
}

// Adds one draw's phases to the totals and prints the [draws] and [rescache] lines every 10 s.
void reportDraw(const std::array<double, PhaseCount>& us, const ShaderResources::BuildTiming* built, const DrawOutcome& outcome) {
    auto& profile = Profile();
    std::lock_guard lock(profile.mutex);
    double drawUs = 0;
    for (std::size_t i = 0; i < PhaseCount; ++i) {
        profile.totalsUs[i] += us[i];
        profile.cumulativeUs[i] += us[i];
        profile.maxUs[i] = std::max(profile.maxUs[i], us[i]);
        drawUs += us[i];
    }
    profile.maxDrawUs = std::max(profile.maxDrawUs, drawUs);
    profile.hookWaitUs += outcome.hookWaitUs;
    profile.maxHookWaitUs = std::max(profile.maxHookWaitUs, outcome.hookWaitUs);
    profile.ownSyncUs += outcome.ownSyncUs;
    if (built != nullptr) {
        profile.bindingsUs += built->bindingsMs * 1000.0;
        profile.uploadUs += built->uploadMs * 1000.0;
        profile.descriptorsUs += built->descriptorsMs * 1000.0;
        const auto other = std::max(0.0, us[PhaseResources] - (built->bindingsMs + built->uploadMs + built->descriptorsMs) * 1000.0);
        profile.otherUs += other;
        if (outcome.addressBased) {
            profile.addressOtherUs += other;
            ++profile.addressBuilds;
        }
    }
    ++profile.draws;
    ++profile.cumulativeDraws;
    if (outcome.recorded) ++(outcome.waited ? profile.waited : profile.recorded);
    if (outcome.completion) ++profile.completion;
    if (outcome.passBegun) ++profile.passesBegun;
    if (outcome.passBegun) ++profile.passBreaks[static_cast<std::size_t>(outcome.passBreak)];
    if (outcome.passContinued) ++profile.passesContinued;
    if (outcome.recorded) {
        auto& totals = profile.passTotals[outcome.addressDraw ? 1 : 0];
        ++totals.draws;
        if (outcome.passBegun) ++totals.passesBegun;
        if (outcome.passContinued) ++totals.passesContinued;
        if (outcome.keyStoresFlushed) ++totals.keyStoreFlushes;
        if (outcome.storesFlushed) ++totals.storeFlushes;
    }
    ++profile.reasons[outcome.reason];
    (outcome.recorded ? (outcome.waited ? profile.waitedUs : profile.recordedUs) : profile.synchronousUs) += drawUs;
    profile.targetLookups += outcome.targetLookups;
    profile.slowLookups += outcome.slowLookups;
    profile.slowLookupUs += outcome.slowLookupUs;
    profile.fullScissorLookups += outcome.fullScissorLookups;
    profile.partialLookups += outcome.partialLookups;
    profile.pagesWalked += outcome.pagesWalked;
    profile.lookupUs += outcome.lookupUs;
    if (outcome.kind < KindCount) {
        ++profile.kindCounts[outcome.kind];
        profile.kindUs[outcome.kind] += drawUs;
    }
    if (outcome.validateMemoized) ++(outcome.validateHit ? profile.validateHits : profile.validateMisses);
    const auto now = std::chrono::steady_clock::now();
    if (now - profile.lastReport < std::chrono::seconds(10)) return;
    profile.lastReport = now;
    const auto synchronous = profile.draws - profile.recorded - profile.waited;
    const auto average = [](double total, std::uint64_t count) { return count != 0 ? total / static_cast<double>(count) : 0.0; };
    char line[2048];
    int n = std::snprintf(line, sizeof(line), "[draws] %llu draws over 10 s (%llu recorded avg %.0f us, of them %llu with completion; %llu recorded then waited avg %.0f us; %llu synchronous avg %.0f us; render passes %llu begun", static_cast<unsigned long long>(profile.draws), static_cast<unsigned long long>(profile.recorded), average(profile.recordedUs, profile.recorded), static_cast<unsigned long long>(profile.completion), static_cast<unsigned long long>(profile.waited), average(profile.waitedUs, profile.waited), static_cast<unsigned long long>(synchronous), average(profile.synchronousUs, synchronous), static_cast<unsigned long long>(profile.passesBegun));
    const auto room = [&] { return n > 0 && static_cast<std::size_t>(n) < sizeof(line); };
    bool listed = false;
    for (std::size_t i = 1; i < PassBreakCount && room(); ++i) {
        const auto count = profile.passBreaks[i] - profile.reportedPassBreaks[i];
        if (count == 0) continue;
        n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), "%s%s %llu", listed ? ", " : " (", PassBreakNames[i], static_cast<unsigned long long>(count));
        listed = true;
    }
    if (room()) n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), "%s, %llu draws continued one; waited or synchronous because:", listed ? ")" : "", static_cast<unsigned long long>(profile.passesContinued));
    for (std::size_t i = SyncNone + 1; i < SyncCount && room(); ++i) {
        if (profile.reasons[i] != 0) n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), " %s %llu", SyncReasonNames[i], static_cast<unsigned long long>(profile.reasons[i]));
    }
    if (room()) n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), "):");
    for (std::size_t i = 0; i < PhaseCount && room(); ++i) {
        if (profile.totalsUs[i] <= 0) continue;
        n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), " %s=%.1fms", DrawPhaseNames[i], profile.totalsUs[i] / 1000.0);
        if (i == PhaseResources && room()) n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), " (bindings %.1f, upload %.1f, descriptors %.1f, other %.1f of which %.1f in %llu address-based builds)", profile.bindingsUs / 1000.0, profile.uploadUs / 1000.0, profile.descriptorsUs / 1000.0, profile.otherUs / 1000.0, profile.addressOtherUs / 1000.0, static_cast<unsigned long long>(profile.addressBuilds));
        if (i == PhaseReadTarget && room()) n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), " (%llu resident lookups, %llu of them >= 1 ms = %.1f; target lookups: full-scissor %llu / partial %llu / pages walked %llu / %.0f us)", static_cast<unsigned long long>(profile.targetLookups), static_cast<unsigned long long>(profile.slowLookups), profile.slowLookupUs / 1000.0, static_cast<unsigned long long>(profile.fullScissorLookups), static_cast<unsigned long long>(profile.partialLookups), static_cast<unsigned long long>(profile.pagesWalked), profile.lookupUs);
    }
    if (room()) n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), "; per kind (avg us, count):");
    for (std::size_t kind = 0; kind < KindCount && room(); ++kind) {
        n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), " %s %.0f (%llu)", DrawKindNames[kind], average(profile.kindUs[kind], profile.kindCounts[kind]), static_cast<unsigned long long>(profile.kindCounts[kind]));
    }
    // The longest draw and the longest single phase of any draw (which phase a long 'draw' hold
    // was), plus the hook waits nested inside the draws.
    if (room()) n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), "; longest draw %.1f ms, longest phase of any draw:", profile.maxDrawUs / 1000.0);
    for (std::size_t i = 0; i < PhaseCount && room(); ++i) {
        if (profile.maxUs[i] < 500.0) continue;
        n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), " %s %.1f", DrawPhaseNames[i], profile.maxUs[i] / 1000.0);
    }
    if (room()) n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), "; hook waits inside draws %.1f ms (max %.1f; the draws' own syncs, %.1f ms, not counted)", profile.hookWaitUs / 1000.0, profile.maxHookWaitUs / 1000.0, profile.ownSyncUs / 1000.0);
    std::uint64_t indirectCpu = 0;
    for (std::size_t i = 1; i < IndirectPathCount; ++i) indirectCpu += profile.indirect[i];
    if ((profile.indirect[0] != 0 || indirectCpu != 0 || profile.indirectEmpty != 0) && room()) {
        n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), "; indirect: gpu-side %llu (%llu rewritten), cpu-side %llu (", static_cast<unsigned long long>(profile.indirect[0]), static_cast<unsigned long long>(profile.indirectRewritten), static_cast<unsigned long long>(indirectCpu));
        for (std::size_t i = 1; i < IndirectPathCount && room(); ++i) {
            if (profile.indirect[i] != 0) n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), " %s %llu", IndirectDrawPathNames[i], static_cast<unsigned long long>(profile.indirect[i]));
        }
        if (room()) n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), "), empty skipped before their stages %llu, argument reads %.1f ms", static_cast<unsigned long long>(profile.indirectEmpty), profile.indirectReadUs / 1000.0);
    }
    if (room()) n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), "; skipped packets:");
    for (std::size_t i = 0; i < profile.skips.size() && room(); ++i) {
        n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), " %s %llu in %.1f ms", DrawSkipNames[i], static_cast<unsigned long long>(profile.skips[i]), profile.skipUs[i] / 1000.0);
    }
    if (room()) n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), "; recipe hits %llu, misses by reason:", static_cast<unsigned long long>(profile.recipeHits));
    for (std::size_t i = 1; i < profile.recipeMisses.size() && room(); ++i) {
        n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), " %s %llu", DrawRecipeMissName(static_cast<DrawRecipeMiss>(i)), static_cast<unsigned long long>(profile.recipeMisses[i]));
    }
    if (room()) n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), "; recipes built %llu, not built because:", static_cast<unsigned long long>(profile.recipeSkips[0] - profile.reportedRecipeSkips[0]));
    for (std::size_t i = 1; i < DrawRecipeSkipCount && room(); ++i) {
        const auto count = profile.recipeSkips[i] - profile.reportedRecipeSkips[i];
        if (count != 0) n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), " %s %llu", DrawRecipeSkipName(static_cast<DrawRecipeSkip>(i)), static_cast<unsigned long long>(count));
    }
    AgcDriver::ProfilePrint_nid_no_patch("%s\n", line);
    AgcDriver::ProfilePrint_nid_no_patch("[rescache] draws: %llu hits, %llu misses, %llu invalidated, %llu uncacheable; validation memo %llu hits / %llu misses (which key words the misses differ in: the miss churn line)\n", static_cast<unsigned long long>(profile.cacheHits), static_cast<unsigned long long>(profile.cacheMisses), static_cast<unsigned long long>(profile.cacheInvalidated), static_cast<unsigned long long>(profile.uncacheable), static_cast<unsigned long long>(profile.validateHits), static_cast<unsigned long long>(profile.validateMisses));
    const auto address = AddressDrawReuseCounters();
    if (address != profile.addressSeen) {
        char reuse[512];
        const auto seen = [&](AddressDrawReuse outcome) { return static_cast<unsigned long long>(address[static_cast<std::size_t>(outcome)] - profile.addressSeen[static_cast<std::size_t>(outcome)]); };
        const auto rebases = AddressDrawRebases();
        int at = std::snprintf(reuse, sizeof(reuse), "[rescache] address-based draws (10 s): reused %llu (rebased onto a new address space %llu), built %llu; refused:", seen(AddressDrawReuse::Reused), static_cast<unsigned long long>(rebases - profile.rebasesSeen), seen(AddressDrawReuse::Built));
        profile.rebasesSeen = rebases;
        for (auto outcome = static_cast<std::size_t>(AddressDrawReuse::NotReadOnly); outcome < address.size() && at > 0 && static_cast<std::size_t>(at) < sizeof(reuse); ++outcome) {
            at += std::snprintf(reuse + at, sizeof(reuse) - static_cast<std::size_t>(at), "%s %s %llu", outcome == static_cast<std::size_t>(AddressDrawReuse::NotReadOnly) ? "" : ",", AddressDrawReuseNames[outcome], seen(static_cast<AddressDrawReuse>(outcome)));
        }
        AgcDriver::ProfilePrint_nid_no_patch("%s\n", reuse);
        profile.addressSeen = address;
    }
    reportInputMirrors();
    profile.totalsUs.fill(0);
    profile.maxUs.fill(0);
    profile.maxDrawUs = profile.hookWaitUs = profile.maxHookWaitUs = profile.ownSyncUs = 0;
    profile.bindingsUs = profile.uploadUs = profile.descriptorsUs = profile.otherUs = profile.addressOtherUs = 0;
    profile.addressBuilds = 0;
    profile.draws = profile.recorded = profile.waited = profile.completion = 0;
    profile.passesBegun = profile.passesContinued = 0;
    profile.reportedPassBreaks = profile.passBreaks;
    profile.reasons.fill(0);
    profile.recordedUs = profile.waitedUs = profile.synchronousUs = 0;
    profile.targetLookups = profile.slowLookups = 0;
    profile.slowLookupUs = 0;
    profile.fullScissorLookups = profile.partialLookups = profile.pagesWalked = 0;
    profile.lookupUs = 0;
    profile.kindUs.fill(0);
    profile.kindCounts.fill(0);
    profile.cacheHits = profile.cacheMisses = profile.cacheInvalidated = profile.uncacheable = 0;
    profile.validateHits = profile.validateMisses = 0;
    profile.recipeHits = 0;
    profile.recipeMisses.fill(0);
    profile.reportedRecipeSkips = profile.recipeSkips;
    profile.indirect.fill(0);
    profile.indirectRewritten = 0;
    profile.indirectReadUs = 0;
    profile.skips.fill(0);
    profile.skipUs.fill(0);
}

void countCache(std::uint64_t DrawProfile::*counter) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile) return;
    auto& stats = Profile();
    std::lock_guard lock(stats.mutex);
    ++(stats.*counter);
}

}

// ValidateShaders decodes every SPIR-V instruction of every stage on every draw. Its outcome depends
// only on the stages' compiled variants (a variant id names identical SPIR-V and binding layout),
// their push constant placement and vertex attribute shapes, and the state fields it checks, so the
// fragment output set is remembered by exactly those. Nothing here is keyed by pointer: the results
// a draw hands in live in a per-draw vector. A stage without a variant id is validated as before,
// except the rect-list control and evaluation stages, which are generated from the vertex and
// fragment results the key already names (the pipeline key treats them the same way). `memoized`
// says whether the memo applied, `hit` whether it answered. APS5_NO_VALIDATE_CACHE=1 validates
// every draw.
bool ValidationKey(const Context& context, std::span<const CompiledShader> shaders, const State& state, std::vector<std::uint64_t>& key) {
    using Stage = ShaderRecompiler::ShaderStage;
    static const bool disabled = std::getenv("APS5_NO_VALIDATE_CACHE") != nullptr;
    const auto add = [&](auto value) { key.push_back(static_cast<std::uint64_t>(value)); };
    bool keyed = !disabled;
    if (keyed) {
        key.reserve(40 + shaders.size() * 12);
        add(shaders.size());
        const bool patches = BarycentricPatches(state, shaders);
        add(patches ? static_cast<std::uint64_t>(state.provokingVertexMode) + 1u : 0u);
        for (const auto& shader : shaders) {
            Require(shader.program != nullptr, "missing compiled shader");
            const auto& program = *shader.program;
            const bool generated = ((state.rectList || patches) && (shader.stage == Stage::TessellationControl || shader.stage == Stage::TessellationEvaluation)) || shader.stage == Stage::Geometry;
            if (!generated && program.PipelineVariantId() == 0) {
                keyed = false;
                break;
            }
            add(shader.stage);
            add(generated ? std::uint64_t{0} : program.PipelineVariantId());
            add(KeyedPushOffset(shader));
            add(program.pushConstants.size());
            add(program.bdaAbiVersion);
            add(program.vertexAttributes.size());
            for (const auto& attribute : program.vertexAttributes) {
                add(attribute.location);
                add(attribute.components);
                add(attribute.fetchIndex);
                add(attribute.formatComponents);
                // The data format bits of the V# decide the attribute's signature.
                add((attribute.resource.fields[3] >> 12u) & 0x7fu);
            }
        }
    }
    if (keyed) {
        add(state.stages.path);
        add(state.rectList);
        add(state.topology);
        add(state.cullMode);
        add(state.polygonMode);
        add(state.lineWidth);
        add(state.blends.size());
        add(context.subgroup.subgroupSize);
        add(context.subgroup.supportedStages);
        add(context.subgroup.supportedOperations);
        add(context.fragmentShaderBarycentric);
        add(context.shaderClipDistance);
        add(context.shaderCullDistance);
        add(context.viewportIndexLayer);
        add(context.shaderTerminateInvocation);
        add(state.paClVsOutCntl);
        add(state.stereoViewport);
        add(state.vertexPoints);
        add(state.stages.mesh.has_value());
        if (state.stages.mesh) {
            const auto& mesh = *state.stages.mesh;
            add(mesh.inputPrimitive);
            add(mesh.primitivesPerGroup);
            add(mesh.verticesPerGroup);
            add(mesh.maxVertices);
            add(mesh.maxPrimitives);
            add(mesh.threadsPerGroup);
            add(mesh.ldsSizeDwords);
            add(mesh.provokingVertex);
            add(mesh.outputPrimitiveSize);
            add(mesh.verticesPerPrimitive);
        }
        add(state.stages.tessellation.has_value());
        if (state.stages.tessellation) {
            const auto& tessellation = *state.stages.tessellation;
            add(tessellation.inputControlPoints);
            add(tessellation.outputControlPoints);
            add(tessellation.domain);
            add(tessellation.partitioning);
            add(tessellation.outputTopology);
            add(tessellation.patchesPerGroup);
            add(tessellation.primitiveGroupSize);
            add(tessellation.breakAtInstance ? 1u : 0u);
        }
    }
    return keyed;
}

namespace {

AgcDriver::Mutex& validationMutex() {
    static AgcDriver::Mutex mutex;
    return mutex;
}

std::map<std::vector<std::uint64_t>, std::string>& validationFailures() {
    static std::map<std::vector<std::uint64_t>, std::string> failures;
    return failures;
}

struct ValidationKeyTag {};

std::vector<std::uint64_t>& validationKeyScratch() {
    auto& key = ThreadScratch<std::vector<std::uint64_t>, ValidationKeyTag>();
    key.clear();
    return key;
}

struct LastFragmentOutputs {
    std::vector<std::uint64_t> key;
    std::uint32_t outputs = 0;
    bool valid = false;
    FragmentOutputLookups lookups;
};

struct LastFragmentOutputsTag {};

bool LastFragmentOutputsEnabled() {
    static const bool enabled = std::getenv("APS5_NO_LAST_FRAGMENT_OUTPUTS") == nullptr;
    return enabled;
}

std::uint32_t CachedFragmentOutputs(const Context& context, std::span<const CompiledShader> shaders, const State& state, bool& memoized, bool& hit) {
    memoized = false;
    hit = false;
    auto& key = validationKeyScratch();
    const bool keyed = ValidationKey(context, shaders, state, key);
    static std::map<std::vector<std::uint64_t>, std::uint32_t> memo;
    auto& last = ThreadScratch<LastFragmentOutputs, LastFragmentOutputsTag>();
    const bool remembers = keyed && LastFragmentOutputsEnabled();
    if (remembers && last.valid && key == last.key) {
        memoized = true;
        hit = true;
        ++last.lookups.last;
        return last.outputs;
    }
    const auto remember = [&](std::uint32_t outputs) {
        if (!remembers) return;
        last.key = key;
        last.outputs = outputs;
        last.valid = true;
    };
    if (keyed) {
        memoized = true;
        std::optional<std::uint32_t> found;
        {
            std::lock_guard lock(validationMutex());
            if (const auto entry = memo.find(key); entry != memo.end()) found = entry->second;
        }
        if (found) {
            hit = true;
            ++last.lookups.memo;
            remember(*found);
            return *found;
        }
    }
    ++last.lookups.validated;
    std::uint32_t outputs = 0;
    try {
        for (const auto location : ValidateShaders(shaders, state, context.subgroup, context.fragmentShaderBarycentric, context.descriptorIndexing, context.imageInt64Atomics, context.geometryShader, context.sampleRateShading, context.bufferInt64Atomics, context.shaderClipDistance, context.shaderCullDistance, context.viewportIndexLayer, context.runtimeDescriptorArray, context.demoteToHelperInvocation, context.shaderTerminateInvocation, context.meshShader, context.shaderResourceMinLod, context.fmaFloat16, context.fmaFloat32)) {
            Require(location < 32, "fragment output location exceeds the output mask");
            outputs |= 1u << location;
        }
        for (const auto& shader : shaders) {
            if (shader.program != nullptr) ShaderRecompiler::ShaderDiskCache::ReleaseRead(shader.program->spirv);
        }
    } catch (const std::exception& error) {
        if (keyed) {
            std::lock_guard lock(validationMutex());
            auto& failures = validationFailures();
            if (failures.size() >= 1024) failures.clear();
            failures.emplace(key, error.what());
        }
        throw;
    }
    if (keyed) {
        std::lock_guard lock(validationMutex());
        // A handful of configurations recur; a runaway key space is dropped wholesale.
        if (memo.size() >= 1024) memo.clear();
        memo.emplace(key, outputs);
    }
    remember(outputs);
    return outputs;
}

// The resource cache key of a recorded draw: a marker no compute key starts with (those begin with
// the stage), the device handle (the cache is process-wide and the driver replaces the headless
// device with the windowed one while workers may still use the old one: an entry's descriptor set
// and pooled buffers belong to the device that built it) and every stage's content key
// (ResourceCache::noteMiss walks this layout to attribute misses, so it changes together with it).
// With `ranges`, also the render target and the index buffer the build's alias checks compared the
// guest buffers against; without it the checks are repeated for a hit (CheckBufferAliases), since
// neither range is part of the descriptor set (the target is attached, the index buffer copied per
// draw), so a target or index ring that moves per frame does not miss on every draw. That guards a
// workload with such rings; in the profiled menu stage every draw was DRAW_INDEX_AUTO (index range
// 0) onto one fixed target, so its misses come from the stages' descriptor words themselves.
bool MovableBuffers() {
    static const bool enabled = std::getenv("APS5_NO_MOVED_BUFFER_TEMPLATES") == nullptr;
    return enabled;
}

void FillDrawResourceKey(const Context& context, std::span<const CompiledShader> shaders, const ColorTarget& target, std::uint32_t colorAttachments, std::uint64_t indexAddress, std::uint64_t indexBytes, bool ranges, ResourceCache::Key& key) {
    key.clear();
    if (key.capacity() < 256) key.reserve(256);
    key.push_back(0xffffffffu);
    const auto append64 = [&](std::uint64_t value) {
        key.push_back(static_cast<std::uint32_t>(value));
        key.push_back(static_cast<std::uint32_t>(value >> 32u));
    };
    append64(reinterpret_cast<std::uint64_t>(context.device));
    key.push_back(static_cast<std::uint32_t>(shaders.size()));
    for (const auto& shader : shaders) {
        const auto sizeAt = key.size();
        key.push_back(0u);
        auto& memo = shader.program->drawKeyMemo;
        const auto* seenOnce = reinterpret_cast<const std::vector<std::uint32_t>*>(std::uintptr_t{1});
        const auto* raw = memo.raw.load(std::memory_order_acquire);
        if (raw != nullptr && raw != seenOnce) {
            key.insert(key.end(), raw->begin(), raw->end());
        } else if (auto words = memo.words.load(std::memory_order_acquire); words != nullptr) {
            memo.raw.store(words.get(), std::memory_order_release);
            key.insert(key.end(), words->begin(), words->end());
        } else {
            ShaderResources::AppendContentKey(shader, true, MovableBuffers(), key);
            if (raw == nullptr) {
                const std::vector<std::uint32_t>* expectedRaw = nullptr;
                static_cast<void>(memo.raw.compare_exchange_strong(expectedRaw, seenOnce, std::memory_order_acq_rel));
            } else {
                auto created = std::make_shared<const std::vector<std::uint32_t>>(key.begin() + static_cast<std::ptrdiff_t>(sizeAt + 1u), key.end());
                std::shared_ptr<const std::vector<std::uint32_t>> expected;
                if (memo.words.compare_exchange_strong(expected, created, std::memory_order_acq_rel)) {
                    memo.raw.store(created.get(), std::memory_order_release);
                } else if (expected != nullptr) {
                    memo.raw.store(expected.get(), std::memory_order_release);
                }
            }
        }
        key[sizeAt] = static_cast<std::uint32_t>(key.size() - sizeAt - 1u);
    }
    key.push_back(colorAttachments);
    if (ranges) {
        append64(target.address | target.pipeBankXor);
        append64(target.bytes);
        append64(indexAddress);
        append64(indexBytes);
    }
}

ResourceCache::Key DrawResourceKey(const Context& context, std::span<const CompiledShader> shaders, const ColorTarget& target, std::uint32_t colorAttachments, std::uint64_t indexAddress, std::uint64_t indexBytes, bool ranges) {
    ResourceCache::Key key;
    FillDrawResourceKey(context, shaders, target, colorAttachments, indexAddress, indexBytes, ranges, key);
    return key;
}

}

// The alias checks the build makes for every guest buffer descriptor (ShaderResources::
// addGuestBuffer), repeated for a cached build whose own checks compared the buffers against
// another draw's render target and index buffer. The same conditions and messages, so a draw that
// would have failed its build fails its hit.
void CheckBufferAliases(const ShaderResources& resources, std::span<const CompiledShader> shaders, const ColorTarget& target, std::uint64_t indexAddress, std::uint64_t indexBytes) {
    const auto overlap = [](std::uint64_t first, std::uint64_t firstSize, std::uint64_t second, std::uint64_t secondSize) { return first < second + secondSize && second < first + firstSize; };
    const auto targetAddress = target.MemoryAddress();
    const auto* thin = ThinDrawWordsInUse();
    for (std::size_t stageIndex = 0; stageIndex < shaders.size(); ++stageIndex) {
        std::size_t bufferWord = 0;
        for (const auto& binding : shaders[stageIndex].program->bindings) {
            if (binding.role != ShaderRecompiler::DescriptorRole::GuestBuffers) continue;
            std::span<const std::uint32_t> words = binding.guestDescriptor;
            if (thin != nullptr && stageIndex < thin->buffers.size()) {
                const auto count = static_cast<std::size_t>(binding.count) * 4u;
                const auto all = thin->buffers[stageIndex];
                if (bufferWord + count <= all.size()) words = all.subspan(bufferWord, count);
                bufferWord += count;
            }
            for (std::size_t offset = 0; offset + 4 <= words.size(); offset += 4) {
                const ShaderRecompiler::ShaderBufferResource descriptor{{words[offset], words[offset + 1], words[offset + 2], words[offset + 3]}};
                const auto address = descriptor.Base48();
                const bool indexed = descriptor.Type() == 3u;
                auto size = resources.guestBufferBytes(binding, offset / 4u, words.subspan(offset, 4));
                if (size == 0 || address == 0) continue;
                const auto element = offset / 4;
                const bool written = element >= binding.bufferWritten.size() || binding.bufferWritten[element];
                size = ShaderResources::SwizzledBytesUpTo(descriptor, size, targetAddress);
                if (written) size = ShaderResources::SwizzledBytesUpTo(descriptor, size, indexAddress);
                if (!written) size = ShaderResources::BytesUpToTarget(address, size, indexed ? 0u : descriptor.Stride(), &target);
                Require(!overlap(address, size, targetAddress, target.bytes), "shader buffer aliases the render target");
                Require(!written || !overlap(address, size, indexAddress, indexBytes), "writable shader buffer aliases the index buffer");
            }
        }
    }
}

std::array<std::uint32_t, 4> MeshIndexBufferDescriptor(const Pm4::DrawParameters& draw) {
    constexpr std::uint32_t RawWord3 = 0x31016facu;
    if (!draw.indexed) return {0u, 0u, 0u, RawWord3};
    const auto address = draw.indexAddress & ~std::uint64_t{3};
    const auto bytes = ((draw.indexAddress & 3u) + static_cast<std::uint64_t>(draw.indexCount) * draw.indexSize + 3u) & ~std::uint64_t{3};
    Require(address != 0 && bytes != 0 && bytes <= 0xffffffffu && (address >> 48u) == 0, "invalid mesh index buffer range");
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u) & 0xffffu, static_cast<std::uint32_t>(bytes), RawWord3};
}

MeshArgumentRules MeshArgumentRulesFor(const Context& context, const ShaderRecompiler::MeshConfiguration& mesh, std::uint32_t indexCount) {
    const auto inputSize = mesh.inputPrimitive == 1 ? 1u : mesh.inputPrimitive == 2 || mesh.inputPrimitive == 3 ? 2u : 3u;
    const auto step = mesh.inputPrimitive == 3 || mesh.inputPrimitive == 5 || mesh.inputPrimitive == 6 ? 1u : inputSize;
    Require(mesh.primitivesPerGroup != 0, "mesh pipeline groups no primitive (zero primitives per group)");
    const auto maxGroups = context.meshLimits.maxMeshWorkGroupCount[0];
    const auto layerStride = std::min(maxGroups, ShaderRecompiler::MeshLayerStrideLimit);
    return {indexCount, inputSize, step, mesh.primitivesPerGroup, maxGroups, context.meshLimits.maxMeshWorkGroupCount[1], context.meshLimits.maxMeshWorkGroupTotalCount, 0u, context.meshLimits.maxMeshWorkGroupCount[2], layerStride};
}

MeshArgumentRules MeshArgumentRulesFor(const Context& context, const ShaderRecompiler::MeshConfiguration& mesh, const Pm4::DrawParameters& draw) {
    if (draw.indexed) return MeshArgumentRulesFor(context, mesh, draw.indexCount);
    auto rules = MeshArgumentRulesFor(context, mesh, std::numeric_limits<std::uint32_t>::max());
    rules.firstIgnored = 1u;
    return rules;
}

std::optional<MeshGrid> MeshGridFor(const Context& context, std::uint32_t groups, std::uint32_t instances) {
    const auto& limits = context.meshLimits;
    if (groups == 0 || instances > limits.maxMeshWorkGroupCount[1] || limits.maxMeshWorkGroupCount[0] == 0) return std::nullopt;
    const auto across = groups <= limits.maxMeshWorkGroupCount[0] ? groups : std::min(limits.maxMeshWorkGroupCount[0], ShaderRecompiler::MeshLayerStrideLimit);
    const auto layers = (groups - 1u) / across + 1u;
    const auto columns = (groups - 1u) / layers + 1u;
    if (layers > limits.maxMeshWorkGroupCount[2] || (instances != 0 && columns > limits.maxMeshWorkGroupTotalCount / instances / layers)) return std::nullopt;
    return MeshGrid{columns, instances, layers, layers > 1u ? columns : 0u};
}

MeshArguments ResolveMeshArguments(const Pm4::DrawArguments& record, const MeshArgumentRules& rules) {
    const auto first = rules.firstIgnored != 0u ? 0u : record.firstVertexOrIndex;
    const auto effective = first < rules.indexCount ? std::min(record.count, rules.indexCount - first) : 0u;
    std::uint32_t groups = 0;
    std::uint32_t layers = 0;
    if (effective >= rules.inputSize && record.instances != 0 && record.instances <= rules.maxInstances) {
        const auto totalGroups = (effective - rules.inputSize) / rules.step / rules.primitivesPerGroup + 1u;
        if (totalGroups <= rules.maxGroups) {
            if (totalGroups <= rules.maxTotal / record.instances) {
                groups = totalGroups;
                layers = 1u;
            }
        } else if (rules.layerStride != 0u && rules.maxLayers > 1u) {
            const auto neededLayers = (totalGroups - 1u) / rules.layerStride + 1u;
            if (neededLayers <= rules.maxLayers && rules.layerStride <= rules.maxTotal / record.instances / neededLayers) {
                groups = rules.layerStride;
                layers = neededLayers;
            }
        }
    }
    return {groups, groups != 0 ? record.instances : 0u, layers, effective, first};
}

std::shared_ptr<std::vector<std::shared_ptr<ShaderResources>>> DrawCopiedWriters() {
    // Never destroyed: a completion action of a batch still in flight at static teardown may erase from it.
    static auto* const writers = new std::shared_ptr<std::vector<std::shared_ptr<ShaderResources>>>(std::make_shared<std::vector<std::shared_ptr<ShaderResources>>>());
    return *writers;
}

static std::atomic<std::size_t> CopiedWriterCount{0};

void AddCopiedWriter(std::vector<std::shared_ptr<ShaderResources>>& writers, std::shared_ptr<ShaderResources> writer) {
    writers.push_back(std::move(writer));
    CopiedWriterCount.fetch_add(1, std::memory_order_release);
}

void DropCopiedWriter(std::vector<std::shared_ptr<ShaderResources>>& writers, const std::shared_ptr<ShaderResources>& writer) {
    CopiedWriterCount.fetch_sub(std::erase(writers, writer), std::memory_order_release);
}

void FinishCopiedWriter(std::vector<std::shared_ptr<ShaderResources>>& writers, const std::shared_ptr<ShaderResources>& writer) {
    struct Uncount {
        std::size_t listed;
        ~Uncount() { CopiedWriterCount.fetch_sub(listed, std::memory_order_release); }
    } uncount{std::erase(writers, writer)};
    writer->WriteBackBuffers();
}

void DropCopiedWriters(std::vector<std::shared_ptr<ShaderResources>>& writers) {
    CopiedWriterCount.fetch_sub(writers.size(), std::memory_order_release);
    writers.clear();
}

const char* IndirectDrawPathName(IndirectDrawPath path) {
    return IndirectDrawPathNames[static_cast<std::size_t>(path)];
}

void CountIndirectDraw(IndirectDrawPath path, double readMs, bool rewritten) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile) return;
    auto& stats = Profile();
    std::lock_guard lock(stats.mutex);
    ++stats.indirect[static_cast<std::size_t>(path)];
    ++stats.indirectTotals[static_cast<std::size_t>(path)];
    if (rewritten) ++stats.indirectRewritten;
    stats.indirectReadUs += readMs * 1000.0;
}

static void CountIndirectDraw(std::optional<IndirectDrawPath> path, double readMs, bool rewritten = false) {
    if (path) AgcDriver::Graphics::CountIndirectDraw(*path, readMs, rewritten);
}

std::array<std::uint64_t, IndirectPathCount> IndirectDrawCounts() {
    auto& stats = Profile();
    std::lock_guard lock(stats.mutex);
    return stats.indirectTotals;
}

void CountEmptyIndirectDraw(double readMs) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile) return;
    auto& stats = Profile();
    std::lock_guard lock(stats.mutex);
    ++stats.indirectEmpty;
    stats.indirectReadUs += readMs * 1000.0;
}

struct IndirectRecordReads {
    std::mutex mutex;
    std::unordered_map<std::uint64_t, bool> onCpu;
};

IndirectRecordReads& RecordReads() {
    static auto* reads = new IndirectRecordReads();
    return *reads;
}

void NoteIndirectRecordsRead(std::uint64_t variant, bool onCpu) {
    if (variant == 0) return;
    auto& reads = RecordReads();
    std::lock_guard lock(reads.mutex);
    reads.onCpu[variant] = onCpu;
}

bool IndirectRecordsReadOnCpu(std::uint64_t variant) {
    if (variant == 0) return false;
    auto& reads = RecordReads();
    std::lock_guard lock(reads.mutex);
    const auto found = reads.onCpu.find(variant);
    return found != reads.onCpu.end() && found->second;
}

std::atomic<std::uint64_t> IndirectRecordChecks{0};

std::uint64_t IndirectRecordCheckCountForTest() { return IndirectRecordChecks.load(std::memory_order_relaxed); }

bool IndirectRecordsPending(const Context& context, std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) {
    IndirectRecordChecks.fetch_add(1, std::memory_order_relaxed);
    if (StorageTexture::AnyPendingOverlaps(ranges) || AnyShadowedOverlaps(ranges)) return true;
    const auto anyRange = [ranges](const auto& matches) { return std::ranges::any_of(ranges, [&](const auto& range) { return matches(range.first, static_cast<std::size_t>(range.second - range.first)); }); };
    const auto recordedStore = [&](std::uint64_t address, std::size_t bytes) { return context.recorder->QueuedStoreMayOverlap(address, bytes) || context.recorder->PendingLabelIn(address, bytes); };
    const bool listed = AnyPublishInProgress() || LeaseWritesMayBePending() || CopiedWriterCount.load(std::memory_order_acquire) != 0 || (context.recorder != nullptr && anyRange(recordedStore));
    if (anyRange(Recorder::SnapshotWriteOverlaps)) return true;
    if (!listed) return false;
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Indirect);
    std::lock_guard lock(GuestMemory::GpuMutex());
    if (LeaseWritesPending()) return true;
    const auto recorded = [&](std::uint64_t address, std::size_t bytes) { return !context.recorder->PendingWriteSettled(address, bytes) || context.recorder->PendingLabelIn(address, bytes) || context.recorder->QueuedStoreOverlaps(address, bytes); };
    if (context.recorder != nullptr && anyRange(recorded)) return true;
    const auto overlaps = [&](const auto& writer) { return anyRange([&](std::uint64_t address, std::size_t bytes) { return writer->CopiedWritesOverlap(address, bytes); }); };
    if (context.copiedWriters != nullptr && std::any_of(context.copiedWriters->begin(), context.copiedWriters->end(), overlaps)) return true;
    const auto drawWriters = DrawCopiedWriters();
    return std::any_of(drawWriters->begin(), drawWriters->end(), overlaps);
}

std::uint64_t EmptyIndirectDrawCount() {
    auto& stats = Profile();
    std::lock_guard lock(stats.mutex);
    return stats.indirectEmpty;
}

std::array<DrawPassCounts, 2> DrawPassTotals() {
    auto& stats = Profile();
    std::lock_guard lock(stats.mutex);
    return stats.passTotals;
}

std::array<std::uint64_t, PassBreakCount> DrawPassBreaks() {
    auto& stats = Profile();
    std::lock_guard lock(stats.mutex);
    return stats.passBreaks;
}

std::array<std::uint64_t, DrawRecipeSkipCount> DrawRecipeSkips() {
    auto& stats = Profile();
    std::lock_guard lock(stats.mutex);
    return stats.recipeSkips;
}

const char* DrawRecipeSkipName(DrawRecipeSkip skip) {
    constexpr std::array<const char*, DrawRecipeSkipCount> names{"built", "no output", "stencil replay", "quad list", "proxied target", "disabled", "uncacheable", "waited", "indirect", "not reusable", "reordered samples", "depth anchor", "masked depth", "multisampled"};
    return names[static_cast<std::size_t>(skip)];
}

namespace {

void countRecipeSkip(DrawRecipeSkip skip) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile) return;
    auto& stats = Profile();
    std::lock_guard lock(stats.mutex);
    ++stats.recipeSkips[static_cast<std::size_t>(skip)];
}

}

std::size_t DrawPhaseTotals(std::span<const char*> names, std::span<double> microseconds, std::uint64_t& draws) {
    const auto phases = std::min<std::size_t>({PhaseCount, names.size(), microseconds.size()});
    auto& profile = Profile();
    std::lock_guard lock(profile.mutex);
    for (std::size_t i = 0; i < phases; ++i) {
        names[i] = DrawPhaseNames[i];
        microseconds[i] = profile.cumulativeUs[i];
    }
    draws = profile.cumulativeDraws;
    return phases;
}

DirectCensusReason ClassifyDirectDraw(const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, bool primitiveListRestart) {
    using DescriptorBinding = ShaderRecompiler::DescriptorBinding;
    using ShaderRecompiler::RecompileResult;
    using Role = ShaderRecompiler::DescriptorRole;
    using Shape = ShaderRecompiler::DescriptorImageShape;
    const auto anyBinding = [&](const auto& test) {
        return std::ranges::any_of(shaders, [&](const CompiledShader& shader) {
            return shader.program != nullptr && std::ranges::any_of(shader.program->bindings, [&](const DescriptorBinding& binding) { return test(*shader.program, binding); });
        });
    };
    const auto multisample = [](Shape shape) { return shape == Shape::Image2DMultisample || shape == Shape::Image2DMultisampleArray; };
    const auto unservedImage = [&](const RecompileResult& program, const DescriptorBinding& binding) {
        if (binding.role == Role::ImageStorageTable) return true;
        if (binding.role == Role::ImageTable) return !program.bindlessHeap;
        if (binding.role != Role::GuestImages) return false;
        if (binding.kind != ShaderRecompiler::DescriptorKind::SampledImage) return true;
        return (binding.imageShape.has_value() && multisample(*binding.imageShape)) || std::ranges::any_of(binding.imageShapes, multisample);
    };
    const auto writesBeyondTargets = [](const RecompileResult&, const DescriptorBinding& binding) {
        if (binding.role == Role::Gds) return true;
        if (binding.role != Role::GuestBuffers) return false;
        for (std::uint32_t element = 0; element < binding.count; ++element) {
            if (element >= binding.bufferWritten.size() || binding.bufferWritten[element]) return true;
        }
        return false;
    };
    const bool listTopology = state.topology == VK_PRIMITIVE_TOPOLOGY_POINT_LIST || state.topology == VK_PRIMITIVE_TOPOLOGY_LINE_LIST || state.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    if (draw.indirect) return DirectCensusReason::Indirect;
    if (anyBinding([](const RecompileResult&, const DescriptorBinding& binding) { return binding.role == Role::BdaPagetable; })) return DirectCensusReason::Address;
    if (anyBinding(unservedImage)) return DirectCensusReason::Image;
    if (anyBinding(writesBeyondTargets)) return DirectCensusReason::Writes;
    if (std::ranges::any_of(shaders, [](const CompiledShader& shader) { return shader.program != nullptr && !shader.program->vertexAttributes.empty(); })) return DirectCensusReason::Fetch;
    if (state.quadList) return DirectCensusReason::QuadList;
    if (draw.indexed && state.primitiveRestart && !primitiveListRestart && !state.stages.mesh && listTopology) return DirectCensusReason::Restart;
    if (state.stages.mesh) return DirectCensusReason::Mesh;
    return DirectCensusReason::Qualifies;
}

void CountDirectDraw(DirectCensusReason reason) {
    PerformanceTrace::Amount(DirectCensusScopeNames[static_cast<std::size_t>(reason)], 1);
}

void CountDrawSkip(DrawSkip kind, double us) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile) return;
    auto& stats = Profile();
    std::lock_guard lock(stats.mutex);
    ++stats.skips[static_cast<std::size_t>(kind)];
    stats.skipUs[static_cast<std::size_t>(kind)] += us;
}


bool DrawRecipes() {
    static const bool noDrawRecipe = std::getenv("APS5_NO_DRAW_RECIPE") != nullptr;
    return !noDrawRecipe;
}

const char* DrawRecipeMissName(DrawRecipeMiss miss) {
    constexpr std::array<const char*, static_cast<std::size_t>(DrawRecipeMiss::Count)> names{"none", "not recordable", "target gone", "template gone", "objects gone", "proof", "buffers", "recorder lost"};
    return names[static_cast<std::size_t>(miss)];
}

namespace {

// APS5_PROFILE_DRAW: the per-phase timers of one draw (DrawPhase), shared by Draw's parts and
// DrawWithRecipe.
struct DrawTimer {
    bool profile;
    std::chrono::steady_clock::time_point phaseStart;
    std::array<double, PhaseCount> us{};
    explicit DrawTimer(bool profile) : profile(profile), phaseStart(profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{}) {}
    void phase(DrawPhase which) {
        if (!profile) return;
        const auto now = std::chrono::steady_clock::now();
        us[which] += std::chrono::duration<double, std::micro>(now - phaseStart).count();
        phaseStart = now;
    }
    void charge(DrawPhase which, std::chrono::steady_clock::time_point start) {
        if (!profile) return;
        const auto now = std::chrono::steady_clock::now();
        us[which] += std::chrono::duration<double, std::micro>(now - start).count();
        phaseStart += now - start;
    }
};

// One line per draw with the phases that took time (APS5_TRACE_DRAWS), and the 10 s totals.
// `waitedBefore` is the thread's GPU waits at the draw's start and `ownWaitedMs` the draw's own
// syncs (see DrawOutcome::hookWaitUs).
void reportDrawEnd(const State& state, const DrawTimer& timer, const ShaderResources::BuildTiming* built, DrawOutcome& outcome, double waitedBefore, double ownWaitedMs, const char* suffix) {
    if (!timer.profile) return;
    static const bool traceDraws = std::getenv("APS5_TRACE_DRAWS") != nullptr;
    outcome.hookWaitUs = std::max(0.0, Recorder::ThreadWaitedMs() - waitedBefore - ownWaitedMs) * 1000.0;
    outcome.ownSyncUs = ownWaitedMs * 1000.0;
    if (traceDraws) {
        char line[512];
        int n = std::snprintf(line, sizeof(line), "[draw] %ux%u %zu targets%s:", state.renderExtent.width, state.renderExtent.height, state.colors.size(), suffix);
        for (std::size_t i = 0; i < PhaseCount && n > 0 && static_cast<std::size_t>(n) < sizeof(line); ++i) {
            if (timer.us[i] <= 0) continue;
            n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), " %s=%.0fus", DrawPhaseNames[i], timer.us[i]);
        }
        std::fprintf(stderr, "%s\n", line);
    }
    reportDraw(timer.us, built, outcome);
}

bool vertexCopyTailReadable(const Recorder& recorder, std::uint64_t address, std::size_t bytes, std::size_t grown) {
    const auto tail = address + bytes;
    const auto extra = grown - bytes;
    if (!GuestMemory::Accessible(reinterpret_cast<const void*>(address), grown) || recorder.GuestWritesPendingIn(tail, extra)) return false;
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{tail, tail + extra}}};
    if (StorageTexture::AnyPendingOverlaps(range) || AnyShadowedOverlaps(range) || ResidentDepthGuardOverlaps_nid_no_patch(tail, extra)) return false;
    return HostOnlySampleRanges(tail, extra).empty();
}

}

std::size_t GrownVertexCopyBytes(std::size_t bytes, std::size_t growLimit) {
    if (growLimit <= bytes) return bytes;
    const auto grown = bytes + std::min(bytes / 4u, growLimit - bytes);
    return grown <= Recorder::DrawInputBudget ? grown : bytes;
}

std::size_t VertexBindingBytes(std::size_t bytes, std::uint32_t stride) {
    if (stride == 0 || bytes % stride == 0) return bytes;
    const auto extra = static_cast<std::size_t>(stride) - bytes % stride;
    Require(bytes <= std::numeric_limits<std::size_t>::max() - extra, "vertex binding size overflow");
    return bytes + extra;
}

std::uint64_t VertexCopyGrowEnd(const State& state, std::uint64_t end, std::uint64_t limit) {
    limit = std::max(limit, end);
    const auto cut = [&](std::uint64_t target) {
        if (target >= end && target < limit) limit = target;
    };
    if (state.hasColorTarget) cut(state.color.MemoryAddress());
    for (const auto& color : state.colors) cut(color.MemoryAddress());
    if (state.depth) {
        cut(state.depth->address);
        cut(state.depth->stencilAddress);
        cut(state.depth->htileAddress);
    }
    return limit;
}

bool BindsIndexCopy(const State& state) {
    return !state.stages.mesh;
}

DrawInputCopy CopyDrawInput(const Context& context, Recorder* recorder, std::uint64_t address, std::size_t bytes, std::size_t alignment, Recorder::SnapshotUse use, std::size_t from, bool hostOnly, std::size_t growLimit, std::size_t bindingBytes) {
    Require(use != Recorder::SnapshotUse::Storage, "a draw input is a vertex or index buffer");
    Require(from == 0 || (use == Recorder::SnapshotUse::Vertex && from < bytes), "only a vertex input starts past its address");
    bindingBytes = std::max(bindingBytes, bytes);
    DrawInputCopy copy;
    copy.from = from;
    std::size_t copied = bytes;
    if (recorder != nullptr && bytes != 0) {
        static const bool cleanInputs = std::getenv("APS5_NO_CLEAN_INPUTS") == nullptr;
        static const bool verifyClean = std::getenv("APS5_VERIFY_CLEAN_INPUTS") != nullptr;
        const auto cleanTick = cleanInputs ? GuestMemory::CleanTick() : 0;
        if (cleanTick != 0) {
            copy.buffer = recorder->CleanDrawSnapshot(address, bytes, use, &copy.derived, from, &copy.lowest, !hostOnly);
            if (copy.buffer != nullptr && verifyClean) {
                static std::atomic<std::uint64_t> checked{0}, differing{0};
                std::uint32_t slowDerived = 0, slowLowest = 0;
                GuestMemory::FlushGpuWrites(address, bytes);
                const auto generation = GuestMemory::CollectWrites(address, bytes);
                const auto slow = generation != 0 ? recorder->ReusableDrawSnapshot(address, bytes, use, &slowDerived, 0, nullptr, from, &slowLowest, !hostOnly) : nullptr;
                if (slow != copy.buffer || slowDerived != copy.derived || slowLowest != copy.lowest) {
                    differing.fetch_add(1, std::memory_order_relaxed);
                    static std::atomic<std::uint64_t> stale{0}, unreadable{0};
                    try {
                        const auto held = copy.buffer->Bytes();
                        if (held.size() >= bytes && std::memcmp(held.data() + from, reinterpret_cast<const void*>(address + from), bytes - from) != 0) stale.fetch_add(1, std::memory_order_relaxed);
                    } catch (const std::exception&) {
                        unreadable.fetch_add(1, std::memory_order_relaxed);
                    }
                    std::fprintf(stderr, "[clean-inputs] differing at %llx bytes %zu use %d: %llu with stale bytes, %llu unreadable%c", static_cast<unsigned long long>(address), bytes, static_cast<int>(use), static_cast<unsigned long long>(stale.load()), static_cast<unsigned long long>(unreadable.load()), 10);
                }
                if ((checked.fetch_add(1, std::memory_order_relaxed) & 0x1ffffu) == 0x1ffffu) std::fprintf(stderr, "[clean-inputs] verify: %llu checked, %llu differing%c", static_cast<unsigned long long>(checked.load()), static_cast<unsigned long long>(differing.load()), 10);
            }
            if (copy.buffer != nullptr && copy.buffer->Size() < bindingBytes) copy.buffer.reset();
            if (copy.buffer != nullptr) {
                copy.reused = true;
                return copy;
            }
        }
        GuestMemory::FlushGpuWrites(address, bytes);
#ifdef _WIN32
        const bool owned = !RuntimeSwitches::Set(RuntimeSwitch::NoOwnedDrawInputs);
#else
        constexpr bool owned = false;
#endif
        if (owned && recorder->OwnedDrawInputEntries() != 0) copy.buffer = recorder->ReusableOwnedDrawInput(address, bytes, use, &copy.derived, from, &copy.lowest);
        if (copy.buffer != nullptr && copy.buffer->Size() < bindingBytes) copy.buffer.reset();
        if (copy.buffer != nullptr) {
            copy.reused = true;
            return copy;
        }
        const bool keepMirrors = Recorder::KeepInputMirrors() && !DrawPipelineEnabled();
        copy.forgetSerial = GuestMemory::ForgetSerial();
        copy.generation = GuestMemory::CollectWrites(address, bytes);
        if (copy.generation != 0) copy.buffer = recorder->ReusableDrawSnapshot(address, bytes, use, &copy.derived, keepMirrors ? copy.generation : 0, nullptr, from, &copy.lowest, !hostOnly);
        else if (owned) copy.owned = recorder->ArmOwnedDrawInput(address, bytes, use);
        if (copy.buffer != nullptr && copy.buffer->Size() < bindingBytes) copy.buffer.reset();
        if (copy.buffer != nullptr && cleanTick != 0) recorder->NoteCleanDrawSnapshot(address, bytes, use, from, !hostOnly, cleanTick, copy.buffer, copy.derived, copy.lowest);
        if (copy.buffer != nullptr) {
            copy.reused = true;
            return copy;
        }
        if (const auto grown = GrownVertexCopyBytes(bytes, growLimit); copy.generation != 0 && use == Recorder::SnapshotUse::Vertex && grown > bytes && recorder->ShorterDrawSnapshotKept(address, bytes, use) && vertexCopyTailReadable(*recorder, address, bytes, grown)) {
            if (const auto generation = GuestMemory::CollectWrites(address, grown); generation != 0) {
                copy.generation = generation;
                copied = grown;
            }
        }
    }
    copy.guestBytes = copied;
    copy.buffer = std::make_shared<Buffer>(context, std::max(copied, bindingBytes), (use == Recorder::SnapshotUse::Vertex ? VK_BUFFER_USAGE_VERTEX_BUFFER_BIT : VK_BUFFER_USAGE_INDEX_BUFFER_BIT) | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    static const bool poisonPrefix = std::getenv("APS5_POISON_VERTEX_PREFIX") != nullptr;
    const auto held = copy.buffer->Bytes();
    if (poisonPrefix) std::fill(held.begin(), held.begin() + static_cast<std::ptrdiff_t>(from), std::byte{0x7f});
    GuestMemory::Read(address + from, held.subspan(from, bytes - from), alignment);
    if (copied > bytes) GuestMemory::CopyGuestBytes(held.data() + bytes, reinterpret_cast<const void*>(address + bytes), copied - bytes);
    if (held.size() > copied) std::fill(held.begin() + static_cast<std::ptrdiff_t>(copied), held.end(), std::byte{0});
    PerformanceTrace::Transferred(TransferReason::DrawInput, copied - from);
    return copy;
}

DrawInputCopy CopyZeroPaddedDrawInput(const Context& context, std::uint64_t address, std::size_t bytes, std::size_t validBytes, std::size_t stride) {
    Require(validBytes <= bytes, "the valid bytes of a vertex fetch exceed the fetch");
    auto readable = validBytes;
    if (stride != 0 && !GuestMemory::Accessible(reinterpret_cast<const void*>(address), validBytes)) {
        const auto ranges = GuestMemory::CommittedRanges(address, validBytes);
        const std::size_t prefix = !ranges.empty() && ranges.front().first == address ? static_cast<std::size_t>(ranges.front().second - address) : 0;
        if (validBytes - prefix < stride) readable = prefix;
    }
    if (readable != 0) GuestMemory::FlushGpuWrites(address, readable);
    DrawInputCopy copy;
    auto* recorder = context.recorder;
    const bool keep = recorder != nullptr && readable != 0 && readable <= std::numeric_limits<std::uint32_t>::max();
    if (keep) {
        copy.forgetSerial = GuestMemory::ForgetSerial();
        copy.generation = GuestMemory::CollectWrites(address, readable);
        std::uint32_t keptReadable = 0;
        if (copy.generation != 0) copy.buffer = recorder->ReusableDrawSnapshot(address, bytes, Recorder::SnapshotUse::PaddedVertex, &keptReadable);
        if (copy.buffer != nullptr && keptReadable == readable) {
            copy.reused = true;
            return copy;
        }
        copy.buffer = nullptr;
    }
    copy.buffer = std::make_shared<Buffer>(context, bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    const auto span = copy.buffer->Bytes();
    GuestMemory::Read(address, span.subspan(0, readable), 1);
    PerformanceTrace::Transferred(TransferReason::DrawInput, readable);
    std::fill(span.begin() + static_cast<std::ptrdiff_t>(readable), span.end(), std::byte{0});
    if (keep) recorder->KeepDrawSnapshot(address, bytes, copy.generation, copy.forgetSerial, copy.buffer, Recorder::SnapshotUse::PaddedVertex, static_cast<std::uint32_t>(readable));
    return copy;
}

void KeepDrawInput(Recorder* recorder, std::uint64_t address, const DrawInputCopy& copy, Recorder::SnapshotUse use, std::uint32_t derived, std::uint32_t lowest) {
    if (recorder == nullptr || copy.reused || copy.buffer == nullptr) return;
    const auto guestBytes = copy.guestBytes != 0 ? copy.guestBytes : copy.buffer->Bytes().size();
    if (copy.generation == 0) {
        if (!copy.owned.words.empty() && !RuntimeSwitches::Set(RuntimeSwitch::NoOwnedDrawInputs)) recorder->KeepOwnedDrawInput(address, guestBytes, copy.owned, copy.buffer, use, derived, copy.from, lowest);
        return;
    }
    recorder->KeepDrawSnapshot(address, guestBytes, copy.generation, copy.forgetSerial, copy.buffer, use, derived, copy.from, lowest);
}

const HostImport* InPlaceDrawInput(const Context& context, std::uint64_t address, std::size_t bytes, std::size_t alignment, bool* behindGpuWrite, std::size_t fetched, std::uint64_t reads, std::size_t bindingBytes) {
    auto* recorder = context.recorder;
    static const bool copyBehindGpuWrite = std::getenv("APS5_NO_BEHIND_INPUTS_IN_PLACE") != nullptr || ResolveDrawInputs(std::getenv("APS5_NO_DRAW_INPUTS_IN_PLACE"), std::getenv("APS5_DRAW_INPUTS_IN_PLACE")).copied;
    const bool small = std::min(fetched, bytes) <= context.memoryPolicy.drawInputsInPlaceBelow && reads <= InPlaceDrawInputMaxReads;
    static const std::size_t largeInput = [] {
        const char* value = std::getenv("APS5_LARGE_INPUT_IN_PLACE_MIB");
        return static_cast<std::size_t>(value != nullptr ? std::strtoull(value, nullptr, 10) : 8u) << 20u;
    }();
    const bool large = behindGpuWrite != nullptr && largeInput != 0 && bytes >= largeInput;
    if (recorder == nullptr || bytes == 0 || (!context.memoryPolicy.drawInputsInPlace && !small && !large && (behindGpuWrite == nullptr || copyBehindGpuWrite))) return nullptr;
    bool behind = false;
    if (behindGpuWrite == nullptr) {
        GuestMemory::FlushGpuWrites(address, bytes);
        if (recorder->PendingWriteOverlaps(address, bytes)) return nullptr;
    } else {
        StorageTexture::FlushPending(address, bytes, nullptr, "in-place vertex input");
        behind = recorder->PendingWriteOverlaps(address, bytes);
        if (!behind && !context.memoryPolicy.drawInputsInPlace && !small && !large) return nullptr;
    }
    if (recorder->PendingLabelIn(address, bytes) || recorder->QueuedStoreOverlaps(address, bytes)) return nullptr;
    const auto overlaps = [&](const auto& writer) { return writer->WritesOverlap(address, bytes); };
    if (context.copiedWriters != nullptr && std::any_of(context.copiedWriters->begin(), context.copiedWriters->end(), overlaps)) return nullptr;
    const auto drawWriters = DrawCopiedWriters();
    if (std::any_of(drawWriters->begin(), drawWriters->end(), overlaps)) return nullptr;
    const auto* import = HostImportFor(context, address, bytes);
    if (import == nullptr) return nullptr;
    const auto offset = HostImportOffset(*import, address);
    bindingBytes = std::max(bindingBytes, bytes);
    Require(import->lead <= std::numeric_limits<std::uint64_t>::max() - import->bytes, "host import buffer size overflow");
    const auto importBytes = import->bytes + import->lead;
    if (offset % alignment != 0 || offset > importBytes || bindingBytes > importBytes - offset) return nullptr;
    recorder->NotePendingRead(address, bytes, Recorder::ReadKind::DrawInput);
    if (behindGpuWrite != nullptr && behind) *behindGpuWrite = true;
    return import;
}

namespace {

constexpr std::array<const char*, static_cast<std::size_t>(IndexBehindWriter::Count)> IndexBehindWriterNames{
    "taken", "off", "no writer", "index limit", "mesh stage", "primitive restart", "vertex offset",
    "unit shadow", "pending storage", "label or store", "copied writer", "no import", "refused"
};

std::array<ProfileCounter, static_cast<std::size_t>(IndexBehindWriter::Count)>& indexBehindWriterEvents() {
    static std::array<ProfileCounter, static_cast<std::size_t>(IndexBehindWriter::Count)> events;
    return events;
}

const bool indexBehindWriterProfiled = std::getenv("APS5_PROFILE_DRAW") != nullptr;

void reportIndexBehindWriter() {
    using Clock = std::chrono::steady_clock;
    static std::atomic<std::int64_t> reported{Clock::now().time_since_epoch().count()};
    static std::array<std::uint64_t, static_cast<std::size_t>(IndexBehindWriter::Count)> previous{};
    const auto now = Clock::now().time_since_epoch().count();
    auto last = reported.load(std::memory_order_relaxed);
    if (Clock::duration(now - last) < std::chrono::seconds(10) || !reported.compare_exchange_strong(last, now, std::memory_order_relaxed)) return;
    std::string line;
    for (std::size_t index = 0; index < previous.size(); ++index) {
        const auto total = indexBehindWriterEvents()[index].Sum();
        const auto count = total - previous[index];
        previous[index] = total;
        if (count == 0) continue;
        line += (line.empty() ? " " : ", ") + std::string(IndexBehindWriterNames[index]) + " " + std::to_string(count);
    }
    AgcDriver::ProfilePrint_nid_no_patch("[index-behind-writer] (10 s, all threads, index ranges behind a pending GPU writer):%s\n", line.empty() ? " none" : line.c_str());
}

}

std::array<std::uint64_t, static_cast<std::size_t>(IndexBehindWriter::Count)> IndexBehindWriterCounts() {
    std::array<std::uint64_t, static_cast<std::size_t>(IndexBehindWriter::Count)> counts{};
    for (std::size_t index = 0; index < counts.size(); ++index) counts[index] = indexBehindWriterEvents()[index].Sum();
    return counts;
}

const HostImport* InPlaceIndexBehindWriter(const Context& context, std::uint64_t address, std::size_t bytes, std::uint32_t indexSize, bool meshStage, bool primitiveRestart, std::uint32_t firstVertex, IndexBehindWriter* outcome) {
    const bool enabled = RuntimeSwitches::Set(RuntimeSwitch::IndexInPlaceBehindWriter);
    const auto leave = [&](IndexBehindWriter result, const HostImport* import) {
        if (outcome != nullptr) *outcome = result;
        if (enabled) {
            indexBehindWriterEvents()[static_cast<std::size_t>(result)].Add(1);
            if (indexBehindWriterProfiled) reportIndexBehindWriter();
        }
        return import;
    };
    auto* recorder = context.recorder;
    if (!enabled || recorder == nullptr || (indexSize != 2 && indexSize != 4) || bytes < indexSize) return leave(IndexBehindWriter::Off, nullptr);
    if (!recorder->PendingWriteOverlaps(address, bytes)) return leave(IndexBehindWriter::NoWriter, nullptr);
    if (context.limits.maxDrawIndexedIndexValue != std::numeric_limits<std::uint32_t>::max()) return leave(IndexBehindWriter::IndexLimit, nullptr);
    if (meshStage) return leave(IndexBehindWriter::MeshStage, nullptr);
    if (primitiveRestart) return leave(IndexBehindWriter::PrimitiveRestart, nullptr);
    const std::uint32_t largestIndex = indexSize == 2 ? 0xffffu : std::numeric_limits<std::uint32_t>::max();
    const auto vertexOffset = static_cast<std::int64_t>(static_cast<std::int32_t>(firstVertex));
    if (vertexOffset < 0 || vertexOffset > static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max() - largestIndex)) return leave(IndexBehindWriter::VertexOffset, nullptr);
    if (AnyShadowedOverlaps(address, bytes)) return leave(IndexBehindWriter::UnitShadow, nullptr);
    if (PendingStorageOverlaps(address, bytes, nullptr)) return leave(IndexBehindWriter::PendingStorage, nullptr);
    if (recorder->PendingLabelIn(address, bytes) || recorder->CompletionLabelIn(address, bytes) || recorder->QueuedStoreOverlaps(address, bytes)) return leave(IndexBehindWriter::LabelOrStore, nullptr);
    const auto overlaps = [&](const auto& writer) { return writer->WritesOverlap(address, bytes); };
    const auto drawWriters = DrawCopiedWriters();
    if ((context.copiedWriters != nullptr && std::any_of(context.copiedWriters->begin(), context.copiedWriters->end(), overlaps)) || std::any_of(drawWriters->begin(), drawWriters->end(), overlaps)) return leave(IndexBehindWriter::CopiedWriter, nullptr);
    const auto* existing = ExistingHostImportFor(context, address, bytes);
    if (existing == nullptr || HostImportOffset(*existing, address) % indexSize != 0) return leave(IndexBehindWriter::NoImport, nullptr);
    auto inPlace = context;
    inPlace.memoryPolicy.drawInputsInPlace = true;
    bool behind = false;
    const auto* import = InPlaceDrawInput(inPlace, address, bytes, indexSize, &behind);
    return leave(import != nullptr ? IndexBehindWriter::Taken : IndexBehindWriter::Refused, import);
}

InPlaceIndices InPlaceIndexRange(Recorder& recorder, std::uint64_t address, std::size_t bytes, std::uint32_t indexSize, bool skipRestart) {
    const std::span<const std::byte> range(reinterpret_cast<const std::byte*>(address), bytes);
    InPlaceIndices indices;
    const auto scan = [&] {
        const auto bounds = DrawIndexRange(range, indexSize, skipRestart);
        if (!bounds) return;
        indices.highest = bounds->highest;
        indices.lowest = bounds->lowest;
    };
    if (bytes < Recorder::KeptIndexRangeIndices * indexSize) {
        scan();
        return indices;
    }
    const auto use = indexSize == 2 ? (skipRestart ? Recorder::SnapshotUse::Index16Restart : Recorder::SnapshotUse::Index16) : (skipRestart ? Recorder::SnapshotUse::Index32Restart : Recorder::SnapshotUse::Index32);
    const auto forgetSerial = GuestMemory::ForgetSerial();
    const auto generation = GuestMemory::CollectWrites(address, bytes);
    if (generation != 0 && recorder.KnownHighestIndex(address, bytes, use, indices.highest, &indices.lowest)) {
        indices.reused = true;
        return indices;
    }
    scan();
    recorder.KeepHighestIndex(address, bytes, use, generation, forgetSerial, indices.highest, indices.lowest);
    return indices;
}

namespace {

// The draw's inputs before its resources (prepareDrawInputs): the validated parameters, the index
// buffer copy with its highest index, the vertex buffer copies and their layout, the fragment
// outputs and the pipeline stages.
struct DrawInputs {
    DrawResult result = DrawResult::Handled;
    // An empty auto draw: nothing to record.
    bool nothing = false;
    std::uint32_t vertexOffset = 0;
    std::uint64_t indexBytes = 0;
    std::shared_ptr<Buffer> indices;
    VkBuffer indexHandle = VK_NULL_HANDLE;
    VkDeviceSize indexOffset = 0;
    std::uint32_t maxIndex = 0;
    std::uint32_t minIndex = 0;
    std::optional<std::uint32_t> indexCount;
    std::uint32_t listRestartPrimitive = 0;
    VertexInputLayout vertexInput;
    std::shared_ptr<const VertexInputLayout> retainedVertexInput;
    std::vector<std::shared_ptr<Buffer>> vertexBuffers;
    std::vector<VkBuffer> vertexHandles;
    std::vector<VkDeviceSize> vertexOffsets;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> inPlaceReads;
    bool vertexInputBehindGpuWrite = false;
    bool indexInputBehindGpuWrite = false;
    std::uint32_t fragmentOutputs = 0;
    VkPipelineStageFlags shaderStages = 0;
    std::uint32_t meshGroups = 0;
    std::uint32_t meshLayers = 1;
    std::uint32_t meshLayerStride = 0;
    std::vector<std::uint32_t> restartTable;
    std::uint32_t expandedIndexCount = 0;
    std::size_t paddedIndexBytes = 0;
    bool shaderCountsSamples = false;
    std::uint64_t countingProgram = 0;
    const VertexInputLayout& VertexLayout() const { return retainedVertexInput != nullptr ? *retainedVertexInput : vertexInput; }
};

bool StripPatches(const State& state, std::span<const CompiledShader> shaders) {
    return state.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP && BarycentricPatches(state, shaders);
}

std::shared_ptr<Buffer> zeroVertexBuffer(const Context& context, std::size_t bytes) {
    auto zero = std::make_shared<Buffer>(context, bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    std::fill(zero->Bytes().begin(), zero->Bytes().end(), std::byte{0});
    return zero;
}

// Draw's validation, index and vertex phases. With `recipe` the fragment outputs, the pipeline
// stages and the vertex input layout are the recipe's (derived from the same compiled stages)
// instead of computed.
bool autoRangeFits(std::uint32_t first, std::uint32_t count) {
    return count == 0 || first <= std::numeric_limits<std::uint32_t>::max() - (count - 1u);
}

bool indexAliasesColor(const State& state, const Pm4::DrawParameters& draw, std::uint64_t indexBytes) {
    if (!draw.indexed || !state.hasColorTarget || !indexBytes || !state.color.bytes) return false;
    const auto target = state.color.MemoryAddress();
    return draw.indexAddress <= target ? target - draw.indexAddress < indexBytes : draw.indexAddress - target < state.color.bytes;
}

struct DrawPlan {
    bool nothing = false;
    std::uint64_t indexBytes = 0;
    std::uint32_t fragmentOutputs = 0;
    VkPipelineStageFlags shaderStages = 0;
    std::uint32_t meshGroups = 0;
    std::uint32_t meshLayers = 1;
    std::uint32_t meshLayerStride = 0;
    VertexInputLayout vertexInput;
    std::shared_ptr<const VertexInputLayout> retainedVertexInput;
    bool candidate = false;
    bool keyed = false;
    const ResourceCache::Key* contentKey = nullptr;
    RenderOverride renderOverride;
    const VertexInputLayout& VertexLayout() const { return retainedVertexInput != nullptr ? *retainedVertexInput : vertexInput; }
};

ResourceCache::Key& threadPlanContentKey() {
    thread_local ResourceCache::Key* slot = nullptr;
    return ShaderRecompiler::ThreadOwned(slot);
}

const ResourceCache::Key& committerContentKey(const Context& context, const State& state, std::span<const CompiledShader> shaders, std::uint64_t indexAddress, std::uint64_t indexBytes) {
    static const bool trimKey = std::getenv("APS5_NO_DRAW_KEY_TRIM") == nullptr;
    auto& key = threadPlanContentKey();
    FillDrawResourceKey(context, shaders, state.color, static_cast<std::uint32_t>(state.colors.size()), indexAddress, indexBytes, !trimKey, key);
    return key;
}

bool EarlyDrawKeys() {
    static const bool enabled = std::getenv("APS5_NO_EARLY_DRAW_KEY") == nullptr;
    return enabled;
}

bool KeyForDevice(const std::vector<std::uint32_t>& key, VkDevice device) {
    const auto handle = reinterpret_cast<std::uint64_t>(device);
    return key.size() >= 3 && key[0] == 0xffffffffu && key[1] == static_cast<std::uint32_t>(handle) && key[2] == static_cast<std::uint32_t>(handle >> 32u);
}

void applyRenderOverride(State& state, const RenderOverride& renderOverride) {
    if (renderOverride.disableCull) state.cullMode = VK_CULL_MODE_NONE;
    if (renderOverride.disableDepthTest) state.depthTest = false;
    if (renderOverride.forceDepthWrite) state.depthWrite = true;
    if (renderOverride.disableBlend) {
        for (auto& blend : state.blends) blend.blendEnable = VK_FALSE;
    }
}

bool sameDrawOverride(const RenderOverride& left, const RenderOverride& right) {
    return left.disableCull == right.disableCull && left.disableDepthTest == right.disableDepthTest && left.forceDepthWrite == right.forceDepthWrite && left.disableBlend == right.disableBlend;
}

void planVertexInput(const Context& context, std::span<const CompiledShader> shaders, VertexInputLayout& built, std::shared_ptr<const VertexInputLayout>& retained) {
    const auto& attributes = shaders.front().program->vertexAttributes;
    if (attributes.empty()) return;
    if (context.vertexInputs != nullptr) retained = context.vertexInputs->TryGet(shaders.front().program->variantId, attributes);
    if (retained == nullptr) built = BuildVertexInputLayout(context, attributes);
}

constexpr std::uint64_t MaxZeroPaddedIndexBytes = 64ull << 20u;

DrawPlan planDraw(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, const DrawRecipe* recipe, DrawOutcome& outcome, DrawTimer& timer, const std::vector<std::uint32_t>* earlyKey = nullptr, ResourceCache::Key* scratchKey = nullptr, bool deferKey = false) {
    DrawPlan plan;
    plan.renderOverride = CurrentRenderOverride();
    APS5_LOG_OUT_DEBUG("Draw indices=%u instances=%u indexSize=%u flags=%u indexAddress=0x%llx", draw.indexCount, draw.instanceCount, draw.indexSize, draw.flags, static_cast<unsigned long long>(draw.indexAddress));
    APS5_LOG_OUT_DEBUG("State colorTarget=%u render=%ux%u colorAddress=0x%llx colorBytes=%llu colorExtent=%ux%u", state.hasColorTarget ? 1u : 0u, state.renderExtent.width, state.renderExtent.height, static_cast<unsigned long long>(state.color.address), static_cast<unsigned long long>(state.color.bytes), state.color.extent.width, state.color.extent.height);
    APS5_LOG_OUT_DEBUG("Viewport x=%f y=%f w=%f h=%f minDepth=%f maxDepth=%f", state.viewport.x, state.viewport.y, state.viewport.width, state.viewport.height, state.viewport.minDepth, state.viewport.maxDepth);
    APS5_LOG_OUT_DEBUG("Scissor x=%d y=%d w=%u h=%u topology=%u cullMode=0x%x frontFace=%u", state.scissor.offset.x, state.scissor.offset.y, state.scissor.extent.width, state.scissor.extent.height, static_cast<unsigned>(state.topology), static_cast<unsigned>(state.cullMode), static_cast<unsigned>(state.frontFace));
    const auto* args = draw.indirect ? &*draw.indirect : nullptr;
    Require(draw.indexed ? draw.flags == 0 : (draw.flags & ~0x20u) == 0, "draw modifiers are unsupported");
    if (draw.indexed) {
        Require(draw.indexSize == 2 || draw.indexSize == 4, "only uint16 and uint32 index buffers are supported");
    } else {
        Require(draw.indexAddress == 0 && draw.indexSize == 0, "auto draw must not reference an index buffer");
        if (args == nullptr) {
            if (draw.indexCount == 0 || draw.instanceCount == 0) {
                plan.nothing = true;
                return plan;
            }
            Require(autoRangeFits(draw.firstVertex, draw.indexCount), "auto draw vertex range overflow");
            Require(autoRangeFits(draw.firstInstance, draw.instanceCount), "auto draw instance range overflow");
        }
    }
    if (args == nullptr) {
        if (draw.indexCount == 0 || draw.instanceCount == 0) {
            plan.nothing = true;
            return plan;
        }
    } else Require(!state.stages.tessellation && !state.quadList, "indirect draw on a non-vertex path must be resolved by the driver");
    Require(draw.indexCount <= draw.indexLimit || static_cast<std::uint64_t>(draw.indexCount) * draw.indexSize <= MaxZeroPaddedIndexBytes, "an indexed draw past MAX_SIZE needs more zero indices than the driver supports");
    plan.indexBytes = static_cast<std::uint64_t>(draw.GuestIndexCount()) * draw.indexSize;
    const auto indexBytes = plan.indexBytes;
    APS5_LOG_OUT_DEBUG("Index buffer bytes=%llu", static_cast<unsigned long long>(indexBytes));
    Require(indexBytes <= std::numeric_limits<std::size_t>::max(), "index buffer size overflow");
    Require(!indexAliasesColor(state, draw, indexBytes), "index buffer aliases the render target");
    APS5_LOG_CHARS_OUT_DEBUG("ValidateShaders");
    if (recipe != nullptr) {
        plan.fragmentOutputs = recipe->fragmentOutputs;
        plan.shaderStages = recipe->shaderStages;
    } else {
        plan.fragmentOutputs = CachedFragmentOutputs(context, shaders, state, outcome.validateMemoized, outcome.validateHit);
        plan.shaderStages = PipelineStages(shaders);
    }
    APS5_LOG_CHARS_OUT_DEBUG("ValidateShaders OK");
    APS5_LOG_OUT_DEBUG("PipelineStages=0x%x", static_cast<unsigned>(plan.shaderStages));
    if (state.stages.mesh) {
        APS5_LOG_CHARS_OUT_DEBUG("Mesh path");
        Require(context.meshShader, "device does not support mesh shaders");
        const auto& mesh = *state.stages.mesh;
        const auto inputSize = mesh.inputPrimitive == 1 ? 1u : mesh.inputPrimitive == 2 || mesh.inputPrimitive == 3 ? 2u : 3u;
        Require(mesh.primitivesPerGroup != 0, "mesh pipeline groups no primitive (zero primitives per group)");
        Require(((state.stages.registerValue >> 19u) & 3u) == 0 || !draw.indexed, "indexed fast-launch draws are unsupported");
        if (args == nullptr && draw.indexCount < inputSize) {
            plan.nothing = true;
            return plan;
        }
        if (args == nullptr) {
            const auto step = mesh.inputPrimitive == 3 || mesh.inputPrimitive == 5 || mesh.inputPrimitive == 6 ? 1u : inputSize;
            const auto primitives = (draw.indexCount - inputSize) / step + 1u;
            const auto groups = (primitives - 1u) / mesh.primitivesPerGroup + 1u;
            const auto grid = MeshGridFor(context, groups, draw.instanceCount);
            Require(grid.has_value(), "mesh draw exceeds workgroup count limits");
            APS5_LOG_OUT_DEBUG("Mesh primitives=%u groups=%u as %u x %u", primitives, groups, grid->groups, grid->layers);
            plan.meshGroups = grid->groups;
            plan.meshLayers = grid->layers;
            plan.meshLayerStride = grid->layerStride;
        } else if (state.tessellationCapture == nullptr) {
            plan.meshLayerStride = std::min(context.meshLimits.maxMeshWorkGroupCount[0], ShaderRecompiler::MeshLayerStrideLimit);
        }
    }
    if (state.stages.tessellation) Require(draw.indexCount % state.stages.tessellation->inputControlPoints == 0, "incomplete tessellation patch");
    ValidateViewport(context, state.viewport);
    for (const auto& viewport : state.extraViewports) ValidateViewport(context, viewport);
    ValidateDepthBounds(context, state);
    if (plan.renderOverride.ChangesDrawState()) {
        auto overridden = state;
        applyRenderOverride(overridden, plan.renderOverride);
        ValidateSampleMask(context, overridden, shaders);
    } else {
        ValidateSampleMask(context, state, shaders);
    }
    ValidateLeadingSamples(state, shaders);
    if (state.depthAnchorSamples != 0) {
        const auto* recorder = Recorder::Active();
        Require(recorder == nullptr || !recorder->CountsDraw(state.countsSamples), "a depth target with fewer samples than the rasterizer is unsupported for color-writing draws while occlusion queries count samples: the draw would count at the rasterizer's sample count instead of the depth target's");
        if (const auto refusal = DepthAnchorRefusal(context, state); !refusal.empty()) throw std::runtime_error("AGC graphics: a depth target with fewer samples than the rasterizer is unsupported for color-writing draws on a device that cannot expand the depth target's samples (" + refusal + ")");
    }
    timer.phase(PhaseValidate);
    const auto layoutStart = timer.profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    if (recipe != nullptr) plan.vertexInput = recipe->vertexInput;
    else planVertexInput(context, shaders, plan.vertexInput, plan.retainedVertexInput);
    timer.charge(PhaseVertex, layoutStart);
    static const bool noDrawResourceCache = std::getenv("APS5_NO_DRAW_RESOURCE_CACHE") != nullptr;
    static const bool noTextureCache = std::getenv("APS5_NO_TEXTURE_CACHE") != nullptr;
    static const bool trimKey = std::getenv("APS5_NO_DRAW_KEY_TRIM") == nullptr;
    plan.candidate = recipe == nullptr && !noDrawResourceCache && !noTextureCache && std::all_of(shaders.begin(), shaders.end(), [](const CompiledShader& shader) { return shader.program != nullptr && shader.program->PipelineVariantId() != 0; });
    plan.keyed = plan.candidate && !ShaderResources::NeverReusable(shaders);
    if (plan.keyed && !deferKey) {
        const auto keyStart = timer.profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        if (earlyKey != nullptr && KeyForDevice(*earlyKey, context.device)) {
            plan.contentKey = earlyKey;
            static const bool verify = std::getenv("APS5_VERIFY_EARLY_DRAW_KEY") != nullptr;
            if (verify) Require(*plan.contentKey == DrawResourceKey(context, shaders, state.color, static_cast<std::uint32_t>(state.colors.size()), draw.indexAddress, indexBytes, !trimKey), "the draw resource key made before the commit differs from the commit's");
        } else {
            auto& targetKey = scratchKey != nullptr ? *scratchKey : threadPlanContentKey();
            FillDrawResourceKey(context, shaders, state.color, static_cast<std::uint32_t>(state.colors.size()), draw.indexAddress, indexBytes, !trimKey, targetKey);
            plan.contentKey = &targetKey;
        }
        timer.charge(PhaseLookup, keyStart);
    }
    return plan;
}

}

struct PreparedDraw {
    VkDevice device = VK_NULL_HANDLE;
    std::vector<std::uint32_t> contentKey;
    std::optional<DrawPlan> plan;
    bool validateMemoized = false;
    bool validateHit = false;
    PreparedDraw() = default;
    PreparedDraw(const PreparedDraw&) = delete;
    PreparedDraw(PreparedDraw&&) = delete;
    PreparedDraw& operator=(const PreparedDraw&) = delete;
    PreparedDraw& operator=(PreparedDraw&&) = delete;
};

void PreparedDrawRelease::operator()(PreparedDraw* prepared) const noexcept {
    delete prepared;
}

namespace {

struct PreparedDrawCounters {
    AgcDriver::ProfileCounter prepared;
    AgcDriver::ProfileCounter planned;
    AgcDriver::ProfileCounter failed;
    AgcDriver::ProfileCounter planNs;
    AgcDriver::ProfileCounter used;
    AgcDriver::ProfileCounter otherDevice;
    AgcDriver::ProfileCounter inlinePlans;
    AgcDriver::ProfileCounter inlinePlanNs;
};

PreparedDrawCounters& preparedDrawCounters() {
    static PreparedDrawCounters counters;
    return counters;
}

bool timePlans() {
    static const bool timed = std::getenv("APS5_PROFILE_DRAW") != nullptr || std::getenv("APS5_PIPELINE_STATS") != nullptr;
    return timed;
}

std::uint64_t planNsSince(std::chrono::steady_clock::time_point start) {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
}

std::vector<std::uint32_t> drawContentKey(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders) {
    if (!EarlyDrawKeys() || shaders.empty() || std::any_of(shaders.begin(), shaders.end(), [](const CompiledShader& shader) { return shader.program == nullptr; })) return {};
    static const bool trimKey = std::getenv("APS5_NO_DRAW_KEY_TRIM") == nullptr;
    const auto indexBytes = static_cast<std::uint64_t>(draw.GuestIndexCount()) * draw.indexSize;
    return DrawResourceKey(context, shaders, state.color, static_cast<std::uint32_t>(state.colors.size()), draw.indexAddress, indexBytes, !trimKey);
}

const PreparedDraw* preparedFor(const Context& context, const PreparedDraw* prepared) {
    if (prepared == nullptr || prepared->device == context.device) return prepared;
    if (prepared->plan.has_value()) preparedDrawCounters().otherDevice.Add();
    return nullptr;
}

const DrawPlan& takePlan(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, const PreparedDraw* prepared, std::optional<DrawPlan>& inlinePlan, DrawOutcome& outcome, DrawTimer& timer) {
    auto& counters = preparedDrawCounters();
    if (prepared != nullptr && prepared->plan.has_value() && sameDrawOverride(prepared->plan->renderOverride, CurrentRenderOverride())) {
        counters.used.Add();
        static const bool verifyKey = std::getenv("APS5_VERIFY_EARLY_DRAW_KEY") != nullptr;
        if (verifyKey && prepared->plan->contentKey != nullptr) Require(*prepared->plan->contentKey == drawContentKey(context, state, draw, shaders), "the draw resource key made before the commit differs from the commit's");
        outcome.validateMemoized = prepared->validateMemoized;
        outcome.validateHit = prepared->validateHit;
        return *prepared->plan;
    }
    const auto* earlyKey = prepared != nullptr && !prepared->contentKey.empty() ? &prepared->contentKey : nullptr;
    counters.inlinePlans.Add();
    if (!timePlans()) return inlinePlan.emplace(planDraw(context, state, draw, shaders, nullptr, outcome, timer, earlyKey));
    const auto start = std::chrono::steady_clock::now();
    inlinePlan.emplace(planDraw(context, state, draw, shaders, nullptr, outcome, timer, earlyKey));
    counters.inlinePlanNs.Add(planNsSince(start));
    return *inlinePlan;
}

}

PreparedDrawPtr PrepareDraw(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, bool plan) {
    PreparedDrawPtr prepared(new PreparedDraw);
    prepared->device = context.device;
    preparedDrawCounters().prepared.Add();
    if (plan) {
        auto& counters = preparedDrawCounters();
        const bool timed = timePlans();
        const auto start = timed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        DrawOutcome outcome;
        DrawTimer timer(false);
        try {
            prepared->plan.emplace(planDraw(context, state, draw, shaders, nullptr, outcome, timer, nullptr, &prepared->contentKey, !EarlyDrawKeys()));
            prepared->validateMemoized = outcome.validateMemoized;
            prepared->validateHit = outcome.validateHit;
            counters.planned.Add();
            if (timed) counters.planNs.Add(planNsSince(start));
        } catch (const std::exception&) {
            prepared->plan.reset();
            counters.failed.Add();
        }
    }
    if (!prepared->plan.has_value()) prepared->contentKey = drawContentKey(context, state, draw, shaders);
    return prepared;
}

void SetPreparedDrawDeviceForTest(PreparedDraw& prepared, VkDevice device) {
    prepared.device = device;
}

void SetPreparedDrawContentKeyForTest(PreparedDraw& prepared, std::vector<std::uint32_t> key) {
    prepared.contentKey = std::move(key);
}

const std::vector<std::uint32_t>* PreparedDrawContentKeyForTest(const PreparedDraw& prepared) {
    return prepared.plan.has_value() ? prepared.plan->contentKey : nullptr;
}

std::vector<std::uint32_t> CommitterContentKeyForTest(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders) {
    return committerContentKey(context, state, shaders, draw.indexAddress, static_cast<std::uint64_t>(draw.GuestIndexCount()) * draw.indexSize);
}

PreparedDrawCounts TakePreparedDrawCounts() {
    auto& counters = preparedDrawCounters();
    PreparedDrawCounts counts;
    counts.prepared = counters.prepared.Take();
    counts.planned = counters.planned.Take();
    counts.failed = counters.failed.Take();
    counts.planNs = counters.planNs.Take();
    counts.used = counters.used.Take();
    counts.otherDevice = counters.otherDevice.Take();
    counts.inlinePlans = counters.inlinePlans.Take();
    counts.inlinePlanNs = counters.inlinePlanNs.Take();
    return counts;
}

namespace {

bool VerifyDrawPlan() {
    static const bool verify = std::getenv("APS5_VERIFY_DRAW_PLAN") != nullptr;
    return verify;
}

enum class PlanSource : std::size_t { Prepared, Inline, Count };
enum class PlanCheck : std::size_t { Selected, Taken, AfterRecordWork, Count };

struct DrawPlanVerifyCounters {
    std::array<std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(PlanSource::Count)>, static_cast<std::size_t>(PlanCheck::Count)> counts{};
    std::atomic<std::int64_t> lastReportNs{0};
};

DrawPlanVerifyCounters& drawPlanVerifyCounters() {
    static DrawPlanVerifyCounters counters;
    return counters;
}

std::uint64_t drawPlanVerifyCount(PlanCheck check, PlanSource source) {
    return drawPlanVerifyCounters().counts[static_cast<std::size_t>(check)][static_cast<std::size_t>(source)].load(std::memory_order_relaxed);
}

void reportDrawPlanVerify() {
    auto& counters = drawPlanVerifyCounters();
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto last = counters.lastReportNs.load(std::memory_order_relaxed);
    if (last != 0 && now - last < 10'000'000'000) return;
    if (!counters.lastReportNs.compare_exchange_strong(last, now, std::memory_order_relaxed)) return;
    const auto count = [](PlanCheck check, PlanSource source) { return static_cast<unsigned long long>(drawPlanVerifyCount(check, source)); };
    AgcDriver::ProfilePrint_nid_no_patch("[verify-draw-plan] since start: plans selected %llu prepared, %llu inline; equal to a plan built when the draw took it %llu prepared, %llu inline; equal to a plan built after the draw's record-time work %llu prepared, %llu inline (draws that return before their record-time work ends get only the first check)\n", count(PlanCheck::Selected, PlanSource::Prepared), count(PlanCheck::Selected, PlanSource::Inline), count(PlanCheck::Taken, PlanSource::Prepared), count(PlanCheck::Taken, PlanSource::Inline), count(PlanCheck::AfterRecordWork, PlanSource::Prepared), count(PlanCheck::AfterRecordWork, PlanSource::Inline));
}

void notePlanCheck(PlanCheck check, PlanSource source) {
    drawPlanVerifyCounters().counts[static_cast<std::size_t>(check)][static_cast<std::size_t>(source)].fetch_add(1, std::memory_order_relaxed);
    if (check != PlanCheck::Selected) reportDrawPlanVerify();
}

void requireDrawPlanRepeats(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, const DrawPlan& plan, const char* differs) {
    DrawOutcome scratch;
    DrawTimer scratchTimer(false);
    ResourceCache::Key againKey;
    const auto again = planDraw(context, state, draw, shaders, nullptr, scratch, scratchTimer, nullptr, &againKey);
    const auto sameBinding = [](const VkVertexInputBindingDescription& a, const VkVertexInputBindingDescription& b) { return a.binding == b.binding && a.stride == b.stride && a.inputRate == b.inputRate; };
    const auto sameAttribute = [](const VkVertexInputAttributeDescription& a, const VkVertexInputAttributeDescription& b) { return a.location == b.location && a.binding == b.binding && a.format == b.format && a.offset == b.offset; };
    const auto& layout = plan.VertexLayout();
    const auto& repeated = again.VertexLayout();
    const bool sameContentKey = (plan.keyed && plan.contentKey == nullptr) || (again.contentKey == nullptr && plan.contentKey == nullptr) || (again.contentKey != nullptr && plan.contentKey != nullptr && *again.contentKey == *plan.contentKey);
    Require(again.nothing == plan.nothing && again.indexBytes == plan.indexBytes && again.fragmentOutputs == plan.fragmentOutputs && again.shaderStages == plan.shaderStages && again.meshGroups == plan.meshGroups && again.meshLayers == plan.meshLayers && again.meshLayerStride == plan.meshLayerStride && again.candidate == plan.candidate && again.keyed == plan.keyed && sameContentKey && std::ranges::equal(repeated.bindings, layout.bindings, sameBinding) && std::ranges::equal(repeated.attributes, layout.attributes, sameAttribute), std::string("APS5_VERIFY_DRAW_PLAN: ") + differs);
}

void requireDrawPlanTaken(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, const DrawPlan& plan, PlanSource source) {
    notePlanCheck(PlanCheck::Selected, source);
    requireDrawPlanRepeats(context, state, draw, shaders, plan, "the plan the draw took differs from a plan built for the draw when it took it");
    notePlanCheck(PlanCheck::Taken, source);
}

void requireDrawPlanAfterRecordWork(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, const DrawPlan& plan, PlanSource source) {
    requireDrawPlanRepeats(context, state, draw, shaders, plan, "a plan built after the draw's record-time work differs from the plan the draw took, so that work changed what the plan depends on");
    notePlanCheck(PlanCheck::AfterRecordWork, source);
}

}

DrawPlanVerifyCounts ReadDrawPlanVerifyCounts() {
    DrawPlanVerifyCounts counts;
    counts.selectedPrepared = drawPlanVerifyCount(PlanCheck::Selected, PlanSource::Prepared);
    counts.selectedInline = drawPlanVerifyCount(PlanCheck::Selected, PlanSource::Inline);
    counts.takenPrepared = drawPlanVerifyCount(PlanCheck::Taken, PlanSource::Prepared);
    counts.takenInline = drawPlanVerifyCount(PlanCheck::Taken, PlanSource::Inline);
    counts.afterRecordWorkPrepared = drawPlanVerifyCount(PlanCheck::AfterRecordWork, PlanSource::Prepared);
    counts.afterRecordWorkInline = drawPlanVerifyCount(PlanCheck::AfterRecordWork, PlanSource::Inline);
    return counts;
}

namespace {

DrawInputs prepareDrawInputs(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, const DrawPlan& drawPlan, DrawTimer& timer, PerformanceTimer& timing, const std::function<bool()>& deviceCurrent) {
    DrawInputs inputs;
    inputs.vertexOffset = draw.firstVertex;
    bool baseClamped = false;
    const auto reads = draw.indirect ? std::numeric_limits<std::uint64_t>::max() : static_cast<std::uint64_t>(draw.indexCount) * draw.instanceCount;
    inputs.indexBytes = drawPlan.indexBytes;
    inputs.fragmentOutputs = drawPlan.fragmentOutputs;
    inputs.shaderStages = drawPlan.shaderStages;
    inputs.meshGroups = drawPlan.meshGroups;
    inputs.meshLayers = drawPlan.meshLayers;
    inputs.meshLayerStride = drawPlan.meshLayerStride;
    inputs.vertexInput = drawPlan.vertexInput;
    inputs.retainedVertexInput = drawPlan.retainedVertexInput;
    const auto* args = draw.indirect ? &*draw.indirect : nullptr;
    const auto& vertexAttributes = shaders.front().program->vertexAttributes;
    const bool needsResolvedVertexIndex = std::ranges::any_of(vertexAttributes, VertexFetchNeedsResolvedIndex);
    const bool strideZeroIndexSensitive = std::ranges::any_of(vertexAttributes, ZeroStrideSelect1Fetch);
    const auto indexBytes = inputs.indexBytes;
    if (draw.indexed) GuestMemory::CheckRange(reinterpret_cast<const void*>(draw.indexAddress), static_cast<std::size_t>(indexBytes), draw.indexSize);
    APS5_LOG_CHARS_OUT_DEBUG("Index buffer range OK");
    if (draw.indexed) RequireNoMultisampleTarget(draw.indexAddress, static_cast<std::size_t>(indexBytes), "an index buffer read", DepthReadCause::Reuse);
    const bool partialWriteWithLateKill = state.pixelKill && !state.pixelEarlyZ && std::ranges::any_of(state.colors, [](const ColorTarget& color) { return color.partialWriteMask != 0; });
    const bool sampleMaskAfterEarlyTests = SampleMaskAfterEarlyTests(context, state, shaders);
    inputs.shaderCountsSamples = ShadersCountSamples(shaders);
    if (inputs.shaderCountsSamples) inputs.countingProgram = std::ranges::find(shaders, ShaderRecompiler::ShaderStage::Fragment, &CompiledShader::stage)->codeAddress;
    const auto requireCompatibleSampleCounting = [&] {
        if (!inputs.shaderCountsSamples && !partialWriteWithLateKill && !sampleMaskAfterEarlyTests) return;
        const auto* recorder = Recorder::Active();
        if (recorder == nullptr || !recorder->CountsDraw(state.countsSamples)) return;
        Require(!inputs.shaderCountsSamples || state.samples == 1u, "a partial write of a packed color target that merges inside the pixel shader and kills pixels under late tests cannot be drawn to a multisampled target while occlusion queries count samples: a merge into a multisampled target runs the pixel shader once per sample, and the shader sample counter's count of those invocations is not verified against the occlusion queries");
        Require(!inputs.shaderCountsSamples || std::ranges::none_of(state.colors, [](const ColorTarget& color) { return color.coverageSamples > 1u; }), "a partial write of a packed color target that merges inside the pixel shader and kills pixels under late tests cannot be drawn to a color target with several coverage samples while occlusion queries count samples: the shader sample counter counts surviving invocations, not covered samples");
        Require((!inputs.shaderCountsSamples && !partialWriteWithLateKill) || (inputs.shaderCountsSamples && recorder->CountsShaderSamples()), "a partial write of a packed color target merges inside the pixel shader after early depth and stencil tests, so a shader that kills pixels under late tests counts its own samples while occlusion queries count samples, which needs the device's shader sample counter and the GPU occlusion counter");
        Require(!sampleMaskAfterEarlyTests, "a sample mask applied in the pixel shader, from a pixel program with early depth or stencil tests that writes memory, is unsupported while occlusion queries count samples: the early tests would count the masked pixels");
    };
    requireCompatibleSampleCounting();
    const auto waitForIndices = [&](std::size_t bytes) {
        if (!deviceCurrent || draw.indirect) return true;
        if (!Recorder::FlushDrawIndices(context.recorder, draw.indexAddress, bytes, deviceCurrent)) return false;
        requireCompatibleSampleCounting();
        return true;
    };
    const auto waitForPaddedIndices = [&](std::size_t bytes) { return draw.indexCount <= draw.indexLimit || waitForIndices(bytes); };
    timer.phase(PhaseValidate);
    timing.Mark("validate");
    inputs.maxIndex = draw.indexed ? 0u : draw.firstVertex + draw.indexCount - 1u;
    inputs.minIndex = draw.indexed ? 0u : draw.firstVertex;
    if (state.quadList || StripPatches(state, shaders)) {
        Require(!draw.indirect, state.quadList ? "indirect quad-list draw is unsupported" : "an indirect triangle strip through emulated barycentric patches is unsupported");
        Require(state.quadList || !draw.indexed || !state.primitiveRestart, "an indexed triangle strip with primitive restart through emulated barycentric patches is unsupported");
        const std::uint32_t primitives = state.quadList ? draw.indexCount / 4u : draw.indexCount >= 3u ? draw.indexCount - 2u : 0u;
        if (primitives == 0u || draw.instanceCount == 0u) {
            inputs.nothing = true;
            return inputs;
        }
        const std::uint32_t corners = state.quadList ? 6u : 3u;
        Require(primitives <= std::numeric_limits<std::uint32_t>::max() / corners, "expanded index count overflow");
        const std::uint32_t outputIndexCount = primitives * corners;
        const std::size_t expandedIndexBytes = static_cast<std::size_t>(outputIndexCount) * sizeof(std::uint32_t);
        Require(!draw.indexed || draw.indexCount <= draw.indexLimit || expandedIndexBytes <= MaxZeroPaddedIndexBytes, "an indexed draw past MAX_SIZE needs more zero indices than the driver supports");
        if (draw.indexed && !waitForPaddedIndices(static_cast<std::size_t>(indexBytes))) {
            inputs.result = DrawResult::RecorderLost;
            return inputs;
        }
        auto indexCopy = std::make_shared<Buffer>(context, expandedIndexBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        auto* outIndices = reinterpret_cast<std::uint32_t*>(indexCopy->Bytes().data());
        std::uint32_t maxIdx = 0;
        std::uint32_t minIdx = std::numeric_limits<std::uint32_t>::max();
        const bool lastProvoking = state.provokingVertexMode == VK_PROVOKING_VERTEX_MODE_LAST_VERTEX_EXT;
        const auto expand = [&](const auto& source) {
            for (std::uint32_t primitive = 0; primitive < primitives; ++primitive) {
                auto* out = outIndices + static_cast<std::size_t>(primitive) * corners;
                if (state.quadList) {
                    const auto i0 = source(primitive * 4u + 0u);
                    const auto i1 = source(primitive * 4u + 1u);
                    const auto i2 = source(primitive * 4u + 2u);
                    const auto i3 = source(primitive * 4u + 3u);
                    if (lastProvoking) {
                        out[0] = i0;
                        out[1] = i1;
                        out[2] = i3;
                        out[3] = i1;
                        out[4] = i2;
                        out[5] = i3;
                    } else {
                        out[0] = i0;
                        out[1] = i1;
                        out[2] = i2;
                        out[3] = i0;
                        out[4] = i2;
                        out[5] = i3;
                    }
                } else {
                    const std::uint32_t odd = primitive & 1u;
                    if (lastProvoking) {
                        out[0] = source(primitive + odd);
                        out[1] = source(primitive + 1u - odd);
                        out[2] = source(primitive + 2u);
                    } else {
                        out[0] = source(primitive);
                        out[1] = source(primitive + 1u + odd);
                        out[2] = source(primitive + 2u - odd);
                    }
                }
                for (std::uint32_t corner = 0; corner < corners; ++corner) {
                    maxIdx = std::max(maxIdx, out[corner]);
                    minIdx = std::min(minIdx, out[corner]);
                }
            }
        };
        if (draw.indexed) {
            GuestMemory::FlushGpuWrites(draw.indexAddress, static_cast<std::size_t>(indexBytes));
            GuestMemory::CheckRange(reinterpret_cast<const void*>(draw.indexAddress), static_cast<std::size_t>(indexBytes), draw.indexSize);
            const auto readIndex = [&](std::uint32_t idx) -> std::uint32_t {
                if (idx >= draw.indexLimit) return 0;
                if (draw.indexSize == 2) {
                    std::uint16_t v = 0;
                    GuestMemory::Read(draw.indexAddress + static_cast<std::uint64_t>(idx) * 2u, std::as_writable_bytes(std::span(&v, 1)), 2);
                    return v;
                } else {
                    std::uint32_t v = 0;
                    GuestMemory::Read(draw.indexAddress + static_cast<std::uint64_t>(idx) * 4u, std::as_writable_bytes(std::span(&v, 1)), 4);
                    return v;
                }
            };
            expand(readIndex);
            Require(IndexedVertexRangeFits(minIdx, maxIdx, draw.firstVertex), "indexed draw vertex range overflow");
            const auto& expandedAttributes = shaders.front().program->vertexAttributes;
            if (!state.stages.mesh && !state.primitiveRestart && !expandedAttributes.empty() && !ShadersWriteMemory(shaders) && !ShadersObserveVertexIndex(shaders) && ZeroFetchAllZeroPadded(expandedAttributes)) {
                if (const auto record = ZeroFetchBaseRecord(ZeroFetchVertex(expandedAttributes), minIdx, draw.firstVertex); record && ZeroFetchBasePastSlack(*record, maxIdx, draw.firstVertex)) {
                    std::fill(outIndices, outIndices + outputIndexCount, 0u);
                    minIdx = 0u;
                    maxIdx = 0u;
                    inputs.vertexOffset = *record;
                    baseClamped = true;
                }
            }
            Require(IndexedVertexRangeFits(minIdx, maxIdx, inputs.vertexOffset), "indexed draw vertex range overflow");
        } else {
            const std::uint32_t lastVertex = state.quadList ? primitives * 4u - 1u : primitives + 1u;
            Require(draw.firstVertex <= std::numeric_limits<std::uint32_t>::max() - lastVertex, "auto draw vertex range overflow");
            expand([](std::uint32_t idx) { return idx; });
        }
        inputs.maxIndex = draw.indexed ? maxIdx : maxIdx + draw.firstVertex;
        inputs.minIndex = draw.indexed ? minIdx : minIdx + draw.firstVertex;
        Require(inputs.maxIndex <= context.limits.maxDrawIndexedIndexValue, "index exceeds the device's indexed draw limit");
        PerformanceTrace::Transferred(TransferReason::DrawInput, expandedIndexBytes);
        inputs.indexHandle = indexCopy->Handle();
        inputs.indexOffset = 0;
        inputs.expandedIndexCount = outputIndexCount;
        inputs.indices = std::move(indexCopy);
        if (draw.indexed && draw.indexCount > draw.indexLimit) inputs.paddedIndexBytes = expandedIndexBytes;
    } else if (const bool compacts = draw.indexed && state.primitiveRestart && !context.primitiveListRestart && !state.stages.mesh && (state.topology == VK_PRIMITIVE_TOPOLOGY_POINT_LIST || state.topology == VK_PRIMITIVE_TOPOLOGY_LINE_LIST || state.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST); compacts || (draw.indexed && draw.indexCount > draw.indexLimit)) {
        const auto drawnBytes = static_cast<std::size_t>(draw.indexCount) * draw.indexSize;
        if (drawnBytes == 0) {
            inputs.nothing = true;
            return inputs;
        }
        if (!waitForPaddedIndices(static_cast<std::size_t>(indexBytes))) {
            inputs.result = DrawResult::RecorderLost;
            return inputs;
        }
        GuestMemory::FlushGpuWrites(draw.indexAddress, static_cast<std::size_t>(indexBytes));
        auto compacted = std::make_shared<Buffer>(context, drawnBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        const auto bytes = compacted->Bytes().first(drawnBytes);
        GuestMemory::Read(draw.indexAddress, bytes.first(static_cast<std::size_t>(indexBytes)), draw.indexSize);
        std::ranges::fill(bytes.subspan(static_cast<std::size_t>(indexBytes)), std::byte{0});
        PerformanceTrace::Transferred(TransferReason::DrawInput, static_cast<std::size_t>(indexBytes));
        const auto primitiveSize = !compacts ? 0u : state.topology == VK_PRIMITIVE_TOPOLOGY_POINT_LIST ? 1u : state.topology == VK_PRIMITIVE_TOPOLOGY_LINE_LIST ? 2u : 3u;
        const auto count = draw.indirect || !compacts ? draw.indexCount : CompactListRestart(bytes, draw.indexSize, primitiveSize);
        const auto kept = bytes.first(static_cast<std::size_t>(count) * draw.indexSize);
        const bool restartLeft = draw.indirect.has_value() || (!compacts && state.primitiveRestart);
        auto bounds = DrawIndexRange(kept, draw.indexSize, restartLeft);
        constexpr std::uint32_t ZeroFetchSlack = 0x10000u;
        const auto& restartAttributes = shaders.front().program->vertexAttributes;
        if (const auto zeroFrom = bounds && !restartAttributes.empty() ? ZeroFetchVertex(restartAttributes) : std::nullopt) {
            if (const auto clamp = ZeroFetchClampFor(zeroFrom, bounds->lowest, bounds->highest, draw.firstVertex, ZeroFetchSlack, !draw.indirect && !ShadersWriteMemory(shaders) && !ShadersObserveVertexIndex(shaders) && ZeroFetchAllZeroPadded(restartAttributes))) {
                bounds = ClampDrawIndices(kept, draw.indexSize, restartLeft, clamp->limit);
                inputs.vertexOffset = clamp->vertexOffset;
                baseClamped = clamp->baseRecord;
            }
        }
        if (!bounds) {
            inputs.nothing = true;
            return inputs;
        }
        Require(bounds->highest <= context.limits.maxDrawIndexedIndexValue, "index exceeds the device's indexed draw limit");
        inputs.maxIndex = bounds->highest;
        inputs.minIndex = bounds->lowest;
        inputs.indexCount = count;
        inputs.listRestartPrimitive = primitiveSize;
        inputs.indices = std::move(compacted);
        if (draw.indexCount > draw.indexLimit) inputs.paddedIndexBytes = drawnBytes;
        inputs.indexHandle = inputs.indices->Handle();
        inputs.indexOffset = 0;
    } else if (draw.indexed) {
        const bool listTopology = state.topology == VK_PRIMITIVE_TOPOLOGY_POINT_LIST || state.topology == VK_PRIMITIVE_TOPOLOGY_LINE_LIST || state.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        const bool skipRestart = state.primitiveRestart && (!listTopology || context.primitiveListRestart || state.stages.mesh);
        const auto use = draw.indexSize == 2 ? (skipRestart ? Recorder::SnapshotUse::Index16Restart : Recorder::SnapshotUse::Index16) : (skipRestart ? Recorder::SnapshotUse::Index32Restart : Recorder::SnapshotUse::Index32);
        const auto* behindWriter = needsResolvedVertexIndex || strideZeroIndexSensitive ? nullptr : InPlaceIndexBehindWriter(context, draw.indexAddress, static_cast<std::size_t>(indexBytes), draw.indexSize, static_cast<bool>(state.stages.mesh), skipRestart, draw.firstVertex);
        if (behindWriter == nullptr && !waitForIndices(static_cast<std::size_t>(indexBytes))) {
            inputs.result = DrawResult::RecorderLost;
            return inputs;
        }
        const auto* import = behindWriter != nullptr ? behindWriter : InPlaceDrawInput(context, draw.indexAddress, static_cast<std::size_t>(indexBytes), draw.indexSize, nullptr, static_cast<std::size_t>(indexBytes), reads);
        DrawInputCopy copy;
        if (import == nullptr) copy = CopyDrawInput(context, context.recorder, draw.indexAddress, static_cast<std::size_t>(indexBytes), draw.indexSize, use, 0, !BindsIndexCopy(state));
        else GuestMemory::CheckRange(reinterpret_cast<const void*>(draw.indexAddress), static_cast<std::size_t>(indexBytes), draw.indexSize);
        std::optional<std::uint32_t> highest;
        std::uint32_t lowest = 0;
        if (behindWriter != nullptr) {
            highest = draw.indexSize == 2 ? 0xffffu : std::numeric_limits<std::uint32_t>::max();
            inputs.indexInputBehindGpuWrite = true;
        } else if (import != nullptr) {
            const std::uint32_t largestIndex = draw.indexSize == 2 ? 0xffffu : std::numeric_limits<std::uint32_t>::max();
            if (shaders.front().program->vertexAttributes.empty() && !skipRestart && !state.stages.mesh && draw.indexCount != 0 && largestIndex <= context.limits.maxDrawIndexedIndexValue && draw.firstVertex <= std::numeric_limits<std::uint32_t>::max() - largestIndex) {
                highest = largestIndex;
                lowest = 0u;
            } else {
                const auto range = InPlaceIndexRange(*context.recorder, draw.indexAddress, static_cast<std::size_t>(indexBytes), draw.indexSize, skipRestart);
                highest = range.highest;
                lowest = range.lowest;
            }
        } else if (!copy.reused) {
            if (const auto bounds = DrawIndexRange(copy.buffer->Bytes().first(static_cast<std::size_t>(indexBytes)), draw.indexSize, skipRestart)) {
                highest = bounds->highest;
                lowest = bounds->lowest;
            }
            KeepDrawInput(context.recorder, draw.indexAddress, copy, use, skipRestart ? (highest ? *highest + 1u : 0u) : highest.value_or(0u), lowest);
        } else {
            lowest = copy.lowest;
            if (!skipRestart) highest = copy.derived;
            else if (copy.derived != 0) highest = copy.derived - 1u;
        }
        if (!highest) {
            inputs.nothing = true;
            return inputs;
        }
        constexpr std::uint32_t ZeroFetchSlack = 0x10000u;
        const auto& fetchAttributes = shaders.front().program->vertexAttributes;
        if (const auto zeroFrom = state.stages.mesh || fetchAttributes.empty() ? std::nullopt : ZeroFetchVertex(fetchAttributes)) {
            const bool allowBaseClamp = !draw.indirect && behindWriter == nullptr && !ShadersWriteMemory(shaders) && !ShadersObserveVertexIndex(shaders) && ZeroFetchAllZeroPadded(fetchAttributes);
            if (const auto clamp = ZeroFetchClampFor(zeroFrom, lowest, *highest, draw.firstVertex, ZeroFetchSlack, allowBaseClamp)) {
                GuestMemory::FlushGpuWrites(draw.indexAddress, static_cast<std::size_t>(indexBytes));
                auto clamped = std::make_shared<Buffer>(context, static_cast<std::size_t>(indexBytes), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
                const auto bytes = clamped->Bytes().first(static_cast<std::size_t>(indexBytes));
                GuestMemory::Read(draw.indexAddress, bytes, draw.indexSize);
                PerformanceTrace::Transferred(TransferReason::DrawInput, bytes.size());
                const auto clampedBounds = ClampDrawIndices(bytes, draw.indexSize, skipRestart, clamp->limit);
                import = nullptr;
                copy = DrawInputCopy{};
                copy.buffer = std::move(clamped);
                if (!clampedBounds) {
                    inputs.nothing = true;
                    return inputs;
                }
                highest = clampedBounds->highest;
                lowest = clampedBounds->lowest;
                inputs.vertexOffset = clamp->vertexOffset;
                baseClamped = clamp->baseRecord;
            }
        }
        if (args != nullptr && args->capturedRecords &&
            (*highest > context.limits.maxDrawIndexedIndexValue || args->vertexConstant > std::numeric_limits<std::uint32_t>::max() - *highest)) {
            inputs.result = DrawResult::NeedsIndividualRecords;
            return inputs;
        }
        Require(*highest <= context.limits.maxDrawIndexedIndexValue, "index exceeds the device's indexed draw limit");
        inputs.maxIndex = *highest;
        inputs.minIndex = lowest;
        if (skipRestart && state.stages.mesh) {
            const auto indexSpan = import != nullptr ? std::span<const std::byte>(reinterpret_cast<const std::byte*>(draw.indexAddress), static_cast<std::size_t>(indexBytes)) : copy.buffer->Bytes().first(static_cast<std::size_t>(indexBytes));
            const auto last = import != nullptr ? InPlaceIndexRange(*context.recorder, draw.indexAddress, static_cast<std::size_t>(indexBytes), draw.indexSize, false).highest : DrawIndexRange(indexSpan, draw.indexSize, false)->highest;
            const bool holdsRestart = last == (draw.indexSize == 2 ? 0xffffu : std::numeric_limits<std::uint32_t>::max());
            if (holdsRestart && !listTopology) {
                inputs.restartTable = MeshStripRestartTable(indexSpan, draw.indexSize, state.topology == VK_PRIMITIVE_TOPOLOGY_LINE_STRIP ? 2u : 3u);
            } else if (holdsRestart) {
                if (args != nullptr && args->capturedRecords) {
                    inputs.result = DrawResult::NeedsIndividualRecords;
                    return inputs;
                }
                inputs.listRestartPrimitive = state.topology == VK_PRIMITIVE_TOPOLOGY_POINT_LIST ? 1u : state.topology == VK_PRIMITIVE_TOPOLOGY_LINE_LIST ? 2u : 3u;
                if (args == nullptr) {
                    inputs.restartTable = MeshListRestartTable(indexSpan, draw.indexSize, inputs.listRestartPrimitive);
                    if (inputs.restartTable.empty()) {
                        inputs.listRestartPrimitive = 0;
                    } else if (inputs.restartTable.front() == 0u) {
                        inputs.nothing = true;
                        return inputs;
                    }
                }
            }
        }
        if (import != nullptr) {
            inputs.indexHandle = import->buffer;
            inputs.indexOffset = HostImportOffset(*import, draw.indexAddress);
            inputs.inPlaceReads.emplace_back(draw.indexAddress, draw.indexAddress + indexBytes);
        } else {
            inputs.indices = std::move(copy.buffer);
            inputs.indexHandle = inputs.indices->Handle();
        }
    }
    APS5_LOG_CHARS_OUT_DEBUG("Index validation OK");
    timing.Mark("index_upload");
    const auto& attributes = vertexAttributes;
    const bool wholeRange = args != nullptr || inputs.indexInputBehindGpuWrite;
    if (wholeRange && needsResolvedVertexIndex) {
        inputs.result = DrawResult::NeedsIndividualRecords;
        return inputs;
    }
    inputs.vertexOffsets.assign(attributes.size(), 0);
    inputs.vertexHandles.reserve(attributes.size());
    // An indexed draw's vertex offset moves every fetch: the copy must reach the last one.
    if (draw.indexed) {
        const auto offset = static_cast<std::int64_t>(static_cast<std::int32_t>(inputs.vertexOffset));
        Require(static_cast<std::int64_t>(inputs.minIndex) + offset >= 0 && static_cast<std::int64_t>(inputs.maxIndex) + offset <= std::numeric_limits<std::uint32_t>::max(), "indexed draw vertex range overflow");
        inputs.maxIndex += inputs.vertexOffset;
        inputs.minIndex += inputs.vertexOffset;
    }
    const VertexPlanLease planLease;
    auto& fetches = planLease->fetches;
    auto& fetchValid = planLease->fetchValid;
    auto& fetchOf = planLease->fetchOf;
    auto& zeroed = planLease->zeroed;
    auto& fetchLimit = planLease->fetchLimit;
    auto& fetchBindingEnd = planLease->fetchBindingEnd;
    fetches.reserve(attributes.size());
    fetchValid.reserve(attributes.size());
    fetchLimit.reserve(attributes.size());
    fetchBindingEnd.reserve(attributes.size());
    fetchOf.assign(attributes.size(), 0);
    zeroed.resize(attributes.size());
    const auto zeroIndex = args == nullptr ? inputs.minIndex : 0u;
    ValidateVertexAddressesAt(attributes, zeroIndex);
    if (VertexInputNeedsPerDrawLayout(attributes, zeroIndex)) {
        inputs.retainedVertexInput = nullptr;
        inputs.vertexInput = BuildVertexInputLayout(context, attributes, zeroIndex);
    }
    const auto& layout = inputs.VertexLayout();
    for (std::size_t i = 0; i < attributes.size(); ++i) {
        const auto& attribute = attributes[i];
        const auto described = std::find_if(layout.attributes.begin(), layout.attributes.end(), [&](const auto& entry) { return entry.location == attribute.location; });
        Require(described != layout.attributes.end(), "vertex attribute missing from its input layout");
        if (VertexFetchUsesZeroBuffer(attribute, zeroIndex)) {
            zeroed[i] = zeroVertexBuffer(context, ZeroVertexFormat(attribute).bytes);
            continue;
        }
        const auto narrow = DecodeVertexFormat(attribute);
        const std::size_t widened = described->format == narrow.format ? 0u : VertexReadBytes(attribute, described->format) - narrow.bytes;
        if (NullVertexDescriptor(attribute)) {
            zeroed[i] = zeroVertexBuffer(context, narrow.bytes + widened);
            continue;
        }
        // An indirect draw's counts are unknown here: the descriptor's whole range is copied.
        const auto bytes = (wholeRange ? VertexBufferExtent(attribute) : VertexBufferReadSize(attribute, inputs.maxIndex, draw.instanceCount, draw.firstInstance, zeroIndex)) + widened;
        const auto& fields = attribute.resource.fields;
        const auto stride = (fields[1] >> 16u) & 0x3fffu;
        const auto recordBytes = static_cast<std::uint64_t>(fields[2]) * stride;
        const auto select = VertexBufferOutOfBoundsSelect(attribute);
        const auto validBytes = stride != 0 && select == 0u ? std::min(recordBytes, static_cast<std::uint64_t>(bytes)) : static_cast<std::uint64_t>(bytes);
        const auto address = fields[0] | (static_cast<std::uint64_t>(fields[1] & 0xffffu) << 32u);
        const auto firstByte = !wholeRange ? VertexBufferReadOffset(attribute, draw.indexed ? inputs.minIndex : draw.firstVertex, draw.firstInstance) : 0;
        const bool zeroPaddedVertex = baseClamped && attribute.fetchIndex == 0 && stride != 0;
        const bool aliasesTarget = VertexFetchAliasesTarget(address, bytes, firstByte, zeroPaddedVertex, state.hasColorTarget, state.color.MemoryAddress(), state.color.bytes);
        if (aliasesTarget && args != nullptr && args->capturedRecords) {
            inputs.result = DrawResult::NeedsIndividualRecords;
            return inputs;
        }
        Require(!aliasesTarget, "vertex buffer aliases the render target");
        const auto bindingBytes = VertexBindingBytes(bytes, stride);
        Require(bindingBytes <= std::numeric_limits<std::uint64_t>::max() - address, "vertex binding range overflow");
        fetchOf[i] = fetches.size();
        fetches.push_back({address, address + bytes, stride, attribute.fetchIndex, DecodeVertexFormat(attribute).alignment});
        fetchValid.push_back(static_cast<std::size_t>(validBytes));
        fetchLimit.push_back(args == nullptr ? std::max<std::uint64_t>(VertexDescriptorEnd(attribute, widened), address + bytes) : address + bytes);
        fetchBindingEnd.push_back(address + bindingBytes);
    }
    const auto soloFetches = SoloZeroPaddedFetchIndices(fetches, fetchValid, fetchBindingEnd);
    auto& isSolo = planLease->isSolo;
    auto& plannedFetches = planLease->plannedFetches;
    auto& plannedOf = planLease->plannedOf;
    isSolo.assign(fetches.size(), false);
    for (const auto f : soloFetches) isSolo[f] = true;
    plannedFetches.reserve(fetches.size());
    plannedOf.assign(fetches.size(), 0);
    for (std::size_t f = 0; f < fetches.size(); ++f) {
        if (isSolo[f]) continue;
        plannedOf[f] = plannedFetches.size();
        plannedFetches.push_back(fetches[f]);
    }
    const auto plan = PlanVertexCopies(plannedFetches);
    const auto rangeFrom = !wholeRange && !state.stages.mesh ? VertexCopyStarts(plan, plannedFetches, inputs.minIndex, draw.firstInstance) : std::vector<std::size_t>(plan.copies.size(), 0);
    auto& rangeLimit = planLease->rangeLimit;
    auto& rangeBindingEnd = planLease->rangeBindingEnd;
    rangeLimit.assign(plan.copies.size(), std::numeric_limits<std::uint64_t>::max());
    rangeBindingEnd.assign(plan.copies.size(), 0);
    for (std::size_t f = 0; f < fetches.size(); ++f) {
        if (isSolo[f]) continue;
        const auto range = plan.copyOf[plannedOf[f]];
        rangeLimit[range] = std::min(rangeLimit[range], fetchLimit[f]);
        rangeBindingEnd[range] = std::max(rangeBindingEnd[range], fetchBindingEnd[f]);
    }
    auto& rangeHandles = planLease->rangeHandles;
    auto& rangeOffsets = planLease->rangeOffsets;
    rangeHandles.reserve(plan.copies.size());
    rangeOffsets.reserve(plan.copies.size());
    for (std::size_t range = 0; range < plan.copies.size(); ++range) {
        const auto [begin, end] = plan.copies[range];
        const auto bytes = static_cast<std::size_t>(end - begin);
        const auto bindingBytes = static_cast<std::size_t>(rangeBindingEnd[range] - begin);
        const auto* source = reinterpret_cast<const void*>(begin);
        if (args != nullptr && args->capturedRecords) {
            if (!GuestMemory::Accessible(source, bytes)) {
                inputs.result = DrawResult::NeedsIndividualRecords;
                return inputs;
            }
        } else GuestMemory::CheckRange(source, bytes, 1);
        RequireNoMultisampleTarget(begin, bytes, "a vertex buffer read", DepthReadCause::Reuse);
        const auto bindingLimit = VertexCopyGrowEnd(state, end, rangeBindingEnd[range]);
        const bool safeBindingTail = bindingLimit == rangeBindingEnd[range] && (bindingBytes == bytes || GuestMemory::Accessible(source, bindingBytes));
        if (safeBindingTail) {
            if (const auto* import = InPlaceDrawInput(context, begin, bytes, plan.alignments[range], &inputs.vertexInputBehindGpuWrite, bytes - std::min(rangeFrom[range], bytes), reads, bindingBytes)) {
                rangeHandles.push_back(import->buffer);
                rangeOffsets.push_back(HostImportOffset(*import, begin));
                inputs.inPlaceReads.emplace_back(begin, end);
                continue;
            }
        }
        const auto limit = VertexCopyGrowEnd(state, end, rangeLimit[range]);
        auto copy = CopyDrawInput(context, context.recorder, begin, bytes, 1, Recorder::SnapshotUse::Vertex, rangeFrom[range], false, static_cast<std::size_t>(limit - begin), bindingBytes);
        KeepDrawInput(context.recorder, begin, copy, Recorder::SnapshotUse::Vertex, 0);
        rangeHandles.push_back(copy.buffer->Handle());
        rangeOffsets.push_back(0);
        inputs.vertexBuffers.push_back(std::move(copy.buffer));
    }
    std::vector<VkBuffer> soloHandles(fetches.size(), VK_NULL_HANDLE);
    for (const auto f : soloFetches) {
        const auto begin = fetches[f].begin;
        const auto bytes = static_cast<std::size_t>(std::max(fetches[f].end, fetchBindingEnd[f]) - begin);
        auto copy = CopyZeroPaddedDrawInput(context, begin, bytes, fetchValid[f], fetches[f].stride);
        soloHandles[f] = copy.buffer->Handle();
        inputs.vertexBuffers.push_back(std::move(copy.buffer));
    }
    for (std::size_t i = 0; i < attributes.size(); ++i) {
        if (zeroed[i] != nullptr) {
            inputs.vertexHandles.push_back(zeroed[i]->Handle());
            inputs.vertexOffsets[i] = 0;
            inputs.vertexBuffers.push_back(std::move(zeroed[i]));
            continue;
        }
        const auto f = fetchOf[i];
        if (isSolo[f]) {
            inputs.vertexHandles.push_back(soloHandles[f]);
            inputs.vertexOffsets[i] = 0;
            continue;
        }
        const auto j = plannedOf[f];
        inputs.vertexHandles.push_back(rangeHandles[plan.copyOf[j]]);
        inputs.vertexOffsets[i] = rangeOffsets[plan.copyOf[j]] + plan.offsets[j];
    }
    timer.phase(PhaseVertex);
    timing.Mark("vertex_upload");
    return inputs;
}

// The resident-target proof of one attachment (StorageTexture::Refresh: FlushPending, CollectWrites
// over the target's pages, the DCC key scan of TextureClearKeys, then UnchangedSince), with the
// [draws] target-lookup accounting. `lookup` makes (or finds) the image; DrawWithRecipe refreshes
// the stored object instead.
bool materializeMipClear(const Context& context, const ColorTarget& color, std::shared_ptr<StorageTexture>& resident) {
    if (color.dccAddress == 0 || color.mipCount <= 1 || color.mipTail) return false;
    const auto keyCount = std::max<std::size_t>(colorKeyCount(color, color.bytes), 1u);
    const auto landed = LandedDccKeys(color.dccAddress, color.bytes, keyCount);
    DccKeys keys;
    bool verified;
    if (landed == DccKeys::Unreadable) {
        keys = CurrentDccKeys(color.dccAddress, color.bytes, keyCount);
        verified = false;
    } else {
        keys = landed;
        verified = true;
    }
    if (!IsDccClear(keys) || keys == DccKeys::ClearSingle || (keys == DccKeys::ClearRegister && color.elementBytes > 8u)) return false;
    RequireDccKeysWritable(color.dccAddress, color.bytes, keyCount);
    const auto texel = clearTexel(color, keys);
    if (resident != nullptr) {
        const char* refusal = nullptr;
        if (resident->ClearMip(texel, color.mip, verified, refusal)) {
            MarkDccUncompressed(context, color.dccAddress, color.bytes, keyCount);
            return true;
        }
        MarkDccUncompressed(context, color.dccAddress, color.bytes, keyCount);
    }
    StorageTexture::FlushPending(color.address, color.bytes, nullptr, "fast-clear materialization");
    writeTexels(color, texel);
    return true;
}

template<typename TLookup>
std::shared_ptr<StorageTexture> refreshResidentTarget(const Context& context, const State& state, const ColorTarget& color, DrawOutcome& outcome, bool profile, const TLookup& lookup) {
    const auto lookupStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const auto walkedBefore = profile ? GuestMemory::ThreadCollectedBytes() : 0;
    std::shared_ptr<StorageTexture> resident;
    const auto attempt = [&](const auto& step) {
        try {
            step();
        } catch (const std::exception& error) {
            resident = nullptr;
            static AgcDriver::Mutex reportMutex;
            static std::set<std::uint64_t> reported;
            std::lock_guard lock(reportMutex);
            if (reported.insert(color.address).second) std::fprintf(stderr, "[gpu] color target 0x%llx stays non-resident: %s\n", static_cast<unsigned long long>(color.address), error.what());
        }
    };
    attempt([&] {
        resident = lookup();
        if (resident != nullptr) resident->RequireDccKeysWritableForFirstWrite();
    });
    if (resident != nullptr) materializeCmaskClear(context, color, resident);
    if (resident != nullptr) attempt([&] { materializeRegisterClear(context, color, *resident); });
    if (resident != nullptr) materializeMipClear(context, color, resident);
    if (profile) {
        const auto lookupUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - lookupStart).count();
        ++outcome.targetLookups;
        if (lookupUs >= 1000.0) {
            ++outcome.slowLookups;
            outcome.slowLookupUs += lookupUs;
        }
        outcome.lookupUs += lookupUs;
        outcome.pagesWalked += (GuestMemory::ThreadCollectedBytes() - walkedBefore) / 4096;
        const bool fullScissor = state.scissor.offset.x <= 0 && state.scissor.offset.y <= 0 && state.scissor.extent.width >= color.extent.width && state.scissor.extent.height >= color.extent.height;
        ++(fullScissor ? outcome.fullScissorLookups : outcome.partialLookups);
    }
    return resident;
}

// A draw's resources (resolveDrawResources): the resource-cache template a recordable draw's
// stages repeat, or a fresh build.
struct ResolvedResources {
    std::shared_ptr<ShaderResources> resources;
    std::vector<ShaderResources::MovedBuffer> moved;
    const ResourceCache::Key* contentKey = nullptr;
    bool cacheable = false;
    const ShaderResources::BuildTiming* built = nullptr;
};

enum class AddressStages { None, ReadOnly, Storing };

AddressStages addressStages(std::span<const CompiledShader> shaders) {
    auto stages = AddressStages::None;
    for (const auto& shader : shaders) {
        if (shader.program == nullptr || std::none_of(shader.program->bindings.begin(), shader.program->bindings.end(), [](const ShaderRecompiler::DescriptorBinding& binding) { return binding.role == ShaderRecompiler::DescriptorRole::BdaPagetable; })) continue;
        if (ShaderStoresThroughAddresses(shader.program->spirv)) return AddressStages::Storing;
        stages = AddressStages::ReadOnly;
    }
    return stages;
}

bool verifyAddressDrawReuse() {
    static const bool verify = std::getenv("APS5_VERIFY_ADDRESS_DRAW_REUSE") != nullptr;
    return verify;
}

bool snapshotsInTable(std::span<const std::byte> table, std::span<const GuestMemorySnapshot> snapshots) {
    ShaderRecompiler::BdaAbi::Header header{};
    if (table.size() < sizeof(header)) return snapshots.empty();
    std::memcpy(&header, table.data(), sizeof(header));
    if (header.entryBytes != sizeof(ShaderRecompiler::BdaAbi::Range) || (table.size() - sizeof(header)) / sizeof(ShaderRecompiler::BdaAbi::Range) < header.count) return false;
    std::vector<ShaderRecompiler::BdaAbi::Range> ranges(header.count);
    if (!ranges.empty()) std::memcpy(ranges.data(), table.data() + sizeof(header), ranges.size() * sizeof(ranges.front()));
    return std::ranges::all_of(snapshots, [&](const GuestMemorySnapshot& snapshot) {
        auto at = snapshot.address;
        const auto end = snapshot.address + snapshot.bytes.size();
        for (const auto& range : ranges) {
            if (at >= end || range.begin > at) break;
            if (range.end > at && (range.permissions & ShaderRecompiler::BdaAbi::Read) != 0u) at = range.end;
        }
        return at >= end;
    });
}

bool snapshotsEqualMemory(std::span<const GuestMemorySnapshot> snapshots) {
    return std::ranges::all_of(snapshots, [](const GuestMemorySnapshot& snapshot) { return snapshot.bytes.empty() || std::memcmp(reinterpret_cast<const void*>(snapshot.address), snapshot.bytes.data(), snapshot.bytes.size()) == 0; });
}

void verifyServedSpace(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, std::span<const GuestMemorySnapshot> snapshots, std::uint64_t indexBytes, const ShaderResources& served) {
    const ShaderResources fresh(context, shaders, state.color, static_cast<std::uint32_t>(state.colors.size()), draw.indexAddress, static_cast<std::size_t>(indexBytes), snapshots);
    const auto servedTable = served.AddressTableBytes();
    const auto freshTable = fresh.AddressTableBytes();
    const char* what = !fresh.SpaceReuse() ? "space reuse" : !std::ranges::equal(servedTable, freshTable) ? "BDA table" : !snapshotsInTable(servedTable, snapshots) ? "snapshot ranges" : !snapshotsEqualMemory(snapshots) ? "snapshot bytes" : served.SampledTextures() != fresh.SampledTextures() ? "sampled textures" : served.StorageImages() != fresh.StorageImages() ? "storage images" : served.LayoutKey() != fresh.LayoutKey() || served.FragmentLayoutKey() != fresh.FragmentLayoutKey() ? "set layouts" : nullptr;
    addressDrawReuseVerifications().fetch_add(1, std::memory_order_relaxed);
    if (what == nullptr) return;
    char message[320];
    std::snprintf(message, sizeof(message), "APS5_VERIFY_ADDRESS_DRAW_REUSE: a served address-based draw hit disagrees with a fresh build or guest memory in its %s (BDA table %zu bytes served, %zu fresh; %zu / %zu sampled textures; %zu snapshots)", what, servedTable.size(), freshTable.size(), served.SampledTextures().size(), fresh.SampledTextures().size(), snapshots.size());
    throw std::runtime_error(message);
}

bool drawStagingEnabled() {
    static const bool disabled = std::getenv("APS5_NO_DRAW_STAGING") != nullptr;
    return !disabled;
}

ResolvedResources resolveDrawResources(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, std::span<const GuestMemorySnapshot> snapshots, std::uint64_t indexBytes, bool recordable, const DrawPlan& plan, DrawOutcome& outcome, DrawTimer& timer) {
    ResolvedResources resolved;
    APS5_LOG_CHARS_OUT_DEBUG("Creating ShaderResources");
    // A recordable draw whose stages' compiled content repeats an earlier one binds that build's
    // descriptor set when it is still valid (see ResourceCache; the dispatch path does the same).
    // Only recordable draws take part: a synchronous draw writes its resources back, which a shared
    // object must never do. Revalidate proves a hit by texture identity, which needs the texture
    // caches. Push constants still come from this draw's stages. APS5_NO_DRAW_RESOURCE_CACHE=1
    // builds every draw's resources as before.
    // The render target and index ranges stay out of the key (see DrawResourceKey); a hit repeats
    // the alias checks instead. Debug aid: APS5_NO_DRAW_KEY_TRIM=1 keys them as before.
    static const bool trimKey = std::getenv("APS5_NO_DRAW_KEY_TRIM") == nullptr;
    const bool candidate = recordable && plan.candidate;
    resolved.cacheable = recordable && plan.keyed;
    const auto address = candidate && !ShaderResources::SpaceReuseDisabled() ? addressStages(shaders) : AddressStages::None;
    std::optional<AddressDrawReuse> reuse;
    if (address == AddressStages::Storing) reuse = AddressDrawReuse::NotReadOnly;
    else if (address == AddressStages::ReadOnly && !resolved.cacheable) reuse = AddressDrawReuse::NotSpaceOnly;
    if (resolved.cacheable) {
        resolved.contentKey = plan.contentKey;
        if (resolved.contentKey == nullptr) {
            const auto keyStart = timer.profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            const auto& committerKey = committerContentKey(context, state, shaders, draw.indexAddress, indexBytes);
            resolved.contentKey = &committerKey;
            static const bool verify = std::getenv("APS5_VERIFY_EARLY_DRAW_KEY") != nullptr;
            if (verify) Require(committerKey == DrawResourceKey(context, shaders, state.color, static_cast<std::uint32_t>(state.colors.size()), draw.indexAddress, indexBytes, !trimKey), "the draw resource key the committer made late differs from a key made again for the draw");
            timer.charge(PhaseLookup, keyStart);
        }
        if (auto cached = SharedResourceCache().Find(*resolved.contentKey)) {
            const auto releaseSpace = [](ShaderResources* resources) { static_cast<void>(resources->ReleaseSpace()); };
            std::unique_ptr<ShaderResources, decltype(releaseSpace)> heldSpace(nullptr, releaseSpace);
            const bool counted = address == AddressStages::ReadOnly && cached->SpaceReuse();
            bool spaceHeld = !cached->SpaceReuse();
            bool inUse = false;
            if (!spaceHeld) {
                if (auto* active = Recorder::Active(); active != nullptr) {
                    GuestBufferMemory::ReleaseRetainedSpaces(active->Id(), active->CompletedThrough());
                    static_cast<void>(cached->ReleaseCompletedSpace(active->Id(), active->CompletedThrough()));
                }
                if (cached->SpaceHeld()) {
                    inUse = true;
                    reuse = AddressDrawReuse::InUse;
                } else if (!cached->RetakeSpace() && !rebaseSpace(*cached)) {
                    reuse = AddressDrawReuse::SpaceChanged;
                } else {
                    heldSpace.reset(cached.get());
                    if (!cached->AddressTableGuardCurrent()) {
                        reuse = AddressDrawReuse::SpaceChanged;
                        static_cast<void>(cached->ReleaseSpace());
                    } else {
                        completeSnapshotWrites(snapshots);
                        const auto service = cached->SnapshotsServedInPlace(snapshots);
                        spaceHeld = service == SnapshotService::Served;
                        if (!spaceHeld) {
                            reuse = service == SnapshotService::Partial ? AddressDrawReuse::PartialOverlap : service == SnapshotService::Changed ? AddressDrawReuse::SnapshotChanged : AddressDrawReuse::SnapshotOutside;
                            static_cast<void>(cached->ReleaseSpace());
                        }
                    }
                }
            }
            const bool valid = spaceHeld && cached->Revalidate(shaders);
            if (counted && spaceHeld && !valid) reuse = AddressDrawReuse::Revalidation;
            auto* recorder = Recorder::Active();
            std::optional<std::vector<ShaderResources::MovedBuffer>> moved;
            if (valid && recorder != nullptr) moved = cached->MovedReadOnlyBuffers(shaders, *recorder, &state.color);
            if (moved.has_value()) {
                if (trimKey) CheckBufferAliases(*cached, shaders, state.color, draw.indexAddress, indexBytes);
                if (counted && verifyAddressDrawReuse()) verifyServedSpace(context, state, draw, shaders, snapshots, indexBytes, *cached);
                static_cast<void>(heldSpace.release());
                resolved.resources = std::move(cached);
                resolved.moved = std::move(*moved);
                outcome.kind = KindTemplateHit;
                countCache(&DrawProfile::cacheHits);
                if (counted) reuse = AddressDrawReuse::Reused;
            } else if (valid || inUse) {
                if (valid && cached->SpaceReuse()) static_cast<void>(cached->ReleaseSpace());
                if (valid && counted) reuse = AddressDrawReuse::MovedBuffer;
                countCache(&DrawProfile::cacheMisses);
            } else {
                if (cached->SpaceReuse()) static_cast<void>(cached->ReleaseSpace());
                SharedResourceCache().Remove(*resolved.contentKey);
                countCache(&DrawProfile::cacheInvalidated);
            }
        }
    } else {
        countCache(&DrawProfile::uncacheable);
    }
    timer.phase(PhaseLookup);
    if (resolved.resources == nullptr) {
        resolved.resources = std::make_shared<ShaderResources>(context, shaders, state.color, static_cast<std::uint32_t>(state.colors.size()), draw.indexAddress, static_cast<std::size_t>(indexBytes), snapshots, recordable && drawStagingEnabled());
        resolved.built = &resolved.resources->Timing();
        outcome.addressBased = resolved.resources->HoldsLease();
        outcome.kind = outcome.addressBased ? KindBda : KindBuild;
        if (resolved.cacheable) countCache(&DrawProfile::cacheMisses);
        if (address == AddressStages::ReadOnly && !reuse.has_value()) reuse = resolved.resources->SpaceReuse() ? AddressDrawReuse::Built : AddressDrawReuse::NotSpaceOnly;
    }
    if (reuse.has_value()) countAddressDrawReuse(*reuse);
    timer.phase(PhaseResources);
    APS5_LOG_CHARS_OUT_DEBUG("ShaderResources created");
    return resolved;
}

// A GPU-side indirect draw's records (Draw's recorded path; a recipe draw has none) as recordDraw
// takes them: the arguments, how they are read, their host imports and, on the CPU path, the
// records read.
struct IndirectRecord {
    const Pm4::DrawParameters::IndirectDraw* args = nullptr;
    std::optional<IndirectDrawPath> path = IndirectDrawPath::Gpu;
    const HostImport* argumentImport = nullptr;
    const HostImport* countImport = nullptr;
    std::span<const Pm4::DrawArguments> records;
    double readMs = 0;
};

struct ResolvedIndirectRecord {
    std::uint32_t count = 0;
    std::uint32_t instances = 0;
    std::uint32_t first = 0;
    std::uint32_t vertexOffset = 0;
    std::uint32_t firstInstance = 0;
};

std::optional<ResolvedIndirectRecord> ResolveIndirectRecord(const Pm4::DrawParameters& draw, const DrawInputs& inputs, const Pm4::DrawParameters::IndirectDraw& args, const Pm4::DrawArguments& record) {
    using Rule = Pm4::DrawParameters::IndirectDraw::Rule;
    if (record.count == 0 || record.instances == 0) return std::nullopt;
    const auto firstInstance = args.instanceRule == Rule::InPlace ? record.firstInstance : args.instanceConstant;
    if (!draw.indexed) return ResolvedIndirectRecord{record.count, record.instances, args.vertexRule == Rule::InPlace ? record.firstVertexOrIndex : args.vertexConstant, 0u, firstInstance};
    const auto boundCount = inputs.indexCount.value_or(draw.indexCount);
    if (record.firstVertexOrIndex >= boundCount) return std::nullopt;
    return ResolvedIndirectRecord{std::min(record.count, boundCount - record.firstVertexOrIndex), record.instances, record.firstVertexOrIndex, args.vertexRule == Rule::InPlace ? record.vertexOffset : args.vertexConstant, firstInstance};
}

void CompactIndirectListRestart(const Context& context, const Pm4::DrawParameters& draw, DrawInputs& inputs, std::vector<Pm4::DrawArguments>& records) {
    const auto bound = inputs.indexCount.value_or(draw.indexCount);
    const auto raw = inputs.indices->Bytes();
    std::uint64_t total = 0;
    for (const auto& record : records) {
        if (record.count != 0 && record.instances != 0 && record.firstVertexOrIndex < bound) total += std::min(record.count, bound - record.firstVertexOrIndex);
    }
    Require(total <= std::numeric_limits<std::uint32_t>::max(), "indirect list restart index count overflow");
    auto compacted = std::make_shared<Buffer>(context, static_cast<std::size_t>(std::max<std::uint64_t>(total, 1u) * draw.indexSize), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    const auto out = compacted->Bytes();
    std::uint32_t cursor = 0;
    for (auto& record : records) {
        if (record.count == 0 || record.instances == 0 || record.firstVertexOrIndex >= bound) {
            record.count = 0;
            continue;
        }
        const auto count = std::min(record.count, bound - record.firstVertexOrIndex);
        const auto at = out.subspan(static_cast<std::size_t>(cursor) * draw.indexSize, static_cast<std::size_t>(count) * draw.indexSize);
        std::memcpy(at.data(), raw.data() + static_cast<std::size_t>(record.firstVertexOrIndex) * draw.indexSize, at.size());
        record.count = CompactListRestart(at, draw.indexSize, inputs.listRestartPrimitive);
        record.firstVertexOrIndex = cursor;
        cursor += record.count;
    }
    inputs.indexCount = cursor;
    inputs.indices = std::move(compacted);
    inputs.indexHandle = inputs.indices->Handle();
    inputs.indexOffset = 0;
}

void MeshIndirectListRestart(const Pm4::DrawParameters& draw, DrawInputs& inputs, std::vector<Pm4::DrawArguments>& records) {
    if (records.empty()) return;
    auto& record = records.front();
    const auto count = record.firstVertexOrIndex < draw.indexCount ? std::min(record.count, draw.indexCount - record.firstVertexOrIndex) : 0u;
    if (count == 0u) return;
    std::vector<std::byte> indices(static_cast<std::size_t>(count) * draw.indexSize);
    GuestMemory::Read(draw.indexAddress + static_cast<std::uint64_t>(record.firstVertexOrIndex) * draw.indexSize, indices, draw.indexSize);
    inputs.restartTable = MeshListRestartTable(indices, draw.indexSize, inputs.listRestartPrimitive);
    if (!inputs.restartTable.empty()) record.count = inputs.restartTable.front();
}

// The draw commands of one draw: the vertex and index buffer binds, then the direct draw, the
// GPU-side indirect draw from `argumentBuffer` or the CPU-read records with the driver's rules.
bool recordDrawCommandsImpl(const Context& context, VkCommandBuffer commands, const State& state, const Pm4::DrawParameters& draw, const DrawInputs& inputs, const IndirectRecord* indirect, VkBuffer argumentBuffer, VkDeviceSize argumentOffset, const DrawTraceContext* trace, std::uint32_t& subdraw, std::optional<std::uint32_t> pieceFirstIndex = std::nullopt, std::optional<std::uint32_t> vertexOffsetOverride = std::nullopt) {
    bool emitted = false;
    const auto vertexOffset = vertexOffsetOverride.value_or(inputs.vertexOffset);
    const auto recorded = [&](std::uint32_t index) {
        if (trace != nullptr && context.recorder != nullptr) {
            context.recorder->NoteDrawTraceToken(trace->token);
            CaptureTrace::Log("draw-recorded token=%llu batch=%llu submission=%llu queue=%u offset=%zu target=%llx subdraw=%u", static_cast<unsigned long long>(trace->token), static_cast<unsigned long long>(context.recorder->OpenBatchSerial()), static_cast<unsigned long long>(trace->submission), trace->queue, trace->offset, static_cast<unsigned long long>(trace->target), index);
        }
    };
    const auto* args = indirect != nullptr ? indirect->args : nullptr;
    if (state.stages.mesh && (args != nullptr || state.tessellationCapture != nullptr)) {
        CountVkDraw(VkDrawKind::Mesh);
        context.Function<PFN_vkCmdDrawMeshTasksIndirectEXT>("vkCmdDrawMeshTasksIndirectEXT")(commands, argumentBuffer, argumentOffset, 1, sizeof(VkDrawMeshTasksIndirectCommandEXT));
        recorded(subdraw++);
        emitted = true;
        return true;
    }
    if (state.stages.mesh) {
        APS5_LOG_OUT_DEBUG("vkCmdDrawMeshTasksEXT groups=%u instances=%u layers=%u", inputs.meshGroups, draw.instanceCount, inputs.meshLayers);
        CountVkDraw(VkDrawKind::Mesh);
        context.Function<PFN_vkCmdDrawMeshTasksEXT>("vkCmdDrawMeshTasksEXT")(commands, inputs.meshGroups, draw.instanceCount, inputs.meshLayers);
        recorded(subdraw++);
        emitted = true;
        return true;
    }
    if (!inputs.vertexHandles.empty()) context.Resolved(&DeviceFunctions::cmdBindVertexBuffers, "vkCmdBindVertexBuffers")(commands, 0, static_cast<std::uint32_t>(inputs.vertexHandles.size()), inputs.vertexHandles.data(), inputs.vertexOffsets.data());
    if (inputs.expandedIndexCount != 0u) {
        context.Resolved(&DeviceFunctions::cmdBindIndexBuffer, "vkCmdBindIndexBuffer")(commands, inputs.indexHandle, inputs.indexOffset, VK_INDEX_TYPE_UINT32);
        CountVkDraw(VkDrawKind::Indexed);
        context.Resolved(&DeviceFunctions::cmdDrawIndexed, "vkCmdDrawIndexed")(commands, inputs.expandedIndexCount, draw.instanceCount, 0, static_cast<std::int32_t>(vertexOffset), draw.firstInstance);
        emitted = true;
        return true;
    }
    if (draw.indexed) context.Resolved(&DeviceFunctions::cmdBindIndexBuffer, "vkCmdBindIndexBuffer")(commands, inputs.indexHandle, inputs.indexOffset, draw.indexSize == 2 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
    if (args == nullptr) {
        if (draw.indexed) {
            CountVkDraw(VkDrawKind::Indexed);
            context.Resolved(&DeviceFunctions::cmdDrawIndexed, "vkCmdDrawIndexed")(commands, pieceFirstIndex ? draw.indexCount : inputs.indexCount.value_or(draw.indexCount), draw.instanceCount, pieceFirstIndex.value_or(0u), static_cast<std::int32_t>(vertexOffset), draw.firstInstance);
            recorded(subdraw++);
            emitted = true;
        } else {
            CountVkDraw(VkDrawKind::Direct);
            context.Resolved(&DeviceFunctions::cmdDraw, "vkCmdDraw")(commands, draw.indexCount, draw.instanceCount, draw.firstVertex, draw.firstInstance);
            recorded(subdraw++);
            emitted = true;
        }
    } else if (indirect->path == IndirectDrawPath::Gpu) {
        emitted = true;
        if (args->countIndirect) {
            CountVkDraw(VkDrawKind::Indirect);
            if (draw.indexed) context.Function<PFN_vkCmdDrawIndexedIndirectCountKHR>("vkCmdDrawIndexedIndirectCountKHR")(commands, argumentBuffer, argumentOffset, indirect->countImport->buffer, HostImportOffset(*indirect->countImport, args->countAddress), args->count, args->stride);
            else context.Function<PFN_vkCmdDrawIndirectCountKHR>("vkCmdDrawIndirectCountKHR")(commands, argumentBuffer, argumentOffset, indirect->countImport->buffer, HostImportOffset(*indirect->countImport, args->countAddress), args->count, args->stride);
        } else if (args->count <= 1 || context.multiDrawIndirect) {
            CountVkDraw(VkDrawKind::Indirect);
            if (draw.indexed) context.Resolved(&DeviceFunctions::cmdDrawIndexedIndirect, "vkCmdDrawIndexedIndirect")(commands, argumentBuffer, argumentOffset, args->count, args->stride);
            else context.Resolved(&DeviceFunctions::cmdDrawIndirect, "vkCmdDrawIndirect")(commands, argumentBuffer, argumentOffset, args->count, args->stride);
        } else {
            for (std::uint32_t record = 0; record < args->count; ++record) {
                const auto offset = argumentOffset + static_cast<VkDeviceSize>(record) * args->stride;
                CountVkDraw(VkDrawKind::Indirect);
                if (draw.indexed) context.Resolved(&DeviceFunctions::cmdDrawIndexedIndirect, "vkCmdDrawIndexedIndirect")(commands, argumentBuffer, offset, 1, args->stride);
                else context.Resolved(&DeviceFunctions::cmdDrawIndirect, "vkCmdDrawIndirect")(commands, argumentBuffer, offset, 1, args->stride);
            }
        }
    } else {
        // The CPU-read records with the driver's rules: an InPlace dimension takes the record's
        // value, a Constant one (the CP writes nowhere) the constant.
        for (const auto& record : indirect->records) {
            const auto resolved = ResolveIndirectRecord(draw, inputs, *args, record);
            if (!resolved) continue;
            emitted = true;
            if (draw.indexed) {
                CountVkDraw(VkDrawKind::Indexed);
                context.Resolved(&DeviceFunctions::cmdDrawIndexed, "vkCmdDrawIndexed")(commands, resolved->count, resolved->instances, resolved->first, static_cast<std::int32_t>(resolved->vertexOffset), resolved->firstInstance);
            } else {
                CountVkDraw(VkDrawKind::Direct);
                context.Resolved(&DeviceFunctions::cmdDraw, "vkCmdDraw")(commands, resolved->count, resolved->instances, resolved->first, resolved->firstInstance);
            }
        }
    }
    return emitted;
}


void NoteGuestWorkIn(const Context& context, VkCommandBuffer commands) {
    if (context.recorder != nullptr && context.recorder->NoteGuestWork(commands)) return;
    static const bool reporting = LibcRunReportEnabled_nid_no_patch();
    if (reporting) NoteGuestWorkOnCommandBuffer(commands);
}

struct DrawNotes {
    bool pooled = false;
    bool sampled = false;
    bool guestWork = false;
    std::uint64_t countingProgram = 0;
};

void recordDrawCommands(const Context& context, VkCommandBuffer commands, const State& state, const Pm4::DrawParameters& draw, const DrawInputs& inputs, const IndirectRecord* indirect, VkBuffer argumentBuffer, VkDeviceSize argumentOffset, const DrawTraceContext* trace, std::uint32_t& subdraw, DrawNotes& notes, std::optional<std::uint32_t> pieceFirstIndex = std::nullopt, std::optional<std::uint32_t> vertexOffsetOverride = std::nullopt) {
    const bool shaderCounted = inputs.shaderCountsSamples && state.countsSamples;
    if (notes.pooled) {
        notes.sampled = true;
        notes.countingProgram = shaderCounted ? inputs.countingProgram : 0u;
    } else if (context.recorder != nullptr) {
        if (shaderCounted) context.recorder->NoteShaderCountedDraw(commands, inputs.countingProgram);
        else context.recorder->NoteSampledDraw(commands, state.countsSamples);
    }
    if (!recordDrawCommandsImpl(context, commands, state, draw, inputs, indirect, argumentBuffer, argumentOffset, trace, subdraw, pieceFirstIndex, vertexOffsetOverride)) return;
    notes.guestWork = true;
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> IndirectRecordViews(const Pm4::DrawParameters::IndirectDraw& args) {
    auto views = GuestViewsOf(args.arguments, static_cast<std::size_t>(args.RangeBytes()));
    if (args.countIndirect) {
        const auto count = GuestViewsOf(args.countAddress, sizeof(std::uint32_t));
        views.insert(views.end(), count.begin(), count.end());
    }
    return views;
}

bool RecordViewsOverlap(std::span<const std::pair<std::uint64_t, std::uint64_t>> views, std::uint64_t begin, std::uint64_t end) {
    return std::ranges::any_of(views, [&](const auto& view) { return begin < view.second && view.first < end; });
}

struct IndirectArgumentsPlan {
    bool snapshot = false;
    bool rewritten = false;
    bool NeedsGpuCommands() const { return rewritten && !snapshot; }
};

IndirectArgumentsPlan PlanIndirectArguments(Recorder* recorder, const IndirectRecord& indirect) {
    using Rule = Pm4::DrawParameters::IndirectDraw::Rule;
    const auto* args = indirect.args;
    const bool rewritten = args->vertexRule == Rule::Constant || args->instanceRule == Rule::Constant;
    const auto bytes = static_cast<std::size_t>(args->RangeBytes());
    const auto* source = reinterpret_cast<const std::byte*>(args->arguments);
    const auto writtenByRecordedWork = [&] { return std::ranges::any_of(GuestViewsOf(args->arguments, bytes), [](const auto& view) { return Recorder::SnapshotWriteOverlaps(view.first, static_cast<std::size_t>(view.second - view.first)); }); };
    const bool snapshot = !args->countIndirect && bytes != 0 && !writtenByRecordedWork() && (recorder == nullptr || recorder->PendingLeaseSerial(args->arguments, bytes) == 0) && GuestMemory::Accessible(source, bytes, false);
    return {snapshot, rewritten};
}

// The GPU-side records of an indirect draw, recorded outside the render pass: the stores that
// produced them (a dispatch in place, a fill, the host) precede the indirect read, as for
// DISPATCH_INDIRECT; a Constant dimension is rewritten in a scratch copy (vkCmdDrawIndirect reads
// the record's dword as the first vertex / instance, and the constant is what the fixed-function
// fetch must start at). The scratch is kept until the batch completed. Returns whether a copy was
// rewritten; `argumentBuffer`/`argumentOffset` receive where the draw reads the records.
bool recordIndirectArguments(const Context& context, VkCommandBuffer commands, Recorder* recorder, bool recorded, const IndirectRecord& indirect, std::unique_ptr<DeviceBuffer>& scratch, std::shared_ptr<Buffer>& snapshot, VkBuffer& argumentBuffer, VkDeviceSize& argumentOffset, const std::function<void(std::uint32_t)>& countBarrier, const IndirectArgumentsPlan* plannedArguments = nullptr) {
    using Rule = Pm4::DrawParameters::IndirectDraw::Rule;
    const auto* args = indirect.args;
    const auto plan = plannedArguments != nullptr ? *plannedArguments : PlanIndirectArguments(recorder, indirect);
    if (commands != VK_NULL_HANDLE) {
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT);
        countBarrier(1);
    }
    const bool rewritten = plan.rewritten;
    const auto bytes = static_cast<std::size_t>(args->RangeBytes());
    const auto* source = reinterpret_cast<const std::byte*>(args->arguments);
    if (plan.snapshot) {
        snapshot = std::make_shared<Buffer>(context, bytes, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT);
        const auto out = snapshot->Bytes();
        std::memcpy(out.data(), source, bytes);
        for (std::uint32_t record = 0; record < args->count; ++record) {
            const auto base = static_cast<std::size_t>(record) * args->stride;
            if (args->vertexRule == Rule::Constant) std::memcpy(out.data() + base + args->VertexDwordOffset(), &args->vertexConstant, 4);
            if (args->instanceRule == Rule::Constant) std::memcpy(out.data() + base + args->InstanceDwordOffset(), &args->instanceConstant, 4);
        }
        argumentBuffer = snapshot->Handle();
        argumentOffset = 0;
        return rewritten;
    }
    if (recorded) {
        // Read in place from the import when the batch runs (a synchronous draw waits for its own).
        recorder->NotePendingRead(args->arguments, static_cast<std::size_t>(args->RangeBytes()), Recorder::ReadKind::Indirect);
        if (args->countIndirect) recorder->NotePendingRead(args->countAddress, 4, Recorder::ReadKind::Indirect);
    }
    argumentBuffer = indirect.argumentImport->buffer;
    argumentOffset = HostImportOffset(*indirect.argumentImport, args->arguments);
    if (!rewritten) return false;
    Require(commands != VK_NULL_HANDLE, "an indirect draw whose records need rewriting was continued inside its pass");
    scratch = std::make_unique<DeviceBuffer>(context, bytes, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    CopyBuffer(context, commands, argumentBuffer, argumentOffset, scratch->Handle(), 0, bytes);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    countBarrier(1);
    const auto update = context.Resolved(&DeviceFunctions::cmdUpdateBuffer, "vkCmdUpdateBuffer");
    for (std::uint32_t record = 0; record < args->count; ++record) {
        const VkDeviceSize base = static_cast<VkDeviceSize>(record) * args->stride;
        if (args->vertexRule == Rule::Constant) update(commands, scratch->Handle(), base + args->VertexDwordOffset(), 4, &args->vertexConstant);
        if (args->instanceRule == Rule::Constant) update(commands, scratch->Handle(), base + args->InstanceDwordOffset(), 4, &args->instanceConstant);
    }
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_INDIRECT_COMMAND_READ_BIT);
    countBarrier(1);
    argumentBuffer = scratch->Handle();
    argumentOffset = 0;
    return true;
}

void recordCaptureBarrier(const Context& context, VkCommandBuffer commands) {
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT, VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_MESH_SHADER_BIT_EXT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_READ_BIT);
}

void recordCaptureReuseBarrier(const Context& context, VkCommandBuffer commands) {
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_MESH_SHADER_BIT_EXT, VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT);
}

std::shared_ptr<Buffer> meshArgumentBuffer(const Context& context, std::span<const std::uint32_t> restartTable) {
    static constexpr std::array<std::uint32_t, 3> NoRestart{1u, 0u, 0u};
    if (restartTable.empty() && context.speculatesPointerLoads) restartTable = NoRestart;
    auto arguments = std::make_shared<Buffer>(context, ShaderRecompiler::MeshArgumentBytes + restartTable.size_bytes(), VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    if (!restartTable.empty()) std::memcpy(arguments->Bytes().data() + ShaderRecompiler::MeshArgumentBytes, restartTable.data(), restartTable.size_bytes());
    return arguments;
}

bool directDrawNeedsMeshArguments(const Context& context, const State& state, std::span<const std::uint32_t> restartTable) {
    return !restartTable.empty() || (state.stages.mesh.has_value() && context.speculatesPointerLoads);
}

std::shared_ptr<Buffer> directMeshArguments(const Context& context, const Pm4::DrawParameters& draw, const DrawInputs& inputs) {
    auto arguments = meshArgumentBuffer(context, inputs.restartTable);
    const MeshArguments resolved{0u, 0u, 0u, inputs.listRestartPrimitive != 0u ? inputs.restartTable.front() : draw.indexCount, 0u};
    std::memcpy(arguments->Bytes().data(), &resolved, sizeof(resolved));
    return arguments;
}

bool MeshArgumentsNeedGpuCommands(const Recorder* recorder, const IndirectRecord& indirect) {
    return indirect.path == IndirectDrawPath::Gpu && recorder != nullptr && indirect.argumentImport != nullptr && indirect.argumentImport->address != 0;
}

std::shared_ptr<Buffer> recordMeshArguments(const Context& context, VkCommandBuffer commands, Recorder* recorder, bool recorded, const State& state, const Pm4::DrawParameters& draw, const IndirectRecord& indirect, const std::function<void(std::uint32_t)>& countBarrier, std::span<const std::uint32_t> restartTable) {
    const auto* args = indirect.args;
    auto rules = MeshArgumentRulesFor(context, *state.stages.mesh, draw);
    if (state.tessellationCapture != nullptr) {
        rules.maxLayers = 1u;
        rules.layerStride = 0u;
    }
    auto arguments = meshArgumentBuffer(context, restartTable);
    const bool gpuArguments = MeshArgumentsNeedGpuCommands(recorder, indirect);
    Require(!gpuArguments || commands != VK_NULL_HANDLE, "a mesh indirect draw whose arguments need GPU commands was continued inside its pass");
    if (gpuArguments) {
        const std::array<std::uint32_t, 10> words{rules.indexCount, rules.inputSize, rules.step, rules.primitivesPerGroup, rules.maxGroups, rules.maxInstances, rules.maxTotal, rules.firstIgnored, rules.maxLayers, rules.layerStride};
        if (recorder->RecordMeshArguments(commands, indirect.argumentImport->address + (args->arguments - indirect.argumentImport->base), arguments->DeviceAddress(), words)) {
            countBarrier(2);
            if (recorded) recorder->NotePendingRead(args->arguments, static_cast<std::size_t>(args->RangeBytes()), Recorder::ReadKind::Indirect);
            return arguments;
        }
    }
    const auto record = !indirect.records.empty() ? indirect.records.front() : Pm4::ReadDrawArguments(*args, 0);
    const auto resolved = ResolveMeshArguments(record, rules);
    std::memcpy(arguments->Bytes().data(), &resolved, sizeof(resolved));
    return arguments;
}

// Debug aid: APS5_CHECK_INDIRECT_ARGS=1 reads the records of a GPU-side draw back on the CPU once
// its batch completed (the GPU has finished writing them by then) and prints the first 16, counting
// records whose Constant dimension holds a value the hardware would have ignored. Empty otherwise.
std::function<void()> indirectRecordCheck(const IndirectRecord* indirect) {
    static const bool checkArguments = std::getenv("APS5_CHECK_INDIRECT_ARGS") != nullptr;
    if (indirect == nullptr || indirect->args == nullptr || indirect->path != IndirectDrawPath::Gpu || !checkArguments) return {};
    return [args = *indirect->args] {
        using Rule = Pm4::DrawParameters::IndirectDraw::Rule;
        static std::atomic<std::uint64_t> printed{0};
        static std::atomic<std::uint64_t> ignoredValues{0};
        static std::atomic<std::uint64_t> checked{0};
        try {
            for (std::uint32_t record = 0; record < args.count; ++record) {
                const auto arguments = Pm4::ReadDrawArguments(args, record);
                const bool ignoredVertex = args.vertexRule == Rule::Constant && (args.recordBytes == 20 ? arguments.vertexOffset : arguments.firstVertexOrIndex) != 0;
                const bool ignoredInstance = args.instanceRule == Rule::Constant && arguments.firstInstance != 0;
                ++checked;
                if (ignoredVertex || ignoredInstance) ++ignoredValues;
                if (printed.fetch_add(1) < 16) std::fprintf(stderr, "[draw] indirect record 0x%llx: count %u instances %u first %u vertexOffset %u startInstance %u (vertex %s, instance %s)\n", static_cast<unsigned long long>(args.arguments + static_cast<std::uint64_t>(record) * args.stride), arguments.count, arguments.instances, arguments.firstVertexOrIndex, arguments.vertexOffset, arguments.firstInstance, args.vertexRule == Rule::Constant ? "const: record value ignored" : "in-place", args.instanceRule == Rule::Constant ? "const: record value ignored" : "in-place");
            }
        } catch (const std::exception& error) {
            std::fprintf(stderr, "[draw] indirect record read-back failed: %s\n", error.what());
        }
        if (checked % 64 == 0) std::fprintf(stderr, "[draw] indirect records checked %llu, with a value in a Constant dimension %llu\n", static_cast<unsigned long long>(checked.load()), static_cast<unsigned long long>(ignoredValues.load()));
    };
}

std::atomic<std::uint32_t> spaceKeepFailures{0};
std::atomic<int> stopAfterResolve{0};
std::atomic<std::uint64_t> resolvedDrawResources{0};

std::shared_ptr<std::shared_ptr<const void>> reserveSpaceKeep(Recorder& recorder, const ShaderResources& resources) {
    if (!resources.SpaceReuse()) return nullptr;
    if (spaceKeepFailures.load(std::memory_order_relaxed) != 0) {
        spaceKeepFailures.fetch_sub(1, std::memory_order_relaxed);
        throw std::bad_alloc();
    }
    auto slot = std::make_shared<std::shared_ptr<const void>>();
    recorder.Keep(slot);
    return slot;
}

void keepRecordedDraw(Recorder& recorder, const std::shared_ptr<ShaderResources>& resources, const std::shared_ptr<Pipeline>& pipeline, const std::shared_ptr<Framebuffer>& framebuffer, DrawInputs& inputs, std::span<const std::shared_ptr<StorageTexture>> residents, std::span<const std::pair<std::uint32_t, std::uint32_t>> slices, VkRect2D scissor, std::unique_ptr<DeviceBuffer> scratch, std::function<void()> checkRecords, bool listed, bool completion, const DrawOutcome& outcome, std::shared_ptr<ShaderResources::DrawUse> use, std::shared_ptr<const void>* spaceKeep, const ShaderResources::DrawBindings* bindings, std::span<const CompiledShader> shaders) {
    std::shared_ptr<DeviceBuffer> scratchOwner(std::move(scratch));
    recorder.ReserveRetention(4 + inputs.vertexBuffers.size() + residents.size() + (scratchOwner != nullptr ? 1u : 0u));
    resources->KeepStorageImageBytes(recorder);
    for (const auto& target : residents) {
        if (target != nullptr && !target->Cached()) recorder.KeepBytes(target.get(), static_cast<std::size_t>(target->HeldBytes()));
    }
    recorder.Retain(resources);
    recorder.Retain(pipeline);
    recorder.Retain(framebuffer);
    recorder.Keep(inputs.indices, inputs.paddedIndexBytes);
    for (const auto& buffer : inputs.vertexBuffers) recorder.Retain(buffer);
    if (scratchOwner != nullptr) recorder.Keep(std::move(scratchOwner));
    for (const auto& target : residents) recorder.Retain(target);
    if (resources != nullptr) recorder.KeepBytes(resources.get(), resources->CopiedBytes());
    if (checkRecords) recorder.OnComplete(std::move(checkRecords));
    // Counted for the [address-sync] line: a lease released by the completion (the pin waiter
    // finishes the recorder up to the open batch, which holds the kept resources and gets the
    // next serial), or waited for by the caller (any wait releases it at once).
    if (resources->HoldsLease()) CountLeaseOutcome(outcome.waited, outcome.waited ? 0 : recorder.Submissions() + 1, !resources->BdaReadOnly());
    // Every use of a (possibly shared) resources object registers its GPU writes anew.
    resources->MarkGpuWrites(recorder, bindings, nullptr, shaders);
    if (spaceKeep != nullptr) *spaceKeep = resources->ReleaseSpace();
    // The write-back (fault check, copied buffers) runs when the batch completed; a fault is
    // reported by the recorder ("deferred write-back failed") instead of thrown out of the draw.
    if (listed && resources->HasCopiedWrites()) {
        // As VulkanDevice::dispatch lists its copied writers: delisted before the write-back
        // (one that fails must not keep indirect dispatches on the CPU), listed after the
        // registration (a throw there leaves nothing behind).
        auto writers = DrawCopiedWriters();
        recorder.OnComplete([resources, writers] {
            FinishCopiedWriter(*writers, resources);
        });
        recorder.OnDiscard([resources, writers] { DropCopiedWriter(*writers, resources); });
        AddCopiedWriter(*writers, resources);
        GuestMemory::BreakProofs(GuestMemory::StoreSite::CopiedWriters);
    } else if (completion) {
        if (use != nullptr) recorder.OnComplete([resources, use] { resources->CompleteDrawUse(*use); });
        else if (resources->Reusable()) recorder.OnComplete([resources] { resources->CheckFaults(); });
        else recorder.OnComplete([resources] { resources->WriteBackBuffers(); });
    }
    InlineList<std::uint8_t, 8> storeFlags;
    for (std::size_t index = 0; index < residents.size(); ++index) storeFlags.EmplaceBack(0);
    auto storeNow = storeFlags.Span();
    for (std::size_t index = 0; index < residents.size(); ++index) {
        if (residents[index] == nullptr) continue;
        if (residents[index]->Descriptor().tileMode == TextureTileMode::kLinear) storeNow[index] = !residents[index]->MarkDrawn(index < slices.size() ? slices[index].first : 0u, index < slices.size() ? slices[index].second : 0u, scissor) || !residents[index]->Cached();
        else if (index < slices.size()) residents[index]->MarkSliceDirty(slices[index].first, slices[index].second);
        else residents[index]->MarkDirty();
    }
    for (std::size_t index = 0; index < residents.size(); ++index) {
        if (storeNow[index]) StorageTexture::FlushPending(residents[index]->Descriptor().baseAddress, static_cast<std::size_t>(residents[index]->GuestBytes()), nullptr, "linear target");
    }
}

// What recordDraw records from: the recorder, the resources, the pipeline and framebuffer, the
// resident targets with their views, the indirect records (null for a direct draw), how the
// completion work is handled (`listed`, `completion`, `waited`: see Draw) and, from a recipe, the
// push constant block (else assembled from the stages).
struct StagedWrite {
    std::shared_ptr<StagedTemporary> temporary;
    VkImageView target = VK_NULL_HANDLE;
    std::uint16_t mask = 0;
    std::uint32_t samples = 1;
    VkRect2D area{};
};

struct MaskedDepth {
    SampleOrderTarget target;
    VkExtent2D extent{};
    std::uint8_t quadPixelMask = 0xfu;
};

struct BorrowedDraw {
    BorrowedDraw(const std::shared_ptr<ShaderResources>& resources, const std::shared_ptr<Pipeline>& pipeline, const std::shared_ptr<Framebuffer>& framebuffer) : resources(resources), pipeline(pipeline), framebuffer(framebuffer) {}
    BorrowedDraw(const BorrowedDraw&) = delete;
    BorrowedDraw(BorrowedDraw&&) = delete;
    BorrowedDraw& operator=(const BorrowedDraw&) = delete;
    BorrowedDraw& operator=(BorrowedDraw&&) = delete;
    const std::shared_ptr<ShaderResources>& resources;
    const std::shared_ptr<Pipeline>& pipeline;
    const std::shared_ptr<Framebuffer>& framebuffer;
    Recorder* recorder = nullptr;
    const State* masked = nullptr;
    std::span<const VkImageView> targetViews;
    std::span<const std::shared_ptr<StorageTexture>> targets;
    std::span<const std::pair<std::uint32_t, std::uint32_t>> targetSlices;
    std::vector<std::shared_ptr<void>> multisampleTargets;
    std::vector<std::shared_ptr<StorageTexture>> proxies;
    std::vector<VkImage> multisampleImages;
    std::vector<StagedWrite> staged;
    std::vector<std::shared_ptr<SampleZeroColor>> sampleZeroColors;
    const IndirectRecord* indirect = nullptr;
    std::span<const ShaderResources::MovedBuffer> moved;
    bool listed = false;
    bool completion = false;
    bool waited = false;
    const std::array<std::byte, PipelinePushConstantBytes>* pushBytes = nullptr;
    VkShaderStageFlags pushStages = 0;
    std::vector<std::pair<std::uint32_t, std::shared_ptr<Pipeline>>> stencilReplay;
    std::vector<SampleOrderTarget> reordered;
    SampleOrderPass reorderPass;
    std::optional<DepthSampleLocations> depthLocations;
    const DepthAnchorExpand* anchor = nullptr;
    std::optional<MaskedDepth> maskedDepth;
    bool samplesDepth = false;
    std::shared_ptr<std::shared_ptr<const void>>* spaceKeep = nullptr;
};

// A remapped viewport depth range reads its scale and offset from the draw's push block (the vertex shader's
// RemapPositionDepth), so draws that differ only in them share one pipeline; the draw's own state supplies them.
void patchDepthRemapPush(std::array<std::byte, PipelinePushConstantBytes>& block, const State& state) {
    if (state.depthRemap.mode == 0u) return;
    static_assert(ShaderRecompiler::DepthRemapPushOffsetBytes + ShaderRecompiler::DepthRemapPushBytes <= PipelinePushSlotBytes);
    const std::array<float, ShaderRecompiler::DepthRemapPushBytes / 4> words{state.depthRemap.scale, state.depthRemap.offset};
    std::memcpy(block.data() + ShaderRecompiler::DepthRemapPushOffsetBytes, words.data(), sizeof(words));
}

VkFrontFace FlippedFrontFace(VkFrontFace face) {
    return face == VK_FRONT_FACE_CLOCKWISE ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
}

bool StencilReplaySplits(std::size_t references) {
    return references > 1u;
}

bool StencilReplayStrip(const Context& context, const State& state, std::span<const CompiledShader> shaders, bool splits) {
    const auto same = [](const VkStencilOpState& left, const VkStencilOpState& right) {
        return left.failOp == right.failOp && left.passOp == right.passOp && left.depthFailOp == right.depthFailOp && left.compareOp == right.compareOp && left.compareMask == right.compareMask && left.writeMask == right.writeMask && left.reference == right.reference;
    };
    if (state.topology != VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP) return false;
    Require(!splits || context.graphicsPipelineLibrary || !ReadsFrontFacing(shaders), "stencil replay of a triangle strip whose pixel shader reads FrontFacing needs graphics pipeline libraries to flip the front face of its odd triangles");
    return (state.cullMode == VK_CULL_MODE_NONE || context.graphicsPipelineLibrary) && same(state.stencilFront, state.stencilBack) &&
        std::ranges::all_of(shaders, [](const CompiledShader& shader) { return shader.program != nullptr && std::ranges::none_of(shader.program->fragmentParameters, [](const ShaderRecompiler::FragmentParameter& parameter) { return parameter.flat || parameter.perVertex || parameter.flatP10 || parameter.flatP20 || parameter.vertexOrder; }); });
}

struct ResumeSamples {
    Recorder* recorder;
    ~ResumeSamples() {
        if (recorder != nullptr) recorder->ResumeSampledDraws();
    }
};

struct StencilReplayPass {
    std::uint32_t word;
    std::uint32_t reference;
    std::uint32_t stencilBits;
    bool colorAndDepth;
};

std::vector<StencilReplayPass> StencilReplayPasses(const State& state, const Pipeline& pipeline, std::span<const std::pair<std::uint32_t, std::shared_ptr<Pipeline>>> replay, bool countingSamples, bool& bitwise) {
    std::uint32_t bits = 0;
    for (const auto& [reference, unused] : replay) bits |= reference;
    bits &= (state.stencilFront.writeMask | state.stencilBack.writeMask) & 0xffu;
    const auto replaces = [&](const VkStencilOpState& face) { return face.compareOp == VK_COMPARE_OP_ALWAYS && face.passOp == VK_STENCIL_OP_REPLACE && (face.depthFailOp == VK_STENCIL_OP_KEEP || face.depthFailOp == VK_STENCIL_OP_REPLACE || !state.depthTest); };
    bitwise = !countingSamples && state.stencilTest && replaces(state.stencilFront) && replaces(state.stencilBack) && pipeline.MasksStencilReplayPasses(state) && 2u + static_cast<std::size_t>(std::popcount(bits)) < replay.size();
    std::vector<StencilReplayPass> passes;
    if (!bitwise) {
        for (const auto& [reference, unused] : replay) passes.push_back({reference, reference, 0xffu, true});
        return passes;
    }
    passes.push_back({0xff00u, 0u, 0xffu, false});
    for (std::uint32_t bit = 1u; bit <= 0x80u; bit <<= 1u) {
        if ((bits & bit) != 0u) passes.push_back({bit | ((~bit & 0xffu) << 8u), 0xffu, bit, false});
    }
    passes.push_back({0xff00u, 0u, 0u, true});
    static std::once_flag logged;
    std::call_once(logged, [&] { APS5_LOG_OUT("Stencil replay: a draw writes its exported stencil one bit per pass, recording %zu passes per triangle and instance in place of %zu", passes.size(), replay.size()); });
    return passes;
}

void recordStencilReplay(const Context& context, CommandState& recording, const State& state, const State* masked, const Pm4::DrawParameters& draw, const DrawInputs& inputs, const IndirectRecord* indirect, std::span<const std::pair<std::uint32_t, std::shared_ptr<Pipeline>>> replay, std::span<const CompiledShader> shaders, const ShaderResources& resources, bool countingSamples, Recorder* sampleHolder, DrawNotes& notes, const std::array<std::byte, PipelinePushConstantBytes>* bytes = nullptr, VkShaderStageFlags stages = 0) {
    const auto commands = recording.Commands();
    State selected = state;
    auto block = bytes != nullptr ? *bytes : AssemblePushConstants(shaders);
    if (bytes == nullptr) {
        resources.PatchPushConstants(block);
        stages = PushConstantStages(shaders);
    }
    patchDepthRemapPush(block, state);
    const auto fragment = std::ranges::find_if(shaders, [](const CompiledShader& shader) { return shader.stage == ShaderRecompiler::ShaderStage::Fragment && !shader.program->stencilReferences.empty(); });
    Require(fragment != shaders.end(), "stencil replay fragment stage is missing");
    const auto referenceOffset = fragment->pushConstantOffset + fragment->program->stencilReferenceDword * sizeof(std::uint32_t);
    Require(referenceOffset <= block.size() - sizeof(std::uint32_t), "stencil replay reference exceeds the push block");
    const bool faceDynamic = state.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP && context.graphicsPipelineLibrary;
    Require(!replay.empty(), "stencil replay has no reference values");
    const auto& pipeline = *replay.front().second;
    bool bitwise = false;
    auto passes = StencilReplayPasses(state, pipeline, replay, false, bitwise);
    bool held = false;
    const ResumeSamples resume{sampleHolder};
    const auto run = [&](const Pm4::DrawParameters& piece, std::optional<std::uint32_t> firstIndex, bool reversed) {
        std::uint32_t unusedSubdraw = 0;
        if (held) sampleHolder->HoldSampledDraws();
        for (const auto& pass : passes) {
            if (held && pass.colorAndDepth) sampleHolder->ResumeSampledDraws();
            selected.stencilReplayReference = pass.reference;
            if (faceDynamic) recording.SetFrontFace(context, reversed ? FlippedFrontFace(state.frontFace) : state.frontFace);
            if (bitwise) pipeline.SetStencilReplayMasks(recording, state, masked, pass.colorAndDepth, pass.stencilBits);
            selected.stencilFront.reference = pass.reference;
            selected.stencilBack.reference = pass.reference;
            recording.SetStencilReference(context, VK_STENCIL_FACE_FRONT_AND_BACK, pass.reference);
            std::memcpy(block.data() + referenceOffset, &pass.word, sizeof(pass.word));
            pipeline.PushConstants(commands, stages, block);
            recordDrawCommands(context, commands, selected, piece, inputs, nullptr, VK_NULL_HANDLE, 0, nullptr, unusedSubdraw, notes, firstIndex,
                               indirect != nullptr && piece.indexed ? std::optional<std::uint32_t>(piece.firstVertex) : std::nullopt);
        }
    };
    std::vector<std::pair<Pm4::DrawParameters, std::optional<std::uint32_t>>> spans;
    if (indirect == nullptr) spans.emplace_back(draw, std::nullopt);
    else {
        Require(indirect->path == IndirectDrawPath::StencilReplay, "stencil replay of an indirect draw requires its records read on the CPU");
        for (const auto& record : indirect->records) {
            const auto resolved = ResolveIndirectRecord(draw, inputs, *indirect->args, record);
            if (!resolved) continue;
            auto span = draw;
            span.indirect.reset();
            span.indexCount = resolved->count;
            span.instanceCount = resolved->instances;
            span.firstVertex = draw.indexed ? resolved->vertexOffset : resolved->first;
            span.firstInstance = resolved->firstInstance;
            spans.emplace_back(std::move(span), draw.indexed ? std::optional<std::uint32_t>(resolved->first) : std::nullopt);
        }
    }
    const bool splits = StencilReplaySplits(replay.size());
    const bool strip = state.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    const auto trianglesOf = [&](const Pm4::DrawParameters& span, const std::optional<std::uint32_t>& firstIndex) {
        const auto indexCount = span.indexed && !firstIndex ? inputs.indexCount.value_or(span.indexCount) : span.indexCount;
        return strip ? (indexCount >= 3u ? indexCount - 2u : 0u) : indexCount / 3u;
    };
    if (bitwise && countingSamples) {
        std::uint64_t pieces = 0;
        for (const auto& [span, firstIndex] : spans) pieces += splits ? std::uint64_t{span.instanceCount} * trianglesOf(span, firstIndex) : 1u;
        held = sampleHolder != nullptr && pieces <= std::numeric_limits<std::uint32_t>::max() && sampleHolder->CanHoldSampledDraws(static_cast<std::uint32_t>(pieces));
        if (!held) passes = StencilReplayPasses(state, pipeline, replay, true, bitwise);
    }
    if (!splits) {
        for (const auto& [span, firstIndex] : spans) run(span, firstIndex, false);
        return;
    }
    for (const auto& [span, firstIndex] : spans) {
        const auto baseIndex = firstIndex.value_or(0u);
        const std::uint32_t triangles = trianglesOf(span, firstIndex);
        for (std::uint32_t instance = 0; instance < span.instanceCount; ++instance) {
            for (std::uint32_t triangle = 0; triangle < triangles; ++triangle) {
                const std::uint32_t first = strip ? triangle : triangle * 3u;
                auto piece = span;
                piece.instanceCount = 1u;
                piece.firstInstance = span.firstInstance + instance;
                piece.indexCount = 3u;
                if (!span.indexed) piece.firstVertex += first;
                run(piece, span.indexed ? baseIndex + first : 0u, strip && (triangle & 1u) != 0u);
            }
        }
    }
    if (bitwise) pipeline.SetStencilReplayMasks(recording, state, masked, true, 0xffu);
}

void pushDrawConstants(const Pipeline& pipeline, VkCommandBuffer commands, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, const ShaderResources& resources, const std::array<std::byte, PipelinePushConstantBytes>* bytes, VkShaderStageFlags stages, VkDeviceAddress meshArguments = 0, bool restartTable = false, std::uint32_t meshLayerStride = 0) {
    auto block = bytes != nullptr ? *bytes : AssemblePushConstants(shaders);
    if (bytes == nullptr) {
        resources.PatchPushConstants(block);
        stages = PushConstantStages(shaders);
    }
    patchDepthRemapPush(block, state);
    if (state.stages.tessellation) {
        for (const auto& shader : shaders) Require(shader.program->pushConstants.empty() || shader.pushConstantOffset >= PipelinePushSlotBytes || shader.pushConstantOffset + shader.program->pushConstants.size() <= ShaderRecompiler::TessellationLevelPushOffsetBytes, "a stage's push constants overlap the tessellation levels");
        const std::array<float, ShaderRecompiler::TessellationLevelPushBytes / 4> levels{state.stages.minTessellationLevel, state.stages.maxTessellationLevel};
        static_assert(ShaderRecompiler::TessellationLevelPushOffsetBytes + ShaderRecompiler::TessellationLevelPushBytes == PipelinePushSlotBytes);
        std::memcpy(block.data() + ShaderRecompiler::TessellationLevelPushOffsetBytes, levels.data(), sizeof(levels));
    }
    const auto capturedItems = state.tessellationCapture != nullptr ? state.tessellationCapture->items->DeviceAddress() : 0;
    if (!state.stages.mesh) {
        if (state.tessellationCapture != nullptr) {
            for (const auto& shader : shaders) Require(shader.program->pushConstants.empty() || shader.pushConstantOffset >= PipelinePushSlotBytes || shader.pushConstantOffset + shader.program->pushConstants.size() <= ShaderRecompiler::MeshDrawPushOffsetBytes, "a stage's push constants overlap the tessellation capture addresses");
            const auto header = state.tessellationCapture->header->DeviceAddress();
            const std::array<std::uint32_t, 4> words{static_cast<std::uint32_t>(capturedItems), static_cast<std::uint32_t>(capturedItems >> 32u), static_cast<std::uint32_t>(header), static_cast<std::uint32_t>(header >> 32u)};
            static_assert(ShaderRecompiler::MeshDrawPushOffsetBytes + sizeof(std::uint32_t) * 4 <= ShaderRecompiler::TessellationLevelPushOffsetBytes);
            std::memcpy(block.data() + ShaderRecompiler::MeshDrawPushOffsetBytes, words.data(), sizeof(words));
            stages = DrawPushStages(stages, true);
        }
        pipeline.PushConstants(commands, stages, block);
        return;
    }
    const auto firstVertex = draw.indirect ? draw.indirect->vertexConstant : draw.firstVertex;
    const auto firstInstance = draw.indirect ? draw.indirect->instanceConstant : draw.firstInstance;
    std::array<std::uint32_t, ShaderRecompiler::MeshDrawPushBytes / 4> words{draw.indexCount, firstVertex, firstInstance, (draw.indexed ? draw.indexSize | (restartTable ? ShaderRecompiler::MeshIndexRestartTable : 0u) | static_cast<std::uint32_t>(draw.indexAddress & 3u) << ShaderRecompiler::MeshIndexStartByteShift : 0u) | meshLayerStride << ShaderRecompiler::MeshLayerStrideShift, static_cast<std::uint32_t>(meshArguments), static_cast<std::uint32_t>(meshArguments >> 32u)};
    if (state.tessellationCapture != nullptr) words = {static_cast<std::uint32_t>(capturedItems), static_cast<std::uint32_t>(capturedItems >> 32u), 0u, 0u, static_cast<std::uint32_t>(meshArguments), static_cast<std::uint32_t>(meshArguments >> 32u)};
    static_assert(ShaderRecompiler::MeshDrawPushOffsetBytes + ShaderRecompiler::MeshDrawPushBytes == PipelinePushSlotBytes);
    std::memcpy(block.data() + ShaderRecompiler::MeshDrawPushOffsetBytes, words.data(), sizeof(words));
    pipeline.PushConstants(commands, stages | VK_SHADER_STAGE_MESH_BIT_EXT, block);
}

// The record of a draw whose targets are all resident (`lean`: recorded into the device's open
// batch, rendering in the general layout): one memory barrier before the pass (earlier writes to
// the attachments and the draw's inputs visible to it) and one after it, recorded by the recorder
// when the pass ends (Recorder::LeaveRenderPassOpen), so consecutive draws into the same
// attachments with nothing recorded between them share one pass; the host-write and host-read
// barriers are implicit in the submission and the fence. Then the kept objects, the completion
// work and, for a waited-for draw, the recorder sync.
bool CaptureInputsEnabled() {
    static const bool enabled = std::getenv("APS5_CAPTURE_INPUTS") != nullptr;
    Require(!enabled || CaptureTrace::Enabled(), "APS5_CAPTURE_INPUTS requires APS5_CAPTURE_TRACE");
    return enabled;
}

void captureInputs(const Context& context, Recorder& recorder, VkCommandBuffer commands, const ShaderResources& resources, const std::shared_ptr<ShaderResources::DrawBindings>& bindings, std::uint64_t target) {
    struct Sample {
        std::uint64_t address;
        std::size_t offset;
        std::vector<std::byte> expected;
        VkBuffer source;
        VkDeviceSize sourceOffset;
    };
    static unsigned long long nextDraw = 0;
    const auto draw = ++nextDraw;
    const auto batch = static_cast<unsigned long long>(recorder.Submissions() + 1);
    std::vector<Sample> samples;
    std::size_t total = 0;
    const auto addSample = [&](std::uint64_t address, std::size_t bytes, VkBuffer source, VkDeviceSize offset, const std::byte* expected) {
        if (bytes == 0 || bytes > 512) return;
        Require(offset % 4 == 0 && bytes % 4 == 0, "capture input is not aligned for a Vulkan buffer copy");
        Require(total + bytes <= 65536, "capture inputs exceed 64 KiB per draw");
        Sample sample{address, total, std::vector<std::byte>(bytes), source, offset};
        std::memcpy(sample.expected.data(), expected, bytes);
        total += bytes;
        samples.push_back(std::move(sample));
    };
    if (bindings != nullptr) {
        for (const auto& snapshot : bindings->snapshots) {
            if (snapshot.buffer == nullptr) continue;
            const auto bytes = snapshot.Bytes();
            addSample(snapshot.address, bytes.size(), snapshot.buffer->Handle(), snapshot.offset, bytes.data());
        }
    }
    for (const auto& [begin, end] : resources.InPlaceReads()) {
        Require(end >= begin, "invalid capture input range");
        const auto bytes = static_cast<std::size_t>(end - begin);
        if (bytes == 0 || bytes > 512) continue;
        if (bindings != nullptr && std::any_of(bindings->snapshots.begin(), bindings->snapshots.end(), [&](const auto& snapshot) { return snapshot.address < end && begin < snapshot.address + snapshot.bytes; })) continue;
        if (resources.WritesOverlap(begin, bytes) || recorder.PendingWriteOverlaps(begin, bytes)) {
            CaptureTrace::Log("input-skip draw=%llu batch=%llu address=%llx bytes=%zu reason=gpu-writer", draw, batch, static_cast<unsigned long long>(begin), bytes);
            continue;
        }
        const auto* imported = HostImportFor(context, begin, bytes);
        Require(imported != nullptr, "capture input has no host import");
        addSample(begin, bytes, imported->buffer, HostImportOffset(*imported, begin), reinterpret_cast<const std::byte*>(begin));
    }
    CaptureTrace::Log("input-capture draw=%llu batch=%llu target=%llx ranges=%zu bytes=%zu", draw, batch, static_cast<unsigned long long>(target), samples.size(), total);
    if (samples.empty()) return;
    auto readback = std::make_shared<Buffer>(context, total, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    const auto copy = context.Function<PFN_vkCmdCopyBuffer>("vkCmdCopyBuffer");
    for (const auto& sample : samples) {
        const VkBufferCopy region{sample.sourceOffset, sample.offset, sample.expected.size()};
        copy(commands, sample.source, readback->Handle(), 1, &region);
    }
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_HOST_READ_BIT | VK_ACCESS_SHADER_READ_BIT);
    recorder.OnComplete([draw, batch, target, readback, samples = std::move(samples)] {
        const auto actual = readback->Bytes();
        std::size_t differences = 0;
        for (const auto& sample : samples) {
            std::size_t changed = 0;
            for (std::size_t index = 0; index < sample.expected.size(); ++index) {
                const auto gpu = actual[sample.offset + index];
                if (sample.expected[index] == gpu) continue;
                if (changed < 16) CaptureTrace::Log("input-byte draw=%llu batch=%llu address=%llx offset=%zu cpu=%02x gpu=%02x", draw, batch, static_cast<unsigned long long>(sample.address), index, std::to_integer<unsigned>(sample.expected[index]), std::to_integer<unsigned>(gpu));
                ++changed;
            }
            if (changed != 0) {
                ++differences;
                CaptureTrace::Log("input-mismatch draw=%llu batch=%llu target=%llx address=%llx bytes=%zu changed=%zu", draw, batch, static_cast<unsigned long long>(target), static_cast<unsigned long long>(sample.address), sample.expected.size(), changed);
            }
        }
        CaptureTrace::Log("input-result draw=%llu batch=%llu ranges=%zu mismatched=%zu", draw, batch, samples.size(), differences);
    });
}

bool WriteOnlyPasses() {
    static const bool enabled = std::getenv("APS5_NO_WRITE_ONLY_PASSES") == nullptr;
    return enabled;
}

bool ParallelAtlasEnabled() {
    static const bool enabled = [] {
        const char* text = std::getenv("APS5_PARALLEL_ATLAS");
        return text != nullptr && text[0] != '\0' && text[0] != '0' && std::getenv("APS5_PROFILE_GPU_DRAWS") == nullptr;
    }();
    return enabled;
}

bool serveBindlessTables(const Context& context, Recorder& recorder, std::span<const CompiledShader> shaders) {
    if (BindlessHeapStages(shaders) == 0u) return false;
    Require(context.bindlessTable != nullptr && context.textureService != nullptr, "a bindless image draw needs the device's descriptor heap and texture service");
    std::vector<BindlessTableRegistration> tables;
    for (const auto& shader : shaders) {
        if (shader.program->bindlessHeap) tables.insert(tables.end(), shader.program->bindlessTables.begin(), shader.program->bindlessTables.end());
    }
    std::unique_lock gpuLock(GuestMemory::GpuMutex(), std::defer_lock);
    if (!GuestMemory::GpuMutex().HeldByThisThread()) gpuLock.lock();
    ServeBindlessTables(context, recorder, tables);
    return true;
}

void recordDraw(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, DrawInputs& inputs, BorrowedDraw& record, DrawOutcome& outcome, DrawTimer& timer, double& ownWaitedMs, const DrawTraceContext* trace = nullptr) {
    std::uint32_t subdraw = 0;
    auto* recorder = record.recorder;
    auto& resources = *record.resources;
    if (static const bool leanStats = std::getenv("APS5_LEAN_STATS") != nullptr; leanStats && ThinDrawWordsInUse() != nullptr) {
        static std::array<std::atomic<std::uint64_t>, 16> refused{};
        static std::atomic<std::uint64_t> asked{0}, eligible{0};
        std::uint32_t reasons = 0;
        const auto note = [&](std::size_t reason, bool hit) { if (hit) { refused[reason].fetch_add(1, std::memory_order_relaxed); reasons |= 1u << reason; } };
        note(0, record.indirect != nullptr);
        note(1, state.stages.mesh.has_value() || state.tessellationCapture != nullptr);
        note(2, !record.proxies.empty() || !record.multisampleTargets.empty() || !record.multisampleImages.empty());
        note(3, !record.staged.empty() || !record.stencilReplay.empty() || !record.reordered.empty() || record.depthLocations.has_value());
        note(4, record.pipeline->SplitsFaces() || record.pipeline->SplitsSecondChannel());
        note(5, CaptureInputsEnabled());
        note(6, resources.HoldsLease() || resources.UsesAddressTable());
        note(7, resources.HasCopiedWrites());
        note(8, std::any_of(record.targets.begin(), record.targets.end(), [](const std::shared_ptr<StorageTexture>& target) { return target != nullptr && target->Descriptor().tileMode == TextureTileMode::kLinear; }));
        note(9, !resources.GpuWrites().empty());
        note(10, record.spaceKeep != nullptr);
        note(11, !inputs.restartTable.empty() || inputs.vertexInputBehindGpuWrite);
        note(12, std::ranges::any_of(shaders, [](const CompiledShader& shader) { return shader.program != nullptr && shader.program->functionLdsBuffer; }) || UsesMeshWindow(shaders) || PixelFunctionLdsSubgroup(shaders) != 0u);
        if ((reasons & ~((1u << 9) | (1u << 10))) == 0) eligible.fetch_add(1, std::memory_order_relaxed);
        if ((asked.fetch_add(1, std::memory_order_relaxed) & 0x3ffffu) == 0x3ffffu) {
            static const char* names[] = {"indirect", "mesh/tess", "proxies/msaa", "staged/stencil/reorder/locations", "split", "capture", "address", "copied-writes", "linear-target", "gpu-writes", "space-keep", "restart/behind-gpu", "lds/mesh-window"};
            std::fprintf(stderr, "[lean-stats] %llu thin records, %llu eligible (gpu writes and space keeps allowed):", static_cast<unsigned long long>(asked.load()), static_cast<unsigned long long>(eligible.load()));
            for (std::size_t index = 0; index < 13; ++index) std::fprintf(stderr, " %s %llu", names[index], static_cast<unsigned long long>(refused[index].load()));
            std::fprintf(stderr, "%c", 10);
        }
    }
    const auto* args = record.indirect != nullptr ? record.indirect->args : nullptr;
    const bool gpuIndirect = args != nullptr && record.indirect->path == IndirectDrawPath::Gpu;
    const auto recordViews = gpuIndirect ? IndirectRecordViews(*args) : std::vector<std::pair<std::uint64_t, std::uint64_t>>{};
    using CommandClass = Recorder::CommandClass;
    const auto countBarrier = [&](std::uint32_t count) { Recorder::CountBarriers(CommandClass::Draw, count); };
    // The pass is named by its attachment views (stable while the kept targets live, so unique
    // within the open batch) and the extent. The previous draw's pass is continued only when this
    // draw neither reads its attachments (a barrier would be owed, which no pass allows) nor
    // records anything outside a pass (an indirect draw's argument barrier and scratch copies).
    const auto attachmentKey = record.maskedDepth ? (DrawRenderPassKey(context, state, record.targetViews) ^ (0x6d61736b65640000ull | record.maskedDepth->quadPixelMask)) * 1099511628211ull : DrawRenderPassKey(context, state, record.targetViews);
    const auto passKey = record.samplesDepth ? (attachmentKey ^ 0x72656164647074ull) * 1099511628211ull : attachmentKey;
    const bool readsTarget = std::any_of(record.targets.begin(), record.targets.end(), [&](const std::shared_ptr<StorageTexture>& target) { return resources.ReadsImage(target.get()); });
    // A queued DCC key store over memory the draw writes or reads in place (unknown for an
    // address-based build), or over its GPU-side records, lands before it, as before a dispatch
    // (VulkanDevice::dispatch); the flush ends an open pass, so it comes before the decision.
    std::vector<std::pair<std::uint64_t, std::uint64_t>> bindlessReads;
    if (recorder->HasQueuedKeyStores() || recorder->HasQueuedStores()) {
        for (const auto& shader : shaders) {
            if (!shader.program->bindlessHeap) continue;
            const auto ranges = BindlessReadableRanges(*shader.program);
            bindlessReads.insert(bindlessReads.end(), ranges.begin(), ranges.end());
        }
    }
    const auto touches = [&](std::uint64_t begin, std::uint64_t end) {
        const auto bytes = static_cast<std::size_t>(end - begin);
        if (resources.WritesOverlap(begin, bytes) || resources.ReadsOverlap(begin, bytes)) return true;
        if (std::ranges::any_of(bindlessReads, [&](const auto& range) { return range.first < end && begin < range.first + range.second; })) return true;
        return RecordViewsOverlap(recordViews, begin, end);
    };
    if (recorder->HasQueuedKeyStores() && (resources.HoldsLease() || recorder->AnyQueuedKeyStore(touches))) {
        recorder->FlushKeyStores();
        outcome.keyStoresFlushed = true;
    }
    // A queued label store over such memory likewise (Recorder::RecordStore).
    if (recorder->HasQueuedStores() && (resources.HoldsLease() || recorder->AnyQueuedStore(touches))) {
        recorder->FlushStores();
        outcome.storesFlushed = true;
    }
    if (ResidentOwedAny()) {
        const auto reaches = [&](std::uint64_t begin, std::uint64_t end) { return touches(begin, end) || std::any_of(inputs.inPlaceReads.begin(), inputs.inPlaceReads.end(), [&](const auto& read) { return read.first < end && begin < read.second; }); };
        if (LandResidentOwedTouching(*recorder, reaches, resources.HoldsLease() || resources.UsesAddressTable(), {}, ResidentOwed::Landing::Draw)) outcome.storesFlushed = true;
    }
    const bool capture = CaptureInputsEnabled();
    const bool meshIndirect = state.stages.mesh && args != nullptr;
    const bool captured = state.stages.mesh && state.tessellationCapture != nullptr;
    const bool addressBased = resources.HoldsLease();
    thread_local std::vector<std::pair<std::uint64_t, std::uint64_t>>* passReadsSlot = nullptr;
    auto& passReads = ShaderRecompiler::ThreadOwned(passReadsSlot);
    passReads.clear();
    if (!addressBased) resources.DeviceReads(passReads);
    const auto deviceReads = passReads.size();
    passReads.insert(passReads.end(), recordViews.begin(), recordViews.end());
    passReads.insert(passReads.end(), inputs.inPlaceReads.begin(), inputs.inPlaceReads.end());
    for (const auto& entry : record.moved) {
        if (entry.inPlace == VK_NULL_HANDLE) continue;
        const auto begin = entry.address - entry.adjustment;
        passReads.emplace_back(begin, begin + GuestBufferMemory::ViewBytes(entry.size, entry.adjustment));
    }
    thread_local std::vector<std::pair<VkImage, bool>>* passImagesSlot = nullptr;
    auto& passImages = ShaderRecompiler::ThreadOwned(passImagesSlot);
    resources.StorageImages(passImages);
    InlineList<PassAttachment, 16> passAttachments;
    for (std::size_t index = 0; index < record.targets.size(); ++index) {
        const auto& target = record.targets[index];
        if (target == nullptr) continue;
        if (index < state.colors.size()) {
            const auto& color = state.colors[index];
            const std::uint32_t firstSlice = target->ImageDepth() > 1u ? color.depthSlice : color.arraySlice;
            const std::uint32_t sliceCount = target->ImageDepth() > 1u || color.arrayLastSlice != 0u ? color.layers : 1u;
            passAttachments.EmplaceBack(PassAttachment{target->Image(), true, color.mip, firstSlice, sliceCount});
        } else {
            passAttachments.EmplaceBack(PassAttachment{target->Image(), true, 0u, 0u, 0u});
        }
    }
    for (const auto image : record.multisampleImages) passAttachments.EmplaceBack(PassAttachment{image, true, 0u, 0u, 0u});
    const bool unknownMemory = addressBased || resources.UsesAddressTable() || resources.HasCopiedWrites();
    static_cast<void>(StorageTexture::StoreDrawnLinearTouching("draw access", [&](std::uint64_t begin, std::uint64_t end) { return std::any_of(passReads.begin(), passReads.end(), [&](const auto& read) { return read.first < end && begin < read.second; }) || resources.WritesOverlap(begin, static_cast<std::size_t>(end - begin)); }, unknownMemory));
    const auto drawUse = resources.BeginDrawUse(*recorder, false);
    const auto drawBindings = resources.PrepareDrawBindings(*recorder, record.moved, false, drawUse != nullptr ? drawUse->record.get() : nullptr, drawUse.get());
    static const bool addressReadPasses = std::getenv("APS5_NO_ADDRESS_READ_PASSES") == nullptr;
    const bool readOnlyBda = addressReadPasses && resources.BdaReadOnly();
    outcome.addressDraw = addressBased;
    const bool unknownWrites = ((addressBased || resources.UsesAddressTable()) && !readOnlyBda) || resources.HasCopiedWrites();
    GuestRangeList passWrites = resources.GpuWrites();
    GuestRangeList passWriteOnly{};
    GuestRangeList wholeElsewhere{};
    thread_local std::vector<std::pair<std::uint64_t, std::uint64_t>>* hazardWritesSlot = nullptr;
    thread_local std::vector<std::pair<std::uint64_t, std::uint64_t>>* wholeWriteOnlySlot = nullptr;
    if (const auto& writeOnly = resources.WriteOnlyRanges(); !writeOnly.empty() && !unknownMemory && WriteOnlyPasses()) {
        auto& wholeWriteOnly = ShaderRecompiler::ThreadOwned(wholeWriteOnlySlot);
        wholeWriteOnly.clear();
        for (const auto& [begin, end] : writeOnly) wholeWriteOnly.emplace_back(begin & ~std::uint64_t{3}, (end + 3) & ~std::uint64_t{3});
        const auto listed = [](const auto& ranges, const auto& range) { return std::find(ranges.begin(), ranges.end(), range) != ranges.end(); };
        const auto ownReads = passReads.begin() + static_cast<std::ptrdiff_t>(deviceReads);
        passReads.erase(std::remove_if(passReads.begin(), ownReads, [&](const auto& range) { return listed(wholeWriteOnly, range); }), ownReads);
        auto& hazardWrites = ShaderRecompiler::ThreadOwned(hazardWritesSlot);
        hazardWrites.clear();
        for (const auto& range : resources.GpuWrites()) {
            if (!listed(writeOnly, range)) hazardWrites.push_back(range);
        }
        passWrites = hazardWrites;
        passWriteOnly = wholeWriteOnly;
        wholeElsewhere = writeOnly;
    }
    thread_local std::vector<std::pair<std::uint64_t, std::uint64_t>>* wholeDwordWritesSlot = nullptr;
    auto& wholeDwordWrites = ShaderRecompiler::ThreadOwned(wholeDwordWritesSlot);
    wholeDwordWrites.clear();
    resources.PartialDwordStores(wholeDwordWrites, wholeElsewhere);
    if (!wholeDwordWrites.empty()) {
        wholeDwordWrites.insert(wholeDwordWrites.end(), passWrites.begin(), passWrites.end());
        passWrites = wholeDwordWrites;
    }
    resources.RequireGuestBuffers();
    if (UsesMeshWindow(shaders)) PrepareMeshWindow(context);
    const bool parallelThis = ParallelAtlasEnabled() && !DrawFaultTokens() && trace == nullptr && state.depth.has_value() && !state.hasColorTarget && state.samples == 1u && !state.rasterizerDiscard && record.pipeline->DynamicRendering() && !record.pipeline->BindsColor() && !recorder->CountingSamples() && !gpuIndirect && !meshIndirect && !captured;
    const bool heap = serveBindlessTables(context, *recorder, shaders);
    if (heap) resources.RetainDrawBindings(*recorder, drawBindings, drawUse.get());
    const auto ownImages = static_cast<std::ptrdiff_t>(passImages.size());
    bool heapNeedsBarrier = heap && !context.textureService->AppendStorageImages(passImages);
    const auto heapTargets = std::remove_if(passImages.begin() + ownImages, passImages.end(), [&](const auto& read) {
        const auto attachments = passAttachments.Span();
        return std::any_of(attachments.begin(), attachments.end(), [&](const PassAttachment& attachment) { return attachment.image == read.first; });
    });
    heapNeedsBarrier = heapNeedsBarrier || heapTargets != passImages.end();
    passImages.erase(heapTargets, passImages.end());
    const PassAccess passAccess{passReads, passWrites, passImages, passAttachments.Span(), unknownMemory, unknownWrites, passWriteOnly};
    const bool fenced = state.depth.has_value() || !record.proxies.empty() || heapNeedsBarrier;
    const auto indirectArguments = gpuIndirect ? PlanIndirectArguments(recorder, *record.indirect) : IndirectArgumentsPlan{};
    const bool meshArgumentsGpu = meshIndirect && MeshArgumentsNeedGpuCommands(recorder, *record.indirect);
    const auto start = recorder->StartDrawPass(passKey, inputs.indexInputBehindGpuWrite || capture || readsTarget || (gpuIndirect && indirectArguments.NeedsGpuCommands()) || meshArgumentsGpu || captured || heapNeedsBarrier || state.tessellationCapture != nullptr || !record.staged.empty() || PixelFunctionLdsSubgroup(shaders) != 0u || record.anchor != nullptr, fenced, passAccess, parallelThis);
    if (record.spaceKeep != nullptr) *record.spaceKeep = reserveSpaceKeep(*recorder, resources);
    for (const auto& target : record.multisampleTargets) KeepMultisampleTarget_nid_no_patch(target);
    const bool continued = start.continued;
    outcome.passContinued = continued;
    outcome.passBegun = !continued;
    outcome.passBreak = start.reason;
    const auto commands = start.commands;
    auto& recording = recorder->GraphicsState();
    if (!continued) {
        recorder->PrepareSampleSlot();
        PerformanceTrace::Amount(PerformanceTrace::RenderPassScope, 1);
    }
    if (capture) captureInputs(context, *recorder, commands, resources, drawBindings, record.targets.empty() || record.targets.front() == nullptr ? 0 : record.targets.front()->Descriptor().baseAddress);
    // The draw's [gputime] class range: from its first barrier to the pass's trailing barrier (a
    // continued draw lies inside its pass's range).
    const auto drawTiming = !continued ? recorder->BeginGpuTiming(CommandClass::Draw) : Recorder::NoTiming;
    if (!continued && Recorder::BarrierValidate()) {
        auto reads = resources.InPlaceReads();
        reads.insert(reads.end(), inputs.inPlaceReads.begin(), inputs.inPlaceReads.end());
        if (gpuIndirect) {
            reads.emplace_back(args->arguments, args->arguments + args->RangeBytes());
            if (args->countIndirect) reads.emplace_back(args->countAddress, args->countAddress + 4);
        }
        auto images = resources.StorageImages();
        for (const auto& target : record.targets) {
            if (target != nullptr) images.emplace_back(target->Image(), true);
        }
        auto writes = resources.GpuWrites();
        resources.PartialDwordStores(writes);
        recorder->NoteAccess(CommandClass::Draw, Recorder::Access{reads, writes, images, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | inputs.shaderStages, resources.HoldsLease()});
    }
    std::unique_ptr<DeviceBuffer> scratch;
    std::shared_ptr<Buffer> argumentSnapshot;
    std::shared_ptr<Buffer> meshArguments;
    VkBuffer argumentBuffer = VK_NULL_HANDLE;
    VkDeviceSize argumentOffset = 0;
    bool rewritten = false;
    if (!meshIndirect && directDrawNeedsMeshArguments(context, state, inputs.restartTable)) meshArguments = directMeshArguments(context, draw, inputs);
    std::shared_ptr<void> savedDepth;
    static const bool timeEachDraw = std::getenv("APS5_PROFILE_GPU_DRAWS") != nullptr;
    auto eachDrawTiming = Recorder::NoTiming;
    std::array<std::byte, PipelinePushConstantBytes> movedPush;
    const std::array<std::byte, PipelinePushConstantBytes>* pushBytes = record.pushBytes;
    VkShaderStageFlags pushStages = record.pushStages;
    if (ShaderResources::MovedPushPatches(record.moved)) {
        movedPush = pushBytes != nullptr ? *pushBytes : AssemblePushConstants(shaders);
        if (pushBytes == nullptr) resources.PatchPushConstants(movedPush);
        if (resources.PatchMovedPushConstants(movedPush, record.moved)) {
            if (pushBytes == nullptr) pushStages = PushConstantStages(shaders);
            pushBytes = &movedPush;
        }
    }
    const auto recordPassSetup = [&](CommandState& rec) {
    const auto cb = rec.Commands();
    if (!continued) {
        for (const auto& proxy : record.proxies) {
            proxy->RecordAttachmentProxyLoad(cb, VK_IMAGE_LAYOUT_GENERAL);
            countBarrier(2);
        }
        for (const auto& color : record.sampleZeroColors) color->RecordLoad(cb);
        if (start.barrier) {
            const VkMemoryBarrier before{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_INDEX_READ_BIT | VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_UNIFORM_READ_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT};
            const auto destinationStages = VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | (context.meshShader ? VK_PIPELINE_STAGE_MESH_SHADER_BIT_EXT : VkPipelineStageFlags{0});
            context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier")(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, destinationStages, 0, 1, &before, 0, nullptr, 0, nullptr);
            countBarrier(1);
        }
        APS5_LOG_CHARS_OUT_DEBUG("Upload barrier recorded");
        if (inputs.vertexInputBehindGpuWrite || inputs.indexInputBehindGpuWrite) {
            RecordMemoryBarrier(context, cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, (inputs.vertexInputBehindGpuWrite ? VkAccessFlags{VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT} : VkAccessFlags{0}) | (inputs.indexInputBehindGpuWrite ? VkAccessFlags{VK_ACCESS_INDEX_READ_BIT} : VkAccessFlags{0}));
            countBarrier(1);
        }
        const auto pixelLdsSubgroup = PixelFunctionLdsSubgroup(shaders);
        if (pixelLdsSubgroup != 0u) PreparePixelFunctionLds(context, cb, pixelLdsSubgroup);
        if (state.tessellationCapture != nullptr && !state.stages.mesh) {
            recordCaptureReuseBarrier(context, cb);
            countBarrier(1);
        }
        if (captured) {
            recordCaptureBarrier(context, cb);
            countBarrier(1);
            meshArguments = state.tessellationCapture->header;
            argumentBuffer = meshArguments->Handle();
        } else if (meshIndirect) {
            meshArguments = recordMeshArguments(context, cb, recorder, true, state, draw, *record.indirect, countBarrier, inputs.restartTable);
            argumentBuffer = meshArguments->Handle();
        } else if (gpuIndirect) {
            rewritten = recordIndirectArguments(context, cb, recorder, true, *record.indirect, scratch, argumentSnapshot, argumentBuffer, argumentOffset, countBarrier, &indirectArguments);
        }
        if (record.anchor != nullptr) {
            std::vector<std::shared_ptr<void>> kept;
            RecordDepthAnchorExpand(context, rec, *record.anchor, kept);
            for (auto& object : kept) recorder->Keep(std::move(object));
        }
        // Earlier recorded work (dispatches, the previous draw) wrote the images in the general
        // layout, which a lean draw renders in: no transitions.
        if (!record.reordered.empty()) {
            std::vector<std::shared_ptr<void>> kept;
            RecordSampleOrder(context, rec, record.reorderPass, record.reordered, true, kept);
            for (auto& object : kept) recorder->Keep(std::move(object));
        }
        if (record.maskedDepth) {
            savedDepth = RecordMaskedDepthSave(context, rec, record.maskedDepth->target, record.maskedDepth->extent);
            recorder->Keep(savedDepth);
        }
        for (const auto& write : record.staged) RecordStagedClear(context, cb, *write.temporary);
    } else if (meshIndirect) {
        meshArguments = recordMeshArguments(context, VK_NULL_HANDLE, recorder, true, state, draw, *record.indirect, countBarrier, inputs.restartTable);
        argumentBuffer = meshArguments->Handle();
    } else if (gpuIndirect) {
        rewritten = recordIndirectArguments(context, VK_NULL_HANDLE, recorder, true, *record.indirect, scratch, argumentSnapshot, argumentBuffer, argumentOffset, countBarrier, &indirectArguments);
    }
    };
    const auto recordPassOpen = [&](CommandState& rec, bool secondaryContents) {
    if (continued) {
        record.pipeline->Continue(rec, state, record.masked);
        return;
    }
    APS5_LOG_OUT_DEBUG("Beginning pipeline renderExtent=%ux%u", state.renderExtent.width, state.renderExtent.height);
    record.pipeline->Begin(rec, *record.framebuffer, state.renderExtent, state, record.masked, secondaryContents, VK_IMAGE_LAYOUT_GENERAL, record.samplesDepth);
    };
    DrawNotes notes{.pooled = parallelThis};
    const auto recordBody = [&](CommandState& rec) {
    const auto cb = rec.Commands();
    APS5_LOG_CHARS_OUT_DEBUG("Pipeline Begin OK");
    if (drawBindings != nullptr) {
        resources.BindDrawBindings(cb, record.pipeline->Layout(), *drawBindings);
    } else {
        resources.RecordDrawUse(cb, record.pipeline->Layout(), drawUse.get());
    }
    if (record.pipeline->HeapStages() != 0u) context.bindlessTable->Heap().Bind(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, record.pipeline->Layout(), record.pipeline->HeapStages());
    if (std::ranges::any_of(shaders, [](const CompiledShader& shader) { return shader.program != nullptr && shader.program->functionLdsBuffer; })) BindPixelFunctionLds(context, cb, record.pipeline->Layout());
    if (UsesMeshWindow(shaders)) BindMeshWindow(context, cb, record.pipeline->Layout());
    APS5_LOG_CHARS_OUT_DEBUG("Resources bound");
    pushDrawConstants(*record.pipeline, cb, state, draw, shaders, resources, pushBytes, pushStages, meshArguments != nullptr ? meshArguments->DeviceAddress() : 0, !inputs.restartTable.empty(), inputs.meshLayerStride);
    APS5_LOG_CHARS_OUT_DEBUG("Push constants recorded");
    if (timeEachDraw && Recorder::GpuTimingEnabled()) {
        if (Recorder::DrawStageTimingEnabled()) {
            std::vector<std::pair<std::uint32_t, std::uint64_t>> stages;
            for (const auto& shader : shaders) {
                if (shader.program != nullptr) stages.emplace_back(static_cast<std::uint32_t>(shader.stage), shader.program->variantId);
            }
            eachDrawTiming = recorder->BeginInPassGpuTiming(Recorder::DrawStageTimingKey(stages));
        } else {
            std::uint64_t key = 0;
            for (const auto& shader : shaders) {
                if (shader.program != nullptr && (key == 0 || shader.stage == ShaderRecompiler::ShaderStage::Fragment)) key = shader.program->variantId;
            }
            eachDrawTiming = recorder->BeginInPassGpuTiming(Recorder::DrawTimingKey(key));
        }
    }
    noteDrawFaultToken(context, *recorder, cb, shaders, draw, static_cast<std::uint32_t>(state.stages.mesh.has_value() ? AgcDriver::FaultStage::mesh : AgcDriver::FaultStage::graphics), record.indirect != nullptr ? record.indirect->args : nullptr);
    if (record.stencilReplay.empty()) recordDrawCommands(context, cb, state, draw, inputs, record.indirect, argumentBuffer, argumentOffset, trace, subdraw, notes);
    else recordStencilReplay(context, rec, state, record.masked, draw, inputs, record.indirect, record.stencilReplay, shaders, resources, recorder->CountingSamples(), recorder, notes, pushBytes, pushStages);
    if (record.pipeline->SplitsFaces()) {
        record.pipeline->ContinueBackFaces(rec, state, record.masked);
        recordDrawCommands(context, cb, state, draw, inputs, record.indirect, argumentBuffer, argumentOffset, trace, subdraw, notes);
    }
    if (record.pipeline->SplitsSecondChannel()) {
        record.pipeline->ContinueSecondChannel(rec, state, record.masked);
        const ResumeSamples resume{recorder};
        recorder->HoldSampledDraws();
        recordDrawCommands(context, cb, state, draw, inputs, record.indirect, argumentBuffer, argumentOffset, trace, subdraw, notes);
    }
    };
    if (drawBindings == nullptr) resources.PrepareDrawUse(drawUse.get());
    for (const auto& [reference, pipeline] : record.stencilReplay) recorder->Keep(pipeline);
    if (parallelThis) {
        auto& pool = DeviceRecordingPool(context);
        const auto depthFormat = record.pipeline->DepthFormat();
        const RecordingPool::Inheritance inheritance{depthFormat, HasStencil(depthFormat) ? depthFormat : VK_FORMAT_UNDEFINED, VK_SAMPLE_COUNT_1_BIT, record.pipeline->ColorSlotCount()};
        OrderedAssembly<RecordingPool::Result> assembly;
        const auto sequence = assembly.Reserve();
        recordPassSetup(recording);
        pool.Record(assembly, sequence, inheritance, [&](VkCommandBuffer cb) {
            CommandState pooled;
            pooled.Begin(cb);
            record.pipeline->Continue(pooled, state, record.masked);
            recordBody(pooled);
        });
        auto result = assembly.Take(sequence);
        if (result.error != nullptr) std::rethrow_exception(result.error);
        if (!continued) recordPassOpen(recording, true);
        try {
            if (notes.sampled) {
                if (notes.countingProgram != 0u) recorder->NoteShaderCountedDraw(recording.Commands(), notes.countingProgram);
                else recorder->NoteSampledDraw(recording.Commands(), state.countsSamples);
            }
            recorder->ExecuteSecondary(result.commands, std::move(result.release));
        } catch (...) {
            if (!continued) EndRenderPass(context, recording.Commands());
            throw;
        }
    } else {
        recordPassSetup(recording);
        recordPassOpen(recording, false);
        recordBody(recording);
    }
    if (notes.guestWork) NoteGuestWorkIn(context, recording.Commands());

    recorder->EndGpuTiming(eachDrawTiming);
    if (meshArguments != nullptr) recorder->Keep(meshArguments);
    if (argumentSnapshot != nullptr) recorder->Keep(argumentSnapshot);
    if (state.tessellationCapture != nullptr) {
        recorder->Keep(state.tessellationCapture->header);
        recorder->Keep(state.tessellationCapture->items);
    }
    if (args != nullptr) CountIndirectDraw(record.indirect->path, record.indirect->readMs, rewritten);
    auto checkRecords = indirectRecordCheck(record.indirect);
    APS5_LOG_CHARS_OUT_DEBUG("Draw recorded");
    std::function<void(CommandState&)> storeProxies;
    const bool collapses = record.anchor != nullptr && record.anchor->collapse;
    if (!continued && (!record.proxies.empty() || !record.sampleZeroColors.empty() || !record.reordered.empty() || record.depthLocations || collapses || record.maskedDepth)) {
        storeProxies = [proxies = record.proxies, sampleZeroColors = record.sampleZeroColors, reordered = record.reordered, reorderPass = record.reorderPass, depthLocations = record.depthLocations, collapse = collapses ? std::optional<DepthAnchorExpand>(*record.anchor) : std::nullopt, maskedDepth = record.maskedDepth, savedDepth, context, recorder](CommandState& passRecording) {
            const auto passCommands = passRecording.Commands();
            if (collapse) {
                std::vector<std::shared_ptr<void>> kept;
                RecordDepthAnchorCollapse(context, passRecording, *collapse, kept);
                for (auto& object : kept) recorder->Keep(std::move(object));
            }
            if (maskedDepth) {
                std::vector<std::shared_ptr<void>> kept;
                RecordMaskedDepthRestore(context, passRecording, maskedDepth->target, maskedDepth->extent, maskedDepth->quadPixelMask, savedDepth, kept);
                for (auto& object : kept) recorder->Keep(std::move(object));
            }
            for (const auto& color : sampleZeroColors) color->RecordStore(passCommands);
            for (const auto& proxy : proxies) {
                proxy->RecordAttachmentProxyStore(passCommands, VK_IMAGE_LAYOUT_GENERAL);
                Recorder::CountBarriers(Recorder::CommandClass::Draw, 2);
            }
            if (!reordered.empty()) {
                std::vector<std::shared_ptr<void>> kept;
                RecordSampleOrder(context, passRecording, reorderPass, reordered, false, kept);
                for (auto& object : kept) recorder->Keep(std::move(object));
            }
            if (depthLocations) {
                RecordDepthSampleLocations(context, passCommands, *depthLocations);
                Recorder::CountBarriers(Recorder::CommandClass::Draw, 3);
                recorder->Keep(depthLocations->keep);
            }
        };
    }
    recorder->LeaveRenderPassOpen(passKey, drawTiming, fenced, passAccess, std::move(storeProxies), parallelThis);
    timer.phase(PhaseRecord);
    keepRecordedDraw(*recorder, record.resources, record.pipeline, record.framebuffer, inputs, record.targets, record.targetSlices, state.scissor, std::move(scratch), std::move(checkRecords), record.listed, record.completion, outcome, drawUse, record.spaceKeep != nullptr && *record.spaceKeep != nullptr ? record.spaceKeep->get() : nullptr, drawBindings.get(), shaders);
    timer.phase(PhaseKeep);
    if (heapNeedsBarrier || !record.staged.empty()) {
        const auto merged = recorder->Commands(PassBreak::Draw);
        for (auto& write : record.staged) {
            RecordStagedMerge(context, merged, *write.temporary, write.target, write.mask, write.samples, write.area);
            recorder->Keep(write.temporary);
        }
    }
    if (record.waited) {
        // The wait the dispatch path makes for such work (source 3, "address-based"): the
        // write-back runs before the next packet, so the CPU never reads copied results or
        // touches a leased allocation before they landed.
        Recorder::CountSync(3);
        const auto ownBefore = timer.profile ? Recorder::ThreadWaitedMs() : 0.0;
        recorder->Sync();
        if (timer.profile) ownWaitedMs += Recorder::ThreadWaitedMs() - ownBefore;
        timer.phase(PhaseSync);
    }
}

struct StencilAttachment {
    ColorTarget color{};
    RenderTarget target;
    DeviceBuffer transfer;
    DepthSampleLocations depth;

    static ColorTarget Color(const State& state) {
        ColorTarget result{};
        result.extent = state.depth->extent;
        result.format = VK_FORMAT_R8_UINT;
        result.bytes = static_cast<std::size_t>(result.extent.width) * result.extent.height;
        result.elementBytes = 1u;
        result.exportIndex = 7u;
        result.uintExport = true;
        return result;
    }

    StencilAttachment(const Context& context, const State& state)
        : color(Color(state)), target(context, color, false), transfer(context, color.bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT), depth(DepthSurfaceSampleLocations(context, *state.depth)) {}

    void Load(const Context& context, VkCommandBuffer commands) {
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_STENCIL_BIT, 0, 0, 1};
        copy.imageExtent = {color.extent.width, color.extent.height, 1};
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        context.Resolved(&DeviceFunctions::cmdCopyImageToBuffer, "vkCmdCopyImageToBuffer")(commands, depth.image, VK_IMAGE_LAYOUT_GENERAL, transfer.Handle(), 1, &copy);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        imageBarrier(context, commands, target.Image(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
        copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        context.Resolved(&DeviceFunctions::cmdCopyBufferToImage, "vkCmdCopyBufferToImage")(commands, transfer.Handle(), target.Image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        imageBarrier(context, commands, target.Image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    }

    void Store(const Context& context, VkCommandBuffer commands) {
        imageBarrier(context, commands, target.Image(), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {color.extent.width, color.extent.height, 1};
        context.Resolved(&DeviceFunctions::cmdCopyImageToBuffer, "vkCmdCopyImageToBuffer")(commands, target.Image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, transfer.Handle(), 1, &copy);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
        context.Resolved(&DeviceFunctions::cmdCopyBufferToImage, "vkCmdCopyBufferToImage")(commands, transfer.Handle(), depth.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
    }
};

}

void ValidateStencilAttachment(const Context& context, const State& state) {
    Require(context.independentBlend, "stencil attachment export requires enabled independentBlend");
    Require(LogicOpFromRop(state.colorRop) == VK_LOGIC_OP_COPY, "stencil attachment export refuses a color logic operation");
    Require(state.samples == 1u && state.depth && state.depth->samples == 1u && state.depth->stencilAddress != 0 && HasStencil(state.depth->format), "stencil attachment export requires a single-sample depth/stencil target");
    Require(state.stencilTest && !state.pixelEarlyZ, "stencil attachment export requires a late stencil test");
    Require(state.renderLayers == 1u && state.layerExports == 0u && !state.rectList && !state.stages.mesh && !state.stages.tessellation, "stencil attachment export requires a single-layer vertex draw");
    Require(!state.depthBiasPerFace && !state.dualSourceBlend && state.reversedBlend == 0u, "stencil attachment export refuses face or channel splits");
    Require(context.limits.maxColorAttachments >= 8u && state.blends.size() <= 8u && std::ranges::none_of(state.colors, [](const ColorTarget& color) { return color.exportIndex == 7u; }), "stencil attachment export requires unused color location 7");
    Require(state.blends.size() < 8u || state.blends[7].colorWriteMask == 0u, "stencil attachment export refuses a write mask at color location 7");
    Require(state.renderExtent.width <= state.depth->extent.width && state.renderExtent.height <= state.depth->extent.height, "stencil attachment export render area exceeds the depth target");
    const auto supportedFace = [](const VkStencilOpState& face) { return face.compareOp == VK_COMPARE_OP_ALWAYS && face.failOp == VK_STENCIL_OP_KEEP && face.depthFailOp == VK_STENCIL_OP_KEEP && face.passOp == VK_STENCIL_OP_REPLACE && face.writeMask == 0xffu; };
    Require(supportedFace(state.stencilFront) && supportedFace(state.stencilBack), "stencil attachment export requires ALWAYS, full-byte pass replacement and KEEP on failure on both faces");
}

namespace {

// The state with the outputs the pixel shader lacks masked: Vulkan leaves attachments a pixel
// shader has no output for undefined, so their writes are masked (shaders that only store to
// images or buffers keep their targets as they were). Empty when no mask must change.
std::optional<State> maskedState(const State& state, std::uint32_t fragmentOutputs) {
    std::optional<State> masked;
    for (std::size_t index = 0; index < state.blends.size(); ++index) {
        if ((index < 32 && ((fragmentOutputs >> index) & 1u) != 0) || state.blends[index].colorWriteMask == 0) continue;
        if (!masked.has_value()) masked = state;
        masked->blends[index].colorWriteMask = 0;
    }
    return masked;
}

void noteDepthRendered(const Context& context, const State& state, const Pipeline& pipeline) {
    if (!state.depth || state.depth->samples <= 1u || state.depthAnchorSamples != 0 || !rendersDepthTarget(state)) return;
    NoteDepthSurfaceRendered(context, *state.depth, {state.samples, pipeline.SampleLocationsEnabled(), pipeline.HostSampleLocationGrid(), SampleLocations(state)});
}

std::optional<DepthSampleLocations> passDepthLocations(const Context& context, const State& state, const Pipeline& pipeline) {
    if (!state.depth || state.depth->samples <= 1u || state.depthAnchorSamples != 0 || !state.customSampleLocations || !pipeline.SampleLocationsEnabled()) return std::nullopt;
    auto locations = DepthSurfaceSampleLocations(context, *state.depth);
    locations.grid = pipeline.HostSampleLocationGrid();
    locations.locations = SampleLocations(state);
    return locations;
}

// Debug aid: APS5_DUMP_TARGETS=<n> saves the first n renders of every color target as a raw file
// (u32 width, u32 height, u32 VkFormat, then tightly packed rows).
int DumpTargetLimit() {
    static const int dumpLimit = [] { const char* text = std::getenv("APS5_DUMP_TARGETS"); return text ? std::atoi(text) : 0; }();
    return dumpLimit;
}

// A draw whose targets are all resident is recorded into the device's open batch like a dispatch:
// the CPU does not wait for it, and the drain before it goes away (queue order and the barriers
// keep it behind earlier recorded work); see `recorded` in Draw for the buffers that still need a
// synchronous draw. Other draws keep their own synchronous batch. Debug aid: APS5_SYNC_DRAWS=1
// makes every draw synchronous.
bool RecordDraws() {
    static const bool recordDraws = std::getenv("APS5_SYNC_DRAWS") == nullptr;
    return recordDraws;
}

}

std::optional<std::string> KnownValidationFailure(const Context& context, std::span<const CompiledShader> shaders, const State& state) {
    auto& key = validationKeyScratch();
    if (!ValidationKey(context, shaders, state, key)) return std::nullopt;
    std::lock_guard lock(validationMutex());
    const auto& failures = validationFailures();
    if (const auto found = failures.find(key); found != failures.end()) return found->second;
    return std::nullopt;
}

namespace {

struct TargetBinding {
    ColorTarget color;
    bool gpuTiling = false;
    std::shared_ptr<StorageTexture> resident;
    bool proxied = false;
    std::unique_ptr<Buffer> transfer;
    bool banded = false;
    VkRect2D band{};
    std::size_t bandOffset = 0;
    std::uint32_t bandPitch = 0;
    std::unique_ptr<Buffer> tiled;
    std::unique_ptr<DeviceBuffer> tiledDevice;
    std::unique_ptr<DeviceBuffer> linearDevice;
    std::vector<std::byte> original;
    TileMipLayout mip{};
    std::unique_ptr<RenderTarget> target;
    bool multisampled = false;
    VkImage multisampleImage = VK_NULL_HANDLE;
    std::shared_ptr<void> multisampleOwner;
    std::shared_ptr<SampleZeroColor> sampleZeroColor;
    std::shared_ptr<StagedTemporary> stagedTemporary;
    VkImageView stagedTarget = VK_NULL_HANDLE;
    std::unique_ptr<Buffer> dump;
};

struct DrawWork {
    explicit DrawWork(bool profile) : timer(profile) {}
    std::unique_ptr<StencilAttachment> stencilTarget;
    DrawWork(const DrawWork&) = delete;
    DrawWork& operator=(const DrawWork&) = delete;
    std::shared_ptr<const DrawRecipe>* recipeOut = nullptr;
    DrawRecipeSkip recipeRefusal = DrawRecipeSkip::NoOutput;
    const DrawTraceContext* trace = nullptr;
    std::uint64_t shape = 0;
    const PreparedDraw* preparedDraw = nullptr;
    bool passAttachments = false;
    bool attachmentsFromMemo = false;
    std::vector<std::uint32_t> stencilReferences;
    std::optional<PerformanceTimer> timing;
    DrawTimer timer;
    DrawOutcome outcome;
    const ShaderResources::BuildTiming* built = nullptr;
    double waitedBefore = 0;
    double ownWaitedMs = 0;
    DrawInputs inputs;
    const Pm4::DrawParameters::IndirectDraw* args = nullptr;
    int dumpLimit = 0;
    std::vector<TargetBinding> targets;
    std::vector<VkImageView> targetViews;
    Recorder* recorder = nullptr;
    ResolvedResources resolved;
    IndirectRecord indirect;
    std::vector<Pm4::DrawArguments> records;
    bool completion = false;
    bool listed = false;
    bool recorded = false;
    bool lean = false;
    bool multisampled = false;
    std::optional<State> masked;
    std::vector<std::pair<std::uint32_t, std::shared_ptr<Pipeline>>> stencilReplay;
    std::shared_ptr<Pipeline> pipeline;
    std::vector<std::shared_ptr<StorageTexture>> owners;
    std::vector<std::shared_ptr<void>> framebufferOwners;
    std::shared_ptr<Framebuffer> framebuffer;
    std::vector<SampleOrderTarget> reordered;
    SampleOrderPass reorderPass;
    std::optional<DepthSampleLocations> depthLocations;
    std::optional<DepthAnchorExpand> anchor;
    std::optional<MaskedDepth> maskedDepth;
    bool samplesDepth = false;
    std::shared_ptr<std::shared_ptr<const void>> spaceKeep;
};

void keepHeldSpace(DrawWork& prepared) {
    const auto& resources = prepared.resolved.resources;
    if (prepared.spaceKeep != nullptr || prepared.recorder == nullptr || resources == nullptr || !resources->SpaceReuse() || !resources->SpaceHeld()) return;
    prepared.spaceKeep = reserveSpaceKeep(*prepared.recorder, *resources);
}

bool ShapeMemoEnabled() {
    static const bool enabled = std::getenv("APS5_NO_SHAPE_MEMO") == nullptr;
    return enabled;
}

bool VerifyShapeMemo() {
    static const bool verify = std::getenv("APS5_VERIFY_SHAPE_MEMO") != nullptr;
    return verify;
}

void noteShapeMemoVerified(bool pipeline) {
    static std::atomic<std::uint64_t> targets{0};
    static std::atomic<std::uint64_t> pipelines{0};
    static std::atomic<std::int64_t> last{0};
    (pipeline ? pipelines : targets).fetch_add(1, std::memory_order_relaxed);
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto previous = last.load(std::memory_order_relaxed);
    if (now - previous < 10 || !last.compare_exchange_strong(previous, now)) return;
    std::fprintf(stderr, "[shape-memo] verified %llu targets and %llu pipelines\n", static_cast<unsigned long long>(targets.load()), static_cast<unsigned long long>(pipelines.load()));
}

struct ShapeChoice {
    VkImageLayout attachmentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    std::uint32_t fragmentOutputs = 0;
    std::vector<std::uint64_t> stages;
    std::vector<VkVertexInputBindingDescription> bindings;
    std::vector<VkVertexInputAttributeDescription> attributes;
    std::vector<std::uint32_t> mainKey;
    std::vector<std::uint32_t> fragmentKey;
    std::uint64_t hash = 0;
    std::weak_ptr<Pipeline> pipeline;
};

struct ShapeEntry {
    VkDevice device = VK_NULL_HANDLE;
    std::vector<std::weak_ptr<StorageTexture>> targets;
    std::vector<ShapeChoice> choices;
};

struct ShapeMemoStorage {};
constexpr std::size_t ShapeMemoEntries = 4096;
constexpr std::size_t ShapeMemoChoices = 4;

std::unordered_map<std::uint64_t, ShapeEntry>& shapeMemo() {
    return HostThreadLocal<std::unordered_map<std::uint64_t, ShapeEntry>, ShapeMemoStorage>();
}

const ShapeEntry* findShape(const Context& context, std::uint64_t shape) {
    if (shape == 0 || !ShapeMemoEnabled()) return nullptr;
    const auto& entries = shapeMemo();
    const auto found = entries.find(shape);
    return found == entries.end() || found->second.device != context.device ? nullptr : &found->second;
}

std::shared_ptr<StorageTexture> shapeTarget(const Context& context, std::uint64_t shape, std::size_t index) {
    const auto* entry = findShape(context, shape);
    return entry == nullptr || index >= entry->targets.size() ? nullptr : entry->targets[index].lock();
}

bool sameStages(std::span<const std::uint64_t> kept, std::span<const CompiledShader> shaders) {
    if (kept.size() != shaders.size() * 4u + 1u) return false;
    std::size_t at = 0;
    for (const auto& shader : shaders) {
        const auto identity = shader.program->Identity();
        if (identity.Empty() || kept[at] != static_cast<std::uint64_t>(shader.stage) || kept[at + 1] != identity.low || kept[at + 2] != identity.high || kept[at + 3] != KeyedPushOffset(shader)) return false;
        at += 4;
    }
    return kept[at] == PushConstantStages(shaders);
}

bool sameChoice(const ShapeChoice& choice, const VertexInputLayout& input, const PipelineSetLayouts& layouts, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout, std::uint32_t fragmentOutputs) {
    const auto sameBinding = [](const VkVertexInputBindingDescription& a, const VkVertexInputBindingDescription& b) { return a.binding == b.binding && a.stride == b.stride && a.inputRate == b.inputRate; };
    const auto sameAttribute = [](const VkVertexInputAttributeDescription& a, const VkVertexInputAttributeDescription& b) { return a.location == b.location && a.binding == b.binding && a.format == b.format && a.offset == b.offset; };
    return choice.attachmentLayout == attachmentLayout && choice.fragmentOutputs == fragmentOutputs && std::ranges::equal(choice.bindings, input.bindings, sameBinding) && std::ranges::equal(choice.attributes, input.attributes, sameAttribute) && std::ranges::equal(choice.mainKey, layouts.mainKey) && std::ranges::equal(choice.fragmentKey, layouts.fragmentKey) && sameStages(choice.stages, shaders);
}

std::shared_ptr<Pipeline> shapePipeline(const Context& context, std::uint64_t shape, const VertexInputLayout& input, const PipelineSetLayouts& layouts, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout, std::uint32_t fragmentOutputs) {
    const auto* entry = findShape(context, shape);
    if (entry == nullptr) return nullptr;
    for (const auto& choice : entry->choices) {
        if (!sameChoice(choice, input, layouts, shaders, attachmentLayout, fragmentOutputs)) continue;
        const auto hash = choice.hash;
        const auto& expected = choice.pipeline;
        return TouchCachedPipeline(context, hash, expected);
    }
    return nullptr;
}

void rememberShape(const Context& context, std::uint64_t shape, std::span<const TargetBinding> targets, const std::shared_ptr<Pipeline>* pipeline, std::uint64_t hash, const VertexInputLayout& input, const PipelineSetLayouts& layouts, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout, std::uint32_t fragmentOutputs) {
    if (shape == 0 || !ShapeMemoEnabled()) return;
    auto& entries = shapeMemo();
    if (entries.size() >= ShapeMemoEntries && !entries.contains(shape)) entries.clear();
    auto& entry = entries[shape];
    if (entry.device != context.device) {
        entry = {};
        entry.device = context.device;
    }
    entry.targets.resize(targets.size());
    for (std::size_t index = 0; index < targets.size(); ++index) {
        const auto& resident = targets[index].resident;
        if (resident == nullptr || targets[index].color.arrayLastSlice != 0) entry.targets[index].reset();
        else if (entry.targets[index].owner_before(resident) || resident.owner_before(entry.targets[index])) entry.targets[index] = resident;
    }
    if (pipeline == nullptr || hash == 0) return;
    auto& choices = entry.choices;
    const auto kept = std::ranges::find_if(choices, [&](const ShapeChoice& choice) { return sameChoice(choice, input, layouts, shaders, attachmentLayout, fragmentOutputs); });
    if (kept != choices.end()) {
        kept->hash = hash;
        kept->pipeline = *pipeline;
        std::rotate(choices.begin(), kept, std::next(kept));
        return;
    }
    ShapeChoice choice;
    choice.attachmentLayout = attachmentLayout;
    choice.fragmentOutputs = fragmentOutputs;
    for (const auto& shader : shaders) {
        const auto identity = shader.program->Identity();
        if (identity.Empty()) return;
        choice.stages.insert(choice.stages.end(), {static_cast<std::uint64_t>(shader.stage), identity.low, identity.high, KeyedPushOffset(shader)});
    }
    choice.stages.push_back(PushConstantStages(shaders));
    choice.bindings = input.bindings;
    choice.attributes = input.attributes;
    choice.mainKey.assign(layouts.mainKey.begin(), layouts.mainKey.end());
    choice.fragmentKey.assign(layouts.fragmentKey.begin(), layouts.fragmentKey.end());
    choice.hash = hash;
    choice.pipeline = *pipeline;
    if (choices.size() >= ShapeMemoChoices) choices.pop_back();
    choices.insert(choices.begin(), std::move(choice));
}

bool sameColorTarget(const ColorTarget& a, const ColorTarget& b) {
    return a.address == b.address && a.extent.width == b.extent.width && a.extent.height == b.extent.height && a.format == b.format && a.bytes == b.bytes && a.componentMapping == b.componentMapping && a.tileMode == b.tileMode && a.elementBytes == b.elementBytes && a.packing == b.packing && a.truncation == b.truncation && a.dccAddress == b.dccAddress && a.chainDccAddress == b.chainDccAddress && a.dccAlphaOnMsb == b.dccAlphaOnMsb && a.dccPipeAligned == b.dccPipeAligned && a.cmaskAddress == b.cmaskAddress && a.cmaskBytes == b.cmaskBytes && a.cmaskFastClear == b.cmaskFastClear && a.cmaskLinear == b.cmaskLinear && a.eqaaFragments == b.eqaaFragments && a.surfaceAddress == b.surfaceAddress && a.surfaceExtent.width == b.surfaceExtent.width && a.surfaceExtent.height == b.surfaceExtent.height && a.mipCount == b.mipCount && a.mip == b.mip && a.mipTail == b.mipTail && a.clearWords == b.clearWords && a.slot == b.slot && a.depth == b.depth && a.depthSlice == b.depthSlice && a.arrayAddress == b.arrayAddress && a.arrayLastSlice == b.arrayLastSlice && a.arraySlice == b.arraySlice && a.layers == b.layers && a.exportIndex == b.exportIndex && a.uintExport == b.uintExport && a.volume == b.volume && a.pipeBankXor == b.pipeBankXor && a.samples == b.samples && a.coverageSamples == b.coverageSamples && a.dccControl == b.dccControl && a.fmaskAddress == b.fmaskAddress && a.fmaskPipeBankXor == b.fmaskPipeBankXor && a.partialWriteMask == b.partialWriteMask && a.staged == b.staged && a.stagedMask == b.stagedMask && a.stagedFormat == b.stagedFormat;
}

bool sameDepthTarget(const DepthTarget& a, const DepthTarget& b) {
    return a.address == b.address && a.stencilAddress == b.stencilAddress && a.extent.width == b.extent.width && a.extent.height == b.extent.height && a.format == b.format && std::bit_cast<std::uint32_t>(a.clearDepth) == std::bit_cast<std::uint32_t>(b.clearDepth) && a.clearStencil == b.clearStencil && a.htileAddress == b.htileAddress && a.htileStencil == b.htileStencil && a.samples == b.samples && a.depthSwizzle == b.depthSwizzle && a.pipeBankXor == b.pipeBankXor && a.firstSlice == b.firstSlice && a.lastSlice == b.lastSlice && a.iterate256 == b.iterate256 && a.htilePipeAligned == b.htilePipeAligned && a.htileVrsEncoding == b.htileVrsEncoding && a.htileDepthOnly == b.htileDepthOnly && a.gcn == b.gcn && a.gcnTileMode == b.gcnTileMode && a.gcnSliceTiles == b.gcnSliceTiles && a.gcnDepthTileIndex == b.gcnDepthTileIndex && a.gcnStencilTileIndex == b.gcnStencilTileIndex && a.gcnDepthTileSplit == b.gcnDepthTileSplit && a.gcnStencilTileSplit == b.gcnStencilTileSplit;
}

struct AttachmentMemo {
    bool valid = false;
    VkDevice device = VK_NULL_HANDLE;
    std::uint64_t recorder = 0;
    std::uint64_t generation = 0;
    std::uint64_t epoch = 0;
    std::uint64_t proof = 0;
    std::uint64_t pending = 0;
    std::uint64_t depthSerial = 0;
    std::uint64_t depthReleased = 0;
    std::vector<ColorTarget> colors;
    std::vector<std::weak_ptr<StorageTexture>> residents;
    std::vector<std::uint64_t> versions;
    std::vector<bool> gpuTiling;
    std::vector<bool> proxied;
    std::vector<VkImageView> views;
    std::optional<DepthTarget> depth;
    bool depthWrite = false;
    bool stencilTest = false;
    bool stencilWritten = false;
    VkImageView depthView = VK_NULL_HANDLE;
};

struct AttachmentMemoStorage {};

AttachmentMemo& attachmentMemo() {
    return HostThreadLocal<AttachmentMemo, AttachmentMemoStorage>();
}

}

bool PassAttachmentMemoEnabled() {
    return !RuntimeSwitches::Set(RuntimeSwitch::NoPassAttachmentMemo) && DrawPipelineEnabled() && ShaderResources::EpochProofs();
}

namespace {

bool VerifyPassAttachments() {
    static const bool verify = std::getenv("APS5_VERIFY_PASS_ATTACHMENTS") != nullptr;
    return verify;
}

enum class AttachmentEvent : std::size_t { Hit, NoMemo, Pass, Serials, Targets, Images, Depth, Stored, Ineligible, Verified, Mismatch, Count };

void noteAttachments(AttachmentEvent event) {
    static const bool stats = std::getenv("APS5_PIPELINE_STATS") != nullptr || std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!stats) return;
    static std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(AttachmentEvent::Count)> counts{};
    static std::atomic<std::int64_t> reportedAt{0};
    counts[static_cast<std::size_t>(event)].fetch_add(1, std::memory_order_relaxed);
    const auto tenSeconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count() / 10;
    if (reportedAt.exchange(tenSeconds, std::memory_order_relaxed) == tenSeconds) return;
    std::array<unsigned long long, static_cast<std::size_t>(AttachmentEvent::Count)> taken{};
    for (std::size_t index = 0; index < taken.size(); ++index) taken[index] = counts[index].exchange(0, std::memory_order_relaxed);
    AgcDriver::ProfilePrint_nid_no_patch("[pass-attachments] 10 s: %llu hits; misses: %llu no memo, %llu pass, %llu serials, %llu targets, %llu images, %llu depth; %llu stored, %llu ineligible; verify %llu checked, %llu differed\n", taken[0], taken[1], taken[2], taken[3], taken[4], taken[5], taken[6], taken[7], taken[8], taken[9], taken[10]);
}

bool matchAttachmentMemo(const Context& context, const State& state, InlineList<std::shared_ptr<StorageTexture>, 8>& residents, std::span<const VkImageView> expectedViews) {
    const auto& memo = attachmentMemo();
    const auto miss = [](AttachmentEvent why) { noteAttachments(why); return false; };
    if (!memo.valid || memo.device != context.device) return miss(AttachmentEvent::NoMemo);
    const auto* recorder = Recorder::Active();
    if (recorder == nullptr || recorder->Id() != memo.recorder || !recorder->RenderPassOpen() || recorder->RenderPassGeneration() != memo.generation) return miss(AttachmentEvent::Pass);
    if (GuestMemory::CollectEpoch() != memo.epoch || GuestMemory::ProofSerial() != memo.proof || StorageTexture::PendingSerial() != memo.pending) return miss(AttachmentEvent::Serials);
    if (state.colors.size() != memo.colors.size()) return miss(AttachmentEvent::Targets);
    for (std::size_t index = 0; index < state.colors.size(); ++index) {
        if (!sameColorTarget(state.colors[index], memo.colors[index])) return miss(AttachmentEvent::Targets);
    }
    if (state.depth.has_value() != memo.depth.has_value()) return miss(AttachmentEvent::Depth);
    if (state.depth && overwrittenStencil(state)) return miss(AttachmentEvent::Depth);
    if (state.depth) {
        if (!sameDepthTarget(*state.depth, *memo.depth) || state.depthWrite != memo.depthWrite || state.stencilTest != memo.stencilTest || writesStencilTarget(state) != memo.stencilWritten || DepthSurfacesSerial() != memo.depthSerial || DepthSurfacesReleased() != memo.depthReleased) return miss(AttachmentEvent::Depth);
    }
    if (!expectedViews.empty()) {
        if (expectedViews.size() != memo.views.size() + (state.depth ? 1u : 0u)) return miss(AttachmentEvent::Targets);
        for (std::size_t index = 0; index < memo.views.size(); ++index) {
            if (expectedViews[index] != memo.views[index]) return miss(AttachmentEvent::Targets);
        }
        if (state.depth && expectedViews.back() != memo.depthView) return miss(AttachmentEvent::Depth);
    }
    for (std::size_t index = 0; index < memo.residents.size(); ++index) {
        auto resident = memo.residents[index].lock();
        if (resident == nullptr || resident->Version() != memo.versions[index] || !StorageImageCached(context, resident.get()) || !StorageImageServesMetadata(*resident, SurfaceForTarget(state.colors[index]))) return miss(AttachmentEvent::Images);
        residents.EmplaceBack(std::move(resident));
    }
    return true;
}

bool memoAttachments(const Context& context, const State& state, DrawWork& prepared, bool fill) {
    InlineList<std::shared_ptr<StorageTexture>, 8> residents;
    if (!matchAttachmentMemo(context, state, residents, {})) return false;
    if (!fill) return true;
    const auto& memo = attachmentMemo();
    noteAttachments(AttachmentEvent::Hit);
    auto& targets = prepared.targets;
    auto& targetViews = prepared.targetViews;
    auto matched = residents.Span();
    for (std::size_t index = 0; index < state.colors.size(); ++index) {
        auto& binding = targets[index];
        binding.resident = std::move(matched[index]);
        binding.color = state.colors[index];
        binding.gpuTiling = memo.gpuTiling[index];
        binding.proxied = memo.proxied[index];
        targetViews.push_back(memo.views[index]);
    }
    if (state.depth) targetViews.push_back(memo.depthView);
    return true;
}

void checkAttachmentViews(const State& state, std::span<const VkImageView> views, const auto& residentAt) {
    const auto& memo = attachmentMemo();
    bool same = views.size() == memo.views.size() + (memo.depth ? 1u : 0u);
    for (std::size_t index = 0; same && index < memo.views.size(); ++index) same = residentAt(index) == memo.residents[index].lock() && views[index] == memo.views[index];
    if (same && state.depth) same = views.back() == memo.depthView;
    noteAttachments(same ? AttachmentEvent::Verified : AttachmentEvent::Mismatch);
    if (!same) {
        static std::atomic<int> reports{0};
        if (reports.fetch_add(1, std::memory_order_relaxed) < 20) std::fprintf(stderr, "[pass-attachments] verify: the memo's attachments differ from the full lookup (target 0x%llx, depth 0x%llx)\n", static_cast<unsigned long long>(state.hasColorTarget ? state.color.address : 0), static_cast<unsigned long long>(state.depth ? state.depth->address : 0));
    }
}

void checkAttachments(const State& state, const DrawWork& prepared) {
    checkAttachmentViews(state, prepared.targetViews, [&](std::size_t index) { return prepared.targets[index].resident; });
}

void storeAttachmentMemoHeader(AttachmentMemo& memo, const Context& context, const State& state, const Recorder& recorder, std::uint64_t epoch, std::span<const VkImageView> views) {
    memo.valid = true;
    memo.device = context.device;
    memo.recorder = recorder.Id();
    memo.generation = recorder.RenderPassGeneration();
    memo.epoch = epoch;
    memo.proof = GuestMemory::ProofSerial();
    memo.pending = StorageTexture::PendingSerial();
    memo.depthSerial = DepthSurfacesSerial();
    memo.depthReleased = DepthSurfacesReleased();
    memo.colors.assign(state.colors.begin(), state.colors.end());
    memo.residents.clear();
    memo.versions.clear();
    memo.gpuTiling.clear();
    memo.proxied.clear();
    memo.views.clear();
    memo.depth = state.depth;
    memo.depthWrite = state.depthWrite;
    memo.stencilTest = state.stencilTest;
    memo.stencilWritten = state.depth ? writesStencilTarget(state) : false;
    memo.depthView = state.depth ? views.back() : VK_NULL_HANDLE;
}

void rememberAttachments(const Context& context, const State& state, const DrawWork& prepared) {
    auto& memo = attachmentMemo();
    const auto* recorder = prepared.recorder;
    const auto epoch = GuestMemory::CollectEpoch();
    const bool eligible = epoch != 0 && recorder != nullptr && recorder->RenderPassOpen() && prepared.dumpLimit == 0 && (!state.depth || state.depth->samples == 1u) && prepared.targetViews.size() == prepared.targets.size() + (state.depth ? 1u : 0u) && std::ranges::all_of(prepared.targets, [](const TargetBinding& binding) { return !binding.multisampled && binding.resident != nullptr && binding.target == nullptr && binding.stagedTemporary == nullptr && binding.dump == nullptr && !binding.color.staged && binding.color.partialWriteMask == 0; });
    if (!eligible) {
        memo.valid = false;
        noteAttachments(AttachmentEvent::Ineligible);
        return;
    }
    storeAttachmentMemoHeader(memo, context, state, *recorder, epoch, prepared.targetViews);
    for (std::size_t index = 0; index < prepared.targets.size(); ++index) {
        const auto& binding = prepared.targets[index];
        memo.residents.emplace_back(binding.resident);
        memo.versions.push_back(binding.resident->Version());
        memo.gpuTiling.push_back(binding.gpuTiling);
        memo.proxied.push_back(binding.proxied);
        memo.views.push_back(prepared.targetViews[index]);
    }
    noteAttachments(AttachmentEvent::Stored);
}

void rememberRecipeAttachments(const Context& context, const State& state, const Recorder* recorder, std::span<const std::shared_ptr<StorageTexture>> residents, std::span<const VkImageView> views) {
    auto& memo = attachmentMemo();
    const auto epoch = GuestMemory::CollectEpoch();
    const bool eligible = epoch != 0 && recorder != nullptr && recorder->RenderPassOpen() && (!state.depth || state.depth->samples == 1u) && views.size() == residents.size() + (state.depth ? 1u : 0u) && std::ranges::all_of(residents, [](const std::shared_ptr<StorageTexture>& resident) { return resident != nullptr; }) && std::ranges::all_of(state.colors, [](const ColorTarget& color) { return color.samples == 1u && !color.staged && color.partialWriteMask == 0; });
    if (!eligible) {
        memo.valid = false;
        noteAttachments(AttachmentEvent::Ineligible);
        return;
    }
    storeAttachmentMemoHeader(memo, context, state, *recorder, epoch, views);
    for (std::size_t index = 0; index < residents.size(); ++index) {
        memo.residents.emplace_back(residents[index]);
        memo.versions.push_back(residents[index]->Version());
        memo.gpuTiling.push_back(state.colors[index].tileMode == ColorTileMode::RenderTarget && context.detiler != nullptr);
        memo.proxied.push_back(false);
        memo.views.push_back(views[index]);
    }
    noteAttachments(AttachmentEvent::Stored);
}

bool storesIntoResident(const ShaderResources& resources, const StorageTexture& resident) {
    return std::ranges::any_of(resources.StorageImages(), [&](const std::pair<VkImage, bool>& image) { return image.first == resident.Image() && image.second; });
}

bool VerifyTargetMemo() {
    static const bool verify = std::getenv("APS5_VERIFY_TARGET_MEMO") != nullptr;
    return verify;
}

bool TargetMemoEnabled() {
    static const bool cached = std::getenv("APS5_NO_TEXTURE_CACHE") == nullptr;
    return cached && !RuntimeSwitches::Set(RuntimeSwitch::NoTargetMemo) && ShaderResources::EpochProofs();
}

struct TargetProof {
    std::uint64_t epoch = 0;
    std::uint64_t proofs = 0;
    std::uint64_t pending = 0;
    std::uint64_t unwatch = 0;
    std::uint64_t allocations = 0;
    std::uint64_t surfaces = 0;
    std::uint64_t released = 0;
    std::uint64_t claims = 0;
    const Recorder* recorder = nullptr;
    VkDevice device = VK_NULL_HANDLE;
    bool operator==(const TargetProof&) const = default;
    const char* MovedBefore(const TargetProof& after) const {
        if (epoch != after.epoch) return "epoch";
        if (surfaces != after.surfaces) return "surfaces";
        return released != after.released ? "released" : nullptr;
    }
};

TargetProof currentTargetProof(const Context& context) {
    return {GuestMemory::CollectEpoch(), GuestMemory::ProofSerial(), StorageTexture::PendingSerial(), GuestMemory::UnwatchSerial(), GuestAllocations::GuestAllocationsGeneration_nid_postfix(), DepthSurfacesSerial(), DepthSurfacesReleased(), MultisampleClaimSerial(), Recorder::Active(), context.device};
}

void appendTargetRange(std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges, std::uint64_t start, std::uint64_t bytes) {
    if (start == 0 || bytes == 0 || bytes > std::numeric_limits<std::uint64_t>::max() - start) return;
    ranges.emplace_back(start, start + bytes);
}

void appendColorTargetRanges(std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges, const ColorTarget& color) {
    const auto targetBytes = std::max<std::size_t>(color.bytes, 1u);
    const auto keys = std::max<std::size_t>(colorKeyCount(color, color.bytes), 1u);
    appendTargetRange(ranges, color.address, targetBytes);
    appendTargetRange(ranges, color.surfaceAddress, targetBytes);
    appendTargetRange(ranges, color.arrayAddress, targetBytes);
    appendTargetRange(ranges, color.dccAddress, keys);
    appendTargetRange(ranges, color.chainDccAddress, keys);
    std::uint64_t cmask = std::max(color.cmaskBytes, color.cmaskSliceBytes);
    if (color.cmaskSliceBytes != 0 && color.layers > 1 && color.cmaskSliceBytes <= std::numeric_limits<std::uint64_t>::max() / color.layers) cmask = std::max(cmask, static_cast<std::uint64_t>(color.cmaskSliceBytes) * color.layers);
    appendTargetRange(ranges, color.cmaskAddress, std::max<std::uint64_t>(cmask, 1u));
    appendTargetRange(ranges, color.fmaskAddress, std::max<std::size_t>(color.gcnFmaskBytes, 1u));
}

std::uint64_t layeredTargetSpan(std::uint64_t planeBytes, std::uint64_t pitch, std::uint32_t layers) {
    if (layers <= 1 || pitch == 0 || planeBytes > std::numeric_limits<std::uint64_t>::max() - (layers - 1u) * pitch) return planeBytes;
    return static_cast<std::uint64_t>(layers - 1u) * pitch + planeBytes;
}

void appendDepthTargetRanges(std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges, const DepthTarget& depth) {
    const bool d16 = depth.format == VK_FORMAT_D16_UNORM || depth.format == VK_FORMAT_D16_UNORM_S8_UINT;
    const auto depthBytes = DepthPlaneBytes(depth, d16 ? 2u : 4u);
    const auto stencilBytes = DepthPlaneBytes(depth, 1u);
    const auto htileBytes = DepthHtileBytes(depth);
    appendTargetRange(ranges, depth.address, layeredTargetSpan(depthBytes, depth.depthSlicePitch, depth.layers));
    appendTargetRange(ranges, depth.stencilAddress, layeredTargetSpan(stencilBytes, depth.stencilSlicePitch, depth.layers));
    appendTargetRange(ranges, depth.htileAddress, layeredTargetSpan(htileBytes, depth.htileSlicePitch, depth.layers));
}

bool allocationProofOnlyMoved(const TargetProof& before, const TargetProof& after) {
    if (before.allocations == after.allocations) return false;
    TargetProof adjusted = after;
    adjusted.allocations = before.allocations;
    return adjusted == before;
}

struct TargetAllocationChangesStorage {};

bool allocationChangesDisjoint(std::uint64_t since, std::uint64_t current, std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) {
    if (since >= current) return false;
    auto& changes = HostThreadLocal<std::vector<std::pair<std::uint64_t, std::uint64_t>>, TargetAllocationChangesStorage>();
    changes.clear();
    std::uint64_t actual = 0;
    if (!GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(since, changes, actual) || actual != current) return false;
    for (const auto& change : changes) {
        for (const auto& range : ranges) {
            if (change.first < range.second && range.first < change.second) return false;
        }
    }
    return true;
}


struct DepthFootprint {
    std::uint64_t address = 0;
    std::uint64_t stencilAddress = 0;
    std::uint64_t htileAddress = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t samples = 0;
    bool d16 = false;
    bool sliced = false;
    bool gcn = false;
    std::uint32_t gcnSliceTiles = 0;
    bool operator==(const DepthFootprint&) const = default;
};

std::optional<DepthFootprint> depthFootprint(const std::optional<DepthTarget>& depth) {
    if (!depth) return std::nullopt;
    return DepthFootprint{depth->address, depth->stencilAddress, depth->htileAddress, depth->extent.width, depth->extent.height, depth->samples,
        depth->format == VK_FORMAT_D16_UNORM || depth->format == VK_FORMAT_D16_UNORM_S8_UINT, depth->firstSlice != 0u || depth->lastSlice != 0u, depth->gcn, depth->gcnSliceTiles};
}

struct ColorMemo {
    struct Attachment {
        std::weak_ptr<StorageTexture> resident;
        bool proxied = false;
        VkImageView view = VK_NULL_HANDLE;
    };
    bool valid = false;
    TargetProof proof;
    std::vector<ColorTarget> descriptors;
    std::vector<Attachment> attachments;
    std::optional<DepthFootprint> clearOfDepth;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> allocationRanges;
};

struct DepthMemo {
    bool valid = false;
    TargetProof proof;
    std::optional<DepthTarget> descriptor;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> allocationRanges;
};

struct TargetMemo {
    ColorMemo colors;
    DepthMemo depth;
    void Invalidate() {
        colors.valid = false;
        depth.valid = false;
    }
};

struct TargetMemoStorage {};
TargetMemo& ThreadTargetMemo() {
    return HostThreadLocal<TargetMemo, TargetMemoStorage>();
}
thread_local std::uint64_t targetMemoBuilds = 0;
std::atomic<const TargetMemo*> targetMemoOwner{nullptr};

constexpr std::array<const char*, static_cast<std::size_t>(TargetMemoEvent::Count)> TargetMemoEventNames{
    "lookup", "hit", "overlap cached", "overlap computed", "accept", "accept without depth", "depth hit", "avoided refresh lookups",
    "invalid", "thread changed", "descriptor", "resident gone", "resident evicted", "depth overlap", "metadata",
    "epoch", "proofs", "pending", "unwatch", "allocations", "surfaces", "released", "claims", "recorder", "device",
    "post-depth invalidated", "depth fallback", "admission", "recipe invalidated", "build", "verify checked"
};

std::array<ProfileCounter, static_cast<std::size_t>(TargetMemoEvent::Count)>& targetMemoEvents() {
    static std::array<ProfileCounter, static_cast<std::size_t>(TargetMemoEvent::Count)> events;
    return events;
}

const bool targetMemoProfiled = std::getenv("APS5_PROFILE_TARGET_MEMO") != nullptr || std::getenv("APS5_PROFILE_DRAW") != nullptr;

void noteTargetMemo(TargetMemoEvent event, std::uint64_t count = 1) {
    if (targetMemoProfiled) targetMemoEvents()[static_cast<std::size_t>(event)].Add(count);
#ifdef TRACY_ENABLE
    static std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(TargetMemoEvent::Count)> counts{};
    const auto index = static_cast<std::size_t>(event);
    TracyCPlotI(TargetMemoEventNames[index], static_cast<std::int64_t>(counts[index].fetch_add(count, std::memory_order_relaxed) + count));
#endif
}

void reportTargetMemo() {
    using Clock = std::chrono::steady_clock;
    static std::atomic<std::int64_t> reported{Clock::now().time_since_epoch().count()};
    static std::array<std::uint64_t, static_cast<std::size_t>(TargetMemoEvent::Count)> previous{};
    const auto now = Clock::now().time_since_epoch().count();
    auto last = reported.load(std::memory_order_relaxed);
    if (Clock::duration(now - last) < std::chrono::seconds(10) || !reported.compare_exchange_strong(last, now, std::memory_order_relaxed)) return;
    std::string line;
    for (std::size_t index = 0; index < previous.size(); ++index) {
        const auto total = targetMemoEvents()[index].Sum();
        const auto count = total - previous[index];
        previous[index] = total;
        if (count == 0) continue;
        line += (line.empty() ? " " : ", ") + std::string(TargetMemoEventNames[index]) + " " + std::to_string(count);
    }
    AgcDriver::ProfilePrint_nid_no_patch("[target-memo] (10 s, all threads):%s\n", line.empty() ? " none" : line.c_str());
}

bool colorProofMatches(const TargetProof& before, const TargetProof& after) {
    if (before == after) return true;
    const auto note = [&](bool changed, TargetMemoEvent event) { if (changed) noteTargetMemo(event); };
    note(before.epoch != after.epoch, TargetMemoEvent::Epoch);
    note(before.proofs != after.proofs, TargetMemoEvent::Proofs);
    note(before.pending != after.pending, TargetMemoEvent::Pending);
    note(before.unwatch != after.unwatch, TargetMemoEvent::Unwatch);
    note(before.allocations != after.allocations, TargetMemoEvent::Allocations);
    note(before.surfaces != after.surfaces, TargetMemoEvent::Surfaces);
    note(before.released != after.released, TargetMemoEvent::Released);
    note(before.claims != after.claims, TargetMemoEvent::Claims);
    note(before.recorder != after.recorder, TargetMemoEvent::Recorder);
    note(before.device != after.device, TargetMemoEvent::Device);
    return false;
}

bool memoProofMatches(const TargetProof& before, const TargetProof& after, std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges, bool report) {
    if (before == after) return true;
    if (!allocationProofOnlyMoved(before, after)) return report ? colorProofMatches(before, after) : false;
    if (!allocationChangesDisjoint(before.allocations, after.allocations, ranges)) {
        if (report) noteTargetMemo(TargetMemoEvent::Allocations);
        return false;
    }
    return true;
}


bool ownsTargetMemo(TargetMemo& memo) {
    if (targetMemoOwner.load(std::memory_order_relaxed) == &memo) return true;
    targetMemoOwner.store(&memo, std::memory_order_relaxed);
    if (memo.colors.valid || memo.depth.valid) noteTargetMemo(TargetMemoEvent::ThreadChanged);
    memo.Invalidate();
    return false;
}

void dropTargetMemo() {
    if (targetMemoOwner.load(std::memory_order_relaxed) == nullptr) return;
    ThreadTargetMemo().Invalidate();
    targetMemoOwner.store(nullptr, std::memory_order_relaxed);
}

bool colorTargetOverlapsDepth(const State& state, const ColorTarget& color, const StorageTexture& resident) {
    if (!state.depth) return false;
    const auto& descriptor = resident.Descriptor();
    return DepthTargetOverlaps(*state.depth, descriptor.baseAddress, resident.GuestBytes()) ||
        (descriptor.dccAddress != 0 && DepthTargetOverlaps(*state.depth, descriptor.dccAddress, std::max<std::uint64_t>(resident.GuestBytes() / 256u, 1u))) ||
        (color.dccAddress != 0 && DepthTargetOverlaps(*state.depth, color.dccAddress, std::max<std::size_t>(colorKeyCount(color, color.bytes), 1u))) ||
        (color.chainDccAddress != 0 && DepthTargetOverlaps(*state.depth, color.chainDccAddress, std::max<std::size_t>(colorKeyCount(color, color.bytes), 1u))) ||
        (color.cmaskAddress != 0 && DepthTargetOverlaps(*state.depth, color.cmaskAddress, color.cmaskBytes));
}

bool colorOverlapsDepth(const State& state, const TargetBinding& binding) {
    return colorTargetOverlapsDepth(state, binding.color, *binding.resident);
}

bool metadataProved(const ColorTarget& color) {
    const auto keys = std::max<std::size_t>(colorKeyCount(color, color.bytes), 1u);
    const bool proved = (color.dccAddress == 0 || GuestMemory::CollectWrites(color.dccAddress, keys) != 0) &&
        (color.chainDccAddress == 0 || GuestMemory::CollectWrites(color.chainDccAddress, keys) != 0) &&
        (color.cmaskAddress == 0 || cmaskProved(color.cmaskAddress, color.cmaskBytes, cmaskTileSet(color)));
    if (!proved) noteTargetMemo(TargetMemoEvent::Metadata);
    return proved;
}

void rememberTargets(const State& state, std::span<const TargetBinding> targets, std::span<const VkImageView> views, const TargetProof& proof) {
    ++targetMemoBuilds;
    noteTargetMemo(TargetMemoEvent::Build);
    auto& colors = ThreadTargetMemo().colors;
    auto& depth = ThreadTargetMemo().depth;
    const bool enabled = TargetMemoEnabled() && proof.epoch != 0;
    colors.valid = enabled && !targets.empty() && std::ranges::all_of(targets, [&](const TargetBinding& binding) {
        return binding.resident != nullptr && binding.resident->Cached() && !binding.multisampled && binding.color.fmaskAddress == 0 && !binding.resident->OtherPendingOverlaps() && !colorOverlapsDepth(state, binding) && metadataProved(binding.color);
    });
    if (colors.valid) {
        colors.proof = proof;
        colors.clearOfDepth = depthFootprint(state.depth);
        colors.descriptors.assign(state.colors.begin(), state.colors.end());
        colors.attachments.resize(targets.size());
        colors.allocationRanges.clear();
        for (const auto& target : targets) {
            appendColorTargetRanges(colors.allocationRanges, target.color);
            const auto& image = target.resident->Descriptor();
            appendTargetRange(colors.allocationRanges, image.baseAddress, target.resident->GuestBytes());
            appendTargetRange(colors.allocationRanges, image.dccAddress, std::max<std::uint64_t>(target.resident->GuestBytes() / 256u, 1u));
        }
        if (state.depth) appendDepthTargetRanges(colors.allocationRanges, *state.depth);
        for (std::size_t index = 0; index < targets.size(); ++index) colors.attachments[index] = {targets[index].resident, targets[index].proxied, views[index]};
    }
    depth.valid = enabled && (!state.depth || state.depth->samples == 1u);
    if (depth.valid) {
        depth.proof = proof;
        depth.descriptor = state.depth;
        depth.allocationRanges.clear();
        if (state.depth) appendDepthTargetRanges(depth.allocationRanges, *state.depth);
    }
}

bool sameColorTargetSurface(const ColorTarget& a, const ColorTarget& b) {
    if (a == b) return true;
    if (a.arrayLastSlice != 0 || b.arrayLastSlice != 0 || !(a.volume || a.depth > 1) || !(b.volume || b.depth > 1)) return false;
    auto adjusted = b;
    adjusted.depthSlice = a.depthSlice;
    adjusted.layers = a.layers;
    return a == adjusted;
}

void rememberRecipeTargets(const State& state, std::span<const std::shared_ptr<StorageTexture>> residents, std::span<const VkImageView> views, const TargetProof& proof) {
    ++targetMemoBuilds;
    noteTargetMemo(TargetMemoEvent::Build);
    auto& colors = ThreadTargetMemo().colors;
    auto& depth = ThreadTargetMemo().depth;
    const bool enabled = TargetMemoEnabled() && proof.epoch != 0;
    colors.valid = enabled && !residents.empty() && residents.size() == state.colors.size();
    for (std::size_t index = 0; colors.valid && index < residents.size(); ++index) {
        const auto& resident = residents[index];
        const auto& color = state.colors[index];
        colors.valid = resident != nullptr && resident->Cached() && color.fmaskAddress == 0 && !resident->OtherPendingOverlaps() && !colorTargetOverlapsDepth(state, color, *resident) && metadataProved(color);
    }
    if (colors.valid) {
        colors.proof = proof;
        colors.clearOfDepth = depthFootprint(state.depth);
        colors.descriptors.assign(state.colors.begin(), state.colors.end());
        colors.attachments.resize(residents.size());
        colors.allocationRanges.clear();
        for (std::size_t index = 0; index < residents.size(); ++index) {
            appendColorTargetRanges(colors.allocationRanges, state.colors[index]);
            const auto& image = residents[index]->Descriptor();
            appendTargetRange(colors.allocationRanges, image.baseAddress, residents[index]->GuestBytes());
            appendTargetRange(colors.allocationRanges, image.dccAddress, std::max<std::uint64_t>(residents[index]->GuestBytes() / 256u, 1u));
        }
        if (state.depth) appendDepthTargetRanges(colors.allocationRanges, *state.depth);
        for (std::size_t index = 0; index < residents.size(); ++index) colors.attachments[index] = {residents[index], false, views[index]};
    }
    depth.valid = enabled && (!state.depth || state.depth->samples == 1u);
    if (depth.valid) {
        depth.proof = proof;
        depth.descriptor = state.depth;
        depth.allocationRanges.clear();
        if (state.depth) appendDepthTargetRanges(depth.allocationRanges, *state.depth);
    }
}

bool repeatRecipeColors(const State& state, const TargetProof& proof, std::span<const std::weak_ptr<StorageTexture>> recipeTargets, std::span<const VkImageView> recipeViews, InlineList<std::shared_ptr<StorageTexture>, 8>& targets) {
    auto& memo = ThreadTargetMemo().colors;
    thread_local std::uint32_t lookups = 0;
    if (targetMemoProfiled && (++lookups & 4095u) == 0u) reportTargetMemo();
    if (state.colors.empty()) return false;
    noteTargetMemo(TargetMemoEvent::Lookup);
    if (!memo.valid || !TargetMemoEnabled()) {
        noteTargetMemo(TargetMemoEvent::Invalid);
        return false;
    }
    if (!memoProofMatches(memo.proof, proof, memo.allocationRanges, true)) return false;
    memo.proof = proof;
    auto& depth = ThreadTargetMemo().depth;
    if (depth.valid && !depth.descriptor && memoProofMatches(depth.proof, proof, depth.allocationRanges, false)) depth.proof = proof;
    if (memo.descriptors.size() != state.colors.size()) {
        noteTargetMemo(TargetMemoEvent::Descriptor);
        return false;
    }
    for (std::size_t index = 0; index < state.colors.size(); ++index) {
        if (!sameColorTargetSurface(memo.descriptors[index], state.colors[index]) || memo.attachments[index].proxied || memo.attachments[index].view != recipeViews[index]) {
            noteTargetMemo(TargetMemoEvent::Descriptor);
            return false;
        }
    }
    const auto footprint = depthFootprint(state.depth);
    const bool overlapKnown = footprint == memo.clearOfDepth && !RuntimeSwitches::Set(RuntimeSwitch::NoTargetMemoOverlapCache);
    InlineList<std::shared_ptr<StorageTexture>, 8> matched;
    for (std::size_t index = 0; index < state.colors.size(); ++index) {
        auto resident = memo.attachments[index].resident.lock();
        if (resident == nullptr || !resident->Cached()) {
            noteTargetMemo(resident == nullptr ? TargetMemoEvent::ResidentGone : TargetMemoEvent::ResidentEvicted);
            return false;
        }
        if (resident != recipeTargets[index].lock()) {
            noteTargetMemo(TargetMemoEvent::Descriptor);
            return false;
        }
        if (VerifyTargetMemo()) Require(overlapKnown ? !colorTargetOverlapsDepth(state, state.colors[index], *resident) : true, "APS5_VERIFY_TARGET_MEMO: a cached depth overlap differs from its computation");
        if (!overlapKnown && colorTargetOverlapsDepth(state, state.colors[index], *resident)) {
            noteTargetMemo(TargetMemoEvent::DepthOverlap);
            return false;
        }
        matched.EmplaceBack(std::move(resident));
    }
    targets = std::move(matched);
    noteTargetMemo(TargetMemoEvent::Hit);
    noteTargetMemo(overlapKnown ? TargetMemoEvent::OverlapCached : TargetMemoEvent::OverlapComputed);
    if (!overlapKnown) memo.clearOfDepth = footprint;
    return true;
}

bool repeatColors(const Context& context, const State& state, const TargetProof& proof, std::vector<TargetBinding>& targets, std::vector<VkImageView>& views) {
    auto& memo = ThreadTargetMemo().colors;
    thread_local std::uint32_t lookups = 0;
    if (targetMemoProfiled && (++lookups & 4095u) == 0u) reportTargetMemo();
    if (state.colors.empty()) return false;
    noteTargetMemo(TargetMemoEvent::Lookup);
    if (!memo.valid || !TargetMemoEnabled()) {
        noteTargetMemo(TargetMemoEvent::Invalid);
        return false;
    }
    if (!memoProofMatches(memo.proof, proof, memo.allocationRanges, true)) return false;
    memo.proof = proof;
    auto& depth = ThreadTargetMemo().depth;
    if (depth.valid && !depth.descriptor && memoProofMatches(depth.proof, proof, depth.allocationRanges, false)) depth.proof = proof;
    if (memo.descriptors.size() != state.colors.size()) {
        noteTargetMemo(TargetMemoEvent::Descriptor);
        return false;
    }
    for (std::size_t index = 0; index < state.colors.size(); ++index) {
        if (!sameColorTargetSurface(memo.descriptors[index], state.colors[index]) || (memo.descriptors[index] != state.colors[index] && memo.attachments[index].proxied)) {
            noteTargetMemo(TargetMemoEvent::Descriptor);
            return false;
        }
    }
    const auto footprint = depthFootprint(state.depth);
    const bool overlapKnown = footprint == memo.clearOfDepth && !RuntimeSwitches::Set(RuntimeSwitch::NoTargetMemoOverlapCache);
    for (std::size_t index = 0; index < targets.size(); ++index) {
        auto& binding = targets[index];
        binding.resident = memo.attachments[index].resident.lock();
        if (binding.resident == nullptr || !binding.resident->Cached()) {
            noteTargetMemo(binding.resident == nullptr ? TargetMemoEvent::ResidentGone : TargetMemoEvent::ResidentEvicted);
            return false;
        }
        binding.color = state.colors[index];
        if (VerifyTargetMemo()) Require(overlapKnown ? !colorOverlapsDepth(state, binding) : true, "APS5_VERIFY_TARGET_MEMO: a cached depth overlap differs from its computation");
        if (!overlapKnown && colorOverlapsDepth(state, binding)) {
            noteTargetMemo(TargetMemoEvent::DepthOverlap);
            return false;
        }
        binding.gpuTiling = binding.color.tileMode == ColorTileMode::RenderTarget && context.detiler != nullptr;
        binding.proxied = memo.attachments[index].proxied;
        const bool exact = memo.descriptors[index] == binding.color;
        views.push_back(exact ? memo.attachments[index].view : binding.resident->AttachmentView(binding.color.format, binding.color.mip, binding.color.depthSlice, binding.color.layers, binding.color.arraySlice));
    }
    noteTargetMemo(TargetMemoEvent::Hit);
    noteTargetMemo(overlapKnown ? TargetMemoEvent::OverlapCached : TargetMemoEvent::OverlapComputed);
    if (!overlapKnown) memo.clearOfDepth = footprint;
    return true;
}

VkImageView repeatDepth(const Context& context, const State& state, const TargetProof* proof) {
    auto& memo = ThreadTargetMemo().depth;
    if (!state.depth || !memo.valid || !TargetMemoEnabled() || targetMemoOwner.load(std::memory_order_relaxed) != &ThreadTargetMemo() || !memo.descriptor) return VK_NULL_HANDLE;
    const auto current = proof != nullptr ? *proof : currentTargetProof(context);
    if (!memoProofMatches(memo.proof, current, memo.allocationRanges, false)) return VK_NULL_HANDLE;
    if (*memo.descriptor != *state.depth) return VK_NULL_HANDLE;
    memo.proof = current;
    return RepeatDepthSurfaceView(context, *state.depth, state.depthWrite, writesStencilTarget(state));
}

const char* targetObligation(const Context& context, const State& state, std::span<const TargetBinding> targets, bool repeatedDepth) {
    for (const auto& binding : targets) {
        const auto& color = binding.color;
        const auto layers = color.arrayLastSlice != 0 ? color.layers : 0u;
        if (const auto* owed = binding.resident->RefreshObligation(layers != 0 ? color.arraySlice : 0u, layers)) return owed;
        if (const auto* owed = DepthPlanesObligation(context.device, color.MemoryAddress(), color.bytes)) return owed;
        if (color.cmaskAddress == 0 || cmaskProved(color.cmaskAddress, color.cmaskBytes, cmaskTileSet(color))) continue;
        std::vector<std::uint32_t> cleared;
        if (readCmask(color, CmaskLayout(color.extent.width, color.extent.height), cleared) != CmaskState::Expanded) return "a CMASK clear";
    }
    return repeatedDepth ? DepthTargetObligation(context, *state.depth, state.depthWrite) : nullptr;
}

bool prepareDraw(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, std::span<const GuestMemorySnapshot> snapshots, DrawWork& prepared, const std::function<bool()>& deviceCurrent) {
    auto*& recipeOut = prepared.recipeOut;
    const auto refuseRecipe = [&](DrawRecipeSkip why) {
        if (recipeOut != nullptr) prepared.recipeRefusal = why;
        recipeOut = nullptr;
    };
    const bool stencilAttachment = std::ranges::any_of(shaders, [](const CompiledShader& shader) { return shader.program != nullptr && shader.program->stencilAttachmentExport; });
    if (stencilAttachment) {
        Require(std::ranges::count_if(shaders, [](const CompiledShader& shader) { return shader.program != nullptr && shader.program->stencilAttachmentExport; }) == 1 && shaders.back().stage == ShaderRecompiler::ShaderStage::Fragment && shaders.back().program->stencilAttachmentExport, "stencil attachment export requires exactly one fragment stage");
        ValidateStencilAttachment(context, state);
        prepared.passAttachments = false;
        recipeOut = nullptr;
    }
    auto& stencilReferences = prepared.stencilReferences;
    for (const auto& shader : shaders) {
        if (shader.program != nullptr && !shader.program->stencilReferences.empty()) {
            Require(shader.stage == ShaderRecompiler::ShaderStage::Fragment && stencilReferences.empty(), "stencil replay requires exactly one fragment stage");
            stencilReferences = shader.program->stencilReferences;
        }
    }
    if (!stencilReferences.empty()) {
        Require(!state.primitiveRestart && !state.rectList && !state.quadList && !state.stages.mesh && !state.stages.tessellation && (state.topology == VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST || StencilReplayStrip(context, state, shaders, StencilReplaySplits(stencilReferences.size()))), "stencil replay supports triangle lists, and triangle strips whose triangles share one face state and have no flat parameters, without restart, mesh or tessellation");
        Require(!state.depthBiasPerFace && !ShadersWriteMemory(shaders), "stencil replay refuses face splits and shader memory writes");
        Require(std::ranges::all_of(shaders, [](const CompiledShader& shader) { return shader.program != nullptr && shader.program->stencilReplaySafe && (shader.stage == ShaderRecompiler::ShaderStage::Vertex || shader.stage == ShaderRecompiler::ShaderStage::Fragment); }), "stencil replay refuses stages with side effects, clocks, subgroup dependencies or primitive ID inputs");
        if (stencilReferences.size() == 256u) {
            static std::once_flag unbounded;
            std::call_once(unbounded, [] { APS5_LOG_CHARS_OUT("Stencil replay: a draw replays all 256 stencil reference values because its pixel shader's export is not bounded"); });
        }
        for (const auto& shader : shaders) {
            if (shader.stage != ShaderRecompiler::ShaderStage::Vertex) continue;
            Require((shader.program->hostSubgroupSize == 1u || shader.program->hostSubgroupSize == context.subgroup.subgroupSize) && shader.program->spirv.size() >= 5u && shader.program->spirv.Version() >= 0x00010000u && shader.program->spirv.Version() < 0x00010600u, "stencil replay vertex subgroup contract differs from the physical device");
        }
        Require(static_cast<std::uint64_t>(draw.firstInstance) + draw.instanceCount <= 0x100000000ull && (draw.indexed || static_cast<std::uint64_t>(draw.firstVertex) + draw.indexCount <= 0x100000000ull), "stencil replay draw indices overflow");
        Require(!state.depth || HasStencil(state.depth->format), "stencil replay requires an eight-bit stencil format");
        refuseRecipe(DrawRecipeSkip::StencilReplay);
    }
    if (state.quadList || StripPatches(state, shaders)) refuseRecipe(DrawRecipeSkip::QuadList);
    if (context.recorder != nullptr) context.recorder->BoundKeptBytes();
    auto& timing = prepared.timing.emplace("Graphics.Draw");
    // APS5_PROFILE_DRAW prints the time of each phase of the draw (microseconds) and the [draws] totals.
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    auto& timer = prepared.timer;
    timer = DrawTimer(profile);
    auto& outcome = prepared.outcome;
    auto& built = prepared.built;
    // The thread's GPU waits so far: the difference at the report, less the draw's own syncs
    // (`ownWaitedMs`, sampled around them), is what this draw waited for through the flush hook
    // (nested in the draw's hold, see DrawOutcome::hookWaitUs).
    const auto waitedBefore = prepared.waitedBefore = profile ? Recorder::ThreadWaitedMs() : 0.0;
    auto& ownWaitedMs = prepared.ownWaitedMs;
    const auto report = [&](const char* suffix) { reportDrawEnd(state, timer, built, outcome, waitedBefore, ownWaitedMs, suffix); };
    auto& inputs = prepared.inputs;
    std::optional<DrawPlan> inlinePlan;
    const DrawPlan& plan = takePlan(context, state, draw, shaders, prepared.preparedDraw, inlinePlan, outcome, timer);
    const auto planSource = inlinePlan.has_value() ? PlanSource::Inline : PlanSource::Prepared;
    if (VerifyDrawPlan()) requireDrawPlanTaken(context, state, draw, shaders, plan, planSource);
    if (plan.nothing) return false;
    inputs = prepareDrawInputs(context, state, draw, shaders, plan, timer, timing, deviceCurrent);
    if (inputs.result != DrawResult::Handled) return false;
    if (inputs.nothing) return false;
    const auto* args = prepared.args = draw.indirect ? &*draw.indirect : nullptr;
    const auto indexBytes = inputs.indexBytes;
    const int dumpLimit = prepared.dumpLimit = DumpTargetLimit();
    auto& targets = prepared.targets;
    targets.resize(state.colors.size());
    auto& targetViews = prepared.targetViews;
    const bool verifyAttachments = prepared.passAttachments && VerifyPassAttachments() && memoAttachments(context, state, prepared, false);
    prepared.attachmentsFromMemo = prepared.passAttachments && !VerifyPassAttachments() && memoAttachments(context, state, prepared, true);
    const bool memoActive = TargetMemoEnabled();
    if (!memoActive) dropTargetMemo();
    const bool memoConsulted = memoActive && !prepared.attachmentsFromMemo;
    const bool memoServes = memoConsulted && (!verifyAttachments || VerifyTargetMemo());
    bool targetsUsed = false;
    TargetProof targetProof;
    TargetProof admissionProof;
    bool repeatedColors = false;
    if (memoConsulted) {
        static_cast<void>(ownsTargetMemo(ThreadTargetMemo()));
        targetProof = currentTargetProof(context);
        admissionProof = targetProof;
    }
    if (memoServes) {
        targetsUsed = true;
        repeatedColors = repeatColors(context, state, targetProof, targets, targetViews);
    }
    const auto prepareColors = [&] {
        if (targetsUsed) {
            targets.clear();
            targets.resize(state.colors.size());
        }
        targetsUsed = true;
        targetViews.clear();
        for (const auto& color : state.colors) {
            if (color.samples != 1u || color.dccAddress == 0) continue;
            const auto keyCount = colorKeyCount(color, color.bytes);
            if (GuestMemory::Accessible(reinterpret_cast<const void*>(color.dccAddress), keyCount, true)) continue;
            const auto keys = CurrentDccKeys(color.dccAddress, color.bytes);
            if (IsDccClear(keys) || keys == DccKeys::ClearSingle) RequireDccKeysWritable(color.dccAddress, color.bytes, keyCount);
        }
        std::vector<std::shared_ptr<void>> bound;
        for (const auto& color : state.colors) {
            if (color.samples > 1) bound.push_back(ResidentMultisampleOwner(context, color.staged ? StagedMergeTarget(color) : color));
        }
        for (std::size_t index = 0; index < state.colors.size(); ++index) {
            auto& binding = targets[index];
            binding.color = state.colors[index];
            const auto& color = binding.color;
            binding.gpuTiling = color.tileMode == ColorTileMode::RenderTarget && context.detiler != nullptr;
            if (color.samples > 1) {
                const DrawMultisampleAttachments attachments(bound);
                binding.multisampled = true;
                timer.phase(PhaseSetup);
                if (color.staged) {
                    const auto packed = StagedMergeTarget(color);
                    binding.stagedTemporary = AcquireStagedTemporary(context, color.extent, color.samples);
                    PrepareMultisampleTargetForDraw_nid_no_patch(context, packed);
                    static_cast<void>(MultisampleTargetView(context, packed, binding.multisampleOwner, &binding.multisampleImage));
                    bound.push_back(binding.multisampleOwner);
                    binding.stagedTarget = MultisampleTargetStorageView(context, TargetMergeSurface(packed));
                    Require(MultisampleTargetStorable(context, packed), "a partial write of a multisampled packed color target needs a multisample image of this form to allow storage");
                    targetViews.push_back(binding.stagedTemporary->View());
                    timer.phase(PhaseReadTarget);
                    continue;
                }
                PrepareMultisampleTargetForDraw_nid_no_patch(context, color);
                targetViews.push_back(MultisampleTargetView(context, color, binding.multisampleOwner, &binding.multisampleImage));
                bound.push_back(binding.multisampleOwner);
                timer.phase(PhaseReadTarget);
                continue;
            }
            APS5_LOG_OUT_DEBUG("Creating color target %zu address=0x%llx bytes=%llu extent=%ux%u", index, static_cast<unsigned long long>(color.address), static_cast<unsigned long long>(color.bytes), color.extent.width, color.extent.height);
            const ColorTargetLayout colorLayout(color.extent.width, color.extent.height, color.tileMode, color.elementBytes);
            const auto viewBytes = colorViewBytes(color, colorLayout.Bytes());
            static_cast<void>(FlushDepthPlanes(color.address, viewBytes, DepthPlaneScope::Whole));
            RetireDepthSurfaces(context.device, color.address, viewBytes);
            ClaimMultisampleTargetMemory(color.address, viewBytes);
            if (color.fmaskAddress != 0) GuardOneFragmentFmask(context, color);
            constexpr VkBufferUsageFlags copies = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
            timer.phase(PhaseSetup);
            // Debug aid: APS5_NO_RESIDENT_TARGETS=1 copies every target in and out again.
            static const bool residentTargets = std::getenv("APS5_NO_RESIDENT_TARGETS") == nullptr;
            static const bool residentLinear = std::getenv("APS5_NO_RESIDENT_LINEAR") == nullptr;
            const bool linearResident = residentLinear && residentTargets && context.detiler != nullptr && color.tileMode == ColorTileMode::Linear && (ExistingHostImportFor(context, color.address, colorLayout.Bytes()) != nullptr || (GuestMemory::Watched(color.address, colorLayout.Bytes()) && HostImportFor(context, color.address, colorLayout.Bytes(), ImportRequester::ColorTarget) != nullptr));
            if ((binding.gpuTiling || ((!ColorTileModeIsLinear(color.tileMode) || linearResident) && context.detiler != nullptr)) && residentTargets) {
                // The lookup refreshes the image on every draw (StorageTexture::Refresh: FlushPending,
                // CollectWrites over the target's pages, the DCC key scan of TextureClearKeys, then
                // UnchangedSince). The page walk is skipped while the worker's collect epoch lasts
                // (GuestMemory::BumpCollectEpoch: ordering points of the queue, or every packet under
                // APS5_PACKET_EPOCH=1); the key scan runs on every lookup regardless. Lookups of a
                // millisecond or more are counted apart; the [texture] line says how many uploaded.
                binding.resident = refreshResidentTarget(context, state, color, outcome, profile, [&] {
                    if (color.arrayLastSlice != 0) {
                        Require(color.dccAddress == 0 && (color.cmaskAddress == 0 || !ColorTileModeIsGcn(color.tileMode)) && AttachmentProxyFormat(context, color.format) == VK_FORMAT_UNDEFINED, "a slice of a 2D array color target with DCC, PS4 CMASK or an attachment proxy has no resident array image");
                        const auto array = ArraySurfaceForTarget(color);
                        // DecodeColorBuffer offsets slice s by s times this size; every slice the image stores must agree.
                        const auto sliceBytes = ColorTileModeIsGcn(color.tileMode) ? static_cast<std::uint64_t>(color.bytes) : ComputeSurfaceSize(ComputeElementMipLayout(ColorTextureTileMode(color.tileMode), color.elementBytes, color.surfaceExtent.width, color.surfaceExtent.height, color.mipCount), 1);
                        const auto geometry = DescribeSurface(array);
                        for (std::uint32_t slice = 0; slice <= color.arrayLastSlice; ++slice) Require(geometry.GuestLayerOffset(slice) == slice * sliceBytes, "the array image's layer pitch differs from the color view's slice offset");
                        Require(color.surfaceAddress == color.arrayAddress + color.arraySlice * sliceBytes, "the array image's layer pitch differs from the color view's slice offset");
                        auto resident = CachedStorageLayers(context, array, color.arraySlice, color.layers);
                        Require(resident->Attachable(), "storage format cannot be a color attachment");
                        return resident;
                    }
                    const auto surface = SurfaceForTarget(color);
                    auto resident = RepeatStorageSurface(context, surface, shapeTarget(context, prepared.shape, index));
                    if (resident != nullptr && VerifyShapeMemo()) {
                        Require(CachedStorageSurface(context, surface) == resident, "APS5_VERIFY_SHAPE_MEMO: the shape memo's resident target differs from the storage cache's");
                        noteShapeMemoVerified(false);
                    }
                    if (resident == nullptr) resident = CachedStorageSurface(context, surface);
                    Require(resident->Attachable(), "storage format cannot be a color attachment");
                    Require(color.volume || color.mipCount > 1 || color.depth > 1 || resident->GuestBytes() == colorLayout.Bytes(), "resident image layout differs from the color layout");
                    return resident;
                });
            }
            if (binding.resident != nullptr) {
                binding.proxied = AttachmentProxyFormat(context, color.format) != VK_FORMAT_UNDEFINED;
                if (binding.proxied || binding.resident->AllowsViewFormat(color.format)) {
                    timer.phase(PhaseReadTarget);
                    targetViews.push_back(binding.proxied ? binding.resident->AttachmentProxyView() : binding.resident->AttachmentView(color.format, color.mip, color.depthSlice, color.layers, color.arraySlice));
                    continue;
                }
                binding.resident.reset();
            }
            Require(color.layers == 1, "layered rendering into a 2D array color target needs the resident image of its array");
            Require(color.arraySlice == 0 || !ColorTileModeIsXor(color.tileMode), "rendering into a slice of a 2D array color target with an XOR tile mode needs the resident image of its array");
            materializeCmaskClear(context, color, nullptr);
            Require(!color.mipTail || binding.gpuTiling, "rendering into a packed mip tail requires the GPU tiled fallback");
            Require(color.depth == 1 && (!color.volume || (color.mipCount == 1 && color.tileMode == ColorTileMode::Linear)), "rendering into a 3D color target needs the resident image of its surface");
            if (binding.gpuTiling) {
                binding.mip = color.mipTail ? ComputeColorTargetMipLayout(color.tileMode, color.elementBytes, color.surfaceExtent.width, color.surfaceExtent.height, color.mipCount, color.mip) : ColorTargetMip(color, colorLayout);
                binding.tiled = std::make_unique<Buffer>(context, colorLayout.Bytes(), copies);
                binding.tiledDevice = std::make_unique<DeviceBuffer>(context, colorLayout.Bytes(), copies | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
                binding.linearDevice = std::make_unique<DeviceBuffer>(context, colorLayout.LinearBytes(), copies | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
                binding.original.resize(colorLayout.Bytes());
                GuestMemory::Read(color.address, binding.original, colorLayout.Alignment());
                std::memcpy(binding.tiled->Bytes().data(), binding.original.data(), binding.original.size());
            } else {
                const auto x0 = static_cast<std::uint32_t>(std::max(state.scissor.offset.x, 0));
                const auto y0 = static_cast<std::uint32_t>(std::max(state.scissor.offset.y, 0));
                const auto x1 = std::min<std::uint32_t>(x0 + state.scissor.extent.width, color.extent.width);
                const auto y1 = std::min<std::uint32_t>(y0 + state.scissor.extent.height, color.extent.height);
                binding.banded = color.tileMode == ColorTileMode::Linear && color.dccAddress == 0 && x0 < x1 && y0 < y1 && (x1 - x0 < color.extent.width || y1 - y0 < color.extent.height);
                if (binding.banded) {
                    binding.band = {{static_cast<std::int32_t>(x0), static_cast<std::int32_t>(y0)}, {x1 - x0, y1 - y0}};
                    binding.bandOffset = colorLayout.Offset(x0, y0);
                    binding.bandPitch = static_cast<std::uint32_t>(colorLayout.Bytes() / (std::size_t{color.extent.height} * color.elementBytes));
                    const auto bandBytes = colorLayout.Offset(x1 - 1, y1 - 1) + color.elementBytes - binding.bandOffset;
                    binding.transfer = std::make_unique<Buffer>(context, bandBytes, copies);
                    binding.original.resize(bandBytes);
                    GuestMemory::Read(color.address + binding.bandOffset, binding.original, color.elementBytes);
                    std::memcpy(binding.transfer->Bytes().data(), binding.original.data(), bandBytes);
                } else {
                    binding.transfer = std::make_unique<Buffer>(context, colorLayout.LinearBytes(), copies);
                    binding.original = ReadColorTarget(color, binding.transfer->Bytes());
                }
            }
            PerformanceTrace::Transferred(TransferReason::ColorTargetUpload, binding.gpuTiling ? binding.original.size() : binding.transfer->Bytes().size());
            // A fast-cleared DCC target holds its clear value wherever the draw does not write.
            if (color.dccAddress != 0 && !CurrentRenderOverride().disableDcc) {
                const auto keys = CurrentDccKeys(color.dccAddress, colorLayout.Bytes());
                if (IsDccClear(keys) || keys == DccKeys::ClearSingle) RequireDccKeysWritable(color.dccAddress, colorLayout.Bytes(), colorKeyCount(color, colorLayout.Bytes()));
                if (IsDccClear(keys)) {
                    const auto pixels = binding.gpuTiling ? binding.tiled->Bytes() : binding.transfer->Bytes();
                    if (keys == DccKeys::ClearRegister) {
                        const auto texel = clearTexel(color, keys);
                        for (std::size_t offset = 0; offset + color.elementBytes <= pixels.size(); offset += color.elementBytes) std::memcpy(pixels.data() + offset, texel.data(), color.elementBytes);
                    } else if (!FillDccClear(ColorTargetDccClearFormat(color), keys, color.dccAlphaOnMsb, pixels)) {
                        static std::set<std::pair<std::uint64_t, int>> reported;
                        if (reported.size() < 32 && reported.insert({color.address, static_cast<int>(keys)}).second) std::fprintf(stderr, "[gpu] color target 0x%llx (VkFormat %d) has %s DCC keys; its stored texels are used\n", static_cast<unsigned long long>(color.address), static_cast<int>(color.format), DccKeysName(keys));
                        if (binding.gpuTiling) std::memcpy(pixels.data(), binding.original.data(), binding.original.size());
                        else binding.original = ReadColorTarget(color, pixels);
                    }
                }
            }
            timer.phase(PhaseReadTarget);
            binding.target = std::make_unique<RenderTarget>(context, color, state.blends.at(color.exportIndex).blendEnable != 0);
            targetViews.push_back(binding.target->View());
        }
    };
    if (!repeatedColors && !prepared.attachmentsFromMemo) prepareColors();
    const auto prepareDepth = [&] {
        noteTargetMemo(TargetMemoEvent::DepthFallback);
        return DepthSurfaceViewWithStencilWriteIntent(context, *state.depth, state.depthWrite, state.stencilTest, writesStencilTarget(state), overwrittenStencil(state));
    };
    auto depthView = memoServes ? repeatDepth(context, state, repeatedColors ? &targetProof : nullptr) : VkImageView{VK_NULL_HANDLE};
    bool repeatedDepth = state.depth && depthView != VK_NULL_HANDLE;
    if (repeatedDepth) noteTargetMemo(TargetMemoEvent::DepthHit);
    if (state.depth && !repeatedDepth && !prepared.attachmentsFromMemo) depthView = prepareDepth();
    if (repeatedColors && (targetMemoOwner.load(std::memory_order_relaxed) != &ThreadTargetMemo() || !colorProofMatches(targetProof, currentTargetProof(context)) || !std::ranges::all_of(targets, [](const TargetBinding& binding) { return binding.resident->Cached(); }))) {
        noteTargetMemo(TargetMemoEvent::PostDepthInvalidated);
        repeatedColors = false;
        admissionProof = currentTargetProof(context);
        prepareColors();
        if (state.depth) depthView = prepareDepth();
        repeatedDepth = false;
    }
    if (repeatedColors) {
        for (const auto& binding : targets) {
            binding.resident->NoteProved();
            binding.resident->NoteUsed(Recorder::SubmittedBatches());
        }
        noteTargetMemo(TargetMemoEvent::Accept);
        if (state.depth && !repeatedDepth) noteTargetMemo(TargetMemoEvent::AcceptWithDepthMiss);
        if (!VerifyTargetMemo()) noteTargetMemo(TargetMemoEvent::AvoidedRefreshLookups, targets.size());
    }
    if ((repeatedColors || repeatedDepth) && VerifyTargetMemo()) {
        noteTargetMemo(TargetMemoEvent::VerifyChecked);
        const auto verifyProof = currentTargetProof(context);
        const auto ownProofBreaks = GuestMemory::OwnProofBreaks();
        const auto ownPendingMoves = StorageTexture::OwnPendingMoves();
        const auto ownRefreshWork = StorageTexture::OwnRefreshWork();
        const auto* owed = targetObligation(context, state, repeatedColors ? std::span<const TargetBinding>(targets) : std::span<const TargetBinding>{}, repeatedDepth);
        Require(owed == nullptr, std::string("APS5_VERIFY_TARGET_MEMO: a repeated target skipped ") + (owed != nullptr ? owed : ""));
        if (repeatedColors) {
            const auto repeatedViews = targetViews;
            std::vector<std::shared_ptr<StorageTexture>> repeatedResidents;
            for (const auto& binding : targets) repeatedResidents.push_back(binding.resident);
            prepareColors();
            Require(repeatedViews == targetViews && std::ranges::equal(repeatedResidents, targets, {}, {}, &TargetBinding::resident), "APS5_VERIFY_TARGET_MEMO: a repeated color differs from its lookup");
        }
        if (repeatedDepth) {
            const auto fullDepth = prepareDepth();
            Require(fullDepth == depthView, "APS5_VERIFY_TARGET_MEMO: a repeated depth differs from its lookup");
        }
        const auto* moved = StorageTexture::OwnRefreshWork() != ownRefreshWork ? "image content" : GuestMemory::OwnProofBreaks() != ownProofBreaks ? "proofs" : StorageTexture::OwnPendingMoves() != ownPendingMoves ? "pending" : verifyProof.MovedBefore(currentTargetProof(context));
        Require(moved == nullptr, std::string("APS5_VERIFY_TARGET_MEMO: a repeated target's lookup moved ") + (moved != nullptr ? moved : ""));
    }
    if (state.depth && state.depthAnchorSamples != 0) {
        Require(!prepared.attachmentsFromMemo && !repeatedDepth, "a depth target expanded for a color-writing draw was taken from a remembered attachment");
        auto& anchor = prepared.anchor.emplace();
        anchor.source = DepthSurfaceAnchorSource(context, *state.depth, anchor.sourceRendered);
        anchor.twin = DepthSurfaceAnchorTwin(context, *state.depth, state.samples);
        depthView = anchor.twin.view;
    }
    if (state.depth && !prepared.attachmentsFromMemo) targetViews.push_back(depthView);
    if (memoConsulted) {
        const bool retainedOwner = ownsTargetMemo(ThreadTargetMemo());
        const auto preparedProof = currentTargetProof(context);
        const bool unchangedDepth = (ThreadTargetMemo().depth.valid && ThreadTargetMemo().depth.proof == preparedProof &&
            (repeatedDepth || (!state.depth && !ThreadTargetMemo().depth.descriptor))) ||
            (state.depth && state.depth->samples != 1u && !ThreadTargetMemo().depth.valid);
        const bool unchanged = retainedOwner && repeatedColors && ThreadTargetMemo().colors.valid &&
            ThreadTargetMemo().colors.proof == preparedProof && unchangedDepth;
        if (admissionProof == preparedProof) {
            if (!unchanged) rememberTargets(state, targets, targetViews, preparedProof);
        } else {
            noteTargetMemo(TargetMemoEvent::Admission);
            ThreadTargetMemo().Invalidate();
        }
    }
    if (verifyAttachments) checkAttachments(state, prepared);
    auto& stencilTarget = prepared.stencilTarget;
    if (stencilAttachment) {
        stencilTarget = std::make_unique<StencilAttachment>(context, state);
        targetViews.insert(std::prev(targetViews.end()), stencilTarget->target.View());
    }
    timer.phase(PhasePrepare);
    const bool recordDraws = RecordDraws();
    auto* recorder = prepared.recorder = Recorder::Active();
    bool recordable = !stencilAttachment && recordDraws && recorder != nullptr && dumpLimit == 0 && std::all_of(targets.begin(), targets.end(), [](const TargetBinding& binding) { return binding.resident != nullptr || binding.multisampled; });
    auto& resolved = prepared.resolved;
    std::vector<std::shared_ptr<void>> attachmentOwners;
    for (const auto& binding : targets) {
        if (binding.multisampled) attachmentOwners.push_back(binding.multisampleOwner);
    }
    const DrawMultisampleAttachments attachments(attachmentOwners);
    resolved = resolveDrawResources(context, state, draw, shaders, snapshots, indexBytes, recordable, plan, outcome, timer);
    if (profile) resolvedDrawResources.fetch_add(1, std::memory_order_relaxed);
    if (stopAfterResolve.load(std::memory_order_relaxed) != 0) {
        const auto stop = stopAfterResolve.exchange(0, std::memory_order_relaxed);
        if (stop == 1) return false;
        if (stop == 2) throw std::runtime_error("injected failure after the draw's resources were resolved");
    }
    auto& resources = resolved.resources;
    for (std::size_t index = 0; index < targets.size(); ++index) {
        auto& binding = targets[index];
        if (binding.color.partialWriteMask == 0 || binding.multisampled || binding.resident == nullptr || binding.proxied || storesIntoResident(*resources, *binding.resident)) continue;
        const auto& color = binding.color;
        binding.resident = refreshResidentTarget(context, state, color, outcome, profile, [&] { return color.arrayLastSlice != 0 ? CachedStorageLayers(context, ArraySurfaceForTarget(color), color.arraySlice, color.layers) : CachedStorageSurface(context, SurfaceForTarget(color)); });
        if (binding.resident != nullptr) targetViews[index] = binding.resident->AttachmentView(color.format, color.mip, color.depthSlice, color.layers, color.arraySlice);
    }
    if (args != nullptr && args->capturedRecords && std::ranges::any_of(targets, [&](const TargetBinding& binding) {
            if (resources->ReadsImage(binding.resident.get()) || resources->ReadsImageRange(binding.color.MemoryAddress(), binding.color.bytes)) return true;
            return (binding.proxied || binding.multisampled) &&
                   (!resources->SampledTextures().empty() || !resources->StorageImages().empty());
        })) {
        inputs.result = DrawResult::NeedsIndividualRecords;
        return false;
    }
    if (!stencilReferences.empty() && resources->ChecksFaults()) recordable = false;
    if (!stencilReferences.empty()) {
        const auto readImages = resources->StorageImages();
        const auto inputOverlaps = [&](std::uint64_t address, std::uint64_t bytes) {
            return std::ranges::any_of(inputs.inPlaceReads, [&](const auto& range) { return address < range.second && range.first < address + bytes; });
        };
        for (const auto& target : targets) {
            const bool imageRead = target.resident != nullptr && std::ranges::any_of(readImages, [&](const auto& image) { return image.first == target.resident->Image(); });
            Require(!imageRead && !resources->ReadsImage(target.resident.get()) && !resources->ReadsOverlap(target.color.MemoryAddress(), static_cast<std::size_t>(target.color.bytes)) && !inputOverlaps(target.color.MemoryAddress(), target.color.bytes), "stencil replay refuses attachment feedback reads");
        }
        if (state.depth) {
            const bool layered = state.depth->layers != 1u;
            const auto layeredBytes = layered ? static_cast<std::size_t>(std::max<std::uint64_t>({state.depth->depthSlicePitch, state.depth->stencilSlicePitch, static_cast<std::uint64_t>(DepthSliceBytes(state.depth->extent, 4u))}) * (state.depth->layers - 1u) + DepthSliceBytes(state.depth->extent, 4u)) : std::size_t{0};
            const auto& depth = *state.depth;
            const bool d16 = depth.format == VK_FORMAT_D16_UNORM || depth.format == VK_FORMAT_D16_UNORM_S8_UINT;
            const auto planeBytes = [&](std::uint32_t bytesPerTexel) { return DepthPlaneBytes(depth, bytesPerTexel); };
            const std::array<std::pair<std::uint64_t, std::uint64_t>, 2> planes{{{depth.address, layered ? layeredBytes : planeBytes(d16 ? 2u : 4u)}, {depth.stencilAddress, layered ? layeredBytes : planeBytes(1u)}}};
            const auto boundPlane = [&](std::uint64_t address, std::uint64_t length) {
                return std::ranges::any_of(planes, [&](const auto& plane) { return plane.first != 0u && address < plane.first + plane.second && plane.first < address + length; });
            };
            const auto planeRead = [&](const auto& plane) { return plane.first != 0u && (resources->DescriptorRangesOverlap(plane.first, static_cast<std::size_t>(plane.second), resolved.moved) || inputOverlaps(plane.first, plane.second)); };
            const auto movedRead = [&](const ShaderResources::MovedBuffer& entry) { return entry.address != 0u && boundPlane(entry.address, entry.size); };
            Require(!std::ranges::any_of(planes, planeRead) && !std::ranges::any_of(resolved.moved, movedRead), "stencil replay refuses depth or stencil feedback reads");
            for (const auto& shader : shaders) {
                for (const auto& binding : shader.program->bindings) {
                    if (binding.role != ShaderRecompiler::DescriptorRole::GuestImages && binding.role != ShaderRecompiler::DescriptorRole::ImageTable) continue;
                    for (std::size_t offset = 0; offset + 8u <= binding.guestDescriptor.size(); offset += 8u) {
                        const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(offset, 8u);
                        if (words[0] == 0u && (words[1] & 0xffu) == 0u) continue;
                        const auto texture = DecodeTextureResource(words);
                        if (!DepthSurfaceAt(context, words, texture)) continue;
                        const auto sampledBytes = static_cast<std::uint64_t>(texture.width) * texture.height * 4u * std::max(texture.samples, 1u) * (static_cast<std::uint64_t>(texture.depthOrLastArray) + 1u);
                        Require(!boundPlane(texture.baseAddress, sampledBytes), "stencil replay refuses sampled depth-surface feedback");
                    }
                }
            }
        }
    }
    const auto& contentKey = resolved.contentKey;
    const bool cacheable = resolved.cacheable;
    built = resolved.built;
    // The memory-state decision of an indirect draw, made here after the resource build (which may
    // retire imports and wait for recorded work) and before anything is recorded, exactly as
    // VulkanDevice::dispatch decides for DISPATCH_INDIRECT: the GPU reads the records in place from
    // the host import unless storage-image results are pending over them (flushed, then synced), a
    // label or a copied buffer's write-back still has to land on them, or they are not imported; in
    // those cases (and with APS5_NO_GPU_INDIRECT_DRAW=1) the CPU reads them through the flush hook
    // and records plain draws with the same per-dimension rules. The import pointer stays valid:
    // refreshImports runs only under GuestMemory::GpuMutex, held here, and a retired import's
    // buffer is kept while the recorder is busy.
    auto& indirect = prepared.indirect;
    indirect.args = args;
    auto& records = prepared.records;
    if (args != nullptr && args->capturedRecords) {
        indirect.path.reset();
        indirect.records = *args->capturedRecords;
    } else if (args != nullptr) {
        static const bool gpuIndirectDraws = std::getenv("APS5_NO_GPU_INDIRECT_DRAW") == nullptr;
        const auto decide = [&](std::uint64_t address, std::size_t bytes, const HostImport*& import) {
            const auto views = GuestViewsOf(address, bytes);
            const auto anyView = [&](const auto& matches) { return std::ranges::any_of(views, [&](const auto& view) { return matches(view.first, static_cast<std::size_t>(view.second - view.first)); }); };
            bool stored = false;
            for (const auto& [begin, end] : views) stored |= StorageTexture::FlushPending(begin, static_cast<std::size_t>(end - begin), nullptr, "indirect draw arguments");
            if (stored) {
                if (recorder != nullptr) {
                    Recorder::CountSync(2);
                    recorder->Sync();
                }
                return IndirectDrawPath::PendingImage;
            }
            if (recorder != nullptr && anyView([&](std::uint64_t at, std::size_t length) { return recorder->PendingLabelIn(at, length); })) return IndirectDrawPath::PendingLabelOrCopy;
            const auto overlaps = [&](const auto& writer) { return anyView([&](std::uint64_t at, std::size_t length) { return writer->CopiedWritesOverlap(at, length); }); };
            if (context.copiedWriters != nullptr && std::any_of(context.copiedWriters->begin(), context.copiedWriters->end(), overlaps)) return IndirectDrawPath::PendingLabelOrCopy;
            if (std::any_of(DrawCopiedWriters()->begin(), DrawCopiedWriters()->end(), overlaps)) return IndirectDrawPath::PendingLabelOrCopy;
            if ((import = HostImportFor(context, address, bytes)) == nullptr) return IndirectDrawPath::NotImported;
            static const bool settledReads = std::getenv("APS5_NO_SETTLED_INDIRECT_READ") == nullptr;
            const auto written = [&](std::uint64_t at, std::size_t length) { return Recorder::SnapshotWriteOverlaps(at, length) || recorder->QueuedStoreOverlaps(at, length) || !recorder->PendingWriteSettled(at, length); };
            if (settledReads && recorder != nullptr && !LeaseWritesPending() && !anyView(written)) return IndirectDrawPath::Settled;
            return IndirectDrawPath::Gpu;
        };
        const auto rangeBytes = args->RangeBytes();
        if (rangeBytes == 0) {
            report(" indirect draw without records");
            return false;
        }
        Require(rangeBytes <= std::numeric_limits<std::size_t>::max(), "indirect draw record range overflow");
        if (!stencilReferences.empty()) indirect.path = IndirectDrawPath::StencilReplay;
        else if (!gpuIndirectDraws) indirect.path = IndirectDrawPath::Disabled;
        else if (inputs.listRestartPrimitive != 0) indirect.path = IndirectDrawPath::FeatureGap;
        else indirect.path = decide(args->arguments, static_cast<std::size_t>(rangeBytes), indirect.argumentImport);
        if (indirect.path == IndirectDrawPath::Gpu && args->countIndirect) {
            Require(context.drawIndirectCount, "indirect draw count without VK_KHR_draw_indirect_count must be resolved by the driver");
            const auto countPath = decide(args->countAddress, 4, indirect.countImport);
            if (countPath != IndirectDrawPath::Settled) indirect.path = countPath;
        }
        if (!shaders.empty() && shaders.front().program != nullptr) {
            const bool writerPending = indirect.path == IndirectDrawPath::PendingImage || indirect.path == IndirectDrawPath::PendingLabelOrCopy;
            NoteIndirectRecordsRead(shaders.front().program->variantId, indirect.path != IndirectDrawPath::Gpu && indirect.path != IndirectDrawPath::QuadList && !writerPending);
        }
        if (indirect.path != IndirectDrawPath::Gpu) {
            // The reads wait for the producing batch through the flush hook, as the driver's
            // resolve did for every indirect dispatch before its GPU path.
            const auto readStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            FinishLeaseWrites();
            FlushGpuWritesAtEveryView(args->arguments, static_cast<std::size_t>(rangeBytes));
            if (args->countIndirect) FlushGpuWritesAtEveryView(args->countAddress, sizeof(std::uint32_t));
            const auto count = std::min(args->countIndirect ? Pm4::ReadDrawCount(*args) : args->count, args->count);
            records.reserve(count);
            for (std::uint32_t record = 0; record < count; ++record) records.push_back(Pm4::ReadDrawArguments(*args, record));
            if (profile) indirect.readMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - readStart).count();
            if (inputs.listRestartPrimitive != 0 && state.stages.mesh) MeshIndirectListRestart(draw, inputs, records);
            else if (inputs.listRestartPrimitive != 0) CompactIndirectListRestart(context, draw, inputs, records);
            if (!stencilReferences.empty()) {
                for (const auto& record : records) {
                    const auto resolved = ResolveIndirectRecord(draw, inputs, *args, record);
                    Require(!resolved || (static_cast<std::uint64_t>(resolved->firstInstance) + resolved->instances <= 0x100000000ull && (draw.indexed || static_cast<std::uint64_t>(resolved->first) + resolved->count <= 0x100000000ull)), "stencil replay draw indices overflow");
                }
            }
            indirect.records = records;
            if (std::none_of(records.begin(), records.end(), [&](const Pm4::DrawArguments& record) { return ResolveIndirectRecord(draw, inputs, *args, record).has_value(); })) {
                CountIndirectDraw(indirect.path, indirect.readMs);
                report(" indirect draw with empty records");
                return false;
            }
        }
    }
    std::optional<RenderedSampleLocations> unwrittenRendered;
    if (state.depth && writesDepthTarget(state)) {
        unwrittenRendered = NoteDepthSurfaceWrite(context, *state.depth);
        if (state.rasterizerDiscard && unwrittenRendered) NoteDepthSurfaceRendered(context, *state.depth, *unwrittenRendered);
        else if (!state.rasterizerDiscard && prepared.anchor && prepared.anchor->sourceRendered) NoteDepthSurfaceRendered(context, *state.depth, *prepared.anchor->sourceRendered);
        KeepDrawnDepthPlanesStale(state.depthWrite, writesStencilTarget(state));
    }
    const auto skipDraw = [&] {
        if (unwrittenRendered) NoteDepthSurfaceRendered(context, *state.depth, *unwrittenRendered);
        return false;
    };
    // A draw whose only completion work is a BDA fault check (the rect-list stages carry a fault
    // buffer, so every rect-list draw needed one) is recorded too, with the check as a completion
    // action like a dispatch's write-back: its own batch would first wait for everything recorded
    // before it. A draw that writes a copied buffer (at the menu stage: 0x48-byte constant buffers
    // inside an import but not at its storage offset alignment, so GuestBufferMemory copies them
    // and every guest buffer counts as writable) is recorded and then waited for at once: the
    // write-back runs before the next packet, without the separate command batch and fence a
    // synchronous draw takes. The copied write-back is listed in DrawCopiedWriters, which lets such
    // draws run without the wait; both consumers of the device's list in VulkanDevice.cpp
    // (DispatchIndirect's argument check and the fill HLE's range check, see Draw.hpp) consult this
    // list too. A draw holding an address-based build's lease (which pins guest allocations until
    // the write-back releases it) runs free like the dispatch path's: the completion releases the
    // lease, and a guest thread that needs a leased allocation syncs the recorder through the
    // registry's pin waiter (see SyncLeaseWork); APS5_SYNC_LEASE_DISPATCH=1 waits for such draws
    // at once as before. Debug aids:
    // APS5_SYNC_COMPLETION_DRAWS=1 keeps every draw with completion work synchronous;
    // APS5_NO_RECORDER_SYNC_DRAWS=1 gives the waited-for draws their own batch as before;
    // APS5_NO_RECORD_COPIED_DRAWS=1 waits for copied-write draws at once instead of listing them.
    static const bool syncCompletionDraws = std::getenv("APS5_SYNC_COMPLETION_DRAWS") != nullptr;
    static const bool recorderSyncDraws = std::getenv("APS5_NO_RECORDER_SYNC_DRAWS") == nullptr;
    static const bool recordCopiedDraws = std::getenv("APS5_NO_RECORD_COPIED_DRAWS") == nullptr;
    const bool completion = prepared.completion = resources->NeedsCompletion();
    const bool copiedWrites = completion && resources->HasCopiedWrites();
    // A lease only forces the wait when deferred release is off.
    const bool lease = resources->HoldsLease() && SyncLeaseWork();
    outcome.completion = completion;
    outcome.recorded = recordable;
    // Whether the copied write-back is listed in DrawCopiedWriters instead of waited for.
    auto& listed = prepared.listed;
    if (!recordable) {
        outcome.reason = !recordDraws || dumpLimit != 0 ? SyncDisabled : recorder == nullptr ? SyncNoRecorder : SyncNotResident;
    } else if (completion && (syncCompletionDraws || copiedWrites || lease)) {
        outcome.reason = syncCompletionDraws ? SyncDisabled : lease ? SyncLease : SyncCopiedWrites;
        if (syncCompletionDraws) outcome.recorded = false;
        else if (copiedWrites && !lease && recordCopiedDraws) listed = true;
        else if (recorderSyncDraws) outcome.waited = true;
        else outcome.recorded = false;
    }
    const bool recorded = prepared.recorded = outcome.recorded;
    // A build this recorded draw can share with later identical ones goes into the cache (a cache
    // hit is reusable by construction, so `recorded` holds for it; one with completion work is
    // never reusable).
    if (cacheable && built != nullptr && recorded && resources->Reusable() && contentKey != nullptr) SharedResourceCache().Insert(*contentKey, resources);
    // A recorded draw renders into its resident targets in the general layout (recordDraw). Debug
    // aid: APS5_DRAW_TRANSITIONS=1 keeps the per-draw upload and download barriers, the layout
    // transitions of every target and one pass per draw, as before.
    static const bool drawTransitions = std::getenv("APS5_DRAW_TRANSITIONS") != nullptr;
    const bool lean = prepared.lean = recorded && !drawTransitions;
    const bool multisampled = prepared.multisampled = std::any_of(targets.begin(), targets.end(), [](const TargetBinding& binding) { return binding.multisampled; });
    Require(lean || !multisampled, "multisampled draws are only rendered as recorded draws");
    for (const auto& binding : targets) {
        if (!binding.multisampled) continue;
        const auto& sources = resources->MultisampleSources();
        const auto reads = std::count(sources.begin(), sources.end(), binding.color.surfaceAddress);
        Require(reads == 0, "sampling a multisampled color target the draw renders to is not implemented");
    }
    for (const auto& binding : targets) {
        if (binding.color.partialWriteMask == 0 || binding.multisampled) continue;
        Require(lean && binding.resident != nullptr && !binding.proxied, "a partial write of a packed color target is merged into its resident image by a recorded draw only");
        Require(storesIntoResident(*resources, *binding.resident), "the partial write of a packed color target does not store into the target's resident image");
    }
    const bool rebasedTemplate = !lean && resolved.resources->TakeSpaceRebased();
    if (!lean && (!resolved.moved.empty() || resolved.resources->HasStagedCopies() || rebasedTemplate)) {
        if (rebasedTemplate && contentKey != nullptr) SharedResourceCache().Remove(*contentKey, resolved.resources.get());
        if (resolved.resources->SpaceReuse()) static_cast<void>(resolved.resources->ReleaseSpace());
        resolved.resources = std::make_shared<ShaderResources>(context, shaders, state.color, static_cast<std::uint32_t>(state.colors.size()), draw.indexAddress, static_cast<std::size_t>(indexBytes), snapshots);
        resolved.moved.clear();
    }
    prepared.samplesDepth = samplesAttachedDepth(context, state, *resources, plan.renderOverride);
    APS5_LOG_CHARS_OUT_DEBUG("Creating Pipeline");
    // The state is copied only when a mask must change.
    auto& masked = prepared.masked;
    masked = maskedState(state, inputs.fragmentOutputs);
    if (std::any_of(targets.begin(), targets.end(), [](const TargetBinding& binding) { return binding.proxied || binding.stagedTemporary != nullptr || binding.dump != nullptr; })) refuseRecipe(DrawRecipeSkip::ProxiedTarget);
    const bool sampleZeroColor = DrawsSampleZeroColor(context, state);
    if (sampleZeroColor) refuseRecipe(DrawRecipeSkip::ProxiedTarget);
    for (std::size_t index = 0; index < targets.size(); ++index) {
        if (!targets[index].proxied) continue;
        if (!masked.has_value()) masked = state;
        masked->colors[index].format = AttachmentProxyFormat(context, state.colors[index].format);
        masked->blends.at(state.colors[index].exportIndex).colorWriteMask &= VK_COLOR_COMPONENT_R_BIT;
    }
    if (stencilAttachment) {
        if (!masked) masked = state;
        masked->colors.push_back(stencilTarget->color);
        masked->hasColorTarget = true;
        masked->blends.resize(8u);
        masked->blends[7] = {};
        masked->blends[7].colorWriteMask = VK_COLOR_COMPONENT_R_BIT;
        masked->stencilFront.passOp = masked->stencilBack.passOp = VK_STENCIL_OP_KEEP;
        masked->stencilFront.writeMask = masked->stencilBack.writeMask = 0u;
    }
    const auto& renderOverride = plan.renderOverride;
    const State& baseState = masked.has_value() ? *masked : state;
    std::optional<State> overriddenState;
    const State* pipelineSource = &baseState;
    if (renderOverride.ChangesDrawState()) {
        overriddenState = baseState;
        applyRenderOverride(*overriddenState, renderOverride);
        pipelineSource = &*overriddenState;
    }
    const State& pipelineState = *pipelineSource;
    static const bool verifySetLayouts = std::getenv("APS5_VERIFY_SET_LAYOUTS") != nullptr;
    if (verifySetLayouts && context.descriptorCache != nullptr) {
        const auto described = DescribeSetLayouts(context, shaders);
        const auto built = resources->SetLayouts();
        Require(described.layouts.main == built.main && described.layouts.fragment == built.fragment && described.layouts.split == built.split && std::ranges::equal(described.mainKey, built.mainKey) && std::ranges::equal(described.fragmentKey, built.fragmentKey), "set layouts described from the shaders differ from the draw's");
    }
    const auto attachmentLayout = lean ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    auto& stencilReplay = prepared.stencilReplay;
    for (const auto reference : stencilReferences) {
        auto selected = pipelineState;
        selected.stencilReplayReference = reference;
        selected.stencilFront.reference = reference;
        selected.stencilBack.reference = reference;
        auto selectedPipeline = stencilReplay.empty() ? CachedPipeline(context, selected, inputs.VertexLayout(), *resources, shaders, attachmentLayout) : stencilReplay.front().second;
        Require(!selectedPipeline->SplitsFaces() && !selectedPipeline->SplitsSecondChannel(), "stencil replay refuses pipeline face or channel splits");
        if (stencilReplay.empty()) RecordGraphicsPipelineInputs(context, selected, inputs.VertexLayout(), resources->SetLayouts(), shaders, attachmentLayout, selectedPipeline);
        stencilReplay.emplace_back(reference, std::move(selectedPipeline));
    }
    auto& pipeline = prepared.pipeline;
    if (!stencilReplay.empty()) {
        pipeline = stencilReplay.front().second;
    } else {
        const bool memoized = !stencilAttachment && stencilReferences.empty() && std::none_of(targets.begin(), targets.end(), [](const TargetBinding& binding) { return binding.proxied || binding.multisampled; });
        const auto layouts = resources->SetLayouts();
        std::uint64_t storeHash = 0;
        if (memoized) pipeline = shapePipeline(context, prepared.shape, inputs.VertexLayout(), layouts, shaders, attachmentLayout, inputs.fragmentOutputs);
        if (pipeline != nullptr && VerifyShapeMemo()) {
            Require(CachedPipeline(context, pipelineState, inputs.VertexLayout(), layouts, shaders, attachmentLayout) == pipeline, "APS5_VERIFY_SHAPE_MEMO: the shape memo's pipeline differs from the pipeline store's");
            noteShapeMemoVerified(true);
        }
        const bool repeated = pipeline != nullptr;
        if (!repeated && DefersDrawPipelineBuild(context, pipelineState, shaders)) {
            pipeline = ResidentPipelineOrDeferredBuild(context, pipelineState, inputs.VertexLayout(), layouts, shaders, attachmentLayout, &storeHash);
            if (pipeline == nullptr) {
                report(" pipeline building in the background");
                return skipDraw();
            }
        }
        if (!repeated && pipeline == nullptr) pipeline = CachedPipeline(context, pipelineState, inputs.VertexLayout(), layouts, shaders, attachmentLayout, nullptr, &storeHash);
        RecordGraphicsPipelineInputs(context, pipelineState, inputs.VertexLayout(), layouts, shaders, attachmentLayout, pipeline);
        if (memoized) rememberShape(context, prepared.shape, targets, repeated ? nullptr : &pipeline, storeHash, inputs.VertexLayout(), layouts, shaders, attachmentLayout, inputs.fragmentOutputs);
    }
    if (stencilAttachment) Require(!pipeline->SplitsFaces() && !pipeline->SplitsSecondChannel(), "stencil attachment export refuses pipeline face or channel splits");
    // Resident targets' views are stable while their storage image lives, so the framebuffer is
    // reused with the pipeline; a per-draw RenderTarget gets a framebuffer of its own.
    auto& owners = prepared.owners;
    owners.reserve(targets.size());
    auto& framebufferOwners = prepared.framebufferOwners;
    framebufferOwners.reserve(targets.size());
    for (const auto& binding : targets) {
        owners.push_back(binding.resident);
        framebufferOwners.push_back(binding.multisampled ? binding.multisampleOwner : binding.resident);
    }
    Require(!pipeline->ReordersSamples() || std::ranges::none_of(state.colors, [](const ColorTarget& color) { return color.staged; }), "a partial write of a multisampled packed color target on a device that puts the guest's samples in order is not implemented");
    Require(!pipeline->ReordersSamples() || !prepared.samplesDepth, "sampling a native multisampled depth target the draw attaches on a device that puts the guest's samples in order is not implemented");
    if (sampleZeroColor) {
        if (pipeline->ReordersSamples()) RefuseSampleZeroColor("the copy is not implemented for a draw that puts the guest's samples in order");
        for (std::size_t index = 0; index < targets.size(); ++index) {
            auto& binding = targets[index];
            const auto& color = binding.color;
            if (!lean || binding.resident == nullptr || binding.proxied || color.volume || color.layers != 1u) RefuseSampleZeroColor("the copy needs one layer of a resident 2D image and a recorded draw");
            binding.sampleZeroColor = binding.resident->SampleZeroAttachment(color.format, color.mip, color.arraySlice, state.samples);
            targetViews[index] = binding.sampleZeroColor->View();
            framebufferOwners[index] = binding.sampleZeroColor;
        }
    }
    auto& framebuffer = prepared.framebuffer;
    if (stencilAttachment) framebufferOwners.push_back(nullptr);
    framebuffer = pipeline->AcquireFramebuffer(targetViews, framebufferOwners, state.renderExtent, state.renderLayers);
    auto& reordered = prepared.reordered;
    auto& reorderPass = prepared.reorderPass;
    if (pipeline->ReordersSamples()) {
        reorderPass = SampleOrderPassFor(context, pipelineState, pipeline->HostSampleOrder());
        for (const auto& step : PlanSampleOrder(context, state, pipeline->HostSampleOrder())) {
            if (step.attachment < targets.size()) reordered.push_back(MultisampleTargetOrderTarget(context, targets[step.attachment].color));
            else reordered.push_back(DepthSurfaceOrderTarget(context, *state.depth));
            Require(reordered.back().method == step.method, "a reordered attachment's surface disagrees with the planned way of putting its samples in order");
        }
    }
    if (prepared.anchor) {
        Require(!pipeline->ReordersSamples(), "a depth target with fewer samples than the rasterizer is unsupported for color-writing draws on a device that puts the guest's samples in order");
        auto& anchor = *prepared.anchor;
        anchor.map = pipelineState.depthAnchorMap;
        anchor.region = {std::min({pipelineState.renderExtent.width, anchor.source.extent.width, anchor.twin.extent.width}), std::min({pipelineState.renderExtent.height, anchor.source.extent.height, anchor.twin.extent.height})};
        anchor.sourcePass = DepthAnchorSourcePass(anchor.sourceRendered, anchor.source.samples, anchor.region);
        anchor.twinPass = {SampleOrder{}, anchor.region, SampleLocations(pipelineState), pipeline->SampleLocationsEnabled()};
        anchor.collapse = rendersDepthTarget(state);
        if (anchor.collapse) Require(anchor.sourcePass.grid.width == 1u && anchor.sourcePass.grid.height == 1u, "a depth target with fewer samples than the rasterizer is unsupported for color-writing draws that write stencil when its stored samples were rendered at sample locations that vary between pixels: they are written back at one pixel's locations");
    }
    prepared.depthLocations = passDepthLocations(context, pipelineState, *pipeline);
    noteDepthRendered(context, pipelineState, *pipeline);
    if (SampleMaskAfterEarlyTests(context, pipelineState, shaders) && DepthStencilWrites(pipelineState)) prepared.maskedDepth = MaskedDepth{DepthSurfaceMaskedTarget(context, *state.depth), state.renderExtent, UniformSampleMask(state) ? std::uint8_t{0} : QuadPixelMask(state)};
    timer.phase(PhasePipeline);
    APS5_LOG_CHARS_OUT_DEBUG("Pipeline created");
    if (VerifyDrawPlan()) requireDrawPlanAfterRecordWork(context, state, draw, shaders, plan, planSource);
    return true;
}

void recordDrawWork(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, DrawWork& prepared) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    static const bool traceDraws = std::getenv("APS5_TRACE_DRAWS") != nullptr;
    static AgcDriver::Mutex dumpMutex;
    static std::map<std::uint64_t, int> dumped;
    auto& timing = *prepared.timing;
    auto& timer = prepared.timer;
    auto& outcome = prepared.outcome;
    const auto* built = prepared.built;
    const auto waitedBefore = prepared.waitedBefore;
    auto& ownWaitedMs = prepared.ownWaitedMs;
    const auto report = [&](const char* suffix) { reportDrawEnd(state, timer, built, outcome, waitedBefore, ownWaitedMs, suffix); };
    auto* recipeOut = prepared.recipeOut;
    const auto& stencilReferences = prepared.stencilReferences;
    const auto& stencilTarget = prepared.stencilTarget;
    const bool stencilAttachment = stencilTarget != nullptr;
    const State& pipelineState = prepared.masked ? *prepared.masked : state;
    auto& inputs = prepared.inputs;
    const auto* args = prepared.args;
    const int dumpLimit = prepared.dumpLimit;
    auto& targets = prepared.targets;
    const auto& targetViews = prepared.targetViews;
    auto* recorder = prepared.recorder;
    auto& resolved = prepared.resolved;
    auto& resources = resolved.resources;
    if (resources != nullptr) resources->RequireStorageDccKeysWritable();
    const auto& contentKey = resolved.contentKey;
    const bool cacheable = resolved.cacheable;
    auto& indirect = prepared.indirect;
    const bool completion = prepared.completion;
    const bool listed = prepared.listed;
    const bool recorded = prepared.recorded;
    const bool lean = prepared.lean;
    const bool multisampled = prepared.multisampled;
    const auto& masked = prepared.masked;
    const auto& stencilReplay = prepared.stencilReplay;
    const auto& pipeline = prepared.pipeline;
    const auto& owners = prepared.owners;
    const auto& framebuffer = prepared.framebuffer;
    const auto& reordered = prepared.reordered;
    const auto& reorderPass = prepared.reorderPass;
    const auto& depthLocations = prepared.depthLocations;
    InlineList<std::pair<std::uint32_t, std::uint32_t>, 8> slices;
    for (const auto& binding : targets) slices.EmplaceBack(binding.color.arraySlice, binding.color.arrayLastSlice != 0 ? binding.color.layers : 1u);
    if (lean) {
        BorrowedDraw record{resources, pipeline, framebuffer};
        record.recorder = recorder;
        record.moved = resolved.moved;
        record.targetViews = targetViews;
        record.targets = owners;
        record.targetSlices = slices.Span();
        for (const auto& binding : targets) {
            if (binding.proxied) record.proxies.push_back(binding.resident);
            if (binding.sampleZeroColor != nullptr) {
                record.multisampleImages.push_back(binding.sampleZeroColor->Image());
                record.sampleZeroColors.push_back(binding.sampleZeroColor);
            }
            if (binding.multisampled) {
                record.multisampleImages.push_back(binding.multisampleImage);
                record.multisampleTargets.push_back(binding.multisampleOwner);
            }
            if (binding.stagedTemporary != nullptr) {
                record.multisampleImages.push_back(binding.stagedTemporary->Image());
                const auto& color = binding.color;
                const auto bounds = VkRect2D{{0, 0}, color.extent};
                auto area = state.scissor;
                area.offset.x = std::max(area.offset.x, bounds.offset.x);
                area.offset.y = std::max(area.offset.y, bounds.offset.y);
                const auto right = std::min<std::int64_t>(static_cast<std::int64_t>(state.scissor.offset.x) + state.scissor.extent.width, color.extent.width);
                const auto bottom = std::min<std::int64_t>(static_cast<std::int64_t>(state.scissor.offset.y) + state.scissor.extent.height, color.extent.height);
                area.extent = {static_cast<std::uint32_t>(std::max<std::int64_t>(right - area.offset.x, 0)), static_cast<std::uint32_t>(std::max<std::int64_t>(bottom - area.offset.y, 0))};
                record.staged.push_back({binding.stagedTemporary, binding.stagedTarget, color.stagedMask, color.samples, area});
            }
        }
        record.indirect = args != nullptr ? &indirect : nullptr;
        record.listed = listed;
        record.completion = completion;
        record.waited = outcome.waited;
        record.stencilReplay = stencilReplay;
        record.reordered = reordered;
        record.reorderPass = reorderPass;
        record.depthLocations = depthLocations;
        record.anchor = prepared.anchor ? &*prepared.anchor : nullptr;
        record.maskedDepth = prepared.maskedDepth;
        record.samplesDepth = prepared.samplesDepth;
        record.spaceKeep = &prepared.spaceKeep;
        record.masked = prepared.masked.has_value() ? &*prepared.masked : nullptr;
        recordDraw(context, state, draw, shaders, inputs, record, outcome, timer, ownWaitedMs, prepared.trace);
        if (prepared.passAttachments) rememberAttachments(context, state, prepared);
        // The recipe for the caller's draw-cache entry (design_cpu_final M8, rule R3 for draws):
        // only a template the resource cache serves under this content key (reusable: no lease,
        // no copied writes, every direct region import- or mirror-served) of a direct draw, so a
        // hit's proof is the template's ProveCurrent and nothing needs completion work.
        const auto recipeSkip = recipeOut == nullptr ? prepared.recipeRefusal :
            !DrawRecipes() ? DrawRecipeSkip::Disabled :
            !cacheable || contentKey == nullptr ? DrawRecipeSkip::Uncacheable :
            outcome.waited ? DrawRecipeSkip::Waited :
            args != nullptr ? DrawRecipeSkip::Indirect :
            !resources->Reusable() || resources->SpaceReuse() ? DrawRecipeSkip::NotReusable :
            pipeline->ReordersSamples() ? DrawRecipeSkip::ReorderedSamples :
            state.depthAnchorSamples != 0 ? DrawRecipeSkip::DepthAnchor :
            prepared.maskedDepth ? DrawRecipeSkip::MaskedDepth :
            multisampled && !std::ranges::all_of(targets, &TargetBinding::multisampled) ? DrawRecipeSkip::Multisampled : DrawRecipeSkip::Built;
        countRecipeSkip(recipeSkip);
        if (recipeSkip == DrawRecipeSkip::Built) {
            auto recipe = std::make_shared<DrawRecipe>();
            recipe->device = context.device;
            recipe->templateRef = resources;
            recipe->key = *contentKey;
            recipe->pipeline = pipeline;
            recipe->framebuffer = framebuffer;
            if (multisampled) {
                for (const auto& binding : targets) recipe->multisampleAttachments.push_back({binding.multisampleOwner, binding.multisampleImage});
            } else {
                for (const auto& owner : owners) recipe->targets.emplace_back(owner);
            }
            recipe->targetViews = targetViews;
            recipe->passKey = DrawRenderPassKey(context, state, targetViews);
            recipe->vertexInput = inputs.VertexLayout();
            recipe->attachmentLayout = lean ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            recipe->pushStages = PushConstantStages(shaders);
            if (recipe->pushStages != 0) {
                recipe->pushBytes = AssemblePushConstants(shaders);
                resources->PatchPushConstants(recipe->pushBytes);
            }
            recipe->masked = masked;
            recipe->fragmentOutputs = inputs.fragmentOutputs;
            recipe->shaderStages = inputs.shaderStages;
            recipe->hasDepth = state.depth.has_value();
            *recipeOut = std::move(recipe);
        }
        timing.Mark("draw_and_resource_release");
        report(outcome.waited ? (outcome.reason == SyncLease ? " recorded then waited (lease)" : " recorded then waited (copied writes)") : completion ? " recorded with completion" : " recorded");
        return;
    }
    if (prepared.passAttachments) attachmentMemo().valid = false;
    const bool heap = BindlessHeapStages(shaders) != 0u;
    std::shared_ptr<void> heldRing;
    const bool gpuIndirect = args != nullptr && indirect.path == IndirectDrawPath::Gpu;
    const auto recordViews = gpuIndirect ? IndirectRecordViews(*args) : std::vector<std::pair<std::uint64_t, std::uint64_t>>{};
    const auto touches = [&](std::uint64_t begin, std::uint64_t end) {
        const auto bytes = static_cast<std::size_t>(end - begin);
        return resources->WritesOverlap(begin, bytes) || resources->ReadsOverlap(begin, bytes) || RecordViewsOverlap(recordViews, begin, end);
    };
    static_cast<void>(StorageTexture::StoreDrawnLinearTouching("draw access", [&](std::uint64_t begin, std::uint64_t end) { return touches(begin, end) || std::any_of(inputs.inPlaceReads.begin(), inputs.inPlaceReads.end(), [&](const auto& read) { return read.first < end && begin < read.second; }); }, resources->HoldsLease() || resources->UsesAddressTable() || resources->HasCopiedWrites()));
    if (UsesMeshWindow(shaders)) PrepareMeshWindow(context);
    if (heap) {
        Require(recorder != nullptr, "a bindless image draw needs the recorder");
        std::unique_lock gpuLock(GuestMemory::GpuMutex(), std::defer_lock);
        if (!GuestMemory::GpuMutex().HeldByThisThread()) gpuLock.lock();
        static_cast<void>(serveBindlessTables(context, *recorder, shaders));
        if (!recorded) {
            heldRing = context.bindlessTable->HoldRing();
            recorder->Submit();
            recorder->Sync();
        }
    }
    APS5_LOG_CHARS_OUT_DEBUG("Creating CommandBatch");
    std::optional<CommandBatch> batch;
    if (!recorded) {
        // The color-target detiles below take their descriptor sets from a fresh batch.
        if (context.detiler != nullptr) context.detiler->BeginBatch();
        batch.emplace(context);
    }
    using CommandClass = Recorder::CommandClass;
    const auto countBarrier = [&](std::uint32_t count = 1) { if (recorded) Recorder::CountBarriers(CommandClass::Draw, count); };
    // A queued DCC key store over memory the draw writes or reads in place (unknown for an
    // address-based build), or over its GPU-side records, lands before it, as before a dispatch
    // (VulkanDevice::dispatch).
    if (recorded && recorder->HasQueuedKeyStores() && (resources->HoldsLease() || recorder->AnyQueuedKeyStore(touches))) recorder->FlushKeyStores();
    // A queued label store over such memory likewise (Recorder::RecordStore).
    if (recorded && recorder->HasQueuedStores() && (resources->HoldsLease() || recorder->AnyQueuedStore(touches))) recorder->FlushStores();
    if (recorded && ResidentOwedAny()) {
        const auto reaches = [&](std::uint64_t begin, std::uint64_t end) { return touches(begin, end) || std::any_of(inputs.inPlaceReads.begin(), inputs.inPlaceReads.end(), [&](const auto& read) { return read.first < end && begin < read.second; }); };
        static_cast<void>(LandResidentOwedTouching(*recorder, reaches, resources->HoldsLease() || resources->UsesAddressTable(), {}, ResidentOwed::Landing::Draw));
    }
    const auto commands = recorded ? recorder->Commands(PassBreak::Draw) : batch->Handle();
    if (recorded) prepared.spaceKeep = reserveSpaceKeep(*recorder, *resources);
    std::optional<CommandState> batchRecording;
    if (!recorded) batchRecording.emplace().Begin(commands, false);
    auto& recording = recorded ? recorder->GraphicsState() : *batchRecording;
    if (recorded) recorder->PrepareSampleSlot();
    APS5_LOG_CHARS_OUT_DEBUG("CommandBatch created");
    // The draw's [gputime] class range: from its first barrier to the download barrier.
    const auto drawTiming = recorded ? recorder->BeginGpuTiming(CommandClass::Draw) : Recorder::NoTiming;
    if (recorded && Recorder::BarrierValidate()) {
        auto reads = resources->InPlaceReads();
        reads.insert(reads.end(), inputs.inPlaceReads.begin(), inputs.inPlaceReads.end());
        if (gpuIndirect) {
            reads.emplace_back(args->arguments, args->arguments + args->RangeBytes());
            if (args->countIndirect) reads.emplace_back(args->countAddress, args->countAddress + 4);
        }
        auto images = resources->StorageImages();
        for (const auto& binding : targets) {
            if (binding.resident != nullptr) images.emplace_back(binding.resident->Image(), true);
        }
        auto writes = resources->GpuWrites();
        resources->PartialDwordStores(writes);
        recorder->NoteAccess(CommandClass::Draw, Recorder::Access{reads, writes, images, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | inputs.shaderStages, resources->HoldsLease()});
    }
    std::unique_ptr<DeviceBuffer> scratch;
    std::shared_ptr<Buffer> argumentSnapshot;
    VkBuffer argumentBuffer = VK_NULL_HANDLE;
    VkDeviceSize argumentOffset = 0;
    bool rewritten = false;
    if (recorded) recorder->NoteGraphicsWrites();
    VkMemoryBarrier upload{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    upload.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT | (recorded ? VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT : VkAccessFlags{0});
    upload.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_INDEX_READ_BIT | VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_UNIFORM_READ_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    const VkPipelineStageFlags uploadSrcStage = VK_PIPELINE_STAGE_HOST_BIT | (recorded ? VK_PIPELINE_STAGE_ALL_COMMANDS_BIT : VkPipelineStageFlags{0});
    context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier")(commands, uploadSrcStage, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | inputs.shaderStages, 0, 1, &upload, 0, nullptr, 0, nullptr);
    countBarrier();
    if (heap) {
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        countBarrier();
    }
    if (state.depth) {
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        countBarrier();
    }
    APS5_LOG_CHARS_OUT_DEBUG("Upload barrier recorded");
    if (inputs.vertexInputBehindGpuWrite || inputs.indexInputBehindGpuWrite) {
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, (inputs.vertexInputBehindGpuWrite ? VkAccessFlags{VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT} : VkAccessFlags{0}) | (inputs.indexInputBehindGpuWrite ? VkAccessFlags{VK_ACCESS_INDEX_READ_BIT} : VkAccessFlags{0}));
        countBarrier();
    }
    const auto pixelLdsSubgroup = PixelFunctionLdsSubgroup(shaders);
    if (pixelLdsSubgroup != 0u) PreparePixelFunctionLds(context, commands, pixelLdsSubgroup);
    std::shared_ptr<Buffer> meshArguments;
    if (state.tessellationCapture != nullptr && !state.stages.mesh) {
        recordCaptureReuseBarrier(context, commands);
        countBarrier();
    }
    if (state.stages.mesh && state.tessellationCapture != nullptr) {
        recordCaptureBarrier(context, commands);
        countBarrier();
        meshArguments = state.tessellationCapture->header;
        argumentBuffer = meshArguments->Handle();
    } else if (state.stages.mesh && args != nullptr) {
        meshArguments = recordMeshArguments(context, commands, recorder, recorded, state, draw, indirect, countBarrier, inputs.restartTable);
        argumentBuffer = meshArguments->Handle();
    } else if (directDrawNeedsMeshArguments(context, state, inputs.restartTable)) {
        meshArguments = directMeshArguments(context, draw, inputs);
    } else if (gpuIndirect) {
        rewritten = recordIndirectArguments(context, commands, recorder, recorded, indirect, scratch, argumentSnapshot, argumentBuffer, argumentOffset, countBarrier);
    }
    for (auto& binding : targets) {
        if (binding.proxied) {
            binding.resident->RecordAttachmentProxyLoad(commands, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            countBarrier(2);
            continue;
        }
        if (binding.resident != nullptr) {
            imageBarrier(context, commands, binding.resident->Image(), VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, {VK_IMAGE_ASPECT_COLOR_BIT, binding.color.mip, 1, binding.resident->ImageDepth() == 1 ? binding.color.arraySlice : 0, binding.resident->ImageDepth() == 1 ? binding.color.layers : 1});
            countBarrier();
            continue;
        }
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {binding.color.extent.width, binding.color.extent.height, 1};
        if (binding.banded) {
            copy.bufferRowLength = binding.bandPitch;
            copy.imageOffset = {binding.band.offset.x, binding.band.offset.y, 0};
            copy.imageExtent = {binding.band.extent.width, binding.band.extent.height, 1};
        }
        const VkBuffer linear = binding.gpuTiling ? binding.linearDevice->Handle() : binding.transfer->Handle();
        countBarrier(binding.gpuTiling ? 4 : 2);
        if (binding.gpuTiling) {
            CopyBuffer(context, commands, binding.tiled->Handle(), 0, binding.tiledDevice->Handle(), 0, binding.original.size());
            memoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
            context.detiler->Dispatch(commands, TextureTileMode::kR64KBX, binding.color.elementBytes, binding.tiledDevice->Handle(), 0, binding.linearDevice->Handle(), 0, binding.mip, false, 0, false, {.pipeBankXor = binding.color.pipeBankXor});
            memoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        }
        imageBarrier(context, commands, binding.target->Image(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
        context.Resolved(&DeviceFunctions::cmdCopyBufferToImage, "vkCmdCopyBufferToImage")(commands, linear, binding.target->Image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        PerformanceTrace::Amount("Graphics.Copy", 1);
        PerformanceTrace::Amount("Graphics.Copy.bytes", binding.original.size());
        imageBarrier(context, commands, binding.target->Image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    }
    std::vector<std::shared_ptr<void>> reorderKept;
    if (prepared.anchor) RecordDepthAnchorExpand(context, recording, *prepared.anchor, reorderKept);
    RecordSampleOrder(context, recording, reorderPass, reordered, true, reorderKept);
    if (stencilTarget) stencilTarget->Load(context, commands);
    const auto savedDepth = prepared.maskedDepth ? RecordMaskedDepthSave(context, recording, prepared.maskedDepth->target, prepared.maskedDepth->extent) : nullptr;
    APS5_LOG_OUT_DEBUG("Beginning pipeline renderExtent=%ux%u", state.renderExtent.width, state.renderExtent.height);
    pipeline->Begin(recording, *framebuffer, state.renderExtent, stencilAttachment ? pipelineState : state, masked.has_value() ? &*masked : nullptr, false, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, prepared.samplesDepth);
    APS5_LOG_CHARS_OUT_DEBUG("Pipeline Begin OK");
    const auto drawUse = recorded ? resources->BeginDrawUse(*recorder, true) : nullptr;
    resources->BindDrawUse(commands, pipeline->Layout(), drawUse.get());
    if (pipeline->HeapStages() != 0u) context.bindlessTable->Heap().Bind(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->Layout(), pipeline->HeapStages());
    if (pixelLdsSubgroup != 0u) BindPixelFunctionLds(context, commands, pipeline->Layout());
    if (UsesMeshWindow(shaders)) BindMeshWindow(context, commands, pipeline->Layout());
    APS5_LOG_CHARS_OUT_DEBUG("Resources bound");
    pushDrawConstants(*pipeline, commands, state, draw, shaders, *resources, nullptr, 0, meshArguments != nullptr ? meshArguments->DeviceAddress() : 0, !inputs.restartTable.empty(), inputs.meshLayerStride);
    APS5_LOG_CHARS_OUT_DEBUG("Push constants recorded");
    std::uint32_t subdraw = 0;
    DrawNotes notes;
    if (recorded) noteDrawFaultToken(context, *recorder, commands, shaders, draw, static_cast<std::uint32_t>(state.stages.mesh.has_value() ? AgcDriver::FaultStage::mesh : AgcDriver::FaultStage::graphics), args);
    if (stencilReplay.empty()) recordDrawCommands(context, commands, state, draw, inputs, args != nullptr ? &indirect : nullptr, argumentBuffer, argumentOffset, prepared.trace, subdraw, notes);
    else {
        recordStencilReplay(context, recording, state, masked.has_value() ? &*masked : nullptr, draw, inputs, args != nullptr ? &indirect : nullptr, stencilReplay, shaders, *resources, recorder != nullptr && recorder->CountingSamples(), recorded ? recorder : nullptr, notes);
        if (recorded) for (const auto& [reference, selectedPipeline] : stencilReplay) recorder->Keep(selectedPipeline);
    }
    if (pipeline->SplitsFaces()) {
        pipeline->ContinueBackFaces(recording, state, masked.has_value() ? &*masked : nullptr);
        recordDrawCommands(context, commands, state, draw, inputs, args != nullptr ? &indirect : nullptr, argumentBuffer, argumentOffset, prepared.trace, subdraw, notes);
    }
    if (pipeline->SplitsSecondChannel()) {
        pipeline->ContinueSecondChannel(recording, state, masked.has_value() ? &*masked : nullptr);
        const ResumeSamples resume{recorded ? recorder : nullptr};
        if (recorded) recorder->HoldSampledDraws();
        recordDrawCommands(context, commands, state, draw, inputs, args != nullptr ? &indirect : nullptr, argumentBuffer, argumentOffset, prepared.trace, subdraw, notes);
    }
    if (notes.guestWork) NoteGuestWorkIn(context, commands);
    if (meshArguments != nullptr && recorded) recorder->Keep(meshArguments);
    if (argumentSnapshot != nullptr && recorded) recorder->Keep(argumentSnapshot);
    if (state.tessellationCapture != nullptr && recorded) {
        recorder->Keep(state.tessellationCapture->header);
        recorder->Keep(state.tessellationCapture->items);
    }
    if (args != nullptr) CountIndirectDraw(indirect.path, indirect.readMs, rewritten);
    auto checkRecords = indirectRecordCheck(args != nullptr ? &indirect : nullptr);
    APS5_LOG_CHARS_OUT_DEBUG("Draw recorded");
    if (recorded) recorder->EndPassSamples();
    EndRenderPass(context, commands);
    if (prepared.anchor && prepared.anchor->collapse) RecordDepthAnchorCollapse(context, recording, *prepared.anchor, reorderKept);
    if (prepared.maskedDepth) RecordMaskedDepthRestore(context, recording, prepared.maskedDepth->target, prepared.maskedDepth->extent, prepared.maskedDepth->quadPixelMask, savedDepth, reorderKept);
    RecordSampleOrder(context, recording, reorderPass, reordered, false, reorderKept);
    if (depthLocations) {
        RecordDepthSampleLocations(context, commands, *depthLocations);
        countBarrier(3);
        reorderKept.push_back(depthLocations->keep);
    }
    if (recorded) {
        for (auto& object : reorderKept) recorder->Keep(std::move(object));
    }
    APS5_LOG_CHARS_OUT_DEBUG("Render pass ended");
    if (stencilTarget) stencilTarget->Store(context, commands);
    for (auto& binding : targets) {
        if (binding.proxied) {
            binding.resident->RecordAttachmentProxyStore(commands, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            countBarrier(2);
            continue;
        }
        if (binding.resident != nullptr) {
            imageBarrier(context, commands, binding.resident->Image(), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT, {VK_IMAGE_ASPECT_COLOR_BIT, binding.color.mip, 1, binding.resident->ImageDepth() == 1 ? binding.color.arraySlice : 0, binding.resident->ImageDepth() == 1 ? binding.color.layers : 1});
            countBarrier();
            continue;
        }
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {binding.color.extent.width, binding.color.extent.height, 1};
        if (binding.banded) {
            copy.bufferRowLength = binding.bandPitch;
            copy.imageOffset = {binding.band.offset.x, binding.band.offset.y, 0};
            copy.imageExtent = {binding.band.extent.width, binding.band.extent.height, 1};
        }
        countBarrier(binding.gpuTiling ? 4 : 2);
        imageBarrier(context, commands, binding.target->Image(), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        const VkBuffer linear = binding.gpuTiling ? binding.linearDevice->Handle() : binding.transfer->Handle();
        VkBufferMemoryBarrier reuse{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
        reuse.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        reuse.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        reuse.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        reuse.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        reuse.buffer = linear;
        reuse.size = VK_WHOLE_SIZE;
        context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1, &reuse, 0, nullptr);
        context.Resolved(&DeviceFunctions::cmdCopyImageToBuffer, "vkCmdCopyImageToBuffer")(commands, binding.target->Image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, linear, 1, &copy);
        PerformanceTrace::Amount("Graphics.Copy", 1);
        PerformanceTrace::Amount("Graphics.Copy.bytes", binding.original.size());
        if (binding.gpuTiling) {
            memoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT);
            if (dumpLimit > 0) {
                std::lock_guard lock(dumpMutex);
                if (dumped[binding.color.address] < dumpLimit) {
                    binding.dump = std::make_unique<Buffer>(context, binding.linearDevice->Size(), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
                    CopyBuffer(context, commands, binding.linearDevice->Handle(), 0, binding.dump->Handle(), 0, binding.linearDevice->Size());
                }
            }
            context.detiler->Dispatch(commands, TextureTileMode::kR64KBX, binding.color.elementBytes, binding.linearDevice->Handle(), 0, binding.tiledDevice->Handle(), 0, binding.mip, true, 0, false, {.pipeBankXor = binding.color.pipeBankXor});
            memoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            CopyBuffer(context, commands, binding.tiledDevice->Handle(), 0, binding.tiled->Handle(), 0, binding.original.size());
        }
    }
    VkMemoryBarrier download{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    download.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    download.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT | inputs.shaderStages, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &download, 0, nullptr, 0, nullptr);
    countBarrier();
    if (recorded) recorder->EndGpuTiming(drawTiming);
    APS5_LOG_CHARS_OUT_DEBUG("Download barrier recorded");
    APS5_LOG_CHARS_OUT_DEBUG("SubmitAndWait");
    timer.phase(PhaseRecord);
    if (recorded) {
        keepRecordedDraw(*recorder, resources, pipeline, framebuffer, inputs, owners, slices.Span(), state.scissor, std::move(scratch), std::move(checkRecords), listed, completion, outcome, drawUse, prepared.spaceKeep != nullptr ? prepared.spaceKeep.get() : nullptr, nullptr, shaders);
        timer.phase(PhaseKeep);
        if (outcome.waited) {
            // The wait the dispatch path makes for such work (source 3, "address-based"): the
            // write-back runs before the next packet, so the CPU never reads copied results or
            // touches a leased allocation before they landed.
            Recorder::CountSync(3);
            const auto ownBefore = profile ? Recorder::ThreadWaitedMs() : 0.0;
            recorder->Sync();
            if (profile) ownWaitedMs += Recorder::ThreadWaitedMs() - ownBefore;
            timer.phase(PhaseSync);
        }
        report(outcome.waited ? (outcome.reason == SyncLease ? " recorded then waited (lease)" : " recorded then waited (copied writes)") : completion ? " recorded with completion" : " recorded");
        return;
    }
    {
        // The recorder sync SubmitAndWait makes is the draw's own wait, not a nested hook wait.
        const auto ownBefore = profile ? Recorder::ThreadWaitedMs() : 0.0;
        batch->SubmitAndWait();
        if (!stencilReferences.empty() || stencilAttachment) resources->CheckFaults();
        if (profile) ownWaitedMs += Recorder::ThreadWaitedMs() - ownBefore;
    }
    if (checkRecords) checkRecords();
    timer.phase(PhaseSync);
    APS5_LOG_CHARS_OUT_DEBUG("SubmitAndWait OK");
    for (const auto& binding : targets) GuestMemory::CheckRange(reinterpret_cast<const void*>(binding.color.MemoryAddress()), binding.color.bytes, std::min<std::size_t>(256u, ColorTileModeBlockBytes(binding.color.tileMode)), true);
    for (auto& binding : targets) {
        if (!binding.dump) continue;
        std::lock_guard lock(dumpMutex);
        char name[64];
        std::snprintf(name, sizeof(name), "target_%llx_%d.raw", static_cast<unsigned long long>(binding.color.address), dumped[binding.color.address]++);
        if (std::FILE* file = std::fopen(name, "wb")) {
            const std::uint32_t header[3] = {binding.color.extent.width, binding.color.extent.height, static_cast<std::uint32_t>(binding.color.format)};
            std::fwrite(header, sizeof(header), 1, file);
            std::fwrite(binding.dump->Bytes().data(), 1, binding.dump->Bytes().size(), file);
            std::fclose(file);
        }
    }
    APS5_LOG_CHARS_OUT_DEBUG("Shader resources WriteBack");
    resources->WriteBack();
    APS5_LOG_CHARS_OUT_DEBUG("Shader resources WriteBack OK");
    static const bool skipTargetWrite = std::getenv("APS5_NO_TARGET_WRITEBACK") != nullptr;
    for (const auto& binding : targets) {
        if (skipTargetWrite) break;
        if (binding.resident != nullptr) {
            // The results stay on the GPU until something reads the target's memory.
            binding.resident->MarkSliceDirty(binding.color.arraySlice, binding.color.arrayLastSlice != 0 ? binding.color.layers : 1u);
            continue;
        }
        if (binding.gpuTiling) GuestMemory::WriteChanged(binding.color.address, binding.tiled->Bytes(), binding.original);
        else if (binding.banded) GuestMemory::WriteChanged(binding.color.address + binding.bandOffset, binding.transfer->Bytes(), binding.original);
        else WriteColorTarget(binding.color, binding.transfer->Bytes(), binding.original);
        PerformanceTrace::Transferred(TransferReason::ColorTargetWriteBack, binding.gpuTiling ? binding.tiled->Bytes().size() : binding.transfer->Bytes().size());
        // The stored texels are the whole target now, so later reads must see them rather than a fast clear.
        const auto targetBytes = ColorTargetLayout(binding.color.extent.width, binding.color.extent.height, binding.color.tileMode, binding.color.elementBytes).Bytes();
        MarkDccUncompressed(binding.color.dccAddress, targetBytes, colorKeyCount(binding.color, targetBytes));
    }
    timer.phase(PhaseWriteBack);
    if (profile && traceDraws) {
        // A synchronous draw's inputs and target sample are described as a rendering debug aid;
        // the ~0.5 ms that takes (Describe samples every bound range and reads its DCC keys) is
        // shown as its own phase and kept out of the plain profile.
        std::size_t nonzero = 0;
        std::size_t sampled = 0;
        if (!targets.empty() && targets.front().resident == nullptr) {
            const auto bytes = targets.front().gpuTiling ? targets.front().tiled->Bytes() : targets.front().transfer->Bytes();
            sampled = bytes.size() / 64;
            for (std::size_t i = 0; i < bytes.size(); i += 64) nonzero += bytes[i] != std::byte{0};
        }
        std::fprintf(stderr, "[draw]   inputs:%s\n", resources->Describe().c_str());
        if (targets.size() > 1) {
            std::string list;
            for (const auto& binding : targets) {
                char entry[64];
                std::snprintf(entry, sizeof(entry), " 0x%llx(%d,%ux%u)", static_cast<unsigned long long>(binding.color.address), static_cast<int>(binding.color.format), binding.color.extent.width, binding.color.extent.height);
                list += entry;
            }
            std::fprintf(stderr, "[draw]   targets:%s\n", list.c_str());
        }
        timer.phase(PhaseDescribe);
        char suffix[160];
        std::snprintf(suffix, sizeof(suffix), " synchronous (%s), first 0x%llx format %d (%zu of %zu sampled bytes nonzero)", SyncReasonNames[outcome.reason], static_cast<unsigned long long>(state.color.address), static_cast<int>(state.color.format), nonzero, sampled);
        report(suffix);
    } else {
        report(" synchronous");
    }
    APS5_LOG_CHARS_OUT_DEBUG("Draw finished");
}

}

constexpr std::uint64_t MaxCapturedTriangles = 1ull << 20u;

void drawTessellationGeometry(const Context& context, const State& state, const Pm4::DrawParameters& requested, std::span<const CompiledShader> shaders, std::span<const GuestMemorySnapshot> snapshots, const DrawTraceContext* trace) {
    auto draw = requested;
    draw.indexCount = requested.GuestIndexCount();
    using Stage = ShaderRecompiler::ShaderStage;
    Require(context.meshShader && context.geometryShader, "tessellation followed by a geometry stage needs mesh and geometry shaders");
    Require(!draw.indirect, "an indirect draw with tessellation and a geometry stage must be resolved by the driver");
    Require(draw.instanceCount <= 1u, "tessellation followed by a geometry stage is drawn for one instance only");
    if (draw.indexCount == 0 || draw.instanceCount == 0) return;
    const auto& tessellation = *state.stages.tessellation;
    const auto& geometry = *state.stages.tessellationGeometry;
    const auto passes = TessellationGeometryPasses(shaders);
    const auto& first = passes[0];
    const auto& second = passes[1];
    Require(second.size() == 2u && second.front().stage == Stage::Mesh && std::ranges::count_if(first, [](const CompiledShader& shader) { return shader.stage == Stage::Geometry; }) == 1, "tessellation followed by a geometry stage needs its capture and mesh stages");
    const auto patches = static_cast<std::uint64_t>(draw.indexCount / tessellation.inputControlPoints);
    const auto level = static_cast<std::uint64_t>(std::ceil(std::clamp(state.stages.maxTessellationLevel, 1.0f, 64.0f))) + 1u;
    const auto perPatch = 2u * level * level;
    const auto capacity = static_cast<std::uint32_t>(std::min(perPatch * patches, MaxCapturedTriangles));
    auto capture = std::make_shared<TessellationCapture>();
    capture->header = std::make_shared<Buffer>(context, ShaderRecompiler::MeshCapturedHeaderBytes, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    std::array<std::uint32_t, ShaderRecompiler::MeshCapturedHeaderBytes / 4> header{};
    header[1] = 1u;
    header[2] = 1u;
    header[ShaderRecompiler::MeshCapturedCapacityDword] = capacity;
    std::memcpy(capture->header->Bytes().data(), header.data(), sizeof(header));
    const auto itemBytes = static_cast<std::size_t>(capacity) * 3u * CapturedItemDwords(geometry, shaders) * sizeof(std::uint32_t);
    capture->items = context.recorder != nullptr ? context.recorder->TessellationCaptureItems(context, itemBytes) : std::make_shared<Buffer>(context, itemBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    auto tessellated = TessellationCapturePass(state);
    tessellated.tessellationCapture = capture;
    Draw(context, tessellated, draw, first, snapshots, nullptr, trace);
    auto meshed = state;
    meshed.stages.path = ShaderPath::Geometry;
    meshed.stages.mesh = geometry;
    meshed.stages.tessellation.reset();
    meshed.stages.tessellationGeometry.reset();
    meshed.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    meshed.tessellationCapture = capture;
    const Pm4::DrawParameters captured{0, 3u, 0, 1u, 0, false, 0, 0};
    Draw(context, meshed, captured, second, snapshots, nullptr, trace);
}

DrawResult Draw(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, std::span<const GuestMemorySnapshot> snapshots, std::shared_ptr<const DrawRecipe>* recipeOut, const DrawTraceContext* trace, std::uint64_t shape, const PreparedDraw* preparedDraw, const std::function<bool()>& deviceCurrent) {
    const DepthCopySourceScope depthCopySource(state.depthCopySource);
    if (draw.indirect && draw.indirect->capturedRecords) {
        const auto& args = *draw.indirect;
        if (indexAliasesColor(state, draw, static_cast<std::uint64_t>(draw.indexCount) * draw.indexSize)) return DrawResult::NeedsIndividualRecords;
        if (!draw.indexed && std::ranges::any_of(*args.capturedRecords, [&](const Pm4::DrawArguments& record) {
                return record.count != 0 && record.instances != 0 &&
                       (!autoRangeFits(args.vertexConstant, record.count) || !autoRangeFits(args.instanceConstant, record.instances));
            })) return DrawResult::NeedsIndividualRecords;
    }
    if (state.stages.tessellationGeometry) {
        drawTessellationGeometry(context, state, draw, shaders, snapshots, trace);
        return DrawResult::Handled;
    }
    if (state.stages.mesh && state.layerExports != 0u && state.renderLayers > context.meshLimits.maxMeshOutputLayers && (draw.indirect || (draw.indexCount != 0u && draw.instanceCount != 0u))) {
        const auto limit = context.meshLimits.maxMeshOutputLayers;
        Require(limit != 0u && !state.depth, "mesh layer windows require a nonzero output limit and color-only layered rendering");
        Require(std::ranges::all_of(shaders, [](const CompiledShader& shader) { return shader.program != nullptr && shader.program->layerReplaySafe; }), "mesh layer windows refuse shaders with guest memory writes, clocks or unproven side effects");
        if (recipeOut != nullptr) recipeOut->reset();
        const auto makeWindow = [&](std::uint32_t base) {
            auto window = state;
            window.renderLayers = std::min(limit, state.renderLayers - base);
            window.meshLayerBase = base;
            window.meshLayerCount = window.renderLayers;
            for (auto& color : window.colors) {
                Require(color.layers == state.renderLayers, "mesh layer window targets have different layer counts");
                if (color.depth > 1u) color.depthSlice += base;
                else color.arraySlice += base;
                color.layers = window.renderLayers;
            }
            if (!window.colors.empty()) window.color = window.colors.front();
            return window;
        };
        auto firstWindow = makeWindow(0u);
        static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
        DrawWork prepared(profile);
        prepared.trace = trace;
        prepared.preparedDraw = preparedFor(context, preparedDraw);
        prepared.passAttachments = PassAttachmentMemoEnabled();
        const struct HeldSpace {
            DrawWork& prepared;
            ~HeldSpace() {
                const auto& resources = prepared.resolved.resources;
                if (resources == nullptr || !resources->SpaceReuse() || !resources->SpaceHeld()) return;
                if (prepared.spaceKeep != nullptr) *prepared.spaceKeep = resources->ReleaseSpace();
                else if (prepared.recorder != nullptr) resources->HoldSpaceThrough(prepared.recorder->Id(), prepared.recorder->OpenSerial());
                else static_cast<void>(resources->ReleaseSpace());
            }
        } heldSpace{prepared};
        bool sharePrepared = false;
        try {
            if (!prepareDraw(context, firstWindow, draw, shaders, snapshots, prepared, {})) {
                keepHeldSpace(prepared);
                return DrawResult::Handled;
            }
            sharePrepared = !draw.indirect && prepared.lean && !prepared.multisampled && prepared.stencilReplay.empty() && prepared.resolved.resources != nullptr && !prepared.resolved.resources->SpaceReuse() && !prepared.targets.empty() && std::none_of(prepared.targets.begin(), prepared.targets.end(), [](const TargetBinding& binding) { return binding.resident == nullptr || binding.proxied || binding.stagedTemporary != nullptr || binding.dump != nullptr; });
            const bool finalCompletion = prepared.completion;
            const bool finalWaited = prepared.outcome.waited;
            if (sharePrepared) {
                prepared.completion = false;
                prepared.outcome.waited = false;
            }
            recordDrawWork(context, firstWindow, draw, shaders, prepared);
            if (sharePrepared) {
                for (std::uint32_t base = firstWindow.renderLayers; base < state.renderLayers;) {
                    auto window = makeWindow(base);
                    if (base + window.renderLayers >= state.renderLayers) {
                        prepared.completion = finalCompletion;
                        prepared.outcome.waited = finalWaited;
                    }
                    for (std::size_t index = 0; index < window.colors.size(); ++index) {
                        const auto& color = window.colors[index];
                        prepared.targets[index].color = color;
                        prepared.targetViews[index] = prepared.targets[index].resident->AttachmentView(color.format, color.mip, color.depthSlice, color.layers, color.arraySlice);
                    }
                    if (prepared.masked.has_value()) {
                        prepared.masked->renderLayers = window.renderLayers;
                        prepared.masked->meshLayerBase = window.meshLayerBase;
                        prepared.masked->meshLayerCount = window.meshLayerCount;
                        prepared.masked->colors = window.colors;
                        prepared.masked->color = window.color;
                    }
                    const auto& pipelineState = prepared.masked.has_value() ? *prepared.masked : window;
                    const auto layouts = prepared.resolved.resources->SetLayouts();
                    prepared.pipeline = CachedPipeline(context, pipelineState, prepared.inputs.VertexLayout(), layouts, shaders, VK_IMAGE_LAYOUT_GENERAL);
                    RecordGraphicsPipelineInputs(context, pipelineState, prepared.inputs.VertexLayout(), layouts, shaders, VK_IMAGE_LAYOUT_GENERAL, prepared.pipeline);
                    prepared.framebuffer = prepared.pipeline->AcquireFramebuffer(prepared.targetViews, prepared.framebufferOwners, window.renderExtent, window.renderLayers);
                    recordDrawWork(context, window, draw, shaders, prepared);
                    base += window.renderLayers;
                }
            }
        } catch (...) {
            ThreadTargetMemo().Invalidate();
            keepHeldSpace(prepared);
            throw;
        }
        keepHeldSpace(prepared);
        if (!sharePrepared) {
            for (std::uint32_t base = firstWindow.renderLayers; base < state.renderLayers;) {
                auto window = makeWindow(base);
                Draw(context, window, draw, shaders, snapshots, nullptr, trace);
                base += window.renderLayers;
            }
        }
        return DrawResult::Handled;
    }
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    DrawWork prepared(profile);
    prepared.recipeOut = recipeOut;
    prepared.trace = trace;
    prepared.shape = shape;
    prepared.preparedDraw = preparedFor(context, preparedDraw);
    prepared.passAttachments = PassAttachmentMemoEnabled();
    const struct HeldSpace {
        DrawWork& prepared;
        ~HeldSpace() {
            const auto& resources = prepared.resolved.resources;
            if (resources == nullptr || !resources->SpaceReuse() || !resources->SpaceHeld()) return;
            if (prepared.spaceKeep != nullptr) *prepared.spaceKeep = resources->ReleaseSpace();
            else if (prepared.recorder != nullptr) resources->HoldSpaceThrough(prepared.recorder->Id(), prepared.recorder->OpenSerial());
            else static_cast<void>(resources->ReleaseSpace());
        }
    } heldSpace{prepared};
    try {
        if (prepareDraw(context, state, draw, shaders, snapshots, prepared, deviceCurrent)) recordDrawWork(context, state, draw, shaders, prepared);
    } catch (...) {
        ThreadTargetMemo().Invalidate();
        keepHeldSpace(prepared);
        throw;
    }
    keepHeldSpace(prepared);
    return prepared.inputs.result;
}

bool RequestDrawPipeline(const Context& context, const State& state, std::span<const CompiledShader> shaders, const std::function<bool(std::function<void()>)>& submit) {
    const auto refuse = [](HandoverRefusal reason) {
        NoteHandoverRefusal(reason);
        return false;
    };
    if (context.descriptorCache == nullptr || shaders.empty() || std::ranges::any_of(shaders, [](const CompiledShader& shader) { return shader.program == nullptr; })) return refuse(HandoverRefusal::Unready);
    if (state.stages.tessellationGeometry) return refuse(HandoverRefusal::TessellationGeometry);
    if (state.stages.mesh && state.layerExports != 0u && state.renderLayers > context.meshLimits.maxMeshOutputLayers) return refuse(HandoverRefusal::MeshLayerWindows);
    if (std::ranges::any_of(shaders, [](const CompiledShader& shader) { return !shader.program->stencilReferences.empty(); })) return refuse(HandoverRefusal::StencilReplay);
    if (state.pixelEarlyZ && PartialSampleMask(state) && DepthStencilTests(state) && SampleMaskAfterEarlyTests(context, state, shaders)) return refuse(HandoverRefusal::EarlyTestsSampleMask);
    if (std::ranges::any_of(state.colors, [&](const ColorTarget& color) { return AttachmentProxyFormat(context, color.format) != VK_FORMAT_UNDEFINED; })) return refuse(HandoverRefusal::ProxiedFormat);
    if (DefersPipelineBuild(shaders)) return refuse(HandoverRefusal::DeferredBuild);
    try {
        bool memoized = false;
        bool hit = false;
        const auto masked = maskedState(state, CachedFragmentOutputs(context, shaders, state, memoized, hit));
        VertexInputLayout built;
        std::shared_ptr<const VertexInputLayout> retained;
        planVertexInput(context, shaders, built, retained);
        const auto layouts = DescribeSetLayouts(context, shaders);
        static const bool drawTransitions = std::getenv("APS5_DRAW_TRANSITIONS") != nullptr;
        const auto resident = [&](const ColorTarget& color) { return color.samples > 1u || (context.detiler != nullptr && (!ColorTileModeIsLinear(color.tileMode) || context.hostImportAlignment != 0u)); };
        const bool lean = RecordDraws() && context.recorder != nullptr && !drawTransitions && DumpTargetLimit() == 0 && std::ranges::all_of(state.colors, resident);
        const auto attachmentLayout = lean ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        return RequestCachedPipeline(context, masked.has_value() ? *masked : state, retained != nullptr ? *retained : built, layouts.View(), shaders, attachmentLayout, submit);
    } catch (const std::exception&) {
        return refuse(HandoverRefusal::Unpredictable);
    }
}

std::shared_ptr<Pipeline> PrebuildDrawPipeline(const Context& context, const State& state, std::span<const CompiledShader> shaders) {
    if (context.descriptorCache == nullptr || shaders.empty() || state.stages.tessellationGeometry || DefersPipelineBuild(shaders)) return {};
    if (state.stages.mesh && state.layerExports != 0u && state.renderLayers > context.meshLimits.maxMeshOutputLayers) return {};
    if (std::ranges::any_of(shaders, [](const CompiledShader& shader) { return shader.program == nullptr || !shader.program->stencilReferences.empty() || shader.program->stencilAttachmentExport; })) return {};
    if (state.pixelEarlyZ && PartialSampleMask(state) && DepthStencilTests(state) && SampleMaskAfterEarlyTests(context, state, shaders)) return {};
    if (std::ranges::any_of(state.colors, [&](const ColorTarget& color) { return AttachmentProxyFormat(context, color.format) != VK_FORMAT_UNDEFINED; })) return {};
    static const bool drawTransitions = std::getenv("APS5_DRAW_TRANSITIONS") != nullptr;
    if (!context.graphicsPipelineLibrary && RecordDraws() && context.recorder != nullptr && !drawTransitions) return {};
    PerformanceTimer timing("Vulkan.GraphicsPipelineBeforeLock");
    try {
        bool memoized = false;
        bool hit = false;
        const auto masked = maskedState(state, CachedFragmentOutputs(context, shaders, state, memoized, hit));
        VertexInputLayout built;
        std::shared_ptr<const VertexInputLayout> retained;
        planVertexInput(context, shaders, built, retained);
        const auto layouts = DescribeSetLayouts(context, shaders);
        return PrebuildCachedPipeline(context, masked.has_value() ? *masked : state, retained != nullptr ? *retained : built, layouts.View(), shaders, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    } catch (const std::exception&) {
        return {};
    }
}

namespace {
std::vector<std::pair<std::uint64_t, std::uint32_t>>& shadowPreBlocks() {
    thread_local std::vector<std::pair<std::uint64_t, std::uint32_t>>* blocksSlot = nullptr;
    auto& blocks = ShaderRecompiler::ThreadOwned(blocksSlot);
    return blocks;
}
}

DrawRecipeOutcome DrawWithRecipe(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, std::span<const GuestMemorySnapshot> snapshots, const DrawRecipe& recipe, const DrawTraceContext* trace, const std::function<bool()>& deviceCurrent) {
    const DepthCopySourceScope depthCopySource(state.depthCopySource);
    if (context.recorder != nullptr) context.recorder->BoundKeptBytes();
    static_cast<void>(snapshots);
    PerformanceTimer timing("Graphics.DrawWithRecipe");
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    DrawTimer timer(profile);
    DrawRecipeOutcome result;
    DrawOutcome outcome;
    outcome.kind = KindRecipeHit;
    const auto waitedBefore = profile ? Recorder::ThreadWaitedMs() : 0.0;
    double ownWaitedMs = 0;
    const auto miss = [&](DrawRecipeMiss reason) {
        result.miss = reason;
        if (static const bool leanStats = std::getenv("APS5_LEAN_STATS") != nullptr; leanStats && ThinDrawWordsInUse() != nullptr) {
            static std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(DrawRecipeMiss::Count) + 1> thinMisses{};
            thinMisses[static_cast<std::size_t>(reason)].fetch_add(1, std::memory_order_relaxed);
            if ((thinMisses.back().fetch_add(1, std::memory_order_relaxed) & 0x1fffu) == 0u) {
                std::fprintf(stderr, "[thin-miss]");
                for (std::size_t index = 1; index < static_cast<std::size_t>(DrawRecipeMiss::Count); ++index) std::fprintf(stderr, " %s %llu", DrawRecipeMissName(static_cast<DrawRecipeMiss>(index)), static_cast<unsigned long long>(thinMisses[index].load()));
                std::fprintf(stderr, "\n");
            }
        }
        if (profile) {
            auto& stats = Profile();
            std::lock_guard lock(stats.mutex);
            ++stats.recipeMisses[static_cast<std::size_t>(reason)];
        }
        return result;
    };
    Require(!draw.indirect, "a draw recipe covers direct draws only");
    auto* recorder = Recorder::Active();
    if (state.quadList || StripPatches(state, shaders) || !RecordDraws() || recorder == nullptr || DumpTargetLimit() != 0) return miss(DrawRecipeMiss::NotRecordable);
    if (recipe.hasDepth != state.depth.has_value()) return miss(DrawRecipeMiss::TargetGone);
    if (!ZeroVertexLayoutMatches(recipe.vertexInput, shaders.front().program->vertexAttributes)) return miss(DrawRecipeMiss::Proof);
    const std::size_t expectedViews = state.colors.size() + (recipe.hasDepth ? 1u : 0u);
    const bool multisampled = !recipe.multisampleAttachments.empty();
    const auto colorCount = multisampled ? recipe.multisampleAttachments.size() : recipe.targets.size();
    Require(colorCount == state.colors.size() && recipe.targetViews.size() == expectedViews, "draw recipe targets do not match the state");
    const auto plan = planDraw(context, state, draw, shaders, &recipe, outcome, timer);
    DrawInputs inputs;
    if (plan.nothing) inputs.nothing = true;
    else inputs = prepareDrawInputs(context, state, draw, shaders, plan, timer, timing, deviceCurrent);
    if (inputs.result == DrawResult::RecorderLost) return miss(DrawRecipeMiss::RecorderLost);
    if (inputs.nothing) {
        result.recorded = true;
        return result;
    }
    if (VertexInputNeedsPerDrawLayout(shaders.front().program->vertexAttributes, inputs.minIndex)) return miss(DrawRecipeMiss::Proof);
    // The resident-target proof on the stored images (design_cpu_final 3.7): while an image is
    // still the storage cache's for its surface (StorageImageCached: the cache entry, removed under
    // the cache mutex before an eviction's flush, and the LRU touch a lookup would make), it is
    // what the lookup would return, and Refresh brings it up to date exactly as the lookup's does
    // (FlushPending, the whole-surface collect and UnchangedSince, the key scan). An image gone
    // from the cache is a miss: the ordinary path looks up anew.
    const bool passAttachments = PassAttachmentMemoEnabled();
    std::vector<std::shared_ptr<void>> multisampleOwners;
    std::vector<VkImage> multisampleImages;
    if (multisampled) {
        multisampleOwners.reserve(state.colors.size());
        multisampleImages.reserve(state.colors.size());
    }
    const bool verifyAttachments = passAttachments && !multisampled && VerifyPassAttachments() && [&] {
        InlineList<std::shared_ptr<StorageTexture>, 8> ignored;
        return matchAttachmentMemo(context, state, ignored, recipe.targetViews);
    }();
    InlineList<std::shared_ptr<StorageTexture>, 8> targets;
    const bool attachmentsFromMemo = passAttachments && !multisampled && !VerifyPassAttachments() && matchAttachmentMemo(context, state, targets, recipe.targetViews);
    const bool memoActive = TargetMemoEnabled();
    const struct ThrowMemoGuard {
        int uncaught = std::uncaught_exceptions();
        ~ThrowMemoGuard() {
            if (std::uncaught_exceptions() > uncaught) ThreadTargetMemo().Invalidate();
        }
    } throwMemoGuard{};
    if (!memoActive) dropTargetMemo();
    else if (multisampled) {
        auto& memo = ThreadTargetMemo();
        if (ownsTargetMemo(memo) && (memo.colors.valid || memo.depth.valid)) noteTargetMemo(TargetMemoEvent::RecipeInvalidated);
        memo.Invalidate();
    }
    const bool memoConsulted = memoActive && !multisampled && !attachmentsFromMemo;
    const bool memoServes = memoConsulted && (!verifyAttachments || VerifyTargetMemo());
    TargetProof targetProof;
    TargetProof admissionProof;
    bool repeatedColors = false;
    bool repeatedDepth = false;
    if (memoConsulted) {
        static_cast<void>(ownsTargetMemo(ThreadTargetMemo()));
        targetProof = currentTargetProof(context);
        admissionProof = targetProof;
    }
    if (memoServes && !state.colors.empty()) {
        repeatedColors = repeatRecipeColors(state, targetProof, recipe.targets, recipe.targetViews, targets);
    }
    const auto resolveRecipeColors = [&](InlineList<std::shared_ptr<StorageTexture>, 8>& resolved, std::vector<std::shared_ptr<void>>& msOwners, std::vector<VkImage>& msImages) -> bool {
        resolved = {};
        if (multisampled) {
            msOwners.clear();
            msImages.clear();
        }
        for (std::size_t index = 0; index < colorCount; ++index) {
            timer.phase(PhaseSetup);
            if (multisampled) {
                const auto& color = state.colors[index];
                const auto& attachment = recipe.multisampleAttachments[index];
                auto owner = attachment.owner.lock();
                if (!RepeatMultisampleTargetView(context, color, owner, attachment.image, recipe.targetViews[index])) return false;
                msOwners.push_back(std::move(owner));
                msImages.push_back(attachment.image);
                resolved.EmplaceBack(nullptr);
                timer.phase(PhaseReadTarget);
                continue;
            }
            const auto viewBytes = colorViewBytes(state.colors[index], state.colors[index].bytes);
            static_cast<void>(FlushDepthPlanes(state.colors[index].MemoryAddress(), viewBytes, DepthPlaneScope::Whole));
            RetireDepthSurfaces(context.device, state.colors[index].MemoryAddress(), viewBytes);
            ClaimMultisampleTargetMemory(state.colors[index].MemoryAddress(), viewBytes);
            if (state.colors[index].fmaskAddress != 0) GuardOneFragmentFmask(context, state.colors[index]);
            auto stored = recipe.targets[index].lock();
            if (stored == nullptr || !StorageImageCached(context, stored.get()) || !StorageImageServesMetadata(*stored, SurfaceForTarget(state.colors[index]))) return false;
            auto resident = refreshResidentTarget(context, state, state.colors[index], outcome, profile, [&] {
                if (state.colors[index].arrayLastSlice != 0) stored->RefreshLayers(state.colors[index].arraySlice, state.colors[index].layers);
                else stored->Refresh();
                return stored;
            });
            timer.phase(PhaseReadTarget);
            if (resident == nullptr) return false;
            resolved.EmplaceBack(std::move(resident));
        }
        return true;
    };
    const auto prepareRecipeDepth = [&] {
        noteTargetMemo(TargetMemoEvent::DepthFallback);
        return DepthSurfaceViewWithStencilWriteIntent(context, *state.depth, state.depthWrite, state.stencilTest, writesStencilTarget(state), overwrittenStencil(state));
    };
    if (attachmentsFromMemo) {
        noteAttachments(AttachmentEvent::Hit);
        for (std::size_t index = 0; index < state.colors.size(); ++index) {
            if (state.colors[index].fmaskAddress != 0) GuardOneFragmentFmask(context, state.colors[index]);
        }
    } else {
        if (!repeatedColors && !resolveRecipeColors(targets, multisampleOwners, multisampleImages)) return miss(DrawRecipeMiss::TargetGone);
        VkImageView depthView = VK_NULL_HANDLE;
        if (recipe.hasDepth) {
            if (memoServes && state.depthAnchorSamples == 0 && !overwrittenStencil(state)) {
                const auto repeatedView = repeatDepth(context, state, repeatedColors ? &targetProof : nullptr);
                if (repeatedView != VK_NULL_HANDLE && repeatedView == recipe.targetViews.back()) {
                    depthView = repeatedView;
                    repeatedDepth = true;
                    noteTargetMemo(TargetMemoEvent::DepthHit);
                }
            }
            if (!repeatedDepth) {
                timer.phase(PhaseSetup);
                depthView = prepareRecipeDepth();
                timer.phase(PhaseReadTarget);
                if (recipe.targetViews.back() != depthView) return miss(DrawRecipeMiss::TargetGone);
            }
        }
        if (repeatedColors && (targetMemoOwner.load(std::memory_order_relaxed) != &ThreadTargetMemo() || !colorProofMatches(targetProof, currentTargetProof(context)) || !std::ranges::all_of(targets.Span(), [](const std::shared_ptr<StorageTexture>& resident) { return resident != nullptr && resident->Cached(); }))) {
            noteTargetMemo(TargetMemoEvent::PostDepthInvalidated);
            repeatedColors = false;
            repeatedDepth = false;
            admissionProof = currentTargetProof(context);
            if (!resolveRecipeColors(targets, multisampleOwners, multisampleImages)) return miss(DrawRecipeMiss::TargetGone);
            if (recipe.hasDepth) {
                timer.phase(PhaseSetup);
                depthView = prepareRecipeDepth();
                timer.phase(PhaseReadTarget);
                if (recipe.targetViews.back() != depthView) return miss(DrawRecipeMiss::TargetGone);
            }
        }
        if (repeatedColors) {
            for (const auto& resident : targets.Span()) {
                resident->NoteProved();
                resident->NoteUsed(Recorder::SubmittedBatches());
            }
            noteTargetMemo(TargetMemoEvent::Accept);
            if (recipe.hasDepth && !repeatedDepth) noteTargetMemo(TargetMemoEvent::AcceptWithDepthMiss);
            if (!VerifyTargetMemo()) noteTargetMemo(TargetMemoEvent::AvoidedRefreshLookups, state.colors.size());
        }
        if ((repeatedColors || repeatedDepth) && VerifyTargetMemo()) {
            noteTargetMemo(TargetMemoEvent::VerifyChecked);
            const auto verifyProof = currentTargetProof(context);
            const auto ownProofBreaks = GuestMemory::OwnProofBreaks();
            const auto ownPendingMoves = StorageTexture::OwnPendingMoves();
            const auto ownRefreshWork = StorageTexture::OwnRefreshWork();
            std::vector<TargetBinding> verifyTargets;
            if (repeatedColors) {
                const auto span = targets.Span();
                verifyTargets.reserve(span.size());
                for (std::size_t index = 0; index < span.size(); ++index) {
                    TargetBinding binding{};
                    binding.color = state.colors[index];
                    binding.resident = span[index];
                    verifyTargets.push_back(std::move(binding));
                }
            }
            const auto* owed = targetObligation(context, state, verifyTargets, repeatedDepth);
            Require(owed == nullptr, std::string("APS5_VERIFY_TARGET_MEMO: a repeated recipe target skipped ") + (owed != nullptr ? owed : ""));
            if (repeatedColors) {
                InlineList<std::shared_ptr<StorageTexture>, 8> checkedTargets;
                std::vector<std::shared_ptr<void>> ignoredOwners;
                std::vector<VkImage> ignoredImages;
                const bool resolved = resolveRecipeColors(checkedTargets, ignoredOwners, ignoredImages);
                const auto repeatedSpan = targets.Span();
                const auto checkedSpan = checkedTargets.Span();
                Require(resolved && std::ranges::equal(repeatedSpan, checkedSpan), "APS5_VERIFY_TARGET_MEMO: a repeated recipe color differs from its lookup");
            }
            if (repeatedDepth) {
                const auto fullDepth = prepareRecipeDepth();
                Require(fullDepth == depthView, "APS5_VERIFY_TARGET_MEMO: a repeated recipe depth differs from its lookup");
            }
            const auto* moved = StorageTexture::OwnRefreshWork() != ownRefreshWork ? "image content" : GuestMemory::OwnProofBreaks() != ownProofBreaks ? "proofs" : StorageTexture::OwnPendingMoves() != ownPendingMoves ? "pending" : verifyProof.MovedBefore(currentTargetProof(context));
            Require(moved == nullptr, std::string("APS5_VERIFY_TARGET_MEMO: a repeated recipe target's lookup moved ") + (moved != nullptr ? moved : ""));
        }
        if (memoConsulted) {
            const bool retainedOwner = ownsTargetMemo(ThreadTargetMemo());
            const auto preparedProof = currentTargetProof(context);
            const bool unchangedColors = state.colors.empty() ? !ThreadTargetMemo().colors.valid : (repeatedColors && ThreadTargetMemo().colors.valid && ThreadTargetMemo().colors.proof == preparedProof);
            const bool unchangedDepth = (ThreadTargetMemo().depth.valid && ThreadTargetMemo().depth.proof == preparedProof &&
                (repeatedDepth || (!recipe.hasDepth && !ThreadTargetMemo().depth.descriptor))) ||
                (recipe.hasDepth && state.depth->samples != 1u && !ThreadTargetMemo().depth.valid);
            const bool unchanged = retainedOwner && unchangedColors && unchangedDepth;
            if (admissionProof == preparedProof) {
                if (!unchanged) rememberRecipeTargets(state, targets.Span(), recipe.targetViews, preparedProof);
            } else {
                noteTargetMemo(TargetMemoEvent::Admission);
                ThreadTargetMemo().Invalidate();
            }
        }
        if (verifyAttachments) {
            const auto matchedTargets = targets.Span();
            checkAttachmentViews(state, recipe.targetViews, [&](std::size_t index) { return matchedTargets[index]; });
        }
    }
    timer.phase(PhasePrepare);
    // The template's proof (rules R6/R7): ProveCurrent, T1 included, the alias checks the trimmed
    // key leaves to a hit repeated; a failure removes the template from the cache (the batch keeps
    // it) and the caller rebuilds.
    auto resources = recipe.templateRef.lock();
    if (resources == nullptr) {
        resources = SharedResourceCache().Find(recipe.key);
        if (resources == nullptr || !resources->Reusable() || resources->SpaceReuse()) return miss(DrawRecipeMiss::TemplateGone);
    }
    Require(resources->Reusable(), "draw recipe over a non-reusable template");
    static const bool cleanShadow = std::getenv("APS5_CLEAN_SHADOW") != nullptr && GuestMemory::BlockGenerationsEnabled();
    const bool shadowed = cleanShadow && ThinDrawWordsInUse() != nullptr;
    bool wouldSkip = false;
    bool hadBlocks = false;
    if (shadowed) {
        wouldSkip = resources->ProofBlocksUnchanged();
        hadBlocks = wouldSkip || resources->ProofBlocksValid();
        resources->SnapshotProofBlocks(shadowPreBlocks());
    }
    const auto proofStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const bool proved = resources->ProveCurrent(shaders, &result.proof);
    if (shadowed && !result.proof.epochHit) {
        static std::array<std::atomic<std::uint64_t>, 6> shadow{};
        shadow[0].fetch_add(1, std::memory_order_relaxed);
        if (wouldSkip) shadow[1].fetch_add(1, std::memory_order_relaxed);
        else if (hadBlocks) {
            shadow[2].fetch_add(1, std::memory_order_relaxed);
            static std::array<std::atomic<std::uint64_t>, 16> bySource{};
            const auto source = resources->ChangedBlockSource();
            bySource[source & 0xfu].fetch_add(1, std::memory_order_relaxed);
            static std::atomic<std::uint64_t> printed{0};
            if ((printed.fetch_add(1, std::memory_order_relaxed) & 0x1ffffu) == 0x1ffffu) {
                std::fprintf(stderr, "[clean-sources]");
                static const char* names[] = {"cpu-stamp", "driver-stamp", "pending", "unwatch", "forget", "release", "import", "s7", "registry", "gpu-mark", "gpu-possibly", "cpu-fault", "host-write", "s13", "s14", "other"};
                for (std::size_t index = 0; index < 16; ++index) if (bySource[index].load() != 0) std::fprintf(stderr, " %s %llu", names[index], static_cast<unsigned long long>(bySource[index].load()));
                std::fprintf(stderr, "%c", 10);
            }
        }
        const bool trivial = proved && result.proof.path == ShaderResources::ProofPath::Fast;
        if (wouldSkip && !trivial) shadow[3].fetch_add(1, std::memory_order_relaxed);
        if (wouldSkip && !trivial && !proved) shadow[2].fetch_add(0, std::memory_order_relaxed);
        static std::array<std::atomic<std::uint64_t>, 4> paths{};
        paths[proved ? static_cast<std::size_t>(result.proof.path) : 3].fetch_add(1, std::memory_order_relaxed);
        if ((shadow[5].fetch_add(1, std::memory_order_relaxed) & 0x3ffffu) == 0x3ffffu) std::fprintf(stderr, "[proof-paths] fast %llu own-refreshed %llu full %llu failed %llu%c", static_cast<unsigned long long>(paths[0].load()), static_cast<unsigned long long>(paths[1].load()), static_cast<unsigned long long>(paths[2].load()), static_cast<unsigned long long>(paths[3].load()), 10);
        if (proved) resources->KeepProofBlocks(std::move(shadowPreBlocks()));
        else resources->ForgetProofBlocks();
        if ((shadow[4].fetch_add(1, std::memory_order_relaxed) & 0x3ffffu) == 0x3ffffu) std::fprintf(stderr, "[clean-shadow] %llu proofs: %llu would skip (blocks unchanged), %llu blocks changed, %llu unsound (skip but the proof failed or took a slow path); %llu block bumps\n", static_cast<unsigned long long>(shadow[0].load()), static_cast<unsigned long long>(shadow[1].load()), static_cast<unsigned long long>(shadow[2].load()), static_cast<unsigned long long>(shadow[3].load()), static_cast<unsigned long long>(GuestMemory::BlockBumps()));
    }
    if (profile) result.proofUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - proofStart).count();
    if (!proved) {
        SharedResourceCache().Remove(recipe.key, resources.get());
        countCache(&DrawProfile::cacheInvalidated);
        resources->KeepStorageImageBytes(*recorder);
        recorder->Keep(std::move(resources));
        timer.phase(PhaseLookup);
        return miss(DrawRecipeMiss::Proof);
    }
    resources->RequireStorageDccKeysWritable();
    const auto moved = resources->MovedReadOnlyBuffers(shaders, *recorder, &state.color);
    if (!moved.has_value()) return miss(DrawRecipeMiss::Buffers);
    if (multisampled) {
        const auto& sources = resources->MultisampleSources();
        for (const auto& color : state.colors) {
            if (std::ranges::find(sources, color.surfaceAddress) != sources.end()) return miss(DrawRecipeMiss::Proof);
        }
    }
    const bool samplesDepth = samplesAttachedDepth(context, state, *resources, plan.renderOverride);
    CheckBufferAliases(*resources, shaders, state.color, draw.indexAddress, inputs.indexBytes);
    if (ThinDrawWordsInUse() == nullptr) SharedResourceCache().Touch(recipe.key);
    countCache(&DrawProfile::cacheHits);
    timer.phase(PhaseLookup);
    outcome.completion = resources->ChecksFaults();
    outcome.recorded = true;
    // The pipeline is the recipe's while the pipeline store still holds it (its device's teardown
    // or its eviction bound drops it: a miss). The framebuffer is the recipe's while the pipeline's
    // list holds it: the views are the stored targets' (stable while they live, and they are the
    // same objects), so AcquireFramebuffer only runs when the list evicted it.
    auto pipeline = recipe.pipeline.lock();
    if (pipeline == nullptr) return miss(DrawRecipeMiss::ObjectsGone);
    RecordGraphicsPipelineInputs(context, recipe.masked ? *recipe.masked : state, recipe.vertexInput,
                                 resources->SetLayouts(), shaders, recipe.attachmentLayout, pipeline);
    if (recipe.hasDepth && writesDepthTarget(state)) {
        const auto unwrittenRendered = NoteDepthSurfaceWrite(context, *state.depth);
        if (state.rasterizerDiscard && unwrittenRendered) NoteDepthSurfaceRendered(context, *state.depth, *unwrittenRendered);
        KeepDrawnDepthPlanesStale(state.depthWrite, writesStencilTarget(state));
    }
    auto framebuffer = recipe.framebuffer.lock();
    if (framebuffer == nullptr || (recipe.hasDepth && framebuffer->DepthReleases() != DepthSurfacesReleased())) {
        const auto stored = targets.Span();
        const auto framebufferOwners = multisampled ? multisampleOwners : std::vector<std::shared_ptr<void>>(stored.begin(), stored.end());
        framebuffer = pipeline->AcquireFramebuffer(recipe.targetViews, framebufferOwners, state.renderExtent, state.renderLayers);
    }
    timer.phase(PhasePipeline);
    const auto recordStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    BorrowedDraw record{resources, pipeline, framebuffer};
    record.recorder = recorder;
    record.masked = recipe.masked.has_value() ? &*recipe.masked : nullptr;
    record.completion = outcome.completion;
    record.moved = *moved;
    record.targetViews = recipe.targetViews;
    record.targets = targets.Span();
    record.multisampleTargets = std::move(multisampleOwners);
    record.multisampleImages = std::move(multisampleImages);
    record.samplesDepth = samplesDepth;
    InlineList<std::pair<std::uint32_t, std::uint32_t>, 8> slices;
    for (const auto& color : state.colors) slices.EmplaceBack(color.arraySlice, color.arrayLastSlice != 0 ? color.layers : 1u);
    record.targetSlices = slices.Span();
    auto pushBytes = recipe.pushBytes;
    if (recipe.pushStages != 0) {
        pushBytes = AssemblePushConstants(shaders);
        record.resources->PatchPushConstants(pushBytes);
        if (const auto* thin = ThinDrawWordsInUse(); thin != nullptr) {
            for (std::size_t stage = 0; stage < shaders.size() && stage < thin->userData.size(); ++stage) {
                const auto& program = *shaders[stage].program;
                const auto& forwarded = program.shaderDataUserWords;
                const auto user = thin->userData[stage];
                for (std::size_t slot = 0; slot < forwarded.size() && (slot + 1) * sizeof(std::uint32_t) <= program.pushConstants.size(); ++slot) {
                    const auto at = shaders[stage].pushConstantOffset + slot * sizeof(std::uint32_t);
                    if (forwarded[slot] >= user.size() || at + sizeof(std::uint32_t) > pushBytes.size()) continue;
                    std::memcpy(pushBytes.data() + at, &user[forwarded[slot]], sizeof(std::uint32_t));
                }
            }
        }
    }
    record.pushBytes = &pushBytes;
    record.pushStages = recipe.pushStages;
    record.depthLocations = passDepthLocations(context, state, *record.pipeline);
    noteDepthRendered(context, state, *record.pipeline);
    recordDraw(context, state, draw, shaders, inputs, record, outcome, timer, ownWaitedMs, trace);
    if (PassAttachmentMemoEnabled() && !attachmentsFromMemo) rememberRecipeAttachments(context, state, recorder, targets.Span(), recipe.targetViews);
    if (profile) {
        result.recordUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - recordStart).count();
        auto& stats = Profile();
        std::lock_guard lock(stats.mutex);
        ++stats.recipeHits;
    }
    timing.Mark("draw_and_resource_release");
    reportDrawEnd(state, timer, nullptr, outcome, waitedBefore, ownWaitedMs, " recorded from recipe");
    result.recorded = true;
    return result;
}

namespace {

std::shared_ptr<StorageTexture> metadataPassResident(const Context& context, const ColorTarget& color) {
    if (ColorTileModeIsLinear(color.tileMode) || context.detiler == nullptr) return nullptr;
    const auto resident = CachedStorageSurface(context, SurfaceForTarget(color));
    return resident != nullptr && resident->GuestBytes() == color.bytes ? resident : nullptr;
}

}

std::vector<std::pair<std::uint64_t, std::uint64_t>> PipelinedColorMetadataPassWrites(const ColorMetadataPass& pass) {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> writes;
    if (pass.mode == ColorMetadataPass::Mode::Resolve) {
        if (!pass.source.has_value() || pass.targets.size() != 1) return writes;
        const auto& destination = pass.targets.front();
        if (destination.samples != 1u || destination.bytes == 0 || destination.cmaskAddress != 0) return writes;
        writes.emplace_back(destination.MemoryAddress(), destination.MemoryAddress() + destination.bytes);
        if (destination.dccAddress != 0) writes.emplace_back(destination.dccAddress, destination.dccAddress + std::max<std::size_t>(colorKeyCount(destination, destination.bytes), 1u));
        return writes;
    }
    if (pass.mode != ColorMetadataPass::Mode::EliminateFastClear && pass.mode != ColorMetadataPass::Mode::DccDecompress) return writes;
    for (const auto& color : pass.targets) {
        if (color.samples != 1u || color.bytes == 0) return {};
        const auto slices = std::max({color.depth, color.layers, 1u});
        writes.emplace_back(color.MemoryAddress(), color.MemoryAddress() + color.bytes * slices);
        if (color.cmaskAddress != 0) writes.emplace_back(color.cmaskAddress, color.cmaskAddress + std::max<std::size_t>(color.cmaskBytes * slices, 1u));
        if (color.dccAddress != 0) writes.emplace_back(color.dccAddress, color.dccAddress + std::max<std::size_t>(colorKeyCount(color, color.bytes), 1u));
    }
    return writes;
}

void RunColorMetadataPass(const Context& context, const ColorMetadataPass& pass) {
    if (pass.mode == ColorMetadataPass::Mode::Resolve) {
        Require(pass.source.has_value() && pass.targets.size() == 1, "CB resolve without its source and destination");
        const auto& destination = pass.targets.front();
        Require(!ColorTileModeIsLinear(destination.tileMode) && context.detiler != nullptr, "CB resolve into a target without a resident image is not implemented");
        auto surface = SurfaceForTarget(destination);
        if (destination.arrayLastSlice != 0 && ColorTileModeIsXor(destination.tileMode)) surface.pipeBankXor ^= ColorSliceXor(destination, destination.arraySlice);
        const auto resident = CachedStorageSurface(context, surface);
        Require(resident->Attachable(), "storage format cannot be a color attachment");
        resident->RequireDccKeysWritableForFirstWrite();
        PrepareMultisampleTargetForDraw_nid_no_patch(context, *pass.source, false);
        ResolveMultisampleTarget(context, *pass.source, *resident, destination.format, destination.mip, destination.depthSlice);
        return;
    }
    if (pass.mode == ColorMetadataPass::Mode::FmaskDecompress) {
        for (const auto& color : pass.targets) MaterializeMultisampleTargetClear(context, color);
        return;
    }
    const auto requireSupportedKeys = [&](const ColorTarget& color, DccKeys keys) {
        if (keys == DccKeys::Uncompressed) return;
        if (keys == DccKeys::ClearSingle) {
            Require(pass.mode == ColorMetadataPass::Mode::DccDecompress, "CB fast-clear eliminate over comp-to-single DCC keys (whether it expands them is not modeled)");
        } else {
            Require(IsDccClear(keys), std::string("CB metadata pass over DCC keys that are ") + DccKeysName(keys) + " (per-block metadata is not modeled)");
            static_cast<void>(clearTexel(color, keys));
        }
        RequireDccKeysWritable(color.dccAddress, color.bytes, colorKeyCount(color, color.bytes));
    };
    for (const auto& color : pass.targets) {
        if (color.samples == 1u && color.dccAddress != 0) requireSupportedKeys(color, CurrentDccKeys(color.dccAddress, color.bytes));
    }
    for (const auto& color : pass.targets) {
        if (color.samples != 1u) {
            MaterializeMultisampleTargetClear(context, color);
            continue;
        }
        ClaimMultisampleTargetMemory(color.MemoryAddress(), colorViewBytes(color, color.bytes));
        if (color.cmaskAddress != 0) {
            const auto resident = color.arrayLastSlice != 0 ? nullptr : metadataPassResident(context, color);
            if (materializeCmaskClear(context, color, resident) && resident != nullptr) resident->MarkDirty();
        }
        if (color.dccAddress == 0) continue;
        auto keys = CurrentDccKeys(color.dccAddress, color.bytes);
        if (keys == DccKeys::Uncompressed) continue;
        requireSupportedKeys(color, keys);
        if (keys == DccKeys::ClearSingle) {
            storeSingleTexels(context, color);
            if (const auto resident = metadataPassResident(context, color)) resident->Refresh();
            continue;
        }
        const auto texel = clearTexel(color, keys);
        const auto resident = metadataPassResident(context, color);
        if (resident != nullptr) {
            const char* refusal = nullptr;
            const bool current = keys == DccKeys::ClearRegister ? clearToTexel(*resident, texel, color.elementBytes, refusal, true) : StorageTexture::FindPending(color.address, color.bytes) == resident || (!clearNeedsTargetLayout(color, keys) && resident->UploadedKeys() == keys);
            if (current) {
                resident->MarkDirty();
                MarkDccUncompressed(context, color.dccAddress, color.bytes, colorKeyCount(color, color.bytes));
                continue;
            }
        }
        if (color.mipCount > 1 && resident == nullptr) {
            std::shared_ptr<StorageTexture> chain = CachedStorageSurface(context, SurfaceForTarget(color));
            if (materializeMipClear(context, color, chain)) continue;
        }
        storeClearTexels(context, color, texel);
        if (resident != nullptr && clearNeedsTargetLayout(color, keys)) resident->Refresh();
    }
}

AddressDrawReuseCounts AddressDrawReuseCounters() {
    AddressDrawReuseCounts counts{};
    const auto& counters = addressDrawReuses();
    for (std::size_t index = 0; index < counts.size(); ++index) counts[index] = counters[index].load(std::memory_order_relaxed);
    return counts;
}

const char* AddressDrawReuseName(AddressDrawReuse outcome) {
    return static_cast<std::size_t>(outcome) < AddressDrawReuseNames.size() ? AddressDrawReuseNames[static_cast<std::size_t>(outcome)] : "?";
}

void SetSpaceKeepFailuresForTest(std::uint32_t count) {
    spaceKeepFailures.store(count, std::memory_order_relaxed);
}

std::uint64_t ResolvedDrawResourcesForTest() {
    return resolvedDrawResources.load(std::memory_order_relaxed);
}

void SetDrawStopAfterResolveForTest(DrawStopForTest stop) {
    stopAfterResolve.store(static_cast<int>(stop), std::memory_order_relaxed);
}

std::uint64_t TargetMemoEvents(TargetMemoEvent event) {
    return targetMemoEvents()[static_cast<std::size_t>(event)].Sum();
}

const char* TargetMemoEventName(TargetMemoEvent event) {
    return static_cast<std::size_t>(event) < TargetMemoEventNames.size() ? TargetMemoEventNames[static_cast<std::size_t>(event)] : "?";
}

std::uint64_t TargetMemoBuildsForTest() {
    return targetMemoBuilds;
}

std::uint64_t TargetMemoHitNanosecondsForTest(const Context& context, const State& state, std::size_t repeats, std::size_t& hits) {
    std::vector<TargetBinding> targets;
    std::vector<VkImageView> views;
    const auto proof = currentTargetProof(context);
    hits = 0;
    const auto start = std::chrono::steady_clock::now();
    for (std::size_t repeat = 0; repeat < repeats; ++repeat) {
        targets.clear();
        targets.resize(state.colors.size());
        views.clear();
        if (repeatColors(context, state, proof, targets, views)) ++hits;
    }
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
}

std::uint64_t AddressDrawRebases() {
    return addressDrawRebases().load(std::memory_order_relaxed);
}

std::uint64_t AddressDrawReuseVerifications() {
    return addressDrawReuseVerifications().load(std::memory_order_relaxed);
}

VertexPlanScratchState ThreadVertexPlanScratch() {
    const auto& scratch = VertexPlanLease::Resting();
    VertexPlanScratchState state;
    state.busy = VertexPlanLease::Busy();
    state.resting = scratch.fetches.size() + scratch.fetchValid.size() + scratch.fetchOf.size() + scratch.zeroed.size() + scratch.isSolo.size() + scratch.plannedFetches.size() + scratch.plannedOf.size() + scratch.rangeHandles.size() + scratch.rangeOffsets.size();
    state.capacity = scratch.fetches.capacity() + scratch.fetchValid.capacity() + scratch.fetchOf.capacity() + scratch.zeroed.capacity() + scratch.isSolo.capacity() + scratch.plannedFetches.capacity() + scratch.plannedOf.capacity() + scratch.rangeHandles.capacity() + scratch.rangeOffsets.capacity();
    return state;
}

bool DrawPipelineEnabled() {
    static const bool enabled = std::getenv("APS5_DRAW_PIPELINE") != nullptr;
    return enabled;
}

bool CommitTrims() {
    return DrawPipelineEnabled();
}

FragmentOutputLookups ThreadFragmentOutputLookups() {
    return ThreadScratch<LastFragmentOutputs, LastFragmentOutputsTag>().lookups;
}


VkDrawCounts TakeVkDrawCounts() {
    VkDrawCounts counts;
    counts.direct = vkDrawCounts[static_cast<std::size_t>(VkDrawKind::Direct)].exchange(0, std::memory_order_relaxed);
    counts.indexed = vkDrawCounts[static_cast<std::size_t>(VkDrawKind::Indexed)].exchange(0, std::memory_order_relaxed);
    counts.indirect = vkDrawCounts[static_cast<std::size_t>(VkDrawKind::Indirect)].exchange(0, std::memory_order_relaxed);
    counts.mesh = vkDrawCounts[static_cast<std::size_t>(VkDrawKind::Mesh)].exchange(0, std::memory_order_relaxed);
    return counts;
}

}
