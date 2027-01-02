#include "GraphicsTests.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BufferPool.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ImageMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>
#ifdef APS5_AGC_ALLOCATION_COUNT
#include "AllocationCounter.hpp"
#endif
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

using namespace AgcDriver::Graphics;

constexpr std::uint32_t FormatR8Unorm = 1;
constexpr std::uint32_t FormatR8Uint = 5;
constexpr std::uint32_t FormatR16Unorm = 7;
constexpr std::uint32_t FormatR16Uint = 11;
constexpr std::uint32_t FormatR32Uint = 20;
constexpr std::uint32_t FormatR32Float = 22;
constexpr std::uint32_t FormatR11G11B10Float = 36;
constexpr std::uint32_t FormatR8G8B8A8Unorm = 56;
constexpr std::uint32_t TileStandard64KB = 0x9;
constexpr std::uint32_t TileDepth64KB = 0x18;
constexpr std::uint32_t TileRenderTarget64KB = 0x1b;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Type2DArray = 13;

#ifdef __GLIBC__
thread_local bool countingAllocations = false;
thread_local std::size_t countedAllocations = 0;
#endif

std::uintptr_t nextHandle = 0x1000;

template<typename THandle>
THandle newHandle() {
    return reinterpret_cast<THandle>(nextHandle += 0x10);
}

VkFormat lastImageFormat = VK_FORMAT_UNDEFINED;
std::vector<VkImage> createdImages;
std::vector<std::tuple<VkImage, VkImage, VkImageAspectFlags>> imageCopies;
VkImage lastImage = VK_NULL_HANDLE;
std::vector<VkImage> clearedImages;
VkClearDepthStencilValue lastClearValue{};
VkImageUsageFlags lastImageUsage = 0;
std::uint32_t imagesDestroyed = 0;
std::uint32_t dispatches = 0;
std::uint32_t shaderModulesCreated = 0;
std::uint32_t shaderModulesDestroyed = 0;
std::uint32_t pipelinesBound = 0;
std::uint32_t descriptorSetsBound = 0;
std::uint32_t pushConstantsRecorded = 0;
bool failNextComputePipeline = false;
bool failNextCommandBegin = false;
bool failDepthConvertValidation = false;
bool failNextImageCreation = false;
std::array<std::uint8_t, 1u << 20u> mappedMemory{};
std::vector<std::pair<VkImage, VkImageAspectFlags>> imageReads;
std::vector<std::pair<VkImage, VkImageAspectFlags>> imageWrites;
std::vector<VkImage> destroyedImages;
std::vector<VkBuffer> stagedBuffers;

VKAPI_ATTR VkResult VKAPI_CALL createImage(VkDevice, const VkImageCreateInfo* info, const VkAllocationCallbacks*, VkImage* image) {
    if (failNextImageCreation) {
        failNextImageCreation = false;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    lastImageFormat = info->format;
    lastImageUsage = info->usage;
    *image = newHandle<VkImage>();
    createdImages.push_back(*image);
    lastImage = *image;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL imageMemoryRequirements(VkDevice, VkImage, VkMemoryRequirements* requirements) {
    *requirements = {65536, 65536, 1};
}

VKAPI_ATTR void VKAPI_CALL imageMemoryRequirements2(VkDevice, const VkImageMemoryRequirementsInfo2*, VkMemoryRequirements2* requirements) {
    requirements->memoryRequirements = {65536, 65536, 1};
}

VKAPI_ATTR VkResult VKAPI_CALL allocateMemory(VkDevice, const VkMemoryAllocateInfo*, const VkAllocationCallbacks*, VkDeviceMemory* memory) {
    *memory = newHandle<VkDeviceMemory>();
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL bindImageMemory(VkDevice, VkImage, VkDeviceMemory, VkDeviceSize) {
    return VK_SUCCESS;
}

std::map<VkImageView, VkImage> viewedImages;

VKAPI_ATTR VkResult VKAPI_CALL createImageView(VkDevice, const VkImageViewCreateInfo* info, const VkAllocationCallbacks*, VkImageView* view) {
    *view = newHandle<VkImageView>();
    viewedImages[*view] = info->image;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL allocateCommandBuffers(VkDevice, const VkCommandBufferAllocateInfo*, VkCommandBuffer* commands) {
    *commands = newHandle<VkCommandBuffer>();
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL createFence(VkDevice, const VkFenceCreateInfo*, const VkAllocationCallbacks*, VkFence* fence) {
    *fence = newHandle<VkFence>();
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL beginCommandBuffer(VkCommandBuffer, const VkCommandBufferBeginInfo*) {
    if (std::exchange(failNextCommandBegin, false)) return VK_ERROR_OUT_OF_HOST_MEMORY;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL endCommandBuffer(VkCommandBuffer) {
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL queueSubmit(VkQueue, std::uint32_t, const VkSubmitInfo*, VkFence) {
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL waitForFences(VkDevice, std::uint32_t, const VkFence*, VkBool32, std::uint64_t) {
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL getFenceStatus(VkDevice, VkFence) {
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL resetFences(VkDevice, std::uint32_t, const VkFence*) {
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL deviceWaitIdle(VkDevice) {
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL cmdUpdateBuffer(VkCommandBuffer, VkBuffer, VkDeviceSize, VkDeviceSize, const void*) {}
VKAPI_ATTR void VKAPI_CALL cmdFillBuffer(VkCommandBuffer, VkBuffer, VkDeviceSize, VkDeviceSize, std::uint32_t) {}
VKAPI_ATTR void VKAPI_CALL cmdCopyBuffer(VkCommandBuffer, VkBuffer, VkBuffer, std::uint32_t, const VkBufferCopy*) {}
VKAPI_ATTR void VKAPI_CALL cmdBeginQuery(VkCommandBuffer, VkQueryPool, std::uint32_t, VkQueryControlFlags) {}
VKAPI_ATTR void VKAPI_CALL cmdEndQuery(VkCommandBuffer, VkQueryPool, std::uint32_t) {}
VKAPI_ATTR void VKAPI_CALL cmdResetQueryPool(VkCommandBuffer, VkQueryPool, std::uint32_t, std::uint32_t) {}
VKAPI_ATTR void VKAPI_CALL cmdCopyQueryPoolResults(VkCommandBuffer, VkQueryPool, std::uint32_t, std::uint32_t, VkBuffer, VkDeviceSize, VkDeviceSize, VkQueryResultFlags) {}
VKAPI_ATTR VkResult VKAPI_CALL createQueryPool(VkDevice, const VkQueryPoolCreateInfo*, const VkAllocationCallbacks*, VkQueryPool* pool) {
    *pool = newHandle<VkQueryPool>();
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL destroyQueryPool(VkDevice, VkQueryPool, const VkAllocationCallbacks*) {}

VKAPI_ATTR VkResult VKAPI_CALL getQueryPoolResults(VkDevice, VkQueryPool, std::uint32_t, std::uint32_t, std::size_t size, void* data, VkDeviceSize, VkQueryResultFlags) {
    std::memset(data, 0, size);
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL cmdWriteTimestamp(VkCommandBuffer, VkPipelineStageFlagBits, VkQueryPool, std::uint32_t) {}
VKAPI_ATTR void VKAPI_CALL freeCommandBuffers(VkDevice, VkCommandPool, std::uint32_t, const VkCommandBuffer*) {}
VKAPI_ATTR void VKAPI_CALL destroyFence(VkDevice, VkFence, const VkAllocationCallbacks*) {}
VKAPI_ATTR void VKAPI_CALL destroyImageView(VkDevice, VkImageView, const VkAllocationCallbacks*) {}
VKAPI_ATTR void VKAPI_CALL destroyImage(VkDevice, VkImage image, const VkAllocationCallbacks*) {
    ++imagesDestroyed;
    destroyedImages.push_back(image);
}
VKAPI_ATTR void VKAPI_CALL freeMemory(VkDevice, VkDeviceMemory, const VkAllocationCallbacks*) {}
VKAPI_ATTR void VKAPI_CALL cmdPipelineBarrier(VkCommandBuffer, VkPipelineStageFlags, VkPipelineStageFlags, VkDependencyFlags, std::uint32_t, const VkMemoryBarrier*, std::uint32_t, const VkBufferMemoryBarrier*, std::uint32_t, const VkImageMemoryBarrier*) {}
VKAPI_ATTR void VKAPI_CALL cmdClearDepthStencilImage(VkCommandBuffer, VkImage image, VkImageLayout, const VkClearDepthStencilValue* value, std::uint32_t, const VkImageSubresourceRange*) {
    clearedImages.push_back(image);
    lastClearValue = *value;
}
VKAPI_ATTR void VKAPI_CALL cmdCopyImage(VkCommandBuffer, VkImage source, VkImageLayout, VkImage destination, VkImageLayout, std::uint32_t count, const VkImageCopy* regions) {
    for (std::uint32_t i = 0; i < count; ++i) imageCopies.emplace_back(source, destination, regions[i].dstSubresource.aspectMask);
}

VKAPI_ATTR void VKAPI_CALL cmdCopyImageToBuffer(VkCommandBuffer, VkImage source, VkImageLayout, VkBuffer destination, std::uint32_t count, const VkBufferImageCopy* regions) {
    stagedBuffers.push_back(destination);
    for (std::uint32_t i = 0; i < count; ++i) imageReads.emplace_back(source, regions[i].imageSubresource.aspectMask);
}

VKAPI_ATTR void VKAPI_CALL cmdCopyBufferToImage(VkCommandBuffer, VkBuffer, VkImage destination, VkImageLayout, std::uint32_t count, const VkBufferImageCopy* regions) {
    for (std::uint32_t i = 0; i < count; ++i) imageWrites.emplace_back(destination, regions[i].imageSubresource.aspectMask);
}

VKAPI_ATTR VkResult VKAPI_CALL createBuffer(VkDevice, const VkBufferCreateInfo*, const VkAllocationCallbacks*, VkBuffer* buffer) {
    *buffer = newHandle<VkBuffer>();
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL bufferMemoryRequirements(VkDevice, VkBuffer, VkMemoryRequirements* requirements) {
    *requirements = {65536, 256, 1};
}

VKAPI_ATTR VkResult VKAPI_CALL bindBufferMemory(VkDevice, VkBuffer, VkDeviceMemory, VkDeviceSize) {
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL destroyBuffer(VkDevice, VkBuffer, const VkAllocationCallbacks*) {}
VKAPI_ATTR VkResult VKAPI_CALL mapMemory(VkDevice, VkDeviceMemory, VkDeviceSize, VkDeviceSize, VkMemoryMapFlags, void** data) {
    *data = mappedMemory.data();
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL invalidateMappedMemoryRanges(VkDevice, std::uint32_t, const VkMappedMemoryRange*) { return VK_SUCCESS; }
VKAPI_ATTR VkResult VKAPI_CALL flushMappedMemoryRanges(VkDevice, std::uint32_t, const VkMappedMemoryRange*) { return VK_SUCCESS; }
VKAPI_ATTR void VKAPI_CALL unmapMemory(VkDevice, VkDeviceMemory) {}
VKAPI_ATTR VkResult VKAPI_CALL createDescriptorSetLayout(VkDevice, const VkDescriptorSetLayoutCreateInfo*, const VkAllocationCallbacks*, VkDescriptorSetLayout* layout) {
    *layout = newHandle<VkDescriptorSetLayout>();
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL createPipelineLayout(VkDevice, const VkPipelineLayoutCreateInfo*, const VkAllocationCallbacks*, VkPipelineLayout* layout) {
    *layout = newHandle<VkPipelineLayout>();
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL createShaderModule(VkDevice, const VkShaderModuleCreateInfo*, const VkAllocationCallbacks*, VkShaderModule* module) {
    ++shaderModulesCreated;
    *module = newHandle<VkShaderModule>();
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL createComputePipelines(VkDevice, VkPipelineCache, std::uint32_t, const VkComputePipelineCreateInfo*, const VkAllocationCallbacks*, VkPipeline* pipeline) {
    if (failNextComputePipeline) {
        failNextComputePipeline = false;
        *pipeline = VK_NULL_HANDLE;
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    *pipeline = newHandle<VkPipeline>();
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL destroyPipeline(VkDevice, VkPipeline, const VkAllocationCallbacks*) {}
VKAPI_ATTR VkResult VKAPI_CALL createDescriptorPool(VkDevice, const VkDescriptorPoolCreateInfo*, const VkAllocationCallbacks*, VkDescriptorPool* pool) {
    *pool = newHandle<VkDescriptorPool>();
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL resetDescriptorPool(VkDevice, VkDescriptorPool, VkDescriptorPoolResetFlags) {
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL destroyDescriptorPool(VkDevice, VkDescriptorPool, const VkAllocationCallbacks*) {}
VKAPI_ATTR VkResult VKAPI_CALL allocateDescriptorSets(VkDevice, const VkDescriptorSetAllocateInfo*, VkDescriptorSet* set) {
    *set = newHandle<VkDescriptorSet>();
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL updateDescriptorSets(VkDevice, std::uint32_t, const VkWriteDescriptorSet*, std::uint32_t, const VkCopyDescriptorSet*) {}
VKAPI_ATTR void VKAPI_CALL cmdBindPipeline(VkCommandBuffer, VkPipelineBindPoint, VkPipeline) { ++pipelinesBound; }
VKAPI_ATTR void VKAPI_CALL cmdBindDescriptorSets(VkCommandBuffer, VkPipelineBindPoint, VkPipelineLayout, std::uint32_t, std::uint32_t, const VkDescriptorSet*, std::uint32_t, const std::uint32_t*) { ++descriptorSetsBound; }
VKAPI_ATTR void VKAPI_CALL cmdPushConstants(VkCommandBuffer, VkPipelineLayout, VkShaderStageFlags, std::uint32_t, std::uint32_t, const void*) { ++pushConstantsRecorded; }
VKAPI_ATTR void VKAPI_CALL cmdDispatch(VkCommandBuffer, std::uint32_t, std::uint32_t, std::uint32_t) {
    ++dispatches;
    if (failDepthConvertValidation) {
        const std::uint32_t fault = 1u;
        std::memcpy(mappedMemory.data(), &fault, sizeof(fault));
    }
}
VKAPI_ATTR void VKAPI_CALL destroyDescriptorSetLayout(VkDevice, VkDescriptorSetLayout, const VkAllocationCallbacks*) {}
VKAPI_ATTR void VKAPI_CALL destroyPipelineLayout(VkDevice, VkPipelineLayout, const VkAllocationCallbacks*) {}
VKAPI_ATTR void VKAPI_CALL destroyShaderModule(VkDevice, VkShaderModule, const VkAllocationCallbacks*) { ++shaderModulesDestroyed; }

VKAPI_ATTR void VKAPI_CALL formatProperties(VkPhysicalDevice, VkFormat, VkFormatProperties* properties) {
    *properties = {};
    properties->optimalTilingFeatures = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
}

VKAPI_ATTR void VKAPI_CALL formatPropertiesWithStorage(VkPhysicalDevice, VkFormat, VkFormatProperties* properties) {
    *properties = {};
    properties->optimalTilingFeatures = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
}

VKAPI_ATTR VkResult VKAPI_CALL sampledDepthProperties(VkPhysicalDevice, VkFormat, VkImageType, VkImageTiling, VkImageUsageFlags, VkImageCreateFlags, VkImageFormatProperties* properties) {
    *properties = {};
    properties->maxExtent = {16384, 16384, 1};
    properties->maxArrayLayers = 1;
    properties->maxMipLevels = 1;
    properties->sampleCounts = VK_SAMPLE_COUNT_2_BIT | VK_SAMPLE_COUNT_4_BIT | VK_SAMPLE_COUNT_8_BIT;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL attachmentOnlyProperties(VkPhysicalDevice, VkFormat, VkImageType, VkImageTiling, VkImageUsageFlags usage, VkImageCreateFlags, VkImageFormatProperties* properties) {
    if ((usage & VK_IMAGE_USAGE_SAMPLED_BIT) != 0) return VK_ERROR_FORMAT_NOT_SUPPORTED;
    *properties = {};
    properties->maxExtent = {16384, 16384, 1};
    properties->maxArrayLayers = 1;
    properties->maxMipLevels = 1;
    properties->sampleCounts = VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_2_BIT | VK_SAMPLE_COUNT_4_BIT | VK_SAMPLE_COUNT_8_BIT;
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL twoSampleAttachmentProperties(VkPhysicalDevice, VkFormat, VkImageType, VkImageTiling, VkImageUsageFlags usage, VkImageCreateFlags, VkImageFormatProperties* properties) {
    if ((usage & VK_IMAGE_USAGE_SAMPLED_BIT) != 0) return VK_ERROR_FORMAT_NOT_SUPPORTED;
    *properties = {};
    properties->maxExtent = {16384, 16384, 1};
    properties->maxArrayLayers = 1;
    properties->maxMipLevels = 1;
    properties->sampleCounts = VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_2_BIT;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL formatPropertiesWithoutD16S8(VkPhysicalDevice, VkFormat format, VkFormatProperties* properties) {
    *properties = {};
    if (format != VK_FORMAT_D16_UNORM_S8_UINT) properties->optimalTilingFeatures = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
}

VKAPI_ATTR void VKAPI_CALL formatPropertiesWithoutD16S8Storage(VkPhysicalDevice, VkFormat format, VkFormatProperties* properties) {
    *properties = {};
    if (format != VK_FORMAT_D16_UNORM_S8_UINT) properties->optimalTilingFeatures = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT;
}

VKAPI_ATTR void VKAPI_CALL formatPropertiesOnlyD32S8(VkPhysicalDevice, VkFormat format, VkFormatProperties* properties) {
    *properties = {};
    if (format == VK_FORMAT_D32_SFLOAT_S8_UINT) properties->optimalTilingFeatures = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
}

PFN_vkVoidFunction VKAPI_CALL deviceProc(VkDevice, const char* name) {
    static const std::map<std::string_view, PFN_vkVoidFunction> table{
        {"vkCreateImage", reinterpret_cast<PFN_vkVoidFunction>(createImage)},
        {"vkGetImageMemoryRequirements", reinterpret_cast<PFN_vkVoidFunction>(imageMemoryRequirements)},
        {"vkGetImageMemoryRequirements2", reinterpret_cast<PFN_vkVoidFunction>(imageMemoryRequirements2)},
        {"vkAllocateMemory", reinterpret_cast<PFN_vkVoidFunction>(allocateMemory)},
        {"vkBindImageMemory", reinterpret_cast<PFN_vkVoidFunction>(bindImageMemory)},
        {"vkCreateImageView", reinterpret_cast<PFN_vkVoidFunction>(createImageView)},
        {"vkAllocateCommandBuffers", reinterpret_cast<PFN_vkVoidFunction>(allocateCommandBuffers)},
        {"vkCreateFence", reinterpret_cast<PFN_vkVoidFunction>(createFence)},
        {"vkBeginCommandBuffer", reinterpret_cast<PFN_vkVoidFunction>(beginCommandBuffer)},
        {"vkEndCommandBuffer", reinterpret_cast<PFN_vkVoidFunction>(endCommandBuffer)},
        {"vkQueueSubmit", reinterpret_cast<PFN_vkVoidFunction>(queueSubmit)},
        {"vkWaitForFences", reinterpret_cast<PFN_vkVoidFunction>(waitForFences)},
        {"vkGetFenceStatus", reinterpret_cast<PFN_vkVoidFunction>(getFenceStatus)},
        {"vkFreeCommandBuffers", reinterpret_cast<PFN_vkVoidFunction>(freeCommandBuffers)},
        {"vkResetFences", reinterpret_cast<PFN_vkVoidFunction>(resetFences)},
        {"vkDeviceWaitIdle", reinterpret_cast<PFN_vkVoidFunction>(deviceWaitIdle)},
        {"vkCmdUpdateBuffer", reinterpret_cast<PFN_vkVoidFunction>(cmdUpdateBuffer)},
        {"vkCmdFillBuffer", reinterpret_cast<PFN_vkVoidFunction>(cmdFillBuffer)},
        {"vkCmdCopyBuffer", reinterpret_cast<PFN_vkVoidFunction>(cmdCopyBuffer)},
        {"vkCmdBeginQuery", reinterpret_cast<PFN_vkVoidFunction>(cmdBeginQuery)},
        {"vkCmdEndQuery", reinterpret_cast<PFN_vkVoidFunction>(cmdEndQuery)},
        {"vkCmdResetQueryPool", reinterpret_cast<PFN_vkVoidFunction>(cmdResetQueryPool)},
        {"vkCmdCopyQueryPoolResults", reinterpret_cast<PFN_vkVoidFunction>(cmdCopyQueryPoolResults)},
        {"vkCmdWriteTimestamp", reinterpret_cast<PFN_vkVoidFunction>(cmdWriteTimestamp)},
        {"vkCreateQueryPool", reinterpret_cast<PFN_vkVoidFunction>(createQueryPool)},
        {"vkDestroyQueryPool", reinterpret_cast<PFN_vkVoidFunction>(destroyQueryPool)},
        {"vkGetQueryPoolResults", reinterpret_cast<PFN_vkVoidFunction>(getQueryPoolResults)},
        {"vkDestroyFence", reinterpret_cast<PFN_vkVoidFunction>(destroyFence)},
        {"vkDestroyImageView", reinterpret_cast<PFN_vkVoidFunction>(destroyImageView)},
        {"vkDestroyImage", reinterpret_cast<PFN_vkVoidFunction>(destroyImage)},
        {"vkFreeMemory", reinterpret_cast<PFN_vkVoidFunction>(freeMemory)},
        {"vkCmdPipelineBarrier", reinterpret_cast<PFN_vkVoidFunction>(cmdPipelineBarrier)},
        {"vkCmdClearDepthStencilImage", reinterpret_cast<PFN_vkVoidFunction>(cmdClearDepthStencilImage)},
        {"vkCmdCopyImage", reinterpret_cast<PFN_vkVoidFunction>(cmdCopyImage)},
        {"vkCmdCopyImageToBuffer", reinterpret_cast<PFN_vkVoidFunction>(cmdCopyImageToBuffer)},
        {"vkCmdCopyBufferToImage", reinterpret_cast<PFN_vkVoidFunction>(cmdCopyBufferToImage)},
        {"vkCreateBuffer", reinterpret_cast<PFN_vkVoidFunction>(createBuffer)},
        {"vkGetBufferMemoryRequirements", reinterpret_cast<PFN_vkVoidFunction>(bufferMemoryRequirements)},
        {"vkBindBufferMemory", reinterpret_cast<PFN_vkVoidFunction>(bindBufferMemory)},
        {"vkDestroyBuffer", reinterpret_cast<PFN_vkVoidFunction>(destroyBuffer)},
        {"vkMapMemory", reinterpret_cast<PFN_vkVoidFunction>(mapMemory)},
        {"vkInvalidateMappedMemoryRanges", reinterpret_cast<PFN_vkVoidFunction>(invalidateMappedMemoryRanges)},
        {"vkFlushMappedMemoryRanges", reinterpret_cast<PFN_vkVoidFunction>(flushMappedMemoryRanges)},
        {"vkUnmapMemory", reinterpret_cast<PFN_vkVoidFunction>(unmapMemory)},
        {"vkCreateDescriptorSetLayout", reinterpret_cast<PFN_vkVoidFunction>(createDescriptorSetLayout)},
        {"vkCreatePipelineLayout", reinterpret_cast<PFN_vkVoidFunction>(createPipelineLayout)},
        {"vkCreateShaderModule", reinterpret_cast<PFN_vkVoidFunction>(createShaderModule)},
        {"vkCreateComputePipelines", reinterpret_cast<PFN_vkVoidFunction>(createComputePipelines)},
        {"vkDestroyPipeline", reinterpret_cast<PFN_vkVoidFunction>(destroyPipeline)},
        {"vkCreateDescriptorPool", reinterpret_cast<PFN_vkVoidFunction>(createDescriptorPool)},
        {"vkResetDescriptorPool", reinterpret_cast<PFN_vkVoidFunction>(resetDescriptorPool)},
        {"vkDestroyDescriptorPool", reinterpret_cast<PFN_vkVoidFunction>(destroyDescriptorPool)},
        {"vkAllocateDescriptorSets", reinterpret_cast<PFN_vkVoidFunction>(allocateDescriptorSets)},
        {"vkUpdateDescriptorSets", reinterpret_cast<PFN_vkVoidFunction>(updateDescriptorSets)},
        {"vkCmdBindPipeline", reinterpret_cast<PFN_vkVoidFunction>(cmdBindPipeline)},
        {"vkCmdBindDescriptorSets", reinterpret_cast<PFN_vkVoidFunction>(cmdBindDescriptorSets)},
        {"vkCmdPushConstants", reinterpret_cast<PFN_vkVoidFunction>(cmdPushConstants)},
        {"vkCmdDispatch", reinterpret_cast<PFN_vkVoidFunction>(cmdDispatch)},
        {"vkDestroyDescriptorSetLayout", reinterpret_cast<PFN_vkVoidFunction>(destroyDescriptorSetLayout)},
        {"vkDestroyPipelineLayout", reinterpret_cast<PFN_vkVoidFunction>(destroyPipelineLayout)},
        {"vkDestroyShaderModule", reinterpret_cast<PFN_vkVoidFunction>(destroyShaderModule)}
    };
    const auto it = table.find(name);
    return it == table.end() ? nullptr : it->second;
}

struct View {
    std::uint64_t address;
    std::uint32_t format;
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t tileMode = TileDepth64KB;
    std::uint32_t type = Type2D;
    std::uint32_t lastArray = 0;
    std::uint32_t baseLevel = 0;
    std::uint32_t lastLevel = 0;
    std::uint32_t maxMip = 0;
};

std::array<std::uint32_t, 8> tsharp(const View& view) {
    std::array<std::uint32_t, 8> words{};
    const auto base = view.address >> 8u;
    const auto widthMinus1 = view.width - 1u;
    const auto heightMinus1 = view.height - 1u;
    words[0] = static_cast<std::uint32_t>(base);
    words[1] = static_cast<std::uint32_t>((base >> 32u) & 0xffu) | ((view.format & 0x1ffu) << 20u) | ((widthMinus1 & 0x3u) << 30u);
    words[2] = ((widthMinus1 >> 2u) & 0xfffu) | ((heightMinus1 & 0x3fffu) << 14u);
    words[3] = 4u | (5u << 3u) | (6u << 6u) | (7u << 9u) | ((view.baseLevel & 0xfu) << 12u) | ((view.lastLevel & 0xfu) << 16u) | ((view.tileMode & 0x1fu) << 20u) | ((view.type & 0xfu) << 28u);
    words[4] = view.lastArray & 0x1fffu;
    words[5] = (view.maxMip & 0xfu) << 4u;
    return words;
}

std::shared_ptr<Texture> lookup(const Context& context, const View& view) {
    const auto words = tsharp(view);
    return DepthSurfaceTexture(context, words, DecodeTextureResource(words), VkComponentMapping{});
}

void TestFailedPlaneCopyConstruction(Context context) {
    constexpr std::uint64_t depth = 0x7a000000;
    constexpr std::uint64_t other = 0x7a800000;
    TextureDetiler detiler(context);
    context.detiler = &detiler;
    DepthSurfaceView(context, {depth, 0, {256, 256}, VK_FORMAT_D32_SFLOAT, 1.0f, 0});
    DepthSurfaceView(context, {other, 0, {256, 256}, VK_FORMAT_D32_SFLOAT, 1.0f, 0});
    failNextImageCreation = true;
    bool failed = false;
    try {
        static_cast<void>(lookup(context, {depth, FormatR32Float, 256, 256, TileDepth64KB, Type2DArray, 1}));
    } catch (const std::runtime_error& error) {
        failed = std::string_view(error.what()).find("vkCreateImage depth plane copy") != std::string_view::npos;
    }
    Require(failed, "the injected depth plane allocation failure was not reported");
    Require(context.detiler != nullptr, "the depth plane allocation test lost its detiler");
    Require(lookup(context, {other, FormatR32Float, 256, 256, TileDepth64KB, Type2DArray, 1}) != nullptr, "a depth plane copy was not rebuilt safely after its allocation failed");
    ClearDepthSurfaces(context.device);
}

void TestStencilUnormView(const Context& context) {
    constexpr std::uint64_t depth = 0x74000000;
    constexpr std::uint64_t stencil = 0x74800000;
    constexpr std::uint64_t other = 0x75000000;
    const auto before = createdImages.size();
    DepthSurfaceView(context, {depth, stencil, {320, 180}, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0});
    Require(createdImages.size() == before + 1, "binding a new depth surface must create one image");
    const auto surface = createdImages[before];
    DepthSurfaceView(context, {other, 0, {64, 64}, VK_FORMAT_D32_SFLOAT, 1.0f, 0});
    imageReads.clear();
    imageWrites.clear();
    const auto direct = lookup(context, {stencil, FormatR8Uint, 320, 180});
    Require(direct != nullptr && imageReads.empty() && imageWrites.empty(), "an R8_UINT view of a stencil plane must sample it without a copy");
    const auto first = lookup(context, {stencil, FormatR8Unorm, 320, 180});
    Require(first != nullptr && lastImageFormat == VK_FORMAT_R8_UNORM, "an R8_UNORM view of a stencil plane must sample an R8_UNORM copy of it");
    Require(first->RetainedBytes() == 65536u && first->AllocationIdentity() != first.get() && first->AllocationIdentity() != direct->AllocationIdentity(), "an R8_UNORM view of a stencil plane must report the allocation of its copy, not the depth surface's");
    const auto copy = createdImages.back();
    const std::vector<std::pair<VkImage, VkImageAspectFlags>> read{{surface, VK_IMAGE_ASPECT_STENCIL_BIT}};
    const std::vector<std::pair<VkImage, VkImageAspectFlags>> written{{copy, VK_IMAGE_ASPECT_COLOR_BIT}};
    Require(imageReads == read && imageWrites == written, "the R8_UNORM copy must be filled from the stencil aspect of the depth image");
    Require(lookup(context, {stencil, FormatR8Unorm, 320, 180}) == first && imageReads.size() == 1, "sampling the stencil plane again with no write in between must reuse the copy");
    DepthSurfaceView(context, {depth, stencil, {320, 180}, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0});
    lookup(context, {stencil, FormatR8Unorm, 320, 180});
    lookup(context, {stencil, FormatR8Unorm, 320, 180});
    Require(imageReads.size() == 3 && imageWrites.size() == 3, "sampling the stencil plane of the bound depth surface must copy it each time");
    DepthSurfaceView(context, {other, 0, {64, 64}, VK_FORMAT_D32_SFLOAT, 1.0f, 0});
    lookup(context, {stencil, FormatR8Unorm, 320, 180});
    lookup(context, {stencil, FormatR8Unorm, 320, 180});
    Require(imageReads.size() == 4 && imageWrites.size() == 4, "after the surface is unbound, its stencil copy must be refreshed once");
    Require(createdImages.back() == copy, "refreshing the stencil copy must reuse its image");
    ClearDepthSurfaces(context.device);
}

void TestCopiedHtileProvesNoClear(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{1024, 512};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> words(bytes / 4u, 0xffffffffu);
    const auto htile = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    DepthTarget target{0xc0000000, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    target.htileAddress = htile;
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DepthSurfaceView(context, target);
    const auto image = lastImage;
    std::fill(words.begin(), words.end(), 0u);
    NoteCopyDestination(htile, bytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    clearedImages.clear();
    DepthSurfaceView(context, target);
    Require(std::ranges::find(clearedImages, image) == clearedImages.end(), "clear words that a copy wrote into an HTILE must not fast-clear its depth surface");
    const auto sampled = lookup(context, {target.address, FormatR32Float, extent.width, extent.height});
    Require(sampled != nullptr && viewedImages.contains(sampled->View()) && viewedImages.at(sampled->View()) == image, "the pending depth fixture needs the attachment's own sampled image");
    NoteHtileDepthClear(htile, bytes);
    std::array<DepthResultsQuery, 2> queries{{
        {target.address, target.address + 4u, sampled.get()},
        {target.address + 0x1000000u, target.address + 0x1000004u, sampled.get()},
    }};
    DepthSurfacesPendingResultsOverlap(queries);
    Require(queries[0].over && !queries[1].over, "a pending HTILE clear did not protect its own sampled depth range");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    clearedImages.clear();
    DepthSurfaceView(context, target);
    Require(std::ranges::find(clearedImages, image) != clearedImages.end(), "an HTILE fill after the copy must fast-clear the depth surface");
    ClearDepthSurfaces(context.device);
}

void TestPendingDepthClearKeepsOwnStencilView(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{1024, 512};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> words(bytes / 4u, 0xffffffffu);
    const auto htile = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    DepthTarget target{0xc8000000, 0xc8800000, extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
    target.htileAddress = htile;
    target.depthSwizzle = XorSwizzleMode(TextureTileMode::kZ64KBX);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DepthSurfaceView(context, target);
    const auto stencilView = lookup(context, {target.stencilAddress, FormatR8Uint, extent.width, extent.height});
    Require(stencilView != nullptr, "the pending clear fixture needs the surface's own stencil view");
    const auto over = [&](std::uint64_t address, const Texture* sampled) {
        std::array<DepthResultsQuery, 1> query{{{address, address + 4u, sampled}}};
        DepthSurfacesPendingResultsOverlap(query);
        return query[0].over;
    };
    Require(over(target.stencilAddress, nullptr) && !over(target.stencilAddress, stencilView.get()), "the pending clear fixture needs a stale stencil plane that the surface's own stencil view reads");
    NoteHtileDepthClear(htile, bytes);
    Require(over(target.address, stencilView.get()), "a pending HTILE depth clear did not cover its depth plane");
    Require(!over(target.stencilAddress, stencilView.get()), "a pending depth-only clear refused the surface's own stencil view over its stale stencil plane");
    Require(over(target.stencilAddress, nullptr), "a pending depth-only clear hid the stale stencil plane from a foreign view");
    ClearDepthSurfaces(context.device);
}

void TestPendingMultisampleClearCoversPlane(Context context) {
    context.imageFormatProperties = sampledDepthProperties;
    constexpr VkExtent2D extent{1024, 512};
    for (const auto format : {VK_FORMAT_D16_UNORM, VK_FORMAT_D32_SFLOAT}) {
        ClearDepthSurfaces(context.device);
        const auto htileBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
        std::vector<std::uint32_t> words(htileBytes / 4u, 0xffffffffu);
        DepthTarget target{0xc8000000, 0, extent, format, 1.0f, 0, static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()))};
        target.samples = 2;
        const std::uint64_t planeBytes = static_cast<std::uint64_t>(extent.width) * extent.height * target.samples * (format == VK_FORMAT_D16_UNORM ? 2u : 4u);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        DepthSurfaceView(context, target);
        NoteHtileDepthClear(target.htileAddress, htileBytes);
        Require(DepthSurfacePendingResultsOverlap(target.address, 4u), "the pending clear fixture needs a multisampled surface with a pending clear");
        Require(DepthSurfacePendingResultsOverlap(target.address + planeBytes - 4u, 4u), "a pending HTILE clear did not cover the last samples of a multisampled depth plane of format " + std::to_string(format));
    }
    ClearDepthSurfaces(context.device);
}

void TestFilledHtileAfterCopyClears(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{1024, 512};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> words(bytes / 4u, 0u);
    const auto htile = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    DepthTarget target{0xc0000000, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    target.htileAddress = htile;
    NoteCopyDestination(htile, bytes);
    NoteDepthMetadataFill(htile, bytes, 0u);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    clearedImages.clear();
    DepthSurfaceView(context, target);
    Require(std::ranges::find(clearedImages, lastImage) != clearedImages.end(), "a metadata fill after a copy must forget it so a surface bound later fast-clears");
    ClearDepthSurfaces(context.device);
}

std::atomic<std::uint64_t> notedCopy{0};
std::atomic<std::size_t> notedCopyBytes{0};

void NoteCopyWhileRead(std::uint64_t address, std::size_t bytes) {
    const auto copy = notedCopy.load();
    if (copy != 0u && address < copy + notedCopyBytes.load() && copy < address + bytes) NoteCopyDestination(notedCopy.exchange(0), notedCopyBytes.load());
}

void TestReplacedCopyWordsClear(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{1024, 512};
    constexpr std::uint32_t expanded = 0xfffffff3u;
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> words(bytes / 2u, expanded);
    const auto htile = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    const auto surfaceWords = std::span(words).first(bytes / 4u);
    DepthTarget target{0xc0000000, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    target.htileAddress = htile;
    const auto clears = [&] {
        AgcDriver::GuestMemory::BumpCollectEpoch();
        clearedImages.clear();
        DepthSurfaceView(context, target);
        return std::ranges::find(clearedImages, lastImage) != clearedImages.end();
    };
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DepthSurfaceView(context, target);
    NoteCopyDestination(htile, words.size() * sizeof(std::uint32_t));
    std::ranges::fill(surfaceWords.first(surfaceWords.size() / 2u), 0u);
    Require(!clears(), "an HTILE with clear words in one half fast-cleared its depth surface");
    std::ranges::fill(surfaceWords, 0u);
    Require(!clears(), "clear words that a copy may have written fast-cleared a depth surface once the words beside them were clear");
    std::ranges::fill(surfaceWords, expanded);
    Require(!clears(), "expanded words over a copy fast-cleared a depth surface");
    std::ranges::fill(surfaceWords, 0u);
    Require(clears(), "clear words stored after the copied words were gone did not fast-clear the depth surface");
    NoteCopyDestination(htile, words.size() * sizeof(std::uint32_t));
    std::ranges::fill(surfaceWords, 0u);
    Require(!clears(), "clear words that a later copy wrote fast-cleared the depth surface");
    std::ranges::fill(surfaceWords, 0xfffc000fu);
    Require(!clears(), "depth-only expanded words over a copy fast-cleared a depth surface");
    std::ranges::fill(surfaceWords, 0u);
    Require(clears(), "clear words stored after the depth-only expanded words did not fast-clear the depth surface");
    NoteCopyDestination(htile, bytes);
    std::ranges::fill(surfaceWords, expanded);
    notedCopyBytes = bytes;
    notedCopy = htile;
    AgcDriver::GuestMemory::SetFlushHook(&NoteCopyWhileRead);
    const bool clearedByRead = clears();
    AgcDriver::GuestMemory::SetFlushHook(nullptr);
    Require(!clearedByRead && notedCopy == 0u, "the bind over expanded words must read them and find no clear");
    std::ranges::fill(surfaceWords, 0u);
    Require(!clears(), "clear words of a copy noted while a bind read the words before it fast-cleared the depth surface");
    ClearDepthSurfaces(context.device);
}

void TestSplitCopyNoteEvictsNoOther(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{1024, 512};
    constexpr std::size_t liveCopies = 256u;
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> words(bytes, 0xfffffff3u);
    const auto htile = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    DepthTarget copied{0xc0000000, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    copied.htileAddress = htile;
    auto splitting = copied;
    splitting.address = 0xc1000000;
    splitting.htileAddress = htile + 2u * bytes;
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DepthSurfaceView(context, copied);
    const auto image = lastImage;
    std::uint64_t elsewhere = 0x7000000000;
    const auto copyElsewhere = [&](std::size_t count) {
        for (std::size_t index = 0; index < count; ++index, elsewhere += 0x20000u) NoteCopyDestination(elsewhere, 0x10000u);
    };
    copyElsewhere(liveCopies);
    std::fill_n(words.begin(), bytes / sizeof(std::uint32_t), 0u);
    NoteCopyDestination(htile, bytes);
    copyElsewhere(liveCopies - 3u);
    NoteCopyDestination(htile + bytes, 3u * bytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DepthSurfaceView(context, splitting);
    copyElsewhere(1u);
    clearedImages.clear();
    DepthSurfaceView(context, copied);
    Require(std::ranges::find(clearedImages, image) == clearedImages.end(), "words that one of the last 256 copies wrote into an HTILE cleared its depth surface after a bind had split the note of another copy");
    ClearDepthSurfaces(context.device);
}

void TestSamplerKeepsCopyNoteAfterBind(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{1024, 512};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> words(bytes / 4u, 0xfffffff3u);
    std::fill_n(words.begin(), words.size() / 2u, 0u);
    DepthTarget target{0xc0000000, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    target.htileAddress = reinterpret_cast<std::uintptr_t>(words.data());
    auto sampled = DecodeTextureResource(tsharp({target.address, FormatR32Float, extent.width, extent.height, TileDepth64KB}));
    sampled.dccAddress = target.htileAddress;
    sampled.dccPipeAligned = true;
    const auto keys = [&] { return TextureClearKeys(sampled, static_cast<std::uint64_t>(extent.width) * extent.height * 4u); };
    NoteCopyDestination(target.htileAddress + bytes / 2u, bytes / 2u);
    Require(keys() == DccKeys::Uncompressed, "the fixture needs a copied HTILE that is sampled as stored");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DepthSurfaceView(context, target);
    Require(keys() == DccKeys::Uncompressed, "a bind over a copied HTILE turned its clear words into DCC keys for the sampler");
    ClearDepthSurfaces(context.device);
}

void TestEndedCopyNotesStayApart(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{1024, 512};
    constexpr std::size_t copies = 65u;
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    const auto metadataWords = bytes / sizeof(std::uint32_t);
    std::vector<std::uint32_t> words(2u * copies * metadataWords, 0u);
    const auto htile = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(htile), words.size() * sizeof(std::uint32_t));
    DepthTarget target{0xc0000000, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    auto sampled = DecodeTextureResource(tsharp({0xc1000000, FormatR32Float, extent.width, extent.height, TileDepth64KB}));
    sampled.dccPipeAligned = true;
    const auto keysBehind = [&](std::size_t copy) {
        sampled.dccAddress = htile + (2u * copy + 1u) * bytes;
        return TextureClearKeys(sampled, static_cast<std::uint64_t>(extent.width) * extent.height * 4u);
    };
    const auto clear = keysBehind(0u);
    Require(clear != DccKeys::Uncompressed, "the fixture needs clear HTILE words that the sampler takes");
    for (std::size_t copy = 0; copy < copies; ++copy) {
        std::fill_n(words.begin() + static_cast<std::ptrdiff_t>(2u * copy * metadataWords), metadataWords, 0xfffffff3u);
        target.htileAddress = htile + 2u * copy * bytes;
        NoteCopyDestination(target.htileAddress, bytes);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        DepthSurfaceView(context, target);
    }
    for (std::size_t copy = 0; copy < copies; ++copy) {
        Require(keysBehind(copy) == clear, "a clear HTILE that no copy wrote, between copies that a bind had read, was sampled as copied (gap " + std::to_string(copy) + ")");
    }
    ClearDepthSurfaces(context.device);
}

void TestPartialFillKeepsReadCopyNote(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{1024, 512};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    const auto metadataWords = bytes / sizeof(std::uint32_t);
    std::vector<std::uint32_t> words(3u * metadataWords, 0u);
    std::fill_n(words.begin() + static_cast<std::ptrdiff_t>(metadataWords), metadataWords, 0xfffffff3u);
    const auto htile = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    DepthTarget target{0xc0000000, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    target.htileAddress = htile + bytes;
    auto sampled = DecodeTextureResource(tsharp({0xc1000000, FormatR32Float, extent.width, extent.height, TileDepth64KB}));
    sampled.dccPipeAligned = true;
    sampled.dccAddress = htile;
    const auto keys = [&] { return TextureClearKeys(sampled, static_cast<std::uint64_t>(extent.width) * extent.height * 4u); };
    NoteCopyDestination(htile, 3u * bytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DepthSurfaceView(context, target);
    std::fill_n(words.begin() + static_cast<std::ptrdiff_t>(metadataWords), metadataWords, 0u);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    clearedImages.clear();
    DepthSurfaceView(context, target);
    Require(std::ranges::find(clearedImages, lastImage) != clearedImages.end(), "a bind did not end the copy's note over the third of it that it had read without a clear");
    NoteDepthMetadataFill(htile, bytes, 0u);
    Require(keys() == DccKeys::Uncompressed, "a fill over a third of a copy ended the copy's note there after a bind had read the third beside it");
    NoteDepthMetadataFill(htile, 3u * bytes, 0u);
    Require(keys() != DccKeys::Uncompressed, "a fill over a whole copy kept the note of a copy that a bind had read in part");
    ClearDepthSurfaces(context.device);
}

void TestCopiedStencilClearWords(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{1024, 512};
    constexpr std::uint32_t clearsStencil = 0x0000000fu;
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> words(bytes / 4u, 0xffffffffu);
    const auto htile = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    DepthTarget target{0xc0000000, 0xc0800000, extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
    target.htileAddress = htile;
    const auto clears = [&](bool stencil) {
        target.htileStencil = stencil;
        AgcDriver::GuestMemory::BumpCollectEpoch();
        clearedImages.clear();
        DepthSurfaceView(context, target);
        return std::ranges::find(clearedImages, lastImage) != clearedImages.end();
    };
    clears(false);
    NoteCopyDestination(htile, bytes);
    std::ranges::fill(words, clearsStencil);
    Require(!clears(false), "copied words that clear only the stencil cleared a surface whose HTILE holds no stencil");
    Require(!clears(true), "copied words that a bind without stencil in the HTILE read first cleared the stencil in a bind with it");
    std::ranges::fill(words, 0xffffffffu);
    Require(!clears(true), "words without a clear over a copy cleared the stencil");
    std::ranges::fill(words, clearsStencil);
    Require(clears(true), "stencil clear words stored after the copied words were gone did not clear the stencil");
    ClearDepthSurfaces(context.device);
}

void TestCopiedExpandedWordsUnderSmallerHtile(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{1024, 1024};
    constexpr VkExtent2D half{1024, 512};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    const auto part = static_cast<std::size_t>(HtileMetadataBytes(half));
    Require(2u * part <= bytes, "the fixture needs an HTILE that holds two smaller ones");
    std::vector<std::uint32_t> words(bytes / 4u, 0xffffffffu);
    const auto htile = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    DepthTarget target{0xc0000000, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    target.htileAddress = htile;
    const auto clears = [&](std::size_t offset) {
        DepthTarget smaller{0xc1000000 + offset * 0x10000u, 0xc1800000 + offset * 0x10000u, half, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
        smaller.htileAddress = htile + offset;
        smaller.htileStencil = true;
        AgcDriver::GuestMemory::BumpCollectEpoch();
        clearedImages.clear();
        DepthSurfaceView(context, smaller);
        return !clearedImages.empty();
    };
    for (const bool copied : {true, false}) {
        for (const auto first : {part, std::size_t{0}}) {
            const auto label = std::string(copied ? "copied" : "stored") + " words that a bind without stencil in the HTILE had read as expanded cleared the stencil of a smaller surface at +";
            std::ranges::fill(words, 0xffffffffu);
            clears(part);
            clears(0u);
            std::ranges::fill(words, 0xfffc000fu);
            if (copied) NoteCopyDestination(htile, bytes);
            AgcDriver::GuestMemory::BumpCollectEpoch();
            DepthSurfaceView(context, target);
            for (const auto offset : {first, part - first}) Require(!clears(offset), label + std::to_string(offset) + ", bound first at +" + std::to_string(first));
        }
    }
    ClearDepthSurfaces(context.device);
}

void TestStencilClearsAfterLargerExpandedRead(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{1024, 1024};
    constexpr VkExtent2D half{1024, 512};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    const auto part = static_cast<std::size_t>(HtileMetadataBytes(half));
    std::vector<std::uint32_t> words(bytes / 4u, 0xffffffffu);
    const auto htile = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    DepthTarget target{0xc0000000, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    target.htileAddress = htile;
    DepthTarget smaller{0xc1000000, 0xc1800000, half, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
    smaller.htileAddress = htile + part;
    smaller.htileStencil = true;
    const auto clears = [&] {
        AgcDriver::GuestMemory::BumpCollectEpoch();
        clearedImages.clear();
        DepthSurfaceView(context, smaller);
        return !clearedImages.empty();
    };
    clears();
    std::ranges::fill(words, 0xfffc000fu);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DepthSurfaceView(context, target);
    for (auto word = part / 4u; word < words.size(); word += 2u) words[word] = 0x0000000fu;
    Require(clears(), "stencil clear words stored after a larger bind without stencil in the HTILE had read expanded words did not clear the stencil");
    ClearDepthSurfaces(context.device);
}

bool HostBiasIs(const Context& context, VkFormat format, DepthBiasUnits units, float constant, float value, VkDepthBiasRepresentationEXT representation) {
    const auto host = HostDepthBiasConstant(context, format, units, constant);
    return host.value == value && host.representation == representation;
}

void TestD16StencilFallback(const Context& context) {
    constexpr auto formatUnits = VK_DEPTH_BIAS_REPRESENTATION_LEAST_REPRESENTABLE_VALUE_FORMAT_EXT;
    constexpr auto forceUnorm = VK_DEPTH_BIAS_REPRESENTATION_LEAST_REPRESENTABLE_VALUE_FORCE_UNORM_EXT;
    constexpr auto floatUnits = VK_DEPTH_BIAS_REPRESENTATION_FLOAT_EXT;
    Require(HostDepthFormat(context, VK_FORMAT_D16_UNORM_S8_UINT) == VK_FORMAT_D16_UNORM_S8_UINT && HostBiasIs(context, VK_FORMAT_D16_UNORM_S8_UINT, DepthBiasUnits::Target, 2.0f, 2.0f, formatUnits), "a device with D16_UNORM_S8_UINT must keep it and its depth bias");
    Require(HostBiasIs(context, VK_FORMAT_D16_UNORM, DepthBiasUnits::Float, 2.0f, 2.0f / 256.0f, formatUnits) && HostBiasIs(context, VK_FORMAT_D16_UNORM, DepthBiasUnits::Unorm16, 2.0f, 2.0f, formatUnits), "a D16 target must take float bias units at 2^-24 and 16-bit units unchanged");
    Require(HostBiasIs(context, VK_FORMAT_D32_SFLOAT, DepthBiasUnits::Target, 2.0f, 2.0f, formatUnits) && HostBiasIs(context, VK_FORMAT_D32_SFLOAT, DepthBiasUnits::Float, 2.0f, 2.0f, formatUnits), "float bias units on a D32 target must not be scaled");
    Require(HostBiasIs(context, VK_FORMAT_D24_UNORM_S8_UINT, DepthBiasUnits::Target, 2.0f, 2.0f, formatUnits), "a D24 target's own bias units are the float units of every depth format but D16, so its constant must not be scaled");
    Require(HostBiasIs(context, VK_FORMAT_D32_SFLOAT, DepthBiasUnits::Unorm16, 2.0f, 512.0f, formatUnits), "without VK_EXT_depth_bias_control 16-bit bias units on a D32 target must keep the factor of 256 exact for a largest depth in [0.5, 1)");
    Context forced = context;
    forced.depthBiasControl = true;
    forced.depthBiasExact = true;
    forced.depthBiasForceUnorm = true;
    forced.depthBiasFloat = true;
    Require(HostBiasIs(forced, VK_FORMAT_D32_SFLOAT, DepthBiasUnits::Unorm16, 2.0f, 512.0f, forceUnorm) && HostBiasIs(forced, VK_FORMAT_D32_SFLOAT_S8_UINT, DepthBiasUnits::Unorm16, -3.0f, -768.0f, forceUnorm), "16-bit bias units on a D32 target must use the force-unorm representation, whose unit is 2^-24");
    Require(HostBiasIs(forced, VK_FORMAT_D32_SFLOAT, DepthBiasUnits::Float, 2.0f, 2.0f, formatUnits) && HostBiasIs(forced, VK_FORMAT_D16_UNORM, DepthBiasUnits::Unorm16, 2.0f, 2.0f, formatUnits), "bias units that match the target must keep the format representation");
    Require(HostBiasIs(forced, VK_FORMAT_D32_SFLOAT, DepthBiasUnits::Unorm16, 0.0f, 0.0f, formatUnits), "a zero constant needs no representation");
    Context floating = context;
    floating.depthBiasControl = true;
    floating.depthBiasExact = true;
    floating.depthBiasFloat = true;
    Require(HostBiasIs(floating, VK_FORMAT_D32_SFLOAT, DepthBiasUnits::Unorm16, 2.0f, 2.0f / 65536.0f, floatUnits), "16-bit bias units on a D32 target without force-unorm must use the float representation, whose unit is 1");
    static int withoutTag = 0;
    Context without = context;
    without.physical = reinterpret_cast<VkPhysicalDevice>(&withoutTag);
    without.formatProperties = formatPropertiesWithoutD16S8Storage;
    constexpr std::uint64_t d16s8 = 0x70000000;
    constexpr std::uint64_t d16s8Stencil = 0x70800000;
    Require(HostDepthFormat(without, VK_FORMAT_D16_UNORM_S8_UINT) == VK_FORMAT_D24_UNORM_S8_UINT, "a device without D16_UNORM_S8_UINT must store it as D24_UNORM_S8_UINT");
    Require(HostDepthFormat(without, VK_FORMAT_D32_SFLOAT_S8_UINT) == VK_FORMAT_D32_SFLOAT_S8_UINT && HostDepthFormat(without, VK_FORMAT_D16_UNORM) == VK_FORMAT_D16_UNORM, "only D16_UNORM_S8_UINT is replaced");
    DepthSurfaceView(without, {d16s8, d16s8Stencil, {256, 256}, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0});
    Require(lastImageFormat == VK_FORMAT_D24_UNORM_S8_UINT, "a D16_UNORM_S8_UINT surface was not created as D24_UNORM_S8_UINT on a device without it");
    Require(lookup(without, {d16s8, FormatR16Unorm, 256, 256}) != nullptr, "an R16 view of a D16 surface stored as D24 must still sample its depth plane");
    Require(lookup(without, {d16s8Stencil, FormatR8Uint, 256, 256}) != nullptr, "an 8-bit view of the stencil plane of a D16 surface stored as D24 must sample it");
    DepthSurfaceView(without, {d16s8 + 0x20000, d16s8Stencil + 0x10000, {256, 256}, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0});
    imageReads.clear();
    imageWrites.clear();
    Require(lookup(without, {d16s8Stencil, FormatR8Uint, 256, 256, TileDepth64KB, Type2DArray, 1}) != nullptr && lastImageFormat == VK_FORMAT_R8_UINT, "two slices of the stencil plane of a D16 surface stored as D24 must assemble through an R8_UINT plane copy");
    Require(imageReads.size() == 2 && imageReads[0].second == VK_IMAGE_ASPECT_STENCIL_BIT && imageReads[1].second == VK_IMAGE_ASPECT_STENCIL_BIT, "the layered stencil plane copy must read the stencil aspect of each resident slice");
    Require(imageWrites.size() == 2 && imageWrites[0].second == VK_IMAGE_ASPECT_COLOR_BIT && imageWrites[1].second == VK_IMAGE_ASPECT_COLOR_BIT, "the layered stencil plane copy must write the color aspect of its R8_UINT array");
    DepthSurfaceView(without, {d16s8 + 0x40000, d16s8Stencil + 0x10000, {128, 128}, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0});
    imageReads.clear();
    bool displacedFallback = false;
    try {
        static_cast<void>(lookup(without, {d16s8Stencil, FormatR8Uint, 256, 256, TileDepth64KB, Type2DArray, 1}));
    } catch (const std::runtime_error&) {
        displacedFallback = true;
    }
    Require(displacedFallback && imageReads.empty(), "a stencil slice displaced by a newer owner of another extent must not reuse the older surface");
    Require(HostBiasIs(without, VK_FORMAT_D16_UNORM_S8_UINT, DepthBiasUnits::Target, 2.0f, 512.0f, formatUnits), "a 16-bit depth bias must be scaled by 256 for D24 storage");
    Require(HostBiasIs(without, VK_FORMAT_D16_UNORM_S8_UINT, DepthBiasUnits::Float, 2.0f, 2.0f, formatUnits), "float bias units on D24 storage must be taken at 2^-24");
    Require(HostBiasIs(without, VK_FORMAT_D32_SFLOAT_S8_UINT, DepthBiasUnits::Target, 2.0f, 2.0f, formatUnits), "a D32 depth bias must not be scaled");
    TextureDetiler detiler(without);
    without.detiler = &detiler;
    dispatches = 0;
    Require(lookup(without, {d16s8, FormatR16Unorm, 256, 256, TileDepth64KB, Type2DArray, 1}) != nullptr, "two slices of a D16 surface stored as D24 must be converted");
    Require(dispatches == 2u, "two slices of a D16 surface stored as D24 must each dispatch a depth conversion");
    dispatches = 0;
    Require(lookup(without, {d16s8, FormatR16Uint, 256, 256, TileStandard64KB}) != nullptr, "an R16_UINT view of a D16 surface stored as D24 must be converted");
    Require(dispatches == 1u, "an R16_UINT view of a D16 surface stored as D24 must dispatch a depth conversion");
    ClearDepthSurfaces(without.device);

    without.imageFormatProperties = sampledDepthProperties;
    DepthSurfaceView(without, {d16s8, 0, {256, 256}, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0});
    const auto singleSliceImage = lastImage;
    DepthSurfaceView(without, {d16s8 + 0x20000, d16s8Stencil + 0x20000, {256, 256}, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0});
    const auto displacedSingleImage = lastImage;
    DepthSurfaceView(without, {d16s8 + 0x20000, 0, {256, 256}, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0, 0, false, 2});
    const auto multisampledSliceImage = lastImage;
    imageReads.clear();
    Require(lookup(without, {d16s8, FormatR16Unorm, 256, 256, TileDepth64KB, Type2DArray, 1}) != nullptr, "a layered depth lookup over a multisampled second slice must fall back instead of copying the multisampled image");
    Require(imageReads.size() == 1u && imageReads[0].first == singleSliceImage && imageReads[0].first != multisampledSliceImage && imageReads[0].first != displacedSingleImage, "depthSlice must reject multisampled and displaced owners for image-to-buffer copies");
    ClearDepthSurfaces(without.device);

    DepthSurfaceView(without, {d16s8, 0, {256, 256}, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0});
    const auto stencilDisplacedBase = lastImage;
    DepthSurfaceView(without, {d16s8 + 0x20000, d16s8Stencil + 0x20000, {256, 256}, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0});
    const auto stencilDisplacedDepth = lastImage;
    DepthSurfaceView(without, {d16s8 + 0x60000, d16s8 + 0x20000, {256, 256}, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0});
    const auto newerStencilOwner = lastImage;
    imageReads.clear();
    Require(lookup(without, {d16s8, FormatR16Unorm, 256, 256, TileDepth64KB, Type2DArray, 1}) != nullptr, "a layered depth lookup over a slice displaced by a newer stencil owner must fall back to guest memory");
    Require(imageReads.size() == 1u && imageReads[0].first == stencilDisplacedBase && imageReads[0].first != stencilDisplacedDepth && imageReads[0].first != newerStencilOwner, "depthSlice must not copy a depth surface displaced by a newer stencil owner");
    ClearDepthSurfaces(without.device);

    static int onlyTag = 0;
    Context only = context;
    only.physical = reinterpret_cast<VkPhysicalDevice>(&onlyTag);
    only.formatProperties = formatPropertiesOnlyD32S8;
    Require(HostDepthFormat(only, VK_FORMAT_D16_UNORM_S8_UINT) == VK_FORMAT_D32_SFLOAT_S8_UINT, "a device with neither D16 nor D24 stencil formats must store D16_UNORM_S8_UINT as D32_SFLOAT_S8_UINT");
    Require(HostBiasIs(only, VK_FORMAT_D16_UNORM_S8_UINT, DepthBiasUnits::Target, 0.0f, 0.0f, formatUnits), "a zero depth bias needs no scaling");
    Require(HostBiasIs(only, VK_FORMAT_D16_UNORM_S8_UINT, DepthBiasUnits::Float, 2.0f, 2.0f, formatUnits), "float bias units on D32_SFLOAT_S8_UINT storage must not be scaled");
    bool threw = false;
    try {
        HostDepthBiasConstant(only, VK_FORMAT_D16_UNORM_S8_UINT, DepthBiasUnits::Target, 2.0f);
    } catch (const std::runtime_error& error) {
        threw = std::string_view(error.what()).find("needs VK_EXT_depth_bias_control") != std::string_view::npos;
    }
    Require(threw, "a constant 16-bit depth bias on D32_SFLOAT_S8_UINT storage without VK_EXT_depth_bias_control must throw");
    TextureDetiler onlyDetiler(only);
    only.detiler = &onlyDetiler;
    DepthSurfaceView(only, {d16s8, 0, {256, 256}, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0});
    DepthSurfaceView(only, {d16s8 + 0x80000, 0, {256, 256}, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0});
    failDepthConvertValidation = true;
    for (std::uint32_t attempt = 0; attempt < 2u; ++attempt) {
        dispatches = 0;
        bool validationFailed = false;
        try {
            static_cast<void>(lookup(only, {d16s8, FormatR16Uint, 256, 256, TileStandard64KB}));
        } catch (const std::runtime_error& error) {
            validationFailed = std::string_view(error.what()).find("nonfinite D32 depth value") != std::string_view::npos;
        }
        Require(validationFailed && dispatches == 1u, "a failed DepthPlaneCopy conversion must roll back its cached layer so the next lookup retries validation");
    }
    failDepthConvertValidation = false;
    dispatches = 0;
    Require(lookup(only, {d16s8, FormatR16Uint, 256, 256, TileStandard64KB}) != nullptr && dispatches == 1u, "a retry after a rolled-back DepthPlaneCopy conversion must succeed once validation passes");
    dispatches = 0;
    Require(lookup(only, {d16s8, FormatR16Uint, 256, 256, TileStandard64KB}) != nullptr && dispatches == 0u, "a subsequent lookup after a valid DepthPlaneCopy conversion must reuse the cached layer");
    ClearDepthSurfaces(only.device);
    only.depthBiasControl = true;
    only.depthBiasExact = true;
    only.depthBiasForceUnorm = true;
    Require(HostBiasIs(only, VK_FORMAT_D16_UNORM_S8_UINT, DepthBiasUnits::Target, 2.0f, 512.0f, forceUnorm), "a 16-bit depth bias on D32_SFLOAT_S8_UINT storage must use the force-unorm representation");
    only.depthBiasForceUnorm = false;
    only.depthBiasFloat = true;
    Require(HostBiasIs(only, VK_FORMAT_D16_UNORM_S8_UINT, DepthBiasUnits::Target, 2.0f, 2.0f / 65536.0f, floatUnits), "a 16-bit depth bias on D32_SFLOAT_S8_UINT storage without force-unorm must use the float representation");
}

void TestMultisampleDepthOwnership(Context context) {
    Require(MultisampledDepthBytes_nid_no_patch({3840, 2160}, 4, 8) == 0xff00000u, "the eight-sample D32 guard must cover its complete footprint");
    for (const auto bytes : {2u, 4u}) {
        for (const auto samples : {2u, 4u, 8u}) {
            Require(MultisampledDepthBytes_nid_no_patch({1, 1}, bytes, samples) == 65536u, "a small native depth guard must occupy one sample-aware block");
        }
    }
    context.imageFormatProperties = attachmentOnlyProperties;
    DepthTarget target{0x71000000, 0, {129, 67}, VK_FORMAT_D32_SFLOAT, 0.0f, 0, 0, false, 4};
    Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "lack of sampled MSAA support must retain attachment rendering");
    Require((lastImageUsage & VK_IMAGE_USAGE_SAMPLED_BIT) == 0, "unsupported sampled usage must not be requested for a native depth attachment");
    ClearDepthSurfaces(context.device);
    context.imageFormatProperties = twoSampleAttachmentProperties;
    std::string unheld;
    try {
        DepthSurfaceView(context, target);
    } catch (const std::runtime_error& error) {
        unheld = error.what();
    }
    Require(unheld.find("cannot hold 4 samples on this device") != std::string::npos, "a four-sample depth target in a format the device holds only at one or two samples must be refused, not created");
    ClearDepthSurfaces(context.device);
    context.imageFormatProperties = sampledDepthProperties;
    Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "a supported sampled MSAA format must retain attachment rendering without import eligibility");
    Require((lastImageUsage & VK_IMAGE_USAGE_SAMPLED_BIT) == 0, "a native MSAA depth attachment must keep sampled usage off when the shadow path is available");
    const auto released = ImageMemoryReleasedBytes();
    ClearDepthSurfaces(context.device);
    Require(ImageMemoryReleasedBytes() - released == 65536u, "the native MSAA depth owner must carry and release the size of its allocation");
    const auto destroyed = imagesDestroyed;
    auto owner = std::make_shared<OwnedImage>(context, newHandle<VkImage>(), newHandle<VkDeviceMemory>());
    owner->memoryBytes = 0x30000;
    auto texture = std::make_shared<Texture>(context, owner->image, VK_FORMAT_D32_SFLOAT, VK_IMAGE_ASPECT_DEPTH_BIT, VkComponentMapping{}, VK_IMAGE_VIEW_TYPE_2D, 0, owner);
    Require(texture->AllocationIdentity() == owner.get() && texture->RetainedBytes() == owner->memoryBytes, "a sampled view of a native depth image must report the allocation it retains");
    owner.reset();
    Require(imagesDestroyed == destroyed, "a depth image must stay alive while its sampled view is held");
    texture.reset();
    Require(imagesDestroyed == destroyed + 1u, "the last sampled view must release its native depth image exactly once");
}

void TestMultisampleStencilAliases(Context context) {
    context.imageFormatProperties = sampledDepthProperties;
    for (const auto format : {VK_FORMAT_D16_UNORM_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT}) {
        for (const auto samples : {2u, 4u, 8u}) {
            DepthTarget target{0x73000000, 0x73800000, {1920, 1080}, format, 1.0f, 0};
            target.samples = samples;
            Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "a multisampled stencil alias fixture must retain attachment rendering");
            for (const auto colorFormat : {FormatR11G11B10Float, FormatR8G8B8A8Unorm, FormatR32Float}) {
                Require(lookup(context, {target.stencilAddress, colorFormat, 1920, 1080, TileRenderTarget64KB}) == nullptr, "a non-stencil color format at a multisampled stencil address must remain reused memory");
            }
            const auto depthFormat = format == VK_FORMAT_D16_UNORM_S8_UINT ? FormatR16Unorm : FormatR32Float;
            for (const auto view : {View{target.stencilAddress, FormatR8Uint, 1920, 1080}, View{target.address, depthFormat, 1920, 1080}}) {
                bool refused = false;
                try {
                    lookup(context, view);
                } catch (const std::runtime_error& error) {
                    refused = std::string_view(error.what()).find("only by recorded draws and dispatches") != std::string_view::npos;
                }
                Require(refused, "a genuine multisample stencil or depth reader must retain its recording requirement");
            }
            ClearDepthSurfaces(context.device);
        }
    }
}

}

void TestRetiredMultisampleHtileReplacement(Context context) {
    context.imageFormatProperties = sampledDepthProperties;
    ClearDepthSurfaces(context.device);
    std::vector<std::uint32_t> htileWords(static_cast<std::size_t>(HtileMetadataBytes({256, 256})) / 4u, 0xffffffffu);
    DepthTarget target{0x74000000, 0, {256, 256}, VK_FORMAT_D32_SFLOAT, 1.0f, 0, 0, false, 4};
    target.htileAddress = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(htileWords.data()));
    Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "a multisampled depth target with HTILE must retain attachment rendering");
    const auto image = lastImage;
    RetireDepthSurfaces(context.device, target.address, MultisampledDepthBytes_nid_no_patch(target.extent, 4u, target.samples));
    RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(target.htileAddress), htileWords.size() * sizeof(std::uint32_t));
    DepthSurfaceView(context, target);
    Require(lastImage != image, "binding a retired multisampled depth surface again after only its HTILE memory was replaced must create a new surface");
    ClearDepthSurfaces(context.device);
}

void TestRetiredSurfaceRelease(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{256, 256};
    const auto bytes = DepthSliceBytes(extent, 4u);
    const auto destroyed = [](VkImage image) { return std::find(destroyedImages.begin(), destroyedImages.end(), image) != destroyedImages.end(); };
    constexpr std::uint64_t moving = 0x90000000;
    std::vector<VkImage> images;
    for (std::uint64_t frame = 0; frame < 4; ++frame) {
        DepthSurfaceView(context, {moving + frame * 0x100000u, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0});
        images.push_back(lastImage);
        RetireDepthSurfaces(context.device, moving + frame * 0x100000u, bytes);
    }
    const auto released = DepthSurfacesReleased();
    DepthSurfaceView(context, {moving + 4u * 0x100000u, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0});
    Require(std::all_of(images.begin(), images.end(), destroyed), "a retired depth surface must free its image once a new surface is created");
    Require(!destroyed(lastImage), "the new depth surface must keep its image");
    Require(DepthSurfacesReleased() > released, "freeing retired depth surfaces must be counted for the framebuffer cache");

    constexpr std::uint64_t sampled = 0x98000000;
    DepthSurfaceView(context, {sampled, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0});
    const auto sampledImage = lastImage;
    auto view = lookup(context, {sampled, FormatR32Float, 256, 256});
    Require(view != nullptr, "an R32F view of a D32 surface's own extent must sample its depth plane");
    auto raw = lookup(context, {sampled, FormatR32Uint, 256, 256});
    Require(raw != nullptr && raw != view, "a raw depth bits view of a D32 surface must be a second view of its depth plane");
    Require(view->RetainedBytes() == 65536u && raw->RetainedBytes() == 65536u, "a sampled view of a single-sample depth surface must report the allocation it keeps alive");
    Require(view->AllocationIdentity() == raw->AllocationIdentity() && view->AllocationIdentity() != view.get(), "two views of one single-sample depth surface must name its one allocation");
    raw.reset();
    RetireDepthSurfaces(context.device, sampled, bytes);
    DepthSurfaceView(context, {sampled + 0x100000u, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0});
    Require(!destroyed(sampledImage), "a retired depth surface must keep its image while its sampled view is held");
    view.reset();
    DepthSurfaceView(context, {sampled + 0x200000u, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0});
    Require(destroyed(sampledImage), "a retired depth surface must free its image once its sampled view is released");

    constexpr std::uint64_t kept = 0x9c000000;
    DepthSurfaceView(context, {kept, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0});
    const auto keptImage = lastImage;
    DepthSurfaceView(context, {kept + 0x100000u, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0});
    Require(!destroyed(keptImage), "a depth surface that was not retired must keep its image");
    ClearDepthSurfaces(context.device);
}

void TestLayeredSurfaceAllocation(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr std::uint64_t address = 0xa8000000;
    constexpr VkExtent2D extent{256, 256};
    constexpr std::uint32_t layers = 3;
    const auto destroys = [](VkImage image) { return std::count(destroyedImages.begin(), destroyedImages.end(), image); };
    DepthTarget target{address, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    target.layers = layers;
    Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "a depth view of three slices must be an attachment");
    const auto image = lastImage;
    std::vector<std::shared_ptr<Texture>> views;
    for (std::uint32_t layer = 0; layer < layers; ++layer) {
        views.push_back(lookup(context, {address + layer * DepthSliceBytes(extent, 4u), FormatR32Float, 256, 256}));
        Require(views.back() != nullptr && views.back()->RetainedBytes() == 65536u, "a sampled view of one layered depth slice must report the array allocation it keeps alive");
        Require(views.back()->AllocationIdentity() == views.front()->AllocationIdentity() && views.back()->AllocationIdentity() != views.back().get(), "the sampled views of every layered depth slice must name one array allocation");
    }
    Require(views[0] != views[1] && views[1] != views[2], "each layered depth slice must have its own sampled view");
    const auto released = ImageMemoryReleasedBytes();
    ClearDepthSurfaces(context.device);
    views.resize(1);
    Require(destroys(image) == 0 && ImageMemoryReleasedBytes() == released, "a layered depth array must stay alive while one slice's sampled view is held");
    views.clear();
    Require(destroys(image) == 1 && ImageMemoryReleasedBytes() - released == 65536u, "the last view of a layered depth array must release its allocation once with its size");
}

void TestLookupsFollowSurfaceLifetime(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{256, 256};
    const auto depthBytes = DepthSliceBytes(extent, 2u);
    const auto stencilBytes = DepthSliceBytes(extent, 1u);
    const DepthTarget first{0xa0000000, 0xa0800000, extent, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0};
    const DepthTarget second{0xa1000000, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    const auto expect = [&](bool firstLive, bool secondLive, const char* message) {
        Require(DepthSurfaceAt(first.address) == firstLive && DepthSurfaceAt(first.stencilAddress) == firstLive, message);
        Require(Depth16SurfaceAt(first.address) == firstLive && Depth16SurfaceAt(first.stencilAddress) == firstLive, message);
        Require(DepthSurfaceOverlaps(context.device, first.address + depthBytes - 1u, 1u) == firstLive && DepthSurfaceOverlaps(context.device, first.stencilAddress + stencilBytes - 1u, 1u) == firstLive, message);
        Require(!DepthSurfaceOverlaps(context.device, first.address + depthBytes, 1u) && !DepthSurfaceOverlaps(context.device, first.stencilAddress + stencilBytes, 1u), message);
        Require(DepthSurfaceAt(second.address) == secondLive && !Depth16SurfaceAt(second.address) && DepthSurfaceOverlaps(context.device, second.address, 1u) == secondLive, message);
    };
    expect(false, false, "a lookup found a depth surface that was never created");
    for (int pass = 0; pass < 3; ++pass) {
        DepthSurfaceView(context, first);
        expect(true, false, "a lookup missed a depth surface that was just bound");
        DepthSurfaceView(context, second);
        expect(true, true, "a lookup missed one of two bound depth surfaces");
        RetireDepthSurfaces(context.device, first.address + depthBytes, 1u);
        expect(true, true, "retiring memory behind a depth plane retired its surface");
        RetireDepthSurfaces(context.device, pass == 0 ? first.address : first.stencilAddress, 1u);
        expect(false, true, "a lookup found a retired depth surface");
        DepthSurfaceView(context, first);
        expect(true, true, "a lookup missed a depth surface bound again after it was retired");
        RetireDepthSurfaces(context.device, first.address, second.address + 1u - first.address);
        expect(false, false, "a lookup found a depth surface after a range over both was retired");
    }
    DepthSurfaceView(context, second);
    ClearDepthSurfaces(context.device);
    expect(false, false, "a lookup found a depth surface after its device was cleared");
}

void TestDisplacedSurfaceRelease(const Context& context) {
    ClearDepthSurfaces(context.device);
    const auto destroyed = [](VkImage image) { return std::find(destroyedImages.begin(), destroyedImages.end(), image) != destroyedImages.end(); };
    constexpr std::uint64_t address = 0xa0000000;
    std::vector<VkImage> displaced;
    for (const auto width : {256u, 224u, 192u}) {
        DepthSurfaceView(context, {address, 0, {width, width}, VK_FORMAT_D32_SFLOAT, 1.0f, 0});
        displaced.push_back(lastImage);
    }
    const auto current = displaced.back();
    displaced.pop_back();
    DepthSurfaceView(context, {address + 0x1000000u, 0, {256, 256}, VK_FORMAT_D32_SFLOAT, 1.0f, 0});
    Require(std::all_of(displaced.begin(), displaced.end(), destroyed), "a depth surface whose address a surface of another extent took over must free its image");
    Require(!destroyed(current), "the depth surface that owns the address must keep its image");
    ClearDepthSurfaces(context.device);
}

std::atomic<std::uint64_t> untrackedHtileBegin{0};
std::atomic<std::uint64_t> untrackedHtileEnd{0};
std::atomic<int> untrackedHtileReads{0};

void CountUntrackedHtileReads(std::uint64_t address, std::size_t bytes) {
    if (address < untrackedHtileEnd.load() && address + bytes > untrackedHtileBegin.load()) untrackedHtileReads.fetch_add(1);
}

void TestUntrackedHtileScan(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{1024, 512};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> words(bytes / 4u, 0xffffffffu);
    const auto htile = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    Require(!AgcDriver::GuestMemory::Watched(htile, bytes), "the HTILE must lie outside the write watch");
    DepthTarget target{0xb4000000, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    target.htileAddress = htile;
    untrackedHtileBegin = htile;
    untrackedHtileEnd = htile + bytes;
    const auto view = [&] {
        untrackedHtileReads = 0;
        DepthSurfaceView(context, target);
        return untrackedHtileReads.load();
    };
    AgcDriver::GuestMemory::SetFlushHook(&CountUntrackedHtileReads);
    try {
        AgcDriver::GuestMemory::BumpCollectEpoch();
        Require(view() >= 2, "the first check of an HTILE outside the write watch must read it");
        const auto image = lastImage;
        Require(view() == 1, "an HTILE outside the write watch that held no clear must flush pending GPU results before its stamp and not be read again before the stamp moves");
        std::fill(words.begin(), words.end(), 0u);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        clearedImages.clear();
        Require(view() >= 2, "an HTILE outside the write watch must be read again in a new collect epoch");
        Require(std::ranges::find(clearedImages, image) != clearedImages.end(), "a clear the CPU wrote into an HTILE outside the write watch must be found in the next collect epoch");
    } catch (...) {
        AgcDriver::GuestMemory::SetFlushHook(nullptr);
        throw;
    }
    AgcDriver::GuestMemory::SetFlushHook(nullptr);
    ClearDepthSurfaces(context.device);
}

void TestCopiedHtileReadEnds(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{1024, 512};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> words(bytes / 4u, 0xffffffffu);
    const auto htile = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    DepthTarget target{0xb4000000, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    target.htileAddress = htile;
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DepthSurfaceView(context, target);
    untrackedHtileBegin = htile + bytes - sizeof(std::uint32_t);
    untrackedHtileEnd = htile + bytes;
    const auto lastWordReads = [&](std::size_t clearWord) {
        std::ranges::fill(words, 0xffffffffu);
        words[clearWord] = 0u;
        NoteCopyDestination(htile, bytes);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        untrackedHtileReads = 0;
        AgcDriver::GuestMemory::SetFlushHook(&CountUntrackedHtileReads);
        DepthSurfaceView(context, target);
        AgcDriver::GuestMemory::SetFlushHook(nullptr);
        return untrackedHtileReads.load();
    };
    const auto whole = lastWordReads(words.size() - 1u);
    Require(lastWordReads(0u) < whole, "a bind read a copied HTILE to its end although its first word keeps the copy's note");
    ClearDepthSurfaces(context.device);
}

void TestUntrackedHtileStencilScan(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{1024, 512};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> words(bytes / 4u, 0x0000000fu);
    const auto htile = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    Require(!AgcDriver::GuestMemory::Watched(htile, bytes), "the HTILE must lie outside the write watch");
    DepthTarget target{0xb8000000, 0xb8800000, extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
    target.htileAddress = htile;
    untrackedHtileBegin = htile;
    untrackedHtileEnd = htile + bytes;
    const auto view = [&] {
        untrackedHtileReads = 0;
        DepthSurfaceView(context, target);
        return untrackedHtileReads.load();
    };
    AgcDriver::GuestMemory::SetFlushHook(&CountUntrackedHtileReads);
    try {
        AgcDriver::GuestMemory::BumpCollectEpoch();
        Require(view() >= 2, "the first check of an HTILE outside the write watch must read it");
        const auto image = lastImage;
        clearedImages.clear();
        Require(view() == 1, "an HTILE outside the write watch that held no clear without stencil must not be read again for the same lookup");
        Require(std::ranges::find(clearedImages, image) == clearedImages.end(), "HTILE words 0x0000000f without stencil in the HTILE must not clear the surface");
        target.htileStencil = true;
        clearedImages.clear();
        Require(view() >= 2, "an HTILE outside the write watch scanned without stencil must be read again for a lookup with stencil in the same collect epoch");
        Require(std::ranges::find(clearedImages, image) != clearedImages.end(), "HTILE words 0x0000000f with stencil in the HTILE must clear the stencil after a scan without stencil in the same collect epoch");
    } catch (...) {
        AgcDriver::GuestMemory::SetFlushHook(nullptr);
        throw;
    }
    AgcDriver::GuestMemory::SetFlushHook(nullptr);
    ClearDepthSurfaces(context.device);
}

void TestReplacedInteriorHtilePage(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{1024, 512};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> words(bytes / 4u, 0xffffffffu);
    const auto htile = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    Require(bytes >= 3u * 4096u, "the HTILE must span more than two pages");
    Require(!AgcDriver::GuestMemory::Watched(htile, bytes), "the HTILE must lie outside the write watch");
    DepthTarget target{0xc4000000, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    target.htileAddress = htile;
    untrackedHtileBegin = htile;
    untrackedHtileEnd = htile + bytes;
    const auto view = [&] {
        untrackedHtileReads = 0;
        DepthSurfaceView(context, target);
        return untrackedHtileReads.load();
    };
    AgcDriver::GuestMemory::SetFlushHook(&CountUntrackedHtileReads);
    try {
        AgcDriver::GuestMemory::BumpCollectEpoch();
        Require(view() >= 2, "the first check of an HTILE outside the write watch must read it");
        Require(view() == 1, "an HTILE outside the write watch that held no clear must not be read again before its stamp moves");
        std::fill(words.begin(), words.end(), 0u);
        RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(htile + 4096u), 4096u);
        clearedImages.clear();
        Require(view() >= 2, "an HTILE whose interior page was replaced must be read again in the same collect epoch");
        Require(std::ranges::find(clearedImages, lastImage) != clearedImages.end(), "a clear in an HTILE whose interior page was replaced must be found");
    } catch (...) {
        AgcDriver::GuestMemory::SetFlushHook(nullptr);
        throw;
    }
    AgcDriver::GuestMemory::SetFlushHook(nullptr);
    ClearDepthSurfaces(context.device);
}

void TestReplacedStencilPlane(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr std::uint64_t depth = 0xa0000000;
    constexpr std::uint64_t stencil = 0xa1000000;
    DepthSurfaceView(context, {depth, stencil, {320, 180}, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0});
    Require(ResidentDepthOwnersOver(depth, 4096u, false) == 1, "a single-sample depth/stencil surface is not resident over its depth plane");
    Require(lookup(context, {stencil, FormatR8Uint, 320, 180}) != nullptr, "an 8-bit view of a resident stencil plane must sample the stencil plane");
    const auto retired = RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(stencil + 4096u), 4096u);
    Require(retired.surfaces == 1, "replacing a page of the stencil plane alone did not retire the single-sample depth/stencil surface");
    Require(ResidentDepthOwnersOver(depth, 4096u, false) == 0, "a depth/stencil surface whose stencil plane alone was replaced stayed resident over its depth plane");
    Require(lookup(context, {stencil, FormatR8Uint, 320, 180}) == nullptr, "a view of a replaced stencil plane was served by the retired surface");
    ClearDepthSurfaces(context.device);
}

void TestDepthFootprintEnds(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr std::uint64_t depth = 0xa4000000;
    constexpr std::uint64_t stencil = 0xa5000000;
    constexpr std::uint64_t htile = 0xa6000000;
    DepthTarget target{depth, stencil, {1024, 512}, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
    target.htileAddress = htile;
    DepthSurfaceView(context, target);
    for (const auto& [begin, bytes] : {std::pair<std::uint64_t, std::uint64_t>{depth, 1024u * 512u * 4u}, {stencil, 1024u * 512u}, {htile, 32768u}}) {
        Require(ResidentDepthOwnersOver(begin + bytes - 1u, 1u, false) == 1, "a depth surface is not resident over the last byte of one of its planes");
        Require(ResidentDepthOwnersOver(begin + bytes, 1u, false) == 0, "a depth surface is resident past the end of one of its planes");
    }
    ClearDepthSurfaces(context.device);
}

void TestReplacedDeferredHtileClear(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{1024, 512};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    DepthTarget first{0x32000000, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    first.htileAddress = 0x33000000;
    auto second = first;
    second.htileAddress = 0x33100000;
    const auto clearedAtRebind = [&](bool recorded, bool replaced) {
        const auto created = createdImages.size();
        DepthSurfaceView(context, first);
        Require(createdImages.size() > created, "a depth surface was not created");
        const auto owner = createdImages[created];
        if (recorded) NoteHtileDepthClear(second.htileAddress, bytes);
        if (replaced) RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(second.htileAddress + bytes - 4096u), 4096u);
        clearedImages.clear();
        DepthSurfaceView(context, second);
        const bool cleared = std::ranges::find(clearedImages, owner) != clearedImages.end();
        ClearDepthSurfaces(context.device);
        return cleared;
    };
    Require(!clearedAtRebind(false, false), "a depth surface bound again with another HTILE was cleared without a recorded clear");
    Require(clearedAtRebind(true, false), "an HTILE clear recorded while no depth surface used that HTILE did not clear the surface bound with it");
    Require(!clearedAtRebind(true, true), "an HTILE clear recorded while no depth surface used that HTILE cleared the surface bound with it after a page of the HTILE was replaced");
}

void TestHtileClearFollowsBinding(const Context& context) {
    constexpr VkExtent2D extent{1024, 512};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> words(2u * bytes / sizeof(std::uint32_t), 0xffffffffu);
    DepthTarget first{0x34000000, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    first.htileAddress = reinterpret_cast<std::uintptr_t>(words.data());
    auto second = first;
    second.htileAddress += bytes;
    auto none = first;
    none.htileAddress = 0;
    VkImage image = VK_NULL_HANDLE;
    const auto start = [&](const DepthTarget& target) {
        ClearDepthSurfaces(context.device);
        std::fill(words.begin(), words.end(), 0xffffffffu);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        const auto created = createdImages.size();
        DepthSurfaceView(context, target);
        Require(createdImages.size() > created, "a depth surface was not created");
        image = createdImages[created];
    };
    const auto clears = [&](const DepthTarget& target) {
        clearedImages.clear();
        DepthSurfaceView(context, target);
        return std::ranges::find(clearedImages, image) != clearedImages.end();
    };

    for (const bool shader : {true, false}) {
        start(first);
        Require(!clears(second), "a depth surface bound again with another HTILE was cleared without a clear");
        if (shader) {
            NoteHtileDepthClear(second.htileAddress, bytes);
        } else {
            std::fill(words.begin() + static_cast<std::ptrdiff_t>(words.size() / 2u), words.end(), 0u);
            AgcDriver::GuestMemory::BumpCollectEpoch();
            NoteDepthMetadataFill(second.htileAddress, bytes, 0u);
        }
        Require(!clears(first), shader ? "a shader clear of an HTILE cleared the surface when it was bound with another HTILE" : "a fill of an HTILE cleared the surface when it was bound with another HTILE");
        Require(clears(second), shader ? "a shader clear of an HTILE was lost when the surface was bound with another HTILE in between" : "a fill of an HTILE was lost when the surface was bound with another HTILE in between");
        Require(!clears(second), "a clear of an HTILE was applied twice");
    }

    start(first);
    NoteHtileDepthClear(first.htileAddress, bytes);
    Require(!clears(second), "a shader clear of an HTILE cleared the surface when it left that HTILE");
    NoteDepthMetadataFill(first.htileAddress, bytes, 0xffffffffu);
    Require(!clears(first), "a shader clear of an HTILE was applied after a later fill of that HTILE without a clear");

    start(none);
    NoteHtileDepthClear(first.htileAddress, 2u * bytes);
    NoteDepthMetadataFill(first.htileAddress, bytes, 0xffffffffu);
    Require(!clears(first), "a shader clear of two HTILEs was applied to the one that a later fill without a clear had replaced");
    Require(clears(second), "a fill of one HTILE without a clear ended a shader clear of the HTILE behind it");

    auto sharer = first;
    sharer.address = 0x36000000;
    for (const bool sharedBefore : {true, false}) {
        start(first);
        const auto firstImage = image;
        const auto openSharer = [&] {
            const auto created = createdImages.size();
            DepthSurfaceView(context, sharer);
            Require(createdImages.size() > created, "a second depth surface was not created");
            image = createdImages[created];
        };
        if (sharedBefore) openSharer();
        NoteHtileDepthClear(first.htileAddress, bytes);
        if (sharedBefore) Require(clears(sharer), "a shader clear of an HTILE did not clear the second surface bound with it");
        else openSharer();
        const auto sharerImage = std::exchange(image, firstImage);
        Require(!clears(second), "a shader clear of an HTILE cleared the surface when it was bound with another HTILE");
        image = sharerImage;
        Require(!clears(sharer), sharedBefore ? "a shader clear of an HTILE that one surface had taken was applied again after another surface left the HTILE" : "a shader clear from before a surface was bound with an HTILE cleared it after another surface left the HTILE");
    }

    start(first);
    NoteHtileDepthClear(first.htileAddress, bytes);
    DepthSurfaceView(context, sharer, false);
    DepthSurfaceView(context, sharer);
    Require(!clears(first), "a shader clear that a new surface had taken at a read-only bind was still taken by another surface after a draw into the HTILE");

    start(first);
    const auto sharerCreated = createdImages.size();
    DepthSurfaceView(context, sharer);
    Require(createdImages.size() > sharerCreated, "a second depth surface was not created");
    const std::array<std::pair<DepthTarget, VkImage>, 2> sharing{{{first, image}, {sharer, createdImages[sharerCreated]}}};
    for (const std::size_t taking : {0u, 1u, 1u, 0u}) {
        const auto clearsSharing = [&](std::size_t index) {
            image = sharing[index].second;
            return clears(sharing[index].first);
        };
        NoteHtileDepthClear(first.htileAddress, bytes);
        Require(clearsSharing(taking), "a shader clear of a shared HTILE did not clear the surface that was bound with it first");
        Require(!clearsSharing(1u - taking), "a shader clear of a shared HTILE that one surface had taken cleared the other one too");
        Require(!clearsSharing(taking), "a shader clear of a shared HTILE was applied twice to the surface that had taken it");
    }

    NoteHtileDepthClear(first.htileAddress, bytes);
    clearedImages.clear();
    static_cast<void>(lookup(context, {first.address, FormatR32Float, extent.width, extent.height}));
    Require(clearedImages == std::vector<VkImage>{sharing[0].second}, "sampling a surface with a pending shader clear did not clear that surface alone");
    image = sharing[0].second;
    clearedImages.clear();
    DepthSurfaceView(context, first, false);
    Require(clearedImages.empty(), "a shader clear that a sample had applied to a surface was applied to it again when it was bound, because another surface with the HTILE still waits for it");
    image = sharing[1].second;
    Require(clears(sharer), "sampling one surface ended a shader clear of the HTILE for the other surface, though it leaves the HTILE as it is");

    for (const std::size_t reading : {0u, 1u}) {
        NoteHtileDepthClear(first.htileAddress, bytes);
        clearedImages.clear();
        DepthSurfaceView(context, sharing[reading].first, false);
        Require(clearedImages == std::vector<VkImage>{sharing[reading].second}, "a read-only bind of a surface with a pending shader clear did not clear that surface alone");
        clearedImages.clear();
        DepthSurfaceView(context, sharing[reading].first, false);
        Require(clearedImages.empty(), "a shader clear was applied again at the second read-only bind of a surface");
        image = sharing[1u - reading].second;
        Require(clears(sharing[1u - reading].first), "the read-only bind that took a shader clear ended it for another surface that still waits for it");
        NoteHtileDepthClear(first.htileAddress, bytes);
        DepthSurfaceView(context, sharing[reading].first, false);
        DepthSurfaceView(context, sharing[reading].first);
        Require(!clears(sharing[1u - reading].first), "a shader clear that a read-only bind had applied was still taken by another surface after a draw into the HTILE");
    }

    for (const bool filled : {false, true}) {
        NoteHtileDepthClear(first.htileAddress, bytes);
        if (filled) NoteDepthMetadataFill(first.address, static_cast<std::size_t>(DepthSliceBytes(extent, 4u)), 0x3f000000u);
        else static_cast<void>(lookup(context, {first.address, FormatR32Float, extent.width, extent.height}));
        DepthSurfaceView(context, first, false);
        DepthSurfaceView(context, first);
        const std::string settled = filled ? "a plane fill had replaced" : "a sample had applied";
        auto leaving = sharer;
        leaving.htileAddress = second.htileAddress;
        image = sharing[1].second;
        Require(!clears(leaving), "a shader clear of an HTILE cleared the surface when it was bound with another HTILE");
        image = sharing[0].second;
        Require(!clears(first), "a shader clear that " + settled + " cleared the surface after a draw, because another surface left the HTILE");
        image = sharing[1].second;
        Require(!clears(sharer), "a shader clear that " + settled + " on one surface was still taken by another one after a draw into the HTILE");
    }

    for (const bool filled : {false, true}) {
        for (const bool written : {true, false}) {
            NoteHtileDepthClear(first.htileAddress, bytes);
            if (filled) NoteDepthMetadataFill(first.address, static_cast<std::size_t>(DepthSliceBytes(extent, 4u)), 0x3f000000u);
            static_cast<void>(lookup(context, {first.address, FormatR32Float, extent.width, extent.height}));
            auto leaving = sharer;
            leaving.htileAddress = second.htileAddress;
            image = sharing[1].second;
            Require(!clears(leaving), "a shader clear of an HTILE cleared the surface when it was bound with another HTILE");
            image = sharing[0].second;
            clearedImages.clear();
            DepthSurfaceView(context, first, written);
            Require(clearedImages.empty(), std::string("a shader clear that a sample had used up cleared the surface at its next ") + (written ? "" : "read-only ") + "bind, because another surface left the HTILE before");
            image = sharing[1].second;
            Require(clears(sharer) != written, written ? "a shader clear was still taken by a surface that came back after a draw into the HTILE" : "a read-only bind ended a shader clear that another surface still waits for");
            DepthSurfaceView(context, first);
        }
    }

    for (const bool earlier : {false, true}) {
        start(first);
        if (earlier) NoteHtileDepthClear(first.htileAddress, bytes);
        AgcDriver::Graphics::HtileFillNote note;
        NoteHtileDepthClear(first.htileAddress, bytes, bytes, note);
        AgcDriver::Graphics::DropHtileFill(note);
        Require(clears(first) == earlier, earlier ? "a dropped dispatch took an earlier shader clear of the same HTILE with it" : "a shader clear of a dispatch that was dropped cleared the surface bound with its HTILE");
    }

    start(first);
    DepthSurfaceView(context, [&] {
        auto elsewhere = sharer;
        elsewhere.htileAddress = second.htileAddress;
        return elsewhere;
    }());
    NoteHtileDepthClear(first.htileAddress, bytes);
    NoteDepthMetadataFill(first.address, static_cast<std::size_t>(DepthSliceBytes(extent, 4u)), 0x3f000000u);
    NoteHtileDepthClear(second.htileAddress, bytes);
    Require(clears(second) && lastClearValue.depth == second.clearDepth, "a surface with a filled plane did not take the shader clear of the HTILE that it joined");

    auto wide = first;
    wide.extent.width *= 2u;
    start(wide);
    DepthSurfaceView(context, sharer);
    NoteHtileDepthClear(first.htileAddress, 2u * bytes);
    for (auto leaving : {wide, sharer}) {
        leaving.htileAddress = 0;
        DepthSurfaceView(context, leaving);
    }
    Require(clears(wide), "a shader clear of an HTILE was lost for a surface that left it, because a smaller surface left it afterwards");

    for (const bool replaced : {false, true}) {
        start(none);
        DepthSurfaceView(context, sharer);
        NoteHtileDepthClear(first.htileAddress, bytes);
        if (replaced) RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(first.htileAddress), 4096u);
        Require(clears(first) != replaced, replaced ? "a surface that joined an HTILE after a page of it was replaced took a shader clear from before that" : "a surface that joined an HTILE did not take the shader clear that another surface holds for it");
    }

    auto paired = first;
    paired.stencilAddress = 0x37000000;
    paired.format = VK_FORMAT_D32_SFLOAT_S8_UINT;
    auto repaired = paired;
    repaired.stencilAddress = 0x37800000;
    auto array = first;
    array.layers = 2;
    const auto handsClearOver = [&](const std::array<DepthTarget, 2>& targets, std::size_t taking, bool takingExists, bool oneImage, const std::string& taker) {
        start(targets[0]);
        std::array<VkImage, 2> images{image, VK_NULL_HANDLE};
        const auto bind = [&](std::size_t index) {
            const auto created = createdImages.size();
            clearedImages.clear();
            imageCopies.clear();
            DepthSurfaceView(context, targets[index]);
            if (createdImages.size() > created) images[index] = createdImages[created];
        };
        const auto cleared = [&](std::size_t index) { return std::ranges::find(clearedImages, images[index]) != clearedImages.end(); };
        const auto owning = 1u - taking;
        if (takingExists) {
            bind(1u);
            bind(owning);
        }
        NoteHtileDepthClear(first.htileAddress, bytes);
        bind(taking);
        Require(images[1] != VK_NULL_HANDLE && images[0] != images[1], taker + " has no image of its own");
        Require(imageCopies.empty(), taker + " took the depth from before a shader cleared the HTILE that it shares with the owner of the depth plane");
        Require(cleared(oneImage ? 1u : taking), taker + " lost a shader clear of the HTILE that it shares with the owner of the depth plane");
        bind(owning);
        if (oneImage) {
            Require(clearedImages.empty() && imageCopies.empty(), "a shader clear that " + taker + " had taken was applied again or copied, although both surfaces draw into one image");
            return;
        }
        Require(!cleared(owning), "a shader clear that " + taker + " had taken was applied again to the surface that owned the depth plane before");
        Require(imageCopies.size() == 1u && imageCopies[0] == std::make_tuple(images[taking], images[owning], static_cast<VkImageAspectFlags>(VK_IMAGE_ASPECT_DEPTH_BIT)), "the depth that " + taker + " held after a shader clear was not carried over");
    };
    handsClearOver({paired, repaired}, 0u, true, false, "a surface with another stencil plane");
    handsClearOver({paired, repaired}, 1u, false, false, "a new surface with another stencil plane");
    handsClearOver({first, array}, 1u, true, true, "a layer of an array view");
    handsClearOver({first, array}, 1u, false, true, "a layer of a new array view");
    handsClearOver({first, array}, 0u, true, true, "a surface under an array view");

    auto sharerElsewhere = sharer;
    sharerElsewhere.htileAddress = second.htileAddress;
    for (const bool covered : {false, true}) {
        auto joining = first;
        if (!covered) joining.extent.width *= 2u;
        auto before = joining;
        before.htileAddress = 0;
        start(before);
        const auto joiningImage = image;
        const auto notedCreated = createdImages.size();
        DepthSurfaceView(context, sharerElsewhere);
        Require(createdImages.size() > notedCreated, "a second depth surface was not created");
        const auto notedImage = createdImages[notedCreated];
        DepthSurfaceView(context, sharer);
        NoteHtileDepthClear(sharer.htileAddress, bytes);
        image = joiningImage;
        Require(clears(joining) == covered, covered ? "a shader clear of an HTILE was lost when a surface that was bound without it before took the HTILE first" : "a shader clear of a part of an HTILE cleared the surface that was bound with the whole HTILE");
        image = notedImage;
        Require(clears(sharer) == !covered, covered ? "a shader clear of a shared HTILE that one surface had taken cleared the other one too" : "a shader clear was lost when a surface that it does not cover was bound with the HTILE");
    }

    start(none);
    Require(!clears(first), "a depth surface bound with an HTILE was cleared without a clear");
    Require(!clears(none), "a depth surface bound without an HTILE was cleared without a clear");
    NoteHtileDepthClear(first.htileAddress, bytes);
    Require(!clears(none), "a shader clear of an HTILE cleared a surface that is bound without one");
    Require(clears(first), "a shader clear of an HTILE that no surface was bound with was lost");

    start(first);
    Require(!clears(second), "a depth surface bound again with another HTILE was cleared without a clear");
    NoteHtileDepthClear(second.htileAddress, bytes);
    RetireDepthSurfaces(context.device, first.address, static_cast<std::size_t>(DepthSliceBytes(extent, 4u)));
    RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(second.htileAddress + bytes - 4096u), 4096u);
    Require(!clears(second), "a clear of the HTILE a retired surface was last bound with was applied after a page of that HTILE was replaced");

    start(first);
    DepthSurfaceView(context, second);
    Require(RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(first.htileAddress), 4096u).surfaces == 0, "replacing an HTILE a surface is no longer bound with retired the surface");
    Require(RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(second.htileAddress), 4096u).surfaces == 1, "replacing the HTILE a surface is bound with did not retire the surface");
    ClearDepthSurfaces(context.device);
}

void TestStencilClearHandedToDepthOnlyHtile(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{1024, 512};
    constexpr std::uint8_t ownerClear = 0x22u;
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> words(2u * bytes / sizeof(std::uint32_t), 0xffffffffu);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DepthTarget owner{0x38000000, 0x3a000000, extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, ownerClear};
    owner.htileAddress = reinterpret_cast<std::uintptr_t>(words.data());
    owner.htileStencil = true;
    auto next = owner;
    next.address = 0x39000000;
    next.htileAddress += bytes;
    next.clearStencil = 0x33u;
    DepthSurfaceView(context, next);
    DepthSurfaceView(context, owner);
    std::fill(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(words.size() / 2u), 0u);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    NoteDepthMetadataFill(owner.htileAddress, bytes, 0u);
    next.htileAddress = owner.htileAddress;
    next.htileStencil = false;
    clearedImages.clear();
    DepthSurfaceView(context, next);
    Require(!clearedImages.empty(), "a pending stencil clear was not handed to the next surface of the stencil plane");
    Require(lastClearValue.stencil == ownerClear, "a stencil clear handed to a surface without stencil in its HTILE took the clear value of that surface");
    ClearDepthSurfaces(context.device);

    std::ranges::fill(words, 0xffffffffu);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    auto elsewhere = owner;
    elsewhere.htileAddress += bytes;
    DepthSurfaceView(context, elsewhere);
    DepthSurfaceView(context, owner);
    std::fill(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(words.size() / 2u), 0u);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    NoteDepthMetadataFill(owner.htileAddress, bytes, 0u);
    auto depthOnly = owner;
    depthOnly.htileStencil = false;
    depthOnly.clearStencil = 0x33u;
    clearedImages.clear();
    DepthSurfaceView(context, depthOnly);
    Require(!clearedImages.empty() && lastClearValue.stencil == ownerClear, "a stencil clear through an HTILE took the clear value of a later bind without stencil in the same HTILE");
    ClearDepthSurfaces(context.device);
}

void TestUntrackedHtileDriverStore(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{1024, 512};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> words(bytes / 4u, 0xffffffffu);
    const auto htile = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    Require(!AgcDriver::GuestMemory::Watched(htile, bytes), "the HTILE must lie outside the write watch");
    DepthTarget target{0xbc000000, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    target.htileAddress = htile;
    untrackedHtileBegin = htile;
    untrackedHtileEnd = htile + bytes;
    const auto view = [&] {
        untrackedHtileReads = 0;
        DepthSurfaceView(context, target);
        return untrackedHtileReads.load();
    };
    AgcDriver::GuestMemory::SetFlushHook(&CountUntrackedHtileReads);
    try {
        AgcDriver::GuestMemory::BumpCollectEpoch();
        Require(view() >= 2, "the first check of an HTILE outside the write watch must read it");
        const auto image = lastImage;
        Require(view() == 1, "an HTILE outside the write watch that held no clear must not be read again before its stamp moves");
        std::fill(words.begin(), words.end(), 0u);
        AgcDriver::GuestMemory::MarkWritten(htile, bytes);
        clearedImages.clear();
        Require(view() >= 2, "an HTILE outside the write watch must be read again after a driver store in the same collect epoch");
        Require(std::ranges::find(clearedImages, image) != clearedImages.end(), "a clear stored by the driver into an HTILE outside the write watch must be found in the same collect epoch");
    } catch (...) {
        AgcDriver::GuestMemory::SetFlushHook(nullptr);
        throw;
    }
    AgcDriver::GuestMemory::SetFlushHook(nullptr);
    ClearDepthSurfaces(context.device);
}

struct SampledHtilePlane {
    static constexpr VkExtent2D Extent{1024, 512};
    static constexpr std::uint32_t Expanded = 0xfffc000fu;

    explicit SampledHtilePlane(const Context& owner) : context(owner), words(static_cast<std::size_t>(HtileMetadataBytes(Extent)) / sizeof(std::uint32_t), 0xffffffffu), target{0x38000000, 0, Extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0} {
        ClearDepthSurfaces(context.device);
        target.htileAddress = reinterpret_cast<std::uintptr_t>(words.data());
        AgcDriver::GuestMemory::BumpCollectEpoch();
        const auto created = createdImages.size();
        DepthSurfaceView(context, target);
        Require(createdImages.size() > created, "a depth surface was not created");
        image = createdImages[created];
    }

    bool Sample() const {
        const auto descriptor = tsharp({target.address, FormatR32Float, Extent.width, Extent.height, TileDepth64KB});
        auto resource = DecodeTextureResource(descriptor);
        resource.dccAddress = target.htileAddress;
        resource.dccPipeAligned = true;
        return DepthSurfaceTexture(context, descriptor, resource, {}) != nullptr;
    }

    void FillExpanded() {
        std::ranges::fill(words, Expanded);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        NoteDepthMetadataFill(target.htileAddress, words.size() * sizeof(std::uint32_t), Expanded);
    }

    void StoreClear() {
        std::ranges::fill(words, 0u);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        clearedImages.clear();
    }

    std::ptrdiff_t Clears() const { return std::ranges::count(clearedImages, image); }

    template<class Action>
    void WhileAnotherThreadTakesTheClear(Action&& action) const {
        auto& gpu = AgcDriver::GuestMemory::GpuMutex();
        bool waiting = false, sampledBeside = false;
        struct Joined {
            std::thread thread;
            ~Joined() {
                if (thread.joinable()) thread.join();
            }
        } other;
        {
            std::lock_guard hold(gpu);
            other.thread = std::thread([&] {
                try {
                    sampledBeside = Sample();
                } catch (...) {
                }
            });
            for (const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(5); gpu.Waiters() == 0u && std::chrono::steady_clock::now() < end;) std::this_thread::yield();
            waiting = gpu.Waiters() != 0u;
            action();
        }
        other.thread.join();
        Require(waiting && sampledBeside, "another thread could not sample a depth plane at the same time");
    }

    const Context& context;
    std::vector<std::uint32_t> words;
    DepthTarget target;
    VkImage image = VK_NULL_HANDLE;
};

void TestSampledHtileClearWhileAnotherThreadTakesIt(const Context& context) {
    SampledHtilePlane plane(context);
    plane.StoreClear();
    bool sampled = false;
    std::ptrdiff_t cleared = 0;
    plane.WhileAnotherThreadTakesTheClear([&] {
        sampled = plane.Sample();
        cleared = plane.Clears();
    });
    Require(sampled && cleared == 1, "a depth plane was sampled without the HTILE clear that another thread was taking");
    Require(plane.Clears() == 1, "an HTILE clear that two threads sampled was applied twice");
    ClearDepthSurfaces(context.device);
}

void TestSampledExpandedWordsUnderLargerHtile(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{1024, 1024};
    constexpr VkExtent2D half{1024, 512};
    const auto part = static_cast<std::size_t>(HtileMetadataBytes(half));
    std::vector<std::uint32_t> words(static_cast<std::size_t>(HtileMetadataBytes(extent)) / sizeof(std::uint32_t), 0xffffffffu);
    DepthTarget larger{0xc0000000, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    larger.htileAddress = reinterpret_cast<std::uintptr_t>(words.data());
    DepthTarget smaller{0xc1000000, 0xc1800000, half, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
    smaller.htileAddress = larger.htileAddress + part;
    smaller.htileStencil = true;
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DepthSurfaceView(context, smaller);
    const auto sampleClears = [&] {
        GuestTextureResource resource{};
        resource.baseAddress = smaller.stencilAddress;
        resource.width = half.width;
        resource.height = half.height;
        resource.format = 5u;
        resource.dimension = TextureDimension::k2D;
        resource.tileMode = TextureTileMode::kZ64KBX;
        resource.mipCount = resource.allocatedMipCount = 1u;
        resource.dstSelX = 4u; resource.dstSelY = 5u; resource.dstSelZ = 6u; resource.dstSelW = 7u;
        resource.dccAddress = smaller.htileAddress;
        resource.dccPipeAligned = true;
        AgcDriver::GuestMemory::BumpCollectEpoch();
        clearedImages.clear();
        Require(DepthSurfaceTexture(context, std::array<std::uint32_t, 8>{}, resource, {}) != nullptr, "the stencil under a larger HTILE could not be sampled");
        return !clearedImages.empty();
    };
    std::ranges::fill(words, 0xfffc000fu);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DepthSurfaceView(context, larger);
    Require(!sampleClears(), "words that a larger bind without stencil in the HTILE had read as expanded cleared the stencil of a sampled surface");
    std::ranges::fill(words, 0x0000000fu);
    Require(sampleClears(), "stencil clear words stored after a larger bind had read expanded words did not clear the stencil of a sampled surface");
    ClearDepthSurfaces(context.device);
}

void TestSampledHtileClearTakenByABind(const Context& context) {
    SampledHtilePlane plane(context);
    plane.FillExpanded();
    plane.StoreClear();
    plane.WhileAnotherThreadTakesTheClear([&] {
        DepthSurfaceView(context, plane.target);
        plane.FillExpanded();
    });
    Require(plane.Clears() == 1, "an HTILE clear that a bind took while another thread was sampling it was applied " + std::to_string(plane.Clears()) + " times, expected 1");
    ClearDepthSurfaces(context.device);
}

void TestSampledHtileClearReplacedByAFill(const Context& context) {
    SampledHtilePlane plane(context);
    plane.StoreClear();
    plane.WhileAnotherThreadTakesTheClear([&] { plane.FillExpanded(); });
    Require(plane.Clears() == 0, "an HTILE clear that another thread was sampling was applied over a later metadata fill");
    ClearDepthSurfaces(context.device);
}

void TestSampledHtileClearBesideAStaleRead(const Context& context) {
    SampledHtilePlane plane(context);
    plane.FillExpanded();
    plane.StoreClear();
    plane.WhileAnotherThreadTakesTheClear([&] {
        plane.FillExpanded();
        plane.Sample();
        plane.StoreClear();
        plane.Sample();
    });
    Require(plane.Clears() == 1, "a second HTILE clear was not applied while another thread held the first one");
    plane.Sample();
    Require(plane.Clears() == 1, "an HTILE clear was applied twice because another thread gave up an older one");
    ClearDepthSurfaces(context.device);
}

void TestSampledHtileClearReplacedByACopy(const Context& context) {
    SampledHtilePlane plane(context);
    plane.StoreClear();
    plane.WhileAnotherThreadTakesTheClear([&] { NoteCopyDestination(plane.target.htileAddress, plane.words.size() * sizeof(std::uint32_t)); });
    Require(plane.Clears() == 0, "an HTILE clear that another thread was sampling was applied over a later copy into the HTILE");
    ClearDepthSurfaces(context.device);
}

std::function<void()> atHtileScan;
int htileReadsToScan = 0;

void ActAtHtileScan(std::uint64_t address, std::size_t bytes) {
    if (address < untrackedHtileEnd.load() && address + bytes > untrackedHtileBegin.load() && htileReadsToScan > 0 && --htileReadsToScan == 0) atHtileScan();
}

void TestHtileClearSampledDuringABind(const Context& context) {
    SampledHtilePlane plane(context);
    plane.StoreClear();
    untrackedHtileBegin = plane.target.htileAddress;
    untrackedHtileEnd = plane.target.htileAddress + plane.words.size() * sizeof(std::uint32_t);
    bool sampled = false;
    atHtileScan = [&] { sampled = plane.Sample(); };
    htileReadsToScan = 2;
    AgcDriver::GuestMemory::SetFlushHook(&ActAtHtileScan);
    try {
        DepthSurfaceView(context, plane.target);
    } catch (...) {
        AgcDriver::GuestMemory::SetFlushHook(nullptr);
        throw;
    }
    AgcDriver::GuestMemory::SetFlushHook(nullptr);
    Require(sampled && plane.Clears() > 0 && std::ranges::none_of(plane.words, [](std::uint32_t word) { return word == 0u; }), "a depth plane was not sampled between the two steps of a bind");
    plane.StoreClear();
    Require(plane.Sample() && plane.Clears() == 1, "an HTILE clear stored after a bind was not taken, because a sample during the bind had numbered the clear before it");
    ClearDepthSurfaces(context.device);
}

void TestRepeatedDepthViewAllocations(const Context& context) {
#if defined(__GLIBC__) || defined(APS5_AGC_ALLOCATION_COUNT)
#ifdef APS5_AGC_ALLOCATION_COUNT
    BeginAllocationCount_nid_no_patch();
    AllocateForCount_nid_no_patch(2048);
    const auto controlAllocations = EndAllocationCount_nid_no_patch();
    Require(controlAllocations == 1, "the AGC allocation counter must observe a known allocation inside the driver");
#endif
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{256, 256};
    DepthTarget target{0xa4000000, 0xa5000000, extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
    target.depthSwizzle = XorSwizzleMode(TextureTileMode::kZ64KBX);
    const auto draw = [&] { return DepthSurfaceViewWithStencilWriteIntent(context, target, true, true, true); };
    const auto view = draw();
    Require(view != VK_NULL_HANDLE, "a mirrorable depth and stencil surface must render");
    draw();
    const auto images = createdImages.size();
#ifdef APS5_AGC_ALLOCATION_COUNT
    BeginAllocationCount_nid_no_patch();
#else
    countedAllocations = 0;
    countingAllocations = true;
#endif
    VkImageView repeated = VK_NULL_HANDLE;
    for (int index = 0; index < 16; ++index) repeated = draw();
#ifdef APS5_AGC_ALLOCATION_COUNT
    const auto countedAllocations = EndAllocationCount_nid_no_patch();
#else
    countingAllocations = false;
#endif
    Require(repeated == view && createdImages.size() == images, "a repeated draw into a resident depth surface must reuse its image and view");
    Require(countedAllocations == 0, "a repeated draw into a resident depth surface allocated " + std::to_string(countedAllocations) + " times over 16 draws: its view resolution must not rebuild per-surface geometry");
    ClearDepthSurfaces(context.device);
#else
    static_cast<void>(context);
#endif
}

void TestUnmappedStalePlaneFlush(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{256, 256};
    constexpr std::uint64_t unmapped = 0xa0000000;
    DepthTarget target{unmapped, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    target.depthSwizzle = XorSwizzleMode(TextureTileMode::kZ64KBX);
    Require(DepthSurfaceView(context, target, true) != VK_NULL_HANDLE, "a mirrorable depth surface must render");
    Require(DepthPlanesStale(), "a written mirrorable depth surface must leave its plane stale");
    std::vector<std::pair<std::uint64_t, std::uint64_t>> stored;
    try {
        stored = FlushDepthPlanes(unmapped, DepthSliceBytes(extent, 4u));
    } catch (const std::exception& error) {
        Require(false, std::string("flushing a depth plane whose guest memory is not mapped must drop its results: ") + error.what());
    }
    Require(stored.empty(), "a depth plane without mapped guest memory must not be stored");
    Require(!DepthPlanesStale(), "a dropped depth plane must not stay stale");
    ClearDepthSurfaces(context.device);
}

void ForgetFixturePages(std::uintptr_t address, std::size_t bytes) {
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(address, bytes);
}

void TestReadOnlyStalePlaneFlush(const Context& context, VkFormat format) {
    ClearDepthSurfaces(context.device);
    constexpr std::size_t bytes = 1024 * 1024;
#ifdef _WIN32
    const auto release = [](void* pointer) { VirtualFree(pointer, 0, MEM_RELEASE); };
    std::unique_ptr<void, decltype(release)> mapping(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READONLY), release);
    Require(mapping != nullptr, "cannot map a read-only depth plane");
#else
    const auto release = [](void* pointer) { munmap(pointer, bytes); };
    std::unique_ptr<void, decltype(release)> mapping(mmap(nullptr, bytes, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0), release);
    Require(mapping.get() != MAP_FAILED, "cannot map a read-only depth plane");
#endif
    const auto address = (reinterpret_cast<std::uintptr_t>(mapping.get()) + 65535u) & ~std::uintptr_t{65535u};
    ForgetFixturePages(reinterpret_cast<std::uintptr_t>(mapping.get()), bytes);
    constexpr VkExtent2D extent{256, 256};
    const auto planeBytes = DepthSliceBytes(extent, 4u);
    Require(!AgcDriver::GuestMemory::CommittedRanges(address, planeBytes).empty(), "a read-only depth plane must remain readable");
    Require(AgcDriver::GuestMemory::CommittedRanges(address, planeBytes, true).empty(), "a read-only depth plane must not be writable");
    auto storageContext = context;
    storageContext.formatProperties = [](VkPhysicalDevice, VkFormat, VkFormatProperties* properties) {
        *properties = {};
        properties->optimalTilingFeatures = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT;
    };
    TextureDetiler detiler(storageContext);
    storageContext.detiler = &detiler;
    DepthTarget target{address, 0, extent, format, 1.0f, 0};
    target.depthSwizzle = XorSwizzleMode(TextureTileMode::kZ64KBX);
    Require(DepthSurfaceView(storageContext, target, true) != VK_NULL_HANDLE, "a read-only depth plane must render");
    Require(DepthPlanesStale(), "the read-only depth plane must have pending results");
    bool rejected = false;
    try {
        static_cast<void>(FlushDepthPlanes(address, planeBytes));
    } catch (const std::runtime_error& error) {
        rejected = std::string_view(error.what()).find("storage texture has no writable guest pages") != std::string_view::npos;
    }
    Require(rejected, "a mapped read-only depth plane must retain the unsupported-store rejection");
    Require(DepthPlanesStale(), "a mapped read-only depth plane must retain its pending results");
    ClearDepthSurfaces(context.device);
}

void TestPartiallyResidentPlanes(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr std::size_t bytes = 2 * 1024 * 1024;
    constexpr std::size_t hole = 65536;
#ifdef _WIN32
    const auto release = [](void* pointer) { VirtualFree(pointer, 0, MEM_RELEASE); };
    std::unique_ptr<void, decltype(release)> mapping(VirtualAlloc(nullptr, bytes, MEM_RESERVE, PAGE_NOACCESS), release);
    Require(mapping != nullptr, "cannot reserve partially resident depth planes");
#else
    const auto release = [](void* pointer) { munmap(pointer, bytes); };
    std::unique_ptr<void, decltype(release)> mapping(mmap(nullptr, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0), release);
    Require(mapping.get() != MAP_FAILED, "cannot reserve partially resident depth planes");
#endif
    const auto base = (reinterpret_cast<std::uintptr_t>(mapping.get()) + hole - 1u) & ~std::uintptr_t{hole - 1u};
    ForgetFixturePages(reinterpret_cast<std::uintptr_t>(mapping.get()), bytes);
    const auto commit = [&](std::uintptr_t address, std::size_t length) {
#ifdef _WIN32
        Require(VirtualAlloc(reinterpret_cast<void*>(address), length, MEM_COMMIT, PAGE_READWRITE) != nullptr, "cannot map a partially resident depth page");
#else
        Require(mprotect(reinterpret_cast<void*>(address), length, PROT_READ | PROT_WRITE) == 0, "cannot map a partially resident depth page");
#endif
        ForgetFixturePages(address, length);
    };
    constexpr VkExtent2D extent{256, 256};
    const auto depthBytes = DepthSliceBytes(extent, 4u);
    const auto stencilBytes = DepthSliceBytes(extent, 1u);
    const auto htileBytes = HtileMetadataBytes(extent);
    const auto depth = base;
    const auto stencil = depth + depthBytes;
    const auto htile = stencil + stencilBytes + hole;
    const auto end = htile + htileBytes;
    Require(end <= reinterpret_cast<std::uintptr_t>(mapping.get()) + bytes, "the partially resident fixture does not fit its reservation");
    commit(depth, depthBytes - hole);
    commit(stencil, stencilBytes);
    Require(AgcDriver::GuestMemory::CommittedRanges(depth + depthBytes - hole, hole).empty(), "the unmapped page of the partially resident fixture must read as unmapped");
    const auto refused = [&](const DepthTarget& target, std::string_view expected) {
        try {
            static_cast<void>(DepthSurfaceView(context, target));
        } catch (const std::runtime_error& error) {
            return std::string_view(error.what()).find(expected) != std::string_view::npos;
        }
        return false;
    };
    DepthTarget target{depth, stencil, extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
    Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "a depth surface with an unmapped page and no PARTIALLY_RESIDENT must still render");
    target.depthPartiallyResident = true;
    Require(refused(target, "partially resident depth (DB_Z_INFO) with pages that are not mapped"), "a partially resident depth plane with an unmapped page must be refused");
    target.depthPartiallyResident = false;
    target.stencilPartiallyResident = true;
    Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "a partially resident stencil plane that is mapped must render beside a depth plane with an unmapped page");
    commit(depth + depthBytes - hole, hole);
    target.depthPartiallyResident = true;
    Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "partially resident depth and stencil planes whose pages are all mapped must render");
    target.htileAddress = htile;
    Require(refused(target, "partially resident depth (DB_Z_INFO) with pages that are not mapped"), "a partially resident depth plane with an unmapped HTILE must be refused");
    commit(htile, htileBytes);
    Require(DepthSurfaceView(context, target) != VK_NULL_HANDLE, "a partially resident depth plane with a mapped HTILE must render");
    DepthTarget shifted{stencil + hole, stencil + stencilBytes, extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
    shifted.stencilPartiallyResident = true;
    Require(refused(shifted, "partially resident stencil (DB_STENCIL_INFO) with pages that are not mapped"), "a partially resident stencil plane with an unmapped page must be refused");
    ClearDepthSurfaces(context.device);
}

struct GuestBlock {
    explicit GuestBlock(std::size_t size) : bytes(size) {
        constexpr std::size_t block = 65536;
#ifdef _WIN32
        data = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, block));
        Require(data != nullptr, "cannot allocate guest memory");
        GuestArena::GuestArenaCommit_nid_postfix(data, bytes, PAGE_READWRITE, bytes);
#else
        void* raw = mmap(nullptr, bytes + block, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(raw != MAP_FAILED, "cannot map guest memory");
        const auto begin = reinterpret_cast<std::uintptr_t>(raw);
        const auto aligned = (begin + block - 1) & ~static_cast<std::uintptr_t>(block - 1);
        if (aligned != begin) munmap(raw, aligned - begin);
        if (aligned + bytes != begin + bytes + block) munmap(reinterpret_cast<void*>(aligned + bytes), begin + block - aligned);
        data = reinterpret_cast<std::uint8_t*>(aligned);
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(data, bytes);
#endif
        GuestAllocations::Mutation().Add(data, bytes, true, true, true);
    }
    ~GuestBlock() {
        StorageTexture::FlushPending(Address(), bytes, nullptr, "test release");
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(data);
        }
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(data, bytes);
        GuestArena::GuestArenaRelease_nid_postfix(data, bytes);
#else
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(data, bytes);
        munmap(data, bytes);
#endif
    }
    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;
    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(data); }
    void Write(std::size_t offset) {
        data[offset] = static_cast<std::uint8_t>(data[offset] + 1u);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }
    std::size_t bytes;
    std::uint8_t* data = nullptr;
};

std::size_t stencilBaselineFlushes = 0;

void FlushStencilBaseline(std::uint64_t address, std::size_t bytes) {
    ++stencilBaselineFlushes;
    static_cast<void>(FlushDepthPlanes(address, bytes, DepthPlaneScope::Whole));
}

void TestCaptureReadKeepsPendingClear(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{256, 256};
    const auto planeBytes = static_cast<std::size_t>(DepthSliceBytes(extent, 4u));
    const auto htileBytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    GuestBlock block(planeBytes + 65536u);
    auto storageContext = context;
    storageContext.formatProperties = [](VkPhysicalDevice, VkFormat, VkFormatProperties* properties) {
        *properties = {};
        properties->optimalTilingFeatures = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT;
    };
    TextureDetiler detiler(storageContext);
    storageContext.detiler = &detiler;
    DepthTarget target{block.Address(), 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    target.depthSwizzle = XorSwizzleMode(TextureTileMode::kZ64KBX);
    target.htileAddress = block.Address() + planeBytes;
    const auto created = createdImages.size();
    Require(DepthSurfaceView(storageContext, target, true) != VK_NULL_HANDLE && createdImages.size() > created, "the depth fixture must render");
    const auto image = createdImages[created];
    Require(DepthPlanesStale(), "the depth fixture must have pending results");
    NoteHtileDepthClear(target.htileAddress, htileBytes);
    clearedImages.clear();
    std::vector<std::byte> recorded;
    const auto planes = ReadHostDepthPlanes([&](std::uint64_t, std::span<const std::byte> bytes) { recorded.insert(recorded.end(), bytes.begin(), bytes.end()); });
    Require(std::ranges::find(clearedImages, image) == clearedImages.end(), "reading the host's depth planes for a capture applied the surface's pending depth clear");
    Require(planes.read == 1u && planes.left == 0u && recorded.size() == planeBytes, "the capture read did not record the whole plane of a pending depth clear");
    std::vector<float> depths(recorded.size() / sizeof(float));
    std::memcpy(depths.data(), recorded.data(), recorded.size());
    Require(std::ranges::all_of(depths, [](float depth) { return depth == 1.0f; }), "the capture read did not record the pending depth clear's value");
    clearedImages.clear();
    Require(DepthSurfaceView(storageContext, target, true) != VK_NULL_HANDLE, "the depth fixture must render again");
    Require(std::ranges::find(clearedImages, image) != clearedImages.end(), "the depth clear left pending by the capture read was not applied when the surface was bound again");
    ClearDepthSurfaces(context.device);
}

void TestCaptureReadLeavesGcnPlane(const Context& context) {
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{256, 256};
    const auto planeBytes = static_cast<std::size_t>(extent.width) * extent.height * 4u;
    GuestBlock block(planeBytes + 65536u);
    auto storageContext = context;
    storageContext.formatProperties = [](VkPhysicalDevice, VkFormat, VkFormatProperties* properties) {
        *properties = {};
        properties->optimalTilingFeatures = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT;
    };
    TextureDetiler detiler(storageContext);
    storageContext.detiler = &detiler;
    DepthTarget target{block.Address(), 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    target.gcn = true;
    target.gcnTileMode = TextureTileMode::kGcnDepth2D64;
    target.gcnSliceTiles = extent.width / 8u * (extent.height / 8u);
    target.depthSlicePitch = static_cast<std::uint32_t>(planeBytes);
    Require(DepthSurfaceView(storageContext, target, true) != VK_NULL_HANDLE, "the PS4 depth fixture must render");
    Require(DepthPlanesStale(), "the PS4 depth fixture must have pending results");
    std::vector<std::byte> recorded;
    const auto planes = ReadHostDepthPlanes([&](std::uint64_t, std::span<const std::byte> bytes) { recorded.insert(recorded.end(), bytes.begin(), bytes.end()); });
    Require(planes.read == 0u && planes.left == 1u && recorded.empty(), "the capture read recorded a depth plane in a PS4 tile mode instead of counting it left (read " + std::to_string(planes.read) + ", left " + std::to_string(planes.left) + ", " + std::to_string(recorded.size()) + " bytes)");
    ClearDepthSurfaces(context.device);
}

void TestUnwatchedStencilRefresh(const Context& context, bool failRefresh) {
    ClearDepthSurfaces(context.device);
    static int storageTag = 0;
    auto owned = context;
    owned.physical = reinterpret_cast<VkPhysicalDevice>(&storageTag);
    owned.formatProperties = formatPropertiesWithStorage;
    TextureDetiler detiler(owned);
    owned.detiler = &detiler;
    constexpr VkExtent2D extent{256, 256};
    const auto depthBytes = static_cast<std::size_t>(DepthSliceBytes(extent, 4u));
    const auto stencilBytes = static_cast<std::size_t>(DepthSliceBytes(extent, 1u));
    GuestBlock block(depthBytes + stencilBytes);
    std::memset(block.data, 0, depthBytes);
    std::memset(block.data + depthBytes, 0x11, stencilBytes);
    AgcDriver::GuestMemory::Unwatch(block.Address(), block.bytes);
    Require(!AgcDriver::GuestMemory::Watched(block.Address() + depthBytes, stencilBytes), "the stencil refresh fixture must be outside the write watch");
    DepthTarget target{block.Address(), block.Address() + depthBytes, extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
    target.depthSwizzle = XorSwizzleMode(TextureTileMode::kZ64KBX);
    const auto view = DepthSurfaceView(owned, target);
    std::memset(block.data + depthBytes, 0, stencilBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto previousHook = AgcDriver::GuestMemory::CurrentFlushHook();
    stencilBaselineFlushes = 0;
    imageReads.clear();
    AgcDriver::GuestMemory::SetFlushHook(failRefresh ? nullptr : FlushStencilBaseline);
    try {
        Require(DepthSurfaceViewWithStencilWriteIntent(owned, target, false, false, false) == view, "a stencil overwrite changed the attachment view");
    } catch (...) {
        AgcDriver::GuestMemory::SetFlushHook(previousHook);
        throw;
    }
    AgcDriver::GuestMemory::SetFlushHook(previousHook);
    if (!failRefresh) {
        Require(stencilBaselineFlushes != 0u, "stencil baseline capture did not exercise the flush hook");
        Require(std::ranges::none_of(imageReads, [](const auto& read) { return (read.second & VK_IMAGE_ASPECT_STENCIL_BIT) != 0u; }), "capturing a replacement stencil baseline published the stale attachment");
        Require(std::all_of(block.data + depthBytes, block.data + block.bytes, [](std::uint8_t value) { return value == 0u; }), "stencil baseline capture overwrote guest zeros");
        ClearDepthSurfaces(owned.device);
        return;
    }
    std::memset(block.data + depthBytes, 0x33, stencilBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    failNextCommandBegin = true;
    bool failed = false;
    try {
        static_cast<void>(DepthSurfaceViewWithStencilWriteIntent(owned, target, false, false, false));
    } catch (const std::exception& error) {
        failed = std::string_view(error.what()).find("vkBeginCommandBuffer") != std::string_view::npos;
        if (!failed) throw;
    }
    Require(failed && !failNextCommandBegin, "the stencil refresh did not exercise a command-buffer allocation failure");
    imageWrites.clear();
    Require(DepthSurfaceViewWithStencilWriteIntent(owned, target, false, false, false) == view, "retrying a stencil refresh changed the attachment view");
    Require(std::ranges::any_of(imageWrites, [](const auto& write) { return write.second == VK_IMAGE_ASPECT_COLOR_BIT; }), "retrying a failed stencil refresh reused an image without uploading the guest bytes");
    ClearDepthSurfaces(owned.device);
}

void TestUnwatchedDepthReplacement(const Context& context) {
    ClearDepthSurfaces(context.device);
    static int storageTag = 0;
    auto owned = context;
    owned.physical = reinterpret_cast<VkPhysicalDevice>(&storageTag);
    owned.formatProperties = formatPropertiesWithStorage;
    TextureDetiler detiler(owned);
    owned.detiler = &detiler;
    constexpr VkExtent2D extent{256, 256};
    const auto depthBytes = static_cast<std::size_t>(DepthSliceBytes(extent, 4u));
    GuestBlock block(2u * depthBytes);
    std::memset(block.data, 0, block.bytes);
    AgcDriver::GuestMemory::Unwatch(block.Address(), block.bytes);
    Require(!AgcDriver::GuestMemory::Watched(block.Address(), depthBytes), "the depth replacement fixture must be outside the write watch");
    std::vector<std::uint32_t> htile(HtileMetadataBytes(extent) / sizeof(std::uint32_t), 0xffffffffu);
    DepthTarget first{block.Address(), 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    first.depthSwizzle = XorSwizzleMode(TextureTileMode::kZ64KBX);
    first.htileAddress = reinterpret_cast<std::uintptr_t>(htile.data());
    auto second = first;
    second.address += depthBytes;
    static_cast<void>(DepthSurfaceView(owned, second));
    const auto created = createdImages.size();
    const auto firstView = DepthSurfaceView(owned, first);
    Require(createdImages.size() > created, "the depth replacement fixture did not create an attachment");
    const auto firstImage = createdImages[created];
    RetireDepthSurfaces(owned.device, first.address, depthBytes);
    RetireDepthSurfaces(owned.device, second.address, depthBytes);
    RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(first.htileAddress), htile.size() * sizeof(std::uint32_t));
    std::fill(htile.begin(), htile.end(), 0u);
    AgcDriver::GuestMemory::MarkWritten(first.htileAddress, htile.size() * sizeof(std::uint32_t));
    static_cast<void>(DepthSurfaceView(owned, second));
    const std::vector<float> written(depthBytes / sizeof(float), 0.25f);
    AgcDriver::GuestMemory::StoreOwnBytes(first.address, std::as_bytes(std::span(written)));
    imageCopies.clear();
    imageWrites.clear();
    clearedImages.clear();
    Require(DepthSurfaceView(owned, first) == firstView, "a complete unwatched depth overwrite changed the attachment view");
    Require(std::ranges::find(clearedImages, firstImage) == clearedImages.end(), "a saved replacement clear overwrote the guest depth store");
    Require(std::ranges::find(imageWrites, std::pair{firstImage, VkImageAspectFlags{VK_IMAGE_ASPECT_DEPTH_BIT}}) != imageWrites.end(), "a complete unwatched depth overwrite was not uploaded into the attachment");
    ClearDepthSurfaces(owned.device);
}

void TestStencilWriteBeyondPlane(const Context& context) {
    if (!AgcDriver::GuestMemory::WriteWatched()) return;
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{256, 512};
    const auto depthBytes = static_cast<std::size_t>(DepthSliceBytes(extent, 4u));
    const auto stencilBytes = static_cast<std::size_t>(DepthSliceBytes(extent, 1u));
    GuestBlock depth(depthBytes);
    GuestBlock stencil(4u * stencilBytes);
    auto storageContext = context;
    TextureDetiler detiler(storageContext);
    storageContext.detiler = &detiler;
    DepthTarget target{depth.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
    target.depthSwizzle = XorSwizzleMode(TextureTileMode::kZ64KBX);
    const auto draw = [&] { return DepthSurfaceViewWithStencilWriteIntent(storageContext, target, false, true, false); };
    draw();
    draw();
    const auto images = createdImages.size();
    imageWrites.clear();
    stencil.Write(stencilBytes);
    bool synced = false;
    try {
        draw();
    } catch (const std::runtime_error&) {
        synced = true;
    }
    Require(!synced && createdImages.size() == images && imageWrites.empty(), "a CPU write just past the stencil plane must not refresh the stencil mirror");
    ClearDepthSurfaces(context.device);
}

void TestRetireStaleSurfaceWithoutWrittenUnits(const Context& context) {
    if (!AgcDriver::GuestMemory::WriteWatched()) return;
    ClearDepthSurfaces(context.device);
    constexpr VkExtent2D extent{256, 512};
    const auto depthBytes = static_cast<std::size_t>(DepthSliceBytes(extent, 4u));
    const auto stencilBytes = static_cast<std::size_t>(DepthSliceBytes(extent, 1u));
    GuestBlock depth(depthBytes);
    GuestBlock stencil(stencilBytes);
    auto storageContext = context;
    TextureDetiler detiler(storageContext);
    storageContext.detiler = &detiler;
    DepthTarget target{depth.Address(), stencil.Address(), extent, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
    target.depthSwizzle = XorSwizzleMode(TextureTileMode::kZ64KBX);
    DepthSurfaceViewWithStencilWriteIntent(storageContext, target, true, true, false);
    const auto image = lastImage;
    {
        GuestAllocations::Mutation mutation;
        mutation.Unmap(depth.data, depthBytes, [](const void*, std::size_t, const void*, bool) {});
        mutation.Add(depth.data, depthBytes, true, true, true);
    }
    stencil.Write(100);
    const auto view = lookup(storageContext, {depth.Address(), FormatR32Float, 256, 512, TileDepth64KB, Type2D, 0, 0, 1, 1});
    Require(view == nullptr, "a view the depth surface cannot serve over memory the guest overwrote must be read as reused memory");
    DepthSurfaceView(storageContext, {depth.Address() + 0x4000000u, 0, {64, 64}, VK_FORMAT_D32_SFLOAT, 1.0f, 0});
    Require(std::find(destroyedImages.begin(), destroyedImages.end(), image) != destroyedImages.end(), "a stale depth surface whose guest memory was overwritten must be retired and its image freed");
    ClearDepthSurfaces(context.device);
}

void TestSupersededDepthReturnsItsBuffers(const Context& context) {
    if (!AgcDriver::GuestMemory::WriteWatched()) return;
    ClearDepthSurfaces(context.device);
    static int storageTag = 0;
    auto owned = context;
    owned.physical = reinterpret_cast<VkPhysicalDevice>(&storageTag);
    owned.formatProperties = formatPropertiesWithStorage;
    owned.bufferPool = std::make_shared<BufferPool>(owned);
    TextureDetiler detiler(owned);
    owned.detiler = &detiler;
    constexpr VkExtent2D extent{256, 256};
    constexpr std::size_t stagingBytes = 256u * 256u * 4u;
    constexpr VkBufferUsageFlags stagingUsage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    const auto depthBytes = static_cast<std::size_t>(DepthSliceBytes(extent, 4u));
    for (const bool recorded : {false, true}) {
        const std::string which = recorded ? " with an open batch" : " without a recorder";
        GuestBlock block(depthBytes + 65536u);
        DepthTarget first{block.Address(), 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
        first.depthSwizzle = XorSwizzleMode(TextureTileMode::kZ64KBX);
        auto second = first;
        second.address += 65536u;
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        std::unique_ptr<Recorder> recorder;
        if (recorded) {
            recorder = std::make_unique<Recorder>(owned);
            recorder->Activate();
        }
        DepthSurfaceView(owned, first);
        block.Write(0);
        stagedBuffers.clear();
        const auto keptBefore = recorder != nullptr ? recorder->OpenKeptBytes() : 0u;
        DepthSurfaceView(owned, first);
        Require(stagedBuffers.size() == 1u, "a guest write to a depth plane did not load it through one staging buffer" + which);
        if (recorder != nullptr) Require(recorder->OpenKeptBytes() - keptBefore == stagingBytes, "the open batch did not count the bytes of the staging buffer a depth plane was loaded through, but " + std::to_string(recorder->OpenKeptBytes() - keptBefore));
        const auto staging = stagedBuffers.front();
        const auto handedOut = [&] {
            std::vector<std::unique_ptr<DeviceBuffer>> taken;
            while (taken.size() < 16u) {
                taken.push_back(std::make_unique<DeviceBuffer>(owned, stagingBytes, stagingUsage));
                if (taken.back()->Handle() == staging) return true;
            }
            return false;
        };
        DepthSurfaceView(owned, second);
        if (recorder != nullptr) {
            Require(!handedOut(), "the staging buffer of a superseded depth surface was handed out while the open batch still copies through it");
            recorder->Sync();
            Recorder::DestroyThreadDeferred();
        }
        Require(handedOut(), "the staging buffer of a superseded depth surface did not return to the device's buffer pool" + which);
        ClearDepthSurfaces(owned.device);
    }
}

void TestD16DepthConvertEdgeCases(const Context& context) {
    shaderModulesCreated = 0;
    shaderModulesDestroyed = 0;
    failNextComputePipeline = false;
    {
        TextureDetiler detiler(context);
        const auto initialModules = shaderModulesCreated;
        Buffer source(context, 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        Buffer destination(context, 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        CommandBatch batch(context);
        const auto registerValidation = [&](std::function<void()> validation) { batch.OnValidated(std::move(validation)); };
        failNextComputePipeline = true;
        bool pipelineFailed = false;
        try {
            detiler.DispatchDepthConvert(batch.Handle(), source.Handle(), 0, destination.Handle(), 0, 2, 1, 4, 8, VK_FORMAT_D24_UNORM_S8_UINT, true, registerValidation);
        } catch (const std::runtime_error&) {
            pipelineFailed = true;
        }
        Require(pipelineFailed && !failNextComputePipeline, "the injected depth-convert pipeline creation failure did not trigger");
        Require(shaderModulesCreated == initialModules + 1u, "a failed depth-convert pipeline creation did not retain one shader module");
        dispatches = 0;
        detiler.DispatchDepthConvert(batch.Handle(), source.Handle(), 0, destination.Handle(), 0, 2, 1, 4, 8, VK_FORMAT_D24_UNORM_S8_UINT, true, registerValidation);
        Require(shaderModulesCreated == initialModules + 1u && dispatches == 1u, "retrying depth-convert pipeline creation created a duplicate shader module instead of reusing the existing handle");

        pipelinesBound = 0;
        descriptorSetsBound = 0;
        pushConstantsRecorded = 0;
        dispatches = 0;
        bool registrationFailed = false;
        try {
            detiler.DispatchDepthConvert(batch.Handle(), source.Handle(), 0, destination.Handle(), 0, 2, 1, 4, 8, VK_FORMAT_D24_UNORM_S8_UINT, true, [](std::function<void()>) {
                throw std::runtime_error("simulated registration failure");
            });
        } catch (const std::runtime_error& error) {
            registrationFailed = std::string_view(error.what()).find("simulated registration failure") != std::string_view::npos;
        }
        Require(registrationFailed, "a throwing registerValidation callback did not propagate out of DispatchDepthConvert");
        Require(pipelinesBound == 0u && descriptorSetsBound == 0u && pushConstantsRecorded == 0u && dispatches == 0u, "a failing registerValidation callback still recorded compute commands");
    }
    Require(shaderModulesDestroyed == shaderModulesCreated, "TextureDetiler teardown leaked a shader module after pipeline creation retry");

    static int mixedTag = 0;
    Context only = context;
    only.physical = reinterpret_cast<VkPhysicalDevice>(&mixedTag);
    only.formatProperties = formatPropertiesOnlyD32S8;
    TextureDetiler onlyDetiler(only);
    only.detiler = &onlyDetiler;
    const auto stride = DepthSliceBytes({256, 256}, 2u);
    GuestBlock block(4u * static_cast<std::size_t>(stride));
    const auto base = block.Address();
    AgcDriver::GuestMemory::MarkWritten(base + stride, static_cast<std::size_t>(stride));
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DepthSurfaceView(only, {base, 0, {256, 256}, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0});
    const auto layer0Image = lastImage;
    DepthSurfaceView(only, {base + 2u * stride, 0, {256, 256}, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0});
    const auto layer2Image = lastImage;
    DepthSurfaceView(only, {base + 3u * stride, 0, {256, 256}, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0});
    failDepthConvertValidation = false;
    dispatches = 0;
    imageReads.clear();
    Require(lookup(only, {base, FormatR16Unorm, 256, 256, TileDepth64KB, Type2DArray, 2}) != nullptr, "the initial 3-layer mixed DepthPlaneCopy lookup did not succeed");
    Require(dispatches == 3u && imageReads.size() == 2u && imageReads[0].first == layer0Image && imageReads[1].first == layer2Image, "the initial 3-layer mixed DepthPlaneCopy lookup did not populate all three layers");
    AgcDriver::GuestMemory::MarkWritten(base + stride, static_cast<std::size_t>(stride));
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DepthSurfaceView(only, {base + 2u * stride, 0, {256, 256}, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0});
    DepthSurfaceView(only, {base + 3u * stride, 0, {256, 256}, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0});
    failDepthConvertValidation = true;
    for (std::uint32_t attempt = 0; attempt < 2u; ++attempt) {
        dispatches = 0;
        imageReads.clear();
        bool validationFailed = false;
        try {
            static_cast<void>(lookup(only, {base, FormatR16Unorm, 256, 256, TileDepth64KB, Type2DArray, 2}));
        } catch (const std::runtime_error& error) {
            validationFailed = std::string_view(error.what()).find("nonfinite D32 depth value") != std::string_view::npos;
        }
        Require(validationFailed && dispatches == 2u && imageReads.size() == 1u && imageReads[0].first == layer2Image, "a mixed-layer DepthPlaneCopy failure must keep unchanged layer 0 cached while rolling back and retrying both guest layer 1 and surface layer 2");
    }
    failDepthConvertValidation = false;
    dispatches = 0;
    imageReads.clear();
    Require(lookup(only, {base, FormatR16Unorm, 256, 256, TileDepth64KB, Type2DArray, 2}) != nullptr, "the mixed-layer retry after validation passes did not succeed");
    Require(dispatches == 2u && imageReads.size() == 1u && imageReads[0].first == layer2Image, "the mixed-layer retry did not replay layers 1 and 2 while keeping layer 0 cached");
    dispatches = 0;
    imageReads.clear();
    Require(lookup(only, {base, FormatR16Unorm, 256, 256, TileDepth64KB, Type2DArray, 2}) != nullptr, "the cached mixed-layer lookup did not succeed");
    Require(dispatches == 0u && imageReads.empty(), "a subsequent mixed-layer lookup did not reuse all three cached layers");
    ClearDepthSurfaces(only.device);
}


void TestPendingImageOverCopiedHtile(const Context& context) {
    ClearDepthSurfaces(context.device);
    static int storageTag = 0;
    Context owned = context;
    owned.physical = reinterpret_cast<VkPhysicalDevice>(&storageTag);
    owned.formatProperties = formatPropertiesWithStorage;
    TextureDetiler detiler(owned);
    owned.detiler = &detiler;
    constexpr VkExtent2D extent{1024, 512};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    GuestBlock block(65536u);
    std::memset(block.data, 0xff, block.bytes);
    DepthTarget target{0xb4000000, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    target.htileAddress = block.Address();
    AgcDriver::GuestMemory::BumpCollectEpoch();
    DepthSurfaceView(owned, target);
    std::memset(block.data, 0xff, block.bytes);
    std::shared_ptr<StorageTexture> written;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Recorder recorder(owned);
        recorder.Activate();
        written = StorageTexture::Create(owned, detiler, DecodeTextureResource(tsharp({block.Address(), FormatR32Float, 128, 128, TileDepth64KB})), 0);
        written->MarkDirty();
    }
    Require(StorageTexture::AnyPendingInside(block.Address(), bytes, nullptr), "the image over the copied HTILE is not pending");
    untrackedHtileBegin = block.Address();
    untrackedHtileEnd = block.Address() + bytes;
    untrackedHtileReads = 0;
    NoteCopyDestination(block.Address(), bytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    AgcDriver::GuestMemory::SetFlushHook(&CountUntrackedHtileReads);
    DepthSurfaceView(owned, target);
    AgcDriver::GuestMemory::SetFlushHook(nullptr);
    Require(untrackedHtileReads.load() == 0u, "a bind read a copied HTILE under a pending image, so it stored that image although its words take no clear");
    ClearDepthSurfaces(owned.device);
}

void TestCoveringStorageOverRetiredSurfaces(const Context& context) {
    static int storageTag = 0;
    Context owned = context;
    owned.physical = reinterpret_cast<VkPhysicalDevice>(&storageTag);
    owned.formatProperties = formatPropertiesWithStorage;
    TextureDetiler detiler(owned);
    owned.detiler = &detiler;
    const auto stride = DepthSliceBytes({256, 256}, 4u);
    GuestBlock block(4u * static_cast<std::size_t>(stride));
    const auto base = block.Address();
    const auto touches = [](VkImage image) {
        return std::ranges::any_of(imageReads, [&](const auto& read) { return read.first == image; }) || std::ranges::any_of(imageWrites, [&](const auto& write) { return write.first == image; }) || std::ranges::any_of(imageCopies, [&](const auto& copy) { return std::get<0>(copy) == image || std::get<1>(copy) == image; });
    };
    const auto forget = [] {
        imageReads.clear();
        imageWrites.clear();
        imageCopies.clear();
    };

    const DepthTarget first{base, base + 2u * stride, {256, 256}, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
    const auto firstView = DepthSurfaceView(owned, first);
    const auto firstImage = lastImage;
    DepthSurfaceView(owned, {base, base + 3u * stride, {256, 256}, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0});
    const auto secondImage = lastImage;
    Require(DepthSurfaceView(owned, first) == firstView, "rebinding the first pairing must reuse its view");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Recorder recorder(owned);
        recorder.Activate();
        const auto planeWords = tsharp({base, FormatR32Float, 256, 256, TileDepth64KB});
        const auto covering = StorageTexture::Create(owned, detiler, DecodeTextureResource(planeWords), 0);
        forget();
        Require(DepthSurfaceStoreBack(owned, *covering), "the newest pairing did not take the independent storage image");
        Require(touches(secondImage) && !touches(firstImage), "an image without whole-plane write proof overwrote another pairing");
        forget();
        Require(DepthSurfaceStoreBack(owned, *covering, true), "a proven store over a whole depth plane must be stored back");
        Require(touches(firstImage), "a covering store-back must write the pairing that owns the depth plane, not only the newest pairing created");
        Require(touches(secondImage), "a covering store-back must also write a live pairing that covers the depth plane without owning it");
    }
    ClearDepthSurfaces(owned.device);

    std::vector<std::uint32_t> htileWords(static_cast<std::size_t>(HtileMetadataBytes({256, 256})) / 4u, 0xffffffffu);
    DepthTarget retiredTarget{base, 0, {256, 256}, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    retiredTarget.htileAddress = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(htileWords.data()));
    const auto retiredView = DepthSurfaceView(owned, retiredTarget);
    const auto retiredImage = lastImage;
    RetireDepthSurfaces(owned.device, base, stride);
    NoteHtileDepthClear(retiredTarget.htileAddress, htileWords.size() * sizeof(std::uint32_t));
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Recorder recorder(owned);
        recorder.Activate();
        const auto planeWords = tsharp({base, FormatR32Float, 256, 256, TileDepth64KB});
        const auto covering = StorageTexture::Create(owned, detiler, DecodeTextureResource(planeWords), 0);
        forget();
        Require(DepthSurfaceStoreBack(owned, *covering), "a storage image covering the plane of a retired depth surface that no live surface owns must be stored back");
        Require(touches(retiredImage), "a covering store-back with no live plane owner must write the retired surface that will be bound again");
    }
    AgcDriver::GuestMemory::BumpCollectEpoch();
    clearedImages.clear();
    Require(DepthSurfaceView(owned, retiredTarget) == retiredView, "rebinding a retired depth surface must reuse its view");
    Require(std::ranges::find(clearedImages, retiredImage) == clearedImages.end(), "a storage write over a retired depth plane must supersede a depth clear noted on it before");
    ClearDepthSurfaces(owned.device);

    const auto storeCovering = [&] {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Recorder recorder(owned);
        recorder.Activate();
        const auto planeWords = tsharp({base, FormatR32Float, 256, 256, TileDepth64KB});
        const auto covering = StorageTexture::Create(owned, detiler, DecodeTextureResource(planeWords), 0);
        forget();
        return DepthSurfaceStoreBack(owned, *covering, true);
    };
    const auto htileAddress = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(htileWords.data()));
    const auto htileBytes = htileWords.size() * sizeof(std::uint32_t);
    DepthTarget pairingA{base, base + 2u * stride, {256, 256}, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
    pairingA.htileAddress = htileAddress;
    DepthTarget pairingB{base, base + 3u * stride, {256, 256}, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
    pairingB.htileAddress = htileAddress;
    for (const bool newerFirst : {false, true}) {
        const std::string which = newerFirst ? "newer" : "older";
        const auto viewA = DepthSurfaceView(owned, pairingA);
        const auto imageA = lastImage;
        const auto viewB = DepthSurfaceView(owned, pairingB);
        const auto imageB = lastImage;
        Require(DepthSurfaceView(owned, pairingA) == viewA, "rebinding the first of two pairings over one depth plane and HTILE must reuse its view");
        RetireDepthSurfaces(owned.device, base, stride);
        NoteHtileDepthClear(htileAddress, htileBytes);
        Require(storeCovering(), "a storage image covering a depth plane that two retired pairings share must be stored back");
        Require(touches(imageB) && touches(imageA), "a proven whole-plane store-back must write both retired pairings");
        AgcDriver::GuestMemory::BumpCollectEpoch();
        clearedImages.clear();
        Require(DepthSurfaceView(owned, newerFirst ? pairingB : pairingA) == (newerFirst ? viewB : viewA), "rebinding the " + which + " of two retired pairings first must reuse its surface");
        Require(std::ranges::find(clearedImages, newerFirst ? imageB : imageA) == clearedImages.end(), "the proven whole-plane write must supersede the clear on the " + which + " pairing");
        ClearDepthSurfaces(owned.device);
    }

    DepthTarget retiredBeside{base, 0, {256, 256}, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    retiredBeside.htileAddress = htileAddress;
    const auto retiredBesideView = DepthSurfaceView(owned, retiredBeside);
    const auto besideImage = lastImage;
    DepthSurfaceView(owned, {base, base + 3u * stride, {256, 256}, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0});
    const auto liveImage = lastImage;
    Require(liveImage != besideImage, "a pairing that takes the depth plane of a stencil-less surface must create its own surface");
    NoteHtileDepthClear(htileAddress, htileBytes);
    Require(storeCovering(), "a storage image covering a depth plane with a live owner must be stored back");
    Require(touches(liveImage) && touches(besideImage), "a proven whole-plane store-back must write the live owner and the retired covering surface");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    clearedImages.clear();
    Require(DepthSurfaceView(owned, retiredBeside) == retiredBesideView, "rebinding a retired surface beside a covering plane owner must reuse it");
    Require(std::ranges::find(clearedImages, besideImage) == clearedImages.end(), "the proven whole-plane write must supersede the clear on the retired surface");
    ClearDepthSurfaces(owned.device);

    const auto rebindKeepsWrite = [&](const DepthTarget& target, VkImageView view, VkImage image, const std::string& what) {
        AgcDriver::GuestMemory::BumpCollectEpoch();
        clearedImages.clear();
        Require(DepthSurfaceView(owned, target) == view, "rebinding " + what + " must reuse its surface");
        Require(std::ranges::find(clearedImages, image) == clearedImages.end(), "a storage write over a depth plane must supersede a depth clear noted before it on " + what);
        ClearDepthSurfaces(owned.device);
    };

    DepthTarget keeper{base, base + 2u * stride, {256, 256}, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
    keeper.htileAddress = htileAddress;
    const auto keeperView = DepthSurfaceView(owned, keeper);
    const auto keeperImage = lastImage;
    DepthSurfaceView(owned, {base, 0, {256, 256}, VK_FORMAT_D16_UNORM, 1.0f, 0});
    const auto keeperAlias = lastImage;
    Require(keeperAlias != keeperImage, "a D16 surface over the depth plane of a D32S8 pairing must create its own surface");
    NoteHtileDepthClear(htileAddress, htileBytes);
    Require(storeCovering(), "a storage image covering the depth plane of a pairing displaced by a D16 surface but keeping its stencil plane must be stored back");
    Require(touches(keeperImage) && !touches(keeperAlias), "a covering store-back must write a live pairing displaced from the depth plane by a D16 surface");
    rebindKeepsWrite(keeper, keeperView, keeperImage, "a live D32S8 pairing displaced from its depth plane by a D16 surface");

    DepthTarget shadowed{base, 0, {256, 256}, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    shadowed.htileAddress = htileAddress;
    const auto shadowedView = DepthSurfaceView(owned, shadowed);
    const auto shadowedImage = lastImage;
    DepthSurfaceView(owned, {base + stride, base, {256, 256}, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0});
    const auto stencilOwnerImage = lastImage;
    Require(stencilOwnerImage != shadowedImage, "a pairing whose stencil plane is a D32 surface's depth plane must create its own surface");
    NoteHtileDepthClear(htileAddress, htileBytes);
    Require(storeCovering(), "a storage image covering a depth plane whose newer stencil owner does not cover it must be stored back");
    Require(touches(shadowedImage) && !touches(stencilOwnerImage), "a covering store-back must write the live depth owner of a plane that a newer pairing binds as stencil, and not that pairing");
    rebindKeepsWrite(shadowed, shadowedView, shadowedImage, "a live D32 depth owner whose plane a newer pairing binds as stencil");

    const auto storeThroughOwner = [&] {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Recorder recorder(owned);
        recorder.Activate();
        const auto planeWords = tsharp({base, FormatR32Float, 256, 256, TileDepth64KB});
        const auto storage = DepthSurfaceStorage(owned, planeWords, DecodeTextureResource(planeWords), 0);
        Require(storage != nullptr, "a storage view of a depth plane with a live owner must take the owner's plane storage");
        forget();
        return DepthSurfaceStoreBack(owned, *storage);
    };
    for (const bool throughOwner : {false, true}) {
        const std::string path = throughOwner ? " through the owner's plane storage" : "";
        const DepthTarget olderCover{base, base + 2u * stride, {256, 256}, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
        const auto olderCoverView = DepthSurfaceView(owned, olderCover);
        const auto olderCoverImage = lastImage;
        DepthTarget newerRetired{base, 0, {256, 256}, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
        newerRetired.htileAddress = htileAddress;
        const auto newerRetiredView = DepthSurfaceView(owned, newerRetired);
        const auto newerRetiredImage = lastImage;
        Require(DepthSurfaceView(owned, olderCover) == olderCoverView, "the older covering surface did not reuse its view");
        Require(DepthSurfaceAt(base), "rebinding the older D32S8 pairing must give the depth plane a live owner");
        NoteHtileDepthClear(htileAddress, htileBytes);
        Require(throughOwner ? storeThroughOwner() : storeCovering(), "a storage write covering a depth plane with a rebound covering owner must be stored back" + path);
        Require(touches(olderCoverImage), "a covering store-back" + path + " must write the rebound owner");
        Require(touches(newerRetiredImage) != throughOwner, throughOwner ? "a store-back through the owner's plane storage must not write a retired D32 surface with a pending clear" : "an independent covering store-back must write the newest retired D32 surface that covers the plane");
        if (!throughOwner) {
            rebindKeepsWrite(newerRetired, newerRetiredView, newerRetiredImage, "a retired D32 surface created after the D32S8 pairing that took its plane back, written");
            continue;
        }
        AgcDriver::GuestMemory::BumpCollectEpoch();
        clearedImages.clear();
        Require(DepthSurfaceView(owned, newerRetired) == newerRetiredView, "rebinding a retired D32 surface beside an owner written through its plane storage must reuse it");
        Require(std::ranges::find(clearedImages, newerRetiredImage) != clearedImages.end(), "a store-back through the owner's plane storage, which may store nothing, must keep a depth clear noted on a retired D32 surface");
        ClearDepthSurfaces(owned.device);
    }

    DepthTarget unclearedCover{base, 0, {256, 256}, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    unclearedCover.htileAddress = htileAddress;
    const auto unclearedView = DepthSurfaceView(owned, unclearedCover);
    const auto unclearedImage = lastImage;
    const DepthTarget storageOwner{base, base + 2u * stride, {256, 256}, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
    DepthSurfaceView(owned, storageOwner);
    Require(lastImage != unclearedImage, "a D32S8 pairing over the plane of a D32 surface must create its own surface");
    Require(storeThroughOwner(), "a storage write through the owner's plane storage must be stored back");
    Require(touches(unclearedImage), "a store-back through the owner's plane storage must still write a retired D32 surface with no pending clear");
    rebindKeepsWrite(unclearedCover, unclearedView, unclearedImage, "a retired D32 surface with no pending clear, written through the owner's plane storage");

    const DepthTarget planeOwner{base, base + 2u * stride, {256, 256}, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
    DepthSurfaceView(owned, planeOwner);
    DepthTarget sameFormat{base, base + 3u * stride, {256, 256}, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0};
    sameFormat.htileAddress = htileAddress;
    const auto sameFormatView = DepthSurfaceView(owned, sameFormat);
    const auto sameFormatImage = lastImage;
    DepthSurfaceView(owned, planeOwner);
    NoteHtileDepthClear(htileAddress, htileBytes);
    Require(storeCovering(), "a storage image covering a depth plane that two D32S8 pairings share must be stored back");
    Require(touches(sameFormatImage), "a covering store-back must write a D32S8 pairing of the owner's format that covers the plane without owning it");
    DepthSurfaceView(owned, {base, 0, {256, 256}, VK_FORMAT_D16_UNORM, 1.0f, 0});
    rebindKeepsWrite(sameFormat, sameFormatView, sameFormatImage, "a D32S8 pairing of the plane owner's format, after a D16 surface took the plane from that owner");

    DepthTarget metadataReplaced{base, 0, {256, 256}, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
    metadataReplaced.htileAddress = htileAddress;
    const auto metadataReplacedView = DepthSurfaceView(owned, metadataReplaced);
    RetireDepthSurfaces(owned.device, base, stride);
    RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(htileAddress), htileBytes);
    Require(DepthSurfaceView(owned, metadataReplaced) == metadataReplacedView, "binding a retired depth surface again after only its HTILE memory was replaced must reuse it");
    ClearDepthSurfaces(owned.device);

    for (const bool newClear : {false, true}) {
        const std::string what = newClear ? "with clear metadata" : "with metadata that is not a clear";
        std::ranges::fill(htileWords, 0xffffffffu);
        const auto queuedView = DepthSurfaceView(owned, metadataReplaced);
        const auto queuedImage = lastImage;
        RetireDepthSurfaces(owned.device, base, stride);
        NoteHtileDepthClear(htileAddress, htileBytes);
        if (newClear) std::ranges::fill(htileWords, 0xfffffff0u);
        RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(htileAddress), htileBytes);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        clearedImages.clear();
        Require(DepthSurfaceView(owned, metadataReplaced) == queuedView, "binding a retired depth surface again after only its HTILE memory was replaced " + what + " must reuse it");
        Require((std::ranges::find(clearedImages, queuedImage) != clearedImages.end()) == newClear, newClear ? "a retired depth surface whose HTILE memory was replaced with clear metadata must fast-clear when bound again" : "a depth clear queued on a retired surface must not survive the replacement of its HTILE memory with metadata that is not a clear");
        ClearDepthSurfaces(owned.device);
    }
    std::ranges::fill(htileWords, 0xffffffffu);
    const auto laterClearView = DepthSurfaceView(owned, metadataReplaced);
    const auto laterClearImage = lastImage;
    RetireDepthSurfaces(owned.device, base, stride);
    RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(htileAddress), htileBytes);
    NoteHtileDepthClear(htileAddress, htileBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    clearedImages.clear();
    Require(DepthSurfaceView(owned, metadataReplaced) == laterClearView && std::ranges::find(clearedImages, laterClearImage) != clearedImages.end(), "a depth clear noted on a retired surface after only its HTILE memory was replaced must fast-clear it when bound again");
    ClearDepthSurfaces(owned.device);

    const auto displacedByNonCovering = [&](const DepthTarget& alias, const std::string& what) {
        DepthTarget displaced{base, 0, {256, 256}, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
        displaced.htileAddress = htileAddress;
        const auto displacedView = DepthSurfaceView(owned, displaced);
        const auto displacedImage = lastImage;
        DepthSurfaceView(owned, alias);
        const auto aliasImage = lastImage;
        Require(aliasImage != displacedImage, what + " must create its own surface");
        NoteHtileDepthClear(htileAddress, htileBytes);
        Require(storeCovering(), "a storage image covering a depth plane whose live owner is " + what + " must be stored back");
        Require(touches(displacedImage) && !touches(aliasImage), "a covering store-back whose live plane owner is " + what + " must write the retired surface that covers the plane");
        AgcDriver::GuestMemory::BumpCollectEpoch();
        clearedImages.clear();
        Require(DepthSurfaceView(owned, displaced) == displacedView, "rebinding a depth surface displaced by " + what + " must reuse it");
        Require(std::ranges::find(clearedImages, displacedImage) == clearedImages.end(), "a storage write over a depth plane whose live owner is " + what + " must supersede a depth clear noted before it on the retired surface");
        ClearDepthSurfaces(owned.device);
    };
    displacedByNonCovering({base, 0, {256, 256}, VK_FORMAT_D16_UNORM, 1.0f, 0}, "a D16 surface");
    displacedByNonCovering({base, 0, {128, 128}, VK_FORMAT_D32_SFLOAT, 1.0f, 0}, "a 128x128 D32 surface");

    for (const bool retiredFirst : {false, true}) {
        const std::string what = retiredFirst ? "a depth surface retired before its memory was replaced" : "a depth surface whose memory was replaced";
        const DepthTarget replacedTarget{base, 0, {256, 256}, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
        DepthSurfaceView(owned, replacedTarget);
        const auto replacedImage = lastImage;
        if (retiredFirst) RetireDepthSurfaces(owned.device, base, stride);
        RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(base), static_cast<std::size_t>(stride));
        Require(!storeCovering(), "a covering store-back must not take " + what);
        Require(!touches(replacedImage), "a covering store-back must not write " + what);
        DepthSurfaceView(owned, replacedTarget);
        Require(lastImage != replacedImage, "binding the target of " + what + " again must create a new surface");
        ClearDepthSurfaces(owned.device);
    }
}

void RunDepthSurfaceReuseTests(std::string_view mode) {
    std::vector<int> order(1024);
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(order.size() - i) / 2;
    std::stable_sort(order.begin(), order.end());
    Require(std::is_sorted(order.begin(), order.end()), "a stable sort through the temporary buffer left its input unsorted");
    static int deviceTag = 0;
    Context context{};
    context.device = reinterpret_cast<VkDevice>(&deviceTag);
    context.deviceProc = deviceProc;
    context.formatProperties = formatProperties;
    context.memory.memoryTypeCount = 1;
    context.memory.memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    context.limits.maxFramebufferWidth = 16384;
    context.limits.maxFramebufferHeight = 16384;
    context.limits.maxFramebufferLayers = 1;
    context.limits.maxImageArrayLayers = 2048;
    context.limits.maxStorageBufferRange = 1u << 30u;
    context.limits.minStorageBufferOffsetAlignment = 4;
    context.limits.maxComputeWorkGroupCount[0] = 65535;
    context.limits.maxComputeWorkGroupCount[1] = 65535;
    context.limits.maxComputeWorkGroupCount[2] = 65535;
    context.limits.maxComputeWorkGroupInvocations = 128;
    context.limits.maxComputeWorkGroupSize[0] = 128;
    context.limits.maxComputeWorkGroupSize[1] = 128;
    context.limits.maxComputeWorkGroupSize[2] = 64;
    if (mode == "stencil-baseline" || mode == "stencil-retry") {
        TestUnwatchedStencilRefresh(context, mode == "stencil-retry");
        return;
    }
    if (mode == "depth-replacement") {
        TestUnwatchedDepthReplacement(context);
        return;
    }
    if (mode == "capture-pending-clear") {
        TestCaptureReadKeepsPendingClear(context);
        return;
    }
    if (mode == "capture-gcn-plane") {
        TestCaptureReadLeavesGcnPlane(context);
        return;
    }
    Require(mode.empty(), "unknown depth surface test mode");
    TestFailedPlaneCopyConstruction(context);
    TestD16StencilFallback(context);
    TestUnwatchedStencilRefresh(context, false);
    TestUnwatchedStencilRefresh(context, true);
    TestUnwatchedDepthReplacement(context);
    TestD16DepthConvertEdgeCases(context);
    TestCoveringStorageOverRetiredSurfaces(context);
    TestCopiedHtileProvesNoClear(context);
    TestPendingDepthClearKeepsOwnStencilView(context);
    TestPendingMultisampleClearCoversPlane(context);
    TestFilledHtileAfterCopyClears(context);
    TestReplacedCopyWordsClear(context);
    TestSplitCopyNoteEvictsNoOther(context);
    TestSamplerKeepsCopyNoteAfterBind(context);
    TestEndedCopyNotesStayApart(context);
    TestPartialFillKeepsReadCopyNote(context);
    TestCopiedStencilClearWords(context);
    TestCopiedExpandedWordsUnderSmallerHtile(context);
    TestStencilClearsAfterLargerExpandedRead(context);
    TestMultisampleDepthOwnership(context);
    TestMultisampleStencilAliases(context);
    TestRetiredMultisampleHtileReplacement(context);
    TestStencilUnormView(context);
    TestUntrackedHtileScan(context);
    TestUntrackedHtileStencilScan(context);
    TestCopiedHtileReadEnds(context);
    TestPendingImageOverCopiedHtile(context);
    TestUntrackedHtileDriverStore(context);
    TestReplacedInteriorHtilePage(context);
    TestReplacedStencilPlane(context);
    TestDepthFootprintEnds(context);
    TestReplacedDeferredHtileClear(context);
    TestHtileClearFollowsBinding(context);
    TestStencilClearHandedToDepthOnlyHtile(context);
    TestSampledHtileClearWhileAnotherThreadTakesIt(context);
    TestSampledExpandedWordsUnderLargerHtile(context);
    TestSampledHtileClearTakenByABind(context);
    TestSampledHtileClearReplacedByAFill(context);
    TestSampledHtileClearReplacedByACopy(context);
    TestSampledHtileClearBesideAStaleRead(context);
    TestHtileClearSampledDuringABind(context);
    TestRepeatedDepthViewAllocations(context);
    TestStencilWriteBeyondPlane(context);
    TestRetireStaleSurfaceWithoutWrittenUnits(context);
    TestSupersededDepthReturnsItsBuffers(context);
    TestUnmappedStalePlaneFlush(context);
    for (const auto format : {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D16_UNORM}) TestReadOnlyStalePlaneFlush(context, format);
    TestPartiallyResidentPlanes(context);
    TestCaptureReadKeepsPendingClear(context);
    TestCaptureReadLeavesGcnPlane(context);
    constexpr std::uint64_t depth32 = 0x40000000;
    constexpr std::uint64_t depth16 = 0x50000000;
    constexpr std::uint64_t depthStencil = 0x60000000;
    constexpr std::uint64_t stencil = 0x60800000;
    DepthSurfaceView(context, {depth32, 0, {384, 384}, VK_FORMAT_D32_SFLOAT, 1.0f, 0});
    DepthSurfaceView(context, {depth16, 0, {256, 256}, VK_FORMAT_D16_UNORM, 1.0f, 0});
    DepthSurfaceView(context, {depthStencil, stencil, {320, 180}, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0});

    Require(lookup(context, {depth32, FormatR32Float, 384, 384}) != nullptr, "an R32F view of a D32 surface's own extent must sample its depth plane");
    Require(lookup(context, {depth16, FormatR16Unorm, 256, 256}) != nullptr, "an R16 view of a D16 surface's own extent must sample its depth plane");
    Require(lookup(context, {depth32, FormatR32Uint, 384, 384}) != nullptr, "a 32-bit raw depth bits view of a D32 surface must sample its depth plane");
    Require(lookup(context, {depth16, FormatR16Uint, 256, 256}) != nullptr, "a 16-bit raw depth bits view of a D16 surface must sample its depth plane");

    Require(lookup(context, {depth32, FormatR32Float, 192, 192}) == nullptr, "a view of another extent over a depth surface must be read as reused memory");
    Require(lookup(context, {depth32, FormatR11G11B10Float, 384, 384}) == nullptr, "an R11G11B10 view of a D32 surface's own extent must be read as reused memory");
    Require(lookup(context, {depth32, FormatR32Float, 512, 512, TileDepth64KB, Type2DArray, 5}) == nullptr, "a 2D array view of another extent over a depth surface must be read as reused memory");
    Require(lookup(context, {depth32, FormatR32Uint, 384, 384, TileRenderTarget64KB}) == nullptr, "an R32 uint view without a depth layout must be read as reused memory");
    Require(lookup(context, {depth16, FormatR32Float, 256, 256}) == nullptr, "an R32F view of a D16 surface's own extent must be read as reused memory");
    Require(lookup(context, {depth32, FormatR32Float, 384, 384, TileDepth64KB, Type2D, 0, 0, 0, 4}) != nullptr, "the first level of a mipmapped R32F view of a D32 surface's own extent must sample its depth plane");
    Require(lookup(context, {depth32, FormatR32Float, 384, 384, TileDepth64KB, Type2D, 0, 1, 1, 4}) == nullptr, "a view that starts past the first level of a D32 surface's own extent must be read as reused memory");

    Require(lookup(context, {stencil, FormatR8Uint, 320, 180}) != nullptr, "an 8-bit view of a stencil plane's own extent must sample the stencil plane");
    Require(lookup(context, {stencil, FormatR8G8B8A8Unorm, 320, 180, TileRenderTarget64KB}) == nullptr, "an RGBA8 view of a stencil plane's own extent must be read as reused memory");
    Require(lookup(context, {stencil, FormatR32Float, 320, 180}) == nullptr, "an R32F view of a stencil plane's own extent must be read as reused memory");

    const auto storageAliasesDepth = [&](const Context& owner, const View& view) {
        const auto words = tsharp(view);
        return DepthSurfaceAt(owner, words, DecodeTextureResource(words));
    };
    Require(storageAliasesDepth(context, {depth32, FormatR32Float, 384, 384}), "storage access to the actual D32 plane must remain rejected");
    Require(storageAliasesDepth(context, {depth16, FormatR16Uint, 256, 256}), "raw D16 storage access must remain rejected");
    Require(!storageAliasesDepth(context, {depth32, FormatR32Float, 128, 128}), "temporary memory reused at a different extent is not a depth storage alias");
    Require(!storageAliasesDepth(context, {depth32, FormatR11G11B10Float, 384, 384}), "temporary memory reused for a color format is not a depth storage alias");
    Require(!storageAliasesDepth(context, {depth32, FormatR32Uint, 384, 384, TileRenderTarget64KB}), "raw integer color memory without a depth layout is not a depth storage alias");
    auto otherDevice = context;
    static int otherDeviceTag = 0;
    otherDevice.device = reinterpret_cast<VkDevice>(&otherDeviceTag);
    Require(!storageAliasesDepth(otherDevice, {depth32, FormatR32Float, 384, 384}), "a depth surface on another device must not block a storage lookup");

    constexpr std::uint64_t stencil16 = 0x60000000;
    DepthSurfaceView(context, {depth16, stencil16, {128, 128}, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0});
    Require(!storageAliasesDepth(context, {depth16, FormatR16Unorm, 256, 256}), "an older depth extent at the same address must not override the newest surface");
    Require(storageAliasesDepth(context, {depth16, FormatR16Unorm, 128, 128}), "the newest depth extent must still reject actual storage access");
    Require(storageAliasesDepth(context, {stencil16, FormatR8Uint, 128, 128}), "storage access to the actual stencil plane must remain rejected");
    Require(!storageAliasesDepth(context, {stencil16, FormatR11G11B10Float, 128, 128}), "a stencil address reused for color is not a stencil storage alias");

    constexpr std::uint64_t shared = 0x70000000;
    constexpr std::uint64_t stencilA = 0x71000000;
    constexpr std::uint64_t stencilB = 0x72000000;
    constexpr std::uint64_t otherDepth = 0x73000000;
    const auto pairing = [&](std::uint64_t depth, std::uint64_t stencil) {
        const auto before = createdImages.size();
        DepthSurfaceView(context, {depth, stencil, {256, 256}, VK_FORMAT_D32_SFLOAT_S8_UINT, 1.0f, 0});
        return createdImages.size() != before ? createdImages[before] : VK_NULL_HANDLE;
    };
    const auto withA = pairing(shared, stencilA);
    imageCopies.clear();
    const auto withB = pairing(shared, stencilB);
    Require(withA != VK_NULL_HANDLE && withB != VK_NULL_HANDLE && withA != withB, "each depth/stencil pairing must have its own image");
    Require(imageCopies.size() == 1 && imageCopies[0] == std::make_tuple(withA, withB, static_cast<VkImageAspectFlags>(VK_IMAGE_ASPECT_DEPTH_BIT)), "a depth plane paired with another stencil plane must carry its depth over");
    imageCopies.clear();
    pairing(shared, stencilB);
    Require(imageCopies.empty(), "drawing again with the same pairing must not copy");
    pairing(shared, stencilA);
    Require(imageCopies.size() == 1 && imageCopies[0] == std::make_tuple(withB, withA, static_cast<VkImageAspectFlags>(VK_IMAGE_ASPECT_DEPTH_BIT)), "returning to the first pairing must carry the depth written through the second");
    imageCopies.clear();
    const auto otherWithA = pairing(otherDepth, stencilA);
    Require(imageCopies.size() == 1 && imageCopies[0] == std::make_tuple(withA, otherWithA, static_cast<VkImageAspectFlags>(VK_IMAGE_ASPECT_STENCIL_BIT)), "a stencil plane paired with another depth plane must carry its stencil over");
    {
        constexpr std::uint64_t arrayBase = 0x30000000;
        constexpr std::uint64_t htile = 0x31000000;
        constexpr VkExtent2D extent{1024, 512};
        const auto sliceHtile = HtileMetadataBytes(extent);
        DepthTarget first{arrayBase, 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
        first.htileAddress = htile;
        DepthTarget second{arrayBase + DepthSliceBytes(extent, 4u), 0, extent, VK_FORMAT_D32_SFLOAT, 1.0f, 0};
        second.htileAddress = htile + sliceHtile;
        DepthSurfaceView(context, first);
        const auto firstImage = lastImage;
        DepthSurfaceView(context, second);
        const auto secondImage = lastImage;
        const auto clearsAfter = [&](std::size_t bytes) {
            clearedImages.clear();
            NoteHtileDepthClear(htile, static_cast<std::size_t>(bytes));
            DepthSurfaceView(context, first);
            DepthSurfaceView(context, second);
            return clearedImages;
        };
        Require(clearsAfter(sliceHtile) == std::vector<VkImage>{firstImage}, "an HTILE clear of the first slice must clear that slice alone");
        Require(clearsAfter(2u * sliceHtile) == std::vector<VkImage>{firstImage, secondImage}, "an HTILE clear over both slices must clear both");
    }
    TestRetiredSurfaceRelease(context);
    TestLayeredSurfaceAllocation(context);
    TestLookupsFollowSurfaceLifetime(context);
    TestDisplacedSurfaceRelease(context);

    ClearDepthSurfaces(context.device);
}

bool CountsTestAllocations() {
#if defined(__GLIBC__) || defined(APS5_AGC_ALLOCATION_COUNT)
    return true;
#else
    return false;
#endif
}

void BeginTestAllocationCount() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    BeginAllocationCount_nid_no_patch();
#elif defined(__GLIBC__)
    countedAllocations = 0;
    countingAllocations = true;
#endif
}

std::size_t EndTestAllocationCount() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    return EndAllocationCount_nid_no_patch();
#elif defined(__GLIBC__)
    countingAllocations = false;
    return countedAllocations;
#else
    return 0;
#endif
}

#ifdef __GLIBC__
void* operator new(std::size_t bytes) {
    if (countingAllocations) ++countedAllocations;
    if (auto* allocation = std::malloc(bytes == 0 ? 1 : bytes)) return allocation;
    throw std::bad_alloc();
}

void* operator new(std::size_t bytes, const std::nothrow_t&) noexcept {
    try {
        return ::operator new(bytes);
    } catch (...) {
        return nullptr;
    }
}

void operator delete(void* allocation) noexcept { std::free(allocation); }
void operator delete(void* allocation, std::size_t) noexcept { std::free(allocation); }
void operator delete(void* allocation, const std::nothrow_t&) noexcept { std::free(allocation); }
#endif
