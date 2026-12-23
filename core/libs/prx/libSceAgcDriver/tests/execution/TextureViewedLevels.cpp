#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <numeric>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace AgcDriver::Graphics;

constexpr std::uint32_t Format8888UNorm = 56;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Type3D = 10;
constexpr std::uint32_t TypeCube = 11;

struct Shape {
    const char* name;
    std::uint32_t type;
    std::uint32_t size;
    std::uint32_t depth;
    std::uint32_t levels;
};

std::array<std::uint32_t, 8> Descriptor(std::uint64_t address, const Shape& shape, std::uint32_t baseLevel, std::uint32_t lastLevel) {
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format8888UNorm << 20u) | (((shape.size - 1u) & 3u) << 30u),
        ((shape.size - 1u) >> 2u) | ((shape.size - 1u) << 14u),
        0xfacu | (baseLevel << 12u) | (lastLevel << 16u) | (shape.type << 28u),
        shape.depth - 1u,
        (shape.levels - 1u) << 4u,
        0u,
        0u,
    };
}

PFN_vkGetDeviceProcAddr originalDeviceProc = nullptr;
PFN_vkCmdCopyBufferToImage originalCopyToImage = nullptr;
std::uint32_t copyCommands = 0;

VkImage sampledImage = VK_NULL_HANDLE;
VkImageView sampledView = VK_NULL_HANDLE;
VkImageCreateInfo sampledImageInfo{};
VkImageSubresourceRange sampledViewRange{};

VKAPI_ATTR VkResult VKAPI_CALL CaptureImage(VkDevice device, const VkImageCreateInfo* info, const VkAllocationCallbacks* allocator, VkImage* image) {
    const auto create = reinterpret_cast<PFN_vkCreateImage>(originalDeviceProc(device, "vkCreateImage"));
    const auto result = create(device, info, allocator, image);
    if (result == VK_SUCCESS && (info->usage & VK_IMAGE_USAGE_SAMPLED_BIT) != 0 && sampledImage == VK_NULL_HANDLE) {
        sampledImage = *image;
        sampledImageInfo = *info;
    }
    return result;
}

VKAPI_ATTR VkResult VKAPI_CALL CaptureView(VkDevice device, const VkImageViewCreateInfo* info, const VkAllocationCallbacks* allocator, VkImageView* view) {
    const auto create = reinterpret_cast<PFN_vkCreateImageView>(originalDeviceProc(device, "vkCreateImageView"));
    const auto result = create(device, info, allocator, view);
    if (result == VK_SUCCESS && info->image == sampledImage && sampledView == VK_NULL_HANDLE) {
        sampledView = *view;
        sampledViewRange = info->subresourceRange;
    }
    return result;
}

void Check(Context context, const Shape& shape, std::uint32_t maxBase) {
    const auto probe = DecodeTextureResource(Descriptor(0x10000000ull, shape, 0u, shape.levels - 1u));
    const auto bytes = static_cast<std::size_t>(DescribeSurface(probe).guestBytes);
    std::vector<std::uint8_t> storage(bytes + 0x20000u, 0x5au);
    auto* texels = reinterpret_cast<std::uint8_t*>((reinterpret_cast<std::uintptr_t>(storage.data()) + 0xffffu) & ~std::uintptr_t{0xffffu});
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(texels, bytes, true, true, true);
    }
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    originalDeviceProc = context.deviceProc;
    context.deviceProc = +[](VkDevice device, const char* name) -> PFN_vkVoidFunction {
        if (std::string_view(name) == "vkCreateImage") return reinterpret_cast<PFN_vkVoidFunction>(CaptureImage);
        if (std::string_view(name) == "vkCreateImageView") return reinterpret_cast<PFN_vkVoidFunction>(CaptureView);
        return originalDeviceProc(device, name);
    };
    ClearCachedTextures(context.device);
    const auto checkView = [&](std::uint32_t base, std::uint32_t last) {
        AgcDriver::GuestMemory::BumpCollectEpoch();
        sampledImage = VK_NULL_HANDLE;
        sampledView = VK_NULL_HANDLE;
        const auto texture = CachedSampledTexture(context, Descriptor(address, shape, base, last));
        const auto what = std::string(shape.name) + " viewed from level " + std::to_string(base) + " to " + std::to_string(last);
        Require(texture != nullptr && sampledView != VK_NULL_HANDLE && texture->View() == sampledView, what + ": no sampled image and view");
        const auto size = shape.size >> base;
        const auto depth = shape.type == Type3D ? shape.depth >> base : 1u;
        const auto layers = shape.type == TypeCube ? shape.depth : 1u;
        const auto levels = last - base + 1u;
        const auto& extent = sampledImageInfo.extent;
        Require(extent.width == size && extent.height == size && extent.depth == depth, what + ": image extent does not start at the viewed base level");
        Require(sampledImageInfo.mipLevels == levels, what + ": image does not allocate exactly the viewed levels");
        Require(sampledImageInfo.arrayLayers == layers, what + ": image has the wrong number of array layers");
        Require(sampledViewRange.baseMipLevel == 0 && sampledViewRange.levelCount == levels, what + ": image view has the wrong mip range");
        Require(sampledViewRange.baseArrayLayer == 0 && sampledViewRange.layerCount == layers, what + ": image view has the wrong layer range");
    };
    for (std::uint32_t base = 0; base <= maxBase; ++base) checkView(base, shape.levels - 1u);
    checkView(0u, 0u);
    ClearCachedTextures(context.device);
    {
        GuestAllocations::Mutation mutation;
        mutation.Remove(texels);
    }
}

VKAPI_ATTR void VKAPI_CALL CheckCopyToImage(VkCommandBuffer commands, VkBuffer buffer, VkImage image, VkImageLayout layout, std::uint32_t regionCount, const VkBufferImageCopy* regions) {
    Require(regionCount != 0, "a partially committed volume emitted an empty buffer-to-image copy");
    ++copyCommands;
    originalCopyToImage(commands, buffer, image, layout, regionCount, regions);
}

void CheckPartiallyCommittedVolume(Context context, const Shape& volume) {
    const auto descriptor = DecodeTextureResource(Descriptor(0x10000000ull, volume, 1u, 1u));
    const auto geometry = DescribeSurface(descriptor);
    const auto firstTrimmedLayer = geometry.imageDepth / 2u;
    const auto firstTrimmedOffset = geometry.GuestLayerOffset(firstTrimmedLayer);
    Require(firstTrimmedOffset > geometry.GuestLayerOffset(firstTrimmedLayer - 1u), "the viewed and trimmed layers share a slab");
    const auto firstTrimmedSlab = static_cast<std::uint32_t>(firstTrimmedOffset / geometry.layerBytes);
    std::vector<std::uint32_t> visibleSlabs(firstTrimmedSlab);
    std::iota(visibleSlabs.begin(), visibleSlabs.end(), 0u);
    const std::array<std::uint32_t, 1> trimmedOnly{firstTrimmedSlab};

    originalDeviceProc = context.deviceProc;
    originalCopyToImage = context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage");
    context.deviceProc = +[](VkDevice device, const char* name) -> PFN_vkVoidFunction {
        if (std::string_view(name) == "vkCmdCopyBufferToImage") return reinterpret_cast<PFN_vkVoidFunction>(CheckCopyToImage);
        return originalDeviceProc(device, name);
    };
    for (const auto slabs : {std::span<const std::uint32_t>(visibleSlabs), std::span<const std::uint32_t>(trimmedOnly)}) {
        copyCommands = 0;
        const std::vector<std::byte> snapshot(slabs.size() * geometry.layerBytes, std::byte{0x5a});
        const Texture texture(context, *context.detiler, descriptor, {}, snapshot, false, false, nullptr, slabs);
        Require(texture.SampledViewRange(false).levels == 1, "a partially committed volume did not keep its one viewed level");
        Require(copyCommands == 1, "a partially committed volume did not emit one nonempty copy");
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto context = device->graphicsContext();
        Check(context, {"2D", Type2D, 1024u, 1u, 11u}, 0u);
        Check(context, {"cube", TypeCube, 256u, 6u, 9u}, 2u);
        const Shape volume{"3D", Type3D, 128u, 128u, 8u};
        Check(context, volume, 2u);
        CheckPartiallyCommittedVolume(context, volume);
        std::puts("texture viewed levels tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
