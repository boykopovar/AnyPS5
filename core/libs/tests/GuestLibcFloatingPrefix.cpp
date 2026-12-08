#include "prx/libc/include/Api.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {

void Require(bool condition, const char* what, const char* field) {
    if (!condition) {
        std::fprintf(stderr, "floating prefix check failed: %s (%s)\n", what, field);
        std::abort();
    }
}

constexpr int PrefixFound = 1;
constexpr int Hexadecimal = 2;
constexpr int Infinity = 3;
constexpr int NotANumber = 4;
constexpr int Negative = 8;

void Narrow(const char* text, std::size_t expectedCursor, int expectedFlags, std::ptrdiff_t expectedEnd = -1) {
    const char* cursor = text;
    char sentinel = 0;
    char* end = &sentinel;
    const int flags = _Stopfx_nid_postfix(&cursor, &end);
    Require(cursor == text + expectedCursor, text, "cursor");
    Require(flags == expectedFlags, text, "flags");
    if (expectedEnd >= 0)
        Require(end == const_cast<char*>(text) + expectedEnd, text, "end");
    else
        Require(end == &sentinel, text, "end untouched");
}

void Wide(const char16_t* text, const char* label, std::size_t expectedCursor, int expectedFlags, std::ptrdiff_t expectedEnd = -1) {
    const char16_t* cursor = text;
    char16_t sentinel = 0;
    char16_t* end = &sentinel;
    const int flags = _WStopfx_nid_postfix(&cursor, &end);
    Require(cursor == text + expectedCursor, label, "cursor");
    Require(flags == expectedFlags, label, "flags");
    if (expectedEnd >= 0)
        Require(end == const_cast<char16_t*>(text) + expectedEnd, label, "end");
    else
        Require(end == &sentinel, label, "end untouched");
}

void CheckRejections() {
    bool threw = false;
    try {
        _Stopfx_nid_postfix(nullptr, nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "null cursor", "throws");

    threw = false;
    const char* nullText = nullptr;
    try {
        _Stopfx_nid_postfix(&nullText, nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "null text", "throws");

    threw = false;
    const char16_t* nullWideText = nullptr;
    try {
        _WStopfx_nid_postfix(&nullWideText, nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "null wide text", "throws");
}

}

int main() {
    Narrow("1.5", 0, PrefixFound);
    Narrow("  1.5", 2, PrefixFound);
    Narrow("-1.5", 1, Negative | PrefixFound);
    Narrow("+1.5", 1, PrefixFound);
    Narrow("x", 0, PrefixFound);
    Narrow("", 0, PrefixFound);

    Narrow("inf", 3, Infinity, 3);
    Narrow("Infinity", 8, Infinity, 8);
    Narrow("INFINIT", 3, Infinity, 3);
    Narrow("-inf", 4, Negative | Infinity, 4);
    Narrow("in", 0, 0, 0);
    Narrow("i", 0, 0, 0);

    Narrow("nan", 3, NotANumber, 3);
    Narrow("NaN", 3, NotANumber, 3);
    Narrow("nan()", 5, NotANumber, 5);
    Narrow("nan(0x7f_1)", 11, NotANumber, 11);
    Narrow("nan(", 3, NotANumber, 3);
    Narrow("na", 0, 0, 0);

    Narrow("0x1p3", 2, Hexadecimal);
    Narrow("0X.8", 2, Hexadecimal);
    Narrow("-0x1", 3, Negative | Hexadecimal);
    Narrow("0x", 0, PrefixFound);
    Narrow("0xg", 0, PrefixFound);
    Narrow("0", 0, PrefixFound);

    Wide(u"1.5", "wide 1.5", 0, PrefixFound);
    Wide(u"  -Infinity", "wide -Infinity", 11, Negative | Infinity, 11);
    Wide(u"nan(0x7f_1)", "wide nan payload", 11, NotANumber, 11);
    Wide(u"0x.8", "wide hex", 2, Hexadecimal);
    Wide(u"0x", "wide bare 0x", 0, PrefixFound);

    CheckRejections();
    return 0;
}
