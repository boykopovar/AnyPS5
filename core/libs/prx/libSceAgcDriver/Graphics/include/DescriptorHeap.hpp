#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_DESCRIPTORHEAP_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_DESCRIPTORHEAP_HPP

#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include <array>
#include <cstdint>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace AgcDriver::Graphics {

class DescriptorHeapExhausted : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class DescriptorHeap {
public:
    static constexpr std::uint32_t MaxViews = 16u;
    enum class Array : std::uint32_t { Samplers, SampledImages, StorageImages, Count };
    struct Capacities {
        std::uint32_t samplers;
        std::uint32_t sampledImages;
        std::uint32_t storageImages;
        bool operator==(const Capacities&) const = default;
    };
    struct StageReservation {
        std::uint64_t samplers;
        std::uint64_t sampledImages;
        std::uint64_t storageImages;
    };
    struct LayoutBinding {
        VkDescriptorSetLayoutBinding binding;
        VkDescriptorBindingFlags flags;
    };
    using LayoutBindings = std::array<LayoutBinding, static_cast<std::size_t>(Array::Count) + 1u>;
    static constexpr VkDescriptorSetLayoutCreateFlags LayoutFlags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;

    struct LayoutsOnly {};

    DescriptorHeap(const Context& context, Capacities capacities);
    DescriptorHeap(const Context& context, Capacities capacities, LayoutsOnly);
    ~DescriptorHeap();
    DescriptorHeap(const DescriptorHeap&) = delete;
    DescriptorHeap& operator=(const DescriptorHeap&) = delete;

    static Capacities DeviceCapacities(const Context& context);
    static StageReservation PerDrawReservation(const Context& context);
    static std::optional<std::string> Unfit(const Capacities& capacities);
    static bool SupportsLayout(const Context& context, const Capacities& capacities, VkShaderStageFlags stages);
    static LayoutBindings Bindings(const Capacities& capacities, VkShaderStageFlags stages);
    VkDescriptorSetLayout Layout(VkShaderStageFlags stages);
    VkDescriptorSetLayout EmptyLayout();
    void SetHeader(VkBuffer buffer, VkDeviceSize bytes);
    VkDescriptorSet Set(VkShaderStageFlags stages);
    std::uint32_t Capacity(Array array) const { return arrays[static_cast<std::size_t>(array)].capacity; }
    Capacities Held() const { return {Capacity(Array::Samplers), Capacity(Array::SampledImages), Capacity(Array::StorageImages)}; }
    std::uint32_t SamplerShare() const { return context.limits.maxSamplerAllocationCount / 2u; }
    std::uint32_t AllocateSampler(VkSampler sampler);
    std::uint32_t AllocateImage(Array array, VkImageView view, VkImageLayout layout);
    void Release(Array array, std::uint32_t slot, std::uint64_t retireSerial);
    void Rollback(Array array, std::uint32_t slot);
    std::uint32_t Collect(std::uint64_t completedSerial);
    bool Live(Array array, std::uint32_t slot) const;
    std::uint32_t LiveSlots(Array array) const;
    std::uint32_t PendingReleases() const;
    bool HasFreeSlot(Array array) const;
    void Bind(VkCommandBuffer commands, VkPipelineBindPoint bindPoint, VkPipelineLayout pipelineLayout, VkShaderStageFlags stages);

private:
    struct View {
        VkShaderStageFlags stages;
        VkDescriptorSetLayout layout;
        VkDescriptorSet set;
    };
    struct Retired {
        std::uint32_t slot;
        std::uint64_t serial;
    };
    struct Slots {
        std::uint32_t capacity = 0;
        VkDescriptorType type = VK_DESCRIPTOR_TYPE_SAMPLER;
        std::vector<VkDescriptorImageInfo> entries;
        std::vector<std::uint32_t> generations;
        std::vector<bool> live;
        std::vector<std::uint32_t> free;
        std::vector<Retired> retired;
    };
    const View& view(VkShaderStageFlags stages);
    VkDescriptorSetLayout createLayout(VkShaderStageFlags stages);
    void requireCapacities(const Capacities& capacities);
    std::uint32_t allocate(Array array, const VkDescriptorImageInfo& entry);
    void write(const View& target, Array array, std::uint32_t first, std::uint32_t count);
    void writeHeader(const View& target);
    void recycle(Array array, std::uint32_t slot);
    void release() noexcept;

    Context context;
    std::uint32_t maxViews = MaxViews;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkSampler nullSampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout emptyLayout = VK_NULL_HANDLE;
    VkDescriptorBufferInfo header{VK_NULL_HANDLE, 0, 0};
    mutable std::mutex mutex;
    std::vector<View> views;
    std::array<Slots, static_cast<std::size_t>(Array::Count)> arrays;
};

struct RecordedHeap {
    std::optional<DescriptorHeap::Capacities> capacities;
    std::string reason;
};

}

#endif
