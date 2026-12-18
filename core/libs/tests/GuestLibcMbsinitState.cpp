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
        std::fprintf(stderr, "mbsinit state check failed");
        std::fputc(10, stderr);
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

static bool Faults(void (*call)()) {
    errno = 71;
    try {
        call();
    } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        return message.starts_with("mbsinit_nid_postfix") && message.find("faults on") != std::string::npos && errno == 71;
    }
    return false;
}

static unsigned char* gEnd;

static void WholeStateUnreadable() { mbsinit_nid_postfix(gEnd); }
static void StateEndsAfterByteA() { mbsinit_nid_postfix(gEnd - 0xb); }
static void StateEndsBeforeByteA() { mbsinit_nid_postfix(gEnd - 0xa); }
static void OnlyFirstByteReadable() { mbsinit_nid_postfix(gEnd - 1); }

int main(int argc, char** argv) {
    const int only = argc > 1 ? std::atoi(argv[1]) : 0;
    const auto selected = [&](int number) { return only == 0 || only == number; };
    const std::size_t page = PageBytes();
    unsigned char* pages = ReadableThenUnreadablePages(2);
    gEnd = pages + 2 * page;

    if (selected(1)) Require(Faults(WholeStateUnreadable));
    if (selected(2)) {
        std::memset(gEnd - 0xb, 0, 0xb);
        Require(Faults(StateEndsAfterByteA));
    }
    if (selected(3)) {
        std::memset(gEnd - 0xa, 0, 0xa);
        Require(Faults(StateEndsBeforeByteA));
    }
    if (selected(4)) {
        gEnd[-1] = 0;
        Require(Faults(OnlyFirstByteReadable));
    }
    if (selected(5)) {
        errno = 71;
        Require(mbsinit_nid_postfix(nullptr) == 1 && errno == 71);
    }
    if (selected(6)) {
        unsigned char state[16] = {};
        errno = 71;
        Require(mbsinit_nid_postfix(state) == 1 && errno == 71);
        state[0xa] = 1;
        Require(mbsinit_nid_postfix(state) == 0);
        std::memset(state, 0xff, sizeof(state));
        state[0xa] = 0;
        state[0xb] = 0;
        Require(mbsinit_nid_postfix(state) == 1);
        std::memset(state, 0, sizeof(state));
        std::memset(state, 0x41, 8);
        Require(mbsinit_nid_postfix(state) == 1 && errno == 71);
    }
    if (selected(7)) {
        unsigned char* state = gEnd - 16;
        std::memset(state, 0, 16);
        errno = 71;
        Require(mbsinit_nid_postfix(state) == 1 && errno == 71);
        state[0xb] = 0x20;
        Require(mbsinit_nid_postfix(state) == 0);
    }
    return 0;
}
