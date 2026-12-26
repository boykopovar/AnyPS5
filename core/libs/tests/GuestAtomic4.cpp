#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/HostEntropy.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool value) { if (!value) std::abort(); }

static std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0);
    return static_cast<std::size_t>(size);
#endif
}

static unsigned char* AllocateTwoPages() {
    const std::size_t pageSize = PageSize();
#ifdef _WIN32
    auto* pages = static_cast<unsigned char*>(
        VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    return pages;
#else
    void* pages = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(pages != MAP_FAILED);
    return static_cast<unsigned char*>(pages);
#endif
}

static void ProtectReadOnly(unsigned char* page, std::size_t pageSize) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(page, pageSize, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(page, pageSize, PROT_READ) == 0);
#endif
}

static void ProtectNoAccess(unsigned char* page, std::size_t pageSize) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(page, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
    Require(mprotect(page, pageSize, PROT_NONE) == 0);
#endif
}

static void FreeTwoPages(unsigned char* pages, std::size_t pageSize) {
#ifdef _WIN32
    (void)pageSize;
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(pages, pageSize * 2) == 0);
#endif
}

int main() {
    {
        volatile unsigned int value = 5;
        Require(_Atomic_fetch_add_4_nid_postfix(&value, 3u, 0) == 5u);
        Require(value == 8u);
    }
    {
        volatile unsigned int value = 8;
        Require(_Atomic_fetch_sub_4_nid_postfix(&value, 3u, 0) == 8u);
        Require(value == 5u);
    }
    {
        volatile unsigned int value = 42;
        Require(_Atomic_load_4_nid_postfix(&value, 0) == 42u);
    }
    {
        volatile unsigned int value = 7;
        unsigned int expected = 7;
        Require(_Atomic_compare_exchange_weak_4_nid_postfix(&value, &expected, 9u, 0, 0) != 0);
        Require(value == 9u);
        expected = 7;
        Require(_Atomic_compare_exchange_weak_4_nid_postfix(&value, &expected, 1u, 0, 0) == 0);
        Require(value == 9u);
        Require(expected == 9u);
    }
    {
        volatile std::uint32_t value = 11;
        std::uint32_t expected = 11;
        Require(__atomic_compare_exchange_4_nid_postfix(&value, &expected, 12u, 0, 0) != 0);
        Require(value == 12u);
        expected = 11;
        Require(__atomic_compare_exchange_4_nid_postfix(&value, &expected, 13u, 0, 0) == 0);
        Require(value == 12u);
        Require(expected == 12u);
    }
    {
        errno = 41;
        bool threw = false;
        try {
            HostEntropy_nid_no_patch(reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x10)), 16);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        Require(threw);
        Require(errno == 41);
    }
    {
        errno = 42;
        bool threw = false;
        try {
            HostEntropy_nid_no_patch(reinterpret_cast<void*>(UINTPTR_MAX - 3), 16);
        } catch (const std::overflow_error&) {
            threw = true;
        }
        Require(threw);
        Require(errno == 42);
    }
    {
        const std::size_t pageSize = PageSize();
        unsigned char* pages = AllocateTwoPages();
        std::memset(pages + pageSize - 16, 0xA5, 16);

        ProtectReadOnly(pages + pageSize, pageSize);
        errno = 71;
        bool threwReadOnly = false;
        try {
            HostEntropy_nid_no_patch(pages + pageSize - 8, 16);
        } catch (const std::invalid_argument&) {
            threwReadOnly = true;
        }
        Require(threwReadOnly);
        Require(errno == 71);
        for (std::size_t i = 0; i < 16; ++i)
            Require(pages[pageSize - 16 + i] == 0xA5);

        ProtectNoAccess(pages + pageSize, pageSize);
        errno = 73;
        bool threwGuard = false;
        try {
            HostEntropy_nid_no_patch(pages + pageSize - 8, 16);
        } catch (const std::invalid_argument&) {
            threwGuard = true;
        }
        Require(threwGuard);
        Require(errno == 73);
        for (std::size_t i = 0; i < 16; ++i)
            Require(pages[pageSize - 16 + i] == 0xA5);

        FreeTwoPages(pages, pageSize);
    }
    {
        errno = 43;
        HostEntropy_nid_no_patch(nullptr, 0);
        Require(errno == 43);
    }
    {
        errno = 44;
        bool threw = false;
        try {
            HostEntropy_nid_no_patch(nullptr, 1);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        Require(threw);
        Require(errno == 44);
    }
    {
        std::array<unsigned char, 300> entropy{};
        errno = 45;
        HostEntropy_nid_no_patch(entropy.data(), entropy.size());
        Require(errno == 45);
        const bool firstChunkNonZero = std::any_of(entropy.begin(), entropy.begin() + 256,
            [](unsigned char byte) { return byte != 0; });
        const bool secondChunkNonZero = std::any_of(entropy.begin() + 256, entropy.end(),
            [](unsigned char byte) { return byte != 0; });
        Require(firstChunkNonZero);
        Require(secondChunkNonZero);
    }
    return 0;
}
