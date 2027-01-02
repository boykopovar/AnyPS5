#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestHeap.hpp"
#include "prx/libc/include/ScanQuadLength.hpp"
#include "prx/libc/include/ScanDanglingExponent.hpp"
#include <bit>
#include <algorithm>
#include <array>
#include <utility>
#include <tuple>
#include <iterator>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cerrno>
#include <string>
#include <vector>
#include <initializer_list>
#include <stdexcept>
#include <cstdint>
#include <cstdio>
#include <cstdarg>

#if defined(__clang__) && !defined(_WIN32)
#define __builtin_sysv_va_list va_list
#define __builtin_sysv_va_start va_start
#define __builtin_sysv_va_end va_end
#endif

static void Require(bool condition) {
    if (!condition) throw std::runtime_error("Formatting check failed");
}

static int APS5_VABI FormatList(char* buffer, size_t size, const char* format, ...) {
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, format);
    VaList list;
    std::memcpy(&list, args, sizeof(list));
    const VaList original = list;
    const int result = vsnprintf_nid_postfix(buffer, size, format, &list);
    Require(std::memcmp(&list, &original, sizeof(list)) == 0);
    __builtin_sysv_va_end(args);
    return result;
}

static int APS5_VABI FormatUnboundedList(char* buffer, const char* format, ...) {
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, format);
    VaList list;
    std::memcpy(&list, args, sizeof(list));
    const int result = vsprintf_nid_postfix(buffer, format, &list);
    __builtin_sysv_va_end(args);
    return result;
}

static int APS5_VABI FormatListS(char* buffer, size_t size, const char* format, ...) {
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, format);
    VaList list;
    std::memcpy(&list, args, sizeof(list));
    const int result = vsnprintf_s_nid_postfix(buffer, size, format, &list);
    __builtin_sysv_va_end(args);
    return result;
}

static int APS5_VABI ScanList(const char* buffer, const char* format, ...) {
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, format);
    VaList list;
    std::memcpy(&list, args, sizeof(list));
    const int result = vsscanf_nid_postfix(buffer, format, &list);
    __builtin_sysv_va_end(args);
    return result;
}

static int APS5_VABI ScanListS(const char* buffer, const char* format, ...) {
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, format);
    VaList list;
    std::memcpy(&list, args, sizeof(list));
    const int result = vsscanf_s_nid_postfix(buffer, format, &list);
    __builtin_sysv_va_end(args);
    return result;
}

static void CheckCharacterScanLengths() {
    const auto check = [](bool condition, const char* message = "Character scan length check failed") {
        if (!condition) throw std::runtime_error(message);
    };
    using Scanner = int (APS5_VABI*)(const char*, const char*, ...);
    const Scanner scanners[]{sscanf_nid_postfix, ScanList, sscanf_s_nid_postfix, ScanListS};
    for (std::size_t api = 0; api < std::size(scanners); ++api) {
        const auto scan = scanners[api];
        const bool secure = api >= 2;
#ifdef _WIN32
        if (!secure) continue;
#endif
        for (const char* length : {"hh", "h", "ll", "j", "z", "t", "L"}) {
            for (const char* conversion : {"s", "c", "[a-z]"}) {
                const std::string format = std::string("%2") + length + conversion + "%n";
                std::array<char, 32> output;
                output.fill('Z');
                int consumed = -1;
                const int result = secure ? scan("ab", format.c_str(), output.data(), std::size_t{32}, &consumed) : scan("ab", format.c_str(), output.data(), &consumed);
                check(result == 1 && consumed == 2, "Character scan ignored-length consumption");
                const bool single = conversion[0] == 'c';
                check(output[0] == 'a' && output[1] == 'b' && (single || output[2] == '\0'), "Character scan ignored length stored wide data");
                check(std::all_of(output.begin() + (single ? 2 : 3), output.end(), [](char value) { return value == 'Z'; }), "Character scan changed its destination guard");
            }
        }
        for (const auto& example : {std::pair{"%lls", "%5[%lls]%n"}, std::pair{"% ab", "%% %2lls%n"}}) {
            std::array<char, 32> output{};
            int consumed = -1;
            const int result = secure ? scan(example.first, example.second, output.data(), std::size_t{32}, &consumed) : scan(example.first, example.second, output.data(), &consumed);
            check(result == 1 && consumed == 4);
            check(std::strcmp(output.data(), example.first[1] == ' ' ? "ab" : "%lls") == 0, "Character scan normalization changed a literal or scanset");
        }
    }
}

static void CheckScanIgnoredLengths() {
    for (const auto scan : {sscanf_s_nid_postfix, ScanListS}) {
        for (const char* format : {"%Ld", "%Li", "%Lu", "%Lx", "%Lo", "%LX"}) {
            std::array<unsigned char, 8> stored;
            stored.fill(0x55);
            Require(scan("17", format, stored.data()) == 1 && stored[4] == 0x55 && stored[7] == 0x55);
        }
        for (const char* format : {"%llf", "%jf", "%zf", "%tf", "%lla", "%hhe", "%hg"}) {
            std::array<unsigned char, 16> stored;
            stored.fill(0x55);
            float value = 0.0f;
            Require(scan("1.5", format, stored.data()) == 1 && stored[4] == 0x55);
            std::memcpy(&value, stored.data(), sizeof(value));
            Require(value == 1.5f);
        }
        int value = 0;
        std::array<unsigned char, 8> count;
        count.fill(0x55);
        Require(scan("12345", "%d%Ln", &value, count.data()) == 1 && value == 12345 && count[0] == 5 && count[3] == 0 && count[4] == 0x55);
    }
    using Scanner = int (APS5_VABI*)(const char*, const char*, ...);
    for (const Scanner scan : {Scanner{sscanf_nid_postfix}, Scanner{ScanList}}) {
        for (const auto& [input, format, expected] : {std::tuple{"12z", "%Ld%c%n", 0x555555550000000cull}, std::tuple{"1.5z", "%llf%c%n", 0x555555553fc00000ull},
                 std::tuple{"1.5z", "%jf%c%n", 0x555555553fc00000ull}}) {
            std::uint64_t stored = 0x5555555555555555ull;
            char next = '?';
            int count = -7;
            Require(scan(input, format, &stored, &next, &count) == 2 && stored == expected && next == 'z');
        }
    }
}

static void CheckPlainScanResults() {
#ifndef _WIN32
    using Scanner = int (APS5_VABI*)(const char*, const char*, ...);
    for (const Scanner scan : {Scanner{sscanf_nid_postfix}, Scanner{ScanList}}) {
        for (const auto& [input, format, result] : {std::tuple{"8", "%*d%d%n", 0}, std::tuple{"8 ", "%*d %d%n", 0}, std::tuple{"ab", "%*s%d%n", 0}, std::tuple{"0x", "%i%n", EOF}}) {
            int value = -7;
            int count = -7;
            Require(scan(input, format, &value, &count) == result && value == -7 && count == -7);
        }
        unsigned int hex = 0x55555555u;
        int count = -7;
        Require(scan("0x", "%x%n", &hex, &count) == EOF && hex == 0x55555555u && count == -7);
        Require(scan("-0x", "%x%n", &hex, &count) == 0 && hex == 0x55555555u && count == -7);
        char rest[4] = {'?', '?', '?', '?'};
        Require(scan("0xg", "%x%s", &hex, rest) == 0 && hex == 0x55555555u && rest[0] == '?');
        int first = -7;
        int second = -7;
        Require(scan("5 6", "%2$d %1$d", &first, &second) == 0 && first == -7 && second == -7);
    }
#endif
}

static void CheckPercentAndLiteralAtEnd() {
    using Scanner = int (APS5_VABI*)(const char*, const char*, ...);
    for (const Scanner scan : {Scanner{sscanf_nid_postfix}, Scanner{ScanList}}) {
        int value = -7;
        int count = -7;
        Require(scan("", "x%d", &value) == 0 && value == -7);
        Require(scan("", "x") == 0);
        Require(scan("%", "%%%d", &value) == 0 && value == -7);
        Require(scan(" %", "%%%d", &value) == 0 && value == -7);
        Require(scan("", "%5%%d", &value) == EOF);
        Require(scan(" ", "%3%") == EOF);
        for (const char* format : {"%5%%d", "%*%%d", "%l%%d", "%*5%%d"}) {
            value = -7;
            Require(scan("%5", format, &value) == 1 && value == 5);
        }
        value = -7;
        Require(scan("", "%n%d", &count, &value) == 0 && count == 0 && value == -7);
        count = -7;
        Require(scan("%", "%%%n%d", &count, &value) == 0 && count == 1);
        count = -7;
        Require(scan("x", "x%n%d", &count, &value) == 0 && count == 1);
        count = -7;
        Require(scan("", "x%n%d", &count, &value) == 0 && count == -7);
        Require(scan("", "%d", &value) == EOF && scan("  ", "%d", &value) == EOF);
    }
}

static void CheckFloatingScanRange() {
    const auto scan = [](const std::string& input) {
        double value = 0.0;
        errno = 0;
        const int result = sscanf_s_nid_postfix(input.c_str(), "%lf", &value);
        return std::pair{result, errno};
    };
    Require(scan("1.5") == std::pair{1, 0});
    Require(scan(std::string(4000, '9')) == std::pair{1, 0});
    Require(scan(std::string(5000, '9')) == std::pair{1, ERANGE});
    Require(scan("0." + std::string(5000, '0') + "1") == std::pair{1, ERANGE});
    Require(scan("1e5000") == std::pair{1, ERANGE});
    Require(scan("1e-5000") == std::pair{1, ERANGE});
    Require(scan("1e300") == std::pair{1, 0});
}

static void CheckScanRoundsDoubleOnce() {
    struct Case {
        const char* input;
        const char* format;
    };
    const Case cases[]{{"9007199254740993.000001", "%lf"}, {"1.00000000000000011102230246251565404236316680908203126", "%le"},
        {"-8282491211770.7690429687499999999999999", "%lg"}, {"0x1.00000000000008000001p0", "%la"}, {"9007199254740993.000001e+", "%lf"}};
    using Scanner = int (APS5_VABI*)(const char*, const char*, ...);
    for (const Scanner scan : {Scanner{sscanf_nid_postfix}, Scanner{ScanList}, Scanner{sscanf_s_nid_postfix}}) {
        for (const Case& test : cases) {
            double value = 0.0;
            errno = 0;
            Require(scan(test.input, test.format, &value) == 1 && errno == 0);
            Require(std::bit_cast<std::uint64_t>(value) == std::bit_cast<std::uint64_t>(strtod_nid_postfix(test.input, nullptr)));
        }
    }
}

static void CheckDanglingExponentMantissa() {
    struct Case {
        const char* field;
        unsigned long width;
        std::size_t mantissa;
        std::size_t span;
    };
    for (const Case test : {Case{"1e+", 0, 1, 3}, Case{"1ex", 0, 1, 2}, Case{"100ergs", 0, 3, 4}, Case{"-1e", 0, 2, 3}, Case{"1.5E-x", 0, 3, 5}, Case{"1e+", 2, 1, 2}, Case{"0x1p", 0, 3, 4}, Case{"0x1.8p+", 0, 5, 7}}) {
        std::size_t span = 0;
        Require(LibcDetail::DanglingExponentMantissa(test.field, test.width, span) == test.mantissa && span == test.span);
    }
    for (const Case test : {Case{"1e5", 0, 0, 0}, Case{"1e+5", 0, 0, 0}, Case{"e5", 0, 0, 0}, Case{".e1", 0, 0, 0}, Case{".", 0, 0, 0}, Case{"15", 0, 0, 0}, Case{"0x1p3", 0, 0, 0}, Case{"1e", 1, 0, 0}}) {
        std::size_t span = 77;
        Require(LibcDetail::DanglingExponentMantissa(test.field, test.width, span) == 0 && span == 77);
    }
}

static void CheckNanSequenceScan() {
    struct Case {
        const char* input;
        const char* format;
        int result;
        int consumed;
        char next;
    };
    const Case cases[]{{"nan(12)", "%lf%n%c", 1, 7, '?'}, {"-nan(1)", "%lf%n%c", 1, 7, '?'}, {"+nan()", "%lf%n%c", 1, 6, '?'}, {"nAn(Z9)z", "%lf%n%c", 2, 7, 'z'},
        {"  nan(1)", "%lf%n%c", 1, 8, '?'}, {"nan(12)", "%7lf%n%c", 1, 7, '?'}, {"nan(12)", "%3lf%n%c", 2, 3, '('}, {"-nan(1)", "%4lf%n%c", 2, 4, '('},
        {"nan(12)", "%6lf%n%c", 0, -7, '?'}, {"nan(a.b)", "%lf%n%c", 0, -7, '?'}, {"nan(", "%lf%n%c", 0, -7, '?'}, {"nan(12", "%lf%n%c", 0, -7, '?'},
        {"nan(1 2)", "%lf%n%c", 0, -7, '?'}};
    using Scanner = int (APS5_VABI*)(const char*, const char*, ...);
    for (const Scanner scan : {Scanner{sscanf_nid_postfix}, Scanner{ScanList}}) {
        for (const Case& test : cases) {
            double value = 1.0;
            int consumed = -7;
            char next = '?';
            const int result = scan(test.input, test.format, &value, &consumed, &next);
            const bool stored = test.result > 0 ? std::bit_cast<std::uint64_t>(value) == 0x7ff8000000000000ull : value == 1.0;
            if (result != test.result || consumed != test.consumed || next != test.next || !stored) {
                std::fprintf(stderr, "sscanf(\"%s\", \"%s\"): result %d, count %d, next %c; expected %d, %d, %c\n", test.input, test.format, result, consumed, next, test.result, test.consumed, test.next);
                Require(false);
            }
        }
        float single = 0;
        int consumed = -7;
        char next = '?';
        Require(scan("nan(12)x", "%f%n%c", &single, &consumed, &next) == 2 && std::bit_cast<std::uint32_t>(single) == 0x7fc00000u && consumed == 7 && next == 'x');
        consumed = -7;
        Require(scan("nan(12)", "%*lf%n", &consumed) == 0 && consumed == 7);
        consumed = -7;
        Require(scan("nan(", "%*lf%n", &consumed) == 0 && consumed == -7);
        double value = 0;
        int number = 0;
        consumed = -7;
        Require(scan("nan(12) 5", "%lf%d%n", &value, &number, &consumed) == 2 && number == 5 && consumed == 9);
    }
    for (const Scanner scan : {Scanner{sscanf_s_nid_postfix}, Scanner{ScanListS}}) {
        unsigned char extended[16];
        std::memset(extended, 0x55, sizeof(extended));
        int consumed = -7;
        Require(scan("-nan(ab)", "%Lf%n", extended, &consumed) == 1 && consumed == 8);
        constexpr unsigned char quiet[10]{0, 0, 0, 0, 0, 0, 0, 0xc0, 0xff, 0x7f};
        Require(std::memcmp(extended, quiet, sizeof(quiet)) == 0 && std::all_of(extended + 10, extended + 16, [](unsigned char byte) { return byte == 0x55; }));
        float single = 1.0f;
        consumed = -7;
        Require(scan("nan(a.b)", "%f%n", &single, &consumed) == 0 && single == 1.0f && consumed == -7);
        double value = 1.0;
        Require(scan("nan(12)", "%6lf%n", &value, &consumed) == 0 && value == 1.0 && consumed == -7);
    }
}

static void CheckDanglingExponentScan() {
    struct Case {
        const char* input;
        const char* format;
        int consumed;
        double value;
    };
    const Case cases[]{{"1e", "%lf%n", 2, 1.0}, {"1ee", "%lf%n", 2, 1.0}, {"1e+", "%lf%n", 3, 1.0}, {"1e-x", "%lf%n", 3, 1.0}, {"1.e", "%lf%n", 3, 1.0},
        {"0e", "%lf%n", 2, 0.0}, {"-2.5E", "%lf%n", 5, -2.5}, {"0x1p", "%lf%n", 4, 1.0}, {"0x1.8p+", "%lf%n", 7, 1.5}, {"1E5", "%2lf%n", 2, 1.0},
        {"1e-400", "%3lf%n", 3, 1.0}, {"1.e3", "%3lf%n", 3, 1.0}, {"1e5", "%lf%n", 3, 100000.0}, {"1e+2", "%3lf%n", 3, 1.0}, {" 1e", "%lf%n", 3, 1.0}, {"\t-1E+", "%lf%n", 5, -1.0},
        {" \t\n\v\f\r1e+", "%lf%n", 9, 1.0}, {" \t1E5", "%2lf%n", 4, 1.0}, {" \t1E5", "%1lf%n", 3, 1.0},
        {"\n0x1.8p+", "%6lf%n", 7, 1.5}, {" 1e+2", "%lf%n", 5, 100.0}};
    for (const Case& test : cases) {
        double value = -9.0;
        int consumed = -1;
        const int result = sscanf_s_nid_postfix(test.input, test.format, &value, &consumed);
        if (result != 1 || consumed != test.consumed || value != test.value) {
            std::fprintf(stderr, "sscanf_s(\"%s\", \"%s\"): result %d, count %d, value %g; expected 1, %d, %g\n", test.input, test.format, result, consumed, value, test.consumed, test.value);
            Require(false);
        }
        float single = -9.0f;
        consumed = -1;
        const std::string format = std::string(test.format).replace(std::string(test.format).find('l'), 1, "");
        Require(ScanListS(test.input, format.c_str(), &single, &consumed) == 1 && consumed == test.consumed && single == static_cast<float>(test.value));
    }
    using Scanner = int (APS5_VABI*)(const char*, const char*, ...);
    for (const Scanner scan : {Scanner{sscanf_nid_postfix}, Scanner{ScanList}}) {
        for (const auto& [input, format, value, character, consumed] : {std::tuple{"1ez", "%lf%c%n", 1.0, 'z', 3}, std::tuple{"1e+ x", "%lf %c%n", 1.0, 'x', 5},
                 std::tuple{"0x1pq", "%lf%c%n", 1.0, 'q', 5}, std::tuple{"1E5", "%2lf%c%n", 1.0, '5', 3},
                 std::tuple{" \t1e+x", "%lf%c%n", 1.0, 'x', 6}, std::tuple{"\n0x1.8p+q", "%lf%c%n", 1.5, 'q', 9},
                 std::tuple{" \t1E5", "%2lf%c%n", 1.0, '5', 5}}) {
            double scanned = -9.0;
            char next = '?';
            int count = -7;
            Require(scan(input, format, &scanned, &next, &count) == 2 && scanned == value && next == character && count == consumed);
        }
    }
    for (const Scanner scan : {Scanner{sscanf_s_nid_postfix}, Scanner{ScanListS}}) {
        int value = -9;
        int consumed = -1;
        Require(scan(" \t1e+42", "%*3lf%d%n", &value, &consumed) == 1 && value == 42 && consumed == 7);
    }
    for (const char* input : {"e5", ".e1", "."}) {
        double value = -9.0;
        int consumed = -1;
        Require(sscanf_s_nid_postfix(input, "%lf%n", &value, &consumed) == 0 && consumed == -1 && value == -9.0);
    }
}

static int APS5_VABI PrintList(const char* format, ...) {
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, format);
    VaList list;
    std::memcpy(&list, args, sizeof(list));
    const int result = vprintf_nid_postfix(format, &list);
    __builtin_sysv_va_end(args);
    return result;
}

static void CheckPositionalUnknownConversion() {
    char output[32];
    for (const std::uint32_t gpOffset : {0u, 48u}) {
        VaList args = {gpOffset, 176u, nullptr, nullptr};
        const VaList original = args;
        for (const char* format : {"%1$C", "%2$C", "%1$hC"}) {
            Require(vsnprintf_nid_postfix(output, sizeof(output), format, &args) == 2 && std::strcmp(output, "%C") == 0);
            Require(std::memcmp(&args, &original, sizeof(args)) == 0);
        }
        Require(vsnprintf_nid_postfix(output, sizeof(output), "[%1$5C]", &args) == 7 && std::strcmp(output, "[   %C]") == 0);
        Require(std::memcmp(&args, &original, sizeof(args)) == 0);
    }
    Require(FormatList(output, sizeof(output), "%1$C%d", 7) == 3 && std::strcmp(output, "%C7") == 0);
}

static void CheckSecureCountBeforeInputFailure() {
    for (const auto scan : {sscanf_s_nid_postfix, ScanListS}) {
        int count = -7;
        int value = -7;
        Require(scan("", "%n%d", &count, &value) == 0 && count == 0 && value == -7);
        Require(scan("  ", "%*n%d", &value) == 0 && value == -7);
        Require(scan("", " %n%d", &count, &value) == 0 && value == -7);
    }
}

static void CheckIgnoredLengths() {
    CheckCharacterScanLengths();
    char output[96];
    Require(snprintf_nid_postfix(output, sizeof(output), "%Ld|%Lx|%Lu|%Lo", -1985229329, 0x89abcdefu, 0x89abcdefu, 0x89abcdefu) == 43 &&
        std::strcmp(output, "-1985229329|89abcdef|2309737967|21152746757") == 0);
    Require(snprintf_nid_postfix(output, sizeof(output), "[%5Ld][%-8.3Lx]", 0x41424344, 0x41424344) == 22 && std::strcmp(output, "[1094861636][41424344]") == 0);
    Require(snprintf_nid_postfix(output, sizeof(output), "%hhc%Lc%zc|%hhs|%Ls|%zs", 0x44, 0x45, 0x46, "ab", "ab", "ab") == 12 && std::strcmp(output, "DEF|ab|ab|ab") == 0);
    Require(snprintf_nid_postfix(output, sizeof(output), "%hf|%llf|%ze|%ja", 1.5, 1.5, 1.5, 1.5) == 39 && std::strcmp(output, "1.500000|1.500000|1.500000e+00|0x1.8p+0") == 0);
    Require(snprintf_nid_postfix(output, sizeof(output), "%hp|%Lp", reinterpret_cast<void*>(0x1234), reinterpret_cast<void*>(0x1234)) == 9 && std::strcmp(output, "1234|1234") == 0);
    struct { int count; int guard; } written = {-1, -1};
    Require(snprintf_nid_postfix(output, sizeof(output), "a%Ln", &written.count) == 1 && written.count == 1 && written.guard == -1);
}

static void CheckCountInWritableFormat() {
    using Formatter = int (APS5_VABI*)(char*, size_t, const char*, ...);
    for (const Formatter format : {&snprintf_nid_postfix, &FormatList}) {
        char counting[] = "%s%hhn|%d%n|%lln";
        char output[8];
        struct { signed char count; char guard; } first = {-1, '!'};
        int second = -1;
        long long third = -1;
        Require(format(output, 4, counting, "abc", &first.count, 42, &second, &third) == 7 && std::strcmp(output, "abc") == 0);
        Require(first.count == 3 && first.guard == '!' && second == 6 && third == 7);
    }
    char line[] = "count: %d%n\n";
    char output[16];
    int count = -1;
    Require(sprintf_nid_postfix(output, line, 7, &count) == 9 && count == 8 && std::strcmp(output, "count: 7\n") == 0);
    count = -1;
    Require(printf_nid_postfix(line, 7, &count) == 9 && count == 8);
}

static void CheckSizeLimits() {
    using Formatter = int (APS5_VABI*)(char*, size_t, const char*, ...);
    for (const Formatter format : {&snprintf_nid_postfix, &FormatList}) {
        char output[8];
        for (const std::size_t oversized : {static_cast<std::size_t>(INT_MAX) + 2, static_cast<std::size_t>(SIZE_MAX)}) {
            for (const bool wide : {false, true}) {
                std::memset(output, 'Z', sizeof(output));
                int consumed = -1;
                *__error_nid_postfix() = 0;
                const int result = wide ? format(output, oversized, "%ls%n", u"x", &consumed)
                                        : format(output, oversized, "x%n", &consumed);
                Require(result == 1 && *__error_nid_postfix() == 0 && std::strcmp(output, "x") == 0 && consumed == 1);
                Require(std::all_of(output + 2, output + sizeof(output), [](char value) { return value == 'Z'; }));
            }
        }
        for (const std::size_t capacity : {std::size_t{0}, std::size_t{1}, static_cast<std::size_t>(INT_MAX), static_cast<std::size_t>(INT_MAX) + 1}) {
            std::memset(output, 'Z', sizeof(output));
            *__error_nid_postfix() = 35;
            Require(format(output, capacity, "x") == 1 && *__error_nid_postfix() == 35);
            Require(output[0] == (capacity == 0 ? 'Z' : capacity == 1 ? '\0' : 'x'));
            const std::size_t written = capacity < 2 ? capacity : 2;
            if (capacity > 1) Require(output[1] == 0);
            Require(std::all_of(output + written, output + sizeof(output), [](char value) { return value == 'Z'; }));
        }
        Require(format(nullptr, 0, "x") == 1);
    }
}

static void CheckOrdinaryCharacterScans() {
#ifndef _WIN32
    using Scanner = int (APS5_VABI*)(const char*, const char*, ...);
    for (const Scanner scan : {sscanf_nid_postfix, ScanList}) {
        for (const char* input : {"", "a", "ab", "a b"}) {
            for (const unsigned width : {1u, 2u, 8u}) {
                const auto taken = std::min<std::size_t>(std::strlen(input), width);
                for (const bool suppress : {false, true}) {
                    std::array<char, 32> output;
                    output.fill('Z');
                    int count = -1;
                    const std::string format = std::string("%") + (suppress ? "*" : "") + std::to_string(width) + "c%n";
                    const int result = suppress ? scan(input, format.c_str(), &count) : scan(input, format.c_str(), output.data(), &count);
                    Require(result == (taken == 0 ? EOF : (suppress ? 0 : 1)) && count == (taken == 0 ? -1 : static_cast<int>(taken)));
                    const auto written = suppress ? 0 : taken;
                    Require(std::memcmp(output.data(), input, written) == 0);
                    for (std::size_t i = written; i < output.size(); ++i) Require(output[i] == 'Z');
                }
            }
        }
        std::array<char, 4> output{'Z', 'Z', 'Z', 'Z'};
        int first = -1, last = -1;
        Require(scan("", "%n%2c%n", &first, output.data(), &last) == 0 && first == 0 && last == -1 && output[0] == 'Z');
        Require(scan("7 a", "%d %2c%n", &first, output.data(), &last) == 2 && first == 7 && last == 3 && output[0] == 'a' && output[1] == 'Z');
        first = -1;
        Require(scan("a", "%2$2c%1$n", &first, output.data()) == 0 && first == -1);
        output.fill('Z');
        Require(scan("abc", "%2c%c%n", output.data(), output.data() + 2, &last) == 2 && last == 3 && std::memcmp(output.data(), "abcZ", 4) == 0);
        const struct { const char* width; int taken; } boundaries[] = {
            {"2147483647", 3}, {"2147483648", 1}, {"2147483649", 1}, {"4294967295", 1}, {"4294967296", 1}, {"4294967297", 1}, {"4294967298", 2},
            {"9223372036854775807", 1}, {"9223372036854775808", 1}, {"18446744073709551615", 1}, {"18446744073709551616", 1}, {"99999999999999999999999999999999", 1}
        };
        for (const auto& boundary : boundaries) {
            for (const bool suppress : {false, true}) {
                output.fill('Z');
                last = -1;
                const std::string format = std::string("%") + (suppress ? "*" : "") + boundary.width + "c%n";
                const int result = suppress ? scan("abc", format.c_str(), &last) : scan("abc", format.c_str(), output.data(), &last);
                Require(result == (suppress ? 0 : 1) && last == boundary.taken);
                const auto written = suppress ? 0 : boundary.taken;
                Require(std::memcmp(output.data(), "abc", written) == 0);
                for (std::size_t i = written; i < output.size(); ++i) Require(output[i] == 'Z');
            }
        }
    }
#endif
}

static bool CheckWidePrecision() {
    const char16_t input[] = u"A\u00e9\u20ac\U0001f600Z";
    const char* expected[] = {"", "A", "A", "A\xc3\xa9", "A\xc3\xa9", "A\xc3\xa9", "A\xc3\xa9\xe2\x82\xac",
        "A\xc3\xa9\xe2\x82\xac", "A\xc3\xa9\xe2\x82\xac", "A\xc3\xa9\xe2\x82\xac\xed\xa0\xbd",
        "A\xc3\xa9\xe2\x82\xac\xed\xa0\xbd", "A\xc3\xa9\xe2\x82\xac\xed\xa0\xbd"};
    bool correct = true;
    for (int precision = 0; precision < 12; ++precision) {
        char output[32];
        std::memset(output, '!', sizeof(output));
        const int count = snprintf_nid_postfix(output, sizeof(output), "%.*ls", precision, input);
        const auto expectedSize = std::strlen(expected[precision]);
        const bool matches = count == expectedSize && std::strcmp(output, expected[precision]) == 0 && output[expectedSize + 1] == '!';
        if (!matches) std::fprintf(stderr, "wide precision %d: expected %zu complete UTF-8 bytes, received %d\n", precision, expectedSize, count);
        correct &= matches;
    }
    if (!correct) return false;
    char output[32];
    Require(snprintf_nid_postfix(output, sizeof(output), "[%5.1ls]", u"\u00e9") == 7 && std::strcmp(output, "[     ]") == 0);
    Require(snprintf_nid_postfix(output, sizeof(output), "[%-5.2ls]", u"\u00e9") == 7 && std::strcmp(output, "[\xc3\xa9   ]") == 0);
    Require(FormatList(output, sizeof(output), "%.3ls", u"\U0001f600") == 3 && std::strcmp(output, "\xed\xa0\xbd") == 0);
    Require(FormatList(output, sizeof(output), "%ls", u"\U0001f600") == 6 && std::strcmp(output, "\xed\xa0\xbd\xed\xb8\x80") == 0);
    Require(FormatList(output, sizeof(output), "%ls[% u][% 4u][%+ lu][%- 3hhu][% x][%+o]", u"", 5u, 5u, 5ULL, 5u, 255u, 8u) == 25
        && std::strcmp(output, "[5][   5][5][5  ][ff][10]") == 0);
    Require(FormatList(output, sizeof(output), "%.*ls:%d", -1, u"\u00e9", 7) == 4 && std::strcmp(output, "\xc3\xa9:7") == 0);
    const char16_t bounded[] = {u'A', u'B'};
    Require(snprintf_nid_postfix(output, sizeof(output), "%.2ls", bounded) == 2 && std::strcmp(output, "AB") == 0);
    Require(snprintf_nid_postfix(nullptr, 0, "%.1ls", u"\u00e9") == 0);
    {
        bool faulted = false;
        try {
            snprintf_nid_postfix(nullptr, 32, "%.1ls", u"\u00e9");
        } catch (const GuestFaultError&) {
            faulted = true;
        }
        Require(faulted);
    }
    Require(snprintf_nid_postfix(nullptr, 0, "%d", 1) == 1);
    {
        bool faulted = false;
        try {
            snprintf_nid_postfix(nullptr, 32, "%d", 1);
        } catch (const GuestFaultError&) {
            faulted = true;
        }
        Require(faulted);
    }
    Require(snprintf_nid_postfix(output, sizeof(output), "%.1s", "\xc3\xa9") == 1 && static_cast<unsigned char>(output[0]) == 0xc3 && output[1] == 0);
    Require(FormatList(output, sizeof(output), "%S:%lc:%C:%d", u"\u00e9", 0x20ac, 0x41, 7) == 12 && std::strcmp(output, "\xc3\xa9:\xe2\x82\xac:%C:65") == 0);
    Require(snprintf_nid_postfix(output, sizeof(output), "%.*S", 3, u"\u00e9\u20ac") == 2 && std::strcmp(output, "\xc3\xa9") == 0);
    Require(snprintf_nid_postfix(output, sizeof(output), "[%ls]", static_cast<const char16_t*>(nullptr)) == 8 && std::strcmp(output, "[(null)]") == 0);
    Require(snprintf_nid_postfix(output, sizeof(output), "a%lcb%C", 0, 0) == 4 && std::strcmp(output, "ab%C") == 0);
    Require(snprintf_nid_postfix(output, sizeof(output), "%3lc|%-3lc|", 0, 0) == 2 && std::strcmp(output, "||") == 0);
    for (const char* format : {"%lc", "%.0lc", "%.1lc"})
        Require(snprintf_nid_postfix(output, sizeof(output), format, 0xe9) == 2 && std::strcmp(output, "\xc3\xa9") == 0);
    Require(snprintf_nid_postfix(output, sizeof(output), "%5lc|%-5lc|%5.1lc", 0xe9, 0xe9, 0xe9) == 17
        && std::strcmp(output, "   \xc3\xa9|\xc3\xa9   |   \xc3\xa9") == 0);
    Require(FormatList(output, sizeof(output), "%*.*lc", 5, 1, 0xe9) == 5 && std::strcmp(output, "   \xc3\xa9") == 0);
    Require(snprintf_nid_postfix(output, sizeof(output), "%3.0lc|%-3.1lc", 0, 0) == 1 && std::strcmp(output, "|") == 0);
    Require(snprintf_nid_postfix(output, sizeof(output), "%5C|%-3C|%hC%lC%#C", 0xe9) == 16 && std::strcmp(output, "   %C|%C |%C%C%C") == 0);
    Require(snprintf_nid_postfix(output, sizeof(output), "%C%d", 65) == 4 && std::strcmp(output, "%C65") == 0);
    Require(snprintf_nid_postfix(output, sizeof(output), "%hS|%lS|%5S", u"ab", u"c\u00e9", u"d") == 12 && std::strcmp(output, "ab|c\xc3\xa9|    d") == 0);
    Require(FormatList(output, sizeof(output), "%%ls:%2$d:%1$d", 3, 7) == 7 && std::strcmp(output, "%ls:7:3") == 0);
    Require(FormatList(output, sizeof(output), "%ls[%f][%+f][% F][%5.1e]", u"", -NAN, -NAN, NAN, -NAN) == 25
        && std::strcmp(output, "[-nan][-nan][ NAN][ -nan]") == 0);
    Require(FormatList(output, sizeof(output), "%ls[%-6g][%06a][%LG][%+f]", u"", NAN, -NAN, -static_cast<long double>(NAN), -INFINITY) == 28
        && std::strcmp(output, "[nan   ][  -nan][-NAN][-inf]") == 0);
    Require(FormatList(output, sizeof(output), "%ls[%+f][%8.3f|]", u"", NAN, -NAN) == 17 && std::strcmp(output, "[+nan][    -nan|]") == 0);
    for (std::size_t capacity = 0; capacity <= 6; ++capacity) {
        std::memset(output, '!', sizeof(output));
        int count = -1;
        Require(FormatList(capacity ? output : nullptr, capacity, "%ls%n", u"A\u00e9Z", &count) == 4 && count == 4);
        const auto copied = capacity == 0 ? 0 : std::min<std::size_t>(capacity - 1, 4);
        Require(std::memcmp(output, "A\xc3\xa9Z", copied) == 0 && output[capacity] == '!');
        if (capacity) Require(output[copied] == 0);
    }
    return correct;
}

static void CheckIntegerScanWidths() {
    int value = 7;
    *__error_nid_postfix() = 0;
    Require(sscanf_nid_postfix("2147483648", "%d", &value) == 1 && value == -2147483647 - 1 && *__error_nid_postfix() == 0);
    Require(sscanf_nid_postfix("0xFFFFFFFF", "%i", &value) == 1 && value == -1 && *__error_nid_postfix() == 0);
    Require(sscanf_nid_postfix("99999999999999999999", "%d", &value) == 1 && value == -1 && *__error_nid_postfix() == 34);
    unsigned unsignedValue = 7;
    Require(sscanf_nid_postfix("4294967296", "%u", &unsignedValue) == 1 && unsignedValue == 0);
    Require(sscanf_nid_postfix("100000001", "%x", &unsignedValue) == 1 && unsignedValue == 1);
    Require(sscanf_nid_postfix("40000000001", "%o", &unsignedValue) == 1 && unsignedValue == 1);
    short shortValue = 7;
    Require(sscanf_nid_postfix("5000000000", "%hd", &shortValue) == 1 && shortValue == -3584);
    signed char charValue = 7;
    Require(sscanf_nid_postfix("300", "%hhd", &charValue) == 1 && charValue == 44);
    Require(sscanf_nid_postfix("4294967295", "%u", &unsignedValue) == 1 && unsignedValue == 4294967295u);
    unsigned short unsignedShort = 7;
    Require(sscanf_nid_postfix("40000", "%hu", &unsignedShort) == 1 && unsignedShort == 40000);
    Require(sscanf_nid_postfix("70000", "%hu", &unsignedShort) == 1 && unsignedShort == 4464);
    Require(sscanf_nid_postfix("ffff", "%hx", &unsignedShort) == 1 && unsignedShort == 0xffff);
    unsigned char unsignedChar = 7;
    Require(sscanf_nid_postfix("200", "%hhu", &unsignedChar) == 1 && unsignedChar == 200);
    Require(sscanf_nid_postfix("300", "%hhu", &unsignedChar) == 1 && unsignedChar == 44);
    Require(sscanf_nid_postfix("377", "%hho", &unsignedChar) == 1 && unsignedChar == 255);
    *__error_nid_postfix() = 0;
    Require(sscanf_nid_postfix("-2147483649", "%d", &value) == 1 && value == 0x7fffffff && *__error_nid_postfix() == 0);
    Require(sscanf_nid_postfix("-1", "%u", &unsignedValue) == 1 && unsignedValue == 0xffffffffu && *__error_nid_postfix() == 0);
    Require(sscanf_nid_postfix("99999999999", "%x", &unsignedValue) == 1 && unsignedValue == 0x99999999u && *__error_nid_postfix() == 0);
    Require(sscanf_nid_postfix("70000", "%hd", &shortValue) == 1 && shortValue == 0x1170 && *__error_nid_postfix() == 0);
    long long quad = 0x5555555555555555ll;
    Require(sscanf_nid_postfix("9223372036854775808", "%lld", &quad) == 1 && quad == 0x7fffffffffffffffll && *__error_nid_postfix() == 34);
    unsigned long long unsignedQuad = 0x5555555555555555ull;
    *__error_nid_postfix() = 0;
    Require(sscanf_nid_postfix("18446744073709551616", "%llu", &unsignedQuad) == 1 && unsignedQuad == 0xffffffffffffffffull && *__error_nid_postfix() == 34);
    quad = 0x5555555555555555ll;
    *__error_nid_postfix() = 0;
    Require(sscanf_nid_postfix("5", "%qd", &quad) == 0 && quad == 0x5555555555555555ll && *__error_nid_postfix() == 0);
    int leading = 0;
    Require(sscanf_nid_postfix("7 5", "%d %qd", &leading, &quad) == 1 && leading == 7 && quad == 0x5555555555555555ll);
    leading = 0;
    Require(ScanList("7 5", "%d %qd", &leading, &quad) == 1 && leading == 7 && quad == 0x5555555555555555ll);
    char16_t quadWide[4] = {u'!', u'!', u'!', u'!'};
    Require(sscanf_nid_postfix("ab cd", "%qS", quadWide) == 0 && quadWide[0] == u'!');
    leading = 0;
    Require(sscanf_nid_postfix("%qd 9", "%%qd %d", &leading) == 1 && leading == 9);
    const char* const quadFormat = "%*3d %%q %[^q]%qd";
    Require(LibcDetail::FindQuadScanDirective(quadFormat) == quadFormat + 14);
    Require(LibcDetail::FindQuadScanDirective("%d %%qd %lld") == nullptr);
    int first = 7;
    int second = 7;
    int position = 0;
    Require(sscanf_nid_postfix("12 34", "%d %d%n", &first, &second, &position) == 2 && first == 12 && second == 34 && position == 5);
    value = 7;
    Require(sscanf_nid_postfix("x", "%d", &value) == 0 && value == 7);
    Require(sscanf_nid_postfix("1 x", "%d %d", &first, &value) == 1 && first == 1 && value == 7);
}

static int APS5_VABI PrintListS(char* buffer, size_t size, const char* format, ...) {
    __builtin_sysv_va_list args;
    __builtin_sysv_va_start(args, format);
    VaList list;
    std::memcpy(&list, args, sizeof(list));
    const int result = vsprintf_s_nid_postfix(buffer, size, format, &list);
    __builtin_sysv_va_end(args);
    return result;
}

static std::vector<std::pair<std::string, int>> terminatedCalls;

static void APS5_VABI RecordTerminated(const char* message, void* pointer, int error) {
    Require(pointer == nullptr);
    terminatedCalls.emplace_back(message, error);
}

static bool Reported(std::initializer_list<std::pair<const char*, int>> expected) {
    bool matches = terminatedCalls.size() == expected.size();
    size_t index = 0;
    for (const auto& [message, error] : expected) {
        if (!matches) break;
        matches = terminatedCalls[index].first == message && terminatedCalls[index].second == error;
        ++index;
    }
    terminatedCalls.clear();
    return matches;
}

static void CheckTerminatedFormat() {
    constexpr size_t rsizeMax = (size_t{1} << 61) - 1;
    void* previous = set_constraint_handler_s_nid_postfix(reinterpret_cast<void*>(RecordTerminated));
    char buffer[16];
    const auto holds = [&](const char* expected, size_t size) { return std::memcmp(buffer, expected, size) == 0; };
    for (const bool listed : {false, true}) {
        const std::string name = listed ? "vsprintf_s" : "sprintf_s";
        const auto bad = name + ": bad argument";
        const auto badFormat = name + ": bad format argument";
        const auto overflow = name + ": buffer overflow";
        const auto print = [&](char* destination, size_t size, const char* format, auto... args) {
            if (destination == buffer) std::memset(buffer, '~', sizeof(buffer));
            return listed ? PrintListS(destination, size, format, args...) : sprintf_s_nid_postfix(destination, size, format, args...);
        };
        Require(print(buffer, 16, "ab%d", 7) == 3 && holds("ab7\0~", 5) && Reported({}));
        Require(print(buffer, 4, "ab%d", 7) == 3 && holds("ab7\0~", 5) && Reported({}));
        Require(print(buffer, 1, "") == 0 && holds("\0~", 2) && Reported({}));
        Require(print(buffer, rsizeMax, "a") == 1 && holds("a\0~", 3) && Reported({}));
        Require(print(buffer, 3, "ab%d", 7) == 0 && holds("\0b~", 3) && Reported({{overflow.c_str(), 34}}));
        Require(print(buffer, 1, "ab%d", 7) == 0 && holds("\0~", 2) && Reported({{overflow.c_str(), 34}}));
        for (const size_t size : {size_t{0}, rsizeMax + 1, SIZE_MAX}) {
            Require(print(buffer, size, "ab%d", 7) == 0 && holds("~", 1) && Reported({{bad.c_str(), 22}}));
        }
        Require(print(nullptr, 16, "ab%d", 7) == 0 && Reported({{bad.c_str(), 22}}));
        Require(print(buffer, 16, nullptr) == 0 && holds("\0~", 2) && Reported({{badFormat.c_str(), 22}}));
        int written = -7;
        Require(print(buffer, 16, "ab%n", &written) == 0 && holds("\0b~", 3) && written == -7 && Reported({{"printf_s: %n disallowed", 22}}));
        Require(print(buffer, 16, "a%s", static_cast<const char*>(nullptr)) == 0 && holds("\0~", 2) && Reported({{"printf_s: bad %s argument", 22}}));
        Require(print(buffer, 2, "abc%n", &written) == 0 && holds("\0~", 2) && terminatedCalls.size() == 2 && terminatedCalls.back().first == overflow &&
            terminatedCalls.back().second == 34);
        terminatedCalls.clear();
    }
    set_constraint_handler_s_nid_postfix(previous);
}



static void CheckSecureFormat() {
    constexpr size_t rsizeMax = SIZE_MAX >> 1;
    char buffer[16];
    std::memset(buffer, '!', sizeof(buffer));
    Require(FormatListS(buffer, 5, "%s", "abcdef") == 6 && std::strcmp(buffer, "abcd") == 0 && buffer[5] == '!');
    Require(snprintf_s_nid_postfix(buffer, 5, "%d-%ls", 42, u"abcd") == 7 && std::strcmp(buffer, "42-a") == 0);
    Require(FormatListS(buffer, 1, "%x", 0xabcu) == 3 && buffer[0] == 0);
    Require(snprintf_s_nid_postfix(buffer, sizeof(buffer), "") == 0 && buffer[0] == 0);
    Require(snprintf_s_nid_postfix(buffer, sizeof(buffer), "%zf|%Ld", 1.5, 12) == 11 && std::strcmp(buffer, "1.500000|12") == 0);
    Require(snprintf_s_nid_postfix(buffer, sizeof(buffer), "%hhf", 0.5) == 8 && std::strcmp(buffer, "0.500000") == 0);
    char pointerText[32];
    snprintf_s_nid_postfix(pointerText, sizeof(pointerText), "%p", reinterpret_cast<void*>(0x1234));
    Require(snprintf_s_nid_postfix(buffer, sizeof(buffer), "%hp", reinterpret_cast<void*>(0x1234)) == static_cast<int>(std::strlen(pointerText)) && std::strcmp(buffer, pointerText) == 0);
    buffer[0] = 'x';
    Require(FormatListS(buffer, sizeof(buffer), nullptr) < 0 && buffer[0] == 0);
    Require(FormatListS(nullptr, sizeof(buffer), "a") < 0 && snprintf_s_nid_postfix(nullptr, sizeof(buffer), "a") < 0);
    buffer[0] = 'x';
    Require(FormatListS(buffer, 0, "a") < 0 && snprintf_s_nid_postfix(buffer, 0, "a") < 0 && buffer[0] == 'x');
    Require(FormatListS(buffer, rsizeMax + 1, "a") < 0 && snprintf_s_nid_postfix(buffer, rsizeMax + 1, "a") < 0 && buffer[0] == 'x');
    int written = -7;
    Require(FormatListS(buffer, sizeof(buffer), "ab%n", &written) < 0 && buffer[0] == 0 && written == -7);
    buffer[0] = 'x';
    Require(snprintf_s_nid_postfix(buffer, sizeof(buffer), "ab%hhn", &written) < 0 && buffer[0] == 0 && written == -7);
    buffer[0] = 'x';
    Require(FormatListS(buffer, sizeof(buffer), "a%s", static_cast<const char*>(nullptr)) < 0 && buffer[0] == 0);
    buffer[0] = 'x';
    Require(snprintf_s_nid_postfix(buffer, sizeof(buffer), "a%ls", static_cast<const char16_t*>(nullptr)) < 0 && buffer[0] == 0);
    buffer[0] = 'x';
    Require(FormatListS(buffer, sizeof(buffer), "%2$s%1$S", static_cast<const char16_t*>(nullptr), "a") < 0 && buffer[0] == 0);
    Require(snprintf_s_nid_postfix(buffer, sizeof(buffer), "%.0s|%c", "", 'z') == 2 && std::strcmp(buffer, "|z") == 0);
    Require(FormatListS(buffer, sizeof(buffer), "[%y][%-4k]", 1) == 10 && std::strcmp(buffer, "[%y][%k  ]") == 0);
    Require(printf_s_nid_postfix(nullptr) == -1);
    Require(printf_s_nid_postfix("ab%n", &written) == -1 && written == -7);
    Require(printf_s_nid_postfix("a%s", static_cast<const char*>(nullptr)) == -1);
    Require(printf_s_nid_postfix("printf_s: %d %.1f\n", 7, 2.5) == 16);
}

static void CheckScanInputFailureErrno() {
    const int previousError = *__error_nid_postfix();
    for (const auto scan : {sscanf_nid_postfix, ScanList}) {
        for (const int savedError : {0, 22, 97}) {
            for (const char* input : {"", " ", "   "}) {
                std::array<char, 8> word;
                word.fill('!');
                *__error_nid_postfix() = savedError;
                Require(scan(input, "%s", word.data()) == EOF && *__error_nid_postfix() == savedError);
                Require(std::all_of(word.begin(), word.end(), [](char value) { return value == '!'; }));
                int number = 123;
                *__error_nid_postfix() = savedError;
                Require(scan(input, "%d", &number) == EOF && number == 123 && *__error_nid_postfix() == savedError);
                float floating = 1.0f;
                *__error_nid_postfix() = savedError;
                Require(scan(input, "%f", &floating) == EOF && floating == 1.0f && *__error_nid_postfix() == savedError);
                *__error_nid_postfix() = savedError;
                Require(scan(input, "%*s") == EOF && *__error_nid_postfix() == savedError);
            }
        }
        float floating = 0.0f;
        *__error_nid_postfix() = 97;
        Require(scan("1e99999", "%f", &floating) == 1 && std::isinf(floating) && *__error_nid_postfix() == 34);
    }
    *__error_nid_postfix() = previousError;
}

static int consoleScanHandlerCalls = 0;
static void APS5_VABI CountConsoleScanHandler(const char*, void*, int) { ++consoleScanHandlerCalls; }

static void CheckConsoleScanSizes() {
    void* const previous = set_constraint_handler_s_nid_postfix(reinterpret_cast<void*>(&CountConsoleScanHandler));
    char area[32];
    char second[32];
    const auto reset = [&] {
        std::memset(area, 0x7e, sizeof(area));
        std::memset(second, 0x7e, sizeof(second));
        consoleScanHandlerCalls = 0;
    };
    const auto text = [&](const char* expected) {
        const std::size_t length = std::strlen(expected);
        return std::memcmp(area, expected, length) == 0 && static_cast<unsigned char>(area[length]) == 0x7e;
    };
    int value = -1;
    reset();
    Require(ScanListS("12 abcdef", "%d %s", &value, area, std::size_t{4}) == 1 && value == 12 && text("abcd") && consoleScanHandlerCalls == 0);
    reset();
    Require(ScanListS("abc", "%s", area, std::size_t{4}) == 1 && std::memcmp(area, "abc\0\x7e", 5) == 0);
    reset();
    Require(ScanListS("abcd", "%s", area, std::size_t{4}) == 0 && text("abcd") && consoleScanHandlerCalls == 0);
    reset();
    Require(ScanListS("abcdef]", "%[a-z]", area, std::size_t{3}) == 0 && text("abc") && consoleScanHandlerCalls == 0);
    reset();
    Require(ScanListS("A", "%5c", area, std::size_t{2}) == 1 && text("A"));
    reset();
    Require(ScanListS("ABCDE", "%5c", area, std::size_t{2}) == 1 && text("AB"));
    for (const char* format : {"%5c%1c", "%2c%1c"}) {
        reset();
        Require(ScanListS("ABCDEFG", format, area, std::size_t{2}, second, std::size_t{1}) == 2 && text("AB") && second[0] == 'C' && static_cast<unsigned char>(second[1]) == 0x7e);
    }
    reset();
    value = -1;
    Require(ScanListS("", "%d", &value) == EOF && value == -1);
    reset();
    Require(ScanListS("", "%s", area, std::size_t{4}) == EOF && static_cast<unsigned char>(area[0]) == 0x7e);
    reset();
    Require(ScanListS("ab", "%s", area, std::size_t{0x1fffffffffffffffull}) == 1 && std::memcmp(area, "ab\0\x7e", 4) == 0 && consoleScanHandlerCalls == 0);
    reset();
    Require(ScanListS("ab", "%s", area, std::size_t{0x2000000000000000ull}) == -23 && static_cast<unsigned char>(area[0]) == 0x7e && consoleScanHandlerCalls == 1);
    reset();
    Require(ScanListS("ab", "%s", area, std::size_t{0}) == 0 && static_cast<unsigned char>(area[0]) == 0x7e && consoleScanHandlerCalls == 0);
    reset();
    Require(ScanListS("ab", "%s", static_cast<char*>(nullptr), std::size_t{4}) == -23 && consoleScanHandlerCalls == 1);
    reset();
    Require(ScanListS("ab", nullptr) == EOF && consoleScanHandlerCalls == 1);
    set_constraint_handler_s_nid_postfix(previous);
}

__attribute__((noinline)) static void APS5_VABI RunChecks() {
    CheckScanInputFailureErrno();
    char buffer[1024];
    Require(FormatList(buffer, sizeof(buffer), "Mount requested: %d", 0) == 18);
    Require(std::strcmp(buffer, "Mount requested: 0") == 0);
    for (int index = 0; index < 10000; ++index) {
        snprintf_nid_postfix(buffer, sizeof(buffer), "%d %d %d %d %d %d %d %d", 1, 2, 3, 4, 5, 6, 7, 8);

        Require(std::strcmp(buffer, "1 2 3 4 5 6 7 8") == 0);
        FormatList(buffer, sizeof(buffer), "%.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f %d", 1., 2., 3., 4., 5., 6., 7., 8., 9., 10., 11);
        Require(std::strcmp(buffer, "1.0 2.0 3.0 4.0 5.0 6.0 7.0 8.0 9.0 10.0 11") == 0);
        snprintf_nid_postfix(buffer, sizeof(buffer), "%ld %lu %lld %zu %td %jd", -4294967297LL, 4294967297ULL, -5LL, 7ULL, -8LL, 9LL);

        Require(std::strcmp(buffer, "-4294967297 4294967297 -5 7 -8 9") == 0);
        snprintf_nid_postfix(buffer, sizeof(buffer), "%s:%*.*f:%d", "test", -8, 2, 1.25, 7);

        Require(std::strcmp(buffer, "test:1.25    :7") == 0);
        FormatList(buffer, sizeof(buffer), "%d %d %d %d %d %d %d %.3Lf %.1f", 1, 2, 3, 4, 5, 6, 7, 1.125L, 2.5);
        Require(std::strcmp(buffer, "1 2 3 4 5 6 7 1.125 2.5") == 0);
    }
    snprintf_nid_postfix(buffer, sizeof(buffer), "%.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f", 1., 2., 3., 4., 5., 6., 7., 8., 9., 10.);

    Require(std::strcmp(buffer, "1.0 2.0 3.0 4.0 5.0 6.0 7.0 8.0 9.0 10.0") == 0);
    snprintf_nid_postfix(buffer, sizeof(buffer), "%.3Lf %d %.1f", 1.125L, 7, 2.5);

    Require(std::strcmp(buffer, "1.125 7 2.5") == 0);
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "%'d|%'u|%'.2f|%'-8ld|%'+05d|%'g") == 31);
    Require(std::strcmp(buffer, "%'d|%'u|%'.2f|%'-8ld|%'+05d|%'g") == 0);
    Require(FormatList(buffer, sizeof(buffer), "[%6'd][%-6'd]") == 18 && std::strcmp(buffer, "[    %'d][%'    d]") == 0);
    Require(FormatList(buffer, sizeof(buffer), "%'d %ls|%d", u"x", 7) == 7 && std::strcmp(buffer, "%'d x|7") == 0);
    Require(FormatList(buffer, sizeof(buffer), "[%5k][%-4y][% +#0-7k][%.2k][%*k]", 11) == 39 && std::strcmp(buffer, "[   %k][%y  ][%k     ][%k][         %k]") == 0);
    Require(sprintf_nid_postfix(buffer, "%2$s %1$d %2$s", 7, "x") == 5 && std::strcmp(buffer, "x 7 x") == 0);
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "%3$.1Lf|%2$.2f|%1$hhd|%4$s", 257, 2.5, 1.5L, "end") == 14);
    Require(std::strcmp(buffer, "1.5|2.50|1|end") == 0);
    Require(sprintf_nid_postfix(buffer, "%9$d%8$d%7$d%6$d%5$d%4$d%3$d%2$d%1$d", 1, 2, 3, 4, 5, 6, 7, 8, 9) == 9 && std::strcmp(buffer, "987654321") == 0);
    Require(FormatList(buffer, sizeof(buffer), "%11$d %10$g %9$g %8$g %7$g %6$g %5$g %4$g %3$g %2$g %1$g", 1., 2., 3., 4., 5., 6., 7., 8., 9., 10., 11) == 23 &&
        std::strcmp(buffer, "11 10 9 8 7 6 5 4 3 2 1") == 0);
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "[%1$*2$.*3$f][%1$-*2$.1f][%4$*2$c]", 3.5, 7, 2, 'z') == 27);
    Require(std::strcmp(buffer, "[   3.50][3.5    ][      z]") == 0);
    Require(sprintf_nid_postfix(buffer, "[%2$*1$d][%2$.*1$d]", -4, 5) == 9 && std::strcmp(buffer, "[5   ][5]") == 0);
    Require(sprintf_nid_postfix(buffer, "[%1$*2$d]", 5, 3) == 5 && std::strcmp(buffer, "[  5]") == 0);
    Require(FormatList(buffer, sizeof(buffer), "%2$ls|%1$lc|%3$d", 0x41, u"\u00e9", 7) == 6 && std::strcmp(buffer, "\xc3\xa9|A|7") == 0);
    Require(FormatList(buffer, sizeof(buffer), "%2$d %d %ls|%*5$d|%1$d", 1, 2, 3, u"x", 4) == 12 && std::strcmp(buffer, "2 3 x|   4|1") == 0);
    Require(FormatList(buffer, sizeof(buffer), "[%*3$d]%ls", 5, u"", 3) == 5 && std::strcmp(buffer, "[  5]") == 0);
    Require(FormatList(buffer, sizeof(buffer), "%100$d %2$d%1$ls", u"", 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 100) == 4 && std::strcmp(buffer, "99 1") == 0);
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "%3$d", 1, 2, 3) == 1 && std::strcmp(buffer, "3") == 0);
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "%1$d %3$d", 1, 2, 3) == 3 && std::strcmp(buffer, "1 3") == 0);
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "%0$d", 1) == 3 && std::strcmp(buffer, "%$d") == 0);
    Require(FormatList(buffer, sizeof(buffer), "%99$d", 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 100) == 2 && std::strcmp(buffer, "99") == 0);
    Require(FormatList(buffer, sizeof(buffer), "%1$d %100$d", 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 100) == 5 && std::strcmp(buffer, "1 100") == 0);
    Require(sprintf_nid_postfix(buffer, "%2$s", 1, "x") == 1 && std::strcmp(buffer, "x") == 0);
    Require(printf_nid_postfix("%2$d\n", 1, 2) == 2 && PrintList("%3$d\n", 1, 2, 3) == 2 && fprintf_nid_postfix(&_Stdout_nid_postfix, "%1$d %3$d\n", 1, 2, 3) == 4);
#if defined(__GLIBC__)
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "%2$d %1$d %d", 1, 2) == 5 && std::strcmp(buffer, "2 1 1") == 0);
#endif
    char expected[1024];
    std::snprintf(expected, sizeof(expected), "%#08x %.3e %a %g %llx", 42u, 1.25, 1.25, 1.25,
        static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(buffer)));
    snprintf_nid_postfix(buffer, sizeof(buffer), "%#08x %.3e %a %g %p", 42u, 1.25, 1.25, 1.25, static_cast<void*>(buffer));

    Require(std::strcmp(buffer, expected) == 0);
    char pointers[128];
    const auto address = [](std::uintptr_t value) { return reinterpret_cast<void*>(value); };
    Require(snprintf_nid_postfix(pointers, sizeof(pointers), "%p|%p|%p", address(0), address(0x1234), address(0xdeadbeef12)) == 17 &&
        std::strcmp(pointers, "0|1234|deadbeef12") == 0);
    Require(snprintf_nid_postfix(pointers, sizeof(pointers), "[%p][%5p][%-5p][%05p][%.8p][%10.6p][%.0p]",
        address(0x1234), address(0x1234), address(0x1234), address(0x1234), address(0x1234), address(0x1234), address(0)) == 51 &&
        std::strcmp(pointers, "[1234][ 1234][1234 ][01234][00001234][    001234][]") == 0);
    Require(snprintf_nid_postfix(pointers, sizeof(pointers), "[%#p][%+p][% p][%lp][%20p][%-20p]",
        address(0x1234), address(0x1234), address(0x1234), address(0x1234), address(0x1234), address(0x1234)) == 68 &&
        std::strcmp(pointers, "[1234][1234][1234][1234][                1234][1234                ]") == 0);
    Require(snprintf_nid_postfix(pointers, sizeof(pointers), "[%08p][%.6p][%8p]", address(0x1a), address(0x1a), address(0xf)) == 28 &&
        std::strcmp(pointers, "[0000001a][00001a][       f]") == 0);
    Require(snprintf_nid_postfix(pointers, sizeof(pointers), "[%*p][%-*p]", 6, address(0x1a), -6, address(0x1a)) == 16 &&
        std::strcmp(pointers, "[    1a][1a    ]") == 0);
    Require(FormatList(pointers, sizeof(pointers), "%2$p:%1$d", 7, address(0)) == 3 && std::strcmp(pointers, "0:7") == 0);
    Require(snprintf_nid_postfix(pointers, 6, "%p", address(0xabcdef)) == 6 && std::strcmp(pointers, "abcde") == 0);
    Require(snprintf_nid_postfix(pointers, sizeof(pointers), "%p", address(0xffffffffffffffffull)) == 16 &&
        std::strcmp(pointers, "ffffffffffffffff") == 0);
    snprintf_nid_postfix(buffer, sizeof(buffer), "%.*s", -1, "unlimited");

    Require(std::strcmp(buffer, "unlimited") == 0);
    buffer[5] = '!';
    Require(snprintf_nid_postfix(buffer, 5, "%s", "abcdef") == 6);
    Require(std::strcmp(buffer, "abcd") == 0 && buffer[5] == '!');
    Require(snprintf_nid_postfix(nullptr, 0, "%s:%d", "abcdef", 123) == 10);
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "[%s]", static_cast<const char*>(nullptr)) == 8 && std::strcmp(buffer, "[(null)]") == 0);
    const char* none = nullptr;
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "[%.3s][%.0s][%8.2s][%-8.2s]", none, none, none, none) == 36 &&
        std::strcmp(buffer, "[(null)][(null)][  (null)][(null)  ]") == 0);
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "[%.*s][%.*s][%.10s]", 0, none, 2, none, none) == 24 &&
        std::strcmp(buffer, "[(null)][(null)][(null)]") == 0);
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "[%.3s][%.*s][%8.2s]", "abcdef", 0, "abcdef", "abcdef") == 17 &&
        std::strcmp(buffer, "[abc][][      ab]") == 0);
    Require(FormatList(buffer, sizeof(buffer), "[%.*s]", 4, none) == 8 && std::strcmp(buffer, "[(null)]") == 0);
    Require(FormatList(buffer, sizeof(buffer), "%2$.3s:%1$d", 7, none) == 8 && std::strcmp(buffer, "(null):7") == 0);
    Require(sprintf_nid_postfix(buffer, "%.2s", none) == 6 && std::strcmp(buffer, "(null)") == 0);
    buffer[0] = 'x';
    Require(snprintf_nid_postfix(buffer, 1, "%d", 123) == 3 && buffer[0] == 0);
    Require(sprintf_nid_postfix(buffer, "%hhd %hhu %hd %hu %%", 255, 257, 65535, 65537) == 11);
    Require(std::strcmp(buffer, "-1 1 -1 1 %") == 0);
    Require(sprintf_nid_postfix(buffer, "[%#.0o][%#.o][%#5.0o][%-#4.0o][%#.*o][%#.0o][%.0o][%#o][%#.3o]", 0u, 0u, 0u, 0u, 0, 0u, 8u, 0u, 0u, 0u) == 37);
    Require(std::strcmp(buffer, "[0][0][    0][0   ][0][010][][0][000]") == 0);
    Require(FormatList(buffer, sizeof(buffer), "[%#.0lo][%#.0hho][%#.0x]", 0ull, 0u, 0u) == 8 && std::strcmp(buffer, "[0][0][]") == 0);
    Require(FormatList(buffer, sizeof(buffer), "[%#.0o][%ls]", 0u, u"x") == 6 && std::strcmp(buffer, "[0][x]") == 0);
    Require(sprintf_nid_postfix(buffer, "%d %d %d %d %d %d", 1, 2, 3, 4, 5, 6) == 11);
    Require(std::strcmp(buffer, "1 2 3 4 5 6") == 0);
    int first = 0, second = 0, third = 0, fourth = 0, fifth = 0, sixth = 0;
    char word[16] = {};
    double real = 0.0;
    Require(sscanf_nid_postfix("1 2 3 4 5 6 seven 8.5", "%d %d %d %d %d %d %15s %lf",
        &first, &second, &third, &fourth, &fifth, &sixth, word, &real) == 8);
    Require(first == 1 && second == 2 && third == 3 && fourth == 4 && fifth == 5 && sixth == 6);
    Require(std::strcmp(word, "seven") == 0 && real == 8.5);
    int binary = -1, binaryEnd = -1;
    char binaryRest[8] = {};
    Require(sscanf_nid_postfix("0b101", "%i%n%7s", &binary, &binaryEnd, binaryRest) == 2);
    Require(binary == 0 && binaryEnd == 1 && std::strcmp(binaryRest, "b101") == 0);
    Require(ScanList(" -0B11", "%i", &binary) == 1 && binary == 0);
    Require(ScanListS("0b1", "%i", &binary) == 1 && binary == 0);
    {
        int count = -7;
        int value = -9;
        Require(ScanListS("\x80", "\x80%n", &count) == 0 && count == -7);
        Require(ScanListS("\xc3\xa9", "\xc3\xa9%n", &count) == 0 && count == -7);
        Require(ScanListS("", "\x80%n", &count) == 0 && count == -7);
        Require(ScanListS(" \x80", " \x80%n", &count) == 0 && count == -7);
        Require(ScanListS("5\x80", "%d\x80%n", &value, &count) == 1 && value == 5 && count == -7);
        Require(ScanListS("\x7f", "\x7f%n", &count) == 0 && count == 1);
    }
    unsigned int hexWrap = 0;
    unsigned short shortWrap = 0;
    unsigned char byteWrap = 0;
    *__error_nid_postfix() = 7;
    Require(ScanListS("61439ebdf", "%x", &hexWrap) == 1 && hexWrap == 0x1439ebdfu && *__error_nid_postfix() == 7);
    Require(ScanListS("-eb371ade9", "%hx", &shortWrap) == 1 && shortWrap == 0x5217 && *__error_nid_postfix() == 7);
    Require(ScanListS("867259ccd", "%hhX", &byteWrap) == 1 && byteWrap == 0xcd && *__error_nid_postfix() == 7);
    {
        const struct {
            const char* input;
            const char* format;
            int result;
        } prefixes[] = {
            {"0x", "%x", -1}, {" 0X", "%X", -1}, {"0x1", "%2x", -1}, {"0x", "%i", -1}, {"0x", "%p", -1},
            {"0xg", "%x", 0}, {"-0x", "%x", 0}, {"+0xz", "%x", 0}, {"-0x1", "%3x", 0}, {"0xg", "%i", 0}, {"0xg", "%p", 0},
            {"0x", "%f", 0}, {"0x.", "%f", 0}, {"0xp1", "%a", 0}, {"0x", "%2f", 0}, {"0x.8", "%3f", 0}, {"-0x", "%g", 0},
        };
        for (const auto& item : prefixes) {
            unsigned char stored[16];
            std::memset(stored, 0x55, sizeof(stored));
            int count = -7;
            const std::string format = std::string(item.format) + "%n";
            Require(ScanListS(item.input, format.c_str(), stored, &count) == item.result && count == -7 && stored[0] == 0x55);
        }
        unsigned int hex = 0;
        int count = -7;
        Require(ScanListS("0x1", "%1x%n", &hex, &count) == 1 && hex == 0 && count == 1);
        Require(ScanListS("0x1f", "%x%n", &hex, &count) == 1 && hex == 0x1f && count == 4);
        float point = 0;
        Require(ScanListS("0x.8", "%f%n", &point, &count) == 1 && point == 0.5f && count == 4);
        int first = 0;
        Require(ScanListS("5 0x", "%d %x", &first, &hex) == 1 && first == 5);
        Require(ScanListS("0x 7", "%*x %d", &first) == 0);
        for (const char* input : {"nan", "-nan", "-NaN", "-nan(0x5)", "+nan"}) {
            float single = 0;
            double wide = 0;
            unsigned char extended[16];
            std::memset(extended, 0x55, sizeof(extended));
            Require(ScanListS(input, "%f", &single) == 1 && std::bit_cast<std::uint32_t>(single) == 0x7fc00000u);
            Require(ScanListS(input, "%lf", &wide) == 1 && std::bit_cast<std::uint64_t>(wide) == 0x7ff8000000000000ull);
            Require(ScanListS(input, "%Lf", extended) == 1);
            std::uint64_t mantissa = 0;
            std::uint16_t exponent = 0;
            std::memcpy(&mantissa, extended, 8);
            std::memcpy(&exponent, extended + 8, 2);
            Require(mantissa == 0xc000000000000000ull && exponent == 0x7fff);
            Require(std::all_of(extended + 10, extended + 16, [](unsigned char byte) { return byte == 0x55; }));
        }
        const struct {
            const char* input;
            const char* format;
            int expected;
        } ranges[] = {
            {"1e40", "%e", 7}, {"1e-50", "%e", 7}, {"0x1p200", "%a", 7}, {"1e400", "%le", 7}, {"1e-320", "%le", 7},
            {"0x1p20000", "%La", 7}, {"1e5000", "%Le", 34}, {"1e-5000", "%Lg", 34},
        };
        for (const auto& item : ranges) {
            unsigned char stored[16];
            *__error_nid_postfix() = 7;
            Require(ScanListS(item.input, item.format, stored) == 1 && *__error_nid_postfix() == item.expected);
        }
    }
    Require(sscanf_nid_postfix("0x1f", "%i", &binary) == 1 && binary == 31);
    for (const char* format : {"%hls", "%lhs", "%llls", "%jls", "%lLs", "%5y", "%k"}) {
        for (const char* input : {"ab", ""}) {
            char bytes[8];
            std::fill(bytes, bytes + sizeof(bytes), '!');
            Require(ScanListS(input, format, bytes, std::size_t{8}) == 0);
            Require(std::all_of(bytes, bytes + sizeof(bytes), [](char value) { return value == '!'; }));
        }
    }
#ifdef _WIN32
    {
        const struct {
            const char* input;
            const char* format;
            int result;
        } prefixes[] = {
            {"0x", "%x", EOF}, {" 0X", "%X", EOF}, {"0x1", "%2x", EOF}, {"0x", "%i", EOF}, {"0x", "%p", EOF},
            {"0xg", "%x", 0}, {"-0x", "%x", 0}, {"+0xz", "%x", 0}, {"-0x1", "%3x", 0}, {"0xg", "%i", 0}, {"0xg", "%p", 0},
            {"0x", "%lx", EOF}, {"0x1", "%2llX", EOF}, {"0x", "%lli", EOF},
            {"0xg", "%lx", 0}, {"-0x1", "%3llX", 0}, {"0xg", "%lli", 0},
        };
        for (const auto scan : {sscanf_nid_postfix, ScanList}) {
            for (const auto& item : prefixes) {
                alignas(std::uint64_t) std::array<unsigned char, 16> stored;
                stored.fill(0x55);
                int count = -7;
                const std::string format = std::string(item.format) + "%n";
                const int result = scan(item.input, format.c_str(), stored.data(), &count);
                if (result != item.result || count != -7 || !std::all_of(stored.begin(), stored.end(), [](unsigned char value) { return value == 0x55; })) {
                    std::fprintf(stderr, "Plain scan of \"%s\" with \"%s\": result %d, expected %d, count %d\n", item.input, format.c_str(), result, item.result, count);
                    Require(false);
                }
            }
            for (const char* format : {"%x%n", "%X%n"}) {
                unsigned int hex = 0x55555555u;
                int count = -7;
                Require(scan("0X1f", format, &hex, &count) == 1 && hex == 0x1f && count == 4);
            }
            for (const char* format : {"%lx%n", "%llX%n"}) {
                std::uint64_t hex = 0x5555555555555555ull;
                int count = -7;
                Require(scan("0x123456789abcdef0", format, &hex, &count) == 1 && hex == 0x123456789abcdef0ull && count == 18);
            }
            unsigned int hex = 0x55555555u;
            int count = -7;
            Require(scan("0x1", "%1x%n", &hex, &count) == 1 && hex == 0 && count == 1);
            int integer = -7;
            count = -7;
            Require(scan("0x1f", "%i%n", &integer, &count) == 1 && integer == 31 && count == 4);
            void* pointer = reinterpret_cast<void*>(0x55);
            count = -7;
            Require(scan("0x1f", "%p%n", &pointer, &count) == 1 && reinterpret_cast<std::uintptr_t>(pointer) == 0x1f && count == 4);
            integer = -7;
            hex = 0x55555555u;
            count = -7;
            Require(scan("5 0x", "%d %x%n", &integer, &hex, &count) == 1 && integer == 5 && hex == 0x55555555u && count == -7);
            integer = -7;
            Require(scan("0x 7", "%*x %d%n", &integer, &count) == 0 && integer == -7 && count == -7);
            Require(scan("0x1f 7", "%*x %d%n", &integer, &count) == 1 && integer == 7 && count == 6);
        }
    }
    {
        const struct {
            const char* input;
            const char* format;
            std::size_t bytes;
            int classification;
            int error;
        } ranges[] = {
            {"1e39", "%f", sizeof(float), FP_INFINITE, 7},
            {"1e-50", "%e", sizeof(float), FP_ZERO, 7},
            {"1e5000", "%e", sizeof(float), FP_INFINITE, 34},
            {"1e-5000", "%f", sizeof(float), FP_ZERO, 34},
            {"1e400", "%lf", sizeof(double), FP_INFINITE, 7},
            {"1e-400", "%le", sizeof(double), FP_ZERO, 7},
            {"1e5000", "%Lf", 10, FP_INFINITE, 34},
            {"1e-5000", "%Le", 10, FP_ZERO, 34},
            {"0x1p200", "%a", sizeof(float), FP_INFINITE, 7},
            {"1.25", "%g", sizeof(float), FP_NORMAL, 7},
            {"1.25", "%lG", sizeof(double), FP_NORMAL, 7},
            {"1.25", "%Lf", 10, FP_NORMAL, 7},
            {"1e-4950", "%Lf", 10, FP_SUBNORMAL, 7},
        };
        const int previousError = *__error_nid_postfix();
        for (const auto scan : {sscanf_nid_postfix, ScanList}) {
            for (const auto& item : ranges) {
                alignas(long double) std::array<unsigned char, 16> stored;
                stored.fill(0x55);
                int count = -7;
                const std::string format = std::string(item.format) + "%n";
                *__error_nid_postfix() = 7;
                const int result = scan(item.input, format.c_str(), stored.data(), &count);
                const int error = *__error_nid_postfix();
                long double value = 0;
                if (result == 1) {
                    if (item.bytes == sizeof(float)) {
                        float single = 0;
                        std::memcpy(&single, stored.data(), sizeof(single));
                        value = single;
                    } else if (item.bytes == sizeof(double)) {
                        double wide = 0;
                        std::memcpy(&wide, stored.data(), sizeof(wide));
                        value = wide;
                    } else {
                        std::memcpy(&value, stored.data(), item.bytes);
                    }
                }
                const bool correctValue = std::fpclassify(value) == item.classification && !std::signbit(value) &&
                    (item.classification != FP_NORMAL || value == 1.25L);
                const bool guard = std::all_of(stored.begin() + item.bytes, stored.end(), [](unsigned char byte) { return byte == 0x55; });
                if (result != 1 || error != item.error || count != static_cast<int>(std::strlen(item.input)) || !correctValue || !guard) {
                    std::fprintf(stderr, "Plain float scan of \"%s\" with \"%s\": result %d, errno %d expected %d, count %d\n", item.input, format.c_str(), result, error, item.error, count);
                    Require(false);
                }
            }
            long long integer = 0;
            float value = -1;
            int count = -7;
            *__error_nid_postfix() = 7;
            Require(scan("9223372036854775808 1.0", "%lld %f%n", &integer, &value, &count) == 2 && integer == LLONG_MAX &&
                value == 1.0f && count == 23 && *__error_nid_postfix() == 34);
        }
        *__error_nid_postfix() = previousError;
    }
#endif
    int scanned = -1;
    int position = -1;
    {
        const struct {
            const char* input;
            const char* format;
            int result;
            const char* stored;
        } sets[] = {
            {"za", "%[z-a]", 0, ""}, {"b", "%[a-a-c]", 0, ""}, {"a-c", "%[a-a-c]", 1, "a-c"}, {"-d", "%[a-c-e]", 1, "-"},
            {"+", "%[*--]", 1, "+"}, {"-", "%[a--]", 0, ""}, {"z", "%[-^]", 0, ""}, {"-^z", "%[-^]", 1, "-^"},
            {"b]", "%[]-c]", 1, "b]"}, {"-]a", "%[^]-]", 0, ""}, {"ab", "%[^]", 0, ""}, {"ab", "%lls", 1, "ab"},
            {"ab", "%hhs", 1, "ab"}, {"ab", "%ll[a-z]", 1, "ab"}, {"ab", "%y", 0, ""}, {"", "%y", 0, ""},
            {"ab", "%5y", 0, ""}, {"ab", "%k", 0, ""}, {"ab", "%hls", 0, ""}, {"ab", "%llls", 0, ""},
            {"ab", "%l", 0, ""}, {"", "%l", 0, ""}, {"ab", "%ll", 0, ""}, {"ab", "%h", 0, ""}, {"ab", "%hl", 0, ""},
            {"]^-a", "%[]^-]", 1, "]^-"}, {"]^-a", "%[^a-z]", 1, "]^-"}, {"\x80\xff" "a", "%[\x80-\xff]", 1, "\x80\xff"},
            {"a\xc3", "%[^\x80-\xff]", 1, "a"}, {"d-", "%[^a-c-e]", 1, "d"},
        };
        for (const auto& item : sets) {
            char bytes[8] = {'!', '!', '!', '!', '!', '!', '!', '!'};
            Require(sscanf_nid_postfix(item.input, item.format, bytes) == item.result);
            Require(item.result == 0 ? bytes[0] == '!' : std::strcmp(bytes, item.stored) == 0);
            std::memset(bytes, '!', sizeof(bytes));
            Require(ScanListS(item.input, item.format, bytes, std::size_t{8}) == item.result);
            Require(item.result == 0 ? bytes[0] == '!' : std::strcmp(bytes, item.stored) == 0);
        }
        char capped[4] = {'!', '!', '!', '!'};
        Require(ScanListS("ab-", "%[a-c-e]", capped, std::size_t{3}) == 0 && std::memcmp(capped, "ab-!", 4) == 0);
        std::fill(capped, capped + 4, '!');
        Require(ScanListS("abd", "%[a-c-e]", capped, std::size_t{3}) == 1 && std::memcmp(capped, "ab\0!", 4) == 0);
        char pair[4] = {'!', '!', '!', '!'};
        Require(sscanf_nid_postfix("abc", "%2llc", pair) == 1 && pair[0] == 'a' && pair[1] == 'b' && pair[2] == '!');
        Require(sscanf_nid_postfix("ab", "%s%y", pair) == 1 && std::strcmp(pair, "ab") == 0);
        char16_t wide[3] = {u'!', u'!', u'!'};
        Require(sscanf_nid_postfix("ab", "%ls", wide) == 1 && wide[0] == u'a' && wide[1] == u'b' && wide[2] == 0);
        std::fill(wide, wide + 3, u'!');
        Require(ScanListS("ab", "%ls", wide, std::size_t{3}) == 1 && wide[0] == u'a' && wide[1] == u'b' && wide[2] == 0);
    }
    Require(sscanf_nid_postfix("12", "%*d%d", &scanned) == 0 && scanned == -1);
    Require(sscanf_nid_postfix("12 ", "%*d %d", &scanned) == 0);
    Require(sscanf_nid_postfix("abc", "%*s%d", &scanned) == 0);
    Require(sscanf_nid_postfix("a", "%*c%d", &scanned) == 0);
    Require(sscanf_nid_postfix("abc", "%*[a-z]%d", &scanned) == 0);
    Require(sscanf_nid_postfix("12", "%*d%n%d", &position, &scanned) == 0 && position == 2);
    Require(sscanf_nid_postfix("12", "%*d%d%d", &scanned, &first) == 0);
    Require(sscanf_nid_postfix("1 2", "%d%*d%d", &scanned, &first) == 1 && scanned == 1);
    Require(sscanf_nid_postfix("1 2 3", "%*d %d %*d", &scanned) == 1 && scanned == 2);
    Require(sscanf_nid_postfix("", "%*d", &scanned) == EOF);
    Require(sscanf_nid_postfix("  ", "%*d%d", &scanned) == EOF);
    Require(sscanf_nid_postfix("", "%d", &scanned) == EOF);
    {
        char16_t first[8] = {};
        char16_t letter = u'!';
        Require(sscanf_nid_postfix("ab cd", "%ls %lc", first, &letter) == 2);
        Require(std::u16string(first) == u"ab" && letter == u'c');
        letter = u'!';
        Require(sscanf_nid_postfix("  xy z", "%S %C", first, &letter) == 1 && std::u16string(first) == u"xy" && letter == u'!');
        Require(sscanf_nid_postfix("abc", "%C", &letter) == 0 && sscanf_nid_postfix("abc", "%2C", &letter) == 0 && letter == u'!');
        int afterWide = -7;
        int countAfterWide = -7;
        Require(sscanf_nid_postfix("x5", "%C%d", &letter, &afterWide) == 0 && letter == u'!' && afterWide == -7);
        Require(sscanf_nid_postfix("xy", "%C%n", &letter, &countAfterWide) == 0 && countAfterWide == -7);
        Require(sscanf_nid_postfix("5 x", "%d %C%d", &afterWide, &letter, &countAfterWide) == 1 && afterWide == 5 && letter == u'!' && countAfterWide == -7);
        afterWide = -7;
        Require(sscanf_nid_postfix("", "%C", &letter) == 0 && sscanf_nid_postfix("x5", "%*C%d", &afterWide) == 0 && afterWide == -7);
        Require(sscanf_nid_postfix("xy", "%lC", &letter) == 0 && sscanf_nid_postfix("xy", "%hC", &letter) == 0 && letter == u'!');
        afterWide = -7;
        Require(ScanListS("x5", "%C%d", &letter, std::size_t{4}, &afterWide) == 0 && letter == u'!' && afterWide == -7);
        Require(ScanListS("xy", "%C%n", &letter, std::size_t{4}, &countAfterWide) == 0 && countAfterWide == -7);
        Require(ScanListS("", "%C", &letter, std::size_t{4}) == 0);
        Require(sscanf_nid_postfix("abc", "%hS", first) == 1 && std::u16string(first) == u"abc");
        char16_t three[5] = {u'!', u'!', u'!', u'!', u'!'};
        Require(sscanf_nid_postfix("abcdef", "%3lc", three) == 1);
        Require(three[0] == u'a' && three[1] == u'b' && three[2] == u'c' && three[3] == u'!');
        Require(sscanf_nid_postfix("abcz", "%l[a-c]", first) == 1 && std::u16string(first) == u"abc");
        Require(sscanf_nid_postfix("ab cd", "%l[^ ]", first) == 1 && std::u16string(first) == u"ab");
        Require(sscanf_nid_postfix("]x", "%l[]x]", first) == 1 && std::u16string(first) == u"]x");
        int number = 0;
        char narrowWord[8] = {};
        Require(sscanf_nid_postfix("12 ab cd", "%d %ls %7s", &number, first, narrowWord) == 3);
        Require(number == 12 && std::u16string(first) == u"ab" && std::strcmp(narrowWord, "cd") == 0);
        int consumed = -1;
        Require(sscanf_nid_postfix("ab cd", "%ls%n", first, &consumed) == 1 && consumed == 2);
        Require(sscanf_nid_postfix("", "%ls", first) == EOF && sscanf_nid_postfix("   ", "%ls", first) == EOF);
        Require(sscanf_nid_postfix("xyz", "%l[a-c]", first) == 0);
        Require(sscanf_nid_postfix("1 xyz", "%d %l[a-c]", &number, first) == 1);
        Require(ScanList("hi there", "%ls %lc", first, &letter) == 2 && std::u16string(first) == u"hi" && letter == u't');
        char16_t fits[6] = {};
        Require(ScanListS("hello world", "%ls", fits, std::size_t{6}) == 1 && std::u16string(fits) == u"hello");
        char16_t small[5] = {u'!', u'!', u'!', u'!', u'!'};
        Require(ScanListS("hello", "%ls", small, std::size_t{5}) == 0 && small[0] == 0);
        Require(ScanListS("hello", "%4ls", small, std::size_t{5}) == 1 && std::u16string(small) == u"hell");
        Require(ScanListS("xy", "%lc", &letter, std::size_t{1}) == 1 && letter == u'x');
        small[0] = u'!';
        Require(ScanListS("xyz", "%3lc", small, std::size_t{2}) == 0 && small[0] == 0);
        Require(ScanListS("ab cd", "%*ls %l[a-z]", fits, std::size_t{6}) == 1 && std::u16string(fits) == u"cd");
        struct Case {
            const char* input;
            const char* format;
            int result;
            const char16_t* stored;
            int error;
        };
        const Case cases[] = {
            {"\xc3\xa9", "%ls", 0, u"", 86}, {"a\xc3\xa9", "%ls", 0, u"a", 86}, {"\x80", "%ls", EOF, u"", 86},
            {" \x80", "%ls", EOF, u"", 86}, {"\x7f\x80", "%ls", 0, u"\x7f", 86}, {"\xf0\x9f\x98\x80", "%ls", EOF, u"", 86},
            {"\xc3", "%ls", EOF, u"", 0}, {"\xc3 x", "%ls", EOF, u"", 0}, {"a\xc3" "b", "%2ls", EOF, u"a", 0},
            {"\xc3\xa9", "%lc", EOF, u"", 0}, {"\xc3" "a", "%2lc", 0, u"", 86}, {"\x80", "%lc", EOF, u"", 86},
            {"\xc3\xa9", "%S", 0, u"", 86}, {"a\xc3\xa9", "%l[^ ]", 0, u"a", 86}, {"\x80", "%l[^ ]", EOF, u"", 86},
            {"\xc3" "a", "%l[a-z]", 0, u"", 0}, {"a\xc3" "b", "%l[a-z]", 1, u"a", 0}, {"\xc3\xa9", "%l[\xc3\xa9]", 0, u"", 86},
            {"za", "%l[z-a]", 0, u"", 0}, {"b", "%l[a-a-c]", 0, u"", 0}, {"a-c", "%l[a-a-c]", 1, u"a-c", 0}, {"+", "%l[*--]", 1, u"+", 0},
            {"\x80", "%l[\x80-\xff]", EOF, u"", 86}, {"a\x80" "b", "%l[a\x80]", 0, u"a", 86}, {"a\xc3" "b", "%l[^\xc3]", 1, u"a", 0},
        };
        for (const auto& item : cases) {
            char16_t units[8] = {u'!', u'!', u'!', u'!', u'!', u'!', u'!', u'!'};
            *__error_nid_postfix() = 0;
            Require(sscanf_nid_postfix(item.input, item.format, units) == item.result && *__error_nid_postfix() == item.error);
            const std::u16string stored(item.stored);
            Require(std::u16string(units, stored.size()) == stored && units[stored.size()] == (item.result == 1 ? u'\0' : u'!'));
        }
        Require(sscanf_nid_postfix("5 \xc3\xa9", "%d %ls", &number, first) == 1 && number == 5);
        Require(sscanf_nid_postfix("x \x80", "%ls %ls", first, fits) == 1 && std::u16string(first) == u"x");
        Require(sscanf_nid_postfix("\xc3\xa9", "%*ls") == 0 && sscanf_nid_postfix("\x80", "%*ls") == EOF);
        Require(sscanf_nid_postfix("\xc3\xa9", "%*lc") == EOF && sscanf_nid_postfix("a\xc3", "%*ls") == EOF);
        char16_t untouched[4] = {u'!', u'!', u'!', u'!'};
        Require(sscanf_nid_postfix("a b", "%2$ls", untouched) == 0 && untouched[0] == u'!');
        Require(sscanf_nid_postfix("5 ab", "%d %1$ls", &number, untouched) == 1 && number == 5 && untouched[0] == u'!');
    }
#ifndef _WIN32
    char narrow[8] = {};
    Require(sscanf_nid_postfix("ab%", "%7[^%ls]", narrow) == 1 && std::strcmp(narrow, "ab") == 0);
#endif
#ifdef _WIN32
    char freebsd[64];
    Require(snprintf_nid_postfix(freebsd, sizeof(freebsd), "%qd|%qu|%qx|%qo") == 15 &&
        std::strcmp(freebsd, "%qd|%qu|%qx|%qo") == 0);
    Require(snprintf_nid_postfix(freebsd, sizeof(freebsd), "%qd|%d", 7) == 5 && std::strcmp(freebsd, "%qd|7") == 0);
    Require(snprintf_nid_postfix(freebsd, sizeof(freebsd), "%D|%hD|%O|%U|%jD") == 14 &&
        std::strcmp(freebsd, "%D|%D|%O|%U|%D") == 0);
    Require(snprintf_nid_postfix(freebsd, sizeof(freebsd), "[%5%][%-5%][%y][%5y][%-3y][%hhz]") == 34 &&
        std::strcmp(freebsd, "[    %][%    ][%y][   %y][%y ][%z]") == 0);
    Require(snprintf_nid_postfix(freebsd, sizeof(freebsd), "[%#y][%.2y][%-#4.1y]") == 14 &&
        std::strcmp(freebsd, "[%y][%y][%y  ]") == 0);
    bool incomplete = false;
    try { snprintf_nid_postfix(freebsd, sizeof(freebsd), "100%"); } catch (const std::invalid_argument&) { incomplete = true; }
    Require(incomplete);
#endif
    long long count = -1;
    int smallCount = -1;
    Require(snprintf_nid_postfix(buffer, 3, "abcd%lnEF%n", &count, &smallCount) == 6);
    Require(count == 4 && smallCount == 6 && std::strcmp(buffer, "ab") == 0);
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "a%cb", 0) == 3);
    Require(buffer[0] == 'a' && buffer[1] == 0 && buffer[2] == 'b' && buffer[3] == 0);
    *__error_nid_postfix() = 35;
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "[%m][%.8m][%-10.5m][%d]", 7) == 23);
    Require(std::strcmp(buffer, "[%m][%m][%m        ][7]") == 0);
    Require(*__error_nid_postfix() == 35);
    Require(FormatList(buffer, sizeof(buffer), "%s: %m", "open") == 8 && std::strcmp(buffer, "open: %m") == 0);
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "[%5k][%-3y][%lk][%#.2k][%y%d][%0$d]", 42) == 31);
    Require(std::strcmp(buffer, "[   %k][%y ][%k][%k][%y42][%$d]") == 0);
    Require(printf_nid_postfix("printf: %d %.1f\n", 7, 2.5) == 14);
    Require(libc_printf_nid_postfix("libc_printf: %s\n", "OK") == 16);
    Require(libc_printf_nid_postfix("%d %d %d %d %d %d %d\n", 1, 22, 333, 4444, 55555, 666666, 7777777) == 35);
    Require(PrintList("vprintf: %d\n", 42) == 12);
    Require(FormatListS(buffer, sizeof(buffer), "%d-%s", 42, "x") == 4 && std::strcmp(buffer, "42-x") == 0);
    CheckSecureFormat();
    CheckTerminatedFormat();
    int scanNum = 0;
    char scanWord[8] = {};
    Require(ScanListS("123 test", "%d %s", &scanNum, scanWord, std::size_t{8}) == 2 && scanNum == 123 && std::strcmp(scanWord, "test") == 0);
    CheckConsoleScanSizes();
    CheckOrdinaryCharacterScans();
    CheckIntegerScanWidths();
    std::puts("Formatting checks passed: 10000 iterations");
}

static void* APS5_VABI Allocate(std::size_t bytes) { return GuestHeap::GuestHeapAllocate_nid_postfix(bytes); }
static void APS5_VABI Release(void* pointer) { GuestHeap::GuestHeapFree_nid_postfix(pointer); }
static void* APS5_VABI Unused() { std::abort(); }

static void CheckAllocatingFormat() {
    const std::array<void*, 10> api{reinterpret_cast<void*>(&Allocate), reinterpret_cast<void*>(&Release), reinterpret_cast<void*>(&Unused),
        reinterpret_cast<void*>(&Unused), reinterpret_cast<void*>(&Unused), reinterpret_cast<void*>(&Unused), reinterpret_cast<void*>(&Unused)};
    ApplicationHeapRegister_nid_no_patch(api.data());
    char* allocated = nullptr;
    Require(asprintf_nid_postfix(&allocated, "%ls:%S:%lc:%d", u"\u00e9", u"ab", 0x20ac, 7) == 11 && std::strcmp(allocated, "\xc3\xa9:ab:\xe2\x82\xac:7") == 0);
    free_nid_postfix(allocated);
    char counting[] = "%s%n";
    int count = -1;
    Require(asprintf_nid_postfix(&allocated, counting, "hey", &count) == 3 && count == 3 && std::strcmp(allocated, "hey") == 0);
    free_nid_postfix(allocated);
    Require(asprintf_nid_postfix(&allocated, "%2$d", 1, 2) == 1 && std::strcmp(allocated, "2") == 0);
    free_nid_postfix(allocated);

}

static void RequireFloat(const char* format, double value, const char* expected) {
    char buffer[64];
    const int written = snprintf_nid_postfix(buffer, sizeof(buffer), format, value);
    if (written != static_cast<int>(std::strlen(expected)) || std::strcmp(buffer, expected) != 0) {
        std::fprintf(stderr, "%s of %a gave \"%s\", expected \"%s\"\n", format, value, buffer, expected);
        Require(false);
    }
}

static void CheckHexFloat() {
    RequireFloat("[%-010a]", 1.5, "[0x1.8p+0  ]");
    RequireFloat("[%-0#12A]", 0.75, "[0X1.8P-1    ]");
    RequireFloat("[%0-10.2a]", 1.0, "[0x1.00p+0 ]");
    RequireFloat("[%010a]", -1.5, "[-0x01.8p+0]");
    RequireFloat("[%a]", 0x1p-1074, "[0x1p-1074]");
    RequireFloat("[%a]", 0x0.fffffffffffffp-1022, "[0x1.ffffffffffffep-1023]");
    RequireFloat("[%.3a]", 0x0.fffffffffffffp-1022, "[0x2.000p-1023]");
    RequireFloat("[%A]", 0x0.012688b70e62bp-1022, "[0X1.2688B70E62BP-1030]");
    RequireFloat("[%.0a]", 0x0.012688b70e62bp-1022, "[0x1p-1030]");
    RequireFloat("[%.1a]", 0x1.08p0, "[0x1.1p+0]");
    RequireFloat("[%.0a]", 0x1.8p0, "[0x2p+0]");
    RequireFloat("[%#.0a]", 1.0, "[0x1.p+0]");
    RequireFloat("[%.20a]", 0.1, "[0x1.999999999999a0000000p-4]");
    RequireFloat("[% a]", -0.0, "[-0x0p+0]");
    char buffer[32];
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "[%*a]", -12, 1.5) == 14 && std::strcmp(buffer, "[0x1.8p+0    ]") == 0);
    Require(snprintf_nid_postfix(buffer, 6, "%a", 1.5) == 8 && std::strcmp(buffer, "0x1.8") == 0);
#ifdef _WIN32
    for (const char* format : {"%.2147483648a", "%.2147483649A", "%.9999999999a",
            "%.9999999999999999999999999999999999999999A", "%.0002147483648a", "%-+20.2147483648A",
            "%2147483648a", "%999999999999999999999999a", "%.2147483647a", "%.2147483641a", "%+.2147483640A",
            "x%2147483647a", "xx%.2147483640a", "x%+.2147483639A"}) {
        bool rejected = false;
        try {
            snprintf_nid_postfix(buffer, sizeof(buffer), format, 1.5);
        } catch (const std::overflow_error&) {
            rejected = true;
        }
        Require(rejected);
    }
#endif
}

static void CheckOwnBuffer() {
    const auto check = [](const char* function, const char* initial, std::size_t capacity, const std::string& expected, const auto& format) {
        std::vector<char> buffer(4096, 'Z');
        std::strcpy(buffer.data(), initial);
        const int length = format(buffer.data());
        const auto stored = std::min(expected.size(), capacity - 1);
        const std::string text(buffer.data(), strnlen(buffer.data(), buffer.size()));
        if (length == static_cast<int>(expected.size()) && text == expected.substr(0, stored) && buffer[std::max(stored, std::strlen(initial)) + 1] == 'Z') return;
        std::fprintf(stderr, "%s from its own buffer gave \"%s\" and %d, not \"%s\"\n", function, text.c_str(), length, expected.c_str());
        throw std::runtime_error("Formatting from the destination buffer failed");
    };
    const char* const folder = "/data/game/";
    const std::string path = "/data/game/setup.ini";
    check("sprintf", folder, SIZE_MAX, path, [](char* text) { return sprintf_nid_postfix(text, "%s%s", text, "setup.ini"); });
    check("vsprintf", folder, SIZE_MAX, path, [](char* text) { return FormatUnboundedList(text, "%s%s", text, "setup.ini"); });
    check("snprintf", folder, 64, path, [](char* text) { return snprintf_nid_postfix(text, 64, "%s%s", text, "setup.ini"); });
    check("vsnprintf", folder, 64, path, [](char* text) { return FormatList(text, 64, "%s%s", text, "setup.ini"); });
    check("sprintf", "hp", SIZE_MAX, "hp 1.5", [](char* text) { return sprintf_nid_postfix(text, "%s %.1f", text, 1.5); });
    check("vsprintf", "hp", SIZE_MAX, "hp 1.5", [](char* text) { return FormatUnboundedList(text, "%s %.1f", text, 1.5); });
    check("snprintf", folder, 16, path, [](char* text) { return snprintf_nid_postfix(text, 16, "%s%s", text, "setup.ini"); });
    const std::string tail(1500, 'y');
    check("sprintf", folder, SIZE_MAX, folder + tail, [&](char* text) { return sprintf_nid_postfix(text, "%s%s", text, tail.c_str()); });
    check("snprintf", folder, 1000, folder + tail, [&](char* text) { return snprintf_nid_postfix(text, 1000, "%s%s", text, tail.c_str()); });
    for (const std::size_t length : {std::size_t{511}, std::size_t{512}, std::size_t{513}})
        check("sprintf", "", SIZE_MAX, std::string(length, 'y'), [&](char* text) { return sprintf_nid_postfix(text, "%s", tail.c_str() + tail.size() - length); });
}

static void CheckLargeWidths() {
    std::vector<char> big(8192);
    const auto format = [&](const char* text, auto... values) {
        std::fill(big.begin(), big.end(), 'Z');
        return snprintf_nid_postfix(big.data(), big.size(), text, values...);
    };
    Require(format("%5000d", 7) == 5000 && big[4998] == ' ' && big[4999] == '7' && big[5000] == 0);
    Require(format("%-5000d|", 7) == 5001 && big[0] == '7' && big[1] == ' ' && big[4999] == ' ' && big[5000] == '|');
    Require(format("%05000d", -7) == 5000 && big[0] == '-' && big[1] == '0' && big[4998] == '0' && big[4999] == '7');
    Require(format("%.4500d", 7) == 4500 && big[0] == '0' && big[4498] == '0' && big[4499] == '7');
    Require(format("%5000.4500d", -7) == 5000 && big[498] == ' ' && big[499] == '-' && big[500] == '0' && big[4999] == '7');
    Require(format("%#05000x", 255u) == 5000 && big[0] == '0' && big[1] == 'x' && big[2] == '0' && big[4998] == 'f' && big[4999] == 'f');
    Require(format("%5000s", "ab") == 5000 && big[4997] == ' ' && big[4998] == 'a' && big[4999] == 'b');
    std::string longText(5000, 'x');
    Require(format("%.4999s|", longText.c_str()) == 5000 && big[4998] == 'x' && big[4999] == '|');
    Require(format("%-5100.5000s|", longText.c_str()) == 5101 && big[4999] == 'x' && big[5000] == ' ' && big[5100] == '|');
    char mutableText[100];
    std::memset(mutableText, 'a', 99);
    mutableText[99] = 0;
    Require(format("%.5000s", mutableText) == 99 && big[98] == 'a' && big[99] == 0);
    Require(format("%.2147483647s|", "ab") == 3 && std::strcmp(big.data(), "ab|") == 0);
    char small[16];
    for (const std::size_t capacity : {std::size_t{0}, std::size_t{1}, sizeof(small)}) {
        std::memset(small, 'Z', sizeof(small));
        errno = EDOM;
        const int length = capacity == sizeof(small) ? FormatList(small, capacity, "X%*d", INT_MAX - 1, 1)
                                                    : snprintf_nid_postfix(capacity ? small : nullptr, capacity, "%2147483647d", 1);
        Require(length == INT_MAX && errno == EDOM);
        if (capacity == 1) Require(small[0] == 0 && small[1] == 'Z');
        if (capacity > 1) Require(small[0] == 'X' && small[capacity - 2] == ' ' && small[capacity - 1] == 0);
    }
    Require(snprintf_nid_postfix(nullptr, 0, "%.2147483646d", 1) == 2147483646);
#ifndef _WIN32
    errno = 0;
    Require(FormatList(nullptr, 0, "%*dX", INT_MAX, 1) == -1 && errno == EOVERFLOW);
#endif
#ifdef _WIN32
    for (const char* text : {"%2147483648d", "%99999999999d", "%.99999999999d", "%4294967296s", "%.4294967296s", "%-9999999999d"}) {
        bool rejected = false;
        try {
            snprintf_nid_postfix(small, sizeof(small), text, 1);
        } catch (const std::overflow_error&) {
            rejected = true;
        }
        Require(rejected);
    }
#endif
}

static void CheckDecimalFloat() {
    RequireFloat("[%.0f]", 0.5, "[1]");
    RequireFloat("[%.0f]", 2.5, "[3]");
    RequireFloat("[%.0f]", -0.5, "[-1]");
    RequireFloat("[%.1f]", 0.25, "[0.3]");
    RequireFloat("[%#.3g]", 2025.0, "[2.03e+03]");
    RequireFloat("[%.2e]", 1125.0, "[1.13e+03]");
    RequireFloat("[%.2f]", 0.015, "[0.01]");
    RequireFloat("[%.1f]", 99.95, "[100.0]");
    RequireFloat("[%.40e]", 0.1, "[1.0000000000000000555000000000000000000000e-01]");
    RequireFloat("[%.20f]", 0.1, "[0.10000000000000000555]");
    RequireFloat("[%.0f]", 0x1p100, "[1267650600228229401496700000000]");
    RequireFloat("[%.25e]", 0x1p-1074, "[4.9406564584124654417600000e-324]");
    RequireFloat("[%.23e]", 0x1.0f6b8p+1023, "[9.52987754335065669050000e+307]");
    RequireFloat("[%.17e]", -0x1.16a55a5cd7c73p+48, "[-3.06374418159559187e+14]");
    RequireFloat("[%.17g]", 0x1.e5dec6655f463p+50, "[2136879802973464.7]");
    RequireFloat("[%.0f]", 67108865.5, "[67108865]");
    RequireFloat("[%.0f]", 33554433.5, "[33554434]");
    RequireFloat("[%f]", 1e23, "[99999999999999991611391.000000]");
    RequireFloat("[%.33e]", 1e23, "[9.999999999999999161139100000000000e+22]");
    RequireFloat("[%.17F]", 0x1.18dc8cc0c0e6p+67, "[161905644679952596991.00000000000000000]");
    RequireFloat("[%#f]", -0x1.c00a1facf75a4p+56, "[-126111920728529471.999900]");
    RequireFloat("[%.15f]", 0x1.9b722742acdbp+37, "[220893341781.606933593749000]");
    RequireFloat("[%+08.1f]", 2.25, "[+00002.3]");
    RequireFloat("[%#.0e]", 2.5, "[3.e+00]");
    RequireFloat("[%g]", 0.0001, "[0.0001]");
    RequireFloat("[%G]", 0.00001, "[1E-05]");
    RequireFloat("[%.3g]", 999.5, "[1e+03]");
    RequireFloat("[%e]", 0.0, "[0.000000e+00]");
    RequireFloat("[%#g]", 0.0, "[0.00000]");
    RequireFloat("[%.0f]", -0.0, "[-0]");
    RequireFloat("[%-12.3E]", -1.25e-5, "[-1.250E-05  ]");
    char buffer[64];
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "[%.40Le]", 1.0L / 3) == 48 && std::strcmp(buffer, "[3.3333333333333333334000000000000000000000e-01]") == 0);
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "[%.2Lf]", 0.125L) == 6 && std::strcmp(buffer, "[0.13]") == 0);
    Require(snprintf_nid_postfix(buffer, sizeof(buffer), "[%.30Le]", 0x1p-16445L) == 40 && std::strcmp(buffer, "[3.645199531882474602528000000000e-4951]") == 0);
    for (const char* format : {"%.2147483647e", "%+.2147483647E", "%.2147483647f", "% .2147483646F", "%#.2147483647g",
            "%.2147483643e", "x%.2147483645f", "x%-2147483647e", "%.2147483647Le"}) {
        bool rejected = false;
        try {
            if (std::strstr(format, "L")) snprintf_nid_postfix(buffer, sizeof(buffer), format, 1.5L);
            else snprintf_nid_postfix(buffer, sizeof(buffer), format, 1.5);
        } catch (const std::overflow_error&) {
            rejected = true;
        }
        Require(rejected);
    }
}

static void CheckLongDoubleHexFloat() {
    constexpr struct {
        const char* format;
        long double value;
        const char* expected;
    } cases[] = {
        {"[%La]", 0.1L, "[0x1.999999999999999ap-4]"}, {"[%LA]", 1.0L, "[0X1P+0]"}, {"[%.3La]", 0.1L, "[0x1.99ap-4]"},
        {"[%.0La]", 1.5L, "[0x2p+0]"}, {"[%#.0La]", 0.1L, "[0x2.p-4]"}, {"[%La]", 0.0L, "[0x0p+0]"}, {"[%La]", -0.0L, "[-0x0p+0]"},
        {"[%La]", 0x1p-16445L, "[0x1p-16445]"}, {"[%La]", 0x1.fffffffffffffffep16383L, "[0x1.fffffffffffffffep+16383]"},
        {"[%.15La]", 0x1.fffffffffffffffep0L, "[0x2.000000000000000p+0]"}, {"[%-+12.2La]", -2.0L, "[-0x1.00p+1  ]"},
        {"[%010La]", 1.5L, "[0x001.8p+0]"}, {"[%.20La]", 0.1L, "[0x1.999999999999999a0000p-4]"},
    };
    for (const auto& item : cases) {
        char buffer[64];
        const int written = snprintf_nid_postfix(buffer, sizeof(buffer), item.format, item.value);
        if (written != static_cast<int>(std::strlen(item.expected)) || std::strcmp(buffer, item.expected) != 0) {
            std::fprintf(stderr, "%s of %La gave \"%s\", expected \"%s\"\n", item.format, item.value, buffer, item.expected);
            Require(false);
        }
    }
}

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "--terminated-only") == 0) {
        CheckTerminatedFormat();
        return 0;
    }
    CheckPositionalUnknownConversion();
    CheckDanglingExponentMantissa();
    CheckDanglingExponentScan();
    CheckNanSequenceScan();
    CheckSecureCountBeforeInputFailure();
    CheckFloatingScanRange();
    CheckScanRoundsDoubleOnce();
    CheckPercentAndLiteralAtEnd();
    CheckScanIgnoredLengths();
    CheckPlainScanResults();
    CheckSizeLimits();
    CheckOwnBuffer();
    CheckLargeWidths();
    CheckIgnoredLengths();
    CheckCountInWritableFormat();
    RunChecks();
    CheckHexFloat();
    CheckDecimalFloat();
    CheckLongDoubleHexFloat();
    CheckAllocatingFormat();
    return CheckWidePrecision() ? 0 : 1;
}
