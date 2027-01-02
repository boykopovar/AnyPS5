#include "prx/libSceNpCommon/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int HeapCreateError = static_cast<int>(0x8055800Au);
constexpr int NullObject = static_cast<int>(0x80558005u);

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "NpCommon heap guest pointer check failed at line %u\n", location.line());
        std::abort();
    }
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

struct GuardSpan {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    GuardSpan() {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(static_cast<std::byte*>(region) + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        Require(mprotect(static_cast<std::byte*>(region) + pageSize, pageSize, PROT_NONE) == 0);
        base = static_cast<std::byte*>(region);
#endif
    }

    ~GuardSpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    GuardSpan(const GuardSpan&) = delete;
    GuardSpan& operator=(const GuardSpan&) = delete;

    template <typename T>
    T* ExactEnd() const {
        return reinterpret_cast<T*>(base + pageSize - sizeof(T));
    }

    template <typename T>
    T* Straddle() const {
        return reinterpret_cast<T*>(base + pageSize - sizeof(T) + 1);
    }
};

template <typename Call>
bool ThrowsGuestFault(Call call) {
    try {
        call();
    } catch (const GuestFaultError&) {
        return true;
    }
    return false;
}

template <typename Call>
bool ThrowsRuntime(Call call) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void* APS5_VABI RecordAllocate(std::size_t size, void* context) {
    auto* count = static_cast<int*>(context);
    ++*count;
    return std::malloc(size);
}

void* APS5_VABI RecordReallocate(void* pointer, std::size_t size, void* context) {
    auto* count = static_cast<int*>(context);
    ++*count;
    return std::realloc(pointer, size);
}

void APS5_VABI RecordRelease(void* pointer, void* context) {
    auto* count = static_cast<int*>(context);
    ++*count;
    std::free(pointer);
}

}

int main() {
    GuardSpan span;
    auto* unmappedHeap = reinterpret_cast<NpHeap*>(std::uintptr_t{0x10});
    auto* unmappedAllocator = reinterpret_cast<NpAllocator*>(std::uintptr_t{0x10});
    auto* unmappedMemoryHeap = reinterpret_cast<NpMemoryHeap*>(std::uintptr_t{0x10});

    errno = 71;
    Require(ThrowsGuestFault([&] { _sceNpHeapMalloc(unmappedHeap, 8); }));
    Require(ThrowsGuestFault([&] { _sceNpHeapRealloc(unmappedHeap, nullptr, 8); }));
    Require(ThrowsGuestFault([&] { _sceNpHeapFree(unmappedHeap, reinterpret_cast<void*>(std::uintptr_t{0x20})); }));
    _sceNpHeapFree(unmappedHeap, nullptr);
    _sceNpHeapFree(nullptr, nullptr);
    Require(ThrowsGuestFault([&] { _sceNpHeapStrdup(unmappedHeap, "text"); }));
    Require(ThrowsGuestFault([&] { _sceNpHeapStrndup(unmappedHeap, "text", 4); }));
    Require(ThrowsGuestFault([&] { _sceNpHeapMalloc_nid_postfix(unmappedHeap, 8); }));
    NpAllocator unmappedMemoryAllocator{};
    sceNpMemoryHeapGetAllocator(unmappedMemoryHeap, &unmappedMemoryAllocator);
    Require(ThrowsGuestFault([&] { _sceNpAllocatorMalloc(&unmappedMemoryAllocator, 8); }));
    Require(ThrowsGuestFault([&] { _sceNpAllocatorRealloc(&unmappedMemoryAllocator, nullptr, 8); }));
    Require(ThrowsGuestFault([&] { _sceNpAllocatorFree(&unmappedMemoryAllocator, span.base); }));
    Require(errno == 71);

    Require(ThrowsGuestFault([&] { sceNpHeapInit(unmappedHeap, span.base, span.pageSize, "unmapped"); }));
    Require(ThrowsGuestFault([&] { sceNpHeapDestroy(unmappedHeap); }));
    Require(ThrowsGuestFault([&] { sceNpMemoryHeapInit(unmappedMemoryHeap, 0x1000, "unmapped"); }));
    Require(ThrowsGuestFault([&] { sceNpMemoryHeapDestroy(unmappedMemoryHeap); }));
    Require(sceNpMemoryHeapInit(nullptr, 0x1000, "null") == NullObject);

    auto* straddledHeap = span.Straddle<NpHeap>();
    Require(ThrowsGuestFault([&] { _sceNpHeapMalloc(straddledHeap, 8); }));
    Require(ThrowsGuestFault([&] { sceNpHeapInit(straddledHeap, span.base, span.pageSize, "straddle"); }));

    alignas(16) std::array<char, 65536> arena{};
    auto* exactHeap = span.ExactEnd<NpHeap>();
    *exactHeap = {};
    Require(sceNpHeapInit(exactHeap, arena.data(), arena.size(), "exact") == 0);
    void* block = _sceNpHeapMalloc(exactHeap, 32);
    Require(block != nullptr);
    void* grown = _sceNpHeapRealloc(exactHeap, block, 64);
    Require(grown != nullptr);
    char* copy = _sceNpHeapStrdup(exactHeap, "heap");
    Require(copy != nullptr && std::strcmp(copy, "heap") == 0);
    _sceNpHeapFree(exactHeap, grown);
    _sceNpHeapFree(exactHeap, copy);
    sceNpHeapDestroy(exactHeap);
    Require(exactHeap->mspace == nullptr);

    NpHeap heap{};
    Require(sceNpHeapInit(&heap, arena.data(), arena.size(), "mapped") == 0);
    NpAllocator heapAllocator{};
    sceNpHeapGetAllocator(&heap, &heapAllocator);
    void* throughAllocator = _sceNpAllocatorMalloc(&heapAllocator, 24);
    Require(throughAllocator != nullptr);
    _sceNpAllocatorFree(&heapAllocator, throughAllocator);
    sceNpHeapDestroy(&heap);

    int calls = 0;
    NpAllocator allocator{RecordAllocate, RecordReallocate, RecordRelease, &calls};
    void* allocated = _sceNpAllocatorMalloc(&allocator, 16);
    Require(allocated != nullptr && calls == 1);
    void* resized = _sceNpAllocatorRealloc(&allocator, allocated, 32);
    Require(resized != nullptr && calls == 2);
    char* duplicated = _sceNpAllocatorStrdup(&allocator, "alloc");
    Require(duplicated != nullptr && std::strcmp(duplicated, "alloc") == 0 && calls == 3);
    _sceNpAllocatorFree(&allocator, resized);
    _sceNpAllocatorFree(&allocator, duplicated);
    Require(calls == 5);

    errno = 71;
    Require(ThrowsRuntime([&] { _sceNpAllocatorMalloc(unmappedAllocator, 8); }));
    Require(ThrowsRuntime([&] { _sceNpAllocatorRealloc(unmappedAllocator, nullptr, 8); }));
    Require(ThrowsRuntime([&] { _sceNpAllocatorFree(unmappedAllocator, allocated); }));
    Require(ThrowsRuntime([&] { _sceNpAllocatorStrdup(unmappedAllocator, "text"); }));
    Require(ThrowsRuntime([&] { _sceNpAllocatorStrndup(unmappedAllocator, "text", 4); }));
    Require(errno == 71);

    NpMemoryHeap memoryHeap{};
    Require(sceNpMemoryHeapInit(&memoryHeap, 0x1000, "memory") == 0);
    NpAllocator memoryAllocator{};
    sceNpMemoryHeapGetAllocator(&memoryHeap, &memoryAllocator);
    void* memoryBlock = _sceNpAllocatorMalloc(&memoryAllocator, 16);
    Require(memoryBlock != nullptr);
    _sceNpAllocatorFree(&memoryAllocator, memoryBlock);
    sceNpMemoryHeapDestroy(&memoryHeap);

    const std::size_t page = PageSize();
#ifdef _WIN32
    auto* heapPage = static_cast<std::byte*>(VirtualAlloc(nullptr, page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(heapPage != nullptr);
#else
    auto* heapPage = static_cast<std::byte*>(mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(heapPage != MAP_FAILED);
#endif
    auto* readOnlyHeap = reinterpret_cast<NpHeap*>(heapPage);
    *readOnlyHeap = {};
    Require(sceNpHeapInit(readOnlyHeap, arena.data(), arena.size(), "readonly") == 0);
    void* const savedMspace = readOnlyHeap->mspace;
    Require(savedMspace != nullptr);
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(heapPage, page, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(heapPage, page, PROT_READ) == 0);
#endif
    Require(ThrowsGuestFault([&] { sceNpHeapDestroy(readOnlyHeap); }));
    Require(readOnlyHeap->mspace == savedMspace);
#ifdef _WIN32
    Require(VirtualProtect(heapPage, page, PAGE_READWRITE, &previous) != 0);
#else
    Require(mprotect(heapPage, page, PROT_READ | PROT_WRITE) == 0);
#endif
    void* kept = _sceNpHeapMalloc(readOnlyHeap, 16);
    Require(kept != nullptr);
    _sceNpHeapFree(readOnlyHeap, kept);
    sceNpHeapDestroy(readOnlyHeap);
    Require(readOnlyHeap->mspace == nullptr);

#ifdef _WIN32
    auto* memoryPage = static_cast<std::byte*>(VirtualAlloc(nullptr, page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(memoryPage != nullptr);
#else
    auto* memoryPage = static_cast<std::byte*>(mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(memoryPage != MAP_FAILED);
#endif
    auto* readOnlyMemoryHeap = reinterpret_cast<NpMemoryHeap*>(memoryPage);
    *readOnlyMemoryHeap = {};
    Require(sceNpMemoryHeapInit(readOnlyMemoryHeap, 0x1000, "readonly-memory") == 0);
    void* const savedMemoryMspace = readOnlyMemoryHeap->heap.mspace;
    void* const savedAddress = readOnlyMemoryHeap->memory.address;
    Require(savedMemoryMspace != nullptr && savedAddress != nullptr);
#ifdef _WIN32
    Require(VirtualProtect(memoryPage, page, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(memoryPage, page, PROT_READ) == 0);
#endif
    Require(ThrowsGuestFault([&] { sceNpMemoryHeapDestroy(readOnlyMemoryHeap); }));
    Require(readOnlyMemoryHeap->heap.mspace == savedMemoryMspace);
    Require(readOnlyMemoryHeap->memory.address == savedAddress);
#ifdef _WIN32
    Require(VirtualProtect(memoryPage, page, PAGE_READWRITE, &previous) != 0);
#else
    Require(mprotect(memoryPage, page, PROT_READ | PROT_WRITE) == 0);
#endif
    NpAllocator keptAllocator{};
    sceNpMemoryHeapGetAllocator(readOnlyMemoryHeap, &keptAllocator);
    void* keptMemory = _sceNpAllocatorMalloc(&keptAllocator, 16);
    Require(keptMemory != nullptr);
    _sceNpAllocatorFree(&keptAllocator, keptMemory);
    sceNpMemoryHeapDestroy(readOnlyMemoryHeap);
    Require(readOnlyMemoryHeap->heap.mspace == nullptr);
    Require(readOnlyMemoryHeap->memory.address == nullptr);
#ifdef _WIN32
    VirtualFree(heapPage, 0, MEM_RELEASE);
    VirtualFree(memoryPage, 0, MEM_RELEASE);
#else
    munmap(heapPage, page);
    munmap(memoryPage, page);
#endif

#ifdef _WIN32
    auto* partialPages = static_cast<std::byte*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(partialPages != nullptr);
    Require(VirtualProtect(partialPages + page, page, PAGE_READONLY, &previous) != 0);
#else
    auto* partialPages = static_cast<std::byte*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(partialPages != MAP_FAILED);
    Require(mprotect(partialPages + page, page, PROT_READ) == 0);
#endif
    auto* partialHeap = reinterpret_cast<NpHeap*>(partialPages + page - sizeof(NpHeap) / 2);
    Require(ThrowsGuestFault([&] { sceNpHeapInit(partialHeap, arena.data(), arena.size(), "partial"); }));
    auto* partialMemoryHeap = reinterpret_cast<NpMemoryHeap*>(partialPages + page - sizeof(NpMemoryHeap) / 2);
    Require(ThrowsGuestFault([&] { sceNpMemoryHeapInit(partialMemoryHeap, 0x1000, "partial-memory"); }));
#ifdef _WIN32
    VirtualFree(partialPages, 0, MEM_RELEASE);
#else
    munmap(partialPages, page * 2);
#endif

    NpHeap dirtyHeap;
    std::memset(&dirtyHeap, 0xA5, sizeof(dirtyHeap));
    Require(sceNpHeapInit(&dirtyHeap, nullptr, 4096, "bad") == HeapCreateError);
    Require(dirtyHeap.mspace == nullptr);
    Require(_sceNpHeapMalloc(&dirtyHeap, 8) == nullptr);

    return 0;
}
