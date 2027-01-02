#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/MallocManagedSize.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

constexpr unsigned MspaceThreadUnsafe = 1;
// Failure diagnostics: the console sets a mode bit and dumps the arena chunk
// statistics when an allocation fails. The arena here is our own, so the bit is
// accepted and has no effect; only the mask matters.
constexpr unsigned MspaceFailureDiagnostics = 4;
constexpr unsigned MspaceAcceptedFlags = MspaceThreadUnsafe | MspaceFailureDiagnostics;
constexpr std::uintptr_t Granule = 16;
constexpr std::uintptr_t MinimumAlignment = 32;
constexpr std::uintptr_t ArenaHeaderBytes = 64;

struct Chunk {
    std::uintptr_t end;
    bool used;
};

struct Arena {
    std::uintptr_t base;
    std::uintptr_t end;
    std::map<std::uintptr_t, Chunk> chunks;
    std::set<std::pair<std::size_t, std::uintptr_t>> free;
    std::size_t inUse = 0;
    std::size_t peakInUse = 0;
};

std::mutex arenaMutex;
std::vector<std::pair<std::uintptr_t, std::unique_ptr<Arena>>> arenas;

void Error(int value) { *__error_nid_postfix() = value; }

std::uintptr_t AlignUp(std::uintptr_t value, std::uintptr_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

Arena* Find(void* handle, bool setErrno = true) {
    const auto target = reinterpret_cast<std::uintptr_t>(handle);
    const auto it = std::lower_bound(arenas.begin(), arenas.end(), target,
                                     [](const auto& entry, std::uintptr_t key) { return entry.first < key; });
    if (it != arenas.end() && it->first == target) return it->second.get();
    if (setErrno) Error(22);
    return nullptr;
}

void AddFree(Arena& arena, std::uintptr_t start, std::uintptr_t end) {
    arena.chunks[start] = {end, false};
    arena.free.emplace(end - start, start);
}

void* Allocate(Arena* arena, std::size_t size, std::size_t alignment, bool setErrno = true) {
    if (!arena) return nullptr;
    alignment = std::max<std::size_t>(alignment, MinimumAlignment);
    const auto needed = AlignUp(std::max<std::size_t>(size, 1), MinimumAlignment);
    if (needed < size || needed > std::numeric_limits<std::uintptr_t>::max() - alignment) {
        if (setErrno) Error(12);
        return nullptr;
    }
    for (auto candidate = arena->free.lower_bound({needed, 0}); candidate != arena->free.end(); ++candidate) {
        const auto start = candidate->second;
        const auto chunk = arena->chunks.find(start);
        const auto end = chunk->second.end;
        const auto aligned = AlignUp(start, alignment);
        if (aligned < start || aligned > end || end - aligned < needed) continue;
        auto freeNode = arena->free.extract(candidate);
        const auto finish = aligned + needed;
        if (aligned == start) {
            chunk->second = {finish, true};
            if (finish < end) {
                arena->chunks.emplace_hint(std::next(chunk), finish, Chunk{end, false});
                freeNode.value() = {end - finish, finish};
                arena->free.insert(std::move(freeNode));
            }
        } else {
            chunk->second = {aligned, false};
            freeNode.value() = {aligned - start, start};
            arena->free.insert(std::move(freeNode));
            const auto placed = arena->chunks.emplace_hint(std::next(chunk), aligned, Chunk{finish, true});
            if (finish < end) {
                arena->chunks.emplace_hint(std::next(placed), finish, Chunk{end, false});
                arena->free.emplace(end - finish, finish);
            }
        }
        arena->inUse += needed;
        arena->peakInUse = std::max(arena->peakInUse, arena->inUse);
        return reinterpret_cast<void*>(aligned);
    }
    if (setErrno) Error(12);
    return nullptr;
}

bool FindUsed(Arena* arena, const void* pointer, std::map<std::uintptr_t, Chunk>::iterator& chunk) {
    if (arena && pointer) {
        chunk = arena->chunks.find(reinterpret_cast<std::uintptr_t>(pointer));
        if (chunk != arena->chunks.end() && chunk->second.used) return true;
    }
    Error(22);
    return false;
}

bool ExpandInPlace(Arena& arena, std::map<std::uintptr_t, Chunk>::iterator chunk, std::size_t needed) {
    const auto start = chunk->first;
    const auto capacity = chunk->second.end - start;
    const auto next = std::next(chunk);
    if (next == arena.chunks.end() || next->second.used || next->first != chunk->second.end ||
        next->second.end - start < needed) {
        return false;
    }
    const auto nextEnd = next->second.end;
    auto freeNode = arena.free.extract({nextEnd - next->first, next->first});
    const auto finish = start + needed;
    chunk->second.end = finish;
    if (finish < nextEnd) {
        auto chunkNode = arena.chunks.extract(next);
        chunkNode.key() = finish;
        chunkNode.mapped() = {nextEnd, false};
        arena.chunks.insert(std::next(chunk), std::move(chunkNode));
        if (freeNode) {
            freeNode.value() = {nextEnd - finish, finish};
            arena.free.insert(std::move(freeNode));
        } else {
            arena.free.emplace(nextEnd - finish, finish);
        }
    } else {
        arena.chunks.erase(next);
    }
    arena.inUse += needed - capacity;
    arena.peakInUse = std::max(arena.peakInUse, arena.inUse);
    return true;
}

void Release(Arena& arena, std::map<std::uintptr_t, Chunk>::iterator chunk) {
    auto start = chunk->first;
    auto end = chunk->second.end;
    arena.inUse -= end - start;
    const bool mergePrev = chunk != arena.chunks.begin() && !std::prev(chunk)->second.used;
    const auto prev = mergePrev ? std::prev(chunk) : chunk;
    const auto next = std::next(chunk);
    const bool mergeNext = next != arena.chunks.end() && !next->second.used;

    std::set<std::pair<std::size_t, std::uintptr_t>>::node_type freeNode;
    if (mergePrev) {
        start = prev->first;
        freeNode = arena.free.extract({prev->second.end - start, start});
    }
    if (mergeNext) {
        end = next->second.end;
        auto nextFree = arena.free.extract({end - next->first, next->first});
        if (!freeNode) freeNode = std::move(nextFree);
        arena.chunks.erase(next);
    }
    if (mergePrev) {
        prev->second.end = end;
        arena.chunks.erase(chunk);
    } else {
        chunk->second = {end, false};
    }
    if (freeNode) {
        freeNode.value() = {end - start, start};
        arena.free.insert(std::move(freeNode));
    } else {
        arena.free.emplace(end - start, start);
    }
}

void ShrinkInPlace(Arena& arena, std::map<std::uintptr_t, Chunk>::iterator chunk, std::size_t needed) {
    const auto finish = chunk->first + needed;
    const auto end = chunk->second.end;
    if (finish >= end) return;
    const auto tail = arena.chunks.emplace_hint(std::next(chunk), finish, Chunk{end, true});
    chunk->second.end = finish;
    Release(arena, tail);
}

bool InsideAllocation(const Arena& arena, std::uintptr_t start, std::size_t size) {
    auto found = arena.chunks.upper_bound(start);
    if (found == arena.chunks.begin()) return false;
    --found;
    return found->second.used && size <= found->second.end - start && start - found->first <= found->second.end - found->first - size;
}

void CopyGuestBlock(void* destination, const void* source, std::size_t bytes, const char* caller) {
    char buffer[4096];
    std::size_t offset = 0;
    while (offset < bytes) {
        const std::size_t count = (std::min)(bytes - offset, sizeof(buffer));
        if (!GuestCopyIn_nid_no_patch(buffer, static_cast<const char*>(source) + offset, count)) GuestFault_nid_no_patch(caller);
        if (!GuestCopyOut_nid_no_patch(static_cast<char*>(destination) + offset, buffer, count)) GuestFault_nid_no_patch(caller);
        offset += count;
    }
}

int FillStats(const char* function, void* handle, MallocManagedSize* stats) {
    constexpr int Rejected = 1;
    const int savedErrno = errno;
    std::array<std::size_t, 4> counters;
    {
        std::unique_lock lock(arenaMutex);
        const auto* arena = Find(handle, false);
        if (!arena) {
            lock.unlock();
            const bool readable = GuestReadable_nid_no_patch(handle, 1);
            errno = savedErrno;
            if (!readable) GuestFault_nid_no_patch(function);
            return 22;
        }
        const auto system = arena->end - arena->base;
        counters = {system, system, arena->peakInUse, arena->inUse};
    }
    if (!stats) return 0;
    std::array<std::uint16_t, 2> header;
    const bool read = GuestCopyIn_nid_no_patch(header.data(), stats, sizeof(header));
    errno = savedErrno;
    if (!read) GuestFault_nid_no_patch(function);
    if (header[0] != sizeof(MallocManagedSize) || header[1] != 1) return Rejected;
    const bool written = GuestCopyOut_nid_no_patch(&stats->maxSystemSize, counters.data(), sizeof(counters));
    errno = savedErrno;
    if (!written) GuestFault_nid_no_patch(function);
    return 0;
}

}

extern "C" {
void* APS5_VABI sceLibcMspaceCreate_nid_no_patch(const char* name, void* base,
                                              std::size_t size, unsigned flags) {
    (void)name;
    const auto start = reinterpret_cast<std::uintptr_t>(base);
    if (!base || (start & (Granule - 1)) || size < ArenaHeaderBytes + 2 * Granule ||
        size > std::numeric_limits<std::uintptr_t>::max() - start || (flags & ~MspaceAcceptedFlags) != 0) {
        Error(22);
        return nullptr;
    }
    std::lock_guard lock(arenaMutex);
    for (const auto& [otherBase, other] : arenas) {
        if (start < other->end && otherBase < start + size && !InsideAllocation(*other, start, size)) {
            Error(22);
            return nullptr;
        }
    }
    auto arena = std::make_unique<Arena>();
    arena->base = start;
    arena->end = start + size;
    const auto first = start + ArenaHeaderBytes;
    const auto last = start + (size & ~(Granule - 1));
    AddFree(*arena, first, last);
    const auto insertPos = std::lower_bound(arenas.begin(), arenas.end(), start,
                                            [](const auto& entry, std::uintptr_t key) { return entry.first < key; });
    arenas.emplace(insertPos, start, std::move(arena));
    return base;
}

void* APS5_VABI sceLibcMspaceCreate_nid_postfix(const char* name, void* base, std::size_t size, unsigned flags) {
    return sceLibcMspaceCreate_nid_no_patch(name, base, size, flags);
}

int APS5_VABI sceLibcMspaceDestroy_nid_no_patch(void* handle) {
    std::lock_guard lock(arenaMutex);
    const auto target = reinterpret_cast<std::uintptr_t>(handle);
    const auto it = std::lower_bound(arenas.begin(), arenas.end(), target,
                                     [](const auto& entry, std::uintptr_t key) { return entry.first < key; });
    if (it != arenas.end() && it->first == target) {
        arenas.erase(it);
        return 0;
    }
    Error(22);
    return -1;
}

int APS5_VABI sceLibcMspaceDestroy_nid_postfix(void* handle) {
    return sceLibcMspaceDestroy_nid_no_patch(handle);
}

void* APS5_VABI sceLibcMspaceMalloc_nid_no_patch(void* handle, std::size_t size) {
    std::lock_guard lock(arenaMutex);
    return Allocate(Find(handle), size, Granule);
}

void* APS5_VABI sceLibcMspaceMalloc_nid_postfix(void* handle, std::size_t size) {
    return sceLibcMspaceMalloc_nid_no_patch(handle, size);
}

void APS5_VABI sceLibcMspaceFree_nid_no_patch(void* handle, void* pointer) {
    if (!pointer) return;
    std::lock_guard lock(arenaMutex);
    auto* arena = Find(handle);
    std::map<std::uintptr_t, Chunk>::iterator chunk;
    if (FindUsed(arena, pointer, chunk)) Release(*arena, chunk);
}

void APS5_VABI sceLibcMspaceFree_nid_postfix(void* handle, void* pointer) {
    sceLibcMspaceFree_nid_no_patch(handle, pointer);
}

void* APS5_VABI sceLibcMspaceCalloc_nid_no_patch(void* handle, std::size_t count, std::size_t size) {
    if (size && count > std::numeric_limits<std::size_t>::max() / size) {
        Error(12);
        return nullptr;
    }
    std::lock_guard lock(arenaMutex);
    auto* arena = Find(handle);
    void* result = Allocate(arena, count * size, Granule);
    if (result) {
        try {
            char zeros[4096] = {};
            const std::size_t bytes = count * size;
            for (std::size_t offset = 0; offset < bytes;) {
                const std::size_t chunk = (std::min)(bytes - offset, sizeof(zeros));
                if (!GuestCopyOut_nid_no_patch(static_cast<char*>(result) + offset, zeros, chunk)) GuestFault_nid_no_patch("sceLibcMspaceCalloc_nid_postfix");
                offset += chunk;
            }
        } catch (...) {
            Release(*arena, arena->chunks.find(reinterpret_cast<std::uintptr_t>(result)));
            throw;
        }
    }
    return result;
}

void* APS5_VABI sceLibcMspaceCalloc_nid_postfix(void* handle, std::size_t count, std::size_t size) {
    return sceLibcMspaceCalloc_nid_no_patch(handle, count, size);
}

void* APS5_VABI sceLibcMspaceRealloc_nid_no_patch(void* handle, void* pointer, std::size_t size) {
    std::lock_guard lock(arenaMutex);
    auto* arena = Find(handle);
    if (!pointer) return Allocate(arena, size, Granule);
    std::map<std::uintptr_t, Chunk>::iterator chunk;
    if (!FindUsed(arena, pointer, chunk)) return nullptr;
    if (!size) { Release(*arena, chunk); return nullptr; }
    const auto needed = AlignUp(size, MinimumAlignment);
    if (needed < size) { Error(12); return nullptr; }
    const auto start = chunk->first;
    const auto capacity = chunk->second.end - start;
    if (needed <= capacity) {
        ShrinkInPlace(*arena, chunk, needed);
        return pointer;
    }
    if (ExpandInPlace(*arena, chunk, needed)) return pointer;
    void* result = Allocate(arena, size, Granule);
    if (result) {
        try {
            CopyGuestBlock(result, pointer, (std::min)(capacity, size), "sceLibcMspaceRealloc_nid_postfix");
        } catch (...) {
            Release(*arena, arena->chunks.find(reinterpret_cast<std::uintptr_t>(result)));
            throw;
        }
        Release(*arena, arena->chunks.find(start));
    }
    return result;
}

void* APS5_VABI sceLibcMspaceRealloc_nid_postfix(void* handle, void* pointer, std::size_t size) {
    return sceLibcMspaceRealloc_nid_no_patch(handle, pointer, size);
}

int APS5_VABI sceLibcMspacePosixMemalign_nid_no_patch(void* handle, void** result,
                                                   std::size_t alignment, std::size_t size) {
    if (!result || alignment < sizeof(void*) || (alignment & (alignment - 1))) return 22;
    std::lock_guard lock(arenaMutex);
    auto* arena = Find(handle, false);
    if (!arena) return 22;
    void* pointer = Allocate(arena, size, alignment, false);
    if (!pointer) return 12;
    const int savedErrno = errno;
    const bool writable = GuestCopyOut_nid_no_patch(result, &pointer, sizeof(pointer));
    errno = savedErrno;
    if (!writable) {
        Release(*arena, arena->chunks.find(reinterpret_cast<std::uintptr_t>(pointer)));
        throw std::invalid_argument("sceLibcMspacePosixMemalign: unwritable result");
    }
    return 0;
}

int APS5_VABI sceLibcMspacePosixMemalign_nid_postfix(void* handle, void** result, std::size_t alignment, std::size_t size) {
    return sceLibcMspacePosixMemalign_nid_no_patch(handle, result, alignment, size);
}

void* APS5_VABI sceLibcMspaceMemalign_nid_no_patch(void* handle, std::size_t alignment, std::size_t size) {
    if (alignment == 0 || (alignment & (alignment - 1))) {
        Error(22);
        return nullptr;
    }
    std::lock_guard lock(arenaMutex);
    return Allocate(Find(handle), size, alignment);
}

void* APS5_VABI sceLibcMspaceMemalign_nid_postfix(void* handle, std::size_t alignment, std::size_t size) {
    return sceLibcMspaceMemalign_nid_no_patch(handle, alignment, size);
}

void* APS5_VABI sceLibcMspaceAlignedAlloc_nid_postfix(void* handle, std::size_t alignment, std::size_t size) {
    return sceLibcMspaceMemalign_nid_postfix(handle, alignment, size);
}

void* APS5_VABI sceLibcMspaceReallocalign_nid_no_patch(void* handle, void* pointer, std::size_t alignment, std::size_t size) {
    if (alignment >> 63) return nullptr;
    const auto effective = std::bit_ceil(std::max<std::size_t>(alignment, MinimumAlignment));
    std::lock_guard lock(arenaMutex);
    auto* arena = Find(handle);
    if (!pointer) return Allocate(arena, size, effective);
    std::map<std::uintptr_t, Chunk>::iterator chunk;
    if (!FindUsed(arena, pointer, chunk)) return nullptr;
    const auto needed = AlignUp(std::max<std::size_t>(size, 1), MinimumAlignment);
    if (needed < size) { Error(12); return nullptr; }
    const auto start = chunk->first;
    const auto capacity = chunk->second.end - start;
    if ((start & (effective - 1)) == 0 && (needed <= capacity || ExpandInPlace(*arena, chunk, needed))) {
        ShrinkInPlace(*arena, chunk, needed);
        return pointer;
    }
    void* result = Allocate(arena, size, effective);
    if (result) {
        try {
            CopyGuestBlock(result, pointer, (std::min)(capacity, size), "sceLibcMspaceReallocalign_nid_postfix");
        } catch (...) {
            Release(*arena, arena->chunks.find(reinterpret_cast<std::uintptr_t>(result)));
            throw;
        }
        Release(*arena, arena->chunks.find(start));
    }
    return result;
}

void* APS5_VABI sceLibcMspaceReallocalign_nid_postfix(void* handle, void* pointer, std::size_t alignment, std::size_t size) {
    return sceLibcMspaceReallocalign_nid_no_patch(handle, pointer, alignment, size);
}

int APS5_VABI sceLibcMspaceMallocStats_nid_no_patch(void* handle, MallocManagedSize* stats) {
    return FillStats("sceLibcMspaceMallocStats", handle, stats);
}

int APS5_VABI sceLibcMspaceMallocStats_nid_postfix(void* handle, MallocManagedSize* stats) {
    return sceLibcMspaceMallocStats_nid_no_patch(handle, stats);
}

int APS5_VABI sceLibcMspaceMallocStatsFast_nid_no_patch(void* handle, MallocManagedSize* stats) {
    return FillStats("sceLibcMspaceMallocStatsFast", handle, stats);
}

int APS5_VABI sceLibcMspaceMallocStatsFast_nid_postfix(void* handle, MallocManagedSize* stats) {
    return sceLibcMspaceMallocStatsFast_nid_no_patch(handle, stats);
}

int APS5_VABI sceLibcMspaceIsHeapEmpty_nid_postfix(void* handle) {
    std::lock_guard lock(arenaMutex);
    const auto* arena = Find(handle, false);
    return arena && arena->inUse == 0 ? 1 : 0;
}

std::size_t APS5_VABI sceLibcMspaceMallocUsableSize_nid_no_patch(const void* pointer) {
    if (!pointer) return 0;
    std::lock_guard lock(arenaMutex);
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    auto arena = std::upper_bound(arenas.begin(), arenas.end(), address,
                                  [](std::uintptr_t key, const auto& entry) { return key < entry.first; });
    while (arena != arenas.begin()) {
        --arena;
        if (address >= arena->second->end) continue;
        const auto found = arena->second->chunks.find(address);
        if (found != arena->second->chunks.end() && found->second.used) return found->second.end - found->first;
    }
    Error(22);
    return 0;
}

std::size_t APS5_VABI sceLibcMspaceMallocUsableSize_nid_postfix(const void* pointer) {
    return sceLibcMspaceMallocUsableSize_nid_no_patch(pointer);
}

void* APS5_VABI sceLibcPafMspaceCreate_nid_postfix(const char* name, void* base, std::size_t size, unsigned flags, const void* options) {
    if (options) throw std::runtime_error("sceLibcPafMspaceCreate: creation options are not supported");
    return sceLibcMspaceCreate_nid_postfix(name, base, size, flags);
}

int APS5_VABI sceLibcPafMspaceDestroy_nid_postfix(void* handle) {
    return sceLibcMspaceDestroy_nid_postfix(handle);
}

void* APS5_VABI sceLibcPafMspaceMalloc_nid_postfix(void* handle, std::size_t size, const void* owner) {
    (void)owner;
    return sceLibcMspaceMalloc_nid_postfix(handle, size);
}

void* APS5_VABI sceLibcPafMspaceMemalign_nid_postfix(void* handle, std::size_t alignment, std::size_t size, const void* owner) {
    (void)owner;
    return sceLibcMspaceMemalign_nid_postfix(handle, alignment, size);
}

void APS5_VABI sceLibcPafMspaceFree_nid_postfix(void* handle, void* pointer, const void* owner) {
    (void)owner;
    sceLibcMspaceFree_nid_postfix(handle, pointer);

}

void* APS5_VABI sceLibcPafMspaceCalloc_nid_postfix(void* handle, std::size_t count, std::size_t size, const void* owner) {
    (void)owner;
    return sceLibcMspaceCalloc_nid_postfix(handle, count, size);
}

void* APS5_VABI sceLibcPafMspaceRealloc_nid_postfix(void* handle, void* pointer, std::size_t size, const void* owner) {
    (void)owner;
    return sceLibcMspaceRealloc_nid_postfix(handle, pointer, size);
}

void* APS5_VABI sceLibcPafMspaceReallocalign_nid_postfix(void* handle, void* pointer, std::size_t alignment, std::size_t size, const void* owner) {
    (void)owner;
    return sceLibcMspaceReallocalign_nid_postfix(handle, pointer, alignment, size);
}

int APS5_VABI sceLibcPafMspacePosixMemalign_nid_postfix(void* handle, void** result, std::size_t alignment, std::size_t size, const void* owner) {
    (void)owner;
    return sceLibcMspacePosixMemalign_nid_postfix(handle, result, alignment, size);
}

int APS5_VABI sceLibcPafMspaceMallocStats_nid_postfix(void* handle, MallocManagedSize* stats) {
    return sceLibcMspaceMallocStats_nid_postfix(handle, stats);
}

int APS5_VABI sceLibcPafMspaceMallocStatsFast_nid_postfix(void* handle, MallocManagedSize* stats) {
    return sceLibcMspaceMallocStatsFast_nid_postfix(handle, stats);
}

int APS5_VABI sceLibcPafMspaceIsHeapEmpty_nid_postfix(void* handle) {
    return sceLibcMspaceIsHeapEmpty_nid_postfix(handle);
}
}
