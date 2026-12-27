#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "HostImportWatch.hpp"
#include "VulkanTestDevice.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

namespace Graphics = AgcDriver::Graphics;
using Graphics::Require;
using Graphics::StorageTexture;

constexpr std::size_t Unit = 0x10000;
constexpr std::size_t Units = 32;
constexpr std::size_t MemoryBytes = Units * Unit;
constexpr std::size_t PieceBytes = 0x1000;
constexpr std::size_t ImageUnits = 4;
constexpr std::uint32_t Side = 256;
constexpr int CpuGpuReadWrite = 0x33;
constexpr std::uint32_t Untouched = 0x29292929u;
constexpr std::uint32_t Older = 0x11223344u;
constexpr std::uint32_t Stored = 0x5afe5afeu;
constexpr std::uint32_t White = 0xffffffffu;

class DirectMemory {
public:
    DirectMemory() { Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, MemoryBytes, Unit, 0, &physical) == 0, "unwatched shadow: cannot allocate direct memory"); }
    ~DirectMemory() { sceKernelReleaseDirectMemory(physical, MemoryBytes); }

    DirectMemory(const DirectMemory&) = delete;
    DirectMemory& operator=(const DirectMemory&) = delete;

    std::int64_t Physical() const { return physical; }

private:
    std::int64_t physical = 0;
};

class Mapping {
public:
    explicit Mapping(const DirectMemory& memory, std::size_t alignment = Unit) {
        Require(sceKernelMapDirectMemory(&address, MemoryBytes, CpuGpuReadWrite, 0, memory.Physical(), alignment) == 0, "unwatched shadow: cannot map direct memory");
    }

    ~Mapping() { sceKernelMunmap(Address(), MemoryBytes); }

    Mapping(const Mapping&) = delete;
    Mapping& operator=(const Mapping&) = delete;

    std::uint64_t Address(std::size_t unit = 0) const { return reinterpret_cast<std::uint64_t>(address) + unit * Unit; }
    void Fill(std::uint32_t word) const {
        for (std::size_t offset = 0; offset < MemoryBytes; offset += sizeof(word)) std::memcpy(static_cast<std::byte*>(address) + offset, &word, sizeof(word));
    }
    void Store(std::size_t offset, std::uint32_t word) const { std::memcpy(static_cast<std::byte*>(address) + offset, &word, sizeof(word)); }
    void RequireWords(std::size_t begin, std::size_t end, std::uint32_t expected, const std::string& what) const {
        std::size_t wrong = 0;
        std::uint32_t first = 0;
        for (std::size_t offset = begin; offset < end; offset += sizeof(first)) {
            std::uint32_t word = 0;
            std::memcpy(&word, static_cast<const std::byte*>(address) + offset, sizeof(word));
            if (word != expected && wrong++ == 0) first = word;
        }
        std::array<char, 96> text{};
        std::snprintf(text.data(), text.size(), "%zu of %zu words, the first is 0x%08x instead of 0x%08x", wrong, (end - begin) / sizeof(first), first, expected);
        Require(wrong == 0, "unwatched shadow: " + what + ": wrong are " + text.data());
    }

private:
    void* address = nullptr;
};

class Fixture {
public:
    explicit Fixture(AgcDriver::VulkanDevice& device) : device(device), context(AgcDriver::VulkanDeviceTestAccess::ContextOf(device)), detiler(context) { context.detiler = &detiler; }

    const Graphics::Context& GraphicsContext() const { return context; }
    void Finish() const { device.WaitIdle(); }

    Graphics::ShadowedRange FillSlab(const Graphics::HostImport& import, std::uint64_t address, std::size_t bytes, std::uint32_t word) const {
        auto* recorder = Graphics::Recorder::Active();
        Require(recorder != nullptr, "unwatched shadow: no active recorder");
        AgcDriver::GuestMemory::CollectWritesUncached(address & ~std::uint64_t{Unit - 1}, Unit);
        const auto destination = Graphics::ShadowDestinationFor(context, import, address, address + bytes);
        Require(destination.has_value(), "unwatched shadow: the import has no slab for the bytes");
        const auto commands = recorder->Commands();
        recorder->Keep(destination->slab);
        context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, destination->buffer, destination->offset, bytes, word);
        constexpr VkAccessFlags later = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, later);
        recorder->MarkCovered(later);
        return {address, address + bytes, destination->slab};
    }

    void StoreImage(std::uint64_t address, std::uint32_t word) {
        Graphics::GuestTextureResource surface{};
        surface.baseAddress = address;
        surface.width = Side;
        surface.height = Side;
        surface.mipCount = 1;
        surface.tileMode = Graphics::TextureTileMode::kR64KBX;
        surface.dimension = Graphics::TextureDimension::k2D;
        surface.format = 56;
        surface.dstSelX = 4;
        surface.dstSelY = 5;
        surface.dstSelZ = 6;
        surface.dstSelW = 7;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            const auto image = StorageTexture::Create(context, detiler, surface, 0);
            Require(image->GuestBytes() == ImageUnits * Unit, "unwatched shadow: the image has another size in memory");
            image->Refresh();
            auto* recorder = Graphics::Recorder::Active();
            Require(recorder != nullptr, "unwatched shadow: no active recorder");
            constexpr std::size_t bytes = std::size_t{Side} * Side * sizeof(word);
            const auto texels = std::make_shared<Graphics::DeviceBuffer>(context, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
            const auto commands = recorder->Commands();
            recorder->Keep(image);
            recorder->Keep(texels, bytes);
            context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, texels->Handle(), 0, VK_WHOLE_SIZE, word);
            Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
            const VkBufferImageCopy region{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {Side, Side, 1}};
            context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, texels->Handle(), image->Image(), VK_IMAGE_LAYOUT_GENERAL, 1, &region);
            Graphics::RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
            image->MarkDirty();
            StorageTexture::FlushPending(address, ImageUnits * Unit, nullptr, "test");
        }
        device.WaitIdle();
    }

    const Graphics::HostImport& Import(std::uint64_t address, std::size_t bytes) const {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto* import = Graphics::HostImportFor(context, address, bytes, Graphics::ImportRequester::Access);
        Require(import != nullptr, "unwatched shadow: cannot import the memory");
        return *import;
    }

private:
    AgcDriver::VulkanDevice& device;
    Graphics::Context context;
    Graphics::TextureDetiler detiler;
};

void StoresWholeUnit(const Fixture& fixture, const Graphics::HostImport& import, const Mapping& memory) {
    constexpr std::size_t unit = 2;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto range = fixture.FillSlab(import, memory.Address(unit), Unit, Stored);
        AgcDriver::GuestMemory::Unwatch(memory.Address(unit), Unit);
        Graphics::MarkShadowed(import, std::span(&range, 1), 0);
    }
    fixture.Finish();
    memory.RequireWords(unit * Unit, (unit + 1) * Unit, Stored, "a unit whose memory left the write watch during its store");
    Require(!Graphics::AnyShadowedOverlaps(memory.Address(unit), Unit), "unwatched shadow: a unit outside the write watch still waits in its slab");
    memory.Store(unit * Unit, White);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Graphics::PublishShadow(memory.Address(unit), Unit, Graphics::PublishScope::Whole, Graphics::PublishReason::Other);
    }
    fixture.Finish();
    memory.RequireWords(unit * Unit, unit * Unit + sizeof(White), White, "a word the processor stored after the unit's results");
}

void StoresOlderPieces(const Fixture& fixture, const Graphics::HostImport& import, const Mapping& memory) {
    constexpr std::size_t unit = 5;
    const auto begin = memory.Address(unit);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto older = fixture.FillSlab(import, begin, PieceBytes, Older);
        Graphics::MarkShadowed(import, std::span(&older, 1), AgcDriver::GuestMemory::TrackerGeneration());
        const auto neighbour = fixture.FillSlab(import, begin + Unit, Unit, Older);
        Graphics::MarkShadowed(import, std::span(&neighbour, 1), AgcDriver::GuestMemory::TrackerGeneration());
        Require(Graphics::AnyShadowedOverlaps(begin, PieceBytes), "unwatched shadow: a watched unit's results do not wait in its slab");
        const std::array ranges{fixture.FillSlab(import, begin + 2 * PieceBytes, PieceBytes, Stored), fixture.FillSlab(import, begin + 4 * PieceBytes, PieceBytes, Stored)};
        AgcDriver::GuestMemory::Unwatch(begin, Unit);
        Graphics::MarkShadowed(import, ranges, 0);
        Require(!Graphics::AnyShadowedOverlaps(begin, Unit), "unwatched shadow: a unit with older results still waits in its slab");
        Require(Graphics::AnyShadowedOverlaps(begin + Unit, Unit), "unwatched shadow: the watched unit beside the store no longer waits in its slab");
        Graphics::PublishShadow(begin + Unit, Unit, Graphics::PublishScope::Whole, Graphics::PublishReason::Other);
    }
    fixture.Finish();
    const auto piece = [&](std::size_t index, std::uint32_t expected, const std::string& what) { memory.RequireWords(unit * Unit + index * PieceBytes, unit * Unit + (index + 1) * PieceBytes, expected, what); };
    piece(0, Older, "older results of a unit whose memory left the write watch");
    piece(1, Untouched, "memory between a unit's older and newer results");
    piece(2, Stored, "the first newer piece of a unit whose memory left the write watch");
    piece(3, Untouched, "memory between two newer pieces of a unit");
    piece(4, Stored, "the second newer piece of a unit whose memory left the write watch");
    memory.RequireWords(unit * Unit + 5 * PieceBytes, (unit + 1) * Unit, Untouched, "memory after a unit's results");
    memory.RequireWords((unit + 1) * Unit, (unit + 2) * Unit, Older, "a watched unit beside a unit whose memory left the write watch");
}

void StoresPiecesInsideOlderResults(const Fixture& fixture, const Graphics::HostImport& import, const Mapping& memory) {
    constexpr std::size_t unit = 14;
    const auto begin = memory.Address(unit);
    std::uint64_t published = 0;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto older = fixture.FillSlab(import, begin, 5 * PieceBytes, Older);
        Graphics::MarkShadowed(import, std::span(&older, 1), AgcDriver::GuestMemory::TrackerGeneration());
        const std::array ranges{fixture.FillSlab(import, begin + 2 * PieceBytes, PieceBytes, Stored), fixture.FillSlab(import, begin + 4 * PieceBytes, PieceBytes, Stored)};
        AgcDriver::GuestMemory::Unwatch(begin, Unit);
        const auto before = Graphics::PublishedUnwatchedBytes();
        Graphics::MarkShadowed(import, ranges, 0);
        published = Graphics::PublishedUnwatchedBytes() - before;
        Require(!Graphics::AnyShadowedOverlaps(begin, Unit), "unwatched shadow: a unit whose older results hold both newer pieces still waits in its slab");
    }
    fixture.Finish();
    Require(published == 5 * PieceBytes, "unwatched shadow: a unit whose older results hold both newer pieces was copied in overlapping parts: " + std::to_string(published) + " bytes copied for " + std::to_string(5 * PieceBytes));
    const auto piece = [&](std::size_t index, std::uint32_t expected, const std::string& what) { memory.RequireWords(unit * Unit + index * PieceBytes, unit * Unit + (index + 1) * PieceBytes, expected, what); };
    piece(0, Older, "older results before two newer pieces inside them");
    piece(1, Older, "older results right before the first newer piece");
    piece(2, Stored, "the first newer piece inside older results");
    piece(3, Older, "older results between two newer pieces inside them");
    piece(4, Stored, "the second newer piece inside older results");
    memory.RequireWords(unit * Unit + 5 * PieceBytes, (unit + 1) * Unit, Untouched, "memory after older results that hold two newer pieces");
}

void StoresImageMappedTwice(Fixture& fixture, const DirectMemory& direct, const Mapping& memory) {
    constexpr std::size_t unit = 8;
    const Mapping other(direct, 2 * Unit);
    const auto watched = [&] { return AgcDriver::GuestMemory::Watched(memory.Address(unit), ImageUnits * Unit); };
    for (const auto word : {Stored, White}) {
        const bool before = watched();
        fixture.StoreImage(memory.Address(unit), word);
        std::printf("an image store of 0x%08x: its memory %s watched before it and %s after it\n", word, before ? "was" : "was not", watched() ? "was" : "was not");
        memory.RequireWords(unit * Unit, (unit + ImageUnits) * Unit, word, "an image in memory that was mapped a second time after its import");
        other.RequireWords(unit * Unit, (unit + ImageUnits) * Unit, word, "the other mapping of an image's memory");
    }
}

int Run() {
    auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    Fixture fixture(*device);
    if (fixture.GraphicsContext().hostImportAlignment == 0 || !Graphics::UnitShadowEnabled()) {
        std::puts("skipped, host imports or unit shadows are unavailable");
        return VulkanTestSkipped;
    }
    const DirectMemory direct;
    const Mapping memory(direct);
    memory.Fill(Untouched);
    const auto& import = fixture.Import(memory.Address(), MemoryBytes);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        if (!HostImportsKeepWriteWatch(fixture.GraphicsContext())) return VulkanTestSkipped;
    }
    if (!AgcDriver::GuestMemory::Watched(memory.Address(), MemoryBytes)) {
        std::puts("skipped, the host import of the memory is compared, not write-watched: unit shadows cover write-watched memory only");
        return VulkanTestSkipped;
    }
    int failures = 0;
    const auto check = [&](const auto& stores) {
        try {
            stores();
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            ++failures;
        }
    };
    check([&] { StoresWholeUnit(fixture, import, memory); });
    check([&] { StoresOlderPieces(fixture, import, memory); });
    check([&] { StoresPiecesInsideOlderResults(fixture, import, memory); });
    check([&] { StoresImageMappedTwice(fixture, direct, memory); });
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Graphics::ClearHostImports(device->Device());
    }
    if (failures != 0) return 1;
    std::puts("unwatched shadow tests passed");
    return 0;
}

}

int main() {
    int result = 1;
    try {
        result = Run();
        LibcRunShutdown_nid_postfix();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return result;
}
