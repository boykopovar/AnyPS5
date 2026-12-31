#include "prx/libSceAgcDriver/Graphics/include/MemoryAccounting.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SlimMutex.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ResultWarnings.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libc/include/general/AtomicSharedPtr.hpp"
#include "prx/libSceAgcDriver/Execution/include/ThreadScratch.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <type_traits>

namespace AgcDriver::Graphics {

namespace {

constexpr std::uint64_t UnitBytes = 65536;
constexpr std::size_t ReasonCount = static_cast<std::size_t>(PublishReason::Count);
constexpr const char* ReasonNames[ReasonCount] = {"hook", "region", "indirect", "copy-src", "copy-dst", "fill", "fill-clear", "label", "keys", "scanout", "validate", "upload", "tail", "evict", "retire", "teardown", "address", "other", "unwatched"};

std::uint64_t BudgetBytes(const Context& context) {
    static const char* text = std::getenv("APS5_UNIT_SHADOW_MIB");
    if (text != nullptr) return std::strtoull(text, nullptr, 10) << 20u;
    static std::once_flag once;
    static std::uint64_t budget = 0;
    std::call_once(once, [&] {
        if (context.memoryProperties2 == nullptr || context.physical == VK_NULL_HANDLE) {
            budget = UnitShadowBudget(context.memory, nullptr);
            return;
        }
        const auto reported = context.ReportedBudget();
        budget = UnitShadowBudget(context.memory, &reported);
    });
    return budget;
}

std::uint32_t SlabUnits() {
    static const std::uint32_t units = [] {
        const char* text = std::getenv("APS5_UNIT_SHADOW_SLAB_MIB");
        const auto mib = text != nullptr ? std::strtoull(text, nullptr, 10) : 8ull;
        return static_cast<std::uint32_t>(std::clamp<std::uint64_t>(mib, 1, 1024) * 16);
    }();
    return units;
}

// APS5_TRACE_SHADOW=<n>: the first n publishes, the first 64 seeds, every evict and retire.
std::atomic<std::int64_t> tracePublishesLeft{[] {
    const char* text = std::getenv("APS5_TRACE_SHADOW");
    return text != nullptr ? static_cast<std::int64_t>(std::strtoll(text, nullptr, 10)) : std::int64_t{0};
}()};
std::atomic<std::int64_t> traceSeedsLeft{64};

bool TraceEnabled() {
    static const bool enabled = std::getenv("APS5_TRACE_SHADOW") != nullptr;
    return enabled;
}

struct Statistics {
    std::atomic<std::uint64_t> retiled{0}, retiledBytes{0}, refused{0}, refusedBytes{0}, seeds{0}, seedBytes{0};
    std::atomic<std::uint64_t> detiledShadow{0}, detiledShadowBytes{0}, detiledImport{0}, detiledImportBytes{0}, tailPublishes{0};
    std::array<std::atomic<std::uint64_t>, ReasonCount> published{}, publishedBytes{};
    std::atomic<std::uint64_t> staleDroppedCpu{0}, staleDroppedDriver{0}, skippedInCompletion{0}, evictions{0}, lostOnRetire{0}, droppedOnRetire{0}, slabLost{0}, verified{0}, mismatches{0};
};

Statistics& Stats() {
    static Statistics statistics;
    return statistics;
}

struct UnitShadow {
    Context context;
    // The import's range, buffer and lead (taken at creation: a publish under the import table's
    // mutex must not look them up), and the unit base (the import's base rounded down to a unit).
    std::uint64_t importBase = 0;
    std::uint64_t importBytes = 0;
    VkBuffer importBuffer = VK_NULL_HANDLE;
    VkDeviceAddress importAddress = 0;
    std::uint64_t importLead = 0;
    std::uint64_t base = 0;
    // Per unit: 0 = never shadowed, else the tracker generation the slab bytes are current at;
    // whether a slab -> import copy was recorded at that generation.
    std::vector<std::uint64_t> generation;
    std::vector<std::uint8_t> published;
    std::vector<std::vector<std::pair<std::uint32_t, std::uint32_t>>> produced;
    // Slab k covers units [k * SlabUnits(), (k + 1) * SlabUnits()), made on demand; a failed
    // allocation is not retried before the noted present.
    std::vector<std::shared_ptr<ShadowSlab>> slabs;
    std::vector<std::uint64_t> slabFailedUntil;
    std::vector<std::uint64_t> liveBits;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> liveRanges;
    std::uint32_t liveUnits = 0;
    bool rangesDirty = false;

    struct SlabOverlay {
        std::uint64_t begin = 0;
        std::uint64_t end = 0;
        VkDeviceAddress deviceAddress = 0;
        std::uint64_t generation = 0;
    };
    struct SlabCache {
        bool dirty = true;
        bool hasFallback = false;
        std::uint32_t liveUnits = 0;
        std::uint64_t liveBegin = 0;
        std::uint64_t liveEnd = 0;
        std::uint64_t minGeneration = 0;
        std::uint64_t verifiedGen = 0;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> runs;
        std::vector<SlabOverlay> overlays;
    };
    std::vector<SlabCache> slabCache;

    std::uint64_t Units() const { return generation.size(); }
    std::uint64_t UnitBegin(std::uint64_t unit) const { return base + unit * UnitBytes; }
    std::uint64_t UnitOf(std::uint64_t address) const { return (address - base) / UnitBytes; }
    std::uint64_t ImportEnd() const { return importBase + importBytes; }
    std::pair<std::uint64_t, std::uint64_t> UnitRange(std::uint64_t unit) const { return {std::max(UnitBegin(unit), importBase), std::min(UnitBegin(unit + 1), ImportEnd())}; }
    bool Live(std::uint64_t unit) const { return generation[unit] != 0 && published[unit] == 0; }
    bool SetLiveBit(std::uint64_t unit) {
        const auto mask = std::uint64_t{1} << (unit & 63u);
        auto& word = liveBits[static_cast<std::size_t>(unit >> 6u)];
        if ((word & mask) != 0) return false;
        word |= mask;
        ++liveUnits;
        rangesDirty = true;
        DirtySlab(unit);
        return true;
    }
    bool ClearLiveBit(std::uint64_t unit) {
        const auto mask = std::uint64_t{1} << (unit & 63u);
        auto& word = liveBits[static_cast<std::size_t>(unit >> 6u)];
        if ((word & mask) == 0) return false;
        word &= ~mask;
        --liveUnits;
        rangesDirty = true;
        DirtySlab(unit);
        return true;
    }
    bool HasLiveInRange(std::uint64_t first, std::uint64_t last) const {
        if (liveUnits == 0 || first > last) return false;
        const auto firstWord = static_cast<std::size_t>(first >> 6u);
        const auto lastWord = static_cast<std::size_t>(last >> 6u);
        const auto lowMask = ~std::uint64_t{0} << (first & 63u);
        const auto highMask = ~std::uint64_t{0} >> (63u - (last & 63u));
        if (firstWord == lastWord) return (liveBits[firstWord] & lowMask & highMask) != 0;
        if ((liveBits[firstWord] & lowMask) != 0) return true;
        for (std::size_t w = firstWord + 1; w < lastWord; ++w) {
            if (liveBits[w] != 0) return true;
        }
        return (liveBits[lastWord] & highMask) != 0;
    }
    template<typename TVisit>
    void ForEachLive(std::uint64_t first, std::uint64_t last, TVisit&& visit) const {
        if (liveUnits == 0 || first > last) return;
        const auto firstWord = static_cast<std::size_t>(first >> 6u);
        const auto lastWord = static_cast<std::size_t>(last >> 6u);
        const auto lowMask = ~std::uint64_t{0} << (first & 63u);
        const auto highMask = ~std::uint64_t{0} >> (63u - (last & 63u));
        for (std::size_t w = firstWord; w <= lastWord; ++w) {
            auto word = liveBits[w];
            if (w == firstWord) word &= lowMask;
            if (w == lastWord) word &= highMask;
            const auto baseUnit = static_cast<std::uint64_t>(w) << 6u;
            while (word != 0) {
                const auto bit = static_cast<std::uint64_t>(std::countr_zero(word));
                if constexpr (std::is_void_v<std::invoke_result_t<TVisit&, std::uint64_t>>) {
                    visit(baseUnit + bit);
                } else {
                    if (visit(baseUnit + bit)) return;
                }
                word &= word - 1;
            }
        }
    }
    void RebuildLiveRanges() {
        liveRanges.clear();
        if (liveUnits == 0) {
            rangesDirty = false;
            return;
        }
        const auto total = Units();
        const auto append = [&](std::uint64_t runFirst, std::uint64_t runLast) {
            const auto begin = UnitRange(runFirst).first;
            const auto end = UnitRange(runLast).second;
            if (end <= begin) return;
            if (!liveRanges.empty() && liveRanges.back().second >= begin) liveRanges.back().second = std::max(liveRanges.back().second, end);
            else liveRanges.emplace_back(begin, end);
        };
        for (std::size_t w = 0; w < liveBits.size(); ++w) {
            auto word = liveBits[w];
            if (word == 0) continue;
            const auto baseUnit = static_cast<std::uint64_t>(w) << 6u;
            if (word == ~std::uint64_t{0}) {
                const auto runLast = std::min(baseUnit + 63u, total - 1u);
                append(baseUnit, runLast);
                continue;
            }
            while (word != 0) {
                const auto startBit = static_cast<unsigned>(std::countr_zero(word));
                const auto shifted = word >> startBit;
                const auto runLen = static_cast<unsigned>(std::countr_one(shifted));
                append(baseUnit + startBit, baseUnit + startBit + runLen - 1u);
                if (startBit + runLen >= 64u) break;
                word &= ~((~std::uint64_t{0} >> (64u - runLen)) << startBit);
            }
        }
        rangesDirty = false;
    }
    void DirtySlab(std::uint64_t unit) {
        const auto idx = static_cast<std::size_t>(unit / SlabUnits());
        if (idx < slabCache.size()) slabCache[idx].dirty = true;
    }
    void DirtySlabs(std::uint64_t first, std::uint64_t last) {
        if (first > last || slabCache.empty()) return;
        const auto s0 = static_cast<std::size_t>(first / SlabUnits());
        const auto s1 = std::min(slabCache.size() - 1, static_cast<std::size_t>(last / SlabUnits()));
        for (auto s = s0; s <= s1; ++s) slabCache[s].dirty = true;
    }
    void RefreshSlabCache(std::size_t slabIndex) {
        auto& cache = slabCache[slabIndex];
        if (!cache.dirty) return;
        cache.dirty = false;
        cache.hasFallback = false;
        cache.liveUnits = 0;
        cache.liveBegin = 0;
        cache.liveEnd = 0;
        cache.minGeneration = std::numeric_limits<std::uint64_t>::max();
        cache.verifiedGen = 0;
        cache.runs.clear();
        cache.overlays.clear();
        const auto firstUnit = static_cast<std::uint64_t>(slabIndex) * SlabUnits();
        const auto lastUnit = std::min<std::uint64_t>(Units(), firstUnit + SlabUnits());
        const auto& slab = slabs[slabIndex];
        const bool slabValid = slab != nullptr && slab->deviceAddress != 0 && importAddress != 0;
        for (auto unit = firstUnit; unit < lastUnit; ++unit) {
            if (!Live(unit)) continue;
            ++cache.liveUnits;
            const auto [unitBegin, unitEnd] = UnitRange(unit);
            if (cache.liveUnits == 1) cache.liveBegin = unitBegin;
            cache.liveEnd = unitEnd;
            cache.minGeneration = std::min(cache.minGeneration, generation[unit]);
            if (!cache.runs.empty() && cache.runs.back().second + 1 == unit) {
                cache.runs.back().second = unit;
            } else {
                cache.runs.emplace_back(unit, unit);
            }
            const auto& prod = produced[unit];
            const bool fullUnit = prod.size() == 1 && UnitBegin(unit) + prod.front().first <= unitBegin && UnitBegin(unit) + prod.front().second >= unitEnd;
            if (!slabValid || !fullUnit) {
                cache.hasFallback = true;
                continue;
            }
            if (unitEnd <= unitBegin) continue;
            const VkDeviceAddress slabAddr = slab->deviceAddress + (unit - slab->firstUnit) * UnitBytes + (unitBegin - UnitBegin(unit));
            if (!cache.overlays.empty() && cache.overlays.back().end == unitBegin && cache.overlays.back().deviceAddress + (cache.overlays.back().end - cache.overlays.back().begin) == slabAddr) {
                cache.overlays.back().end = unitEnd;
                cache.overlays.back().generation = std::min(cache.overlays.back().generation, generation[unit]);
            } else {
                cache.overlays.push_back({unitBegin, unitEnd, slabAddr, generation[unit]});
            }
        }
        if (cache.liveUnits == 0) cache.minGeneration = 0;
    }
    void Recount() {
        std::fill(liveBits.begin(), liveBits.end(), 0);
        std::uint32_t live = 0;
        for (std::uint64_t unit = 0; unit < Units(); ++unit) {
            if (!Live(unit)) continue;
            liveBits[static_cast<std::size_t>(unit >> 6u)] |= std::uint64_t{1} << (unit & 63u);
            ++live;
        }
        liveUnits = live;
        rangesDirty = true;
    }
};

void AddProducedSpan(std::vector<std::pair<std::uint32_t, std::uint32_t>>& spans, std::uint32_t from, std::uint32_t to) {
    auto at = std::lower_bound(spans.begin(), spans.end(), std::pair{from, to});
    if (at != spans.begin() && std::prev(at)->second >= from) --at;
    while (at != spans.end() && at->first <= to) {
        from = std::min(from, at->first);
        to = std::max(to, at->second);
        at = spans.erase(at);
    }
    spans.insert(at, {from, to});
}

struct Shadows {
    SlimMutex mutex;
    std::map<std::uint64_t, std::shared_ptr<UnitShadow>> byBase;
    std::uint64_t liveBytes = 0;
    std::uint64_t peakBytes = 0;
    std::uint32_t liveSlabs = 0;
    // Counted for the [storage] segment: shadows retired and the slab bytes they returned.
    std::uint64_t retired = 0;
};

Shadows& Registry() {
    static Shadows shadows;
    return shadows;
}

struct LiveRanges {
    std::uint64_t serial = 0;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
};
struct LiveRangesTag {};
alignas(64) std::atomic<std::uint64_t> liveSerial{0};
AtomicSharedPtr<const LiveRanges> publishedLive;

void liveChanged() {
    liveSerial.fetch_add(1, std::memory_order_release);
}

VkDeviceSize SlabBytes(const ShadowSlab& slab) {
    return static_cast<VkDeviceSize>(slab.units) * UnitBytes;
}

// The shadows overlapping [address, end): imports never overlap, so at most a few.
template<typename TVisit>
bool anyOverlapping(const Shadows& registry, std::uint64_t address, std::uint64_t end, TVisit&& visit) {
    if (end <= address || registry.byBase.empty()) return false;
    auto it = registry.byBase.upper_bound(address);
    if (it != registry.byBase.begin()) --it;
    for (; it != registry.byBase.end() && it->first < end; ++it) {
        const auto& shadow = it->second;
        if (address < shadow->ImportEnd() && shadow->importBase < end && visit(shadow)) return true;
    }
    return false;
}

std::vector<std::shared_ptr<UnitShadow>> overlapping(const Shadows& registry, std::uint64_t address, std::uint64_t end) {
    std::vector<std::shared_ptr<UnitShadow>> result;
    anyOverlapping(registry, address, end, [&](const std::shared_ptr<UnitShadow>& shadow) {
        result.push_back(shadow);
        return false;
    });
    return result;
}

std::shared_ptr<UnitShadow> find(const Shadows& registry, const HostImport& import) {
    const auto found = registry.byBase.find(import.base);
    if (found == registry.byBase.end()) return nullptr;
    const auto& shadow = found->second;
    return shadow->importBuffer == import.buffer && shadow->importBytes == import.bytes ? shadow : nullptr;
}

std::shared_ptr<UnitShadow> findOrCreate(Shadows& registry, const Context& context, const HostImport& import) {
    if (auto shadow = find(registry, import); shadow != nullptr && shadow->context.device == context.device) return shadow;
    // A stale entry (an import replaced without a retire, a replaced device): dropped; its slabs
    // live on wherever a batch kept them.
    if (const auto found = registry.byBase.find(import.base); found != registry.byBase.end()) {
        for (const auto& slab : found->second->slabs) {
            if (slab == nullptr) continue;
            registry.liveBytes -= SlabBytes(*slab);
            --registry.liveSlabs;
        }
        registry.byBase.erase(found);
        liveChanged();
    }
    auto shadow = std::make_shared<UnitShadow>();
    shadow->context = context;
    shadow->importBase = import.base;
    shadow->importBytes = import.bytes;
    shadow->importBuffer = import.buffer;
    shadow->importAddress = import.address;
    shadow->importLead = import.lead;
    shadow->base = import.base & ~(UnitBytes - 1);
    const auto units = (import.base + import.bytes - shadow->base + UnitBytes - 1) / UnitBytes;
    shadow->generation.assign(static_cast<std::size_t>(units), 0);
    shadow->published.assign(static_cast<std::size_t>(units), 0);
    shadow->produced.assign(static_cast<std::size_t>(units), {});
    const auto slabs = (units + SlabUnits() - 1) / SlabUnits();
    shadow->slabs.assign(static_cast<std::size_t>(slabs), nullptr);
    shadow->slabFailedUntil.assign(static_cast<std::size_t>(slabs), 0);
    shadow->liveBits.assign(static_cast<std::size_t>((units + 63u) / 64u), 0);
    shadow->slabCache.assign(static_cast<std::size_t>(slabs), {});
    registry.byBase.emplace(import.base, shadow);
    return shadow;
}

// One tracker query over units [first, last]: `changed[k]` (k = unit - first) whether a block
// stamp exceeds the unit's generation (a generation of 0 reads as changed), `cpu[k]` whether a
// collect made it (a CPU store).
void changedUnits(const UnitShadow& shadow, std::uint64_t first, std::uint64_t last, std::vector<std::uint8_t>& changed, std::vector<std::uint8_t>& cpu, std::uint64_t* observedGeneration = nullptr) {
    const auto count = static_cast<std::size_t>(last - first + 1);
    changed.assign(count, 1);
    cpu.assign(count, 1);
    if (observedGeneration != nullptr) *observedGeneration = 0;
    const auto begin = std::max(shadow.UnitBegin(first), shadow.importBase);
    const auto end = std::min(shadow.UnitBegin(last + 1), shadow.ImportEnd());
    if (end <= begin) return;
    GuestMemory::ChangedBlocks(begin, static_cast<std::size_t>(end - begin), std::span(shadow.generation).subspan(static_cast<std::size_t>(first), count), changed, cpu, observedGeneration);
}

constexpr std::uint8_t UnitNotCollected = 2;
static_assert(UnitNotCollected != GuestMemory::BlockWritten && UnitNotCollected != GuestMemory::BlockUnchanged);

void collectUnits(const UnitShadow& shadow, std::uint64_t first, std::uint64_t last, std::vector<std::uint64_t>& failedUnits) {
    const auto begin = std::max(shadow.UnitBegin(first), shadow.importBase);
    const auto end = std::min(shadow.UnitBegin(last + 1), shadow.ImportEnd());
    if (end <= begin || GuestMemory::CollectWrites(begin, static_cast<std::size_t>(end - begin)) != 0) return;
    if (first == last) {
        failedUnits.push_back(first);
        return;
    }
    const auto middle = first + (last - first) / 2;
    collectUnits(shadow, first, middle, failedUnits);
    collectUnits(shadow, middle + 1, last, failedUnits);
}

bool anyUnitIn(const std::vector<std::uint64_t>& units, std::uint64_t first, std::uint64_t last) {
    const auto found = std::lower_bound(units.begin(), units.end(), first);
    return found != units.end() && *found <= last;
}

void changedCollectedUnits(const UnitShadow& shadow, std::uint64_t first, std::uint64_t last, const std::vector<std::uint64_t>& failedUnits, std::vector<std::uint8_t>& changed, std::vector<std::uint8_t>& cpu, std::uint64_t* observedGeneration = nullptr) {
    auto failed = std::lower_bound(failedUnits.begin(), failedUnits.end(), first);
    if (failed == failedUnits.end() || *failed > last) {
        changedUnits(shadow, first, last, changed, cpu, observedGeneration);
        return;
    }
    if (observedGeneration != nullptr) *observedGeneration = 0;
    const auto count = static_cast<std::size_t>(last - first + 1);
    changed.assign(count, UnitNotCollected);
    cpu.assign(count, 0);
    std::vector<std::uint8_t> changedPart, cpuPart;
    for (auto from = first; from <= last;) {
        const auto stop = failed != failedUnits.end() && *failed <= last ? *failed++ : last + 1;
        if (stop > from) {
            changedUnits(shadow, from, stop - 1, changedPart, cpuPart);
            std::copy(changedPart.begin(), changedPart.end(), changed.begin() + static_cast<std::ptrdiff_t>(from - first));
            std::copy(cpuPart.begin(), cpuPart.end(), cpu.begin() + static_cast<std::ptrdiff_t>(from - first));
        }
        from = stop + 1;
    }
}

std::shared_ptr<ShadowSlab> makeSlab(const Context& context, std::uint64_t firstUnit, std::uint32_t units) {
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = static_cast<VkDeviceSize>(units) * UnitBytes;
    info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | (context.bufferDeviceAddress ? VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT : 0u);
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkBuffer buffer = VK_NULL_HANDLE;
    if (context.Function<PFN_vkCreateBuffer>("vkCreateBuffer")(context.device, &info, nullptr, &buffer) != VK_SUCCESS) return nullptr;
    VkMemoryRequirements requirements{};
    context.Function<PFN_vkGetBufferMemoryRequirements>("vkGetBufferMemoryRequirements")(context.device, buffer, &requirements);
    const VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, nullptr, VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT, 0};
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    if (context.bufferDeviceAddress) allocation.pNext = &flags;
    allocation.allocationSize = requirements.size;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    try {
        allocation.memoryTypeIndex = context.MemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (MemoryAccounting::Allocate(context, allocation, "unit shadow", &memory) != VK_SUCCESS) memory = VK_NULL_HANDLE;
        if (memory != VK_NULL_HANDLE && context.Function<PFN_vkBindBufferMemory>("vkBindBufferMemory")(context.device, buffer, memory, 0) != VK_SUCCESS) {
            MemoryAccounting::Free(context, memory);
            memory = VK_NULL_HANDLE;
        }
    } catch (const std::exception&) {
        memory = VK_NULL_HANDLE;
    }
    if (memory == VK_NULL_HANDLE) {
        context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")(context.device, buffer, nullptr);
        return nullptr;
    }
    VkDeviceAddress deviceAddress = 0;
    if (context.bufferDeviceAddress) {
        const VkBufferDeviceAddressInfo addressInfo{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, nullptr, buffer};
        deviceAddress = context.Function<PFN_vkGetBufferDeviceAddressKHR>("vkGetBufferDeviceAddressKHR")(context.device, &addressInfo);
    }
    return std::make_shared<ShadowSlab>(context, buffer, memory, firstUnit, units, deviceAddress);
}

struct SlabCopies {
    std::shared_ptr<ShadowSlab> slab;
    std::vector<VkBufferCopy> regions;
};

struct PublishOnCpuStorage {};

bool& publishOnCpu() {
    return HostThreadLocal<bool, PublishOnCpuStorage>();
}

std::atomic<void (*)(std::uint64_t, std::uint64_t)> publishSelectedHook{nullptr};

bool recordCopiesOnCpu(const UnitShadow& shadow, const std::vector<SlabCopies>& copies, const std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges, std::uint64_t bytes, std::uint64_t checked) {
    auto* recorder = Recorder::Active();
    if (recorder == nullptr) return false;
    const auto& context = shadow.context;
    auto host = std::make_shared<Buffer>(context, static_cast<std::size_t>(bytes), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    struct Piece {
        std::uint64_t address;
        std::uint64_t offset;
        std::uint64_t size;
    };
    std::vector<Piece> pieces;
    const auto commands = recorder->Commands(PassBreak::Copy);
    const auto timing = recorder->BeginGpuTiming(Recorder::CommandClass::ShadowPublish);
    constexpr VkAccessFlags transferAccess = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, transferAccess);
    Recorder::CountBarriers(Recorder::CommandClass::ShadowPublish);
    const auto copyBuffer = context.Resolved(&DeviceFunctions::cmdCopyBuffer, "vkCmdCopyBuffer");
    std::uint64_t offset = 0;
    for (const auto& entry : copies) {
        std::vector<VkBufferCopy> regions;
        for (const auto& region : entry.regions) {
            regions.push_back({region.srcOffset, offset, region.size});
            pieces.push_back({shadow.importBase + region.dstOffset - shadow.importLead, offset, region.size});
            offset += region.size;
        }
        copyBuffer(commands, entry.slab->buffer, host->Handle(), static_cast<std::uint32_t>(regions.size()), regions.data());
        recorder->Keep(entry.slab);
    }
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
    Recorder::CountBarriers(Recorder::CommandClass::ShadowPublish);
    recorder->EndGpuTiming(timing, bytes);
    recorder->NotePendingWrites(ranges);
    recorder->OnComplete([host, pieces = std::move(pieces), checked] {
        host->Invalidate();
        for (const auto& piece : pieces) {
            for (std::uint64_t at = piece.address; at < piece.address + piece.size;) {
                const auto next = std::min(piece.address + piece.size, (at & ~(UnitBytes - 1)) + UnitBytes);
                const auto bytes = static_cast<std::size_t>(next - at);
                if (GuestMemory::UnchangedSinceCollected(at, bytes, checked)) GuestMemory::StoreOwnBytes(at, host->Bytes().subspan(static_cast<std::size_t>(piece.offset + (at - piece.address)), bytes));
                else Stats().staleDroppedCpu.fetch_add(1, std::memory_order_relaxed);
                at = next;
            }
        }
    });
    return true;
}

// Records the copies as one command group into the active recorder's open batch (a waited batch
// without one). `ranges` are the guest ranges copied, for the note and the hazard tracker.
void recordCopies(const UnitShadow& shadow, const std::vector<SlabCopies>& copies, const std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges, std::uint64_t bytes) {
    const auto& context = shadow.context;
    using CommandClass = Recorder::CommandClass;
    auto* recorder = Recorder::Active();
    std::unique_ptr<CommandBatch> batch;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkAccessFlags covered = 0;
    VkPipelineStageFlags coveredStages = 0;
    auto timing = Recorder::NoTiming;
    if (recorder != nullptr) {
        commands = recorder->Commands(PassBreak::Copy, &covered, &coveredStages);
        timing = recorder->BeginGpuTiming(CommandClass::ShadowPublish);
        if (Recorder::BarrierValidate()) recorder->NoteAccess(CommandClass::ShadowPublish, Recorder::Access{{}, ranges, {}, VK_PIPELINE_STAGE_TRANSFER_BIT});
    } else {
        batch = std::make_unique<CommandBatch>(context);
        commands = batch->Handle();
    }
    // The retile that filled the slab (its trailing barrier covers transfer reads and writes) and
    // every earlier import writer precede the copies; the CopyBuffer merge rule.
    constexpr VkAccessFlags transferAccess = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    const bool transferStageCovered = (coveredStages & (VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT)) != 0;
    if (recorder != nullptr && transferStageCovered && (covered & transferAccess) == transferAccess && Recorder::MergeBarriers()) {
        Recorder::CountMerged(CommandClass::ShadowPublish);
    } else {
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, transferAccess);
        Recorder::CountBarriers(CommandClass::ShadowPublish);
    }
    const auto copyBuffer = context.Resolved(&DeviceFunctions::cmdCopyBuffer, "vkCmdCopyBuffer");
    for (const auto& entry : copies) copyBuffer(commands, entry.slab->buffer, shadow.importBuffer, static_cast<std::uint32_t>(entry.regions.size()), entry.regions.data());
    // The published bytes are visible to everything recorded after and to the host, as after a fill.
    constexpr VkAccessFlags publishedAccess = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_HOST_READ_BIT;
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, publishedAccess);
    Recorder::CountBarriers(CommandClass::ShadowPublish);
    if (batch) {
        batch->SubmitAndWait();
        return;
    }
    recorder->EndGpuTiming(timing, bytes);
    recorder->MarkCovered(publishedAccess);
    for (const auto& entry : copies) recorder->Keep(entry.slab);
    // CPU readers reach the import's bytes only after the hook's SyncThrough waits by this note.
    recorder->NoteStampedWrites(ranges);
}

// APS5_SHADOW_VERIFY=1: the published bytes read back from the slabs equal the guest bytes.
void verifyPublished(const UnitShadow& shadow, const std::vector<SlabCopies>& copies) {
    const auto& context = shadow.context;
    if (auto* recorder = Recorder::Active()) {
        Recorder::CountSync(4);
        recorder->Sync();
    }
    for (const auto& entry : copies) {
        for (const auto& region : entry.regions) {
            Buffer host(context, static_cast<std::size_t>(region.size), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
            CommandBatch batch(context);
            CopyBuffer(context, batch.Handle(), entry.slab->buffer, region.srcOffset, host.Handle(), 0, region.size);
            RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
            batch.SubmitAndWait();
            host.Invalidate();
            const auto address = shadow.importBase + region.dstOffset - shadow.importLead;
            Stats().verified.fetch_add(1, std::memory_order_relaxed);
            if (!GuestMemory::Accessible(reinterpret_cast<const void*>(address), static_cast<std::size_t>(region.size)) || std::memcmp(reinterpret_cast<const void*>(address), host.Bytes().data(), static_cast<std::size_t>(region.size)) != 0) {
                Stats().mismatches.fetch_add(1, std::memory_order_relaxed);
                static std::atomic<int> reports{0};
                if (reports.fetch_add(1) < 8) std::fprintf(stderr, "[shadow] verify: published bytes differ from the slab at 0x%llx+0x%llx\n", static_cast<unsigned long long>(address), static_cast<unsigned long long>(region.size));
            }
        }
    }
}

bool appendProduced(const UnitShadow& shadow, std::uint64_t unit, std::vector<SlabCopies>& copies, std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges, std::uint64_t& bytes) {
    const auto& slab = shadow.slabs[static_cast<std::size_t>(unit / SlabUnits())];
    const auto [unitBegin, unitEnd] = shadow.UnitRange(unit);
    bool copied = false;
    for (const auto& [from, to] : shadow.produced[unit]) {
        const auto begin = std::max(unitBegin, shadow.UnitBegin(unit) + from);
        const auto end = std::min(unitEnd, shadow.UnitBegin(unit) + to);
        if (end <= begin) continue;
        const VkBufferCopy region{(unit - slab->firstUnit) * UnitBytes + (begin - shadow.UnitBegin(unit)), begin - shadow.importBase + shadow.importLead, end - begin};
        if (!copies.empty() && copies.back().slab == slab && copies.back().regions.back().dstOffset + copies.back().regions.back().size == region.dstOffset) {
            copies.back().regions.back().size += region.size;
            ranges.back().second = end;
        } else {
            if (copies.empty() || copies.back().slab != slab) copies.push_back({slab, {}});
            copies.back().regions.push_back(region);
            ranges.emplace_back(begin, end);
        }
        bytes += end - begin;
        copied = true;
    }
    return copied;
}

void noteUnwatchedStore(std::uint64_t bytes, std::uint64_t address) {
    static std::atomic<std::uint64_t> stores{0};
    const auto count = stores.fetch_add(1, std::memory_order_relaxed) + 1;
    if (!std::has_single_bit(count)) return;
    std::fprintf(stderr, "[shadow] #%llu: %llu KiB of a store at 0x%llx went from their slab into guest memory at once: the memory left the write watch during the store\n", static_cast<unsigned long long>(count), static_cast<unsigned long long>(bytes / 1024), static_cast<unsigned long long>(address));
}

std::atomic<std::uint64_t> publishesInProgress{0};

class PublishInProgress {
public:
    PublishInProgress() { publishesInProgress.fetch_add(1, std::memory_order_seq_cst); }
    ~PublishInProgress() { publishesInProgress.fetch_sub(1, std::memory_order_seq_cst); }
    PublishInProgress(const PublishInProgress&) = delete;
    PublishInProgress& operator=(const PublishInProgress&) = delete;
};

// The publish of one shadow: `selected[k]` (k = unit - first) names the units the scope chose.
std::size_t publishUnits(const std::shared_ptr<UnitShadow>& shadow, std::uint64_t first, std::uint64_t last, const std::vector<std::uint8_t>& selected, PublishReason reason) {
    const PublishInProgress inProgress;
    auto& registry = Registry();
    std::vector<SlabCopies> copies;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    std::uint64_t bytes = 0;
    std::size_t units = 0;
    const auto checked = GuestMemory::TrackerGeneration();
    {
        // The stamps judged below see every CPU store into the live selected units up to now: a
        // store no collect walked yet would read as fresh and the copy would land over it. Every
        // caller holds the GpuMutex, so the live set is stable across the walk.
        std::uint64_t walkFirst = last + 1, walkLast = first;
        {
            std::lock_guard lock(registry.mutex);
            shadow->ForEachLive(first, last, [&](std::uint64_t unit) {
                if (selected[static_cast<std::size_t>(unit - first)] == 0) return;
                walkFirst = std::min(walkFirst, unit);
                walkLast = std::max(walkLast, unit);
            });
        }
        if (walkFirst > walkLast) return 0;
        const auto walkBegin = std::max(shadow->UnitBegin(walkFirst), shadow->importBase);
        const auto walkEnd = std::min(shadow->UnitBegin(walkLast + 1), shadow->ImportEnd());
        if (walkEnd > walkBegin) GuestMemory::CollectWritesUncached(walkBegin, static_cast<std::size_t>(walkEnd - walkBegin));
    }
    {
        std::lock_guard lock(registry.mutex);
        std::vector<std::uint8_t> changed, cpu;
        changedUnits(*shadow, first, last, changed, cpu);
        bool ended = false;
        shadow->ForEachLive(first, last, [&](std::uint64_t unit) {
            const auto k = static_cast<std::size_t>(unit - first);
            if (selected[k] == 0) return;
            if (changed[k] == GuestMemory::BlockWritten) {
                shadow->generation[unit] = 0;
                if (shadow->ClearLiveBit(unit)) ended = true;
                (cpu[k] != 0 ? Stats().staleDroppedCpu : Stats().staleDroppedDriver).fetch_add(1, std::memory_order_relaxed);
                return;
            }
            const auto slabIndex = static_cast<std::size_t>(unit / SlabUnits());
            const auto& slab = shadow->slabs[slabIndex];
            if (slab == nullptr) {
                shadow->generation[unit] = 0;
                if (shadow->ClearLiveBit(unit)) ended = true;
                return;
            }
            const bool copied = appendProduced(*shadow, unit, copies, ranges, bytes);
            shadow->published[unit] = 1;
            if (shadow->ClearLiveBit(unit)) ended = true;
            if (!copied) return;
            slab->lastUse = Recorder::Presents();
            ++units;
        });
        if (ended) liveChanged();
    }
    if (units == 0) return 0;
    Stats().published[static_cast<std::size_t>(reason)].fetch_add(1, std::memory_order_relaxed);
    Stats().publishedBytes[static_cast<std::size_t>(reason)].fetch_add(bytes, std::memory_order_relaxed);
    if (tracePublishesLeft.load(std::memory_order_relaxed) > 0 && tracePublishesLeft.fetch_sub(1, std::memory_order_relaxed) > 0) {
        const auto packet = GuestMemory::CurrentPacket();
        std::fprintf(stderr, "[shadow] publish %s: 0x%llx+0x%llx, %zu units, %.2f MiB, %zu slabs (packet 0x%x queue 0x%x)\n", ReasonNames[static_cast<std::size_t>(reason)], static_cast<unsigned long long>(ranges.front().first), static_cast<unsigned long long>(ranges.back().second - ranges.front().first), units, bytes / 1048576.0, copies.size(), packet.opcode, packet.queue);
    }
    if (const auto hook = publishSelectedHook.load(std::memory_order_acquire)) hook(ranges.front().first, ranges.front().second);
    if (!publishOnCpu() || !recordCopiesOnCpu(*shadow, copies, ranges, bytes, checked)) recordCopies(*shadow, copies, ranges, bytes);
    if (ShadowVerify()) verifyPublished(*shadow, copies);
    return units;
}

std::size_t publishRange(const std::shared_ptr<UnitShadow>& shadow, std::uint64_t address, std::uint64_t end, PublishScope scope, PublishReason reason) {
    const auto begin = std::max(address, shadow->importBase);
    const auto stop = std::min(end, shadow->ImportEnd());
    if (stop <= begin) return 0;
    const auto first = shadow->UnitOf(begin);
    const auto last = shadow->UnitOf(stop - 1);
    std::vector<std::uint8_t> selected;
    bool any = false;
    {
        auto& registry = Registry();
        std::lock_guard lock(registry.mutex);
        if (!shadow->HasLiveInRange(first, last)) return 0;
        shadow->ForEachLive(first, last, [&](std::uint64_t unit) {
            const auto [unitBegin, unitEnd] = shadow->UnitRange(unit);
            const bool whole = address <= unitBegin && end >= unitEnd;
            if (scope == PublishScope::PartialUnits && whole) return;
            if (selected.empty()) selected.assign(static_cast<std::size_t>(last - first + 1), 0);
            selected[static_cast<std::size_t>(unit - first)] = 1;
            any = true;
        });
    }
    return any ? publishUnits(shadow, first, last, selected, reason) : 0;
}

// Frees the least recently used unpinned slab of any shadow after publishing its fresh units; false
// when nothing can be freed (a pinned slab is a destination of the write-back in progress: its
// copies are recorded into it after this decision).
bool evictOne(Shadows& registry) {
    std::shared_ptr<UnitShadow> victim;
    std::size_t victimSlab = 0;
    {
        std::lock_guard lock(registry.mutex);
        std::uint64_t oldest = ~0ull;
        for (const auto& [base, shadow] : registry.byBase) {
            for (std::size_t k = 0; k < shadow->slabs.size(); ++k) {
                const auto& slab = shadow->slabs[k];
                if (slab != nullptr && slab->pins.load(std::memory_order_relaxed) == 0 && slab->lastUse < oldest) {
                    oldest = slab->lastUse;
                    victim = shadow;
                    victimSlab = k;
                }
            }
        }
    }
    if (victim == nullptr) return false;
    const auto firstUnit = static_cast<std::uint64_t>(victimSlab) * SlabUnits();
    const auto lastUnit = std::min(firstUnit + SlabUnits(), victim->Units()) - 1;
    const auto published = publishRange(victim, victim->UnitBegin(firstUnit), victim->UnitBegin(lastUnit + 1), PublishScope::Whole, PublishReason::Evict);
    std::lock_guard lock(registry.mutex);
    auto& slab = victim->slabs[victimSlab];
    if (slab == nullptr) return true;
    if (TraceEnabled()) std::fprintf(stderr, "[shadow] evict slab %zu of import 0x%llx (%.1f MiB, %zu units published)\n", victimSlab, static_cast<unsigned long long>(victim->importBase), SlabBytes(*slab) / 1048576.0, published);
    bool cleared = false;
    for (auto unit = firstUnit; unit <= lastUnit; ++unit) {
        victim->generation[unit] = 0;
        victim->published[unit] = 0;
        if (victim->ClearLiveBit(unit)) cleared = true;
    }
    if (cleared) liveChanged();
    registry.liveBytes -= SlabBytes(*slab);
    --registry.liveSlabs;
    slab.reset();
    victim->DirtySlabs(firstUnit, lastUnit);
    Stats().evictions.fetch_add(1, std::memory_order_relaxed);
    return true;
}

}

std::uint64_t UnitShadowBudget(const VkPhysicalDeviceMemoryProperties& memory, const VkPhysicalDeviceMemoryBudgetPropertiesEXT* reported) {
    constexpr std::uint64_t Ceiling = std::uint64_t{1024} << 20u;
    constexpr std::uint64_t Floor = std::uint64_t{128} << 20u;
    const auto heap = LargestDeviceLocalHeap(memory);
    if (reported == nullptr || !heap || reported->heapBudget[*heap] == 0) return Ceiling;
    return std::clamp<std::uint64_t>(reported->heapBudget[*heap] / 8u, Floor, Ceiling);
}

bool UnitShadowEnabled() {
    static const bool enabled = std::getenv("APS5_NO_UNIT_SHADOW") == nullptr && GuestMemory::WriteWatched();
    return enabled;
}

std::uint64_t PublishedAddressBytes() {
    return Stats().publishedBytes[static_cast<std::size_t>(PublishReason::Address)].load(std::memory_order_relaxed);
}

std::uint64_t PublishedUnwatchedBytes() {
    return Stats().publishedBytes[static_cast<std::size_t>(PublishReason::Unwatched)].load(std::memory_order_relaxed);
}

bool ShadowVerify() {
    static const bool verify = std::getenv("APS5_SHADOW_VERIFY") != nullptr;
    return verify;
}

void NoteShadowSeed(std::uint64_t begin, std::uint64_t end) {
    Stats().seeds.fetch_add(1, std::memory_order_relaxed);
    Stats().seedBytes.fetch_add(end - begin, std::memory_order_relaxed);
    if (traceSeedsLeft.load(std::memory_order_relaxed) > 0 && traceSeedsLeft.fetch_sub(1, std::memory_order_relaxed) > 0) std::fprintf(stderr, "[shadow] seed 0x%llx+0x%llx from the import\n", static_cast<unsigned long long>(begin), static_cast<unsigned long long>(end - begin));
}

PublishReason PublishReasonFor(const char* flushReason) {
    const auto is = [&](const char* name) { return flushReason != nullptr && std::strcmp(flushReason, name) == 0; };
    if (is("memory access")) return GuestMemory::CurrentReadSite() == GuestMemory::ReadSite::Scanout ? PublishReason::Scanout : PublishReason::Hook;
    if (is("imported buffer region") || is("copied buffer region") || is("sampled texture")) return PublishReason::Region;
    if (is("indirect dispatch arguments") || is("indirect draw arguments")) return PublishReason::Indirect;
    if (is("buffer copy source")) return PublishReason::CopySource;
    if (is("buffer copy destination")) return PublishReason::CopyDestination;
    if (is("buffer fill")) return PublishReason::Fill;
    if (is("packet store")) return PublishReason::Label;
    if (is("buffer copy count") || is("dispatch-cache entry")) return PublishReason::Validate;
    if (is("storage image creation") || is("storage refresh")) return PublishReason::Upload;
    if (is("address-based heaps")) return PublishReason::Address;
    return PublishReason::Other;
}

ShadowSlab::ShadowSlab(const Context& context, VkBuffer buffer, VkDeviceMemory memory, std::uint64_t firstUnit, std::uint32_t units, VkDeviceAddress deviceAddress) : context(context), buffer(buffer), memory(memory), firstUnit(firstUnit), units(units), deviceAddress(deviceAddress) {}

ShadowSlab::~ShadowSlab() {
    if (buffer != VK_NULL_HANDLE) context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")(context.device, buffer, nullptr);
    if (memory != VK_NULL_HANDLE) MemoryAccounting::Free(context, memory);
}

ShadowSlabPin::ShadowSlabPin(std::shared_ptr<ShadowSlab> slab) : slab(std::move(slab)) {
    this->slab->pins.fetch_add(1, std::memory_order_relaxed);
}

ShadowSlabPin::~ShadowSlabPin() {
    slab->pins.fetch_sub(1, std::memory_order_relaxed);
}

void SetPublishSelectedHook(void (*hook)(std::uint64_t begin, std::uint64_t end)) {
    publishSelectedHook.store(hook, std::memory_order_release);
}

PublishOnCpuScope::PublishOnCpuScope() : previous(std::exchange(publishOnCpu(), true)) {}

PublishOnCpuScope::~PublishOnCpuScope() {
    publishOnCpu() = previous;
}

std::size_t PublishShadow(std::uint64_t address, std::size_t bytes, PublishScope scope, PublishReason reason, bool waited) {
    if (!UnitShadowEnabled() || scope == PublishScope::None || bytes == 0) return 0;
    if (!waited && Recorder::InCompletion() && GuestMemory::CurrentReadSite() == GuestMemory::ReadSite::Store) {
        // The store's own stamp makes the unit stale; a publish recorded now would land over the
        // store when the batch runs (the completion is not waited for).
        Stats().skippedInCompletion.fetch_add(1, std::memory_order_relaxed);
        return 0;
    }
    const auto end = bytes > std::numeric_limits<std::uint64_t>::max() - address ? std::numeric_limits<std::uint64_t>::max() : address + bytes;
    std::vector<std::shared_ptr<UnitShadow>> shadows;
    {
        auto& registry = Registry();
        std::lock_guard lock(registry.mutex);
        shadows = overlapping(registry, address, end);
    }
    std::size_t units = 0;
    for (const auto& shadow : shadows) units += publishRange(shadow, address, end, scope, reason);
    return units;
}

namespace {

std::shared_ptr<const LiveRanges> currentLiveRanges() {
    auto& registry = Registry();
    std::lock_guard lock(registry.mutex);
    const auto serial = liveSerial.load(std::memory_order_relaxed);
    if (auto published = publishedLive.load(std::memory_order_acquire); published != nullptr && published->serial == serial) return published;
    auto built = std::make_shared<LiveRanges>();
    built->serial = serial;
    auto& ranges = built->ranges;
    for (const auto& [base, shadow] : registry.byBase) {
        if (shadow->liveUnits == 0) continue;
        if (shadow->rangesDirty) shadow->RebuildLiveRanges();
        for (const auto& [begin, end] : shadow->liveRanges) {
            if (!ranges.empty() && ranges.back().second >= begin) ranges.back().second = std::max(ranges.back().second, end);
            else ranges.emplace_back(begin, end);
        }
    }
    std::shared_ptr<const LiveRanges> result = std::move(built);
    publishedLive.store(result, std::memory_order_release);
    return result;
}

}

bool LiveUnitsClear(std::uint64_t address, std::size_t bytes) {
    if (!UnitShadowEnabled() || bytes == 0) return true;
    auto& copy = ThreadScratch<std::shared_ptr<const LiveRanges>, LiveRangesTag>();
    const auto serial = liveSerial.load(std::memory_order_acquire);
    if (copy == nullptr || copy->serial != serial) {
        auto published = publishedLive.load(std::memory_order_acquire);
        copy = published != nullptr && published->serial == serial ? std::move(published) : currentLiveRanges();
    }
    const auto end = bytes > std::numeric_limits<std::uint64_t>::max() - address ? std::numeric_limits<std::uint64_t>::max() : address + bytes;
    const auto it = std::upper_bound(copy->ranges.begin(), copy->ranges.end(), address, [](std::uint64_t value, const std::pair<std::uint64_t, std::uint64_t>& range) { return value < range.second; });
    return it == copy->ranges.end() || it->first >= end;
}

bool AnyPublishInProgress() {
    return publishesInProgress.load(std::memory_order_seq_cst) != 0;
}

bool AnyShadowedOverlaps(std::uint64_t address, std::size_t bytes) {
    return !LiveUnitsClear(address, bytes);
}

bool AnyShadowedOverlaps(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) {
    if (!UnitShadowEnabled() || ranges.empty()) return false;
    auto& copy = ThreadScratch<std::shared_ptr<const LiveRanges>, LiveRangesTag>();
    const auto serial = liveSerial.load(std::memory_order_acquire);
    if (copy == nullptr || copy->serial != serial) {
        auto published = publishedLive.load(std::memory_order_acquire);
        copy = published != nullptr && published->serial == serial ? std::move(published) : currentLiveRanges();
    }
    if (copy->ranges.empty()) return false;
    for (const auto& [begin, end] : ranges) {
        if (end <= begin) continue;
        const auto it = std::upper_bound(copy->ranges.begin(), copy->ranges.end(), begin, [](std::uint64_t value, const std::pair<std::uint64_t, std::uint64_t>& range) { return value < range.second; });
        if (it != copy->ranges.end() && it->first < end) return true;
    }
    return false;
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> LiveShadowedRanges(std::uint64_t address, std::size_t bytes, PublishScope scope) {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    if (!UnitShadowEnabled() || scope == PublishScope::None || bytes == 0) return ranges;
    const auto end = bytes > std::numeric_limits<std::uint64_t>::max() - address ? std::numeric_limits<std::uint64_t>::max() : address + bytes;
    auto& registry = Registry();
    std::lock_guard lock(registry.mutex);
    for (const auto& shadow : overlapping(registry, address, end)) {
        if (shadow->liveUnits == 0) continue;
        const auto begin = std::max(address, shadow->importBase);
        const auto stop = std::min(end, shadow->ImportEnd());
        if (stop <= begin) continue;
        shadow->ForEachLive(shadow->UnitOf(begin), shadow->UnitOf(stop - 1), [&](std::uint64_t unit) {
            const auto [unitBegin, unitEnd] = shadow->UnitRange(unit);
            if (unitEnd <= unitBegin || (scope == PublishScope::PartialUnits && address <= unitBegin && end >= unitEnd)) return;
            if (!ranges.empty() && ranges.back().second == unitBegin) ranges.back().second = unitEnd;
            else ranges.emplace_back(unitBegin, unitEnd);
        });
    }
    if (ranges.size() > 8) ranges.assign(1, {ranges.front().first, ranges.back().second});
    return ranges;
}

std::uint64_t SlabBoundary(const HostImport& import, std::uint64_t address) {
    const auto base = import.base & ~(UnitBytes - 1);
    const auto unit = (address - base) / UnitBytes;
    return base + (unit / SlabUnits() + 1) * SlabUnits() * UnitBytes;
}

VkDeviceSize SlabOffset(const HostImport& import, const ShadowSlab& slab, std::uint64_t address) {
    const auto base = import.base & ~(UnitBytes - 1);
    return (address - base) - slab.firstUnit * UnitBytes;
}

std::optional<ShadowDestination> ShadowDestinationFor(const Context& context, const HostImport& import, std::uint64_t begin, std::uint64_t end) {
    if (!UnitShadowEnabled() || end <= begin || begin < import.base || end > import.base + import.bytes) return std::nullopt;
    if (!GuestMemory::Watched(begin, static_cast<std::size_t>(end - begin))) return std::nullopt;
    auto& registry = Registry();
    std::shared_ptr<UnitShadow> shadow;
    std::size_t slabIndex = 0;
    std::uint64_t first = 0, last = 0;
    bool missing = false;
    {
        std::lock_guard lock(registry.mutex);
        shadow = findOrCreate(registry, context, import);
        first = shadow->UnitOf(begin);
        last = shadow->UnitOf(end - 1);
        slabIndex = static_cast<std::size_t>(first / SlabUnits());
        if (last / SlabUnits() != slabIndex) return std::nullopt;
        missing = shadow->slabs[slabIndex] == nullptr;
        if (missing && shadow->slabFailedUntil[slabIndex] > Recorder::Presents()) return std::nullopt;
    }
    if (missing) {
        const auto firstUnit = static_cast<std::uint64_t>(slabIndex) * SlabUnits();
        const auto units = static_cast<std::uint32_t>(std::min<std::uint64_t>(SlabUnits(), shadow->Units() - firstUnit));
        const auto needed = static_cast<std::uint64_t>(units) * UnitBytes;
        for (;;) {
            {
                std::lock_guard lock(registry.mutex);
                if (registry.liveBytes + needed <= BudgetBytes(context)) break;
            }
            if (!evictOne(registry)) {
                Stats().refused.fetch_add(1, std::memory_order_relaxed);
                Stats().refusedBytes.fetch_add(end - begin, std::memory_order_relaxed);
                return std::nullopt;
            }
        }
        auto slab = makeSlab(context, firstUnit, units);
        std::lock_guard lock(registry.mutex);
        if (slab == nullptr) {
            shadow->slabFailedUntil[slabIndex] = Recorder::Presents() + 1;
            Stats().refused.fetch_add(1, std::memory_order_relaxed);
            Stats().refusedBytes.fetch_add(end - begin, std::memory_order_relaxed);
            return std::nullopt;
        }
        if (shadow->slabs[slabIndex] == nullptr) {
            shadow->slabs[slabIndex] = slab;
            if (slabIndex < shadow->slabCache.size()) shadow->slabCache[slabIndex].dirty = true;
            registry.liveBytes += SlabBytes(*slab);
            registry.peakBytes = std::max(registry.peakBytes, registry.liveBytes);
            ++registry.liveSlabs;
        }
    }
    // A unit the copy covers partly keeps its other bytes from the slab when fresh, else from a
    // seed of the import: the stamps must see the CPU's stores into it first (the write-back's own
    // walk covers the stored span only, not the unit's remainder outside the surface).
    for (auto unit = first; unit <= last; unit = last) {
        const auto [unitBegin, unitEnd] = shadow->UnitRange(unit);
        if (!(begin <= unitBegin && end >= unitEnd) && unitEnd > unitBegin) GuestMemory::CollectWritesUncached(unitBegin, static_cast<std::size_t>(unitEnd - unitBegin));
        if (unit == last) break;
    }
    std::lock_guard lock(registry.mutex);
    const auto& slab = shadow->slabs[slabIndex];
    if (slab == nullptr) return std::nullopt;
    slab->lastUse = Recorder::Presents();
    ShadowDestination destination{slab->buffer, SlabOffset(import, *slab, begin), slab, {}, std::make_shared<ShadowSlabPin>(slab)};
    std::vector<std::uint8_t> changed, cpu;
    bool queried = false;
    for (auto unit = first; unit <= last; ++unit) {
        const auto [unitBegin, unitEnd] = shadow->UnitRange(unit);
        if (begin <= unitBegin && end >= unitEnd) continue;
        if (!queried) {
            changedUnits(*shadow, first, last, changed, cpu);
            queried = true;
        }
        const auto k = static_cast<std::size_t>(unit - first);
        if (shadow->generation[unit] != 0 && changed[k] == 0) continue;
        destination.seedUnits.emplace_back(unitBegin, unitEnd);
    }
    return destination;
}

std::vector<ShadowRun> ShadowSources(const Context& context, const HostImport& import, std::uint64_t surfaceBase, std::span<const std::pair<std::uint64_t, std::uint64_t>> runs, std::span<const std::pair<std::uint64_t, std::uint64_t>> tailBlocks, bool countReads) {
    std::vector<ShadowRun> result;
    if (runs.empty()) return result;
    const auto importPiece = [&](std::uint64_t begin, std::uint64_t end) {
        result.push_back({begin, end, import.buffer, HostImportOffset(import, surfaceBase + begin), false, nullptr});
        if (countReads) Stats().detiledImportBytes.fetch_add(end - begin, std::memory_order_relaxed);
    };
    std::shared_ptr<UnitShadow> shadow;
    if (UnitShadowEnabled()) {
        auto& registry = Registry();
        std::lock_guard lock(registry.mutex);
        shadow = find(registry, import);
        if (shadow != nullptr && (shadow->context.device != context.device || (shadow->liveUnits == 0 && std::none_of(shadow->generation.begin(), shadow->generation.end(), [](std::uint64_t generation) { return generation != 0; })))) shadow = nullptr;
    }
    if (shadow == nullptr) {
        for (const auto& [begin, end] : runs) importPiece(begin, end);
        if (countReads) Stats().detiledImport.fetch_add(1, std::memory_order_relaxed);
        return result;
    }
    const auto first = shadow->UnitOf(surfaceBase + runs.front().first);
    const auto last = shadow->UnitOf(surfaceBase + runs.back().second - 1);
    std::vector<std::uint8_t> fresh(static_cast<std::size_t>(last - first + 1), 0);
    std::vector<std::shared_ptr<ShadowSlab>> slabs(shadow->slabs.size());
    {
        auto& registry = Registry();
        std::lock_guard lock(registry.mutex);
        std::vector<std::uint8_t> changed, cpu;
        changedUnits(*shadow, first, last, changed, cpu);
        for (auto unit = first; unit <= last; ++unit) {
            const auto k = static_cast<std::size_t>(unit - first);
            const auto& slab = shadow->slabs[static_cast<std::size_t>(unit / SlabUnits())];
            fresh[k] = shadow->generation[unit] != 0 && changed[k] == 0 && slab != nullptr ? 1 : 0;
        }
        slabs = shadow->slabs;
    }
    // A tail block is moved whole by one window: its units take one source.
    for (const auto& [tailBegin, tailEnd] : tailBlocks) {
        if (tailEnd <= tailBegin) continue;
        const auto tailFirst = shadow->UnitOf(surfaceBase + tailBegin);
        const auto tailLast = shadow->UnitOf(surfaceBase + tailEnd - 1);
        if (tailFirst < first || tailLast > last) continue;
        bool anyFresh = false, anyImport = false;
        for (auto unit = tailFirst; unit <= tailLast; ++unit) (fresh[static_cast<std::size_t>(unit - first)] != 0 ? anyFresh : anyImport) = true;
        if (!anyFresh || !anyImport) continue;
        PublishShadow(surfaceBase + tailBegin, static_cast<std::size_t>(tailEnd - tailBegin), PublishScope::Whole, PublishReason::TailMip);
        Stats().tailPublishes.fetch_add(1, std::memory_order_relaxed);
        for (auto unit = tailFirst; unit <= tailLast; ++unit) fresh[static_cast<std::size_t>(unit - first)] = 0;
    }
    std::uint64_t shadowBytes = 0, importBytes = 0;
    const auto present = Recorder::Presents();
    for (const auto& [runBegin, runEnd] : runs) {
        if (runEnd <= runBegin) continue;
        const auto guestBegin = surfaceBase + runBegin;
        const auto guestEnd = surfaceBase + runEnd;
        for (auto unit = shadow->UnitOf(guestBegin); unit <= shadow->UnitOf(guestEnd - 1); ++unit) {
            const auto pieceBegin = std::max(guestBegin, shadow->UnitBegin(unit)) - surfaceBase;
            const auto pieceEnd = std::min(guestEnd, shadow->UnitBegin(unit + 1)) - surfaceBase;
            if (pieceEnd <= pieceBegin) continue;
            const bool isFresh = fresh[static_cast<std::size_t>(unit - first)] != 0;
            const auto& slab = isFresh ? slabs[static_cast<std::size_t>(unit / SlabUnits())] : nullptr;
            if (!result.empty() && result.back().end == pieceBegin && result.back().shadow == isFresh && result.back().slab == slab) {
                result.back().end = pieceEnd;
            } else if (isFresh) {
                slab->lastUse = present;
                result.push_back({pieceBegin, pieceEnd, slab->buffer, SlabOffset(import, *slab, surfaceBase + pieceBegin), true, slab});
            } else {
                result.push_back({pieceBegin, pieceEnd, import.buffer, HostImportOffset(import, surfaceBase + pieceBegin), false, nullptr});
            }
            (isFresh ? shadowBytes : importBytes) += pieceEnd - pieceBegin;
        }
    }
    if (!countReads) shadowBytes = importBytes = 0;
    if (shadowBytes != 0) {
        Stats().detiledShadow.fetch_add(1, std::memory_order_relaxed);
        Stats().detiledShadowBytes.fetch_add(shadowBytes, std::memory_order_relaxed);
    }
    if (importBytes != 0) {
        Stats().detiledImport.fetch_add(1, std::memory_order_relaxed);
        Stats().detiledImportBytes.fetch_add(importBytes, std::memory_order_relaxed);
    }
    if (ShadowVerify()) {
        std::vector<std::uint8_t> changed, cpu;
        std::lock_guard lock(Registry().mutex);
        changedUnits(*shadow, first, last, changed, cpu);
        for (const auto& run : result) {
            if (!run.shadow) continue;
            for (auto unit = shadow->UnitOf(surfaceBase + run.begin); unit <= shadow->UnitOf(surfaceBase + run.end - 1); ++unit) {
                Stats().verified.fetch_add(1, std::memory_order_relaxed);
                if (changed[static_cast<std::size_t>(unit - first)] != 0) Stats().mismatches.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }
    return result;
}

void MarkShadowed(const HostImport& import, std::span<const ShadowedRange> ranges, std::uint64_t generation) {
    if (!UnitShadowEnabled() || ranges.empty()) return;
    const bool watched = generation != 0;
    std::optional<PublishInProgress> inProgress;
    if (!watched) inProgress.emplace();
    auto& registry = Registry();
    std::shared_ptr<UnitShadow> shadow;
    std::vector<SlabCopies> copies;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> stored;
    std::uint64_t storedBytes = 0;
    std::uint64_t bytes = 0;
    std::uint64_t lost = 0;
    {
        std::lock_guard lock(registry.mutex);
        shadow = find(registry, import);
        if (shadow == nullptr) return;
        const auto present = Recorder::Presents();
        bool changesLive = false;
        std::set<std::uint64_t> handed;
        for (const auto& [begin, end, slab] : ranges) {
            if (end <= begin) continue;
            bytes += end - begin;
            for (auto unit = shadow->UnitOf(begin); unit <= shadow->UnitOf(end - 1); ++unit) {
                const auto& current = shadow->slabs[static_cast<std::size_t>(unit / SlabUnits())];
                if (current == nullptr || current != slab) {
                    // The copies went into a slab the shadow no longer holds: the import keeps
                    // whatever it had, as after a refused piece.
                    ++lost;
                    continue;
                }
                const auto from = static_cast<std::uint32_t>(std::max(begin, shadow->UnitBegin(unit)) - shadow->UnitBegin(unit));
                const auto to = static_cast<std::uint32_t>(std::min(end, shadow->UnitBegin(unit + 1)) - shadow->UnitBegin(unit));
                auto& produced = shadow->produced[unit];
                if (watched) {
                    if (shadow->SetLiveBit(unit)) {
                        produced.clear();
                        changesLive = true;
                    }
                } else if (handed.insert(unit).second) {
                    if (shadow->ClearLiveBit(unit)) {
                        changesLive = true;
                    } else {
                        produced.clear();
                    }
                }
                AddProducedSpan(produced, from, to);
                shadow->generation[unit] = generation;
                shadow->published[unit] = 0;
                shadow->DirtySlab(unit);
                current->lastUse = present;
            }
        }
        for (const auto unit : handed) appendProduced(*shadow, unit, copies, stored, storedBytes);
        if (changesLive) liveChanged();
    }
    if (!stored.empty()) {
        Stats().published[static_cast<std::size_t>(PublishReason::Unwatched)].fetch_add(1, std::memory_order_relaxed);
        Stats().publishedBytes[static_cast<std::size_t>(PublishReason::Unwatched)].fetch_add(storedBytes, std::memory_order_relaxed);
        noteUnwatchedStore(storedBytes, stored.front().first);
        recordCopies(*shadow, copies, stored, storedBytes);
        if (ShadowVerify()) verifyPublished(*shadow, copies);
    }
    if (lost != 0) {
        NoteResultWarning(ResultWarning::ShadowResultsLost);
        Stats().slabLost.fetch_add(lost, std::memory_order_relaxed);
        static std::atomic<int> reports{0};
        if (reports.fetch_add(1) < 4) std::fprintf(stderr, "[shadow] %llu retiled units of import 0x%llx lost their slab before they were marked\n", static_cast<unsigned long long>(lost), static_cast<unsigned long long>(import.base));
    }
    Stats().retiled.fetch_add(1, std::memory_order_relaxed);
    Stats().retiledBytes.fetch_add(bytes, std::memory_order_relaxed);
    // The resource cache's pending memos (fastRevalidate) must see the change of the surface's
    // source, as they see a write-back.
    StorageTexture::BumpPendingSerial();
}

void RetireShadow(VkDevice device, const HostImport& import, const std::function<bool(std::uint64_t, std::uint64_t)>& registered) {
    if (!UnitShadowEnabled()) return;
    auto& registry = Registry();
    std::shared_ptr<UnitShadow> shadow;
    std::vector<std::uint8_t> selected;
    bool any = false;
    std::uint64_t dropped = 0;
    {
        std::lock_guard lock(registry.mutex);
        shadow = find(registry, import);
        if (shadow == nullptr) return;
        // The memory the title took back holds its bytes now: only a unit still inside a readable
        // registered range receives its results.
        if (shadow->liveUnits != 0 && shadow->Units() != 0) {
            selected.assign(static_cast<std::size_t>(shadow->Units()), 0);
            shadow->ForEachLive(0, shadow->Units() - 1, [&](std::uint64_t unit) {
                const auto [begin, end] = shadow->UnitRange(unit);
                if (end > begin && registered(begin, end)) {
                    selected[static_cast<std::size_t>(unit)] = 1;
                    any = true;
                } else {
                    shadow->generation[unit] = 0;
                    shadow->ClearLiveBit(unit);
                    ++dropped;
                }
            });
        }
        if (dropped != 0) liveChanged();
    }
    if (dropped != 0) Stats().droppedOnRetire.fetch_add(dropped, std::memory_order_relaxed);
    std::size_t published = 0;
    if (any) {
        if (GuestMemory::GpuMutex().HeldByThisThread() && shadow->context.device == device) {
            published = publishUnits(shadow, 0, shadow->Units() - 1, selected, PublishReason::Retire);
        } else {
            NoteResultWarning(ResultWarning::ShadowResultsLost);
            Stats().lostOnRetire.fetch_add(shadow->liveUnits, std::memory_order_relaxed);
            static std::atomic<int> reports{0};
            if (reports.fetch_add(1) < 4) std::fprintf(stderr, "[shadow] import 0x%llx+0x%llx retired outside the device lock: %u shadowed units lost\n", static_cast<unsigned long long>(import.base), static_cast<unsigned long long>(import.bytes), shadow->liveUnits);
        }
    }
    std::lock_guard lock(registry.mutex);
    const auto found = registry.byBase.find(import.base);
    if (found == registry.byBase.end() || found->second != shadow) return;
    for (const auto& slab : shadow->slabs) {
        if (slab == nullptr) continue;
        registry.liveBytes -= SlabBytes(*slab);
        --registry.liveSlabs;
    }
    ++registry.retired;
    if (TraceEnabled()) std::fprintf(stderr, "[shadow] retire import 0x%llx+0x%llx: %zu units published, %llu dropped (memory no longer registered)\n", static_cast<unsigned long long>(import.base), static_cast<unsigned long long>(import.bytes), published, static_cast<unsigned long long>(dropped));
    registry.byBase.erase(found);
    liveChanged();
}

bool RetireShadowReadsRegistered(const HostImport& import) {
    if (!UnitShadowEnabled()) return false;
    auto& registry = Registry();
    std::lock_guard lock(registry.mutex);
    const auto shadow = find(registry, import);
    if (shadow == nullptr || shadow->liveUnits == 0 || shadow->Units() == 0) return false;
    bool reads = false;
    shadow->ForEachLive(0, shadow->Units() - 1, [&](std::uint64_t unit) {
        const auto [begin, end] = shadow->UnitRange(unit);
        if (end > begin) {
            reads = true;
            return true;
        }
        return false;
    });
    return reads;
}

std::vector<ShadowBdaOverlay> CollectShadowBdaOverlays(VkDevice device, std::uint64_t address, std::size_t bytes, bool writable) {
    if (!UnitShadowEnabled() || bytes == 0) return {};
    const auto end = bytes > std::numeric_limits<std::uint64_t>::max() - address ? std::numeric_limits<std::uint64_t>::max() : address + bytes;
    if (end <= address) return {};
    const bool useCache = !RuntimeSwitches::Set(RuntimeSwitch::NoShadowOverlayCache);
    struct LiveCandidate {
        std::shared_ptr<UnitShadow> shadow;
        std::uint64_t first = 0;
        std::uint64_t last = 0;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> liveRuns;
        std::vector<std::uint64_t> failedUnits;
        std::vector<std::size_t> slabs;
    };
    std::vector<LiveCandidate> candidates;
    {
        auto& registry = Registry();
        std::lock_guard lock(registry.mutex);
        anyOverlapping(registry, address, end, [&](const std::shared_ptr<UnitShadow>& shadow) {
            if (shadow->context.device != device || shadow->liveUnits == 0) return false;
            const auto begin = std::max(address, shadow->importBase);
            const auto stop = std::min(end, shadow->ImportEnd());
            if (stop <= begin) return false;
            const auto first = shadow->UnitOf(begin);
            const auto last = shadow->UnitOf(stop - 1);
            std::vector<std::pair<std::uint64_t, std::uint64_t>> liveRuns;
            std::vector<std::size_t> slabs;
            if (useCache && !shadow->slabCache.empty()) {
                const auto firstSlab = static_cast<std::size_t>(first / SlabUnits());
                const auto lastSlab = std::min(shadow->slabCache.size() - 1, static_cast<std::size_t>(last / SlabUnits()));
                for (auto s = firstSlab; s <= lastSlab; ++s) {
                    shadow->RefreshSlabCache(s);
                    const auto& cache = shadow->slabCache[s];
                    if (cache.liveUnits == 0) continue;
                    bool addedSlab = false;
                    for (const auto& [r0, r1] : cache.runs) {
                        const auto c0 = std::max(r0, first);
                        const auto c1 = std::min(r1, last);
                        if (c0 > c1) continue;
                        if (!addedSlab) {
                            slabs.push_back(s);
                            addedSlab = true;
                        }
                        if (!liveRuns.empty() && liveRuns.back().second + 1 == c0) {
                            liveRuns.back().second = c1;
                        } else {
                            liveRuns.emplace_back(c0, c1);
                        }
                    }
                }
            } else {
                shadow->ForEachLive(first, last, [&](std::uint64_t unit) {
                    if (!liveRuns.empty() && liveRuns.back().second + 1 == unit) {
                        liveRuns.back().second = unit;
                    } else {
                        liveRuns.emplace_back(unit, unit);
                    }
                });
            }
            if (!liveRuns.empty()) candidates.push_back({shadow, first, last, std::move(liveRuns), {}, std::move(slabs)});
            return false;
        });
    }
    if (candidates.empty()) return {};
    for (auto& candidate : candidates) {
        for (const auto& [runFirst, runLast] : candidate.liveRuns) collectUnits(*candidate.shadow, runFirst, runLast, candidate.failedUnits);
    }
    struct Fallback {
        std::shared_ptr<UnitShadow> shadow;
        std::uint64_t first = 0;
        std::uint64_t last = 0;
        std::vector<std::uint8_t> selected;
    };
    std::vector<Fallback> fallbacks;
    std::vector<ShadowBdaOverlay> overlays;
    const auto present = Recorder::Presents();
    {
        auto& registry = Registry();
        std::lock_guard lock(registry.mutex);
        std::vector<std::uint8_t> changed, cpu;
        if (useCache) {
            std::vector<GuestMemory::UnchangedQuery> queries;
            std::vector<std::vector<std::size_t>> queryIndices(candidates.size());
            constexpr std::size_t NoQuery = std::numeric_limits<std::size_t>::max();
            for (std::size_t ci = 0; ci < candidates.size(); ++ci) {
                const auto& candidate = candidates[ci];
                const auto& shadow = candidate.shadow;
                queryIndices[ci].assign(candidate.slabs.size(), NoQuery);
                for (std::size_t si = 0; si < candidate.slabs.size(); ++si) {
                    const auto s = candidate.slabs[si];
                    const bool wasDirty = shadow->slabCache[s].dirty;
                    if (wasDirty) shadow->RefreshSlabCache(s);
                    const auto& cache = shadow->slabCache[s];
                    if (cache.liveUnits == 0) continue;
                    const auto& slab = shadow->slabs[s];
                    const bool slabFailed = !cache.runs.empty() && anyUnitIn(candidate.failedUnits, cache.runs.front().first, cache.runs.back().second);
                    if (!wasDirty && !slabFailed && !cache.hasFallback && slab != nullptr && slab->deviceAddress != 0 && shadow->importAddress != 0 && address <= cache.liveBegin && end >= cache.liveEnd && cache.liveEnd > cache.liveBegin) {
                        queryIndices[ci][si] = queries.size();
                        const auto checkGen = cache.verifiedGen != 0 ? cache.verifiedGen : cache.minGeneration;
                        queries.push_back({cache.liveBegin, static_cast<std::size_t>(cache.liveEnd - cache.liveBegin), checkGen});
                    }
                }
            }
            std::vector<std::uint8_t> unchanged(queries.size(), 0);
            if (!queries.empty()) GuestMemory::BlocksUnchangedSince(queries, unchanged);
            for (std::size_t ci = 0; ci < candidates.size(); ++ci) {
                const auto& candidate = candidates[ci];
                const auto& shadow = candidate.shadow;
                bool droppedStale = false;
                for (std::size_t si = 0; si < candidate.slabs.size(); ++si) {
                    const auto s = candidate.slabs[si];
                    const auto& cache = shadow->slabCache[s];
                    if (cache.liveUnits == 0) continue;
                    const auto qIdx = queryIndices[ci][si];
                    if (qIdx != NoQuery && unchanged[qIdx] != 0) {
                        const auto& slab = shadow->slabs[s];
                        slab->lastUse = present;
                        std::shared_ptr<ShadowSlabPin> pin;
                        if (writable) pin = std::make_shared<ShadowSlabPin>(slab);
                        for (const auto& ov : cache.overlays) {
                            overlays.push_back({ov.begin, ov.end, ov.deviceAddress, shadow->importBase, shadow->importAddress, ov.generation, slab, pin});
                        }
                        continue;
                    }
                    std::shared_ptr<ShadowSlabPin> slabPin;
                    bool slabDroppedStale = false;
                    bool slabHadFallback = false;
                    bool anyRunChecked = false;
                    std::uint64_t minObservedGen = std::numeric_limits<std::uint64_t>::max();
                    for (const auto& [r0, r1] : cache.runs) {
                        const auto runFirst = std::max(r0, candidate.first);
                        const auto runLast = std::min(r1, candidate.last);
                        if (runFirst > runLast) continue;
                        std::uint64_t observedGen = 0;
                        changedCollectedUnits(*shadow, runFirst, runLast, candidate.failedUnits, changed, cpu, &observedGen);
                        anyRunChecked = true;
                        minObservedGen = std::min(minObservedGen, observedGen);
                        std::vector<std::uint8_t> selected;
                        bool anyFallback = false;
                        for (auto unit = runFirst; unit <= runLast; ++unit) {
                            if (!shadow->Live(unit)) continue;
                            const auto k = static_cast<std::size_t>(unit - runFirst);
                            if (changed[k] == UnitNotCollected) {
                                fallbacks.push_back({shadow, unit, unit, {1}});
                                slabHadFallback = true;
                                continue;
                            }
                            if (changed[k] == GuestMemory::BlockWritten) {
                                shadow->generation[unit] = 0;
                                shadow->published[unit] = 0;
                                shadow->ClearLiveBit(unit);
                                (cpu[k] != 0 ? Stats().staleDroppedCpu : Stats().staleDroppedDriver).fetch_add(1, std::memory_order_relaxed);
                                slabDroppedStale = true;
                                droppedStale = true;
                                continue;
                            }
                            const auto& slab = shadow->slabs[s];
                            const auto [unitBegin, unitEnd] = shadow->UnitRange(unit);
                            const auto& produced = shadow->produced[unit];
                            const bool fullUnit = produced.size() == 1 && shadow->UnitBegin(unit) + produced.front().first <= unitBegin && shadow->UnitBegin(unit) + produced.front().second >= unitEnd;
                            if (slab == nullptr || slab->deviceAddress == 0 || shadow->importAddress == 0 || !fullUnit) {
                                if (selected.empty()) selected.assign(static_cast<std::size_t>(runLast - runFirst + 1), 0);
                                selected[k] = 1;
                                anyFallback = true;
                                slabHadFallback = true;
                                continue;
                            }
                            slab->lastUse = present;
                            std::shared_ptr<ShadowSlabPin> pin;
                            if (writable) {
                                if (slabPin == nullptr) slabPin = std::make_shared<ShadowSlabPin>(slab);
                                pin = slabPin;
                            }
                            for (const auto& [from, to] : produced) {
                                const auto sBegin = std::max(unitBegin, shadow->UnitBegin(unit) + from);
                                const auto sEnd = std::min(unitEnd, shadow->UnitBegin(unit) + to);
                                if (sEnd <= sBegin) continue;
                                const VkDeviceAddress slabAddr = slab->deviceAddress + (unit - slab->firstUnit) * UnitBytes + (sBegin - shadow->UnitBegin(unit));
                                if (!overlays.empty() && overlays.back().end == sBegin && overlays.back().slab == slab && overlays.back().deviceAddress + (overlays.back().end - overlays.back().begin) == slabAddr && overlays.back().importBase == shadow->importBase && overlays.back().importAddress == shadow->importAddress) {
                                    overlays.back().end = sEnd;
                                    overlays.back().generation = std::min(overlays.back().generation, shadow->generation[unit]);
                                } else {
                                    overlays.push_back({sBegin, sEnd, slabAddr, shadow->importBase, shadow->importAddress, shadow->generation[unit], slab, pin});
                                }
                            }
                        }
                        if (anyFallback) fallbacks.push_back({shadow, runFirst, runLast, std::move(selected)});
                    }
                    if (!slabDroppedStale && !slabHadFallback && !cache.hasFallback && !shadow->slabCache[s].dirty && anyRunChecked && minObservedGen != 0 && minObservedGen != std::numeric_limits<std::uint64_t>::max() && address <= cache.liveBegin && end >= cache.liveEnd) {
                        shadow->slabCache[s].verifiedGen = minObservedGen;
                    }
                }
                if (droppedStale) liveChanged();
            }
        } else {
            for (const auto& candidate : candidates) {
                const auto& shadow = candidate.shadow;
                bool droppedStale = false;
                std::map<const ShadowSlab*, std::shared_ptr<ShadowSlabPin>> slabPins;
                for (const auto& [runFirst, runLast] : candidate.liveRuns) {
                    changedCollectedUnits(*shadow, runFirst, runLast, candidate.failedUnits, changed, cpu);
                    std::vector<std::uint8_t> selected;
                    bool anyFallback = false;
                    for (auto unit = runFirst; unit <= runLast; ++unit) {
                        if (!shadow->Live(unit)) continue;
                        const auto k = static_cast<std::size_t>(unit - runFirst);
                        if (changed[k] == UnitNotCollected) {
                            fallbacks.push_back({shadow, unit, unit, {1}});
                            continue;
                        }
                        if (changed[k] == GuestMemory::BlockWritten) {
                            shadow->generation[unit] = 0;
                            shadow->published[unit] = 0;
                            shadow->ClearLiveBit(unit);
                            (cpu[k] != 0 ? Stats().staleDroppedCpu : Stats().staleDroppedDriver).fetch_add(1, std::memory_order_relaxed);
                            droppedStale = true;
                            continue;
                        }
                        const auto& slab = shadow->slabs[static_cast<std::size_t>(unit / SlabUnits())];
                        const auto [unitBegin, unitEnd] = shadow->UnitRange(unit);
                        const auto& produced = shadow->produced[unit];
                        const bool fullUnit = produced.size() == 1 && shadow->UnitBegin(unit) + produced.front().first <= unitBegin && shadow->UnitBegin(unit) + produced.front().second >= unitEnd;
                        if (slab == nullptr || slab->deviceAddress == 0 || shadow->importAddress == 0 || !fullUnit) {
                            if (selected.empty()) selected.assign(static_cast<std::size_t>(runLast - runFirst + 1), 0);
                            selected[k] = 1;
                            anyFallback = true;
                            continue;
                        }
                        slab->lastUse = present;
                        std::shared_ptr<ShadowSlabPin> pin;
                        if (writable) {
                            auto& cachedPin = slabPins[slab.get()];
                            if (cachedPin == nullptr) cachedPin = std::make_shared<ShadowSlabPin>(slab);
                            pin = cachedPin;
                        }
                        for (const auto& [from, to] : produced) {
                            const auto sBegin = std::max(unitBegin, shadow->UnitBegin(unit) + from);
                            const auto sEnd = std::min(unitEnd, shadow->UnitBegin(unit) + to);
                            if (sEnd <= sBegin) continue;
                            const VkDeviceAddress slabAddr = slab->deviceAddress + (unit - slab->firstUnit) * UnitBytes + (sBegin - shadow->UnitBegin(unit));
                            if (!overlays.empty() && overlays.back().end == sBegin && overlays.back().slab == slab && overlays.back().deviceAddress + (overlays.back().end - overlays.back().begin) == slabAddr && overlays.back().importBase == shadow->importBase && overlays.back().importAddress == shadow->importAddress) {
                                overlays.back().end = sEnd;
                                overlays.back().generation = std::min(overlays.back().generation, shadow->generation[unit]);
                            } else {
                                overlays.push_back({sBegin, sEnd, slabAddr, shadow->importBase, shadow->importAddress, shadow->generation[unit], slab, pin});
                            }
                        }
                    }
                    if (anyFallback) fallbacks.push_back({shadow, runFirst, runLast, std::move(selected)});
                }
                if (droppedStale) liveChanged();
            }
        }
    }
    for (const auto& fb : fallbacks) publishUnits(fb.shadow, fb.first, fb.last, fb.selected, PublishReason::Address);
    std::sort(overlays.begin(), overlays.end(), [](const ShadowBdaOverlay& a, const ShadowBdaOverlay& b) { return a.begin < b.begin; });
    return overlays;
}

void FilterShadowOverlayWrites(VkDevice device, std::span<const ShadowBdaOverlay> overlays, std::span<const std::pair<std::uint64_t, std::uint64_t>> writtenPages) {
    if (overlays.empty() || writtenPages.empty()) return;
    struct Overlap {
        std::uint64_t importBase = 0;
        VkDeviceAddress importAddress = 0;
        std::uint64_t cBegin = 0;
        std::uint64_t cEnd = 0;
    };
    std::vector<Overlap> overlaps;
    for (const auto& [wBegin, wEnd] : writtenPages) {
        if (wEnd <= wBegin) continue;
        auto it = std::lower_bound(overlays.begin(), overlays.end(), wBegin, [](const ShadowBdaOverlay& ov, std::uint64_t addr) { return ov.end <= addr; });
        for (; it != overlays.end() && it->begin < wEnd; ++it) {
            const auto cBegin = std::max(wBegin, it->begin);
            const auto cEnd = std::min(wEnd, it->end);
            if (cEnd <= cBegin) continue;
            const auto unitBegin = std::max(it->begin, cBegin & ~(UnitBytes - 1));
            const auto roundedEnd = (cEnd - 1) & ~(UnitBytes - 1);
            const auto unitEnd = roundedEnd > std::numeric_limits<std::uint64_t>::max() - UnitBytes ? it->end : std::min(it->end, roundedEnd + UnitBytes);
            if (unitEnd > unitBegin) overlaps.push_back({it->importBase, it->importAddress, unitBegin, unitEnd});
        }
    }
    if (overlaps.empty()) return;
    std::sort(overlaps.begin(), overlaps.end(), [](const Overlap& a, const Overlap& b) {
        if (a.importBase != b.importBase) return a.importBase < b.importBase;
        if (a.importAddress != b.importAddress) return a.importAddress < b.importAddress;
        if (a.cBegin != b.cBegin) return a.cBegin < b.cBegin;
        return a.cEnd < b.cEnd;
    });
    std::size_t mergedCount = 0;
    for (const auto& overlap : overlaps) {
        if (mergedCount != 0 && overlaps[mergedCount - 1].importBase == overlap.importBase && overlaps[mergedCount - 1].importAddress == overlap.importAddress && overlaps[mergedCount - 1].cEnd >= overlap.cBegin) {
            overlaps[mergedCount - 1].cEnd = std::max(overlaps[mergedCount - 1].cEnd, overlap.cEnd);
        } else {
            overlaps[mergedCount++] = overlap;
        }
    }
    overlaps.resize(mergedCount);
    for (const auto& overlap : overlaps) {
        GuestMemory::CollectWritesUncached(overlap.cBegin, static_cast<std::size_t>(overlap.cEnd - overlap.cBegin));
    }
    auto& registry = Registry();
    std::lock_guard lock(registry.mutex);
    std::vector<std::uint8_t> changed, cpu;
    bool cleared = false;
    for (const auto& overlap : overlaps) {
        const auto found = registry.byBase.find(overlap.importBase);
        if (found == registry.byBase.end()) continue;
        const auto& shadow = found->second;
        if (shadow->context.device != device || shadow->importAddress != overlap.importAddress) continue;
        const auto first = shadow->UnitOf(overlap.cBegin);
        const auto last = shadow->UnitOf(overlap.cEnd - 1);
        changedUnits(*shadow, first, last, changed, cpu);
        for (auto unit = first; unit <= last; ++unit) {
            const auto k = static_cast<std::size_t>(unit - first);
            if (shadow->Live(unit) && changed[k] == GuestMemory::BlockWritten) {
                shadow->generation[unit] = 0;
                shadow->published[unit] = 0;
                if (shadow->ClearLiveBit(unit)) cleared = true;
                (cpu[k] != 0 ? Stats().staleDroppedCpu : Stats().staleDroppedDriver).fetch_add(1, std::memory_order_relaxed);
            }
        }
    }
    if (cleared) liveChanged();
}

void AdvanceShadowOverlayWrites(VkDevice device, std::span<const ShadowBdaOverlay> overlays, std::span<const std::pair<std::uint64_t, std::uint64_t>> writtenPages, std::uint64_t newGeneration) {
    if (overlays.empty() || writtenPages.empty() || newGeneration == 0) return;
    auto& registry = Registry();
    std::lock_guard lock(registry.mutex);
    std::vector<std::uint8_t> changed, cpu;
    bool updated = false;
    for (const auto& [wBegin, wEnd] : writtenPages) {
        if (wEnd <= wBegin) continue;
        auto it = std::lower_bound(overlays.begin(), overlays.end(), wBegin, [](const ShadowBdaOverlay& ov, std::uint64_t addr) { return ov.end <= addr; });
        for (; it != overlays.end() && it->begin < wEnd; ++it) {
            const auto found = registry.byBase.find(it->importBase);
            if (found == registry.byBase.end()) continue;
            const auto& shadow = found->second;
            if (shadow->context.device != device || shadow->importAddress != it->importAddress) continue;
            const auto cBegin = std::max(wBegin, it->begin);
            const auto cEnd = std::min(wEnd, it->end);
            if (cEnd <= cBegin) continue;
            const auto first = shadow->UnitOf(cBegin);
            const auto last = shadow->UnitOf(cEnd - 1);
            changedUnits(*shadow, first, last, changed, cpu);
            for (auto unit = first; unit <= last; ++unit) {
                const auto k = static_cast<std::size_t>(unit - first);
                if (cpu[k] != 0 || shadow->generation[unit] == 0) continue;
                if (shadow->generation[unit] >= it->generation && shadow->generation[unit] < newGeneration && shadow->published[unit] == 0) {
                    const auto [uBegin, uEnd] = shadow->UnitRange(unit);
                    if (!GuestMemory::CpuUnchangedSinceLastCollect(uBegin, static_cast<std::size_t>(uEnd - uBegin), shadow->generation[unit])) continue;
                    shadow->generation[unit] = newGeneration;
                    shadow->DirtySlab(unit);
                    updated = true;
                }
            }
        }
    }
    if (updated) liveChanged();
}

void PublishAllShadows(const Context& context, PublishReason reason) {
    if (!UnitShadowEnabled()) return;
    std::vector<std::shared_ptr<UnitShadow>> shadows;
    {
        auto& registry = Registry();
        std::lock_guard lock(registry.mutex);
        for (const auto& [base, shadow] : registry.byBase) {
            if (shadow->context.device == context.device) shadows.push_back(shadow);
        }
    }
    for (const auto& shadow : shadows) publishRange(shadow, shadow->importBase, shadow->ImportEnd(), PublishScope::Whole, reason);
}

void DestroyShadows(VkDevice device) {
    auto& registry = Registry();
    std::lock_guard lock(registry.mutex);
    for (auto it = registry.byBase.begin(); it != registry.byBase.end();) {
        if (it->second->context.device != device) {
            ++it;
            continue;
        }
        for (const auto& slab : it->second->slabs) {
            if (slab == nullptr) continue;
            registry.liveBytes -= SlabBytes(*slab);
            --registry.liveSlabs;
        }
        it = registry.byBase.erase(it);
        liveChanged();
    }
}

std::string ShadowReport() {
    auto& statistics = Stats();
    const auto take = [](std::atomic<std::uint64_t>& counter) { return static_cast<unsigned long long>(counter.exchange(0, std::memory_order_relaxed)); };
    const auto mib = [](unsigned long long bytes) { return bytes / 1048576.0; };
    char text[256];
    std::string line;
    if (!UnitShadowEnabled()) return "; shadow: off";
    std::snprintf(text, sizeof(text), "; shadow: retiled %llu/%.1f (refused %llu/%.1f to import), seeds %llu/%.1f, detiled from shadow %llu/%.1f, from import %llu/%.1f, tail publishes %llu, published", take(statistics.retiled), mib(take(statistics.retiledBytes)), take(statistics.refused), mib(take(statistics.refusedBytes)), take(statistics.seeds), mib(take(statistics.seedBytes)), take(statistics.detiledShadow), mib(take(statistics.detiledShadowBytes)), take(statistics.detiledImport), mib(take(statistics.detiledImportBytes)), take(statistics.tailPublishes));
    line += text;
    unsigned long long publishedTotal = 0, publishedBytesTotal = 0;
    std::string reasons;
    for (std::size_t i = 0; i < ReasonCount; ++i) {
        const auto count = take(statistics.published[i]);
        const auto bytes = take(statistics.publishedBytes[i]);
        publishedTotal += count;
        publishedBytesTotal += bytes;
        if (count == 0) continue;
        std::snprintf(text, sizeof(text), " %s %llu/%.1f", ReasonNames[i], count, mib(bytes));
        reasons += text;
    }
    const auto cpuDropped = take(statistics.staleDroppedCpu), driverDropped = take(statistics.staleDroppedDriver);
    unsigned long long liveSlabs = 0, liveBytes = 0, peakBytes = 0, retired = 0;
    {
        auto& registry = Registry();
        std::lock_guard lock(registry.mutex);
        liveSlabs = registry.liveSlabs;
        liveBytes = registry.liveBytes;
        peakBytes = registry.peakBytes;
        retired = registry.retired;
    }
    std::snprintf(text, sizeof(text), " %llu/%.1f by reason {%s }, stale-dropped %llu (cpu %llu, driver %llu), skipped-in-completion %llu, slabs %llu live %.1f MiB / peak %.1f MiB, evictions %llu, slab lost %llu, retired %llu, dropped on retire %llu, lost on retire %llu", publishedTotal, mib(publishedBytesTotal), reasons.c_str(), cpuDropped + driverDropped, cpuDropped, driverDropped, take(statistics.skippedInCompletion), liveSlabs, mib(liveBytes), mib(peakBytes), take(statistics.evictions), take(statistics.slabLost), retired, take(statistics.droppedOnRetire), take(statistics.lostOnRetire));
    line += text;
    if (ShadowVerify()) {
        std::snprintf(text, sizeof(text), ", verified %llu, mismatches %llu", take(statistics.verified), take(statistics.mismatches));
        line += text;
    }
    return line;
}

}
