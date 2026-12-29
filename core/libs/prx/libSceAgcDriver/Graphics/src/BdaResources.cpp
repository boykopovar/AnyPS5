#include "prx/libSceAgcDriver/Graphics/include/BdaResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BufferPool.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureService.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "ImageTableAbi.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <list>
#include <mutex>
#include <numeric>
#include <iomanip>
#include <span>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {

namespace {

struct TableEntry {
    std::uint64_t hash;
    std::vector<ShaderRecompiler::BdaAbi::Range> ranges;
    std::weak_ptr<Buffer> buffer;
    std::uint32_t writtenWords;
    bool trackWrites;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> spaceKeys;
};

struct TableCache {
    AgcDriver::Mutex mutex;
    VkDevice device = VK_NULL_HANDLE;
    std::list<TableEntry> entries;
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
    BdaResources::TableCacheStats classes;
};

struct TableBlock {
    TableBlock(const Context& context, std::size_t bytes) : device(context.device), buffer(context, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT), pool(GetBufferPool(context).get()), bytes(static_cast<std::size_t>(buffer.AllocationBytes())), ageNode{this}, countNode{this}, agePosition(ageNode.begin()), countPosition(countNode.begin()) {}
    VkDevice device;
    Buffer buffer;
    const BufferPool* pool;
    std::size_t bytes;
    std::vector<ShaderRecompiler::BdaAbi::Range> ranges;
    std::list<TableBlock*> ageNode;
    std::list<TableBlock*> countNode;
    std::list<TableBlock*>::iterator agePosition;
    std::list<TableBlock*>::iterator countPosition;
};

struct RetiredTables {
    AgcDriver::Mutex mutex;
    std::atomic<bool> serving{false};
    VkDevice device = VK_NULL_HANDLE;
    std::size_t budget = 0;
    std::list<TableBlock*> oldestFirst;
    std::unordered_map<std::size_t, std::list<TableBlock*>> byRangeCount;
    std::size_t bytes = 0;
    std::atomic<std::uint64_t> patchedTables{0};
    std::atomic<std::uint64_t> patchedRanges{0};
    std::atomic<std::uint64_t> notKept{0};
};

struct LeavingTables {
    LeavingTables() = default;
    LeavingTables(const LeavingTables&) = delete;
    LeavingTables& operator=(const LeavingTables&) = delete;
    ~LeavingTables() {
        for (auto* table : tables) delete table;
    }
    std::list<TableBlock*> tables;
};

struct TableSource {
    bool served = false;
    std::unique_ptr<TableBlock> retired;
};

RetiredTables& retiredTables() {
    static auto* retired = new RetiredTables();
    return *retired;
}

void unkeepTable(RetiredTables& retired, TableBlock& table, std::list<TableBlock*>& into) noexcept {
    const auto stack = retired.byRangeCount.find(table.ranges.size());
    into.splice(into.end(), retired.oldestFirst, table.agePosition);
    table.countNode.splice(table.countNode.end(), stack->second, table.countPosition);
    if (stack->second.empty()) retired.byRangeCount.erase(stack);
    retired.bytes -= table.bytes;
}

std::size_t unkeepTables(RetiredTables& retired, std::list<TableBlock*>& into, const BufferPool* pool) noexcept {
    std::size_t bytes = 0;
    for (auto next = retired.oldestFirst.begin(); next != retired.oldestFirst.end();) {
        auto& table = **next++;
        if (pool != nullptr && table.pool != pool) continue;
        bytes += table.bytes;
        unkeepTable(retired, table, into);
    }
    return bytes;
}

TableSource tableSource(VkDevice device, std::size_t ranges) {
    auto& retired = retiredTables();
    if (!retired.serving.load(std::memory_order_acquire)) return {};
    std::lock_guard lock(retired.mutex);
    if (!retired.serving.load(std::memory_order_relaxed) || retired.device != device) return {};
    const auto stack = retired.byRangeCount.find(ranges);
    if (stack == retired.byRangeCount.end()) return {true, nullptr};
    auto* const table = stack->second.back();
    unkeepTable(retired, *table, table->ageNode);
    return {true, std::unique_ptr<TableBlock>(table)};
}

void retireTable(TableBlock* table) noexcept {
    LeavingTables leaving;
    auto& retired = retiredTables();
    std::lock_guard lock(retired.mutex);
    std::list<TableBlock*>* stack = nullptr;
    if (retired.serving.load(std::memory_order_relaxed) && retired.device == table->device && table->bytes <= retired.budget) {
        try {
            stack = &retired.byRangeCount[table->ranges.size()];
        } catch (...) {
            retired.notKept.fetch_add(1, std::memory_order_relaxed);
        }
    }
    if (stack == nullptr) {
        leaving.tables.splice(leaving.tables.end(), table->ageNode);
        return;
    }
    retired.oldestFirst.splice(retired.oldestFirst.end(), table->ageNode);
    stack->splice(stack->end(), table->countNode);
    retired.bytes += table->bytes;
    while (retired.bytes > retired.budget) unkeepTable(retired, *retired.oldestFirst.front(), leaving.tables);
}

bool sameRanges(const std::vector<ShaderRecompiler::BdaAbi::Range>& left, const std::vector<ShaderRecompiler::BdaAbi::Range>& right);

void classifyFirstEntry(TableCache& cache, std::uint64_t hash, const std::vector<ShaderRecompiler::BdaAbi::Range>& ranges) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile) return;
    auto& classes = cache.classes;
    if (cache.entries.empty()) {
        ++classes.firstEmpty;
        return;
    }
    const auto& first = cache.entries.front();
    if (first.hash == hash) {
        if (first.buffer.expired()) ++classes.firstExpired;
        else if (!sameRanges(first.ranges, ranges)) ++classes.firstSameHash;
        return;
    }
    if (first.buffer.expired()) {
        ++classes.firstExpired;
        return;
    }
    const auto common = std::min(first.ranges.size(), ranges.size());
    std::size_t at = 0;
    while (at < common && std::memcmp(&first.ranges[at], &ranges[at], sizeof(ranges[at])) == 0) ++at;
    const auto begin = at < ranges.size() ? ranges[at].begin : at < first.ranges.size() ? first.ranges[at].begin : 0;
    ++(begin < 0x10000000ull ? classes.firstDiffersLow : classes.firstDiffersHeap);
}

TableCache& Tables() {
    static TableCache cache;
    return cache;
}

bool tableCacheEnabled() {
    static const bool disabled = std::getenv("APS5_NO_BDA_TABLE_CACHE") != nullptr;
    return !disabled;
}

std::size_t tableCacheEntries() {
    static const std::size_t entries = [] {
        const char* value = std::getenv("APS5_BDA_TABLE_CACHE_ENTRIES");
        const auto parsed = value != nullptr ? std::strtoull(value, nullptr, 10) : 8ull;
        return static_cast<std::size_t>(std::clamp<unsigned long long>(parsed, 1, 64));
    }();
    return entries;
}

bool sameRanges(const std::vector<ShaderRecompiler::BdaAbi::Range>& left, const std::vector<ShaderRecompiler::BdaAbi::Range>& right) {
    return left.size() == right.size() && (left.empty() || std::memcmp(left.data(), right.data(), left.size() * sizeof(left.front())) == 0);
}

// A 64-bit mix of the table's words: a table is ~1200 ranges of four words, and comparing the bytes
// against every held table would cost as much as building it.
std::uint64_t hashRanges(const std::vector<ShaderRecompiler::BdaAbi::Range>& ranges) {
    using Words = std::array<std::uint64_t, 4>;
    static_assert(sizeof(ShaderRecompiler::BdaAbi::Range) == sizeof(Words));
    const auto mix = [](std::uint64_t hash, std::uint64_t word) {
        hash = (hash ^ word) * 0xff51afd7ed558ccdull;
        return hash ^ (hash >> 33u);
    };
    Words lanes{0x9e3779b97f4a7c15ull, 0xc2b2ae3d27d4eb4full, 0x165667b19e3779f9ull, 0x27d4eb2f165667c5ull};
    for (const auto& range : ranges) {
        const auto words = std::bit_cast<Words>(range);
        for (std::size_t lane = 0; lane < lanes.size(); ++lane) lanes[lane] = mix(lanes[lane], words[lane]);
    }
    return std::accumulate(lanes.begin(), lanes.end(), static_cast<std::uint64_t>(ranges.size()), mix);
}

}

struct BdaFaultChunk {
    std::unique_ptr<Buffer> buffer;
    std::vector<VkDeviceSize> free;
    std::size_t slots = 0;
    VkDeviceSize slotBytes = 0;
};

namespace {

struct FaultArena {
    std::vector<std::shared_ptr<BdaFaultChunk>> chunks;
    std::unordered_set<BdaResources*> holders;
    std::uint64_t finished = 0;
    BdaResources::FaultSlotCounts counts;
};

struct FaultArenas {
    std::mutex mutex;
    std::unordered_map<VkDevice, FaultArena> devices;
};

FaultArenas& faultArenas() {
    static auto* arenas = new FaultArenas();
    return *arenas;
}

bool sharedFaultSlots() {
    static const bool shared = std::getenv("APS5_NO_SHARED_FAULT_SLOTS") == nullptr;
    return shared;
}

constexpr VkDeviceSize FaultChunkBytes = VkDeviceSize{512} * 1024;

VkDeviceSize faultStride(const Context& context, VkDeviceSize bytes) {
    const auto alignment = std::max<VkDeviceSize>(context.limits.minStorageBufferOffsetAlignment, sizeof(std::uint32_t));
    return (bytes + alignment - 1) / alignment * alignment;
}

VkDeviceSize faultSlotBytes(const Context& context, bool shared, bool reportOnly, std::uint32_t words) {
    namespace Abi = ShaderRecompiler::BdaAbi;
    if (shared && reportOnly) return sizeof(Abi::Fault);
    const auto bytes = Abi::WrittenBufferBytes(words);
    Require(bytes <= context.limits.maxStorageBufferRange, "BDA written-page record exceeds the device storage buffer range");
    if (!shared || bytes == Abi::FaultBufferBytes || bytes > FaultChunkBytes) return bytes;
    const auto slots = FaultChunkBytes / faultStride(context, bytes);
    if (slots == 0) return bytes;
    const auto alignment = faultStride(context, 1);
    const auto capacity = FaultChunkBytes / slots / alignment * alignment;
    return capacity <= context.limits.maxStorageBufferRange ? capacity : bytes;
}

bool faultSlotClean(std::span<const std::byte> bytes) {
    namespace Abi = ShaderRecompiler::BdaAbi;
    if (bytes.size() < Abi::FaultBufferBytes) return std::all_of(bytes.begin(), bytes.end(), [](std::byte value) { return value == std::byte{0}; });
    std::array<std::uint32_t, Abi::WrittenPageMapWord> head{};
    std::memcpy(head.data(), bytes.data(), sizeof(head));
    std::uint32_t guard = 0;
    std::memcpy(&guard, bytes.data() + Abi::SrtGuardWord * sizeof(std::uint32_t), sizeof(guard));
    return guard == 0 && std::all_of(head.begin(), head.end(), [](std::uint32_t word) { return word == 0; });
}

void clearFaultSlot(std::span<std::byte> bytes) {
    namespace Abi = ShaderRecompiler::BdaAbi;
    if (bytes.size() < Abi::FaultBufferBytes) {
        std::memset(bytes.data(), 0, bytes.size());
        return;
    }
    std::memset(bytes.data(), 0, (Abi::SrtGuardWord + 1) * sizeof(std::uint32_t));
    std::memset(bytes.data() + Abi::WrittenPoolWord * sizeof(std::uint32_t), 0, bytes.size() - Abi::WrittenPoolWord * sizeof(std::uint32_t));
}

bool writeStatsEnabled() {
    static const bool enabled = std::getenv("APS5_BDA_WRITE_STATS") != nullptr;
    return enabled;
}

struct WriteStats {
    std::mutex mutex;
    std::uint64_t tables = 0;
    std::uint32_t maxRanges = 0;
    std::uint32_t maxWritable = 0;
    std::uint32_t maxWords = 0;
    std::uint64_t maxLargestPages = 0;
    std::uint64_t dispatches = 0;
    std::uint64_t pages = 0;
    std::uint64_t readNs = 0;
    std::uint64_t maxReadNs = 0;
    std::uint32_t maxReadWords = 0;
    std::uint32_t slowestLines = 0;
};

WriteStats& writeStats() {
    static WriteStats stats;
    return stats;
}

void noteTableAssignment(std::size_t ranges, const ShaderRecompiler::BdaAbi::WrittenAssignment& used) {
    if (!writeStatsEnabled()) return;
    auto& stats = writeStats();
    std::lock_guard lock(stats.mutex);
    ++stats.tables;
    const bool larger = ranges > stats.maxRanges || used.writable > stats.maxWritable || used.words > stats.maxWords || used.largestPages > stats.maxLargestPages;
    stats.maxRanges = std::max(stats.maxRanges, static_cast<std::uint32_t>(ranges));
    stats.maxWritable = std::max(stats.maxWritable, used.writable);
    stats.maxWords = std::max(stats.maxWords, used.words);
    stats.maxLargestPages = std::max(stats.maxLargestPages, used.largestPages);
    if (larger || stats.tables % 1024 == 0) {
        std::fprintf(stderr, "[bda-written] table #%llu ranges=%zu writable=%u largest=%llu pages words=%u record=%zu bytes | max ranges=%u writable=%u largest=%llu pages words=%u record=%zu bytes\n",
            static_cast<unsigned long long>(stats.tables), ranges, used.writable, static_cast<unsigned long long>(used.largestPages), used.words, ShaderRecompiler::BdaAbi::WrittenBufferBytes(used.words),
            stats.maxRanges, stats.maxWritable, static_cast<unsigned long long>(stats.maxLargestPages), stats.maxWords, ShaderRecompiler::BdaAbi::WrittenBufferBytes(stats.maxWords));
    }
}

void noteDispatchWrites(std::uint64_t pages, std::uint32_t words, std::uint64_t readNs) {
    if (!writeStatsEnabled()) return;
    auto& stats = writeStats();
    std::lock_guard lock(stats.mutex);
    stats.pages += pages;
    stats.readNs += readNs;
    ++stats.dispatches;
    if (readNs > stats.maxReadNs) {
        stats.maxReadNs = readNs;
        stats.maxReadWords = words;
        if (stats.slowestLines < 32) {
            ++stats.slowestLines;
            std::fprintf(stderr, "[bda-written] dispatch #%llu slowest record read so far: %.1f us for words=%u record=%zu bytes, pages=%llu\n",
                static_cast<unsigned long long>(stats.dispatches), static_cast<double>(readNs) / 1000.0, words, ShaderRecompiler::BdaAbi::WrittenBufferBytes(words), static_cast<unsigned long long>(pages));
        }
    }
    if (stats.dispatches % 4096 == 0) {
        std::fprintf(stderr, "[bda-written] %llu dispatches stored: pages=%llu, record read and clear avg=%.1f us max=%.1f us (words=%u)\n", static_cast<unsigned long long>(stats.dispatches), static_cast<unsigned long long>(stats.pages),
            static_cast<double>(stats.readNs) / 1000.0 / static_cast<double>(stats.dispatches), static_cast<double>(stats.maxReadNs) / 1000.0, stats.maxReadWords);
    }
}

void dropChunk(FaultArena& arena, const std::shared_ptr<BdaFaultChunk>& chunk, std::vector<std::shared_ptr<BdaFaultChunk>>& dropped) {
    const auto found = std::find(arena.chunks.begin(), arena.chunks.end(), chunk);
    if (found == arena.chunks.end()) return;
    arena.counts.slots -= (*found)->slots;
    --arena.counts.chunks;
    dropped.push_back(std::move(*found));
    arena.chunks.erase(found);
}

}

BdaResources::BdaResources(const Context& context, bool reportOnly) : reportOnly(reportOnly), textureService(context.textureService) {
    static_assert(std::endian::native == std::endian::little);
    Require(ShaderRecompiler::BdaAbi::FaultBufferBytes <= context.limits.maxStorageBufferRange, "BDA fault buffer exceeds storage buffer range limit");
    TakeFaultSlot(context);
}

BdaResources::~BdaResources() {
    std::vector<std::shared_ptr<BdaFaultChunk>> dropped;
    auto& arenas = faultArenas();
    std::lock_guard lock(arenas.mutex);
    if (faultChunk == nullptr) return;
    const auto bytes = faultBytes();
    if (!faultSlotClean(bytes)) clearFaultSlot(bytes);
    const auto chunk = faultChunk;
    dropped.push_back(std::move(faultChunk));
    const auto found = arenas.devices.find(faultDevice);
    if (found == arenas.devices.end()) return;
    auto& arena = found->second;
    arena.holders.erase(this);
    --arena.counts.held;
    if (!sharedFaultSlots() || privateSlot) {
        arena.counts.slots -= chunk->slots;
        --arena.counts.chunks;
    } else {
        chunk->free.push_back(faultOffset);
        if (chunk->free.size() == chunk->slots) dropChunk(arena, chunk, dropped);
    }
    if (arena.holders.empty()) {
        while (!arena.chunks.empty()) dropChunk(arena, arena.chunks.back(), dropped);
        arenas.devices.erase(found);
    }
}

std::span<std::byte> BdaResources::faultBytes() const {
    return faultChunk->buffer->Bytes().subspan(static_cast<std::size_t>(faultOffset), static_cast<std::size_t>(faultChunk->slotBytes));
}

void BdaResources::NoteUse(std::uint64_t serial) {
    auto& arenas = faultArenas();
    std::lock_guard lock(arenas.mutex);
    lastUse = std::max(lastUse, serial);
}

void BdaResources::NoteFinished(VkDevice device, std::uint64_t serial) {
    auto& arenas = faultArenas();
    std::lock_guard lock(arenas.mutex);
    const auto found = arenas.devices.find(device);
    if (found != arenas.devices.end()) found->second.finished = serial;
}

BdaResources::FaultSlotCounts BdaResources::FaultSlots(VkDevice device) {
    auto& arenas = faultArenas();
    std::lock_guard lock(arenas.mutex);
    const auto found = arenas.devices.find(device);
    return found != arenas.devices.end() ? found->second.counts : FaultSlotCounts{};
}

bool BdaResources::TakeFaultSlot(const Context& context) {
    if (faultChunk != nullptr) return false;
    const bool shared = sharedFaultSlots() && !privateSlot;
    const auto slotBytes = faultSlotBytes(context, shared, reportOnly, writtenWords);
    std::vector<std::shared_ptr<BdaFaultChunk>> dropped;
    auto& arenas = faultArenas();
    std::lock_guard lock(arenas.mutex);
    auto& arena = arenas.devices[context.device];
    dropped.reserve(arena.chunks.size() + 1);
    const bool retake = faultDevice != VK_NULL_HANDLE;
    if (!retake) lastUse = arena.finished + 1;
    faultDevice = context.device;
    const auto withFree = [&] { return std::find_if(arena.chunks.rbegin(), arena.chunks.rend(), [&](const std::shared_ptr<BdaFaultChunk>& chunk) { return chunk->slotBytes == slotBytes && !chunk->free.empty(); }); };
    auto source = shared ? withFree() : arena.chunks.rend();
    bool reclaimed = false;
    if (shared && source == arena.chunks.rend() && GuestMemory::GpuMutex().HeldByThisThread()) {
        std::vector<BdaResources*> idle;
        for (auto* holder : arena.holders) {
            if (!holder->privateSlot && holder->faultChunk->slotBytes == slotBytes && holder->lastUse <= arena.finished && faultSlotClean(holder->faultBytes())) idle.push_back(holder);
        }
        if (!idle.empty()) {
            const auto reclaim = (idle.size() + 1) / 2;
            std::nth_element(idle.begin(), idle.begin() + static_cast<std::ptrdiff_t>(reclaim - 1), idle.end(), [](const BdaResources* left, const BdaResources* right) { return left->lastUse < right->lastUse; });
            for (std::size_t index = 0; index < reclaim; ++index) {
                auto& holder = *idle[index];
                holder.faultChunk->free.push_back(holder.faultOffset);
                holder.faultChunk.reset();
                arena.holders.erase(&holder);
                --arena.counts.held;
                ++arena.counts.reclaimed;
            }
            reclaimed = true;
            source = withFree();
        }
    }
    std::shared_ptr<BdaFaultChunk> chunk;
    if (source != arena.chunks.rend()) {
        chunk = *source;
    } else {
        const auto stride = shared ? faultStride(context, slotBytes) : slotBytes;
        const auto slots = shared ? std::max<VkDeviceSize>(1, FaultChunkBytes / stride) : 1;
        chunk = std::make_shared<BdaFaultChunk>();
        VkBufferUsageFlags usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        if (privateSlot) usage |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        chunk->buffer = std::make_unique<Buffer>(context, static_cast<std::size_t>(stride * slots), usage);
        std::memset(chunk->buffer->Bytes().data(), 0, chunk->buffer->Bytes().size());
        chunk->slots = static_cast<std::size_t>(slots);
        chunk->slotBytes = slotBytes;
        for (auto slot = slots; slot-- > 0;) chunk->free.push_back(slot * stride);
        if (shared) arena.chunks.push_back(chunk);
        arena.counts.slots += chunk->slots;
        ++arena.counts.chunks;
    }
    arena.holders.insert(this);
    faultOffset = chunk->free.back();
    chunk->free.pop_back();
    faultChunk = chunk;
    if (writeStatsEnabled()) std::fprintf(stderr, "[bda-written] allocated slot=%llu bytes, chunk=%zu bytes, shared=%u\n", static_cast<unsigned long long>(slotBytes), chunk->buffer->Size(), static_cast<unsigned>(shared));
    ++arena.counts.held;
    if (retake) ++arena.counts.retaken;
    bool spare = false;
    for (auto it = arena.chunks.begin(); reclaimed && it != arena.chunks.end();) {
        if ((*it)->free.size() != (*it)->slots || !std::exchange(spare, true)) {
            ++it;
            continue;
        }
        arena.counts.slots -= (*it)->slots;
        --arena.counts.chunks;
        dropped.push_back(std::move(*it));
        it = arena.chunks.erase(it);
    }
    return true;
}

std::uint32_t BdaResources::StorePageSlots() {
    static const std::uint32_t slots = [] {
        const char* value = std::getenv("APS5_BDA_STORE_PAGES");
        const auto parsed = value != nullptr ? std::strtoull(value, nullptr, 10) : 1024ull;
        return std::bit_ceil(static_cast<std::uint32_t>(std::clamp<unsigned long long>(parsed, 64, 65536)));
    }();
    return slots;
}

BdaResources::BdaResources(const Context& context, const GuestBufferMemory& memory, bool reportOnly) : reportOnly(reportOnly), textureService(context.textureService) {
    namespace Abi = ShaderRecompiler::BdaAbi;
    static_assert(std::endian::native == std::endian::little);
    Require(Abi::FaultBufferBytes <= context.limits.maxStorageBufferRange, "BDA fault buffer exceeds storage buffer range limit");
    const auto spans = memory.AddressStoreSpans();
    privateSlot = !spans.empty();
    takeTable(context, memory);
    if (!spans.empty()) {
        pageSlots = StorePageSlots();
        pageBase = spans.front().begin / Abi::StorePageBytes * Abi::StorePageBytes;
        Require(spans.back().end - pageBase <= Abi::StorePageSpan, "heap mirrors stored through addresses that span more than 16 TiB are not implemented");
        poolDevice = context.device;
        if (auto* recorder = Recorder::Active(); recorder != nullptr && recorder->Device() == context.device) pages = recorder->TakeStorePagePool(Abi::StorePagePoolBytes(pageSlots));
        if (pages == nullptr) {
            pages = std::make_unique<Buffer>(context, Abi::StorePagePoolBytes(pageSlots), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
            std::memset(pages->Bytes().data(), 0, Abi::StorePagePoolBytes(pageSlots));
        }
    }
    if (pages != nullptr) buildStoreTargets(context, spans);
    TakeFaultSlot(context);
    attachStorePages();
}

void BdaResources::buildStoreTargets(const Context& context, const std::vector<GuestBufferMemory::StoreSpan>& spans) {
    namespace Abi = ShaderRecompiler::BdaAbi;
    const auto bytes = TableBytes();
    Abi::Header header{};
    Require(bytes.size() >= sizeof(header), "BDA store page targets without a page table");
    std::memcpy(&header, bytes.data(), sizeof(header));
    Require(header.entryBytes == sizeof(Abi::Range) && (bytes.size() - sizeof(header)) / sizeof(Abi::Range) >= header.count, "invalid BDA page table for the store page targets");
    std::vector<Abi::Range> ranges(header.count);
    if (!ranges.empty()) std::memcpy(ranges.data(), bytes.data() + sizeof(header), ranges.size() * sizeof(Abi::Range));
    std::vector<std::uint64_t> words;
    for (const auto& span : spans) {
        if (!span.resident) continue;
        auto range = std::upper_bound(ranges.begin(), ranges.end(), span.begin, [](std::uint64_t address, const Abi::Range& candidate) { return address < candidate.end; });
        for (; range != ranges.end() && range->begin < span.end; ++range) {
            const auto begin = std::max(span.begin, range->begin);
            const auto end = std::min(span.end, range->end);
            if (begin >= end || (range->permissions & Abi::Write) == 0) continue;
            words.insert(words.end(), {begin, end, span.device + (begin - span.begin), range->begin, range->written, Abi::DecodeWrittenBlock(*range).bit, 0, 0});
            ++targetCount;
        }
    }
    if (targetCount == 0) return;
    targets = std::make_unique<Buffer>(context, words.size() * sizeof(std::uint64_t), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
    std::memcpy(targets->Bytes().data(), words.data(), words.size() * sizeof(std::uint64_t));
}

void BdaResources::Retable(const Context& context, const GuestBufferMemory& memory, Recorder& recorder) {
    Require(table != nullptr, "BDA page table was not requested");
    Require(targets == nullptr, "a BDA build with store page targets cannot take another page table");
    recorder.Keep(table);
    auto previous = std::move(table);
    const auto previousBytes = std::exchange(tableBytes, 0);
    const auto previousGuard = tableGuardSerial;
    const auto previousWords = writtenWords;
    table.reset();
    try {
        takeTable(context, memory);
    } catch (...) {
        table = std::move(previous);
        tableBytes = previousBytes;
        tableGuardSerial = previousGuard;
        writtenWords = previousWords;
        throw;
    }
}

void BdaResources::takeTable(const Context& context, const GuestBufferMemory& memory) {
    const bool trackWrites = memory.AllowsAddressStores();
    const auto cached = memory.CachedAddressTable();
    std::vector<ShaderRecompiler::BdaAbi::Range> built;
    if (!cached.has_value()) built = memory.AddressRanges();
    const auto& addressRanges = cached.has_value() ? *cached->ranges : built;
    const auto serial = cached.has_value() ? cached->serial : 0;
    auto guardSerial = MultisampleTargetRangeGeneration();
    if (tableCacheEnabled() && serial != 0) {
        auto& cache = Tables();
        std::lock_guard lock(cache.mutex);
        if (cache.device != context.device) {
            cache.entries.clear();
            cache.device = context.device;
        }
        for (auto it = cache.entries.begin(); it != cache.entries.end(); ++it) {
            const auto key = std::pair{serial, guardSerial};
            if (it->trackWrites != trackWrites || std::find(it->spaceKeys.begin(), it->spaceKeys.end(), key) == it->spaceKeys.end()) continue;
            if (auto shared = it->buffer.lock(); shared != nullptr) {
                tableBytes = shared->Bytes().size();
                tableGuardSerial = guardSerial;
                ++cache.hits;
                ++cache.classes.spaceTables;
                writtenWords = it->writtenWords;
                table = std::move(shared);
                cache.entries.splice(cache.entries.begin(), cache.entries, it);
                return;
            }
            cache.entries.erase(it);
            break;
        }
    }
    auto filtered = ExcludeMultisampleTargetRanges(context.device, addressRanges, guardSerial);
    tableGuardSerial = guardSerial;
    const auto& ranges = filtered.has_value() ? *filtered : addressRanges;
    Require(ranges.size() <= std::numeric_limits<std::uint32_t>::max(), "BDA table range count overflow");
    Require(ranges.size() <= (std::numeric_limits<std::size_t>::max() - sizeof(ShaderRecompiler::BdaAbi::Header)) / sizeof(ShaderRecompiler::BdaAbi::Range), "BDA table size overflow");
    tableBytes = sizeof(ShaderRecompiler::BdaAbi::Header) + ranges.size() * sizeof(ShaderRecompiler::BdaAbi::Range);
    Require(tableBytes <= context.limits.maxStorageBufferRange && ShaderRecompiler::BdaAbi::FaultBufferBytes <= context.limits.maxStorageBufferRange, "BDA descriptors exceed storage buffer range limit");
    auto& cache = Tables();
    std::uint64_t hash = 0;
    if (tableCacheEnabled()) {
        std::lock_guard lock(cache.mutex);
        // Another device's tables are not this one's (their buffers are dead or foreign).
        if (cache.device != context.device) {
            cache.entries.clear();
            cache.device = context.device;
        }
        hash = hashRanges(ranges);
        classifyFirstEntry(cache, hash, ranges);
        for (auto it = cache.entries.begin(); it != cache.entries.end();) {
            // Compare the hash before taking a strong reference: locking a non-matching entry's
            // buffer could make this thread its last owner (a concurrent reap releasing it) and
            // run the pool release under the cache mutex; expired() takes no reference.
            if (it->trackWrites != trackWrites || it->hash != hash) {
                if (it->buffer.expired()) {
                    it = cache.entries.erase(it);
                } else {
                    ++it;
                }
                continue;
            }
            auto shared = it->buffer.lock();
            if (shared == nullptr) {
                // Every build that owned the table is gone, and its buffer with it.
                it = cache.entries.erase(it);
                continue;
            }
            if (sameRanges(it->ranges, ranges)) {
                ++cache.hits;
                if (serial != 0) {
                    const auto key = std::pair{serial, guardSerial};
                    auto found = std::find(it->spaceKeys.begin(), it->spaceKeys.end(), key);
                    if (found != it->spaceKeys.end()) it->spaceKeys.erase(found);
                    it->spaceKeys.push_back(key);
                    if (it->spaceKeys.size() > tableCacheEntries()) it->spaceKeys.erase(it->spaceKeys.begin());
                }
                writtenWords = it->writtenWords;
                table = std::move(shared);
                cache.entries.splice(cache.entries.begin(), cache.entries, it);
                return;
            }
            ++it;
        }
    }
    Require(ShaderRecompiler::BdaAbi::RangesOrdered(ranges.data(), ranges.size()), "BDA table ranges do not ascend by begin");
    std::vector<ShaderRecompiler::BdaAbi::Range> annotated;
    writtenWords = 0;
    if (trackWrites) {
        annotated.assign(ranges.begin(), ranges.end());
        ShaderRecompiler::BdaAbi::WrittenAssignment assignment{};
        Require(ShaderRecompiler::BdaAbi::AssignWrittenBlocks(annotated.data(), annotated.size(), &assignment), "BDA written-page record exceeds the Vulkan storage buffer range");
        writtenWords = assignment.words;
        noteTableAssignment(annotated.size(), assignment);
    }
    const auto& uploaded = trackWrites ? annotated : ranges;
    auto source = tableSource(context.device, uploaded.size());
    const ShaderRecompiler::BdaAbi::Header header{ShaderRecompiler::BdaAbi::Version, static_cast<std::uint32_t>(ranges.size()), sizeof(ShaderRecompiler::BdaAbi::Range), 0};
    if (!source.served) {
        table = std::make_shared<Buffer>(context, tableBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        std::memcpy(table->Bytes().data(), &header, sizeof(header));
        if (!uploaded.empty()) std::memcpy(table->Bytes().data() + sizeof(header), uploaded.data(), uploaded.size() * sizeof(uploaded.front()));
    } else {
        const bool retired = source.retired != nullptr;
        auto block = retired ? std::move(source.retired) : std::make_unique<TableBlock>(context, tableBytes);
        auto* const bytes = block->buffer.Bytes().data();
        std::memcpy(bytes, &header, sizeof(header));
        if (retired) {
            std::uint64_t written = 0;
            for (std::size_t index = 0; index < uploaded.size(); ++index) {
                if (std::memcmp(&block->ranges[index], &uploaded[index], sizeof(uploaded[index])) == 0) continue;
                block->ranges[index] = uploaded[index];
                std::memcpy(bytes + sizeof(header) + index * sizeof(uploaded[index]), &uploaded[index], sizeof(uploaded[index]));
                ++written;
            }
            auto& counters = retiredTables();
            counters.patchedTables.fetch_add(1, std::memory_order_relaxed);
            counters.patchedRanges.fetch_add(written, std::memory_order_relaxed);
        } else {
            if (!uploaded.empty()) std::memcpy(bytes + sizeof(header), uploaded.data(), uploaded.size() * sizeof(uploaded.front()));
            block->ranges.assign(uploaded.begin(), uploaded.end());
        }
        auto* const tableBuffer = &block->buffer;
        table = std::shared_ptr<Buffer>(std::shared_ptr<TableBlock>(block.release(), &retireTable), tableBuffer);
    }
    if (tableCacheEnabled()) {
        std::lock_guard lock(cache.mutex);
        ++cache.misses;
        if (cache.device != context.device) {
            cache.entries.clear();
            cache.device = context.device;
        }
        auto cachedRanges = filtered.has_value() ? std::move(*filtered) : cached.has_value() ? *cached->ranges : std::move(built);
        cache.entries.push_front({hash, std::move(cachedRanges), table, writtenWords, trackWrites, {}});
        if (serial != 0) cache.entries.front().spaceKeys.emplace_back(serial, guardSerial);
        while (cache.entries.size() > tableCacheEntries()) cache.entries.pop_back();
    }
}

void BdaResources::ServeRetiredTables(VkDevice device, std::size_t budget) {
    if (!tableCacheEnabled()) return;
    LeavingTables dropped;
    auto& retired = retiredTables();
    std::lock_guard lock(retired.mutex);
    if (retired.serving.load(std::memory_order_relaxed) && retired.device == device && retired.budget == budget) return;
    unkeepTables(retired, dropped.tables, nullptr);
    retired.device = device;
    retired.budget = budget;
    retired.serving.store(true, std::memory_order_release);
    BufferPool::ReleaseHostMemoryWith([](const BufferPool* refused) noexcept { ReleaseRetiredTables(refused); });
}

void BdaResources::DropRetiredTables(VkDevice device) {
    LeavingTables dropped;
    auto& retired = retiredTables();
    std::lock_guard lock(retired.mutex);
    if (!retired.serving.load(std::memory_order_relaxed) || retired.device != device) return;
    BufferPool::ReleaseHostMemoryWith(nullptr);
    unkeepTables(retired, dropped.tables, nullptr);
    retired.device = VK_NULL_HANDLE;
    retired.serving.store(false, std::memory_order_release);
}

std::size_t BdaResources::ReleaseRetiredTables(const BufferPool* pool) noexcept {
    LeavingTables dropped;
    auto& retired = retiredTables();
    std::lock_guard lock(retired.mutex);
    return unkeepTables(retired, dropped.tables, pool);
}

std::size_t BdaResources::RetiredTableBytes() {
    auto& retired = retiredTables();
    std::lock_guard lock(retired.mutex);
    return retired.bytes;
}

BdaResources::TableCacheStats BdaResources::TableCacheCounters() {
    auto& cache = Tables();
    std::lock_guard lock(cache.mutex);
    auto stats = cache.classes;
    stats.hits = cache.hits;
    stats.misses = cache.misses;
    stats.held = cache.entries.size();
    const auto& retired = retiredTables();
    stats.patchedTables = retired.patchedTables.load(std::memory_order_relaxed);
    stats.patchedRanges = retired.patchedRanges.load(std::memory_order_relaxed);
    stats.retiredNotKept = retired.notKept.load(std::memory_order_relaxed);
    return stats;
}

VkDescriptorBufferInfo BdaResources::Table() const {
    Require(table != nullptr, "BDA page table was not requested");
    return {table->Handle(), 0, tableBytes};
}

void BdaResources::attachStorePages() const {
    namespace Abi = ShaderRecompiler::BdaAbi;
    if (pages == nullptr) return;
    auto* words = reinterpret_cast<std::uint32_t*>(faultBytes().data());
    const auto address = pages->DeviceAddress();
    words[Abi::StorePagesWord] = static_cast<std::uint32_t>(address);
    words[Abi::StorePagesWord + 1] = static_cast<std::uint32_t>(address >> 32u);
    words[Abi::StorePageBaseWord] = static_cast<std::uint32_t>(pageBase);
    words[Abi::StorePageBaseWord + 1] = static_cast<std::uint32_t>(pageBase >> 32u);
    words[Abi::StorePageSlotsWord] = pageSlots;
    words[Abi::StorePageOverflowWord] = 0;
}

void BdaResources::RecordStorePageGather(Recorder& recorder) const {
    if (pages == nullptr || targetCount == 0) return;
    recorder.RecordStorePageGather(recorder.Commands(), {faultChunk->buffer->DeviceAddress() + faultOffset, pages->DeviceAddress(), targets->DeviceAddress(), pageBase, targetCount, pageSlots});
}

std::vector<GuestBufferMemory::StorePage> BdaResources::TakeStorePages() const {
    return std::exchange(storePages, {});
}

void BdaResources::collectStorePages() const {
    namespace Abi = ShaderRecompiler::BdaAbi;
    if (pages == nullptr) return;
    auto* faultWords = reinterpret_cast<std::uint32_t*>(faultBytes().data());
    pagesOverflowed |= faultWords[Abi::StorePageOverflowWord] != 0;
    faultWords[Abi::StorePageOverflowWord] = 0;
    auto* bytes = pages->Bytes().data();
    auto* words = reinterpret_cast<std::uint32_t*>(bytes);
    for (std::uint32_t slot = 0; slot < pageSlots; ++slot) {
        if (words[slot] == 0) continue;
        GuestBufferMemory::StorePage page;
        page.address = pageBase + (static_cast<std::uint64_t>(words[slot] - 1u) << Abi::StorePageShift);
        auto* data = bytes + Abi::StorePageWord(pageSlots, slot) * sizeof(std::uint32_t);
        auto* mask = words + Abi::StoreMaskWord(pageSlots, slot);
        page.data.assign(data, data + Abi::StorePageBytes);
        std::copy(mask, mask + Abi::StoreMaskWords, page.mask.begin());
        std::memset(data, 0, Abi::StorePageBytes);
        std::memset(mask, 0, Abi::StoreMaskWords * sizeof(std::uint32_t));
        words[slot] = 0;
        storePages.push_back(std::move(page));
    }
    if (auto* recorder = Recorder::Active(); recorder != nullptr && recorder->Device() == poolDevice) recorder->KeepStorePagePool(std::move(pages));
}

std::span<const std::byte> BdaResources::TableBytes() const {
    if (table == nullptr) return {};
    return table->Bytes().first(tableBytes);
}

bool BdaResources::TableGuardCurrent(VkDevice device, std::span<const ShaderRecompiler::BdaAbi::Range> ranges) {
    if (table == nullptr || tableGuardSerial == MultisampleTargetRangeGeneration()) return true;
    auto generation = tableGuardSerial;
    const auto filtered = ExcludeMultisampleTargetRanges(device, ranges, generation);
    const auto expected = filtered.has_value() ? std::span<const ShaderRecompiler::BdaAbi::Range>(*filtered) : ranges;
    const auto bytes = TableBytes();
    ShaderRecompiler::BdaAbi::Header header{};
    if (bytes.size() < sizeof(header)) return false;
    std::memcpy(&header, bytes.data(), sizeof(header));
    if (header.count != expected.size() || (bytes.size() - sizeof(header)) / sizeof(ShaderRecompiler::BdaAbi::Range) < expected.size()) return false;
    for (std::size_t index = 0; index < expected.size(); ++index) {
        ShaderRecompiler::BdaAbi::Range range{};
        std::memcpy(&range, bytes.data() + sizeof(header) + index * sizeof(range), sizeof(range));
        const auto& want = expected[index];
        if (range.begin != want.begin || range.end != want.end || range.deviceAddress != want.deviceAddress || (range.permissions & ShaderRecompiler::BdaAbi::PermissionMask) != want.permissions) return false;
    }
    tableGuardSerial = generation;
    return true;
}

void BdaResources::KeepBytes(Recorder& recorder) const {
    if (faultChunk != nullptr) recorder.KeepBytes(faultChunk->buffer.get(), faultChunk->buffer->Size());
    if (pages != nullptr) recorder.KeepBytes(pages.get(), pages->Size());
    if (targets != nullptr) recorder.KeepBytes(targets.get(), targets->Size());
}

VkDescriptorBufferInfo BdaResources::Fault() const {
    return {faultChunk->buffer->Handle(), faultOffset, faultChunk->slotBytes};
}

namespace {
std::atomic<bool> loopGuardTripped{false};
}

bool LoopGuardTripped() {
    return loopGuardTripped.load(std::memory_order_relaxed);
}

void BdaResources::CheckFault(const GuestBufferMemory* memory) const {
    checkFault(*this, memory);
}

void BdaResources::CheckUse(const BdaResources* record) const {
    const auto& checked = record != nullptr ? *record : *this;
    if (checked.faultChunk == nullptr) return;
    const struct Cleared {
        std::span<std::byte> bytes;
        ~Cleared() {
            if (!faultSlotClean(bytes)) clearFaultSlot(bytes);
        }
    } cleared{checked.faultBytes()};
    checkFault(checked);
}

void BdaResources::checkFault(const BdaResources& record, const GuestBufferMemory* memory) const {
    if (record.faultChunk == nullptr) return;
    record.collectStorePages();
    if (!reportOnly) markWrittenPages(record, memory);
    ShaderRecompiler::BdaAbi::Fault report{};
    std::memcpy(&report, record.faultBytes().data(), sizeof(report));
    if (report.state == ShaderRecompiler::BdaAbi::FaultState::Empty) {
        Require(static_cast<std::uint32_t>(report.reason) == 0 && report.address == 0 && report.bytes == 0 && report.stage == 0 && report.instruction == 0 && report.claim == 0, "BDA fault record has data without publication");
        if (record.pagesOverflowed) Require(false, "the GPU stored to more pages of resident heap mirrors in one use than the " + std::to_string(record.pageSlots) + " store pages hold (APS5_BDA_STORE_PAGES)");
        if (!reportOnly) checkSrtGuard(record);
        return;
    }
    Require(report.state == ShaderRecompiler::BdaAbi::FaultState::Ready && (report.claim & ~(ShaderRecompiler::BdaAbi::FaultClaimed | ShaderRecompiler::BdaAbi::FaultClaimOtherFaults)) == 0, "incomplete or invalid BDA fault record");
    Require(report.reason != ShaderRecompiler::BdaAbi::FaultReason::InvalidRectangle, "rect-list requires finite nondegenerate axis-aligned positions with equal positive W");
    if (report.reason == ShaderRecompiler::BdaAbi::FaultReason::LoopLimit) {
        // APS5_LOOP_GUARD: the shader left a loop that ran past the guard; the dispatch result is kept.
        loopGuardTripped.store(true, std::memory_order_relaxed);
        std::fprintf(stderr, "[gpu] loop guard: the loop exit at pc 0x%x of shader 0x%llx ran past %u evaluations\n", report.instruction, static_cast<unsigned long long>(report.address), report.bytes);
        std::memset(record.faultBytes().data(), 0, record.faultBytes().size());
        record.attachStorePages();
        return;
    }
    if (report.reason == ShaderRecompiler::BdaAbi::FaultReason::ImageTable) {
        const auto table = std::find_if(imageTables.begin(), imageTables.end(), [&](const ImageTableFaults& candidate) { return candidate.stage == report.stage; });
        const auto* tables = table != imageTables.end() ? &*table : imageTables.size() == 1 ? &imageTables.front() : nullptr;
        std::ostringstream message;
        message << "image table: shader 0x" << std::hex << (tables != nullptr ? tables->shader : 0u) << std::dec << " stage " << report.stage << " pc 0x" << std::hex << report.instruction << " selected the descriptor at 0x" << report.address << std::dec;
        if (tables != nullptr && report.bytes < tables->poison.size()) {
            const auto& poison = tables->poison[report.bytes];
            if (poison.dwordCount != 0) {
                message << " (words";
                for (std::uint32_t index = 0; index < poison.dwordCount && index < poison.words.size(); ++index) message << ' ' << std::hex << std::setw(8) << std::setfill('0') << poison.words[index];
                message << std::dec << ")";
            }
            message << ": " << ShaderRecompiler::ImageTableAbi::PoisonReasonName(static_cast<ShaderRecompiler::ImageTableAbi::PoisonReason>(poison.reason));
            if (report.bytes < tables->messages.size() && tables->messages[report.bytes] != nullptr && !tables->messages[report.bytes]->empty()) message << ": " << *tables->messages[report.bytes];
        } else {
            message << ": poison entry " << report.bytes;
        }
        throw std::runtime_error(message.str());
    }
    const auto stageTable = std::find_if(imageTables.begin(), imageTables.end(), [&](const ImageTableFaults& candidate) { return candidate.stage == report.stage; });
    const std::uint64_t shaderAddress = stageTable != imageTables.end() ? stageTable->shader : 0u;
    if (report.reason == ShaderRecompiler::BdaAbi::FaultReason::BindlessRefused && textureService != nullptr) {
        if (const auto rejection = textureService->Rejection(report.bytes + 1u); rejection.has_value()) {
            std::ostringstream message;
            message << "image table: shader 0x" << std::hex << shaderAddress << std::dec << " stage " << report.stage << " pc 0x" << std::hex << report.instruction << " selected the descriptor at 0x" << report.address << std::dec << " through the bindless heap " << *rejection;
            throw std::runtime_error(message.str());
        }
    }
    if (report.reason == ShaderRecompiler::BdaAbi::FaultReason::BindlessMiss || report.reason == ShaderRecompiler::BdaAbi::FaultReason::BindlessRefused) {
        Require(report.reason == ShaderRecompiler::BdaAbi::FaultReason::BindlessRefused || report.address == 0u, "invalid bindless image fault payload");
        std::ostringstream message;
        message << "bindless images: shader ";
        if (shaderAddress != 0u) message << "0x" << std::hex << shaderAddress << std::dec;
        else message << "address unavailable";
        message << " stage " << report.stage << " pc 0x" << std::hex << report.instruction << std::dec;
        if (report.reason == ShaderRecompiler::BdaAbi::FaultReason::BindlessMiss) message << " missed in the device image table while its miss ring was full (" << report.bytes << " records), so the descriptor was not recorded";
        else message << " selected the refused device image table entry " << report.bytes;
        if (report.address != 0u) message << " (descriptor at 0x" << std::hex << report.address << std::dec << ")";
        throw std::runtime_error(message.str());
    }
    std::ostringstream message;
    if (report.reason == ShaderRecompiler::BdaAbi::FaultReason::UnlinkedCall) {
        message << "shader stage " << report.stage << " called address 0x" << std::hex << report.address << " at program counter 0x" << report.instruction << ", which no linked callee of that call matches";
        throw std::runtime_error(message.str());
    }
    if (report.reason == ShaderRecompiler::BdaAbi::FaultReason::SplitState) {
        message << "shader stage " << report.stage << ": a split table call part resumed a lane whose s" << report.bytes << " holds 0x" << std::hex << (report.address & 0xffffffffu) << ", but the part was compiled for the value 0x" << (report.address >> 32u) << " that the program sets before the loop, because only callees write that register";
        throw std::runtime_error(message.str());
    }
    if (report.reason == ShaderRecompiler::BdaAbi::FaultReason::StorePages) {
        message << "BDA store at 0x" << std::hex << report.address << std::dec << " (" << report.bytes << " bytes, instruction 0x" << std::hex << report.instruction << std::dec << ") into a heap mirror found none of the " << pageSlots << " store pages free (APS5_BDA_STORE_PAGES)";
        throw std::runtime_error(message.str());
    }
    if (report.reason == ShaderRecompiler::BdaAbi::FaultReason::WindowLaneSpill) {
        message << "shader stage " << report.stage << ": a relative write stored " << report.bytes << " in lane " << (report.address >> 32u) << " of vector window slot " << (report.address & 0xffffffffu) << ", which holds a scalar spilled with v_writelane_b32 that a later v_readlane_b32 was replaced with";
        throw std::runtime_error(message.str());
    }
    message << "BDA access failed: address=0x" << std::hex << report.address << " instruction=0x" << report.instruction << std::dec << " bytes=" << report.bytes << " stage=" << report.stage << " reason=" << static_cast<std::uint32_t>(report.reason);
    if (report.reason == ShaderRecompiler::BdaAbi::FaultReason::Permission && table != nullptr) {
        const auto bytes = table->Bytes();
        ShaderRecompiler::BdaAbi::Header header{};
        std::memcpy(&header, bytes.data(), sizeof(header));
        for (std::uint32_t index = 0; index < header.count; ++index) {
            ShaderRecompiler::BdaAbi::Range range{};
            std::memcpy(&range, bytes.data() + sizeof(header) + index * sizeof(range), sizeof(range));
            if (report.address < range.begin || report.address >= range.end) continue;
            message << std::hex << "; the store hit 0x" << range.begin << "+0x" << range.end - range.begin << ", read-only in the BDA table: stores through GPU-selected descriptors and FLAT/GLOBAL addresses reach only writable ranges imported in place, not ones served by a mirror or a copy (past APS5_HOST_IMPORT_MIB, or refused by the driver)";
            break;
        }
    }
    if (report.reason == ShaderRecompiler::BdaAbi::FaultReason::Unaligned) {
        if (ShaderRecompiler::BdaAbi::OtherFaults(report) == 0) throw BdaUnalignedAccess(message.str(), report.instruction);
        message << "; a fault of another kind was recorded in the same dispatch";
    }
    throw std::runtime_error(message.str());
}

}

namespace AgcDriver::Graphics {

void BdaResources::SetImageTables(std::vector<ImageTableFaults> tables, std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges) {
    imageTables = std::move(tables);
    imageTableRanges = std::move(ranges);
}

void BdaResources::SetSrtGuards(std::vector<SrtGuardFaults> guards) {
    srtGuards = std::move(guards);
}

void BdaResources::checkSrtGuard(const BdaResources& faults) const {
    namespace Abi = ShaderRecompiler::BdaAbi;
    std::uint32_t guard = 0;
    std::memcpy(&guard, faults.faultBytes().data() + Abi::SrtGuardWord * sizeof(std::uint32_t), sizeof(guard));
    if (guard == 0) return;
    const auto stage = guard >> Abi::SrtGuardStageShift;
    const auto record = guard & ((1u << Abi::SrtGuardStageShift) - 1u);
    const auto found = std::find_if(srtGuards.begin(), srtGuards.end(), [&](const SrtGuardFaults& candidate) { return candidate.stage == stage; });
    const auto* guards = found != srtGuards.end() ? &*found : srtGuards.size() == 1 ? &srtGuards.front() : nullptr;
    Require(guards != nullptr && record + 2u < guards->flattenedSrt.size(), "a guarded SRT read faulted without its poison record");
    const auto& words = guards->flattenedSrt;
    const auto address = static_cast<std::uint64_t>(words[record + 1u]) | (static_cast<std::uint64_t>(words[record + 2u]) << 32u);
    std::ostringstream message;
    message << "BDA access failed: address=0x" << std::hex << address << " instruction=0x" << words[record] << std::dec << " bytes=4 stage=" << stage << " reason=" << static_cast<std::uint32_t>(Abi::FaultReason::Unmapped);
    throw std::runtime_error(message.str());
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> BdaResources::TakeWrittenPages() const {
    return std::exchange(writtenPages, {});
}

void BdaResources::markWrittenPages(const BdaResources& record, const GuestBufferMemory* memory) const {
    namespace Abi = ShaderRecompiler::BdaAbi;
    const auto bytes = record.faultBytes();
    if (bytes.size() < Abi::FaultBufferBytes) return;
    auto* words = reinterpret_cast<std::uint32_t*>(bytes.data());
    if (words[Abi::WrittenDirtyWord] == 0) return;
    writtenPagesComplete = false;
    const auto tableBytes = TableBytes();
    Abi::Header header{};
    Require(tableBytes.size() >= sizeof(header), "BDA written-page record without a page table");
    std::memcpy(&header, tableBytes.data(), sizeof(header));
    Require(header.entryBytes == sizeof(Abi::Range) && (tableBytes.size() - sizeof(header)) / sizeof(Abi::Range) >= header.count, "invalid BDA page table for the written-page record");
    const auto wordCount = std::size_t{Abi::WrittenPoolWord} + writtenWords;
    std::uint64_t markedPages = 0;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> collected;
    const auto commitCollected = [&] {
        if (collected.empty()) return;
        if (memory != nullptr && memory->HasShadowOverlays()) memory->FilterShadowOverlayWrites(collected);
        for (const auto& [begin, end] : collected) {
            std::uint64_t order = 0;
            static_cast<void>(GuestMemory::MarkPossiblyWritten(begin, static_cast<std::size_t>(end - begin), order));
            writtenPagesGeneration = std::max(writtenPagesGeneration, order);
            writtenPages.emplace_back(begin, end);
        }
        collected.clear();
    };
    const auto pagesOf = [](std::uint64_t begin, std::size_t size) { return ((begin + size - 1) >> Abi::WrittenPageShift) - (begin >> Abi::WrittenPageShift) + 1; };
    Require(Abi::WrittenBufferBytes(writtenWords) <= bytes.size(), "BDA written-page record is smaller than its table");
    const auto started = writeStatsEnabled() ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    for (std::uint32_t index = 0; index < header.count; ++index) {
        Abi::Range range{};
        std::memcpy(&range, tableBytes.data() + sizeof(header) + index * sizeof(range), sizeof(range));
        if (range.written == 0) continue;
        Require(Abi::ForEachWrittenRange(words, wordCount, range, [&](std::uint64_t begin, std::size_t size) {
            const auto end = begin + size;
            for (const auto& [base, length] : imageTableRanges) {
                if (length != 0 && begin < base + length && base < end) {
                    commitCollected();
                    std::ostringstream message;
                    message << "image table at 0x" << std::hex << base << " is written by its own dispatch";
                    Require(false, message.str());
                }
            }
            collected.emplace_back(begin, end);
            markedPages += pagesOf(begin, size);
        }), "invalid BDA written-page record");
    }
    commitCollected();
    writtenPagesComplete = true;
    std::memset(words + Abi::WrittenPoolWord, 0, static_cast<std::size_t>(writtenWords) * sizeof(std::uint32_t));
    std::memset(words + Abi::WrittenPageMapWord, 0, Abi::WrittenPageMapWords * sizeof(std::uint32_t));
    words[Abi::WrittenDirtyWord] = 0;
    if (writeStatsEnabled()) noteDispatchWrites(markedPages, writtenWords, static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count()));
}

}
