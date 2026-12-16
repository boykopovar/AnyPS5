#include "prx/libc/include/Api.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool condition) {
    if (!condition) {
        std::fprintf(stderr, "inet_aton text check failed");
        std::fputc(10, stderr);
        std::abort();
    }
}

static bool Faults(const std::string& caller, void (*call)(const char*), const char* text) {
    errno = 71;
    try {
        call(text);
    } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        return message.starts_with(caller) && message.find("faults on") != std::string::npos && errno == 71;
    }
    return false;
}

static void Aton(const char* text) { __inet_aton_nid_postfix(text, nullptr); }
static void Addr(const char* text) { __inet_addr_nid_postfix(text); }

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

static unsigned char* ReadableThenUnreadablePages(std::size_t readable) {
    const std::size_t bytes = PageBytes();
#ifdef _WIN32
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, bytes * (readable + 1), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(pages != nullptr);
    std::memset(pages, 'a', bytes * readable);
    DWORD previous = 0;
    Require(VirtualProtect(pages + bytes * readable, bytes, PAGE_NOACCESS, &previous) != 0);
#else
    void* mapped = mmap(nullptr, bytes * (readable + 1), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* pages = static_cast<unsigned char*>(mapped);
    std::memset(pages, 'a', bytes * readable);
    Require(mprotect(pages + bytes * readable, bytes, PROT_NONE) == 0);
#endif
    return pages;
}

static void Place(unsigned char* end, const char* text, std::size_t length) {
    std::memcpy(end - length, text, length);
}

int main(int argc, char** argv) {
    const int only = argc > 1 ? std::atoi(argv[1]) : 0;
    const auto selected = [&](int number) { return only == 0 || only == number; };
    const std::size_t page = PageBytes();
    unsigned char* pages = ReadableThenUnreadablePages(2);
    unsigned char* firstEnd = pages + page;
    unsigned char* secondEnd = pages + 2 * page;

    if (selected(1)) Require(Faults("__inet_aton_nid_postfix", Aton, reinterpret_cast<const char*>(secondEnd)));
    if (selected(2)) {
        Place(secondEnd, "1.2.3.4", 8);
        unsigned char address[4] = {0xA5, 0xA5, 0xA5, 0xA5};
        Require(__inet_aton_nid_postfix(reinterpret_cast<const char*>(secondEnd - 8), address) == 1);
        Require(address[0] == 1 && address[1] == 2 && address[2] == 3 && address[3] == 4);
    }
    if (selected(3)) {
        std::memcpy(secondEnd - 6, "1.2.3.", 6);
        Require(Faults("__inet_aton_nid_postfix", Aton, reinterpret_cast<const char*>(secondEnd - 6)));
    }
    if (selected(4)) Require(Faults("__inet_aton_nid_postfix", Aton, nullptr));
    if (selected(5)) {
        constexpr std::size_t zeros = 100;
        std::memset(firstEnd - 50, '0', zeros);
        std::memcpy(firstEnd - 50 + zeros, "1", 2);
        unsigned char address[4] = {0xA5, 0xA5, 0xA5, 0xA5};
        Require(__inet_aton_nid_postfix(reinterpret_cast<const char*>(firstEnd - 50), address) == 1);
        Require(address[0] == 0 && address[1] == 0 && address[2] == 0 && address[3] == 1);
    }
    if (selected(6)) Require(Faults("__inet_aton_nid_postfix", Addr, reinterpret_cast<const char*>(secondEnd)));
    return 0;
}
