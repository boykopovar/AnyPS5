#ifndef APS5_SOFTWARE_LOOKUP_DEVICE_HPP
#define APS5_SOFTWARE_LOOKUP_DEVICE_HPP

#include "DeviceImageTableAbi.hpp"
#include "BindlessImageAbi.hpp"
#include <vulkan/vulkan.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace SoftwareLookup {

struct Push {
    std::uint64_t header;
    std::uint64_t descriptors;
    std::uint64_t indices;
    std::uint64_t results;
    std::uint64_t slots;
    std::uint64_t samplers;
    std::uint32_t interfaceLow;
    std::uint32_t interfaceHigh;
    std::uint32_t mode;
    std::uint32_t iterations;
    std::uint32_t listMask;
    std::uint32_t pc;
};

inline constexpr std::uint32_t PairMode = 4u;

struct BufferState {
    VkDeviceSize size = 0;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize offset = 0;
};

struct ImageState {
    std::uint32_t width = 0;
    std::vector<std::uint32_t> texels;
};

struct Submission {
    VkFence fence = VK_NULL_HANDLE;
    std::vector<std::function<void()>> commands;
};

struct Driver {
    std::recursive_mutex mutex;
    std::uint64_t next = 1;
    std::map<VkBuffer, BufferState> buffers;
    std::map<VkDeviceMemory, std::vector<std::byte>> memories;
    std::map<VkImage, ImageState> images;
    std::map<VkImageView, VkImage> views;
    std::map<std::pair<VkDescriptorSet, std::uint32_t>, std::map<std::uint32_t, VkImageView>> descriptors;
    std::map<VkCommandBuffer, std::vector<std::function<void()>>> recording;
    std::map<VkCommandBuffer, VkDescriptorSet> heapSets;
    std::map<VkCommandBuffer, Push> pushed;
    std::vector<Submission> pending;
    std::set<VkFence> signaled;
    std::uint64_t staleSlots = 0;
};

inline Driver& State() {
    static Driver driver;
    return driver;
}

inline std::uint64_t StaleSlots() {
    const std::lock_guard lock(State().mutex);
    return State().staleSlots;
}

template<typename THandle>
THandle Handle() {
    const auto value = State().next++;
    if constexpr (std::is_pointer_v<THandle>) return reinterpret_cast<THandle>(static_cast<std::uintptr_t>(value));
    else return static_cast<THandle>(value);
}

inline std::byte* Bytes(VkBuffer handle) {
    const auto& buffer = State().buffers.at(handle);
    return State().memories.at(buffer.memory).data() + buffer.offset;
}

inline void Execute(VkFence until) {
    auto& driver = State();
    auto last = driver.pending.end();
    if (until != VK_NULL_HANDLE) {
        last = std::find_if(driver.pending.begin(), driver.pending.end(), [&](const Submission& item) { return item.fence == until; });
        if (last == driver.pending.end()) return;
        ++last;
    }
    std::vector<Submission> ready(std::make_move_iterator(driver.pending.begin()), std::make_move_iterator(last));
    driver.pending.erase(driver.pending.begin(), last);
    for (auto& item : ready) {
        for (const auto& command : item.commands) command();
        if (item.fence != VK_NULL_HANDLE) driver.signaled.insert(item.fence);
    }
}

inline void Report(std::uint32_t* header, std::uint32_t home, const ShaderRecompiler::DeviceImageTableAbi::Key& key, std::uint32_t pc) {
    namespace Table = ShaderRecompiler::DeviceImageTableAbi;
    const auto address = [&](std::uint32_t low) { return reinterpret_cast<std::uint32_t*>(static_cast<std::uint64_t>(header[low]) | (static_cast<std::uint64_t>(header[low + 1u]) << 32u)); };
    if (const auto slots = header[Table::HeaderSeenSlots]; slots != 0u) {
        auto* seen = address(Table::HeaderSeenLow);
        const auto tag = Table::SeenTag(key);
        for (std::uint32_t step = 0; step < Table::SeenProbeSteps; ++step) {
            auto& word = seen[(home + step) & (slots - 1u)];
            if (word == tag) return;
            if (word != 0u) continue;
            word = tag;
            break;
        }
    }
    auto* ring = address(Table::HeaderRingLow);
    const auto at = ring[Table::RingCountWord]++;
    if (at >= header[Table::HeaderRingCapacity]) return;
    auto* record = ring + Table::RingRecordsWord + static_cast<std::size_t>(at) * Table::RecordWords;
    std::copy(key.begin(), key.end(), record);
    record[Table::RecordPcWord] = pc;
}

inline const std::uint32_t* Lookup(std::uint32_t* header, const Push& push, const ShaderRecompiler::DeviceImageTableAbi::Key& key, const ShaderRecompiler::DeviceImageTableAbi::Key& reported) {
    namespace Table = ShaderRecompiler::DeviceImageTableAbi;
    const auto* table = reinterpret_cast<const std::uint32_t*>(static_cast<std::uint64_t>(header[Table::HeaderTableLow]) | (static_cast<std::uint64_t>(header[Table::HeaderTableHigh]) << 32u));
    const auto hash = Table::Hash(key);
    for (std::uint32_t step = 0; step < Table::ProbeSteps; ++step) {
        const auto* bucket = table + static_cast<std::size_t>((hash + step) & header[Table::HeaderMask]) * Table::BucketWords;
        if (bucket[Table::StateWord] != Table::LiveState) break;
        if (std::equal(key.begin(), key.end(), bucket)) return bucket;
    }
    Report(header, push.mode == PairMode ? hash ^ Table::SeenTag(reported) : hash, reported, push.pc);
    return nullptr;
}

inline void Dispatch(VkDescriptorSet heap, const Push& push, std::uint32_t groups) {
    namespace Abi = ShaderRecompiler::BindlessImageAbi;
    namespace Table = ShaderRecompiler::DeviceImageTableAbi;
    auto& driver = State();
    auto* header = reinterpret_cast<std::uint32_t*>(push.header);
    const auto* order = reinterpret_cast<const std::uint32_t*>(push.indices);
    const auto* descriptors = reinterpret_cast<const std::uint32_t*>(push.descriptors);
    const auto* samplers = reinterpret_cast<const std::uint32_t*>(push.samplers);
    auto* results = reinterpret_cast<std::uint32_t*>(push.results);
    const auto& slots = driver.descriptors[{heap, Abi::SampledImageBinding}];
    const auto interfaceId = static_cast<std::uint64_t>(push.interfaceLow) | (static_cast<std::uint64_t>(push.interfaceHigh) << 32u);
    for (std::uint32_t id = 0; id < groups * 64u; ++id) {
        const auto record = order[(id * 7u) & push.listMask];
        std::array<std::uint32_t, Table::DescriptorWords> words{};
        std::copy_n(descriptors + static_cast<std::size_t>(record) * Table::DescriptorWords, Table::DescriptorWords, words.begin());
        const bool pair = push.mode == PairMode;
        const auto key = pair ? Abi::MakeImageKey(words, {interfaceId, Abi::TableSamplerClass, {}}) : Abi::MakeKey(words, interfaceId, 0u);
        auto reported = key;
        if (pair) std::copy_n(samplers + static_cast<std::size_t>(record) * Table::SamplerWords, Table::SamplerWords, reported.begin() + Table::SamplerWord);
        results[id] = 0u;
        const auto* found = Lookup(header, push, key, reported);
        if (found == nullptr || (pair && found[Table::FaultWord] != 0u)) continue;
        auto mode = found[Table::ModeWord];
        if (pair && (found[Table::SamplerSlotWord] & Abi::SamplerVariant::NoSampler) == 0u) {
            std::array<std::uint32_t, Table::SamplerWords> sampler{};
            std::copy_n(reported.begin() + Table::SamplerWord, Table::SamplerWords, sampler.begin());
            const auto half = Abi::MakeSamplerKey(found[Table::SamplerSlotWord], sampler);
            const auto* paired = Lookup(header, push, half, half);
            if (paired == nullptr || paired[Table::FaultWord] != 0u) continue;
            mode += (paired[Table::SamplerSlotWord] & Abi::SlotMask) << 16u;
        }
        results[id] = mode;
        const auto slot = found[Table::SlotWord] & Abi::SlotMask;
        if (slot == Abi::NullSlot) continue;
        const auto written = slots.find(slot);
        const auto view = written == slots.end() ? driver.views.end() : driver.views.find(written->second);
        if (view == driver.views.end() || !driver.images.contains(view->second)) {
            ++driver.staleSlots;
            continue;
        }
        const auto& image = driver.images.at(view->second);
        results[id] += image.texels.at(static_cast<std::size_t>((record >> 6u) & 63u) * image.width + (record & 63u));
    }
}

inline VKAPI_ATTR VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo*, const VkAllocationCallbacks*, VkInstance* instance) {
    *instance = Handle<VkInstance>();
    return VK_SUCCESS;
}

inline VKAPI_ATTR void VKAPI_CALL DestroyInstance(VkInstance, const VkAllocationCallbacks*) {}

inline VKAPI_ATTR VkResult VKAPI_CALL EnumeratePhysicalDevices(VkInstance, std::uint32_t* count, VkPhysicalDevice* devices) {
    *count = 1u;
    if (devices != nullptr) devices[0] = reinterpret_cast<VkPhysicalDevice>(static_cast<std::uintptr_t>(1u));
    return VK_SUCCESS;
}

inline VKAPI_ATTR void VKAPI_CALL PhysicalProperties(VkPhysicalDevice, VkPhysicalDeviceProperties* properties) {
    *properties = {};
    properties->apiVersion = VK_API_VERSION_1_2;
    properties->deviceType = VK_PHYSICAL_DEVICE_TYPE_CPU;
    std::strcpy(properties->deviceName, "software lookup device");
    auto& limits = properties->limits;
    limits.maxBoundDescriptorSets = 32u;
    limits.maxSamplerAllocationCount = 4096u;
    limits.maxStorageBufferRange = 1u << 30u;
    limits.minStorageBufferOffsetAlignment = 16u;
    limits.nonCoherentAtomSize = 64u;
    limits.maxPushConstantsSize = 256u;
    limits.maxImageArrayLayers = 2048u;
    limits.maxPerStageResources = 1u << 22u;
    limits.maxPerStageDescriptorSamplers = 1u << 20u;
    limits.maxPerStageDescriptorSampledImages = 1u << 20u;
    limits.maxPerStageDescriptorStorageImages = 1u << 20u;
    limits.maxPerStageDescriptorStorageBuffers = 1u << 20u;
    limits.maxDescriptorSetSamplers = 1u << 20u;
    limits.maxDescriptorSetSampledImages = 1u << 20u;
    limits.maxDescriptorSetStorageImages = 1u << 20u;
    limits.maxDescriptorSetStorageBuffers = 1u << 20u;
}

inline VKAPI_ATTR void VKAPI_CALL PhysicalProperties2(VkPhysicalDevice physical, VkPhysicalDeviceProperties2* properties) {
    PhysicalProperties(physical, &properties->properties);
    for (auto* next = static_cast<VkBaseOutStructure*>(properties->pNext); next != nullptr; next = next->pNext) {
        if (next->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES) {
            auto* subgroup = reinterpret_cast<VkPhysicalDeviceSubgroupProperties*>(next);
            subgroup->subgroupSize = 1u;
            subgroup->supportedStages = VK_SHADER_STAGE_ALL;
            subgroup->supportedOperations = VK_SUBGROUP_FEATURE_BASIC_BIT | VK_SUBGROUP_FEATURE_BALLOT_BIT;
        } else if (next->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_PROPERTIES) {
            constexpr auto Many = 1u << 26u;
            auto* indexing = reinterpret_cast<VkPhysicalDeviceDescriptorIndexingProperties*>(next);
            indexing->maxUpdateAfterBindDescriptorsInAllPools = Many * 8u;
            indexing->maxPerStageDescriptorUpdateAfterBindSamplers = Many;
            indexing->maxPerStageDescriptorUpdateAfterBindStorageBuffers = Many;
            indexing->maxPerStageDescriptorUpdateAfterBindSampledImages = Many;
            indexing->maxPerStageDescriptorUpdateAfterBindStorageImages = Many;
            indexing->maxPerStageUpdateAfterBindResources = Many * 4u;
            indexing->maxDescriptorSetUpdateAfterBindSamplers = Many;
            indexing->maxDescriptorSetUpdateAfterBindStorageBuffers = Many;
            indexing->maxDescriptorSetUpdateAfterBindSampledImages = Many;
            indexing->maxDescriptorSetUpdateAfterBindStorageImages = Many;
        }
    }
}

inline VKAPI_ATTR void VKAPI_CALL PhysicalFeatures2(VkPhysicalDevice, VkPhysicalDeviceFeatures2* features) {
    features->features.shaderInt64 = VK_TRUE;
    features->features.shaderInt16 = VK_TRUE;
    features->features.shaderSampledImageArrayDynamicIndexing = VK_TRUE;
    for (auto* next = static_cast<VkBaseOutStructure*>(features->pNext); next != nullptr; next = next->pNext) {
        if (next->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT) {
            reinterpret_cast<VkPhysicalDeviceRobustness2FeaturesEXT*>(next)->nullDescriptor = VK_TRUE;
        } else if (next->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES) {
            auto* core = reinterpret_cast<VkPhysicalDeviceVulkan12Features*>(next);
            core->bufferDeviceAddress = VK_TRUE;
            core->runtimeDescriptorArray = VK_TRUE;
            core->descriptorBindingPartiallyBound = VK_TRUE;
            core->shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
            core->shaderStorageImageArrayNonUniformIndexing = VK_TRUE;
            core->descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
            core->descriptorBindingStorageImageUpdateAfterBind = VK_TRUE;
            core->descriptorBindingUpdateUnusedWhilePending = VK_TRUE;
        }
    }
}

inline VKAPI_ATTR VkResult VKAPI_CALL DeviceExtensions(VkPhysicalDevice, const char*, std::uint32_t* count, VkExtensionProperties* properties) {
    constexpr std::array<const char*, 2> names{VK_EXT_ROBUSTNESS_2_EXTENSION_NAME, VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME};
    *count = static_cast<std::uint32_t>(names.size());
    if (properties == nullptr) return VK_SUCCESS;
    for (std::size_t index = 0; index < names.size(); ++index) {
        properties[index] = {};
        std::strcpy(properties[index].extensionName, names[index]);
    }
    return VK_SUCCESS;
}

inline VKAPI_ATTR void VKAPI_CALL QueueFamilies(VkPhysicalDevice, std::uint32_t* count, VkQueueFamilyProperties* families) {
    *count = 1u;
    if (families != nullptr) families[0] = {VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT, 1u, 64u, {1u, 1u, 1u}};
}

inline VKAPI_ATTR void VKAPI_CALL MemoryProperties(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties* properties) {
    *properties = {};
    properties->memoryHeapCount = 1u;
    properties->memoryHeaps[0] = {VkDeviceSize{1} << 34u, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
    properties->memoryTypeCount = 1u;
    properties->memoryTypes[0] = {VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, 0u};
}

inline VKAPI_ATTR void VKAPI_CALL FormatProperties(VkPhysicalDevice, VkFormat, VkFormatProperties* properties) {
    *properties = {};
}

inline VKAPI_ATTR VkResult VKAPI_CALL ImageFormatProperties(VkPhysicalDevice, VkFormat, VkImageType, VkImageTiling, VkImageUsageFlags, VkImageCreateFlags, VkImageFormatProperties* properties) {
    *properties = {};
    return VK_ERROR_FORMAT_NOT_SUPPORTED;
}

inline VKAPI_ATTR VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice, const VkDeviceCreateInfo*, const VkAllocationCallbacks*, VkDevice* device) {
    *device = Handle<VkDevice>();
    return VK_SUCCESS;
}

inline VKAPI_ATTR void VKAPI_CALL DestroyDevice(VkDevice, const VkAllocationCallbacks*) {}

inline VKAPI_ATTR void VKAPI_CALL DeviceQueue(VkDevice, std::uint32_t, std::uint32_t, VkQueue* queue) {
    *queue = Handle<VkQueue>();
}

inline VKAPI_ATTR VkResult VKAPI_CALL CreateBuffer(VkDevice, const VkBufferCreateInfo* info, const VkAllocationCallbacks*, VkBuffer* buffer) {
    const std::lock_guard lock(State().mutex);
    *buffer = Handle<VkBuffer>();
    State().buffers[*buffer].size = info->size;
    return VK_SUCCESS;
}

inline VKAPI_ATTR void VKAPI_CALL DestroyBuffer(VkDevice, VkBuffer buffer, const VkAllocationCallbacks*) {
    const std::lock_guard lock(State().mutex);
    State().buffers.erase(buffer);
}

inline VKAPI_ATTR void VKAPI_CALL BufferRequirements(VkDevice, VkBuffer buffer, VkMemoryRequirements* requirements) {
    const std::lock_guard lock(State().mutex);
    *requirements = {State().buffers.at(buffer).size, 16u, 1u};
}

inline VKAPI_ATTR VkResult VKAPI_CALL AllocateMemory(VkDevice, const VkMemoryAllocateInfo* info, const VkAllocationCallbacks*, VkDeviceMemory* memory) {
    const std::lock_guard lock(State().mutex);
    *memory = Handle<VkDeviceMemory>();
    State().memories[*memory].resize(static_cast<std::size_t>(info->allocationSize));
    return VK_SUCCESS;
}

inline VKAPI_ATTR void VKAPI_CALL FreeMemory(VkDevice, VkDeviceMemory memory, const VkAllocationCallbacks*) {
    const std::lock_guard lock(State().mutex);
    State().memories.erase(memory);
}

inline VKAPI_ATTR VkResult VKAPI_CALL BindBufferMemory(VkDevice, VkBuffer buffer, VkDeviceMemory memory, VkDeviceSize offset) {
    const std::lock_guard lock(State().mutex);
    State().buffers.at(buffer).memory = memory;
    State().buffers.at(buffer).offset = offset;
    return VK_SUCCESS;
}

inline VKAPI_ATTR VkResult VKAPI_CALL MapMemory(VkDevice, VkDeviceMemory memory, VkDeviceSize offset, VkDeviceSize, VkMemoryMapFlags, void** data) {
    const std::lock_guard lock(State().mutex);
    *data = State().memories.at(memory).data() + offset;
    return VK_SUCCESS;
}

inline VKAPI_ATTR void VKAPI_CALL UnmapMemory(VkDevice, VkDeviceMemory) {}

inline VKAPI_ATTR VkResult VKAPI_CALL SynchronizeMemory(VkDevice, std::uint32_t, const VkMappedMemoryRange*) { return VK_SUCCESS; }

inline VKAPI_ATTR VkDeviceAddress VKAPI_CALL BufferAddress(VkDevice, const VkBufferDeviceAddressInfo* info) {
    const std::lock_guard lock(State().mutex);
    return reinterpret_cast<std::uintptr_t>(Bytes(info->buffer));
}

inline VKAPI_ATTR VkResult VKAPI_CALL CreateImage(VkDevice, const VkImageCreateInfo* info, const VkAllocationCallbacks*, VkImage* image) {
    const std::lock_guard lock(State().mutex);
    *image = Handle<VkImage>();
    State().images[*image] = {info->extent.width, std::vector<std::uint32_t>(static_cast<std::size_t>(info->extent.width) * info->extent.height)};
    return VK_SUCCESS;
}

inline VKAPI_ATTR void VKAPI_CALL DestroyImage(VkDevice, VkImage image, const VkAllocationCallbacks*) {
    const std::lock_guard lock(State().mutex);
    State().images.erase(image);
}

inline VKAPI_ATTR void VKAPI_CALL ImageRequirements(VkDevice, VkImage, VkMemoryRequirements* requirements) { *requirements = {16u, 16u, 1u}; }

inline VKAPI_ATTR VkResult VKAPI_CALL BindImageMemory(VkDevice, VkImage, VkDeviceMemory, VkDeviceSize) { return VK_SUCCESS; }

inline VKAPI_ATTR VkResult VKAPI_CALL CreateImageView(VkDevice, const VkImageViewCreateInfo* info, const VkAllocationCallbacks*, VkImageView* view) {
    const std::lock_guard lock(State().mutex);
    *view = Handle<VkImageView>();
    State().views[*view] = info->image;
    return VK_SUCCESS;
}

inline VKAPI_ATTR void VKAPI_CALL DestroyImageView(VkDevice, VkImageView view, const VkAllocationCallbacks*) {
    const std::lock_guard lock(State().mutex);
    State().views.erase(view);
}

template<typename TInfo, typename THandle>
VKAPI_ATTR VkResult VKAPI_CALL Create(VkDevice, const TInfo*, const VkAllocationCallbacks*, THandle* handle) {
    const std::lock_guard lock(State().mutex);
    *handle = Handle<THandle>();
    return VK_SUCCESS;
}

template<typename THandle>
VKAPI_ATTR void VKAPI_CALL Destroy(VkDevice, THandle, const VkAllocationCallbacks*) {}

inline VKAPI_ATTR VkResult VKAPI_CALL CreatePipelines(VkDevice, VkPipelineCache, std::uint32_t count, const VkComputePipelineCreateInfo*, const VkAllocationCallbacks*, VkPipeline* pipelines) {
    const std::lock_guard lock(State().mutex);
    for (std::uint32_t index = 0; index < count; ++index) pipelines[index] = Handle<VkPipeline>();
    return VK_SUCCESS;
}

inline VKAPI_ATTR VkResult VKAPI_CALL AllocateSets(VkDevice, const VkDescriptorSetAllocateInfo* info, VkDescriptorSet* sets) {
    const std::lock_guard lock(State().mutex);
    for (std::uint32_t index = 0; index < info->descriptorSetCount; ++index) sets[index] = Handle<VkDescriptorSet>();
    return VK_SUCCESS;
}

inline VKAPI_ATTR void VKAPI_CALL UpdateSets(VkDevice, std::uint32_t count, const VkWriteDescriptorSet* writes, std::uint32_t, const VkCopyDescriptorSet*) {
    const std::lock_guard lock(State().mutex);
    for (std::uint32_t index = 0; index < count; ++index) {
        const auto& write = writes[index];
        if (write.descriptorType != VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE) continue;
        auto& slots = State().descriptors[{write.dstSet, write.dstBinding}];
        for (std::uint32_t element = 0; element < write.descriptorCount; ++element) slots[write.dstArrayElement + element] = write.pImageInfo[element].imageView;
    }
}

inline VKAPI_ATTR VkResult VKAPI_CALL AllocateCommands(VkDevice, const VkCommandBufferAllocateInfo* info, VkCommandBuffer* commands) {
    const std::lock_guard lock(State().mutex);
    for (std::uint32_t index = 0; index < info->commandBufferCount; ++index) commands[index] = Handle<VkCommandBuffer>();
    return VK_SUCCESS;
}

inline VKAPI_ATTR void VKAPI_CALL FreeCommands(VkDevice, VkCommandPool, std::uint32_t count, const VkCommandBuffer* commands) {
    const std::lock_guard lock(State().mutex);
    for (std::uint32_t index = 0; index < count; ++index) State().recording.erase(commands[index]);
}

inline VKAPI_ATTR VkResult VKAPI_CALL BeginCommands(VkCommandBuffer commands, const VkCommandBufferBeginInfo*) {
    const std::lock_guard lock(State().mutex);
    State().recording[commands].clear();
    return VK_SUCCESS;
}

inline VKAPI_ATTR VkResult VKAPI_CALL EndCommands(VkCommandBuffer) { return VK_SUCCESS; }

inline VKAPI_ATTR VkResult VKAPI_CALL CreateFence(VkDevice, const VkFenceCreateInfo* info, const VkAllocationCallbacks*, VkFence* fence) {
    const std::lock_guard lock(State().mutex);
    *fence = Handle<VkFence>();
    if ((info->flags & VK_FENCE_CREATE_SIGNALED_BIT) != 0) State().signaled.insert(*fence);
    return VK_SUCCESS;
}

inline VKAPI_ATTR VkResult VKAPI_CALL ResetFences(VkDevice, std::uint32_t count, const VkFence* fences) {
    const std::lock_guard lock(State().mutex);
    for (std::uint32_t index = 0; index < count; ++index) State().signaled.erase(fences[index]);
    return VK_SUCCESS;
}

inline VKAPI_ATTR VkResult VKAPI_CALL FenceStatus(VkDevice, VkFence fence) {
    const std::lock_guard lock(State().mutex);
    return State().signaled.contains(fence) ? VK_SUCCESS : VK_NOT_READY;
}

inline VKAPI_ATTR VkResult VKAPI_CALL WaitFences(VkDevice, std::uint32_t count, const VkFence* fences, VkBool32, std::uint64_t) {
    const std::lock_guard lock(State().mutex);
    for (std::uint32_t index = 0; index < count; ++index) {
        Execute(fences[index]);
        if (!State().signaled.contains(fences[index])) return VK_TIMEOUT;
    }
    return VK_SUCCESS;
}

inline VKAPI_ATTR VkResult VKAPI_CALL Submit(VkQueue, std::uint32_t count, const VkSubmitInfo* submits, VkFence fence) {
    const std::lock_guard lock(State().mutex);
    Submission submission;
    submission.fence = fence;
    for (std::uint32_t index = 0; index < count; ++index) {
        for (std::uint32_t command = 0; command < submits[index].commandBufferCount; ++command) {
            const auto& recorded = State().recording[submits[index].pCommandBuffers[command]];
            submission.commands.insert(submission.commands.end(), recorded.begin(), recorded.end());
        }
    }
    State().pending.push_back(std::move(submission));
    return VK_SUCCESS;
}

template<typename THandle>
VKAPI_ATTR VkResult VKAPI_CALL WaitIdle(THandle) {
    const std::lock_guard lock(State().mutex);
    Execute(VK_NULL_HANDLE);
    return VK_SUCCESS;
}

inline void Record(VkCommandBuffer commands, std::function<void()> command) {
    State().recording[commands].push_back(std::move(command));
}

inline VKAPI_ATTR void VKAPI_CALL CopyBuffer(VkCommandBuffer commands, VkBuffer source, VkBuffer destination, std::uint32_t count, const VkBufferCopy* regions) {
    const std::lock_guard lock(State().mutex);
    Record(commands, [source, destination, copies = std::vector<VkBufferCopy>(regions, regions + count)] {
        for (const auto& copy : copies) std::memcpy(Bytes(destination) + copy.dstOffset, Bytes(source) + copy.srcOffset, static_cast<std::size_t>(copy.size));
    });
}

inline VKAPI_ATTR void VKAPI_CALL CopyBufferToImage(VkCommandBuffer commands, VkBuffer source, VkImage image, VkImageLayout, std::uint32_t count, const VkBufferImageCopy* regions) {
    const std::lock_guard lock(State().mutex);
    Record(commands, [source, image, copies = std::vector<VkBufferImageCopy>(regions, regions + count)] {
        auto& texels = State().images.at(image).texels;
        for (const auto& copy : copies) std::memcpy(texels.data(), Bytes(source) + copy.bufferOffset, texels.size() * sizeof(std::uint32_t));
    });
}

inline VKAPI_ATTR void VKAPI_CALL UpdateBuffer(VkCommandBuffer commands, VkBuffer destination, VkDeviceSize offset, VkDeviceSize size, const void* data) {
    const std::lock_guard lock(State().mutex);
    const auto* bytes = static_cast<const std::byte*>(data);
    Record(commands, [destination, offset, copy = std::vector<std::byte>(bytes, bytes + size)] { std::memcpy(Bytes(destination) + offset, copy.data(), copy.size()); });
}

inline VKAPI_ATTR void VKAPI_CALL FillBuffer(VkCommandBuffer commands, VkBuffer destination, VkDeviceSize offset, VkDeviceSize size, std::uint32_t value) {
    const std::lock_guard lock(State().mutex);
    Record(commands, [destination, offset, size, value] {
        const auto bytes = size == VK_WHOLE_SIZE ? State().buffers.at(destination).size - offset : size;
        std::fill_n(reinterpret_cast<std::uint32_t*>(Bytes(destination) + offset), static_cast<std::size_t>(bytes / sizeof(std::uint32_t)), value);
    });
}

inline VKAPI_ATTR void VKAPI_CALL PipelineBarrier(VkCommandBuffer, VkPipelineStageFlags, VkPipelineStageFlags, VkDependencyFlags, std::uint32_t, const VkMemoryBarrier*, std::uint32_t, const VkBufferMemoryBarrier*, std::uint32_t, const VkImageMemoryBarrier*) {}

inline VKAPI_ATTR void VKAPI_CALL BindPipeline(VkCommandBuffer, VkPipelineBindPoint, VkPipeline) {}

inline VKAPI_ATTR void VKAPI_CALL BindSets(VkCommandBuffer commands, VkPipelineBindPoint, VkPipelineLayout, std::uint32_t first, std::uint32_t count, const VkDescriptorSet* sets, std::uint32_t, const std::uint32_t*) {
    constexpr auto Heap = ShaderRecompiler::BindlessImageAbi::HeapDescriptorSet;
    const std::lock_guard lock(State().mutex);
    if (first <= Heap && Heap < first + count) State().heapSets[commands] = sets[Heap - first];
}

inline VKAPI_ATTR void VKAPI_CALL PushConstants(VkCommandBuffer commands, VkPipelineLayout, VkShaderStageFlags, std::uint32_t offset, std::uint32_t size, const void* values) {
    if (offset != 0u || size != sizeof(Push)) throw std::logic_error("the software lookup device only knows the lookup shader's push constants");
    const std::lock_guard lock(State().mutex);
    std::memcpy(&State().pushed[commands], values, size);
}

inline VKAPI_ATTR void VKAPI_CALL RecordDispatch(VkCommandBuffer commands, std::uint32_t groups, std::uint32_t, std::uint32_t) {
    const std::lock_guard lock(State().mutex);
    Record(commands, [heap = State().heapSets.at(commands), push = State().pushed.at(commands), groups] { Dispatch(heap, push, groups); });
}

inline VKAPI_ATTR void VKAPI_CALL BeginQuery(VkCommandBuffer, VkQueryPool, std::uint32_t, VkQueryControlFlags) {}

inline VKAPI_ATTR void VKAPI_CALL EndQuery(VkCommandBuffer, VkQueryPool, std::uint32_t) {}

inline VKAPI_ATTR void VKAPI_CALL ResetQueries(VkCommandBuffer, VkQueryPool, std::uint32_t, std::uint32_t) {}

inline VKAPI_ATTR void VKAPI_CALL CopyQueries(VkCommandBuffer, VkQueryPool, std::uint32_t, std::uint32_t, VkBuffer, VkDeviceSize, VkDeviceSize, VkQueryResultFlags) {}

inline VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL DeviceProc(VkDevice, const char* name) {
    const auto entry = [](auto function) { return reinterpret_cast<PFN_vkVoidFunction>(function); };
    static const std::map<std::string_view, PFN_vkVoidFunction> functions{
        {"vkDestroyDevice", entry(DestroyDevice)},
        {"vkGetDeviceQueue", entry(DeviceQueue)},
        {"vkCreateBuffer", entry(CreateBuffer)},
        {"vkDestroyBuffer", entry(DestroyBuffer)},
        {"vkGetBufferMemoryRequirements", entry(BufferRequirements)},
        {"vkAllocateMemory", entry(AllocateMemory)},
        {"vkFreeMemory", entry(FreeMemory)},
        {"vkBindBufferMemory", entry(BindBufferMemory)},
        {"vkMapMemory", entry(MapMemory)},
        {"vkUnmapMemory", entry(UnmapMemory)},
        {"vkInvalidateMappedMemoryRanges", entry(SynchronizeMemory)},
        {"vkFlushMappedMemoryRanges", entry(SynchronizeMemory)},
        {"vkGetBufferDeviceAddress", entry(BufferAddress)},
        {"vkGetBufferDeviceAddressKHR", entry(BufferAddress)},
        {"vkCreateImage", entry(CreateImage)},
        {"vkDestroyImage", entry(DestroyImage)},
        {"vkGetImageMemoryRequirements", entry(ImageRequirements)},
        {"vkBindImageMemory", entry(BindImageMemory)},
        {"vkCreateImageView", entry(CreateImageView)},
        {"vkDestroyImageView", entry(DestroyImageView)},
        {"vkCreateSampler", entry(Create<VkSamplerCreateInfo, VkSampler>)},
        {"vkDestroySampler", entry(Destroy<VkSampler>)},
        {"vkCreateDescriptorSetLayout", entry(Create<VkDescriptorSetLayoutCreateInfo, VkDescriptorSetLayout>)},
        {"vkDestroyDescriptorSetLayout", entry(Destroy<VkDescriptorSetLayout>)},
        {"vkCreateDescriptorPool", entry(Create<VkDescriptorPoolCreateInfo, VkDescriptorPool>)},
        {"vkDestroyDescriptorPool", entry(Destroy<VkDescriptorPool>)},
        {"vkAllocateDescriptorSets", entry(AllocateSets)},
        {"vkUpdateDescriptorSets", entry(UpdateSets)},
        {"vkCreatePipelineLayout", entry(Create<VkPipelineLayoutCreateInfo, VkPipelineLayout>)},
        {"vkDestroyPipelineLayout", entry(Destroy<VkPipelineLayout>)},
        {"vkCreateShaderModule", entry(Create<VkShaderModuleCreateInfo, VkShaderModule>)},
        {"vkDestroyShaderModule", entry(Destroy<VkShaderModule>)},
        {"vkCreateComputePipelines", entry(CreatePipelines)},
        {"vkDestroyPipeline", entry(Destroy<VkPipeline>)},
        {"vkCreateCommandPool", entry(Create<VkCommandPoolCreateInfo, VkCommandPool>)},
        {"vkDestroyCommandPool", entry(Destroy<VkCommandPool>)},
        {"vkAllocateCommandBuffers", entry(AllocateCommands)},
        {"vkFreeCommandBuffers", entry(FreeCommands)},
        {"vkBeginCommandBuffer", entry(BeginCommands)},
        {"vkEndCommandBuffer", entry(EndCommands)},
        {"vkCreateFence", entry(CreateFence)},
        {"vkDestroyFence", entry(Destroy<VkFence>)},
        {"vkResetFences", entry(ResetFences)},
        {"vkGetFenceStatus", entry(FenceStatus)},
        {"vkWaitForFences", entry(WaitFences)},
        {"vkQueueSubmit", entry(Submit)},
        {"vkQueueWaitIdle", entry(WaitIdle<VkQueue>)},
        {"vkDeviceWaitIdle", entry(WaitIdle<VkDevice>)},
        {"vkCmdCopyBuffer", entry(CopyBuffer)},
        {"vkCmdCopyBufferToImage", entry(CopyBufferToImage)},
        {"vkCmdUpdateBuffer", entry(UpdateBuffer)},
        {"vkCmdFillBuffer", entry(FillBuffer)},
        {"vkCmdPipelineBarrier", entry(PipelineBarrier)},
        {"vkCmdBindPipeline", entry(BindPipeline)},
        {"vkCmdBindDescriptorSets", entry(BindSets)},
        {"vkCmdPushConstants", entry(PushConstants)},
        {"vkCmdDispatch", entry(RecordDispatch)},
        {"vkCreateQueryPool", entry(Create<VkQueryPoolCreateInfo, VkQueryPool>)},
        {"vkDestroyQueryPool", entry(Destroy<VkQueryPool>)},
        {"vkCmdBeginQuery", entry(BeginQuery)},
        {"vkCmdEndQuery", entry(EndQuery)},
        {"vkCmdResetQueryPool", entry(ResetQueries)},
        {"vkCmdCopyQueryPoolResults", entry(CopyQueries)},
    };
    const auto found = functions.find(name);
    return found == functions.end() ? nullptr : found->second;
}

inline VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL InstanceProc(VkInstance, const char* name) {
    const auto entry = [](auto function) { return reinterpret_cast<PFN_vkVoidFunction>(function); };
    static const std::map<std::string_view, PFN_vkVoidFunction> functions{
        {"vkCreateInstance", entry(CreateInstance)},
        {"vkDestroyInstance", entry(DestroyInstance)},
        {"vkEnumeratePhysicalDevices", entry(EnumeratePhysicalDevices)},
        {"vkGetPhysicalDeviceProperties", entry(PhysicalProperties)},
        {"vkGetPhysicalDeviceProperties2", entry(PhysicalProperties2)},
        {"vkGetPhysicalDeviceFeatures2", entry(PhysicalFeatures2)},
        {"vkEnumerateDeviceExtensionProperties", entry(DeviceExtensions)},
        {"vkGetPhysicalDeviceQueueFamilyProperties", entry(QueueFamilies)},
        {"vkGetPhysicalDeviceMemoryProperties", entry(MemoryProperties)},
        {"vkGetPhysicalDeviceFormatProperties", entry(FormatProperties)},
        {"vkGetPhysicalDeviceImageFormatProperties", entry(ImageFormatProperties)},
        {"vkCreateDevice", entry(CreateDevice)},
        {"vkGetDeviceProcAddr", entry(DeviceProc)},
    };
    const auto found = functions.find(name);
    return found == functions.end() ? DeviceProc(VK_NULL_HANDLE, name) : found->second;
}

}

#endif
