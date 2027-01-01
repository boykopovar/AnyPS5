#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <bit>
#include <cerrno>
#include <cfenv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <xmmintrin.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int RangeError = 34;
constexpr int DomainError = 33;
constexpr int InvalidArgument = 22;
constexpr short Denormal = -2;
constexpr short Finite = -1;
constexpr short Zero = 0;
constexpr short Infinite = 1;
constexpr short NotANumber = 2;
constexpr int FloatingExceptions = FE_INVALID | FE_DIVBYZERO | FE_OVERFLOW | FE_UNDERFLOW | FE_INEXACT;

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "Dinkumware internals: %s\n", message);
        std::exit(1);
    }
}

template<typename TValue>
struct ReadOnlyScalar {
    void* page = nullptr;
    std::size_t bytes = 0;

    explicit ReadOnlyScalar(TValue initial) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        bytes = info.dwPageSize;
        page = VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(page != nullptr, "VirtualAlloc failed");
        std::memcpy(page, &initial, sizeof(initial));
        DWORD previous = 0;
        Require(VirtualProtect(page, bytes, PAGE_READONLY, &previous) != 0, "VirtualProtect failed");
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        Require(pageSize > 0, "sysconf(_SC_PAGESIZE) failed");
        bytes = static_cast<std::size_t>(pageSize);
        page = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(page != MAP_FAILED, "mmap failed");
        std::memcpy(page, &initial, sizeof(initial));
        Require(mprotect(page, bytes, PROT_READ) == 0, "mprotect failed");
#endif
    }

    ~ReadOnlyScalar() {
        if (!page) return;
#ifdef _WIN32
        VirtualFree(page, 0, MEM_RELEASE);
#else
        munmap(page, bytes);
#endif
    }

    TValue* Data() const { return static_cast<TValue*>(page); }
};

void CheckStod(const char* text, std::int64_t pten, double expected, long consumed, int error, const char* message) {
    *__error_nid_postfix() = 0;
    char* end = nullptr;
    const double value = _Stod_nid_postfix(text, &end, pten);
    const bool same = std::isnan(expected) ? std::isnan(value) : value == expected && std::signbit(value) == std::signbit(expected);
    Require(same && end - text == consumed && *__error_nid_postfix() == error, message);
}

template<typename TFloat>
void CheckHexRange(TFloat (APS5_VABI *parse)(const char*, char**, std::int64_t, int*), TFloat (APS5_VABI *simple)(const char*, char**, std::int64_t), const char* overflow, const char* underflow) {
    for (const bool negative : {false, true}) for (const bool overflows : {false, true}) for (const int saved : {7, RangeError}) {
        const std::string text = std::string(negative ? " \t-" : "+") + (overflows ? overflow : underflow) + "tail";
        const auto matches = [&](TFloat value) {
            return (overflows ? std::isinf(value) : value == 0) && std::signbit(value) == negative;
        };
        char* end = nullptr;
        int error = 123;
        *__error_nid_postfix() = saved;
        const auto value = parse(text.c_str(), &end, 0, &error);
        Require(matches(value) && end == text.c_str() + text.size() - 4 && error == 0 && *__error_nid_postfix() == saved, "unscaled hexadecimal range result preserves errno and clears error");
        end = nullptr;
        *__error_nid_postfix() = saved;
        const auto plain = simple(text.c_str(), &end, 0);
        Require(matches(plain) && end == text.c_str() + text.size() - 4 && *__error_nid_postfix() == saved, "unscaled hexadecimal range wrapper preserves errno");
    }
}

void TestDecimalFloat() {
    const auto saved = _mm_getcsr();
    struct Example {
        const char* text;
        int consumed;
        std::uint32_t bits[4];
        unsigned flags;
    };
    const Example examples[] = {
        {"1e-40", 5, {0x116c3, 0x116c1, 0x116ca, 0x116c1}, 0x32},
        {"  -1.5tail", 6, {0xbfc00000, 0xbfbfffff, 0xbfc00000, 0xbfbfffff}, 0x20},
        {"0.999999999999999", 17, {0x3f800000, 0x3f7fffff, 0x3f800000, 0x3f7fffff}, 0x20},
        {"-1.000049948", 12, {0xbf8001a3, 0xbf8001a3, 0xbf8001a4, 0xbf8001a3}, 0x20},
        {"1e-46", 5, {0, 0, 9, 0}, 0x32},
        {"1e39", 4, {0x7f800000, 0x7f7fffff, 0x7f800000, 0x7f7fffff}, 0x28},
    };
    for (const auto& example : examples) {
        for (unsigned mode = 0; mode < 4; ++mode) {
            _mm_setcsr(0x1f80 | (mode << 13));
            char* end = nullptr;
            int error = -1;
            *__error_nid_postfix() = 97;
            const auto bits = std::bit_cast<std::uint32_t>(_Stofx_nid_postfix(example.text, &end, 0, &error));
            const auto flags = _mm_getcsr() & 0x3f;
            const bool rangeLost = bits == 0 || bits == 0x7f800000;
            Require(bits == example.bits[mode], "decimal _Stofx follows the selected rounding mode");
            Require(flags == example.flags, "decimal _Stofx status flags");
            Require(end == example.text + example.consumed, "decimal _Stofx end pointer");
            Require(error == (rangeLost ? 1 : 0) && *__error_nid_postfix() == (rangeLost ? RangeError : 97), "decimal _Stofx range reporting");
        }
    }
    _mm_setcsr(0x1f80);
    Require(std::bit_cast<std::uint32_t>(_Stof_nid_postfix("1e-34", nullptr, -6)) == 0x116c3, "_Stof applies the external decimal scale");
    Require(std::bit_cast<std::uint32_t>(_WStof_nid_postfix(u"1e-34", nullptr, -6)) == 0x116c3, "_WStof applies the external decimal scale");
    const char16_t* below = u"100000004.499!";
    char16_t* end = nullptr;
    *__error_nid_postfix() = 25;
    Require(std::bit_cast<std::uint32_t>(_WStof_nid_postfix(below, &end, 0)) == 0x4cbebc20, "_WStof keeps a tail below half");
    Require(end == below + 13 && *__error_nid_postfix() == 25, "_WStof consumes the entire tail and keeps errno");
    Require(std::bit_cast<std::uint32_t>(_WStof_nid_postfix(u"100000004.500", nullptr, 0)) == 0x4cbebc21, "_WStof rounds half up");
    Require(std::bit_cast<std::uint32_t>(_WStof_nid_postfix(u"-100000004.499", nullptr, 0)) == 0xccbebc20, "_WStof rounds a magnitude");
    Require(std::bit_cast<std::uint32_t>(_WStof_nid_postfix(u"10000000449e-2", nullptr, 0)) == 0x4cbebc20, "_WStof keeps the first discarded integer digit");
    Require(std::bit_cast<std::uint32_t>(_WStof_nid_postfix(u"10000000451", nullptr, -2)) == 0x4cbebc21, "_WStof rounds before scaling");
    Require(std::bit_cast<std::uint32_t>(_Stof_nid_postfix("100000004.001", nullptr, 0)) == 0x4cbebc21, "_Stof still rounds a nonzero tail up");
    _mm_setcsr(saved);
}

void TestDecimalScaleLimits() {
    struct Case {
        const char* text;
        std::int64_t scale;
        std::uint32_t bits;
        unsigned flags;
    };
    constexpr Case cases[] = {
        {"1e999999999", -999999999, 0x3f800000, 0},
        {"1e-999999999", 999999999, 0x3f800000, 0},
        {"1e1000000000", -1000000000, 0, 0x32},
        {"1e-1000000000", 1000000000, 0x7f800000, 0x28},
        {"1e1", INT64_MAX, 0, 0x32},
        {"1e-1", INT64_MIN, 0x7f800000, 0x28}
    };
    const auto saved = _mm_getcsr();
    for (const auto& item : cases) {
        _mm_setcsr(0x1f80);
        char* end = nullptr;
        int error = -1;
        *__error_nid_postfix() = 97;
        const auto actual = std::bit_cast<std::uint32_t>(_Stofx_nid_postfix(item.text, &end, item.scale, &error));
        const auto flags = _mm_getcsr() & 0x3f;
        Require(actual == item.bits && flags == item.flags, "_Stofx decimal scale limits");
        Require(end == item.text + std::strlen(item.text), "_Stofx consumes the complete exponent");
        const bool range = item.flags != 0;
        Require(error == (range ? 1 : 0) && *__error_nid_postfix() == (range ? RangeError : 97), "_Stofx scale limit range reporting");
    }
    _mm_setcsr(saved);
}

void TestScaledHexFloat() {
    const auto saved = _mm_getcsr();
    const char* text = "0xffp0!";
    char* end = nullptr;
    int error = 19;
    *__error_nid_postfix() = 37;
    _mm_setcsr(0x3f80);
    const auto bits = std::bit_cast<std::uint32_t>(_Stofx_nid_postfix(text, &end, -1, &error));
    Require(bits == 0x41cbffff && (_mm_getcsr() & 0x3f) == 0x20, "_Stofx applies a decimal scale to the hexadecimal coefficient");
    Require(end == text + 6 && error == 0 && *__error_nid_postfix() == 37, "_Stofx scaled hexadecimal outputs");
    const auto negative = _Stofx_nid_postfix("-0x1.0p34", nullptr, 99, &error);
    Require(std::bit_cast<std::uint32_t>(negative) == 0xff800000 && error == 0 && *__error_nid_postfix() == 37, "_Stofx applies the sign after both scales");
    _mm_setcsr(0x5f80);
    Require(std::bit_cast<std::uint32_t>(_Stof_nid_postfix("0x1p0", nullptr, -90)) == 3, "_Stof retains the rounded subnormal");
    Require(std::bit_cast<std::uint32_t>(_WStof_nid_postfix(u"0x1p0", nullptr, -44)) == 16, "_WStof scales a hexadecimal coefficient");
    _mm_setcsr(saved);
}

void TestHexRange() {
    std::fenv_t saved;
    Require(std::fegetenv(&saved) == 0 && std::fesetround(FE_TONEAREST) == 0, "save hexadecimal range test environment");
    CheckHexRange(_Stofx_nid_postfix, _Stof_nid_postfix, "0X1p128", "0X1p-150");
    CheckHexRange(_Stodx_nid_postfix, _Stod_nid_postfix, "0x1p1024", "0x1p-1075");
    CheckHexRange(_Stodx_nid_postfix, _Stod_nid_postfix, "0x1.00000000000001p1024", "0x1.00000000000001p-1075");
    CheckHexRange(_Stoldx_nid_postfix, _Stold_nid_postfix, "0x1p16384", "0x1p-16446");
    Require(std::fesetenv(&saved) == 0, "restore hexadecimal range test environment");
}

template<typename TFloat>
void CheckUnscaledHexadecimal(TFloat (APS5_VABI *parse)(const char*, char**, std::int64_t, int*), const char* text, TFloat expected, int expectedFlags) {
    *__error_nid_postfix() = 7;
    std::feclearexcept(FE_ALL_EXCEPT);
    std::feraiseexcept(FE_DIVBYZERO);
    const unsigned control = _mm_getcsr() & ~0x3fu;
    unsigned short rounding;
    asm volatile("fnstcw %0" : "=m"(rounding));
    int error = 123;
    char* end = nullptr;
    const auto value = parse(text, &end, 0, &error);
    const int flags = std::fetestexcept(FloatingExceptions);
    unsigned short after;
    asm volatile("fnstcw %0" : "=m"(after));
    constexpr std::size_t Bytes = std::numeric_limits<TFloat>::digits == 64 ? 10 : sizeof(TFloat);
    Require(std::memcmp(&value, &expected, Bytes) == 0, "unscaled hexadecimal value bits");
    Require(end == text + std::strlen(text) - 4 && error == 0 && *__error_nid_postfix() == 7, "unscaled hexadecimal end and errors");
    Require(flags == (FE_DIVBYZERO | expectedFlags), "unscaled hexadecimal floating flags");
    Require((_mm_getcsr() & ~0x3fu) == control && after == rounding, "unscaled hexadecimal preserves floating controls");
}

void TestUnscaledHexadecimal() {
    GuestFloatingPointEnvironment saved;
    Require(fegetenv_nid_postfix(&saved) == 0, "save unscaled hexadecimal test environment");
    for (const unsigned flushing : {0u, 0x40u, 0x8000u, 0x8040u}) {
        for (unsigned rounding = 0; rounding < 4u; ++rounding) {
            for (unsigned sse = 0; sse < 4u; ++sse) {
                const auto x87 = static_cast<unsigned short>(0x37fu | (rounding << 10u));
                asm volatile("fnclex\n\tfldcw %0" : : "m"(x87));
                _mm_setcsr(0x1f80u | (sse << 13u) | flushing);
                CheckUnscaledHexadecimal(_Stofx_nid_postfix, "0x1.0000011p0tail", sse == 2u ? 0x1.000002p0f : 1.0f, FE_INEXACT);
                CheckUnscaledHexadecimal(_Stofx_nid_postfix, "0x1.0000018p0tail", 0x1.000002p0f, 0);
                CheckUnscaledHexadecimal(_Stodx_nid_postfix, "0x1.00000000000008p0tail", 0x1.0000000000001p0, 0);
                CheckUnscaledHexadecimal(_Stodx_nid_postfix, "0x1.00000000000007p0tail", 1.0, 0);
                CheckUnscaledHexadecimal(_Stoldx_nid_postfix, "0x1.00000000000000011p0tail", rounding == 2u || rounding == 0u ? 0x1.0000000000000002p0L : 1.0L, FE_INEXACT);
                CheckUnscaledHexadecimal(_Stoldx_nid_postfix, "0x1.000000000000000100001p0tail", rounding == 2u ? 0x1.0000000000000002p0L : 1.0L, FE_INEXACT);
                const bool up = rounding == 2u;
                CheckUnscaledHexadecimal(_Stofx_nid_postfix, "-0x1p-150tail", up ? -std::numeric_limits<float>::denorm_min() : -0.0f, 0);
                CheckUnscaledHexadecimal(_Stodx_nid_postfix, "-0x1p-1075tail", up ? -std::numeric_limits<double>::denorm_min() : -0.0, 0);
                CheckUnscaledHexadecimal(_Stoldx_nid_postfix, "-0x1p-16446tail", up ? -std::numeric_limits<long double>::denorm_min() : -0.0L, 0);
                CheckUnscaledHexadecimal(_Stofx_nid_postfix, "0x1p128tail", std::numeric_limits<float>::infinity(), 0);
                CheckUnscaledHexadecimal(_Stodx_nid_postfix, "0x1p1024tail", std::numeric_limits<double>::infinity(), 0);
                CheckUnscaledHexadecimal(_Stoldx_nid_postfix, "0x1p16384tail", std::numeric_limits<long double>::infinity(), 0);
                CheckUnscaledHexadecimal(_Stodx_nid_postfix, " \t-0X0001.800000p+2tail", -6.0, 0);
                CheckUnscaledHexadecimal(_Stodx_nid_postfix, "0x100000000000000000000000000000000p-128tail", 1.0, 0);
                CheckUnscaledHexadecimal(_Stodx_nid_postfix, "-0x0p999999999999999999999999999999tail", -0.0, 0);
            }
        }
    }
    asm volatile("fldenv %0" : : "m"(saved) : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)");
    _mm_setcsr(saved.mxcsr);
}

void TestLongDoubleHexadecimalPrecision() {
    constexpr long double Expected[3][4]{
        {0x91a2b40000000000p+17L, 0x91a2b30000000000p+17L, 0x91a2b60000000000p+17L, 0x91a2b30000000000p+17L},
        {0x91a2b3c4d5e6f800p+17L, 0x91a2b3c4d5e6f000p+17L, 0x91a2b3c4d5e6f800p+17L, 0x91a2b3c4d5e6f000p+17L},
        {0x91a2b3c4d5e6f789p+17L, 0x91a2b3c4d5e6f789p+17L, 0x91a2b3c4d5e6f78ap+17L, 0x91a2b3c4d5e6f789p+17L}
    };
    const struct { const char* text; long double expected[3][4]; int flags[3]; } limbCases[]{
        {"-0xea74e640d964730d42e210c725d6d1d20d18364f9a40.437efcca2p100tail", {
            {-0xea74e60000000000p+212L, -0xea74e60000000000p+212L, -0xea74e80000000000p+212L, -0xea74e60000000000p+212L},
            {-0xea74e640d9647000p+212L, -0xea74e640d9647000p+212L, -0xea74e640d9647800p+212L, -0xea74e640d9647000p+212L},
            {-0xea74e640d964730dp+212L, -0xea74e640d964730dp+212L, -0xea74e640d964730ep+212L, -0xea74e640d964730dp+212L}
        }, {FE_INEXACT, FE_INEXACT, FE_INEXACT}},
        {"0x1fffffffffffffffffffffp0tail", {
            {0x8000000000000000p+22L, 0xffffff0000000000p+21L, 0x8000020000000000p+22L, 0xffffff0000000000p+21L},
            {0x8000000000000000p+22L, 0x8000000000000000p+22L, 0x8000000000000000p+22L, 0x8000000000000000p+22L},
            {0x8000000000000000p+22L, 0x8000000000000000p+22L, 0x8000000000000000p+22L, 0x8000000000000000p+22L}
        }, {FE_INEXACT, 0, 0}},
        {"+0xe.926f9e67ffffffffffffff8p128tail", {
            {0xe926fa0000000000p+68L, 0xe926f90000000000p+68L, 0xe926fc0000000000p+68L, 0xe926f90000000000p+68L},
            {0xe926f9e680000000p+68L, 0xe926f9e67ffff800p+68L, 0xe926f9e680000800p+68L, 0xe926f9e67ffff800p+68L},
            {0xe926f9e680000000p+68L, 0xe926f9e680000000p+68L, 0xe926f9e680000000p+68L, 0xe926f9e680000000p+68L}
        }, {FE_INEXACT, FE_INEXACT, 0}},
    };
    GuestFloatingPointEnvironment saved;
    Require(fegetenv_nid_postfix(&saved) == 0, "save hexadecimal precision environment");
    unsigned index = 0;
    for (const unsigned precision : {0u, 0x200u, 0x300u}) {
        for (unsigned rounding = 0; rounding != 4; ++rounding) {
            for (unsigned sse = 0; sse != 4; ++sse) {
                for (const unsigned flushing : {0u, 0x40u, 0x8000u, 0x8040u}) {
                    const auto control = static_cast<unsigned short>(0x7fu | precision | (rounding << 10u));
                    asm volatile("fnclex\n\tfldcw %0" : : "m"(control));
                    _mm_setcsr(0x1f80u | (sse << 13u) | flushing);
                    CheckUnscaledHexadecimal(_Stoldx_nid_postfix, "0x1.000001p0tail", 0x1.000001p0L, 0);
                    CheckUnscaledHexadecimal(_Stoldx_nid_postfix, "0x123456789abcdef123456p0tail", Expected[index][rounding], FE_INEXACT);
                    for (const auto& item : limbCases) CheckUnscaledHexadecimal(_Stoldx_nid_postfix, item.text, item.expected[index][rounding], item.flags[index]);
                }
            }
        }
        ++index;
    }
    asm volatile("fldenv %0" : : "m"(saved) : "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)");
    _mm_setcsr(saved.mxcsr);
}

void CheckExp(double x, double y, short offset, double expected, short expectedKind, int expectedErrno, int expectedFlags, const char* message) {
    errno = 0;
    std::feclearexcept(FE_ALL_EXCEPT);
    double result = x;
    const short kind = _Exp_nid_postfix(&result, y, offset);
    const bool same = std::isnan(expected) ? std::isnan(result) : result == expected && std::signbit(result) == std::signbit(expected);
    Require(kind == expectedKind && same && errno == expectedErrno && (std::fetestexcept(FloatingExceptions) & FloatingExceptions) == expectedFlags, message);
}

void CheckFExp(float x, float y, short offset, float expected, short expectedKind, int expectedErrno, int expectedFlags, const char* message) {
    errno = 0;
    std::feclearexcept(FE_ALL_EXCEPT);
    float result = x;
    const short kind = _FExp_nid_postfix(&result, y, offset);
    const bool same = std::isnan(expected) ? std::isnan(result) : result == expected && std::signbit(result) == std::signbit(expected);
    Require(kind == expectedKind && same && errno == expectedErrno && (std::fetestexcept(FloatingExceptions) & FloatingExceptions) == expectedFlags, message);
}

void TestStod() {
    CheckStod("1.5", 0, 1.5, 3, 0, "unscaled decimal");
    CheckStod("1.5", 1, 15.0, 3, 0, "decimal scaled up");
    CheckStod("12", -2, 0.12, 2, 0, "decimal scaled down");
    CheckStod("  -2.25e3xyz", 300, -0x1.a3f7f806a8135p+1007, 9, 0, "the scale is applied before rounding");
    CheckStod("1e-400", 300, 1e-100, 6, 0, "an underflowing text scaled back into range");
    CheckStod("1e-400", 0, 0.0, 6, RangeError, "an unscaled underflow");
    CheckStod("1e300", 100, HUGE_VAL, 5, RangeError, "a scale that overflows");
    CheckStod("1e300", 8, 1e308, 5, 0, "a scale up to the largest decades");
    CheckStod("5e-324", -1, 0.0, 6, RangeError, "a scale that underflows to zero");
    CheckStod("1", 2147483647, HUGE_VAL, 1, RangeError, "the largest scale");
    CheckStod("5", std::int64_t{1} << 40, HUGE_VAL, 1, RangeError, "a scale above 32 bits");
    CheckStod("1e400", -100, 1e300, 5, 0, "an overflowing text scaled back into range");
    CheckStod("0.01e41", -2, 1e37, 7, 0, "a negative scale from leading fraction zeros");
    CheckStod("1e-2147483648", -1, 0.0, 13, RangeError, "the smallest exponent and scale");
    CheckStod("-0", 5, -0.0, 2, 0, "negative zero keeps its sign");
    CheckStod("infinity", 3, HUGE_VAL, 8, 0, "infinity is not scaled");
    CheckStod("nan", 3, NAN, 3, 0, "NaN is not scaled");
    CheckStod("1e", 2, 100.0, 1, 0, "an exponent marker without digits");
    CheckStod(".5", 2, 50.0, 2, 0, "a fraction without integer digits");
    CheckStod("0.3", -1, 0.03, 3, 0, "0.3 scaled down rounds as 0.03");
    CheckStod("123456789012345678901234567890", -20, 1234567890.1234567, 30, 0, "a long digit string");
    CheckStod("abc", 4, 0.0, 0, 0, "no number");
    CheckStod("0x1.8p0", 0, 1.5, 7, 0, "unscaled hexadecimal");
}

template<typename TFloat>
void CheckNoConversion(TFloat (APS5_VABI *parse)(const char*, char**, std::int64_t, int*)) {
    const struct { const char* text; bool negative; } cases[]{
        {"", false}, {" ", false}, {"z", false}, {"+", false}, {"+z", false},
        {"-", true}, {"-z", true}, {" \t-.", true}, {"-i", false}, {"-n", false},
        {"-+1", true}, {"--1", true}, {"- 5", true}, {"\t-.", true}
    };
    for (const auto& test : cases) {
        for (const std::int64_t scale : {std::int64_t{0}, std::int64_t{-10}, std::int64_t{10}, std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::max()}) {
            for (const int saved : {0, RangeError, 97}) for (const bool nullEnd : {false, true}) for (const bool nullError : {false, true}) {
                char* end = nullptr;
                int error = 123;
                *__error_nid_postfix() = saved;
                const TFloat value = parse(test.text, nullEnd ? nullptr : &end, scale, nullError ? nullptr : &error);
                Require(value == 0 && std::signbit(value) == test.negative, "no-conversion zero sign");
                Require((nullEnd || end == test.text) && error == (nullError ? 123 : 0) && *__error_nid_postfix() == saved, "no-conversion end and errors");
            }
        }
    }
}

void TestStoll() {
    char* end = nullptr;
    *__error_nid_postfix() = 0;
    Require(_Stoll_nid_postfix("-0x1F", &end, 0) == -31 && std::strcmp(end, "") == 0, "_Stoll base detection");
    Require(_Stoll_nid_postfix("+42abc", &end, 10) == 42 && std::strcmp(end, "abc") == 0, "_Stoll stops at the first non-digit");
    Require(_Stoll_nid_postfix("  z", &end, 36) == 35, "_Stoll base 36");
    Require(*__error_nid_postfix() == 0, "_Stoll set errno without an overflow");
    Require(_Stoll_nid_postfix("9223372036854775808", &end, 10) == 9223372036854775807ll && *__error_nid_postfix() == RangeError, "_Stoll saturates");
}

void TestArithmetic() {
    Require(_Divide_nid_postfix(3.0, 2.0) == 1.5, "_Divide quotient");
    Require(std::isinf(_Divide_nid_postfix(1.0, 0.0)) && !std::signbit(_Divide_nid_postfix(1.0, 0.0)), "_Divide positive infinity");
    Require(std::isinf(_Divide_nid_postfix(-1.0, 0.0)) && std::signbit(_Divide_nid_postfix(-1.0, 0.0)), "_Divide negative infinity");
    Require(std::isnan(_Divide_nid_postfix(0.0, 0.0)), "_Divide invalid");
    Require(_Divide_nid_postfix(-0.0, 2.0) == 0.0 && std::signbit(_Divide_nid_postfix(-0.0, 2.0)), "_Divide signed zero");
    Require(_Divide_nid_postfix(1.0, INFINITY) == 0.0 && !std::signbit(_Divide_nid_postfix(1.0, INFINITY)), "_Divide finite by infinity");
    Require(std::isnan(_Divide_nid_postfix(INFINITY, INFINITY)), "_Divide infinity by infinity");
    Require(_Recip_nid_postfix(4.0) == 0.25, "_Recip quotient");
    Require(_Recip_nid_postfix(-4.0) == -0.25, "_Recip negative quotient");
    Require(std::isinf(_Recip_nid_postfix(-0.0)) && std::signbit(_Recip_nid_postfix(-0.0)), "_Recip signed infinity");
    Require(_Recip_nid_postfix(INFINITY) == 0.0 && !std::signbit(_Recip_nid_postfix(INFINITY)), "_Recip infinity");
    Require(std::isnan(_Recip_nid_postfix(NAN)), "_Recip NaN");
    Require(_FDivide_nid_postfix(3.0f, 2.0f) == 1.5f, "_FDivide quotient");
    Require(std::isinf(_FDivide_nid_postfix(-1.0f, 0.0f)) && std::signbit(_FDivide_nid_postfix(-1.0f, 0.0f)), "_FDivide negative infinity");
    Require(std::isnan(_FDivide_nid_postfix(0.0f, 0.0f)), "_FDivide invalid");
    Require(_FDivide_nid_postfix(-0.0f, 2.0f) == 0.0f && std::signbit(_FDivide_nid_postfix(-0.0f, 2.0f)), "_FDivide signed zero");
    Require(_FRecip_nid_postfix(4.0f) == 0.25f, "_FRecip quotient");
    Require(_FRecip_nid_postfix(-4.0f) == -0.25f, "_FRecip negative quotient");
    Require(std::isinf(_FRecip_nid_postfix(-0.0f)) && std::signbit(_FRecip_nid_postfix(-0.0f)), "_FRecip signed infinity");
    Require(_FRecip_nid_postfix(INFINITY) == 0.0f && !std::signbit(_FRecip_nid_postfix(INFINITY)), "_FRecip infinity");
    Require(std::isnan(_FRecip_nid_postfix(NAN)), "_FRecip NaN");
}

void TestFloatErrors() {
    char* end = nullptr;
    int error = 99;
    *__error_nid_postfix() = 0;
    Require(_Stodx_nid_postfix("1.5", &end, 2, &error) == 150.0 && error == 0 && *__error_nid_postfix() == 0, "_Stodx in range");
    error = 99;
    Require(std::isinf(_Stodx_nid_postfix("1e400", &end, 0, &error)) && error == 1 && *__error_nid_postfix() == RangeError, "_Stodx overflow");
    error = 99;
    *__error_nid_postfix() = 0;
    Require(_Stodx_nid_postfix("1e-400", &end, 2, &error) == 0.0 && error == 1 && *__error_nid_postfix() == RangeError, "_Stodx underflow");
    error = 99;
    *__error_nid_postfix() = 7;
    Require(_Stodx_nid_postfix("1e-400", &end, 300, &error) == 1e-100 && error == 0 && *__error_nid_postfix() == 7, "_Stodx rescued by its scale");
    error = 99;
    *__error_nid_postfix() = RangeError;
    Require(_Stodx_nid_postfix("2.5", &end, 1, &error) == 25.0 && error == 0 && *__error_nid_postfix() == RangeError, "_Stodx kept a preset errno");
    error = 99;
    *__error_nid_postfix() = 0;
    Require(std::isinf(_Stofx_nid_postfix("1e39", &end, 0, &error)) && error == 1 && *__error_nid_postfix() == RangeError, "_Stofx overflow");
    error = 99;
    *__error_nid_postfix() = 0;
    Require(_Stofx_nid_postfix("2.5e-1", &end, 3, &error) == 250.0f && error == 0 && *__error_nid_postfix() == 0, "_Stofx scaled");
    error = 99;
    *__error_nid_postfix() = 0;
    Require(_Stofx_nid_postfix("1e39", &end, -1, &error) == 1e38f && error == 0 && *__error_nid_postfix() == 0, "_Stofx overflow scaled back into range");
    error = 99;
    Require(_Stodx_nid_postfix("1e400", &end, -100, &error) == 1e300 && error == 0 && *__error_nid_postfix() == 0, "_Stodx overflow scaled back into range");
    error = 99;
    *__error_nid_postfix() = 0;
    Require(_Stoldx_nid_postfix("1e400", &end, 0, &error) == 1e400L && error == 0 && *__error_nid_postfix() == 0, "_Stoldx uses the extended range");
    error = 99;
    *__error_nid_postfix() = 0;
    Require(_Stodx_nid_postfix("1e-310", &end, 0, &error) == 1e-310 && error == 0 && *__error_nid_postfix() == 0 && end[0] == '\0', "_Stodx subnormal");
    error = 99;
    Require(_Stodx_nid_postfix("1e-300", &end, -10, &error) == 1e-310 && error == 0 && *__error_nid_postfix() == 0, "_Stodx scaled into the subnormal range");
    error = 99;
    *__error_nid_postfix() = 7;
    Require(_Stodx_nid_postfix("1e-310", &end, 0, &error) == 1e-310 && error == 0 && *__error_nid_postfix() == 7, "_Stodx subnormal kept a preset errno");
    error = 99;
    *__error_nid_postfix() = 0;
    Require(_Stodx_nid_postfix("2e-324", &end, 0, &error) == 0.0 && error == 1 && *__error_nid_postfix() == RangeError, "_Stodx below the smallest subnormal");
    error = 99;
    *__error_nid_postfix() = 0;
    Require(_Stofx_nid_postfix("1e-45", &end, 0, &error) == 0x1p-149f && error == 0 && *__error_nid_postfix() == 0 && end[0] == '\0', "_Stofx inexact subnormal");
    error = 99;
    Require(_Stofx_nid_postfix("1e-35", &end, -10, &error) == 0x1p-149f && error == 0 && *__error_nid_postfix() == 0, "_Stofx scaled into the subnormal range");
    error = 99;
    *__error_nid_postfix() = 7;
    const float subnormal = _Stofx_nid_postfix("1e-40", &end, 0, &error);
    Require(subnormal > 0x1p-134f && subnormal < 0x1p-132f && error == 0 && *__error_nid_postfix() == 7, "_Stofx subnormal kept a preset errno");
    error = 99;
    *__error_nid_postfix() = 0;
    Require(_Stofx_nid_postfix("1e-46", &end, 0, &error) == 0.0f && error == 1 && *__error_nid_postfix() == RangeError, "_Stofx underflow");
    error = 99;
    *__error_nid_postfix() = 0;
    Require(_Stofx_nid_postfix("1.17549435e-38", &end, 0, &error) == 0x1p-126f && error == 0 && *__error_nid_postfix() == 0, "_Stofx smallest normal");
    error = 99;
    Require(_Stoldx_nid_postfix("1e-4940", &end, 0, &error) == 1e-4940L && error == 0 && *__error_nid_postfix() == 0, "_Stoldx subnormal");
    error = 99;
    Require(_Stoldx_nid_postfix("1e-4930", &end, -10, &error) == 1e-4940L && error == 0 && *__error_nid_postfix() == 0, "_Stoldx scaled into the subnormal range");
    error = 99;
    Require(_Stoldx_nid_postfix("1e-5000", &end, 0, &error) == 0.0L && error == 1 && *__error_nid_postfix() == RangeError, "_Stoldx underflow");
    Require(_Stof_nid_postfix("1.5", &end, 1) == 15.0f, "_Stof");
    Require(_Stold_nid_postfix("1.5", &end, -1) == 0.15L, "_Stold");
    error = 99;
    Require(std::isnan(_Stodx_nid_postfix("nan", &end, 2, &error)) && error == 0 && end[0] == '\0', "_Stodx NaN");
}

template<typename TFloat>
void CheckScaledHexadecimal(TFloat (APS5_VABI *parse)(const char*, char**, std::int64_t, int*), const char* text, std::int64_t pten, TFloat expected, long consumed, bool rangeLost) {
    constexpr std::size_t Bytes = std::numeric_limits<TFloat>::digits == 64 ? 10 : sizeof(TFloat);
    for (const bool nullError : {false, true}) {
        *__error_nid_postfix() = 97;
        int error = 123;
        char* end = nullptr;
        const TFloat value = parse(text, &end, pten, nullError ? nullptr : &error);
        if (std::memcmp(&value, &expected, Bytes) != 0 || end - text != consumed || error != (nullError ? 123 : rangeLost ? 1 : 0) || *__error_nid_postfix() != (rangeLost ? RangeError : 97)) {
            std::fprintf(stderr, "Dinkumware internals: scaled hexadecimal %s with scale %lld\n", text, static_cast<long long>(pten));
            std::exit(1);
        }
    }
}

void TestScaledHexadecimal() {
    static const char* const Texts[9] = {"0x3", "0x1.8p+2rest", "-0x3", "0x0", "-0x0", "0x1p-149", "0x1p-1074", "0x1p+1023", "0x1.fffffffffffffp1023"};
    static const long Consumed[9] = {3, 8, 4, 3, 4, 8, 9, 9, 22};
    static const std::int64_t Scales[7] = {-400, -30, -1, 1, 10, 30, 400};
    static const float Float[9][7] = {
        {0.0f, 0x1.e6c72p-99f, 0x1.333334p-2f, 0x1.ep4f, 0x1.bf08ecp34f, 0x1.2eec2ep101f, HUGE_VALF},
        {0.0f, 0x1.e6c72p-98f, 0x1.333334p-1f, 0x1.ep5f, 0x1.bf08ecp35f, 0x1.2eec2ep102f, HUGE_VALF},
        {-0.0f, -0x1.e6c72p-99f, -0x1.333334p-2f, -0x1.ep4f, -0x1.bf08ecp34f, -0x1.2eec2ep101f, -HUGE_VALF},
        {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
        {-0.0f, -0.0f, -0.0f, -0.0f, -0.0f, -0.0f, -0.0f},
        {0.0f, 0.0f, 0.0f, 0x1.4p-146f, 0x1.2a05f2p-116f, 0x1.93e594p-50f, HUGE_VALF},
        {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, HUGE_VALF},
        {0.0f, HUGE_VALF, HUGE_VALF, HUGE_VALF, HUGE_VALF, HUGE_VALF, HUGE_VALF},
        {0.0f, HUGE_VALF, HUGE_VALF, HUGE_VALF, HUGE_VALF, HUGE_VALF, HUGE_VALF},
    };
    static const double Double[9][7] = {
        {0.0, 0x1.e6c71fe61a3efp-99, 0x1.3333333333333p-2, 0x1.ep4, 0x1.bf08ebp34, 0x1.2eec2eb3869afp101, HUGE_VAL},
        {0.0, 0x1.e6c71fe61a3efp-98, 0x1.3333333333333p-1, 0x1.ep5, 0x1.bf08ebp35, 0x1.2eec2eb3869afp102, HUGE_VAL},
        {-0.0, -0x1.e6c71fe61a3efp-99, -0x1.3333333333333p-2, -0x1.ep4, -0x1.bf08ebp34, -0x1.2eec2eb3869afp101, -HUGE_VAL},
        {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
        {-0.0, -0.0, -0.0, -0.0, -0.0, -0.0, -0.0},
        {0.0, 0x1.4484bfeebc2ap-249, 0x1.999999999999ap-153, 0x1.4p-146, 0x1.2a05f2p-116, 0x1.93e5939a08ceap-50, HUGE_VAL},
        {0.0, 0.0, 0.0, 0xap-1074, 0x2540be400p-1074, 0x1.93e5939a08ceap-975, HUGE_VAL},
        {0.0, 0x1.4484bfeebc2ap923, 0x1.999999999999ap1019, HUGE_VAL, HUGE_VAL, HUGE_VAL, HUGE_VAL},
        {0.0, 0x1.4484bfeebc29fp924, 0x1.9999999999999p1020, HUGE_VAL, HUGE_VAL, HUGE_VAL, HUGE_VAL},
    };
    static const long double LongDouble[9][7] = {
        {0xe0fdbd0badae7877p-1391L, 0xf3638ff30d1f7a4ap-162L, 0x999999999999999ap-65L, 0xf000000000000000p-59L, 0xdf84758000000000p-29L, 0x97761759c34d7b27p38L, 0xa3d8afd698b7fb6cp1267L},
        {0xe0fdbd0badae7877p-1390L, 0xf3638ff30d1f7a4ap-161L, 0x999999999999999ap-64L, 0xf000000000000000p-58L, 0xdf84758000000000p-28L, 0x97761759c34d7b27p39L, 0xa3d8afd698b7fb6cp1268L},
        {-0xe0fdbd0badae7877p-1391L, -0xf3638ff30d1f7a4ap-162L, -0x999999999999999ap-65L, -0xf000000000000000p-59L, -0xdf84758000000000p-29L, -0x97761759c34d7b27p38L, -0xa3d8afd698b7fb6cp1267L},
        {0.0L, 0.0L, 0.0L, 0.0L, 0.0L, 0.0L, 0.0L},
        {-0.0L, -0.0L, -0.0L, -0.0L, -0.0L, -0.0L, -0.0L},
        {0x95fe7e07c91efafap-1541L, 0xa2425ff75e14fc32p-312L, 0xcccccccccccccccdp-216L, 0xa000000000000000p-209L, 0x9502f90000000000p-179L, 0xc9f2c9cd04674edfp-113L, 0xda763fc8cb9ff9e6p1116L},
        {0x95fe7e07c91efafap-2466L, 0xa2425ff75e14fc32p-1237L, 0xcccccccccccccccdp-1141L, 0xa000000000000000p-1134L, 0x9502f90000000000p-1104L, 0xc9f2c9cd04674edfp-1038L, 0xda763fc8cb9ff9e6p191L},
        {0x95fe7e07c91efafap-369L, 0xa2425ff75e14fc32p860L, 0xcccccccccccccccdp956L, 0xa000000000000000p963L, 0x9502f90000000000p993L, 0xc9f2c9cd04674edfp1059L, 0xda763fc8cb9ff9e6p2288L},
        {0x95fe7e07c91ef64ap-368L, 0xa2425ff75e14f720p861L, 0xccccccccccccc666p957L, 0x9ffffffffffffb00p964L, 0x9502f8fffffffb58p994L, 0xc9f2c9cd0467488fp1060L, 0xda763fc8cb9ff312p2289L},
    };
    for (int index = 0; index < 9; ++index) for (int column = 0; column < 7; ++column) {
        const bool rangeLost = (column == 0 || column == 6) && index != 3 && index != 4;
        CheckScaledHexadecimal(_Stofx_nid_postfix, Texts[index], Scales[column], Float[index][column], Consumed[index], rangeLost);
        CheckScaledHexadecimal(_Stodx_nid_postfix, Texts[index], Scales[column], Double[index][column], Consumed[index], rangeLost);
        CheckScaledHexadecimal(_Stoldx_nid_postfix, Texts[index], Scales[column], LongDouble[index][column], Consumed[index], false);
    }
    CheckScaledHexadecimal(_Stodx_nid_postfix, "0x1p-1075", 1, 0x5p-1074, 9, false);
    CheckScaledHexadecimal(_Stodx_nid_postfix, "-0x1p-1075", 1, -0x5p-1074, 10, false);
    CheckScaledHexadecimal(_Stodx_nid_postfix, "0x1p0", 30, 1e30, 5, false);
    CheckScaledHexadecimal(_Stodx_nid_postfix, "0x1p0", -30, 1e-30, 5, false);
    CheckScaledHexadecimal(_Stodx_nid_postfix, "0x1p-1022", 400, HUGE_VAL, 9, true);
    CheckScaledHexadecimal(_Stodx_nid_postfix, "0x1p1024", -1, 0x1.999999999999ap1020, 8, false);
    CheckScaledHexadecimal(_Stodx_nid_postfix, " \t-0X0001.800000p+2tail", 1, -60.0, 19, false);
    CheckScaledHexadecimal(_Stodx_nid_postfix, "0x0.3p0", 1, 1.875, 7, false);
    CheckScaledHexadecimal(_Stofx_nid_postfix, "-0x0.3p0", 1, -1.875f, 8, false);
    CheckScaledHexadecimal(_Stoldx_nid_postfix, "0x0.3p0", -1, 0x999999999999999ap-69L, 7, false);
    CheckScaledHexadecimal(_Stodx_nid_postfix, "0x.p1", 5, 0.0, 1, false);
    CheckScaledHexadecimal(_Stodx_nid_postfix, "-0xg", -5, -0.0, 2, false);
    CheckScaledHexadecimal(_Stodx_nid_postfix, "0x1p0", std::numeric_limits<std::int64_t>::max(), HUGE_VAL, 5, true);
    CheckScaledHexadecimal(_Stodx_nid_postfix, "-0x1p0", std::numeric_limits<std::int64_t>::min(), -0.0, 6, true);
    CheckScaledHexadecimal(_Stofx_nid_postfix, "0x1p999999999999999999999", std::numeric_limits<std::int64_t>::min(), 0.0f, 25, true);
    CheckScaledHexadecimal(_Stofx_nid_postfix, "0x1p-999999999999999999999", std::numeric_limits<std::int64_t>::max(), HUGE_VALF, 26, true);
    CheckScaledHexadecimal(_Stofx_nid_postfix, "0x1p999999999999999999999", 1, HUGE_VALF, 25, false);
    CheckScaledHexadecimal(_Stodx_nid_postfix, "0x1p9223372036854775807", 1, HUGE_VAL, 23, false);
    CheckScaledHexadecimal(_Stoldx_nid_postfix, "0x1p9223372036854775807", 1, HUGE_VALL, 23, false);
    CheckScaledHexadecimal(_Stofx_nid_postfix, "-0x1p-999999999999999999999", 1, -0.0f, 27, false);
    CheckScaledHexadecimal(_Stodx_nid_postfix, "-0x1p-9223372036854775808", 1, -0.0, 25, false);
    CheckScaledHexadecimal(_Stoldx_nid_postfix, "-0x1p-9223372036854775808", 1, -0.0L, 25, false);
    CheckScaledHexadecimal(_Stodx_nid_postfix, "0x1p-9223372036854775808", -320, 0.0, 24, false);
    CheckScaledHexadecimal(_Stofx_nid_postfix, "0x1p-9223372036854775808", -40, 0.0f, 24, false);
    {
        const std::string fraction = "0x1." + std::string(4096, '0') + "1p9223372036854775807";
        CheckScaledHexadecimal(_Stodx_nid_postfix, fraction.c_str(), -1, HUGE_VAL, static_cast<long>(fraction.size()), false);
        const std::string integer = "0x1" + std::string(4096, '0') + "p-9223372036854775808";
        CheckScaledHexadecimal(_Stodx_nid_postfix, integer.c_str(), 1, 0.0, static_cast<long>(integer.size()), false);
    }
    CheckScaledHexadecimal(_Stofx_nid_postfix, "0xC000.p-455g", 36, 0.0f, 12, false);
    CheckScaledHexadecimal(_Stofx_nid_postfix, "0x1p455", -45, HUGE_VALF, 7, false);
    CheckScaledHexadecimal(_Stofx_nid_postfix, "0x1p4", -40, 0x116c3p-145f, 5, false);
    CheckScaledHexadecimal(_Stodx_nid_postfix, "0x1p10", -320, 0x7e8p-1064, 6, false);
    CheckScaledHexadecimal(_Stoldx_nid_postfix, "0x1p70", -4940, 0x663278e62p-16375L, 6, false);
    CheckStod("0x3", -1, 0x1.3333333333333p-2, 3, 0, "scaled hexadecimal through _Stod");
    CheckStod("0x1p-1074", 400, HUGE_VAL, 9, RangeError, "scaled hexadecimal range loss through _Stod");
}

void TestScaledNan() {
    struct Case { const char* text; std::size_t consumed; };
    const Case cases[] = {{"nan", 3}, {"  -NaNtail", 6}, {"-nan(0x123)", 11}, {"nan(a_b9)", 9}, {"nan()", 5}, {"nan(abc", 3}, {"nan(1.0)", 3}, {"nan(a b)", 3}, {"nan((a))", 3}, {"\t+NAN(Az_0)", 11}};
    std::fenv_t saved;
    Require(std::feholdexcept(&saved) == 0, "save scaled NaN environment");
    const auto check = [&]<typename TFloat>(auto parse, auto alias) {
        const TFloat expected = std::numeric_limits<TFloat>::quiet_NaN();
        constexpr std::size_t bytes = sizeof(TFloat) == 16 ? 10 : sizeof(TFloat);
        for (const auto& entry : cases) for (const auto power : {std::numeric_limits<std::int64_t>::min(), std::int64_t{-400}, std::int64_t{-1}, std::int64_t{0}, std::int64_t{1}, std::int64_t{400}, std::numeric_limits<std::int64_t>::max()}) {
            for (const int rounding : {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO}) for (const int sticky : {0, FE_DIVBYZERO | FE_INEXACT, FE_INVALID}) for (unsigned pointers = 0; pointers != 4; ++pointers) {
                Require(std::fesetround(rounding) == 0, "select scaled NaN rounding");
                std::feclearexcept(FE_ALL_EXCEPT);
                if (sticky != 0) std::feraiseexcept(sticky);
                *__error_nid_postfix() = 97;
                int error = 123;
                char* end = nullptr;
                const TFloat value = parse(entry.text, (pointers & 1u) != 0 ? nullptr : &end, power, (pointers & 2u) != 0 ? nullptr : &error);
                const int raised = std::fetestexcept(FloatingExceptions);
                Require(std::memcmp(&value, &expected, bytes) == 0, "scaled NaN value bits");
                Require((pointers & 1u) != 0 || end == entry.text + entry.consumed, "scaled NaN consumed subject");
                Require((pointers & 2u) != 0 || error == 0, "scaled NaN error output");
                Require(*__error_nid_postfix() == 97 && raised == sticky && std::fegetround() == rounding, "scaled NaN preserves errno and floating environment");
                std::feclearexcept(FE_ALL_EXCEPT);
                if (sticky != 0) std::feraiseexcept(sticky);
                const TFloat other = alias(entry.text, &end, power);
                const int aliasRaised = std::fetestexcept(FloatingExceptions);
                Require(std::memcmp(&other, &expected, bytes) == 0 && end == entry.text + entry.consumed && *__error_nid_postfix() == 97 && aliasRaised == sticky, "scaled NaN alias");
            }
        }
    };
    check.operator()<float>(_Stofx_nid_postfix, _Stof_nid_postfix);
    check.operator()<double>(_Stodx_nid_postfix, _Stod_nid_postfix);
    check.operator()<long double>(_Stoldx_nid_postfix, _Stold_nid_postfix);
    Require(std::fesetenv(&saved) == 0, "restore scaled NaN environment");
}

void TestRejectedSign() {
    const auto signedBase = [](auto parse, const char* text) {
        char* end = nullptr;
        *__error_nid_postfix() = 19;
        Require(parse(text, &end, 1) == 0 && end == text && *__error_nid_postfix() == 19, "signed conversion rejects the sign before the base");
    };
    const auto extended = [](auto parse, const char* text) {
        for (const int base : {0, 10, 37}) {
            char* end = nullptr;
            int error = 77;
            *__error_nid_postfix() = 19;
            Require(parse(text, &end, base, &error) == 0 && end == text, "rejected sign leaves the end at the start");
            Require(error == 77 && *__error_nid_postfix() == 19, "rejected sign preserves both errors");
        }
    };
    for (const char* text : {"--7", "++7", " \t+-4", " -+3", "+ 1", "-\t9", "+\n1", "-\v2", "+\f3", "-\r4"}) {
        signedBase(strtol_nid_postfix, text);
        signedBase(strtoll_nid_postfix, text);
        extended(_Stolx_nid_postfix, text);
        extended(_Stollx_nid_postfix, text);
    }
    const char* lone = "-";
    char* end = nullptr;
    int error = 77;
    *__error_nid_postfix() = 19;
    Require(_Stollx_nid_postfix(lone, &end, 10, &error) == 0 && end == lone && error == 0, "a lone sign clears the error output");
    Require(strtol_nid_postfix(lone, &end, -1) == 0 && end == lone && *__error_nid_postfix() == InvalidArgument, "a lone sign reaches the base check");
    const char* repeated = "++1";
    error = 77;
    Require(_Stoulx_nid_postfix(repeated, &end, 10, &error) == 0 && end == repeated && error == 0, "unsigned parsing still clears the error");
}

void TestIntegerErrors() {
    char* end = nullptr;
    int error = 99;
    *__error_nid_postfix() = 5;
    Require(_Stollx_nid_postfix("123", &end, 0, &error) == 123 && error == 0 && *__error_nid_postfix() == 5, "_Stollx in range");
    Require(_Stollx_nid_postfix("9223372036854775808", &end, 10, &error) == 9223372036854775807ll && error == RangeError && *__error_nid_postfix() == RangeError, "_Stollx overflow");
    *__error_nid_postfix() = 5;
    const char* text = " 12";
    for (int base : {1, -1, 37}) {
        error = 99;
        Require(_Stollx_nid_postfix(text, &end, base, &error) == 0 && error == InvalidArgument && end == text && *__error_nid_postfix() == 5, "_Stollx invalid base");
        error = 99;
        Require(_Stolx_nid_postfix(text, &end, base, &error) == 0 && error == InvalidArgument && end == text && *__error_nid_postfix() == 5, "_Stolx invalid base");
    }
    Require(_Stoll_nid_postfix(text, &end, 1) == 0 && end == text && *__error_nid_postfix() == 5, "_Stoll invalid base");
    error = 99;
    *__error_nid_postfix() = 0;
    Require(_Stolx_nid_postfix("9223372036854775808", &end, 0, &error) == 9223372036854775807ll && error == RangeError && *__error_nid_postfix() == 0, "_Stolx overflow inside the unsigned range");
    Require(_Stolx_nid_postfix("-18446744073709551615", &end, 10, &error) == (-9223372036854775807ll - 1) && error == RangeError && *__error_nid_postfix() == 0, "_Stolx negative overflow inside the unsigned range");
    Require(_Stolx_nid_postfix("18446744073709551616", &end, 10, &error) == 9223372036854775807ll && error == RangeError && *__error_nid_postfix() == RangeError, "_Stolx overflow past the unsigned range");
    error = 99;
    *__error_nid_postfix() = 0;
    Require(_Stoulx_nid_postfix("-1", &end, 0, &error) == 18446744073709551615ull && error == 0, "_Stoulx wraps a negative value");
    Require(_Stoullx_nid_postfix("-18446744073709551615", &end, 10, &error) == 1 && error == 0 && *__error_nid_postfix() == 0, "_Stoullx wraps a negated maximum");
    Require(_Stoullx_nid_postfix("18446744073709551616", &end, 10, &error) == 18446744073709551615ull && error == RangeError && *__error_nid_postfix() == RangeError, "_Stoullx overflow");
    const struct {
        const char* text;
        int base;
        unsigned long long value;
        std::size_t consumed;
        int error;
    } unsignedCases[] = {
        {"-18446744073709551616!", 10, UINT64_MAX, 21, RangeError},
        {"18446744073709551616!", 10, UINT64_MAX, 20, RangeError},
        {"-0x10000000000000000!", 0, UINT64_MAX, 20, RangeError},
        {"-0x10000000000000000!", 16, UINT64_MAX, 20, RangeError},
        {"-18446744073709551615!", 10, 1, 21, 0},
        {"42!", 10, 42, 2, 0},
        {"", 10, 0, 0, 0},
        {" \t-!", 10, 0, 0, 0}
    };
    const auto checkUnsigned = [&](auto parse) {
        for (const auto& test : unsignedCases) {
            for (const int saved : {0, 5, RangeError}) {
                const int expectedError = test.error != 0 ? test.error : saved;
                char* parsedEnd = nullptr;
                int parseError = 99;
                *__error_nid_postfix() = saved;
                Require(parse(test.text, &parsedEnd, test.base, &parseError) == test.value, "unsigned integer value before sign on overflow");
                Require(parsedEnd == test.text + test.consumed, "unsigned integer end pointer");
                Require(parseError == test.error, "unsigned integer error output reports only this parse");
                Require(*__error_nid_postfix() == expectedError, "unsigned integer errno preserves incoming errors on success");
                *__error_nid_postfix() = saved;
                Require(parse(test.text, nullptr, test.base, nullptr) == test.value && *__error_nid_postfix() == expectedError, "unsigned integer null outputs preserve value and errno");
            }
        }
    };
    checkUnsigned(_Stoulx_nid_postfix);
    checkUnsigned(_Stoullx_nid_postfix);
}

void TestIntegerOutputsUnmapped() {
    const auto throws = [](auto call) {
        try {
            call();
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    auto* const unmappedError = reinterpret_cast<int*>(std::uintptr_t{0x10});
    auto** const unmappedEnd = reinterpret_cast<char**>(std::uintptr_t{0x10});
    char* end = nullptr;
    int error = 7;
    Require(!throws([&] { _Stolx_nid_postfix("-+1", &end, 10, unmappedError); }), "a second sign skips the error output");
    Require(!throws([&] { _Stollx_nid_postfix("- 1", &end, 1, unmappedError); }), "space after the sign skips the error output");
    Require(throws([&] { _Stollx_nid_postfix("- 1", unmappedEnd, 1, &error); }) && error == 7, "a rejected sign still writes the end");
    Require(throws([&] { _Stollx_nid_postfix("12", &end, 10, unmappedError); }), "_Stollx with an unwritable error output throws");
    Require(throws([&] { _Stoullx_nid_postfix("12", &end, 10, unmappedError); }), "_Stoullx with an unwritable error output throws");
    Require(throws([&] { _Stoulx_nid_postfix("12", &end, 10, unmappedError); }), "_Stoulx with an unwritable error output throws");
    Require(throws([&] { _Stolx_nid_postfix("12", &end, 10, unmappedError); }), "_Stolx with an unwritable error output throws");
    Require(throws([&] { _Stollx_nid_postfix("12", unmappedEnd, 1, &error); }), "_Stollx with an invalid base and an unwritable end throws");
    Require(throws([&] { _Stolx_nid_postfix("12", unmappedEnd, 37, &error); }), "_Stolx with an invalid base and an unwritable end throws");
    *__error_nid_postfix() = 77;
    Require(throws([&] { _Stollx_nid_postfix("12", &end, 10, unmappedError); }) && *__error_nid_postfix() == 77, "an unwritable error output keeps errno");
    *__error_nid_postfix() = 77;
    Require(throws([&] { _Stoullx_nid_postfix("12", unmappedEnd, 1, &error); }) && *__error_nid_postfix() == 77, "an unwritable end keeps errno");
    error = 7;
    Require(_Stolx_nid_postfix("12", &end, 10, &error) == 12 && error == 0, "_Stolx still converts after the failures");
}

template<typename TConvert>
void CheckInaccessibleOutputs(TConvert convert, const char* message) {
    const auto throws = [&](char** end, int* error) {
        *__error_nid_postfix() = 77;
        try {
            convert(end, error);
        } catch (const std::invalid_argument&) {
            return *__error_nid_postfix() == 77;
        }
        return false;
    };
    auto* const unmappedError = reinterpret_cast<int*>(std::uintptr_t{0x10});
    auto** const unmappedEnd = reinterpret_cast<char**>(std::uintptr_t{0x10});
    const ReadOnlyScalar<char*> readOnlyEnd(nullptr);
    const ReadOnlyScalar<int> readOnlyError(123);
    char* end = nullptr;
    int error = 123;
    Require(throws(unmappedEnd, &error) && throws(readOnlyEnd.Data(), &error), message);
    Require(throws(&end, unmappedError) && throws(&end, readOnlyError.Data()) && end == nullptr, message);
    Require(*readOnlyEnd.Data() == nullptr && *readOnlyError.Data() == 123, message);
    convert(nullptr, nullptr);
    convert(&end, &error);
    Require(end != nullptr && error != 123, message);
}

void TestConversionOutputsInaccessible() {
    for (const char* const text : {"1.5", "1e400", "1e-400", "0x1p3", "0x1p99999", "nan", "z"}) {
        for (const std::int64_t scale : {0, 1}) {
            CheckInaccessibleOutputs([&](char** end, int* error) { _Stodx_nid_postfix(text, end, scale, error); }, "_Stodx checks its outputs");
            CheckInaccessibleOutputs([&](char** end, int* error) { _Stofx_nid_postfix(text, end, scale, error); }, "_Stofx checks its outputs");
            CheckInaccessibleOutputs([&](char** end, int* error) { _Stoldx_nid_postfix(text, end, scale, error); }, "_Stoldx checks its outputs");
        }
    }
    for (const char* const text : {"12", "-7", "99999999999999999999999", "z"}) {
        for (const int base : {0, 10, 37}) {
            CheckInaccessibleOutputs([&](char** end, int* error) { _ZNSt8__sce_v27_StollxEPKcPPciPi_nid_postfix(text, end, base, error); }, "sce v2 _Stollx checks its outputs");
            CheckInaccessibleOutputs([&](char** end, int* error) { _ZNSt8__sce_v28_StoullxEPKcPPciPi_nid_postfix(text, end, base, error); }, "sce v2 _Stoullx checks its outputs");
            CheckInaccessibleOutputs([&](char** end, int* error) { _ZNSt8__sce_v26_StolxEPKcPPciPi_nid_postfix(text, end, base, error); }, "sce v2 _Stolx checks its outputs");
            CheckInaccessibleOutputs([&](char** end, int* error) { _ZNSt8__sce_v27_StoulxEPKcPPciPi_nid_postfix(text, end, base, error); }, "sce v2 _Stoulx checks its outputs");
        }
    }
}

void TestErrorOutputAliasesErrno() {
    int& guestErrno = *__error_nid_postfix();
    const auto left = [&](auto convert, const char* text, int base) {
        guestErrno = 77;
        convert(text, nullptr, base, &guestErrno);
        return guestErrno;
    };
    const auto check = [&](auto convert, const char* message) {
        Require(left(convert, "12", 10) == 0 && left(convert, "12", 37) == 0, message);
        Require(left(convert, "99999999999999999999999", 10) == 1, message);
    };
    check(_ZNSt8__sce_v27_StollxEPKcPPciPi_nid_postfix, "sce v2 _Stollx leaves its status when the output is errno");
    check(_ZNSt8__sce_v28_StoullxEPKcPPciPi_nid_postfix, "sce v2 _Stoullx leaves its status when the output is errno");
    check(_ZNSt8__sce_v26_StolxEPKcPPciPi_nid_postfix, "sce v2 _Stolx leaves its status when the output is errno");
    check(_ZNSt8__sce_v27_StoulxEPKcPPciPi_nid_postfix, "sce v2 _Stoulx leaves its status when the output is errno");
    Require(left(_Stodx_nid_postfix, "1.5", 0) == 77 && left(_Stodx_nid_postfix, "1e400", 0) == 1, "_Stodx keeps errno or leaves its status when the output is errno");
    Require(left(_Stoldx_nid_postfix, "1.5", 0) == 77 && left(_Stoldx_nid_postfix, "1e9999", 0) == 1, "_Stoldx keeps errno or leaves its status when the output is errno");
    Require(left(_Stofx_nid_postfix, "1e400", 0) == 1, "_Stofx leaves its status when the output is errno");
    guestErrno = 77;
    bool threw = false;
    try {
        _Stodx_nid_postfix("1e400", reinterpret_cast<char**>(std::uintptr_t{0x10}), 0, &guestErrno);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw && guestErrno == 77, "an unwritable end keeps errno when the error output is errno");
}

void TestFloatingRounds() {
    GuestFloatingPointEnvironment saved;
    Require(fegetenv_nid_postfix(&saved) == 0, "save floating environment");
    constexpr int Expected[]{1, 3, 2, 0};
    const int savedErrno = *__error_nid_postfix();
    for (const unsigned precision : {0u, 0x200u, 0x300u}) {
        for (unsigned x87 = 0; x87 != 4; ++x87) {
            for (unsigned sse = 0; sse != 4; ++sse) {
                for (const unsigned flush : {0u, 0x40u, 0x8000u, 0x8040u}) {
                    auto input = saved;
                    input.control = (input.control & 0xffff0000u) | 0x7fu | precision | (x87 << 10u);
                    input.status = (input.status & ~0x3fu) | 0x25u;
                    input.mxcsr = 0x1fa5u | (sse << 13u) | flush;
                    asm volatile("fldenv %0" : : "m"(input));
                    asm volatile("ldmxcsr %0" : : "m"(input.mxcsr));
                    *__error_nid_postfix() = 97;
                    Require(_Fltrounds_nid_postfix() == Expected[x87], "_Fltrounds follows x87 independently of SSE");
                    GuestFloatingPointEnvironment after;
                    Require(fegetenv_nid_postfix(&after) == 0, "read floating environment");
                    Require(after.control == input.control && (after.status & 0x3fu) == 0x25u && after.mxcsr == input.mxcsr, "_Fltrounds preserves controls and flags");
                    Require(*__error_nid_postfix() == 97, "_Fltrounds preserves errno");
                }
            }
        }
    }
    asm volatile("fldenv %0" : : "m"(saved));
    asm volatile("ldmxcsr %0" : : "m"(saved.mxcsr));
    *__error_nid_postfix() = savedErrno;
}

void TestDoubleHelpers() {
    const double e = 0x1.5bf0a8b145769p+1;
    CheckExp(1.0, 1.0, 0, e, Finite, 0, 0, "_Exp e");
    CheckExp(0.0, 1.0, 0, 1.0, Finite, 0, 0, "_Exp zero exponent");
    CheckExp(0.0, 5.0, 0, 5.0, Finite, 0, 0, "_Exp multiplier at zero exponent");
    CheckExp(1.0, -0.0, 0, -0.0, Zero, 0, 0, "_Exp keeps a negative zero multiplier");
    CheckExp(1.0, 0.0, 0, 0.0, Zero, 0, 0, "_Exp zero multiplier");
    CheckExp(-1.0, -0.0, 0, -0.0, Zero, 0, 0, "_Exp negative zero multiplier");
    CheckExp(INFINITY, -0.0, 0, std::numeric_limits<double>::quiet_NaN(), NotANumber, EDOM, FE_INVALID, "_Exp positive infinity with zero multiplier is invalid");
    CheckExp(INFINITY, 0.0, 0, std::numeric_limits<double>::quiet_NaN(), NotANumber, EDOM, FE_INVALID, "_Exp positive infinity with positive zero is invalid");
    CheckExp(INFINITY, 1.0, 0, INFINITY, Infinite, 0, 0, "_Exp positive infinity");
    CheckExp(INFINITY, -1.0, 0, -INFINITY, Infinite, 0, 0, "_Exp positive infinity preserves the multiplier sign");
    CheckExp(INFINITY, INFINITY, 0, INFINITY, Infinite, 0, 0, "_Exp positive infinity with infinite multiplier");
    CheckExp(INFINITY, -INFINITY, 0, -INFINITY, Infinite, 0, 0, "_Exp positive infinity with negative infinite multiplier");
    CheckExp(-INFINITY, 1.0, 0, 0.0, Zero, 0, 0, "_Exp negative infinity");
    CheckExp(-INFINITY, -1.0, 0, -0.0, Zero, 0, 0, "_Exp negative infinity preserves the multiplier sign");
    CheckExp(-INFINITY, 0.0, 0, 0.0, Zero, 0, 0, "_Exp negative infinity with positive zero");
    CheckExp(-INFINITY, -0.0, 0, -0.0, Zero, 0, 0, "_Exp negative infinity with negative zero");
    CheckExp(-INFINITY, INFINITY, 0, std::numeric_limits<double>::quiet_NaN(), NotANumber, EDOM, FE_INVALID, "_Exp negative infinity with infinite multiplier is invalid");
    CheckExp(-INFINITY, -INFINITY, 0, std::numeric_limits<double>::quiet_NaN(), NotANumber, EDOM, FE_INVALID, "_Exp negative infinity with negative infinite multiplier is invalid");
    CheckExp(0.0, INFINITY, 0, INFINITY, Infinite, 0, 0, "_Exp zero exponent with infinite multiplier");
    CheckExp(0.0, -INFINITY, 0, -INFINITY, Infinite, 0, 0, "_Exp zero exponent with negative infinite multiplier");
    CheckExp(1.0, INFINITY, 0, INFINITY, Infinite, 0, 0, "_Exp finite exponent with infinite multiplier");
    CheckExp(1.0, -INFINITY, 0, -INFINITY, Infinite, 0, 0, "_Exp finite exponent with negative infinite multiplier");
    CheckExp(1.0, std::numeric_limits<double>::quiet_NaN(), 0, 1.0, NotANumber, 0, 0, "_Exp NaN multiplier leaves the exponent");
    CheckExp(INFINITY, std::numeric_limits<double>::quiet_NaN(), 0, INFINITY, NotANumber, 0, 0, "_Exp NaN multiplier leaves an infinite exponent");
    CheckExp(std::numeric_limits<double>::quiet_NaN(), 0.0, 0, std::numeric_limits<double>::quiet_NaN(), NotANumber, 0, 0, "_Exp NaN exponent with zero multiplier");
    CheckExp(std::numeric_limits<double>::quiet_NaN(), 1.0, 0, std::numeric_limits<double>::quiet_NaN(), NotANumber, 0, 0, "_Exp NaN exponent");
    CheckExp(std::numeric_limits<double>::quiet_NaN(), INFINITY, 0, std::numeric_limits<double>::quiet_NaN(), NotANumber, 0, 0, "_Exp NaN exponent with infinite multiplier");
    CheckExp(1843.0, 1.0, 0, INFINITY, Infinite, ERANGE, FE_OVERFLOW | FE_INEXACT, "_Exp positive cutoff");
    CheckExp(1843.0, -1.0, 0, -INFINITY, Infinite, ERANGE, FE_OVERFLOW | FE_INEXACT, "_Exp positive cutoff preserves the multiplier sign");
    CheckExp(1843.0, 1.0, -2660, INFINITY, Infinite, ERANGE, FE_OVERFLOW | FE_INEXACT, "_Exp positive cutoff ignores a compensating offset");
    CheckExp(-1843.0, 1.0, 0, 0.0, Zero, 0, 0, "_Exp negative cutoff");
    CheckExp(-1843.0, -1.0, 0, -0.0, Zero, 0, 0, "_Exp negative cutoff preserves the multiplier sign");
    CheckExp(-1843.0, 1.0, 2660, 0.0, Zero, 0, 0, "_Exp negative cutoff ignores a compensating offset");
    CheckExp(1843.0, 0.0, 0, 0.0, Zero, 0, 0, "_Exp positive cutoff with zero multiplier");
    CheckExp(1843.0, std::numeric_limits<double>::quiet_NaN(), 0, 1843.0, NotANumber, 0, 0, "_Exp positive cutoff with NaN multiplier");
    CheckExp(0.0, 1.0, -1074, std::numeric_limits<double>::denorm_min(), Finite, 0, 0, "_Exp exact minimum subnormal");
    CheckExp(0.0, 1.0, -1075, 0.0, Zero, ERANGE, FE_UNDERFLOW | FE_INEXACT, "_Exp scaled underflow");
    CheckExp(0.0, -1.0, -1075, -0.0, Zero, ERANGE, FE_UNDERFLOW | FE_INEXACT, "_Exp scaled underflow preserves the multiplier sign");
    CheckExp(0.0, 1.0, 100, std::scalbn(1.0, 100), Finite, 0, 0, "_Exp scaled finite result");
    CheckExp(0.0, 1.0, 2000, INFINITY, Infinite, ERANGE, FE_OVERFLOW | FE_INEXACT, "_Exp scaled overflow");
    CheckExp(1842.0, 1.0, 0, INFINITY, Infinite, ERANGE, FE_OVERFLOW | FE_INEXACT, "_Exp inside the positive cutoff overflows");
    CheckExp(-1842.0, 1.0, 0, 0.0, Zero, ERANGE, FE_UNDERFLOW | FE_INEXACT, "_Exp inside the negative cutoff underflows");
    CheckExp(-0x1.a3ae147ae147bp+3, 1.0, 3, 0x1.0e6b5a0a65117p-16, Finite, 0, FE_INEXACT, "_Exp rounds a negative exponent as titles do");
    CheckExp(-0x1.e1fae147ae148p+6, 2.0, 3, 0x1.1e838b63af9c1p-170, Finite, 0, FE_INEXACT, "_Exp rounds a scaled small result as titles do");
    CheckExp(0x1.b073b645a1cacp+7, -1.0, -1, -0x1.edef67d6786cep+310, Finite, 0, FE_INEXACT, "_Exp rounds a large negative product as titles do");
    CheckExp(0x1.5c523eb57b55fp-53, 2.0, 0, 0x1.0000000000001p+1, Finite, 0, FE_INEXACT, "_Exp evaluates arguments above half an epsilon");

    errno = 0;
    std::feclearexcept(FE_ALL_EXCEPT);
    double result = 1.0;
    Require(_Exp_nid_postfix(&result, 3.0, 0) == Finite && std::fabs(result - 3.0 * e) <= 3.0 * e * 1e-14, "_Exp multiplier");
    result = 1.0;
    Require(_Exp_nid_postfix(&result, -2.0, 0) == Finite && std::fabs(result + 2.0 * e) <= 2.0 * e * 1e-14, "_Exp negative multiplier");
    result = 1.0;
    Require(_Exp_nid_postfix(&result, 1.0, 10) == Finite && std::fabs(result - e * 1024.0) <= e * 1024.0 * 1e-14, "_Exp scale");
    for (int i = -200; i <= 200; ++i) {
        const double x = static_cast<double>(i) / 16.0;
        result = x;
        Require(_Exp_nid_postfix(&result, 1.0, 0) == Finite && std::fabs(result - std::exp(x)) <= std::fabs(std::exp(x)) * 1e-13, "_Exp finite sweep");
    }

    CheckExp(1.0, std::numeric_limits<double>::denorm_min(), 0, std::bit_cast<double>(std::uint64_t{2}),
              Finite, 0, FE_UNDERFLOW | FE_INEXACT, "_Exp preserves the tiny product flags");
    CheckExp(-740.0, 1.0, 0, std::bit_cast<double>(std::uint64_t{85}),
              Finite, 0, FE_INEXACT, "_Exp keeps inexact when scaling to a nonzero subnormal");
    errno = 0;
    std::feclearexcept(FE_ALL_EXCEPT);
    result = 1.0;
    Require(_Exp_nid_postfix(&result, std::numeric_limits<double>::max(), 0) == Infinite && std::isinf(result) && errno == ERANGE && (std::fetestexcept(FloatingExceptions) & (FE_OVERFLOW | FE_INEXACT)) == (FE_OVERFLOW | FE_INEXACT), "_Exp finite multiplier overflow");

    const double largeExpected = std::scalbn(std::exp(710.0 - 1024.0 * std::log(2.0)) * 1e-100, 1024);
    errno = 0;
    std::feclearexcept(FE_ALL_EXCEPT);
    result = 710.0;
    Require(_Exp_nid_postfix(&result, 1e-100, 0) == Finite && std::isfinite(result) && std::fabs(result - largeExpected) <= largeExpected * 1e-13 && errno == 0 && (std::fetestexcept(FloatingExceptions) & (FE_OVERFLOW | FE_UNDERFLOW)) == 0, "_Exp large exponent stays finite");
    const double smallExpected = std::scalbn(std::exp(-710.0 + 1024.0 * std::log(2.0)) * 1e300, -1024);
    errno = 0;
    std::feclearexcept(FE_ALL_EXCEPT);
    result = -710.0;
    Require(_Exp_nid_postfix(&result, 1e300, 0) == Finite && std::isfinite(result) && std::fabs(result - smallExpected) <= smallExpected * 1e-13 && errno == 0 && (std::fetestexcept(FloatingExceptions) & (FE_OVERFLOW | FE_UNDERFLOW)) == 0, "_Exp small exponent stays finite");
    CheckExp(-0.5, std::numeric_limits<double>::max(), 0, INFINITY,
              Infinite, ERANGE, FE_OVERFLOW | FE_INEXACT, "_Exp multiplier overflows before scaling");

    const float ef = 0x1.5bf0a8p+1f;
    CheckFExp(1.0f, 1.0f, 0, ef, Finite, 0, 0, "_FExp e");
    CheckFExp(0.0f, 1.0f, 0, 1.0f, Finite, 0, 0, "_FExp zero exponent");
    CheckFExp(0.0f, 5.0f, 0, 5.0f, Finite, 0, 0, "_FExp multiplier at zero exponent");
    CheckFExp(1.0f, -0.0f, 0, -0.0f, Zero, 0, 0, "_FExp keeps a negative zero multiplier");
    CheckFExp(1.0f, 0.0f, 0, 0.0f, Zero, 0, 0, "_FExp zero multiplier");
    CheckFExp(-1.0f, -0.0f, 0, -0.0f, Zero, 0, 0, "_FExp negative zero multiplier");
    CheckFExp(INFINITY, -0.0f, 0, std::numeric_limits<float>::quiet_NaN(), NotANumber, EDOM, FE_INVALID, "_FExp positive infinity with zero multiplier is invalid");
    CheckFExp(INFINITY, 0.0f, 0, std::numeric_limits<float>::quiet_NaN(), NotANumber, EDOM, FE_INVALID, "_FExp positive infinity with positive zero is invalid");
    CheckFExp(INFINITY, 1.0f, 0, INFINITY, Infinite, 0, 0, "_FExp positive infinity");
    CheckFExp(INFINITY, -1.0f, 0, -INFINITY, Infinite, 0, 0, "_FExp positive infinity preserves the multiplier sign");
    CheckFExp(INFINITY, INFINITY, 0, INFINITY, Infinite, 0, 0, "_FExp positive infinity with infinite multiplier");
    CheckFExp(INFINITY, -INFINITY, 0, -INFINITY, Infinite, 0, 0, "_FExp positive infinity with negative infinite multiplier");
    CheckFExp(-INFINITY, 1.0f, 0, 0.0f, Zero, 0, 0, "_FExp negative infinity");
    CheckFExp(-INFINITY, -1.0f, 0, -0.0f, Zero, 0, 0, "_FExp negative infinity preserves the multiplier sign");
    CheckFExp(-INFINITY, 0.0f, 0, 0.0f, Zero, 0, 0, "_FExp negative infinity with positive zero");
    CheckFExp(-INFINITY, -0.0f, 0, -0.0f, Zero, 0, 0, "_FExp negative infinity with negative zero");
    CheckFExp(-INFINITY, INFINITY, 0, std::numeric_limits<float>::quiet_NaN(), NotANumber, EDOM, FE_INVALID, "_FExp negative infinity with infinite multiplier is invalid");
    CheckFExp(-INFINITY, -INFINITY, 0, std::numeric_limits<float>::quiet_NaN(), NotANumber, EDOM, FE_INVALID, "_FExp negative infinity with negative infinite multiplier is invalid");
    CheckFExp(0.0f, INFINITY, 0, INFINITY, Infinite, 0, 0, "_FExp zero exponent with infinite multiplier");
    CheckFExp(0.0f, -INFINITY, 0, -INFINITY, Infinite, 0, 0, "_FExp zero exponent with negative infinite multiplier");
    CheckFExp(1.0f, INFINITY, 0, INFINITY, Infinite, 0, 0, "_FExp finite exponent with infinite multiplier");
    CheckFExp(1.0f, -INFINITY, 0, -INFINITY, Infinite, 0, 0, "_FExp finite exponent with negative infinite multiplier");
    CheckFExp(1.0f, std::numeric_limits<float>::quiet_NaN(), 0, 1.0f, NotANumber, 0, 0, "_FExp NaN multiplier leaves the exponent");
    CheckFExp(INFINITY, std::numeric_limits<float>::quiet_NaN(), 0, INFINITY, NotANumber, 0, 0, "_FExp NaN multiplier leaves an infinite exponent");
    CheckFExp(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0, std::numeric_limits<float>::quiet_NaN(), NotANumber, 0, 0, "_FExp NaN exponent with zero multiplier");
    CheckFExp(std::numeric_limits<float>::quiet_NaN(), 1.0f, 0, std::numeric_limits<float>::quiet_NaN(), NotANumber, 0, 0, "_FExp NaN exponent");
    CheckFExp(std::numeric_limits<float>::quiet_NaN(), INFINITY, 0, std::numeric_limits<float>::quiet_NaN(), NotANumber, 0, 0, "_FExp NaN exponent with infinite multiplier");
    CheckFExp(230.0f, 1.0f, 0, INFINITY, Infinite, ERANGE, FE_OVERFLOW | FE_INEXACT, "_FExp positive cutoff");
    CheckFExp(230.0f, -1.0f, 0, -INFINITY, Infinite, ERANGE, FE_OVERFLOW | FE_INEXACT, "_FExp positive cutoff preserves the multiplier sign");
    CheckFExp(230.0f, 1.0f, -332, INFINITY, Infinite, ERANGE, FE_OVERFLOW | FE_INEXACT, "_FExp positive cutoff ignores the offset");
    CheckFExp(-230.0f, 1.0f, 0, 0.0f, Zero, 0, 0, "_FExp negative cutoff");
    CheckFExp(-230.0f, -1.0f, 0, -0.0f, Zero, 0, 0, "_FExp negative cutoff preserves the multiplier sign");
    CheckFExp(-230.0f, 1.0f, 332, 0.0f, Zero, 0, 0, "_FExp negative cutoff ignores the offset");
    CheckFExp(230.0f, 0.0f, 0, 0.0f, Zero, 0, 0, "_FExp positive cutoff with zero multiplier");
    CheckFExp(230.0f, std::numeric_limits<float>::quiet_NaN(), 0, 230.0f, NotANumber, 0, 0, "_FExp positive cutoff with NaN multiplier");
    CheckFExp(0.0f, 1.0f, -149, std::numeric_limits<float>::denorm_min(), Finite, 0, 0, "_FExp exact minimum subnormal");
    CheckFExp(0.0f, 1.0f, -150, 0.0f, Zero, ERANGE, FE_UNDERFLOW | FE_INEXACT, "_FExp scaled underflow");
    CheckFExp(0.0f, -1.0f, -150, -0.0f, Zero, ERANGE, FE_UNDERFLOW | FE_INEXACT, "_FExp scaled underflow preserves the multiplier sign");
    CheckFExp(0.0f, 1.0f, 100, std::scalbn(1.0f, 100), Finite, 0, 0, "_FExp scaled finite result");
    CheckFExp(0.0f, 1.0f, 200, INFINITY, Infinite, ERANGE, FE_OVERFLOW | FE_INEXACT, "_FExp scaled overflow");
    CheckFExp(229.0f, 1.0f, 0, INFINITY, Infinite, ERANGE, FE_OVERFLOW | FE_INEXACT, "_FExp inside the positive cutoff overflows");
    CheckFExp(-229.0f, 1.0f, 0, 0.0f, Zero, ERANGE, FE_UNDERFLOW | FE_INEXACT, "_FExp inside the negative cutoff underflows");
    CheckFExp(-0x1.4fbe76p+0f, 1.0f, 3, 0x1.13e1bp+1f, Finite, 0, FE_INEXACT, "_FExp rounds a negative exponent as titles do");
    CheckFExp(-0x1.fd4b92p+5f, 1.0f, -3, 0x1.1d1806p-95f, Finite, 0, FE_INEXACT, "_FExp rounds a scaled small result as titles do");
    CheckFExp(0x1.5e147ap+4f, 2.0f, 3, 0x1.7b078cp+35f, Finite, 0, FE_INEXACT, "_FExp rounds a large product as titles do");
    CheckFExp(0x1.0644b8p-24f, 0.25f, 2, 0x1.000002p+0f, Finite, 0, FE_INEXACT, "_FExp evaluates arguments above half an epsilon");
    const auto requireInvalidArgument = [](auto&& action, std::string_view expectedMessage, const char* label) {
        bool threw = false;
        try { action(); } catch (const std::invalid_argument& error) { threw = std::string_view(error.what()) == expectedMessage; }
        Require(threw, label);
    };
    requireInvalidArgument([] { _Exp_nid_postfix(nullptr, 1.0, 0); }, "_Exp: null value", "_Exp rejects null value");
    requireInvalidArgument([] { _Exp_nid_postfix(reinterpret_cast<double*>(0x10), 1.0, 0); }, "_Exp: unreadable value", "_Exp rejects unreadable value");
    {
        ReadOnlyScalar<double> readOnlyDouble(1.0);
        requireInvalidArgument([&] { _Exp_nid_postfix(readOnlyDouble.Data(), 1.0, 0); }, "_Exp: unwritable value", "_Exp rejects unwritable value");
    }
    requireInvalidArgument([] { _FExp_nid_postfix(nullptr, 1.0f, 0); }, "_FExp: null value", "_FExp rejects null value");
    requireInvalidArgument([] { _FExp_nid_postfix(reinterpret_cast<float*>(0x10), 1.0f, 0); }, "_FExp: unreadable value", "_FExp rejects unreadable value");
    {
        ReadOnlyScalar<float> readOnlyFloat(1.0f);
        requireInvalidArgument([&] { _FExp_nid_postfix(readOnlyFloat.Data(), 1.0f, 0); }, "_FExp: unwritable value", "_FExp rejects unwritable value");
    }

    errno = 0;
    std::feclearexcept(FE_ALL_EXCEPT);
    float resultf = 1.0f;
    Require(_FExp_nid_postfix(&resultf, 3.0f, 0) == Finite && std::fabs(resultf - 3.0f * ef) <= 3.0f * ef * 1e-6f, "_FExp multiplier");
    resultf = 1.0f;
    Require(_FExp_nid_postfix(&resultf, -2.0f, 0) == Finite && std::fabs(resultf + 2.0f * ef) <= 2.0f * ef * 1e-6f, "_FExp negative multiplier");
    resultf = 1.0f;
    Require(_FExp_nid_postfix(&resultf, 1.0f, 10) == Finite && std::fabs(resultf - ef * 1024.0f) <= ef * 1024.0f * 1e-6f, "_FExp scale");
    for (int i = -120; i <= 120; ++i) {
        const float x = static_cast<float>(i) / 16.0f;
        resultf = x;
        Require(_FExp_nid_postfix(&resultf, 1.0f, 0) == Finite && std::fabs(resultf - std::exp(x)) <= std::fabs(std::exp(x)) * 1e-6f, "_FExp finite sweep");
    }

    CheckFExp(1.0f, std::numeric_limits<float>::denorm_min(), 0, std::bit_cast<float>(std::uint32_t{2}),
              Finite, 0, FE_UNDERFLOW | FE_INEXACT, "_FExp preserves the tiny product flags");
    CheckFExp(-100.0f, 1.0f, 0, std::bit_cast<float>(std::uint32_t{27}),
              Finite, 0, FE_INEXACT, "_FExp keeps inexact when scaling to a nonzero subnormal");
    errno = 0;
    std::feclearexcept(FE_ALL_EXCEPT);
    resultf = 1.0f;
    Require(_FExp_nid_postfix(&resultf, std::numeric_limits<float>::max(), 0) == Infinite && std::isinf(resultf) && errno == ERANGE && (std::fetestexcept(FloatingExceptions) & (FE_OVERFLOW | FE_INEXACT)) == (FE_OVERFLOW | FE_INEXACT), "_FExp finite multiplier overflow");

    const float largeExpectedf = static_cast<float>(std::exp(100.0) * 1e-35);
    errno = 0;
    std::feclearexcept(FE_ALL_EXCEPT);
    resultf = 100.0f;
    Require(_FExp_nid_postfix(&resultf, 1e-35f, 0) == Finite && std::isfinite(resultf) && std::fabs(resultf - largeExpectedf) <= largeExpectedf * 1e-6f && errno == 0 && (std::fetestexcept(FloatingExceptions) & (FE_OVERFLOW | FE_UNDERFLOW)) == 0, "_FExp large exponent stays finite");
    const float smallExpectedf = static_cast<float>(std::exp(-100.0) * 1e30);
    errno = 0;
    std::feclearexcept(FE_ALL_EXCEPT);
    resultf = -100.0f;
    Require(_FExp_nid_postfix(&resultf, 1e30f, 0) == Finite && std::isfinite(resultf) && std::fabs(resultf - smallExpectedf) <= smallExpectedf * 1e-6f && errno == 0 && (std::fetestexcept(FloatingExceptions) & (FE_OVERFLOW | FE_UNDERFLOW)) == 0, "_FExp small exponent stays finite");
    CheckFExp(-0.5f, std::numeric_limits<float>::max(), 0, INFINITY,
              Infinite, ERANGE, FE_OVERFLOW | FE_INEXACT, "_FExp multiplier overflows before scaling");
}

void TestDispatch() {
    Require(_Sin_nid_postfix(0.5, 0) == std::sin(0.5) && _Sin_nid_postfix(0.5, 1) == std::cos(0.5) && _Sin_nid_postfix(0.5, 7) == std::cos(0.5), "_Sin");
    Require(_FSin_nid_postfix(0.5f, 0) == std::sin(0.5f) && _FSin_nid_postfix(0.5f, 2) == std::cos(0.5f), "_FSin");
    Require(_LSin_nid_postfix(0.5L, 0) == std::sin(0.5L) && _LSin_nid_postfix(0.5L, 3) == std::cos(0.5L), "_LSin");
    Require(_Log_nid_postfix(8.0, 0) == std::log(8.0) && _Log_nid_postfix(1000.0, 1) == 3.0 && _Log_nid_postfix(1000.0, 5) == 3.0 && _Log_nid_postfix(8.0, -1) == 3.0, "_Log");
    Require(_FLog_nid_postfix(8.0f, 0) == std::log(8.0f) && _FLog_nid_postfix(100.0f, 1) == 2.0f && _FLog_nid_postfix(8.0f, -3) == 3.0f, "_FLog");
}

void TestLongDoubleHelpers() {
    Require(_LDivide_nid_postfix(3.0L, 2.0L) == 1.5L, "_LDivide quotient");
    Require(std::isinf(_LDivide_nid_postfix(1.0L, 0.0L)), "_LDivide infinity");
    Require(std::isnan(_LDivide_nid_postfix(0.0L, 0.0L)), "_LDivide invalid");
    Require(_LRecip_nid_postfix(4.0L) == 0.25L, "_LRecip quotient");
    Require(std::isinf(_LRecip_nid_postfix(-0.0L)) && std::signbit(_LRecip_nid_postfix(-0.0L)), "_LRecip signed infinity");
    Require(_LLog_nid_postfix(8.0L, 0) == std::log(8.0L), "_LLog natural");
    Require(std::fabs(_LLog_nid_postfix(1000.0L, 1) - 3.0L) <= 1e-17L && std::fabs(_LLog_nid_postfix(1000.0L, 5) - 3.0L) <= 1e-17L, "_LLog base 10");
    Require(_LLog_nid_postfix(8.0L, -1) == 3.0L && _LLog_nid_postfix(8.0L, -3) == 3.0L, "_LLog base 2");
}

long double Extended(std::uint64_t mantissa, std::uint16_t signExponent) {
    unsigned char bytes[sizeof(long double)]{};
    std::memcpy(bytes, &mantissa, sizeof(mantissa));
    std::memcpy(bytes + sizeof(mantissa), &signExponent, sizeof(signExponent));
    volatile unsigned char opaque[sizeof(long double)]{};
    for (std::size_t index = 0; index < sizeof(bytes); ++index) opaque[index] = bytes[index];
    for (std::size_t index = 0; index < sizeof(bytes); ++index) bytes[index] = opaque[index];
    long double value;
    std::memcpy(&value, bytes, sizeof(value));
    return value;
}

bool SameBits(long double value, std::uint64_t mantissa, std::uint16_t signExponent) {
    unsigned char bytes[sizeof(long double)];
    std::memcpy(bytes, &value, sizeof(value));
    std::uint64_t actualMantissa;
    std::uint16_t actualSignExponent;
    std::memcpy(&actualMantissa, bytes, sizeof(actualMantissa));
    std::memcpy(&actualSignExponent, bytes + sizeof(actualMantissa), sizeof(actualSignExponent));
    return actualMantissa == mantissa && actualSignExponent == signExponent;
}

void TestLongLog() {
    const struct { std::uint64_t inputMantissa; std::uint16_t inputSignExponent; int base; std::uint64_t outputMantissa; std::uint16_t outputSignExponent; } cases[] = {
        {0x8000000000000000ull, 0x4002, 0, 0x851591f9dd5b9b41ull, 0x4000}, {0xfa00000000000000ull, 0x4008, 1, 0xc000000000000000ull, 0x4000},
        {0xfa00000000000000ull, 0x4008, 5, 0xc000000000000000ull, 0x4000}, {0x8000000000000000ull, 0x4002, -1, 0xc000000000000000ull, 0x4000},
        {0x8000000000000000ull, 0x3fff, 0, 0, 0x0000}, {0x8000000000000000ull, 0x4000, 0, 0xb17217f7d1cf79acull, 0x3ffe},
        {0xa000000000000000ull, 0x4002, 1, 0x8000000000000000ull, 0x3fff}, {0x8000000000000000ull, 0x3ffe, -1, 0x8000000000000000ull, 0xbfff},
        {0xc000000000000000ull, 0x4000, 0, 0x8c9f53d5681854bbull, 0x3fff}, {0xb333333333333333ull, 0x3ffe, 0, 0xb69e192709fa762aull, 0xbffd},
        {0x9c3d73864f3805c0ull, 0x0c17, 0, 0x8fe95c8a78a8b80eull, 0xc00c}, {0xd1ba8323fe558c61ull, 0x73e6, 1, 0xfa00000000000000ull, 0x400a},
        {0xe000000000000000ull, 0x4001, -1, 0xb3abb3faa02166cdull, 0x4000},
        {0xb9ac82c8410c3c68ull, 0x3ff2, 1, 0xf01e4bc814a4fb4cull, 0xc000}, {0x98a9e5bdab7504d1ull, 0x3ff5, 1, 0xbbc2f513876414b1ull, 0xc000},
        {0xcb41eecb51a96e38ull, 0x3ff8, 1, 0xf40409ebb181947aull, 0xbfff}, {0xecad15fd3a0eaf66ull, 0x3ffd, 0, 0xc589acfa7c6c1534ull, 0xbffe},
        {0xc86e97283b961889ull, 0x3ffe, 1, 0xd9a59da3f27f263eull, 0xbffb}, {0xf164446eb384ba65ull, 0x4001, 1, 0xe0a894064e71356aull, 0x3ffe},
        {0x8000000000000000ull, 0x7fff, 0, 0x8000000000000000ull, 0x7fff}, {0xc000000000000001ull, 0xffff, 1, 0xc000000000000001ull, 0xffff},
    };
    for (const auto& test : cases) {
        *__error_nid_postfix() = 12345;
        const long double result = _LLog_nid_postfix(Extended(test.inputMantissa, test.inputSignExponent), test.base);
        if (!SameBits(result, test.outputMantissa, test.outputSignExponent) || *__error_nid_postfix() != 12345) {
            std::fprintf(stderr, "Dinkumware internals: _LLog failed for %016llx:%04x base %d\n", static_cast<unsigned long long>(test.inputMantissa), test.inputSignExponent, test.base);
            std::exit(1);
        }
    }
    for (const std::uint16_t signExponent : {0x0000, 0x8000, 0x3fff, 0xbfff}) {
        std::feclearexcept(FE_ALL_EXCEPT);
        *__error_nid_postfix() = 0;
        const long double zero = _LLog_nid_postfix(Extended(0, signExponent), 0);
        Require(SameBits(zero, 0x8000000000000000ull, 0xffff) && *__error_nid_postfix() == RangeError && std::fetestexcept(FE_DIVBYZERO) != 0, "_LLog of a zero mantissa");
    }
    for (const long double input : {-1.0L, -0x1p-16445L, Extended(0x8000000000000000ull, 0xffff)}) {
        std::feclearexcept(FE_ALL_EXCEPT);
        *__error_nid_postfix() = 0;
        Require(SameBits(_LLog_nid_postfix(input, -1), 0xc000000000000000ull, 0x7fff) && *__error_nid_postfix() == DomainError && std::fetestexcept(FE_INVALID) != 0, "_LLog of a negative argument");
    }
    *__error_nid_postfix() = 0;
}

std::uint16_t X87ControlWord() {
    std::uint16_t control;
    asm volatile("fnstcw %0" : "=m"(control));
    return control;
}

void TestLongLogAt53Bits() {
    const struct { std::uint64_t inputMantissa; std::uint16_t inputSignExponent; int base; std::uint64_t outputMantissa; std::uint16_t outputSignExponent; } cases[] = {
        {0x8000000000000000ull, 0x4002, 0, 0x851591f9dd5b9800ull, 0x4000}, {0xfa00000000000000ull, 0x4008, 1, 0xc000000000000000ull, 0x4000},
        {0x8000000000000000ull, 0x4000, 0, 0xb17217f7d1cf7800ull, 0x3ffe}, {0xb333333333333333ull, 0x3ffe, 0, 0xb69e192709fa8000ull, 0xbffd},
        {0x9c3d73864f3805c0ull, 0x0c17, 0, 0x8fe95c8a78a8b800ull, 0xc00c}, {0xe000000000000000ull, 0x4001, -1, 0xb3abb3faa0216800ull, 0x4000},
        {0xf164446eb384ba65ull, 0x4001, 1, 0xe0a894064e713800ull, 0x3ffe},
    };
    const std::uint16_t saved = X87ControlWord();
    const auto control = static_cast<std::uint16_t>((saved & ~0x0300u) | 0x0200u);
    for (const auto& test : cases) {
        const long double input = Extended(test.inputMantissa, test.inputSignExponent);
        asm volatile("fldcw %0" : : "m"(control) : "memory");
        const long double result = _LLog_nid_postfix(input, test.base);
        const std::uint16_t after = X87ControlWord();
        asm volatile("fldcw %0" : : "m"(saved) : "memory");
        if (!SameBits(result, test.outputMantissa, test.outputSignExponent) || after != control) {
            std::fprintf(stderr, "Dinkumware internals: _LLog at 53 bits failed for %016llx:%04x base %d\n", static_cast<unsigned long long>(test.inputMantissa), test.inputSignExponent, test.base);
            std::exit(1);
        }
    }
}


struct InverseHyperbolicCase {
    std::uint64_t inputMantissa;
    std::uint16_t inputSignExponent;
    std::uint64_t outputMantissa;
    std::uint16_t outputSignExponent;
    int error;
    int flags;
};

void CheckInverseHyperbolic(const char* name, long double (APS5_VABI *function)(long double), std::initializer_list<InverseHyperbolicCase> cases, std::uint16_t precision) {
    const std::uint16_t saved = X87ControlWord();
    const auto control = static_cast<std::uint16_t>((saved & ~0x0300u) | precision);
    for (const auto& test : cases) {
        const long double input = Extended(test.inputMantissa, test.inputSignExponent);
        std::feclearexcept(FE_ALL_EXCEPT);
        *__error_nid_postfix() = 0;
        asm volatile("fldcw %0" : : "m"(control) : "memory");
        const long double result = function(input);
        const std::uint16_t after = X87ControlWord();
        asm volatile("fldcw %0" : : "m"(saved) : "memory");
        const int flags = std::fetestexcept(FE_INVALID | FE_DIVBYZERO | FE_OVERFLOW | FE_UNDERFLOW);
        if (!SameBits(result, test.outputMantissa, test.outputSignExponent) || *__error_nid_postfix() != test.error || flags != test.flags || after != control) {
            std::fprintf(stderr, "Dinkumware internals: %s failed for %016llx:%04x at control %04x\n", name, static_cast<unsigned long long>(test.inputMantissa), test.inputSignExponent, control);
            std::exit(1);
        }
    }
    *__error_nid_postfix() = 0;
}

void TestLongInverseHyperbolic() {
    constexpr std::uint16_t Extended64 = 0x0300;
    constexpr std::uint16_t Double53 = 0x0200;
    constexpr std::uint64_t QuietNan = 0xc000000000000000ull;
    constexpr std::uint64_t Infinity = 0x8000000000000000ull;
    CheckInverseHyperbolic("log1pl", log1pl_nid_postfix, {
        {0x8000000000000000ull, 0x3fbd, 0x8000000000000000ull, 0x3fbd, 0, 0}, {0xffffffffffffffffull, 0x3fbc, 0xffffffffffffffffull, 0x3fbc, 0, 0},
        {0x8000000000000000ull, 0xbfbd, 0x8000000000000000ull, 0xbfbd, 0, 0}, {0xffffffffffffffffull, 0xbfbc, 0xffffffffffffffffull, 0xbfbc, 0, 0},
        {0x8000000000000000ull, 0x3ffd, 0xe47fbe3cd4d10d61ull, 0x3ffc, 0, 0}, {0xc000000000000000ull, 0xbffe, 0xb17217f7d1cf79acull, 0xbfff, 0, 0},
        {0xc000000000000000ull, 0x3fff, 0xea9207870703bd04ull, 0x3ffe, 0, 0}, {0xc800000000000000ull, 0x4005, 0x93af1138ddd185f2ull, 0x4001, 0, 0},
        {0xa3b1c2d3e4f50617ull, 0x3fd4, 0xa3b1c2d3e4e7f09cull, 0x3fd4, 0, 0}, {0xfffffffffffffff0ull, 0xbffe, 0xa65af67854b28211ull, 0xc004, 0, 0},
        {0x8000000000000000ull, 0x4040, 0xb437e057b116b792ull, 0x4004, 0, 0}, {0x8000000000000000ull, 0x3fff, 0xb17217f7d1cf79acull, 0x3ffe, 0, 0},
        {0x8000000000000000ull, 0xbfff, Infinity, 0xffff, RangeError, FE_DIVBYZERO}, {0x8000000000000001ull, 0xbfff, QuietNan, 0x7fff, DomainError, FE_INVALID},
        {Infinity, 0x7fff, Infinity, 0x7fff, 0, 0}, {Infinity, 0xffff, QuietNan, 0x7fff, DomainError, FE_INVALID},
    }, Extended64);
    CheckInverseHyperbolic("acoshl", acoshl_nid_postfix, {
        {0x8000000000000000ull, 0x3fff, 0, 0x0000, 0, 0}, {0x8000000000000001ull, 0x3fff, 0xffffffffffffffffull, 0x3fdf, 0, 0},
        {0xc000000000000000ull, 0x3fff, 0xf661657628b04ca6ull, 0x3ffe, 0, 0}, {0x8000000000000000ull, 0x4000, 0xa892138cc021a4dfull, 0x3fff, 0, 0},
        {0xa000000000000000ull, 0x4003, 0xec0c59f2ea62f9ceull, 0x4000, 0, 0}, {0x8000000000000000ull, 0x4042, 0xbc8939774eec7147ull, 0x4004, 0, 0},
        {0xffffffffffffffffull, 0x4041, 0xbc8939774eec7147ull, 0x4004, 0, 0}, {0x9a3b5c7d0e1f2031ull, 0x401e, 0xb2efe55d83d44a79ull, 0x4003, 0, 0},
        {0xffffffffffffffffull, 0x3ffe, QuietNan, 0x7fff, DomainError, FE_INVALID}, {0, 0x0000, QuietNan, 0x7fff, DomainError, FE_INVALID},
        {Infinity, 0x7fff, Infinity, 0x7fff, 0, 0}, {Infinity, 0xffff, QuietNan, 0x7fff, DomainError, FE_INVALID},
        {0, 0xffff, QuietNan, 0x7fff, DomainError, FE_INVALID},
    }, Extended64);
    CheckInverseHyperbolic("asinhl", asinhl_nid_postfix, {
        {0x8000000000000000ull, 0x3fbd, 0x8000000000000000ull, 0x3fbd, 0, 0}, {0xffffffffffffffffull, 0x3fbc, 0xffffffffffffffffull, 0x3fbc, 0, 0},
        {0x8000000000000000ull, 0xbfbd, 0x8000000000000000ull, 0xbfbd, 0, 0}, {0x8000000000000000ull, 0x3ffe, 0xf661657628b04ca6ull, 0x3ffd, 0, 0},
        {0x8000000000000000ull, 0xbfff, 0xe1a1b30bcea13660ull, 0xbffe, 0, 0}, {0xc000000000000000ull, 0x4002, 0xcb819ac7cdf41f3cull, 0x4000, 0, 0},
        {0x8000000000000000ull, 0x4042, 0xbc8939774eec7147ull, 0x4004, 0, 0}, {0xffffffffffffffffull, 0xc041, 0xbc8939774eec7147ull, 0xc004, 0, 0},
        {0xb5a1c3e5f7091b2dull, 0x3fe8, 0xb5a1c3e5f708275bull, 0x3fe8, 0, 0}, {0, 0x8000, 0, 0x8000, 0, 0},
        {Infinity, 0xffff, Infinity, 0xffff, 0, 0},
    }, Extended64);
    CheckInverseHyperbolic("atanhl", atanhl_nid_postfix, {
        {0x8000000000000000ull, 0x3fde, 0x8000000000000000ull, 0x3fde, 0, 0}, {0xffffffffffffffffull, 0x3fdd, 0xffffffffffffffffull, 0x3fdd, 0, 0},
        {0x8000000000000000ull, 0xbfde, 0x8000000000000000ull, 0xbfde, 0, 0}, {0x8000000000000000ull, 0x3ffe, 0x8c9f53d5681854bbull, 0x3ffe, 0, 0},
        {0xc000000000000000ull, 0xbffe, 0xf913957192d2baa4ull, 0xbffe, 0, 0}, {0xffffffffffffffffull, 0x3ffe, 0xb437e057b116b792ull, 0x4003, 0, 0},
        {0xabcdef0123456789ull, 0x3ff2, 0xabcdef1aee478b4dull, 0x3ff2, 0, 0},
        {0x8000000000000000ull, 0x3fff, Infinity, 0x7fff, RangeError, FE_DIVBYZERO}, {0x8000000000000000ull, 0xbfff, Infinity, 0xffff, RangeError, FE_DIVBYZERO},
        {0x8000000000000001ull, 0x3fff, QuietNan, 0x7fff, DomainError, FE_INVALID}, {Infinity, 0x7fff, QuietNan, 0x7fff, DomainError, FE_INVALID},
    }, Extended64);
    CheckInverseHyperbolic("log1pl at 53 bits", log1pl_nid_postfix, {
        {0x8000000000000000ull, 0x3ffd, 0xe47fbe3cd4d11000ull, 0x3ffc, 0, 0}, {0xc000000000000000ull, 0x3fff, 0xea9207870703c000ull, 0x3ffe, 0, 0},
        {0xc800000000000000ull, 0x4005, 0x93af1138ddd18800ull, 0x4001, 0, 0},
    }, Double53);
    CheckInverseHyperbolic("acoshl at 53 bits", acoshl_nid_postfix, {
        {0xc000000000000000ull, 0x3fff, 0xf661657628b05000ull, 0x3ffe, 0, 0}, {0xa000000000000000ull, 0x4003, 0xec0c59f2ea62f800ull, 0x4000, 0, 0},
        {0x9a3b5c7d0e1f2031ull, 0x401e, 0xb2efe55d83d44800ull, 0x4003, 0, 0},
    }, Double53);
    CheckInverseHyperbolic("asinhl at 53 bits", asinhl_nid_postfix, {
        {0x8000000000000000ull, 0x3ffe, 0xf661657628b05000ull, 0x3ffd, 0, 0}, {0xc000000000000000ull, 0x4002, 0xcb819ac7cdf42000ull, 0x4000, 0, 0},
        {0x8000000000000000ull, 0xbfff, 0xe1a1b30bcea13800ull, 0xbffe, 0, 0},
    }, Double53);
    CheckInverseHyperbolic("atanhl at 53 bits", atanhl_nid_postfix, {
        {0x8000000000000000ull, 0x3ffe, 0x8c9f53d568185000ull, 0x3ffe, 0, 0}, {0xc000000000000000ull, 0xbffe, 0xf913957192d2b800ull, 0xbffe, 0, 0},
        {0xabcdef0123456789ull, 0x3ff2, 0xabcdef1aee479800ull, 0x3ff2, 0, 0},
    }, Double53);
}

void TestLongLogExports() {
    Require(SameBits(log10l_nid_postfix(1000.0L), 0xc000000000000000ull, 0x4000), "log10l of 1000 is exactly 3");
    Require(SameBits(log2l_nid_postfix(8.0L), 0xc000000000000000ull, 0x4000), "log2l of 8 is exactly 3");
    Require(SameBits(logl_nid_postfix(Extended(0xb333333333333333ull, 0x3ffe)), 0xb69e192709fa762aull, 0xbffd), "logl of the measured fraction");
    Require(SameBits(logl_nid_postfix(1.0L), 0x0000000000000000ull, 0x0000), "logl of 1 is positive zero");
    std::feclearexcept(FE_ALL_EXCEPT);
    *__error_nid_postfix() = 0;
    Require(SameBits(logl_nid_postfix(0.0L), 0x8000000000000000ull, 0xffff) && *__error_nid_postfix() == RangeError && std::fetestexcept(FE_DIVBYZERO) != 0, "logl of zero");
    std::feclearexcept(FE_ALL_EXCEPT);
    *__error_nid_postfix() = 0;
    Require(SameBits(logl_nid_postfix(-1.0L), 0xc000000000000000ull, 0x7fff) && *__error_nid_postfix() == DomainError && std::fetestexcept(FE_INVALID) != 0, "logl of a negative argument");
    *__error_nid_postfix() = 0;
}

}

int main() {
    TestDecimalFloat();
    TestStod();
    CheckNoConversion(_Stodx_nid_postfix);
    CheckNoConversion(_Stofx_nid_postfix);
    CheckNoConversion(_Stoldx_nid_postfix);
    TestDecimalScaleLimits();
    TestScaledHexFloat();
    TestHexRange();
    TestUnscaledHexadecimal();
    TestLongDoubleHexadecimalPrecision();
    TestStoll();
    TestDoubleHelpers();
    TestFloatingRounds();
    TestFloatErrors();
    TestScaledHexadecimal();
    TestScaledNan();
    TestRejectedSign();
    TestIntegerErrors();
    TestIntegerOutputsUnmapped();
    TestConversionOutputsInaccessible();
    TestErrorOutputAliasesErrno();
    TestArithmetic();
    TestDispatch();
    TestLongDoubleHelpers();
    TestLongLog();
    TestLongLogAt53Bits();
    TestLongInverseHyperbolic();
    TestLongLogExports();
}
