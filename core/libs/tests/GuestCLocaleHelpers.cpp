#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <bit>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using namespace GuestCLocale;

static void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "C locale helper check failed at line %u\n", location.line());
        std::abort();
    }
}

static int Collate(const char* first, std::size_t firstLength, const char* second, std::size_t secondLength) {
    return _Strcoll_nid_postfix(first, first + firstLength, second, second + secondLength, nullptr);
}

static int Collate(const char* first, const char* second) {
    return Collate(first, std::strlen(first), second, std::strlen(second));
}

static void CheckCollation() {
    Require(Collate("abc", "abc") == 0);
    Require(Collate("", "") == 0);
    Require(Collate("a", "b") < 0);
    Require(Collate("b", "a") > 0);
    Require(Collate("a", "c") == -2);
    Require(Collate("c", "a") == 2);
    Require(Collate("ab", "abc") == -1);
    Require(Collate("abc", "ab") == 1);
    Require(Collate("", "a") == -1);
    Require(Collate("a", "") == 1);
    Require(Collate("abc", "abd") == -1);
    Require(Collate("Zebra", "apple") < 0);
    Require(Collate("\x80", "\x7f") == 1);
    Require(Collate("\x7f", "\x80") == -1);
    Require(Collate("\xff", "\x01") == 254);
    Require(Collate("\x01", "\xff") == -254);
    Require(Collate("a\xff", "a\x80") == 0x7f);
    Require(Collate("aaaaaaaaaaaaaaaab", "aaaaaaaaaaaaaaaac") == -1);
    Require(Collate("aaaaaaaaaaaaaaaaz", "aaaaaaaaaaaaaaaaa") == 25);

    const char first[] = {'a', 0, 'b'};
    const char second[] = {'a', 0, 'c'};
    Require(Collate(first, 3, second, 3) == -1);
    Require(Collate(first, 2, second, 3) == -1);
    Require(Collate(first, 2, second, 2) == 0);
    Require(Collate(first, 3, second, 2) == 1);

    const char buffer[] = "abc";
    Require(_Strcoll_nid_postfix(buffer, buffer + 3, buffer, buffer + 3, nullptr) == 0);
    Require(_Strcoll_nid_postfix(buffer, buffer + 2, buffer + 1, buffer + 3, nullptr) == -1);
}

static void CheckTransform() {
    const char source[] = "hello";
    char buffer[16];

    std::memset(buffer, 0x5a, sizeof(buffer));
    Require(_Strxfrm_nid_postfix(buffer, buffer + 16, source, source + 5, nullptr) == 5);
    Require(std::memcmp(buffer, "hello", 5) == 0);
    for (int i = 5; i < 16; ++i) Require(buffer[i] == 0x5a);

    std::memset(buffer, 0x5a, sizeof(buffer));
    Require(_Strxfrm_nid_postfix(buffer, buffer + 5, source, source + 5, nullptr) == 5);
    Require(std::memcmp(buffer, "hello", 5) == 0);
    Require(buffer[5] == 0x5a);

    std::memset(buffer, 0x5a, sizeof(buffer));
    Require(_Strxfrm_nid_postfix(buffer, buffer + 3, source, source + 5, nullptr) == 5);
    for (int i = 0; i < 16; ++i) Require(buffer[i] == 0x5a);

    std::memset(buffer, 0x5a, sizeof(buffer));
    Require(_Strxfrm_nid_postfix(buffer, buffer, source, source + 5, nullptr) == 5);
    for (int i = 0; i < 16; ++i) Require(buffer[i] == 0x5a);

    std::memset(buffer, 0x5a, sizeof(buffer));
    Require(_Strxfrm_nid_postfix(buffer, buffer + 16, source, source, nullptr) == 0);
    for (int i = 0; i < 16; ++i) Require(buffer[i] == 0x5a);

    std::memset(buffer, 0x5a, sizeof(buffer));
    Require(_Strxfrm_nid_postfix(buffer, buffer, source, source, nullptr) == 0);
    for (int i = 0; i < 16; ++i) Require(buffer[i] == 0x5a);

    const char binary[] = {'\0', '\x80', '\xff', 'a'};
    std::memset(buffer, 0x5a, sizeof(buffer));
    Require(_Strxfrm_nid_postfix(buffer, buffer + 16, binary, binary + 4, nullptr) == 4);
    Require(std::memcmp(buffer, binary, 4) == 0);
}

static short Classify(int value) {
    short mask = 0;
    if (value < 32 || value == 127) mask |= 0x80;
    if (value == ' ') mask |= 0x04;
    if (value == '\t') mask |= 0x400;
    if (value >= '\t' && value <= '\r') mask |= 0x40;
    if (value >= 'A' && value <= 'Z') mask |= 0x02;
    if (value >= 'a' && value <= 'z') mask |= 0x10;
    if (value >= '0' && value <= '9') mask |= 0x20;
    if ((value >= '0' && value <= '9') || (value >= 'A' && value <= 'F') || (value >= 'a' && value <= 'f')) mask |= 0x01;
    if (value >= 33 && value <= 126 && (mask & 0x232) == 0) mask |= 0x08;
    return mask;
}

static void CheckCtype() {
    const Ctypevec vec = _Getctype_nid_postfix();
    Require(vec.table == _Getpctype_nid_postfix());
    Require(vec.deleteFlag == 0);
    Require(vec.table[-1] == 0);
    for (int value = 0; value < 256; ++value) Require(vec.table[value] == Classify(value));
    Require(vec.table['A'] == 0x03 && vec.table['a'] == 0x11);
    Require(vec.table['G'] == 0x02 && vec.table['g'] == 0x10);
    Require(vec.table['0'] == 0x21 && vec.table['9'] == 0x21);
    Require(vec.table[' '] == 0x04 && vec.table['\t'] == 0x4c0 && vec.table['\n'] == 0xc0);
    Require(vec.table['!'] == 0x08 && vec.table['~'] == 0x08);
    Require(vec.table[0] == 0x80 && vec.table[127] == 0x80 && vec.table[128] == 0 && vec.table[255] == 0);
    Require(_Getctype_nid_postfix().table == vec.table);
}

static void CheckCollvec() {
    const Collvec vec = _Getcoll_nid_postfix();
    Require(vec.handle == 0 && vec.page == 0);
}

static void CheckCvt() {
    const Cvtvec vec = _Getcvt_nid_postfix();
    Require(vec.page == 1);
    Require(vec.maxBytes == 1);
    for (const auto byte : vec.reserved) Require(byte == 0);

    unsigned char raw[sizeof(Cvtvec) + 8];
    std::memset(raw, 0x5a, sizeof(raw));
    const Cvtvec again = _Getcvt_nid_postfix();
    std::memcpy(raw, &again, sizeof(again));
    Require(std::memcmp(raw, &vec, sizeof(vec)) == 0);
    for (std::size_t i = sizeof(Cvtvec); i < sizeof(raw); ++i) Require(raw[i] == 0x5a);
}

static void CheckDateOrder() {
    Require(_Getdateorder_nid_postfix() == 2);
}

static void CheckHexFloatScaling() {
    const int savedRound = fegetround_nid_postfix();
    int& guestErrno = *__error_nid_postfix();
    const int savedErrno = guestErrno;
    char* end = nullptr;
    int err = -1;

    Require(fesetround_nid_postfix(0x400) == 0);
    Require(std::bit_cast<std::uint64_t>(_Stodx_nid_postfix("-0x1.8p-1074", &end, 0, &err)) == 0x8000000000000002ull && err == 0 && *end == '\0');
    Require(std::bit_cast<std::uint64_t>(_Stodx_nid_postfix("-0x1p-1075", &end, 0, &err)) == 0x8000000000000001ull && err == 0 && *end == '\0');
    Require(std::bit_cast<std::uint64_t>(_Stodx_nid_postfix("-0x1p-2000", &end, 0, &err)) == 0x8000000000000001ull && err == 0 && *end == '\0');
    Require(std::bit_cast<std::uint64_t>(_Stodx_nid_postfix("+0x1.8p-1074", &end, 0, &err)) == 0x0000000000000001ull && err == 0 && *end == '\0');
    Require(std::bit_cast<std::uint64_t>(_Stodx_nid_postfix("+0x1p-2000", &end, 0, &err)) == 0x0000000000000000ull && err == 0 && *end == '\0');
    Require(std::bit_cast<std::uint32_t>(_Stofx_nid_postfix("-0x1.8p-149", &end, 0, &err)) == 0x80000002u && err == 0 && *end == '\0');
    Require(std::bit_cast<std::uint32_t>(_Stofx_nid_postfix("-0x1p-200", &end, 0, &err)) == 0x80000001u && err == 0 && *end == '\0');

    Require(fesetround_nid_postfix(0x800) == 0);
    Require(std::bit_cast<std::uint64_t>(_Stodx_nid_postfix("-0x1.8p-1074", &end, 0, &err)) == 0x8000000000000001ull && err == 0 && *end == '\0');
    Require(std::bit_cast<std::uint64_t>(_Stodx_nid_postfix("-0x1p-1075", &end, 0, &err)) == 0x8000000000000000ull && err == 0 && *end == '\0');
    Require(std::bit_cast<std::uint64_t>(_Stodx_nid_postfix("+0x1p-2000", &end, 0, &err)) == 0x0000000000000001ull && err == 0 && *end == '\0');
    Require(std::bit_cast<std::uint32_t>(_Stofx_nid_postfix("-0x1.8p-149", &end, 0, &err)) == 0x80000001u && err == 0 && *end == '\0');
    Require(std::bit_cast<std::uint32_t>(_Stofx_nid_postfix("-0x1p-200", &end, 0, &err)) == 0x80000000u && err == 0 && *end == '\0');

    Require(fesetround_nid_postfix(0x000) == 0);
    guestErrno = 61;
    const double overflow = _Stodx_nid_postfix("0x1p1000", &end, 20, &err);
    Require(std::isinf(overflow) && !std::signbit(overflow) && err == 1 && guestErrno == 34 && *end == '\0');

    guestErrno = 61;
    const double underflow = _Stodx_nid_postfix("0x1p-1000", &end, -30, &err);
    Require(std::bit_cast<std::uint64_t>(underflow) == 0x0000000000000000ull && err == 1 && guestErrno == 34 && *end == '\0');

    guestErrno = 61;
    const double inRange = _Stodx_nid_postfix("0x1p10", &end, 2, &err);
    Require(inRange == 102400.0 && err == 0 && guestErrno == 61 && *end == '\0');

    guestErrno = savedErrno;
    Require(fesetround_nid_postfix(savedRound) == 0);
}

static void CheckGuardedPointers() {
    struct GuardedPages {
        unsigned char* base = nullptr;
        std::size_t pageSize = 4096;

        GuardedPages() {
#ifdef _WIN32
            SYSTEM_INFO info{};
            GetSystemInfo(&info);
            pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
            base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
            Require(base != nullptr);
            DWORD oldProtect = 0;
            Require(VirtualProtect(base + pageSize, pageSize, PAGE_READONLY, &oldProtect) != 0);
            Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
            const long size = sysconf(_SC_PAGESIZE);
            pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
            void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            Require(mapped != MAP_FAILED);
            base = static_cast<unsigned char*>(mapped);
            Require(mprotect(base + pageSize, pageSize, PROT_READ) == 0);
            Require(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0);
#endif
        }

        ~GuardedPages() {
            if (!base) return;
#ifdef _WIN32
            VirtualFree(base, 0, MEM_RELEASE);
#else
            munmap(base, pageSize * 3);
#endif
        }

        char* ReadOnly() const { return reinterpret_cast<char*>(base + pageSize); }
        char* Guard() const { return reinterpret_cast<char*>(base + pageSize * 2); }
    };

    const auto requireThrows = [](auto&& action) {
        bool threw = false;
        try {
            action();
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        Require(threw);
    };

    GuardedPages pages;
    const char valid[] = "abcd";
    char dest[8]{};

    errno = 61;
    requireThrows([&] { _Strcoll_nid_postfix(pages.Guard(), pages.Guard() + 4, valid, valid + 4, nullptr); });
    requireThrows([&] { _Strcoll_nid_postfix(valid, valid + 4, pages.Guard(), pages.Guard() + 4, nullptr); });
    requireThrows([&] { _Strcoll_nid_postfix(pages.Guard() - 2, pages.Guard() + 2, valid, valid + 4, nullptr); });
    requireThrows([&] { _Strcoll_nid_postfix(valid + 4, valid, valid, valid + 4, nullptr); });

    requireThrows([&] { _Strxfrm_nid_postfix(dest, dest + 8, pages.Guard(), pages.Guard() + 4, nullptr); });
    requireThrows([&] { _Strxfrm_nid_postfix(dest, dest + 8, pages.Guard() - 2, pages.Guard() + 2, nullptr); });
    requireThrows([&] { _Strxfrm_nid_postfix(pages.ReadOnly(), pages.ReadOnly() + 8, valid, valid + 4, nullptr); });
    requireThrows([&] { _Strxfrm_nid_postfix(pages.Guard(), pages.Guard() + 8, valid, valid + 4, nullptr); });
    requireThrows([&] { _Strxfrm_nid_postfix(dest + 8, dest, valid, valid + 4, nullptr); });
    requireThrows([&] { _Strxfrm_nid_postfix(dest, dest + 8, valid + 4, valid, nullptr); });
    Require(errno == 61);
}

int main() {
    CheckGuardedPointers();
    CheckCollation();
    CheckTransform();
    CheckCtype();
    CheckCollvec();
    CheckCvt();
    CheckDateOrder();
    CheckHexFloatScaling();
    return 0;
}
