#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArenaDriverMemory.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/HostRegionIndex.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libc/include/WindowsMappings.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <exception>
#ifndef _WIN32
#include <cerrno>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/mman.h>
#endif
#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/mach_vm.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <map>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace GuestArena {
namespace {

std::atomic<void (*)()> openWriteHook{nullptr};

constexpr std::size_t WriteLogRecords = 4096;
constexpr std::size_t WriteRanges = 4;

struct WriteRecord {
    std::uint64_t serial = 0;
    bool hostWrite = false;
    std::size_t count = 0;
    std::array<std::uintptr_t, 2 * WriteRanges> ranges{};

    bool Over(std::uintptr_t begin, std::uintptr_t end) const {
        for (std::size_t index = 0; index < count; ++index) {
            if (ranges[2 * index] < end && begin < ranges[2 * index + 1]) return true;
        }
        return false;
    }
};

struct OpenWrite {
    std::uint64_t token = 0;
    std::uintptr_t address = 0;
    std::size_t bytes = 0;
    WriteRecord record;
};

struct WriteLog {
    std::mutex mutex;
    std::array<WriteRecord, WriteLogRecords> records{};
    std::vector<OpenWrite> open;
    std::uint64_t tokens = 0;
};

WriteLog& writeLog() {
    static WriteLog log;
    return log;
}

bool writesRanged() {
    static const bool ranged = std::getenv("APS5_DIGEST_EPOCH_MEMO") != nullptr || std::getenv("APS5_VERIFY_DIGEST_EPOCH_MEMO") != nullptr;
    return ranged;
}

std::atomic<std::uint64_t> writeSerial{0};
std::atomic<bool> writeLogLost{false};
std::atomic<std::uint64_t> hostWriteNotes{0};
std::atomic<std::uint64_t> hostWritesAnywhere{0};
std::atomic<std::uint64_t> aliasedNotes{0};
std::atomic<std::uint64_t> reusedListings{0};

#ifdef _WIN32
constexpr std::size_t ListedRanges = 64;

std::size_t joinClosestRanges(std::array<std::uintptr_t, 2 * ListedRanges>& listed, std::size_t count) {
    std::array<std::pair<std::uintptr_t, std::uintptr_t>, ListedRanges> ranges;
    for (std::size_t index = 0; index < count; ++index) ranges[index] = {listed[2 * index], listed[2 * index + 1]};
    std::sort(ranges.begin(), ranges.begin() + static_cast<std::ptrdiff_t>(count));
    while (count > WriteRanges) {
        std::size_t closest = 0;
        auto smallest = std::numeric_limits<std::uintptr_t>::max();
        for (std::size_t index = 0; index + 1 < count; ++index) {
            const auto gap = ranges[index + 1].first > ranges[index].second ? ranges[index + 1].first - ranges[index].second : 0;
            if (gap >= smallest) continue;
            smallest = gap;
            closest = index;
        }
        ranges[closest].second = std::max(ranges[closest].second, ranges[closest + 1].second);
        const auto joined = ranges.begin() + static_cast<std::ptrdiff_t>(closest) + 1;
        std::copy(joined + 1, ranges.begin() + static_cast<std::ptrdiff_t>(count), joined);
        --count;
    }
    for (std::size_t index = 0; index < count; ++index) {
        listed[2 * index] = ranges[index].first;
        listed[2 * index + 1] = ranges[index].second;
    }
    return count;
}

constexpr std::size_t KeptListings = 1024;
constexpr std::size_t KeptListingBytes = 0x10000;

struct KeptListing {
    std::uint64_t aliasSerial = 0;
    std::uintptr_t address = 0;
    std::size_t bytes = 0;
    WriteRecord record;
};

struct KeptListingsStorage;

KeptListing* keptListing(std::uintptr_t address, std::size_t bytes) noexcept {
    const auto lastError = GetLastError();
    KeptListing* found = nullptr;
    try {
        const auto mixed = (static_cast<std::uint64_t>(address >> 8) ^ (static_cast<std::uint64_t>(bytes) << 20)) * 0x9e3779b97f4a7c15ull;
        found = &HostThreadLocal<std::array<KeptListing, KeptListings>, KeptListingsStorage>()[(mixed >> 32) % KeptListings];
    } catch (...) {
    }
    SetLastError(lastError);
    return found;
}
#endif

WriteRecord rangedRecord(std::uintptr_t address, std::size_t bytes, bool hostWrite) {
    WriteRecord record{0, hostWrite};
    if (bytes > std::numeric_limits<std::uintptr_t>::max() - address) return record;
#ifdef _WIN32
    auto& mappings = WindowsMappings::Get();
    const auto serial = mappings.AliasSerial();
    auto* const kept = bytes >= KeptListingBytes ? keptListing(address, bytes) : nullptr;
    if (kept != nullptr && kept->aliasSerial == serial && kept->address == address && kept->bytes == bytes) {
        record = kept->record;
        record.hostWrite = hostWrite;
        reusedListings.fetch_add(1, std::memory_order_relaxed);
        return record;
    }
    std::array<std::uintptr_t, 2 * ListedRanges> listed;
    std::size_t count = 0;
    if (mappings.AliasRanges(address, bytes, listed.data(), ListedRanges, &count)) {
        if (count > WriteRanges) count = joinClosestRanges(listed, count);
        std::copy_n(listed.begin(), 2 * count, record.ranges.begin());
        record.count = count;
    }
    if (kept != nullptr) *kept = {serial, address, bytes, record};
#endif
    return record;
}

WriteRecord loggedRecord(std::uintptr_t address, std::size_t bytes, bool hostWrite) {
    const auto record = rangedRecord(address, bytes, hostWrite);
    if (record.count > 1) aliasedNotes.fetch_add(1, std::memory_order_relaxed);
    if (!hostWrite) return record;
    hostWriteNotes.fetch_add(1, std::memory_order_relaxed);
    if (record.count == 0) hostWritesAnywhere.fetch_add(1, std::memory_order_relaxed);
    return record;
}

void appendWrite(WriteRecord record) {
    auto& log = writeLog();
    record.serial = writeSerial.load(std::memory_order_relaxed) + 1;
    log.records[record.serial % WriteLogRecords] = record;
    writeSerial.store(record.serial, std::memory_order_release);
}

std::atomic<void (*)(std::uintptr_t, std::size_t)> hostReadHook{nullptr};

#ifdef _WIN32
std::atomic<std::uint64_t> commitGeneration{1};
std::atomic<std::uint64_t> commitsInFlight{0};
std::atomic<void (*)(std::uintptr_t, std::size_t, std::uint64_t)> privateMappingObserver{nullptr};
#endif
std::atomic<void (*)(std::uintptr_t, std::size_t)> accessObserver{nullptr};

void noteAccess(const void* pointer, std::size_t bytes) {
    if (const auto callback = accessObserver.load(std::memory_order_acquire)) callback(reinterpret_cast<std::uintptr_t>(pointer), bytes);
}

constexpr std::uintptr_t GuestArenaOffset = GuestArena::GuestAddressOffset;
constexpr std::uintptr_t DefaultAllocationStart = 0x0000000200000000ull + GuestArenaOffset;
#ifdef __APPLE__
constexpr std::uintptr_t ArenaStart = DefaultAllocationStart;
#else
constexpr std::uintptr_t ArenaStart = GuestArenaOffset == 0 ? 0x10000ull : DefaultAllocationStart;
#endif
constexpr std::uintptr_t SystemReservedStart = 0x00000007FFFFC000ull + GuestArenaOffset;
constexpr std::uintptr_t SystemReservedEnd = 0x0000001000000000ull + GuestArenaOffset;
constexpr std::uintptr_t ApplicationAreaEnd = 0x000000FC00000000ull + GuestArenaOffset;

#ifdef __EMSCRIPTEN__
constexpr std::size_t EmscriptenArenaAlignment = std::size_t{1} << 32;
constexpr std::size_t EmscriptenArenaBytes = std::size_t{8} << 30;
#endif

std::uintptr_t alignUp(std::uintptr_t value, std::size_t alignment) {
    return (value + alignment - 1) & ~(static_cast<std::uintptr_t>(alignment) - 1);
}

bool Within(std::uintptr_t base, std::uintptr_t end, const void* pointer, std::size_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return base != 0 && address >= base && bytes <= end - base && address - base <= (end - base) - bytes;
}

thread_local unsigned mapperAccessDepth = 0;

class Arena {
public:
    static bool OverlapsSystemReserved(std::uintptr_t start, std::size_t bytes) {
        return start < SystemReservedEnd && (start >= SystemReservedStart || SystemReservedStart - start < bytes);
    }

    static Arena& Get() {
        static auto* arena = new Arena;
        return *arena;
    }

    bool Available() const {
        return _base != 0;
    }

    bool Contains(const void* pointer, std::size_t bytes) const {
        return Within(_base, _end, pointer, bytes) || InMapperWindow(pointer, bytes);
    }

    bool InUserWindow(const void* pointer, std::size_t bytes) const {
        return Within(_base, _end, pointer, bytes);
    }

    bool InMapperWindow(const void* pointer, std::size_t bytes) const {
        return Within(_mapperBase, _mapperEnd, pointer, bytes);
    }

    static bool OverlapsMapperWindow(const void* pointer, std::size_t bytes) {
        const auto address = reinterpret_cast<std::uintptr_t>(pointer);
        if (bytes > std::numeric_limits<std::uintptr_t>::max() - address || address >= MapperWindowStart + MapperWindowBytes) return false;
        return bytes > MapperWindowStart - std::min(address, MapperWindowStart);
    }

    std::uintptr_t MapperBase() const { return _mapperBase; }
    std::size_t MapperSize() const { return _mapperEnd - _mapperBase; }
    int MapperError() const { return _mapperError; }

    void* Allocate(std::size_t bytes, std::size_t alignment) {
        return AllocateAtOrAbove(0, bytes, alignment);
    }

    void* AllocateAtOrAbove(std::uintptr_t hint, std::size_t bytes, std::size_t alignment) {
        RequireAllocatable(alignment);
        std::lock_guard lock(_lock);
        if (hint >= _end) throw std::runtime_error("mapping address hint is above the guest address space arena");
        return Claim(FindAtOrAbove(hint, bytes, alignment), bytes);
    }

    void* AllocateFromHint(std::uintptr_t hint, std::size_t bytes, std::size_t alignment) {
        RequireAllocatable(alignment);
        std::lock_guard lock(_lock);
        auto candidate = hint >= _end ? 0 : InsideSealedRegion(hint) ? HighestFreeLocked(bytes, alignment, hint) : FindAtOrAbove(hint, bytes, alignment);
        if (candidate == 0 && hint > _base) candidate = FindAtOrAbove(hint < DefaultAllocationStart ? _base : DefaultAllocationStart, bytes, alignment);
        return Claim(candidate, bytes);
    }

    std::uintptr_t HighestFree(std::size_t bytes, std::size_t alignment) {
        if (_base == 0) throw std::runtime_error("guest address space arena is unavailable");
        if (bytes == 0 || alignment == 0 || (alignment & (alignment - 1)) != 0) throw std::invalid_argument("invalid guest arena window");
        std::lock_guard lock(_lock);
        return HighestFreeLocked(bytes, alignment, _base);
    }

    bool InsideSealedRegion(std::uintptr_t address) const {
        if (address >= SystemReservedStart && address < SystemReservedEnd) return false;
        return std::any_of(_sealedRegions.begin(), _sealedRegions.end(), [&](const auto& region) { return address >= region.first && address < region.second; });
    }

    std::uintptr_t HighestFreeLocked(std::size_t bytes, std::size_t alignment, std::uintptr_t floor) const {
        auto limit = _end;
        while (limit >= floor && bytes <= limit - floor) {
            const auto candidate = (limit - bytes) & ~(alignment - 1);
            if (candidate < floor) break;
            if (OverlapsSystemReserved(candidate, bytes)) {
                limit = SystemReservedStart;
                continue;
            }
            const auto next = _used.lower_bound(candidate + bytes);
            if (next == _used.begin() || std::prev(next)->second <= candidate) return candidate;
            limit = std::prev(next)->first;
        }
        return 0;
    }

    bool NextUsed(std::uintptr_t address, std::uintptr_t* start, std::uintptr_t* end) {
        std::lock_guard lock(_lock);
        auto it = _used.upper_bound(address);
        if (it != _used.begin() && std::prev(it)->second > address) --it;
        if (it == _used.end()) return false;
        *start = it->first;
        *end = it->second;
        return true;
    }

    bool MarkUsedForCommit(const void* pointer, std::size_t bytes) {
        std::lock_guard lock(_lock);
        const auto start = reinterpret_cast<std::uintptr_t>(pointer);
        const auto end = start + bytes;
        const auto exact = _used.find(start);
        if (exact != _used.end() && exact->second >= end) return false;
        const auto next = _used.lower_bound(start);
        if ((next != _used.end() && next->first < end) || (next != _used.begin() && std::prev(next)->second > start)) {
            char message[160];
            std::snprintf(message, sizeof(message), "guest arena commit 0x%llx+0x%zx overlaps a used range", static_cast<unsigned long long>(start), bytes);
            throw std::runtime_error(message);
        }
        _used.emplace(start, end);
        return true;
    }

    void MarkUsed(const void* pointer, std::size_t bytes) {
        std::lock_guard lock(_lock);
        const auto start = reinterpret_cast<std::uintptr_t>(pointer);
        if (OverlapsSystemReserved(start, bytes)) {
            char message[160];
            std::snprintf(message, sizeof(message), "fixed guest mapping 0x%llx+0x%zx overlaps the system reserved range", static_cast<unsigned long long>(start), bytes);
            throw std::runtime_error(message);
        }
        const auto next = _used.lower_bound(start);
        if ((next != _used.end() && next->first < start + bytes) || (next != _used.begin() && std::prev(next)->second > start)) {
            char message[160];
            std::snprintf(message, sizeof(message), "fixed guest mapping 0x%llx+0x%zx overlaps %s", static_cast<unsigned long long>(start), bytes, OverlapsHostRegion(start, bytes) ? "a host region in the guest arena" : "a guest arena range");
            throw std::runtime_error(message);
        }
        _used.emplace(start, start + bytes);
    }

    void Release(const void* pointer, std::size_t bytes) {
        std::lock_guard lock(_lock);
        const auto start = reinterpret_cast<std::uintptr_t>(pointer);
        const auto end = start + bytes;
#ifdef __EMSCRIPTEN__
        NoteDirtyLocked(start, end);
#endif
        _occupiedPrefixEnd = std::min(_occupiedPrefixEnd, std::max(_base, start));
        _occupiedDefaultPrefixEnd = std::min(_occupiedDefaultPrefixEnd, std::max(DefaultAllocationStart, start));
        auto it = _used.upper_bound(start);
        if (it != _used.begin()) --it;
        while (it != _used.end() && it->first < end) {
            const auto rangeStart = it->first;
            const auto rangeEnd = it->second;
            if (rangeEnd <= start) {
                ++it;
                continue;
            }
            it = _used.erase(it);
            if (rangeStart < start) _used.emplace(rangeStart, start);
            if (rangeEnd > end) _used.emplace(end, rangeEnd);
        }
        for (const auto& [holeStart, holeEnd] : _holes) {
            if (holeStart < end && start < holeEnd) _used.emplace(holeStart, holeEnd);
        }
    }

private:
    static std::vector<std::pair<std::uintptr_t, std::uintptr_t>> MergeOverlapping(std::vector<std::pair<std::uintptr_t, std::uintptr_t>> ranges) {
        std::sort(ranges.begin(), ranges.end());
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> merged;
        for (const auto& range : ranges) {
            if (!merged.empty() && range.first <= merged.back().second) merged.back().second = std::max(merged.back().second, range.second);
            else merged.push_back(range);
        }
        return merged;
    }

    Arena() {
#if defined(__EMSCRIPTEN__)
        void* const region = std::aligned_alloc(EmscriptenArenaAlignment, EmscriptenArenaBytes);
        if (region == nullptr) throw std::runtime_error("guest arena: cannot reserve the guest range in WebAssembly memory");
        _base = reinterpret_cast<std::uintptr_t>(region);
        _end = _base + EmscriptenArenaBytes;
#elif defined(__linux__) || defined(__APPLE__)
        SeedHostUsedRanges();
#elif defined(_WIN32)
        _writeWatched = std::getenv("APS5_NO_WRITE_WATCH") == nullptr;
        SYSTEM_INFO system{};
        GetSystemInfo(&system);
        const std::uintptr_t granularity = system.dwAllocationGranularity;
        const std::uintptr_t end = ApplicationAreaEnd;
        std::uint32_t retries = 0;
        for (std::uintptr_t cursor = ArenaStart; cursor < end;) {
            MEMORY_BASIC_INFORMATION info{};
            if (VirtualQuery(reinterpret_cast<const void*>(cursor), &info, sizeof(info)) == 0) throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "query the guest arena range");
            const auto regionEnd = std::min(end, reinterpret_cast<std::uintptr_t>(info.BaseAddress) + info.RegionSize);
            const auto first = info.State == MEM_FREE ? std::min(regionEnd, alignUp(cursor, granularity)) : regionEnd;
            const auto last = std::max(first, regionEnd & ~(granularity - 1));
            if (first < last && WindowsMappings::Get().Reserve(reinterpret_cast<void*>(first), last - first) == nullptr) {
                const auto error = GetLastError();
                if (error == ERROR_INVALID_ADDRESS && ++retries < 64u) continue;
                throw std::system_error(static_cast<int>(error), std::system_category(), "reserve the guest arena range");
            }
            retries = 0;
            if (cursor < first) _holes.emplace_back(cursor, first);
            if (last < regionEnd) _holes.emplace_back(last, regionEnd);
            cursor = regionEnd;
        }
        _hostRegions = _holes;
        if (std::getenv("APS5_NO_HOST_REGION_INDEX") == nullptr) _hostIndex.Build(_hostRegions);
        _holes.emplace_back(GuestArena::AgcDriverMemoryAddress, GuestArena::AgcDriverMemoryAddress + GuestArena::AgcDriverMemoryBytes);
        _holes = MergeOverlapping(std::move(_holes));
        for (const auto& [holeStart, holeEnd] : _holes) _used.emplace(holeStart, holeEnd);
        _base = ArenaStart;
        _end = end;
        const bool mapperReserved = WindowsMappings::Get().Reserve(reinterpret_cast<void*>(MapperWindowStart), MapperWindowBytes) != nullptr;
        RecordMapperWindow(mapperReserved, mapperReserved ? 0 : static_cast<int>(GetLastError()));
#endif
    }

    void RecordMapperWindow(bool reserved, int error) {
        _mapperError = error;
        if (!reserved) return;
        _mapperBase = MapperWindowStart;
        _mapperEnd = MapperWindowStart + MapperWindowBytes;
    }

#if defined(__linux__)
    static std::vector<std::pair<std::uintptr_t, std::uintptr_t>> HostMappings() {
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> mappings;
        std::ifstream maps("/proc/self/maps");
        if (!maps.is_open()) throw std::runtime_error("guest arena: cannot open /proc/self/maps");
        std::string line;
        while (std::getline(maps, line)) {
            std::istringstream fields(line);
            std::uintptr_t begin = 0, end = 0;
            char dash = 0;
            if (!(fields >> std::hex >> begin >> dash >> end) || dash != '-' || end <= begin) throw std::runtime_error("guest arena: malformed /proc/self/maps line: " + line);
            mappings.emplace_back(begin, end);
        }
        return mappings;
    }

    static int ReserveNoReplace(std::uintptr_t address, std::size_t bytes) {
        void* const wanted = reinterpret_cast<void*>(address);
        void* const placed = mmap(wanted, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
        if (placed == wanted) return 0;
        if (placed == MAP_FAILED) return errno;
        munmap(placed, bytes);
        return EINVAL;
    }
#elif defined(__APPLE__)
    static std::vector<std::pair<std::uintptr_t, std::uintptr_t>> HostMappings(std::vector<std::pair<std::uintptr_t, std::uintptr_t>>* sealed = nullptr) {
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> mappings;
        mach_vm_address_t address = ArenaStart;
        while (address < ApplicationAreaEnd) {
            mach_vm_size_t size = 0;
            vm_region_basic_info_data_64_t info{};
            mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
            mach_port_t object = MACH_PORT_NULL;
            const kern_return_t result = mach_vm_region(mach_task_self(), &address, &size, VM_REGION_BASIC_INFO_64, reinterpret_cast<vm_region_info_t>(&info), &count, &object);
            if (result == KERN_INVALID_ADDRESS) break;
            if (result != KERN_SUCCESS) throw std::runtime_error("guest arena: mach_vm_region failed");
            mappings.emplace_back(static_cast<std::uintptr_t>(address), static_cast<std::uintptr_t>(address + size));
            if (sealed != nullptr && info.max_protection == VM_PROT_NONE) sealed->push_back(mappings.back());
            address += size;
        }
        return mappings;
    }

    static int ReserveNoReplace(std::uintptr_t address, std::size_t bytes) {
        mach_vm_address_t wanted = address;
        const kern_return_t result = mach_vm_map(mach_task_self(), &wanted, bytes, 0, VM_FLAGS_FIXED, MEMORY_OBJECT_NULL, 0, FALSE, VM_PROT_NONE, VM_PROT_ALL, VM_INHERIT_DEFAULT);
        if (result == KERN_SUCCESS) return 0;
        return result == KERN_NO_SPACE ? EEXIST : ENOMEM;
    }
#endif

#if defined(__linux__) || defined(__APPLE__)
    void SeedHostUsedRanges() {
#ifdef __APPLE__
        for (const auto& [begin, end] : HostMappings(&_sealedRegions)) {
#else
        for (const auto& [begin, end] : HostMappings()) {
#endif
            if (end <= ArenaStart || begin >= ApplicationAreaEnd) continue;
            const auto first = std::max(begin, ArenaStart);
            const auto last = std::min(end, ApplicationAreaEnd);
            _used.emplace(first, last);
            _hostRegions.emplace_back(first, last);
        }
        _used.emplace(SystemReservedStart, SystemReservedEnd);
        _hostRegions.emplace_back(SystemReservedStart, SystemReservedEnd);
        ReserveFreeRanges();
        _base = ArenaStart;
        _end = ApplicationAreaEnd;
        const int mapperError = ReserveNoReplace(MapperWindowStart, MapperWindowBytes);
        RecordMapperWindow(mapperError == 0, mapperError);
    }

    static void TryReserve(std::vector<std::pair<std::uintptr_t, std::uintptr_t>>& occupied, std::uintptr_t from, std::uintptr_t to) {
        constexpr std::uintptr_t kChunk = 1ULL << 30;
        for (std::uintptr_t cursor = from; cursor < to; cursor += kChunk) {
            const auto end = std::min(cursor + kChunk, to);
            const int failed = ReserveNoReplace(cursor, end - cursor);
            if (failed == 0) continue;
            if (failed != EEXIST) {
                if (cursor < DefaultAllocationStart && (failed == EACCES || failed == EPERM)) {
                    occupied.emplace_back(cursor, end);
                    continue;
                }
                char message[128];
                std::snprintf(message, sizeof(message), "guest arena: cannot reserve 0x%llx+0x%llx",
                    static_cast<unsigned long long>(cursor), static_cast<unsigned long long>(end - cursor));
                throw std::system_error(failed, std::system_category(), message);
            }
            occupied.emplace_back(cursor, end);
        }
    }

    void ReserveFreeRanges() {
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> occupied;
        std::uintptr_t cursor = ArenaStart;
        for (const auto& [usedStart, usedEnd] : _used) {
            if (usedStart > ApplicationAreaEnd) break;
            if (usedStart > cursor) TryReserve(occupied, cursor, std::min(usedStart, ApplicationAreaEnd));
            if (usedEnd > cursor) cursor = usedEnd;
            if (cursor >= ApplicationAreaEnd) break;
        }
        if (cursor < ApplicationAreaEnd) TryReserve(occupied, cursor, ApplicationAreaEnd);
        for (const auto& [from, to] : occupied) {
            _used.emplace(from, to);
            _hostRegions.emplace_back(from, to);
        }
    }
#endif

#ifdef __EMSCRIPTEN__
    void NoteDirtyLocked(std::uintptr_t start, std::uintptr_t end) {
        auto it = _dirty.upper_bound(start);
        if (it != _dirty.begin() && std::prev(it)->second >= start) --it;
        while (it != _dirty.end() && it->first <= end) {
            start = std::min(start, it->first);
            end = std::max(end, it->second);
            it = _dirty.erase(it);
        }
        _dirty.emplace(start, end);
    }

public:
    void NoteDirty(const void* pointer, std::size_t bytes) {
        std::lock_guard lock(_lock);
        const auto start = reinterpret_cast<std::uintptr_t>(pointer);
        NoteDirtyLocked(start, start + bytes);
    }

    void ZeroDirty(void* pointer, std::size_t bytes) {
        std::lock_guard lock(_lock);
        const auto start = reinterpret_cast<std::uintptr_t>(pointer);
        const auto end = start + bytes;
        auto it = _dirty.upper_bound(start);
        if (it != _dirty.begin() && std::prev(it)->second > start) --it;
        while (it != _dirty.end() && it->first < end) {
            const auto [dirtyStart, dirtyEnd] = *it;
            const auto first = std::max(dirtyStart, start);
            const auto last = std::min(dirtyEnd, end);
            std::memset(reinterpret_cast<void*>(first), 0, last - first);
            it = _dirty.erase(it);
            if (dirtyStart < first) _dirty.emplace(dirtyStart, first);
            if (dirtyEnd > last) it = _dirty.emplace(last, dirtyEnd).first;
        }
    }

private:
    std::map<std::uintptr_t, std::uintptr_t> _dirty;
#endif

    std::mutex _lock;
    std::map<std::uintptr_t, std::uintptr_t> _used;
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> _holes;
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> _hostRegions;
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> _sealedRegions;
    HostRegionIndex _hostIndex;
    void RequireAllocatable(std::size_t alignment) const {
        if (_base == 0) throw std::runtime_error("guest address space arena is unavailable");
        if (alignment == 0 || (alignment & (alignment - 1)) != 0) throw std::invalid_argument("invalid guest arena alignment");
    }

    std::uintptr_t FindAtOrAbove(std::uintptr_t hint, std::size_t bytes, std::size_t alignment) {
        const auto first = hint == 0 ? DefaultAllocationStart : std::max(_base, hint);
        const bool reservedHint = hint >= SystemReservedStart && hint < SystemReservedEnd;
        auto& prefixEnd = first >= DefaultAllocationStart ? _occupiedDefaultPrefixEnd : _occupiedPrefixEnd;
        std::uintptr_t candidate = alignUp(bytes == 0 ? first : std::max(prefixEnd, first), alignment);
        for (;;) {
            auto it = _used.upper_bound(candidate);
            if (it != _used.begin() && std::prev(it)->second > candidate) --it;
            for (; it != _used.end(); ++it) {
                const auto& [start, end] = *it;
                if (candidate <= _end && bytes <= _end - candidate && candidate + bytes <= start) break;
                if (start <= prefixEnd) prefixEnd = std::max(prefixEnd, end);
                candidate = std::max(candidate, alignUp(end, alignment));
            }
            if (reservedHint || !OverlapsSystemReserved(candidate, bytes)) break;
            candidate = alignUp(SystemReservedEnd, alignment);
        }
        if (candidate > _end || bytes > _end - candidate) return 0;
        return candidate;
    }

    void* Claim(std::uintptr_t candidate, std::size_t bytes) {
        if (candidate == 0) throw std::runtime_error("guest address space arena exhausted");
        _used.emplace(candidate, candidate + bytes);
        return reinterpret_cast<void*>(candidate);
    }

    std::uintptr_t _base = 0;
    std::uintptr_t _end = 0;
    std::uintptr_t _mapperBase = 0;
    std::uintptr_t _mapperEnd = 0;
    int _mapperError = 0;
    std::uintptr_t _occupiedPrefixEnd = ArenaStart;
    std::uintptr_t _occupiedDefaultPrefixEnd = DefaultAllocationStart;
    bool _writeWatched = false;

public:
    std::uintptr_t Base() const { return _base; }
    std::size_t Size() const { return _end - _base; }
    bool WriteWatched() const { return _writeWatched; }
    bool OverlapsHostRegion(std::uintptr_t start, std::size_t bytes) const {
        return _hostIndex.Overlaps(_hostRegions, start, bytes);
    }
    const std::vector<std::pair<std::uintptr_t, std::uintptr_t>>& HostRegions() const { return _hostRegions; }
    bool HostRegionIndexActive() const { return _hostIndex.Active(); }

#ifndef _WIN32
    void ReleaseHostRegion(const void* pointer, std::size_t bytes) {
#ifdef __EMSCRIPTEN__
        throw std::runtime_error("guest arena: host region release is unsupported in WebAssembly");
#else
        Release(pointer, bytes);
        std::lock_guard lock(_lock);
        const auto start = reinterpret_cast<std::uintptr_t>(pointer);
        const auto end = start + bytes;
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> kept;
        for (const auto& [regionStart, regionEnd] : _hostRegions) {
            if (regionEnd <= start || regionStart >= end) {
                kept.emplace_back(regionStart, regionEnd);
                continue;
            }
            if (regionStart < start) kept.emplace_back(regionStart, start);
            if (regionEnd > end) kept.emplace_back(end, regionEnd);
        }
        _hostRegions = std::move(kept);
        static_cast<void>(ReserveNoReplace(start, bytes));
#endif
    }
#endif
};

const bool g_reserved = (Arena::Get(), true);

}

bool GuestArenaAvailable_nid_postfix() {
    return Arena::Get().Available();
}

bool GuestArenaContains_nid_postfix(const void* pointer, std::size_t bytes) {
    return Arena::Get().Contains(pointer, bytes);
}

void* GuestArenaAllocate_nid_postfix(std::size_t bytes, std::size_t alignment) {
    return Arena::Get().Allocate(bytes, alignment);
}

void* GuestArenaAllocateAtOrAbove_nid_postfix(std::uintptr_t hint, std::size_t bytes, std::size_t alignment) {
    return Arena::Get().AllocateAtOrAbove(hint, bytes, alignment);
}

void* GuestArenaAllocateFromHint_nid_postfix(std::uintptr_t hint, std::size_t bytes, std::size_t alignment) {
    return Arena::Get().AllocateFromHint(hint, bytes, alignment);
}

std::uintptr_t GuestArenaHighestFree_nid_no_patch(std::size_t bytes, std::size_t alignment) {
    return Arena::Get().HighestFree(bytes, alignment);
}

bool GuestArenaNextUsed_nid_no_patch(std::uintptr_t address, std::uintptr_t* start, std::uintptr_t* end) {
    return Arena::Get().NextUsed(address, start, end);
}

bool GuestArenaOverlapsSystemReserved_nid_no_patch(std::uintptr_t start, std::size_t bytes) {
    return Arena::OverlapsSystemReserved(start, bytes);
}

void GuestArenaMarkUsed_nid_postfix(const void* pointer, std::size_t bytes) {
    Arena::Get().MarkUsed(pointer, bytes);
}

void GuestArenaRelease_nid_postfix(const void* pointer, std::size_t bytes) {
    Arena::Get().Release(pointer, bytes);
}

void GuestArenaRange_nid_postfix(std::uintptr_t* base, std::size_t* bytes) {
    *base = Arena::Get().Base();
    *bytes = Arena::Get().Size();
}

void GuestArenaMapperWindow_nid_no_patch(std::uintptr_t* base, std::size_t* bytes, int* error) {
    *base = Arena::Get().MapperBase();
    *bytes = Arena::Get().MapperSize();
    *error = Arena::Get().MapperError();
}

bool GuestArenaMapperOnly_nid_no_patch(const void* pointer, std::size_t bytes) {
    return mapperAccessDepth == 0 && Arena::OverlapsMapperWindow(pointer, bytes);
}

void GuestArenaBeginMapperAccess_nid_no_patch() {
    ++mapperAccessDepth;
}

void GuestArenaEndMapperAccess_nid_no_patch() {
    --mapperAccessDepth;
}

void GuestArenaRequireMapperAccess_nid_no_patch(const void* pointer, std::size_t bytes) {
    if (!GuestArenaMapperOnly_nid_no_patch(pointer, bytes)) return;
    char message[160];
    std::snprintf(message, sizeof(message), "a title's fixed mapping 0x%llx+0x%zx inside the AMM virtual address range", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(pointer)), bytes);
    NotImplemented_nid_no_patch(message);
}

bool GuestArenaFixedTarget_nid_no_patch(const void* pointer, std::size_t bytes) {
    GuestArenaRequireMapperAccess_nid_no_patch(pointer, bytes);
    const auto& arena = Arena::Get();
    return arena.InUserWindow(pointer, bytes) || (mapperAccessDepth != 0 && arena.InMapperWindow(pointer, bytes));
}

namespace {

std::invalid_argument OutsideArena(const char* operation, const void* pointer, std::size_t bytes) {
    char message[128];
    std::snprintf(message, sizeof(message), "%s 0x%llx+0x%zx outside the guest arena", operation, static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(pointer)), bytes);
    return std::invalid_argument(message);
}

}

#ifdef _WIN32
extern "C" {
int GuardedCopy(std::uintptr_t source, void* destination, std::size_t bytes);
int GuardedCompare(std::uintptr_t source, const void* expected, std::size_t bytes);
int GuardedCopyAvx2(std::uintptr_t source, void* destination, std::size_t bytes);
int GuardedCompareAvx2(std::uintptr_t source, const void* expected, std::size_t bytes);
extern const char GuardedCopyAvx2Load[];
extern const char GuardedCopyAvx2HighLoad[];
extern const char GuardedCompareAvx2Load[];
extern const char GuardedCompareAvx2HighLoad[];
extern const char GuardedCopyWideLoad[];
extern const char GuardedCopyByteLoad[];
extern const char GuardedCompareWideLoad[];
extern const char GuardedCompareByteLoad[];
extern const char GuardedReadFailed[];
extern const char GuardedReadFailedAvx2[];
int GuardedDigestStripes(std::uintptr_t source, std::uint64_t* lanes, std::size_t bytes);
extern const char GuardedDigestLoads[];
extern const char GuardedDigestLoadsEnd[];
int GuardedStore(std::uintptr_t destination, const void* source, std::size_t bytes);
extern const char GuardedStoreWideStore[];
extern const char GuardedStoreByteStore[];
extern const char GuardedWriteFailed[];
}

asm(".text\n"
    ".seh_proc GuardedCopy\n"
    "GuardedCopy:\n"
    ".seh_endprologue\n"
    "    leaq (%rcx,%r8), %r9\n"
    "    subq %rcx, %rdx\n"
    "    jmp 2f\n"
    "GuardedCopyWideLoad:\n"
    "1:  movdqu (%rcx), %xmm0\n"
    "    movdqu %xmm0, (%rcx,%rdx)\n"
    "    addq $16, %rcx\n"
    "GuardedCopyTail:\n"
    "2:  leaq 16(%rcx), %rax\n"
    "    cmpq %r9, %rax\n"
    "    jbe 1b\n"
    "    jmp 4f\n"
    "GuardedCopyByteLoad:\n"
    "3:  movzbl (%rcx), %eax\n"
    "    movb %al, (%rcx,%rdx)\n"
    "    incq %rcx\n"
    "4:  cmpq %r9, %rcx\n"
    "    jb 3b\n"
    "    xorl %eax, %eax\n"
    "    ret\n"
    ".seh_endproc\n"
    ".seh_proc GuardedCompare\n"
    "GuardedCompare:\n"
    ".seh_endprologue\n"
    "    leaq (%rcx,%r8), %r9\n"
    "    subq %rcx, %rdx\n"
    "    jmp 2f\n"
    "GuardedCompareWideLoad:\n"
    "1:  movdqu (%rcx), %xmm0\n"
    "    movdqu (%rcx,%rdx), %xmm1\n"
    "    pcmpeqb %xmm1, %xmm0\n"
    "    pmovmskb %xmm0, %eax\n"
    "    cmpl $0xffff, %eax\n"
    "    jne 5f\n"
    "    addq $16, %rcx\n"
    "GuardedCompareTail:\n"
    "2:  leaq 16(%rcx), %rax\n"
    "    cmpq %r9, %rax\n"
    "    jbe 1b\n"
    "    jmp 4f\n"
    "GuardedCompareByteLoad:\n"
    "3:  movzbl (%rcx), %eax\n"
    "    cmpb (%rcx,%rdx), %al\n"
    "    jne 5f\n"
    "    incq %rcx\n"
    "4:  cmpq %r9, %rcx\n"
    "    jb 3b\n"
    "    xorl %eax, %eax\n"
    "    ret\n"
    "5:  movl $1, %eax\n"
    "    ret\n"
    "GuardedReadFailed:\n"
    "    movl $-1, %eax\n"
    "    ret\n"
    ".seh_endproc\n"
    ".seh_proc GuardedCopyAvx2\n"
    "GuardedCopyAvx2:\n"
    ".seh_endprologue\n"
    "    leaq (%rcx,%r8), %r9\n"
    "    subq %rcx, %rdx\n"
    "    jmp 2f\n"
    "GuardedCopyAvx2Load:\n"
    "1:  vmovdqu (%rcx), %ymm0\n"
    "GuardedCopyAvx2HighLoad:\n"
    "    vmovdqu 32(%rcx), %ymm1\n"
    "    vmovdqu %ymm0, (%rcx,%rdx)\n"
    "    vmovdqu %ymm1, 32(%rcx,%rdx)\n"
    "    addq $64, %rcx\n"
    "2:  leaq 64(%rcx), %rax\n"
    "    cmpq %r9, %rax\n"
    "    jbe 1b\n"
    "    vzeroupper\n"
    "    jmp GuardedCopyTail\n"
    ".seh_endproc\n"
    ".seh_proc GuardedCompareAvx2\n"
    "GuardedCompareAvx2:\n"
    ".seh_endprologue\n"
    "    leaq (%rcx,%r8), %r9\n"
    "    subq %rcx, %rdx\n"
    "    jmp 2f\n"
    "GuardedCompareAvx2Load:\n"
    "1:  vmovdqu (%rcx), %ymm0\n"
    "GuardedCompareAvx2HighLoad:\n"
    "    vmovdqu 32(%rcx), %ymm1\n"
    "    vpcmpeqb (%rcx,%rdx), %ymm0, %ymm0\n"
    "    vpcmpeqb 32(%rcx,%rdx), %ymm1, %ymm1\n"
    "    vpand %ymm1, %ymm0, %ymm0\n"
    "    vpmovmskb %ymm0, %eax\n"
    "    cmpl $-1, %eax\n"
    "    jne 3f\n"
    "    addq $64, %rcx\n"
    "2:  leaq 64(%rcx), %rax\n"
    "    cmpq %r9, %rax\n"
    "    jbe 1b\n"
    "    vzeroupper\n"
    "    jmp GuardedCompareTail\n"
    "3:  vzeroupper\n"
    "    movl $1, %eax\n"
    "    ret\n"
    "GuardedReadFailedAvx2:\n"
    "    vzeroupper\n"
    "    movl $-1, %eax\n"
    "    ret\n"
    ".seh_endproc\n");

asm(".section .rdata,\"dr\"\n"
    ".p2align 3\n"
    "GuardedDigestPrime1:\n"
    "    .quad 0x9e3779b185ebca87\n"
    "GuardedDigestPrime2:\n"
    "    .quad 0xc2b2ae3d27d4eb4f\n"
    ".text\n"
    ".seh_proc GuardedDigestStripes\n"
    "GuardedDigestStripes:\n"
    ".seh_endprologue\n"
    "    leaq (%rcx,%r8), %r9\n"
    "    movq %rdx, %xmm0\n"
    "    movq (%rdx), %r8\n"
    "    movq 8(%rdx), %r10\n"
    "    movq 16(%rdx), %r11\n"
    "    movq 24(%rdx), %rdx\n"
    "    jmp 2f\n"
    "GuardedDigestLoads:\n"
    "1:  movq (%rcx), %rax\n"
    "    imulq GuardedDigestPrime2(%rip), %rax\n"
    "    addq %rax, %r8\n"
    "    rolq $31, %r8\n"
    "    imulq GuardedDigestPrime1(%rip), %r8\n"
    "    movq 8(%rcx), %rax\n"
    "    imulq GuardedDigestPrime2(%rip), %rax\n"
    "    addq %rax, %r10\n"
    "    rolq $31, %r10\n"
    "    imulq GuardedDigestPrime1(%rip), %r10\n"
    "    movq 16(%rcx), %rax\n"
    "    imulq GuardedDigestPrime2(%rip), %rax\n"
    "    addq %rax, %r11\n"
    "    rolq $31, %r11\n"
    "    imulq GuardedDigestPrime1(%rip), %r11\n"
    "    movq 24(%rcx), %rax\n"
    "    imulq GuardedDigestPrime2(%rip), %rax\n"
    "    addq %rax, %rdx\n"
    "    rolq $31, %rdx\n"
    "    imulq GuardedDigestPrime1(%rip), %rdx\n"
    "    addq $32, %rcx\n"
    "GuardedDigestLoadsEnd:\n"
    "2:  cmpq %r9, %rcx\n"
    "    jb 1b\n"
    "    movq %xmm0, %rax\n"
    "    movq %r8, (%rax)\n"
    "    movq %r10, 8(%rax)\n"
    "    movq %r11, 16(%rax)\n"
    "    movq %rdx, 24(%rax)\n"
    "    xorl %eax, %eax\n"
    "    ret\n"
    ".seh_endproc\n");

asm(".text\n"
    ".seh_proc GuardedStore\n"
    "GuardedStore:\n"
    ".seh_endprologue\n"
    "    leaq (%rcx,%r8), %r9\n"
    "    subq %rcx, %rdx\n"
    "    jmp 2f\n"
    "1:  movdqu (%rcx,%rdx), %xmm0\n"
    "GuardedStoreWideStore:\n"
    "    movdqu %xmm0, (%rcx)\n"
    "    addq $16, %rcx\n"
    "2:  leaq 16(%rcx), %rax\n"
    "    cmpq %r9, %rax\n"
    "    jbe 1b\n"
    "    jmp 4f\n"
    "3:  movzbl (%rcx,%rdx), %eax\n"
    "GuardedStoreByteStore:\n"
    "    movb %al, (%rcx)\n"
    "    incq %rcx\n"
    "4:  cmpq %r9, %rcx\n"
    "    jb 3b\n"
    "    xorl %eax, %eax\n"
    "    ret\n"
    "GuardedWriteFailed:\n"
    "    movl $-1, %eax\n"
    "    ret\n"
    ".seh_endproc\n");

namespace {

bool HasAvx2() {
    static const bool avx2 = __builtin_cpu_supports("avx2");
    return avx2;
}

bool OwnedByGuest(std::uintptr_t address, std::size_t bytes) {
    const auto& arena = Arena::Get();
    return arena.Contains(reinterpret_cast<const void*>(address), bytes) && !arena.OverlapsHostRegion(address, bytes);
}

thread_local bool resolveGuardedReadTraps = false;

struct ResolveGuardedReadTrapsGuard {
    bool previous = resolveGuardedReadTraps;
    ResolveGuardedReadTrapsGuard() { resolveGuardedReadTraps = true; }
    ~ResolveGuardedReadTrapsGuard() { resolveGuardedReadTraps = previous; }
};

}

bool GuestArenaCopyOwned_nid_no_patch(std::uintptr_t source, void* destination, std::size_t bytes) {
    return OwnedByGuest(source, bytes) && (HasAvx2() ? GuardedCopyAvx2 : GuardedCopy)(source, destination, bytes) == 0;
}

bool GuestArenaCopyGuarded_nid_no_patch(std::uintptr_t source, void* destination, std::size_t bytes) {
    if (bytes == 0) return true;
    static const std::uintptr_t maxAddress = [] {
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        return reinterpret_cast<std::uintptr_t>(info.lpMaximumApplicationAddress);
    }();
    if (source == 0 || destination == nullptr || source > maxAddress || bytes - 1 > maxAddress - source) return false;
    const ResolveGuardedReadTrapsGuard trapGuard;
    return (HasAvx2() ? GuardedCopyAvx2 : GuardedCopy)(source, destination, bytes) == 0;
}

bool GuestArenaCompareOwned_nid_no_patch(std::uintptr_t source, const void* expected, std::size_t bytes, bool* equal) {
    if (!OwnedByGuest(source, bytes)) return false;
    const auto result = (HasAvx2() ? GuardedCompareAvx2 : GuardedCompare)(source, expected, bytes);
    *equal = result == 0;
    return result >= 0;
}

bool GuestArenaOwned_nid_no_patch(std::uintptr_t source, std::size_t bytes) {
    return OwnedByGuest(source, bytes);
}

bool GuestArenaDigestGuarded_nid_no_patch(std::uintptr_t source, std::uint64_t* lanes, std::size_t bytes) {
    if (bytes == 0) return true;
    return lanes != nullptr && bytes % 32 == 0 && bytes <= std::numeric_limits<std::uintptr_t>::max() - source && GuardedDigestStripes(source, lanes, bytes) == 0;
}

bool GuestArenaStoreOwned_nid_no_patch(std::uintptr_t destination, const void* source, std::size_t bytes) {
    return OwnedByGuest(destination, bytes) && GuardedStore(destination, source, bytes) == 0;
}

bool GuestArenaStoreGuarded_nid_no_patch(std::uintptr_t destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (destination == 0 || source == nullptr || bytes > std::numeric_limits<std::uintptr_t>::max() - destination) return false;
    return GuardedStore(destination, source, bytes) == 0;
}

bool GuestArenaRecoverWrite_nid_no_patch(EXCEPTION_POINTERS* exception) {
    const auto* record = exception->ExceptionRecord;
    const auto code = record->ExceptionCode;
    if ((code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_IN_PAGE_ERROR) || record->NumberParameters < 2 || record->ExceptionInformation[0] != 1) return false;
    auto* context = exception->ContextRecord;
    const auto at = reinterpret_cast<const char*>(context->Rip);
    if (at != GuardedStoreWideStore && at != GuardedStoreByteStore) return false;
    const auto address = static_cast<std::uintptr_t>(record->ExceptionInformation[1]);
    if (address < context->Rcx || address >= context->R9) return false;
    context->Rip = reinterpret_cast<DWORD64>(GuardedWriteFailed);
    return true;
}

bool GuestArenaRecoverRead_nid_no_patch(EXCEPTION_POINTERS* exception) {
    const auto* record = exception->ExceptionRecord;
    const auto code = record->ExceptionCode;
    if ((code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_IN_PAGE_ERROR) || record->NumberParameters < 2 || record->ExceptionInformation[0] != 0) return false;
    auto* context = exception->ContextRecord;
    const auto at = reinterpret_cast<const char*>(context->Rip);
    const bool avx2 = at == GuardedCopyAvx2Load || at == GuardedCopyAvx2HighLoad || at == GuardedCompareAvx2Load || at == GuardedCompareAvx2HighLoad;
    const auto rip = reinterpret_cast<std::uintptr_t>(at);
    const bool digest = rip >= reinterpret_cast<std::uintptr_t>(GuardedDigestLoads) && rip < reinterpret_cast<std::uintptr_t>(GuardedDigestLoadsEnd);
    if (!avx2 && !digest && at != GuardedCopyWideLoad && at != GuardedCopyByteLoad && at != GuardedCompareWideLoad && at != GuardedCompareByteLoad) return false;
    const auto address = static_cast<std::uintptr_t>(record->ExceptionInformation[1]);
    if (address < context->Rcx || address >= context->R9) return false;
    if (code == EXCEPTION_ACCESS_VIOLATION &&
        (GuestArenaHandleRead_nid_postfix(address) || (resolveGuardedReadTraps && GuestWriteWatch::GuestWriteWatchHandleFault_nid_postfix(address, false)))) {
        return true;
    }
    context->Rip = reinterpret_cast<DWORD64>(avx2 ? GuardedReadFailedAvx2 : GuardedReadFailed);
    return true;
}

void GuestArenaSetProtection_nid_postfix(std::uintptr_t address, std::size_t bytes, std::uint32_t protection) {
    WindowsMappings::Get().SetProtection(address, bytes, protection);
    const auto& arena = Arena::Get();
    const auto arenaEnd = arena.Base() + arena.Size();
    const auto requestEnd = bytes > std::numeric_limits<std::uintptr_t>::max() - address ? std::numeric_limits<std::uintptr_t>::max() : address + bytes;
    const auto begin = arena.Available() ? std::max(address, arena.Base()) : requestEnd;
    const auto end = arena.Available() ? std::min(requestEnd, arenaEnd) : requestEnd;
    for (auto cursor = begin; cursor < end;) {
        MEMORY_BASIC_INFORMATION memory{};
        if (VirtualQuery(reinterpret_cast<const void*>(cursor), &memory, sizeof(memory)) != sizeof(memory))
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "guest arena protection query failed");
        const auto stop = std::min(end, reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize);
        DWORD previous = 0;
        if (memory.State == MEM_COMMIT && memory.Type == MEM_PRIVATE && !VirtualProtect(reinterpret_cast<void*>(cursor), stop - cursor, protection, &previous))
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "guest arena protection failed");
        cursor = stop;
    }
    noteAccess(reinterpret_cast<const void*>(address), bytes);
}

bool GuestArenaHandleWrite_nid_postfix(std::uintptr_t address) {
    return WindowsMappings::Get().HandleWrite(address);
}

bool GuestArenaHandleRead_nid_postfix(std::uintptr_t address) {
    return WindowsMappings::Get().HandleRead(address);
}

bool GuestArenaQuerySettled_nid_no_patch(std::uintptr_t address, MEMORY_BASIC_INFORMATION* memory) {
    if (!Arena::Get().Contains(reinterpret_cast<const void*>(address), 1)) return false;
    *memory = WindowsMappings::Get().QuerySettled(address);
    return true;
}

bool GuestArenaReadSettled_nid_no_patch(std::uintptr_t source, void* destination, std::size_t bytes) {
    return Arena::Get().Contains(reinterpret_cast<const void*>(source), bytes) && WindowsMappings::Get().ReadSettled(source, destination, bytes);
}

void GuestArenaPinWritable_nid_postfix(const void* pointer, std::size_t bytes) {
    if (!Arena::Get().Contains(pointer, bytes)) return;
    WindowsMappings::Get().Pin(reinterpret_cast<std::uintptr_t>(pointer), bytes);
}

void GuestArenaUnpinWritable_nid_postfix(const void* pointer, std::size_t bytes) {
    if (!Arena::Get().Contains(pointer, bytes)) return;
    WindowsMappings::Get().Unpin(reinterpret_cast<std::uintptr_t>(pointer), bytes);
}

bool GuestArenaProtection_nid_postfix(std::uintptr_t address, std::uint32_t* protection) {
    return WindowsMappings::Get().Protection(address, protection);
}

bool GuestArenaCollectWrites_nid_postfix(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count, bool clear) {
    return WindowsMappings::Get().Collect(address, bytes, pages, count, clear);
}

bool GuestArenaCollectPrivateWrites_nid_no_patch(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count, bool clear) {
    return WindowsMappings::Get().Collect(address, bytes, pages, count, clear, WindowsMappings::Collection::Private);
}

bool GuestArenaCollectArmedWrites_nid_postfix(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count, bool clear) {
    return WindowsMappings::Get().Collect(address, bytes, pages, count, clear, WindowsMappings::Collection::Armed);
}

bool GuestArenaCollectFreshWrites_nid_postfix(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count, bool clear) {
    return WindowsMappings::Get().Collect(address, bytes, pages, count, clear, WindowsMappings::Collection::Fresh);
}

bool GuestArenaHostRegionOverlaps_nid_postfix(std::uintptr_t address, std::size_t bytes) {
    return Arena::Get().OverlapsHostRegion(address, bytes);
}

std::size_t GuestArenaHostRegions_nid_no_patch(std::uintptr_t* regions, std::size_t capacity) {
    const auto& list = Arena::Get().HostRegions();
    for (std::size_t index = 0; index < list.size() && index < capacity; ++index) {
        regions[2 * index] = list[index].first;
        regions[2 * index + 1] = list[index].second;
    }
    return list.size();
}

bool GuestArenaHostRegionIndexActive_nid_no_patch() {
    return Arena::Get().HostRegionIndexActive();
}

std::uint64_t GuestArenaCommitGeneration_nid_postfix() {
    return commitGeneration.load(std::memory_order_acquire);
}

std::uint64_t GuestArenaCommitsInFlight_nid_postfix() {
    return commitsInFlight.load(std::memory_order_acquire);
}

void GuestArenaSetPrivateMappingObserver_nid_postfix(void (*callback)(std::uintptr_t, std::size_t, std::uint64_t)) {
    privateMappingObserver.store(callback, std::memory_order_release);
}

namespace {

std::pair<std::uintptr_t, std::uintptr_t> WithResidentRuns(std::uintptr_t begin, std::size_t bytes) {
    auto end = begin + bytes;
    std::uintptr_t start = 0;
    std::uintptr_t stop = 0;
    if (WindowsMappings::Get().ResidentSpan(begin, bytes, &start, &stop)) {
        begin = std::min(begin, start);
        end = std::max(end, stop);
    }
    return {begin, end};
}

void ForgetTrapsOverResidentRuns(std::uintptr_t address, std::size_t bytes) {
    const auto [begin, end] = WithResidentRuns(address, bytes);
    static_cast<void>(GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(reinterpret_cast<const void*>(begin), static_cast<std::size_t>(end - begin)));
}

class CommitInFlight {
public:
    CommitInFlight() { commitsInFlight.fetch_add(1, std::memory_order_acq_rel); }
    ~CommitInFlight() { commitsInFlight.fetch_sub(1, std::memory_order_acq_rel); }
    CommitInFlight(const CommitInFlight&) = delete;
    CommitInFlight& operator=(const CommitInFlight&) = delete;
};

class TrapFence {
public:
    TrapFence(const void* pointer, std::size_t bytes) {
        const auto [begin, end] = WithResidentRuns(reinterpret_cast<std::uintptr_t>(pointer), bytes);
        _pointer = reinterpret_cast<const void*>(begin);
        _bytes = static_cast<std::size_t>(end - begin);
        GuestWriteWatch::GuestWriteWatchBeginHostWrite_nid_postfix(_pointer, _bytes);
    }

    ~TrapFence() {
        GuestWriteWatch::GuestWriteWatchEndHostWrite_nid_postfix(_pointer, _bytes);
    }

    TrapFence(const TrapFence&) = delete;
    TrapFence& operator=(const TrapFence&) = delete;

private:
    const void* _pointer = nullptr;
    std::size_t _bytes = 0;
};

class SectionTrapFence {
public:
    SectionTrapFence(void* section, std::uint64_t offset, std::size_t bytes) {
        const auto runs = WindowsMappings::Get().ResidentRunsOfSection(section, offset, bytes);
        _runs.reserve(runs.size());
        try {
            for (const auto& run : runs) {
                GuestWriteWatch::GuestWriteWatchBeginHostWrite_nid_postfix(reinterpret_cast<const void*>(run.first), static_cast<std::size_t>(run.second - run.first));
                _runs.push_back(run);
            }
        } catch (...) {
            release();
            throw;
        }
    }

    ~SectionTrapFence() {
        release();
    }

    SectionTrapFence(const SectionTrapFence&) = delete;
    SectionTrapFence& operator=(const SectionTrapFence&) = delete;

private:
    void release() {
        for (const auto& [begin, end] : _runs) GuestWriteWatch::GuestWriteWatchEndHostWrite_nid_postfix(reinterpret_cast<const void*>(begin), static_cast<std::size_t>(end - begin));
        _runs.clear();
    }

    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> _runs;
};

}

void GuestArenaCommit_nid_postfix(void* pointer, std::size_t bytes, std::uint32_t protection, std::size_t granule) {
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("commit", pointer, bytes);
    if (bytes != 0 && Arena::Get().OverlapsHostRegion(reinterpret_cast<std::uintptr_t>(pointer), bytes)) {
        char message[160];
        std::snprintf(message, sizeof(message), "guest arena commit 0x%llx+0x%zx overlaps a host region",
            static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(pointer)), bytes);
        throw std::runtime_error(message);
    }
    const TrapFence fence(pointer, bytes);
    const CommitInFlight inFlight;
    const auto generation = commitGeneration.fetch_add(1, std::memory_order_acq_rel) + 1;
    const auto created = WindowsMappings::Get().Commit(pointer, bytes, protection, granule, Arena::Get().WriteWatched());
    if (const auto callback = privateMappingObserver.load(std::memory_order_acquire)) {
        for (const auto& [address, size] : created) callback(address, size, generation);
    }
    noteAccess(pointer, bytes);
}

void GuestArenaReset_nid_postfix(void* pointer, std::size_t bytes) {
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("reset", pointer, bytes);
    const TrapFence fence(pointer, bytes);
    WindowsMappings::Get().Reset(pointer, bytes);
}

void GuestArenaMap_nid_postfix(void* pointer, std::size_t bytes, void* section, std::uint64_t offset, std::uint32_t protection) {
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("shared mapping", pointer, bytes);
    const TrapFence fence(pointer, bytes);
    const SectionTrapFence sectionFence(section, offset, bytes);
    WindowsMappings::Get().Map(pointer, bytes, section, offset, protection, Arena::Get().WriteWatched(), false);
    noteAccess(pointer, bytes);
}

void GuestArenaMapZero_nid_postfix(void* pointer, std::size_t bytes) {
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("zero page mapping", pointer, bytes);
    const TrapFence fence(pointer, bytes);
    const CommitInFlight inFlight;
    const auto generation = commitGeneration.fetch_add(1, std::memory_order_acq_rel) + 1;
    WindowsMappings::Get().MapZero(pointer, bytes);
    if (const auto callback = privateMappingObserver.load(std::memory_order_acquire)) callback(reinterpret_cast<std::uintptr_t>(pointer), bytes, generation);
    noteAccess(pointer, bytes);
}

void GuestArenaMapDirect_nid_postfix(void* pointer, std::size_t bytes, void* section, std::uint64_t offset, std::uint32_t protection) {
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("direct memory mapping", pointer, bytes);
    const TrapFence fence(pointer, bytes);
    const SectionTrapFence sectionFence(section, offset, bytes);
    const CommitInFlight inFlight;
    const auto generation = commitGeneration.fetch_add(1, std::memory_order_acq_rel) + 1;
    std::vector<std::pair<std::uintptr_t, std::size_t>> created;
    std::exception_ptr failure;
    try {
        WindowsMappings::Get().Map(pointer, bytes, section, offset, protection, Arena::Get().WriteWatched(), true, PAGE_EXECUTE_READWRITE, SIZE_MAX, &created);
    } catch (...) {
        failure = std::current_exception();
    }
    try {
        if (const auto callback = privateMappingObserver.load(std::memory_order_acquire)) {
            for (const auto& [address, size] : created) callback(address, size, generation);
        }
    } catch (...) {
        if (failure != nullptr) std::rethrow_exception(failure);
        throw;
    }
    if (failure != nullptr) std::rethrow_exception(failure);
    noteAccess(pointer, bytes);
}

void GuestArenaMapFile_nid_postfix(void* pointer, std::size_t bytes, void* section, std::uint64_t offset, std::uint32_t protection, std::uint32_t viewProtection, std::size_t sectionBytes) {
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("file mapping", pointer, bytes);
    const TrapFence fence(pointer, bytes);
    const SectionTrapFence sectionFence(section, offset, bytes);
    WindowsMappings::Get().Map(pointer, bytes, section, offset, protection, Arena::Get().WriteWatched(), false, viewProtection, sectionBytes);
}

void* GuestArenaMapAlias_nid_postfix(std::uintptr_t address, std::size_t bytes) {
    ForgetTrapsOverResidentRuns(address, bytes);
    return WindowsMappings::Get().MapAlias(address, bytes);
}

void* GuestArenaMapAliasForImport_nid_no_patch(std::uintptr_t address, std::size_t bytes, bool* boundsRefused) {
    ForgetTrapsOverResidentRuns(address, bytes);
    return WindowsMappings::Get().MapAlias(address, bytes, boundsRefused);
}

bool GuestArenaAliasable_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    return WindowsMappings::Get().Aliasable(address, bytes);
}

void GuestArenaKeepTracking_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    WindowsMappings::Get().KeepTracking(address, bytes);
}

bool GuestArenaMappedOnce_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    return WindowsMappings::Get().MappedOnce(address, bytes);
}

void GuestArenaUnmapAlias_nid_postfix(void* alias) {
    WindowsMappings::Get().UnmapAlias(alias);
}

bool GuestArenaResidentSpan_nid_postfix(std::uintptr_t address, std::size_t bytes, std::uintptr_t* start, std::uintptr_t* end) {
    return WindowsMappings::Get().ResidentSpan(address, bytes, start, end);
}

void GuestArenaSetArmResident_nid_no_patch(bool on) {
    WindowsMappings::Get().SetArmResident(on);
}

bool armCompared() {
    static const bool arm = std::getenv("APS5_ARM_COMPARED") != nullptr;
    return arm;
}

void GuestArenaCompareWhenShared_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    if (armCompared()) return;
    WindowsMappings::Get().CompareWhenShared(address, bytes);
}

bool GuestArenaCompareWhenUnshared_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    return WindowsMappings::Get().CompareWhenUnshared(address, bytes);
}

bool GuestArenaSharedViewsOverlap_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    return WindowsMappings::Get().SharedViewsOverlap(address, bytes);
}

void GuestArenaCompareResidentWhenShared_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    if (armCompared()) return;
    WindowsMappings::Get().CompareWhenShared(address, bytes, true);
}

void GuestArenaCollectWritesSkippingRefused_nid_no_patch(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count) {
    WindowsMappings::Get().Collect(address, bytes, pages, count, true, WindowsMappings::Collection::All, true);
}

void GuestArenaComparedPages_nid_no_patch(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count) {
    WindowsMappings::Get().ComparedPages(address, bytes, pages, count, false);
}

void GuestArenaTakeUnreportedPages_nid_no_patch(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count) {
    WindowsMappings::Get().ComparedPages(address, bytes, pages, count, true);
}

void GuestArenaSetCollectEvidenceHook_nid_no_patch(CollectEvidenceHook hook) {
    WindowsMappings::Get().SetCollectEvidenceHook(hook);
}

void GuestArenaKnownZero_nid_no_patch(std::uintptr_t address, std::size_t bytes, void (*zero)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context) {
    WindowsMappings::Get().KnownZero(address, bytes, zero, context);
}

void GuestArenaForgetKnownZero_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    WindowsMappings::Get().ForgetKnownZero(address, bytes);
}

std::uint64_t GuestArenaKnownZeroMarks_nid_no_patch() {
    return WindowsMappings::Get().KnownZeroMarks();
}

void GuestArenaForgetSection_nid_postfix(void* section) {
    WindowsMappings::Get().ForgetSection(section);
}

bool GuestArenaForgetReusableSection_nid_no_patch(void* section) {
    return WindowsMappings::Get().ForgetSection(section);
}
#endif

#if defined(__linux__) || defined(__APPLE__)
namespace {
int PosixProtection(std::uint32_t windowsProtection) {
    switch (windowsProtection) {
    case 0x01: return PROT_NONE;
    case 0x02: return PROT_READ;
    case 0x04: return PROT_READ | PROT_WRITE;
    case 0x08: return PROT_READ | PROT_WRITE;
    case 0x10: return PROT_EXEC;
    case 0x20: return PROT_READ | PROT_EXEC;
    case 0x40: return PROT_READ | PROT_WRITE | PROT_EXEC;
    default: throw std::runtime_error("guest arena: unmapped protection value");
    }
}

void* PlaceAt(void* pointer, std::size_t bytes, std::uint32_t protection) {
    return mmap(pointer, bytes, PosixProtection(protection), MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
}
}
#endif

#if defined(__linux__) || defined(__APPLE__)
void GuestArenaSetProtection_nid_postfix(std::uintptr_t address, std::size_t bytes, std::uint32_t protection) {
    if (!Arena::Get().Contains(reinterpret_cast<void*>(address), bytes)) throw OutsideArena("set protection", reinterpret_cast<void*>(address), bytes);
#if defined(__APPLE__) || defined(__linux__)
    if (const int error = GuestWriteWatch::GuestWriteWatchProtect_nid_postfix(reinterpret_cast<void*>(address), bytes, PosixProtection(protection)); error != 0)
        throw std::system_error(error, std::generic_category(), "guest arena protection failed");
#else
    if (mprotect(reinterpret_cast<void*>(address), bytes, PosixProtection(protection)) != 0)
        throw std::system_error(errno, std::generic_category(), "guest arena protection failed");
#endif
    noteAccess(reinterpret_cast<const void*>(address), bytes);
}

void GuestArenaCommit_nid_postfix(void* pointer, std::size_t bytes, std::uint32_t protection, std::size_t granule) {
    (void)granule;
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("commit", pointer, bytes);
    const bool marked = Arena::Get().MarkUsedForCommit(pointer, bytes);
    try {
        if (PlaceAt(pointer, bytes, protection) == MAP_FAILED) throw std::system_error(errno, std::generic_category(), "guest arena commit failed");
    } catch (...) {
        if (marked) Arena::Get().Release(pointer, bytes);
        throw;
    }
    noteAccess(pointer, bytes);
}

void GuestArenaReset_nid_postfix(void* pointer, std::size_t bytes) {
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("reset", pointer, bytes);
    if (PlaceAt(pointer, bytes, 0x01) == MAP_FAILED) throw std::system_error(errno, std::generic_category(), "guest arena reset failed");
}
#elif defined(__EMSCRIPTEN__)
void GuestArenaSetProtection_nid_postfix(std::uintptr_t address, std::size_t bytes, std::uint32_t protection) {
    static_cast<void>(protection);
    if (!Arena::Get().Contains(reinterpret_cast<void*>(address), bytes)) throw OutsideArena("set protection", reinterpret_cast<void*>(address), bytes);
}

void GuestArenaCommit_nid_postfix(void* pointer, std::size_t bytes, std::uint32_t protection, std::size_t granule) {
    static_cast<void>(protection);
    static_cast<void>(granule);
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("commit", pointer, bytes);
    Arena::Get().MarkUsedForCommit(pointer, bytes);
    Arena::Get().ZeroDirty(pointer, bytes);
}

void GuestArenaReset_nid_postfix(void* pointer, std::size_t bytes) {
    if (!Arena::Get().Contains(pointer, bytes)) throw OutsideArena("reset", pointer, bytes);
    Arena::Get().NoteDirty(pointer, bytes);
}
#endif

bool GuestArenaArmOwned_nid_no_patch(std::uintptr_t address, std::size_t bytes, std::uint64_t* words, std::size_t count, unsigned flags) {
#ifdef _WIN32
    if (bytes == 0 || bytes > std::numeric_limits<std::uintptr_t>::max() - address) return false;
    const auto first = address & ~std::uintptr_t{65535};
    const auto last = (address + bytes - 1) | std::uintptr_t{65535};
    if (last == std::numeric_limits<std::uintptr_t>::max() || !Arena::Get().InUserWindow(reinterpret_cast<void*>(first), last + 1 - first) || Arena::Get().OverlapsHostRegion(first, last + 1 - first)) return false;
    return WindowsMappings::Get().ArmOwned(address, bytes, words, count, flags);
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
    static_cast<void>(words);
    static_cast<void>(count);
    static_cast<void>(flags);
    return false;
#endif
}

bool GuestArenaOwnedUnchanged_nid_no_patch(std::uintptr_t address, std::size_t bytes, const std::uint64_t* words, std::size_t count) {
#ifdef _WIN32
    return WindowsMappings::Get().OwnedUnchanged(address, bytes, words, count);
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
    static_cast<void>(words);
    static_cast<void>(count);
    return false;
#endif
}

bool GuestArenaWriteWatched_nid_postfix() {
    return Arena::Get().WriteWatched();
}

void GuestArenaSetHostWriteHook_nid_no_patch(void (*hook)(std::uintptr_t, std::size_t)) {
    Hooks::hostWriteHook.store(hook, std::memory_order_release);
}

void GuestArenaSetArmGate_nid_no_patch(bool (*gate)()) {
#ifdef _WIN32
    WindowsMappings::SetArmGate(gate);
#else
    static_cast<void>(gate);
#endif
}

void GuestArenaSetAccessObserver_nid_postfix(void (*callback)(std::uintptr_t address, std::size_t bytes)) {
    accessObserver.store(callback, std::memory_order_release);
}

void GuestArenaSetHostReadHook_nid_no_patch(void (*hook)(std::uintptr_t, std::size_t)) {
    hostReadHook.store(hook, std::memory_order_release);
}

void GuestArenaPrepareHostRead_nid_no_patch(const void* pointer, std::size_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    if (address == 0 || bytes == 0 || bytes > std::numeric_limits<std::uintptr_t>::max() - address) return;
    if (const auto hook = hostReadHook.load(std::memory_order_acquire)) hook(address, bytes);
}

std::uint64_t GuestArenaBeginWrite_nid_no_patch(std::uintptr_t address, std::size_t bytes, bool hostWrite, bool* ranged) noexcept {
    if (ranged != nullptr) *ranged = false;
    if (!writesRanged()) return 0;
    std::uint64_t token = 0;
    try {
        auto& log = writeLog();
        {
            std::lock_guard lock(log.mutex);
            token = ++log.tokens;
            log.open.push_back({token, address, bytes, WriteRecord{0, hostWrite}});
        }
        if (const auto hook = openWriteHook.load(std::memory_order_acquire)) hook();
        const auto record = loggedRecord(address, bytes, hostWrite);
        if (ranged != nullptr) *ranged = record.count != 0;
        std::lock_guard lock(log.mutex);
        appendWrite(record);
        const auto found = std::find_if(log.open.begin(), log.open.end(), [&](const OpenWrite& open) { return open.token == token; });
        if (found != log.open.end()) found->record = record;
        return token;
    } catch (...) {
        writeLogLost.store(true, std::memory_order_release);
        try {
            std::lock_guard lock(writeLog().mutex);
            std::erase_if(writeLog().open, [&](const OpenWrite& open) { return open.token == token; });
        } catch (...) {
        }
        return 0;
    }
}

void GuestArenaSetOpenWriteHook_nid_no_patch(void (*hook)()) {
    openWriteHook.store(hook, std::memory_order_release);
}

void GuestArenaEndWrite_nid_no_patch(std::uint64_t token) noexcept {
    if (token == 0) return;
    try {
        auto& log = writeLog();
        std::unique_lock lock(log.mutex);
        const auto found = std::find_if(log.open.begin(), log.open.end(), [&](const OpenWrite& open) { return open.token == token; });
        if (found == log.open.end()) return;
        const auto address = found->address;
        const auto bytes = found->bytes;
        const auto hostWrite = found->record.hostWrite;
        lock.unlock();
        const auto record = loggedRecord(address, bytes, hostWrite);
        lock.lock();
        appendWrite(record);
        std::erase_if(log.open, [&](const OpenWrite& open) { return open.token == token; });
    } catch (...) {
        writeLogLost.store(true, std::memory_order_release);
    }
}

bool GuestArenaNoteStore_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    if (!writesRanged()) return false;
    const auto record = loggedRecord(address, bytes, false);
    std::lock_guard lock(writeLog().mutex);
    appendWrite(record);
    return record.count != 0;
}

void GuestArenaNoteStoreAnywhere_nid_no_patch() {
    if (!writesRanged()) return;
    std::lock_guard lock(writeLog().mutex);
    appendWrite({});
}

std::uint64_t GuestArenaWriteSerial_nid_no_patch() {
    return writeSerial.load(std::memory_order_acquire);
}

int GuestArenaWrittenOverSince_nid_no_patch(std::uint64_t since, std::uint64_t now, std::uintptr_t begin, std::uintptr_t end) {
    if (writeLogLost.load(std::memory_order_acquire)) return HostWriteAnywhere;
    if (since == now) return NotWritten;
    if (since > now || now - since > WriteLogRecords) return HostWriteAnywhere;
    auto& log = writeLog();
    std::lock_guard lock(log.mutex);
    for (auto serial = since + 1; serial <= now; ++serial) {
        const auto& record = log.records[serial % WriteLogRecords];
        if (record.serial != serial) return HostWriteAnywhere;
        if (record.count == 0) return record.hostWrite ? HostWriteAnywhere : StoreAnywhere;
        if (record.Over(begin, end)) return record.hostWrite ? HostWriteOver : StoreOver;
    }
    return NotWritten;
}

bool GuestArenaWriteOpenOver_nid_no_patch(std::uintptr_t begin, std::uintptr_t end) {
    constexpr std::size_t Snapshot = 16;
    std::array<OpenWrite, Snapshot> open;
    std::size_t count = 0;
    if (writeLogLost.load(std::memory_order_acquire)) return true;
    {
        auto& log = writeLog();
        std::lock_guard lock(log.mutex);
        if (log.open.size() > Snapshot) return true;
        count = log.open.size();
        std::copy(log.open.begin(), log.open.end(), open.begin());
    }
    return std::any_of(open.begin(), open.begin() + static_cast<std::ptrdiff_t>(count), [&](const OpenWrite& write) {
        if (write.record.count == 0 || write.record.Over(begin, end)) return true;
        const auto current = rangedRecord(write.address, write.bytes, write.record.hostWrite);
        return current.count == 0 || current.Over(begin, end);
    });
}

bool GuestArenaAliasRanges_nid_no_patch(std::uintptr_t address, std::size_t bytes, std::uintptr_t* ranges, std::size_t capacity, std::size_t* count, std::uint64_t* stamp) {
    *count = 0;
    if (stamp != nullptr) *stamp = 0;
    if (bytes > std::numeric_limits<std::uintptr_t>::max() - address) return false;
#ifdef _WIN32
    return WindowsMappings::Get().AliasRanges(address, bytes, ranges, capacity, count, stamp);
#else
    static_cast<void>(ranges);
    static_cast<void>(capacity);
    return false;
#endif
}

void GuestArenaWriteLogCounts_nid_no_patch(std::uint64_t* hostWrites, std::uint64_t* anywhere, std::uint64_t* aliased, std::uint64_t* reused) {
    *hostWrites = hostWriteNotes.load(std::memory_order_relaxed);
    *anywhere = hostWritesAnywhere.load(std::memory_order_relaxed);
    *aliased = aliasedNotes.load(std::memory_order_relaxed);
    *reused = reusedListings.load(std::memory_order_relaxed);
}

std::uint64_t GuestArenaAliasSerial_nid_no_patch() {
#ifdef _WIN32
    return WindowsMappings::Get().AliasSerial();
#else
    return 0;
#endif
}

bool GuestArenaBeginHostWrite_nid_postfix(void* pointer, std::size_t bytes) {
    Hooks::PrepareHostWrite(pointer, bytes);
#ifdef __APPLE__
    const auto first = reinterpret_cast<std::uintptr_t>(pointer);
    if (bytes != 0 && bytes <= UINTPTR_MAX - first) {
        for (auto cursor = first; cursor < first + bytes;) {
            std::uintptr_t runEnd = first + bytes;
            const int protection = GuestWriteWatch::GuestWriteWatchProtection_nid_postfix(cursor, first + bytes, &runEnd);
            if (protection >= 0 && (protection & PROT_WRITE) == 0) return false;
            cursor = runEnd;
        }
    }
#endif
    GuestWriteWatch::GuestWriteWatchBeginHostWrite_nid_postfix(pointer, bytes);
#ifdef _WIN32
    try {
        if (WindowsMappings::Get().BeginHostWrite(reinterpret_cast<std::uintptr_t>(pointer), bytes)) return true;
    } catch (...) {
        GuestWriteWatch::GuestWriteWatchEndHostWrite_nid_postfix(pointer, bytes);
        throw;
    }
    GuestWriteWatch::GuestWriteWatchEndHostWrite_nid_postfix(pointer, bytes);
    return false;
#else
    return true;
#endif
}

bool GuestArenaTryBeginHostWrite_nid_no_patch(void* pointer, std::size_t bytes) {
#if defined(__APPLE__)
    Hooks::PrepareHostWrite(pointer, bytes);
    return GuestWriteWatch::GuestWriteWatchTryBeginHostWrite_nid_postfix(pointer, bytes);
#else
    return GuestArenaBeginHostWrite_nid_postfix(pointer, bytes);
#endif
}

#ifdef _WIN32
bool GuestArenaBeginHostImport_nid_no_patch(void* pointer, std::size_t bytes) {
    GuestWriteWatch::GuestWriteWatchBeginHostWrite_nid_postfix(pointer, bytes);
    bool open = false;
    try {
        open = WindowsMappings::Get().BeginHostWrite(reinterpret_cast<std::uintptr_t>(pointer), bytes, false);
    } catch (...) {
        GuestWriteWatch::GuestWriteWatchEndHostWrite_nid_postfix(pointer, bytes);
        throw;
    }
    if (open) return true;
    GuestWriteWatch::GuestWriteWatchEndHostWrite_nid_postfix(pointer, bytes);
    return false;
}

void GuestArenaEndHostImport_nid_no_patch(void* pointer, std::size_t bytes) {
    WindowsMappings::Get().EndHostWrite(reinterpret_cast<std::uintptr_t>(pointer), bytes, false);
    GuestWriteWatch::GuestWriteWatchEndHostWrite_nid_postfix(pointer, bytes);
}

std::uint64_t GuestArenaReplacements_nid_no_patch() {
    return WindowsMappings::Get().Replacements();
}

bool GuestArenaReplacedSince_nid_no_patch(std::uint64_t replacements) {
    return WindowsMappings::Get().ReplacedSince(replacements);
}
#endif

void GuestArenaEndHostWrite_nid_postfix(void* pointer, std::size_t bytes) {
#ifdef _WIN32
    WindowsMappings::Get().EndHostWrite(reinterpret_cast<std::uintptr_t>(pointer), bytes);
#endif
    GuestWriteWatch::GuestWriteWatchEndHostWrite_nid_postfix(pointer, bytes);
}

#ifdef _WIN32
bool GuestArenaBeginPointerImport_nid_no_patch(const void* pointer, std::size_t bytes, bool fence) {
    return WindowsMappings::Get().BeginPointerImport(reinterpret_cast<std::uintptr_t>(pointer), bytes, fence);
}

void GuestArenaEndPointerImport_nid_no_patch(const void* pointer, std::size_t bytes) {
    WindowsMappings::Get().EndPointerImport(reinterpret_cast<std::uintptr_t>(pointer), bytes);
}

bool GuestArenaHostStoresOverlap_nid_no_patch(const void* pointer, std::size_t bytes) {
    return WindowsMappings::Get().HostStoresOverlap(reinterpret_cast<std::uintptr_t>(pointer), bytes);
}

std::uint64_t GuestArenaHostStoresEnded_nid_no_patch() {
    return WindowsMappings::Get().HostStoresEnded();
}
#endif

#ifndef _WIN32
namespace {

std::atomic<SharedBackingResolver> sharedBackingResolver{nullptr};
std::atomic<SharedBackingWriter> sharedBackingWriter{nullptr};
std::atomic<SharedBackingRunsResolver> sharedBackingRunsResolver{nullptr};
std::atomic<SharedBackingHostFallback> sharedBackingHostFallback{nullptr};

}

void GuestArenaSetSharedBacking_nid_postfix(SharedBackingResolver resolver) {
    sharedBackingResolver.store(resolver, std::memory_order_release);
}

void GuestArenaSetSharedBackingWriter_nid_no_patch(SharedBackingWriter writer) {
    sharedBackingWriter.store(writer, std::memory_order_release);
}

bool GuestArenaWriteSharedBacking_nid_no_patch(std::uintptr_t address, const void* source, std::size_t bytes) {
    const auto writer = sharedBackingWriter.load(std::memory_order_acquire);
    return writer != nullptr && writer(address, source, bytes);
}

bool GuestArenaSharedBacking_nid_postfix(std::uintptr_t address, std::size_t bytes, int* file, std::uint64_t* offset) {
    const auto resolver = sharedBackingResolver.load(std::memory_order_acquire);
    return resolver != nullptr && resolver(address, bytes, file, offset);
}

void GuestArenaSetSharedBackingRuns_nid_postfix(SharedBackingRunsResolver resolver) {
    sharedBackingRunsResolver.store(resolver, std::memory_order_release);
}

bool GuestArenaSharedBackingRuns_nid_postfix(std::uintptr_t address, std::size_t bytes, int* file, SharedBackingRun* runs, std::size_t capacity, std::size_t* count) {
    const auto resolver = sharedBackingRunsResolver.load(std::memory_order_acquire);
    return resolver != nullptr && resolver(address, bytes, file, runs, capacity, count);
}

void GuestArenaSetSharedBackingHostFallback_nid_no_patch(SharedBackingHostFallback fallback) {
    sharedBackingHostFallback.store(fallback, std::memory_order_release);
}

bool GuestArenaSharedBackingHostFallback_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    const auto fallback = sharedBackingHostFallback.load(std::memory_order_acquire);
    return fallback != nullptr && fallback(address, bytes);
}

bool GuestArenaOverlapsHostRegion_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    return Arena::Get().OverlapsHostRegion(address, bytes);
}

void GuestArenaReleaseHostRegion_nid_no_patch(const void* pointer, std::size_t bytes) {
    Arena::Get().ReleaseHostRegion(pointer, bytes);
}
#endif

}
