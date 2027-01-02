#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <functional>
#include <memory>
#include <new>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#if defined(__linux__)
#include <fcntl.h>
#include <link.h>
#include <sys/mman.h>
#include <unistd.h>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#elif defined(__EMSCRIPTEN__)
#include <link.h>
#include <sys/mman.h>
#include <unistd.h>
#elif defined(__APPLE__)
#include "prx/libc/include/specifics/linux/ElfTypes.hpp"
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <string>
#include <sys/mman.h>
#include <unistd.h>
#else
#include <windows.h>
#include "prx/libc/include/WindowsDescriptor.hpp"

static constexpr int PROT_NONE = 0;
static constexpr int PROT_READ = 1;
static constexpr int PROT_WRITE = 2;
static constexpr int PROT_EXEC = 4;
static constexpr int MAP_PRIVATE = 0x02;
static constexpr int MAP_ANONYMOUS = 0x20;
static constexpr int MAP_FIXED = 0x10;
static void* const MAP_FAILED = reinterpret_cast<void*>(-1);

static DWORD WinProtFromPosix(int prot) {
    if (prot == PROT_NONE) return PAGE_NOACCESS;
    if ((prot & PROT_EXEC) && (prot & PROT_WRITE)) return PAGE_EXECUTE_READWRITE;
    if ((prot & PROT_EXEC) && (prot & PROT_READ)) return PAGE_EXECUTE_READ;
    if (prot & PROT_EXEC) return PAGE_EXECUTE;
    if (prot & PROT_WRITE) return PAGE_READWRITE;
    return PAGE_READONLY;
}

// Guest mappings share libc's guest address space arena so they stay inside the PS5 map area.
struct KernelArena {
    static KernelArena& Get() {
        static KernelArena arena;
        return arena;
    }
    bool Contains(const void* pointer, size_t len) const { return GuestArena::GuestArenaContains_nid_postfix(pointer, len); }
    bool Owns(const void* pointer, size_t len) const { return Contains(pointer, len) && !GuestArena::GuestArenaHostRegionOverlaps_nid_postfix(reinterpret_cast<std::uintptr_t>(pointer), len); }
    void* Allocate(size_t len, size_t alignment) { return GuestArena::GuestArenaAllocate_nid_postfix(len, alignment); }
    void MarkUsed(const void* pointer, size_t len) { GuestArena::GuestArenaMarkUsed_nid_postfix(pointer, len); }
    void Release(const void* pointer, size_t len) { GuestArena::GuestArenaRelease_nid_postfix(pointer, len); }
};

static void CommitArenaRange(void* addr, size_t len, DWORD winProt) {
    GuestArena::GuestArenaCommit_nid_postfix(addr, len, winProt, PS5_PAGE_SIZE);
}

static std::mutex g_pastEndLock;
static std::map<std::uintptr_t, std::uintptr_t> g_pastEnd;
static std::atomic<bool> g_pastEndUsed{false};

static void ErasePastEndLocked(std::uintptr_t start, std::uintptr_t end) {
    auto it = g_pastEnd.lower_bound(start);
    if (it != g_pastEnd.begin() && std::prev(it)->second > start) --it;
    while (it != g_pastEnd.end() && it->first < end) {
        const auto rangeStart = it->first;
        const auto rangeEnd = it->second;
        it = g_pastEnd.erase(it);
        if (rangeStart < start) g_pastEnd.emplace(rangeStart, start);
        if (rangeEnd > end) it = g_pastEnd.emplace(end, rangeEnd).first;
    }
}

static void ErasePastEnd(const void* addr, size_t len) {
    if (!g_pastEndUsed.load(std::memory_order_acquire)) return;
    const auto start = reinterpret_cast<std::uintptr_t>(addr);
    std::lock_guard lock(g_pastEndLock);
    ErasePastEndLocked(start, start + len);
}

static std::vector<std::pair<std::uintptr_t, std::uintptr_t>> OutsidePastEnd(std::uintptr_t start, std::uintptr_t end) {
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> pieces;
    if (!g_pastEndUsed.load(std::memory_order_acquire)) {
        pieces.emplace_back(start, end);
        return pieces;
    }
    std::lock_guard lock(g_pastEndLock);
    auto cursor = start;
    auto it = g_pastEnd.lower_bound(start);
    if (it != g_pastEnd.begin() && std::prev(it)->second > start) --it;
    for (; it != g_pastEnd.end() && it->first < end; ++it) {
        if (it->first > cursor) pieces.emplace_back(cursor, it->first);
        cursor = std::max(cursor, it->second);
    }
    if (cursor < end) pieces.emplace_back(cursor, end);
    return pieces;
}

void MarkFileMappingPastEnd(void* addr, size_t len) {
    GuestArena::GuestArenaReset_nid_postfix(addr, len);
    const auto start = reinterpret_cast<std::uintptr_t>(addr);
    std::lock_guard lock(g_pastEndLock);
    ErasePastEndLocked(start, start + len);
    g_pastEnd.emplace(start, start + len);
    g_pastEndUsed.store(true, std::memory_order_release);
}

bool FileMappingPastEnd(std::uintptr_t address) {
    if (!g_pastEndUsed.load(std::memory_order_acquire)) return false;
    std::lock_guard lock(g_pastEndLock);
    const auto it = g_pastEnd.upper_bound(address);
    return it != g_pastEnd.begin() && std::prev(it)->second > address;
}

static void* mmap_aligned(size_t len, int prot, size_t alignment, std::uintptr_t hint = 0) {
    auto& arena = KernelArena::Get();
    void* result = GuestArena::GuestArenaAllocateFromHint_nid_postfix(hint, len, alignment);
    if (prot != PROT_NONE) {
        try {
            CommitArenaRange(result, len, WinProtFromPosix(prot));
        } catch (...) {
            arena.Release(result, len);
            throw;
        }
    }
    return result;
}

static void* mmap(void* addr, size_t len, int prot, int flags, int, int) {
    DWORD winProt = WinProtFromPosix(prot);
    if (flags & MAP_FIXED) {
        auto& arena = KernelArena::Get();
        if (arena.Contains(addr, len)) {
            arena.MarkUsed(addr, len);
            if (prot != PROT_NONE) {
                try {
                    CommitArenaRange(addr, len, winProt);
                } catch (...) {
                    arena.Release(addr, len);
                    throw;
                }
            }
            return addr;
        }
        void* result = VirtualAlloc(addr, len, MEM_RESERVE | MEM_COMMIT, winProt);
        if (!result) throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "VirtualAlloc fixed failed");
        return result;
    }
    return mmap_aligned(len, prot, PS5_PAGE_SIZE);
}

static int munmap(void* addr, size_t len) {
    ErasePastEnd(addr, len);
    auto& arena = KernelArena::Get();
    if (arena.Contains(addr, len)) GuestArena::GuestArenaReset_nid_postfix(addr, len);
    else if (!VirtualFree(addr, len, MEM_DECOMMIT)) throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "VirtualFree decommit failed");
    if (arena.Contains(addr, len)) arena.Release(addr, len);
    return 0;
}

static int munmap_release(void* addr) {
    if (!VirtualFree(addr, 0, MEM_RELEASE))
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "VirtualFree release failed");
    return 0;
}

static void CommitReservedPages(void* addr, size_t len) {
    auto cursor = reinterpret_cast<std::uintptr_t>(addr);
    const auto end = cursor + len;
    while (cursor < end) {
        MEMORY_BASIC_INFORMATION memory{};
        if (VirtualQuery(reinterpret_cast<void*>(cursor), &memory, sizeof(memory)) != sizeof(memory))
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "VirtualQuery failed");
        const auto regionEnd = std::min(end, reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize);
        if (memory.State == MEM_RESERVE && !VirtualAlloc(reinterpret_cast<void*>(cursor), regionEnd - cursor, MEM_COMMIT, PAGE_READWRITE))
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "VirtualAlloc stack commit failed");
        cursor = regionEnd;
    }
}

static std::uintptr_t AboveStackGuard(std::uintptr_t start, std::uintptr_t end) {
    auto cursor = start;
    while (cursor < end) {
        MEMORY_BASIC_INFORMATION memory{};
        if (VirtualQuery(reinterpret_cast<void*>(cursor), &memory, sizeof(memory)) != sizeof(memory))
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "VirtualQuery failed");
        if (memory.State != MEM_RESERVE && (memory.State != MEM_COMMIT || (memory.Protect & PAGE_GUARD) == 0)) break;
        cursor = std::min(end, reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize);
    }
    return cursor;
}

static bool AtStackReserveBottom(std::uintptr_t start, std::uintptr_t end) {
    MEMORY_BASIC_INFORMATION memory{};
    if (VirtualQuery(reinterpret_cast<void*>(start), &memory, sizeof(memory)) != sizeof(memory))
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "VirtualQuery failed");
    return memory.State == MEM_RESERVE && reinterpret_cast<std::uintptr_t>(memory.AllocationBase) == start && reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize > end;
}

static int mprotect(void* addr, size_t len, int prot) {
    struct TrapFence {
        void* addr;
        size_t len;
        TrapFence(void* fencedAddr, size_t fencedLen) : addr(fencedAddr), len(fencedLen) { GuestWriteWatch::GuestWriteWatchBeginHostWrite_nid_postfix(addr, len); }
        ~TrapFence() { GuestWriteWatch::GuestWriteWatchEndHostWrite_nid_postfix(addr, len); }
    } const fence(addr, len);
    GuestArena::GuestArenaSetProtection_nid_postfix(reinterpret_cast<std::uintptr_t>(addr), len, WinProtFromPosix(prot));
    const auto start = reinterpret_cast<std::uintptr_t>(addr);
    for (const auto& [pieceStart, end] : OutsidePastEnd(start, start + len)) {
        auto* piece = reinterpret_cast<void*>(pieceStart);
        if (prot != PROT_NONE && KernelArena::Get().Owns(piece, end - pieceStart)) {
            CommitArenaRange(piece, end - pieceStart, WinProtFromPosix(prot));
            continue;
        }
        auto cursor = pieceStart;
        while (cursor < end) {
            MEMORY_BASIC_INFORMATION memory{};
            if (VirtualQuery(reinterpret_cast<void*>(cursor), &memory, sizeof(memory)) != sizeof(memory))
                throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "VirtualQuery failed");
            const auto regionEnd = std::min(end, reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize);
            if (memory.State == MEM_COMMIT) {
                DWORD old;
                if (!VirtualProtect(reinterpret_cast<void*>(cursor), regionEnd - cursor, WinProtFromPosix(prot), &old))
                    throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "VirtualProtect failed");
            } else if (prot != PROT_NONE) {
                throw std::runtime_error("mprotect of uncommitted memory outside the guest arena");
            }
            cursor = regionEnd;
        }
    }
    return 0;
}
#endif

#if defined(__linux__)
static void MapUnmappedPages(void* addr, size_t len) {
    constexpr std::uintptr_t hostPage = 0x1000;
    auto cursor = reinterpret_cast<std::uintptr_t>(addr);
    const auto end = cursor + len;
    const auto half = [&](std::size_t bytes) { return std::max<std::size_t>(hostPage, (bytes / 2) & ~(hostPage - 1)); };
    while (cursor < end) {
        auto* run = reinterpret_cast<void*>(cursor);
        auto bytes = static_cast<std::size_t>(end - cursor);
        if (::msync(run, hostPage, MS_ASYNC) == 0) {
            while (bytes > hostPage && ::msync(run, bytes, MS_ASYNC) != 0) bytes = half(bytes);
            cursor += bytes;
            continue;
        }
        void* mapped = MAP_FAILED;
        while ((mapped = ::mmap(run, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE | MAP_NORESERVE, -1, 0)) == MAP_FAILED && errno == EEXIST && bytes > hostPage) bytes = half(bytes);
        if (mapped != run) {
            const int error = mapped == MAP_FAILED ? errno : EEXIST;
            if (mapped != MAP_FAILED) ::munmap(mapped, bytes);
            throw std::system_error(error, std::generic_category(), "cannot map the unmapped pages of a host stack");
        }
        cursor += bytes;
    }
}
#endif

void UnmapRegistered(GuestAllocations::Mutation& mutation, void* addr, size_t len);

namespace {

constexpr int GuestMapFixedFlag = 0x10;
constexpr int GuestMapNoOverwrite = 0x80;
constexpr int GuestMapNoCoalesce = 0x400000;
constexpr int GuestProtGpuWrite = 0x20;
constexpr int GuestProtGpuReadWrite = 0x30;
constexpr int GuestProtCpuExecute = 0x4;

bool RegistersGpu(int prot, bool zero) {
    return !zero && (prot & GuestProtGpuReadWrite) != 0;
}

#if defined(__linux__)
void* MapAtOrAbove(std::uintptr_t start, size_t len, int prot, size_t alignment) {
    constexpr std::uintptr_t UserLimit = 0x7fff00000000ull;
    for (int attempt = 0; attempt < 8; ++attempt) {
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> used;
        std::ifstream maps("/proc/self/maps");
        std::string line;
        while (std::getline(maps, line)) {
            std::istringstream fields(line);
            std::uintptr_t begin = 0, end = 0;
            char dash = 0;
            if (fields >> std::hex >> begin >> dash >> end) used.emplace_back(begin, end);
        }
        std::sort(used.begin(), used.end());
        auto candidate = (start + alignment - 1) & ~(static_cast<std::uintptr_t>(alignment) - 1);
        for (const auto& [begin, end] : used) {
            if (end <= candidate) continue;
            if (begin >= candidate + len) break;
            candidate = (end + alignment - 1) & ~(static_cast<std::uintptr_t>(alignment) - 1);
        }
        if (candidate + len > UserLimit || candidate + len < candidate) throw std::runtime_error("No free range above the mapping address hint");
        void* result = mmap(reinterpret_cast<void*>(candidate), len, prot, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
        if (result != MAP_FAILED) return result;
        if (errno != EEXIST) throw std::system_error(errno, std::generic_category(), "Hinted mmap failed");
    }
    throw std::runtime_error("Hinted mmap kept racing with other mappings");
}
#elif defined(__APPLE__)
void* MapAtOrAbove(std::uintptr_t start, size_t len, int prot, size_t alignment) {
    auto address = static_cast<mach_vm_address_t>(start);
    const auto result = mach_vm_map(mach_task_self(), &address, len, alignment - 1, VM_FLAGS_ANYWHERE, MEMORY_OBJECT_NULL, 0, FALSE, prot, VM_PROT_ALL, VM_INHERIT_DEFAULT);
    if (result != KERN_SUCCESS) throw std::runtime_error(std::string("Hinted mach_vm_map failed: ") + mach_error_string(result));
    if (address < start) {
        mach_vm_deallocate(mach_task_self(), address, len);
        throw std::runtime_error("No free range above the mapping address hint");
    }
    return reinterpret_cast<void*>(address);
}

void* MapFixedNoReplace(void* addr, size_t len, int prot) {
    auto address = reinterpret_cast<mach_vm_address_t>(addr);
    const auto result = mach_vm_map(mach_task_self(), &address, len, 0, VM_FLAGS_FIXED, MEMORY_OBJECT_NULL, 0, FALSE, prot, VM_PROT_ALL, VM_INHERIT_DEFAULT);
    if (result == KERN_NO_SPACE) {
        errno = EEXIST;
        return MAP_FAILED;
    }
    if (result != KERN_SUCCESS) {
        errno = ENOMEM;
        return MAP_FAILED;
    }
    return reinterpret_cast<void*>(address);
}
#endif

void ValidateLength(size_t len) {
    if (len == 0 || (len & (PS5_PAGE_SIZE - 1)) != 0) {
        // return SCE_KERNEL_ERROR_EINVAL;
        throw std::invalid_argument("Memory length must be a positive multiple of the guest page size");
    }
}

size_t ValidateAlignment(size_t alignment) {
    if (alignment == 0) return PS5_PAGE_SIZE;
    if (alignment < PS5_PAGE_SIZE || (alignment & (alignment - 1)) != 0) {
        // return SCE_KERNEL_ERROR_EINVAL;
        throw std::invalid_argument("Memory alignment must be a power of two no smaller than the guest page size");
    }
    return alignment;
}

void ValidateRange(const void* addr, size_t len, size_t alignment) {
    ValidateLength(len);
    const auto start = reinterpret_cast<std::uintptr_t>(addr);
    if (!addr || (start & (alignment - 1)) != 0 || len > std::numeric_limits<std::uintptr_t>::max() - start) {
        // return SCE_KERNEL_ERROR_EINVAL;
        throw std::invalid_argument("Invalid memory address, alignment or range");
    }
}

int LinuxProtFromSce(int prot) {
    if ((prot & ~0x3F7) != 0) {
        // return SCE_KERNEL_ERROR_EINVAL;
        throw std::invalid_argument("Unsupported memory protection bits: " + std::to_string(prot));
    }
    int result = PROT_NONE;
    if (prot & 0x113) result |= PROT_READ;
    if (prot & 0x222) result |= PROT_READ | PROT_WRITE;
    if (prot & 4) result |= PROT_READ | PROT_EXEC;
    return result;
}

bool TraceEnabled() {
    static const bool enabled = std::getenv("APS5_TRACE_MEMORY") != nullptr;
    return enabled;
}

void Trace(const char* format, ...) {
    if (!TraceEnabled()) return;
    va_list args;
    va_start(args, format);
#ifdef _WIN32
    _lock_file(stderr);
#else
    flockfile(stderr);
#endif
    std::fprintf(stderr, "[memory] ");
    std::vfprintf(stderr, format, args);
    std::fputc('\n', stderr);
#ifdef _WIN32
    _unlock_file(stderr);
#else
    funlockfile(stderr);
#endif
    va_end(args);
}

#if defined(__linux__)
int PhysicalFile() {
    static const int file = [] {
        const int created = memfd_create("direct memory", MFD_CLOEXEC | MFD_ALLOW_SEALING);
        if (created < 0) throw std::system_error(errno, std::generic_category(), "create direct memory backing");
        if (ftruncate(created, static_cast<off_t>(DIRECT_MEMORY_SIZE)) != 0 || fcntl(created, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW) != 0) {
            const int error = errno;
            ::close(created);
            throw std::system_error(error, std::generic_category(), "size direct memory backing");
        }
        return created;
    }();
    return file;
}

std::byte* PhysicalView() {
    static std::byte* const view = []() -> std::byte* {
        const int previousErrno = errno;
        void* mapped = ::mmap(nullptr, DIRECT_MEMORY_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_NORESERVE, PhysicalFile(), 0);
        if (mapped == MAP_FAILED) {
            errno = previousErrno;
            return nullptr;
        }
        ::madvise(mapped, DIRECT_MEMORY_SIZE, MADV_DONTDUMP);
        return static_cast<std::byte*>(mapped);
    }();
    return view;
}

void ZeroPhysicalRun(std::uint64_t offset, std::size_t bytes) {
    if (auto* view = PhysicalView()) {
        std::memset(view + offset, 0, bytes);
        return;
    }
    void* mapped = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, PhysicalFile(), static_cast<off_t>(offset));
    if (mapped == MAP_FAILED) throw std::system_error(errno, std::generic_category(), "map reused direct memory");
    std::memset(mapped, 0, bytes);
    ::munmap(mapped, bytes);
}

std::vector<bool>& PhysicalUsed();

void ZeroReusedPhysical(std::uint64_t start, std::size_t bytes) {
    const auto first = start / PS5_PAGE_SIZE;
    const auto count = bytes / PS5_PAGE_SIZE;
    for (std::size_t page = 0; page < count;) {
        if (!PhysicalUsed()[first + page]) {
            PhysicalUsed()[first + page] = true;
            ++page;
            continue;
        }
        std::size_t run = 0;
        while (page + run < count && PhysicalUsed()[first + page + run]) ++run;
        ZeroPhysicalRun((first + page) * PS5_PAGE_SIZE, run * PS5_PAGE_SIZE);
        page += run;
    }
}
#endif

#ifdef _WIN32
bool SectionPoolEnabled() {
    static const bool enabled = std::getenv("APS5_NO_DIRECT_MEMORY_SECTION_POOL") == nullptr;
    return enabled;
}

class SectionPool {
public:
    static SectionPool& Get() {
        static auto* pool = new SectionPool;
        return *pool;
    }

    HANDLE Take(std::size_t bytes) {
        std::lock_guard lock(mutex);
        const auto found = sections.find(bytes);
        if (found == sections.end() || found->second.empty()) return nullptr;
        const auto section = found->second.back();
        found->second.pop_back();
        --count;
        pooledBytes -= bytes;
        return section;
    }

    bool Keep(HANDLE section, std::size_t bytes) noexcept {
        if (bytes > MaxSectionBytes) return false;
        std::lock_guard lock(mutex);
        if (count == MaxSections || bytes > MaxPooledBytes - pooledBytes) return false;
        try {
            sections[bytes].push_back(section);
        } catch (const std::bad_alloc&) {
            return false;
        }
        ++count;
        pooledBytes += bytes;
        return true;
    }

private:
    static constexpr std::size_t MaxSections = 256;
    static constexpr std::size_t MaxSectionBytes = 16u << 20;
    static constexpr std::size_t MaxPooledBytes = 256u << 20;
    std::mutex mutex;
    std::map<std::size_t, std::vector<HANDLE>> sections;
    std::size_t count = 0;
    std::size_t pooledBytes = 0;
};
#endif

class PhysicalBacking {
public:
    PhysicalBacking(std::size_t bytes, std::uint64_t start) : bytes(bytes) {
#if defined(__EMSCRIPTEN__)
        static_cast<void>(start);
#elif defined(_WIN32)
        static_cast<void>(start);
        const auto size = static_cast<std::uint64_t>(bytes);
        if (SectionPoolEnabled()) section = SectionPool::Get().Take(bytes);
        if (!section) section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, static_cast<DWORD>(size >> 32), static_cast<DWORD>(size), nullptr);
        if (!section) {
            const auto error = static_cast<int>(GetLastError());
            char message[96];
            std::snprintf(message, sizeof(message), "create direct memory backing of 0x%llx bytes (%llu MiB)", static_cast<unsigned long long>(size), static_cast<unsigned long long>((size + 0xFFFFF) >> 20));
            throw std::system_error(error, std::system_category(), message);
        }
#elif defined(__APPLE__)
        static_cast<void>(start);
        memory_object_size_t size = bytes;
        const auto result = mach_make_memory_entry_64(mach_task_self(), &size, 0, MAP_MEM_NAMED_CREATE | VM_PROT_ALL, &entry, MACH_PORT_NULL);
        if (result != KERN_SUCCESS) throw std::runtime_error(std::string("create direct memory backing: ") + mach_error_string(result));
#else
        file = PhysicalFile();
        fileOffset = start;
        ZeroReusedPhysical(start, bytes);
#endif
    }

#if defined(__linux__)
    int File() const { return file; }
    void* HostWriteData(std::uint64_t offset, std::size_t length) {
        if (offset > bytes || length > bytes - offset) return nullptr;
        if (hostWriteView == nullptr) {
            auto* mapped = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, file, static_cast<off_t>(fileOffset));
            if (mapped == MAP_FAILED) throw std::system_error(errno, std::generic_category(), "Direct memory write view mmap failed");
            hostWriteView = mapped;
        }
        return static_cast<std::byte*>(hostWriteView) + offset;
    }
    std::uint64_t FileOffset() const { return fileOffset; }
#endif

    ~PhysicalBacking() {
#if defined(__EMSCRIPTEN__)
#elif defined(_WIN32)
        if (!SectionPoolEnabled()) {
            GuestArena::GuestArenaForgetSection_nid_postfix(section);
            CloseHandle(section);
        } else if (!GuestArena::GuestArenaForgetReusableSection_nid_no_patch(section) || !SectionPool::Get().Keep(section, bytes)) {
            CloseHandle(section);
        }
#elif defined(__APPLE__)
        mach_port_deallocate(mach_task_self(), entry);
#else
        if (hostWriteView != nullptr) ::munmap(hostWriteView, bytes);
#endif
    }

    PhysicalBacking(const PhysicalBacking&) = delete;
    PhysicalBacking& operator=(const PhysicalBacking&) = delete;

    void Map(std::uintptr_t address, std::size_t bytes, std::uint64_t offset, int protection) const {
#if defined(__EMSCRIPTEN__)
        static_cast<void>(offset);
        static_cast<void>(protection);
        GuestArena::GuestArenaCommit_nid_postfix(reinterpret_cast<void*>(address), bytes, 0x04, PS5_PAGE_SIZE);
#elif defined(_WIN32)
        GuestArena::GuestArenaMapDirect_nid_postfix(reinterpret_cast<void*>(address), bytes, section, offset, WinProtFromPosix(protection));
#elif defined(__APPLE__)
        auto target = static_cast<mach_vm_address_t>(address);
        const auto result = mach_vm_map(mach_task_self(), &target, bytes, 0, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE, entry, offset, FALSE, protection, VM_PROT_ALL, VM_INHERIT_SHARE);
        if (result != KERN_SUCCESS) throw std::runtime_error(std::string("map direct memory backing: ") + mach_error_string(result));
#else
        if (::mmap(reinterpret_cast<void*>(address), bytes, protection, MAP_SHARED | MAP_FIXED, file, static_cast<off_t>(fileOffset + offset)) == MAP_FAILED) throw std::system_error(errno, std::generic_category(), "map direct memory backing");
#endif
    }

private:
    std::size_t bytes;
#if defined(__EMSCRIPTEN__)
#elif defined(_WIN32)
    HANDLE section = nullptr;
#elif defined(__APPLE__)
    mach_port_t entry = MACH_PORT_NULL;
#else
    int file = -1;
    void* hostWriteView = nullptr;
    std::uint64_t fileOffset = 0;
#endif
};

struct PhysicalPage {
    std::shared_ptr<PhysicalBacking> backing;
    std::uint64_t offset;
};

struct PhysicalBlock {
    std::uint64_t end;
    std::uint64_t base;
    std::shared_ptr<PhysicalBacking> backing;
};

struct DirectMapping {
    std::uintptr_t end;
    std::uint64_t phys;
    int nativeProtection;
    std::shared_ptr<PhysicalBacking> backing;
};

struct PhysicalSpan {
    std::uint64_t end;
    std::vector<std::uintptr_t> bases;
};

struct ProtectedRange {
    std::uintptr_t end;
    int prot;
    std::uint64_t map = 0;
    bool nativeUnknown = false;
};

struct ProtectionLimit {
    std::uint64_t end;
    int prot;
};

struct ReservationRange {
    std::uintptr_t end;
    std::uint64_t mappingSerial;
    std::uint64_t id;
};

using ReservationRanges = std::map<std::uintptr_t, ReservationRange>;

struct DirectMemoryState {
#if defined(__linux__)
    std::vector<bool> physicalUsed = std::vector<bool>(DIRECT_MEMORY_SIZE / PS5_PAGE_SIZE);
#endif
    std::map<std::uint64_t, PhysicalSpan> physicalSpans;
    std::mutex directLock;
    std::map<std::uint64_t, PhysicalBlock> physBlocks;
    std::map<std::uint64_t, PhysicalPage> physPages;
    std::map<std::uintptr_t, DirectMapping> directMappings;
    std::map<std::uint64_t, std::uint64_t> releaseClaims;
    std::map<std::uint64_t, ProtectionLimit> protectionLimits;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> mapHolds;
#ifdef _WIN32
    std::condition_variable mapHoldEnded;
#endif
    std::mutex protectionLock;
    std::map<std::uintptr_t, ProtectedRange> protections;
    bool gpuMapped = false;
    std::uint64_t lastMap = 0;
    std::mutex reservationLock;
    ReservationRanges reservations;
    ReservationRanges poolCommits;
    std::uint64_t lastReservationId = 0;
};

DirectMemoryState& MemoryState() {
    static auto* state = new DirectMemoryState;
    return *state;
}

#if defined(__linux__)
std::vector<bool>& PhysicalUsed() { return MemoryState().physicalUsed; }
#endif

auto& g_directLock = MemoryState().directLock;
auto& g_physBlocks = MemoryState().physBlocks;
auto& g_physPages = MemoryState().physPages;
auto& g_directMappings = MemoryState().directMappings;
auto& g_releaseClaims = MemoryState().releaseClaims;
auto& g_protectionLimits = MemoryState().protectionLimits;
auto& g_mapHolds = MemoryState().mapHolds;
auto& g_physicalSpans = MemoryState().physicalSpans;
auto& g_protectionLock = MemoryState().protectionLock;
auto& g_protections = MemoryState().protections;
auto& g_gpuMapped = MemoryState().gpuMapped;
auto& g_reservationLock = MemoryState().reservationLock;
auto& g_reservations = MemoryState().reservations;
auto& g_poolCommits = MemoryState().poolCommits;

void SplitProtectionLimit(std::uint64_t at) {
    auto limit = g_protectionLimits.upper_bound(at);
    if (limit == g_protectionLimits.begin()) return;
    --limit;
    if (limit->first == at || limit->second.end <= at) return;
    g_protectionLimits.emplace_hint(std::next(limit), at, ProtectionLimit{limit->second.end, limit->second.prot});
    limit->second.end = at;
}

void EraseProtectionLimits(std::uint64_t first, std::uint64_t last) {
    SplitProtectionLimit(first);
    SplitProtectionLimit(last);
    g_protectionLimits.erase(g_protectionLimits.lower_bound(first), g_protectionLimits.lower_bound(last));
}

void SplitPhysicalSpan(std::uint64_t at) {
    auto span = g_physicalSpans.upper_bound(at);
    if (span == g_physicalSpans.begin()) return;
    --span;
    if (span->first == at || span->second.end <= at) return;
    g_physicalSpans.emplace_hint(std::next(span), at, PhysicalSpan{span->second.end, span->second.bases});
    span->second.end = at;
}

std::map<std::uintptr_t, DirectMapping>::iterator RemoveMapping(std::map<std::uintptr_t, DirectMapping>::iterator mapping);

std::map<std::uintptr_t, DirectMapping>::iterator InsertMapping(std::uintptr_t base, DirectMapping mapping) {
    const auto [inserted, added] = g_directMappings.emplace(base, std::move(mapping));
    if (!added) throw std::runtime_error("direct mapping inserted over a live one");
    const auto first = inserted->second.phys;
    const auto last = first + (inserted->second.end - base);
    try {
        SplitPhysicalSpan(first);
        SplitPhysicalSpan(last);
        auto span = g_physicalSpans.lower_bound(first);
        for (auto cursor = first; cursor < last; ++span) {
            if (span == g_physicalSpans.end() || span->first > cursor) span = g_physicalSpans.emplace_hint(span, cursor, PhysicalSpan{span == g_physicalSpans.end() ? last : std::min(last, span->first), {}});
            auto& bases = span->second.bases;
            bases.insert(std::upper_bound(bases.begin(), bases.end(), base), base);
            cursor = span->second.end;
        }
    } catch (...) {
        RemoveMapping(inserted);
        throw;
    }
    return inserted;
}

void ForgetSpans(std::uintptr_t base, std::uint64_t first, std::uint64_t last) {
    for (auto span = g_physicalSpans.lower_bound(first); span != g_physicalSpans.end() && span->first < last;) {
        auto& bases = span->second.bases;
        std::erase(bases, base);
        span = bases.empty() ? g_physicalSpans.erase(span) : std::next(span);
    }
    for (auto span = g_physicalSpans.lower_bound(first); span != g_physicalSpans.end() && span->first <= last;) {
        if (span != g_physicalSpans.begin()) {
            const auto before = std::prev(span);
            if (before->second.end == span->first && before->second.bases == span->second.bases) {
                before->second.end = span->second.end;
                span = g_physicalSpans.erase(span);
                continue;
            }
        }
        ++span;
    }
}

std::map<std::uintptr_t, DirectMapping>::iterator RemoveMapping(std::map<std::uintptr_t, DirectMapping>::iterator mapping) {
    ForgetSpans(mapping->first, mapping->second.phys, mapping->second.phys + (mapping->second.end - mapping->first));
    return g_directMappings.erase(mapping);
}

std::vector<std::uintptr_t> MappingsSharingPhys(std::uint64_t first, std::uint64_t last) {
    std::vector<std::uintptr_t> bases;
    for (auto span = g_physicalSpans.lower_bound(first); span != g_physicalSpans.end() && span->first < last; ++span) bases.insert(bases.end(), span->second.bases.begin(), span->second.bases.end());
    if (auto span = g_physicalSpans.lower_bound(first); span != g_physicalSpans.begin() && (--span)->second.end > first) bases.insert(bases.end(), span->second.bases.begin(), span->second.bases.end());
    std::sort(bases.begin(), bases.end());
    bases.erase(std::unique(bases.begin(), bases.end()), bases.end());
    return bases;
}

void EraseMappings(std::uintptr_t start, std::uintptr_t end) {
    auto it = g_directMappings.lower_bound(start);
    if (it != g_directMappings.begin() && std::prev(it)->second.end > start) --it;
    if (it == g_directMappings.end() || it->first >= end) return;
#if defined(__linux__)
    GuestWriteWatch::GuestWriteWatchHandOverWrites_nid_postfix(start, end - start);
#endif
    const auto headPhys = it->second.phys + (start - it->first);
    if (it->first < start) SplitPhysicalSpan(headPhys);
    const auto& [lastBase, last] = *std::prev(g_directMappings.lower_bound(end));
    if (last.end > end) InsertMapping(end, DirectMapping{last.end, last.phys + end - lastBase, last.nativeProtection, last.backing});
    if (it->first < start) {
        ForgetSpans(it->first, headPhys, it->second.phys + (it->second.end - it->first));
        it->second.end = start;
        ++it;
    }
    while (it != g_directMappings.end() && it->first < end) it = RemoveMapping(it);
}

void SplitPhysicalBlock(std::uint64_t at) {
    auto block = g_physBlocks.upper_bound(at);
    if (block == g_physBlocks.begin()) return;
    --block;
    if (block->first == at || block->second.end <= at) return;
    g_physBlocks.emplace_hint(std::next(block), at, PhysicalBlock{block->second.end, block->second.base, block->second.backing});
    block->second.end = at;
}

void ErasePhysMappings(std::uint64_t first, std::uint64_t last) {
    for (const auto base : MappingsSharingPhys(first, last)) {
        const auto it = g_directMappings.find(base);
        if (it == g_directMappings.end()) continue;
        const auto mapping = it->second;
        const auto mappingLast = mapping.phys + (mapping.end - base);
        if (mapping.phys >= last || mappingLast <= first) continue;
        RemoveMapping(it);
        if (mapping.phys < first) {
            const auto keep = first - mapping.phys;
            InsertMapping(base, DirectMapping{base + keep, mapping.phys, mapping.nativeProtection, mapping.backing});
        }
        if (mappingLast > last) {
            const auto skip = last - mapping.phys;
            InsertMapping(base + skip, DirectMapping{mapping.end, last, mapping.nativeProtection, mapping.backing});
        }
    }
}

std::optional<std::uint64_t> FirstUnallocatedPage(std::uint64_t phys, std::size_t len) {
    const auto last = phys + len;
    auto it = g_physBlocks.upper_bound(phys);
    if (it != g_physBlocks.begin()) --it;
    for (auto cursor = phys; cursor < last;) {
        if (it == g_physBlocks.end() || it->first > cursor || it->second.end <= cursor) return cursor;
        cursor = std::min(last, it->second.end);
        ++it;
    }
    return std::nullopt;
}

void ValidatePhysicalRange(std::uint64_t phys, std::size_t len) {
    const auto missing = FirstUnallocatedPage(phys, len);
    if (!missing) return;
    char message[160];
    std::snprintf(message, sizeof(message), "direct memory range 0x%llx+0x%zx references unallocated physical page 0x%llx", static_cast<unsigned long long>(phys), len, static_cast<unsigned long long>(*missing));
    throw std::invalid_argument(message);
}

bool ReleasingLocked(std::uint64_t first, std::uint64_t last, std::uint64_t* claimEnd = nullptr) {
    auto claim = g_releaseClaims.lower_bound(last);
    if (claim == g_releaseClaims.begin()) return false;
    --claim;
    if (claim->second <= first) return false;
    if (claimEnd) *claimEnd = claim->second;
    return true;
}

bool MapHeldLocked(std::uint64_t first, std::uint64_t last) {
    return std::any_of(g_mapHolds.begin(), g_mapHolds.end(), [&](const auto& hold) { return hold.first < last && first < hold.second; });
}

class DirectMapHold {
public:
    DirectMapHold(std::uint64_t first, std::uint64_t last) : first(first), last(last) {
        std::unique_lock lock(g_directLock);
#ifdef _WIN32
        MemoryState().mapHoldEnded.wait(lock, [&] { return !MapHeldLocked(first, last); });
#endif
        if (FirstUnallocatedPage(first, last - first) || ReleasingLocked(first, last)) return;
        g_mapHolds.emplace_back(first, last);
        held = true;
    }

    ~DirectMapHold() {
        if (!held) return;
        {
            std::lock_guard lock(g_directLock);
            g_mapHolds.erase(std::find(g_mapHolds.begin(), g_mapHolds.end(), std::pair{first, last}));
        }
#ifdef _WIN32
        MemoryState().mapHoldEnded.notify_all();
#endif
        DirectMemoryWakeReleaseClaims();
    }

    DirectMapHold(const DirectMapHold&) = delete;
    DirectMapHold& operator=(const DirectMapHold&) = delete;

    explicit operator bool() const { return held; }

private:
    std::uint64_t first;
    std::uint64_t last;
    bool held = false;
};

void RequireNotReleasing(std::uint64_t phys, std::size_t len) {
    if (!ReleasingLocked(phys, phys + len)) return;
    char message[160];
    std::snprintf(message, sizeof(message), "direct memory range 0x%llx+0x%zx is being released", static_cast<unsigned long long>(phys), len);
    throw std::invalid_argument(message);
}

#if defined(__linux__) || defined(__APPLE__)
void WatchMapping(std::uintptr_t address, std::size_t len) {
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(reinterpret_cast<const void*>(address), len);
    const auto end = address + len;
    auto added = g_directMappings.lower_bound(address);
    if (added != g_directMappings.begin() && std::prev(added)->second.end > address) --added;
    for (; added != g_directMappings.end() && added->first < end; ++added) {
        const auto low = std::max<std::uintptr_t>(added->first, address);
        const auto high = std::min<std::uintptr_t>(added->second.end, end);
        const auto addedPhys = added->second.phys + (low - added->first);
        const auto addedPhysEnd = addedPhys + (high - low);
        for (const auto base : MappingsSharingPhys(addedPhys, addedPhysEnd)) {
            const auto& other = g_directMappings.at(base);
            if (base == added->first || (base >= address && base < end) || other.backing != added->second.backing) continue;
            const auto first = std::max(addedPhys, other.phys);
            const auto last = std::min(addedPhysEnd, other.phys + (other.end - base));
            if (first >= last) continue;
            const auto* addedAt = reinterpret_cast<const void*>(low + (first - addedPhys));
            const auto* otherAt = reinterpret_cast<const void*>(base + (first - other.phys));
            if (GuestWriteWatch::GuestWriteWatchAlias_nid_postfix(addedAt, otherAt, last - first)) continue;
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(addedAt, last - first);
            if (GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(otherAt, last - first)) {
                GuestAllocations::GuestAllocationsInvalidate_nid_postfix(reinterpret_cast<std::uintptr_t>(otherAt), last - first);
            }
        }
    }
}
#endif

#if defined(__linux__)
struct FlexibleDescriptor {
    explicit FlexibleDescriptor(int file) : file(file) {}
    FlexibleDescriptor(const FlexibleDescriptor&) = delete;
    FlexibleDescriptor& operator=(const FlexibleDescriptor&) = delete;
    ~FlexibleDescriptor() { ::close(file); }
    int file;
};

struct FlexibleFile {
    std::uintptr_t end = 0;
    std::uint64_t offset = 0;
    std::shared_ptr<FlexibleDescriptor> descriptor;
};

std::mutex g_flexibleFilesLock;
std::map<std::uintptr_t, FlexibleFile> g_flexibleFiles;
thread_local bool t_mapFlexible = false;

void ForgetFlexibleFiles(std::uintptr_t start, std::uintptr_t end) {
    std::lock_guard lock(g_flexibleFilesLock);
    auto it = g_flexibleFiles.upper_bound(start);
    if (it != g_flexibleFiles.begin() && std::prev(it)->second.end > start) --it;
    while (it != g_flexibleFiles.end() && it->first < end) {
        const auto rangeStart = it->first;
        const auto entry = it->second;
        it = g_flexibleFiles.erase(it);
        const auto cutStart = std::max(start, rangeStart);
        const auto cutEnd = std::min(end, entry.end);
        if (rangeStart < cutStart) g_flexibleFiles[rangeStart] = FlexibleFile{cutStart, entry.offset, entry.descriptor};
        if (cutEnd < entry.end) it = g_flexibleFiles.emplace(cutEnd, FlexibleFile{entry.end, entry.offset + (cutEnd - rangeStart), entry.descriptor}).first;
        if (fallocate(entry.descriptor->file, FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE, static_cast<off_t>(entry.offset + (cutStart - rangeStart)), static_cast<off_t>(cutEnd - cutStart)) != 0) {
            static std::atomic<std::uint64_t> failures{0};
            const auto count = failures.fetch_add(1, std::memory_order_relaxed) + 1;
            if (count <= 5 || (count & (count - 1)) == 0) std::fprintf(stderr, "[memory] flexible memory 0x%llx+0x%llx keeps its backing pages until its file closes: fallocate failed (%s); %llu such releases\n", static_cast<unsigned long long>(cutStart), static_cast<unsigned long long>(cutEnd - cutStart), std::strerror(errno), static_cast<unsigned long long>(count));
        }
    }
}

void RegisterSharedBacking();

void BackFlexibleMapping(void* mapped, size_t len, int prot) {
    constexpr std::size_t ChunkBytes = std::size_t{64} << 20u;
    constexpr std::size_t HugePageBytes = std::size_t{2} << 20u;
    const auto start = reinterpret_cast<std::uintptr_t>(mapped);
    const auto stayAnonymous = [&](const char* step, int error) {
        ForgetFlexibleFiles(start, start + len);
        static std::atomic<std::uint64_t> fallbacks{0};
        const auto count = fallbacks.fetch_add(1, std::memory_order_relaxed) + 1;
        if (count <= 5 || (count & (count - 1)) == 0) std::fprintf(stderr, "[memory] flexible memory %p+0x%zx stays anonymous: %s failed (%s); %llu such maps\n", mapped, len, step, std::strerror(error), static_cast<unsigned long long>(count));
    };
    const int file = memfd_create("flexible memory", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (file < 0) return stayAnonymous("memfd_create", errno);
    const std::uint64_t lead = start % HugePageBytes;
    const auto fileBytes = (lead + len + ChunkBytes - 1) / ChunkBytes * ChunkBytes;
    const char* step = nullptr;
    void* view = MAP_FAILED;
    if (ftruncate(file, static_cast<off_t>(fileBytes)) != 0) step = "ftruncate";
    else if (fcntl(file, F_ADD_SEALS, F_SEAL_SHRINK) != 0) step = "seal";
    else if ((view = ::mmap(nullptr, len, LinuxProtFromSce(prot), MAP_SHARED, file, static_cast<off_t>(lead))) == MAP_FAILED) step = "mmap";
    else if (::mremap(view, len, len, MREMAP_MAYMOVE | MREMAP_FIXED, mapped) == MAP_FAILED) step = "mremap";
    if (step != nullptr) {
        const int error = errno;
        if (view != MAP_FAILED) ::munmap(view, len);
        ::close(file);
        return stayAnonymous(step, error);
    }
    ::madvise(mapped, len, MADV_HUGEPAGE);
    GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(mapped, len);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(mapped, len);
    ForgetFlexibleFiles(start, start + len);
    std::lock_guard lock(g_flexibleFilesLock);
    g_flexibleFiles[start] = FlexibleFile{start + len, lead, std::make_shared<FlexibleDescriptor>(file)};
    Trace("flexible backing %p+0x%zx", mapped, len);
    RegisterSharedBacking();
}

bool FlexibleBacking(std::uintptr_t address, std::size_t bytes, int* file, std::uint64_t* offset) {
    std::lock_guard lock(g_flexibleFilesLock);
    auto it = g_flexibleFiles.upper_bound(address);
    if (it == g_flexibleFiles.begin()) return false;
    --it;
    if (bytes == 0 || address < it->first || address >= it->second.end || bytes > it->second.end - address) return false;
    const int duplicate = fcntl(it->second.descriptor->file, F_DUPFD_CLOEXEC, 0);
    if (duplicate < 0) throw std::system_error(errno, std::generic_category(), "duplicate a flexible memory backing");
    *file = duplicate;
    *offset = it->second.offset + (address - it->first);
    return true;
}
#endif

#if defined(__linux__)
bool SharedBacking(std::uintptr_t address, std::size_t bytes, int* file, std::uint64_t* offset) {
    if (FlexibleBacking(address, bytes, file, offset)) return true;
    std::lock_guard lock(g_directLock);
    const auto next = g_directMappings.upper_bound(address);
    if (bytes == 0 || bytes > std::numeric_limits<std::uintptr_t>::max() - address || next == g_directMappings.begin()) return false;
    auto it = std::prev(next);
    if (address >= it->second.end) return false;
    const auto backing = it->second.backing;
    const auto phys = it->second.phys + (address - it->first);
    const auto page = g_physPages.find(phys - phys % PS5_PAGE_SIZE);
    if (page == g_physPages.end() || page->second.backing != backing) return false;
    const auto end = address + bytes;
    for (auto covered = it->second.end; covered < end;) {
        const auto following = std::next(it);
        if (following == g_directMappings.end() || following->first != covered || following->second.backing != backing || following->second.phys != it->second.phys + (it->second.end - it->first)) return false;
        it = following;
        covered = it->second.end;
    }
    const int duplicate = fcntl(backing->File(), F_DUPFD_CLOEXEC, 0);
    if (duplicate < 0) throw std::system_error(errno, std::generic_category(), "duplicate direct memory backing");
    *file = duplicate;
    *offset = backing->FileOffset() + page->second.offset + phys % PS5_PAGE_SIZE;
    return true;
}

bool SharedBackingRuns(std::uintptr_t address, std::size_t bytes, int* file, GuestArena::SharedBackingRun* runs, std::size_t capacity, std::size_t* count) {
    *count = 0;
    if (std::uint64_t flexibleOffset = 0; capacity != 0 && FlexibleBacking(address, bytes, file, &flexibleOffset)) {
        runs[0] = GuestArena::SharedBackingRun{flexibleOffset, bytes};
        *count = 1;
        return true;
    }
    std::lock_guard lock(g_directLock);
    const auto next = g_directMappings.upper_bound(address);
    if (bytes == 0 || bytes > std::numeric_limits<std::uintptr_t>::max() - address || next == g_directMappings.begin()) return false;
    auto it = std::prev(next);
    if (address >= it->second.end) return false;
    const int backingFile = it->second.backing->File();
    const auto end = address + bytes;
    std::size_t filled = 0;
    for (auto cursor = address; cursor < end;) {
        if (it == g_directMappings.end() || it->first > cursor || it->second.backing->File() != backingFile) return false;
        const auto phys = it->second.phys + (cursor - it->first);
        const auto page = g_physPages.find(phys - phys % PS5_PAGE_SIZE);
        if (page == g_physPages.end() || page->second.backing != it->second.backing) return false;
        const auto stop = std::min(end, static_cast<std::uintptr_t>(it->second.end));
        const auto offset = it->second.backing->FileOffset() + page->second.offset + phys % PS5_PAGE_SIZE;
        if (filled != 0 && runs[filled - 1].offset + runs[filled - 1].bytes == offset) {
            runs[filled - 1].bytes += stop - cursor;
        } else {
            if (filled == capacity) return false;
            runs[filled++] = GuestArena::SharedBackingRun{offset, static_cast<std::size_t>(stop - cursor)};
        }
        cursor = stop;
        ++it;
    }
    const int duplicate = fcntl(backingFile, F_DUPFD_CLOEXEC, 0);
    if (duplicate < 0) throw std::system_error(errno, std::generic_category(), "duplicate direct memory backing");
    *file = duplicate;
    *count = filled;
    return true;
}

bool WriteSharedBacking(std::uintptr_t address, const void* source, std::size_t bytes) {
    if (bytes == 0 || bytes > std::numeric_limits<std::uintptr_t>::max() - address) return false;
    std::lock_guard lock(g_directLock);
    const auto next = g_directMappings.upper_bound(address);
    if (next == g_directMappings.begin()) return false;
    struct WriteSpan {
        void* destination;
        std::size_t bytes;
    };
    std::vector<WriteSpan> spans;
    const auto end = address + bytes;
    auto it = std::prev(next);
    for (auto cursor = address; cursor < end; ++it) {
        if (it == g_directMappings.end() || it->first > cursor || cursor >= it->second.end) return false;
        const auto physical = it->second.phys + (cursor - it->first);
        const auto page = g_physPages.find(physical - physical % PS5_PAGE_SIZE);
        if (page == g_physPages.end() || page->second.backing != it->second.backing) return false;
        const auto offset = page->second.offset + physical % PS5_PAGE_SIZE;
        const auto length = std::min(end, it->second.end) - cursor;
        auto* destination = it->second.backing->HostWriteData(offset, length);
        if (destination == nullptr) return false;
        spans.push_back({destination, length});
        cursor += length;
    }
    auto* input = static_cast<const std::byte*>(source);
    for (const auto& span : spans) {
        std::memcpy(span.destination, input, span.bytes);
        input += span.bytes;
    }
    return true;
}

bool FlexibleHostFallback(std::uintptr_t address, std::size_t bytes) {
    std::lock_guard lock(g_flexibleFilesLock);
    auto it = g_flexibleFiles.upper_bound(address);
    if (it == g_flexibleFiles.begin()) return false;
    --it;
    return bytes != 0 && address >= it->first && address < it->second.end && bytes <= it->second.end - address;
}

void RegisterSharedBacking() {
    static std::once_flag registered;
    std::call_once(registered, [] {
        GuestArena::GuestArenaSetSharedBacking_nid_postfix(&SharedBacking);
        GuestArena::GuestArenaSetSharedBackingRuns_nid_postfix(&SharedBackingRuns);
        GuestArena::GuestArenaSetSharedBackingWriter_nid_no_patch(&WriteSharedBacking);
        GuestArena::GuestArenaSetSharedBackingHostFallback_nid_no_patch(&FlexibleHostFallback);
    });
}
#endif

void RequireMappable([[maybe_unused]] std::uintptr_t address, std::size_t len, std::uint64_t phys) {
    ValidatePhysicalRange(phys, len);
    RequireNotReleasing(phys, len);
#ifdef __EMSCRIPTEN__
    for (const auto base : MappingsSharingPhys(phys, phys + len)) {
        const auto& mapping = g_directMappings.at(base);
        const auto first = std::max(phys, mapping.phys);
        const auto last = std::min(phys + len, mapping.phys + (mapping.end - base));
        const auto view = base + (first - mapping.phys);
        if (first < last && (view < address || view + (last - first) > address + len)) throw std::system_error(ENOTSUP, std::generic_category(), "WebAssembly memory cannot map one direct memory range at two addresses");
    }
#endif
}

void AddMapping(std::uintptr_t address, std::size_t len, std::uint64_t phys, int nativeProt, bool records = true) {
    RequireMappable(address, len, phys);
    if (records) EraseMappings(address, address + len);
    const auto last = phys + len;
    auto it = g_physBlocks.upper_bound(phys);
    --it;
    for (auto cursor = phys; cursor < last; ++it) {
        const auto runEnd = std::min(last, it->second.end);
        const auto bytes = static_cast<std::size_t>(runEnd - cursor);
        it->second.backing->Map(address + (cursor - phys), bytes, cursor - it->second.base, nativeProt);
        if (records) InsertMapping(address + (cursor - phys), DirectMapping{address + (cursor - phys) + bytes, cursor, nativeProt, it->second.backing});
        cursor = runEnd;
    }
#if defined(__linux__) || defined(__APPLE__)
    WatchMapping(address, len);
#endif
}

void AddResidentSpan(GuestAllocations::Spans& spans, std::uintptr_t address, std::size_t len) {
#ifdef _WIN32
    std::uintptr_t start = 0;
    std::uintptr_t end = 0;
    if (GuestArena::GuestArenaTrapFenceSpan_nid_no_patch(address, len, &start, &end)) spans.emplace_back(start, end - start);
#else
    static_cast<void>(spans);
    static_cast<void>(address);
    static_cast<void>(len);
#endif
}

GuestAllocations::Spans TargetSpans(const void* addr, size_t len) {
    const auto address = reinterpret_cast<std::uintptr_t>(addr);
    GuestAllocations::Spans spans{{address, len}};
    AddResidentSpan(spans, address, len);
    return spans;
}

GuestAllocations::Spans PhysicalViews(std::uint64_t phys, std::size_t len) {
    GuestAllocations::Spans views;
    std::lock_guard lock(g_directLock);
    for (const auto base : MappingsSharingPhys(phys, phys + len)) {
        const auto& mapping = g_directMappings.at(base);
        const auto first = std::max(phys, mapping.phys);
        const auto last = std::min(phys + len, mapping.phys + (mapping.end - base));
        if (first < last) views.emplace_back(base + (first - mapping.phys), last - first);
    }
    return views;
}

void AddAliasSpans(GuestAllocations::Spans& spans, std::uint64_t phys, std::size_t len) {
#ifdef _WIN32
    for (const auto& [address, bytes] : PhysicalViews(phys, len)) {
        spans.emplace_back(address, bytes);
        AddResidentSpan(spans, address, bytes);
    }
#else
    static_cast<void>(spans);
    static_cast<void>(phys);
    static_cast<void>(len);
#endif
}

bool OverwritesRegistered(const GuestAllocations::Mutation& mutation, const void* addr, size_t len, int flags) {
    return addr != nullptr && (flags & GuestMapFixedFlag) != 0 && (flags & GuestMapNoOverwrite) == 0 && mutation.Overlaps(addr, len);
}

GuestAllocations::Spans FixedMapSpans(const GuestAllocations::Mutation& mutation, const void* addr, size_t len, int flags, int64_t physStart) {
    GuestAllocations::Spans spans;
    if (OverwritesRegistered(mutation, addr, len, flags)) spans = TargetSpans(addr, len);
    if (physStart >= 0) AddAliasSpans(spans, static_cast<std::uint64_t>(physStart), len);
    return spans;
}

bool InMapperWindow(const void* addr, size_t len) {
    std::uintptr_t base = 0;
    std::size_t bytes = 0;
    int error = 0;
    GuestArena::GuestArenaMapperWindow_nid_no_patch(&base, &bytes, &error);
    const auto start = reinterpret_cast<std::uintptr_t>(addr);
    return base != 0 && start >= base && len <= bytes && start - base <= bytes - len;
}

bool HasContiguousNativeProtection(std::uintptr_t start, std::uintptr_t end, int nativeProtection) {
    auto it = g_protections.upper_bound(start);
    if (it == g_protections.begin()) return false;
    --it;
    std::uintptr_t cursor = start;
    while (cursor < end && it != g_protections.end() && it->first <= cursor) {
        if (it->second.end <= cursor || it->second.nativeUnknown || LinuxProtFromSce(it->second.prot) != nativeProtection) return false;
        cursor = std::min(end, it->second.end);
        ++it;
    }
    return cursor == end;
}

bool KeepsHostRights(const GuestAllocations::Mutation& mutation, const void* addr, size_t len, int prot) {
    if (!mutation.KeepsRights(addr, len, (prot & 3) != 0, (prot & 2) != 0, (prot & GuestProtGpuReadWrite) != 0, (prot & GuestProtGpuWrite) != 0)) return false;
    const auto start = reinterpret_cast<std::uintptr_t>(addr);
    std::lock_guard lock(g_protectionLock);
    return HasContiguousNativeProtection(start, start + len, LinuxProtFromSce(prot));
}

void ForgetNativeProtection(const void* addr, size_t len) {
    const auto start = reinterpret_cast<std::uintptr_t>(addr);
    const auto end = start + len;
    std::lock_guard lock(g_protectionLock);
    auto it = g_protections.upper_bound(start);
    if (it != g_protections.begin() && std::prev(it)->second.end > start) --it;
    for (; it != g_protections.end() && it->first < end; ++it) it->second.nativeUnknown = true;
}

void NoteKeptRights(const void* addr, size_t len, int prot) {
    static std::atomic<std::uint64_t> changes{0};
    static std::atomic<std::uint64_t> changedBytes{0};
    const auto bytes = changedBytes.fetch_add(len, std::memory_order_relaxed) + len;
    const auto count = changes.fetch_add(1, std::memory_order_relaxed) + 1;
    if ((count & (count - 1)) == 0) std::fprintf(stderr, "[memory] protection 0x%x of %p+0x%zx leaves the host's rights as they are, so its imports stay (#%llu, %.1f MiB so far)\n", prot, addr, len, static_cast<unsigned long long>(count), static_cast<double>(bytes) / 1048576.0);
}

void ForgetMap(const void* addr, size_t len);

struct ForgetMapAtEnd {
    const void* addr;
    size_t len;
    ~ForgetMapAtEnd() { ForgetMap(addr, len); }
};

class SplitMapsAround {
public:
    SplitMapsAround(const void* addr, size_t len);
    ~SplitMapsAround();
    SplitMapsAround(const SplitMapsAround&) = delete;
    SplitMapsAround& operator=(const SplitMapsAround&) = delete;

private:
    std::uintptr_t start;
    std::uintptr_t end;
};

bool RemapFixedIntoRegistered(GuestAllocations::Mutation& mutation, void* addr, size_t len, int prot, int flags, int64_t physStart = -1, bool zero = false) {
    if (addr == nullptr || (flags & GuestMapFixedFlag) == 0 || (flags & GuestMapNoOverwrite) != 0 || !mutation.Covers(addr, len)) return false;
    ValidateRange(addr, len, PS5_PAGE_SIZE);
    Trace("remap fixed %p+0x%zx prot=0x%x phys=0x%llx", addr, len, prot, static_cast<long long>(physStart));
    const auto nativeProtection = LinuxProtFromSce(prot);
    const bool gpu = RegistersGpu(prot, zero);
    const SplitMapsAround split{addr, len};
    bool replaced = false;
    const auto replace = [&] {
        const auto address = reinterpret_cast<std::uintptr_t>(addr);
#if defined(__linux__)
        ForgetFlexibleFiles(address, address + len);
#elif defined(_WIN32)
        ErasePastEnd(addr, len);
#endif
        const ForgetMapAtEnd forget{addr, len};
        std::lock_guard lock(g_directLock);
        if (physStart >= 0) {
            const auto phys = static_cast<std::uint64_t>(physStart);
            auto existing = g_directMappings.upper_bound(address);
            if (existing != g_directMappings.begin() && (--existing)->first <= address && existing->second.end >= address + len && existing->second.phys + (address - existing->first) == phys && existing->second.nativeProtection == nativeProtection) {
#if defined(__linux__)
                if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address, len)) {
                    std::lock_guard protectionLock(g_protectionLock);
                    if (HasContiguousNativeProtection(address, address + len, nativeProtection)) {
                        ValidatePhysicalRange(phys, len);
                        RequireNotReleasing(phys, len);
                        return;
                    }
                }
#endif
                AddMapping(address, len, phys, nativeProtection, false);
                return;
            }
            RequireMappable(address, len, phys);
            EraseMappings(address, address + len);
            replaced = true;
            AddMapping(address, len, phys, nativeProtection);
        } else {
            EraseMappings(address, address + len);
            replaced = true;
#ifdef _WIN32
            if (zero) GuestArena::GuestArenaMapZero_nid_postfix(addr, len);
            else {
                GuestArena::GuestArenaReset_nid_postfix(addr, len);
                if (nativeProtection != PROT_NONE) CommitArenaRange(addr, len, WinProtFromPosix(nativeProtection));
            }
#elif defined(__EMSCRIPTEN__)
            GuestArena::GuestArenaReset_nid_postfix(addr, len);
            GuestArena::GuestArenaCommit_nid_postfix(addr, len, 0x04, PS5_PAGE_SIZE);
#else
            const bool unwatched = nativeProtection == PROT_NONE && InMapperWindow(addr, len);
            const bool watched = unwatched && GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(addr, len);
            if (::mmap(addr, len, nativeProtection, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) {
                const int error = errno;
                if (watched) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(addr, len);
                throw std::system_error(error, std::generic_category(), "remap anonymous memory");
            }
            if (!unwatched) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(addr, len);
#if defined(__linux__)
            if (t_mapFlexible && RegistersGpu(prot, zero)) BackFlexibleMapping(addr, len, prot);
#endif
#endif
        }
    };
    try {
        mutation.Protect(addr, len, (prot & 3) != 0, (prot & 2) != 0, gpu, gpu && (prot & GuestProtGpuWrite) != 0, replace);
    } catch (...) {
        if (replaced) UnmapRegistered(mutation, addr, len);
        throw;
    }
    if (gpu) mutation.NoteGpuMapping(addr, len);
    DropRangeNames(reinterpret_cast<std::uintptr_t>(addr), len);
    return true;
}

#if defined(__linux__) || defined(__EMSCRIPTEN__) || defined(__APPLE__)
bool ArenaAvailable() { return GuestArena::GuestArenaAvailable_nid_postfix(); }

void* ArenaCommit(void* addr, size_t len, int prot) {
#ifdef __EMSCRIPTEN__
    static_cast<void>(prot);
    GuestArena::GuestArenaCommit_nid_postfix(addr, len, 0x04, PS5_PAGE_SIZE);
    return addr;
#else
    return mmap(addr, len, prot, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
#endif
}

void ArenaForget(void* addr, size_t len) {
    if (GuestArena::GuestArenaContains_nid_postfix(addr, len)) GuestArena::GuestArenaRelease_nid_postfix(addr, len);
}
#endif

void Unmap(void* addr, size_t len) {
#if defined(__linux__)
    ForgetFlexibleFiles(reinterpret_cast<std::uintptr_t>(addr), reinterpret_cast<std::uintptr_t>(addr) + len);
#endif
#if defined(__linux__) || defined(__EMSCRIPTEN__) || defined(__APPLE__)
    if (ArenaAvailable() && GuestArena::GuestArenaContains_nid_postfix(addr, len))
        GuestArena::GuestArenaReset_nid_postfix(addr, len);
    else if (munmap(addr, len) != 0) throw std::system_error(errno, std::generic_category(), "munmap failed");
    const ForgetMapAtEnd forget{addr, len};
    ArenaForget(addr, len);
    GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(addr, len);
#else
    if (KernelArena::Get().Contains(addr, len)) munmap(addr, len);
    else munmap_release(addr);
#endif
}

void* MapPlaced(void* addr, size_t len, int prot, int flags, size_t alignment) {
    ValidateLength(len);
    alignment = ValidateAlignment(alignment);
    constexpr int SupportedFlags = GuestMapFixedFlag | GuestMapNoOverwrite | GuestMapNoCoalesce;
    if ((flags & ~SupportedFlags) != 0) {
        char message[64];
        std::snprintf(message, sizeof(message), "Unsupported memory mapping flags 0x%x", flags);
        throw std::invalid_argument(message);
    }
    if ((flags & GuestMapFixedFlag) != 0) {
        ValidateRange(addr, len, PS5_PAGE_SIZE);
#ifdef _WIN32
        GuestArena::GuestArenaRequireMapperAccess_nid_no_patch(addr, len);
        if ((flags & GuestMapNoOverwrite) != 0) {
            const auto start = reinterpret_cast<std::uintptr_t>(addr);
            auto cursor = start;
            while (cursor - start < len) {
                MEMORY_BASIC_INFORMATION info{};
                if (VirtualQuery(reinterpret_cast<LPCVOID>(cursor), &info, sizeof(info)) != sizeof(info))
                    throw std::system_error(EINVAL, std::generic_category(), "No-overwrite range query failed");
                if (info.State == MEM_FREE) {
                    cursor = reinterpret_cast<std::uintptr_t>(info.BaseAddress) + info.RegionSize;
                    continue;
                }
                const auto regionEnd = reinterpret_cast<std::uintptr_t>(info.BaseAddress) + info.RegionSize;
                if (regionEnd <= cursor) throw std::system_error(EINVAL, std::generic_category(), "No-overwrite range query failed");
                const auto usedEnd = std::min(regionEnd, start + len);
                const auto usedBegin = std::max(reinterpret_cast<std::uintptr_t>(info.BaseAddress), start);
                if (info.State != MEM_RESERVE || !GuestArena::GuestArenaContains_nid_postfix(reinterpret_cast<void*>(usedBegin), usedEnd - usedBegin)) {
                    char busy[160];
                    std::snprintf(busy, sizeof(busy), "No-overwrite range %p+0x%zx is occupied (state=0x%lx prot=0x%lx)", addr, len,
                        (unsigned long)info.State, (unsigned long)info.Protect);
                    throw std::system_error(EEXIST, std::generic_category(), busy);
                }
                cursor = usedEnd;
            }
        }
#endif
#if defined(__linux__) || defined(__EMSCRIPTEN__) || defined(__APPLE__)
        if (ArenaAvailable() && !GuestArena::GuestArenaFixedTarget_nid_no_patch(addr, len))
            throw std::invalid_argument("fixed mapping is outside the guest address space arena");
        if (ArenaAvailable()) {
            GuestArena::GuestArenaMarkUsed_nid_postfix(addr, len);
            if (void* placed = ArenaCommit(addr, len, prot); placed != MAP_FAILED) return placed;
            GuestArena::GuestArenaRelease_nid_postfix(addr, len);
            throw std::system_error(errno, std::generic_category(), "Arena mapping failed");
        }
#endif
#if defined(__linux__) || defined(__EMSCRIPTEN__)
        const int placement = (flags & GuestMapNoOverwrite) != 0 ? MAP_FIXED_NOREPLACE : MAP_FIXED;
        void* result = mmap(addr, len, prot, MAP_PRIVATE | MAP_ANONYMOUS | placement, -1, 0);
#elif defined(__APPLE__)
        void* result = (flags & GuestMapNoOverwrite) != 0 ? MapFixedNoReplace(addr, len, prot) : mmap(addr, len, prot, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
#else
        void* result = mmap(addr, len, prot, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
#endif
        if (result == MAP_FAILED) {
            // return SCE_KERNEL_ERROR_ENOMEM;
            throw std::system_error(errno, std::generic_category(), "Fixed mmap failed");
        }
        return result;
    }
    if (addr) {
#if defined(__linux__) || defined(__EMSCRIPTEN__) || defined(__APPLE__)
        if (ArenaAvailable()) {
            void* placed = GuestArena::GuestArenaAllocateFromHint_nid_postfix(
                reinterpret_cast<std::uintptr_t>(addr), len, alignment);
            if (void* committed = ArenaCommit(placed, len, prot); committed != MAP_FAILED) return committed;
            ArenaForget(placed, len);
            throw std::system_error(errno, std::generic_category(), "Arena mapping failed");
        }
#ifdef __EMSCRIPTEN__
        throw std::runtime_error("the guest address space arena is unavailable");
#else
        return MapAtOrAbove(reinterpret_cast<std::uintptr_t>(addr), len, prot, alignment);
#endif
#else
        return mmap_aligned(len, prot, alignment, reinterpret_cast<std::uintptr_t>(addr));
#endif
    }
#ifdef _WIN32
    return mmap_aligned(len, prot, alignment);
#endif
#if defined(__linux__) || defined(__EMSCRIPTEN__) || defined(__APPLE__)
    if (ArenaAvailable()) {
        void* placed = GuestArena::GuestArenaAllocate_nid_postfix(len, alignment);
        if (void* committed = ArenaCommit(placed, len, prot); committed != MAP_FAILED) return committed;
        ArenaForget(placed, len);
        throw std::system_error(errno, std::generic_category(), "Arena mapping failed");
    }
#endif
    if (len > std::numeric_limits<size_t>::max() - alignment) {
        throw std::overflow_error("Aligned mapping size overflow");
    }
    const size_t allocLen = len + alignment;
    void* result = mmap(nullptr, allocLen, prot, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (result == MAP_FAILED) {
        // return SCE_KERNEL_ERROR_ENOMEM;
        throw std::system_error(errno, std::generic_category(), "Aligned mmap failed");
    }
    const auto raw = reinterpret_cast<std::uintptr_t>(result);
    const size_t prefix = (alignment - (raw & (alignment - 1))) & (alignment - 1);
    void* aligned = reinterpret_cast<void*>(raw + prefix);
    const size_t suffix = allocLen - prefix - len;
    if (prefix != 0 && munmap(result, prefix) != 0) {
        const int error = errno;
        Unmap(result, allocLen);
        throw std::system_error(error, std::generic_category(), "Mapping prefix munmap failed");
    }
    if (suffix != 0 && munmap(reinterpret_cast<void*>(raw + prefix + len), suffix) != 0) {
        const int error = errno;
        Unmap(aligned, allocLen - prefix);
        throw std::system_error(error, std::generic_category(), "Mapping suffix munmap failed");
    }
    return aligned;
}

void SplitProtection(std::map<std::uintptr_t, ProtectedRange>& protections, std::uintptr_t at) {
    const auto next = protections.lower_bound(at);
    if (next == protections.begin() || std::prev(next)->second.end <= at) return;
    const auto range = std::prev(next);
    protections.emplace_hint(next, at, range->second);
    range->second.end = at;
}

void EraseProtections(std::uintptr_t start, std::uintptr_t end, std::map<std::uintptr_t, ProtectedRange>& protections = g_protections) {
    try {
        SplitProtection(protections, end);
    } catch (const std::bad_alloc&) {
    }
    const auto first = protections.lower_bound(start);
    if (first != protections.begin()) std::prev(first)->second.end = std::min(std::prev(first)->second.end, start);
    protections.erase(first, protections.lower_bound(end));
}

void JoinProtections(std::uintptr_t start, std::uintptr_t end) {
    auto range = g_protections.lower_bound(start);
    if (range != g_protections.begin()) --range;
    while (range != g_protections.end()) {
        const auto next = std::next(range);
        if (next == g_protections.end() || next->first > end) return;
        if (range->second.end == next->first && range->second.map == next->second.map && range->second.prot == next->second.prot && range->second.nativeUnknown == next->second.nativeUnknown) {
            range->second.end = next->second.end;
            g_protections.erase(next);
        } else {
            range = next;
        }
    }
}

void SplitReservationRange(ReservationRanges& ranges, std::uintptr_t at) {
    const auto next = ranges.lower_bound(at);
    if (next == ranges.begin() || std::prev(next)->second.end <= at) return;
    const auto range = std::prev(next);
    ranges.emplace_hint(next, at, range->second);
    range->second.end = at;
}

ReservationRanges TakeReservationRanges(ReservationRanges& ranges, std::uintptr_t start, std::uintptr_t end) {
    SplitReservationRange(ranges, start);
    SplitReservationRange(ranges, end);
    ReservationRanges taken;
    for (auto it = ranges.lower_bound(start); it != ranges.end() && it->first < end;) taken.insert(ranges.extract(it++));
    return taken;
}

void ReturnReservationRange(ReservationRanges::node_type node) {
    const auto range = g_reservations.insert(std::move(node)).position;
    const auto next = std::next(range);
    if (next != g_reservations.end() && next->first == range->second.end && next->second.id == range->second.id) {
        range->second.end = next->second.end;
        g_reservations.erase(next);
    }
    if (range == g_reservations.begin()) return;
    const auto previous = std::prev(range);
    if (previous->second.end != range->first || previous->second.id != range->second.id) return;
    previous->second.end = range->second.end;
    g_reservations.erase(range);
}

void EraseReservations(const void* addr, size_t len) {
    const auto start = reinterpret_cast<std::uintptr_t>(addr);
    std::lock_guard lock(g_reservationLock);
    TakeReservationRanges(g_reservations, start, start + len);
    TakeReservationRanges(g_poolCommits, start, start + len);
}

GuestAllocations::Spans MovePoolCommitment(const void* addr, size_t len, PoolCommitment commitment) {
    const auto start = reinterpret_cast<std::uintptr_t>(addr);
    const auto end = start + len;
    GuestAllocations::Spans decommitted;
    std::lock_guard lock(g_reservationLock);
    if (commitment == PoolCommitment::Commit) {
        g_poolCommits.merge(TakeReservationRanges(g_reservations, start, end));
    } else if (commitment == PoolCommitment::Decommit) {
        auto taken = TakeReservationRanges(g_poolCommits, start, end);
        for (const auto& [first, range] : taken) decommitted.emplace_back(first, range.end - first);
        while (!taken.empty()) ReturnReservationRange(taken.extract(taken.begin()));
    }
    return decommitted;
}

static std::uint64_t ReservationMappingSerial([[maybe_unused]] const GuestAllocations::Mutation& mutation,
                                               [[maybe_unused]] const void* addr, [[maybe_unused]] size_t len) {
#ifdef _WIN32
    return 0;
#else
    auto cursor = reinterpret_cast<std::uintptr_t>(addr);
    const auto end = cursor + len;
    std::uint64_t serial = 0;
    while (cursor < end) {
        const auto range = mutation.Lookup(cursor);
        if (!range || !range->releasable || range->mappingSerial == 0 || range->HostReadable() || range->HostWritable()) return 0;
        serial = std::max(serial, range->mappingSerial);
        cursor = range->address + range->bytes;
    }
    return serial;
#endif
}

void RecordReservation(const void* addr, size_t len, std::uint64_t mappingSerial) {
    const auto start = reinterpret_cast<std::uintptr_t>(addr);
    const auto end = start + len;
    std::lock_guard lock(g_reservationLock);
    TakeReservationRanges(g_poolCommits, start, end);
    auto first = g_reservations.lower_bound(start);
    if (first != g_reservations.begin() && std::prev(first)->second.end > start) --first;
    const auto last = g_reservations.lower_bound(end);

    ReservationRanges replacement;
    if (first != last && first->first < start)
        replacement.emplace(first->first, ReservationRange{start, first->second.mappingSerial, first->second.id});
    replacement.emplace(start, ReservationRange{end, mappingSerial, ++MemoryState().lastReservationId});
    if (first != last && std::prev(last)->second.end > end) replacement.emplace(end, std::prev(last)->second);
    g_reservations.erase(first, last);
    g_reservations.merge(replacement);
}

std::optional<std::pair<std::uintptr_t, ReservationRange>> FindReservationRange(const ReservationRanges& ranges, std::uintptr_t addr) {
    std::lock_guard lock(g_reservationLock);
    const auto next = ranges.upper_bound(addr);
    if (next == ranges.begin()) return std::nullopt;
    const auto containing = std::prev(next);
    if (addr >= containing->second.end) return std::nullopt;
    return *containing;
}

auto FindReservation(std::uintptr_t addr) { return FindReservationRange(g_reservations, addr); }

auto FindPoolCommit(std::uintptr_t addr) { return FindReservationRange(g_poolCommits, addr); }

int ReportedProtection(int prot) {
    if ((prot & 0x2) != 0) prot |= 0x1;
    if ((prot & 0x80) != 0) prot |= 0x40;
    if ((prot & 0x200) != 0) prot |= 0x100;
    return prot;
}

void ForgetMap(const void* addr, size_t len) {
    const auto start = reinterpret_cast<std::uintptr_t>(addr);
    std::lock_guard lock(g_protectionLock);
    EraseProtections(start, start + len);
}

SplitMapsAround::SplitMapsAround(const void* addr, size_t len) : start(reinterpret_cast<std::uintptr_t>(addr)), end(start + len) {
    std::lock_guard lock(g_protectionLock);
    try {
        SplitProtection(g_protections, start);
        SplitProtection(g_protections, end);
    } catch (...) {
        JoinProtections(start, end);
        throw;
    }
}

SplitMapsAround::~SplitMapsAround() {
    std::lock_guard lock(g_protectionLock);
    JoinProtections(start, end);
}

void RecordMap(const void* addr, size_t len, int prot) {
    const auto start = reinterpret_cast<std::uintptr_t>(addr);
    std::lock_guard lock(g_protectionLock);
    EraseProtections(start, start + len);
    g_protections.emplace(start, ProtectedRange{start + len, ReportedProtection(prot), ++MemoryState().lastMap});
    if (len != 0 && (prot & GuestProtGpuReadWrite) != 0) g_gpuMapped = true;
}

void RecordProtection(const void* addr, size_t len, int prot) {
    const auto start = reinterpret_cast<std::uintptr_t>(addr);
    const auto end = start + len;
    std::lock_guard lock(g_protectionLock);
    try {
        SplitProtection(g_protections, start);
        SplitProtection(g_protections, end);
        auto range = g_protections.lower_bound(start);
        for (auto cursor = start; cursor < end; ++range) {
            if (range == g_protections.end() || range->first > cursor) range = g_protections.emplace_hint(range, cursor, ProtectedRange{range == g_protections.end() ? end : std::min(end, range->first), 0});
            range->second.prot = ReportedProtection(prot);
            range->second.nativeUnknown = false;
            cursor = range->second.end;
        }
    } catch (...) {
        EraseProtections(start, end);
        throw;
    }
    JoinProtections(start, end);
    if (len != 0 && (prot & GuestProtGpuReadWrite) != 0) g_gpuMapped = true;
}

std::map<std::uintptr_t, std::uintptr_t>& SharedMappings() {
    static auto* mappings = new std::map<std::uintptr_t, std::uintptr_t>();
    return *mappings;
}

std::atomic<std::size_t> g_sharedMappingCount{0};

void EraseSharedMappingsLocked(std::uintptr_t start, std::uintptr_t end) {
    auto& mappings = SharedMappings();
    if (mappings.empty() || start >= end) return;
    auto it = mappings.lower_bound(start);
    if (it != mappings.begin() && std::prev(it)->second > start) --it;
    while (it != mappings.end() && it->first < end) {
        const auto rangeStart = it->first;
        const auto rangeEnd = it->second;
        it = mappings.erase(it);
        if (rangeStart < start) mappings.emplace(rangeStart, start);
        if (rangeEnd > end) it = mappings.emplace(end, rangeEnd).first;
    }
    g_sharedMappingCount.store(mappings.size(), std::memory_order_release);
}

void SetSharedMapping(const void* addr, size_t len, bool shared) {
    if (len == 0) return;
    const auto start = reinterpret_cast<std::uintptr_t>(addr);
    const auto end = start + len;
    if (!shared && g_sharedMappingCount.load(std::memory_order_acquire) == 0) return;
    std::lock_guard lock(g_protectionLock);
    EraseSharedMappingsLocked(start, end);
    if (shared) {
        auto& mappings = SharedMappings();
        mappings.emplace(start, end);
        g_sharedMappingCount.store(mappings.size(), std::memory_order_release);
    }
}

void* MapAligned(void* addr, size_t len, int prot, int flags, size_t alignment, [[maybe_unused]] bool watch = true) {
    void* mapped = MapPlaced(addr, len, prot, flags, alignment);
#if defined(__linux__) || defined(__APPLE__)
    if (!watch) return mapped;
    try {
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(mapped, len);
    } catch (...) {
        Unmap(mapped, len);
        throw;
    }
#endif
    return mapped;
}

void ValidateOutput(void** addr) {
    if (!addr) {
        // return SCE_KERNEL_ERROR_EINVAL;
        throw std::invalid_argument("Null memory mapping output");
    }
}

}

bool Reserved(const void* addr, size_t len) {
    const auto start = reinterpret_cast<std::uintptr_t>(addr);
    const auto end = start + len;
    std::lock_guard lock(g_reservationLock);
    auto it = g_reservations.upper_bound(start);
    if (it == g_reservations.begin()) return false;
    auto cursor = start;
    for (--it; it != g_reservations.end() && it->first <= cursor; ++it) {
        cursor = std::max(cursor, it->second.end);
        if (cursor >= end) return true;
    }
    return false;
}

void UnmapRegistered(GuestAllocations::Mutation& mutation, void* addr, size_t len) {
    const SplitMapsAround split{addr, len};
    mutation.Unmap(addr, len, [&](const void* piece, std::size_t pieceBytes, const void* allocation, bool last) {
        auto* pieceAddress = const_cast<void*>(piece);
        std::lock_guard lock(g_directLock);
        EraseMappings(reinterpret_cast<std::uintptr_t>(piece), reinterpret_cast<std::uintptr_t>(piece) + pieceBytes);
#if defined(__linux__) || defined(__EMSCRIPTEN__) || defined(__APPLE__)
        Unmap(pieceAddress, pieceBytes);
#else
        const ForgetMapAtEnd forget{piece, pieceBytes};
        if (KernelArena::Get().Contains(pieceAddress, pieceBytes)) munmap(pieceAddress, pieceBytes);
        else if (last) munmap_release(const_cast<void*>(allocation));
        else munmap(pieceAddress, pieceBytes);
#endif
    });
    EraseReservations(addr, len);
    ForgetMap(addr, len);
    SetSharedMapping(addr, len, false);
    DropRangeNames(reinterpret_cast<std::uintptr_t>(addr), len);
}

void ClearFixedTarget(GuestAllocations::Mutation& mutation, void* addr, size_t len, int flags) {
    if (addr == nullptr || (flags & GuestMapFixedFlag) == 0) return;
    if (OverwritesRegistered(mutation, addr, len, flags)) UnmapRegistered(mutation, addr, len);
    mutation.RequireAvailable(addr, len);
}

void RequireFixedTarget(void* addr, size_t len, int flags, size_t alignment, int prot) {
    if (addr == nullptr || (flags & GuestMapFixedFlag) == 0 || !GuestArena::GuestArenaMapperOnly_nid_no_patch(addr, len)) return;
    ValidateAlignment(alignment);
    ValidateRange(addr, len, PS5_PAGE_SIZE);
    if ((flags & ~(GuestMapFixedFlag | GuestMapNoOverwrite | GuestMapNoCoalesce)) != 0) throw std::invalid_argument("Unsupported memory mapping flags");
    LinuxProtFromSce(prot);
    GuestArena::GuestArenaRequireMapperAccess_nid_no_patch(addr, len);
}

bool FixedReserveValid(const void* addr, size_t len, size_t alignment) {
    if (alignment == 0) alignment = PS5_PAGE_SIZE;
    const auto start = reinterpret_cast<std::uintptr_t>(addr);
    return alignment >= PS5_PAGE_SIZE && (alignment & (alignment - 1)) == 0 && (start & (alignment - 1)) == 0 && len <= std::numeric_limits<std::uintptr_t>::max() - start;
}

void RequireProtectTarget(const void* addr, size_t len, int prot) {
    const auto address = reinterpret_cast<std::uintptr_t>(addr);
    constexpr auto pageMask = static_cast<std::uintptr_t>(PS5_PAGE_SIZE - 1);
    const auto limit = std::numeric_limits<std::uintptr_t>::max();
    if (address == 0 || len == 0 || len > limit - address || address + len > limit - pageMask || (prot & ~0x3F7) != 0) return;
    GuestArena::GuestArenaRequireMapperAccess_nid_no_patch(addr, len);
}

bool FixedNoOverwriteConflict(const GuestAllocations::Mutation& mutation, void* addr, size_t len, int flags) {
    if (addr == nullptr || (flags & GuestMapFixedFlag) == 0 || (flags & GuestMapNoOverwrite) == 0) return false;
    return mutation.Overlaps(addr, len);
}

bool FixedInSystemReserved(void* addr, size_t len, int flags) {
    return addr != nullptr && (flags & GuestMapFixedFlag) != 0 && GuestArena::GuestArenaOverlapsSystemReserved_nid_no_patch(reinterpret_cast<std::uintptr_t>(addr), len);
}

int PlaceHintInReservation(void** addr, size_t len, int flags, size_t alignment) {
    if (*addr == nullptr || (flags & GuestMapFixedFlag) != 0) return flags;
    alignment = ValidateAlignment(alignment);
    constexpr auto top = std::numeric_limits<std::uintptr_t>::max();
    const auto hint = reinterpret_cast<std::uintptr_t>(*addr);
    if (hint > top - (alignment - 1)) return flags;
    const auto placed = (hint + alignment - 1) & ~(alignment - 1);
    if (len > top - placed || GuestArena::GuestArenaMapperOnly_nid_no_patch(reinterpret_cast<void*>(placed), len) || !Reserved(reinterpret_cast<void*>(placed), len)) return flags;
    *addr = reinterpret_cast<void*>(placed);
    return flags | GuestMapFixedFlag;
}

struct Placement {
    void* address;
    int flags;
};

std::optional<Placement> PlaceMap(GuestAllocations::Mutation& mutation, void* hint, size_t len, int flags, size_t alignment, int64_t physStart, bool exclusive = false) {
    const auto deadline = GuestAllocations::GuestAllocationsPinDeadline_nid_postfix();
    Placement placement{};
    do {
        if (exclusive && mutation.Overlaps(hint, len)) return std::nullopt;
        if (FixedNoOverwriteConflict(mutation, hint, len, flags)) return std::nullopt;
        placement.address = hint;
        placement.flags = PlaceHintInReservation(&placement.address, len, flags, alignment);
    } while (mutation.WaitedForPins(FixedMapSpans(mutation, placement.address, len, placement.flags, physStart), deadline));
    return placement;
}

std::atomic<void (*)()> g_retypePause{nullptr};

static void PauseBeforeRetype() {
    if (const auto pause = g_retypePause.load(std::memory_order_acquire)) pause();
}

static int MapHeldDirect(GuestAllocations::Mutation& mutation, void** addr, size_t len, int prot, int flags, int64_t physStart, size_t alignment) {
    const auto placement = PlaceMap(mutation, *addr, len, flags, alignment, physStart);
    if (!placement) return SCE_KERNEL_ERROR_ENOMEM;
    void* placed = placement->address;
    flags = placement->flags;
    if (RemapFixedIntoRegistered(mutation, placed, len, prot, flags, physStart)) {
        EraseReservations(placed, len);
        RecordMap(placed, len, prot);
        SetSharedMapping(placed, len, false);
        *addr = placed;
        return 0;
    }
    if (FixedInSystemReserved(placed, len, flags)) return SCE_KERNEL_ERROR_ENOMEM;
    ClearFixedTarget(mutation, placed, len, flags);
    std::lock_guard lock(g_directLock);
    void* mapped = MapAligned(placed, len, PROT_NONE, flags, alignment);
    try {
        AddMapping(reinterpret_cast<std::uintptr_t>(mapped), len, static_cast<std::uint64_t>(physStart), LinuxProtFromSce(prot));
        mutation.Add(mapped, len, (prot & 3) != 0, (prot & 2) != 0, (prot & GuestProtGpuReadWrite) != 0, (prot & GuestProtGpuWrite) != 0);
        if ((prot & GuestProtGpuReadWrite) != 0) mutation.NoteGpuMapping(mapped, len);
    } catch (...) {
        EraseMappings(reinterpret_cast<std::uintptr_t>(mapped), reinterpret_cast<std::uintptr_t>(mapped) + len);
        Unmap(mapped, len);
        throw;
    }
    *addr = mapped;
    EraseReservations(mapped, len);
    RecordMap(mapped, len, prot);
    SetSharedMapping(mapped, len, false);
    Trace("map direct %p+0x%zx phys=0x%llx prot=0x%x flags=0x%x align=0x%zx", mapped, len, static_cast<unsigned long long>(physStart), prot, flags, alignment);
    return 0;
}

int DoMapDirect(void** addr, size_t len, int prot, int flags, int64_t physStart, size_t alignment, int memoryType, bool limited) {
    ValidateOutput(addr);
    ValidateAlignment(alignment);
    if (len == 0 || (len & (PS5_PAGE_SIZE - 1)) != 0) return SCE_KERNEL_ERROR_EINVAL;
    if (physStart < 0 || (static_cast<std::uint64_t>(physStart) & (PS5_PAGE_SIZE - 1)) != 0 || static_cast<std::uint64_t>(physStart) >= DIRECT_MEMORY_SIZE || len > DIRECT_MEMORY_SIZE - static_cast<std::uint64_t>(physStart)) {
        return SCE_KERNEL_ERROR_EINVAL;
    }
    if ((prot & ~0x3F7) == 0 && (prot & GuestProtCpuExecute) != 0) return SCE_KERNEL_ERROR_EINVAL;
    RequireFixedTarget(*addr, len, flags, alignment, prot);
    const DirectMapHold hold(static_cast<std::uint64_t>(physStart), static_cast<std::uint64_t>(physStart) + len);
    if (!hold) return SCE_KERNEL_ERROR_ENOMEM;
    if (limited && !DirectMemoryProtectionAllowed(physStart, len, prot)) return SCE_KERNEL_ERROR_EACCES;
    auto spares = memoryType == KeepMemoryType ? DirectMemoryBlocks{} : DirectMemoryRetypeSpares();
    GuestAllocations::Mutation mutation;
    const int result = MapHeldDirect(mutation, addr, len, prot, flags, physStart, alignment);
    if (result != 0 || memoryType == KeepMemoryType) return result;
    PauseBeforeRetype();
    DirectMemoryRetypeWithSpares(physStart, len, memoryType, spares);
    return 0;
}

static int MapAnonymous(void** addr, size_t len, int prot, int flags, size_t alignment, bool exclusive, bool zero) {
    GuestAllocations::Mutation mutation;
    const auto placement = PlaceMap(mutation, *addr, len, flags, alignment, -1, exclusive);
    if (!placement) return SCE_KERNEL_ERROR_ENOMEM;
    void* placed = placement->address;
    flags = placement->flags;
    if (RemapFixedIntoRegistered(mutation, placed, len, prot, flags, -1, zero)) {
        EraseReservations(placed, len);
        RecordMap(placed, len, prot);
        SetSharedMapping(placed, len, false);
        *addr = placed;
        return 0;
    }
    if (FixedInSystemReserved(placed, len, flags)) return SCE_KERNEL_ERROR_ENOMEM;
    ClearFixedTarget(mutation, placed, len, flags);
#ifdef _WIN32
    void* mapped = MapAligned(placed, len, zero ? PROT_NONE : LinuxProtFromSce(prot), flags, alignment);
#else
    void* mapped = MapAligned(placed, len, LinuxProtFromSce(prot), flags, alignment);
#endif
    try {
#ifdef _WIN32
        if (zero) GuestArena::GuestArenaMapZero_nid_postfix(mapped, len);
#endif
#if defined(__linux__)
        if (t_mapFlexible && RegistersGpu(prot, zero)) BackFlexibleMapping(mapped, len, prot);
#endif
        const bool gpu = RegistersGpu(prot, zero);
        mutation.Add(mapped, len, (prot & 3) != 0, (prot & 2) != 0, gpu, gpu && (prot & GuestProtGpuWrite) != 0);
        if (gpu) mutation.NoteGpuMapping(mapped, len);
    } catch (...) {
        Unmap(mapped, len);
        throw;
    }
    *addr = mapped;
    EraseReservations(mapped, len);
    RecordMap(mapped, len, prot);
    SetSharedMapping(mapped, len, false);
    Trace("map anon %p+0x%zx prot=0x%x flags=0x%x", mapped, len, prot, flags);
    return 0;
}

int DoMapFlexibleAnon(void** addr, size_t len, int prot, int flags) {
#if defined(__linux__)
    t_mapFlexible = true;
    try {
        const int result = DoMapAnon(addr, len, prot, flags);
        t_mapFlexible = false;
        return result;
    } catch (...) {
        t_mapFlexible = false;
        throw;
    }
#else
    return DoMapAnon(addr, len, prot, flags);
#endif
}

int DoMapAnon(void** addr, size_t len, int prot, int flags, size_t alignment, bool exclusive, [[maybe_unused]] bool allowStackReplacement) {
    ValidateOutput(addr);
    if (len == 0 || (len & (PS5_PAGE_SIZE - 1)) != 0) return SCE_KERNEL_ERROR_EINVAL;
    RequireFixedTarget(*addr, len, flags, alignment, prot);
#ifdef _WIN32
    if (allowStackReplacement && (flags & GuestMapFixedFlag) != 0 && !KernelArena::Get().Owns(*addr, len)) {
        if ((prot & ~7) != 0 || (flags & ~(GuestMapFixedFlag | GuestMapNoOverwrite)) != 0)
            return SCE_KERNEL_ERROR_EINVAL;
        ValidateRange(*addr, len, ValidateAlignment(alignment));
        const auto start = reinterpret_cast<std::uintptr_t>(*addr);
        int result = SCE_KERNEL_ERROR_EINVAL;
        ReplaceGuestThreadStack(start, len, (prot & 3) == 3, [&] {
            if (exclusive || (flags & GuestMapNoOverwrite) != 0) {
                result = SCE_KERNEL_ERROR_ENOMEM;
                return false;
            }
            void* allocation = nullptr;
            for (auto cursor = start; cursor < start + len;) {
                MEMORY_BASIC_INFORMATION memory{};
                if (VirtualQuery(reinterpret_cast<void*>(cursor), &memory, sizeof(memory)) != sizeof(memory) ||
                    (memory.State != MEM_COMMIT && memory.State != MEM_RESERVE) || memory.Type != MEM_PRIVATE ||
                    (memory.Protect & PAGE_GUARD) != 0 ||
                    memory.RegionSize == 0 || reinterpret_cast<std::uintptr_t>(memory.BaseAddress) > cursor ||
                    memory.RegionSize > std::numeric_limits<std::uintptr_t>::max() - reinterpret_cast<std::uintptr_t>(memory.BaseAddress))
                    return false;
                if (allocation == nullptr) allocation = memory.AllocationBase;
                if (memory.AllocationBase != allocation) return false;
                const auto next = reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize;
                if (next <= cursor) return false;
                cursor = std::min(start + len, next);
            }
            std::lock_guard lock(g_protectionLock);
            auto replacement = g_protections;
            EraseProtections(start, start + len, replacement);
            const auto recorded = replacement.emplace(start, ProtectedRange{start + len, ReportedProtection(prot), ++MemoryState().lastMap}).first;
            result = SCE_KERNEL_ERROR_ENOMEM;
            if (!VirtualFree(*addr, len, MEM_DECOMMIT)) return false;
            if (VirtualAlloc(*addr, len, MEM_COMMIT, WinProtFromPosix(LinuxProtFromSce(prot))) != *addr) {
                const auto error = GetLastError();
                recorded->second.prot = 0;
                g_protections.swap(replacement);
                throw std::system_error(static_cast<int>(error), std::system_category(), "Guest stack replacement commit failed");
            }
            g_protections.swap(replacement);
            if ((prot & GuestProtGpuReadWrite) != 0) g_gpuMapped = true;
            EraseSharedMappingsLocked(start, start + len);
            DropRangeNames(start, len);
            result = 0;
            return true;
        });
        return result;
    }
#endif
    return MapAnonymous(addr, len, prot, flags, alignment, exclusive, false);
}

int DoMapZero(void** addr, size_t len, int prot, int flags) {
    ValidateOutput(addr);
    if (len == 0 || (len & (PS5_PAGE_SIZE - 1)) != 0) return SCE_KERNEL_ERROR_EINVAL;
    RequireFixedTarget(*addr, len, flags, PS5_PAGE_SIZE, prot);
#ifdef _WIN32
    if (LinuxProtFromSce(prot) != PROT_READ) throw std::invalid_argument("Zero pages are only readable: " + std::to_string(prot));
#endif
    return MapAnonymous(addr, len, prot, flags, PS5_PAGE_SIZE, false, true);
}

int DoMapFileBacked_nid_no_patch(void** addr, size_t len, int prot, int flags, int descriptor, std::uint64_t offset, size_t alignment) {
    ValidateOutput(addr);
    if (len == 0 || (len & (PS5_PAGE_SIZE - 1)) != 0 || (offset & (PS5_PAGE_SIZE - 1)) != 0 || len > static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max()) || offset > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) - len) return SCE_KERNEL_ERROR_EINVAL;
    RequireFixedTarget(*addr, len, flags & ~3, alignment, prot);
#if defined(__linux__) || defined(__APPLE__)
    const bool shared = (flags & 3) == 1;
    GuestAllocations::Mutation mutation;
    const auto placement = PlaceMap(mutation, *addr, len, flags & (GuestMapFixedFlag | GuestMapNoOverwrite | GuestMapNoCoalesce), alignment, -1);
    if (!placement) return SCE_KERNEL_ERROR_ENOMEM;
    void* placed = placement->address;
    flags = placement->flags;
    if (FixedInSystemReserved(placed, len, flags)) return SCE_KERNEL_ERROR_ENOMEM;
    ClearFixedTarget(mutation, placed, len, flags);
    void* mapped = MapPlaced(placed, len, PROT_NONE, flags, alignment);
    GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(mapped, len);
    const int nativeProtection = LinuxProtFromSce(prot);
    const int nativeFlags = (shared ? MAP_SHARED : MAP_PRIVATE) | MAP_FIXED;
#ifdef __APPLE__
    const int mappedProtection = nativeProtection & ~PROT_EXEC;
#else
    const int mappedProtection = nativeProtection;
#endif
    if (::mmap(mapped, len, mappedProtection, nativeFlags, descriptor, static_cast<off_t>(offset)) == MAP_FAILED) {
        const int error = errno;
        Unmap(mapped, len);
        throw std::system_error(error, std::generic_category(), "map guest shared memory");
    }
    if (mappedProtection != nativeProtection && ::mprotect(mapped, len, nativeProtection) != 0) {
        const int error = errno;
        Unmap(mapped, len);
        throw std::system_error(error, std::generic_category(), "make a guest file mapping executable");
    }
    try {
        mutation.Add(mapped, len, (prot & 3) != 0, (prot & 2) != 0, false);
    } catch (...) {
        Unmap(mapped, len);
        throw;
    }
    *addr = mapped;
    EraseReservations(mapped, len);
    RecordMap(mapped, len, prot);
    SetSharedMapping(mapped, len, shared);
    Trace("map file %p+0x%zx offset=0x%llx prot=0x%x flags=0x%x", mapped, len, static_cast<unsigned long long>(offset), prot, flags);
    return 0;
#elif defined(__EMSCRIPTEN__)
    static_cast<void>(prot);
    static_cast<void>(flags);
    static_cast<void>(descriptor);
    static_cast<void>(offset);
    static_cast<void>(alignment);
    throw std::system_error(ENOTSUP, std::generic_category(), "file-backed guest mmap is not supported in WebAssembly");
#else
    if ((flags & 3) != 1) throw std::system_error(ENOTSUP, std::generic_category(), "map file: a private file mapping is not mapped from the file on Windows");
    const HANDLE file = WindowsDescriptorHandle_nid_no_patch(descriptor);
    LARGE_INTEGER fileBytes{};
    if (!GetFileSizeEx(file, &fileBytes)) throw std::system_error(EBADF, std::generic_category(), "map file: read the file size");
    const auto fileEnd = static_cast<std::uint64_t>(fileBytes.QuadPart);
    const auto filePages = offset < fileEnd ? static_cast<std::size_t>(std::min<std::uint64_t>(len, (fileEnd - offset + PS5_PAGE_SIZE - 1) & ~static_cast<std::uint64_t>(PS5_PAGE_SIZE - 1))) : std::size_t{0};
    const int access = WindowsDescriptorAccess_nid_no_patch(file, descriptor, "mmap");
    if (access == 1) throw std::system_error(ENOTSUP, std::generic_category(), "map file: a shared mapping of a write-only descriptor is not implemented on Windows");
    if (access == 0 && (prot & PROT_WRITE) != 0) throw std::system_error(EACCES, std::generic_category(), "map file: a writable shared mapping of a read-only descriptor");
    const bool execute = (prot & PROT_EXEC) != 0;
    const DWORD viewProtection = execute ? (access == 2 ? PAGE_EXECUTE_READWRITE : PAGE_EXECUTE_READ) : (access == 2 ? PAGE_READWRITE : PAGE_READONLY);
    HANDLE section = nullptr;
    if (filePages != 0) {
        const ACCESS_MASK sectionAccess = FILE_READ_DATA | FILE_EXECUTE | (access == 2 ? FILE_WRITE_DATA : 0);
        const bool reopen = execute && (WindowsHandleAccess_nid_no_patch(file, descriptor, "mmap") & sectionAccess) != sectionAccess;
        const HANDLE source = reopen ? ReOpenFile(file, GENERIC_READ | GENERIC_EXECUTE | (access == 2 ? GENERIC_WRITE : 0), FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, 0) : file;
        if (source == INVALID_HANDLE_VALUE) {
            const DWORD error = GetLastError();
            throw std::system_error(error == ERROR_ACCESS_DENIED ? EACCES : EIO, std::generic_category(), "map file: reopen the file with execute access");
        }
        section = CreateFileMappingW(source, nullptr, viewProtection, 0, 0, nullptr);
        const DWORD sectionError = GetLastError();
        if (source != file) CloseHandle(source);
        if (section == nullptr) throw std::system_error(sectionError == ERROR_ACCESS_DENIED ? EACCES : EIO, std::generic_category(), "map file: create the file section");
    }
    const auto closeSection = [&] {
        if (section == nullptr) return;
        GuestArena::GuestArenaForgetSection_nid_postfix(section);
        CloseHandle(section);
    };
    GuestAllocations::Mutation mutation;
    void* placed = nullptr;
    void* mapped = nullptr;
    try {
        const auto placement = PlaceMap(mutation, *addr, len, flags & (GuestMapFixedFlag | GuestMapNoOverwrite | GuestMapNoCoalesce), alignment, -1);
        if (!placement) {
            closeSection();
            return SCE_KERNEL_ERROR_ENOMEM;
        }
        placed = placement->address;
        flags = placement->flags;
        if (FixedInSystemReserved(placed, len, flags)) {
            closeSection();
            return SCE_KERNEL_ERROR_ENOMEM;
        }
        ClearFixedTarget(mutation, placed, len, flags);
        mapped = MapPlaced(placed, len, PROT_NONE, flags, alignment);
        if (filePages != 0) GuestArena::GuestArenaMapFile_nid_postfix(mapped, filePages, section, offset, WinProtFromPosix(LinuxProtFromSce(prot)), viewProtection, static_cast<std::size_t>(std::min<std::uint64_t>(filePages, fileEnd - offset)));
        if (filePages != len) MarkFileMappingPastEnd(static_cast<unsigned char*>(mapped) + filePages, len - filePages);
        mutation.Add(mapped, len, (prot & 3) != 0, (prot & 2) != 0, false);
    } catch (...) {
        if (mapped != nullptr) Unmap(mapped, len);
        closeSection();
        throw;
    }
    closeSection();
    *addr = mapped;
    EraseReservations(mapped, len);
    RecordMap(mapped, len, prot);
    SetSharedMapping(mapped, len, true);
    Trace("map file %p+0x%zx offset=0x%llx prot=0x%x flags=0x%x", mapped, len, static_cast<unsigned long long>(offset), prot, flags);
    return 0;
#endif
}

int DoMapShared(void** addr, size_t len, int prot, HostSharedMemory object) {
    ValidateOutput(addr);
    if (len == 0 || (len & (PS5_PAGE_SIZE - 1)) != 0) return SCE_KERNEL_ERROR_EINVAL;
    const auto nativeProtection = LinuxProtFromSce(prot);
    GuestAllocations::Mutation mutation;
    void* mapped = MapPlaced(*addr, len, PROT_NONE, 0, PS5_PAGE_SIZE);
    try {
#if defined(_WIN32)
        GuestArena::GuestArenaMap_nid_postfix(mapped, len, object, 0, WinProtFromPosix(nativeProtection));
#elif defined(__APPLE__)
        if (::mmap(mapped, len, nativeProtection & ~PROT_EXEC, MAP_SHARED | MAP_FIXED, object, 0) == MAP_FAILED) throw std::system_error(errno, std::generic_category(), "map shared memory");
        if ((nativeProtection & PROT_EXEC) != 0 && ::mprotect(mapped, len, nativeProtection) != 0) throw std::system_error(errno, std::generic_category(), "make shared memory executable");
#elif defined(__EMSCRIPTEN__)
        static_cast<void>(object);
        throw std::system_error(ENOTSUP, std::generic_category(), "shared memory mappings are not supported in WebAssembly");
#else
        if (::mmap(mapped, len, nativeProtection, MAP_SHARED | MAP_FIXED, object, 0) == MAP_FAILED) throw std::system_error(errno, std::generic_category(), "map shared memory");
#endif
        mutation.Add(mapped, len, (prot & 3) != 0, (prot & 2) != 0, false);
    } catch (...) {
        Unmap(mapped, len);
        throw;
    }
    *addr = mapped;
    RecordMap(mapped, len, prot);
    SetSharedMapping(mapped, len, true);
    Trace("map shared %p+0x%zx prot=0x%x", mapped, len, prot);
    return 0;
}

#ifdef _WIN32
static int PosixRightsFromWin(DWORD protection) {
    switch (protection & 0xff) {
    case PAGE_NOACCESS: return PROT_NONE;
    case PAGE_READONLY: return PROT_READ;
    case PAGE_READWRITE:
    case PAGE_WRITECOPY: return PROT_READ | PROT_WRITE;
    case PAGE_EXECUTE: return PROT_EXEC;
    case PAGE_EXECUTE_READ: return PROT_READ | PROT_EXEC;
    case PAGE_EXECUTE_READWRITE:
    case PAGE_EXECUTE_WRITECOPY: return PROT_READ | PROT_WRITE | PROT_EXEC;
    default: throw std::runtime_error("Unknown Windows page protection of a mapped view");
    }
}

static bool IsGuestModuleImage(const void* base) {
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(address);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0) return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(address + static_cast<std::uintptr_t>(dos->e_lfanew));
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return false;
    const auto* sections = IMAGE_FIRST_SECTION(nt);
    const auto sectionCount = nt->FileHeader.NumberOfSections;
    for (unsigned i = 0; i < sectionCount; ++i) {
        if (std::strncmp(reinterpret_cast<const char*>(sections[i].Name), ".elf0", IMAGE_SIZEOF_SHORT_NAME) == 0) return true;
    }
    return false;
}
#else
struct GuestImageOverlap {
    std::uintptr_t base = 0;
    bool guestModule = false;
    bool containsStart = false;
};

struct GuestImageSearch {
    std::uintptr_t start = 0;
    std::uintptr_t end = 0;
    std::uintptr_t requested = 0;
    std::uintptr_t pageSize = 0;
    bool first = true;
    std::vector<GuestImageOverlap> images;
};

static int FindImagesOverlapping(dl_phdr_info* image, std::size_t, void* data) {
    auto& search = *static_cast<GuestImageSearch*>(data);
    const bool main = search.first;
    search.first = false;
    GuestImageOverlap overlap{.base = image->dlpi_addr, .guestModule = image->dlpi_name != nullptr && std::string_view(image->dlpi_name).ends_with(".guest.prx")};
    bool overlaps = false;
    for (int index = 0; index < image->dlpi_phnum; ++index) {
        const auto& header = image->dlpi_phdr[index];
        if (header.p_type != PT_LOAD) continue;
        const auto start = (image->dlpi_addr + header.p_vaddr) & ~(search.pageSize - 1);
        const auto end = (image->dlpi_addr + header.p_vaddr + header.p_memsz + search.pageSize - 1) & ~(search.pageSize - 1);
        if (search.end <= start || search.start >= end) continue;
        overlaps = true;
        if (search.requested >= start && search.requested < end) overlap.containsStart = true;
    }
    if (overlaps && !main) search.images.push_back(overlap);
    return 0;
}
#endif

static bool HoldsFlexiblePage(const GuestAllocations::Mutation& mutation, std::uintptr_t first, std::uintptr_t end) {
    bool found = false;
    mutation.ForRegistered(reinterpret_cast<const void*>(first), end - first, [&](const void* piece, std::size_t pieceBytes) {
        auto cursor = reinterpret_cast<std::uintptr_t>(piece);
        const auto pieceEnd = cursor + pieceBytes;
        while (!found && cursor < pieceEnd) {
            if (const auto reservation = FindReservation(cursor)) {
                cursor = reservation->second.end;
                continue;
            }
            if (const auto commit = FindPoolCommit(cursor)) {
                cursor = commit->second.end;
                continue;
            }
            {
                std::lock_guard lock(g_directLock);
                const auto next = g_directMappings.upper_bound(cursor);
                if (next != g_directMappings.begin() && std::prev(next)->second.end > cursor) {
                    cursor = std::prev(next)->second.end;
                    continue;
                }
            }
            const auto range = mutation.Lookup(cursor);
            found = range->releasable;
            cursor = range->address + range->bytes;
        }
    });
    return found;
}

static bool OnGuestThreadStack(std::uintptr_t address, std::size_t len, int prot, std::uintptr_t* stackStart, std::uintptr_t* stackEnd) {
    return (prot & GuestProtGpuReadWrite) == 0 && GuestThreadStack(address, stackStart, stackEnd) && address >= *stackStart && address + len <= *stackEnd;
}

static bool HostStackPage(std::uintptr_t page) {
    return !GuestThreadStackHostRanges(page, page + PS5_PAGE_SIZE).empty();
}

static void GuestPageBounds(std::uintptr_t address, std::size_t len, std::uintptr_t* first, std::uintptr_t* end) {
    constexpr auto pageMask = static_cast<std::uintptr_t>(PS5_PAGE_SIZE - 1);
    *first = address & ~pageMask;
    *end = (address + len + pageMask) & ~pageMask;
#ifdef __APPLE__
    GuestAllocations::GuestAllocationsGuestPages_nid_postfix(address, len, PS5_PAGE_SIZE, first, end);
#endif
}

struct StackPart {
    std::uintptr_t requested = 0;
    std::uintptr_t inside = 0;
    std::uintptr_t end = 0;
    std::uintptr_t stackEnd = 0;
    bool hostStack = false;
};

static std::optional<StackPart> GuestStackPart(std::uintptr_t address, std::size_t len, int prot, std::uintptr_t stackStart, std::uintptr_t stackEnd) {
    constexpr std::uintptr_t hostPageMask = 0xfff;
    std::uintptr_t first = 0;
    std::uintptr_t end = 0;
    GuestPageBounds(address, len, &first, &end);
    StackPart part{.requested = std::max(first, (stackStart + hostPageMask) & ~hostPageMask), .end = std::min(end, stackEnd & ~hostPageMask), .stackEnd = stackEnd & ~hostPageMask};
    if (part.requested >= part.end) return std::nullopt;
    part.inside = part.requested;
#ifdef _WIN32
    part.hostStack = !KernelArena::Get().Owns(reinterpret_cast<void*>(part.requested), static_cast<std::size_t>(part.end - part.requested));
    const bool reserveBottom = part.hostStack && LinuxProtFromSce(prot) != PROT_NONE && AtStackReserveBottom(part.requested, part.end);
    if (part.hostStack && !reserveBottom) part.inside = AboveStackGuard(part.requested, part.end);
#else
    (void)prot;
#endif
    return part;
}

static void ProtectStackPart(const StackPart& part, int nativeProtection) {
    if (part.inside == part.end) return;
    auto* insidePointer = reinterpret_cast<void*>(part.inside);
    const auto insideBytes = static_cast<std::size_t>(part.end - part.inside);
#ifdef _WIN32
    if (nativeProtection != PROT_NONE && part.hostStack) CommitReservedPages(insidePointer, insideBytes);
    const bool protectedPages = mprotect(insidePointer, insideBytes, nativeProtection) == 0;
#elif defined(__APPLE__)
    const int error = GuestWriteWatch::GuestWriteWatchProtect_nid_postfix(insidePointer, insideBytes, nativeProtection);
    if (error != 0) errno = error;
    const bool protectedPages = error == 0;
#elif defined(__linux__)
    const auto protect = [&] {
        const int error = GuestWriteWatch::GuestWriteWatchProtect_nid_postfix(insidePointer, insideBytes, nativeProtection);
        if (error != 0) errno = error;
        return error == 0;
    };
    bool protectedPages = protect();
    if (!protectedPages && errno == ENOMEM) {
        MapUnmappedPages(insidePointer, static_cast<std::size_t>(part.stackEnd - part.inside));
        protectedPages = protect();
    }
#else
    const bool protectedPages = mprotect(insidePointer, insideBytes, nativeProtection) == 0;
#endif
    if (!protectedPages) throw std::system_error(errno, std::generic_category(), "mprotect failed");
}

static void RecordStackPart(const StackPart& part, int prot) {
    if (part.inside != part.requested) RecordProtection(reinterpret_cast<const void*>(part.requested), static_cast<std::size_t>(part.inside - part.requested), prot);
    if (part.inside == part.end) return;
    const auto insideBytes = static_cast<std::size_t>(part.end - part.inside);
    NoteGuestStackProtection(part.inside, insideBytes, (prot & 3) == 3);
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(part.inside, insideBytes);
    RecordProtection(reinterpret_cast<const void*>(part.inside), insideBytes, prot);
}

static int ProtectRegisteredRanges(GuestAllocations::Mutation& mutation, const std::vector<std::pair<std::uintptr_t, std::uintptr_t>>& ranges, const GuestAllocations::Spans& unreadableStacks, std::uintptr_t requested, int prot, bool requireMappedStart, PoolCommitment commitment, bool refuseFlexible, const std::function<void()>& updateWhileRegistryHeld) {
    const auto nativeProtection = LinuxProtFromSce(prot);
    const auto deadline = GuestAllocations::GuestAllocationsPinDeadline_nid_postfix();
    GuestAllocations::Spans spans;
    std::size_t registeredSpans = 0;
    GuestAllocations::Spans unchanged;
    do {
        spans.clear();
        unchanged.clear();
        for (std::size_t index = 0; index < ranges.size(); ++index) {
            const auto [address, rangeEnd] = ranges[index];
            std::uintptr_t first = 0;
            std::uintptr_t end = 0;
            GuestPageBounds(address, rangeEnd - address, &first, &end);
            auto bytes = static_cast<std::size_t>(end - first);
            const void* pointer = reinterpret_cast<const void*>(first);
            if (refuseFlexible && HoldsFlexiblePage(mutation, first, rangeEnd)) return SCE_KERNEL_ERROR_ENOTSUP;
#ifdef _WIN32
            for (auto cursor = first; cursor < end;) {
                MEMORY_BASIC_INFORMATION view{};
                if (VirtualQuery(reinterpret_cast<const void*>(cursor), &view, sizeof(view)) != sizeof(view)) {
                    if (GetLastError() == ERROR_INVALID_PARAMETER) break;
                    throw std::runtime_error("Cannot query guest memory protection range");
                }
                if (view.Type == MEM_IMAGE) {
                    if (view.AllocationBase == GetModuleHandleW(nullptr)) mutation.RegisterMainImage();
                    else if (IsGuestModuleImage(view.AllocationBase)) mutation.RegisterImage(view.AllocationBase);
                    else if (cursor == first) throw std::invalid_argument("Memory protection of a foreign image is not supported");
                }
                if (view.Type == MEM_MAPPED && (nativeProtection & ~PosixRightsFromWin(view.AllocationProtect)) != 0)
                    throw std::system_error(EACCES, std::generic_category(), "mprotect above the maximum protection of a mapped view");
                cursor = reinterpret_cast<std::uintptr_t>(view.BaseAddress) + view.RegionSize;
            }
#else
            mutation.RegisterMainImage();
            GuestImageSearch search{.start = first, .end = end, .requested = requested, .pageSize = static_cast<std::uintptr_t>(::sysconf(_SC_PAGESIZE))};
            dl_iterate_phdr(FindImagesOverlapping, &search);
            for (const auto& image : search.images) {
                if (image.guestModule) mutation.RegisterImage(reinterpret_cast<const void*>(image.base));
                else if (image.containsStart) throw std::invalid_argument("Memory protection of a foreign image is not supported");
            }
            mutation.TrimToRegistered(PS5_PAGE_SIZE, pointer, bytes);
#endif
            bool startMapped = false;
            mutation.ForRegistered(pointer, bytes, [&](const void* span, std::size_t spanBytes) {
                startMapped = startMapped || span == pointer;
                const bool kept = commitment == PoolCommitment::None && KeepsHostRights(mutation, span, spanBytes, prot);
                (kept ? unchanged : spans).emplace_back(reinterpret_cast<std::uintptr_t>(span), spanBytes);
            });
            if (requireMappedStart && index == 0 && !startMapped) return SCE_KERNEL_ERROR_EINVAL;
        }
        registeredSpans = spans.size();
        spans.insert(spans.end(), unreadableStacks.begin(), unreadableStacks.end());
    } while (mutation.WaitedForPins(spans, deadline));
    spans.resize(registeredSpans);
    GuestAllocations::Spans runs;
    for (const auto& [spanAddress, spanBytes] : spans) {
        const auto* span = reinterpret_cast<const void*>(spanAddress);
        try {
            mutation.Protect(span, spanBytes, (prot & 3) != 0, (prot & 2) != 0, (prot & GuestProtGpuReadWrite) != 0, (prot & GuestProtGpuWrite) != 0, [&] {
#if defined(__APPLE__) || defined(__linux__)
                const int error = GuestWriteWatch::GuestWriteWatchProtect_nid_postfix(const_cast<void*>(span), spanBytes, nativeProtection);
#else
                const int error = mprotect(const_cast<void*>(span), spanBytes, nativeProtection) != 0 ? errno : 0;
#endif
                if (error != 0) throw std::system_error(error, std::generic_category(), "mprotect failed");
            });
            RecordProtection(span, spanBytes, prot);
        } catch (...) {
            ForgetNativeProtection(span, spanBytes);
            throw;
        }
        for (const auto& [start, length] : MovePoolCommitment(span, spanBytes, commitment)) ForgetMap(reinterpret_cast<const void*>(start), length);
        if (!runs.empty() && runs.back().first + runs.back().second == spanAddress) runs.back().second += spanBytes;
        else runs.emplace_back(spanAddress, spanBytes);
    }
    if (commitment == PoolCommitment::Commit) {
        for (const auto& [start, length] : runs) RecordMap(reinterpret_cast<const void*>(start), length, prot);
    }
    for (const auto& [spanAddress, spanBytes] : unchanged) {
        RecordProtection(reinterpret_cast<const void*>(spanAddress), spanBytes, prot);
        NoteKeptRights(reinterpret_cast<const void*>(spanAddress), spanBytes, prot);
    }
    if (updateWhileRegistryHeld && !ranges.empty()) updateWhileRegistryHeld();
    return 0;
}

static int ProtectAndUpdate(const void* addr, size_t len, int prot, bool requireMappedStart, PoolCommitment commitment, bool refuseFlexible, const std::function<void()>& updateWhileRegistryHeld) {
    Trace("protect %p+0x%zx prot=0x%x", addr, len, prot);
    const auto address = reinterpret_cast<std::uintptr_t>(addr);
    constexpr auto pageMask = static_cast<std::uintptr_t>(PS5_PAGE_SIZE - 1);
    const auto limit = std::numeric_limits<std::uintptr_t>::max();
    if (address == 0 || len == 0 || len > limit - address || address + len > limit - pageMask) throw std::invalid_argument("Invalid guest memory protection range");
    std::uintptr_t first = 0;
    std::uintptr_t end = 0;
    GuestPageBounds(address, len, &first, &end);
    if (refuseFlexible) {
        const GuestAllocations::Mutation mutation;
        if (HoldsFlexiblePage(mutation, first, address + len)) return SCE_KERNEL_ERROR_ENOTSUP;
    }
    RequireProtectTarget(addr, len, prot);
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> parts;
    auto cursor = address;
    for (const auto& [low, high] : GuestThreadStackHostRanges(first, end)) {
        if (requireMappedStart && low <= address && address < high) return SCE_KERNEL_ERROR_EINVAL;
        if (cursor < std::min(low, address + len)) parts.emplace_back(cursor, std::min(low, address + len));
        cursor = std::max(cursor, high);
    }
    if (cursor < address + len) parts.emplace_back(cursor, address + len);
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> registered;
    std::vector<StackPart> stacks;
    bool onStack = false;
    for (auto [low, high] : parts) {
        std::uintptr_t stackStart = 0;
        std::uintptr_t stackEnd = 0;
        if (OnGuestThreadStack(low, high - low, prot, &stackStart, &stackEnd)) {
            onStack = true;
            if (const auto part = GuestStackPart(low, high - low, prot, stackStart, stackEnd)) stacks.push_back(*part);
            continue;
        }
        if (HostStackPage(low & ~pageMask)) {
            if (requireMappedStart && low == address) return SCE_KERNEL_ERROR_EINVAL;
            low = (low + pageMask) & ~pageMask;
        }
        if (HostStackPage((high - 1) & ~pageMask)) high = (high - 1) & ~pageMask;
        if (low < high) registered.emplace_back(low, high);
    }
    if (registered.empty() && !onStack) return requireMappedStart ? SCE_KERNEL_ERROR_EINVAL : 0;
    const auto nativeProtection = LinuxProtFromSce(prot);
    GuestAllocations::Spans unreadableStacks;
    if ((nativeProtection & PROT_READ) == 0) {
        for (const auto& part : stacks) {
            if (part.inside != part.end) unreadableStacks.emplace_back(part.inside, static_cast<std::size_t>(part.end - part.inside));
        }
    }
    std::optional<GuestAllocations::Mutation> mutation;
    if (!registered.empty() || !unreadableStacks.empty()) {
        mutation.emplace();
        const bool startRegistered = !registered.empty() && registered.front().first == address;
        if (const int result = ProtectRegisteredRanges(*mutation, registered, unreadableStacks, address, prot, requireMappedStart && startRegistered, commitment, refuseFlexible, updateWhileRegistryHeld); result != 0) return result;
    }
    if (unreadableStacks.empty()) mutation.reset();
    std::size_t changed = 0;
    std::exception_ptr failure;
    try {
        for (; changed < stacks.size(); ++changed) ProtectStackPart(stacks[changed], nativeProtection);
    } catch (...) {
        failure = std::current_exception();
    }
    mutation.reset();
    for (std::size_t index = 0; index < changed; ++index) RecordStackPart(stacks[index], prot);
    if (failure) std::rethrow_exception(failure);
    return 0;
}

int DoMprotect(const void* addr, size_t len, int prot, bool requireMappedStart, PoolCommitment commitment) {
    return ProtectAndUpdate(addr, len, prot, requireMappedStart, commitment, false, {});
}

static void RetypeMappedRange(const void* addr, size_t len, int type) {
    PauseBeforeRetype();
    const auto address = reinterpret_cast<std::uintptr_t>(addr);
    constexpr auto pageMask = static_cast<std::uintptr_t>(PS5_PAGE_SIZE - 1);
    const auto first = address & ~pageMask;
    const auto end = (address + len + pageMask) & ~pageMask;
    const auto pool = DirectMemoryPoolLock();
    std::lock_guard lock(g_directLock);
    std::vector<std::pair<std::uint64_t, std::size_t>> physical;
    auto it = g_directMappings.lower_bound(first);
    if (it != g_directMappings.begin() && std::prev(it)->second.end > first) --it;
    for (; it != g_directMappings.end() && it->first < end; ++it) {
        const auto low = std::max(it->first, first);
        const auto high = std::min(it->second.end, end);
        physical.emplace_back(it->second.phys + low - it->first, high - low);
    }
    for (const auto& [phys, bytes] : physical) DirectMemoryRetypeLocked(pool, static_cast<int64_t>(phys), bytes, type);
}

int DoMtypeprotect(const void* addr, size_t len, int type, int prot, bool requireMappedStart, PoolCommitment commitment, bool refuseFlexible) {
    bool retyped = false;
    const int result = ProtectAndUpdate(addr, len, prot, requireMappedStart, commitment, refuseFlexible, [&] {
        RetypeMappedRange(addr, len, type);
        retyped = true;
    });
    if (result == 0 && !retyped) RetypeMappedRange(addr, len, type);
    return result;
}

int DoMunmap(void* addr, size_t len) {
    Trace("unmap %p+0x%zx", addr, len);
    if (len == 0 || (len & (PS5_PAGE_SIZE - 1)) != 0 || !addr) return SCE_KERNEL_ERROR_EINVAL;
    GuestArena::GuestArenaRequireMapperAccess_nid_no_patch(addr, len);
    GuestAllocations::Mutation mutation;
    const auto deadline = GuestAllocations::GuestAllocationsPinDeadline_nid_postfix();
    do {
        if (!mutation.Overlaps(addr, len)) return 0;
    } while (mutation.WaitedForPins(TargetSpans(addr, len), deadline));
    UnmapRegistered(mutation, addr, len);
    return 0;
}

static bool RegisteredPiecesReleasable(const GuestAllocations::Mutation& mutation, const void* addr, size_t len) {
    bool releasable = true;
    mutation.ForRegistered(addr, len, [&](const void* piece, std::size_t bytes) { releasable = releasable && mutation.Covers(piece, bytes); });
    return releasable;
}

static bool ArenaUsedOutsideRegistered(const GuestAllocations::Mutation& mutation, const void* addr, size_t len) {
    if (!GuestArena::GuestArenaAvailable_nid_postfix()) return false;
    const auto start = reinterpret_cast<std::uintptr_t>(addr);
    auto cursor = start;
    bool used = false;
    const auto checkGapBefore = [&](std::uintptr_t end) {
        std::uintptr_t usedStart = 0, usedEnd = 0;
        if (cursor < end && GuestArena::GuestArenaNextUsed_nid_no_patch(cursor, &usedStart, &usedEnd) && usedStart < end) used = true;
    };
    mutation.ForRegistered(addr, len, [&](const void* piece, std::size_t bytes) {
        const auto base = reinterpret_cast<std::uintptr_t>(piece);
        checkGapBefore(base);
        cursor = base + bytes;
    });
    checkGapBefore(start + len);
    return used;
}

static bool IsUnbackedReservationRange([[maybe_unused]] const GuestAllocations::Mutation& mutation,
                                       const void* addr, size_t len, [[maybe_unused]] std::uint64_t reservedSerial) {
#ifdef _WIN32
    const auto start = reinterpret_cast<std::uintptr_t>(addr);
    const auto end = start + len;
    for (auto cursor = start; cursor < end;) {
        MEMORY_BASIC_INFORMATION memory{};
        if (VirtualQuery(reinterpret_cast<const void*>(cursor), &memory, sizeof(memory)) != sizeof(memory) ||
            memory.State != MEM_RESERVE)
            return false;
        const auto regionEnd = reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize;
        if (regionEnd <= cursor) return false;
        cursor = regionEnd;
    }
    return true;
#else
    const auto serial = ReservationMappingSerial(mutation, addr, len);
    return serial != 0 && serial <= reservedSerial;
#endif
}

int DoReserveVirtual(void** addr, size_t len, int flags, size_t alignment, bool* refinedReservation) {
    constexpr int GuestMapNoOverwrite = 0x80;
    constexpr int GuestMapNoCoalesce = 0x400000;
    ValidateOutput(addr);
    if (len == 0 || (len & (PS5_PAGE_SIZE - 1)) != 0) return SCE_KERNEL_ERROR_EINVAL;
    GuestAllocations::Mutation mutation;
    const bool fixed = *addr != nullptr && (flags & GuestMapFixedFlag) != 0;
    if (fixed) {
        if (GuestArena::GuestArenaMapperOnly_nid_no_patch(*addr, len)) {
            if (!FixedReserveValid(*addr, len, alignment)) return SCE_KERNEL_ERROR_EINVAL;
            GuestArena::GuestArenaRequireMapperAccess_nid_no_patch(*addr, len);
        }
        if (GuestArena::GuestArenaAvailable_nid_postfix() && !GuestArena::GuestArenaFixedTarget_nid_no_patch(*addr, len)) return SCE_KERNEL_ERROR_EINVAL;
        if (GuestArena::GuestArenaOverlapsSystemReserved_nid_no_patch(reinterpret_cast<std::uintptr_t>(*addr), len)) return SCE_KERNEL_ERROR_ENOMEM;
        const auto deadline = GuestAllocations::GuestAllocationsPinDeadline_nid_postfix();
        do {
            if (FixedNoOverwriteConflict(mutation, *addr, len, flags)) {
                constexpr int SeparateReservation = GuestMapNoOverwrite | GuestMapNoCoalesce;
                if (refinedReservation == nullptr || (flags & SeparateReservation) != SeparateReservation ||
                    !mutation.Covers(*addr, len))
                    return SCE_KERNEL_ERROR_ENOMEM;
                const auto start = reinterpret_cast<std::uintptr_t>(*addr);
                const auto parent = FindReservation(start);
                if (!parent || len > parent->second.end - start) return SCE_KERNEL_ERROR_ENOMEM;
                try {
                    ValidateRange(*addr, len, ValidateAlignment(alignment));
                } catch (const std::invalid_argument&) {
                    return SCE_KERNEL_ERROR_EINVAL;
                }
                if (!IsUnbackedReservationRange(mutation, *addr, len, parent->second.mappingSerial))
                    return SCE_KERNEL_ERROR_ENOMEM;
                try {
                    RecordReservation(*addr, len, parent->second.mappingSerial);
                } catch (const std::bad_alloc&) {
                    return SCE_KERNEL_ERROR_ENOMEM;
                }
                *refinedReservation = true;
                Trace("reserve within existing reservation %p+0x%zx flags=0x%x align=0x%zx", *addr, len, flags, alignment);
                return 0;
            }
        } while (mutation.WaitedForPins(TargetSpans(*addr, len), deadline));
        if (mutation.Covers(*addr, len)) {
            if ((flags & GuestMapNoOverwrite) == 0 && RemapFixedIntoRegistered(mutation, *addr, len, 0, GuestMapFixedFlag)) {
                RecordReservation(*addr, len, ReservationMappingSerial(mutation, *addr, len));
                return 0;
            }
        }
        if (!RegisteredPiecesReleasable(mutation, *addr, len)) mutation.RequireAvailable(*addr, len);
        if (ArenaUsedOutsideRegistered(mutation, *addr, len)) return SCE_KERNEL_ERROR_ENOMEM;
        try {
            ValidateAlignment(alignment);
            ValidateRange(*addr, len, PS5_PAGE_SIZE);
        } catch (const std::invalid_argument&) {
            return SCE_KERNEL_ERROR_EINVAL;
        }
        ClearFixedTarget(mutation, *addr, len, flags);
    }
    void* mapped = nullptr;
    if (fixed) {
        try {
            mapped = MapAligned(*addr, len, PROT_NONE, GuestMapFixedFlag | (flags & GuestMapNoCoalesce), alignment, !InMapperWindow(*addr, len));
        } catch (const std::invalid_argument&) {
            return SCE_KERNEL_ERROR_EINVAL;
        }
    } else {
        mapped = MapAligned(*addr, len, PROT_NONE, 0, alignment);
    }
    try {
        mutation.Add(mapped, len, false, false, false);
    } catch (...) {
        Unmap(mapped, len);
        throw;
    }
    *addr = mapped;
    RecordReservation(mapped, len, ReservationMappingSerial(mutation, mapped, len));
    Trace("reserve %p+0x%zx flags=0x%x align=0x%zx", mapped, len, flags, alignment);
    return 0;
}

void CreateDirectMemoryBacking(int64_t start, size_t len) {
    std::lock_guard lock(g_directLock);
    const auto first = static_cast<std::uint64_t>(start);
    const auto last = first + len;
    if (auto block = g_physBlocks.upper_bound(first); (block != g_physBlocks.end() && block->first < last) || (block != g_physBlocks.begin() && std::prev(block)->second.end > first)) throw std::runtime_error("physical allocation overlaps live direct memory");
#if defined(__linux__)
    RegisterSharedBacking();
#endif
    const auto backing = std::make_shared<PhysicalBacking>(len, first);
    std::map<std::uint64_t, PhysicalPage> pages;
    for (std::size_t offset = 0; offset < len; offset += PS5_PAGE_SIZE) pages.emplace(first + offset, PhysicalPage{backing, offset});
    g_physBlocks.emplace(first, PhysicalBlock{last, first, backing});
    g_physPages.merge(pages);
    Trace("allocate physical 0x%llx+0x%zx", static_cast<unsigned long long>(first), len);
}

void ForgetDirectMemory(int64_t start, size_t len) {
    const auto first = static_cast<std::uint64_t>(start);
    std::lock_guard lock(g_directLock);
    ValidatePhysicalRange(first, len);
    SplitPhysicalBlock(first);
    SplitPhysicalBlock(first + len);
    EraseProtectionLimits(first, first + len);
    g_physBlocks.erase(g_physBlocks.lower_bound(first), g_physBlocks.lower_bound(first + len));
    g_physPages.erase(g_physPages.lower_bound(first), g_physPages.lower_bound(first + len));
    ErasePhysMappings(first, first + len);
    Trace("release physical 0x%llx+0x%zx", static_cast<unsigned long long>(first), len);
}

bool LimitDirectMemoryProtection(int64_t start, size_t len, int prot) {
    const auto first = static_cast<std::uint64_t>(start);
    std::lock_guard lock(g_directLock);
    if (FirstUnallocatedPage(first, len)) return false;
    EraseProtectionLimits(first, first + len);
    g_protectionLimits.emplace(first, ProtectionLimit{first + len, prot});
    return true;
}

bool DirectMemoryProtectionAllowed(int64_t start, size_t len, int prot) {
    const auto first = static_cast<std::uint64_t>(start);
    const auto last = first + len;
    std::lock_guard lock(g_directLock);
    auto limit = g_protectionLimits.upper_bound(first);
    if (limit != g_protectionLimits.begin() && std::prev(limit)->second.end > first) --limit;
    for (; limit != g_protectionLimits.end() && limit->first < last; ++limit) {
        if ((prot & ~limit->second.prot) != 0) return false;
    }
    return true;
}

bool GuestReservation(std::uintptr_t addr, std::uintptr_t* start, std::uintptr_t* end) {
    const auto containing = FindReservation(addr);
    if (!containing) return false;
    *start = containing->first;
    *end = containing->second.end;
    return true;
}

bool GuestPoolCommit(std::uintptr_t addr) { return FindPoolCommit(addr).has_value(); }

std::size_t PoolCommittedBytes() {
    std::lock_guard lock(g_reservationLock);
    std::size_t bytes = 0;
    for (const auto& [start, range] : g_poolCommits) bytes += range.end - start;
    return bytes;
}

bool GuestProtection(uintptr_t addr, int* prot) {
    std::lock_guard lock(g_protectionLock);
    auto next = g_protections.upper_bound(addr);
    if (next == g_protections.begin()) return false;
    const auto containing = std::prev(next);
    if (addr >= containing->second.end) return false;
    *prot = containing->second.prot;
    return true;
}

bool GuestMapRange(std::uintptr_t addr, std::uintptr_t* start, std::uintptr_t* end, int* prot) {
    std::lock_guard lock(g_protectionLock);
    const auto next = g_protections.upper_bound(addr);
    if (next == g_protections.begin()) return false;
    const auto containing = std::prev(next);
    if (addr >= containing->second.end || containing->second.map == 0) return false;
    *start = containing->first;
    *end = containing->second.end;
    *prot = containing->second.prot;
    return true;
}

void GuestPageTableUsage(std::uint64_t granularity, std::uint64_t* cpuEntries, std::uint64_t* gpuEntries) {
    constexpr std::uint64_t GpuDirectorySpan = 1ULL << 30;
    constexpr std::uint64_t FirstGpuMappingCpuEntries = 1;
    constexpr std::uint64_t FirstGpuMappingGpuEntries = 3;
    struct DirectSpan {
        std::uintptr_t start;
        std::uintptr_t end;
        std::uint64_t phys;
    };
    std::vector<DirectSpan> direct;
    {
        std::lock_guard lock(g_directLock);
        direct.reserve(g_directMappings.size());
        for (const auto& [start, mapping] : g_directMappings) direct.push_back({start, mapping.end, mapping.phys});
    }
    const auto largePage = [&](std::uintptr_t granule) {
        const auto next = std::upper_bound(direct.begin(), direct.end(), granule, [](std::uintptr_t address, const DirectSpan& span) { return address < span.start; });
        if (next == direct.begin()) return false;
        const auto& span = *std::prev(next);
        return granule + granularity <= span.end && (span.phys + (granule - span.start)) % granularity == 0;
    };
    std::uint64_t cpu = 0;
    std::uint64_t gpu = 0;
    std::uint64_t cpuNext = 0;
    std::uint64_t gpuNext = 0;
    std::uint64_t directoryNext = 0;
    std::lock_guard lock(g_protectionLock);
    for (const auto& [start, range] : g_protections) {
        if (range.end <= start) continue;
        const auto first = start / granularity;
        const auto last = (range.end - 1) / granularity;
        if (last + 1 > std::max(first, cpuNext)) cpu += last + 1 - std::max(first, cpuNext);
        cpuNext = std::max(cpuNext, last + 1);
        if ((range.prot & GuestProtGpuReadWrite) == 0) continue;
        const auto firstDirectory = start / GpuDirectorySpan;
        const auto lastDirectory = (range.end - 1) / GpuDirectorySpan;
        if (lastDirectory + 1 > std::max(firstDirectory, directoryNext)) gpu += lastDirectory + 1 - std::max(firstDirectory, directoryNext);
        directoryNext = std::max(directoryNext, lastDirectory + 1);
        for (auto granule = std::max(first, gpuNext); granule <= last; ++granule) {
            const auto address = static_cast<std::uintptr_t>(granule * granularity);
            if (address < start || address + granularity > range.end || !largePage(address)) ++gpu;
        }
        gpuNext = std::max(gpuNext, last + 1);
    }
    *cpuEntries = cpu + (g_gpuMapped ? FirstGpuMappingCpuEntries : 0);
    *gpuEntries = gpu + (g_gpuMapped ? FirstGpuMappingGpuEntries : 0);
}

bool QueryDirectMapping(std::uintptr_t address, std::uintptr_t* start, std::uintptr_t* end, std::uint64_t* offset, int* memoryType, std::uintptr_t mapStart, std::uintptr_t mapEnd) {
    std::uint64_t phys;
    {
        std::lock_guard lock(g_directLock);
        const auto next = g_directMappings.upper_bound(address);
        const auto it = next == g_directMappings.begin() ? g_directMappings.end() : std::prev(next);
        if (it == g_directMappings.end() || address >= it->second.end) {
            if (mapStart < mapEnd) {
                *start = it == g_directMappings.end() ? mapStart : std::max(mapStart, it->second.end);
                *end = next == g_directMappings.end() ? mapEnd : std::min(mapEnd, next->first);
            }
            return false;
        }
        *start = it->first;
        *end = it->second.end;
        phys = it->second.phys + (address - it->first);
        const auto oneRun = [&] {
            auto piece = g_directMappings.upper_bound(mapStart);
            if (piece == g_directMappings.begin()) return false;
            --piece;
            for (auto cursor = mapStart; cursor < mapEnd; ++piece) {
                if (piece == g_directMappings.end() || piece->first > cursor || piece->second.end <= cursor) return false;
                if (piece->second.phys + (cursor - piece->first) + address != phys + cursor) return false;
                cursor = piece->second.end;
            }
            return true;
        };
        if (mapStart < mapEnd && oneRun()) {
            *start = mapStart;
            *end = mapEnd;
        }
    }
    *offset = phys - (address - *start);
    std::int64_t blockStart = 0;
    std::int64_t blockEnd = 0;
    if (!DirectMemoryFindTypeRun(phys, *offset, phys + (*end - address), &blockStart, &blockEnd, memoryType)) return false;
    const auto behind = phys - static_cast<std::uint64_t>(blockStart);
    const auto ahead = static_cast<std::uint64_t>(blockEnd) - phys;
    if (address - *start > behind) {
        *offset += address - *start - behind;
        *start = address - behind;
    }
    if (*end - address > ahead) *end = address + ahead;
    return true;
}

bool QueryNextDirectMapping(std::uintptr_t address, std::uintptr_t limit, std::uintptr_t* start, std::uintptr_t* end, std::uint64_t* offset) {
    if (address >= limit) return false;
    std::lock_guard lock(g_directLock);
    const auto next = g_directMappings.upper_bound(address);
    if (next != g_directMappings.begin()) {
        const auto prev = std::prev(next);
        if (address < prev->second.end) {
            *start = prev->first;
            *end = prev->second.end;
            *offset = prev->second.phys;
            return true;
        }
    }
    if (next != g_directMappings.end() && next->first < limit) {
        *start = next->first;
        *end = next->second.end;
        *offset = next->second.phys;
        return true;
    }
    return false;
}

extern "C" bool KernelDirectReadWriteView_nid_no_patch(std::uintptr_t address, std::uintptr_t* end, std::uint64_t* offset) {
    std::uintptr_t first = 0;
    if (!QueryNextDirectMapping(address, std::numeric_limits<std::uintptr_t>::max(), &first, end, offset) || first != address) return false;
    for (auto cursor = address; cursor < *end;) {
        std::uintptr_t start = 0, stop = 0;
        int prot = 0;
        if (!GuestMapRange(cursor, &start, &stop, &prot) || prot != 0x33) return false;
        cursor = stop;
    }
    return true;
}

bool QuerySharedMapping(std::uintptr_t start, std::uintptr_t end) {
    if (start >= end || g_sharedMappingCount.load(std::memory_order_acquire) == 0) return false;
    std::lock_guard lock(g_protectionLock);
    const auto& mappings = SharedMappings();
    const auto next = mappings.upper_bound(start);
    if (next != mappings.begin() && std::prev(next)->second > start) return true;
    return next != mappings.end() && next->first < end;
}

bool DirectMemoryUse(const std::uintptr_t* bounds, std::size_t count, std::uint64_t* direct, std::uint64_t* mapped) {
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> pieces;
    {
        std::unique_lock lock(g_directLock, std::try_to_lock);
        if (!lock.owns_lock()) return false;
        for (std::size_t index = 0; index < count; ++index) {
            const auto start = bounds[index * 2];
            const auto end = bounds[index * 2 + 1];
            auto it = g_directMappings.upper_bound(start);
            if (it != g_directMappings.begin()) --it;
            for (; it != g_directMappings.end() && it->first < end; ++it) {
                const auto first = std::max<std::uintptr_t>(start, it->first);
                const auto last = std::min<std::uintptr_t>(end, it->second.end);
                if (first < last) pieces.emplace_back(first, last);
            }
        }
    }
    std::uint64_t directBytes = 0;
    std::uint64_t mappedBytes = 0;
    std::unique_lock lock(g_protectionLock, std::try_to_lock);
    if (!lock.owns_lock()) return false;
    for (const auto& [start, end] : pieces) {
        directBytes += end - start;
        auto it = g_protections.upper_bound(start);
        if (it != g_protections.begin()) --it;
        for (; it != g_protections.end() && it->first < end; ++it) {
            const auto first = std::max<std::uintptr_t>(start, it->first);
            const auto last = std::min<std::uintptr_t>(end, it->second.end);
            if (it->second.prot != 0 && first < last) mappedBytes += last - first;
        }
    }
    *direct = directBytes;
    *mapped = mappedBytes;
    return true;
}

bool DirectMemoryTypeTotals(int* types, std::uint64_t* bytes, std::size_t capacity, std::size_t* count) {
    std::vector<std::pair<int, std::uint64_t>> totals;
    std::int64_t offset = 0;
    std::int64_t start = 0;
    std::int64_t end = 0;
    int type = 0;
    while (offset < static_cast<std::int64_t>(DIRECT_MEMORY_SIZE) && DirectMemoryFind(offset, true, &start, &end, &type)) {
        const auto found = std::find_if(totals.begin(), totals.end(), [type](const auto& total) { return total.first == type; });
        if (found != totals.end()) found->second += static_cast<std::uint64_t>(end - start);
        else totals.emplace_back(type, static_cast<std::uint64_t>(end - start));
        offset = end;
    }
    std::sort(totals.begin(), totals.end());
    *count = totals.size();
    if (totals.size() > capacity) return false;
    for (std::size_t index = 0; index < totals.size(); ++index) {
        types[index] = totals[index].first;
        bytes[index] = totals[index].second;
    }
    return true;
}

bool DirectMemoryAliased(std::uintptr_t address, std::size_t bytes) {
    const auto end = address + bytes;
    std::lock_guard lock(g_directLock);
    auto it = g_directMappings.upper_bound(address);
    if (it != g_directMappings.begin()) --it;
    for (; it != g_directMappings.end() && it->first < end; ++it) {
        if (it->second.end <= address) continue;
        const auto first = std::max<std::uintptr_t>(address, it->first);
        const auto last = std::min<std::uintptr_t>(end, it->second.end);
        const auto phys = it->second.phys + (first - it->first);
        if (MappingsSharingPhys(phys, phys + (last - first)).size() > 1) return true;
    }
    return false;
}

std::size_t DirectMemoryAliases(std::uintptr_t address, std::size_t bytes, DirectMemoryAlias* aliases, std::size_t capacity) {
    const auto end = address + bytes;
    std::size_t count = 0;
    std::lock_guard lock(g_directLock);
    auto it = g_directMappings.upper_bound(address);
    if (it != g_directMappings.begin()) --it;
    for (; it != g_directMappings.end() && it->first < end; ++it) {
        if (it->second.end <= address) continue;
        const auto low = std::max<std::uintptr_t>(address, it->first);
        const auto high = std::min<std::uintptr_t>(end, it->second.end);
        const auto phys = it->second.phys + (low - it->first);
        const auto physEnd = phys + (high - low);
        for (const auto base : MappingsSharingPhys(phys, physEnd)) {
            if (base == it->first) continue;
            const auto& other = g_directMappings.at(base);
            if (other.backing != it->second.backing) continue;
            const auto first = std::max<std::uint64_t>(phys, other.phys);
            const auto last = std::min<std::uint64_t>(physEnd, other.phys + (other.end - base));
            if (first >= last) continue;
            if (count < capacity) aliases[count] = {low + (first - phys), base + (first - other.phys), static_cast<std::size_t>(last - first)};
            ++count;
        }
    }
    return count;
}

void UnmapDirectMemoryRange(int64_t start, size_t len) {
    const auto first = static_cast<std::uint64_t>(start);
    const auto released = PhysicalViews(first, len);
    const auto mapperOnly = std::find_if(released.begin(), released.end(), [](const auto& view) { return GuestArena::GuestArenaMapperOnly_nid_no_patch(reinterpret_cast<const void*>(view.first), view.second); });
    if (mapperOnly != released.end()) GuestArena::GuestArenaRequireMapperAccess_nid_no_patch(reinterpret_cast<const void*>(mapperOnly->first), mapperOnly->second);
    GuestAllocations::Mutation mutation;
    const auto deadline = GuestAllocations::GuestAllocationsPinDeadline_nid_postfix();
    GuestAllocations::Spans views;
    GuestAllocations::Spans spans;
    do {
        views = PhysicalViews(first, len);
        spans.clear();
        for (const auto& [address, bytes] : views) {
            const auto target = TargetSpans(reinterpret_cast<const void*>(address), bytes);
            spans.insert(spans.end(), target.begin(), target.end());
        }
    } while (mutation.WaitedForPins(spans, deadline));
    for (const auto& [address, bytes] : views) {
        Trace("unmap released view %p+0x%zx", reinterpret_cast<void*>(address), bytes);
        UnmapRegistered(mutation, reinterpret_cast<void*>(address), bytes);
    }
    if (!PhysicalViews(first, len).empty()) throw std::runtime_error("released direct memory view survived its unmap");
}

void DirectMemoryPauseBeforeRetypeForTest(void (*pause)()) {
    g_retypePause.store(pause, std::memory_order_release);
}

bool DirectMemoryReleaseClaimed(std::uint64_t first, std::uint64_t last, std::uint64_t* claimEnd) {
    std::lock_guard lock(g_directLock);
    return ReleasingLocked(first, last, claimEnd);
}

bool DirectMemoryTryAddReleaseClaim(std::uint64_t first, std::uint64_t last) {
    std::lock_guard lock(g_directLock);
    if (MapHeldLocked(first, last)) return false;
    g_releaseClaims.emplace(first, last);
    return true;
}

bool DirectMemoryMapHeld(std::uint64_t first, std::uint64_t last) {
    std::lock_guard lock(g_directLock);
    return MapHeldLocked(first, last);
}

void DirectMemoryRemoveReleaseClaim(std::uint64_t first) {
    std::lock_guard lock(g_directLock);
    g_releaseClaims.erase(first);
}
