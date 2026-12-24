#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>
#include <cstdio>

namespace {

struct LeafStack {
    std::uintptr_t stackPointer;
    std::uintptr_t lowestLocal;
};

[[gnu::noinline]] APS5_VABI LeafStack MeasureLeaf(const volatile std::uint64_t* source) {
    volatile std::uint64_t local[4] = {source[0], source[1], source[2], source[3]};
    std::uintptr_t stackPointer = 0;
    asm volatile("mov %%rsp, %0" : "=r"(stackPointer));
    local[1] = local[0] + local[2] + local[3];
    return {stackPointer, reinterpret_cast<std::uintptr_t>(&local[0])};
}

}

int main() {
    const volatile std::uint64_t source[4] = {1, 2, 3, 4};
    const LeafStack leaf = MeasureLeaf(source);
    if (leaf.lowestLocal < leaf.stackPointer) {
        std::fprintf(stderr, "a System V leaf keeps locals %llu bytes below the stack pointer\n", static_cast<unsigned long long>(leaf.stackPointer - leaf.lowestLocal));
        return 1;
    }
    std::puts("windows_library_red_zone: locals stay at or above the stack pointer");
    return 0;
}
