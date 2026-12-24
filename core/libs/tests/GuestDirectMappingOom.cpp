#include "prx/libkernel/include/Api.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <source_location>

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

int main() {
    FailEveryAllocation(false);
    FailEveryAllocation(true);
}
