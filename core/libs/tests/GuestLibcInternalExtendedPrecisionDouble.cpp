#include "prx/libSceLibcInternal/include/MathInternals.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#ifndef _WIN32
#include "prx/libc/include/GuestWriteWatch.hpp"
#endif
#include <array>
#include <cerrno>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

using Words = std::array<double, 4>;

constexpr double Sentinel = 99.0;
constexpr int GuestEdom = 33;

void Require(bool value, const char* message) {
    if (!value) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

template<typename TCall>
void RequireInvalid(TCall call, const char* message) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, message);
}

double Power(int exponent) {
    return std::ldexp(1.0, exponent);
}

bool Same(const Words& value, const Words& expected) {
    for (std::size_t index = 0; index < value.size(); ++index) {
        if (value[index] != expected[index] || std::signbit(value[index]) != std::signbit(expected[index])) return false;
    }
    return true;
}

Words Zeroes() {
    return Words{0.0, 0.0, 0.0, 0.0};
}

void CheckGetw() {
    const double parts[] = {5.0, 7.0, 11.0, 13.0};
    Require(_Xp_getw_nid_postfix(parts, 0) == 0.0, "_Xp_getw of no words is 0");
    Require(_Xp_getw_nid_postfix(parts, 1) == 5.0, "_Xp_getw of one word returns it");
    Require(_Xp_getw_nid_postfix(parts, 2) == 12.0, "_Xp_getw adds two words");
    Require(_Xp_getw_nid_postfix(parts, 3) == 23.0, "_Xp_getw adds three exact words");
    Require(_Xp_getw_nid_postfix(parts, 4) == 36.0, "_Xp_getw adds the fourth word to the third");
    const double zeroSecond[] = {5.0, 0.0, 11.0};
    Require(_Xp_getw_nid_postfix(zeroSecond, 3) == 5.0, "a zero second word ends the sum");
    const double carry[] = {Power(53), 1.0, 1.0, 2.0};
    Require(_Xp_getw_nid_postfix(carry, 3) == Power(53) + 2.0, "a second word lost in the first sum is folded with the third");
    Require(_Xp_getw_nid_postfix(carry, 4) == Power(53) + 4.0, "a second word lost in the first sum is folded with the third and fourth");
    RequireInvalid([&] { _Xp_getw_nid_postfix(parts, -1); }, "_Xp_getw rejects a negative count");
}

void CheckSetw() {
    const double value = 1.0 + Power(-26) + Power(-52);
    Words words{Sentinel, Sentinel, Sentinel, Sentinel};
    Require(_Xp_setw_nid_postfix(words.data(), 4, value) == words.data(), "_Xp_setw returns its array");
    Require(Same(words, Words{1.0, Power(-26), Power(-52), 0.0}), "_Xp_setw splits 53 bits into 26, 26 and 1");
    words = Words{Sentinel, Sentinel, Sentinel, Sentinel};
    _Xp_setw_nid_postfix(words.data(), 3, value);
    Require(Same(words, Words{1.0, Power(-26), Power(-52), Sentinel}), "_Xp_setw writes no terminator past three words");
    words = Words{Sentinel, Sentinel, Sentinel, Sentinel};
    _Xp_setw_nid_postfix(words.data(), 2, value);
    Require(Same(words, Words{1.0, Power(-26) + Power(-52), Sentinel, Sentinel}), "_Xp_setw with two words keeps the low 27 bits together");
    words = Words{Sentinel, Sentinel, Sentinel, Sentinel};
    _Xp_setw_nid_postfix(words.data(), 1, value);
    Require(Same(words, Words{value, Sentinel, Sentinel, Sentinel}), "_Xp_setw with one word stores the value");
    words = Words{Sentinel, Sentinel, Sentinel, Sentinel};
    _Xp_setw_nid_postfix(words.data(), 4, 1.5);
    Require(Same(words, Words{1.5, 0.0, 0.0, Sentinel}), "_Xp_setw ends a short value with zeroes");
    words = Words{Sentinel, Sentinel, Sentinel, Sentinel};
    _Xp_setw_nid_postfix(words.data(), 4, -0.0);
    Require(Same(words, Words{-0.0, Sentinel, Sentinel, Sentinel}), "_Xp_setw stores a zero alone");
    words = Words{Sentinel, Sentinel, Sentinel, Sentinel};
    _Xp_setw_nid_postfix(words.data(), 4, -std::numeric_limits<double>::infinity());
    Require(Same(words, Words{-std::numeric_limits<double>::infinity(), 0.0, Sentinel, Sentinel}), "_Xp_setw backs an infinity with a zero");
    words = Words{Sentinel, Sentinel, Sentinel, Sentinel};
    _Xp_setw_nid_postfix(words.data(), 0, 1.0);
    Require(Same(words, Words{Sentinel, Sentinel, Sentinel, Sentinel}), "_Xp_setw with no words writes nothing");
}

void CheckSetn() {
    Words words{Sentinel, Sentinel, Sentinel, Sentinel};
    _Xp_setn_nid_postfix(words.data(), 4, (std::int64_t{1} << 40) + 1);
    Require(Same(words, Words{Power(40), 1.0, 0.0, Sentinel}), "_Xp_setn splits a 41-bit integer");
    words = Words{Sentinel, Sentinel, Sentinel, Sentinel};
    _Xp_setn_nid_postfix(words.data(), 4, -123);
    Require(Same(words, Words{-123.0, 0.0, 0.0, Sentinel}), "_Xp_setn loads a small negative integer");
    words = Words{Sentinel, Sentinel, Sentinel, Sentinel};
    _Xp_setn_nid_postfix(words.data(), 4, (std::int64_t{1} << 53) + 1);
    Require(Same(words, Words{Power(53), 0.0, 0.0, Sentinel}), "_Xp_setn rounds an integer wider than a double first");
}

void CheckAddh() {
    Words words = Zeroes();
    _Xp_addh_nid_postfix(words.data(), 4, 1.0);
    Require(Same(words, Words{1.0, 0.0, 0.0, 0.0}), "_Xp_addh stores into an empty value");
    _Xp_addh_nid_postfix(words.data(), 4, Power(-30));
    Require(Same(words, Words{1.0, Power(-30), 0.0, 0.0}), "_Xp_addh appends a word 30 bits down");
    _Xp_addh_nid_postfix(words.data(), 4, Power(-30));
    Require(Same(words, Words{1.0, Power(-29), 0.0, 0.0}), "_Xp_addh adds into the matching word");
    _Xp_addh_nid_postfix(words.data(), 4, 0.0);
    Require(Same(words, Words{1.0, Power(-29), 0.0, 0.0}), "_Xp_addh of zero changes nothing");
    words = Words{1.0, Power(-26), 0.0, 0.0};
    _Xp_addh_nid_postfix(words.data(), 4, Power(-26));
    Require(Same(words, Words{1.0 + Power(-25), 0.0, 0.0, 0.0}), "_Xp_addh carries a word that grew into the one above");
    words = Words{1.0, 0.0, 0.0, 0.0};
    _Xp_addh_nid_postfix(words.data(), 4, 1.0);
    Require(Same(words, Words{2.0, 0.0, 0.0, 0.0}), "_Xp_addh adds equal leading words");
    words = Words{1.0, Power(-60), 0.0, Sentinel};
    _Xp_addh_nid_postfix(words.data(), 4, Power(-30));
    Require(Same(words, Words{1.0, Power(-30), Power(-60), 0.0}), "_Xp_addh inserts a word between larger and smaller ones");
    words = Words{1.0, Power(-30), 0.0, 0.0};
    _Xp_addh_nid_postfix(words.data(), 4, std::numeric_limits<double>::infinity());
    Require(words[0] == std::numeric_limits<double>::infinity() && words[1] == Power(-30), "_Xp_addh stores an infinity over a finite value");
    words = Words{std::numeric_limits<double>::infinity(), 0.0, 0.0, 0.0};
    _Xp_addh_nid_postfix(words.data(), 4, std::numeric_limits<double>::infinity());
    Require(words[0] == std::numeric_limits<double>::infinity(), "_Xp_addh keeps an infinity of the same sign");
    *__error_nid_postfix() = 0;
    words = Words{std::numeric_limits<double>::infinity(), Sentinel, 0.0, 0.0};
    _Xp_addh_nid_postfix(words.data(), 4, -std::numeric_limits<double>::infinity());
    Require(std::isnan(words[0]) && words[1] == 0.0, "_Xp_addh of opposite infinities is NaN");
    Require(*__error_nid_postfix() == GuestEdom, "_Xp_addh raises invalid for opposite infinities");
    words = Words{std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0, 0.0};
    _Xp_addh_nid_postfix(words.data(), 4, 1.0);
    Require(std::isnan(words[0]), "_Xp_addh leaves a NaN value alone");
    words = Words{1.0, 0.0, 0.0, 0.0};
    _Xp_addh_nid_postfix(words.data(), 0, 1.0);
    Require(Same(words, Words{1.0, 0.0, 0.0, 0.0}), "_Xp_addh with no words writes nothing");
}

void CheckMulh() {
    Words words{1.0, Power(-30), 0.0, 0.0};
    Require(_Xp_mulh_nid_postfix(words.data(), 4, 3.0) == words.data(), "_Xp_mulh returns its array");
    Require(Same(words, Words{3.0, 3.0 * Power(-30), 0.0, 0.0}), "_Xp_mulh multiplies every word");
    words = Words{3.0, 0.0, 0.0, 0.0};
    _Xp_mulh_nid_postfix(words.data(), 4, 1.0 + Power(-40));
    Require(Same(words, Words{3.0, 3.0 * Power(-40), 0.0, 0.0}), "_Xp_mulh splits a product wider than a word");
    words = Words{1.0, Power(-30), 0.0, 0.0};
    _Xp_mulh_nid_postfix(words.data(), 4, 0.0);
    Require(Same(words, Words{0.0, Power(-30), 0.0, 0.0}), "_Xp_mulh by zero rewrites only the leading word");
    words = Words{DBL_MAX, Sentinel, 0.0, 0.0};
    _Xp_mulh_nid_postfix(words.data(), 4, 2.0);
    Require(words[0] == std::numeric_limits<double>::infinity() && words[1] == 0.0, "_Xp_mulh stores an overflowing product with a zero backstop");
    words = Words{DBL_MAX, Sentinel, Sentinel, Sentinel};
    _Xp_mulh_nid_postfix(words.data(), 2, -2.0);
    Require(Same(words, Words{-std::numeric_limits<double>::infinity(), 0.0, Sentinel, Sentinel}), "_Xp_mulh with two words backs an overflow with a zero");
    words = Words{DBL_MAX, Sentinel, Sentinel, Sentinel};
    _Xp_mulh_nid_postfix(words.data(), 1, 2.0);
    Require(Same(words, Words{std::numeric_limits<double>::infinity(), Sentinel, Sentinel, Sentinel}), "_Xp_mulh with one word writes no backstop");
}

void CheckMovxAddxSubx() {
    const Words source{1.0, Power(-30), Power(-60), 0.0};
    Words words{Sentinel, Sentinel, Sentinel, Sentinel};
    Require(_Xp_movx_nid_postfix(words.data(), 3, source.data()) == words.data(), "_Xp_movx returns its array");
    Require(Same(words, Words{1.0, Power(-30), Power(-60), Sentinel}), "_Xp_movx copies n words");
    _Xp_movx_nid_postfix(words.data(), 0, nullptr);
    RequireInvalid([&] { _Xp_movx_nid_postfix(words.data(), -1, source.data()); }, "_Xp_movx rejects a negative count");
    const Words addend{Power(-30), Power(-60), 0.0, Sentinel};
    words = Words{1.0, 0.0, 0.0, 0.0};
    _Xp_addx_nid_postfix(words.data(), 4, addend.data(), 4);
    Require(Same(words, Words{1.0, Power(-30), Power(-60), 0.0}), "_Xp_addx adds words up to the terminator");
    words = Words{1.0, 0.0, 0.0, 0.0};
    _Xp_addx_nid_postfix(words.data(), 4, addend.data(), 1);
    Require(Same(words, Words{1.0, Power(-30), 0.0, 0.0}), "_Xp_addx adds at most m words");
    words = Words{1.0, Power(-30), Power(-60), 0.0};
    _Xp_subx_nid_postfix(words.data(), 4, addend.data(), 4);
    Require(Same(words, Words{1.0, 0.0, 0.0, 0.0}), "_Xp_subx removes the words it added");
}

void CheckLdexpx() {
    Words words{1.0, Power(-30), 0.0, 7.0};
    Require(_Xp_ldexpx_nid_postfix(words.data(), 4, 3) == words.data(), "_Xp_ldexpx returns its array");
    Require(Same(words, Words{8.0, Power(-27), 0.0, 7.0}), "_Xp_ldexpx scales up to the terminator");
    words = Words{1.0, Power(-30), 5.0, 0.0};
    _Xp_ldexpx_nid_postfix(words.data(), 2, -1);
    Require(Same(words, Words{0.5, Power(-31), 5.0, 0.0}), "_Xp_ldexpx scales at most n words");
}

void CheckMulx() {
    std::array<double, 8> scratch{};
    Words words{1.0, Power(-30), 0.0, 0.0};
    const Words factor{3.0, Power(-40), 0.0, 0.0};
    Require(_Xp_mulx_nid_postfix(words.data(), 4, factor.data(), 4, scratch.data()) == words.data(), "_Xp_mulx returns its array");
    Require(Same(words, Words{3.0, 3.0 * Power(-30) + Power(-40), Power(-70), 0.0}), "_Xp_mulx forms the exact product");
    scratch.fill(Sentinel);
    words = Words{1.0, Power(-30), 0.0, 0.0};
    const double single[] = {5.0};
    _Xp_mulx_nid_postfix(words.data(), 4, single, 1, scratch.data());
    Require(Same(words, Words{5.0, 5.0 * Power(-30), 0.0, 0.0}), "_Xp_mulx by one word is _Xp_mulh");
    Require(scratch[0] == Sentinel, "_Xp_mulx by one word needs no scratch");
    words = Words{1.0, Power(-30), 0.0, 0.0};
    _Xp_mulx_nid_postfix(words.data(), 4, factor.data(), 0, scratch.data());
    Require(Same(words, Words{1.0, Power(-30), 0.0, 0.0}), "_Xp_mulx by no words writes nothing");
    RequireInvalid([&] { _Xp_mulx_nid_postfix(words.data(), 4, factor.data(), -1, scratch.data()); }, "_Xp_mulx rejects a negative multiplier count");
    RequireInvalid([&] { _Xp_mulx_nid_postfix(words.data(), -1, factor.data(), 4, scratch.data()); }, "_Xp_mulx rejects a negative count");
}

void CheckInvx() {
    std::array<double, 16> scratch{};
    Words words{4.0, 0.0, 0.0, 0.0};
    Require(_Xp_invx_nid_postfix(words.data(), 4, scratch.data()) == words.data(), "_Xp_invx returns its array");
    Require(Same(words, Words{0.25, 0.0, 0.0, 0.0}), "_Xp_invx of 4 is 0.25");
    words = Words{3.0, 0.0, 0.0, 0.0};
    _Xp_invx_nid_postfix(words.data(), 4, scratch.data());
    Require(_Xp_getw_nid_postfix(words.data(), 4) == 1.0 / 3.0, "_Xp_invx of 3 rounds to the double nearest 1/3");
    Require(words[1] != 0.0 && words[2] != 0.0, "_Xp_invx of 3 carries more than a double's precision");
    _Xp_mulh_nid_postfix(words.data(), 4, 3.0);
    _Xp_addh_nid_postfix(words.data(), 4, -1.0);
    Require(std::fabs(_Xp_getw_nid_postfix(words.data(), 4)) < Power(-95), "_Xp_invx of 3 times 3 is 1 to beyond 95 bits");
    words = Words{0.0, 0.0, 0.0, 0.0};
    _Xp_invx_nid_postfix(words.data(), 4, scratch.data());
    Require(words[0] == std::numeric_limits<double>::infinity(), "_Xp_invx of zero is infinity");
    words = Words{-std::numeric_limits<double>::infinity(), 0.0, 0.0, 0.0};
    _Xp_invx_nid_postfix(words.data(), 4, scratch.data());
    Require(words[0] == 0.0 && !std::signbit(words[0]), "_Xp_invx of an infinity is +0");
    words = Words{std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0, 0.0};
    _Xp_invx_nid_postfix(words.data(), 4, scratch.data());
    Require(std::isnan(words[0]), "_Xp_invx of NaN is NaN");
    RequireInvalid([&] { _Xp_invx_nid_postfix(words.data(), -1, scratch.data()); }, "_Xp_invx rejects a negative count");
}

void CheckSqrtx() {
    std::array<double, 16> scratch{};
    Words words{4.0, 0.0, 0.0, 0.0};
    Require(_Xp_sqrtx_nid_postfix(words.data(), 4, scratch.data()) == words.data(), "_Xp_sqrtx returns its array");
    Require(Same(words, Words{2.0, 0.0, 0.0, 0.0}), "_Xp_sqrtx of 4 is 2");
    words = Words{2.0, 0.0, 0.0, 0.0};
    _Xp_sqrtx_nid_postfix(words.data(), 4, scratch.data());
    Require(_Xp_getw_nid_postfix(words.data(), 4) == std::sqrt(2.0), "_Xp_sqrtx of 2 rounds to the correctly rounded square root");
    Words square = words;
    std::array<double, 8> temp{};
    _Xp_mulx_nid_postfix(square.data(), 4, words.data(), 4, temp.data());
    _Xp_addh_nid_postfix(square.data(), 4, -2.0);
    Require(std::fabs(_Xp_getw_nid_postfix(square.data(), 4)) < Power(-95), "_Xp_sqrtx of 2 squared is 2 to beyond 95 bits");
    words = Words{-0.0, 0.0, 0.0, 0.0};
    _Xp_sqrtx_nid_postfix(words.data(), 4, scratch.data());
    Require(words[0] == 0.0 && std::signbit(words[0]), "_Xp_sqrtx keeps -0");
    *__error_nid_postfix() = 0;
    words = Words{-1.0, 0.0, 0.0, 0.0};
    _Xp_sqrtx_nid_postfix(words.data(), 4, scratch.data());
    Require(std::isnan(words[0]), "_Xp_sqrtx of a negative value is NaN");
    Require(*__error_nid_postfix() == GuestEdom, "_Xp_sqrtx raises invalid for a negative value");
    words = Words{std::numeric_limits<double>::infinity(), 0.0, 0.0, 0.0};
    _Xp_sqrtx_nid_postfix(words.data(), 4, scratch.data());
    Require(words[0] == std::numeric_limits<double>::infinity(), "_Xp_sqrtx of infinity is infinity");
    RequireInvalid([&] { _Xp_sqrtx_nid_postfix(words.data(), -1, scratch.data()); }, "_Xp_sqrtx rejects a negative count");
}

class ReadOnlyPage {
public:
    explicit ReadOnlyPage(const Words& words) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        page = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(page != nullptr, "allocate a page");
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        Require(pageSize > 0, "query the page size");
        size = static_cast<std::size_t>(pageSize);
        page = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(page != MAP_FAILED, "allocate a page");
#endif
        *static_cast<Words*>(page) = words;
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(page, size, PAGE_READONLY, &previous) != 0, "protect a page");
#else
        Require(mprotect(page, size, PROT_READ) == 0, "protect a page");
#endif
    }
    ReadOnlyPage(const ReadOnlyPage&) = delete;
    ReadOnlyPage& operator=(const ReadOnlyPage&) = delete;
    ~ReadOnlyPage() {
#ifdef _WIN32
        VirtualFree(page, 0, MEM_RELEASE);
#else
        munmap(page, size);
#endif
    }
    double* Data() const { return static_cast<double*>(page); }
    const Words& Value() const { return *static_cast<const Words*>(page); }
    std::size_t Size() const { return size; }

private:
    void* page = nullptr;
    std::size_t size = 0;
};

class WritablePage {
public:
    explicit WritablePage(const Words& words) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        page = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(page != nullptr, "allocate a writable page");
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        Require(pageSize > 0, "query the page size");
        size = static_cast<std::size_t>(pageSize);
        page = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(page != MAP_FAILED, "allocate a writable page");
#endif
        *static_cast<Words*>(page) = words;
    }
    WritablePage(const WritablePage&) = delete;
    WritablePage& operator=(const WritablePage&) = delete;
    ~WritablePage() {
#ifdef _WIN32
        VirtualFree(page, 0, MEM_RELEASE);
#else
        munmap(page, size);
#endif
    }
    double* Data() const { return static_cast<double*>(page); }
    const Words& Value() const { return *static_cast<const Words*>(page); }
    std::size_t Size() const { return size; }

private:
    void* page = nullptr;
    std::size_t size = 0;
};

std::uintptr_t g_hostWriteAddr = 0;
std::size_t g_hostWriteBytes = 0;
std::size_t g_hostWriteHits = 0;
std::size_t g_hostWriteTotal = 0;

void HostWriteHook(std::uintptr_t address, std::size_t bytes) {
    ++g_hostWriteTotal;
    if (address == g_hostWriteAddr && bytes == g_hostWriteBytes) ++g_hostWriteHits;
    errno = EIO;
}

template<typename TCall>
void RequireUnsafeRejected(TCall call, const char* message) {
    *__error_nid_postfix() = 71;
    RequireInvalid(call, message);
    Require(*__error_nid_postfix() == 71, message);
}

void CheckGuestPointers() {
    auto* unmapped = reinterpret_cast<double*>(std::uintptr_t{0x10});
    const Words value{1.0, Power(-30), 0.0, 0.0};
    Words words = value;
    std::array<double, 16> scratch{};
    RequireUnsafeRejected([&] { _Xp_getw_nid_postfix(unmapped, 4); }, "_Xp_getw rejects unmapped words");
    RequireUnsafeRejected([&] { _Xp_setw_nid_postfix(unmapped, 4, 1.0); }, "_Xp_setw rejects unmapped words");
    RequireUnsafeRejected([&] { _Xp_setn_nid_postfix(unmapped, 4, 3); }, "_Xp_setn rejects unmapped words");
    RequireUnsafeRejected([&] { _Xp_addh_nid_postfix(unmapped, 4, 1.0); }, "_Xp_addh rejects unmapped words");
    RequireUnsafeRejected([&] { _Xp_mulh_nid_postfix(unmapped, 4, 3.0); }, "_Xp_mulh rejects unmapped words");
    RequireUnsafeRejected([&] { _Xp_ldexpx_nid_postfix(unmapped, 4, 1); }, "_Xp_ldexpx rejects unmapped words");
    RequireUnsafeRejected([&] { _Xp_movx_nid_postfix(unmapped, 4, value.data()); }, "_Xp_movx rejects an unmapped destination");
    RequireUnsafeRejected([&] { _Xp_movx_nid_postfix(words.data(), 4, unmapped); }, "_Xp_movx rejects an unmapped source");
    RequireUnsafeRejected([&] { _Xp_addx_nid_postfix(words.data(), 4, unmapped, 4); }, "_Xp_addx rejects unmapped addend words");
    RequireUnsafeRejected([&] { _Xp_subx_nid_postfix(unmapped, 4, value.data(), 4); }, "_Xp_subx rejects unmapped words");
    RequireUnsafeRejected([&] { _Xp_mulx_nid_postfix(words.data(), 4, unmapped, 4, scratch.data()); }, "_Xp_mulx rejects unmapped factor words");
    RequireUnsafeRejected([&] { _Xp_mulx_nid_postfix(words.data(), 4, value.data(), 4, unmapped); }, "_Xp_mulx rejects unmapped scratch words");
    RequireUnsafeRejected([&] { _Xp_invx_nid_postfix(unmapped, 4, scratch.data()); }, "_Xp_invx rejects unmapped words");
    RequireUnsafeRejected([&] { _Xp_invx_nid_postfix(words.data(), 4, unmapped); }, "_Xp_invx rejects unmapped scratch words");
    RequireUnsafeRejected([&] { _Xp_sqrtx_nid_postfix(words.data(), 4, unmapped); }, "_Xp_sqrtx rejects unmapped scratch words");
    Require(Same(words, value), "rejected calls leave the words alone");

    const double single[] = {5.0};
    _Xp_mulx_nid_postfix(words.data(), 4, single, 1, unmapped);
    Require(Same(words, Words{5.0, 5.0 * Power(-30), 0.0, 0.0}), "_Xp_mulx by one word reads no scratch");
    words = Zeroes();
    _Xp_invx_nid_postfix(words.data(), 4, unmapped);
    Require(words[0] == std::numeric_limits<double>::infinity(), "_Xp_invx of zero reads no scratch");
    words = Words{std::numeric_limits<double>::infinity(), 0.0, 0.0, 0.0};
    _Xp_sqrtx_nid_postfix(words.data(), 4, unmapped);
    Require(words[0] == std::numeric_limits<double>::infinity(), "_Xp_sqrtx of infinity reads no scratch");
    _Xp_addh_nid_postfix(unmapped, 0, 1.0);
    _Xp_mulh_nid_postfix(unmapped, 0, 1.0);
    _Xp_setw_nid_postfix(unmapped, 0, 1.0);
    Require(_Xp_getw_nid_postfix(unmapped, 0) == 0.0, "no words reads nothing");

    const ReadOnlyPage page(Words{std::numeric_limits<double>::infinity(), Sentinel, 0.0, 0.0});
    g_hostWriteAddr = reinterpret_cast<std::uintptr_t>(page.Data());
    g_hostWriteBytes = sizeof(Words);
    g_hostWriteHits = 0;
    g_hostWriteTotal = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
    Require(_Xp_getw_nid_postfix(page.Data(), 4) == std::numeric_limits<double>::infinity(), "_Xp_getw reads read-only words");
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(g_hostWriteTotal == 0, "_Xp_getw opens no HostWrite guard for read-only words");
    g_hostWriteHits = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
    RequireUnsafeRejected([&] { _Xp_addh_nid_postfix(page.Data(), 4, -std::numeric_limits<double>::infinity()); },
        "_Xp_addh rejects read-only words before raising invalid");
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(g_hostWriteHits == 1 && errno == 71, "_Xp_addh guards read-only write check with HostWrite and preserves errno");
    RequireUnsafeRejected([&] { _Xp_ldexpx_nid_postfix(page.Data(), 4, 1); }, "_Xp_ldexpx rejects read-only words");
    Require(page.Value()[1] == Sentinel, "rejected calls leave read-only words alone");

    WritablePage writable(Words{1.0, 0.0, 0.0, 0.0});
    g_hostWriteAddr = reinterpret_cast<std::uintptr_t>(writable.Data());
    g_hostWriteBytes = sizeof(Words);
    g_hostWriteHits = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
    errno = EINVAL;
    _Xp_addh_nid_postfix(writable.Data(), 4, 2.0);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(errno == EINVAL && g_hostWriteHits == 2 && Same(writable.Value(), Words{3.0, 0.0, 0.0, 0.0}),
        "_Xp_addh guards writable words with HostWrite and preserves errno");

#ifndef _WIN32
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(writable.Data(), writable.Size());
        if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(writable.Data()), writable.Size())) {
            const auto ignore = [](void*, std::uintptr_t, std::uintptr_t) {};
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(writable.Data()), writable.Size(), ignore, nullptr);
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(writable.Data()), writable.Size(), ignore, nullptr);
            _Xp_addh_nid_postfix(writable.Data(), 4, 4.0);
            Require(Same(writable.Value(), Words{7.0, 0.0, 0.0, 0.0}), "_Xp_addh writes through a write-watched page");
        }
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(writable.Data(), writable.Size());
    }
#endif
}

void CheckAliasedWords() {
    Words words{1.0, Power(-30), Power(-60), 0.0};
    _Xp_subx_nid_postfix(words.data(), 4, words.data(), 4);
    Require(Same(words, Words{Power(-30), 0.0, 0.0, 0.0}), "_Xp_subx reads aliased words as they change");
    std::array<double, 5> shifted{1.0, Power(-30), Power(-60), 0.0, 0.0};
    _Xp_addx_nid_postfix(shifted.data(), 4, shifted.data() + 1, 4);
    Require(shifted[0] == 1.0 && shifted[1] == Power(-29) && shifted[2] == Power(-59) && shifted[3] == 0.0, "_Xp_addx reads overlapping words as they change");
}

}

int main() {
    CheckGetw();
    CheckSetw();
    CheckSetn();
    CheckAddh();
    CheckMulh();
    CheckMovxAddxSubx();
    CheckLdexpx();
    CheckMulx();
    CheckInvx();
    CheckSqrtx();
    CheckAliasedWords();
    CheckGuestPointers();
    return 0;
}
