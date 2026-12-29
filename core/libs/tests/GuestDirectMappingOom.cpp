#include "prx/libkernel/include/Api.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <new>
#include <source_location>
#include <unistd.h>

static std::atomic<long> failAt{0};

static void* Allocate(std::size_t bytes) {
    if (failAt.load(std::memory_order_relaxed) > 0 && failAt.fetch_sub(1, std::memory_order_relaxed) == 1) throw std::bad_alloc();
    if (void* pointer = std::malloc(bytes != 0 ? bytes : 1)) return pointer;
    throw std::bad_alloc();
}

void* operator new(std::size_t bytes) { return Allocate(bytes); }
void* operator new[](std::size_t bytes) { return Allocate(bytes); }
void operator delete(void* pointer) noexcept { std::free(pointer); }
void operator delete[](void* pointer) noexcept { std::free(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { std::free(pointer); }
void operator delete[](void* pointer, std::size_t) noexcept { std::free(pointer); }

static void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "GuestDirectMappingOom failed at %s:%u\n", location.file_name(), static_cast<unsigned>(location.line()));
    std::abort();
}

static void FailEveryAllocation(bool mappedElsewhere) {
    constexpr std::size_t page = 0x4000;
    constexpr int readWrite = 3;
    int failures = 0;
    for (long failure = 1;; ++failure) {
        std::int64_t phys = 0;
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page, 0, 0, &phys) == 0);
        void* other = nullptr;
        if (mappedElsewhere) Require(sceKernelMapDirectMemory(&other, page, readWrite, 0, phys, 0) == 0);

        void* mapped = nullptr;
        bool threw = false;
        failAt.store(failure, std::memory_order_relaxed);
        try {
            Require(sceKernelMapDirectMemory(&mapped, page, readWrite, 0, phys, 0) == 0);
        } catch (const std::bad_alloc&) {
            threw = true;
        }
        const bool everyAllocationWorked = failAt.exchange(0, std::memory_order_relaxed) > 0;
        failures += threw ? 1 : 0;

        if (threw) Require(sceKernelMapDirectMemory(&mapped, page, readWrite, 0, phys, 0) == 0);
        VirtualQueryInfo info{};
        Require(sceKernelVirtualQuery(mapped, 0, &info, sizeof(info)) == 0);
        Require(info.is_direct == 1 && info.offset == static_cast<std::uint64_t>(phys));

        Require(sceKernelReleaseDirectMemory(phys, page) == 0);
        Require(sceKernelVirtualQuery(mapped, 0, &info, sizeof(info)) != 0);
        if (mappedElsewhere) Require(sceKernelVirtualQuery(other, 0, &info, sizeof(info)) != 0);
        if (everyAllocationWorked) break;
    }
    Require(failures > 0);
}

static bool Mapped(const unsigned char* address) {
    VirtualQueryInfo info{};
    return sceKernelVirtualQuery(address, 0, &info, sizeof(info)) == 0;
}

static int MapFixedDirect(void* address, std::size_t bytes, std::int64_t phys) {
    constexpr int readWrite = 3;
    constexpr int fixed = 0x10;
    void* target = address;
    return sceKernelMapDirectMemory(&target, bytes, readWrite, fixed, phys, 0);
}

static void FailEveryAllocationOfAFixedMapOverNothing() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t bytes = page * 2;
    constexpr int readWrite = 3;
    void* hole = nullptr;
    Require(sceKernelMapFlexibleMemory(&hole, bytes, readWrite, 0) == 0);
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(hole), bytes) == 0);
    auto* const base = static_cast<unsigned char*>(hole);
    int failures = 0;
    for (long failure = 1;; ++failure) {
        std::int64_t phys = 0;
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, bytes, 0, 0, &phys) == 0);
        bool threw = false;
        failAt.store(failure, std::memory_order_relaxed);
        try {
            Require(MapFixedDirect(base, bytes, phys) == 0);
        } catch (const std::bad_alloc&) {
            threw = true;
        }
        const bool everyAllocationWorked = failAt.exchange(0, std::memory_order_relaxed) > 0;
        failures += threw ? 1 : 0;

        if (threw) {
            try {
                Require(MapFixedDirect(base, bytes, phys) == 0);
            } catch (const std::exception& error) {
                std::fprintf(stderr, "the same fixed map after failed allocation %ld: %s\n", failure, error.what());
                Require(false);
            }
        }
        Require(Mapped(base) && Mapped(base + page));
        static_cast<volatile unsigned char*>(base)[0] = 1;
        static_cast<volatile unsigned char*>(base)[page] = 1;
        Require(sceKernelReleaseDirectMemory(phys, bytes) == 0);
        Require(!Mapped(base) && !Mapped(base + page));
        if (everyAllocationWorked) break;
    }
    Require(failures > 0);
}

static bool Readable(const unsigned char* address) {
    int ends[2];
    Require(pipe(ends) == 0);
    const bool readable = write(ends[1], address, 1) == 1;
    close(ends[0]);
    close(ends[1]);
    return readable;
}

static void FailEveryAllocationOfAFixedRemap() {
    constexpr std::size_t page = 0x4000;
    constexpr std::size_t pages = 4;
    constexpr int readWrite = 3;
    constexpr int fixed = 0x10;
    int failures = 0;
    for (long failure = 1;; ++failure) {
        std::int64_t before = 0;
        std::int64_t after = 0;
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * pages, 0, 0, &before) == 0);
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &after) == 0);
        void* mapped = nullptr;
        Require(sceKernelMapDirectMemory(&mapped, page * pages, readWrite, 0, before, 0) == 0);
        auto* const base = static_cast<unsigned char*>(mapped);
        void* target = base + page;
        bool threw = false;
        failAt.store(failure, std::memory_order_relaxed);
        try {
            Require(sceKernelMapDirectMemory(&target, page * 2, readWrite, fixed, after, 0) == 0);
        } catch (const std::bad_alloc&) {
            threw = true;
        }
        const bool everyAllocationWorked = failAt.exchange(0, std::memory_order_relaxed) > 0;
        failures += threw ? 1 : 0;

        VirtualQueryInfo info{};
        if (!threw) Require(sceKernelVirtualQuery(target, 0, &info, sizeof(info)) == 0 && info.is_direct == 1 && info.offset + (reinterpret_cast<std::uintptr_t>(target) - info.start) == static_cast<std::uint64_t>(after));
        Require(Readable(base) && Readable(base + page * 3));
        for (std::size_t index = 1; index < 3; ++index) Require(Mapped(base + page * index) == Readable(base + page * index));
        Require(sceKernelReleaseDirectMemory(after, page * 2) == 0);
        Require(sceKernelReleaseDirectMemory(before, page * pages) == 0);
        for (std::size_t index = 0; index < pages; ++index) Require(!Readable(base + page * index) && !Mapped(base + page * index));
        if (everyAllocationWorked) break;
    }
    Require(failures > 0);
}

int main() {
    FailEveryAllocation(false);
    FailEveryAllocationOfAFixedMapOverNothing();
    FailEveryAllocation(true);
    FailEveryAllocationOfAFixedRemap();
}
