#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using namespace AgcDriver::Graphics;

std::uint32_t parity(std::uint32_t mask, std::uint32_t x, std::uint32_t y) {
    return static_cast<std::uint32_t>(std::popcount((x & mask & 0xfffu) ^ ((y << 12u) & mask & 0xfff000u))) & 1u;
}

std::uint8_t elementByte(std::uint32_t x, std::uint32_t y, std::uint32_t byte) {
    return static_cast<std::uint8_t>(x * 7u + y * 13u + byte * 101u + (x >> 4u) * 3u + (y >> 3u) * 5u);
}

void detile(const Context& context, TextureDetiler& detiler, TextureTileMode mode, std::uint32_t bytes, std::uint32_t layer, std::uint32_t pipeSwizzle = 0u, std::uint32_t bankSwizzle = 0u) {
    constexpr std::array<std::uint32_t, 5> formats{1u, 7u, 20u, 62u, 75u};
    const auto geometry = GcnTiling(mode, bytes);
    const auto width = geometry.blockWidth * 2u;
    const auto height = geometry.blockHeight * 2u;
    const auto mip = ComputeGcnMipLayout(mode, formats[std::countr_zero(bytes)], width, height, width, false, 1u).front();
    const auto what = "PS4 tile mode " + std::to_string(static_cast<int>(mode)) + " at " + std::to_string(bytes) + " bytes, array layer " + std::to_string(layer) + ", pipe swizzle " + std::to_string(pipeSwizzle) + ", bank swizzle " + std::to_string(bankSwizzle);
    const auto banks = geometry.blockWidth == 64u ? 8u : 16u;
    const auto layerBank = IsGcnPrtTiled(mode) ? 0u : (banks / 2u - 1u) * layer;
    const auto surfaceXor = IsGcnMacroTiled(mode) ? static_cast<std::uint64_t>((layerBank + bankSwizzle) & (banks - 1u)) << 11u | static_cast<std::uint64_t>(pipeSwizzle) << 8u : 0u;
    Buffer tiled(context, static_cast<std::size_t>(mip.tiledSize), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer linear(context, static_cast<std::size_t>(mip.linearSize), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    std::memset(tiled.Bytes().data(), 0, tiled.Bytes().size());
    std::memset(linear.Bytes().data(), 0xcd, linear.Bytes().size());
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            std::uint32_t inBlock = 0, split = 0;
            for (std::uint32_t bit = 0; bit < 16u; ++bit) inBlock |= parity(geometry.equation[bit], x, y) << bit;
            for (std::uint32_t bit = 0; bit < 4u; ++bit) split |= parity(geometry.splitMasks[bit], x, y) << bit;
            const auto block = static_cast<std::uint64_t>(y / geometry.blockHeight) * mip.blocksPerRow + x / geometry.blockWidth;
            const auto offset = block * geometry.blockBytes + (inBlock ^ surfaceXor) + static_cast<std::uint64_t>(split) * mip.gcnSplitStride;
            Require(offset + bytes <= tiled.Bytes().size(), what + ": an element lies outside the tiled surface");
            for (std::uint32_t byte = 0; byte < bytes; ++byte) tiled.Bytes()[offset + byte] = static_cast<std::byte>(elementByte(x, y, byte));
        }
    }
    CommandBatch batch(context);
    detiler.BeginBatch();
    detiler.Dispatch(batch.Handle(), mode, bytes, tiled.Handle(), 0, linear.Handle(), 0, mip, false, layer, false, {.pipeBankXor = bankSwizzle << 11u | pipeSwizzle << 8u});
    const VkMemoryBarrier toHost{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &toHost, 0, nullptr, 0, nullptr);
    batch.SubmitAndWait();
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            for (std::uint32_t byte = 0; byte < bytes; ++byte) {
                const auto got = static_cast<std::uint8_t>(linear.Bytes()[static_cast<std::size_t>(y) * mip.pitchBytes + static_cast<std::size_t>(x) * bytes + byte]);
                if (got != elementByte(x, y, byte)) Require(false, what + ": element " + std::to_string(x) + "," + std::to_string(y) + " byte " + std::to_string(byte) + " detiled as " + std::to_string(got) + ", expected " + std::to_string(elementByte(x, y, byte)));
            }
        }
    }
}

void detileVolume(const Context& context, TextureDetiler& detiler, TextureTileMode mode, bool pow2Pad) {
    constexpr std::uint32_t bytes = 4u;
    constexpr std::uint32_t depth = 6u;
    const auto what = "PS4 volume in tile mode " + std::to_string(static_cast<int>(mode)) + (pow2Pad ? " with POW2_PAD" : "");
    const auto block = GcnTiling(mode, bytes);
    GuestTextureResource volume{};
    volume.baseAddress = 0x100000u;
    volume.width = block.blockWidth * 2u;
    volume.height = block.blockHeight * 2u;
    volume.depthOrLastArray = depth - 1u;
    volume.mipCount = 3u;
    volume.allocatedMipCount = 3u;
    volume.lastLevel = 2u;
    volume.tileMode = mode;
    volume.dimension = TextureDimension::k3D;
    volume.format = 20u;
    volume.dstSelX = 4u;
    volume.dstSelY = 5u;
    volume.dstSelZ = 6u;
    volume.dstSelW = 7u;
    volume.gcnPitch = volume.width;
    volume.gcnPow2Pad = pow2Pad;
    const auto geometry = DescribeSurface(volume);
    Require(geometry.levelMajor && geometry.layers == depth && geometry.imageDepth == depth && geometry.imageLayers == 1u && geometry.mips.size() == 3u, what + ": the surface is not one 3D image of its depth, stored level by level");
    const auto level0Slices = pow2Pad ? 8u : depth;
    const auto level1Slices = pow2Pad ? 4u : 3u;
    Require(geometry.mips[1].tiledOffset == geometry.mips[0].tiledOffset + geometry.mips[0].tiledSize * level0Slices, what + ": level 1 does not start after " + std::to_string(level0Slices) + " level 0 slices");
    Require(geometry.mips[2].tiledOffset == geometry.mips[1].tiledOffset + geometry.mips[1].tiledSize * level1Slices, what + ": level 2 does not start after " + std::to_string(level1Slices) + " level 1 slices");
    Require(geometry.guestBytes == geometry.mips[2].tiledOffset + geometry.mips[2].tiledSize, what + ": the surface does not end after the one level 2 slice");
    Buffer tiled(context, static_cast<std::size_t>(geometry.guestBytes), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer linear(context, static_cast<std::size_t>(geometry.sliceLinearBytes * depth), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    std::memset(tiled.Bytes().data(), 0, tiled.Bytes().size());
    std::memset(linear.Bytes().data(), 0xcd, linear.Bytes().size());
    const auto element = [](std::uint32_t level, std::uint32_t slice, std::uint32_t x, std::uint32_t y, std::uint32_t byte) { return static_cast<std::uint8_t>(elementByte(x, y, byte) + level * 37u + slice * 53u); };
    CommandBatch batch(context);
    detiler.BeginBatch();
    std::uint32_t slices = 0;
    for (std::uint32_t level = 0; level < geometry.mips.size(); ++level) {
        const auto& mip = geometry.mips[level];
        const auto levelMode = MipTileMode(mode, mip);
        const auto tiling = GcnTiling(levelMode, bytes);
        const auto banks = tiling.blockWidth == 64u ? 8u : 16u;
        for (std::uint32_t slice = 0; geometry.HasLayer(level, slice) && slice < depth; ++slice, ++slices) {
            const auto bankXor = IsGcnMacroTiled(levelMode) ? static_cast<std::uint64_t>(((banks / 2u - 1u) * slice) & (banks - 1u)) << 11u : 0u;
            const auto base = geometry.GuestOffset(slice, mip);
            for (std::uint32_t y = 0; y < mip.height; ++y) {
                for (std::uint32_t x = 0; x < mip.width; ++x) {
                    std::uint32_t inBlock = 0, split = 0;
                    for (std::uint32_t bit = 0; bit < 16u; ++bit) inBlock |= parity(tiling.equation[bit], x, y) << bit;
                    for (std::uint32_t bit = 0; bit < 4u; ++bit) split |= parity(tiling.splitMasks[bit], x, y) << bit;
                    const auto tile = static_cast<std::uint64_t>(y / tiling.blockHeight) * mip.blocksPerRow + x / tiling.blockWidth;
                    const auto offset = base + tile * tiling.blockBytes + (inBlock ^ bankXor) + static_cast<std::uint64_t>(split) * mip.gcnSplitStride;
                    Require(offset + bytes <= tiled.Bytes().size(), what + ": an element lies outside the tiled surface");
                    for (std::uint32_t byte = 0; byte < bytes; ++byte) tiled.Bytes()[offset + byte] = static_cast<std::byte>(element(level, slice, x, y, byte));
                }
            }
            detiler.Dispatch(batch.Handle(), mode, bytes, tiled.Handle(), base, linear.Handle(), geometry.LinearLayerOffset(slice) + mip.linearOffset, mip, false, slice);
        }
    }
    Require(slices == 6u + 3u + 1u, what + ": the levels do not hold 6, 3 and 1 slices");
    const VkMemoryBarrier toHost{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &toHost, 0, nullptr, 0, nullptr);
    batch.SubmitAndWait();
    for (std::uint32_t level = 0; level < geometry.mips.size(); ++level) {
        const auto& mip = geometry.mips[level];
        for (std::uint32_t slice = 0; geometry.HasLayer(level, slice) && slice < depth; ++slice) {
            const auto base = geometry.LinearLayerOffset(slice) + mip.linearOffset;
            for (std::uint32_t y = 0; y < mip.height; ++y) {
                for (std::uint32_t x = 0; x < mip.width; ++x) {
                    for (std::uint32_t byte = 0; byte < bytes; ++byte) {
                        const auto got = static_cast<std::uint8_t>(linear.Bytes()[base + static_cast<std::size_t>(y) * mip.pitchBytes + static_cast<std::size_t>(x) * bytes + byte]);
                        Require(got == element(level, slice, x, y, byte), what + ": level " + std::to_string(level) + " slice " + std::to_string(slice) + " element " + std::to_string(x) + "," + std::to_string(y) + " detiled as " + std::to_string(got));
                    }
                }
            }
        }
    }
    const VkComponentMapping identity{VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY};
    const Texture texture(context, detiler, volume, identity, tiled.Bytes());
    const auto range = texture.SampledViewRange(false);
    Require(range.type == VK_IMAGE_VIEW_TYPE_3D && range.levels == 3u && range.layers == 1u, what + ": the texture is not viewed as one 3D image of three levels");
}

void storageLayered(const Context& context, TextureDetiler& detiler, TextureTileMode mode) {
    constexpr std::uint32_t bytes = 4u;
    constexpr std::uint32_t layers = 3u;
    const auto what = "PS4 layered storage in tile mode " + std::to_string(static_cast<int>(mode));
    const auto block = GcnTiling(mode, bytes);
    GuestTextureResource array{};
    array.width = block.blockWidth * 2u;
    array.height = block.blockHeight * 2u;
    array.depthOrLastArray = layers - 1u;
    array.mipCount = 3u;
    array.allocatedMipCount = 3u;
    array.lastLevel = 2u;
    array.tileMode = mode;
    array.dimension = TextureDimension::k2DArray;
    array.format = 20u;
    array.dstSelX = 4u;
    array.dstSelY = 5u;
    array.dstSelZ = 6u;
    array.dstSelW = 7u;
    array.gcnPitch = array.width;
    const auto geometry = DescribeSurface(array);
    Require(geometry.levelMajor && geometry.layers == layers && geometry.imageLayers == layers && geometry.imageDepth == 1u && geometry.mips.size() == 3u, what + ": the surface is not a level-major 2D array");
    Buffer tiled(context, static_cast<std::size_t>(geometry.guestBytes), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    array.baseAddress = reinterpret_cast<std::uint64_t>(tiled.Bytes().data());
    const auto storage = StorageTexture::Create(context, detiler, array, 0u);
    Require(storage != nullptr, what + ": failed to create storage texture for level-major 2D array");
    Require(!storage->BlockUnits(), what + ": level-major layered storage image should not use block units");
    Require(storage->TrackedUnits() == 1u, what + ": level-major layered storage image should have 1 tracked unit");
    Require(storage->Refresh(), what + ": refresh failed");
    storage->MarkDirty();
    storage->WriteBack();
}

void storageVolume(const Context& context, TextureDetiler& detiler, TextureTileMode mode) {
    constexpr std::uint32_t bytes = 4u;
    constexpr std::uint32_t depth = 4u;
    const auto what = "PS4 volume storage in tile mode " + std::to_string(static_cast<int>(mode));
    const auto block = GcnTiling(mode, bytes);
    GuestTextureResource volume{};
    volume.width = block.blockWidth * 2u;
    volume.height = block.blockHeight * 2u;
    volume.depthOrLastArray = depth - 1u;
    volume.mipCount = 3u;
    volume.allocatedMipCount = 3u;
    volume.lastLevel = 2u;
    volume.tileMode = mode;
    volume.dimension = TextureDimension::k3D;
    volume.format = 20u;
    volume.dstSelX = 4u;
    volume.dstSelY = 5u;
    volume.dstSelZ = 6u;
    volume.dstSelW = 7u;
    volume.gcnPitch = volume.width;
    const auto geometry = DescribeSurface(volume);
    Require(geometry.levelMajor && geometry.layers == depth && geometry.imageLayers == 1u && geometry.imageDepth == depth && geometry.mips.size() == 3u, what + ": the surface is not a level-major volume");
    Buffer tiled(context, static_cast<std::size_t>(geometry.guestBytes), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    volume.baseAddress = reinterpret_cast<std::uint64_t>(tiled.Bytes().data());
    const auto storage = StorageTexture::Create(context, detiler, volume, 0u);
    Require(storage != nullptr, what + ": failed to create storage texture for level-major volume");
    Require(!storage->BlockUnits(), what + ": level-major volume storage image should not use block units");
    Require(storage->TrackedUnits() == 1u, what + ": level-major volume storage image should have 1 tracked unit");
    Require(storage->Refresh(), what + ": refresh failed");
    storage->MarkDirty();
    storage->WriteBack();
}

void detileThickVolume(const Context& context, TextureDetiler& detiler) {
    constexpr std::uint32_t bytes = 4u;
    constexpr std::uint32_t depth = 8u;
    const auto mode = TextureTileMode::kGcnThick2D;
    const std::string what = "PS4 volume in tile mode 20 (Thick_2dThick)";
    const auto block = GcnTiling(mode, bytes);
    GuestTextureResource volume{};
    volume.baseAddress = 0x100000u;
    volume.width = block.blockWidth;
    volume.height = block.blockHeight;
    volume.depthOrLastArray = depth - 1u;
    volume.mipCount = 1u;
    volume.allocatedMipCount = 1u;
    volume.lastLevel = 0u;
    volume.tileMode = mode;
    volume.dimension = TextureDimension::k3D;
    volume.format = 20u;
    volume.dstSelX = 4u;
    volume.dstSelY = 5u;
    volume.dstSelZ = 6u;
    volume.dstSelW = 7u;
    volume.gcnPitch = volume.width;
    const auto geometry = DescribeSurface(volume);
    Require(!geometry.levelMajor && geometry.thick && geometry.imageDepth == depth && geometry.mips.size() == 1u, what + ": the surface is not one thick 3D image of its depth");
    Buffer tiled(context, static_cast<std::size_t>(geometry.guestBytes), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    Buffer linear(context, static_cast<std::size_t>(geometry.sliceLinearBytes * depth), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    std::memset(tiled.Bytes().data(), 0, tiled.Bytes().size());
    std::memset(linear.Bytes().data(), 0xcd, linear.Bytes().size());
    const auto element = [](std::uint32_t slice, std::uint32_t x, std::uint32_t y, std::uint32_t byte) { return static_cast<std::uint8_t>(elementByte(x, y, byte) + slice * 53u); };
    const auto& mip = geometry.mips[0];
    const auto tiling = GcnTiling(mode, bytes);
    for (std::uint32_t slice = 0; slice < depth; ++slice) {
        const auto base = geometry.GuestOffset(slice, mip);
        const auto bankXor = GcnLayerBankXor(tiling, slice);
        for (std::uint32_t y = 0; y < mip.height; ++y) {
            for (std::uint32_t x = 0; x < mip.width; ++x) {
                std::uint32_t inBlock = 0;
                for (std::uint32_t bit = 0; bit < 16u; ++bit) {
                    const auto selected = (x & tiling.equation[bit] & 0xfffu) ^ ((y << 12u) & tiling.equation[bit] & 0xfff000u) ^ ((slice << 24u) & tiling.equation[bit] & 0xff000000u);
                    inBlock |= (static_cast<std::uint32_t>(std::popcount(selected)) & 1u) << bit;
                }
                const auto tile = static_cast<std::uint64_t>(y / tiling.blockHeight) * mip.blocksPerRow + x / tiling.blockWidth;
                const auto offset = base + tile * tiling.blockBytes + (inBlock ^ bankXor);
                Require(offset + bytes <= tiled.Bytes().size(), what + ": an element lies outside the tiled surface");
                for (std::uint32_t byte = 0; byte < bytes; ++byte) tiled.Bytes()[offset + byte] = static_cast<std::byte>(element(slice, x, y, byte));
            }
        }
    }
    CommandBatch batch(context);
    detiler.BeginBatch();
    for (std::uint32_t slice = 0; slice < depth; ++slice) {
        detiler.Dispatch(batch.Handle(), mode, bytes, tiled.Handle(), geometry.GuestOffset(slice, mip), linear.Handle(), geometry.LinearLayerOffset(slice), mip, false, slice, true);
    }
    const VkMemoryBarrier toHost{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &toHost, 0, nullptr, 0, nullptr);
    batch.SubmitAndWait();
    for (std::uint32_t slice = 0; slice < depth; ++slice) {
        const auto base = geometry.LinearLayerOffset(slice);
        for (std::uint32_t y = 0; y < mip.height; ++y) {
            for (std::uint32_t x = 0; x < mip.width; ++x) {
                for (std::uint32_t byte = 0; byte < bytes; ++byte) {
                    const auto got = static_cast<std::uint8_t>(linear.Bytes()[base + static_cast<std::size_t>(y) * mip.pitchBytes + static_cast<std::size_t>(x) * bytes + byte]);
                    Require(got == element(slice, x, y, byte), what + ": slice " + std::to_string(slice) + " element " + std::to_string(x) + "," + std::to_string(y) + " detiled as " + std::to_string(got));
                }
            }
        }
    }
    const VkComponentMapping identity{VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY};
    const Texture texture(context, detiler, volume, identity, tiled.Bytes());
    const auto range = texture.SampledViewRange(false);
    Require(range.type == VK_IMAGE_VIEW_TYPE_3D && range.levels == 1u && range.layers == 1u, what + ": the texture is not viewed as one 3D image of one level");
}

}

int main() {
    try {
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        {
            const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
            TextureDetiler detiler(context);
            using enum TextureTileMode;
            for (const auto mode : {kGcnThin1D, kGcnDisplay1D, kGcnDisplay2D, kGcnThin2D, kGcnDepth2D64, kGcnDepth2D256, kGcnDepth2D1K, kGcnDisplayPrt, kGcnThin2DPrt, kGcnDepthPrt256}) {
                for (std::uint32_t bytes = 1u; bytes <= 16u; bytes <<= 1u) {
                    for (const auto layer : {0u, 1u, 2u, 3u, 5u}) detile(context, detiler, mode, bytes, layer);
                }
            }
            for (const auto mode : {kGcnDisplay2D, kGcnThin2D}) {
                for (std::uint32_t bytes = 1u; bytes <= 16u; bytes <<= 1u) {
                    for (const auto layer : {0u, 1u, 3u}) {
                        detile(context, detiler, mode, bytes, layer, 2u, 0u);
                        detile(context, detiler, mode, bytes, layer, 0u, 4u);
                        detile(context, detiler, mode, bytes, layer, 5u, 7u);
                    }
                }
            }
            for (const auto mode : {kGcnThin1D, kGcnDisplay1D, kGcnDisplay2D, kGcnThin2D}) {
                for (const auto pow2Pad : {false, true}) detileVolume(context, detiler, mode, pow2Pad);
                storageLayered(context, detiler, mode);
                storageVolume(context, detiler, mode);
            }
            detileThickVolume(context, detiler);
            device->WaitIdle();
        }
        device.reset();
        std::puts("PS4 detile tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
