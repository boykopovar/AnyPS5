#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libSceJemspace/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <barrier>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#if defined(ANYPS5_JEMSPACE_FAULT_TEST)
#define JEMALLOC_NO_DEMANGLE
#include <jemalloc/jemalloc.h>
#else
#include "prx/libc/include/General.hpp"
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#ifdef __linux__
#include <dlfcn.h>
#include <sys/uio.h>
#endif
#endif


namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(EXIT_FAILURE);
    }
}

#if defined(ANYPS5_JEMSPACE_FAULT_TEST)

constexpr std::size_t Page = 0x4000;
std::array<std::byte, 6 * Page> mapping{};

std::byte* MappingBase() {
    const auto address = reinterpret_cast<std::uintptr_t>(mapping.data());
    const auto padding = -address & (2 * Page - 1);
    return mapping.data() + padding;
}
extent_hooks_t* hooks;
bool failDestroy;
bool failUnmap;
bool relocateFlexible;
bool relocateAnonymous;
bool noReservation;
unsigned frees;
unsigned mapCalls;
unsigned reservationCalls;
unsigned unmapCalls;
void* lastUnmap;

void* CreateSpace(std::size_t limit = 0) {
    void* space = sceJemspaceCreate("fault", limit, 0);
    Require(space && hooks, "Create a space with test hooks");
    return space;
}

std::array<std::uint64_t, 5> GetStats(void* space) {
    std::array<std::uint64_t, 5> stats{};
    sceJemspaceGetStats(space, stats.data());
    return stats;
}

void CheckDestroyFailure() {
    void* space = CreateSpace();
    failDestroy = true;
    Require(sceJemspaceDestroy(space) == 0, "Preserve the observed destroy return");
    Require(frees == 0, "An arena still owned by jemalloc must retain the hook allocation");
    failDestroy = false;
    Require(sceJemspaceDestroy(space) == 0 && frees == 1, "Successful retry releases the hook allocation");
}

void CheckExtentUnmapFailure() {
    void* space = CreateSpace();
    bool zero = false;
    bool committed = true;
    void* extent = hooks->alloc(hooks, nullptr, Page, Page, &zero, &committed, 1);
    Require(extent && zero, "The fake mapper supplies a committed extent");
    const auto stats = GetStats(space);
    failUnmap = true;
    Require(hooks->dalloc(hooks, extent, Page, true, 1), "Failed extent release must let jemalloc retain ownership");
    Require(GetStats(space) == stats, "Failed release must preserve extent accounting");
    failUnmap = false;
    Require(!hooks->dalloc(hooks, extent, Page, true, 1), "Successful extent release must relinquish ownership");
    const auto after = GetStats(space);
    Require(after[1] == 0 && after[2] == 0 && after[3] == stats[3] && after[4] == stats[4],
            "Only successful release may lower current extent accounting");
    Require(sceJemspaceDestroy(space) == 0, "Destroy the space");
}

void CheckExtentCommitBudget() {
    void* space = CreateSpace(Page);
    bool zero = false;
    bool committed = false;
    void* extent = hooks->alloc(hooks, nullptr, 2 * Page, Page, &zero, &committed, 1);
    Require(extent != nullptr, "Reservations need no commit budget");
    Require(!hooks->commit(hooks, extent, 2 * Page, 0, Page, 1), "Commit within the budget");
    const auto stats = GetStats(space);
    const auto maps = mapCalls;
    Require(hooks->commit(hooks, extent, 2 * Page, Page, Page, 1), "Commit beyond the budget must fail");
    Require(mapCalls == maps && GetStats(space) == stats, "Rejected commit must leave mapping and accounting alone");
    Require(!hooks->decommit(hooks, extent, 2 * Page, 0, Page, 1), "Decommit releases the budget");
    Require(!hooks->commit(hooks, extent, 2 * Page, Page, Page, 1), "Commit can reuse released budget");
    Require(sceJemspaceDestroy(space) == 0, "Destroy the space");
}

void CheckExtentCleanupFailure() {
    void* space = CreateSpace();
    relocateFlexible = true;
    failUnmap = true;
    bool zero = false;
    bool committed = true;
    void* extent = hooks->alloc(hooks, nullptr, Page, 2 * Page, &zero, &committed, 1);
    Require(mapCalls == 1 && unmapCalls == 1 && reservationCalls == 0,
            "A refused release must stop before reserving or mapping again");
    Require(extent == nullptr && GetStats(space)[2] == 0, "A failed extent allocation must not count mapped bytes");
    Require(sceJemspaceDestroy(space) == 0, "Destroy the space");
}

void CheckAlignedExtentMapping() {
    void* space = CreateSpace();
    relocateFlexible = true;
    bool zero = false;
    bool committed = true;
    Require(hooks->alloc(hooks, nullptr, Page, 2 * Page, &zero, &committed, 1) == nullptr,
            "An aligned extent must reject a mapping that misses its reservation");
    Require(unmapCalls == 3 && lastUnmap == MappingBase(), "Release both unsuitable mappings and the reservation");
    Require(GetStats(space)[2] == 0, "An unsuitable extent must not be counted");
    Require(sceJemspaceDestroy(space) == 0, "Destroy the space");
}

void CheckExtentPurge() {
    void* space = CreateSpace();
    bool zero = false;
    bool committed = true;
    void* extent = hooks->alloc(hooks, nullptr, Page, Page, &zero, &committed, 1);
    Require(extent != nullptr, "The fake mapper supplies a committed extent");
    const auto stats = GetStats(space);
    const auto unmaps = unmapCalls;
    if (hooks->purge_lazy) {
        hooks->purge_lazy(hooks, extent, Page, 0, Page, 1);
    }
    if (hooks->purge_forced) {
        hooks->purge_forced(hooks, extent, Page, 0, Page, 1);
    }
    Require(unmapCalls == unmaps && GetStats(space) == stats, "Purge must preserve extent ownership and accounting");
    Require(!hooks->dalloc(hooks, extent, Page, true, 1), "Release the extent after purge");
    Require(sceJemspaceDestroy(space) == 0, "Destroy the space");
}

}

extern "C" {

void* JemspaceMapPages_nid_no_patch(void* address, std::size_t bytes, std::size_t alignment, bool committed);

void* APS5_VABI malloc_nid_postfix(std::size_t size) { return std::malloc(size); }
void APS5_VABI free_nid_postfix(void* pointer) {
    ++frees;
    std::free(pointer);
}

int APS5_VABI sceKernelMunmap(std::uint64_t address, std::size_t) {
    ++unmapCalls;
    lastUnmap = reinterpret_cast<void*>(address);
    return failUnmap ? -1 : 0;
}

int APS5_VABI sceKernelReserveVirtualRange(void** address, std::size_t, int, std::size_t) {
    ++reservationCalls;
    if (noReservation) {
        *address = nullptr;
    } else if (!*address) {
        *address = MappingBase();
    }
    return 0;
}

std::int32_t APS5_VABI sceKernelMapNamedFlexibleMemory(void** address, std::size_t, int, int, const char*) {
    ++mapCalls;
    if (relocateFlexible) {
        *address = MappingBase() + (*address ? 3 : 1) * Page;
    } else if (!*address) {
        *address = MappingBase();
    }
    return 0;
}

void* APS5_VABI mmap_nid_postfix(void* address, std::size_t, int, int, int, std::int64_t) {
    ++mapCalls;
    return relocateAnonymous ? MappingBase() + Page : address ? address : MappingBase();
}

int APS5_VABI madvise_nid_postfix(void*, std::size_t, int) { return 0; }
int APS5_VABI sceKernelSetVirtualRangeName(const void*, std::uint64_t, const char*) { return 0; }

int anyps5_jemspace_mallctl(const char* name, void* result, std::size_t*, void* input, std::size_t) {
    if (std::strcmp(name, "arenas.create") == 0) {
        hooks = *static_cast<extent_hooks_t**>(input);
        *static_cast<unsigned*>(result) = 1;
        return 0;
    }
    if (failDestroy) {
        return EFAULT;
    }
    hooks = nullptr;
    return 0;
}

void* anyps5_jemspace_mallocx(std::size_t, int) { std::abort(); }
void* anyps5_jemspace_rallocx(void*, std::size_t, int) { std::abort(); }
void anyps5_jemspace_free(void*) JEMALLOC_CXX_THROW { std::abort(); }
std::size_t anyps5_jemspace_sallocx(const void*, int) { std::abort(); }
void anyps5_jemspace_malloc_stats_print(void (*)(void*, const char*), void*, const char*) { std::abort(); }

}

namespace {

void CheckFixedPageMapping() {
    relocateAnonymous = true;
    void* requested = MappingBase();
    Require(JemspaceMapPages_nid_no_patch(requested, Page, Page, true) == nullptr,
            "A relocated fixed mmap must fail");
    Require(unmapCalls == 1 && lastUnmap == MappingBase() + Page, "Release the unexpected mapping");
}

void CheckMissingPageReservation() {
    noReservation = true;
    Require(JemspaceMapPages_nid_no_patch(nullptr, Page, 2 * Page, false) == nullptr,
            "A missing aligned reservation must fail");
    Require(mapCalls == 0 && unmapCalls == 0, "A missing reservation cannot be passed to mmap");
}

void CheckAlignedPageMapping() {
    relocateAnonymous = true;
    Require(JemspaceMapPages_nid_no_patch(nullptr, Page, 2 * Page, false) == nullptr,
            "An aligned reservation must be replaced at its exact address");
    Require(unmapCalls == 2 && lastUnmap == MappingBase(), "Release both unexpected mapping and unused reservation");
}

}

int main(int argc, char** argv) {
    Require(argc == 2, "Select a Jemspace fault check");
    const std::string test = argv[1];
    if (test == "destroy") CheckDestroyFailure();
    else if (test == "unmap") CheckExtentUnmapFailure();
    else if (test == "commit") CheckExtentCommitBudget();
    else if (test == "purge") CheckExtentPurge();
    else if (test == "fixed_page") CheckFixedPageMapping();
    else if (test == "no_reservation") CheckMissingPageReservation();
    else if (test == "aligned_page") CheckAlignedPageMapping();
    else if (test == "aligned_extent") CheckAlignedExtentMapping();
    else if (test == "cleanup") CheckExtentCleanupFailure();
    else Require(false, "Unknown Jemspace fault check");
}

#else

void* APS5_VABI HostAllocate(std::size_t size) { return std::malloc(size); }
void APS5_VABI HostFree(void* pointer) { std::free(pointer); }
void* APS5_VABI HostReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI HostCalloc(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI HostAlign(std::size_t, std::size_t size) { return std::malloc(size); }
void* APS5_VABI HostRealign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI HostPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = std::malloc(size);
    return *pointer ? 0 : 12;
}

void InitializeGuestHeap() {
    alignas(16) static std::array<std::byte, 0x40> process{};
    alignas(16) static std::array<std::byte, 0x38> libc{};
    alignas(16) static std::array<std::byte, 0x78> replacement{};
    const auto write = [](auto& data, std::size_t offset, auto value) {
        std::memcpy(data.data() + offset, &value, sizeof(value));
    };
    write(process, 0, std::uint64_t{0x40});
    write(process, 8, std::uint32_t{0x4942524f});
    write(process, 0x38, libc.data());
    write(libc, 0, std::uint64_t{0x38});
    write(libc, 0x30, replacement.data());
    write(replacement, 0, std::uint64_t{0x78});
    write(replacement, 8, std::uint64_t{2});
    write(replacement, 0x20, reinterpret_cast<void*>(&HostAllocate));
    write(replacement, 0x28, reinterpret_cast<void*>(&HostFree));
    write(replacement, 0x30, reinterpret_cast<void*>(&HostCalloc));
    write(replacement, 0x38, reinterpret_cast<void*>(&HostReallocate));
    write(replacement, 0x40, reinterpret_cast<void*>(&HostAlign));
    write(replacement, 0x48, reinterpret_cast<void*>(&HostRealign));
    write(replacement, 0x50, reinterpret_cast<void*>(&HostPosixAlign));
    ApplicationHeapInitialize_nid_no_patch(process.data());
}

void CheckBytes(const void* allocation, std::size_t bytes, unsigned char value) {
    Require(allocation != nullptr, "Allocation must succeed");
    const auto* data = static_cast<const unsigned char*>(allocation);
    for (std::size_t i = 0; i < bytes; ++i) {
        Require(data[i] == value, "Allocation contents must be preserved");
    }
}

void CheckAllocationOperations(void* space) {
    for (const std::size_t size : {0U, 1U, 8U, 17U, 4097U, 65536U}) {
        void* pointer = sceJemspaceMalloc(space, size);
        Require(pointer != nullptr, "Zero and nonzero malloc requests must succeed");
        Require(sceJemspaceMallocUsableSize(pointer) >= size, "Usable size must cover the requested size");
        std::memset(pointer, 0x63, size);
        pointer = sceJemspaceRealloc(space, pointer, size + 100);
        CheckBytes(pointer, size, 0x63);
        pointer = sceJemspaceRealloc(space, pointer, 0);
        Require(pointer != nullptr && sceJemspaceMallocUsableSize(pointer) == 8,
                "Zero-size realloc must retain an allocation in the minimum size class");
        Require(sceJemspaceFree(nullptr, pointer) == 0, "Free must discover the allocation's owning arena");

        pointer = sceJemspaceCalloc(space, 3, size);
        CheckBytes(pointer, size * 3, 0);
        sceJemspaceFree(space, pointer);
        pointer = sceJemspaceRealloc(space, nullptr, size);
        Require(pointer != nullptr, "Null-pointer realloc must allocate");
        sceJemspaceFree(space, pointer);

        for (const std::size_t alignment : {0U, 1U, 2U, 3U, 16U, 4096U, 65536U}) {
            pointer = sceJemspaceMemalign(space, alignment, size);
            Require(pointer != nullptr, "Observed memalign inputs must allocate");
            std::memset(pointer, 0x37, size);
            pointer = sceJemspaceReallocalign(space, pointer, alignment, size + 100);
            CheckBytes(pointer, size, 0x37);
            sceJemspaceFree(space, pointer);
        }
    }
    void* pointer = sceJemspaceCalloc(space, std::numeric_limits<std::size_t>::max() / 2 + 1, 2);
    Require(pointer != nullptr && sceJemspaceMallocUsableSize(pointer) == 8,
            "The observed calloc wrapper must wrap the size product before allocation");
    sceJemspaceFree(space, pointer);
    for (const std::size_t alignment : {0U, 3U, 6U}) {
        pointer = reinterpret_cast<void*>(std::uintptr_t{0x1234});
        Require(sceJemspacePosixMemalign(space, &pointer, alignment, 64) == 22,
                "POSIX alignment must reject zero and non-power-of-two arguments");
        Require(pointer == reinterpret_cast<void*>(std::uintptr_t{0x1234}),
                "An invalid POSIX alignment must preserve the output pointer");
    }
    for (const std::size_t alignment : {1U, 2U, 4U, 16U, 4096U}) {
        pointer = nullptr;
        Require(sceJemspacePosixMemalign(space, &pointer, alignment, 64) == 0 && pointer != nullptr,
                "The observed POSIX wrapper accepts every single-bit alignment");
        sceJemspaceFree(space, pointer);
    }
}

void CheckLimitIsolation() {
    void* limited = sceJemspaceCreate("limited", 4 * 1024 * 1024, 0);
    void* independent = sceJemspaceCreate("independent", 0, 0);
    Require(limited && independent, "Independent arenas must be creatable");
    void* pointer = sceJemspaceMalloc(limited, 65536);
    Require(pointer != nullptr, "A request within the arena budget must succeed");
    std::memset(pointer, 0x75, 65536);
    Require(sceJemspaceRealloc(limited, pointer, 8 * 1024 * 1024) == nullptr,
            "A realloc beyond the arena budget must fail");
    CheckBytes(pointer, 65536, 0x75);
    void* output = reinterpret_cast<void*>(std::uintptr_t{0x1234});
    Require(sceJemspacePosixMemalign(limited, &output, 16, 8 * 1024 * 1024) == 12,
            "A POSIX allocation beyond the budget must return out of memory");
    Require(output == reinterpret_cast<void*>(std::uintptr_t{0x1234}),
            "Out of memory must preserve the output pointer");
    void* sibling = sceJemspaceMalloc(independent, 8 * 1024 * 1024);
    Require(sibling != nullptr, "One arena's limit must not constrain another arena");
    std::array<std::uint64_t, 5> stats{};
    sceJemspaceGetStats(limited, stats.data());
    Require(stats[0] == 4 * 1024 * 1024 && stats[1] <= stats[0] && stats[2] >= stats[1] && stats[3] >= stats[1] &&
                stats[4] >= stats[2],
            "Statistics must retain the limit and consistent current and peak byte counts");
    sceJemspaceFree(independent, pointer);
    sceJemspaceFree(limited, sibling);
    Require(sceJemspaceDestroy(limited) == 0, "Destroy must release a limited arena");
    Require(sceJemspaceDestroy(independent) == 0, "Destroy must release an independent arena");
}

void APS5_VABI CaptureStats(void* opaque, const char* text) {
    static_cast<std::string*>(opaque)->append(text);
}

void CheckReporting() {
    sceJemspacePrintStats(nullptr, reinterpret_cast<void*>(std::uintptr_t{1}),
                         reinterpret_cast<const char*>(std::uintptr_t{1}));
    std::string output;
    sceJemspacePrintStats(CaptureStats, &output, "Jgmdablx");
    Require(output.find("\"jemalloc\"") != std::string::npos && output.front() == '{' && output.back() == '\n',
            "PrintStats must forward JSON options and callback state");
    output.clear();
    sceJemspacePrintStats(CaptureStats, &output, nullptr);
    Require(output.find("Begin jemalloc statistics") != std::string::npos &&
                output.find("End jemalloc statistics") != std::string::npos,
            "Null options must produce a complete text statistics report");
    void* space = sceJemspaceCreate("purge", 0, 0);
    Require(space != nullptr, "Create an arena for purge");
    void* live = sceJemspaceMalloc(space, 65536);
    Require(live != nullptr, "Allocate before purge");
    std::memset(live, 0x46, 65536);
    Require(sceJemspacePurge(space) == 0 && sceJemspacePurge(nullptr) == 0,
            "Purge must accept an explicit arena and all arenas");
    CheckBytes(live, 65536, 0x46);
    sceJemspaceFree(space, live);
    Require(sceJemspacePurge(space) == 0, "Purge must accept an arena after free");
    Require(sceJemspaceDestroy(space) == 0, "Destroy after purge");
}

void CheckCoalescedUnmap() {
    constexpr std::size_t page = 0x4000;
    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, page * 3, 0, page) == 0 && reserved,
            "Reserve adjacent extent and guard addresses");
    auto* base = static_cast<unsigned char*>(reserved);
    for (unsigned index = 0; index < 3; ++index) {
        void* mapping = base + index * page;
        Require(sceKernelMapNamedFlexibleMemory(&mapping, page, 3, 0x10, "jemspace coalesce") == 0 &&
                    mapping == base + index * page,
                "Create independent adjacent mappings for a coalesced extent and guard");
        std::memset(mapping, 0x31 + index, page);
    }
    CheckBytes(base, page, 0x31);
    CheckBytes(base + page, page, 0x32);
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(base, 0, &info, sizeof(info)) == 0 &&
                sceKernelVirtualQuery(base + page, 0, &info, sizeof(info)) == 0,
            "Both original mappings must be queryable before combined unmap");
    Require(sceKernelMunmap(reinterpret_cast<std::uintptr_t>(base), page * 2) == 0,
            "A coalesced extent must unmap across both adjacent guest mappings");
    Require(sceKernelVirtualQuery(base, 0, &info, sizeof(info)) != 0 &&
                sceKernelVirtualQuery(base + page, 0, &info, sizeof(info)) != 0,
            "Combined unmap must release both original mappings");
    CheckBytes(base + page * 2, page, 0x33);
    Require(sceKernelVirtualQuery(base + page * 2, 0, &info, sizeof(info)) == 0,
            "Combined unmap must preserve the neighbouring mapping's registration");
    void* replacement = base;
    Require(sceKernelMapNamedFlexibleMemory(&replacement, page * 2, 3, 0x10, "jemspace reused") == 0 &&
                replacement == base,
            "The released combined range must accept a fresh extent");
    CheckBytes(base, page * 2, 0);
    CheckBytes(base + page * 2, page, 0x33);
    Require(sceKernelMunmap(reinterpret_cast<std::uintptr_t>(base), page * 3) == 0,
            "Release the replacement extent and unaffected guard mapping");
}

void CheckThreads() {
    void* space = sceJemspaceCreate("shared", 0, 0);
    Require(space != nullptr, "A shared arena must be creatable");
    std::barrier gate(4);
    std::array<std::thread, 4> threads;
    for (auto& thread : threads) {
        thread = std::thread([&] {
            gate.arrive_and_wait();
            for (unsigned i = 0; i < 100; ++i) {
                void* pointer = sceJemspaceCalloc(space, 17, 13);
                CheckBytes(pointer, 221, 0);
                std::memset(pointer, 0x39, 221);
                pointer = sceJemspaceRealloc(space, pointer, 4097);
                CheckBytes(pointer, 221, 0x39);
                sceJemspaceFree(nullptr, pointer);
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
    Require(sceJemspaceDestroy(space) == 0, "Destroy must succeed after shared workers finish");
}

class UnwritableResultPage {
    unsigned char* allocation;
    std::size_t size;
public:
    UnwritableResultPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        allocation = static_cast<unsigned char*>(VirtualAlloc(nullptr, size * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(allocation != nullptr, "Allocate the result pages");
        DWORD previous;
        Require(VirtualProtect(allocation + size, size, PAGE_NOACCESS, &previous) != 0, "Protect the result page");
#else
        const long page = sysconf(_SC_PAGESIZE);
        Require(page > 0, "Read the host page size");
        size = static_cast<std::size_t>(page);
        allocation = static_cast<unsigned char*>(mmap(nullptr, size * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(allocation != MAP_FAILED, "Allocate the result pages");
        Require(mprotect(allocation + size, size, PROT_NONE) == 0, "Protect the result page");
#endif
    }
    ~UnwritableResultPage() {
#ifdef _WIN32
        Require(VirtualFree(allocation, 0, MEM_RELEASE) != 0, "Release the result pages");
#else
        Require(munmap(allocation, size * 2) == 0, "Release the result pages");
#endif
    }
    unsigned char* End() const { return allocation + size; }
};

void CheckPosixMemalignUnwritableResult() {
    UnwritableResultPage pages;
    auto* const allocation = reinterpret_cast<void**>(pages.End());
    std::uintptr_t probe = 0;
    Require(!GuestCopyOut_nid_no_patch(allocation, &probe, sizeof(probe)), "Qualify the unwritable result page");
    errno = 71;
    bool faulted = false;
    try {
        sceJemspacePosixMemalign(nullptr, allocation, 16, 64);
    } catch (const std::runtime_error&) {
        faulted = true;
    }
    Require(faulted, "An unwritable POSIX result must fault");
    Require(errno == 71, "An unwritable POSIX result must preserve errno");
    faulted = false;
    try {
        sceJemspacePosixMemalign(nullptr, nullptr, 16, 64);
    } catch (const std::runtime_error&) {
        faulted = true;
    }
    Require(faulted, "A null POSIX result must fault");
    Require(sceJemspacePosixMemalign(nullptr, allocation, 3, 64) == 22,
            "An invalid POSIX alignment must return before the result probe");
    void* pointer = reinterpret_cast<void*>(std::uintptr_t{0x1234});
    errno = 71;
    Require(sceJemspacePosixMemalign(nullptr, &pointer, 4096, 64) == 0 && pointer != nullptr &&
                reinterpret_cast<std::uintptr_t>(pointer) % 4096 == 0,
            "A writable POSIX result must receive an aligned allocation");
    Require(errno == 71, "A writable POSIX result must preserve errno");
    sceJemspaceFree(nullptr, pointer);
}

#ifdef __linux__
bool blockingProcessVmWritev = false;

extern "C" ssize_t process_vm_writev(pid_t pid, const struct iovec* local, unsigned long localCount,
                                     const struct iovec* remote, unsigned long remoteCount, unsigned long flags) {
    if (blockingProcessVmWritev) {
        errno = EPERM;
        return -1;
    }
    using Writev = ssize_t (*)(pid_t, const struct iovec*, unsigned long, const struct iovec*, unsigned long, unsigned long);
    static Writev host = reinterpret_cast<Writev>(dlsym(RTLD_NEXT, "process_vm_writev"));
    Require(host != nullptr, "Resolve the host process_vm_writev");
    return host(pid, local, localCount, remote, remoteCount, flags);
}

void CheckPosixMemalignThrowReleases() {
    if (std::getenv("APS5_GUEST_COPY_SYSCALL") == nullptr) {
        return;
    }
    void* probe = sceJemspaceMalloc(nullptr, 64);
    Require(probe != nullptr, "Allocate the throwing result copy probe block");
    sceJemspaceFree(nullptr, probe);
    blockingProcessVmWritev = true;
    bool thrown = false;
    try {
        void* result = nullptr;
        sceJemspacePosixMemalign(nullptr, &result, 1, 64);
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    blockingProcessVmWritev = false;
    Require(thrown, "A blocked result copy must throw instead of returning");
    void* reused = sceJemspaceMalloc(nullptr, 64);
    Require(reused == probe, "A thrown result copy must release its allocation");
    sceJemspaceFree(nullptr, reused);
}
#endif

}

void CheckUnreadableCreateName() {
    bool thrown = false;
    try {
        sceJemspaceCreate(reinterpret_cast<const char*>(0x10), 0, 0);
    } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        thrown = message.starts_with("sceJemspaceCreate") && message.find("faults on") != std::string::npos;
    }
    Require(thrown, "Create must fault on an unreadable name");
}

void RequireHandleFault(const char* name, auto call) {
    bool thrown = false;
    try {
        call();
    } catch (const std::runtime_error& error) {
        thrown = std::string(error.what()).starts_with(name);
    }
    Require(thrown, name);
}

void CheckUnreadableHandle() {
    void* const unreadable = reinterpret_cast<void*>(std::uintptr_t{0x10});
    RequireHandleFault("sceJemspaceDestroy", [&] { sceJemspaceDestroy(unreadable); });
    RequireHandleFault("sceJemspaceMalloc", [&] { sceJemspaceMalloc(unreadable, 64); });
    RequireHandleFault("sceJemspaceCalloc", [&] { sceJemspaceCalloc(unreadable, 1, 64); });
    RequireHandleFault("sceJemspaceMemalign", [&] { sceJemspaceMemalign(unreadable, 16, 64); });
    RequireHandleFault("sceJemspaceRealloc", [&] { sceJemspaceRealloc(unreadable, nullptr, 64); });
    RequireHandleFault("sceJemspaceReallocalign", [&] { sceJemspaceReallocalign(unreadable, nullptr, 16, 64); });
    void* result = nullptr;
    RequireHandleFault("sceJemspacePosixMemalign", [&] { sceJemspacePosixMemalign(unreadable, &result, 16, 64); });
    Require(result == nullptr, "An unreadable POSIX arena must leave the result unchanged");
    RequireHandleFault("sceJemspacePurge", [&] { sceJemspacePurge(unreadable); });
    std::array<std::byte, 40> stats{};
    RequireHandleFault("sceJemspaceGetStats", [&] { sceJemspaceGetStats(unreadable, stats.data()); });
}

int main() {
    InitializeGuestHeap();
    CheckUnreadableCreateName();
    CheckUnreadableHandle();
    Require(sceJemspaceCreate("invalid", 0, 1) == nullptr, "Create must reject nonzero flags");
    Require(sceJemspaceCreate("tiny", 1, 0) == nullptr, "A limit below arena metadata must reject creation");
    Require(sceJemspaceDestroy(nullptr) == 22, "Destroy must reject a null arena");
    Require(sceJemspaceMallocUsableSize(nullptr) == 0, "A null allocation has zero usable bytes");
    Require(sceJemspaceFree(nullptr, nullptr) == 0, "Free must accept a null pointer");
    CheckAllocationOperations(nullptr);
    void* space = sceJemspaceCreate("allocator", 0, 0);
    Require(space != nullptr, "Create must return a live arena");
    CheckAllocationOperations(space);
    void* outstanding = sceJemspaceMalloc(space, 4096);
    Require(outstanding != nullptr, "Allocate before arena destruction");
    Require(sceJemspaceDestroy(space) == 0, "Destroy must reclaim outstanding allocations");
    space = sceJemspaceCreate("replacement", 0, 0);
    Require(space != nullptr, "Creation must work after an arena has been destroyed");
    CheckAllocationOperations(space);
    Require(sceJemspaceDestroy(space) == 0, "Destroy the replacement arena");
    CheckLimitIsolation();
    CheckThreads();
    CheckCoalescedUnmap();
    CheckReporting();
    CheckPosixMemalignUnwritableResult();
#ifdef __linux__
    CheckPosixMemalignThrowReleases();
#endif
}

#endif
