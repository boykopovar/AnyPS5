#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <bit>
#include <cerrno>
#include <cfenv>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#if defined(__SSE__) || defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#endif

static void Require(bool value, const char* message) {
    if (!value) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

static std::string ExactSmallestSubnormalDecimal() {
    std::string digits = "1";
    for (int i = 0; i < 1074; ++i) {
        int carry = 0;
        for (auto digit = digits.rbegin(); digit != digits.rend(); ++digit) {
            const int value = (*digit - '0') * 5 + carry;
            *digit = static_cast<char>('0' + value % 10);
            carry = value / 10;
        }
        if (carry != 0) digits.insert(digits.begin(), static_cast<char>('0' + carry));
    }
    Require(digits.size() == 751, "2^-1074 decimal digit count");
    std::string result = "0.";
    result.append(1074 - digits.size(), '0');
    result += digits;
    return result;
}

static void Check(const std::string& text, std::uint64_t expectedBits, int expectedErrno, const char* message) {
    char* end = nullptr;
    errno = 7;
    const double value = strtod_nid_postfix(text.c_str(), &end);
    Require(std::bit_cast<std::uint64_t>(value) == expectedBits, message);
    Require(end == text.c_str() + text.size(), message);
    Require(errno == expectedErrno, message);
}

static void CheckBoth(const std::string& text, std::uint64_t expectedBits, int expectedErrno, const char* message) {
    Check(text, expectedBits, expectedErrno, message);
    const std::u16string wide(text.begin(), text.end());
    char16_t* end = nullptr;
    errno = 7;
    const double value = wcstod_nid_postfix(wide.c_str(), &end);
    Require(std::bit_cast<std::uint64_t>(value) == expectedBits, message);
    Require(end == wide.c_str() + wide.size(), message);
    Require(errno == expectedErrno, message);
}

static void CheckHexadecimal() {
    CheckBoth("0x1p-1074", 1, 7, "hexadecimal smallest subnormal");
    CheckBoth("0x1.8p-1075", 1, ERANGE, "hexadecimal rounding up to the smallest subnormal");
    CheckBoth("0x1.fffffffffffffffffp-1075", 1, ERANGE, "long hexadecimal just below the smallest subnormal");
    CheckBoth("0x1.0000000000001p-1075", 1, ERANGE, "hexadecimal band threshold");
    CheckBoth("0x1.00000000000001p-1075", 0, ERANGE, "hexadecimal band below threshold");
    CheckBoth("-0x1.0000000000000fp-1075", 0x8000000000000000ull, ERANGE, "negative hexadecimal band below threshold");
    CheckBoth("0x0.800000000000040000001p-1074", 0, ERANGE, "fractional hexadecimal band below threshold");
    CheckBoth("0x1p-1075", 0, ERANGE, "hexadecimal half of the smallest subnormal");
    CheckBoth("0x1p-1100", 0, ERANGE, "hexadecimal underflow to zero");
    CheckBoth("0x1p-99999999999999999999", 0, ERANGE, "hexadecimal huge negative exponent");
    CheckBoth("0x0p-1080", 0, 7, "hexadecimal zero");
    CheckBoth("0x1.ffffffffffffe8p-1023", 0x000fffffffffffffull, 7, "inexact hexadecimal subnormal");
    CheckBoth("0x1.fffffffffffff8p-1023", 0x0010000000000000ull, 7, "hexadecimal rounding up to the smallest normal");
    CheckBoth(" 0x0000000000000000001.8P-1075", 1, ERANGE, "hexadecimal leading zeros");
    CheckBoth("0x1p+1100", 0x7ff0000000000000ull, ERANGE, "hexadecimal overflow");
    CheckBoth("0x3ffffffffffff5p-1077", 0x0007ffffffffffffull, 7, "hexadecimal subnormal rounding up from dropped bits");
    CheckBoth("0xae36e0ad5656440p-1085", 0x00015c6dc15aacadull, 7, "long hexadecimal subnormal rounding up from dropped bits");
    CheckBoth("-0x8b20853a068504p-1083", 0x80004590429d0343ull, 7, "negative hexadecimal subnormal rounding up from dropped bits");
    CheckBoth("0x3ffffffffffff4p-1077", 0x0007fffffffffffeull, 7, "hexadecimal subnormal tie rounding to even");
}

static void CheckHexadecimalRoundingModes() {
    const int saved = std::fegetround();
    Require(std::fesetround(FE_DOWNWARD) == 0, "set downward rounding");
    CheckBoth("0x3ffffffffffff5p-1077", 0x0007fffffffffffeull, 7, "downward hexadecimal subnormal");
    CheckBoth("-0x3ffffffffffff5p-1077", 0x8007ffffffffffffull, 7, "downward negative hexadecimal subnormal");
    Require(std::fesetround(FE_UPWARD) == 0, "set upward rounding");
    CheckBoth("0x3ffffffffffff5p-1077", 0x0007ffffffffffffull, 7, "upward hexadecimal subnormal");
    CheckBoth("-0x3ffffffffffff5p-1077", 0x8007fffffffffffeull, 7, "upward negative hexadecimal subnormal");
    Require(std::fesetround(saved) == 0, "restore rounding");
}

static void CheckHexadecimalExponentSaturation() {
    CheckBoth("0x1p-4611686018427387904", 0, ERANGE, "hexadecimal exponent at the saturation limit");
    CheckBoth("0x1p-9223372036854775808", 0, ERANGE, "hexadecimal exponent past the 64-bit range");
    CheckBoth("0x1p+9223372036854775808", 0x7ff0000000000000ull, ERANGE, "hexadecimal positive exponent past the 64-bit range");
    CheckBoth("0x10000p-99999999999999999999", 0, ERANGE, "saturated exponent with integer digits");
    CheckBoth("0x0.00001p+99999999999999999999", 0x7ff0000000000000ull, ERANGE, "saturated exponent with fraction digits");
}

static void CheckLongHexadecimalDigitRuns() {
    constexpr long long count = 1 << 20;
    const std::string zeros(count, '0');
    const std::string integer = "0x1" + zeros + "p";
    const std::string fraction = "0x0." + zeros + "1p";
    CheckBoth(integer + std::to_string(-(4 * count + 1074)), 1, 7, "long integer digit run at the smallest subnormal");
    CheckBoth(integer + std::to_string(-(4 * count + 1075)), 0, ERANGE, "long integer digit run below the smallest subnormal");
    CheckBoth(integer + "-99999999999999999999", 0, ERANGE, "long integer digit run with a saturated exponent");
    CheckBoth(fraction + "+" + std::to_string(4 * count + 4 - 1074), 1, 7, "long fraction digit run at the smallest subnormal");
    CheckBoth(fraction + "+" + std::to_string(4 * count + 4 - 1075), 0, ERANGE, "long fraction digit run below the smallest subnormal");
    CheckBoth(fraction + "+" + std::to_string(4 * count + 4 + 1023), 0x7fe0000000000000ull, 7, "long fraction digit run at the largest power of two");
    CheckBoth(fraction + "+" + std::to_string(4 * count + 4 + 1024), 0x7ff0000000000000ull, ERANGE, "long fraction digit run overflow");
    CheckBoth(fraction + "+99999999999999999999", 0x7ff0000000000000ull, ERANGE, "long fraction digit run with a saturated exponent");
}

#if defined(__SSE__) || defined(__x86_64__) || defined(_M_X64)
static std::uint32_t ReadMxcsr() {
    return _mm_getcsr();
}

static void WriteMxcsr(std::uint32_t mxcsr) {
    _mm_setcsr(mxcsr);
}
#endif

#if defined(__x86_64__) || defined(__i386__)
static void CheckFloat(const std::string& text, std::uint32_t expected, int error) {
    const std::string input = text + "!";
    const std::u16string wide(input.begin(), input.end());
    char* end = nullptr;
    char16_t* wideEnd = nullptr;
    errno = 7;
    const auto bits = std::bit_cast<std::uint32_t>(strtof_nid_postfix(input.c_str(), &end));
    Require(bits == expected && errno == error && end == input.c_str() + text.size(), "strtof subnormal result, errno and end");
    errno = 7;
    const auto wideBits = std::bit_cast<std::uint32_t>(wcstof_nid_postfix(wide.c_str(), &wideEnd));
    Require(wideBits == expected && errno == error && wideEnd == wide.c_str() + text.size(), "wcstof subnormal result, errno and end");
}

static void CheckFloatModes() {
    const std::uint32_t saved = ReadMxcsr();
    const std::string minimum = "1.40129846432481707092372958328991613128026194187651577175706828388979108268586060148663818836212158203125e-45";
    for (const auto mode : {0x1f80u, 0x1fc0u, 0x9f80u, 0x9fc0u}) {
        WriteMxcsr(mode);
        CheckFloat(minimum, 1, 7);
        CheckFloat("-" + minimum, 0x80000001u, 7);
        CheckFloat("1e-40", 0x116c2u, ERANGE);
        CheckFloat("0x1p-149", 1, 7);
        CheckFloat("-0x1p-149", 0x80000001u, 7);
        CheckFloat("0x1.000001p-149", 1, 7);
        CheckFloat("0x1.8p-150", 1, ERANGE);
        CheckFloat("0x1.8p-149", 2, 7);
        CheckFloat("-0x1p-150", 0x80000000u, ERANGE);
        CheckFloat("0x1p-126", 0x00800000u, 7);
        CheckFloat("-0.0", 0x80000000u, 7);
        Require((ReadMxcsr() & ~0x3fu) == mode, "float parsing changed MXCSR control bits");
    }
    WriteMxcsr(saved);
}

static void CheckFlushToZero() {
    const std::uint32_t saved = ReadMxcsr();
    WriteMxcsr(0x9fc0);
    Check("1e-310", 0, ERANGE, "FTZ flushes an inexact decimal subnormal");
    CheckBoth("-1e-310", 0x8000000000000000ull, ERANGE, "FTZ preserves the sign of a flushed decimal subnormal");
    Check("4.9406564584124654e-324", 0, ERANGE, "FTZ flushes the smallest decimal subnormal");
    Check("2.4703282292062328e-324", 0, ERANGE, "FTZ flushes a decimal half below the smallest subnormal");
    Check("0x1p-1074", 1, 7, "FTZ keeps a hexadecimal subnormal");
    Check("-0.0", 0x8000000000000000ull, 7, "FTZ keeps negative zero");
    WriteMxcsr(saved);
}
#endif

static void CheckNanStatus() {
    constexpr std::uint64_t Expected = 0xfff8000000000123ull;
    const char* text = "-nan(123)!";
    const char16_t* wide = u"-nan(123)!";
    char* end = nullptr;
    char16_t* wideEnd = nullptr;
    std::feclearexcept(FE_ALL_EXCEPT);
    errno = 7;
    Require(std::bit_cast<std::uint64_t>(strtod_nid_postfix(text, &end)) == Expected && end == text + 9 && errno == 7, "strtod NaN payload and end");
    Require(std::fetestexcept(FE_ALL_EXCEPT) == 0, "strtod raised an exception on a quiet NaN");
    Require(std::bit_cast<std::uint64_t>(wcstod_nid_postfix(wide, &wideEnd)) == Expected && wideEnd == wide + 9 && errno == 7, "wcstod NaN payload and end");
    Require(std::fetestexcept(FE_ALL_EXCEPT) == 0, "wcstod raised an exception on a quiet NaN");
    std::feraiseexcept(FE_DIVBYZERO);
    Require(std::bit_cast<std::uint64_t>(atof_nid_postfix("NaN")) == 0x7ff8000000000000ull && errno == 7, "atof quiet NaN");
    Require(std::fetestexcept(FE_ALL_EXCEPT) == FE_DIVBYZERO, "atof changed existing exceptions on a quiet NaN");
    std::feclearexcept(FE_ALL_EXCEPT);
}

int main() {
    CheckNanStatus();
    const std::string exact = ExactSmallestSubnormalDecimal();
    Check("1e-310", std::bit_cast<std::uint64_t>(1e-310), ERANGE, "inexact decimal subnormal errno");
    Check("4.9e-324", 1, ERANGE, "smallest inexact decimal subnormal errno");
    Check(exact, 1, ERANGE, "exact decimal subnormal errno");
    Check("-" + exact, 0x8000000000000001ull, ERANGE, "negative exact decimal subnormal errno");
    Check("1e-300", std::bit_cast<std::uint64_t>(1e-300), 7, "normal decimal errno preservation");
    Check("0x1p-1074", 1, 7, "hexadecimal subnormal errno preservation");
    Check("1e-330", 0, ERANGE, "decimal underflow-to-zero errno");
    CheckHexadecimal();
    CheckHexadecimalRoundingModes();
    CheckHexadecimalExponentSaturation();
    CheckLongHexadecimalDigitRuns();
#if defined(__x86_64__) || defined(__i386__)
    CheckFloatModes();
    CheckFlushToZero();
#endif
}
