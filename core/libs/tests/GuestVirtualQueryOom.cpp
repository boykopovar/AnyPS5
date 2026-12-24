#include "prx/libkernel/include/Api.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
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
    std::fprintf(stderr, "GuestVirtualQueryOom failed at %s:%u\n", location.file_name(), static_cast<unsigned>(location.line()));
    std::abort();
}

static constexpr std::size_t page = 0x4000;
static constexpr std::size_t pages = 4;
static constexpr int readWrite = 3;

static bool Query(const unsigned char* address, VirtualQueryInfo& info) {
    return sceKernelVirtualQuery(address, 0, &info, sizeof(info)) == 0;
}

static void RequireProtectionOfTheHost(unsigned char* address, int protection, std::source_location location) {
    int ends[2];
    Require(pipe(ends) == 0);
    if (write(ends[1], address, 1) == 1) Require((read(ends[0], address, 1) == 1) == ((protection & 2) != 0), location);
    Require(close(ends[0]) == 0 && close(ends[1]) == 0);
}

static void RequireRangesHoldWhatTheySay(unsigned char* base, std::source_location location = std::source_location::current()) {
    for (std::size_t index = 0; index < pages; ++index) {
        VirtualQueryInfo info{};
        if (!Query(base + index * page, info)) continue;
        RequireProtectionOfTheHost(base + index * page, info.protection, location);
        for (std::size_t other = 0; other < pages; ++other) {
            const auto address = reinterpret_cast<std::uintptr_t>(base) + other * page;
            if (address < info.start || address >= info.end) continue;
            VirtualQueryInfo inside{};
            Require(Query(base + other * page, inside), location);
            Require(!info.is_direct || (inside.is_direct && inside.offset + (address - inside.start) == info.offset + (address - info.start)), location);
        }
    }
}

template <typename Map, typename Change>
static void FailEveryAllocation(Map map, Change change, std::source_location location = std::source_location::current()) {
    int failures = 0;
    for (long failure = 1;; ++failure) {
        auto* const base = map();
        failAt.store(failure, std::memory_order_relaxed);
        try {
            change(base);
        } catch (const std::bad_alloc&) {
        }
        const bool failed = failAt.exchange(0, std::memory_order_relaxed) == 0;
        RequireRangesHoldWhatTheySay(base, location);
        if (!failed) break;
        ++failures;
    }
    Require(failures > 0, location);
}

int main() {
    void* next = nullptr;
    const auto keepClearOf = [&](void* mapped) {
        next = static_cast<unsigned char*>(mapped) + page * pages;
        return static_cast<unsigned char*>(mapped);
    };
    const auto mapFlexible = [&] {
        void* mapped = next;
        Require(sceKernelMapFlexibleMemory(&mapped, page * pages, readWrite, 0) == 0);
        return keepClearOf(mapped);
    };
    FailEveryAllocation(mapFlexible, [](unsigned char* base) { sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page); });
    FailEveryAllocation(mapFlexible, [](unsigned char* base) { sceKernelMunmap(reinterpret_cast<std::uint64_t>(base + page), page); });

    Require(sceKernelMprotect(mapFlexible(), page, 1) == 0);
    FailEveryAllocation(mapFlexible, [](unsigned char* base) { sceKernelMprotect(base, page, 1); });
    FailEveryAllocation([&] {
        auto* const base = mapFlexible();
        Require(sceKernelMprotect(base + page, page, 1) == 0);
        Require(sceKernelMprotect(base + page, page, readWrite) == 0);
        return base;
    }, [](unsigned char* base) { sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * 3); });

    std::int64_t replacement = 0;
    const auto mapDirect = [&] {
        std::int64_t phys = 0;
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * pages, 0, 0, &phys) == 0);
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &replacement) == 0);
        void* mapped = next;
        Require(sceKernelMapDirectMemory(&mapped, page * pages, readWrite, 0, phys, 0) == 0);
        return keepClearOf(mapped);
    };
    FailEveryAllocation(mapDirect, [&](unsigned char* base) {
        constexpr int fixed = 0x10;
        void* target = base + page;
        sceKernelMapDirectMemory(&target, page * 2, readWrite, fixed, replacement, 0);
    });
}
