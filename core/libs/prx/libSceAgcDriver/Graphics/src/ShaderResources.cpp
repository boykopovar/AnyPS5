#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureService.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libSceAgcDriver/Execution/include/CaptureTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/HostStall.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/ThinDraw.hpp"
#include "prx/libSceAgcDriver/Execution/include/ThreadScratch.hpp"
#include "ThreadOwned.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PlaceholderImages.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DescriptorValidation.hpp"
#include "prx/libSceAgcDriver/Graphics/include/EpochProofCounters.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BufferPool.hpp"
#include "prx/libSceAgcDriver/Graphics/include/InlineList.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MemoryAccounting.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ParallelCompare.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BindlessTable.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include <algorithm>
#include <atomic>
#include <bit>
#include <memory>
#include <mutex>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <functional>
#include <stdexcept>
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PageDigest.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Optimization/include/Optimization/ShaderStageInputInfo.hpp"
#include "RdnaDecoder/include/RdnaDecoder/RdnaDescriptorFormat.hpp"
#include "RdnaDecoder/include/RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "IntermediateRepresentation/IrMetadata/ShaderStage.hpp"
#include "ImageTableAbi.hpp"
#include <cstring>
#include <limits>
#include <list>
#include <map>
#include <new>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <x86intrin.h>
#include "prx/libc/include/GuestAllocations.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#ifdef _WIN32
#include "prx/libSceAgcDriver/Execution/include/HostMemorySplit.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <windows.h>
#endif

namespace AgcDriver::Graphics {
namespace {

bool dynamicDrawBuffers() {
    static const bool enabled = std::getenv("APS5_DYNAMIC_DRAW_SETS") != nullptr;
    return enabled;
}

constexpr std::array<std::uint32_t, 32> ZeroDynamicOffsets{};

template <typename Descriptions, typename TypeOf>
bool makeBuffersDynamic(const Context& context, bool updateAfterBind, Descriptions& descriptions, TypeOf typeOf) {
    if (!dynamicDrawBuffers() || updateAfterBind) return false;
    std::uint64_t storage = 0;
    for (auto& item : descriptions) {
        if (typeOf(item).descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) storage += typeOf(item).descriptorCount;
    }
    if (storage == 0 || storage > context.limits.maxDescriptorSetStorageBuffersDynamic || storage > ZeroDynamicOffsets.size()) return false;
    for (auto& item : descriptions) {
        if (typeOf(item).descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) typeOf(item).descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
    }
    return true;
}

bool bufferDescriptor(VkDescriptorType type) {
    return type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER || type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
}


bool overlap(std::uint64_t first, std::size_t firstSize, std::uint64_t second, std::size_t secondSize) {
    return first < second + secondSize && second < first + firstSize;
}

bool registeredImageViewsCurrent(std::span<const ShaderRecompiler::RegisteredImageView> views) {
    if (views.empty()) return true;
    std::vector<std::uintptr_t> addresses;
    addresses.reserve(views.size());
    for (const auto& view : views) addresses.push_back(static_cast<std::uintptr_t>(view.address));
    std::vector<std::shared_ptr<const GuestAllocations::Range>> ranges(views.size());
    GuestAllocations::GuestAllocationsLookupEach_nid_postfix(addresses.data(), addresses.size(), ranges.data());
    for (std::size_t index = 0; index < views.size(); ++index) {
        const auto& view = views[index];
        const auto& range = ranges[index];
        if (view.hasRange != (range != nullptr)) return false;
        if (range != nullptr && (range->address != view.rangeAddress || range->bytes != view.rangeBytes || range->allocationAddress != view.allocationAddress || range->allocationBytes != view.allocationBytes || range->backingSerial != view.backingSerial || range->readable != view.readable || range->writable != view.writable || range->gpu != view.gpu)) return false;
    }
    return true;
}

VkComponentSwizzle ComponentSwizzleFor(std::uint8_t dstSel) {
    switch (dstSel) {
        case 0: return VK_COMPONENT_SWIZZLE_ZERO;
        case 1: return VK_COMPONENT_SWIZZLE_ONE;
        case 4: return VK_COMPONENT_SWIZZLE_R;
        case 5: return VK_COMPONENT_SWIZZLE_G;
        case 6: return VK_COMPONENT_SWIZZLE_B;
        case 7: return VK_COMPONENT_SWIZZLE_A;
        default: throw std::runtime_error("AGC graphics: guest texture descriptor has an invalid destination channel selector " + std::to_string(dstSel));
    }
}

VkComponentMapping ViewComponents(const GuestTextureResource& resource) {
    if (IsConvertedTextureFormat(resource.format) && !IsRepackedTextureFormat(resource.format) && resource.format != static_cast<std::uint32_t>(ShaderRecompiler::IrBufferFormat::Format11_11_10Float)) return {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A};
    if (resource.dimension == TextureDimension::k2DMsaa && resource.format == static_cast<std::uint32_t>(ShaderRecompiler::IrBufferFormat::Format10_11_11Float)) return {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A};
    const auto channel = [&](std::uint8_t dstSel) { return TextureComponentChannel(resource.format, ComponentSwizzleFor(dstSel)); };
    return {channel(resource.dstSelX), channel(resource.dstSelY), channel(resource.dstSelZ), channel(resource.dstSelW)};
}

// Sampled textures are reused across draws and dispatches while their guest bytes are unchanged; a
// byte copy of the guest surface validates each reuse, so CPU or GPU writes to it force a re-upload.
// The key is everything a lookup matches: the device, the eight descriptor words and the swizzle.
struct AllocationIdentity {
    std::uint64_t rangeAddress = 0;
    std::uint64_t rangeBytes = 0;
    std::uint64_t allocationAddress = 0;
    std::uint64_t allocationBytes = 0;
    std::uint64_t backingSerial = 0;
    std::uint32_t flags = 0;
    bool operator==(const AllocationIdentity&) const = default;
};

AllocationIdentity LookupAllocationIdentity(std::uintptr_t address) {
    const auto range = GuestAllocations::GuestAllocationsLookup_nid_postfix(address, false);
    if (range == nullptr) return {};
    return {range->address, range->bytes, range->allocationAddress, range->allocationBytes, range->backingSerial, (range->readable ? 1u : 0u) | (range->writable ? 2u : 0u) | (range->gpu ? 4u : 0u)};
}

struct AllocationIdentityMemo {
    std::uintptr_t address = 0;
    std::uint64_t generation = 0;
    bool valid = false;
    AllocationIdentity identity;
};

constexpr std::size_t AllocationIdentitySlots = 4096;
struct AllocationIdentityTag {};

AllocationIdentity ImageAllocationIdentity(std::span<const std::uint32_t> words) {
    const auto address = TextureResourceAllocationAddress(words);
    if (!address) return {};
    const auto key = static_cast<std::uintptr_t>(*address);
    const auto generation = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
    auto& memos = HostThreadLocal<std::unique_ptr<std::array<AllocationIdentityMemo, AllocationIdentitySlots>>, AllocationIdentityTag>();
    if (memos == nullptr) memos = std::make_unique<std::array<AllocationIdentityMemo, AllocationIdentitySlots>>();
    auto& memo = (*memos)[((static_cast<std::uint64_t>(key) * 0x9e3779b97f4a7c15ull) >> 32u) % AllocationIdentitySlots];
    if (memo.valid && memo.address == key && memo.generation == generation) return memo.identity;
    memo.identity = LookupAllocationIdentity(key);
    memo.address = key;
    memo.generation = generation;
    memo.valid = true;
    return memo.identity;
}

struct TextureKey {
    VkDevice device;
    std::array<std::uint32_t, 8> words;
    std::array<std::uint32_t, 4> components;
    bool depthCompare = false;
    bool tableViewClamp = false;
    bool unormView = false;
    AllocationIdentity allocation;
    bool operator==(const TextureKey&) const = default;
};

std::uint64_t hashWords(std::uint64_t hash, const std::uint32_t* words, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) hash = (hash ^ words[i]) * 1099511628211ull;
    return hash;
}

struct TextureKeyHash {
    std::size_t operator()(const TextureKey& key) const noexcept {
        auto hash = 14695981039346656037ull ^ reinterpret_cast<std::uintptr_t>(key.device);
        hash = hashWords(hash, key.words.data(), key.words.size()) ^ static_cast<std::uint64_t>(key.depthCompare) ^ (static_cast<std::uint64_t>(key.tableViewClamp) << 1u) ^ (static_cast<std::uint64_t>(key.unormView) << 2u);
        for (const auto value : {key.allocation.rangeAddress, key.allocation.rangeBytes, key.allocation.allocationAddress, key.allocation.allocationBytes, key.allocation.backingSerial, static_cast<std::uint64_t>(key.allocation.flags)}) hash = (hash ^ value) * 1099511628211ull;
        return static_cast<std::size_t>(hashWords(hash, key.components.data(), key.components.size()));
    }
};

TextureKey MakeTextureKey(VkDevice device, std::span<const std::uint32_t> words, VkComponentMapping components, bool depthCompare = false, bool tableViewClamp = false, bool unormView = false) {
    TextureKey key{device, {}, {static_cast<std::uint32_t>(components.r), static_cast<std::uint32_t>(components.g), static_cast<std::uint32_t>(components.b), static_cast<std::uint32_t>(components.a)}};
    key.depthCompare = depthCompare;
    key.tableViewClamp = tableViewClamp;
    key.unormView = unormView;
    key.allocation = ImageAllocationIdentity(words);
    std::copy(words.begin(), words.end(), key.words.begin());
    key.words[5] &= ~((0xfffu << 8u) | (1u << 25u));
    key.words[6] &= ~0xffu;
    ClearIgnoredTextureFields(key.words);
    return key;
}

struct CommittedSlabs {
    std::vector<std::uint32_t> slabs;
    std::uint64_t slabBytes = 0;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    bool operator==(const CommittedSlabs& other) const { return slabs == other.slabs && slabBytes == other.slabBytes; }
};

struct CachedTexture {
    TextureKey key;
    std::uint64_t address;
    std::vector<std::byte> bytes;
    std::shared_ptr<Texture> texture;
    // A fast-cleared surface is cached as its clear texels; it stays valid while the keys are unchanged.
    DccKeys keys = DccKeys::Uncompressed;
    // Write generation the snapshot is known current at (see GuestMemory::CollectWrites).
    std::uint64_t generation = 0;
    // A texture viewing a storage image on the GPU has no snapshot; it stays valid while that image
    // is still its surface's cached image and nothing wrote the guest memory since it matched.
    std::shared_ptr<StorageTexture> source;
    std::uint64_t sourceVersion = 0;
    std::uint64_t accounted = 0;
    std::uint64_t present = 0;
    std::chrono::steady_clock::time_point used{};
    std::optional<std::vector<std::pair<std::uint64_t, std::uint64_t>>> committed;
    // The untrackedKey the snapshot was last read or compared equal at, for a surface outside the
    // write watch; zero when none was taken.
    std::array<std::uint64_t, 4> untracked{};
    std::uint64_t surfaceBytes = 0;
    std::optional<CommittedSlabs> slabs;
    GuestMemory::DigestMemo digestMemo;
    std::uint64_t serial = 0;
};

// Entries in use order (front = most recent) with a hash index by key: a lookup is O(1) and the
// eviction takes the back. APS5_NO_TEXTURE_HASH=1 finds entries by scanning the list (the index is
// still kept), the linear lookup of before.
enum class SampledPressure { Healthy, Observed, Floor, Reclaiming };

struct TextureCache {
    AgcDriver::Mutex mutex;
    std::list<CachedTexture> entries;
    std::unordered_map<TextureKey, std::list<CachedTexture>::iterator, TextureKeyHash> index;
    std::unordered_multimap<const StorageTexture*, std::list<CachedTexture>::iterator> views;
    std::vector<std::pair<std::vector<std::byte>, std::uint64_t>> spare;
    std::uint64_t spareBytes = 0;
    std::uint64_t bytes = 0;
    std::size_t passed = 0;
    std::chrono::steady_clock::time_point passedSince{};
    std::uint64_t firstUsesPresent = 0;
    std::unordered_set<TextureKey, TextureKeyHash> firstUses;
    struct Counts {
        std::uint64_t inserted = 0;
        std::uint64_t uncached = 0;
        std::uint64_t evicted = 0;
        std::uint64_t passed = 0;
        std::uint64_t stale = 0;
        std::uint64_t reclaimed = 0;
        std::uint64_t reclaimedBytes = 0;
    } counts;
    std::chrono::steady_clock::time_point countsReported = std::chrono::steady_clock::now();
    VkPhysicalDevice budgetPhysical = VK_NULL_HANDLE;
    VkDevice budgetDevice = VK_NULL_HANDLE;
    SampledPressure sampledPressure = SampledPressure::Healthy;
    std::optional<std::uint32_t> budgetHeap;
    std::uint64_t sampledReclaimCredit = 0;
    std::uint64_t sampledReclaimBudget = 0;
    std::uint64_t sampledReclaimCharge = 0;
    std::uint64_t hostAdmissionBudget = std::numeric_limits<std::uint64_t>::max();
    std::chrono::steady_clock::time_point budgetRead{};
    std::uint64_t budget = 0;
    std::uint64_t reportedBudget = 0;
    std::uint64_t reportedStorage = 0;
    std::chrono::steady_clock::time_point reportedAt{};
    std::uint64_t erasures = 0;
};

TextureCache& Textures() {
    static TextureCache cache;
    return cache;
}

thread_local unsigned sampledCacheHeld = 0;
thread_local unsigned storageCacheHeld = 0;
thread_local unsigned sampledCacheReclaimable = 0;
thread_local unsigned storageCacheReclaimable = 0;

struct CacheHold {
    unsigned& depth;
    explicit CacheHold(unsigned& depth) : depth(depth) { ++depth; }
    ~CacheHold() { --depth; }
    CacheHold(const CacheHold&) = delete;
    CacheHold& operator=(const CacheHold&) = delete;
};

struct UncachedImages {
    AgcDriver::Mutex mutex;
    std::vector<std::weak_ptr<StorageTexture>> images;
    std::atomic<bool> any{false};
};

UncachedImages& Uncached() {
    static UncachedImages uncached;
    return uncached;
}

std::atomic<std::uint64_t> textureReleases{0};

void noteUncached(const std::shared_ptr<StorageTexture>& image) {
    textureReleases.fetch_add(1, std::memory_order_release);
    auto& uncached = Uncached();
    std::lock_guard lock(uncached.mutex);
    uncached.images.push_back(image);
    uncached.any.store(true, std::memory_order_release);
}

std::atomic<bool>& TexturesReleased() {
    static std::atomic<bool> released{false};
    return released;
}

enum IndexCount : std::size_t { IndexAccepted, IndexPartial, IndexFallback, IndexBumped, IndexLookedUp, IndexRebound, IndexCompared, IndexBuilds, IndexCountCount };

std::array<std::atomic<std::uint64_t>, IndexCountCount>& IndexCounts() {
    static std::array<std::atomic<std::uint64_t>, IndexCountCount> counts{};
    return counts;
}

void countIndex(IndexCount which, std::uint64_t amount = 1) {
    IndexCounts()[which].fetch_add(amount, std::memory_order_relaxed);
}

void markReleased(const std::shared_ptr<Texture>& texture) {
    texture->MarkReleased();
    textureReleases.fetch_add(1, std::memory_order_release);
    TexturesReleased().store(true, std::memory_order_release);
}

void noteReleased(const std::shared_ptr<Texture>& texture, std::uint64_t address) {
    markReleased(texture);
    GuestMemory::NoteTextureReleased(address);
}

bool SamplerCacheDisabled() {
    static const bool disabled = std::getenv("APS5_NO_SAMPLER_CACHE") != nullptr;
    return disabled;
}

bool TextureHashEnabled() {
    static const bool disabled = std::getenv("APS5_NO_TEXTURE_HASH") != nullptr;
    return !disabled;
}

std::list<CachedTexture>::iterator findTexture(TextureCache& cache, const TextureKey& key) {
    if (TextureHashEnabled()) {
        const auto found = cache.index.find(key);
        return found == cache.index.end() ? cache.entries.end() : found->second;
    }
    for (auto it = cache.entries.begin(); it != cache.entries.end(); ++it) {
        if (it->key == key) return it;
    }
    return cache.entries.end();
}

void eraseTexture(TextureCache& cache, std::list<CachedTexture>::iterator it) {
    cache.bytes -= it->accounted;
    if (it->source != nullptr) {
        for (auto [view, last] = cache.views.equal_range(it->source.get()); view != last; ++view) {
            if (view->second == it) {
                cache.views.erase(view);
                break;
            }
        }
    }
    if (it->accounted != 0 && it->texture.use_count() > 1) noteReleased(it->texture, it->address);
    cache.index.erase(it->key);
    cache.entries.erase(it);
    ++cache.erasures;
    OverBudgetReclaimScope::Invalidate();
}

void dropUncachedViews(TextureCache& cache) {
    auto& uncached = Uncached();
    if (!uncached.any.load(std::memory_order_acquire)) return;
    std::vector<std::weak_ptr<StorageTexture>> images;
    {
        std::lock_guard lock(uncached.mutex);
        images.swap(uncached.images);
        uncached.any.store(false, std::memory_order_release);
    }
    for (const auto& weak : images) {
        const auto image = weak.lock();
        if (image == nullptr) continue;
        for (auto view = cache.views.find(image.get()); view != cache.views.end(); view = cache.views.find(image.get())) eraseTexture(cache, view->second);
    }
}

// Moves an entry to the front (most recently used).
void touchTexture(TextureCache& cache, std::list<CachedTexture>::iterator it) {
    cache.entries.splice(cache.entries.begin(), cache.entries, it);
    it->present = Recorder::Presents();
    it->used = std::chrono::steady_clock::now();
}

std::chrono::milliseconds recentUse() {
    static const auto recent = [] {
        const char* text = std::getenv("APS5_TEXTURE_RECENT_USE_MS");
        return std::chrono::milliseconds(text != nullptr && *text != '\0' ? std::strtoull(text, nullptr, 10) : 10000u);
    }();
    return recent;
}

constexpr std::uint64_t SpareSnapshotBytes = 256ull << 20;

void expireSpareSnapshots(TextureCache& cache, std::uint64_t present) {
    while (!cache.spare.empty() && present - cache.spare.front().second > SpareSnapshotPresents) {
        cache.spareBytes -= cache.spare.front().first.size();
        cache.spare.erase(cache.spare.begin());
    }
}

void parkSnapshot(TextureCache& cache, std::vector<std::byte>& bytes) {
    const auto size = bytes.size();
    if (size == 0) return;
    const auto present = Recorder::Presents();
    expireSpareSnapshots(cache, present);
    while (!cache.spare.empty() && cache.spareBytes + size > SpareSnapshotBytes) {
        cache.spareBytes -= cache.spare.front().first.size();
        cache.spare.erase(cache.spare.begin());
    }
    if (cache.spareBytes + size <= SpareSnapshotBytes) {
        cache.spareBytes += size;
        cache.spare.emplace_back(std::move(bytes), present);
    }
    bytes = std::vector<std::byte>{};
}

std::vector<std::byte> spareSnapshot(TextureCache& cache, std::size_t bytes) {
    expireSpareSnapshots(cache, Recorder::Presents());
    for (auto spare = cache.spare.begin(); spare != cache.spare.end(); ++spare) {
        if (spare->first.size() != bytes) continue;
        cache.spareBytes -= bytes;
        std::vector<std::byte> taken = std::move(spare->first);
        cache.spare.erase(spare);
        return taken;
    }
    return {};
}

bool admitTexture(TextureCache& cache, const TextureKey& key, std::uint64_t incoming, std::uint64_t budget) {
    if (cache.bytes + incoming <= budget) return true;
    const auto now = std::chrono::steady_clock::now();
    if (now - cache.passedSince >= std::chrono::seconds(1)) {
        cache.passed = 0;
        cache.passedSince = now;
    }
    const auto recent = recentUse();
    const auto present = Recorder::Presents();
    if (cache.firstUsesPresent != present) {
        cache.firstUses.clear();
        cache.firstUsesPresent = present;
    }
    const bool scan = incoming != 0 && present != 0;
    const bool firstUse = scan && !cache.firstUses.contains(key);
    const auto ceiling = budget + budget / 4u;
    while (!cache.entries.empty() && cache.bytes + incoming > budget) {
        const auto back = std::prev(cache.entries.end());
        if (const auto kept = back->texture->LastKept(); kept.used > back->used) {
            cache.entries.splice(cache.entries.begin(), cache.entries, back);
            back->present = std::max(back->present, kept.present);
            back->used = kept.used;
            continue;
        }
        const bool over = cache.bytes + incoming > ceiling;
        const bool inFrame = firstUse ? back->present + 1u >= present : back->present == present;
        if (scan && !over && inFrame && (recent.count() == 0 || now - back->used < recent)) {
            cache.firstUses.insert(key);
            ++cache.counts.uncached;
            return false;
        }
        const bool keep = back->accounted == 0 || (!over && back->texture.use_count() > 1);
        if (keep && cache.passed < cache.entries.size()) {
            cache.entries.splice(cache.entries.begin(), cache.entries, back);
            ++cache.passed;
            ++cache.counts.passed;
        } else if (keep && !over) {
            break;
        } else {
            eraseTexture(cache, back);
            ++cache.counts.evicted;
        }
    }
    return true;
}

struct SnapshotsHeld {
    std::size_t copyEntries = 0;
    std::uint64_t copyBytes = 0;
    std::size_t digestEntries = 0;
    std::uint64_t digestBytes = 0;
};

SnapshotsHeld snapshotsHeld(const TextureCache& cache) {
    SnapshotsHeld held;
    for (const auto& entry : cache.entries) {
        held.copyEntries += entry.bytes.capacity() != 0 ? 1u : 0u;
        held.copyBytes += entry.bytes.capacity();
        held.digestEntries += entry.digestMemo.Digests().capacity() != 0 ? 1u : 0u;
        held.digestBytes += entry.digestMemo.Digests().capacity() * sizeof(std::uint64_t);
    }
    return held;
}

void reportCacheCounts(TextureCache& cache, std::uint64_t budget) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile) return;
    const auto now = std::chrono::steady_clock::now();
    if (now - cache.countsReported < std::chrono::seconds(10)) return;
    cache.countsReported = now;
    const auto held = snapshotsHeld(cache);
    const auto counts = std::exchange(cache.counts, {});
    AgcDriver::ProfilePrint_nid_no_patch("[texture-cache] (10 s): %llu textures cached, %llu used uncached (first use this frame with the least recently used entry used this frame or the last, or a later use with it used this frame), %llu evicted, %llu idle ones (%llu MiB) released for storage images of the last two presents, %llu held ones passed over, %llu found changed; %llu MiB in %zu entries, budget %llu MiB, frame %llu; host copies of guest bytes kept to compare: %llu MiB in %llu entries + %llu MiB spare, %llu more entries keep %llu KiB of page digests instead (none in the budget)\n", static_cast<unsigned long long>(counts.inserted), static_cast<unsigned long long>(counts.uncached), static_cast<unsigned long long>(counts.evicted), static_cast<unsigned long long>(counts.reclaimed), static_cast<unsigned long long>(counts.reclaimedBytes >> 20u), static_cast<unsigned long long>(counts.passed), static_cast<unsigned long long>(counts.stale), static_cast<unsigned long long>(cache.bytes >> 20u), cache.entries.size(), static_cast<unsigned long long>(budget >> 20u), static_cast<unsigned long long>(Recorder::Presents()), static_cast<unsigned long long>(held.copyBytes >> 20u), static_cast<unsigned long long>(held.copyEntries), static_cast<unsigned long long>(cache.spareBytes >> 20u), static_cast<unsigned long long>(held.digestEntries), static_cast<unsigned long long>(held.digestBytes >> 10u));
}

struct ImageMemoEntry {
    VkDevice device = VK_NULL_HANDLE;
    std::array<std::uint32_t, 8> words{};
    GuestTextureResource resource{};
    std::uint64_t guestBytes = 0;
    AllocationIdentity allocation;
    VkComponentMapping components{};
    bool hasEntry = false;
    std::list<CachedTexture>::iterator entry{};
    std::uint64_t erasures = 0;
};

constexpr std::size_t ImageMemoSlots = 1024;
struct ImageMemoTag {};

ImageMemoEntry& imageMemoSlot(std::span<const std::uint32_t> words) {
    auto& imageMemo = HostThreadLocal<std::unique_ptr<std::array<ImageMemoEntry, ImageMemoSlots>>, ImageMemoTag>();
    if (imageMemo == nullptr) imageMemo = std::make_unique<std::array<ImageMemoEntry, ImageMemoSlots>>();
    const auto hash = hashWords(14695981039346656037ull, words.data(), words.size());
    return (*imageMemo)[(hash ^ (hash >> 29u)) % ImageMemoSlots];
}

struct SampledKeyProofEntry {
    std::uint64_t dccAddress = 0;
    std::uint64_t guestBytes = 0;
    std::uint32_t format = 0;
    bool dccAlphaOnMsb = false;
    DccKeyProof proof;
};

constexpr std::size_t SampledKeyProofSlots = 1024;
struct SampledKeyProofTag {};

SampledKeyProofEntry& sampledKeyProofSlot(std::uint64_t dccAddress, std::uint64_t guestBytes, std::uint32_t format, bool dccAlphaOnMsb) {
    auto& proofs = HostThreadLocal<std::unique_ptr<std::array<SampledKeyProofEntry, SampledKeyProofSlots>>, SampledKeyProofTag>();
    if (proofs == nullptr) proofs = std::make_unique<std::array<SampledKeyProofEntry, SampledKeyProofSlots>>();
    const auto hash = dccAddress ^ (guestBytes * 0x9e3779b97f4a7c15ull) ^ (static_cast<std::uint64_t>(format) << 32u) ^ (dccAlphaOnMsb ? 0x94d049bb133111ebull : 0ull);
    return (*proofs)[(hash ^ (hash >> 29u)) % SampledKeyProofSlots];
}

DccKeys provedSampledKeys(const GuestTextureResource& resource, std::uint64_t guestBytes) {
    auto& memo = sampledKeyProofSlot(resource.dccAddress, guestBytes, resource.format, resource.dccAlphaOnMsb);
    if (memo.dccAddress != resource.dccAddress || memo.guestBytes != guestBytes || memo.format != resource.format || memo.dccAlphaOnMsb != resource.dccAlphaOnMsb) {
        memo.dccAddress = resource.dccAddress;
        memo.guestBytes = guestBytes;
        memo.format = resource.format;
        memo.dccAlphaOnMsb = resource.dccAlphaOnMsb;
        memo.proof = {};
    }
    return ProvedClearKeys(resource, guestBytes, memo.proof);
}

struct VariantKeyProofTag {};

DccKeys provedVariantKeys(std::uint64_t dccAddress, std::uint64_t guestBytes) {
    auto& proofs = HostThreadLocal<std::unique_ptr<std::array<DccRangeProof, SampledKeyProofSlots>>, VariantKeyProofTag>();
    if (proofs == nullptr) proofs = std::make_unique<std::array<DccRangeProof, SampledKeyProofSlots>>();
    const auto hash = dccAddress ^ (guestBytes * 0x9e3779b97f4a7c15ull);
    return ProvedCurrentDccKeys(dccAddress, guestBytes, (*proofs)[(hash ^ (hash >> 29u)) % SampledKeyProofSlots]);
}

void noteVariantKeySpan(std::vector<VariantKeySpan>& spans, const VariantKeySpan& span) {
    if (span.bytes == 0) return;
    const auto held = std::find_if(spans.begin(), spans.end(), [&](const VariantKeySpan& entry) {
        return entry.dccAddress == span.dccAddress && entry.keys == span.keys && entry.requireSameKeys == span.requireSameKeys && (!span.requireSameKeys || entry.bytes == span.bytes);
    });
    if (held == spans.end()) spans.push_back(span);
    else held->bytes = std::max(held->bytes, span.bytes);
}

bool keySpansHold(std::span<const VariantKeySpan> spans) {
    return std::all_of(spans.begin(), spans.end(), [](const VariantKeySpan& span) { return provedVariantKeys(span.dccAddress, span.bytes) == span.keys; });
}

void noteVariantWrite(std::vector<VariantWrite>& writes, const VariantWrite& record) {
    if (std::none_of(writes.begin(), writes.end(), [&](const VariantWrite& write) { return write.base == record.base; })) writes.push_back(record);
}

bool sameWriteExtent(const std::optional<StorageTexture::WriteRecord>& left, const std::optional<StorageTexture::WriteRecord>& right) {
    if (!left || !right) return left.has_value() == right.has_value();
    return left->width == right->width && left->height == right->height && left->tileMode == right->tileMode && left->dimension == right->dimension && BytesPerElement(left->format) == BytesPerElement(right->format);
}

bool writeExtentsHold(std::span<const VariantWrite> writes) {
    return std::all_of(writes.begin(), writes.end(), [](const VariantWrite& write) { return sameWriteExtent(StorageTexture::LastWrite(write.base), write.write); });
}

const ImageMemoEntry& decodedImage(VkDevice device, std::span<const std::uint32_t> words) {
    auto& slot = imageMemoSlot(words);
    const auto allocation = ImageAllocationIdentity(words);
    if (slot.device == device && slot.allocation == allocation && std::equal(words.begin(), words.end(), slot.words.begin())) return slot;
    slot.device = VK_NULL_HANDLE;
    slot.resource = DecodeTextureResource(words);
    slot.guestBytes = SurfaceGuestBytes(slot.resource);
    slot.allocation = allocation;
    slot.components = ViewComponents(slot.resource);
    std::copy(words.begin(), words.end(), slot.words.begin());
    slot.hasEntry = false;
    slot.device = device;
    return slot;
}

std::list<CachedTexture>::iterator findSampledEntry(TextureCache& cache, VkDevice device, const std::array<std::uint32_t, 8>& words, VkComponentMapping components) {
    auto& slot = imageMemoSlot(words);
    const bool same = slot.device == device && slot.allocation == ImageAllocationIdentity(words) && slot.words == words && slot.components.r == components.r && slot.components.g == components.g && slot.components.b == components.b && slot.components.a == components.a;
    if (same && slot.hasEntry && slot.erasures == cache.erasures) return slot.entry;
    const auto it = findTexture(cache, MakeTextureKey(device, words, components));
    if (same) {
        slot.hasEntry = it != cache.entries.end();
        slot.entry = it;
        slot.erasures = cache.erasures;
    }
    return it;
}

// APS5_PROFILE_DRAW: what the sampled-texture and storage-image lookups did, printed as [textures]
// every 10 s (cumulative). Storage-sourced sampled textures need no CPU read; snapshots do, and a
// pending read is a snapshot compare or read made while recorded work still wrote the surface (the
// flush hook may find that work already signaled, so this bounds the hook syncs from above; the
// [hooksync] line attributes the actual waits).
struct TextureCounters {
    std::atomic<std::uint64_t> fromStorage{0};
    std::atomic<std::uint64_t> snapshots{0};
    std::atomic<std::uint64_t> cleared{0};
    std::atomic<std::uint64_t> imported{0};
    std::atomic<std::uint64_t> pendingReads{0};
    std::atomic<std::uint64_t> storageFallbacks{0};
    std::atomic<std::uint64_t> records{0};
    std::atomic<std::uint64_t> fastHits{0};
    std::atomic<std::uint64_t> fastMisses{0};
    std::atomic<std::uint64_t> storageHits{0};
    std::atomic<std::uint64_t> storageCreated{0};
    // Storage images a Revalidate refreshed directly instead of through the lookups (T1, see
    // ShaderResources::refreshOwnObjects).
    std::atomic<std::uint64_t> ownRefreshes{0};
    std::atomic<std::uint64_t> tablesReused{0};
    std::atomic<std::uint64_t> tableEntryMemoHits{0};
    std::atomic<std::uint64_t> tablesReplayed{0};
    std::atomic<std::uint64_t> tablesResolved{0};
    std::atomic<std::uint64_t> tableWritesKept{0};
    std::atomic<std::uint64_t> tableWritesMade{0};
    std::atomic<std::uint64_t> variantSurfaces{0};
    std::atomic<std::uint64_t> variantSubstituted{0};
    std::atomic<std::uint64_t> variantRejected{0};
    std::atomic<std::uint64_t> arrayViewsShared{0};
    // Snapshot hits over memory outside the write watch: kept by an unchanged UntrackedHint key, or
    // by a byte compare.
    std::atomic<std::uint64_t> untrackedKept{0};
    std::atomic<std::uint64_t> untrackedCompared{0};
    std::atomic<std::uint64_t> aliasViews{0};
    std::atomic<std::uint64_t> aliasRefreshes{0};
    std::atomic<std::uint64_t> digested{0};
    std::atomic<std::uint64_t> digestCompares{0};
    std::atomic<std::uint64_t> precompared{0};
    std::atomic<std::uint64_t> precompareUsed{0};
    std::atomic<std::uint64_t> lookupsSkipped{0};
    std::atomic<std::int64_t> lastReport{0};
};

constexpr std::size_t SnapshotCompareBytes = 256u << 10u;
constexpr std::size_t SnapshotDigestMinBytes = 4u * GuestMemory::DigestPageBytes;

bool snapshotDigested(DccKeys keys, std::uint64_t generation, bool slabbed, std::uint64_t address, std::size_t snapshotSize) {
    if (RuntimeSwitches::Set(RuntimeSwitch::NoSnapshotDigest) || keys != DccKeys::Uncompressed || slabbed) return false;
    if (generation == 0) return snapshotSize >= SnapshotDigestMinBytes;
    return snapshotSize <= SnapshotCompareBytes && GuestMemory::DigestPages(address, snapshotSize) * sizeof(std::uint64_t) < snapshotSize;
}

TextureCounters& TextureCounts() {
    static TextureCounters counters;
    return counters;
}

std::uint64_t NextTextureSerial() {
    static std::atomic<std::uint64_t> serial{0};
    return serial.fetch_add(1, std::memory_order_relaxed) + 1;
}

constexpr std::size_t ParallelTableMinimumEntries = 256;
constexpr std::uint64_t ParallelTableMinimumBytes = 1ull << 20u;

struct PrecomparedLookups {
    std::uint64_t pendingSerial = 0;
    std::unordered_map<std::uint64_t, bool> equal;
};

thread_local PrecomparedLookups* precomparedSlot = nullptr;

PrecomparedLookups& Precompared() {
    return ShaderRecompiler::ThreadOwned(precomparedSlot);
}

bool GuestWritesQueuedIn(std::uint64_t address, std::size_t bytes) {
    const auto* recorder = Recorder::Active();
    return recorder != nullptr && recorder->GuestWritesPendingIn(address, bytes);
}

std::optional<bool> PeekPrecompared(std::uint64_t serial) {
    auto& precompared = Precompared();
    if (precompared.equal.empty()) return std::nullopt;
    if (StorageTexture::PendingSerial() != precompared.pendingSerial) {
        precompared.equal.clear();
        return std::nullopt;
    }
    const auto found = precompared.equal.find(serial);
    if (found == precompared.equal.end()) return std::nullopt;
    return found->second;
}

std::optional<bool> TakePrecompared(std::uint64_t serial) {
    auto& precompared = Precompared();
    if (precompared.equal.empty()) return std::nullopt;
    if (StorageTexture::PendingSerial() != precompared.pendingSerial) {
        precompared.equal.clear();
        return std::nullopt;
    }
    const auto found = precompared.equal.find(serial);
    if (found == precompared.equal.end()) return std::nullopt;
    const bool equal = found->second;
    precompared.equal.erase(found);
    return equal;
}

class PrecompareScope {
public:
    PrecompareScope() = default;
    PrecompareScope(const PrecompareScope&) = delete;
    PrecompareScope& operator=(const PrecompareScope&) = delete;
    ~PrecompareScope() {
        if (precomparedSlot != nullptr) precomparedSlot->equal.clear();
    }
};

struct PrecompareCandidate {
    TextureKey key;
    std::uint64_t address;
    std::uint64_t bytes;
};

void PrecompareLookups(std::span<const PrecompareCandidate> candidates) {
    const std::uint64_t pendingSerial = StorageTexture::PendingSerial();
    struct Job {
        std::uint64_t serial;
        std::uint64_t address;
        std::size_t bytes;
        const std::vector<std::uint64_t>* digests;
        const std::vector<std::byte>* snapshot;
    };
    std::vector<PrecompareCandidate> unstale;
    if (DepthPlanesStale()) {
        std::vector<std::pair<std::uint64_t, std::uint64_t>> staleRanges;
        unstale.reserve(candidates.size());
        for (const auto& candidate : candidates) {
            staleRanges.clear();
            AppendStaleDepthPlanes(candidate.address, static_cast<std::size_t>(candidate.bytes), staleRanges);
            if (staleRanges.empty()) unstale.push_back(candidate);
        }
        candidates = unstale;
    }
    auto& cache = Textures();
    std::lock_guard lock(cache.mutex);
    std::vector<Job> jobs;
    jobs.reserve(candidates.size());
    std::unordered_set<std::uint64_t> seen;
    seen.reserve(candidates.size());
    std::uint64_t total = 0;
    const bool pending = StorageTexture::AnyPending();
    for (const auto& candidate : candidates) {
        const auto found = findTexture(cache, candidate.key);
        if (found == cache.entries.end()) continue;
        const auto& entry = *found;
        if (entry.source != nullptr || entry.slabs.has_value() || entry.serial == 0 || entry.generation != 0 || entry.keys != DccKeys::Uncompressed || entry.surfaceBytes != candidate.bytes) continue;
        const auto& digests = entry.digestMemo.Digests();
        const bool digested = digests.size() == GuestMemory::DigestPages(candidate.address, static_cast<std::size_t>(candidate.bytes)) && !digests.empty();
        if (!digested && entry.bytes.empty()) continue;
        if (Recorder::SnapshotWriteOverlaps(candidate.address, static_cast<std::size_t>(candidate.bytes)) || GuestWritesQueuedIn(candidate.address, static_cast<std::size_t>(candidate.bytes)) || AnyShadowedOverlaps(candidate.address, static_cast<std::size_t>(candidate.bytes))) continue;
        if (pending) {
            const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{candidate.address, candidate.address + candidate.bytes}}};
            if (StorageTexture::AnyPendingOverlaps(range)) continue;
        }
        if (!seen.insert(entry.serial).second) continue;
        jobs.push_back({entry.serial, candidate.address, static_cast<std::size_t>(candidate.bytes), digested ? &digests : nullptr, digested ? nullptr : &entry.bytes});
        total += candidate.bytes;
    }
    if (jobs.size() < ParallelTableMinimumEntries || total < ParallelTableMinimumBytes) return;
    std::vector<std::uint8_t> equal(jobs.size(), 2u);
    const std::function<void(std::size_t)> compare = [&](std::size_t index) {
        const auto& job = jobs[index];
        try {
            const bool same = job.digests != nullptr ? GuestMemory::EqualsCommittedDigestsUnsynced(job.address, job.bytes, *job.digests) : GuestMemory::EqualsCommittedUnsynced(job.address, *job.snapshot);
            equal[index] = same ? 1u : 0u;
        } catch (...) {
            equal[index] = 2u;
        }
    };
    if (!ParallelRun(jobs.size(), compare)) return;
    auto& precompared = Precompared();
    precompared.pendingSerial = pendingSerial;
    for (std::size_t index = 0; index < jobs.size(); ++index) {
        if (equal[index] != 2u) precompared.equal[jobs[index].serial] = equal[index] == 1u;
    }
    TextureCounts().precompared.fetch_add(jobs.size(), std::memory_order_relaxed);
}

thread_local std::uint64_t sampledLookupKeyScans = 0;
thread_local std::uint64_t sampledLookupKeyProofs = 0;

bool TextureCountersReported() {
    static const bool reported = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    return reported;
}

void reportTextureCounters() {
    ReportHostImportUse();
    if (!TextureCountersReported()) return;
    auto& counters = TextureCounts();
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto last = counters.lastReport.load();
    if (nowMs - last < 10000 || !counters.lastReport.compare_exchange_strong(last, nowMs)) return;
    const auto count = [](const std::atomic<std::uint64_t>& value) { return static_cast<unsigned long long>(value.load(std::memory_order_relaxed)); };
    AgcDriver::ProfilePrint_nid_no_patch("[textures] sampled created: %llu from storage images, %llu cleared on the GPU, %llu uploaded on the GPU from host imports, %llu snapshots (%llu snapshot reads over recorded writes inside cachedTexture, %llu storage-path fallbacks); stage-A records %llu: %llu fast hits, %llu full lookups; storage images %llu hits, %llu created, %llu own-object refreshes; image tables %llu reused (%llu found cached by the entry memo), %llu resolved; dynamic-resolution variants: %llu surfaces, %llu entries substituted, %llu entries rejected; %llu one-layer 2D array entries bound to the 2D texture of their surface; untracked snapshots %llu kept by the write-watch hint, %llu compared; views kept through a pending alias: %llu lookups, %llu revalidations\n", count(counters.fromStorage), count(counters.cleared), count(counters.imported), count(counters.snapshots), count(counters.pendingReads), count(counters.storageFallbacks), count(counters.records), count(counters.fastHits), count(counters.fastMisses), count(counters.storageHits), count(counters.storageCreated), count(counters.ownRefreshes), count(counters.tablesReused), count(counters.tableEntryMemoHits), count(counters.tablesResolved), count(counters.variantSurfaces), count(counters.variantSubstituted), count(counters.variantRejected), count(counters.arrayViewsShared), count(counters.untrackedKept), count(counters.untrackedCompared), count(counters.aliasViews), count(counters.aliasRefreshes));
    AgcDriver::ProfilePrint_nid_no_patch("[textures] page digests: %llu snapshots made as page digests, %llu snapshot compares against page digests\n", count(counters.digested), count(counters.digestCompares));
    if (GuestMemory::DigestEpochMemo() != GuestMemory::DigestMemoMode::Off) AgcDriver::ProfilePrint_nid_no_patch("%s", GuestMemory::DigestMemoReport().c_str());
}

// What the sampled-texture lookups on this thread proved their returned objects current against,
// taken by object into the ShaderResources being built or revalidated (captureValidation), which
// then repeats the proof from write stamps on its next Revalidate. The lookups run inside one build
// on one thread; records nobody takes (a build that threw, a resident target looked up outside a
// build, a thread that never captures) are dropped by the next capture or by the bound below.
struct LookupRecord {
    const void* object;
    GuestTextureResource resource;
    std::uint64_t bytes;
    DccKeys keys;
    std::uint64_t generation;
    const StorageTexture* source;
    bool depth = false;
    std::uint64_t committedGeneration = 0;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> committed;
    bool clamped = false;
};

thread_local std::vector<LookupRecord>* lookupLogSlot = nullptr;
constexpr std::size_t LookupLogBound = 1024;
constexpr std::size_t NoBuildLookups = std::numeric_limits<std::size_t>::max();
thread_local std::size_t buildLookupsStart = NoBuildLookups;
thread_local bool buildLookupsPastBound = false;
std::atomic<std::uint64_t> lookupBuildsPastBound{0};

std::vector<LookupRecord>& lookupLog() {
    return ShaderRecompiler::ThreadOwned(lookupLogSlot);
}

thread_local std::uint64_t lookupLogPushes = 0;

void logLookup(const LookupRecord& record) {
    ++lookupLogPushes;
    auto& log = lookupLog();
    if (log.size() >= LookupLogBound) {
        const auto dropped = std::min(LookupLogBound / 2, buildLookupsStart);
        if (dropped < LookupLogBound / 2) buildLookupsPastBound = true;
        log.erase(log.begin(), log.begin() + static_cast<std::ptrdiff_t>(dropped));
        if (buildLookupsStart != NoBuildLookups) buildLookupsStart -= dropped;
    }
    log.push_back(record);
}

class BuildLookups {
public:
    BuildLookups() : outermost(buildLookupsStart == NoBuildLookups) { buildLookupsStart = std::min(buildLookupsStart, lookupLog().size()); }
    ~BuildLookups() {
        if (!outermost) return;
        buildLookupsStart = NoBuildLookups;
        if (buildLookupsPastBound) lookupBuildsPastBound.fetch_add(1, std::memory_order_relaxed);
        buildLookupsPastBound = false;
        auto& log = lookupLog();
        if (log.size() > LookupLogBound) log.erase(log.begin(), log.end() - static_cast<std::ptrdiff_t>(LookupLogBound));
        if (log.capacity() > LookupLogBound + LookupLogBound / 2) log.shrink_to_fit();
    }
    BuildLookups(const BuildLookups&) = delete;
    BuildLookups& operator=(const BuildLookups&) = delete;

private:
    bool outermost;
};

void refreshForView(StorageTexture& source, const GuestTextureResource& resource) {
    if (resource.dimension == TextureDimension::k2D && source.ImageLayers() > 1) source.RefreshLayers(resource.baseArray, 1);
    else source.Refresh();
}

std::shared_ptr<StorageTexture> cachedStorageTexture(const Context& context, std::span<const std::uint32_t> words, const GuestTextureResource& resource, std::uint32_t mip, std::uint64_t guestBytes = 0, bool written = false, std::optional<std::pair<std::uint32_t, std::uint32_t>> layers = std::nullopt);

bool MetadataMoved(const StorageTexture& image, const GuestTextureResource& resource) {
    const auto& own = image.Descriptor();
    if (resource.dccAddress != 0 && resource.dccAddress == own.dccAddress && resource.dccPipeAligned != own.dccPipeAligned) return true;
    return !image.ServesKeysAt(resource.dccAddress, resource.dccAlphaOnMsb);
}

bool AlphaPlacementDiffers(const GuestTextureResource& image, const GuestTextureResource& resource, DccKeys keys) {
    return resource.dccAddress != 0 && image.dccAddress == resource.dccAddress && image.dccAlphaOnMsb != resource.dccAlphaOnMsb && (keys == DccKeys::Clear0001 || keys == DccKeys::Clear1110);
}

bool AlphaPlacementConflicts(const StorageTexture& image, const GuestTextureResource& resource, std::optional<DccKeys> proved = std::nullopt) {
    const auto differs = [&](DccKeys keys) { return AlphaPlacementDiffers(image.Descriptor(), resource, keys); };
    if (!differs(DccKeys::Clear0001)) return false;
    if (differs(image.UploadedKeys())) return true;
    if (!GuestMemory::GpuMutex().HeldByThisThread()) {
        DccKeyProof unlocked;
        return differs(ProvedClearKeys(image.Descriptor(), image.GuestBytes(), unlocked));
    }
    return differs(proved ? *proved : image.ProvedKeys()) || differs(image.FilledKeys());
}

// Whether a sampled texture over `resource` can be a view of the surface's cached storage image
// instead of a CPU snapshot (see cachedTexture): the format has a storage form and is not block
// compressed, and the surface lives in host-imported memory, where the image uploads and refreshes
// GPU-direct (a snapshot of such a surface reads and compares its bytes on the CPU, waiting for
// the recorded work that wrote them). APS5_NO_SAMPLED_FROM_STORAGE=1 keeps every sampled texture a
// snapshot as before.
std::atomic<bool> sampledFromStorageForTest{true};

bool SampledFromStorageEligible(const Context& context, std::uint32_t format, std::uint64_t address, std::uint64_t guestBytes) {
    static const bool disabled = std::getenv("APS5_NO_SAMPLED_FROM_STORAGE") != nullptr;
    if (disabled || !sampledFromStorageForTest.load(std::memory_order_relaxed) || IsBlockCompressed(format) || !StorageFormatAvailable(context, format)) return false;
    return HostImportCovers(context, address, static_cast<std::size_t>(guestBytes));
}

bool SampledFromStorageEligible(const Context& context, const GuestTextureResource& resource, std::uint64_t guestBytes) {
    if (SampledFromStorageEligible(context, resource.format, resource.baseAddress, guestBytes)) return true;
    static const bool disabled = std::getenv("APS5_NO_SAMPLED_FROM_STORAGE") != nullptr;
    if (disabled || !sampledFromStorageForTest.load(std::memory_order_relaxed) || IsBlockCompressed(resource.format) || !StorageFormatAvailable(context, resource.format)) return false;
    return StorageSegmentsServe(context, resource, guestBytes);
}

bool ImportGpuWrittenSampledSurface(const Context& context, const GuestTextureResource& resource, std::uint64_t guestBytes) {
    static const bool disabled = std::getenv("APS5_NO_SAMPLED_SURFACE_IMPORT") != nullptr || std::getenv("APS5_NO_SAMPLED_FROM_STORAGE") != nullptr;
    if (disabled || !sampledFromStorageForTest.load(std::memory_order_relaxed) || context.hostImportAlignment == 0 || guestBytes == 0) return false;
    if (IsBlockCompressed(resource.format) || !StorageFormatAvailable(context, resource.format)) return false;
    const auto bytes = static_cast<std::size_t>(guestBytes);
    if (!Recorder::SnapshotWriteOverlaps(resource.baseAddress, bytes) && !HostImportOverlaps(context, resource.baseAddress, bytes)) return false;
    return HostImportJoinedFor(context, resource.baseAddress, bytes) != nullptr && HostImportCovers(context, resource.baseAddress, bytes);
}

// Whether a sampled texture over a fast-cleared, storage-eligible surface views the cleared storage
// image (see cachedTexture). APS5_NO_CLEARED_VIEW=1 keeps such surfaces snapshots, as before.
bool ClearedViewEnabled() {
    static const bool disabled = std::getenv("APS5_NO_CLEARED_VIEW") != nullptr;
    return !disabled;
}

std::optional<VkClearColorValue> SampledClearColor(const Context& context, const GuestTextureResource& resource, DccKeys keys, bool depthCompare) {
    if (depthCompare || !IsDccClear(keys) || keys == DccKeys::ClearRegister) return std::nullopt;
    if (IsBlockCompressed(resource.format) || IsRepackedTextureFormat(resource.format) || SrgbExpandsToRgba8(context, resource.format)) return std::nullopt;
    const auto format = SampledTextureFormat(context, resource.format);
    if (format != DccClearTextureFormat(resource.format)) return std::nullopt;
    std::array<std::uint32_t, 4> pattern{};
    if (!FillDccClear(format, keys, resource.dccAlphaOnMsb, std::as_writable_bytes(std::span(pattern)))) return std::nullopt;
    VkClearColorValue clear{};
    if (!ClearColorForTexel(format, BytesPerElement(resource.format), pattern, clear)) return std::nullopt;
    return clear;
}

std::uint64_t DepthCopyMinBytes() {
    static const std::uint64_t bytes = [] {
        const char* text = std::getenv("APS5_DEPTH_COPY_MIN_KIB");
        return (text != nullptr ? std::strtoull(text, nullptr, 10) : 1024ull) << 10u;
    }();
    return bytes;
}

// Surfaces whose storage image could not be made (no writable committed pages, say): remembered
// so the sampled lookup does not throw and fall back on every use. A failure is keyed by the surface
// (address and size: the heap reuses addresses) and holds only while the guest mappings are what
// they were when it failed (the allocation generation): pages committed later, or another surface
// at the address, get a fresh attempt.
struct StorageFailures {
    AgcDriver::Mutex mutex;
    std::map<std::pair<std::uint64_t, std::uint64_t>, std::uint64_t> generations;
};

StorageFailures& StorageFailed() {
    static StorageFailures failures;
    return failures;
}

// The cached storage image for a sampled descriptor, or null when it cannot be made (then the
// snapshot path serves the descriptor, as before). Every null return counts as a fallback.
std::shared_ptr<StorageTexture> sampledStorageSource(const Context& context, const GuestTextureResource& resource, std::uint64_t guestBytes) {
    auto& counters = TextureCounts();
    auto& failures = StorageFailed();
    const auto surface = std::make_pair(resource.baseAddress, guestBytes);
    const auto generation = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
    {
        std::lock_guard lock(failures.mutex);
        if (const auto it = failures.generations.find(surface); it != failures.generations.end()) {
            if (it->second == generation) {
                counters.storageFallbacks.fetch_add(1, std::memory_order_relaxed);
                return nullptr;
            }
            failures.generations.erase(it);
        }
    }
    try {
        return cachedStorageTexture(context, {}, resource, 0, guestBytes);
    } catch (const std::exception& error) {
        counters.storageFallbacks.fetch_add(1, std::memory_order_relaxed);
        std::lock_guard lock(failures.mutex);
        if (failures.generations.size() < 4096 && failures.generations.emplace(surface, generation).second) std::fprintf(stderr, "[textures] sampled texture 0x%llx (%ux%u format %u) keeps the snapshot path: %s\n", static_cast<unsigned long long>(resource.baseAddress), resource.width, resource.height, resource.format, error.what());
        return nullptr;
    }
}

std::uint64_t storageCacheBytes();
std::uint64_t storageCacheBytes(VkDevice device);

std::optional<std::uint32_t> largestDeviceLocalHeap(const VkPhysicalDeviceMemoryProperties& memory) {
    std::optional<std::uint32_t> heap;
    for (std::uint32_t i = 0; i < std::min<std::uint32_t>(memory.memoryHeapCount, VK_MAX_MEMORY_HEAPS); ++i) {
        if ((memory.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0 && (!heap || memory.memoryHeaps[i].size > memory.memoryHeaps[*heap].size)) heap = i;
    }
    return heap;
}

std::uint64_t liveStorageBytes(const Context& context, std::optional<std::uint32_t> heap) {
    return heap ? StorageTexture::LiveBudgetBytes(context.device, *heap) : StorageTexture::LiveBudgetBytes();
}

std::atomic<std::uint64_t> budgetOverride{0};

std::uint64_t forcedCacheBudget() {
    if (const auto overridden = budgetOverride.load(std::memory_order_relaxed); overridden != 0) return overridden;
    static const std::uint64_t forced = [] {
        const char* text = std::getenv("APS5_TEXTURE_CACHE_MIB");
        return text != nullptr ? std::strtoull(text, nullptr, 10) << 20u : 0u;
    }();
    return forced;
}

bool demandBudget() {
    static const bool enabled = [] {
        const char* text = std::getenv("APS5_TEXTURE_BUDGET_DEMAND");
        return text == nullptr || *text != '0';
    }();
    return enabled;
}

std::uint64_t reclaimIdleSampled(const SampledRelease& release) {
    static const bool disabled = std::getenv("APS5_NO_STORAGE_SAMPLED_RECLAIM") != nullptr;
    if (disabled || release.whole == 0 || sampledCacheHeld != 0) return 0;
    auto& cache = Textures();
    std::unique_lock lock(cache.mutex, std::try_to_lock);
    if (!lock.owns_lock()) return 0;
    const CacheHold held(sampledCacheHeld);
    const auto present = Recorder::Presents();
    const auto idle = [&](const auto& entry) { return entry.present + 1u < present && entry.accounted != 0 && entry.texture.use_count() == 1 && (entry.source == nullptr || !entry.source->Dirty()); };
    if (release.unmoved != 0) {
        std::uint64_t releasable = 0;
        for (const auto& entry : cache.entries) releasable += idle(entry) ? entry.accounted : 0u;
        if (releasable <= release.unmoved) return 0;
    }
    std::uint64_t freed = 0;
    for (auto it = cache.entries.end(); it != cache.entries.begin() && freed < release.whole;) {
        --it;
        if (!idle(*it)) continue;
        const auto next = std::next(it);
        freed += it->accounted;
        eraseTexture(cache, it);
        ++cache.counts.reclaimed;
        it = next;
    }
    cache.counts.reclaimedBytes += freed;
    return freed;
}

void reportUnreadStorageBudget(const Context& context, std::uint64_t budget) {
    if (!MemoryAccounting::Enabled()) return;
    static std::atomic<std::int64_t> reportedAt{std::numeric_limits<std::int64_t>::min()};
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto previous = reportedAt.load(std::memory_order_relaxed);
    if ((previous != std::numeric_limits<std::int64_t>::min() && now - previous < 1000) || !reportedAt.compare_exchange_strong(previous, now, std::memory_order_relaxed)) return;
    const auto cached = storageCacheBytes(context.device);
    const auto live = liveStorageBytes(context, largestDeviceLocalHeap(context.BudgetMemory()));
    std::fprintf(stderr, "[gpu-memory] storage heap=none storage_cached=%llu cap=%llu selected=%llu storage_live=%llu storage_over_budget=%llu storage_over_cap=%llu\n",
        static_cast<unsigned long long>(cached), static_cast<unsigned long long>(budget), static_cast<unsigned long long>(budget), static_cast<unsigned long long>(live),
        static_cast<unsigned long long>(live - std::min(live, budget)), static_cast<unsigned long long>(cached - std::min(cached, budget)));
}

std::uint64_t storageBudget(const Context& context, std::uint64_t required = 0, std::optional<std::chrono::steady_clock::time_point>* calculatedAt = nullptr, bool evictsRecent = false, std::uint64_t* cachedLimit = nullptr) {
    if (calculatedAt != nullptr) calculatedAt->reset();
    const auto forced = forcedCacheBudget();
    const auto unread = [&] {
        const auto budget = forced != 0 ? forced : TextureCacheBudget(context.BudgetMemory());
        if (cachedLimit != nullptr) *cachedLimit = budget;
        reportUnreadStorageBudget(context, budget);
        return budget;
    };
    if (forced != 0 && !MemoryAccounting::Enabled()) return unread();
    if (context.memoryProperties2 == nullptr || context.physical == VK_NULL_HANDLE) return unread();
    static struct {
        AgcDriver::Mutex mutex;
        VkPhysicalDevice device{VK_NULL_HANDLE};
        VkDevice logicalDevice{VK_NULL_HANDLE};
        std::chrono::steady_clock::time_point read{};
        std::uint64_t budget{0};
        std::uint64_t ceiling{0};
        std::chrono::steady_clock::time_point calculatedAt{};
        StorageTextureBudgetSnapshot last{};
    } cached;
    const auto now = std::chrono::steady_clock::now();
    std::optional<VkPhysicalDeviceMemoryBudgetPropertiesEXT> reported;
    StorageTextureBudgetSnapshot snapshot;
    std::uint64_t budget;
    {
        std::lock_guard lock(cached.mutex);
        const auto read = [&] {
            reported.emplace(context.ReportedBudget());
            cached.device = context.physical;
            cached.logicalDevice = context.device;
            cached.read = now;
            const auto budgetMemory = context.BudgetMemory();
            const auto heap = largestDeviceLocalHeap(budgetMemory);
            const auto sampled = heap ? SampledTextureMemory(context.device)[*heap] : SampledTextureMemory();
            const auto storage = liveStorageBytes(context, heap);
            const auto owned = UsageWithoutHostImports(context.memory, *reported, HostImportLiveBytes(), context.hostImportsInHeapUsage);
            snapshot = CalculateStorageTextureBudget(budgetMemory, &owned, sampled, storage, demandBudget());
            snapshot.storageBytes = storageCacheBytes(context.device);
            cached.budget = snapshot.selectedBudget;
            cached.ceiling = snapshot.ceiling;
            cached.calculatedAt = std::chrono::steady_clock::now();
            cached.last = snapshot;
        };
        if (cached.device != context.physical || cached.logicalDevice != context.device || now - cached.read >= std::chrono::seconds(1)) read();
        const auto needed = std::min(required, cached.ceiling);
        if (forced == 0 && needed > cached.budget && context.bufferPool != nullptr && context.bufferPool->ReclaimIdleDevice(needed - cached.budget, now) != 0) read();
        if (forced == 0 && evictsRecent && needed > cached.budget) {
            if (const auto freed = reclaimIdleSampled(SampledReleaseForStorage(cached.last, needed, demandBudget())); freed != 0) {
                if (context.bufferPool != nullptr) context.bufferPool->ReleaseRetainedImages(freed);
                read();
            }
        }
        budget = forced != 0 ? forced : cached.budget;
        const auto limit = forced != 0 ? forced : std::max(cached.budget, cached.ceiling);
        if (cachedLimit != nullptr) *cachedLimit = limit;
        if (reported) {
            snapshot.selectedBudget = budget;
            snapshot.ceiling = limit;
        }
        if (calculatedAt != nullptr) *calculatedAt = cached.calculatedAt;
    }
    if (reported) MemoryAccounting::Report(context, *reported, snapshot);
    return budget;
}

constexpr std::size_t StorageCapEvictionsPerSurface = 4;

std::optional<std::size_t> storageEntries() {
    static const auto entries = []() -> std::optional<std::size_t> {
        const char* text = std::getenv("APS5_STORAGE_CACHE_ENTRIES");
        if (text == nullptr || *text == '\0') return std::nullopt;
        const auto parsed = std::strtoull(text, nullptr, 10);
        return parsed != 0 ? static_cast<std::size_t>(parsed) : std::numeric_limits<std::size_t>::max();
    }();
    return entries;
}

constexpr std::uint64_t SampledBudgetFloor = 2048ull << 20u;
constexpr std::uint64_t SampledPressureMargin = 16ull << 20u;
constexpr std::uint64_t SampledReclaimHeadroom = 4ull << 20u;
constexpr std::uint64_t DemandStorageSlack = 256ull << 20u;
constexpr std::uint64_t DemandHeadroomDivisor = 16;

std::uint64_t addBudgetBytes(std::uint64_t left, std::uint64_t right) {
    return left + std::min(right, std::numeric_limits<std::uint64_t>::max() - left);
}

std::uint64_t sampledBaseReserve(const VkPhysicalDeviceMemoryProperties& memory, std::uint64_t budget, std::uint64_t storageBytes, bool demand) {
    if (demand) return addBudgetBytes(storageBytes, DemandStorageSlack + budget / DemandHeadroomDivisor);
    return addBudgetBytes(std::max(TextureCacheBudget(memory), storageBytes), budget / 8u);
}

void reportSampledPressure(const Context& context, std::uint32_t heap, SampledPressure pressure, std::uint64_t initialBudget, std::uint64_t initialReserved, const std::array<std::uint64_t, VK_MAX_MEMORY_HEAPS>& sampled, VkDeviceSize reclaimed, const VkPhysicalDeviceMemoryBudgetPropertiesEXT& reported, std::uint64_t budget, std::uint64_t hostBudget) {
    const char* state = "clear";
    if (pressure == SampledPressure::Observed) state = "observe";
    if (pressure == SampledPressure::Floor) state = "floor";
    if (pressure == SampledPressure::Reclaiming) state = "reclaim";
    char live[VK_MAX_MEMORY_HEAPS * 24 + 1]{};
    char* out = live;
    for (std::uint32_t index = 0; index < std::min<std::uint32_t>(context.memory.memoryHeapCount, VK_MAX_MEMORY_HEAPS); ++index) {
        out += std::snprintf(out, sizeof(live) - (out - live), "%s%u:%llu", index == 0 ? "" : ",", index, static_cast<unsigned long long>(sampled[index]));
    }
    const bool negative = initialReserved > initialBudget;
    const auto magnitude = negative ? initialReserved - initialBudget : initialBudget - initialReserved;
    std::fprintf(stderr, "[gpu-memory] sampled-pressure=%s heap=%u unclamped_bytes=%s%llu live_sampled_bytes_by_heap=%s reclaimed_bytes=%llu heap_budget_bytes=%llu heap_usage_bytes=%llu sampled_budget_bytes=%llu host_admission_budget_bytes=%llu\n",
        state, heap, negative ? "-" : "", static_cast<unsigned long long>(magnitude), live,
        static_cast<unsigned long long>(reclaimed), static_cast<unsigned long long>(reported.heapBudget[heap]),
        static_cast<unsigned long long>(reported.heapUsage[heap]), static_cast<unsigned long long>(budget), static_cast<unsigned long long>(hostBudget));
}

std::uint64_t sampledBudget(const Context& context, TextureCache& cache) {
    if (const auto forced = forcedCacheBudget(); forced != 0) return forced;
    const auto staticBudget = [&cache](const VkPhysicalDeviceMemoryProperties& memory) {
        cache.hostAdmissionBudget = std::numeric_limits<std::uint64_t>::max();
        return TextureCacheBudget(memory);
    };
    if (context.memoryProperties2 == nullptr || context.physical == VK_NULL_HANDLE) return staticBudget(context.BudgetMemory());
    const auto now = std::chrono::steady_clock::now();
    const bool fresh = cache.budgetPhysical != context.physical || cache.budgetDevice != context.device;
    if (!fresh && now - cache.budgetRead < std::chrono::seconds(1)) return cache.budget;
    const auto budgetMemory = context.BudgetMemory();
    const auto heap = largestDeviceLocalHeap(budgetMemory);
    if (!heap) return staticBudget(budgetMemory);

    VkPhysicalDeviceMemoryBudgetPropertiesEXT reported{};
    std::array<std::uint64_t, VK_MAX_MEMORY_HEAPS> sampled{};
    VkDeviceSize storageBytes = 0;
    std::uint64_t baseReserve = 0;
    std::uint64_t reserved = 0;
    const auto read = [&] {
        reported = context.ReportedBudget();
        const auto owned = UsageWithoutHostImports(context.memory, reported, HostImportLiveBytes(), context.hostImportsInHeapUsage);
        sampled = SampledTextureMemory(context.device);
        const auto [storageAllocated, storageBudgeted] = StorageTexture::CachedMemoryOnHeap(context.device, *heap);
        storageBytes = storageAllocated;
        baseReserve = sampledBaseReserve(budgetMemory, reported.heapBudget[*heap], storageBudgeted, demandBudget());
        const auto usage = owned.heapUsage[*heap];
        const auto credited = std::min(usage, addBudgetBytes(sampled[*heap], storageBytes));
        reserved = addBudgetBytes(usage - credited, baseReserve);
    };
    read();
    const auto initialBudget = reported.heapBudget[*heap];
    const auto initialReserved = reserved;
    const auto desired = addBudgetBytes(reserved, SampledBudgetFloor);
    const bool pressure = initialBudget != 0 && desired >= initialBudget;
    const auto deficit = desired - std::min(desired, initialBudget);
    const auto previous = fresh ? SampledPressure::Healthy : cache.sampledPressure;
    const bool poolCanReclaim = !context.memoryPolicy.stagingPoolInSystemMemory && context.bufferPool != nullptr && context.bufferPool->CanReclaimIdleDeviceOnHeap(*heap);
    const bool canRecover = poolCanReclaim && initialBudget > addBudgetBytes(baseReserve, SampledBudgetFloor);
    const bool observe = pressure && canRecover && previous == SampledPressure::Healthy && !fresh &&
        cache.budget > SampledBudgetFloor && deficit < SampledPressureMargin;
    VkDeviceSize reclaimed = 0;
    if (poolCanReclaim && initialBudget != 0) {
        const auto target = pressure && canRecover && !observe ? addBudgetBytes(deficit, SampledReclaimHeadroom) : 0u;
        reclaimed = context.bufferPool->ReclaimIdleDeviceOnHeap(*heap, target, now);
        if (reclaimed != 0) read();
    }
    const auto granted = reported.heapBudget[*heap];
    const auto limit = [&](std::uint64_t heapBudget, std::uint64_t charge) {
        return heapBudget == 0 ? TextureCacheBudget(budgetMemory) : std::max(SampledBudgetFloor, heapBudget - std::min(heapBudget, charge));
    };
    const auto budget = observe ? std::min(cache.budget, SampledBudgetFloor + SampledPressureMargin) : limit(granted, reserved);
    auto state = pressure ? SampledPressure::Floor : SampledPressure::Healthy;
    if (observe) state = SampledPressure::Observed;
    if (reclaimed != 0) state = SampledPressure::Reclaiming;
    cache.sampledPressure = state;
    const auto storedCredit = fresh || cache.budgetHeap != heap || !poolCanReclaim ? 0 : cache.sampledReclaimCredit;
    const auto beforeReclaim = addBudgetBytes(initialBudget, cache.sampledReclaimCharge);
    const auto previousCredit = std::min(storedCredit, beforeReclaim - std::min(beforeReclaim, addBudgetBytes(initialReserved, cache.sampledReclaimBudget)));
    if (previousCredit == 0) {
        cache.sampledReclaimBudget = initialBudget;
        cache.sampledReclaimCharge = initialReserved;
    }
    const auto retentionHeadroom = (previousCredit != 0 || reclaimed != 0) ? context.bufferPool->IdleDeviceRetentionHeadroom(*heap) : 0;
    cache.hostAdmissionBudget = granted == 0 ? budget : limit(initialBudget, addBudgetBytes(initialReserved, std::min(previousCredit, retentionHeadroom)));
    const auto reducedCharge = initialReserved - std::min(initialReserved, reserved);
    const auto increasedGrant = granted - std::min(granted, initialBudget);
    const auto credit = reclaimed == 0 ? 0 : std::max(reclaimed, addBudgetBytes(reducedCharge, increasedGrant));
    cache.sampledReclaimCredit = std::min(addBudgetBytes(previousCredit, credit), retentionHeadroom);
    if (state != previous && MemoryAccounting::Enabled()) reportSampledPressure(context, *heap, state, initialBudget, initialReserved, sampled, reclaimed, reported, budget, cache.hostAdmissionBudget);
    cache.budgetHeap = heap;
    std::optional<std::chrono::steady_clock::time_point> storageCalculatedAt;
    const auto storageLimit = storageBudget(context, 0, &storageCalculatedAt);
    if (fresh || SampledBudgetReportDue(cache.reportedBudget, budget, now - cache.reportedAt) || SampledBudgetReportDue(cache.reportedStorage, storageLimit, now - cache.reportedAt)) {
        char was[48] = "";
        char wasStorage[48] = "";
        char storageLimitAge[32] = "unavailable";
        if (storageCalculatedAt) {
            const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - *storageCalculatedAt);
            std::snprintf(storageLimitAge, sizeof(storageLimitAge), "%llu", static_cast<unsigned long long>(age.count()));
        }
        if (!fresh) {
            std::snprintf(was, sizeof(was), " (was %llu MiB)", static_cast<unsigned long long>(cache.reportedBudget >> 20u));
            std::snprintf(wasStorage, sizeof(wasStorage), " (was %llu MiB)", static_cast<unsigned long long>(cache.reportedStorage >> 20u));
        }
        std::fprintf(stderr, "[gpu] sampled texture cache budget %llu MiB%s: device-local heap %u has a VK_EXT_memory_budget budget of %llu MiB and uses %llu MiB, %llu MiB of it sampled textures (%llu MiB in the cache) and %llu MiB cached storage images; active storage image cache budget %llu MiB%s; storage_limit_age_ms=%s\n", static_cast<unsigned long long>(budget >> 20u), was, *heap, static_cast<unsigned long long>(reported.heapBudget[*heap] >> 20u), static_cast<unsigned long long>(reported.heapUsage[*heap] >> 20u), static_cast<unsigned long long>(sampled[*heap] >> 20u), static_cast<unsigned long long>(cache.bytes >> 20u), static_cast<unsigned long long>(storageBytes >> 20u), static_cast<unsigned long long>(storageLimit >> 20u), wasStorage, storageLimitAge);
        cache.reportedBudget = budget;
        cache.reportedStorage = storageLimit;
        cache.reportedAt = now;
    }
    cache.budgetPhysical = context.physical;
    cache.budgetDevice = context.device;
    cache.budgetRead = now;
    cache.budget = budget;
    return budget;
}

bool hostAdmissionApplies(const Context& context, const TextureCache& cache, std::uint64_t budget) {
    return budget > cache.hostAdmissionBudget && forcedCacheBudget() == 0 && context.memoryProperties2 != nullptr &&
        context.device == cache.budgetDevice && context.physical == cache.budgetPhysical && largestDeviceLocalHeap(context.BudgetMemory()) == cache.budgetHeap;
}

// A snapshot over memory outside the write watch is compared with guest memory again only when this
// key changed: a write-watch mark in the range, a driver store, a mapping change or a recorded GPU
// write (as StorageTexture::compareUntracked). Taken before the snapshot is read or compared, so a
// CPU store racing with that leaves a mark for the next key. Zero when the range has no hint.
std::array<std::uint64_t, 4> untrackedKey(std::uint64_t address, std::size_t bytes) {
    if (GuestMemory::CollectEpoch() == 0) return {};
    const auto hint = GuestMemory::UntrackedHint(address, bytes);
    if (hint == 0) return {};
    const auto* recorder = Recorder::Active();
    const std::array<std::uint64_t, 4> key{hint, GuestMemory::NewestStamp(address, bytes), GuestMemory::ForgetSerial(), recorder != nullptr ? recorder->NewestWriteNote(address, bytes) : 0};
    return (key[2] & 1u) == 0 ? key : std::array<std::uint64_t, 4>{};
}

std::span<const std::uint32_t> firstLayerWords(std::span<const std::uint32_t> words, std::optional<ShaderRecompiler::DescriptorImageShape> shape, std::array<std::uint32_t, 8>& narrowed, bool report) {
    if ((shape != ShaderRecompiler::DescriptorImageShape::Image2D && shape != ShaderRecompiler::DescriptorImageShape::Image1D) || words.size() != narrowed.size() || IsNullSampledTextureResource(words)) return words;
    try {
        const auto array = shape == ShaderRecompiler::DescriptorImageShape::Image1D ? TextureDimension::k1DArray : TextureDimension::k2DArray;
        if (DecodeTextureResource(words).dimension != array || !FirstLayerDescriptor(words, narrowed)) return words;
    } catch (const std::runtime_error&) {
        return words;
    }
    if (report) {
        static std::atomic<std::uint64_t> narrowings{0};
        const auto count = narrowings.fetch_add(1) + 1;
        if (count <= 5 || (count & (count - 1)) == 0) {
            const auto resource = DecodeTextureResource(words);
            const char* dimension = resource.dimension == TextureDimension::k1DArray ? "1D" : "2D";
            std::fprintf(stderr, "[gpu] %s read of the %s array 0x%llx (%ux%u format %u, slices %u..%u) built from slice %u alone; %llu such reads\n", dimension, dimension, static_cast<unsigned long long>(resource.baseAddress), resource.width, resource.height, resource.format, resource.baseArray, resource.depthOrLastArray, resource.baseArray, static_cast<unsigned long long>(count));
        }
    }
    return narrowed;
}

bool layerRowsBinding(std::optional<ShaderRecompiler::DescriptorImageShape> shape, const GuestTextureResource& resource, bool depthCompare) {
    return !depthCompare && shape == ShaderRecompiler::DescriptorImageShape::Image2D && resource.dimension == TextureDimension::k1DArray;
}

void reportGuestAllocation(const GuestTextureResource& resource, std::uint64_t guestBytes) {
    const auto range = GuestAllocations::GuestAllocationsLookup_nid_postfix(resource.baseAddress, false);
    const auto geometry = DescribeSurface(resource);
    if (range == nullptr) {
        std::fprintf(stderr, "[gpu] view 0x%llx of %llu MiB lies in no registered guest allocation\n", static_cast<unsigned long long>(resource.baseAddress), static_cast<unsigned long long>(guestBytes >> 20u));
        return;
    }
    const auto end = range->address + range->bytes;
    const auto fitting = geometry.thick || geometry.layerBytes == 0 ? 0ull : std::min<std::uint64_t>(geometry.layers, (end - resource.baseAddress) / geometry.layerBytes);
    std::fprintf(stderr, "[gpu] view 0x%llx of %llu MiB lies in the guest allocation 0x%llx..0x%llx (%llu MiB, range 0x%llx..0x%llx, %s%s%s): %llu of its %u slices fit in the range\n", static_cast<unsigned long long>(resource.baseAddress), static_cast<unsigned long long>(guestBytes >> 20u), static_cast<unsigned long long>(range->allocationAddress), static_cast<unsigned long long>(range->allocationAddress + range->allocationBytes), static_cast<unsigned long long>(range->allocationBytes >> 20u), static_cast<unsigned long long>(range->address), static_cast<unsigned long long>(end), range->readable ? "r" : "-", range->writable ? "w" : "-", range->gpu ? "g" : "-", static_cast<unsigned long long>(fitting), geometry.layers);
}

std::optional<CommittedSlabs> committedSlabs(const GuestTextureResource& resource, std::uint64_t guestBytes, const std::optional<std::vector<std::pair<std::uint64_t, std::uint64_t>>>& committed) {
    if (resource.dimension != TextureDimension::k3D) return std::nullopt;
    const auto geometry = DescribeSurface(resource);
    const auto slabBytes = geometry.layerBytes;
    if (slabBytes == 0 || geometry.layers == 0 || geometry.guestBytes != guestBytes || geometry.GuestLayerOffset(geometry.layers - 1u) + slabBytes != guestBytes) return std::nullopt;
    const auto described = committed.has_value() ? GuestMemory::Commitment{} : GuestMemory::DescribeCommitted(resource.baseAddress, static_cast<std::size_t>(guestBytes));
    const auto& ranges = committed.has_value() ? *committed : described.ranges;
    CommittedSlabs result{{}, slabBytes};
    const auto count = guestBytes / slabBytes;
    auto range = ranges.begin();
    for (std::uint64_t slab = 0; slab < count; ++slab) {
        const auto begin = resource.baseAddress + slab * slabBytes;
        while (range != ranges.end() && range->second <= begin) ++range;
        if (range != ranges.end() && range->first < begin + slabBytes) result.slabs.push_back(static_cast<std::uint32_t>(slab));
    }
    if (result.slabs.size() == count) return std::nullopt;
    const auto end = resource.baseAddress + guestBytes;
    for (const auto& [first, last] : ranges) {
        if (last > resource.baseAddress && first < end) result.ranges.emplace_back(std::max(first, resource.baseAddress) - resource.baseAddress, std::min(last, end) - resource.baseAddress);
    }
    return result;
}

bool stillCommitted(const std::optional<CommittedSlabs>& now, const std::optional<CommittedSlabs>& snapshot) {
    if (!now.has_value() || !snapshot.has_value()) return now.has_value() == snapshot.has_value();
    auto range = now->ranges.begin();
    for (const auto& [begin, end] : snapshot->ranges) {
        while (range != now->ranges.end() && range->second <= begin) ++range;
        if (range == now->ranges.end() || range->first > begin || range->second < end) return false;
    }
    return true;
}

std::size_t snapshotBytes(const std::optional<CommittedSlabs>& slabs, std::size_t guestBytes) {
    return slabs.has_value() ? static_cast<std::size_t>(slabs->slabs.size() * slabs->slabBytes) : guestBytes;
}

bool UploadBufferFirst(const Context& context, std::size_t bytes) {
    return bytes > context.maxMemoryAllocationSize;
}

std::optional<std::span<const std::uint32_t>> packedSlabs(const std::optional<CommittedSlabs>& slabs) {
    if (!slabs.has_value()) return std::nullopt;
    return std::span<const std::uint32_t>(slabs->slabs);
}

std::vector<std::array<std::uint64_t, 3>> slabRuns(const CommittedSlabs& committed) {
    std::vector<std::array<std::uint64_t, 3>> runs;
    for (std::size_t index = 0; index < committed.slabs.size(); ++index) {
        const auto guest = std::uint64_t{committed.slabs[index]} * committed.slabBytes;
        if (!runs.empty() && runs.back()[0] + runs.back()[2] == guest) runs.back()[2] += committed.slabBytes;
        else runs.push_back({guest, index * committed.slabBytes, committed.slabBytes});
    }
    return runs;
}

void readSnapshot(const GuestTextureResource& resource, DccKeys keys, const std::optional<CommittedSlabs>& slabs, std::span<std::byte> bytes) {
    if (!slabs.has_value()) return ReadTextureSurface(resource, keys, bytes);
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::TextureRead);
    for (const auto& [guest, packed, size] : slabRuns(*slabs)) GuestMemory::ReadCommitted(resource.baseAddress + guest, bytes.subspan(static_cast<std::size_t>(packed), static_cast<std::size_t>(size)));
}

bool equalsCommittedSlabs(std::uint64_t address, const CommittedSlabs& slabs, std::span<const std::byte> bytes) {
    for (const auto& [guest, packed, size] : slabRuns(slabs)) {
        if (!GuestMemory::EqualsCommitted(address + guest, bytes.subspan(static_cast<std::size_t>(packed), static_cast<std::size_t>(size)))) return false;
    }
    return true;
}

void reportCommittedSlabs(const GuestTextureResource& resource, const CommittedSlabs& slabs, std::uint64_t guestBytes) {
    static std::atomic<std::uint64_t> views{0};
    const auto count = views.fetch_add(1) + 1;
    if (count > 5 && (count & (count - 1)) != 0) return;
    const auto geometry = DescribeSurface(resource);
    std::uint32_t zeroed = 0;
    for (std::uint32_t layer = 0; layer < geometry.layers; ++layer) zeroed += std::ranges::binary_search(slabs.slabs, geometry.GuestLayerOffset(layer) / slabs.slabBytes) ? 0u : 1u;
    std::fprintf(stderr, "[gpu] sampled view 0x%llx (%ux%u format %u, dimension %d, tile %d, slices %u..%u) uploads the %zu of its %llu slabs holding committed guest memory (%llu of %llu MiB) and %u zero-filled slices; %llu such views\n", static_cast<unsigned long long>(resource.baseAddress), resource.width, resource.height, resource.format, static_cast<int>(resource.dimension), static_cast<int>(resource.tileMode), resource.baseArray, resource.depthOrLastArray, slabs.slabs.size(), static_cast<unsigned long long>(guestBytes / slabs.slabBytes), static_cast<unsigned long long>((slabs.slabs.size() * slabs.slabBytes) >> 20u), static_cast<unsigned long long>(guestBytes >> 20u), zeroed, static_cast<unsigned long long>(count));
}

struct PendingLookup {
    std::shared_ptr<StorageTexture> source;
    bool depthCopy = false;
    bool srgbExpand = false;
    bool blockCopy = false;
    bool repackCopy = false;
};

PendingLookup pendingLookupSource(const Context& context, const GuestTextureResource& resource, std::uint64_t guestBytes, bool depthCompare, bool layerRows = false) {
    PendingLookup lookup;
    lookup.depthCopy = depthCompare && guestBytes >= DepthCopyMinBytes() && Texture::DepthCopyFormat(ResolveTextureFormat(resource.format)) != VK_FORMAT_UNDEFINED && resource.dimension != TextureDimension::k3D;
    lookup.srgbExpand = !depthCompare && SrgbExpandsToRgba8(context, resource.format);
    lookup.source = StorageTexture::FindPending(resource.baseAddress, guestBytes);
    if (layerRows) lookup.source.reset();
    auto& source = lookup.source;
    const auto sampledFormat = resource.dimension == TextureDimension::k3D ? SampledTextureFormat(context, resource.format) : VK_FORMAT_UNDEFINED;
    const bool depthVolume = sampledFormat == VK_FORMAT_D24_UNORM_S8_UINT || sampledFormat == VK_FORMAT_D32_SFLOAT_S8_UINT || (resource.dimension == TextureDimension::k3D && IsUnpackedDepthStencilFormat(resource.format));
    lookup.blockCopy = source != nullptr && !depthCompare && !lookup.srgbExpand && !depthVolume && Texture::CanBlockCopyFrom(*source, resource);
    lookup.repackCopy = source != nullptr && !depthCompare && Texture::CanRepackCopyFrom(*source, resource);
    if (source != nullptr && !lookup.blockCopy && !lookup.repackCopy && (depthCompare ? !lookup.depthCopy || !Texture::CanDepthCopyFrom(*source, resource) : lookup.srgbExpand ? !Texture::CanSrgbExpandFrom(context, *source, resource) : !Texture::CanCopyFrom(*source, resource))) source.reset();
    if (source != nullptr && !StorageImageServesMetadata(*source, resource)) source.reset();
    return lookup;
}

// `guestBytes` is the surface size when the caller described the surface already (0: described here).
std::shared_ptr<Texture> cachedTexture(const Context& context, std::span<const std::uint32_t> words, const GuestTextureResource& requested, VkComponentMapping components, std::uint64_t guestBytes = 0, bool depthCompare = false, VkImageViewType multisampleViewType = VK_IMAGE_VIEW_TYPE_2D, bool layerRows = false, bool tableViewClamp = false, bool unormView = false);

std::shared_ptr<Texture> lookupSampledTexture(const Context& context, std::span<const std::uint32_t> words, const GuestTextureResource& requested, VkComponentMapping components, std::uint64_t guestBytes, bool depthCompare, VkImageViewType multisampleViewType, bool layerRows, bool tableViewClamp, bool unormView) {
    Require(!layerRows || (requested.dimension == TextureDimension::k1DArray && !depthCompare), "only a sampled 1D array is laid out as rows of a 2D image");
    const auto windowed = layerRows ? requested : ArrayLayerWindow(requested, context.limits.maxImageArrayLayers);
    const auto resource = UnmappedArrayViewSlice(windowed);
    struct MarkClamped {
        bool clamped;
        std::uint64_t pushes;
        ~MarkClamped() {
            if (!clamped) return;
            auto& log = lookupLog();
            const auto marked = static_cast<std::ptrdiff_t>(std::min<std::uint64_t>(lookupLogPushes - pushes, log.size()));
            for (auto it = log.end() - marked; it != log.end(); ++it) it->clamped = true;
        }
    } const markClamped{resource.baseAddress != windowed.baseAddress || resource.depthOrLastArray != windowed.depthOrLastArray, lookupLogPushes};
    if (windowed.baseAddress != requested.baseAddress) guestBytes = 0;
    else if (guestBytes != 0 && (resource.baseAddress != windowed.baseAddress || resource.depthOrLastArray != windowed.depthOrLastArray)) guestBytes = SurfaceGuestBytes(resource);
    if (resource.dimension == TextureDimension::k2DMsaa) {
        Require(!depthCompare, "native multisampled depth comparison sampling is not implemented");
        if (auto depth = DepthSurfaceTexture(context, words, resource, components, multisampleViewType)) {
            logLookup({depth.get(), resource, 0, DccKeys::Uncompressed, 0, nullptr, true});
            return depth;
        }
        auto target = MultisampleTargetTexture(context, resource, components, multisampleViewType);
        logLookup({target.get(), resource, 0, DccKeys::Uncompressed, 0, nullptr, true});
        return target;
    }
    if (resource.fmaskCmaskAddress != 0u) {
        Require(!depthCompare, "FMASK depth comparison sampling is not implemented");
        Require(resource.baseArray == 0u && resource.depthOrLastArray == 0u, "native FMASK array sampling is not implemented");
        CompletePendingCpuWrites(context, resource.fmaskCmaskAddress, CmaskBytes(resource.width, resource.height));
        auto native = MultisampleTargetFmaskTexture_nid_no_patch(context, resource, components);
        Require(native != nullptr, "compressed FMASK sampling without a matching resident native target is not implemented");
        return native;
    }
    CaptureTrace::Log("sampled-lookup address=%llx width=%u height=%u dcc=%llx", static_cast<unsigned long long>(resource.baseAddress), resource.width, resource.height, static_cast<unsigned long long>(resource.dccAddress));
    const auto readBytes = guestBytes != 0 ? static_cast<std::size_t>(guestBytes) : (markClamped.clamped ? static_cast<std::size_t>(SurfaceGuestBytes(resource)) : 1u);
    PublishMultisampleColorUnderGpuRead_nid_no_patch(resource.baseAddress, readBytes);
    RequireNoMultisampleTarget(resource.baseAddress, readBytes, "a texture read");
    if (auto* recorder = Recorder::Active(); recorder != nullptr) recorder->BoundKeptBytes();
    Require(!layerRows || !DepthSurfaceAt(resource.baseAddress), "sampling a native depth surface as a 1D array past maxImageArrayLayers is not implemented");
    if (auto depth = layerRows ? nullptr : DepthSurfaceTexture(context, words, resource, components)) {
        logLookup({depth.get(), resource, 0, DccKeys::Uncompressed, 0, nullptr, true});
        return depth;
    }
    const auto depthBitsWidth = words.size() >= 4 ? ShaderRecompiler::DepthBitsTextureWidth(words[1], words[3]) : 0u;
    constexpr auto float32 = static_cast<std::uint32_t>(ShaderRecompiler::IrBufferFormat::Format32Float);
    if (depthBitsWidth == 32u && resource.format != float32) {
        auto bits = resource;
        bits.format = float32;
        return cachedTexture(context, words, bits, components, guestBytes, depthCompare, VK_IMAGE_VIEW_TYPE_2D, layerRows, tableViewClamp, unormView);
    }
    constexpr auto unorm16 = static_cast<std::uint32_t>(ShaderRecompiler::IrBufferFormat::Format16UNorm);
    if (depthBitsWidth == 16u && resource.format != unorm16) {
        auto normalized = resource;
        normalized.format = unorm16;
        return cachedTexture(context, words, normalized, components, guestBytes, depthCompare, VK_IMAGE_VIEW_TYPE_2D, layerRows, tableViewClamp, unormView);
    }
    const auto viewedWindow = [&] {
        const auto window = ViewedArrayWindow(resource, false);
        if (window.baseAddress != resource.baseAddress || resource.dccAddress == 0) return window;
        if (ViewedArrayWindow(resource, true).baseAddress == resource.baseAddress) return window;
        if (TextureClearKeys(resource, guestBytes != 0 ? guestBytes : SurfaceGuestBytes(resource)) != DccKeys::Uncompressed) return window;
        return ViewedArrayWindow(resource, true);
    };
    if (const auto window = viewedWindow(); window.baseAddress != resource.baseAddress) {
        static std::atomic<std::uint64_t> windows{0};
        const auto count = windows.fetch_add(1) + 1;
        if (count <= 5 || (count & (count - 1)) == 0) std::fprintf(stderr, "[gpu] sampled array view 0x%llx (%ux%u format %u, dimension %d, slices %u..%u) served from its viewed slices at 0x%llx; %llu such views\n", static_cast<unsigned long long>(resource.baseAddress), resource.width, resource.height, resource.format, static_cast<int>(resource.dimension), resource.baseArray, resource.depthOrLastArray, static_cast<unsigned long long>(window.baseAddress), static_cast<unsigned long long>(count));
        return cachedTexture(context, words, window, components, 0, depthCompare, VK_IMAGE_VIEW_TYPE_2D, layerRows, tableViewClamp, unormView);
    }
    if (guestBytes == 0) guestBytes = SurfaceGuestBytes(resource);
    const auto residency = depthCompare || layerRows || SrgbExpandsToRgba8(context, resource.format) ? std::nullopt : MinLodResidentLevels(resource);
    const bool residentLevels = residency.has_value() && residency->bytes < guestBytes;
    if (residentLevels) guestBytes = residency->bytes;
    if (guestBytes >= (1ull << 30u)) {
        static std::atomic<std::uint64_t> large{0};
        const auto count = large.fetch_add(1) + 1;
        if (count <= 5 || (count & (count - 1)) == 0) {
            std::fprintf(stderr, "[gpu] sampled view 0x%llx (%ux%u format %u, dimension %d, tile %d, slices %u..%u) covers %llu MiB; %llu such views\n", static_cast<unsigned long long>(resource.baseAddress), resource.width, resource.height, resource.format, static_cast<int>(resource.dimension), static_cast<int>(resource.tileMode), resource.baseArray, resource.depthOrLastArray, static_cast<unsigned long long>(guestBytes >> 20u), static_cast<unsigned long long>(count));
            reportGuestAllocation(resource, guestBytes);
        }
    }
    static const bool disabled = std::getenv("APS5_NO_TEXTURE_CACHE") != nullptr;
    const bool profile = LookupOutcomes::Profiled();
    const auto start = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    std::optional<DccKeys> scanned;
    const auto scanKeys = [&] {
        if (scanned.has_value()) return *scanned;
        if (resource.dccAddress == 0) {
            scanned = DccKeys::Uncompressed;
            return *scanned;
        }
        const auto scanStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        const auto scans = KeyProofCounts().scanned;
        const auto proofs = KeyProofCounts().proved;
        scanned = provedSampledKeys(resource, guestBytes);
        if (KeyProofCounts().scanned != scans) ++sampledLookupKeyScans;
        if (KeyProofCounts().proved != proofs) ++sampledLookupKeyProofs;
        if (profile) LookupOutcomes::Add(LookupOutcomes::DccScan, scanStart);
        return *scanned;
    };
    auto& counters = TextureCounts();
    const auto address = resource.baseAddress;
    const auto bytes = static_cast<std::size_t>(guestBytes);
    static_cast<void>(FlushDepthPlanes(address, bytes));
    // A storage image whose results for this surface (or for a mip chain containing it) are still on
    // the GPU supplies the texture by a view of it; anything else needs those results in guest
    // memory first.
    const bool residentDepth16 = Depth16SurfaceAt(resource.baseAddress);
    auto lookup = pendingLookupSource(context, resource, guestBytes, depthCompare, layerRows);
    if (residentDepth16) lookup.source.reset();
    const bool depthCopy = lookup.depthCopy;
    const bool srgbExpand = lookup.srgbExpand;
    auto source = std::move(lookup.source);
    const bool blockCopy = lookup.blockCopy;
    std::optional<DccKeys> keys;
    bool clearThroughKeys = false;
    if (source != nullptr && resource.dccAddress != 0 && IsDccClear(source->FilledKeys())) {
        keys = scanKeys();
        if (*keys == source->FilledKeys()) {
            std::array<std::byte, 16> probe{};
            if (!FillDccClear(DccClearTextureFormat(resource.format), *keys, resource.dccAlphaOnMsb, probe)) {
                char text[256];
                std::snprintf(text, sizeof(text), "AGC graphics: sampled texture 0x%llx (%ux%u format %u, dcc 0x%llx) reads %s DCC keys filled over its pending image, a clear value the format has no encoding for", static_cast<unsigned long long>(resource.baseAddress), resource.width, resource.height, resource.format, static_cast<unsigned long long>(resource.dccAddress), DccKeysName(*keys));
                throw std::runtime_error(text);
            }
            static const bool traceKeys = std::getenv("APS5_TRACE_DCC_KEYS") != nullptr;
            if (traceKeys) std::fprintf(stderr, "[dcc-keys] sampled 0x%llx through keys 0x%llx reads the %s fill, not the pending image\n", static_cast<unsigned long long>(address), static_cast<unsigned long long>(resource.dccAddress), DccKeysName(*keys));
            source.reset();
            clearThroughKeys = true;
        }
    }
    if (source != nullptr && resource.dccAddress != 0 && (keys.has_value() ? *keys : scanKeys()) == DccKeys::ClearSingle) source.reset();
    if (source != nullptr && resource.dccAddress != 0 && source->Descriptor().dccAddress != resource.dccAddress && (keys.has_value() ? IsDccClear(*keys) : IsDccClear(scanKeys()))) source.reset();

    // Otherwise a surface in host-imported memory is viewed through its cached storage image (made
    // here when there is none): its refresh after a CPU or GPU write is a GPU-direct detile from the
    // import, recorded behind the producer, so no bytes are read or compared on the CPU and nothing
    // waits for the producer. A fast-cleared surface (keys) is viewed only through an image whose own
    // descriptor carries the DCC address (below); it stays a snapshot otherwise, its texels not read.
    if (!residentDepth16 && (!depthCompare || depthCopy) && !layerRows && source == nullptr && !clearThroughKeys && !residentLevels && (SampledFromStorageEligible(context, resource, guestBytes) || ImportGpuWrittenSampledSurface(context, resource, guestBytes))) {

        keys = scanKeys();
        if (*keys == DccKeys::Uncompressed) {
            source = sampledStorageSource(context, resource, guestBytes);
            if (source != nullptr && depthCompare && !Texture::CanDepthCopyFrom(*source, resource)) source.reset();
            if (source != nullptr && srgbExpand && !Texture::CanSrgbExpandFrom(context, *source, resource)) source.reset();
        } else if (!depthCompare && ClearedViewEnabled() && StorageClearAvailable(context, resource.format, resource.dccAlphaOnMsb, *keys)) {
            // A fast-cleared surface is viewed as well, through its image cleared on the GPU (the
            // lookup's Refresh, see StorageTexture::upload), when the image's own descriptor names
            // the same DCC metadata so the refresh sees the keys. A snapshot of the clear texels
            // (filled and uploaded on the CPU, then replaced by a view once results are pending: two
            // 4K uploads per clear at the movie stage) serves the surface otherwise, as before.
            auto candidate = sampledStorageSource(context, resource, guestBytes);
            if (candidate != nullptr && candidate->Descriptor().dccAddress == resource.dccAddress && !AlphaPlacementDiffers(candidate->Descriptor(), resource, *keys)) source = std::move(candidate);
        }
        scanned.reset();
        // The lookup's Refresh may have flushed another image's results over the memory (which
        // marks the keys uncompressed): a surface that stays a snapshot re-reads them behind that
        // flush, as it does behind its own. APS5_NO_KEYS_RESCAN=1 keeps the keys scanned above.
        if (source != nullptr && IsRepackedTextureFormat(resource.format) && !Texture::CanRepackCopyFrom(*source, resource)) source.reset();
        if (source != nullptr && !depthCompare && !srgbExpand && !IsRepackedTextureFormat(resource.format) && !Texture::CanCopyFrom(*source, resource)) source.reset();
        static const bool rescan = std::getenv("APS5_NO_KEYS_RESCAN") == nullptr;
        if (rescan && source == nullptr) keys.reset();
    }
    // Pages of the surface written since they were last collected are stamped now, before any
    // UnchangedSince (here and on a cache hit) looks at them: the checks only compare stamped blocks,
    // so a write the game made since the last walk is invisible until a collect stamps its page. The
    // walk is memoized per packet, so a texture viewed from a storage image repeats it for free.
    auto generation = GuestMemory::CollectWrites(address, bytes);
    if (source != nullptr && !GuestMemory::UnchangedSince(address, bytes, source->GenerationFor(address, bytes))) {
        // The CPU wrote the memory while results were pending: Refresh merges them the usual way.
        refreshForView(*source, resource);
        scanned.reset();
    }
    // Results stored to guest memory just now are stamped newer than `generation`; a snapshot read
    // after them is current at the generation of a second (memoized) collect. The store marks the
    // surface's DCC keys uncompressed, so the keys are read after it.
    const auto flushStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const bool stagedClear = source != nullptr && source->AnyLayerPending() && resource.dccAddress != 0 && source->Descriptor().dccAddress == resource.dccAddress && [&] {
        const auto observedKeys = keys.has_value() ? *keys : scanKeys();
        return IsDccClear(observedKeys) || observedKeys == DccKeys::ClearSingle;
    }();
    bool stagedFlushed = false;
    const bool flushAsked = (source == nullptr || stagedClear) && !clearThroughKeys;
    if (flushAsked && StorageTexture::FlushPending(address, bytes, nullptr, "sampled texture")) {
        if (profile) LookupOutcomes::Add(LookupOutcomes::PendingFlush, flushStart);
        generation = GuestMemory::CollectWrites(address, bytes);
        if (stagedClear) {
            stagedFlushed = true;
            keys = DccKeys::Uncompressed;
        } else {
            keys.reset();
        }
        if (stagedFlushed) source.reset();
    }
    if (flushAsked) scanned.reset();
    if (!keys.has_value()) keys = scanKeys();
    const bool slabbed = source == nullptr && generation == 0 && *keys == DccKeys::Uncompressed && resource.dccAddress == 0 && !depthCompare && !srgbExpand && resource.dimension == TextureDimension::k3D;
    if (disabled) {
        if (source != nullptr && depthCompare) {
            auto texture = std::make_shared<Texture>(context, source, resource, components, Texture::DepthCopyTag{});
            texture->RefreshDepthCopy();
            return texture;
        }
        if (source != nullptr && blockCopy && Texture::CanBlockCopyFrom(*source, resource)) {
            auto texture = std::make_shared<Texture>(context, source, resource, components, Texture::BlockCopyTag{}, unormView);
            texture->RefreshDepthCopy();
            return texture;
        }
        if (source != nullptr && IsRepackedTextureFormat(resource.format)) {
            auto texture = std::make_shared<Texture>(context, source, resource, components, Texture::RepackCopyTag{});
            texture->RefreshDepthCopy();
            return texture;
        }
        if (source != nullptr && srgbExpand) {
            auto texture = std::make_shared<Texture>(context, source, resource, components, Texture::SrgbExpandTag{});
            texture->RefreshDepthCopy();
            return texture;
        }
        if (source != nullptr) return std::make_shared<Texture>(context, source, resource, components);
        if (const auto clear = SampledClearColor(context, resource, *keys, depthCompare)) return std::make_shared<Texture>(context, *context.detiler, resource, components, std::span<const std::byte>{}, false, layerRows, &*clear, std::nullopt, std::span<const HostImportCopy>{}, unormView);
        const auto slabs = slabbed ? committedSlabs(resource, guestBytes, std::nullopt) : std::nullopt;
        if (slabs.has_value()) reportCommittedSlabs(resource, *slabs, guestBytes);
        const auto snapshotSize = snapshotBytes(slabs, bytes);
        if (UploadBufferFirst(context, snapshotSize)) {
            auto staging = std::make_shared<Buffer>(context, snapshotSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
            readSnapshot(resource, *keys, slabs, staging->Bytes());
            return std::make_shared<Texture>(context, *context.detiler, resource, components, std::move(staging), depthCompare, layerRows, packedSlabs(slabs), unormView);
        }
        std::vector<std::byte> snapshot(snapshotSize);
        readSnapshot(resource, *keys, slabs, snapshot);
        return std::make_shared<Texture>(context, *context.detiler, resource, components, snapshot, depthCompare, layerRows, nullptr, packedSlabs(slabs), std::span<const HostImportCopy>{}, unormView);
    }
    auto snapshotGeneration = generation;
    std::optional<std::vector<std::pair<std::uint64_t, std::uint64_t>>> committed;
    if (source == nullptr && generation == 0) {
        std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
        if (const auto partial = GuestMemory::CollectCommittedWrites(address, bytes, ranges); partial != 0) {
            snapshotGeneration = partial;
            committed = std::move(ranges);
        }
    }
    const auto untracked = source == nullptr && generation == 0 && !committed.has_value() && *keys == DccKeys::Uncompressed ? untrackedKey(address, bytes) : std::array<std::uint64_t, 4>{};
    auto slabs = slabbed ? committedSlabs(resource, guestBytes, committed) : std::nullopt;
    const auto snapshotSize = snapshotBytes(slabs, bytes);
    auto& cache = Textures();
    const auto key = MakeTextureKey(context.device, words, components, depthCompare, tableViewClamp, unormView);
    std::lock_guard lock(cache.mutex);
    const CacheHold held(sampledCacheHeld);
    dropUncachedViews(cache);
    std::vector<std::byte> recycled;
    if (auto it = findTexture(cache, key); it != cache.entries.end()) {
        if (it->source != nullptr) {
            // The view follows the storage image, whatever the GPU wrote to it since; guest memory
            // written meanwhile is taken in by refreshing the image. A fast clear the image cannot
            // see (keys, and no pending results to prefer) ends the view: a snapshot holds the clear.
            const bool aliasServed = !stagedFlushed && source != nullptr && source != it->source && *keys == DccKeys::Uncompressed && !RuntimeSwitches::Set(RuntimeSwitch::NoAliasViews) && it->source->IsPendingAlias(*source);
            if (!stagedFlushed && it->surfaceBytes == guestBytes && (source == nullptr || source == it->source || aliasServed) && (source != nullptr || *keys == DccKeys::Uncompressed) && StorageImageServesMetadata(*it->source, resource)) {
                if (aliasServed || !GuestMemory::UnchangedSince(address, bytes, it->source->GenerationFor(address, bytes))) refreshForView(*it->source, resource);
                if (aliasServed) counters.aliasViews.fetch_add(1, std::memory_order_relaxed);
                if (it->texture->IsDepthCopy()) it->texture->RefreshDepthCopy();
                it->keys = *keys;
                touchTexture(cache, it);
                logLookup({it->texture.get(), resource, guestBytes, *keys, 0, it->source.get()});
                reportTextureCounters();
                if (profile) LookupOutcomes::Add(*keys != DccKeys::Uncompressed ? LookupOutcomes::SampledHitClearedView : LookupOutcomes::SampledHitView, start);
                return it->texture;
            }
        } else if (source == nullptr && it->surfaceBytes == guestBytes && it->keys == *keys && it->slabs == slabs && stillCommitted(slabs, it->slabs)) {
            // Unwritten pages need no comparison; partially resident textures compare only committed
            // pages. The compare goes through the flush hook: it waits for recorded work over the
            // surface (counted, and named for the [hooksync] line).
            bool precomparedUsed = false;
            const auto equalsCommitted = [&] {
                const bool digested = !it->slabs.has_value() && it->digestMemo.Digests().size() == GuestMemory::DigestPages(address, bytes) && !it->digestMemo.Digests().empty();
                if (!digested && (it->slabs.has_value() ? it->bytes.size() != snapshotBytes(it->slabs, bytes) : it->bytes.empty())) return false;
                const bool gpuWritePending = Recorder::SnapshotWriteOverlaps(address, bytes);
                if (gpuWritePending) counters.pendingReads.fetch_add(1, std::memory_order_relaxed);
                const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::TextureCompare);
                if (it->slabs.has_value()) return equalsCommittedSlabs(address, *it->slabs, it->bytes);
                if (const auto known = snapshotGeneration == 0 ? TakePrecompared(it->serial) : std::nullopt; known.has_value() && !gpuWritePending && !GuestWritesQueuedIn(address, bytes)) {
                    GuestMemory::FlushGpuWrites(address, bytes);
                    if (digested) counters.digestCompares.fetch_add(1, std::memory_order_relaxed);
                    counters.precompareUsed.fetch_add(1, std::memory_order_relaxed);
                    precomparedUsed = true;
                    return *known;
                }
                if (!digested) return GuestMemory::EqualsCommitted(address, it->bytes);
                counters.digestCompares.fetch_add(1, std::memory_order_relaxed);
                return GuestMemory::EqualsCommittedDigestsOnce(address, bytes, it->digestMemo, gpuWritePending, &Recorder::SnapshotWriteOverlaps, !RuntimeSwitches::Set(RuntimeSwitch::NoDigestAliasMemo));
            };
            const auto unchanged = [&] {
                if (it->committed != committed) return false;
                return committed.has_value() ? !Recorder::SnapshotWriteOverlaps(address, static_cast<std::size_t>(it->surfaceBytes)) && GuestMemory::UnchangedCommittedSince(*committed, it->generation) : GuestMemory::UnchangedSince(address, static_cast<std::size_t>(it->surfaceBytes), it->generation);
            };
            const auto kept = [&] {
                if (untracked[0] == 0) return false;
                const bool same = it->untracked == untracked && !Recorder::SnapshotWriteOverlaps(address, bytes);
                (same ? counters.untrackedKept : counters.untrackedCompared).fetch_add(1, std::memory_order_relaxed);
                return same;
            };
            if ((*keys != DccKeys::Uncompressed && *keys != DccKeys::ClearSingle) || unchanged() || kept() || equalsCommitted()) {
                it->generation = snapshotGeneration;
                it->committed = std::move(committed);
                it->untracked = precomparedUsed ? std::array<std::uint64_t, 4>{} : untracked;
                touchTexture(cache, it);
                LookupRecord record{it->texture.get(), resource, guestBytes, *keys, generation, nullptr};
                if (generation == 0 && it->committed.has_value()) {
                    record.committedGeneration = snapshotGeneration;
                    record.committed = *it->committed;
                }
                logLookup(record);
                reportTextureCounters();
                if (profile) LookupOutcomes::Add(LookupOutcomes::SampledHitSnapshot, start);
                return it->texture;
            }
        }
        if (it->bytes.size() == snapshotSize) recycled = std::move(it->bytes);
        else parkSnapshot(cache, it->bytes);
        eraseTexture(cache, it);
        ++cache.counts.stale;
    }
    const auto clear = source == nullptr ? SampledClearColor(context, resource, *keys, depthCompare) : std::nullopt;
    static const bool sampledImport = std::getenv("APS5_NO_SAMPLED_IMPORT") == nullptr;
    const bool gpuWritten = sampledImport && source == nullptr && !clear && !depthCompare && !layerRows && !residentLevels && !slabs.has_value() && *keys == DccKeys::Uncompressed && Recorder::SnapshotWriteOverlaps(address, bytes);
    const auto gpuSources = gpuWritten ? ExistingHostImportCopies(context, address, bytes) : std::vector<HostImportCopy>{};
    if (source != nullptr || clear.has_value() || !gpuSources.empty()) parkSnapshot(cache, recycled);
    CachedTexture entry{key, address, std::vector<std::byte>{}, nullptr, *keys, snapshotGeneration};
    entry.serial = NextTextureSerial();
    entry.committed = std::move(committed);
    entry.surfaceBytes = bytes;
    entry.slabs = std::move(slabs);
    const auto createTexture = [&](auto&&... args) {
        const CacheHold reclaimable(sampledCacheReclaimable);
        return std::make_shared<Texture>(context, std::forward<decltype(args)>(args)...);
    };
    if (source != nullptr) {
        entry.source = source;
        entry.sourceVersion = source->Version();
        if (depthCompare) {
            entry.texture = createTexture(source, resource, components, Texture::DepthCopyTag{});
            entry.texture->RefreshDepthCopy();
        } else if (blockCopy && Texture::CanBlockCopyFrom(*source, resource)) {
            entry.texture = createTexture(source, resource, components, Texture::BlockCopyTag{}, unormView);
            entry.texture->RefreshDepthCopy();
        } else if (IsRepackedTextureFormat(resource.format)) {
            entry.texture = createTexture(source, resource, components, Texture::RepackCopyTag{});
            entry.texture->RefreshDepthCopy();
        } else if (srgbExpand) {
            entry.texture = createTexture(source, resource, components, Texture::SrgbExpandTag{});
            entry.texture->RefreshDepthCopy();
        } else {
            entry.texture = createTexture(source, resource, components);
        }
        entry.accounted = entry.texture->AllocationBytes();
        if (!source->Cached()) entry.accounted += source->HeldBytes();
        counters.fromStorage.fetch_add(1, std::memory_order_relaxed);
    } else if (clear) {
        entry.texture = createTexture(*context.detiler, resource, components, std::span<const std::byte>{}, false, layerRows, &*clear, std::nullopt, std::span<const HostImportCopy>{}, unormView);
        entry.accounted = entry.texture->AllocationBytes();
        counters.cleared.fetch_add(1, std::memory_order_relaxed);
    } else if (!gpuSources.empty()) {
        entry.texture = createTexture(*context.detiler, resource, components, std::span<const std::byte>{}, false, false, nullptr, std::nullopt, std::span<const HostImportCopy>(gpuSources), unormView);
        entry.accounted = entry.texture->AllocationBytes();
        counters.imported.fetch_add(1, std::memory_order_relaxed);
    } else {
        // Snapshot before the upload so a write racing with it is caught by the next comparison.
        const bool pending = *keys == DccKeys::Uncompressed && Recorder::SnapshotWriteOverlaps(address, bytes);
        if (pending) counters.pendingReads.fetch_add(1, std::memory_order_relaxed);
        if (entry.slabs.has_value()) reportCommittedSlabs(resource, *entry.slabs, guestBytes);
        const bool dropped = *keys == DccKeys::Uncompressed && snapshotSize > SnapshotCompareBytes && (entry.generation != 0 || (!pending && untracked[0] != 0));
        const bool uploadFirst = UploadBufferFirst(context, snapshotSize);
        std::shared_ptr<Buffer> staging;
        if (dropped || uploadFirst) {
            parkSnapshot(cache, recycled);
            expireSpareSnapshots(cache, Recorder::Presents());
            staging = std::make_shared<Buffer>(context, snapshotSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        } else {
            if (recycled.empty()) recycled = spareSnapshot(cache, snapshotSize);
            entry.bytes = recycled.empty() ? std::vector<std::byte>(snapshotSize) : std::move(recycled);
        }
        const auto read = staging != nullptr ? staging->Bytes() : std::span<std::byte>(entry.bytes);
        readSnapshot(resource, *keys, entry.slabs, read);
        if (uploadFirst && !dropped) entry.bytes.assign(read.begin(), read.end());
        if (!pending) entry.untracked = untracked;
        static const bool traceTextures = std::getenv("APS5_TRACE_TEXTURES") != nullptr;
        if (traceTextures) {
            std::size_t nonzero = 0;
            for (std::size_t i = 0; i < read.size(); i += 64) nonzero += read[i] != std::byte{0};
            std::fprintf(stderr, "[texture] 0x%llx %ux%u format %u tile %d: %zu of %zu sampled bytes nonzero\n", static_cast<unsigned long long>(resource.baseAddress), resource.width, resource.height, resource.format, static_cast<int>(resource.tileMode), nonzero, read.size() / 64);
        }
        if (staging != nullptr) entry.texture = createTexture(*context.detiler, resource, components, std::move(staging), depthCompare, layerRows, packedSlabs(entry.slabs), unormView);
        else entry.texture = createTexture(*context.detiler, resource, components, entry.bytes, depthCompare, layerRows, nullptr, packedSlabs(entry.slabs), std::span<const HostImportCopy>{}, unormView);
        entry.accounted = entry.texture->AllocationBytes();
        if (entry.bytes.size() > SnapshotCompareBytes && (entry.generation != 0 || entry.untracked[0] != 0)) parkSnapshot(cache, entry.bytes);
        counters.snapshots.fetch_add(1, std::memory_order_relaxed);
    }
    const auto budget = sampledBudget(context, cache);
    auto texture = entry.texture;
    const auto madeRecord = [&] {
        LookupRecord record{texture.get(), resource, guestBytes, *keys, generation, source.get()};
        if (source == nullptr && generation == 0 && entry.committed.has_value()) {
            record.committedGeneration = entry.generation;
            record.committed = *entry.committed;
        }
        return record;
    };
    auto admissionBudget = budget;
    if (hostAdmissionApplies(context, cache, budget) &&
        (!entry.bytes.empty() || (entry.accounted != 0 && (texture->AllocationHeap() != cache.budgetHeap || (source != nullptr && !source->Cached()))))) {
        admissionBudget = cache.hostAdmissionBudget;
    }
    if (!admitTexture(cache, key, entry.accounted, admissionBudget)) {
        markReleased(texture);
        logLookup(madeRecord());
        reportCacheCounts(cache, budget);
        reportTextureCounters();
        if (profile) LookupOutcomes::Add(source != nullptr ? LookupOutcomes::SampledMadeView : LookupOutcomes::SampledMadeSnapshot, start);
        return texture;
    }
    if (!entry.bytes.empty() && snapshotDigested(*keys, entry.generation, entry.slabs.has_value(), address, entry.bytes.size())) {
        entry.digestMemo.Reset(address, entry.bytes);
        if (entry.bytes.size() > SnapshotCompareBytes) parkSnapshot(cache, entry.bytes);
        else entry.bytes = std::vector<std::byte>{};
        counters.digested.fetch_add(1, std::memory_order_relaxed);
    }
    cache.bytes += entry.accounted;
    entry.present = Recorder::Presents();
    entry.used = std::chrono::steady_clock::now();
    ++cache.counts.inserted;
    logLookup(madeRecord());
    cache.entries.push_front(std::move(entry));
    cache.index[key] = cache.entries.begin();
    if (source != nullptr) cache.views.emplace(source.get(), cache.entries.begin());
    reportCacheCounts(cache, budget);
    reportTextureCounters();
    if (profile) LookupOutcomes::Add(source != nullptr ? LookupOutcomes::SampledMadeView : LookupOutcomes::SampledMadeSnapshot, start);
    return texture;
}

struct SampledLookupKey {
    VkDevice device = VK_NULL_HANDLE;
    std::array<std::uint32_t, 8> words{};
    std::array<std::uint32_t, 8> shape{};
    std::uint64_t address = 0;
    std::uint64_t guestBytes = 0;
    std::uint32_t components = 0;
    std::uint32_t flags = 0;
    bool operator==(const SampledLookupKey&) const = default;
};

struct SampledLookupKeyHash {
    std::size_t operator()(const SampledLookupKey& key) const {
        std::uint64_t hash = 0xcbf29ce484222325ull;
        const auto mix = [&](std::uint64_t value) { hash = (hash ^ value) * 0x100000001b3ull; };
        mix(reinterpret_cast<std::uintptr_t>(key.device));
        for (const auto word : key.words) mix(word);
        for (const auto word : key.shape) mix(word);
        mix(key.address);
        mix(key.guestBytes);
        mix(key.components);
        mix(key.flags);
        return static_cast<std::size_t>(hash);
    }
};

struct SampledLookupProof {
    std::weak_ptr<Texture> texture;
    TextureKey cacheKey;
    LookupRecord record;
    std::uint64_t pendingSerial = 0;
    std::uint64_t imports = 0;
    std::uint64_t allocations = 0;
    std::uint64_t unwatched = 0;
};

struct SampledLookupMemo {
    std::unordered_map<SampledLookupKey, SampledLookupProof, SampledLookupKeyHash> proofs;
    std::uint32_t depth = 0;
};

constexpr std::size_t SampledLookupMemoEntries = 65536;

thread_local SampledLookupMemo* sampledLookupMemoSlot = nullptr;

bool MemoizableSampledLookup(const LookupRecord& record, const Texture& texture) {
    return !record.clamped && record.object == &texture && record.source == nullptr && !record.depth && record.generation != 0 && record.keys == DccKeys::Uncompressed && record.resource.dccAddress == 0 && record.committed.empty() && texture.SharedStorageSource() == nullptr;
}

std::shared_ptr<Texture> provedSampledLookup(const Context& context, SampledLookupProof& proof) {
    auto texture = proof.texture.lock();
    if (texture == nullptr || texture->Released()) return nullptr;
    if (proof.imports != HostImportSetGeneration() || proof.allocations != GuestAllocations::GuestAllocationsGeneration_nid_postfix() || proof.unwatched != GuestMemory::UnwatchSerial()) return nullptr;
    const auto address = proof.record.resource.baseAddress;
    const auto bytes = static_cast<std::size_t>(proof.record.bytes);
    if (DepthSurfaceOverlaps(context.device, address, bytes)) return nullptr;
    if (const auto serial = StorageTexture::PendingSerial(); serial != proof.pendingSerial) {
        const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{address, address + bytes}}};
        if (StorageTexture::AnyPendingOverlaps(range) || StorageTexture::PendingSerial() != serial) return nullptr;
        proof.pendingSerial = serial;
    }
    PublishMultisampleColorUnderGpuRead_nid_no_patch(address, bytes);
    if (GuestMemory::CollectWrites(address, bytes) == 0 || !GuestMemory::UnchangedSince(address, bytes, proof.record.generation)) return nullptr;
    RequireNoMultisampleTarget(address, bytes, "a texture read");
    if (auto* recorder = Recorder::Active(); recorder != nullptr) recorder->BoundKeptBytes();
    return texture;
}

#ifdef _WIN32
void reportHostResidency() {
    static const bool enabled = std::getenv("APS5_TRACE_HOST_MEMORY") != nullptr;
    if (!enabled || sampledCacheHeld != 0 || storageCacheHeld != 0) return;
    static std::atomic<std::int64_t> last{-1000};
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto previous = last.load(std::memory_order_relaxed);
    if (now - previous < 1000 || !last.compare_exchange_strong(previous, now, std::memory_order_relaxed)) return;
    SnapshotsHeld held;
    std::uint64_t spareBytes;
    {
        auto& cache = Textures();
        std::unique_lock lock(cache.mutex, std::try_to_lock);
        if (!lock.owns_lock()) return;
        held = snapshotsHeld(cache);
        spareBytes = cache.spareBytes;
    }
    HostMemoryRange arena{};
    GuestArena::GuestArenaRange_nid_postfix(&arena.base, &arena.bytes);
    const auto split = MeasureHostMemorySplit(std::span(&arena, 1), reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)));
    std::fprintf(stderr, "%s\n", FormatHostMemorySplit(split).c_str());
    std::fprintf(stderr, "[hostmem] sampled snapshot copies %llu bytes, page digests %llu bytes, spare buffers %llu bytes\n", static_cast<unsigned long long>(held.copyBytes), static_cast<unsigned long long>(held.digestBytes), static_cast<unsigned long long>(spareBytes));
}
#endif

std::shared_ptr<Texture> cachedTexture(const Context& context, std::span<const std::uint32_t> words, const GuestTextureResource& requested, VkComponentMapping components, std::uint64_t guestBytes, bool depthCompare, VkImageViewType multisampleViewType, bool layerRows, bool tableViewClamp, bool unormView) {
#ifdef _WIN32
    reportHostResidency();
#endif
    auto& memo = ShaderRecompiler::ThreadOwned(sampledLookupMemoSlot);
    struct Nesting {
        std::uint32_t& depth;
        explicit Nesting(std::uint32_t& value) : depth(value) { ++depth; }
        ~Nesting() { --depth; }
    };
    if (memo.depth != 0 || words.size() > 8 || RuntimeSwitches::Set(RuntimeSwitch::NoSampledLookupMemo)) {
        const Nesting nested(memo.depth);
        return lookupSampledTexture(context, words, requested, components, guestBytes, depthCompare, multisampleViewType, layerRows, tableViewClamp, unormView);
    }
    const Nesting outer(memo.depth);
    SampledLookupKey key;
    key.device = context.device;
    std::copy(words.begin(), words.end(), key.words.begin());
    key.shape = {requested.width, requested.height, requested.depthOrLastArray, requested.baseArray, requested.mipCount, requested.baseLevel, requested.format, static_cast<std::uint32_t>(requested.dimension)};
    key.address = requested.baseAddress;
    key.guestBytes = guestBytes;
    key.components = static_cast<std::uint32_t>(components.r) | (static_cast<std::uint32_t>(components.g) << 8u) | (static_cast<std::uint32_t>(components.b) << 16u) | (static_cast<std::uint32_t>(components.a) << 24u);
    key.flags = (depthCompare ? 1u : 0u) | (layerRows ? 2u : 0u) | (tableViewClamp ? 1u << 31u : 0u) | (unormView ? 1u << 30u : 0u) | (static_cast<std::uint32_t>(multisampleViewType) << 2u);
    if (const auto found = memo.proofs.find(key); found != memo.proofs.end()) {
        if (auto texture = provedSampledLookup(context, found->second)) {
            auto& cache = Textures();
            std::lock_guard lock(cache.mutex);
            if (const auto it = findTexture(cache, found->second.cacheKey); it != cache.entries.end() && it->texture == texture) {
                touchTexture(cache, it);
                logLookup(found->second.record);
                return texture;
            }
        }
        memo.proofs.erase(found);
    }
    const auto pendingSerial = StorageTexture::PendingSerial();
    const auto imports = HostImportSetGeneration();
    const auto allocations = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
    const auto unwatched = GuestMemory::UnwatchSerial();
    const auto pushes = lookupLogPushes;
    auto texture = lookupSampledTexture(context, words, requested, components, guestBytes, depthCompare, multisampleViewType, layerRows, tableViewClamp, unormView);
    if (texture == nullptr || lookupLogPushes != pushes + 1 || lookupLog().empty()) return texture;
    const auto& record = lookupLog().back();
    if (!MemoizableSampledLookup(record, *texture) || StorageTexture::PendingSerial() != pendingSerial || HostImportSetGeneration() != imports || GuestAllocations::GuestAllocationsGeneration_nid_postfix() != allocations || GuestMemory::UnwatchSerial() != unwatched || DepthSurfaceOverlaps(context.device, record.resource.baseAddress, record.bytes)) return texture;
    if (memo.proofs.size() >= SampledLookupMemoEntries) memo.proofs.clear();
    memo.proofs.insert_or_assign(key, SampledLookupProof{texture, MakeTextureKey(context.device, words, components, depthCompare, tableViewClamp, unormView), record, pendingSerial, imports, allocations, unwatched});
    return texture;
}

// Storage images stay on the GPU between dispatches: while guest memory still holds what an image was
// last uploaded from or written back as, its next use skips the upload and detile.
struct StorageKey {
    VkDevice device;
    std::array<std::uint32_t, 11> words;
    bool operator==(const StorageKey&) const = default;
};

struct StorageKeyHash {
    std::size_t operator()(const StorageKey& key) const noexcept {
        return static_cast<std::size_t>(hashWords(14695981039346656037ull ^ reinterpret_cast<std::uintptr_t>(key.device), key.words.data(), key.words.size()));
    }
};

struct CachedStorageTexture {
    StorageKey key;
    std::uint32_t mip;
    std::shared_ptr<StorageTexture> texture;
    std::uint64_t accounted = 0;
    std::uint64_t lastPresent = 0;
    std::uint64_t lastSubmission = 0;
    std::uint64_t lastHold = 0;
};

struct StalledRelease {
    std::uint64_t submissions = 0;
    std::uint64_t keep = 1;
};

const StalledRelease& stalledRelease() {
    static const StalledRelease rule = [] {
        StalledRelease parsed;
        const char* text = std::getenv("APS5_STORAGE_RELEASE_STALLED");
        if (text == nullptr) return parsed;
        char* end = nullptr;
        constexpr std::uint64_t Most = std::uint64_t{1} << 32u;
        parsed.submissions = std::min<std::uint64_t>(std::strtoull(text, &end, 10), Most);
        if (end != nullptr && *end == ',') {
            if (const auto keep = std::strtoull(end + 1, nullptr, 10); keep != 0u) parsed.keep = std::min<std::uint64_t>(keep, Most);
        }
        return parsed;
    }();
    return rule;
}

struct StalledStretch {
    std::uint64_t present = 0;
    std::uint64_t released = 0;
    std::uint64_t remade = 0;
    std::uint64_t printedReleased = 0;
    std::uint64_t printedRemade = 0;
    std::chrono::steady_clock::time_point printed{};
    std::unordered_map<StorageKey, std::uint64_t, StorageKeyHash> releasedAt;
};

// As TextureCache: use order with a hash index by key, plus one by image for StorageImageCached.
struct StorageTextureCache {
    AgcDriver::Mutex mutex;
    std::list<CachedStorageTexture> entries;
    std::unordered_map<StorageKey, std::list<CachedStorageTexture>::iterator, StorageKeyHash> index;
    std::unordered_map<const StorageTexture*, std::list<CachedStorageTexture>::iterator> byImage;
    std::atomic<std::uint64_t> bytes{0};
    std::mutex deviceBytesMutex;
    std::unordered_map<VkDevice, std::uint64_t> deviceBytes;
    std::atomic<std::uint64_t> allRecentAtPresent{0};
    std::atomic<std::uint64_t> reclaimScans{0};
    std::uint64_t hold = 0;
    std::optional<StorageKey> firstHoldKey;
    std::unordered_set<StorageKey, StorageKeyHash> otherHoldKeys;
    std::size_t peak = 0;
    std::uint64_t peakPresent = 0;
    StalledStretch stalled;
};

constexpr std::size_t StorageEntriesFloor = 2048;
constexpr std::uint64_t StoragePeakDecayPresents = 64;

void decayStoragePeak(StorageTextureCache& cache, std::uint64_t present) {
    for (auto elapsed = std::min(present - cache.peakPresent, StoragePeakDecayPresents); elapsed != 0; --elapsed) cache.peak -= cache.peak / 16u;
    cache.peakPresent = present;
}

void touchStorageHold(StorageTextureCache& cache, CachedStorageTexture& entry) {
    if (storageEntries() || !GuestMemory::GpuMutex().HeldByThisThread()) return;
    const auto hold = GuestMemory::GpuHoldSerial();
    if (hold != cache.hold) {
        cache.hold = hold;
        cache.firstHoldKey.reset();
        cache.otherHoldKeys.clear();
    }
    if (entry.lastHold == hold) return;
    entry.lastHold = hold;
    if (!cache.firstHoldKey) {
        cache.firstHoldKey = entry.key;
    } else if (*cache.firstHoldKey == entry.key || !cache.otherHoldKeys.insert(entry.key).second) {
        return;
    }
    decayStoragePeak(cache, Recorder::Presents());
    cache.peak = std::max(cache.peak, cache.otherHoldKeys.size() + 1u);
}

std::size_t storageAllocationLimit(const Context& context) {
    return context.limits.maxMemoryAllocationCount != 0 ? std::max<std::size_t>(1, context.limits.maxMemoryAllocationCount / 2u) : StorageEntriesFloor;
}

void noteStalledStretch(StorageTextureCache& cache, std::uint64_t present) {
    auto& stretch = cache.stalled;
    const bool ended = present != stretch.present;
    if (stretch.released != stretch.printedReleased || stretch.remade != stretch.printedRemade) {
        const auto now = std::chrono::steady_clock::now();
        if (ended || now - stretch.printed >= std::chrono::seconds(10)) {
            AgcDriver::ProfilePrint_nid_no_patch("[storage-stalled] stretch without a present after present %llu (%s): %llu storage images released by submission recency (APS5_STORAGE_RELEASE_STALLED=%llu,%llu), %llu of them made again within %llu submissions\n", static_cast<unsigned long long>(stretch.present), ended ? "ended" : "running", static_cast<unsigned long long>(stretch.released), static_cast<unsigned long long>(stalledRelease().submissions), static_cast<unsigned long long>(stalledRelease().keep), static_cast<unsigned long long>(stretch.remade), static_cast<unsigned long long>(4u * stalledRelease().keep));
            stretch.printedReleased = stretch.released;
            stretch.printedRemade = stretch.remade;
            stretch.printed = now;
        }
    }
    if (!ended) return;
    stretch.present = present;
    stretch.released = stretch.printedReleased = 0;
    stretch.remade = stretch.printedRemade = 0;
    stretch.releasedAt.clear();
}

StorageTextureCache& StorageTextures() {
    static StorageTextureCache cache;
    return cache;
}

std::uint64_t storageCacheBytes() {
    return StorageTextures().bytes.load(std::memory_order_relaxed);
}

std::uint64_t storageCacheBytes(VkDevice device) {
    auto& cache = StorageTextures();
    std::lock_guard lock(cache.deviceBytesMutex);
    const auto found = cache.deviceBytes.find(device);
    return found == cache.deviceBytes.end() ? 0 : found->second;
}

void countStorageBytes(StorageTextureCache& cache, const CachedStorageTexture& entry, bool added) {
    std::lock_guard lock(cache.deviceBytesMutex);
    if (added) {
        cache.deviceBytes.try_emplace(entry.key.device, 0).first->second += entry.accounted;
        cache.bytes += entry.accounted;
        return;
    }
    cache.bytes -= entry.accounted;
    const auto found = cache.deviceBytes.find(entry.key.device);
    if (found == cache.deviceBytes.end()) return;
    found->second -= std::min(found->second, entry.accounted);
    if (found->second == 0) cache.deviceBytes.erase(found);
}

std::list<CachedStorageTexture>::iterator findStorage(StorageTextureCache& cache, const StorageKey& key) {
    if (TextureHashEnabled()) {
        const auto found = cache.index.find(key);
        return found == cache.index.end() ? cache.entries.end() : found->second;
    }
    for (auto it = cache.entries.begin(); it != cache.entries.end(); ++it) {
        if (it->key == key) return it;
    }
    return cache.entries.end();
}

std::list<CachedStorageTexture>::iterator findStorageByImage(StorageTextureCache& cache, VkDevice device, const StorageTexture* image) {
    if (TextureHashEnabled()) {
        const auto found = cache.byImage.find(image);
        return found == cache.byImage.end() || found->second->key.device != device ? cache.entries.end() : found->second;
    }
    for (auto it = cache.entries.begin(); it != cache.entries.end(); ++it) {
        if (it->key.device == device && it->texture.get() == image) return it;
    }
    return cache.entries.end();
}

enum class StorageEviction { Evict, Replace, Detach };

// Evicts an entry: its pending results go to guest memory first (the image may die with the entry).
std::shared_ptr<StorageTexture> evictStorage(StorageTextureCache& cache, std::list<CachedStorageTexture>::iterator it, StorageEviction kind = StorageEviction::Evict, const char* reason = "cache eviction") {
    auto texture = it->texture;
    it->texture->SetCached(false);
    noteUncached(it->texture);
    if (kind == StorageEviction::Evict) it->texture->Evict(reason);
    else if (kind == StorageEviction::Replace) it->texture->Flush(reason);
    else it->texture->Detach();
    countStorageBytes(cache, *it, false);
    cache.index.erase(it->key);
    cache.byImage.erase(it->texture.get());
    cache.entries.erase(it);
    OverBudgetReclaimScope::Invalidate();
    return texture;
}

// Storage images are shared by every descriptor of one surface (address, extent, layers, format, tile
// mode): the image holds the whole mip chain, and render targets in the same memory attach to it.
std::array<std::uint32_t, 11> SurfaceKey(const Context& context, const GuestTextureResource& resource) {
    // Guest formats that store in the same Vulkan format share the image (views carry the difference).
    const std::uint32_t gcnFlags = (resource.mipCount > 1u && resource.gcnPow2Pad ? 1u : 0u) | (resource.gcnLinearGeneral ? 2u : 0u) | (resource.mipCount > 1u ? resource.gcnAllocatedSlices << 2u : 0u);
    return {static_cast<std::uint32_t>(resource.baseAddress | resource.pipeBankXor), static_cast<std::uint32_t>(resource.baseAddress >> 32u), resource.width, resource.height, (resource.depthOrLastArray << 16u) | (resource.mipCount & 0xffffu), (static_cast<std::uint32_t>(resource.tileMode) << 12u) | (static_cast<std::uint32_t>(StorageDimension(resource)) << 20u), resource.baseArray, static_cast<std::uint32_t>(StorageFormatForGuest(context, resource.format)), resource.linearPitch, resource.gcnPitch, gcnFlags};
}

struct ExtendedSurfaces {
    AgcDriver::Mutex mutex;
    std::map<std::array<std::uint32_t, 11>, std::uint32_t> levels;
    std::atomic<bool> any{false};
};

ExtendedSurfaces& ExtendedChains() {
    static ExtendedSurfaces surfaces;
    return surfaces;
}

std::uint32_t AllocatedLevels(const GuestTextureResource& resource) {
    return resource.allocatedMipCount != 0 ? resource.allocatedMipCount : resource.mipCount;
}

GuestTextureResource StorageSurface(const Context& context, const GuestTextureResource& viewed) {
    auto& surfaces = ExtendedChains();
    const bool extended = viewed.mipCount > AllocatedLevels(viewed);
    if (!extended && !surfaces.any.load(std::memory_order_acquire)) return viewed;
    auto surface = viewed;
    surface.mipCount = AllocatedLevels(viewed);
    const auto identity = SurfaceKey(context, surface);
    std::lock_guard lock(surfaces.mutex);
    if (extended) {
        auto& levels = surfaces.levels[identity];
        levels = std::max(levels, viewed.mipCount);
        surfaces.any.store(true, std::memory_order_release);
        surface.mipCount = levels;
    } else if (const auto it = surfaces.levels.find(identity); it != surfaces.levels.end()) {
        surface.mipCount = it->second;
    } else {
        surface.mipCount = viewed.mipCount;
    }
    return surface;
}

struct WrittenStorage {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> bytes;
    std::vector<WrittenStorageExtent> extents;
};

static WrittenStorage WrittenStorageBytes(const GuestTextureResource& viewed, std::uint32_t mip) {
    WrittenStorage written;
    const auto geometry = DescribeSurface(viewed);
    if (geometry.thick || mip >= geometry.mips.size()) return written;
    const auto& level = geometry.mips[mip];
    const auto bytesPerElement = BytesPerElement(viewed.format);
    const auto covered = CoveredMipBytes(viewed.tileMode, bytesPerElement, level);
    const bool blocks = viewed.tileMode != TextureTileMode::kLinear && !level.tail;
    const auto first = geometry.layers > 1u && geometry.imageDepth <= 1u ? std::min(viewed.baseArray, geometry.layers) : 0u;
    for (auto layer = first; layer < geometry.layers; ++layer) {
        if (!geometry.HasLayer(mip, layer)) continue;
        const auto begin = viewed.baseAddress + geometry.GuestOffset(layer, level);
        for (const auto& [rangeBegin, rangeEnd] : covered) {
            if (!written.bytes.empty() && written.bytes.back().second == begin + rangeBegin) written.bytes.back().second = begin + rangeEnd;
            else written.bytes.emplace_back(begin + rangeBegin, begin + rangeEnd);
        }
        if (blocks) written.extents.push_back({begin, level.width, level.height, bytesPerElement, ThinBlockLayout(viewed.tileMode, bytesPerElement), level.blocksPerRow});
    }
    return written;
}

static bool OverwriteAliased(std::span<const CompiledShader> shaders, const ShaderRecompiler::DescriptorBinding& self, std::uint32_t selfElement, const std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges) {
    const auto touches = [&](std::uint64_t begin, std::uint64_t bytes) {
        return std::any_of(ranges.begin(), ranges.end(), [&](const auto& range) { return begin < range.second && range.first < begin + bytes; });
    };
    for (const auto& shader : shaders) {
        if (shader.program == nullptr) return true;
        for (const auto& binding : shader.program->bindings) {
            switch (binding.role) {
            case ShaderRecompiler::DescriptorRole::GuestImages: {
                if (binding.count == 0u) break;
                const auto elementWords = binding.guestDescriptor.size() / binding.count;
                if (elementWords < 8u) return true;
                for (std::uint32_t element = 0; element < binding.count; ++element) {
                    if (&binding == &self && element == selfElement) continue;
                    const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * elementWords, 8u);
                    if (IsNullTextureResource(words)) continue;
                    const auto resource = DecodeTextureResource(words);
                    if (touches(resource.baseAddress, DescribeSurface(resource).guestBytes)) return true;
                }
                break;
            }
            case ShaderRecompiler::DescriptorRole::GuestBuffers:
                if (binding.guestDescriptor.size() != static_cast<std::size_t>(binding.count) * 4u) return true;
                for (std::uint32_t element = 0; element < binding.count; ++element) {
                    const auto* words = binding.guestDescriptor.data() + static_cast<std::size_t>(element) * 4u;
                    const auto base = std::uint64_t{words[0]} | (std::uint64_t{words[1] & 0xffffu} << 32u);
                    auto bytes = ShaderResources::GuestBufferBytes(binding, element);
                    if (element < binding.bufferExtent.size()) bytes = std::max<std::uint64_t>(bytes, binding.bufferExtent[element]);
                    if (touches(base, std::max<std::uint64_t>(bytes, 1u))) return true;
                }
                break;
            case ShaderRecompiler::DescriptorRole::GuestSamplers:
            case ShaderRecompiler::DescriptorRole::SamplerTable:
            case ShaderRecompiler::DescriptorRole::Gds:
            case ShaderRecompiler::DescriptorRole::FaultBuffer:
            case ShaderRecompiler::DescriptorRole::ShaderData:
            case ShaderRecompiler::DescriptorRole::FlattenedSrt:
                break;
            default:
                return true;
            }
        }
    }
    return false;
}

static std::optional<StorageTexture::OverwriteClaim> OverwriteClaimFor(std::span<const CompiledShader> shaders, const ShaderRecompiler::DescriptorBinding& binding, std::uint32_t element, const GuestTextureResource& resource, std::uint32_t mip, bool firstLayer) {
    if (!RuntimeSwitches::Set(RuntimeSwitch::ProvenOverwrite)) return std::nullopt;
    const auto* dispatch = OverwriteDispatch();
    if (dispatch == nullptr || element >= binding.imageOverwrites.size() || !binding.imageOverwrites[element].proved) return std::nullopt;
    if (firstLayer || resource.dimension != TextureDimension::k2D || resource.dccAddress != 0 || mip != resource.baseLevel || mip >= resource.mipCount) return std::nullopt;
    const auto width = std::max(1u, resource.width >> mip);
    const auto height = std::max(1u, resource.height >> mip);
    if (!ShaderRecompiler::ImageOverwriteCovers(binding.imageOverwrites[element], *dispatch, width, height)) return std::nullopt;
    auto written = WrittenStorageBytes(resource, mip);
    if (written.bytes.empty() || OverwriteAliased(shaders, binding, element, written.bytes)) return std::nullopt;
    return StorageTexture::OverwriteClaim{resource.baseAddress, resource.width, resource.height, std::move(written.bytes)};
}

static std::vector<std::pair<std::uint64_t, std::uint64_t>> WrittenVolumeBytes(const GuestTextureResource& viewed, std::uint32_t mip) {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> written;
    if (viewed.gcnPitch != 0) return written;
    const auto geometry = DescribeSurface(viewed);
    if (!geometry.thick || mip >= geometry.mips.size() || geometry.mips[mip].tail) return written;
    const auto& level = geometry.mips[mip];
    const auto bytesPerElement = BytesPerElement(viewed.format);
    const auto block = ThickBlockExtent(viewed.tileMode, bytesPerElement);
    const auto blockBytes = static_cast<std::uint64_t>(block[0]) * block[1] * block[2] * bytesPerElement;
    const auto wholeColumns = level.width / block[0];
    const auto wholeRows = level.height / block[1];
    const auto wholeSlabs = std::max(geometry.imageDepth >> mip, 1u) / block[2];
    for (std::uint32_t slab = 0; slab < wholeSlabs && wholeColumns != 0; ++slab) {
        const auto slabBegin = viewed.baseAddress + geometry.GuestOffset(slab * block[2], level);
        for (std::uint32_t row = 0; row < wholeRows; ++row) {
            const auto begin = slabBegin + static_cast<std::uint64_t>(row) * level.blocksPerRow * blockBytes;
            const auto end = begin + wholeColumns * blockBytes;
            if (!written.empty() && written.back().second == begin) written.back().second = end;
            else written.emplace_back(begin, end);
        }
    }
    return written;
}

static void claimPartlyStoredBlocks(const GuestTextureResource& viewed, std::uint32_t mip, bool firstLayer, MultisampleStoreClaims& claims) {
    const auto geometry = DescribeSurface(viewed);
    if (viewed.dimension == TextureDimension::k3D || mip >= geometry.mips.size()) return;
    const auto& level = geometry.mips[mip];
    const auto bytesPerElement = BytesPerElement(viewed.format);
    const auto first = geometry.layers > 1u ? std::min(viewed.baseArray, geometry.layers) : 0u;
    const auto end = firstLayer ? std::min(first + 1u, geometry.layers) : geometry.layers;
    for (auto layer = first; layer < end; ++layer) {
        if (!geometry.HasLayer(mip, layer)) continue;
        const auto begin = viewed.baseAddress + geometry.GuestOffset(layer, level);
        for (const auto element : PartlyCoveredBlockElements(viewed.tileMode, bytesPerElement, level, layer, viewed.pipeBankXor)) claims.Claim(begin + element, bytesPerElement);
    }
}

static void claimStoredMultisampleMemory(const Context& context, const GuestTextureResource& resource, std::uint64_t guestBytes, std::uint32_t mip, bool firstLayer, MultisampleStoreClaims& claims) {
    if (!MultisampleColorTargetOverlaps(resource.baseAddress, guestBytes)) return;
    static_cast<void>(StorageFormatForGuest(context, resource.format));
    const auto viewed = ArrayLayerWindow(resource, context.limits.maxImageArrayLayers);
    for (const auto& [begin, end] : WrittenStorageBytes(viewed, mip).bytes) claims.Claim(begin, end - begin);
    for (const auto& [begin, end] : WrittenVolumeBytes(viewed, mip)) claims.Claim(begin, end - begin);
    claimPartlyStoredBlocks(viewed, mip, firstLayer, claims);
}

static GuestTextureResource storageViewWindow(const Context& context, const GuestTextureResource& requested) {
    static const bool wholeArray = std::getenv("APS5_NO_STORAGE_VIEW_WINDOW") != nullptr;
    return ArrayLayerWindow(wholeArray ? requested : ViewedArrayWindow(requested, false), context.limits.maxImageArrayLayers);
}

static void retireStoredDepth(const Context& context, const GuestTextureResource& viewed, std::uint64_t viewedBytes, std::uint32_t mip) {
    if (!DepthSurfaceOverlaps(context.device, viewed.baseAddress, viewedBytes)) return;
    const auto storage = WrittenStorageBytes(viewed, mip);
    RetireCoveredDepthSurfaces(context.device, storage.bytes, storage.extents);
}

static void retireRepeatedStoredDepth(const Context& context, const StorageTexture& image, const GuestTextureResource& requested, std::uint32_t mip) {
    if (mip == 0 && !image.Cached()) return;
    const auto viewed = storageViewWindow(context, requested);
    retireStoredDepth(context, viewed, SurfaceGuestBytes(viewed), mip);
}

// `guestBytes` is the surface size when the caller described the surface already (0: described here).
std::shared_ptr<StorageTexture> cachedStorageTexture(const Context& context, std::span<const std::uint32_t> words, const GuestTextureResource& requested, std::uint32_t mip, std::uint64_t guestBytes, bool written, std::optional<std::pair<std::uint32_t, std::uint32_t>> layers) {
    const auto whole = ArrayLayerWindow(requested, context.limits.maxImageArrayLayers);
    const auto wholeBytes = whole.baseAddress == requested.baseAddress && guestBytes != 0 ? guestBytes : SurfaceGuestBytes(whole);
    const auto viewed = layers ? whole : storageViewWindow(context, requested);
    if (viewed.baseAddress != requested.baseAddress) guestBytes = 0;
    Require(viewed.dimension != TextureDimension::k2DMsaa, "storage image access to a multisampled texture is not implemented");
    const auto viewedBytes = viewed.baseAddress == whole.baseAddress ? wholeBytes : SurfaceGuestBytes(viewed);
    PublishMultisampleColorUnderGpuRead_nid_no_patch(whole.baseAddress, static_cast<std::size_t>(wholeBytes));
    RequireNoMultisampleTarget(whole.baseAddress, static_cast<std::size_t>(wholeBytes), "a storage image access", DepthReadCause::Reuse);
    if (auto depth = DepthSurfaceStorage(context, words, whole, mip)) return depth;
    if (viewedBytes >= (1ull << 30u)) {
        static std::atomic<std::uint64_t> large{0};
        const auto count = large.fetch_add(1) + 1;
        if (count <= 5 || (count & (count - 1)) == 0) {
            std::fprintf(stderr, "[gpu] storage view 0x%llx (%ux%u format %u, dimension %d, tile %d, slices %u..%u, mip %u) covers %llu MiB; %llu such views\n", static_cast<unsigned long long>(viewed.baseAddress), viewed.width, viewed.height, viewed.format, static_cast<int>(viewed.dimension), static_cast<int>(viewed.tileMode), viewed.baseArray, viewed.depthOrLastArray, mip, static_cast<unsigned long long>(viewedBytes >> 20u), static_cast<unsigned long long>(count));
            reportGuestAllocation(viewed, viewedBytes);
        }
    }
    static const bool disabled = std::getenv("APS5_NO_TEXTURE_CACHE") != nullptr;
    if ((DepthPlanesStale() || written) && (written || !layers || disabled)) static_cast<void>(FlushDepthPlanes(viewed.baseAddress, static_cast<std::size_t>(viewedBytes), written ? DepthPlaneScope::Whole : DepthPlaneScope::Overlapped, PublishScope::None));
    if (written) retireStoredDepth(context, viewed, viewedBytes, mip);
    if (disabled) return StorageTexture::Create(context, *context.detiler, viewed, mip);
    static_cast<void>(words);
    auto* recorder = Recorder::Active();
    if (recorder != nullptr) recorder->BoundKeptBytes();
    const bool profile = LookupOutcomes::Profiled();
    auto start = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    auto& counters = TextureCounts();
    const auto resource = StorageSurface(context, viewed);
    const StorageKey key{context.device, SurfaceKey(context, resource)};
    auto& cache = StorageTextures();
    struct Eviction {
        std::shared_ptr<StorageTexture> image;
        bool resourcesRemoved = false;
    };
    std::vector<Eviction> evicted;
    std::vector<std::shared_ptr<ShaderResources>> evictedResources;
    std::shared_ptr<StorageTexture> texture;
    {
        std::lock_guard lock(cache.mutex);
        const CacheHold held(storageCacheHeld);
        if (resource.mipCount > AllocatedLevels(resource)) {
            auto allocated = resource;
            allocated.mipCount = AllocatedLevels(resource);
            if (const auto found = findStorage(cache, {context.device, SurfaceKey(context, allocated)}); found != cache.entries.end()) evicted.emplace_back(evictStorage(cache, found, StorageEviction::Replace));
        }
        auto it = findStorage(cache, key);
        if (it != cache.entries.end() && AlphaPlacementConflicts(*it->texture, resource)) {
            evicted.emplace_back(evictStorage(cache, it));
            it = cache.entries.end();
        }
        std::shared_ptr<StorageTexture> detached;
        if (it != cache.entries.end() && !StorageImageServesMetadata(*it->texture, resource)) {
            detached = evictStorage(cache, it, StorageEviction::Detach);
            evicted.emplace_back(detached);
            it = cache.entries.end();
        }
        if (it != cache.entries.end()) {
            if (layers) it->texture->RefreshLayers(layers->first, layers->second);
            else it->texture->Refresh();
            cache.entries.splice(cache.entries.begin(), cache.entries, it);
            it->lastPresent = Recorder::Presents();
            it->lastSubmission = Recorder::SubmittedBatches();
            touchStorageHold(cache, *it);
            texture = it->texture;
            if (TextureCountersReported()) counters.storageHits.fetch_add(1, std::memory_order_relaxed);
            if (profile) LookupOutcomes::Add(LookupOutcomes::StorageHit, start);
        } else {
            const bool hasRecordedWork = recorder != nullptr && (recorder->Recording() ||
                (GuestMemory::GpuMutex().HeldByThisThread() && recorder->InFlightBatches() != 0));
            if (guestBytes == 0) guestBytes = SurfaceGuestBytes(resource);
            bool flushed = false;
            auto handOver = StorageTexture::PrepareCreation(context, resource, guestBytes, std::move(detached), flushed);
            if (flushed && profile) start = LookupOutcomes::Add(LookupOutcomes::PendingFlush, start);
            std::shared_ptr<StorageTexture> created;
            {
                const CacheHold reclaimable(storageCacheReclaimable);
                auto made = resource;
                made.dimension = StorageDimension(made);
                created = StorageTexture::Create(context, *context.detiler, made, mip);
            }
            created->AdoptHandOver(std::move(handOver));
            CachedStorageTexture entry{key, mip, std::move(created)};
            entry.lastPresent = Recorder::Presents();
            entry.lastSubmission = Recorder::SubmittedBatches();
            if (stalledRelease().submissions != 0u) {
                noteStalledStretch(cache, entry.lastPresent);
                if (const auto released = cache.stalled.releasedAt.find(key); released != cache.stalled.releasedAt.end()) {
                    if (entry.lastSubmission - released->second <= 4u * stalledRelease().keep) ++cache.stalled.remade;
                    cache.stalled.releasedAt.erase(released);
                }
            }
            static const bool keepNew = std::getenv("APS5_NO_KEEP_NEW_STORAGE") == nullptr;
            if (auto* recorder = Recorder::Active(); keepNew && recorder != nullptr && GuestMemory::GpuMutex().HeldByThisThread() && recorder->Recording()) recorder->Keep(entry.texture);
            entry.accounted = entry.texture->HeldBytes();
            const auto present = Recorder::Presents();
            const auto configuredCap = storageEntries();
            const auto allocations = storageAllocationLimit(context);
            touchStorageHold(cache, entry);
            if (!configuredCap) decayStoragePeak(cache, present);
            const auto cap = configuredCap.value_or(std::min(allocations, std::max(StorageEntriesFloor, cache.peak + cache.peak / 4u)));
            std::size_t capped = 0;
            std::uint64_t releasing = 0;
            auto scan = cache.entries.end();
            const auto budgetHeap = largestDeviceLocalHeap(context.BudgetMemory());
            const auto heapRequired = [&] {
                const auto live = liveStorageBytes(context, budgetHeap);
                return live - std::min(live, releasing);
            };
            const auto relievesHeap = [&](const CachedStorageTexture& cached) {
                return !budgetHeap || (cached.key.device == context.device && cached.texture->HeldBytesOn(*budgetHeap) != 0u);
            };
            std::uint64_t cachedLimit = 0;
            auto budget = storageBudget(context, heapRequired(), nullptr, false, &cachedLimit);
            if (heapRequired() > budget && present != 0u) {
                const auto oldest = std::find_if(cache.entries.rbegin(), cache.entries.rend(), relievesHeap);
                if (oldest != cache.entries.rend() && std::max(oldest->lastPresent, oldest->texture->ProvedPresent()) + 1u >= present) budget = storageBudget(context, heapRequired(), nullptr, true, &cachedLimit);
            }
            while (scan != cache.entries.begin()) {
                const auto required = heapRequired();
                const bool heapOver = required > budget;
                const bool limitOver = storageCacheBytes(context.device) + entry.accounted > cachedLimit;
                const bool atAllocationLimit = !configuredCap && cache.entries.size() >= allocations;
                const bool budgetOver = heapOver || limitOver;
                const bool countOver = cache.entries.size() >= cap && (atAllocationLimit || capped != StorageCapEvictionsPerSurface);
                if (!budgetOver && !countOver) break;
                const auto back = std::prev(scan);
                const bool overBudget = (heapOver && relievesHeap(*back)) || (limitOver && back->key.device == context.device);
                if (budgetOver && !overBudget && !countOver) {
                    scan = back;
                    continue;
                }
                const bool keptFromCap = !overBudget && !atAllocationLimit && ((!configuredCap && GuestMemory::GpuMutex().HeldByThisThread() && back->lastHold == cache.hold) ||
                    (present != 0u && back->lastPresent + StorageTexture::CapIdlePresents >= present));
                if (keptFromCap) {
                    if (!budgetOver) break;
                    scan = back;
                    continue;
                }
                if (!overBudget && !atAllocationLimit && present != 0u) {
                    if (back->texture->ProvedPresent() + StorageTexture::CapIdlePresents >= present) {
                        back->lastPresent = present;
                        back->lastSubmission = Recorder::SubmittedBatches();
                        cache.entries.splice(cache.entries.begin(), cache.entries, back);
                        continue;
                    }
                }
                if (overBudget && hasRecordedWork && (back->texture.use_count() > 1 || back->texture->Dirty())) {
                    if (GuestMemory::GpuMutex().HeldByThisThread()) recorder->RequestStorageReclaim();
                    scan = back;
                    continue;
                }
                if (back->texture->TakeUsed()) {
                    cache.entries.splice(cache.entries.begin(), cache.entries, back);
                } else {
                    const bool clean = !back->texture->Dirty();
                    const bool relieved = relievesHeap(*back);
                    auto& eviction = evicted.emplace_back(evictStorage(cache, back, StorageEviction::Evict, overBudget ? "cache eviction" : "entry cap"));
                    if (clean && !hasRecordedWork && eviction.image.use_count() > 1) {
                        const auto first = evictedResources.size();
                        eviction.resourcesRemoved = SharedResourceCache().TryRemoveImage(eviction.image.get(), &evictedResources);
                        const auto unused = std::remove_if(evictedResources.begin() + first, evictedResources.end(), [](const auto& resource) { return resource.use_count() == 1; });
                        evictedResources.erase(unused, evictedResources.end());
                    }
                    if (eviction.image.use_count() == 1 && relieved) releasing += budgetHeap ? eviction.image->HeldBytesOn(*budgetHeap) : eviction.image->HeldBytes();
                    if (!overBudget) ++capped;
                }
            }
            texture = entry.texture;
            cache.entries.push_front(std::move(entry));
            try {
                cache.index[key] = cache.entries.begin();
                cache.byImage[texture.get()] = cache.entries.begin();
                countStorageBytes(cache, cache.entries.front(), true);
            } catch (...) {
                cache.index.erase(key);
                cache.byImage.erase(texture.get());
                cache.entries.pop_front();
                throw;
            }
            texture->SetCached(true);
            if (auto* recorder = Recorder::Active(); recorder != nullptr && GuestMemory::GpuMutex().HeldByThisThread()) recorder->ForgetKeptBytes(texture.get());
            counters.storageCreated.fetch_add(1, std::memory_order_relaxed);
            if (profile) LookupOutcomes::Add(LookupOutcomes::StorageMade, start);
        }
    }
    recorder = Recorder::Active();
    const bool recording = recorder != nullptr && recorder->Recording();
    for (const auto& eviction : evicted) {
        const auto& image = eviction.image;
        if (!eviction.resourcesRemoved) SharedResourceCache().RemoveImage(image.get(), &evictedResources);
        if (recorder != nullptr && image.use_count() > 1) {
            const auto bytes = static_cast<std::size_t>(image->HeldBytes());
            if (recording) recorder->KeepBytes(image.get(), bytes);
            if (GuestMemory::GpuMutex().HeldByThisThread()) recorder->CountRetainedBytes(image.get(), bytes);
        }
    }
    if (recording) {
        for (auto& resource : evictedResources) {
            resource->KeepStorageImageBytes(*recorder);
            recorder->Keep(std::move(resource));
        }
    }
    if (!evicted.empty()) {
        auto& sampled = Textures();
        std::lock_guard lock(sampled.mutex);
        dropUncachedViews(sampled);
    }
    return texture;
}

}

std::uint64_t TextureCacheBudget(const VkPhysicalDeviceMemoryProperties& memory) {
    const auto heap = largestDeviceLocalHeap(memory);
    return std::max<std::uint64_t>(2048ull << 20u, heap ? memory.memoryHeaps[*heap].size / 4u : 0u);
}

std::uint64_t StorageTextureCeiling(const VkPhysicalDeviceMemoryProperties& memory, const VkPhysicalDeviceMemoryBudgetPropertiesEXT* reported) {
    return CalculateStorageTextureBudget(memory, reported, 0, 0).ceiling;
}

std::uint64_t StorageTextureBudget(const VkPhysicalDeviceMemoryProperties& memory, const VkPhysicalDeviceMemoryBudgetPropertiesEXT* reported, std::uint64_t sampledBytes, std::uint64_t storageBytes, bool demand) {
    return CalculateStorageTextureBudget(memory, reported, sampledBytes, storageBytes, demand).selectedBudget;
}

StorageTextureBudgetSnapshot CalculateStorageTextureBudget(const VkPhysicalDeviceMemoryProperties& memory, const VkPhysicalDeviceMemoryBudgetPropertiesEXT* reported, std::uint64_t sampledBytes, std::uint64_t storageBytes, bool demand) {
    StorageTextureBudgetSnapshot snapshot;
    snapshot.sampledBytes = sampledBytes;
    snapshot.storageBytes = storageBytes;
    snapshot.ceiling = TextureCacheBudget(memory);
    snapshot.selectedBudget = snapshot.ceiling;
    const auto heap = largestDeviceLocalHeap(memory);
    if (reported == nullptr || !heap || reported->heapBudget[*heap] == 0) return snapshot;
    snapshot.heap = heap;
    const auto heapBudget = reported->heapBudget[*heap];
    const auto usage = reported->heapUsage[*heap];
    const auto other = usage - std::min<std::uint64_t>(usage, sampledBytes + storageBytes);
    snapshot.reserved = demand ? other + std::min<std::uint64_t>(sampledBytes, SampledBudgetFloor) + heapBudget / DemandHeadroomDivisor : other + sampledBytes + heapBudget / 8u;
    snapshot.available = heapBudget > snapshot.reserved ? heapBudget - snapshot.reserved : 0u;
    snapshot.deficit = snapshot.reserved > heapBudget ? snapshot.reserved - heapBudget : 0u;
    snapshot.ceiling = std::max<std::uint64_t>(512ull << 20u, std::min<std::uint64_t>(memory.memoryHeaps[*heap].size / 2u, heapBudget / 2u));
    snapshot.selectedBudget = std::min<std::uint64_t>(snapshot.ceiling, std::max<std::uint64_t>(512ull << 20u, snapshot.available));
    return snapshot;
}

SampledRelease SampledReleaseForStorage(const StorageTextureBudgetSnapshot& snapshot, std::uint64_t needed, bool demand) {
    needed = std::min(needed, snapshot.ceiling);
    if (needed <= snapshot.selectedBudget) return {};
    const auto unmoved = snapshot.deficit + (demand && snapshot.sampledBytes > SampledBudgetFloor ? snapshot.sampledBytes - SampledBudgetFloor : 0u);
    const auto available = std::min(snapshot.available, snapshot.selectedBudget);
    return {snapshot.selectedBudget - available + unmoved, needed - available + unmoved};
}

std::uint64_t SampledTextureBudget(const VkPhysicalDeviceMemoryProperties& memory, const VkPhysicalDeviceMemoryBudgetPropertiesEXT* reported, std::uint64_t textureBytes, std::uint64_t storageBytes, bool demand) {
    const auto heap = largestDeviceLocalHeap(memory);
    if (reported == nullptr || !heap || reported->heapBudget[*heap] == 0) return TextureCacheBudget(memory);
    const auto budget = reported->heapBudget[*heap];
    const auto usage = reported->heapUsage[*heap];
    const auto other = usage - std::min<std::uint64_t>(usage, textureBytes);
    const auto reserved = addBudgetBytes(other, sampledBaseReserve(memory, budget, storageBytes, demand));
    return std::max<std::uint64_t>(SampledBudgetFloor, budget > reserved ? budget - reserved : 0u);
}

bool SampledBudgetReportDue(std::uint64_t reported, std::uint64_t budget, std::chrono::steady_clock::duration sinceReport) {
    const auto change = budget > reported ? budget - reported : reported - budget;
    return change > reported / 10u && sinceReport >= std::chrono::seconds(10);
}

std::optional<std::uint32_t> LargestDeviceLocalHeap(const VkPhysicalDeviceMemoryProperties& memory) {
    return largestDeviceLocalHeap(memory);
}

std::uint64_t StorageTextureCacheBudget(const Context& context, std::uint64_t required, bool evictsRecent) {
    return storageBudget(context, required, nullptr, evictsRecent);
}

void SampledFromStorageForTest(bool enabled) {
    sampledFromStorageForTest.store(enabled, std::memory_order_relaxed);
}

void AgeSampledRescanForTest(std::chrono::steady_clock::duration age) {
    auto& cache = Textures();
    std::lock_guard lock(cache.mutex);
    cache.passedSince -= age;
}

void OverrideCacheBudgetForTest(std::uint64_t bytes) {
    budgetOverride.store(bytes, std::memory_order_relaxed);
}

TextureCacheUse TextureCacheUsage() {
    TextureCacheUse use;
    {
        auto& sampled = Textures();
        std::lock_guard lock(sampled.mutex);
        dropUncachedViews(sampled);
        use.sampledEntries = sampled.entries.size();
        use.sampledBytes = sampled.bytes;
        use.spareEntries = sampled.spare.size();
        use.spareBytes = sampled.spareBytes;
        const auto held = snapshotsHeld(sampled);
        use.snapshotEntries = held.copyEntries;
        use.snapshotBytes = held.copyBytes;
        use.digestEntries = held.digestEntries;
        use.digestBytes = held.digestBytes;
    }
    use.storageBytes = storageCacheBytes();
    return use;
}

void RechargeCachedStorageImage(const StorageTexture& image) {
    auto& cache = StorageTextures();
    std::lock_guard lock(cache.mutex);
    const CacheHold held(storageCacheHeld);
    const auto found = cache.byImage.find(&image);
    if (found == cache.byImage.end()) return;
    auto& entry = *found->second;
    const auto bytes = image.HeldBytes();
    std::lock_guard deviceLock(cache.deviceBytesMutex);
    cache.deviceBytes.try_emplace(entry.key.device, 0).first->second += bytes - entry.accounted;
    cache.bytes += bytes - entry.accounted;
    entry.accounted = bytes;
}

std::uint64_t SampledTextureCacheBudget(const Context& context) {
    auto& cache = Textures();
    std::lock_guard lock(cache.mutex);
    return sampledBudget(context, cache);
}

void NoteReleasedTexture(const std::shared_ptr<Texture>& texture, std::uint64_t address) {
    if (texture != nullptr) noteReleased(texture, address);
}

std::uint64_t HostBackedAdmissionBudgetForTest(const Context& context) {
    auto& cache = Textures();
    std::lock_guard lock(cache.mutex);
    const auto budget = sampledBudget(context, cache);
    return hostAdmissionApplies(context, cache, budget) ? cache.hostAdmissionBudget : budget;
}

GuestTextureResource UnmappedArrayViewSlice(const GuestTextureResource& resource) {
    static const bool disabled = std::getenv("APS5_NO_UNMAPPED_VIEW_CLAMP") != nullptr;
    if (disabled || resource.depthOrLastArray <= resource.baseArray || resource.fmaskCmaskAddress != 0u) return resource;
    if (resource.dimension != TextureDimension::k2DArray && resource.dimension != TextureDimension::k1DArray) return resource;
    const auto guestBytes = SurfaceGuestBytes(resource);
    if (guestBytes < (1ull << 30u) || GuestAllocations::GuestAllocationsLookup_nid_postfix(resource.baseAddress, false) != nullptr) return resource;
    if (DescribeSurface(resource).levelMajor) return resource;
    auto slice = resource;
    slice.depthOrLastArray = slice.baseArray;
    const auto sliceEnd = resource.baseAddress + SurfaceGuestBytes(slice);
    const std::array later{std::pair{sliceEnd, resource.baseAddress + guestBytes}};
    if (StorageTexture::AnyPendingOverlaps(later)) return resource;
    for (const auto& [begin, end] : GuestMemory::CommittedRanges(resource.baseAddress, static_cast<std::size_t>(guestBytes))) {
        if (end > sliceEnd) return resource;
    }
    static std::atomic<std::uint64_t> clamped{0};
    const auto count = clamped.fetch_add(1) + 1;
    if (count <= 5 || (count & (count - 1)) == 0) std::fprintf(stderr, "[gpu] array view 0x%llx (%ux%u format %u, slices %u..%u, %llu MiB) starts in no registered guest allocation; read as its first slice; %llu such views\n", static_cast<unsigned long long>(resource.baseAddress), resource.width, resource.height, resource.format, resource.baseArray, resource.depthOrLastArray, static_cast<unsigned long long>(guestBytes >> 20u), static_cast<unsigned long long>(count));
    if (slice.dccAddress == 0 || slice.mipCount != 1u || slice.baseArray == 0u) return slice;
    auto window = ViewedArrayWindow(slice, true);
    const auto layerBytes = DescribeSurface(slice).layerBytes;
    if (window.baseArray != 0u || window.baseAddress != slice.baseAddress + static_cast<std::uint64_t>(slice.baseArray) * layerBytes) return slice;
    const auto layerKeys = slice.dccPipeAligned ? DccKeyCount(slice.tileMode, BytesPerElement(slice.format), slice.width, slice.height, layerBytes) : DccKeyBytes(layerBytes);
    window.dccAddress = slice.dccAddress + static_cast<std::uint64_t>(slice.baseArray) * layerKeys;
    return window;
}

std::shared_ptr<Texture> CachedSampledTexture(const Context& context, std::span<const std::uint32_t> words, VkImageViewType multisampleViewType, bool unormView) {
    const auto resource = DecodeTextureResource(words);
    return cachedTexture(context, words, resource, ViewComponents(resource), 0, false, multisampleViewType, false, false, unormView);
}

bool TableEntryTakesViewClamp(const Context& context, const GuestTextureResource& resource) {
    return !context.imageViewMinLod && context.imageViewMinLodExtension && EffectiveMinLod(resource) != 0.0f;
}

std::shared_ptr<Texture> cachedTableTexture(const Context& context, std::span<const std::uint32_t> words, const GuestTextureResource& resource, VkComponentMapping components, std::uint64_t guestBytes, bool depthCompare, VkImageViewType multisampleViewType) {
    if (EffectiveMinLod(resource) == 0.0f) return cachedTexture(context, words, resource, components, guestBytes, depthCompare, multisampleViewType);
    Require(context.imageViewMinLod || context.imageViewMinLodExtension, "a sampled image table entry has a minimum LOD clamp, which needs VK_EXT_image_view_min_lod");
    if (!TableEntryTakesViewClamp(context, resource)) return cachedTexture(context, words, resource, components, guestBytes, depthCompare, multisampleViewType);
    auto viewContext = context;
    viewContext.imageViewMinLod = true;
    return cachedTexture(viewContext, words, resource, components, guestBytes, depthCompare, multisampleViewType, false, true);
}

std::shared_ptr<Texture> CachedSampledTableTexture(const Context& context, std::span<const std::uint32_t> words) {
    const auto resource = DecodeTextureResource(words);
    return cachedTableTexture(context, words, resource, ViewComponents(resource), 0, false, VK_IMAGE_VIEW_TYPE_2D);
}

std::shared_ptr<Texture> CachedTableTexture(const Context& context, std::span<const std::uint32_t> words, const GuestTextureResource& resource, std::uint64_t guestBytes, bool depthCompare) {
    CompletePendingCpuWrites(context, resource.baseAddress, static_cast<std::size_t>(guestBytes));
    if (resource.dccAddress != 0) CompletePendingCpuWrites(context, resource.dccAddress, DccKeyBytes(guestBytes));
    return cachedTableTexture(context, words, resource, ViewComponents(resource), guestBytes, depthCompare, VK_IMAGE_VIEW_TYPE_2D);
}

bool PendingSourceServesSample(const Context& context, const StorageTexture& source, const GuestTextureResource& resource, std::uint64_t guestBytes, bool depthCompare) {
    return pendingLookupSource(context, resource, guestBytes, depthCompare).source.get() == &source;
}

bool SampledTexturesShareEntry(std::span<const std::uint32_t> first, std::span<const std::uint32_t> second) {
    Require(first.size() == 8 && second.size() == 8, "sampled texture keys take eight descriptor words");
    const VkComponentMapping components{VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A};
    const auto firstKey = MakeTextureKey(VK_NULL_HANDLE, first, components);
    const auto secondKey = MakeTextureKey(VK_NULL_HANDLE, second, components);
    return firstKey == secondKey && TextureKeyHash{}(firstKey) == TextureKeyHash{}(secondKey);
}

void FlushCachedTextures(VkDevice device) {
    Require(device != VK_NULL_HANDLE, "cannot flush textures without a Vulkan device");
    GuestMemory::AssertGpuLockHeld("FlushCachedTextures");
    auto& cache = StorageTextures();
    std::lock_guard lock(cache.mutex);
    const CacheHold held(storageCacheHeld);
    for (const auto& entry : cache.entries) {
        if (entry.key.device == device) entry.texture->Flush();
    }
}

WriteIndexOutcomes WriteIndexOutcomesCounted() {
    const auto& counts = IndexCounts();
    const auto at = [&](IndexCount which) { return counts[which].load(std::memory_order_relaxed); };
    return {at(IndexAccepted), at(IndexPartial), at(IndexFallback), at(IndexBumped), at(IndexLookedUp), at(IndexRebound), at(IndexCompared), at(IndexBuilds)};
}

void ClearCachedTextures(VkDevice device) {
    Require(device != VK_NULL_HANDLE, "cannot clear textures without a Vulkan device");
    OverBudgetReclaimScope::Invalidate();
    auto& sampled = Textures();
    {
        std::lock_guard lock(sampled.mutex);
        const CacheHold held(sampledCacheHeld);
        for (auto it = sampled.entries.begin(); it != sampled.entries.end();) {
            if (it->key.device == device) eraseTexture(sampled, it++);
            else ++it;
        }
        sampled.spare.clear();
        sampled.spareBytes = 0;
        if (sampled.budgetDevice == device) {
            sampled.budgetDevice = VK_NULL_HANDLE;
            sampled.hostAdmissionBudget = std::numeric_limits<std::uint64_t>::max();
        }
    }
    auto& storage = StorageTextures();
    storage.allRecentAtPresent.store(0, std::memory_order_relaxed);
    std::vector<std::shared_ptr<StorageTexture>> cleared;
    {
        std::lock_guard lock(storage.mutex);
        const CacheHold held(storageCacheHeld);
        for (auto it = storage.entries.begin(); it != storage.entries.end();) {
            if (it->key.device != device) {
                ++it;
                continue;
            }
            cleared.push_back(it->texture);
            it->texture->SetCached(false);
            noteUncached(it->texture);
            countStorageBytes(storage, *it, false);
            storage.index.erase(it->key);
            storage.byImage.erase(it->texture.get());
            it = storage.entries.erase(it);
        }
    }
    for (const auto& image : cleared) {
        std::vector<std::shared_ptr<ShaderResources>> resources;
        SharedResourceCache().RemoveImage(image.get(), &resources);
        auto* recorder = Recorder::Active();
        if (recorder != nullptr && image.use_count() > 1) {
            const auto bytes = static_cast<std::size_t>(image->HeldBytes());
            if (recorder->Recording()) recorder->KeepBytes(image.get(), bytes);
            if (GuestMemory::GpuMutex().HeldByThisThread()) recorder->CountRetainedBytes(image.get(), bytes);
        }
        if (recorder != nullptr && recorder->Recording()) {
            for (auto& resource : resources) {
                resource->KeepStorageImageBytes(*recorder);
                recorder->Keep(std::move(resource));
            }
        }
    }
}

std::uint64_t StorageReclaimScans() {
    return StorageTextures().reclaimScans.load(std::memory_order_relaxed);
}

bool StorageCacheOverCap(const Context& context) {
    const auto cached = storageCacheBytes(context.device);
    if (cached == 0) return false;
    std::uint64_t cachedLimit = 0;
    storageBudget(context, 0, nullptr, false, &cachedLimit);
    return cached > cachedLimit;
}

bool ReclaimCompletedStorageImage(const Context& context, const Recorder& recorder) {
    if (storageCacheHeld != 0 || sampledCacheHeld != 0 || Recorder::InCompletion()) return true;
    std::uint64_t cachedLimit = 0;
    const auto budget = storageBudget(context, 0, nullptr, false, &cachedLimit);
    const auto heap = largestDeviceLocalHeap(context.BudgetMemory());
    const auto heapOver = [&] { return liveStorageBytes(context, heap) > budget; };
    const auto limitOver = [&] { return storageCacheBytes(context.device) > cachedLimit; };
    const bool overLimit = limitOver();
    if (!heapOver() && !overLimit) return false;
    auto& cache = StorageTextures();
    std::shared_ptr<StorageTexture> evicted;
    std::vector<std::weak_ptr<StorageTexture>> heldCandidates;
    std::unordered_map<const StorageTexture*, ShaderResources::ImageReaders> readers;
    {
        std::unique_lock lock(cache.mutex, std::try_to_lock);
        if (!lock.owns_lock()) return true;
        const CacheHold held(storageCacheHeld);
        for (auto it = cache.entries.rbegin(); it != cache.entries.rend(); ++it) {
            const auto& image = it->texture;
            if (it->key.device != context.device || (!overLimit && heap && image->HeldBytesOn(*heap) == 0u) || (image->Dirty() && !image->CanReclaimCompleted(recorder))) continue;
            if (image.use_count() == 1) {
                evicted = evictStorage(cache, std::prev(it.base()));
                break;
            }
            heldCandidates.emplace_back(image);
            readers.try_emplace(image.get());
        }
    }
    if (evicted == nullptr && !readers.empty() && !SharedResourceCache().TryNoteReaders(readers)) return true;
    std::vector<std::shared_ptr<ShaderResources>> resources;
    for (const auto& candidate : heldCandidates) {
        if (evicted != nullptr) break;
        const auto image = candidate.lock();
        if (image == nullptr) continue;
        const auto& reader = readers.at(image.get());
        if (reader.used || !reader.unused) continue;
        if (!SharedResourceCache().TryRemoveUnusedImage(image.get(), resources)) return true;
        resources.clear();
        std::unique_lock lock(cache.mutex, std::try_to_lock);
        if (!lock.owns_lock()) return true;
        const CacheHold held(storageCacheHeld);
        const auto found = cache.byImage.find(image.get());
        if (found != cache.byImage.end() && image.use_count() == 2 && (!image->Dirty() || image->CanReclaimCompleted(recorder))) {
            evicted = evictStorage(cache, found->second);
        }
    }
    evicted.reset();
    return heapOver() || limitOver();
}

std::uint64_t ReleaseTextureCaches(std::uint64_t bytes, bool newImage) {
    thread_local bool releasing = false;
    if (releasing) return 0;
    releasing = true;
    const bool profile = LookupOutcomes::Profiled();
    const auto releaseStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    struct Done {
        bool& flag;
        ~Done() { flag = false; }
    } done{releasing};
    const auto releasedBefore = ImageMemoryReleasedBytes();
    const bool slotWanted = AllocationSlotWanted();
    const auto slotPresent = slotWanted ? Recorder::Presents() : 0u;
    std::uint64_t freed = 0;
    std::size_t sampledEntries = 0;
    std::size_t storageEntries = 0;
    std::size_t storageCached = 0;
    std::size_t storagePending = 0;
    std::size_t storageRecent = 0;
    bool storageScanned = false;
    bool sampledSkipped = false;
    bool storageSkipped = false;
    if (TexturesReleased().load(std::memory_order_acquire)) {
        std::unique_lock<GuestMemory::GpuMutexType> gpu(GuestMemory::GpuMutex(), std::try_to_lock);
        if (gpu.owns_lock()) {
            std::vector<std::shared_ptr<ShaderResources>> released;
            SharedResourceCache().TryDropReleasedTextures(&released);
            released.clear();
            freed = ImageMemoryReleasedBytes() - releasedBefore;
        }
    }
    if (freed < bytes) {
        auto& cache = Textures();
        std::unique_lock lock(cache.mutex, std::defer_lock);
        const bool inherited = sampledCacheHeld != 0;
        if ((inherited && (!newImage || sampledCacheReclaimable == 0)) || (!inherited && !lock.try_lock())) {
            sampledSkipped = true;
        } else {
            const auto evictUnusedSampled = [&] {
                bool sawPinned = false;
                for (auto it = cache.entries.end(); it != cache.entries.begin() && freed < bytes;) {
                    --it;
                    if (it->source != nullptr && it->source->Dirty()) continue;
                    if (slotWanted && (it->accounted == 0 || (slotPresent != 0 && it->present + 1u >= slotPresent))) continue;
                    if (it->texture.use_count() != 1) {
                        sawPinned = true;
                        continue;
                    }
                    const auto next = std::next(it);
                    eraseTexture(cache, it);
                    ++cache.counts.evicted;
                    ++sampledEntries;
                    freed = ImageMemoryReleasedBytes() - releasedBefore;
                    it = next;
                }
                return sawPinned;
            };
            bool sawPinned = evictUnusedSampled();
            while (freed < bytes && sawPinned) {
                std::vector<std::shared_ptr<ShaderResources>> dropped;
                if (!SharedResourceCache().TryDropSampled(256u, dropped, slotWanted) || dropped.empty()) break;
                dropped.clear();
                freed = ImageMemoryReleasedBytes() - releasedBefore;
                if (freed >= bytes) break;
                sawPinned = evictUnusedSampled();
            }
        }
    }
    if (freed < bytes) {
        auto& cache = StorageTextures();
        const auto currentPresent = Recorder::Presents();
        const bool storageKnownRecent = stalledRelease().submissions == 0u && currentPresent != 0u && cache.allRecentAtPresent.load(std::memory_order_relaxed) == currentPresent;
        if (!storageKnownRecent) {
            std::unique_lock<GuestMemory::GpuMutexType> gpu(GuestMemory::GpuMutex(), std::defer_lock);
            const bool inherited = storageCacheHeld != 0;
            if ((inherited && (!newImage || storageCacheReclaimable == 0)) || !gpu.try_lock()) {
                storageSkipped = true;
            } else {
                try {
                    while (freed < bytes) {
                        std::shared_ptr<StorageTexture> image;
                        {
                            std::unique_lock lock(cache.mutex, std::defer_lock);
                            if (!inherited && !lock.try_lock()) {
                                storageSkipped = true;
                                break;
                            }
                            if (!storageScanned) {
                                storageCached = cache.entries.size();
                                cache.reclaimScans.fetch_add(1, std::memory_order_relaxed);
                            }
                            storageScanned = true;
                            storagePending = 0;
                            storageRecent = 0;
                            bool spared = false;
                            const auto present = Recorder::Presents();
                            const auto& stalled = stalledRelease();
                            const auto submission = Recorder::SubmittedBatches();
                            const bool standing = stalled.submissions != 0u && Recorder::BatchesSincePresent() >= stalled.submissions;
                            if (stalled.submissions != 0u) noteStalledStretch(cache, present);
                            for (auto it = cache.entries.end(); it != cache.entries.begin();) {
                                --it;
                                if (it->texture->HasUnstoredResults()) {
                                    ++storagePending;
                                    continue;
                                }
                                bool byRecency = false;
                                if (present != 0u && it->lastPresent + 1u >= present) {
                                    if (!standing || std::max(it->lastSubmission, it->texture->UsedAtBatch()) + stalled.keep >= submission) {
                                        ++storageRecent;
                                        continue;
                                    }
                                    byRecency = true;
                                }
                                if (it->texture->TakeUsed()) {
                                    spared = true;
                                    continue;
                                }
                                if (byRecency) {
                                    ++cache.stalled.released;
                                    if (cache.stalled.releasedAt.size() < 4096u) cache.stalled.releasedAt.insert_or_assign(it->key, submission);
                                }
                                image = evictStorage(cache, it);
                                break;
                            }
                            if (image == nullptr) {
                                if (spared) continue;
                                break;
                            }
                        }
                        std::vector<std::shared_ptr<ShaderResources>> resources;
                        const bool removed = SharedResourceCache().TryRemoveImage(image.get(), &resources);
                        auto* recorder = Recorder::Active();
                        if (recorder != nullptr && recorder->Recording()) {
                            for (auto& resource : resources) {
                                resource->KeepStorageImageBytes(*recorder);
                                recorder->Keep(std::move(resource));
                            }
                        }
                        resources.clear();
                        if (recorder != nullptr && image.use_count() > 1) {
                            recorder->CountRetainedBytes(image.get(), static_cast<std::size_t>(image->HeldBytes()));
                        }
                        ++storageEntries;
                        image.reset();
                        freed = ImageMemoryReleasedBytes() - releasedBefore;
                        if (!removed) {
                            storageSkipped = true;
                            break;
                        }
                    }
                } catch (const std::exception& error) {
                    storageSkipped = true;
                    std::fprintf(stderr, "[gpu] texture cache release stopped: %s\n", error.what());
                }
                if (!storageSkipped && storageScanned && storageEntries == 0 && storagePending == 0 && currentPresent != 0u && storageCached != 0u) {
                    cache.allRecentAtPresent.store(currentPresent, std::memory_order_relaxed);
                } else {
                    cache.allRecentAtPresent.store(0, std::memory_order_relaxed);
                }
            }
        }
    }
    freed = ImageMemoryReleasedBytes() - releasedBefore;
    if (sampledSkipped || storageSkipped) OverBudgetReclaimScope::MarkSkipped();
    static std::atomic<std::uint64_t> zeroReleases{0};
    bool report = true;
    char emptySuffix[64] = "";
    if (freed != 0) {
        zeroReleases.store(0, std::memory_order_relaxed);
    } else {
        const auto count = zeroReleases.fetch_add(1, std::memory_order_relaxed) + 1;
        report = count <= 5 || (count & (count - 1)) == 0;
        if (report && count > 1) std::snprintf(emptySuffix, sizeof(emptySuffix), "; %llu consecutive empty releases", static_cast<unsigned long long>(count));
    }
    if (report && !slotWanted) {
        char kept[192] = "";
        if (storageScanned) std::snprintf(kept, sizeof(kept), "; of the %zu cached storage images, %zu with pending results and %zu used in this or the previous present were kept", storageCached, storagePending, storageRecent);
        std::fprintf(stderr, "[gpu] texture caches released %llu MiB of the %llu MiB asked for: %zu sampled entries%s, %zu storage images%s%s%s\n", static_cast<unsigned long long>(freed >> 20u), static_cast<unsigned long long>(bytes >> 20u), sampledEntries, sampledSkipped ? " (cache busy, skipped)" : "", storageEntries, storageSkipped ? " (cache or device busy, skipped)" : "", kept, emptySuffix);
    }
    if (profile) LookupOutcomes::Add(LookupOutcomes::Release, releaseStart);
    return freed;
}

bool StorageImageCached(const Context& context, const StorageTexture* image) {
    auto& cache = StorageTextures();
    std::lock_guard lock(cache.mutex);
    const auto it = findStorageByImage(cache, context.device, image);
    if (it == cache.entries.end()) return false;
    cache.entries.splice(cache.entries.begin(), cache.entries, it);
    touchStorageHold(cache, *it);
    return true;
}

namespace {

// StorageImageCached for several images under one acquisition of the cache mutex.
bool StorageImagesCached(const Context& context, std::span<const StorageTexture* const> images) {
    if (images.empty()) return true;
    auto& cache = StorageTextures();
    std::lock_guard lock(cache.mutex);
    for (const auto* image : images) {
        const auto it = findStorageByImage(cache, context.device, image);
        if (it == cache.entries.end()) return false;
        cache.entries.splice(cache.entries.begin(), cache.entries, it);
        touchStorageHold(cache, *it);
    }
    return true;
}

}

const ShaderRecompiler::ImageOverwriteDispatch*& OverwriteDispatch() {
    thread_local const ShaderRecompiler::ImageOverwriteDispatch* dispatch = nullptr;
    return dispatch;
}

std::shared_ptr<StorageTexture> CachedStorageSurface(const Context& context, const GuestTextureResource& resource) {
    return cachedStorageTexture(context, {}, resource, 0);
}

std::shared_ptr<StorageTexture> CachedStorageLayers(const Context& context, const GuestTextureResource& resource, std::uint32_t firstLayer, std::uint32_t layerCount) {
    return cachedStorageTexture(context, {}, resource, 0, 0, false, std::pair{firstLayer, layerCount});
}

bool StorageImageServesMetadata(const StorageTexture& image, const GuestTextureResource& resource) {
    return !MetadataMoved(image, resource) && !AlphaPlacementConflicts(image, resource);
}

bool StorageImageServesKeys(const StorageTexture& image, StorageImageKeys keys) {
    GuestTextureResource resource{};
    resource.dccAddress = keys.dccAddress;
    resource.dccAlphaOnMsb = keys.dccAlphaOnMsb;
    resource.dccPipeAligned = image.Descriptor().dccPipeAligned;
    return StorageImageServesMetadata(image, resource);
}

namespace {

bool SourceServesView(const StorageTexture& source, const GuestTextureResource& resource, std::optional<DccKeys> proved = std::nullopt) {
    if (MetadataMoved(source, resource)) return false;
    if (source.Descriptor().dccAddress == 0) return true;
    const auto keys = proved ? *proved : source.ProvedKeys();
    return keys == source.UploadedKeys() && !AlphaPlacementConflicts(source, resource, keys);
}

}

std::shared_ptr<StorageTexture> RepeatStorageSurface(const Context& context, const GuestTextureResource& requested, const std::shared_ptr<StorageTexture>& stored) {
    static const bool disabled = std::getenv("APS5_NO_TEXTURE_CACHE") != nullptr;
    if (disabled || stored == nullptr) return nullptr;
    const auto viewed = ArrayLayerWindow(requested, context.limits.maxImageArrayLayers);
    Require(viewed.dimension != TextureDimension::k2DMsaa, "storage image access to a multisampled texture is not implemented");
    const auto viewedBytes = SurfaceGuestBytes(viewed);
    PublishMultisampleColorUnderGpuRead_nid_no_patch(viewed.baseAddress, static_cast<std::size_t>(viewedBytes));
    RequireNoMultisampleTarget(viewed.baseAddress, static_cast<std::size_t>(viewedBytes), "a storage image access", DepthReadCause::Reuse);
    if (DepthSurfaceStorage(context, {}, viewed, 0) != nullptr) return nullptr;
    if (DepthPlanesStale()) static_cast<void>(FlushDepthPlanes(viewed.baseAddress, static_cast<std::size_t>(viewedBytes), DepthPlaneScope::Overlapped, PublishScope::None));
    if (auto* recorder = Recorder::Active(); recorder != nullptr) recorder->BoundKeptBytes();
    const bool profile = LookupOutcomes::Profiled();
    const auto start = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const auto resource = StorageSurface(context, viewed);
    auto& cache = StorageTextures();
    std::lock_guard lock(cache.mutex);
    const CacheHold held(storageCacheHeld);
    if (resource.mipCount > AllocatedLevels(resource)) return nullptr;
    const auto it = findStorageByImage(cache, context.device, stored.get());
    if (it == cache.entries.end() || !StorageImageServesMetadata(*it->texture, resource)) return nullptr;
    it->texture->Refresh();
    cache.entries.splice(cache.entries.begin(), cache.entries, it);
    touchStorageHold(cache, *it);
    TextureCounts().storageHits.fetch_add(1, std::memory_order_relaxed);
    if (profile) LookupOutcomes::Add(LookupOutcomes::StorageHit, start);
    return it->texture;
}

namespace {

const char* roleName(ShaderRecompiler::DescriptorRole role) {
    switch (role) {
        case ShaderRecompiler::DescriptorRole::GuestBuffers: return "GuestBuffers";
        case ShaderRecompiler::DescriptorRole::GuestImages: return "GuestImages";
        case ShaderRecompiler::DescriptorRole::GuestSamplers: return "GuestSamplers";
        case ShaderRecompiler::DescriptorRole::Gds: return "Gds";
        case ShaderRecompiler::DescriptorRole::BdaPagetable: return "BdaPagetable";
        case ShaderRecompiler::DescriptorRole::FaultBuffer: return "FaultBuffer";
        case ShaderRecompiler::DescriptorRole::FlattenedSrt: return "FlattenedSrt";
        case ShaderRecompiler::DescriptorRole::ShaderData: return "ShaderData";
        case ShaderRecompiler::DescriptorRole::ImageTable: return "ImageTable";
        case ShaderRecompiler::DescriptorRole::SamplerTable: return "SamplerTable";
        case ShaderRecompiler::DescriptorRole::ImageTableMap: return "ImageTableMap";
        case ShaderRecompiler::DescriptorRole::ImageStorageTable: return "ImageStorageTable";
    }
    throw std::runtime_error("AGC graphics: unknown descriptor role");
}

const char* kindName(ShaderRecompiler::DescriptorKind kind) {
    switch (kind) {
        case ShaderRecompiler::DescriptorKind::UniformBuffer: return "UniformBuffer";
        case ShaderRecompiler::DescriptorKind::StorageBuffer: return "StorageBuffer";
        case ShaderRecompiler::DescriptorKind::UniformTexelBuffer: return "UniformTexelBuffer";
        case ShaderRecompiler::DescriptorKind::StorageTexelBuffer: return "StorageTexelBuffer";
        case ShaderRecompiler::DescriptorKind::SampledImage: return "SampledImage";
        case ShaderRecompiler::DescriptorKind::StorageImage: return "StorageImage";
        case ShaderRecompiler::DescriptorKind::Sampler: return "Sampler";
    }
    throw std::runtime_error("AGC graphics: unknown descriptor kind");
}

// Consecutive identical storage descriptors address successive mips of one texture (dynamic-mip
// storage writes), so the second and later ones share the first one's image lookup.
// APS5_NO_STORAGE_DEDUPE=1 looks each one up (and refreshes the image) separately as before.
bool StorageDedupeEnabled() {
    static const bool disabled = std::getenv("APS5_NO_STORAGE_DEDUPE") != nullptr;
    return !disabled;
}

// Whether storage element `element` of `binding` repeats the previous element's eight words.
bool SameAsPreviousStorageElement(const ShaderRecompiler::DescriptorBinding& binding, std::uint32_t element) {
    if (element == 0) return false;
    const auto words = binding.guestDescriptor.begin() + static_cast<std::size_t>(element) * 8u;
    return std::equal(words, words + 8, words - 8);
}

}

ShaderResources::ShaderResources(const Context& context, const ShaderRecompiler::RecompileResult& vertex, const ShaderRecompiler::RecompileResult& fragment, const ColorTarget& target, std::uint64_t indexAddress, std::size_t indexBytes) : ShaderResources(context, std::array<CompiledShader, 2>{{{ShaderRecompiler::ShaderStage::Vertex, &vertex, 0}, {ShaderRecompiler::ShaderStage::Fragment, &fragment, static_cast<std::uint32_t>(vertex.pushConstants.size())}}}, target, 1, indexAddress, indexBytes) {}

void ShaderResources::KeepStorageImageBytes(Recorder& recorder) const {
    if (bda != nullptr) bda->KeepBytes(recorder);
    const auto keep = [&](const std::shared_ptr<StorageTexture>& image) {
        if (image == nullptr) return;
        recorder.Retain(image);
        if (!image->Cached()) recorder.KeepBytes(image.get(), static_cast<std::size_t>(image->HeldBytes()));
    };
    for (const auto& image : storageTextures) keep(image);
    for (const auto& texture : textures) {
        if (texture != nullptr) keep(texture->SharedStorageSource());
    }
}

std::size_t ShaderResources::RefreshStorageChangedOutsideWatch() {
    std::size_t refreshed = 0;
    const auto refresh = [&](const std::shared_ptr<StorageTexture>& image) {
        if (image == nullptr || !image->ChangedOutsideWatch()) return;
        image->Refresh();
        ++refreshed;
    };
    for (std::size_t index = 0; index < storageTextures.size(); ++index) {
        if (index != 0 && storageTextures[index] == storageTextures[index - 1]) continue;
        refresh(storageTextures[index]);
    }
    for (const auto& texture : textures) {
        if (texture != nullptr) refresh(texture->SharedStorageSource());
    }
    return refreshed;
}

ShaderResources::ShaderResources(const Context& context, std::span<const CompiledShader> shaders, const ColorTarget& target, std::uint32_t colorAttachments, std::uint64_t indexAddress, std::size_t indexBytes, std::span<const GuestMemorySnapshot> snapshots, bool deviceStaging) : context(context), guestMemory(context) {
    drawBuild = true;
    const bool addressTables = std::ranges::any_of(shaders, [](const CompiledShader& shader) { return shader.program != nullptr && std::ranges::any_of(shader.program->bindings, [](const auto& binding) { return binding.role == ShaderRecompiler::DescriptorRole::BdaPagetable; }); });
    if (deviceStaging && !addressTables) {
        guestMemory.AllowDeviceStaging();
        guestMemory.AllowPassStaging();
    }
    prepareAddressBindings(shaders, snapshots);
    build(shaders, &target, colorAttachments, indexAddress, indexBytes);
}

ShaderResources::ShaderResources(const Context& context, const CompiledShader& compute, std::span<const GuestMemorySnapshot> snapshots) : ShaderResources(context, compute, snapshots, false) {}

namespace {

// Whether a compute stage maps registered guest memory through BDA tables (see prepareAddressBindings).
bool UsesAddressTables(const CompiledShader& compute) {
    Require(compute.program != nullptr, "missing compiled shader");
    return std::any_of(compute.program->bindings.begin(), compute.program->bindings.end(), [](const auto& binding) { return binding.role == ShaderRecompiler::DescriptorRole::BdaPagetable; });
}

}

ShaderResources::ShaderResources(const Context& context, const CompiledShader& compute, std::span<const GuestMemorySnapshot> snapshots, bool deferred, std::uint64_t dispatchThreads, std::optional<std::pair<std::uint64_t, std::size_t>> htileClear) : context(context), guestMemory(context), dispatchThreads(dispatchThreads), htileClear(htileClear), deferredCompute(compute), deferredSnapshots(snapshots) {
    Require(compute.stage == ShaderRecompiler::ShaderStage::Compute, "compute resources require a compute shader");
    // Every use of a compute build is a recorded dispatch that calls MarkGpuWrites, which staged
    // buffers need (a synchronous draw's use would not).
    guestMemory.AllowDeviceStaging();
    guestMemory.AllowResidentDefer();
    static const std::uint64_t addressStagingMinThreads = [] {
        const char* value = std::getenv("APS5_BDA_STAGING_MIN_THREADS");
        return value != nullptr ? std::strtoull(value, nullptr, 10) : 512ull;
    }();
    if (dispatchThreads != 0 && dispatchThreads < addressStagingMinThreads) guestMemory.DisallowAddressStaging();
    const std::span<const CompiledShader> shaders(&deferredCompute, 1);
    if (!deferred) {
        prepareAddressBindings(shaders, snapshots);
        build(shaders, nullptr, 0, 0, 0);
        forgetDeferredInputs();
        return;
    }
    // Address-based shaders pin and mirror registered memory in prepareAddressBindings (reconciling
    // imports retires buffers to the recorder, refreshing mirrors waits for recorded work): that is
    // device-lock work, so their whole build waits for Complete(). Without tables the call only
    // checks the bindings.
    lockedBuild = UsesAddressTables(compute);
    static const bool bdaDispatchSplit = std::getenv("APS5_NO_BDA_DISPATCH_SPLIT") == nullptr;
    if (lockedBuild && bdaDispatchSplit) {
        const auto forget = GuestMemory::ForgetSerial();
        const auto generation = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
        if ((forget & 1u) == 0 && prepareAddressBindings(shaders, snapshots, true)) {
            lockedBuild = false;
            unlockedAddress = true;
            addressStageForget = forget;
            addressStageGeneration = generation;
        }
    }
    if (lockedBuild) return;
    unlockedPrepare = true;
    if (!unlockedAddress) prepareAddressBindings(shaders, snapshots);
    buildPrepare(shaders, nullptr, 0, 0, 0);
}

bool ShaderResources::StaleUnlockedAddress() const {
    return unlockedAddress && (GuestMemory::ForgetSerial() != addressStageForget || GuestAllocations::GuestAllocationsGeneration_nid_postfix() != addressStageGeneration);
}

void ShaderResources::Complete() {
    Require(!completed, "shader resources were already completed");
    const std::span<const CompiledShader> shaders(&deferredCompute, 1);
    if (lockedBuild) {
        prepareAddressBindings(shaders, deferredSnapshots);
        buildPrepare(shaders, nullptr, 0, 0, 0);
    }
    buildComplete();
    forgetDeferredInputs();
}

void ShaderResources::forgetDeferredInputs() {
    // The compiled shader and the captured regions belong to the dispatch, which returns while this
    // object lives on in the resource cache and the recorder: nothing may reach for them after the
    // build, so they are dropped rather than left dangling.
    deferredCompute = {};
    deferredSnapshots = {};
}

void ShaderResources::build(std::span<const CompiledShader> shaders, const ColorTarget* target, std::uint32_t colorAttachments, std::uint64_t indexAddress, std::size_t indexBytes) {
    buildPrepare(shaders, target, colorAttachments, indexAddress, indexBytes);
    buildComplete();
    if (!GuestMemory::WriteIndexEnabled()) return;
    countIndex(IndexBuilds);
    subscribeBuilt(shaders);
}

namespace {

VkDescriptorSetLayout CreateSetLayout(const Context& context, std::span<const VkDescriptorSetLayoutBinding> bindings, bool updateAfterBind, std::span<const VkDescriptorBindingFlags> flags) {
    Require(flags.size() == bindings.size(), "descriptor binding flag count differs from layout");
    VkDescriptorSetLayoutBindingFlagsCreateInfo bindingFlags{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO};
    bindingFlags.bindingCount = static_cast<std::uint32_t>(flags.size());
    bindingFlags.pBindingFlags = flags.data();
    VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    info.pNext = std::ranges::any_of(flags, [](auto value) { return value != 0; }) ? &bindingFlags : nullptr;
    info.flags = updateAfterBind ? VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT : 0;
    info.bindingCount = static_cast<std::uint32_t>(bindings.size());
    info.pBindings = bindings.data();
    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    Check(context.Function<PFN_vkCreateDescriptorSetLayout>("vkCreateDescriptorSetLayout")(context.device, &info, nullptr, &layout), "vkCreateDescriptorSetLayout");
    return layout;
}

VkDescriptorPool CreateSetPool(const Context& context, std::span<const VkDescriptorPoolSize> sizes, bool updateAfterBind) {
    VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    info.flags = updateAfterBind ? VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT : 0;
    info.maxSets = 1;
    info.poolSizeCount = static_cast<std::uint32_t>(sizes.size());
    info.pPoolSizes = sizes.data();
    VkDescriptorPool pool = VK_NULL_HANDLE;
    Check(context.Function<PFN_vkCreateDescriptorPool>("vkCreateDescriptorPool")(context.device, &info, nullptr, &pool), "vkCreateDescriptorPool");
    return pool;
}

// APS5_PROFILE_DRAW: the [resources] phase totals. Each thread accumulates its builds' phases in
// arrays of its own and merges them into the shared totals every 1000 of its builds (and when it
// ends), so no build takes the shared mutex per phase; the totals lag by up to 999 builds per
// worker.
constexpr std::size_t BuildPhaseCount = static_cast<std::size_t>(ShaderResources::BuildPhase::Count);
constexpr std::array<const char*, BuildPhaseCount> BuildPhaseNames{"bindings", "precollect", "guest memory upload", "descriptors", "stage A", "images", "bda", "stage B"};

struct BuildProfile {
    AgcDriver::Mutex mutex;
    std::array<double, BuildPhaseCount> ms{};
    std::uint64_t builds = 0;
};

BuildProfile& Builds() {
    static BuildProfile profile;
    return profile;
}

bool BuildProfiled() {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    return profile;
}

struct ThreadBuildProfile {
    std::array<double, BuildPhaseCount> ms{};
    std::uint64_t builds = 0;
    ~ThreadBuildProfile() { merge(); }
    void merge() {
        auto& profile = Builds();
        std::lock_guard lock(profile.mutex);
        for (std::size_t i = 0; i < BuildPhaseCount; ++i) profile.ms[i] += ms[i];
        profile.builds += builds;
        ms = {};
        if (builds == 0) return;
        builds = 0;
        std::string report;
        for (std::size_t i = 0; i < BuildPhaseCount; ++i) report += " " + std::string(BuildPhaseNames[i]) + "=" + std::to_string(static_cast<long long>(profile.ms[i])) + "ms";
        AgcDriver::ProfilePrint_nid_no_patch("[resources] %llu builds, phase totals:%s\n", static_cast<unsigned long long>(profile.builds), report.c_str());
    }
};

ThreadBuildProfile& ThreadBuilds() {
    thread_local ThreadBuildProfile* profileSlot = nullptr;
    auto& profile = ShaderRecompiler::ThreadOwned(profileSlot);
    return profile;
}

void addBuildPhase(ShaderResources::BuildPhase which, double ms) {
    ThreadBuilds().ms[static_cast<std::size_t>(which)] += ms;
}

// APS5_PROFILE_DRAW: guest buffer elements bound by descriptor (addGuestBuffer) and how many the
// recompiler proved read-only, plus the pending-write notes their uses skipped (MarkGpuWrites),
// printed as [buffers] every 10 s from MarkGpuWrites. Cumulative.
struct BufferWriteCounters {
    std::atomic<std::uint64_t> elements{0};
    std::atomic<std::uint64_t> readOnly{0};
    std::atomic<std::uint64_t> notesSkipped{0};
    std::atomic<std::int64_t> lastReport{0};
};

BufferWriteCounters& BufferWrites() {
    static BufferWriteCounters counters;
    return counters;
}

struct MovedInPlaceCounters {
    std::atomic<std::uint64_t> taken{0};
    std::atomic<std::uint64_t> refused{0};
};

MovedInPlaceCounters& MovedInPlace() {
    static MovedInPlaceCounters counters;
    return counters;
}

}

double ShaderResources::phase(BuildPhase which) {
    if (!BuildProfiled()) return 0.0;
    const auto now = std::chrono::steady_clock::now();
    const auto ms = std::chrono::duration<double, std::milli>(now - phaseStart).count();
    addBuildPhase(which, ms);
    if (ms > 50) AgcDriver::ProfilePrint_nid_no_patch("[resources] %s took %.0f ms (%zu textures, %zu storage images, %zu buffers, bda %d)\n", BuildPhaseNames[static_cast<std::size_t>(which)], ms, textures.size(), storageTextures.size(), allocations.size(), usesBda ? 1 : 0);
    phaseStart = now;
    return ms;
}

namespace {

std::uint32_t IrStage(ShaderRecompiler::ShaderStage stage) {
    using Ir = ShaderRecompiler::IrShaderStage;
    switch (stage) {
        case ShaderRecompiler::ShaderStage::Compute: return static_cast<std::uint32_t>(Ir::Compute);
        case ShaderRecompiler::ShaderStage::Vertex: return static_cast<std::uint32_t>(Ir::Vertex);
        case ShaderRecompiler::ShaderStage::Fragment: return static_cast<std::uint32_t>(Ir::Pixel);
        case ShaderRecompiler::ShaderStage::Mesh: return static_cast<std::uint32_t>(Ir::Mesh);
        case ShaderRecompiler::ShaderStage::Local: return static_cast<std::uint32_t>(Ir::Local);
        case ShaderRecompiler::ShaderStage::TessellationControl: return static_cast<std::uint32_t>(Ir::TessellationControl);
        case ShaderRecompiler::ShaderStage::TessellationEvaluation: return static_cast<std::uint32_t>(Ir::TessellationEvaluation);
        case ShaderRecompiler::ShaderStage::Geometry: break;
    }
    return static_cast<std::uint32_t>(Ir::Unknown);
}

bool TableReuseEnabled() {
    static const bool disabled = std::getenv("APS5_NO_TABLE_REUSE") != nullptr;
    return !disabled;
}

bool TableReplay() {
    static const bool disabled = std::getenv("APS5_NO_TABLE_REPLAY") != nullptr;
    return !disabled;
}

struct TableState {
    std::uint64_t unwatched = 0;
    std::uint64_t allocations = 0;
    std::uint64_t depthSurfaces = 0;
    std::uint64_t claims = 0;
    std::uint64_t links = 0;
    bool operator==(const TableState&) const = default;
};

TableState CurrentTableState() {
    if (!TableReuseEnabled()) return {};
    return {GuestMemory::UnwatchSerial(), GuestAllocations::GuestAllocationsGeneration_nid_postfix(), DepthSurfacesSerial(), MultisampleClaimSerial(), GuestWriteWatch::GuestWriteWatchLinkSerial_nid_postfix()};
}

constexpr auto NoRepresentative = std::numeric_limits<std::uint32_t>::max();

struct VariantProof {
    std::vector<VariantKeySpan> keys;
    std::vector<VariantWrite> writes;
};

std::vector<std::uint32_t> variantRepresentatives(const Context& context, const ShaderRecompiler::DescriptorBinding& binding, std::uint64_t elementBase, std::uint64_t capacity, VariantProof* proof = nullptr);
bool variantKeysShared(const Context& context, const ShaderRecompiler::DescriptorBinding& binding, std::uint32_t chosen, std::uint32_t member, std::uint64_t dccAddress, VariantKeySpan* span = nullptr);
std::vector<std::uint32_t> arrayPartners(const ShaderRecompiler::DescriptorBinding& binding, std::uint64_t elementBase, std::uint64_t capacity);

struct ReusedTableElement {
    TextureKey key{};
    std::weak_ptr<Texture> texture;
    GuestTextureResource resource{};
    std::uint64_t guestBytes = 0;
    bool firstLayer = false;
    bool rejected = false;
    std::string message;
    bool live = false;
    bool substitute = false;
    std::uint32_t representative = NoRepresentative;
    bool partner = false;
    bool compared = false;
};

struct ReusedTable {
    VkDevice device = VK_NULL_HANDLE;
    TableState state;
    std::uint64_t pendingSerial = 0;
    std::uint64_t collectEpoch = 0;
    std::uint64_t collectSince = 0;
    std::uint64_t releasedSerial = 0;
    bool shareable = true;
    std::vector<std::uint32_t> words;
    std::vector<ShaderRecompiler::DescriptorImageShape> shapes;
    ShaderRecompiler::ElementFlags depthCompare;
    std::vector<ReusedTableElement> elements;
    std::vector<GuestMemory::UnchangedQuery> queries;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> mappingRanges;
    std::vector<std::uint64_t> imageSamplers;
    std::vector<std::uint32_t> samplers;
    std::vector<std::string> bound;
    bool replayable = false;
    std::vector<std::uint32_t> representatives;
    VariantProof variantProof;
    std::vector<std::list<CachedTexture>::iterator> cachedEntries;
    std::uint64_t cachedErasures = std::numeric_limits<std::uint64_t>::max();
    std::vector<std::uint32_t> order;
    std::size_t retainedBytes = 0;
};

constexpr std::size_t ReusedTableCount = 4;
constexpr std::size_t LargeReusedTableEntries = 1024;
constexpr std::size_t LargeReusedTableBytes = 256u * 1024u * 1024u;

std::size_t ReusedTableBytes(const ReusedTable& table) {
    const auto reserved = []<typename TValue>(const std::vector<TValue>& values) {
        return values.capacity() * sizeof(TValue);
    };
    const auto inlineCapacity = std::string().capacity();
    const auto heapText = [inlineCapacity](const std::string& value) {
        return value.capacity() > inlineCapacity ? value.capacity() + 1u : 0u;
    };
    const auto depthFlags = table.depthCompare.size();
    std::size_t bytes = sizeof(table) + reserved(table.words) + reserved(table.shapes) + reserved(table.elements) +
        reserved(table.queries) + reserved(table.ranges) + reserved(table.imageSamplers) + reserved(table.samplers) +
        reserved(table.bound) + reserved(table.representatives) + reserved(table.cachedEntries) + reserved(table.order);
    if (depthFlags > 64u) bytes += 8u * ((depthFlags - 1u) / 64u + 1u);
    const std::weak_ptr<Texture> noTexture;
    constexpr auto textureAllocation = sizeof(Texture) + 2u * sizeof(std::weak_ptr<Texture>) + alignof(Texture);
    for (const auto& element : table.elements) {
        bytes += heapText(element.message);
        if (element.texture.owner_before(noTexture) || noTexture.owner_before(element.texture)) bytes += textureAllocation;
    }
    for (const auto& message : table.bound) bytes += heapText(message);
    return bytes;
}

struct ReusedTableCache {
    ReusedTableCache() { tables.reserve(ReusedTableCount + 1); }

    std::mutex mutex;
    std::vector<std::unique_ptr<ReusedTable>> tables;
};

ReusedTableCache& ReusedTables() {
    static ReusedTableCache cache;
    return cache;
}

bool SameTable(const ReusedTable& table, VkDevice device, const ShaderRecompiler::DescriptorBinding& binding) {
    return table.device == device && table.words == binding.guestDescriptor && table.shapes == binding.imageShapes && table.depthCompare == binding.imageDepthCompare;
}

using TableRange = std::pair<std::uint64_t, std::uint64_t>;

std::vector<TableRange> MergedTableRanges(std::vector<TableRange> ranges) {
    std::sort(ranges.begin(), ranges.end());
    std::size_t merged = 0;
    for (const auto& range : ranges) {
        if (range.first >= range.second) continue;
        if (merged != 0 && range.first <= ranges[merged - 1].second) {
            ranges[merged - 1].second = std::max(ranges[merged - 1].second, range.second);
        } else {
            ranges[merged++] = range;
        }
    }
    ranges.resize(merged);
    return ranges;
}

bool ChangedTableRange(std::span<const TableRange> ranges, std::span<const TableRange> changes) {
    return std::ranges::any_of(changes, [&](const TableRange& change) {
        const auto next = std::ranges::upper_bound(ranges, change.first, {}, &TableRange::second);
        return next != ranges.end() && next->first < change.second;
    });
}

bool RebaseTable(ReusedTable& table, const TableState& state) {
    if (table.state == state) return true;
    if (table.mappingRanges.empty() || table.state.depthSurfaces != state.depthSurfaces || table.state.claims != state.claims || table.state.links != state.links) return false;
    std::vector<TableRange> changes;
    auto rebased = table.state;
    if (rebased.unwatched != state.unwatched && !GuestMemory::UnwatchChangesSince(rebased.unwatched, changes, rebased.unwatched)) return false;
    if (!GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(rebased.allocations, changes, rebased.allocations)) return false;
    if (rebased != CurrentTableState() || ChangedTableRange(table.mappingRanges, changes)) return false;
    table.state = rebased;
    table.collectEpoch = 0;
    return true;
}

std::unique_ptr<ReusedTable> TakeReusedTable(VkDevice device, const ShaderRecompiler::DescriptorBinding& binding, std::uint64_t epoch) {
    if (!TableReuseEnabled() || epoch == 0) return nullptr;
    auto& cache = ReusedTables();
    const std::lock_guard lock(cache.mutex);
    if (GuestAllocations::GuestAllocationsRetiring_nid_no_patch()) return nullptr;
    const auto state = CurrentTableState();
    std::erase_if(cache.tables, [&](const auto& table) { return !RebaseTable(*table, state); });
    const auto found = std::find_if(cache.tables.begin(), cache.tables.end(), [&](const auto& table) {
        return (table->collectEpoch == epoch || table->shareable) && SameTable(*table, device, binding);
    });
    if (found == cache.tables.end()) return nullptr;
    auto table = std::move(*found);
    cache.tables.erase(found);
    return table;
}

bool TableCurrent(ReusedTable& table) {
    const auto epoch = GuestMemory::ThreadCollectEpoch();
    const auto since = GuestMemory::CollectSince();
    const bool collect = epoch != table.collectEpoch || since > table.collectSince;
    if (collect) {
        for (const auto& query : table.queries) {
            if (!HostOnlySampleRanges(query.address, query.bytes).empty() || !FlushDepthPlanes(query.address, query.bytes).empty()) return false;
            if (GuestMemory::CollectWrites(query.address, query.bytes) == 0) return false;
        }
    }
    if (!keySpansHold(table.variantProof.keys) || !writeExtentsHold(table.variantProof.writes)) return false;
    const auto serial = StorageTexture::PendingSerial();
    if (serial != table.pendingSerial) {
        if (StorageTexture::AnyPendingOverlaps(table.ranges) || StorageTexture::PendingSerial() != serial) return false;
        table.pendingSerial = serial;
    }
    if (!GuestMemory::UnchangedSinceAll(table.queries) || table.state != CurrentTableState() || GuestAllocations::GuestAllocationsRetiring_nid_no_patch()) return false;
    table.collectEpoch = epoch;
    table.collectSince = since;
    return true;
}

bool CachedTableTextures(ReusedTable& table, std::vector<std::shared_ptr<Texture>>& cached) {
    auto& cache = Textures();
    std::lock_guard lock(cache.mutex);
    auto& entries = table.cachedEntries;
    if (table.cachedErasures == cache.erasures && !RuntimeSwitches::Set(RuntimeSwitch::NoTableEntryMemo)) {
        TextureCounts().tableEntryMemoHits.fetch_add(1, std::memory_order_relaxed);
    } else {
        table.cachedErasures = std::numeric_limits<std::uint64_t>::max();
        entries.clear();
        entries.reserve(table.queries.size());
        for (std::size_t position = 0; position < table.elements.size(); ++position) {
            const auto& element = table.elements[table.order.empty() ? position : table.order[position]];
            if (element.rejected || element.live || element.substitute || element.partner) continue;
            const auto it = findTexture(cache, element.key);
            if (it == cache.entries.end() || it->texture != element.texture.lock()) {
                entries.clear();
                return false;
            }
            entries.push_back(it);
        }
        table.cachedErasures = cache.erasures;
    }
    cached.reserve(entries.size());
    for (const auto it : entries) {
        cached.push_back(it->texture);
        touchTexture(cache, it);
    }
    return true;
}

void logTableLookups(const ReusedTable& table, const std::vector<std::shared_ptr<Texture>>& cached) {
    if (RuntimeSwitches::Set(RuntimeSwitch::NoExtendedFastProofs)) return;
    std::size_t kept = 0;
    for (std::size_t position = 0; position < table.elements.size(); ++position) {
        const auto& element = table.elements[table.order.empty() ? position : table.order[position]];
        if (element.rejected || element.live || element.substitute || element.partner) continue;
        if (kept >= cached.size() || kept >= table.queries.size()) return;
        logLookup({cached[kept].get(), element.resource, element.guestBytes, DccKeys::Uncompressed, table.queries[kept].generation, nullptr});
        ++kept;
    }
}

void SkipComparedLookups(const ReusedTable& table, std::vector<std::shared_ptr<Texture>>& proved) {
    std::uint64_t skipped = 0;
    {
        auto& cache = Textures();
        std::lock_guard lock(cache.mutex);
        for (std::size_t element = 0; element < table.elements.size() && element < proved.size(); ++element) {
            const auto& entry = table.elements[element];
            if (!entry.compared) continue;
            auto texture = entry.texture.lock();
            const auto it = texture == nullptr ? cache.entries.end() : findTexture(cache, entry.key);
            const bool intact = it != cache.entries.end() && it->texture == texture && it->source == nullptr && !it->slabs.has_value() && !it->committed.has_value() && it->generation == 0 && it->keys == DccKeys::Uncompressed && it->surfaceBytes == entry.guestBytes && it->serial != 0;
            const auto known = intact ? PeekPrecompared(it->serial) : std::nullopt;
            const auto address = entry.resource.baseAddress;
            const auto bytes = static_cast<std::size_t>(entry.guestBytes);
            if (!known.has_value() || !*known || Recorder::SnapshotWriteOverlaps(address, bytes) || GuestWritesQueuedIn(address, bytes)) continue;
            GuestMemory::FlushGpuWrites(address, bytes);
            touchTexture(cache, it);
            logLookup({texture.get(), entry.resource, entry.guestBytes, DccKeys::Uncompressed, 0, nullptr});
            proved[element] = std::move(texture);
            ++skipped;
        }
    }
    if (skipped == 0) return;
    if (auto* recorder = Recorder::Active(); recorder != nullptr) recorder->BoundKeptBytes();
    TextureCounts().lookupsSkipped.fetch_add(skipped, std::memory_order_relaxed);
}

void RememberTable(std::unique_ptr<ReusedTable> table) {
    if (table->elements.size() >= LargeReusedTableEntries) {
        table->retainedBytes = ReusedTableBytes(*table);
        if (table->retainedBytes > LargeReusedTableBytes) return;
    }
    auto& cache = ReusedTables();
    const std::lock_guard lock(cache.mutex);
    if (table->state != CurrentTableState()) return;
    std::erase_if(cache.tables, [&](const auto& entry) {
        return entry->device == table->device && entry->words == table->words && entry->shapes == table->shapes && entry->depthCompare == table->depthCompare;
    });
    cache.tables.insert(cache.tables.begin(), std::move(table));
    std::size_t smallTables = 0;
    std::size_t largeBytes = 0;
    std::erase_if(cache.tables, [&](const auto& entry) {
        if (entry->elements.size() < LargeReusedTableEntries) return ++smallTables > ReusedTableCount;
        if (entry->retainedBytes > LargeReusedTableBytes - largeBytes) return true;
        largeBytes += entry->retainedBytes;
        return false;
    });
}

std::string HexText(std::uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "%llx", static_cast<unsigned long long>(value));
    return text;
}

void ValidateRuntimeResources(const CompiledShader& shader, std::span<const std::byte> data) {
    Require(shader.program != nullptr, "missing compiled shader");
    const auto& program = *shader.program;
    const auto& descriptors = program.bindings;
    constexpr auto bindingCount = static_cast<std::uint32_t>(ShaderRecompiler::RuntimeAbi::Binding::Count);
    std::array<const ShaderRecompiler::DescriptorBinding*, bindingCount> heaps{};
    if (program.runtimeImageCount != 0u) {
        for (const auto& binding : descriptors) {
            if (binding.role != ShaderRecompiler::DescriptorRole::GuestImages) continue;
            auto& heap = heaps[binding.binding % bindingCount];
            Require(heap == nullptr, "duplicate runtime image binding");
            heap = &binding;
        }
    }
    Require(data.size() == program.shaderDataDwords * sizeof(std::uint32_t), "invalid compact shader data size");
    constexpr auto metadataWords = sizeof(ShaderRecompiler::RuntimeAbi::ResourceMetadata) / sizeof(std::uint32_t);
    Require(program.imageMetadataDword <= program.shaderDataDwords && program.runtimeImageCount <= (program.shaderDataDwords - program.imageMetadataDword) / metadataWords, "runtime image metadata exceeds shader data");
    for (const auto index : program.runtimeImageResources) {
        Require(index < program.runtimeImageCount, "runtime image resource exceeds its compact layout");
        const auto offset = program.imageMetadataDword + index * metadataWords;
        std::array<std::uint32_t, 3> header;
        std::memcpy(header.data(), data.data() + offset * sizeof(std::uint32_t), sizeof(header));
        const auto [kind, first, count] = header;
        Require(count != 0u, "runtime image metadata has no descriptor elements");
        Require(kind < heaps.size() && heaps[kind] != nullptr, "runtime metadata references an unbound image heap");
        Require(first < heaps[kind]->count && count <= heaps[kind]->count - first, "runtime metadata exceeds its bound heap");
    }
}

void ValidatePushedImageData(const CompiledShader& shader) {
    const auto& program = *shader.program;
    if (program.runtimeImageCount == 0u || program.pushConstants.empty()) return;
    const auto size = program.stencilReferences.empty() ? program.pushConstants.size() : program.stencilReferenceDword * sizeof(std::uint32_t);
    if (size == 0u) return;
    Require(size <= ShaderRecompiler::RuntimeAbi::PushConstantDwords * sizeof(std::uint32_t) && size <= program.pushConstants.size(), "invalid pushed image metadata size");
    ValidateRuntimeResources(shader, std::as_bytes(std::span(program.pushConstants)).first(size));
}

}

void ShaderResources::buildPrepare(std::span<const CompiledShader> shaders, const ColorTarget* target, std::uint32_t colorAttachments, std::uint64_t indexAddress, std::size_t indexBytes) {
    registeredImageViews.clear();
    imageTableRanges.clear();
    for (const auto& shader : shaders) if (shader.registeredImageViews != nullptr) registeredImageViews.insert(registeredImageViews.end(), shader.registeredImageViews->begin(), shader.registeredImageViews->end());
    Require(registeredImageViewsCurrent(registeredImageViews), "AGC graphics: registered image range changed after resource capture");
    PerformanceTimer frameTiming("Resources.Prepare");
    const auto stageStart = BuildProfiled() ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    phaseStart = stageStart;
    if (BuildProfiled()) {
        auto& profile = ThreadBuilds();
        if (++profile.builds % 1000 == 0) profile.merge();
    }
    try {
        Require(!shaders.empty() && context.limits.maxBoundDescriptorSets >= 1, "shader descriptor set exceeds device limits");
        if (shaders.size() == 1u) refreshResourceKey = ContentKey(shaders.front(), false, true);
        std::size_t plannedBindings = 0;
        std::size_t plannedAllocations = 0;
        std::vector<const ShaderRecompiler::RecompileResult*> imageRangePrograms;
        for (const auto& shader : shaders) {
            if (shader.program == nullptr) continue;
            plannedBindings += shader.program->bindings.size();
            for (const auto& binding : shader.program->bindings) {
                if (binding.role != ShaderRecompiler::DescriptorRole::GuestImages && binding.role != ShaderRecompiler::DescriptorRole::GuestSamplers) plannedAllocations += binding.count;
            }
            if (!shader.program->imageTableRanges.empty() && std::ranges::find(imageRangePrograms, shader.program) == imageRangePrograms.end()) {
                imageRangePrograms.push_back(shader.program);
                imageTableRanges.insert(imageTableRanges.end(), shader.program->imageTableRanges.begin(), shader.program->imageTableRanges.end());
            }
        }
        bindings.reserve(plannedBindings);
        allocations.reserve(plannedAllocations);
        std::vector<std::uint32_t> occupied;
        occupied.reserve(plannedBindings);
        for (const auto& shader : shaders) {
            Require(shader.program != nullptr, "missing compiled shader");
            ShaderRecompiler::RuntimeAbi::RequireVersion(shader.program->runtimeAbiVersion);
            ValidatePushedImageData(shader);
            if (shader.program->poisonedSrtReads != 0) {
                const auto& programBindings = shader.program->bindings;
                const auto flat = std::find_if(programBindings.begin(), programBindings.end(), [](const ShaderRecompiler::DescriptorBinding& binding) { return binding.role == ShaderRecompiler::DescriptorRole::FlattenedSrt; });
                if (flat != programBindings.end()) srtGuardFaults.push_back({IrStage(shader.stage), flat->guestDescriptor});
            }
            const VkShaderStageFlags flags = VulkanStage(shader.stage);
            for (const auto& [base, bytes] : BindlessReadableRanges(*shader.program)) {
                guestMemory.AddReadable(base, static_cast<std::size_t>(bytes));
                bindlessReads.emplace_back(base, base + bytes);
            }
            const std::uint64_t heapHeader = shader.program->bindlessHeap ? 1u : 0u;
            std::uint64_t stageStorageBuffers = heapHeader;
            std::uint64_t stageResources = heapHeader + (shader.stage == ShaderRecompiler::ShaderStage::Fragment ? colorAttachments : 0);
            Require(stageResources <= context.limits.maxPerStageResources, "shader descriptors exceed per-stage limits");
            std::vector<std::size_t> offsetsInData;
            std::int64_t shaderData = -1;
            const auto firstSampler = samplers.size();
            const auto firstDeferred = deferredImages.size();
            const auto requireStageLimits = [&] {
                if (stageStorageBuffers <= context.limits.maxPerStageDescriptorStorageBuffers && stageResources <= context.limits.maxPerStageResources) return;
                const auto& limits = context.descriptorIndexingLimits;
                const auto storageLimit = context.storageBufferUpdateAfterBind ? UpdateAfterBindPoolLimit(context.limits.maxPerStageDescriptorStorageBuffers, limits.maxPerStageDescriptorUpdateAfterBindStorageBuffers) : context.limits.maxPerStageDescriptorStorageBuffers;
                Require(stageStorageBuffers <= storageLimit && stageResources <= limits.maxPerStageUpdateAfterBindResources, "shader descriptors exceed per-stage limits");
                updateAfterBind = true;
            };
            for (const auto& binding : shader.program->bindings) {
                Require(binding.descriptorSet == ShaderRecompiler::RuntimeAbi::DescriptorSet || (shader.stage == ShaderRecompiler::ShaderStage::Fragment && binding.descriptorSet == ShaderRecompiler::RuntimeAbi::FragmentDescriptorSet), "unexpected descriptor set: a shader resource must use its stage's descriptor set");
                if (binding.role == ShaderRecompiler::DescriptorRole::ImageTable || binding.role == ShaderRecompiler::DescriptorRole::ImageStorageTable) {
                    const bool storage = binding.role == ShaderRecompiler::DescriptorRole::ImageStorageTable;
                    Require(binding.binding == (storage ? ShaderRecompiler::RuntimeAbi::ImageStorageTableBinding : ShaderRecompiler::RuntimeAbi::ImageTableBinding) && binding.kind == (storage ? ShaderRecompiler::DescriptorKind::StorageImage : ShaderRecompiler::DescriptorKind::SampledImage) && binding.guestDescriptor.size() == static_cast<std::size_t>(binding.count) * 8u && binding.imageShapes.size() == binding.count && binding.imageDepthCompare.size() == binding.count && binding.imageSamplers.size() == binding.count, "image table binding is malformed");
                    auto& table = tableStage(shader);
                    Require(storage ? !table.storage : !table.sampled, "a stage binds two image tables");
                    Require(table.images == nullptr || table.images->count == binding.count, "a stage's image tables disagree on their elements");
                    (storage ? table.storage : table.sampled) = true;
                    table.images = &binding;
                    table.firstSampler = firstSampler;
                    continue;
                }
                Require(std::find(occupied.begin(), occupied.end(), binding.binding) == occupied.end(), "duplicate shader binding");
                occupied.push_back(binding.binding);
                if (binding.role == ShaderRecompiler::DescriptorRole::SamplerTable) {
                    addSamplerTable(binding, flags, tableStage(shader));
                    continue;
                }
                if (binding.role == ShaderRecompiler::DescriptorRole::ImageTableMap) {
                    Require(binding.kind == ShaderRecompiler::DescriptorKind::StorageBuffer && binding.count == 1 && binding.guestDescriptor.size() >= ShaderRecompiler::ImageTableAbi::HeaderWords && !binding.readOnly && binding.guestDescriptor[ShaderRecompiler::ImageTableAbi::HeaderVersion] == ShaderRecompiler::ImageTableAbi::Version, "image table map binding is malformed");
                    const auto size = binding.guestDescriptor.size() * sizeof(std::uint32_t);
                    Require(size <= context.limits.maxStorageBufferRange, "image table map exceeds the storage buffer range limit");
                    stageStorageBuffers += 1;
                    stageResources += 1;
                    storageBuffers += 1;
                    requireStageLimits();
                    auto& table = tableStage(shader);
                    Require(table.mapAllocation == std::numeric_limits<std::size_t>::max(), "a stage binds two image table maps");
                    table.map = binding.guestDescriptor;
                    allocations.push_back({0, size, false, std::make_unique<Buffer>(context, size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT), ShaderRecompiler::DescriptorRole::ImageTableMap});
                    table.mapAllocation = allocations.size() - 1u;
                    bindings.push_back({{binding.binding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, flags, nullptr}, {allocations.size() - 1u}});
                    continue;
                }
                const bool addressRole = binding.role == ShaderRecompiler::DescriptorRole::BdaPagetable || binding.role == ShaderRecompiler::DescriptorRole::FaultBuffer;
                const bool bufferRole = addressRole || binding.role == ShaderRecompiler::DescriptorRole::GuestBuffers || binding.role == ShaderRecompiler::DescriptorRole::ShaderData || binding.role == ShaderRecompiler::DescriptorRole::FlattenedSrt || binding.role == ShaderRecompiler::DescriptorRole::Gds;
                const bool imageRole = binding.role == ShaderRecompiler::DescriptorRole::GuestImages || binding.role == ShaderRecompiler::DescriptorRole::GuestSamplers;
                if (imageRole) {
                    if (binding.kind == ShaderRecompiler::DescriptorKind::SampledImage || binding.kind == ShaderRecompiler::DescriptorKind::StorageImage) stageResources += binding.count;
                    requireStageLimits();
                    addImageBinding(binding, flags);
                    continue;
                }
                if (!bufferRole) Require(false, std::string("unsupported descriptor role ") + roleName(binding.role));
                if (binding.kind != ShaderRecompiler::DescriptorKind::StorageBuffer) Require(false, std::string("unsupported descriptor kind ") + kindName(binding.kind) + " for role " + roleName(binding.role) + ": only StorageBuffer is supported");
                Require(!binding.readOnly, "read-only descriptors are unsupported because the recompiler emits no NonWritable decoration");
                Require(binding.count != 0, "empty descriptor binding");
                stageStorageBuffers += binding.count;
                stageResources += binding.count;
                storageBuffers += binding.count;
                requireStageLimits();
                Binding item{{binding.binding, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, binding.count, flags, nullptr}, {}};
                if (binding.role == ShaderRecompiler::DescriptorRole::GuestBuffers) {
                    Require(binding.guestDescriptor.size() == static_cast<std::uint64_t>(binding.count) * 4, "guest buffer descriptor must contain four DWORDs per array element");
                    for (std::uint32_t element = 0; element < binding.count; ++element) {
                        // An element the recompiler did not classify (a producer without the
                        // vector) counts as written, like imageWritten below.
                        const bool written = element >= binding.bufferWritten.size() || binding.bufferWritten[element];
                        const bool atomic = element < binding.bufferAtomic.size() && binding.bufferAtomic[element];
                        const bool read = element < binding.bufferRead.size() && binding.bufferRead[element];
                        const std::uint32_t extent = element < binding.bufferExtent.size() ? binding.bufferExtent[element] : 0u;
                        const auto index = addGuestBuffer(binding, element, target, indexAddress, indexBytes, written, atomic, read, extent);
                        const bool classified = element < binding.bufferWritten.size() && element < binding.bufferRead.size() && element < binding.bufferAtomic.size();
                        allocations[index].stored = classified && allocations[index].guest && allocations[index].written && binding.bufferWritten[element];
                        allocations[index].writeOnly = allocations[index].stored && !read && !atomic;
                        const auto& push = shader.program->pushConstants;
                        const auto pushDataBytes = shader.program->stencilReferences.empty() ? push.size() : shader.program->stencilReferenceDword * sizeof(std::uint32_t);
                        if (pushDataBytes != 0u) {
                            const auto position = shader.program->memoryOffsetDword * 4u + element;
                            Require(position < pushDataBytes, "guest buffer offset lies outside the shader's push constants");
                            allocations[index].pushByte = static_cast<std::int32_t>(shader.pushConstantOffset + position);
                        } else {
                            allocations[index].dataByte = shader.program->memoryOffsetDword * 4u + element;
                            offsetsInData.push_back(index);
                        }
                        item.allocations.push_back(index);
                    }
                } else if (addressRole) {
                    item.allocations.push_back(allocations.size());
                    allocations.push_back({0, 0, false, nullptr, binding.role});
                } else if (binding.role == ShaderRecompiler::DescriptorRole::Gds) {
                    Require(binding.count == 1 && binding.guestDescriptor.empty(), "invalid GDS descriptor contract");
                    const auto gds = Pm4::GdsAddress();
                    guestMemory.AddWritable(gds, Pm4::GdsBindingBytes, true);
                    guestMemory.AddFillTarget(gds + Pm4::GdsOrderedTurnOffset, sizeof(std::uint32_t));
                    item.allocations.push_back(allocations.size());
                    allocations.push_back({gds, Pm4::GdsBindingBytes, true, nullptr, ShaderRecompiler::DescriptorRole::ShaderData, true});
                } else {
                    Require(binding.count == 1, "shader data and flattened SRT descriptors must not be arrays");
                    Require(!binding.guestDescriptor.empty(), "empty shader data descriptor");
                    if (binding.role == ShaderRecompiler::DescriptorRole::ShaderData) {
                        ValidateRuntimeResources(shader, std::as_bytes(std::span(binding.guestDescriptor)));
                    }
                    item.allocations.push_back(addDataBuffer(binding.guestDescriptor));
                    if (AgcDriver::DriverDetail::ThinDrawEnabled()) thinDataSlots.push_back({static_cast<std::size_t>(&shader - shaders.data()), binding.role, item.allocations.back()});
                    if (binding.role == ShaderRecompiler::DescriptorRole::ShaderData) shaderData = static_cast<std::int64_t>(item.allocations.back());
                }
                bindings.push_back(std::move(item));
            }
            for (const auto index : offsetsInData) allocations[index].dataAllocation = shaderData;
            for (auto index = firstDeferred; index < deferredImages.size(); ++index) {
                deferredImages[index].firstSampler = firstSampler;
                deferredImages[index].samplerCount = samplers.size() - firstSampler;
            }
            for (auto& table : tableStages) {
                if (table.program == shader.program && table.images != nullptr) table.samplerCount = samplers.size() - table.firstSampler;
            }
        }
        splitSets = SplitsSets(context, shaders);
        std::array<VkShaderStageFlags, 2> tableFlags{};
        std::array<VkShaderStageFlags, 2> storageTableFlags{};
        for (auto& table : tableStages) {
            Require(table.mapAllocation != std::numeric_limits<std::size_t>::max(), "an image table stage has no map");
            const auto& map = table.map;
            Require(map.size() >= ShaderRecompiler::ImageTableAbi::HeaderWords, "image table map is truncated");
            const auto elements = table.images != nullptr ? table.images->count : 0u;
            Require(map[ShaderRecompiler::ImageTableAbi::HeaderElementCount] == elements, "image table map disagrees with its image binding");
            const auto faults = map[ShaderRecompiler::ImageTableAbi::HeaderElementFaults];
            const auto samplerFaults = map[ShaderRecompiler::ImageTableAbi::HeaderSamplerFaults];
            Require(static_cast<std::uint64_t>(faults) + elements <= map.size() && static_cast<std::uint64_t>(samplerFaults) + map[ShaderRecompiler::ImageTableAbi::HeaderSamplerCount] <= map.size(), "image table map is truncated");
            if (table.images == nullptr) continue;
            table.set = splitSets && table.stage == ShaderRecompiler::ShaderStage::Fragment ? 1u : 0u;
            table.elementBase = tableElements[table.set];
            table.map[ShaderRecompiler::ImageTableAbi::HeaderElementBase] = table.elementBase;
            tableElements[table.set] += elements;
            if (table.sampled) tableFlags[table.set] |= VulkanStage(table.stage);
            if (table.storage) storageTableFlags[table.set] |= VulkanStage(table.stage);
        }
        for (std::uint32_t set = 0; set < storageTableFlags.size(); ++set) {
            if (storageTableFlags[set] == 0) continue;
            bindings.push_back({{ShaderRecompiler::RuntimeAbi::ImageStorageTableBinding, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, StorageTableCapacity(context), storageTableFlags[set], nullptr}, {}, {}, VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT, static_cast<std::int32_t>(set)});
            storageTableBindings[set] = bindings.size() - 1u;
        }
        for (std::uint32_t set = 0; set < tableFlags.size(); ++set) {
            if (tableFlags[set] == 0) continue;
            Require(context.imageTableCapacity != 0, "image tables need runtimeDescriptorArray, descriptorBindingPartiallyBound and descriptorBindingVariableDescriptorCount, which the device lacks");
            const VkDescriptorBindingFlags imageTableFlags = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT | (context.imageTableUpdateAfterBind ? VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT : 0);
            bindings.push_back({{ShaderRecompiler::RuntimeAbi::ImageTableBinding, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, context.imageTableCapacity, tableFlags[set], nullptr}, {}, {}, imageTableFlags, static_cast<std::int32_t>(set)});
            tableBindings[set] = bindings.size() - 1u;
        }
        if (storageBuffers > context.limits.maxDescriptorSetStorageBuffers) {
            const auto maxPipelineStorageBuffers = context.storageBufferUpdateAfterBind ? UpdateAfterBindPoolLimit(context.limits.maxDescriptorSetStorageBuffers, context.descriptorIndexingLimits.maxDescriptorSetUpdateAfterBindStorageBuffers) : context.limits.maxDescriptorSetStorageBuffers;
            if (storageBuffers > maxPipelineStorageBuffers) throw std::runtime_error(DescriptorLimitError("typed heaps exceed descriptor set storage buffer capacity", storageBuffers, maxPipelineStorageBuffers));
            updateAfterBind = true;
        }
        timing.bindingsMs = phase(BuildPhase::Bindings);
        // For every build, locked ones included: their stage B then takes the fast path too, and the
        // collects cost the same wherever they run.
        if (precollectImages()) phase(BuildPhase::Precollect);
        if (drawBuild && !usesBda && std::all_of(allocations.begin(), allocations.end(), [&](const Allocation& allocation) { return !allocation.guest || allocation.pushByte >= 0 || (allocation.dataAllocation >= 0 && allocation.dataByte < allocations[static_cast<std::size_t>(allocation.dataAllocation)].size); })) guestMemory.AllowAdjustedRegions();
        requireGuestBuffers({}, !unlockedPrepare);
        guestMemory.UploadPrepare(usesBda);
        timing.uploadMs = phase(BuildPhase::Upload);
        splitSets = SplitsSets(context, shaders);
        std::array<std::vector<VkDescriptorSetLayoutBinding>, 2> descriptions;
        bool tablesUpdateAfterBind = false;
        dynamicBuffers = makeBuffersDynamic(context, updateAfterBind || std::any_of(bindings.begin(), bindings.end(), [](const Binding& binding) { return (binding.flags & VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT) != 0; }), bindings, [](Binding& binding) -> VkDescriptorSetLayoutBinding& { return binding.layout; });
        for (const auto& binding : bindings) {
            if (binding.layout.descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC) dynamicBufferCounts[setOf(binding)] += binding.layout.descriptorCount;
        }
        for (const auto& binding : bindings) {
            const auto set = setOf(binding);
            descriptions[set].push_back(binding.layout);
            (set == 0 ? layoutBindingFlags : fragmentBindingFlags).push_back(binding.flags | (updateAfterBind && context.storageBufferUpdateAfterBind && binding.layout.descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER ? VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT : 0));
            tablesUpdateAfterBind |= (binding.flags & VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT) != 0;
            auto& key = set == 0 ? layoutKey : fragmentLayoutKey;
            key.insert(key.end(), {binding.layout.binding, static_cast<std::uint32_t>(binding.layout.descriptorType), binding.layout.descriptorCount, binding.layout.stageFlags});
        }
        updateAfterBind = updateAfterBind || tablesUpdateAfterBind;
        if (updateAfterBind) {
            layoutKey.push_back(VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT);
            if (splitSets) fragmentLayoutKey.push_back(VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT);
        }
        static const bool noLayoutCache = std::getenv("APS5_NO_LAYOUT_CACHE") != nullptr;
        static const bool noPoolCache = std::getenv("APS5_NO_POOL_CACHE") != nullptr;
        const auto tableDescriptorCount = [&](std::size_t set) { return std::max(1u, std::min(tableElements[set], context.imageTableCapacity)); };
        const auto tableVariableCount = [&](std::size_t set) { return tableBindings[set] != std::numeric_limits<std::size_t>::max() ? std::optional<std::uint32_t>(tableDescriptorCount(set)) : std::nullopt; };
        const auto splitPoolSizes = [&](std::size_t set) {
            std::map<VkDescriptorType, std::uint32_t> counts;
            for (std::size_t index = 0; index < bindings.size(); ++index) {
                if (setOf(bindings[index]) != set) continue;
                counts[bindings[index].layout.descriptorType] += index == tableBindings[set] ? tableDescriptorCount(set) : bindings[index].layout.descriptorCount;
            }
            std::vector<VkDescriptorPoolSize> sizes;
            for (const auto& [type, count] : counts) sizes.push_back({type, count});
            return sizes;
        };
        const auto allocateVariableSet = [&](VkDescriptorPool from, VkDescriptorSetLayout layout, std::optional<std::uint32_t> variableCount) {
            const std::uint32_t variable = variableCount.value_or(0u);
            VkDescriptorSetVariableDescriptorCountAllocateInfoEXT variableInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO_EXT};
            variableInfo.descriptorSetCount = 1;
            variableInfo.pDescriptorCounts = &variable;
            VkDescriptorSetAllocateInfo allocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            allocation.pNext = variableCount.has_value() ? &variableInfo : nullptr;
            allocation.descriptorPool = from;
            allocation.descriptorSetCount = 1;
            allocation.pSetLayouts = &layout;
            VkDescriptorSet set = VK_NULL_HANDLE;
            Check(context.Function<PFN_vkAllocateDescriptorSets>("vkAllocateDescriptorSets")(context.device, &allocation, &set), "vkAllocateDescriptorSets");
            return set;
        };
        const auto createLayout = [&](const std::vector<std::uint32_t>& key, const std::vector<VkDescriptorSetLayoutBinding>& description, const std::vector<VkDescriptorBindingFlags>& flags, bool& owns) {
            if (context.descriptorCache != nullptr && !noLayoutCache) return context.descriptorCache->Layout(key, description, updateAfterBind, flags);
            ValidateDescriptorLayout(context, description, updateAfterBind);
            owns = true;
            return CreateSetLayout(context, description, updateAfterBind, flags);
        };
        _layout = createLayout(layoutKey, descriptions[0], layoutBindingFlags, ownsLayout);
        if (splitSets) {
            fragment.layout = createLayout(fragmentLayoutKey, descriptions[1], fragmentBindingFlags, fragment.ownsLayout);
            {
                const auto sizes = splitPoolSizes(1);
                const auto variableCount = tableVariableCount(1);
                if (context.descriptorCache != nullptr && !noPoolCache) {
                    fragment.cacheAllocation = context.descriptorCache->Allocate(fragment.layout, sizes, updateAfterBind, variableCount);
                    fragment.set = fragment.cacheAllocation.set;
                }
                if (fragment.set == VK_NULL_HANDLE) {
                    fragment.pool = CreateSetPool(context, sizes, updateAfterBind);
                    fragment.set = allocateVariableSet(fragment.pool, fragment.layout, variableCount);
                }
            }
        }
        if (splitSets) {
            const auto sizes = splitPoolSizes(0);
            const auto variableCount = tableVariableCount(0);
            if (context.descriptorCache != nullptr && !noPoolCache) {
                cacheAllocation = context.descriptorCache->Allocate(_layout, sizes, updateAfterBind, variableCount);
                _set = cacheAllocation.set;
            }
            if (_set == VK_NULL_HANDLE) {
                pool = CreateSetPool(context, sizes, updateAfterBind);
                _set = allocateVariableSet(pool, _layout, variableCount);
            }
        }
        if (!splitSets && !bindings.empty()) {
            // The set is sized from the plan: every image element becomes exactly one descriptor
            // when stage B looks it up.
            std::vector<VkDescriptorPoolSize> sizes;
            if (storageBuffers != 0) sizes.push_back({dynamicBuffers ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, static_cast<std::uint32_t>(storageBuffers)});
            const auto tableDescriptors = tableBindings[0] != std::numeric_limits<std::size_t>::max() ? tableDescriptorCount(0) : 0u;
            if (plannedSampledImages + tableDescriptors != 0) sizes.push_back({VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, plannedSampledImages + tableDescriptors});
            const auto storageTableDescriptors = storageTableBindings[0] != std::numeric_limits<std::size_t>::max() ? bindings[storageTableBindings[0]].layout.descriptorCount : 0u;
            if (plannedStorageImages + storageTableDescriptors != 0) sizes.push_back({VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, plannedStorageImages + storageTableDescriptors});
            std::uint32_t samplerDescriptors = 0;
            for (const auto& binding : bindings) {
                if (binding.layout.descriptorType == VK_DESCRIPTOR_TYPE_SAMPLER) samplerDescriptors += binding.layout.descriptorCount;
            }
            if (samplerDescriptors != 0) sizes.push_back({VK_DESCRIPTOR_TYPE_SAMPLER, samplerDescriptors});
            const auto variableCount = tableVariableCount(0);
            if (context.descriptorCache != nullptr && !noPoolCache) {
                const auto allocated = context.descriptorCache->Allocate(_layout, sizes, updateAfterBind, variableCount);
                _set = allocated.set;
                cacheAllocation = allocated;
            }
            if (_set == VK_NULL_HANDLE) {
                pool = CreateSetPool(context, sizes, updateAfterBind);
                const std::uint32_t variable = variableCount.value_or(0u);
                VkDescriptorSetVariableDescriptorCountAllocateInfoEXT variableInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO_EXT};
                variableInfo.descriptorSetCount = 1;
                variableInfo.pDescriptorCounts = &variable;
                VkDescriptorSetAllocateInfo allocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
                allocation.pNext = variableCount.has_value() ? &variableInfo : nullptr;
                allocation.descriptorPool = pool;
                allocation.descriptorSetCount = 1;
                allocation.pSetLayouts = &_layout;
                Check(context.Function<PFN_vkAllocateDescriptorSets>("vkAllocateDescriptorSets")(context.device, &allocation, &_set), "vkAllocateDescriptorSets");
            }
        }
        writeOnlyRanges.clear();
        for (const auto& item : allocations) {
            if (!item.writeOnly || item.size == 0) continue;
            const auto begin = item.address;
            const auto end = item.address + item.size;
            const auto firstDword = begin & ~std::uint64_t{3};
            const auto lastDword = (end + 3u) & ~std::uint64_t{3};
            const bool shared = std::any_of(allocations.begin(), allocations.end(), [&](const Allocation& other) { return !other.writeOnly && other.size != 0 && other.address < lastDword && firstDword < other.address + other.size; });
            if (!shared) writeOnlyRanges.emplace_back(begin, end);
        }
        timing.descriptorsMs = phase(BuildPhase::Descriptors);
        if (BuildProfiled()) {
            timing.prepareMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - stageStart).count();
            addBuildPhase(BuildPhase::StageA, timing.prepareMs);
        }
    } catch (...) {
        release();
        throw;
    }
}

bool SplitsSets(const Context& context, std::span<const CompiledShader> shaders) {
    const auto fragmentSet = [](const CompiledShader& shader) { return shader.program != nullptr && std::any_of(shader.program->bindings.begin(), shader.program->bindings.end(), [](const auto& binding) { return binding.descriptorSet == ShaderRecompiler::RuntimeAbi::FragmentDescriptorSet; }); };
    const auto fragmentStage = [](const CompiledShader& shader) { return shader.stage == ShaderRecompiler::ShaderStage::Fragment; };
    return std::any_of(shaders.begin(), shaders.end(), fragmentSet) || (context.graphicsPipelineLibrary && std::any_of(shaders.begin(), shaders.end(), fragmentStage));
}

namespace {

std::uint32_t ResourceBindingSet(bool split, std::uint32_t binding) {
    constexpr auto count = static_cast<std::uint32_t>(ShaderRecompiler::RuntimeAbi::Binding::Count);
    return split && binding / count == static_cast<std::uint32_t>(ShaderRecompiler::RuntimeAbi::Stage::Fragment) ? 1u : 0u;
}

struct SetLayoutPlan {
    bool split = false;
    std::array<std::vector<VkDescriptorSetLayoutBinding>, 2> descriptions;
    std::array<std::vector<VkDescriptorBindingFlags>, 2> bindingFlags;
    bool builderFits = true;
    bool updateAfterBind = false;
    std::uint64_t storageBuffers = 0;
    std::uint64_t maxPipelineStorageBuffers = 0;
};

SetLayoutPlan PlanSetLayouts(const Context& context, std::span<const CompiledShader> shaders, std::uint32_t colorAttachments) {
    SetLayoutPlan plan;
    auto& descriptions = plan.descriptions;
    auto& bindingFlags = plan.bindingFlags;
    const bool split = SplitsSets(context, shaders);
    plan.split = split;
    std::array<VkShaderStageFlags, 2> tableFlags{};
    std::array<VkShaderStageFlags, 2> storageTableFlags{};
    bool updateAfterBind = false;
    bool tablesUpdateAfterBind = false;
    std::uint64_t storageBuffers = 0;
    std::uint64_t samplers = 0;
    std::uint64_t sampledImages = 0;
    const auto& limits = context.limits;
    for (const auto& shader : shaders) {
        Require(shader.program != nullptr, "missing compiled shader");
        const VkShaderStageFlags flags = VulkanStage(shader.stage);
        std::uint64_t stageStorageBuffers = 0;
        std::uint64_t stageResources = shader.stage == ShaderRecompiler::ShaderStage::Fragment ? colorAttachments : 0u;
        plan.builderFits &= stageResources <= limits.maxPerStageResources;
        for (const auto& binding : shader.program->bindings) {
            const auto set = ResourceBindingSet(split, binding.binding);
            if (binding.role == ShaderRecompiler::DescriptorRole::ImageTable) {
                tableFlags[split && shader.stage == ShaderRecompiler::ShaderStage::Fragment ? 1 : 0] |= flags;
                continue;
            }
            if (binding.role == ShaderRecompiler::DescriptorRole::ImageStorageTable) {
                storageTableFlags[split && shader.stage == ShaderRecompiler::ShaderStage::Fragment ? 1 : 0] |= flags;
                continue;
            }
            if (binding.role == ShaderRecompiler::DescriptorRole::SamplerTable) {
                descriptions[set].push_back({binding.binding, VK_DESCRIPTOR_TYPE_SAMPLER, context.samplerTableCapacity, flags, nullptr});
                bindingFlags[set].push_back(VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | (context.samplerTableUpdateAfterBind ? VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT : 0));
                tablesUpdateAfterBind |= context.samplerTableUpdateAfterBind;
                continue;
            }
            const bool image = binding.role == ShaderRecompiler::DescriptorRole::GuestImages || binding.role == ShaderRecompiler::DescriptorRole::GuestSamplers;
            const auto type = !image ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : binding.kind == ShaderRecompiler::DescriptorKind::StorageImage ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : binding.kind == ShaderRecompiler::DescriptorKind::SampledImage ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLER;
            if (type == VK_DESCRIPTOR_TYPE_SAMPLER) {
                samplers += binding.count;
                plan.builderFits &= binding.count <= limits.maxPerStageDescriptorSamplers && samplers <= limits.maxDescriptorSetSamplers;
            } else {
                stageResources += binding.count;
            }
            if (type == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE) {
                sampledImages += binding.count;
                plan.builderFits &= binding.count <= limits.maxPerStageDescriptorSampledImages && sampledImages <= limits.maxDescriptorSetSampledImages;
            }
            if (type == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE) plan.builderFits &= binding.count <= limits.maxPerStageDescriptorStorageImages;
            if (type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) {
                stageStorageBuffers += binding.count;
                storageBuffers += binding.count;
            }
            if (stageStorageBuffers > limits.maxPerStageDescriptorStorageBuffers || stageResources > limits.maxPerStageResources) updateAfterBind = true;
            descriptions[set].push_back({binding.binding, type, binding.count, flags, nullptr});
            bindingFlags[set].push_back(0);
        }
        if (!context.storageBufferUpdateAfterBind) plan.builderFits &= stageStorageBuffers <= limits.maxPerStageDescriptorStorageBuffers;
    }
    for (std::size_t set = 0; set < storageTableFlags.size(); ++set) {
        if (storageTableFlags[set] == 0) continue;
        descriptions[set].push_back({ShaderRecompiler::RuntimeAbi::ImageStorageTableBinding, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, StorageTableCapacity(context), storageTableFlags[set], nullptr});
        bindingFlags[set].push_back(VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT);
    }
    for (std::size_t set = 0; set < tableFlags.size(); ++set) {
        if (tableFlags[set] == 0) continue;
        descriptions[set].push_back({ShaderRecompiler::RuntimeAbi::ImageTableBinding, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, context.imageTableCapacity, tableFlags[set], nullptr});
        bindingFlags[set].push_back(VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT | (context.imageTableUpdateAfterBind ? VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT : 0));
        tablesUpdateAfterBind |= context.imageTableUpdateAfterBind;
    }
    if (storageBuffers > context.limits.maxDescriptorSetStorageBuffers) updateAfterBind = true;
    plan.storageBuffers = storageBuffers;
    plan.maxPipelineStorageBuffers = (context.storageBufferUpdateAfterBind && updateAfterBind) ? UpdateAfterBindPoolLimit(context.limits.maxDescriptorSetStorageBuffers, context.descriptorIndexingLimits.maxDescriptorSetUpdateAfterBindStorageBuffers) : context.limits.maxDescriptorSetStorageBuffers;
    for (std::size_t set = 0; set < descriptions.size(); ++set) {
        for (std::size_t index = 0; index < descriptions[set].size(); ++index) {
            if (updateAfterBind && context.storageBufferUpdateAfterBind && descriptions[set][index].descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) bindingFlags[set][index] |= VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
        }
    }
    plan.updateAfterBind = updateAfterBind || tablesUpdateAfterBind;
    return plan;
}

struct LayoutDescriptors {
    VkShaderStageFlags stages;
    VkDescriptorType type;
    std::uint64_t count;
    bool updateAfterBindPool;
};

}

bool DrawDescriptorsFit(const Context& context, std::span<const CompiledShader> shaders, std::uint32_t colorAttachments) {
    const auto plan = PlanSetLayouts(context, shaders, colorAttachments);
    if (!plan.builderFits || plan.storageBuffers > plan.maxPipelineStorageBuffers) return false;
    std::vector<LayoutDescriptors> layout;
    for (std::size_t set = 0; set < plan.descriptions.size(); ++set) {
        if (set == 1u && !plan.split) continue;
        for (const auto& binding : plan.descriptions[set]) layout.push_back({binding.stageFlags, binding.descriptorType, binding.descriptorCount, plan.updateAfterBind});
    }
    if (std::ranges::any_of(shaders, [](const CompiledShader& shader) { return shader.program->functionLdsBuffer; })) layout.push_back({VK_SHADER_STAGE_FRAGMENT_BIT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1u, false});
    if (std::ranges::any_of(shaders, [](const CompiledShader& shader) { return shader.program->meshWindowBuffer; })) layout.push_back({VK_SHADER_STAGE_MESH_BIT_EXT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1u, false});
    if (const auto heapStages = BindlessHeapStages(shaders); heapStages != 0u && context.bindlessTable != nullptr) {
        auto& heap = context.bindlessTable->Heap();
        layout.push_back({heapStages, VK_DESCRIPTOR_TYPE_SAMPLER, heap.Capacity(DescriptorHeap::Array::Samplers), true});
        layout.push_back({heapStages, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, heap.Capacity(DescriptorHeap::Array::SampledImages), true});
        layout.push_back({heapStages, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, heap.Capacity(DescriptorHeap::Array::StorageImages), true});
        layout.push_back({heapStages, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1u, true});
    }
    const bool updateAfterBindLimits = std::ranges::any_of(layout, [](const LayoutDescriptors& descriptors) { return descriptors.updateAfterBindPool; });
    const auto& limits = context.limits;
    const auto& indexed = context.descriptorIndexingLimits;
    struct Counts {
        std::uint64_t storageBuffers = 0;
        std::uint64_t resources = 0;
        std::uint64_t samplers = 0;
        std::uint64_t sampledImages = 0;
        std::uint64_t storageImages = 0;
        void add(const LayoutDescriptors& descriptors) {
            if (descriptors.type == VK_DESCRIPTOR_TYPE_SAMPLER) {
                samplers += descriptors.count;
                return;
            }
            resources += descriptors.count;
            if (descriptors.type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) storageBuffers += descriptors.count;
            if (descriptors.type == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE) sampledImages += descriptors.count;
            if (descriptors.type == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE) storageImages += descriptors.count;
        }
    };
    VkShaderStageFlags stages = 0;
    for (const auto& shader : shaders) stages |= VulkanStage(shader.stage);
    for (VkShaderStageFlags remaining = stages; remaining != 0u; remaining &= remaining - 1u) {
        const VkShaderStageFlags stage = remaining & (~remaining + 1u);
        Counts direct;
        direct.resources = stage == VK_SHADER_STAGE_FRAGMENT_BIT ? colorAttachments : 0u;
        Counts all = direct;
        for (const auto& descriptors : layout) {
            if ((descriptors.stages & stage) == 0u) continue;
            all.add(descriptors);
            if (!descriptors.updateAfterBindPool) direct.add(descriptors);
        }
        if (direct.storageBuffers > limits.maxPerStageDescriptorStorageBuffers || direct.resources > limits.maxPerStageResources || direct.samplers > limits.maxPerStageDescriptorSamplers || direct.sampledImages > limits.maxPerStageDescriptorSampledImages || direct.storageImages > limits.maxPerStageDescriptorStorageImages) return false;
        if (!updateAfterBindLimits) continue;
        if (all.storageBuffers > UpdateAfterBindPoolLimit(limits.maxPerStageDescriptorStorageBuffers, indexed.maxPerStageDescriptorUpdateAfterBindStorageBuffers) || all.resources > indexed.maxPerStageUpdateAfterBindResources) return false;
        if (all.samplers > UpdateAfterBindPoolLimit(limits.maxPerStageDescriptorSamplers, indexed.maxPerStageDescriptorUpdateAfterBindSamplers) || all.sampledImages > UpdateAfterBindPoolLimit(limits.maxPerStageDescriptorSampledImages, indexed.maxPerStageDescriptorUpdateAfterBindSampledImages) || all.storageImages > UpdateAfterBindPoolLimit(limits.maxPerStageDescriptorStorageImages, indexed.maxPerStageDescriptorUpdateAfterBindStorageImages)) return false;
    }
    Counts direct;
    Counts all;
    for (const auto& descriptors : layout) {
        all.add(descriptors);
        if (!descriptors.updateAfterBindPool) direct.add(descriptors);
    }
    if (direct.storageBuffers > limits.maxDescriptorSetStorageBuffers || direct.samplers > limits.maxDescriptorSetSamplers || direct.sampledImages > limits.maxDescriptorSetSampledImages || direct.storageImages > limits.maxDescriptorSetStorageImages) return false;
    if (!updateAfterBindLimits) return true;
    return all.storageBuffers <= UpdateAfterBindPoolLimit(limits.maxDescriptorSetStorageBuffers, indexed.maxDescriptorSetUpdateAfterBindStorageBuffers) && all.samplers <= UpdateAfterBindPoolLimit(limits.maxDescriptorSetSamplers, indexed.maxDescriptorSetUpdateAfterBindSamplers) && all.sampledImages <= UpdateAfterBindPoolLimit(limits.maxDescriptorSetSampledImages, indexed.maxDescriptorSetUpdateAfterBindSampledImages) && all.storageImages <= UpdateAfterBindPoolLimit(limits.maxDescriptorSetStorageImages, indexed.maxDescriptorSetUpdateAfterBindStorageImages);
}

std::array<std::vector<CompiledShader>, 2> TessellationGeometryPasses(std::span<const CompiledShader> shaders) {
    std::array<std::vector<CompiledShader>, 2> passes;
    for (const auto& shader : shaders) passes[shader.stage == ShaderRecompiler::ShaderStage::Mesh || shader.stage == ShaderRecompiler::ShaderStage::Fragment ? 1 : 0].push_back(shader);
    return passes;
}

bool DrawDescriptorsFit(const Context& context, const State& state, std::span<const CompiledShader> shaders) {
    const auto colorAttachments = static_cast<std::uint32_t>(state.colors.size());
    if (!state.stages.tessellationGeometry) return DrawDescriptorsFit(context, shaders, colorAttachments);
    const auto passes = TessellationGeometryPasses(shaders);
    return std::ranges::all_of(passes, [&](const std::vector<CompiledShader>& pass) { return DrawDescriptorsFit(context, pass, colorAttachments); });
}

DescribedSetLayouts DescribeSetLayouts(const Context& context, std::span<const CompiledShader> shaders) {
    Require(context.descriptorCache != nullptr, "described set layouts need the descriptor cache");
    DescribedSetLayouts result;
    auto plan = PlanSetLayouts(context, shaders, 0u);
    if (plan.storageBuffers > plan.maxPipelineStorageBuffers) {
        throw std::runtime_error(DescriptorLimitError("typed heaps exceed descriptor set storage buffer capacity", plan.storageBuffers, plan.maxPipelineStorageBuffers));
    }
    {
        std::vector<VkDescriptorSetLayoutBinding*> all;
        for (auto& set : plan.descriptions) {
            for (auto& binding : set) all.push_back(&binding);
        }
        makeBuffersDynamic(context, plan.updateAfterBind, all, [](VkDescriptorSetLayoutBinding* binding) -> VkDescriptorSetLayoutBinding& { return *binding; });
    }
    for (std::size_t set = 0; set < plan.descriptions.size(); ++set) {
        auto& key = set == 0 ? result.mainKey : result.fragmentKey;
        for (const auto& binding : plan.descriptions[set]) key.insert(key.end(), {binding.binding, static_cast<std::uint32_t>(binding.descriptorType), binding.descriptorCount, binding.stageFlags});
        if (plan.updateAfterBind && (set == 0 || plan.split)) key.push_back(VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT);
    }
    result.layouts.split = plan.split;
    result.layouts.main = context.descriptorCache->Layout(result.mainKey, plan.descriptions[0], plan.updateAfterBind, plan.bindingFlags[0]);
    if (plan.split) result.layouts.fragment = context.descriptorCache->Layout(result.fragmentKey, plan.descriptions[1], plan.updateAfterBind, plan.bindingFlags[1]);
    result.mainFlags = plan.bindingFlags[0];
    return result;
}

ShaderRecompiler::PipelineIdentity DescribedPipelineIdentity(const ShaderRecompiler::RecompileResult& shader) {
    const auto hash = shader.spirv.ContentHash();
    if (hash == ShaderRecompiler::SpirvContentHash{}) return {};
    ShaderRecompiler::PipelineIdentity identity{hash.low, hash.high};
    const auto mix = [&](std::uint64_t value) {
        identity.low = (identity.low ^ value) * 0x9e3779b97f4a7c15ull;
        identity.low ^= identity.low >> 29u;
        identity.high = (identity.high ^ (value + 0x7f4a7c159e3779b9ull)) * 0xc2b2ae3d27d4eb4full;
        identity.high ^= identity.high >> 31u;
    };
    mix(shader.specialization.size());
    for (const auto& constant : shader.specialization) mix(constant.id | (static_cast<std::uint64_t>(constant.value) << 32u));
    mix(shader.hostSubgroupSize | (shader.fullSubgroups ? 0x10000u : 0u) | (static_cast<std::uint64_t>(shader.workgroupMemoryDwords) << 32u));
    mix(shader.bindings.size());
    for (const auto& binding : shader.bindings) {
        const bool fixedCapacity = binding.role == ShaderRecompiler::DescriptorRole::ImageTable || binding.role == ShaderRecompiler::DescriptorRole::ImageStorageTable || binding.role == ShaderRecompiler::DescriptorRole::SamplerTable;
        const std::uint64_t count = fixedCapacity ? 0u : binding.count;
        mix(binding.descriptorSet | (static_cast<std::uint64_t>(binding.binding) << 16u) | (static_cast<std::uint64_t>(binding.kind) << 40u) | (count << 48u));
    }
    if (identity.Empty()) identity.low = 1;
    return identity;
}

void ShaderResources::buildComplete() {
    const HostStall::Scope stall;
    PerformanceTimer frameTiming("Resources.Complete");
    BuildLookups lookups;
    Require(!completed, "cannot update a published descriptor heap");
    Require(registeredImageViewsCurrent(registeredImageViews), "AGC graphics: registered image range changed after resource preparation");
    const auto stageStart = BuildProfiled() ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    phaseStart = stageStart;
    try {
        // The lookups run in plan order: Revalidate walks the bindings the same way, and consecutive
        // storage elements of one mip chain share the previous element's image.
        previousSampled = {};
        for (auto& source : samplerSources) {
            source.singleLevelImage = source.mipmappedImage = false;
            source.pinnedLod.reset();
            source.opaqueBlackPairings.clear();
            source.borderMapping.reset();
        }
        for (const auto& deferred : deferredImages) resolveImageBinding(*deferred.binding, bindings[deferred.index], std::span<const std::shared_ptr<Sampler>>(samplers).subspan(deferred.firstSampler, deferred.samplerCount));
        previousSampled = {};
        deferredImages.clear();
        applySamplerVariants();
        // The records served their purpose: each holds the cache entry's objects as of stage A,
        // which would otherwise keep a replaced texture or an evicted storage image (and its device
        // memory) alive, outside the caches' budgets, for as long as this object is cached.
        imageRecords.clear();
        imageRecords.shrink_to_fit();
        nextImageRecord = 0;
        Require(textures.size() == plannedSampledImages && storageTextures.size() == plannedStorageImages, "image lookups disagree with the descriptor plan");
        resolveImageTables();
        Require(registeredImageViewsCurrent(registeredImageViews), "AGC graphics: registered image range changed during resource materialization");
        timing.bindingsMs += phase(BuildPhase::Images);
        requireGuestBuffers();
        guestMemory.UploadFinish(usesBda, htileClear);
        timing.uploadMs += phase(BuildPhase::Upload);
        if (usesBda) bda = std::make_unique<BdaResources>(context, guestMemory, faultReportOnly);
        else if (usesFaultBuffer) bda = std::make_unique<BdaResources>(context, faultReportOnly);
        if (bda) bda->SetSrtGuards(std::move(srtGuardFaults));
        finishImageTables();
        phase(BuildPhase::Bda);
        if (_set != VK_NULL_HANDLE || fragment.set != VK_NULL_HANDLE) {
            // One update call for the whole set: the info arrays are sized up front so every write's
            // pointer into them stays valid until the call.
            std::size_t bufferCount = 0;
            std::size_t imageCount = 0;
            for (const auto& binding : bindings) {
                bufferCount += binding.allocations.size();
                if (!bufferDescriptor(binding.layout.descriptorType)) imageCount += binding.flags != 0 ? binding.imageAllocations.size() : binding.layout.descriptorCount;
            }
            auto& buffers = descriptorBuffers;
            auto& images = descriptorImages;
            buffers.reserve(bufferCount);
            images.reserve(imageCount);
            auto& writes = descriptorWrites;
            writes.reserve(bindings.size());
            std::vector<std::pair<std::size_t, std::size_t>> keptWrites;
            const auto absentImage = [this](std::uint32_t binding) {
                constexpr auto bindingCount = static_cast<std::uint32_t>(ShaderRecompiler::RuntimeAbi::Binding::Count);
                const auto view = context.nullDescriptors ? VK_NULL_HANDLE : context.placeholderImages->View(binding % bindingCount);
                return VkDescriptorImageInfo{VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL};
            };
            for (const auto& binding : bindings) {
                if (binding.flags != 0) {
                    const auto set = setOf(binding);
                    const bool sampled = binding.layout.descriptorType == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
                    const auto& allocation = set == 0 ? cacheAllocation : fragment.cacheAllocation;
                    const bool recorded = sampled && set < tableWrites.size() && allocation.layout != VK_NULL_HANDLE;
                    std::vector<std::pair<std::uint32_t, std::uint32_t>> runs;
                    const auto firstWrite = writes.size();
                    const auto firstImage = images.size();
                    for (std::size_t first = 0; first < binding.imageAllocations.size();) {
                        if (binding.imageAllocations[first] == std::numeric_limits<std::size_t>::max()) {
                            ++first;
                            continue;
                        }
                        auto last = first;
                        while (last < binding.imageAllocations.size() && binding.imageAllocations[last] != std::numeric_limits<std::size_t>::max()) ++last;
                        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                        write.dstSet = set == 0 ? _set : fragment.set;
                        write.dstBinding = binding.layout.binding;
                        write.dstArrayElement = static_cast<std::uint32_t>(first);
                        write.descriptorCount = static_cast<std::uint32_t>(last - first);
                        write.descriptorType = binding.layout.descriptorType;
                        write.pImageInfo = images.data() + images.size();
                        for (auto element = first; element < last; ++element) {
                            const auto index = binding.imageAllocations[element];
                            if (binding.layout.descriptorType == VK_DESCRIPTOR_TYPE_SAMPLER) images.push_back({samplers[index]->Handle(), VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED});
                            else if (binding.layout.descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE) images.push_back({VK_NULL_HANDLE, storageAtomic64[index] ? storageTextures[index]->Atomic64View(storageMips[index], storageFirstLayer[index], storageLayered[index]) : storageAtomic[index] ? storageTextures[index]->AtomicView(storageMips[index], storageFirstLayer[index], storageLayered[index]) : storageTextures[index]->StorageView(storageMips[index], storageFirstLayer[index], ShaderRecompiler::RuntimeAbi::UintStorageImageBinding(binding.layout.binding) || storageUint[index], storageLayered[index]), VK_IMAGE_LAYOUT_GENERAL});
                            else images.push_back({VK_NULL_HANDLE, textureGamma[index] ? textures[index]->SampledGammaView(textureFirstLayer[index], false, textureGamma[index] == 1u) : textureFirstLayer[index] ? textures[index]->FirstLayerView() : arrayViewTextures.contains(index) ? textures[index]->ArrayView() : textures[index]->View(), textures[index]->Layout()});
                        }
                        if (recorded) runs.emplace_back(write.dstArrayElement, write.descriptorCount);
                        writes.push_back(write);
                        first = last;
                    }
                    if (!recorded) continue;
                    const auto& held = allocation.table;
                    auto& counters = TextureCounts();
                    const bool heldAlive = held != nullptr && held->textures != nullptr && std::none_of(held->textures->begin(), held->textures->end(), [](const std::weak_ptr<Texture>& texture) { return texture.expired(); });
                    if (heldAlive && held->binding == binding.layout.binding && held->runs == runs && std::equal(held->images.begin(), held->images.end(), images.begin() + static_cast<std::ptrdiff_t>(firstImage), images.end(), [](const VkDescriptorImageInfo& a, const VkDescriptorImageInfo& b) { return a.sampler == b.sampler && a.imageView == b.imageView && a.imageLayout == b.imageLayout; })) {
                        keptWrites.emplace_back(firstWrite, writes.size());
                        counters.tableWritesKept.fetch_add(1, std::memory_order_relaxed);
                    } else {
                        counters.tableWritesMade.fetch_add(1, std::memory_order_relaxed);
                    }
                    tableWrites[set] = {true, false, binding.layout.binding, firstImage, images.size() - firstImage, std::move(runs)};
                    continue;
                }
                VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                write.dstSet = setOf(binding) == 0 ? _set : fragment.set;
                write.dstBinding = binding.layout.binding;
                write.descriptorCount = binding.layout.descriptorCount;
                write.descriptorType = binding.layout.descriptorType;
                switch (binding.layout.descriptorType) {
                    case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
                    case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC:
                        write.pBufferInfo = buffers.data() + buffers.size();
                        for (std::size_t element = 0; element < binding.allocations.size(); ++element) {
                            const auto index = binding.allocations[element];
                            if (allocations[index].role == ShaderRecompiler::DescriptorRole::FaultBuffer) faultDescriptors.push_back({writes.size(), buffers.size(), static_cast<std::uint32_t>(element)});
                            if (allocations[index].role == ShaderRecompiler::DescriptorRole::BdaPagetable) tableDescriptors.push_back(buffers.size());
                            buffers.push_back(descriptor(allocations[index]));
                        }
                        break;
                    case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
                        write.pImageInfo = images.data() + images.size();
                        for (const auto index : binding.imageAllocations) {
                            if (index == std::numeric_limits<std::size_t>::max()) images.push_back(absentImage(binding.layout.binding));
                            else images.push_back({VK_NULL_HANDLE, textureGamma[index] ? textures[index]->SampledGammaView(textureFirstLayer[index], textureBaseLevel[index], textureGamma[index] == 1u) : textureBaseLevel[index] ? textures[index]->BaseLevelView() : textureFirstLayer[index] ? textures[index]->FirstLayerView() : textures[index]->View(), textures[index]->Layout()});
                        }
                        Require(binding.imageAllocations.size() == binding.layout.descriptorCount, "descriptor allocations disagree with compact binding");
                        break;
                    case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:
                        write.pImageInfo = images.data() + images.size();
                        for (const auto index : binding.imageAllocations) {
                            if (index == std::numeric_limits<std::size_t>::max()) images.push_back(absentImage(binding.layout.binding));
                            else if (storageTextures[index] == nullptr) images.push_back({VK_NULL_HANDLE, multisampleStorageViews[index], VK_IMAGE_LAYOUT_GENERAL});
                            else images.push_back({VK_NULL_HANDLE, storageAtomic64[index] ? storageTextures[index]->Atomic64View(storageMips[index], storageFirstLayer[index], storageLayered[index]) : storageAtomic[index] ? storageTextures[index]->AtomicView(storageMips[index], storageFirstLayer[index], storageLayered[index]) : storageTextures[index]->StorageView(storageMips[index], storageFirstLayer[index], ShaderRecompiler::RuntimeAbi::UintStorageImageBinding(binding.layout.binding) || storageUint[index], storageLayered[index]), VK_IMAGE_LAYOUT_GENERAL});
                        }
                        Require(binding.imageAllocations.size() == binding.layout.descriptorCount, "descriptor allocations disagree with compact binding");
                        break;
                    case VK_DESCRIPTOR_TYPE_SAMPLER:
                        write.pImageInfo = images.data() + images.size();
                        for (const auto index : binding.imageAllocations) images.push_back({samplers[index]->Handle(), VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED});
                        Require(binding.imageAllocations.size() == binding.layout.descriptorCount, "descriptor allocations disagree with compact binding");
                        break;
                    default: throw std::runtime_error("AGC graphics: ShaderResources encountered an unknown descriptor type while writing the descriptor set");
                }
                writes.push_back(write);
            }
            if (keptWrites.empty()) {
                context.Resolved(&DeviceFunctions::updateDescriptorSets, "vkUpdateDescriptorSets")(context.device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
            } else {
                std::vector<VkWriteDescriptorSet> made;
                made.reserve(writes.size());
                std::size_t next = 0;
                for (std::size_t index = 0; index < writes.size(); ++index) {
                    if (next < keptWrites.size() && index == keptWrites[next].first) {
                        index = keptWrites[next++].second - 1u;
                        continue;
                    }
                    made.push_back(writes[index]);
                }
                if (!made.empty()) context.Resolved(&DeviceFunctions::updateDescriptorSets, "vkUpdateDescriptorSets")(context.device, static_cast<std::uint32_t>(made.size()), made.data(), 0, nullptr);
            }
            for (auto& table : tableWrites) table.written = table.recorded;
        }
        for (const auto& allocation : allocations) {
            if (allocation.adjustment == 0) continue;
            if (allocation.pushByte >= 0) {
                pushPatches.emplace_back(static_cast<std::uint32_t>(allocation.pushByte), allocation.adjustment);
                continue;
            }
            Require(allocation.dataAllocation >= 0, "a guest buffer off the storage buffer offset alignment in a shader without shader data is not implemented");
            auto& data = allocations[static_cast<std::size_t>(allocation.dataAllocation)];
            Require(data.buffer != nullptr && allocation.dataByte < data.size, "guest buffer offset lies outside the shader's data buffer");
            data.buffer->Bytes()[allocation.dataByte] = static_cast<std::byte>(allocation.adjustment);
            dataPatches.push_back({static_cast<std::size_t>(allocation.dataAllocation), allocation.dataByte, allocation.adjustment});
        }
        timing.descriptorsMs += phase(BuildPhase::Descriptors);
        noteReusable();
        completed = true;
        if (BuildProfiled()) {
            timing.completeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - stageStart).count();
            addBuildPhase(BuildPhase::StageB, timing.completeMs);
            reportDescriptorCaches();
        }
    } catch (...) {
        release();
        throw;
    }
}

// Whether this build can serve later dispatches of the same content (see ContentKey): nothing to do
// once the GPU completed (no BDA, no copied written buffers, no lease) and every guest buffer bound
// in place through a host import (or staged in device memory from one, see
// GuestBufferMemory::DirectRegions) whose identity is recorded for Revalidate.
namespace {

// APS5_NO_TEMPLATE_DATA_REFRESH=1: compute keys keep the ShaderData/FlattenedSrt words and no
// template refreshes its data buffers (see ShaderResources::ContentKey).
bool TemplateDataRefresh() {
    static const bool enabled = std::getenv("APS5_NO_TEMPLATE_DATA_REFRESH") == nullptr;
    return enabled;
}

bool DataRole(ShaderRecompiler::DescriptorRole role) {
    return role == ShaderRecompiler::DescriptorRole::ShaderData || role == ShaderRecompiler::DescriptorRole::FlattenedSrt;
}

// The largest data buffer vkCmdUpdateBuffer refreshes; a template with a bigger one is not reused.
constexpr std::size_t MaxRefreshBytes = 65536;

// FNV-1a over one data buffer's words, its count first (DataWordsHash).
constexpr std::uint64_t FnvOffset = 14695981039346656037ull;
constexpr std::uint64_t FnvPrime = 1099511628211ull;
void mixDataWords(std::uint64_t& hash, std::span<const std::uint32_t> words) {
    hash = (hash ^ static_cast<std::uint64_t>(words.size())) * FnvPrime;
    for (const auto word : words) hash = (hash ^ word) * FnvPrime;
}

// ResourceCache::Find and Touch calls (the [rescache] line).
std::atomic<std::uint64_t> resourceCacheFinds{0};
std::atomic<std::uint64_t> resourceCacheTouches{0};
std::atomic<std::uint64_t> depthGuardRefusals{0};
thread_local bool indexProof = false;

}

namespace {

bool LoopGuardEnabled() {
    static const bool enabled = std::getenv("APS5_LOOP_GUARD") != nullptr;
    return enabled;
}

}

std::optional<BorderColor> ShaderResources::readBorderColor(std::span<const std::uint32_t> words) {
    const auto index = BorderColorTableIndex(words);
    if (!index.has_value()) return std::nullopt;
    Require(context.borderColorTable.has_value(), "a sampler reads border color table entry " + std::to_string(*index) + ", but the table base register was never written");
    BorderColor color{};
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::Capture);
    GuestMemory::Read(BorderColorTableEntry(*context.borderColorTable, *index), std::as_writable_bytes(std::span(color)), 4);
    readsBorderColorTable = true;
    return color;
}

void ShaderResources::noteReusable() {
    const bool spaceReusable = !htileClear.has_value() && drawBuild && usesBda && bdaReadOnly && !SpaceReuseDisabled() && guestMemory.SpaceOnly() && !guestMemory.HasCopiedWrites() && multisampleSources.empty() && !(bda != nullptr && LoopGuardEnabled());
    // Taken whether or not the object turns out reusable: the lookups' records are this build's.
    captureValidation(spaceReusable);
    reusable = false;
    perUseTextures = false;
    importsReconcilable = false;
    spaceReuse = false;
    directRegions.clear();
    if (readsBorderColorTable || unresolvedLiveTableEntry) return;
    if (!spaceReusable && (htileClear.has_value() || guestMemory.HasCopiedWrites() || HoldsLease() || usesBda || !multisampleSources.empty() || (bda != nullptr && LoopGuardEnabled()))) return;
    static const bool noPerUseTemplates = std::getenv("APS5_NO_PER_USE_TEXTURE_TEMPLATES") != nullptr;
    const bool perUse = std::any_of(textures.begin(), textures.end(), [](const std::shared_ptr<Texture>& texture) { return texture != nullptr && texture->RefreshedPerUse(); });
    if (perUse && (noPerUseTemplates || spaceReusable || !recordsEveryTexture())) return;
    perUseTextures = perUse;
    if (TemplateDataRefresh() && std::any_of(allocations.begin(), allocations.end(), [](const Allocation& allocation) { return allocation.buffer != nullptr && !allocation.guest && allocation.role != ShaderRecompiler::DescriptorRole::ImageTableMap && allocation.size > MaxRefreshBytes; })) return;
    if (spaceReusable) {
        spaceReuse = true;
        reusable = true;
        return;
    }
    const auto regions = guestMemory.DirectRegions();
    if (!regions.has_value()) return;
    bool mirrored = false;
    for (const auto& [begin, end] : *regions) {
        // No reconcile here: the upload just took these imports, and the set is about to be recorded
        // against them.
        auto serial = HostImportSerial(context, begin, static_cast<std::size_t>(end - begin), false);
        // Read-only image mirrors (exe ranges) are as stable as imports; their serials have the top
        // bit set, so the two spaces never collide.
        const bool imported = serial != 0;
        if (serial == 0) serial = ImageMirrorSerial(context, begin, static_cast<std::size_t>(end - begin));
        if (serial == 0) return;
        directRegions.push_back({begin, end, serial});
        mirrored = mirrored || !imported;
    }
    bool bounded = false;
    for (const auto& cut : guestMemory.CutRegions()) {
        for (auto& region : directRegions) {
            if (region.begin != cut.begin) continue;
            region.regionEnd = cut.end;
            region.committedEnd = cut.committedEnd;
            bounded = true;
        }
    }
    importsReconcilable = !mirrored && !bounded;
    reusable = true;
}

std::uint64_t ShaderResources::DepthGuardRefusals() {
    return depthGuardRefusals.load(std::memory_order_relaxed);
}

std::uint64_t ShaderResources::TextureReleases() {
    return textureReleases.load(std::memory_order_acquire);
}

bool ShaderResources::NeverReusable(std::span<const CompiledShader> shaders) {
    const bool loopGuard = LoopGuardEnabled();
    return std::any_of(shaders.begin(), shaders.end(), [loopGuard](const CompiledShader& shader) {
        return shader.program != nullptr && std::any_of(shader.program->bindings.begin(), shader.program->bindings.end(), [&](const ShaderRecompiler::DescriptorBinding& binding) { return (binding.role == ShaderRecompiler::DescriptorRole::BdaPagetable && (SpaceReuseDisabled() || ShaderStoresThroughAddresses(shader.program->spirv))) || (loopGuard && binding.role == ShaderRecompiler::DescriptorRole::FaultBuffer); });
    });
}

bool ShaderResources::SpaceReuseDisabled() {
    static const bool disabled = std::getenv("APS5_NO_ADDRESS_DRAW_REUSE") != nullptr;
    return disabled;
}

// APS5_PROFILE_DRAW: the per-device descriptor caches' counters, every 10 s.
void ShaderResources::reportDescriptorCaches() const {
    static AgcDriver::Mutex reportMutex;
    static auto lastReport = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard lock(reportMutex);
    if (now - lastReport < std::chrono::seconds(10)) return;
    lastReport = now;
    const auto descriptors = context.descriptorCache != nullptr ? context.descriptorCache->Counters() : DescriptorCache::Stats{};
    const auto samplerHits = context.samplerCache != nullptr ? context.samplerCache->Hits() : 0;
    const auto samplerMisses = context.samplerCache != nullptr ? context.samplerCache->Misses() : 0;
    AgcDriver::ProfilePrint_nid_no_patch("[descriptors] layouts %llu hits / %llu created, sets %llu from %llu pools and %llu dedicated pools, samplers %llu hits / %llu created\n", static_cast<unsigned long long>(descriptors.layoutHits), static_cast<unsigned long long>(descriptors.layoutMisses), static_cast<unsigned long long>(descriptors.sets), static_cast<unsigned long long>(descriptors.pools), static_cast<unsigned long long>(descriptors.dedicatedPools), static_cast<unsigned long long>(samplerHits), static_cast<unsigned long long>(samplerMisses));
}

constexpr std::size_t CompactTableKeyWords = 8192;

struct TableKeyHash {
    static constexpr std::uint64_t P1 = 0x9e3779b185ebca87ull;
    static constexpr std::uint64_t P2 = 0xc2b2ae3d27d4eb4full;
    std::uint64_t lanes[4] = {P1 + P2, P2, 0, 0 - P1};
    std::uint64_t total = 0;
    static std::uint64_t round(std::uint64_t lane, std::uint64_t value) {
        lane += value * P2;
        lane = (lane << 31u) | (lane >> 33u);
        return lane * P1;
    }
    void bytes(const void* data, std::size_t size) {
        const auto* at = static_cast<const unsigned char*>(data);
        std::size_t i = 0;
        for (; i + 32 <= size; i += 32) {
            std::uint64_t v[4];
            std::memcpy(v, at + i, sizeof(v));
            lanes[0] = round(lanes[0], v[0]);
            lanes[1] = round(lanes[1], v[1]);
            lanes[2] = round(lanes[2], v[2]);
            lanes[3] = round(lanes[3], v[3]);
        }
        for (; i < size; ++i) lanes[i % 4] = round(lanes[i % 4], at[i] | (static_cast<std::uint64_t>(i) << 8u));
        total += size;
        add(size);
    }
    void add(std::uint64_t value) {
        const auto lane = total++ % 4;
        lanes[lane] = round(lanes[lane], value);
    }
    void bits(const ShaderRecompiler::ElementFlags& set) {
        add(set.size());
        set.ForEachSet([&](std::size_t index) { add(index); });
        add(~0ull);
    }
    std::uint64_t a() const { return round(lanes[0], lanes[1]) ^ round(lanes[2], lanes[3]); }
    std::uint64_t b() const { return round(lanes[3] ^ total, lanes[0]) + round(lanes[1], lanes[2] ^ P1); }
};

template<typename TVisitor>
void VisitContentKey(const CompiledShader& shader, bool dataWords, bool movableBuffers, const TVisitor& visit) {
    Require(shader.program != nullptr, "missing compiled shader");
    const auto& program = *shader.program;
    visit(dataWords ? 1u : 0u);
    visit(static_cast<std::uint32_t>(shader.stage));
    visit(static_cast<std::uint32_t>(program.PipelineVariantId()));
    visit(static_cast<std::uint32_t>(program.PipelineVariantId() >> 32u));
    visit(static_cast<std::uint32_t>(program.bindings.size()));
    const auto packBits = [&](const ShaderRecompiler::ElementFlags& bits) {
        visit(static_cast<std::uint32_t>(bits.size()));
        std::uint32_t word = 0;
        for (std::size_t i = 0; i < bits.size(); ++i) {
            if (bits[i]) word |= 1u << (i % 32u);
            if (i % 32u == 31u || i + 1 == bits.size()) {
                visit(word);
                word = 0;
            }
        }
    };
    for (const auto& binding : program.bindings) {
        for (const auto word : {static_cast<std::uint32_t>(binding.kind), static_cast<std::uint32_t>(binding.role), binding.descriptorSet, binding.binding, binding.count, binding.readOnly ? 1u : 0u, binding.imageShape.has_value() ? static_cast<std::uint32_t>(*binding.imageShape) + 1u : 0u, static_cast<std::uint32_t>(binding.guestDescriptor.size())}) visit(word);
        if (binding.role == ShaderRecompiler::DescriptorRole::ImageTable && binding.guestDescriptor.size() > CompactTableKeyWords) {
            TableKeyHash hash;
            hash.bytes(binding.guestDescriptor.data(), binding.guestDescriptor.size() * sizeof(std::uint32_t));
            hash.bytes(binding.imageSamplers.data(), binding.imageSamplers.size() * sizeof(binding.imageSamplers[0]));
            hash.bytes(binding.imageShapes.data(), binding.imageShapes.size() * sizeof(binding.imageShapes[0]));
            for (const auto* set : {&binding.imageWritten, &binding.imageUintStorage, &binding.samplerDepthCompare, &binding.imageDepthCompare, &binding.imageAtomic, &binding.samplerUnnormalized, &binding.samplerScaledUnnormalized, &binding.samplerIntegerBorder, &binding.samplerCoordinatesIgnored, &binding.samplerAnisotropyScaled, &binding.imageUnnormalized, &binding.imageUnnormalizedBaseLevel, &binding.imageUnnormalizedScaled, &binding.bufferWritten}) hash.bits(*set);
            const auto first = hash.a();
            const auto second = hash.b();
            for (const auto word : {0xc0de7ab1u, static_cast<std::uint32_t>(first), static_cast<std::uint32_t>(first >> 32u), static_cast<std::uint32_t>(second), static_cast<std::uint32_t>(second >> 32u)}) visit(word);
            continue;
        }
        if (movableBuffers && binding.role == ShaderRecompiler::DescriptorRole::GuestBuffers && binding.guestDescriptor.size() == static_cast<std::size_t>(binding.count) * 4u) {
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                const auto* words = binding.guestDescriptor.data() + static_cast<std::size_t>(element) * 4u;
                const bool written = element >= binding.bufferWritten.size() || binding.bufferWritten[element];
                const bool empty = words[2] == 0 || (words[0] == 0 && (words[1] & 0xffffu) == 0);
                if (empty) { for (const auto word : {0xffffffffu, 0u, 0u, 0u}) visit(word); }
                else if (written) { for (std::uint32_t index = 0; index < 4u; ++index) visit(words[index]); }
                else { for (const auto word : {0u, words[1] & 0xffff0000u, 0u, words[3]}) visit(word); }
            }
        } else if (binding.role == ShaderRecompiler::DescriptorRole::ImageTableMap && binding.guestDescriptor.size() > CompactTableKeyWords) {
            TableKeyHash hash;
            hash.bytes(binding.guestDescriptor.data(), binding.guestDescriptor.size() * sizeof(std::uint32_t));
            const auto first = hash.a();
            const auto second = hash.b();
            for (const auto word : {0xc0de7ab2u, static_cast<std::uint32_t>(first), static_cast<std::uint32_t>(first >> 32u), static_cast<std::uint32_t>(second), static_cast<std::uint32_t>(second >> 32u)}) visit(word);
        } else if ((dataWords && !movableBuffers) || !DataRole(binding.role)) {
            for (const auto word : binding.guestDescriptor) visit(word);
        }
        packBits(binding.imageWritten);
        packBits(binding.imageUintStorage);
        packBits(binding.samplerDepthCompare);
        packBits(binding.imageDepthCompare);
        packBits(binding.imageAtomic);
        packBits(binding.samplerUnnormalized);
        packBits(binding.samplerScaledUnnormalized);
        packBits(binding.samplerIntegerBorder);
        packBits(binding.samplerCoordinatesIgnored);
        packBits(binding.samplerAnisotropyScaled);
        packBits(binding.imageUnnormalized);
        packBits(binding.imageUnnormalizedBaseLevel);
        packBits(binding.imageUnnormalizedScaled);
        // Read-only elements are bound without a write set: an object built for one written set
        // must not serve a build with another (the variant implies it, this makes it explicit).
        packBits(binding.bufferWritten);
        visit(static_cast<std::uint32_t>(binding.imageSamplers.size()));
        for (const auto sampler : binding.imageSamplers) {
            visit(static_cast<std::uint32_t>(sampler));
            visit(static_cast<std::uint32_t>(sampler >> 32u));
        }
        visit(static_cast<std::uint32_t>(binding.imageShapes.size()));
        for (const auto shape : binding.imageShapes) visit(static_cast<std::uint32_t>(shape));
        visit(static_cast<std::uint32_t>(binding.bufferReadExtent.size()));
        for (const auto extent : binding.bufferReadExtent) visit(extent);
    }
}

std::vector<std::uint32_t> ShaderResources::ContentKey(const CompiledShader& shader, bool dataWords, bool movableBuffers) {
    std::vector<std::uint32_t> key;
    AppendContentKey(shader, dataWords, movableBuffers, key);
    return key;
}

void ShaderResources::AppendContentKey(const CompiledShader& shader, bool dataWords, bool movableBuffers, std::vector<std::uint32_t>& key) {
    Require(shader.program != nullptr, "missing compiled shader");
    std::size_t words = key.size() + 5;
    const auto addWords = [&](std::size_t count) {
        if (count > key.max_size() - words) throw std::length_error("resource content key exceeds vector limits");
        words += count;
    };
    for (const auto& binding : shader.program->bindings) {
        if (binding.role == ShaderRecompiler::DescriptorRole::ImageTable && binding.guestDescriptor.size() > CompactTableKeyWords) {
            addWords(13);
            continue;
        }
        addWords(25);
        addWords(binding.imageSamplers.size() * 2u);
        addWords(binding.imageShapes.size());
        addWords(binding.bufferReadExtent.size());
        if (binding.role == ShaderRecompiler::DescriptorRole::ImageTableMap && binding.guestDescriptor.size() > CompactTableKeyWords) addWords(5);
        else if ((dataWords && !movableBuffers) || !DataRole(binding.role)) addWords(binding.guestDescriptor.size());
        for (const auto* bits : {&binding.imageWritten, &binding.imageUintStorage, &binding.samplerDepthCompare, &binding.imageDepthCompare, &binding.imageAtomic, &binding.samplerUnnormalized, &binding.samplerScaledUnnormalized, &binding.samplerIntegerBorder, &binding.samplerCoordinatesIgnored, &binding.samplerAnisotropyScaled, &binding.imageUnnormalized, &binding.imageUnnormalizedBaseLevel, &binding.imageUnnormalizedScaled, &binding.bufferWritten}) addWords(bits->size() / 32u + (bits->size() % 32u != 0 ? 1u : 0u));
    }
    key.reserve(words);
    VisitContentKey(shader, dataWords, movableBuffers, [&](std::uint32_t word) { key.push_back(word); });
}

namespace {

using Component = ContentKeyComponent;

bool LabelShaderKey(std::span<const std::uint32_t> key, std::size_t at, std::size_t end, bool movable, std::vector<std::uint8_t>& labels) {
    const auto label = [&](std::size_t first, std::size_t count, Component component) {
        if (first + count > end) return false;
        std::fill(labels.begin() + static_cast<std::ptrdiff_t>(first), labels.begin() + static_cast<std::ptrdiff_t>(first + count), static_cast<std::uint8_t>(component));
        return true;
    };
    if (!label(at, 5, Component::Layout)) return false;
    const bool dataWords = key[at] != 0;
    const auto bindings = key[at + 4];
    at += 5;
    for (std::uint32_t binding = 0; binding < bindings; ++binding) {
        if (!label(at, 8, Component::Layout)) return false;
        const auto role = static_cast<ShaderRecompiler::DescriptorRole>(key[at + 1]);
        const auto size = key[at + 7];
        at += 8;
        const auto words = DataRole(role) && !(dataWords && !movable) ? 0u : size;
        if (at + words > end) return false;
        for (std::uint32_t i = 0; i < words; ++i) {
            auto component = Component::Other;
            if (role == ShaderRecompiler::DescriptorRole::GuestBuffers) component = static_cast<Component>(static_cast<std::size_t>(Component::BufferWord0) + i % 4u);
            else if (role == ShaderRecompiler::DescriptorRole::GuestImages || role == ShaderRecompiler::DescriptorRole::ImageTable) component = Component::Image;
            else if (role == ShaderRecompiler::DescriptorRole::GuestSamplers || role == ShaderRecompiler::DescriptorRole::SamplerTable) component = Component::Sampler;
            else if (DataRole(role)) component = Component::ShaderData;
            labels[at + i] = static_cast<std::uint8_t>(component);
        }
        at += words;
        for (int flags = 0; flags < 14; ++flags) {
            if (at >= end) return false;
            const auto count = 1 + (static_cast<std::size_t>(key[at]) + 31) / 32;
            if (!label(at, count, Component::Other)) return false;
            at += count;
        }
        if (at >= end) return false;
        const auto samplers = static_cast<std::size_t>(key[at]);
        if (!label(at, 1 + samplers * 2u, Component::Sampler)) return false;
        at += 1 + samplers * 2u;
        if (at >= end) return false;
        const auto shapes = static_cast<std::size_t>(key[at]);
        if (!label(at, 1 + shapes, Component::Image)) return false;
        at += 1 + shapes;
        if (at >= end) return false;
        const auto extents = static_cast<std::size_t>(key[at]);
        if (!label(at, 1 + extents, Component::Other)) return false;
        at += 1 + extents;
    }
    return at == end;
}

bool LabelContentKey(std::span<const std::uint32_t> key, bool draw, bool movable, std::vector<std::uint8_t>& labels) {
    labels.assign(key.size(), static_cast<std::uint8_t>(Component::Layout));
    if (!draw) {
        if (LabelShaderKey(key, 0, key.size(), movable, labels)) return true;
        if (key.size() < 2) return false;
        labels.assign(key.size(), static_cast<std::uint8_t>(Component::Layout));
        if (!LabelShaderKey(key, 0, key.size() - 2, movable, labels)) return false;
        labels[key.size() - 2] = static_cast<std::uint8_t>(Component::Other);
        labels[key.size() - 1] = static_cast<std::uint8_t>(Component::Other);
        return true;
    }
    if (key.size() < 4) return false;
    std::fill(labels.begin() + 1, labels.begin() + 3, static_cast<std::uint8_t>(Component::Other));
    std::size_t at = 4;
    for (std::uint32_t stage = 0; stage < key[3]; ++stage) {
        if (at >= key.size()) return false;
        const auto size = static_cast<std::size_t>(key[at]);
        ++at;
        if (at + size > key.size() || !LabelShaderKey(key, at, at + size, movable, labels)) return false;
        at += size;
    }
    if (at >= key.size()) return false;
    for (auto tail = at + 1; tail < key.size(); ++tail) labels[tail] = static_cast<std::uint8_t>(Component::DrawTarget);
    return true;
}

}

bool ShaderResources::DiffContentKeys(std::span<const std::uint32_t> previous, std::span<const std::uint32_t> key, bool draw, ContentKeyDiff& diff) {
    diff = {};
    std::vector<std::uint8_t> labels;
    bool labelled = false;
    for (const bool movable : {draw, false}) {
        labelled = LabelContentKey(key, draw, movable, labels);
        if (labelled) break;
    }
    if (!labelled || previous.size() != key.size()) {
        diff[static_cast<std::size_t>(Component::Layout)] = true;
        return false;
    }
    for (std::size_t i = 0; i < key.size(); ++i) {
        if (previous[i] != key[i]) diff[labels[i]] = true;
    }
    return true;
}

bool MatchesContentKey(const CompiledShader& shader, std::span<const std::uint32_t> key) {
    std::size_t cursor = 0;
    bool equal = true;
    VisitContentKey(shader, false, true, [&](std::uint32_t word) {
        equal &= cursor < key.size() && key[cursor] == word;
        ++cursor;
    });
    return equal && cursor == key.size();
}

namespace {

// APS5_PROFILE_DRAW: Revalidate outcomes and time, printed as [rescache] every 10 s next to the
// device's hit/miss line: failed = the object could not be reused (whichever image path it took);
// of the reused ones, fast = every image proved current from stamps, full = the lookups were repeated.
// Why the fast path left an object to the full walk (the "fast-fail by reason" counts).
using FastFail = ShaderResources::FastFail;
constexpr std::array<const char*, static_cast<std::size_t>(FastFail::Count)> FastFailNames{"no record", "collect", "pending image", "evicted image", "memory changed", "keys", "cleared view", "storage keys", "depth surface", "replaced texture", "audit", "per-use texture"};
using OwnRefreshFallback = ShaderResources::OwnRefreshFallback;
constexpr std::array<const char*, static_cast<std::size_t>(OwnRefreshFallback::Count)> OwnRefreshFallbackNames{"disabled", "snapshot texture", "cleared view", "foreign view", "surface key", "not imported", "uncached", "re-run failed"};

struct RevalidateProfile {
    std::atomic<std::uint64_t> calls{0};
    std::atomic<std::uint64_t> nanoseconds{0};
    std::atomic<std::uint64_t> fast{0};
    std::atomic<std::uint64_t> full{0};
    std::atomic<std::uint64_t> failed{0};
    std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(FastFail::Count)> fastFails{};
    // Epoch gate: registry scans skipped because the pending serial was unchanged, and import
    // serial loops skipped because the table's identity was unchanged.
    std::atomic<std::uint64_t> serialSkips{0};
    std::atomic<std::uint64_t> perUsePartial{0};
    std::atomic<std::uint64_t> importSkips{0};
    // Elements with DCC keys the fast path accepted through the images' key proofs.
    std::atomic<std::uint64_t> keysProven{0};
    std::atomic<std::uint64_t> storageKeysProven{0};
    // The 'pending image' fast-fails by what overlapped: a surface with an own object (the query
    // excepts it, so the overlapping image is foreign to the surface) or a snapshot texture (no own
    // object); and the fails whose overlapping surfaces all have an own object (the T1 trim of
    // design_cpu_final applies: flush the foreign image, refresh the own object, no full walk).
    std::atomic<std::uint64_t> pendingForeign{0};
    std::atomic<std::uint64_t> pendingSnapshot{0};
    std::atomic<std::uint64_t> pendingT1Eligible{0};
    // The full walks by the reason of the fast proof that preceded them (fastFails also counts the
    // Pending failures the own-object refresh resolved), the Pending failures it resolved (with the
    // objects it refreshed: storage images, view sources) and those it left to the walk by reason;
    // view surfaces a foreign image overlapped that the proof accepted because FindPending names
    // their own source; surfaces a foreign image was still pending over after their own object's
    // refresh (its alias, a straddling image) that the re-run accepted; proofs the verify switch
    // checked against the full walk.
    std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(FastFail::Count)> fullByReason{};
    std::atomic<std::uint64_t> ownRefreshed{0};
    std::atomic<std::uint64_t> ownStorageRefreshes{0};
    std::atomic<std::uint64_t> ownViewRefreshes{0};
    std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(OwnRefreshFallback::Count)> ownFallbacks{};
    std::atomic<std::uint64_t> ownSourceViews{0};
    std::atomic<std::uint64_t> refreshedOverlaps{0};
    std::atomic<std::uint64_t> proofsVerified{0};
    std::atomic<std::uint64_t> indexNanoseconds{0};
    std::atomic<std::int64_t> lastReport{0};
    std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(FastFail::Count)> fullNanoseconds{};
    std::atomic<std::uint64_t> refusedSampled{0};
    std::atomic<std::uint64_t> refusedStorage{0};
    std::atomic<std::uint64_t> refusedUncommitted{0};
    std::atomic<std::uint64_t> refusedUnwatched{0};
    std::atomic<std::uint64_t> refusedOther{0};
    std::mutex refusedMutex;
    std::unordered_map<std::uint64_t, std::uint64_t> refusedSurfaces;
};

RevalidateProfile& Revalidations() {
    static RevalidateProfile profile;
    return profile;
}

void countFastFail(FastFail reason) {
    if (BuildProfiled() && !indexProof) Revalidations().fastFails[static_cast<std::size_t>(reason)].fetch_add(1, std::memory_order_relaxed);
}

void countPendingFail(std::span<const StorageTexture::PendingQuery> pending) {
    if (!BuildProfiled() || indexProof) return;
    auto& profile = Revalidations();
    bool eligible = true;
    for (const auto& query : pending) {
        if (!query.overlaps) continue;
        if (query.except != nullptr) {
            profile.pendingForeign.fetch_add(1, std::memory_order_relaxed);
        } else {
            profile.pendingSnapshot.fetch_add(1, std::memory_order_relaxed);
            eligible = false;
        }
    }
    if (eligible) profile.pendingT1Eligible.fetch_add(1, std::memory_order_relaxed);
}

void countKeysProven(bool storage) {
    if (BuildProfiled()) (storage ? Revalidations().storageKeysProven : Revalidations().keysProven).fetch_add(1, std::memory_order_relaxed);
}

void countFullWalk(FastFail reason) {
    if (BuildProfiled() && reason != FastFail::Count) Revalidations().fullByReason[static_cast<std::size_t>(reason)].fetch_add(1, std::memory_order_relaxed);
}

void countFullWalkTime(FastFail reason, std::chrono::steady_clock::time_point start) {
    if (!BuildProfiled() || reason == FastFail::Count) return;
    const auto nanoseconds = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
    Revalidations().fullNanoseconds[static_cast<std::size_t>(reason)].fetch_add(static_cast<std::uint64_t>(nanoseconds), std::memory_order_relaxed);
}

constexpr std::size_t RefusedSurfaceLimit = 65536;

void countCollectRefusal(bool storage, std::uint64_t address, std::size_t bytes) {
    if (!BuildProfiled() || indexProof) return;
    auto& profile = Revalidations();
    (storage ? profile.refusedStorage : profile.refusedSampled).fetch_add(1, std::memory_order_relaxed);
    const bool accessible = GuestMemory::Accessible(reinterpret_cast<const void*>(address), bytes);
    const bool watched = accessible && GuestMemory::Watched(address, bytes);
    (!accessible ? profile.refusedUncommitted : !watched ? profile.refusedUnwatched : profile.refusedOther).fetch_add(1, std::memory_order_relaxed);
    std::lock_guard lock(profile.refusedMutex);
    if (profile.refusedSurfaces.size() < RefusedSurfaceLimit || profile.refusedSurfaces.contains(address)) profile.refusedSurfaces[address] = bytes;
}

void countOwnRefreshFallback(OwnRefreshFallback reason) {
    if (BuildProfiled()) Revalidations().ownFallbacks[static_cast<std::size_t>(reason)].fetch_add(1, std::memory_order_relaxed);
}

void countOwnRefresh(bool storage) {
    TextureCounts().ownRefreshes.fetch_add(1, std::memory_order_relaxed);
    if (BuildProfiled()) (storage ? Revalidations().ownStorageRefreshes : Revalidations().ownViewRefreshes).fetch_add(1, std::memory_order_relaxed);
}

// APS5_NO_OWN_IMAGE_REFRESH=1: a Pending failure of the fast proof takes the full walk, as before
// the own-object refresh (T1).
bool OwnImageRefreshEnabled() {
    static const bool disabled = std::getenv("APS5_NO_OWN_IMAGE_REFRESH") != nullptr;
    return !disabled;
}

bool PerUsePartialWalk() {
    static const bool enabled = std::getenv("APS5_NO_PER_USE_PARTIAL_WALK") == nullptr;
    return enabled;
}

// APS5_VERIFY_PROOFS=1: after every own-object refresh the full walk runs beside the proof and the
// process aborts when it would return another object or upload again (a different decision).
bool VerifyProofs() {
    static const bool enabled = std::getenv("APS5_VERIFY_PROOFS") != nullptr;
    return enabled;
}

// Whether a sampled surface's keys are the very keys of the image the view follows (the same
// metadata, extent, format and alpha placement: the same scan), so the image's proof serves it.
bool SameKeySurface(const StorageTexture* source, const GuestTextureResource& resource, std::uint64_t guestBytes) {
    if (source == nullptr) return false;
    const auto& own = source->Descriptor();
    return own.dccAddress == resource.dccAddress && source->GuestBytes() == guestBytes && own.format == resource.format && own.dccAlphaOnMsb == resource.dccAlphaOnMsb;
}

void countRevalidate(bool fast, bool ok, std::chrono::steady_clock::time_point start) {
    auto& profile = Revalidations();
    const auto now = std::chrono::steady_clock::now();
    profile.calls.fetch_add(1, std::memory_order_relaxed);
    profile.nanoseconds.fetch_add(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now - start).count()), std::memory_order_relaxed);
    (!ok ? profile.failed : fast ? profile.fast : profile.full).fetch_add(1, std::memory_order_relaxed);
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    auto last = profile.lastReport.load();
    if (nowMs - last < 10000 || !profile.lastReport.compare_exchange_strong(last, nowMs)) return;
    const auto byReason = [](auto& counts, const auto& names) {
        std::string reasons;
        for (std::size_t i = 0; i < names.size(); ++i) {
            const auto count = counts[i].exchange(0, std::memory_order_relaxed);
            if (count == 0) continue;
            reasons += " " + std::string(names[i]) + " " + std::to_string(count);
        }
        return reasons;
    };
    const auto reasons = byReason(profile.fastFails, FastFailNames);
    const auto fullReasons = byReason(profile.fullByReason, FastFailNames);
    const auto fallbacks = byReason(profile.ownFallbacks, OwnRefreshFallbackNames);
    std::string walkMs;
    for (std::size_t i = 0; i < FastFailNames.size(); ++i) {
        const auto nanoseconds = profile.fullNanoseconds[i].exchange(0, std::memory_order_relaxed);
        if (nanoseconds == 0) continue;
        char text[64];
        std::snprintf(text, sizeof(text), " %s %.1f", FastFailNames[i], static_cast<double>(nanoseconds) / 1e6);
        walkMs += text;
    }
    std::uint64_t refusedSurfaces = 0;
    std::uint64_t refusedBytes = 0;
    {
        std::lock_guard lock(profile.refusedMutex);
        refusedSurfaces = profile.refusedSurfaces.size();
        for (const auto& surface : profile.refusedSurfaces) refusedBytes += surface.second;
        profile.refusedSurfaces.clear();
    }
    AgcDriver::ProfilePrint_nid_no_patch("[rescache] revalidate (10 s): %llu calls %.1f ms: fast %llu, full %llu, failed %llu; fast-fail by reason:%s; full walks: T1 refreshed %llu (%llu storage images, %llu view sources, %llu views served by their own pending source, %llu overlaps left by the refresh accepted), full by reason:%s, T1 fallback by reason:%s, proofs verified %llu; fast-fail pending image: own 0 (the query excepts the own object), foreign %llu, snapshot %llu, T1 eligible %llu; keys proven: %llu sampled, %llu storage; epoch gate: %llu registry scans skipped, %llu import loops skipped; lookup log: %llu builds and full walks kept their records past the bound; full walk ms by reason:%s; collect refusals: sampled %llu, storage %llu (uncommitted pages %llu, unwatched %llu, other %llu) over %llu surfaces, %.1f MiB; per-use partial walks %llu\n", static_cast<unsigned long long>(profile.calls.exchange(0, std::memory_order_relaxed)), profile.nanoseconds.exchange(0, std::memory_order_relaxed) / 1e6, static_cast<unsigned long long>(profile.fast.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(profile.full.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(profile.failed.exchange(0, std::memory_order_relaxed)), reasons.c_str(), static_cast<unsigned long long>(profile.ownRefreshed.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(profile.ownStorageRefreshes.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(profile.ownViewRefreshes.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(profile.ownSourceViews.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(profile.refreshedOverlaps.exchange(0, std::memory_order_relaxed)), fullReasons.c_str(), fallbacks.c_str(), static_cast<unsigned long long>(profile.proofsVerified.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(profile.pendingForeign.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(profile.pendingSnapshot.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(profile.pendingT1Eligible.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(profile.keysProven.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(profile.storageKeysProven.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(profile.serialSkips.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(profile.importSkips.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(lookupBuildsPastBound.exchange(0, std::memory_order_relaxed)), walkMs.c_str(), static_cast<unsigned long long>(profile.refusedSampled.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(profile.refusedStorage.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(profile.refusedUncommitted.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(profile.refusedUnwatched.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(profile.refusedOther.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(refusedSurfaces), static_cast<double>(refusedBytes) / 1048576.0, static_cast<unsigned long long>(profile.perUsePartial.exchange(0, std::memory_order_relaxed)));
    if (!GuestMemory::WriteIndexEnabled()) return;
    const auto index = GuestMemory::WriteIndexCounted();
    GuestMemory::ResetWriteIndexCounts();
    std::string sources;
    constexpr std::array<const char*, static_cast<std::size_t>(GuestMemory::WriteBumpSource::Count)> SourceNames{"cpu", "driver", "pending", "unwatch", "forget", "release", "import"};
    for (std::size_t i = 0; i < SourceNames.size(); ++i) sources += " " + std::string(SourceNames[i]) + " " + std::to_string(index.bySource[i]);
    static std::array<std::uint64_t, IndexCountCount> reported{};
    std::array<std::uint64_t, IndexCountCount> counts{};
    for (std::size_t i = 0; i < counts.size(); ++i) {
        const auto total = IndexCounts()[i].load(std::memory_order_relaxed);
        counts[i] = total - reported[i];
        reported[i] = total;
    }
    AgcDriver::ProfilePrint_nid_no_patch("[rescache] write index (10 s): %llu proofs %.1f ms: %llu accepted, %llu partial (%llu bumped elements, %llu looked up again, %llu re-bound), %llu unwatched elements compared, %llu fallbacks, %llu builds subscribed; %llu subscriptions over %llu blocks, %llu bumps by source:%s, %llu sweeps (%llu failed), %llu bump lists overflowed, writers' index lookups %llu in %.1f ms\n", static_cast<unsigned long long>(counts[IndexAccepted] + counts[IndexPartial] + counts[IndexFallback]), profile.indexNanoseconds.exchange(0, std::memory_order_relaxed) / 1e6, static_cast<unsigned long long>(counts[IndexAccepted]), static_cast<unsigned long long>(counts[IndexPartial]), static_cast<unsigned long long>(counts[IndexBumped]), static_cast<unsigned long long>(counts[IndexLookedUp]), static_cast<unsigned long long>(counts[IndexRebound]), static_cast<unsigned long long>(counts[IndexCompared]), static_cast<unsigned long long>(counts[IndexFallback]), static_cast<unsigned long long>(counts[IndexBuilds]), static_cast<unsigned long long>(index.subscriptions), static_cast<unsigned long long>(index.blocks), static_cast<unsigned long long>(index.bumps), sources.c_str(), static_cast<unsigned long long>(index.sweeps), static_cast<unsigned long long>(index.sweepFailures), static_cast<unsigned long long>(index.overflows), static_cast<unsigned long long>(index.lookups), static_cast<double>(index.lookupNanoseconds) / 1e6);
}

// APS5_NO_EPOCH_REVALIDATE=1: the per-element registry, cache and stamp checks and the per-region
// flush and import lookups of every Revalidate, as before the epoch gate.
bool EpochRevalidate() {
    static const bool enabled = std::getenv("APS5_NO_EPOCH_REVALIDATE") == nullptr;
    return enabled;
}

std::chrono::steady_clock::duration TemplateAuditInterval() {
    static const auto interval = [] {
        const char* text = std::getenv("APS5_TEMPLATE_AUDIT_MS");
        return std::chrono::milliseconds(text != nullptr ? std::strtoull(text, nullptr, 10) : 1000ull);
    }();
    return interval;
}

bool AuditEveryInterval() {
    static const bool always = std::getenv("APS5_TEMPLATE_AUDIT_ALWAYS") != nullptr;
    return always;
}

bool TemplateAuditDue(std::chrono::steady_clock::time_point last) {
    const auto interval = TemplateAuditInterval();
    return interval.count() != 0 && std::chrono::steady_clock::now() - last >= interval;
}

std::uint32_t ImportAuditBudget() {
    static const auto budget = [] {
        const char* text = std::getenv("APS5_TEMPLATE_AUDIT_BUDGET");
        return static_cast<std::uint32_t>(text != nullptr ? std::strtoul(text, nullptr, 10) : 8ul);
    }();
    return budget;
}

bool ImportAuditAdmitted() {
    static std::atomic<std::int64_t> slot{-1};
    static std::atomic<std::uint32_t> admitted{0};
    const auto budget = ImportAuditBudget();
    if (budget == 0) return true;
    const auto now = std::chrono::steady_clock::now().time_since_epoch() / std::chrono::milliseconds(4);
    auto seen = slot.load(std::memory_order_relaxed);
    if (seen != now && slot.compare_exchange_strong(seen, now, std::memory_order_relaxed)) admitted.store(0, std::memory_order_relaxed);
    return admitted.fetch_add(1, std::memory_order_relaxed) < budget;
}

}

void LastRecordIndicesSorted(std::span<const void* const> logged, std::span<const void* const> objects, std::vector<std::size_t>& indices) {
    indices.assign(objects.size(), logged.size());
    thread_local std::vector<std::pair<const void*, std::size_t>>* wantedSlot = nullptr;
    auto& wanted = ShaderRecompiler::ThreadOwned(wantedSlot);
    wanted.clear();
    for (std::size_t i = 0; i < objects.size(); ++i) wanted.emplace_back(objects[i], i);
    const auto byObject = [](const std::pair<const void*, std::size_t>& left, const std::pair<const void*, std::size_t>& right) { return std::less<const void*>{}(left.first, right.first); };
    std::sort(wanted.begin(), wanted.end(), byObject);
    std::size_t open = wanted.size();
    for (auto at = logged.size(); at-- > 0 && open != 0;) {
        const auto [first, last] = std::equal_range(wanted.begin(), wanted.end(), std::pair<const void*, std::size_t>{logged[at], 0}, byObject);
        if (first == last || indices[first->second] != logged.size()) continue;
        for (auto it = first; it != last; ++it) indices[it->second] = at;
        open -= static_cast<std::size_t>(last - first);
    }
    if (wanted.capacity() > LookupLogBound + LookupLogBound / 2) {
        wanted.clear();
        wanted.shrink_to_fit();
    }
}

void LastRecordIndices(std::span<const void* const> logged, std::span<const void* const> objects, std::vector<std::size_t>& indices) {
    if (RuntimeSwitches::Set(RuntimeSwitch::NoHashedRecordIndices)) {
        LastRecordIndicesSorted(logged, objects, indices);
        return;
    }
    indices.assign(objects.size(), logged.size());
    if (logged.empty() || objects.empty()) return;
    constexpr std::size_t Empty = std::numeric_limits<std::size_t>::max();
    thread_local std::vector<std::pair<const void*, std::size_t>>* tableSlot = nullptr;
    auto& table = ShaderRecompiler::ThreadOwned(tableSlot);
    std::size_t capacity = 64;
    while (capacity < logged.size() * 2) capacity <<= 1;
    table.assign(capacity, {nullptr, Empty});
    const std::size_t mask = capacity - 1;
    const auto slotOf = [mask](const void* object) { return static_cast<std::size_t>((reinterpret_cast<std::uintptr_t>(object) >> 4) * 0x9E3779B97F4A7C15ull >> 20) & mask; };
    const auto find = [&](const void* object) {
        auto slot = slotOf(object);
        while (table[slot].second != Empty && table[slot].first != object) slot = (slot + 1) & mask;
        return slot;
    };
    for (std::size_t at = 0; at < logged.size(); ++at) table[find(logged[at])] = {logged[at], at};
    for (std::size_t i = 0; i < objects.size(); ++i) {
        const auto& entry = table[find(objects[i])];
        if (entry.second != Empty) indices[i] = entry.second;
    }
    static const bool verify = std::getenv("APS5_VERIFY_PROOFS") != nullptr;
    if (verify) {
        std::vector<std::size_t> expected;
        LastRecordIndicesSorted(logged, objects, expected);
        if (expected != indices) throw std::runtime_error("APS5_VERIFY_PROOFS: the hashed last-record indices differ from the sorted ones");
    }
    if (table.capacity() > 4 * LookupLogBound) {
        table.clear();
        table.shrink_to_fit();
    }
}

bool ShaderResources::keepsTemplateRecords() const {
    static const bool always = std::getenv("APS5_KEEP_TEMPLATE_RECORDS") != nullptr;
    return always || !(usesBda || (usesFaultBuffer && LoopGuardEnabled()));
}

bool ShaderResources::recordsEveryTexture() const {
    return validatedTextures.size() == textures.size() && std::all_of(validatedTextures.begin(), validatedTextures.end(), [](const ValidatedSurface& surface) { return surface.valid; });
}

// Turns the lookups' records into this object's per-texture validation records (see
// ValidatedSurface); the last record of an object is the freshest.
void ShaderResources::captureValidation(bool spaceReusable) {
    depthSerialSeen = 0;
    if (!keepsTemplateRecords() && !(spaceReusable && !RuntimeSwitches::Set(RuntimeSwitch::NoSpaceReuseRecords))) {
        validatedTextures.clear();
        lookupLog().clear();
        return;
    }
    const auto& log = lookupLog();
    thread_local std::vector<const void*>* loggedSlot = nullptr;
    auto& logged = ShaderRecompiler::ThreadOwned(loggedSlot);
    thread_local std::vector<const void*>* objectsSlot = nullptr;
    auto& objects = ShaderRecompiler::ThreadOwned(objectsSlot);
    thread_local std::vector<std::size_t>* indicesSlot = nullptr;
    auto& indices = ShaderRecompiler::ThreadOwned(indicesSlot);
    logged.clear();
    for (const auto& entry : log) logged.push_back(entry.object);
    objects.clear();
    for (const auto& texture : textures) objects.push_back(texture.get());
    LastRecordIndices(logged, objects, indices);
    validatedTextures.assign(textures.size(), {});
    for (std::size_t i = 0; i < textures.size(); ++i) {
        if (indices[i] == log.size() || log[indices[i]].clamped) continue;
        const auto& found = log[indices[i]];
        validatedTextures[i] = {found.resource, found.bytes, found.keys, found.generation, 0, found.source, found.depth, true, found.committedGeneration, found.committed};
    }
    lookupLog().clear();
    const auto trim = [](auto& scratch) {
        if (scratch.capacity() <= LookupLogBound + LookupLogBound / 2) return;
        scratch.clear();
        scratch.shrink_to_fit();
    };
    trim(logged);
    trim(objects);
    trim(indices);
}

ShaderResources::CollectRefusals ShaderResources::CollectRefusalCounts() {
    auto& profile = Revalidations();
    CollectRefusals counts;
    counts.sampled = profile.refusedSampled.load(std::memory_order_relaxed);
    counts.storage = profile.refusedStorage.load(std::memory_order_relaxed);
    counts.uncommitted = profile.refusedUncommitted.load(std::memory_order_relaxed);
    counts.unwatched = profile.refusedUnwatched.load(std::memory_order_relaxed);
    counts.other = profile.refusedOther.load(std::memory_order_relaxed);
    std::lock_guard lock(profile.refusedMutex);
    counts.surfaces = profile.refusedSurfaces.size();
    for (const auto& surface : profile.refusedSurfaces) counts.bytes += surface.second;
    return counts;
}

ShaderResources::PendingFails ShaderResources::PendingFailCounts() {
    auto& profile = Revalidations();
    PendingFails counts;
    counts.foreign = profile.pendingForeign.load(std::memory_order_relaxed);
    counts.snapshot = profile.pendingSnapshot.load(std::memory_order_relaxed);
    counts.t1Eligible = profile.pendingT1Eligible.load(std::memory_order_relaxed);
    return counts;
}

std::array<std::uint64_t, static_cast<std::size_t>(ShaderResources::FastFail::Count)> ShaderResources::FullWalkNanoseconds() {
    std::array<std::uint64_t, static_cast<std::size_t>(FastFail::Count)> result{};
    auto& profile = Revalidations();
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = profile.fullNanoseconds[i].load(std::memory_order_relaxed);
    return result;
}

std::size_t ShaderResources::LookupLogCapacity() {
    return lookupLog().capacity();
}

// Proves every texture and storage image still current without repeating its lookup: exactly the
// "unchanged" branches of cachedTexture and StorageTexture::Refresh, evaluated from write stamps,
// the pending-results registry and the DCC keys. Per element: collect first (stamps come only from
// collects, and the generation a record moves to must predate the checks, so a write landing between
// them is stamped newer: the rule of Driver's dispatch cache), then no other image may have results
// pending over the memory (a lookup would flush them into it), a storage image must still be the
// cache's image of its surface, the memory must be unchanged since the object's content matched it,
// and the DCC keys must be what the content was made under whenever the surface has any (a fast
// clear touches only the keys). Anything else, including a failed collect (memory outside the arena,
// uncommitted pages), is left to the full walk.
// The epoch gate: while the pending registry's serial is what this object's last proof saw
// (pendingSerialSeen), the registry is what it was then (every change bumps the serial under the
// registry mutex), so the pending-image checks are skipped; otherwise one scan answers them for
// every surface at once. The stamp checks go through one tracker lock, the cache checks through
// the images' cached flags and one touch of the cache.
namespace {
struct FastSections {
    static bool Enabled() {
        static const bool enabled = std::getenv("APS5_PROOF_COLLECT_STATS") != nullptr;
        return enabled;
    }
    std::uint64_t last = Enabled() ? __rdtsc() : 0;
    std::array<std::uint64_t, 6> spent{};
    void Mark(std::size_t k) {
        if (last == 0) return;
        const auto now = __rdtsc();
        spent[k] += now - last;
        last = now;
    }
    void Done() {
        if (last == 0) return;
        Mark(5);
        static std::array<std::atomic<std::uint64_t>, 7> totals{};
        for (std::size_t k = 0; k < spent.size(); ++k) totals[k].fetch_add(spent[k], std::memory_order_relaxed);
        if ((totals[6].fetch_add(1, std::memory_order_relaxed) & 0x3ffffu) == 0x3ffffu) {
            const double n = static_cast<double>(totals[6].load());
            std::fprintf(stderr, "[fast-sections] %.0f proofs, ticks each: textures %.0f, storage %.0f, pending %.0f, unchanged %.0f, settle %.0f, rest %.0f%c", n, totals[0].load() / n, totals[1].load() / n, totals[2].load() / n, totals[3].load() / n, totals[4].load() / n, totals[5].load() / n, 10);
        }
    }
};
}

bool ShaderResources::fastRevalidate(std::uint64_t serialBefore, std::span<const PendingOverlap> refreshed, FastFail& reason, std::vector<PendingOverlap>& overlapping, bool& accepted, const std::vector<std::size_t>* only, bool withStorage) {
    reason = FastFail::Count;
    overlapping.clear();
    accepted = false;
    if (!EpochRevalidate()) return fastRevalidateEach();
    const auto depthSerial = DepthSurfacesSerial();
    const bool depthMoved = depthSerialSeen != depthSerial;
    FastSections sections;
    const auto elementCount = only != nullptr ? only->size() : textures.size();
    const auto elementAt = [only](std::size_t k) { return only != nullptr ? (*only)[k] : k; };
    const auto fail = [&reason](FastFail why) {
        reason = why;
        countFastFail(why);
        return false;
    };
    if (validatedTextures.size() != textures.size()) return fail(FastFail::NoRecord);
    if (!variantKeySpansHold()) return fail(FastFail::Keys);
    if (!variantWritesHold()) return fail(FastFail::Replaced);
    static const bool cleanProofs = std::getenv("APS5_NO_CLEAN_PROOFS") == nullptr;
    const auto cleanTick = cleanProofs ? GuestMemory::CleanTick() : 0;
    if (storageCleanTicks.size() != storageTextures.size()) storageCleanTicks.assign(storageTextures.size(), 0);
    struct StorageCollectedTag {};
    std::vector<std::size_t>* storageCollected = nullptr;
    const bool unchanged = pendingSerialSeen != 0 && pendingSerialSeen == serialBefore;
    const bool keyProofs = KeyFastPath();
    struct QueriesTag {};
    auto& queries = ThreadScratch<std::vector<GuestMemory::UnchangedQuery>, QueriesTag>();
    struct PendingTag {};
    auto& pending = ThreadScratch<std::vector<StorageTexture::PendingQuery>, PendingTag>();
    // The element each pending query stands for, in query order.
    struct OwnersTag {};
    auto& owners = ThreadScratch<std::vector<PendingOverlap>, OwnersTag>();
    struct ImagesTag {};
    auto& images = ThreadScratch<std::vector<const StorageTexture*>, ImagesTag>();
    struct ScannedKeysTag {};
    auto& scannedKeys = ThreadScratch<std::vector<DccKeys>, ScannedKeysTag>();
    queries.clear();
    pending.clear();
    owners.clear();
    images.clear();
    scannedKeys.assign(textures.size(), DccKeys::Uncompressed);
    const auto query = [&](std::uint64_t begin, std::uint64_t end, const StorageTexture* except, const StorageTexture* identity, PendingOverlap owner) {
        pending.push_back({begin, end, except, identity, false});
        owners.push_back(owner);
    };
    for (std::size_t k = 0; k < elementCount; ++k) {
        const auto i = elementAt(k);
        auto& surface = validatedTextures[i];
        if (!surface.valid) return fail(FastFail::NoRecord);
        surface.committedProved = false;
        if (textures[i]->Released()) return fail(FastFail::Replaced);
        if (surface.depth) {
            if (textures[i]->RefreshedPerUse() && PerUsePartialWalk()) continue;
            if (!textures[i]->HasReuseLookup() && !DepthSurfaceHolds(context, surface.resource, textures[i].get())) return fail(FastFail::Depth);
            continue;
        }
        const auto address = surface.resource.baseAddress;
        const auto bytes = static_cast<std::size_t>(surface.bytes);
        if (depthMoved && DepthSurfaceMayServeSampled(context, surface.resource, surface.source != nullptr)) return fail(FastFail::Depth);
        if (!FlushDepthPlanes(address, bytes).empty()) return fail(FastFail::Changed);
        surface.cleanNow = cleanTick != 0 && surface.cleanTick != 0 && (surface.source != nullptr || surface.generation != 0) && GuestMemory::CpuCleanSince(address, bytes, surface.cleanTick);
        static const bool collectStats = std::getenv("APS5_PROOF_COLLECT_STATS") != nullptr;
        const auto collectStart = collectStats ? __rdtsc() : 0;
        surface.collected = surface.cleanNow ? (surface.source != nullptr ? 1 : surface.generation) : GuestMemory::CollectWrites(address, bytes);
        if (collectStats) {
            static std::array<std::atomic<std::uint64_t>, 8> stats{};
            const bool tracked = cleanTick != 0 && surface.cleanTick != 0;
            stats[surface.cleanNow ? 0 : tracked ? 1 : 2].fetch_add(1, std::memory_order_relaxed);
            if (!surface.cleanNow) {
                stats[3].fetch_add(__rdtsc() - collectStart, std::memory_order_relaxed);
                stats[4].fetch_add(bytes, std::memory_order_relaxed);
                stats[surface.source != nullptr ? 5 : 6].fetch_add(1, std::memory_order_relaxed);
            }
            if ((stats[7].fetch_add(1, std::memory_order_relaxed) & 0x3ffffu) == 0x3ffffu) {
                const auto collected = stats[1].load() + stats[2].load();
                std::fprintf(stderr, "[proof-collect] clean %llu, collected %llu (tracked but dirty %llu, untracked %llu; image-backed %llu, snapshot %llu), %.0f ticks and %.0f KiB per collect%c", static_cast<unsigned long long>(stats[0].load()), static_cast<unsigned long long>(collected), static_cast<unsigned long long>(stats[1].load()), static_cast<unsigned long long>(stats[2].load()), static_cast<unsigned long long>(stats[5].load()), static_cast<unsigned long long>(stats[6].load()), collected ? static_cast<double>(stats[3].load()) / collected : 0.0, collected ? static_cast<double>(stats[4].load()) / 1024.0 / collected : 0.0, 10);
            }
        }
        if (surface.collected == 0 && surface.generation == 0 && surface.committedGeneration != 0 && surface.source == nullptr && !RuntimeSwitches::Set(RuntimeSwitch::NoExtendedFastProofs)) {
            struct CommittedTag {};
            auto& ranges = ThreadScratch<std::vector<std::pair<std::uint64_t, std::uint64_t>>, CommittedTag>();
            const auto partial = GuestMemory::CollectCommittedWrites(address, bytes, ranges);
            if (partial != 0 && ranges == surface.committed) {
                if (Recorder::SnapshotWriteOverlaps(address, bytes) || !GuestMemory::UnchangedCommittedSince(surface.committed, surface.committedGeneration)) return fail(FastFail::Changed);
                surface.collected = partial;
                surface.committedProved = true;
            }
        }
        if (surface.collected == 0) {
            countCollectRefusal(false, address, bytes);
            return fail(FastFail::Collect);
        }
        const auto* source = surface.source;
        if (!keyProofs) {
            // Without proofs the keys are compared with the record's (a cleared view's identity
            // below is the record's too): the scan repeats on every call, as before.
            if (source != nullptr && !SourceServesView(*source, surface.resource)) return fail(FastFail::Keys);
            if (surface.resource.dccAddress != 0 && TextureClearKeys(surface.resource, surface.bytes) != surface.keys) return fail(FastFail::Keys);
            scannedKeys[i] = surface.keys;
            if (!unchanged) query(address, address + bytes, source, source != nullptr && surface.keys != DccKeys::Uncompressed ? source : nullptr, {i, false, source != nullptr && surface.keys == DccKeys::Uncompressed});
        } else if (source != nullptr) {
            // The view follows its image, so it stays valid while the image would Refresh as
            // unchanged: the image's own keys must be what its content was uploaded under (its
            // proof answers without a scan while they are unstamped), and its memory unchanged
            // since its generation (the query below). The surface's own keys come from the same
            // proof when they are the image's, else from the texture's.
            const auto& own = source->Descriptor();
            const auto sourceKeys = source->ProvedKeys();
            if (sourceKeys != source->UploadedKeys()) return fail(FastFail::Keys);
            const auto keys = surface.resource.dccAddress == 0 ? DccKeys::Uncompressed : SameKeySurface(source, surface.resource, surface.bytes) ? sourceKeys : ProvedClearKeys(surface.resource, surface.bytes, textures[i]->KeyProof());
            if (surface.resource.dccAddress != 0 && ((surface.resource.dccAddress != own.dccAddress && keys != DccKeys::Uncompressed) || MetadataMoved(*source, surface.resource) || AlphaPlacementConflicts(*source, surface.resource, sourceKeys))) return fail(FastFail::Keys);
            scannedKeys[i] = keys;
            // A view of a fast-cleared surface stays one only while its image still has results
            // pending over it (cachedTexture's hit rule), unless the image's own descriptor names
            // the surface's metadata (the lookup views the cleared image then). The identity is
            // asked whatever the registry's serial did: the keys may have moved since the last
            // proof while the registry did not.
            if (keys != DccKeys::Uncompressed && !(own.dccAddress == surface.resource.dccAddress && !AlphaPlacementDiffers(own, surface.resource, keys) && ClearedViewEnabled() && StorageClearAvailable(context, surface.resource.format, surface.resource.dccAlphaOnMsb, keys))) query(address, address + bytes, source, source, {i, false, false});
            else if (!unchanged) query(address, address + bytes, source, nullptr, {i, false, keys == DccKeys::Uncompressed});
            if (surface.resource.dccAddress != 0 || own.dccAddress != 0) countKeysProven(false);
        } else {
            // A snapshot holds its clear texels or the guest bytes: the keys must be what it was made under.
            const auto keys = surface.resource.dccAddress != 0 ? ProvedClearKeys(surface.resource, surface.bytes, textures[i]->KeyProof()) : DccKeys::Uncompressed;
            if (keys != surface.keys) return fail(FastFail::Keys);
            scannedKeys[i] = keys;
            if (!unchanged) query(address, address + bytes, nullptr, nullptr, {i, false, false});
            if (surface.resource.dccAddress != 0) countKeysProven(false);
        }
        if (source != nullptr) {
            if (!source->Cached()) return fail(FastFail::Evicted);
            queries.push_back({address, bytes, source->GenerationFor(address, bytes)});
            images.push_back(source);
        } else if (!surface.committedProved) {
            queries.push_back({address, bytes, surface.generation});
        }
    }
    sections.Mark(0);
    for (std::size_t i = 0; withStorage && i < storageTextures.size(); ++i) {
        if (storageTextures[i] != nullptr && (i >= storageKeys.size() || !StorageImageServesKeys(*storageTextures[i], storageKeys[i]))) return fail(FastFail::StorageKeys);
        if (i != 0 && storageTextures[i] == storageTextures[i - 1]) continue;
        const auto* image = storageTextures[i].get();
        if (image == nullptr) return fail(FastFail::NoRecord);
        const auto& own = image->Descriptor();
        const auto address = own.baseAddress;
        const auto bytes = static_cast<std::size_t>(image->GuestBytes());
        if (DepthSurfaceOverlaps(context.device, address, bytes)) {
            if (!indexProof) depthGuardRefusals.fetch_add(1, std::memory_order_relaxed);
            return fail(FastFail::Depth);
        }
        const bool storageClean = cleanTick != 0 && storageCleanTicks[i] != 0 && GuestMemory::CpuCleanSince(address, bytes, storageCleanTicks[i]);
        if (!storageClean && GuestMemory::CollectWrites(address, bytes) == 0) {
            countCollectRefusal(true, address, bytes);
            return fail(FastFail::Collect);
        }
        if (!storageClean && (cleanTick != 0 || storageCleanTicks[i] != 0)) {
            if (storageCollected == nullptr) {
                storageCollected = &ThreadScratch<std::vector<std::size_t>, StorageCollectedTag>();
                storageCollected->clear();
            }
            storageCollected->push_back(i);
        }
        if (own.dccAddress != 0) {
            // Refresh's unchanged branch (its key compare against the keys the content was
            // uploaded under, through the image's proof; the memory query below), minus its
            // byte-compare fallback; the image's generation is left where it is.
            if (!keyProofs || image->ProvedKeys() != image->UploadedKeys()) return fail(FastFail::StorageKeys);
            countKeysProven(true);
        }
        if (!unchanged) query(address, address + bytes, image, nullptr, {i, true, false});
        if (!image->Cached()) return fail(FastFail::Evicted);
        queries.push_back({address, bytes, image->GenerationFor(address, bytes)});
        images.push_back(image);
    }
    sections.Mark(1);
    if (!pending.empty()) {
        if (!StorageTexture::ScanPending(pending)) return fail(FastFail::ClearedView);
        // A foreign image over a view under uncompressed keys is no failure while FindPending
        // names the view's own source: the lookup views the source (cachedTexture's hit rule)
        // and touches nothing else. A surface whose own object T1 refreshed in this Revalidate
        // (`refreshed`) is no failure either: a storage element's lookup is that Refresh and
        // returns the image whatever stays registered over it; a view's lookup hits on the source
        // when FindPending names it, and views the cached image of its key (the source, proved by
        // refreshOwnObjects) when FindPending names nothing. Every other overlap is the full
        // walk's, or T1's (Revalidate).
        const auto refreshedOwner = [&](const PendingOverlap& owner) {
            return std::find_if(refreshed.begin(), refreshed.end(), [&](const PendingOverlap& entry) { return entry.element == owner.element && entry.storage == owner.storage; });
        };
        for (std::size_t k = 0; k < pending.size(); ++k) {
            if (!pending[k].overlaps) continue;
            if (OwnImageRefreshEnabled() && owners[k].viewUncompressed && pending[k].found == pending[k].except) {
                if (BuildProfiled()) Revalidations().ownSourceViews.fetch_add(1, std::memory_order_relaxed);
                accepted = true;
                continue;
            }
            const auto lookupAccepts = [&](const PendingOverlap& entry) {
                const auto& surface = validatedTextures[entry.element];
                if (scannedKeys[entry.element] != DccKeys::Uncompressed) return false;
                const auto viewed = pendingLookupSource(context, surface.resource, surface.bytes, entry.depthCompare).source;
                return viewed.get() == pending[k].except || (viewed == nullptr && entry.sourceEligible && entry.sourceRefreshed);
            };
            if (const auto entry = refreshedOwner(owners[k]); entry != refreshed.end() && (entry->storage || pending[k].found == pending[k].except || (pending[k].found == nullptr && entry->sourceEligible) || (entry->alias != nullptr && pending[k].found == entry->alias) || lookupAccepts(*entry))) {
                if (BuildProfiled()) Revalidations().refreshedOverlaps.fetch_add(1, std::memory_order_relaxed);
                accepted = true;
                continue;
            }
            overlapping.push_back(owners[k]);
        }
        if (!overlapping.empty()) {
            countPendingFail(pending);
            return fail(FastFail::Pending);
        }
    } else if (unchanged && BuildProfiled()) {
        Revalidations().serialSkips.fetch_add(1, std::memory_order_relaxed);
    }
    sections.Mark(2);
    if (!GuestMemory::UnchangedSinceAll(queries)) return fail(FastFail::Changed);
    if (!StorageImagesCached(context, images)) return fail(FastFail::Evicted);
    for (const auto* image : images) image->NoteProved();
    sections.Mark(3);
    for (std::size_t k = 0; k < elementCount; ++k) {
        const auto i = elementAt(k);
        auto& surface = validatedTextures[i];
        if (surface.source == nullptr) {
            if (surface.committedProved) surface.committedGeneration = surface.collected;
            else surface.generation = surface.collected;
        }
        surface.keys = scannedKeys[i];
        if (!surface.cleanNow) surface.cleanTick = !surface.committedProved && !surface.depth && cleanTick != 0 && GuestMemory::CleanTracked(surface.resource.baseAddress, static_cast<std::size_t>(surface.bytes)) ? cleanTick : 0;
        surface.cleanNow = false;
    }
    if (only == nullptr) depthSerialSeen = depthSerial;
    if (storageCollected != nullptr) for (const auto i : *storageCollected) {
        const auto* image = storageTextures[i].get();
        storageCleanTicks[i] = cleanTick != 0 && image != nullptr && GuestMemory::CleanTracked(image->Descriptor().baseAddress, static_cast<std::size_t>(image->GuestBytes())) ? cleanTick : 0;
    }
    sections.Mark(4);
    sections.Done();
    return true;
}

bool ShaderResources::variantKeySpansHold() const {
    return keySpansHold(variantKeySpans);
}

bool ShaderResources::variantWritesHold() const {
    return writeExtentsHold(variantWrites);
}

bool ShaderResources::fastRevalidateEach() {
    if (validatedTextures.size() != textures.size() || !variantKeySpansHold() || !variantWritesHold()) return false;
    const auto depthSerial = DepthSurfacesSerial();
    const bool depthMoved = depthSerialSeen != depthSerial;
    for (std::size_t i = 0; i < textures.size(); ++i) {
        auto& surface = validatedTextures[i];
        if (!surface.valid) return false;
        if (textures[i]->Released()) return false;
        if (surface.depth) {
            if (!textures[i]->HasReuseLookup() && !DepthSurfaceHolds(context, surface.resource, textures[i].get())) return false;
            continue;
        }
        const auto address = surface.resource.baseAddress;
        const auto bytes = static_cast<std::size_t>(surface.bytes);
        if (depthMoved && DepthSurfaceAt(address)) return false;
        if (!FlushDepthPlanes(address, bytes).empty()) return false;
        surface.collected = GuestMemory::CollectWrites(address, bytes);
        if (surface.collected == 0) return false;
        if (PendingStorageOverlaps(address, bytes, surface.source)) return false;
        if (surface.source != nullptr && surface.resource.dccAddress != 0 && surface.resource.dccAddress != surface.source->Descriptor().dccAddress) return false;
        if (surface.source != nullptr && !SourceServesView(*surface.source, surface.resource)) return false;
        if (surface.source != nullptr) {
            // The view follows the image: it needs the image current with guest memory, as the
            // lookup's Refresh would make it.
            if (!StorageImageCached(context, surface.source) || !GuestMemory::UnchangedSince(address, bytes, surface.source->GenerationFor(address, bytes))) return false;
        } else if (!GuestMemory::UnchangedSince(address, bytes, surface.generation)) {
            return false;
        }
        if (surface.resource.dccAddress != 0 && TextureClearKeys(surface.resource, surface.bytes) != surface.keys) return false;
        // A view made under fast-clear keys stays one only while its image still has results pending
        // over the surface (the lookup prefers them to the clear); once they are flushed the clear
        // the image cannot see wins and the lookup makes a snapshot (cachedTexture's hit rule).
        if (surface.source != nullptr && surface.keys != DccKeys::Uncompressed && StorageTexture::FindPending(address, surface.bytes).get() != surface.source) return false;
    }
    for (std::size_t i = 0; i < storageTextures.size(); ++i) {
        if (storageTextures[i] != nullptr && (i >= storageKeys.size() || (storageKeys[i].dccAddress != 0 && storageKeys[i].dccAddress != storageTextures[i]->Descriptor().dccAddress) || !StorageImageServesKeys(*storageTextures[i], storageKeys[i]))) return false;
        // Consecutive elements of one mip chain share the image (see addStorageImageBinding).
        if (i != 0 && storageTextures[i] == storageTextures[i - 1]) continue;
        const auto* image = storageTextures[i].get();
        if (image == nullptr) return false;
        // StorageTexture::Refresh checks the image's own surface, not the element's descriptor (one
        // image serves every descriptor of its memory, with or without a DCC address), and compares
        // its keys with the keys it was uploaded under, which only the image knows (they move to
        // Uncompressed on every write-back; a fast clear after it puts the key bytes back to what a
        // record saw while the image holds last frame's results), so a surface with keys is left to
        // the full walk. Without a DCC address both sides of that compare are Uncompressed whatever
        // happened, and the memory checks below are Refresh's.
        const auto& own = image->Descriptor();
        if (own.dccAddress != 0) return false;
        const auto address = own.baseAddress;
        const auto bytes = static_cast<std::size_t>(image->GuestBytes());
        if (DepthSurfaceOverlaps(context.device, address, bytes)) {
            depthGuardRefusals.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        if (GuestMemory::CollectWrites(address, bytes) == 0) return false;
        if (PendingStorageOverlaps(address, bytes, image)) return false;
        if (!StorageImageCached(context, image)) return false;
        if (!GuestMemory::UnchangedSince(address, bytes, image->GenerationFor(address, bytes))) return false;
    }
    // Every check passed: snapshot textures are current at the collects issued before them. Storage
    // images keep their own generation: nothing was stamped above it, so the blocks a later write
    // stamps are the same set either way.
    for (auto& surface : validatedTextures) {
        if (surface.source == nullptr) surface.generation = surface.collected;
    }
    depthSerialSeen = depthSerial;
    return true;
}

ShaderResources::OwnRefreshFallback ShaderResources::refreshOwnObjects(std::span<const CompiledShader> shaders, std::span<PendingOverlap> overlapping) {
    const auto listed = [&](std::size_t element, bool storage) {
        return std::find_if(overlapping.begin(), overlapping.end(), [&](const PendingOverlap& overlap) { return overlap.element == element && overlap.storage == storage; });
    };
    // A sampled view's lookup (cachedTexture): the pending image FindPending serves the surface
    // by, if it fits the view, else the cached storage image of the surface's key, refreshed; the
    // view stays the lookup's answer only when that image is its own source. `sourceEligible` is
    // recorded whichever branch answers: a later refresh of this call may flush the source, and
    // the re-run then judges the surface by the other branch.
    const auto refreshView = [&](std::size_t i, PendingOverlap& overlap, bool depthCompare) {
        const auto& surface = validatedTextures[i];
        const auto& source = textures[i]->SharedStorageSource();
        if (source == nullptr || source.get() != surface.source) return OwnRefreshFallback::Snapshot;
        if (!source->Cached()) return OwnRefreshFallback::Uncached;
        if (!StorageImageServesMetadata(*source, surface.resource)) return OwnRefreshFallback::Keys;
        const auto address = surface.resource.baseAddress;
        const auto bytes = static_cast<std::size_t>(surface.bytes);
        const bool imported = SampledFromStorageEligible(context, surface.resource, surface.bytes);
        overlap.sourceEligible = imported && SurfaceKey(context, source->Descriptor()) == SurfaceKey(context, surface.resource);
        overlap.depthCompare = depthCompare;
        overlap.sourceRefreshed = false;
        const auto found = pendingLookupSource(context, surface.resource, surface.bytes, depthCompare).source;
        if (found != nullptr) {
            if (found != source) {
                if (!overlap.viewUncompressed || RuntimeSwitches::Set(RuntimeSwitch::NoAliasViews) || !source->IsPendingAlias(*found)) return OwnRefreshFallback::ForeignView;
                countOwnRefresh(false);
                refreshForView(*source, surface.resource);
                TextureCounts().aliasRefreshes.fetch_add(1, std::memory_order_relaxed);
                overlap.alias = found.get();
                return OwnRefreshFallback::Count;
            }
            if (!GuestMemory::UnchangedSince(address, bytes, source->GenerationFor(address, bytes))) {
                countOwnRefresh(false);
                refreshForView(*source, surface.resource);
            }
            return OwnRefreshFallback::Count;
        }
        if (!imported) return OwnRefreshFallback::NotImported;
        if (!overlap.sourceEligible) return OwnRefreshFallback::SurfaceKey;
        countOwnRefresh(false);
        // The cache's image of the key is this source while it is cached (an entry is replaced
        // only after its image left the cache), so the lookup would refresh and return it.
        source->Refresh();
        overlap.sourceRefreshed = true;
        return OwnRefreshFallback::Count;
    };
    // A storage element's lookup (cachedStorageTexture): the cached image of its surface key,
    // refreshed; the key is the element's words', which mapped to this image at the build.
    const auto refreshStorage = [&](std::size_t i, const ShaderRecompiler::DescriptorBinding& binding, std::uint32_t element, std::span<const std::uint32_t> words) {
        auto& image = storageTextures[i];
        if (image == nullptr || !image->Cached()) return OwnRefreshFallback::Uncached;
        if (i >= storageKeys.size() || !StorageImageServesKeys(*image, storageKeys[i])) return OwnRefreshFallback::Keys;
        countOwnRefresh(true);
        const bool written = i < storageWritten.size() && storageWritten[i];
        const auto claim = written && i < storageMips.size() ? OverwriteClaimFor(shaders, binding, element, DecodeTextureResource(words), storageMips[i], i < storageFirstLayer.size() && storageFirstLayer[i]) : std::nullopt;
        const StorageTexture::OverwriteScope overwrite(claim ? &*claim : nullptr);
        image->Refresh();
        return OwnRefreshFallback::Count;
    };
    std::size_t textureIndex = 0;
    std::size_t storageIndex = 0;
    for (const auto& shader : shaders) {
        if (shader.program == nullptr) return OwnRefreshFallback::Uncached;
        for (const auto& binding : shader.program->bindings) {
            if (binding.role != ShaderRecompiler::DescriptorRole::GuestImages) continue;
            if (binding.kind == ShaderRecompiler::DescriptorKind::SampledImage) {
                for (std::uint32_t element = 0; element < binding.count; ++element) {
                    const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * 8u, 8u);
                    if (IsNullSampledTextureResource(words)) continue;
                    if (textureIndex >= textures.size()) return OwnRefreshFallback::Uncached;
                    const auto index = textureIndex++;
                    const auto overlap = listed(index, false);
                    if (overlap == overlapping.end()) continue;
                    if (const auto fallback = refreshView(index, *overlap, !binding.imageDepthCompare.empty() && binding.imageDepthCompare.at(element)); fallback != OwnRefreshFallback::Count) return fallback;
                }
            } else if (binding.kind == ShaderRecompiler::DescriptorKind::StorageImage) {
                for (std::uint32_t element = 0; element < binding.count; ++element) {
                    const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * 8u, 8u);
                    if (IsNullTextureResource(words)) continue;
                    if (storageIndex >= storageTextures.size()) return OwnRefreshFallback::Uncached;
                    const auto index = storageIndex++;
                    if (listed(index, true) == overlapping.end()) continue;
                    if (const auto fallback = refreshStorage(index, binding, element, words); fallback != OwnRefreshFallback::Count) return fallback;
                }
            }
        }
    }
    for (const auto& table : tableStages) {
        const auto* images = table.elementTextures.empty() ? nullptr : tableImages(shaders, table.stage);
        for (std::size_t element = 0; element < table.elementTextures.size(); ++element) {
            const auto index = table.elementTextures[element];
            if (index == std::numeric_limits<std::size_t>::max()) continue;
            if (!table.representatives.empty() && table.representatives[element] != NoRepresentative) continue;
            if (index != textureIndex++ || index >= textures.size()) return OwnRefreshFallback::Uncached;
            const auto overlap = listed(index, false);
            if (overlap == overlapping.end()) continue;
            if (images == nullptr || images->count != table.elementTextures.size()) return OwnRefreshFallback::Uncached;
            if (const auto fallback = refreshView(index, *overlap, images->imageDepthCompare.at(element)); fallback != OwnRefreshFallback::Count) return fallback;
        }
    }
    return OwnRefreshFallback::Count;
}

bool AnyPendingCpuWrites(const Context& context) {
    if (Recorder::InCompletion() || Recorder::Active() == nullptr) return false;
    return (context.copiedWriters != nullptr && !context.copiedWriters->empty()) || !DrawCopiedWriters()->empty() || Recorder::PendingCompletionLabels() != 0;
}

bool CompletePendingCpuWrites(const Context& context, std::uint64_t address, std::size_t bytes) {
    if (bytes == 0 || Recorder::InCompletion()) return false;
    auto* recorder = Recorder::Active();
    if (recorder == nullptr) return false;
    const auto drawWriters = DrawCopiedWriters();
    const bool labels = Recorder::PendingCompletionLabels() != 0;
    if ((context.copiedWriters == nullptr || context.copiedWriters->empty()) && drawWriters->empty() && !labels) return false;
    if (!recorder->PendingWriteOverlaps(address, bytes)) return false;
    const auto overlaps = [&](const auto& writers) {
        return std::any_of(writers.begin(), writers.end(), [&](const auto& writer) { return writer->CopiedWritesOverlap(address, bytes); });
    };
    if ((context.copiedWriters != nullptr && overlaps(*context.copiedWriters)) || overlaps(*drawWriters) || (labels && recorder->CompletionLabelIn(address, bytes))) {
        Recorder::CountSync(4);
        recorder->SyncThrough(address, bytes);
        ProofWorkTrace::Note(ProofWork::CpuWriteSync);
        return true;
    }
    return false;
}

const ShaderRecompiler::DescriptorBinding* ShaderResources::tableImages(std::span<const CompiledShader> shaders, ShaderRecompiler::ShaderStage stage) {
    for (const auto& shader : shaders) {
        if (shader.stage != stage || shader.program == nullptr) continue;
        for (const auto& binding : shader.program->bindings) {
            if (binding.role == ShaderRecompiler::DescriptorRole::ImageTable) return &binding;
        }
    }
    return nullptr;
}

bool ShaderResources::EpochProofs() {
    return !RuntimeSwitches::Set(RuntimeSwitch::NoEpochProofs) && DriverDetail::DrawPipeline::Depth() != 0;
}

namespace {
thread_local ProofWorkTrace* proofWorkTrace = nullptr;
}

ProofWorkTrace::ProofWorkTrace() : previous(proofWorkTrace) {
    proofWorkTrace = this;
}

ProofWorkTrace::~ProofWorkTrace() {
    proofWorkTrace = previous;
}

bool ProofWorkTrace::Active() {
    return proofWorkTrace != nullptr;
}

void ProofWorkTrace::Note(ProofWork work) {
    if (proofWorkTrace != nullptr) ++proofWorkTrace->counts[static_cast<std::size_t>(work)];
}

std::uint64_t ProofWorkTrace::Total() const {
    std::uint64_t total = 0;
    for (const auto count : counts) total += count;
    return total;
}

EpochProofCounters& EpochProofCounts() {
    static EpochProofCounters counters;
    return counters;
}

bool EpochProofCountsProfiled() {
    static const bool profiled = std::getenv("APS5_PROFILE_EPOCH_PROOFS") != nullptr;
    return profiled;
}

namespace {

constexpr std::array<const char*, 13> ExitInputs{"epoch", "proof", "pending", "releases", "unwatch", "imports", "allocations", "remapped images", "retired imports", "surfaces", "stale planes", "per-use copies", "table variants"};

constexpr std::size_t StampAges = static_cast<std::size_t>(ShaderResources::StampAge::Count);

constexpr std::array<const char*, StampAges> StampAgeNames{"current", "own flushes", "own walk", "other threads", "pending", "other input"};

struct ExitMisses {
    ProfileCounter misses;
    std::array<ProfileCounter, ExitInputs.size()> moved;
    std::array<ProfileCounter, ExitInputs.size()> alone;
    std::array<ProfileCounter, StampAges> stored;
    std::array<ProfileCounter, StampAges> missed;
    std::array<ProfileCounter, StampAges> proofAlone;
};

bool exitMissesCounted() {
    static const bool counted = EpochProofCountsProfiled() || std::getenv("APS5_PROFILE_DRAW") != nullptr || std::getenv("APS5_PIPELINE_STATS") != nullptr;
    return counted;
}

ExitMisses& exitMisses() {
    static ExitMisses misses;
    return misses;
}

void reportExitMisses() {
    auto& misses = exitMisses();
    std::string inputs;
    for (std::size_t input = 0; input < ExitInputs.size(); ++input) {
        const auto alone = misses.alone[input].Take();
        const auto moved = misses.moved[input].Take();
        if (moved == 0) continue;
        inputs += inputs.empty() ? "" : ", ";
        inputs += std::string(ExitInputs[input]) + " " + std::to_string(alone) + "/" + std::to_string(moved);
    }
    AgcDriver::ProfilePrint_nid_no_patch("[epoch-proofs] (10 s) proved resource sets that missed the exit %llu; by input, moved alone/moved: %s\n", static_cast<unsigned long long>(misses.misses.Take()), inputs.empty() ? "none" : inputs.c_str());
    std::string ages;
    for (std::size_t age = 0; age < StampAges; ++age) {
        ages += ages.empty() ? "" : ", ";
        ages += std::string(StampAgeNames[age]) + " " + std::to_string(misses.stored[age].Take()) + "/" + std::to_string(misses.missed[age].Take()) + "/" + std::to_string(misses.proofAlone[age].Take());
    }
    AgcDriver::ProfilePrint_nid_no_patch("[epoch-proofs] (10 s) proof stamps by age when stored, stored/missed next/missed with the proof moved alone: %s\n", ages.c_str());
    if (!GuestMemory::ProofBreaksCounted()) return;
    const auto breaks = GuestMemory::TakeProofBreakCounts();
    std::string sites;
    for (std::size_t site = 0; site < GuestMemory::StoreSiteCount; ++site) {
        sites += sites.empty() ? "" : ", ";
        sites += std::string(GuestMemory::StoreSiteName(static_cast<GuestMemory::StoreSite>(site))) + " " + std::to_string(breaks.sites[site]);
    }
    AgcDriver::ProfilePrint_nid_no_patch("[epoch-proofs] (10 s) proof breaks by site: %s; write-backs empty %llu, unchanged %llu\n", sites.c_str(), static_cast<unsigned long long>(breaks.emptyWriteBacks), static_cast<unsigned long long>(breaks.unchangedWriteBacks));
}

ShaderResources::StampAge stampAge(const ShaderResources::ExitStamp& stamp, const ShaderResources::ExitStamp& end, std::uint64_t flushBreaks, std::uint64_t ownBreaks) {
    using Age = ShaderResources::StampAge;
    if (end == stamp) return Age::Current;
    auto others = end;
    others.proof = stamp.proof;
    others.pending = stamp.pending;
    if (others != stamp) return Age::OtherInput;
    if (end.pending != stamp.pending) return Age::Pending;
    if (end.proof - stamp.proof != ownBreaks) return Age::OtherThreads;
    return ownBreaks == flushBreaks ? Age::OwnFlushes : Age::OwnWalk;
}

}

void ReportEpochProofCounts() {
    auto& counts = EpochProofCounts();
    reportExitMisses();
    AgcDriver::ProfilePrint_nid_no_patch("[epoch-proofs] (10 s, proofs %s): resource proofs reused %llu, proved %llu; storage refreshes reused %llu; address spaces reused %llu, refreshed %llu\n", ShaderResources::EpochProofs() ? "on" : "off", static_cast<unsigned long long>(counts.resourceReuses.Take()), static_cast<unsigned long long>(counts.resourceProofs.Take()), static_cast<unsigned long long>(counts.storageReuses.Take()), static_cast<unsigned long long>(counts.mirrorReuses.Take()), static_cast<unsigned long long>(counts.mirrorRefreshes.Take()));
}

namespace {

struct ExitVerification {
    std::atomic<std::uint64_t> checks{0};
    std::atomic<std::uint64_t> failures{0};
    std::atomic<std::uint64_t> stores{0};
    std::atomic<std::uint64_t> concurrent{0};
    std::atomic<std::uint64_t> worked{0};
    std::atomic<std::uint64_t> reported{0};
    std::atomic<std::uint64_t> workReported{0};
    std::atomic<std::uint64_t> misses{0};
    std::array<std::atomic<std::uint64_t>, ExitInputs.size()> moved{};
    std::array<std::atomic<std::uint64_t>, ExitInputs.size()> alone{};
};

ExitVerification& exitVerification() {
    static ExitVerification verification;
    return verification;
}

bool verifyingExits() {
    static const bool verify = std::getenv("APS5_VERIFY_DRAW_PIPELINE") != nullptr;
    return verify;
}

bool reportDue(std::uint64_t count) {
    return count % 4096u == 0u || (count & (count - 1u)) == 0u;
}

void printExitVerification() {
    auto& verification = exitVerification();
    std::string moved;
    for (std::size_t input = 0; input < ExitInputs.size(); ++input) {
        moved += moved.empty() ? "" : ", ";
        moved += std::string(ExitInputs[input]) + " " + std::to_string(verification.moved[input].load(std::memory_order_relaxed));
    }
    std::string alone;
    for (std::size_t input = 0; input < ExitInputs.size(); ++input) {
        alone += alone.empty() ? "" : ", ";
        alone += std::string(ExitInputs[input]) + " " + std::to_string(verification.alone[input].load(std::memory_order_relaxed));
    }
    std::fprintf(stderr, "[epoch-proofs] verify: %llu reused resource proofs checked, %llu failed, %llu where the full proof stored to guest memory, %llu where only other threads broke proofs meanwhile, %llu where the full proof did work the exit skipped; %llu proved builds missed the exit, by input moved: %s; moved alone: %s\n", static_cast<unsigned long long>(verification.checks.load(std::memory_order_relaxed)), static_cast<unsigned long long>(verification.failures.load(std::memory_order_relaxed)), static_cast<unsigned long long>(verification.stores.load(std::memory_order_relaxed)), static_cast<unsigned long long>(verification.concurrent.load(std::memory_order_relaxed)), static_cast<unsigned long long>(verification.worked.load(std::memory_order_relaxed)), static_cast<unsigned long long>(verification.misses.load(std::memory_order_relaxed)), moved.c_str(), alone.c_str());
}

void noteEpochProof(bool reused, bool verified, bool failed, bool stored = false, bool concurrent = false, bool worked = false) {
    if (!failed) (reused ? EpochProofCounts().resourceReuses : EpochProofCounts().resourceProofs).Add();
    if (!verified) return;
    auto& verification = exitVerification();
    if (failed) verification.failures.fetch_add(1, std::memory_order_relaxed);
    if (stored) verification.stores.fetch_add(1, std::memory_order_relaxed);
    if (concurrent) verification.concurrent.fetch_add(1, std::memory_order_relaxed);
    if (worked) verification.worked.fetch_add(1, std::memory_order_relaxed);
    if (reportDue(verification.checks.fetch_add(1, std::memory_order_relaxed) + 1u)) printExitVerification();
}

void noteExitMiss(const ShaderResources::ExitStamp& proved, const ShaderResources::ExitStamp& current, bool remapped, bool stalePlanes, bool copies, bool variants, ShaderResources::StampAge age) {
    const std::array<bool, ExitInputs.size()> moved{proved.epoch != current.epoch, proved.proof != current.proof, proved.pending != current.pending, proved.releases != current.releases, proved.unwatch != current.unwatch, proved.importSet != current.importSet, proved.allocations != current.allocations, remapped, proved.retired != current.retired, proved.surfaces != current.surfaces, stalePlanes, copies, variants};
    const bool alone = std::ranges::count(moved, true) == 1;
    if (exitMissesCounted()) {
        auto& misses = exitMisses();
        misses.misses.Add();
        misses.missed[static_cast<std::size_t>(age)].Add();
        if (alone && moved[1]) misses.proofAlone[static_cast<std::size_t>(age)].Add();
        for (std::size_t input = 0; input < moved.size(); ++input) {
            if (!moved[input]) continue;
            misses.moved[input].Add();
            if (alone) misses.alone[input].Add();
        }
    }
    if (!verifyingExits()) return;
    auto& verification = exitVerification();
    for (std::size_t input = 0; input < moved.size(); ++input) {
        if (!moved[input]) continue;
        verification.moved[input].fetch_add(1, std::memory_order_relaxed);
        if (alone) verification.alone[input].fetch_add(1, std::memory_order_relaxed);
    }
    if (reportDue(verification.misses.fetch_add(1, std::memory_order_relaxed) + 1u)) printExitVerification();
}

}

namespace {

constexpr std::size_t TableSpanElement = std::numeric_limits<std::size_t>::max();

bool IndexBroken(const char* part) {
    static const std::string broken = [] {
        const char* text = std::getenv("APS5_TABLE_INDEX_BREAK");
        return std::string(text != nullptr ? text : "");
    }();
    return !broken.empty() && broken.find(part) != std::string::npos;
}

}

void ShaderResources::subscribeIndex(std::span<const CompiledShader> shaders) {
    writeSubscription.reset();
    subscribedGeneration = 0;
    subscribedPendingSerial = 0;
    subscribedBlocks.clear();
    perElementTextures.clear();
    comparedTextures.clear();
    comparedTableSpans.clear();
    depthCopyTextures.clear();
    indexElements.assign(textures.size(), {});
    for (std::size_t i = 0; i < textures.size(); ++i) {
        if (textures[i] != nullptr && (textures[i]->IsDepthCopy() || textures[i]->HasReuseLookup())) depthCopyTextures.push_back(i);
    }
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    ranges.reserve(textures.size() + 4);
    for (std::size_t i = 0; i < textures.size(); ++i) {
        if (i >= validatedTextures.size()) {
            perElementTextures.push_back(i);
            continue;
        }
        const auto& surface = validatedTextures[i];
        const auto begin = surface.resource.baseAddress;
        const auto bytes = surface.bytes;
        if (!surface.valid || surface.depth || bytes == 0) {
            perElementTextures.push_back(i);
            continue;
        }
        if (!GuestMemory::Watched(begin, static_cast<std::size_t>(bytes))) {
            comparedTextures.push_back(i);
            continue;
        }
        if (surface.source != nullptr || surface.resource.dccAddress != 0) {
            perElementTextures.push_back(i);
            continue;
        }
        ranges.emplace_back(begin, begin + bytes);
        for (auto block = GuestMemory::WriteBlockOf(begin); block <= GuestMemory::WriteBlockOf(begin + bytes - 1); ++block) subscribedBlocks.emplace_back(block, i);
    }
    for (const auto& table : tableStages) {
        if (table.images == nullptr || table.map.size() < ShaderRecompiler::ImageTableAbi::HeaderWords) continue;
        const auto tables = table.map[ShaderRecompiler::ImageTableAbi::HeaderTableCount];
        for (std::uint32_t index = 0; index < tables; ++index) {
            const auto header = ShaderRecompiler::ImageTableAbi::TableHeader(index);
            if (static_cast<std::size_t>(header) + ShaderRecompiler::ImageTableAbi::TableWords > table.map.size()) break;
            const auto base = static_cast<std::uint64_t>(table.map[header + ShaderRecompiler::ImageTableAbi::TableBaseLow]) | (static_cast<std::uint64_t>(table.map[header + ShaderRecompiler::ImageTableAbi::TableBaseHigh]) << 32);
            const auto size = static_cast<std::uint64_t>(table.map[header + ShaderRecompiler::ImageTableAbi::TableSizeLow]) | (static_cast<std::uint64_t>(table.map[header + ShaderRecompiler::ImageTableAbi::TableSizeHigh]) << 32);
            if (base == 0 || size == 0 || size > (std::uint64_t{64} << 20) || size > std::numeric_limits<std::uint64_t>::max() - base) continue;
            if (GuestMemory::Watched(base, static_cast<std::size_t>(size))) {
                ranges.emplace_back(base, base + size);
                for (auto block = GuestMemory::WriteBlockOf(base); block <= GuestMemory::WriteBlockOf(base + size - 1); ++block) subscribedBlocks.emplace_back(block, TableSpanElement);
            } else if (GuestMemory::Accessible(reinterpret_cast<const void*>(base), static_cast<std::size_t>(size))) {
                std::vector<std::byte> copy(static_cast<std::size_t>(size));
                std::memcpy(copy.data(), reinterpret_cast<const void*>(base), copy.size());
                comparedTableSpans.emplace_back(base, std::move(copy));
            }
        }
    }
    std::sort(subscribedBlocks.begin(), subscribedBlocks.end());
    std::size_t textureIndex = 0;
    for (const auto& shader : shaders) {
        if (shader.program == nullptr) break;
        for (const auto& binding : shader.program->bindings) {
            if (binding.role != ShaderRecompiler::DescriptorRole::GuestImages || binding.kind != ShaderRecompiler::DescriptorKind::SampledImage) continue;
            const auto elementWords = binding.count != 0 ? binding.guestDescriptor.size() / binding.count : 0;
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * elementWords, elementWords);
                if (IsNullSampledTextureResource(words)) continue;
                if (textureIndex < indexElements.size() && words.size() <= 8) {
                    auto& entry = indexElements[textureIndex];
                    std::copy(words.begin(), words.end(), entry.words.begin());
                    entry.count = static_cast<std::uint32_t>(words.size());
                    entry.shape = binding.imageShape;
                    entry.depthCompare = !binding.imageDepthCompare.empty() && binding.imageDepthCompare.at(element);
                    entry.table = false;
                    entry.known = true;
                }
                ++textureIndex;
            }
        }
    }
    for (const auto& table : tableStages) {
        if (table.images == nullptr) continue;
        for (std::size_t element = 0; element < table.elementTextures.size(); ++element) {
            const auto index = table.elementTextures[element];
            if (index >= indexElements.size() || (element + 1) * 8u > table.images->guestDescriptor.size()) continue;
            if (element < table.representatives.size() && table.representatives[element] != NoRepresentative) {
                indexElements[index].variant = true;
                continue;
            }
            auto& entry = indexElements[index];
            const auto source = table.representatives.empty() || table.representatives[element] == NoRepresentative ? element : static_cast<std::size_t>(table.representatives[element]);
            const auto words = std::span<const std::uint32_t>(table.images->guestDescriptor).subspan(source * 8u, 8u);
            std::copy(words.begin(), words.end(), entry.words.begin());
            entry.count = 8;
            entry.shape = element < table.images->imageShapes.size() ? std::optional(table.images->imageShapes[element]) : std::nullopt;
            entry.depthCompare = element < table.images->imageDepthCompare.size() && table.images->imageDepthCompare[element];
            entry.table = true;
            entry.known = true;
        }
    }
    writeSubscription = GuestMemory::SubscribeWrites(ranges);
}

void ShaderResources::subscribeBuilt(std::span<const CompiledShader> shaders) {
    if (!reusable || !EpochRevalidate() || std::getenv("APS5_NO_FAST_REVALIDATE") != nullptr) return;
    subscribeIndex(shaders);
    if (writeSubscription == nullptr) return;
    const auto generation = GuestMemory::SubscriptionGeneration(*writeSubscription);
    std::vector<GuestMemory::UnchangedQuery> queries;
    queries.reserve(textures.size());
    std::size_t last = std::numeric_limits<std::size_t>::max();
    for (const auto& [block, element] : subscribedBlocks) {
        if (element == TableSpanElement || element == last) continue;
        last = element;
        const auto& surface = validatedTextures[element];
        if (surface.generation == 0) return;
        queries.push_back({surface.resource.baseAddress, static_cast<std::size_t>(surface.bytes), surface.generation});
    }
    if (!queries.empty() && !GuestMemory::UnchangedSinceAll(queries)) return;
    subscribedGeneration = generation;
    subscribedPendingSerial = 0;
}

void ShaderResources::noteIndexProof(std::uint64_t generation, std::uint64_t serialBefore) {
    if (writeSubscription == nullptr) return;
    subscribedGeneration = generation;
    subscribedPendingSerial = StorageTexture::PendingSerial() == serialBefore ? serialBefore : 0;
    GuestMemory::TrimSubscriptionBumps(*writeSubscription, generation);
}

bool ShaderResources::reresolveElements(const std::vector<std::size_t>& elements, std::vector<std::size_t>& replacedElements) {
    auto* recorder = Recorder::Active();
    if (elements.empty()) return true;
    if (recorder == nullptr) return false;
    if (indexImagePositions.empty()) {
        std::size_t position = 0;
        for (const auto& binding : bindings) {
            if (binding.flags != 0) {
                for (const auto index : binding.imageAllocations) {
                    if (index == std::numeric_limits<std::size_t>::max()) continue;
                    if (binding.layout.descriptorType != VK_DESCRIPTOR_TYPE_SAMPLER) indexImagePositions.push_back({index, position, true});
                    ++position;
                }
                continue;
            }
            if (bufferDescriptor(binding.layout.descriptorType)) continue;
            for (const auto index : binding.imageAllocations) {
                if (binding.layout.descriptorType == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE && index != std::numeric_limits<std::size_t>::max()) indexImagePositions.push_back({index, position, false});
                ++position;
            }
        }
        if (position != descriptorImages.size()) {
            indexImagePositions.clear();
            return false;
        }
        std::sort(indexImagePositions.begin(), indexImagePositions.end(), [](const ImagePosition& left, const ImagePosition& right) { return left.texture < right.texture; });
    }
    lookupLog().clear();
    BuildLookups lookups;
    std::vector<std::pair<std::size_t, std::shared_ptr<Texture>>> replaced;
    for (const auto i : elements) {
        if (i >= indexElements.size() || i >= textures.size() || !indexElements[i].known) return false;
        const auto& element = indexElements[i];
        std::array<std::uint32_t, 8> narrowed{};
        const auto words = firstLayerWords(std::span<const std::uint32_t>(element.words.data(), element.count), element.shape, narrowed, false);
        const auto resource = DecodeTextureResource(words);
        const VkImageViewType multisampleViewType = element.shape == ShaderRecompiler::DescriptorImageShape::Image2DMultisampleArray ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
        auto texture = element.table ? cachedTableTexture(context, words, resource, ViewComponents(resource), 0, element.depthCompare, multisampleViewType) : cachedTexture(context, words, resource, ViewComponents(resource), 0, element.depthCompare, multisampleViewType, false, false, i < textureGamma.size() && textureGamma[i] == 2u);
        if (texture == nullptr) return false;
        if (texture == textures[i]) continue;
        if (element.variant) {
            lookupLog().clear();
            return false;
        }
        replaced.emplace_back(i, std::move(texture));
    }
    if (!replaced.empty() && (!drawBuild || usesBda)) {
        lookupLog().clear();
        return false;
    }
    if (!replaced.empty()) {
        ++descriptorGeneration;
        baseDrawBindings.reset();
        baseBindingsGeneration = 0;
    }
    for (auto& [i, texture] : replaced) {
        replacedElements.push_back(i);
        recorder->Keep(textures[i]);
        recorder->Retain(textures[i]->SharedStorageSource());
        textures[i] = std::move(texture);
        depthCopyTextures.erase(std::remove(depthCopyTextures.begin(), depthCopyTextures.end(), i), depthCopyTextures.end());
        if (textures[i]->IsDepthCopy() || textures[i]->HasReuseLookup()) depthCopyTextures.insert(std::lower_bound(depthCopyTextures.begin(), depthCopyTextures.end(), i), i);
        const auto first = std::lower_bound(indexImagePositions.begin(), indexImagePositions.end(), i, [](const ImagePosition& entry, std::size_t texture) { return entry.texture < texture; });
        for (auto entry = first; entry != indexImagePositions.end() && entry->texture == i; ++entry) {
            const auto& current = textures[i];
            const auto view = textureGamma[i] ? current->SampledGammaView(textureFirstLayer[i], textureBaseLevel[i], textureGamma[i] == 1u) : entry->table ? (textureFirstLayer[i] ? current->FirstLayerView() : current->View()) : textureBaseLevel[i] ? current->BaseLevelView() : textureFirstLayer[i] ? current->FirstLayerView() : current->View();
            descriptorImages[entry->position] = {VK_NULL_HANDLE, view, current->Layout()};
        }
        ++drawSetBase;
        rebound = true;
        countIndex(IndexRebound);
    }
    const auto& log = lookupLog();
    for (const auto i : elements) {
        const auto found = std::find_if(log.rbegin(), log.rend(), [&](const LookupRecord& record) { return record.object == textures[i].get(); });
        if (found == log.rend() || found->clamped) {
            validatedTextures[i].valid = false;
            lookupLog().clear();
            return false;
        }
        validatedTextures[i] = {found->resource, found->bytes, found->keys, found->generation, 0, found->source, found->depth, true, found->committedGeneration, found->committed};
    }
    lookupLog().clear();
    return true;
}

ShaderResources::IndexOutcome ShaderResources::indexRevalidate(std::span<const CompiledShader> shaders, std::uint64_t serialBefore) {
    static_cast<void>(shaders);
    if (writeSubscription == nullptr || subscribedGeneration == 0) return IndexOutcome::Fallback;
    const bool profiled = BuildProfiled();
    const auto start = profiled ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const auto outcome = [&](IndexOutcome result) {
        countIndex(result == IndexOutcome::Accepted ? IndexAccepted : result == IndexOutcome::Partial ? IndexPartial : IndexFallback);
        if (!profiled) return result;
        Revalidations().indexNanoseconds.fetch_add(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count()), std::memory_order_relaxed);
        return result;
    };
    const auto fallback = [&] { return outcome(IndexOutcome::Fallback); };
    if (!variantKeySpansHold() || !variantWritesHold()) return fallback();
    if (depthSerialSeen != DepthSurfacesSerial()) return fallback();
    auto& subscription = *writeSubscription;
    for (const auto& [begin, end] : GuestMemory::SubscriptionSpans(subscription)) {
        if (!FlushDepthPlanes(begin, static_cast<std::size_t>(end - begin)).empty()) return fallback();
    }
    if (!GuestMemory::SweepSubscription(subscription)) return fallback();
    if ((subscribedPendingSerial == 0 || subscribedPendingSerial != serialBefore) && !IndexBroken("pending")) {
        thread_local std::vector<StorageTexture::PendingQuery>* regionsSlot = nullptr;
        auto& regions = ShaderRecompiler::ThreadOwned(regionsSlot);
        regions.clear();
        for (const auto& [begin, end] : GuestMemory::SubscriptionSpans(subscription)) regions.push_back({begin, end, nullptr, nullptr, false});
        if (!regions.empty()) {
            StorageTexture::ScanPending(regions);
            if (std::any_of(regions.begin(), regions.end(), [](const StorageTexture::PendingQuery& region) { return region.overlaps; })) return fallback();
        }
    }
    for (const auto& [address, bytes] : comparedTableSpans) {
        if (GuestMemory::CompareMapped(address, bytes) != GuestMemory::Compare::Equal) return fallback();
    }
    const auto generation = GuestMemory::SubscriptionGeneration(subscription);
    thread_local std::vector<std::size_t>* checkSlot = nullptr;
    auto& check = ShaderRecompiler::ThreadOwned(checkSlot);
    thread_local std::vector<std::size_t>* bumpedSlot = nullptr;
    auto& bumped = ShaderRecompiler::ThreadOwned(bumpedSlot);
    thread_local std::vector<std::size_t>* lookedSlot = nullptr;
    auto& looked = ShaderRecompiler::ThreadOwned(lookedSlot);
    thread_local std::vector<std::uint64_t>* blocksSlot = nullptr;
    auto& blocks = ShaderRecompiler::ThreadOwned(blocksSlot);
    thread_local std::vector<std::uint64_t>* lookupBlocksSlot = nullptr;
    auto& lookupBlocks = ShaderRecompiler::ThreadOwned(lookupBlocksSlot);
    check = perElementTextures;
    bumped.clear();
    looked.clear();
    const auto elementsOf = [&](const std::vector<std::uint64_t>& from, std::vector<std::size_t>& into) {
        for (const auto block : from) {
            auto entry = std::lower_bound(subscribedBlocks.begin(), subscribedBlocks.end(), std::pair<std::uint64_t, std::size_t>{block, 0});
            for (; entry != subscribedBlocks.end() && entry->first == block; ++entry) {
                if (entry->second == TableSpanElement) return false;
                into.push_back(entry->second);
            }
        }
        std::sort(into.begin(), into.end());
        into.erase(std::unique(into.begin(), into.end()), into.end());
        return true;
    };
    const bool partial = generation != subscribedGeneration;
    if (partial) {
        if (!GuestMemory::SubscriptionBumpsSince(subscription, subscribedGeneration, blocks, lookupBlocks)) return fallback();
        if (!elementsOf(blocks, bumped) || !elementsOf(lookupBlocks, looked)) return fallback();
        countIndex(IndexBumped, bumped.size());
        check.insert(check.end(), bumped.begin(), bumped.end());
        check.insert(check.end(), looked.begin(), looked.end());
        std::sort(check.begin(), check.end());
        check.erase(std::unique(check.begin(), check.end()), check.end());
    }
    thread_local std::vector<std::size_t>* replacedSlot = nullptr;
    auto& replaced = ShaderRecompiler::ThreadOwned(replacedSlot);
    replaced.clear();
    if (!looked.empty()) {
        countIndex(IndexLookedUp, looked.size());
        if (!reresolveElements(looked, replaced)) return fallback();
    }
    if (!comparedTextures.empty() && !IndexBroken("compared")) {
        countIndex(IndexCompared, comparedTextures.size());
        if (!reresolveElements(comparedTextures, replaced)) return fallback();
    }
    if (!variantWritesHold()) return fallback();
    if (!check.empty() || !storageTextures.empty()) {
        thread_local std::vector<PendingOverlap>* overlappingSlot = nullptr;
        auto& overlapping = ShaderRecompiler::ThreadOwned(overlappingSlot);
        FastFail reason = FastFail::Count;
        bool accepted = false;
        indexProof = true;
        struct Done {
            bool& flag;
            ~Done() { flag = false; }
        } done{indexProof};
        if (!fastRevalidate(serialBefore, {}, reason, overlapping, accepted, &check, true)) {
            if (!partial || bumped.empty() || reason != FastFail::Changed) return fallback();
            if (!reresolveElements(bumped, replaced)) return fallback();
            if (!fastRevalidate(serialBefore, {}, reason, overlapping, accepted, &check, true)) return fallback();
        }
    }
    auto proved = generation;
    if (!replaced.empty()) {
        std::sort(replaced.begin(), replaced.end());
        const auto now = GuestMemory::SubscriptionGeneration(subscription);
        thread_local std::vector<std::size_t>* absorbedSlot = nullptr;
        auto& absorbed = ShaderRecompiler::ThreadOwned(absorbedSlot);
        absorbed.clear();
        const auto own = [&](std::size_t element) { return std::binary_search(replaced.begin(), replaced.end(), element) && !textures[element]->Released(); };
        if (now != generation && GuestMemory::SubscriptionBumpsSince(subscription, generation, blocks, lookupBlocks) && blocks.empty() && elementsOf(lookupBlocks, absorbed) && std::all_of(absorbed.begin(), absorbed.end(), own)) proved = now;
    }
    noteIndexProof(proved, serialBefore);
    return outcome(partial || !replaced.empty() ? IndexOutcome::Partial : IndexOutcome::Accepted);
}

ShaderResources::ExitStamp ShaderResources::currentExitStamp() const {
    const bool imported = !directRegions.empty();
    return {GuestMemory::CollectEpoch(), GuestMemory::ProofSerial(), StorageTexture::PendingSerial(), textureReleases.load(std::memory_order_acquire), GuestMemory::UnwatchSerial(), imported ? HostImportSetGeneration() : 0, imported ? GuestAllocations::GuestAllocationsGeneration_nid_postfix() : 0, RetiredImportSerial(), DepthSurfacesSerial()};
}

template<typename Visit>
void ShaderResources::visitKeySpans(Visit&& visit) const {
    const auto imageKeys = [&](bool storage, std::size_t index, const StorageTexture& image, std::uint64_t dccAddress) {
        for (const auto& span : image.KeySpansServing(dccAddress)) {
            if (span.first != span.second) visit(storage, index, span);
        }
    };
    for (std::size_t index = 0; index < textures.size() && index < validatedTextures.size(); ++index) {
        if (textures[index] == nullptr) continue;
        const auto& surface = validatedTextures[index];
        if (surface.resource.dccAddress != 0) visit(false, index, std::pair<std::uint64_t, std::uint64_t>{surface.resource.dccAddress, surface.resource.dccAddress + DccKeyBytes(surface.bytes)});
        if (surface.source != nullptr) imageKeys(false, index, *surface.source, surface.resource.dccAddress);
    }
    for (std::size_t index = 0; index < storageTextures.size(); ++index) {
        if (storageTextures[index] != nullptr) imageKeys(true, index, *storageTextures[index], index < storageKeys.size() ? storageKeys[index].dccAddress : 0);
    }
}

void ShaderResources::recordFlushRanges() {
    flushRanges.clear();
    planesClean = 0;
    flushUnscoped = textures.size() > validatedTextures.size();
    for (const auto& region : directRegions) flushRanges.emplace_back(region.begin, region.end);
    for (std::size_t index = 0; index < textures.size() && index < validatedTextures.size(); ++index) {
        if (textures[index] == nullptr) continue;
        const auto& surface = validatedTextures[index];
        if (!surface.valid || (!surface.depth && surface.bytes == 0)) flushUnscoped = true;
        flushRanges.emplace_back(surface.resource.baseAddress, surface.resource.baseAddress + surface.bytes);
    }
    for (const auto& image : storageTextures) {
        if (image != nullptr) flushRanges.emplace_back(image->Descriptor().baseAddress, image->Descriptor().baseAddress + image->GuestBytes());
    }
    visitKeySpans([&](bool, std::size_t, const std::pair<std::uint64_t, std::uint64_t>& span) { flushRanges.push_back(span); });
    for (const auto& span : variantKeySpans) flushRanges.emplace_back(span.dccAddress, span.dccAddress + DccKeyBytes(span.bytes));
    if (writeSubscription == nullptr) return;
    for (const auto& span : GuestMemory::SubscriptionSpans(*writeSubscription)) flushRanges.push_back(span);
}

bool ShaderResources::stalePlanesRead() {
    if (!DepthPlanesStale()) return false;
    if (flushUnscoped) return true;
    const auto serial = StalePlanesSerial();
    if (serial == planesClean) return false;
    for (const auto& [begin, end] : flushRanges) {
        if (DepthPlanesStaleOver(begin, static_cast<std::size_t>(end - begin))) return true;
    }
    planesClean = serial;
    return false;
}

bool ShaderResources::imagesRemapped(std::uint64_t generation) {
    if (GuestAllocations::GuestAllocationsRetiring_nid_no_patch()) return true;
    if (generation == mappingsClean || !directRegions.empty()) return false;
    if (flushUnscoped) return true;
    struct ChangedTag {};
    auto& changed = ThreadScratch<std::vector<std::pair<std::uint64_t, std::uint64_t>>, ChangedTag>();
    changed.clear();
    std::uint64_t logged = 0;
    if (!GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(mappingsClean, changed, logged)) return true;
    for (const auto& [begin, end] : changed) {
        if (std::any_of(flushRanges.begin(), flushRanges.end(), [&](const auto& range) { return begin < range.second && range.first < end; })) return true;
    }
    mappingsClean = logged;
    return false;
}

std::string ShaderResources::rangeOwner(std::uint64_t address, std::uint64_t bytes) const {
    if (bytes == 0) return "no range";
    const auto end = address + bytes;
    const auto overlaps = [&](std::uint64_t begin, std::uint64_t stop) { return begin < end && address < stop; };
    std::string owner;
    const auto add = [&](const std::string& kind) { owner += (owner.empty() ? "" : ", ") + kind; };
    for (const auto& region : directRegions) {
        if (overlaps(region.begin, region.end)) {
            add("direct region");
            break;
        }
    }
    for (std::size_t index = 0; index < textures.size() && index < validatedTextures.size(); ++index) {
        const auto& surface = validatedTextures[index];
        if (textures[index] != nullptr && overlaps(surface.resource.baseAddress, surface.resource.baseAddress + surface.bytes)) add("texture surface " + std::to_string(index) + (surface.depth ? " (depth)" : ""));
    }
    for (const auto& image : storageTextures) {
        if (image != nullptr && overlaps(image->Descriptor().baseAddress, image->Descriptor().baseAddress + image->GuestBytes())) {
            add("storage image");
            break;
        }
    }
    std::optional<std::pair<bool, std::size_t>> keysNamed;
    visitKeySpans([&](bool storage, std::size_t index, const std::pair<std::uint64_t, std::uint64_t>& span) {
        if (!overlaps(span.first, span.second) || keysNamed == std::pair{storage, index}) return;
        keysNamed = std::pair{storage, index};
        add(std::string(storage ? "DCC keys of storage image " : "DCC keys of texture surface ") + std::to_string(index));
    });
    if (std::any_of(variantKeySpans.begin(), variantKeySpans.end(), [&](const VariantKeySpan& span) { return overlaps(span.dccAddress, span.dccAddress + DccKeyBytes(span.bytes)); })) add("DCC keys of a shared table variant");
    if (writeSubscription != nullptr) {
        for (const auto& [begin, stop] : GuestMemory::SubscriptionSpans(*writeSubscription)) {
            if (overlaps(begin, stop)) {
                add("subscription span");
                break;
            }
        }
    }
    for (const auto& range : describedRanges) {
        if (overlaps(range.address, range.address + range.bytes)) {
            add(range.imageTable ? "described image table" : "described range");
            break;
        }
    }
    if (owner.empty()) owner = "outside every range the set records";
    const bool recorded = std::any_of(flushRanges.begin(), flushRanges.end(), [&](const auto& range) { return overlaps(range.first, range.second); });
    if (!recorded && !flushUnscoped) owner += ", not checked for stale planes";
    if (DepthSurfaceAt(address)) owner += ", a depth surface";
    return owner;
}

void ShaderResources::reportVerifiedStore(std::uint64_t exitSerial, std::uint64_t startSerial, std::uint64_t endSerial, const GuestMemory::ProofBreakTrace& trace) const {
    auto& verification = exitVerification();
    if (verification.reported.fetch_add(1, std::memory_order_relaxed) >= 64u) return;
    std::string breaks;
    for (const auto& entry : trace.Breaks()) {
        char where[64];
        std::snprintf(where, sizeof(where), " at 0x%llx+0x%llx", static_cast<unsigned long long>(entry.address), static_cast<unsigned long long>(entry.bytes));
        breaks += (breaks.empty() ? "" : "; ") + std::string(GuestMemory::StoreSiteName(entry.site)) + (entry.bytes != 0 ? where : "") + " over " + rangeOwner(entry.address, entry.bytes);
    }
    std::fprintf(stderr, "[epoch-proofs] verify: the full proof behind a reused proof broke proofs %llu times (the serial moved %llu times since the exit, %llu before the full proof started): %s\n", static_cast<unsigned long long>(trace.Count()), static_cast<unsigned long long>(endSerial - exitSerial), static_cast<unsigned long long>(startSerial - exitSerial), breaks.c_str());
}

void ShaderResources::reportVerifiedWork(const ProofWorkTrace& work) const {
    auto& verification = exitVerification();
    if (verification.workReported.fetch_add(1, std::memory_order_relaxed) >= 64u) return;
    std::string images;
    for (const auto& image : storageTextures) {
        if (image == nullptr) continue;
        char text[64];
        std::snprintf(text, sizeof(text), "%s0x%llx+0x%llx", images.empty() ? "" : ", ", static_cast<unsigned long long>(image->Descriptor().baseAddress), static_cast<unsigned long long>(image->GuestBytes()));
        images += text;
    }
    std::fprintf(stderr, "[epoch-proofs] verify: the full proof behind a reused proof did work the exit skipped: %llu CPU write syncs, %llu storage image uploads (the set's storage images: %s; %zu sampled textures)\n", static_cast<unsigned long long>(work.Count(ProofWork::CpuWriteSync)), static_cast<unsigned long long>(work.Count(ProofWork::StorageUpload)), images.empty() ? "none" : images.c_str(), textures.size());
}

bool ShaderResources::Revalidate(std::span<const CompiledShader> shaders, ProofReport* report) {
    if (!registeredImageViewsCurrent(registeredImageViews)) {
        if (report != nullptr) *report = {ProofPath::Full, ProofFailure::Other};
        proved.epoch = 0;
        return false;
    }
    if (EpochProofs() && !perUseTextures) {
        static const bool noFastRevalidate = std::getenv("APS5_NO_FAST_REVALIDATE") != nullptr;
        const auto stamp = currentExitStamp();
        const auto mappings = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
        const bool remapped = proved.epoch != 0 && imagesRemapped(mappings);
        const bool stalePlanes = proved.epoch != 0 && stalePlanesRead();
        const bool unmoved = stamp.epoch != 0 && proved == stamp && !remapped && !stalePlanes && !noFastRevalidate && !(AuditEveryInterval() && TemplateAuditDue(lastFullWalk)) && !guestMemory.ResidentUseUnfinished();
        const bool variants = unmoved && !(variantWritesHold() && variantKeySpansHold());
        const bool matched = unmoved && !variants;
        const bool copies = matched && !refreshPerUseCopies();
        if (matched && !copies) {
            if (verifyingExits()) {
                const auto startSerial = GuestMemory::ProofSerial();
                GuestMemory::ProofBreakTrace trace;
                ProofWorkTrace work;
                const bool ok = revalidateFull(shaders, report);
                const auto endSerial = GuestMemory::ProofSerial();
                const bool stored = trace.Count() != 0;
                const bool worked = work.Total() != 0;
                if (stored) reportVerifiedStore(stamp.proof, startSerial, endSerial, trace);
                if (worked) reportVerifiedWork(work);
                noteEpochProof(true, true, !ok, stored, !stored && endSerial != stamp.proof, worked);
                return ok;
            }
            if (report != nullptr) *report = {ProofPath::Full, ProofFailure::None, false, true};
            noteEpochProof(true, false, false);
            return true;
        }
        const bool counted = exitMissesCounted();
        if (proved.epoch != 0 && !noFastRevalidate && (verifyingExits() || counted)) noteExitMiss(proved, stamp, remapped, stalePlanes, copies, variants, provedAge);
        std::optional<GuestMemory::ProofBreakTrace> trace;
        if (counted) trace.emplace();
        std::uint64_t flushBreaks = 0;
        const bool ok = revalidateFull(shaders, report, counted ? &flushBreaks : nullptr, counted ? &*trace : nullptr);
        noteEpochProof(false, false, !ok);
        proved = stamp;
        mappingsClean = mappings;
        recordFlushRanges();
        if (!ok || std::any_of(textures.begin(), textures.end(), [](const std::shared_ptr<Texture>& texture) { return texture != nullptr && texture->HasReuseLookup(); })) proved.epoch = 0;
        if (counted) {
            provedAge = stampAge(stamp, currentExitStamp(), flushBreaks, trace->Count());
            if (proved.epoch != 0) exitMisses().stored[static_cast<std::size_t>(provedAge)].Add();
        }
        return ok;
    }
    return revalidateFull(shaders, report);
}

bool ShaderResources::revalidateFull(std::span<const CompiledShader> shaders, ProofReport* report, std::uint64_t* flushBreaks, const GuestMemory::ProofBreakTrace* trace) {
    if (report != nullptr) *report = {ProofPath::Full, ProofFailure::Other};
    if (!reusable || shaders.empty()) return false;
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    const auto start = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const bool cpuWriters = !GuestMemory::WriteIndexEnabled() || AnyPendingCpuWrites(context);
    for (const auto& region : directRegions) {
        static_cast<void>(FlushDepthPlanes(region.begin, static_cast<std::size_t>(region.end - region.begin)));
        if (cpuWriters) CompletePendingCpuWrites(context, region.begin, static_cast<std::size_t>(region.end - region.begin));
    }
    for (const auto& range : describedRanges) {
        if (!range.imageTable) {
            MultisampleStoreClaims claims;
            if (range.storedWords) claimStoredMultisampleMemory(context, DecodeTextureResource(*range.storedWords), range.bytes, range.storedMip, range.storedFirstLayer, claims);
            PublishMultisampleColorUnderGpuRead_nid_no_patch(range.address, static_cast<std::size_t>(range.bytes));
            RequireNoMultisampleColorTarget(range.address, static_cast<std::size_t>(range.bytes), "a cached image access");
            claims.Commit();
        }
        if (!cpuWriters) continue;
        CompletePendingCpuWrites(context, range.address, static_cast<std::size_t>(range.bytes));
        if (range.dccAddress != 0) CompletePendingCpuWrites(context, range.dccAddress, DccKeyBytes(range.bytes));
    }
    for (const auto& image : storageTextures) {
        if (!cpuWriters) break;
        CompletePendingCpuWrites(context, image->Descriptor().baseAddress, static_cast<std::size_t>(image->GuestBytes()));
        if (image->Descriptor().dccAddress != 0) CompletePendingCpuWrites(context, image->Descriptor().dccAddress, DccKeyBytes(image->GuestBytes()));
    }
    for (const auto& span : variantKeySpans) {
        if (!cpuWriters) break;
        CompletePendingCpuWrites(context, span.dccAddress, DccKeyBytes(span.bytes));
    }
    if (flushBreaks != nullptr && trace != nullptr) *flushBreaks = trace->Count();
    // APS5_NO_FAST_REVALIDATE=1 always repeats the lookups.
    static const bool noFast = std::getenv("APS5_NO_FAST_REVALIDATE") != nullptr;
    const auto finish = [&](bool fast, bool ok, ProofFailure failure = ProofFailure::Other) {
        if (profile) countRevalidate(fast, ok, start);
        if (report != nullptr) report->failure = ok ? ProofFailure::None : failure;
        return ok;
    };
    // Loaded before any check (the memo rule of fastRevalidate): kept as the memo only when the
    // registry did not move through the whole proof, flushes of this call included.
    const auto serialBefore = StorageTexture::PendingSerial();
    // (1) Textures and storage images, from stamps when every element allows it (fastRevalidate),
    // else by the same lookups as the build (which refresh or replace them as guest memory changed):
    // they must hand back the very objects the set's views belong to. The build appended them stage
    // by stage, binding by binding, so the walk repeats that order.
    std::shared_ptr<Texture> walkMismatch;
    std::size_t walkMismatchAt = 0;
    struct WalkMismatch {
        const char* what = nullptr;
        std::size_t index = 0;
        bool storage = false;
    } mismatch;
    const auto fullWalk = [&](bool partial) {
        const auto walkDepthSerial = partial ? 0 : DepthSurfacesSerial();
        walkMismatch.reset();
        if (!partial) {
            lastFullWalk = std::chrono::steady_clock::now();
            walkImportGeneration = HostImportSetGeneration();
        }
        lookupLog().clear();
        mismatch = {};
        const auto miss = [&](const char* what, std::size_t index, bool storage = false) {
            mismatch = {what, index, storage};
            return false;
        };
        const auto skipped = [&](std::size_t index) { return partial && index < textures.size() && !textures[index]->RefreshedPerUse(); };
        BuildLookups lookups;
        std::size_t textureIndex = 0;
        std::size_t storageIndex = 0;
        for (const auto& shader : shaders) {
            if (shader.program == nullptr) return miss("a stage without a program at texture", textureIndex);
            for (const auto& binding : shader.program->bindings) {
                if (binding.role != ShaderRecompiler::DescriptorRole::GuestImages) continue;
                if (binding.kind == ShaderRecompiler::DescriptorKind::SampledImage) {
                    const auto elementWords = binding.count != 0 ? binding.guestDescriptor.size() / binding.count : 0;
                    for (std::uint32_t element = 0; element < binding.count; ++element) {
                        const auto raw = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * elementWords, elementWords);
                        std::array<std::uint32_t, 8> narrowed{};
                        const auto words = firstLayerWords(raw, binding.imageShape, narrowed, false);
                        if (IsNullSampledTextureResource(words)) continue;
                        if (skipped(textureIndex)) {
                            ++textureIndex;
                            continue;
                        }
                        const auto resource = DecodeTextureResource(words);
                        const VkComponentMapping components = ViewComponents(resource);
                        const VkImageViewType multisampleViewType = binding.imageShape == ShaderRecompiler::DescriptorImageShape::Image2DMultisampleArray ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
                        const bool depthCompare = !binding.imageDepthCompare.empty() && binding.imageDepthCompare.at(element);
                        if (textureIndex >= textures.size()) return miss("sampled texture", textureIndex);
                        if (auto got = cachedTexture(context, words, resource, components, 0, depthCompare, multisampleViewType, layerRowsBinding(binding.imageShape, resource, depthCompare), false, textureGamma.at(textureIndex) == 2u); got != textures[textureIndex]) {
                            walkMismatch = std::move(got);
                            walkMismatchAt = textureIndex;
                            return miss("sampled texture", textureIndex);
                        }
                        ++textureIndex;
                    }
                } else if (binding.kind == ShaderRecompiler::DescriptorKind::StorageImage) {
                    for (std::uint32_t element = 0; element < binding.count; ++element) {
                        const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * 8u, 8u);
                        if (IsNullTextureResource(words)) continue;
                        if (storageIndex >= storageTextures.size()) return miss("storage image past the build's", storageIndex, true);
                        if (partial) {
                            ++storageIndex;
                            continue;
                        }
                        std::shared_ptr<StorageTexture> expected;
                        if (SameAsPreviousStorageElement(binding, element) && StorageDedupeEnabled()) {
                            expected = storageTextures[storageIndex - 1];
                            if (storageWritten[storageIndex]) retireRepeatedStoredDepth(context, *expected, DecodeTextureResource(words), storageMips[storageIndex]);
                        } else {
                            const auto decoded = DecodeTextureResource(words);
                            const auto claim = storageWritten[storageIndex] ? OverwriteClaimFor(shaders, binding, element, decoded, storageMips[storageIndex], storageIndex < storageFirstLayer.size() && storageFirstLayer[storageIndex]) : std::nullopt;
                            const StorageTexture::OverwriteScope overwrite(claim ? &*claim : nullptr);
                            expected = cachedStorageTexture(context, words, decoded, storageMips[storageIndex], 0, storageWritten[storageIndex]);
                        }
                        if (expected != storageTextures[storageIndex]) return miss("storage image", storageIndex, true);
                        ++storageIndex;
                    }
                }
            }
        }
        const auto currentTableEntry = [&](const ShaderRecompiler::DescriptorBinding& images, std::uint32_t element) {
            if (textureIndex >= textures.size()) return false;
            const auto raw = std::span<const std::uint32_t>(images.guestDescriptor).subspan(static_cast<std::size_t>(element) * 8u, 8u);
            std::array<std::uint32_t, 8> narrowed{};
            const auto words = firstLayerWords(raw, images.imageShapes.at(element), narrowed, false);
            const auto resource = DecodeTextureResource(words);
            const VkImageViewType multisampleViewType = images.imageShapes.at(element) == ShaderRecompiler::DescriptorImageShape::Image2DMultisampleArray ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
            auto got = cachedTableTexture(context, words, resource, ViewComponents(resource), 0, images.imageDepthCompare.at(element), multisampleViewType);
            if (got == textures[textureIndex]) return true;
            walkMismatch = std::move(got);
            walkMismatchAt = textureIndex;
            return false;
        };
        for (const auto& table : tableStages) {
            if (table.elementTextures.empty()) continue;
            const auto* images = tableImages(shaders, table.stage);
            if (images == nullptr || images->count != table.elementTextures.size()) return miss("image table of another size at texture", textureIndex);
            if (!table.representatives.empty() && table.representatives != variantRepresentatives(context, *images, table.elementBase, context.imageTableCapacity)) return miss("image table variants at texture", textureIndex);
            std::vector<std::shared_ptr<Texture>> cached;
            if (auto reused = partial ? nullptr : TakeReusedTable(context.device, *images, GuestMemory::ThreadCollectEpoch()); reused != nullptr && TableCurrent(*reused) && CachedTableTextures(*reused, cached)) {
                if (reused->representatives != table.representatives) return false;
                logTableLookups(*reused, cached);
                auto next = cached.begin();
                bool same = true;
                for (std::uint32_t position = 0; same && position < images->count; ++position) {
                    const auto element = reused->order.empty() ? position : reused->order[position];
                    const auto& entry = reused->elements[element];
                    const auto index = table.elementTextures[element];
                    if (entry.rejected) {
                        same = index == std::numeric_limits<std::size_t>::max();
                        continue;
                    }
                    if (entry.substitute) continue;
                    if (entry.partner) {
                        if (index == std::numeric_limits<std::size_t>::max()) continue;
                        const auto partnerIndex = table.elementTextures[entry.representative];
                        const bool shared = partnerIndex != std::numeric_limits<std::size_t>::max() && textureIndex < textures.size() && textures[partnerIndex] == textures[textureIndex] && arrayViewTextures.contains(index);
                        same = index == textureIndex && (shared || currentTableEntry(*images, element));
                        ++textureIndex;
                        continue;
                    }
                    if (entry.live) {
                        if (index == std::numeric_limits<std::size_t>::max()) return miss("unresolved live image table entry at texture", textureIndex);
                        same = index == textureIndex && currentTableEntry(*images, element);
                        ++textureIndex;
                        continue;
                    }
                    const auto& texture = *next++;
                    if (index == std::numeric_limits<std::size_t>::max()) continue;
                    same = index == textureIndex && textureIndex < textures.size() && textures[textureIndex] == texture;
                    ++textureIndex;
                }
                if (!same) return miss("reused image table at texture", textureIndex);
                TextureCounts().tablesReused.fetch_add(1, std::memory_order_relaxed);
                RememberTable(std::move(reused));
                continue;
            }
            const bool hasArrayEntry = std::find(images->imageShapes.begin(), images->imageShapes.end(), ShaderRecompiler::DescriptorImageShape::Image2DArray) != images->imageShapes.end();
            const auto partners = images->count > 1 && hasArrayEntry ? arrayPartners(*images, table.elementBase, context.imageTableCapacity) : std::vector<std::uint32_t>{};
            std::vector<std::uint32_t> order;
            if (!partners.empty()) {
                order.reserve(images->count);
                for (std::uint32_t element = 0; element < images->count; ++element) {
                    if (partners[element] == NoRepresentative) order.push_back(element);
                }
                for (std::uint32_t element = 0; element < images->count; ++element) {
                    if (partners[element] != NoRepresentative) order.push_back(element);
                }
            }
            for (std::uint32_t position = 0; position < images->count; ++position) {
                const auto element = order.empty() ? position : order[position];
                if (table.elementTextures[element] == std::numeric_limits<std::size_t>::max()) continue;
                if (!table.representatives.empty() && table.representatives[element] != NoRepresentative) continue;
                if (skipped(textureIndex)) {
                    if (table.elementTextures[element] != textureIndex) return miss("image table element order at texture", textureIndex);
                    ++textureIndex;
                    continue;
                }
                if (!partners.empty() && partners[element] != NoRepresentative && textureIndex < textures.size() && table.elementTextures[element] == textureIndex) {
                    const auto partnerIndex = table.elementTextures[partners[element]];
                    if (partnerIndex != std::numeric_limits<std::size_t>::max() && textures[partnerIndex] == textures[textureIndex] && textures[textureIndex]->HasArrayView() && arrayViewTextures.contains(textureIndex)) {
                        ++textureIndex;
                        continue;
                    }
                }
                if (table.elementTextures[element] != textureIndex || !currentTableEntry(*images, element)) return miss("image table texture", textureIndex);
                ++textureIndex;
            }
        }
        if (textureIndex != textures.size()) return miss("texture count", textureIndex);
        if (storageIndex != storageTextures.size()) return miss("storage image count", storageIndex, true);
        if (!variantWritesHold()) return miss("variant write extent at texture", textureIndex);
        if (!partial) {
            std::vector<VariantKeySpan> provedSpans;
            for (auto span : variantKeySpans) {
                const auto keys = provedVariantKeys(span.dccAddress, span.bytes);
                if (span.requireSameKeys ? keys != span.keys : keys == DccKeys::Mixed || keys == DccKeys::Unreadable) return miss("variant DCC keys at texture", textureIndex);
                span.keys = keys;
                noteVariantKeySpan(provedSpans, span);
            }
            variantKeySpans = std::move(provedSpans);
        }
        // The walk proved every object current again: the records move to what it proved, or one
        // spurious stamp (a label sharing a 64 KiB block with a surface's edge) would keep this
        // object on the full walk for good.
        if (partial) {
            lookupLog().clear();
        } else {
            captureValidation(spaceReuse);
            depthSerialSeen = walkDepthSerial;
        }
        return true;
    };
    struct OverlappingTag {};
    auto& overlapping = ThreadScratch<std::vector<PendingOverlap>, OverlappingTag>();
    struct RefreshedTag {};
    auto& refreshed = ThreadScratch<std::vector<PendingOverlap>, RefreshedTag>();
    refreshed.clear();
    FastFail reason = FastFail::Count;
    bool accepted = false;
    const bool perUseFast = perUseTextures && PerUsePartialWalk();
    if (!noFast && perUseFast && !fullWalk(true)) {
        if (report != nullptr) report->path = ProofPath::Full;
        return finish(false, false);
    }
    bool indexProved = false;
    std::uint64_t indexBaseline = 0;
    if (!perUseTextures && GuestMemory::WriteIndexEnabled() && !noFast && EpochRevalidate()) {
        if (indexRevalidate(shaders, serialBefore) != IndexOutcome::Fallback) indexProved = true;
        else {
            if (writeSubscription == nullptr) subscribeIndex(shaders);
            if (writeSubscription != nullptr) indexBaseline = GuestMemory::SubscriptionGeneration(*writeSubscription);
        }
    }
    bool fast = indexProved || (!noFast && (!perUseTextures || perUseFast) && fastRevalidate(serialBefore, refreshed, reason, overlapping, accepted));
    if (perUseTextures && !perUseFast) reason = FastFail::PerUse;
    // T1 (design_cpu_final M3, rule RT1): a Pending failure whose overlapping images are foreign
    // to the surfaces is resolved by the own objects' refresh (what the walk's lookups would do to
    // them) and the fast proof run again, which is then authoritative (it accepts what stays
    // pending over the refreshed surfaces, see fastRevalidate); a fallback, or a second failure,
    // takes the full walk as before.
    bool ownRefreshed = false;
    if (!fast && !perUseTextures && !overlapping.empty()) {
        auto fallback = OwnRefreshFallback::Count;
        if (!OwnImageRefreshEnabled()) fallback = OwnRefreshFallback::Disabled;
        else {
            refreshed = overlapping;
            fallback = refreshOwnObjects(shaders, refreshed);
        }
        if (fallback == OwnRefreshFallback::Count) {
            fast = fastRevalidate(serialBefore, refreshed, reason, overlapping, accepted);
            if (fast) ownRefreshed = true;
            else fallback = OwnRefreshFallback::Rerun;
        }
        if (fallback != OwnRefreshFallback::Count) countOwnRefreshFallback(fallback);
    }
    if (fast && TemplateAuditDue(lastFullWalk) && (AuditEveryInterval() || (walkImportGeneration != HostImportSetGeneration() && ImportAuditAdmitted()))) {
        fast = false;
        ownRefreshed = false;
        reason = FastFail::Audit;
    }
    if (report != nullptr) {
        report->path = !fast ? ProofPath::Full : ownRefreshed ? ProofPath::OwnRefreshed : ProofPath::Fast;
        report->audited = !fast && reason == FastFail::Audit;
    }
    if (fast && perUseTextures) {
        if (VerifyProofs() && !fullWalk(false)) {
            const char* kind = mismatch.storage ? "storage" : mismatch.index < textures.size() && textures[mismatch.index]->RefreshedPerUse() ? "refreshed per use" : "not refreshed per use";
            std::fprintf(stderr, "[rescache] APS5_VERIFY_PROOFS: the per-use partial walk and the fast proof disagree with the full walk at %s %zu (%s) of %zu textures and %zu storage images\n", mismatch.what != nullptr ? mismatch.what : "an unnamed check", mismatch.index, kind, textures.size(), storageTextures.size());
            std::fflush(stderr);
            std::abort();
        }
        if (profile) Revalidations().perUsePartial.fetch_add(1, std::memory_order_relaxed);
    }
    if (!fast) {
        countFullWalk(reason);
        const auto walkStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        const bool walked = fullWalk(false);
        countFullWalkTime(reason, walkStart);
        if (!walked) {
            const auto failure = [&] {
                switch (reason) {
                    case FastFail::Pending: return ProofFailure::Pending;
                    case FastFail::Evicted: case FastFail::Replaced: return ProofFailure::Evicted;
                    case FastFail::Changed: return ProofFailure::Changed;
                    case FastFail::Keys: case FastFail::ClearedView: case FastFail::StorageKeys: return ProofFailure::Keys;
                    default: return ProofFailure::Other;
                }
            }();
            return finish(false, false, failure);
        }
    } else if (ownRefreshed || accepted) {
        if (profile && ownRefreshed) Revalidations().ownRefreshed.fetch_add(1, std::memory_order_relaxed);
        if (VerifyProofs()) {
            // The walk after the refresh, or beside a proof that accepted a foreign overlap, must
            // find every object in place and current: another object, or an upload (a moved
            // content version), is a decision the proof got wrong.
            struct VersionsTag {};
            auto& versions = ThreadScratch<std::vector<std::pair<const StorageTexture*, std::uint64_t>>, VersionsTag>();
            versions.clear();
            for (const auto& surface : validatedTextures) {
                if (surface.source != nullptr) versions.emplace_back(surface.source, surface.source->Version());
            }
            for (const auto& image : storageTextures) versions.emplace_back(image.get(), image->Version());
            struct WrittenTag {};
            auto& written = ThreadScratch<std::vector<std::uint64_t>, WrittenTag>();
            written.clear();
            for (const auto& entry : versions) written.push_back(GuestMemory::CollectWrites(entry.first->Descriptor().baseAddress, static_cast<std::size_t>(entry.first->GuestBytes())));
            const bool same = fullWalk(false);
            bool uploadedUnwritten = false;
            bool uploadedWritten = false;
            for (std::size_t k = 0; k < versions.size(); ++k) {
                if (versions[k].first->Version() == versions[k].second) continue;
                const auto address = versions[k].first->Descriptor().baseAddress;
                const auto bytes = static_cast<std::size_t>(versions[k].first->GuestBytes());
                if (written[k] != 0 && !GuestMemory::UnchangedSince(address, bytes, written[k])) uploadedWritten = true;
                else uploadedUnwritten = true;
            }
            const auto sameTexels = [&] {
                if (walkMismatch == nullptr || walkMismatchAt >= textures.size() || textures[walkMismatchAt] == nullptr) return false;
                const auto& viewed = walkMismatch->SharedStorageSource();
                return validatedTextures[walkMismatchAt].source == nullptr && textures[walkMismatchAt]->SharedStorageSource() == nullptr && viewed != nullptr && !viewed->Dirty();
            };
            if ((!same && !sameTexels()) || uploadedUnwritten) {
                std::fprintf(stderr, "[rescache] APS5_VERIFY_PROOFS: the T1 proof (%s) disagrees with the full walk (%s)\n", ownRefreshed ? "own-object refresh" : "accepted overlap", !same ? "another object" : "an upload");
                std::fflush(stderr);
                std::abort();
            }
            if (!same || uploadedWritten) {
                static std::array<std::atomic<std::uint64_t>, 2> tolerated{};
                const auto count = tolerated[!same ? 0 : 1].fetch_add(1, std::memory_order_relaxed) + 1;
                if (count <= 5 || (count & (count - 1)) == 0) std::fprintf(stderr, "[rescache] APS5_VERIFY_PROOFS: the full walk %s, the same texels as the proof's objects; %llu such walks\n", !same ? "views a storage image with no results pending where the proof keeps a snapshot" : "uploads memory the CPU wrote during the walk", static_cast<unsigned long long>(count));
            } else if (profile) {
                Revalidations().proofsVerified.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }
    // (2) The imported buffers the set reads in place: results of storage images pending in them go
    // to guest memory first (as an upload does), then each import must still be the one the set was
    // written against. This comes last because the lookups and flushes above can reconcile imports
    // themselves; nothing else touches them between here and the dispatch being recorded. Under the
    // epoch gate the flush runs only for regions one registry scan finds pending images over (none
    // while the serial is the memo's), and the serial loop only while the import table's identity
    // moved since the last proof (a retire bumps its epoch, a registry change its generation).
    const auto serialLoop = [&] {
        for (const auto& region : directRegions) {
            auto serial = HostImportSerial(context, region.begin, static_cast<std::size_t>(region.end - region.begin), true);
            if (serial == 0) serial = ImageMirrorSerial(context, region.begin, static_cast<std::size_t>(region.end - region.begin));
            if (serial != region.serial) return false;
            if (region.regionEnd != 0) {
                const auto committed = GuestMemory::DescribeCommitted(region.begin, static_cast<std::size_t>(region.regionEnd - region.begin));
                if (committed.ranges.size() != 1 || committed.ranges.front().first != region.begin || committed.ranges.front().second != region.committedEnd) return false;
            }
        }
        return true;
    };
    if (EpochRevalidate()) {
        if ((!directRegions.empty() || !guestMemory.Writes().empty()) && !(pendingSerialSeen != 0 && pendingSerialSeen == StorageTexture::PendingSerial())) {
            struct RegionsTag {};
            auto& regions = ThreadScratch<std::vector<StorageTexture::PendingQuery>, RegionsTag>();
            regions.clear();
            for (const auto& region : directRegions) regions.push_back({region.begin, region.end, nullptr, nullptr, false});
            for (const auto& [begin, end] : guestMemory.Writes()) regions.push_back({begin, end, nullptr, nullptr, false});
            StorageTexture::ScanPending(regions);
            // A region over a unit shadow's fresh results (a retile bumped the serial) is
            // published by the flush, as one over a pending image is stored.
            for (const auto& region : regions) {
                if (region.overlaps || AnyShadowedOverlaps(region.begin, static_cast<std::size_t>(region.end - region.begin))) StorageTexture::FlushPendingForGpuAccess(region.begin, static_cast<std::size_t>(region.end - region.begin), "imported buffer region");
            }
        }
        if (importsReconcilable ? HostImportsReconciledUnchanged(context, importsProof) : HostImportsUnchanged(context, importsProof)) {
            if (profile) Revalidations().importSkips.fetch_add(1, std::memory_order_relaxed);
        } else {
            if (!serialLoop()) return finish(fast, false, ProofFailure::Imports);
            importsProof = HostImportsIdentity(context);
        }
    } else {
        for (const auto& region : directRegions) StorageTexture::FlushPendingForGpuAccess(region.begin, static_cast<std::size_t>(region.end - region.begin), "imported buffer region");
        for (const auto& [begin, end] : guestMemory.Writes()) StorageTexture::FlushPendingForGpuAccess(begin, static_cast<std::size_t>(end - begin), "written buffer range");
        if (!serialLoop()) return finish(fast, false, ProofFailure::Imports);
    }
    // (3) Buffers staged in device memory (GuestBufferMemory::AllowDeviceStaging) are copied in
    // from their imports anew for this use, after the flushes above and before the work is
    // recorded; a failure to record leaves the object unusable for this dispatch, not the batch.
    if (!guestMemory.StagingDecisionsCurrent()) return finish(fast, false, ProofFailure::Changed);
    if (auto* recorder = Recorder::Active(); recorder != nullptr) {
        try {
            guestMemory.RecordStagingCopies(*recorder);
        } catch (const std::exception& error) {
            std::fprintf(stderr, "[resources] staging copies of a reused build failed: %s\n", error.what());
            return finish(fast, false);
        }
    }
    pendingSerialSeen = EpochRevalidate() && StorageTexture::PendingSerial() == serialBefore ? serialBefore : 0;
    if (indexBaseline != 0) {
        noteIndexProof(indexBaseline, serialBefore);
        for (auto& [address, copy] : comparedTableSpans) {
            if (GuestMemory::Accessible(reinterpret_cast<const void*>(address), copy.size())) std::memcpy(copy.data(), reinterpret_cast<const void*>(address), copy.size());
            else copy.clear();
        }
        comparedTableSpans.erase(std::remove_if(comparedTableSpans.begin(), comparedTableSpans.end(), [](const auto& span) { return span.second.empty(); }), comparedTableSpans.end());
    }
    if (!refreshPerUseCopies()) return finish(fast, false, ProofFailure::Changed);
    return finish(fast, true);
}

bool ShaderResources::refreshPerUseCopies() {
    if (writeSubscription != nullptr) {
        for (const auto index : depthCopyTextures) {
            if (textures[index]->HasReuseLookup()) {
                if (!textures[index]->ReuseLookupHolds()) return false;
            } else {
                textures[index]->RefreshDepthCopy();
            }
        }
        return true;
    }
    for (const auto& texture : textures) {
        if (texture == nullptr) continue;
        if (texture->HasReuseLookup()) {
            if (!texture->ReuseLookupHolds()) return false;
        } else if (texture->IsDepthCopy()) {
            texture->RefreshDepthCopy();
        }
    }
    return true;
}

namespace {

// APS5_PROFILE_DRAW: what makes content keys miss. On a miss the key is compared with the last key
// seen for the same shader variant(s) and the first differing word is charged to its binding's role
// (and to its index within the V# or T# element), printed as [rescache] every 10 s: it says whether
// V# bases of ring allocations, SRT words or image descriptors churn.
struct KeyMissWindow {
    std::uint64_t compared = 0;
    std::uint64_t noCandidate = 0;
    std::uint64_t unlabelled = 0;
    std::uint64_t identical = 0;
    std::array<std::uint64_t, static_cast<std::size_t>(ContentKeyComponent::Count)> differing{};
};

struct ChurnCounts {
    std::array<std::uint64_t, 8> roles{};
    std::array<std::uint64_t, 4> bufferWords{};
    std::array<std::uint64_t, 8> imageWords{};
    std::uint64_t firstSeen = 0;
    std::uint64_t sameKey = 0;
    std::uint64_t layout = 0;
    std::uint64_t drawWords = 0;
    KeyMissWindow window;
};

// Dispatch keys and draw keys are counted apart: what churns a draw's key decides the draw steps.
struct ChurnProfile {
    AgcDriver::Mutex mutex;
    std::unordered_map<std::uint64_t, ResourceCache::Key> lastByVariant;
    ChurnCounts dispatch;
    ChurnCounts draws;
    std::unordered_map<std::uint64_t, std::uint32_t> tracedByVariant;
    std::size_t tracedLines = 0;
    std::chrono::steady_clock::time_point lastReport = std::chrono::steady_clock::now();
};

constexpr std::size_t MaxTracedLines = 256;
constexpr std::uint32_t MaxTracedLinesPerVariant = 4;

const char* componentName(std::size_t component) {
    constexpr std::array<const char*, static_cast<std::size_t>(ContentKeyComponent::Count)> names{"layout", "V# word 0", "V# word 1", "V# word 2", "V# word 3", "image", "sampler", "shader-data", "other", "draw target/index"};
    return names[component];
}

void traceMiss(ChurnProfile& churn, bool draw, std::uint64_t variants, const ContentKeyDiff* parts);

ChurnProfile& Churn() {
    static ChurnProfile profile;
    return profile;
}

// Charges word `diff` of `key` to the binding of the ContentKey that starts at `at` (the layout of
// ShaderResources::ContentKey), moving `at` past that key; false when `diff` lies beyond it.
bool chargeShaderKey(ChurnCounts& profile, const ResourceCache::Key& key, std::size_t& at, std::size_t end, std::size_t diff) {
    if (at + 5 > end || diff < at + 5) {
        ++profile.layout;
        return true;
    }
    const bool dataWords = key[at] != 0;
    const auto bindings = key[at + 4];
    at += 5;
    for (std::uint32_t binding = 0; binding < bindings; ++binding) {
        if (at + 8 > end || diff < at + 8) {
            ++profile.layout;
            return true;
        }
        const auto kind = key[at];
        const auto role = key[at + 1];
        const auto descriptorWords = dataWords || !DataRole(static_cast<ShaderRecompiler::DescriptorRole>(role)) ? key[at + 7] : 0u;
        at += 8;
        if (diff < at + descriptorWords) {
            if (role < profile.roles.size()) ++profile.roles[role];
            const auto index = diff - at;
            if (role == static_cast<std::uint32_t>(ShaderRecompiler::DescriptorRole::GuestBuffers)) ++profile.bufferWords[index % 4];
            else if (role == static_cast<std::uint32_t>(ShaderRecompiler::DescriptorRole::GuestImages) && (kind == static_cast<std::uint32_t>(ShaderRecompiler::DescriptorKind::SampledImage) || kind == static_cast<std::uint32_t>(ShaderRecompiler::DescriptorKind::StorageImage))) ++profile.imageWords[index % 8];
            return true;
        }
        at += descriptorWords;
        for (int flags = 0; flags < 14; ++flags) {
            if (at >= end) {
                ++profile.layout;
                return true;
            }
            const auto words = 1 + (static_cast<std::size_t>(key[at]) + 31) / 32;
            if (diff < at + words) {
                ++profile.layout;
                return true;
            }
            at += words;
        }
        if (at >= end) {
            ++profile.layout;
            return true;
        }
        {
            const auto words = 1 + 2u * static_cast<std::size_t>(key[at]);
            if (diff < at + words) {
                ++profile.roles[static_cast<std::size_t>(ShaderRecompiler::DescriptorRole::GuestSamplers)];
                return true;
            }
            at += words;
        }
        if (at >= end) {
            ++profile.layout;
            return true;
        }
        {
            const auto words = 1 + static_cast<std::size_t>(key[at]);
            if (diff < at + words) {
                ++profile.roles[static_cast<std::size_t>(ShaderRecompiler::DescriptorRole::GuestImages)];
                return true;
            }
            at += words;
        }
        if (at >= end) {
            ++profile.layout;
            return true;
        }
        const auto extentCount = static_cast<std::size_t>(key[at]);
        if (extentCount >= end - at || diff <= at + extentCount) {
            ++profile.layout;
            return true;
        }
        at += 1u + extentCount;
    }
    return false;
}

}

std::shared_ptr<ShaderResources> ResourceCache::Find(const Key& key) {
    resourceCacheFinds.fetch_add(1, std::memory_order_relaxed);
    std::lock_guard lock(mutex);
    const auto found = index.find(key);
    if (found == index.end()) {
        noteReturn(key);
        noteMiss(key);
        return nullptr;
    }
    entries.splice(entries.begin(), entries, found->second);
    found->second->present = Recorder::Presents();
    noteUse(key);
    return found->second->second;
}

void ResourceCache::noteEvicted(const Key& key) {
    if (fixedCapacity) return;
    const auto hash = KeyHash{}(key);
    if (const auto found = evictedKeys.find(hash); found != evictedKeys.end()) evictedOrder.erase(found->second);
    evictedOrder.push_front(hash);
    evictedKeys[hash] = evictedOrder.begin();
    while (evictedOrder.size() > capacity) {
        evictedKeys.erase(evictedOrder.back());
        evictedOrder.pop_back();
    }
    if (++evictionsSinceCheck < capacity / 4u) return;
    const bool churning = returnsSinceCheck * 2u > evictionsSinceCheck;
    evictionsSinceCheck = 0;
    returnsSinceCheck = 0;
    if (!churning || capacity >= MaximumEntries) return;
    const auto previous = capacity;
    capacity = std::min(capacity * 2u, MaximumEntries);
    if (shrankLast) shrinkWindow = std::min(shrinkWindow * 2u, MaximumShrinkWindow);
    shrankLast = false;
    usedKeys.clear();
    usesSinceCheck = 0;
    std::fprintf(stderr, "[rescache] capacity %zu -> %zu entries: keys it evicted keep coming back\n", previous, capacity);
}

void ResourceCache::noteUse(const Key& key) {
    if (fixedCapacity || capacity <= baseEntries) return;
    usedKeys.insert(KeyHash{}(key));
    if (++usesSinceCheck < capacity * shrinkWindow) return;
    const auto used = usedKeys.size();
    const auto uses = usesSinceCheck;
    usedKeys.clear();
    usesSinceCheck = 0;
    if (used * 4u > capacity) return;
    const auto previous = capacity;
    capacity = std::max(capacity / 2u, baseEntries);
    shrankLast = true;
    evictionsSinceCheck = 0;
    returnsSinceCheck = 0;
    std::fprintf(stderr, "[rescache] capacity %zu -> %zu entries: %zu keys served the last %zu uses\n", previous, capacity, used, uses);
}

void ResourceCache::noteReturn(const Key& key) {
    if (fixedCapacity) return;
    const auto found = evictedKeys.find(KeyHash{}(key));
    if (found == evictedKeys.end()) return;
    evictedOrder.erase(found->second);
    evictedKeys.erase(found);
    ++returnsSinceCheck;
}

namespace {

void traceMiss(ChurnProfile& churn, bool draw, std::uint64_t variants, const ContentKeyDiff* parts) {
    if (churn.tracedLines >= MaxTracedLines || ++churn.tracedByVariant[variants] > MaxTracedLinesPerVariant) return;
    ++churn.tracedLines;
    std::string changed = parts == nullptr ? "first-seen" : "";
    for (std::size_t i = 0; parts != nullptr && i < parts->size(); ++i) {
        if (!(*parts)[i]) continue;
        if (!changed.empty()) changed += ", ";
        changed += componentName(i);
    }
    if (changed.empty()) changed = "no-component-change";
    const auto hashed = (variants ^ 0x9e3779b97f4a7c15ull) * 0xff51afd7ed558ccdull;
    AgcDriver::ProfilePrint_nid_no_patch("[keymiss] resource-content %s shader set %016llx: %s\n", draw ? "draw" : "dispatch", static_cast<unsigned long long>(hashed ^ (hashed >> 33u)), changed.c_str());
}

}

void ResourceCache::noteMiss(const Key& key) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    static const bool trace = std::getenv("APS5_TRACE_RESOURCE_KEY_MISSES") != nullptr;
    if ((!profile && !trace) || key.size() < 5) return;
    // The variant(s) the key belongs to: a compute key starts with the data-words flag, the stage
    // and its variant, a draw key with a marker, the device and its stages' keys (Draw.cpp
    // DrawResourceKey).
    const bool draw = key[0] == 0xffffffffu;
    std::uint64_t variants = 0;
    if (draw) {
        std::size_t at = 4;
        for (std::uint32_t stage = 0; stage < key[3] && at + 4 < key.size(); ++stage) {
            variants = variants * 1000003ull ^ (key[at + 3] | (static_cast<std::uint64_t>(key[at + 4]) << 32u));
            at += 1 + key[at];
        }
    } else {
        variants = key[2] | (static_cast<std::uint64_t>(key[3]) << 32u);
    }
    auto& churn = Churn();
    std::lock_guard lock(churn.mutex);
    auto& counts = draw ? churn.draws : churn.dispatch;
    const auto found = churn.lastByVariant.find(variants);
    if (found == churn.lastByVariant.end()) {
        ++counts.firstSeen;
        ++counts.window.noCandidate;
        if (trace) traceMiss(churn, draw, variants, nullptr);
        churn.lastByVariant.emplace(variants, key);
    } else {
        const auto& previous = found->second;
        const auto common = std::min(key.size(), previous.size());
        std::size_t diff = 0;
        while (diff < common && key[diff] == previous[diff]) ++diff;
        if (diff == common && key.size() == previous.size()) {
            ++counts.sameKey;
        } else if (draw) {
            std::size_t at = 4;
            bool charged = diff < at;
            if (charged) ++counts.layout;
            for (std::uint32_t stage = 0; stage < key[3] && at < key.size() && !charged; ++stage) {
                const auto end = std::min(key.size(), at + 1 + static_cast<std::size_t>(key[at]));
                if (diff == at) {
                    ++counts.layout;
                    charged = true;
                } else if (diff < end) {
                    ++at;
                    if (!chargeShaderKey(counts, key, at, end, diff)) ++counts.layout;
                    charged = true;
                }
                at = end;
            }
            if (!charged) ++counts.drawWords;
        } else {
            std::size_t at = 0;
            if (!chargeShaderKey(counts, key, at, key.size(), diff)) ++counts.layout;
        }
        if (trace) {
            ContentKeyDiff parts;
            ++counts.window.compared;
            if (!ShaderResources::DiffContentKeys(previous, key, draw, parts)) ++counts.window.unlabelled;
            bool anyPart = false;
            for (std::size_t i = 0; i < parts.size(); ++i) {
                if (!parts[i]) continue;
                ++counts.window.differing[i];
                anyPart = true;
            }
            if (!anyPart) ++counts.window.identical;
            traceMiss(churn, draw, variants, &parts);
        }
        found->second = key;
    }
    const auto now = std::chrono::steady_clock::now();
    if (now - churn.lastReport < std::chrono::seconds(10)) return;
    churn.lastReport = now;
    const auto report = [](const char* what, const ChurnCounts& churn) {
        std::string line = std::string("[rescache] miss churn (") + what + "), first differing word by role:";
        char item[256];
        for (std::size_t role = 0; role < churn.roles.size(); ++role) {
            if (churn.roles[role] == 0) continue;
            std::snprintf(item, sizeof(item), " %s %llu", roleName(static_cast<ShaderRecompiler::DescriptorRole>(role)), static_cast<unsigned long long>(churn.roles[role]));
            line += item;
            if (role == static_cast<std::size_t>(ShaderRecompiler::DescriptorRole::GuestBuffers)) {
                std::snprintf(item, sizeof(item), " (V# word %llu/%llu/%llu/%llu)", static_cast<unsigned long long>(churn.bufferWords[0]), static_cast<unsigned long long>(churn.bufferWords[1]), static_cast<unsigned long long>(churn.bufferWords[2]), static_cast<unsigned long long>(churn.bufferWords[3]));
                line += item;
            } else if (role == static_cast<std::size_t>(ShaderRecompiler::DescriptorRole::GuestImages)) {
                std::snprintf(item, sizeof(item), " (T# word %llu/%llu/%llu/%llu/%llu/%llu/%llu/%llu)", static_cast<unsigned long long>(churn.imageWords[0]), static_cast<unsigned long long>(churn.imageWords[1]), static_cast<unsigned long long>(churn.imageWords[2]), static_cast<unsigned long long>(churn.imageWords[3]), static_cast<unsigned long long>(churn.imageWords[4]), static_cast<unsigned long long>(churn.imageWords[5]), static_cast<unsigned long long>(churn.imageWords[6]), static_cast<unsigned long long>(churn.imageWords[7]));
                line += item;
            }
        }
        std::snprintf(item, sizeof(item), "; layout %llu, draw target/index %llu, same key %llu (not inserted or evicted), first seen %llu", static_cast<unsigned long long>(churn.layout), static_cast<unsigned long long>(churn.drawWords), static_cast<unsigned long long>(churn.sameKey), static_cast<unsigned long long>(churn.firstSeen));
        line += item;
        AgcDriver::ProfilePrint_nid_no_patch("%s\n", line.c_str());
    };
    if (profile) {
        report("dispatch", churn.dispatch);
        report("draws", churn.draws);
    }
    const auto keyMiss = [](const char* what, KeyMissWindow& window) {
        const auto count = [](std::uint64_t value) { return static_cast<unsigned long long>(value); };
        const auto part = [&](ContentKeyComponent component) { return count(window.differing[static_cast<std::size_t>(component)]); };
        AgcDriver::ProfilePrint_nid_no_patch("[keymiss] resource-content %s (10 s): misses %llu; differing: layout %llu, V# word0 %llu, V# word1 %llu, V# word2 %llu, V# word3 %llu, image %llu, sampler %llu, shader-data %llu, other %llu, draw target/index %llu; no-candidate %llu; identical %llu; not comparable %llu\n", what, count(window.compared + window.noCandidate), part(ContentKeyComponent::Layout), part(ContentKeyComponent::BufferWord0), part(ContentKeyComponent::BufferWord1), part(ContentKeyComponent::BufferWord2), part(ContentKeyComponent::BufferWord3), part(ContentKeyComponent::Image), part(ContentKeyComponent::Sampler), part(ContentKeyComponent::ShaderData), part(ContentKeyComponent::Other), part(ContentKeyComponent::DrawTarget), count(window.noCandidate), count(window.identical), count(window.unlabelled));
        window = KeyMissWindow{};
    };
    if (trace) {
        keyMiss("dispatch", churn.dispatch.window);
        keyMiss("draw", churn.draws.window);
    }
}

void ResourceCache::Insert(const Key& key, std::shared_ptr<ShaderResources> resources, std::vector<std::shared_ptr<ShaderResources>>* evicted) {
    std::lock_guard lock(mutex);
    dropReleasedTextures(evicted);
    if (!resources->HasCachedStorageImages() || resources->HoldsReleasedTexture()) return;
    if (const auto found = index.find(key); found != index.end()) {
        if (evicted != nullptr) evicted->push_back(std::move(found->second->second));
        entries.erase(found->second);
        index.erase(found);
    }
    entries.push_front(Entry{key, std::move(resources), Recorder::Presents()});
    index.emplace(key, entries.begin());
    if (capacity == 0) {
        const char* value = std::getenv("APS5_RESOURCE_CACHE_ENTRIES");
        const auto parsed = value ? std::strtoull(value, nullptr, 10) : 0ull;
        fixedCapacity = parsed != 0;
        capacity = fixedCapacity ? static_cast<std::size_t>(parsed) : baseEntries;
    }
    noteUse(key);
    while (entries.size() > capacity) {
        noteEvicted(entries.back().first);
        if (evicted != nullptr) evicted->push_back(std::move(entries.back().second));
        index.erase(entries.back().first);
        entries.pop_back();
    }
    if (entries.front().second->TableElements() == 0) return;
    std::uint64_t tables = 0;
    for (const auto& entry : entries) tables += entry.second->TableElements();
    for (auto it = std::prev(entries.end()); tables > TableElementBudget() && it != entries.begin();) {
        const auto elements = it->second->TableElements();
        if (elements == 0) {
            --it;
            continue;
        }
        tables -= elements;
        if (evicted != nullptr) evicted->push_back(std::move(it->second));
        index.erase(it->first);
        it = std::prev(entries.erase(it));
    }
}

void ResourceCache::Remove(const Key& key, const ShaderResources* object) {
    std::lock_guard lock(mutex);
    if (object != nullptr) {
        const auto found = index.find(key);
        if (found == index.end() || found->second->second.get() != object) return;
    }
    erase(key);
}

void ResourceCache::DropReleasedTextures(std::vector<std::shared_ptr<ShaderResources>>* evicted) {
    std::lock_guard lock(mutex);
    dropReleasedTextures(evicted);
}

bool ResourceCache::TryDropReleasedTextures(std::vector<std::shared_ptr<ShaderResources>>* evicted) {
    std::unique_lock lock(mutex, std::try_to_lock);
    if (!lock.owns_lock()) return false;
    dropReleasedTextures(evicted);
    return true;
}

void ResourceCache::RemoveImage(const StorageTexture* image, std::vector<std::shared_ptr<ShaderResources>>* evicted) {
    std::lock_guard lock(mutex);
    removeImage(image, evicted);
}

bool ResourceCache::TryRemoveImage(const StorageTexture* image, std::vector<std::shared_ptr<ShaderResources>>* evicted) {
    std::unique_lock lock(mutex, std::try_to_lock);
    if (!lock.owns_lock()) return false;
    removeImage(image, evicted);
    return true;
}

bool ResourceCache::TryNoteReaders(std::unordered_map<const StorageTexture*, ShaderResources::ImageReaders>& images) const {
    std::unique_lock lock(mutex, std::try_to_lock);
    if (!lock.owns_lock()) return false;
    for (const auto& entry : entries) entry.second->NoteReadImages(images, entry.second.use_count() == 1);
    return true;
}

bool ResourceCache::TryRemoveUnusedImage(const StorageTexture* image, std::vector<std::shared_ptr<ShaderResources>>& evicted) {
    std::unique_lock lock(mutex, std::try_to_lock);
    if (!lock.owns_lock()) return false;
    removeImage(image, &evicted, true);
    return true;
}

bool ResourceCache::TryDropSampled(std::size_t maxEntries, std::vector<std::shared_ptr<ShaderResources>>& evicted, bool keepRecent) {
    std::unique_lock lock(mutex, std::try_to_lock);
    if (!lock.owns_lock()) return false;
    const auto present = keepRecent ? Recorder::Presents() : 0u;
    for (auto it = entries.end(); it != entries.begin() && evicted.size() < maxEntries;) {
        --it;
        if (it->second->SampledTextures().empty()) continue;
        if (present != 0 && it->present + 1u >= present) continue;
        evicted.push_back(std::move(it->second));
        index.erase(it->first);
        it = entries.erase(it);
    }
    return true;
}

void ResourceCache::removeImage(const StorageTexture* image, std::vector<std::shared_ptr<ShaderResources>>* evicted, bool unusedOnly) {
    for (auto it = entries.begin(); it != entries.end();) {
        if ((unusedOnly && it->second.use_count() != 1) || !it->second->ReadsImage(image)) {
            ++it;
            continue;
        }
        if (evicted != nullptr) evicted->push_back(std::move(it->second));
        index.erase(it->first);
        it = entries.erase(it);
    }
}

void ResourceCache::dropReleasedTextures(std::vector<std::shared_ptr<ShaderResources>>* evicted) {
    if (!TexturesReleased().exchange(false, std::memory_order_acq_rel)) return;
    for (auto it = entries.begin(); it != entries.end();) {
        if (!it->second->HoldsReleasedTexture()) {
            ++it;
            continue;
        }
        if (evicted != nullptr) evicted->push_back(std::move(it->second));
        index.erase(it->first);
        it = entries.erase(it);
    }
}

bool ResourceCache::Touch(const Key& key) {
    resourceCacheTouches.fetch_add(1, std::memory_order_relaxed);
    std::lock_guard lock(mutex);
    const auto found = index.find(key);
    if (found == index.end()) return false;
    entries.splice(entries.begin(), entries, found->second);
    found->second->present = Recorder::Presents();
    noteUse(key);
    return true;
}

std::uint64_t ResourceCache::Finds() {
    return resourceCacheFinds.load(std::memory_order_relaxed);
}

std::uint64_t ResourceCache::Touches() {
    return resourceCacheTouches.load(std::memory_order_relaxed);
}

void ResourceCache::Clear() {
    std::lock_guard lock(mutex);
    index.clear();
    entries.clear();
    evictedKeys.clear();
    evictedOrder.clear();
    evictionsSinceCheck = 0;
    returnsSinceCheck = 0;
    usedKeys.clear();
    usesSinceCheck = 0;
    shrinkWindow = baseShrinkWindow;
    shrankLast = false;
    if (!fixedCapacity) capacity = 0;
}

void ResourceCache::SetBase(std::size_t entries, std::size_t window) {
    std::lock_guard lock(mutex);
    baseEntries = entries;
    baseShrinkWindow = window;
}

std::size_t ResourceCache::Size() const {
    std::lock_guard lock(mutex);
    return entries.size();
}

std::size_t ResourceCache::Capacity() const {
    std::lock_guard lock(mutex);
    return capacity == 0 ? baseEntries : capacity;
}

std::uint64_t ResourceCache::TableElementBudget() {
    static const std::uint64_t elements = [] {
        const char* value = std::getenv("APS5_RESOURCE_CACHE_TABLE_ELEMENTS");
        const auto parsed = value ? std::strtoull(value, nullptr, 10) : 1048576ull;
        return static_cast<std::uint64_t>(parsed != 0 ? parsed : 1048576ull);
    }();
    return elements;
}

std::uint64_t ResourceCache::TableElements() const {
    std::lock_guard lock(mutex);
    std::uint64_t tables = 0;
    for (const auto& entry : entries) tables += entry.second->TableElements();
    return tables;
}

void ResourceCache::erase(const Key& key) {
    const auto found = index.find(key);
    if (found == index.end()) return;
    entries.erase(found->second);
    index.erase(found);
}

ResourceCache& SharedResourceCache() {
    static auto* cache = new ResourceCache();
    return *cache;
}

namespace {
std::size_t KeptSets() {
    static const std::size_t count = [] {
        const char* text = std::getenv("APS5_KEPT_DESCRIPTOR_SETS");
        return text != nullptr ? static_cast<std::size_t>(std::min(std::strtoull(text, nullptr, 10), 65536ull)) : std::size_t{8};
    }();
    return count;
}

std::size_t RecycledSets() {
    static const std::size_t count = [] {
        const char* text = std::getenv("APS5_DESCRIPTOR_RECYCLE_SETS");
        return text != nullptr ? static_cast<std::size_t>(std::min(std::strtoull(text, nullptr, 10), 1ull << 20u)) : std::size_t{4096};
    }();
    return count;
}

}

DescriptorCache::DescriptorCache(const Context& context) : context(context), destroyLayout(context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")), destroyPool(context.Function<PFN_vkDestroyDescriptorPool>("vkDestroyDescriptorPool")), resetPool(context.Function<PFN_vkResetDescriptorPool>("vkResetDescriptorPool")), freeDescriptorSets(context.individuallyFreeDescriptorSets ? context.Function<PFN_vkFreeDescriptorSets>("vkFreeDescriptorSets") : nullptr) {
    kept.reserve(KeptSets() + 1u);
}

DescriptorCache::~DescriptorCache() {
    for (const auto& pool : pools) destroyPool(context.device, pool.handle, nullptr);
    for (const auto& pool : updateAfterBindPools) destroyPool(context.device, pool.handle, nullptr);
    for (const auto pool : dedicated) destroyPool(context.device, pool, nullptr);
    for (const auto& set : kept) destroyPool(context.device, set.pool, nullptr);
    for (const auto& [key, layout] : layouts) destroyLayout(context.device, layout, nullptr);
}

VkDescriptorSetLayout DescriptorCache::Layout(std::span<const std::uint32_t> key, std::span<const VkDescriptorSetLayoutBinding> bindings, bool updateAfterBind, std::span<const VkDescriptorBindingFlags> flags) {
    std::vector<VkDescriptorBindingFlags> defaults;
    if (flags.empty()) {
        for (const auto& binding : bindings) defaults.push_back(updateAfterBind && context.storageBufferUpdateAfterBind && binding.descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER ? VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT : 0);
        flags = defaults;
    }
    Require(flags.size() == bindings.size(), "descriptor binding flag count differs from layout");
    std::lock_guard lock(mutex);
    std::vector<std::uint32_t> keyCopy(key.begin(), key.end());
    keyCopy.push_back(static_cast<std::uint32_t>(flags.size()));
    keyCopy.insert(keyCopy.end(), flags.begin(), flags.end());
    if (const auto found = layouts.find(keyCopy); found != layouts.end()) {
        ++stats.layoutHits;
        return found->second;
    }
    ValidateDescriptorLayout(context, bindings, updateAfterBind);
    ++stats.layoutMisses;
    const auto layout = CreateSetLayout(context, bindings, updateAfterBind, flags);
    try {
        layoutFlags.emplace(layout, std::vector<VkDescriptorBindingFlags>(flags.begin(), flags.end()));
        layouts.emplace(std::move(keyCopy), layout);
    } catch (...) {
        layoutFlags.erase(layout);
        destroyLayout(context.device, layout, nullptr);
        throw;
    }
    return layout;
}

std::optional<std::vector<VkDescriptorBindingFlags>> DescriptorCache::BindingFlags(VkDescriptorSetLayout layout) const {
    std::lock_guard lock(mutex);
    const auto found = layoutFlags.find(layout);
    if (found == layoutFlags.end()) return std::nullopt;
    return found->second;
}

namespace {
std::uint32_t SetDescriptorLimit(const Context& context, VkDescriptorType type, bool updateAfterBind) {
    const auto& limits = context.limits;
    const auto& indexed = context.descriptorIndexingLimits;
    const auto pooled = [updateAfterBind](std::uint32_t regular, std::uint32_t inPool) {
        return updateAfterBind ? UpdateAfterBindPoolLimit(regular, inPool) : regular;
    };
    switch (type) {
        case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER: return context.storageBufferUpdateAfterBind ? pooled(limits.maxDescriptorSetStorageBuffers, indexed.maxDescriptorSetUpdateAfterBindStorageBuffers) : limits.maxDescriptorSetStorageBuffers;
        case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC: return limits.maxDescriptorSetStorageBuffersDynamic;
        case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE: return pooled(limits.maxDescriptorSetSampledImages, indexed.maxDescriptorSetUpdateAfterBindSampledImages);
        case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE: return pooled(limits.maxDescriptorSetStorageImages, indexed.maxDescriptorSetUpdateAfterBindStorageImages);
        case VK_DESCRIPTOR_TYPE_SAMPLER: return pooled(limits.maxDescriptorSetSamplers, indexed.maxDescriptorSetUpdateAfterBindSamplers);
        default: throw std::runtime_error("AGC graphics: descriptor set uses an unsupported descriptor type " + std::to_string(type));
    }
}

// What one chain pool holds; a set needing more of any type gets a dedicated pool.
constexpr std::uint32_t ChainPoolSets = 1024;
constexpr std::array<VkDescriptorPoolSize, 5> ChainPoolSizes{{{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4096}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 4096}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1024}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1024}, {VK_DESCRIPTOR_TYPE_SAMPLER, 512}}};
constexpr std::array<VkDescriptorPoolSize, 5> ChainPoolCreateSizes{{{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4096 + 2}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 4096}, {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1024}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1024}, {VK_DESCRIPTOR_TYPE_SAMPLER, 512}}};
}

DescriptorCache::SetAllocation DescriptorCache::Allocate(VkDescriptorSetLayout layout, std::span<const VkDescriptorPoolSize> sizes, bool updateAfterBind, std::optional<std::uint32_t> variableCount) {
    bool fits = true;
    for (const auto& size : sizes) {
        const auto limit = SetDescriptorLimit(context, size.type, updateAfterBind);
        Require(size.descriptorCount <= limit, "descriptor set exceeds the device's per-set descriptor limit");
        const auto capacity = std::find_if(ChainPoolSizes.begin(), ChainPoolSizes.end(), [&](const auto& item) { return item.type == size.type; });
        if (capacity == ChainPoolSizes.end() || size.descriptorCount > capacity->descriptorCount) fits = false;
    }
    std::lock_guard lock(mutex);
    const auto allocate = context.Resolved(&DeviceFunctions::allocateDescriptorSets, "vkAllocateDescriptorSets");
    const std::uint32_t variable = variableCount.value_or(0u);
    VkDescriptorSetVariableDescriptorCountAllocateInfoEXT variableInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO_EXT};
    variableInfo.descriptorSetCount = 1;
    variableInfo.pDescriptorCounts = &variable;
    VkDescriptorSetAllocateInfo allocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocation.pNext = variableCount.has_value() ? &variableInfo : nullptr;
    allocation.descriptorSetCount = 1;
    allocation.pSetLayouts = &layout;
    const auto reusable = [&](const SetAllocation& set) {
        return set.layout == layout && set.updateAfterBind == updateAfterBind && set.variableCount == variableCount && std::equal(set.sizes.begin(), set.sizes.end(), sizes.begin(), sizes.end(), [](const VkDescriptorPoolSize& a, const VkDescriptorPoolSize& b) { return a.type == b.type && a.descriptorCount == b.descriptorCount; });
    };
    const auto allocateDedicated = [&]() -> SetAllocation {
        const auto same = std::find_if(kept.begin(), kept.end(), reusable);
        if (same != kept.end()) {
            dedicated.insert(same->pool);
            auto reused = std::move(*same);
            kept.erase(same);
            ++stats.reusedSets;
            ++stats.sets;
            return reused;
        }
        const auto pool = CreateSetPool(context, sizes, updateAfterBind);
        allocation.descriptorPool = pool;
        VkDescriptorSet set = VK_NULL_HANDLE;
        const auto result = allocate(context.device, &allocation, &set);
        if (result != VK_SUCCESS) {
            destroyPool(context.device, pool, nullptr);
            Check(result, "vkAllocateDescriptorSets");
        }
        SetAllocation created;
        try {
            created = {set, pool, 0, updateAfterBind, layout, std::vector<VkDescriptorPoolSize>(sizes.begin(), sizes.end()), variableCount, {}};
            dedicated.insert(pool);
        } catch (...) {
            destroyPool(context.device, pool, nullptr);
            throw;
        }
        ++stats.dedicatedPools;
        ++stats.sets;
        return created;
    };
    if (!fits) return allocateDedicated();
    auto& chain = updateAfterBind ? updateAfterBindPools : pools;
    for (std::size_t index = chain.size(); index != 0; --index) {
        auto& pool = chain[index - 1];
        if (pool.exhausted) continue;
        allocation.descriptorPool = pool.handle;
        VkDescriptorSet set = VK_NULL_HANDLE;
        const auto result = allocate(context.device, &allocation, &set);
        if (result == VK_SUCCESS) {
            ++stats.sets;
            ++pool.liveSets;
            return {set, pool.handle, index - 1, updateAfterBind, VK_NULL_HANDLE, {}, variableCount, {}};
        }
        if (result != VK_ERROR_OUT_OF_POOL_MEMORY && result != VK_ERROR_FRAGMENTED_POOL) Check(result, "vkAllocateDescriptorSets");
        pool.exhausted = true;
    }
    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.flags = updateAfterBind ? VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT : 0;
    if (context.individuallyFreeDescriptorSets) poolInfo.flags |= VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    poolInfo.maxSets = ChainPoolSets;
    poolInfo.poolSizeCount = static_cast<std::uint32_t>(ChainPoolCreateSizes.size());
    poolInfo.pPoolSizes = ChainPoolCreateSizes.data();
    chain.reserve(chain.size() + 1);
    VkDescriptorPool pool = VK_NULL_HANDLE;
    const auto created = context.Function<PFN_vkCreateDescriptorPool>("vkCreateDescriptorPool")(context.device, &poolInfo, nullptr, &pool);
    if (updateAfterBind && (created == VK_ERROR_FRAGMENTATION || created == VK_ERROR_OUT_OF_DEVICE_MEMORY || created == VK_ERROR_OUT_OF_POOL_MEMORY)) {
        std::erase_if(kept, [&](const SetAllocation& set) {
            if (!set.updateAfterBind || reusable(set)) return false;
            destroyPool(context.device, set.pool, nullptr);
            return true;
        });
        return allocateDedicated();
    }
    Check(created, "vkCreateDescriptorPool");
    chain.push_back({pool});
    ++stats.pools;
    allocation.descriptorPool = pool;
    VkDescriptorSet set = VK_NULL_HANDLE;
    Check(allocate(context.device, &allocation, &set), "vkAllocateDescriptorSets");
    chain.back().liveSets = 1;
    ++stats.sets;
    return {set, pool, chain.size() - 1, updateAfterBind, VK_NULL_HANDLE, {}, variableCount, {}};
}

bool DescriptorCache::TakeRewritten(VkDescriptorSetLayout layout, std::optional<std::uint32_t> variableCount, SetAllocation& taken) {
    std::lock_guard lock(mutex);
    const RecycleKey key{layout, variableCount.value_or(0u)};
    for (auto entry = recycledDedicated.end(); entry != recycledDedicated.begin();) {
        --entry;
        if (entry->key != key) continue;
        taken = std::move(entry->allocation);
        spareRecycleEntries.splice(spareRecycleEntries.begin(), recycledDedicated, entry);
        return true;
    }
    const auto found = recycled.find(key);
    if (found == recycled.end()) return false;
    const auto entry = found->second.back();
    taken = std::move(entry->allocation);
    found->second.pop_back();
    if (found->second.empty()) spareRecycleBucket = recycled.extract(found);
    spareRecycleEntries.splice(spareRecycleEntries.begin(), recycleOrder, entry);
    return true;
}

DescriptorCache::SetAllocation DescriptorCache::AllocateRewritten(VkDescriptorSetLayout layout, std::span<const VkDescriptorPoolSize> sizes, bool updateAfterBind, std::optional<std::uint32_t> variableCount) {
    SetAllocation taken;
    if (TakeRewritten(layout, variableCount, taken)) return taken;
    return Allocate(layout, sizes, updateAfterBind, variableCount);
}

void DescriptorCache::Recycle(VkDescriptorSetLayout layout, SetAllocation&& allocation) noexcept {
    if (allocation.set == VK_NULL_HANDLE || allocation.pool == VK_NULL_HANDLE) return;
    std::lock_guard lock(mutex);
    const RecycleKey key{layout, allocation.variableCount.value_or(0u)};
    const bool isDedicated = dedicated.contains(allocation.pool);
    auto& order = isDedicated ? recycledDedicated : recycleOrder;
    const auto limit = isDedicated ? KeptSets() : RecycledSets();
    const auto discard = [&](const SetAllocation& dropped) {
        if (isDedicated) {
            dedicated.erase(dropped.pool);
            destroyPool(context.device, dropped.pool, nullptr);
        } else {
            release(dropped, {});
        }
    };
    if (limit == 0) {
        discard(allocation);
        return;
    }
    try {
        if (spareRecycleEntries.empty()) order.emplace_back();
        else order.splice(order.end(), spareRecycleEntries, spareRecycleEntries.begin());
    } catch (...) {
        discard(allocation);
        return;
    }
    const auto newest = std::prev(order.end());
    *newest = {key, std::move(allocation)};
    if (!isDedicated) {
        auto bucket = recycled.end();
        try {
            bucket = recycled.find(key);
            if (bucket == recycled.end()) {
                if (spareRecycleBucket.empty()) bucket = recycled.try_emplace(key).first;
                else {
                    spareRecycleBucket.key() = key;
                    bucket = recycled.insert(std::move(spareRecycleBucket)).position;
                }
            }
            bucket->second.push_back(newest);
        } catch (...) {
            if (bucket != recycled.end() && bucket->second.empty()) spareRecycleBucket = recycled.extract(bucket);
            discard(newest->allocation);
            order.erase(newest);
            return;
        }
    }
    if (order.size() <= limit) return;
    const auto oldest = order.begin();
    if (!isDedicated) {
        const auto bucket = recycled.find(oldest->key);
        if (bucket == recycled.end() || bucket->second.front() != oldest) std::terminate();
        bucket->second.pop_front();
        if (bucket->second.empty()) spareRecycleBucket = recycled.extract(bucket);
    }
    discard(oldest->allocation);
    order.erase(oldest);
}

void DescriptorCache::Free(const SetAllocation& allocation, std::shared_ptr<const TableDescriptors> table) noexcept {
    if (allocation.set == VK_NULL_HANDLE || allocation.pool == VK_NULL_HANDLE) return;
    std::lock_guard lock(mutex);
    release(allocation, std::move(table));
}

void DescriptorCache::release(const SetAllocation& allocation, std::shared_ptr<const TableDescriptors> table) noexcept {
    if (const auto found = dedicated.find(allocation.pool); found != dedicated.end()) {
        dedicated.erase(found);
        if (KeptSets() == 0u || allocation.layout == VK_NULL_HANDLE) {
            destroyPool(context.device, allocation.pool, nullptr);
            return;
        }
        try {
            auto entry = allocation;
            entry.table = std::move(table);
            if (kept.size() >= KeptSets()) {
                destroyPool(context.device, kept.back().pool, nullptr);
                kept.pop_back();
            }
            kept.insert(kept.begin(), std::move(entry));
        } catch (const std::bad_alloc&) {
            destroyPool(context.device, allocation.pool, nullptr);
            return;
        }
        ++stats.keptSets;
        return;
    }
    auto& chain = allocation.updateAfterBind ? updateAfterBindPools : pools;
    if (allocation.poolIndex >= chain.size()) std::terminate();
    auto& pool = chain[allocation.poolIndex];
    if (pool.handle != allocation.pool || pool.liveSets == 0) std::terminate();
    if (freeDescriptorSets != nullptr && freeDescriptorSets(context.device, allocation.pool, 1, &allocation.set) != VK_SUCCESS) std::terminate();
    if (--pool.liveSets != 0) return;
    if (resetPool(context.device, pool.handle, 0) != VK_SUCCESS) std::terminate();
    pool.exhausted = false;
}

DescriptorCache::Stats DescriptorCache::Counters() const {
    std::lock_guard lock(mutex);
    auto result = stats;
    result.liveDedicatedPools = dedicated.size();
    result.liveKept = kept.size();
    result.recycledSets = recycleOrder.size() + recycledDedicated.size();
    result.recycledDedicatedSets = recycledDedicated.size();
    std::set<RecycleKey> dedicatedKeys;
    for (const auto& entry : recycledDedicated) {
        if (!recycled.contains(entry.key)) dedicatedKeys.insert(entry.key);
    }
    result.recycledKeys = recycled.size() + dedicatedKeys.size();
    return result;
}

std::uint64_t ShaderResources::GuestBufferBytes(const ShaderRecompiler::DescriptorBinding& binding, std::size_t element) {
    Require(element < binding.count && binding.guestDescriptor.size() / 4u > element, "guest buffer element has no descriptor");
    return GuestBufferBytes(binding, element, std::span<const std::uint32_t>(binding.guestDescriptor).subspan(element * 4u, 4u));
}

std::uint64_t ShaderResources::GuestBufferBytes(const ShaderRecompiler::DescriptorBinding& binding, std::size_t element, std::span<const std::uint32_t> words) {
    const ShaderRecompiler::ShaderBufferResource descriptor{{words[0], words[1] & ~0x40000000u, words[2], words[3]}};
    const auto bytes = descriptor.BoundBytes();
    if (bytes == 0u || descriptor.Base48() == 0u || descriptor.Type() != 0u || descriptor.Stride() != 0u || descriptor.OutOfBounds() != 2u || (words[1] & 0x80000000u) != 0u) return bytes;
    const bool written = element >= binding.bufferWritten.size() || binding.bufferWritten[element];
    const bool atomic = element < binding.bufferAtomic.size() && binding.bufferAtomic[element];
    const bool read = element < binding.bufferRead.size() && binding.bufferRead[element];
    static const bool allWritten = std::getenv("APS5_ALL_BUFFERS_WRITTEN") != nullptr;
    if (written || atomic || !read || allWritten || element >= binding.bufferReadExtent.size()) return bytes;
    return std::max(bytes, static_cast<std::uint64_t>(binding.bufferReadExtent[element]));
}

std::uint64_t ShaderResources::guestBufferBytes(const ShaderRecompiler::DescriptorBinding& binding, std::size_t element) const {
    return guestBufferBytes(binding, element, std::span<const std::uint32_t>(binding.guestDescriptor).subspan(element * 4u, 4u));
}

std::uint64_t ShaderResources::guestBufferBytes(const ShaderRecompiler::DescriptorBinding& binding, std::size_t element, std::span<const std::uint32_t> words) const {
    const ShaderRecompiler::ShaderBufferResource descriptor{{words[0], words[1] & ~0x40000000u, words[2], words[3]}};
    const auto address = descriptor.Base48();
    auto byteSize = descriptor.Type() == 3u ? static_cast<std::uint64_t>(descriptor.NumRecords()) : GuestBufferBytes(binding, element, words);
    if (descriptor.BoundBytes() > descriptor.GetSize() && descriptor.GetSize() <= context.limits.maxStorageBufferRange && byteSize == descriptor.BoundBytes()) {
        byteSize = std::min(byteSize, static_cast<std::uint64_t>(context.limits.maxStorageBufferRange));
    }
    std::uint64_t runEnd = 0;
    if (ShaderRecompiler::GcnGuestShaders() && byteSize >= context.limits.maxStorageBufferRange) {
        runEnd = RegisteredReadableRunEnd(address, context.limits.maxStorageBufferRange);
        byteSize = runEnd <= address ? 0 : std::min({byteSize, runEnd - address, static_cast<std::uint64_t>(context.limits.maxStorageBufferRange)});
    } else if (byteSize > context.limits.maxStorageBufferRange) {
        const auto mappedEnd = RegisteredReadableEnd(address);
        if (mappedEnd <= address) byteSize = 0;
        else if (mappedEnd - address < context.limits.maxStorageBufferRange) byteSize = mappedEnd - address;
    } else if (descriptor.BoundBytes() > descriptor.GetSize() && byteSize > descriptor.GetSize()) {
        runEnd = RegisteredReadableRunEnd(address, byteSize);
        if (runEnd > address && runEnd - address < byteSize) byteSize = std::max(descriptor.GetSize(), runEnd - address);
    }
    if (byteSize == 0 || address == 0) return 0;
    if (const std::uint64_t stride = descriptor.Type() == 3u ? 0u : descriptor.Stride(); stride != 0 && byteSize <= context.limits.maxStorageBufferRange) {
        constexpr std::uint64_t GuestPageBytes = 0x4000;
        const auto end = address + byteSize;
        const auto overhang = end % GuestPageBytes;
        if (overhang != 0 && overhang < stride) {
            const auto allocationEnd = runEnd != 0 ? runEnd : RegisteredReadableEnd(address);
            if (allocationEnd > address && allocationEnd < end && end - allocationEnd < stride) byteSize = allocationEnd - address;
        }
    }
    return byteSize;
}

std::uint64_t ShaderResources::SwizzledBytesUpTo(const ShaderRecompiler::ShaderBufferResource& descriptor, std::uint64_t bytes, std::uint64_t other) {
    const auto address = descriptor.Base48();
    if (descriptor.Type() != 0u || !descriptor.SwizzleEnabled() || other < address + descriptor.GetSize() || other >= address + bytes) return bytes;
    return other - address;
}

std::uint64_t ShaderResources::BytesUpToTarget(std::uint64_t address, std::uint64_t bytes, std::uint64_t stride, const ColorTarget* target) {
    if (target == nullptr || stride == 0 || address >= target->MemoryAddress() || address + bytes <= target->MemoryAddress() || address + bytes - target->MemoryAddress() >= stride) return bytes;
    return target->MemoryAddress() - address;
}

static std::uint64_t ReadBoundBytes(std::uint64_t declared, bool written, bool atomic, std::uint32_t readBound) {
    static const bool boundReads = std::getenv("APS5_NO_BUFFER_READ_BOUND") == nullptr && std::getenv("APS5_ALL_BUFFERS_WRITTEN") == nullptr;
    if (!boundReads || written || atomic || readBound == 0u) return declared;
    return std::min(declared, (static_cast<std::uint64_t>(readBound) + 3u) & ~std::uint64_t{3});
}

static std::uint64_t ReadBoundBytes(const ShaderRecompiler::DescriptorBinding& binding, std::uint32_t element, std::uint64_t declared, bool written) {
    const bool atomic = element < binding.bufferAtomic.size() && binding.bufferAtomic[element];
    return ReadBoundBytes(declared, written, atomic, element < binding.bufferReadBound.size() ? binding.bufferReadBound[element] : 0u);
}

bool ShaderResources::sizeFollowsWords(const ShaderRecompiler::DescriptorBinding& binding, std::size_t element) const {
    const auto* words = binding.guestDescriptor.data() + element * 4u;
    const ShaderRecompiler::ShaderBufferResource descriptor{{words[0], words[1] & ~0x40000000u, words[2], words[3]}};
    if (descriptor.SwizzleEnabled()) return false;
    const bool raw = descriptor.Type() == 3u;
    const auto bytes = raw ? static_cast<std::uint64_t>(descriptor.NumRecords()) : GuestBufferBytes(binding, element);
    if (bytes >= context.limits.maxStorageBufferRange) return false;
    if (descriptor.BoundBytes() > descriptor.GetSize() && bytes > descriptor.GetSize()) return false;
    const std::uint64_t stride = raw ? 0u : descriptor.Stride();
    const auto overhang = (descriptor.Base48() + bytes) % 0x4000u;
    return stride == 0 || overhang == 0 || overhang >= stride;
}

std::size_t ShaderResources::addGuestBuffer(const ShaderRecompiler::DescriptorBinding& binding, std::uint32_t element, const ColorTarget* target, std::uint64_t indexAddress, std::size_t indexBytes, bool written, bool atomic, bool read, std::uint32_t extent) {
    const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * 4u, 4u);
    const std::array<std::uint32_t, 4> rawWords{words[0], words[1], words[2], words[3]};
    const ShaderRecompiler::ShaderBufferResource descriptor{{words[0], words[1] & ~0x40000000u, words[2], words[3]}};
    const bool followsWords = sizeFollowsWords(binding, element);
    const bool targetIndependent = !descriptor.SwizzleEnabled() && (written || descriptor.Type() == 3u || descriptor.Stride() == 0);
    const std::uint64_t targetAddress = target != nullptr ? target->MemoryAddress() : 0;
    const bool indexedType3 = descriptor.Type() == 3u && !descriptor.SwizzleEnabled() && descriptor.OutOfBounds() >= 2u;
    const bool discardedType = !ShaderRecompiler::GcnGuestShaders() && descriptor.Type() == 2u;
    Require(descriptor.Type() == 0u || indexedType3 || (discardedType && read && !written && !atomic), "buffer descriptor uses an unsupported type");
    if (discardedType) {
        allocations.push_back({0, EmptyBufferBytes, false, nullptr, ShaderRecompiler::DescriptorRole::GuestBuffers, false});
        return allocations.size() - 1;
    }
    const auto address = descriptor.Base48();
    auto declaredBytes = guestBufferBytes(binding, element);
    if (target != nullptr) declaredBytes = SwizzledBytesUpTo(descriptor, declaredBytes, target->MemoryAddress());
    if (written) declaredBytes = SwizzledBytesUpTo(descriptor, declaredBytes, indexAddress);
    const auto byteSize = ReadBoundBytes(binding, element, declaredBytes, written);
    if (byteSize == 0 || address == 0) {
        allocations.push_back({0, EmptyBufferBytes, false, nullptr, ShaderRecompiler::DescriptorRole::GuestBuffers, false});
        auto& added = allocations.back();
        added.oversized = address != 0 && descriptor.GetSize() != 0;
        added.guestWords = rawWords;
        added.guestTargetAddress = targetAddress;
        added.hasGuestWords = followsWords;
        added.guestTargetIndependent = targetIndependent;
        return allocations.size() - 1;
    }
    Require(byteSize <= context.limits.maxStorageBufferRange, "shader buffer exceeds descriptor range limit");
    Require(byteSize <= std::numeric_limits<std::size_t>::max(), "shader buffer size exceeds host address space");
    const auto declaredSize = BytesUpToTarget(address, declaredBytes, descriptor.Type() == 3u ? 0u : descriptor.Stride(), written ? nullptr : target);
    Require(target == nullptr || !overlap(address, declaredSize, target->MemoryAddress(), target->bytes), "shader buffer aliases the render target");
    const auto size = static_cast<std::size_t>(std::min(byteSize, declaredSize));
    // APS5_ALL_BUFFERS_WRITTEN=1: every element is noted as written, as before bufferWritten existed.
    static const bool allWritten = std::getenv("APS5_ALL_BUFFERS_WRITTEN") != nullptr;
    Require(!written || !overlap(address, size, indexAddress, indexBytes), "writable shader buffer aliases the index buffer");
    written = written || allWritten;
    const std::uint64_t recordBytes = descriptor.Stride() != 0 ? descriptor.Stride() : extent;
    const bool swept = (read || (context.memoryPolicy.stridedWritesSwept && descriptor.Stride() != 0)) && dispatchThreads != 0 && recordBytes != 0 && dispatchThreads * recordBytes * 2u >= byteSize;
    if (written) guestMemory.AddWritable(address, size, atomic, swept);
    else {
        guestMemory.AddReadable(address, size);
        ++readOnlyBuffers;
    }
    if (BuildProfiled()) {
        auto& counters = BufferWrites();
        counters.elements.fetch_add(1, std::memory_order_relaxed);
        if (!written) counters.readOnly.fetch_add(1, std::memory_order_relaxed);
    }
    allocations.push_back({address, size, true, nullptr, ShaderRecompiler::DescriptorRole::ShaderData, written});
    auto& added = allocations.back();
    added.atomic = atomic;
    added.guestWords = rawWords;
    added.guestTargetAddress = targetAddress;
    added.hasGuestWords = followsWords;
    added.guestTargetIndependent = targetIndependent;
    return allocations.size() - 1;
}

std::string ShaderResources::Describe() const {
    const auto sample = [](std::uint64_t address, std::uint64_t bytes) {
        // Heaps bound whole can include uncommitted pages; those ranges are not sampled.
        if (!GuestMemory::Accessible(reinterpret_cast<const void*>(address), static_cast<std::size_t>(bytes))) return -1.0;
        std::size_t nonzero = 0;
        std::size_t samples = 0;
        const auto* data = reinterpret_cast<const std::uint32_t*>(address);
        const auto words = bytes / 4;
        const auto step = std::max<std::uint64_t>(1, words / 4096);
        for (std::uint64_t i = 0; i < words; i += step, ++samples) nonzero += data[i] != 0;
        return samples == 0 ? 0.0 : static_cast<double>(nonzero) / samples;
    };
    std::string text;
    char line[160];
    for (const auto& range : describedRanges) {
        std::snprintf(line, sizeof(line), " %s 0x%llx+0x%llx(%ux%u f%u t%d) nz=%.2f", range.kind, static_cast<unsigned long long>(range.address), static_cast<unsigned long long>(range.bytes), range.width, range.height, range.format, range.tileMode, sample(range.address, range.bytes));
        text += line;
        if (range.dccAddress != 0) {
            const auto keys = ReadDccKeys(range.dccAddress, range.bytes);
            std::snprintf(line, sizeof(line), " dcc=%s@0x%llx", DccKeysName(keys), static_cast<unsigned long long>(range.dccAddress));
            text += line;
            if (keys == DccKeys::Mixed) {
                // Where the keys change: first key, how many leading keys match it, and the next key.
                const auto* bytes = reinterpret_cast<const std::uint8_t*>(range.dccAddress);
                const auto count = static_cast<std::size_t>(range.bytes / 256u);
                std::size_t run = 1;
                while (run < count && bytes[run] == bytes[0]) ++run;
                std::snprintf(line, sizeof(line), "(%02x x%zu then %02x of %zu)", bytes[0], run, run < count ? bytes[run] : 0u, count);
                text += line;
            }
        }
    }
    // APS5_TRACE_DISPATCH_IO=2 also lists the words of small buffers (constants).
    static const bool words = [] { const char* value = std::getenv("APS5_TRACE_DISPATCH_IO"); return value != nullptr && value[0] == '2'; }();
    const auto appendWords = [&](const std::uint32_t* data, std::size_t bytes) {
        if (!words || bytes > 0x200) return;
        text += " [";
        for (std::size_t i = 0; i < bytes / 4; ++i) {
            char word[12];
            std::snprintf(word, sizeof(word), "%s%08x", i == 0 ? "" : " ", data[i]);
            text += word;
        }
        text += "]";
    };
    for (const auto& allocation : allocations) {
        if (allocation.guest) {
            std::snprintf(line, sizeof(line), " buffer%s 0x%llx+0x%zx nz=%.2f", allocation.written ? "" : "(ro)", static_cast<unsigned long long>(allocation.address), allocation.size, sample(allocation.address, allocation.size));
            text += line;
            if (GuestMemory::Accessible(reinterpret_cast<const void*>(allocation.address), allocation.size)) appendWords(reinterpret_cast<const std::uint32_t*>(allocation.address), allocation.size);
        } else if (allocation.buffer) {
            const auto bytes = allocation.buffer->Bytes();
            std::snprintf(line, sizeof(line), " data+0x%zx nz=%.2f", allocation.size, sample(reinterpret_cast<std::uint64_t>(bytes.data()), allocation.size));
            text += line;
            appendWords(reinterpret_cast<const std::uint32_t*>(bytes.data()), allocation.size);
        }
    }
    return text;
}

std::size_t ShaderResources::addDataBuffer(std::span<const std::uint32_t> words) {
    const auto size = words.size() * sizeof(std::uint32_t);
    Require(size <= context.limits.maxStorageBufferRange, "shader data buffer exceeds descriptor range limit");
    const bool refreshable = TemplateDataRefresh() && size <= MaxRefreshBytes;
    auto buffer = std::make_unique<Buffer>(context, size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    std::memcpy(buffer->Bytes().data(), words.data(), size);
    Allocation allocation{0, size, false, std::move(buffer)};
    if (refreshable && keepsTemplateRecords()) allocation.dataWords.assign(words.begin(), words.end());
    allocations.push_back(std::move(allocation));
    mixDataWords(dataWordsHash, allocations.back().dataWords);
    return allocations.size() - 1;
}

void ShaderResources::rehashDataWords() {
    dataWordsHash = FnvOffset;
    // Data buffers are the non-guest allocations with a buffer (an address-role allocation has
    // none), appended in binding order by buildPrepare: the order DataWordsHash(shader) hashes.
    for (const auto& allocation : allocations) {
        if (!allocation.guest && allocation.buffer != nullptr && allocation.role != ShaderRecompiler::DescriptorRole::ImageTableMap) mixDataWords(dataWordsHash, allocation.dataWords);
    }
}

std::uint64_t ShaderResources::DataWordsHash(const CompiledShader& shader) {
    Require(shader.program != nullptr, "missing compiled shader");
    std::uint64_t hash = FnvOffset;
    for (const auto& binding : shader.program->bindings) {
        if (DataRole(binding.role)) mixDataWords(hash, binding.guestDescriptor);
    }
    return hash;
}

bool ShaderResources::DataWordsDiffer(const CompiledShader& shader) const {
    Require(shader.program != nullptr, "missing compiled shader");
    const auto& program = *shader.program;
    for (const auto& binding : program.bindings) {
        if (!DataRole(binding.role)) continue;
        const auto held = std::ranges::find_if(bindings, [&](const Binding& candidate) { return candidate.layout.binding == binding.binding; });
        if (held == bindings.end() || held->allocations.size() != 1) return true;
        const auto& allocation = allocations[held->allocations.front()];
        if (allocation.dataWords.size() != binding.guestDescriptor.size() || !std::equal(allocation.dataWords.begin(), allocation.dataWords.end(), binding.guestDescriptor.begin())) return true;
    }
    return false;
}

bool ShaderResources::RefreshData(VkCommandBuffer commands, const CompiledShader& shader, Recorder* recorder) {
    Require(shader.program != nullptr, "missing compiled shader");
    Require(!refreshResourceKey.empty() && MatchesContentKey(shader, refreshResourceKey), "runtime data refresh cannot replace bound resources");
    return refreshData(commands, shader, recorder);
}

bool ShaderResources::refreshData(VkCommandBuffer commands, const CompiledShader& shader, Recorder* recorder) {
    Require(shader.program != nullptr, "missing compiled shader");
    ValidatePushedImageData(shader);
    const auto& program = *shader.program;
    bool recorded = false;
    // One [gputime] range of class TemplateDataRefresh around the updates, begun at the first one
    // (a refresh that finds every word equal records nothing and times nothing).
    auto timing = Recorder::NoTiming;
    std::uint64_t refreshedBytes = 0;
    for (const auto& binding : program.bindings) {
        if (!DataRole(binding.role)) continue;
        const auto held = std::ranges::find_if(bindings, [&](const Binding& candidate) { return candidate.layout.binding == binding.binding; });
        Require(held != bindings.end(), "template bindings disagree with the shader");
        Require(held->allocations.size() == 1, "data binding without its buffer");
        auto& allocation = allocations[held->allocations.front()];
        const auto size = binding.guestDescriptor.size() * sizeof(std::uint32_t);
        Require(allocation.buffer != nullptr && !allocation.guest && allocation.size == size && size <= MaxRefreshBytes, "template data buffer cannot take the dispatch's words");
        if (allocation.dataWords.size() == binding.guestDescriptor.size() && std::equal(allocation.dataWords.begin(), allocation.dataWords.end(), binding.guestDescriptor.begin())) continue;
        if (binding.role == ShaderRecompiler::DescriptorRole::ShaderData) ValidateRuntimeResources(shader, std::as_bytes(std::span(binding.guestDescriptor)));
        if (recorder != nullptr && timing == Recorder::NoTiming) timing = recorder->BeginGpuTiming(Recorder::CommandClass::TemplateDataRefresh);
        writeDataWords(commands, held->allocations.front(), binding.guestDescriptor);
        allocation.dataWords.assign(binding.guestDescriptor.begin(), binding.guestDescriptor.end());
        refreshedBytes += size;
        recorded = true;
    }
    if (timing != Recorder::NoTiming) recorder->EndGpuTiming(timing, refreshedBytes);
    if (recorded) rehashDataWords();
    return recorded;
}

std::optional<std::size_t> ShaderResources::shaderDataAllocation(const CompiledShader& shader) const {
    Require(shader.program != nullptr, "missing compiled shader");
    const auto& program = *shader.program;
    if (program.bindings.size() != bindings.size()) return std::nullopt;
    for (const auto& binding : program.bindings) {
        if (binding.role != ShaderRecompiler::DescriptorRole::ShaderData) continue;
        const auto held = std::ranges::find_if(bindings, [&](const Binding& candidate) { return candidate.set < 0 && candidate.layout.binding == binding.binding; });
        if (held == bindings.end() || held->allocations.size() != 1) return std::nullopt;
        const auto allocation = held->allocations.front();
        if (allocations[allocation].guest || allocations[allocation].buffer == nullptr) return std::nullopt;
        return allocation;
    }
    return std::nullopt;
}

std::optional<ShaderResources::BoundData> ShaderResources::boundShaderData(const CompiledShader& shader, const DrawBindings* overlay) const {
    const auto allocation = shaderDataAllocation(shader);
    if (!allocation.has_value()) return std::nullopt;
    if (overlay != nullptr) {
        const auto snapshot = std::ranges::find_if(overlay->snapshots, [&](const DrawBindings::Snapshot& entry) { return entry.allocation == *allocation; });
        if (snapshot != overlay->snapshots.end()) {
            Require(snapshot->buffer != nullptr, "an overlay binds the shader data outside a buffer of its own");
            return BoundData{snapshot->buffer->Handle(), snapshot->offset, &*snapshot};
        }
    }
    return BoundData{allocations[*allocation].buffer->Handle(), 0, nullptr};
}

void ShaderResources::forgetShaderDataWords(const CompiledShader& shader) {
    if (const auto allocation = shaderDataAllocation(shader)) {
        allocations[*allocation].dataWords.clear();
        rehashDataWords();
    }
}

void ShaderResources::writeDataWords(VkCommandBuffer commands, std::size_t allocation, std::span<const std::uint32_t> words) const {
    const auto& buffer = *allocations[allocation].buffer;
    const auto size = words.size() * sizeof(std::uint32_t);
    if (std::none_of(dataPatches.begin(), dataPatches.end(), [&](const DataPatch& patch) { return patch.allocation == allocation; })) {
        context.Resolved(&DeviceFunctions::cmdUpdateBuffer, "vkCmdUpdateBuffer")(commands, buffer.Handle(), 0, size, words.data());
        return;
    }
    std::vector<std::uint32_t> patched(words.begin(), words.end());
    auto* bytes = reinterpret_cast<std::byte*>(patched.data());
    for (const auto& patch : dataPatches) {
        if (patch.allocation == allocation && patch.byte < size) bytes[patch.byte] = static_cast<std::byte>(patch.adjustment);
    }
    context.Resolved(&DeviceFunctions::cmdUpdateBuffer, "vkCmdUpdateBuffer")(commands, buffer.Handle(), 0, size, patched.data());
}

bool ShaderResources::dataBufferHolds(std::size_t allocation, std::span<const std::uint32_t> words) const {
    const auto& item = allocations[allocation];
    const auto held = item.buffer->Bytes();
    const auto fresh = std::as_bytes(words);
    Require(held.size() >= item.size && fresh.size() == item.size, "data buffer compared with words of another size");
    InlineList<std::uint32_t, 8> patched;
    for (const auto& patch : dataPatches) {
        if (patch.allocation == allocation && patch.byte < item.size) patched.EmplaceBack(patch.byte);
    }
    auto bytes = patched.Span();
    std::sort(bytes.begin(), bytes.end());
    std::size_t at = 0;
    for (const auto byte : bytes) {
        if (byte > at && std::memcmp(held.data() + at, fresh.data() + at, byte - at) != 0) return false;
        at = std::max<std::size_t>(at, static_cast<std::size_t>(byte) + 1);
    }
    return std::memcmp(held.data() + at, fresh.data() + at, item.size - at) == 0;
}

void ShaderResources::PrecollectSurfaces() const {
    for (const auto& range : describedRanges) GuestMemory::CollectWrites(range.address, static_cast<std::size_t>(range.bytes));
}

void ShaderResources::addImageBinding(const ShaderRecompiler::DescriptorBinding& binding, VkShaderStageFlags flags) {
    Require(binding.count != 0, "empty descriptor binding");
    const auto heap = static_cast<ShaderRecompiler::RuntimeAbi::Binding>(binding.binding % static_cast<std::uint32_t>(ShaderRecompiler::RuntimeAbi::Binding::Count));
    const auto capacity = binding.count;
    Require(binding.count <= ShaderRecompiler::RuntimeAbi::HeapCapacity(heap), "typed descriptor heap capacity exceeded");
    const auto localBinding = static_cast<std::uint32_t>(heap);
    const bool sampledHeap = localBinding >= ShaderRecompiler::RuntimeAbi::FirstImageBinding && localBinding < ShaderRecompiler::RuntimeAbi::FirstStorageImageBinding;
    const bool storageHeap = localBinding >= ShaderRecompiler::RuntimeAbi::FirstStorageImageBinding && localBinding < static_cast<std::uint32_t>(ShaderRecompiler::RuntimeAbi::Binding::Samplers);
    Require((binding.kind == ShaderRecompiler::DescriptorKind::SampledImage && sampledHeap) || (binding.kind == ShaderRecompiler::DescriptorKind::StorageImage && storageHeap) || (binding.kind == ShaderRecompiler::DescriptorKind::Sampler && heap == ShaderRecompiler::RuntimeAbi::Binding::Samplers), "resource class disagrees with typed descriptor heap");
    Require(binding.kind == ShaderRecompiler::DescriptorKind::Sampler || context.nullDescriptors || context.placeholderImages != nullptr, "typed image heaps require nullDescriptor or placeholder images");
    if (binding.kind == ShaderRecompiler::DescriptorKind::StorageImage) {
        // Storage images are guest textures the shader writes (looked up in stage B).
        Require(binding.role == ShaderRecompiler::DescriptorRole::GuestImages, "storage image binding has a non-image role");
        Require(binding.guestDescriptor.size() == static_cast<std::size_t>(binding.count) * 8u, "guest storage image descriptors must contain 8 dwords each");
        Require(context.detiler != nullptr, "device texture detiler is unavailable");
        Require(capacity <= context.limits.maxPerStageDescriptorStorageImages, "shader storage-image descriptors exceed per-stage limits");
        bindings.push_back({{binding.binding, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, capacity, flags, nullptr}, {}, {}});
        plannedStorageImages += binding.count;
        deferredImages.push_back({&binding, bindings.size() - 1});
        return;
    }
    const bool sampledImage = binding.kind == ShaderRecompiler::DescriptorKind::SampledImage;
    const bool samplerKind = binding.kind == ShaderRecompiler::DescriptorKind::Sampler;
    if (!(sampledImage || samplerKind)) Require(false, std::string("unsupported descriptor kind ") + kindName(binding.kind) + " for role " + roleName(binding.role));
    Require((sampledImage && binding.role == ShaderRecompiler::DescriptorRole::GuestImages) || (samplerKind && binding.role == ShaderRecompiler::DescriptorRole::GuestSamplers), "guest image descriptor role disagrees with its kind");
    Require(binding.guestDescriptor.size() % binding.count == 0, "guest image descriptor size is not a multiple of the binding count");
    const auto elementWords = binding.guestDescriptor.size() / binding.count;

    Binding item{{binding.binding, sampledImage ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLER, capacity, flags, nullptr}, {}, {}};

    if (sampledImage) {
        Require(elementWords == 8, "guest texture descriptor must contain 8 dwords");
        Require(binding.imageShape.has_value(), "guest image binding is missing an image shape");
        Require(context.detiler != nullptr, "device texture detiler is unavailable");
        Require(context.textureCache != nullptr, "device texture cache is unavailable");
        Require(capacity <= context.limits.maxPerStageDescriptorSampledImages, "shader sampled-image descriptors exceed per-stage limits");
        plannedSampledImages += binding.count;
        Require(plannedSampledImages <= context.limits.maxDescriptorSetSampledImages, "pipeline sampled-image descriptors exceed device limits");
    } else {
        Require(elementWords == 4, "guest sampler descriptor must contain 4 dwords");
        if (capacity > context.limits.maxPerStageDescriptorSamplers) throw std::runtime_error(DescriptorLimitError("shader sampler descriptors exceed per-stage limits", capacity, context.limits.maxPerStageDescriptorSamplers));
        Require(binding.samplerDepthCompare.size() == binding.count, "guest sampler binding is missing depth comparison metadata");
        Require(binding.samplerUnnormalized.empty() || binding.samplerUnnormalized.size() == binding.count, "guest sampler binding has unnormalized coordinate metadata of another size");
        Require(binding.samplerScaledUnnormalized.empty() || binding.samplerScaledUnnormalized.size() == binding.count, "guest sampler binding has scaled unnormalized coordinate metadata of another size");
        for (std::uint32_t element = 0; element < binding.count; ++element) {
            auto guestWords = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * elementWords, elementWords);
            std::array<std::uint32_t, 4> normalizedWords{};
            if (element < binding.samplerCoordinatesIgnored.size() && binding.samplerCoordinatesIgnored[element]) {
                std::copy(guestWords.begin(), guestWords.end(), normalizedWords.begin());
                normalizedWords[0] &= ~((7u << 9u) | (1u << 15u) | (3u << 29u));
                normalizedWords[2] &= ~(0x3fffu | (3u << 26u));
                for (const std::uint32_t shift : {0u, 3u, 6u}) {
                    const auto clamp = (normalizedWords[0] >> shift) & 7u;
                    if (!context.samplerMirrorClampToEdge && clamp >= 3u && (clamp & 1u) != 0u) normalizedWords[0] = (normalizedWords[0] & ~(7u << shift)) | (2u << shift);
                }
                guestWords = normalizedWords;
            }
            if (element < binding.samplerAnisotropyScaled.size() && binding.samplerAnisotropyScaled[element]) {
                std::copy(guestWords.begin(), guestWords.end(), normalizedWords.begin());
                normalizedWords[0] &= ~(1u << 15u);
                const auto edgeOrBorder = [](std::uint32_t clamp) { return clamp >= 6u ? 6u : 2u; };
                normalizedWords[0] = (normalizedWords[0] & ~0x3fu) | edgeOrBorder(normalizedWords[0] & 7u) | (edgeOrBorder((normalizedWords[0] >> 3u) & 7u) << 3u);
                normalizedWords[1] &= ~0xffffffu;
                normalizedWords[2] = (normalizedWords[2] & ~(3u << 22u)) | (((normalizedWords[2] >> 20u) & 3u) << 22u);
                guestWords = normalizedWords;
            }
            const auto words = guestWords;
            const bool compareEnable = binding.samplerDepthCompare.at(element);
            const bool unnormalized = element < binding.samplerUnnormalized.size() && binding.samplerUnnormalized[element];
            const bool scaled = element < binding.samplerScaledUnnormalized.size() && binding.samplerScaledUnnormalized[element];
            const bool integerBorder = element < binding.samplerIntegerBorder.size() && binding.samplerIntegerBorder[element];
            const auto tableColor = readBorderColor(words);
            const auto* color = tableColor.has_value() ? &*tableColor : nullptr;
            if (context.samplerCache != nullptr && !SamplerCacheDisabled()) {
                samplers.push_back(context.samplerCache->Get(context, words, compareEnable, unnormalized, true, integerBorder, std::nullopt, color, scaled));
            } else {
                auto resource = DecodeSamplerResource(words, unnormalized, true, integerBorder, color, scaled);
                resource.compareEnable = compareEnable;
                samplers.push_back(std::make_shared<Sampler>(context, resource));
            }
            samplerSources.push_back({{words[0], words[1], words[2], words[3]}, compareEnable, unnormalized, integerBorder, scaled, false, false, std::nullopt, {}, std::nullopt, tableColor});
            item.imageAllocations.push_back(samplers.size() - 1);
        }
        Require(samplers.size() <= context.limits.maxDescriptorSetSamplers, "pipeline sampler descriptors exceed device limits");
    }

    bindings.push_back(std::move(item));
    if (sampledImage) deferredImages.push_back({&binding, bindings.size() - 1});
}

namespace {

// Calls `visit(binding, element, words)` for every sampled and storage image element of a compiled
// shader's bindings, in plan order (the order addImageBinding and resolveImageBinding walk).
template <typename Visit>
void forEachImageElement(const ShaderRecompiler::RecompileResult& program, Visit&& visit) {
    for (const auto& binding : program.bindings) {
        if (binding.role != ShaderRecompiler::DescriptorRole::GuestImages || binding.count == 0) continue;
        if (binding.kind != ShaderRecompiler::DescriptorKind::SampledImage && binding.kind != ShaderRecompiler::DescriptorKind::StorageImage) continue;
        const auto elementWords = binding.guestDescriptor.size() / binding.count;
        for (std::uint32_t element = 0; element < binding.count; ++element) visit(binding, element, std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * elementWords, elementWords));
    }
}

}

bool ShaderResources::precollectImages() {
    // The image lookups of stage B (cachedTexture, StorageTexture::Refresh) each start with a
    // GuestMemory::CollectWrites of their surface, the GetWriteWatch walk that is most of the
    // lookups' time under the lock. The walk is memoized per thread epoch, and the worker thread
    // passes no ordering point between the stages (see GuestMemory::BumpCollectEpoch), so walking
    // every surface here makes stage B's collects memo hits: the walk leaves the lock, the lookups'
    // checks stay where they were. A memo miss (the ring overflowed, an uncommitted page) just walks
    // under the lock as before; a descriptor stage B rejects is left to it. APS5_NO_PRECOLLECT=1
    // disables the pass.
    // The pass also leaves one ImageRecord per element: the decode and the surface description are
    // made once for the build, and a sampled element's cache entry is taken here (a hash lookup
    // under the cache's own mutex) so that stage B, under the device lock, runs only the
    // fastRevalidate predicate on it (see fastTexture). The collect comes before the entry is read,
    // as the predicate's rule demands (the generation the entry moves to must predate the checks).
    static const bool disabled = std::getenv("APS5_NO_PRECOLLECT") != nullptr;
    static const bool noRecords = std::getenv("APS5_NO_STAGE_A_IMAGES") != nullptr;
    if (disabled || deferredImages.empty()) return false;
    imageRecords.clear();
    nextImageRecord = 0;
    auto& counters = TextureCounts();
    for (const auto& deferred : deferredImages) {
        const auto& binding = *deferred.binding;
        const auto elementWords = binding.guestDescriptor.size() / binding.count;
        for (std::uint32_t element = 0; element < binding.count; ++element) {
            const bool sampled = binding.kind == ShaderRecompiler::DescriptorKind::SampledImage;
            const auto raw = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * elementWords, elementWords);
            std::array<std::uint32_t, 8> narrowed{};
            const auto words = firstLayerWords(raw, sampled ? binding.imageShape : std::nullopt, narrowed, false);
            if (sampled && !imageRecords.empty()) {
                const auto& previous = imageRecords.back();
                if (previous.sampled && previous.decoded && words.size() == 8 && std::equal(words.begin(), words.end(), previous.words.begin()) && (binding.imageDepthCompare.empty() || !binding.imageDepthCompare.at(element))) {
                    ImageRecord repeated;
                    repeated.sampled = true;
                    repeated.decoded = previous.decoded;
                    repeated.words = previous.words;
                    repeated.resource = previous.resource;
                    repeated.guestBytes = previous.guestBytes;
                    repeated.components = previous.components;
                    imageRecords.push_back(repeated);
                    continue;
                }
            }
            ImageRecord record;
            record.sampled = sampled;
            if (sampled ? !IsNullSampledTextureResource(words) : !IsNullTextureResource(words)) {
                const auto* memo = words.size() == 8 ? &decodedImage(context.device, words) : nullptr;
                record.resource = memo != nullptr ? memo->resource : DecodeTextureResource(words);
                record.guestBytes = memo != nullptr ? memo->guestBytes : SurfaceGuestBytes(record.resource);
                record.generation = GuestMemory::CollectWrites(record.resource.baseAddress, static_cast<std::size_t>(record.guestBytes));
                record.decoded = true;
                if (record.sampled && !noRecords && words.size() == 8 && (binding.imageDepthCompare.empty() || !binding.imageDepthCompare.at(element))) {
                    std::copy(words.begin(), words.end(), record.words.begin());
                    record.components = memo->components;
                    auto& cache = Textures();
                    std::lock_guard lock(cache.mutex);
                    if (const auto it = findSampledEntry(cache, context.device, record.words, record.components); it != cache.entries.end()) {
                        record.texture = it->texture;
                        record.source = it->source;
                        record.entryKeys = it->keys;
                        record.entryGeneration = it->generation;
                        if (TextureCountersReported()) counters.records.fetch_add(1, std::memory_order_relaxed);
                    }
                }
            }
            imageRecords.push_back(std::move(record));
        }
    }
    return true;
}

std::shared_ptr<Texture> ShaderResources::fastTexture(ImageRecord& record) {
    if (record.texture == nullptr || record.texture->RefreshedPerUse() || record.texture->IsDepthCopy()) return nullptr;
    struct Outcome {
        bool profile;
        std::chrono::steady_clock::time_point start;
        bool hit = false;
        ~Outcome() {
            if (profile) LookupOutcomes::Add(hit ? LookupOutcomes::SampledFast : LookupOutcomes::SampledFastMiss, start);
        }
    } outcome{LookupOutcomes::Profiled(), LookupOutcomes::Profiled() ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{}};
    // Exactly the "unchanged" branches of cachedTexture, from write stamps, the pending-results
    // registry and the DCC keys, the way fastRevalidate proves a built object current: the collect
    // first (a memo hit: stage A walked the range), then no other image may have results pending
    // over the memory (a lookup would flush them into it, or view them instead), a storage-sourced
    // view needs its image to be the cache's image of the surface and current with guest memory,
    // a snapshot needs the memory unchanged since its content matched, and the keys must be what
    // the content was made under whenever the surface has any (re-read under the lock: a flush
    // between the stages marks them uncompressed).
    const auto address = record.resource.baseAddress;
    const auto bytes = static_cast<std::size_t>(record.guestBytes);
    PublishMultisampleColorUnderGpuRead_nid_no_patch(address, bytes != 0 ? bytes : 1u);
    RequireNoMultisampleColorTarget(address, bytes != 0 ? bytes : 1u, "a texture read");
    if (DepthSurfaceAt(address) || !FlushDepthPlanes(address, bytes).empty()) return nullptr;
    if (GuestMemory::CollectWrites(address, bytes) == 0) return nullptr;
    if (PendingStorageOverlaps(address, bytes, record.source.get())) return nullptr;
    auto keys = DccKeys::Uncompressed;
    std::optional<DccKeys> sourceKeys;
    if (record.resource.dccAddress != 0) {
        const auto scanStart = outcome.profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        // Through the proof of the image whose keys they are (the view's source when the surface
        // is the image's, else the texture's): a scan only when the key range was stamped.
        if (SameKeySurface(record.source.get(), record.resource, record.guestBytes)) sourceKeys = record.source->ProvedKeys();
        keys = sourceKeys ? *sourceKeys : ProvedClearKeys(record.resource, record.guestBytes, record.texture->KeyProof());
        if (outcome.profile) LookupOutcomes::Add(LookupOutcomes::DccScan, scanStart);
    }
    // The keys the entry was made under (a view of a pending render target was made under its clear
    // keys and stays valid while they are unchanged); a change is the full lookup's to judge.
    if (keys != record.entryKeys) return nullptr;
    if (record.source != nullptr) {
        if (!SourceServesView(*record.source, record.resource, sourceKeys)) return nullptr;
        if (!StorageImageCached(context, record.source.get()) || !GuestMemory::UnchangedSince(address, bytes, record.source->GenerationFor(address, bytes))) return nullptr;
        if (record.resource.dccAddress != 0 && IsDccClear(record.source->FilledKeys())) return nullptr;
        // Under fast-clear keys the view holds only while its image's results are still pending over
        // the surface; flushed, the clear the image cannot see makes the lookup take a snapshot.
        if (keys != DccKeys::Uncompressed && StorageTexture::FindPending(address, record.guestBytes) != record.source) return nullptr;
    } else if ((keys == DccKeys::Uncompressed || keys == DccKeys::ClearSingle) && !GuestMemory::UnchangedSince(address, bytes, record.entryGeneration)) {
        return nullptr;
    }
    // The entry must still be the cache's, holding this object (an evicted object is not reused: the
    // next lookup would make another), and it takes the stage-A generation like a hit would.
    auto& cache = Textures();
    std::lock_guard lock(cache.mutex);
    const auto it = findSampledEntry(cache, context.device, record.words, record.components);
    if (it == cache.entries.end() || it->texture != record.texture || it->committed.has_value() || it->surfaceBytes != record.guestBytes) return nullptr;
    if (it->source == nullptr) it->generation = record.generation;
    touchTexture(cache, it);
    logLookup({record.texture.get(), record.resource, record.guestBytes, keys, record.source != nullptr ? 0 : record.generation, record.source.get()});
    outcome.hit = true;
    return std::move(record.texture);
}

void ShaderResources::applySamplerVariants() {
    for (std::size_t index = 0; index < samplerSources.size(); ++index) {
        auto& source = samplerSources[index];
        source.borderMapping = OpaqueBlackBorderMapping(context, source.opaqueBlackPairings);
        const auto variant = SingleLevelSamplerWords(source.words, source.singleLevelImage, source.mipmappedImage);
        if (!variant.has_value() && !source.pinnedLod.has_value() && !source.borderMapping.has_value()) continue;
        const auto variantWords = variant.has_value() ? *variant : source.words;
        const auto words = source.pinnedLod.has_value() ? PinnedLodSamplerWords(variantWords, *source.pinnedLod) : variantWords;
        const auto* color = source.tableColor.has_value() ? &*source.tableColor : nullptr;
        if (context.samplerCache != nullptr && !SamplerCacheDisabled()) {
            samplers[index] = context.samplerCache->Get(context, words, source.compareEnable, source.unnormalized, true, source.integerBorder, source.borderMapping, color, source.scaled);
        } else {
            auto resource = DecodeSamplerResource(words, source.unnormalized, true, source.integerBorder, color, source.scaled);
            resource.compareEnable = source.compareEnable;
            samplers[index] = std::make_shared<Sampler>(context, resource, source.borderMapping);
        }
    }
}

void ShaderResources::resolveImageBinding(const ShaderRecompiler::DescriptorBinding& binding, Binding& item, std::span<const std::shared_ptr<Sampler>> shaderSamplers) {
    auto& counters = TextureCounts();
    // The element's stage-A record, when the pass ran (records follow the plan order exactly).
    const auto nextRecord = [&]() -> ImageRecord* { return nextImageRecord < imageRecords.size() ? &imageRecords[nextImageRecord++] : nullptr; };
    if (binding.kind == ShaderRecompiler::DescriptorKind::SampledImage) {
        Require(binding.imageSamplers.size() == binding.count, "guest sampled image binding is missing its image-sampler pairs");
        const auto elementWords = binding.guestDescriptor.size() / binding.count;
        for (std::uint32_t element = 0; element < binding.count; ++element) {
            const auto raw = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * elementWords, elementWords);
            std::array<std::uint32_t, 8> narrowed{};
            const auto words = firstLayerWords(raw, binding.imageShape, narrowed, true);
            auto* record = nextRecord();
            if (IsNullSampledTextureResource(words)) {
                item.imageAllocations.push_back(std::numeric_limits<std::size_t>::max());
                --plannedSampledImages;
                continue;
            }
            const auto resource = record != nullptr && record->decoded ? record->resource : DecodeTextureResource(words);
            const auto minLod = context.shaderImageMinLod && resource.minLod > resource.baseLevel * 256u && resource.lastLevel > resource.baseLevel ? std::min(resource.minLod - resource.baseLevel * 256u, (resource.lastLevel - resource.baseLevel) * 256u) : 0u;
            if (minLod != 0u && !shaderSamplers.empty()) {
                const auto firstSampler = static_cast<std::size_t>(shaderSamplers.data() - samplers.data());
                ForEachPairedSampler(binding.imageSamplers[element], shaderSamplers.size(), [&](std::uint32_t sampler) {
                    auto& source = samplerSources.at(firstSampler + sampler);
                    if (!HoldsLodAtZero(source.words)) return;
                    Require(!source.pinnedLod.has_value() || *source.pinnedLod == minLod, "an S# that holds the LOD at 0 is paired with images of different minimum LODs");
                    source.pinnedLod = minLod;
                });
            }
            const bool forcedSrgb = ForcesDegammaOn(resource.format, binding.imageSamplers[element], shaderSamplers);
            const bool skippedSrgb = DisablesDegammaOn(resource.format, binding.imageSamplers[element], shaderSamplers);
            const bool depthCompare = !binding.imageDepthCompare.empty() && binding.imageDepthCompare.at(element);
            const bool firstLayer = (binding.imageShape == ShaderRecompiler::DescriptorImageShape::Image2D && (resource.dimension == TextureDimension::k2DArray || (depthCompare && resource.dimension == TextureDimension::k1DArray))) || (binding.imageShape == ShaderRecompiler::DescriptorImageShape::Image1D && resource.dimension == TextureDimension::k1DArray);
            const bool depth1D = depthCompare && ((binding.imageShape == ShaderRecompiler::DescriptorImageShape::Image2D && resource.dimension == TextureDimension::k1D) || (binding.imageShape == ShaderRecompiler::DescriptorImageShape::Image2DArray && resource.dimension == TextureDimension::k1DArray));
            const bool firstSample = binding.imageShape == ShaderRecompiler::DescriptorImageShape::Image2D && resource.dimension == TextureDimension::k2DMsaa;
            const bool layerRows = layerRowsBinding(binding.imageShape, resource, depthCompare);
            Require(!layerRows || (resource.baseArray <= resource.depthOrLastArray && resource.depthOrLastArray - resource.baseArray >= context.limits.maxImageArrayLayers), "a 1D array within maxImageArrayLayers was bound as rows of a 2D image");
            if (!firstLayer && !depth1D && !firstSample && !layerRows && !MatchesGuestDimension(*binding.imageShape, resource.dimension)) throw std::runtime_error("AGC graphics: guest texture dimension disagrees with the shader's declared image shape (shape " + std::to_string(static_cast<int>(*binding.imageShape)) + ", dimension " + std::to_string(static_cast<int>(resource.dimension)) + ")");
            const VkComponentMapping components = ViewComponents(resource);
            const auto guestBytes = record != nullptr && record->decoded ? record->guestBytes : SurfaceGuestBytes(resource);
            CompletePendingCpuWrites(context, resource.baseAddress, static_cast<std::size_t>(guestBytes));
            if (resource.dccAddress != 0) CompletePendingCpuWrites(context, resource.dccAddress, DccKeyBytes(guestBytes));
            std::shared_ptr<Texture> texture;
            const VkImageViewType multisampleViewType = binding.imageShape == ShaderRecompiler::DescriptorImageShape::Image2DMultisampleArray ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
            if (previousSampled.texture != nullptr && (!skippedSrgb || previousSampled.texture->HasUnormView()) && previousSampled.depthCompare == depthCompare && previousSampled.multisampleViewType == multisampleViewType && previousSampled.firstSample == firstSample && previousSampled.layerRows == layerRows && words.size() == 8 && std::equal(words.begin(), words.end(), previousSampled.words.begin())) texture = previousSampled.texture;
            if (texture == nullptr && !firstSample && record != nullptr && record->texture != nullptr && (!skippedSrgb || record->texture->HasUnormView())) {
                texture = fastTexture(*record);
                if (TextureCountersReported()) (texture != nullptr ? counters.fastHits : counters.fastMisses).fetch_add(1, std::memory_order_relaxed);
            }
            if (texture == nullptr && firstSample) {
                Require(!depthCompare, "reading sample 0 of a multisampled texture with a depth comparison through a 2D image is not implemented");
                texture = DepthSurfaceAt(resource.baseAddress) ? DepthSurfaceFirstSample(context, words, resource, components) : MultisampleTargetFirstSample(context, resource, components);
                Require(!skippedSrgb || texture->HasUnormView(), "reading sample 0 of a multisampled sRGB texture through a sampler that skips degamma is not implemented");
            }
            if (texture == nullptr) texture = cachedTexture(context, words, resource, components, guestBytes, depthCompare, multisampleViewType, layerRows, false, skippedSrgb);
            if (resource.dimension == TextureDimension::k2DMsaa) multisampleSources.push_back(resource.baseAddress);
            bool baseLevel = false;
            if (element < binding.imageUnnormalized.size() && binding.imageUnnormalized[element]) {
                const auto range = texture->SampledViewRange(firstLayer);
                const bool exactAtBase = element < binding.imageUnnormalizedBaseLevel.size() && binding.imageUnnormalizedBaseLevel[element];
                const bool scaled = resource.baseLevel == 0u && element < binding.imageUnnormalizedScaled.size() && binding.imageUnnormalizedScaled[element];
                const bool singleLevel = range.levels == 1u && resource.baseLevel == 0u;
                const bool supported = range.layers == 1u && EffectiveMinLod(resource) == 0.0f && (singleLevel || exactAtBase || scaled);
                if (!supported || (range.type != VK_IMAGE_VIEW_TYPE_1D && range.type != VK_IMAGE_VIEW_TYPE_2D)) throw std::runtime_error("AGC graphics: guest texture sampled with unnormalized coordinates is not a single-layer 1D or 2D view without a minimum LOD clamp, and is neither a single-level view at mip 0 nor read only by image_sample_lz through an S# without minimum LOD or bias, which is not implemented (base level " + std::to_string(resource.baseLevel) + ", levels " + std::to_string(range.levels) + ", layers " + std::to_string(range.layers) + ", view type " + std::to_string(static_cast<int>(range.type)) + ")");
                baseLevel = range.levels > 1u && !scaled;
            }
            RequireFilterMinmax(context, texture->ViewFormat(), binding.imageSamplers[element], shaderSamplers);
            RequireBorderSwizzle(resource.bcSwizzle, binding.imageSamplers[element], shaderSamplers);
            if (forcedSrgb && !texture->HasSrgbView()) Require(false, "a texture of guest format " + std::to_string(resource.format) + ", which is not sRGB and has no sRGB view, is sampled through a sampler that forces sRGB decoding, which is not implemented");
            if (!shaderSamplers.empty()) {
                const bool singleLevel = DescriptorSingleLevel(words);
                const OpaqueBlackPairing pairing{{texture->ViewComponents(), forcedSrgb || IsSrgbViewFormat(texture->ViewFormat())}, {resource.dstSelX, resource.dstSelY, resource.dstSelZ, resource.dstSelW}};
                const auto firstSampler = static_cast<std::size_t>(shaderSamplers.data() - samplers.data());
                ForEachPairedSampler(binding.imageSamplers[element], shaderSamplers.size(), [&](std::uint32_t sampler) {
                    auto& source = samplerSources.at(firstSampler + sampler);
                    (singleLevel ? source.singleLevelImage : source.mipmappedImage) = true;
                    if (!context.borderColorSwizzleFromImage && shaderSamplers[sampler]->ReadsOpaqueBlackBorder()) source.opaqueBlackPairings.push_back(pairing);
                });
            }
            if (words.size() == 8) {
                std::copy(words.begin(), words.end(), previousSampled.words.begin());
                previousSampled.depthCompare = depthCompare;
                previousSampled.multisampleViewType = multisampleViewType;
                previousSampled.firstSample = firstSample;
                previousSampled.layerRows = layerRows;
                previousSampled.texture = texture;
            }
            textures.push_back(std::move(texture));
            textureFirstLayer.push_back(firstLayer);
            textureBaseLevel.push_back(baseLevel);
            textureGamma.push_back(skippedSrgb ? 2u : forcedSrgb ? 1u : 0u);
            describedRanges.push_back({"texture", resource.baseAddress, guestBytes, resource.width, resource.height, resource.format, static_cast<int>(resource.tileMode), resource.dccAddress});
            item.imageAllocations.push_back(textures.size() - 1);
        }
        // The line is due even when every element took the fast path (cachedTexture reports too).
        reportTextureCounters();
        return;
    }
    previousSampled = {};
    // Consecutive identical storage descriptors address successive mips of one texture (dynamic-mip
    // storage writes).
    std::uint32_t mipOffset = 0;
    for (std::uint32_t element = 0; element < binding.count; ++element) {
        const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * 8u, 8u);
        const bool sameAsPrevious = SameAsPreviousStorageElement(binding, element);
        if (element < binding.imageMips.size()) mipOffset = binding.imageMips[element];
        else if (sameAsPrevious) ++mipOffset;
        else mipOffset = 0;
        const auto* record = nextRecord();
        if (IsNullTextureResource(words)) {
            item.imageAllocations.push_back(std::numeric_limits<std::size_t>::max());
            --plannedStorageImages;
            continue;
        }
        const auto resource = record != nullptr && record->decoded ? record->resource : DecodeTextureResource(words);
        const bool firstLayer = (binding.imageShape == ShaderRecompiler::DescriptorImageShape::Image2D && resource.dimension == TextureDimension::k2DArray) || (binding.imageShape == ShaderRecompiler::DescriptorImageShape::Image1D && resource.dimension == TextureDimension::k1DArray && resource.baseArray == resource.depthOrLastArray);
        if (binding.imageShape.has_value() && !firstLayer && !MatchesGuestDimension(*binding.imageShape, resource.dimension)) throw std::runtime_error("AGC graphics: guest storage texture dimension disagrees with the shader's declared image shape (shape " + std::to_string(static_cast<int>(*binding.imageShape)) + ", dimension " + std::to_string(static_cast<int>(resource.dimension)) + ")");
        if (resource.dimension == TextureDimension::k2DMsaa) {
            Require(!(element < binding.imageAtomic.size() && binding.imageAtomic[element]) && !(element < binding.imageAtomic64.size() && binding.imageAtomic64[element]), "storage image atomics on a multisampled texture are not implemented");
            storageTextures.push_back(nullptr);
            multisampleStorageViews.resize(storageTextures.size(), VK_NULL_HANDLE);
            const bool uintStorage = ShaderRecompiler::RuntimeAbi::UintStorageImageBinding(binding.binding);
            multisampleStorageViews.back() = MultisampleTargetStorageView(context, resource, uintStorage);
            multisampleSources.push_back(resource.baseAddress);
            storageMips.push_back(0);
            storageKeys.push_back({});
            storageFirstLayer.push_back(false);
            storageLayered.push_back(false);
            storageWritten.push_back(false);
            storageAtomic.push_back(false);
            storageAtomic64.push_back(false);
            storageUint.push_back(false);
            item.imageAllocations.push_back(storageTextures.size() - 1);
            continue;
        }
        const auto mip = std::min(resource.baseLevel + mipOffset, resource.mipCount - 1u);
        Require(resource.minLod <= mip * 256u, "guest storage texture descriptor clamps its minimum LOD above the level it addresses, which is not implemented");
        const auto guestBytes = record != nullptr && record->decoded ? record->guestBytes : SurfaceGuestBytes(resource);
        CompletePendingCpuWrites(context, resource.baseAddress, static_cast<std::size_t>(guestBytes));
        if (resource.dccAddress != 0) CompletePendingCpuWrites(context, resource.dccAddress, DccKeyBytes(guestBytes));
        // Images the shader only reads have nothing to store back.
        const bool written = element >= binding.imageWritten.size() || binding.imageWritten[element];
        const bool stored = written;
        MultisampleStoreClaims storeClaims;
        if (stored) claimStoredMultisampleMemory(context, resource, guestBytes, mip, firstLayer, storeClaims);
        // The same surface as the previous element: its image was just looked up and refreshed.
        if (sameAsPrevious && StorageDedupeEnabled()) {
            storageTextures.push_back(storageTextures.back());
            if (written) retireRepeatedStoredDepth(context, *storageTextures.back(), resource, mip);
        } else {
            const auto claim = deferredCompute.program != nullptr && written ? OverwriteClaimFor(std::span<const CompiledShader>(&deferredCompute, 1), binding, element, resource, mip, firstLayer) : std::nullopt;
            const StorageTexture::OverwriteScope overwrite(claim ? &*claim : nullptr);
            storageTextures.push_back(cachedStorageTexture(context, words, resource, mip, guestBytes, written));
        }
        storeClaims.Commit();
        storageMips.push_back(mip);
        storageKeys.push_back({resource.dccAddress, resource.dccAlphaOnMsb});
        storageFirstLayer.push_back(firstLayer && storageTextures.back()->Descriptor().dimension != TextureDimension::k2D);
        storageLayered.push_back(binding.imageShape == ShaderRecompiler::DescriptorImageShape::Image2DArray && storageTextures.back()->Descriptor().dimension == TextureDimension::k2D);
        storageWritten.push_back(written);
        storageAtomic.push_back(element < binding.imageAtomic.size() && binding.imageAtomic[element]);
        storageAtomic64.push_back(element < binding.imageAtomic64.size() && binding.imageAtomic64[element]);
        storageUint.push_back(false);
        describedRanges.push_back({"storage", resource.baseAddress, guestBytes, resource.width, resource.height, resource.format, static_cast<int>(resource.tileMode), resource.dccAddress});
        if (stored) {
            describedRanges.back().storedWords.emplace();
            std::copy(words.begin(), words.end(), describedRanges.back().storedWords->begin());
            describedRanges.back().storedMip = mip;
            describedRanges.back().storedFirstLayer = firstLayer;
        }
        item.imageAllocations.push_back(storageTextures.size() - 1);
    }
}

std::uint32_t StorageTableCapacity(const Context& context) {
    return std::min<std::uint32_t>({context.imageTableCapacity, 4096u, context.limits.maxPerStageDescriptorStorageImages / 4u});
}

namespace {

std::uint64_t Room(std::uint64_t limit, std::uint64_t reserve) {
    return limit > reserve ? limit - reserve : 0u;
}

std::uint32_t ImageTableCapacityFor(const Context& context, bool updateAfterBind) {
    if (!context.runtimeDescriptorArray || !context.partiallyBound || !context.variableDescriptorCount || !context.descriptorIndexing) return 0u;
    if (updateAfterBind && !context.sampledImageUpdateAfterBind) return 0u;
    constexpr std::uint64_t sampledHeaps = static_cast<std::uint64_t>(ShaderRecompiler::RuntimeAbi::FirstStorageImageBinding - ShaderRecompiler::RuntimeAbi::FirstImageBinding) * ShaderRecompiler::RuntimeAbi::SampledHeapCapacity;
    constexpr std::uint64_t storageHeaps = static_cast<std::uint64_t>(static_cast<std::uint32_t>(ShaderRecompiler::RuntimeAbi::Binding::Samplers) - ShaderRecompiler::RuntimeAbi::FirstStorageImageBinding) * ShaderRecompiler::RuntimeAbi::StorageHeapCapacity;
    constexpr std::uint64_t buffers = ShaderRecompiler::RuntimeAbi::BufferCapacity + 8u;
    const auto& indexed = context.descriptorIndexingLimits;
    const std::uint64_t stageImages = updateAfterBind ? indexed.maxPerStageDescriptorUpdateAfterBindSampledImages : context.limits.maxPerStageDescriptorSampledImages;
    const std::uint64_t stageResources = updateAfterBind ? indexed.maxPerStageUpdateAfterBindResources : context.limits.maxPerStageResources;
    const std::uint64_t setImages = updateAfterBind ? indexed.maxDescriptorSetUpdateAfterBindSampledImages : context.limits.maxDescriptorSetSampledImages;
    std::uint64_t capacity = static_cast<std::uint64_t>(ShaderRecompiler::RuntimeAbi::StageCount) * ShaderRecompiler::ImageTableAbi::ImageElementBudget;
    capacity = std::min(capacity, Room(stageImages, sampledHeaps));
    capacity = std::min(capacity, Room(stageResources, sampledHeaps + storageHeaps + buffers));
    capacity = std::min(capacity, Room(setImages, sampledHeaps * ShaderRecompiler::RuntimeAbi::StageCount));
    return static_cast<std::uint32_t>(capacity);
}

std::uint32_t SamplerTableCapacityFor(const Context& context, bool updateAfterBind) {
    if (!context.runtimeDescriptorArray || !context.partiallyBound) return 0u;
    if (updateAfterBind && !context.sampledImageUpdateAfterBind) return 0u;
    const auto& indexed = context.descriptorIndexingLimits;
    const std::uint64_t stageSamplers = updateAfterBind ? indexed.maxPerStageDescriptorUpdateAfterBindSamplers : context.limits.maxPerStageDescriptorSamplers;
    const std::uint64_t setSamplers = updateAfterBind ? indexed.maxDescriptorSetUpdateAfterBindSamplers : context.limits.maxDescriptorSetSamplers;
    std::uint64_t capacity = ShaderRecompiler::ImageTableAbi::SamplerElementBudget;
    capacity = std::min(capacity, Room(stageSamplers, ShaderRecompiler::RuntimeAbi::SamplerHeapCapacity));
    capacity = std::min(capacity, Room(setSamplers / ShaderRecompiler::RuntimeAbi::StageCount, ShaderRecompiler::RuntimeAbi::SamplerHeapCapacity));
    return static_cast<std::uint32_t>(capacity - capacity % ShaderRecompiler::ImageTableAbi::SamplerEntryElements);
}

}

std::uint64_t& DeviceProcLookups() {
    thread_local std::uint64_t count = 0;
    return count;
}

std::atomic<std::uint64_t>& OverBudgetReclaimScope::Generation() noexcept {
    static std::atomic<std::uint64_t> value{0};
    return value;
}

OverBudgetReclaimScope::State& OverBudgetReclaimScope::Current() noexcept {
    static thread_local State state;
    return state;
}

std::uint32_t ImageTableCapacity(const Context& context) {
    const auto capacity = ImageTableCapacityFor(context, false);
    return capacity != 0u ? capacity : ImageTableCapacityFor(context, true);
}

std::uint32_t SamplerTableCapacity(const Context& context) {
    const auto capacity = SamplerTableCapacityFor(context, false);
    return capacity != 0u ? capacity : SamplerTableCapacityFor(context, true);
}

bool ImageTableUpdateAfterBind(const Context& context) {
    return ImageTableCapacityFor(context, false) == 0u && ImageTableCapacityFor(context, true) != 0u;
}

bool SamplerTableUpdateAfterBind(const Context& context) {
    return SamplerTableCapacityFor(context, false) == 0u && SamplerTableCapacityFor(context, true) != 0u;
}

ShaderResources::TableStage& ShaderResources::tableStage(const CompiledShader& shader) {
    for (auto& table : tableStages) {
        if (table.program == shader.program) return table;
    }
    auto& table = tableStages.emplace_back();
    table.stage = shader.stage;
    table.program = shader.program;
    table.poison = shader.program->imageTablePoison;
    table.messages.assign(table.poison.size(), nullptr);
    return table;
}

std::uint32_t ShaderResources::rejectTableElement(TableStage& table, std::span<const std::uint32_t> words, const std::string& message) {
    ShaderRecompiler::ImageTableEntryPoison poison{};
    std::copy(words.begin(), words.end(), poison.words.begin());
    poison.dwordCount = static_cast<std::uint32_t>(words.size());
    poison.resource = ShaderRecompiler::NoTable;
    poison.reason = static_cast<std::uint32_t>(ShaderRecompiler::ImageTableAbi::PoisonReason::DriverRejected);
    table.poison.push_back(poison);
    const bool repeated = !table.messages.empty() && table.messages.back() != nullptr && *table.messages.back() == message;
    table.messages.push_back(repeated ? table.messages.back() : std::make_shared<const std::string>(message));
    faultChecks = true;
    return ShaderRecompiler::ImageTableAbi::PoisonCode(static_cast<std::uint32_t>(table.poison.size() - 1u));
}

void ShaderResources::addSamplerTable(const ShaderRecompiler::DescriptorBinding& binding, VkShaderStageFlags flags, TableStage& table) {
    namespace Abi = ShaderRecompiler::ImageTableAbi;
    Require(binding.kind == ShaderRecompiler::DescriptorKind::Sampler && binding.guestDescriptor.size() == static_cast<std::size_t>(binding.count) * 4u && binding.samplerDepthCompare.size() == binding.count && binding.samplerIntegerBorder.size() == binding.count, "sampler table binding is malformed");
    Require(context.samplerTableCapacity != 0, "sampler tables need runtimeDescriptorArray and descriptorBindingPartiallyBound, which the device lacks");
    const VkDescriptorBindingFlags samplerTableFlags = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | (context.samplerTableUpdateAfterBind ? VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT : 0);
    Binding item{{binding.binding, VK_DESCRIPTOR_TYPE_SAMPLER, context.samplerTableCapacity, flags, nullptr}, {}, {}, samplerTableFlags};
    static const bool noSamplerCache = std::getenv("APS5_NO_SAMPLER_CACHE") != nullptr;
    for (std::uint32_t first = 0; first < binding.count; ) {
        Require(first + Abi::SamplerEntryElements <= binding.count, "sampler table binding is malformed");
        for (std::uint32_t offset = 0; offset < Abi::SamplerEntryElements; ++offset) Require(!binding.samplerIntegerBorder.at(first + offset), "sampler table binding is malformed");
        const bool hasIntegerBorder = first + Abi::SamplerBorderEntryElements <= binding.count && binding.samplerIntegerBorder.at(first + Abi::SamplerEntryElements);
        const std::uint32_t entryElements = hasIntegerBorder ? Abi::SamplerBorderEntryElements : Abi::SamplerEntryElements;
        const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(first) * 4u, 4u);
        std::string rejected;
        if (first + entryElements > context.samplerTableCapacity) rejected = "the sampler table exceeds the device's capacity of " + std::to_string(context.samplerTableCapacity) + " samplers";
        const float anisotropyLimit = context.limits.maxSamplerAnisotropy;
        const float lodBiasLimit = context.limits.maxSamplerLodBias;
        std::string verdictKey(reinterpret_cast<const char*>(&anisotropyLimit), sizeof(anisotropyLimit));
        verdictKey.append(reinterpret_cast<const char*>(&lodBiasLimit), sizeof(lodBiasLimit));
        for (const bool capability : {context.samplerAnisotropy, context.samplerFilterMinmax, context.samplerMirrorClampToEdge, context.nonSeamlessCubeMap}) verdictKey.push_back(capability ? '1' : '0');
        verdictKey.push_back(static_cast<char>('0' + entryElements));
        verdictKey.append(reinterpret_cast<const char*>(binding.guestDescriptor.data() + static_cast<std::size_t>(first) * 4u), static_cast<std::size_t>(entryElements) * 4u * sizeof(std::uint32_t));
        for (std::uint32_t element = first; element < first + entryElements; ++element) verdictKey.push_back(binding.samplerDepthCompare.at(element) ? '1' : '0');
        for (std::uint32_t element = first; element < first + entryElements; ++element) verdictKey.push_back(binding.samplerIntegerBorder.at(element) ? '1' : '0');
        static std::mutex verdictMutex;
        static std::unordered_map<std::string, std::string> verdicts;
        bool known = false;
        if (rejected.empty()) {
            std::lock_guard lock(verdictMutex);
            if (const auto found = verdicts.find(verdictKey); found != verdicts.end()) {
                rejected = found->second;
                known = true;
            }
        }
        for (std::uint32_t element = first; !known && rejected.empty() && element < first + entryElements; ++element) {
            try {
                const auto elementWords = std::span<const std::uint32_t, 4>(binding.guestDescriptor.data() + static_cast<std::size_t>(element) * 4u, 4u);
                const bool integerBorder = binding.samplerIntegerBorder.at(element);
                auto resource = DecodeSamplerResource(elementWords, false, false, integerBorder);
                for (std::uint32_t axis = 0u; axis < 3u; ++axis) {
                    const auto clamp = (elementWords[0] >> (axis * 3u)) & 7u;
                    Require(clamp != 4u && clamp != 5u && clamp != 7u, "a sampler table entry using half-border or mirrored-border addressing needs guest border coordinate handling, which is not implemented");
                }
                resource.compareEnable = binding.samplerDepthCompare.at(element);
                Sampler::Validate(context, resource);
                Require(!Sampler::ShaderAppliesLodBias(resource), "a sampler table entry with a LOD bias beyond the sampler limit needs a per-entry shader bias, which is not implemented");
                Require(!Sampler::ReadsOpaqueBlackBorder(resource), "a sampler table entry with an opaque black border needs dynamic texture BC-swizzle pairing, which is not implemented");
                Require(!SingleLevelSamplerWords(elementWords, true, false).has_value(), "a sampler table entry with anisotropic ANISO_OVERRIDE needs dynamic texture mip-level pairing, which is not implemented");
            } catch (const std::runtime_error& error) {
                rejected = error.what();
            }
        }
        if (!known && first + entryElements <= context.samplerTableCapacity) {
            std::lock_guard lock(verdictMutex);
            if (verdicts.size() >= 65536u) verdicts.clear();
            verdicts.emplace(std::move(verdictKey), rejected);
        }
        if (!rejected.empty()) {
            table.samplerRejections.emplace_back(first, rejectTableElement(table, words, rejected));
            item.imageAllocations.insert(item.imageAllocations.end(), entryElements, std::numeric_limits<std::size_t>::max());
            first += entryElements;
            continue;
        }
        for (std::uint32_t element = first; element < first + entryElements; ++element) {
            const auto elementWords = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * 4u, 4u);
            const bool compareEnable = binding.samplerDepthCompare.at(element);
            const bool integerBorder = binding.samplerIntegerBorder.at(element);
            if (context.samplerCache != nullptr && !noSamplerCache) {
                samplers.push_back(context.samplerCache->Get(context, elementWords, compareEnable, false, false, integerBorder));
            } else {
                auto resource = DecodeSamplerResource(elementWords, false, false, integerBorder);
                resource.compareEnable = compareEnable;
                samplers.push_back(std::make_shared<Sampler>(context, resource));
            }
            samplerSources.push_back({{elementWords[0], elementWords[1], elementWords[2], elementWords[3]}, compareEnable, false, integerBorder});
            item.imageAllocations.push_back(samplers.size() - 1u);
        }
        first += entryElements;
    }
    const auto setSamplers = context.samplerTableUpdateAfterBind ? context.descriptorIndexingLimits.maxDescriptorSetUpdateAfterBindSamplers : context.limits.maxDescriptorSetSamplers;
    Require(samplers.size() <= setSamplers, "pipeline sampler descriptors exceed device limits");
    bindings.push_back(std::move(item));
}

namespace {

void noteVariantSurface(const GuestTextureResource& chosen, std::span<const std::uint32_t> representatives, std::span<const std::size_t> elementTextures, std::uint32_t representative) {
    const auto address = chosen.baseAddress;
    static std::mutex mutex;
    static std::unordered_set<std::uint64_t> seen;
    {
        std::lock_guard lock(mutex);
        if (seen.size() >= 4096u || !seen.insert(address).second) return;
    }
    std::size_t members = 1;
    for (std::size_t element = 0; element < representatives.size() && element < elementTextures.size(); ++element) {
        if (representatives[element] == representative && elementTextures[element] == elementTextures[representative]) ++members;
    }
    TextureCounts().variantSurfaces.fetch_add(1, std::memory_order_relaxed);
    std::fprintf(stderr, "[textures] surface 0x%llx has %zu dynamic-resolution variants in one image table; they share the %ux%u texture\n", static_cast<unsigned long long>(address), members, chosen.width, chosen.height);
}

std::uint64_t sampledVariantBytes(const ShaderRecompiler::DescriptorBinding& binding, std::uint32_t element) {
    const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * 8u, 8u);
    std::array<std::uint32_t, 8> narrowed{};
    return SurfaceGuestBytes(DecodeTextureResource(firstLayerWords(words, binding.imageShapes.at(element), narrowed, false)));
}

bool variantKeysShared(const Context& context, const ShaderRecompiler::DescriptorBinding& binding, std::uint32_t chosen, std::uint32_t member, std::uint64_t dccAddress, VariantKeySpan* span) {
    if (dccAddress == 0) return true;
    try {
        const auto chosenBytes = sampledVariantBytes(binding, chosen);
        const auto memberBytes = sampledVariantBytes(binding, member);
        const auto chosenKeys = DccKeyBytes(chosenBytes);
        const auto memberKeys = DccKeyBytes(memberBytes);
        if (chosenKeys == memberKeys) return true;
        if (chosenKeys == 0 || memberKeys == 0) return false;
        const auto wider = std::max(chosenBytes, memberBytes);
        CompletePendingCpuWrites(context, dccAddress, DccKeyBytes(wider));
        const auto keys = provedVariantKeys(dccAddress, wider);
        const bool shared = keys != DccKeys::Mixed && keys != DccKeys::Unreadable;
        if (span != nullptr) *span = {dccAddress, wider, keys, !shared};
        return shared;
    } catch (const std::runtime_error&) {
        return false;
    }
}

std::vector<std::uint32_t> variantRepresentatives(const Context& context, const ShaderRecompiler::DescriptorBinding& binding, std::uint64_t elementBase, std::uint64_t capacity, VariantProof* proof) {
    struct Member {
        std::uint32_t element;
        GuestTextureResource resource;
    };
    std::map<std::tuple<GuestTextureResource, std::uint32_t, std::uint32_t>, std::vector<Member>> families;
    for (std::uint32_t element = 0; element < binding.count && elementBase + element < capacity; ++element) {
        if (element < binding.imageWritten.size() && binding.imageWritten[element]) continue;
        const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * 8u, 8u);
        if (IsNullTextureResource(words)) continue;
        const auto decoded = TryDecodeTextureResource(words);
        if (decoded.rejection) continue;
        const auto& resource = decoded.resource;
        auto family = resource;
        family.width = family.height = family.linearPitch = family.gcnPitch = 0;
        families[{family, ShaderRecompiler::DepthBitsTextureWidth(words[1], words[3]), ShaderRecompiler::GcnGuestShaders() ? 0u : (words[6] >> 21u) & 1u}].push_back({element, resource});
    }
    std::vector<std::uint32_t> representatives;
    for (const auto& [key, members] : families) {
        const auto& first = members.front().resource;
        const auto otherExtent = [&](const Member& member) { return member.resource.width != first.width || member.resource.height != first.height; };
        if (std::none_of(members.begin(), members.end(), otherExtent)) continue;
        if (representatives.empty()) representatives.assign(binding.count, NoRepresentative);
        const auto withExtent = [&](std::uint32_t width, std::uint32_t height) {
            return std::find_if(members.begin(), members.end(), [&](const Member& member) { return member.resource.width == width && member.resource.height == height; });
        };
        auto chosen = members.end();
        const auto record = StorageTexture::LastWrite(first.baseAddress);
        if (proof != nullptr) noteVariantWrite(proof->writes, {first.baseAddress, record});
        if (record && record->tileMode == first.tileMode && (record->dimension == first.dimension || record->dimension == StorageDimension(first)) && BytesPerElement(record->format) == BytesPerElement(first.format)) chosen = withExtent(record->width, record->height);
        if (chosen == members.end()) {
            if (const auto depth = ActiveDepthExtent(context.device, first.baseAddress)) chosen = withExtent(depth->width, depth->height);
        }
        if (chosen == members.end()) {
            std::uint64_t chosenBytes = 0;
            std::uint64_t chosenExtent = 0;
            for (auto member = members.begin(); member != members.end(); ++member) {
                try {
                    const auto bytes = DescribeSurface(member->resource).guestBytes;
                    const auto extent = static_cast<std::uint64_t>(member->resource.width) * member->resource.height;
                    if (bytes < chosenBytes || (bytes == chosenBytes && extent <= chosenExtent) || !GuestMemory::Accessible(reinterpret_cast<const void*>(member->resource.baseAddress), static_cast<std::size_t>(bytes))) continue;
                    chosen = member;
                    chosenBytes = bytes;
                    chosenExtent = extent;
                } catch (const std::runtime_error&) {
                }
            }
            if (chosen == members.end()) continue;
        }
        for (const auto& member : members) {
            if (member.resource.width == chosen->resource.width && member.resource.height == chosen->resource.height) continue;
            if (binding.imageShapes.at(member.element) != binding.imageShapes.at(chosen->element) || binding.imageDepthCompare.at(member.element) != binding.imageDepthCompare.at(chosen->element)) continue;
            VariantKeySpan span;
            if (variantKeysShared(context, binding, chosen->element, member.element, first.dccAddress, &span)) representatives[member.element] = chosen->element;
            else if (proof != nullptr) noteVariantKeySpan(proof->keys, span);
        }
    }
    return representatives;
}

std::vector<std::uint32_t> arrayPartners(const ShaderRecompiler::DescriptorBinding& binding, std::uint64_t elementBase, std::uint64_t capacity) {
    struct Candidate {
        std::uint32_t element;
        std::array<std::uint32_t, 8> key;
    };
    std::map<std::array<std::uint32_t, 8>, std::uint32_t> flat;
    std::vector<Candidate> arrays;
    for (std::uint32_t element = 0; element < binding.count && elementBase + element < capacity; ++element) {
        if (element < binding.imageWritten.size() && binding.imageWritten[element]) continue;
        const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * 8u, 8u);
        if (IsNullSampledTextureResource(words)) continue;
        const auto decoded = TryDecodeTextureResource(words);
        if (decoded.rejection) continue;
        const auto& resource = decoded.resource;
        std::array<std::uint32_t, 8> key{};
        std::copy(words.begin(), words.end(), key.begin());
        key[3] &= ~(0xfu << 28u);
        const auto shape = binding.imageShapes.at(element);
        if (shape == ShaderRecompiler::DescriptorImageShape::Image2D && resource.dimension == TextureDimension::k2D) flat.emplace(key, element);
        else if (shape == ShaderRecompiler::DescriptorImageShape::Image2DArray && resource.dimension == TextureDimension::k2DArray && resource.baseArray == 0u && resource.depthOrLastArray == 0u) arrays.push_back({element, key});
    }
    std::vector<std::uint32_t> partners;
    for (const auto& candidate : arrays) {
        const auto found = flat.find(candidate.key);
        if (found == flat.end() || binding.imageDepthCompare.at(candidate.element) != binding.imageDepthCompare.at(found->second)) continue;
        if (partners.empty()) partners.assign(binding.count, NoRepresentative);
        partners[candidate.element] = found->second;
    }
    return partners;
}


struct ImageTableLayout {
    std::uint32_t count;
    std::uint64_t visible;
    bool gcn;
    std::vector<std::uint32_t> words;
    std::vector<ShaderRecompiler::DescriptorImageShape> shapes;
    ShaderRecompiler::ElementFlags written, depthCompare;
    bool mixedExtents;
    std::vector<std::uint32_t> partners;
};

bool sameLayout(const ImageTableLayout& entry, const ShaderRecompiler::DescriptorBinding& binding,
                std::uint64_t visible, bool gcn) {
    return entry.count == binding.count && entry.visible == visible && entry.gcn == gcn &&
           entry.words == binding.guestDescriptor && entry.shapes == binding.imageShapes &&
           entry.written == binding.imageWritten && entry.depthCompare == binding.imageDepthCompare;
}

bool resolveTableLayout(const Context& context, const ShaderRecompiler::DescriptorBinding& binding,
                        std::uint64_t base, std::uint64_t capacity,
                        std::vector<std::uint32_t>& representatives, std::vector<std::uint32_t>& partners, VariantProof& proof) {
    if (binding.count <= 1) return false;
    constexpr std::size_t maxElements = 16384;
    if (binding.count > maxElements || binding.guestDescriptor.size() > 8 * maxElements ||
        binding.imageShapes.size() > maxElements || binding.imageWritten.size() > maxElements ||
        binding.imageDepthCompare.size() > maxElements) {
        representatives = variantRepresentatives(context, binding, base, capacity, &proof);
        partners = arrayPartners(binding, base, capacity);
        return !representatives.empty();
    }
    struct LayoutTag {};
    auto& entries = HostThreadLocal<std::list<ImageTableLayout>, LayoutTag>();
    const auto visible = std::min<std::uint64_t>(binding.count, base < capacity ? capacity - base : 0);
    const bool gcn = ShaderRecompiler::GcnGuestShaders();
    const auto found = std::find_if(entries.begin(), entries.end(), [&](const auto& entry) {
        return sameLayout(entry, binding, visible, gcn);
    });
    if (found != entries.end()) {
        entries.splice(entries.begin(), entries, found);
        if (found->mixedExtents) representatives = variantRepresentatives(context, binding, base, capacity, &proof);
        else representatives.clear();
        partners = found->partners;
        return found->mixedExtents;
    }
    representatives = variantRepresentatives(context, binding, base, capacity, &proof);
    partners = arrayPartners(binding, base, capacity);
    if (entries.size() == 8) entries.pop_back();
    entries.push_front({binding.count, visible, gcn, binding.guestDescriptor, binding.imageShapes,
                        binding.imageWritten, binding.imageDepthCompare, !representatives.empty(), partners});
    return !representatives.empty();
}

}

namespace {

bool TableVramTraced() {
    static const bool traced = std::getenv("APS5_TRACE_TABLE_VRAM") != nullptr;
    return traced;
}

constexpr std::uint32_t TableVramEntries = 1024;

bool TableVramDue() {
    static std::atomic<std::uint64_t> lines{0};
    static std::atomic<std::int64_t> last{0};
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto previous = last.load(std::memory_order_relaxed);
    if (lines.load(std::memory_order_relaxed) >= 4 && now - previous < 1000) return false;
    if (!last.compare_exchange_strong(previous, now, std::memory_order_relaxed)) return false;
    lines.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool BlockCompressedView(VkFormat format) {
    return format >= VK_FORMAT_BC1_RGB_UNORM_BLOCK && format <= VK_FORMAT_BC7_SRGB_BLOCK;
}

std::uint64_t viewedTableGuestBytes(const SurfaceGeometry& geometry, std::uint64_t bytes, std::uint32_t levels) {
    std::uint64_t total = 0, viewed = 0;
    for (std::size_t level = 0; level < geometry.mips.size(); ++level) {
        const auto& mip = geometry.mips[level];
        auto footprint = mip.tiledSize;
        if (geometry.levelMajor && geometry.thick) {
            const auto next = level + 1u < geometry.mips.size() ? geometry.mips[level + 1u].tiledOffset : geometry.guestBytes;
            footprint = next - mip.tiledOffset;
        }
        total += footprint;
        if ((levels & (1u << level)) != 0) viewed += footprint;
    }
    return total == 0 ? bytes : static_cast<std::uint64_t>(static_cast<double>(bytes) * static_cast<double>(viewed) / static_cast<double>(total));
}

TableVramImage tableVramImage(const Context& context, const Texture& texture, const GuestTextureResource& resource, bool depthCompare) {
    TableVramImage image;
    image.base = resource.baseAddress;
    image.format = resource.format;
    const auto geometry = DescribeSurface(resource);
    image.guestBytes = geometry.guestBytes;
    for (std::uint32_t level = resource.baseLevel; level < resource.mipCount && level <= resource.lastLevel; ++level) image.viewedLevels |= 1u << level;
    image.viewedGuestBytes = viewedTableGuestBytes(geometry, image.guestBytes, image.viewedLevels);
    image.width = resource.width;
    image.height = resource.height;
    image.layers = (resource.depthOrLastArray << 16u) | (resource.baseArray << 4u) | static_cast<std::uint32_t>(resource.dimension);
    image.levels = (resource.mipCount << 16u) | (resource.baseLevel << 8u) | resource.lastLevel;
    image.swizzle = resource.dstSelX | (resource.dstSelY << 3u) | (resource.dstSelZ << 6u) | (resource.dstSelW << 9u);
    const auto* owner = texture.Owner();
    image.storageCopy = owner != nullptr && texture.StorageSource() != nullptr;
    image.depthCopy = texture.IsDepthCopy();
    image.depthCompare = depthCompare;
    const auto residency = depthCompare || SrgbExpandsToRgba8(context, resource.format) ? std::nullopt : MinLodResidentLevels(resource);
    image.residentLevels = residency.has_value() && residency->bytes < image.guestBytes;
    image.surface = resource;
    if (owner == nullptr && texture.StorageSource() != nullptr) {
        const auto& storage = *texture.StorageSource();
        image.surface = storage.Descriptor();
        image.base = image.surface.baseAddress;
        image.guestBytes = storage.GuestBytes();
        image.viewedGuestBytes = viewedTableGuestBytes(DescribeSurface(image.surface), image.guestBytes, image.viewedLevels);
        image.identity = &storage;
        image.kind = TableVramClass::StorageView;
        image.required = storage.AllocationBytes();
        image.allocated = storage.AllocationFootprint();
        image.standalone = storage.StandaloneAllocation();
        return image;
    }
    image.identity = owner != nullptr ? static_cast<const void*>(owner) : &texture;
    image.required = texture.AllocationBytes();
    image.allocated = image.required;
    if (owner == nullptr) return image;
    if (owner->allocation) {
        image.allocated = owner->allocation.Footprint();
        image.standalone = !owner->allocation.Slab();
    }
    if (IsBlockCompressed(resource.format)) image.kind = BlockCompressedView(texture.ViewFormat()) ? TableVramClass::CompressedKept : TableVramClass::Decompressed;
    else image.kind = SrgbExpandsToRgba8(context, resource.format) ? TableVramClass::Widened : TableVramClass::Uncompressed;
    return image;
}

}

void ShaderResources::resolveImageTables() {
    const auto none = [](const std::array<std::size_t, 2>& set) { return set[0] == std::numeric_limits<std::size_t>::max() && set[1] == std::numeric_limits<std::size_t>::max(); };
    if (none(tableBindings) && none(storageTableBindings)) return;
    const OverBudgetReclaimScope reclaimScope;
    auto& counters = TextureCounts();
    for (std::size_t set = 0; set < tableBindings.size(); ++set) {
        if (storageTableBindings[set] != std::numeric_limits<std::size_t>::max()) bindings[storageTableBindings[set]].imageAllocations.assign(std::min(tableElements[set], StorageTableCapacity(context)), std::numeric_limits<std::size_t>::max());
        if (tableBindings[set] != std::numeric_limits<std::size_t>::max()) bindings[tableBindings[set]].imageAllocations.assign(std::min(tableElements[set], context.imageTableCapacity), std::numeric_limits<std::size_t>::max());
    }
    for (auto& table : tableStages) {
        if (table.images == nullptr) continue;
        auto* item = tableBindings[table.set] != std::numeric_limits<std::size_t>::max() ? &bindings[tableBindings[table.set]] : nullptr;
        const auto& binding = *table.images;
        const PrecompareScope precompareScope;
        const auto faults = table.map[ShaderRecompiler::ImageTableAbi::HeaderElementFaults];
        VariantProof variantProof;
        const auto recordVariantProof = [&] {
            for (const auto& span : variantProof.keys) noteVariantKeySpan(variantKeySpans, span);
            for (const auto& write : variantProof.writes) noteVariantWrite(variantWrites, write);
        };
        const auto noteRejectedSampledKeys = [&](const GuestTextureResource& resource, std::uint64_t guestBytes) {
            if (resource.dccAddress == 0 || DccKeyBytes(guestBytes) == 0) return;
            if (std::none_of(variantProof.writes.begin(), variantProof.writes.end(), [&](const VariantWrite& write) { return write.base == resource.baseAddress; })) return;
            noteVariantKeySpan(variantProof.keys, {resource.dccAddress, guestBytes, provedVariantKeys(resource.dccAddress, guestBytes), true});
        };
        const auto stageSamplers = std::span<const std::shared_ptr<Sampler>>(samplers).subspan(table.firstSampler, table.samplerCount);
        table.elementTextures.assign(binding.count, std::numeric_limits<std::size_t>::max());
        const auto capacityMessage = [&] { return "the image table exceeds the device's capacity of " + std::to_string(context.imageTableCapacity) + " images"; };
        std::vector<std::uint32_t> samplerKey;
        for (std::uint32_t sampler = 0; sampler < table.samplerCount; ++sampler) {
            const auto& source = samplerSources.at(table.firstSampler + sampler);
            samplerKey.push_back(source.singleLevelImage);
            samplerKey.insert(samplerKey.end(), source.words.begin(), source.words.end());
            samplerKey.push_back((source.compareEnable ? 1u : 0u) | (source.unnormalized ? 2u : 0u) | (source.integerBorder ? 4u : 0u) | (source.scaled ? 8u : 0u) | (BorderMappingKey(source.borderMapping) << 4u));
        }
        std::vector<bool> representativeNeeded;
        std::unordered_map<std::uint32_t, GuestTextureResource> representativeSources;
        const auto markRepresentatives = [&] {
            representativeNeeded.assign(table.representatives.size(), false);
            for (const auto representative : table.representatives) {
                if (representative != NoRepresentative) representativeNeeded[representative] = true;
            }
        };
        const auto needsSource = [&](std::uint32_t element) {
            return element < representativeNeeded.size() && representativeNeeded[element];
        };
        const auto forcesSrgb = [&](std::uint32_t element, const GuestTextureResource& resource) {
            return ForcesDegammaOn(resource.format, binding.imageSamplers.at(element), stageSamplers);
        };
        const auto place = [&](std::uint32_t element, std::shared_ptr<Texture> texture, const GuestTextureResource& resource, std::uint64_t guestBytes, bool firstLayer) {
            if (needsSource(element)) representativeSources.emplace(element, resource);
            textures.push_back(std::move(texture));
            textureFirstLayer.push_back(firstLayer);
            textureBaseLevel.push_back(false);
            textureGamma.push_back(forcesSrgb(element, resource) ? 1u : 0u);
            describedRanges.push_back({"texture", resource.baseAddress, guestBytes, resource.width, resource.height, resource.format, static_cast<int>(resource.tileMode), resource.dccAddress, true});
            table.elementTextures[element] = textures.size() - 1u;
            item->imageAllocations[static_cast<std::size_t>(table.elementBase) + element] = textures.size() - 1u;
        };
        const auto refusal = [&](std::uint32_t element, std::span<const std::uint32_t> words, const std::shared_ptr<Texture>& texture, const GuestTextureResource& resource) -> std::string {
            try {
                RequireFilterMinmax(context, texture->ViewFormat(), binding.imageSamplers.at(element), stageSamplers);
                RequireBorderSwizzle(resource.bcSwizzle, binding.imageSamplers.at(element), stageSamplers);
                const bool forcedSrgb = forcesSrgb(element, resource);
                if (forcedSrgb && !texture->HasSrgbView()) Require(false, "a texture of guest format " + std::to_string(resource.format) + ", which is not sRGB and has no sRGB view, is sampled through a sampler that forces sRGB decoding, which is not implemented");
                static_cast<void>(CheckOpaqueBlackPairing(context, {{texture->ViewComponents(), forcedSrgb || IsSrgbViewFormat(texture->ViewFormat())}, {resource.dstSelX, resource.dstSelY, resource.dstSelZ, resource.dstSelW}}, binding.imageSamplers.at(element), stageSamplers));
                RequireDisablesDegammaOn(resource.format, binding.imageSamplers.at(element), stageSamplers);
                const auto numeric = ShaderRecompiler::DepthBitsTextureWidth(words[1], words[3]) != 0u ? ShaderRecompiler::IrTextureNumericClass::Float : ShaderRecompiler::SampledTextureNumericClass(static_cast<ShaderRecompiler::IrBufferFormat>(resource.format));
                const bool integerImage = HasStencil(texture->ViewFormat()) ? numeric == ShaderRecompiler::IrTextureNumericClass::Uint || numeric == ShaderRecompiler::IrTextureNumericClass::Sint : IntegerFormat(texture->ViewFormat());
                for (auto mask = binding.imageSamplers.at(element); mask != 0u; mask &= mask - 1u) {
                    const auto sampler = static_cast<std::uint32_t>(std::countr_zero(mask));
                    if (sampler >= stageSamplers.size()) break;
                    const auto& source = samplerSources.at(table.firstSampler + sampler);
                    const auto descriptor = DecodeSamplerResource(source.words, source.unnormalized, true, source.integerBorder, source.tableColor.has_value() ? &*source.tableColor : nullptr, source.scaled);
                    const bool border = descriptor.addressModeU == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER || descriptor.addressModeV == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER || descriptor.addressModeW == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
                    Require(!border || source.integerBorder == integerImage, "an image table entry's sampler border color numeric class disagrees with its sampled image class, which needs dynamic pairing and is not implemented");
                    const bool keepsAnisotropy = resource.samples == 1u && resource.baseLevel < resource.lastLevel && !source.singleLevelImage;
                    Require(keepsAnisotropy || !SingleLevelSamplerWords(source.words, true, false).has_value(), "an image table entry paired with anisotropic ANISO_OVERRIDE needs dynamic texture mip-level pairing, which is not implemented");
                }
            } catch (const std::runtime_error& error) {
                return error.what();
            }
            return {};
        };
        const auto bind = [&](std::uint32_t element, std::span<const std::uint32_t> words, std::shared_ptr<Texture> texture, const GuestTextureResource& resource, std::uint64_t guestBytes, bool firstLayer) -> std::string {
            auto message = refusal(element, words, texture, resource);
            if (!message.empty()) {
                noteRejectedSampledKeys(resource, guestBytes);
                table.map[faults + element] = rejectTableElement(table, words, message);
                return message;
            }
            place(element, std::move(texture), resource, guestBytes, firstLayer);
            return {};
        };
        std::vector<std::pair<GuestTextureResource, std::uint32_t>> borrowed;
        const auto bindSubstitute = [&](std::uint32_t element, std::uint32_t representative) {
            const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * 8u, 8u);
            const auto representativeWords = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(representative) * 8u, 8u);
            const auto index = table.elementTextures[representative];
            const auto source = representativeSources.find(representative);
            VariantKeySpan span;
            const auto dccAddress = source == representativeSources.end() ? DecodeTextureResource(representativeWords).dccAddress : source->second.dccAddress;
            const bool shared = variantKeysShared(context, binding, representative, element, dccAddress, &span);
            noteVariantKeySpan(variantProof.keys, span);
            if (!shared) return false;
            const auto message = index == std::numeric_limits<std::size_t>::max() || source == representativeSources.end() ? std::string("the dynamic-resolution variant this entry borrows from was rejected") : refusal(element, representativeWords, textures[index], source->second);
            if (!message.empty()) {
                table.map[faults + element] = rejectTableElement(table, words, message);
                counters.variantRejected.fetch_add(1, std::memory_order_relaxed);
                return true;
            }
            const auto own = DecodeTextureResource(words);
            table.map[faults + element] = ShaderRecompiler::ImageTableAbi::OwnExtentCode(std::max(own.width >> own.baseLevel, 1u), std::max(own.height >> own.baseLevel, 1u));
            if (forcesSrgb(element, source->second) != (textureGamma[index] == 1u)) {
                place(element, textures[index], source->second, SurfaceGuestBytes(source->second), textureFirstLayer[index]);
            } else {
                table.elementTextures[element] = index;
                item->imageAllocations[static_cast<std::size_t>(table.elementBase) + element] = index;
            }
            counters.variantSubstituted.fetch_add(1, std::memory_order_relaxed);
            borrowed.emplace_back(source->second, representative);
            return true;
        };
        struct DecodedEntry {
            GuestTextureResource resource{};
            std::uint64_t guestBytes = 0;
            bool firstLayer = false;
            std::string rejected;
        };
        const auto decodeEntry = [&](std::uint32_t element, std::span<const std::uint32_t> words) {
            DecodedEntry decoded;
            const auto texture = TryDecodeTextureResource(words);
            if (texture.rejection) {
                decoded.rejected = *texture.rejection;
                return decoded;
            }
            decoded.resource = texture.resource;
            const auto& resource = decoded.resource;
            const auto shape = binding.imageShapes.at(element);
            const bool depthCompare = element < binding.imageDepthCompare.size() && binding.imageDepthCompare[element];
            decoded.firstLayer = (shape == ShaderRecompiler::DescriptorImageShape::Image2D && (resource.dimension == TextureDimension::k2DArray || (depthCompare && resource.dimension == TextureDimension::k1DArray))) || (shape == ShaderRecompiler::DescriptorImageShape::Image1D && resource.dimension == TextureDimension::k1DArray);
            const bool depth1D = depthCompare && ((shape == ShaderRecompiler::DescriptorImageShape::Image2D && resource.dimension == TextureDimension::k1D) || (shape == ShaderRecompiler::DescriptorImageShape::Image2DArray && resource.dimension == TextureDimension::k1DArray));
            if (!decoded.firstLayer && !depth1D && !MatchesGuestDimension(shape, resource.dimension)) {
                decoded.rejected = "AGC graphics: guest texture dimension disagrees with the table entry's image shape (shape " + std::to_string(static_cast<int>(shape)) + ", dimension " + std::to_string(static_cast<int>(resource.dimension)) + ")";
                return decoded;
            }
            decoded.guestBytes = SurfaceGuestBytes(resource);
            if (!GuestMemory::Accessible(reinterpret_cast<const void*>(resource.baseAddress), 1u)) {
                decoded.rejected = "AGC graphics: the table entry's surface at 0x" + HexText(resource.baseAddress) + " (0x" + HexText(decoded.guestBytes) + " bytes) is not mapped at its base address";
                return decoded;
            }
            static_cast<void>(ResolveTextureFormat(resource.format));
            return decoded;
        };
        struct SampledEntry {
            std::array<std::uint32_t, 8> words{};
            GuestTextureResource resource{};
            std::uint64_t guestBytes = 0;
            VkComponentMapping components{};
            bool depthCompare = false;
        };
        const auto prepareSampled = [&](std::uint32_t element, std::span<const std::uint32_t> words, const DecodedEntry& decoded) {
            SampledEntry sampled;
            sampled.resource = decoded.resource;
            sampled.guestBytes = decoded.guestBytes;
            std::array<std::uint32_t, 8> narrowed{};
            const auto sampledWords = firstLayerWords(words, binding.imageShapes.at(element), narrowed, true);
            std::copy(sampledWords.begin(), sampledWords.end(), sampled.words.begin());
            if (sampledWords.data() != words.data()) {
                sampled.resource = DecodeTextureResource(sampledWords);
                sampled.guestBytes = SurfaceGuestBytes(sampled.resource);
            }
            CompletePendingCpuWrites(context, sampled.resource.baseAddress, static_cast<std::size_t>(sampled.guestBytes));
            if (sampled.resource.dccAddress != 0) CompletePendingCpuWrites(context, sampled.resource.dccAddress, DccKeyBytes(sampled.guestBytes));
            sampled.components = ViewComponents(sampled.resource);
            sampled.depthCompare = binding.imageDepthCompare.at(element);
            return sampled;
        };
        const auto lookupSampled = [&](std::uint32_t element, const SampledEntry& sampled) {
            const VkImageViewType multisampleViewType = binding.imageShapes.at(element) == ShaderRecompiler::DescriptorImageShape::Image2DMultisampleArray ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
            return cachedTableTexture(context, sampled.words, sampled.resource, sampled.components, sampled.guestBytes, sampled.depthCompare, multisampleViewType);
        };
        const auto resolveLive = [&](std::uint32_t element, std::span<const std::uint32_t> words) -> std::string {
            DecodedEntry decoded;
            try {
                decoded = decodeEntry(element, words);
            } catch (const std::runtime_error& error) {
                decoded.rejected = error.what();
            }
            if (!decoded.rejected.empty()) {
                table.map[faults + element] = rejectTableElement(table, words, decoded.rejected);
                return decoded.rejected;
            }
            const auto sampled = prepareSampled(element, words, decoded);
            std::shared_ptr<Texture> texture;
            try {
                texture = lookupSampled(element, sampled);
            } catch (const std::runtime_error& error) {
                noteRejectedSampledKeys(sampled.resource, sampled.guestBytes);
                table.map[faults + element] = rejectTableElement(table, words, error.what());
                return error.what();
            }
            return bind(element, sampled.words, std::move(texture), sampled.resource, sampled.guestBytes, decoded.firstLayer);
        };
        const auto resolveAlone = [&](std::uint32_t element) {
            table.representatives[element] = NoRepresentative;
            const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * 8u, 8u);
            unresolvedLiveTableEntry |= !resolveLive(element, words).empty();
        };
        const auto flushTableKeys = [&](const auto& wanted) {
            if (!TableKeyFlushEnabled() || !GuestMemory::GpuMutex().HeldByThisThread()) return;
            std::vector<std::pair<std::uint64_t, std::uint64_t>> keyRanges;
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                if (static_cast<std::uint64_t>(table.elementBase) + element >= context.imageTableCapacity) continue;
                if (element < binding.imageWritten.size() && binding.imageWritten[element]) continue;
                if (!wanted(element)) continue;
                const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * 8u, 8u);
                DecodedEntry decoded;
                try {
                    decoded = decodeEntry(element, words);
                } catch (const std::runtime_error&) {
                    continue;
                }
                if (!decoded.rejected.empty() || decoded.resource.dccAddress == 0 || decoded.guestBytes == 0) continue;
                keyRanges.emplace_back(decoded.resource.dccAddress, decoded.resource.dccAddress + DccKeyBytes(decoded.guestBytes));
            }
            static_cast<void>(FlushTableKeys(keyRanges));
        };
        const auto precompareElements = [&](const auto& wanted, const ReusedTable* previous = nullptr) {
            if (RuntimeSwitches::Set(RuntimeSwitch::NoParallelTableCompare) || binding.count < ParallelTableMinimumEntries) return;
            std::vector<PrecompareCandidate> candidates;
            candidates.reserve(binding.count);
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                if (!wanted(element)) continue;
                if (static_cast<std::uint64_t>(table.elementBase) + element >= context.imageTableCapacity) continue;
                if (element < binding.imageWritten.size() && binding.imageWritten[element]) continue;
                if (previous != nullptr && element < previous->elements.size() && previous->elements[element].compared) {
                    const auto& entry = previous->elements[element];
                    candidates.push_back({entry.key, entry.resource.baseAddress, entry.guestBytes});
                    continue;
                }
                const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * 8u, 8u);
                try {
                    const auto decoded = decodeEntry(element, words);
                    if (!decoded.rejected.empty()) continue;
                    const auto sampled = prepareSampled(element, words, decoded);
                    candidates.push_back({MakeTextureKey(context.device, sampled.words, sampled.components, sampled.depthCompare), sampled.resource.baseAddress, sampled.guestBytes});
                } catch (const std::runtime_error&) {
                }
            }
            PrecompareLookups(candidates);
        };
        const auto traceVram = [&](const char* outcome) {
            if (item == nullptr || !TableVramTraced() || binding.count < TableVramEntries || !TableVramDue()) return;
            std::vector<TableVramImage> images;
            images.reserve(binding.count);
            std::uint64_t bound = 0;
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                const auto index = table.elementTextures[element];
                if (index == std::numeric_limits<std::size_t>::max() || textures[index] == nullptr) continue;
                ++bound;
                const auto source = table.representatives.empty() || table.representatives[element] == NoRepresentative ? element : table.representatives[element];
                std::array<std::uint32_t, 8> narrowed{};
                const auto words = firstLayerWords(std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(source) * 8u, 8u), binding.imageShapes.at(source), narrowed, false);
                try {
                    images.push_back(tableVramImage(context, *textures[index], DecodeTextureResource(words), binding.imageDepthCompare.at(source)));
                } catch (const std::runtime_error&) {
                }
            }
            AgcDriver::ProfilePrint_nid_no_patch("%s\n", TableVramLine(binding.count, outcome, bound, SummarizeTableVram(std::move(images))).c_str());
        };
        const auto state = CurrentTableState();
        const auto buildEpoch = GuestMemory::ThreadCollectEpoch();
        const auto buildSince = GuestMemory::CollectSince();
        std::vector<std::shared_ptr<Texture>> cached;
        const bool storageTable = std::find(binding.imageWritten.begin(), binding.imageWritten.end(), true) != binding.imageWritten.end();
        auto reused = storageTable || item == nullptr ? nullptr : TakeReusedTable(context.device, binding, buildEpoch);
        if (reused != nullptr && AnyPendingCpuWrites(context)) {
            bool landed = false;
            for (const auto& entry : reused->elements) {
                if (!entry.rejected && CompletePendingCpuWrites(context, entry.resource.baseAddress, static_cast<std::size_t>(entry.guestBytes))) landed = true;
            }
            for (const auto& span : reused->variantProof.keys) {
                if (CompletePendingCpuWrites(context, span.dccAddress, DccKeyBytes(span.bytes))) landed = true;
            }
            if (landed && !RebaseTable(*reused, CurrentTableState())) reused = nullptr;
        }
        if (reused != nullptr && !reused->representatives.empty() && reused->representatives != variantRepresentatives(context, binding, table.elementBase, context.imageTableCapacity)) reused = nullptr;
        if (reused != nullptr && TableCurrent(*reused) && CachedTableTextures(*reused, cached)) {
            logTableLookups(*reused, cached);
            table.representatives = reused->representatives;
            variantProof = reused->variantProof;
            markRepresentatives();
            const bool replay = TableReplay() && reused->replayable && reused->imageSamplers == binding.imageSamplers && reused->samplers == samplerKey;
            if (!replay) reused->bound.assign(binding.count, {});
            flushTableKeys([&](std::uint32_t element) { return reused->elements[element].live && !reused->elements[element].compared; });
            precompareElements([&](std::uint32_t element) {
                const auto& entry = reused->elements[element];
                return entry.live && !entry.rejected && !entry.substitute && !entry.partner;
            }, reused.get());
            const auto releasedSerial = DepthSurfacesReleased();
            const bool serialsHeld = reused->state.claims == MultisampleClaimSerial() && reused->releasedSerial == releasedSerial;
            std::vector<std::shared_ptr<Texture>> proved;
            if (serialsHeld && !RuntimeSwitches::Set(RuntimeSwitch::NoTableCompareSkip) && !RuntimeSwitches::Set(RuntimeSwitch::NoParallelTableCompare) && binding.count >= ParallelTableMinimumEntries && std::any_of(reused->elements.begin(), reused->elements.end(), [](const ReusedTableElement& entry) { return entry.compared; })) {
                proved.assign(binding.count, nullptr);
                SkipComparedLookups(*reused, proved);
            }
            auto next = cached.begin();
            bool resolvedAlone = false;
            for (std::uint32_t position = 0; position < binding.count; ++position) {
                const auto element = reused->order.empty() ? position : reused->order[position];
                const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * 8u, 8u);
                const auto& entry = reused->elements[element];
                if (static_cast<std::uint64_t>(table.elementBase) + element >= context.imageTableCapacity) {
                    if (!entry.rejected && !entry.live && !entry.substitute && !entry.partner) ++next;
                    table.map[faults + element] = rejectTableElement(table, words, capacityMessage());
                } else if (entry.rejected) {
                    table.map[faults + element] = rejectTableElement(table, words, entry.message);
                } else if (entry.substitute) {
                    continue;
                } else if (entry.partner) {
                    const auto index = table.elementTextures[entry.representative];
                    const auto partnerWords = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(entry.representative) * 8u, 8u);
                    if (index != std::numeric_limits<std::size_t>::max() && textures[index] != nullptr && textures[index]->HasArrayView() && !forcesSrgb(element, DecodeTextureResource(partnerWords))) {
                        const auto partnerResource = DecodeTextureResource(partnerWords);
                        reused->bound[element] = bind(element, words, textures[index], partnerResource, DescribeSurface(partnerResource).guestBytes, false);
                        if (reused->bound[element].empty()) {
                            arrayViewTextures.insert(textures.size() - 1u);
                            counters.arrayViewsShared.fetch_add(1, std::memory_order_relaxed);
                        }
                    } else {
                        reused->bound[element] = resolveLive(element, words);
                    }
                    unresolvedLiveTableEntry |= !reused->bound[element].empty();
                } else if (entry.live) {
                    std::string message;
                    if (element < proved.size() && proved[element] != nullptr) {
                        std::array<std::uint32_t, 8> narrowed{};
                        message = bind(element, firstLayerWords(words, binding.imageShapes.at(element), narrowed, true), std::move(proved[element]), entry.resource, entry.guestBytes, entry.firstLayer);
                    } else {
                        message = resolveLive(element, words);
                        if (entry.compared) {
                            auto& remembered = reused->elements[element];
                            const auto index = table.elementTextures[element];
                            const auto& log = lookupLog();
                            const auto* looked = log.empty() ? nullptr : &log.back();
                            if (!message.empty() || index == std::numeric_limits<std::size_t>::max() || looked == nullptr || looked->clamped || looked->object != textures[index].get() || looked->source != nullptr || looked->generation != 0 || looked->keys != DccKeys::Uncompressed || looked->depth || !looked->committed.empty() || looked->resource.baseAddress != remembered.resource.baseAddress || looked->bytes != remembered.guestBytes) remembered.compared = false;
                            else remembered.texture = textures[index];
                        }
                    }
                    unresolvedLiveTableEntry |= !message.empty();
                    if (!replay) reused->bound[element] = std::move(message);
                } else {
                    if (!replay) {
                        reused->bound[element] = bind(element, words, std::move(*next++), entry.resource, entry.guestBytes, entry.firstLayer);
                    } else if (!reused->bound[element].empty()) {
                        ++next;
                        table.map[faults + element] = rejectTableElement(table, words, reused->bound[element]);
                    } else {
                        place(element, std::move(*next++), entry.resource, entry.guestBytes, entry.firstLayer);
                    }
                }
            }
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                const auto& entry = reused->elements[element];
                if (!entry.substitute || static_cast<std::uint64_t>(table.elementBase) + element >= context.imageTableCapacity) continue;
                if (!bindSubstitute(element, entry.representative)) {
                    resolveAlone(element);
                    resolvedAlone = true;
                }
            }
            if (!serialsHeld && DepthSurfacesReleased() == releasedSerial) reused->releasedSerial = releasedSerial;
            for (const auto& [resource, representative] : borrowed) {
                noteVariantSurface(resource, table.representatives, table.elementTextures, representative);
            }
            recordVariantProof();
            if (!replay) {
                reused->imageSamplers = binding.imageSamplers;
                reused->samplers = samplerKey;
                reused->replayable = static_cast<std::uint64_t>(table.elementBase) + binding.count <= context.imageTableCapacity;
            }
            if (resolvedAlone) reused->replayable = false;
            (replay ? counters.tablesReplayed : counters.tablesReused).fetch_add(1, std::memory_order_relaxed);
            traceVram(replay ? "replayed" : "reused");
            RememberTable(std::move(reused));
            continue;
        }
        ReusedTable fresh;
        fresh.bound.assign(binding.count, {});
        fresh.releasedSerial = DepthSurfacesReleased();
        const bool compareSkip = !RuntimeSwitches::Set(RuntimeSwitch::NoTableCompareSkip) && !RuntimeSwitches::Set(RuntimeSwitch::NoParallelTableCompare) && binding.count >= ParallelTableMinimumEntries;
        bool reusable = TableReuseEnabled() && buildEpoch != 0;
        std::vector<std::uint32_t> partners;
        const bool mixedExtents = resolveTableLayout(context, binding, table.elementBase, context.imageTableCapacity, table.representatives, partners, variantProof);
        const auto& representatives = table.representatives;
        markRepresentatives();
        flushTableKeys([&](std::uint32_t element) { return representatives.empty() || representatives[element] == NoRepresentative; });
        std::vector<std::uint32_t> substitutes;
        std::vector<std::uint32_t> order;
        if (!partners.empty()) {
            order.reserve(binding.count);
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                if (partners[element] == NoRepresentative) order.push_back(element);
            }
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                if (partners[element] != NoRepresentative) order.push_back(element);
            }
        }
        precompareElements([&](std::uint32_t element) {
            return (representatives.empty() || representatives[element] == NoRepresentative) && (partners.empty() || partners[element] == NoRepresentative);
        });
        const auto record = [&](std::uint32_t element) -> ReusedTableElement& {
            if (fresh.elements.empty()) fresh.elements.resize(binding.count);
            return fresh.elements[element];
        };
        const auto isCandidate = [&](std::uint32_t element) { return !partners.empty() && partners[element] != NoRepresentative; };
        const auto candidateEntry = [&](std::uint32_t element) {
            ReusedTableElement candidate;
            candidate.partner = true;
            candidate.representative = partners[element];
            return candidate;
        };
        const auto recordRejected = [&](std::uint32_t element, const std::string& message) {
            unresolvedLiveTableEntry |= isCandidate(element) || needsSource(element);
            if (!reusable) return;
            if (isCandidate(element)) record(element) = candidateEntry(element);
            else if (needsSource(element)) record(element).live = true;
            else record(element) = ReusedTableElement{{}, {}, {}, 0, false, true, message};
        };
        for (std::uint32_t position = 0; position < binding.count; ++position) {
            const auto element = order.empty() ? position : order[position];
            const auto words = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(element) * 8u, 8u);
            const auto absolute = static_cast<std::uint64_t>(table.elementBase) + element;
            if (absolute >= context.imageTableCapacity) {
                table.map[faults + element] = rejectTableElement(table, words, capacityMessage());
                reusable = false;
                continue;
            }
            if (!representatives.empty() && representatives[element] != NoRepresentative) {
                if (reusable) {
                    ReusedTableElement substitute;
                    substitute.substitute = true;
                    substitute.representative = representatives[element];
                    record(element) = std::move(substitute);
                }
                substitutes.push_back(element);
                continue;
            }
            if (!partners.empty() && partners[element] != NoRepresentative) {
                const auto partner = partners[element];
                const auto index = table.elementTextures[partner];
                const auto partnerWords = std::span<const std::uint32_t>(binding.guestDescriptor).subspan(static_cast<std::size_t>(partner) * 8u, 8u);
                if (index != std::numeric_limits<std::size_t>::max() && textures[index] != nullptr && textures[index]->HasArrayView() && !forcesSrgb(element, DecodeTextureResource(partnerWords))) {
                    const auto partnerResource = DecodeTextureResource(partnerWords);
                    if (reusable) {
                        ReusedTableElement shared;
                        shared.partner = true;
                        shared.representative = partner;
                        record(element) = std::move(shared);
                    }
                    fresh.bound[element] = bind(element, words, textures[index], partnerResource, DescribeSurface(partnerResource).guestBytes, false);
                    unresolvedLiveTableEntry |= !fresh.bound[element].empty();
                    if (fresh.bound[element].empty()) {
                        arrayViewTextures.insert(textures.size() - 1u);
                        counters.arrayViewsShared.fetch_add(1, std::memory_order_relaxed);
                    }
                    continue;
                }
            }
            DecodedEntry decoded;
            try {
                decoded = decodeEntry(element, words);
            } catch (const std::runtime_error& error) {
                decoded.rejected = error.what();
            }
            if (!decoded.rejected.empty()) {
                table.map[faults + element] = rejectTableElement(table, words, decoded.rejected);
                recordRejected(element, decoded.rejected);
                continue;
            }
            const auto& resource = decoded.resource;
            const auto guestBytes = decoded.guestBytes;
            const bool firstLayer = decoded.firstLayer;
            const auto shape = binding.imageShapes.at(element);
            if (element < binding.imageWritten.size() && binding.imageWritten[element]) {
                reusable = false;
                const auto storageBinding = storageTableBindings[table.set];
                if (storageBinding == std::numeric_limits<std::size_t>::max()) {
                    table.map[faults + element] = rejectTableElement(table, words, "set " + std::to_string(table.set) + " has no image storage table, but the shader stores to its table element " + std::to_string(absolute));
                    continue;
                }
                if (absolute >= StorageTableCapacity(context)) {
                    table.map[faults + element] = rejectTableElement(table, words, "the stored table element " + std::to_string(absolute) + " of set " + std::to_string(table.set) + " is past the image storage table's capacity of " + std::to_string(StorageTableCapacity(context)) + " images");
                    continue;
                }
                CompletePendingCpuWrites(context, resource.baseAddress, static_cast<std::size_t>(guestBytes));
                if (resource.dccAddress != 0) CompletePendingCpuWrites(context, resource.dccAddress, DccKeyBytes(guestBytes));
                const auto mip = std::min(resource.baseLevel, resource.mipCount - 1u);
                if (resource.minLod > mip * 256u) {
                    table.map[faults + element] = rejectTableElement(table, words, "the table entry's storage T# clamps its minimum LOD above the level it addresses, which is not implemented");
                    continue;
                }
                const bool uintStorage = element < binding.imageUintStorage.size() && binding.imageUintStorage[element];
                try {
                    auto texture = cachedStorageTexture(context, words, resource, mip, guestBytes, true);
                    if (texture != nullptr) texture->StorageView(mip, firstLayer && texture->Descriptor().dimension != TextureDimension::k2D, uintStorage, shape == ShaderRecompiler::DescriptorImageShape::Image2DArray && texture->Descriptor().dimension == TextureDimension::k2D);
                    storageTextures.push_back(std::move(texture));
                } catch (const std::runtime_error& error) {
                    table.map[faults + element] = rejectTableElement(table, words, error.what());
                    continue;
                }
                storageMips.push_back(mip);
                storageKeys.push_back({resource.dccAddress, resource.dccAlphaOnMsb});
                storageFirstLayer.push_back(firstLayer && storageTextures.back()->Descriptor().dimension != TextureDimension::k2D);
                storageLayered.push_back(shape == ShaderRecompiler::DescriptorImageShape::Image2DArray && storageTextures.back()->Descriptor().dimension == TextureDimension::k2D);
                storageWritten.push_back(true);
                storageAtomic.push_back(element < binding.imageAtomic.size() && binding.imageAtomic[element]);
                storageAtomic64.push_back(element < binding.imageAtomic64.size() && binding.imageAtomic64[element]);
                storageUint.push_back(uintStorage);
                describedRanges.push_back({"storage", resource.baseAddress, guestBytes, resource.width, resource.height, resource.format, static_cast<int>(resource.tileMode), resource.dccAddress, true});
                bindings[storageBinding].imageAllocations[absolute] = storageTextures.size() - 1u;
                continue;
            }
            if (item == nullptr) {
                table.map[faults + element] = rejectTableElement(table, words, "a sampled image table entry has no sampled image table binding");
                reusable = false;
                continue;
            }
            const auto sampled = prepareSampled(element, words, decoded);
            std::shared_ptr<Texture> texture;
            try {
                texture = lookupSampled(element, sampled);
            } catch (const std::runtime_error& error) {
                noteRejectedSampledKeys(sampled.resource, sampled.guestBytes);
                table.map[faults + element] = rejectTableElement(table, words, error.what());
                recordRejected(element, error.what());
                continue;
            }
            bool liveEntry = false;
            if (reusable && isCandidate(element)) {
                record(element) = candidateEntry(element);
            } else if (reusable) {
                const auto& log = lookupLog();
                const auto* looked = log.empty() ? nullptr : &log.back();
                if (looked != nullptr && !looked->clamped && looked->object == texture.get() && looked->source == nullptr && looked->generation != 0 && looked->keys == DccKeys::Uncompressed && sampled.resource.dccAddress == 0) {
                    record(element) = ReusedTableElement{MakeTextureKey(context.device, sampled.words, sampled.components, sampled.depthCompare, TableEntryTakesViewClamp(context, sampled.resource)), texture, sampled.resource, sampled.guestBytes, firstLayer, false, {}};
                    fresh.queries.push_back({sampled.resource.baseAddress, static_cast<std::size_t>(sampled.guestBytes), looked->generation});
                    fresh.ranges.emplace_back(sampled.resource.baseAddress, sampled.resource.baseAddress + sampled.guestBytes);
                    fresh.shareable &= looked->resource.baseAddress == sampled.resource.baseAddress && looked->bytes == sampled.guestBytes;
                } else if (compareSkip && looked != nullptr && !looked->clamped && looked->object == texture.get() && looked->source == nullptr && looked->generation == 0 && looked->keys == DccKeys::Uncompressed && !looked->depth && looked->committed.empty() && sampled.resource.dccAddress == 0 && sampled.guestBytes != 0 && looked->resource.baseAddress == sampled.resource.baseAddress && looked->bytes == sampled.guestBytes) {
                    ReusedTableElement compared{MakeTextureKey(context.device, sampled.words, sampled.components, sampled.depthCompare), texture, sampled.resource, sampled.guestBytes, firstLayer, false, {}, true};
                    compared.compared = true;
                    record(element) = std::move(compared);
                    liveEntry = true;
                } else {
                    record(element) = ReusedTableElement{{}, {}, {}, 0, firstLayer, false, {}, true};
                    liveEntry = true;
                }
            }
            fresh.bound[element] = bind(element, sampled.words, std::move(texture), sampled.resource, sampled.guestBytes, firstLayer);
            unresolvedLiveTableEntry |= !fresh.bound[element].empty() && (liveEntry || isCandidate(element) || needsSource(element));
        }
        for (const auto element : substitutes) {
            if (!bindSubstitute(element, representatives[element])) {
                resolveAlone(element);
                reusable = false;
            }
        }
        for (const auto& [resource, representative] : borrowed) {
            noteVariantSurface(resource, table.representatives, table.elementTextures, representative);
        }
        recordVariantProof();
        counters.tablesResolved.fetch_add(1, std::memory_order_relaxed);
        const bool anyKept = std::any_of(fresh.elements.begin(), fresh.elements.end(), [](const ReusedTableElement& element) { return (!element.live || element.compared) && !element.partner; });
        if (reusable && anyKept && CurrentTableState() == state) {
            const auto serial = StorageTexture::PendingSerial();
            if (!StorageTexture::AnyPendingOverlaps(fresh.ranges) && StorageTexture::PendingSerial() == serial) {
                fresh.device = context.device;
                fresh.state = state;
                fresh.pendingSerial = serial;
                fresh.collectEpoch = buildEpoch;
                fresh.collectSince = buildSince;
                fresh.shareable &= !mixedExtents && !fresh.queries.empty() && std::none_of(fresh.elements.begin(), fresh.elements.end(), [](const ReusedTableElement& element) {
                    return element.rejected || element.substitute || element.partner;
                });
                if (fresh.shareable && std::none_of(fresh.elements.begin(), fresh.elements.end(), [](const ReusedTableElement& element) {
                    return element.resource.fmaskCmaskAddress != 0;
                })) {
                    auto mapped = fresh.ranges;
                    for (const auto& element : fresh.elements) {
                        if (element.compared) mapped.emplace_back(element.resource.baseAddress, element.resource.baseAddress + element.guestBytes);
                    }
                    fresh.mappingRanges = MergedTableRanges(std::move(mapped));
                }
                fresh.words = binding.guestDescriptor;
                fresh.shapes = binding.imageShapes;
                fresh.depthCompare = binding.imageDepthCompare;
                fresh.imageSamplers = binding.imageSamplers;
                fresh.samplers = std::move(samplerKey);
                fresh.replayable = static_cast<std::uint64_t>(table.elementBase) + binding.count <= context.imageTableCapacity;
                fresh.representatives = table.representatives;
                fresh.variantProof = std::move(variantProof);
                fresh.order = std::move(order);
                RememberTable(std::make_unique<ReusedTable>(std::move(fresh)));
            }
        }
        traceVram("built");
    }
    reportTextureCounters();
}

std::uint64_t SampledLookupKeyScans() {
    return sampledLookupKeyScans;
}

std::uint64_t SampledLookupKeyProofs() {
    return sampledLookupKeyProofs;
}

std::uint64_t SampledTexturesCleared() {
    return TextureCounts().cleared.load(std::memory_order_relaxed);
}

std::uint64_t SampledSnapshotsDigested() {
    return TextureCounts().digested.load(std::memory_order_relaxed);
}

std::uint64_t SampledTexturesImported() {
    return TextureCounts().imported.load(std::memory_order_relaxed);
}

TableVramMiss StorageViewMiss(const TableVramImage& view, const TableVramImage& other) {
    if (view.kind != TableVramClass::StorageView) return TableVramMiss::CopyBesideSnapshot;
    if (other.storageCopy) return other.depthCopy ? TableVramMiss::DepthCopy : TableVramMiss::OtherCopy;
    if (other.depthCompare) return TableVramMiss::DepthCompare;
    const auto& from = view.surface;
    const auto& sampled = other.surface;
    if (sampled.dccAddress != 0) return TableVramMiss::Dcc;
    if (other.residentLevels) return TableVramMiss::MinLod;
    if (IsBlockCompressed(sampled.format) || IsBlockCompressed(from.format) || IsRepackedTextureFormat(sampled.format) || BytesPerElement(sampled.format) != BytesPerElement(from.format) || BlockWidth(sampled.format) != BlockWidth(from.format)) return TableVramMiss::Format;
    if (sampled.width != from.width || sampled.height != from.height) return TableVramMiss::Extent;
    if (!SameSurfaceLayout(sampled, from)) return TableVramMiss::Pitch;
    if (sampled.tileMode != from.tileMode || sampled.pipeBankXor != from.pipeBankXor) return TableVramMiss::Tile;
    if (!ArrayLayersServeView(from, sampled)) return TableVramMiss::Layers;
    if (!LevelsLieAsInChain(sampled, from)) return TableVramMiss::Levels;
    return TableVramMiss::Fits;
}

TableVramSummary SummarizeTableVram(std::vector<TableVramImage> images) {
    std::sort(images.begin(), images.end(), [](const TableVramImage& left, const TableVramImage& right) { return std::less<const void*>{}(left.identity, right.identity); });
    auto unique = images.begin();
    for (auto first = images.begin(); first != images.end();) {
        auto after = std::next(first);
        auto levels = first->viewedLevels;
        while (after != images.end() && after->identity == first->identity) levels |= (after++)->viewedLevels;
        if (levels != first->viewedLevels) {
            first->viewedLevels = levels;
            first->viewedGuestBytes = viewedTableGuestBytes(DescribeSurface(first->surface), first->guestBytes, levels);
        }
        if (unique != first) *unique = std::move(*first);
        ++unique;
        first = after;
    }
    images.erase(unique, images.end());
    std::sort(images.begin(), images.end(), [](const TableVramImage& left, const TableVramImage& right) { return left.base != right.base ? left.base < right.base : left.guestBytes > right.guestBytes; });
    TableVramSummary summary;
    summary.images = images.size();
    std::uint64_t end = 0;
    std::optional<std::uint64_t> base;
    std::vector<const TableVramImage*> firsts;
    double unviewed = 0.0;
    const auto duplicate = [](const TableVramImage& first, const TableVramImage& image) {
        if (first.storageCopy != image.storageCopy || (first.kind == TableVramClass::StorageView) != (image.kind == TableVramClass::StorageView)) return TableVramDuplicate::StorageCopy;
        if (first.width != image.width || first.height != image.height) return TableVramDuplicate::Extent;
        if (first.layers != image.layers) return TableVramDuplicate::Layers;
        if (first.levels != image.levels) return TableVramDuplicate::Levels;
        if (first.swizzle != image.swizzle) return TableVramDuplicate::Swizzle;
        return TableVramDuplicate::Nothing;
    };
    for (const auto& image : images) {
        const auto kind = static_cast<std::size_t>(image.kind);
        ++summary.classImages[kind];
        summary.classGuest[kind] += image.guestBytes;
        summary.classAllocated[kind] += image.allocated;
        summary.guest += image.guestBytes;
        summary.viewedGuest += image.viewedGuestBytes;
        summary.required += image.required;
        summary.allocated += image.allocated;
        if (image.guestBytes != 0 && (image.kind == TableVramClass::StorageView || image.storageCopy)) unviewed += static_cast<double>(image.allocated) * static_cast<double>(image.guestBytes - std::min(image.viewedGuestBytes, image.guestBytes)) / static_cast<double>(image.guestBytes);
        if (image.standalone) {
            ++summary.standalone;
            summary.standalonePages += (image.allocated + 0xffffu) & ~std::uint64_t{0xffffu};
        }
        if (base != image.base) {
            ++summary.bases;
            base = image.base;
            firsts.clear();
        }
        if (image.base < end) summary.overlapping += image.allocated;
        const auto first = std::find_if(firsts.begin(), firsts.end(), [&](const TableVramImage* candidate) { return candidate->format == image.format; });
        if (first != firsts.end()) {
            summary.sameBaseFormat += image.allocated;
            const auto cause = static_cast<std::size_t>(duplicate(**first, image));
            summary.duplicates[cause] += image.allocated;
            ++summary.duplicateImages[cause];
            if (cause == static_cast<std::size_t>(TableVramDuplicate::StorageCopy)) {
                const bool viewFirst = (*first)->kind == TableVramClass::StorageView;
                const auto miss = static_cast<std::size_t>(StorageViewMiss(viewFirst ? **first : image, viewFirst ? image : **first));
                summary.misses[miss] += image.allocated;
                ++summary.missImages[miss];
            }
        } else {
            firsts.push_back(&image);
        }
        end = std::max(end, image.base + image.guestBytes);
    }
    summary.unviewed = static_cast<std::uint64_t>(unviewed);
    return summary;
}

std::string TableVramLine(std::uint32_t entries, const char* outcome, std::uint64_t bound, const TableVramSummary& summary) {
    const auto mib = [](std::uint64_t bytes) { return static_cast<double>(bytes) / 1048576.0; };
    constexpr std::array<const char*, static_cast<std::size_t>(TableVramClass::Count)> names{"bc-kept", "bc-decompressed", "uncompressed", "widened", "storage-viewed", "other"};
    constexpr std::array<const char*, static_cast<std::size_t>(TableVramDuplicate::Count)> causes{"storage view beside a copy or snapshot", "extent", "layers", "levels", "swizzle", "nothing"};
    constexpr std::array<const char*, static_cast<std::size_t>(TableVramMiss::Count)> misses{"depth copy", "other copy", "copy beside a snapshot", "depth compare", "DCC", "min-LOD residency", "format", "extent", "pitch", "tile", "layers", "levels", "fits"};
    char text[4096];
    auto length = std::snprintf(text, sizeof(text), "[table-vram] table of %u entries (%s): %llu bound, %llu images, %llu bases; guest %.1f MiB (viewed levels %.1f), required %.1f MiB, allocated %.1f MiB (%llu standalone, %.1f MiB at 64 KiB pages), unviewed levels ~%.1f MiB; overlapping another image %.1f MiB, same base and format %.1f MiB;", entries, outcome, static_cast<unsigned long long>(bound), static_cast<unsigned long long>(summary.images), static_cast<unsigned long long>(summary.bases), mib(summary.guest), mib(summary.viewedGuest), mib(summary.required), mib(summary.allocated), static_cast<unsigned long long>(summary.standalone), mib(summary.standalonePages), mib(summary.unviewed), mib(summary.overlapping), mib(summary.sameBaseFormat));
    for (std::size_t kind = 0; kind < names.size() && length > 0 && static_cast<std::size_t>(length) < sizeof(text); ++kind) {
        length += std::snprintf(text + length, sizeof(text) - static_cast<std::size_t>(length), " %s %llu %.1f/%.1f MiB", names[kind], static_cast<unsigned long long>(summary.classImages[kind]), mib(summary.classGuest[kind]), mib(summary.classAllocated[kind]));
    }
    for (std::size_t cause = 0; cause < causes.size() && length > 0 && static_cast<std::size_t>(length) < sizeof(text); ++cause) {
        length += std::snprintf(text + length, sizeof(text) - static_cast<std::size_t>(length), "%s %s %llu %.1f MiB", cause == 0 ? "; same base and format, differing in:" : ",", causes[cause], static_cast<unsigned long long>(summary.duplicateImages[cause]), mib(summary.duplicates[cause]));
    }
    for (std::size_t miss = 0; miss < misses.size() && length > 0 && static_cast<std::size_t>(length) < sizeof(text); ++miss) {
        length += std::snprintf(text + length, sizeof(text) - static_cast<std::size_t>(length), "%s %s %llu %.1f MiB", miss == 0 ? "; storage view beside, by why the other image is no view of it:" : ",", misses[miss], static_cast<unsigned long long>(summary.missImages[miss]), mib(summary.misses[miss]));
    }
    return std::string(text, length > 0 ? std::min(static_cast<std::size_t>(length), sizeof(text) - 1u) : 0u);
}

ImageTableReuseCounts ImageTableReuses() {
    const auto& counters = TextureCounts();
    return {counters.tablesReused.load(std::memory_order_relaxed) + counters.tablesReplayed.load(std::memory_order_relaxed), counters.tablesResolved.load(std::memory_order_relaxed), counters.tablesReplayed.load(std::memory_order_relaxed), counters.tableWritesKept.load(std::memory_order_relaxed), counters.tableWritesMade.load(std::memory_order_relaxed), counters.variantSurfaces.load(std::memory_order_relaxed), counters.variantSubstituted.load(std::memory_order_relaxed), counters.variantRejected.load(std::memory_order_relaxed), counters.arrayViewsShared.load(std::memory_order_relaxed), counters.tableEntryMemoHits.load(std::memory_order_relaxed), counters.precompared.load(std::memory_order_relaxed), counters.precompareUsed.load(std::memory_order_relaxed), counters.lookupsSkipped.load(std::memory_order_relaxed)};
}

void ShaderResources::finishImageTables() {
    namespace Abi = ShaderRecompiler::ImageTableAbi;
    if (tableStages.empty() && imageTableRanges.empty()) return;
    const auto overlaps = [](std::uint64_t base, std::uint64_t size, std::uint64_t address, std::uint64_t bytes) { return size != 0 && bytes != 0 && (base <= address ? address - base < size : base - address < bytes); };
    std::vector<BdaResources::ImageTableFaults> faults;
    for (auto& table : tableStages) {
        auto& map = table.map;
        for (const auto& [entry, code] : table.samplerRejections) map[map[Abi::HeaderSamplerFaults] + entry] = code;
        for (std::uint32_t index = 0; index < map[Abi::HeaderTableCount]; ++index) {
            const auto header = Abi::TableHeader(index);
            if (map[header + Abi::TableFault] != 0u) continue;
            const auto base = static_cast<std::uint64_t>(map[header + Abi::TableBaseLow]) | (static_cast<std::uint64_t>(map[header + Abi::TableBaseHigh]) << 32u);
            const auto size = static_cast<std::uint64_t>(map[header + Abi::TableSizeLow]) | (static_cast<std::uint64_t>(map[header + Abi::TableSizeHigh]) << 32u);
            const auto tableOverlaps = [&](std::uint64_t address, std::uint64_t bytes) {
                if (overlaps(base, size, address, bytes)) return true;
                if (index >= table.program->imageTableReadRanges.size()) return false;
                const auto& reads = table.program->imageTableReadRanges[index];
                return std::any_of(reads.begin(), reads.end(), [&](const auto& range) { return overlaps(range.first, range.second, address, bytes); });
            };
            std::vector<std::pair<std::uint64_t, std::uint64_t>> stores;
            for (const auto& allocation : allocations) {
                if (allocation.guest && allocation.written && tableOverlaps(allocation.address, allocation.size)) stores.emplace_back(allocation.address, allocation.size);
            }
            for (std::size_t image = 0; image < storageTextures.size(); ++image) {
                if (storageWritten[image] && storageTextures[image] != nullptr && tableOverlaps(storageTextures[image]->Descriptor().baseAddress, storageTextures[image]->GuestBytes())) stores.emplace_back(storageTextures[image]->Descriptor().baseAddress, storageTextures[image]->GuestBytes());
            }
            if (stores.empty()) continue;
            const auto poisonCode = Abi::PoisonCode(static_cast<std::uint32_t>(table.poison.size()));
            const auto records = index < table.program->imageTableRecords.size() ? table.program->imageTableRecords[index] : ShaderRecompiler::ImageTableRecordLayout{};
            const auto mapStart = static_cast<std::uint64_t>(map[header + Abi::TableMapStart]);
            const auto keys = static_cast<std::uint64_t>(map[header + Abi::TableKeyCount]);
            bool poisoned = true;
            if (records.stride != 0u && mapStart + keys <= map.size()) {
                poisoned = false;
                for (const auto& [address, bytes] : stores) {
                    const auto [first, past] = records.KeysOverlapping(address, bytes, keys);
                    for (auto key = first; key < past; ++key) map[mapStart + key] = poisonCode;
                    poisoned = poisoned || first < past;
                }
            } else {
                map[header + Abi::TableFault] = poisonCode;
            }
            if (!poisoned) continue;
            ShaderRecompiler::ImageTableEntryPoison poison{};
            poison.resource = index;
            poison.reason = static_cast<std::uint32_t>(Abi::PoisonReason::HeapWritten);
            table.poison.push_back(poison);
            table.messages.push_back(std::make_shared<const std::string>("the table at 0x" + HexText(base) + " is written by its own dispatch"));
            faultChecks = true;
        }
        map[Abi::HeaderPoisonCount] = static_cast<std::uint32_t>(table.poison.size());
        auto& allocation = allocations.at(table.mapAllocation);
        Require(allocation.buffer != nullptr && allocation.size == map.size() * sizeof(std::uint32_t), "image table map buffer disagrees with the map");
        std::memcpy(allocation.buffer->Bytes().data(), map.data(), allocation.size);
        faults.push_back({IrStage(table.stage), table.program->imageTableShader, table.poison, table.messages});
    }
    if (bda == nullptr) return;
    bda->SetImageTables(std::move(faults), std::move(imageTableRanges));
}

std::vector<PresyncSurface> ShaderResources::PresyncSurfaces() const {
    std::vector<PresyncSurface> surfaces;
    // A surface's lookup reads guest memory on the CPU unless it is served GPU-direct from a host
    // import: a storage image of imported memory uploads and refreshes from the import, and a
    // sampled texture of one views that image (SampledFromStorageEligible), so neither waits for
    // the producer.
    const auto consider = [&](std::uint32_t format, std::uint64_t address, std::uint64_t guestBytes, bool sampled) {
        const bool gpuDirect = sampled ? SampledFromStorageEligible(context, format, address, guestBytes) : HostImportCovers(context, address, static_cast<std::size_t>(guestBytes));
        if (!gpuDirect) surfaces.push_back({address, guestBytes, false});
    };
    const auto considerResource = [&](const GuestTextureResource& resource, std::uint64_t guestBytes, bool sampled) {
        const bool gpuDirect = sampled ? SampledFromStorageEligible(context, resource, guestBytes) : HostImportCovers(context, resource.baseAddress, static_cast<std::size_t>(guestBytes)) || StorageSegmentsServe(context, resource, guestBytes);
        if (!gpuDirect) surfaces.push_back({resource.baseAddress, guestBytes, false});
    };
    const auto considerImage = [&](const StorageTexture& image, std::uint64_t address, std::uint64_t guestBytes) {
        if (!HostImportCovers(context, address, static_cast<std::size_t>(guestBytes)) && !StorageSegmentsServe(context, image)) surfaces.push_back({address, guestBytes, false});
    };
    static const bool keyRanges = std::getenv("APS5_NO_DCC_PRESYNC") == nullptr;
    const auto considerKeys = [&](std::uint64_t dccAddress, std::uint64_t guestBytes) {
        const auto keyBytes = DccKeyBytes(guestBytes);
        if (keyRanges && dccAddress != 0 && keyBytes != 0) surfaces.push_back({dccAddress, keyBytes, true});
    };
    if (completed) {
        // A cached object (the resource cache): Revalidate repeats the lookups of the objects the
        // build made, which never change afterwards (a lookup returning another object fails the
        // revalidation instead), so the surfaces come from the build's own record of them. A
        // sampled texture viewing a storage image refreshes like that image; a snapshot texture
        // over an eligible surface is replaced by a view without reading. Storage images are
        // checked on their own surface (a mip chain can exceed the element's descriptor). Read
        // without the device lock: these members are fixed once the build completed.
        std::size_t textureIndex = 0;
        for (const auto& range : describedRanges) {
            if (std::strcmp(range.kind, "texture") == 0 && textureIndex < textures.size()) {
                const auto& texture = textures[textureIndex++];
                if (texture->ViewsStorageImage()) considerImage(*texture->SharedStorageSource(), range.address, range.bytes);
                else consider(range.format, range.address, range.bytes, true);
                considerKeys(range.dccAddress, range.bytes);
            }
        }
        for (std::size_t index = 0; index < storageTextures.size(); ++index) {
            if (storageTextures[index] == nullptr || (index != 0 && storageTextures[index] == storageTextures[index - 1])) continue;
            const auto& image = *storageTextures[index];
            considerImage(image, image.Descriptor().baseAddress, image.GuestBytes());
            considerKeys(image.Descriptor().dccAddress, image.GuestBytes());
        }
        return surfaces;
    }
    if (!imageRecords.empty()) {
        for (const auto& record : imageRecords) {
            if (!record.decoded) continue;
            considerResource(record.resource, record.guestBytes, record.sampled);
            considerKeys(record.resource.dccAddress, record.guestBytes);
        }
        return surfaces;
    }
    // Stage A has not run (an address-based build, or the pass is off): decoded from the shader.
    if (deferredCompute.program == nullptr) return surfaces;
    forEachImageElement(*deferredCompute.program, [&](const ShaderRecompiler::DescriptorBinding& binding, std::uint32_t, std::span<const std::uint32_t> words) {
        if (IsNullTextureResource(words)) return;
        const auto resource = DecodeTextureResource(words);
        const auto guestBytes = SurfaceGuestBytes(resource);
        considerResource(resource, guestBytes, binding.kind == ShaderRecompiler::DescriptorKind::SampledImage);
        considerKeys(resource.dccAddress, guestBytes);
    });
    for (const auto& binding : deferredCompute.program->bindings) {
        if (binding.role != ShaderRecompiler::DescriptorRole::ImageTable) continue;
        for (std::size_t element = 0; element < binding.guestDescriptor.size() / 8u; ++element) {
            try {
                const auto resource = DecodeTextureResource(std::span<const std::uint32_t>(binding.guestDescriptor).subspan(element * 8u, 8u));
                const auto guestBytes = SurfaceGuestBytes(resource);
                considerResource(resource, guestBytes, true);
                considerKeys(resource.dccAddress, guestBytes);
            } catch (const std::runtime_error&) {
            }
        }
    }
    return surfaces;
}

void ShaderResources::SnapshotProofBlocks(std::vector<std::pair<std::uint64_t, std::uint32_t>>& out) const {
    out.clear();
    const auto add = [&](std::uint64_t address, std::uint64_t bytes) {
        if (bytes == 0) return;
        for (auto block = address >> 16u; block <= (address + bytes - 1) >> 16u; ++block) out.emplace_back(block, 0u);
    };
    for (const auto& range : describedRanges) {
        add(range.address, range.bytes);
        if (range.dccAddress != 0) add(range.dccAddress, DccKeyBytes(range.bytes));
    }
    for (const auto& image : storageTextures) {
        if (image == nullptr) continue;
        add(image->Descriptor().baseAddress, image->GuestBytes());
        if (image->Descriptor().dccAddress != 0) add(image->Descriptor().dccAddress, DccKeyBytes(image->GuestBytes()));
    }
    for (const auto& region : directRegions) add(region.begin, region.end - region.begin);
    for (const auto& item : allocations) {
        if (item.guest) add(item.address - item.adjustment, item.size + item.adjustment);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    for (auto& [block, generation] : out) generation = GuestMemory::BlockGeneration(block);
}

bool ShaderResources::ProofBlocksUnchanged() const {
    if (!proofBlocksValid) return false;
    return std::all_of(proofBlocks.begin(), proofBlocks.end(), [](const auto& entry) { return GuestMemory::BlockGeneration(entry.first) == entry.second; });
}

void ShaderResources::KeepProofBlocks(std::vector<std::pair<std::uint64_t, std::uint32_t>>&& blocks) const {
    proofBlocks = std::move(blocks);
    proofBlocksValid = true;
}

std::uint32_t ShaderResources::ChangedBlockSource() const {
    for (const auto& [block, generation] : proofBlocks) {
        const auto now = GuestMemory::BlockGeneration(block);
        if (now != generation) return now & 0xfu;
    }
    return 15u;
}

void ShaderResources::ForgetProofBlocks() const {
    proofBlocksValid = false;
}

ShaderResources::~ShaderResources() {
    release();
}

std::shared_ptr<const TableDescriptors> ShaderResources::keptTable(std::size_t set, std::shared_ptr<const std::vector<std::weak_ptr<Texture>>>& held) noexcept {
    const auto& table = tableWrites[set];
    if (!table.written || KeptSets() == 0u || table.firstImage + table.images > descriptorImages.size()) return nullptr;
    try {
        if (held == nullptr) {
            std::vector<std::weak_ptr<Texture>> weak;
            weak.reserve(textures.size());
            for (const auto& texture : textures) {
                if (texture != nullptr) weak.push_back(texture);
            }
            held = std::make_shared<const std::vector<std::weak_ptr<Texture>>>(std::move(weak));
        }
        auto kept = std::make_shared<TableDescriptors>();
        kept->binding = table.binding;
        kept->runs = table.runs;
        kept->images.assign(descriptorImages.begin() + static_cast<std::ptrdiff_t>(table.firstImage), descriptorImages.begin() + static_cast<std::ptrdiff_t>(table.firstImage + table.images));
        kept->textures = held;
        return kept;
    } catch (...) {
        return nullptr;
    }
}

void ShaderResources::release() noexcept {
    // A set from the cache's pool chain goes back to it; a dedicated pool dies with its set.
    std::shared_ptr<const std::vector<std::weak_ptr<Texture>>> held;
    if (cacheAllocation.pool && context.descriptorCache != nullptr) context.descriptorCache->Free(cacheAllocation, keptTable(0, held));
    if (pool) context.Function<PFN_vkDestroyDescriptorPool>("vkDestroyDescriptorPool")(context.device, pool, nullptr);
    if (_layout && ownsLayout) context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(context.device, _layout, nullptr);
    if (fragment.cacheAllocation.pool && context.descriptorCache != nullptr) context.descriptorCache->Free(fragment.cacheAllocation, keptTable(1, held));
    if (fragment.pool) context.Function<PFN_vkDestroyDescriptorPool>("vkDestroyDescriptorPool")(context.device, fragment.pool, nullptr);
    if (fragment.layout && fragment.ownsLayout) context.Function<PFN_vkDestroyDescriptorSetLayout>("vkDestroyDescriptorSetLayout")(context.device, fragment.layout, nullptr);
    cacheAllocation = {};
    pool = VK_NULL_HANDLE;
    _set = VK_NULL_HANDLE;
    _layout = VK_NULL_HANDLE;
    fragment = {};
    tableWrites = {};
}

std::uint32_t ShaderResources::setOf(const Binding& binding) const {
    if (binding.set >= 0) return static_cast<std::uint32_t>(binding.set);
    return ResourceBindingSet(splitSets, binding.layout.binding);
}

VkDescriptorSetLayout ShaderResources::Layout() const {
    return _layout;
}

std::vector<VkDescriptorSetLayoutBinding> ShaderResources::LayoutBindings() const {
    std::vector<VkDescriptorSetLayoutBinding> result;
    for (const auto& binding : bindings) result.push_back(binding.layout);
    return result;
}

bool ShaderResources::LayoutUpdateAfterBind() const {
    return updateAfterBind;
}

ShaderResources::DrawBindings::~DrawBindings() {
    if (cache == nullptr) return;
    const auto release = [&](VkDescriptorSetLayout setLayout, DescriptorCache::SetAllocation& set) {
        if (set.set == VK_NULL_HANDLE) return;
        if (setLayout != VK_NULL_HANDLE) cache->Recycle(setLayout, std::move(set));
        else cache->Free(set);
    };
    release(layout, allocation);
    release(fragmentLayout, fragmentAllocation);
}

std::optional<std::vector<ShaderResources::MovedBuffer>> ShaderResources::MovedReadOnlyBuffers(std::span<const CompiledShader> shaders, Recorder& recorder, const ColorTarget* target) const {
    std::vector<MovedBuffer> moved;
    std::size_t movedBytes = 0;
    if ((_set == VK_NULL_HANDLE && fragment.set == VK_NULL_HANDLE) || (usesBda && !spaceReuse)) return moved;
    const auto* thin = ThinDrawWordsInUse();
    std::size_t bindingCursor = 0;
    const auto findBinding = [&](std::uint32_t bindingNumber) -> const Binding* {
        const auto count = bindings.size();
        for (std::size_t step = 0; step < count; ++step) {
            const auto pos = (bindingCursor + step) % count;
            if (bindings[pos].layout.binding == bindingNumber) {
                bindingCursor = (pos + 1) % count;
                return &bindings[pos];
            }
        }
        return nullptr;
    };
    const std::uint64_t targetAddress = target != nullptr ? target->MemoryAddress() : 0;
    for (std::size_t stageIndex = 0; stageIndex < shaders.size(); ++stageIndex) {
        const auto& shader = shaders[stageIndex];
        if (shader.program == nullptr) return std::nullopt;
        std::size_t bufferWord = 0;
        for (const auto& programBinding : shader.program->bindings) {
            const auto thinWords = [&]() -> std::optional<std::span<const std::uint32_t>> {
                if (thin == nullptr) return std::nullopt;
                if (programBinding.role == ShaderRecompiler::DescriptorRole::FlattenedSrt && stageIndex < thin->flat.size()) return thin->flat[stageIndex];
                if (programBinding.role == ShaderRecompiler::DescriptorRole::ShaderData && stageIndex < thin->shaderData.size()) return thin->shaderData[stageIndex];
                if (programBinding.role == ShaderRecompiler::DescriptorRole::GuestBuffers && stageIndex < thin->buffers.size()) {
                    const auto words = static_cast<std::size_t>(programBinding.count) * 4u;
                    const auto all = thin->buffers[stageIndex];
                    const auto from = bufferWord;
                    bufferWord += words;
                    if (from + words <= all.size()) return all.subspan(from, words);
                }
                return std::nullopt;
            }();
            struct BindingView {
                ShaderRecompiler::DescriptorRole role;
                std::uint32_t binding;
                std::uint32_t count;
                std::span<const std::uint32_t> guestDescriptor;
                const ShaderRecompiler::ElementFlags& bufferWritten;
            } binding{programBinding.role, programBinding.binding, programBinding.count, thinWords.value_or(std::span<const std::uint32_t>(programBinding.guestDescriptor)), programBinding.bufferWritten};
            if (DataRole(binding.role)) {
                const auto* kept = findBinding(binding.binding);
                if (kept == nullptr || kept->allocations.size() != 1) return std::nullopt;
                const auto index = kept->allocations.front();
                const auto& item = allocations[index];
                if (item.guest || item.buffer == nullptr || item.size != binding.guestDescriptor.size() * sizeof(std::uint32_t)) return std::nullopt;
                const bool same = !item.dataWords.empty() ? std::ranges::equal(item.dataWords, binding.guestDescriptor) : dataBufferHolds(index, binding.guestDescriptor);
                if (same) continue;
                if (moved.empty()) moved.reserve(allocations.size());
                moved.push_back({index, 0, item.size, binding.guestDescriptor});
                continue;
            }
            if (binding.role != ShaderRecompiler::DescriptorRole::GuestBuffers) continue;
            const auto* kept = findBinding(binding.binding);
            if (kept == nullptr || kept->allocations.size() != binding.count || binding.guestDescriptor.size() != static_cast<std::size_t>(binding.count) * 4u) return std::nullopt;
            for (std::uint32_t element = 0; element < binding.count; ++element) {
                const auto index = kept->allocations[element];
                const auto& item = allocations[index];
                const auto* words = binding.guestDescriptor.data() + static_cast<std::size_t>(element) * 4u;
                if (item.hasGuestWords && item.guestWords[0] == words[0] && item.guestWords[1] == words[1] && item.guestWords[2] == words[2] && item.guestWords[3] == words[3] && (item.guestTargetIndependent || item.guestTargetAddress == targetAddress)) continue;
                const ShaderRecompiler::ShaderBufferResource descriptor{{words[0], words[1], words[2], words[3]}};
                const auto address = descriptor.Base48();
                const bool written = element >= binding.bufferWritten.size() || binding.bufferWritten[element];
                auto declaredBytes = guestBufferBytes(programBinding, element, std::span<const std::uint32_t>(words, 4));
                if (target != nullptr) declaredBytes = SwizzledBytesUpTo(descriptor, declaredBytes, targetAddress);
                const auto size = ReadBoundBytes(programBinding, element, BytesUpToTarget(address, declaredBytes, descriptor.Type() == 3u ? 0u : descriptor.Stride(), written ? nullptr : target), written);
                const bool empty = size == 0 || address == 0;
                if (!item.guest) {
                    if (empty) continue;
                    return std::nullopt;
                }
                if (item.address == address && item.size == size) continue;
                if (written || empty || item.written || size > context.limits.maxStorageBufferRange) return std::nullopt;
                const auto begin = address - item.adjustment;
                const auto bytes = static_cast<std::size_t>(GuestBufferMemory::ViewBytes(size, item.adjustment));
                const bool overCap = bytes > maxDrawSnapshotBytes - movedBytes;
                if (!GuestMemory::Accessible(reinterpret_cast<const void*>(begin), bytes)) return std::nullopt;
                if (guestMemory.WritesOverlap(begin, bytes) || PendingStorageOverlaps(begin, bytes, nullptr) || AnyShadowedOverlaps(begin, bytes)) return std::nullopt;
                MovedBuffer entry{index, address, static_cast<std::size_t>(size)};
                const bool inPlace = overCap || recorder.PendingWriteOverlaps(begin, bytes);
                if (inPlace && !movedInPlace(recorder, item, address, size, entry)) return std::nullopt;
                if (!inPlace && (address & 3u) != (item.adjustment & 3u)) return std::nullopt;
                if (moved.empty()) moved.reserve(allocations.size());
                moved.push_back(entry);
                if (!inPlace) movedBytes += bytes;
            }
        }
    }
    return moved;
}

bool ShaderResources::movedInPlace(Recorder& recorder, const Allocation& item, std::uint64_t address, std::uint64_t size, MovedBuffer& entry, bool counted) const {
    static const bool enabled = std::getenv("APS5_NO_MOVED_BUFFERS_IN_PLACE") == nullptr;
    auto& counters = MovedInPlace();
    const auto refuse = [&] {
        if (counted) counters.refused.fetch_add(1, std::memory_order_relaxed);
        return false;
    };
    if (!enabled || context.hostImportAlignment == 0) return false;
    const auto* import = HostImportFor(context, address, static_cast<std::size_t>(size));
    if (import == nullptr) return refuse();
    const auto offset = HostImportOffset(*import, address);
    if (offset % 4 != 0) return refuse();
    const auto adjustment = static_cast<std::uint32_t>(offset % std::max<VkDeviceSize>(context.limits.minStorageBufferOffsetAlignment, 4));
    const bool inData = item.pushByte < 0 && item.dataAllocation >= 0;
    const auto* data = inData ? &allocations[static_cast<std::size_t>(item.dataAllocation)] : nullptr;
    const bool told = item.pushByte >= 0 || (data != nullptr && !data->guest && data->buffer != nullptr && item.dataByte < data->size);
    if (adjustment != item.adjustment && !told) return refuse();
    const auto begin = address - adjustment;
    const auto bytes = GuestBufferMemory::ViewBytes(size, adjustment);
    if (bytes > context.limits.maxStorageBufferRange || begin + bytes > import->base + import->bytes) return refuse();
    const auto length = static_cast<std::size_t>(bytes);
    if (guestMemory.WritesOverlap(begin, length) || PendingStorageOverlaps(begin, length, nullptr) || AnyShadowedOverlaps(begin, length)) return refuse();
    if (recorder.PendingLabelIn(begin, length) || recorder.QueuedStoreOverlaps(begin, length)) return refuse();
    const auto overlaps = [&](const auto& writer) { return writer->WritesOverlap(begin, length); };
    if (context.copiedWriters != nullptr && std::any_of(context.copiedWriters->begin(), context.copiedWriters->end(), overlaps)) return refuse();
    const auto drawWriters = DrawCopiedWriters();
    if (std::any_of(drawWriters->begin(), drawWriters->end(), overlaps)) return refuse();
    entry.inPlace = import->buffer;
    entry.inPlaceOffset = offset - adjustment;
    entry.adjustment = adjustment;
    if (counted) counters.taken.fetch_add(1, std::memory_order_relaxed);
    return true;
}

namespace {

bool OldRangePending(std::uint64_t address, std::uint64_t size, std::uint32_t adjustment) {
    const auto begin = address - adjustment;
    const auto bytes = static_cast<std::size_t>(GuestBufferMemory::ViewBytes(size, adjustment));
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{begin, begin + bytes}}};
    return StorageTexture::AnyPendingOverlaps(range) || AnyShadowedOverlaps(begin, bytes);
}

}

const char* ShaderResources::MoveRefusalName(MoveRefusal refusal) {
    switch (refusal) {
        case MoveRefusal::None: return "none";
        case MoveRefusal::Shape: return "bindings differ";
        case MoveRefusal::NotGuest: return "not read in place";
        case MoveRefusal::Written: return "written or emptied";
        case MoveRefusal::Limit: return "over the limit";
        case MoveRefusal::Inaccessible: return "unmapped";
        case MoveRefusal::Overlap: return "pending write";
        case MoveRefusal::Bindings: return "no bindings made";
        case MoveRefusal::OldInputPending: return "old input pending";
        case MoveRefusal::Count: break;
    }
    return "?";
}

std::optional<std::vector<ShaderResources::MovedBuffer>> ShaderResources::MovedDispatchBuffers(const CompiledShader& shader, Recorder* recorder, std::size_t maxBytes, MoveProof& proof) const {
    proof = {};
    const auto refuse = [&](MoveRefusal why) {
        proof.refusal = why;
        return std::optional<std::vector<MovedBuffer>>{};
    };
    std::vector<MovedBuffer> moved;
    if (shader.program == nullptr || usesBda) return refuse(MoveRefusal::Shape);
    if (_set == VK_NULL_HANDLE) return moved;
    for (const auto& binding : shader.program->bindings) {
        if (binding.role != ShaderRecompiler::DescriptorRole::GuestBuffers) continue;
        const auto kept = std::find_if(bindings.begin(), bindings.end(), [&](const Binding& item) { return item.layout.binding == binding.binding; });
        if (kept == bindings.end() || kept->allocations.size() != binding.count || binding.guestDescriptor.size() != static_cast<std::size_t>(binding.count) * 4u) return refuse(MoveRefusal::Shape);
        for (std::uint32_t element = 0; element < binding.count; ++element) {
            const auto* words = binding.guestDescriptor.data() + static_cast<std::size_t>(element) * 4u;
            const ShaderRecompiler::ShaderBufferResource descriptor{{words[0], words[1], words[2], words[3]}};
            const auto address = descriptor.Base48();
            const bool written = element >= binding.bufferWritten.size() || binding.bufferWritten[element];
            const auto size = ReadBoundBytes(binding, element, guestBufferBytes(binding, element), written);
            const auto& item = allocations[kept->allocations[element]];
            const bool empty = size == 0 || address == 0;
            if (!item.guest) {
                if (empty) continue;
                return refuse(MoveRefusal::NotGuest);
            }
            if (item.address == address && item.size == size) continue;
            if (written || empty || item.written) return refuse(MoveRefusal::Written);
            if (OldRangePending(item.address, item.size, item.adjustment)) return refuse(MoveRefusal::OldInputPending);
            if (size > context.limits.maxStorageBufferRange) return refuse(MoveRefusal::Limit);
            MovedBuffer entry{kept->allocations[element], address, static_cast<std::size_t>(size)};
            bool inPlace = false;
            if (item.adjustment == 0 && recorder == nullptr) {
                VkDescriptorBufferInfo view{};
                std::uint64_t serial = 0;
                inPlace = HostImportView(context, address, static_cast<std::size_t>(size), view, serial);
            } else if (item.adjustment == 0) {
                inPlace = movedInPlace(*recorder, item, address, size, entry, false) && entry.adjustment == 0;
                if (!inPlace) entry = MovedBuffer{kept->allocations[element], address, static_cast<std::size_t>(size)};
            }
            if (!inPlace && (address & 3u) != (item.adjustment & 3u)) return refuse(MoveRefusal::Shape);
            const auto begin = address - item.adjustment;
            const auto bytes = static_cast<std::size_t>(GuestBufferMemory::ViewBytes(size, item.adjustment));
            if (!inPlace && maxBytes != 0 && proof.bytes + bytes > maxBytes) return refuse(MoveRefusal::Limit);
            if (!GuestMemory::Accessible(reinterpret_cast<const void*>(begin), bytes)) return refuse(MoveRefusal::Inaccessible);
            const bool pending = recorder != nullptr ? recorder->PendingWriteOverlaps(begin, bytes) : Recorder::SnapshotWriteOverlaps(begin, bytes);
            const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{begin, begin + bytes}}};
            if (guestMemory.WritesOverlap(begin, bytes) || pending || StorageTexture::AnyPendingOverlaps(range) || AnyShadowedOverlaps(begin, bytes)) return refuse(MoveRefusal::Overlap);
            moved.push_back(entry);
            ++proof.buffers;
            if (inPlace) ++proof.inPlace;
            else proof.bytes += bytes;
        }
    }
    const auto told = [&](std::size_t data) {
        return std::any_of(moved.begin(), moved.end(), [&](const MovedBuffer& entry) { return entry.inPlace != VK_NULL_HANDLE && allocations[entry.allocation].pushByte < 0 && allocations[entry.allocation].dataAllocation == static_cast<std::int64_t>(data); });
    };
    for (const auto& binding : shader.program->bindings) {
        if (!DataRole(binding.role)) continue;
        const auto kept = std::find_if(bindings.begin(), bindings.end(), [&](const Binding& item) { return item.layout.binding == binding.binding; });
        if (kept == bindings.end() || kept->allocations.size() != 1) continue;
        const auto index = kept->allocations.front();
        if (!told(index)) continue;
        const auto& item = allocations[index];
        if (item.guest || item.buffer == nullptr || item.size != binding.guestDescriptor.size() * sizeof(std::uint32_t)) return refuse(MoveRefusal::Shape);
        moved.push_back({index, 0, item.size, binding.guestDescriptor});
    }
    return moved;
}

bool ShaderResources::MovedInputsPending(const CompiledShader& shader) const {
    if (shader.program == nullptr || usesBda || _set == VK_NULL_HANDLE) return false;
    for (const auto& binding : shader.program->bindings) {
        if (binding.role != ShaderRecompiler::DescriptorRole::GuestBuffers) continue;
        const auto kept = std::find_if(bindings.begin(), bindings.end(), [&](const Binding& item) { return item.layout.binding == binding.binding; });
        if (kept == bindings.end() || kept->allocations.size() != binding.count || binding.guestDescriptor.size() != static_cast<std::size_t>(binding.count) * 4u) return false;
        for (std::uint32_t element = 0; element < binding.count; ++element) {
            const auto* words = binding.guestDescriptor.data() + static_cast<std::size_t>(element) * 4u;
            const ShaderRecompiler::ShaderBufferResource descriptor{{words[0], words[1], words[2], words[3]}};
            const auto& item = allocations[kept->allocations[element]];
            const bool written = element >= binding.bufferWritten.size() || binding.bufferWritten[element];
            const auto size = ReadBoundBytes(binding, element, guestBufferBytes(binding, element), written);
            if (!item.guest || (item.address == descriptor.Base48() && item.size == size)) continue;
            if (OldRangePending(item.address, item.size, item.adjustment)) return true;
        }
    }
    return false;
}

std::size_t ShaderResources::MaxDrawSnapshotBytes() {
    const char* text = std::getenv("APS5_DRAW_SNAPSHOT_MAX_MIB");
    const auto mib = text != nullptr ? std::strtoull(text, nullptr, 10) : 64ull;
    return static_cast<std::size_t>(mib * 1024ull * 1024ull);
}

std::size_t ShaderResources::DrawUploadLimit() {
    static const std::size_t limit = [] {
        const char* value = std::getenv("APS5_DRAW_UPLOAD_MAX");
        return value != nullptr ? static_cast<std::size_t>(std::strtoull(value, nullptr, 10)) : std::size_t{4096};
    }();
    return limit;
}

namespace {

bool SameDrawSnapshots(std::span<const ShaderResources::DrawBindings::Snapshot> now, const ShaderResources::DrawBindings& cached) {
    return std::equal(now.begin(), now.end(), cached.held.begin(), cached.held.end(), [](const auto& a, const auto& b) {
        return a.handle == VK_NULL_HANDLE && b.handle == VK_NULL_HANDLE && a.buffer != nullptr && a.allocation == b.allocation && a.address == b.address && a.offset == b.offset && a.bytes == b.bytes && a.buffer == b.buffer.lock();
    });
}

}

std::shared_ptr<ShaderResources::DrawBindings> ShaderResources::PrepareDrawBindings(Recorder& recorder, std::span<const MovedBuffer> moved, bool movedOnly, const BdaResources* faultRecord, DrawUse* use) const {
    requireGuestBuffers(moved);
    if ((_set == VK_NULL_HANDLE && fragment.set == VK_NULL_HANDLE) || (usesBda && !spaceReuse)) return {};
    prepareFaultSlot();
    auto split = guestMemory.SplitInPlaceReads();
    const bool sharedOnly = split && split->own.empty();
    thread_local std::vector<std::pair<std::uint64_t, std::uint64_t>>* readsSlot = nullptr;
    auto& reads = ShaderRecompiler::ThreadOwned(readsSlot);
    if (!sharedOnly) guestMemory.InPlaceReads(reads);
    const auto maxSnapshotBytes = maxDrawSnapshotBytes;
    const auto uploadLimit = DrawUploadLimit();
    std::size_t totalSnapshotBytes = 0;
    std::shared_ptr<DrawBindings> result;
    std::array<std::uint64_t, 3> stamp{};
    bool stamped = false;
    const auto keep = [&](DrawBindings::Snapshot snapshot) {
        if (result == nullptr) {
            result = std::make_shared<DrawBindings>();
            result->snapshots.reserve(allocations.size());
        }
        result->snapshots.push_back(std::move(snapshot));
    };
    const auto toldInData = [&](const MovedBuffer& entry, std::size_t data) {
        const auto& element = allocations[entry.allocation];
        return entry.inPlace != VK_NULL_HANDLE && element.pushByte < 0 && element.dataAllocation == static_cast<std::int64_t>(data);
    };
    const bool inPlaceData = std::any_of(moved.begin(), moved.end(), [&](const MovedBuffer& entry) { return entry.inPlace != VK_NULL_HANDLE && allocations[entry.allocation].pushByte < 0; });
    for (std::size_t index = 0; index < allocations.size(); ++index) {
        const auto& item = allocations[index];
        const auto override = std::find_if(moved.begin(), moved.end(), [&](const MovedBuffer& entry) { return entry.allocation == index; });
        const bool words = override != moved.end() && !override->words.empty();
        const bool offsets = inPlaceData && !item.guest && item.buffer != nullptr && std::any_of(moved.begin(), moved.end(), [&](const MovedBuffer& entry) { return toldInData(entry, index); });
        if (words || (offsets && override == moved.end())) {
            const auto size = words ? override->size : item.size;
            auto slice = recorder.DrawUpload(size);
            if (words) std::memcpy(slice.bytes, override->words.data(), size);
            else if (!item.dataWords.empty()) std::memcpy(slice.bytes, item.dataWords.data(), std::min(size, item.dataWords.size() * sizeof(std::uint32_t)));
            else std::memcpy(slice.bytes, item.buffer->Bytes().data(), size);
            for (const auto& patch : dataPatches) {
                if (patch.allocation == index && patch.byte < size) slice.bytes[patch.byte] = static_cast<std::byte>(patch.adjustment);
            }
            if (offsets) {
                for (const auto& entry : moved) {
                    if (toldInData(entry, index) && allocations[entry.allocation].dataByte < size) slice.bytes[allocations[entry.allocation].dataByte] = static_cast<std::byte>(entry.adjustment);
                }
            }
            keep({index, 0, std::move(slice.buffer), slice.offset, size});
            continue;
        }
        if (override != moved.end() && override->inPlace != VK_NULL_HANDLE) {
            const auto begin = override->address - override->adjustment;
            const auto bytes = static_cast<std::size_t>(GuestBufferMemory::ViewBytes(override->size, override->adjustment));
            LandResidentOwed(recorder, begin, bytes, ResidentOwed::Landing::Command);
            recorder.NotePendingRead(begin, bytes, Recorder::ReadKind::DispatchElement);
            keep({index, begin, nullptr, override->inPlaceOffset, bytes, override->inPlace});
            continue;
        }
        std::uint64_t address = item.address;
        std::size_t size = item.size;
        const auto firstDword = item.address & ~std::uint64_t{3};
        const auto dwordBytes = static_cast<std::size_t>(((item.address + item.size + 3) & ~std::uint64_t{3}) - firstDword);
        if (override != moved.end()) {
            address = override->address;
            size = override->size;
        } else {
            if (movedOnly || !item.guest || item.written || guestMemory.WritesOverlap(firstDword, dwordBytes)) continue;
            const bool direct = [&] {
                if (sharedOnly) {
                    const auto& ranges = *split->space;
                    const auto found = std::partition_point(ranges.begin(), ranges.end(), [&](const auto& range) { return range.second <= item.address; });
                    return found != ranges.end() && found->first <= item.address && item.address < found->second && item.size <= found->second - item.address;
                }
                return std::any_of(reads.begin(), reads.end(), [&](const auto& range) { return item.address >= range.first && item.address < range.second && item.size <= range.second - item.address; });
            }();
            if (!direct || recorder.PendingWriteOverlaps(item.address, item.size)) continue;
        }
        const auto begin = address - item.adjustment;
        const auto bytes = static_cast<std::size_t>(GuestBufferMemory::ViewBytes(size, item.adjustment));
        if (override == moved.end() && (bytes > maxSnapshotBytes || totalSnapshotBytes + bytes > maxSnapshotBytes)) continue;
        const bool owned = !usesBda && override == moved.end() && bytes > uploadLimit && !RuntimeSwitches::Set(RuntimeSwitch::NoOwnedDrawSnapshots) && GuestArena::GuestArenaWriteWatched_nid_postfix() && !GuestMemory::Watched(begin, bytes);
        if (owned) {
            if (guestMemory.WritesOverlap(begin, bytes)) continue;
            GuestMemory::FlushGpuWrites(begin, bytes);
            stamped = false;
            if (recorder.PendingWriteOverlaps(begin, bytes)) continue;
        } else if (override == moved.end() && recorder.PendingWriteOverlaps(firstDword, dwordBytes)) {
            continue;
        }
        const auto registryGeneration = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
        const auto forgetSerial = GuestMemory::ForgetSerial();
        if (!stamped) {
            stamp = {GuestMemory::TrackerGeneration(), GuestMemory::CollectEpoch(), registryGeneration};
            stamped = true;
        }
        VkDeviceSize offset = 0;
        auto buffer = owned ? recorder.ReusableOwnedDrawInput(begin, bytes, Recorder::SnapshotUse::Storage, nullptr) : recorder.UnwrittenDrawSnapshot(begin, bytes, stamp, &offset);
        static const bool verifySnapshots = std::getenv("APS5_VERIFY_DRAW_SNAPSHOTS") != nullptr;
        if (verifySnapshots && !owned && buffer != nullptr) {
            static std::atomic<std::uint64_t> checked{0}, differing{0};
            const auto fast = buffer->Bytes().subspan(static_cast<std::size_t>(offset), bytes);
            VkDeviceSize slowOffset = 0;
            const auto slow = recorder.ReusableDrawSnapshot(begin, bytes, Recorder::SnapshotUse::Storage, nullptr, GuestMemory::CollectWrites(begin, bytes), &slowOffset);
            const bool same = (slow == buffer && slowOffset == offset) || (slow != nullptr && slow->Bytes().size() >= slowOffset + fast.size() && std::memcmp(slow->Bytes().data() + slowOffset, fast.data(), fast.size()) == 0) || (slow == nullptr && std::memcmp(fast.data(), reinterpret_cast<const void*>(begin), bytes) == 0);
            if (!same) differing.fetch_add(1);
            if (checked.fetch_add(1) % 200000 == 199999) std::fprintf(stderr, "[draw-snapshots] verify: %llu fast answers checked, %llu differing%c", static_cast<unsigned long long>(checked.load()), static_cast<unsigned long long>(differing.load()), 10);
        }
        if (buffer == nullptr) {
            const bool uploaded = bytes != 0 && bytes <= uploadLimit;
            if (uploaded) {
                auto slice = recorder.DrawUpload(bytes);
                std::memcpy(slice.bytes, reinterpret_cast<const void*>(begin), bytes);
                buffer = std::move(slice.buffer);
                offset = slice.offset;
            } else {
                const auto generation = GuestMemory::CollectWrites(begin, bytes);
                buffer = recorder.ReusableDrawSnapshot(begin, bytes, Recorder::SnapshotUse::Storage, nullptr, generation, &offset);
                if (buffer == nullptr) {
                    const auto proof = owned && generation == 0 ? recorder.ArmOwnedDrawInput(begin, bytes, Recorder::SnapshotUse::Storage) : Recorder::OwnedDrawInputProof{};
                    buffer = std::make_shared<Buffer>(context, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
                    std::memcpy(buffer->Bytes().data(), reinterpret_cast<const void*>(begin), bytes);
                    if (owned && generation == 0) recorder.KeepOwnedDrawInput(begin, bytes, proof, buffer, Recorder::SnapshotUse::Storage, 0);
                    else recorder.KeepDrawSnapshot(begin, bytes, generation, forgetSerial, buffer);
                }
            }
            if (GuestMemory::TrackerGeneration() != stamp[0]) stamped = false;
            else if (!owned && stamp[1] != 0) recorder.NoteUnwrittenDrawSnapshot(begin, bytes, stamp, buffer, offset);
        }
        keep({index, begin, std::move(buffer), offset, bytes});
        totalSnapshotBytes += bytes;
        CaptureTrace::Log("draw-snapshot batch=%llu address=%llx bytes=%zu", static_cast<unsigned long long>(recorder.Submissions() + 1), static_cast<unsigned long long>(begin), bytes);
    }
    if (result == nullptr && !rebound && faultRecord == nullptr) return {};
    const auto slot = use != nullptr ? use->slot.get() : nullptr;
    const bool slotUse = slot != nullptr && faultRecord != nullptr && slot->record.get() == faultRecord;
    const bool baseUse = use != nullptr && faultRecord == nullptr && use->ownRecord != nullptr;
    auto* target = slotUse ? &slot->bindings : baseUse ? &baseDrawBindings : static_cast<std::shared_ptr<DrawBindings>*>(nullptr);
    const bool cacheValid = !dynamicBuffers && target != nullptr && *target != nullptr && (*target)->faultRecord == faultRecord && (slotUse ? slot->generation == descriptorGeneration : baseBindingsGeneration == descriptorGeneration);
    if (result == nullptr) result = std::make_shared<DrawBindings>();
    if (cacheValid && SameDrawSnapshots(result->snapshots, **target)) {
        result->sets = *target;
        result->allocation.set = result->sets->allocation.set;
        result->fragmentAllocation.set = result->sets->fragmentAllocation.set;
    } else {
        thread_local std::vector<std::size_t>* selectedSlot = nullptr;
        auto& selected = ShaderRecompiler::ThreadOwned(selectedSlot);
        selected.clear();
        if (dynamicBuffers) {
            for (const auto& snapshot : result->snapshots) selected.push_back(snapshot.allocation);
        }
        writeDrawSets(*result, selected, faultRecord);
        if (!dynamicBuffers && target != nullptr) {
            auto sets = std::make_shared<DrawBindings>();
            sets->held.reserve(result->snapshots.size());
            for (const auto& item : result->snapshots) sets->held.push_back({item.allocation, item.address, item.buffer, item.offset, item.bytes, item.handle});
            sets->cache = std::exchange(result->cache, nullptr);
            sets->layout = result->layout;
            sets->fragmentLayout = result->fragmentLayout;
            sets->faultRecord = faultRecord;
            sets->allocation = std::move(result->allocation);
            sets->fragmentAllocation = std::move(result->fragmentAllocation);
            result->allocation.set = sets->allocation.set;
            result->fragmentAllocation.set = sets->fragmentAllocation.set;
            result->sets = sets;
            *target = std::move(sets);
            if (slotUse) slot->generation = descriptorGeneration;
            else baseBindingsGeneration = descriptorGeneration;
        }
    }
    recorder.Keep(result);
    for (const auto& snapshot : result->snapshots) {
        if (snapshot.buffer != nullptr) recorder.KeepBytes(snapshot.buffer.get(), snapshot.buffer->Bytes().size());
    }
    return result;
}

void ShaderResources::RetainDrawBindings(Recorder& recorder, const std::shared_ptr<DrawBindings>& bindings, const DrawUse* use) const {
    const auto serial = recorder.Device() == context.device ? recorder.OpenSerial() : std::numeric_limits<std::uint64_t>::max();
    if (bda != nullptr) bda->NoteUse(serial);
    if (use != nullptr && use->record != nullptr) use->record->NoteUse(serial);
    if (bindings == nullptr) return;
    recorder.Keep(bindings);
    for (const auto& snapshot : bindings->snapshots) {
        if (snapshot.buffer != nullptr) recorder.KeepBytes(snapshot.buffer.get(), snapshot.buffer->Bytes().size());
        else if (snapshot.handle != VK_NULL_HANDLE) recorder.NotePendingRead(snapshot.address, snapshot.bytes, Recorder::ReadKind::DispatchElement);
    }
}

bool ShaderResources::writeCachedDrawSets(DrawBindings& result, std::span<const std::size_t> selected) const {
    static const bool enabled = std::getenv("APS5_NO_CACHED_DRAW_SETS") == nullptr;
    if (!enabled || !dynamicBuffers || context.descriptorCache == nullptr) return false;
    std::call_once(dynamicSlotsOnce, [&] {
        constexpr auto none = std::numeric_limits<std::size_t>::max();
        slotAllocation.assign(descriptorBuffers.size(), none);
        std::array<std::vector<std::tuple<std::uint32_t, std::uint32_t, std::size_t>>, 2> order;
        auto nextWrite = descriptorWrites.begin();
        bool usable = true;
        for (const auto& binding : bindings) {
            const auto set = setOf(binding);
            const auto original = set == 0 ? _set : fragment.set;
            while (nextWrite != descriptorWrites.end() && nextWrite->dstBinding == binding.layout.binding && nextWrite->dstSet == original) {
                const auto& write = *nextWrite++;
                if (write.descriptorType != VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC) continue;
                if (write.pBufferInfo == nullptr || binding.allocations.size() != write.descriptorCount) {
                    usable = false;
                    continue;
                }
                const auto offset = static_cast<std::size_t>(write.pBufferInfo - descriptorBuffers.data());
                for (std::size_t element = 0; element < binding.allocations.size(); ++element) {
                    slotAllocation[offset + element] = binding.allocations[element];
                    order[set].emplace_back(write.dstBinding, write.dstArrayElement + static_cast<std::uint32_t>(element), offset + element);
                }
            }
        }
        for (std::size_t set = 0; set < order.size(); ++set) {
            std::sort(order[set].begin(), order[set].end());
            for (const auto& entry : order[set]) dynamicSlots[set].push_back(std::get<2>(entry));
            if (dynamicSlots[set].size() != dynamicBufferCounts[set]) usable = false;
        }
        dynamicSlotsUsable = usable;
    });
    if (!dynamicSlotsUsable) return false;
    const auto retired = RetiredImportSerial();
    if (cachedDrawSetsBase != drawSetBase || cachedDrawSetsRetired != retired) {
        cachedDrawSets.clear();
        cachedDrawSetsBase = drawSetBase;
        cachedDrawSetsRetired = retired;
    }
    struct Scratch {
        std::vector<std::pair<VkBuffer, VkDeviceSize>> key;
        std::vector<const std::shared_ptr<Buffer>*> owners;
    };
    auto& scratch = HostThreadLocal<Scratch, Scratch>();
    auto& key = scratch.key;
    auto& owners = scratch.owners;
    key.clear();
    owners.clear();
    std::uint64_t hash = drawSetBase * 0x9e3779b97f4a7c15ull;
    DrawBindings::DynamicOffsets dynamicOffsets{};
    bool offsetsUsed = false;
    for (std::size_t set = 0; set < dynamicSlots.size(); ++set) {
        for (std::size_t slot = 0; slot < dynamicSlots[set].size(); ++slot) {
            const auto position = dynamicSlots[set][slot];
            auto info = descriptorBuffers[position];
            const std::shared_ptr<Buffer>* owner = nullptr;
            const auto allocation = slotAllocation[position];
            const auto chosen = std::find(selected.begin(), selected.end(), allocation);
            if (chosen != selected.end()) {
                const auto& snapshot = result.snapshots[static_cast<std::size_t>(chosen - selected.begin())];
                info = wholeDwordRange({snapshot.buffer != nullptr ? snapshot.buffer->Handle() : snapshot.handle, snapshot.offset, snapshot.bytes}, allocations[allocation].written);
                if (snapshot.buffer != nullptr) owner = &snapshot.buffer;
            }
            const bool whole = info.range == VK_WHOLE_SIZE;
            if (!whole && info.offset > std::numeric_limits<std::uint32_t>::max()) return false;
            dynamicOffsets[set][slot] = whole ? 0u : static_cast<std::uint32_t>(info.offset);
            offsetsUsed = offsetsUsed || dynamicOffsets[set][slot] != 0u;
            key.emplace_back(info.buffer, whole ? (info.offset | (VkDeviceSize{1} << 63u)) : info.range);
            owners.push_back(owner);
            hash = (hash ^ reinterpret_cast<std::uintptr_t>(info.buffer)) * 0x100000001b3ull;
            hash = (hash ^ key.back().second) * 0x100000001b3ull;
        }
    }
    const auto share = [&](const std::shared_ptr<DrawBindings>& sets) {
        if (offsetsUsed) result.dynamicOffsets = std::make_unique<DrawBindings::DynamicOffsets>(dynamicOffsets);
        else result.dynamicOffsets.reset();
        result.cache = nullptr;
        result.allocation = {};
        result.fragmentAllocation = {};
        result.allocation.set = sets->allocation.set;
        result.fragmentAllocation.set = sets->fragmentAllocation.set;
        result.layout = VK_NULL_HANDLE;
        result.fragmentLayout = VK_NULL_HANDLE;
        result.sharedSets = sets;
    };
    static std::atomic<std::uint64_t> asked{0}, served{0};
    asked.fetch_add(1, std::memory_order_relaxed);
    if (const auto found = cachedDrawSets.find(hash); found != cachedDrawSets.end() && found->second.key == key) {
        bool alive = true;
        for (std::size_t index = 0; alive && index < owners.size(); ++index) {
            if (owners[index] == nullptr) continue;
            const auto& held = found->second.owners[index];
            if (held.owner_before(*owners[index]) || owners[index]->owner_before(held)) alive = false;
        }
        if (alive) {
            served.fetch_add(1, std::memory_order_relaxed);
            share(found->second.sets);
            return true;
        }
    }
    if ((asked.load(std::memory_order_relaxed) & 0x3ffffu) == 0) std::fprintf(stderr, "[cached-draw-sets] %llu asked, %llu served%c", static_cast<unsigned long long>(asked.load()), static_cast<unsigned long long>(served.load()), 10);
    auto sets = std::make_shared<DrawBindings>();
    writeDrawSets(*sets, selected, nullptr, &result.snapshots, true);
    if (cachedDrawSets.size() >= 64) cachedDrawSets.clear();
    auto& entry = cachedDrawSets[hash];
    entry.key = key;
    entry.owners.clear();
    for (const auto* owner : owners) entry.owners.push_back(owner != nullptr ? std::weak_ptr<Buffer>(*owner) : std::weak_ptr<Buffer>());
    entry.sets = sets;
    share(sets);
    return true;
}

namespace {
std::atomic<std::uint64_t> drawSetWrites{0};
}

std::uint64_t ShaderResources::DrawSetWrites() {
    return drawSetWrites.load(std::memory_order_relaxed);
}

void ShaderResources::writeDrawSets(DrawBindings& result, std::span<const std::size_t> selected, const BdaResources* faultRecord, const std::vector<DrawBindings::Snapshot>* snapshotsFrom, bool zeroDynamic) const {
    drawSetWrites.fetch_add(1, std::memory_order_relaxed);
    result.faultRecord = faultRecord;
    Require(context.descriptorCache != nullptr, "draw snapshots require a descriptor cache");
    if (faultRecord == nullptr && snapshotsFrom == nullptr && writeCachedDrawSets(result, selected)) return;
    std::call_once(drawSetCountsOnce, [&] {
        for (const auto& binding : bindings) {
            const auto set = setOf(binding);
            drawSetDescribed[set] = true;
            const auto count = (binding.flags & VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT) != 0 ? std::max(1u, static_cast<std::uint32_t>(binding.imageAllocations.size())) : binding.layout.descriptorCount;
            if (count == 0) continue;
            auto& sizes = drawSetCounts[set];
            const auto held = std::find_if(sizes.begin(), sizes.end(), [&](const VkDescriptorPoolSize& entry) { return entry.type == binding.layout.descriptorType; });
            if (held != sizes.end()) held->descriptorCount += count;
            else sizes.push_back({binding.layout.descriptorType, count});
        }
        for (auto& sizes : drawSetCounts) std::sort(sizes.begin(), sizes.end(), [](const VkDescriptorPoolSize& a, const VkDescriptorPoolSize& b) { return a.type < b.type; });
    });
    const auto& described = drawSetDescribed;
    const auto& counts = drawSetCounts;
    const auto sizesOf = [&](std::size_t set) { return std::span<const VkDescriptorPoolSize>(counts[set]); };
    const auto variableOf = [&](std::size_t set) { return tableBindings[set] != std::numeric_limits<std::size_t>::max() ? std::optional<std::uint32_t>(std::max(1u, static_cast<std::uint32_t>(bindings[tableBindings[set]].imageAllocations.size()))) : std::nullopt; };
    result.cache = context.descriptorCache;
    const auto allocate = [&](VkDescriptorSetLayout setLayout, std::size_t set) { return result.cache->AllocateRewritten(setLayout, sizesOf(set), updateAfterBind, variableOf(set)); };
    if (described[0] || splitSets) {
        result.allocation = allocate(_layout, 0);
        result.layout = _layout;
    }
    if (described[1] || splitSets) {
        result.fragmentAllocation = allocate(fragment.layout, 1);
        result.fragmentLayout = fragment.layout;
    }
    thread_local std::vector<VkDescriptorBufferInfo>* buffersSlot = nullptr;
    auto& buffers = ShaderRecompiler::ThreadOwned(buffersSlot);
    buffers = descriptorBuffers;
    if (faultRecord != nullptr) {
        for (const auto& fault : faultDescriptors) buffers[fault.buffer] = faultRecord->Fault();
    }
    thread_local std::vector<VkWriteDescriptorSet>* writesSlot = nullptr;
    auto& writes = ShaderRecompiler::ThreadOwned(writesSlot);
    writes = descriptorWrites;
    thread_local std::vector<std::size_t>* indicesSlot = nullptr;
    auto& snapshotIndices = ShaderRecompiler::ThreadOwned(indicesSlot);
    const auto& snapshotSource = snapshotsFrom != nullptr ? *snapshotsFrom : result.snapshots;
    snapshotIndices.assign(allocations.size(), snapshotSource.size());
    for (std::size_t index = 0; index < snapshotSource.size(); ++index) snapshotIndices[snapshotSource[index].allocation] = index;
    auto nextWrite = writes.begin();
    for (const auto& binding : bindings) {
        const auto original = setOf(binding) == 0 ? _set : fragment.set;
        while (nextWrite != writes.end() && nextWrite->dstBinding == binding.layout.binding && nextWrite->dstSet == original) {
            auto& write = *nextWrite++;
            write.dstSet = setOf(binding) == 0 ? result.allocation.set : result.fragmentAllocation.set;
            if (binding.allocations.empty()) continue;
            const auto offset = static_cast<std::size_t>(write.pBufferInfo - descriptorBuffers.data());
            write.pBufferInfo = buffers.data() + offset;
            for (std::size_t element = 0; element < binding.allocations.size(); ++element) {
                const auto snapshotIndex = snapshotIndices[binding.allocations[element]];
                if (snapshotIndex == snapshotSource.size()) continue;
                const auto& snapshot = snapshotSource[snapshotIndex];
                buffers[offset + element] = wholeDwordRange({snapshot.buffer != nullptr ? snapshot.buffer->Handle() : snapshot.handle, snapshot.offset, snapshot.bytes}, allocations[binding.allocations[element]].written);
            }
        }
    }
    Require(nextWrite == writes.end(), "draw snapshot writes disagree with their descriptor bindings");
    if (zeroDynamic) {
        for (const auto& slots : dynamicSlots) {
            for (const auto position : slots) {
                if (buffers[position].range != VK_WHOLE_SIZE) buffers[position].offset = 0;
            }
        }
    }
    if (!writes.empty()) context.Resolved(&DeviceFunctions::updateDescriptorSets, "vkUpdateDescriptorSets")(context.device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
}

void ShaderResources::DrawUse::Release(bool completed) noexcept {
    if (const auto own = std::exchange(ownRecord, nullptr); own != nullptr) own->store(false, std::memory_order_release);
    auto pool = std::exchange(slotPool, nullptr);
    auto held = std::exchange(slot, nullptr);
    if (pool != nullptr && held != nullptr) {
        std::shared_ptr<BdaResources> droppedRecord;
        std::shared_ptr<DrawBindings> droppedBindings;
        {
            std::lock_guard lock(pool->mutex);
            if (!completed) {
                droppedRecord = std::exchange(held->record, nullptr);
                droppedBindings = std::exchange(held->bindings, nullptr);
                held->generation = 0;
            }
            held->busy = false;
        }
    }
}

ShaderResources::DrawUse::~DrawUse() {
    Release(false);
}

namespace {

thread_local const ThinDrawWords* thinDrawWords = nullptr;
std::atomic<bool> thinDrawWordsEverSet{false};

std::span<const std::uint32_t> thinSlotWords(const ThinDrawWords& words, std::size_t stage, ShaderRecompiler::DescriptorRole role) {
    const auto& source = role == ShaderRecompiler::DescriptorRole::FlattenedSrt ? words.flat : words.shaderData;
    return stage < source.size() ? source[stage] : std::span<const std::uint32_t>{};
}

}

void SetThinDrawWords(const ThinDrawWords* words) {
    if (words != nullptr && !thinDrawWordsEverSet.load(std::memory_order_relaxed)) thinDrawWordsEverSet.store(true, std::memory_order_relaxed);
    if (words != nullptr || thinDrawWordsEverSet.load(std::memory_order_relaxed)) thinDrawWords = words;
}

const ThinDrawWords* ThinDrawWordsInUse() {
    return thinDrawWordsEverSet.load(std::memory_order_relaxed) ? thinDrawWords : nullptr;
}

bool ShaderResources::ThinEligible(const ThinDrawWords& words, int* reason) const {
    const auto refuse = [&](int why) {
        if (reason != nullptr) *reason = why;
        return false;
    };
    if (!dataPatches.empty()) return refuse(1);
    for (const auto& slot : thinDataSlots) {
        if (slot.allocation >= allocations.size()) return refuse(2);
        if (slot.role != ShaderRecompiler::DescriptorRole::FlattenedSrt && slot.role != ShaderRecompiler::DescriptorRole::ShaderData) return refuse(3);
        if (allocations[slot.allocation].size != thinSlotWords(words, slot.stage, slot.role).size() * sizeof(std::uint32_t)) return refuse(4);
    }
    return true;
}

std::shared_ptr<ShaderResources::DrawBindings> ShaderResources::ThinBindings(Recorder& recorder, std::span<const std::span<const std::uint32_t>> words) const {
    if (words.size() != thinDataSlots.size() || context.descriptorCache == nullptr) return {};
    auto result = std::make_shared<DrawBindings>();
    thread_local std::vector<std::size_t>* selectedSlot = nullptr;
    auto& selected = ShaderRecompiler::ThreadOwned(selectedSlot);
    selected.clear();
    result->snapshots.reserve(thinDataSlots.size());
    for (std::size_t slot = 0; slot < thinDataSlots.size(); ++slot) {
        const auto allocation = thinDataSlots[slot].allocation;
        const auto bytes = words[slot].size() * sizeof(std::uint32_t);
        if (allocation >= allocations.size() || allocations[allocation].size != bytes) return {};
        auto upload = recorder.DrawUpload(bytes);
        std::memcpy(upload.bytes, words[slot].data(), bytes);
        result->snapshots.push_back({allocation, 0, std::move(upload.buffer), upload.offset, bytes});
        selected.push_back(allocation);
    }
    writeDrawSets(*result, selected, nullptr);
    recorder.Keep(result);
    return result;
}

std::shared_ptr<ShaderResources::DrawUse> ShaderResources::BeginDrawUse(Recorder& recorder, bool separateBindings) const {
    if (!spaceReuse || bda == nullptr || !faultChecks || faultDescriptors.empty()) return {};
    auto use = std::make_shared<DrawUse>();
    if (!ownRecordBusy->exchange(true, std::memory_order_acq_rel)) {
        use->ownRecord = ownRecordBusy;
        return use;
    }
    std::shared_ptr<DrawSlot> selected;
    {
        std::lock_guard lock(drawSlotPool->mutex);
        for (auto& slot : drawSlotPool->slots) {
            if (slot->busy) continue;
            slot->busy = true;
            selected = slot;
            break;
        }
        if (selected == nullptr && drawSlotPool->slots.size() < 8u) {
            selected = std::make_shared<DrawSlot>();
            selected->busy = true;
            drawSlotPool->slots.push_back(selected);
        }
    }
    const auto serial = recorder.Device() == context.device ? recorder.OpenSerial() : std::numeric_limits<std::uint64_t>::max();
    if (selected == nullptr) {
        use->record = std::make_shared<BdaResources>(context, faultReportOnly);
        use->record->KeepBytes(recorder);
        use->record->NoteUse(serial);
        if (separateBindings) {
            use->bindings = std::make_shared<DrawBindings>();
            writeDrawSets(*use->bindings, {}, use->record.get());
            recorder.Keep(use->bindings);
        }
        return use;
    }
    use->slotPool = drawSlotPool;
    use->slot = selected;
    try {
        if (selected->bindings != nullptr && selected->generation != descriptorGeneration) selected->bindings.reset();
        if (selected->record == nullptr) selected->record = std::make_shared<BdaResources>(context, faultReportOnly);
        if (!selected->record->HoldsFaultSlot()) {
            selected->record->TakeFaultSlot(context);
            selected->bindings.reset();
            selected->generation = 0;
        }
        Require(selected->record->HoldsFaultSlot(), "draw slot has no BDA fault slot");
        use->record = selected->record;
        use->record->KeepBytes(recorder);
        use->record->NoteUse(serial);
        if (separateBindings) {
            if (selected->bindings == nullptr || selected->bindings->faultRecord != selected->record.get()) {
                auto bindings = std::make_shared<DrawBindings>();
                writeDrawSets(*bindings, {}, selected->record.get());
                selected->bindings = std::move(bindings);
                selected->generation = descriptorGeneration;
            }
            use->bindings = selected->bindings;
            recorder.Keep(use->bindings);
        }
    } catch (...) {
        use->Release(false);
        throw;
    }
    return use;
}

void ShaderResources::CompleteDrawUse(DrawUse& use) const {
    try {
        if (bda != nullptr) bda->CheckUse(use.record.get());
    } catch (...) {
        use.Release(false);
        throw;
    }
    use.Release(true);
}

void ShaderResources::BindDrawBindings(VkCommandBuffer commands, VkPipelineLayout layout, const DrawBindings& bindings, VkPipelineBindPoint bindPoint) const {
    const auto set = bindings.allocation.set;
    const auto fragmentSet = bindings.fragmentAllocation.set;
    const auto offsets = [&](std::size_t index) { return bindings.dynamicOffsets != nullptr ? (*bindings.dynamicOffsets)[index].data() : ZeroDynamicOffsets.data(); };
    if (set != VK_NULL_HANDLE) context.Resolved(&DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, bindPoint, layout, 0, 1, &set, dynamicBufferCounts[0], offsets(0));
    if (fragmentSet != VK_NULL_HANDLE) context.Resolved(&DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, bindPoint, layout, ShaderRecompiler::RuntimeAbi::FragmentDescriptorSet, 1, &fragmentSet, dynamicBufferCounts[1], offsets(1));
}

void ShaderResources::BindDrawUse(VkCommandBuffer commands, VkPipelineLayout layout, const DrawUse* use) const {
    PrepareDrawUse(use);
    RecordDrawUse(commands, layout, use);
}

void ShaderResources::PrepareDrawUse(const DrawUse* use) const {
    requireGuestBuffers();
    if (use == nullptr || use->bindings == nullptr) prepareFaultSlot();
}

void ShaderResources::RecordDrawUse(VkCommandBuffer commands, VkPipelineLayout layout, const DrawUse* use) const {
    const bool own = use == nullptr || use->bindings == nullptr;
    const auto set = own ? _set : use->bindings->allocation.set;
    const auto fragmentSet = own ? fragment.set : use->bindings->fragmentAllocation.set;
    if (set != VK_NULL_HANDLE) context.Resolved(&DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, dynamicBufferCounts[0], ZeroDynamicOffsets.data());
    if (fragmentSet != VK_NULL_HANDLE) context.Resolved(&DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, ShaderRecompiler::RuntimeAbi::FragmentDescriptorSet, 1, &fragmentSet, dynamicBufferCounts[1], ZeroDynamicOffsets.data());
}

void ShaderResources::prepareFaultSlot() const {
    if (bda == nullptr) return;
    const auto* recorder = Recorder::Active();
    bda->NoteUse(recorder != nullptr && recorder->Device() == context.device ? recorder->OpenSerial() : std::numeric_limits<std::uint64_t>::max());
    if (!bda->TakeFaultSlot(context)) return;
    ++drawSetBase;
    std::vector<VkWriteDescriptorSet> writes;
    writes.reserve(faultDescriptors.size());
    for (const auto& fault : faultDescriptors) {
        descriptorBuffers[fault.buffer] = bda->Fault();
        auto write = descriptorWrites[fault.write];
        write.dstArrayElement = fault.element;
        write.descriptorCount = 1;
        write.pBufferInfo = &descriptorBuffers[fault.buffer];
        writes.push_back(write);
    }
    if (!writes.empty()) {
        baseDrawBindings.reset();
        baseBindingsGeneration = 0;
        context.Resolved(&DeviceFunctions::updateDescriptorSets, "vkUpdateDescriptorSets")(context.device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
    }
}

void ShaderResources::requireGuestBuffers(std::span<const MovedBuffer> moved, bool claim) const {
    const auto visit = [&](auto&& check) {
        for (std::size_t index = 0; index < allocations.size(); ++index) {
            const auto& item = allocations[index];
            if (!item.guest) continue;
            const auto override = std::find_if(moved.begin(), moved.end(), [&](const MovedBuffer& entry) { return entry.allocation == index; });
            if (override != moved.end()) check(item, override->address, override->size);
            else check(item, item.address, item.size);
        }
    };
    bool claimed = false;
    visit([&](const Allocation& item, std::uint64_t address, std::size_t bytes) {
        RequireNoResidentDepthRead_nid_no_patch(address, bytes, htileClear, true, item.written ? DepthReadCause::Write : DepthReadCause::Access);
        PublishMultisampleColorUnderGpuRead_nid_no_patch(address, bytes);
        if (item.stored && StoreClaimsMultisampleTargets(address, bytes)) claimed = true;
        else RequireNoMultisampleColorTarget(address, bytes, "a shader buffer access");
    });
    if (!claimed || !claim) return;
    visit([&](const Allocation& item, std::uint64_t address, std::size_t bytes) {
        if (!item.stored) return;
        ClaimMultisampleTargetsUnderStore(address, bytes);
        RequireNoMultisampleColorTarget(address, bytes, "a shader buffer access");
    });
}

void ShaderResources::Bind(VkCommandBuffer commands, VkPipelineBindPoint bindPoint, VkPipelineLayout layout) const {
    requireGuestBuffers();
    prepareFaultSlot();
    if (_set != VK_NULL_HANDLE) context.Resolved(&DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, bindPoint, layout, 0, 1, &_set, dynamicBufferCounts[0], ZeroDynamicOffsets.data());
    if (fragment.set != VK_NULL_HANDLE) context.Resolved(&DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets")(commands, bindPoint, layout, ShaderRecompiler::RuntimeAbi::FragmentDescriptorSet, 1, &fragment.set, dynamicBufferCounts[1], ZeroDynamicOffsets.data());
}

namespace {
// Debug aid: APS5_GPU_NO_WRITEBACK=1 keeps GPU results out of guest memory.
bool SkipWriteBack() {
    static const bool skip = std::getenv("APS5_GPU_NO_WRITEBACK") != nullptr;
    return skip;
}
}

void ShaderResources::WriteBack() {
    std::exception_ptr unaligned;
    try {
        WriteBackBuffers();
    } catch (const BdaUnalignedAccess&) {
        unaligned = std::current_exception();
    }
    if (!guestMemory.Writes().empty() || std::find(storageWritten.begin(), storageWritten.end(), true) != storageWritten.end() || (usesBda && !bdaReadOnly)) GuestMemory::BreakProofs(GuestMemory::StoreSite::WriteBack);
    if (!SkipWriteBack()) {
        for (std::size_t index = 0; index < storageTextures.size(); ++index) {
            if (!storageWritten[index] || storageTextures[index] == nullptr) continue;
            storageTextures[index]->MarkDirty();
            static_cast<void>(DepthSurfaceStoreBack(context, *storageTextures[index]));
        }
    }
    if (unaligned) std::rethrow_exception(unaligned);
}

bool ShaderResources::StorePages() const {
    return bda != nullptr && bda->StorePages();
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> ShaderResources::readsLeftInPlace(const DrawBindings& bindings) const {
    auto reads = guestMemory.InPlaceReads();
    std::erase_if(reads, [&](const std::pair<std::uint64_t, std::uint64_t>& read) {
        bool snapshotted = false;
        for (std::size_t index = 0; index < allocations.size(); ++index) {
            const auto& item = allocations[index];
            if (!item.guest || item.size == 0 || item.address == 0) continue;
            const auto begin = item.address - item.adjustment;
            const auto end = begin + GuestBufferMemory::ViewBytes(item.size, item.adjustment);
            if (end <= read.first || read.second <= begin) continue;
            const auto snapshot = std::ranges::find(bindings.snapshots, index, &DrawBindings::Snapshot::allocation);
            if (snapshot == bindings.snapshots.end() || snapshot->buffer == nullptr) return false;
            snapshotted = true;
        }
        return snapshotted;
    });
    reads.insert(reads.end(), bindlessReads.begin(), bindlessReads.end());
    return reads;
}

void ShaderResources::RequireStorageDccKeysWritable() const {
    for (std::size_t index = 0; index < storageTextures.size(); ++index) {
        if (index < storageWritten.size() && storageWritten[index] && storageTextures[index] != nullptr) storageTextures[index]->RequireDccKeysWritableForFirstWrite();
    }
}

namespace {

const char* writerStageName(ShaderRecompiler::ShaderStage stage) {
    using ShaderRecompiler::ShaderStage;
    switch (stage) {
        case ShaderStage::Compute: return "compute";
        case ShaderStage::Vertex: return "vertex";
        case ShaderStage::TessellationControl: return "tess-control";
        case ShaderStage::TessellationEvaluation: return "tess-evaluation";
        case ShaderStage::Geometry: return "geometry";
        case ShaderStage::Fragment: return "fragment";
        case ShaderStage::Local: return "local";
        case ShaderStage::Mesh: return "mesh";
    }
    return "unknown";
}

std::string describeDccKeyWriter(const CompiledShader* compute, std::span<const CompiledShader> drawShaders) {
    char text[64];
    if (!drawShaders.empty()) {
        std::string out = "draw";
        for (std::size_t index = 0; index < drawShaders.size(); ++index) {
            const auto& shader = drawShaders[index];
            out += index == 0 ? ' ' : ',';
            out += writerStageName(shader.stage);
            if (shader.program != nullptr && shader.program->variantId != 0) {
                std::snprintf(text, sizeof(text), "=0x%llx", static_cast<unsigned long long>(shader.program->variantId));
                out += text;
            } else {
                out += "=unknown";
            }
        }
        return out;
    }
    if (const auto program = Recorder::CurrentWriterProgram(); program != 0) {
        std::snprintf(text, sizeof(text), "compute 0x%llx", static_cast<unsigned long long>(program));
        return text;
    }
    if (compute != nullptr && compute->program != nullptr && compute->program->variantId != 0) {
        std::snprintf(text, sizeof(text), "compute variant=0x%llx", static_cast<unsigned long long>(compute->program->variantId));
        return text;
    }
    return "unknown";
}

void traceDccKeyWriters(std::span<const std::pair<std::uint64_t, std::uint64_t>> writes, const CompiledShader* compute, std::span<const CompiledShader> drawShaders) {
    const auto source = describeDccKeyWriter(compute, drawShaders);
    StorageTexture::TraceDccKeyWriters(source.c_str(), writes);
}

}

void ShaderResources::MarkGpuWrites(Recorder& recorder, const DrawBindings* drawBindings, const CompiledShader* compute, std::span<const CompiledShader> drawShaders) {
    if (bda != nullptr && recorder.Device() == context.device) {
        bda->KeepBytes(recorder);
        bda->NoteUse(recorder.OpenSerial());
    }
    // The ranges this use reads in place through their host imports (read-only and written elements
    // alike, and an address-based build's whole leased heaps), before the writes: a CPU store into
    // one of them (the copy HLE) must not land before the recorded work read it.
    static const bool readOnlyLeaseSkip = std::getenv("APS5_NO_READ_ONLY_LEASE_SKIP") == nullptr;
    const auto kind = !guestMemory.HoldsLease() ? Recorder::ReadKind::DispatchElement : readOnlyLeaseSkip && usesBda && bdaReadOnly ? Recorder::ReadKind::AddressBasedReadOnly : Recorder::ReadKind::AddressBased;
    if (auto split = guestMemory.SplitInPlaceReads()) {
        recorder.NotePendingReadList(std::move(split->space), kind);
        recorder.NotePendingReads(split->own, kind);
    } else if (drawBindings != nullptr && !drawBindings->snapshots.empty() && !guestMemory.HoldsLease()) {
        recorder.NotePendingReads(readsLeftInPlace(*drawBindings), kind);
    } else {
        thread_local std::vector<std::pair<std::uint64_t, std::uint64_t>>* inPlaceSlot = nullptr;
        auto& inPlace = ShaderRecompiler::ThreadOwned(inPlaceSlot);
        guestMemory.InPlaceReads(inPlace);
        recorder.NotePendingReads(inPlace, kind);
    }
    const auto inRun = std::exchange(afterRunSelf, nullptr);
    if (SkipWriteBack()) return;
    std::vector<std::size_t> wholePlanes;
    if (compute != nullptr && compute->program != nullptr && OverwriteDispatch() != nullptr && RuntimeSwitches::Set(RuntimeSwitch::ProvenOverwrite)) {
        forEachImageElement(*compute->program, [&](const ShaderRecompiler::DescriptorBinding& binding, std::uint32_t element, std::span<const std::uint32_t> words) {
            if (binding.kind != ShaderRecompiler::DescriptorKind::StorageImage || element >= binding.imageOverwrites.size() || !binding.imageOverwrites[element].proved) return;
            const auto mapped = std::ranges::find_if(bindings, [&](const Binding& item) { return item.layout.binding == binding.binding && item.layout.descriptorType == VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; });
            if (mapped == bindings.end() || element >= mapped->imageAllocations.size()) return;
            const auto index = mapped->imageAllocations[element];
            if (index >= storageTextures.size() || storageTextures[index] == nullptr || !storageWritten[index] || storageTextures[index]->Descriptor().mipCount != 1) return;
            const auto resource = DecodeTextureResource(words);
            if (resource.mipCount != 1 || resource.baseAddress != storageTextures[index]->Descriptor().baseAddress) return;
            if (OverwriteClaimFor(std::span(compute, 1), binding, element, resource, storageMips[index], storageFirstLayer[index])) wholePlanes.push_back(index);
        });
    }
    for (std::size_t index = 0; index < storageTextures.size(); ++index) {
        if (!storageWritten[index] || storageTextures[index] == nullptr) continue;
        storageTextures[index]->MarkDirty();
        static_cast<void>(DepthSurfaceStoreBack(context, *storageTextures[index], std::ranges::find(wholePlanes, index) != wholePlanes.end()));
    }
    // Written sub-ranges of buffers the GPU copied out of a host import go back into it by the GPU,
    // recorded here after the work: those regions then need no CPU write-back (HasCopiedWrites),
    // and the note and mark below cover them like direct writes.
    guestMemory.DeferResidentCopyBacks(recorder);
    const bool copyBacksOwed = inRun != nullptr && recorder.RunOpen() && guestMemory.HasGpuCopies();
    if (copyBacksOwed) {
        recorder.AfterRun([inRun](Recorder& after) { inRun->guestMemory.RecordCopyBacks(after); });
        guestMemory.MarkStagedWrites();
    } else {
        guestMemory.DeferCopyBacks(recorder);
        guestMemory.RecordCopyBacks(recorder);
    }
    if (bda) bda->RecordStorePageGather(recorder);
    // Only the written elements' ranges (AddWritable): a read-only element is neither noted here
    // nor marked as a direct write, so CPU reads of its memory never wait for this work.
    recorder.NotePendingWrites(guestMemory.Writes());
    std::vector<std::pair<std::uint64_t, std::uint64_t>> partialDwords;
    guestMemory.PartialDwordStores(partialDwords);
    recorder.NotePendingReach(partialDwords);
    static const bool traceDccKeys = std::getenv("APS5_TRACE_DCC_KEYS") != nullptr;
    if (traceDccKeys) traceDccKeyWriters(guestMemory.DeclaredWrites(), compute, drawShaders);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> reachable;
    if (usesBda && !bdaReadOnly) {
        guestMemory.AddressStores(reachable);
        recorder.NotePendingReach(reachable);
    }
    guestMemory.MarkDirectWrites(recorder, copyBacksOwed);
    guestMemory.NoteCarriedShadows(recorder, reachable, copyBacksOwed);
    guestMemory.NotePassShadows(recorder, reachable);
    if (!BuildProfiled()) return;
    auto& counters = BufferWrites();
    // Recorded uses only (dispatches and recorded draws): a synchronous draw writes back in
    // WriteBack() and publishes no pending writes, so it has no notes to skip.
    counters.notesSkipped.fetch_add(readOnlyBuffers, std::memory_order_relaxed);
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto last = counters.lastReport.load();
    if (nowMs - last < 10000 || !counters.lastReport.compare_exchange_strong(last, nowMs)) return;
    const auto elements = counters.elements.load();
    const auto readOnly = counters.readOnly.load();
    AgcDriver::ProfilePrint_nid_no_patch("[buffers] descriptor elements bound (cumulative): %llu total, %llu written, %llu read-only; %llu pending-write notes skipped\n", static_cast<unsigned long long>(elements), static_cast<unsigned long long>(elements - readOnly), static_cast<unsigned long long>(readOnly), static_cast<unsigned long long>(counters.notesSkipped.load()));
    AgcDriver::ProfilePrint_nid_no_patch("[buffers] moved read-only elements under a recorded GPU write (cumulative): %llu read in place on a cached set, %llu refused and rebuilt\n", static_cast<unsigned long long>(MovedInPlace().taken.load()), static_cast<unsigned long long>(MovedInPlace().refused.load()));
}

void ShaderResources::CheckFaults() const {
    if (bda) bda->CheckFault();
}

void ShaderResources::WriteBackBuffers() {
    std::exception_ptr unaligned;
    if (bda) {
        try {
            bda->CheckFault(&guestMemory);
        } catch (const BdaUnalignedAccess&) {
            unaligned = std::current_exception();
        } catch (...) {
            guestMemory.NoteAddressStores(bda->TakeWrittenPages(), bda->TakeWrittenPagesGeneration(), bda->TakeWrittenPagesComplete());
            throw;
        }
        guestMemory.NoteAddressStores(bda->TakeWrittenPages(), bda->TakeWrittenPagesGeneration(), bda->TakeWrittenPagesComplete());
        guestMemory.NoteStorePages(bda->TakeStorePages());
    }
    if (!SkipWriteBack()) guestMemory.WriteBack();
    if (unaligned) std::rethrow_exception(unaligned);
}

std::span<const std::byte> ShaderResources::AddressTableBytes() const {
    return bda != nullptr ? bda->TableBytes() : std::span<const std::byte>{};
}

bool ShaderResources::RebaseSpace() {
    auto* recorder = Recorder::Active();
    if (!spaceReuse || bda == nullptr || recorder == nullptr || (_set == VK_NULL_HANDLE && fragment.set == VK_NULL_HANDLE) || tableDescriptors.empty()) return false;
    try {
        Require(bdaReadOnly, "a BDA space rebase needs a shader that does not store through addresses");
        if (!guestMemory.RebaseSpace()) return false;
        spaceRebased = true;
        bda->Retable(context, guestMemory, *recorder);
    } catch (...) {
        guestMemory.AbandonSpace();
        throw;
    }
    for (const auto position : tableDescriptors) descriptorBuffers[position] = bda->Table();
    ++descriptorGeneration;
    baseDrawBindings.reset();
    baseBindingsGeneration = 0;
    rebound = true;
    ++drawSetBase;
    return true;
}

bool ShaderResources::AddressTableGuardCurrent() {
    if (bda == nullptr) return true;
    if (const auto cached = guestMemory.CachedAddressTable(); cached.has_value()) return bda->TableGuardCurrent(context.device, *cached->ranges);
    return bda->TableGuardCurrent(context.device, guestMemory.AddressRanges());
}

bool ShaderResources::ReadsOverlap(std::uint64_t address, std::size_t bytes) const {
    static const bool walk = std::getenv("APS5_NO_READS_OVERLAP_WALK") == nullptr;
    if (walk) return guestMemory.InPlaceReadsOverlap(address, bytes);
    const auto reads = guestMemory.InPlaceReads();
    return std::any_of(reads.begin(), reads.end(), [&](const auto& range) { return address < range.second && range.first < address + bytes; });
}

bool ShaderResources::DescriptorRangesOverlap(std::uint64_t address, std::size_t bytes, std::span<const MovedBuffer> moved) const {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> superseded;
    for (const auto& entry : moved) {
        Require(entry.allocation < allocations.size(), "moved buffer names an allocation outside its build");
        const auto& item = allocations[entry.allocation];
        if (entry.address != 0u && item.guest && !item.written) superseded.emplace_back(item.address, item.address + item.size);
    }
    return guestMemory.DescriptorRangesOverlap(address, bytes, superseded);
}

void ShaderResources::RunAccesses(std::vector<std::array<std::uint64_t, 3>>& out, bool dataWritten, bool unknownImageReads) const {
    out.clear();
    guestMemory.RunAccesses(out);
    if (usesBda) out.push_back({0, std::numeric_limits<std::uint64_t>::max(), bdaReadOnly ? 0u : Recorder::RunAccessWritten});
    if (unknownImageReads) out.push_back(Recorder::RunAccessAnyImageRead);
    for (const auto& [image, written] : StorageImages()) {
        const auto handle = reinterpret_cast<std::uint64_t>(image);
        out.push_back({handle, handle + 1, Recorder::RunAccessImage | (written ? Recorder::RunAccessWritten : 0u)});
    }
    for (const auto& allocation : allocations) {
        if (allocation.guest || allocation.buffer == nullptr) continue;
        const auto handle = reinterpret_cast<std::uint64_t>(allocation.buffer->Handle());
        out.push_back({handle, handle + 1, Recorder::RunAccessBuffer | (dataWritten ? Recorder::RunAccessWritten : 0u)});
    }
}

void ShaderResources::MovedRunAccesses(const DrawBindings& bindings, std::vector<std::array<std::uint64_t, 3>>& out) const {
    const auto guestRange = [&](const Allocation& item) {
        const auto begin = item.address - item.adjustment;
        return std::pair<std::uint64_t, std::uint64_t>{begin, begin + GuestBufferMemory::ViewBytes(item.size, item.adjustment)};
    };
    const auto moved = [&](std::size_t index) { return std::ranges::find(bindings.snapshots, index, &DrawBindings::Snapshot::allocation) != bindings.snapshots.end(); };
    for (const auto& snapshot : bindings.snapshots) {
        if (snapshot.allocation >= allocations.size() || !allocations[snapshot.allocation].guest) continue;
        const auto [begin, end] = guestRange(allocations[snapshot.allocation]);
        std::erase_if(out, [&](const std::array<std::uint64_t, 3>& access) {
            if (access[2] != 0 || access[0] < begin || access[1] > end) return false;
            for (std::size_t index = 0; index < allocations.size(); ++index) {
                if (!allocations[index].guest || moved(index)) continue;
                const auto [otherBegin, otherEnd] = guestRange(allocations[index]);
                if (otherBegin < access[1] && access[0] < otherEnd) return false;
            }
            return true;
        });
    }
    for (const auto& snapshot : bindings.snapshots) {
        if (snapshot.buffer == nullptr && snapshot.address != 0 && snapshot.bytes != 0) out.push_back({snapshot.address, snapshot.address + snapshot.bytes, 0});
    }
}

std::vector<std::pair<VkImage, bool>> ShaderResources::StorageImages() const {
    std::vector<std::pair<VkImage, bool>> images;
    StorageImages(images);
    return images;
}

void ShaderResources::StorageImages(std::vector<std::pair<VkImage, bool>>& out) const {
    out.clear();
    for (std::size_t index = 0; index < storageTextures.size(); ++index) {
        if (storageTextures[index] != nullptr) out.emplace_back(storageTextures[index]->Image(), storageWritten[index]);
    }
    for (const auto& texture : textures) {
        if (texture != nullptr && texture->StorageSource() != nullptr) out.emplace_back(texture->StorageSource()->Image(), false);
    }
}

bool ShaderResources::HasCachedStorageImages() const {
    if (std::any_of(storageTextures.begin(), storageTextures.end(), [](const auto& image) { return image != nullptr && !image->Cached(); })) return false;
    return std::none_of(textures.begin(), textures.end(), [](const auto& texture) { return texture != nullptr && texture->StorageSource() != nullptr && !texture->StorageSource()->Cached(); });
}

bool ShaderResources::HoldsReleasedTexture() const {
    return std::any_of(textures.begin(), textures.end(), [](const auto& texture) { return texture != nullptr && texture->Released(); });
}

bool ShaderResources::ReadsImageRange(std::uint64_t address, std::size_t bytes) const {
    return std::ranges::any_of(describedRanges, [&](const DescribedRange& range) {
        return overlap(address, bytes, range.address, range.bytes) ||
               (range.dccAddress != 0 && overlap(address, bytes, range.dccAddress, DccKeyBytes(range.bytes)));
    });
}

void ShaderResources::NoteReadImages(std::unordered_map<const StorageTexture*, ImageReaders>& images, bool unused) const {
    const auto note = [&](const StorageTexture* image) {
        if (image == nullptr) return;
        const auto found = images.find(image);
        if (found != images.end()) (unused ? found->second.unused : found->second.used) = true;
    };
    for (const auto& texture : textures) {
        if (texture != nullptr) note(texture->StorageSource());
    }
    for (const auto& storage : storageTextures) note(storage.get());
}

bool ShaderResources::ReadsImage(const StorageTexture* image) const {
    if (image == nullptr) return false;
    for (const auto& texture : textures) {
        if (texture != nullptr && texture->StorageSource() == image) return true;
    }
    return std::any_of(storageTextures.begin(), storageTextures.end(), [&](const auto& storage) { return storage.get() == image; });
}

}
