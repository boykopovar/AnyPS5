#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <new>
#include <span>
#include <vector>

namespace {
thread_local bool failNextAllocation = false;
}

void* operator new(std::size_t size) {
    if (failNextAllocation) {
        failNextAllocation = false;
        throw std::bad_alloc();
    }
    if (void* memory = std::malloc(size == 0 ? 1 : size)) return memory;
    throw std::bad_alloc();
}

void* operator new[](std::size_t size) { return ::operator new(size); }
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete[](void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }
void operator delete[](void* memory, std::size_t) noexcept { std::free(memory); }
void* operator new(std::size_t size, const std::nothrow_t&) noexcept { return std::malloc(size == 0 ? 1 : size); }
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept { return std::malloc(size == 0 ? 1 : size); }
void operator delete(void* memory, const std::nothrow_t&) noexcept { std::free(memory); }
void operator delete[](void* memory, const std::nothrow_t&) noexcept { std::free(memory); }

namespace {
using namespace AgcDriver::Graphics;

struct VulkanObjects {
    std::uintptr_t next = 1;
    std::uint32_t layouts = 0;
    std::uint32_t pools = 0;
    std::uint32_t createdLayouts = 0;
    std::uint32_t createdPools = 0;
    bool failAfterLayout = false;
    bool failAfterPool = false;
    bool rejectChainPool = false;
    std::uint32_t rejectedChainPools = 0u;
    std::array<bool, 32> poolUsed{};
} objects;

void RequireTest(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

VKAPI_ATTR VkResult VKAPI_CALL CreateLayout(VkDevice, const VkDescriptorSetLayoutCreateInfo*, const VkAllocationCallbacks*, VkDescriptorSetLayout* layout) {
    *layout = reinterpret_cast<VkDescriptorSetLayout>(objects.next++);
    ++objects.layouts;
    ++objects.createdLayouts;
    failNextAllocation = objects.failAfterLayout;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL DestroyLayout(VkDevice, VkDescriptorSetLayout, const VkAllocationCallbacks*) {
    RequireTest(objects.layouts != 0, "layout destroyed twice");
    --objects.layouts;
}

VKAPI_ATTR VkResult VKAPI_CALL CreatePool(VkDevice, const VkDescriptorPoolCreateInfo* info, const VkAllocationCallbacks*, VkDescriptorPool* pool) {
    if (objects.rejectChainPool && info->maxSets > 1u) {
        ++objects.rejectedChainPools;
        return VK_ERROR_FRAGMENTATION;
    }
    RequireTest(objects.next < objects.poolUsed.size(), "mock pool capacity exceeded");
    *pool = reinterpret_cast<VkDescriptorPool>(objects.next++);
    ++objects.pools;
    ++objects.createdPools;
    failNextAllocation = objects.failAfterPool;
    return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL DestroyPool(VkDevice, VkDescriptorPool, const VkAllocationCallbacks*) {
    RequireTest(objects.pools != 0, "pool destroyed twice");
    --objects.pools;
}

VKAPI_ATTR VkResult VKAPI_CALL AllocateSets(VkDevice, const VkDescriptorSetAllocateInfo* info, VkDescriptorSet* set) {
    auto& used = objects.poolUsed.at(reinterpret_cast<std::uintptr_t>(info->descriptorPool));
    if (used) return VK_ERROR_OUT_OF_POOL_MEMORY;
    used = true;
    *set = reinterpret_cast<VkDescriptorSet>(objects.next++);
    return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL ResetPool(VkDevice, VkDescriptorPool pool, VkDescriptorPoolResetFlags) {
    objects.poolUsed.at(reinterpret_cast<std::uintptr_t>(pool)) = false;
    return VK_SUCCESS;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL Resolve(VkDevice, const char* name) {
    if (std::strcmp(name, "vkCreateDescriptorSetLayout") == 0) return reinterpret_cast<PFN_vkVoidFunction>(CreateLayout);
    if (std::strcmp(name, "vkDestroyDescriptorSetLayout") == 0) return reinterpret_cast<PFN_vkVoidFunction>(DestroyLayout);
    if (std::strcmp(name, "vkCreateDescriptorPool") == 0) return reinterpret_cast<PFN_vkVoidFunction>(CreatePool);
    if (std::strcmp(name, "vkDestroyDescriptorPool") == 0) return reinterpret_cast<PFN_vkVoidFunction>(DestroyPool);
    if (std::strcmp(name, "vkAllocateDescriptorSets") == 0) return reinterpret_cast<PFN_vkVoidFunction>(AllocateSets);
    if (std::strcmp(name, "vkResetDescriptorPool") == 0) return reinterpret_cast<PFN_vkVoidFunction>(ResetPool);
    return nullptr;
}

Context TestContext() {
    Context context{};
    context.deviceProc = Resolve;
    context.limits.maxPerStageResources = 128;
    context.limits.maxPerStageDescriptorStorageBuffers = 128;
    context.limits.maxDescriptorSetStorageBuffers = 4096;
    context.storageBufferUpdateAfterBind = true;
    context.descriptorIndexingLimits.maxPerStageDescriptorUpdateAfterBindStorageBuffers = 128;
    context.descriptorIndexingLimits.maxPerStageUpdateAfterBindResources = 128;
    context.descriptorIndexingLimits.maxDescriptorSetUpdateAfterBindStorageBuffers = 4096;
    return context;
}

const VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
const std::array<std::uint32_t, 4> key{binding.binding, binding.descriptorType, binding.descriptorCount, binding.stageFlags};
const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1};

bool LayoutFailure(bool updateAfterBind) {
    objects = {};
    bool failed = false;
    {
        DescriptorCache cache(TestContext());
        objects.failAfterLayout = true;
        try {
            cache.Layout(key, std::span(&binding, 1), updateAfterBind);
        } catch (const std::bad_alloc&) {
            failed = true;
        }
        failNextAllocation = false;
        objects.failAfterLayout = false;
        RequireTest(failed && objects.createdLayouts == 1, "layout publication failure was not exercised");
        const auto layout = cache.Layout(key, std::span(&binding, 1), updateAfterBind);
        RequireTest(layout != VK_NULL_HANDLE && objects.createdLayouts == 2, "layout creation did not recover");
        RequireTest(cache.Layout(key, std::span(&binding, 1), updateAfterBind) == layout && objects.createdLayouts == 2, "layout cache hit created another object");
    }
    std::printf("layout updateAfterBind=%d: unowned=%u\n", updateAfterBind, objects.layouts);
    return objects.layouts == 0;
}

bool PoolFailure(bool updateAfterBind, bool grow) {
    objects = {};
    {
        DescriptorCache cache(TestContext());
        const auto layout = cache.Layout(key, std::span(&binding, 1), updateAfterBind);
        DescriptorCache::SetAllocation first{};
        if (grow) first = cache.Allocate(layout, std::span(&size, 1), updateAfterBind);
        objects.failAfterPool = true;
        DescriptorCache::SetAllocation allocation{};
        try {
            allocation = cache.Allocate(layout, std::span(&size, 1), updateAfterBind);
        } catch (const std::bad_alloc&) {
        }
        failNextAllocation = false;
        objects.failAfterPool = false;
        RequireTest(objects.createdPools == (grow ? 2u : 1u), "pool publication path was not exercised");
        if (allocation.set != VK_NULL_HANDLE) cache.Free(allocation);
        if (grow) cache.Free(first);
        const auto recovered = cache.Allocate(layout, std::span(&size, 1), updateAfterBind);
        RequireTest(recovered.set != VK_NULL_HANDLE, "pool allocation did not recover");
        cache.Free(recovered);
    }
    std::printf("pool updateAfterBind=%d grow=%d: unowned=%u\n", updateAfterBind, grow, objects.pools);
    return objects.layouts == 0 && objects.pools == 0;
}

bool PoolLimits() {
    objects = {};
    {
        auto context = TestContext();
        context.limits.maxDescriptorSetStorageBuffers = 4;
        context.descriptorIndexingLimits.maxDescriptorSetUpdateAfterBindStorageBuffers = 2;
        context.limits.maxDescriptorSetSampledImages = context.limits.maxPerStageDescriptorSampledImages = 1;
        context.limits.maxDescriptorSetStorageImages = context.limits.maxPerStageDescriptorStorageImages = 1;
        context.limits.maxDescriptorSetSamplers = context.limits.maxPerStageDescriptorSamplers = 1;
        context.descriptorIndexingLimits.maxDescriptorSetUpdateAfterBindSampledImages = context.descriptorIndexingLimits.maxPerStageDescriptorUpdateAfterBindSampledImages = 4;
        context.descriptorIndexingLimits.maxDescriptorSetUpdateAfterBindStorageImages = context.descriptorIndexingLimits.maxPerStageDescriptorUpdateAfterBindStorageImages = 4;
        context.descriptorIndexingLimits.maxDescriptorSetUpdateAfterBindSamplers = context.descriptorIndexingLimits.maxPerStageDescriptorUpdateAfterBindSamplers = 4;
        DescriptorCache cache(context);
        for (const auto type : {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLER}) {
            const VkDescriptorSetLayoutBinding binding{0, type, 3, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
            const std::array<std::uint32_t, 4> key{binding.binding, binding.descriptorType, binding.descriptorCount, binding.stageFlags};
            const VkDescriptorPoolSize size{type, 3};
            const auto layout = cache.Layout(key, std::span(&binding, 1), true);
            const auto allocated = cache.Allocate(layout, std::span(&size, 1), true);
            RequireTest(allocated.set != VK_NULL_HANDLE, "pool rejected the limit its layout accepted");
            cache.Free(allocated);
        }
    }
    return objects.layouts == 0 && objects.pools == 0;
}

bool LayoutBindingFlags() {
    objects = {};
    {
        DescriptorCache cache(TestContext());
        const std::array<VkDescriptorSetLayoutBinding, 2> bindings{{binding, {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}}};
        const std::array<std::uint32_t, 8> tableKey{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2, VK_SHADER_STAGE_COMPUTE_BIT};
        const std::array<VkDescriptorBindingFlags, 2> flags{0, VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT};
        const auto table = cache.Layout(tableKey, bindings, false, flags);
        const auto plain = cache.Layout(key, std::span(&binding, 1), true);
        const auto tableFlags = cache.BindingFlags(table);
        const auto plainFlags = cache.BindingFlags(plain);
        RequireTest(tableFlags.has_value() && *tableFlags == std::vector<VkDescriptorBindingFlags>(flags.begin(), flags.end()), "a layout did not report the binding flags it was created with");
        RequireTest(plainFlags.has_value() && *plainFlags == std::vector<VkDescriptorBindingFlags>{VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT}, "a layout created without flags did not report its update-after-bind default");
        RequireTest(!cache.BindingFlags(reinterpret_cast<VkDescriptorSetLayout>(std::uintptr_t{0x7777})).has_value(), "a layout the cache never made reported binding flags");
    }
    std::printf("binding flags: unowned=%u\n", objects.layouts);
    return objects.layouts == 0;
}

bool KeptSetFailure() {
    objects = {};
    {
        auto context = TestContext();
        context.limits.maxDescriptorSetStorageBuffers = 8192;
        DescriptorCache cache(context);
        const auto layout = cache.Layout(key, std::span(&binding, 1));
        const VkDescriptorPoolSize large{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 5000};
        const auto allocation = cache.Allocate(layout, std::span(&large, 1));
        RequireTest(allocation.set != VK_NULL_HANDLE && allocation.layout == layout && objects.pools == 1, "a set beyond the chain pool sizes did not get a dedicated pool");
        const auto previous = std::set_terminate([] {
            std::fputs("failed to recover from a dedicated set allocation failure\n", stderr);
            std::_Exit(EXIT_FAILURE);
        });
        failNextAllocation = true;
        cache.Free(allocation);
        const bool injected = !failNextAllocation;
        failNextAllocation = false;
        std::set_terminate(previous);
        RequireTest(injected && objects.pools == 0 && cache.Counters().keptSets == 0, "a dedicated pool whose kept-set copy failed to allocate was kept or not destroyed");
        const auto again = cache.Allocate(layout, std::span(&large, 1));
        RequireTest(again.set != VK_NULL_HANDLE && objects.createdPools == 2, "a dedicated pool was not created again after a failed kept-set copy");
        cache.Free(again);
        RequireTest(objects.pools == 1 && cache.Counters().keptSets == 1, "a dedicated pool was not kept once its copy could allocate");
    }
    std::printf("kept set: unowned=%u\n", objects.pools);
    return objects.layouts == 0 && objects.pools == 0;
}
}

int main() {
    int failures = PoolLimits() ? 0 : 1;
    objects = {};
    {
        DescriptorCache cache(TestContext());
        const auto layout = cache.Layout(key, std::span(&binding, 1), true);
        objects.rejectChainPool = true;
        const auto allocation = cache.Allocate(layout, std::span(&size, 1), true);
        RequireTest(objects.rejectedChainPools != 0u && allocation.set != VK_NULL_HANDLE && cache.Counters().dedicatedPools == 1u, "an update-after-bind pool under pressure did not allocate the exact set");
        cache.Free(allocation);
        const auto created = objects.createdPools;
        const auto reused = cache.Allocate(layout, std::span(&size, 1), true);
        RequireTest(reused.set == allocation.set && cache.Counters().reusedSets == 1u && objects.createdPools == created, "an update-after-bind pool under pressure destroyed a kept set that matched instead of reusing it");
        cache.Free(reused);
    }
    RequireTest(objects.layouts == 0u && objects.pools == 0u, "the fallback pool was leaked");
    for (const bool updateAfterBind : {false, true}) {
        if (!LayoutFailure(updateAfterBind)) ++failures;
        for (const bool grow : {false, true}) if (!PoolFailure(updateAfterBind, grow)) ++failures;
    }
    if (!KeptSetFailure()) ++failures;
    if (!LayoutBindingFlags()) ++failures;
    return failures == 0 ? 0 : 1;
}
