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
static constexpr int readBit = 1;
static constexpr int writeBit = 2;
static constexpr int readWrite = readBit | writeBit;
static constexpr int gpuReadWrite = 0x30;
static constexpr int mappedProtection = readWrite | gpuReadWrite;

static bool Query(const unsigned char* address, VirtualQueryInfo& info) {
    return sceKernelVirtualQuery(address, 0, &info, sizeof(info)) == 0;
}

static int ProtectionOfTheHost(unsigned char* address) {
    int ends[2];
    Require(pipe(ends) == 0);
    int protection = write(ends[1], address, 1) == 1 ? readBit : 0;
    if (protection != 0 && read(ends[0], address, 1) == 1) protection |= writeBit;
    Require(close(ends[0]) == 0 && close(ends[1]) == 0);
    return protection;
}

enum class Change { Unmaps, KeepsMapped };

struct Changed {
    Change kind;
    std::size_t first = 0;
    std::size_t count = 0;
};

static void RequireRangesHoldWhatTheySay(unsigned char* base, const Changed& changed, std::source_location location) {
    for (std::size_t index = 0; index < pages; ++index) {
        VirtualQueryInfo info{};
        if (!Query(base + index * page, info)) continue;
        const int host = ProtectionOfTheHost(base + index * page);
        if (changed.kind == Change::Unmaps && host == 0) continue;
        Require(host == (info.protection & readWrite), location);
        const bool replaced = index >= changed.first && index - changed.first < changed.count;
        Require(replaced || (info.protection & gpuReadWrite) == gpuReadWrite, location);
        for (std::size_t other = 0; other < pages; ++other) {
            const auto address = reinterpret_cast<std::uintptr_t>(base) + other * page;
            if (address < info.start || address >= info.end) continue;
            Require(ProtectionOfTheHost(base + other * page) != 0, location);
            VirtualQueryInfo inside{};
            Require(Query(base + other * page, inside), location);
            Require(!info.is_direct || (inside.is_direct && inside.offset + (address - inside.start) == info.offset + (address - info.start)), location);
        }
    }
}

template <typename Map, typename Call>
static void FailEveryAllocation(Changed changed, Map map, Call call, std::source_location location = std::source_location::current()) {
    int failures = 0;
    for (long failure = 1;; ++failure) {
        auto* const base = map();
        failAt.store(failure, std::memory_order_relaxed);
        try {
            call(base);
        } catch (const std::bad_alloc&) {
        }
        const bool failed = failAt.exchange(0, std::memory_order_relaxed) == 0;
        RequireRangesHoldWhatTheySay(base, changed, location);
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
        Require(sceKernelMapFlexibleMemory(&mapped, page * pages, mappedProtection, 0) == 0);
        return keepClearOf(mapped);
    };
    FailEveryAllocation({Change::Unmaps}, mapFlexible, [](unsigned char* base) { sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page); });
    FailEveryAllocation({Change::Unmaps}, mapFlexible, [](unsigned char* base) { sceKernelMunmap(reinterpret_cast<std::uint64_t>(base + page), page); });

    constexpr int readOnly = readBit | gpuReadWrite;
    Require(sceKernelMprotect(mapFlexible(), page, readOnly) == 0);
    FailEveryAllocation({Change::KeepsMapped, 0, 1}, mapFlexible, [](unsigned char* base) { sceKernelMprotect(base, page, readOnly); });
    FailEveryAllocation({Change::Unmaps}, [&] {
        auto* const base = mapFlexible();
        Require(sceKernelMprotect(base + page, page, readOnly) == 0);
        Require(sceKernelMprotect(base + page, page, mappedProtection) == 0);
        return base;
    }, [](unsigned char* base) { sceKernelMunmap(reinterpret_cast<std::uint64_t>(base), page * 3); });

    std::int64_t replacement = 0;
    const auto mapDirect = [&] {
        std::int64_t phys = 0;
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * pages, 0, 0, &phys) == 0);
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 2, 0, 0, &replacement) == 0);
        void* mapped = next;
        Require(sceKernelMapDirectMemory(&mapped, page * pages, mappedProtection, 0, phys, 0) == 0);
        return keepClearOf(mapped);
    };
    FailEveryAllocation({Change::KeepsMapped, 1, 2}, mapDirect, [&](unsigned char* base) {
        constexpr int fixed = 0x10;
        void* target = base + page;
        sceKernelMapDirectMemory(&target, page * 2, mappedProtection, fixed, replacement, 0);
    });
    FailEveryAllocation({Change::Unmaps}, mapDirect, [](unsigned char* base) { sceKernelMunmap(reinterpret_cast<std::uint64_t>(base + page), page); });
}
