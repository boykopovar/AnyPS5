#include "prx/libSceAgcDriver/Graphics/include/DescriptorValidation.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include <algorithm>
#include <map>
#include <stdexcept>
#include <utility>

namespace AgcDriver::Graphics {

std::string DescriptorLimitError(std::string_view description, std::uint64_t required, std::uint64_t limit) {
    return std::string(description) + ": required " + std::to_string(required) + ", device limit " + std::to_string(limit);
}

std::uint32_t UpdateAfterBindPoolLimit(std::uint32_t regular, std::uint32_t updateAfterBind) {
    return std::max(regular, updateAfterBind);
}

// docs/dev/debt/libSceAgcDriver.md#descriptor-set-layout-storage-buffer-capacity
void ValidateDescriptorLayout(const Context& context, std::span<const VkDescriptorSetLayoutBinding> bindings, bool updateAfterBind) {
    const auto& indexed = context.descriptorIndexingLimits;
    const bool storageUpdateAfterBind = updateAfterBind && context.storageBufferUpdateAfterBind;
    const auto pooled = [](bool pool, std::uint32_t regular, std::uint32_t inPool) { return pool ? UpdateAfterBindPoolLimit(regular, inPool) : regular; };
    const auto maxStageResources = updateAfterBind ? indexed.maxPerStageUpdateAfterBindResources : context.limits.maxPerStageResources;
    const auto maxStageStorageBuffers = pooled(storageUpdateAfterBind, context.limits.maxPerStageDescriptorStorageBuffers, indexed.maxPerStageDescriptorUpdateAfterBindStorageBuffers);
    const auto maxStageSampledImages = pooled(updateAfterBind, context.limits.maxPerStageDescriptorSampledImages, indexed.maxPerStageDescriptorUpdateAfterBindSampledImages);
    const auto maxStageSamplers = pooled(updateAfterBind, context.limits.maxPerStageDescriptorSamplers, indexed.maxPerStageDescriptorUpdateAfterBindSamplers);
    const auto maxStageStorageImages = pooled(updateAfterBind, context.limits.maxPerStageDescriptorStorageImages, indexed.maxPerStageDescriptorUpdateAfterBindStorageImages);
    const auto maxSetStorageBuffers = pooled(storageUpdateAfterBind, context.limits.maxDescriptorSetStorageBuffers, indexed.maxDescriptorSetUpdateAfterBindStorageBuffers);
    const auto maxSetSampledImages = pooled(updateAfterBind, context.limits.maxDescriptorSetSampledImages, indexed.maxDescriptorSetUpdateAfterBindSampledImages);
    const auto maxSetSamplers = pooled(updateAfterBind, context.limits.maxDescriptorSetSamplers, indexed.maxDescriptorSetUpdateAfterBindSamplers);
    const auto maxSetStorageImages = pooled(updateAfterBind, context.limits.maxDescriptorSetStorageImages, indexed.maxDescriptorSetUpdateAfterBindStorageImages);
    std::map<VkDescriptorType, std::uint64_t> heapTotals;
    std::map<std::pair<VkShaderStageFlags, VkDescriptorType>, std::uint64_t> stageTotals;
    std::map<VkShaderStageFlags, std::uint64_t> stageResources;
    for (const auto& layout : bindings) {
        heapTotals[layout.descriptorType] += layout.descriptorCount;
        for (std::uint32_t bit = 0u; bit < 32u; ++bit) {
            const auto stage = VkShaderStageFlags{1u} << bit;
            if ((layout.stageFlags & stage) == 0u) continue;
            const auto count = stageTotals[{stage, layout.descriptorType}] += layout.descriptorCount;
            const auto all = stageResources[stage] += layout.descriptorType == VK_DESCRIPTOR_TYPE_SAMPLER ? 0u : layout.descriptorCount;
            Require(all <= maxStageResources, "typed heaps exceed per-stage resource capacity");
            if (layout.descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER && count > maxStageStorageBuffers) throw std::runtime_error(DescriptorLimitError("typed heaps exceed per-stage storage buffer capacity", count, maxStageStorageBuffers));
            if (layout.descriptorType == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE) Require(count <= maxStageSampledImages, "typed heaps exceed per-stage sampled image capacity");
            if (layout.descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE) Require(count <= maxStageStorageImages, "typed heaps exceed per-stage storage image capacity");
            if (layout.descriptorType == VK_DESCRIPTOR_TYPE_SAMPLER && count > maxStageSamplers) throw std::runtime_error(DescriptorLimitError("typed heaps exceed per-stage sampler capacity", count, maxStageSamplers));
        }
    }
    if (heapTotals[VK_DESCRIPTOR_TYPE_STORAGE_BUFFER] > maxSetStorageBuffers) throw std::runtime_error(DescriptorLimitError("typed heaps exceed descriptor set storage buffer capacity", heapTotals[VK_DESCRIPTOR_TYPE_STORAGE_BUFFER], maxSetStorageBuffers));
    Require(heapTotals[VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE] <= maxSetSampledImages && heapTotals[VK_DESCRIPTOR_TYPE_STORAGE_IMAGE] <= maxSetStorageImages, "typed heaps exceed descriptor set capacity");
    if (heapTotals[VK_DESCRIPTOR_TYPE_SAMPLER] > maxSetSamplers) throw std::runtime_error(DescriptorLimitError("typed heaps exceed descriptor set sampler capacity", heapTotals[VK_DESCRIPTOR_TYPE_SAMPLER], maxSetSamplers));
}

}
