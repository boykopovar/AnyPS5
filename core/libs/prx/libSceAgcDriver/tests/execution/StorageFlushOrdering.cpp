#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "Recompiler.hpp"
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
#include <cstdlib>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <span>
#include <string_view>
#include <stdexcept>
#include <string>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::size_t BlockBytes = 1u << 20u;
constexpr std::uint32_t Width = 256;
constexpr std::uint32_t Height = 128;
constexpr std::size_t ImageBytes = Width * Height * 4u;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Initial = 0x3f800000u;
constexpr std::uint32_t Stored = 0x11111111u;
constexpr std::uint32_t Overwritten = 0x22222222u;
constexpr std::uint32_t Restored = 0x33333333u;
constexpr std::size_t OverwrittenDword = 0x100u / 4u;
constexpr std::size_t FarDword = 100u * Width;
constexpr std::uint32_t Filled = 0x33333333u;
constexpr std::size_t FillBytes = 4096u;
constexpr std::size_t FillPast = 0x10000u;
constexpr std::size_t ShadowUnitBytes = 0x10000u;
constexpr std::uint32_t Standard256B = 1u;
constexpr std::uint32_t SlabWord = 0x5ad0beefu;

alignas(256) constexpr std::array<std::uint32_t, 11> StoreImageCode{0x7e000280u, 0x7e020280u, 0x7e0402ffu, Stored, 0xf0200108u, 0x00010200u, 0x7e0202ffu, 0x00000064u, 0xf0200108u, 0x00010200u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 11> RestoreImageCode{0x7e000280u, 0x7e020280u, 0x7e0402ffu, Restored, 0xf0200108u, 0x00010200u, 0x7e0202ffu, 0x00000064u, 0xf0200108u, 0x00010200u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 7> StoreGlobalCode{0x7e000208u, 0x7e020209u, 0x7e0402ffu, Overwritten, 0xdc708100u, 0x007d0200u, 0xbf810000u};

class GuestBlock {
public:
    explicit GuestBlock(bool watched, std::size_t bytes = BlockBytes, std::size_t trim = 0) : watched(watched), bytes(bytes), trim(trim) {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, 65536));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
        constexpr std::uintptr_t alignment = 65536;
        void* mapped = mmap(nullptr, bytes + alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + alignment - 1) & ~(alignment - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + bytes != begin + bytes + alignment) munmap(reinterpret_cast<void*>(aligned + bytes), begin + alignment - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            if (watched) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
        }
#endif
        Require(block != nullptr, "storage flush ordering: cannot allocate the guest block");
        Require(!watched || AgcDriver::GuestMemory::Watched(Address(), bytes), "storage flush ordering: the guest block is not write-watched");
        std::fill(Words(), Words() + bytes / 4u, Initial);
        GuestAllocations::Mutation().Add(block + trim, bytes - 2u * trim, true, true, true);
        AgcDriver::GuestMemory::CollectWritesUncached(Address(), bytes);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block + trim);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, bytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, bytes);
#else
        munmap(block, bytes);
        if (watched) GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, bytes);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint32_t* Words() const { return reinterpret_cast<std::uint32_t*>(block); }
    std::uint64_t Address() const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block)); }
    std::size_t Bytes() const { return bytes; }

private:
    bool watched;
    std::size_t bytes;
    std::size_t trim;
    std::uint8_t* block = nullptr;
};

ShaderRecompiler::RecompileResult Compile(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, const ShaderRecompiler::SpirvTarget& target) {
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{64u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {64u, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

std::vector<std::uint32_t> ImageUserData(std::uint64_t base, std::uint32_t tileMode = 0u) {
    std::vector<std::uint32_t> userData(12, 0u);
    userData[4] = static_cast<std::uint32_t>(base >> 8u);
    userData[5] = static_cast<std::uint32_t>((base >> 40u) & 0xffu) | (Format32UInt << 20u) | (((Width - 1u) & 3u) << 30u);
    userData[6] = ((Width - 1u) >> 2u) | ((Height - 1u) << 14u);
    userData[7] = 0xfacu | (tileMode << 20u) | (Type2D << 28u);
    return userData;
}

std::vector<std::uint32_t> GlobalUserData(std::uint64_t base) {
    std::vector<std::uint32_t> userData(10, 0u);
    userData[8] = static_cast<std::uint32_t>(base);
    userData[9] = static_cast<std::uint32_t>(base >> 32u);
    return userData;
}

bool AddressBasedStorePending(std::uint64_t image, bool open) {
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto* recorder = AgcDriver::Graphics::Recorder::Active();
    const auto read = recorder != nullptr ? recorder->DescribePendingRead(image + ImageBytes, 4u) : std::nullopt;
    return read.has_value() && read->kind == AgcDriver::Graphics::Recorder::ReadKind::AddressBased && read->open == open;
}

bool OpenBatchWrites(std::uint64_t address, std::size_t bytes) {
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto* recorder = AgcDriver::Graphics::Recorder::Active();
    return recorder != nullptr && recorder->OpenWriteOverlaps(address, bytes);
}

std::uint64_t StoreImage(AgcDriver::VulkanDevice& device, const GuestBlock& guest, std::size_t offset, std::uint32_t tileMode = 0u) {
    const auto image = guest.Address() + offset;
    const auto storeImage = Compile(StoreImageCode, ImageUserData(image, tileMode), device.Target());
    device.Dispatch(storeImage, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(StoreImageCode.data()));
    return image;
}

void Fill(AgcDriver::VulkanDevice& device, std::uint64_t address, std::size_t bytes, const std::string& what) {
    const std::array<std::uint32_t, 4> pattern{Filled, Filled, Filled, Filled};
    Require(device.FillBuffer(address, bytes, pattern), what + "the fill was not recorded on the GPU");
    Require(OpenBatchWrites(address, bytes), what + "the fill is not a write of the open batch");
}

void RunWriterOutsideLayers(AgcDriver::VulkanDevice& device, const GuestBlock& guest, std::size_t offset) {
    const std::string what = "storage flush ordering, writer outside the image's pending layers: ";
    const auto* words = guest.Words() + offset / 4u;
    const auto image = StoreImage(device, guest, offset);
    const auto fill = image + ImageBytes + FillPast;
    Fill(device, fill, FillBytes, what);
    Require(AgcDriver::Graphics::StorageTexture::FlushPending(image, static_cast<std::size_t>(fill + FillBytes - image), nullptr, "test"), what + "the image store left no results pending");
    Require(OpenBatchWrites(fill, FillBytes), what + "the flush submitted and waited for a writer its stores cannot overwrite");
    device.WaitIdle();
    Require(words[FarDword] == Stored, what + "the pending image's texel was not stored");
    Require(words[(ImageBytes + FillPast) / 4u] == Filled, what + "the fill's bytes did not land");
}

void RunWriterInsideLayer(AgcDriver::VulkanDevice& device, const GuestBlock& guest, std::size_t offset) {
    const std::string what = "storage flush ordering, writer inside the image's pending layer: ";
    const auto* words = guest.Words() + offset / 4u;
    const auto image = StoreImage(device, guest, offset);
    const auto fill = image + OverwrittenDword * 4u;
    Fill(device, fill, 16u, what);
    Require(AgcDriver::Graphics::StorageTexture::FlushPending(image, ImageBytes, nullptr, "test"), what + "the image store left no results pending");
    device.WaitIdle();
    Require(words[OverwrittenDword] == Filled, what + "the pending image's store put its older texels over a newer fill");
    Require(words[FarDword] == Stored, what + "the pending image's texel away from the newer fill was not stored");
}

void RunShadowedUnitUnderWriter(AgcDriver::VulkanDevice& device, const GuestBlock& guest) {
    const std::string what = "storage flush ordering, shadowed unit under a writer outside the flushed image's layers: ";
    if (!AgcDriver::Graphics::UnitShadowEnabled()) {
        std::puts("unit shadows are off: the shadowed-unit case is skipped");
        return;
    }
    const auto* shadowedWords = guest.Words();
    const auto* flushedWords = guest.Words() + (BlockBytes / 2u) / 4u;
    const auto shadowedImage = StoreImage(device, guest, 0, Standard256B);
    Require(AgcDriver::Graphics::StorageTexture::FlushPending(shadowedImage, ImageBytes, nullptr, "test", AgcDriver::Graphics::PublishScope::None), what + "the first image's store left no results pending");
    if (!AgcDriver::Graphics::AnyShadowedOverlaps(shadowedImage, ShadowUnitBytes) || !AgcDriver::Graphics::AnyShadowedOverlaps(shadowedImage + ShadowUnitBytes, ShadowUnitBytes)) {
        std::puts("the write-back did not retile both units into the unit shadow: the shadowed-unit case is skipped");
        return;
    }
    Fill(device, shadowedImage, ShadowUnitBytes, what);
    const auto flushedImage = StoreImage(device, guest, BlockBytes / 2u);
    Require(AgcDriver::Graphics::StorageTexture::FlushPending(shadowedImage, static_cast<std::size_t>(flushedImage + ImageBytes - shadowedImage), nullptr, "test"), what + "the second image's store left no results pending");
    Require(!OpenBatchWrites(shadowedImage, ShadowUnitBytes), what + "the flush did not wait for the writer over the shadowed unit it publishes");
    device.WaitIdle();
    Require(shadowedWords[0] == Filled, what + "the publish put the shadowed unit's older texels over a newer fill");
    Require(shadowedWords[ShadowUnitBytes / 4u - 1u] == Filled, what + "the fill's last dword did not land");
    Require(std::count(shadowedWords + ShadowUnitBytes / 4u, shadowedWords + ImageBytes / 4u, Stored) == 1, what + "the shadowed unit the fill did not touch was not published");
    Require(flushedWords[FarDword] == Stored, what + "the flushed image's texel was not stored");
}

void ShadowSpansAndPublish(const AgcDriver::Graphics::Context& context, std::uint64_t unit, std::span<const std::pair<std::size_t, std::size_t>> spans, std::uint32_t word, const std::string& what) {
    using namespace AgcDriver::Graphics;
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto* import = ExistingHostImportFor(context, unit + spans.front().first, spans.front().second - spans.front().first);
    Require(import != nullptr, what + "the guest block has no host import after the write-back");
    auto* recorder = Recorder::Active();
    Require(recorder != nullptr, what + "no active recorder");
    const auto inside = std::max(unit, import->base);
    AgcDriver::GuestMemory::CollectWritesUncached(inside, static_cast<std::size_t>(std::min(unit + ShadowUnitBytes, import->base + import->bytes) - inside));
    const auto destination = ShadowDestinationFor(context, *import, unit + spans.front().first, unit + spans.front().second);
    Require(destination.has_value(), what + "the import has no unit shadow for the unit");
    const auto commands = recorder->Commands();
    recorder->Keep(destination->slab);
    const auto slabUnit = destination->offset - spans.front().first;
    context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, destination->buffer, slabUnit, ShadowUnitBytes, word);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
    recorder->MarkCovered(VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
    std::vector<ShadowedRange> ranges;
    for (const auto& [from, to] : spans) ranges.push_back({unit + from, unit + to, destination->slab});
    MarkShadowed(*import, ranges, AgcDriver::GuestMemory::TrackerGeneration());
    Require(PublishShadow(unit, ShadowUnitBytes, PublishScope::Whole, PublishReason::Address) == 1, what + "the publish selected no unit");
    recorder->Sync();
}

void RequireQuarters(std::uint64_t unit, const std::array<std::uint32_t, 4>& expected, const std::string& what) {
    const auto* words = reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(unit));
    constexpr auto quarter = ShadowUnitBytes / 16u;
    for (std::size_t part = 0; part < expected.size(); ++part) {
        const auto matching = std::count(words + part * quarter, words + (part + 1u) * quarter, expected[part]);
        if (matching == static_cast<std::ptrdiff_t>(quarter)) continue;
        std::cout << what << "FAILED, quarter " << part << " has " << quarter - static_cast<std::size_t>(matching) << " dwords that are not 0x" << std::hex << expected[part] << std::dec << '\n';
        throw std::runtime_error(what + "the publish copied slab bytes no retile produced over the guest's, or left out retiled ones");
    }
}

void RunPartlyShadowedUnitPublish(AgcDriver::VulkanDevice& device, const GuestBlock& guest) {
    using namespace AgcDriver::Graphics;
    const std::string what = "storage flush ordering, publish of a unit retiled only in part: ";
    if (!UnitShadowEnabled()) {
        std::puts("unit shadows are off: the partly shadowed unit case is skipped");
        return;
    }
    const auto image = StoreImage(device, guest, 0, Standard256B);
    Require(StorageTexture::FlushPending(image, ImageBytes, nullptr, "test", PublishScope::None), what + "the image's store left no results pending");
    if (!AnyShadowedOverlaps(image, ShadowUnitBytes)) {
        std::puts("the write-back did not retile into the unit shadow: the partly shadowed unit case is skipped");
        return;
    }
    device.WaitIdle();
    const auto& context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    constexpr std::size_t quarter = ShadowUnitBytes / 4u;
    const auto half = guest.Address() + 4u * ShadowUnitBytes;
    const std::array halfSpan{std::pair{std::size_t{0}, 2u * quarter}};
    ShadowSpansAndPublish(context, half, halfSpan, SlabWord, what);
    device.WaitIdle();
    RequireQuarters(half, {SlabWord, SlabWord, Initial, Initial}, what);
    const auto apart = guest.Address() + 5u * ShadowUnitBytes;
    const std::string disjoint = "storage flush ordering, publish of a unit retiled in two disjoint spans: ";
    const std::array apartSpans{std::pair{std::size_t{0}, quarter}, std::pair{3u * quarter, 4u * quarter}};
    ShadowSpansAndPublish(context, apart, apartSpans, SlabWord, disjoint);
    device.WaitIdle();
    RequireQuarters(apart, {SlabWord, Initial, Initial, SlabWord}, disjoint);
    const std::string again = "storage flush ordering, publish of another span of a published unit: ";
    const std::array againSpan{std::pair{quarter, 2u * quarter}};
    ShadowSpansAndPublish(context, apart, againSpan, Overwritten, again);
    device.WaitIdle();
    RequireQuarters(apart, {SlabWord, Overwritten, Initial, SlabWord}, again);
}

void RunImportEdgeUnitPublish(AgcDriver::VulkanDevice& device, const GuestBlock& guest, std::size_t trim) {
    using namespace AgcDriver::Graphics;
    const std::string what = "storage flush ordering, publish of the import's partly covered first unit: ";
    if (!UnitShadowEnabled()) {
        std::puts("unit shadows are off: the import-edge unit case is skipped");
        return;
    }
    const auto& context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if (context.hostImportAlignment == 0 || trim % context.hostImportAlignment != 0) {
        std::puts("host imports cannot start inside a unit shadow unit: the import-edge unit case is skipped");
        return;
    }
    const auto image = StoreImage(device, guest, 2u * ShadowUnitBytes, Standard256B);
    Require(StorageTexture::FlushPending(image, ImageBytes, nullptr, "test", PublishScope::None), what + "the image's store left no results pending");
    if (!AnyShadowedOverlaps(image, ShadowUnitBytes)) {
        std::puts("the write-back did not retile into the unit shadow: the import-edge unit case is skipped");
        return;
    }
    device.WaitIdle();
    const auto* import = ExistingHostImportFor(context, image, ImageBytes);
    Require(import != nullptr && import->base == guest.Address() + trim && import->base + import->bytes == guest.Address() + guest.Bytes() - trim, what + "the host import does not cover exactly the registered range");
    constexpr std::size_t quarter = ShadowUnitBytes / 4u;
    const auto first = guest.Address();
    const std::array firstSpan{std::pair{trim, trim + quarter}};
    ShadowSpansAndPublish(context, first, firstSpan, SlabWord, what);
    device.WaitIdle();
    RequireQuarters(first, {Initial, SlabWord, Initial, Initial}, what);
    const auto last = guest.Address() + guest.Bytes() - ShadowUnitBytes;
    const std::string end = "storage flush ordering, publish of the import's partly covered last unit: ";
    const std::array lastSpan{std::pair{ShadowUnitBytes - trim - quarter, ShadowUnitBytes - trim}};
    ShadowSpansAndPublish(context, last, lastSpan, SlabWord, end);
    device.WaitIdle();
    RequireQuarters(last, {Initial, Initial, SlabWord, Initial}, end);
}

void RunShadowLiveRangeWords(AgcDriver::VulkanDevice& device, const GuestBlock& guest) {
    using namespace AgcDriver::Graphics;
    const std::string what = "storage flush ordering, unit shadow live-bit words across ranges: ";
    if (!UnitShadowEnabled()) {
        std::puts("unit shadows are off: the live-bit word case is skipped");
        return;
    }
    const auto image = StoreImage(device, guest, 0, Standard256B);
    Require(StorageTexture::FlushPending(image, ImageBytes, nullptr, "test", PublishScope::None), what + "the image's store left no results pending");
    if (!AnyShadowedOverlaps(image, ShadowUnitBytes)) {
        std::puts("the write-back did not retile into the unit shadow: the live-bit word case is skipped");
        return;
    }
    device.WaitIdle();
    const auto& context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto u = [&](std::size_t index) { return guest.Address() + index * ShadowUnitBytes; };
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto* import = ExistingHostImportFor(context, guest.Address(), guest.Bytes());
        Require(import != nullptr, what + "the guest block has no host import after the write-back");
        auto* recorder = Recorder::Active();
        Require(recorder != nullptr, what + "no active recorder");
        AgcDriver::GuestMemory::CollectWritesUncached(guest.Address(), guest.Bytes());
        const auto dstA = ShadowDestinationFor(context, *import, u(62), u(65));
        if (!dstA.has_value()) {
            std::puts("the unit shadow slab size splits units 62..64 across slabs: the live-bit word case is skipped");
            return;
        }
        const auto dstB = ShadowDestinationFor(context, *import, u(70), u(71));
        Require(dstB.has_value(), what + "the import has no unit shadow destination across words");
        const auto commands = recorder->Commands();
        recorder->Keep(dstA->slab);
        recorder->Keep(dstB->slab);
        context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, dstA->buffer, dstA->offset, 3u * ShadowUnitBytes, SlabWord);
        context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, dstB->buffer, dstB->offset, ShadowUnitBytes, SlabWord);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        recorder->MarkCovered(VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        const std::array<ShadowedRange, 2> ranges{{{u(62), u(65), dstA->slab}, {u(70), u(71), dstB->slab}}};
        MarkShadowed(*import, ranges, AgcDriver::GuestMemory::TrackerGeneration());
        recorder->Sync();
    }
    Require(!LiveUnitsClear(u(62), ShadowUnitBytes) && !LiveUnitsClear(u(63), ShadowUnitBytes) && !LiveUnitsClear(u(64), ShadowUnitBytes), what + "cross-word units not reported live");
    Require(!LiveUnitsClear(u(70), ShadowUnitBytes), what + "high-word sparse unit not reported live");
    Require(LiveUnitsClear(u(65), 5u * ShadowUnitBytes), what + "empty unit gap reported shadowed");
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 2> clearSpan{{{u(65), u(70)}, {u(71), u(75)}}};
    Require(!AnyShadowedOverlaps(clearSpan), what + "span overlap check matched empty gaps");
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 2> hitSpan{{{u(65), u(70)}, {u(64), u(65)}}};
    Require(AnyShadowedOverlaps(hitSpan), what + "span overlap check missed second-word live unit");
    const auto coalesced = LiveShadowedRanges(u(60), 12u * ShadowUnitBytes, PublishScope::Whole);
    Require(coalesced.size() == 2 && coalesced[0] == std::pair{u(62), u(65)} && coalesced[1] == std::pair{u(70), u(71)}, what + "live shadowed ranges did not coalesce across the 64-bit word boundary");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(PublishShadow(u(65), 5u * ShadowUnitBytes, PublishScope::Whole, PublishReason::Address) == 0, what + "empty-gap publish selected a unit");
        Require(PublishShadow(u(63), 2u * ShadowUnitBytes, PublishScope::Whole, PublishReason::Address) == 2, what + "cross-word publish did not select 2 units");
    }
    device.WaitIdle();
    Require(!LiveUnitsClear(u(62), ShadowUnitBytes) && LiveUnitsClear(u(63), 2u * ShadowUnitBytes) && !LiveUnitsClear(u(70), ShadowUnitBytes), what + "post-publish live bits mismatch");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(PublishShadow(u(62), 9u * ShadowUnitBytes, PublishScope::Whole, PublishReason::Address) == 2, what + "final sparse publish did not select remaining 2 units");
    }
    device.WaitIdle();
    Require(LiveUnitsClear(u(60), 12u * ShadowUnitBytes), what + "live bits still set after publishing all shadowed units");
}

void Run(AgcDriver::VulkanDevice& device, const GuestBlock& guest, std::size_t offset, bool submit, const char* name) {
    const auto* words = guest.Words() + offset / 4u;
    const auto image = guest.Address() + offset;
    const auto target = device.Target();
    const auto storeImage = Compile(StoreImageCode, ImageUserData(image), target);
    const auto storeGlobal = Compile(StoreGlobalCode, GlobalUserData(image), target);
    device.Dispatch(storeImage, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(StoreImageCode.data()));
    device.Dispatch(storeGlobal, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(StoreGlobalCode.data()));
    if (submit) {
        std::uint64_t serial = 0;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            serial = device.SubmitAndEpoch();
        }
        device.WaitRecorded(serial);
    }
    const std::string what = std::string("storage flush ordering, ") + name + ": ";
    Require(AddressBasedStorePending(image, !submit), what + "the address-based store was not pending in the expected batch at the flush");
    Require(AgcDriver::Graphics::StorageTexture::FlushPending(image, ImageBytes, nullptr, "test"), what + "the image store left no results pending");
    device.WaitIdle();
    Require(words[FarDword] == Stored, what + "the pending image's texel away from the newer write was not stored");
    Require(words[OverwrittenDword] == Overwritten, what + "the pending image's store put its older texels over a newer address-based store");
}

std::uint64_t OpenSerial() {
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto* recorder = AgcDriver::Graphics::Recorder::Active();
    Require(recorder != nullptr, "storage flush ordering: no active recorder");
    return recorder->OpenSerial();
}

bool WritesPending(std::uint64_t address, std::size_t bytes) {
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto* recorder = AgcDriver::Graphics::Recorder::Active();
    Require(recorder != nullptr, "storage flush ordering: no active recorder");
    return recorder->PendingWriteOverlaps(address, bytes);
}

bool CountStagedCopies = false;

std::array<std::uint64_t, 2> CopyTraceTotals() {
    const auto* trace = AgcDriver::PerformanceTrace::Thread();
    Require(trace != nullptr && AgcDriver::PerformanceTrace::Recording(), "storage flush ordering: copy-trace totals are disabled");
    std::array<std::uint64_t, 2> totals{};
    for (const auto& total : trace->Collect().totals) {
        if (std::string_view(total.scope) == "Graphics.Copy") totals[0] += total.count;
        if (std::string_view(total.scope) == "Graphics.Copy.bytes") totals[1] += total.count;
    }
    return totals;
}

void RunStoredAgain(AgcDriver::VulkanDevice& device, const GuestBlock& guest, std::size_t offset, std::size_t images, bool unrelated) {
    const auto first = guest.Address() + offset;
    const auto target = device.Target();
    std::vector<ShaderRecompiler::RecompileResult> stores, restores;
    for (std::size_t index = 0; index < images; ++index) {
        stores.push_back(Compile(StoreImageCode, ImageUserData(first + index * ImageBytes), target));
        restores.push_back(Compile(RestoreImageCode, ImageUserData(first + index * ImageBytes), target));
    }
    for (const auto& store : stores) device.Dispatch(store, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(StoreImageCode.data()));
    const std::string subject = "storage flush ordering, " + std::to_string(images) + (images == 1 ? " image" : " images") + (unrelated ? " under another stamped write" : "");
    const bool traced = CountStagedCopies && images == 1 && !unrelated;
    const auto copiesBefore = traced ? CopyTraceTotals() : std::array<std::uint64_t, 2>{};
    Require(AgcDriver::Graphics::StorageTexture::FlushPending(first, ImageBytes * images, nullptr, "test"), subject + " stored again in the open batch: the first store left no results pending");
    if (traced) {
        const auto copiesAfter = CopyTraceTotals();
        const auto commands = copiesAfter[0] - copiesBefore[0];
        const auto bytes = copiesAfter[1] - copiesBefore[1];
        Require(commands == 2u && bytes == 2u * ImageBytes, subject + " staged write-back: expected 2 copy commands and " + std::to_string(2u * ImageBytes) + " copy bytes in the trace, got " + std::to_string(commands) + " and " + std::to_string(bytes));
    }
    const auto& context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const bool imported = AgcDriver::Graphics::ExistingHostImportFor(context, first, ImageBytes * images) != nullptr;
    const bool compared = imported && AgcDriver::Graphics::ComparedHostImportCovers(context, first, ImageBytes * images);
    const bool skips = images == 1 && imported && !unrelated;
    const std::string what = subject + (imported ? compared ? " over a compared host import" : "" : " without a host import") + " stored again in the open batch: ";
    for (const auto& restore : restores) device.Dispatch(restore, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(RestoreImageCode.data()));
    if (unrelated) {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const std::array stamped{std::pair{first, first + ImageBytes}};
        AgcDriver::Graphics::Recorder::Active()->NoteStampedWrites(stamped);
    }
    const auto open = OpenSerial();
    const bool pending = WritesPending(first, ImageBytes * images);
    Require(AgcDriver::Graphics::StorageTexture::FlushPending(first, ImageBytes * images, nullptr, "test"), what + "the second store left no results pending");
    if (!compared || unrelated) {
        if (skips) Require(OpenSerial() == open, what + "the second store waited for the GPU to finish the image's own earlier store");
        else if (unrelated) Require(OpenSerial() != open, what + "the second store did not wait for a stamped write that is not the image's own");
        else Require(!pending || OpenSerial() != open, what + "the second store did not wait for the earlier store, which only a single image with a host import may skip");
    }
    device.WaitIdle();
    for (std::size_t index = 0; index < images; ++index) {
        const auto* words = guest.Words() + (offset + index * ImageBytes) / 4u;
        Require(words[0] == Restored && words[FarDword] == Restored, what + "the newer texels did not land over the earlier store");
    }
}

void RunStoredAloneAfterJoint(AgcDriver::VulkanDevice& device, const GuestBlock& guest, std::size_t offset) {
    const auto first = guest.Address() + offset;
    const auto target = device.Target();
    const std::array stores{Compile(StoreImageCode, ImageUserData(first), target), Compile(StoreImageCode, ImageUserData(first + ImageBytes), target)};
    const auto restore = Compile(RestoreImageCode, ImageUserData(first), target);
    for (const auto& store : stores) device.Dispatch(store, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(StoreImageCode.data()));
    const std::string what = "storage flush ordering, 1 image stored alone after a joint store of 2 images in the open batch: ";
    Require(AgcDriver::Graphics::StorageTexture::FlushPending(first, ImageBytes * 2u, nullptr, "test"), what + "the joint store left no results pending");
    const bool compared = AgcDriver::Graphics::ComparedHostImportCovers(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), first, ImageBytes * 2u);
    device.Dispatch(restore, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(RestoreImageCode.data()));
    const auto open = OpenSerial();
    const bool pending = WritesPending(first, ImageBytes * 2u);
    Require(AgcDriver::Graphics::StorageTexture::FlushPending(first, ImageBytes, nullptr, "test"), what + "the second store left no results pending");
    Require(compared || !pending || OpenSerial() != open, what + "the second store did not wait for the joint store, whose writes are not the image's own");
    device.WaitIdle();
    const auto* words = guest.Words() + offset / 4u;
    Require(words[0] == Restored && words[FarDword] == Restored, what + "the newer texels did not land over the joint store");
}

void RunPartialKeptRanges(AgcDriver::VulkanDevice& device, const GuestBlock& guest) {
    const auto first = guest.Address() + BlockBytes / 4u;
    const auto target = device.Target();
    const auto store = Compile(StoreImageCode, ImageUserData(first), target);
    const auto restore = Compile(RestoreImageCode, ImageUserData(first), target);
    device.Dispatch(store, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(StoreImageCode.data()));
    const std::string what = "storage flush ordering, write-back with CPU-kept ranges: ";
    Require(AgcDriver::Graphics::StorageTexture::FlushPending(first, ImageBytes, nullptr, "test"), what + "the initial image store left no results pending");
    device.Dispatch(restore, 1u, 1u, 1u, {}, reinterpret_cast<std::uintptr_t>(RestoreImageCode.data()));
    const auto keptBytes = std::min<std::size_t>(ShadowUnitBytes, ImageBytes);
    const auto keptWords = keptBytes / sizeof(std::uint32_t);
    auto* words = guest.Words() + (BlockBytes / 4u) / sizeof(std::uint32_t);
    std::fill(words, words + keptWords, Overwritten);
    const std::vector<std::uint32_t> outside(words + keptWords, words + ImageBytes / sizeof(std::uint32_t));
    const auto copiesBefore = CopyTraceTotals();
    Require(AgcDriver::Graphics::StorageTexture::FlushPending(first, ImageBytes, nullptr, "test"), what + "the second image store left no results pending");
    const auto copiesAfter = CopyTraceTotals();
    const auto copiedBytes = copiesAfter[1] - copiesBefore[1];
    const auto expectedBytes = ImageBytes - keptBytes;
    Require(copiedBytes == 2u * expectedBytes && copiedBytes < 2u * ImageBytes, what + "expected " + std::to_string(2u * expectedBytes) + " copied bytes across the kept ranges, got " + std::to_string(copiedBytes));
    device.WaitIdle();
    Require(std::all_of(words, words + keptWords, [](std::uint32_t word) { return word == Overwritten; }), what + "the CPU-kept range was changed by write-back");
    for (std::size_t index = 0; index < outside.size(); ++index) {
        const auto expected = keptWords + index == FarDword ? Restored : outside[index];
        Require(words[keptWords + index] == expected, what + "dword " + std::to_string(keptWords + index) + " outside the CPU-kept blocks holds " + std::to_string(words[keptWords + index]) + " after write-back, expected " + std::to_string(expected));
    }
}

}

int main(int argc, char** argv) {
    try {
        CountStagedCopies = argc > 1 && std::string(argv[1]) == "--stored-again" && std::getenv("APS5_NO_HOST_IMPORT") != nullptr;
        if (CountStagedCopies) {
            AgcDriver::PerformanceTrace::BindThread("storage flush ordering copy trace");
            AgcDriver::PerformanceTrace::SetOverlayTotals(true);
        }
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const bool watched = AgcDriver::GuestMemory::WriteWatched();
        GuestBlock guest(watched);
        if (argc > 1 && std::string(argv[1]) == "--stored-again") {
            RunStoredAgain(*device, guest, BlockBytes / 4u, 1, false);
            RunStoredAgain(*device, guest, BlockBytes / 8u * 5u, 2, false);
            RunStoredAgain(*device, guest, BlockBytes / 8u * 3u, 1, true);
            RunStoredAloneAfterJoint(*device, guest, BlockBytes / 8u * 5u);
            if (CountStagedCopies) RunPartialKeptRanges(*device, guest);
            std::puts("storage flush ordering stored-again tests passed");
            return 0;
        }
        if (!watched) std::puts("guest memory has no write watch: the writer-in-flight case is skipped");
        else if (!device->CanWaitUnlocked()) std::puts("the recorder cannot wait for the GPU without running completions: the writer-in-flight case is skipped");
        else Run(*device, guest, 0, true, "writer in flight");
        Run(*device, guest, BlockBytes / 2u, false, "writer in the open batch");
        RunStoredAgain(*device, guest, BlockBytes / 4u, 1, false);
        RunStoredAgain(*device, guest, BlockBytes / 8u * 5u, 2, false);
        RunStoredAgain(*device, guest, BlockBytes / 8u * 3u, 1, true);
        RunStoredAloneAfterJoint(*device, guest, BlockBytes / 8u * 5u);
        RunWriterOutsideLayers(*device, guest, BlockBytes / 4u);
        RunWriterInsideLayer(*device, guest, 3u * BlockBytes / 4u);
        GuestBlock shadowed(watched);
        RunShadowedUnitUnderWriter(*device, shadowed);
        GuestBlock partly(watched);
        RunPartlyShadowedUnitPublish(*device, partly);
        GuestBlock edge(watched, 2u * BlockBytes, ShadowUnitBytes / 4u);
        RunImportEdgeUnitPublish(*device, edge, ShadowUnitBytes / 4u);
        GuestBlock multi(watched, 6u * BlockBytes);
        RunShadowLiveRangeWords(*device, multi);
        std::puts("storage flush ordering tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
