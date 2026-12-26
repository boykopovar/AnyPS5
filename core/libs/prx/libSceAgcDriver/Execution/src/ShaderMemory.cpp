#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/ShaderMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PushChannel.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Dispatch/DispatchCache.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureSwizzleEquations.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "ImageTableAbi.hpp"
#include "Optimization/RequestMemoryView.hpp"
#include "Optimization/ResourceMaterializer.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "Optimization/SrtWalker.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "ThreadOwned.hpp"
#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <stdexcept>
#include <vector>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace AgcDriver {
namespace {

namespace TableAbi = ShaderRecompiler::ImageTableAbi;
using DescriptorValue = ShaderRecompiler::DescriptorValue;
using ImageTableColumnSnapshot = ShaderRecompiler::ImageTableColumnSnapshot;
using TableColumn = ShaderRecompiler::TableColumn;

constexpr std::size_t TableRepeatMinSlots = 1024;
constexpr std::size_t TableRepeatBudget = 64u * 1024u * 1024u;
constexpr std::size_t TableRepeatMaxEntries = 256;
constexpr std::size_t TableRepeatMaxSources = 65536;
constexpr std::uint64_t TableRepeatPageBytes = 4096;

bool TableRepeatsEnabled() {
    static const bool enabled = [] {
        const auto* value = std::getenv("APS5_TRACE_TABLE_REPEATS");
        return value != nullptr && std::string_view(value) == "1";
    }();
    return enabled;
}

struct TableRepeatShape {
    std::uint64_t base;
    std::uint64_t size;
    std::uint64_t domainShader;
    std::uint32_t records;
    std::uint32_t keys;
    TableColumn column;

    bool operator==(const TableRepeatShape& other) const {
        return base == other.base && size == other.size && domainShader == other.domainShader &&
            records == other.records && keys == other.keys &&
            column == other.column && column.maxKey == other.column.maxKey &&
            column.unkeyed == other.column.unkeyed && column.keyDomains == other.column.keyDomains;
    }
};

struct TableRepeatFallbacks {
    bool repeated = false;
    bool full = false;
    bool descriptor = false;
};

struct PreviousTableUse {
    TableRepeatShape shape;
    std::vector<std::uint32_t> codes;
    std::vector<DescriptorValue> words;
    std::vector<std::uint64_t> pointers;
    std::uint64_t forget = 0;
    std::uint64_t tracker = 0;

    std::size_t Bytes() const {
        return sizeof(*this) + codes.capacity() * sizeof(codes.front()) + words.capacity() * sizeof(words.front()) +
            pointers.capacity() * sizeof(pointers.front()) + shape.column.keyDomains.capacity() * sizeof(ShaderRecompiler::KeyDomain) +
            shape.column.pointerHops.capacity() * sizeof(ShaderRecompiler::PointerHop);
    }

    bool SameSlot(const ImageTableColumnSnapshot& current, std::size_t index) const {
        const auto pointer = index < pointers.size() ? pointers[index] : TableAbi::UncapturedPointer;
        const auto currentPointer = index < current.pointers.size() ? current.pointers[index] : TableAbi::UncapturedPointer;
        if (pointer != currentPointer) return false;
        const auto before = codes[index];
        const auto after = current.codes[index];
        if ((before & TableAbi::PoisonFlag) || (after & TableAbi::PoisonFlag)) return before == after;
        return words[before] == current.words[after];
    }
};

struct TableRepeatRange {
    std::uint64_t address = 0;
    std::uint64_t bytes = 0;
};

TableRepeatRange TableRepeatSource(const TableRepeatShape& shape) {
    const auto& column = shape.column;
    constexpr auto maxOffset = std::numeric_limits<std::uint32_t>::max();
    const auto width = column.indirect ? 8u : column.dwordCount * 4u;
    if (width == 0u) return {};
    const auto lastOffset = column.addend + static_cast<std::uint64_t>(shape.keys - 1u) * column.stride;
    const auto lastImmediate = column.offset + static_cast<std::uint64_t>(width - 4u);
    if (lastOffset > maxOffset || lastImmediate > maxOffset ||
        (lastOffset >= column.foldedAddend && lastOffset > maxOffset - column.foldedCarry)) return {};
    const auto tailOffset = static_cast<std::uint32_t>(lastOffset);
    const auto tailImmediate = static_cast<std::uint32_t>(lastImmediate);
    std::optional<std::uint64_t> first;
    std::optional<std::uint64_t> last;
    if (column.address) {
        if ((column.offset ^ tailImmediate) >> 31u) return {};
        first = TableAbi::ScalarAddressDword(shape.base, column.addend, column.offset);
        last = TableAbi::ScalarAddressDword(shape.base, tailOffset, tailImmediate);
    } else {
        const auto head = TableAbi::ScalarBufferDword(column.addend, column.offset, shape.size);
        const auto tail = TableAbi::ScalarBufferDword(tailOffset, tailImmediate, shape.size);
        if (!head || !tail || *tail > std::numeric_limits<std::uint64_t>::max() - shape.base) return {};
        first = shape.base + *head;
        last = shape.base + *tail;
    }
    if (!first || !last || *last < *first || *last > std::numeric_limits<std::uint64_t>::max() - 4u) return {};
    return {*first, *last - *first + 4u};
}

bool TableRepeatRangeAccessible(TableRepeatRange range) {
    return range.address != 0u && range.bytes != 0u && range.bytes <= std::numeric_limits<std::uintptr_t>::max() - range.address &&
        GuestMemory::Accessible(reinterpret_cast<const void*>(range.address), static_cast<std::size_t>(range.bytes));
}

struct TableRepeatImage {
    TableRepeatRange range;
    bool fallback = false;
};

TableRepeatImage DecodeTableRepeatImage(const std::array<std::uint32_t, 8>& words) {
    if (Graphics::IsNullTextureResource(words)) return {};
    try {
        const auto resource = Graphics::DecodeTextureResource(words);
        if (resource.dccAddress != 0u || resource.samples > 1u || resource.dimension == Graphics::TextureDimension::k2DMsaa ||
            resource.tileMode == Graphics::TextureTileMode::kZ64KBX || Graphics::IsGcnDepthTiled(resource.tileMode)) return {{}, true};
        switch (Graphics::ResolveTextureFormat(resource.format)) {
            case VK_FORMAT_D16_UNORM:
            case VK_FORMAT_D32_SFLOAT:
            case VK_FORMAT_D16_UNORM_S8_UINT:
            case VK_FORMAT_D24_UNORM_S8_UINT:
            case VK_FORMAT_D32_SFLOAT_S8_UINT:
            case VK_FORMAT_X8_D24_UNORM_PACK32:
            case VK_FORMAT_S8_UINT:
                return {{}, true};
            default:
                return {{resource.baseAddress, Graphics::SurfaceGuestBytes(resource)}, false};
        }
    } catch (const std::runtime_error&) {
        return {{}, true};
    }
}

void TableRepeatCandidatePages(const TableRepeatShape& shape, std::uint32_t slot, std::unordered_set<std::uint64_t>& pages) {
    const auto& column = shape.column;
    if (column.indirect) return;
    const auto offset = column.addend + slot * column.stride;
    if (offset >= column.foldedAddend && offset > 0xffffffffu - column.foldedCarry) return;
    const auto addDword = [&](std::uint64_t address) {
        pages.insert(address / TableRepeatPageBytes);
        if (address <= std::numeric_limits<std::uint64_t>::max() - 3u)
            pages.insert((address + 3u) / TableRepeatPageBytes);
    };
    for (std::uint32_t word = 0; word < column.dwordCount; ++word) {
        const auto immediate = column.offset + word * 4u;
        if (column.address) {
            if (const auto address = TableAbi::ScalarAddressDword(shape.base, offset, immediate)) addDword(*address);
        } else if (const auto position = TableAbi::ScalarBufferDword(offset, immediate, shape.size);
                   position && *position <= std::numeric_limits<std::uint64_t>::max() - shape.base) {
            addDword(shape.base + *position);
        }
    }
}

class TableRepeatCounter {
    struct CapturedUse {
        TableRepeatShape shape;
        TableRepeatFallbacks counted;
    };
    using CapturedUses = std::unordered_multimap<std::uint64_t, CapturedUse>;

public:
    void Capture(const ShaderRecompiler::ResourceCapture& capture) {
        const auto& snapshot = capture.snapshot.tables;
        std::lock_guard lock(mutex);
        if (interval && !started) started = TraceInterval::Clock::now();
        if (!snapshot.tables.empty()) {
            CapturedUses captured;
            const auto tracker = GuestMemory::TrackerGeneration();
            const auto& plan = *capture.plan;
            struct TableUse {
                const TableColumn* column = nullptr;
                bool depth = false;
            };
            std::vector<TableUse> usesByTable(snapshot.tables.size());
            for (const auto& image : plan.info.images) {
                if (image.table == ShaderRecompiler::NoTable) continue;
                auto& use = usesByTable[image.table];
                use.column = &*plan.descriptorSources[image.source].tableColumn;
                use.depth |= image.depthCompare;
            }
            for (const auto& sampler : plan.info.samplers) {
                if (sampler.table == ShaderRecompiler::NoTable) continue;
                usesByTable[sampler.table].column = &*plan.descriptorSources[sampler.source].tableColumn;
            }
            for (std::size_t index = 0; index < usesByTable.size(); ++index) {
                const auto& use = usesByTable[index];
                if (use.column == nullptr) continue;
                const auto& table = snapshot.tables[index];
                if (!table.nested) {
                    observe(table, *use.column, tracker, snapshot.shader, use.depth, captured);
                    continue;
                }
                if (table.keys >= TableRepeatMinSlots) ++nestedParentsUncompared;
                std::unordered_set<std::uint32_t> children;
                for (const auto child : table.codes) {
                    if (child >= snapshot.nested.size() || snapshot.nested[child].keys < TableRepeatMinSlots || !children.insert(child).second) continue;
                    observe(snapshot.nested[child], *use.column, tracker, snapshot.shader, use.depth, captured);
                }
            }
        }
        report();
    }

private:
    void observe(const ImageTableColumnSnapshot& table, const TableColumn& column, std::uint64_t tracker, std::uint64_t shader, bool depth, CapturedUses& captured) {
        if (table.keys < TableRepeatMinSlots) return;
        TableRepeatShape shape{table.base, table.size, column.keyDomains.empty() ? 0u : shader,
            table.records, table.keys, column};
        shape.column.heapSource = 0u;
        const auto source = TableRepeatSource(shape);
        const auto [first, end] = captured.equal_range(table.base);
        const auto duplicate = std::find_if(first, end, [&](const auto& entry) { return entry.second.shape == shape; });
        if (duplicate != end) {
            auto& counted = duplicate->second.counted;
            if (counted.repeated) countFallbacks(counted, column, table, source, depth, false);
            return;
        }
        auto& counted = captured.emplace(table.base, CapturedUse{shape, {}})->second.counted;
        const auto last = std::ranges::find_if(history, [&](const PreviousTableUse& entry) { return entry.shape == shape; });
        ++uses;
        slots += table.keys;
        if (!sourcesCapped) {
            if (sources.size() < TableRepeatMaxSources) sources.insert(table.base);
            else sourcesCapped = !sources.contains(table.base);
        }
        const auto forget = source.bytes != 0u ? GuestMemory::ForgetStamp(source.address, source.bytes) : GuestMemory::ForgetSerial();
        if (last != history.end()) {
            const bool remapped = last->forget != forget;
            if (remapped) ++mappingChanged;
            traceDirtySource(source, last->tracker, remapped || column.indirect);
            last->forget = forget;
            last->tracker = tracker;
            ++repeats;
            comparedSlots += table.keys;
            std::size_t changed = 0;
            if (!std::ranges::equal(last->codes, table.codes.Span()) || !std::ranges::equal(last->words, table.words.Span()) ||
                !std::ranges::equal(last->pointers, table.pointers.Span())) {
                std::unordered_set<std::uint64_t> pages;
                for (std::uint32_t slot = 0; slot < table.keys; ++slot) {
                    if (last->SameSlot(table, slot)) continue;
                    ++changed;
                    TableRepeatCandidatePages(shape, slot, pages);
                }
                dirtyPageCandidates += pages.size();
            }
            counted.repeated = true;
            countFallbacks(counted, column, table, source, depth, remapped);
            changedSlots += changed;
            if (changed <= table.keys / 100u) ++atMostOnePercent;
            if (changed == 0) {
                ++zero;
                history.splice(history.begin(), history, last);
                return;
            }
            bytes -= last->Bytes();
            history.erase(last);
        }
        PreviousTableUse saved{std::move(shape), table.codes.Copy(), table.words.Copy(), table.pointers.Copy(), forget, tracker};
        const auto used = saved.Bytes();
        if (used > TableRepeatBudget) {
            ++evictions;
            return;
        }
        while (history.size() >= TableRepeatMaxEntries || bytes > TableRepeatBudget - used) {
            bytes -= history.back().Bytes();
            history.pop_back();
            ++evictions;
        }
        history.push_front(std::move(saved));
        bytes += used;
    }

    bool needsDescriptorFallback(const TableColumn& column, const ImageTableColumnSnapshot& table, TableRepeatRange source) {
        const auto outsideDomain = TableAbi::PoisonCode(static_cast<std::uint32_t>(TableAbi::PoisonReason::OutsideDomain));
        if (column.indirect || table.outside || table.fault != 0u || !TableRepeatRangeAccessible(source) ||
            std::ranges::any_of(table.codes, [&](auto code) { return (code & TableAbi::PoisonFlag) && code != outsideDomain; }))
            return true;
        const auto fullMask = (1u << column.dwordCount) - 1u;
        if (std::ranges::any_of(table.words, [&](const auto& words) { return words.availableDwordMask != fullMask; }))
            return true;
        if (column.sampler) return false;
        const bool gcn = ShaderRecompiler::GcnGuestShaders();
        if (gcn && table.resourceViews.empty()) return true;
        const auto unsupportedWords = [&](std::span<const DescriptorValue> values) {
            for (const auto& words : values) {
                if (words.availableDwordMask != fullMask) return true;
                const auto key = std::pair{gcn, words.dwords};
                auto found = images.find(key);
                if (found == images.end()) {
                    ++decodeMisses;
                    if (images.size() == TableRepeatMaxSources) images.clear();
                    found = images.emplace(key, DecodeTableRepeatImage(words.dwords)).first;
                } else {
                    ++decodeHits;
                }
                const auto& image = found->second;
                if (image.fallback || (image.range.bytes != 0u && !TableRepeatRangeAccessible(image.range))) return true;
            }
            return false;
        };
        bool unsupported = false;
        if (table.resourceViews.empty()) {
            unsupported = unsupportedWords(table.words.Span());
        } else {
            for (const auto& view : table.resourceViews) {
                if (unsupportedWords(view.words.Span())) {
                    unsupported = true;
                    break;
                }
            }
        }
        return unsupported;
    }

    void countFallbacks(TableRepeatFallbacks& counted, const TableColumn& column, const ImageTableColumnSnapshot& table,
                        TableRepeatRange source, bool depth, bool remapped) {
        if (counted.full && counted.descriptor) return;
        const bool descriptor = depth || needsDescriptorFallback(column, table, source);
        const bool full = remapped || descriptor;
        descriptorFallback += descriptor && !counted.descriptor;
        fallback += full && !counted.full;
        counted.descriptor |= descriptor;
        counted.full |= full;
    }

    void traceDirtySource(TableRepeatRange source, std::uint64_t since, bool untracked) {
        constexpr std::size_t blockBytes = 65536;
        constexpr std::size_t maxBlocks = 4096;
        if (since == 0u || source.bytes == 0u || untracked) {
            ++dirtySourceUntracked;
            return;
        }
        const auto blocks = (source.address + source.bytes - 1u) / blockBytes - source.address / blockBytes + 1u;
        if (blocks > maxBlocks || !TableRepeatRangeAccessible(source)) {
            ++dirtySourceUntracked;
            return;
        }
        dirtyGenerations.assign(blocks, since);
        dirtyBlocks.resize(blocks);
        if (!GuestMemory::ChangedBlocks(source.address, source.bytes, dirtyGenerations, dirtyBlocks)) {
            ++dirtySourceUntracked;
            return;
        }
        observedDirtySourceBlocks += std::ranges::count(dirtyBlocks, GuestMemory::BlockWritten);
    }

    void report() {
        if (!started || !interval) return;
        const auto elapsed = TraceInterval::Clock::now() - *started;
        if (!interval->Due(elapsed)) return;
        interval->Restart(elapsed);
        ProfilePrint_nid_no_patch("[table-repeats] uses=%llu sources=%zu repeats=%llu zero=%llu le_1pct=%llu slots=%llu compared_slots=%llu changed_slots=%llu fallback=%llu dirty_page_candidates=%llu evictions=%llu sources_capped=%u mapping_changed=%llu descriptor_fallback=%llu observed_dirty_source_blocks=%llu dirty_source_untracked=%llu nested_parents_uncompared=%llu decode_hits=%llu decode_misses=%llu\n",
            uses, sources.size(), repeats, zero, atMostOnePercent, slots, comparedSlots, changedSlots, fallback, dirtyPageCandidates, evictions, static_cast<unsigned>(sourcesCapped),
            mappingChanged, descriptorFallback, observedDirtySourceBlocks, dirtySourceUntracked, nestedParentsUncompared, decodeHits, decodeMisses);
    }

    std::mutex mutex;
    std::optional<TraceInterval> interval = TraceInterval::Parse(std::getenv("APS5_TRACE_SUMMARY_EVERY"));
    std::optional<TraceInterval::Clock::time_point> started;
    std::list<PreviousTableUse> history;
    std::unordered_set<std::uint64_t> sources;
    std::map<std::pair<bool, std::array<std::uint32_t, 8>>, TableRepeatImage> images;
    std::vector<std::uint64_t> dirtyGenerations;
    std::vector<std::uint8_t> dirtyBlocks;
    bool sourcesCapped = false;
    std::size_t bytes = 0;
    unsigned long long uses = 0;
    unsigned long long repeats = 0;
    unsigned long long zero = 0;
    unsigned long long atMostOnePercent = 0;
    unsigned long long slots = 0;
    unsigned long long comparedSlots = 0;
    unsigned long long changedSlots = 0;
    unsigned long long fallback = 0;
    unsigned long long dirtyPageCandidates = 0;
    unsigned long long evictions = 0;
    unsigned long long mappingChanged = 0;
    unsigned long long descriptorFallback = 0;
    unsigned long long observedDirtySourceBlocks = 0;
    unsigned long long dirtySourceUntracked = 0;
    unsigned long long nestedParentsUncompared = 0;
    unsigned long long decodeHits = 0;
    unsigned long long decodeMisses = 0;
};

struct CaptureProfile {
    std::atomic<std::uint64_t> captures{0};
    std::atomic<std::uint64_t> reads{0};
    std::atomic<std::uint64_t> pages{0};
    // The whole CaptureResources call: the plan lookup and the materialization are one call.
    std::atomic<std::uint64_t> captureNanoseconds{0};
    // Pages read word by word because recorded GPU work writes them, and the word reads of those
    // pages that waited (a read taking longer than WordWaitNanoseconds went through a hook sync),
    // were read raw on the driver's evidence, or were read both ways (verify) and differed.
    std::atomic<std::uint64_t> pagesWordwise{0};
    std::atomic<std::uint64_t> wordWaits{0};
    std::atomic<std::uint64_t> branchReadsRefused{0};
    std::atomic<std::uint64_t> branchCapturesRedone{0};
    std::atomic<std::uint64_t> wordWaitNanoseconds{0};
    std::atomic<std::uint64_t> wordsRaw{0};
    std::atomic<std::uint64_t> wordsVerified{0};
    std::atomic<std::uint64_t> wordMismatches{0};
    // Words served from the driver's known values (never profile-gated: the [copy] line reads them).
    std::atomic<std::uint64_t> tablesKept{0};
    std::atomic<std::uint64_t> wordsKnown{0};
    std::atomic<std::uint64_t> wordsKnownVerified{0};
    std::atomic<std::uint64_t> wordsKnownMismatches{0};
    // Hook reads not reported to the observer because no GPU wait happened across them.
    std::atomic<std::uint64_t> observationsSkipped{0};
    // Sub-phases of a capture: the source lookup (the stage inputs, the recompiler's key over the
    // code and the plan, timed by CaptureResources itself: ResourceCapture::sourceNanoseconds),
    // whole-page fetches, per-word fetches (their hook waits included) and the GPU waits the flush
    // hook made anywhere inside the capture (Recorder::ThreadWaitedMs). The walk itself is what
    // remains of the capture time after the lookup, the fetches and the specialization
    // (ResourceMaterializer).
    std::atomic<std::uint64_t> resolveNanoseconds{0};
    std::atomic<std::uint64_t> pageReadNanoseconds{0};
    std::atomic<std::uint64_t> wordReadNanoseconds{0};
    std::atomic<std::uint64_t> hookWaitNanoseconds{0};
    // The driver's per-shader source handle memo: captures served from it, and resolves it made.
    std::atomic<std::uint64_t> handleHits{0};
    std::atomic<std::uint64_t> handleMisses{0};
    std::atomic<std::uint64_t> suppliedShared{0};
    std::atomic<std::uint64_t> suppliedCopied{0};
    std::atomic<std::uint64_t> suppliedSpilled{0};
    std::atomic<std::uint64_t> vouchCalls{0};
    std::atomic<std::uint64_t> vouchedBlocks{0};
    std::atomic<std::uint64_t> refusedBlocks{0};
    std::atomic<std::uint64_t> vouchedWords{0};
};

constexpr std::uint64_t WordWaitNanoseconds = 50000;

std::uint64_t imageViewGeneration(void*) {
    return GuestAllocations::GuestAllocationsGeneration_nid_postfix();
}

std::uint64_t PageBacking(std::uint64_t base, std::uint64_t bytes) {
    std::uint64_t mix = 1469598103934665603ull;
    const auto fold = [&](std::uint64_t value) { mix = (mix ^ value) * 1099511628211ull; };
    for (auto cursor = base; cursor < base + bytes;) {
        const auto range = GuestAllocations::GuestAllocationsLookup_nid_postfix(static_cast<std::uintptr_t>(cursor), true);
        if (range == nullptr || range->address >= base + bytes) break;
        fold(range->address);
        fold(range->bytes);
        fold(range->allocationAddress);
        fold(range->backingSerial);
        fold((range->readable ? 1u : 0u) | (range->writable ? 2u : 0u) | (range->gpu ? 4u : 0u));
        cursor = range->address + range->bytes;
    }
    return mix;
}

}

bool ShaderMemory::NormalizeImageView(void*, std::uint32_t maxArrayLayers, std::array<std::uint32_t, 8>& descriptor, ShaderRecompiler::SrtImageViewIdentity& identity) {
    identity.generation = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
    if (((descriptor[3] >> 28u) & 0xfu) != 12u) return false;
    const auto resource = Graphics::DecodeTextureResource(descriptor);
    identity.address = resource.baseAddress;
    const auto range = GuestAllocations::GuestAllocationsLookup_nid_postfix(static_cast<std::uintptr_t>(resource.baseAddress), false);
    if (range != nullptr) {
        identity.hasRange = true;
        identity.readable = range->readable;
        identity.writable = range->writable;
        identity.gpu = range->gpu;
        identity.rangeAddress = range->address;
        identity.rangeBytes = range->bytes;
        identity.allocationAddress = range->allocationAddress;
        identity.allocationBytes = range->allocationBytes;
        identity.backingSerial = range->backingSerial;
    }
    if (maxArrayLayers == 0u || resource.dimension != Graphics::TextureDimension::k1DArray || range == nullptr) return false;
    const auto rawCount = resource.depthOrLastArray >= resource.baseArray ? resource.depthOrLastArray - resource.baseArray + 1u : 0u;
    const auto geometry = Graphics::DescribeSurface(resource);
    if (geometry.layerBytes == 0u || geometry.thick || geometry.layers != resource.depthOrLastArray + 1u) return false;
    if (const auto xorMode = Graphics::XorSwizzleMode(resource.tileMode); xorMode != 0u) {
        const auto* equation = Graphics::FindTextureSwizzleEquation(xorMode, Graphics::BytesPerElement(resource.format));
        if (equation == nullptr || std::any_of(equation->bits.begin(), equation->bits.end(), [](std::uint32_t bit) { return (bit & 0xff000000u) != 0u; })) return false;
    }
    if (!range->HostReadable() || !range->gpu || range->bytes == 0u || range->address > std::numeric_limits<std::uint64_t>::max() - range->bytes || range->allocationAddress > std::numeric_limits<std::uint64_t>::max() - range->allocationBytes) return false;
    const auto rangeEnd = range->address + range->bytes;
    const auto allocationEnd = range->allocationAddress + range->allocationBytes;
    if (resource.baseAddress < range->address || resource.baseAddress > rangeEnd || range->address < range->allocationAddress || rangeEnd > allocationEnd) return false;
    const auto offset = resource.baseAddress - range->address;
    if (offset % geometry.layerBytes != 0u) return false;
    const auto coveredBytes = rangeEnd - resource.baseAddress;
    if (coveredBytes % geometry.layerBytes != 0u) return false;
    const auto completeSlices = coveredBytes / geometry.layerBytes;
    if (completeSlices <= resource.baseArray) return false;
    if (rawCount <= maxArrayLayers) return false;
    const auto available = completeSlices - resource.baseArray;
    const auto effectiveCount = std::min<std::uint64_t>(rawCount, available);
    if (effectiveCount == 0u || effectiveCount == rawCount) return false;
    const auto lastArray = static_cast<std::uint64_t>(resource.baseArray) + effectiveCount - 1u;
    if (lastArray > 0x1fffu) return false;
    descriptor[4] = (descriptor[4] & ~0x1fffu) | static_cast<std::uint32_t>(lastArray);
    return true;
}

namespace {

bool WordwisePages() {
    static const bool wordwise = std::getenv("APS5_NO_WORDWISE_CAPTURE") == nullptr;
    return wordwise;
}

bool CaptureProfiled() {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    return profile;
}

template<typename TSnapshots>
std::uint64_t InitialEnd(const TSnapshots& initial) {
    const auto& last = *std::prev(initial.end());
    return last.first + last.second.size();
}

std::uint64_t NanosecondsSince(std::chrono::steady_clock::time_point started) {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count());
}

CaptureProfile& CaptureTotals() {
    static CaptureProfile profile;
    return profile;
}

bool BranchesSkipPendingWords() {
    static const bool skip = std::getenv("APS5_WAIT_PENDING_BRANCHES") == nullptr;
    return skip;
}

std::atomic<ShaderMemory::WaitedMsProvider> waitedMsProvider{nullptr};

double WaitedMs() {
    const auto provider = waitedMsProvider.load(std::memory_order_acquire);
    return provider != nullptr ? provider() : 0.0;
}

using GuestRuns = std::vector<std::pair<std::uint64_t, std::uint32_t>>;

std::uint64_t RunEnd(const std::pair<std::uint64_t, std::uint32_t>& run) {
    return run.first + static_cast<std::uint64_t>(run.second) * sizeof(std::uint32_t);
}

bool RunsTouch(const GuestRuns& runs, std::uint64_t begin, std::uint64_t end) {
    const auto after = std::upper_bound(runs.begin(), runs.end(), begin, [](std::uint64_t address, const std::pair<std::uint64_t, std::uint32_t>& run) { return address < run.first; });
    if (after != runs.begin() && RunEnd(*std::prev(after)) > begin) return true;
    return after != runs.end() && after->first < end;
}

bool RunsOverlap(const GuestRuns& left, const GuestRuns& right) {
    std::size_t a = 0;
    std::size_t b = 0;
    while (a < left.size() && b < right.size()) {
        if (left[a].first < RunEnd(right[b]) && right[b].first < RunEnd(left[a])) return true;
        if (RunEnd(left[a]) <= RunEnd(right[b])) ++a;
        else ++b;
    }
    return false;
}

template<typename TPage>
std::vector<std::unique_ptr<TPage>>& pagePool() {
    struct PagePoolStorage {};
    return HostThreadLocal<std::vector<std::unique_ptr<TPage>>, PagePoolStorage>();
}

constexpr std::size_t PagePoolLimit = 64;

bool sharedPagePools() {
    static const bool enabled = std::getenv("APS5_DRAW_PIPELINE") != nullptr;
    return enabled;
}

template<typename TPage>
struct SharedPagePool {
    std::mutex mutex;
    std::vector<std::unique_ptr<TPage>> pages;
};

template<typename TPage>
SharedPagePool<TPage>& sharedPagePool() {
    static auto* pool = new SharedPagePool<TPage>();
    return *pool;
}

}

void ShaderMemory::SetWaitedMsProvider(WaitedMsProvider provider) {
    waitedMsProvider.store(provider, std::memory_order_release);
}

ShaderMemory::ShaderMemory(std::span<const ShaderRecompiler::MemoryRegion> regions, PendingWriteQuery pendingWrite, PendingWriteObserver observe, HookWaitCounter hookWaits, PendingWriteQuery pendingSpan) : pendingWrite(pendingWrite), observe(observe), hookWaits(hookWaits), pendingSpan(pendingSpan != nullptr ? pendingSpan : pendingWrite), spanQuery(pendingSpan != nullptr), traceTableRepeats(TableRepeatsEnabled() && GuestMemory::CurrentPacket().queue == 0u) {
    const ShaderRecompiler::RequestMemoryView validated(regions);
    initial.reserve(regions.size());
    for (const auto& region : regions) initial.emplace_back(region.guestAddress, region.bytes);
    std::sort(initial.begin(), initial.end(), [](const auto& left, const auto& right) { return left.first < right.first; });
}

ShaderMemory::~ShaderMemory() {
    if (sharedPagePools() && !pages.empty()) {
        auto& shared = sharedPagePool<Page>();
        std::lock_guard lock(shared.mutex);
        for (const auto& [base, page] : pages) {
            if (shared.pages.size() < 1024) shared.pages.emplace_back(page);
            else delete page;
        }
        return;
    }
    auto& pool = pagePool<Page>();
    for (const auto& [base, page] : pages) {
        if (pool.size() < PagePoolLimit) pool.emplace_back(page);
        else delete page;
    }
}

std::size_t ShaderMemory::Bytes() const {
    return sizeof(ShaderMemory) + initial.capacity() * sizeof(initial[0]) + pages.capacity() * sizeof(pages[0]) + pages.size() * sizeof(Page) + supplied.capacity() * sizeof(Supplied) + spilled.capacity() * sizeof(spilled[0]);
}

void ShaderMemory::WordMask::SetRun(std::size_t first, std::size_t count) {
    while (count != 0) {
        const auto shift = first % 64u;
        const auto take = std::min<std::size_t>(count, 64u - shift);
        bits[first / 64u] |= (take == 64u ? ~std::uint64_t{0} : (std::uint64_t{1} << take) - 1u) << shift;
        first += take;
        count -= take;
    }
}

bool ShaderMemory::WordMask::None() const {
    return std::all_of(bits.begin(), bits.end(), [](std::uint64_t word) { return word == 0u; });
}

template<typename TRun>
void ShaderMemory::WordMask::ForEachRun(TRun&& run) const {
    constexpr std::size_t words = PageWords / 64u;
    std::size_t index = 0;
    while (index < PageWords) {
        auto word = index / 64u;
        auto set = bits[word] & (~std::uint64_t{0} << (index % 64u));
        while (set == 0u) {
            if (++word == words) return;
            set = bits[word];
        }
        const auto first = word * 64u + static_cast<std::size_t>(std::countr_zero(set));
        auto clear = ~bits[word] & (~std::uint64_t{0} << (first % 64u));
        while (clear == 0u && ++word < words) clear = ~bits[word];
        const auto end = word == words ? PageWords : word * 64u + static_cast<std::size_t>(std::countr_zero(clear));
        run(first, end);
        index = end;
    }
}

std::size_t ShaderMemory::pageAtOrAfter(std::uint64_t base) const {
    return static_cast<std::size_t>(std::partition_point(pages.begin(), pages.end(), [base](const std::pair<std::uint64_t, Page*>& entry) { return entry.first < base; }) - pages.begin());
}

ShaderMemory::Page& ShaderMemory::addPage(std::size_t position, std::uint64_t base) {
    auto& pool = pagePool<Page>();
    if (pool.empty() && sharedPagePools()) {
        auto& shared = sharedPagePool<Page>();
        std::lock_guard lock(shared.mutex);
        for (std::size_t i = 0; i < 32 && !shared.pages.empty(); ++i) {
            pool.push_back(std::move(shared.pages.back()));
            shared.pages.pop_back();
        }
    }
    std::unique_ptr<Page> owned;
    if (pool.empty()) {
        owned = std::make_unique<Page>();
    } else {
        owned = std::move(pool.back());
        pool.pop_back();
    }
    owned->valid.Reset();
    owned->raw.Reset();
    owned->read.Reset();
    owned->recent.Reset();
    owned->kept.Reset();
    owned->wordwise = false;
    owned->lazy = false;
    owned->backing = PageBacking(base, PageBytes);
    pages.insert(pages.begin() + static_cast<std::ptrdiff_t>(position), {base, owned.get()});
    lastBase = base;
    lastPage = owned.release();
    return *lastPage;
}

ShaderMemory::Page& ShaderMemory::page(std::uint64_t base) {
    if (base == lastBase) return *lastPage;
    const auto position = pageAtOrAfter(base);
    if (position != pages.size() && pages[position].first == base) {
        lastBase = base;
        lastPage = pages[position].second;
        return *lastPage;
    }
    auto& page = addPage(position, base);
    if (CaptureProfiled()) ++CaptureTotals().pages;
    preparePage(page, base);
    return page;
}

void ShaderMemory::preparePage(Page& page, std::uint64_t base) {
    // A page is either mapped whole or read word by word where the guest mapped less than a page,
    // or where recorded GPU work writes into it (a whole-page read would wait for that work).
    if (GuestMemory::Accessible(reinterpret_cast<const void*>(base), PageBytes)) {
        if (WordwisePages() && pendingSpan != nullptr && !Graphics::RuntimeSwitches::Set(Graphics::RuntimeSwitch::NoCaptureKnownLabels) && GuestMemory::RecordQueuedWrites(base, PageBytes)) queuedWritesRecorded = true;
        if (WordwisePages() && pendingSpan != nullptr && pendingSpan(base, PageBytes, {}) != PendingWrite::None) {
            page.wordwise = true;
            ++CaptureTotals().pagesWordwise;
            return;
        }
        const auto started = CaptureProfiled() ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        GuestMemory::GuardRead(base, PageBytes);
        GuestMemory::FlushGpuWrites(base, PageBytes);
        if (CaptureProfiled()) CaptureTotals().pageReadNanoseconds += NanosecondsSince(started);
        page.lazy = true;
    }
}

bool ShaderMemory::read(void* context, std::uint64_t address, std::uint32_t* value) {
    auto& self = *static_cast<ShaderMemory*>(context);
    if (address % sizeof(*value) != 0 || address > std::numeric_limits<std::uint64_t>::max() - sizeof(*value)) {
        throw std::runtime_error("AGC driver: invalid shader memory read address");
    }
    if (CaptureProfiled()) ++CaptureTotals().reads;
    if (!self.initial.empty() && address + sizeof(*value) > self.initial.begin()->first && address < InitialEnd(self.initial)) {
        const auto next = std::upper_bound(self.initial.begin(), self.initial.end(), address, [](std::uint64_t value, const auto& entry) { return value < entry.first; });
        if (next != self.initial.begin()) {
            const auto previous = std::prev(next);
            const auto offset = address - previous->first;
            if (offset < previous->second.size()) {
                if (previous->second.size() - offset < sizeof(*value)) throw std::runtime_error("AGC driver: shader memory read crosses a snapshot boundary");
                std::memcpy(value, previous->second.data() + offset, sizeof(*value));
                return true;
            }
        }
        if (next != self.initial.end() && next->first - address < sizeof(*value)) throw std::runtime_error("AGC driver: shader memory read overlaps a snapshot boundary");
    }
    if (!self.supplied.empty()) self.spillTouching(address, address + sizeof(*value));
    auto& page = self.page(address & ~static_cast<std::uint64_t>(PageBytes - 1));
    const auto index = static_cast<std::size_t>((address % PageBytes) / sizeof(*value));
    if (!page.valid.Test(index) && page.lazy) {
        const auto first = index / BlockWords * BlockWords;
        GuestMemory::CopyGuestBytes(&page.words[first], reinterpret_cast<const void*>((address & ~static_cast<std::uint64_t>(PageBytes - 1)) + first * sizeof(std::uint32_t)), BlockWords * sizeof(std::uint32_t));
        page.valid.SetBlock(index);
    }
    const auto spanNeedsSync = [](PendingWrite spanPolicy) {
        return spanPolicy == PendingWrite::Sync || spanPolicy == PendingWrite::VerifyRaw || spanPolicy == PendingWrite::VerifyKnownValue;
    };
    const auto spanInvalidatesCache = [&](PendingWrite spanPolicy) {
        return spanNeedsSync(spanPolicy) || spanPolicy == PendingWrite::KnownValue;
    };
    const auto checkSpanBytes = std::max<std::size_t>(self.descriptorSpanBytes, sizeof(*value));
    if (page.wordwise && page.valid.Test(index) && !page.kept.Test(index) &&
        (self.forceSync != 0u ? self.pendingSpan(address, checkSpanBytes, {}) != PendingWrite::None
                              : (spanInvalidatesCache(self.pendingSpan(address, checkSpanBytes, {})) ||
                                 (checkSpanBytes > sizeof(*value) && spanInvalidatesCache(self.pendingSpan(address, sizeof(*value), {})))))) {
        page.valid.Clear(index);
        page.raw.Clear(index);
    }
    if (!page.valid.Test(index)) {
        std::uint32_t word = 0;
        auto policy = PendingWrite::Sync;
        bool forcedRaw = false;
        if (page.wordwise) {
            if (self.descriptorSpanBytes > sizeof(word) &&
                (self.forceSync != 0u ? self.pendingSpan(address, self.descriptorSpanBytes, {}) != PendingWrite::None
                                      : spanNeedsSync(self.pendingSpan(address, self.descriptorSpanBytes, {})))) {
                std::vector<std::byte> span(self.descriptorSpanBytes);
                const auto spanPolicy = self.forceSync == 0u && self.pendingWrite != nullptr ? self.pendingWrite(address, span.size(), span) : PendingWrite::Sync;
                if ((spanPolicy == PendingWrite::KnownValue || spanPolicy == PendingWrite::VerifyKnownValue) && GuestMemory::Accessible(reinterpret_cast<const void*>(address), sizeof(word))) {
                    policy = spanPolicy;
                    std::memcpy(&word, span.data(), sizeof(word));
                } else {
                    policy = PendingWrite::Sync;
                    forcedRaw = self.forceSync != 0u && !spanNeedsSync(self.pendingSpan(address, self.descriptorSpanBytes, {}));
                }
            } else {
                policy = self.pendingWrite(address, sizeof(word), std::as_writable_bytes(std::span(&word, 1)));
                if (self.forceSync != 0u && policy != PendingWrite::None) {
                    forcedRaw = !spanNeedsSync(policy);
                    policy = PendingWrite::Sync;
                }
                if (policy != PendingWrite::None && policy != PendingWrite::Sync && !GuestMemory::Accessible(reinterpret_cast<const void*>(address), sizeof(word))) policy = PendingWrite::Sync;
            }
        }
        // A read is evidence only when the hook waited for unfinished GPU work across it.
        const auto hookWaits = [&] { return self.hookWaits != nullptr ? self.hookWaits() : 0; };
        const auto report = [&](std::uint64_t waitsBefore, bool unchanged) {
            if (self.hookWaits == nullptr || self.hookWaits() != waitsBefore) self.observe(address, unchanged);
            else ++CaptureTotals().observationsSkipped;
        };
        const auto fetchStarted = CaptureProfiled() ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        bool waited = false;
        if (policy == PendingWrite::KnownValue || policy == PendingWrite::VerifyKnownValue) {
            // The query stored the known dword in `word`.
            ++CaptureTotals().wordsKnown;
            self.servedKnown = true;
            if (policy == PendingWrite::VerifyKnownValue) {
                std::uint32_t verifiedWord = 0;
                const auto waitsBefore = hookWaits();
                GuestMemory::Read(address, std::as_writable_bytes(std::span(&verifiedWord, 1)), alignof(std::uint32_t));
                ++CaptureTotals().wordsKnownVerified;
                if (verifiedWord != word) ++CaptureTotals().wordsKnownMismatches;
                if (self.observe != nullptr) report(waitsBefore, verifiedWord == word);
                waited = page.wordwise && (self.hookWaits != nullptr ? self.hookWaits() != waitsBefore : true);
                word = verifiedWord;
            }
        } else if (policy == PendingWrite::Raw || policy == PendingWrite::VerifyRaw) {
            GuestMemory::GuardRead(address, sizeof(word));
            std::memcpy(&word, reinterpret_cast<const void*>(address), sizeof(word));
            ++CaptureTotals().wordsRaw;
            if (policy == PendingWrite::VerifyRaw) {
                std::uint32_t verifiedWord = 0;
                const auto waitsBefore = hookWaits();
                GuestMemory::Read(address, std::as_writable_bytes(std::span(&verifiedWord, 1)), alignof(std::uint32_t));
                ++CaptureTotals().wordsVerified;
                if (verifiedWord != word) ++CaptureTotals().wordMismatches;
                if (self.observe != nullptr) report(waitsBefore, verifiedWord == word);
                waited = page.wordwise && (self.hookWaits != nullptr ? self.hookWaits() != waitsBefore : true);
                word = verifiedWord;
            }
        } else if (page.wordwise && policy == PendingWrite::Sync && !forcedRaw && !self.waitBranches && BranchesSkipPendingWords() && ShaderRecompiler::SrtEvaluatingBranch()) {
            ++self.branchReadsRefused;
            if (CaptureProfiled()) ++CaptureTotals().branchReadsRefused;
            return false;
        } else {
            // On a word-wise page the bytes before the hook's wait are kept for the observer.
            const bool observed = page.wordwise && policy == PendingWrite::Sync && self.observe != nullptr && GuestMemory::Accessible(reinterpret_cast<const void*>(address), sizeof(word));
            std::uint32_t before = 0;
            if (observed) std::memcpy(&before, reinterpret_cast<const void*>(address), sizeof(before));
            const auto waitsBefore = page.wordwise ? hookWaits() : 0;
            const auto started = page.wordwise ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            if (page.wordwise && policy == PendingWrite::Sync && self.descriptorSpanBytes > sizeof(word)) {
                GuestMemory::FlushGpuWrites(address, self.descriptorSpanBytes);
            }
            GuestMemory::Read(address, std::as_writable_bytes(std::span(&word, 1)), alignof(std::uint32_t));
            if (page.wordwise) {
                const auto nanoseconds = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count());
                if (nanoseconds >= WordWaitNanoseconds) {
                    ++CaptureTotals().wordWaits;
                    CaptureTotals().wordWaitNanoseconds += nanoseconds;
                }
                waited = policy != PendingWrite::None && (self.hookWaits != nullptr ? self.hookWaits() != waitsBefore : true);
            }
            if (observed) report(waitsBefore, before == word);
        }
        if (waited || (page.wordwise && policy == PendingWrite::Sync && !forcedRaw)) {
            const bool invalidated = self.forceSync != 0u && !waited ? self.invalidateChangedRawPages() : self.invalidateRawPages();
            if (invalidated) ++self.rawInvalidations;
        }
        if (CaptureProfiled()) CaptureTotals().wordReadNanoseconds += NanosecondsSince(fetchStarted);
        page.words[index] = word;
        page.valid.Set(index);
        if (page.wordwise && (policy == PendingWrite::Raw || policy == PendingWrite::KnownValue || (forcedRaw && !waited))) page.raw.Set(index);
        else page.raw.Clear(index);
    }
    page.read.Set(index);
    page.recent.Set(index);
    *value = page.words[index];
    return true;
}

bool ShaderMemory::pagesCurrent() {
    bool current = true;
    for (auto& [pageBase, existing] : pages) {
        const auto backing = PageBacking(pageBase, PageBytes);
        if (backing == existing->backing) continue;
        existing->valid.Reset();
        existing->raw.Reset();
        existing->kept.Reset();
        existing->backing = backing;
        existing->wordwise = false;
        existing->lazy = false;
        preparePage(*existing, pageBase);
        current = false;
    }
    return current;
}

bool ShaderMemory::snapshotCurrent(void* context, std::span<const ShaderRecompiler::RegisteredImageView> views) {
    const bool pages = static_cast<ShaderMemory*>(context)->pagesCurrent();
    return pages && DriverDetail::CaptureRegisteredViewsCurrent(views);
}

bool ShaderMemory::KeepTable(std::uint64_t address) {
    constexpr std::size_t Words = KeepBytes / sizeof(std::uint32_t);
    if (address % sizeof(std::uint32_t) != 0 || address > std::numeric_limits<std::uint64_t>::max() - KeepBytes) return false;
    const auto end = address + KeepBytes;
    if (overlapsInitial(address, end)) return false;
    if (std::any_of(keptRanges.begin(), keptRanges.end(), [&](const auto& range) { return range.first < end && address < range.second; })) return false;
    if (std::any_of(supplied.begin(), supplied.end(), [&](const Supplied& entry) { return entry.begin < end && address < entry.end; })) return false;
    if (!GuestMemory::Accessible(reinterpret_cast<const void*>(address), KeepBytes)) return false;
    const auto quiet = [&] { return pendingSpan != nullptr && pendingSpan(address, KeepBytes, {}) == PendingWrite::None; };
    if (!quiet()) return false;
    std::array<std::uint32_t, Words> copy;
    GuestMemory::CopyGuestBytes(copy.data(), reinterpret_cast<const void*>(address), KeepBytes);
    if (!quiet()) return false;
    for (auto base = address & ~static_cast<std::uint64_t>(PageBytes - 1); base < end; base += PageBytes) static_cast<void>(page(base));
    if (std::exchange(queuedWritesRecorded, false)) GuestMemory::SubmitQueuedWrites();
    if (!place(address, copy.data(), Words, true, true)) return false;
    for (auto cursor = address; cursor < end;) {
        const auto base = cursor & ~static_cast<std::uint64_t>(PageBytes - 1);
        const auto index = static_cast<std::size_t>((cursor % PageBytes) / sizeof(std::uint32_t));
        const auto count = static_cast<std::size_t>(std::min<std::uint64_t>((end - cursor) / sizeof(std::uint32_t), PageWords - index));
        auto& marked = page(base);
        marked.kept.SetRun(index, count);
        for (std::size_t word = 0; word < count; ++word) {
            marked.read.Clear(index + word);
            marked.recent.Clear(index + word);
        }
        cursor += static_cast<std::uint64_t>(count) * sizeof(std::uint32_t);
    }
    GuestMemory::GuardRead(address, KeepBytes);
    keptRanges.emplace_back(address, end);
    CaptureTotals().tablesKept.fetch_add(1, std::memory_order_relaxed);
    return true;
}

std::uint64_t ShaderMemory::TablesKept() {
    return CaptureTotals().tablesKept.load(std::memory_order_relaxed);
}

bool ShaderMemory::invalidateRawPages() {
    bool invalidated = false;
    for (auto& [pageBase, existing] : pages) {
        if (!existing->wordwise || existing->raw.None()) continue;
        existing->valid.ClearMask(existing->raw);
        existing->raw.Reset();
        invalidated = true;
    }
    return invalidated;
}

bool ShaderMemory::invalidateChangedRawPages() {
    bool invalidated = false;
    for (auto& [pageBase, existing] : pages) {
        if (!existing->wordwise || existing->raw.None()) continue;
        bool changed = false;
        for (std::size_t index = 0; index < PageWords && !changed; ++index) {
            if (!existing->raw.Test(index)) continue;
            const auto address = pageBase + index * sizeof(std::uint32_t);
            std::uint32_t word = 0;
            GuestMemory::GuardRead(address, sizeof(word));
            std::memcpy(&word, reinterpret_cast<const void*>(address), sizeof(word));
            changed = word != existing->words[index];
        }
        if (!changed) continue;
        existing->valid.ClearMask(existing->raw);
        existing->raw.Reset();
        invalidated = true;
    }
    return invalidated;
}

bool ShaderMemory::overlapsInitial(std::uint64_t begin, std::uint64_t end) const {
    if (initial.empty()) return false;
    const auto after = std::lower_bound(initial.begin(), initial.end(), begin, [](const auto& entry, std::uint64_t value) { return entry.first < value; });
    if (after != initial.end() && after->first < end) return true;
    return after != initial.begin() && std::prev(after)->first + std::prev(after)->second.size() > begin;
}

bool ShaderMemory::readWords(void* context, std::uint64_t address, std::uint32_t* values, std::uint64_t count) {
    auto& self = *static_cast<ShaderMemory*>(context);
    if (!self.supplied.empty() && count != 0) self.spillTouching(address, count > (std::numeric_limits<std::uint64_t>::max() - address) / sizeof(std::uint32_t) ? std::numeric_limits<std::uint64_t>::max() : address + count * sizeof(std::uint32_t));
    const auto startAddress = address;
    auto* const startValues = values;
    const auto startCount = count;
    const auto savedSpanBytes = self.descriptorSpanBytes;
    const auto savedForceSync = self.forceSync;
    struct ScopeReset {
        ShaderMemory& self;
        std::size_t spanBytes;
        std::uint32_t forceSync;
        ~ScopeReset() {
            self.descriptorSpanBytes = spanBytes;
            self.forceSync = forceSync;
        }
    } scopeReset{self, savedSpanBytes, savedForceSync};
    const auto strideWords = savedSpanBytes / sizeof(std::uint32_t);
    for (std::uint32_t attempt = 0; attempt < 3u; ++attempt) {
        if (attempt == 2u) ++self.forceSync;
        address = startAddress;
        values = startValues;
        count = startCount;
        const auto invalidationsBefore = self.rawInvalidations;
        while (count != 0) {
            const auto base = address & ~static_cast<std::uint64_t>(PageBytes - 1);
            const auto index = static_cast<std::size_t>((address % PageBytes) / sizeof(std::uint32_t));
            const auto words = static_cast<std::size_t>(std::min<std::uint64_t>(count, PageWords - index));
            const auto bytes = static_cast<std::uint64_t>(words) * sizeof(std::uint32_t);
            Page* page = nullptr;
            if (address % sizeof(std::uint32_t) == 0 && address <= std::numeric_limits<std::uint64_t>::max() - bytes && !self.overlapsInitial(address, address + bytes)) page = &self.page(base);
            if (page != nullptr && page->lazy) {
                const auto end = (index + words + BlockWords - 1u) / BlockWords * BlockWords;
                auto first = index / BlockWords * BlockWords;
                while (first < end) {
                    if (page->valid.TestBlock(first)) {
                        first += BlockWords;
                        continue;
                    }
                    auto last = first + BlockWords;
                    while (last < end && !page->valid.TestBlock(last)) last += BlockWords;
                    GuestMemory::CopyGuestBytes(&page->words[first], reinterpret_cast<const void*>(base + first * sizeof(std::uint32_t)), (last - first) * sizeof(std::uint32_t));
                    page->valid.SetRun(first, last - first);
                    first = last;
                }
            }
            if (page != nullptr && (page->lazy || (!page->wordwise && page->valid.All()))) {
                std::memcpy(values, page->words.data() + index, bytes);
                page->read.SetRun(index, words);
                page->recent.SetRun(index, words);
                if (CaptureProfiled()) CaptureTotals().reads += words;
            } else {
                const auto offsetWords = static_cast<std::uint64_t>(values - startValues);
                for (std::size_t word = 0; word < words; ++word) {
                    if (strideWords > 1u) {
                        const auto inRecord = (offsetWords + word) % strideWords;
                        const auto remainingWords = std::min<std::uint64_t>(strideWords - inRecord, startCount - (offsetWords + word));
                        self.descriptorSpanBytes = static_cast<std::size_t>(remainingWords * sizeof(std::uint32_t));
                    }
                    const bool ok = read(context, address + word * sizeof(std::uint32_t), values + word);
                    self.descriptorSpanBytes = savedSpanBytes;
                    if (!ok) {
                        return false;
                    }
                    if (self.rawInvalidations != invalidationsBefore) break;
                }
                if (self.rawInvalidations != invalidationsBefore) break;
            }
            address += bytes;
            values += words;
            count -= words;
        }
        if (self.rawInvalidations == invalidationsBefore) {
            return true;
        }
    }
    return false;
}

std::uint64_t ShaderMemory::descriptorScope(void* context, std::size_t bytes) {
    auto& self = *static_cast<ShaderMemory*>(context);
    if (bytes == ShaderRecompiler::SrtDescriptorForceSync) {
        if (self.forceSync++ == 0u && self.invalidateRawPages()) ++self.rawInvalidations;
        self.descriptorSpanBytes = 0;
        return self.rawInvalidations;
    }
    if (bytes == ShaderRecompiler::SrtDescriptorEndForceSync) {
        if (self.forceSync != 0u) --self.forceSync;
        self.descriptorSpanBytes = 0;
        return self.rawInvalidations;
    }
    self.descriptorSpanBytes = bytes;
    return self.rawInvalidations;
}

bool ShaderMemory::accessible(void* context, std::uint64_t address, std::uint64_t bytes) {
    auto& self = *static_cast<ShaderMemory*>(context);
    if (bytes == 0 || address > std::numeric_limits<std::uint64_t>::max() - bytes) return false;
    const auto end = address + bytes;
    while (address < end) {
        if (!self.initial.empty() && address < InitialEnd(self.initial)) {
            const auto next = std::upper_bound(self.initial.begin(), self.initial.end(), address, [](std::uint64_t value, const auto& entry) { return value < entry.first; });
            if (next != self.initial.begin()) {
                const auto previous = std::prev(next);
                if (address - previous->first < previous->second.size()) {
                    address = previous->first + previous->second.size();
                    continue;
                }
            }
        }
        const auto base = address & ~static_cast<std::uint64_t>(PageBytes - 1);
        const auto pageEnd = std::min<std::uint64_t>(base + PageBytes, end);
        const auto& page = self.page(base);
        if (!page.wordwise && !page.lazy && !page.valid.All() && !GuestMemory::Accessible(reinterpret_cast<const void*>(address), static_cast<std::size_t>(pageEnd - address))) return false;
        address = pageEnd;
    }
    return true;
}

bool ShaderMemory::pending(void* context, std::uint64_t address, std::uint64_t bytes) {
    const auto& self = *static_cast<const ShaderMemory*>(context);
    if (self.pendingSpan == nullptr || bytes == 0) return false;
    const auto policy = self.pendingSpan(address, static_cast<std::size_t>(bytes), {});
    return policy == PendingWrite::Sync || policy == PendingWrite::VerifyRaw || policy == PendingWrite::VerifyKnownValue;
}

ShaderRecompiler::SrtWriteStamp ShaderMemory::stampWrites(void* context, std::uint64_t address, std::uint64_t bytes) {
    const auto& self = *static_cast<const ShaderMemory*>(context);
    if (bytes == 0 || address > std::numeric_limits<std::uint64_t>::max() - bytes || self.overlapsInitial(address, address + bytes)) return {};
    const auto fetched = self.pageAtOrAfter(address & ~static_cast<std::uint64_t>(PageBytes - 1));
    const bool anyFetched = fetched != self.pages.size() && self.pages[fetched].first < address + bytes;
    if (anyFetched && !self.spanQuery) return {};
    GuestMemory::FlushGpuWrites(address, static_cast<std::size_t>(bytes));
    const auto layout = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
    const auto generation = GuestMemory::CollectWrites(address, static_cast<std::size_t>(bytes));
    if (generation == 0) return {};
    if (self.pendingSpan != nullptr && self.pendingSpan(address, static_cast<std::size_t>(bytes), {}) != PendingWrite::None) return {};
    if (anyFetched) {
        std::array<std::uint32_t, PageWords> current{};
        for (auto index = fetched; index < self.pages.size() && self.pages[index].first < address + bytes; ++index) {
            const auto& page = *self.pages[index].second;
            if (page.wordwise || GuestMemory::CopyMapped(self.pages[index].first, std::as_writable_bytes(std::span(current))) != GuestMemory::Compare::Equal) return {};
            for (std::size_t word = 0; word < PageWords; ++word) {
                if (page.valid.Test(word) && page.words[word] != current[word]) return {};
            }
        }
    }
    return {generation, layout};
}

bool ShaderMemory::Vouched(PendingWriteQuery pending, std::uint64_t address, std::uint64_t bytes, const ShaderRecompiler::SrtWriteStamp& stamp, bool uncached) {
    CaptureTotals().vouchCalls.fetch_add(1, std::memory_order_relaxed);
    if (stamp.generation == 0 || bytes == 0 || address > std::numeric_limits<std::uint64_t>::max() - bytes || stamp.layout != GuestAllocations::GuestAllocationsGeneration_nid_postfix()) return false;
    if (pending != nullptr && pending(address, static_cast<std::size_t>(bytes), {}) != PendingWrite::None) return false;
    GuestMemory::FlushGpuWrites(address, static_cast<std::size_t>(bytes));
    if ((uncached ? GuestMemory::CollectWritesUncached(address, static_cast<std::size_t>(bytes)) : GuestMemory::CollectWrites(address, static_cast<std::size_t>(bytes))) == 0) return false;
    return GuestMemory::UnchangedSince(address, static_cast<std::size_t>(bytes), stamp.generation);
}

namespace {

class TablePushWatch {
public:
    static TablePushWatch& Get() {
        static TablePushWatch watch;
        return watch;
    }

    std::uint64_t Watch(std::uint64_t address, std::uint64_t bytes) {
        const std::lock_guard lock(mutex);
        drain();
        const auto end = address + bytes;
        const bool armed = subscription.Cover(pages, address, end) == PushCoverage::Trapped;
        static_cast<void>(subscription.HoldAndArm(pages, address, end));
        if (subscription.Cover(pages, address, end) != PushCoverage::Trapped) return 0;
        if (!armed) {
            const auto first = address & ~(PushSubscription::BlockBytes - 1u);
            const auto last = (end + PushSubscription::BlockBytes - 1u) & ~(PushSubscription::BlockBytes - 1u);
            static_cast<void>(GuestMemory::CollectWritesUncached(first, static_cast<std::size_t>(last - first)));
            drain();
        }
        return ++epoch;
    }

    bool Unchanged(std::uint64_t address, std::uint64_t bytes, std::uint64_t token) {
        const std::lock_guard lock(mutex);
        if (!subscription.Live()) return false;
        drain();
        if (token <= floor) return false;
        const auto end = address + bytes;
        for (auto block = address / PushSubscription::BlockBytes; block <= (end - 1u) / PushSubscription::BlockBytes; ++block) {
            const auto found = blocks.find(block);
            if (found == blocks.end() || found->second.epoch < token) continue;
            const auto blockBegin = block * PushSubscription::BlockBytes;
            for (std::uint32_t page = 0; page < PushSubscription::BlockBytes / PushSubscription::PageBytes; ++page) {
                if ((found->second.pages & (1u << page)) == 0u) continue;
                const auto pageBegin = blockBegin + page * PushSubscription::PageBytes;
                if (pageBegin < end && address < pageBegin + PushSubscription::PageBytes) return false;
            }
        }
        return true;
    }

private:
    static constexpr std::size_t MaxBlocks = std::size_t{1} << 20u;

    void drain() {
        const auto layout = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
        if (layout != seenLayout) {
            seenLayout = layout;
            floor = epoch;
            blocks.clear();
        }
        const auto dirty = [&](std::uint64_t block, std::uint16_t pages) {
            if (blocks.size() >= MaxBlocks) {
                floor = epoch;
                blocks.clear();
            }
            auto& marked = blocks[block];
            marked.epoch = ++epoch;
            marked.pages |= pages;
        };
        for (const auto& [block, pages] : subscription.TakeDirtyPages()) dirty(block, pages);
        for (const auto& write : subscription.TakeProducerWrites()) {
            for (auto block = write.begin / PushSubscription::BlockBytes; block <= (write.end - 1u) / PushSubscription::BlockBytes; ++block) {
                const auto blockBegin = block * PushSubscription::BlockBytes;
                std::uint16_t pages = 0;
                for (std::uint32_t page = 0; page < PushSubscription::BlockBytes / PushSubscription::PageBytes; ++page) {
                    const auto pageBegin = blockBegin + page * PushSubscription::PageBytes;
                    if (pageBegin < write.end && write.begin < pageBegin + PushSubscription::PageBytes) pages = static_cast<std::uint16_t>(pages | (1u << page));
                }
                dirty(block, pages);
            }
        }
    }

    std::mutex mutex;
    PushSubscription subscription;
    GuestPushPages pages;
    struct Marked {
        std::uint64_t epoch = 0;
        std::uint16_t pages = 0;
    };
    std::unordered_map<std::uint64_t, Marked> blocks;
    std::uint64_t epoch = 0;
    std::uint64_t floor = 0;
    std::uint64_t seenLayout = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
};

}

std::uint64_t ShaderMemory::pushWatch(void* context, std::uint64_t address, std::uint64_t bytes) {
    static_cast<void>(context);
    static const bool lateBinding = std::getenv("APS5_NO_HEAP_LATE_BINDING") == nullptr;
    if (!lateBinding || bytes == 0u || address > std::numeric_limits<std::uint64_t>::max() - bytes) return 0;
    return TablePushWatch::Get().Watch(address, bytes);
}

bool ShaderMemory::pushUnchanged(void* context, std::uint64_t address, std::uint64_t bytes, std::uint64_t token) {
    if (token == 0u || bytes == 0u || address > std::numeric_limits<std::uint64_t>::max() - bytes) return false;
    const auto* self = static_cast<const ShaderMemory*>(context);
    if (self->pendingSpan != nullptr && self->pendingSpan(address, static_cast<std::size_t>(bytes), {}) != PendingWrite::None) return false;
    return TablePushWatch::Get().Unchanged(address, bytes, token);
}

bool ShaderMemory::unchangedSince(void* context, std::uint64_t address, std::uint64_t bytes, const ShaderRecompiler::SrtWriteStamp& stamp) {
    return Vouched(static_cast<const ShaderMemory*>(context)->pendingSpan, address, bytes, stamp);
}

bool ShaderMemory::place(std::uint64_t address, const std::uint32_t* values, std::uint64_t count, bool overwrite, bool recent) {
    while (count != 0) {
        const auto base = address & ~static_cast<std::uint64_t>(PageBytes - 1);
        const auto index = static_cast<std::size_t>((address % PageBytes) / sizeof(std::uint32_t));
        const auto words = static_cast<std::size_t>(std::min<std::uint64_t>(count, PageWords - index));
        const auto position = pageAtOrAfter(base);
        Page* found = position != pages.size() && pages[position].first == base ? pages[position].second : nullptr;
        if (found == nullptr) {
            if (!overwrite && !GuestMemory::Accessible(reinterpret_cast<const void*>(base), PageBytes)) return false;
            found = &addPage(position, base);
        }
        auto& page = *found;
        if (page.wordwise && !overwrite) return false;
        const auto head = index / BlockWords * BlockWords;
        const auto tail = (index + words + BlockWords - 1) / BlockWords * BlockWords;
        const bool headOpen = page.lazy && !page.valid.Test(head);
        const bool tailOpen = page.lazy && !page.valid.Test(tail - 1);
        if (overwrite || page.valid.None()) {
            std::memcpy(page.words.data() + index, values, words * sizeof(std::uint32_t));
        } else {
            for (std::size_t word = 0; word < words; ++word) {
                if (!page.valid.Test(index + word)) page.words[index + word] = values[word];
            }
        }
        if (headOpen && head < index) GuestMemory::CopyGuestBytes(&page.words[head], reinterpret_cast<const void*>(base + head * sizeof(std::uint32_t)), (index - head) * sizeof(std::uint32_t));
        if (tailOpen && index + words < tail) GuestMemory::CopyGuestBytes(&page.words[index + words], reinterpret_cast<const void*>(base + (index + words) * sizeof(std::uint32_t)), (tail - index - words) * sizeof(std::uint32_t));
        page.valid.SetRun(page.lazy ? head : index, page.lazy ? tail - head : words);
        page.read.SetRun(index, words);
        if (recent) page.recent.SetRun(index, words);
        address += static_cast<std::uint64_t>(words) * sizeof(std::uint32_t);
        values += words;
        count -= words;
    }
    return true;
}

void ShaderMemory::spill(std::size_t index) {
    auto entry = std::move(supplied[index]);
    supplied.erase(supplied.begin() + static_cast<std::ptrdiff_t>(index));
    std::size_t at = 0;
    for (const auto& [address, count] : entry.words->runs) {
        static_cast<void>(place(address, entry.words->words.data() + at, count, true, entry.recent));
        at += count;
    }
    CaptureTotals().suppliedSpilled += entry.words->words.size();
    spilled.push_back(std::move(entry.words));
}

void ShaderMemory::spillTouching(std::uint64_t begin, std::uint64_t end) {
    for (std::size_t index = supplied.size(); index-- > 0;) {
        const auto& entry = supplied[index];
        if (entry.begin < end && begin < entry.end && RunsTouch(entry.words->runs, begin, end)) spill(index);
    }
}

bool ShaderMemory::supplyWords(void* context, const std::shared_ptr<const ShaderRecompiler::SrtGuestWords>& words) {
    auto& self = *static_cast<ShaderMemory*>(context);
    if (words == nullptr || words->runs.empty()) return false;
    std::uint64_t total = 0;
    std::uint64_t end = 0;
    if (words->ordered && words->low == words->runs.front().first && words->low < words->high) {
        total = words->words.size();
        end = words->high;
    } else {
        for (const auto& [address, count] : words->runs) {
            const auto bytes = static_cast<std::uint64_t>(count) * sizeof(std::uint32_t);
            if (count == 0 || address % sizeof(std::uint32_t) != 0 || address < end || address > std::numeric_limits<std::uint64_t>::max() - bytes) return false;
            end = address + bytes;
            total += count;
        }
    }
    const auto begin = words->runs.front().first;
    if (total != words->words.size() || self.overlapsInitial(begin, end)) return false;
    auto& totals = CaptureTotals();
    for (auto& entry : self.supplied) {
        if (entry.words != words) continue;
        entry.recent = true;
        totals.suppliedShared += total;
        return true;
    }
    const auto fetched = self.pageAtOrAfter(begin & ~static_cast<std::uint64_t>(PageBytes - 1));
    const bool paged = fetched != self.pages.size() && self.pages[fetched].first < end;
    const bool overlapping = std::any_of(self.supplied.begin(), self.supplied.end(), [&](const Supplied& entry) { return entry.begin < end && begin < entry.end && RunsOverlap(entry.words->runs, words->runs); });
    if (paged || overlapping) {
        for (std::size_t index = self.supplied.size(); index-- > 0;) {
            const auto& entry = self.supplied[index];
            if (entry.begin < end && begin < entry.end && RunsOverlap(entry.words->runs, words->runs)) self.spill(index);
        }
        std::size_t at = 0;
        for (const auto& [address, count] : words->runs) {
            if (!self.place(address, words->words.data() + at, count, false, true)) return false;
            at += count;
        }
        totals.suppliedCopied += total;
        return true;
    }
    const auto spanBegin = begin & ~static_cast<std::uint64_t>(PageBytes - 1);
    const auto spanEnd = (end + PageBytes - 1) & ~static_cast<std::uint64_t>(PageBytes - 1);
    if (!GuestMemory::Accessible(reinterpret_cast<const void*>(spanBegin), static_cast<std::size_t>(spanEnd - spanBegin))) {
        std::uint64_t first = std::numeric_limits<std::uint64_t>::max();
        std::uint64_t past = 0;
        for (const auto& [address, count] : words->runs) {
            const auto from = address & ~static_cast<std::uint64_t>(PageBytes - 1);
            const auto to = (address + static_cast<std::uint64_t>(count) * sizeof(std::uint32_t) + PageBytes - 1) & ~static_cast<std::uint64_t>(PageBytes - 1);
            if (from > past || first == std::numeric_limits<std::uint64_t>::max()) {
                if (first != std::numeric_limits<std::uint64_t>::max() && !GuestMemory::Accessible(reinterpret_cast<const void*>(first), static_cast<std::size_t>(past - first))) return false;
                first = from;
            }
            past = std::max(past, to);
        }
        if (!GuestMemory::Accessible(reinterpret_cast<const void*>(first), static_cast<std::size_t>(past - first))) return false;
    }
    self.supplied.push_back({words, begin, end, true});
    totals.suppliedShared += total;
    return true;
}

ShaderMemory::KnownValueCounts ShaderMemory::KnownValues() {
    auto& totals = CaptureTotals();
    return {totals.wordsKnown.load(std::memory_order_relaxed), totals.wordsKnownVerified.load(std::memory_order_relaxed), totals.wordsKnownMismatches.load(std::memory_order_relaxed)};
}

void ShaderMemory::CountHandleMemo(bool hit) {
    if (!CaptureProfiled()) return;
    (hit ? CaptureTotals().handleHits : CaptureTotals().handleMisses).fetch_add(1, std::memory_order_relaxed);
}

ShaderMemory::VouchCounts ShaderMemory::Vouches() {
    auto& totals = CaptureTotals();
    return {totals.vouchCalls.load(std::memory_order_relaxed), totals.vouchedBlocks.load(std::memory_order_relaxed), totals.refusedBlocks.load(std::memory_order_relaxed), totals.vouchedWords.load(std::memory_order_relaxed)};
}

ShaderMemory::SupplyCounts ShaderMemory::Supplies() {
    auto& totals = CaptureTotals();
    return {totals.suppliedShared.load(std::memory_order_relaxed), totals.suppliedCopied.load(std::memory_order_relaxed), totals.suppliedSpilled.load(std::memory_order_relaxed)};
}

std::vector<std::shared_ptr<const ShaderRecompiler::SrtGuestWords>> ShaderMemory::SuppliedBlocks() const {
    std::vector<std::shared_ptr<const ShaderRecompiler::SrtGuestWords>> blocks;
    blocks.reserve(supplied.size() + spilled.size());
    for (const auto& entry : supplied) blocks.push_back(entry.words);
    blocks.insert(blocks.end(), spilled.begin(), spilled.end());
    return blocks;
}

std::shared_ptr<const ShaderRecompiler::ResourceCapture> ShaderMemory::Capture(const ShaderRecompiler::RecompileRequest& request, const ShaderRecompiler::SourceHandle* handle) {
    return captureWaitingOnFailure(request, handle, nullptr);
}

std::shared_ptr<const ShaderRecompiler::ResourceCapture> ShaderMemory::Capture(const ShaderRecompiler::PreparedShaderInvocation& invocation) {
    return captureWaitingOnFailure(invocation.Request(), nullptr, &invocation);
}

std::shared_ptr<const ShaderRecompiler::ResourceCapture> ShaderMemory::captureWaitingOnFailure(const ShaderRecompiler::RecompileRequest& request, const ShaderRecompiler::SourceHandle* handle, const ShaderRecompiler::PreparedShaderInvocation* invocation) {
    branchReadsRefused = 0;
    try {
        return capture(request, handle, invocation);
    } catch (const std::exception&) {
        if (branchReadsRefused == 0u) throw;
    }
    if (CaptureProfiled()) ++CaptureTotals().branchCapturesRedone;
    struct WaitBranches {
        bool& wait;
        explicit WaitBranches(bool& flag) : wait(flag) { wait = true; }
        ~WaitBranches() { wait = false; }
        WaitBranches(const WaitBranches&) = delete;
        WaitBranches& operator=(const WaitBranches&) = delete;
    } waiting(waitBranches);
    return capture(request, handle, invocation);
}

std::shared_ptr<const ShaderRecompiler::ResourceCapture> ShaderMemory::capture(const ShaderRecompiler::RecompileRequest& request, const ShaderRecompiler::SourceHandle* handle, const ShaderRecompiler::PreparedShaderInvocation* invocation) {
    // The capture's word and page reads (through `read`) are attributed to it ([hooksync], [guestmem]).
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::Capture);
    const bool profile = CaptureProfiled();
    auto& totals = CaptureTotals();
    // The hook's GPU waits made anywhere inside the capture.
    const auto waitedBefore = profile ? WaitedMs() : 0.0;
    const auto started = std::chrono::steady_clock::now();
    ShaderRecompiler::SrtRuntime runtime;
    runtime.userData = request.context.userData;
    runtime.shaderBase = request.shader.codeAddress;
    runtime.userContext = this;
    runtime.readMemory = &read;
    runtime.readSpecializationMemory = &read;
    runtime.accessible = &accessible;
    runtime.pendingWrite = &pending;
    runtime.readWords = &readWords;
    runtime.stampWrites = &stampWrites;
    runtime.unchangedSince = &unchangedSince;
    runtime.supplyWords = &supplyWords;
    runtime.pushWatch = &pushWatch;
    runtime.pushUnchanged = &pushUnchanged;
    runtime.descriptorScope = &descriptorScope;
    runtime.normalizeImageView = &NormalizeImageView;
    runtime.imageViewGeneration = &imageViewGeneration;
    runtime.snapshotCurrent = &snapshotCurrent;
    std::shared_ptr<const ShaderRecompiler::ResourceCapture> capture;
    try {
        capture = invocation != nullptr ? invocation->Capture(runtime) : handle != nullptr ? ShaderRecompiler::CaptureResources(request, runtime, *handle) : ShaderRecompiler::CaptureResources(request, runtime);
    } catch (...) {
        if (std::exchange(queuedWritesRecorded, false)) GuestMemory::SubmitQueuedWrites();
        throw;
    }
    if (std::exchange(queuedWritesRecorded, false)) GuestMemory::SubmitQueuedWrites();
    if (profile) {
        totals.captureNanoseconds += NanosecondsSince(started);
        totals.resolveNanoseconds += capture->sourceNanoseconds;
        totals.hookWaitNanoseconds += static_cast<std::uint64_t>((WaitedMs() - waitedBefore) * 1e6);
        std::uint64_t initialBytes = 0;
        for (const auto& [address, bytes] : initial) initialBytes += bytes.size();
        ++totals.captures;
        static std::atomic<std::chrono::steady_clock::rep> nextReport{0};
        const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        auto due = nextReport.load(std::memory_order_relaxed);
        if (now >= due && nextReport.compare_exchange_strong(due, now + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::seconds(10)).count(), std::memory_order_relaxed)) {
            const auto captures = static_cast<double>(totals.captures.load());
            const auto captureNs = totals.captureNanoseconds.load();
            const auto resolveNs = totals.resolveNanoseconds.load();
            const auto pageNs = totals.pageReadNanoseconds.load();
            const auto wordNs = totals.wordReadNanoseconds.load();
            const auto specializationNs = ShaderRecompiler::ResourceMaterializer::SpecializationNanoseconds();
            const auto hookNs = totals.hookWaitNanoseconds.load();
            const auto materializeNs = ShaderRecompiler::ResourceMaterializer::MaterializeNanoseconds();
            const auto evaluateNs = ShaderRecompiler::ResourceMaterializer::EvaluateNanoseconds();
            const auto walkNs = captureNs > resolveNs + pageNs + wordNs + specializationNs ? captureNs - resolveNs - pageNs - wordNs - specializationNs : 0;
            AgcDriver::ProfilePrint_nid_no_patch( "[capture] %llu captures: %llu word reads, %llu pages fetched (%llu read word by word over pending GPU writes: %llu words waited %.2f s, %llu read raw on evidence, %llu verified with %llu mismatches, %llu served from known values (%llu verified, %llu mismatches), %llu hook reads not observed: no GPU wait, %llu branch condition reads over pending GPU writes left the branch unpruned instead of waiting, %llu captures redone waiting after one failed), capture (plan lookup + materialize) %.1f s, %llu KiB registered code this capture; sub-phases (s, us per capture): source resolve %.2f/%.1f, walk %.2f/%.1f, specialization (every materialize) %.2f/%.1f, page reads %.2f/%.1f, word reads %.2f/%.1f, hook GPU waits inside %.2f/%.1f, materialize %.2f/%.1f (SRT evaluate %.2f/%.1f); source handle memo %llu hits, %llu resolves\n", static_cast<unsigned long long>(totals.captures.load()), static_cast<unsigned long long>(totals.reads.load()), static_cast<unsigned long long>(totals.pages.load()), static_cast<unsigned long long>(totals.pagesWordwise.load()), static_cast<unsigned long long>(totals.wordWaits.load()), totals.wordWaitNanoseconds.load() / 1e9, static_cast<unsigned long long>(totals.wordsRaw.load()), static_cast<unsigned long long>(totals.wordsVerified.load()), static_cast<unsigned long long>(totals.wordMismatches.load()), static_cast<unsigned long long>(totals.wordsKnown.load()), static_cast<unsigned long long>(totals.wordsKnownVerified.load()), static_cast<unsigned long long>(totals.wordsKnownMismatches.load()), static_cast<unsigned long long>(totals.observationsSkipped.load()), static_cast<unsigned long long>(totals.branchReadsRefused.load()), static_cast<unsigned long long>(totals.branchCapturesRedone.load()), captureNs / 1e9, static_cast<unsigned long long>(initialBytes / 1024), resolveNs / 1e9, resolveNs / captures / 1e3, walkNs / 1e9, walkNs / captures / 1e3, specializationNs / 1e9, specializationNs / captures / 1e3, pageNs / 1e9, pageNs / captures / 1e3, wordNs / 1e9, wordNs / captures / 1e3, hookNs / 1e9, hookNs / captures / 1e3, materializeNs / 1e9, materializeNs / captures / 1e3, evaluateNs / 1e9, evaluateNs / captures / 1e3, static_cast<unsigned long long>(totals.handleHits.load()), static_cast<unsigned long long>(totals.handleMisses.load()));
        }
    }
    if (traceTableRepeats) {
        static TableRepeatCounter repeats;
        repeats.Capture(*capture);
    }
    return capture;
}

std::vector<ShaderRecompiler::MemoryRegion> ShaderMemory::collect(bool recentOnly) const {
    struct Cursor {
        const ShaderRecompiler::SrtGuestWords* words;
        std::size_t run;
        std::size_t at;
    };
    std::vector<Cursor> cursors;
    std::size_t runs = 0;
    for (const auto& entry : supplied) {
        if ((recentOnly && !entry.recent) || entry.words->runs.empty()) continue;
        cursors.push_back({entry.words.get(), 0u, 0u});
        runs += entry.words->runs.size() + entry.words->words.size() / PageWords;
    }
    std::vector<ShaderRecompiler::MemoryRegion> result;
    result.reserve((recentOnly ? 0u : initial.size()) + pages.size() + runs);
    auto next = recentOnly ? initial.end() : initial.begin();
    const bool heap = cursors.size() > 1u;
    const auto later = [](const Cursor& left, const Cursor& right) {
        return left.words->runs[left.run].first > right.words->runs[right.run].first;
    };
    if (heap) std::make_heap(cursors.begin(), cursors.end(), later);
    const auto emitBefore = [&](std::uint64_t address) {
        while (true) {
            Cursor* lowest = heap && !cursors.empty() ? &cursors.front() : nullptr;
            if (!heap) {
                for (auto& cursor : cursors) {
                    if (cursor.run < cursor.words->runs.size() && (lowest == nullptr || cursor.words->runs[cursor.run].first < lowest->words->runs[lowest->run].first)) lowest = &cursor;
                }
            }
            const auto run = lowest != nullptr ? lowest->words->runs[lowest->run].first : std::numeric_limits<std::uint64_t>::max();
            if (next != initial.end() && next->first < address && next->first < run) {
                result.push_back({next->first, next->second});
                ++next;
            } else if (lowest != nullptr && run < address) {
                if (heap) {
                    std::pop_heap(cursors.begin(), cursors.end(), later);
                    lowest = &cursors.back();
                }
                const auto count = lowest->words->runs[lowest->run].second;
                const auto words = std::span(lowest->words->words).subspan(lowest->at, count);
                for (std::size_t done = 0; done < count;) {
                    const auto at = run + done * sizeof(std::uint32_t);
                    const auto piece = std::min<std::size_t>(count - done, (PageBytes - static_cast<std::size_t>(at % PageBytes)) / sizeof(std::uint32_t));
                    result.push_back({at, std::as_bytes(words.subspan(done, piece))});
                    done += piece;
                }
                lowest->at += count;
                ++lowest->run;
                if (heap) {
                    if (lowest->run == lowest->words->runs.size()) cursors.pop_back();
                    else std::push_heap(cursors.begin(), cursors.end(), later);
                }
            } else {
                return;
            }
        }
    };
    for (const auto& [base, pagePointer] : pages) {
        const auto& page = *pagePointer;
        const auto& marks = recentOnly ? page.recent : page.read;
        if (marks.None()) continue;
        marks.ForEachRun([&](std::size_t first, std::size_t end) {
            const auto address = base + first * sizeof(std::uint32_t);
            emitBefore(address);
            result.push_back({address, std::as_bytes(std::span(page.words).subspan(first, end - first))});
        });
    }
    emitBefore(std::numeric_limits<std::uint64_t>::max());
    return result;
}

std::vector<ShaderRecompiler::MemoryRegion> ShaderMemory::Regions() const {
    return collect(false);
}

std::vector<ShaderRecompiler::MemoryRegion> ShaderMemory::TakeRecentRegions() {
    auto result = collect(true);
    for (auto& [base, page] : pages) page->recent.Reset();
    for (auto& entry : supplied) entry.recent = false;
    return result;
}

void AppendSharedWords(std::vector<SharedWords>& shared, std::size_t region, std::size_t first, std::span<const std::byte> bytes, std::span<const std::shared_ptr<const ShaderRecompiler::SrtGuestWords>> blocks) {
    const auto address = reinterpret_cast<std::uintptr_t>(bytes.data());
    const auto count = bytes.size() / sizeof(std::uint32_t);
    if (count == 0) return;
    for (const auto& block : blocks) {
        if (block == nullptr || block->words.empty()) continue;
        const auto begin = reinterpret_cast<std::uintptr_t>(block->words.data());
        const auto end = begin + block->words.size() * sizeof(std::uint32_t);
        if (address < begin || address >= end || end - address < count * sizeof(std::uint32_t) || (address - begin) % sizeof(std::uint32_t) != 0) continue;
        const auto offset = static_cast<std::size_t>((address - begin) / sizeof(std::uint32_t));
        if (!shared.empty()) {
            auto& last = shared.back();
            if (last.first + last.count == first && last.offset + last.count == offset && last.region + last.regions == region && !last.block.owner_before(block) && !block.owner_before(last.block)) {
                last.count += count;
                ++last.regions;
                return;
            }
        }
        shared.push_back({first, count, offset, block, region, 1u});
        return;
    }
}

bool SameCapturedWords(std::span<const std::uint32_t> left, std::span<const SharedWords> leftShared, std::span<const std::uint32_t> right, std::span<const SharedWords> rightShared, std::size_t* compared) {
    if (compared != nullptr) *compared = 0;
    if (left.size() != right.size()) return false;
    std::size_t checked = 0;
    const auto equal = [&](std::size_t from, std::size_t to) {
        checked += to - from;
        return std::equal(left.begin() + static_cast<std::ptrdiff_t>(from), left.begin() + static_cast<std::ptrdiff_t>(to), right.begin() + static_cast<std::ptrdiff_t>(from));
    };
    std::size_t at = 0;
    std::size_t next = 0;
    bool same = true;
    for (const auto& run : leftShared) {
        while (next < rightShared.size() && rightShared[next].first < run.first) ++next;
        if (next == rightShared.size()) break;
        const auto& other = rightShared[next];
        const bool placed = other.first == run.first && other.count == run.count && other.offset == run.offset && run.first >= at && run.first <= left.size() && run.count <= left.size() - run.first;
        if (!placed || run.block.expired() || run.block.owner_before(other.block) || other.block.owner_before(run.block)) continue;
        if (!equal(at, run.first)) {
            same = false;
            break;
        }
        at = run.first + run.count;
    }
    same = same && equal(at, left.size());
    if (compared != nullptr) *compared = checked;
    return same;
}

std::size_t VouchSharedRegions(std::span<const SharedWords> shared, std::size_t regions, ShaderMemory::PendingWriteQuery pending, std::vector<VouchedRegions>& vouched, std::span<const std::shared_ptr<const ShaderRecompiler::SrtGuestWords>> restampable, bool (*restamp)(const ShaderRecompiler::SrtGuestWords&, ShaderMemory::PendingWriteQuery)) {
    vouched.clear();
    if (shared.empty() || regions == 0) return 0;
    thread_local std::vector<std::pair<const ShaderRecompiler::SrtGuestWords*, bool>>* blocksSlot = nullptr;
    auto& blocks = ShaderRecompiler::ThreadOwned(blocksSlot);
    blocks.clear();
    auto& totals = CaptureTotals();
    std::size_t words = 0;
    for (const auto& entry : shared) {
        if (entry.regions == 0 || entry.region > regions || entry.regions > regions - entry.region || (!vouched.empty() && entry.region < vouched.back().end)) continue;
        const auto block = entry.block.lock();
        if (block == nullptr || block->low >= block->high) continue;
        auto known = std::find_if(blocks.begin(), blocks.end(), [&](const auto& seen) { return seen.first == block.get(); });
        if (known == blocks.end()) {
            const bool recoverable = restamp != nullptr && std::ranges::find(restampable, block) != restampable.end();
            const bool good = ShaderMemory::Vouched(pending, block->low, block->high - block->low, ShaderRecompiler::LoadStamp(*block), recoverable) || (recoverable && restamp(*block, pending));
            (good ? totals.vouchedBlocks : totals.refusedBlocks).fetch_add(1, std::memory_order_relaxed);
            known = blocks.insert(blocks.end(), {block.get(), good});
        }
        if (!known->second) continue;
        if (!vouched.empty() && vouched.back().end == entry.region) {
            auto& last = vouched.back();
            last.end += entry.regions;
            last.words += entry.count;
            last.low = std::min(last.low, block->low);
            last.high = std::max(last.high, block->high);
        } else {
            vouched.push_back({entry.region, entry.region + entry.regions, entry.count, block->low, block->high});
        }
        words += entry.count;
    }
    blocks.clear();
    totals.vouchedWords.fetch_add(words, std::memory_order_relaxed);
    return words;
}

DataWordPositionCounts DataWordPositions(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs, std::span<const std::pair<std::uint32_t, std::uint64_t>> leaves, std::span<const std::uint64_t> otherReads, std::span<const std::uint32_t> words, std::span<const std::uint32_t> flattenedSrt, std::vector<std::uint32_t>& positions, std::vector<std::uint32_t>& slots) {
    DataWordPositionCounts counts;
    positions.clear();
    slots.clear();
    std::vector<std::size_t> prefix(runs.size() + 1, 0);
    for (std::size_t i = 0; i < runs.size(); ++i) prefix[i + 1] = prefix[i] + static_cast<std::size_t>((runs[i].second - runs[i].first) / sizeof(std::uint32_t));
    std::vector<std::pair<std::uint32_t, std::uint32_t>> found;
    for (const auto& [slot, address] : leaves) {
        if ((address & 3u) != 0) {
            ++counts.unmapped;
            continue;
        }
        if (std::binary_search(otherReads.begin(), otherReads.end(), address)) {
            ++counts.aliased;
            continue;
        }
        auto run = std::upper_bound(runs.begin(), runs.end(), address, [](std::uint64_t value, const std::pair<std::uint64_t, std::uint64_t>& candidate) { return value < candidate.first; });
        if (run == runs.begin() || address + sizeof(std::uint32_t) > (run - 1)->second) {
            ++counts.unmapped;
            continue;
        }
        --run;
        const auto position = prefix[static_cast<std::size_t>(run - runs.begin())] + static_cast<std::size_t>((address - run->first) / sizeof(std::uint32_t));
        if (position >= words.size() || slot >= flattenedSrt.size() || words[position] != flattenedSrt[slot]) {
            ++counts.mismatched;
            continue;
        }
        found.emplace_back(static_cast<std::uint32_t>(position), slot);
    }
    std::sort(found.begin(), found.end());
    positions.reserve(found.size());
    slots.reserve(found.size());
    for (const auto& [position, slot] : found) {
        positions.push_back(position);
        slots.push_back(slot);
    }
    return counts;
}

}
