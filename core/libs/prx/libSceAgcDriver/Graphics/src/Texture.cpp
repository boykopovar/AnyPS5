#include "prx/libc/include/HostThreadSlot.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MemoryAccounting.hpp"
#include "prx/libSceAgcDriver/Graphics/include/EpochProofCounters.hpp"
#include "prx/libSceAgcDriver/Execution/include/AsyncLog.hpp"
#include "prx/libSceAgcDriver/Execution/include/ResultWarnings.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/CaptureTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SlimMutex.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/PreciseWait.hpp"
#include "prx/libc/include/general/AtomicSharedPtr.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BufferPool.hpp"
#include "prx/libSceAgcDriver/Execution/include/DeviceFault.hpp"
#include "prx/libc/include/HostThreadSlot.hpp"
#include "prx/libSceAgcDriver/Execution/include/ThreadScratch.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SampleZeroColor.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/LabelDemand.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MapImportGate.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
// For the declaration of PendingStorageOverlaps, defined below.
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "ShaderCacheDirectory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "prx/libSceAgcDriver/Graphics/include/KeptUnits.hpp"
#include "prx/libSceAgcDriver/Graphics/include/WriteQuerySpans.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PageDigest.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ParallelCompare.hpp"
#include "prx/libSceAgcDriver/Graphics/include/HeadsetQueue.hpp"
#include "prx/libSceAgcDriver/Graphics/include/QueueSubmitter.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#ifdef _WIN32
#include "prx/libc/include/GuestArena.hpp"
#endif
#include "prx/libkernel/include/Api.hpp"
#include "RdnaDecoder/include/RdnaDecoder/RdnaDescriptorFormat.hpp"
#include "IntermediateRepresentation/include/IntermediateRepresentation/IrMetadata/BufferFormat.hpp"
#include <vulkan/vulkan_format_traits.hpp>
#include <algorithm>
#include <filesystem>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <string>
#include <stdexcept>
#include <vector>
#include <atomic>
#include <mutex>
#include <map>
#include <limits>
#include <exception>
#include <functional>
#include <optional>
#include <thread>
#include <unordered_map>
#include <utility>
#if defined(__APPLE__) || defined(__linux__)
#include <unistd.h>
#endif

namespace AgcDriver::Graphics {

namespace {

using SampledHeapBytes = std::array<std::uint64_t, VK_MAX_MEMORY_HEAPS>;

struct SampledMemoryCounters {
    std::mutex mutex;
    std::map<VkDevice, SampledHeapBytes> devices;
};

SampledMemoryCounters& SampledMemoryCounter() {
    static auto& counts = *new SampledMemoryCounters;
    return counts;
}

}

OwnedImage::~OwnedImage() {
    if (image) context.Function<PFN_vkDestroyImage>("vkDestroyImage")(context.device, image, nullptr);
    if (allocation) allocation.Reset();
    else ReleaseImageMemory(context, memory, memoryBytes, memoryType);
    if (!countedSampled) return;
    auto& counters = SampledMemoryCounter();
    std::lock_guard lock(counters.mutex);
    const auto entry = counters.devices.find(context.device);
    auto& heaps = entry->second;
    heaps[*MemoryHeap()] -= memoryBytes;
    if (std::all_of(heaps.begin(), heaps.end(), [](auto bytes) { return bytes == 0; })) counters.devices.erase(entry);
}

std::optional<std::uint32_t> OwnedImage::MemoryHeap() const {
    if (memoryBytes == 0 || memoryType >= std::min<std::uint32_t>(context.memory.memoryTypeCount, VK_MAX_MEMORY_TYPES)) return std::nullopt;
    const auto heap = context.memory.memoryTypes[memoryType].heapIndex;
    if (heap >= std::min<std::uint32_t>(context.memory.memoryHeapCount, VK_MAX_MEMORY_HEAPS)) return std::nullopt;
    return heap;
}

void OwnedImage::CountSampled() {
    if (countedSampled) return;
    const auto heap = MemoryHeap();
    if (!heap) return;
    auto& counters = SampledMemoryCounter();
    std::lock_guard lock(counters.mutex);
    counters.devices[context.device][*heap] += memoryBytes;
    countedSampled = true;
}

void OwnedImage::Allocate(const Context& device, const VkImageCreateInfo& imageInfo, const char* operation, bool newImage, bool budgeted) {
    Require(memory == VK_NULL_HANDLE && !allocation, "an owned image already has memory");
    allocation = AllocateImageMemory(device, image, imageInfo, operation, newImage, budgeted);
    memoryBytes = allocation.Size();
    memoryType = allocation.MemoryType();
    context.bufferPool = device.bufferPool;
}

namespace {

Recorder* recorderFor(const Context& context) {
    auto* recorder = Recorder::Active();
    return recorder != nullptr && recorder->Device() == context.device ? recorder : nullptr;
}

std::atomic<std::uint64_t>& eightBitWrites() {
    static std::atomic<std::uint64_t> writes{0};
    return writes;
}

// APS5_PROFILE_DRAW: accumulate texture setup phases and report every 200 textures.
struct TextureProfile {
    double allocate = 0, read = 0, gpu = 0, view = 0;
    std::uint64_t count = 0;
    std::uint64_t fromStorage = 0;
    double storageCreate = 0, storageWriteBack = 0, storageAlloc = 0, storageHostCopy = 0, storageGpu = 0, storageStore = 0;
    std::uint64_t storageCount = 0;
    std::uint64_t storageBytes = 0;
    std::uint64_t storageReused = 0;
    std::uint64_t storageDirectUploads = 0;
    std::uint64_t storageDirectWriteBacks = 0;
    // Sampled-texture uploads recorded into the open batch instead of waited for.
    std::uint64_t recordedUploads = 0;
    // GPU clears of fast-cleared storage images recorded into the open batch, and waited for in a
    // batch of their own (APS5_NO_RECORDED_CLEAR=1, or no recorder).
    std::uint64_t storageRecordedClears = 0;
    std::uint64_t storageWaitedClears = 0;
    std::uint64_t layerRows = 0;
    double layerRowsMs = 0;
};

TextureProfile& Profile() {
    static TextureProfile profile;
    return profile;
}

void keepStorageTexture(Recorder& recorder, std::shared_ptr<StorageTexture> texture) {
    if (texture == nullptr) return;
    if (!texture->Cached()) recorder.KeepBytes(texture.get(), static_cast<std::size_t>(texture->HeldBytes()));
    recorder.Keep(std::move(texture));
}

// APS5_PROFILE_DRAW, every 10 s on the [storage] line: storage image bytes uploaded by path
// (recorded DCC clear, direct detile from the import, CPU) and written back by the reason of the
// FlushPending that forced the write-back (the other callers name themselves: "refresh", "cache
// eviction", "explicit"). `flushReason` is set by the caller around its writeBack calls.
thread_local const char* flushReason = nullptr;
// Likewise what made an upload necessary: "first" (a new image), "keys" (the DCC keys changed),
// "cpu" (a CPU store stamped a changed unit), "flushed" (another image's results were stored over
// the surface by this refresh), "store" (a driver store: a fill, a copy, a label, an earlier
// write-back), "untracked" (no write stamps for the surface: every refresh re-uploads), "alias"
// (units taken from an alias image on the device); set by the constructor and Refresh around
// upload() and borrowUnits().
thread_local const char* uploadReason = "first";
// Block-unit traffic, per 10 s like the rest of the [storage] line: partial uploads and write-backs
// (count and bytes), write-backs that stored nothing (every selected block CPU-written), partial
// selections widened to every pending unit (the hysteresis in writeBack), units dropped as dead
// (DiscardPendingInside) and units an alias's own results superseded (markLayersPending); relaxed,
// reported only.
std::atomic<std::uint64_t> singlePassMoves{0}, slabRetiles{0}, paddingSeedCopies{0}, linearImportRetiles{0};
std::atomic<std::uint64_t> importRouteDirect{0}, importRouteHostBlocked{0}, importRouteOther{0};

static void noteImportRoute(std::atomic<std::uint64_t>& route) {
    route.fetch_add(1, std::memory_order_relaxed);
    static const bool stats = std::getenv("APS5_PIPELINE_STATS") != nullptr;
    if (!stats) return;
    static std::atomic<std::int64_t> reportedAt{0};
    const auto tenSeconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count() / 10;
    if (reportedAt.exchange(tenSeconds, std::memory_order_relaxed) == tenSeconds) return;
    AgcDriver::ProfilePrint_nid_no_patch("[import-writeback] (10 s): %llu retiled into the import, %llu eligible but copied (host-memory import), %llu other\n", static_cast<unsigned long long>(importRouteDirect.exchange(0)), static_cast<unsigned long long>(importRouteHostBlocked.exchange(0)), static_cast<unsigned long long>(importRouteOther.exchange(0)));
}
std::atomic<std::uint64_t> heldStoreWaits{0}, heldStoreWaitNs{0};
std::atomic<std::uint64_t> guestNewerWriteBacks{0}, guestNewerExactBytes{0}, guestNewerPageBytes{0};
std::atomic<std::uint64_t> partialUploads{0}, partialUploadBytes{0}, partialWriteBacks{0}, partialWriteBackBytes{0}, emptyWriteBacks{0}, coalescedWriteBacks{0}, unitsDropped{0}, unitsSuperseded{0}, clearHandOvers{0}, creationHandOvers{0}, handedOverSuperseded{0};
// FlushPending listings skipped because no pending unit of the image lay inside the range, images
// whose selected pending units were dropped because their memory is no longer registered (see
// writeBackLayers), and pending units a DCC clear -> uncompressed key flip kept as the texels
// (Refresh).
std::atomic<std::uint64_t> pretestSkipped{0}, unregisteredDropped{0}, keyFlipKept{0};
std::atomic<std::uint64_t> queuedReadHeld{0};
std::atomic<std::uint64_t> drawnStores{0}, drawnStoreRegions{0};
std::atomic<std::uint64_t> selectionHolds{0}, selectionHoldsEmpty{0}, selectionHoldWaitNs{0}, selectionHoldEmptyWaitNs{0};
// Images stored by a FlushPending after a hook skip of theirs (AccessKeptByCpu), of which by the
// hook for the read site of the last skip; images evictStale dropped (the [hooksync] and [storage] lines).
std::atomic<std::uint64_t> flushedAfterSkip{0}, flushedAfterSkipSameSite{0}, staleEvicted{0};
std::atomic<std::uint64_t> depthCopyTextures{0}, depthCopyRefreshes{0};
std::atomic<std::uint64_t> reuseLookupsHeld{0}, reuseLookupsChanged{0};
std::atomic<std::uint64_t> refreshesProved{0};
std::atomic<std::uint64_t> refreshesProvedPendingKeys{0};
std::atomic<std::uint64_t> untrackedCompares{0};
std::atomic<std::uint64_t> rewatchedConfirms{0};
std::atomic<std::uint64_t> guestSnapshots{0};

struct StorageTraffic {
    AgcDriver::Mutex mutex;
    std::map<std::string, std::pair<std::uint64_t, std::uint64_t>> writeBacks;
    std::array<std::pair<std::uint64_t, std::uint64_t>, 4> uploads{};
    std::map<std::string, std::pair<std::uint64_t, std::uint64_t>> uploadReasons;
    std::map<std::string, std::pair<std::uint64_t, std::uint64_t>> drawnStores;
    std::map<std::string, std::uint64_t> evictions;
    std::uint64_t directWriteBacks = 0;
    std::chrono::steady_clock::time_point lastReport = std::chrono::steady_clock::now();
};

StorageTraffic& Traffic() {
    static StorageTraffic traffic;
    return traffic;
}

struct DrawnPending {
    std::size_t images = 0;
    std::uint64_t bytes = 0;
    double oldestMs = 0;
};

DrawnPending drawnPending();

void reportStorageTraffic(StorageTraffic& traffic) {
    const auto now = std::chrono::steady_clock::now();
    if (now - traffic.lastReport < std::chrono::seconds(10)) return;
    traffic.lastReport = now;
    static constexpr const char* uploadNames[4] = {"clear", "direct", "cpu", "alias"};
    std::string line;
    char text[96];
    for (std::size_t i = 0; i < 4; ++i) {
        std::snprintf(text, sizeof(text), " %s %llu/%.1f", uploadNames[i], static_cast<unsigned long long>(traffic.uploads[i].first), traffic.uploads[i].second / 1048576.0);
        line += text;
        traffic.uploads[i] = {};
    }
    line += "; by reason:";
    for (const auto& [reason, totals] : traffic.uploadReasons) {
        std::snprintf(text, sizeof(text), " %llu/%.1f", static_cast<unsigned long long>(totals.first), totals.second / 1048576.0);
        line += " " + reason + text;
    }
    line += "; write-backs by reason (count/MiB):";
    for (const auto& [reason, totals] : traffic.writeBacks) {
        std::snprintf(text, sizeof(text), " %llu/%.1f", static_cast<unsigned long long>(totals.first), totals.second / 1048576.0);
        line += " " + reason + text;
    }
    line += "; evictions by reason (count/MiB flushed):";
    for (const auto& [reason, count] : traffic.evictions) {
        const auto flushed = traffic.writeBacks.find(reason);
        std::snprintf(text, sizeof(text), " %llu/%.1f", static_cast<unsigned long long>(count), flushed != traffic.writeBacks.end() ? flushed->second.second / 1048576.0 : 0.0);
        line += " " + reason + text;
    }
    std::string drawnLine;
    for (const auto& [reason, totals] : traffic.drawnStores) {
        std::snprintf(text, sizeof(text), " %llu/%.1f", static_cast<unsigned long long>(totals.first), totals.second / 1048576.0);
        drawnLine += " " + reason + text;
    }
    const auto drawn = drawnPending();
    const auto take = [](std::atomic<std::uint64_t>& counter) { return static_cast<unsigned long long>(counter.exchange(0, std::memory_order_relaxed)); };
    const auto partialUploadCount = take(partialUploads), partialWriteBackCount = take(partialWriteBacks);
    const auto uploadMiB = take(partialUploadBytes) / 1048576.0, writeBackMiB = take(partialWriteBackBytes) / 1048576.0;
    AgcDriver::ProfilePrint_nid_no_patch( "[storage] uploads by path (count/MiB, 10 s):%s; %llu write-backs GPU-direct, %llu stored nothing; block units: partial uploads %llu/%.1f, partial write-backs %llu/%.1f, %llu widened to every pending unit, units dropped %llu, superseded %llu, handed over at %llu clear-key refreshes and %llu image creations (%llu units superseded), dropped unregistered %llu, kept over a key flip %llu%s, pretest skipped %llu, held for a queued draw read %llu, dispatches that waited for such a store %llu (%.1f ms), GPU mutex taken to select %llu times (%.1f ms waiting), %llu of them selecting nothing (%.1f ms waiting), evicted stale %llu; refreshes proved %llu, %llu of them over pending driver key stores (cumulative); drawn linear targets: stores by reason (count/MiB):%s, pending %zu images / %.1f MiB, oldest %.1f ms\n", line.c_str(), static_cast<unsigned long long>(traffic.directWriteBacks), take(emptyWriteBacks), partialUploadCount, uploadMiB, partialWriteBackCount, writeBackMiB, take(coalescedWriteBacks), take(unitsDropped), take(unitsSuperseded), take(clearHandOvers), take(creationHandOvers), take(handedOverSuperseded), take(unregisteredDropped), take(keyFlipKept), ShadowReport().c_str(), take(pretestSkipped), take(queuedReadHeld), take(heldStoreWaits), static_cast<double>(take(heldStoreWaitNs)) / 1e6, take(selectionHolds), static_cast<double>(take(selectionHoldWaitNs)) / 1e6, take(selectionHoldsEmpty), static_cast<double>(take(selectionHoldEmptyWaitNs)) / 1e6, take(staleEvicted), static_cast<unsigned long long>(refreshesProved.load(std::memory_order_relaxed)), static_cast<unsigned long long>(refreshesProvedPendingKeys.load(std::memory_order_relaxed)), drawnLine.c_str(), drawn.images, drawn.bytes / 1048576.0, drawn.oldestMs);
    traffic.writeBacks.clear();
    traffic.uploadReasons.clear();
    traffic.drawnStores.clear();
    traffic.evictions.clear();
    traffic.directWriteBacks = 0;
}

bool MappedOnceGuestMemory(std::uint64_t address, std::size_t bytes) {
#ifdef _WIN32
    return GuestArena::GuestArenaMappedOnce_nid_no_patch(static_cast<std::uintptr_t>(address), bytes);
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
    return false;
#endif
}

void countStorageUpload(std::size_t path, std::uint64_t bytes) {
    if (path == 1 || path == 2) AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::DetileUpload, bytes);
    if (!LookupOutcomes::Profiled()) return;
    auto& traffic = Traffic();
    std::lock_guard lock(traffic.mutex);
    ++traffic.uploads[path].first;
    traffic.uploads[path].second += bytes;
    auto& reason = traffic.uploadReasons[uploadReason != nullptr ? uploadReason : "other"];
    ++reason.first;
    reason.second += bytes;
    reportStorageTraffic(traffic);
}

void countStorageWriteBack(std::uint64_t bytes, bool direct, bool drawn = false) {
    AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::StorageImageWriteBack, bytes);
    if (!LookupOutcomes::Profiled()) return;
    auto& traffic = Traffic();
    std::lock_guard lock(traffic.mutex);
    auto& totals = traffic.writeBacks[flushReason != nullptr ? flushReason : "other"];
    ++totals.first;
    totals.second += bytes;
    if (direct) ++traffic.directWriteBacks;
    if (drawn) {
        auto& stores = traffic.drawnStores[flushReason != nullptr ? flushReason : "other"];
        ++stores.first;
        stores.second += bytes;
    }
    reportStorageTraffic(traffic);
}

void countStorageEviction(const char* reason) {
    if (!LookupOutcomes::Profiled()) return;
    auto& traffic = Traffic();
    std::lock_guard lock(traffic.mutex);
    ++traffic.evictions[reason];
}

// Every storage image alive, for the fill HLE's cover check (StorageTexture::ClassifyFill): the
// storage cache indexes surfaces by key, not by address range. Its mutex is a leaf.
struct LiveImages {
    MapImportGate::LeafMutex<AgcDriver::Mutex> mutex;
    std::vector<StorageTexture*> textures;
    std::atomic<std::uint64_t> budgetBytes{0};
    std::map<VkDevice, std::array<std::uint64_t, VK_MAX_MEMORY_HEAPS>> heapBytes;
};

void countLiveHeapBytes(LiveImages& live, VkDevice device, std::optional<std::uint32_t> heap, std::uint64_t bytes, bool added) {
    if (!heap) return;
    auto& heaps = live.heapBytes[device];
    if (added) heaps[*heap] += bytes;
    else heaps[*heap] -= std::min(heaps[*heap], bytes);
    if (std::all_of(heaps.begin(), heaps.end(), [](auto bytes) { return bytes == 0; })) live.heapBytes.erase(device);
}

std::optional<std::uint32_t> allocationHeap(const Context& context, const ImageAllocation& allocation) {
    if (!allocation) return std::nullopt;
    const auto type = allocation.MemoryType();
    if (type >= std::min<std::uint32_t>(context.memory.memoryTypeCount, VK_MAX_MEMORY_TYPES)) return std::nullopt;
    const auto heap = context.memory.memoryTypes[type].heapIndex;
    if (heap >= std::min<std::uint32_t>(context.memory.memoryHeapCount, VK_MAX_MEMORY_HEAPS)) return std::nullopt;
    return heap;
}

std::atomic<void (*)()> publishHookForTest{nullptr};
std::atomic<void (*)()> flushSelectedHookForTest{nullptr};
std::atomic<void (*)()> flushingHookForTest{nullptr};
std::atomic<void (*)(std::uint64_t, std::size_t)> pendingHookForTest{nullptr};
std::array<std::atomic<void (*)(std::uint64_t, std::size_t)>, 3> storeHooksForTest{};
std::atomic<void (*)(std::uint64_t, std::size_t)> flushingRangeHookForTest{nullptr};
std::atomic<void (*)(std::uint64_t, std::size_t)> flushingCheckHookForTest{nullptr};

LiveImages& Live() {
    static LiveImages live;
    return live;
}

// Per-layer validity of array surfaces (see StorageTexture::layerBegin): a fill of one layer clears
// it on the image and only that layer's guest bytes go stale, so the other layers' fills, uploads
// and write-backs stay separate. APS5_NO_LAYER_CLEAR=1 tracks every surface as one layer, and a
// one-layer FillClear then demands the rest of the surface unchanged, as before.
bool LayerTrackingEnabled() {
    static const bool disabled = std::getenv("APS5_NO_LAYER_CLEAR") != nullptr;
    return !disabled;
}

// APS5_NO_BLOCK_TRACKING=1 tracks array layers (or the whole surface) instead of 64 KiB blocks.
bool BlockTrackingEnabled() {
    static const bool disabled = std::getenv("APS5_NO_BLOCK_TRACKING") != nullptr;
    return !disabled;
}

bool BlockWriteBackEach() {
    static const bool each = std::getenv("APS5_BLOCK_WRITEBACK_EACH") != nullptr || std::getenv("APS5_BLOCK_WRITEBACK_WIDEN") == nullptr;
    return each;
}

bool StorageBlockUnits(const GuestTextureResource& descriptor, const SurfaceGeometry& geometry) {
    return LayerTrackingEnabled() && BlockTrackingEnabled() && !geometry.thick && !geometry.levelMajor && descriptor.tileMode != TextureTileMode::kLinear && descriptor.baseAddress % 65536 == 0
        && std::none_of(geometry.mips.begin(), geometry.mips.end(), [](const TileMipLayout& mip) { return mip.gcnSplitStride != 0; });
}

struct PhaseTimer {
    std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
    double lap() {
        const auto now = std::chrono::steady_clock::now();
        const auto ms = std::chrono::duration<double, std::milli>(now - last).count();
        last = now;
        return ms;
    }
};


VkImageType ImageTypeFor(TextureDimension dimension) {
    return dimension == TextureDimension::k1D || dimension == TextureDimension::k1DArray ? VK_IMAGE_TYPE_1D : dimension == TextureDimension::k3D ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
}

VkImageViewType ViewTypeFor(TextureDimension dimension, [[maybe_unused]] std::uint32_t viewLayerCount) {
    switch (dimension) {
        case TextureDimension::k1D: return VK_IMAGE_VIEW_TYPE_1D;
        case TextureDimension::k2D: return VK_IMAGE_VIEW_TYPE_2D;
        case TextureDimension::k2DArray: return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        // Shaders address cube maps as 2D arrays of faces.
        case TextureDimension::kCube: return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        case TextureDimension::k3D: return VK_IMAGE_VIEW_TYPE_3D;
        case TextureDimension::k1DArray: return VK_IMAGE_VIEW_TYPE_1D_ARRAY;
        case TextureDimension::k2DMsaa: break;
    }
    throw std::runtime_error("AGC graphics: Texture encountered an unknown guest texture dimension");
}

}

namespace {

void ChainMinLod(const Context& context, const GuestTextureResource& descriptor, VkImageViewCreateInfo& viewInfo, VkImageViewMinLodCreateInfoEXT& minLod, std::uint32_t firstImageLevel = 0) {
    const auto clamp = EffectiveMinLod(descriptor);
    if (clamp <= static_cast<float>(firstImageLevel)) return;
    Require(context.imageViewMinLod || context.shaderImageMinLod, "guest texture descriptor uses a minimum LOD clamp, which needs VK_EXT_image_view_min_lod or shaderResourceMinLod");
    if (!context.imageViewMinLod) return;
    minLod.minLod = clamp - static_cast<float>(firstImageLevel);
    minLod.pNext = viewInfo.pNext;
    viewInfo.pNext = &minLod;
}

struct ExpandImage {
    VkImage image = VK_NULL_HANDLE;
    std::shared_ptr<OwnedImage> owned;
    VkDeviceSize bytes = 0;
};

float ChainedMinLod(const VkImageViewCreateInfo& viewInfo) {
    for (auto* next = static_cast<const VkBaseInStructure*>(viewInfo.pNext); next != nullptr; next = next->pNext) {
        if (next->sType == VK_STRUCTURE_TYPE_IMAGE_VIEW_MIN_LOD_CREATE_INFO_EXT) return reinterpret_cast<const VkImageViewMinLodCreateInfoEXT*>(next)->minLod;
    }
    return 0.0f;
}

ExpandImage CreateExpandImage(const Context& context, const GuestTextureResource& descriptor, VkExtent3D extent, std::uint32_t levels, std::uint32_t layers) {
    ExpandImage result;
    VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    imageInfo.flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | (descriptor.dimension == TextureDimension::kCube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0u);
    imageInfo.imageType = ImageTypeFor(descriptor.dimension);
    imageInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
    imageInfo.extent = extent;
    imageInfo.mipLevels = levels;
    imageInfo.arrayLayers = layers;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    result.owned = std::make_shared<OwnedImage>(context, VK_NULL_HANDLE, VK_NULL_HANDLE);
    Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &imageInfo, nullptr, &result.image), "vkCreateImage sRGB copy");
    result.owned->image = result.image;
    result.owned->Allocate(context, imageInfo, "vkAllocateMemory sRGB copy", true, true);
    Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, result.image, result.owned->allocation.Memory(), result.owned->allocation.Offset()), "vkBindImageMemory sRGB copy");
    result.bytes = result.owned->memoryBytes;
    return result;
}

void RecordExpandBlit(const Context& context, VkCommandBuffer commands, VkImage source, VkImageLayout sourceLayout, VkImage target, const GuestTextureResource& descriptor, VkExtent3D extent, std::uint32_t levels, std::uint32_t layers) {
    std::vector<VkImageBlit> regions;
    for (std::uint32_t level = 0; level < levels; ++level) {
        const VkOffset3D end{static_cast<std::int32_t>(std::max(extent.width >> level, 1u)), static_cast<std::int32_t>(std::max(extent.height >> level, 1u)), static_cast<std::int32_t>(descriptor.dimension == TextureDimension::k3D ? std::max(extent.depth >> level, 1u) : 1u)};
        VkImageBlit region{};
        region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, layers};
        region.srcOffsets[1] = end;
        region.dstSubresource = region.srcSubresource;
        region.dstOffsets[1] = end;
        regions.push_back(region);
    }
    context.Function<PFN_vkCmdBlitImage>("vkCmdBlitImage")(commands, source, sourceLayout, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<std::uint32_t>(regions.size()), regions.data(), VK_FILTER_NEAREST);
}

}

std::uint64_t SampledTextureMemory() {
    auto& counters = SampledMemoryCounter();
    std::lock_guard lock(counters.mutex);
    std::uint64_t total = 0;
    for (const auto& entry : counters.devices) {
        for (const auto bytes : entry.second) total += bytes;
    }
    return total;
}

std::array<std::uint64_t, VK_MAX_MEMORY_HEAPS> SampledTextureMemory(VkDevice device) {
    auto& counters = SampledMemoryCounter();
    std::lock_guard lock(counters.mutex);
    const auto entry = counters.devices.find(device);
    return entry == counters.devices.end() ? SampledHeapBytes{} : entry->second;
}

static bool DecodeRdna2Bc1(std::uint32_t guestFormat) {
    static const bool enabled = [] {
        const auto* value = std::getenv("APS5_BC1_RDNA2_DECODE");
        return value != nullptr && std::strcmp(value, "1") == 0;
    }();
    return enabled && guestFormat == static_cast<std::uint32_t>(ShaderRecompiler::IrBufferFormat::Bc1UNorm);
}

static std::uint32_t UnmappedLevelsBelowMinLod(const GuestTextureResource& descriptor, const SurfaceGeometry& geometry) {
    if (descriptor.baseLevel != 0 || (descriptor.dimension != TextureDimension::k2D && descriptor.dimension != TextureDimension::k2DArray) || geometry.thick) return 0;
    const auto lastViewLevel = std::min(descriptor.lastLevel, descriptor.mipCount - 1u);
    const auto clamped = std::min(static_cast<std::uint32_t>(EffectiveMinLod(descriptor)), lastViewLevel);
    std::uint32_t levels = 0;
    for (; levels < clamped && levels < geometry.mips.size() && !geometry.mips[levels].tail; ++levels) {
        const auto& mip = geometry.mips[levels];
        for (std::uint32_t layer = 0; layer < geometry.layers; ++layer) {
            if (!geometry.HasLayer(levels, layer)) continue;
            if (!GuestMemory::CommittedRanges(descriptor.baseAddress + geometry.GuestOffset(layer, mip), static_cast<std::size_t>(mip.tiledSize), false).empty()) return levels;
        }
    }
    return levels;
}

bool SparseImageSupported(const Context& context, const VkImageCreateInfo& info, VkImageAspectFlags aspect) {
    if (!context.sparseResidencyImage2D || context.sparseImageFormatProperties == nullptr || info.imageType != VK_IMAGE_TYPE_2D) return false;
    if ((context.sparseQueue == VK_NULL_HANDLE || context.sparseQueueMutex == nullptr) && !GuestMemory::GpuMutex().HeldByThisThread()) return false;
    VkImageFormatProperties limits{};
    if (context.imageFormatProperties(context.physical, info.format, info.imageType, info.tiling, info.usage, info.flags | VK_IMAGE_CREATE_SPARSE_BINDING_BIT | VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT, &limits) != VK_SUCCESS) return false;
    if (limits.maxMipLevels < info.mipLevels || limits.maxArrayLayers < info.arrayLayers || limits.maxExtent.width < info.extent.width || limits.maxExtent.height < info.extent.height) return false;
    std::uint32_t count = 0;
    context.sparseImageFormatProperties(context.physical, info.format, info.imageType, VK_SAMPLE_COUNT_1_BIT, info.usage, info.tiling, &count, nullptr);
    std::vector<VkSparseImageFormatProperties> properties(count);
    context.sparseImageFormatProperties(context.physical, info.format, info.imageType, VK_SAMPLE_COUNT_1_BIT, info.usage, info.tiling, &count, properties.data());
    return std::any_of(properties.begin(), properties.begin() + count, [aspect](const VkSparseImageFormatProperties& format) { return (format.aspectMask & aspect) != 0; });
}

static bool SparseLevelsSupported(const Context& context, const VkImageCreateInfo& info) {
    static const bool disabled = std::getenv("APS5_NO_SPARSE_TEXTURE_LEVELS") != nullptr;
    return !disabled && context.imageViewMinLod && SparseImageSupported(context, info, VK_IMAGE_ASPECT_COLOR_BIT);
}

std::optional<SparseLevelBinds> PlanSparseLevels(VkExtent3D extent, std::uint32_t mipLevels, std::uint32_t arrayLayers, VkDeviceSize alignment, std::span<const VkSparseImageMemoryRequirements> requirements, std::uint32_t firstLevel, VkImageAspectFlags aspect, std::uint32_t imageLayers) {
    const VkSparseImageMemoryRequirements* color = nullptr;
    for (const auto& entry : requirements) {
        const auto aspects = entry.formatProperties.aspectMask;
        if (aspects == aspect && color == nullptr) color = &entry;
        else if (aspects != VK_IMAGE_ASPECT_METADATA_BIT) return std::nullopt;
    }
    if (color == nullptr || alignment == 0 || color->formatProperties.imageGranularity.width == 0 || color->formatProperties.imageGranularity.height == 0) return std::nullopt;
    const auto aligned = [&](VkDeviceSize size) { return (size + alignment - 1u) / alignment * alignment; };
    const auto granularity = color->formatProperties.imageGranularity;
    const auto tailFirst = std::min(color->imageMipTailFirstLod, mipLevels);
    const bool singleTail = (color->formatProperties.flags & VK_SPARSE_IMAGE_FORMAT_SINGLE_MIPTAIL_BIT) != 0;
    SparseLevelBinds plan;
    for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
        for (auto level = firstLevel; level < tailFirst; ++level) {
            const auto width = std::max(extent.width >> level, 1u);
            const auto height = std::max(extent.height >> level, 1u);
            const VkDeviceSize blocks = static_cast<VkDeviceSize>((width + granularity.width - 1u) / granularity.width) * ((height + granularity.height - 1u) / granularity.height);
            plan.levels.push_back({{aspect, level, layer}, {0, 0, 0}, {width, height, 1u}, VK_NULL_HANDLE, plan.bytes, 0});
            plan.bytes += blocks * alignment;
        }
        if (tailFirst < mipLevels && (!singleTail || layer == 0)) {
            plan.tails.push_back({color->imageMipTailOffset + (singleTail ? 0u : static_cast<VkDeviceSize>(layer) * color->imageMipTailStride), color->imageMipTailSize, VK_NULL_HANDLE, plan.bytes, 0});
            plan.bytes += aligned(color->imageMipTailSize);
        }
    }
    for (const auto& entry : requirements) {
        if (entry.formatProperties.aspectMask != VK_IMAGE_ASPECT_METADATA_BIT) continue;
        const bool single = (entry.formatProperties.flags & VK_SPARSE_IMAGE_FORMAT_SINGLE_MIPTAIL_BIT) != 0;
        for (std::uint32_t layer = 0; layer < (single ? 1u : std::max(arrayLayers, imageLayers)); ++layer) {
            plan.tails.push_back({entry.imageMipTailOffset + static_cast<VkDeviceSize>(layer) * entry.imageMipTailStride, entry.imageMipTailSize, VK_NULL_HANDLE, plan.bytes, VK_SPARSE_MEMORY_BIND_METADATA_BIT});
            plan.bytes += aligned(entry.imageMipTailSize);
        }
    }
    if (plan.bytes == 0) return std::nullopt;
    return plan;
}

bool SparseLayersShareTail(std::span<const VkSparseImageMemoryRequirements> requirements, std::uint32_t mipLevels, VkImageAspectFlags aspect) {
    return std::any_of(requirements.begin(), requirements.end(), [&](const VkSparseImageMemoryRequirements& entry) {
        return entry.formatProperties.aspectMask == aspect && (entry.formatProperties.flags & VK_SPARSE_IMAGE_FORMAT_SINGLE_MIPTAIL_BIT) != 0 && entry.imageMipTailFirstLod < mipLevels;
    });
}

std::vector<VkSparseImageMemoryRequirements> SparseRequirements(const Context& context, VkImage image) {
    std::uint32_t count = 0;
    context.Function<PFN_vkGetImageSparseMemoryRequirements>("vkGetImageSparseMemoryRequirements")(context.device, image, &count, nullptr);
    std::vector<VkSparseImageMemoryRequirements> sparse(count);
    context.Function<PFN_vkGetImageSparseMemoryRequirements>("vkGetImageSparseMemoryRequirements")(context.device, image, &count, sparse.data());
    sparse.resize(count);
    return sparse;
}

VkDeviceSize BindSparseLevels(const Context& context, OwnedImage& owned, SparseLevelBinds& plan, const VkMemoryRequirements& requirements) {
    auto& levels = plan.levels;
    auto& tails = plan.tails;
    const auto bytes = plan.bytes;
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.allocationSize = bytes;
    allocation.memoryTypeIndex = context.DeviceMemoryType(requirements.memoryTypeBits, bytes, "texture");
    owned.memory = AllocateImageMemory(context, allocation, requirements.memoryTypeBits, "vkAllocateMemory sparse texture levels", &owned.memoryType, true);
    owned.memoryBytes = bytes;
    owned.context.bufferPool = context.bufferPool;
    for (auto& bind : levels) bind.memory = owned.memory;
    for (auto& bind : tails) bind.memory = owned.memory;
    const VkSparseImageMemoryBindInfo levelBinds{owned.image, static_cast<std::uint32_t>(levels.size()), levels.data()};
    const VkSparseImageOpaqueMemoryBindInfo tailBinds{owned.image, static_cast<std::uint32_t>(tails.size()), tails.data()};
    VkBindSparseInfo bind{VK_STRUCTURE_TYPE_BIND_SPARSE_INFO};
    bind.imageBindCount = levels.empty() ? 0u : 1u;
    bind.pImageBinds = &levelBinds;
    bind.imageOpaqueBindCount = tails.empty() ? 0u : 1u;
    bind.pImageOpaqueBinds = &tailBinds;
    const bool ownQueue = context.sparseQueue != VK_NULL_HANDLE && context.sparseQueueMutex != nullptr;
    const VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence = VK_NULL_HANDLE;
    Check(context.Function<PFN_vkCreateFence>("vkCreateFence")(context.device, &fenceInfo, nullptr, &fence), "vkCreateFence sparse texture levels");
    VkResult submitted = VK_SUCCESS;
    VkResult waited = VK_SUCCESS;
    {
        std::unique_lock<std::mutex> queueLock;
        std::unique_lock<GuestMemory::GpuMutexType> gpuLock;
        if (ownQueue) queueLock = std::unique_lock(*context.sparseQueueMutex);
        else gpuLock = std::unique_lock(GuestMemory::GpuMutex());
        const QueueAccess access(ownQueue ? VK_NULL_HANDLE : context.queue);
        submitted = context.Function<PFN_vkQueueBindSparse>("vkQueueBindSparse")(ownQueue ? context.sparseQueue : context.queue, 1, &bind, fence);
        if (submitted == VK_SUCCESS) waited = context.Function<PFN_vkWaitForFences>("vkWaitForFences")(context.device, 1, &fence, VK_TRUE, UINT64_MAX);
    }
    context.Function<PFN_vkDestroyFence>("vkDestroyFence")(context.device, fence, nullptr);
    Check(submitted, "vkQueueBindSparse sparse texture levels");
    Check(waited, "vkWaitForFences sparse texture levels");
    return bytes;
}

Texture::Texture(const Context& context, TextureDetiler& detiler, const GuestTextureResource& descriptor, VkComponentMapping components, std::span<const std::byte> snapshot, bool depthCompare, bool layerRows, const VkClearColorValue* clear, std::optional<std::span<const std::uint32_t>> packedSlabs, std::span<const HostImportCopy> sources, bool unormView) : Texture(context, detiler, descriptor, components, snapshot, nullptr, depthCompare, layerRows, clear, packedSlabs, sources, unormView) {}

Texture::Texture(const Context& context, TextureDetiler& detiler, const GuestTextureResource& descriptor, VkComponentMapping components, std::shared_ptr<Buffer> staging, bool depthCompare, bool layerRows, std::optional<std::span<const std::uint32_t>> packedSlabs, bool unormView) : Texture(context, detiler, descriptor, components, {}, std::move(staging), depthCompare, layerRows, nullptr, packedSlabs, {}, unormView) {}

Texture::Texture(const Context& context, TextureDetiler& detiler, const GuestTextureResource& descriptor, VkComponentMapping components, std::span<const std::byte> snapshot, std::shared_ptr<Buffer> staging, bool depthCompare, bool layerRows, const VkClearColorValue* clear, std::optional<std::span<const std::uint32_t>> packedSlabs, std::span<const HostImportCopy> sources, bool unormView) : context(context) {

    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    PhaseTimer timer;
    const auto started = profile && layerRows ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    try {
        const bool decodeBc1 = !depthCompare && DecodeRdna2Bc1(descriptor.format);
        const auto colorFormat = decodeBc1 ? VK_FORMAT_R8G8B8A8_UNORM : depthCompare ? ComparedTextureFormat(context, descriptor.format) : SampledTextureFormat(context, descriptor.format);
        const bool srgbExpand = !depthCompare && SrgbExpandsToRgba8(context, descriptor.format);
        const bool nativeDepth = colorFormat == VK_FORMAT_D24_UNORM_S8_UINT || colorFormat == VK_FORMAT_D32_SFLOAT_S8_UINT;
        Require(!depthCompare || nativeDepth || colorFormat == VK_FORMAT_R32_SFLOAT || colorFormat == VK_FORMAT_R16_UNORM, "comparison sampling requires an R32 float or R16 unorm depth texture");
        Require(!depthCompare || descriptor.dimension != TextureDimension::k3D, "comparison sampling does not support 3D depth textures");
        const auto vkFormat = depthCompare && !nativeDepth ? (colorFormat == VK_FORMAT_R32_SFLOAT ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_D16_UNORM) : colorFormat;
        const VkImageAspectFlags aspect = depthCompare || nativeDepth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
        const VkImageAspectFlags barrierAspect = nativeDepth ? VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT : aspect;
        const bool unpackDepthStencil = !depthCompare && IsUnpackedDepthStencilFormat(descriptor.format);
        const bool depth32Extract = depthCompare && descriptor.format == 146u;
        const bool depthToFloat = depthCompare && descriptor.format == 141u && colorFormat == VK_FORMAT_R32_SFLOAT;
        if (IsBlockCompressed(descriptor.format)) {
            Require(decodeBc1 || context.textureCompressionBC, "device does not support BC compressed textures");
        }
        if (layerRows) {
            Require(!depthCompare && descriptor.dimension == TextureDimension::k1DArray, "only a sampled 1D array is laid out as rows of a 2D image");
            Require(!srgbExpand, "a 1D array laid out as rows of a 2D image in a format expanded to RGBA8 is not implemented");
            Require(!IsBlockCompressed(descriptor.format), "a block-compressed 1D array laid out as rows of a 2D image is not implemented");
            Require(descriptor.baseLevel == 0u && std::min(descriptor.lastLevel, descriptor.mipCount - 1u) == 0u, "a 1D array past maxImageArrayLayers viewed at mip levels other than level 0 alone is not implemented");
        }

        const auto geometry = DescribeSurface(descriptor);
        const auto& mips = geometry.mips;
        const auto arrayLayers = geometry.layers;
        const auto elementBytes = BytesPerElement(descriptor.format);
#ifdef APS5_DEBUG_LOG
        AGC_LOG_DEFERRED(stdout, "Texture address=0x%llx %ux%u mips=%u layers=%u dim=%d tile=%d format=%u vk=%d element=%u", static_cast<unsigned long long>(descriptor.baseAddress), descriptor.width, descriptor.height, descriptor.mipCount, arrayLayers,
                     static_cast<int>(descriptor.dimension), static_cast<int>(descriptor.tileMode), descriptor.format, static_cast<int>(vkFormat), elementBytes);
        for (const auto& mip : mips) AGC_LOG_DEFERRED(stdout, "  mip %ux%u tiled=0x%llx+0x%llx linear=0x%llx+0x%llx blocksPerRow=%u pitch=%u tail=%d", mip.width, mip.height, static_cast<unsigned long long>(mip.tiledOffset), static_cast<unsigned long long>(mip.tiledSize), static_cast<unsigned long long>(mip.linearOffset), static_cast<unsigned long long>(mip.linearSize), mip.blocksPerRow, mip.pitchBytes, mip.tail ? 1 : 0);
#endif

        const auto guestBytes = geometry.guestBytes;
        AgcDriver::LiveResourceRing::Instance().Note(descriptor.baseAddress, guestBytes, "texture");
        const auto slabBytes = geometry.layerBytes;
        const auto snapshotSize = !sources.empty() ? guestBytes : staging != nullptr ? staging->Bytes().size() : snapshot.size();
        const auto residency = clear != nullptr || depthCompare || srgbExpand || layerRows || !sources.empty() || packedSlabs.has_value() ? std::nullopt : MinLodResidentLevels(descriptor);
        const bool residentSnapshot = residency.has_value() && snapshotSize == residency->bytes;
        Require(clear == nullptr || !packedSlabs.has_value(), "a cleared texture takes no snapshot, so it has no committed slabs");
        Require(clear != nullptr || !sources.empty() ? snapshot.empty() && staging == nullptr : packedSlabs.has_value() ? slabBytes != 0 && snapshotSize == packedSlabs->size() * slabBytes : snapshotSize == guestBytes || residentSnapshot, "texture snapshot size mismatch");
        Require(sources.empty() || !packedSlabs.has_value(), "a texture uploaded from a host import covers the whole surface, so it has no committed slabs");
        Require(clear == nullptr || sources.empty(), "a cleared texture cannot have import sources");
        std::uint64_t importedBytes = 0;
        for (const auto& copy : sources) {
            Require(copy.buffer != VK_NULL_HANDLE && copy.bytes != 0 && copy.bytes <= guestBytes - importedBytes && copy.offset <= UINT64_MAX - copy.bytes, "texture import source does not cover the surface");
            importedBytes += copy.bytes;
        }
        Require(sources.empty() || importedBytes == guestBytes, "texture import source does not cover the surface");
        Require(clear == nullptr || (!depthCompare && !srgbExpand && !IsRepackedTextureFormat(descriptor.format) && !IsBlockCompressed(descriptor.format)), "a cleared texture needs a plain color format");
        Require(!packedSlabs.has_value() || (std::ranges::adjacent_find(*packedSlabs, std::greater_equal<>{}) == packedSlabs->end() && (packedSlabs->empty() || packedSlabs->back() < guestBytes / slabBytes)), "texture snapshot slabs are not ascending slabs of the surface");
        Require(!packedSlabs.has_value() || !geometry.levelMajor, "a partially committed snapshot of a PS4 layered surface with several mip levels (stored level by level) is not implemented");

        const auto sliceLinearBytes = geometry.sliceLinearBytes;
        Require(arrayLayers == 0 || sliceLinearBytes <= UINT64_MAX / arrayLayers, "detiled texture buffer size overflows");
        struct UploadedLayer {
            std::uint32_t layer;
            std::uint64_t tiledOffset;
            std::uint64_t linearOffset;
        };
        std::vector<UploadedLayer> uploaded;
        std::vector<std::uint32_t> zeroed;
        uploaded.reserve(arrayLayers);
        for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
            if (!packedSlabs.has_value()) {
                uploaded.push_back({layer, geometry.GuestLayerOffset(layer), geometry.LinearLayerOffset(layer)});
                continue;
            }
            const auto slab = geometry.GuestLayerOffset(layer) / slabBytes;
            const auto packed = std::ranges::lower_bound(*packedSlabs, slab);
            if (packed == packedSlabs->end() || *packed != slab) zeroed.push_back(layer);
            else uploaded.push_back({layer, static_cast<std::uint64_t>(packed - packedSlabs->begin()) * slabBytes, uploaded.size() * sliceLinearBytes});
        }
        const auto linearBytes = sliceLinearBytes * uploaded.size();
        const std::uint64_t copyScale = decodeBc1 ? 8u : unpackDepthStencil && BytesPerElement(descriptor.format) == 4u ? 2u : 1u;
        Require(std::max(sliceLinearBytes, linearBytes) <= std::numeric_limits<std::size_t>::max() / copyScale, "sampled texture upload buffer size overflows");

        const bool depth1D = depthCompare && (descriptor.dimension == TextureDimension::k1D || descriptor.dimension == TextureDimension::k1DArray);
        const auto rowLayers = layerRows ? geometry.imageLayers - descriptor.baseArray : 0u;
        Require(!layerRows || (descriptor.baseArray < geometry.imageLayers && rowLayers <= context.limits.maxImageDimension2D / 2u), "a 1D array past maxImageArrayLayers whose viewed slices need more than maxImageDimension2D rows is not implemented");
        const bool ordinary2D = (descriptor.dimension == TextureDimension::k2D || descriptor.dimension == TextureDimension::k2DArray)
            && !srgbExpand && !residentSnapshot && clear == nullptr && !depthCompare && !IsRepackedTextureFormat(descriptor.format);
        static const bool baseLevelTrim = std::getenv("APS5_NO_BASE_LEVEL_TRIM") == nullptr;
        const auto firstLevel = ordinary2D && !baseLevelTrim ? 0u : descriptor.baseLevel;
        const auto lastLevel = std::min(descriptor.lastLevel, descriptor.mipCount - 1u);
        Require(descriptor.baseLevel <= lastLevel, "a guest texture view whose base level is past its last level is not implemented");
        const auto levelCount = lastLevel - firstLevel + 1u;
        VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        imageInfo.flags = (descriptor.dimension == TextureDimension::kCube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0u) | (SrgbTwinFormat(context, vkFormat, unormView) != VK_FORMAT_UNDEFINED ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT : 0u);
        imageInfo.imageType = depth1D || layerRows ? VK_IMAGE_TYPE_2D : ImageTypeFor(descriptor.dimension);
        imageInfo.format = vkFormat;
        imageInfo.extent = {std::max(descriptor.width >> firstLevel, 1u), layerRows ? rowLayers * 2u : depth1D ? 1u : std::max(descriptor.height >> firstLevel, 1u), descriptor.dimension == TextureDimension::k3D ? std::max(geometry.imageDepth >> firstLevel, 1u) : geometry.imageDepth};
        imageInfo.mipLevels = layerRows ? 1u : levelCount;
        Require(layerRows || geometry.imageLayers <= context.limits.maxImageArrayLayers, "a texture array with more layers than maxImageArrayLayers is not implemented");
        imageInfo.arrayLayers = layerRows ? 1u : geometry.imageLayers;
        imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | (srgbExpand ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0u);
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        const auto unmapped = residentSnapshot ? residency->levels : depthCompare || srgbExpand || clear != nullptr ? 0u : UnmappedLevelsBelowMinLod(descriptor, geometry);
        auto skip = unmapped != 0 && SparseLevelsSupported(context, imageInfo) ? unmapped : 0u;
        const auto denseInfo = imageInfo;
        const std::array<std::uint32_t, 2> families{context.queueFamily, context.sparseFamily};
        if (skip != 0) {
            imageInfo.flags |= VK_IMAGE_CREATE_SPARSE_BINDING_BIT | VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT;
            if (context.sparseQueue != VK_NULL_HANDLE && context.sparseFamily != context.queueFamily) {
                imageInfo.sharingMode = VK_SHARING_MODE_CONCURRENT;
                imageInfo.queueFamilyIndexCount = static_cast<std::uint32_t>(families.size());
                imageInfo.pQueueFamilyIndices = families.data();
            }
        }
        owned = std::make_shared<OwnedImage>(context, VK_NULL_HANDLE, VK_NULL_HANDLE);
        Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &imageInfo, nullptr, &image), "vkCreateImage");
        owned->image = image;
        std::optional<SparseLevelBinds> sparseBinds;
        if (skip != 0) {
            VkMemoryRequirements requirements{};
            context.Function<PFN_vkGetImageMemoryRequirements>("vkGetImageMemoryRequirements")(context.device, image, &requirements);
            sparseBinds = PlanSparseLevels(imageInfo.extent, imageInfo.mipLevels, imageInfo.arrayLayers, requirements.alignment, SparseRequirements(context, image), skip);
            if (sparseBinds) {
                allocationBytes = BindSparseLevels(context, *owned, *sparseBinds, requirements);
            } else {
                owned.reset();
                image = VK_NULL_HANDLE;
                skip = 0;
                imageInfo = denseInfo;
                owned = std::make_shared<OwnedImage>(context, VK_NULL_HANDLE, VK_NULL_HANDLE);
                Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &imageInfo, nullptr, &image), "vkCreateImage");
                owned->image = image;
            }
        }
        const auto firstUploaded = residentSnapshot ? residency->levels : skip;
        if (!sparseBinds) {
            owned->Allocate(context, imageInfo, "vkAllocateMemory texture", true, true);
            allocationBytes = owned->memoryBytes;
            Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, image, owned->allocation.Memory(), owned->allocation.Offset()), "vkBindImageMemory");
        }

        const VkImage uploadImage = image;
        std::shared_ptr<OwnedImage> uploadOwned;
        if (srgbExpand) {
            auto expanded = CreateExpandImage(context, descriptor, denseInfo.extent, levelCount, geometry.imageLayers);
            uploadOwned = std::move(owned);
            owned = std::move(expanded.owned);
            image = expanded.image;
            allocationBytes = expanded.bytes;
        }

        if (clear != nullptr) {
            static const bool syncUploads = std::getenv("APS5_SYNC_TEXTURE_UPLOAD") != nullptr;
            auto* recorder = syncUploads ? nullptr : Recorder::Active();
            std::unique_ptr<CommandBatch> batch;
            VkCommandBuffer commands = VK_NULL_HANDLE;
            if (recorder != nullptr) {
                commands = recorder->Commands(PassBreak::Upload);
                recorder->Keep(owned);
            } else {
                batch = std::make_unique<CommandBatch>(context);
                commands = batch->Handle();
            }
            const VkImageSubresourceRange range{aspect, 0, imageInfo.mipLevels, 0, imageInfo.arrayLayers};
            VkImageMemoryBarrier toTransferDst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            toTransferDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toTransferDst.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            toTransferDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toTransferDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toTransferDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toTransferDst.image = image;
            toTransferDst.subresourceRange = range;
            context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toTransferDst);
            context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, clear, 1, &range);
            VkImageMemoryBarrier toShaderRead = toTransferDst;
            toShaderRead.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toShaderRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            toShaderRead.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toShaderRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &toShaderRead);
            if (batch) batch->SubmitAndWait();
            else ++Profile().recordedUploads;
            if (profile) Profile().gpu += timer.lap();
        } else {
            // Debug aid: APS5_DUMP_TEXTURE=<hex addresses, comma separated> saves the detiled first mip
            // of those sampled textures on their first 8 uploads as texture_<address>_<n>.raw (u32
            // width, height, VkFormat, then tightly packed rows).
            static const std::string dumpList = [] { const char* text = std::getenv("APS5_DUMP_TEXTURE"); return text ? std::string(text) : std::string(); }();
            bool dumpWanted = false;
            if (!dumpList.empty()) {
                char address[32];
                std::snprintf(address, sizeof(address), "%llx", static_cast<unsigned long long>(descriptor.baseAddress));
                char extent[32];
                std::snprintf(extent, sizeof(extent), "%ux%u", descriptor.width, descriptor.height);
                // Entries may also be extents ("3840x2160"), since heap addresses change between runs.
                dumpWanted = dumpList.find(address) != std::string::npos || dumpList.find(extent) != std::string::npos;
            }
            static const bool syncUploads = std::getenv("APS5_SYNC_TEXTURE_UPLOAD") != nullptr;
            auto* recorder = dumpWanted || syncUploads ? nullptr : Recorder::Active();
            if (staging == nullptr && sources.empty() && !uploaded.empty()) {
                staging = std::make_shared<Buffer>(context, snapshot.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
                std::memcpy(staging->Bytes().data(), snapshot.data(), snapshot.size());
            }
            const auto zeroBytes = static_cast<std::size_t>(sliceLinearBytes * copyScale);
            const auto zeros = zeroed.empty() ? nullptr : std::make_shared<DeviceBuffer>(context, zeroBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
            if (profile) Profile().allocate += timer.lap();
            if (profile) Profile().read += timer.lap();

            detiler.BeginBatch();
            // The upload is recorded into the open batch, like a storage image's: the work that samples
            // the texture is recorded after it, and a batch of its own (SubmitAndWait) was a full GPU
            // drain under the device lock for every new texture. The buffers and the image live with
            // the batch (the cache may drop the texture before it completes). The dump aid needs the
            // linear bytes on the CPU, so it keeps the waiting batch, as does a build without a
            // recorder (tests). APS5_SYNC_TEXTURE_UPLOAD=1 restores the waiting batch for every upload.
            std::unique_ptr<CommandBatch> batch;
            VkCommandBuffer commands = VK_NULL_HANDLE;
            std::shared_ptr<DeviceBuffer> tiled;
            std::shared_ptr<DeviceBuffer> linear;
            std::shared_ptr<DeviceBuffer> repacked;
            if (recorder != nullptr) {
                if (!sources.empty()) recorder->FlushStoresOverlapping(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
                commands = recorder->Commands(PassBreak::Upload);
                if (staging != nullptr || !sources.empty()) {
                    tiled = recorder->UploadScratchBuffer(Recorder::UploadScratch::Tiled, snapshotSize);
                    linear = recorder->UploadScratchBuffer(Recorder::UploadScratch::Linear, static_cast<std::size_t>((linearBytes + 3u) & ~std::uint64_t{3}));
                    if (staging != nullptr) recorder->Keep(staging, snapshotSize);
                    if (!sources.empty()) recorder->NotePendingRead(descriptor.baseAddress, static_cast<std::size_t>(guestBytes), Recorder::ReadKind::StorageUpload);
                }
                if (zeros != nullptr) recorder->Keep(zeros, zeroBytes);
                recorder->Keep(owned);
                if (uploadOwned != nullptr) recorder->Keep(uploadOwned);
            } else {
                batch = std::make_unique<CommandBatch>(context);
                commands = batch->Handle();
                if (staging != nullptr || !sources.empty()) {
                    tiled = std::make_shared<DeviceBuffer>(context, snapshotSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
                    linear = std::make_shared<DeviceBuffer>(context, static_cast<std::size_t>((linearBytes + 3u) & ~std::uint64_t{3}), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
                }
            }

            if (!sources.empty()) {
                RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
                VkDeviceSize destination = 0;
                for (const auto& copy : sources) {
                    CopyBuffer(context, commands, copy.buffer, copy.offset, tiled->Handle(), destination, copy.bytes);
                    destination += copy.bytes;
                }
                AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::DetileUpload, destination);
            } else {
                RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_HOST_BIT | Recorder::UploadScratchReuseStages, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
                if (staging != nullptr) {
                    CopyBuffer(context, commands, staging->Handle(), 0, tiled->Handle(), 0, snapshotSize);
                    AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::DetileUpload, snapshotSize);
                }
            }
            if (zeros != nullptr) context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, zeros->Handle(), 0, VK_WHOLE_SIZE, decodeBc1 ? 0xff000000u : 0u);
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);

            for (const auto& slot : uploaded) {
                for (auto level = firstLevel + firstUploaded; level <= lastLevel && level < mips.size(); ++level) {
                    if (!geometry.HasLayer(level, slot.layer)) continue;
                    const auto& mip = mips[level];
                    detiler.Dispatch(commands, descriptor.tileMode, elementBytes, tiled->Handle(), packedSlabs.has_value() ? slot.tiledOffset + mip.tiledOffset : geometry.GuestOffset(slot.layer, mip), linear->Handle(), slot.linearOffset + mip.linearOffset, mip, false, slot.layer, geometry.thick, {.pipeBankXor = descriptor.pipeBankXor});
                }
            }
            if (!uploaded.empty() && (IsRepackedTextureFormat(descriptor.format) || depthToFloat || depth32Extract || unpackDepthStencil)) {
                const auto repack = depth32Extract ? TextureRepack::Depth32Stride : unpackDepthStencil ? DepthStencilUnpackFor(descriptor.format) : depthToFloat ? TextureRepack::DepthToFloat : TextureRepackFor(descriptor.format);
                if ((depth32Extract || unpackDepthStencil) && repacked == nullptr) repacked = recorder != nullptr ? recorder->UploadScratchBuffer(Recorder::UploadScratch::Repack, static_cast<std::size_t>(linearBytes * copyScale)) : std::make_shared<DeviceBuffer>(context, static_cast<std::size_t>(linearBytes * copyScale), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
                RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
                for (const auto& slot : uploaded) {
                    for (auto level = firstLevel + firstUploaded; level <= lastLevel && level < mips.size(); ++level) {
                        if (!geometry.HasLayer(level, slot.layer)) continue;
                        const auto offset = slot.linearOffset + mips[level].linearOffset;
                        detiler.DispatchRepack(commands, linear->Handle(), offset, repacked != nullptr ? repacked->Handle() : linear->Handle(), offset * copyScale, mips[level].linearSize, repack);
                    }
                }
            }

            std::shared_ptr<DeviceBuffer> encodedBc1;
            if (decodeBc1 && linear != nullptr) {
                const auto decodedBytes = static_cast<std::size_t>(linearBytes * copyScale);
                encodedBc1 = std::move(linear);
                linear = std::make_shared<DeviceBuffer>(context, decodedBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
                if (recorder != nullptr) recorder->Keep(linear, decodedBytes);
                RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
                for (const auto& slot : uploaded) {
                    for (auto level = firstLevel + firstUploaded; level <= lastLevel && level < mips.size(); ++level) {
                        if (!geometry.HasLayer(level, slot.layer)) continue;
                        const auto& mip = mips[level];
                        const auto offset = slot.linearOffset + mip.linearOffset;
                        detiler.DispatchBc1Decode(commands, encodedBc1->Handle(), offset, linear->Handle(), offset * copyScale, mip);
                    }
                }
            }

            VkBufferMemoryBarrier linearReadBarrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
            linearReadBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            linearReadBarrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            linearReadBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            linearReadBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            linearReadBarrier.buffer = linear != nullptr ? linear->Handle() : VK_NULL_HANDLE;
            linearReadBarrier.offset = 0;
            linearReadBarrier.size = VK_WHOLE_SIZE;
            std::vector<VkBufferMemoryBarrier> readBarriers;
            if (linear != nullptr) readBarriers.push_back(linearReadBarrier);
            if (dumpWanted && encodedBc1 != nullptr) {
                auto dumpReadBarrier = linearReadBarrier;
                dumpReadBarrier.buffer = encodedBc1->Handle();
                readBarriers.push_back(dumpReadBarrier);
            }
            if (zeros != nullptr) {
                auto zerosReadBarrier = linearReadBarrier;
                zerosReadBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                zerosReadBarrier.buffer = zeros->Handle();
                readBarriers.push_back(zerosReadBarrier);
            }

            VkImageMemoryBarrier toTransferDst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            toTransferDst.srcAccessMask = 0;
            toTransferDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toTransferDst.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            toTransferDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toTransferDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toTransferDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toTransferDst.image = uploadImage;
            toTransferDst.subresourceRange = layerRows ? VkImageSubresourceRange{barrierAspect, 0, 1, 0, 1} : VkImageSubresourceRange{barrierAspect, 0, levelCount, 0, geometry.imageLayers};
            if (repacked != nullptr) {
                auto repackedReadBarrier = linearReadBarrier;
                repackedReadBarrier.buffer = repacked->Handle();
                readBarriers.push_back(repackedReadBarrier);
            }
            context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | (zeros != nullptr ? VK_PIPELINE_STAGE_TRANSFER_BIT : 0u), VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, static_cast<std::uint32_t>(readBarriers.size()), readBarriers.data(), 1, &toTransferDst);

            const auto layerRegions = [&](std::uint32_t layer, std::uint64_t linearLayerOffset, std::vector<VkBufferImageCopy>& regions) {
                for (auto level = firstLevel + firstUploaded; level <= lastLevel; ++level) {
                    if (!geometry.HasLayer(level, layer)) continue;
                    const auto& mip = mips[level];
                    VkBufferImageCopy region{};
                    region.bufferOffset = (linearLayerOffset + mip.linearOffset) * copyScale;
                    region.bufferRowLength = mip.pitchBytes / BytesPerElement(descriptor.format) * BlockWidth(descriptor.format);
                    region.bufferImageHeight = 0;
                    region.imageSubresource = {aspect, level - firstLevel, geometry.CopyLayer(layer), 1};
                    region.imageOffset = {0, 0, geometry.CopyDepth(layer)};
                    region.imageExtent = {std::max(descriptor.width >> level, 1u), std::max(descriptor.height >> level, 1u), 1u};
                    regions.push_back(region);
                }
            };
            std::vector<VkBufferImageCopy> regions;
            regions.reserve(uploaded.size() * levelCount + rowLayers * 2u);
            for (std::uint32_t row = 0; row < rowLayers * 2u; ++row) {
                const auto layer = descriptor.baseArray + row / 2u;
                VkBufferImageCopy region{};
                region.bufferOffset = (static_cast<std::uint64_t>(layer) * sliceLinearBytes + mips[0].linearOffset) * copyScale;
                region.bufferRowLength = mips[0].pitchBytes / BytesPerElement(descriptor.format) * BlockWidth(descriptor.format);
                region.imageSubresource = {aspect, 0, 0, 1};
                region.imageOffset = {0, static_cast<std::int32_t>(row), 0};
                region.imageExtent = {descriptor.width, 1u, 1u};
                regions.push_back(region);
            }
            if (!layerRows) {
                for (const auto& slot : uploaded) layerRegions(slot.layer, slot.linearOffset, regions);
            }
            if (linear != nullptr && !regions.empty()) context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, repacked != nullptr ? repacked->Handle() : linear->Handle(), uploadImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<std::uint32_t>(regions.size()), regions.data());
            std::vector<VkBufferImageCopy> zeroRegions;
            zeroRegions.reserve(zeroed.size() * levelCount);
            for (const auto layer : zeroed) layerRegions(layer, 0, zeroRegions);
            if (zeros != nullptr && !zeroRegions.empty()) context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, zeros->Handle(), uploadImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<std::uint32_t>(zeroRegions.size()), zeroRegions.data());
            if (srgbExpand) {
                std::array<VkImageMemoryBarrier, 2> toBlit{};
                toBlit[0] = toTransferDst;
                toBlit[0].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                toBlit[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
                toBlit[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                toBlit[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
                toBlit[1] = toTransferDst;
                toBlit[1].image = image;
                context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 2, toBlit.data());
                RecordExpandBlit(context, commands, uploadImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image, descriptor, denseInfo.extent, levelCount, geometry.imageLayers);
            }
            std::unique_ptr<Buffer> dump;
            if (dumpWanted && linear != nullptr) {
                const auto dumpLevel = firstLevel + firstUploaded;
                dump = std::make_unique<Buffer>(context, static_cast<std::size_t>(mips[dumpLevel].linearSize), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
                RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
                CopyBuffer(context, commands, (encodedBc1 != nullptr ? encodedBc1 : linear)->Handle(), mips[dumpLevel].linearOffset, dump->Handle(), 0, mips[dumpLevel].linearSize);
                RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
            }

            VkImageMemoryBarrier toShaderRead{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            toShaderRead.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toShaderRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            toShaderRead.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toShaderRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            toShaderRead.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toShaderRead.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toShaderRead.image = image;
            toShaderRead.subresourceRange = toTransferDst.subresourceRange;
            context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &toShaderRead);

            if (batch) batch->SubmitAndWait();
            else ++Profile().recordedUploads;
            if (profile) Profile().gpu += timer.lap();
            if (dump) {
                static AgcDriver::Mutex dumpMutex;
                static std::map<std::uint64_t, int> dumped;
                std::lock_guard lock(dumpMutex);
                auto& count = dumped[descriptor.baseAddress];
                if (count < 8) {
                    char name[64];
                    std::snprintf(name, sizeof(name), "texture_%llx_%d.raw", static_cast<unsigned long long>(descriptor.baseAddress), count++);
                    if (std::FILE* file = std::fopen(name, "wb")) {
                        const auto dumpFormat = decodeBc1 ? VK_FORMAT_BC1_RGBA_UNORM_BLOCK : unpackDepthStencil ? ResolveTextureFormat(descriptor.format) : vkFormat;
                        const auto& mip = mips[firstLevel + firstUploaded];
                        const std::uint32_t header[3] = {mip.pitchBytes / static_cast<std::uint32_t>(elementBytes), mip.height, static_cast<std::uint32_t>(dumpFormat)};
                        std::fwrite(header, sizeof(header), 1, file);
                        std::fwrite(dump->Bytes().data(), 1, dump->Bytes().size(), file);
                        std::fclose(file);
                        std::fprintf(stderr, "[texture] dumped %s (%ux%u VkFormat %d, tile %d)\n", name, header[0], header[1], static_cast<int>(vkFormat), static_cast<int>(descriptor.tileMode));
                    }
                }
            }
        }

        const auto viewLayerCount = geometry.imageLayers - descriptor.baseArray;
        if (descriptor.dimension == TextureDimension::kCube) {
            Require(viewLayerCount >= 6u, "guest cube texture view holds fewer than 6 array slices");
        }

        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = image;
        viewInfo.viewType = layerRows ? VK_IMAGE_VIEW_TYPE_2D : depth1D ? (descriptor.dimension == TextureDimension::k1DArray ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D) : ViewTypeFor(descriptor.dimension, viewLayerCount);
        viewInfo.format = srgbExpand ? VK_FORMAT_R8G8B8A8_SRGB : vkFormat;
        viewFormat = viewInfo.format;
        viewInfo.components = depthCompare ? VkComponentMapping{} : components;
        viewInfo.subresourceRange = layerRows ? VkImageSubresourceRange{aspect, 0, 1, 0, 1} : VkImageSubresourceRange{aspect, descriptor.baseLevel - firstLevel, lastLevel - descriptor.baseLevel + 1u, descriptor.baseArray, viewLayerCount};
        VkImageViewMinLodCreateInfoEXT minLod{VK_STRUCTURE_TYPE_IMAGE_VIEW_MIN_LOD_CREATE_INFO_EXT};
        ChainMinLod(context, descriptor, viewInfo, minLod, firstLevel);
        viewComponents = viewInfo.components;

        Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &view), "vkCreateImageView");
        viewRange = {viewInfo.viewType, viewInfo.subresourceRange.levelCount, viewInfo.subresourceRange.layerCount};
        createFirstLayerView(descriptor, viewInfo);
        prepareBaseLevelView(descriptor, viewInfo);
        prepareSrgbView(descriptor, viewInfo, unormView);
        if (profile) {
            auto& totals = Profile();
            totals.view += timer.lap();
            if (++totals.count % 200 == 0) AgcDriver::ProfilePrint_nid_no_patch("[texture] %llu textures (%llu copied from storage images, %llu uploads recorded): allocate+image %.0f ms, guest read %.0f ms, detile+copy %.0f ms, view+buffer release %.0f ms\n", static_cast<unsigned long long>(totals.count), static_cast<unsigned long long>(totals.fromStorage), static_cast<unsigned long long>(totals.recordedUploads), totals.allocate, totals.read, totals.gpu, totals.view);
            if (layerRows) {
                const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
                totals.layerRowsMs += ms;
                AgcDriver::ProfilePrint_nid_no_patch("[texture] layer rows 0x%llx: %u slices of %u texels as a %ux%u image in %.2f ms (%llu layer-row textures, %.0f ms in all)\n", static_cast<unsigned long long>(descriptor.baseAddress), rowLayers, descriptor.width, descriptor.width, rowLayers * 2u, ms, static_cast<unsigned long long>(++totals.layerRows), totals.layerRowsMs);
            }
        }
        owned->CountSampled();
    } catch (...) {
        release();
        throw;
    }
}

VkFormat Texture::DepthCopyFormat(VkFormat colorFormat) {
    switch (colorFormat) {
        case VK_FORMAT_R32_SFLOAT: return VK_FORMAT_D32_SFLOAT;
        case VK_FORMAT_R16_UNORM: return VK_FORMAT_D16_UNORM;
        default: return VK_FORMAT_UNDEFINED;
    }
}

bool Texture::CanDepthCopyFrom(const StorageTexture& source, const GuestTextureResource& descriptor) {
    if (!CanCopyFrom(source, descriptor) || descriptor.dimension == TextureDimension::k3D) return false;
    if (DepthCopyFormat(ResolveTextureFormat(descriptor.format)) == VK_FORMAT_UNDEFINED) return false;
    if (ResolveTextureFormat(source.Descriptor().format) != ResolveTextureFormat(descriptor.format)) return false;
    const auto geometry = DescribeSurface(descriptor);
    return geometry.imageDepth == 1 && source.ImageDepth() == 1 && source.ImageLayers() >= geometry.imageLayers && source.Descriptor().mipCount >= descriptor.mipCount;
}

bool Texture::CanBlockCopyFrom(const StorageTexture& source, const GuestTextureResource& descriptor) {
    if (DecodeRdna2Bc1(descriptor.format) || IsUnpackedDepthStencilFormat(descriptor.format)) return false;
    const auto& from = source.Descriptor();
    if (descriptor.dimension == TextureDimension::k3D) {
        if (IsBlockCompressed(descriptor.format) || IsBlockCompressed(from.format) || IsRepackedTextureFormat(descriptor.format) || BytesPerElement(from.format) != BytesPerElement(descriptor.format)) return false;
        if (from.dimension != TextureDimension::k2DArray || descriptor.tileMode == TextureTileMode::kLinear) return false;
        if (descriptor.baseAddress != from.baseAddress || descriptor.pipeBankXor != from.pipeBankXor || descriptor.tileMode != from.tileMode || descriptor.mipCount != 1u || from.mipCount != 1u || descriptor.width > from.width || descriptor.height > from.height) return false;
        const auto geometry = DescribeSurface(descriptor);
        return !geometry.thick && geometry.imageDepth > 1u && source.ImageDepth() == 1u && source.ImageLayers() == geometry.imageDepth;
    }
    if (descriptor.gcnPitch != 0 && from.gcnPitch == descriptor.gcnPitch && (descriptor.width != from.width || descriptor.height != from.height)) {
        return !IsBlockCompressed(descriptor.format) && !IsBlockCompressed(from.format) && !IsSrgbTextureFormat(descriptor.format) && BytesPerElement(from.format) == BytesPerElement(descriptor.format)
            && descriptor.baseAddress == from.baseAddress && descriptor.tileMode == from.tileMode && descriptor.dimension == TextureDimension::k2D && from.dimension == TextureDimension::k2D
            && descriptor.mipCount == 1u && from.mipCount == 1u && descriptor.width <= from.width && descriptor.height <= from.height
            && SameSurfaceLayout(descriptor, from)
            && source.ImageDepth() == 1 && DescribeSurface(descriptor).guestBytes == source.GuestBytes();
    }
    if (!IsBlockCompressed(descriptor.format) || IsBlockCompressed(from.format) || BytesPerElement(from.format) != BytesPerElement(descriptor.format)) return false;
    if (descriptor.dimension != TextureDimension::k2D && descriptor.dimension != TextureDimension::k2DArray) return false;
    if (descriptor.baseAddress != from.baseAddress || descriptor.pipeBankXor != from.pipeBankXor || StorageDimension(descriptor) != StorageDimension(from) || descriptor.tileMode != from.tileMode || descriptor.depthOrLastArray != from.depthOrLastArray || !LevelsLieAsInChain(descriptor, from)) return false;
    for (std::uint32_t level = 0; level < descriptor.mipCount; ++level) {
        const auto width = std::max(descriptor.width >> level, 1u);
        const auto height = std::max(descriptor.height >> level, 1u);
        if (width % 4u != 0 || height % 4u != 0 || std::max(from.width >> level, 1u) != width / 4u || std::max(from.height >> level, 1u) != height / 4u) return false;
    }
    const auto geometry = DescribeSurface(descriptor);
    return geometry.imageDepth == 1 && source.ImageDepth() == 1 && source.ImageLayers() >= geometry.imageLayers;
}

bool Texture::CanRepackCopyFrom(const StorageTexture& source, const GuestTextureResource& descriptor) {
    const auto& from = source.Descriptor();
    if (!IsRepackedTextureFormat(descriptor.format) || descriptor.dimension == TextureDimension::k3D || ResolveTextureFormat(from.format) != ResolveTextureFormat(descriptor.format)) return false;
    if (descriptor.baseAddress != from.baseAddress || descriptor.pipeBankXor != from.pipeBankXor || descriptor.width != from.width || descriptor.height != from.height || !ArrayLayersServeView(from, descriptor) || descriptor.tileMode != from.tileMode || !LevelsLieAsInChain(descriptor, from)) return false;
    const auto geometry = DescribeSurface(descriptor);
    return geometry.imageDepth == 1 && source.ImageDepth() == 1 && source.ImageLayers() >= geometry.imageLayers;
}

Texture::Texture(const Context& context, const std::shared_ptr<StorageTexture>& source, const GuestTextureResource& descriptor, VkComponentMapping components, RepackCopyTag) : context(context), storageSource(source), perUseCopy(PerUseCopy::RefreshedOnReuse), repackCopy(true) {
    try {
        Require(source != nullptr && CanRepackCopyFrom(*source, descriptor), "storage image cannot serve a repacked copy of the sampled texture");
        const auto format = SampledTextureFormat(context, descriptor.format);
        copyRepack = TextureRepackFor(descriptor.format);
        const auto geometry = DescribeSurface(descriptor);
        copyWidth = descriptor.width;
        copyHeight = descriptor.height;
        copyLevels = descriptor.mipCount;
        copyLayers = geometry.imageLayers;
        copyElementBytes = BytesPerElement(descriptor.format);
#ifdef APS5_DEBUG_LOG
        AGC_LOG_DEFERRED(stdout, "Texture address=0x%llx %ux%u mips=%u layers=%u repacked copy of storage image (guest format %u -> vk %d)", static_cast<unsigned long long>(descriptor.baseAddress), descriptor.width, descriptor.height, descriptor.mipCount, copyLayers, descriptor.format, static_cast<int>(format));
#endif

        VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        imageInfo.flags = descriptor.dimension == TextureDimension::kCube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0u;
        imageInfo.imageType = ImageTypeFor(descriptor.dimension);
        imageInfo.format = format;
        imageInfo.extent = {descriptor.width, descriptor.height, 1u};
        imageInfo.mipLevels = copyLevels;
        imageInfo.arrayLayers = copyLayers;
        imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        owned = std::make_shared<OwnedImage>(context, VK_NULL_HANDLE, VK_NULL_HANDLE);
        Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &imageInfo, nullptr, &image), "vkCreateImage repacked copy");
        owned->image = image;
        owned->Allocate(context, imageInfo, "vkAllocateMemory repacked copy", true);
        allocationBytes = owned->memoryBytes;
        Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, image, owned->allocation.Memory(), owned->allocation.Offset()), "vkBindImageMemory repacked copy");

        const auto viewLevelCount = std::min(descriptor.lastLevel, descriptor.mipCount - 1u) - descriptor.baseLevel + 1u;
        const auto viewLayerCount = geometry.imageLayers - descriptor.baseArray;
        if (descriptor.dimension == TextureDimension::kCube) {
            Require(viewLayerCount >= 6u, "guest cube texture view holds fewer than 6 array slices");
        }
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = image;
        viewInfo.viewType = ViewTypeFor(descriptor.dimension, viewLayerCount);
        viewInfo.format = format;
        viewFormat = format;
        viewInfo.components = components;
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, descriptor.baseLevel, viewLevelCount, descriptor.baseArray, viewLayerCount};
        VkImageViewMinLodCreateInfoEXT minLod{VK_STRUCTURE_TYPE_IMAGE_VIEW_MIN_LOD_CREATE_INFO_EXT};
        ChainMinLod(context, descriptor, viewInfo, minLod);
        viewComponents = viewInfo.components;
        Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &view), "vkCreateImageView repacked copy");
        viewRange = {viewInfo.viewType, viewInfo.subresourceRange.levelCount, viewInfo.subresourceRange.layerCount};
        createFirstLayerView(descriptor, viewInfo);
        prepareBaseLevelView(descriptor, viewInfo);
        owned->CountSampled();
    } catch (...) {
        release();
        throw;
    }
}

Texture::Texture(const Context& context, const std::shared_ptr<StorageTexture>& source, const GuestTextureResource& descriptor, VkComponentMapping components, BlockCopyTag, bool unormView) : context(context), storageSource(source), perUseCopy(PerUseCopy::RefreshedOnReuse) {
    try {
        Require(source != nullptr && CanBlockCopyFrom(*source, descriptor), "storage image cannot serve a block copy of the sampled texture");
        blockFormat = SampledTextureFormat(context, descriptor.format);
        const auto geometry = DescribeSurface(descriptor);
        copyTexelsPerElement = IsBlockCompressed(descriptor.format) ? 4u : 1u;
        copyWidth = descriptor.width;
        copyHeight = descriptor.height;
        copyLevels = descriptor.mipCount;
        copyLayers = geometry.imageLayers;
        copyDepth = geometry.imageDepth;
        copyElementBytes = BytesPerElement(descriptor.format);
#ifdef APS5_DEBUG_LOG
        AGC_LOG_DEFERRED(stdout, "Texture address=0x%llx %ux%u mips=%u layers=%u block copy of storage image (guest format %u -> vk %d)", static_cast<unsigned long long>(descriptor.baseAddress), descriptor.width, descriptor.height, descriptor.mipCount, copyLayers, source->Descriptor().format, static_cast<int>(blockFormat));
#endif

        VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        imageInfo.imageType = copyDepth > 1u ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
        imageInfo.format = blockFormat;
        imageInfo.extent = {descriptor.width, descriptor.height, copyDepth};
        imageInfo.mipLevels = copyLevels;
        imageInfo.arrayLayers = copyLayers;
        imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.flags = SrgbTwinFormat(context, blockFormat, unormView) != VK_FORMAT_UNDEFINED ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT : 0u;
        imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        owned = std::make_shared<OwnedImage>(context, VK_NULL_HANDLE, VK_NULL_HANDLE);
        Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &imageInfo, nullptr, &image), "vkCreateImage block copy");
        owned->image = image;
        owned->Allocate(context, imageInfo, "vkAllocateMemory block copy", true);
        allocationBytes = owned->memoryBytes;
        Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, image, owned->allocation.Memory(), owned->allocation.Offset()), "vkBindImageMemory block copy");

        const auto viewLevelCount = std::min(descriptor.lastLevel, descriptor.mipCount - 1u) - descriptor.baseLevel + 1u;
        const auto viewLayerCount = geometry.imageLayers - descriptor.baseArray;
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = image;
        viewInfo.viewType = ViewTypeFor(descriptor.dimension, viewLayerCount);
        viewInfo.format = blockFormat;
        viewFormat = blockFormat;
        viewInfo.components = components;
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, descriptor.baseLevel, viewLevelCount, descriptor.baseArray, viewLayerCount};
        VkImageViewMinLodCreateInfoEXT minLod{VK_STRUCTURE_TYPE_IMAGE_VIEW_MIN_LOD_CREATE_INFO_EXT};
        ChainMinLod(context, descriptor, viewInfo, minLod);
        viewComponents = viewInfo.components;
        Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &view), "vkCreateImageView block copy");
        viewRange = {viewInfo.viewType, viewInfo.subresourceRange.levelCount, viewInfo.subresourceRange.layerCount};
        createFirstLayerView(descriptor, viewInfo);
        prepareBaseLevelView(descriptor, viewInfo);
        prepareSrgbView(descriptor, viewInfo, unormView);
        owned->CountSampled();
    } catch (...) {
        release();
        throw;
    }
}

Texture::Texture(const Context& context, const std::shared_ptr<StorageTexture>& source, const GuestTextureResource& descriptor, VkComponentMapping components, DepthCopyTag) : context(context), storageSource(source), perUseCopy(PerUseCopy::RefreshedOnReuse) {
    try {
        Require(source != nullptr && CanDepthCopyFrom(*source, descriptor), "storage image cannot serve a depth copy of the sampled texture");
        const auto colorFormat = ResolveTextureFormat(descriptor.format);
        depthFormat = DepthCopyFormat(colorFormat);
        const auto geometry = DescribeSurface(descriptor);
        copyWidth = descriptor.width;
        copyHeight = descriptor.height;
        copyLevels = descriptor.mipCount;
        copyLayers = geometry.imageLayers;
        copyElementBytes = BytesPerElement(descriptor.format);
#ifdef APS5_DEBUG_LOG
        AGC_LOG_DEFERRED(stdout, "Texture address=0x%llx %ux%u mips=%u layers=%u depth copy of storage image (vk=%d -> %d)", static_cast<unsigned long long>(descriptor.baseAddress), descriptor.width, descriptor.height, descriptor.mipCount, copyLayers, static_cast<int>(colorFormat), static_cast<int>(depthFormat));
#endif

        const bool depth1D = descriptor.dimension == TextureDimension::k1D || descriptor.dimension == TextureDimension::k1DArray;
        VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        imageInfo.flags = descriptor.dimension == TextureDimension::kCube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0u;
        imageInfo.imageType = depth1D ? VK_IMAGE_TYPE_2D : ImageTypeFor(descriptor.dimension);
        imageInfo.format = depthFormat;
        imageInfo.extent = {descriptor.width, depth1D ? 1u : descriptor.height, 1u};
        imageInfo.mipLevels = copyLevels;
        imageInfo.arrayLayers = copyLayers;
        imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        owned = std::make_shared<OwnedImage>(context, VK_NULL_HANDLE, VK_NULL_HANDLE);
        Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &imageInfo, nullptr, &image), "vkCreateImage depth copy");
        owned->image = image;
        owned->Allocate(context, imageInfo, "vkAllocateMemory depth copy", true);
        allocationBytes = owned->memoryBytes;
        Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, image, owned->allocation.Memory(), owned->allocation.Offset()), "vkBindImageMemory depth copy");

        const auto viewLevelCount = std::min(descriptor.lastLevel, descriptor.mipCount - 1u) - descriptor.baseLevel + 1u;
        const auto viewLayerCount = geometry.imageLayers - descriptor.baseArray;
        if (descriptor.dimension == TextureDimension::kCube) {
            Require(viewLayerCount >= 6u, "guest cube texture view holds fewer than 6 array slices");
        }
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = image;
        viewInfo.viewType = depth1D ? (descriptor.dimension == TextureDimension::k1DArray ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D) : ViewTypeFor(descriptor.dimension, viewLayerCount);
        viewInfo.format = depthFormat;
        viewInfo.components = VkComponentMapping{};
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, descriptor.baseLevel, viewLevelCount, descriptor.baseArray, viewLayerCount};
        VkImageViewMinLodCreateInfoEXT minLod{VK_STRUCTURE_TYPE_IMAGE_VIEW_MIN_LOD_CREATE_INFO_EXT};
        ChainMinLod(context, descriptor, viewInfo, minLod);
        viewComponents = viewInfo.components;
        Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &view), "vkCreateImageView depth copy");
        viewRange = {viewInfo.viewType, viewInfo.subresourceRange.levelCount, viewInfo.subresourceRange.layerCount};
        createFirstLayerView(descriptor, viewInfo);
        prepareBaseLevelView(descriptor, viewInfo);
        static_cast<void>(components);
        depthCopyTextures.fetch_add(1, std::memory_order_relaxed);
        owned->CountSampled();
    } catch (...) {
        release();
        throw;
    }
}

bool Texture::CanSrgbExpandFrom(const Context& context, const StorageTexture& source, const GuestTextureResource& descriptor) {
    if (!SrgbExpandsToRgba8(context, descriptor.format) || !CanCopyFrom(source, descriptor) || descriptor.dimension == TextureDimension::k3D) return false;
    if (!StorageFormatAvailable(context, source.Descriptor().format) || StorageFormatForGuest(context, source.Descriptor().format) != SampledTextureFormat(context, descriptor.format)) return false;
    const auto geometry = DescribeSurface(descriptor);
    return geometry.imageDepth == 1 && source.ImageDepth() == 1 && source.ImageLayers() >= geometry.imageLayers && source.Descriptor().mipCount >= descriptor.mipCount;
}

Texture::Texture(const Context& context, const std::shared_ptr<StorageTexture>& source, const GuestTextureResource& descriptor, VkComponentMapping components, SrgbExpandTag) : context(context), storageSource(source), perUseCopy(PerUseCopy::RefreshedOnReuse), srgbExpand(true) {
    try {
        Require(source != nullptr && CanSrgbExpandFrom(context, *source, descriptor), "storage image cannot serve an sRGB copy of the sampled texture");
        const auto geometry = DescribeSurface(descriptor);
        copyWidth = descriptor.width;
        copyHeight = descriptor.height;
        copyLevels = descriptor.mipCount;
        copyLayers = geometry.imageLayers;
        APS5_LOG_OUT("Texture address=0x%llx %ux%u mips=%u layers=%u sRGB copy of storage image (guest format %u)", static_cast<unsigned long long>(descriptor.baseAddress), descriptor.width, descriptor.height, descriptor.mipCount, copyLayers, descriptor.format);
        auto expanded = CreateExpandImage(context, descriptor, {descriptor.width, descriptor.height, 1u}, descriptor.mipCount, copyLayers);
        image = expanded.image;
        owned = std::move(expanded.owned);
        allocationBytes = expanded.bytes;

        const auto viewLevelCount = std::min(descriptor.lastLevel, descriptor.mipCount - 1u) - descriptor.baseLevel + 1u;
        const auto viewLayerCount = geometry.imageLayers - descriptor.baseArray;
        if (descriptor.dimension == TextureDimension::kCube) {
            Require(viewLayerCount % 6u == 0, "guest cube texture view does not contain a multiple of 6 array slices");
        }
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = image;
        viewInfo.viewType = ViewTypeFor(descriptor.dimension, viewLayerCount);
        viewInfo.format = VK_FORMAT_R8G8B8A8_SRGB;
        viewFormat = viewInfo.format;
        viewInfo.components = components;
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, descriptor.baseLevel, viewLevelCount, descriptor.baseArray, viewLayerCount};
        VkImageViewMinLodCreateInfoEXT minLod{VK_STRUCTURE_TYPE_IMAGE_VIEW_MIN_LOD_CREATE_INFO_EXT};
        ChainMinLod(context, descriptor, viewInfo, minLod);
        viewComponents = viewInfo.components;
        Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &view), "vkCreateImageView sRGB copy");
        viewRange = {viewInfo.viewType, viewInfo.subresourceRange.levelCount, viewInfo.subresourceRange.layerCount};
        createFirstLayerView(descriptor, viewInfo);
        prepareBaseLevelView(descriptor, viewInfo);
        prepareSrgbView(descriptor, viewInfo, true);
        sourceDescriptor = descriptor;
        owned->CountSampled();
    } catch (...) {
        release();
        throw;
    }
}

bool Texture::refreshSrgbExpand() {
    auto* recorder = Recorder::Active();
    std::unique_ptr<CommandBatch> batch;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    if (recorder != nullptr) {
        commands = recorder->Commands(PassBreak::Copy);
        recorder->Keep(owned);
        recorder->Keep(storageSource);
    } else {
        batch = std::make_unique<CommandBatch>(context);
        commands = batch->Handle();
    }
    const auto barrier = context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier");
    const VkMemoryBarrier produced{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT};
    VkImageMemoryBarrier toTransferDst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toTransferDst.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    toTransferDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toTransferDst.oldLayout = copiedOnce ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
    toTransferDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toTransferDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toTransferDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toTransferDst.image = image;
    toTransferDst.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, copyLevels, 0, copyLayers};
    barrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &produced, 0, nullptr, 1, &toTransferDst);
    RecordExpandBlit(context, commands, storageSource->Image(), VK_IMAGE_LAYOUT_GENERAL, image, sourceDescriptor, {sourceDescriptor.width, sourceDescriptor.height, 1u}, sourceDescriptor.mipCount, copyLayers);
    VkImageMemoryBarrier toShaderRead = toTransferDst;
    toShaderRead.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toShaderRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    toShaderRead.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toShaderRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &toShaderRead);
    if (batch) batch->SubmitAndWait();
    copiedOnce = true;
    copiedVersion = storageSource->Version();
    return true;
}

bool Texture::RefreshDepthCopy() {
    if (perUseCopy != PerUseCopy::RefreshedOnReuse || storageSource == nullptr) return false;
    if (copiedOnce && storageSource->Version() == copiedVersion) return false;
    if (blockFormat != VK_FORMAT_UNDEFINED) return refreshBlockCopy();
    if (srgbExpand) return refreshSrgbExpand();
    std::uint64_t linearBytes = 0;
    for (std::uint32_t level = 0; level < copyLevels; ++level) linearBytes += static_cast<std::uint64_t>(std::max(copyWidth >> level, 1u)) * std::max(copyHeight >> level, 1u) * copyElementBytes * copyLayers;
    auto linear = std::make_shared<DeviceBuffer>(context, static_cast<std::size_t>((linearBytes + 3u) & ~std::uint64_t{3}), VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | (repackCopy ? VK_BUFFER_USAGE_STORAGE_BUFFER_BIT : 0u));
    std::vector<VkBufferImageCopy> fromSource, toDepth;
    std::uint64_t offset = 0;
    for (std::uint32_t level = 0; level < copyLevels; ++level) {
        const VkExtent3D extent{std::max(copyWidth >> level, 1u), std::max(copyHeight >> level, 1u), 1u};
        VkBufferImageCopy region{};
        region.bufferOffset = offset;
        region.bufferRowLength = 0;
        region.bufferImageHeight = 0;
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, copyLayers};
        region.imageOffset = {0, 0, 0};
        region.imageExtent = extent;
        fromSource.push_back(region);
        region.imageSubresource.aspectMask = repackCopy ? VK_IMAGE_ASPECT_COLOR_BIT : VK_IMAGE_ASPECT_DEPTH_BIT;
        toDepth.push_back(region);
        offset += static_cast<std::uint64_t>(extent.width) * extent.height * copyElementBytes * copyLayers;
    }
    auto* recorder = Recorder::Active();
    std::unique_ptr<CommandBatch> batch;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    if (recorder != nullptr) {
        commands = recorder->Commands(PassBreak::Copy);
        recorder->Keep(linear, linear->Size());
        recorder->Keep(owned);
        recorder->Keep(storageSource);
    } else {
        batch = std::make_unique<CommandBatch>(context);
        commands = batch->Handle();
    }
    const auto barrier = context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier");
    const VkMemoryBarrier produced{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT};
    VkImageMemoryBarrier toTransferDst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toTransferDst.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    toTransferDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toTransferDst.oldLayout = copiedOnce ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
    toTransferDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toTransferDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toTransferDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toTransferDst.image = image;
    toTransferDst.subresourceRange = {static_cast<VkImageAspectFlags>(repackCopy ? VK_IMAGE_ASPECT_COLOR_BIT : VK_IMAGE_ASPECT_DEPTH_BIT), 0, copyLevels, 0, copyLayers};
    barrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &produced, 0, nullptr, 1, &toTransferDst);
    context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, storageSource->Image(), VK_IMAGE_LAYOUT_GENERAL, linear->Handle(), static_cast<std::uint32_t>(fromSource.size()), fromSource.data());
    VkBufferMemoryBarrier linearReady{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    linearReady.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    linearReady.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    linearReady.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    linearReady.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    linearReady.buffer = linear->Handle();
    linearReady.offset = 0;
    linearReady.size = VK_WHOLE_SIZE;
    if (repackCopy) {
        Require(context.detiler != nullptr, "a repacked texture copy needs the texture detiler");
        linearReady.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 1, &linearReady, 0, nullptr);
        for (const auto& region : fromSource) {
            const auto bytes = static_cast<std::uint64_t>(region.imageExtent.width) * region.imageExtent.height * copyElementBytes * copyLayers;
            context.detiler->DispatchRepack(commands, linear->Handle(), region.bufferOffset, linear->Handle(), region.bufferOffset, bytes, copyRepack);
        }
        linearReady.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        linearReady.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barrier(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1, &linearReady, 0, nullptr);
    } else {
        barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1, &linearReady, 0, nullptr);
    }
    context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, linear->Handle(), image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<std::uint32_t>(toDepth.size()), toDepth.data());
    VkImageMemoryBarrier toShaderRead{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toShaderRead.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toShaderRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    toShaderRead.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toShaderRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    toShaderRead.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toShaderRead.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toShaderRead.image = image;
    toShaderRead.subresourceRange = toTransferDst.subresourceRange;
    barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &toShaderRead);
    if (batch) batch->SubmitAndWait();
    copiedOnce = true;
    copiedVersion = storageSource->Version();
    if (!repackCopy) depthCopyRefreshes.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool Texture::refreshBlockCopy() {
    std::vector<VkImageCopy> regions;
    for (std::uint32_t level = 0; level < copyLevels; ++level) {
        VkImageCopy region{};
        region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, copyDepth > 1u ? copyDepth : copyLayers};
        region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, copyLayers};
        region.extent = {std::max(copyWidth >> level, 1u) / copyTexelsPerElement, std::max(copyHeight >> level, 1u) / copyTexelsPerElement, copyDepth};
        regions.push_back(region);
    }
    auto* recorder = Recorder::Active();
    std::unique_ptr<CommandBatch> batch;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    if (recorder != nullptr) {
        commands = recorder->Commands(PassBreak::Copy);
        recorder->Keep(owned);
        recorder->Keep(storageSource);
    } else {
        batch = std::make_unique<CommandBatch>(context);
        commands = batch->Handle();
    }
    const auto barrier = context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier");
    const VkMemoryBarrier produced{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT};
    VkImageMemoryBarrier toTransferDst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toTransferDst.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    toTransferDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toTransferDst.oldLayout = copiedOnce ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
    toTransferDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toTransferDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toTransferDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toTransferDst.image = image;
    toTransferDst.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, copyLevels, 0, copyLayers};
    barrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &produced, 0, nullptr, 1, &toTransferDst);
    context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage")(commands, storageSource->Image(), VK_IMAGE_LAYOUT_GENERAL, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<std::uint32_t>(regions.size()), regions.data());
    VkImageMemoryBarrier toShaderRead = toTransferDst;
    toShaderRead.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toShaderRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    toShaderRead.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toShaderRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &toShaderRead);
    if (batch) batch->SubmitAndWait();
    copiedOnce = true;
    copiedVersion = storageSource->Version();
    return true;
}

Texture::DepthCopyCounts Texture::TakeDepthCopyCounts() {
    return {depthCopyTextures.exchange(0, std::memory_order_relaxed), depthCopyRefreshes.exchange(0, std::memory_order_relaxed)};
}

bool Texture::ReuseLookupHolds() const {
    const bool held = reuseLookup().get() == this;
    (held ? reuseLookupsHeld : reuseLookupsChanged).fetch_add(1, std::memory_order_relaxed);
    return held;
}

Texture::ReuseLookupCounts Texture::TakeReuseLookupCounts() {
    return {reuseLookupsHeld.exchange(0, std::memory_order_relaxed), reuseLookupsChanged.exchange(0, std::memory_order_relaxed)};
}

bool Texture::CanCopyFrom(const StorageTexture& source, const GuestTextureResource& descriptor) {
    const auto& from = source.Descriptor();
    if (IsBlockCompressed(descriptor.format) || IsBlockCompressed(from.format)) return false;
    // Same memory, same layout, same texel size: the GPU copy reinterprets the texels exactly as a
    // guest read through the sampled descriptor would.
    if (IsRepackedTextureFormat(descriptor.format) || IsUnpackedDepthStencilFormat(descriptor.format)) return false;
    return descriptor.baseAddress == from.baseAddress && descriptor.pipeBankXor == from.pipeBankXor && descriptor.width == from.width && descriptor.height == from.height && SameSurfaceLayout(descriptor, from) && ArrayLayersServeView(from, descriptor) && descriptor.tileMode == from.tileMode && LevelsLieAsInChain(descriptor, from) && BytesPerElement(descriptor.format) == BytesPerElement(from.format) && BlockWidth(descriptor.format) == BlockWidth(from.format) && source.AllowsSampledFormat(descriptor.format);
}

Texture::Texture(const Context& context, const std::shared_ptr<StorageTexture>& source, const GuestTextureResource& descriptor, VkComponentMapping components) : context(context), storageSource(source) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    PhaseTimer timer;
    try {
        Require(source != nullptr && CanCopyFrom(*source, descriptor), "storage image does not match the sampled texture");
        const auto vkFormat = SampledTextureFormat(context, descriptor.format);
        const auto geometry = DescribeSurface(descriptor);
#ifdef APS5_DEBUG_LOG
        AGC_LOG_DEFERRED(stdout, "Texture address=0x%llx %ux%u mips=%u viewed from storage image (vk=%d)", static_cast<unsigned long long>(descriptor.baseAddress), descriptor.width, descriptor.height, descriptor.mipCount, static_cast<int>(vkFormat));
#endif
        // Storage images stay in the general layout; the view samples them there.
        layout = VK_IMAGE_LAYOUT_GENERAL;
        const auto viewLevelCount = std::min(descriptor.lastLevel, descriptor.mipCount - 1u) - descriptor.baseLevel + 1u;
        const auto viewLayerCount = std::min(geometry.imageLayers, source->ImageLayers()) - descriptor.baseArray;
        if (descriptor.dimension == TextureDimension::kCube) {
            Require(viewLayerCount >= 6u, "guest cube texture view holds fewer than 6 array slices");
        }
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = source->Image();
        VkImageViewUsageCreateInfo usage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
        usage.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
        viewInfo.pNext = &usage;
        viewInfo.viewType = ViewTypeFor(descriptor.dimension, viewLayerCount);
        viewInfo.format = vkFormat;
        viewFormat = vkFormat;
        viewInfo.components = components;
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, descriptor.baseLevel, viewLevelCount, descriptor.baseArray, viewLayerCount};
        VkImageViewMinLodCreateInfoEXT minLod{VK_STRUCTURE_TYPE_IMAGE_VIEW_MIN_LOD_CREATE_INFO_EXT};
        ChainMinLod(context, descriptor, viewInfo, minLod);
        viewComponents = viewInfo.components;
        Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &view), "vkCreateImageView storage view");
        viewRange = {viewInfo.viewType, viewInfo.subresourceRange.levelCount, viewInfo.subresourceRange.layerCount};
        createFirstLayerView(descriptor, viewInfo);
        prepareBaseLevelView(descriptor, viewInfo);
        prepareSrgbView(descriptor, viewInfo, true);
        if (profile) {
            auto& totals = Profile();
            totals.view += timer.lap();
            ++totals.fromStorage;
            if (++totals.count % 200 == 0) AgcDriver::ProfilePrint_nid_no_patch("[texture] %llu textures (%llu viewed from storage images): allocate+image %.0f ms, guest read %.0f ms, detile+copy %.0f ms, view+buffer release %.0f ms\n", static_cast<unsigned long long>(totals.count), static_cast<unsigned long long>(totals.fromStorage), totals.allocate, totals.read, totals.gpu, totals.view);
        }
    } catch (...) {
        release();
        throw;
    }
}

Texture::Texture(const Context& context, VkImage depthImage, VkFormat depthFormat, VkImageAspectFlags aspect, VkComponentMapping components, VkImageViewType viewType, std::uint32_t baseLayer, std::shared_ptr<OwnedImage> owner, VkImageUsageFlags usage, std::uint32_t layerCount) : context(context), owned(std::move(owner)) {
    Require(owned == nullptr || (owned->image == depthImage && owned->context.device == context.device), "a depth sampled view must retain its own device and image");
    layout = VK_IMAGE_LAYOUT_GENERAL;
    VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    VkImageViewUsageCreateInfo viewUsage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
    viewUsage.usage = usage;
    if (usage != 0) viewInfo.pNext = &viewUsage;
    viewInfo.image = depthImage;
    viewInfo.viewType = viewType;
    viewInfo.format = depthFormat;
    viewFormat = depthFormat;
    viewInfo.components = components;
    viewComponents = viewInfo.components;
    viewInfo.subresourceRange = {aspect, 0, 1, baseLayer, viewType == VK_IMAGE_VIEW_TYPE_2D ? 1u : layerCount};
    Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &view), "vkCreateImageView depth plane");
    viewRange = {viewInfo.viewType, viewInfo.subresourceRange.levelCount, viewInfo.subresourceRange.layerCount};
    if (viewType != VK_IMAGE_VIEW_TYPE_2D_ARRAY) return;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.subresourceRange.layerCount = 1;
    Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &firstLayerView), "vkCreateImageView depth plane first layer");
    firstLayerRange = {viewInfo.viewType, viewInfo.subresourceRange.levelCount, viewInfo.subresourceRange.layerCount};
}

Texture::~Texture() {
    release();
}

void Texture::createFirstLayerView(const GuestTextureResource& descriptor, VkImageViewCreateInfo viewInfo) {
    if (descriptor.dimension == TextureDimension::k2D && viewInfo.viewType == VK_IMAGE_VIEW_TYPE_2D && viewInfo.subresourceRange.layerCount == 1u) {
        arrayMinLod = ChainedMinLod(viewInfo);
        auto info = viewInfo;
        info.pNext = nullptr;
        info.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        arrayInfo = info;
    }
    const bool line = descriptor.dimension == TextureDimension::k1DArray && viewInfo.viewType == VK_IMAGE_VIEW_TYPE_1D_ARRAY;
    if (!line && descriptor.dimension != TextureDimension::k2DArray && (viewInfo.viewType != VK_IMAGE_VIEW_TYPE_2D_ARRAY || descriptor.dimension != TextureDimension::k1DArray)) return;
    viewInfo.viewType = line ? VK_IMAGE_VIEW_TYPE_1D : VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.subresourceRange.layerCount = 1;
    Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &firstLayerView), "vkCreateImageView first layer");
    firstLayerRange = {viewInfo.viewType, viewInfo.subresourceRange.levelCount, viewInfo.subresourceRange.layerCount};
}

void Texture::prepareBaseLevelView(const GuestTextureResource& descriptor, VkImageViewCreateInfo viewInfo) {
    if (viewInfo.subresourceRange.levelCount == 1u) return;
    const bool depth1D = (viewInfo.subresourceRange.aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT) && (descriptor.dimension == TextureDimension::k1D || descriptor.dimension == TextureDimension::k1DArray);
    if (!depth1D && descriptor.dimension != TextureDimension::k1D && descriptor.dimension != TextureDimension::k2D && descriptor.dimension != TextureDimension::k2DArray) return;
    viewInfo.pNext = nullptr;
    viewInfo.viewType = (descriptor.dimension == TextureDimension::k1D && !depth1D) ? VK_IMAGE_VIEW_TYPE_1D : VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.subresourceRange.levelCount = 1;
    viewInfo.subresourceRange.layerCount = 1;
    baseLevelInfo = viewInfo;
}

void Texture::prepareSrgbView(const GuestTextureResource& descriptor, VkImageViewCreateInfo viewInfo, bool unormView) {
    const auto format = SrgbTwinFormat(context, viewInfo.format, unormView);
    if (format == VK_FORMAT_UNDEFINED) return;
    srgbMinLod = ChainedMinLod(viewInfo);
    viewInfo.pNext = nullptr;
    viewInfo.format = format;
    if (IsSrgbTextureFormat(descriptor.format)) unormInfo = viewInfo;
    else srgbInfo = viewInfo;
}

VkImageView Texture::SrgbView(bool firstLayer, bool baseLevel) const {
    Require(HasSrgbView(), "a texture has no sRGB view for a sampler that forces sRGB decoding");
    return SampledGammaView(firstLayer, baseLevel, true);
}

VkImageView Texture::SampledGammaView(bool firstLayer, bool baseLevel, bool srgb) const {
    const auto& prepared = srgb ? srgbInfo : unormInfo;
    Require(prepared.has_value(), "a texture of view format " + std::to_string(viewFormat) + " has no " + (srgb ? "sRGB" : "UNORM") + " view for the sampler decode mode");
    std::lock_guard lock(srgbMutex);
    auto& slot = (srgb ? srgbViews : unormViews)[baseLevel ? 2u : firstLayer ? 1u : 0u];
    if (slot != VK_NULL_HANDLE) return slot;
    VkImageViewCreateInfo info = *prepared;
    VkImageViewUsageCreateInfo usage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
    usage.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
    info.pNext = &usage;
    VkImageViewMinLodCreateInfoEXT minLod{VK_STRUCTURE_TYPE_IMAGE_VIEW_MIN_LOD_CREATE_INFO_EXT};
    if (baseLevel) {
        info.viewType = info.viewType == VK_IMAGE_VIEW_TYPE_1D || info.viewType == VK_IMAGE_VIEW_TYPE_1D_ARRAY ? VK_IMAGE_VIEW_TYPE_1D : VK_IMAGE_VIEW_TYPE_2D;
        info.subresourceRange.levelCount = 1;
        info.subresourceRange.layerCount = 1;
    } else {
        if (firstLayer) {
            info.viewType = info.viewType == VK_IMAGE_VIEW_TYPE_1D_ARRAY ? VK_IMAGE_VIEW_TYPE_1D : VK_IMAGE_VIEW_TYPE_2D;
            info.subresourceRange.layerCount = 1;
        }
        if (srgbMinLod != 0.0f) {
            minLod.minLod = srgbMinLod;
            minLod.pNext = info.pNext;
            info.pNext = &minLod;
        }
    }
    Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &info, nullptr, &slot), "vkCreateImageView sRGB");
    return slot;
}

VkImageView Texture::ArrayView() const {
    Require(arrayInfo.has_value(), "a 2D array view of a texture needs a single-layer 2D texture");
    std::lock_guard lock(arrayMutex);
    if (arrayView == VK_NULL_HANDLE) {
        auto info = *arrayInfo;
        VkImageViewUsageCreateInfo usage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
        usage.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
        info.pNext = &usage;
        VkImageViewMinLodCreateInfoEXT minLod{VK_STRUCTURE_TYPE_IMAGE_VIEW_MIN_LOD_CREATE_INFO_EXT};
        if (arrayMinLod != 0.0f) {
            minLod.minLod = arrayMinLod;
            minLod.pNext = info.pNext;
            info.pNext = &minLod;
        }
        Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &info, nullptr, &arrayView), "vkCreateImageView 2D array");
    }
    return arrayView;
}

VkImageView Texture::BaseLevelView() const {
    Require(baseLevelInfo.has_value(), "a base-level view needs a mipmapped 1D, 2D or 2D array texture");
    std::lock_guard lock(baseLevelMutex);
    if (!baseLevelView) {
        auto info = *baseLevelInfo;
        VkImageViewUsageCreateInfo usage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
        usage.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
        info.pNext = &usage;
        Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &info, nullptr, &baseLevelView), "vkCreateImageView base level");
    }
    return baseLevelView;
}

void Texture::release() noexcept {
    upload.reset();
    if (view) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, view, nullptr);
    view = VK_NULL_HANDLE;
    if (firstLayerView) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, firstLayerView, nullptr);
    firstLayerView = VK_NULL_HANDLE;
    if (baseLevelView) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, baseLevelView, nullptr);
    baseLevelView = VK_NULL_HANDLE;
    if (arrayView) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, arrayView, nullptr);
    arrayView = VK_NULL_HANDLE;
    for (auto* views : {&srgbViews, &unormViews}) {
        for (auto& gammaView : *views) {
            if (gammaView) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, gammaView, nullptr);
            gammaView = VK_NULL_HANDLE;
        }
    }
    // The image and its memory go with the last holder: this texture, or the batch still uploading it.
    owned.reset();
    image = VK_NULL_HANDLE;
}

VkImageView Texture::View() const {
    return view;
}


namespace {

VkBufferMemoryBarrier WholeBufferBarrier(VkBuffer buffer, VkAccessFlags from, VkAccessFlags to) {
    VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    barrier.srcAccessMask = from;
    barrier.dstAccessMask = to;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.buffer = buffer;
    barrier.offset = 0;
    barrier.size = VK_WHOLE_SIZE;
    return barrier;
}

bool SameViewComponentLayout(VkFormat image, VkFormat view) {
    if (image == view) return true;
    const auto imageFormat = static_cast<vk::Format>(image);
    const auto viewFormat = static_cast<vk::Format>(view);
    const auto count = vk::componentCount(imageFormat);
    if (count == 0 || count != vk::componentCount(viewFormat)) return false;
    for (std::uint8_t component = 0; component < count; ++component) {
        const auto* name = vk::componentName(imageFormat, component);
        std::uint8_t match = 0;
        while (match < count && std::strcmp(name, vk::componentName(viewFormat, match)) != 0) ++match;
        if (match == count || vk::componentBits(imageFormat, component) != vk::componentBits(viewFormat, match)) return false;
    }
    return true;
}

// Storage images cannot use sRGB formats; the shader works on the raw encoded values either way.
// The answer is a property of the physical device, so it is computed once per format (every storage
// image lookup asks: a live vkGetPhysicalDeviceFormatProperties call each time was measurable) and
// remembered as VK_FORMAT_UNDEFINED when the format has no storage form.
VkFormat StorageFormatOrUndefined(const Context& context, VkFormat format) {
    struct Table {
        AgcDriver::Mutex mutex;
        std::unordered_map<std::uint64_t, VkFormat> formats;
    };
    static Table table;
    // The key names the physical device: the headless and the windowed device share one GPU, but a
    // second GPU would answer differently.
    const auto key = (static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(context.physical)) << 20u) ^ static_cast<std::uint64_t>(format);
    {
        std::lock_guard lock(table.mutex);
        if (const auto found = table.formats.find(key); found != table.formats.end()) return found->second;
    }
    const auto supports = [&](VkFormat candidate) {
        VkFormatProperties properties{};
        context.formatProperties(context.physical, candidate, &properties);
        return (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) != 0;
    };
    const auto copies = [&](VkFormat candidate) {
        VkFormatProperties properties{};
        context.formatProperties(context.physical, candidate, &properties);
        constexpr VkFormatFeatureFlags required = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
        return (properties.optimalTilingFeatures & required) == required;
    };
    VkFormat storage = VK_FORMAT_UNDEFINED;
    const auto packed = PackedStorageViewFormat(format);
    VkFormat linear = VK_FORMAT_UNDEFINED;
    switch (format) {
        case VK_FORMAT_R8G8B8A8_SRGB: linear = VK_FORMAT_R8G8B8A8_UNORM; break;
        case VK_FORMAT_B8G8R8A8_SRGB: linear = VK_FORMAT_B8G8R8A8_UNORM; break;
        case VK_FORMAT_A8B8G8R8_SRGB_PACK32: linear = VK_FORMAT_A8B8G8R8_UNORM_PACK32; break;
        case VK_FORMAT_R8_SRGB: linear = VK_FORMAT_R8_UNORM; break;
        case VK_FORMAT_R8G8_SRGB: linear = VK_FORMAT_R8G8_UNORM; break;
        default: break;
    }
    if (packed != VK_FORMAT_UNDEFINED) {
        if (supports(packed)) storage = copies(format) ? format : packed;
    } else if (linear != VK_FORMAT_UNDEFINED) {
        if (supports(linear)) storage = linear;
    } else if (supports(format)) {
        storage = format;
    }
    std::lock_guard lock(table.mutex);
    table.formats.emplace(key, storage);
    return storage;
}

VkFormat UintStorageViewFormat(VkFormat format) {
    switch (format) {
        case VK_FORMAT_R8_SINT: return VK_FORMAT_R8_UINT;
        case VK_FORMAT_R8_UNORM:
        case VK_FORMAT_R8_SNORM: return VK_FORMAT_R8_UINT;
        case VK_FORMAT_R8G8_UNORM:
        case VK_FORMAT_R8G8_SNORM: return VK_FORMAT_R8G8_UINT;
        case VK_FORMAT_R8G8B8A8_UNORM:
        case VK_FORMAT_R8G8B8A8_SNORM: return VK_FORMAT_R8G8B8A8_UINT;
        case VK_FORMAT_R16_UNORM:
        case VK_FORMAT_R16_SNORM: return VK_FORMAT_R16_UINT;
        case VK_FORMAT_R16G16_UNORM:
        case VK_FORMAT_R16G16_SNORM: return VK_FORMAT_R16G16_UINT;
        case VK_FORMAT_R16G16B16A16_UNORM:
        case VK_FORMAT_R16G16B16A16_SNORM: return VK_FORMAT_R16G16B16A16_UINT;
        case VK_FORMAT_R8G8_SINT: return VK_FORMAT_R8G8_UINT;
        case VK_FORMAT_R8G8B8A8_SINT: return VK_FORMAT_R8G8B8A8_UINT;
        case VK_FORMAT_R16_SINT: return VK_FORMAT_R16_UINT;
        case VK_FORMAT_R16G16_SINT: return VK_FORMAT_R16G16_UINT;
        case VK_FORMAT_R16G16B16A16_SINT: return VK_FORMAT_R16G16B16A16_UINT;
        case VK_FORMAT_R32_SINT: return VK_FORMAT_R32_UINT;
        case VK_FORMAT_R32G32_SINT: return VK_FORMAT_R32G32_UINT;
        case VK_FORMAT_R32G32B32A32_SINT: return VK_FORMAT_R32G32B32A32_UINT;
        case VK_FORMAT_R16_SFLOAT: return VK_FORMAT_R16_UINT;
        case VK_FORMAT_R16G16_SFLOAT: return VK_FORMAT_R16G16_UINT;
        case VK_FORMAT_R16G16B16A16_SFLOAT: return VK_FORMAT_R16G16B16A16_UINT;
        default: return VK_FORMAT_UNDEFINED;
    }
}

std::uint32_t Float16StorageComponents(VkFormat format) {
    switch (format) {
        case VK_FORMAT_R16_SFLOAT: return 1u;
        case VK_FORMAT_R16G16_SFLOAT: return 2u;
        case VK_FORMAT_R16G16B16A16_SFLOAT: return 4u;
        default: return 0u;
    }
}

std::optional<VkImageFormatProperties> QueryStorageImageFormat(const Context& context, const VkImageCreateInfo& image) {
    VkImageFormatProperties properties{};
    VkResult result;
    if (context.imageFormatProperties2 != nullptr) {
        const VkPhysicalDeviceImageFormatInfo2 requested{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
            image.pNext, image.format, image.imageType, image.tiling, image.usage, image.flags};
        VkImageFormatProperties2 supported{VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2};
        result = context.imageFormatProperties2(context.physical, &requested, &supported);
        properties = supported.imageFormatProperties;
    } else {
        result = context.imageFormatProperties(context.physical, image.format, image.imageType, image.tiling, image.usage, image.flags, &properties);
    }
    if (result == VK_ERROR_FORMAT_NOT_SUPPORTED) return std::nullopt;
    Check(result, "query storage image format properties");
    return properties;
}

bool StorageImageFitsWithUsage(const Context& context, const VkImageCreateInfo& image) {
    if (context.imageFormatProperties2 == nullptr && context.imageFormatProperties == nullptr) return true;
    const auto properties = context.storageImageFormats != nullptr ? context.storageImageFormats->Properties(context, image) : QueryStorageImageFormat(context, image);
    return properties && properties->maxExtent.width >= image.extent.width && properties->maxExtent.height >= image.extent.height &&
        properties->maxExtent.depth >= image.extent.depth && properties->maxMipLevels >= image.mipLevels &&
        properties->maxArrayLayers >= image.arrayLayers && (properties->sampleCounts & image.samples) != 0;
}

bool Float16TransfersKeepBits(const Context& context, VkFormat format, bool colorAttachment) {
    const auto components = Float16StorageComponents(format);
    if (components == 0u) return true;
    static AgcDriver::Mutex mutex;
    using ProbeKey = std::pair<std::pair<VkDevice, VkFormat>, bool>;
    static std::map<ProbeKey, bool> known;
    const auto key = std::pair{std::pair{context.device, format}, colorAttachment};
    std::lock_guard lock(mutex);
    if (const auto found = known.find(key); found != known.end()) return found->second;

    try {
        constexpr std::uint32_t width = 128u;
        constexpr std::uint32_t height = 128u;
        const auto bytes = static_cast<std::size_t>(width) * height * components * sizeof(std::uint16_t);
        Buffer upload(context, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        Buffer readback(context, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        constexpr std::array<std::uint16_t, 8> patterns{0x7d01u, 0xfd0au, 0x7e55u, 0xfeabu, 0x7c01u, 0xfc01u, 0x7fffu, 0xffffu};
        for (std::size_t at = 0; at < bytes; at += sizeof(std::uint16_t)) {
            const auto value = patterns[(at / sizeof(std::uint16_t)) % patterns.size()];
            std::memcpy(upload.Bytes().data() + at, &value, sizeof(value));
        }

        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        struct Release {
            const Context& context;
            VkImage& image;
            VkDeviceMemory& memory;
            ~Release() {
                if (image) context.Function<PFN_vkDestroyImage>("vkDestroyImage")(context.device, image, nullptr);
                if (memory) MemoryAccounting::Free(context, memory);
            }
        } release{context, image, memory};

        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = format;
        info.extent = {width, height, 1u};
        info.mipLevels = 1u;
        info.arrayLayers = 1u;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        if (colorAttachment) info.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        Require(StorageImageFitsWithUsage(context, info), "fp16 storage transfer probe image format is unsupported");
        Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &image), "vkCreateImage fp16 storage transfer probe");
        VkMemoryRequirements requirements{};
        context.Function<PFN_vkGetImageMemoryRequirements>("vkGetImageMemoryRequirements")(context.device, image, &requirements);
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = context.MemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        Check(MemoryAccounting::Allocate(context, allocation, "fp16 storage transfer probe", &memory), "vkAllocateMemory fp16 storage transfer probe");
        Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, image, memory, 0), "vkBindImageMemory fp16 storage transfer probe");

        CommandBatch batch(context);
        const auto commands = batch.Handle();
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u, 0u, 1u};
        VkImageMemoryBarrier toDestination{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        toDestination.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toDestination.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        toDestination.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toDestination.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toDestination.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toDestination.image = image;
        toDestination.subresourceRange = range;
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toDestination);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 0u, 1u};
        region.imageExtent = {width, height, 1u};
        context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, upload.Handle(), image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1u, &region);
        VkImageMemoryBarrier toSource = toDestination;
        toSource.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toSource.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        toSource.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toSource.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toSource);
        context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.Handle(), 1u, &region);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();

        const bool keeps = std::memcmp(upload.Bytes().data(), readback.Bytes().data(), bytes) == 0;
        known.emplace(key, keeps);
        return keeps;
    } catch (const std::exception& error) {
        APS5_LOG_OUT("FP16 storage transfer probe failed for format=%d attachment=%d: %s; using UINT backing", static_cast<int>(format), colorAttachment ? 1 : 0, error.what());
        known.emplace(key, false);
        return false;
    }
}

VkFormat StorageImageFormatFor(const Context& context, VkFormat storageFormat, bool colorAttachment) {
    if (std::getenv("APS5_NO_FP16_UINT_STORAGE_BACKING") != nullptr || Float16TransfersKeepBits(context, storageFormat, colorAttachment)) return storageFormat;
    const auto uintFormat = UintStorageViewFormat(storageFormat);
    Require(uintFormat != VK_FORMAT_UNDEFINED, "an fp16 storage transfer probe failed without a compatible UINT backing format");
    return uintFormat;
}

std::uint16_t Float16Bits(float value) {
    const auto bits = std::bit_cast<std::uint32_t>(value);
    const std::uint32_t sign = (bits >> 16u) & 0x8000u;
    const std::uint32_t exponent = (bits >> 23u) & 0xffu;
    std::uint32_t mantissa = bits & 0x7fffffu;
    if (exponent == 0xffu) {
        if (mantissa == 0u) return static_cast<std::uint16_t>(sign | 0x7c00u);
        auto payload = mantissa >> 13u;
        if (payload == 0u) payload = 1u;
        return static_cast<std::uint16_t>(sign | 0x7c00u | payload);
    }
    const auto halfExponent = static_cast<std::int32_t>(exponent) - 127 + 15;
    if (halfExponent >= 31) return static_cast<std::uint16_t>(sign | 0x7c00u);
    if (halfExponent <= 0) {
        if (halfExponent < -10) return static_cast<std::uint16_t>(sign);
        mantissa |= 0x800000u;
        const auto shift = static_cast<std::uint32_t>(14 - halfExponent);
        auto halfMantissa = mantissa >> shift;
        const auto remainder = mantissa & ((1u << shift) - 1u);
        const auto halfway = 1u << (shift - 1u);
        if (remainder > halfway || (remainder == halfway && (halfMantissa & 1u) != 0u)) ++halfMantissa;
        return static_cast<std::uint16_t>(sign | halfMantissa);
    }
    auto half = sign | (static_cast<std::uint32_t>(halfExponent) << 10u) | (mantissa >> 13u);
    const auto remainder = mantissa & 0x1fffu;
    if (remainder > 0x1000u || (remainder == 0x1000u && (half & 1u) != 0u)) ++half;
    return static_cast<std::uint16_t>(half);
}

VkFormat StorageFormatFor(const Context& context, VkFormat format) {
    const auto storage = StorageFormatOrUndefined(context, format);
    if (storage == VK_FORMAT_UNDEFINED) Require(false, "guest storage texture format " + std::to_string(format) + " cannot be used as a storage image");
    return storage;
}

VkImageCreateFlags StorageImageFlags(const GuestTextureResource& descriptor) {
    return (descriptor.dimension == TextureDimension::kCube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0u) | (descriptor.dimension == TextureDimension::k3D ? VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT : 0u) | VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
}

bool QueryColorAttachmentSupport(const Context& context, VkFormat format) {
    VkFormatProperties properties{};
    context.formatProperties(context.physical, format, &properties);
    return (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) != 0;
}

VkImageUsageFlags StorageImageUsage(const Context& context, VkFormat format, TextureDimension dimension) {
    VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (!context.imageViewFormatReinterpretation && PackedStorageViewFormat(format) != VK_FORMAT_UNDEFINED) usage &= ~VK_IMAGE_USAGE_STORAGE_BIT;
    if (dimension == TextureDimension::k2D || dimension == TextureDimension::k3D || dimension == TextureDimension::k2DArray) {
        const bool attachable = context.storageImageFormats != nullptr ? context.storageImageFormats->ColorAttachment(context, format) : QueryColorAttachmentSupport(context, format);
        if (attachable) usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    }
    return usage;
}

bool StorageImageFitsWithUsage(const Context& context, VkFormat format, const GuestTextureResource& descriptor, VkImageUsageFlags usage) {
    if (context.imageFormatProperties2 == nullptr && context.imageFormatProperties == nullptr) return false;
    const auto geometry = DescribeSurface(descriptor);
    VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    image.flags = StorageImageFlags(descriptor);
    image.imageType = ImageTypeFor(descriptor.dimension);
    image.format = format;
    image.extent = {descriptor.width, descriptor.height, geometry.imageDepth};
    image.mipLevels = descriptor.mipCount;
    image.arrayLayers = geometry.imageLayers;
    image.samples = VK_SAMPLE_COUNT_1_BIT;
    image.tiling = VK_IMAGE_TILING_OPTIMAL;
    image.usage = usage;
    return StorageImageFitsWithUsage(context, image);
}

}

bool StorageImageFormatCache::ColorAttachment(const Context& context, VkFormat format) {
    const auto key = std::tuple{reinterpret_cast<std::uintptr_t>(context.physical), reinterpret_cast<std::uintptr_t>(context.formatProperties), format};
    std::lock_guard lock(mutex);
    if (const auto found = colorAttachments.find(key); found != colorAttachments.end()) return found->second;
    const bool attachable = QueryColorAttachmentSupport(context, format);
    colorAttachments.emplace(key, attachable);
    return attachable;
}

std::optional<VkImageFormatProperties> StorageImageFormatCache::Properties(const Context& context, const VkImageCreateInfo& image) {
    const auto* chain = static_cast<const VkBaseInStructure*>(image.pNext);
    if (chain != nullptr && (chain->sType != VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO || chain->pNext != nullptr)) {
        return QueryStorageImageFormat(context, image);
    }
    const auto query = context.imageFormatProperties2 != nullptr ? reinterpret_cast<std::uintptr_t>(context.imageFormatProperties2) : reinterpret_cast<std::uintptr_t>(context.imageFormatProperties);
    Key key{reinterpret_cast<std::uintptr_t>(context.physical), query, image.format, image.imageType, image.tiling, image.usage, image.flags, {}};
    if (const auto* list = static_cast<const VkImageFormatListCreateInfo*>(image.pNext); list != nullptr && list->viewFormatCount != 0) {
        key.viewFormats.assign(list->pViewFormats, list->pViewFormats + list->viewFormatCount);
    }
    std::lock_guard lock(mutex);
    if (const auto found = formats.find(key); found != formats.end()) return found->second;
    const auto properties = QueryStorageImageFormat(context, image);
    formats.emplace(std::move(key), properties);
    return properties;
}

bool StorageFormatAvailable(const Context& context, std::uint32_t guestFormat) {
    try {
        return StorageFormatOrUndefined(context, ResolveTextureFormat(guestFormat)) != VK_FORMAT_UNDEFINED;
    } catch (const std::exception&) {
        // An unknown guest format: the sampled texture path reports it when it gets there.
        return false;
    }
}

std::array<std::uint64_t, 2> StorageReadFormats(PFN_vkGetPhysicalDeviceFormatProperties2 formatProperties, VkPhysicalDevice physical) {
    std::array<std::uint64_t, 2> formats{};
    for (std::uint32_t guest = 1u; guest < 128u; ++guest) {
        const auto format = ProbeTextureFormat(guest);
        if (format == VK_FORMAT_UNDEFINED || PackedStorageViewFormat(format) != VK_FORMAT_UNDEFINED) continue;
        VkFormatProperties3 features{VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3};
        VkFormatProperties2 properties{VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2, &features};
        formatProperties(physical, format, &properties);
        if ((features.optimalTilingFeatures & VK_FORMAT_FEATURE_2_STORAGE_READ_WITHOUT_FORMAT_BIT) != 0u) formats[guest / 64u] |= 1ull << (guest % 64u);
    }
    return formats;
}

bool StorageSegmentsServe(const Context& context, const GuestTextureResource& descriptor, std::uint64_t guestBytes) {
    static const bool disabled = std::getenv("APS5_NO_IMPORT_SEGMENT_VIEWS") != nullptr;
    if (disabled || descriptor.tileMode == TextureTileMode::kLinear || guestBytes == 0 || !HostImportSegmentsCover(context, descriptor.baseAddress, static_cast<std::size_t>(guestBytes))) return false;
    try {
        const auto geometry = DescribeSurface(descriptor);
        return geometry.guestBytes == guestBytes;
    } catch (const std::exception&) {
        return false;
    }
}

bool StorageSegmentsServe(const Context& context, const StorageTexture& image) {
    static const bool disabled = std::getenv("APS5_NO_IMPORT_SEGMENT_VIEWS") != nullptr;
    return !disabled && image.Descriptor().tileMode != TextureTileMode::kLinear && HostImportSegmentsCover(context, image.Descriptor().baseAddress, static_cast<std::size_t>(image.GuestBytes()));
}

VkFormat HostStorageFormat(const Context& context, VkFormat format) {
    return StorageFormatOrUndefined(context, format);
}

bool IntegerFormat(VkFormat format) {
    switch (format) {
        case VK_FORMAT_R8_UINT: case VK_FORMAT_R8_SINT: case VK_FORMAT_R8G8_UINT: case VK_FORMAT_R8G8_SINT:
        case VK_FORMAT_R8G8B8A8_UINT: case VK_FORMAT_R8G8B8A8_SINT: case VK_FORMAT_B8G8R8A8_UINT: case VK_FORMAT_B8G8R8A8_SINT:
        case VK_FORMAT_A8B8G8R8_UINT_PACK32: case VK_FORMAT_A8B8G8R8_SINT_PACK32: case VK_FORMAT_A2R10G10B10_UINT_PACK32: case VK_FORMAT_A2B10G10R10_UINT_PACK32: case VK_FORMAT_A2B10G10R10_SINT_PACK32:
        case VK_FORMAT_R16_UINT: case VK_FORMAT_R16_SINT: case VK_FORMAT_R16G16_UINT: case VK_FORMAT_R16G16_SINT:
        case VK_FORMAT_R16G16B16A16_UINT: case VK_FORMAT_R16G16B16A16_SINT: case VK_FORMAT_R32_UINT: case VK_FORMAT_R32_SINT:
        case VK_FORMAT_R32G32_UINT: case VK_FORMAT_R32G32_SINT: case VK_FORMAT_R32G32B32_UINT: case VK_FORMAT_R32G32B32_SINT:
        case VK_FORMAT_R32G32B32A32_UINT: case VK_FORMAT_R32G32B32A32_SINT: case VK_FORMAT_R64_UINT: case VK_FORMAT_R64_SINT:
            return true;
        default: return false;
    }
}

bool ClearColorFor(VkFormat format, std::uint32_t guestFormat, bool alphaOnMsb, DccKeys keys, VkClearColorValue& clear) {
    RequireConvertedDccClearEncodable(guestFormat, keys);
    if (IntegerFormat(format)) {
        if (keys != DccKeys::Clear0000) return false;
        clear.uint32[0] = clear.uint32[1] = clear.uint32[2] = clear.uint32[3] = 0u;
        return true;
    }
    const auto dccFormat = DccClearTextureFormat(guestFormat);
    const bool oneChannel = (dccFormat >= VK_FORMAT_R8_UNORM && dccFormat <= VK_FORMAT_R8_SRGB) || (dccFormat >= VK_FORMAT_R16_UNORM && dccFormat <= VK_FORMAT_R16_SFLOAT) || (dccFormat >= VK_FORMAT_R32_UINT && dccFormat <= VK_FORMAT_R32_SFLOAT) || (dccFormat >= VK_FORMAT_R64_UINT && dccFormat <= VK_FORMAT_R64_SFLOAT);
    if (!oneChannel && (keys == DccKeys::Clear0001 || keys == DccKeys::Clear1110)) {
        std::array<std::uint32_t, 4> pattern{};
        return FillDccClear(dccFormat, keys, alphaOnMsb, std::as_writable_bytes(std::span(pattern))) && ClearColorForTexel(format, BytesPerElement(guestFormat), pattern, clear);
    }
    switch (keys) {
        case DccKeys::Clear0000: clear.float32[0] = clear.float32[1] = clear.float32[2] = clear.float32[3] = 0.0f; return true;
        case DccKeys::Clear0001: clear.float32[0] = clear.float32[1] = clear.float32[2] = 0.0f; clear.float32[3] = 1.0f; return true;
        case DccKeys::Clear1110: clear.float32[0] = clear.float32[1] = clear.float32[2] = 1.0f; clear.float32[3] = 0.0f; return true;
        case DccKeys::Clear1111: clear.float32[0] = clear.float32[1] = clear.float32[2] = clear.float32[3] = 1.0f; return true;
        default: return false;
    }
}

VkFormat StorageFormatForGuest(const Context& context, std::uint32_t guestFormat) {
    return StorageFormatFor(context, ResolveTextureFormat(guestFormat));
}

bool StorageClearAvailable(const Context& context, std::uint32_t guestFormat, bool alphaOnMsb, DccKeys keys) {
    VkClearColorValue clear{};
    return IsDccClear(keys) && StorageFormatAvailable(context, guestFormat) && ClearColorFor(StorageFormatForGuest(context, guestFormat), guestFormat, alphaOnMsb, keys, clear);
}

VkFormat SrgbTwinFormat(const Context& context, VkFormat format, bool unormView) {
    const auto decoded = [&](ShaderRecompiler::IrBufferFormat srgb) { return (context.srgbDecodeFormats & ShaderRecompiler::SrgbDecodeBit(srgb)) != 0u; };
    switch (format) {
        case VK_FORMAT_R8_SRGB: return unormView ? VK_FORMAT_R8_UNORM : VK_FORMAT_UNDEFINED;
        case VK_FORMAT_R8G8_SRGB: return unormView ? VK_FORMAT_R8G8_UNORM : VK_FORMAT_UNDEFINED;
        case VK_FORMAT_R8G8B8A8_SRGB: return unormView ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_UNDEFINED;
        case VK_FORMAT_B8G8R8A8_SRGB: return unormView ? VK_FORMAT_B8G8R8A8_UNORM : VK_FORMAT_UNDEFINED;
        case VK_FORMAT_A8B8G8R8_SRGB_PACK32: return unormView ? VK_FORMAT_A8B8G8R8_UNORM_PACK32 : VK_FORMAT_UNDEFINED;
        case VK_FORMAT_BC1_RGB_SRGB_BLOCK: return unormView ? VK_FORMAT_BC1_RGB_UNORM_BLOCK : VK_FORMAT_UNDEFINED;
        case VK_FORMAT_BC1_RGBA_SRGB_BLOCK: return unormView ? VK_FORMAT_BC1_RGBA_UNORM_BLOCK : VK_FORMAT_UNDEFINED;
        case VK_FORMAT_BC2_SRGB_BLOCK: return unormView ? VK_FORMAT_BC2_UNORM_BLOCK : VK_FORMAT_UNDEFINED;
        case VK_FORMAT_BC3_SRGB_BLOCK: return unormView ? VK_FORMAT_BC3_UNORM_BLOCK : VK_FORMAT_UNDEFINED;
        case VK_FORMAT_BC7_SRGB_BLOCK: return unormView ? VK_FORMAT_BC7_UNORM_BLOCK : VK_FORMAT_UNDEFINED;
        case VK_FORMAT_R8_UNORM: return decoded(ShaderRecompiler::IrBufferFormat::Format8Srgb) ? VK_FORMAT_UNDEFINED : VK_FORMAT_R8_SRGB;
        case VK_FORMAT_R8G8_UNORM: return decoded(ShaderRecompiler::IrBufferFormat::Format8_8Srgb) ? VK_FORMAT_UNDEFINED : VK_FORMAT_R8G8_SRGB;
        case VK_FORMAT_R8_SNORM: return decoded(ShaderRecompiler::IrBufferFormat::Format8Srgb) ? VK_FORMAT_UNDEFINED : VK_FORMAT_R8_SRGB;
        case VK_FORMAT_R8G8_SNORM: return decoded(ShaderRecompiler::IrBufferFormat::Format8_8Srgb) ? VK_FORMAT_UNDEFINED : VK_FORMAT_R8G8_SRGB;
        case VK_FORMAT_R8G8B8A8_UNORM:
        case VK_FORMAT_R8G8B8A8_SNORM: return VK_FORMAT_R8G8B8A8_SRGB;
        case VK_FORMAT_B8G8R8A8_UNORM: return VK_FORMAT_B8G8R8A8_SRGB;
        case VK_FORMAT_A8B8G8R8_UNORM_PACK32: return VK_FORMAT_A8B8G8R8_SRGB_PACK32;
        case VK_FORMAT_BC1_RGB_UNORM_BLOCK: return VK_FORMAT_BC1_RGB_SRGB_BLOCK;
        case VK_FORMAT_BC1_RGBA_UNORM_BLOCK: return VK_FORMAT_BC1_RGBA_SRGB_BLOCK;
        case VK_FORMAT_BC2_UNORM_BLOCK: return VK_FORMAT_BC2_SRGB_BLOCK;
        case VK_FORMAT_BC3_UNORM_BLOCK: return VK_FORMAT_BC3_SRGB_BLOCK;
        case VK_FORMAT_BC7_UNORM_BLOCK: return VK_FORMAT_BC7_SRGB_BLOCK;
        default: return VK_FORMAT_UNDEFINED;
    }
}

VkFormat AttachmentProxyFormat(const Context& context, VkFormat format) {
    if (format != VK_FORMAT_R8_SRGB) return VK_FORMAT_UNDEFINED;
    struct Table {
        AgcDriver::Mutex mutex;
        std::unordered_map<VkPhysicalDevice, VkFormat> formats;
    };
    static Table table;
    {
        std::lock_guard lock(table.mutex);
        if (const auto found = table.formats.find(context.physical); found != table.formats.end()) return found->second;
    }
    const char* forced = std::getenv("APS5_SRGB_ATTACHMENT_PROXY");
    VkFormatProperties properties{};
    context.formatProperties(context.physical, format, &properties);
    constexpr VkFormatFeatureFlags attachment = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT;
    const bool proxied = (forced != nullptr && std::strcmp(forced, "1") == 0) || (properties.optimalTilingFeatures & attachment) != attachment;
    const auto proxy = proxied ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_UNDEFINED;
    std::lock_guard lock(table.mutex);
    table.formats.emplace(context.physical, proxy);
    return proxy;
}

static std::atomic<bool>& storageTexturesCreated() {
    static std::atomic<bool> created{false};
    return created;
}

std::shared_ptr<StorageTexture> StorageTexture::Create(const Context& context, TextureDetiler& detiler, const GuestTextureResource& descriptor, std::uint32_t mipLevel) {
    return CreateWithStorageFormat(context, detiler, descriptor, mipLevel, VK_FORMAT_UNDEFINED);
}

std::shared_ptr<StorageTexture> StorageTexture::CreateRaw16Depth(const Context& context, TextureDetiler& detiler, const GuestTextureResource& descriptor, std::uint32_t mipLevel) {
    const auto typed = ResolveTextureFormat(descriptor.format);
    Require(typed == VK_FORMAT_R16_SNORM || typed == VK_FORMAT_R16_SINT || typed == VK_FORMAT_R16_SFLOAT, "raw depth alias storage needs a signed or float R16 format");
    const bool typedStorage = typed != VK_FORMAT_R16_SINT && StorageFormatOrUndefined(context, typed) == typed;
    const auto backing = typedStorage ? typed : VK_FORMAT_R16_UINT;
    Require(StorageFormatOrUndefined(context, VK_FORMAT_R16_UINT) == VK_FORMAT_R16_UINT, "raw depth storage needs R16_UINT storage support");
    return CreateWithStorageFormat(context, detiler, descriptor, mipLevel, backing, typedStorage ? typed : VK_FORMAT_UNDEFINED, VK_FORMAT_R16_UINT);
}

std::shared_ptr<StorageTexture> StorageTexture::CreateWithStorageFormat(const Context& context, TextureDetiler& detiler, const GuestTextureResource& descriptor, std::uint32_t mipLevel, VkFormat storageFormat, VkFormat guestTypedViewFormat, VkFormat rawUINTViewFormat) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    PhaseTimer timer;
    InstallUnwatchHook();
    static const bool created = [] {
        storageTexturesCreated().store(true, std::memory_order_release);
        UpdateResidentImageUnmapObserver_nid_no_patch();
        return true;
    }();
    static_cast<void>(created);
    const MapImportGate::PublishHold publication(descriptor.baseAddress, DescribeSurface(descriptor).guestBytes);
    auto texture = std::shared_ptr<StorageTexture>(new StorageTexture(context, detiler, descriptor, mipLevel, storageFormat, guestTypedViewFormat, rawUINTViewFormat));
    uploadReason = "first";
    texture->upload();
    texture->defaultMip = mipLevel;
    texture->view = texture->createView(mipLevel, false, texture->storageFormat);
    if (const auto hook = publishHookForTest.load(std::memory_order_acquire)) hook();
    {
        auto& live = Live();
        std::lock_guard lock(live.mutex);
        live.textures.push_back(texture.get());
        live.budgetBytes.fetch_add(texture->BudgetBytes(), std::memory_order_relaxed);
        countLiveHeapBytes(live, texture->Device(), texture->MemoryHeap(), texture->BudgetBytes(), true);
    }
    if (profile) {
        auto& totals = Profile();
        totals.storageCreate += timer.lap();
        totals.storageBytes += texture->guestBytes;
        if (++totals.storageCount % 50 == 0) AgcDriver::ProfilePrint_nid_no_patch("[texture] %llu storage images (%.0f MiB): create %.0f ms, write-back %.0f ms (alloc %.0f, host copy %.0f, gpu %.0f, store %.0f), %llu reused, %llu direct uploads, %llu direct write-backs, clears %llu recorded / %llu waited\n", static_cast<unsigned long long>(totals.storageCount), totals.storageBytes / 1048576.0, totals.storageCreate, totals.storageWriteBack, totals.storageAlloc, totals.storageHostCopy, totals.storageGpu, totals.storageStore, static_cast<unsigned long long>(totals.storageReused), static_cast<unsigned long long>(totals.storageDirectUploads), static_cast<unsigned long long>(totals.storageDirectWriteBacks), static_cast<unsigned long long>(totals.storageRecordedClears), static_cast<unsigned long long>(totals.storageWaitedClears));
    }
    return texture;
}

StorageTexture::StorageTexture(const Context& context, TextureDetiler& detiler, const GuestTextureResource& descriptor, std::uint32_t mipLevel, VkFormat rawStorageFormat, VkFormat typedViewFormat, VkFormat rawViewFormat) : context(context), detiler(detiler), descriptor(descriptor) {
    try {
        Require(!IsBlockCompressed(descriptor.format), "block-compressed textures cannot be storage images");
        Require(mipLevel < descriptor.mipCount, "storage texture mip level is outside the texture");
        Require(rawStorageFormat == VK_FORMAT_UNDEFINED || rawStorageFormat == VK_FORMAT_R16_SNORM || rawStorageFormat == VK_FORMAT_R16_SINT || rawStorageFormat == VK_FORMAT_R16_SFLOAT || rawStorageFormat == VK_FORMAT_R16_UINT, "a scoped storage format is not an R16 depth backing");
        Require(rawViewFormat == VK_FORMAT_UNDEFINED || rawViewFormat == VK_FORMAT_R16_UINT, "a raw depth view is not R16_UINT");
        const auto vkFormat = rawStorageFormat == VK_FORMAT_UNDEFINED ? StorageFormatFor(context, ResolveTextureFormat(descriptor.format)) : rawStorageFormat;
        storageFormat = vkFormat;
        rawUINTViewFormat = rawViewFormat;
        guestTypedStorageViewFormat = rawViewFormat != VK_FORMAT_UNDEFINED || typedViewFormat != VK_FORMAT_UNDEFINED ? typedViewFormat : storageFormat;
        const auto usage = StorageImageUsage(context, vkFormat, descriptor.dimension);
        attachable = (usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) != 0;
        imageFormat = descriptor.format == static_cast<std::uint32_t>(ShaderRecompiler::IrBufferFormat::Format11_11_10Float) && storageFormat == VK_FORMAT_R32_UINT ? VK_FORMAT_R8G8B8A8_UINT : StorageImageFormatFor(context, storageFormat, attachable);
#ifdef APS5_DEBUG_LOG
        AGC_LOG_DEFERRED(stdout, "StorageTexture address=0x%llx %ux%u mips=%u mip=%u layers=%u base=%u dim=%d tile=%d format=%u vk=%d", static_cast<unsigned long long>(descriptor.baseAddress), descriptor.width, descriptor.height, descriptor.mipCount, mipLevel,
                     descriptor.depthOrLastArray, descriptor.baseArray, static_cast<int>(descriptor.dimension), static_cast<int>(descriptor.tileMode), descriptor.format, static_cast<int>(vkFormat));
#endif
        geometry = DescribeSurface(descriptor);
        mips = geometry.mips;
        arrayLayers = geometry.layers;
        const auto elementBytes = BytesPerElement(descriptor.format);
        guestBytes = geometry.guestBytes;
        // Storage images in heaps the guest commits on demand only read and store committed pages.
        Require(!GuestMemory::CommittedRanges(descriptor.baseAddress, static_cast<std::size_t>(guestBytes), true).empty() || GuestMemory::CommittedRanges(descriptor.baseAddress, static_cast<std::size_t>(guestBytes), false).empty(), "storage texture has no writable guest pages");
        // Write stamps are per 64 KiB block, so only 64 KiB-aligned layer slices can be told apart.
        const bool layered = geometry.layers >= 2 && !geometry.thick && !geometry.levelMajor && geometry.imageDepth == 1 && geometry.layers == geometry.imageLayers && geometry.layerBytes * geometry.layers == guestBytes && geometry.layerBytes % 65536 == 0 && descriptor.baseAddress % 65536 == 0;
        // Tile blocks divide the stamp blocks, so at an aligned base every unit is whole tile blocks
        // of its (layer, mip) slices (sliceWindows).
        blockUnits = StorageBlockUnits(descriptor, geometry);
        trackedLayers = blockUnits ? static_cast<std::uint32_t>((guestBytes + 65535) / 65536) : layered && LayerTrackingEnabled() ? geometry.layers : 1u;
        trackedLayerBytes = blockUnits ? 65536 : guestBytes / trackedLayers;
        layerGeneration.assign(trackedLayers, 0);
        layerPendingSince.assign(trackedLayers, 0);
        unwatchHash.assign(trackedLayers, {});
        pendingMiss.assign(trackedLayers, BaselineMiss::None);
        layerRecorded.assign(trackedLayers, 0);
        layerCovers.assign(trackedLayers, 0);
        layerBeneath.assign(trackedLayers, false);
        layerWritePosition.assign(trackedLayers, 0);
        layerPending.assign(trackedLayers, false);
        layerStored.assign(trackedLayers, false);
        if (trackedLayers == 1 && !blockUnits && descriptor.dccAddress == 0 && guestBytes != 0) blocksResolved.assign(static_cast<std::size_t>((descriptor.baseAddress + guestBytes - 1) / 65536 - descriptor.baseAddress / 65536 + 1), false);
        layerOriginal.assign(trackedLayers, true);
        layerUnmapped.assign(trackedLayers, false);
        discardingUnits.assign(trackedLayers, false);
        discardedRanges.clear();
        savedTicket.assign(trackedLayers, 0);
        baselineDue.assign(trackedLayers, false);
        rebaseTicket.assign(trackedLayers, 0);
        sliceLinearBytes = geometry.sliceLinearBytes;

        VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        // Sampled views of other same-size formats (sRGB, reinterpretations) read the image directly.
        imageInfo.flags = StorageImageFlags(descriptor);
        imageInfo.imageType = ImageTypeFor(descriptor.dimension);
        imageInfo.format = imageFormat;
        imageInfo.extent = {descriptor.width, descriptor.height, geometry.imageDepth};
        imageInfo.mipLevels = descriptor.mipCount;
        Require(geometry.imageLayers <= context.limits.maxImageArrayLayers, "a texture array with more layers than maxImageArrayLayers is not implemented");
        imageInfo.arrayLayers = geometry.imageLayers;
        imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.usage = usage;
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        std::array<VkFormat, 3> storageViewFormats{};
        std::uint32_t storageViewFormatCount = 0;
        const auto addStorageViewFormat = [&](VkFormat format) {
            if (format == VK_FORMAT_UNDEFINED) return;
            for (std::uint32_t index = 0; index < storageViewFormatCount; ++index) {
                if (storageViewFormats[index] == format) return;
            }
            Require(storageViewFormatCount < storageViewFormats.size(), "too many storage image view formats");
            storageViewFormats[storageViewFormatCount++] = format;
        };
        addStorageViewFormat(imageFormat);
        addStorageViewFormat(storageFormat);
        addStorageViewFormat(guestTypedStorageViewFormat);
        addStorageViewFormat(rawUINTViewFormat);
        VkImageFormatListCreateInfo formatList{VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO};
        const auto restrictViews = [&] {
            allowedViewFormats = storageViewFormats;
            allowedViewFormatCount = storageViewFormatCount;
            formatList.viewFormatCount = allowedViewFormatCount;
            formatList.pViewFormats = allowedViewFormats.data();
            imageInfo.pNext = &formatList;
        };
        if (rawUINTViewFormat != VK_FORMAT_UNDEFINED && storageViewFormatCount > 1 && context.imageFormatList) restrictViews();
        if (!StorageImageFitsWithUsage(context, imageInfo)) {
            if (rawUINTViewFormat != VK_FORMAT_UNDEFINED) {
                const bool hadTypedView = guestTypedStorageViewFormat != VK_FORMAT_UNDEFINED;
                imageFormat = imageInfo.format = rawUINTViewFormat;
                if (!hadTypedView || !StorageImageFitsWithUsage(context, imageInfo)) {
                    storageFormat = imageFormat;
                    guestTypedStorageViewFormat = VK_FORMAT_UNDEFINED;
                    imageInfo.usage = StorageImageUsage(context, imageFormat, descriptor.dimension);
                    attachable = (imageInfo.usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) != 0;
                    allowedViewFormatCount = 0;
                    imageInfo.pNext = nullptr;
                    if (!hadTypedView || !StorageImageFitsWithUsage(context, imageInfo)) {
                        const auto typed = ResolveTextureFormat(descriptor.format);
                        const auto reason = "raw depth typed format " + std::to_string(typed) + " with usage " + std::to_string(StorageImageUsage(context, typed, descriptor.dimension)) +
                            " and backing format " + std::to_string(imageFormat) + " with usage " + std::to_string(imageInfo.usage);
                        NotImplemented_nid_no_patch(reason.c_str());
                    }
                }
            } else {
                const auto reportUnsupported = [&] {
                    const auto reason = "storage image format " + std::to_string(storageFormat) + " with usage " + std::to_string(imageInfo.usage);
                    NotImplemented_nid_no_patch(reason.c_str());
                };
                const auto packedView = PackedStorageViewFormat(storageFormat);
                if (packedView == VK_FORMAT_UNDEFINED || !context.imageViewFormatReinterpretation) reportUnsupported();
                imageInfo.format = packedView;
                if (context.imageFormatList) {
                    addStorageViewFormat(packedView);
                    restrictViews();
                }
                if (!StorageImageFitsWithUsage(context, imageInfo)) reportUnsupported();
                imageFormat = packedView;
            }
        }
        if (rawUINTViewFormat != VK_FORMAT_UNDEFINED && imageFormat != rawUINTViewFormat) {
            Require(StorageImageFitsWithUsage(context, rawUINTViewFormat, descriptor, VK_IMAGE_USAGE_STORAGE_BIT), "raw depth storage has no usable R16_UINT view");
        }
        Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &imageInfo, nullptr, &image), "vkCreateImage storage");
        imageAllocation = AllocateImageMemory(context, image, imageInfo, "vkAllocateMemory storage texture", true, true);
        memoryBytes = imageAllocation.Size();
        this->context.bufferPool = context.bufferPool;
        Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, image, imageAllocation.Memory(), imageAllocation.Offset()), "vkBindImageMemory storage");
    } catch (...) {
        release();
        throw;
    }
}

bool StorageTexture::AllowsViewFormat(VkFormat format) const {
    if (!context.imageViewFormatReinterpretation && !SameViewComponentLayout(imageFormat, format)) return false;
    if (allowedViewFormatCount == 0) return true;
    for (std::uint32_t index = 0; index < allowedViewFormatCount; ++index) {
        if (allowedViewFormats[index] == format) return true;
    }
    return false;
}

bool StorageTexture::AllowsSampledFormat(std::uint32_t guestFormat) const {
    if (allowedViewFormatCount == 0 && context.imageViewFormatReinterpretation) return true;
    try {
        const auto vkFormat = SampledTextureFormat(context, guestFormat);
        if (!AllowsViewFormat(vkFormat)) return false;
        const auto srgb = SrgbTwinFormat(context, vkFormat);
        return srgb == VK_FORMAT_UNDEFINED || AllowsViewFormat(srgb);
    } catch (const std::exception&) {
        return false;
    }
}

namespace {

void Grow(std::vector<StorageTexture*>& list, std::size_t entries) {
    if (list.capacity() < entries) list.reserve(std::max(entries, 2 * list.capacity()));
}

class PendingList {
public:
    using iterator = std::vector<StorageTexture*>::iterator;
    using Ranges = std::vector<std::pair<std::uint64_t, std::uint64_t>>;
    explicit PendingList(const std::vector<StorageTexture*>& flushing) : flushing(flushing) {}
    iterator begin() { return textures.begin(); }
    iterator end() { return textures.end(); }
    void push_back(StorageTexture* texture) {
        textures.push_back(texture);
        changed();
    }
    std::size_t size() const { return textures.size(); }
    void Reserve(std::size_t entries) { Grow(textures, entries); }
    iterator erase(iterator it) {
        const auto next = textures.erase(it);
        changed();
        return next;
    }
    void remove(const StorageTexture* texture) {
        if (std::erase(textures, texture) != 0) changed();
    }
    void FlushingChanged() { changed(); }
    bool MayOverlap(std::uint64_t address, std::size_t bytes) {
        if (indexed != version) rebuild();
        return (!textures.empty() || !flushing.empty()) && Overlaps(ranges, address, bytes);
    }
    std::uint64_t Version() const { return version; }
    bool SurelyClear(std::uint64_t address, std::size_t bytes) const {
        const auto current = published.load(std::memory_order_acquire);
        return current != nullptr && current->version == changes.load(std::memory_order_acquire) && !Overlaps(current->ranges, address, bytes);
    }
    bool ClearOnThread(std::uint64_t address, std::size_t bytes) const {
        struct CopyTag {};
        auto& copy = ThreadScratch<std::shared_ptr<const Snapshot>, CopyTag>();
        const auto version = changes.load(std::memory_order_acquire);
        if (copy == nullptr || copy->version != version) {
            auto current = published.load(std::memory_order_acquire);
            if (current == nullptr || current->version != version) return false;
            copy = std::move(current);
        }
        return !Overlaps(copy->ranges, address, bytes);
    }

private:
    struct Snapshot {
        std::uint64_t version = 0;
        Ranges ranges;
    };

    static bool Overlaps(const Ranges& ranges, std::uint64_t address, std::size_t bytes) {
        if (bytes == 0) return false;
        const auto end = bytes > std::numeric_limits<std::uint64_t>::max() - address ? std::numeric_limits<std::uint64_t>::max() : address + bytes;
        const auto it = std::upper_bound(ranges.begin(), ranges.end(), address, [](std::uint64_t value, const std::pair<std::uint64_t, std::uint64_t>& range) { return value < range.second; });
        return it != ranges.end() && it->first < end;
    }

    void changed() {
        ++version;
        changes.store(version, std::memory_order_release);
    }

    void rebuild() {
        ranges.clear();
        for (const auto* texture : textures) ranges.emplace_back(texture->Descriptor().baseAddress, texture->Descriptor().baseAddress + texture->GuestBytes());
        for (const auto* texture : flushing) ranges.emplace_back(texture->Descriptor().baseAddress, texture->Descriptor().baseAddress + texture->GuestBytes());
        std::sort(ranges.begin(), ranges.end());
        std::size_t merged = 0;
        for (const auto& range : ranges) {
            if (merged != 0 && range.first <= ranges[merged - 1].second) ranges[merged - 1].second = std::max(ranges[merged - 1].second, range.second);
            else ranges[merged++] = range;
        }
        ranges.resize(merged);
        indexed = version;
        published.store(std::make_shared<const Snapshot>(Snapshot{version, ranges}), std::memory_order_release);
    }
    std::vector<StorageTexture*> textures;
    const std::vector<StorageTexture*>& flushing;
    Ranges ranges;
    std::uint64_t version = 0;
    std::uint64_t indexed = ~std::uint64_t{0};
    std::atomic<std::uint64_t> changes{0};
    AtomicSharedPtr<const Snapshot> published;
};

// Storage images whose results have not reached guest memory yet.
struct PendingWrites {
    MapImportGate::LeafMutex<SlimMutex> mutex;
    // Images taken out of `textures` by a FlushPending still storing them (see adjacentPendingUnchanged).
    std::vector<StorageTexture*> flushing;
    PendingList textures{flushing};
    std::atomic<std::size_t> flushingCount{0};
    std::uint64_t flushingChanges = 0;
    std::size_t heldSlots = 0;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> labelSpans;
    std::vector<std::uint64_t> labelReach;
    std::uint64_t labelVersion = ~std::uint64_t{0};
    std::uint64_t labelFlushing = ~std::uint64_t{0};
    bool labelSettled = false;
    struct Drawn {
        StorageTexture* texture;
        std::uint64_t bytes;
        std::chrono::steady_clock::time_point since;
    };
    std::vector<Drawn> drawn;
    std::atomic<std::size_t> drawnCount{0};
    std::size_t selectionExcluders = 0;
};

PendingWrites& Pending() {
    static PendingWrites pending;
    return pending;
}

void LeaveFlushing(PendingWrites& pending, const StorageTexture* texture) {
    if (const auto it = std::find(pending.flushing.begin(), pending.flushing.end(), texture); it != pending.flushing.end()) pending.flushing.erase(it);
}

void PublishFlushingChange(PendingWrites& pending) {
    pending.textures.FlushingChanged();
    ++pending.flushingChanges;
    pending.flushingCount.store(pending.flushing.size(), std::memory_order_release);
    StorageTexture::BumpPendingSerial();
}

DrawnPending drawnPending() {
    DrawnPending result;
    auto& pending = Pending();
    if (pending.drawnCount.load(std::memory_order_acquire) == 0) return result;
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard lock(pending.mutex);
    result.images = pending.drawn.size();
    for (const auto& entry : pending.drawn) {
        result.bytes += entry.bytes;
        result.oldestMs = std::max(result.oldestMs, std::chrono::duration<double, std::milli>(now - entry.since).count());
    }
    return result;
}

// See StorageTexture::PendingSerial: bumped after every mutation of the registry above.
std::atomic<std::uint64_t> pendingSerial{0};

// The texel layout a clear value is built from (FillClearColor): channels in memory order with
// their bit offset and width inside the element and the clear component they feed (R, G, B, A).
enum class ClearKind { Unorm, Snorm, Uint, Sint, Float, UFloat };

struct ClearChannel {
    std::uint32_t offset;
    std::uint32_t bits;
    std::uint32_t component;
};

struct ClearLayout {
    ClearKind kind;
    std::uint32_t channels;
    ClearChannel channel[4];
};

bool ClearLayoutFor(VkFormat format, ClearLayout& layout) {
    const auto uniform = [&](ClearKind kind, std::uint32_t count, std::uint32_t width, bool reversed = false) {
        layout.kind = kind;
        layout.channels = count;
        for (std::uint32_t i = 0; i < count; ++i) layout.channel[i] = {i * width, width, reversed && i < 3 ? 2u - i : i};
    };
    switch (format) {
        case VK_FORMAT_R8_UNORM: uniform(ClearKind::Unorm, 1, 8); return true;
        case VK_FORMAT_R8_SNORM: uniform(ClearKind::Snorm, 1, 8); return true;
        case VK_FORMAT_R8_UINT: uniform(ClearKind::Uint, 1, 8); return true;
        case VK_FORMAT_R8_SINT: uniform(ClearKind::Sint, 1, 8); return true;
        case VK_FORMAT_R8G8_UNORM: uniform(ClearKind::Unorm, 2, 8); return true;
        case VK_FORMAT_R8G8_SNORM: uniform(ClearKind::Snorm, 2, 8); return true;
        case VK_FORMAT_R8G8_UINT: uniform(ClearKind::Uint, 2, 8); return true;
        case VK_FORMAT_R8G8_SINT: uniform(ClearKind::Sint, 2, 8); return true;
        case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_A8B8G8R8_UNORM_PACK32: uniform(ClearKind::Unorm, 4, 8); return true;
        case VK_FORMAT_R8G8B8A8_SNORM: case VK_FORMAT_A8B8G8R8_SNORM_PACK32: uniform(ClearKind::Snorm, 4, 8); return true;
        case VK_FORMAT_R8G8B8A8_UINT: case VK_FORMAT_A8B8G8R8_UINT_PACK32: uniform(ClearKind::Uint, 4, 8); return true;
        case VK_FORMAT_R8G8B8A8_SINT: case VK_FORMAT_A8B8G8R8_SINT_PACK32: uniform(ClearKind::Sint, 4, 8); return true;
        case VK_FORMAT_B8G8R8A8_UNORM: uniform(ClearKind::Unorm, 4, 8, true); return true;
        case VK_FORMAT_B8G8R8A8_SNORM: uniform(ClearKind::Snorm, 4, 8, true); return true;
        case VK_FORMAT_B8G8R8A8_UINT: uniform(ClearKind::Uint, 4, 8, true); return true;
        case VK_FORMAT_B8G8R8A8_SINT: uniform(ClearKind::Sint, 4, 8, true); return true;
        case VK_FORMAT_R16_UNORM: uniform(ClearKind::Unorm, 1, 16); return true;
        case VK_FORMAT_R16_SNORM: uniform(ClearKind::Snorm, 1, 16); return true;
        case VK_FORMAT_R16_UINT: uniform(ClearKind::Uint, 1, 16); return true;
        case VK_FORMAT_R16_SINT: uniform(ClearKind::Sint, 1, 16); return true;
        case VK_FORMAT_R16_SFLOAT: uniform(ClearKind::Float, 1, 16); return true;
        case VK_FORMAT_R16G16_UNORM: uniform(ClearKind::Unorm, 2, 16); return true;
        case VK_FORMAT_R16G16_SNORM: uniform(ClearKind::Snorm, 2, 16); return true;
        case VK_FORMAT_R16G16_UINT: uniform(ClearKind::Uint, 2, 16); return true;
        case VK_FORMAT_R16G16_SINT: uniform(ClearKind::Sint, 2, 16); return true;
        case VK_FORMAT_R16G16_SFLOAT: uniform(ClearKind::Float, 2, 16); return true;
        case VK_FORMAT_R16G16B16A16_UNORM: uniform(ClearKind::Unorm, 4, 16); return true;
        case VK_FORMAT_R16G16B16A16_SNORM: uniform(ClearKind::Snorm, 4, 16); return true;
        case VK_FORMAT_R16G16B16A16_UINT: uniform(ClearKind::Uint, 4, 16); return true;
        case VK_FORMAT_R16G16B16A16_SINT: uniform(ClearKind::Sint, 4, 16); return true;
        case VK_FORMAT_R16G16B16A16_SFLOAT: uniform(ClearKind::Float, 4, 16); return true;
        case VK_FORMAT_R32_UINT: uniform(ClearKind::Uint, 1, 32); return true;
        case VK_FORMAT_R32_SINT: uniform(ClearKind::Sint, 1, 32); return true;
        case VK_FORMAT_R32_SFLOAT: uniform(ClearKind::Float, 1, 32); return true;
        case VK_FORMAT_R32G32_UINT: uniform(ClearKind::Uint, 2, 32); return true;
        case VK_FORMAT_R32G32_SINT: uniform(ClearKind::Sint, 2, 32); return true;
        case VK_FORMAT_R32G32_SFLOAT: uniform(ClearKind::Float, 2, 32); return true;
        case VK_FORMAT_R32G32B32A32_UINT: uniform(ClearKind::Uint, 4, 32); return true;
        case VK_FORMAT_R32G32B32A32_SINT: uniform(ClearKind::Sint, 4, 32); return true;
        case VK_FORMAT_R32G32B32A32_SFLOAT: uniform(ClearKind::Float, 4, 32); return true;
        case VK_FORMAT_R5G6B5_UNORM_PACK16: layout = {ClearKind::Unorm, 3, {{0, 5, 2}, {5, 6, 1}, {11, 5, 0}}}; return true;
        case VK_FORMAT_A1R5G5B5_UNORM_PACK16: layout = {ClearKind::Unorm, 4, {{0, 5, 2}, {5, 5, 1}, {10, 5, 0}, {15, 1, 3}}}; return true;
        case VK_FORMAT_R5G5B5A1_UNORM_PACK16: layout = {ClearKind::Unorm, 4, {{0, 1, 3}, {1, 5, 2}, {6, 5, 1}, {11, 5, 0}}}; return true;
        case VK_FORMAT_B4G4R4A4_UNORM_PACK16: layout = {ClearKind::Unorm, 4, {{0, 4, 3}, {4, 4, 0}, {8, 4, 1}, {12, 4, 2}}}; return true;
        case VK_FORMAT_A2B10G10R10_UNORM_PACK32: layout = {ClearKind::Unorm, 4, {{0, 10, 0}, {10, 10, 1}, {20, 10, 2}, {30, 2, 3}}}; return true;
        case VK_FORMAT_A2B10G10R10_UINT_PACK32: layout = {ClearKind::Uint, 4, {{0, 10, 0}, {10, 10, 1}, {20, 10, 2}, {30, 2, 3}}}; return true;
        case VK_FORMAT_A2R10G10B10_UNORM_PACK32: layout = {ClearKind::Unorm, 4, {{0, 10, 2}, {10, 10, 1}, {20, 10, 0}, {30, 2, 3}}}; return true;
        case VK_FORMAT_A2R10G10B10_UINT_PACK32: layout = {ClearKind::Uint, 4, {{0, 10, 2}, {10, 10, 1}, {20, 10, 0}, {30, 2, 3}}}; return true;
        case VK_FORMAT_B10G11R11_UFLOAT_PACK32: layout = {ClearKind::UFloat, 3, {{0, 11, 0}, {11, 11, 1}, {22, 10, 2}}}; return true;
        default: return false;
    }
}

// A float of `bits` (16: IEEE half; 11 and 10: the unsigned 5-bit-exponent floats of
// B10G11R11) as a float32, or nullopt for a NaN, a denormal or (unsigned) an infinity.
std::optional<float> SmallFloat(std::uint32_t code, std::uint32_t bits, bool denormals = false) {
    const std::uint32_t mantissaBits = bits == 16 ? 10u : bits - 5u;
    const bool negative = bits == 16 && (code >> 15u) != 0;
    const std::uint32_t exponent = (code >> mantissaBits) & 0x1fu;
    const std::uint32_t mantissa = code & ((1u << mantissaBits) - 1u);
    if (exponent == 31u) {
        if (mantissa != 0 || bits != 16) return std::nullopt;
        return negative ? -std::numeric_limits<float>::infinity() : std::numeric_limits<float>::infinity();
    }
    if (exponent == 0) {
        if (mantissa != 0 && !denormals) return std::nullopt;
        const float value = std::ldexp(static_cast<float>(mantissa) / static_cast<float>(1u << mantissaBits), -14);
        return negative ? -value : value;
    }
    const float value = std::ldexp(1.0f + static_cast<float>(mantissa) / static_cast<float>(1u << mantissaBits), static_cast<int>(exponent) - 15);
    return negative ? -value : value;
}

// One texel of `format` (`elementBytes` wide) taken from a 16-byte fill pattern as the clear value
// that stores exactly those bits, when the pattern is that texel repeated: integer formats take the
// codes as they are, normalized ones the code over the channel's maximum (the conversion back rounds
// to the same code), float ones the decoded value. Codes a clear might store differently are
// refused: NaNs and denormals (an implementation may canonicalize or flush them) and the most
// negative SNORM code (stored as its neighbour, the same -1.0).
bool FillClearColor(VkFormat format, std::uint32_t elementBytes, std::span<const std::uint32_t, 4> pattern, VkClearColorValue& clear, bool denormals = false) {
    ClearLayout layout{};
    if (elementBytes == 0 || elementBytes > 16 || 16 % elementBytes != 0 || !ClearLayoutFor(format, layout)) return false;
    std::array<std::byte, 16> bytes{};
    std::memcpy(bytes.data(), pattern.data(), bytes.size());
    for (std::size_t at = elementBytes; at < bytes.size(); at += elementBytes) {
        if (std::memcmp(bytes.data(), bytes.data() + at, elementBytes) != 0) return false;
    }
    for (std::uint32_t i = 0; i < layout.channels; ++i) {
        const auto& channel = layout.channel[i];
        const auto word = pattern[channel.offset / 32u];
        const auto code = channel.bits == 32 ? word : (word >> (channel.offset % 32u)) & ((1u << channel.bits) - 1u);
        const auto signedCode = static_cast<std::int32_t>(code << (32u - channel.bits)) >> (32u - channel.bits);
        switch (layout.kind) {
            case ClearKind::Unorm:
                clear.float32[channel.component] = static_cast<float>(code) / static_cast<float>((1u << channel.bits) - 1u);
                break;
            case ClearKind::Snorm: {
                const auto maximum = static_cast<std::int32_t>((1u << (channel.bits - 1u)) - 1u);
                if (signedCode < -maximum) return false;
                clear.float32[channel.component] = static_cast<float>(signedCode) / static_cast<float>(maximum);
                break;
            }
            case ClearKind::Uint:
                clear.uint32[channel.component] = code;
                break;
            case ClearKind::Sint:
                clear.int32[channel.component] = signedCode;
                break;
            case ClearKind::Float:
                if (channel.bits == 32) {
                    const auto exponent = (code >> 23u) & 0xffu;
                    const auto mantissa = code & 0x7fffffu;
                    if ((exponent == 0xffu && mantissa != 0) || (exponent == 0 && mantissa != 0)) return false;
                    clear.float32[channel.component] = std::bit_cast<float>(code);
                } else {
                    const auto value = SmallFloat(code, channel.bits, denormals);
                    if (!value) return false;
                    clear.float32[channel.component] = *value;
                }
                break;
            case ClearKind::UFloat: {
                const auto value = SmallFloat(code, channel.bits, denormals);
                if (!value) return false;
                clear.float32[channel.component] = *value;
                break;
            }
        }
    }
    return true;
}

// The image being validated by Refresh: its own pending results are what the next dispatch wants,
// so the comparison with guest memory must not flush them.
struct RefreshingTag;
using Refreshing = HostThreadSlot<const StorageTexture*, RefreshingTag>;
struct StoredBehindTag;
using StoredBehind = HostThreadSlot<const std::vector<const StorageTexture*>*, StoredBehindTag>;

struct StoresBehind {
    const std::vector<const StorageTexture*>* previous = StoredBehind::Get();
    std::vector<const StorageTexture*> images;
    StoresBehind() { StoredBehind::Set(&images); }
    ~StoresBehind() { StoredBehind::Set(previous); }
    StoresBehind(const StoresBehind&) = delete;
    StoresBehind& operator=(const StoresBehind&) = delete;
};

void FlushHook(std::uint64_t address, std::size_t bytes) {
    StorageTexture::FlushPending(address, bytes);
}

// Write stamps are per 64 KiB block (GuestMemory::UnchangedSince), so a write-back's own MarkWritten
// stamps the blocks its surface shares with an adjacent surface (video planes packed back to back:
// the luma plane's last block is the chroma plane's first). A pending image of that adjacent surface
// would take the stamp for a CPU write since its generation and, at its own write-back, keep the
// guest bytes of the shared block in place of its results (a stale band at the plane's start, zero
// chroma on a fresh buffer). So a write-back first finds the adjacent pending images unchanged since
// their generation and, once its stamps are made, advances them past the stamps: nothing of theirs
// changed. APS5_NO_ADJACENT_GENERATION=1 leaves them at their generation, as before.
bool AdjacentGenerationEnabled() {
    static const bool disabled = std::getenv("APS5_NO_ADJACENT_GENERATION") != nullptr;
    return !disabled;
}

}

bool ClearKeepsDenormals(const Context& context, VkFormat format) {
    static AgcDriver::Mutex mutex;
    static std::map<std::pair<VkDevice, VkFormat>, bool> known;
    std::lock_guard lock(mutex);
    if (const auto found = known.find({context.device, format}); found != known.end()) return found->second;
    ClearLayout layout{};
    bool smallFloats = ClearLayoutFor(format, layout) && (layout.kind == ClearKind::Float || layout.kind == ClearKind::UFloat);
    std::array<std::uint32_t, 4> pattern{};
    VkClearColorValue clear{};
    std::uint32_t elementBits = 0;
    constexpr std::array<std::uint32_t, 4> halfCodes{0x0001u, 0x83ffu, 0x0200u, 0x8001u};
    for (std::uint32_t i = 0; smallFloats && i < layout.channels; ++i) {
        const auto& channel = layout.channel[i];
        if (channel.bits == 32) {
            smallFloats = false;
            break;
        }
        const auto code = channel.bits == 16 ? halfCodes[i] : 1u;
        pattern[channel.offset / 32u] |= code << (channel.offset % 32u);
        clear.float32[channel.component] = *SmallFloat(code, channel.bits, true);
        elementBits = std::max(elementBits, channel.offset + channel.bits);
    }
    bool keeps = false;
    if (smallFloats) {
        const auto elementBytes = static_cast<std::size_t>((elementBits + 7u) / 8u);
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        struct Release {
            const Context& context;
            VkImage& image;
            VkDeviceMemory& memory;
            ~Release() {
                if (image) context.Function<PFN_vkDestroyImage>("vkDestroyImage")(context.device, image, nullptr);
                if (memory) MemoryAccounting::Free(context, memory);
            }
        } release{context, image, memory};
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = format;
        info.extent = {1, 1, 1};
        info.mipLevels = 1;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &image), "vkCreateImage denormal clear probe");
        VkMemoryRequirements requirements{};
        context.Function<PFN_vkGetImageMemoryRequirements>("vkGetImageMemoryRequirements")(context.device, image, &requirements);
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = context.MemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        Check(MemoryAccounting::Allocate(context, allocation, "denormal clear probe", &memory), "vkAllocateMemory denormal clear probe");
        Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, image, memory, 0), "vkBindImageMemory denormal clear probe");
        Buffer readback(context, elementBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        CommandBatch batch(context);
        const auto commands = batch.Handle();
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageMemoryBarrier toClear{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        toClear.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toClear.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        toClear.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toClear.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toClear.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toClear.image = image;
        toClear.subresourceRange = range;
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toClear);
        context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clear, 1, &range);
        VkImageMemoryBarrier toCopy = toClear;
        toCopy.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toCopy.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        toCopy.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toCopy.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toCopy);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {1, 1, 1};
        context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.Handle(), 1, &region);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        keeps = std::memcmp(readback.Bytes().data(), pattern.data(), elementBytes) == 0;
    }
    known.emplace(std::pair{context.device, format}, keeps);
    return keeps;
}

bool ClearColorForTexel(VkFormat format, std::uint32_t elementBytes, std::span<const std::uint32_t, 4> pattern, VkClearColorValue& clear) {
    return FillClearColor(format, elementBytes, pattern, clear);
}

void StorageTexture::clearImage(VkCommandBuffer commands, VkClearColorValue value, const VkImageSubresourceRange& range) {
    if (imageFormat == PackedStorageViewFormat(storageFormat)) {
        ClearLayout layout{};
        Require(ClearLayoutFor(storageFormat, layout) && layout.kind == ClearKind::Unorm, "packed storage backing needs a UNORM clear layout");
        std::uint32_t bits = 0;
        for (std::uint32_t index = 0; index < layout.channels; ++index) {
            const auto& channel = layout.channel[index];
            const auto maximum = (1u << channel.bits) - 1u;
            const auto code = static_cast<std::uint32_t>(std::lround(std::clamp(value.float32[channel.component], 0.0f, 1.0f) * maximum));
            bits |= code << channel.offset;
        }
        value = {};
        value.uint32[0] = bits;
    } else if (imageFormat == VK_FORMAT_R8G8B8A8_UINT && storageFormat == VK_FORMAT_R32_UINT) {
        const auto bits = value.uint32[0];
        for (std::uint32_t component = 0; component < 4; ++component) value.uint32[component] = (bits >> (8 * component)) & 0xffu;
    } else if (imageFormat == UintStorageViewFormat(storageFormat)) {
        if (storageFormat == VK_FORMAT_R16_SNORM) {
            value.uint32[0] = static_cast<std::uint16_t>(std::lround(std::clamp(value.float32[0], -1.0f, 1.0f) * 32767.0f));
        } else {
            const auto components = Float16StorageComponents(storageFormat);
            for (std::uint32_t component = 0; component < components; ++component) value.uint32[component] = Float16Bits(value.float32[component]);
        }
    }
    context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &value, 1, &range);
}

namespace {

template <typename Views, typename Key, typename Create>
VkImageView cachedView(Views& views, const Key& key, Create&& create) {
    const auto [slot, inserted] = views.try_emplace(key, VK_NULL_HANDLE);
    if (!inserted) return slot->second;
    try {
        slot->second = create();
    } catch (...) {
        views.erase(slot);
        throw;
    }
    return slot->second;
}

}

VkImageView StorageTexture::createView(std::uint32_t mip, bool firstLayer, VkFormat format, bool layered) const {
    if (!AllowsViewFormat(format)) {
        NotImplemented_nid_no_patch(("storage image view format " + std::to_string(format) + " for backing format " + std::to_string(imageFormat)).c_str());
    }
    Require(mip < descriptor.mipCount, "storage texture mip level is outside the texture");
    Require(!firstLayer || descriptor.dimension == TextureDimension::k2DArray || descriptor.dimension == TextureDimension::k1DArray, "a first-layer storage view needs a 1D or 2D array surface");
    Require(!layered || (descriptor.dimension == TextureDimension::k2D && geometry.imageLayers == 1), "a 2D array storage view of a 2D surface needs a one-layer surface");
    const auto viewLayerCount = firstLayer || layered ? 1u : geometry.imageLayers - descriptor.baseArray;
    VkImageViewUsageCreateInfo usage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
    const bool packed = PackedStorageViewFormat(storageFormat) != VK_FORMAT_UNDEFINED;
    usage.usage = packed && format == storageFormat ? VK_IMAGE_USAGE_SAMPLED_BIT | (attachable ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0u) : VK_IMAGE_USAGE_STORAGE_BIT;
    VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    viewInfo.pNext = format == storageFormat && !packed ? nullptr : &usage;
    viewInfo.image = image;
    // Storage views address one mip; cube faces are written as array layers.
    viewInfo.viewType = firstLayer ? (descriptor.dimension == TextureDimension::k1DArray ? VK_IMAGE_VIEW_TYPE_1D : VK_IMAGE_VIEW_TYPE_2D) : layered ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : descriptor.dimension == TextureDimension::k1D ? VK_IMAGE_VIEW_TYPE_1D : descriptor.dimension == TextureDimension::k2D ? VK_IMAGE_VIEW_TYPE_2D : descriptor.dimension == TextureDimension::k3D ? VK_IMAGE_VIEW_TYPE_3D : descriptor.dimension == TextureDimension::k1DArray ? VK_IMAGE_VIEW_TYPE_1D_ARRAY : VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    viewInfo.format = format;
    viewInfo.components = {VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY};
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 1u, descriptor.baseArray, viewLayerCount};
    VkImageView created = VK_NULL_HANDLE;
    Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &created), "vkCreateImageView storage");
    return created;
}

bool StorageTexture::singlePass() {
    if (singlePassState < 0) {
        const auto elementBytes = BytesPerElement(descriptor.format);
        const auto format = TextureDetiler::ImageElementFormat(elementBytes);
        bool eligible = context.singlePassStorage && format != VK_FORMAT_UNDEFINED && AllowsViewFormat(format) && BlockWidth(descriptor.format) == 1 && !geometry.thick && geometry.imageDepth == 1 && (descriptor.dimension == TextureDimension::k2D || descriptor.dimension == TextureDimension::k2DArray || descriptor.dimension == TextureDimension::kCube);
        if (eligible) {
            VkFormatProperties properties{};
            context.formatProperties(context.physical, format, &properties);
            eligible = (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) != 0;
        }
        singlePassState = eligible ? 1 : 0;
    }
    return singlePassState == 1;
}

VkImageView StorageTexture::elementLayerView(std::uint32_t level, std::uint32_t layer) {
    return cachedView(elementLayerViews, (level << 16) | layer, [&] {
        VkImageViewUsageCreateInfo usage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
        usage.usage = VK_IMAGE_USAGE_STORAGE_BIT;
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.pNext = &usage;
        viewInfo.image = image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = TextureDetiler::ImageElementFormat(BytesPerElement(descriptor.format));
        viewInfo.components = {VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY};
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, level, 1u, geometry.CopyLayer(layer), 1u};
        VkImageView created = VK_NULL_HANDLE;
        Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &created), "vkCreateImageView storage element");
        return created;
    });
}

VkImageView StorageTexture::AttachmentView(VkFormat format, std::uint32_t mip, std::uint32_t depthSlice, std::uint32_t layers, std::uint32_t layer) {
    Require(attachable, "storage image cannot be a color attachment");
    if (!AllowsViewFormat(format)) {
        NotImplemented_nid_no_patch(("storage image attachment view format " + std::to_string(format) + " for backing format " + std::to_string(imageFormat)).c_str());
    }
    Require(mip < descriptor.mipCount, "attachment mip exceeds the storage image");
    const bool volume = descriptor.dimension == TextureDimension::k3D;
    const bool array = !volume && descriptor.dimension == TextureDimension::k2DArray;
    const auto depth = volume ? std::max((descriptor.depthOrLastArray + 1u) >> mip, 1u) : 1u;
    Require((depthSlice == 0 && layers == 1) || (volume && layers != 0 && depthSlice < depth && layers <= depth - depthSlice) || (array && depthSlice == 0 && layers != 0), "attachment slice is outside the storage image");
    Require((layer == 0 && layers == 1) || (volume && layer == 0) || (array && descriptor.baseArray + layer + layers - 1u <= descriptor.depthOrLastArray), "attachment layer is outside the storage image");
    return cachedView(attachmentViews, std::tuple{format, mip, depthSlice, layers, layer}, [&] {
        VkImageViewUsageCreateInfo usage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
        usage.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.pNext = &usage;
        viewInfo.image = image;
        viewInfo.viewType = layers > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = format;
        viewInfo.components = {VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY};
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 1u, volume ? depthSlice : descriptor.baseArray + layer, layers};
        VkImageView created = VK_NULL_HANDLE;
        Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &created), "vkCreateImageView attachment");
        return created;
    });
}

std::shared_ptr<SampleZeroColor> StorageTexture::SampleZeroAttachment(VkFormat format, std::uint32_t mip, std::uint32_t layer, std::uint32_t samples) {
    const auto key = std::tuple{format, mip, layer, samples};
    if (const auto found = sampleZeroColors.find(key); found != sampleZeroColors.end()) return found->second;
    const auto elementFormat = TextureDetiler::ImageElementFormat(BytesPerElement(descriptor.format));
    const bool planar = descriptor.dimension == TextureDimension::k2D || descriptor.dimension == TextureDimension::k2DArray;
    if (!(attachable && planar && mip < descriptor.mipCount && elementFormat != VK_FORMAT_UNDEFINED && AllowsViewFormat(format) && AllowsViewFormat(elementFormat) && StorageFormatOrUndefined(context, elementFormat) == elementFormat)) RefuseSampleZeroColor("the copy needs a 2D image with a storage view of its elements");
    const VkExtent2D extent{std::max(descriptor.width >> mip, 1u), std::max(descriptor.height >> mip, 1u)};
    const auto copy = std::make_shared<SampleZeroColor>(context, format, elementFormat, extent, samples, elementLayerView(mip, layer));
    {
        auto& live = Live();
        std::lock_guard lock(live.mutex);
        sampleZeroColors.emplace(key, copy);
        live.budgetBytes.fetch_add(copy->Memory().Size(), std::memory_order_relaxed);
        countLiveHeapBytes(live, context.device, allocationHeap(context, copy->Memory()), copy->Memory().Size(), true);
    }
    RechargeCachedStorageImage(*this);
    if (auto* recorder = Recorder::Active(); recorder != nullptr && GuestMemory::GpuMutex().HeldByThisThread()) recorder->RequestStorageReclaim();
    return copy;
}

VkImageView StorageTexture::AttachmentProxyView() {
    if (proxyView != VK_NULL_HANDLE) return proxyView;
    Require(storageFormat == VK_FORMAT_R8_UNORM && descriptor.dimension == TextureDimension::k2D && descriptor.mipCount == 1 && geometry.imageLayers == 1, "an RGBA8_SRGB attachment proxy is only modeled for a single-mip 2D R8 surface");
    try {
        VkImageCreateInfo imageInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        imageInfo.flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
        imageInfo.imageType = VK_IMAGE_TYPE_2D;
        imageInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
        imageInfo.extent = {descriptor.width, descriptor.height, 1};
        imageInfo.mipLevels = 1;
        imageInfo.arrayLayers = 1;
        imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &imageInfo, nullptr, &proxyImage), "vkCreateImage attachment proxy");
        proxyAllocation = AllocateImageMemory(context, proxyImage, imageInfo, "vkAllocateMemory attachment proxy");
        Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, proxyImage, proxyAllocation.Memory(), proxyAllocation.Offset()), "vkBindImageMemory attachment proxy");
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = proxyImage;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = VK_FORMAT_R8G8B8A8_SRGB;
        viewInfo.components = {VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY};
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &proxyView), "vkCreateImageView attachment proxy");
    } catch (...) {
        if (proxyImage) context.Function<PFN_vkDestroyImage>("vkDestroyImage")(context.device, proxyImage, nullptr);
        proxyAllocation.Reset();
        proxyImage = VK_NULL_HANDLE;
        proxyView = VK_NULL_HANDLE;
        throw;
    }
    return proxyView;
}

namespace {

void blitWhole(const Context& context, VkCommandBuffer commands, VkImage source, VkImage destination, std::uint32_t width, std::uint32_t height) {
    VkImageBlit region{};
    region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.srcOffsets[1] = {static_cast<std::int32_t>(width), static_cast<std::int32_t>(height), 1};
    region.dstSubresource = region.srcSubresource;
    region.dstOffsets[1] = region.srcOffsets[1];
    context.Function<PFN_vkCmdBlitImage>("vkCmdBlitImage")(commands, source, VK_IMAGE_LAYOUT_GENERAL, destination, VK_IMAGE_LAYOUT_GENERAL, 1, &region, VK_FILTER_NEAREST);
}

VkImageMemoryBarrier proxyBarrier(VkImage image, VkAccessFlags source, VkAccessFlags destination, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcAccessMask = source;
    barrier.dstAccessMask = destination;
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    return barrier;
}

}

void StorageTexture::RecordAttachmentProxyLoad(VkCommandBuffer commands, VkImageLayout attachmentLayout) const {
    Require(proxyView != VK_NULL_HANDLE, "the storage image has no attachment proxy");
    const auto barrier = context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier");
    const VkMemoryBarrier written{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT};
    const auto discard = proxyBarrier(proxyImage, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    barrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &written, 0, nullptr, 1, &discard);
    blitWhole(context, commands, image, proxyImage, descriptor.width, descriptor.height);
    const auto attach = proxyBarrier(proxyImage, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_GENERAL, attachmentLayout);
    barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1, &attach);
}

void StorageTexture::RecordAttachmentProxyStore(VkCommandBuffer commands, VkImageLayout attachmentLayout) const {
    Require(proxyView != VK_NULL_HANDLE, "the storage image has no attachment proxy");
    const auto barrier = context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier");
    const auto detach = proxyBarrier(proxyImage, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, attachmentLayout, VK_IMAGE_LAYOUT_GENERAL);
    barrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &detach);
    blitWhole(context, commands, proxyImage, image, descriptor.width, descriptor.height);
    const VkMemoryBarrier stored{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT};
    barrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &stored, 0, nullptr, 0, nullptr);
}

VkImageView StorageTexture::View(std::uint32_t mip) {
    if (mip == defaultMip) return view;
    return cachedView(extraViews, mip, [&] { return createView(mip, false, storageFormat); });
}

VkImageView StorageTexture::FirstLayerView(std::uint32_t mip) {
    return cachedView(firstLayerViews, mip, [&] { return createView(mip, true, storageFormat); });
}

VkImageView StorageTexture::layeredView(std::uint32_t mip) {
    return cachedView(layeredViews, mip, [&] { return createView(mip, false, storageFormat, true); });
}

VkImageView StorageTexture::StorageView(std::uint32_t mip, bool firstLayer, bool uintStorage, bool layered) {
    if (rawUINTViewFormat != VK_FORMAT_UNDEFINED) {
        if (!uintStorage) {
            Require(guestTypedStorageViewFormat != VK_FORMAT_UNDEFINED, "raw depth storage has no typed shader view");
            if (guestTypedStorageViewFormat == storageFormat) return layered ? layeredView(mip) : firstLayer ? FirstLayerView(mip) : View(mip);
            return cachedView(typedViews, std::tuple{mip, firstLayer, layered}, [&] {
                Require(StorageFormatOrUndefined(context, guestTypedStorageViewFormat) == guestTypedStorageViewFormat, "raw depth storage has no typed storage view of format " + std::to_string(guestTypedStorageViewFormat));
                return createView(mip, firstLayer, guestTypedStorageViewFormat, layered);
            });
        }
        if (rawUINTViewFormat == storageFormat) return layered ? layeredView(mip) : firstLayer ? FirstLayerView(mip) : View(mip);
        return cachedView(uintViews, std::tuple{mip, firstLayer, layered}, [&] { return createView(mip, firstLayer, rawUINTViewFormat, layered); });
    }
    const auto packed = PackedStorageViewFormat(storageFormat);
    const auto format = packed != VK_FORMAT_UNDEFINED ? packed : uintStorage ? UintStorageViewFormat(storageFormat) : VK_FORMAT_UNDEFINED;
    if (format == VK_FORMAT_UNDEFINED) return layered ? layeredView(mip) : firstLayer ? FirstLayerView(mip) : View(mip);
    if (format == VK_FORMAT_R32_UINT) return AtomicView(mip, firstLayer, layered);
    return cachedView(uintViews, std::tuple{mip, firstLayer, layered}, [&] {
        Require(StorageFormatOrUndefined(context, format) == format, "storage image of format " + std::to_string(storageFormat) + " has no storage view of its UINT format " + std::to_string(format));
        return createView(mip, firstLayer, format, layered);
    });
}

VkImageView StorageTexture::ElementView() {
    if (elementView != VK_NULL_HANDLE) return elementView;
    if (descriptor.dimension != TextureDimension::k2D || geometry.imageLayers != 1) return VK_NULL_HANDLE;
    const auto bytes = BytesPerElement(descriptor.format);
    const auto format = bytes == 1 ? VK_FORMAT_R8_UINT : bytes == 2 ? VK_FORMAT_R16_UINT : bytes == 4 ? VK_FORMAT_R32_UINT : bytes == 8 ? VK_FORMAT_R32G32_UINT : VK_FORMAT_UNDEFINED;
    if (format == VK_FORMAT_UNDEFINED || !AllowsViewFormat(format) || StorageFormatOrUndefined(context, format) != format) return VK_NULL_HANDLE;
    elementView = createView(0, false, format);
    return elementView;
}

VkImageView StorageTexture::AtomicView(std::uint32_t mip, bool firstLayer, bool layered) {
    if (storageFormat == VK_FORMAT_R32_UINT) return layered ? layeredView(mip) : firstLayer ? FirstLayerView(mip) : View(mip);
    Require(storageFormat == VK_FORMAT_R32_SINT || storageFormat == VK_FORMAT_R32_SFLOAT, "storage image atomics need a surface of one 32-bit component");
    return cachedView(atomicViews, std::tuple{mip, firstLayer, layered}, [&] { return createView(mip, firstLayer, VK_FORMAT_R32_UINT, layered); });
}

VkImageView StorageTexture::Atomic64View(std::uint32_t mip, bool firstLayer, bool layered) {
    const auto format = context.imageInt64Atomics ? VK_FORMAT_R64_UINT : VK_FORMAT_R32G32_UINT;
    if (storageFormat == format) return layered ? layeredView(mip) : firstLayer ? FirstLayerView(mip) : View(mip);
    Require(storageFormat == VK_FORMAT_R32G32_UINT || storageFormat == VK_FORMAT_R32G32_SINT || storageFormat == VK_FORMAT_R32G32_SFLOAT, "64-bit storage image atomics need a surface of two 32-bit components");
    return cachedView(atomicViews, std::tuple{mip, firstLayer, layered}, [&] { return createView(mip, firstLayer, format, layered); });
}

const char* LookupOutcomes::Name(Kind kind) {
    static constexpr const char* names[Count] = {"sampled fast hit", "sampled fast miss", "sampled hit view", "sampled hit cleared view", "sampled hit snapshot", "sampled made view", "sampled made snapshot", "storage hit", "storage made", "refresh unchanged", "refresh compared", "refresh proved", "upload direct", "upload cpu", "upload clear", "dcc scan", "pending flush", "release"};
    return kind < Count ? names[kind] : "?";
}

bool LookupOutcomes::Profiled() {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    return profile;
}

std::chrono::steady_clock::time_point LookupOutcomes::Add(Kind kind, std::chrono::steady_clock::time_point start) {
    const auto now = std::chrono::steady_clock::now();
    auto& outcomes = ThreadLookupOutcomes();
    ++outcomes.counts[kind];
    outcomes.ms[kind] += std::chrono::duration<double, std::milli>(now - start).count();
    return now;
}

LookupOutcomes& ThreadLookupOutcomes() {
    thread_local LookupOutcomes outcomes;
    return outcomes;
}

namespace {
std::atomic<void (*)(std::uint64_t, std::size_t)> refreshUnchangedHookForTest{nullptr};
}

void StorageTexture::SetRefreshUnchangedHookForTest(void (*hook)(std::uint64_t address, std::size_t bytes)) {
    refreshUnchangedHookForTest.store(hook, std::memory_order_release);
}

bool StorageTexture::Refresh() {
    return refresh(0, trackedLayers);
}

std::pair<std::uint32_t, std::uint32_t> StorageTexture::refreshUnits(std::uint32_t first, std::uint32_t count) const {
    const std::pair whole{std::uint32_t{0}, trackedLayers};
    if (count == 0 || geometry.thick || geometry.levelMajor || geometry.imageLayers <= 1 || first >= geometry.imageLayers || count > geometry.imageLayers - first || geometry.layerBytes == 0 || trackedLayerBytes == 0 || descriptor.dccAddress != 0) return whole;
    const auto begin = geometry.GuestLayerOffset(first);
    const auto end = geometry.GuestLayerOffset(first + count - 1) + geometry.layerBytes;
    const auto firstLayer = static_cast<std::uint32_t>(begin / trackedLayerBytes);
    const auto lastLayer = static_cast<std::uint32_t>(std::min<std::uint64_t>((end + trackedLayerBytes - 1) / trackedLayerBytes, trackedLayers));
    if (firstLayer >= lastLayer) return whole;
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (layerPending[layer] && (layer < firstLayer || layer >= lastLayer)) return whole;
    }
    std::uint32_t aliasShift = 0;
    if (pendingAlias(&aliasShift) != nullptr) return whole;
    return {firstLayer, lastLayer};
}

bool StorageTexture::RefreshLayers(std::uint32_t first, std::uint32_t count) {
    const auto [firstLayer, lastLayer] = refreshUnits(first, count);
    if (firstLayer == 0 && lastLayer == trackedLayers) {
        static_cast<void>(FlushDepthPlanes(descriptor.baseAddress, static_cast<std::size_t>(guestBytes)));
        return Refresh();
    }
    const auto scopeBegin = layerBegin(firstLayer);
    static_cast<void>(FlushDepthPlanes(scopeBegin, static_cast<std::size_t>(layerBegin(lastLayer - 1) + layerBytes(lastLayer - 1) - scopeBegin)));
    return refresh(firstLayer, lastLayer);
}

namespace {

bool& GpuOrderedFlush();
bool& GpuOrderedSkipped();
std::atomic<std::uint64_t> orderedFlushSkips{0};
std::atomic<std::uint64_t> orderedRefreshSkips{0};
std::atomic<bool> flushFailureForTest{false};
std::atomic<int> flushFailureFiredForTest{0};
std::atomic<bool> storeFailureForTest{false};

}

bool StorageTexture::refresh(std::uint32_t firstLayer, std::uint32_t lastLayer, bool borrows) {
    const bool profile = LookupOutcomes::Profiled();
    auto start = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const bool scoped = firstLayer != 0 || lastLayer != trackedLayers;
    const bool epochProofs = ShaderResources::EpochProofs() && !ProofWorkTrace::Active();
    const auto epoch = epochProofs ? GuestMemory::CollectEpoch() : 0;
    if (epoch != 0 && !storesMayDiscard.load(std::memory_order_acquire) && provedEpoch.load(std::memory_order_relaxed) == epoch && provedProof.load(std::memory_order_relaxed) == GuestMemory::ProofSerial() && provedPending.load(std::memory_order_relaxed) == PendingSerial() && !ChangedOutsideWatch()) {
        NoteProved();
        refreshesProved.fetch_add(1, std::memory_order_relaxed);
        EpochProofCounts().storageReuses.Add();
        return true;
    }
    const auto proofBefore = GuestMemory::ProofSerial();
    const auto pendingBefore = PendingSerial();
    CompletePendingCpuWrites(context, descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    if (descriptor.dccAddress != 0) CompletePendingCpuWrites(context, descriptor.dccAddress, DccKeyBytes(guestBytes));
    if (refreshProved()) {
        layerBehind.clear();
        if (epoch != 0) {
            provedEpoch.store(epoch, std::memory_order_relaxed);
            provedProof.store(proofBefore, std::memory_order_relaxed);
            provedPending.store(pendingBefore, std::memory_order_relaxed);
        }
        NoteProved();
        refreshesProved.fetch_add(1, std::memory_order_relaxed);
        if (profile && keyProof.pendingNote != 0) refreshesProvedPendingKeys.fetch_add(1, std::memory_order_relaxed);
        if (profile) LookupOutcomes::Add(LookupOutcomes::RefreshProved, start);
        return true;
    }
    refreshProof = {};
    struct Exempt {
        const StorageTexture* previous;
        ~Exempt() { Refreshing::Set(previous); }
    } exempt{Refreshing::Get()};
    // This image's own pending results stay on the GPU, where the next dispatch wants them (the
    // flush below and the compare through the hook skip it).
    Refreshing::Set(this);
    NoteProved();
    // Results of other images pending in this memory must reach it first, except an alias's: its
    // units are taken on the device below (borrowUnits), so it stays pending. The keys read for
    // that decision are read again after the flush, which may store keys itself. The exemption
    // holds only when every pending unit of the alias is borrowable (tracked, unstamped since its
    // generation, no results of this image's own there) or dead to its own write-back (the CPU
    // stored over every page of it); an untracked unit is stored whole by that write-back, and a
    // unit pending in both images takes the old order (store, then this image re-uploads it).
    std::uint32_t aliasShift = 0;
    auto alias = scoped || !borrows ? std::shared_ptr<StorageTexture>{} : pendingAlias(&aliasShift, true);
    if (alias != nullptr && !(ProvedClearKeys(descriptor, guestBytes, keyProof) == DccKeys::Uncompressed && HostImportFor(context, descriptor.baseAddress, static_cast<std::size_t>(guestBytes)) != nullptr)) alias = nullptr;
    if (alias != nullptr && alias->guestBytes > guestBytes && guestBytes % trackedLayerBytes != 0 && alias->layerPending[trackedLayers - 1]) {
        const auto last = trackedLayers - 1;
        if (!layerPending[last]) static_cast<void>(FlushPending(layerBegin(last), static_cast<std::size_t>(trackedLayerBytes), nullptr, "storage refresh", PublishScope::None));
        if (alias->layerPending[last]) alias = nullptr;
    }
    if (alias != nullptr && blockUnits && alias->blockUnits && alias->guestBytes < guestBytes) {
        auto edge = alias->trackedLayers;
        while (edge > 0 && !unitInside(*alias, edge - 1)) --edge;
        const auto pendingPastEdge = [&] {
            for (auto unit = edge; unit < alias->trackedLayers; ++unit) {
                if (alias->layerPending[unit]) return true;
            }
            return false;
        };
        if (edge == 0) {
            alias = nullptr;
        } else if (pendingPastEdge()) {
            static_cast<void>(FlushPending(alias->layerBegin(edge), static_cast<std::size_t>(alias->guestBytes - static_cast<std::uint64_t>(edge) * trackedLayerBytes), nullptr, "storage refresh", PublishScope::None));
            if (pendingPastEdge()) alias = nullptr;
        }
    }
    if (alias != nullptr) {
        std::vector<std::uint8_t> aliasStamped(trackedLayers);
        if (!aliasStamps(*alias, aliasShift, aliasStamped)) alias = nullptr;
        for (std::uint32_t theirs = 0; alias != nullptr && theirs < alias->trackedLayers; ++theirs) {
            if (!alias->layerPending[theirs]) continue;
            const auto unit = aliasShift + theirs;
            if (unit >= trackedLayers) break;
            if (alias->layerGeneration[theirs] == 0 || alias->discardingUnits[theirs] || (aliasStamped[unit] == GuestMemory::BlockUnchanged && layerPending[unit])) {
                alias = nullptr;
                break;
            }
        }
    }
    const auto scopeBegin = scoped ? layerBegin(firstLayer) : descriptor.baseAddress;
    const auto scopeBytes = scoped ? static_cast<std::size_t>(layerBegin(lastLayer - 1) + layerBytes(lastLayer - 1) - scopeBegin) : static_cast<std::size_t>(guestBytes);
    // No publish: the upload below reads the stored units from the unit shadow itself.
    handedOver.clear();
    handedUnits.clear();
    const auto handOverKeys = alias == nullptr && !scoped ? clearHandOver() : std::nullopt;
    if (const auto* claim = ClaimedOverwrite(); claim != nullptr && !handOverKeys.has_value() && claim->baseAddress == descriptor.baseAddress && claim->width == descriptor.width && claim->height == descriptor.height && !DepthSurfaceOverlaps(context.device, scopeBegin, scopeBytes)) {
        static_cast<void>(DiscardPendingCovered(claim->bytes, this));
    }
    static const bool refreshOrdered = std::getenv("APS5_NO_REFRESH_GPU_ORDERED") == nullptr;
    const bool backed = HostImportFor(context, descriptor.baseAddress, static_cast<std::size_t>(guestBytes)) != nullptr || (descriptor.tileMode != TextureTileMode::kLinear && !importSegments().empty());
    const bool orderedEligible = refreshOrdered && !scoped && alias == nullptr && !handOverKeys.has_value() && descriptor.dccAddress == 0 && !layerPending.Any() && backed;
    static const bool traceEligible = std::getenv("APS5_TRACE_FLUSH") != nullptr;
    if (traceEligible && !orderedEligible) {
        const char* why = !refreshOrdered ? "disabled" : scoped ? "scoped" : alias != nullptr ? "alias" : handOverKeys.has_value() ? "clear hand-over" : descriptor.dccAddress != 0 ? "dcc" : layerPending.Any() ? "own layers pending" : "no host import";
        std::fprintf(stderr, "[refresh-eligible] %s\n", why);
    }
    bool orderedSkipped = false;
    bool flushed = false;
    {
        struct OrderedRefreshScope {
            bool previousOrdered;
            bool previousSkipped;
            explicit OrderedRefreshScope(bool eligible) : previousOrdered(GpuOrderedFlush()), previousSkipped(GpuOrderedSkipped()) {
                GpuOrderedFlush() = eligible;
                GpuOrderedSkipped() = false;
            }
            ~OrderedRefreshScope() {
                const bool skipped = GpuOrderedSkipped();
                GpuOrderedFlush() = previousOrdered;
                GpuOrderedSkipped() = previousSkipped || skipped;
            }
        } ordered{orderedEligible};
        flushed = !handOverKeys.has_value() && FlushPending(scopeBegin, scopeBytes, alias.get(), "storage refresh", PublishScope::None);
        orderedSkipped = orderedEligible && GpuOrderedSkipped();
    }
    if (orderedSkipped) orderedRefreshSkips.fetch_add(1, std::memory_order_relaxed);
    pruneAdoptedSources();
    if (profile && flushed) start = LookupOutcomes::Add(LookupOutcomes::PendingFlush, start);
    // `original` holds the guest bytes the image was last uploaded from or written back as; while the
    // guest memory and the DCC keys still match, the image content is current. Pages nobody wrote
    // since `generation` need no comparison.
    const auto current = GuestMemory::CollectWrites(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    const auto scopedCurrent = current != 0 || !scoped ? current : GuestMemory::CollectWrites(scopeBegin, scopeBytes);
    std::vector<std::uint64_t> collected;
    if (scopedCurrent == 0) {
        collected.resize(trackedLayers);
        for (auto layer = firstLayer; layer < lastLayer; ++layer) collected[layer] = collectedLayerGeneration(layer, 0);
    }
    const auto currentFor = [&](std::uint32_t layer) {
        if (scoped && (layer < firstLayer || layer >= lastLayer)) return current;
        return scopedCurrent != 0 ? scopedCurrent : collected[layer];
    };
    // Per tracked layer: changed since its generation (a keys change makes every layer stale).
    std::vector<bool> changed(trackedLayers, false);
    // Per 64 KiB block of the surface (blockGenerations): stamped since its layer's generation, and
    // by a CPU store; scanned once when anything changed.
    std::vector<std::uint64_t> generations;
    std::vector<std::uint8_t> stampedBlocks, cpuBlocks, unknownBlocks;
    std::vector<bool> rewatchCompared;
    std::vector<bool> outside;
    // Units taken from the alias's image instead of guest memory.
    std::vector<bool> borrowed;
    std::vector<StoreDiscard> discards;
    bool anyBorrowed = false;
    bool unchanged = true;
    bool stamped = true;
    bool tracked = true;
    bool compared = false;
    std::vector<bool> unitTracked;
    std::vector<bool> unitCompared;
    bool keysChanged = false;
    bool cpuWrote = false;
    bool direct = false;
    DccKeys keys = uploadedKeys;
    {
        const auto equalsOriginal = [&] {
            // Named for the [hooksync] attribution: the compare goes through the flush hook.
            const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::TextureCompare);
            if (scoped) return GuestMemory::EqualsCommitted(scopeBegin, std::span<const std::byte>(original).subspan(static_cast<std::size_t>(scopeBegin - descriptor.baseAddress), scopeBytes));
            return GuestMemory::EqualsCommitted(descriptor.baseAddress, original);
        };
        const auto compareUnknown = [&](std::size_t firstBlock, std::size_t blocks) {
            if (!GuestMemory::Watched(descriptor.baseAddress, static_cast<std::size_t>(guestBytes))) return false;
            unknownBlocks.assign(generations.size(), 0);
            if (!GuestMemory::ChangedBlocks(descriptor.baseAddress, static_cast<std::size_t>(guestBytes), generations, stampedBlocks, cpuBlocks, unknownBlocks)) return false;
            if (std::none_of(unknownBlocks.begin(), unknownBlocks.end(), [](auto value) { return value != 0; })) return true;
            awaitStoredSave(nullptr);
            const auto baseBlock = descriptor.baseAddress / 65536;
            for (auto k = firstBlock; k < firstBlock + blocks;) {
                if (unknownBlocks[k] == 0) {
                    ++k;
                    continue;
                }
                auto stop = k;
                while (stop < firstBlock + blocks && unknownBlocks[stop] != 0) ++stop;
                const auto from = std::max<std::uint64_t>(scopeBegin, (baseBlock + k) * 65536);
                const auto to = std::min<std::uint64_t>(scopeBegin + scopeBytes, (baseBlock + stop) * 65536);
                if (!compareUntracked(from, static_cast<std::size_t>(to - from), std::span(stampedBlocks).subspan(k, stop - k), true)) return false;
                k = stop;
            }
            for (const auto& [from, unitGeneration] : keptAtUnwatch) {
                const auto block = static_cast<std::size_t>(from / 65536 - baseBlock);
                const auto unit = static_cast<std::uint32_t>((from - descriptor.baseAddress) / trackedLayerBytes);
                if (block < unknownBlocks.size() && unknownBlocks[block] != 0 && keptAtUnwatchHolds(from, unit)) stampedBlocks[block] = GuestMemory::BlockWritten;
            }
            for (std::size_t k = 0; k < unknownBlocks.size(); ++k) {
                if (unknownBlocks[k] != 0) cpuBlocks[k] = stampedBlocks[k] != GuestMemory::BlockUnchanged ? 1 : 0;
            }
            return true;
        };
        const auto scanBlocks = [&] {
            blockGenerations(generations);
            stampedBlocks.assign(generations.size(), 0);
            cpuBlocks.assign(generations.size(), 0);
            unknownBlocks.clear();
            tracked = current != 0 && GuestMemory::ChangedBlocks(descriptor.baseAddress, static_cast<std::size_t>(guestBytes), generations, stampedBlocks, cpuBlocks);
            if (tracked && !keysChanged) confirmRewatched(descriptor.baseAddress & ~std::uint64_t{0xffff}, stampedBlocks, cpuBlocks, &rewatchCompared);
            const auto firstBlock = static_cast<std::size_t>(scopeBegin / 65536 - descriptor.baseAddress / 65536);
            const auto blocks = static_cast<std::size_t>((scopeBegin + scopeBytes - 1) / 65536 - scopeBegin / 65536 + 1);
            if (!tracked && current == 0 && compareUnknown(firstBlock, blocks)) {
                if (!keysChanged) confirmRewatched(descriptor.baseAddress & ~std::uint64_t{0xffff}, stampedBlocks, cpuBlocks, &rewatchCompared);
                tracked = true;
                compared = false;
                return;
            }
            unknownBlocks.clear();
            if (!tracked) {
                std::fill(stampedBlocks.begin(), stampedBlocks.end(), GuestMemory::BlockWritten);
                std::fill(cpuBlocks.begin(), cpuBlocks.end(), std::uint8_t{1});
                awaitStoredSave(nullptr);
            }
            compared = !tracked && (scoped ? compareUntracked(scopeBegin, scopeBytes, std::span(stampedBlocks).subspan(firstBlock, blocks), true) : compareUntracked(descriptor.baseAddress, static_cast<std::size_t>(guestBytes), stampedBlocks, true));
            unitTracked.clear();
            unitCompared.clear();
            if (!tracked && !compared) {
                unitTracked.assign(trackedLayers, false);
                unitCompared.assign(trackedLayers, false);
                compared = true;
                for (auto unit = firstLayer; unit < lastLayer; ++unit) {
                    const auto begin = layerBegin(unit);
                    const auto unitBytes = static_cast<std::size_t>(layerBytes(unit));
                    const auto offset = static_cast<std::size_t>(begin / 65536 - descriptor.baseAddress / 65536);
                    const auto count = static_cast<std::size_t>((begin + unitBytes - 1) / 65536 - begin / 65536 + 1);
                    auto changed = std::span(stampedBlocks).subspan(offset, count);
                    auto cpu = std::span(cpuBlocks).subspan(offset, count);
                    GuestMemory::CollectWritesUncached(begin, unitBytes);
                    unitTracked[unit] = GuestMemory::ChangedBlocks(begin, unitBytes, std::span(generations).subspan(offset, count), changed, cpu);
                    if (unitTracked[unit] && !keysChanged) confirmRewatched(begin & ~std::uint64_t{0xffff}, changed, cpu, &rewatchCompared);
                    if (!unitTracked[unit]) {
                        unitCompared[unit] = compareUntracked(begin, unitBytes, changed, true);
                        if (unitCompared[unit]) std::copy(changed.begin(), changed.end(), cpu.begin());
                    }
                    compared = compared && (unitTracked[unit] || unitCompared[unit]);
                }
            } else if (compared) {
                cpuBlocks = stampedBlocks;
            }
            if (compared) {
                for (const auto& [from, unitGeneration] : keptAtUnwatch) {
                    const auto unit = static_cast<std::uint32_t>((from - descriptor.baseAddress) / trackedLayerBytes);
                    if (keptAtUnwatchHolds(from, unit)) stampedBlocks[static_cast<std::size_t>(from / 65536 - descriptor.baseAddress / 65536)] = GuestMemory::BlockWritten;
                }
                if (scoped) {
                    std::fill(stampedBlocks.begin(), stampedBlocks.begin() + static_cast<std::ptrdiff_t>(firstBlock), GuestMemory::BlockWritten);
                    std::fill(stampedBlocks.begin() + static_cast<std::ptrdiff_t>(firstBlock + blocks), stampedBlocks.end(), GuestMemory::BlockWritten);
                }
            }
        };
        const auto keysStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        keys = handOverKeys.has_value() ? *handOverKeys : ProvedKeys();
        if (profile && descriptor.dccAddress != 0) LookupOutcomes::Add(LookupOutcomes::DccScan, keysStart);
        if (keys != uploadedKeys) {
            changed.assign(trackedLayers, true);
            unchanged = false;
            keysChanged = true;
            // Which units the CPU stamped still decides what the drop rule below may drop.
            if (blockUnits) scanBlocks();
        } else if (blockUnits) {
            if (!GuestMemory::UnchangedSince(descriptor.baseAddress, static_cast<std::size_t>(guestBytes), generation)) {
                // One stamp scan for every unit (each is one stamp block); the unchanged units move
                // to the current generation, so the whole-surface check answers next time.
                scanBlocks();
                for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) {
                    if (stampedBlocks[unit] == 0) {
                        layerGeneration[unit] = advanceUnchanged(unit, currentFor(unit));
                        continue;
                    }
                    changed[unit] = true;
                    unchanged = false;
                }
                refreshGeneration();
            }
        } else {
            for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
                if (GuestMemory::UnchangedSince(layerBegin(layer), static_cast<std::size_t>(layerBytes(layer)), layerGeneration[layer])) continue;
                if (changedByPartialStoreOnly(layer)) {
                    layerGeneration[layer] = advanceUnchanged(layer, currentFor(layer));
                    continue;
                }
                if (!keysChanged && rewatchProof(layerBegin(layer), layerBegin(layer) + layerBytes(layer), false) == RewatchProof::Unchanged) {
                    rewatchedConfirms.fetch_add(1, std::memory_order_relaxed);
                    layerGeneration[layer] = currentFor(layer);
                    continue;
                }
                changed[layer] = true;
                unchanged = false;
            }
            if (!unchanged) scanBlocks();
        }
        // "cpu" names a CPU store in both models; a block without a generation (untracked) says
        // nothing about who wrote it.
        if ((compared || !unknownBlocks.empty()) && !keysChanged) {
            for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
                const auto first = layerBegin(layer) / 65536 - descriptor.baseAddress / 65536;
                const auto last = (layerBegin(layer) + layerBytes(layer) - 1) / 65536 - descriptor.baseAddress / 65536;
                if (!compared && std::none_of(unknownBlocks.begin() + first, unknownBlocks.begin() + last + 1, [](auto value) { return value != 0; })) continue;
                changed[layer] = std::any_of(stampedBlocks.begin() + first, stampedBlocks.begin() + last + 1, [](auto value) { return value != GuestMemory::BlockUnchanged; });
            }
            unchanged = std::none_of(changed.begin(), changed.end(), [](bool value) { return value; });
        }
        if (scoped && !keysChanged) {
            outside.assign(trackedLayers, false);
            for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
                if ((layer >= firstLayer && layer < lastLayer) || (!changed[layer] && !compared)) continue;
                outside[layer] = true;
                changed[layer] = false;
            }
            unchanged = std::none_of(changed.begin(), changed.end(), [](bool value) { return value; });
        }
        for (std::size_t k = 0; k < cpuBlocks.size(); ++k) {
            if (cpuBlocks[k] != 0 && (compared || (k < unknownBlocks.size() && unknownBlocks[k] != 0) || (tracked && generations[k] != 0))) cpuWrote = true;
        }
        // Unchanged bytes rescue an upload only when nothing else moved: with the keys changed
        // the same bytes read differently, and a changed unit holding pending results must take
        // the drop rule below (the image holds the results, `original` what the CPU wrote back).
        bool pendingChanged = false;
        for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
            if (changed[layer] && layerPending[layer]) pendingChanged = true;
        }
        if (!orderedSkipped && !unchanged && !keysChanged && !pendingChanged && (scoped ? originalHolds(scopeBegin, scopeBytes) : originalHolds(descriptor.baseAddress, static_cast<std::size_t>(guestBytes))) && equalsOriginal()) {
            unchanged = true;
            stamped = false;
            if (!scoped) outside.clear();
        }
        for (auto unit = firstLayer; unit < lastLayer; ++unit) {
            if (changed[unit] || !((layerPending[unit] && layerBeneath[unit]) || unitChangedOutsideWatch(unit))) continue;
            changed[unit] = true;
            unchanged = false;
            cpuWrote = true;
        }
        if (storesMayDiscard.load(std::memory_order_acquire)) {
            discards = discardedStores(firstLayer, lastLayer);
            for (auto unit = firstLayer; unit < lastLayer && !discards.empty(); ++unit) {
                if (discards[unit] == StoreDiscard::None) continue;
                changed[unit] = true;
                unchanged = false;
            }
        }
        direct = keys == DccKeys::Uncompressed && (HostImportFor(context, descriptor.baseAddress, static_cast<std::size_t>(guestBytes)) != nullptr || (descriptor.tileMode != TextureTileMode::kLinear && !importSegments().empty()));
        if (alias != nullptr && direct) {
            // The alias's pending units that nothing stamped since its generation (a CPU store or a
            // driver store there wins over its results, as at its own write-back) are taken from
            // its image: every one of them, since its write-back would have stamped them all. Units
            // already holding them at the same alias version stay as they are.
            const bool sameBorrow = borrowedFrom.lock() == alias && borrowedVersion == alias->version && borrowedShift == aliasShift && borrowedUnits.size() == trackedLayers;
            std::vector<std::uint8_t> aliasStamped(trackedLayers);
            const bool aliasTracked = aliasStamps(*alias, aliasShift, aliasStamped);
            borrowed.assign(trackedLayers, false);
            for (std::uint32_t theirs = 0; theirs < alias->trackedLayers; ++theirs) {
                const auto unit = aliasShift + theirs;
                if (unit >= trackedLayers) break;
                if (alias->layerPending[theirs] && (!aliasTracked || (aliasStamped[unit] != GuestMemory::BlockUnchanged && !alias->unitKeptByCpu(theirs)))) {
                    static_cast<void>(FlushPending(scopeBegin, scopeBytes, nullptr, "storage refresh", PublishScope::None));
                    return refresh(firstLayer, lastLayer, false);
                }
                if (!aliasTracked || !alias->layerPending[theirs] || aliasStamped[unit] != 0 || alias->layerGeneration[theirs] == 0 || layerPending[unit]) continue;
                if (sameBorrow && borrowedUnits[unit]) continue;
                borrowed[unit] = true;
                anyBorrowed = true;
                changed[unit] = false;
                unchanged = false;
            }
            if (!sameBorrow) {
                borrowedFrom.reset();
                borrowedUnits.clear();
            }
        }
    }
    if (orderedSkipped) {
        changed.assign(trackedLayers, true);
        unchanged = false;
        anyBorrowed = false;
        borrowed.clear();
    }
    const bool outsideChanged = std::any_of(outside.begin(), outside.end(), [](bool value) { return value; });
    if (scoped) noteLayersBehind(firstLayer, lastLayer, outside);
    else layerBehind.clear();
    if (unchanged) {
        ++Profile().storageReused;
        if (const auto hook = refreshUnchangedHookForTest.load(std::memory_order_acquire)) hook(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
        for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
            if (!outsideChanged || !outside[layer]) layerGeneration[layer] = advanceUnchanged(layer, currentFor(layer));
        }
        refreshGeneration();
        if (layerBehind.empty()) takeRefreshProof(alias != nullptr);
        if (profile) LookupOutcomes::Add(stamped ? LookupOutcomes::RefreshUnchanged : LookupOutcomes::RefreshCompared, start);
        return true;
    }
    ProofWorkTrace::Note(ProofWork::StorageUpload);
    CaptureTrace::Log("refresh image=%llx bytes=%llu generation=%llu dirty=%d keysChanged=%d cpuWrote=%d", static_cast<unsigned long long>(descriptor.baseAddress), static_cast<unsigned long long>(guestBytes), static_cast<unsigned long long>(generation), dirty, keysChanged, cpuWrote);
    // Debug aid: APS5_TRACE_UPLOAD names why a storage image is uploaded again.
    static const bool traceUpload = std::getenv("APS5_TRACE_UPLOAD") != nullptr;
    if (traceUpload) {
        const auto keys = TextureClearKeys(descriptor, guestBytes);
        std::fprintf(stderr, "[upload] 0x%llx+0x%llx %ux%u mips %u: %s (keys %s -> %s, originalValid %d, dirty %d)\n", static_cast<unsigned long long>(descriptor.baseAddress), static_cast<unsigned long long>(guestBytes), descriptor.width, descriptor.height, descriptor.mipCount, keys != uploadedKeys ? "DCC keys changed" : "guest memory changed", DccKeysName(uploadedKeys), DccKeysName(keys), originalHolds(descriptor.baseAddress, static_cast<std::size_t>(guestBytes)) ? 1 : 0, dirty ? 1 : 0);
    }
    // Changed layers with results pending: the CPU wrote this memory while GPU results were
    // pending, so as with an immediate write-back followed by the CPU write, its blocks win and the
    // results land everywhere else in those layers; the unchanged pending layers keep their
    // results on the GPU when the direct path leaves them alone, and are stored otherwise. The
    // image stays registered throughout (the store clears what it stored).
    std::vector<bool> stored(trackedLayers, false);
    bool pendingResults = false;
    bool anyStored = false;
    bool dropped = false;
    bool lost = false;
    // A unit is one 64 KiB block. When stores reached every page of it, nothing of its results is
    // stored, and the unit re-uploads from memory below. A keys change alone (the title marking the
    // surface uncompressed behind a pass) leaves unstamped units with their results, which are
    // stored first, as the layer model does; new keys that are a clear code make every result dead
    // on hardware too. Without a generation (no tracking) a unit's stamps say nothing, so it is
    // stored.
    const auto droppable = [&](std::uint32_t unit) {
        if (keysChanged && IsDccClear(keys)) return true;
        const auto begin = layerBegin(unit);
        const auto end = begin + layerBytes(unit);
        if ((unitCompared.empty() ? compared : unitCompared[unit]) || (unit < rewatchCompared.size() && rewatchCompared[unit]) || (unit < unknownBlocks.size() && unknownBlocks[unit] != 0)) return stampedBlocks.at(unit) == GuestMemory::BlockWritten;
        if (!(unitTracked.empty() ? tracked : unitTracked[unit]) || layerGeneration[unit] == 0 || unit >= stampedBlocks.size() || stampedBlocks[unit] != GuestMemory::BlockWritten) return false;
        const bool edge = begin % 65536 != 0 || end - begin != 65536;
        if (edge && !GuestMemory::StoredOver(begin, static_cast<std::size_t>(end - begin), layerGeneration[unit])) return false;
        return pagesLeftToGpu(unit, begin, end).empty();
    };
    // A clear code -> uncompressed flip on an image with results pending: an unstamped pending
    // unit's results ARE the uncompressed texels (nothing wrote its memory since), so it keeps
    // them instead of being dropped and re-read from stale guest bytes; a stamped one takes the
    // drop rule. Debug aid: APS5_KEYFLIP_DROP=1 drops as before.
    static const bool keyFlipDrop = std::getenv("APS5_KEYFLIP_DROP") != nullptr;
    static const bool traceKeys = std::getenv("APS5_TRACE_DCC_KEYS") != nullptr;
    const bool keyFlip = keysChanged && blockUnits && !keyFlipDrop && (IsDccClear(uploadedKeys) || uploadedKeys == DccKeys::ClearSingle) && keys == DccKeys::Uncompressed && stampedBlocks.size() >= trackedLayers;
    if (traceKeys && keysChanged) {
        std::size_t pendingUnits = 0, stampedUnits = 0;
        for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) {
            if (layerPending[unit]) ++pendingUnits;
            if (unit < cpuBlocks.size() && cpuBlocks[unit] != 0 && generations[unit] != 0) ++stampedUnits;
        }
        std::fprintf(stderr, "[dcc-keys] refresh 0x%llx+0x%llx keys %s -> %s (dirty %d, %zu pending units, %zu cpu-stamped units%s)\n", static_cast<unsigned long long>(descriptor.baseAddress), static_cast<unsigned long long>(guestBytes), DccKeysName(uploadedKeys), DccKeysName(keys), dirty ? 1 : 0, pendingUnits, stampedUnits, keyFlip ? ", flip keeps unstamped results" : "");
    }
    const bool selectedCpu = !direct && keys == DccKeys::Uncompressed && !cpuUploadLayers(changed).empty();
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (!layerPending[layer]) continue;
        if (keyFlip && layerGeneration[layer] != 0 && stampedBlocks[layer] != GuestMemory::BlockWritten && (discards.empty() || discards[layer] == StoreDiscard::None)) {
            changed[layer] = false;
            keyFlipKept.fetch_add(1, std::memory_order_relaxed);
            if (direct) continue;
            stored[layer] = true;
            anyStored = true;
            continue;
        }
        if (changed[layer]) {
            const auto discard = discards.empty() ? StoreDiscard::None : discards[layer];
            if (discard == StoreDiscard::None) pendingResults = true;
            if ((blockUnits && droppable(layer)) || discard == StoreDiscard::Whole) {
                CaptureTrace::Log("drop-unit image=%llx unit=%u generation=%llu stamped=%d keys=%d", static_cast<unsigned long long>(descriptor.baseAddress), layer, static_cast<unsigned long long>(layerGeneration[layer]), layer < stampedBlocks.size() && stampedBlocks[layer] != 0, static_cast<int>(keys));
                layerPending[layer] = false;
                dropped = true;
                lost = lost || !((keysChanged && IsDccClear(keys)) || discard == StoreDiscard::Whole || unitUnmapped(layer));
                continue;
            }
        } else if (direct || selectedCpu) {
            continue;
        }
        stored[layer] = true;
        anyStored = true;
    }
    if (anyStored && !keysChanged && descriptor.dccAddress != 0 && (IsDccClear(uploadedKeys) || uploadedKeys == DccKeys::ClearSingle)) stored.assign(trackedLayers, true);
    if (pendingResults) {
        static std::atomic<int> reports{0};
        if (reports.fetch_add(1) < 8) std::fprintf(stderr, "[gpu] storage image 0x%llx: guest memory changed while GPU results were pending; keeping the CPU's blocks\n", static_cast<unsigned long long>(descriptor.baseAddress));
    }
    if (lost) NoteResultWarning(ResultWarning::ImageResultsDropped);
    if (anyStored) {
        const auto previous = std::exchange(flushReason, "refresh");
        writeBackLayers(stored);
        flushReason = previous;
    } else if (dropped) {
        reconcilePending();
    }
    if (anyBorrowed) {
        NoteRefreshWork();
        uploadReason = "alias";
        borrowUnits(*alias, borrowed, aliasShift);
        for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) {
            if (borrowed[unit]) {
                layerGeneration[unit] = currentFor(unit);
                layerOriginal[unit] = false;
                cancelStoredSave(unit);
                forgetUnwatchHash(unit, 1);
            }
        }
        releaseUnheldOriginal();
        refreshGeneration();
    }
    if (std::any_of(changed.begin(), changed.end(), [](bool selected) { return selected; })) {
        NoteRefreshWork();
        uploadReason = keysChanged ? "keys" : cpuWrote ? "cpu" : generation == 0 ? "untracked" : flushed ? "flushed" : "store";
        upload(&changed);
    } else {
        uploadedKeys = keys;
    }
    return false;
}

DccKeys StorageTexture::ProvedKeys() const {
    std::optional<DccKeys> keys;
    if (descriptor.dccAddress != 0 && uploadedKeys == DccKeys::Uncompressed) keys = WaitForKeyWriters(descriptor, guestBytes);
    if (keys.has_value()) keyProof = PendingKeyProof(descriptor, guestBytes, *keys);
    else keys = ProvedClearKeys(descriptor, guestBytes, keyProof);
    if (IsDccClear(filledKeys) && *keys != filledKeys && !anyLayerPending()) filledKeys = DccKeys::Uncompressed;
    return *keys;
}

std::uint64_t StorageTexture::SinglePassMoves() {
    return singlePassMoves.load(std::memory_order_relaxed);
}

std::uint64_t StorageTexture::SlabRetiles() {
    return slabRetiles.load(std::memory_order_relaxed);
}

std::uint64_t StorageTexture::PaddingSeedCopies() {
    return paddingSeedCopies.load(std::memory_order_relaxed);
}

std::uint64_t StorageTexture::LinearImportRetiles() {
    return linearImportRetiles.load(std::memory_order_relaxed);
}

bool StorageTexture::OtherPendingOverlaps() const {
    return otherPendingOverlaps();
}

bool StorageTexture::otherPendingOverlaps() const {
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    const auto other = [&](const StorageTexture* texture) { return texture != this && texture->overlaps(descriptor.baseAddress, static_cast<std::size_t>(guestBytes)); };
    const auto owed = [&](const StorageTexture* texture) { return other(texture) && texture->pendingUnitInside(descriptor.baseAddress, static_cast<std::size_t>(guestBytes)); };
    return std::any_of(pending.textures.begin(), pending.textures.end(), owed) || std::any_of(pending.flushing.begin(), pending.flushing.end(), other);
}

bool StorageTexture::otherPendingInside(std::uint64_t address, std::size_t bytes) const {
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    const auto other = [&](const StorageTexture* texture) { return texture != this && texture->overlaps(address, bytes); };
    const auto owed = [&](const StorageTexture* texture) { return other(texture) && texture->pendingUnitInside(address, bytes); };
    return std::any_of(pending.textures.begin(), pending.textures.end(), owed) || std::any_of(pending.flushing.begin(), pending.flushing.end(), other);
}

const char* StorageTexture::RefreshObligation(std::uint32_t first, std::uint32_t count) const {
    const auto [firstLayer, lastLayer] = refreshUnits(first, count);
    const auto scoped = firstLayer != 0 || lastLayer != trackedLayers;
    {
        const auto base = scoped ? layerBegin(firstLayer) : descriptor.baseAddress;
        const auto bytes = scoped ? static_cast<std::size_t>(layerBegin(lastLayer - 1) + layerBytes(lastLayer - 1) - base) : static_cast<std::size_t>(guestBytes);
        if (otherPendingInside(base, bytes)) return "another image's pending results";
    }
    auto* recorder = Recorder::Active();
    const auto keyCount = static_cast<std::size_t>(guestBytes / 256);
    if (descriptor.dccAddress != 0 && keyCount != 0 && (recorder == nullptr || !recorder->PendingWriteOverlaps(descriptor.dccAddress, keyCount)) && ScannedDccKeys(descriptor.dccAddress, keyCount) != uploadedKeys) return "a DCC key change";
    if (storesMayDiscard.load(std::memory_order_acquire) && discardingUnits.AnyIn(firstLayer, lastLayer - firstLayer)) return "stores to guest pages that cannot keep them";
    if (original.size() != guestBytes) return nullptr;
    for (auto unit = firstLayer; unit < lastLayer; ++unit) {
        if (layerPending[unit] || !layerOriginal[unit]) continue;
        const auto begin = layerBegin(unit);
        const auto bytes = static_cast<std::size_t>(layerBytes(unit));
        if (std::memcmp(reinterpret_cast<const void*>(begin), original.data() + (begin - descriptor.baseAddress), bytes) != 0) return "guest bytes the image does not hold";
    }
    return nullptr;
}

bool StorageTexture::refreshProved() {
    if (refreshProof.generation == 0 || storesMayDiscard.load(std::memory_order_acquire)) return false;
    if (generation != refreshProof.generation || uploadedKeys != refreshProof.keys || !GuestMemory::GpuMutex().HeldByThisThread()) return false;
    const auto bytes = static_cast<std::size_t>(guestBytes);
    std::array<GuestMemory::UnchangedQuery, 2> queries{};
    std::size_t used = 0;
    if (GuestMemory::CollectWrites(descriptor.baseAddress, bytes) == 0) return false;
    queries[used++] = {descriptor.baseAddress, bytes, generation};
    if (descriptor.dccAddress != 0) {
        const auto keyCount = static_cast<std::size_t>(guestBytes / 256);
        if (keyCount == 0 || keyProof.generation != refreshProof.keyGeneration || keyProof.keys != uploadedKeys || !PendingKeyProofHolds(descriptor, guestBytes, keyProof)) return false;
        if (GuestMemory::CollectWrites(descriptor.dccAddress, keyCount) == 0) return false;
        queries[used++] = {descriptor.dccAddress, keyCount, keyProof.generation};
    }
    if (!GuestMemory::UnchangedSinceAll(std::span(queries.data(), used))) return false;
    const auto serial = PendingSerial();
    if (serial != refreshProof.pendingSerial) {
        if (otherPendingOverlaps()) return false;
        refreshProof.pendingSerial = serial;
    }
    return true;
}

void StorageTexture::takeRefreshProof(bool aliased) {
    refreshProof = {};
    if (aliased || generation == 0 || !GuestMemory::GpuMutex().HeldByThisThread()) return;
    if (descriptor.dccAddress != 0 && (keyProof.generation == 0 || keyProof.keys != uploadedKeys)) return;
    const auto serial = PendingSerial();
    if (otherPendingOverlaps()) return;
    refreshProof = {generation, serial, keyProof.generation, uploadedKeys};
}

std::uint64_t StorageTexture::RefreshesProved() {
    return refreshesProved.load(std::memory_order_relaxed);
}

std::uint64_t StorageTexture::UntrackedCompares() {
    return untrackedCompares.load(std::memory_order_relaxed);
}

std::uint64_t StorageTexture::RewatchedConfirms() {
    return rewatchedConfirms.load(std::memory_order_relaxed);
}

std::uint64_t StorageTexture::GuestSnapshots() {
    return guestSnapshots.load(std::memory_order_relaxed);
}

bool StorageTexture::ServesKeysAt(std::uint64_t dccAddress, bool alphaOnMsb) const {
    if (dccAddress == 0 || (dccAddress == descriptor.dccAddress && alphaOnMsb == descriptor.dccAlphaOnMsb)) return true;
    const bool locked = GuestMemory::GpuMutex().HeldByThisThread();
    const auto readFollowed = [&] {
        DccKeyProof unlocked;
        return ProvedClearKeys(descriptor, guestBytes, locked ? keyProof : unlocked);
    };
    if (dccAddress == descriptor.dccAddress) {
        ClearLayout layout{};
        if (!ClearLayoutFor(storageFormat, layout) || layout.channels != 1) return true;
        const auto independent = [](DccKeys keys) { return keys != DccKeys::Clear0001 && keys != DccKeys::Clear1110; };
        return independent(uploadedKeys) && independent(filledKeys) && independent(readFollowed());
    }
    const auto readNamed = [&] {
        auto named = descriptor;
        named.dccAddress = dccAddress;
        DccKeyProof unlocked;
        if (!locked) return ProvedClearKeys(named, guestBytes, unlocked);
        auto slot = std::find_if(foreignKeyProofs.begin(), foreignKeyProofs.end(), [&](const ForeignKeyProof& entry) { return entry.dccAddress == dccAddress; });
        if (slot == foreignKeyProofs.end()) {
            slot = foreignKeyProofs.begin() + nextForeignKeyProof++ % foreignKeyProofs.size();
            *slot = ForeignKeyProof{dccAddress, {}};
        }
        return ProvedClearKeys(named, guestBytes, slot->proof);
    };
    return KeysServeSurface(descriptor.dccAddress, uploadedKeys, filledKeys, dccAddress, readFollowed, readNamed);
}

std::array<std::pair<std::uint64_t, std::uint64_t>, 2> StorageTexture::KeySpansServing(std::uint64_t dccAddress) const {
    const auto span = [&](std::uint64_t address) { return address != 0 ? std::pair<std::uint64_t, std::uint64_t>{address, address + DccKeyBytes(guestBytes)} : std::pair<std::uint64_t, std::uint64_t>{}; };
    return {span(descriptor.dccAddress), span(dccAddress != descriptor.dccAddress ? dccAddress : 0)};
}

namespace {

// Debug aid (APS5_TRACE_DCC_KEYS=1): who stores uncompressed keys over a surface (recommendation
// 2's tracer): the write-back path, the surface and its key range.
void traceKeyStore(const char* path, const GuestTextureResource& descriptor, std::uint64_t guestBytes) {
    static const bool trace = std::getenv("APS5_TRACE_DCC_KEYS") != nullptr;
    if (!trace || descriptor.dccAddress == 0) return;
    const auto packet = GuestMemory::CurrentPacket();
    std::fprintf(stderr, "[dcc-keys] uncompressed store by %s (%s) for surface 0x%llx+0x%llx: keys 0x%llx+0x%llx (packet 0x%x queue 0x%x)\n", path, flushReason != nullptr ? flushReason : "?", static_cast<unsigned long long>(descriptor.baseAddress), static_cast<unsigned long long>(guestBytes), static_cast<unsigned long long>(descriptor.dccAddress), static_cast<unsigned long long>(DccKeyCount(descriptor, guestBytes)), packet.opcode, packet.queue);
}

}

void StorageTexture::captureGuestBytes(const std::vector<bool>* layers, bool keepWritten) {
    guestSnapshots.fetch_add(1, std::memory_order_relaxed);
    std::vector<bool> selected(trackedLayers, true);
    if (layers != nullptr) selected = *layers;
    const auto runs = unitRuns(selected);
    for (const auto& [begin, end] : runs) GuestMemory::FlushGpuWrites(descriptor.baseAddress + begin, static_cast<std::size_t>(end - begin));
    original.resize(static_cast<std::size_t>(guestBytes));
    comparedRanges = {};
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (!selected[layer]) continue;
        const auto offset = static_cast<std::size_t>(layerBegin(layer) - descriptor.baseAddress);
        GuestMemory::ReadCommittedUnsynced(layerBegin(layer), std::span(original).subspan(offset, static_cast<std::size_t>(layerBytes(layer))));
    }
    if (keepWritten) {
        for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
            if (!selected[layer] || layerGeneration[layer] == 0) continue;
            GuestMemory::CollectWritesUncached(layerBegin(layer), static_cast<std::size_t>(layerBytes(layer)));
            keepWrittenSince(layer);
        }
    }
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (!selected[layer]) continue;
        if (!keepWritten) forgetKeptAtUnwatch(layer);
        layerOriginal[layer] = true;
        cancelStoredSave(layer);
    }
}

bool StorageTexture::guestBytesStillHeld() const {
    const auto bytes = static_cast<std::size_t>(guestBytes);
    if (original.size() != bytes || !originalHolds(descriptor.baseAddress, bytes)) return false;
    if (std::any_of(savedTicket.begin(), savedTicket.end(), [](std::uint64_t ticket) { return ticket != 0; })) return false;
    for (const auto& [from, unitGeneration] : keptAtUnwatch) {
        if (keptAtUnwatchHolds(from, static_cast<std::uint32_t>((from - descriptor.baseAddress) / trackedLayerBytes))) return false;
    }
    constexpr std::uint64_t blockBytes = 65536;
    std::vector<std::uint8_t> blocks(static_cast<std::size_t>((descriptor.baseAddress + guestBytes - 1) / blockBytes - descriptor.baseAddress / blockBytes + 1));
    if (!compareUntracked(descriptor.baseAddress, bytes, blocks, true)) return false;
    return std::all_of(blocks.begin(), blocks.end(), [](std::uint8_t block) { return block == GuestMemory::BlockUnchanged; });
}

namespace {

using GuestRanges = std::vector<std::pair<std::uint64_t, std::uint64_t>>;

void appendRange(GuestRanges& ranges, std::uint64_t from, std::uint64_t to) {
    if (!ranges.empty() && ranges.back().second == from) ranges.back().second = to;
    else ranges.emplace_back(from, to);
}

void appendRanges(GuestRanges& ranges, const GuestRanges& more) {
    for (const auto& [from, to] : more) appendRange(ranges, from, to);
}

GuestRanges storedPages(const GuestRanges& ranges, std::uint64_t generation) {
    constexpr std::uint64_t page = GuestMemory::DigestPageBytes;
    GuestRanges stored;
    for (const auto& [from, to] : ranges) {
        for (auto at = from; at < to;) {
            const auto stop = std::min(to, (at / page + 1) * page);
            if (GuestMemory::StoredOver(at, static_cast<std::size_t>(stop - at), generation)) appendRange(stored, at, stop);
            at = stop;
        }
    }
    return stored;
}

GuestRanges outsideOf(const GuestRanges& ranges, const GuestRanges& removed) {
    GuestRanges outside;
    std::size_t next = 0;
    for (const auto& [from, to] : ranges) {
        auto at = from;
        while (next < removed.size() && removed[next].second <= at) ++next;
        for (auto index = next; index < removed.size() && removed[index].first < to; ++index) {
            if (at < removed[index].first) appendRange(outside, at, removed[index].first);
            at = std::max(at, removed[index].second);
        }
        if (at < to) appendRange(outside, at, to);
    }
    return outside;
}

}

bool StorageTexture::keepWrittenSince(std::uint32_t unit) {
    constexpr std::uint64_t block = 65536;
    const auto begin = layerBegin(unit);
    const auto end = begin + layerBytes(unit);
    const auto spanBegin = begin & ~(block - 1);
    const auto spanBlocks = static_cast<std::size_t>((end - spanBegin + block - 1) / block);
    std::vector<std::uint64_t> generations(spanBlocks);
    for (std::size_t k = 0; k < spanBlocks; ++k) generations[k] = unitBlockGeneration(unit, spanBegin + k * block);
    std::vector<std::uint8_t> changedBlocks(spanBlocks);
    if (!GuestMemory::ChangedBlocks(begin, static_cast<std::size_t>(end - begin), generations, changedBlocks)) return false;
    forgetKeptAtUnwatch(unit);
    for (auto at = spanBegin; at < end; at += block) {
        const auto from = std::max(at, begin);
        const auto to = std::min(at + block, end);
        if (changedBlocks[static_cast<std::size_t>((at - spanBegin) / block)] == GuestMemory::BlockWritten && storedOverByCpu(unit, from, to)) keptAtUnwatch.emplace(from, layerGeneration[unit]);
    }
    return true;
}

constexpr std::uint64_t GenerationBaselineBytes = 1ull << 20;

std::array<std::uint64_t, 2> StorageTexture::unitContentHash(std::uint32_t unit) const {
    constexpr std::size_t chunkBytes = 65536;
    std::array<std::uint64_t, 2> hash{0x5eed7e0d00000001ull, 0x5eed7e0d00000002ull};
    const auto begin = layerBegin(unit);
    const auto bytes = static_cast<std::size_t>(layerBytes(unit));
    std::vector<std::byte> chunk(std::min(chunkBytes, bytes));
    for (std::size_t at = 0; at < bytes; at += chunkBytes) {
        const auto part = std::span<std::byte>(chunk).first(std::min(chunkBytes, bytes - at));
        GuestMemory::ReadCommittedUnsynced(begin + at, part);
        hash[0] = ShaderRecompiler::HashBytes(part, hash[0]);
        hash[1] = ShaderRecompiler::HashBytes(part, hash[1]);
    }
    if (hash[0] == 0 && hash[1] == 0) hash[0] = 1;
    return hash;
}

void StorageTexture::hashBeforeUnwatch(std::uint64_t address, std::size_t bytes, bool proven) {
    if (released || unwatchHash.size() != trackedLayers || baselineHeld()) return;
    for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) {
        const auto begin = layerBegin(unit);
        const auto unitBytes = static_cast<std::size_t>(layerBytes(unit));
        if (begin >= address + bytes || address >= begin + unitBytes || layerGeneration[unit] == 0) continue;
        const auto skip = [&](BaselineMiss miss) {
            unwatchHash[unit].skipped = miss;
            unwatchHash[unit].skippedGeneration = layerGeneration[unit];
        };
        if (layerPending[unit] || layerOriginal[unit] || savedTicket[unit] != 0) {
            skip(BaselineMiss::UnwatchWhileSaved);
            continue;
        }
        if (!proven || GuestMemory::CollectWritesUncached(begin, unitBytes) == 0) {
            skip(BaselineMiss::UnwatchUnproven);
            continue;
        }
        if (!GuestMemory::UnchangedSince(begin, unitBytes, layerGeneration[unit])) {
            skip(BaselineMiss::UnwatchSawCpuWrites);
            continue;
        }
        unwatchHash[unit] = {unitContentHash(unit), layerGeneration[unit]};
    }
}

bool StorageTexture::matchesBaseline(std::uint32_t unit, std::uint64_t from, std::uint64_t to) const {
    const auto begin = layerBegin(unit);
    const auto end = begin + layerBytes(unit);
    constexpr auto page = GuestMemory::DigestPageBytes;
    if (from >= to || from < begin || to > end || (from != begin && from % page != 0) || (to != end && to % page != 0)) return false;
    const auto offset = static_cast<std::size_t>(from / page - begin / page);
    const auto bytes = static_cast<std::size_t>(to - from);
    const auto digests = std::span<const std::uint64_t>(baselineDigests[unit]).subspan(offset, GuestMemory::DigestPages(from, bytes));
    return GuestMemory::EqualsCommittedDigestsUnsynced(from, bytes, digests);
}

void StorageTexture::readBaseline(std::uint32_t unit) {
    std::vector<std::byte> bytes(static_cast<std::size_t>(layerBytes(unit)));
    GuestMemory::ReadCommittedUnsynced(layerBegin(unit), bytes);
    GuestMemory::PageDigests(layerBegin(unit), bytes, baselineDigests[unit]);
    baselineDue[unit] = false;
}

void StorageTexture::rebaseBeforeUnwatch(std::uint64_t address, std::size_t bytes, bool proven) {
    if (released || !proven || !anyBaselineDue.load(std::memory_order_relaxed) || !baselineHeld()) return;
    std::vector<std::byte> copy;
    for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) {
        if (!baselineDue[unit]) continue;
        const auto begin = layerBegin(unit);
        const auto unitBytes = static_cast<std::size_t>(layerBytes(unit));
        if (begin >= address + bytes || address >= begin + unitBytes) continue;
        if (layerPending[unit] || layerOriginal[unit] || savedTicket[unit] != 0 || layerGeneration[unit] == 0 || rebaseTicket[unit] != 0) continue;
        if (AnyShadowedOverlaps(begin, unitBytes)) PublishShadow(begin, unitBytes, PublishScope::Whole, PublishReason::Hook);
        if (AnyShadowedOverlaps(begin, unitBytes)) continue;
        auto* recorder = recorderFor(context);
        const bool deferred = recorder != nullptr && (!recorder->Idle() || Recorder::InCompletion());
        if (!deferred) {
            copy.resize(unitBytes);
            GuestMemory::ReadCommittedUnsynced(begin, copy);
        }
        if (GuestMemory::CollectWritesUncached(begin, unitBytes) == 0 || !GuestMemory::UnchangedSince(begin, unitBytes, layerGeneration[unit])) continue;
        if (deferred) {
            const auto ticket = ++lastRebaseTicket;
            rebaseTicket[unit] = ticket;
            recorder->OnComplete([texture = weak_from_this(), ticket, unit] {
                if (auto alive = texture.lock()) alive->applyRebase(ticket, unit);
            });
            continue;
        }
        GuestMemory::PageDigests(begin, copy, baselineDigests[unit]);
        baselineDue[unit] = false;
    }
    anyBaselineDue.store(std::find(baselineDue.begin(), baselineDue.end(), true) != baselineDue.end(), std::memory_order_relaxed);
}

void StorageTexture::applyRebase(std::uint64_t ticket, std::uint32_t unit) {
    if (rebaseTicket[unit] != ticket) return;
    rebaseTicket[unit] = 0;
    if (baselineHeld()) readBaseline(unit);
}

void StorageTexture::awaitRebase(std::uint32_t unit) {
    if (rebaseTicket[unit] == 0) return;
    auto* recorder = recorderFor(context);
    if (recorder == nullptr) recorder = context.recorder;
    Require(recorder != nullptr, "a storage image's baseline is due after a store in flight without a recorder");
    recorder->SyncThrough(layerBegin(unit), static_cast<std::size_t>(layerBytes(unit)));
    if (rebaseTicket[unit] != 0) recorder->Sync();
}

void StorageTexture::forgetUnwatchHash(std::uint32_t first, std::uint32_t count) {
    for (auto unit = first; unit < first + count && unit < unwatchHash.size(); ++unit) unwatchHash[unit] = {};
}

const char* StorageTexture::BaselineMissText(BaselineMiss miss) {
    switch (miss) {
    case BaselineMiss::None:
        return "no cause was recorded";
    case BaselineMiss::LeftWatchWhilePending:
        return "its results became pending while its range was watched, and its bytes were not saved when the range left the watch";
    case BaselineMiss::SaveInFlight:
        return "a save of its bytes was in flight when its results became pending, and it did not complete";
    case BaselineMiss::SavedBytesDropped:
        return "its saved bytes were dropped while its results were pending";
    case BaselineMiss::NoUploadCopy:
        return "no copy of its bytes was taken at its upload";
    case BaselineMiss::UploadCopyDiffers:
        return "its bytes differ from the copy taken at its upload";
    case BaselineMiss::NoUnwatchHash:
        return "no hash of its bytes was taken for its current generation: its range left the watch without the unwatch hook, or its generation changed after the hash";
    case BaselineMiss::UnwatchUnproven:
        return "its range left the watch through the unwatch hook without its CPU writes proven (a failed collect or import page walk)";
    case BaselineMiss::UnwatchSawCpuWrites:
        return "the write watch saw CPU writes to it after its generation, before its range left the watch";
    case BaselineMiss::UnwatchWhileSaved:
        return "it had pending results or saved bytes when its range left the watch, so the unwatch hook did not hash it";
    case BaselineMiss::HashDiffers:
        return "its bytes no longer match the hash taken when its range left the watch";
    }
    throw std::runtime_error("AGC graphics: an unknown cause for a storage image unit without saved guest bytes");
}

StorageTexture::BaselineMiss StorageTexture::baselineMiss(std::uint32_t unit) const {
    if (baselineHeld()) {
        if (baselineDue[unit]) return BaselineMiss::NoUploadCopy;
        return matchesBaseline(unit, layerBegin(unit), layerBegin(unit) + layerBytes(unit)) ? BaselineMiss::None : BaselineMiss::UploadCopyDiffers;
    }
    if (guestBytes <= GenerationBaselineBytes) return BaselineMiss::NoUploadCopy;
    if (unwatchHash.size() != trackedLayers) return BaselineMiss::NoUnwatchHash;
    const auto& entry = unwatchHash[unit];
    if (entry.generation != 0 && entry.generation == layerGeneration[unit]) return unitContentHash(unit) == entry.hash ? BaselineMiss::None : BaselineMiss::HashDiffers;
    if (entry.skipped != BaselineMiss::None && entry.skippedGeneration == layerGeneration[unit]) return entry.skipped;
    return BaselineMiss::NoUnwatchHash;
}

namespace {

std::vector<std::pair<std::uint64_t, std::uint64_t>> guestWritableRanges(std::uint64_t address, std::size_t bytes) {
#if defined(__linux__) || defined(_WIN32)
    std::vector<std::pair<std::uint64_t, std::uint64_t>> trapped;
    GuestWriteWatch::GuestWriteWatchReadTraps_nid_postfix(static_cast<std::uintptr_t>(address), bytes, +[](void* context, std::uintptr_t begin, std::uintptr_t end) { static_cast<std::vector<std::pair<std::uint64_t, std::uint64_t>>*>(context)->emplace_back(begin, end); }, &trapped);
    auto ranges = GuestMemory::CommittedRanges(address, bytes, true);
    if (trapped.empty()) return ranges;
    for (const auto& [begin, end] : trapped) {
        const auto low = std::max(begin, address);
        const auto high = std::min(end, address + bytes);
        if (low < high) ranges.emplace_back(low, high);
    }
    std::sort(ranges.begin(), ranges.end());
    std::vector<std::pair<std::uint64_t, std::uint64_t>> merged;
    for (const auto& range : ranges) {
        if (!merged.empty() && range.first <= merged.back().second) merged.back().second = std::max(merged.back().second, range.second);
        else merged.push_back(range);
    }
    return merged;
#else
    return GuestMemory::CommittedRanges(address, bytes, true);
#endif
}

}

std::uint64_t StorageTexture::writableBytes(std::span<const std::pair<std::uint64_t, std::uint64_t>> writable, std::uint32_t unit) const {
    const auto from = layerBegin(unit);
    const auto to = from + layerBytes(unit);
    std::uint64_t kept = 0;
    for (const auto& [begin, end] : writable) {
        const auto low = std::max(from, begin);
        const auto high = std::min(to, end);
        if (low < high) kept += high - low;
    }
    return kept;
}

std::vector<StorageTexture::StoreDiscard> StorageTexture::discardedStores(std::uint32_t first, std::uint32_t last) const {
    if (first >= last || !discardingUnits.AnyIn(first, last - first)) return {};
    const auto begin = layerBegin(first);
    const auto kept = withoutDiscarded(guestWritableRanges(begin, static_cast<std::size_t>(layerBegin(last - 1) + layerBytes(last - 1) - begin)));
    std::vector<StoreDiscard> discards(trackedLayers, StoreDiscard::None);
    for (auto unit = first; unit < last; ++unit) {
        if (discardingUnits[unit]) discards[unit] = writableBytes(kept, unit) == 0 ? StoreDiscard::Whole : StoreDiscard::Partial;
    }
    return discards;
}

void StorageTexture::noteDiscarded(std::uint32_t unit, std::span<const std::pair<std::uint64_t, std::uint64_t>> writable) {
    auto at = layerBegin(unit);
    const auto end = at + layerBytes(unit);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> missing;
    for (const auto& [begin, stop] : writable) {
        if (stop <= at || begin >= end) continue;
        if (begin > at) missing.emplace_back(at, begin);
        at = std::max(at, stop);
    }
    if (at < end) missing.emplace_back(at, end);
    missing.insert(missing.end(), discardedRanges.begin(), discardedRanges.end());
    std::sort(missing.begin(), missing.end());
    discardedRanges.clear();
    for (const auto& range : missing) {
        if (!discardedRanges.empty() && range.first <= discardedRanges.back().second) discardedRanges.back().second = std::max(discardedRanges.back().second, range.second);
        else discardedRanges.push_back(range);
    }
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> StorageTexture::withoutDiscarded(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) const {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> kept;
    for (auto [begin, end] : ranges) {
        for (const auto& [from, to] : discardedRanges) {
            if (to <= begin || from >= end) continue;
            if (from > begin) kept.emplace_back(begin, from);
            begin = std::max(begin, to);
            if (begin >= end) break;
        }
        if (begin < end) kept.emplace_back(begin, end);
    }
    return kept;
}

void StorageTexture::settleDiscarded(std::span<const std::uint32_t> units) {
    for (const auto unit : units) {
        const auto begin = layerBegin(unit);
        const auto end = begin + layerBytes(unit);
        std::vector<std::pair<std::uint64_t, std::uint64_t>> kept;
        for (const auto& [from, to] : discardedRanges) {
            if (to <= begin || from >= end) {
                kept.emplace_back(from, to);
                continue;
            }
            if (from < begin) kept.emplace_back(from, begin);
            if (to > end) kept.emplace_back(end, to);
        }
        discardedRanges = std::move(kept);
        discardingUnits[unit] = false;
    }
    if (discardingUnits.Any()) return;
    discardedRanges.clear();
    storesMayDiscard.store(false, std::memory_order_release);
}

bool StorageTexture::unitChangedOutsideWatch(std::uint32_t unit) const {
    if (released || unit >= trackedLayers) return false;
    if (layerPending[unit] || rebaseTicket[unit] != 0 || savedTicket[unit] != 0) return false;
    const bool held = layerOriginal[unit] && original.size() == guestBytes;
    if (!held && (!baselineHeld() || layerGeneration[unit] == 0)) return false;
    const auto begin = layerBegin(unit);
    const auto bytes = static_cast<std::size_t>(layerBytes(unit));
    if (GuestMemory::Watched(begin, bytes)) return false;
    const auto offset = static_cast<std::size_t>(begin - descriptor.baseAddress);
    if (held) return !GuestMemory::EqualsCommittedUnsynced(begin, std::span<const std::byte>(original).subspan(offset, bytes));
    if (baselineDue[unit]) return true;
    return !matchesBaseline(unit, begin, begin + bytes);
}

bool StorageTexture::ChangedOutsideWatch() const {
    if (released || (!baselineHeld() && original.size() != guestBytes)) return false;
    for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) {
        if (unitChangedOutsideWatch(unit)) return true;
    }
    return false;
}

bool StorageTexture::originalHolds(std::uint64_t address, std::size_t bytes) const {
    for (auto layer = (address - descriptor.baseAddress) / trackedLayerBytes; layer < trackedLayers && layer * trackedLayerBytes < address - descriptor.baseAddress + bytes; ++layer) {
        if (!layerOriginal[static_cast<std::size_t>(layer)]) return false;
    }
    return true;
}

StorageTexture::RewatchProof StorageTexture::rewatchProof(std::uint64_t begin, std::uint64_t end, bool queried) const {
    if (end <= begin) return RewatchProof::None;
    const auto bytes = static_cast<std::size_t>(end - begin);
    const auto firstUnit = static_cast<std::uint32_t>((begin - descriptor.baseAddress) / trackedLayerBytes);
    bool ungenerated = false;
    auto since = std::numeric_limits<std::uint64_t>::max();
    for (auto unit = firstUnit; unit < trackedLayers && layerBegin(unit) < end; ++unit) {
        if (unit < savedTicket.size() && savedTicket[unit] != 0) return RewatchProof::None;
        if (layerGeneration[unit] == 0) ungenerated = true;
        else since = std::min(since, layerGeneration[unit]);
    }
    const bool copy = original.size() == guestBytes && originalHolds(begin, bytes);
    if (ungenerated ? !copy : since == std::numeric_limits<std::uint64_t>::max()) return RewatchProof::None;
    if (!queried && !(ungenerated ? GuestMemory::Rewatched(begin, bytes) : GuestMemory::OnlyRewatchedSince(begin, bytes, since))) return RewatchProof::None;
    struct Exempt {
        const StorageTexture* previous;
        ~Exempt() { Refreshing::Set(previous); }
    } exempt{Refreshing::Get()};
    Refreshing::Set(this);
    GuestMemory::FlushGpuWrites(begin, bytes);
    if (copy && originalHolds(begin, bytes)) {
        if (GuestMemory::EqualsCommittedUnsynced(begin, std::span<const std::byte>(original).subspan(static_cast<std::size_t>(begin - descriptor.baseAddress), bytes))) return RewatchProof::Unchanged;
        return ungenerated ? RewatchProof::Changed : RewatchProof::None;
    }
    if (ungenerated) return RewatchProof::None;
    for (auto unit = firstUnit; unit < trackedLayers && layerBegin(unit) < end; ++unit) {
        if (baselineMiss(unit) != BaselineMiss::None) return RewatchProof::None;
    }
    return RewatchProof::Unchanged;
}

void StorageTexture::confirmRewatched(std::uint64_t spanBegin, std::span<std::uint8_t> stamped, std::span<std::uint8_t> cpu, std::vector<bool>* comparedUnits) const {
    constexpr std::uint64_t block = 65536;
    if (stamped.empty() || std::all_of(stamped.begin(), stamped.end(), [](std::uint8_t entry) { return entry == GuestMemory::BlockUnchanged; })) return;
    std::vector<std::uint64_t> since(stamped.size(), std::numeric_limits<std::uint64_t>::max());
    for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) {
        const auto unitEnd = layerBegin(unit) + layerBytes(unit);
        if (unitEnd <= spanBegin) continue;
        for (auto at = std::max(spanBegin, layerBegin(unit) & ~(block - 1)); at < unitEnd; at += block) {
            const auto k = static_cast<std::size_t>((at - spanBegin) / block);
            if (k >= since.size()) break;
            since[k] = std::min(since[k], layerGeneration[unit]);
        }
    }
    std::vector<std::uint8_t> rewatched(stamped.size(), 0);
    GuestMemory::RewatchedBlocks(spanBegin, stamped.size() * block, since, rewatched);
    for (std::size_t k = 0; k < stamped.size(); ++k) {
        if (stamped[k] == GuestMemory::BlockUnchanged || rewatched[k] == 0) continue;
        const auto begin = std::max(descriptor.baseAddress, spanBegin + k * block);
        const auto end = std::min(descriptor.baseAddress + guestBytes, spanBegin + (k + 1) * block);
        if (end <= begin) continue;
        const auto proof = rewatchProof(begin, end, true);
        if (proof == RewatchProof::Changed && comparedUnits != nullptr) {
            if (comparedUnits->empty()) comparedUnits->assign(trackedLayers, false);
            for (auto unit = static_cast<std::uint32_t>((begin - descriptor.baseAddress) / trackedLayerBytes); unit < trackedLayers && unit < comparedUnits->size() && layerBegin(unit) < end; ++unit) (*comparedUnits)[unit] = true;
        }
        if (proof != RewatchProof::Unchanged) continue;
        stamped[k] = GuestMemory::BlockUnchanged;
        if (k < cpu.size()) cpu[k] = 0;
        rewatchedConfirms.fetch_add(1, std::memory_order_relaxed);
    }
}

bool StorageTexture::compareUntracked(std::uint64_t address, std::size_t bytes, std::span<std::uint8_t> changed, bool memoize) const {
    if (!originalHolds(address, bytes)) return false;
    struct Exempt {
        const StorageTexture* previous;
        ~Exempt() { Refreshing::Set(previous); }
    } exempt{Refreshing::Get()};
    Refreshing::Set(this);
    Require(address >= descriptor.baseAddress && bytes <= guestBytes && address - descriptor.baseAddress <= guestBytes - bytes, "texture comparison exceeds its snapshot");
    Require(original.size() == guestBytes, "texture comparison has no complete snapshot");
    GuestMemory::FlushGpuWrites(address, bytes);
    if (!originalHolds(address, bytes)) return false;
    constexpr std::uint64_t blockBytes = 65536;
    const auto end = address + bytes;
    const auto first = address / blockBytes;
    Require(changed.size() == (end - 1) / blockBytes - first + 1, "texture comparison block count differs");
    const auto* recorder = Recorder::Active();
    const auto epoch = GuestMemory::CollectEpoch();
    const auto hint = memoize && epoch != 0 ? GuestMemory::UntrackedHint(address, bytes) : 0;
    const bool forgetting = (GuestMemory::ForgetSerial() & 1u) != 0;
    const std::array<std::uint64_t, 5> stamp{hint != 0, hint != 0 ? hint : epoch, GuestMemory::NewestStamp(address, bytes), GuestMemory::ForgetStamp(address, bytes), recorder != nullptr ? recorder->NewestWriteNote(address, bytes) : 0};
    const bool cacheable = memoize && epoch != 0 && !forgetting;
    if (cacheable && std::any_of(comparedRanges.begin(), comparedRanges.end(), [&](const ComparedRange& entry) { return entry.address == address && entry.bytes == bytes && entry.stamp == stamp; })) {
        std::fill(changed.begin(), changed.end(), GuestMemory::BlockUnchanged);
        return true;
    }
    untrackedCompares.fetch_add(1, std::memory_order_relaxed);
    const auto saved = std::span(original).subspan(static_cast<std::size_t>(address - descriptor.baseAddress), bytes);
    if (GuestMemory::EqualsCommittedUnsynced(address, saved)) {
        std::fill(changed.begin(), changed.end(), GuestMemory::BlockUnchanged);
        if (cacheable) {
            auto found = std::find_if(comparedRanges.begin(), comparedRanges.end(), [&](const ComparedRange& entry) { return entry.address == address && entry.bytes == bytes; });
            if (found == comparedRanges.end()) found = comparedRanges.begin() + nextComparedRange++ % comparedRanges.size();
            *found = {address, bytes, stamp};
        }
        return true;
    }
    comparedRanges = {};
    for (std::size_t index = 0; index < changed.size(); ++index) {
        const auto begin = std::max(address, (first + index) * blockBytes);
        const auto stop = std::min(end, (first + index + 1) * blockBytes);
        const auto saved = std::span(original).subspan(static_cast<std::size_t>(begin - descriptor.baseAddress), static_cast<std::size_t>(stop - begin));
        changed[index] = GuestMemory::EqualsCommittedUnsynced(begin, saved) ? GuestMemory::BlockUnchanged : GuestMemory::BlockWritten;
    }
    return true;
}

bool StorageTexture::singleBlocksDetilable() const {
    if (!SingleKeysReadable(descriptor)) return false;
    const auto elementBytes = BytesPerElement(descriptor.format);
    for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
        for (std::uint32_t level = 0; level < mips.size(); ++level) {
            if (!geometry.HasLayer(level, layer)) continue;
            const auto& mip = mips[level];
            if (geometry.GuestOffset(layer, mip) % 256u != 0) return false;
            if (!TextureDetiler::MovesWholeMip(context, descriptor.tileMode, elementBytes, mip, geometry.thick)) return false;
            if (descriptor.tileMode == TextureTileMode::kLinear && mip.pitchBytes % 256u != 0) return false;
            if (blockUnits && !mip.tail && ThinBlockLayout(MipTileMode(descriptor.tileMode, mip), elementBytes)[0] % 256u != 0) return false;
        }
    }
    return true;
}

bool StorageKeyClearColor(VkFormat format, std::uint32_t guestFormat, DccKeys keys, bool alphaOnMsb, VkClearColorValue& clear) {
    if (!ClearColorFor(format, guestFormat, alphaOnMsb, keys, clear)) return false;
    if (alphaOnMsb && (keys == DccKeys::Clear0001 || keys == DccKeys::Clear1110)) {
        ClearLayout layout{};
        if (ClearLayoutFor(format, layout) && layout.channels == 1) clear.float32[0] = clear.float32[3];
    }
    return true;
}

bool SingleKeyColorFor(const GuestTextureResource& resource, std::uint64_t guestBytes, std::uint64_t collected, DccSingleProof& proof, VkFormat format, DccKeys keys, VkClearColorValue& clear) {
    if (keys != DccKeys::ClearSingle || !ProvedSingleUniform(resource, guestBytes, collected, proof)) return false;
    const auto elementBytes = BytesPerElement(resource.format);
    if (elementBytes == 0 || elementBytes > sizeof(std::uint32_t) * 4 || sizeof(std::uint32_t) * 4 % elementBytes != 0) return false;
    std::uint32_t pattern[4]{};
    auto* bytes = reinterpret_cast<std::byte*>(pattern);
    if (!ReadSingleElement(resource, std::span(bytes, elementBytes))) return false;
    for (std::size_t at = elementBytes; at < sizeof(pattern); at += elementBytes) std::memcpy(bytes + at, bytes, elementBytes);
    return FillClearColor(format, elementBytes, pattern, clear);
}

std::vector<bool> StorageTexture::cpuUploadLayers(const std::vector<bool>& units) const {
    if (descriptor.dimension != TextureDimension::k2DArray || descriptor.mipCount != 1 || descriptor.dccAddress != 0 || IsBlockCompressed(descriptor.format) || geometry.thick || arrayLayers <= 1 || geometry.imageLayers != arrayLayers || trackedLayerBytes == 0 || units.size() != trackedLayers) return {};
    std::vector<bool> selected(arrayLayers, false);
    for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
        const auto begin = geometry.GuestLayerOffset(layer);
        const auto end = begin + geometry.layerBytes;
        if (end <= begin || end > guestBytes || begin % trackedLayerBytes != 0 || (end % trackedLayerBytes != 0 && end != guestBytes)) return {};
        const auto first = static_cast<std::uint32_t>(begin / trackedLayerBytes);
        const auto last = static_cast<std::uint32_t>((end + trackedLayerBytes - 1) / trackedLayerBytes);
        if (first >= last || last > trackedLayers) return {};
        selected[layer] = units[first];
        for (auto unit = first + 1; unit < last; ++unit) {
            if (units[unit] != selected[layer]) return {};
        }
    }
    if (std::none_of(selected.begin(), selected.end(), [](bool value) { return value; }) || std::all_of(selected.begin(), selected.end(), [](bool value) { return value; })) return {};
    return selected;
}

void StorageTexture::upload(const std::vector<bool>* layers) {
    const bool profile = LookupOutcomes::Profiled();
    const auto start = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    CompletePendingCpuWrites(context, descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    if (descriptor.dccAddress != 0) CompletePendingCpuWrites(context, descriptor.dccAddress, DccKeyBytes(guestBytes));
    CaptureTrace::Log("upload image=%llx bytes=%llu generation=%llu reason=%s partial=%d", static_cast<unsigned long long>(descriptor.baseAddress), static_cast<unsigned long long>(guestBytes), static_cast<unsigned long long>(generation), uploadReason, layers != nullptr);
    const auto elementBytes = BytesPerElement(descriptor.format);
    const auto linearBytes = sliceLinearBytes * arrayLayers;
    if (layers != nullptr && ((!blockUnits && trackedLayers != arrayLayers) || std::all_of(layers->begin(), layers->end(), [](bool selected) { return selected; }))) layers = nullptr;
    GuestMemory::MaterializeKnownZero(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    auto now = GuestMemory::CollectWrites(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    const auto stampLayers = [&](bool selectedOnly) {
        const bool whole = !selectedOnly || layers == nullptr;
        std::vector<std::byte> read;
        if (guestBytes > GenerationBaselineBytes) baselineDigests.clear();
        else if (whole && !baselineHeld()) {
            std::vector<std::vector<std::uint64_t>> digests(trackedLayers);
            read.resize(static_cast<std::size_t>(trackedLayerBytes));
            for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
                GuestMemory::PageDigests(layerBegin(layer), std::span<const std::byte>(read).first(static_cast<std::size_t>(layerBytes(layer))), digests[layer]);
            }
            baselineDigests = std::move(digests);
        }
        bool unsettled = false;
        std::vector<std::uint32_t> settled;
        for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
            if (!whole && !(*layers)[layer]) continue;
            if (discardingUnits[layer]) settled.push_back(layer);
            baselineDue[layer] = false;
            rebaseTicket[layer] = 0;
            forgetKeptAtUnwatch(layer);
            layerGeneration[layer] = collectedLayerGeneration(layer, now);
            if (!baselineHeld()) continue;
            if (unitSettled(layer)) {
                read.resize(static_cast<std::size_t>(layerBytes(layer)));
                GuestMemory::ReadCommitted(layerBegin(layer), read);
                GuestMemory::PageDigests(layerBegin(layer), read, baselineDigests[layer]);
            } else {
                baselineDue[layer] = true;
                unsettled = true;
            }
        }
        if (unsettled) anyBaselineDue.store(true, std::memory_order_relaxed);
        if (!settled.empty()) settleDiscarded(settled);
        refreshGeneration();
    };
    uploadedKeys = ProvedClearKeys(descriptor, guestBytes, keyProof);
    filledKeys = DccKeys::Uncompressed;
    std::vector<ImportSegment> singleSegments;
    const auto expandsOnGpu = [&] {
        const auto bytes = static_cast<std::size_t>(guestBytes);
        if (uploadedKeys != DccKeys::ClearSingle || RuntimeSwitches::Set(RuntimeSwitch::NoGpuSingleKeys) || !singleBlocksDetilable() || !GuestMemory::Watched(descriptor.baseAddress, bytes)) return false;
        const auto* recorder = Recorder::Active();
        if (recorder != nullptr && (recorder->PendingWriteOverlaps(descriptor.baseAddress, bytes) || AnyShadowedOverlaps(descriptor.baseAddress, bytes))) return true;
        VkClearColorValue uniformValue{};
        return !SingleKeyColorFor(descriptor, guestBytes, now, singleProof, storageFormat, uploadedKeys, uniformValue);
    };
    if (expandsOnGpu()) {
        if (const auto* whole = HostImportFor(context, descriptor.baseAddress, static_cast<std::size_t>(guestBytes))) singleSegments.push_back({whole, descriptor.baseAddress, descriptor.baseAddress + guestBytes});
        else if (descriptor.tileMode != TextureTileMode::kLinear) singleSegments = importSegments();
    }
    const bool windowed = blockUnits && !singleSegments.empty() && (singleSegments.size() > 1 || AnyShadowedOverlaps(descriptor.baseAddress, static_cast<std::size_t>(guestBytes)));
    if (windowed && !std::all_of(mips.begin(), mips.end(), [&](const TileMipLayout& mip) { return TextureDetiler::FitsStorageRange(context, mip); })) singleSegments.clear();
    const bool singleBlocks = !singleSegments.empty();
    if (singleBlocks) layers = nullptr;
    VkClearColorValue clearValue{};
    const bool fastClear = IsDccClear(uploadedKeys) || (uploadedKeys == DccKeys::ClearSingle && !singleBlocks);
    std::array<std::uint32_t, 4> filledPattern{};
    const auto filledUniformly = [&] {
        static const bool enabled = std::getenv("APS5_NO_FILL_UPLOAD_CLEAR") == nullptr;
        if (!enabled || layers != nullptr || (now == 0 && trackedLayers > 1) || uploadedKeys != DccKeys::Uncompressed || guestBytes < 16 || guestBytes % 16 != 0 || descriptor.baseAddress % 16 != 0) return false;
        const auto bytes = static_cast<std::size_t>(guestBytes);
        if (ExistingHostImportFor(context, descriptor.baseAddress, bytes) == nullptr) return false;
        if (!MappedOnceGuestMemory(descriptor.baseAddress, bytes)) return false;
        const auto pendingWrites = Recorder::PendingWriteSnapshot();
        const auto* recorder = Recorder::Active();
        if ((pendingWrites != nullptr && !pendingWrites->empty()) || (recorder != nullptr && recorder->HasQueuedStores())) return false;
        if (otherPendingOverlaps() || AnyShadowedOverlaps(descriptor.baseAddress, bytes)) return false;
        const auto* words = reinterpret_cast<const std::uint64_t*>(static_cast<std::uintptr_t>(descriptor.baseAddress));
        if (!GuestMemory::Accessible(words, bytes)) return false;
        const auto first = words[0];
        const auto second = words[1];
        for (std::size_t word = 2; word < bytes / 8; word += 2) {
            if (words[word] != first || words[word + 1] != second) return false;
        }
        std::memcpy(filledPattern.data(), &first, sizeof(first));
        std::memcpy(filledPattern.data() + 2, &second, sizeof(second));
        return FillClearColor(storageFormat, elementBytes, filledPattern, clearValue) || (FillClearColor(storageFormat, elementBytes, filledPattern, clearValue, true) && ClearKeepsDenormals(context, storageFormat));
    };
    const bool filled = !fastClear && filledUniformly();
    if ((fastClear && (StorageKeyClearColor(storageFormat, descriptor.format, uploadedKeys, descriptor.dccAlphaOnMsb, clearValue) || SingleKeyColorFor(descriptor, guestBytes, now, singleProof, storageFormat, uploadedKeys, clearValue))) || filled) {
        // A fast-cleared surface is cleared on the GPU; its texel memory is neither read nor filled.
        // The clear is recorded into the open batch like a direct upload (the image kept by it): a
        // batch of its own submitted the recorder's work first and waited for all of it, 25-40 ms
        // under the GPU mutex at the movie stage. APS5_NO_RECORDED_CLEAR=1 waits as before.
        static_cast<void>(HostImportFor(context, descriptor.baseAddress, static_cast<std::size_t>(guestBytes)));
        if (GuestMemory::Watched(descriptor.baseAddress, static_cast<std::size_t>(guestBytes))) {
            layerOriginal.assign(trackedLayers, false);
            cancelStoredSaves();
            releaseUnheldOriginal();
        } else if (filled || !guestBytesStillHeld()) {
            captureGuestBytes(nullptr);
        }
        forgetBorrowed(0, trackedLayers);
        stampLayers(false);
        if (filled) {
            const auto holdPattern = [&](std::vector<std::byte>& bytes) {
                if (bytes.size() != guestBytes) return;
                for (std::size_t offset = 0; offset < bytes.size(); offset += sizeof(filledPattern)) std::memcpy(bytes.data() + offset, filledPattern.data(), sizeof(filledPattern));
            };
            holdPattern(original);
            if (baselineHeld()) {
                std::vector<std::byte> held(static_cast<std::size_t>(guestBytes));
                holdPattern(held);
                for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
                    const auto offset = static_cast<std::size_t>(layerBegin(layer) - descriptor.baseAddress);
                    GuestMemory::PageDigests(layerBegin(layer), std::span<const std::byte>(held).subspan(offset, static_cast<std::size_t>(layerBytes(layer))), baselineDigests[layer]);
                }
            }
        }
        static const bool recordClear = std::getenv("APS5_NO_RECORDED_CLEAR") == nullptr;
        auto* recorder = recordClear ? Recorder::Active() : nullptr;
        std::unique_ptr<CommandBatch> batch;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        auto timing = Recorder::NoTiming;
        if (recorder != nullptr) {
            commands = recorder->Commands(PassBreak::Upload);
            timing = recorder->BeginGpuTiming(Recorder::CommandClass::DccClear);
            if (auto self = weak_from_this().lock()) keepStorageTexture(*recorder, std::move(self));
            ++Profile().storageRecordedClears;
            Recorder::CountBarriers(Recorder::CommandClass::DccClear, 2);
            if (Recorder::BarrierValidate()) {
                const std::pair<VkImage, bool> cleared{image, true};
                recorder->NoteAccess(Recorder::CommandClass::DccClear, Recorder::Access{{}, {}, std::span(&cleared, 1), VK_PIPELINE_STAGE_TRANSFER_BIT});
            }
        } else {
            batch = std::make_unique<CommandBatch>(context);
            commands = batch->Handle();
            ++Profile().storageWaitedClears;
        }
        VkImageMemoryBarrier toClear{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        toClear.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT;
        toClear.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toClear.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        toClear.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toClear.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toClear.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toClear.image = image;
        toClear.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, descriptor.mipCount, 0, VK_REMAINING_ARRAY_LAYERS};
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toClear);
        clearImage(commands, clearValue, toClear.subresourceRange);
        VkImageMemoryBarrier toGeneral = toClear;
        toGeneral.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toGeneral.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT;
        toGeneral.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &toGeneral);
        if (batch) batch->SubmitAndWait();
        else recorder->EndGpuTiming(timing, guestBytes);
        countStorageUpload(0, guestBytes);
        ++version;
        if (profile) LookupOutcomes::Add(LookupOutcomes::UploadClear, start);
        return;
    }
    std::vector<ImportSegment> segments = std::move(singleSegments);
    if (uploadedKeys == DccKeys::Uncompressed) {
        if (const auto* whole = HostImportFor(context, descriptor.baseAddress, static_cast<std::size_t>(guestBytes))) segments.push_back({whole, descriptor.baseAddress, descriptor.baseAddress + guestBytes});
        else if (descriptor.tileMode != TextureTileMode::kLinear) segments = importSegments();
    }
    if (!segments.empty()) {
        const auto* import = segments.front().import;
        now = GuestMemory::CollectWrites(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
        if (GuestMemory::Watched(descriptor.baseAddress, static_cast<std::size_t>(guestBytes))) {
            layerOriginal.assign(trackedLayers, false);
            cancelStoredSaves();
            releaseUnheldOriginal();
        } else {
            captureGuestBytes(layers);
        }
        stampLayers(true);
        // A whole-surface upload of a block-unit image goes through the windows too when a unit
        // shadow holds part of the surface (the detile then reads the slabs; a new image has no
        // layout yet); a partial one always does.
        if (blockUnits && (segments.size() > 1 || layers != nullptr || AnyShadowedOverlaps(descriptor.baseAddress, static_cast<std::size_t>(guestBytes)))) {
            std::vector<std::pair<std::uint64_t, std::uint64_t>> runs;
            if (layers != nullptr) {
                for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) {
                    if ((*layers)[unit]) forgetBorrowed(unit, 1);
                }
                runs = unitRuns(*layers);
            } else {
                forgetBorrowed(0, trackedLayers);
                runs.emplace_back(0, guestBytes);
            }
            const auto uploadedBytes = uploadWindows(segments, runs, layers == nullptr && version == 0, singleBlocks);
            countStorageUpload(1, uploadedBytes);
            if (layers != nullptr) {
                partialUploads.fetch_add(1, std::memory_order_relaxed);
                partialUploadBytes.fetch_add(uploadedBytes, std::memory_order_relaxed);
            }
            ++Profile().storageDirectUploads;
            ++version;
            if (profile) LookupOutcomes::Add(LookupOutcomes::UploadDirect, start);
            return;
        }
        // Units another image's results shadow reach the import before the detile reads it in place.
        PublishShadow(descriptor.baseAddress, static_cast<std::size_t>(guestBytes), PublishScope::Whole, PublishReason::Upload);
        for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) {
            if (layers == nullptr || (*layers)[unit]) forgetBorrowed(unit, 1);
        }
        std::uint64_t uploadedBytes = layers == nullptr ? guestBytes : 0;
        if (layers != nullptr) {
            for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
                if ((*layers)[layer]) uploadedBytes += trackedLayerBytes;
            }
        }
        const bool gather = segments.size() > 1;
        const bool direct = singlePass();
        auto linear = direct ? nullptr : std::make_shared<DeviceBuffer>(context, static_cast<std::size_t>(linearBytes), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        auto tiled = gather ? std::make_shared<DeviceBuffer>(context, static_cast<std::size_t>(guestBytes), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT) : nullptr;
        detiler.BeginBatch();
        auto* recorder = Recorder::Active();
        std::unique_ptr<CommandBatch> batch;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        auto timing = Recorder::NoTiming;
        if (recorder != nullptr) {
            // A queued label store in the surface lands before the detile reads it.
            recorder->FlushStoresOverlapping(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
            commands = recorder->Commands(PassBreak::Upload);
            timing = recorder->BeginGpuTiming(Recorder::CommandClass::StorageUpload);
            if (linear) recorder->Keep(linear, linear->Size());
            if (tiled) recorder->Keep(tiled, tiled->Size());
            // The image itself must outlive the recorded copy: the cache may evict it right after.
            if (auto self = weak_from_this().lock()) keepStorageTexture(*recorder, std::move(self));
            // The detile reads the tiled bytes from the import when the batch runs.
            recorder->NotePendingRead(descriptor.baseAddress, static_cast<std::size_t>(guestBytes), Recorder::ReadKind::StorageUpload);
            Recorder::CountBarriers(Recorder::CommandClass::StorageUpload, (direct ? 2 : 3) + (gather ? 1 : 0));
            if (Recorder::BarrierValidate()) {
                const std::pair<std::uint64_t, std::uint64_t> read{descriptor.baseAddress, descriptor.baseAddress + guestBytes};
                const std::pair<VkImage, bool> written{image, true};
                recorder->NoteAccess(Recorder::CommandClass::StorageUpload, Recorder::Access{std::span(&read, 1), {}, std::span(&written, 1), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT});
            }
        } else {
            batch = std::make_unique<CommandBatch>(context);
            commands = batch->Handle();
        }
        if (gather) {
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            const auto copyBuffer = context.Resolved(&DeviceFunctions::cmdCopyBuffer, "vkCmdCopyBuffer");
            for (const auto& segment : segments) {
                const VkBufferCopy copy{HostImportOffset(*segment.import, segment.begin), segment.begin - descriptor.baseAddress, segment.end - segment.begin};
                copyBuffer(commands, segment.import->buffer, tiled->Handle(), 1, &copy);
            }
        }
        const auto sourceBuffer = gather ? tiled->Handle() : import->buffer;
        const auto sourceOffset = gather ? std::uint64_t{0} : HostImportOffset(*import, descriptor.baseAddress);
        if (direct) {
            recordDirectUploadBarrier(commands, layers == nullptr);
            for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
                if (layers != nullptr && !(*layers)[layer]) continue;
                for (std::uint32_t level = 0; level < mips.size(); ++level) {
                    if (!geometry.HasLayer(level, layer)) continue;
                    const auto& mip = mips[level];
                    detiler.DispatchImage(commands, descriptor.tileMode, elementBytes, sourceBuffer, sourceOffset + geometry.GuestOffset(layer, mip), elementLayerView(level, layer), mip, false, layer, {.pipeBankXor = descriptor.pipeBankXor, .singleBlocks = singleBlocks});
                }
            }
            recordDirectUploadDone(commands);
            singlePassMoves.fetch_add(1, std::memory_order_relaxed);
            if (batch) batch->SubmitAndWait();
            else recorder->EndGpuTiming(timing, uploadedBytes);
            countStorageUpload(1, uploadedBytes);
            ++Profile().storageDirectUploads;
            ++version;
            if (profile) LookupOutcomes::Add(LookupOutcomes::UploadDirect, start);
            return;
        }
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
            if (layers != nullptr && !(*layers)[layer]) continue;
            for (std::uint32_t level = 0; level < mips.size(); ++level) {
                if (!geometry.HasLayer(level, layer)) continue;
                const auto& mip = mips[level];
                detiler.Dispatch(commands, descriptor.tileMode, elementBytes, sourceBuffer, sourceOffset + geometry.GuestOffset(layer, mip), linear->Handle(), geometry.LinearLayerOffset(layer) + mip.linearOffset, mip, false, layer, geometry.thick, {.pipeBankXor = descriptor.pipeBankXor, .singleBlocks = singleBlocks});
            }
        }
        const auto linearRead = WholeBufferBarrier(linear->Handle(), VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        VkImageMemoryBarrier toTransfer{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        toTransfer.srcAccessMask = layers != nullptr ? VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT : 0u;
        toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        // Some layers keep their content: the others are replaced, not the whole image.
        toTransfer.oldLayout = layers != nullptr ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED;
        toTransfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toTransfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toTransfer.image = image;
        toTransfer.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, descriptor.mipCount, 0, VK_REMAINING_ARRAY_LAYERS};
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1, &linearRead, 1, &toTransfer);
        const auto regions = CopyRegions(layers);
        context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, linear->Handle(), image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<std::uint32_t>(regions.size()), regions.data());
        VkImageMemoryBarrier toGeneral = toTransfer;
        toGeneral.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toGeneral.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        toGeneral.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &toGeneral);
        if (batch) batch->SubmitAndWait();
        else recorder->EndGpuTiming(timing, uploadedBytes);
        countStorageUpload(1, uploadedBytes);
        ++Profile().storageDirectUploads;
        ++version;
        if (profile) LookupOutcomes::Add(LookupOutcomes::UploadDirect, start);
        return;
    }
    const auto cpuLayers = uploadedKeys == DccKeys::Uncompressed && layers != nullptr ? cpuUploadLayers(*layers) : std::vector<bool>{};
    const bool selectedCpu = !cpuLayers.empty();
    std::uint64_t uploadedBytes = guestBytes;
    for (const auto& [begin, end] : unitRuns(selectedCpu ? *layers : std::vector<bool>(trackedLayers, true))) GuestMemory::FlushGpuWrites(descriptor.baseAddress + begin, static_cast<std::size_t>(end - begin));
    now = GuestMemory::CollectWrites(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    if (selectedCpu) {
        captureGuestBytes(layers);
        for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) {
            if ((*layers)[unit]) forgetBorrowed(unit, 1);
        }
        stampLayers(true);
        uploadedBytes = 0;
        for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
            if (cpuLayers[layer]) uploadedBytes += geometry.layerBytes;
        }
    } else {
        layerOriginal.assign(trackedLayers, true);
        cancelStoredSaves();
        forgetBorrowed(0, trackedLayers);
        stampLayers(false);
        original.resize(static_cast<std::size_t>(guestBytes));
        GuestMemory::ReadCommitted(descriptor.baseAddress, original);
    }
    {
            Buffer staging(context, original.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
            if (selectedCpu) {
                for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
                    if (!cpuLayers[layer]) continue;
                    const auto offset = geometry.GuestLayerOffset(layer);
                    std::memcpy(staging.Bytes().data() + offset, original.data() + offset, static_cast<std::size_t>(geometry.layerBytes));
                }
            } else if (uploadedKeys == DccKeys::Uncompressed) std::memcpy(staging.Bytes().data(), original.data(), original.size());
            else ReadTextureSurface(descriptor, uploadedKeys, staging.Bytes().first(original.size()));
            DeviceBuffer tiled(context, original.size(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
            DeviceBuffer linear(context, static_cast<std::size_t>(linearBytes), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
            detiler.BeginBatch();
            CommandBatch batch(context);
            const auto commands = batch.Handle();
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            if (selectedCpu) {
                for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
                    if (!cpuLayers[layer]) continue;
                    const auto offset = geometry.GuestLayerOffset(layer);
                    CopyBuffer(context, commands, staging.Handle(), offset, tiled.Handle(), offset, geometry.layerBytes);
                }
            } else CopyBuffer(context, commands, staging.Handle(), 0, tiled.Handle(), 0, original.size());
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
            for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
                if (selectedCpu && !cpuLayers[layer]) continue;
                for (std::uint32_t level = 0; level < mips.size(); ++level) {
                    if (!geometry.HasLayer(level, layer)) continue;
                    const auto& mip = mips[level];
                    detiler.Dispatch(commands, descriptor.tileMode, elementBytes, tiled.Handle(), geometry.GuestOffset(layer, mip), linear.Handle(), geometry.LinearLayerOffset(layer) + mip.linearOffset, mip, false, layer, geometry.thick, {.pipeBankXor = descriptor.pipeBankXor});
                }
            }
            const auto linearRead = WholeBufferBarrier(linear.Handle(), VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            VkImageMemoryBarrier toTransfer{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            toTransfer.srcAccessMask = selectedCpu ? VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT : 0u;
            toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toTransfer.oldLayout = selectedCpu ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED;
            toTransfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toTransfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toTransfer.image = image;
            toTransfer.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, descriptor.mipCount, 0, VK_REMAINING_ARRAY_LAYERS};
            context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | (selectedCpu ? VK_PIPELINE_STAGE_ALL_COMMANDS_BIT : 0u), VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1, &linearRead, 1, &toTransfer);
            const auto regions = CopyRegions(selectedCpu ? &cpuLayers : nullptr);
            context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, linear.Handle(), image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<std::uint32_t>(regions.size()), regions.data());
            VkImageMemoryBarrier toGeneral = toTransfer;
            toGeneral.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toGeneral.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
            toGeneral.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &toGeneral);
            APS5_LOG_CHARS_OUT_DEBUG("StorageTexture upload submit");
            batch.SubmitAndWait();
            APS5_LOG_CHARS_OUT_DEBUG("StorageTexture upload done");
    }
    countStorageUpload(2, uploadedBytes);
    ++version;
    if (profile) LookupOutcomes::Add(LookupOutcomes::UploadCpu, start);
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> StorageTexture::unitRuns(const std::vector<bool>& units) const {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> runs;
    for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) {
        if (!units[unit]) continue;
        const auto begin = static_cast<std::uint64_t>(unit) * trackedLayerBytes;
        const auto end = begin + layerBytes(unit);
        if (!runs.empty() && runs.back().second == begin) runs.back().second = end;
        else runs.emplace_back(begin, end);
    }
    return runs;
}

std::vector<StorageTexture::SliceWindow> StorageTexture::sliceWindows(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs) const {
    std::vector<SliceWindow> windows;
    const auto elementBytes = BytesPerElement(descriptor.format);
    for (const auto& [runBegin, runEnd] : runs) {
        for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
            for (std::uint32_t level = 0; level < descriptor.mipCount; ++level) {
                if (!geometry.HasLayer(level, layer)) continue;
                const auto& mip = mips[level];
                const auto block = ThinBlockLayout(MipTileMode(descriptor.tileMode, mip), elementBytes);
                const auto sliceBegin = geometry.GuestOffset(layer, mip);
                const auto sliceEnd = sliceBegin + mip.tiledSize;
                if (runEnd <= sliceBegin || sliceEnd <= runBegin) continue;
                SliceWindow window{layer, level, 0, 0, {}, 0, {}};
                const auto pitch = static_cast<std::uint32_t>(mip.pitchBytes / elementBytes * BlockWidth(descriptor.format));
                if (mip.tail) {
                    // The tail block holds every tail level: each is moved whole.
                    window.tiledBegin = sliceBegin;
                    window.tiledEnd = sliceEnd;
                    window.window = {0, static_cast<std::uint32_t>(mip.tiledSize), 0, 0, mip.linearSize};
                    window.linearBytes = mip.linearSize;
                    VkBufferImageCopy region{};
                    region.bufferRowLength = pitch;
                    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, geometry.CopyLayer(layer), 1};
                    region.imageOffset = {0, 0, geometry.CopyDepth(layer)};
                    region.imageExtent = {mip.width, mip.height, 1u};
                    window.regions.push_back(region);
                    windows.push_back(std::move(window));
                    continue;
                }
                const auto low = std::max(runBegin, sliceBegin) - sliceBegin;
                const auto high = std::min(runEnd, sliceEnd) - sliceBegin;
                Require(low % block[0] == 0 && high % block[0] == 0, "storage image window is not tile-block aligned");
                const auto firstBlock = low / block[0];
                const auto lastBlock = (high - 1) / block[0];
                const auto firstRow = static_cast<std::uint32_t>(firstBlock / mip.blocksPerRow);
                const auto lastRow = static_cast<std::uint32_t>(lastBlock / mip.blocksPerRow);
                const auto rowBegin = firstRow * block[2];
                const auto rowEnd = std::min(mip.height, (lastRow + 1u) * block[2]);
                window.tiledBegin = sliceBegin + low;
                window.tiledEnd = sliceBegin + high;
                window.linearBytes = static_cast<std::uint64_t>(rowEnd - rowBegin) * mip.pitchBytes;
                window.window = {static_cast<std::uint32_t>(low), static_cast<std::uint32_t>(high), static_cast<std::uint32_t>(low), static_cast<std::uint32_t>(rowBegin) * mip.pitchBytes, window.linearBytes};
                // The dispatched rectangle: the block rows, and inside one block row the block span.
                window.window.rowBegin = rowBegin;
                window.window.rowEnd = rowEnd;
                if (firstRow == lastRow) {
                    window.window.columnBegin = static_cast<std::uint32_t>(firstBlock - static_cast<std::uint64_t>(firstRow) * mip.blocksPerRow) * block[1];
                    window.window.columnEnd = std::min(mip.width, static_cast<std::uint32_t>(lastBlock - static_cast<std::uint64_t>(firstRow) * mip.blocksPerRow + 1u) * block[1]);
                }
                // One region per block row; whole rows merge (a run's middle rows are whole).
                for (auto row = firstRow; row <= lastRow; ++row) {
                    const auto rowFirst = std::max<std::uint64_t>(firstBlock, static_cast<std::uint64_t>(row) * mip.blocksPerRow);
                    const auto rowLast = std::min<std::uint64_t>(lastBlock, static_cast<std::uint64_t>(row + 1u) * mip.blocksPerRow - 1u);
                    const auto x0 = static_cast<std::uint32_t>(rowFirst - static_cast<std::uint64_t>(row) * mip.blocksPerRow) * block[1];
                    const auto x1 = std::min(mip.width, static_cast<std::uint32_t>(rowLast - static_cast<std::uint64_t>(row) * mip.blocksPerRow + 1u) * block[1]);
                    const auto y0 = row * block[2];
                    const auto y1 = std::min(mip.height, (row + 1u) * block[2]);
                    if (x0 >= x1 || y0 >= y1) continue;
                    if (!window.regions.empty()) {
                        auto& previous = window.regions.back();
                        const bool wholeRows = previous.imageOffset.x == 0 && previous.imageExtent.width == mip.width && x0 == 0 && x1 == mip.width;
                        if (wholeRows && static_cast<std::uint32_t>(previous.imageOffset.y) + previous.imageExtent.height == y0) {
                            previous.imageExtent.height += y1 - y0;
                            continue;
                        }
                    }
                    VkBufferImageCopy region{};
                    region.bufferOffset = static_cast<std::uint64_t>(y0 - rowBegin) * mip.pitchBytes + static_cast<std::uint64_t>(x0) * elementBytes;
                    region.bufferRowLength = pitch;
                    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, geometry.CopyLayer(layer), 1};
                    region.imageOffset = {static_cast<std::int32_t>(x0), static_cast<std::int32_t>(y0), geometry.CopyDepth(layer)};
                    region.imageExtent = {x1 - x0, y1 - y0, 1u};
                    window.regions.push_back(region);
                }
                if (window.regions.empty()) continue;
                windows.push_back(std::move(window));
            }
        }
    }
    return windows;
}

std::vector<VkRect2D> StorageTexture::UnitRects(const std::vector<bool>& units) const {
    std::vector<VkRect2D> rects;
    if (units.size() != trackedLayers) return rects;
    const auto runs = unitRuns(units);
    for (const auto& window : sliceWindows(runs)) {
        for (const auto& region : window.regions) rects.push_back({{region.imageOffset.x, region.imageOffset.y}, {region.imageExtent.width, region.imageExtent.height}});
    }
    return rects;
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> StorageTexture::uncoveredBytes(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs) const {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> covered;
    if (!geometry.thick) {
        const auto elementBytes = BytesPerElement(descriptor.format);
        for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
            for (std::uint32_t level = 0; level < descriptor.mipCount; ++level) {
                if (!geometry.HasLayer(level, layer)) continue;
                const auto sliceBegin = geometry.GuestOffset(layer, mips[level]);
                for (const auto& [begin, end] : CoveredMipBytes(descriptor.tileMode, elementBytes, mips[level])) covered.emplace_back(sliceBegin + begin, sliceBegin + end);
            }
        }
        std::sort(covered.begin(), covered.end());
    }
    std::vector<std::pair<std::uint64_t, std::uint64_t>> sorted(runs.begin(), runs.end());
    std::sort(sorted.begin(), sorted.end());
    std::vector<std::pair<std::uint64_t, std::uint64_t>> uncovered;
    const auto add = [&](std::uint64_t begin, std::uint64_t end) {
        if (begin >= end) return;
        if (!uncovered.empty() && uncovered.back().second >= begin) uncovered.back().second = std::max(uncovered.back().second, end);
        else uncovered.emplace_back(begin, end);
    };
    std::size_t next = 0;
    for (const auto& [runBegin, runEnd] : sorted) {
        while (next < covered.size() && covered[next].second <= runBegin) ++next;
        auto at = runBegin;
        for (auto i = next; i < covered.size() && covered[i].first < runEnd; ++i) {
            add(at, std::min(covered[i].first, runEnd));
            at = std::max(at, covered[i].second);
        }
        add(at, runEnd);
    }
    return uncovered;
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> StorageTexture::coveredBytes(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs) const {
    const auto uncovered = uncoveredBytes(runs);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> sorted(runs.begin(), runs.end());
    std::sort(sorted.begin(), sorted.end());
    std::vector<std::pair<std::uint64_t, std::uint64_t>> covered;
    std::size_t next = 0;
    for (const auto& [runBegin, runEnd] : sorted) {
        while (next < uncovered.size() && uncovered[next].second <= runBegin) ++next;
        auto at = runBegin;
        for (auto i = next; i < uncovered.size() && uncovered[i].first < runEnd; ++i) {
            if (uncovered[i].first > at) covered.emplace_back(at, uncovered[i].first);
            at = std::max(at, uncovered[i].second);
        }
        if (at < runEnd) covered.emplace_back(at, runEnd);
    }
    return covered;
}

StorageTexture::PaddingSeeds StorageTexture::paddingSeeds(const HostImport& import, std::vector<CopiedBytes> copied) const {
    PaddingSeeds seeds;
    std::sort(copied.begin(), copied.end(), [](const CopiedBytes& a, const CopiedBytes& b) { return a.begin < b.begin; });
    std::vector<std::pair<std::uint64_t, std::uint64_t>> runs;
    for (const auto& range : copied) runs.emplace_back(range.begin, range.end);
    const auto uncovered = uncoveredBytes(runs);
    if (uncovered.empty()) return seeds;
    std::vector<CopiedBytes> pieces;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> pieceRuns;
    std::size_t next = 0;
    for (const auto& [begin, end] : uncovered) {
        while (next < copied.size() && copied[next].end <= begin) ++next;
        for (auto i = next; i < copied.size() && copied[i].begin < end; ++i) {
            const auto from = std::max(begin, copied[i].begin);
            const auto to = std::min(end, copied[i].end);
            if (from >= to) continue;
            pieces.push_back({from, to, copied[i].scratch + (from - copied[i].begin)});
            pieceRuns.emplace_back(from, to);
        }
    }
    if (pieces.empty()) return seeds;
    const auto sources = ShadowSources(context, import, descriptor.baseAddress, pieceRuns, {}, false);
    std::size_t first = 0;
    for (const auto& source : sources) {
        while (first < pieces.size() && pieces[first].end <= source.begin) ++first;
        for (auto i = first; i < pieces.size() && pieces[i].begin < source.end; ++i) {
            const auto from = std::max(source.begin, pieces[i].begin);
            const auto to = std::min(source.end, pieces[i].end);
            if (from >= to) continue;
            auto target = std::find_if(seeds.copies.begin(), seeds.copies.end(), [&](const auto& entry) { return entry.first == source.buffer; });
            if (target == seeds.copies.end()) target = seeds.copies.insert(seeds.copies.end(), {source.buffer, {}});
            target->second.push_back({source.offset + (from - source.begin), pieces[i].scratch + (from - pieces[i].begin), to - from});
            if (!source.shadow) {
                const auto guestBegin = descriptor.baseAddress + from;
                if (!seeds.importReads.empty() && seeds.importReads.back().second == guestBegin) seeds.importReads.back().second = descriptor.baseAddress + to;
                else seeds.importReads.emplace_back(guestBegin, descriptor.baseAddress + to);
            }
        }
        if (source.shadow && std::find(seeds.slabs.begin(), seeds.slabs.end(), source.slab) == seeds.slabs.end()) seeds.slabs.push_back(source.slab);
    }
    return seeds;
}

StorageTexture::PaddingSeeds StorageTexture::paddingSeeds(std::span<const ImportSegment> segments, const std::vector<CopiedBytes>& copied) const {
    if (segments.size() == 1) return paddingSeeds(*segments.front().import, copied);
    PaddingSeeds merged;
    for (const auto& segment : segments) {
        const auto segmentBegin = segment.begin - descriptor.baseAddress;
        const auto segmentEnd = segment.end - descriptor.baseAddress;
        std::vector<CopiedBytes> inside;
        for (const auto& range : copied) {
            const auto begin = std::max(range.begin, segmentBegin);
            const auto end = std::min(range.end, segmentEnd);
            if (begin < end) inside.push_back({begin, end, range.scratch + (begin - range.begin)});
        }
        if (inside.empty()) continue;
        auto seeds = paddingSeeds(*segment.import, std::move(inside));
        for (auto& entry : seeds.copies) merged.copies.push_back(std::move(entry));
        for (auto& slab : seeds.slabs) merged.slabs.push_back(std::move(slab));
        merged.importReads.insert(merged.importReads.end(), seeds.importReads.begin(), seeds.importReads.end());
    }
    return merged;
}

bool StorageTexture::StoresThroughImport() const {
    return HostImportFor(context, descriptor.baseAddress, static_cast<std::size_t>(guestBytes)) != nullptr || (descriptor.tileMode != TextureTileMode::kLinear && !importSegments().empty());
}

std::vector<StorageTexture::ImportSegment> StorageTexture::importSegments() const {
    const auto begin = descriptor.baseAddress;
    const auto end = begin + guestBytes;
    const bool unitAligned = blockUnits && UnitShadowEnabled();
    const auto samePiece = [](const RegisteredPiece& a, const RegisteredPiece& b) { return a.address == b.address && a.bytes == b.bytes && a.writable == b.writable && a.gpu == b.gpu; };
    const bool memoized = !RuntimeSwitches::Set(RuntimeSwitch::NoImportSegmentMemo);
    const auto generation = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
    if (memoized) {
        std::lock_guard lock(segmentMemoMutex);
        if (segmentMemo.valid && segmentMemo.generation == generation) {
            std::vector<const HostImport*> imports;
            imports.reserve(segmentMemo.segments.size());
            for (const auto& segment : segmentMemo.segments) imports.push_back(segment.import);
            if (TouchHostImportsIfUnchanged(context, HostImportsProof{segmentMemo.device, segmentMemo.importEpoch, segmentMemo.importRefreshed, 0}, imports)) {
                return segmentMemo.segments;
            }
        }
    }
    const auto remember = [&](const HostImportsProof& proof, std::vector<ImportSegment> segments) {
        if (memoized && proof.device != VK_NULL_HANDLE && GuestAllocations::GuestAllocationsGeneration_nid_postfix() == generation) {
            std::lock_guard lock(segmentMemoMutex);
            segmentMemo = {true, generation, proof.device, proof.epoch, proof.refreshedGeneration, segments};
        }
        return segments;
    };
    for (std::uint32_t attempt = 0; attempt < 2; ++attempt) {
        std::vector<RegisteredPiece> pieces;
        const auto before = HostImportsIdentity(context);
        if (!RegisteredReadableCovers(begin, static_cast<std::size_t>(guestBytes), &pieces) || pieces.size() < 2) return remember(before, {});
        if (std::any_of(pieces.begin(), pieces.end(), [&](const RegisteredPiece& piece) { return piece.writable != pieces.front().writable || piece.gpu != pieces.front().gpu; })) return remember(before, {});
        std::vector<ImportSegment> segments;
        const auto proof = HostImportsIdentity(context);
        for (const auto& piece : pieces) {
            const auto from = std::max(piece.address, begin);
            const auto to = std::min(piece.address + piece.bytes, end);
            const auto* import = HostImportFor(context, from, static_cast<std::size_t>(to - from), ImportRequester::Segment);
            if (import == nullptr) return {};
            if (!segments.empty() && segments.back().import == import) segments.back().end = to;
            else if (!segments.empty() && unitAligned && from % 65536 != 0) return {};
            else segments.push_back({import, from, to});
        }
        std::vector<RegisteredPiece> still;
        if (HostImportsUnchanged(context, proof) && RegisteredReadableCovers(begin, static_cast<std::size_t>(guestBytes), &still) && std::equal(pieces.begin(), pieces.end(), still.begin(), still.end(), samePiece)) return remember(proof, std::move(segments));
    }
    return {};
}

void StorageTexture::recordDirectUploadBarrier(VkCommandBuffer commands, bool discard) {
    const VkMemoryBarrier sourceReady{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
    VkImageMemoryBarrier toWrite{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toWrite.srcAccessMask = discard ? 0u : VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    toWrite.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    toWrite.oldLayout = discard ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_GENERAL;
    toWrite.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    toWrite.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toWrite.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toWrite.image = image;
    toWrite.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, descriptor.mipCount, 0, VK_REMAINING_ARRAY_LAYERS};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &sourceReady, 0, nullptr, 1, &toWrite);
}

void StorageTexture::recordDirectUploadDone(VkCommandBuffer commands) {
    VkImageMemoryBarrier written{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    written.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    written.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    written.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    written.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    written.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    written.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    written.image = image;
    written.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, descriptor.mipCount, 0, VK_REMAINING_ARRAY_LAYERS};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &written);
}

std::uint64_t StorageTexture::uploadWindows(std::span<const ImportSegment> segments, std::span<const std::pair<std::uint64_t, std::uint64_t>> runs, bool discard, bool singleBlocks) {
    const auto elementBytes = BytesPerElement(descriptor.format);
    // Each run's pieces by source (a unit shadow's slab while fresh, else the import), the tail
    // blocks moved whole by one window each; the windows are built per piece.
    std::vector<std::pair<std::uint64_t, std::uint64_t>> tailBlocks;
    for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
        for (std::uint32_t level = 0; level < descriptor.mipCount; ++level) {
            if (!geometry.HasLayer(level, layer)) continue;
            const auto& mip = mips[level];
            if (!mip.tail) continue;
            const auto sliceBegin = geometry.GuestOffset(layer, mip);
            if (tailBlocks.empty() || tailBlocks.back().first != sliceBegin) tailBlocks.emplace_back(sliceBegin, sliceBegin + mip.tiledSize);
        }
    }
    const bool gather = segments.size() > 1;
    std::vector<ShadowRun> sources, gathered;
    if (!gather) {
        sources = ShadowSources(context, *segments.front().import, descriptor.baseAddress, runs, tailBlocks);
    } else {
        for (const auto& segment : segments) {
            std::vector<std::pair<std::uint64_t, std::uint64_t>> clipped;
            const auto from = segment.begin - descriptor.baseAddress;
            const auto to = segment.end - descriptor.baseAddress;
            for (const auto& [begin, end] : runs) {
                if (std::max(begin, from) < std::min(end, to)) clipped.emplace_back(std::max(begin, from), std::min(end, to));
            }
            const auto found = ShadowSources(context, *segment.import, descriptor.baseAddress, clipped, tailBlocks);
            gathered.insert(gathered.end(), found.begin(), found.end());
        }
    }
    auto& read = gather ? gathered : sources;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> pieces;
    bool allShadow = true;
    for (const auto& source : read) {
        pieces.emplace_back(source.begin, source.end);
        if (!source.shadow) allShadow = false;
    }
    if (allShadow && !read.empty() && (std::strcmp(uploadReason, "flushed") == 0 || std::strcmp(uploadReason, "store") == 0)) uploadReason = "shadow";
    auto windows = gather ? sliceWindows(runs) : sliceWindows(pieces);
    if (windows.empty()) return 0;
    struct Fill {
        VkDeviceSize offset;
        VkDeviceSize bytes;
        std::uint32_t value;
    };
    std::vector<Fill> fills;
    std::shared_ptr<DeviceBuffer> fillBuffer;
    static const bool fillUnits = std::getenv("APS5_NO_FILL_UPLOAD_UNITS") == nullptr;
    const auto pendingWrites = Recorder::PendingWriteSnapshot();
    const auto* active = Recorder::Active();
    const bool settled = (pendingWrites == nullptr || pendingWrites->empty()) && (active == nullptr || !active->HasQueuedStores());
    if (fillUnits && settled && uploadedKeys == DccKeys::Uncompressed) {
        VkDeviceSize total = 0;
        for (auto& source : read) {
            const auto bytes = source.end - source.begin;
            const auto address = descriptor.baseAddress + source.begin;
            if (source.shadow || bytes < 4 || bytes % 4 != 0 || address % 4 != 0) continue;
            if (otherPendingInside(address, static_cast<std::size_t>(bytes)) || !MappedOnceGuestMemory(address, static_cast<std::size_t>(bytes))) continue;
            const auto* words = reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(address));
            if (!GuestMemory::Accessible(words, static_cast<std::size_t>(bytes))) continue;
            const auto value = words[0];
            const auto count = static_cast<std::size_t>(bytes / 4);
            bool repeated = true;
            for (std::size_t block = 0; block < count && repeated; block += 1024) {
                std::uint32_t differing = 0;
                const auto end = std::min<std::size_t>(count, block + 1024);
                for (auto word = block; word < end; ++word) differing |= words[word] ^ value;
                repeated = differing == 0;
            }
            if (!repeated) continue;
            fills.push_back({total, bytes, value});
            source.buffer = VK_NULL_HANDLE;
            source.offset = total;
            source.shadow = true;
            total += (bytes + 255) & ~VkDeviceSize{255};
        }
        if (!fills.empty()) {
            fillBuffer = std::make_shared<DeviceBuffer>(context, static_cast<std::size_t>(total), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
            for (auto& source : read) {
                if (source.shadow && source.buffer == VK_NULL_HANDLE) source.buffer = fillBuffer->Handle();
            }
        }
    }
    std::shared_ptr<DeviceBuffer> gatherBuffer;
    std::vector<std::pair<VkBuffer, std::vector<VkBufferCopy>>> gatherCopies;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> gatherReads;
    if (gather) {
        std::uint64_t gatherBytes = 0;
        for (const auto& window : windows) {
            if (std::any_of(sources.begin(), sources.end(), [&](const ShadowRun& source) { return source.begin == window.tiledBegin && source.end == window.tiledEnd; })) continue;
            sources.push_back({window.tiledBegin, window.tiledEnd, VK_NULL_HANDLE, gatherBytes, true, nullptr});
            gatherBytes += (window.tiledEnd - window.tiledBegin + 255) & ~std::uint64_t{255};
        }
        gatherBuffer = std::make_shared<DeviceBuffer>(context, static_cast<std::size_t>(gatherBytes), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        const auto copy = [&](VkBuffer buffer, VkBufferCopy region) {
            const auto group = std::find_if(gatherCopies.begin(), gatherCopies.end(), [&](const auto& entry) { return entry.first == buffer; });
            if (group != gatherCopies.end()) group->second.push_back(region);
            else gatherCopies.push_back({buffer, {region}});
        };
        for (auto& source : sources) {
            source.buffer = gatherBuffer->Handle();
            for (auto cursor = source.begin; cursor < source.end;) {
                const auto piece = std::find_if(gathered.begin(), gathered.end(), [&](const ShadowRun& run) { return run.begin <= cursor && cursor < run.end; });
                if (piece != gathered.end()) {
                    const auto end = std::min(source.end, piece->end);
                    copy(piece->buffer, {piece->offset + (cursor - piece->begin), source.offset + (cursor - source.begin), end - cursor});
                    cursor = end;
                    continue;
                }
                const auto address = descriptor.baseAddress + cursor;
                const auto segment = std::find_if(segments.begin(), segments.end(), [&](const ImportSegment& candidate) { return candidate.begin <= address && address < candidate.end; });
                Require(segment != segments.end(), "storage image upload window lies outside its import segments");
                auto end = std::min(source.end, segment->end - descriptor.baseAddress);
                for (const auto& run : gathered) {
                    if (run.begin > cursor) end = std::min(end, run.begin);
                }
                copy(segment->import->buffer, {HostImportOffset(*segment->import, address), source.offset + (cursor - source.begin), end - cursor});
                gatherReads.emplace_back(address, descriptor.baseAddress + end);
                cursor = end;
            }
        }
    }
    const auto sourceOf = [&](const SliceWindow& window) -> const ShadowRun& {
        for (const auto& source : sources) {
            if (source.begin <= window.tiledBegin && window.tiledBegin < source.end) return source;
        }
        throw std::runtime_error("AGC graphics: storage image window has no source");
    };
    // One linear buffer for every window, each at a 256-byte position (the detiler's descriptor
    // offsets are aligned by the dispatch).
    std::vector<std::uint64_t> positions;
    std::uint64_t linearTotal = 0, uploadedBytes = 0;
    for (const auto& window : windows) {
        positions.push_back(linearTotal);
        linearTotal += (window.linearBytes + 255) & ~std::uint64_t{255};
    }
    for (const auto& [begin, end] : runs) uploadedBytes += end - begin;
    const bool direct = singlePass();
    auto linear = direct ? nullptr : std::make_shared<DeviceBuffer>(context, static_cast<std::size_t>(linearTotal), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    detiler.BeginBatch();
    auto* recorder = Recorder::Active();
    std::unique_ptr<CommandBatch> batch;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    auto timing = Recorder::NoTiming;
    if (recorder != nullptr) {
        // The import pieces are read in place when the batch runs; the slab pieces are the
        // device's own.
        std::vector<std::pair<std::uint64_t, std::uint64_t>> reads = gatherReads;
        for (const auto& source : read) {
            if (!source.shadow) reads.emplace_back(descriptor.baseAddress + source.begin, descriptor.baseAddress + source.end);
        }
        // A queued label store in a run lands before the detile reads it.
        for (const auto& [begin, end] : reads) recorder->FlushStoresOverlapping(begin, static_cast<std::size_t>(end - begin));
        commands = recorder->Commands(PassBreak::Upload);
        timing = recorder->BeginGpuTiming(Recorder::CommandClass::StorageUpload);
        if (linear) recorder->Keep(linear, linear->Size());
        if (gatherBuffer) recorder->Keep(gatherBuffer, gatherBuffer->Size());
        if (fillBuffer) recorder->Keep(fillBuffer, fillBuffer->Size());
        for (const auto& source : read) {
            if (source.slab != nullptr) recorder->Keep(source.slab);
        }
        if (auto self = weak_from_this().lock()) keepStorageTexture(*recorder, std::move(self));
        if (!reads.empty()) recorder->NotePendingReads(reads, Recorder::ReadKind::StorageUpload);
        Recorder::CountBarriers(Recorder::CommandClass::StorageUpload, (direct ? 2 : 3) + (gather ? 2 : 0) + (fillBuffer && !gather ? 1 : 0));
        if (Recorder::BarrierValidate()) {
            const std::pair<VkImage, bool> written{image, true};
            recorder->NoteAccess(Recorder::CommandClass::StorageUpload, Recorder::Access{reads, {}, std::span(&written, 1), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT});
        }
    } else {
        batch = std::make_unique<CommandBatch>(context);
        commands = batch->Handle();
    }
    const auto& import = *segments.front().import;
    const auto importOffset = HostImportOffset(import, descriptor.baseAddress);
    for (const auto& fill : fills) context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, fillBuffer->Handle(), fill.offset, fill.bytes, fill.value);
    if (fillBuffer && !gather) RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    if (gather) {
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        for (const auto& [buffer, copies] : gatherCopies) context.Function<PFN_vkCmdCopyBuffer>("vkCmdCopyBuffer")(commands, buffer, gatherBuffer->Handle(), static_cast<std::uint32_t>(copies.size()), copies.data());
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    if (direct) {
        recordDirectUploadBarrier(commands, discard);
        for (const auto& window : windows) {
            const auto& mip = mips[window.level];
            const auto& source = sourceOf(window);
            auto detile = window.window;
            detile.pipeBankXor = descriptor.pipeBankXor;
            detile.singleBlocks = singleBlocks;
            const auto view = elementLayerView(window.level, window.layer);
            if (source.shadow) {
                detiler.DispatchImage(commands, descriptor.tileMode, elementBytes, source.buffer, source.offset + (window.tiledBegin - source.begin), view, mip, false, window.layer, detile);
            } else {
                detile.tiledBase = 0;
                detiler.DispatchImage(commands, descriptor.tileMode, elementBytes, import.buffer, importOffset + geometry.GuestOffset(window.layer, mip), view, mip, false, window.layer, detile);
            }
        }
        recordDirectUploadDone(commands);
        singlePassMoves.fetch_add(1, std::memory_order_relaxed);
        if (batch) batch->SubmitAndWait();
        else recorder->EndGpuTiming(timing, uploadedBytes);
        return uploadedBytes;
    }
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    std::vector<VkBufferImageCopy> regions;
    for (std::size_t i = 0; i < windows.size(); ++i) {
        const auto& window = windows[i];
        const auto& mip = mips[window.level];
        const auto& source = sourceOf(window);
        auto detile = window.window;
        detile.pipeBankXor = descriptor.pipeBankXor;
        detile.singleBlocks = singleBlocks;
        if (source.shadow) {
            // The slab holds the piece from the window's first tiled byte: the window's tiled base
            // is its range begin (sliceWindows builds it so), read from the piece's slab offset.
            detiler.Dispatch(commands, descriptor.tileMode, elementBytes, source.buffer, source.offset + (window.tiledBegin - source.begin), linear->Handle(), positions[i], mip, false, window.layer, false, detile);
        } else {
            // The import holds the whole mip: the window's tiled base is the mip's.
            detile.tiledBase = 0;
            detiler.Dispatch(commands, descriptor.tileMode, elementBytes, import.buffer, importOffset + geometry.GuestOffset(window.layer, mip), linear->Handle(), positions[i], mip, false, window.layer, false, detile);
        }
        for (auto region : window.regions) {
            region.bufferOffset += positions[i];
            regions.push_back(region);
        }
    }
    const auto linearRead = WholeBufferBarrier(linear->Handle(), VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    VkImageMemoryBarrier toTransfer{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toTransfer.srcAccessMask = discard ? 0u : VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    // The other blocks keep their content (a new image, every block of which is written, has none).
    toTransfer.oldLayout = discard ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_GENERAL;
    toTransfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toTransfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toTransfer.image = image;
    toTransfer.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, descriptor.mipCount, 0, VK_REMAINING_ARRAY_LAYERS};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1, &linearRead, 1, &toTransfer);
    context.Function<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(commands, linear->Handle(), image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<std::uint32_t>(regions.size()), regions.data());
    VkImageMemoryBarrier toGeneral = toTransfer;
    toGeneral.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toGeneral.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    toGeneral.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &toGeneral);
    if (batch) batch->SubmitAndWait();
    else recorder->EndGpuTiming(timing, uploadedBytes);
    return uploadedBytes;
}

std::uint64_t StorageTexture::writeBackWindows(std::span<const ImportSegment> segments, std::span<const std::pair<std::uint64_t, std::uint64_t>> keep, std::uint64_t firstStored, std::uint64_t lastStored, std::vector<ShadowedRange>& shadowed, std::vector<std::pair<std::uint64_t, std::uint64_t>>& imported, Buffer* save) {
    const auto elementBytes = BytesPerElement(descriptor.format);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> runs, units;
    std::uint64_t storedBytes = 0;
    for (const auto& [from, to] : keep) {
        const auto begin = from - descriptor.baseAddress;
        const auto end = to - descriptor.baseAddress;
        runs.emplace_back(begin, end);
        storedBytes += to - from;
        const auto unitBegin = begin / trackedLayerBytes * trackedLayerBytes;
        const auto unitEnd = std::min((end + trackedLayerBytes - 1) / trackedLayerBytes * trackedLayerBytes, guestBytes);
        if (!units.empty() && units.back().second >= unitBegin) units.back().second = unitEnd;
        else units.emplace_back(unitBegin, unitEnd);
    }
    if (runs.empty()) return 0;
    auto windows = sliceWindows(units);
    // A kept unit can lie outside every window: the tracking grid is flat over the guest range
    // while the slices of a 3D surface taper in depth with the level (HasLayer), so the upper
    // depth slices' higher-level blocks belong to no window. There is no tiled data to retile.
    if (windows.empty()) return 0;
    // The linear rows and the tiled bytes of every window, each at a 256-byte position; the tail
    // levels of a layer retile into one scratch region (their block is shared).
    std::vector<std::uint64_t> linearPositions, scratchPositions;
    std::uint64_t linearTotal = 0, scratchTotal = 0;
    for (std::size_t i = 0; i < windows.size(); ++i) {
        const auto& window = windows[i];
        linearPositions.push_back(linearTotal);
        linearTotal += (window.linearBytes + 255) & ~std::uint64_t{255};
        std::size_t shared = 0;
        while (shared < i && (windows[shared].tiledBegin != window.tiledBegin || windows[shared].tiledEnd != window.tiledEnd)) ++shared;
        if (shared < i) {
            scratchPositions.push_back(scratchPositions[shared]);
            continue;
        }
        scratchPositions.push_back(scratchTotal);
        scratchTotal += (window.tiledEnd - window.tiledBegin + 255) & ~std::uint64_t{255};
    }
    // The kept ranges inside each window, from the window's scratch (a shared tail region once)
    // to their destination: the import's unit shadow where a slab takes the piece (split at slab
    // boundaries; units a piece covers partly and does not already hold fresh are seeded from the
    // import first), else the import as before. Decided before anything is recorded: making a
    // slab may evict another with a publish of its own (a chosen slab stays pinned by its
    // destination until the pieces are marked, so no later choice evicts it).
    struct SlabPieces {
        std::shared_ptr<ShadowSlab> slab;
        std::shared_ptr<ShadowSlabPin> pin;
        std::vector<VkBufferCopy> copies;
    };
    struct SeedUnit {
        std::uint64_t begin;
        std::uint64_t end;
        std::shared_ptr<ShadowSlab> slab;
        const HostImport* import;
    };
    std::vector<SlabPieces> slabPieces;
    std::vector<std::vector<VkBufferCopy>> importCopies(segments.size());
    std::vector<SeedUnit> seeds;
    const bool spanWatched = GuestMemory::Watched(firstStored, static_cast<std::size_t>(lastStored - firstStored));
    struct AddedPiece {
        std::size_t pieces;
        std::size_t copy;
        std::uint64_t begin;
        std::uint64_t end;
        bool slab;
        bool seeded;
    };
    std::vector<AddedPiece> added;
    const auto addPiece = [&](std::uint64_t scratchOffset, std::uint64_t guestBegin, std::uint64_t guestEnd) {
        while (guestBegin < guestEnd) {
            std::size_t segment = 0;
            while (segment + 1 < segments.size() && segments[segment + 1].begin <= guestBegin) ++segment;
            Require(segments[segment].begin <= guestBegin && guestBegin < segments[segment].end, "storage image write-back piece lies outside its import segments");
            const auto& import = *segments[segment].import;
            auto pieceEnd = std::min(guestEnd, segments[segment].end);
            if (UnitShadowEnabled()) pieceEnd = std::min(pieceEnd, SlabBoundary(import, guestBegin));
            const auto destination = spanWatched && guestBytes > SmallStoreBytes ? ShadowDestinationFor(context, import, guestBegin, pieceEnd) : std::nullopt;
            if (destination.has_value()) {
                if (slabPieces.empty() || slabPieces.back().slab != destination->slab) slabPieces.push_back({destination->slab, destination->pin, {}});
                slabPieces.back().copies.push_back({scratchOffset, destination->offset, pieceEnd - guestBegin});
                for (const auto& [seedBegin, seedEnd] : destination->seedUnits) {
                    if (std::none_of(seeds.begin(), seeds.end(), [&](const SeedUnit& seed) { return seed.begin == seedBegin; })) seeds.push_back({seedBegin, seedEnd, destination->slab, &import});
                }
                added.push_back({slabPieces.size() - 1, slabPieces.back().copies.size() - 1, guestBegin - descriptor.baseAddress, pieceEnd - descriptor.baseAddress, true, !destination->seedUnits.empty()});
                if (!shadowed.empty() && shadowed.back().end == guestBegin && shadowed.back().slab == destination->slab) shadowed.back().end = pieceEnd;
                else shadowed.push_back({guestBegin, pieceEnd, destination->slab});
            } else {
                added.push_back({0, 0, guestBegin - descriptor.baseAddress, pieceEnd - descriptor.baseAddress, false, false});
                importCopies[segment].push_back({scratchOffset, HostImportOffset(import, guestBegin), pieceEnd - guestBegin});
                if (!imported.empty() && imported.back().second == guestBegin) imported.back().second = pieceEnd;
                else imported.emplace_back(guestBegin, pieceEnd);
            }
            scratchOffset += pieceEnd - guestBegin;
            guestBegin = pieceEnd;
        }
    };
    struct SlabRetile {
        std::size_t window;
        std::size_t first;
        std::size_t last;
    };
    std::vector<SlabRetile> slabRetiled;
    const auto blockBytes = ThinBlockLayout(descriptor.tileMode, elementBytes)[0];
    for (std::size_t i = 0; i < windows.size(); ++i) {
        const auto& window = windows[i];
        // The tail levels follow each other, sharing the previous one's region.
        if (i != 0 && scratchPositions[i] == scratchPositions[i - 1]) continue;
        const auto first = added.size();
        std::size_t kept = 0;
        bool whole = false;
        for (const auto& [from, to] : runs) {
            const auto begin = std::max(from, window.tiledBegin);
            const auto end = std::min(to, window.tiledEnd);
            if (begin >= end) continue;
            ++kept;
            addPiece(scratchPositions[i] + (begin - window.tiledBegin), descriptor.baseAddress + begin, descriptor.baseAddress + end);
            whole = begin == window.tiledBegin && end == window.tiledEnd;
        }
        if (save != nullptr || geometry.thick || mips[window.level].tail || std::count(scratchPositions.begin(), scratchPositions.end(), scratchPositions[i]) != 1 || kept != 1 || !whole) continue;
        const auto last = added.size();
        const auto parts = std::span<const AddedPiece>(added).subspan(first, last - first);
        const auto sliceBegin = window.tiledBegin - window.window.rangeBegin;
        const auto intoSlabs = std::all_of(parts.begin(), parts.end(), [&](const AddedPiece& part) {
            if (!part.slab || part.seeded) return false;
            const auto& copy = slabPieces[part.pieces].copies[part.copy];
            return copy.dstOffset % 4 == 0 && copy.size % 4 == 0 && (part.begin - sliceBegin) % blockBytes == 0 && (part.end - sliceBegin) % blockBytes == 0;
        });
        if (intoSlabs) slabRetiled.push_back({i, first, last});
    }
    std::sort(seeds.begin(), seeds.end(), [](const SeedUnit& a, const SeedUnit& b) { return a.begin < b.begin; });
    std::vector<CopiedBytes> copied;
    for (std::size_t i = 0; i < windows.size(); ++i) {
        const auto& window = windows[i];
        if (i != 0 && scratchPositions[i] == scratchPositions[i - 1]) continue;
        for (const auto& [from, to] : runs) {
            const auto begin = std::max(from, window.tiledBegin);
            const auto end = std::min(to, window.tiledEnd);
            if (begin < end) copied.push_back({begin, end, scratchPositions[i] + (begin - window.tiledBegin)});
        }
    }
    std::vector<VkBufferCopy> saves;
    if (save != nullptr) {
        for (const auto& piece : copied) saves.push_back({piece.scratch, piece.begin, piece.end - piece.begin});
    }
    auto padding = paddingSeeds(segments, copied);
    struct DirectPiece {
        VkBuffer slab;
        VkDeviceSize offset;
        DetileWindow window;
        std::uint64_t linearOffset;
    };
    std::vector<DirectPiece> directPieces;
    std::vector<std::pair<std::size_t, std::size_t>> directRanges(windows.size(), {0, 0});
    struct HoleCopies {
        VkBuffer source;
        VkBuffer slab;
        std::vector<VkBufferCopy> copies;
    };
    std::vector<HoleCopies> holeCopies;
    if (!slabRetiled.empty()) {
        std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
        for (const auto& retiled : slabRetiled) ranges.emplace_back(windows[retiled.window].tiledBegin, windows[retiled.window].tiledEnd);
        const auto holes = uncoveredBytes(ranges);
        for (const auto& retiled : slabRetiled) {
            const auto& window = windows[retiled.window];
            const auto parts = std::span<const AddedPiece>(added).subspan(retiled.first, retiled.last - retiled.first);
            const auto position = scratchPositions[retiled.window];
            const auto length = window.tiledEnd - window.tiledBegin;
            const auto inside = [&](const VkBufferCopy& hole) { return hole.size != 0 && hole.dstOffset >= position && hole.dstOffset + hole.size <= position + length; };
            const auto partCopy = [&](const AddedPiece& part) -> VkBufferCopy& { return slabPieces[part.pieces].copies[part.copy]; };
            const auto partSlab = [&](const AddedPiece& part) { return slabPieces[part.pieces].slab->buffer; };
            std::uint64_t holeBytes = 0, sourcedBytes = 0;
            for (const auto& [first, last] : holes) {
                const auto begin = std::max(first, window.tiledBegin);
                const auto end = std::min(last, window.tiledEnd);
                if (begin < end) holeBytes += end - begin;
            }
            bool sameSlabMoved = false;
            for (const auto& [source, copies] : padding.copies) {
                for (const auto& hole : copies) {
                    if (!inside(hole)) continue;
                    sourcedBytes += hole.size;
                    const auto holeBegin = window.tiledBegin + (hole.dstOffset - position);
                    for (const auto& part : parts) {
                        const auto from = std::max(holeBegin, part.begin);
                        const auto to = std::min(holeBegin + hole.size, part.end);
                        if (from < to && source == partSlab(part) && hole.srcOffset + (from - holeBegin) != partCopy(part).dstOffset + (from - part.begin)) sameSlabMoved = true;
                    }
                }
            }
            if (sourcedBytes != holeBytes || sameSlabMoved) continue;
            for (auto& [source, copies] : padding.copies) {
                for (auto& hole : copies) {
                    if (!inside(hole)) continue;
                    const auto holeBegin = window.tiledBegin + (hole.dstOffset - position);
                    for (const auto& part : parts) {
                        const auto from = std::max(holeBegin, part.begin);
                        const auto to = std::min(holeBegin + hole.size, part.end);
                        if (from >= to || source == partSlab(part)) continue;
                        const auto slab = partSlab(part);
                        auto entry = std::find_if(holeCopies.begin(), holeCopies.end(), [&](const HoleCopies& entry) { return entry.source == source && entry.slab == slab; });
                        if (entry == holeCopies.end()) entry = holeCopies.insert(holeCopies.end(), {source, slab, {}});
                        entry->copies.push_back({hole.srcOffset + (from - holeBegin), partCopy(part).dstOffset + (from - part.begin), to - from});
                    }
                    hole.size = 0;
                }
            }
            const auto firstPiece = directPieces.size();
            for (const auto& part : parts) {
                auto& copy = partCopy(part);
                if (parts.size() == 1) {
                    directPieces.push_back({partSlab(part), copy.dstOffset, window.window, 0});
                } else {
                    const std::pair<std::uint64_t, std::uint64_t> run{part.begin, part.end};
                    const auto narrowed = sliceWindows(std::span(&run, 1));
                    Require(narrowed.size() <= 1, "a storage write-back slab piece is not one window");
                    if (!narrowed.empty()) directPieces.push_back({partSlab(part), copy.dstOffset, narrowed.front().window, narrowed.front().window.linearBase - window.window.linearBase});
                }
                copy.size = 0;
            }
            directRanges[retiled.window] = {firstPiece, directPieces.size()};
            slabRetiles.fetch_add(1, std::memory_order_relaxed);
        }
        for (auto& pieces : slabPieces) std::erase_if(pieces.copies, [](const VkBufferCopy& copy) { return copy.size == 0; });
        for (auto& entry : padding.copies) std::erase_if(entry.second, [](const VkBufferCopy& copy) { return copy.size == 0; });
        std::erase_if(padding.copies, [](const auto& entry) { return entry.second.empty(); });
    }
    // A queued label or key store inside a seeded unit lands before the seed copies the import.
    auto flushBegin = firstStored;
    auto flushEnd = lastStored;
    for (const auto& seed : seeds) {
        flushBegin = std::min(flushBegin, seed.begin);
        flushEnd = std::max(flushEnd, seed.end);
    }
    const bool direct = singlePass();
    auto linear = direct ? nullptr : std::make_shared<DeviceBuffer>(context, static_cast<std::size_t>(linearTotal), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    const bool scratchUsed = std::any_of(directRanges.begin(), directRanges.end(), [](const auto& range) { return range.first == range.second; }) || std::any_of(slabPieces.begin(), slabPieces.end(), [](const SlabPieces& pieces) { return !pieces.copies.empty(); }) || std::any_of(importCopies.begin(), importCopies.end(), [](const auto& copies) { return !copies.empty(); }) || !saves.empty() || !padding.copies.empty() || !seeds.empty();
    auto tiledScratch = scratchUsed ? std::make_shared<DeviceBuffer>(context, static_cast<std::size_t>(scratchTotal), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT) : nullptr;
    detiler.BeginBatch();
    auto* recorder = recorderFor(context);
    std::unique_ptr<CommandBatch> batch;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkAccessFlags covered = 0;
    VkPipelineStageFlags coveredStages = 0;
    auto timing = Recorder::NoTiming;
    if (recorder != nullptr) {
        recorder->FlushKeyStoresOverlapping(flushBegin, static_cast<std::size_t>(flushEnd - flushBegin));
        recorder->FlushStoresOverlapping(flushBegin, static_cast<std::size_t>(flushEnd - flushBegin));
        commands = recorder->Commands(PassBreak::WriteBack, &covered, &coveredStages);
        timing = recorder->BeginGpuTiming(Recorder::CommandClass::StorageWriteBack);
        if (linear) recorder->Keep(linear, linear->Size());
        if (tiledScratch) recorder->Keep(tiledScratch, tiledScratch->Size());
        for (const auto& pieces : slabPieces) recorder->Keep(pieces.slab);
        for (const auto& slab : padding.slabs) recorder->Keep(slab);
        if (auto self = weak_from_this().lock()) keepStorageTexture(*recorder, std::move(self));
        Recorder::CountBarriers(Recorder::CommandClass::StorageWriteBack, (direct ? 3 : 4) - (tiledScratch ? 0 : 1));
        if (Recorder::BarrierValidate()) {
            const std::pair<VkImage, bool> read{image, false};
            std::vector<std::pair<std::uint64_t, std::uint64_t>> seedReads;
            for (const auto& seed : seeds) seedReads.emplace_back(seed.begin, seed.end);
            seedReads.insert(seedReads.end(), padding.importReads.begin(), padding.importReads.end());
            recorder->NoteAccess(Recorder::CommandClass::StorageWriteBack, Recorder::Access{seedReads, imported, std::span(&read, 1), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT});
        }
    } else {
        batch = std::make_unique<CommandBatch>(context);
        commands = batch->Handle();
    }
    VkImageMemoryBarrier toSource{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toSource.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    toSource.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    toSource.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    toSource.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    toSource.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSource.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSource.image = image;
    toSource.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, descriptor.mipCount, 0, VK_REMAINING_ARRAY_LAYERS};
    if (!direct) context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toSource);
    if (!seeds.empty() || !padding.copies.empty() || !holeCopies.empty()) {
        // The seeded units' import bytes (every earlier writer of them, host stores included)
        // precede the seed copies; the previous command's trailing barrier may have covered that.
        constexpr VkAccessFlags transferAccess = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        const bool transferStageCovered = (coveredStages & (VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT)) != 0;
        if (recorder != nullptr && transferStageCovered && (covered & transferAccess) == transferAccess && Recorder::MergeBarriers()) {
            Recorder::CountMerged(Recorder::CommandClass::StorageWriteBack);
        } else {
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, transferAccess);
            Recorder::CountBarriers(Recorder::CommandClass::StorageWriteBack);
        }
        for (const auto& [begin, end, slab, import] : seeds) {
            // The piece's own slab (a seeded unit is one the piece covers partly).
            const VkBufferCopy seed{HostImportOffset(*import, begin), SlabOffset(*import, *slab, begin), end - begin};
            context.Resolved(&DeviceFunctions::cmdCopyBuffer, "vkCmdCopyBuffer")(commands, import->buffer, slab->buffer, 1, &seed);
            NoteShadowSeed(begin, end);
        }
        // The padding's current bytes, under the retile that follows (the import-ready barrier
        // orders the scratch writes).
        for (const auto& [source, copies] : padding.copies) {
            context.Resolved(&DeviceFunctions::cmdCopyBuffer, "vkCmdCopyBuffer")(commands, source, tiledScratch->Handle(), static_cast<std::uint32_t>(copies.size()), copies.data());
            paddingSeedCopies.fetch_add(copies.size(), std::memory_order_relaxed);
        }
        for (const auto& [source, slab, copies] : holeCopies) context.Resolved(&DeviceFunctions::cmdCopyBuffer, "vkCmdCopyBuffer")(commands, source, slab, static_cast<std::uint32_t>(copies.size()), copies.data());
    }
    const VkMemoryBarrier importReady{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT};
    if (direct) {
        VkImageMemoryBarrier toRead = toSource;
        toRead.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        toRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        toRead.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        const BarrierMask ready{VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, importReady.srcAccessMask | toRead.srcAccessMask, importReady.dstAccessMask | toRead.dstAccessMask, toRead.oldLayout != toRead.newLayout, toRead.srcQueueFamilyIndex != toRead.dstQueueFamilyIndex};
        const bool ordered = recorder != nullptr && seeds.empty() && padding.copies.empty() && holeCopies.empty() && Recorder::ElideCovered(Recorder::CommandClass::StorageWriteBack, ready, covered, coveredStages);
        if (!ordered) context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &importReady, 0, nullptr, 1, &toRead);
        for (std::size_t i = 0; i < windows.size(); ++i) {
            const auto& window = windows[i];
            auto retile = window.window;
            retile.pipeBankXor = descriptor.pipeBankXor;
            for (auto k = directRanges[i].first; k < directRanges[i].second; ++k) {
                auto piece = directPieces[k].window;
                piece.pipeBankXor = descriptor.pipeBankXor;
                detiler.DispatchImage(commands, descriptor.tileMode, elementBytes, directPieces[k].slab, directPieces[k].offset, elementLayerView(window.level, window.layer), mips[window.level], true, window.layer, piece);
            }
            if (directRanges[i].first == directRanges[i].second) detiler.DispatchImage(commands, descriptor.tileMode, elementBytes, tiledScratch->Handle(), scratchPositions[i], elementLayerView(window.level, window.layer), mips[window.level], true, window.layer, retile);
        }
        singlePassMoves.fetch_add(1, std::memory_order_relaxed);
    } else {
        std::vector<VkBufferImageCopy> regions;
        for (std::size_t i = 0; i < windows.size(); ++i) {
            for (auto region : windows[i].regions) {
                region.bufferOffset += linearPositions[i];
                regions.push_back(region);
            }
        }
        context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, linear->Handle(), static_cast<std::uint32_t>(regions.size()), regions.data());
        const auto linearRead = WholeBufferBarrier(linear->Handle(), VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &importReady, 1, &linearRead, 0, nullptr);
        for (std::size_t i = 0; i < windows.size(); ++i) {
            const auto& window = windows[i];
            auto retile = window.window;
            retile.pipeBankXor = descriptor.pipeBankXor;
            for (auto k = directRanges[i].first; k < directRanges[i].second; ++k) {
                auto piece = directPieces[k].window;
                piece.pipeBankXor = descriptor.pipeBankXor;
                detiler.Dispatch(commands, descriptor.tileMode, elementBytes, linear->Handle(), linearPositions[i] + directPieces[k].linearOffset, directPieces[k].slab, directPieces[k].offset, mips[window.level], true, window.layer, false, piece);
            }
            if (directRanges[i].first == directRanges[i].second) detiler.Dispatch(commands, descriptor.tileMode, elementBytes, linear->Handle(), linearPositions[i], tiledScratch->Handle(), scratchPositions[i], mips[window.level], true, window.layer, false, retile);
        }
    }
    if (tiledScratch) {
        // The retiled scratch (and a seed's slab bytes, which the scratch copies overwrite in
        // part) precede the copies into the slabs and the import.
        const VkMemoryBarrier scratchDone{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT};
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &scratchDone, 0, nullptr, 0, nullptr);
        const auto copyBuffer = context.Resolved(&DeviceFunctions::cmdCopyBuffer, "vkCmdCopyBuffer");
        for (const auto& pieces : slabPieces) {
            if (!pieces.copies.empty()) copyBuffer(commands, tiledScratch->Handle(), pieces.slab->buffer, static_cast<std::uint32_t>(pieces.copies.size()), pieces.copies.data());
        }
        for (std::size_t segment = 0; segment < segments.size(); ++segment) {
            if (!importCopies[segment].empty()) copyBuffer(commands, tiledScratch->Handle(), segments[segment].import->buffer, static_cast<std::uint32_t>(importCopies[segment].size()), importCopies[segment].data());
        }
        if (!saves.empty()) copyBuffer(commands, tiledScratch->Handle(), save->Handle(), static_cast<std::uint32_t>(saves.size()), saves.data());
    }
    VkImageMemoryBarrier backToGeneral = toSource;
    backToGeneral.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    backToGeneral.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    backToGeneral.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    backToGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    // Transfer writes are in the destination mask too: a following publish or detile of the slabs
    // merges its leading barrier.
    constexpr VkAccessFlags storedAccess = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_READ_BIT;
    const VkMemoryBarrier stored{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT, storedAccess};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &stored, 0, nullptr, direct ? 0u : 1u, &backToGeneral);
    if (batch) {
        batch->SubmitAndWait();
    } else {
        recorder->EndGpuTiming(timing, storedBytes);
        recorder->MarkCovered(storedAccess);
        // Only the pieces written into the import are stores a CPU reader must wait for; the
        // shadowed ones reach it through a publish, which notes its own.
        if (!imported.empty()) recorder->NoteStampedWrites(imported);
    }
    partialWriteBacks.fetch_add(1, std::memory_order_relaxed);
    partialWriteBackBytes.fetch_add(storedBytes, std::memory_order_relaxed);
    return storedBytes;
}

std::vector<VkBufferImageCopy> StorageTexture::CopyRegions(const std::vector<bool>* layers) const {
    std::vector<VkBufferImageCopy> regions;
    for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
        if (layers != nullptr && !(*layers)[layer]) continue;
        for (std::uint32_t level = 0; level < descriptor.mipCount; ++level) {
            if (!geometry.HasLayer(level, layer)) continue;
            const auto& mip = mips[level];
            VkBufferImageCopy region{};
            region.bufferOffset = layer * sliceLinearBytes + mip.linearOffset;
            region.bufferRowLength = mip.pitchBytes / BytesPerElement(descriptor.format) * BlockWidth(descriptor.format);
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, geometry.CopyLayer(layer), 1};
            region.imageOffset = {0, 0, geometry.CopyDepth(layer)};
            region.imageExtent = {std::max(descriptor.width >> level, 1u), std::max(descriptor.height >> level, 1u), 1u};
            regions.push_back(region);
        }
    }
    return regions;
}

bool StorageTexture::overlaps(std::uint64_t address, std::size_t bytes) const {
    return address < descriptor.baseAddress + guestBytes && descriptor.baseAddress < address + bytes;
}

bool StorageTexture::pendingUnitsOverlap(std::uint64_t address, std::size_t bytes) const {
    if (bytes == 0 || guestBytes == 0 || !overlaps(address, bytes)) return false;
    const auto base = descriptor.baseAddress;
    const auto tail = base + guestBytes - 1;
    const auto lastAddress = (bytes - 1) <= (tail - address) ? address + (bytes - 1) : tail;
    if (!blocksResolved.empty()) {
        const auto firstBlock = static_cast<std::size_t>(std::max(address, base) / 65536 - base / 65536);
        if (blocksResolved.AllIn(firstBlock, static_cast<std::size_t>(lastAddress / 65536 - base / 65536) - firstBlock + 1)) return false;
    }
    if (trackedLayers <= 1 || trackedLayerBytes == 0) return layerPending.Any();
    const auto first = address <= base ? std::size_t{0} : static_cast<std::size_t>((address - base) / trackedLayerBytes);
    if (first >= trackedLayers) return false;
    const auto last = std::min<std::size_t>(static_cast<std::size_t>((lastAddress - base) / trackedLayerBytes), trackedLayers - 1);
    return layerPending.AnyIn(first, last - first + 1);
}

bool StorageTexture::pendingOverlapsRange(std::uint64_t address, std::size_t bytes) const {
    if (bytes == 0 || !overlaps(address, bytes)) return false;
    if (storesWhole()) return layerPending.Any();
    return pendingUnitsOverlap(address, bytes);
}

bool StorageTexture::PendingOverlapsRange(std::uint64_t address, std::size_t bytes) const {
    return pendingOverlapsRange(address, bytes);
}

bool StorageTexture::overlapsLive(std::uint64_t address, std::size_t bytes) const {
    return !released && guestBytes != 0 && overlaps(address, bytes);
}

// A fill of this image's DCC keys starts at the dccAddress and is at least one key per 256 guest
// bytes. While any live image overlaps the fill (`overlapped`), it must also stay inside the key extent
// (DccKeyCount, the pipe-aligned count, at least guestBytes / 256): the bytes past the keys may be
// memory the overlapping image owns, so a longer fill is not a key fill. The bound is inferred, not
// measured (docs/dev/TechnicalDebt.md). With nothing overlapping, the length rule alone decides, as
// it did before the bound.
bool StorageTexture::keysFillMatches(std::uint64_t address, std::size_t bytes, bool overlapped) const {
    constexpr std::uint64_t keyBytes = 256;
    if (released || descriptor.dccAddress != address || guestBytes / keyBytes == 0 || bytes < guestBytes / keyBytes) return false;
    return !overlapped || bytes <= DccKeyCount(descriptor, guestBytes);
}

bool StorageTexture::keysReplacedByClear() const {
    const auto keyCount = DccKeyBytes(guestBytes);
    if (keyCount == 0 || keyProof.generation == 0 || keyProof.keys != uploadedKeys || !GuestMemory::GpuMutex().HeldByThisThread()) return false;
    if (auto* recorder = Recorder::Active(); recorder != nullptr && recorder->PendingWriteOverlaps(descriptor.dccAddress, keyCount)) return false;
    if (!GuestMemory::CpuWroteSince(descriptor.dccAddress, keyCount, keyProof.generation)) return false;
    const auto keys = ReadDccKeys(descriptor.dccAddress, guestBytes);
    return IsDccClear(keys) && keys != uploadedKeys;
}

void StorageTexture::RequireDccKeysWritableForFirstWrite() const {
    if (descriptor.dccAddress != 0 && (IsDccClear(uploadedKeys) || uploadedKeys == DccKeys::ClearSingle) && !IsDccClear(filledKeys) && !keysReplacedByClear()) {
        RequireDccKeysWritable(descriptor.dccAddress, guestBytes, DccKeyCount(descriptor, guestBytes));
    }
}

void StorageTexture::MarkDirty(std::optional<std::uint64_t> streamPosition) {
    if (descriptor.dccAddress != 0 && (IsDccClear(uploadedKeys) || uploadedKeys == DccKeys::ClearSingle) && !IsDccClear(filledKeys)) {
        traceKeyStore("first write", descriptor, guestBytes);
        RequireDccKeysWritableForFirstWrite();
        if (!keysReplacedByClear()) MarkDccUncompressed(context, descriptor.dccAddress, guestBytes, DccKeyCount(descriptor, guestBytes));
        uploadedKeys = DccKeys::Uncompressed;
    }
    markLayersPending(0, trackedLayers, true, streamPosition);
}

void StorageTexture::MarkSliceDirty(std::uint32_t slice, std::uint32_t count) {
    if (geometry.thick || geometry.levelMajor || geometry.imageLayers <= 1 || count == 0 || slice >= geometry.imageLayers || count > geometry.imageLayers - slice || geometry.layerBytes == 0 || trackedLayerBytes == 0 || descriptor.dccAddress != 0) {
        MarkDirty();
        return;
    }
    const auto begin = geometry.GuestLayerOffset(slice);
    const auto first = static_cast<std::uint32_t>(begin / trackedLayerBytes);
    const auto last = static_cast<std::uint32_t>(std::min<std::uint64_t>((begin + geometry.layerBytes * count + trackedLayerBytes - 1) / trackedLayerBytes, trackedLayers));
    if (first >= last) {
        MarkDirty();
        return;
    }
    markLayersPending(first, last - first);
}

bool StorageTexture::anyLayerPending() const {
    return layerPending.Any();
}

std::uint64_t StorageTexture::advanceUnchanged(std::uint32_t unit, std::uint64_t to) {
    if (unit < unwatchHash.size() && unwatchHash[unit].generation != 0 && unwatchHash[unit].generation == layerGeneration[unit]) unwatchHash[unit].generation = to;
    return to;
}

void StorageTexture::refreshGeneration() {
    generation = *std::min_element(layerGeneration.begin(), layerGeneration.end());
}

std::uint64_t StorageTexture::GenerationFor(std::uint64_t address, std::uint64_t bytes) const {
    const bool discarding = storesMayDiscard.load(std::memory_order_acquire);
    if (layerBehind.empty() && !discarding && !layerBeneath.Any() && generation != 0) return generation;
    std::optional<std::uint64_t> oldest;
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        const auto begin = layerBegin(layer);
        if (address >= begin + layerBytes(layer) || begin >= address + bytes) continue;
        if (!layerBehind.empty() && layerBehind[layer]) return 0;
        if (discarding && discardingUnits[layer]) return 0;
        if (layerPending[layer] && layerBeneath[layer]) return 0;
        oldest = std::min(oldest.value_or(layerGeneration[layer]), layerGeneration[layer]);
    }
    return oldest.value_or(generation);
}

std::uint64_t StorageTexture::collectedLayerGeneration(std::uint32_t layer, std::uint64_t whole, bool uncached) const {
    if (whole != 0 || trackedLayers <= 1) return whole;
    const auto begin = layerBegin(layer);
    const auto bytes = static_cast<std::size_t>(layerBytes(layer));
    return uncached ? GuestMemory::CollectWritesUncached(begin, bytes) : GuestMemory::CollectWrites(begin, bytes);
}

void StorageTexture::noteLayersBehind(std::uint32_t firstLayer, std::uint32_t lastLayer, const std::vector<bool>& outside) {
    if (layerBehind.size() != trackedLayers) layerBehind.assign(trackedLayers, false);
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (layer >= firstLayer && layer < lastLayer) layerBehind[layer] = false;
        else if (layer < outside.size() && outside[layer]) layerBehind[layer] = true;
    }
    const auto layersEnd = layerBegin(lastLayer - 1) + layerBytes(lastLayer - 1);
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 2> ranges{{{descriptor.baseAddress, layerBegin(firstLayer)}, {layersEnd, descriptor.baseAddress + guestBytes}}};
    for (const auto& [from, to] : ranges) {
        if (to <= from) continue;
        for (const auto& other : overlappingPending(from, static_cast<std::size_t>(to - from))) {
            const bool whole = other->storesWhole();
            for (std::uint32_t unit = 0; unit < other->trackedLayers; ++unit) {
                if (!whole && !other->layerPending[unit]) continue;
                const auto begin = std::max(from, other->layerBegin(unit));
                const auto end = std::min(to, other->layerBegin(unit) + other->layerBytes(unit));
                if (end <= begin) continue;
                const auto first = static_cast<std::uint32_t>((begin - descriptor.baseAddress) / trackedLayerBytes);
                const auto last = static_cast<std::uint32_t>(std::min<std::uint64_t>((end - descriptor.baseAddress + trackedLayerBytes - 1) / trackedLayerBytes, trackedLayers));
                for (auto layer = first; layer < last; ++layer) layerBehind[layer] = true;
            }
        }
    }
    if (std::none_of(layerBehind.begin(), layerBehind.end(), [](bool behind) { return behind; })) layerBehind.clear();
}

namespace {

struct WriteRecords {
    std::mutex mutex;
    std::unordered_map<std::uint64_t, StorageTexture::WriteRecord> byAddress;
    std::uint64_t serial = 0;
};

WriteRecords& LayoutWrites() {
    static WriteRecords records;
    return records;
}

}

std::optional<StorageTexture::WriteRecord> StorageTexture::LastWrite(std::uint64_t address) {
    auto& records = LayoutWrites();
    std::lock_guard lock(records.mutex);
    const auto found = records.byAddress.find(address);
    if (found == records.byAddress.end()) return std::nullopt;
    return found->second;
}

namespace {
std::atomic<std::uint64_t> flipSerial{0};
std::atomic<std::uint64_t> occasionalLabelStores{0};
std::atomic<std::uint64_t> completionLabelStores{0};
}

void StorageTexture::NoteFlip() {
    flipSerial.fetch_add(1, std::memory_order_relaxed);
}

std::uint64_t StorageTexture::FlipSerial() {
    return flipSerial.load(std::memory_order_relaxed);
}

std::uint64_t StorageTexture::OccasionalLabelStores() {
    return occasionalLabelStores.load(std::memory_order_relaxed);
}

std::uint64_t StorageTexture::CompletionLabelStores() {
    return completionLabelStores.load(std::memory_order_relaxed);
}

bool StorageTexture::hasTiledReadbackEdges() const {
    if (descriptor.tileMode == TextureTileMode::kLinear || guestBytes <= SmallStoreBytes || guestBytes > OccasionalStoreBytes) return false;
    constexpr std::uint64_t writebackUnitBytes = 64 * 1024;
    const auto end = descriptor.baseAddress + guestBytes;
    return descriptor.baseAddress % writebackUnitBytes != 0 || end % writebackUnitBytes != 0;
}

void StorageTexture::noteGpuWrite(std::uint32_t first, std::uint32_t count) {
    if (gpuWrittenAt.size() != trackedLayers) {
        gpuWrittenAt.assign(trackedLayers, 0);
        pendingSnapshotHeld.assign(trackedLayers, false);
    }
    const auto last = std::min<std::uint32_t>(first + count, trackedLayers);
    const bool starts = first < last && !layerPending.AllIn(first, last - first);
    if (!starts) {
        const auto stamp = GuestMemory::WriteWatched() ? GuestMemory::TrackerGeneration() : 0u;
        if (first < last) std::fill(gpuWrittenAt.begin() + first, gpuWrittenAt.begin() + last, stamp);
        return;
    }
    bool snapshot = guestBytes <= GenerationBaselineBytes && GuestMemory::Watched(descriptor.baseAddress, static_cast<std::size_t>(guestBytes)) && !MultisampleColorTargetOverlaps(descriptor.baseAddress, guestBytes);
    for (std::uint32_t unit = 0; snapshot && unit < trackedLayers; ++unit) snapshot = unitSettled(unit);
    if (snapshot && pendingSnapshot.size() != guestBytes) pendingSnapshot.assign(static_cast<std::size_t>(guestBytes), std::byte{0});
    const auto stamp = GuestMemory::WriteWatched() ? GuestMemory::TrackerGeneration() : 0u;
    for (auto layer = first; layer < last; ++layer) {
        const auto begin = layerBegin(layer);
        const auto bytes = static_cast<std::size_t>(layerBytes(layer));
        gpuWrittenAt[layer] = stamp;
        if (layerPending[layer]) continue;
        pendingSnapshotHeld[layer] = false;
        if (!snapshot) continue;
        GuestMemory::ReadCommittedUnsynced(begin, std::span<std::byte>(pendingSnapshot).subspan(static_cast<std::size_t>(begin - descriptor.baseAddress), bytes));
        pendingSnapshotHeld[layer] = true;
    }
}

bool StorageTexture::keepGuestNewer(const std::vector<bool>& layers, std::vector<std::pair<std::uint64_t, std::uint64_t>>& stores, std::vector<bool>& skippedLayer, std::vector<bool>& cutLayer, bool byPage) {
    static const bool disabled = std::getenv("APS5_NO_GUEST_NEWER_KEEP") != nullptr;
    if (disabled || stores.empty() || gpuWrittenAt.size() != trackedLayers) return false;
    const std::uint64_t unit = !blockUnits ? 16u : byPage ? GuestMemory::DigestPageBytes : trackedLayerBytes;
    const auto base = descriptor.baseAddress;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> guarded;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> written, unproven, aliased;
    std::vector<std::byte> now;
    std::uint64_t exact = 0, paged = 0;
    const auto guard = [&](std::uint64_t from, std::uint64_t to) {
        from = base + (from - base) / unit * unit;
        to = std::min(base + guestBytes, base + (to - base + unit - 1) / unit * unit);
        if (!guarded.empty() && guarded.back().first <= from && guarded.back().second >= from) guarded.back().second = std::max(guarded.back().second, to);
        else guarded.emplace_back(from, to);
    };
    const auto heldAt = [&](std::uint32_t layer) {
        return !blockUnits && pendingSnapshotHeld[layer] && pendingSnapshot.size() == guestBytes;
    };
    ForEachWriteQuerySpan({base, trackedLayerBytes, guestBytes}, layers, gpuWrittenAt, heldAt, [&](const WriteQuerySpan& span) {
        if (span.held) unproven.clear();
        GuestMemory::CollectWrittenBlocks(span.begin, static_cast<std::size_t>(span.end - span.begin), span.since, written, !span.held, span.held ? nullptr : &unproven);
        // Blocks only a failed walk stamped stay with the results while their bytes equal the saved ones.
        for (const auto& [begin, end] : unproven) {
            for (auto at = begin; at < end;) {
                const auto stop = std::min(end, (at / 65536u + 1u) * 65536u);
                std::array<std::uint8_t, 1> changed{GuestMemory::BlockWritten};
                if (!compareUntracked(at, static_cast<std::size_t>(stop - at), changed) || changed[0] != GuestMemory::BlockUnchanged) {
                    guard(at, stop);
                    paged += stop - at;
                }
                at = stop;
            }
        }
        for (const auto& [begin, end] : written) {
            if (!span.held) {
                guard(begin, end);
                paged += end - begin;
                continue;
            }
            now.resize(static_cast<std::size_t>(end - begin));
            GuestMemory::ReadCommittedUnsynced(begin, now);
            const auto* before = pendingSnapshot.data() + (begin - base);
            for (auto at = begin; at < end;) {
                const auto stop = std::min(end, base + ((at - base) / 16u + 1u) * 16u);
                if (std::memcmp(now.data() + (at - begin), before + (at - begin), static_cast<std::size_t>(stop - at)) != 0) {
                    guard(at, stop);
                    exact += stop - at;
                }
                at = stop;
            }
        }
        aliased.clear();
        GuestMemory::AliasWrittenRanges(span.begin, static_cast<std::size_t>(span.end - span.begin), span.since, aliased);
        for (const auto& [begin, end] : aliased) {
            guard(begin, end);
            paged += end - begin;
        }
    });
    if (guarded.empty()) return false;
    std::sort(guarded.begin(), guarded.end());
    std::vector<std::pair<std::uint64_t, std::uint64_t>> merged;
    for (const auto& range : guarded) {
        if (!merged.empty() && merged.back().second >= range.first) merged.back().second = std::max(merged.back().second, range.second);
        else merged.push_back(range);
    }
    std::vector<std::pair<std::uint64_t, std::uint64_t>> kept;
    std::uint64_t removed = 0;
    std::uint64_t firstKept = 0;
    std::size_t next = 0;
    for (const auto& [from, to] : stores) {
        auto at = from;
        while (next < merged.size() && merged[next].second <= at) ++next;
        for (auto index = next; index < merged.size() && merged[index].first < to && at < to; ++index) {
            const auto cutFrom = std::max(at, merged[index].first);
            const auto cutTo = std::min(to, merged[index].second);
            if (cutFrom >= cutTo) continue;
            if (at < cutFrom) kept.emplace_back(at, cutFrom);
            if (removed == 0) firstKept = cutFrom;
            removed += cutTo - cutFrom;
            for (auto layer = static_cast<std::uint32_t>((cutFrom - base) / trackedLayerBytes); layer < trackedLayers && layerBegin(layer) < cutTo; ++layer) skippedLayer[layer] = cutLayer[layer] = true;
            at = cutTo;
        }
        if (at < to) kept.emplace_back(at, to);
    }
    if (removed == 0) return false;
    stores = std::move(kept);
    const auto count = guestNewerWriteBacks.fetch_add(1, std::memory_order_relaxed) + 1;
    guestNewerExactBytes.fetch_add(exact, std::memory_order_relaxed);
    guestNewerPageBytes.fetch_add(paged, std::memory_order_relaxed);
    if (count <= 8u || count % 1024u == 0u) {
        std::fprintf(stderr, "[gpu] storage image 0x%llx+0x%llx (%s): the write-back leaves %llu bytes to the guest, written after the image's last GPU write (%s, first at +0x%llx); %llu such write-backs so far, %llu bytes found byte by byte against the pending snapshot and %llu by whole pages\n", static_cast<unsigned long long>(base), static_cast<unsigned long long>(guestBytes), flushReason != nullptr ? flushReason : "unnamed", static_cast<unsigned long long>(removed), exact != 0 && paged == 0 ? "byte by byte against the snapshot" : exact == 0 ? "by whole pages, no snapshot" : "partly by pages", static_cast<unsigned long long>(firstKept - base), static_cast<unsigned long long>(count), static_cast<unsigned long long>(guestNewerExactBytes.load(std::memory_order_relaxed)), static_cast<unsigned long long>(guestNewerPageBytes.load(std::memory_order_relaxed)));
    }
    return paged != 0;
}

void StorageTexture::markLayersPending(std::uint32_t first, std::uint32_t count, bool countForFlip, std::optional<std::uint64_t> streamPosition) {
    if (anyUnmapped.load(std::memory_order_acquire)) {
        auto& pending = Pending();
        std::lock_guard lock(pending.mutex);
        for (std::uint32_t layer = first; layer < first + count && layer < layerUnmapped.size(); ++layer) layerUnmapped[layer] = false;
        anyUnmapped.store(std::find(layerUnmapped.begin(), layerUnmapped.end(), true) != layerUnmapped.end(), std::memory_order_release);
    }
    if (count != 0 && !anyLayerPending()) holdsClearFill = false;
    if (count != 0) {
        const auto begin = layerBegin(first);
        const auto end = layerBegin(first + count - 1) + layerBytes(first + count - 1);
        const auto marks = GuestMemory::KnownZeroMarks();
        if (marks != zeroForgetMarks || begin < zeroForgetBegin || end > zeroForgetEnd) {
            GuestMemory::ForgetKnownZero(begin, static_cast<std::size_t>(end - begin));
            if (marks == zeroForgetMarks && begin <= zeroForgetEnd && end >= zeroForgetBegin) {
                zeroForgetBegin = std::min(zeroForgetBegin, begin);
                zeroForgetEnd = std::max(zeroForgetEnd, end);
            } else {
                zeroForgetBegin = begin;
                zeroForgetEnd = end;
            }
            zeroForgetMarks = marks;
        }
    }
    {
        auto& records = LayoutWrites();
        std::lock_guard lock(records.mutex);
        if (records.byAddress.size() >= 65536u) records.byAddress.clear();
        records.byAddress[descriptor.baseAddress] = {descriptor.width, descriptor.height, descriptor.tileMode, descriptor.dimension, descriptor.format, ++records.serial};
    }
    noteGpuWrite(first, count);
    if (count != 0) {
        const auto begin = layerBegin(first);
        const auto bytes = static_cast<std::size_t>(layerBegin(first + count - 1) + layerBytes(first + count - 1) - begin);
        if (!GuestMemory::Accessible(reinterpret_cast<const void*>(begin), bytes, true)) {
            const auto writable = guestWritableRanges(begin, bytes);
            for (auto unit = first; unit < first + count; ++unit) {
                if (writableBytes(writable, unit) == layerBytes(unit)) continue;
                noteDiscarded(unit, writable);
                discardingUnits[unit] = true;
                storesMayDiscard.store(true, std::memory_order_release);
            }
        }
    }
    const bool resolvedRewritten = blocksResolved.Any();
    if (resolvedRewritten) blocksResolved.assign(blocksResolved.size(), false);
    GuestMemory::NoteGpuPending(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    CaptureTrace::Log("image-write image=%llx first=%u count=%u generation=%llu", static_cast<unsigned long long>(descriptor.baseAddress), first, count, static_cast<unsigned long long>(generation));
    ++writes;
    const auto recorded = NextRecordOrder();
    if (first < layerRecorded.size()) {
        const auto units = std::min<std::size_t>(count, layerRecorded.size() - first);
        for (std::size_t unit = 0; unit < units; ++unit) std::atomic_ref(layerRecorded[first + unit]).store(recorded, std::memory_order_relaxed);
        std::fill_n(layerStored.begin() + first, units, false);
    }
    static const bool eager = std::getenv("APS5_EAGER_WRITEBACK") != nullptr || std::getenv("APS5_NO_TEXTURE_CACHE") != nullptr;
    if (countForFlip) {
        const auto flip = flipSerial.load(std::memory_order_relaxed);
        if (writes == 1u || flip != writtenFlip) {
            writtenOccasionally = writes == 1u || (guestBytes <= OccasionalStoreBytes && flip - writtenFlip > OccasionalWriteFlips);
            repeatedWriteThisFlip.store(false, std::memory_order_relaxed);
            writtenFlip = flip;
        } else {
            repeatedWriteThisFlip.store(true, std::memory_order_relaxed);
        }
    }
    std::optional<MapImportGate::PublishHold> publication;
    if (!layerPending.Any()) publication.emplace(descriptor.baseAddress, guestBytes);
    const bool newUnits = !layerPending.AllIn(first, count);
    if (newUnits) {
        std::vector<bool> unsaved;
        bool anyUnsaved = false;
        const bool trims = CommitTrims();
        if (trims) {
            for (std::uint32_t layer = first; layer < first + count && !anyUnsaved; ++layer) anyUnsaved = !layerPending[layer] && !layerOriginal[layer] && (layerGeneration[layer] == 0 || savedTicket[layer] == 0 || keptForCpu(layer));
        }
        if (!trims || anyUnsaved) {
            unsaved.assign(trackedLayers, false);
            anyUnsaved = false;
            for (std::uint32_t layer = first; layer < first + count; ++layer) {
                if (layerPending[layer]) continue;
                if (layerOriginal[layer]) {
                    pendingMiss[layer] = BaselineMiss::SavedBytesDropped;
                    continue;
                }
                auto miss = BaselineMiss::LeftWatchWhilePending;
                if (layerGeneration[layer] != 0 && savedTicket[layer] != 0) miss = BaselineMiss::SaveInFlight;
                else if (layerGeneration[layer] != 0 && !GuestMemory::Watched(layerBegin(layer), static_cast<std::size_t>(layerBytes(layer)))) {
                    awaitRebase(layer);
                    miss = baselineMiss(layer);
                }
                unsaved[layer] = keptForCpu(layer) || miss == BaselineMiss::LeftWatchWhilePending || miss == BaselineMiss::None;
                pendingMiss[layer] = miss == BaselineMiss::None ? BaselineMiss::SavedBytesDropped : miss;
                anyUnsaved = anyUnsaved || unsaved[layer];
            }
        } else {
            for (std::uint32_t layer = first; layer < first + count; ++layer) {
                if (!layerPending[layer]) pendingMiss[layer] = layerOriginal[layer] ? BaselineMiss::SavedBytesDropped : BaselineMiss::SaveInFlight;
            }
        }
        if (anyUnsaved && !GuestMemory::Watched(descriptor.baseAddress, static_cast<std::size_t>(guestBytes))) {
            captureGuestBytes(&unsaved, true);
            for (std::uint32_t layer = first; layer < first + count; ++layer) {
                if (unsaved[layer]) pendingMiss[layer] = BaselineMiss::SavedBytesDropped;
            }
        }
        const auto collectFrom = layerBegin(first);
        const auto collectBytes = static_cast<std::size_t>(layerBegin(first + count - 1) + layerBytes(first + count - 1) - layerBegin(first));
        if (const auto hook = pendingHookForTest.load(std::memory_order_acquire)) hook(collectFrom, collectBytes);
        if (RuntimeSwitches::Set(RuntimeSwitch::NoMemoPendingCollect)) GuestMemory::CollectWritesUncached(collectFrom, collectBytes);
        else GuestMemory::CollectWrites(collectFrom, collectBytes);
        if (!completionKept.empty()) {
            for (std::uint32_t layer = first; layer < first + count; ++layer) {
                if (layerPending[layer]) continue;
                const auto end = layerBegin(layer) + layerBytes(layer);
                for (auto at = layerBegin(layer) & ~std::uint64_t{65535}; at < end; at += 65536) completionKept[static_cast<std::size_t>(at / 65536 - descriptor.baseAddress / 65536)] = 0;
            }
        }
        for (std::uint32_t layer = first; layer < first + count; ++layer) layerBeneath[layer] = layerBeneath[layer] && layerPending[layer];
        layerPending.SetRange(first, count, true);
    }
    if (count != 0) GuestMemory::NoteGpuWrite(layerBegin(first), static_cast<std::size_t>(layerBegin(first + count - 1) + layerBytes(first + count - 1) - layerBegin(first)));
    const auto pendingSince = GuestMemory::TrackerGeneration();
    StampUnkeptUnits(keptAtUnwatch, {descriptor.baseAddress, trackedLayerBytes, guestBytes}, layerGeneration, layerPendingSince, first, count, pendingSince);
    if (layerResultsSince.size() != trackedLayers) layerResultsSince.assign(trackedLayers, 0);
    std::fill_n(layerResultsSince.begin() + first, count, pendingSince);
    // Results of this image now cover the alias's results borrowed into these units: this image
    // stores them, the alias no longer has to (its results, unchanged since the borrow, are in
    // this image's content). An alias written since keeps its own newer results pending.
    if (auto source = borrowedUnits.size() == trackedLayers && borrowedUnits.AnyIn(first, count) ? borrowedFrom.lock() : nullptr; source != nullptr) {
        std::vector<std::pair<std::uint64_t, std::uint64_t>> superseded;
        for (std::uint32_t unit = first; unit < first + count; ++unit) {
            if (!borrowedUnits[unit]) continue;
            borrowedUnits[unit] = false;
            if (source->version != borrowedVersion || unit < borrowedShift || unit - borrowedShift >= source->trackedLayers || !source->layerPending[unit - borrowedShift]) continue;
            source->layerPending[unit - borrowedShift] = false;
            unitsSuperseded.fetch_add(1, std::memory_order_relaxed);
            const auto from = source->layerBegin(unit - borrowedShift);
            superseded.emplace_back(from, from + source->layerBytes(unit - borrowedShift));
        }
        if (!superseded.empty()) {
            takeReadTraps(*source, superseded);
            source->reconcilePending();
        }
    }
    if (!handedOver.empty() || !handedUnits.empty()) supersedeHandedOver(first, count);
    if (eager) {
        publication.reset();
        WriteBack();
        return;
    }
    const auto position = streamPosition.has_value() ? *streamPosition : AgcDriver::DriverDetail::DrawPipeline::StreamPosition();
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    writePosition = position;
    for (auto layer = first; layer < std::min(first + count, trackedLayers); ++layer) layerWritePosition[layer] = position;
    if (!drawingTarget) {
        pendingFromOthers = true;
        if (drawnListed) drawnWhole = true;
    }
    // The active recorder installs a hook that also waits for recorded work; without one (tests),
    // pending storage results alone are flushed.
    if (Recorder::Active() == nullptr) {
        static const bool hooked = [] {
            GuestMemory::SetFlushHook(&FlushHook);
            return true;
        }();
        static_cast<void>(hooked);
    }
    ++version;
    if (const auto format = ResolveTextureFormat(descriptor.format); format == VK_FORMAT_R8_UINT || format == VK_FORMAT_R8_UNORM) eightBitWrites().fetch_add(1, std::memory_order_release);
    const bool wasLent = std::exchange(lent, false);
    if (dirty) {
        if (wasLent || newUnits || resolvedRewritten) BumpPendingSerial();
        return;
    }
    listPending();
    BumpPendingSerial();
}

void StorageTexture::reconcilePending() {
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    const bool any = anyLayerPending();
    if (!any) {
        forgetDrawn();
        pendingSnapshot = {};
        std::fill(pendingSnapshotHeld.begin(), pendingSnapshotHeld.end(), false);
        releaseOwnReadTrap();
    }
    if (any == dirty) return;
    if (any) {
        listPending();
    } else {
        dirty = false;
        pending.textures.remove(this);
    }
    BumpPendingSerial();
}

void StorageTexture::returnSlot() {
    if (!holdsSlot) return;
    if (anyLayerPending()) {
        listPending();
        return;
    }
    holdsSlot = false;
    --Pending().heldSlots;
}

void StorageTexture::listPending() {
    auto& pending = Pending();
    if (holdsSlot) {
        holdsSlot = false;
        --pending.heldSlots;
    } else {
        pending.textures.Reserve(pending.textures.size() + pending.heldSlots + 1);
    }
    dirty = true;
    pending.textures.push_back(this);
}

bool StorageTexture::HasUnstoredResults() const {
    if (std::ranges::any_of(adoptedSources, [](const auto& source) { return source->HasUnstoredResults(); })) return true;
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    return dirty || holdsSlot;
}

bool StorageTexture::Dirty() const {
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    return dirty;
}

constexpr std::size_t MaxDrawnRects = 16;

bool StorageTexture::MarkDrawn(std::uint32_t slice, std::uint32_t count, VkRect2D scissor) {
    struct Drawing {
        bool& flag;
        bool previous;
        ~Drawing() { flag = previous; }
    } drawing{drawingTarget, std::exchange(drawingTarget, true)};
    MarkSliceDirty(slice, count);
    const auto clip = [](std::int64_t value, std::uint32_t limit) { return static_cast<std::uint32_t>(std::clamp<std::int64_t>(value, 0, limit)); };
    const auto left = clip(scissor.offset.x, descriptor.width);
    const auto top = clip(scissor.offset.y, descriptor.height);
    const auto right = clip(std::int64_t{scissor.offset.x} + scissor.extent.width, descriptor.width);
    const auto bottom = clip(std::int64_t{scissor.offset.y} + scissor.extent.height, descriptor.height);
    const bool rectangle = proxyImage == VK_NULL_HANDLE && descriptor.tileMode == TextureTileMode::kLinear && !blockUnits && trackedLayers == 1 && descriptor.mipCount == 1 && arrayLayers == 1 && geometry.imageLayers == 1 && geometry.imageDepth == 1 && !geometry.thick && descriptor.dccAddress == 0;
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    if (!anyLayerPending()) return true;
    if (!drawnListed) {
        drawnListed = true;
        drawnWhole = false;
        drawnRects.clear();
        pending.drawn.push_back({this, guestBytes, std::chrono::steady_clock::now()});
        pending.drawnCount.store(pending.drawn.size(), std::memory_order_release);
    }
    if (!rectangle || pendingFromOthers) drawnWhole = true;
    if (!drawnWhole && right > left && bottom > top) addDrawnRect({left, top, right, bottom});
    return !drawnWhole && drawnRects.size() <= MaxDrawnRects;
}

void StorageTexture::addDrawnRect(DrawnRect rect) {
    const auto inside = [](const DrawnRect& outer, const DrawnRect& inner) { return outer.left <= inner.left && outer.top <= inner.top && inner.right <= outer.right && inner.bottom <= outer.bottom; };
    if (std::any_of(drawnRects.begin(), drawnRects.end(), [&](const DrawnRect& kept) { return inside(kept, rect); })) return;
    for (auto kept = drawnRects.begin(); kept != drawnRects.end();) {
        const bool columns = kept->left == rect.left && kept->right == rect.right && kept->top <= rect.bottom && rect.top <= kept->bottom;
        const bool rows = kept->top == rect.top && kept->bottom == rect.bottom && kept->left <= rect.right && rect.left <= kept->right;
        if (!columns && !rows && !inside(rect, *kept)) {
            ++kept;
            continue;
        }
        rect = {std::min(kept->left, rect.left), std::min(kept->top, rect.top), std::max(kept->right, rect.right), std::max(kept->bottom, rect.bottom)};
        drawnRects.erase(kept);
        kept = drawnRects.begin();
    }
    drawnRects.push_back(rect);
}

void StorageTexture::forgetDrawn() {
    pendingFromOthers = false;
    if (!drawnListed) return;
    drawnListed = false;
    drawnWhole = false;
    drawnRects.clear();
    auto& pending = Pending();
    std::erase_if(pending.drawn, [this](const PendingWrites::Drawn& entry) { return entry.texture == this; });
    pending.drawnCount.store(pending.drawn.size(), std::memory_order_release);
}

void StorageTexture::noteStore(std::uint64_t note) {
    if (note == 0) return;
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    storeNotes.push_back(note);
    if (storeNotes.size() > 8) storeNotes.erase(storeNotes.begin());
}

StorageTexture::DrawnArea StorageTexture::drawnArea() const {
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    if (!drawnListed) return {};
    DrawnArea area{true, !drawnWhole && !pendingFromOthers};
    if (!area.rect || drawnRects.empty()) return area;
    area.left = area.top = std::numeric_limits<std::uint32_t>::max();
    for (const auto& rect : drawnRects) {
        area.left = std::min(area.left, rect.left);
        area.top = std::min(area.top, rect.top);
        area.right = std::max(area.right, rect.right);
        area.bottom = std::max(area.bottom, rect.bottom);
    }
    area.rects = drawnRects;
    return area;
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> StorageTexture::drawnSpans(const DrawnArea& area, std::span<const std::pair<std::uint64_t, std::uint64_t>> keep) const {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> spans;
    if (area.rects.empty()) return spans;
    const auto& mip = mips.front();
    const auto elementBytes = static_cast<std::uint64_t>(BytesPerElement(descriptor.format));
    const auto rowBase = descriptor.baseAddress + mip.tiledOffset;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> columns;
    std::size_t next = 0;
    for (auto row = area.top; row < area.bottom; ++row) {
        columns.clear();
        for (const auto& rect : area.rects) {
            if (rect.top <= row && row < rect.bottom) columns.emplace_back(rect.left, rect.right);
        }
        std::sort(columns.begin(), columns.end());
        const auto rowStart = rowBase + std::uint64_t{row} * mip.pitchBytes;
        for (std::size_t first = 0; first < columns.size();) {
            auto right = columns[first].second;
            auto last = first + 1;
            for (; last < columns.size() && columns[last].first <= right; ++last) right = std::max(right, columns[last].second);
            const auto rowBegin = rowStart + columns[first].first * elementBytes;
            const auto rowEnd = rowStart + right * elementBytes;
            first = last;
            while (next < keep.size() && keep[next].second <= rowBegin) ++next;
            for (auto index = next; index < keep.size() && keep[index].first < rowEnd; ++index) {
                const auto from = std::max(rowBegin, keep[index].first);
                const auto to = std::min(rowEnd, keep[index].second);
                if (from < to) spans.emplace_back(from, to);
            }
        }
    }
    return spans;
}

std::uint64_t StorageTexture::storeDrawnRect(const DrawnArea& area, std::span<const ImportSegment> segments, std::span<const std::pair<std::uint64_t, std::uint64_t>> stores, const std::vector<std::uint32_t>& saveUnits) {
    const auto& mip = mips.front();
    const auto elementBytes = static_cast<std::uint64_t>(BytesPerElement(descriptor.format));
    const auto rowBase = descriptor.baseAddress + mip.tiledOffset;
    const auto width = area.right - area.left;
    const auto height = area.bottom - area.top;
    const auto rowBytes = std::uint64_t{width} * elementBytes;
    const auto hullBegin = stores.front().first;
    const auto hullBytes = static_cast<std::size_t>(stores.back().second - hullBegin);
    std::uint64_t storedBytes = 0;
    for (const auto& [from, to] : stores) storedBytes += to - from;
    auto scratch = std::make_shared<DeviceBuffer>(context, static_cast<std::size_t>(rowBytes * height), VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    auto* recorder = Recorder::Active();
    std::unique_ptr<CommandBatch> batch;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    auto timing = Recorder::NoTiming;
    if (recorder != nullptr) {
        recorder->FlushKeyStoresOverlapping(hullBegin, hullBytes);
        recorder->FlushStoresOverlapping(hullBegin, hullBytes);
        commands = recorder->Commands(PassBreak::WriteBack);
        timing = recorder->BeginGpuTiming(Recorder::CommandClass::StorageWriteBack);
        recorder->Keep(scratch, scratch->Size());
        if (auto self = weak_from_this().lock()) keepStorageTexture(*recorder, std::move(self));
        Recorder::CountBarriers(Recorder::CommandClass::StorageWriteBack, 3);
        if (Recorder::BarrierValidate()) {
            const std::pair<VkImage, bool> read{image, false};
            recorder->NoteAccess(Recorder::CommandClass::StorageWriteBack, Recorder::Access{{}, stores, std::span(&read, 1), VK_PIPELINE_STAGE_TRANSFER_BIT});
        }
    } else {
        batch = std::make_unique<CommandBatch>(context);
        commands = batch->Handle();
    }
    VkImageMemoryBarrier toSource{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toSource.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    toSource.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    toSource.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    toSource.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    toSource.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSource.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSource.image = image;
    toSource.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, descriptor.mipCount, 0, VK_REMAINING_ARRAY_LAYERS};
    const VkMemoryBarrier importReady{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &importReady, 0, nullptr, 1, &toSource);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageOffset = {static_cast<std::int32_t>(area.left), static_cast<std::int32_t>(area.top), 0};
    region.imageExtent = {width, height, 1u};
    context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, scratch->Handle(), 1, &region);
    const auto scratchRead = WholeBufferBarrier(scratch->Handle(), VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1, &scratchRead, 0, nullptr);
    const auto scratchOffset = [&](std::uint64_t address) {
        const auto offset = address - rowBase;
        const auto row = offset / mip.pitchBytes;
        return (row - area.top) * rowBytes + offset - row * mip.pitchBytes - area.left * elementBytes;
    };
    const auto copyBuffer = context.Function<PFN_vkCmdCopyBuffer>("vkCmdCopyBuffer");
    const auto append = [](std::vector<VkBufferCopy>& copies, const VkBufferCopy& copy) {
        if (!copies.empty() && copies.back().srcOffset + copies.back().size == copy.srcOffset && copies.back().dstOffset + copies.back().size == copy.dstOffset) copies.back().size += copy.size;
        else copies.push_back(copy);
    };
    std::uint64_t regions = 0;
    for (const auto& segment : segments) {
        std::vector<VkBufferCopy> copies;
        for (const auto& [from, to] : stores) {
            const auto begin = std::max(from, segment.begin);
            const auto end = std::min(to, segment.end);
            if (begin < end) append(copies, {scratchOffset(begin), HostImportOffset(*segment.import, begin), end - begin});
        }
        if (!copies.empty()) copyBuffer(commands, scratch->Handle(), segment.import->buffer, static_cast<std::uint32_t>(copies.size()), copies.data());
        regions += copies.size();
    }
    if (!saveUnits.empty() || writeBackObserver) {
        if (!saveUnits.empty() && original.size() != guestBytes) original.resize(static_cast<std::size_t>(guestBytes));
        const auto saved = savedBytes->Bytes();
        for (const auto unit : saveUnits) {
            const auto offset = static_cast<std::size_t>(layerBegin(unit) - descriptor.baseAddress);
            std::memcpy(saved.data() + offset, original.data() + offset, static_cast<std::size_t>(layerBytes(unit)));
        }
        std::vector<VkBufferCopy> saves;
        for (const auto& [from, to] : stores) append(saves, {scratchOffset(from), from - descriptor.baseAddress, to - from});
        copyBuffer(commands, scratch->Handle(), savedBytes->Handle(), static_cast<std::uint32_t>(saves.size()), saves.data());
        regions += saves.size();
    }
    drawnStores.fetch_add(1, std::memory_order_relaxed);
    drawnStoreRegions.fetch_add(regions, std::memory_order_relaxed);
    VkImageMemoryBarrier backToGeneral = toSource;
    backToGeneral.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    backToGeneral.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    backToGeneral.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    backToGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    const VkMemoryBarrier stored{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_READ_BIT};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &stored, 0, nullptr, 1, &backToGeneral);
    if (batch) {
        batch->SubmitAndWait();
        return storedBytes;
    }
    recorder->EndGpuTiming(timing, storedBytes);
    recorder->MarkShaderReadsCovered();
    recorder->NotePendingWrite(hullBegin, hullBytes);
    noteStore(recorder->LastWriteNote(hullBegin, hullBytes));
    return storedBytes;
}

bool StorageTexture::CanReclaimCompleted(const Recorder& recorder) const {
    const auto busy = [&](std::uint64_t address, std::size_t bytes) {
        return recorder.PendingWriteOverlaps(address, bytes) || recorder.PendingReadOverlaps(address, bytes);
    };
    const auto bytes = static_cast<std::size_t>(guestBytes);
    return adoptedSources.empty() && !AnyPendingInside(descriptor.baseAddress, bytes, this) &&
        !busy(descriptor.baseAddress, bytes) &&
        (descriptor.dccAddress == 0 || !busy(descriptor.dccAddress, DccKeyCount(descriptor, guestBytes)));
}

void StorageTexture::Flush(const char* reason) {
    for (const auto& source : std::exchange(adoptedSources, {})) source->Flush();
    storeTrappedOverlaps(reason);
    countStorageEviction(reason);
    {
        auto& live = Live();
        std::lock_guard lock(live.mutex);
        released = true;
    }
    auto& pending = Pending();
    {
        std::lock_guard lock(pending.mutex);
        if (!dirty) return;
    }
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
    std::lock_guard gpu(GuestMemory::GpuMutex());
    {
        std::lock_guard lock(pending.mutex);
        if (!dirty) return;
        Grow(pending.flushing, pending.flushing.size() + 1);
        pending.flushing.push_back(this);
        holdsSlot = true;
        ++pending.heldSlots;
        dirty = false;
        pending.textures.remove(this);
        PublishFlushingChange(pending);
    }
    struct Unregister {
        StorageTexture* texture;
        ~Unregister() {
            auto& pending = Pending();
            std::lock_guard lock(pending.mutex);
            texture->returnSlot();
            LeaveFlushing(pending, texture);
            PublishFlushingChange(pending);
        }
    } unregister{this};
    if (const auto hook = flushingRangeHookForTest.load(std::memory_order_acquire)) hook(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    const auto previous = std::exchange(flushReason, reason);
    writeBack(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    flushReason = previous;
}

void StorageTexture::Evict(const char* reason) {
    evicted.store(true, std::memory_order_release);
    for (const auto& source : adoptedSources) source->evicted.store(true, std::memory_order_release);
    Flush(reason);
}

void StorageTexture::appendStoredLayers(std::uint64_t address, std::size_t bytes, std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges) const {
    constexpr std::uint64_t block = 65536;
    constexpr std::size_t runs = 8;
    const auto start = ranges.size();
    const bool all = guardsReads() || (descriptor.dccAddress != 0 && (uploadedKeys != DccKeys::Uncompressed || descriptor.mipCount > 1)) || (blockUnits && !BlockWriteBackEach());
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (!layerPending[layer]) continue;
        const auto begin = layerBegin(layer);
        const auto end = begin + layerBytes(layer);
        if (!all && !(address < end && begin < address + bytes)) continue;
        const auto first = begin / block * block;
        const auto last = (end + block - 1) / block * block;
        if (ranges.size() > start && ranges.back().first <= first && first <= ranges.back().second) ranges.back().second = std::max(ranges.back().second, last);
        else ranges.emplace_back(first, last);
    }
    if (ranges.size() - start <= runs) return;
    auto hull = ranges[start];
    for (auto index = start + 1; index < ranges.size(); ++index) {
        hull.first = std::min(hull.first, ranges[index].first);
        hull.second = std::max(hull.second, ranges[index].second);
    }
    ranges.resize(start);
    ranges.push_back(hull);
}

bool StorageTexture::storesWhole() const {
    if (descriptor.dccAddress == 0) return false;
    if (uploadedKeys != DccKeys::Uncompressed) return true;
    if (holdsClearFill && anyLayerPending()) return true;
    if (descriptor.mipCount <= 1) return false;
    auto& live = Live();
    std::lock_guard lock(live.mutex);
    return std::any_of(live.textures.begin(), live.textures.end(), [this](const StorageTexture* texture) { return texture != this && texture->overlapsLive(descriptor.baseAddress, static_cast<std::size_t>(guestBytes)); });
}

// Whether a pending unit of the image lies inside the range (writeBack's own selection): an image
// listed by FlushPending without one stored nothing and only cost the GPU mutex.
bool StorageTexture::pendingUnitInside(std::uint64_t address, std::size_t bytes) const {
    static const bool pretest = std::getenv("APS5_NO_FLUSH_PRETEST") == nullptr;
    if (!pretest) return true;
    return pendingOverlapsRange(address, bytes);
}

bool LabelTrapBypassed() {
    return GuestMemory::GpuMutex().HeldByThisThread() || CompareHelperServesGpuHolder();
}

bool LabelTrapResolveWaits(std::uint64_t address, std::size_t bytes) {
    if (!AgcDriver::DriverDetail::DrawPipeline::HeldReads(address, bytes)) return false;
    return !GuestWriteWatch::GuestWriteWatchAwaitsReadTrap_nid_postfix(AgcDriver::DriverDetail::DrawPipeline::Queue0().CommitterThread());
}

namespace {

#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
std::atomic<bool> labelTrapsSet{false};

std::uint64_t TrapPage() {
#ifdef _WIN32
    return 4096;
#else
    static const auto page = static_cast<std::uint64_t>(::getpagesize());
    return page;
#endif
}

#ifdef _WIN32
constexpr std::uint64_t TrapShareBytes = 65536;

bool SharesTrapBlocks(const StorageTexture*) {
    return true;
}
#else
const std::uint64_t TrapShareBytes = TrapPage();

bool SharesTrapBlocks(const StorageTexture* other) {
    return other->Descriptor().tileMode == TextureTileMode::kLinear || other->GuestBytes() <= StorageTexture::SmallStoreBytes;
}
#endif

// A texture trap over exactly a label demand page would share that page's trap, and a read of it
// would resolve as a label read, which does not publish the texture, and any other overlap is
// refused: a texture over a demand page is stored instead.
bool TrapTextureReads(std::uint64_t address, std::size_t bytes) {
    if (LabelDemand::NoteImage(static_cast<std::uintptr_t>(address), static_cast<std::uintptr_t>(address + bytes))) return false;
    return GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(static_cast<std::uintptr_t>(address), bytes);
}

void ResolveLabelTrap(std::uintptr_t begin, std::uintptr_t end) {
    if (LabelDemand::Owns(begin, end)) {
        LabelDemand::Resolve(begin, end);
        return;
    }
    const auto bytes = static_cast<std::size_t>(end - begin);
    GuestMemory::FlushGpuWrites(begin, bytes);
    while (LabelTrapResolveWaits(begin, bytes)) {
#ifdef _WIN32
        PreciseSleepUs(50);
#else
        std::this_thread::sleep_for(std::chrono::microseconds(50));
#endif
        GuestMemory::FlushGpuWrites(begin, bytes);
    }
}

bool LabelTrapsEnabled() {
    static const bool enabled = [] {
        if (std::getenv("APS5_NO_LABEL_READ_TRAP") != nullptr || !GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix(&ResolveLabelTrap)) return false;
        GuestWriteWatch::GuestWriteWatchSetReadTrapBypass_nid_postfix(&LabelTrapBypassed);
        GuestWriteWatch::GuestWriteWatchSetReadTrapLock_nid_postfix(+[] { GuestMemory::GpuMutex().lock(); }, +[] { GuestMemory::GpuMutex().unlock(); });
        return true;
    }();
    return enabled;
}
#endif

void waitForIdlePublish(const char* reason) {
    if (reason == nullptr || std::strcmp(reason, "idle") != 0 || Recorder::InCompletion()) return;
    std::lock_guard gpu(GuestMemory::GpuMutex());
    if (auto* recorder = Recorder::Active()) {
        Recorder::CountSync(0);
        recorder->Sync();
    }
}

}

bool LabelReadTrapsReady() {
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
    return LabelTrapsEnabled();
#else
    return false;
#endif
}

namespace {

bool& GpuOrderedFlush() {
    thread_local bool flag = false;
    return flag;
}

bool& GpuOrderedSkipped() {
    thread_local bool flag = false;
    return flag;
}

}

bool StorageTexture::FlushPendingForGpuAccess(std::uint64_t address, std::size_t bytes, const char* reason) {
    return flushPending(address, bytes, nullptr, reason, PublishScope::Whole, nullptr, false, VK_NULL_HANDLE, true);
}

bool StorageTexture::FlushPending(std::uint64_t address, std::size_t bytes, const StorageTexture* except, const char* reason, PublishScope scope, bool* published, bool waited, VkDevice device) {
    return flushPending(address, bytes, except, reason, scope, published, waited, device, false);
}

bool StorageTexture::flushPending(std::uint64_t address, std::size_t bytes, const StorageTexture* except, const char* reason, PublishScope scope, bool* published, bool waited, VkDevice device, bool gpuAccess) {
    if (!FlushDepthPlanes(address, bytes, DepthPlaneScope::Overlapped, scope).empty()) waitForIdlePublish(reason);
    if (published != nullptr) *published = false;
    const auto nothingToStore = [&] {
        auto& pending = Pending();
        if (const auto hook = flushingCheckHookForTest.load(std::memory_order_acquire)) hook(address, bytes);
        if (!pending.textures.SurelyClear(address, bytes)) {
            std::lock_guard lock(pending.mutex);
            const auto* exempt = Refreshing::Get();
            if (pending.textures.MayOverlap(address, bytes)) {
                if (std::any_of(pending.textures.begin(), pending.textures.end(), [&](const StorageTexture* texture) { return texture != except && texture != exempt && texture->overlaps(address, bytes) && texture->pendingUnitInside(address, bytes); })) return false;
                if (!GuestMemory::GpuMutex().HeldByThisThread() && std::any_of(pending.flushing.begin(), pending.flushing.end(), [&](const StorageTexture* texture) { return texture->overlaps(address, bytes); })) return false;
            }
        }
        return scope == PublishScope::None || !AnyShadowedOverlaps(address, bytes);
    };
    if (nothingToStore()) return false;
    std::optional<bool> readByQueuedDraw;
    const auto held = [&](const StorageTexture* texture) {
        using AgcDriver::DriverDetail::DrawPipeline;
        if (const auto* behind = StoredBehind::Get(); behind != nullptr && std::find(behind->begin(), behind->end(), texture) != behind->end()) return true;
        if (!readByQueuedDraw.has_value()) readByQueuedDraw = DrawPipeline::HeldReads(address, bytes);
        if (!*readByQueuedDraw) return false;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> stored;
        texture->appendStoredLayers(address, bytes, stored);
        return std::any_of(stored.begin(), stored.end(), [&](const auto& range) { return DrawPipeline::HeldReads(range.first, static_cast<std::size_t>(range.second - range.first), texture->writePosition); });
    };
    auto& pending = Pending();
    std::unique_lock<GuestMemory::GpuMutexType> selectionHold;
    std::uint64_t selectionWaitNs = 0;
    if (!GuestMemory::GpuMutex().HeldByThisThread()) {
        GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
        if (LookupOutcomes::Profiled()) {
            const auto waitFrom = std::chrono::steady_clock::now();
            selectionHold = std::unique_lock(GuestMemory::GpuMutex());
            selectionWaitNs = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - waitFrom).count());
            selectionHolds.fetch_add(1, std::memory_order_relaxed);
            selectionHoldWaitNs.fetch_add(selectionWaitNs, std::memory_order_relaxed);
        } else {
            selectionHold = std::unique_lock(GuestMemory::GpuMutex());
        }
    }
    // The images stay alive across the scan: their last owner may be a batch's kept list, which
    // another thread releases outside the GPU mutex once the batch completed.
    std::vector<std::shared_ptr<StorageTexture>> flush;
    std::vector<std::uint64_t> ownNotes;
    struct Unregister {
        const std::vector<std::shared_ptr<StorageTexture>>& flush;
        ~Unregister() {
            if (flush.empty()) return;
            auto& pending = Pending();
            std::lock_guard lock(pending.mutex);
            for (const auto& texture : flush) {
                texture->returnSlot();
                LeaveFlushing(pending, texture.get());
            }
            PublishFlushingChange(pending);
        }
    } unregister{flush};
    {
        std::unique_lock lock(pending.mutex);
        while (pending.selectionExcluders != 0 && !GuestMemory::GpuMutex().HeldByThisThread()) {
            lock.unlock();
            GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
            selectionHold = std::unique_lock(GuestMemory::GpuMutex());
            lock.lock();
        }
        const auto* exempt = Refreshing::Get();
        const auto take = [&](StorageTexture* texture) {
            if (flush.size() == flush.capacity()) flush.reserve(std::max<std::size_t>(8, 2 * flush.capacity()));
            Grow(pending.flushing, pending.flushing.size() + 1);
            if (auto alive = texture->weak_from_this().lock()) {
                flush.push_back(std::move(alive));
                pending.flushing.push_back(texture);
                texture->holdsSlot = true;
                ++pending.heldSlots;
            }
            texture->dirty = false;
        };
        for (auto it = pending.textures.MayOverlap(address, bytes) ? pending.textures.begin() : pending.textures.end(); it != pending.textures.end();) {
            auto* texture = *it;
            if (texture != except && texture != exempt && (device == VK_NULL_HANDLE || texture->context.device == device) && texture->overlaps(address, bytes)) {
                if (!texture->pendingUnitInside(address, bytes)) {
                    pretestSkipped.fetch_add(1, std::memory_order_relaxed);
                    ++it;
                    continue;
                }
                if (held(texture)) {
                    queuedReadHeld.fetch_add(1, std::memory_order_relaxed);
                    ++it;
                    continue;
                }
                take(texture);
                if (const auto skips = texture->hookSkips.exchange(0, std::memory_order_relaxed); skips != 0 && texture->skippedResultsInside(address, bytes)) {
                    flushedAfterSkip.fetch_add(1, std::memory_order_relaxed);
                    if (PublishReasonFor(reason) == PublishReason::Hook && texture->hookSkipSite.load(std::memory_order_relaxed) == static_cast<std::uint8_t>(GuestMemory::CurrentReadSite())) flushedAfterSkipSameSite.fetch_add(1, std::memory_order_relaxed);
                }
                it = pending.textures.erase(it);
            } else {
                ++it;
            }
        }
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
        if (!flush.empty() && labelTrapsSet.load(std::memory_order_relaxed)) {
            const auto selected = flush.size();
            for (auto it = pending.textures.begin(); it != pending.textures.end();) {
                auto* texture = *it;
                const auto covers = [&](const std::shared_ptr<StorageTexture>& stored) { return stored->overlaps(texture->descriptor.baseAddress, static_cast<std::size_t>(texture->guestBytes)); };
                const auto shares = [&](const std::shared_ptr<StorageTexture>& stored) { return stored->sharesReadTrap(*texture); };
                if (texture == except || texture == exempt || !texture->guardsReads() || (std::none_of(flush.begin(), flush.begin() + static_cast<std::ptrdiff_t>(selected), covers) && std::none_of(flush.begin(), flush.end(), shares)) || held(texture)) {
                    ++it;
                    continue;
                }
                take(texture);
                pending.textures.erase(it);
                it = pending.textures.begin();
            }
        }
#endif
        if (!flush.empty()) PublishFlushingChange(pending);
        for (const auto& texture : flush) {
            if (texture->drawnListed) ownNotes.insert(ownNotes.end(), texture->storeNotes.begin(), texture->storeNotes.end());
            ownNotes.insert(ownNotes.end(), texture->flushNotes.begin(), texture->flushNotes.end());
        }
    }
    if (flush.empty()) {
        if (selectionHold.owns_lock()) {
            if (LookupOutcomes::Profiled()) {
                selectionHoldsEmpty.fetch_add(1, std::memory_order_relaxed);
                selectionHoldEmptyWaitNs.fetch_add(selectionWaitNs, std::memory_order_relaxed);
            }
            selectionHold.unlock();
        }
        const bool stored = WaitForFlushing(address, bytes, except);
        // Units shadowed over the range (another image's results retiled into the import's unit
        // shadow, or an earlier flush's) still reach the import as the scope asks.
        const bool units = PublishShadowsOnly(address, bytes, scope, reason, waited || stored);
        if (published != nullptr) *published = units;
        return stored;
    }
    if (const auto hook = flushSelectedHookForTest.load(std::memory_order_acquire)) hook();
    if (const auto hook = flushingRangeHookForTest.load(std::memory_order_acquire)) hook(address, bytes);
    // Debug aid: APS5_TRACE_FLUSH names what forces pending results to guest memory.
    static const bool trace = std::getenv("APS5_TRACE_FLUSH") != nullptr;
    if (trace) {
        for (const auto& texture : flush) std::fprintf(stderr, "[flush] image 0x%llx+0x%llx for %s 0x%llx+0x%zx\n", static_cast<unsigned long long>(texture->descriptor.baseAddress), static_cast<unsigned long long>(texture->guestBytes), reason, static_cast<unsigned long long>(address), bytes);
    }
    std::lock_guard gpu(GuestMemory::GpuMutex());
    if (!ownNotes.empty() && (flush.size() != 1 || std::any_of(flush.begin(), flush.end(), [](const std::shared_ptr<StorageTexture>& texture) { return ExistingHostImportFor(texture->context, texture->descriptor.baseAddress, static_cast<std::size_t>(texture->guestBytes)) == nullptr; }))) ownNotes.clear();
    auto* const orderedRecorder = Recorder::Active();
    const auto publishesNothing = [&](const Recorder& active) {
        if (scope == PublishScope::None) return true;
        if (!LiveShadowedRanges(address, bytes, scope).empty()) return false;
        constexpr std::uint64_t block = 65536;
        constexpr auto top = std::numeric_limits<std::uint64_t>::max();
        const auto first = address / block * block;
        const auto end = bytes > top - address ? top : address + bytes;
        const auto last = end > top - block ? end : (end + block - 1) / block * block;
        return active.PendingLeaseSerial(first, static_cast<std::size_t>(last - first)) == 0;
    };
    const auto hasBacking = [](const std::shared_ptr<StorageTexture>& texture) { return texture->StoresThroughImport(); };
    const bool orderedSkip = GpuOrderedFlush() && orderedRecorder != nullptr && !Recorder::InCompletion() && !flush.empty() && std::all_of(flush.begin(), flush.end(), [orderedRecorder, &hasBacking](const std::shared_ptr<StorageTexture>& texture) { return texture->context.device == orderedRecorder->Device() && hasBacking(texture); }) && publishesNothing(*orderedRecorder);
    if (trace) {
        const char* why = orderedSkip ? "skipped" : !GpuOrderedFlush() ? "ordered flush off" : orderedRecorder == nullptr ? "no recorder" : Recorder::InCompletion() ? "in completion" : flush.empty() ? "nothing to flush" : !std::all_of(flush.begin(), flush.end(), [orderedRecorder](const std::shared_ptr<StorageTexture>& texture) { return texture->context.device == orderedRecorder->Device(); }) ? "other device" : !std::all_of(flush.begin(), flush.end(), hasBacking) ? "no host import" : scope != PublishScope::None && !LiveShadowedRanges(address, bytes, scope).empty() ? "live shadowed ranges" : "pending lease writer";
        std::fprintf(stderr, "[flush-skip] %s: %s\n", reason, why);
    }
    if (orderedSkip) {
        GpuOrderedSkipped() = true;
        orderedFlushSkips.fetch_add(1, std::memory_order_relaxed);
    }
    if (flushFailureForTest.exchange(false, std::memory_order_acq_rel)) {
        for (const auto& texture : flush) texture->reconcilePending();
        flushFailureFiredForTest.store(GpuOrderedFlush() ? 2 : 1, std::memory_order_release);
        throw std::runtime_error("StorageTexture::FlushPending: injected failure for a test");
    }
    if (auto* recorder = Recorder::Active(); !orderedSkip && recorder != nullptr && !Recorder::InCompletion()) {
        try {
            static const bool wholeRange = std::getenv("APS5_FLUSH_WAIT_WHOLE_RANGE") != nullptr;
            const bool publishes = !wholeRange && scope != PublishScope::None;
            std::vector<std::pair<std::uint64_t, std::uint64_t>> stored;
            const auto waitRanges = [&] {
                stored.clear();
                if (wholeRange) {
                    stored.emplace_back(address, address + bytes);
                    return;
                }
                for (const auto& texture : flush) texture->appendStoredLayers(address, bytes, stored);
                if (publishes) {
                    for (const auto& range : LiveShadowedRanges(address, bytes, scope)) stored.push_back(range);
                }
            };
            const auto pendingWriter = [&](const Recorder& active) {
                constexpr std::uint64_t block = 65536;
                std::uint64_t writer = 0;
                if (publishes) {
                    constexpr auto top = std::numeric_limits<std::uint64_t>::max();
                    const auto first = address / block * block;
                    const auto end = bytes > top - address ? top : address + bytes;
                    const auto last = end > top - block ? end : (end + block - 1) / block * block;
                    writer = active.PendingLeaseSerial(first, static_cast<std::size_t>(last - first));
                }
                for (const auto& [begin, end] : stored) {
                    if (writer == active.OpenSerial()) break;
                    writer = std::max(writer, active.PendingWriterSerial(begin, static_cast<std::size_t>(end - begin), ownNotes));
                }
                return writer;
            };
            const auto openWrites = [&stored](const Recorder& active) {
                return std::any_of(stored.begin(), stored.end(), [&active](const auto& range) { return active.OpenWriteOverlaps(range.first, static_cast<std::size_t>(range.second - range.first)); });
            };
            for (waitRanges(); pendingWriter(*recorder) != 0; waitRanges()) {
                recorder->Reap();
                waitRanges();
                const auto writer = pendingWriter(*recorder);
                if (writer == recorder->OpenSerial()) {
                    Recorder::CountSync(openWrites(*recorder) ? 1 : 3);
                    recorder->Sync();
                    break;
                }
                if (writer == 0) break;
                recorder->FinishUpTo(writer);
            }
        } catch (...) {
            for (const auto& texture : flush) texture->reconcilePending();
            throw;
        }
    }
    if (const auto hook = flushingHookForTest.load(std::memory_order_acquire)) hook();
    const auto* noting = Recorder::Active();
    const auto firstNote = noting != nullptr ? noting->WriteNoteCount() : 0;
    std::exception_ptr failure;
    std::vector<const StorageTexture*> trapped;
    std::vector<const StorageTexture*> failed;
    for (const auto& texture : flush) {
        if (texture->guardsReads()) trapped.push_back(texture.get());
    }
    StoresBehind behind;
    if (behind.previous != nullptr) behind.images = *behind.previous;
    if (flush.size() > 1) {
        std::lock_guard lock(pending.mutex);
        for (auto it = std::next(flush.begin()); it != flush.end(); ++it) {
            auto& texture = **it;
            if (!texture.dirty && texture.anyLayerPending() && std::any_of(flush.begin(), it, [&](const auto& earlier) { return earlier->overlaps(texture.descriptor.baseAddress, static_cast<std::size_t>(texture.guestBytes)); })) {
                texture.listPending();
                behind.images.push_back(&texture);
            }
        }
        BumpPendingSerial();
    }
    const auto previousReason = std::exchange(flushReason, reason);
    for (const auto& texture : flush) {
        try {
            std::erase(behind.images, texture.get());
            {
                std::lock_guard lock(pending.mutex);
                if (std::exchange(texture->dirty, false)) {
                    pending.textures.remove(texture.get());
                    texture->holdsSlot = true;
                    ++pending.heldSlots;
                    BumpPendingSerial();
                }
            }
            // Only the pending layers the access overlaps are stored; the others stay pending (the
            // store re-registers the image for them).
            const bool whole = std::find(trapped.begin(), trapped.end(), texture.get()) != trapped.end();
            texture->writeBack(whole ? texture->descriptor.baseAddress : address, whole ? static_cast<std::size_t>(texture->guestBytes) : bytes, gpuAccess);
        } catch (...) {
            if (!failure) failure = std::current_exception();
            if (std::find(trapped.begin(), trapped.end(), texture.get()) != trapped.end()) failed.push_back(texture.get());
        }
    }
    flushReason = previousReason;
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
    if (!failed.empty()) {
        auto& pending = Pending();
        std::lock_guard lock(pending.mutex);
        for (const auto* texture : failed) {
            const bool guarded = texture->readTrapped.load(std::memory_order_acquire) || std::any_of(texture->takenReadTraps.begin(), texture->takenReadTraps.end(), [](const auto& trap) { return !trap->released.load(std::memory_order_acquire); });
            if (!texture->dirty || guarded || !TrapTextureReads(texture->descriptor.baseAddress, static_cast<std::size_t>(texture->guestBytes))) continue;
            texture->readTrapped.store(true, std::memory_order_release);
            texture->readTrapGeneration = GuestWriteWatch::GuestWriteWatchReadTrapGeneration_nid_postfix();
        }
    }
#endif
    if (failure) std::rethrow_exception(failure);
    // The stores above went into the unit shadows where slabs took them: the consumer reads the
    // import, so they are published under the same hold, after every store.
    if (scope != PublishScope::None) {
        const auto units = PublishShadow(address, bytes, scope, PublishReasonFor(reason), waited);
        if (units != 0 || !flush.empty()) waitForIdlePublish(reason);
        if (published != nullptr) *published = units != 0;
    } else if (!flush.empty()) {
        waitForIdlePublish(reason);
    }
    if (flush.size() == 1 && noting != nullptr && noting == Recorder::Active()) {
        if (const auto notes = noting->StampedNotesSince(firstNote); !notes.empty()) {
            auto& pending = Pending();
            std::lock_guard lock(pending.mutex);
            auto& own = flush.front()->flushNotes;
            own.insert(own.end(), notes.begin(), notes.end());
            if (own.size() > 32) own.erase(own.begin(), own.end() - 32);
        }
    }
    return true;
}

bool StorageTexture::WaitForFlushing(std::uint64_t address, std::size_t bytes, const StorageTexture* except) {
    auto& pending = Pending();
    if (const auto hook = flushingCheckHookForTest.load(std::memory_order_acquire)) hook(address, bytes);
    if (pending.flushingCount.load(std::memory_order_acquire) == 0 || GuestMemory::GpuMutex().HeldByThisThread()) return false;
    const auto* exempt = Refreshing::Get();
    for (bool waited = false;; waited = true) {
        {
            std::lock_guard lock(pending.mutex);
            if (std::none_of(pending.flushing.begin(), pending.flushing.end(), [&](const StorageTexture* texture) { return texture != except && texture != exempt && texture->overlaps(address, bytes); })) return waited;
        }
        { std::lock_guard gpu(GuestMemory::GpuMutex()); }
        std::this_thread::yield();
    }
}

bool StorageTexture::hashedAtUnwatch(std::uint64_t address, std::size_t bytes) const {
    return (guestBytes > GenerationBaselineBytes || anyBaselineDue.load(std::memory_order_relaxed)) && overlapsLive(address, bytes);
}

void StorageTexture::AgeTrafficReportForTest(std::chrono::steady_clock::duration age) {
    auto& traffic = Traffic();
    std::lock_guard lock(traffic.mutex);
    traffic.lastReport -= age;
}

void StorageTexture::SetPublishHookForTest(void (*hook)()) {
    publishHookForTest.store(hook, std::memory_order_release);
}

void StorageTexture::SetFlushSelectedHookForTest(void (*hook)()) {
    flushSelectedHookForTest.store(hook, std::memory_order_release);
}

namespace {

void excludeFlushSelection(bool excluded) {
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    if (excluded) ++pending.selectionExcluders;
    else --pending.selectionExcluders;
}

bool flushesInFlight() {
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    return !pending.flushing.empty();
}

}

FlushExclusion::FlushExclusion() {
    excludeFlushSelection(true);
    try {
        for (;;) {
            while (Pending().flushingCount.load(std::memory_order_acquire) != 0) std::this_thread::yield();
            GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
            gpu = std::unique_lock(GuestMemory::GpuMutex());
            if (!flushesInFlight()) return;
            gpu.unlock();
        }
    } catch (...) {
        excludeFlushSelection(false);
        throw;
    }
}

FlushExclusion::~FlushExclusion() {
    if (gpu.owns_lock()) gpu.unlock();
    excludeFlushSelection(false);
}

bool FlushExclusion::SelectionExcludedForTest() {
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    return pending.selectionExcluders != 0;
}

void StorageTexture::SetFlushingHookForTest(void (*hook)()) {
    flushingHookForTest.store(hook, std::memory_order_release);
}

void StorageTexture::SetPendingHookForTest(void (*hook)(std::uint64_t address, std::size_t bytes)) {
    pendingHookForTest.store(hook, std::memory_order_release);
}

void StorageTexture::SetStoreHookForTest(StoreStep step, void (*hook)(std::uint64_t address, std::size_t bytes)) {
    storeHooksForTest[static_cast<std::size_t>(step)].store(hook, std::memory_order_release);
}

void StorageTexture::SetFlushingRangeHookForTest(void (*hook)(std::uint64_t address, std::size_t bytes)) {
    flushingRangeHookForTest.store(hook, std::memory_order_release);
}

void StorageTexture::SetFlushingCheckHookForTest(void (*hook)(std::uint64_t address, std::size_t bytes)) {
    flushingCheckHookForTest.store(hook, std::memory_order_release);
}

bool StorageTexture::UnwatchHookLocksGpu(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) {
    if (MultisampleDccUnwatchLocksGpu(ranges) || StencilUnwatchLocksGpu(ranges)) return true;
    if (AnyPendingOverlaps(ranges)) return true;
    auto& live = Live();
    std::lock_guard lock(live.mutex);
    for (const auto& range : ranges) {
        if (range.second <= range.first) continue;
        const auto bytes = static_cast<std::size_t>(range.second - range.first);
        for (const auto* texture : live.textures) {
            if (texture->hashedAtUnwatch(range.first, bytes)) return true;
        }
    }
    return false;
}

void StorageTexture::InstallUnwatchHook() {
    static const bool installed = [] {
        GuestMemory::SetUnwatchHook(&StorageTexture::SaveBeforeUnwatch);
        return true;
    }();
    static_cast<void>(installed);
}

void StorageTexture::SaveBeforeUnwatch(std::uint64_t address, std::size_t bytes) {
    if (bytes == 0) return;
    SaveMultisampleDccBeforeUnwatch(address, bytes);
    SaveStencilBeforeUnwatch(address, bytes);
    std::vector<std::shared_ptr<StorageTexture>> overlapping;
    {
        auto& pending = Pending();
        std::lock_guard lock(pending.mutex);
        const auto take = [&](StorageTexture* texture) {
            if (!texture->overlaps(address, bytes)) return;
            if (auto alive = texture->weak_from_this().lock()) overlapping.push_back(std::move(alive));
        };
        for (auto* texture : pending.textures) take(texture);
        for (auto* texture : pending.flushing) take(texture);
    }
    std::vector<std::shared_ptr<StorageTexture>> live;
    const bool proven = GuestMemory::UnwatchWritesProven();
    {
        auto& images = Live();
        std::lock_guard lock(images.mutex);
        for (auto* texture : images.textures) {
            if (!texture->hashedAtUnwatch(address, bytes)) continue;
            if (auto alive = texture->weak_from_this().lock()) live.push_back(std::move(alive));
        }
    }
    if (overlapping.empty() && live.empty()) return;
    RequireGpuLockBeforeImports("the unwatch hook");
    std::lock_guard gpu(GuestMemory::GpuMutex());
    for (const auto& texture : live) {
        texture->hashBeforeUnwatch(address, bytes, proven);
        texture->rebaseBeforeUnwatch(address, bytes, proven);
    }
    for (const auto& texture : overlapping) texture->saveBeforeUnwatch(address, bytes);
}

void StorageTexture::forgetKeptAtUnwatch(std::uint32_t unit) {
    const auto begin = layerBegin(unit);
    keptAtUnwatch.erase(keptAtUnwatch.lower_bound(begin), keptAtUnwatch.lower_bound(begin + layerBytes(unit)));
}

bool StorageTexture::keptAtUnwatchHolds(std::uint64_t from, std::uint32_t unit) const {
    const auto found = keptAtUnwatch.find(from);
    return found != keptAtUnwatch.end() && layerOriginal[unit] && found->second == layerGeneration[unit];
}

bool StorageTexture::keptForCpu(std::uint32_t unit) const {
    const auto begin = layerBegin(unit);
    const auto end = begin + layerBytes(unit);
    for (auto it = keptAtUnwatch.lower_bound(begin); it != keptAtUnwatch.end() && it->first < end; ++it) {
        if (it->second == layerGeneration[unit]) return true;
    }
    return false;
}

void StorageTexture::forgetSavedOver(std::uint64_t address, std::size_t bytes) {
    // Only these units' bytes changed under the saved copy. Units outside keep it: results still
    // pending there (the flush before the fill or copy stored only the units it overlaps) are
    // compared with it at their store when the memory is outside the write watch.
    for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) {
        if (layerBegin(unit) < address + bytes && address < layerBegin(unit) + layerBytes(unit)) {
            layerOriginal[unit] = false;
            cancelStoredSave(unit);
        }
    }
    releaseUnheldOriginal();
}

void StorageTexture::saveBeforeUnwatch(std::uint64_t address, std::size_t bytes) {
    std::vector<bool> units(trackedLayers, false);
    for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) units[unit] = layerPending[unit] && !layerOriginal[unit] && layerBegin(unit) < address + bytes && address < layerBegin(unit) + layerBytes(unit);
    const auto runs = unitRuns(units);
    if (runs.empty()) return;
    original.resize(static_cast<std::size_t>(guestBytes));
    comparedRanges = {};
    for (const auto& [begin, end] : runs) GuestMemory::ReadCommittedUnsynced(descriptor.baseAddress + begin, std::span(original).subspan(static_cast<std::size_t>(begin), static_cast<std::size_t>(end - begin)));
    for (const auto& [begin, end] : runs) GuestMemory::CollectWritesUncached(descriptor.baseAddress + begin, static_cast<std::size_t>(end - begin));
    for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) {
        if (!units[unit]) continue;
        if (layerGeneration[unit] == 0) {
            // Without a write generation the watch stores the unit whole: the bytes before this
            // moment are the ones its results replace.
            layerOriginal[unit] = true;
            cancelStoredSave(unit);
            continue;
        }
        if (!keepWrittenSince(unit)) continue;
        layerOriginal[unit] = true;
        cancelStoredSave(unit);
    }
}

std::vector<std::uint32_t> StorageTexture::prepareStoredSave(const std::vector<bool>& layers, const std::vector<bool>& skippedLayer) {
    std::vector<std::uint32_t> units;
    for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) {
        if (layers[unit] && !skippedLayer[unit]) units.push_back(unit);
    }
    if (writeBackObserver || (!units.empty() && !savedBytes)) savedBytes = std::make_shared<Buffer>(context, static_cast<std::size_t>(guestBytes), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    return units;
}

void StorageTexture::commitStoredSave(const std::vector<std::uint32_t>& units, const std::vector<std::pair<std::uint64_t, std::uint64_t>>& stored) {
    auto* recorder = recorderFor(context);
    if (writeBackObserver) {
        writeBackObserver->Record(recorder, [bytes = savedBytes, base = descriptor.baseAddress, stored](const TextureWriteBackObserver::Sink& sink) {
            const auto data = bytes->Bytes();
            for (const auto& [begin, end] : stored) {
                sink(begin, data.subspan(static_cast<std::size_t>(begin - base), static_cast<std::size_t>(end - begin)));
            }
        });
    }
    if (units.empty()) return;
    const auto ticket = ++lastSaveTicket;
    if (recorder != nullptr && writeBackObserver) {
        recorder->OnDiscard([texture = weak_from_this(), ticket, units] {
            if (auto alive = texture.lock()) {
                for (const auto unit : units) {
                    if (alive->savedTicket[unit] == ticket) alive->cancelStoredSave(unit);
                }
            }
        });
    }
    if (recorder == nullptr) {
        for (const auto unit : units) savedTicket[unit] = ticket;
        applyStoredSave(ticket, units, savedBytes);
        return;
    }
    recorder->OnComplete([texture = weak_from_this(), bytes = savedBytes, ticket, units] {
        if (auto alive = texture.lock()) alive->applyStoredSave(ticket, units, bytes);
    });
    for (const auto unit : units) savedTicket[unit] = ticket;
}

void StorageTexture::applyStoredSave(std::uint64_t ticket, const std::vector<std::uint32_t>& units, const std::shared_ptr<Buffer>& bytes) {
    if (!bytes) return;
    const auto stored = bytes->Bytes();
    for (const auto unit : units) {
        if (savedTicket[unit] != ticket) continue;
        if (original.size() != guestBytes) original.resize(static_cast<std::size_t>(guestBytes));
        comparedRanges = {};
        const auto offset = static_cast<std::size_t>(layerBegin(unit) - descriptor.baseAddress);
        std::memcpy(original.data() + offset, stored.data() + offset, static_cast<std::size_t>(layerBytes(unit)));
        layerOriginal[unit] = true;
        savedTicket[unit] = 0;
    }
}

void TextureWriteBackObserver::drain() {
    while (!writes.empty()) {
        auto& first = writes.front();
        if (!first.ready && !first.scheduled.expired()) break;
        auto report = std::move(first.ready);
        writes.pop_front();
        if (report) {
            try {
                report(sink);
            } catch (...) {
                failed = true;
                throw;
            }
        }
    }
}

void TextureWriteBackObserver::Record(Recorder* recorder, Report report) {
    if (recorder == nullptr) {
        writes.push_back({nullptr, {}, std::move(report)});
        drain();
        return;
    }
    auto scheduled = std::make_shared<Report>(std::move(report));
    auto& write = writes.emplace_back(Write{recorder, scheduled, {}});
    recorder->OnComplete([observer = shared_from_this(), &write, scheduled = std::move(scheduled)]() mutable {
        write.ready = std::move(*scheduled);
        scheduled.reset();
        observer->drain();
    });
}

void TextureWriteBackObserver::Store(std::uint64_t address, std::span<const std::byte> bytes) {
    drain();
    if (writes.empty()) {
        sink(address, bytes);
        return;
    }
    Record(nullptr, [address, copy = std::vector<std::byte>(bytes.begin(), bytes.end())](const Sink& sink) { sink(address, copy); });
}

bool TextureWriteBackObserver::Await() {
    drain();
    while (!writes.empty()) {
        if (Recorder::InCompletion()) return false;
        const auto scheduled = writes.front().scheduled;
        writes.front().recorder->Sync();
        Require(scheduled.expired(), "a depth write-back snapshot did not complete on its recorder");
        drain();
    }
    Require(!failed, "a depth write-back snapshot failed");
    return true;
}

void StorageTexture::cancelStoredSave(std::uint32_t unit) {
    if (unit < savedTicket.size()) savedTicket[unit] = 0;
}

void StorageTexture::cancelStoredSaves() {
    savedTicket.assign(trackedLayers, 0);
}

void StorageTexture::releaseUnheldOriginal() {
    if (original.capacity() == 0 || std::any_of(layerOriginal.begin(), layerOriginal.end(), [](bool held) { return held; })) return;
    std::vector<std::byte>().swap(original);
    comparedRanges = {};
}

void StorageTexture::forgetOriginal(std::uint32_t first, std::uint32_t count) {
    if (uploadedKeys != DccKeys::Uncompressed) {
        first = 0;
        count = trackedLayers;
    }
    for (auto unit = first; unit < first + count; ++unit) {
        layerOriginal[unit] = false;
        cancelStoredSave(unit);
    }
    releaseUnheldOriginal();
}

void StorageTexture::awaitStoredSave(const std::vector<bool>* layers) {
    std::uint64_t first = descriptor.baseAddress + guestBytes;
    std::uint64_t last = descriptor.baseAddress;
    for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) {
        if (savedTicket[unit] == 0 || (layers != nullptr && !(*layers)[unit])) continue;
        first = std::min(first, layerBegin(unit));
        last = std::max(last, layerBegin(unit) + layerBytes(unit));
    }
    if (last <= first) return;
    auto* recorder = recorderFor(context);
    if (recorder == nullptr) recorder = context.recorder;
    Require(recorder != nullptr, "a write-back's saved guest bytes are pending without a recorder");
    recorder->SyncThrough(first, static_cast<std::size_t>(last - first));
    const auto outstanding = [&] {
        for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) {
            if (savedTicket[unit] != 0 && (layers == nullptr || (*layers)[unit])) return true;
        }
        return false;
    };
    if (outstanding()) recorder->Sync();
}

bool StorageTexture::PublishShadowsOnly(std::uint64_t address, std::size_t bytes, PublishScope scope, const char* reason, bool waited) {
    if (scope == PublishScope::None || !AnyShadowedOverlaps(address, bytes)) return false;
    std::lock_guard gpu(GuestMemory::GpuMutex());
    if (PublishShadow(address, bytes, scope, PublishReasonFor(reason), waited) == 0) return false;
    waitForIdlePublish(reason);
    return true;
}

namespace {

struct StorageDumpSelector {
    std::uint64_t address = 0;
    std::uint32_t width = 0, height = 0, layers = 0, format = 0;
    bool anyFormat = true;
};

const StorageDumpSelector& StorageDumpSelection() {
    static const StorageDumpSelector selector = [] {
        StorageDumpSelector parsed;
        const char* text = std::getenv("APS5_DUMP_STORAGE");
        if (text == nullptr) return parsed;
        if (const int fields = std::sscanf(text, "%ux%ux%u:%u", &parsed.width, &parsed.height, &parsed.layers, &parsed.format); fields >= 3) {
            parsed.anyFormat = fields < 4;
            return parsed;
        }
        parsed.address = std::strtoull(text, nullptr, 16);
        return parsed;
    }();
    return selector;
}

bool StorageDumpSelects(const GuestTextureResource& descriptor) {
    const auto& selector = StorageDumpSelection();
    if (selector.address != 0) return descriptor.baseAddress == selector.address;
    return selector.width != 0 && descriptor.width == selector.width && descriptor.height == selector.height && descriptor.depthOrLastArray + 1 == selector.layers && (selector.anyFormat || descriptor.format == selector.format);
}

bool StorageDumpReady() {
    const char* gate = std::getenv("APS5_DUMP_STORAGE_GATE");
    std::error_code error;
    return gate == nullptr || std::filesystem::exists(gate, error);
}

}

void StorageTexture::FlushDumpSelected(const char* reason) {
    const auto& selector = StorageDumpSelection();
    if (selector.address == 0 && selector.width == 0) return;
    if (!StorageDumpReady()) return;
    if (std::getenv("APS5_DUMP_STORAGE_GATE") != nullptr) {
        std::lock_guard gpu(GuestMemory::GpuMutex());
        static std::vector<std::uint64_t> captured;
        std::vector<std::shared_ptr<StorageTexture>> selected;
        {
            auto& live = Live();
            std::lock_guard lock(live.mutex);
            for (auto* texture : live.textures) {
                if (selected.size() + captured.size() >= 8) break;
                if (!StorageDumpSelects(texture->descriptor) || texture->sliceLinearBytes * texture->arrayLayers > (8u << 20u)) continue;
                if (std::find(captured.begin(), captured.end(), texture->descriptor.baseAddress) != captured.end()) continue;
                if (auto alive = texture->weak_from_this().lock()) selected.push_back(std::move(alive));
            }
        }
        if (!selected.empty()) {
            if (auto* recorder = Recorder::Active(); recorder != nullptr && recorder->Recording()) recorder->Submit();
            for (const auto& texture : selected) {
                const auto& context = texture->context;
                {
                    const QueueAccess access(context.queue);
                    std::lock_guard headsetLock(HeadsetQueueMutex());
                    Check(context.Function<PFN_vkDeviceWaitIdle>("vkDeviceWaitIdle")(context.device), "private image readback wait");
                }
                Buffer host(context, static_cast<std::size_t>(texture->sliceLinearBytes * texture->arrayLayers), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
                CommandBatch batch(context);
                const auto commands = batch.Handle();
                VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
                barrier.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
                barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
                barrier.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
                barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
                barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.image = texture->image;
                barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, texture->descriptor.mipCount, 0, VK_REMAINING_ARRAY_LAYERS};
                context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
                const auto regions = texture->CopyRegions();
                context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, texture->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, host.Handle(), static_cast<std::uint32_t>(regions.size()), regions.data());
                barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
                barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
                barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
                barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
                const auto hostBarrier = WholeBufferBarrier(host.Handle(), VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
                context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &hostBarrier, 1, &barrier);
                batch.SubmitAndWait();
                char name[80];
                std::snprintf(name, sizeof(name), "storage_direct_%llx_%zu.raw", static_cast<unsigned long long>(texture->descriptor.baseAddress), captured.size());
                std::FILE* file = std::fopen(name, "wb");
                Require(file != nullptr, "cannot open private image readback file");
                const auto& mip = texture->mips[0];
                const std::uint32_t header[3] = {mip.pitchBytes / static_cast<std::uint32_t>(BytesPerElement(texture->descriptor.format)), mip.height, static_cast<std::uint32_t>(texture->storageFormat)};
                bool written = std::fwrite(header, sizeof(header), 1, file) == 1;
                for (std::uint32_t layer = 0; layer < texture->arrayLayers; ++layer) {
                    if (!texture->geometry.HasLayer(0, layer)) continue;
                    written = std::fwrite(host.Bytes().data() + texture->geometry.LinearLayerOffset(layer) + mip.linearOffset, 1, static_cast<std::size_t>(mip.linearSize), file) == mip.linearSize && written;
                }
                const bool closed = std::fclose(file) == 0;
                Require(written && closed, "cannot complete private image readback file");
                captured.push_back(texture->descriptor.baseAddress);
                std::fprintf(stderr, "[storage-dump] direct=%s bytes=%llu\n", name, static_cast<unsigned long long>(mip.linearSize * texture->arrayLayers));
            }
        }
        return;
    }
    std::vector<std::pair<std::uint64_t, std::size_t>> ranges;
    {
        auto& pending = Pending();
        std::lock_guard lock(pending.mutex);
        for (const auto* texture : pending.textures) {
            if (StorageDumpSelects(texture->descriptor)) ranges.emplace_back(texture->descriptor.baseAddress, static_cast<std::size_t>(texture->guestBytes));
        }
    }
    for (const auto& [address, bytes] : ranges) static_cast<void>(FlushPending(address, bytes, nullptr, reason));
}

void StorageTexture::FlushAllPending(const char* reason, VkDevice device) {
    std::optional<PublishOnCpuScope> onCpu;
    if (reason != nullptr && std::strcmp(reason, "idle") == 0) onCpu.emplace();
    static_cast<void>(FlushPending(0, std::numeric_limits<std::size_t>::max(), nullptr, reason, PublishScope::Whole, nullptr, false, device));
}

bool StorageTexture::FlushAllPendingUntil(const char* reason, const std::function<bool()>& stop, VkDevice device) {
    std::optional<PublishOnCpuScope> onCpu;
    if (reason != nullptr && std::strcmp(reason, "idle") == 0) onCpu.emplace();
    std::vector<std::pair<std::uint64_t, std::size_t>> ranges;
    {
        auto& pending = Pending();
        std::lock_guard lock(pending.mutex);
        for (const auto* texture : pending.textures) {
            if (device == VK_NULL_HANDLE || texture->context.device == device) ranges.emplace_back(texture->descriptor.baseAddress, static_cast<std::size_t>(texture->guestBytes));
        }
    }
    constexpr std::size_t piece = std::size_t{4} << 20u;
    for (const auto& [address, bytes] : ranges) {
        for (std::size_t offset = 0; offset < bytes; offset += piece) {
            if (stop()) return false;
            static_cast<void>(FlushPending(address + offset, std::min(piece, bytes - offset), nullptr, reason, PublishScope::Whole, nullptr, false, device));
        }
    }
    return true;
}

std::size_t StorageTexture::StoreSmallPending(const char* reason) {
    std::vector<std::shared_ptr<StorageTexture>> small;
    {
        auto& pending = Pending();
        std::lock_guard lock(pending.mutex);
        for (auto* texture : pending.textures) {
            if (texture->guestBytes > SmallStoreBytes || texture->readTrapped.load(std::memory_order_acquire)) continue;
            if (auto alive = texture->weak_from_this().lock()) small.push_back(std::move(alive));
        }
    }
    std::size_t stored = 0;
    for (const auto& texture : small) {
        const auto address = texture->descriptor.baseAddress;
        const auto bytes = static_cast<std::size_t>(texture->guestBytes);
        if (!HostImportCovers(texture->context, address, bytes)) continue;
        if (FlushPending(address, bytes, nullptr, reason)) ++stored;
    }
    return stored;
}

#if defined(__APPLE__) || defined(_WIN32)
bool StorageTexture::trapReadsAtLabel(const StorageTexture* texture) {
    auto& pending = Pending();
    const auto page = TrapShareBytes;
    const auto first = texture->descriptor.baseAddress & ~(page - 1);
    const auto span = static_cast<std::size_t>(((texture->descriptor.baseAddress + texture->guestBytes + page - 1) & ~(page - 1)) - first);
    const auto shares = [&](const StorageTexture* other) { return other != texture && other->overlaps(first, span); };
    const auto sharesStored = [&](const StorageTexture* other) { return shares(other) && SharesTrapBlocks(other); };
    if (std::any_of(pending.textures.begin(), pending.textures.end(), sharesStored) || std::any_of(pending.flushing.begin(), pending.flushing.end(), shares)) return false;
    const auto address = static_cast<std::uintptr_t>(texture->descriptor.baseAddress);
    const auto bytes = static_cast<std::size_t>(texture->guestBytes);
    if (!texture->readTrapped.load(std::memory_order_acquire) && DirectMemoryAliased_nid_postfix(address, bytes)) return false;
    if (!TrapTextureReads(address, bytes)) return false;
    texture->readTrapped.store(true, std::memory_order_release);
    return true;
}
#endif

void StorageTexture::StoreReadbackBeforeLabel(const char* reason, VkDevice device, bool completionLabel) {
    static const bool disabled = std::getenv("APS5_NO_LABEL_READBACK_STORE") != nullptr;
    if (disabled) return;
    static const bool gpuOrdered = std::getenv("APS5_NO_FLUSH_GPU_ORDERED") == nullptr;
    struct OrderedScope {
        bool previous;
        explicit OrderedScope(bool on) : previous(GpuOrderedFlush()) { GpuOrderedFlush() = previous || on; }
        ~OrderedScope() { GpuOrderedFlush() = previous; }
    } ordered{gpuOrdered};
    std::vector<std::pair<std::uint64_t, std::size_t>> ranges;
    struct TiledReadback {
        std::uint64_t address;
        std::size_t bytes;
        bool completionOnly;
    };
    std::vector<TiledReadback> tiled;
#if defined(__linux__) || defined(_WIN32)
    std::vector<std::shared_ptr<StorageTexture>> imported;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> refusedImports;
    if (LabelTrapsEnabled()) {
        refusedImports = HostImportsRefusedOverReadTraps();
        {
            auto& pending = Pending();
            std::lock_guard lock(pending.mutex);
            for (auto* texture : pending.textures) {
                if ((texture->descriptor.tileMode != TextureTileMode::kLinear && texture->guestBytes > SmallStoreBytes) || texture->readTrapped.load(std::memory_order_acquire)) continue;
                if (auto alive = texture->weak_from_this().lock()) imported.push_back(std::move(alive));
            }
        }
        std::erase_if(imported, [](const std::shared_ptr<StorageTexture>& texture) { return !ReadTrappableHostImportCovers(texture->context, texture->descriptor.baseAddress, static_cast<std::size_t>(texture->guestBytes), TrapPage()); });
        std::sort(imported.begin(), imported.end(), [](const std::shared_ptr<StorageTexture>& left, const std::shared_ptr<StorageTexture>& right) { return std::less<const StorageTexture*>{}(left.get(), right.get()); });
#ifdef _WIN32
        std::erase_if(imported, [](const std::shared_ptr<StorageTexture>& texture) { return !SettleOwnImports(texture->context, texture->descriptor.baseAddress, static_cast<std::size_t>(texture->guestBytes)); });
#endif
    }
    const auto storesOverImport = [&](const StorageTexture* texture) {
        const auto found = std::lower_bound(imported.begin(), imported.end(), texture, [](const std::shared_ptr<StorageTexture>& stored, const StorageTexture* wanted) { return std::less<const StorageTexture*>{}(stored.get(), wanted); });
        return found != imported.end() && found->get() == texture;
    };
    const auto blocksImport = [&](const StorageTexture* texture) { return std::any_of(refusedImports.begin(), refusedImports.end(), [&](const auto& run) {
        return texture->overlaps(run.first, static_cast<std::size_t>(run.second)) || std::any_of(texture->takenReadTraps.begin(), texture->takenReadTraps.end(), [&](const auto& trap) { return trap->address < run.first + run.second && run.first < trap->address + trap->bytes; });
    }); };
#elif defined(__APPLE__)
    const auto storesOverImport = [](const StorageTexture*) { return true; };
    const auto blocksImport = [](const StorageTexture*) { return false; };
#endif
    {
        auto& pending = Pending();
        std::lock_guard lock(pending.mutex);
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
        const bool trap = LabelTrapsEnabled();
        if (trap) {
            labelTrapsSet.store(true, std::memory_order_relaxed);
            GuestWriteWatch::GuestWriteWatchRearmReadTraps_nid_postfix();
        }
        const auto generation = trap ? GuestWriteWatch::GuestWriteWatchReadTrapGeneration_nid_postfix() : 0;
        auto& spans = pending.labelSpans;
        auto& reach = pending.labelReach;
        bool spansCurrent = pending.labelVersion == pending.textures.Version() && pending.labelFlushing == pending.flushingChanges;
        if (!spansCurrent) pending.labelSettled = false;
        bool settled = true;
        const auto sharesPage = [&](const StorageTexture* texture) {
            if (!spansCurrent) {
                spans.clear();
                reach.clear();
                const auto add = [&](const StorageTexture* other) {
                    if (other->guestBytes != 0) spans.emplace_back(other->descriptor.baseAddress, other->descriptor.baseAddress + other->guestBytes);
                };
                for (const auto* other : pending.textures) {
                    if (SharesTrapBlocks(other)) add(other);
                }
                for (const auto* other : pending.flushing) add(other);
                std::sort(spans.begin(), spans.end());
                for (const auto& span : spans) reach.push_back(reach.empty() ? span.second : std::max(reach.back(), span.second));
                pending.labelVersion = pending.textures.Version();
                pending.labelFlushing = pending.flushingChanges;
                spansCurrent = true;
            }
            const auto first = texture->descriptor.baseAddress & ~(TrapShareBytes - 1);
            const auto last = (texture->descriptor.baseAddress + texture->guestBytes + TrapShareBytes - 1) & ~(TrapShareBytes - 1);
            if (last == first) return false;
            const auto from = [](const std::pair<std::uint64_t, std::uint64_t>& span, std::uint64_t address) { return span.first < address; };
            const auto inside = std::lower_bound(spans.begin(), spans.end(), first, from);
            const auto after = std::lower_bound(inside, spans.end(), last, from);
            if (after - inside > (texture->guestBytes != 0 ? 1 : 0)) return true;
            return inside != spans.begin() && reach[static_cast<std::size_t>(inside - spans.begin()) - 1] > first;
        };
#endif
        for (const auto* texture : pending.textures) {
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
            const bool refusesImport = texture->holdsTakenTraps.load(std::memory_order_acquire) && blocksImport(texture);
#else
            constexpr bool refusesImport = false;
#endif
            if (texture->descriptor.tileMode != TextureTileMode::kLinear && texture->guestBytes > SmallStoreBytes && !refusesImport) continue;
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
            if (trap) {
                const bool trapped = texture->readTrapped.load(std::memory_order_acquire);
                const bool blocks = blocksImport(texture);
                if (trapped && !blocks && pending.labelSettled && texture->readTrapGeneration == generation) continue;
                if (!blocks && !sharesPage(texture) && (trapped || (storesOverImport(texture) && !DirectMemoryAliased_nid_postfix(static_cast<std::uintptr_t>(texture->descriptor.baseAddress), static_cast<std::size_t>(texture->guestBytes)))) && TrapTextureReads(texture->descriptor.baseAddress, static_cast<std::size_t>(texture->guestBytes))) {
                    texture->readTrapped.store(true, std::memory_order_release);
                    texture->readTrapGeneration = generation;
                    continue;
                }
                if (trapped) settled = false;
            }
#endif
            ranges.emplace_back(texture->descriptor.baseAddress, static_cast<std::size_t>(texture->guestBytes));
        }
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
        if (trap) pending.labelSettled = settled;
#endif
        for (auto* texture : pending.textures) {
            if (texture->descriptor.tileMode == TextureTileMode::kLinear || texture->guestBytes <= SmallStoreBytes || texture->guestBytes > FirstStoreBytes) continue;
            if (device != VK_NULL_HANDLE && texture->context.device != device) continue;
            const bool completionCandidate = completionLabel && texture->repeatedWriteThisFlip.load(std::memory_order_relaxed) && texture->hasTiledReadbackEdges();
            if (!texture->writtenOccasionally.load(std::memory_order_relaxed) && !completionCandidate) continue;
#if defined(__APPLE__) || defined(_WIN32)
            const auto coversTrapped = [&](const StorageTexture* other) { return other != texture && other->guardsReads() && other->overlaps(texture->descriptor.baseAddress, static_cast<std::size_t>(texture->guestBytes)); };
            if (trap && std::any_of(pending.textures.begin(), pending.textures.end(), coversTrapped)) continue;
#endif
            const bool writtenOccasionally = texture->writtenOccasionally.exchange(false, std::memory_order_relaxed);
            if (!writtenOccasionally && !completionCandidate) continue;
            tiled.push_back({texture->descriptor.baseAddress, static_cast<std::size_t>(texture->guestBytes), !writtenOccasionally});
        }
    }
    for (const auto& [address, bytes] : ranges) static_cast<void>(FlushPending(address, bytes, nullptr, reason));
    const auto rearmRefused = [device](std::uint64_t address, std::size_t bytes) {
        auto& pending = Pending();
        std::lock_guard lock(pending.mutex);
        bool rearmed = false;
        for (auto* texture : pending.textures) {
            if (texture->descriptor.baseAddress != address || texture->guestBytes != bytes || texture->descriptor.tileMode == TextureTileMode::kLinear) continue;
            if ((device != VK_NULL_HANDLE && texture->context.device != device) || !texture->pendingUnitInside(address, bytes)) continue;
            texture->writtenOccasionally.store(true, std::memory_order_relaxed);
            rearmed = true;
        }
        return rearmed;
    };
    for (const auto& [address, bytes, completionOnly] : tiled) {
        const bool stored = FlushPending(address, bytes, nullptr, reason, PublishScope::Whole, nullptr, false, device);
        if (!completionOnly) {
            if (!rearmRefused(address, bytes)) occasionalLabelStores.fetch_add(1, std::memory_order_relaxed);
        } else if (stored) {
            completionLabelStores.fetch_add(1, std::memory_order_relaxed);
            CaptureTrace::Log("completion-label-storage flip=%llu image=%llx bytes=%zu", static_cast<unsigned long long>(FlipSerial()), static_cast<unsigned long long>(address), bytes);
        }
    }
}

std::size_t StorageTexture::StoreDrawnLinear(const char* reason) {
    auto& pending = Pending();
    if (pending.drawnCount.load(std::memory_order_acquire) == 0 || Recorder::InCompletion()) return 0;
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::vector<std::pair<std::uint64_t, std::size_t>> ranges;
#if defined(__APPLE__) || defined(_WIN32)
    const bool trap = (std::strcmp(reason, "label") == 0 || std::strcmp(reason, "interrupt") == 0) && LabelTrapsEnabled();
    if (trap) {
        labelTrapsSet.store(true, std::memory_order_relaxed);
        GuestWriteWatch::GuestWriteWatchRearmReadTraps_nid_postfix();
    }
    std::vector<std::shared_ptr<StorageTexture>> linear;
#endif
    {
        std::lock_guard lock(pending.mutex);
        for (const auto& entry : pending.drawn) {
            auto* texture = entry.texture;
            if (!texture->dirty) continue;
#if defined(__APPLE__) || defined(_WIN32)
            if (trap && texture->descriptor.tileMode == TextureTileMode::kLinear) {
                if (auto alive = texture->weak_from_this().lock()) {
                    linear.push_back(std::move(alive));
                    continue;
                }
            }
#endif
            ranges.emplace_back(texture->descriptor.baseAddress, static_cast<std::size_t>(texture->guestBytes));
        }
    }
#if defined(__APPLE__) || defined(_WIN32)
    std::erase_if(linear, [&](const std::shared_ptr<StorageTexture>& texture) {
#if defined(__APPLE__)
        if (HostImportCovers(texture->context, texture->descriptor.baseAddress, static_cast<std::size_t>(texture->guestBytes))) return false;
#else
        if (ReadTrappableHostImportCovers(texture->context, texture->descriptor.baseAddress, static_cast<std::size_t>(texture->guestBytes), TrapPage()) && SettleOwnImports(texture->context, texture->descriptor.baseAddress, static_cast<std::size_t>(texture->guestBytes))) return false;
#endif
        ranges.emplace_back(texture->descriptor.baseAddress, static_cast<std::size_t>(texture->guestBytes));
        return true;
    });
    if (!linear.empty()) {
        std::lock_guard lock(pending.mutex);
        for (const auto& texture : linear) {
            if (!texture->dirty || std::none_of(pending.drawn.begin(), pending.drawn.end(), [&](const auto& entry) { return entry.texture == texture.get(); })) continue;
            if (trapReadsAtLabel(texture.get())) continue;
            ranges.emplace_back(texture->descriptor.baseAddress, static_cast<std::size_t>(texture->guestBytes));
        }
    }
#endif
    std::size_t stored = 0;
    for (const auto& [address, bytes] : ranges) {
        if (FlushPending(address, bytes, nullptr, reason)) ++stored;
    }
    return stored;
}

std::size_t StorageTexture::StoreDrawnLinearTouching(const char* reason, const std::function<bool(std::uint64_t, std::uint64_t)>& touches, bool all) {
    auto& pending = Pending();
    if (pending.drawnCount.load(std::memory_order_acquire) == 0 || Recorder::InCompletion()) return 0;
    std::vector<std::pair<std::uint64_t, std::size_t>> ranges;
    {
        std::lock_guard lock(pending.mutex);
        for (const auto& entry : pending.drawn) {
            if (!entry.texture->dirty) continue;
            const auto begin = entry.texture->descriptor.baseAddress;
            const auto end = begin + entry.texture->guestBytes;
            if (!all && !touches(begin, end)) continue;
            ranges.emplace_back(begin, static_cast<std::size_t>(entry.texture->guestBytes));
        }
    }
    if (ranges.empty()) return 0;
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
    std::lock_guard gpu(GuestMemory::GpuMutex());
    std::size_t stored = 0;
    for (const auto& [address, bytes] : ranges) {
        if (FlushPending(address, bytes, nullptr, reason)) ++stored;
    }
    return stored;
}

bool StorageTexture::AnyPending() {
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    return pending.textures.begin() != pending.textures.end();
}

bool StorageTexture::StoreAtFlipRequested(const char* value) {
    if (value == nullptr) return false;
    if (std::strcmp(value, "1") == 0) return true;
    throw std::runtime_error(std::string("APS5_STORE_AT_FLIP=") + value + ": expected 1");
}

bool StorageTexture::StoreAtLabelRequested(const char* value) {
    if (value == nullptr) return false;
    if (std::strcmp(value, "1") == 0) return true;
    throw std::runtime_error(std::string("APS5_STORE_AT_LABEL=") + value + ": expected 1");
}

std::uint64_t StorageTexture::EightBitWrites() {
    return eightBitWrites().load(std::memory_order_acquire);
}

StorageTexture* StorageTexture::registeredPending(std::uint64_t address, std::uint64_t bytes, bool newest) {
    auto& pending = Pending();
    StorageTexture* exact = nullptr;
    StorageTexture* containing = nullptr;
    const auto recorded = [](StorageTexture& texture) {
        std::uint64_t latest = 0;
        for (std::uint32_t unit = 0; unit < texture.layerRecorded.size(); ++unit) {
            if (texture.layerPending[unit]) latest = std::max(latest, std::atomic_ref(texture.layerRecorded[unit]).load(std::memory_order_relaxed));
        }
        return latest;
    };
    for (auto* texture : pending.textures) {
        if (texture->descriptor.baseAddress != address || texture->guestBytes < bytes) continue;
        if (!texture->pendingOverlapsRange(address, static_cast<std::size_t>(bytes))) continue;
        if (texture->guestBytes == bytes) {
            if (!newest) return texture;
            if (exact == nullptr || recorded(*exact) <= recorded(*texture)) exact = texture;
            continue;
        }
        // Containment, not equality: a descriptor of a chain's first mips (its own guestBytes are
        // shorter) is served by the chain's image; CanCopyFrom then checks the geometry.
        if (containing == nullptr) containing = texture;
    }
    return exact != nullptr ? exact : containing;
}

std::shared_ptr<StorageTexture> StorageTexture::FindPending(std::uint64_t address, std::uint64_t bytes, bool newest) {
    std::lock_guard lock(Pending().mutex);
    auto* texture = registeredPending(address, bytes, newest);
    return texture != nullptr ? texture->weak_from_this().lock() : nullptr;
}

bool StorageTexture::IsPendingAlias(const StorageTexture& pending) const {
    return &pending != this && pendingAlias().get() == &pending;
}

VkDevice StorageTexture::Device() const {
    return context.device;
}

std::shared_ptr<StorageTexture> StorageTexture::FindPendingSlice(std::uint64_t address, std::uint64_t bytes) {
    if (auto whole = FindPending(address, bytes)) return whole;
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    StorageTexture* found = nullptr;
    for (auto* texture : pending.textures) {
        const auto base = texture->descriptor.baseAddress;
        const auto layers = texture->geometry.imageLayers;
        if (texture->geometry.thick || layers <= 1 || bytes == 0 || address <= base || texture->guestBytes % layers != 0 || texture->guestBytes / layers != bytes) continue;
        if ((address - base) % bytes != 0 || (address - base) / bytes >= layers) continue;
        if (found != nullptr) {
            char message[256];
            std::snprintf(message, sizeof(message), "AGC graphics: 0x%llx+0x%llx is a slice of the pending array images 0x%llx and 0x%llx: which one holds its results is not modeled", static_cast<unsigned long long>(address), static_cast<unsigned long long>(bytes), static_cast<unsigned long long>(found->descriptor.baseAddress), static_cast<unsigned long long>(base));
            throw std::runtime_error(message);
        }
        found = texture;
    }
    return found != nullptr ? found->weak_from_this().lock() : nullptr;
}

bool PendingStorageOverlaps(std::uint64_t address, std::size_t bytes, const StorageTexture* except) {
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    if (!pending.textures.MayOverlap(address, bytes)) return false;
    for (const auto* texture : pending.textures) {
        if (texture != except && texture->PendingOverlapsRange(address, bytes)) return true;
    }
    return false;
}

std::uint64_t StorageTexture::StampKeepingNewerResults(std::uint64_t address, std::size_t bytes, std::uint64_t recorded, const std::function<std::uint64_t()>& stamp) {
    struct Candidate {
        std::shared_ptr<StorageTexture> texture;
        std::uint32_t unit;
        bool drawn;
    };
    struct Kept {
        std::shared_ptr<StorageTexture> texture;
        std::uint32_t unit;
        std::uint64_t from;
        std::uint64_t to;
        std::uint64_t since;
        bool whole;
        bool drawn;
    };
    std::vector<Candidate> candidates;
    if (recorded != 0 && bytes != 0) {
        auto& pending = Pending();
        std::lock_guard lock(pending.mutex);
        const auto consider = [&](StorageTexture* texture) {
            if ((!texture->blockUnits && !texture->drawnListed) || !texture->overlaps(address, bytes)) return;
            auto alive = texture->weak_from_this().lock();
            if (alive == nullptr) return;
            for (std::uint32_t unit = 0; unit < texture->trackedLayers; ++unit) {
                const auto begin = texture->layerBegin(unit);
                const auto unitBytes = texture->layerBytes(unit);
                if (!texture->layerPending[unit] || begin >= address + bytes || address >= begin + unitBytes) continue;
                if (texture->layerGeneration[unit] >= recorded) candidates.push_back({alive, unit, texture->drawnListed});
            }
        };
        for (auto* texture : pending.textures) consider(texture);
        for (auto* texture : pending.flushing) consider(texture);
    }
    constexpr std::uint64_t block = 65536;
    std::vector<Kept> kept;
    for (const auto& [texture, unit, drawn] : candidates) {
        const auto begin = texture->layerBegin(unit);
        const auto end = begin + texture->layerBytes(unit);
        GuestMemory::CollectWritesUncached(begin, static_cast<std::size_t>(end - begin));
        if (GuestMemory::UnchangedSince(begin, static_cast<std::size_t>(end - begin), texture->layerGeneration[unit])) {
            kept.push_back({texture, unit, begin, end, texture->layerGeneration[unit], true, drawn});
            continue;
        }
        if (!drawn) continue;
        const auto first = std::max(begin, address) / block;
        const auto last = (std::min(end, address + bytes) - 1) / block;
        const auto from = std::max(begin, first * block);
        const auto to = std::min(end, (last + 1) * block);
        std::vector<std::uint64_t> generations(static_cast<std::size_t>(last - first + 1));
        for (std::size_t k = 0; k < generations.size(); ++k) generations[k] = texture->unitBlockGeneration(unit, (first + k) * block);
        std::vector<std::uint8_t> changed(generations.size());
        if (!GuestMemory::ChangedBlocks(from, static_cast<std::size_t>(to - from), generations, changed)) continue;
        for (std::size_t k = 0; k < generations.size(); ++k) {
            const auto at = (first + k) * block;
            const auto blockFrom = std::max(at, begin);
            const auto blockTo = std::min(at + block, end);
            const bool edge = blockFrom != at || blockTo != at + block;
            if (changed[k] == GuestMemory::BlockWritten && (!edge || !GuestMemory::UnchangedSince(blockFrom, static_cast<std::size_t>(blockTo - blockFrom), generations[k]))) continue;
            if (!kept.empty() && !kept.back().whole && kept.back().texture == texture && kept.back().unit == unit && kept.back().since == generations[k] && kept.back().to == blockFrom) kept.back().to = blockTo;
            else kept.push_back({texture, unit, blockFrom, blockTo, generations[k], false, true});
        }
    }
    const auto generation = stamp();
    if (generation == 0 || kept.empty()) return generation;
    std::vector<Kept> confirmed;
    for (const auto& entry : kept) {
        if ((entry.whole && !entry.drawn) || GuestMemory::UnchangedSinceCollected(entry.from, static_cast<std::size_t>(entry.to - entry.from), entry.since)) {
            confirmed.push_back(entry);
            continue;
        }
        if (entry.from / block == (entry.to - 1) / block) continue;
        const auto last = (std::min(entry.to, address + bytes) - 1) / block;
        for (auto at = std::max(entry.from, address) / block * block; at <= last * block; at += block) {
            const auto from = std::max(at, entry.from);
            const auto to = std::min(at + block, entry.to);
            if (GuestMemory::UnchangedSinceCollected(from, static_cast<std::size_t>(to - from), entry.since)) confirmed.push_back({entry.texture, entry.unit, from, to, entry.since, false, true});
        }
    }
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    for (const auto& entry : confirmed) {
        auto& texture = *entry.texture;
        if (!texture.layerPending[entry.unit]) continue;
        if (entry.whole) {
            texture.layerGeneration[entry.unit] = generation;
            texture.refreshGeneration();
            continue;
        }
        const auto spanBegin = texture.descriptor.baseAddress / block;
        if (texture.completionKept.empty()) texture.completionKept.assign(static_cast<std::size_t>((texture.descriptor.baseAddress + texture.guestBytes - 1) / block - spanBegin + 1), 0);
        for (auto at = entry.from / block; at <= (entry.to - 1) / block; ++at) texture.completionKept[static_cast<std::size_t>(at - spanBegin)] = generation;
    }
    return generation;
}

bool StorageTexture::AnyPendingInside(std::uint64_t address, std::size_t bytes, const StorageTexture* except) {
    auto& pending = Pending();
    if (pending.flushingCount.load(std::memory_order_acquire) == 0 && pending.textures.SurelyClear(address, bytes)) return false;
    std::lock_guard lock(pending.mutex);
    if (pending.textures.MayOverlap(address, bytes) && std::any_of(pending.textures.begin(), pending.textures.end(), [&](const StorageTexture* texture) { return texture != except && texture->overlaps(address, bytes) && texture->pendingUnitInside(address, bytes); })) return true;
    return std::any_of(pending.flushing.begin(), pending.flushing.end(), [&](const StorageTexture* texture) { return texture != except && texture->overlaps(address, bytes); });
}

bool StorageTexture::AnyPendingInside(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) {
    if (ranges.empty()) return false;
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    for (const auto& [begin, end] : ranges) {
        if (end <= begin) continue;
        const auto bytes = static_cast<std::size_t>(end - begin);
        for (const auto* texture : pending.flushing) {
            if (texture->overlaps(begin, bytes)) return true;
        }
        if (!pending.textures.MayOverlap(begin, bytes)) continue;
        for (const auto* texture : pending.textures) {
            if (texture->overlaps(begin, bytes) && texture->pendingUnitInside(begin, bytes)) return true;
        }
    }
    return false;
}

bool StorageTexture::AnyPendingOverlaps(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) {
    if (ranges.empty()) return false;
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    const auto overlapsAny = [&](const StorageTexture* texture) {
        for (const auto& [begin, end] : ranges) {
            if (end > begin && texture->overlaps(begin, static_cast<std::size_t>(end - begin))) return true;
        }
        return false;
    };
    if (std::any_of(ranges.begin(), ranges.end(), [&](const auto& range) { return range.second > range.first && pending.textures.MayOverlap(range.first, static_cast<std::size_t>(range.second - range.first)); })) {
        for (const auto* texture : pending.textures) {
            if (overlapsAny(texture)) return true;
        }
    }
    for (const auto* texture : pending.flushing) {
        if (overlapsAny(texture)) return true;
    }
    return false;
}

bool TableKeyFlushEnabled() {
    static const bool enabled = std::getenv("APS5_NO_TABLE_KEY_FLUSH") == nullptr;
    return enabled;
}

bool FlushTableKeys(std::span<const std::pair<std::uint64_t, std::uint64_t>> keyRanges) {
    if (!TableKeyFlushEnabled() || !GuestMemory::GpuMutex().HeldByThisThread()) return false;
    bool flushed = false;
    for (const auto& [begin, end] : keyRanges) {
        if (end <= begin) continue;
        const auto bytes = static_cast<std::size_t>(end - begin);
        if (!GuestMemory::Accessible(reinterpret_cast<const void*>(begin), bytes)) continue;
        bool published = false;
        try {
            if (StorageTexture::FlushPending(begin, bytes, nullptr, "image table keys", PublishScope::Whole, &published) || published) flushed = true;
        } catch (const std::runtime_error&) {
            flushed = true;
        }
    }
    if (!flushed) return false;
    auto* recorder = Recorder::Active();
    if (recorder == nullptr) return false;
    recorder->Submit();
    return true;
}

void StorageTexture::AppendPendingRanges(std::uint64_t address, std::size_t bytes, std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges) {
    if (bytes == 0) return;
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
    std::lock_guard gpu(GuestMemory::GpuMutex());
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    if (pending.textures.MayOverlap(address, bytes)) {
        for (const auto* texture : pending.textures) {
            if (!texture->overlaps(address, bytes)) continue;
            if (texture->descriptor.dccAddress != 0 && texture->uploadedKeys != DccKeys::Uncompressed) {
                if (texture->pendingUnitInside(address, bytes)) ranges.emplace_back(texture->descriptor.baseAddress, texture->guestBytes);
                continue;
            }
            for (std::uint32_t layer = 0; layer < texture->trackedLayers; ++layer) {
                if (!texture->layerPending[layer]) continue;
                const auto begin = texture->layerBegin(layer);
                const auto layerBytes = texture->layerBytes(layer);
                if (address < begin + layerBytes && begin < address + bytes) ranges.emplace_back(begin, layerBytes);
            }
        }
    }
    for (const auto* texture : pending.flushing) {
        if (texture->overlaps(address, bytes)) ranges.emplace_back(texture->descriptor.baseAddress, texture->guestBytes);
    }
}

bool StorageTexture::AnyPendingUnitsOverlap(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) {
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    for (const auto& [begin, end] : ranges) {
        if (end <= begin) continue;
        const auto bytes = static_cast<std::size_t>(end - begin);
        for (const auto* texture : pending.flushing) {
            if (texture->overlaps(begin, bytes)) return true;
        }
        if (!pending.textures.MayOverlap(begin, bytes)) continue;
        for (const auto* texture : pending.textures) {
            if (!texture->overlaps(begin, bytes)) continue;
            for (std::uint32_t layer = 0; layer < texture->trackedLayers; ++layer) {
                const auto unit = texture->layerBegin(layer);
                if (texture->layerPending[layer] && unit < end && begin < unit + texture->layerBytes(layer)) return true;
            }
        }
    }
    return false;
}

bool StorageTexture::AnyLiveOverlaps(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) {
    auto& live = Live();
    std::lock_guard lock(live.mutex);
    for (const auto& range : ranges) {
        if (range.second <= range.first) continue;
        const auto bytes = static_cast<std::size_t>(range.second - range.first);
        for (const auto* texture : live.textures) {
            if (texture->overlapsLive(range.first, bytes)) return true;
        }
    }
    return false;
}

std::uint64_t StorageTexture::PendingSerial() {
    return pendingSerial.load(std::memory_order_acquire);
}

bool StorageTexture::PendingClearOnThread(std::uint64_t address, std::size_t bytes) {
    if (!Pending().textures.ClearOnThread(address, bytes)) return false;
    if (const auto hook = flushingCheckHookForTest.load(std::memory_order_acquire)) hook(address, bytes);
    return true;
}

void Texture::NoteKept() const {
    keptPresent.store(Recorder::Presents(), std::memory_order_relaxed);
    keptAt.store(std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_relaxed);
}

void StorageTexture::NoteProved() const {
    provedPresent.store(Recorder::Presents(), std::memory_order_relaxed);
}

std::vector<std::shared_ptr<StorageTexture>> StorageTexture::overlappingPending(std::uint64_t address, std::size_t bytes) {
    // FlushPending's listing; the images stay alive across the caller's scan as there.
    std::vector<std::shared_ptr<StorageTexture>> overlapping;
    auto& pending = Pending();
    if (pending.textures.SurelyClear(address, bytes)) return overlapping;
    std::lock_guard lock(pending.mutex);
    if (!pending.textures.MayOverlap(address, bytes)) return overlapping;
    const auto* exempt = Refreshing::Get();
    for (auto* texture : pending.textures) {
        if (texture == exempt || !texture->overlaps(address, bytes) || !texture->pendingUnitInside(address, bytes)) continue;
        if (auto alive = texture->weak_from_this().lock()) overlapping.push_back(std::move(alive));
    }
    if (GuestMemory::GpuMutex().HeldByThisThread()) return overlapping;
    for (auto* texture : pending.flushing) {
        if (texture == exempt || texture->dirty || !texture->overlaps(address, bytes)) continue;
        if (auto alive = texture->weak_from_this().lock()) overlapping.push_back(std::move(alive));
    }
    return overlapping;
}

std::shared_ptr<StorageTexture> StorageTexture::StoreForQueuedReads(const GuestTextureResource& used, std::uint64_t usedBytes, bool sampled, bool depthCompare) {
    for (const auto& image : overlappingPending(used.baseAddress, static_cast<std::size_t>(usedBytes))) {
        const auto address = image->descriptor.baseAddress;
        const auto bytes = static_cast<std::size_t>(image->guestBytes);
        if (!AgcDriver::DriverDetail::DrawPipeline::HeldReads(address, bytes)) continue;
        if (sampled ? SampledViewUsesImage(image->context, *image, used, usedBytes, depthCompare) : StorageViewUsesImage(image->context, *image, used)) continue;
        if (AgcDriver::DriverDetail::DrawPipeline::HeldReads(address, bytes, image->writePosition)) return image;
        static_cast<void>(FlushPending(address, bytes, nullptr, "a storage image before a queued read"));
    }
    return nullptr;
}

void StorageTexture::StoreAfterQueuedReads(std::uint64_t written) const {
    const auto start = std::chrono::steady_clock::now();
    AgcDriver::DriverDetail::DrawPipeline::AwaitReads(descriptor.baseAddress, static_cast<std::size_t>(guestBytes), written);
    static_cast<void>(FlushPending(descriptor.baseAddress, static_cast<std::size_t>(guestBytes), nullptr, "a storage image behind a queued read"));
    heldStoreWaits.fetch_add(1, std::memory_order_relaxed);
    heldStoreWaitNs.fetch_add(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count()), std::memory_order_relaxed);
}

bool StorageTexture::blocksKept(std::span<const std::shared_ptr<StorageTexture>> images, std::uint64_t address, std::size_t bytes) {
    // The stamps are read outside the registry mutex (the tracker lock is never taken under it);
    // per pending layer, as the keep decision of writeBackLayers reads them.
    GuestMemory::AssertGpuLockHeld("StorageTexture::blocksKept");
    constexpr std::uint64_t block = 65536;
    const auto accessEnd = address + bytes;
    for (const auto& texture : images) {
        for (std::uint32_t layer = 0; layer < texture->trackedLayers; ++layer) {
            if (!texture->layerPending[layer]) continue;
            const auto begin = std::max(address, texture->layerBegin(layer));
            const auto end = std::min(accessEnd, texture->layerBegin(layer) + texture->layerBytes(layer));
            if (end <= begin) continue;
            if (texture->layerGeneration[layer] == 0) return false;
            for (auto at = begin & ~(block - 1); at < end; at += block) {
                if (!texture->keptByCpu(layer, std::max(at, begin), std::min(at + block, end))) return false;
            }
        }
    }
    return true;
}

void StorageTexture::ClassifyAccess(std::uint64_t address, std::size_t bytes, AccessClassification& out) {
    out = {};
    const auto overlapping = overlappingPending(address, bytes);
    if (overlapping.empty()) return;
    out.images = overlapping.size();
    const auto present = Recorder::Presents();
    for (const auto& texture : overlapping) {
        if (texture->provedPresent.load(std::memory_order_relaxed) + DeadImagePresents <= present) ++out.dead;
        else ++out.live;
    }
    if (bytes > ClassifyLimit) return;
    out.checked = true;
    GuestMemory::CollectWritesUncached(address, bytes);
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Hook);
    std::lock_guard gpu(GuestMemory::GpuMutex());
    out.allCpuWritten = blocksKept(overlapping, address, bytes);
}

bool StorageTexture::AccessKeptByCpu(std::uint64_t address, std::size_t bytes, std::size_t* images, std::size_t* evicted) {
    if (evicted != nullptr) *evicted = 0;
    const auto overlapping = overlappingPending(address, bytes);
    if (images != nullptr) *images = overlapping.size();
    if (overlapping.empty() || bytes > ClassifyLimit) return false;
    // The keep decision of a store sees every CPU write to the range up to now (an uncached
    // collect, as writeBackLayers makes it: a memo hit could leave the store's own faults for the
    // next walk); so must this one.
    GuestMemory::CollectWritesUncached(address, bytes);
    // A neighbour's write-back stamps the 64 KiB block its surface shares with one of these images
    // and then advances that image's layer generation past the stamp (advanceAdjacent), both under
    // the GpuMutex; read between the two, the stamp would pass for a CPU write and the access
    // would read the image's stale bytes in the block. Under the mutex the layer state is what a
    // store there would see, and the stamps only grow.
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Hook);
    std::lock_guard gpu(GuestMemory::GpuMutex());
    if (std::any_of(overlapping.begin(), overlapping.end(), [](const std::shared_ptr<StorageTexture>& texture) { return texture->drawnArea().drawn; })) return false;
    if (!blocksKept(overlapping, address, bytes)) return false;
    const auto site = static_cast<std::uint8_t>(GuestMemory::CurrentReadSite());
    std::size_t dropped = 0;
    for (const auto& texture : overlapping) {
        if (texture->evictStale(address, bytes, dropped)) continue;
        texture->hookSkips.fetch_add(1, std::memory_order_relaxed);
        texture->hookSkipSite.store(site, std::memory_order_relaxed);
        for (std::uint32_t layer = 0; layer < texture->trackedLayers; ++layer) {
            if (!texture->layerPending[layer] || address >= texture->layerBegin(layer) + texture->layerBytes(layer) || texture->layerBegin(layer) >= address + bytes) continue;
            texture->hookSkipLayer = layer;
            texture->hookSkipVersion = texture->version;
            texture->hookSkipGeneration = texture->layerGeneration[layer];
            break;
        }
    }
    if (evicted != nullptr) *evicted = dropped;
    return true;
}

namespace {

thread_local StorageTexture::MirrorPublishScope* mirrorPublishScope = nullptr;
std::atomic<std::uint64_t> mirrorPublished{0};
std::atomic<std::uint64_t> mirrorPublishedBytes{0};
std::atomic<std::uint64_t> mirrorPublishSkipped{0};
std::atomic<std::uint64_t> mirrorPublishFallbacks{0};
std::atomic<std::uint64_t> mirrorPublishRefreshes{0};
std::array<std::atomic<std::uint64_t>, StorageTexture::MirrorFallbackReasons> mirrorFallbackReasons{};
std::array<std::atomic<std::uint64_t>, StorageTexture::MirrorFallbackReasons> mirrorFallbackBytes{};

}

StorageTexture::MirrorPublishScope::MirrorPublishScope(std::vector<std::shared_ptr<StorageTexture>>& deferred, std::uint64_t address, std::size_t bytes) : previous(std::exchange(mirrorPublishScope, this)), deferred(deferred), address(address), bytes(bytes) {}

StorageTexture::MirrorPublishScope::~MirrorPublishScope() {
    mirrorPublishScope = previous;
}

bool StorageTexture::MirrorPublishEnabled() {
    static const bool enabled = std::getenv("APS5_NO_MIRROR_PUBLISH") == nullptr;
    return enabled;
}

const char* StorageTexture::MirrorFallbackName(MirrorFallback reason) {
    constexpr std::array<const char*, MirrorFallbackReasons> names{"read trap", "dcc keys", "drawn rect", "unwatched", "no generation", "copied mirror", "written by the build", "untracked", "no recorder", "unsettled"};
    return names[static_cast<std::size_t>(reason)];
}

std::optional<StorageTexture::MirrorFallback> StorageTexture::mirrorPublishRefusal() const {
    if (guardsReads()) return MirrorFallback::ReadTrap;
    if (descriptor.dccAddress != 0 && uploadedKeys != DccKeys::Uncompressed) return MirrorFallback::DccKeys;
    if (drawnArea().rect) return MirrorFallback::DrawnRect;
    if (!GuestMemory::Watched(descriptor.baseAddress, static_cast<std::size_t>(guestBytes))) return MirrorFallback::Unwatched;
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (layerPending[layer] && (layerGeneration[layer] == 0 || layerBeneath[layer])) return MirrorFallback::NoGeneration;
    }
    return std::nullopt;
}

bool StorageTexture::DeferToMirror(std::uint64_t address, std::size_t bytes) {
    auto* scope = mirrorPublishScope;
    if (scope == nullptr || scope->address != address || scope->bytes != bytes || !MirrorPublishEnabled() || Recorder::Active() == nullptr) return false;
    const auto overlapping = overlappingPending(address, bytes);
    if (overlapping.empty()) return false;
    {
        GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Hook);
        std::lock_guard gpu(GuestMemory::GpuMutex());
        bool refused = false;
        for (const auto& texture : overlapping) {
            if (const auto reason = texture->mirrorPublishRefusal()) {
                NoteMirrorPublishFallback(*reason, texture->guestBytes);
                refused = true;
            }
        }
        if (refused) return false;
    }
    static_cast<void>(FlushDepthPlanes(address, bytes));
    for (const auto& texture : overlapping) {
        if (std::find(scope->deferred.begin(), scope->deferred.end(), texture) == scope->deferred.end()) scope->deferred.push_back(texture);
    }
    return true;
}

std::optional<std::vector<std::pair<std::uint64_t, std::uint64_t>>> StorageTexture::MirrorPublishRanges(std::uint64_t begin, std::uint64_t end) const {
    GuestMemory::AssertGpuLockHeld("StorageTexture::MirrorPublishRanges");
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    const auto first = std::max(begin, descriptor.baseAddress);
    const auto last = std::min(end, descriptor.baseAddress + guestBytes);
    if (first >= last || !anyLayerPending()) return ranges;
    if (const auto reason = mirrorPublishRefusal()) {
        NoteMirrorPublishFallback(*reason, last - first);
        return std::nullopt;
    }
    constexpr std::uint64_t block = 65536;
    const auto spanBegin = first & ~(block - 1);
    const auto spanBlocks = static_cast<std::size_t>((last - spanBegin + block - 1) / block);
    GuestMemory::CollectWritesUncached(first, static_cast<std::size_t>(last - first));
    std::vector<std::uint64_t> generations(spanBlocks, 0);
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (!layerPending[layer]) continue;
        const auto from = std::max(first, layerBegin(layer));
        const auto to = std::min(last, layerBegin(layer) + layerBytes(layer));
        for (auto at = from & ~(block - 1); at < to; at += block) generations[static_cast<std::size_t>((at - spanBegin) / block)] = unitBlockGeneration(layer, at);
    }
    std::vector<std::uint8_t> changed(spanBlocks);
    if (!GuestMemory::ChangedBlocks(first, static_cast<std::size_t>(last - first), generations, changed)) {
        NoteMirrorPublishFallback(MirrorFallback::Untracked, last - first);
        return std::nullopt;
    }
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (!layerPending[layer]) continue;
        const auto unitBegin = layerBegin(layer);
        const auto unitEnd = unitBegin + layerBytes(layer);
        if (unitEnd <= first || last <= unitBegin) continue;
        for (auto at = std::max(first, unitBegin) & ~(block - 1); at < std::min(last, unitEnd); at += block) {
            const auto from = std::max(at, unitBegin);
            const auto to = std::min(at + block, unitEnd);
            if (from >= to) continue;
            const auto index = static_cast<std::size_t>((at - spanBegin) / block);
            if (keptAtUnwatchHolds(from, layer)) continue;
            const auto keepBegin = std::max(from, first);
            const auto keepEnd = std::min(to, last);
            if (keepBegin >= keepEnd) continue;
            const bool written = changed[index] == GuestMemory::BlockWritten && storedOverByCpu(layer, from, to);
            if (written) appendRanges(ranges, pagesLeftToGpu(layer, keepBegin, keepEnd));
            else appendRange(ranges, keepBegin, keepEnd);
        }
    }
    return ranges;
}

bool StorageTexture::MirrorPublishCurrent(const MirrorTarget& target, std::uint64_t begin, std::uint64_t end) const {
    const bool current = std::any_of(mirrorMemos.begin(), mirrorMemos.end(), [&](const MirrorPublishMemo& memo) { return memo.mirror == target.serial && memo.begin == begin && memo.end == end && memo.version == version && memo.uploads == target.uploads && GuestMemory::UnchangedSince(begin, static_cast<std::size_t>(end - begin), memo.tracker); });
    if (current) mirrorPublishSkipped.fetch_add(1, std::memory_order_relaxed);
    return current;
}

std::uint64_t StorageTexture::PublishIntoMirror(const MirrorTarget& target, std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges, std::uint64_t begin, std::uint64_t end) {
    GuestMemory::AssertGpuLockHeld("StorageTexture::PublishIntoMirror");
    auto* recorder = recorderFor(context);
    Require(recorder != nullptr, "a storage image publish into a heap mirror needs the active recorder");
    const auto tracker = GuestMemory::TrackerGeneration();
    const auto remember = [&] {
        const MirrorPublishMemo memo{target.serial, begin, end, version, target.uploads, tracker};
        const auto found = std::find_if(mirrorMemos.begin(), mirrorMemos.end(), [&](const MirrorPublishMemo& entry) { return entry.mirror == target.serial && entry.begin == begin && entry.end == end; });
        if (found != mirrorMemos.end()) *found = memo;
        else if (mirrorMemos.size() < 8) mirrorMemos.push_back(memo);
        else mirrorMemos[static_cast<std::size_t>(version % mirrorMemos.size())] = memo;
    };
    if (ranges.empty()) {
        remember();
        return 0;
    }
    const auto elementBytes = BytesPerElement(descriptor.format);
    std::vector<bool> layers(trackedLayers, false);
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        const auto unitBegin = layerBegin(layer);
        const auto unitEnd = unitBegin + layerBytes(layer);
        layers[layer] = std::any_of(ranges.begin(), ranges.end(), [&](const auto& range) { return range.first < unitEnd && unitBegin < range.second; });
    }
    const auto* storedLayers = !blockUnits && trackedLayers == arrayLayers && trackedLayers > 1 ? &layers : nullptr;
    const auto hullBegin = ranges.front().first;
    const auto hullEnd = ranges.back().second;
    std::uint64_t publishedBytes = 0;
    for (const auto& [from, to] : ranges) publishedBytes += to - from;
    auto linear = recorder->UploadScratchBuffer(Recorder::UploadScratch::Linear, static_cast<std::size_t>(sliceLinearBytes * arrayLayers));
    auto scratch = recorder->UploadScratchBuffer(Recorder::UploadScratch::Tiled, static_cast<std::size_t>(guestBytes));
    detiler.BeginBatch();
    const auto commands = recorder->Commands(PassBreak::WriteBack);
    const auto timing = recorder->BeginGpuTiming(Recorder::CommandClass::MirrorPublish);
    if (target.keep != nullptr) recorder->Keep(target.keep);
    if (auto self = weak_from_this().lock()) keepStorageTexture(*recorder, std::move(self));
    Recorder::CountBarriers(Recorder::CommandClass::MirrorPublish, 5);
    VkImageMemoryBarrier toSource{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toSource.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    toSource.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    toSource.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    toSource.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    toSource.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSource.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSource.image = image;
    toSource.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, descriptor.mipCount, 0, VK_REMAINING_ARRAY_LAYERS};
    const VkMemoryBarrier seedReady{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &seedReady, 0, nullptr, 1, &toSource);
    const VkBufferCopy seed{hullBegin - target.origin, hullBegin - descriptor.baseAddress, hullEnd - hullBegin};
    context.Function<PFN_vkCmdCopyBuffer>("vkCmdCopyBuffer")(commands, target.buffer, scratch->Handle(), 1, &seed);
    const auto regions = CopyRegions(storedLayers);
    context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, linear->Handle(), static_cast<std::uint32_t>(regions.size()), regions.data());
    const VkMemoryBarrier retileReady{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &retileReady, 0, nullptr, 0, nullptr);
    for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
        if (storedLayers != nullptr && !(*storedLayers)[layer]) continue;
        for (std::uint32_t level = 0; level < mips.size(); ++level) {
            if (!geometry.HasLayer(level, layer)) continue;
            const auto& mip = mips[level];
            detiler.Dispatch(commands, descriptor.tileMode, elementBytes, linear->Handle(), geometry.LinearLayerOffset(layer) + mip.linearOffset, scratch->Handle(), geometry.GuestOffset(layer, mip), mip, true, layer, geometry.thick, {.pipeBankXor = descriptor.pipeBankXor});
        }
    }
    const auto scratchDone = WholeBufferBarrier(scratch->Handle(), VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1, &scratchDone, 0, nullptr);
    std::vector<VkBufferCopy> copies;
    copies.reserve(ranges.size());
    for (const auto& [from, to] : ranges) copies.push_back({from - descriptor.baseAddress, from - target.origin, to - from});
    context.Function<PFN_vkCmdCopyBuffer>("vkCmdCopyBuffer")(commands, scratch->Handle(), target.buffer, static_cast<std::uint32_t>(copies.size()), copies.data());
    VkImageMemoryBarrier backToGeneral = toSource;
    backToGeneral.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    backToGeneral.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    backToGeneral.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    backToGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    const VkMemoryBarrier published{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &published, 0, nullptr, 1, &backToGeneral);
    recorder->EndGpuTiming(timing, publishedBytes);
    mirrorPublished.fetch_add(1, std::memory_order_relaxed);
    mirrorPublishedBytes.fetch_add(publishedBytes, std::memory_order_relaxed);
    remember();
    return publishedBytes;
}

StorageTexture::MirrorPublishCounts StorageTexture::MirrorPublishTotals() {
    MirrorPublishCounts counts{mirrorPublished.load(std::memory_order_relaxed), mirrorPublishedBytes.load(std::memory_order_relaxed), mirrorPublishSkipped.load(std::memory_order_relaxed), mirrorPublishFallbacks.load(std::memory_order_relaxed), mirrorPublishRefreshes.load(std::memory_order_relaxed)};
    for (std::size_t reason = 0; reason < MirrorFallbackReasons; ++reason) {
        counts.reasons[reason] = mirrorFallbackReasons[reason].load(std::memory_order_relaxed);
        counts.reasonBytes[reason] = mirrorFallbackBytes[reason].load(std::memory_order_relaxed);
    }
    return counts;
}

void StorageTexture::NoteMirrorPublishFallback(MirrorFallback reason, std::uint64_t bytes) {
    mirrorPublishFallbacks.fetch_add(1, std::memory_order_relaxed);
    mirrorFallbackReasons[static_cast<std::size_t>(reason)].fetch_add(1, std::memory_order_relaxed);
    mirrorFallbackBytes[static_cast<std::size_t>(reason)].fetch_add(bytes, std::memory_order_relaxed);
}

void StorageTexture::NoteMirrorPublishRefresh() {
    mirrorPublishRefreshes.fetch_add(1, std::memory_order_relaxed);
}

bool StorageTexture::evictStale(std::uint64_t address, std::size_t bytes, std::size_t& dropped) {
    static const bool staleEvict = std::getenv("APS5_STALE_EVICT") != nullptr;
    constexpr std::uint64_t block = 65536;
    // writeBack's selection for the access: the pending layers it overlaps, every one under a
    // clear code (see there), or every one of a dead image (H3).
    const bool whole = storesWhole();
    const bool all = whole || (staleEvict && provedPresent.load(std::memory_order_relaxed) + DeadImagePresents <= Recorder::Presents());
    const auto accessEnd = address + bytes;
    const auto selected = [&](std::uint32_t layer) {
        return layerPending[layer] && (all || (address < layerBegin(layer) + layerBytes(layer) && layerBegin(layer) < accessEnd));
    };
    std::uint64_t first = descriptor.baseAddress + guestBytes;
    std::uint64_t last = descriptor.baseAddress;
    bool beyond = false;
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (!selected(layer)) continue;
        if (layerGeneration[layer] == 0) return false;
        const auto begin = layerBegin(layer);
        const auto end = begin + layerBytes(layer);
        first = std::min(first, begin);
        last = std::max(last, end);
        if (begin < (address & ~(block - 1)) || end > ((accessEnd + block - 1) & ~(block - 1))) beyond = true;
    }
    if (last <= first) return false;
    if (beyond) {
        // Blocks outside the access's own were not collected by this call: the walk of the layers'
        // span (a write-back's own) runs once per present per image.
        const auto present = Recorder::Presents();
        if (staleCheckPresent == present) return false;
        staleCheckPresent = present;
        GuestMemory::CollectWritesUncached(first, static_cast<std::size_t>(last - first));
    }
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (selected(layer) && !unitKeptByCpu(layer)) return false;
    }
    bool lost = false;
    for (std::uint32_t layer = 0; layer < trackedLayers && !lost; ++layer) lost = selected(layer) && !unitUnmapped(layer);
    // As the empty write-back leaves the layers: no results pending, the generation unchanged (the
    // stamps make their next Refresh re-upload), `original` no longer vouching for the bytes.
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (!selected(layer)) continue;
        layerPending[layer] = false;
        layerOriginal[layer] = false;
        cancelStoredSave(layer);
    }
    if (lost) NoteResultWarning(ResultWarning::ImageResultsDropped);
    releaseUnheldOriginal();
    if (!anyLayerPending()) {
        ++dropped;
        staleEvicted.fetch_add(1, std::memory_order_relaxed);
    }
    reconcilePending();
    return true;
}

bool StorageTexture::skippedResultsInside(std::uint64_t address, std::size_t bytes) const {
    const auto layer = hookSkipLayer;
    if (layer >= trackedLayers || !layerPending[layer] || version != hookSkipVersion || layerGeneration[layer] != hookSkipGeneration) return false;
    const bool whole = storesWhole();
    return whole || (address < layerBegin(layer) + layerBytes(layer) && layerBegin(layer) < address + bytes);
}

StorageTexture::HookSkipCounts StorageTexture::TakeHookSkipCounts() {
    return {flushedAfterSkip.exchange(0, std::memory_order_relaxed), flushedAfterSkipSameSite.exchange(0, std::memory_order_relaxed)};
}

namespace {
struct OwnPendingMovesSlot {};
struct OwnRefreshWorkSlot {};
}

std::uint64_t StorageTexture::OwnPendingMoves() {
    return HostThreadSlot<std::uint64_t, OwnPendingMovesSlot>::Get();
}

std::uint64_t StorageTexture::OwnRefreshWork() {
    return HostThreadSlot<std::uint64_t, OwnRefreshWorkSlot>::Get();
}

void StorageTexture::NoteRefreshWork() {
    HostThreadSlot<std::uint64_t, OwnRefreshWorkSlot>::Set(OwnRefreshWork() + 1);
}

std::uint64_t StorageTexture::GpuClears() {
    return Profile().storageRecordedClears + Profile().storageWaitedClears;
}

StorageTexture::OrderedSkipCounts StorageTexture::TakeOrderedSkipCounts() {
    return {orderedFlushSkips.exchange(0, std::memory_order_relaxed), orderedRefreshSkips.exchange(0, std::memory_order_relaxed)};
}

void StorageTexture::SetFlushFailureForTest(bool fail) {
    flushFailureForTest.store(fail, std::memory_order_release);
}

int StorageTexture::TakeFlushFailureForTest() {
    return flushFailureFiredForTest.exchange(0, std::memory_order_acq_rel);
}

void StorageTexture::SetStoreFailureForTest(bool fail) {
    storeFailureForTest.store(fail, std::memory_order_release);
}

bool StorageTexture::OrderedFlushArmedForTest() {
    return GpuOrderedFlush();
}

StorageTexture::DrawnStoreCounts StorageTexture::TakeDrawnStoreCounts() {
    return {drawnStores.exchange(0, std::memory_order_relaxed), drawnStoreRegions.exchange(0, std::memory_order_relaxed)};
}

void StorageTexture::BumpPendingSerial() {
    pendingSerial.fetch_add(1, std::memory_order_release);
    HostThreadSlot<std::uint64_t, OwnPendingMovesSlot>::Set(OwnPendingMoves() + 1);
}

bool StorageTexture::ScanPending(std::span<PendingQuery> queries) {
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    bool identities = true;
    for (auto& query : queries) {
        query.overlaps = false;
        query.found = nullptr;
        if (query.end <= query.begin) continue;
        const auto bytes = static_cast<std::size_t>(query.end - query.begin);
        if (pending.textures.MayOverlap(query.begin, bytes)) {
            for (const auto* texture : pending.textures) {
                if (!texture->pendingOverlapsRange(query.begin, bytes)) continue;
                if (query.found == nullptr && texture->descriptor.baseAddress == query.begin && texture->guestBytes >= bytes) query.found = registeredPending(query.begin, bytes, true);
                if (texture != query.except) query.overlaps = true;
            }
        }
        for (const auto* texture : pending.flushing) {
            if (texture != query.except && texture->overlaps(query.begin, bytes)) query.overlaps = true;
        }
        if (query.pending != nullptr && query.found != query.pending) identities = false;
    }
    return identities;
}

bool StorageTexture::Created() {
    return storageTexturesCreated().load(std::memory_order_acquire);
}

void StorageTexture::NoteUnmapped(std::uint64_t address, std::size_t bytes) {
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    if (pending.flushing.empty() && !pending.textures.MayOverlap(address, bytes)) return;
    const auto end = address + bytes;
    const auto mark = [&](StorageTexture* texture) {
        if (!texture->overlaps(address, bytes)) return;
        for (std::uint32_t unit = 0; unit < texture->trackedLayers && unit < texture->layerUnmapped.size(); ++unit) {
            if (!texture->layerPending[unit] || texture->layerBegin(unit) < address || texture->layerBegin(unit) + texture->layerBytes(unit) > end) continue;
            texture->layerUnmapped[unit] = true;
            texture->anyUnmapped.store(true, std::memory_order_release);
        }
    };
    for (auto* texture : pending.textures) mark(texture);
    for (auto* texture : pending.flushing) mark(texture);
}

const StorageTexture::OverwriteClaim*& StorageTexture::ClaimedOverwrite() {
    thread_local const OverwriteClaim* claim = nullptr;
    return claim;
}

void StorageTexture::ForgetUpload() {
    refreshProof = {};
    provedEpoch.store(0, std::memory_order_relaxed);
    generation = 0;
    layerGeneration.assign(trackedLayers, 0);
}

std::size_t StorageTexture::DiscardPendingCovered(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges, const StorageTexture* self) {
    const auto inside = [&](std::uint64_t begin, std::uint64_t end) {
        return std::any_of(ranges.begin(), ranges.end(), [&](const auto& range) { return range.first <= begin && end <= range.second; });
    };
    const auto touches = [&](const StorageTexture& texture) {
        return std::any_of(ranges.begin(), ranges.end(), [&](const auto& range) { return texture.overlaps(range.first, static_cast<std::size_t>(range.second - range.first)); });
    };
    std::vector<std::shared_ptr<StorageTexture>> unitStored;
    for (const auto& range : ranges) {
        for (auto& other : overlappingPending(range.first, static_cast<std::size_t>(range.second - range.first))) {
            if (other.get() != self && other->descriptor.dccAddress != 0 && !other->storesWhole()) unitStored.push_back(std::move(other));
        }
    }
    const auto storedByUnits = [&](const StorageTexture* texture) {
        return texture->descriptor.dccAddress == 0 || std::any_of(unitStored.begin(), unitStored.end(), [&](const auto& other) { return other.get() == texture; });
    };
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    if (std::any_of(pending.flushing.begin(), pending.flushing.end(), [&](const StorageTexture* texture) { return texture != self && touches(*texture); })) return 0;
    std::size_t discarded = 0;
    const auto* exempt = Refreshing::Get();
    for (auto it = pending.textures.begin(); it != pending.textures.end();) {
        auto* texture = *it;
        if (texture == self || texture == exempt || !touches(*texture) || !storedByUnits(texture)) {
            ++it;
            continue;
        }
        if (inside(texture->descriptor.baseAddress, texture->descriptor.baseAddress + texture->guestBytes)) {
            texture->dirty = false;
            texture->layerPending.assign(texture->trackedLayers, false);
            texture->layerOriginal.assign(texture->trackedLayers, false);
            texture->cancelStoredSaves();
            texture->forgetDrawn();
            texture->releaseOwnReadTrap();
            it = pending.textures.erase(it);
            ++discarded;
            continue;
        }
        bool dropped = false;
        if (texture->blockUnits) {
            for (std::uint32_t unit = 0; unit < texture->trackedLayers; ++unit) {
                const auto unitBegin = texture->layerBegin(unit);
                if (!texture->layerPending[unit] || !inside(unitBegin, unitBegin + texture->layerBytes(unit))) continue;
                texture->layerPending[unit] = false;
                texture->layerOriginal[unit] = false;
                texture->cancelStoredSave(unit);
                unitsDropped.fetch_add(1, std::memory_order_relaxed);
                dropped = true;
            }
        }
        if (dropped) ++discarded;
        if (dropped && !texture->anyLayerPending()) {
            texture->dirty = false;
            texture->releaseOwnReadTrap();
            it = pending.textures.erase(it);
            continue;
        }
        ++it;
    }
    if (discarded != 0) BumpPendingSerial();
    return discarded;
}

std::size_t StorageTexture::DiscardPendingInside(std::uint64_t address, std::size_t bytes) {
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    std::size_t discarded = 0;
    const auto end = address + bytes;
    const auto* exempt = Refreshing::Get();
    for (auto it = pending.textures.begin(); it != pending.textures.end();) {
        auto* texture = *it;
        const auto begin = texture->descriptor.baseAddress;
        if (texture != exempt && begin >= address && begin + texture->guestBytes <= end) {
            // The content no longer matches guest memory anywhere: the next use re-uploads once the
            // fill stamped the range, never from a matching `original` (the fill may not have
            // touched the bytes a CPU-path upload copied).
            texture->dirty = false;
            texture->layerPending.assign(texture->trackedLayers, false);
            texture->layerOriginal.assign(texture->trackedLayers, false);
            texture->cancelStoredSaves();
            texture->forgetDrawn();
            texture->releaseOwnReadTrap();
            it = pending.textures.erase(it);
            ++discarded;
        } else if (texture != exempt && texture->blockUnits && texture->overlaps(address, bytes)) {
            // Its units wholly inside the range are dead too (re-uploaded from the range's bytes at
            // the next use, never from a matching `original`: the dropped units hold results the
            // bytes never received); the others stay pending.
            bool dropped = false;
            for (std::uint32_t unit = 0; unit < texture->trackedLayers; ++unit) {
                const auto unitBegin = texture->layerBegin(unit);
                if (!texture->layerPending[unit] || unitBegin < address || unitBegin + texture->layerBytes(unit) > end) continue;
                texture->layerPending[unit] = false;
                texture->layerOriginal[unit] = false;
                texture->cancelStoredSave(unit);
                unitsDropped.fetch_add(1, std::memory_order_relaxed);
                dropped = true;
            }
            if (dropped) ++discarded;
            if (dropped && !texture->anyLayerPending()) {
                texture->dirty = false;
                texture->releaseOwnReadTrap();
                it = pending.textures.erase(it);
                continue;
            }
            ++it;
        } else {
            ++it;
        }
    }
    if (discarded != 0) BumpPendingSerial();
    return discarded;
}

StorageTexture::FillCoverage StorageTexture::ClassifyFill(std::uint64_t address, std::size_t bytes) {
    FillCoverage coverage;
    auto& live = Live();
    std::lock_guard lock(live.mutex);
    std::vector<StorageTexture*> overlapping;
    for (auto* texture : live.textures) {
        if (texture->overlapsLive(address, bytes)) overlapping.push_back(texture);
    }
    const auto end = address + bytes;
    StorageTexture* covered = nullptr;
    // The newest of several exact matches (the registry is in construction order): the same
    // surface under two storage formats keeps two images, and the older one may be bound by
    // nothing any more, so clearing it would only revive it for a write-back.
    for (auto* texture : overlapping) {
        if (texture->descriptor.baseAddress == address && texture->guestBytes == bytes) {
            covered = texture;
            coverage.cover = FillCover::Exact;
            coverage.layer = WholeImage;
        }
    }
    // APS5_NO_LAYER_REFUSAL_MEMO=1: match a layer of an image whose surface check failed at its
    // current generation anyway (the whole-surface collect that check costs then runs per fill).
    static const bool layerMemo = std::getenv("APS5_NO_LAYER_REFUSAL_MEMO") == nullptr;
    for (auto* texture : overlapping) {
        if (covered != nullptr) break;
        // One array layer of a thin surface: its guest bytes are one contiguous slice.
        const auto& geometry = texture->geometry;
        const auto base = texture->descriptor.baseAddress;
        if (geometry.layers < 2 || geometry.thick || geometry.levelMajor || geometry.imageDepth != 1 || geometry.layers != geometry.imageLayers || geometry.layerBytes != bytes || geometry.layerBytes * geometry.layers != texture->guestBytes || address < base) continue;
        if (layerMemo && texture->layerRefusedGeneration == texture->generation) continue;
        const auto offset = address - base;
        if (offset % bytes != 0 || offset / bytes >= geometry.layers) continue;
        covered = texture;
        coverage.cover = FillCover::Layer;
        coverage.layer = static_cast<std::uint32_t>(offset / bytes);
    }
    if (covered != nullptr) {
        coverage.image = covered->weak_from_this().lock();
        if (coverage.image == nullptr) {
            coverage.cover = FillCover::None;
        } else {
            for (const auto* texture : overlapping) {
                if (texture == covered) continue;
                ++coverage.others;
                if (texture->descriptor.baseAddress >= address && texture->descriptor.baseAddress + texture->guestBytes <= end) ++coverage.inside;
            }
        }
    } else if (std::any_of(live.textures.begin(), live.textures.end(), [&](const StorageTexture* texture) { return texture->keysFillMatches(address, bytes, !overlapping.empty()); })) {
        coverage.cover = FillCover::Keys;
    } else if (overlapping.size() > 1) {
        coverage.cover = FillCover::Several;
    } else if (overlapping.size() == 1) {
        auto* single = overlapping.front();
        const auto begin = single->descriptor.baseAddress;
        const auto stop = begin + single->guestBytes;
        if (address >= begin && end <= stop) coverage.cover = FillCover::Inside;
        else if (address <= begin && end >= stop) coverage.cover = FillCover::Around;
        else coverage.cover = FillCover::Straddle;
    }
    // Debug aid: APS5_TRACE_FILL_COVER=1 prints the first fills that meet images without covering
    // one of them (or a layer of one), with the images' surfaces, so a wider conversion can be
    // designed from them.
    static const bool trace = std::getenv("APS5_TRACE_FILL_COVER") != nullptr;
    static int traced = 0;
    const auto cover = coverage.cover;
    if (trace && (cover == FillCover::Inside || cover == FillCover::Around || cover == FillCover::Straddle || cover == FillCover::Several) && traced < 96) {
        ++traced;
        std::fprintf(stderr, "[fill-cover] fill 0x%llx+0x%zx meets %zu image(s):", static_cast<unsigned long long>(address), bytes, overlapping.size());
        for (const auto* texture : overlapping) {
            const auto& d = texture->descriptor;
            std::fprintf(stderr, " [0x%llx+0x%llx %ux%u mips %u layers %u dim %d tile %d format %u dcc 0x%llx%s]", static_cast<unsigned long long>(d.baseAddress), static_cast<unsigned long long>(texture->guestBytes), d.width, d.height, d.mipCount, texture->geometry.imageLayers, static_cast<int>(d.dimension), static_cast<int>(d.tileMode), d.format, static_cast<unsigned long long>(d.dccAddress), texture->dirty ? " dirty" : "");
        }
        std::fprintf(stderr, "\n");
    }
    return coverage;
}

std::size_t StorageTexture::NoteKeysFill(std::uint64_t address, std::size_t bytes, std::uint8_t key) {
    static const bool refillDisabled = std::getenv("APS5_NO_KEYS_REFILL") != nullptr;
    DccKeys keys = DccKeys::Mixed;
    switch (key) {
        case 0x00: keys = DccKeys::Clear0000; break;
        case 0x40: keys = DccKeys::Clear0001; break;
        case 0x80: keys = DccKeys::Clear1110; break;
        case 0xc0: keys = DccKeys::Clear1111; break;
        case 0x20: keys = DccKeys::ClearRegister; break;
        case 0xff: keys = DccKeys::Uncompressed; break;
        default: return 0;
    }
    static const bool traceKeys = std::getenv("APS5_TRACE_DCC_KEYS") != nullptr;
    auto& live = Live();
    std::lock_guard lock(live.mutex);
    const bool overlapped = std::any_of(live.textures.begin(), live.textures.end(), [&](const StorageTexture* texture) { return texture->overlapsLive(address, bytes); });
    std::size_t covered = 0;
    for (auto* texture : live.textures) {
        if (!texture->keysFillMatches(address, bytes, overlapped)) continue;
        texture->filledKeys = keys;
        ++covered;
        if (traceKeys && IsDccClear(keys)) std::fprintf(stderr, "[dcc-keys] %s key fill over 0x%llx+0x%llx (uploaded %s, dirty %d)\n", DccKeysName(keys), static_cast<unsigned long long>(texture->descriptor.baseAddress), static_cast<unsigned long long>(texture->guestBytes), DccKeysName(texture->uploadedKeys), texture->dirty ? 1 : 0);
        if (refillDisabled || !IsDccClear(keys) || texture->uploadedKeys != keys) continue;
        texture->uploadedKeys = DccKeys::Uncompressed;
    }
    return covered;
}

std::vector<StorageTexture::DccKeyWriterHit> StorageTexture::DccKeyWriterHits(std::span<const std::pair<std::uint64_t, std::uint64_t>> writes) {
    std::vector<DccKeyWriterHit> hits;
    if (writes.empty()) return hits;
    auto& live = Live();
    std::lock_guard lock(live.mutex);
    for (const auto* texture : live.textures) {
        if (texture->released || texture->descriptor.baseAddress == 0 || texture->descriptor.dccAddress == 0 || texture->guestBytes == 0) continue;
        const auto keyCount = DccKeyCount(texture->descriptor, texture->guestBytes);
        if (keyCount == 0) continue;
        const auto keyBegin = texture->descriptor.dccAddress;
        const auto keyBytes = static_cast<std::uint64_t>(keyCount);
        if (keyBytes > std::numeric_limits<std::uint64_t>::max() - keyBegin) continue;
        const auto keyEnd = keyBegin + keyBytes;
        for (const auto& [writeBegin, writeEnd] : writes) {
            if (writeBegin == 0 || writeEnd <= writeBegin) continue;
            const auto hitBegin = std::max(keyBegin, writeBegin);
            const auto hitEnd = std::min(keyEnd, writeEnd);
            if (hitBegin >= hitEnd) continue;
            hits.push_back({texture->descriptor.baseAddress, texture->guestBytes, keyBegin, keyBytes, texture->uploadedKeys, writeBegin, writeEnd, hitBegin, hitEnd});
        }
    }
    return hits;
}

void StorageTexture::TraceDccKeyWriters(const char* writer, std::span<const std::pair<std::uint64_t, std::uint64_t>> writes) {
    const auto hits = DccKeyWriterHits(writes);
    if (hits.empty()) return;
    const auto packet = GuestMemory::CurrentPacket();
    for (const auto& hit : hits) {
        std::fprintf(stderr,
            "[dcc-keys] possible writer %s surface 0x%llx+0x%llx (%s) keys 0x%llx+0x%llx buffer [0x%llx,0x%llx) hit [0x%llx,0x%llx) (packet 0x%x queue 0x%x)\n",
            writer,
            static_cast<unsigned long long>(hit.surfaceAddress),
            static_cast<unsigned long long>(hit.surfaceBytes),
            DccKeysName(hit.uploadedKeys),
            static_cast<unsigned long long>(hit.keysAddress),
            static_cast<unsigned long long>(hit.keysBytes),
            static_cast<unsigned long long>(hit.writeBegin),
            static_cast<unsigned long long>(hit.writeEnd),
            static_cast<unsigned long long>(hit.hitBegin),
            static_cast<unsigned long long>(hit.hitEnd),
            packet.opcode,
            packet.queue);
    }
}

std::size_t StorageTexture::ClearByKeysFill(std::uint64_t address, std::size_t bytes, std::uint8_t key) {
    static const bool enabled = [] { const char* text = std::getenv("APS5_KEYS_FILL_CLEAR"); return text != nullptr && std::strcmp(text, "1") == 0; }();
    if (!enabled) return 0;
    DccKeys keys = DccKeys::Mixed;
    switch (key) {
        case 0x00: keys = DccKeys::Clear0000; break;
        case 0x40: keys = DccKeys::Clear0001; break;
        case 0x80: keys = DccKeys::Clear1110; break;
        case 0xc0: keys = DccKeys::Clear1111; break;
        case 0x20: keys = DccKeys::ClearRegister; break;
        default: return 0;
    }
    std::vector<std::shared_ptr<StorageTexture>> covered;
    {
        auto& live = Live();
        std::lock_guard lock(live.mutex);
        const bool overlapped = std::any_of(live.textures.begin(), live.textures.end(), [&](const StorageTexture* texture) { return texture->overlapsLive(address, bytes); });
        for (auto* texture : live.textures) {
            if (!texture->keysFillMatches(address, bytes, overlapped)) continue;
            if (auto shared = texture->weak_from_this().lock()) covered.push_back(std::move(shared));
        }
    }
    std::size_t cleared = 0;
    for (const auto& texture : covered) {
        if (texture->clearByKeysFill(keys, key)) ++cleared;
    }
    return cleared;
}

bool StorageTexture::clearByKeysFill(DccKeys keys, std::uint8_t key) {
    static const bool traceKeys = std::getenv("APS5_TRACE_DCC_KEYS") != nullptr;
    VkClearColorValue clearValue{};
    auto* recorder = Recorder::Active();
    const char* refusal = !StorageKeyClearColor(storageFormat, descriptor.format, keys, descriptor.dccAlphaOnMsb, clearValue) ? (keys == DccKeys::ClearRegister ? "clear-register code" : "no clear value in the storage format") : recorder == nullptr ? "no recorder" : nullptr;
    if (refusal != nullptr) {
        static std::atomic<bool> reported{false};
        if (!reported.exchange(true)) std::fprintf(stderr, "[dcc-keys] key fill 0x%02x (%s) over surface 0x%llx+0x%llx (guest format %u, vk format %d, keys 0x%llx) not applied at once: %s\n", key, DccKeysName(keys), static_cast<unsigned long long>(descriptor.baseAddress), static_cast<unsigned long long>(guestBytes), descriptor.format, static_cast<int>(storageFormat), static_cast<unsigned long long>(descriptor.dccAddress), refusal);
        return false;
    }
    std::size_t droppedUnits = 0;
    const bool wasDirty = dirty;
    {
        auto& pending = Pending();
        std::lock_guard lock(pending.mutex);
        droppedUnits = layerPending.Count();
        layerPending.assign(trackedLayers, false);
        releaseOwnReadTrap();
        if (dirty) {
            dirty = false;
            pending.textures.remove(this);
            BumpPendingSerial();
        }
    }
    const auto commands = recorder->Commands(PassBreak::Metadata);
    const auto timing = recorder->BeginGpuTiming(Recorder::CommandClass::DccClear);
    if (auto self = weak_from_this().lock()) keepStorageTexture(*recorder, std::move(self));
    Recorder::CountBarriers(Recorder::CommandClass::DccClear, 2);
    if (Recorder::BarrierValidate()) {
        const std::pair<VkImage, bool> clearedImage{image, true};
        recorder->NoteAccess(Recorder::CommandClass::DccClear, Recorder::Access{{}, {}, std::span(&clearedImage, 1), VK_PIPELINE_STAGE_TRANSFER_BIT});
    }
    VkImageMemoryBarrier toClear{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toClear.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    toClear.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toClear.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    toClear.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toClear.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toClear.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toClear.image = image;
    toClear.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, descriptor.mipCount, 0, VK_REMAINING_ARRAY_LAYERS};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toClear);
    clearImage(commands, clearValue, toClear.subresourceRange);
    VkImageMemoryBarrier toGeneral = toClear;
    toGeneral.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toGeneral.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    toGeneral.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &toGeneral);
    recorder->EndGpuTiming(timing, guestBytes);
    layerOriginal.assign(trackedLayers, false);
    cancelStoredSaves();
    releaseUnheldOriginal();
    uploadedKeys = keys;
    filledKeys = DccKeys::Uncompressed;
    keyProof = {};
    forgetBorrowed(0, trackedLayers);
    forgetUnwatchHash(0, trackedLayers);
    const auto now = GuestMemory::CollectWrites(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) layerGeneration[layer] = collectedLayerGeneration(layer, now);
    refreshGeneration();
    ++version;
    if (traceKeys) std::fprintf(stderr, "[dcc-keys] key fill %s clears 0x%llx+0x%llx at once (keys 0x%llx, %zu pending units dropped, dirty %d)\n", DccKeysName(keys), static_cast<unsigned long long>(descriptor.baseAddress), static_cast<unsigned long long>(guestBytes), static_cast<unsigned long long>(descriptor.dccAddress), droppedUnits, wasDirty ? 1 : 0);
    return true;
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> StorageTexture::bytesBetweenTexels(std::uint32_t layer) const {
    constexpr std::uint64_t FillGranule = 16;
    constexpr std::uint64_t JoinedDistance = 65536;
    const auto first = layer == WholeImage ? std::uint64_t{0} : geometry.GuestLayerOffset(layer);
    const std::pair<std::uint64_t, std::uint64_t> range{first, first + (layer == WholeImage ? guestBytes : geometry.layerBytes)};
    std::vector<std::pair<std::uint64_t, std::uint64_t>> joined;
    for (const auto& [from, to] : uncoveredBytes(std::span(&range, 1))) {
        const auto begin = descriptor.baseAddress + from / FillGranule * FillGranule;
        const auto end = descriptor.baseAddress + std::min((to + FillGranule - 1) / FillGranule * FillGranule, range.second);
        if (!joined.empty() && begin <= joined.back().second + JoinedDistance) joined.back().second = end;
        else joined.emplace_back(begin, end);
    }
    return joined;
}

bool StorageTexture::FillClear(std::span<const std::uint32_t, 4> pattern, std::uint32_t layer, const char*& refusal, bool allowRegisterClear, const FillBytes& fillBetweenTexels) {
    // Debug aid (APS5_TRACE_FILL_COVER=1): the first layer covers refused, with the surface, the
    // pattern and the generation the refusal was memoized at (ClassifyFill's layerRefusedGeneration).
    static const bool trace = std::getenv("APS5_TRACE_FILL_COVER") != nullptr;
    struct TraceLayerRefusal {
        const StorageTexture& texture;
        std::span<const std::uint32_t, 4> pattern;
        std::uint32_t layer;
        const char*& refusal;
        bool cleared = false;
        ~TraceLayerRefusal() {
            static std::atomic<int> traced{0};
            if (cleared || !trace || layer == WholeImage || refusal == nullptr || traced.fetch_add(1) >= 64) return;
            const auto& d = texture.descriptor;
            std::fprintf(stderr, "[fill-cover] layer %u of 0x%llx+0x%llx (%ux%u mips %u layers %u, %llu bytes per layer, format %u tile %d dcc 0x%llx%s) refused: %s; pattern %08x %08x %08x %08x; generation %llu\n", layer, static_cast<unsigned long long>(d.baseAddress), static_cast<unsigned long long>(texture.guestBytes), d.width, d.height, d.mipCount, texture.geometry.imageLayers, static_cast<unsigned long long>(texture.geometry.layerBytes), d.format, static_cast<int>(d.tileMode), static_cast<unsigned long long>(d.dccAddress), texture.dirty ? ", dirty" : "", refusal, pattern[0], pattern[1], pattern[2], pattern[3], static_cast<unsigned long long>(texture.generation));
        }
    } traceRefusal{*this, pattern, layer, refusal};
    VkClearColorValue clearValue{};
    const auto elementBytes = BytesPerElement(descriptor.format);
    if (!FillClearColor(storageFormat, elementBytes, pattern, clearValue) && !(ClearKeepsDenormals(context, storageFormat) && FillClearColor(storageFormat, elementBytes, pattern, clearValue, true))) {
        refusal = "pattern";
        return false;
    }
    if (layer != WholeImage && (layer >= geometry.imageLayers || geometry.thick || geometry.imageDepth != 1)) {
        refusal = "layer";
        return false;
    }
    if (descriptor.dccAddress != 0) {
        // Under a clear code reads see that value whatever the texels hold, and keys a recorded
        // kernel still writes are not in the bytes yet: only keys that read as uncompressed now let
        // the image stand for the texels.
        if (!allowRegisterClear && Recorder::SnapshotWriteOverlaps(descriptor.dccAddress, static_cast<std::size_t>(guestBytes / 256))) {
            refusal = "keys pending";
            return false;
        }
        if (TextureClearKeys(descriptor, guestBytes) != DccKeys::Uncompressed) {
            refusal = "keys";
            return false;
        }
    }
    auto* recorder = Recorder::Active();
    if (recorder == nullptr) {
        refusal = "no recorder";
        return false;
    }
    const auto begin = layer == WholeImage ? descriptor.baseAddress : descriptor.baseAddress + geometry.GuestLayerOffset(layer);
    const auto bytes = static_cast<std::size_t>(layer == WholeImage ? guestBytes : geometry.layerBytes);
    // A tracked layer answers for itself (its own generation and pending flag): the rest of the
    // surface may have changed under the image, which its own layers' next use uploads.
    if (layer != WholeImage && trackedLayers == 1) {
        // The rest of the surface keeps the image's content, which must still be what guest memory
        // holds: the one generation the write-back keeps CPU-written blocks after moves to now. A
        // surface that changed under the image (another image's results stored into its memory, a
        // fill of another layer stored as bytes) is not refreshed here: the images so filled at the
        // movie stage are stale ones of an earlier use of the memory, and reviving one every frame
        // (a 60 MiB write-back and re-upload inside the fill) cost what the conversion gained.
        // Uncached, as writeBack's keep decision walks: a memo hit of this submission's epoch
        // would leave pages the game dirtied since that walk unconsumed, and the check below
        // would pass over them.
        GuestMemory::CollectWritesUncached(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
        const auto before = static_cast<std::size_t>(begin - descriptor.baseAddress);
        const auto after = static_cast<std::size_t>(descriptor.baseAddress + guestBytes - (begin + bytes));
        if ((before != 0 && !GuestMemory::UnchangedSince(descriptor.baseAddress, before, generation)) || (after != 0 && !GuestMemory::UnchangedSince(begin + bytes, after, generation))) {
            refusal = "surface changed";
            layerRefusedGeneration = generation;
            return false;
        }
    }
    if (layer != WholeImage && blockUnits && ((begin - descriptor.baseAddress) % trackedLayerBytes != 0 || bytes % trackedLayerBytes != 0)) {
        refusal = "layer alignment";
        return false;
    }
    // Other images over the range hold content the fill supersedes: stamped below, they re-upload
    // at their next use (behind this image's write-back), and never from a matching `original`,
    // since the fill leaves the bytes a CPU-path upload copied as they are.
    bool aliasedKeys = false;
    {
        auto& live = Live();
        std::lock_guard lock(live.mutex);
        for (auto* texture : live.textures) {
            if (texture == this || texture->released || !texture->overlaps(begin, bytes)) continue;
            texture->forgetSavedOver(begin, bytes);
            if (texture->descriptor.dccAddress != 0) aliasedKeys = true;
        }
    }
    // Debug aid (APS5_TRACE_FILL_COVER=1): the first clears of a surface with DCC keys (its own or
    // another image's over the same memory), with the pattern: a title that fills the keys to a
    // clear code right after makes the clear moot for that image (its next lookup re-uploads
    // under the code) unless the pattern is that code's.
    static std::atomic<int> traced{0};
    if (trace && (descriptor.dccAddress != 0 || aliasedKeys) && traced.fetch_add(1) < 16) std::fprintf(stderr, "[fill-cover] clear of surface 0x%llx+0x%llx (format %u, keys 0x%llx%s): pattern %08x %08x %08x %08x\n", static_cast<unsigned long long>(descriptor.baseAddress), static_cast<unsigned long long>(guestBytes), descriptor.format, static_cast<unsigned long long>(descriptor.dccAddress), aliasedKeys ? ", another image over the memory has keys" : "", pattern[0], pattern[1], pattern[2], pattern[3]);
    // A neighbour's results shadowed in the range's edge units reach the import before the stamp
    // below makes those units stale (nothing for a 64 KiB-multiple surface).
    PublishShadow(begin, bytes, PublishScope::PartialUnits, PublishReason::FillClear);
    if (fillBetweenTexels) {
        for (const auto& [from, to] : bytesBetweenTexels(layer)) fillBetweenTexels(from, static_cast<std::size_t>(to - from));
    }
    GuestMemory::MarkWritten(begin, bytes);
    const auto commands = recorder->Commands(PassBreak::Fill);
    const auto timing = recorder->BeginGpuTiming(Recorder::CommandClass::FillClear);
    Recorder::CountBarriers(Recorder::CommandClass::FillClear, 2);
    if (auto self = weak_from_this().lock()) keepStorageTexture(*recorder, std::move(self));
    if (Recorder::BarrierValidate()) {
        const std::pair<VkImage, bool> cleared{image, true};
        recorder->NoteAccess(Recorder::CommandClass::FillClear, Recorder::Access{{}, {}, std::span(&cleared, 1), VK_PIPELINE_STAGE_TRANSFER_BIT});
    }
    VkImageMemoryBarrier toClear{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toClear.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    toClear.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    // A whole image is discarded into the clear; one layer keeps the others' content.
    toClear.oldLayout = layer == WholeImage ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_GENERAL;
    toClear.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toClear.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toClear.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toClear.image = image;
    toClear.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, descriptor.mipCount, layer == WholeImage ? 0u : layer, layer == WholeImage ? geometry.imageLayers : 1u};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toClear);
    clearImage(commands, clearValue, toClear.subresourceRange);
    VkImageMemoryBarrier toGeneral = toClear;
    toGeneral.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toGeneral.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    toGeneral.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &toGeneral);
    recorder->EndGpuTiming(timing, bytes);
    traceRefusal.cleared = true;
    // The image holds the fill and guest memory what it held: the texels reach it at the
    // write-back, which keeps the 64 KiB blocks the CPU writes from now on (a CPU write before the
    // fill is overwritten by it in program order; the stamps above are below this generation), and
    // the keys were read uncompressed. The collect is uncached (see writeBack's keep decision): a
    // memo hit of this submission's epoch would not consume pages the game dirtied since that
    // walk, the write-back's own walk would stamp them above this generation and keep their
    // blocks, and the fill's pattern would be lost in them.
    const bool watched = GuestMemory::Watched(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    const bool ofUnits = layer != WholeImage && trackedLayers > 1;
    const auto first = !ofUnits ? 0u : blockUnits ? static_cast<std::uint32_t>((begin - descriptor.baseAddress) / trackedLayerBytes) : layer;
    const auto count = !ofUnits ? trackedLayers : blockUnits ? static_cast<std::uint32_t>(bytes / trackedLayerBytes) : 1u;
    if (watched) forgetOriginal(first, count);
    uploadedKeys = DccKeys::Uncompressed;
    if (ofUnits) {
        // The cleared layer's units alone: their stamps above lie below this generation, the other
        // units keep theirs (their pages are consumed by their own collects).
        if (!watched) {
            std::vector<bool> filled(trackedLayers, false);
            std::fill_n(filled.begin() + first, count, true);
            captureGuestBytes(&filled);
        }
        const auto now = GuestMemory::CollectWritesUncached(begin, bytes);
        for (auto unit = first; unit < first + count; ++unit) layerGeneration[unit] = now;
        refreshGeneration();
        forgetBorrowed(first, count);
        markLayersPending(first, count);
        noteWholeWrite(first, count);
        return true;
    }
    if (!watched) captureGuestBytes(nullptr);
    const auto now = GuestMemory::CollectWritesUncached(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) layerGeneration[layer] = collectedLayerGeneration(layer, now, true);
    refreshGeneration();
    forgetBorrowed(0, trackedLayers);
    MarkDirty();
    noteWholeWrite(0, trackedLayers);
    return true;
}

bool StorageTexture::ClearMip(const std::array<std::byte, 16>& texel, std::uint32_t level, bool verifiedCodeClear, const char*& refusal) {
    if (level >= descriptor.mipCount || descriptor.mipCount <= 1) { refusal = "level"; return false; }
    if (geometry.thick || geometry.imageDepth != 1 || geometry.layers != 1) { refusal = "geometry"; return false; }
    const auto& mip = geometry.mips[level];
    if (mip.tail) { refusal = "tail"; return false; }
    const auto begin = descriptor.baseAddress + geometry.GuestOffset(0, mip);
    const auto bytes = static_cast<std::size_t>(mip.tiledSize);
    if (bytes == 0 || begin + bytes > descriptor.baseAddress + guestBytes) { refusal = "range"; return false; }
    const auto elementBytes = BytesPerElement(descriptor.format);
    std::array<std::byte, 16> repeated{};
    for (std::size_t offset = 0; offset + elementBytes <= repeated.size(); offset += elementBytes) std::memcpy(repeated.data() + offset, texel.data(), elementBytes);
    std::array<std::uint32_t, 4> pattern{};
    std::memcpy(pattern.data(), repeated.data(), repeated.size());
    VkClearColorValue clearValue{};
    if (!FillClearColor(storageFormat, elementBytes, pattern, clearValue) && !(ClearKeepsDenormals(context, storageFormat) && FillClearColor(storageFormat, elementBytes, pattern, clearValue, true))) {
        refusal = "pattern";
        return false;
    }
    if (descriptor.dccAddress != 0 && !verifiedCodeClear) {
        if (Recorder::SnapshotWriteOverlaps(descriptor.dccAddress, static_cast<std::size_t>(guestBytes / 256)) || TextureClearKeys(descriptor, guestBytes) != DccKeys::Uncompressed) {
            refusal = "keys";
            return false;
        }
    }
    auto* recorder = Recorder::Active();
    if (recorder == nullptr) {
        refusal = "no recorder";
        return false;
    }
    bool aliasedKeys = false;
    {
        auto& live = Live();
        std::lock_guard lock(live.mutex);
        for (auto* texture : live.textures) {
            if (texture == this || texture->released || !texture->overlaps(begin, bytes)) continue;
            texture->forgetSavedOver(begin, bytes);
            if (texture->descriptor.dccAddress != 0) aliasedKeys = true;
        }
    }
    static const bool trace = std::getenv("APS5_TRACE_FILL_COVER") != nullptr;
    static std::atomic<int> traced{0};
    if (trace && (descriptor.dccAddress != 0 || aliasedKeys) && traced.fetch_add(1) < 16) std::fprintf(stderr, "[fill-cover] clear of mip %u of 0x%llx+0x%llx (format %u, keys 0x%llx%s): pattern %08x %08x %08x %08x\n", level, static_cast<unsigned long long>(descriptor.baseAddress), static_cast<unsigned long long>(guestBytes), descriptor.format, static_cast<unsigned long long>(descriptor.dccAddress), aliasedKeys ? " aliased" : "", pattern[0], pattern[1], pattern[2], pattern[3]);
    PublishShadow(begin, bytes, PublishScope::PartialUnits, PublishReason::FillClear);
    GuestMemory::MarkWritten(begin, bytes);
    const auto commands = recorder->Commands(PassBreak::Fill);
    const auto timing = recorder->BeginGpuTiming(Recorder::CommandClass::FillClear);
    Recorder::CountBarriers(Recorder::CommandClass::FillClear, 2);
    if (auto self = weak_from_this().lock()) keepStorageTexture(*recorder, std::move(self));
    if (Recorder::BarrierValidate()) {
        const std::pair<VkImage, bool> cleared{image, true};
        recorder->NoteAccess(Recorder::CommandClass::FillClear, Recorder::Access{{}, {}, std::span(&cleared, 1), VK_PIPELINE_STAGE_TRANSFER_BIT});
    }
    VkImageSubresourceRange subresource{VK_IMAGE_ASPECT_COLOR_BIT, level, 1u, 0u, 1u};
    VkImageMemoryBarrier toClear{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toClear.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    toClear.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toClear.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    toClear.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toClear.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toClear.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toClear.image = image;
    toClear.subresourceRange = subresource;
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toClear);
    clearImage(commands, clearValue, subresource);
    VkImageMemoryBarrier toGeneral = toClear;
    toGeneral.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toGeneral.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    toGeneral.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &toGeneral);
    recorder->EndGpuTiming(timing, bytes);
    const bool watched = GuestMemory::Watched(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    const auto first = blockUnits ? static_cast<std::uint32_t>((begin - descriptor.baseAddress) / trackedLayerBytes) : 0u;
    const auto count = blockUnits ? static_cast<std::uint32_t>((bytes + trackedLayerBytes - 1) / trackedLayerBytes) : trackedLayers;
    if (watched) forgetOriginal(first, count);
    if (blockUnits) {
        if (!watched) {
            std::vector<bool> filled(trackedLayers, false);
            std::fill_n(filled.begin() + first, count, true);
            captureGuestBytes(&filled);
        }
        const auto now = GuestMemory::CollectWritesUncached(begin, bytes);
        for (auto unit = first; unit < first + count; ++unit) layerGeneration[unit] = now;
        refreshGeneration();
        forgetBorrowed(first, count);
        markLayersPending(first, count);
    } else {
        if (!watched) captureGuestBytes(nullptr);
        const auto now = GuestMemory::CollectWritesUncached(begin, bytes);
        for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) layerGeneration[layer] = collectedLayerGeneration(layer, now, true);
        refreshGeneration();
        forgetBorrowed(0, trackedLayers);
        markLayersPending(0, trackedLayers);
    }
    holdsClearFill = true;
    return true;
}

void StorageTexture::WriteBack() {
    storeTrappedOverlaps("explicit");
    struct Exempt {
        const StorageTexture* previous;
        ~Exempt() { Refreshing::Set(previous); }
    } exempt{Refreshing::Get()};
    Refreshing::Set(this);
    const auto previous = std::exchange(flushReason, "explicit");
    writeBack(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    flushReason = previous;
}

std::shared_ptr<StorageTexture> StorageTexture::FindLive(std::uint64_t address, std::uint64_t bytes) {
    auto& live = Live();
    std::lock_guard lock(live.mutex);
    for (auto it = live.textures.rbegin(); it != live.textures.rend(); ++it) {
        auto* texture = *it;
        if (texture->released || !texture->Cached() || texture->descriptor.baseAddress != address || texture->guestBytes != bytes) continue;
        return texture->weak_from_this().lock();
    }
    return nullptr;
}

std::pair<VkDeviceSize, VkDeviceSize> StorageTexture::CachedMemoryOnHeap(VkDevice device, std::uint32_t heap) {
    auto& live = Live();
    std::lock_guard lock(live.mutex);
    std::pair<VkDeviceSize, VkDeviceSize> total{};
    for (const auto* texture : live.textures) {
        if (texture->context.device != device || !texture->Cached()) continue;
        for (const auto& [key, copy] : texture->sampleZeroColors) {
            if (allocationHeap(texture->context, copy->Memory()) != heap) continue;
            total.first += copy->Memory().Size();
            total.second += copy->Memory().Size();
        }
        if (texture->MemoryHeap() != heap) continue;
        total.first += texture->AllocationBytes();
        total.second += texture->BudgetBytes();
    }
    return total;
}

void StorageTexture::stampStored(std::uint64_t from, std::uint64_t to) {
    const auto stamp = GuestMemory::MarkWritten(from, static_cast<std::size_t>(to - from));
    if (to <= descriptor.baseAddress || from >= descriptor.baseAddress + guestBytes) return;
    if (layerStoredStamp.size() != trackedLayers) layerStoredStamp.assign(trackedLayers, 0);
    if (trackedLayers == 1 || trackedLayerBytes == 0) {
        layerStoredStamp[0] = stamp;
        return;
    }
    const auto first = (std::max(from, descriptor.baseAddress) - descriptor.baseAddress) / trackedLayerBytes;
    const auto last = (std::min(to, descriptor.baseAddress + guestBytes) - 1 - descriptor.baseAddress) / trackedLayerBytes;
    for (auto layer = first; layer <= last && layer < trackedLayers; ++layer) layerStoredStamp[layer] = stamp;
}

std::vector<std::pair<std::shared_ptr<StorageTexture>, std::vector<bool>>> StorageTexture::DepthPlaneWriters(const StorageTexture& mirror, const std::vector<bool>& units) {
    std::vector<std::pair<std::shared_ptr<StorageTexture>, std::vector<bool>>> writers;
    if (!mirror.blockUnits || units.size() != mirror.trackedLayers) return writers;
    std::vector<std::shared_ptr<StorageTexture>> candidates;
    {
        auto& live = Live();
        std::lock_guard lock(live.mutex);
        for (auto* texture : live.textures) {
            if (texture == &mirror || texture->released || !texture->blockUnits || texture->trackedLayers != mirror.trackedLayers || texture->descriptor.baseAddress != mirror.descriptor.baseAddress || !texture->SameSurfaceShape(mirror)) continue;
            if (auto alive = texture->weak_from_this().lock()) candidates.push_back(std::move(alive));
        }
    }
    const auto address = mirror.descriptor.baseAddress;
    const auto bytes = static_cast<std::size_t>(mirror.guestBytes);
    std::vector<std::uint64_t> newest(units.size(), 0);
    std::vector<std::size_t> owner(units.size(), candidates.size());
    std::vector<std::uint8_t> sinceStored(units.size()), sinceResults(units.size());
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        const auto& stored = candidates[index]->layerStoredStamp;
        const auto& results = candidates[index]->layerResultsSince;
        const bool storedKnown = stored.size() == units.size() && GuestMemory::ChangedBlocks(address, bytes, stored, sinceStored);
        const bool resultsKnown = results.size() == units.size() && GuestMemory::ChangedBlocks(address, bytes, results, sinceResults);
        for (std::size_t unit = 0; unit < units.size(); ++unit) {
            if (!units[unit]) continue;
            const auto lastStore = storedKnown && sinceStored[unit] == GuestMemory::BlockUnchanged ? stored[unit] : 0;
            const auto lastResults = resultsKnown && sinceResults[unit] == GuestMemory::BlockUnchanged ? results[unit] : 0;
            const auto since = std::max(lastStore, lastResults);
            if (since == 0 || since <= newest[unit]) continue;
            newest[unit] = since;
            owner[unit] = index;
        }
    }
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        std::vector<bool> mine(units.size(), false);
        bool any = false;
        for (std::size_t unit = 0; unit < units.size(); ++unit) {
            if (owner[unit] != index) continue;
            mine[unit] = true;
            any = true;
        }
        if (any) writers.emplace_back(candidates[index], std::move(mine));
    }
    return writers;
}

std::uint64_t StorageTexture::LiveBudgetBytes() {
    return Live().budgetBytes.load(std::memory_order_relaxed);
}

std::uint64_t StorageTexture::LiveBudgetBytes(VkDevice device, std::uint32_t heap) {
    auto& live = Live();
    std::lock_guard lock(live.mutex);
    const auto entry = live.heapBytes.find(device);
    return entry == live.heapBytes.end() || heap >= VK_MAX_MEMORY_HEAPS ? 0 : entry->second[heap];
}

std::optional<std::uint32_t> StorageTexture::MemoryHeap() const {
    return allocationHeap(context, imageAllocation);
}

std::uint64_t StorageTexture::HeldBytesOn(std::uint32_t heap) const {
    auto bytes = MemoryHeap() == heap ? BudgetBytes() : 0u;
    std::lock_guard lock(Live().mutex);
    for (const auto& [key, copy] : sampleZeroColors) {
        if (allocationHeap(context, copy->Memory()) == heap) bytes += copy->Memory().Size();
    }
    return bytes;
}

std::pair<std::size_t, std::uint64_t> StorageTexture::LiveUncached(VkDevice device) {
    auto& live = Live();
    std::lock_guard lock(live.mutex);
    std::pair<std::size_t, std::uint64_t> sum{};
    for (const auto* texture : live.textures) {
        if (texture->Device() != device || texture->Cached()) continue;
        ++sum.first;
        sum.second += texture->AllocationBytes();
    }
    return sum;
}

bool StorageTexture::SameSurfaceShape(const StorageTexture& other) const {
    const auto& mine = descriptor;
    const auto& theirs = other.descriptor;
    return guestBytes == other.guestBytes && mine.width == theirs.width && mine.height == theirs.height && SameSurfaceLayout(mine, theirs) && mine.depthOrLastArray == theirs.depthOrLastArray && mine.baseArray == theirs.baseArray && mine.mipCount == theirs.mipCount && mine.tileMode == theirs.tileMode && mine.pipeBankXor == theirs.pipeBankXor && mine.dimension == theirs.dimension && mine.format == theirs.format && storageFormat == other.storageFormat && geometry.imageLayers == other.geometry.imageLayers && geometry.imageDepth == other.geometry.imageDepth;
}

bool StorageTexture::ImageCoversGuestBytes() const {
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> whole{{{0, guestBytes}}};
    return uncoveredBytes(whole).empty();
}

const char* StorageTexture::CopyRefusal(const Context& context, const StorageTexture* destination, const StorageTexture& source, std::uint64_t address) {
    if (destination != nullptr && (destination == &source || !destination->SameSurfaceShape(source))) return "shape";
    if (source.descriptor.dccAddress != 0 || (destination != nullptr && destination->descriptor.dccAddress != 0)) return "keys";
    if (source.released || !source.Cached() || (destination != nullptr && (destination->released || !destination->Cached()))) return "released";
    if (HostImportFor(context, address, static_cast<std::size_t>(source.guestBytes)) == nullptr) return "not imported";
    if (Recorder::Active() == nullptr) return "no recorder";
    return nullptr;
}

bool StorageTexture::CopyFrom(StorageTexture& source, const char*& refusal) {
    refusal = CopyRefusal(context, this, source, descriptor.baseAddress);
    if (refusal != nullptr) return false;
    auto* recorder = Recorder::Active();
    // The source image must hold the surface: a stale one uploads first (and other images'
    // results pending over its memory land first, as the transfer's flush would have them).
    source.Refresh();
    // Results pending over the destination range from before the copy are dead inside it and land
    // first around it; other images over the range hold content the copy supersedes (they
    // re-upload at their next use, behind this image's write-back).
    static_cast<void>(DiscardPendingInside(descriptor.baseAddress, static_cast<std::size_t>(guestBytes)));
    FlushPending(descriptor.baseAddress, static_cast<std::size_t>(guestBytes), this, "buffer copy destination", PublishScope::PartialUnits);
    {
        auto& live = Live();
        std::lock_guard lock(live.mutex);
        for (auto* texture : live.textures) {
            if (texture != this && !texture->released && texture->overlaps(descriptor.baseAddress, static_cast<std::size_t>(guestBytes))) texture->forgetSavedOver(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
        }
    }
    GuestMemory::MarkWritten(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    const auto commands = recorder->Commands(PassBreak::Copy);
    const auto timing = recorder->BeginGpuTiming(Recorder::CommandClass::Copy);
    Recorder::CountBarriers(Recorder::CommandClass::Copy, 2);
    if (auto self = weak_from_this().lock()) keepStorageTexture(*recorder, std::move(self));
    if (auto other = source.weak_from_this().lock()) keepStorageTexture(*recorder, std::move(other));
    if (Recorder::BarrierValidate()) {
        const std::array<std::pair<VkImage, bool>, 2> images{{{source.image, false}, {image, true}}};
        recorder->NoteAccess(Recorder::CommandClass::Copy, Recorder::Access{{}, {}, images, VK_PIPELINE_STAGE_TRANSFER_BIT});
    }
    VkImageMemoryBarrier barriers[2]{};
    for (auto& barrier : barriers) {
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, descriptor.mipCount, 0, VK_REMAINING_ARRAY_LAYERS};
    }
    barriers[0].srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barriers[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barriers[0].image = source.image;
    barriers[1].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barriers[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barriers[1].image = image;
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 2, barriers);
    std::vector<VkImageCopy> regions;
    for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
        for (std::uint32_t level = 0; level < descriptor.mipCount; ++level) {
            if (!geometry.HasLayer(level, layer)) continue;
            VkImageCopy region{};
            region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, geometry.CopyLayer(layer), 1};
            region.srcOffset = {0, 0, geometry.CopyDepth(layer)};
            region.dstSubresource = region.srcSubresource;
            region.dstOffset = region.srcOffset;
            region.extent = {std::max(descriptor.width >> level, 1u), std::max(descriptor.height >> level, 1u), 1u};
            regions.push_back(region);
        }
    }
    context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage")(commands, source.image, VK_IMAGE_LAYOUT_GENERAL, image, VK_IMAGE_LAYOUT_GENERAL, static_cast<std::uint32_t>(regions.size()), regions.data());
    VkImageMemoryBarrier copied = barriers[1];
    copied.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    copied.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &copied);
    recorder->EndGpuTiming(timing, guestBytes);
    MarkWholeWritten();
    return true;
}

void StorageTexture::MarkWholeWritten(std::optional<std::uint64_t> streamPosition) {
    // As after a clear: the image holds the surface, guest memory follows at the write-back (which
    // keeps the 64 KiB blocks the CPU writes from now on; the collect is uncached for the reason
    // given in FillClear).
    if (GuestMemory::Watched(descriptor.baseAddress, static_cast<std::size_t>(guestBytes))) {
        layerOriginal.assign(trackedLayers, false);
        cancelStoredSaves();
        releaseUnheldOriginal();
    } else {
        captureGuestBytes(nullptr);
    }
    uploadedKeys = DccKeys::Uncompressed;
    const auto now = GuestMemory::CollectWritesUncached(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) layerGeneration[layer] = collectedLayerGeneration(layer, now, true);
    refreshGeneration();
    forgetBorrowed(0, trackedLayers);
    MarkDirty(streamPosition);
    noteWholeWrite(0, trackedLayers);
}

void StorageTexture::noteWholeWrite(std::uint32_t first, std::uint32_t count) {
    for (auto layer = first; layer < first + count; ++layer) {
        layerCovers[layer] = layerRecorded[layer];
        layerBeneath[layer] = false;
    }
}

void StorageTexture::MarkUnitsWritten(const std::vector<bool>& units, std::optional<std::uint64_t> streamPosition) {
    if (!blockUnits || descriptor.dccAddress != 0 || units.size() != trackedLayers || std::all_of(units.begin(), units.end(), [](bool unit) { return unit; })) {
        MarkWholeWritten(streamPosition);
        return;
    }
    const auto runs = unitRuns(units);
    if (runs.empty()) return;
    if (GuestMemory::Watched(descriptor.baseAddress, static_cast<std::size_t>(guestBytes))) {
        for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) {
            if (!units[unit]) continue;
            layerOriginal[unit] = false;
            cancelStoredSave(unit);
        }
        releaseUnheldOriginal();
    } else {
        captureGuestBytes(&units);
    }
    uploadedKeys = DccKeys::Uncompressed;
    for (const auto& [begin, end] : runs) {
        const auto first = static_cast<std::uint32_t>(begin / trackedLayerBytes);
        const auto count = static_cast<std::uint32_t>((end - begin + trackedLayerBytes - 1) / trackedLayerBytes);
        const auto collected = GuestMemory::CollectWritesUncached(descriptor.baseAddress + begin, static_cast<std::size_t>(end - begin));
        for (auto unit = first; unit < first + count; ++unit) layerGeneration[unit] = collected;
    }
    refreshGeneration();
    bool countForFlip = true;
    for (const auto& [begin, end] : runs) {
        const auto first = static_cast<std::uint32_t>(begin / trackedLayerBytes);
        const auto count = static_cast<std::uint32_t>((end - begin + trackedLayerBytes - 1) / trackedLayerBytes);
        forgetBorrowed(first, count);
        markLayersPending(first, count, countForFlip, streamPosition);
        noteWholeWrite(first, count);
        countForFlip = false;
    }
}

// See AdjacentGenerationEnabled above.
std::vector<StorageTexture::Adjacent> StorageTexture::adjacentPendingUnchanged(std::uint64_t firstBlock, std::uint64_t lastBlock, std::span<const PendingRange> under) const {
    std::vector<Adjacent> adjacent;
    if (!AdjacentGenerationEnabled() || guestBytes == 0) return adjacent;
    constexpr std::uint64_t block = 65536;
    {
        auto& pending = Pending();
        std::lock_guard lock(pending.mutex);
        const auto consider = [&](StorageTexture* texture) {
            if (texture == this || texture->guestBytes == 0 || texture->overlaps(descriptor.baseAddress, static_cast<std::size_t>(guestBytes))) return;
            const auto begin = texture->descriptor.baseAddress;
            const auto neighbourFirst = begin / block;
            const auto neighbourLast = (begin + texture->guestBytes - 1) / block;
            if (neighbourFirst > lastBlock || neighbourLast < firstBlock) return;
            // Surfaces that do not overlap share at most one block: the neighbour's tracked layer
            // holding it is what the stamps touch.
            const auto shared = std::max(neighbourFirst, firstBlock);
            const auto layer = static_cast<std::uint32_t>((std::max(shared * block, begin) - begin) / texture->trackedLayerBytes);
            if (auto alive = texture->weak_from_this().lock()) adjacent.push_back({std::move(alive), layer, texture->layerGeneration[layer]});
        };
        for (auto* texture : pending.textures) consider(texture);
        for (auto* texture : pending.flushing) consider(texture);
    }
    for (const auto& [texture, layer, bytes, held, partly] : under) {
        if (texture->layerPending[layer] && (adjacent.empty() || adjacent.back().texture != texture || adjacent.back().layer != layer)) adjacent.push_back({texture, layer, texture->layerGeneration[layer]});
    }
    // Only a layer whose memory has not changed since its generation can be advanced: the collect
    // stamps the CPU's writes so far, and a later one lands at a newer generation either way.
    std::erase_if(adjacent, [](const Adjacent& entry) {
        const auto& texture = entry.texture;
        const auto begin = texture->layerBegin(entry.layer);
        const auto bytes = static_cast<std::size_t>(texture->layerBytes(entry.layer));
        GuestMemory::CollectWritesUncached(begin, bytes);
        return !GuestMemory::UnchangedSince(begin, bytes, entry.generation);
    });
    return adjacent;
}

void StorageTexture::advanceAdjacent(const std::vector<Adjacent>& adjacent, std::uint64_t now, std::uint64_t firstBlock, std::uint64_t lastBlock) {
    static const bool trace = std::getenv("APS5_TRACE_FLUSH") != nullptr;
    constexpr std::uint64_t block = 65536;
    for (const auto& [texture, layer, seen] : adjacent) {
        // A layer stored or refreshed meanwhile set its own generation (an old one on purpose when
        // it kept blocks for the CPU): only the value seen at the check is advanced.
        if (texture->layerGeneration[layer] != seen || now <= seen) continue;
        // A CPU write to the neighbour landing since the check may have been stamped by another
        // thread's walk of its range at a value in (seen, now]; the advance would hide it. Its blocks
        // outside this write-back's span carry no stamp of ours, so they are re-checked against the
        // seen generation (a stamp scan, no walk). A write inside the shared block itself in that
        // window is indistinguishable from this write-back's stamp, as it is for the block rule.
        const auto begin = texture->layerBegin(layer);
        const auto end = begin + texture->layerBytes(layer);
        const auto beforeEnd = std::min(end, firstBlock * block);
        const auto afterBegin = std::max(begin, (lastBlock + 1) * block);
        if (begin < beforeEnd && !GuestMemory::UnchangedSince(begin, static_cast<std::size_t>(beforeEnd - begin), seen)) continue;
        if (afterBegin < end && !GuestMemory::UnchangedSince(afterBegin, static_cast<std::size_t>(end - afterBegin), seen)) continue;
        if (trace) std::fprintf(stderr, "[flush] adjacent pending image 0x%llx+0x%llx layer %u advanced past a write-back's stamps (generation %llu -> %llu)\n", static_cast<unsigned long long>(texture->descriptor.baseAddress), static_cast<unsigned long long>(texture->guestBytes), layer, static_cast<unsigned long long>(seen), static_cast<unsigned long long>(now));
        texture->layerGeneration[layer] = texture->advanceUnchanged(layer, now);
        texture->refreshGeneration();
    }
}

void StorageTexture::blockGenerations(std::vector<std::uint64_t>& generations) const {
    constexpr std::uint64_t block = 65536;
    const auto spanBegin = descriptor.baseAddress & ~(block - 1);
    generations.assign(static_cast<std::size_t>((descriptor.baseAddress + guestBytes - spanBegin + block - 1) / block), 0);
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        const auto end = layerBegin(layer) + layerBytes(layer);
        for (auto at = layerBegin(layer) & ~(block - 1); at < end; at += block) generations[static_cast<std::size_t>((at - spanBegin) / block)] = layerGeneration[layer];
    }
}

bool StorageTexture::changedByPartialStoreOnly(std::uint32_t layer) const {
    if (!layerPending[layer] || !blocksResolved.Any()) return false;
    constexpr std::uint64_t block = 65536;
    const auto begin = layerBegin(layer);
    const auto end = begin + layerBytes(layer);
    for (auto at = begin / block * block; at < end; at += block) {
        const auto from = std::max(at, begin);
        if (!GuestMemory::UnchangedSince(from, static_cast<std::size_t>(std::min(at + block, end) - from), unitBlockGeneration(layer, at))) return false;
    }
    return true;
}

std::uint64_t StorageTexture::unitBlockGeneration(std::uint32_t unit, std::uint64_t at) const {
    const auto unitGeneration = layerGeneration[unit];
    if (unitGeneration == 0 || !layerPending[unit] || completionKept.empty()) return unitGeneration;
    return std::max(unitGeneration, completionKept[static_cast<std::size_t>(at / 65536 - descriptor.baseAddress / 65536)]);
}

namespace {

std::atomic<bool>& ClearHandOverOn() {
    static std::atomic<bool> on{std::getenv("APS5_NO_CLEAR_HAND_OVER") == nullptr};
    return on;
}

}

void StorageTexture::SetClearHandOver(bool enabled) {
    ClearHandOverOn().store(enabled, std::memory_order_relaxed);
}

std::uint64_t StorageTexture::ClearHandOvers() {
    return clearHandOvers.load(std::memory_order_relaxed);
}

std::uint64_t StorageTexture::HandedOverSuperseded() {
    return handedOverSuperseded.load(std::memory_order_relaxed);
}

std::optional<DccKeys> StorageTexture::clearHandOver() {
    if (!ClearHandOverOn().load(std::memory_order_relaxed) || !blockUnits || descriptor.dccAddress == 0 || anyLayerPending()) return std::nullopt;
    if (!GuestMemory::Watched(descriptor.baseAddress, static_cast<std::size_t>(guestBytes))) return std::nullopt;
    const auto others = overlappingPending(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    if (others.empty()) return std::nullopt;
    const auto begin = descriptor.baseAddress;
    const auto end = descriptor.baseAddress + guestBytes;
    const auto keyBytes = DccKeyBytes(guestBytes);
    for (const auto& other : others) {
        if (!other->blockUnits || other->storesWhole()) return std::nullopt;
        if (other->descriptor.dccAddress != 0 && other->descriptor.dccAddress < descriptor.dccAddress + keyBytes && descriptor.dccAddress < other->descriptor.dccAddress + DccKeyBytes(other->guestBytes)) return std::nullopt;
        for (std::uint32_t unit = 0; unit < other->trackedLayers; ++unit) {
            if (!other->layerPending[unit]) continue;
            const auto from = other->layerBegin(unit);
            const auto to = from + other->layerBytes(unit);
            if (to <= begin || from >= end) continue;
            if (from < begin || to > end || other->layerBytes(unit) != trackedLayerBytes) return std::nullopt;
        }
    }
    const auto keys = ProvedKeys();
    VkClearColorValue clear{};
    if (!IsDccClear(keys) || !ClearColorFor(storageFormat, descriptor.format, descriptor.dccAlphaOnMsb, keys, clear)) return std::nullopt;
    if (handedUnits.size() != trackedLayers) handedUnits.assign(trackedLayers, false);
    for (const auto& other : others) {
        for (std::uint32_t unit = 0; unit < other->trackedLayers; ++unit) {
            const auto from = other->layerBegin(unit);
            if (other->layerPending[unit] && from >= begin && from < end) handedUnits[static_cast<std::size_t>((from - begin) / trackedLayerBytes)] = true;
        }
        const auto same = std::find_if(handedOver.begin(), handedOver.end(), [&](const auto& entry) { return entry.first.lock() == other; });
        if (same != handedOver.end()) same->second = other->writes;
        else handedOver.emplace_back(other, other->writes);
    }
    clearHandOvers.fetch_add(1, std::memory_order_relaxed);
    return keys;
}

bool StorageTexture::AnyLayerPending() const {
    return anyLayerPending();
}

void StorageTexture::supersedeHandedOver(std::uint32_t first, std::uint32_t count) {
    const auto begin = layerBegin(first);
    const auto end = first + count >= trackedLayers ? descriptor.baseAddress + guestBytes : layerBegin(first + count);
    for (auto entry = handedOver.begin(); entry != handedOver.end();) {
        const auto source = entry->first.lock();
        if (source == nullptr || source->writes != entry->second) {
            entry = handedOver.erase(entry);
            continue;
        }
        std::vector<std::pair<std::uint64_t, std::uint64_t>> superseded;
        for (std::uint32_t unit = 0; unit < source->trackedLayers; ++unit) {
            const auto from = source->layerBegin(unit);
            if (!source->layerPending[unit] || from < begin || from + source->layerBytes(unit) > end) continue;
            source->layerPending[unit] = false;
            handedOverSuperseded.fetch_add(1, std::memory_order_relaxed);
            superseded.emplace_back(from, from + source->layerBytes(unit));
        }
        if (!superseded.empty()) {
            takeReadTraps(*source, superseded);
            source->reconcilePending();
        }
        ++entry;
    }
    if (first == 0 && count >= trackedLayers) handedOver.clear();
    if (std::any_of(handedUnits.begin() + first, handedUnits.begin() + std::min<std::size_t>(first + count, handedUnits.size()), [](bool handed) { return handed; })) {
        const auto current = GuestMemory::CollectWrites(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
        std::vector<std::uint64_t> generations;
        blockGenerations(generations);
        std::vector<std::uint8_t> stamped(generations.size(), 0);
        std::vector<std::uint8_t> cpu(generations.size(), 0);
        const bool tracked = GuestMemory::ChangedBlocks(descriptor.baseAddress, static_cast<std::size_t>(guestBytes), generations, stamped, cpu);
        bool moved = false;
        for (std::uint32_t unit = first; unit < first + count && unit < handedUnits.size(); ++unit) {
            if (!handedUnits[unit]) continue;
            handedUnits[unit] = false;
            if (!tracked || unit >= cpu.size() || cpu[unit] != 0) continue;
            layerGeneration[unit] = advanceUnchanged(unit, current);
            moved = true;
        }
        if (moved) refreshGeneration();
    }
    if (std::none_of(handedUnits.begin(), handedUnits.end(), [](bool handed) { return handed; })) handedUnits.clear();
    pruneAdoptedSources();
}

void StorageTexture::pruneAdoptedSources() {
    std::erase_if(adoptedSources, [](const std::shared_ptr<StorageTexture>& source) { return !source->Dirty(); });
}

void StorageTexture::Detach() {
    storeTrappedOverlaps("cache eviction");
    auto& live = Live();
    std::lock_guard lock(live.mutex);
    released = true;
}

StorageTexture::CreationHandOver::~CreationHandOver() {
    if (detached != nullptr) detached->Flush();
}

std::uint64_t StorageTexture::CreationHandOvers() {
    return creationHandOvers.load(std::memory_order_relaxed);
}

StorageTexture::CreationHandOver StorageTexture::PrepareCreation(const Context& context, const GuestTextureResource& descriptor, std::uint64_t guestBytes, std::shared_ptr<StorageTexture> detached, bool& flushed) {
    CreationHandOver handOver;
    const auto storeFirst = [&] {
        const bool dirty = detached != nullptr && detached->Dirty();
        if (detached != nullptr) detached->Flush();
        flushed = FlushPending(descriptor.baseAddress, static_cast<std::size_t>(guestBytes), nullptr, "storage image creation", PublishScope::None) || dirty;
        return CreationHandOver();
    };
    if (const auto* claim = ClaimedOverwrite(); claim != nullptr && claim->baseAddress == descriptor.baseAddress && claim->width == descriptor.width && claim->height == descriptor.height && !DepthSurfaceOverlaps(context.device, descriptor.baseAddress, static_cast<std::size_t>(guestBytes))) {
        static_cast<void>(DiscardPendingCovered(claim->bytes, nullptr));
    }
    flushed = false;
    if (!ClearHandOverOn().load(std::memory_order_relaxed) || descriptor.dccAddress == 0 || IsBlockCompressed(descriptor.format)) return storeFirst();
    const auto geometry = DescribeSurface(descriptor);
    if (geometry.guestBytes != guestBytes || !StorageBlockUnits(descriptor, geometry)) return storeFirst();
    const auto keyBytes = DccKeyBytes(guestBytes);
    CompletePendingCpuWrites(context, descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    CompletePendingCpuWrites(context, descriptor.dccAddress, keyBytes);
    if (!GuestMemory::Watched(descriptor.baseAddress, static_cast<std::size_t>(guestBytes))) return storeFirst();
    auto others = overlappingPending(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    if (others.empty()) return storeFirst();
    const auto begin = descriptor.baseAddress;
    const auto end = descriptor.baseAddress + guestBytes;
    for (const auto& other : others) {
        if (!other->blockUnits || other->storesWhole()) return storeFirst();
        if (other->descriptor.dccAddress != 0 && other->descriptor.dccAddress < descriptor.dccAddress + keyBytes && descriptor.dccAddress < other->descriptor.dccAddress + DccKeyBytes(other->guestBytes)) return storeFirst();
        for (std::uint32_t unit = 0; unit < other->trackedLayers; ++unit) {
            if (!other->layerPending[unit]) continue;
            const auto from = other->layerBegin(unit);
            const auto to = from + other->layerBytes(unit);
            if (to <= begin || from >= end) continue;
            if (from < begin || to > end || other->layerBytes(unit) != 65536) return storeFirst();
        }
    }
    DccKeyProof proof;
    DccKeys keys;
    bool encodable;
    try {
        keys = ProvedClearKeys(descriptor, guestBytes, proof);
        VkClearColorValue clear{};
        encodable = IsDccClear(keys) && ClearColorFor(StorageFormatFor(context, ResolveTextureFormat(descriptor.format)), descriptor.format, descriptor.dccAlphaOnMsb, keys, clear);
    } catch (...) {
        storeFirst();
        throw;
    }
    if (!encodable) return storeFirst();
    handOver.keys = keys;
    handOver.sources = std::move(others);
    handOver.detached = std::move(detached);
    handOver.handed = true;
    return handOver;
}

void StorageTexture::AdoptHandOver(CreationHandOver handOver) {
    if (!handOver.handed) return;
    if (!blockUnits || trackedLayerBytes != 65536 || uploadedKeys != handOver.keys || anyLayerPending()) {
        FlushPending(descriptor.baseAddress, static_cast<std::size_t>(guestBytes), this, "storage image creation", PublishScope::None);
        if (handOver.detached != nullptr) handOver.detached->Flush();
        if (uploadedKeys != handOver.keys) Refresh();
        return;
    }
    const auto begin = descriptor.baseAddress;
    const auto end = descriptor.baseAddress + guestBytes;
    if (handedUnits.size() != trackedLayers) handedUnits.assign(trackedLayers, false);
    for (const auto& source : handOver.sources) {
        for (std::uint32_t unit = 0; unit < source->trackedLayers; ++unit) {
            const auto from = source->layerBegin(unit);
            if (source->layerPending[unit] && from >= begin && from < end) handedUnits[static_cast<std::size_t>((from - begin) / trackedLayerBytes)] = true;
        }
        const auto same = std::find_if(handedOver.begin(), handedOver.end(), [&](const auto& entry) { return entry.first.lock() == source; });
        if (same != handedOver.end()) same->second = source->writes;
        else handedOver.emplace_back(source, source->writes);
    }
    if (handOver.detached != nullptr) {
        auto inherited = std::exchange(handOver.detached->adoptedSources, {});
        adoptedSources.push_back(std::move(handOver.detached));
        for (auto& source : inherited) adoptedSources.push_back(std::move(source));
    }
    creationHandOvers.fetch_add(1, std::memory_order_relaxed);
}

std::shared_ptr<StorageTexture> StorageTexture::pendingAlias(std::uint32_t* layerShift, bool shorter) const {
    static const bool disabled = std::getenv("APS5_NO_ALIAS_BORROW") != nullptr;
    if (layerShift != nullptr) *layerShift = 0;
    // Layer units: one unit is one array layer of the image (see the constructor).
    const bool layerUnits = layerShift != nullptr && !blockUnits && trackedLayers >= 2 && trackedLayers == geometry.imageLayers && trackedLayerBytes == geometry.layerBytes && descriptor.baseArray == 0;
    if (disabled || (!blockUnits && !layerUnits)) return nullptr;
    std::vector<std::shared_ptr<StorageTexture>> candidates;
    {
        auto& pending = Pending();
        std::lock_guard lock(pending.mutex);
        for (auto* texture : pending.textures) {
            if (texture == this || texture->blockUnits != blockUnits) continue;
            const auto base = texture->descriptor.baseAddress;
            if (blockUnits ? base != descriptor.baseAddress || (texture->guestBytes < guestBytes && !shorter) : base < descriptor.baseAddress || texture->guestBytes >= guestBytes || base - descriptor.baseAddress > guestBytes - texture->guestBytes) continue;
            if (auto alive = texture->weak_from_this().lock()) candidates.push_back(std::move(alive));
        }
    }
    for (const auto& candidate : candidates) {
        const auto& mine = descriptor;
        const auto& theirs = candidate->descriptor;
        if (!blockUnits) {
            // Whole array layers of this image: the same texels, layer for layer. Anything else
            // (another format or extent, a base inside a layer, an image reaching past the end)
            // takes the store.
            const auto planar = [](const GuestTextureResource& resource) { return resource.dimension == TextureDimension::k2D || resource.dimension == TextureDimension::k2DArray; };
            const auto offset = theirs.baseAddress - mine.baseAddress;
            const bool sameTexels = planar(mine) && planar(theirs) && mine.format == theirs.format && mine.width == theirs.width && mine.height == theirs.height && mine.mipCount == theirs.mipCount && mine.tileMode == theirs.tileMode && mine.samples == theirs.samples && theirs.baseArray == 0 && SameSurfaceLayout(mine, theirs);
            const bool wholeLayers = candidate->trackedLayers == candidate->geometry.imageLayers && candidate->trackedLayerBytes == trackedLayerBytes && candidate->geometry.layerBytes == geometry.layerBytes && candidate->guestBytes == candidate->trackedLayers * trackedLayerBytes && candidate->geometry.imageDepth == 1 && offset % trackedLayerBytes == 0 && offset / trackedLayerBytes + candidate->trackedLayers <= trackedLayers;
            if (!sameTexels || !wholeLayers || candidate->blocksResolved.Any() || !candidate->Cached() || candidate->uploadedKeys != DccKeys::Uncompressed) continue;
            *layerShift = static_cast<std::uint32_t>(offset / trackedLayerBytes);
            return candidate;
        }
        // The same texels under another format of the same size: the device copy moves them bit
        // for bit, as the guest bytes would.
        const auto oneSlice = [](const GuestTextureResource& resource) { return resource.dimension == TextureDimension::k2D || (resource.dimension == TextureDimension::k2DArray && resource.depthOrLastArray == 0); };
        const auto layered = [](const GuestTextureResource& resource) { return resource.dimension == TextureDimension::k2DArray || resource.dimension == TextureDimension::kCube; };
        const bool layerViews = layered(mine) && layered(theirs) && mine.pipeBankXor == theirs.pipeBankXor;
        const bool sameDimension = mine.dimension == theirs.dimension || (oneSlice(mine) && oneSlice(theirs)) || layerViews;
        const bool sameShape = mine.width == theirs.width && mine.height == theirs.height && mine.depthOrLastArray == theirs.depthOrLastArray && (layerViews || mine.baseArray == theirs.baseArray) && mine.mipCount == theirs.mipCount && mine.tileMode == theirs.tileMode && mine.pipeBankXor == theirs.pipeBankXor && SameSurfaceLayout(mine, theirs) && sameDimension && BytesPerElement(mine.format) == BytesPerElement(theirs.format) && geometry.imageLayers == candidate->geometry.imageLayers && geometry.imageDepth == candidate->geometry.imageDepth && trackedLayers == candidate->trackedLayers;
        if (candidate->guestBytes == guestBytes) {
            if (sameShape && candidate->Cached() && candidate->uploadedKeys == DccKeys::Uncompressed) return candidate;
            continue;
        }
        const auto flat = [](const SurfaceGeometry& surface) { return surface.mips.size() == 1 && surface.layers == 1 && surface.imageLayers == 1 && surface.imageDepth == 1 && !surface.thick && !surface.levelMajor && !surface.mips[0].tail && surface.mips[0].tiledOffset == 0; };
        const auto& ownMip = geometry.mips.empty() ? TileMipLayout{} : geometry.mips[0];
        const auto& theirMip = candidate->geometry.mips.empty() ? TileMipLayout{} : candidate->geometry.mips[0];
        const bool tallerPrefix = flat(geometry) && flat(candidate->geometry) && oneSlice(mine) && oneSlice(theirs) && mine.width == theirs.width && mine.height < theirs.height && mine.tileMode == theirs.tileMode && mine.pipeBankXor == theirs.pipeBankXor && BytesPerElement(mine.format) == BytesPerElement(theirs.format) && mine.samples == 1 && theirs.samples == 1 && ownMip.pitchBytes == theirMip.pitchBytes && ownMip.blocksPerRow == theirMip.blocksPerRow && ownMip.gcnMicroTiled == theirMip.gcnMicroTiled && SameSurfaceLayout(mine, theirs) && candidate->trackedLayerBytes == trackedLayerBytes && candidate->trackedLayers > trackedLayers;
        if (tallerPrefix && candidate->Cached() && candidate->uploadedKeys == DccKeys::Uncompressed) return candidate;
        const bool shorterPrefix = shorter && flat(geometry) && flat(candidate->geometry) && oneSlice(mine) && oneSlice(theirs) && mine.width == theirs.width && mine.height > theirs.height && mine.tileMode == theirs.tileMode && mine.pipeBankXor == theirs.pipeBankXor && BytesPerElement(mine.format) == BytesPerElement(theirs.format) && mine.samples == 1 && theirs.samples == 1 && ownMip.pitchBytes == theirMip.pitchBytes && ownMip.blocksPerRow == theirMip.blocksPerRow && ownMip.gcnMicroTiled == theirMip.gcnMicroTiled && SameSurfaceLayout(mine, theirs) && candidate->trackedLayerBytes == trackedLayerBytes && candidate->trackedLayers < trackedLayers && candidate->guestBytes >= trackedLayerBytes;
        if (shorterPrefix && candidate->Cached() && candidate->uploadedKeys == DccKeys::Uncompressed) return candidate;
    }
    return nullptr;
}

bool StorageTexture::aliasStamps(const StorageTexture& alias, std::uint32_t shift, std::span<std::uint8_t> stamped) const {
    if (alias.blockUnits) return GuestMemory::ChangedBlocks(descriptor.baseAddress, static_cast<std::size_t>(guestBytes), alias.layerGeneration, stamped);
    std::fill(stamped.begin(), stamped.end(), GuestMemory::BlockWritten);
    std::vector<std::uint64_t> generations;
    std::vector<std::uint8_t> blocks;
    for (std::uint32_t unit = 0; unit < alias.trackedLayers; ++unit) {
        const auto begin = alias.layerBegin(unit);
        const auto bytes = static_cast<std::size_t>(alias.layerBytes(unit));
        generations.assign(static_cast<std::size_t>((begin + bytes - 1) / 65536 - begin / 65536 + 1), alias.layerGeneration[unit]);
        blocks.assign(generations.size(), GuestMemory::BlockWritten);
        if (!GuestMemory::ChangedBlocks(begin, bytes, generations, blocks)) return false;
        if (std::all_of(blocks.begin(), blocks.end(), [](std::uint8_t block) { return block == GuestMemory::BlockUnchanged; })) stamped[shift + unit] = GuestMemory::BlockUnchanged;
    }
    return true;
}

void StorageTexture::forgetBorrowed(std::uint32_t first, std::uint32_t count) {
    if (borrowedUnits.empty()) return;
    if (first < borrowedUnits.size()) borrowedUnits.SetRange(first, std::min<std::size_t>(count, borrowedUnits.size() - first), false);
    if (!borrowedUnits.Any()) {
        borrowedUnits.clear();
        borrowedFrom.reset();
    }
}

bool StorageTexture::unitInside(const StorageTexture& source, std::uint32_t unit) const {
    const auto begin = static_cast<std::uint64_t>(unit) * trackedLayerBytes;
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> run{{{begin, begin + layerBytes(unit)}}};
    for (const auto& window : sliceWindows(run)) {
        if (window.level >= source.mips.size()) return false;
        const auto& mip = source.mips[window.level];
        for (const auto& region : window.regions) {
            if (static_cast<std::uint64_t>(region.imageOffset.x) + region.imageExtent.width > mip.width || static_cast<std::uint64_t>(region.imageOffset.y) + region.imageExtent.height > mip.height) return false;
        }
    }
    return true;
}

std::uint64_t StorageTexture::borrowUnits(StorageTexture& source, const std::vector<bool>& units, std::uint32_t shift) {
    const auto runs = unitRuns(units);
    std::vector<VkImageCopy> regions;
    if (blockUnits) {
        for (const auto& window : sliceWindows(runs)) {
            for (const auto& region : window.regions) regions.push_back({region.imageSubresource, region.imageOffset, region.imageSubresource, region.imageOffset, region.imageExtent});
        }
    } else {
        // Layer units (any tile mode, linear too): every level of each borrowed array layer, whole.
        // A layer alias holds this image's layer `shift + j` as its layer j.
        for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) {
            if (!units[unit]) continue;
            Require(unit >= shift && unit - shift < source.trackedLayers, "storage image borrows a layer its alias does not hold");
            for (std::uint32_t level = 0; level < descriptor.mipCount; ++level) {
                if (!geometry.HasLayer(level, unit)) continue;
                const VkImageSubresourceLayers to{VK_IMAGE_ASPECT_COLOR_BIT, level, unit, 1};
                const VkImageSubresourceLayers from{VK_IMAGE_ASPECT_COLOR_BIT, level, unit - shift, 1};
                regions.push_back({from, {0, 0, 0}, to, {0, 0, 0}, {mips[level].width, mips[level].height, 1u}});
            }
        }
    }
    const auto noteBorrowed = [&] {
        if (borrowedFrom.lock() != source.weak_from_this().lock() || borrowedShift != shift || borrowedUnits.size() != trackedLayers) {
            borrowedUnits.assign(trackedLayers, false);
            borrowedFrom = source.weak_from_this();
            borrowedShift = shift;
        }
        borrowedVersion = source.version;
        source.lent = true;
        for (std::uint32_t unit = 0; unit < trackedLayers; ++unit) {
            if (units[unit]) borrowedUnits[unit] = true;
        }
    };
    if (regions.empty()) {
        noteBorrowed();
        return 0;
    }
    std::uint64_t bytes = 0;
    for (const auto& [begin, end] : runs) bytes += end - begin;
    auto* recorder = Recorder::Active();
    std::unique_ptr<CommandBatch> batch;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    auto timing = Recorder::NoTiming;
    if (recorder != nullptr) {
        commands = recorder->Commands(PassBreak::Copy);
        timing = recorder->BeginGpuTiming(Recorder::CommandClass::StorageUpload);
        if (auto self = weak_from_this().lock()) keepStorageTexture(*recorder, std::move(self));
        if (auto other = source.weak_from_this().lock()) keepStorageTexture(*recorder, std::move(other));
        Recorder::CountBarriers(Recorder::CommandClass::StorageUpload, 2);
        if (Recorder::BarrierValidate()) {
            const std::array<std::pair<VkImage, bool>, 2> images{{{source.image, false}, {image, true}}};
            recorder->NoteAccess(Recorder::CommandClass::StorageUpload, Recorder::Access{{}, {}, images, VK_PIPELINE_STAGE_TRANSFER_BIT});
        }
    } else {
        batch = std::make_unique<CommandBatch>(context);
        commands = batch->Handle();
    }
    VkImageMemoryBarrier barriers[2]{};
    for (auto& barrier : barriers) {
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, descriptor.mipCount, 0, VK_REMAINING_ARRAY_LAYERS};
    }
    barriers[0].srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barriers[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barriers[0].image = source.image;
    barriers[1].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barriers[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barriers[1].image = image;
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 2, barriers);
    context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage")(commands, source.image, VK_IMAGE_LAYOUT_GENERAL, image, VK_IMAGE_LAYOUT_GENERAL, static_cast<std::uint32_t>(regions.size()), regions.data());
    VkImageMemoryBarrier copied = barriers[1];
    copied.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    copied.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &copied);
    if (batch) batch->SubmitAndWait();
    else recorder->EndGpuTiming(timing, bytes);
    countStorageUpload(3, bytes);
    noteBorrowed();
    ++version;
    return bytes;
}

StorageTexture::SharedReadTrap::SharedReadTrap(std::uint64_t address, std::size_t bytes) : address(address), bytes(bytes) {}

StorageTexture::SharedReadTrap::~SharedReadTrap() {
    Release();
}

void StorageTexture::SharedReadTrap::Release() const {
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
    if (!released.exchange(true, std::memory_order_acq_rel)) GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(static_cast<std::uintptr_t>(address), bytes);
#endif
}

void StorageTexture::releaseOwnReadTrap(bool shared) const {
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
    if (!labelTrapsSet.load(std::memory_order_relaxed)) return;
    if (readTrapped.exchange(false, std::memory_order_acq_rel) && !takenOwnReadTrap()) GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(static_cast<std::uintptr_t>(descriptor.baseAddress), static_cast<std::size_t>(guestBytes));
    if (!holdsTakenTraps.exchange(false, std::memory_order_acq_rel)) return;
    if (shared) {
        for (const auto& trap : takenReadTraps) trap->Release();
    }
    takenReadTraps.clear();
#endif
}

bool StorageTexture::takenOwnReadTrap() const {
    return std::any_of(takenReadTraps.begin(), takenReadTraps.end(), [&](const auto& trap) { return trap->address == descriptor.baseAddress && trap->bytes == guestBytes && !trap->released.load(std::memory_order_acquire); });
}

void StorageTexture::takeReadTraps(const StorageTexture& source, const std::vector<std::pair<std::uint64_t, std::uint64_t>>& superseded) const {
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
    if (!labelTrapsSet.load(std::memory_order_relaxed)) return;
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    if (!source.guardsReads()) return;
    std::vector<std::shared_ptr<const SharedReadTrap>> traps;
    std::vector<std::shared_ptr<const SharedReadTrap>> kept;
    traps.reserve(source.takenReadTraps.size() + 1);
    kept.reserve(source.takenReadTraps.size() + 1);
    takenReadTraps.reserve(takenReadTraps.size() + source.takenReadTraps.size() + 1);
    std::copy_if(source.takenReadTraps.begin(), source.takenReadTraps.end(), std::back_inserter(traps), [](const auto& trap) { return !trap->released.load(std::memory_order_acquire); });
    if (source.readTrapped.load(std::memory_order_acquire) && !source.takenOwnReadTrap()) traps.push_back(std::make_shared<const SharedReadTrap>(source.descriptor.baseAddress, static_cast<std::size_t>(source.guestBytes)));
    if (source.anyLayerPending()) {
        std::erase_if(traps, [&](const auto& trap) {
            std::uint64_t covered = 0;
            for (const auto& [first, last] : superseded) covered += std::max(first, std::min(last, trap->address + trap->bytes)) - std::max(first, std::min(last, trap->address));
            if (covered != trap->bytes) kept.push_back(trap);
            return covered == 0;
        });
    }
    for (const auto& trap : traps) {
        if (std::find(takenReadTraps.begin(), takenReadTraps.end(), trap) == takenReadTraps.end()) takenReadTraps.push_back(trap);
    }
    source.holdsTakenTraps.store(!kept.empty(), std::memory_order_release);
    source.takenReadTraps = std::move(kept);
    source.readTrapped.store(false, std::memory_order_release);
    holdsTakenTraps.store(!takenReadTraps.empty(), std::memory_order_release);
#else
    static_cast<void>(source);
    static_cast<void>(superseded);
#endif
}

bool StorageTexture::guardsReads() const {
    return readTrapped.load(std::memory_order_acquire) || holdsTakenTraps.load(std::memory_order_acquire);
}

bool StorageTexture::sharesReadTrap(const StorageTexture& other) const {
    return std::any_of(takenReadTraps.begin(), takenReadTraps.end(), [&](const auto& trap) { return std::find(other.takenReadTraps.begin(), other.takenReadTraps.end(), trap) != other.takenReadTraps.end(); });
}

void StorageTexture::releaseReadTraps(bool sharingPages) {
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
    if (!labelTrapsSet.load(std::memory_order_relaxed)) return;
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    releaseOwnReadTrap(sharingPages);
    if (!sharingPages) return;
    const auto page = TrapPage();
    const auto first = descriptor.baseAddress & ~(page - 1);
    const auto bytes = static_cast<std::size_t>(((descriptor.baseAddress + guestBytes + page - 1) & ~(page - 1)) - first);
    for (const auto* texture : pending.textures) {
        if (texture != this && texture->overlaps(first, bytes)) texture->releaseOwnReadTrap(true);
    }
    for (const auto* texture : pending.flushing) {
        if (texture != this && texture->overlaps(first, bytes)) texture->releaseOwnReadTrap(true);
    }
#else
    static_cast<void>(sharingPages);
#endif
}

void StorageTexture::storeTrappedOverlaps(const char* reason) {
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
    if (!labelTrapsSet.load(std::memory_order_relaxed)) return;
    std::vector<std::pair<std::uint64_t, std::size_t>> ranges;
    {
        auto& pending = Pending();
        std::lock_guard lock(pending.mutex);
        if (!dirty) return;
        for (const auto* texture : pending.textures) {
            if (texture != this && texture->guardsReads() && (texture->overlaps(descriptor.baseAddress, static_cast<std::size_t>(guestBytes)) || sharesReadTrap(*texture))) ranges.emplace_back(texture->descriptor.baseAddress, static_cast<std::size_t>(texture->guestBytes));
        }
    }
    for (const auto& [address, bytes] : ranges) static_cast<void>(FlushPending(address, bytes, nullptr, reason));
#else
    static_cast<void>(reason);
#endif
}

void StorageTexture::writeBack(std::uint64_t address, std::size_t bytes, bool gpuAccess) {
    if (guardsReads()) {
        address = descriptor.baseAddress;
        bytes = static_cast<std::size_t>(guestBytes);
    }
    // Block units are stored per access; an image whose units keep being asked for in pieces (a
    // consumer touching it through many small ranges, each piece re-arming the pending memos of
    // the next dispatch) stores every pending unit once more than `pieces` partial stores fall
    // within `window` presents, and keeps doing so for another window. Off by default: the title's
    // aliased images are stored in pieces by design (every piece is another image's hand-over) and
    // widening them stored whole images again (movie stage: 39 vs 35 ms of GPU per present, 188 vs
    // 214 presents per 10 s); APS5_BLOCK_WRITEBACK_WIDEN=1 enables the widening, and
    // APS5_BLOCK_WRITEBACK_EACH=1 stores the touched units only, every time.
    const bool each = BlockWriteBackEach();
    static const std::uint32_t pieces = [] { const char* text = std::getenv("APS5_BLOCK_WRITEBACK_PIECES"); return text != nullptr ? static_cast<std::uint32_t>(std::strtoul(text, nullptr, 10)) : 4u; }();
    static const std::uint64_t window = [] { const char* text = std::getenv("APS5_BLOCK_WRITEBACK_FRAMES"); return text != nullptr ? std::strtoull(text, nullptr, 10) : 8ull; }();
    std::vector<bool> layers(trackedLayers, false);
    std::size_t selected = 0, pendingCount = 0;
    // Under a clear code the texels outside the stored units would read as the clear while the
    // keys, marked uncompressed for the whole surface, say texels: such an image stores whole.
    const bool whole = storesWhole();
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (!layerPending[layer]) continue;
        ++pendingCount;
        layers[layer] = whole || (address < layerBegin(layer) + layerBytes(layer) && layerBegin(layer) < address + bytes);
        if (layers[layer]) ++selected;
    }
    if (selected == 0) {
        reconcilePending();
        return;
    }
    if (blockUnits && !each && selected < pendingCount) {
        const auto present = Recorder::Presents();
        if (present - partialWindowStart >= window) {
            partialWindowStart = present;
            partialStores = 0;
        }
        if (present < storeWholeUntil || ++partialStores > pieces) {
            storeWholeUntil = present + window;
            layers = layerPending.Bools();
            coalescedWriteBacks.fetch_add(1, std::memory_order_relaxed);
        }
    }
    constexpr std::uint64_t block = 65536;
    if (gpuAccess && !blocksResolved.empty()) writeBackLayers(layers, {address / block * block, (address + bytes + block - 1) / block * block});
    else writeBackLayers(layers);
}

bool StorageTexture::unitSettled(std::uint32_t unit) const {
    const auto begin = layerBegin(unit);
    const auto bytes = layerBytes(unit);
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{begin, begin + bytes}}};
    if (AnyShadowedOverlaps(range) || AnyPendingOverlaps(range)) return false;
    const auto* recorder = Recorder::Active();
    return recorder == nullptr || !recorder->PendingWriteOverlaps(begin, static_cast<std::size_t>(bytes));
}

bool StorageTexture::unchangedSinceBaseline(std::uint32_t unit, std::uint64_t from, std::uint64_t to) const {
    if (!originalHolds(from, static_cast<std::size_t>(to - from))) return baselineHeld() && !baselineDue[unit] && matchesBaseline(unit, from, to);
    if (original.size() != guestBytes) return false;
    const auto offset = static_cast<std::size_t>(from - descriptor.baseAddress);
    return GuestMemory::EqualsCommittedUnsynced(from, std::span<const std::byte>(original).subspan(offset, static_cast<std::size_t>(to - from)));
}

bool StorageTexture::cpuLeftUnchanged(std::uint32_t layer, std::uint64_t from, std::uint64_t to, bool edge) const {
    if (!edge && layerPendingSince[layer] != 0) {
        const std::array<std::uint64_t, 1> since{layerPendingSince[layer]};
        std::array<std::uint8_t, 1> changed{};
        std::array<std::uint8_t, 1> cpu{};
        GuestMemory::ChangedBlocks(from, static_cast<std::size_t>(to - from), since, changed, cpu);
        if (cpu[0] != 0) return false;
    }
    return unchangedSinceBaseline(layer, from, to);
}

bool StorageTexture::storedOverByCpu(std::uint32_t unit, std::uint64_t from, std::uint64_t to) const {
    constexpr std::uint64_t block = 65536;
    const bool edge = to - from != block;
    if (edge && !GuestMemory::StoredOver(from, static_cast<std::size_t>(to - from), unitBlockGeneration(unit, from & ~(block - 1)))) return false;
    return !cpuLeftUnchanged(unit, from, to, edge);
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> StorageTexture::pagesLeftToGpu(std::uint32_t unit, std::uint64_t from, std::uint64_t to) const {
    constexpr std::uint64_t block = 65536;
    constexpr std::uint64_t page = GuestMemory::DigestPageBytes;
    GuestRanges ranges;
    if (!GuestMemory::Watched(from, static_cast<std::size_t>(to - from))) return ranges;
    const auto generation = unitBlockGeneration(unit, from & ~(block - 1));
    for (auto at = from; at < to;) {
        const auto stop = std::min(to, (at / page + 1) * page);
        if (!GuestMemory::StoredOver(at, static_cast<std::size_t>(stop - at), generation)) appendRange(ranges, at, stop);
        at = stop;
    }
    return ranges;
}

bool StorageTexture::keptByCpu(std::uint32_t unit, std::uint64_t from, std::uint64_t to) const {
    constexpr std::uint64_t block = 65536;
    const auto at = from & ~(block - 1);
    const auto blockFrom = std::max(at, layerBegin(unit));
    const auto blockTo = std::min(at + block, layerBegin(unit) + layerBytes(unit));
    const auto bytes = static_cast<std::size_t>(blockTo - blockFrom);
    const auto generation = unitBlockGeneration(unit, at);
    return GuestMemory::WrittenSince(blockFrom, bytes, generation) && !GuestMemory::OnlyRewatchedSince(blockFrom, bytes, generation) && storedOverByCpu(unit, blockFrom, blockTo) && pagesLeftToGpu(unit, from, to).empty();
}

bool StorageTexture::unitKeptByCpu(std::uint32_t unit) const {
    constexpr std::uint64_t block = 65536;
    const auto begin = layerBegin(unit);
    const auto end = begin + layerBytes(unit);
    for (auto at = begin & ~(block - 1); at < end; at += block) {
        if (!keptByCpu(unit, std::max(at, begin), std::min(at + block, end))) return false;
    }
    return true;
}

bool StorageTexture::unitUnmapped(std::uint32_t unit) const {
    if (!anyUnmapped.load(std::memory_order_acquire)) return false;
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    return unit < layerUnmapped.size() && layerUnmapped[unit];
}

std::optional<std::vector<bool>> StorageTexture::withoutUnmapped(const std::vector<bool>& layers) {
    if (!anyUnmapped.load(std::memory_order_acquire)) return std::nullopt;
    auto& pending = Pending();
    std::lock_guard lock(pending.mutex);
    std::optional<std::vector<bool>> kept;
    for (std::uint32_t layer = 0; layer < trackedLayers && layer < layerUnmapped.size(); ++layer) {
        if (!layers[layer] || !layerUnmapped[layer]) continue;
        if (!kept) kept = layers;
        (*kept)[layer] = false;
        layerUnmapped[layer] = false;
        layerPending[layer] = false;
        layerOriginal[layer] = false;
        cancelStoredSave(layer);
    }
    anyUnmapped.store(std::find(layerUnmapped.begin(), layerUnmapped.end(), true) != layerUnmapped.end(), std::memory_order_release);
    return kept;
}

void StorageTexture::writeBackLayers(const std::vector<bool>& layers, std::pair<std::uint64_t, std::uint64_t> accessBlocks) {
    static_cast<void>(LabelDemand::NoteImage(static_cast<std::uintptr_t>(descriptor.baseAddress), static_cast<std::uintptr_t>(descriptor.baseAddress + guestBytes)));
    if (const auto kept = withoutUnmapped(layers)) {
        writeBackLayers(*kept, accessBlocks);
        return;
    }
    std::uint64_t recorded = 0;
    bool ordered = true;
    std::uint64_t first = descriptor.baseAddress + guestBytes;
    std::uint64_t last = descriptor.baseAddress;
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (!layers[layer]) continue;
        ordered = ordered && layer < layerRecorded.size() && layerRecorded[layer] != 0;
        if (layer < layerRecorded.size()) recorded = std::max(recorded, layerRecorded[layer]);
        first = std::min(first, layerBegin(layer));
        last = std::max(last, layerBegin(layer) + layerBytes(layer));
    }
    if (!ordered || last <= first) {
        storeLayers(layers, accessBlocks);
        return;
    }
    static_cast<void>(KeepNewerDepthUnits(first, static_cast<std::size_t>(last - first), recorded, [&] {
        storeLayers(layers, accessBlocks);
        return GuestMemory::TrackerGeneration();
    }));
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> StorageTexture::newerPendingRanges(const std::vector<bool>& layers, std::vector<PendingRange>& under) {
    std::vector<std::shared_ptr<StorageTexture>> others;
    {
        auto& pending = Pending();
        std::lock_guard lock(pending.mutex);
        for (auto* texture : pending.textures) {
            if (texture == this || !texture->overlaps(descriptor.baseAddress, static_cast<std::size_t>(guestBytes))) continue;
            if (auto alive = texture->weak_from_this().lock()) others.push_back(std::move(alive));
        }
    }
    const auto unitOf = [](const StorageTexture& texture, std::uint64_t at) { return static_cast<std::uint32_t>(std::min<std::uint64_t>(texture.trackedLayers - 1, (at - texture.descriptor.baseAddress) / texture.trackedLayerBytes)); };
    std::vector<std::pair<std::uint64_t, std::uint64_t>> newer;
    for (const auto& other : others) {
        const auto area = other->drawnArea();
        bool older = false;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
        for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
            if (!layers[layer]) continue;
            const auto begin = std::max(layerBegin(layer), other->descriptor.baseAddress);
            const auto end = std::min(layerBegin(layer) + layerBytes(layer), other->descriptor.baseAddress + other->guestBytes);
            if (begin >= end) continue;
            for (auto unit = static_cast<std::uint32_t>((begin - other->descriptor.baseAddress) / other->trackedLayerBytes); unit < other->trackedLayers && other->layerBegin(unit) < end; ++unit) {
                if (!other->layerPending[unit]) continue;
                const std::pair range{std::max(begin, other->layerBegin(unit)), std::min(end, other->layerBegin(unit) + other->layerBytes(unit))};
                if (other->layerRecorded[unit] <= layerRecorded[layer]) {
                    older = true;
                    if (layerCovers[layer] <= other->layerRecorded[unit]) layerBeneath[layer] = true;
                } else if (!area.rect && other->layerOriginal[unit] && other->layerCovers[unit] <= layerRecorded[layer]) under.push_back({other, unit, range, false, true});
                else ranges.push_back(range);
            }
        }
        if (ranges.empty()) continue;
        if (area.rect) {
            ranges = other->drawnSpans(area, ranges);
        } else if (!older) {
            const auto base = other->descriptor.baseAddress;
            for (auto& range : ranges) range = {range.first - base, range.second - base};
            for (const auto& range : ranges) {
                for (const auto& [begin, end] : other->uncoveredBytes({&range, 1})) under.push_back({other, unitOf(*other, begin + base), {begin + base, end + base}, false});
            }
            ranges = other->coveredBytes(ranges);
            for (auto& range : ranges) range = {range.first + base, range.second + base};
        }
        std::erase_if(ranges, [&](const auto& range) {
            if (!AgcDriver::DriverDetail::DrawPipeline::HeldReads(range.first, static_cast<std::size_t>(range.second - range.first), other->writePosition, layerWritePosition[unitOf(*this, range.first)], true)) return false;
            under.push_back({other, unitOf(*other, range.first), range, true});
            return true;
        });
        newer.insert(newer.end(), ranges.begin(), ranges.end());
    }
    std::sort(newer.begin(), newer.end());
    return newer;
}

void StorageTexture::storeLayers(const std::vector<bool>& layers, std::pair<std::uint64_t, std::uint64_t> accessBlocks) {
    const GuestMemory::ImageSaveScope saving;
    // Whatever the outcome, the registration follows the pending flags (a throw leaves the
    // layers pending).
    struct Reconcile {
        StorageTexture& texture;
        ~Reconcile() { texture.reconcilePending(); }
    } reconcile{*this};
    bool dropped = false;
    guestWroteInStore = false;
    storeUnits(layers, accessBlocks, dropped);
    if (dropped) NoteResultWarning(ResultWarning::ImageResultsDropped);
}

void StorageTexture::storeUnits(const std::vector<bool>& layers, std::pair<std::uint64_t, std::uint64_t> accessBlocks, bool& dropped) {
    CaptureTrace::Log("writeback image=%llx generation=%llu reason=%s units=%zu", static_cast<unsigned long long>(descriptor.baseAddress), static_cast<unsigned long long>(generation), flushReason, static_cast<std::size_t>(std::count(layers.begin(), layers.end(), true)));
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    PhaseTimer timer;
    struct Account {
        bool enabled;
        PhaseTimer& timer;
        ~Account() { if (enabled) Profile().storageWriteBack += timer.lap(); }
    } account{profile, timer};
    const auto elementBytes = BytesPerElement(descriptor.format);
    // 64 KiB blocks the CPU wrote since the layer was last in sync keep the CPU's bytes: the game
    // may have reused the memory for something else entirely (see layerGeneration). A generation of
    // zero means no tracking, and the layer is stored whole.
    std::vector<std::pair<std::uint64_t, std::uint64_t>> keep;
    std::vector<std::pair<std::uint64_t, std::uint32_t>> keptBlocks;
    std::vector<bool> skippedLayer(trackedLayers, false);
    bool skippedAny = false;
    std::size_t skipped = 0;
    std::uint64_t firstStored = descriptor.baseAddress + guestBytes;
    std::uint64_t lastStored = descriptor.baseAddress;
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (!layers[layer]) continue;
        firstStored = std::min(firstStored, layerBegin(layer));
        lastStored = std::max(lastStored, layerBegin(layer) + layerBytes(layer));
    }
    if (lastStored <= firstStored) return;
    struct ReleaseReadTrap {
        StorageTexture& texture;
        int exceptions = std::uncaught_exceptions();
        ~ReleaseReadTrap() {
            if (std::uncaught_exceptions() == exceptions) texture.releaseReadTraps(false);
        }
    } releaseReadTrap{*this};
    constexpr std::uint64_t block = 65536;
    const auto spanBegin = firstStored & ~(block - 1);
    const auto spanBlocks = static_cast<std::size_t>((lastStored - spanBegin + block - 1) / block);
    // The keep-blocks decision must see every CPU write to the stored span up to now, so it
    // bypasses the per-packet collect memo (a Refresh collect earlier in the same packet would
    // satisfy it); the unselected layers keep their own generations and are collected by their
    // own refreshes. One tracker lock then reads the span's stamps against the layers' generations.
    const auto walked = GuestMemory::CollectWritesUncached(firstStored, static_cast<std::size_t>(lastStored - firstStored));
    std::vector<std::uint64_t> generations(spanBlocks, 0);
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (!layers[layer]) continue;
        const auto end = layerBegin(layer) + layerBytes(layer);
        for (auto at = layerBegin(layer) & ~(block - 1); at < end; at += block) generations[static_cast<std::size_t>((at - spanBegin) / block)] = unitBlockGeneration(layer, at);
    }
    const auto drawn = drawnArea();
    std::vector<std::uint8_t> changedBlocks(spanBlocks);
    std::vector<std::uint8_t> cpuBlocks(spanBlocks);
    std::vector<std::uint8_t> unknownBlocks;
    std::vector<bool> compared(trackedLayers, false);
    std::vector<bool> unitTracked;
    const auto compareUnknown = [&] {
        if (!GuestMemory::Watched(firstStored, static_cast<std::size_t>(lastStored - firstStored))) {
            std::fill(changedBlocks.begin(), changedBlocks.end(), GuestMemory::BlockWritten);
            return false;
        }
        unknownBlocks.assign(spanBlocks, 0);
        cpuBlocks.assign(spanBlocks, 0);
        if (!GuestMemory::ChangedBlocks(firstStored, static_cast<std::size_t>(lastStored - firstStored), generations, changedBlocks, cpuBlocks, unknownBlocks)) return false;
        std::vector<bool> uncertain(trackedLayers, false);
        bool anyUncertain = false;
        for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
            if (!layers[layer]) continue;
            const auto first = static_cast<std::size_t>(((layerBegin(layer) & ~(block - 1)) - spanBegin) / block);
            const auto last = static_cast<std::size_t>((layerBegin(layer) + layerBytes(layer) - 1 - spanBegin) / block);
            uncertain[layer] = std::any_of(unknownBlocks.begin() + first, unknownBlocks.begin() + last + 1, [](auto value) { return value != 0; });
            anyUncertain = anyUncertain || uncertain[layer];
        }
        if (!anyUncertain) return true;
        awaitStoredSave(&layers);
        for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
            if (uncertain[layer] && !layerOriginal[layer]) return false;
        }
        std::vector<std::uint8_t> bytesChanged(spanBlocks, GuestMemory::BlockUnchanged);
        for (const auto& [begin, end] : unitRuns(uncertain)) {
            const auto stop = descriptor.baseAddress + end;
            for (auto at = descriptor.baseAddress + begin; at < stop;) {
                const auto index = static_cast<std::size_t>((at - spanBegin) / block);
                auto runEnd = std::min(stop, (at & ~(block - 1)) + block);
                if (unknownBlocks[index] == 0) {
                    at = runEnd;
                    continue;
                }
                while (runEnd < stop && unknownBlocks[static_cast<std::size_t>((runEnd - spanBegin) / block)] != 0) runEnd = std::min(stop, runEnd + block);
                std::vector<std::uint8_t> run(static_cast<std::size_t>((runEnd - 1) / block - at / block + 1));
                if (!compareUntracked(at, static_cast<std::size_t>(runEnd - at), run)) return false;
                for (std::size_t k = 0; k < run.size(); ++k) bytesChanged[index + k] |= run[k];
                at = runEnd;
            }
        }
        for (std::size_t index = 0; index < spanBlocks; ++index) {
            if (unknownBlocks[index] == 0) continue;
            changedBlocks[index] = bytesChanged[index];
            if (index < cpuBlocks.size()) cpuBlocks[index] = bytesChanged[index];
        }
        compared = uncertain;
        return true;
    };
    bool tracked = walked != 0 && GuestMemory::ChangedBlocks(firstStored, static_cast<std::size_t>(lastStored - firstStored), generations, changedBlocks, cpuBlocks);
    if (!tracked && walked == 0) tracked = compareUnknown();
    if (tracked) confirmRewatched(spanBegin, changedBlocks, cpuBlocks, nullptr);
    if (!tracked) {
        unknownBlocks.clear();
        compared.assign(trackedLayers, false);
        cpuBlocks.assign(spanBlocks, 0);
        awaitStoredSave(&layers);
        for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
            if (!layers[layer] || layerOriginal[layer]) continue;
            const auto begin = layerBegin(layer);
            const auto bytes = static_cast<std::size_t>(layerBytes(layer));
            const auto offset = static_cast<std::size_t>((begin - spanBegin) / block);
            const auto count = static_cast<std::size_t>((begin + bytes - spanBegin + block - 1) / block) - offset;
            auto cpu = cpuBlocks.empty() ? std::span<std::uint8_t>{} : std::span(cpuBlocks).subspan(offset, count);
            GuestMemory::CollectWritesUncached(begin, bytes);
            if (unitTracked.empty()) unitTracked.assign(trackedLayers, false);
            unitTracked[layer] = GuestMemory::ChangedBlocks(begin, bytes, std::span(generations).subspan(offset, count), std::span(changedBlocks).subspan(offset, count), cpu);
            if (unitTracked[layer]) confirmRewatched(begin & ~std::uint64_t{0xffff}, std::span(changedBlocks).subspan(offset, count), cpu, nullptr);
        }
        std::vector<bool> saved(trackedLayers, false);
        for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) saved[layer] = layers[layer] && layerOriginal[layer];
        for (const auto& [begin, end] : unitRuns(saved)) {
            const auto from = descriptor.baseAddress + begin;
            const auto last = descriptor.baseAddress + end - 1;
            if (!compareUntracked(from, static_cast<std::size_t>(end - begin), std::span(changedBlocks).subspan(static_cast<std::size_t>((from - spanBegin) / block), static_cast<std::size_t>(last / block - from / block + 1)))) continue;
            for (auto layer = static_cast<std::uint32_t>(begin / trackedLayerBytes); layer < trackedLayers && layerBegin(layer) <= last; ++layer) compared[layer] = true;
        }
    }
    const auto forgetStored = [&] {
        for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
            if (!layers[layer]) continue;
            layerOriginal[layer] = false;
            cancelStoredSave(layer);
        }
        releaseUnheldOriginal();
    };
    bool unsavedOutsideWatch = false;
    const bool watched = GuestMemory::Watched(firstStored, static_cast<std::size_t>(lastStored - firstStored));
    const bool byPage = watched && walked != 0;
    std::vector<bool> splitLayer(trackedLayers, false);
    std::string unsavedCause;
    const bool leavesUnnamed = accessBlocks.second != 0 && tracked && !drawn.drawn;
    const auto blockOf = [&](std::uint64_t at) { return static_cast<std::size_t>(at / block - descriptor.baseAddress / block); };
    bool leftPending = false;
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (!layers[layer]) continue;
        const auto begin = layerBegin(layer);
        const auto end = begin + layerBytes(layer);
        const bool layerTracked = unitTracked.empty() ? tracked : unitTracked[layer];
        const bool unknown = layerTracked ? layerGeneration[layer] == 0 && !compared[layer] : !compared[layer];
        if (unknown && !drawn.rect) {
            if (!layerTracked && !unsavedOutsideWatch) unsavedCause = std::string("storing storage image results pending over memory outside the write watch without the guest bytes saved before them is not implemented (unit ") + std::to_string(layer) + " of " + std::to_string(trackedLayers) + ": " + BaselineMissText(pendingMiss[layer]) + ")";
            unsavedOutsideWatch = unsavedOutsideWatch || !layerTracked;
            keep.emplace_back(begin, end);
            continue;
        }
        for (auto at = begin & ~(block - 1); at < end; at += block) {
            const auto from = std::max(at, begin);
            const auto to = std::min(at + block, end);
            if (from >= to) continue;
            const bool edge = from != at || to != at + block;
            const auto index = static_cast<std::size_t>((at - spanBegin) / block);
            const bool kept = keptAtUnwatchHolds(from, layer);
            const bool byBytes = unknownBlocks.empty() ? compared[layer] : unknownBlocks[index] != 0;
            const bool cpuSeen = !unknownBlocks.empty() && !byBytes && cpuBlocks[index] != 0;
            const bool resolved = !blocksResolved.empty() && blocksResolved[blockOf(at)];
            const bool unnamed = leavesUnnamed && (to <= accessBlocks.first || from >= accessBlocks.second);
            const bool written = kept || unknown || (changedBlocks[index] == GuestMemory::BlockWritten && (byBytes ? !cpuLeftUnchanged(layer, from, to, edge) : cpuSeen ? !edge || GuestMemory::StoredOver(from, static_cast<std::size_t>(to - from), unitBlockGeneration(layer, at)) : storedOverByCpu(layer, from, to)));
            if (written && (!drawn.rect || (layerTracked && !byBytes && !kept && !unknown && cpuBlocks[index] == 0))) {
                const auto left = byPage && layerTracked && !kept && !unknown && !resolved ? pagesLeftToGpu(layer, from, to) : GuestRanges{};
                if (!left.empty() && unnamed) {
                    leftPending = true;
                    skippedLayer[layer] = true;
                    continue;
                }
                if (left.empty()) keptBlocks.emplace_back(from, layer);
                else if (cpuBlocks[index] != 0) splitLayer[layer] = true;
                appendRanges(keep, left);
                skippedAny = true;
                skippedLayer[layer] = true;
                ++skipped;
                continue;
            }
            if (written && drawn.rect) skippedLayer[layer] = true;
            if (resolved) {
                if (completionKept.empty() || completionKept[blockOf(at)] == 0) skippedLayer[layer] = true;
                continue;
            }
            if (unnamed) {
                leftPending = true;
                skippedLayer[layer] = true;
                continue;
            }
            appendRange(keep, from, to);
        }
    }
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (layers[layer]) forgetKeptAtUnwatch(layer);
    }
    for (const auto& [from, layer] : keptBlocks) keptAtUnwatch.emplace(from, layerGeneration[layer]);
    // Debug aid: APS5_TRACE_FLUSH also names the blocks a write-back leaves to the CPU.
    static const bool traceKept = std::getenv("APS5_TRACE_FLUSH") != nullptr;
    if (traceKept && skippedAny) {
        const auto first = keep.empty() ? descriptor.baseAddress + guestBytes : keep.front().first;
        std::fprintf(stderr, "[flush] image 0x%llx+0x%llx keeps %zu CPU-written 64 KiB blocks (first stored byte at +0x%llx, %zu ranges stored, generation %llu)\n", static_cast<unsigned long long>(descriptor.baseAddress), static_cast<unsigned long long>(guestBytes), skipped, static_cast<unsigned long long>(first - descriptor.baseAddress), keep.size(), static_cast<unsigned long long>(generation));
    }
    std::vector<std::pair<std::uint64_t, std::uint64_t>> spans;
    if (drawn.rect) spans = drawnSpans(drawn, keep);
    std::vector<bool> cutLayer(trackedLayers, false);
    const bool droppedPages = keepGuestNewer(layers, drawn.rect ? spans : keep, skippedLayer, cutLayer, byPage);
    if (blockUnits && byPage) std::transform(cutLayer.begin(), cutLayer.end(), splitLayer.begin(), splitLayer.begin(), std::logical_or<>{});
    const bool besideCpuWrites = std::find(splitLayer.begin(), splitLayer.end(), true) != splitLayer.end();
    dropped = dropped || skippedAny || droppedPages;
    const auto& stores = drawn.rect ? spans : keep;
    const auto stampBegin = drawn.rect && !stores.empty() ? stores.front().first : firstStored;
    const auto stampEnd = drawn.rect && !stores.empty() ? stores.back().second : lastStored;
    // Taken before this write-back stamps anything (see advanceAdjacent), with the 64 KiB block span
    // its stamps cover.
    const auto firstBlock = stampBegin / block;
    const auto lastBlock = (stampEnd - 1) / block;
    auto adjacent = adjacentPendingUnchanged(firstBlock, lastBlock);
    // After the store: the stored layers are in sync at a fresh generation unless blocks were kept
    // for the CPU (then the layer is stale there, keeps its old generation and re-uploads at its
    // next use); their results are no longer pending either way. The collect covers the stored
    // span, which holds every stored layer's pages. Pieces retiled into the import's unit shadow
    // (`shadowed`, with its import) are fresh at the generation taken after this write-back's
    // own stamps, so every later import writer stamps newer.
    std::vector<ShadowedRange> shadowed;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> imported;
    std::vector<ImportSegment> segments;
    const auto markShadowed = [&](std::uint64_t generation) {
        for (const auto& segment : segments) {
            std::vector<ShadowedRange> ranges;
            for (const auto& range : shadowed) {
                if (range.begin < segment.begin || range.begin >= segment.end) continue;
                Require(range.end <= segment.end, "a shadowed storage write-back range crosses the end of its import segment");
                ranges.push_back(range);
            }
            if (!ranges.empty()) MarkShadowed(*segment.import, ranges, generation);
        }
    };
    const auto guestHolds = [&](std::uint64_t from, std::uint64_t to) {
        const auto bytes = static_cast<std::size_t>(to - from);
        return (!writeBackObserver && !GuestMemory::Watched(from, bytes)) || (original.size() == guestBytes && GuestMemory::EqualsCommittedUnsynced(from, std::span<const std::byte>(original).subspan(static_cast<std::size_t>(from - descriptor.baseAddress), bytes)));
    };
    const auto sharedWith = [&](const Adjacent& entry) {
        const auto begin = entry.texture->layerBegin(entry.layer);
        return std::pair{std::max(begin, descriptor.baseAddress), std::min(begin + entry.texture->layerBytes(entry.layer), descriptor.baseAddress + guestBytes)};
    };
    const auto settle = [&](bool memoizedCollect) {
        if (leftPending) {
            const auto first = blockOf(std::max(firstStored, accessBlocks.first));
            blocksResolved.SetRange(first, blockOf(std::min(lastStored, accessBlocks.second) - 1) - first + 1, true);
        }
        for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
            if (layers[layer] && !leftPending) layerPending[layer] = false;
        }
        bool advances = false;
        for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) advances = advances || (layers[layer] && !skippedLayer[layer]);
        const bool storedBesideLeft = leftPending && !keep.empty();
        if (!advances && adjacent.empty() && shadowed.empty() && !storedBesideLeft) return;
        const auto now = memoizedCollect ? GuestMemory::CollectWrites(firstStored, static_cast<std::size_t>(lastStored - firstStored)) : GuestMemory::CollectWritesUncached(firstStored, static_cast<std::size_t>(lastStored - firstStored));
        if (storedBesideLeft) {
            std::vector<std::size_t> storedWhole;
            for (const auto& [from, to] : keep) {
                for (auto at = from / block * block; at < to; at += block) {
                    const auto begin = std::max(at, firstStored);
                    const auto end = std::min(at + block, lastStored);
                    if (from <= begin && end <= to && (memoizedCollect || guestHolds(begin, end))) storedWhole.push_back(blockOf(at));
                }
            }
            std::lock_guard lock(Pending().mutex);
            if (completionKept.empty()) completionKept.assign(blocksResolved.size(), 0);
            for (const auto index : storedWhole) completionKept[index] = now;
        }
        for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
            if (layers[layer] && !skippedLayer[layer]) {
                const auto collected = collectedLayerGeneration(layer, now, !memoizedCollect);
                if (!memoizedCollect && !guestHolds(layerBegin(layer), layerBegin(layer) + layerBytes(layer))) {
                    layerOriginal[layer] = false;
                    guestWroteInStore = true;
                    continue;
                }
                layerGeneration[layer] = collected;
                layerStored[layer] = true;
                forgetUnwatchHash(layer, 1);
                if (memoizedCollect && baselineHeld()) {
                    baselineDue[layer] = true;
                    rebaseTicket[layer] = 0;
                    anyBaselineDue.store(true, std::memory_order_relaxed);
                }
            }
        }
        refreshGeneration();
        std::erase_if(adjacent, [&](const Adjacent& entry) {
            const auto [begin, end] = sharedWith(entry);
            return begin < end && !guestHolds(begin, end);
        });
        advanceAdjacent(adjacent, now, firstBlock, lastBlock);
        if (!shadowed.empty()) markShadowed(now);
    };
    if (stores.empty()) {
        // Every selected block was written by the CPU since the layer's generation: nothing to
        // store, the keys stay as they are, and the image is stale there (re-uploaded at its next
        // use, never from a matching `original`).
        emptyWriteBacks.fetch_add(1, std::memory_order_relaxed);
        forgetStored();
        settle(true);
        return;
    }
    if (storeFailureForTest.exchange(false, std::memory_order_acq_rel)) throw std::runtime_error("StorageTexture::storeLayers: injected failure for a test");
    if (const auto* import = HostImportFor(context, descriptor.baseAddress, static_cast<std::size_t>(guestBytes))) segments.push_back({import, descriptor.baseAddress, descriptor.baseAddress + guestBytes});
    else segments = importSegments();
    const bool intoShadow = blockUnits && guestBytes > SmallStoreBytes && UnitShadowEnabled();
    const bool onCpu = (flushReason != nullptr && std::strcmp(flushReason, "idle") == 0) || (evicted.load(std::memory_order_acquire) && !intoShadow);
    if (!discardedRanges.empty() && withoutDiscarded(stores) != stores) segments.clear();
    if ((onCpu && watched) || splitLayer == layers) segments.clear();
    if (besideCpuWrites && !segments.empty()) {
        auto wholeLayer = layers;
        std::transform(layers.begin(), layers.end(), splitLayer.begin(), wholeLayer.begin(), std::greater<>{});
        storeUnits(splitLayer, accessBlocks, dropped);
        storeUnits(wholeLayer, accessBlocks, dropped);
        return;
    }
    if (!segments.empty()) {
        Require(!unsavedOutsideWatch, unsavedCause);
        // Outside the write watch the stored bytes are what the next store compares with.
        const auto saveUnits = !writeBackObserver && GuestMemory::Watched(firstStored, static_cast<std::size_t>(lastStored - firstStored)) ? std::vector<std::uint32_t>{} : prepareStoredSave(layers, skippedLayer);
        if (blockUnits) {
            if (guestBytes <= SmallStoreBytes) PublishShadow(firstStored, static_cast<std::size_t>(lastStored - firstStored), PublishScope::PartialUnits, PublishReason::Upload);
            // The kept blocks alone pass through the retiler (windows of their slices).
            const auto storedBytes = writeBackWindows(segments, keep, firstStored, lastStored, shadowed, imported, !saveUnits.empty() || writeBackObserver ? savedBytes.get() : nullptr);
            countStorageWriteBack(storedBytes, true);
            if (profile) Profile().storageGpu += timer.lap();
            forgetStored();
            traceKeyStore("block write-back", descriptor, guestBytes);
            if (!IsDccClear(filledKeys) && uploadedKeys != DccKeys::Uncompressed && !keysReplacedByClear()) MarkDccUncompressed(context, descriptor.dccAddress, guestBytes, DccKeyCount(descriptor, guestBytes));
            uploadedKeys = DccKeys::Uncompressed;
            for (const auto& [from, to] : keep) stampStored(from, to);
            settle(true);
            commitStoredSave(saveUnits, keep);
            ++Profile().storageDirectWriteBacks;
            return;
        }
        if (drawn.rect) {
            PublishShadow(stampBegin, static_cast<std::size_t>(stampEnd - stampBegin), PublishScope::PartialUnits, PublishReason::Upload);
            const auto storedBytes = storeDrawnRect(drawn, segments, stores, saveUnits);
            countStorageWriteBack(storedBytes, true, true);
            if (profile) Profile().storageGpu += timer.lap();
            forgetStored();
            uploadedKeys = DccKeys::Uncompressed;
            std::vector<std::pair<std::uint64_t, std::uint64_t>> stamps;
            for (const auto& [from, to] : stores) {
                if (!stamps.empty() && from / block <= (stamps.back().second - 1) / block + 1) stamps.back().second = to;
                else stamps.emplace_back(from, to);
            }
            for (const auto& [from, to] : stamps) stampStored(from, to);
            settle(true);
            commitStoredSave(saveUnits, stores);
            ++Profile().storageDirectWriteBacks;
            return;
        }
        // The whole-layer copies below overwrite the interior units of the span; the edge units
        // keep a neighbour's shadowed results in the rest of their bytes, which reach the import
        // first (this write-back's stamps then make those units stale).
        PublishShadow(firstStored, static_cast<std::size_t>(lastStored - firstStored), PublishScope::PartialUnits, PublishReason::Upload);
        // The surface lives in host-imported memory: the retiler writes into device scratch and the
        // untouched blocks are copied into the imported bytes in place, recorded behind the work that
        // produced the image; nothing crosses to the CPU.
        auto linear = std::make_shared<DeviceBuffer>(context, static_cast<std::size_t>(sliceLinearBytes * arrayLayers), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        std::vector<CopiedBytes> copied;
        for (const auto& [from, to] : keep) copied.push_back({from - descriptor.baseAddress, to - descriptor.baseAddress, from - descriptor.baseAddress});
        auto padding = paddingSeeds(segments, copied);
        std::vector<std::pair<std::uint64_t, std::uint64_t>> importStores(keep.begin(), keep.end());
        const bool linearRows = descriptor.tileMode == TextureTileMode::kLinear && !geometry.thick && std::none_of(mips.begin(), mips.end(), [](const TileMipLayout& mip) { return mip.tail; });
        const HostImport* directImport = nullptr;
        bool routed = false;
        if (linearRows && !padding.copies.empty() && padding.slabs.empty() && saveUnits.empty() && !writeBackObserver) {
            std::vector<std::pair<std::uint64_t, std::uint64_t>> runs;
            for (const auto& range : copied) runs.emplace_back(range.begin, range.end);
            importStores.clear();
            for (const auto& [begin, end] : coveredBytes(runs)) importStores.emplace_back(descriptor.baseAddress + begin, descriptor.baseAddress + end);
            padding = {};
            static const bool importRetile = std::getenv("APS5_NO_LINEAR_IMPORT_RETILE") == nullptr;
            if (importRetile && !geometry.levelMajor && elementBytes % 4 == 0 && segments.size() == 1 && segments.front().begin <= firstStored && lastStored <= segments.front().end) {
                std::vector<std::pair<std::uint64_t, std::uint64_t>> wholeLayers;
                for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
                    if (!layers[layer]) continue;
                    const auto begin = layerBegin(layer);
                    const auto end = begin + layerBytes(layer);
                    if (!wholeLayers.empty() && wholeLayers.back().second == begin) wholeLayers.back().second = end;
                    else wholeLayers.emplace_back(begin, end);
                }
                static const bool hostRetile = std::getenv("APS5_LINEAR_IMPORT_RETILE_HOST") != nullptr;
                if (wholeLayers == keep) {
                    if (HostImportDeviceLocal(context, *segments.front().import) || hostRetile) directImport = segments.front().import;
                    noteImportRoute(directImport != nullptr ? importRouteDirect : importRouteHostBlocked);
                    routed = true;
                }
            }
        }
        if (!routed) noteImportRoute(importRouteOther);
        const auto tiledScratch = directImport == nullptr ? std::make_shared<DeviceBuffer>(context, static_cast<std::size_t>(guestBytes), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT) : nullptr;
        detiler.BeginBatch();
        auto* recorder = recorderFor(context);
        std::unique_ptr<CommandBatch> batch;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        auto timing = Recorder::NoTiming;
        std::uint64_t storedBytes = 0;
        for (const auto& [from, to] : keep) storedBytes += to - from;
        if (recorder != nullptr) {
            recorder->FlushKeyStoresOverlapping(firstStored, static_cast<std::size_t>(lastStored - firstStored));
            recorder->FlushStoresOverlapping(firstStored, static_cast<std::size_t>(lastStored - firstStored));
            commands = recorder->Commands(PassBreak::WriteBack);
            timing = recorder->BeginGpuTiming(Recorder::CommandClass::StorageWriteBack);
            if (linear) recorder->Keep(linear, linear->Size());
            if (tiledScratch) recorder->Keep(tiledScratch, tiledScratch->Size());
            for (const auto& slab : padding.slabs) recorder->Keep(slab);
            // The image itself must outlive the recorded retile: the cache may evict it right after.
            if (auto self = weak_from_this().lock()) keepStorageTexture(*recorder, std::move(self));
            Recorder::CountBarriers(Recorder::CommandClass::StorageWriteBack, (padding.copies.empty() ? 4 : 5) - (directImport != nullptr ? 1 : 0));
            if (Recorder::BarrierValidate()) {
                const std::pair<VkImage, bool> read{image, false};
                recorder->NoteAccess(Recorder::CommandClass::StorageWriteBack, Recorder::Access{padding.importReads, importStores, std::span(&read, 1), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT});
            }
        } else {
            batch = std::make_unique<CommandBatch>(context);
            commands = batch->Handle();
        }
        // The tracked layers are the array layers when there are several; one tracked layer means
        // the whole surface.
        const auto* storedLayers = trackedLayers == arrayLayers && trackedLayers > 1 ? &layers : nullptr;
        VkImageMemoryBarrier toSource{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        toSource.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        toSource.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        toSource.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
        toSource.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        toSource.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toSource.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toSource.image = image;
        toSource.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, descriptor.mipCount, 0, VK_REMAINING_ARRAY_LAYERS};
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toSource);
        if (!padding.copies.empty()) {
            // The current bytes of the copied ranges no element holds go under the retile (every
            // earlier writer of the import, host stores included, first; the import-ready barrier
            // below orders the scratch writes).
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            for (const auto& [source, copies] : padding.copies) {
                context.Function<PFN_vkCmdCopyBuffer>("vkCmdCopyBuffer")(commands, source, tiledScratch->Handle(), static_cast<std::uint32_t>(copies.size()), copies.data());
                paddingSeedCopies.fetch_add(copies.size(), std::memory_order_relaxed);
            }
        }
        const auto regions = CopyRegions(storedLayers);
        context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, linear->Handle(), static_cast<std::uint32_t>(regions.size()), regions.data());
        const auto linearRead = WholeBufferBarrier(linear->Handle(), VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        const VkMemoryBarrier importReady{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT};
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &importReady, 1, &linearRead, 0, nullptr);
        for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
            if (storedLayers != nullptr && !(*storedLayers)[layer]) continue;
            for (std::uint32_t level = 0; level < mips.size(); ++level) {
                if (!geometry.HasLayer(level, layer)) continue;
                const auto& mip = mips[level];
                if (directImport != nullptr) detiler.Dispatch(commands, descriptor.tileMode, elementBytes, linear->Handle(), geometry.LinearLayerOffset(layer) + mip.linearOffset, directImport->buffer, HostImportOffset(*directImport, descriptor.baseAddress + geometry.GuestOffset(layer, mip)), mip, true, layer, geometry.thick, {.pipeBankXor = descriptor.pipeBankXor});
                else detiler.Dispatch(commands, descriptor.tileMode, elementBytes, linear->Handle(), geometry.LinearLayerOffset(layer) + mip.linearOffset, tiledScratch->Handle(), geometry.GuestOffset(layer, mip), mip, true, layer, geometry.thick, {.pipeBankXor = descriptor.pipeBankXor});
            }
        }
        if (directImport != nullptr) {
            linearImportRetiles.fetch_add(1, std::memory_order_relaxed);
        } else {
            const auto scratchDone = WholeBufferBarrier(tiledScratch->Handle(), VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1, &scratchDone, 0, nullptr);
            for (const auto& segment : segments) {
                std::vector<VkBufferCopy> copies;
                for (const auto& [from, to] : importStores) {
                    const auto begin = std::max(from, segment.begin);
                    const auto end = std::min(to, segment.end);
                    if (begin < end) copies.push_back({begin - descriptor.baseAddress, HostImportOffset(*segment.import, begin), end - begin});
                }
                if (!copies.empty()) context.Function<PFN_vkCmdCopyBuffer>("vkCmdCopyBuffer")(commands, tiledScratch->Handle(), segment.import->buffer, static_cast<std::uint32_t>(copies.size()), copies.data());
            }
            if (!saveUnits.empty() || writeBackObserver) {
                std::vector<VkBufferCopy> saves;
                for (const auto& [from, to] : keep) saves.push_back({from - descriptor.baseAddress, from - descriptor.baseAddress, to - from});
                context.Function<PFN_vkCmdCopyBuffer>("vkCmdCopyBuffer")(commands, tiledScratch->Handle(), savedBytes->Handle(), static_cast<std::uint32_t>(saves.size()), saves.data());
            }
        }
        VkImageMemoryBarrier backToGeneral = toSource;
        backToGeneral.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        backToGeneral.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        backToGeneral.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        backToGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        const VkMemoryBarrier stored{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_HOST_READ_BIT};
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &stored, 0, nullptr, 1, &backToGeneral);
        if (batch) {
            batch->SubmitAndWait();
        } else {
            recorder->EndGpuTiming(timing, storedBytes);
            recorder->MarkShaderReadsCovered();
            const std::array stamped{std::pair{firstStored, lastStored}};
            recorder->NoteStampedWrites(stamped);
            if (drawn.drawn) noteStore(recorder->LastWriteNote(firstStored, static_cast<std::size_t>(lastStored - firstStored)));
        }
        countStorageWriteBack(storedBytes, true, drawn.drawn);
        if (profile) Profile().storageGpu += timer.lap();
        // The guest bytes now differ from `original`; other caches of the range see the write.
        forgetStored();
        // The keys go the same way as the texels: a fill recorded behind the retile when the
        // metadata is host-imported (no CPU wait for the title's key-writing kernels), else a CPU
        // store (APS5_CPU_DCC_KEYS=1 keeps the CPU store; see DccMetadata.hpp).
        traceKeyStore("layer write-back", descriptor, guestBytes);
        if (!IsDccClear(filledKeys) && uploadedKeys != DccKeys::Uncompressed && !keysReplacedByClear()) MarkDccUncompressed(context, descriptor.dccAddress, guestBytes, DccKeyCount(descriptor, guestBytes));
        uploadedKeys = DccKeys::Uncompressed;
        for (const auto& [from, to] : keep) stampStored(from, to);
        // The walk covers this surface's pages only: an adjacent image's later CPU write is stamped
        // newer than this value when its own range is collected. No CPU wrote the pages here
        // (MarkWritten made the only stamps), so the memoized collect is exact.
        settle(true);
        commitStoredSave(saveUnits, keep);
        ++Profile().storageDirectWriteBacks;
        return;
    }
    releaseReadTraps(true);
    // A surface whose memory is no longer registered (freed, or re-registered under another
    // allocation: no readable registered range contains it) has nothing to receive its results;
    // the round trip through the CPU below would store stale texels over whatever the memory
    // holds now. Its selected units are dropped instead. APS5_NO_UNREGISTERED_DROP=1 stores.
    static const bool unregisteredDrop = std::getenv("APS5_NO_UNREGISTERED_DROP") == nullptr;
    bool overhang = false;
    if (unregisteredDrop && !RegisteredReadableCovers(descriptor.baseAddress, static_cast<std::size_t>(guestBytes))) {
        const auto allocationEnd = RegisteredReadableEnd(descriptor.baseAddress);
        const auto& level = mips.front();
        const auto rowBytes = std::uint64_t{level.height} * level.pitchBytes;
        const auto lastRowTail = mips.size() == 1 && arrayLayers == 1 && !level.tail && level.tiledSize > rowBytes ? level.tiledSize - rowBytes : 0;
        const auto end = descriptor.baseAddress + guestBytes;
        if (allocationEnd > descriptor.baseAddress && end - allocationEnd <= lastRowTail) {
            auto covered = allocationEnd;
            while (covered < end) {
                const auto next = RegisteredReadableEnd(covered);
                if (next <= covered) break;
                covered = next;
            }
            overhang = covered >= end;
        }
    }
    const std::array wholeSurface{std::pair{descriptor.baseAddress, descriptor.baseAddress + guestBytes}};
    const bool registered = std::all_of(stores.begin(), stores.end(), [](const auto& range) { return RegisteredReadableCovers(range.first, static_cast<std::size_t>(range.second - range.first)); }) || RegisteredAroundUnreadable(stores) || ((leftPending || besideCpuWrites) && RegisteredAroundUnreadable(wholeSurface));
    if (unregisteredDrop && !overhang && !registered) {
        static std::atomic<int> reports{0};
        if (reports.fetch_add(1) < 4) std::fprintf(stderr, "[gpu] storage image 0x%llx+0x%llx: memory no longer registered; %zu pending ranges dropped\n", static_cast<unsigned long long>(descriptor.baseAddress), static_cast<unsigned long long>(guestBytes), stores.size());
        unregisteredDropped.fetch_add(1, std::memory_order_relaxed);
        forgetStored();
        for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
            if (layers[layer]) layerPending[layer] = false;
        }
        return;
    }
    original.resize(static_cast<std::size_t>(guestBytes));
    // The store below compares against the guest bytes, read now when `original` does not hold
    // them (a GPU clear, a dropped or kept unit). Reading them says nothing about the image: a
    // stale unit (dropped, or kept for the CPU) still differs from them, so `original` vouches for
    // the content again only where it did before, or once every unit is stored.
    Require(!unsavedOutsideWatch, unsavedCause);
    std::vector<PendingRange> under;
    auto newer = newerPendingRanges(layers, under);
    const auto* recorder = Recorder::Active();
    std::vector<bool> merged(trackedLayers, false);
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (!layers[layer]) continue;
        const auto bytes = static_cast<std::size_t>(layerBytes(layer));
        const bool written = recorder != nullptr && recorder->PendingWriteOverlaps(layerBegin(layer), bytes);
        merged[layer] = !drawn.rect && layerOriginal[layer] && (layerBeneath[layer] || (written && layerCovers[layer] < layerRecorded[layer]));
        if (merged[layer] || !(written || AnyPendingInside(layerBegin(layer), bytes, this))) continue;
        layerOriginal[layer] = false;
        if (drawn.rect) skippedLayer[layer] = true;
    }
    if (const auto hook = storeHooksForTest[static_cast<std::size_t>(StoreStep::Prepared)].load(std::memory_order_acquire)) hook(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    StoresBehind behind;
    for (const auto& range : under) {
        if (!range.held) behind.images.push_back(range.image.get());
    }
    std::vector<std::byte> beneath;
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (!merged[layer]) continue;
        beneath.resize(original.size());
        GuestMemory::ReadCommitted(layerBegin(layer), std::span(beneath).subspan(static_cast<std::size_t>(layerBegin(layer) - descriptor.baseAddress), static_cast<std::size_t>(layerBytes(layer))));
        skippedLayer[layer] = true;
    }
    const auto loadMergedAgain = [&] {
        for (std::uint32_t layer = 0; layer < trackedLayers && !leftPending; ++layer) {
            if (merged[layer]) layerGeneration[layer] = 0;
        }
        refreshGeneration();
    };
    std::vector<bool> unsaved = layerOriginal;
    unsaved.flip();
    std::transform(unsaved.begin(), unsaved.end(), merged.begin(), unsaved.begin(), std::greater<>{});
    auto needed = keep;
    for (const auto& range : under) needed.emplace_back(range.bytes.first / block * block, (range.bytes.second + block - 1) / block * block);
    std::sort(needed.begin(), needed.end());
    for (const auto& [begin, end] : unitRuns(unsaved)) {
        if (drawn.rect) {
            GuestMemory::ReadCommitted(descriptor.baseAddress + begin, std::span(original).subspan(static_cast<std::size_t>(begin), static_cast<std::size_t>(end - begin)));
            continue;
        }
        auto next = descriptor.baseAddress + begin;
        for (const auto& [from, to] : needed) {
            const auto first = std::max(next, from);
            const auto last = std::min(descriptor.baseAddress + end, to);
            if (first >= last) continue;
            GuestMemory::ReadCommitted(first, std::span(original).subspan(static_cast<std::size_t>(first - descriptor.baseAddress), static_cast<std::size_t>(last - first)));
            next = last;
        }
    }
    GuestRanges leftToGuest;
    const auto reportGuest = [&](const GuestRanges& ranges) {
        for (const auto& [from, to] : writeBackObserver ? ranges : GuestRanges{}) {
            std::vector<std::byte> seen(static_cast<std::size_t>(to - from));
            GuestMemory::CollectWatchedParts(from, seen.size());
            GuestMemory::ReadCommittedCheckedUnsynced(from, seen);
            writeBackObserver->Store(from, seen);
        }
    };
    const auto leave = [&](const GuestRanges& left) {
        keep = outsideOf(keep, left);
        spans = outsideOf(spans, left);
        for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
            const auto begin = layerBegin(layer);
            const auto end = begin + layerBytes(layer);
            if (std::any_of(left.begin(), left.end(), [&](const auto& range) { return range.first < end && range.second > begin; })) skippedLayer[layer] = true;
        }
    };
    const auto leaveWritten = [&](const GuestRanges& written) {
        const auto left = outsideOf(stores, outsideOf(stores, written));
        dropped = dropped || !left.empty();
        leave(written);
        return left;
    };
    std::span<std::byte> current;
    const auto writtenSinceWalk = [&](std::uint64_t first, std::uint64_t last) {
        if (!byPage) return GuestRanges{};
        constexpr std::uint64_t page = GuestMemory::DigestPageBytes;
        const bool wholePages = !current.empty() || !besideCpuWrites;
        const auto from = wholePages ? (first + page - 1) / page * page : first;
        const auto to = wholePages ? std::max(from, last / page * page) : last;
        GuestRanges written;
        GuestMemory::CollectWrittenBlocks(from, static_cast<std::size_t>(to - from), walked, written);
        return storedPages(written, walked);
    };
    const auto wordsAround = [&](const GuestRanges& ranges, std::size_t index) {
        constexpr std::uint64_t word = sizeof(std::uint64_t);
        const auto [from, to] = ranges[index];
        const auto before = std::max(from / word * word, index == 0 ? descriptor.baseAddress : ranges[index - 1].second);
        const auto after = std::min((to + word - 1) / word * word, index + 1 == ranges.size() ? descriptor.baseAddress + guestBytes : ranges[index + 1].first);
        return std::pair{before, after};
    };
    const auto readWordsAround = [&] {
        for (std::size_t index = 0; index < stores.size(); ++index) {
            const auto [before, after] = wordsAround(stores, index);
            for (const auto& [from, to] : {std::pair{before, stores[index].first}, std::pair{stores[index].second, after}}) {
                if (from == to) continue;
                std::array<std::byte, sizeof(std::uint64_t)> guest{};
                const auto now = std::span(guest).first(static_cast<std::size_t>(to - from));
                const auto held = std::span(original).subspan(static_cast<std::size_t>(from - descriptor.baseAddress), now.size());
                GuestMemory::ReadCommitted(from, now);
                if (std::ranges::equal(now, held)) continue;
                std::ranges::copy(now, held.begin());
                skippedLayer[static_cast<std::size_t>((from - descriptor.baseAddress) / trackedLayerBytes)] = true;
            }
        }
    };
    const auto sharedPagesChanged = [&](const GuestRanges& ranges) {
        constexpr std::uint64_t page = GuestMemory::DigestPageBytes;
        GuestRanges changed;
        for (std::size_t index = 0; index < ranges.size(); ++index) {
            const auto [from, to] = wordsAround(ranges, index);
            for (auto at = from; at < to;) {
                const auto begin = at / page * page;
                const auto stop = std::min(to, begin + page);
                const auto held = std::span<const std::byte>(original).subspan(static_cast<std::size_t>(at - descriptor.baseAddress), static_cast<std::size_t>(stop - at));
                if (stop - at < page && !GuestMemory::EqualsCommittedUnsynced(at, held)) appendRange(changed, begin, begin + page);
                at = stop;
            }
        }
        return changed;
    };
    const auto traceLeft = [&](const GuestRanges& ranges, const char* when) {
        constexpr std::uint64_t page = GuestMemory::DigestPageBytes;
        constexpr std::size_t word = sizeof(std::uint64_t);
        for (const auto& [from, to] : traceKept ? ranges : GuestRanges{}) {
            for (auto at = from; at < to;) {
                const auto stop = std::min(to, (at / page + 1) * page);
                const auto offset = static_cast<std::size_t>(at - descriptor.baseAddress);
                std::vector<std::byte> guest(static_cast<std::size_t>(stop - at));
                GuestMemory::ReadCommittedCheckedUnsynced(at, guest);
                const auto differs = [&](std::span<const std::byte> bytes) {
                    std::size_t words = 0;
                    for (std::size_t first = 0; first < guest.size(); first += word) words += std::memcmp(bytes.data() + first, original.data() + offset + first, std::min(word, guest.size() - first)) != 0 ? 1u : 0u;
                    return words;
                };
                const auto results = current.empty() ? "not copied yet" : std::to_string(differs(current.subspan(offset, guest.size()))) + " words of results given up";
                std::fprintf(stderr, "[flush] image 0x%llx+0x%llx (%ux%u, tile mode %u) leaves 0x%llx+0x%zx to the CPU %s: %zu of %zu words changed, %s\n", static_cast<unsigned long long>(descriptor.baseAddress), static_cast<unsigned long long>(guestBytes), descriptor.width, descriptor.height, static_cast<unsigned>(descriptor.tileMode), static_cast<unsigned long long>(at), guest.size(), when, differs(guest), (guest.size() + word - 1) / word, results.c_str());
                at = stop;
            }
        }
    };
    const auto storesLeft = [&] {
        const auto left = leaveWritten(writtenSinceWalk(firstStored, lastStored));
        traceLeft(left, current.empty() ? "before the GPU copy" : "after the GPU copy");
        leftToGuest.insert(leftToGuest.end(), left.begin(), left.end());
        adjacent = adjacentPendingUnchanged(firstBlock, lastBlock, under);
        std::erase_if(adjacent, [&](const Adjacent& entry) {
            const auto shared = sharedWith(entry);
            if (shared.first >= shared.second) return false;
            if (!outsideOf(outsideOf({shared}, keep), newer).empty()) return true;
            if (std::any_of(under.begin(), under.end(), [&](const PendingRange& range) { return range.partly && range.image == entry.texture && range.layer == entry.layer; })) return false;
            entry.texture->layerOriginal[entry.layer] = false;
            entry.texture->cancelStoredSave(entry.layer);
            return false;
        });
        for (const auto& range : under) {
            if (range.partly) {
                range.image->layerBeneath[range.layer] = true;
                continue;
            }
            const bool advances = std::any_of(adjacent.begin(), adjacent.end(), [&](const Adjacent& entry) { return entry.texture == range.image && entry.layer == range.layer; });
            if (!advances && !(range.held && range.image->layerPending[range.layer])) newer.push_back(range.bytes);
        }
        std::sort(newer.begin(), newer.end());
        leave(newer);
        if (!stores.empty()) return true;
        reportGuest(leftToGuest);
        forgetStored();
        loadMergedAgain();
        settle(true);
        return false;
    };
    if (!storesLeft()) return;
    readWordsAround();
    DeviceBuffer linear(context, static_cast<std::size_t>(sliceLinearBytes * arrayLayers), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    DeviceBuffer tiled(context, original.size(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    Buffer host(context, original.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    if (profile) Profile().storageAlloc += timer.lap();
    std::vector<VkBufferCopy> keptRegions;
    keptRegions.reserve(keep.size());
    for (const auto& [from, to] : keep) {
        const auto offset = from - descriptor.baseAddress;
        keptRegions.push_back({offset, offset, to - from});
        std::memcpy(host.Bytes().data() + offset, original.data() + offset, static_cast<std::size_t>(to - from));
    }
    if (profile) Profile().storageHostCopy += timer.lap();
    detiler.BeginBatch();
    CommandBatch batch(context);
    const auto commands = batch.Handle();
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    CopyBuffer(context, commands, host.Handle(), tiled.Handle(), keptRegions);
    VkImageMemoryBarrier toSource{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toSource.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    toSource.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    toSource.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    toSource.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    toSource.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSource.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toSource.image = image;
    toSource.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, descriptor.mipCount, 0, VK_REMAINING_ARRAY_LAYERS};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toSource);
    const auto regions = CopyRegions();
    context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, linear.Handle(), static_cast<std::uint32_t>(regions.size()), regions.data());
    const VkBufferMemoryBarrier toShader[] = {WholeBufferBarrier(linear.Handle(), VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT), WholeBufferBarrier(tiled.Handle(), VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT)};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 2, toShader, 0, nullptr);
    for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
        for (std::uint32_t level = 0; level < mips.size(); ++level) {
            if (!geometry.HasLayer(level, layer)) continue;
            const auto& mip = mips[level];
            detiler.Dispatch(commands, descriptor.tileMode, elementBytes, linear.Handle(), geometry.LinearLayerOffset(layer) + mip.linearOffset, tiled.Handle(), geometry.GuestOffset(layer, mip), mip, true, layer, geometry.thick, {.pipeBankXor = descriptor.pipeBankXor});
        }
    }
    const bool dumpSelected = StorageDumpSelects(descriptor) && StorageDumpReady();
    static int dumps = 0;
    std::unique_ptr<Buffer> dump;
    if (dumpSelected && dumps < 8) {
        dump = std::make_unique<Buffer>(context, static_cast<std::size_t>(mips[0].linearSize * arrayLayers), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        for (std::uint32_t layer = 0; layer < arrayLayers; ++layer) {
            if (geometry.HasLayer(0, layer)) CopyBuffer(context, commands, linear.Handle(), geometry.LinearLayerOffset(layer) + mips[0].linearOffset, dump->Handle(), layer * mips[0].linearSize, mips[0].linearSize);
        }
    }
    const auto toCopy = WholeBufferBarrier(tiled.Handle(), VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    VkImageMemoryBarrier backToGeneral = toSource;
    backToGeneral.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    backToGeneral.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    backToGeneral.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    backToGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 1, &toCopy, 1, &backToGeneral);
    CopyBuffer(context, commands, tiled.Handle(), host.Handle(), keptRegions);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
    APS5_LOG_CHARS_OUT_DEBUG("StorageTexture writeback submit");
    batch.SubmitAndWait();
    APS5_LOG_CHARS_OUT_DEBUG("StorageTexture writeback done");
    if (const auto hook = storeHooksForTest[static_cast<std::size_t>(StoreStep::RoundTrip)].load(std::memory_order_acquire)) hook(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    current = host.Bytes();
    if (!storesLeft()) return;
    std::uint64_t storedBytes = 0;
    for (const auto& [from, to] : stores) storedBytes += to - from;
    countStorageWriteBack(drawn.rect ? storedBytes : guestBytes, false, drawn.drawn);
    if (profile) Profile().storageGpu += timer.lap();
    if (dump) {
        char name[64];
        std::snprintf(name, sizeof(name), "storage_%llx_%d.raw", static_cast<unsigned long long>(descriptor.baseAddress), dumps++);
        if (std::FILE* file = std::fopen(name, "wb")) {
            const std::uint32_t header[3] = {mips[0].pitchBytes / static_cast<std::uint32_t>(elementBytes), mips[0].height, static_cast<std::uint32_t>(storageFormat)};
            std::fwrite(header, sizeof(header), 1, file);
            std::fwrite(dump->Bytes().data(), 1, dump->Bytes().size(), file);
            std::fclose(file);
        }
    }
    // Store only the kept ranges' blocks that changed, so concurrent CPU writes to untouched texels
    // survive; `original` follows for the stored layers (the others' guest bytes are unchanged).
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (!merged[layer]) continue;
        for (const auto& [from, to] : keep) {
            const auto begin = std::max(from, layerBegin(layer)) - descriptor.baseAddress;
            const auto end = std::min(to, layerBegin(layer) + layerBytes(layer)) - descriptor.baseAddress;
            for (auto at = begin; at < end; at += elementBytes) {
                const auto bytes = static_cast<std::size_t>(std::min<std::uint64_t>(elementBytes, end - at));
                if (std::memcmp(current.data() + at, original.data() + at, bytes) == 0) std::memcpy(current.data() + at, beneath.data() + at, bytes);
                std::memcpy(original.data() + at, beneath.data() + at, bytes);
            }
        }
    }
    GuestRanges pieces;
    for (const auto& [from, to] : discardedRanges.empty() ? stores : withoutDiscarded(stores)) {
        for (auto at = from; at < to; at = pieces.back().second) pieces.emplace_back(at, std::min(to, (at / block + 1) * block));
    }
    for (const auto& range : under) {
        if (range.held && range.image->layerPending[range.layer]) behind.images.push_back(range.image.get());
    }
    GuestRanges written;
    for (auto next = pieces.cbegin(); next != pieces.cend();) {
        const auto begin = next->first / block * block;
        const auto end = begin + block;
        const auto last = std::find_if(next, pieces.cend(), [&](const auto& piece) { return piece.first >= end; });
        const GuestRanges held(next, last);
        next = last;
        auto late = writtenSinceWalk(std::max(begin, firstStored), std::min(end, lastStored));
        const auto changed = sharedPagesChanged(held);
        late.insert(late.end(), changed.begin(), changed.end());
        std::sort(late.begin(), late.end());
        written.insert(written.end(), late.begin(), late.end());
        const auto stored = outsideOf(held, late);
        traceLeft(outsideOf(held, stored), "before the store of a block");
        GuestRanges refusedPages;
        for (const auto& piece : stored) {
            for (const auto& [from, to] : outsideOf({piece}, refusedPages)) {
                constexpr std::uint64_t page = GuestMemory::DigestPageBytes;
                const auto offset = static_cast<std::size_t>(from - descriptor.baseAddress);
                const auto length = static_cast<std::size_t>(to - from);
                const auto refused = GuestMemory::WriteChangedCommitted(from, current.subspan(offset, length), std::span<const std::byte>(original).subspan(offset, length));
                traceLeft(refused, "inside the store of a block");
                for (const auto& [first, stop] : refused) appendRange(refusedPages, first / page * page, (stop + page - 1) / page * page);
                for (const auto& [first, stop] : GuestMemory::CommittedRanges(from, length, true)) std::memcpy(original.data() + (first - descriptor.baseAddress), current.data() + (first - descriptor.baseAddress), static_cast<std::size_t>(stop - first));
            }
        }
        appendRanges(written, refusedPages);
        reportGuest(held);
    }
    reportGuest(leftToGuest);
    if (!written.empty()) {
        guestWroteInStore = true;
        std::sort(written.begin(), written.end());
        leaveWritten(written);
        if (stores.empty()) {
            forgetStored();
            loadMergedAgain();
            settle(false);
            return;
        }
    }
    loadMergedAgain();
    // The texels now hold the whole image, so later reads must see them rather than a fast clear
    // (the keys may be host-imported although the texels were not: then a recorded fill, else a CPU store).
    traceKeyStore("cpu write-back", descriptor, guestBytes);
    if (!IsDccClear(filledKeys) && uploadedKeys != DccKeys::Uncompressed && !keysReplacedByClear()) MarkDccUncompressed(context, descriptor.dccAddress, guestBytes, DccKeyCount(descriptor, guestBytes));
    uploadedKeys = DccKeys::Uncompressed;
    // The store above is the only write to these pages, so `original` is current at a fresh
    // generation, unless blocks were kept for the CPU: then the image is stale there.
    for (std::uint32_t layer = 0; layer < trackedLayers; ++layer) {
        if (!layers[layer]) continue;
        layerOriginal[layer] = !skippedLayer[layer] || (merged[layer] && leftPending);
        cancelStoredSave(layer);
    }
    // As in the GPU-direct path, but the store's memcpy dirtied this surface's pages in the write
    // watch: a memoized collect would leave them for the next walk to stamp newer than this value
    // (the shared edge block included, undoing the advance), so the walk is made here and
    // consumes them.
    if (const auto hook = storeHooksForTest[static_cast<std::size_t>(StoreStep::Stored)].load(std::memory_order_acquire)) hook(descriptor.baseAddress, static_cast<std::size_t>(guestBytes));
    if (writeBackObserver) GuestMemory::CollectWatchedParts(firstStored, static_cast<std::size_t>(lastStored - firstStored));
    settle(false);
    if (profile) Profile().storageStore += timer.lap();
}

StorageTexture::~StorageTexture() {
    {
        auto& live = Live();
        std::lock_guard lock(live.mutex);
        if (std::erase(live.textures, this) != 0) {
            live.budgetBytes.fetch_sub(BudgetBytes(), std::memory_order_relaxed);
            countLiveHeapBytes(live, context.device, MemoryHeap(), BudgetBytes(), false);
            for (const auto& [key, copy] : sampleZeroColors) {
                live.budgetBytes.fetch_sub(copy->Memory().Size(), std::memory_order_relaxed);
                countLiveHeapBytes(live, context.device, allocationHeap(context, copy->Memory()), copy->Memory().Size(), false);
            }
        }
    }
    // Cache eviction flushes first; anything still pending here is being torn down with the device.
    {
        auto& pending = Pending();
        std::lock_guard lock(pending.mutex);
        forgetDrawn();
        if (dirty) {
            dirty = false;
            pending.textures.remove(this);
            BumpPendingSerial();
            if (NoteResultWarning(ResultWarning::ImageDestroyedWithResults) < 4) std::fprintf(stderr, "[gpu] storage image 0x%llx destroyed with GPU results pending\n", static_cast<unsigned long long>(descriptor.baseAddress));
        }
    }
    release();
}

void StorageTexture::release() noexcept {
    for (const auto& [mip, extra] : extraViews) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, extra, nullptr);
    extraViews.clear();
    for (const auto& [mip, extra] : firstLayerViews) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, extra, nullptr);
    firstLayerViews.clear();
    for (const auto& [mip, layered] : layeredViews) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, layered, nullptr);
    layeredViews.clear();
    for (const auto& [key, atomic] : atomicViews) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, atomic, nullptr);
    atomicViews.clear();
    for (const auto& [key, uint] : uintViews) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, uint, nullptr);
    uintViews.clear();
    for (const auto& [key, typed] : typedViews) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, typed, nullptr);
    typedViews.clear();
    if (elementView) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, elementView, nullptr);
    elementView = VK_NULL_HANDLE;
    for (const auto& [key, element] : elementLayerViews) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, element, nullptr);
    elementLayerViews.clear();
    for (const auto& [format, attachment] : attachmentViews) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, attachment, nullptr);
    attachmentViews.clear();
    sampleZeroColors.clear();
    if (proxyView) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, proxyView, nullptr);
    if (proxyImage) context.Function<PFN_vkDestroyImage>("vkDestroyImage")(context.device, proxyImage, nullptr);
    proxyAllocation.Reset();
    if (view) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, view, nullptr);
    if (image) context.Function<PFN_vkDestroyImage>("vkDestroyImage")(context.device, image, nullptr);
    imageAllocation.Reset();
}

std::uint64_t StorageTexture::GuestBytes() const {
    return guestBytes;
}

std::uint64_t StorageTexture::BudgetBytes() const {
    return std::max<std::uint64_t>(AllocationBytes(), GuestBytes());
}

std::uint64_t StorageTexture::SampleZeroBytes() const {
    std::lock_guard lock(Live().mutex);
    std::uint64_t bytes = 0;
    for (const auto& [key, copy] : sampleZeroColors) bytes += copy->Memory().Size();
    return bytes;
}

VkImageView StorageTexture::View() const {
    return view;
}

}
