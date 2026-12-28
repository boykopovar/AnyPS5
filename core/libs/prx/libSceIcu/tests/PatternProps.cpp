#include "prx/libSceIcu/PatternProps.hpp"
#include "patternprops.h"
#include "unicode/uchar.h"
#include "unicode/unistr.h"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <random>
#include <source_location>
#include <string>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition && errno == EDOM) return;
    std::fprintf(stderr, "ICU PatternProps check failed at line %u\n", location.line());
    std::abort();
}

template <typename Call>
bool Throws(Call call) {
    try {
        call();
    } catch (const std::exception&) {
        errno = EDOM;
        return true;
    }
    return false;
}

struct alignas(8) GuestString {
    explicit GuestString(const std::u16string& text) {
        const auto length = static_cast<std::int32_t>(text.size());
        const auto flags = static_cast<std::int16_t>(0xffe0);
        const auto* array = text.data();
        std::memcpy(raw + 8, &flags, sizeof(flags));
        std::memcpy(raw + 12, &length, sizeof(length));
        std::memcpy(raw + 24, &array, sizeof(array));
    }

    unsigned char raw[64]{};
};

void TestCharacters() {
    for (std::int32_t character = 0; character <= 0x10ffff; ++character) {
        const bool syntax = u_hasBinaryProperty(character, UCHAR_PATTERN_SYNTAX);
        const bool space = u_hasBinaryProperty(character, UCHAR_PATTERN_WHITE_SPACE);
        Require(_ZN6icu_6812PatternProps8isSyntaxEi_nid_postfix(character) == (syntax ? 1 : 0));
        Require(_ZN6icu_6812PatternProps12isWhiteSpaceEi_nid_postfix(character) == (space ? 1 : 0));
        Require(_ZN6icu_6812PatternProps20isSyntaxOrWhiteSpaceEi_nid_postfix(character) == (syntax || space ? 1 : 0));
    }
    for (const std::int32_t character : {-1, -0x7fffffff - 1, 0x110000, 0x7fffffff}) {
        Require(_ZN6icu_6812PatternProps8isSyntaxEi_nid_postfix(character) == 0);
        Require(_ZN6icu_6812PatternProps12isWhiteSpaceEi_nid_postfix(character) == 0);
        Require(_ZN6icu_6812PatternProps20isSyntaxOrWhiteSpaceEi_nid_postfix(character) == 0);
    }
}

void Compare(const std::u16string& text) {
    const auto* begin = text.data();
    const auto size = static_cast<std::int32_t>(text.size());
    for (std::int32_t length = -1; length <= size; ++length) {
        Require((_ZN6icu_6812PatternProps12isIdentifierEPKDsi_nid_postfix(begin, length) != 0) == (icu::PatternProps::isIdentifier(begin, length) != 0));
        Require(_ZN6icu_6812PatternProps14skipIdentifierEPKDsi_nid_postfix(begin, length) == icu::PatternProps::skipIdentifier(begin, length));
        Require(_ZN6icu_6812PatternProps14skipWhiteSpaceEPKDsi_nid_postfix(begin, length) == icu::PatternProps::skipWhiteSpace(begin, length));
        std::int32_t trimmed = length;
        std::int32_t expected = length;
        Require(_ZN6icu_6812PatternProps14trimWhiteSpaceEPKDsRi_nid_postfix(begin, &trimmed) == icu::PatternProps::trimWhiteSpace(begin, expected));
        Require(trimmed == expected);
    }
    const GuestString guest(text);
    const icu::UnicodeString native(begin, size);
    for (std::int32_t start = -2; start <= size + 2; ++start) {
        Require(_ZN6icu_6812PatternProps14skipWhiteSpaceERKNS_13UnicodeStringEi_nid_postfix(&guest, start) == icu::PatternProps::skipWhiteSpace(native, start));
    }
}

void TestText() {
    const std::u16string alphabet = u"  \t\u0085\u200e\u2028ab_\u00e9\u3042\xd83d\xde00+\u2190\ufd3e";
    std::mt19937 random(68);
    for (int round = 0; round < 4000; ++round) {
        std::u16string text(random() % 24, u'\0');
        const auto choices = 1 + random() % alphabet.size();
        for (auto& unit : text) unit = alphabet[random() % choices];
        Compare(text);
    }
}

void TestUnreadable() {
    const auto* unreadable = reinterpret_cast<const char16_t*>(std::uintptr_t{0x10});
    std::int32_t length = 0;
    Require(_ZN6icu_6812PatternProps14trimWhiteSpaceEPKDsRi_nid_postfix(unreadable, &length) == unreadable && length == 0);
    Require(_ZN6icu_6812PatternProps12isIdentifierEPKDsi_nid_postfix(unreadable, 0) == 0);
    Require(_ZN6icu_6812PatternProps14skipWhiteSpaceEPKDsi_nid_postfix(nullptr, -1) == nullptr);
    length = 1;
    Require(Throws([&] { _ZN6icu_6812PatternProps14trimWhiteSpaceEPKDsRi_nid_postfix(unreadable, &length); }) && length == 1);
    Require(Throws([&] { _ZN6icu_6812PatternProps14trimWhiteSpaceEPKDsRi_nid_postfix(u" ", nullptr); }));
    Require(Throws([&] { _ZN6icu_6812PatternProps12isIdentifierEPKDsi_nid_postfix(unreadable, 1); }));
    Require(Throws([&] { _ZN6icu_6812PatternProps14skipIdentifierEPKDsi_nid_postfix(unreadable, 1); }));
    Require(Throws([&] { _ZN6icu_6812PatternProps14skipWhiteSpaceEPKDsi_nid_postfix(unreadable, 1); }));
    Require(Throws([] { _ZN6icu_6812PatternProps14skipWhiteSpaceERKNS_13UnicodeStringEi_nid_postfix(nullptr, 0); }));
}

}

int main() {
    errno = EDOM;
    TestCharacters();
    TestText();
    TestUnreadable();
    return 0;
}
