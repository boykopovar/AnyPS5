#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestArenaDriverMemory.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>

static void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "System reserved hint check failed at line %u\n", static_cast<unsigned>(location.line()));
        std::abort();
    }
}

static bool OverlapsSystemReserved(const void* pointer, std::size_t bytes) {
    constexpr std::uintptr_t start = 0x00000007FFFFC000ull;
    constexpr std::uintptr_t end = 0x0000001000000000ull;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return address < end && address + bytes > start;
}

static bool OverlapsDriverMemory(const void* pointer, std::size_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return address < GuestArena::AgcDriverMemoryAddress + GuestArena::AgcDriverMemoryBytes && address + bytes > GuestArena::AgcDriverMemoryAddress;
}

int main() {
    constexpr std::size_t bufferBytes = 64u << 20;
    constexpr std::size_t heapBytes = std::size_t{24} << 30;
    constexpr std::size_t ordinaryBytes = 16u << 20;
    const auto failed = reinterpret_cast<void*>(~std::uintptr_t{0});
    auto* const bufferHint = reinterpret_cast<unsigned char*>(0x900000000ull);
    auto* const heapHint = reinterpret_cast<void*>(0x800000000ull);
    auto* const belowHint = reinterpret_cast<void*>(0x7FFFF0000ull);

    void* heap = mmap_nid_postfix(heapHint, heapBytes, 0, 0x1002, -1, 0);
    std::fprintf(stderr, "System reserved hint: heap=%p\n", heap);
    Require(heap == heapHint);
    Require(munmap_nid_postfix(heap, heapBytes) == 0);

    auto* buffer = static_cast<unsigned char*>(mmap_nid_postfix(bufferHint, bufferBytes, 3, 0x1002, -1, 0));
    std::fprintf(stderr, "System reserved hint: buffer=%p\n", static_cast<void*>(buffer));
    Require(buffer == bufferHint);
    Require(GuestArena::GuestArenaContains_nid_postfix(buffer, bufferBytes));
    buffer[0] = 0x31;
    buffer[bufferBytes - 1] = 0x32;
    Require(buffer[0] == 0x31 && buffer[bufferBytes - 1] == 0x32);

    void* ordinary = mmap_nid_postfix(nullptr, ordinaryBytes, 3, 0x1002, -1, 0);
    Require(ordinary != failed && !OverlapsSystemReserved(ordinary, ordinaryBytes));

    void* below = mmap_nid_postfix(belowHint, bufferBytes, 3, 0x1002, -1, 0);
    std::fprintf(stderr, "System reserved hint: below=%p\n", below);
    Require(below != failed && !OverlapsSystemReserved(below, bufferBytes));

    void* reserved = reinterpret_cast<void*>(0xA00000000ull);
    Require(sceKernelReserveVirtualRange(&reserved, bufferBytes, 0, 0) == 0);
    std::fprintf(stderr, "System reserved hint: reserved=%p\n", reserved);
    Require(OverlapsSystemReserved(reserved, bufferBytes));
    void* fixedOver = reserved;
    Require(sceKernelReserveVirtualRange(&fixedOver, bufferBytes, 0x10, 0) == SCE_KERNEL_ERROR_ENOMEM);
    Require(munmap_nid_postfix(reserved, bufferBytes) == 0);

    constexpr std::size_t stepBytes = 1u << 20;
    void* replaced = mmap_nid_postfix(buffer, stepBytes, 3, 0x1012, -1, 0);
    std::fprintf(stderr, "System reserved hint: replaced=%p\n", replaced);
    Require(replaced == buffer);
    Require(buffer[bufferBytes - 1] == 0x32);
    Require(mmap_nid_postfix(buffer + bufferBytes - stepBytes, 2 * stepBytes, 3, 0x1012, -1, 0) == failed);
    Require(buffer[bufferBytes - 1] == 0x32);
    Require(mmap_nid_postfix(reinterpret_cast<void*>(0xB00000000ull), stepBytes, 3, 0x1012, -1, 0) == failed);

    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, 4 * stepBytes, 0, 0, &physical) == 0);
    void* direct = reinterpret_cast<void*>(0xC00000000ull);
    Require(sceKernelMapDirectMemory(&direct, 2 * stepBytes, 3, 0, physical, 0) == 0);
    std::fprintf(stderr, "System reserved hint: direct=%p\n", direct);
    Require(direct == reinterpret_cast<void*>(0xC00000000ull));
    auto* const directBytes = static_cast<unsigned char*>(direct);
    directBytes[2 * stepBytes - 1] = 0x33;
    void* directReplaced = direct;
    Require(sceKernelMapDirectMemory(&directReplaced, stepBytes, 3, 0x10, physical, 0) == 0 && directReplaced == direct);
    void* directPast = directBytes + stepBytes;
    Require(sceKernelMapDirectMemory(&directPast, 2 * stepBytes, 3, 0x10, physical, 0) == SCE_KERNEL_ERROR_ENOMEM);
    Require(directBytes[2 * stepBytes - 1] == 0x33);
    Require(munmap_nid_postfix(direct, 2 * stepBytes) == 0);
    Require(sceKernelReleaseDirectMemory(physical, 4 * stepBytes) == 0);

    Require(munmap_nid_postfix(buffer, bufferBytes) == 0);
    auto* again = static_cast<unsigned char*>(mmap_nid_postfix(bufferHint, bufferBytes, 3, 0x1002, -1, 0));
    Require(again == bufferHint);
    Require(again[0] == 0);

    void* driver = mmap_nid_postfix(reinterpret_cast<void*>(GuestArena::AgcDriverMemoryAddress), bufferBytes, 3, 0x1002, -1, 0);
    std::fprintf(stderr, "System reserved hint: driver=%p\n", driver);
    Require(driver != failed && !OverlapsDriverMemory(driver, bufferBytes));
    constexpr std::size_t wideBytes = std::size_t{4} << 30;
    void* wide = mmap_nid_postfix(reinterpret_cast<void*>(0xF00000000ull), wideBytes, 0, 0x1002, -1, 0);
    std::fprintf(stderr, "System reserved hint: wide=%p\n", wide);
    Require(wide != failed && !OverlapsDriverMemory(wide, wideBytes));

    Require(munmap_nid_postfix(wide, wideBytes) == 0);
    Require(munmap_nid_postfix(driver, bufferBytes) == 0);
    Require(munmap_nid_postfix(again, bufferBytes) == 0);
    Require(munmap_nid_postfix(below, bufferBytes) == 0);
    Require(munmap_nid_postfix(ordinary, ordinaryBytes) == 0);
}
