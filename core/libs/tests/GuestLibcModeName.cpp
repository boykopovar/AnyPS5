#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/FileStream.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool condition) {
    if (!condition) {
        std::fprintf(stderr, "mode name check failed\n");
        std::abort();
    }
}

template <typename Call>
static bool Faults(Call call) {
    errno = 777;
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).starts_with("fopen_nid_postfix called with an input the console module faults on") && errno == 777;
    }
    return false;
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
    std::memset(pages, 'b', bytes);
    DWORD previous = 0;
    Require(VirtualProtect(pages + bytes, bytes, PAGE_NOACCESS, &previous) != 0);
#else
    void* mapped = mmap(nullptr, bytes * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* pages = static_cast<unsigned char*>(mapped);
    std::memset(pages, 'b', bytes);
    Require(mprotect(pages + bytes, bytes, PROT_NONE) == 0);
#endif
    return pages;
}

static void ReleasePages(unsigned char* pages) {
#ifdef _WIN32
    VirtualFree(pages, 0, MEM_RELEASE);
#else
    munmap(pages, PageBytes() * 2);
#endif
}

int main() {
    const std::size_t page = PageBytes();
    unsigned char* const pages = WritableThenProtectedPages();
    const char* const unreadable = reinterpret_cast<const char*>(pages + page);
    const char* const unterminated = reinterpret_cast<const char*>(pages + page - 8);

    { std::FILE* probe = std::fopen("anyps5-mode-name.txt", "w"); Require(probe != nullptr); std::fclose(probe); }

    Require(Faults([&] { fopen_nid_postfix("anyps5-mode-name.txt", unreadable); }));
    errno = 777;
    Require(fopen_nid_postfix("anyps5-mode-name.txt", unterminated) == nullptr);
    Require(errno == 14);

    FileStream* stream = fopen_nid_postfix("anyps5-mode-name.txt", "r");
    Require(stream != nullptr);
    errno = 777;
    Require(freopen_nid_postfix("anyps5-mode-name.txt", unreadable, stream) == nullptr);
    Require(errno == 14);
    errno = 777;
    Require(freopen_nid_postfix("anyps5-mode-name.txt", unterminated, stream) == nullptr);
    Require(errno == 14);
    fclose_nid_postfix(stream);

#ifdef _WIN32
    const int descriptor = _open("anyps5-mode-name.txt", _O_RDONLY | _O_BINARY);
#else
    const int descriptor = ::open("anyps5-mode-name.txt", O_RDONLY);
#endif
    Require(descriptor >= 0);
    errno = 777;
    Require(fdopen_nid_postfix(descriptor, unreadable) == nullptr);
    Require(errno == 14);
    errno = 777;
    Require(fdopen_nid_postfix(descriptor, unterminated) == nullptr);
    Require(errno == 14);
#ifdef _WIN32
    _close(descriptor);
#else
    ::close(descriptor);
#endif

    char* const atBoundary = reinterpret_cast<char*>(pages + page - 2);
    atBoundary[0] = 'r';
    atBoundary[1] = '\0';
    FileStream* boundaryStream = fopen_nid_postfix("anyps5-mode-name.txt", atBoundary);
    Require(boundaryStream != nullptr);
    fclose_nid_postfix(boundaryStream);

    std::memset(pages + page - 64, 'r', 64);
    errno = 777;
    Require(fopen_nid_postfix("anyps5-mode-name.txt", reinterpret_cast<const char*>(pages + page - 64)) == nullptr);
    Require(errno == 63);

    ReleasePages(pages);
    return 0;
}
