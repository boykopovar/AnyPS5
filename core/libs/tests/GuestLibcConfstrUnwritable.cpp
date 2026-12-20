#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "confstr unwritable check failed: %s\n", message);
        std::abort();
    }
}

static std::size_t PageBytes() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0, "page size");
    return static_cast<std::size_t>(size);
#endif
}

static unsigned char* WritableThenProtectedPages() {
    const std::size_t bytes = PageBytes();
#ifdef _WIN32
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, bytes * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(pages != nullptr, "allocate pages");
    DWORD previous = 0;
    Require(VirtualProtect(pages + bytes, bytes, PAGE_NOACCESS, &previous) != 0, "protect page");
#else
    void* mapped = mmap(nullptr, bytes * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED, "allocate pages");
    auto* pages = static_cast<unsigned char*>(mapped);
    Require(mprotect(pages + bytes, bytes, PROT_NONE) == 0, "protect page");
#endif
    return pages;
}

static void ReleasePages(unsigned char* pages) {
#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0, "release pages");
#else
    Require(munmap(pages, PageBytes() * 2) == 0, "release pages");
#endif
}

int main() {
    constexpr int CsPath = 1;
    constexpr const char Path[] = "/usr/bin:/bin:/usr/sbin:/sbin";
    const std::size_t page = PageBytes();
    unsigned char* pages = WritableThenProtectedPages();
    char* const unwritable = reinterpret_cast<char*>(pages + page);
    char* const straddling = reinterpret_cast<char*>(pages + page - 4);
    std::memset(pages, 'x', page);

    char probe = 0;
    Require(!GuestCopyOut_nid_no_patch(unwritable, &probe, 1), "qualify unwritable page");
    Require(!GuestCopyOut_nid_no_patch(straddling, Path, 5), "qualify straddling write");

    *__error_nid_postfix() = 73;
    Require(confstr_nid_postfix(CsPath, unwritable, sizeof(Path)) == 0, "unwritable buffer returns 0");
    Require(*__error_nid_postfix() == 14, "unwritable buffer errno");

    std::memset(straddling, 'x', 4);
    *__error_nid_postfix() = 73;
    Require(confstr_nid_postfix(CsPath, straddling, 5) == 0, "straddling buffer returns 0");
    Require(*__error_nid_postfix() == 14, "straddling buffer errno");
    Require(straddling[0] == 'x' && straddling[1] == 'x' && straddling[2] == 'x' && straddling[3] == 'x', "straddling buffer stays untouched");

#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(pages, page, PAGE_READONLY, &previous) != 0, "read-only page");
#else
    Require(mprotect(pages, page, PROT_READ) == 0, "read-only page");
#endif
    *__error_nid_postfix() = 73;
    Require(confstr_nid_postfix(CsPath, reinterpret_cast<char*>(pages), sizeof(Path)) == 0, "read-only buffer returns 0");
    Require(*__error_nid_postfix() == 14, "read-only buffer errno");

    ReleasePages(pages);

    char buffer[64];
    std::memset(buffer, 'x', sizeof(buffer));
    *__error_nid_postfix() = 73;
    Require(confstr_nid_postfix(CsPath, buffer, sizeof(buffer)) == sizeof(Path), "valid write size");
    Require(std::strcmp(buffer, Path) == 0, "valid write text");
    Require(*__error_nid_postfix() == 73, "valid write preserves errno");
    Require(confstr_nid_postfix(CsPath, nullptr, 0) == sizeof(Path), "null buffer size query");
    return 0;
}
