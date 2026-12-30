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
    std::fprintf(stderr, "GuestMapDirectMemory2Oom failed at %s:%u\n", location.file_name(), static_cast<unsigned>(location.line()));
    std::abort();
}

static bool Holds(const unsigned char* address, unsigned char expected) {
    int ends[2] = {};
    Require(pipe(ends) == 0);
    unsigned char value = 0;
    const bool readable = write(ends[1], address, sizeof(value)) == sizeof(value) && read(ends[0], &value, sizeof(value)) == sizeof(value);
    close(ends[0]);
    close(ends[1]);
    return readable && value == expected;
}

struct Failures {
    int injected = 0;
    int leftAChange = 0;
};

static Failures FailEveryAllocation(int type) {
    constexpr std::size_t page = 0x4000;
    constexpr int fixed = 0x10;
    constexpr int allocatedType = 0;
    constexpr unsigned char pattern = 0x5a;
    Failures failures;
    for (long failure = 0;; ++failure) {
        std::int64_t phys = 0;
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, page * 3, page * 4, allocatedType, &phys) == 0);
        void* mapped = nullptr;
        Require(sceKernelReserveVirtualRange(&mapped, page, 0, 0) == 0);
        auto* const target = static_cast<unsigned char*>(mapped);
        Require(sceKernelMapFlexibleMemory(&mapped, page, 3, fixed) == 0 && mapped == target);
        *target = pattern;
        std::size_t available = 0;
        Require(sceKernelAvailableFlexibleMemorySize(&available) == 0);

        bool threw = false;
        int result = 0;
        failAt.store(failure, std::memory_order_relaxed);
        try {
            result = sceKernelMapDirectMemory2(&mapped, page, type, 3, fixed, phys + static_cast<std::int64_t>(page), 0);
        } catch (const std::bad_alloc&) {
            threw = true;
        }
        const bool failed = failure != 0 && failAt.exchange(0, std::memory_order_relaxed) == 0;
        Require(threw || result == 0);

        std::size_t left = 0;
        Require(sceKernelAvailableFlexibleMemorySize(&left) == 0);
        VirtualQueryInfo info{};
        const bool replaced = sceKernelVirtualQuery(target, 0, &info, sizeof(info)) != 0 || info.is_direct != 0;
        if (!threw) {
            Require(replaced && left == available + page);
            if (failure == 0 || failed) continue;
            return failures;
        }
        int blockType = -1;
        std::int64_t start = 0;
        std::int64_t end = 0;
        Require(sceKernelGetDirectMemoryType(phys + static_cast<std::int64_t>(page), &blockType, &start, &end) == 0);
        Require(blockType == allocatedType && start == phys && end == phys + static_cast<std::int64_t>(page * 3));
        ++failures.injected;
        if (replaced || left != available || !Holds(target, pattern)) ++failures.leftAChange;
    }
}

int main() {
    constexpr int keptType = -1;
    constexpr int otherType = 3;
    const auto kept = FailEveryAllocation(keptType);
    const auto retyped = FailEveryAllocation(otherType);
    std::printf("kept type: %d failures, %d left a change; other type: %d, %d\n", kept.injected, kept.leftAChange, retyped.injected, retyped.leftAChange);
    std::fflush(stdout);
    Require(retyped.injected > kept.injected);
    if (retyped.leftAChange != kept.leftAChange) std::fputs("a failed type change must not leave the new mapping behind with the old type\n", stderr);
    Require(retyped.leftAChange == kept.leftAChange);
}
