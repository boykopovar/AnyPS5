#include "prx/libSceIcu/UnicodeStringCompare.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <exception>
#include <cstring>
#include <string>
#include <string_view>

namespace {

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "ICU UnicodeString comparison check failed at line %u\n", location.line());
    std::abort();
}

template<class TCall>
void RequireThrows(TCall call, std::source_location location = std::source_location::current()) {
    try {
        call();
    } catch (const std::exception&) {
        return;
    }
    Require(false, location);
}

template<class TValue>
TValue* Unmapped() {
    return reinterpret_cast<TValue*>(std::uintptr_t{0x1000});
}

struct alignas(8) GuestString {
    unsigned char raw[64]{};

    template<class TValue>
    void Set(std::size_t offset, TValue value) {
        std::memcpy(raw + offset, &value, sizeof(value));
    }

    template<class TValue>
    TValue Get(std::size_t offset) const {
        TValue value;
        std::memcpy(&value, raw + offset, sizeof(value));
        return value;
    }
};

GuestString Stack(std::u16string_view text) {
    GuestString string;
    string.Set<std::int16_t>(8, static_cast<std::int16_t>((text.size() << 5) | 2));
    std::memcpy(string.raw + 10, text.data(), text.size() * sizeof(char16_t));
    return string;
}

GuestString Alias(std::u16string_view text) {
    GuestString string;
    const bool large = text.size() > 0x3ff;
    string.Set<std::int16_t>(8, static_cast<std::int16_t>((large ? 0xffe0 : text.size() << 5) | 8));
    if (large) string.Set<std::int32_t>(12, static_cast<std::int32_t>(text.size()));
    string.Set<std::int32_t>(16, static_cast<std::int32_t>(text.size()));
    string.Set<const char16_t*>(24, text.data());
    return string;
}

GuestString Bogus() {
    GuestString string;
    string.Set<std::int16_t>(8, 1);
    return string;
}

void Equality() {
    const GuestString string = Stack(u"abc");
    const GuestString same = Alias(u"abc");
    const GuestString other = Stack(u"abd");
    const GuestString bogus = Bogus();
    const GuestString empty = Stack(u"");
    Require(_ZNK6icu_6813UnicodeStringneERKS0__nid_postfix(&string, &same) == 0 && _ZNK6icu_6813UnicodeStringneERKS0__nid_postfix(&string, &other) == 1);
    Require(_ZNK6icu_6813UnicodeStringneERKS0__nid_postfix(&bogus, &bogus) == 0 && _ZNK6icu_6813UnicodeStringneERKS0__nid_postfix(&bogus, &empty) == 1);
}

void Ranges() {
    const GuestString string = Stack(u"xabcx");
    const GuestString text = Stack(u"abc");
    Require(_ZNK6icu_6813UnicodeString7compareEiiRKS0__nid_postfix(&string, 1, 3, &text) == 0);
    Require(_ZNK6icu_6813UnicodeString7compareEiiRKS0__nid_postfix(&string, 1, 2, &text) == -1 && _ZNK6icu_6813UnicodeString7compareEiiRKS0__nid_postfix(&string, 1, 9, &text) == 1);
    Require(_ZNK6icu_6813UnicodeString7compareEiiRKS0_ii_nid_postfix(&string, 2, 2, &text, 1, 2) == 0);
    Require(_ZNK6icu_6813UnicodeString7compareEiiRKS0_ii_nid_postfix(&string, 2, 2, &text, 0, 2) == 1 && _ZNK6icu_6813UnicodeString7compareEiiRKS0_ii_nid_postfix(&string, -5, 0, &text, 3, 7) == 0);
    const GuestString high = Stack(u"\uffff");
    const GuestString pair = Stack(u"\U00010000");
    Require(_ZNK6icu_6813UnicodeString7compareEiiRKS0__nid_postfix(&high, 0, 1, &pair) == 1);
}

void Endings() {
    const GuestString string = Stack(u"abcabc");
    const GuestString text = Stack(u"bc");
    Require(_ZNK6icu_6813UnicodeString8endsWithERKS0__nid_postfix(&string, &text) == 1 && _ZNK6icu_6813UnicodeString8endsWithERKS0__nid_postfix(&text, &string) == 0);
    Require(_ZNK6icu_6813UnicodeString8endsWithEPKDsii_nid_postfix(&string, u"xbc", 1, -1) == 1);
    Require(_ZNK6icu_6813UnicodeString8endsWithEPKDsii_nid_postfix(&string, u"xbcx", 1, 2) == 1);
    Require(_ZNK6icu_6813UnicodeString8endsWithEPKDsii_nid_postfix(&string, u"xbcx", 1, 3) == 0);
    Require(_ZNK6icu_6813UnicodeString8endsWithEPKDsii_nid_postfix(&string, nullptr, 0, 0) == 1);
}

void Folding() {
    const GuestString string = Stack(u"xSTRASSEx");
    const GuestString bogus = Bogus();
    for (const auto compare : {_ZNK6icu_6813UnicodeString11caseCompareEiiPKDsiij_nid_postfix, _ZNK6icu_6813UnicodeString13doCaseCompareEiiPKDsiij_nid_postfix}) {
        Require(compare(&string, 1, 7, u"..stra\u00dfe", 2, -1, 0) == 0);
        Require(compare(&string, 1, 7, u"stra\u00dfe", 0, 5, 0) == 1);
        Require(compare(&string, 1, 7, u"t", 0, 1, 0) == -1);
        Require(compare(&string, 1, 0, nullptr, 4, 4, 0) == 0);
        Require(compare(&bogus, 0, 0, u"", 0, 0, 0) == -1);
    }
    const GuestString dotless = Stack(u"I");
    Require(_ZNK6icu_6813UnicodeString11caseCompareEiiPKDsiij_nid_postfix(&dotless, 0, 1, u"\u0131", 0, 1, 1) == 0);
    Require(_ZNK6icu_6813UnicodeString11caseCompareEiiPKDsiij_nid_postfix(&dotless, 0, 1, u"\u0131", 0, 1, 0) == -1);
}

void Unreadable() {
    const GuestString string = Stack(u"abc");
    RequireThrows([&] { _ZNK6icu_6813UnicodeStringneERKS0__nid_postfix(&string, Unmapped<void>()); });
    RequireThrows([&] { _ZNK6icu_6813UnicodeString8endsWithEPKDsii_nid_postfix(&string, Unmapped<char16_t>(), 0, 2); });
    RequireThrows([&] { _ZNK6icu_6813UnicodeString11caseCompareEiiPKDsiij_nid_postfix(&string, 0, 3, Unmapped<char16_t>(), 0, -1, 0); });
}

}

int main() {
    Equality();
    Ranges();
    Endings();
    Folding();
    Unreadable();
}
