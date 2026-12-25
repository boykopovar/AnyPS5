#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PLACEHOLDERIMAGES_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PLACEHOLDERIMAGES_HPP

#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "RuntimeAbi.hpp"
#include <array>
#include <cstdint>
#include <optional>

namespace AgcDriver::Graphics {

inline constexpr std::uint32_t PlaceholderDimensionsPerClass = (ShaderRecompiler::RuntimeAbi::FirstComparisonImageBinding - ShaderRecompiler::RuntimeAbi::FirstImageBinding) / 3u;
static_assert(ShaderRecompiler::RuntimeAbi::FirstStorageImageBinding == ShaderRecompiler::RuntimeAbi::FirstComparisonImageBinding + PlaceholderDimensionsPerClass);
static_assert(ShaderRecompiler::RuntimeAbi::ImageBindingCount == 8u * PlaceholderDimensionsPerClass && PlaceholderDimensionsPerClass == 7u);

struct PlaceholderImageShape {
    VkFormat format;
    VkFormatFeatureFlags features;
    VkImageUsageFlags usage;
    VkImageAspectFlags aspect;
    VkImageType type;
    VkImageViewType viewType;
    VkSampleCountFlagBits samples;
    std::uint32_t layers = 1u;
    VkImageCreateFlags flags = 0u;
};

constexpr PlaceholderImageShape PlaceholderImageShapeOf(std::uint32_t heap) {
    constexpr std::array<VkFormat, 8> formats{VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R32_UINT, VK_FORMAT_R32_SINT, VK_FORMAT_D16_UNORM,
                                              VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R32_UINT, VK_FORMAT_R32_UINT, VK_FORMAT_R64_UINT};
    constexpr std::array<VkImageType, PlaceholderDimensionsPerClass> types{VK_IMAGE_TYPE_1D, VK_IMAGE_TYPE_1D, VK_IMAGE_TYPE_2D, VK_IMAGE_TYPE_2D,
                                                                           VK_IMAGE_TYPE_2D, VK_IMAGE_TYPE_2D, VK_IMAGE_TYPE_3D};
    constexpr std::array<VkImageViewType, PlaceholderDimensionsPerClass> views{VK_IMAGE_VIEW_TYPE_1D, VK_IMAGE_VIEW_TYPE_1D_ARRAY, VK_IMAGE_VIEW_TYPE_2D,
                                                                               VK_IMAGE_VIEW_TYPE_2D_ARRAY, VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D_ARRAY,
                                                                               VK_IMAGE_VIEW_TYPE_3D};
    constexpr std::array<VkSampleCountFlagBits, PlaceholderDimensionsPerClass> samples{VK_SAMPLE_COUNT_1_BIT, VK_SAMPLE_COUNT_1_BIT, VK_SAMPLE_COUNT_1_BIT,
                                                                                       VK_SAMPLE_COUNT_1_BIT, VK_SAMPLE_COUNT_4_BIT, VK_SAMPLE_COUNT_4_BIT,
                                                                                       VK_SAMPLE_COUNT_1_BIT};
    if (heap == ShaderRecompiler::RuntimeAbi::CubeImageBinding) {
        return {formats[0], static_cast<VkFormatFeatureFlags>(VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT),
                static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT), VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_TYPE_2D,
                VK_IMAGE_VIEW_TYPE_CUBE_ARRAY, VK_SAMPLE_COUNT_1_BIT, CubeFaces, VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT};
    }
    const auto index = heap - ShaderRecompiler::RuntimeAbi::FirstImageBinding;
    const auto kind = index / PlaceholderDimensionsPerClass;
    const auto format = formats[kind];
    const auto dimension = index % PlaceholderDimensionsPerClass;
    const bool storage = heap >= ShaderRecompiler::RuntimeAbi::FirstStorageImageBinding;
    const bool atomic = kind >= 6u;
    const VkFormatFeatureFlags access = atomic ? VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_STORAGE_IMAGE_ATOMIC_BIT
                                       : storage ? VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT
                                       : VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    return {format,
            static_cast<VkFormatFeatureFlags>(access | VK_FORMAT_FEATURE_TRANSFER_DST_BIT),
            static_cast<VkImageUsageFlags>((storage ? VK_IMAGE_USAGE_STORAGE_BIT : VK_IMAGE_USAGE_SAMPLED_BIT) | VK_IMAGE_USAGE_TRANSFER_DST_BIT),
            static_cast<VkImageAspectFlags>(format == VK_FORMAT_D16_UNORM ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT),
            types[dimension],
            views[dimension],
            samples[dimension]};
}

constexpr std::optional<PlaceholderImageShape> PlaceholderImageShapeForDevice(std::uint32_t heap, bool storageImageMultisample, bool imageInt64Atomics, bool imageCubeArray) {
    auto shape = PlaceholderImageShapeOf(heap);
    if (!imageCubeArray && heap == ShaderRecompiler::RuntimeAbi::CubeImageBinding) return std::nullopt;
    if (!storageImageMultisample && (shape.usage & VK_IMAGE_USAGE_STORAGE_BIT) != 0 && shape.samples != VK_SAMPLE_COUNT_1_BIT) return std::nullopt;
    if (!imageInt64Atomics && shape.format == VK_FORMAT_R64_UINT) {
        shape.format = VK_FORMAT_R32G32_UINT;
        shape.features = static_cast<VkFormatFeatureFlags>(VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT);
    }
    return shape;
}

template<typename TSupported>
std::uint64_t MissingPlaceholderHeaps(bool nullDescriptors, bool storageImageMultisample, bool imageInt64Atomics, bool imageCubeArray, TSupported&& supported) {
    std::uint64_t missing = 0;
    if (nullDescriptors) return missing;
    for (std::uint32_t index = 0; index < ShaderRecompiler::RuntimeAbi::ImageBindingCount; ++index) {
        const auto shape = PlaceholderImageShapeForDevice(ShaderRecompiler::RuntimeAbi::FirstImageBinding + index, storageImageMultisample, imageInt64Atomics, imageCubeArray);
        if (!shape || !supported(*shape)) missing |= std::uint64_t{1} << index;
    }
    return missing;
}

bool PlaceholderImageSupported(const Context& context, const PlaceholderImageShape& shape);

class PlaceholderImages {
public:
    explicit PlaceholderImages(const Context& context);
    ~PlaceholderImages();
    PlaceholderImages(const PlaceholderImages&) = delete;
    PlaceholderImages& operator=(const PlaceholderImages&) = delete;
    VkImageView View(std::uint32_t heap) const;

private:
    struct Image {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
    };
    void release() noexcept;
    Context context;
    std::array<Image, ShaderRecompiler::RuntimeAbi::ImageBindingCount> images{};
};

}

#endif
