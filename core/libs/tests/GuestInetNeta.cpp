#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string_view>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void RequireAt(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "inet_neta check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(cond) RequireAt((cond), __LINE__)

template<typename Action> static void RequireFaultAt(Action action, int line) {
    bool faulted = false;
    try {
        action();
    } catch (const std::runtime_error& error) {
        faulted = std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    RequireAt(faulted, line);
}
#define RequireFault(action) RequireFaultAt([&] { action; }, __LINE__)

static std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    return static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
}

struct MappedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 0;
    std::size_t totalBytes = 0;

    explicit MappedPages(std::size_t count) : pageSize(PageSize()), totalBytes(pageSize * count) {
#ifdef _WIN32
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, totalBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
#else
        void* mapped = mmap(nullptr, totalBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
#endif
    }

    ~MappedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, totalBytes);
#endif
    }

    void ProtectPage(std::size_t pageIndex, bool allowRead, bool allowWrite) {
        unsigned char* target = base + pageIndex * pageSize;
#ifdef _WIN32
        DWORD protection = PAGE_NOACCESS;
        if (allowRead && allowWrite) protection = PAGE_READWRITE;
        else if (allowRead) protection = PAGE_READONLY;
        DWORD previous = 0;
        Require(VirtualProtect(target, pageSize, protection, &previous) != 0);
#else
        int protection = PROT_NONE;
        if (allowRead) protection |= PROT_READ;
        if (allowWrite) protection |= PROT_WRITE;
        Require(mprotect(target, pageSize, protection) == 0);
#endif
    }
};

static void ExpectText(std::uint32_t address, std::size_t size, const char* expected) {
    char buffer[64];
    std::memset(buffer, 'x', sizeof(buffer));
    *__error_nid_postfix() = 0;
    char* result = inet_neta_nid_postfix(address, buffer, size);
    Require(result == buffer);
    Require(std::strcmp(buffer, expected) == 0);
}

static void ExpectTooSmall(std::uint32_t address, std::size_t size, const char* expectedPrefix = nullptr) {
    char buffer[64];
    std::memset(buffer, 'x', sizeof(buffer));
    *__error_nid_postfix() = 0;
    Require(inet_neta_nid_postfix(address, buffer, size) == nullptr);
    Require(*__error_nid_postfix() == 40);
    std::size_t untouchedStart = 0;
    if (expectedPrefix != nullptr) {
        const std::size_t prefixLength = std::strlen(expectedPrefix);
        Require(std::memcmp(buffer, expectedPrefix, prefixLength + 1) == 0);
        untouchedStart = prefixLength + 1;
    }
    for (std::size_t i = untouchedStart; i < sizeof(buffer); ++i) {
        Require(buffer[i] == 'x');
    }
}

int main() {
    ExpectText(0x0a000000u, 64, "10");
    ExpectText(0xc0a80100u, 64, "192.168.1");
    ExpectText(0x7f000001u, 64, "127.1");
    ExpectText(0x00000001u, 64, "1");
    ExpectText(0u, 64, "0.0.0.0");
    ExpectText(0xffffffffu, 64, "255.255.255.255");
    ExpectText(0x0a000000u, 5, "10");
    ExpectText(0u, 8, "0.0.0.0");
    ExpectText(0xc0a80100u, 13, "192.168.1");
    ExpectText(0x00000001u, 5, "1");
    ExpectTooSmall(0x0a000000u, 4);
    ExpectTooSmall(0u, 7);
    ExpectTooSmall(0xc0a80100u, 12, "192.168.");
    ExpectTooSmall(0x00000001u, 2);

    *__error_nid_postfix() = 77;
    RequireFault(inet_neta_nid_postfix(0x0a000000u, nullptr, 16));
    Require(*__error_nid_postfix() == 77);

    *__error_nid_postfix() = 0;
    Require(inet_neta_nid_postfix(0x0a000000u, nullptr, 0) == nullptr);
    Require(*__error_nid_postfix() == 40);

    *__error_nid_postfix() = 0;
    Require(inet_neta_nid_postfix(0x0a000000u, nullptr, 1) == nullptr);
    Require(*__error_nid_postfix() == 40);

    *__error_nid_postfix() = 0;
    Require(inet_neta_nid_postfix(0u, nullptr, 1) == nullptr);
    Require(*__error_nid_postfix() == 40);

    MappedPages pages(2);
    std::memset(pages.base, 'z', pages.pageSize);
    pages.ProtectPage(1, false, false);

    auto* straddling = reinterpret_cast<char*>(pages.base + pages.pageSize - 3);
    *__error_nid_postfix() = 88;
    RequireFault(inet_neta_nid_postfix(0x7f000001u, straddling, 16));
    Require(*__error_nid_postfix() == 88);
    Require(straddling[0] == 'z' && straddling[1] == 'z' && straddling[2] == 'z');

    auto* exactEnd = reinterpret_cast<char*>(pages.base + pages.pageSize - 6);
    *__error_nid_postfix() = 99;
    Require(inet_neta_nid_postfix(0x7f000001u, exactEnd, 16) == exactEnd);
    Require(*__error_nid_postfix() == 99);
    Require(std::strcmp(exactEnd, "127.1") == 0);

    pages.ProtectPage(0, true, false);
    *__error_nid_postfix() = 55;
    RequireFault(inet_neta_nid_postfix(0x0a000000u, exactEnd, 16));
    Require(*__error_nid_postfix() == 55);
    RequireFault(inet_neta_nid_postfix(0xc0a80100u, exactEnd, 12));
    Require(*__error_nid_postfix() == 55);
    pages.ProtectPage(0, true, true);
    return 0;
}
