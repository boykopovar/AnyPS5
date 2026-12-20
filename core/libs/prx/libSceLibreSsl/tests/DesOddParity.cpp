#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", message);
    std::abort();
}

long allocations = 0;

void* APS5_VABI Allocate(std::size_t size) { void* p = std::malloc(size ? size : 1); if (p) ++allocations; return p; }
void APS5_VABI Release(void* pointer) { if (pointer) --allocations; std::free(pointer); }
void* APS5_VABI Callocate(std::size_t count, std::size_t size) { void* p = std::calloc(count ? count : 1, size ? size : 1); if (p) ++allocations; return p; }
void* APS5_VABI Reallocate(void* pointer, std::size_t size) { if (!pointer) return Allocate(size); return std::realloc(pointer, size); }
void* APS5_VABI Align(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign(void*, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void RegisterHeap() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release),
        reinterpret_cast<void*>(Callocate), reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align),
        reinterpret_cast<void*>(Realign), reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
}

unsigned char WithOddParity(unsigned char value) {
    const unsigned char high = static_cast<unsigned char>(value & 0xfe);
    int ones = 0;
    for (unsigned char bits = high; bits != 0; bits = static_cast<unsigned char>(bits >> 1)) ones += bits & 1;
    return static_cast<unsigned char>(high | ((ones % 2) == 0 ? 1 : 0));
}

void Run() {
    const long baseline = allocations;

    {
        std::array<unsigned char, 8> key = {0x00, 0x01, 0x02, 0x03, 0x7f, 0x80, 0xfe, 0xff};
        const std::array<unsigned char, 8> expected = {0x01, 0x01, 0x02, 0x02, 0x7f, 0x80, 0xfe, 0xfe};
        DES_set_odd_parity_nid_postfix(key.data());
        Require(key == expected, "the parity bits match the odd-parity mapping");
    }

    {
        for (int value = 0; value < 256; ++value) {
            std::array<unsigned char, 8> key{};
            key.fill(static_cast<unsigned char>(value));
            DES_set_odd_parity_nid_postfix(key.data());
            for (const unsigned char byte : key) {
                Require(byte == WithOddParity(static_cast<unsigned char>(value)),
                        "every byte carries odd parity and keeps its upper bits");
            }
        }
    }

    {
        std::array<unsigned char, 8> key = {0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xde, 0xf0};
        DES_set_odd_parity_nid_postfix(key.data());
        const std::array<unsigned char, 8> once = key;
        DES_set_odd_parity_nid_postfix(key.data());
        Require(key == once, "setting the parity twice changes nothing");
    }

    {
        bool threw = false;
        try {
            DES_set_odd_parity_nid_postfix(nullptr);
        } catch (const std::exception&) {
            threw = true;
        }
        Require(threw, "a null key throws");
    }

    Require(allocations == baseline, "the parity checks allocate nothing");
}

}

int main() {
    RegisterHeap();
    try {
        Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "DES_set_odd_parity tests threw: %s\n", error.what());
        return 1;
    }
    std::puts("libSceLibreSsl DES_set_odd_parity tests passed");
    return 0;
}
