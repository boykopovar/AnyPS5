#include "prx/libSceAgcDriver/Graphics/include/DescriptorHeap.hpp"
#include "BindlessImageAbi.hpp"
#include "RuntimeAbi.hpp"
#include <algorithm>
#include <string>
#include <vector>

namespace AgcDriver::Graphics {

namespace {

namespace Abi = ShaderRecompiler::BindlessImageAbi;
namespace Runtime = ShaderRecompiler::RuntimeAbi;

constexpr std::array<const char*, 3> ArrayNames{"sampler", "sampled image", "storage image"};
constexpr std::uint32_t ReservedStageResources = 1u << 12u;
constexpr std::uint32_t ReservedPoolDescriptors = 1u << 16u;
constexpr std::uint64_t PerDrawSets = 2u;
constexpr std::uint64_t SampledHeapElements = static_cast<std::uint64_t>(Runtime::FirstStorageImageBinding - Runtime::FirstImageBinding) * Runtime::SampledHeapCapacity;
constexpr std::uint64_t StorageHeapElements = static_cast<std::uint64_t>(static_cast<std::uint32_t>(Runtime::Binding::Samplers) - Runtime::FirstStorageImageBinding) * Runtime::StorageHeapCapacity;

static_assert(static_cast<std::uint32_t>(DescriptorHeap::Array::Samplers) == Abi::SamplerBinding);
static_assert(static_cast<std::uint32_t>(DescriptorHeap::Array::SampledImages) == Abi::SampledImageBinding);
static_assert(static_cast<std::uint32_t>(DescriptorHeap::Array::StorageImages) == Abi::StorageImageBinding);

struct HeapLayout {
    std::array<VkDescriptorSetLayoutBinding, std::tuple_size_v<DescriptorHeap::LayoutBindings>> bindings{};
    std::array<VkDescriptorBindingFlags, std::tuple_size_v<DescriptorHeap::LayoutBindings>> flags{};
    VkDescriptorSetLayoutBindingFlagsCreateInfo bindingFlags{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO};
    VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, &bindingFlags};

    HeapLayout(const DescriptorHeap::Capacities& capacities, VkShaderStageFlags stages) {
        const auto described = DescriptorHeap::Bindings(capacities, stages);
        for (std::size_t index = 0; index < described.size(); ++index) {
            bindings[index] = described[index].binding;
            flags[index] = described[index].flags;
        }
        bindingFlags.bindingCount = static_cast<std::uint32_t>(flags.size());
        bindingFlags.pBindingFlags = flags.data();
        info.flags = DescriptorHeap::LayoutFlags;
        info.bindingCount = static_cast<std::uint32_t>(bindings.size());
        info.pBindings = bindings.data();
    }
    HeapLayout(const HeapLayout&) = delete;
    HeapLayout& operator=(const HeapLayout&) = delete;
};

std::uint64_t Room(std::uint64_t limit, std::uint64_t reserve) {
    return limit > reserve ? limit - reserve : 0u;
}

}

DescriptorHeap::StageReservation DescriptorHeap::PerDrawReservation(const Context& context) {
    return {Runtime::SamplerHeapCapacity + std::uint64_t{context.samplerTableCapacity}, SampledHeapElements + context.imageTableCapacity, StorageHeapElements + StorageTableCapacity(context)};
}

DescriptorHeap::Capacities DescriptorHeap::DeviceCapacities(const Context& context) {
    const auto& limits = context.descriptorIndexingLimits;
    const auto own = PerDrawReservation(context);
    auto samplers = static_cast<std::uint32_t>(std::min({Room(limits.maxDescriptorSetUpdateAfterBindSamplers, own.samplers * PerDrawSets), Room(limits.maxPerStageDescriptorUpdateAfterBindSamplers, own.samplers), std::uint64_t{context.limits.maxSamplerAllocationCount}, std::uint64_t{Abi::SlotMask + 1u}}));
    auto storage = static_cast<std::uint32_t>(std::min({Room(limits.maxDescriptorSetUpdateAfterBindStorageImages, own.storageImages * PerDrawSets), Room(limits.maxPerStageDescriptorUpdateAfterBindStorageImages, own.storageImages), std::uint64_t{Abi::StorageImageSlots}}));
    const auto resources = Room(limits.maxPerStageUpdateAfterBindResources, std::uint64_t{storage} + own.sampledImages + own.storageImages + ReservedStageResources);
    auto sampled = static_cast<std::uint32_t>(std::min({Room(limits.maxDescriptorSetUpdateAfterBindSampledImages, own.sampledImages * PerDrawSets), Room(limits.maxPerStageDescriptorUpdateAfterBindSampledImages, own.sampledImages), std::uint64_t{Abi::SampledImageSlots}, resources}));
    if (limits.maxUpdateAfterBindDescriptorsInAllPools != 0u) {
        const std::uint64_t pooled = limits.maxUpdateAfterBindDescriptorsInAllPools > ReservedPoolDescriptors ? limits.maxUpdateAfterBindDescriptorsInAllPools - ReservedPoolDescriptors : 0u;
        const std::uint64_t perView = pooled / MaxViews;
        const std::uint64_t wanted = std::uint64_t{samplers} + storage + sampled + 1u;
        if (wanted > perView) {
            const auto share = [&](std::uint32_t count) { return static_cast<std::uint32_t>(std::uint64_t{count} * perView / wanted); };
            samplers = share(samplers);
            storage = share(storage);
            sampled = share(sampled);
        }
    }
    return {samplers, sampled, storage};
}

std::optional<std::string> DescriptorHeap::Unfit(const Capacities& capacities) {
    if (capacities.samplers > 1u && capacities.sampledImages > 1u && capacities.storageImages > 1u) return std::nullopt;
    return "room in the update-after-bind descriptor limits beside the per-draw arrays (" + std::to_string(capacities.samplers) + " samplers, " + std::to_string(capacities.sampledImages) + " sampled images, " + std::to_string(capacities.storageImages) + " storage images left for the heap)";
}

DescriptorHeap::LayoutBindings DescriptorHeap::Bindings(const Capacities& capacities, VkShaderStageFlags stages) {
    constexpr VkDescriptorBindingFlags arrayFlags = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
    return {{{{Abi::SamplerBinding, VK_DESCRIPTOR_TYPE_SAMPLER, capacities.samplers, stages, nullptr}, arrayFlags},
             {{Abi::SampledImageBinding, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, capacities.sampledImages, stages, nullptr}, arrayFlags},
             {{Abi::StorageImageBinding, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, capacities.storageImages, stages, nullptr}, arrayFlags},
             {{Abi::HeaderBinding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, stages, nullptr}, 0}}};
}

bool DescriptorHeap::SupportsLayout(const Context& context, const Capacities& capacities, VkShaderStageFlags stages) {
    const HeapLayout layout(capacities, stages);
    VkDescriptorSetLayoutSupport support{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_SUPPORT};
    context.Function<PFN_vkGetDescriptorSetLayoutSupport>("vkGetDescriptorSetLayoutSupport")(context.device, &layout.info, &support);
    return support.supported == VK_TRUE;
}

void DescriptorHeap::requireCapacities(const Capacities& capacities) {
    Require(capacities.samplers > 1u && capacities.sampledImages > 1u && capacities.storageImages > 1u, "the descriptor heap needs room for its null descriptors and one guest descriptor of each type");
    Require(capacities.sampledImages <= Abi::SlotMask + 1u && capacities.storageImages <= Abi::SlotMask + 1u && capacities.samplers <= Abi::SlotMask + 1u, "the descriptor heap is larger than a packed slot can name");
    Require(context.nullDescriptors, "the descriptor heap's null image descriptors need VK_EXT_robustness2 nullDescriptor");
    const std::uint64_t perSet = static_cast<std::uint64_t>(capacities.samplers) + capacities.sampledImages + capacities.storageImages + 1u;
    const auto poolLimit = context.descriptorIndexingLimits.maxUpdateAfterBindDescriptorsInAllPools;
    if (poolLimit != 0u) {
        Require(perSet <= poolLimit, "the descriptor heap's capacities exceed maxUpdateAfterBindDescriptorsInAllPools");
        maxViews = static_cast<std::uint32_t>(std::clamp<std::uint64_t>(poolLimit / perSet, 1u, MaxViews));
    }
    const std::array<std::pair<std::uint32_t, VkDescriptorType>, static_cast<std::size_t>(Array::Count)> types{{{capacities.samplers, VK_DESCRIPTOR_TYPE_SAMPLER}, {capacities.sampledImages, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE}, {capacities.storageImages, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE}}};
    for (std::size_t index = 0; index < arrays.size(); ++index) {
        arrays[index].capacity = types[index].first;
        arrays[index].type = types[index].second;
    }
}

DescriptorHeap::DescriptorHeap(const Context& context, Capacities capacities, LayoutsOnly) : context(context) {
    requireCapacities(capacities);
}

DescriptorHeap::DescriptorHeap(const Context& context, Capacities capacities) : context(context) {
    requireCapacities(capacities);
    try {
        std::array<VkDescriptorPoolSize, static_cast<std::size_t>(Array::Count) + 1u> sizes{};
        for (std::size_t index = 0; index < arrays.size(); ++index) sizes[index] = {arrays[index].type, arrays[index].capacity * maxViews};
        sizes.back() = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, maxViews};
        VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
        poolInfo.maxSets = maxViews;
        poolInfo.poolSizeCount = static_cast<std::uint32_t>(sizes.size());
        poolInfo.pPoolSizes = sizes.data();
        Check(context.Function<PFN_vkCreateDescriptorPool>("vkCreateDescriptorPool")(context.device, &poolInfo, nullptr, &pool), "vkCreateDescriptorPool descriptor heap");
        VkSamplerCreateInfo nullInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        nullInfo.magFilter = VK_FILTER_NEAREST;
        nullInfo.minFilter = VK_FILTER_NEAREST;
        nullInfo.addressModeU = nullInfo.addressModeV = nullInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        nullInfo.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
        Check(context.Function<PFN_vkCreateSampler>("vkCreateSampler")(context.device, &nullInfo, nullptr, &nullSampler), "vkCreateSampler descriptor heap null sampler");
        const std::array<VkDescriptorImageInfo, static_cast<std::size_t>(Array::Count)> nulls{{{nullSampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED}, {VK_NULL_HANDLE, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}, {VK_NULL_HANDLE, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_GENERAL}}};
        for (std::size_t index = 0; index < arrays.size(); ++index) {
            arrays[index].entries.push_back(nulls[index]);
            arrays[index].generations.push_back(0u);
            arrays[index].live.push_back(false);
        }
    } catch (...) {
        release();
        throw;
    }
}

DescriptorHeap::~DescriptorHeap() {
    release();
}

void DescriptorHeap::release() noexcept {
    if (pool != VK_NULL_HANDLE) context.Function<PFN_vkDestroyDescriptorPool>("vkDestroyDescriptorPool")(context.device, pool, nullptr);
    for (const auto& item : views) context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(context.device, item.layout, nullptr);
    if (emptyLayout != VK_NULL_HANDLE) context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(context.device, emptyLayout, nullptr);
    emptyLayout = VK_NULL_HANDLE;
    if (nullSampler != VK_NULL_HANDLE) context.Function<PFN_vkDestroySampler>("vkDestroySampler")(context.device, nullSampler, nullptr);
    pool = VK_NULL_HANDLE;
    views.clear();
    nullSampler = VK_NULL_HANDLE;
}

void DescriptorHeap::write(const View& target, Array array, std::uint32_t first, std::uint32_t count) {
    const auto& slots = arrays[static_cast<std::size_t>(array)];
    VkWriteDescriptorSet update{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    update.dstSet = target.set;
    update.dstBinding = static_cast<std::uint32_t>(array);
    update.dstArrayElement = first;
    update.descriptorCount = count;
    update.descriptorType = slots.type;
    update.pImageInfo = slots.entries.data() + first;
    context.Function<PFN_vkUpdateDescriptorSets>("vkUpdateDescriptorSets")(context.device, 1, &update, 0, nullptr);
}

void DescriptorHeap::writeHeader(const View& target) {
    if (header.buffer == VK_NULL_HANDLE) return;
    VkWriteDescriptorSet update{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    update.dstSet = target.set;
    update.dstBinding = Abi::HeaderBinding;
    update.descriptorCount = 1;
    update.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    update.pBufferInfo = &header;
    context.Function<PFN_vkUpdateDescriptorSets>("vkUpdateDescriptorSets")(context.device, 1, &update, 0, nullptr);
}

VkDescriptorSetLayout DescriptorHeap::createLayout(VkShaderStageFlags stages) {
    const HeapLayout described(Held(), stages);
    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    Check(context.Function<PFN_vkCreateDescriptorSetLayout>("vkCreateDescriptorSetLayout")(context.device, &described.info, nullptr, &layout), "vkCreateDescriptorSetLayout descriptor heap");
    return layout;
}

const DescriptorHeap::View& DescriptorHeap::view(VkShaderStageFlags stages) {
    for (const auto& item : views) {
        if (item.stages == stages) return item;
    }
    if (views.size() >= maxViews) Require(false, "the descriptor heap has a view for every one of " + std::to_string(maxViews) + " stage combinations");
    views.reserve(maxViews);
    if (pool == VK_NULL_HANDLE) {
        auto& added = views.emplace_back(View{stages, VK_NULL_HANDLE, VK_NULL_HANDLE});
        try {
            added.layout = createLayout(stages);
        } catch (...) {
            views.pop_back();
            throw;
        }
        return added;
    }
    std::vector<VkDescriptorImageInfo> current;
    for (const auto& slots : arrays) current.resize(std::max(current.size(), slots.entries.size()));
    const auto updateDescriptors = context.Function<PFN_vkUpdateDescriptorSets>("vkUpdateDescriptorSets");
    View created{stages, createLayout(stages), VK_NULL_HANDLE};
    VkDescriptorSetAllocateInfo allocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocation.descriptorPool = pool;
    allocation.descriptorSetCount = 1;
    allocation.pSetLayouts = &created.layout;
    if (const auto result = context.Function<PFN_vkAllocateDescriptorSets>("vkAllocateDescriptorSets")(context.device, &allocation, &created.set); result != VK_SUCCESS) {
        context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(context.device, created.layout, nullptr);
        Check(result, "vkAllocateDescriptorSets descriptor heap");
    }
    for (std::size_t index = 0; index < arrays.size(); ++index) {
        const auto& slots = arrays[index];
        for (std::size_t slot = 0; slot < slots.entries.size(); ++slot) current[slot] = slot == Abi::NullSlot || slots.live[slot] ? slots.entries[slot] : slots.entries[Abi::NullSlot];
        VkWriteDescriptorSet update{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        update.dstSet = created.set;
        update.dstBinding = static_cast<std::uint32_t>(index);
        update.descriptorCount = static_cast<std::uint32_t>(slots.entries.size());
        update.descriptorType = slots.type;
        update.pImageInfo = current.data();
        updateDescriptors(context.device, 1, &update, 0, nullptr);
    }
    writeHeader(created);
    return views.emplace_back(created);
}

VkDescriptorSetLayout DescriptorHeap::EmptyLayout() {
    std::lock_guard lock(mutex);
    if (emptyLayout != VK_NULL_HANDLE) return emptyLayout;
    VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    Check(context.Function<PFN_vkCreateDescriptorSetLayout>("vkCreateDescriptorSetLayout")(context.device, &layoutInfo, nullptr, &emptyLayout), "vkCreateDescriptorSetLayout descriptor heap empty set");
    return emptyLayout;
}

void DescriptorHeap::SetHeader(VkBuffer buffer, VkDeviceSize bytes) {
    std::lock_guard lock(mutex);
    Require(pool != VK_NULL_HANDLE, "the descriptor heap holds set layouts only, so it has no header to write");
    Require(buffer != VK_NULL_HANDLE && bytes != 0u, "the descriptor heap header needs a buffer");
    header = {buffer, 0, bytes};
    for (const auto& item : views) writeHeader(item);
}

VkDescriptorSetLayout DescriptorHeap::Layout(VkShaderStageFlags stages) {
    std::lock_guard lock(mutex);
    return view(stages).layout;
}

VkDescriptorSet DescriptorHeap::Set(VkShaderStageFlags stages) {
    std::lock_guard lock(mutex);
    Require(pool != VK_NULL_HANDLE, "the descriptor heap holds set layouts only, so it has no descriptor set to bind");
    return view(stages).set;
}

std::uint32_t DescriptorHeap::allocate(Array array, const VkDescriptorImageInfo& entry) {
    std::lock_guard lock(mutex);
    Require(pool != VK_NULL_HANDLE, "the descriptor heap holds set layouts only, so it has no slot to allocate");
    auto& slots = arrays[static_cast<std::size_t>(array)];
    auto slot = static_cast<std::uint32_t>(slots.entries.size());
    if (!slots.free.empty()) {
        slot = slots.free.back();
        slots.free.pop_back();
        slots.entries[slot] = entry;
    } else {
        if (slot >= slots.capacity)
            throw DescriptorHeapExhausted(std::string("AGC graphics: the descriptor heap has no free ") + ArrayNames[static_cast<std::size_t>(array)] + " slot: " + std::to_string(slots.capacity) + " are live or retiring");
        const auto needed = slots.entries.size() + 1u;
        const auto reserve = [&](auto& storage) {
            if (needed <= storage.capacity()) return;
            storage.reserve(std::min<std::size_t>(slots.capacity, std::max(needed, storage.capacity() * 2u)));
        };
        reserve(slots.entries);
        reserve(slots.generations);
        reserve(slots.live);
        reserve(slots.retired);
        reserve(slots.free);
        slots.entries.push_back(entry);
        slots.generations.push_back(1u);
        slots.live.push_back(false);
    }
    slots.live[slot] = true;
    for (const auto& item : views) write(item, array, slot, 1);
    return Abi::PackSlot(slot, slots.generations[slot]);
}

std::uint32_t DescriptorHeap::AllocateSampler(VkSampler sampler) {
    Require(sampler != VK_NULL_HANDLE, "a sampler slot needs a sampler");
    return allocate(Array::Samplers, {sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED});
}

std::uint32_t DescriptorHeap::AllocateImage(Array array, VkImageView view, VkImageLayout layout) {
    Require(array != Array::Samplers && view != VK_NULL_HANDLE, "an image slot needs an image view");
    return allocate(array, {VK_NULL_HANDLE, view, layout});
}

void DescriptorHeap::Release(Array array, std::uint32_t slot, std::uint64_t retireSerial) {
    std::lock_guard lock(mutex);
    auto& slots = arrays[static_cast<std::size_t>(array)];
    const auto index = Abi::SlotIndex(slot);
    if (index == Abi::NullSlot || index >= slots.entries.size() || !slots.live[index] || slots.generations[index] != Abi::SlotGeneration(slot)) Require(false, std::string("released a ") + ArrayNames[static_cast<std::size_t>(array)] + " slot of the descriptor heap that is not live in that generation");
    Require(slots.retired.empty() || slots.retired.back().serial <= retireSerial, "descriptor heap slots retire in submission order");
    slots.retired.push_back({index, retireSerial});
    slots.live[index] = false;
}

void DescriptorHeap::Rollback(Array array, std::uint32_t slot) {
    std::lock_guard lock(mutex);
    auto& slots = arrays[static_cast<std::size_t>(array)];
    const auto index = Abi::SlotIndex(slot);
    if (index == Abi::NullSlot || index >= slots.entries.size() || !slots.live[index] || slots.generations[index] != Abi::SlotGeneration(slot)) Require(false, std::string("rolled back a ") + ArrayNames[static_cast<std::size_t>(array)] + " slot of the descriptor heap that is not live in that generation");
    slots.live[index] = false;
    recycle(array, index);
}

void DescriptorHeap::recycle(Array array, std::uint32_t slot) {
    auto& slots = arrays[static_cast<std::size_t>(array)];
    slots.free.push_back(slot);
    slots.entries[slot] = slots.entries[Abi::NullSlot];
    for (const auto& item : views) write(item, array, slot, 1);
    slots.generations[slot] = (slots.generations[slot] + 1u) & Abi::GenerationMask;
    if (slots.generations[slot] == 0u) slots.generations[slot] = 1u;
}

std::uint32_t DescriptorHeap::Collect(std::uint64_t completedSerial) {
    std::lock_guard lock(mutex);
    std::uint32_t freed = 0;
    for (std::size_t index = 0; index < arrays.size(); ++index) {
        auto& slots = arrays[index];
        const auto pending = std::upper_bound(slots.retired.begin(), slots.retired.end(), completedSerial,
            [](std::uint64_t serial, const Retired& item) { return serial < item.serial; });
        for (auto retired = slots.retired.cbegin(); retired != pending; ++retired) {
            recycle(static_cast<Array>(index), retired->slot);
            ++freed;
        }
        slots.retired.erase(slots.retired.begin(), pending);
    }
    return freed;
}

bool DescriptorHeap::Live(Array array, std::uint32_t slot) const {
    std::lock_guard lock(mutex);
    const auto& slots = arrays[static_cast<std::size_t>(array)];
    const auto index = Abi::SlotIndex(slot);
    return index != Abi::NullSlot && index < slots.entries.size() && slots.live[index] && slots.generations[index] == Abi::SlotGeneration(slot);
}

std::uint32_t DescriptorHeap::LiveSlots(Array array) const {
    std::lock_guard lock(mutex);
    const auto& slots = arrays[static_cast<std::size_t>(array)];
    return static_cast<std::uint32_t>(std::count(slots.live.begin(), slots.live.end(), true));
}

bool DescriptorHeap::HasFreeSlot(Array array) const {
    std::lock_guard lock(mutex);
    const auto& slots = arrays[static_cast<std::size_t>(array)];
    return slots.entries.size() < slots.capacity || !slots.free.empty();
}

std::uint32_t DescriptorHeap::PendingReleases() const {
    std::lock_guard lock(mutex);
    std::size_t pending = 0;
    for (const auto& slots : arrays) pending += slots.retired.size();
    return static_cast<std::uint32_t>(pending);
}

void DescriptorHeap::Bind(VkCommandBuffer commands, VkPipelineBindPoint bindPoint, VkPipelineLayout pipelineLayout, VkShaderStageFlags stages) {
    const auto set = Set(stages);
    context.Resolved(&DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, bindPoint, pipelineLayout, Abi::HeapDescriptorSet, 1, &set, 0, nullptr);
}

}
