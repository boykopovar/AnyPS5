#include "prx/libc/include/GuestAllocations.hpp"
#ifdef _WIN32
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <span>
#include <string>
#include <thread>
#include <limits>
#include <iterator>
#include <map>
#include <new>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>
#include <vector>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#else
#include <link.h>
#endif
#include <sys/mman.h>
#include <unistd.h>
#endif
#ifdef __APPLE__
#include "prx/libc/include/specifics/linux/ElfTypes.hpp"
#endif

namespace GuestAllocations {
namespace {

struct ListedBlock {
    std::uint64_t firstKey = 0;
    std::shared_ptr<const RangeList::Block> ranges;
};

constexpr std::size_t ListedBlockRanges = 64;

struct Registry {
    std::mutex mutex;
    std::map<std::uint64_t, std::shared_ptr<const Range>> ranges;
    bool mainImageRegistered = false;
    std::map<std::uintptr_t, std::uintptr_t> registeredImages;
    std::shared_ptr<const RangeList> readableLease;
    std::shared_ptr<const RangeList> allLease;
    std::vector<ListedBlock> listed;
    std::uint64_t backingSerials = 0;
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> retiring;
    std::vector<std::weak_ptr<const Range>> carriedPins;
};

Registry& registry() {
    static auto* value = new Registry;
    return *value;
}

std::uint64_t freshBacking() {
    return ++registry().backingSerials;
}

void mergeSpans(std::vector<std::pair<std::uintptr_t, std::size_t>>& spans) {
    std::sort(spans.begin(), spans.end());
    std::size_t count = 0;
    for (std::size_t index = 0; index < spans.size(); ++index) {
        const auto [address, bytes] = spans[index];
        if (count != 0) {
            auto& last = spans[count - 1];
            const auto lastEnd = last.first + last.second;
            if (address < lastEnd || (address == lastEnd && bytes != 0)) {
                last.second = std::max(lastEnd, address + bytes) - last.first;
                continue;
            }
        }
        spans[count++] = {address, bytes};
    }
    spans.resize(count);
}

auto listedAfter(std::uint64_t key) {
    auto& listed = registry().listed;
    return std::upper_bound(listed.begin(), listed.end(), key, [](std::uint64_t value, const ListedBlock& block) { return value < block.firstKey; });
}

void dropListed(std::uint64_t key) {
    const auto next = listedAfter(key);
    if (next != registry().listed.begin()) std::prev(next)->ranges.reset();
}

void dropListedOverlapping(std::uint64_t address, std::size_t bytes) {
    auto& listed = registry().listed;
    if (listed.empty()) return;
    const auto& ranges = registry().ranges;
    const auto following = ranges.upper_bound(address);
    const auto from = following != ranges.begin() ? std::prev(following)->first : address;
    auto block = listedAfter(from);
    if (block != listed.begin()) --block;
    for (; block != listed.end() && block->firstKey <= address + bytes; ++block) block->ranges.reset();
}

void renewBacking(std::uintptr_t address, std::size_t bytes, std::vector<std::pair<std::uint64_t, std::uint64_t>>& extents) {
    dropListedOverlapping(address, bytes);
    auto& ranges = registry().ranges;
    auto it = ranges.upper_bound(address);
    if (it != ranges.begin()) --it;
    for (; it != ranges.end() && it->first < address + bytes; ++it) {
        if (it->first + it->second->bytes <= address) continue;
        extents.emplace_back(it->first, it->first + it->second->bytes);
        if (it->second.use_count() != 1) continue;
        auto renewed = *it->second;
        renewed.backingSerial = freshBacking();
        it->second = std::make_shared<const Range>(renewed);
        dropListed(it->first);
    }
}

std::shared_ptr<const Range> lookupLocked(std::uintptr_t address, bool next) {
    const auto& ranges = registry().ranges;
    auto it = ranges.upper_bound(address);
    if (it != ranges.begin()) {
        const auto& previous = std::prev(it)->second;
        if (previous->bytes != 0 && address < previous->address + previous->bytes) return previous;
    }
    if (next) {
        for (; it != ranges.end(); ++it) {
            if (it->second->bytes != 0) return it->second;
        }
    }
    return nullptr;
}

bool isRetiring(const Range& range) {
    for (const auto& [begin, end] : registry().retiring) {
        if (range.address < end && begin < range.address + range.bytes) return true;
    }
    return false;
}

bool carriedPinOver(std::uint64_t begin, std::uint64_t end) {
    auto& carried = registry().carriedPins;
    std::erase_if(carried, [](const auto& pin) { return pin.expired(); });
    return std::any_of(carried.begin(), carried.end(), [&](const auto& pin) {
        const auto part = pin.lock();
        return part != nullptr && part->address < end && begin < part->address + part->bytes;
    });
}

bool continuesRun(const Range& before, const Range& after) {
    return before.address + before.bytes == after.address && before.readable == after.readable && before.writable == after.writable && before.gpu == after.gpu && before.HostWritable() == after.HostWritable();
}

bool listable(const Range& range) {
    return range.HostReadable() && range.bytes != 0 && !isRetiring(range);
}

std::shared_ptr<const RangeList> walkReadable() {
    RangeList::Block ranges;
    ranges.reserve(registry().ranges.size());
    for (const auto& [address, range] : registry().ranges) {
        if (listable(*range)) ranges.push_back(range);
    }
    return std::make_shared<const RangeList>(std::move(ranges));
}

std::shared_ptr<const RangeList> assembleReadable() {
    auto& listed = registry().listed;
    const auto& ranges = registry().ranges;
    if (listed.empty()) listed.emplace_back();
    std::vector<ListedBlock> assembled;
    assembled.reserve(listed.size() + 1);
    std::size_t total = 0;
    for (std::size_t index = 0; index < listed.size(); ++index) {
        if (listed[index].ranges != nullptr) {
            total += listed[index].ranges->size();
            assembled.push_back(std::move(listed[index]));
            continue;
        }
        auto key = listed[index].firstKey;
        auto it = ranges.lower_bound(key);
        while (index + 1 < listed.size() && listed[index + 1].ranges == nullptr) ++index;
        const bool tail = index + 1 == listed.size();
        const auto limit = tail ? 0 : listed[index + 1].firstKey;
        RangeList::Block block;
        const auto close = [&] {
            total += block.size();
            assembled.push_back({key, std::make_shared<const RangeList::Block>(std::move(block))});
            block = {};
        };
        for (; it != ranges.end() && (tail || it->first < limit); ++it) {
            if (!listable(*it->second)) continue;
            if (block.size() == ListedBlockRanges) {
                close();
                key = it->first;
            }
            if (block.empty()) block.reserve(ListedBlockRanges);
            block.push_back(it->second);
        }
        if (!block.empty()) close();
    }
    if (!assembled.empty()) assembled.front().firstKey = 0;
    listed = std::move(assembled);
    std::vector<std::shared_ptr<const RangeList::Block>> parts;
    parts.reserve(listed.size());
    for (const auto& block : listed) parts.push_back(block.ranges);
    if (listed.size() > 16 + total / (ListedBlockRanges / 4)) listed.clear();
    return std::make_shared<const RangeList>(std::move(parts));
}

void verifyListed(const RangeList& list) {
    static std::uint64_t matched = 0;
    auto at = list.begin();
    for (const auto& [address, range] : registry().ranges) {
        if (!listable(*range)) continue;
        if (at == list.end() || *at != range) throw std::runtime_error("the readable range blocks differ from the registry");
        ++at;
    }
    if (at != list.end()) throw std::runtime_error("the readable range blocks hold more than the registry");
    if (matched++ % 1000 == 0) std::fprintf(stderr, "[leases] %llu block lists matched the registry, %zu ranges in %zu blocks\n", static_cast<unsigned long long>(matched), list.size(), registry().listed.size());
}

std::shared_ptr<const RangeList> listReadable() {
    static const bool blocks = std::getenv("APS5_NO_LEASE_BLOCKS") == nullptr;
    static const bool verify = std::getenv("APS5_VERIFY_LEASE_BLOCKS") != nullptr;
    if (!blocks) return walkReadable();
    auto list = assembleReadable();
    if (verify) verifyListed(*list);
    return list;
}

std::atomic<std::uint64_t> generation{1};
std::atomic<std::uint64_t> mapGeneration{1};
std::atomic<std::size_t> retiringRanges{0};
std::atomic<std::uint64_t> retiringLapses{0};

struct ChangeEntry {
    std::uint64_t generation;
    std::uint64_t begin;
    std::uint64_t end;
};

constexpr std::size_t ChangeLogEntries = 16384;

struct ChangeLog {
    std::mutex mutex;
    std::deque<ChangeEntry> entries;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> retiring;
    std::uint64_t incompleteThrough = 1;
};

ChangeLog& changeLog() {
    static auto* value = new ChangeLog;
    return *value;
}

std::uint64_t logChanges(std::span<const std::pair<std::uint64_t, std::uint64_t>> spans, bool complete) noexcept {
    auto& log = changeLog();
    std::lock_guard lock(log.mutex);
    const auto ended = generation.fetch_add(1, std::memory_order_release) + 1;
    if (!complete) {
        log.incompleteThrough = ended;
        return ended;
    }
    try {
        for (const auto& [begin, end] : spans) {
            if (begin < end) log.entries.push_back({ended, begin, end});
        }
    } catch (...) {
        log.incompleteThrough = ended;
    }
    while (log.entries.size() > ChangeLogEntries) {
        log.incompleteThrough = std::max(log.incompleteThrough, log.entries.front().generation);
        log.entries.pop_front();
    }
    return ended;
}

void logRetiring(std::uint64_t begin, std::uint64_t end) {
    auto& log = changeLog();
    std::lock_guard lock(log.mutex);
    log.retiring.emplace_back(begin, end);
}

void logRetired(std::uint64_t begin, std::uint64_t end) noexcept {
    auto& log = changeLog();
    std::lock_guard lock(log.mutex);
    const auto found = std::find(log.retiring.begin(), log.retiring.end(), std::pair{begin, end});
    if (found != log.retiring.end()) log.retiring.erase(found);
    const auto ending = generation.load(std::memory_order_acquire) + 1;
    try {
        if (begin < end) log.entries.push_back({ending, begin, end});
    } catch (...) {
        log.incompleteThrough = ending;
    }
}

std::atomic<void (*)(std::uintptr_t, std::size_t)> invalidator{nullptr};
std::atomic<bool (*)(std::uintptr_t, std::size_t)> pinWaiter{nullptr};
std::atomic<void (*)(const Mapped&, std::uint64_t)> gpuMapObserver{nullptr};
std::atomic<void (*)(std::uintptr_t, std::size_t)> unmapObserver{nullptr};
std::atomic<std::uint32_t> gpuMapObserverCalls{0};

std::chrono::milliseconds pinWait() {
    static const std::chrono::milliseconds value{[] {
        const char* text = std::getenv("APS5_PIN_WAIT_MS");
        return text != nullptr ? std::strtoull(text, nullptr, 10) : 60000ull;
    }()};
    return value;
}

void require(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(reason);
}

// A mutation holds the registry lock and remembers the ranges it changed, which are reported to the
// invalidator once the generation has moved on, so a cache that observed the old state meanwhile
// notices either way.
struct AnnouncedRetiring {
    std::pair<std::uint64_t, std::uint64_t> span;
    std::pair<std::uint64_t, std::uint64_t> logged;
};

struct MutationState {
    std::unique_lock<std::mutex> lock;
    std::vector<std::pair<std::uintptr_t, std::size_t>> changed;
    std::vector<std::pair<std::uintptr_t, std::size_t>> gpuMapped;
    std::vector<std::pair<std::uintptr_t, std::size_t>> unpinned;
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> retired;
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> waiting;
    int syncedRounds = 0;
    std::vector<AnnouncedRetiring> retiring;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> replaced;
    std::vector<std::pair<std::uintptr_t, std::size_t>> untrapped;
    bool untracked = false;
    bool mapChanged = false;
    std::size_t changedLogged = 0;
    std::size_t replacedLogged = 0;
};

void logUnfinished(MutationState& state) noexcept {
    if (state.changedLogged == state.changed.size() && state.replacedLogged == state.replaced.size()) return;
    auto& log = changeLog();
    std::lock_guard lock(log.mutex);
    const auto ending = generation.load(std::memory_order_acquire) + 1;
    try {
        for (; state.changedLogged < state.changed.size(); ++state.changedLogged) {
            const auto [address, bytes] = state.changed[state.changedLogged];
            log.entries.push_back({ending, address, address + bytes});
        }
        for (; state.replacedLogged < state.replaced.size(); ++state.replacedLogged) {
            const auto [begin, end] = state.replaced[state.replacedLogged];
            log.entries.push_back({ending, begin, end});
        }
    } catch (...) {
        log.incompleteThrough = ending;
    }
}

std::pair<std::uint64_t, std::uint64_t> rangesOver(std::uint64_t address, std::uint64_t end) {
    const auto& ranges = registry().ranges;
    std::pair extent{address, end};
    auto it = ranges.upper_bound(address);
    if (it != ranges.begin()) --it;
    for (; it != ranges.end() && it->first < end; ++it) {
        const auto finish = it->first + it->second->bytes;
        if (finish <= address) continue;
        extent.first = std::min(extent.first, it->first);
        extent.second = std::max(extent.second, finish);
    }
    return extent;
}

void announceRetired(MutationState* state) {
    for (const auto& [begin, end] : state->retired) {
        const std::pair<std::uint64_t, std::uint64_t> span{begin, end};
        if (std::any_of(state->retiring.begin(), state->retiring.end(), [&](const AnnouncedRetiring& announced) { return announced.span == span; })) continue;
        const auto logged = rangesOver(begin, end);
        state->retiring.push_back({span, logged});
        logRetiring(logged.first, logged.second);
    }
}

bool resolveTrapsUnlocked(MutationState* state, std::uintptr_t address, std::size_t bytes) {
#ifdef _WIN32
    if (state == nullptr || bytes == 0 || !state->lock.owns_lock()) return false;
    for (const auto& [covered, coveredBytes] : state->untrapped) {
        if (covered <= address && address + bytes <= covered + coveredBytes) return false;
    }
    auto begin = address;
    auto end = address + bytes;
    std::uintptr_t start = 0;
    std::uintptr_t stop = 0;
    if (GuestArena::GuestArenaResidentSpan_nid_postfix(address, bytes, &start, &stop)) {
        begin = std::min(begin, start);
        end = std::max(end, stop);
    }
    const auto pointer = reinterpret_cast<const void*>(begin);
    const auto span = static_cast<std::size_t>(end - begin);
    bool released = false;
    if (!GuestWriteWatch::GuestWriteWatchBeginUntrappedAccess_nid_postfix(pointer, span)) {
        announceRetired(state);
        logUnfinished(*state);
        released = true;
        state->lock.unlock();
        try {
            GuestWriteWatch::GuestWriteWatchBeginHostWrite_nid_postfix(pointer, span);
        } catch (...) {
            state->lock.lock();
            throw;
        }
        state->lock.lock();
    }
    state->untrapped.emplace_back(begin, span);
    return released;
#else
    static_cast<void>(state);
    static_cast<void>(address);
    static_cast<void>(bytes);
    return false;
#endif
}

void retire(MutationState* state, std::span<const std::pair<std::uintptr_t, std::size_t>> spans, bool waiting) {
    auto& retiring = registry().retiring;
    retiring.reserve(retiring.size() + spans.size());
    state->retired.reserve(state->retired.size() + spans.size());
    if (waiting) state->waiting.reserve(state->waiting.size() + spans.size());
    for (const auto& [address, bytes] : spans) {
        const std::pair<std::uintptr_t, std::uintptr_t> span{address, address + bytes};
        if (bytes == 0 || std::find(state->retired.begin(), state->retired.end(), span) != state->retired.end()) continue;
        retiring.push_back(span);
        state->retired.push_back(span);
        if (waiting) state->waiting.push_back(span);
        retiringRanges.fetch_add(1, std::memory_order_release);
    }
}

void unretire(std::pair<std::uintptr_t, std::uintptr_t> span) noexcept {
    auto& retiring = registry().retiring;
    retiring.erase(std::find(retiring.begin(), retiring.end(), span));
    if (retiringRanges.fetch_sub(1, std::memory_order_release) == 1) retiringLapses.fetch_add(1, std::memory_order_relaxed);
    dropListedOverlapping(span.first, span.second - span.first);
}

void releaseWaiting(MutationState* state, std::span<const std::pair<std::uintptr_t, std::size_t>> kept) noexcept {
    const auto released = std::partition(state->waiting.begin(), state->waiting.end(), [&](const auto& span) {
        return std::any_of(kept.begin(), kept.end(), [&](const auto& keep) { return keep.second != 0 && keep.first == span.first && keep.first + keep.second == span.second; });
    });
    if (released == state->waiting.end()) return;
    for (auto it = released; it != state->waiting.end(); ++it) {
        unretire(*it);
        const std::pair<std::uint64_t, std::uint64_t> span{it->first, it->second};
        const auto announced = std::find_if(state->retiring.begin(), state->retiring.end(), [&](const AnnouncedRetiring& item) { return item.span == span; });
        if (announced != state->retiring.end()) {
            const auto logged = announced->logged;
            state->retiring.erase(announced);
            logRetired(logged.first, logged.second);
        }
        state->retired.erase(std::find(state->retired.begin(), state->retired.end(), *it));
    }
    state->waiting.erase(released, state->waiting.end());
    registry().readableLease.reset();
    registry().allLease.reset();
}

void endUntrapped(MutationState* state) noexcept {
#ifdef _WIN32
    for (const auto& [address, bytes] : state->untrapped) GuestWriteWatch::GuestWriteWatchEndHostWrite_nid_postfix(reinterpret_cast<const void*>(address), bytes);
#else
    static_cast<void>(state);
#endif
}

void recordChange(void* mutation, const void* pointer, std::size_t bytes) {
    if (mutation != nullptr && bytes != 0) static_cast<MutationState*>(mutation)->changed.emplace_back(reinterpret_cast<std::uintptr_t>(pointer), bytes);
}

void recordReplaced(void* mutation, std::uint64_t begin, std::uint64_t end) {
    if (mutation != nullptr && begin < end) static_cast<MutationState*>(mutation)->replaced.emplace_back(begin, end);
}

void markUntracked(void* mutation) {
    if (mutation != nullptr) static_cast<MutationState*>(mutation)->untracked = true;
}

void noteMapChange(void* mutation) {
    if (mutation != nullptr) static_cast<MutationState*>(mutation)->mapChanged = true;
}

#if !defined(_WIN32) && !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
std::vector<std::pair<std::uintptr_t, std::size_t>> fileBackedWritableImage() {
    const auto image = std::filesystem::read_symlink("/proc/self/exe").string();
    std::ifstream maps("/proc/self/maps");
    std::vector<std::pair<std::uintptr_t, std::size_t>> mappings;
    for (std::string line; std::getline(maps, line);) {
        std::istringstream fields(line);
        std::string span, permissions, offset, device, inode, path;
        fields >> span >> permissions >> offset >> device >> inode >> std::ws;
        std::getline(fields, path);
        if (permissions != "rw-p" || path != image) continue;
        const auto dash = span.find('-');
        const auto begin = std::stoull(span.substr(0, dash), nullptr, 16);
        mappings.emplace_back(begin, std::stoull(span.substr(dash + 1), nullptr, 16) - begin);
    }
    return mappings;
}

#ifdef ANYPS5_ENABLE_ASAN
[[gnu::no_sanitize_address]] void copyImagePages(void* target, const void* source, std::size_t bytes) {
    auto* to = static_cast<volatile std::uintptr_t*>(target);
    const auto* from = static_cast<const volatile std::uintptr_t*>(source);
    for (std::size_t word = 0; word < bytes / sizeof(std::uintptr_t); ++word) to[word] = from[word];
}
#endif

bool backWritableImageAnonymously() {
    for (const auto& [address, bytes] : fileBackedWritableImage()) {
        auto* image = reinterpret_cast<void*>(address);
        auto* copy = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (copy == MAP_FAILED) throw std::system_error(errno, std::generic_category(), "mmap of an anonymous main image copy failed");
#ifdef ANYPS5_ENABLE_ASAN
        copyImagePages(copy, image, bytes);
#else
        std::memcpy(copy, image, bytes);
#endif
        if (mremap(copy, bytes, bytes, MREMAP_MAYMOVE | MREMAP_FIXED, image) == MAP_FAILED) throw std::system_error(errno, std::generic_category(), "mremap of an anonymous main image copy failed");
    }
    return true;
}

[[maybe_unused]] const bool writableImageAnonymous = backWritableImageAnonymously();
#endif

}

void* GuestAllocationsBegin_nid_postfix() {
    auto* state = new MutationState{std::unique_lock<std::mutex>(registry().mutex), {}};
    registry().readableLease.reset();
    registry().allLease.reset();
    return state;
}

void GuestAllocationsEnd_nid_postfix(void* mutation) noexcept {
    auto* state = static_cast<MutationState*>(mutation);
    auto& spans = state->replaced;
    bool complete = !state->untracked;
    registry().readableLease.reset();
    registry().allLease.reset();
    try {
        mergeSpans(state->unpinned);
        for (const auto& [address, bytes] : state->unpinned) renewBacking(address, bytes, spans);
        for (const auto& [address, bytes] : state->changed) spans.emplace_back(address, address + bytes);
    } catch (...) {
        complete = false;
    }
    if (state->mapChanged) mapGeneration.fetch_add(1, std::memory_order_release);
    for (const auto& announced : state->retiring) logRetired(announced.logged.first, announced.logged.second);
    const auto ended = logChanges(spans, complete);
    if (const auto callback = invalidator.load(std::memory_order_acquire)) {
        for (const auto& [address, bytes] : state->changed) callback(address, bytes);
        for (const auto& range : state->unpinned) {
            if (std::find(state->changed.begin(), state->changed.end(), range) == state->changed.end()) callback(range.first, range.second);
        }
    }
    if (!state->gpuMapped.empty()) gpuMapObserverCalls.fetch_add(1);
    const auto observer = state->gpuMapped.empty() ? nullptr : gpuMapObserver.load();
    Lease::Ranges mapped;
    if (observer != nullptr) {
        const auto& ranges = registry().ranges;
        for (const auto& [address, bytes] : state->gpuMapped) {
            auto it = ranges.upper_bound(address);
            if (it != ranges.begin()) --it;
            for (; it != ranges.end() && it->first < address + bytes; ++it) {
                const auto& range = it->second;
                if (range->gpu && range->HostReadable() && range->bytes != 0 && range->address + range->bytes > address) mapped.push_back(range);
            }
        }
        std::sort(mapped.begin(), mapped.end(), [](const auto& left, const auto& right) { return left->address < right->address; });
        mapped.erase(std::unique(mapped.begin(), mapped.end()), mapped.end());
    }
    const Mapped weak(mapped.begin(), mapped.end());
    mapped.clear();
    const bool noted = !state->gpuMapped.empty();
    registry().readableLease.reset();
    registry().allLease.reset();
    for (const auto& span : state->retired) unretire(span);
    endUntrapped(state);
    delete state;
    if (!weak.empty()) observer(weak, ended);
    if (noted) gpuMapObserverCalls.fetch_sub(1);
}

std::uint64_t GuestAllocationsGeneration_nid_postfix() {
    return generation.load(std::memory_order_acquire);
}

std::uint64_t GuestAllocationsMapGeneration_nid_postfix() {
    return mapGeneration.load(std::memory_order_acquire);
}

void GuestAllocationsSetInvalidator_nid_postfix(void (*callback)(std::uintptr_t, std::size_t)) {
    invalidator.store(callback, std::memory_order_release);
}

void GuestAllocationsInvalidate_nid_postfix(std::uintptr_t address, std::size_t bytes) {
    mapGeneration.fetch_add(1, std::memory_order_release);
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> span{{{address, address + bytes}}};
    logChanges(span, bytes <= std::numeric_limits<std::uint64_t>::max() - address);
    if (const auto callback = invalidator.load(std::memory_order_acquire)) callback(address, bytes);
}

bool GuestAllocationsChangesSince_nid_no_patch(std::uint64_t since, std::vector<std::pair<std::uint64_t, std::uint64_t>>& spans, std::uint64_t& current, std::vector<std::pair<std::uint64_t, std::uint64_t>>* retiring) {
    auto& log = changeLog();
    std::lock_guard lock(log.mutex);
    current = generation.load(std::memory_order_acquire);
    if (since < log.incompleteThrough || since > current || (retiring == nullptr && retiringRanges.load(std::memory_order_acquire) != 0)) return false;
    if (retiring != nullptr) retiring->insert(retiring->end(), log.retiring.begin(), log.retiring.end());
    const auto first = std::upper_bound(log.entries.begin(), log.entries.end(), since, [](std::uint64_t value, const ChangeEntry& entry) { return value < entry.generation; });
    for (auto it = first; it != log.entries.end(); ++it) spans.emplace_back(it->begin, it->end);
    return true;
}

void GuestAllocationsSetGpuMapObserver_nid_postfix(void (*callback)(const Mapped& ranges, std::uint64_t generation)) {
    gpuMapObserver.store(callback);
    while (gpuMapObserverCalls.load() != 0) std::this_thread::yield();
}

void GuestAllocationsNoteGpuMapping_nid_postfix(void* mutation, const void* pointer, std::size_t bytes) {
    if (mutation != nullptr && bytes != 0) static_cast<MutationState*>(mutation)->gpuMapped.emplace_back(reinterpret_cast<std::uintptr_t>(pointer), bytes);
}

void GuestAllocationsSetPinWaiter_nid_postfix(bool (*callback)(std::uintptr_t, std::size_t)) {
    pinWaiter.store(callback, std::memory_order_release);
}

#ifdef _WIN32
namespace {
std::size_t registerImage(const void* image) {
    auto& state = registry();
    if (state.registeredImages.contains(reinterpret_cast<std::uintptr_t>(image))) return 0;
    auto replacement = state.ranges;
    auto cursor = reinterpret_cast<std::uintptr_t>(image);
    bool registered = false;
    for (;;) {
        MEMORY_BASIC_INFORMATION memory{};
        require(VirtualQuery(reinterpret_cast<const void*>(cursor), &memory, sizeof(memory)) == sizeof(memory), "cannot query a guest image");
        if (memory.AllocationBase != image) break;
        require(memory.Type == MEM_IMAGE && (memory.State == MEM_COMMIT || memory.State == MEM_RESERVE), "unsupported guest image mapping");
        require(reinterpret_cast<std::uintptr_t>(memory.BaseAddress) == cursor && memory.RegionSize != 0 && memory.RegionSize <= std::numeric_limits<std::uintptr_t>::max() - cursor, "invalid guest image range");
        if (memory.State == MEM_COMMIT) {
            require((memory.Protect & PAGE_GUARD) == 0, "guarded guest image pages are not supported");
            const auto protection = memory.Protect & 0xffu;
            const bool writable = protection == PAGE_READWRITE || protection == PAGE_WRITECOPY || protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY;
            const bool readable = writable || protection == PAGE_READONLY || protection == PAGE_EXECUTE_READ;
            require(readable || protection == PAGE_NOACCESS || protection == PAGE_EXECUTE, "unsupported guest image protection");
            const auto next = replacement.lower_bound(cursor);
            require(next == replacement.end() || cursor + memory.RegionSize <= next->first, "guest image overlaps a registered allocation");
            if (next != replacement.begin()) {
                const auto& previous = *std::prev(next)->second;
                require(previous.address + previous.bytes <= cursor, "guest image overlaps a registered allocation");
            }
            replacement.emplace(cursor, std::make_shared<const Range>(Range{cursor, memory.RegionSize, readable, writable, cursor, memory.RegionSize, false, false, freshBacking()}));
            registered = true;
        }
        cursor += memory.RegionSize;
    }
    require(registered, "guest image has no committed pages");
    state.ranges.swap(replacement);
    state.listed.clear();
    state.registeredImages.emplace(reinterpret_cast<std::uintptr_t>(image), cursor);
    return cursor - reinterpret_cast<std::uintptr_t>(image);
}
}

void GuestAllocationsRegisterMainImage_nid_postfix(void* mutation) {
    markUntracked(mutation);
    auto& state = registry();
    if (state.mainImageRegistered) return;
    const auto image = GetModuleHandleW(nullptr);
    require(image != nullptr, "cannot locate the main guest image");
    const auto bytes = registerImage(image);
    recordChange(mutation, image, bytes);
    state.mainImageRegistered = true;
    if (bytes != 0) noteMapChange(mutation);
}

void GuestAllocationsRegisterImage_nid_postfix(void* mutation, const void* image) {
    markUntracked(mutation);
    require(image != nullptr, "cannot register a guest image without a base");
    auto& state = registry();
    if (state.registeredImages.contains(reinterpret_cast<std::uintptr_t>(image))) return;
    recordChange(mutation, image, registerImage(image));
    noteMapChange(mutation);
}

#else
namespace {
struct ImagePages {
    struct Page {
        bool readable = false;
        bool writable = false;
    };
    std::uintptr_t base = 0;
    bool main = false;
    bool found = false;
    std::uint64_t pageSize = 0;
    std::map<std::uint64_t, Page> pages;
};

#ifdef __APPLE__
void addSegmentPages(ImagePages& collected, std::uintptr_t address, std::uint64_t bytes, bool readable, bool writable) {
    const auto start = address & ~(collected.pageSize - 1);
    const auto end = (address + bytes + collected.pageSize - 1) & ~(collected.pageSize - 1);
    for (auto page = start; page < end; page += collected.pageSize) {
        auto& entry = collected.pages[page];
        entry.readable = entry.readable || readable;
        entry.writable = entry.writable || writable;
    }
}

void collectMachImagePages(ImagePages& collected) {
    const auto count = _dyld_image_count();
    for (std::uint32_t index = 0; index < count; ++index) {
        const auto* header = reinterpret_cast<const mach_header_64*>(_dyld_get_image_header(index));
        if (header == nullptr || header->magic != MH_MAGIC_64) continue;
        if (collected.main ? header->filetype != MH_EXECUTE : reinterpret_cast<std::uintptr_t>(header) != collected.base) continue;
        collected.found = true;
        const auto slide = static_cast<std::uintptr_t>(_dyld_get_image_vmaddr_slide(index));
        const auto* command = reinterpret_cast<const load_command*>(header + 1);
        for (std::uint32_t loaded = 0; loaded < header->ncmds; ++loaded) {
            if (command->cmd == LC_SEGMENT_64) {
                const auto& segment = *reinterpret_cast<const segment_command_64*>(command);
                if (segment.vmsize != 0 && segment.initprot != VM_PROT_NONE)
                    addSegmentPages(collected, slide + segment.vmaddr, segment.vmsize, (segment.initprot & (VM_PROT_READ | VM_PROT_WRITE)) != 0, (segment.initprot & VM_PROT_WRITE) != 0);
            }
            command = reinterpret_cast<const load_command*>(reinterpret_cast<const std::uint8_t*>(command) + command->cmdsize);
        }
        return;
    }
}
#else
int collectImagePages(dl_phdr_info* image, std::size_t, void* data) {
    auto& collected = *static_cast<ImagePages*>(data);
    if (!collected.main && image->dlpi_addr != collected.base) return 0;
    collected.found = true;
    for (int index = 0; index < image->dlpi_phnum; ++index) {
        const auto& header = image->dlpi_phdr[index];
        if (header.p_type != PT_LOAD || header.p_memsz == 0) continue;
        const auto start = (image->dlpi_addr + header.p_vaddr) & ~(collected.pageSize - 1);
        const auto end = (image->dlpi_addr + header.p_vaddr + header.p_memsz + collected.pageSize - 1) & ~(collected.pageSize - 1);
        for (auto page = start; page < end; page += collected.pageSize) {
            auto& entry = collected.pages[page];
            entry.readable = entry.readable || (header.p_flags & (PF_R | PF_W)) != 0;
            entry.writable = entry.writable || (header.p_flags & PF_W) != 0;
        }
    }
    return 1;
}
#endif

std::uintptr_t registerImagePages(const ImagePages& collected) {
    auto& state = registry();
    const auto pageSize = collected.pageSize;
    const auto& pages = collected.pages;
    auto replacement = state.ranges;
    for (auto page = pages.begin(); page != pages.end();) {
        auto last = page;
        while (std::next(last) != pages.end() && std::next(last)->first == last->first + pageSize && std::next(last)->second.readable == page->second.readable && std::next(last)->second.writable == page->second.writable) ++last;
        const auto address = page->first;
        const auto bytes = static_cast<std::size_t>(last->first + pageSize - address);
        const auto next = replacement.lower_bound(address);
        require(next == replacement.end() || address + bytes <= next->first, "guest image overlaps a registered allocation");
        if (next != replacement.begin()) {
            const auto& previous = *std::prev(next)->second;
            require(previous.address + previous.bytes <= address, "guest image overlaps a registered allocation");
        }
        replacement.emplace(address, std::make_shared<const Range>(Range{address, bytes, page->second.readable, page->second.writable, address, bytes, false, false, freshBacking()}));
        page = std::next(last);
    }
    state.ranges.swap(replacement);
    state.listed.clear();
    return static_cast<std::uintptr_t>(std::prev(pages.end())->first + pageSize);
}
}

void GuestAllocationsRegisterMainImage_nid_postfix(void* mutation) {
    markUntracked(mutation);
    auto& state = registry();
    if (state.mainImageRegistered) return;
    ImagePages collected{.main = true, .pageSize = static_cast<std::uint64_t>(::sysconf(_SC_PAGESIZE))};
#ifdef __APPLE__
    collectMachImagePages(collected);
#else
    dl_iterate_phdr(collectImagePages, &collected);
#endif
    require(!collected.pages.empty(), "main guest image has no loadable segments");
    const auto begin = collected.pages.begin()->first;
    recordChange(mutation, reinterpret_cast<const void*>(begin), registerImagePages(collected) - begin);
    state.mainImageRegistered = true;
    noteMapChange(mutation);
}

void GuestAllocationsRegisterImage_nid_postfix(void* mutation, const void* image) {
    markUntracked(mutation);
    require(image != nullptr, "cannot register a guest image without a base");
    auto& state = registry();
    const auto base = reinterpret_cast<std::uintptr_t>(image);
    if (state.registeredImages.contains(base)) return;
    ImagePages collected{.base = base, .pageSize = static_cast<std::uint64_t>(::sysconf(_SC_PAGESIZE))};
#ifdef __APPLE__
    collectMachImagePages(collected);
#else
    dl_iterate_phdr(collectImagePages, &collected);
#endif
    require(collected.found, "cannot locate a guest image");
    require(!collected.pages.empty(), "guest image has no loadable segments");
    require(collected.pages.begin()->first == base, "guest image does not start at its base");
    const auto end = registerImagePages(collected);
    state.registeredImages.emplace(base, end);
    recordChange(mutation, image, end - base);
    noteMapChange(mutation);
}
#endif

void GuestAllocationsUnregisterImage_nid_postfix(void* mutation, const void* image) {
    auto& state = registry();
    const auto found = state.registeredImages.find(reinterpret_cast<std::uintptr_t>(image));
    if (found == state.registeredImages.end()) return;
    const auto [begin, end] = *found;
    GuestAllocationsRequireUnpinned_nid_postfix(mutation, image, end - begin);
    recordChange(mutation, image, end - begin);
    std::erase_if(state.ranges, [&](const auto& entry) { return !entry.second->releasable && entry.second->allocationAddress >= begin && entry.second->allocationAddress < end; });
    state.listed.clear();
    state.registeredImages.erase(found);
    noteMapChange(mutation);
}

void GuestAllocationsAddGpu_nid_no_patch(void* mutation, void* pointer, std::size_t bytes, bool readable, bool writable, bool gpu, bool gpuWritable) {
    recordChange(mutation, pointer, bytes);
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    require(address != 0 && bytes <= std::numeric_limits<std::uint64_t>::max() - address, "invalid guest allocation range");
    require(!writable || readable, "writable guest allocation must be readable");
    require(!gpuWritable || gpu, "gpu-writable guest allocation must be gpu-accessible");
    auto& ranges = registry().ranges;
    const auto next = ranges.lower_bound(address);
    require(next == ranges.end() || (next->first != address && address + bytes <= next->first), "overlapping guest allocation");
    if (next != ranges.begin()) {
        const auto& previous = *std::prev(next)->second;
        require(previous.address + previous.bytes <= address, "overlapping guest allocation");
    }
    ranges.emplace(address, std::make_shared<const Range>(Range{address, bytes, readable, writable, address, bytes, true, gpu, freshBacking(), gpuWritable}));
    dropListed(address);
    noteMapChange(mutation);
}

void GuestAllocationsAdd_nid_postfix(void* mutation, void* pointer, std::size_t bytes, bool readable, bool writable, bool gpu) {
    GuestAllocationsAddGpu_nid_no_patch(mutation, pointer, bytes, readable, writable, gpu, gpu && writable);
}

[[noreturn]] void PinnedFailure(std::uintptr_t address, std::size_t bytes, const char* why) {
    char message[160];
    std::snprintf(message, sizeof(message), "guest allocation 0x%llx+0x%llx is still pinned by GPU work or an import (%s)", static_cast<unsigned long long>(address), static_cast<unsigned long long>(bytes), why);
    throw std::runtime_error(message);
}

void GuestAllocationsCarryPin_nid_no_patch(const std::shared_ptr<const Range>& part) {
    require(part != nullptr && part->bytes != 0, "a carried pin needs a part of a guest allocation");
    std::lock_guard lock(registry().mutex);
    registry().carriedPins.emplace_back(part);
}

std::chrono::steady_clock::time_point GuestAllocationsPinDeadline_nid_postfix() {
    return std::chrono::steady_clock::now() + pinWait();
}

void GuestAllocationsRequireUnpinned_nid_postfix(void* mutation, const void* pointer, std::size_t bytes) {
    const std::pair<std::uintptr_t, std::size_t> span{reinterpret_cast<std::uintptr_t>(pointer), bytes};
    const auto deadline = GuestAllocationsPinDeadline_nid_postfix();
    while (GuestAllocationsWaitedForPins_nid_postfix(mutation, &span, 1, deadline)) continue;
}

bool GuestAllocationsWaitedForPins_nid_postfix(void* mutation, const std::pair<std::uintptr_t, std::size_t>* requested, std::size_t requestedCount, std::chrono::steady_clock::time_point deadline) {
    for (std::size_t index = 0; index < requestedCount; ++index) require(requested[index].second <= std::numeric_limits<std::uint64_t>::max() - requested[index].first, "guest allocation range overflow");
    std::vector<std::pair<std::uintptr_t, std::size_t>> merged;
    std::span<const std::pair<std::uintptr_t, std::size_t>> spans{requested, requestedCount};
    if (requestedCount > 1) {
        merged.assign(requested, requested + requestedCount);
        mergeSpans(merged);
        spans = merged;
    }
    auto& ranges = registry().ranges;
    // GPU work leases allocations (a lease copies the shared_ptr) until the work completed, so wait
    // for it rather than failing the guest. The wait releases the registry lock: the driver's waiter
    // finishes that work under the device lock, under which the driver's workers acquire leases from
    // this registry, so waiting with the lock held would deadlock them. The scan restarts after the
    // lock is retaken, since another mutation may have run meanwhile. Without a waiter the lease is
    // dropped by another thread (a synchronous draw or dispatch), so yielding suffices. A waiter
    auto* state = static_cast<MutationState*>(mutation);
    bool resolved = false;
    for (const auto& [spanAddress, spanBytes] : spans) resolved |= resolveTrapsUnlocked(state, spanAddress, spanBytes);
    if (resolved) return true;
    registry().readableLease.reset();
    registry().allLease.reset();
    for (const auto& [spanAddress, spanBytes] : spans) dropListedOverlapping(spanAddress, spanBytes);
    const auto pinned = std::find_if(spans.begin(), spans.end(), [&](const auto& span) {
        const auto [address, bytes] = span;
        const auto end = address + bytes;
        if (carriedPinOver(address, end)) return true;
        auto it = ranges.upper_bound(address);
        if (it != ranges.begin()) --it;
        for (; it != ranges.end(); ++it) {
            const auto& [base, range] = *it;
            if (base >= end && base != address) break;
            if (((address < base + range->bytes && base < end) || base == address) && range.use_count() != 1) return true;
        }
        return false;
    });
    if (pinned == spans.end()) {
        if (state != nullptr) {
            state->syncedRounds = 0;
            for (const auto& span : spans) {
                if (span.second != 0) state->unpinned.push_back(span);
            }
            if (state->lock.owns_lock()) {
                retire(state, spans, false);
                releaseWaiting(state, spans);
                state->waiting.clear();
            }
        }
        return false;
    }
    const auto [address, bytes] = *pinned;
    if (std::chrono::steady_clock::now() >= deadline) {
        if (state != nullptr && state->lock.owns_lock()) releaseWaiting(state, {});
        PinnedFailure(address, bytes, ("waited " + std::to_string(pinWait().count()) + " ms for the lease (APS5_PIN_WAIT_MS)").c_str());
    }
    if (state == nullptr || !state->lock.owns_lock()) {
        std::this_thread::yield();
        return true;
    }
    retire(state, spans, true);
    releaseWaiting(state, spans);
    announceRetired(state);
    logUnfinished(*state);
    const auto waiter = pinWaiter.load(std::memory_order_acquire);
    bool progressed = false;
    state->lock.unlock();
    try {
        if (waiter != nullptr) progressed = waiter(address, bytes);
        else std::this_thread::yield();
    } catch (...) {
        state->lock.lock();
        releaseWaiting(state, {});
        throw;
    }
    state->lock.lock();
    if (progressed && ++state->syncedRounds == 8) std::fprintf(stderr, "[gpu] leased allocation 0x%llx+0x%llx still pinned after %d recorder syncs\n", static_cast<unsigned long long>(address), static_cast<unsigned long long>(bytes), state->syncedRounds);
    return true;
}

decltype(registry().ranges)::iterator firstRangeTouching(std::uintptr_t address) {
    auto& ranges = registry().ranges;
    auto it = ranges.lower_bound(address);
    if (it == ranges.begin()) return it;
    const auto& previous = *std::prev(it);
    if (previous.second->bytes != 0 && address < previous.first + previous.second->bytes) return std::prev(it);
    return it;
}

void GuestAllocationsRequireAvailable_nid_postfix(void*, const void* pointer, std::size_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    require(address != 0 && bytes != 0 && bytes <= std::numeric_limits<std::uint64_t>::max() - address, "invalid fixed guest mapping");
    const auto first = firstRangeTouching(address);
    for (auto it = first; it != registry().ranges.end(); ++it) {
        const auto& [base, range] = *it;
        if (base >= address + bytes) break;
        if (base + range->bytes > address) {
            char message[160];
            std::snprintf(message, sizeof(message), "fixed mapping 0x%llx+0x%llx overlaps a registered guest allocation 0x%llx+0x%llx", static_cast<unsigned long long>(address), static_cast<unsigned long long>(bytes), static_cast<unsigned long long>(base), static_cast<unsigned long long>(range->bytes));
            throw std::runtime_error(message);
        }
    }
}

bool GuestAllocationsOverlaps_nid_postfix(void*, const void* pointer, std::size_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    require(address != 0 && bytes != 0 && bytes <= std::numeric_limits<std::uint64_t>::max() - address, "invalid guest allocation range");
    const auto first = firstRangeTouching(address);
    for (auto it = first; it != registry().ranges.end(); ++it) {
        const auto& [base, range] = *it;
        if (base >= address + bytes) break;
        if (base + range->bytes > address) return true;
    }
    return false;
}

bool GuestAllocationsForRegistered_nid_postfix(void*, const void* pointer, std::size_t bytes, const std::function<void(const void*, std::size_t)>& visit) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    require(address != 0 && bytes != 0 && bytes <= std::numeric_limits<std::uint64_t>::max() - address, "invalid guest allocation range");
    const auto end = address + bytes;
    const auto& ranges = registry().ranges;
    auto it = ranges.upper_bound(address);
    if (it != ranges.begin()) --it;
    std::uintptr_t first = 0;
    std::uintptr_t last = 0;
    bool any = false;
    for (; it != ranges.end() && it->first < end; ++it) {
        const auto base = std::max<std::uintptr_t>(it->first, address);
        const auto finish = std::min<std::uintptr_t>(it->first + it->second->bytes, end);
        if (finish <= base) continue;
        if (any && base == last) {
            last = finish;
            continue;
        }
        if (any) visit(reinterpret_cast<const void*>(first), last - first);
        first = base;
        last = finish;
        any = true;
    }
    if (any) visit(reinterpret_cast<const void*>(first), last - first);
    return any;
}

void GuestAllocationsGuestPages_nid_postfix(std::uintptr_t address, std::size_t bytes, std::size_t page, std::uintptr_t* first, std::uintptr_t* end) {
    std::uintptr_t bias = 0;
#ifdef __APPLE__
    struct Search {
        std::uintptr_t address;
        std::uintptr_t hostPage;
        std::uintptr_t bias;
    } search{address, static_cast<std::uintptr_t>(::sysconf(_SC_PAGESIZE)), 0};
    dl_iterate_phdr([](dl_phdr_info* image, std::size_t, void* data) {
        auto& found = *static_cast<Search*>(data);
        for (unsigned index = 0; index < image->dlpi_phnum; ++index) {
            const auto& header = image->dlpi_phdr[index];
            const auto segment = static_cast<std::uintptr_t>(image->dlpi_addr + header.p_vaddr);
            const auto start = segment & ~(found.hostPage - 1);
            const auto finish = (segment + header.p_memsz + found.hostPage - 1) & ~(found.hostPage - 1);
            if (header.p_type == PT_LOAD && found.address >= start && found.address < finish) {
                found.bias = static_cast<std::uintptr_t>(image->dlpi_addr);
                return 1;
            }
        }
        return 0;
    }, &search);
    bias = search.bias;
#endif
    const auto mask = static_cast<std::uintptr_t>(page - 1);
    *first = bias + ((address - bias) & ~mask);
    *end = bias + ((address + bytes - bias + mask) & ~mask);
}

void GuestAllocationsTrimToRegistered_nid_postfix(void*, std::size_t page, const void** pointer, std::size_t* bytes) {
#ifdef __APPLE__
    auto start = reinterpret_cast<std::uintptr_t>(*pointer);
    const auto end = start + *bytes;
    const auto& ranges = registry().ranges;
    const auto following = ranges.upper_bound(start);
    const bool startCovered = following != ranges.begin() && std::prev(following)->first + std::prev(following)->second->bytes > start;
    if (!startCovered && following != ranges.end() && following->first < end && following->first - start < page) start = following->first;
    *pointer = reinterpret_cast<const void*>(start);
    *bytes = end - start;
#else
    static_cast<void>(page);
    static_cast<void>(pointer);
    static_cast<void>(bytes);
#endif
}

bool GuestAllocationsCovers_nid_postfix(void*, const void* pointer, std::size_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    require(address != 0 && bytes != 0 && bytes <= std::numeric_limits<std::uint64_t>::max() - address, "invalid guest allocation range");
    const auto end = address + bytes;
    auto cursor = address;
    const auto& ranges = registry().ranges;
    auto it = ranges.upper_bound(address);
    if (it != ranges.begin()) --it;
    for (; it != ranges.end(); ++it) {
        const auto base = it->first;
        const auto finish = base + it->second->bytes;
        if (finish <= cursor) continue;
        if (base > cursor || !it->second->releasable) return false;
        cursor = finish;
        if (cursor >= end) return true;
    }
    return false;
}

std::shared_ptr<const Range> GuestAllocationsMutationLookup_nid_no_patch(void*, std::uintptr_t address) {
    return lookupLocked(address, false);
}

Range GuestAllocationsFind_nid_postfix(void*, const void* pointer) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    const auto exact = registry().ranges.find(address);
    if (exact != registry().ranges.end() && exact->second->allocationAddress == address && exact->second->allocationBytes == exact->second->bytes) {
        const auto& range = *exact->second;
        require(range.releasable, "guest image memory is not a releasable allocation");
        return {address, range.allocationBytes, range.readable, range.writable, address, range.allocationBytes, range.releasable, range.gpu, range.backingSerial, range.gpuWritable, range.mappingSerial};
    }
    for (const auto& [base, range] : registry().ranges) {
        if (range->allocationAddress == address) {
            require(range->releasable, "guest image memory is not a releasable allocation");
            return {address, range->allocationBytes, range->readable, range->writable, address, range->allocationBytes, range->releasable, range->gpu, range->backingSerial, range->gpuWritable, range->mappingSerial};
        }
    }
    throw std::runtime_error("guest allocation is not registered");
}

std::size_t GuestAllocationsUsableSize_nid_no_patch(const void* pointer) {
    std::lock_guard lock(registry().mutex);
    return GuestAllocationsFind_nid_postfix(nullptr, pointer).bytes;
}

void GuestAllocationsRemove_nid_postfix(void* mutation, const void* pointer) {
    const auto range = GuestAllocationsFind_nid_postfix(mutation, pointer);
    GuestAllocationsRequireUnpinned_nid_postfix(mutation, pointer, range.bytes);
    recordChange(mutation, pointer, range.bytes);
    auto& ranges = registry().ranges;
    const auto exact = ranges.find(range.address);
    if (exact != ranges.end() && exact->second->allocationBytes == exact->second->bytes) {
        dropListed(exact->first);
        ranges.erase(exact);
    } else {
        std::erase_if(ranges, [&](const auto& entry) { return entry.second->allocationAddress == range.address; });
        registry().listed.clear();
    }
    noteMapChange(mutation);
    if (const auto observer = unmapObserver.load(std::memory_order_acquire)) observer(range.address, range.bytes);
}

namespace {

struct RangePatch {
    std::vector<std::uint64_t> erased;
    std::vector<std::pair<std::uint64_t, std::shared_ptr<const Range>>> inserted;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> extents;
};

RangePatch replaceRange(const void* pointer, std::size_t bytes, bool remove, bool readable, bool writable, bool gpu, bool gpuWritable) {
    const std::uint64_t address = reinterpret_cast<std::uintptr_t>(pointer);
    require(bytes != 0 && bytes <= std::numeric_limits<std::uint64_t>::max() - address, "invalid guest protection or unmap range");
    require(!writable || readable, "writable guest allocation must be readable");
    require(!gpuWritable || gpu, "gpu-writable guest allocation must be gpu-accessible");
    const auto end = address + bytes;
    RangePatch patch;
    auto cursor = address;
    const auto& ranges = registry().ranges;
    auto it = ranges.upper_bound(address);
    if (it != ranges.begin()) --it;
    for (; it != ranges.end(); ++it) {
        const auto base = it->first;
        const auto& range = *it->second;
        const auto finish = base + range.bytes;
        if (finish <= address) continue;
        if (base >= end) break;
        require(base <= cursor, "guest protection or unmap range has a hole");
        patch.erased.push_back(base);
        patch.extents.emplace_back(base, finish);
        const auto insert = [&](std::uint64_t first, std::uint64_t last, Range slice) {
            if (first >= last) return;
            slice.address = first;
            slice.bytes = static_cast<std::size_t>(last - first);
            patch.inserted.emplace_back(first, std::make_shared<const Range>(slice));
        };
        insert(base, std::max<std::uint64_t>(base, address), range);
        if (!remove) {
            auto updated = range;
            updated.readable = readable;
            updated.writable = writable;
            updated.gpu = gpu;
            updated.gpuWritable = gpuWritable;
            updated.backingSerial = freshBacking();
            updated.mappingSerial = updated.backingSerial;
            insert(std::max<std::uint64_t>(base, address), std::min<std::uint64_t>(finish, end), updated);
        }
        insert(std::min<std::uint64_t>(finish, end), finish, range);
        cursor = std::min<std::uint64_t>(finish, end);
    }
    require(cursor == end, "guest protection or unmap range is not registered");
    return patch;
}

struct StagedPatch {
    using Ranges = decltype(Registry::ranges);
    const RangePatch& patch;
    Ranges staged;
    explicit StagedPatch(const RangePatch& source) : patch(source) {
        for (const auto& [key, range] : patch.inserted) staged.emplace(key, range);
    }
    void apply() noexcept {
        auto& ranges = registry().ranges;
        for (const auto key : patch.erased) {
            dropListed(key);
            ranges.erase(key);
        }
        for (const auto& [key, range] : patch.inserted) dropListed(key);
        ranges.merge(staged);
    }
};

bool allocationRemains(const Range& range, const RangePatch& patch) {
    for (const auto& [key, entry] : patch.inserted) {
        if (entry->allocationAddress == range.allocationAddress) return true;
    }
    const auto& ranges = registry().ranges;
    const auto limit = range.allocationAddress + range.allocationBytes;
    for (auto it = ranges.lower_bound(range.allocationAddress); it != ranges.end() && it->first < limit; ++it) {
        if (it->second->allocationAddress != range.allocationAddress) continue;
        if (std::find(patch.erased.begin(), patch.erased.end(), it->first) == patch.erased.end()) return true;
    }
    return false;
}

}

bool GuestAllocationsKeepsRights_nid_no_patch(void*, const void* pointer, std::size_t bytes, bool readable, bool writable, bool gpu, bool gpuWritable) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    require(address != 0 && bytes != 0 && bytes <= std::numeric_limits<std::uint64_t>::max() - address, "invalid guest allocation range");
    const auto end = address + bytes;
    auto cursor = address;
    for (auto it = firstRangeTouching(address); it != registry().ranges.end() && cursor < end; ++it) {
        const auto& range = *it->second;
        if (range.address > cursor || range.readable != readable || range.writable != writable || range.gpu != gpu) return false;
        if ((gpuWritable && !range.gpuWritable) || range.HostWritable() != (writable || gpuWritable)) return false;
        cursor = range.address + range.bytes;
    }
    return cursor >= end;
}

void GuestAllocationsProtectGpu_nid_no_patch(void* mutation, const void* pointer, std::size_t bytes, bool readable, bool writable, bool gpu, bool gpuWritable, const std::function<void()>& apply) {
    GuestAllocationsRequireUnpinned_nid_postfix(mutation, pointer, bytes);
    recordChange(mutation, pointer, bytes);
    const auto patch = replaceRange(pointer, bytes, false, readable, writable, gpu, gpuWritable);
    for (const auto& [begin, end] : patch.extents) recordReplaced(mutation, begin, end);
    StagedPatch staged(patch);
    apply();
    staged.apply();
    noteMapChange(mutation);
}

void GuestAllocationsProtect_nid_postfix(void* mutation, const void* pointer, std::size_t bytes, bool readable, bool writable, bool gpu, const std::function<void()>& apply) {
    GuestAllocationsProtectGpu_nid_no_patch(mutation, pointer, bytes, readable, writable, gpu, gpu && writable, apply);
}

void GuestAllocationsUnmap_nid_postfix(void* mutation, const void* pointer, std::size_t bytes, const std::function<void(const void*, std::size_t, const void*, bool)>& apply) {
    GuestAllocationsRequireUnpinned_nid_postfix(mutation, pointer, bytes);
    recordChange(mutation, pointer, bytes);
    const auto end = reinterpret_cast<std::uintptr_t>(pointer) + bytes;
    auto cursor = reinterpret_cast<std::uintptr_t>(pointer);
    bool any = false;
    while (cursor < end) {
        const auto found = registry().ranges.upper_bound(cursor);
        const Range* containing = nullptr;
        if (found != registry().ranges.begin()) {
            const auto& candidate = *std::prev(found)->second;
            if (cursor < candidate.address + candidate.bytes) containing = &candidate;
        }
        if (containing == nullptr) {
            if (found == registry().ranges.end() || found->first >= end) break;
            cursor = found->first;
            continue;
        }
        const auto range = *containing;
        require(range.releasable, "guest image memory cannot be unmapped");
        const auto pieceEnd = std::min<std::uint64_t>(end, range.address + range.bytes);
        const auto patch = replaceRange(reinterpret_cast<const void*>(cursor), pieceEnd - cursor, true, false, false, false, false);
        const bool last = !allocationRemains(range, patch);
        for (const auto& [begin, finish] : patch.extents) recordReplaced(mutation, begin, finish);
        StagedPatch staged(patch);
        apply(reinterpret_cast<const void*>(cursor), pieceEnd - cursor, reinterpret_cast<const void*>(range.allocationAddress), last);
        staged.apply();
        noteMapChange(mutation);
        if (const auto observer = unmapObserver.load(std::memory_order_acquire)) observer(cursor, pieceEnd - cursor);
        any = true;
        cursor = pieceEnd;
    }
    require(any, "unmap address is not registered");
    if (const auto observer = unmapObserver.load(std::memory_order_acquire)) observer(reinterpret_cast<std::uintptr_t>(pointer), bytes);
}

void GuestAllocationsSetUnmapObserver_nid_postfix(void (*callback)(std::uintptr_t, std::size_t)) {
    unmapObserver.store(callback, std::memory_order_release);
}

bool GuestAllocationsUnmapObservedForTest_nid_postfix() {
    return unmapObserver.load(std::memory_order_acquire) != nullptr;
}

Lease GuestAllocationsAcquire_nid_postfix() {
    std::lock_guard lock(registry().mutex);
    if (auto shared = registry().readableLease) return Lease(std::move(shared));
    auto ranges = listReadable();
    if (registry().retiring.empty()) registry().readableLease = ranges;
    return Lease(std::move(ranges));
}

Lease GuestAllocationsAcquireMapped_nid_no_patch(const Mapped& mapped) {
    std::lock_guard lock(registry().mutex);
    auto& registered = registry().ranges;
    std::vector<decltype(registered.begin())> targets;
    targets.reserve(mapped.size());
    for (const auto& weak : mapped) {
        const auto range = weak.lock();
        if (range == nullptr || !range->HostReadable() || range->bytes == 0) continue;
        const auto found = registered.find(range->address);
        if (found != registered.end() && found->second == range) targets.push_back(found);
    }
    std::sort(targets.begin(), targets.end(), [](const auto& a, const auto& b) { return a->first < b->first; });
    Lease::Ranges ranges;
    for (const auto target : targets) {
        if (!ranges.empty() && target->first < ranges.back()->address + ranges.back()->bytes) continue;
        auto first = target;
        while (first != registered.begin()) {
            auto previous = std::prev(first);
            while (previous != registered.begin() && previous->second->bytes == 0) --previous;
            if (previous->second->bytes == 0 || !continuesRun(*previous->second, *first->second)) break;
            first = previous;
        }
        for (auto current = first;;) {
            ranges.push_back(current->second);
            auto next = std::next(current);
            while (next != registered.end() && next->second->bytes == 0) ++next;
            if (next == registered.end() || !continuesRun(*current->second, *next->second)) break;
            current = next;
        }
    }
    return Lease(std::make_shared<const RangeList>(std::move(ranges)));
}

std::vector<std::shared_ptr<const Range>> GuestAllocationsPinMapped_nid_no_patch(const Mapped& mapped) {
    std::lock_guard lock(registry().mutex);
    std::vector<std::shared_ptr<const Range>> pinned;
    pinned.reserve(mapped.size());
    for (const auto& weak : mapped)
        if (auto range = weak.lock()) pinned.push_back(std::move(range));
    return pinned;
}

Lease GuestAllocationsAcquireRegistered_nid_postfix() {
    std::lock_guard lock(registry().mutex);
    if (registry().retiring.empty()) {
        if (auto shared = registry().readableLease) return Lease(std::move(shared));
        auto ranges = listReadable();
        registry().readableLease = ranges;
        return Lease(std::move(ranges));
    }
    Lease::Ranges ranges;
    for (const auto& [address, range] : registry().ranges) {
        if (range->HostReadable() && range->bytes != 0) ranges.push_back(range);
    }
    return Lease(std::make_shared<const RangeList>(std::move(ranges)));
}

std::uint64_t GuestAllocationsRegisteredReadableEnd_nid_postfix(std::uint64_t address, std::uint64_t bytes, std::vector<Range>* pieces) {
    if (pieces != nullptr) pieces->clear();
    if (bytes == 0 || bytes > std::numeric_limits<std::uint64_t>::max() - address) return 0;
    std::lock_guard lock(registry().mutex);
    const auto& ranges = registry().ranges;
    const auto end = address + bytes;
    auto at = address;
    while (at < end) {
        const auto next = ranges.upper_bound(at);
        if (next == ranges.begin()) return 0;
        const auto& range = *std::prev(next)->second;
        if (range.bytes == 0 || !range.HostReadable() || at >= range.address + range.bytes) return 0;
        if (pieces != nullptr) pieces->push_back(range);
        at = range.address + range.bytes;
    }
    return at;
}

void GuestAllocationsLookupEach_nid_postfix(const std::uintptr_t* addresses, std::size_t count, std::shared_ptr<const Range>* ranges) {
    std::lock_guard lock(registry().mutex);
    for (std::size_t index = 0; index < count; ++index) ranges[index] = lookupLocked(addresses[index], false);
}

std::shared_ptr<const Range> GuestAllocationsLookup_nid_postfix(std::uintptr_t address, bool next) {
    std::lock_guard lock(registry().mutex);
    return lookupLocked(address, next);
}

std::uint64_t GuestAllocationsRegisteredReadableRunEnd_nid_postfix(std::uint64_t address, std::uint64_t bytes) {
    if (bytes == 0 || bytes > std::numeric_limits<std::uint64_t>::max() - address) return 0;
    std::lock_guard lock(registry().mutex);
    auto range = lookupLocked(address, false);
    if (range == nullptr || !range->HostReadable()) return 0;
    while (range->address + range->bytes < address + bytes) {
        auto next = lookupLocked(range->address + range->bytes, false);
        if (next == nullptr || !continuesRun(*range, *next)) break;
        range = std::move(next);
    }
    return range->address + range->bytes;
}

std::shared_ptr<const Range> GuestAllocationsPinReadable_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    if (bytes == 0 || bytes > std::numeric_limits<std::uintptr_t>::max() - address) return nullptr;
    std::lock_guard lock(registry().mutex);
    auto range = lookupLocked(address, false);
    if (range == nullptr || !range->HostReadable() || bytes > range->bytes - (address - range->address) || isRetiring(*range)) return nullptr;
    return range;
}

std::shared_ptr<const Range> GuestAllocationsReadablePart_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    if (bytes == 0 || bytes > std::numeric_limits<std::uintptr_t>::max() - address) return nullptr;
    std::lock_guard lock(registry().mutex);
    auto range = lookupLocked(address, false);
    if (range == nullptr || !range->HostReadable() || bytes > range->bytes - (address - range->address)) return nullptr;
    for (const auto& [begin, end] : registry().retiring) {
        if (address < end && begin < address + bytes) return nullptr;
    }
    return range;
}

bool GuestAllocationsRetiring_nid_no_patch() {
    return retiringRanges.load(std::memory_order_acquire) != 0;
}

std::uint64_t GuestAllocationsRetiringLapsesForTest_nid_no_patch() {
    return retiringLapses.load(std::memory_order_relaxed);
}

Lease GuestAllocationsAcquireAll_nid_postfix() {
    std::lock_guard lock(registry().mutex);
    if (auto shared = registry().allLease) return Lease(std::move(shared));
    Lease::Ranges every;
    every.reserve(registry().ranges.size());
    for (const auto& [address, range] : registry().ranges) {
        if (range->bytes != 0 && !isRetiring(*range)) every.push_back(range);
    }
    auto ranges = std::make_shared<const RangeList>(std::move(every));
    if (registry().retiring.empty()) registry().allLease = ranges;
    return Lease(std::move(ranges));
}

extern "C" void LockGuestAllocationRegistryForFork_nid_no_patch() {
    registry().mutex.lock();
}

static bool pinnedForForkLocked(std::uintptr_t& address, std::size_t& bytes) {
    auto& state = registry();
    state.readableLease.reset();
    state.allLease.reset();
    state.listed.clear();
    std::erase_if(state.carriedPins, [](const auto& pin) { return pin.expired(); });
    for (const auto& [base, range] : state.ranges) {
        if (range.use_count() != 1) {
            address = static_cast<std::uintptr_t>(base);
            bytes = range->bytes;
            return true;
        }
    }
    for (const auto& pin : state.carriedPins) {
        if (const auto part = pin.lock()) {
            address = static_cast<std::uintptr_t>(part->address);
            bytes = part->bytes;
            return true;
        }
    }
    return false;
}

extern "C" void QuiesceGuestAllocationsForFork_nid_no_patch() {
    constexpr unsigned GraceRounds = 4;
    unsigned grace = 0;
    for (;;) {
        std::uintptr_t address = 0;
        std::size_t bytes = 0;
        {
            std::lock_guard lock(registry().mutex);
            if (!pinnedForForkLocked(address, bytes)) return;
        }
        if (grace < GraceRounds) {
            ++grace;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        bool progressed = false;
        if (const auto waiter = pinWaiter.load(std::memory_order_acquire); waiter != nullptr)
            progressed = waiter(address, bytes);
        if (!progressed) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

extern "C" bool GuestAllocationsPinnedForFork_nid_no_patch() {
    std::uintptr_t address = 0;
    std::size_t bytes = 0;
    return pinnedForForkLocked(address, bytes);
}

extern "C" void LockGuestAllocationChangeLogForFork_nid_no_patch() {
    changeLog().mutex.lock();
}

extern "C" void UnlockGuestAllocationChangeLogAfterForkParent_nid_no_patch() {
    changeLog().mutex.unlock();
}

extern "C" void UnlockGuestAllocationRegistryAfterForkParent_nid_no_patch() {
    registry().mutex.unlock();
}

extern "C" void ResetGuestAllocationRegistryAfterForkChild_nid_no_patch() {
    retiringRanges.store(0, std::memory_order_release);
    gpuMapObserverCalls.store(0, std::memory_order_release);
    auto& log = changeLog();
    new (&log.mutex) std::mutex();
    log.retiring.clear();
    auto& state = registry();
    new (&state.mutex) std::mutex();
    state.readableLease.reset();
    state.allLease.reset();
    state.listed.clear();
    state.retiring.clear();
    state.carriedPins.clear();
}

}
