#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool condition) {
    if (!condition) {
        std::fprintf(stderr, "fopen name check failed\n");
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
    Require(size > 0);
    return static_cast<std::size_t>(size);
#endif
}

static unsigned char* WritableThenProtectedPages() {
    const std::size_t bytes = PageBytes();
#ifdef _WIN32
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, bytes * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(pages != nullptr);
    std::memset(pages, 'a', bytes);
    DWORD previous = 0;
    Require(VirtualProtect(pages + bytes, bytes, PAGE_NOACCESS, &previous) != 0);
#else
    void* mapped = mmap(nullptr, bytes * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* pages = static_cast<unsigned char*>(mapped);
    std::memset(pages, 'a', bytes);
    Require(mprotect(pages + bytes, bytes, PROT_NONE) == 0);
#endif
    return pages;
}

static FileStream* OpenableStream() {
    { std::ofstream file("anyps5-fopen-name.txt"); file << "name"; }
    FileStream* stream = fopen_nid_postfix("anyps5-fopen-name.txt", "r");
    if (stream == nullptr) {
        std::fprintf(stderr, "fopen name check could not open the probe file\n");
        std::abort();
    }
    return stream;
}

static void ReleasePages(unsigned char* pages) {
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, PageBytes() * 2);
#endif
}

int main(int argc, char** argv) {
    const int only = argc > 1 ? std::atoi(argv[1]) : 0;
    const auto selected = [&](int number) { return only == 0 || only == number; };
    const std::size_t page = PageBytes();
    unsigned char* pages = WritableThenProtectedPages();
    const char* const unreadable = reinterpret_cast<const char*>(pages + page);
    const char* const unterminated = reinterpret_cast<const char*>(pages + page - 8);

    if (selected(1)) {
        errno = 777;
        Require(fopen_nid_postfix(nullptr, "r") == nullptr);
        Require(errno == 777);
    }
    if (selected(2)) {
        errno = 777;
        Require(fopen_nid_postfix(unreadable, "r") == nullptr);
        Require(errno == 14);
    }
    if (selected(3)) {
        errno = 777;
        Require(fopen_nid_postfix(unterminated, "r") == nullptr);
        Require(errno == 14);
    }
    if (selected(4)) {
        FileStream* stream = OpenableStream();
        errno = 777;
        Require(freopen_nid_postfix(unreadable, "r", stream) == nullptr);
        Require(errno == 14);
        fclose_nid_postfix(stream);
    }
    if (selected(5)) {
        FileStream* stream = OpenableStream();
        errno = 777;
        Require(freopen_nid_postfix(unterminated, "r", stream) == nullptr);
        Require(errno == 14);
        fclose_nid_postfix(stream);
    }
    if (selected(6)) {
        FileStream* stream = OpenableStream();
        const std::string longName(1100, 'n');
        errno = 777;
        Require(freopen_nid_postfix(longName.c_str(), "r", stream) == nullptr);
        Require(errno == 63);
        Require(fgetc_nid_postfix(stream) == -1);
    }
    ReleasePages(pages);
    return 0;
}
