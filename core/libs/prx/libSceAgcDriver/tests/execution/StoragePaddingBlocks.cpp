#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

namespace Graphics = AgcDriver::Graphics;
using Graphics::Require;
using Graphics::StorageTexture;

constexpr std::size_t UnitBytes = 65536;
constexpr std::size_t UnitWords = UnitBytes / sizeof(std::uint32_t);
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t Cleared = 0x40490fdbu;

struct Shape {
    const char* name;
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t depth;
    std::uint32_t mips;
    std::size_t emptyUnits;
};

constexpr std::array Shapes{
    Shape{"a second level with an empty row of blocks", 457, 257, 1, 2, 2},
    Shape{"a second level with an empty column of blocks", 513, 256, 1, 2, 1},
    Shape{"a volume whose upper slices have no second level", 128, 128, 16, 5, 8},
};

class GuestBlock {
public:
    explicit GuestBlock(std::size_t bytes) : bytes(bytes) {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, UnitBytes));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
        void* mapped = mmap(nullptr, bytes + UnitBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + UnitBytes - 1) & ~(static_cast<std::uintptr_t>(UnitBytes) - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + bytes != begin + bytes + UnitBytes) munmap(reinterpret_cast<void*>(aligned + bytes), begin + UnitBytes - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
        }
#endif
        Require(block != nullptr, "storage padding blocks: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, bytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, bytes);
#else
        if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, bytes);
        munmap(block, bytes);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block)); }

private:
    std::uint8_t* block = nullptr;
    std::size_t bytes = 0;
};

Graphics::GuestTextureResource Resource(const Shape& shape, std::uint64_t address, std::uint32_t format) {
    Graphics::GuestTextureResource resource{};
    resource.baseAddress = address;
    resource.width = shape.width;
    resource.height = shape.height;
    resource.depthOrLastArray = shape.depth - 1u;
    resource.mipCount = shape.mips;
    resource.tileMode = Graphics::TextureTileMode::kR64KBX;
    resource.dimension = shape.depth > 1u ? Graphics::TextureDimension::k3D : Graphics::TextureDimension::k2D;
    resource.format = format;
    resource.dstSelX = 4;
    resource.dstSelY = 5;
    resource.dstSelZ = 6;
    resource.dstSelW = 7;
    return resource;
}

class Surface {
public:
    Surface(AgcDriver::VulkanDevice& device, const Shape& shape, std::uint64_t address) : device(device), shape(shape), context(AgcDriver::VulkanDeviceTestAccess::ContextOf(device)), detiler(context), address(address), geometry(Graphics::DescribeSurface(Resource(shape, address, Format32UInt))) {
        context.detiler = &detiler;
        Require(geometry.guestBytes % UnitBytes == 0, "storage padding blocks: the surface is not whole 64 KiB units");
        const auto block = Graphics::ThinBlockLayout(Graphics::TextureTileMode::kR64KBX, sizeof(std::uint32_t));
        std::vector<bool> holds(Units(), false);
        for (std::uint32_t layer = 0; layer < geometry.layers; ++layer) {
            for (std::uint32_t level = 0; level < geometry.mips.size(); ++level) {
                if (!geometry.HasLayer(level, layer)) continue;
                const auto& mip = geometry.mips[level];
                texels += std::size_t{mip.width} * mip.height;
                const auto first = static_cast<std::size_t>(geometry.GuestOffset(layer, mip) / UnitBytes);
                for (std::size_t unit = 0; unit < mip.tiledSize / UnitBytes; ++unit) {
                    if (mip.tail || (unit % mip.blocksPerRow * block[1] < mip.width && unit / mip.blocksPerRow * block[2] < mip.height)) holds[first + unit] = true;
                }
            }
        }
        for (std::size_t unit = 0; unit < holds.size(); ++unit) (holds[unit] ? visible : empty).push_back(unit);
        Require(empty.size() == shape.emptyUnits, "storage padding blocks: the surface has " + std::to_string(empty.size()) + " units without texels");
        Fill(0x10000000u);
    }

    std::size_t Units() const { return static_cast<std::size_t>(geometry.guestBytes / UnitBytes); }
    std::size_t Texels() const { return texels; }
    std::span<const std::size_t> Visible() const { return visible; }
    std::span<const std::size_t> Empty() const { return empty; }
    std::span<std::uint32_t> Words() const { return {reinterpret_cast<std::uint32_t*>(static_cast<std::uintptr_t>(address)), Units() * UnitWords}; }
    std::span<std::uint32_t> Unit(std::size_t unit) const { return Words().subspan(unit * UnitWords, UnitWords); }
    std::vector<std::uint32_t> Snapshot() const { return {Words().begin(), Words().end()}; }

    void FillUnit(std::size_t unit, std::uint32_t base) const {
        auto words = Unit(unit);
        for (std::size_t word = 0; word < words.size(); ++word) words[word] = base + static_cast<std::uint32_t>(unit * UnitWords + word);
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

    void Fill(std::uint32_t base) const {
        for (std::size_t unit = 0; unit < Units(); ++unit) FillUnit(unit, base);
    }

    std::shared_ptr<StorageTexture> Create(std::uint32_t format = Format32UInt) {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        auto image = StorageTexture::Create(context, detiler, Resource(shape, address, format), 0);
        Require(image->BlockUnits(), "storage padding blocks: the image is not tracked in 64 KiB units");
        image->SetCached(true);
        return image;
    }

    void Refresh(StorageTexture& image) const {
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            image.Refresh();
        }
        device.WaitIdle();
    }

    void Flush(std::size_t firstUnit, std::size_t units) const {
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            Require(StorageTexture::FlushPending(address + firstUnit * UnitBytes, units * UnitBytes, nullptr, "test"), "storage padding blocks: nothing was pending in the flushed units");
        }
        device.WaitIdle();
    }

    void ClearAndMark(StorageTexture& image) const {
        device.WaitIdle();
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Graphics::CommandBatch batch(context);
        Barrier(batch.Handle());
        VkClearColorValue value{};
        std::fill(std::begin(value.uint32), std::end(value.uint32), Cleared);
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
        context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(batch.Handle(), image.Image(), VK_IMAGE_LAYOUT_GENERAL, &value, 1, &range);
        Barrier(batch.Handle());
        batch.SubmitAndWait();
        image.MarkDirty();
    }

    std::vector<std::uint32_t> Read(const StorageTexture& image) const {
        device.WaitIdle();
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        std::vector<VkBufferImageCopy> regions;
        std::size_t words = 0;
        for (std::uint32_t level = 0; level < geometry.mips.size(); ++level) {
            const auto& mip = geometry.mips[level];
            const auto depth = geometry.imageDepth > 1u ? std::max(geometry.imageDepth >> level, 1u) : 1u;
            regions.push_back({words * sizeof(std::uint32_t), 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1}, {0, 0, 0}, {mip.width, mip.height, depth}});
            words += std::size_t{mip.width} * mip.height * depth;
        }
        Graphics::Buffer readback(context, words * sizeof(std::uint32_t), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        Graphics::CommandBatch batch(context);
        Barrier(batch.Handle());
        context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(batch.Handle(), image.Image(), VK_IMAGE_LAYOUT_GENERAL, readback.Handle(), static_cast<std::uint32_t>(regions.size()), regions.data());
        Barrier(batch.Handle());
        batch.SubmitAndWait();
        std::vector<std::uint32_t> read(words);
        std::memcpy(read.data(), readback.Bytes().data(), words * sizeof(std::uint32_t));
        return read;
    }

    const Graphics::HostImport* Import(std::uint64_t begin, std::size_t bytes) const {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        return Graphics::HostImportFor(context, begin, bytes);
    }

    void RequireStored(std::span<const std::uint32_t> before, std::span<const std::size_t> stored, std::size_t texelCount) const {
        std::size_t cleared = 0;
        for (std::size_t unit = 0; unit < Units(); ++unit) {
            const bool written = std::find(stored.begin(), stored.end(), unit) != stored.end();
            const auto words = Unit(unit);
            for (std::size_t word = 0; word < words.size(); ++word) {
                if (written && words[word] == Cleared) ++cleared;
                else Require(words[word] == before[unit * UnitWords + word], "storage padding blocks: unit " + std::to_string(unit) + " lost guest bytes that hold no texel");
            }
        }
        Require(cleared == texelCount, "storage padding blocks: " + std::to_string(cleared) + " of " + std::to_string(texelCount) + " texels were stored");
    }

private:
    void Barrier(VkCommandBuffer commands) const {
        const VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
    }

    AgcDriver::VulkanDevice& device;
    const Shape& shape;
    Graphics::Context context;
    Graphics::TextureDetiler detiler;
    std::uint64_t address = 0;
    Graphics::SurfaceGeometry geometry;
    std::vector<std::size_t> visible;
    std::vector<std::size_t> empty;
    std::size_t texels = 0;
};

std::size_t BytesOf(const Shape& shape) {
    return static_cast<std::size_t>(Graphics::DescribeSurface(Resource(shape, 0, Format32UInt)).guestBytes);
}

bool Available(bool available, const std::string& what) {
    if (available) return true;
    Require(std::getenv("ANYPS5_REQUIRE_VULKAN") == nullptr, "storage padding blocks: this case requires " + what);
    std::printf("skipped, %s are unavailable\n", what.c_str());
    return false;
}

bool Upload(AgcDriver::VulkanDevice& device, const Shape& shape) {
    const GuestBlock block(BytesOf(shape));
    Surface surface(device, shape, block.Address());
    const auto image = surface.Create();
    const auto first = surface.Read(*image);
    for (const auto unit : surface.Empty()) {
        surface.FillUnit(unit, 0x20000000u);
        surface.Refresh(*image);
        Require(surface.Read(*image) == first, "storage padding blocks: a processor store that reaches no texel changed the image");
    }
    for (const auto unit : surface.Visible()) {
        surface.FillUnit(unit, 0x30000000u);
        surface.FillUnit(surface.Empty().front(), 0x30000000u + static_cast<std::uint32_t>(unit));
        surface.Refresh(*image);
    }
    const auto expected = surface.Read(*surface.Create());
    Require(expected != first, "storage padding blocks: the processor stores changed no texel");
    Require(surface.Read(*image) == expected, "storage padding blocks: the image differs from one made from the same memory");
    return true;
}

bool WriteBack(AgcDriver::VulkanDevice& device, const Shape& shape) {
    const GuestBlock block(BytesOf(shape));
    Surface surface(device, shape, block.Address());
    const auto image = surface.Create();
    const auto before = surface.Snapshot();
    surface.ClearAndMark(*image);
    for (const auto unit : surface.Empty()) surface.Flush(unit, 1);
    surface.RequireStored(before, {}, 0);
    Require(image->Dirty(), "storage padding blocks: flushing units without texels dropped the other results");
    for (const auto unit : surface.Visible()) surface.Flush(unit, 1);
    surface.RequireStored(before, surface.Visible(), surface.Texels());
    Require(!image->Dirty(), "storage padding blocks: flushing every unit left the image pending");
    return true;
}

bool WriteBackAcrossSlabs(AgcDriver::VulkanDevice& device, const Shape& shape) {
    if (!Available(Graphics::UnitShadowEnabled(), "unit shadows")) return false;
    const auto bytes = BytesOf(shape);
    constexpr std::size_t Reserved = std::size_t{20} << 20u;
    const GuestBlock block(Reserved);
    Surface probe(device, shape, block.Address());
    const auto* import = probe.Import(block.Address(), Reserved);
    if (!Available(import != nullptr, "host imports")) return false;
    const auto boundary = Graphics::SlabBoundary(*import, block.Address() + bytes);
    Require(boundary + bytes <= block.Address() + Reserved, "storage padding blocks: the guest block holds no slab boundary");
    Surface surface(device, shape, boundary - probe.Empty().front() * UnitBytes);
    const auto image = surface.Create();
    const auto before = surface.Snapshot();
    surface.ClearAndMark(*image);
    const auto retiles = StorageTexture::SlabRetiles();
    surface.Flush(0, surface.Units());
    Require(StorageTexture::SlabRetiles() != retiles, "storage padding blocks: no window was retiled into the slabs");
    surface.RequireStored(before, surface.Visible(), surface.Texels());
    return true;
}

bool Borrow(AgcDriver::VulkanDevice& device, const Shape& shape) {
    const GuestBlock block(BytesOf(shape));
    Surface surface(device, shape, block.Address());
    const auto image = surface.Create();
    const auto alias = surface.Create(Format32Float);
    if (!Available(surface.Import(block.Address(), BytesOf(shape)) != nullptr, "host imports")) return false;
    const auto before = surface.Snapshot();
    surface.ClearAndMark(*alias);
    for (const auto unit : surface.Visible()) surface.Flush(unit, 1);
    surface.Refresh(*image);
    Require(alias->Dirty(), "storage padding blocks: the refresh stored the alias instead of borrowing from it");
    const auto texels = surface.Read(*image);
    Require(std::all_of(texels.begin(), texels.end(), [](std::uint32_t texel) { return texel == Cleared; }), "storage padding blocks: the image lacks the results of its alias");
    surface.Refresh(*image);
    surface.Flush(0, surface.Units());
    surface.RequireStored(before, surface.Visible(), surface.Texels());
    return true;
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto& context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        if (context.driverId == VK_DRIVER_ID_MESA_LLVMPIPE) Graphics::SetImportWatch(context, Graphics::ImportWatch::Watch);
        struct Check {
            const char* name;
            bool (*run)(AgcDriver::VulkanDevice&, const Shape&);
            bool planarOnly;
        };
        constexpr std::array Checks{Check{"upload", &Upload, false}, Check{"write-back", &WriteBack, false}, Check{"write-back across slabs", &WriteBackAcrossSlabs, true}, Check{"borrow", &Borrow, false}};
        std::size_t failed = 0;
        std::size_t skipped = 0;
        for (const auto& check : Checks) {
            for (const auto& shape : Shapes) {
                if (check.planarOnly && shape.depth > 1u) continue;
                try {
                    const bool ran = check.run(*device, shape);
                    if (!ran) ++skipped;
                    std::printf("%s: %s, %s\n", ran ? "passed" : "not run", check.name, shape.name);
                } catch (const std::exception& error) {
                    ++failed;
                    std::printf("failed: %s, %s: %s\n", check.name, shape.name, error.what());
                }
                std::fflush(stdout);
            }
        }
        if (failed != 0) return 1;
        return skipped == 0 ? 0 : VulkanTestSkipped;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
