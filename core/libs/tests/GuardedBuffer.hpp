#ifndef CORE_LIBS_TESTS_GUARDEDBUFFER_HPP
#define CORE_LIBS_TESTS_GUARDEDBUFFER_HPP

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

class GuardedBuffer {
    unsigned char* allocation;
    std::size_t page;

    static void Require(bool condition) {
        if (!condition) {
            std::fputs("GuardedBuffer check failed\n", stderr);
            std::abort();
        }
    }

public:
    GuardedBuffer() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        page = info.dwPageSize;
        allocation = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 3, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS));
        Require(allocation != nullptr);
        DWORD previous;
        Require(VirtualProtect(allocation + page, page, PAGE_READWRITE, &previous) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0);
        page = static_cast<std::size_t>(size);
        allocation = static_cast<unsigned char*>(mmap(nullptr, page * 3, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(allocation != MAP_FAILED);
        Require(mprotect(allocation + page, page, PROT_READ | PROT_WRITE) == 0);
#endif
        std::memset(allocation + page, 0xa5, page);
    }
    ~GuardedBuffer() {
#ifdef _WIN32
        Require(VirtualFree(allocation, 0, MEM_RELEASE) != 0);
#else
        Require(munmap(allocation, page * 3) == 0);
#endif
    }
    void ReadOnly() {
#ifdef _WIN32
        DWORD previous;
        Require(VirtualProtect(allocation + page, page, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(allocation + page, page, PROT_READ) == 0);
#endif
    }
    void ReadableAfter() {
#ifdef _WIN32
        DWORD previous;
        Require(VirtualProtect(allocation + page * 2, page, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(allocation + page * 2, page, PROT_READ) == 0);
#endif
    }
    void NoAccess() {
#ifdef _WIN32
        DWORD previous;
        Require(VirtualProtect(allocation + page, page, PAGE_NOACCESS, &previous) != 0);
#else
        Require(mprotect(allocation + page, page, PROT_NONE) == 0);
#endif
    }
    GuardedBuffer(const GuardedBuffer&) = delete;
    GuardedBuffer& operator=(const GuardedBuffer&) = delete;
    template<class T = unsigned char>
    T* Front() {
        return reinterpret_cast<T*>(allocation + page);
    }
    template<class T = unsigned char>
    T* At(std::size_t count) {
        Require(count <= (page - 32) / sizeof(T));
        return reinterpret_cast<T*>(allocation + page * 2 - (std::max)(count, std::size_t{1}) * sizeof(T));
    }
};

#endif
