#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BufferPool.hpp"
#include <algorithm>
#include <array>
#include <limits>

namespace AgcDriver::Graphics {

VkDeviceSize StorageTexture::AllocationFootprint() const {
    auto bytes = imageAllocation.Footprint();
    for (const auto& extra : extraMipImages) bytes += extra->allocation.Footprint();
    return bytes;
}

std::uint64_t StorageTexture::StandaloneAllocationCount() const {
    std::uint64_t count = StandaloneAllocation();
    for (const auto& extra : extraMipImages) count += extra->allocation && !extra->allocation.Slab();
    return count;
}

VkDeviceSize StorageTexture::StandaloneAllocationPages() const {
    const auto pages = [](const ImageAllocation& allocation) {
        return allocation && !allocation.Slab() ? (allocation.Footprint() + 0xffffu) & ~VkDeviceSize{0xffffu} : VkDeviceSize{0};
    };
    auto bytes = pages(imageAllocation);
    for (const auto& extra : extraMipImages) bytes += pages(extra->allocation);
    return bytes;
}

VkImage StorageTexture::Image(std::uint32_t mip) const {
    Require(mip < descriptor.mipCount, "storage image mip is outside its guest surface");
    return mip < geometry.imageLevels ? image : extraMipImages.at(mip - geometry.imageLevels)->image;
}

std::uint32_t StorageTexture::ImageMipLevel(std::uint32_t mip) const {
    Require(mip < descriptor.mipCount, "storage image mip is outside its guest surface");
    return mip < geometry.imageLevels ? mip : 0u;
}

void StorageTexture::allocateExtraMipImages(VkImageCreateInfo info) {
    for (auto level = geometry.imageLevels; level < descriptor.mipCount; ++level) {
        info.extent = {std::max(descriptor.width >> level, 1u), std::max(descriptor.height >> level, 1u), std::max(geometry.imageDepth >> level, 1u)};
        Require(info.extent.width == 1u && info.extent.height == 1u && info.extent.depth == 1u, "a storage image level past the physical chain is not 1x1x1");
        info.mipLevels = 1u;
        auto extra = std::make_unique<OwnedImage>(context, VK_NULL_HANDLE, VK_NULL_HANDLE);
        Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &extra->image), "vkCreateImage extra storage mip");
        extra->Allocate(context, info, "vkAllocateMemory extra storage mip", true, true);
        Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, extra->image, extra->allocation.Memory(), extra->allocation.Offset()), "vkBindImageMemory extra storage mip");
        Require(extraMipMemoryBytes <= std::numeric_limits<VkDeviceSize>::max() - memoryBytes && extra->memoryBytes <= std::numeric_limits<VkDeviceSize>::max() - memoryBytes - extraMipMemoryBytes, "storage image memory accounting overflows");
        extraMipMemoryBytes += extra->memoryBytes;
        extraMipImages.push_back(std::move(extra));
    }
}

std::vector<std::pair<VkImage, bool>> StorageTexture::imageAccesses(bool written) const {
    std::vector<std::pair<VkImage, bool>> accesses;
    accesses.reserve(extraMipImages.size() + 1u);
    accesses.emplace_back(image, written);
    for (const auto& extra : extraMipImages) accesses.emplace_back(extra->image, written);
    return accesses;
}

void StorageTexture::imageBarrier(VkCommandBuffer commands, VkPipelineStageFlags source, VkPipelineStageFlags destination, VkDependencyFlags flags, std::uint32_t memoryCount, const VkMemoryBarrier* memoryBarriers, std::uint32_t bufferCount, const VkBufferMemoryBarrier* bufferBarriers, std::uint32_t imageCount, const VkImageMemoryBarrier* imageBarriers) const {
    if (extraMipImages.empty()) {
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, source, destination, flags, memoryCount, memoryBarriers, bufferCount, bufferBarriers, imageCount, imageBarriers);
        return;
    }
    Require(imageCount == 1u && imageBarriers != nullptr && imageBarriers->image == image && imageBarriers->subresourceRange.baseMipLevel == 0u && imageBarriers->subresourceRange.levelCount == geometry.imageLevels, "storage image barrier does not cover its physical chain");
    std::array<VkImageMemoryBarrier, 16> barriers{};
    Require(extraMipImages.size() < barriers.size(), "storage image has too many extra mip images");
    barriers[0] = *imageBarriers;
    for (std::size_t index = 0; index < extraMipImages.size(); ++index) {
        auto& barrier = barriers[index + 1u];
        barrier = *imageBarriers;
        barrier.image = extraMipImages[index]->image;
        barrier.subresourceRange.baseMipLevel = 0u;
        barrier.subresourceRange.levelCount = 1u;
    }
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, source, destination, flags, memoryCount, memoryBarriers, bufferCount, bufferBarriers, static_cast<std::uint32_t>(extraMipImages.size() + 1u), barriers.data());
}

void StorageTexture::copyBufferToImage(VkCommandBuffer commands, VkBuffer source, VkImage destination, VkImageLayout layout, std::uint32_t count, const VkBufferImageCopy* regions) const {
    Require(destination == image, "storage upload names another image");
    if (extraMipImages.empty()) {
        context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, source, destination, layout, count, regions);
        return;
    }
    std::vector<VkBufferImageCopy> selected;
    selected.reserve(count);
    for (std::uint32_t physical = 0; physical <= extraMipImages.size(); ++physical) {
        selected.clear();
        const auto handle = physical == 0u ? image : extraMipImages[physical - 1u]->image;
        for (std::uint32_t index = 0; index < count; ++index) {
            const auto level = regions[index].imageSubresource.mipLevel;
            if (Image(level) != handle) continue;
            selected.push_back(regions[index]);
            selected.back().imageSubresource.mipLevel = ImageMipLevel(level);
        }
        if (!selected.empty()) context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, source, handle, layout, static_cast<std::uint32_t>(selected.size()), selected.data());
    }
}

void StorageTexture::copyImageToBuffer(VkCommandBuffer commands, VkImage source, VkImageLayout layout, VkBuffer destination, std::uint32_t count, const VkBufferImageCopy* regions) const {
    Require(source == image, "storage readback names another image");
    if (extraMipImages.empty()) {
        context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, source, layout, destination, count, regions);
        return;
    }
    std::vector<VkBufferImageCopy> selected;
    selected.reserve(count);
    for (std::uint32_t physical = 0; physical <= extraMipImages.size(); ++physical) {
        selected.clear();
        const auto handle = physical == 0u ? image : extraMipImages[physical - 1u]->image;
        for (std::uint32_t index = 0; index < count; ++index) {
            const auto level = regions[index].imageSubresource.mipLevel;
            if (Image(level) != handle) continue;
            selected.push_back(regions[index]);
            selected.back().imageSubresource.mipLevel = ImageMipLevel(level);
        }
        if (!selected.empty()) context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, handle, layout, destination, static_cast<std::uint32_t>(selected.size()), selected.data());
    }
}

void StorageTexture::clearColorImage(VkCommandBuffer commands, VkImage destination, VkImageLayout layout, const VkClearColorValue* value, std::uint32_t count, const VkImageSubresourceRange* ranges) const {
    if (extraMipImages.empty()) {
        context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, destination, layout, value, count, ranges);
        return;
    }
    Require(destination == image && count == 1u && ranges != nullptr && ranges->baseMipLevel == 0u && ranges->levelCount == geometry.imageLevels, "storage clear does not cover its physical chain");
    context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, image, layout, value, count, ranges);
    auto range = *ranges;
    range.levelCount = 1u;
    for (const auto& extra : extraMipImages) context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, extra->image, layout, value, 1u, &range);
}

}
