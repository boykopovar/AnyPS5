#include "prx/libSceLibreSsl3/include/Api.hpp"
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
long allocationAttempts = 0;

void* APS5_VABI Allocate(std::size_t size) { ++allocationAttempts; void* p = std::malloc(size ? size : 1); if (p) ++allocations; return p; }
void APS5_VABI Release(void* pointer) { if (pointer) --allocations; std::free(pointer); }
void* APS5_VABI Callocate(std::size_t count, std::size_t size) { ++allocationAttempts; void* p = std::calloc(count ? count : 1, size ? size : 1); if (p) ++allocations; return p; }
void* APS5_VABI Reallocate(void* pointer, std::size_t size) { if (!pointer) return Allocate(size); ++allocationAttempts; return std::realloc(pointer, size); }
void* APS5_VABI Align(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign(void*, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void RegisterHeap() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release),
        reinterpret_cast<void*>(Callocate), reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align),
        reinterpret_cast<void*>(Realign), reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
}

void Run() {
    const long baseline = allocations;
    const long attemptsBaseline = allocationAttempts;

    {
        std::array<unsigned char, 64> first{};
        std::array<unsigned char, 64> second{};
        for (std::size_t index = 0; index < first.size(); ++index) {
            first[index] = static_cast<unsigned char>(index * 3 + 1);
            second[index] = first[index];
        }
        Require(CRYPTO_memcmp_nid_postfix(first.data(), second.data(), first.size()) == 0, "equal buffers compare equal");
        Require(CRYPTO_memcmp_nid_postfix(first.data(), second.data(), 0) == 0, "a zero length compares equal");
        Require(CRYPTO_memcmp_nid_postfix(first.data(), second.data(), 1) == 0, "one equal byte compares equal");
        Require(CRYPTO_memcmp_nid_postfix(first.data(), second.data(), 4) == 0, "four equal bytes compare equal");
    }

    {
        std::array<unsigned char, 8> first = {0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80};
        std::array<unsigned char, 8> second = first;
        second[0] ^= 0x0f;
        Require(CRYPTO_memcmp_nid_postfix(first.data(), second.data(), first.size()) == 0x0f,
                "a single differing byte reports its difference");
        second = first;
        second[7] ^= 0x80;
        Require(CRYPTO_memcmp_nid_postfix(first.data(), second.data(), first.size()) == 0x80,
                "a differing last byte is reported");
        second = first;
        second[4] ^= 0x01;
        Require(CRYPTO_memcmp_nid_postfix(first.data(), second.data(), first.size()) == 0x01,
                "a differing middle byte is reported");
    }

    {
        std::array<unsigned char, 8> first = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
        std::array<unsigned char, 8> second = first;
        second[3] = 0x01;
        Require(CRYPTO_memcmp_nid_postfix(first.data(), second.data(), 3) == 0, "a difference past the length is ignored");
        Require(CRYPTO_memcmp_nid_postfix(first.data(), second.data(), 4) != 0, "a difference inside the length is reported");
    }

    {
        std::array<unsigned char, 4> first = {0x01, 0x02, 0x04, 0x08};
        std::array<unsigned char, 4> second = {0x01, 0x02, 0x04, 0x09};
        Require(CRYPTO_memcmp_nid_postfix(first.data(), second.data(), 4) == 0x01, "only the differing bit is reported");
    }

    Require(CRYPTO_memcmp_nid_postfix(nullptr, nullptr, 0) == 0, "a zero length with null buffers compares equal");
    Require(allocations == baseline, "the comparison checks allocate nothing");
    Require(allocationAttempts == attemptsBaseline, "the comparison checks make no allocation calls");
}

}

int main() {
    RegisterHeap();
    try {
        Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "CRYPTO_memcmp tests threw: %s\n", error.what());
        return 1;
    }
    std::puts("libSceLibreSsl3 CRYPTO_memcmp tests passed");
    return 0;
}
