#include "prx/libSceAgcDriver/Graphics/include/DescriptorHeap.hpp"
#include "AllocationCounter.hpp"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace {

using AgcDriver::Graphics::Context;
using AgcDriver::Graphics::DescriptorHeap;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

VKAPI_ATTR VkResult VKAPI_CALL CreatePool(VkDevice, const VkDescriptorPoolCreateInfo*, const VkAllocationCallbacks*, VkDescriptorPool* pool) {
    *pool = reinterpret_cast<VkDescriptorPool>(static_cast<std::uintptr_t>(0x100u));
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL CreateSampler(VkDevice, const VkSamplerCreateInfo*, const VkAllocationCallbacks*, VkSampler* sampler) {
    *sampler = reinterpret_cast<VkSampler>(static_cast<std::uintptr_t>(0x101u));
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL CreateLayout(VkDevice, const VkDescriptorSetLayoutCreateInfo*, const VkAllocationCallbacks*, VkDescriptorSetLayout* layout) {
    *layout = reinterpret_cast<VkDescriptorSetLayout>(static_cast<std::uintptr_t>(0x102u));
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL AllocateSets(VkDevice, const VkDescriptorSetAllocateInfo*, VkDescriptorSet* set) {
    *set = reinterpret_cast<VkDescriptorSet>(static_cast<std::uintptr_t>(0x103u));
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL UpdateSets(VkDevice, std::uint32_t, const VkWriteDescriptorSet*, std::uint32_t, const VkCopyDescriptorSet*) {}

bool layoutSupported = true;

VKAPI_ATTR void VKAPI_CALL LayoutSupport(VkDevice, const VkDescriptorSetLayoutCreateInfo* info, VkDescriptorSetLayoutSupport* support) {
    support->supported = layoutSupported && info->flags == DescriptorHeap::LayoutFlags && info->pBindings[1].descriptorCount == 16u ? VK_TRUE : VK_FALSE;
}

VKAPI_ATTR void VKAPI_CALL DestroyPool(VkDevice, VkDescriptorPool, const VkAllocationCallbacks*) {}

VKAPI_ATTR void VKAPI_CALL DestroySampler(VkDevice, VkSampler, const VkAllocationCallbacks*) {}

VKAPI_ATTR void VKAPI_CALL DestroyLayout(VkDevice, VkDescriptorSetLayout, const VkAllocationCallbacks*) {}

PFN_vkVoidFunction VKAPI_CALL Resolve(VkDevice, const char* name) {
    if (std::strcmp(name, "vkCreateDescriptorPool") == 0) return reinterpret_cast<PFN_vkVoidFunction>(CreatePool);
    if (std::strcmp(name, "vkCreateSampler") == 0) return reinterpret_cast<PFN_vkVoidFunction>(CreateSampler);
    if (std::strcmp(name, "vkCreateDescriptorSetLayout") == 0) return reinterpret_cast<PFN_vkVoidFunction>(CreateLayout);
    if (std::strcmp(name, "vkAllocateDescriptorSets") == 0) return reinterpret_cast<PFN_vkVoidFunction>(AllocateSets);
    if (std::strcmp(name, "vkUpdateDescriptorSets") == 0) return reinterpret_cast<PFN_vkVoidFunction>(UpdateSets);
    if (std::strcmp(name, "vkGetDescriptorSetLayoutSupport") == 0) return reinterpret_cast<PFN_vkVoidFunction>(LayoutSupport);
    if (std::strcmp(name, "vkDestroyDescriptorPool") == 0) return reinterpret_cast<PFN_vkVoidFunction>(DestroyPool);
    if (std::strcmp(name, "vkDestroySampler") == 0) return reinterpret_cast<PFN_vkVoidFunction>(DestroySampler);
    if (std::strcmp(name, "vkDestroyDescriptorSetLayout") == 0) return reinterpret_cast<PFN_vkVoidFunction>(DestroyLayout);
    return nullptr;
}

VkSampler SamplerAt(std::uintptr_t value) {
    return reinterpret_cast<VkSampler>(value);
}

Context MakeContext() {
    Context context{};
    context.device = reinterpret_cast<VkDevice>(static_cast<std::uintptr_t>(0x200u));
    context.deviceProc = Resolve;
    context.nullDescriptors = true;
    return context;
}

void Refuse(int line, const char* message) {
    std::fprintf(stderr, "FAIL: line %d: %s\n", line, message);
    std::fflush(stderr);
}

void CheckReleaseBuildsNoMessage(const Context& context) {
    DescriptorHeap heap(context, {8u, 8u, 8u});
    const auto first = heap.AllocateSampler(SamplerAt(0x300u));
    const auto second = heap.AllocateSampler(SamplerAt(0x301u));
    heap.Release(DescriptorHeap::Array::Samplers, first, 1u);
    BeginAllocationCount_nid_no_patch();
    heap.Release(DescriptorHeap::Array::Samplers, second, 2u);
    const auto allocations = EndAllocationCount_nid_no_patch();
    if (allocations != 0u) {
        char text[160];
        std::snprintf(text, sizeof(text), "a sampler release that passes its check allocated %zu times", allocations);
        Require(false, text);
    }
}

void CheckReleaseMessage(const Context& context) {
    DescriptorHeap heap(context, {8u, 8u, 8u});
    const auto slot = heap.AllocateSampler(SamplerAt(0x310u));
    heap.Release(DescriptorHeap::Array::Samplers, slot, 1u);
    try {
        heap.Release(DescriptorHeap::Array::Samplers, slot, 2u);
    } catch (const std::runtime_error& error) {
        Require(std::strcmp(error.what(), "AGC graphics: released a sampler slot of the descriptor heap that is not live in that generation") == 0, error.what());
        return;
    }
    Require(false, "a second release of the same slot must be refused");
}

void CheckGrowthMessage(const Context& context) {
    DescriptorHeap heap(context, {4u, 4u, 4u});
    for (std::uintptr_t index = 0; index < 3u; ++index) heap.AllocateSampler(SamplerAt(0x320u + index));
    try {
        heap.AllocateSampler(SamplerAt(0x330u));
    } catch (const std::runtime_error& error) {
        Require(std::strcmp(error.what(), "AGC graphics: the descriptor heap has no free sampler slot: 4 are live or retiring") == 0, error.what());
        return;
    }
    Require(false, "a sampler allocation past the heap capacity must be refused");
}

void CheckViewMessage(const Context& context) {
    DescriptorHeap heap(context, {8u, 8u, 8u});
    for (std::uint32_t index = 1; index <= DescriptorHeap::MaxViews; ++index) heap.Layout(index);
    try {
        heap.Layout(DescriptorHeap::MaxViews + 1u);
    } catch (const std::runtime_error& error) {
        Require(std::strcmp(error.what(), "AGC graphics: the descriptor heap has a view for every one of 16 stage combinations") == 0, error.what());
        return;
    }
    Require(false, "a seventeenth descriptor heap view must be refused");
}

void CheckLayoutSupport(const Context& context) {
    Require(DescriptorHeap::SupportsLayout(context, {8u, 16u, 8u}, VK_SHADER_STAGE_COMPUTE_BIT), "the heap layout the device supports was refused");
    layoutSupported = false;
    Require(!DescriptorHeap::SupportsLayout(context, {8u, 16u, 8u}, VK_SHADER_STAGE_COMPUTE_BIT), "a heap layout the device does not support was accepted");
}

}

int main() {
    const auto context = MakeContext();
    try {
        CheckReleaseBuildsNoMessage(context);
        CheckReleaseMessage(context);
        CheckGrowthMessage(context);
        CheckViewMessage(context);
        CheckLayoutSupport(context);
    } catch (const std::exception& error) {
        Refuse(__LINE__, error.what());
        return 1;
    }
    std::printf("descriptor heap failure messages: passed\n");
    return 0;
}
