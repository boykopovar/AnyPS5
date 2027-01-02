#include "prx/libSceIcu/UnicodeStringSearch.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include "tests/GuardedBuffer.hpp"
#include "unicode/unistr.h"
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <string>
#include <vector>

namespace {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

constexpr auto LastUnit = _ZNK6icu_6813UnicodeString11lastIndexOfEDs_nid_postfix;
constexpr auto LastCodePoint = _ZNK6icu_6813UnicodeString11lastIndexOfEi_nid_postfix;
constexpr auto LastCodePointIn = _ZNK6icu_6813UnicodeString11lastIndexOfEiii_nid_postfix;
constexpr auto LastUnits = _ZNK6icu_6813UnicodeString11lastIndexOfEPKDsii_nid_postfix;
constexpr auto LastText = _ZNK6icu_6813UnicodeString11lastIndexOfERKS0__nid_postfix;
constexpr auto LastTextIn = _ZNK6icu_6813UnicodeString11lastIndexOfERKS0_ii_nid_postfix;

constexpr std::int32_t Minimum = std::numeric_limits<std::int32_t>::min();
constexpr std::int32_t Maximum = std::numeric_limits<std::int32_t>::max();

static_assert(sizeof(icu::UnicodeString) == 64);

const Icu::UnicodeString* Guest(const icu::UnicodeString& text) {
    return reinterpret_cast<const Icu::UnicodeString*>(&text);
}

icu::UnicodeString Native(const std::u16string& text) {
    return icu::UnicodeString(text.data(), static_cast<std::int32_t>(text.size()));
}

void Expected() {
    const icu::UnicodeString text(u"abcabc");
    Require(LastUnit(Guest(text), u'a') == 3);
    Require(LastUnit(Guest(text), u'd') == -1);
    Require(LastCodePoint(Guest(text), 'c') == 5);
    Require(LastCodePointIn(Guest(text), 'c', 0, 5) == 2);
    Require(LastCodePointIn(Guest(text), 'a', 4, 2) == -1);
    Require(LastCodePointIn(Guest(text), 'a', -5, Maximum) == 3);
    Require(LastUnits(Guest(text), u"bcx", 2, 0) == 4);
    Require(LastUnits(Guest(text), u"bc", -1, 5) == -1);
    Require(LastText(Guest(text), Guest(icu::UnicodeString(u"abc"))) == 3);
    Require(LastTextIn(Guest(text), Guest(icu::UnicodeString(u"abc")), 0, 5) == 0);
    Require(LastText(Guest(text), Guest(icu::UnicodeString())) == -1);

    const icu::UnicodeString pairs(u"\U0001f642x\U0001f642y");
    Require(LastCodePoint(Guest(pairs), 0x1f642) == 3);
    Require(LastUnit(Guest(pairs), 0xd83d) == -1);
    Require(LastUnit(Guest(pairs), 0xde42) == -1);
    Require(LastText(Guest(pairs), Guest(icu::UnicodeString(char16_t{0xde42}))) == -1);
    Require(LastCodePointIn(Guest(pairs), 0xd83d, 0, 4) == 3);
    Require(LastCodePoint(Guest(pairs), 0x110000) == -1);
    Require(LastCodePoint(Guest(pairs), -1) == -1);
}

void MatchesIcu() {
    const std::vector<std::u16string> texts = {
        u"", u"a", u"aa", u"abab", u"ab\U0001f642ab\U0001f642", std::u16string{0xde42, u'a', 0xd83d},
        std::u16string{u'a', 0, u'b', 0}, std::u16string(40, u'a') + u"b", std::u16string(1100, u'b') + u"ab"};
    const std::vector<std::u16string> needles = {
        u"", u"a", u"b", u"ab", u"ba", u"b\U0001f642", u"\U0001f642", std::u16string(1, 0xd83d), std::u16string(1, 0xde42),
        std::u16string(1, 0), std::u16string{0, u'b'}, std::u16string(41, u'a')};
    const std::vector<std::int32_t> positions = {Minimum, -1, 0, 1, 2, 3, 5, 8, 1101, Maximum};
    for (const auto& content : texts) {
        const auto text = Native(content);
        for (const std::int32_t value : std::initializer_list<std::int32_t>{0, 'a', 'b', 0xd83d, 0xde42, 0x1f642, 0x110000, -1}) {
            Require(LastUnit(Guest(text), static_cast<char16_t>(value)) == text.lastIndexOf(static_cast<char16_t>(value)));
            Require(LastCodePoint(Guest(text), value) == text.lastIndexOf(static_cast<UChar32>(value)));
            for (const auto start : positions) {
                for (const auto length : positions)
                    Require(LastCodePointIn(Guest(text), value, start, length) ==
                            text.lastIndexOf(static_cast<UChar32>(value), start, length));
            }
        }
        for (const auto& needle : needles) {
            const auto source = Native(needle);
            const auto size = static_cast<std::int32_t>(needle.size());
            Require(LastText(Guest(text), Guest(source)) == text.lastIndexOf(source));
            for (const auto start : positions) {
                for (const auto length : positions)
                    Require(LastTextIn(Guest(text), Guest(source), start, length) == text.lastIndexOf(source, start, length));
                for (const auto length : {size, -1, -2, Minimum})
                    Require(LastUnits(Guest(text), needle.c_str(), length, start) ==
                            text.lastIndexOf(needle.c_str(), length, start));
            }
        }
    }
}

void SpecialStrings() {
    const icu::UnicodeString text(u"abc");
    icu::UnicodeString bogus;
    bogus.setToBogus();
    Require(LastText(Guest(text), Guest(bogus)) == -1);
    Require(LastTextIn(Guest(text), Guest(bogus), 0, 3) == -1);
    icu::UnicodeString open(u"abc");
    Require(open.getBuffer(8) != nullptr);
    for (const auto* self : {&bogus, &open}) {
        Require(LastUnit(Guest(*self), u'a') == -1);
        Require(LastCodePoint(Guest(*self), 'a') == -1);
        Require(LastCodePointIn(Guest(*self), 'a', 0, 3) == -1);
        Require(LastUnits(Guest(*self), u"a", 1, 0) == -1);
        Require(LastText(Guest(*self), Guest(text)) == -1);
        Require(LastTextIn(Guest(*self), Guest(text), 0, 3) == -1);
    }
    open.releaseBuffer(0);
    Require(LastUnits(Guest(text), nullptr, 1, 0) == -1);
    Require(LastUnits(Guest(text), nullptr, -1, 0) == -1);
}

void GuestMemory() {
    GuardedBuffer storage;
    auto* array = storage.At<char16_t>(3);
    std::memcpy(array, u"aba", 3 * sizeof(char16_t));
    storage.ReadOnly();
    alignas(8) unsigned char raw[64]{};
    const std::int16_t flags = 3 << 5;
    std::memcpy(raw + 8, &flags, sizeof(flags));
    std::memcpy(raw + 24, &array, sizeof(array));
    const auto* text = reinterpret_cast<const Icu::UnicodeString*>(raw);
    const icu::UnicodeString needle(u"ba");
    const auto* inaccessible = reinterpret_cast<const Icu::UnicodeString*>(array + 3);
    errno = 71;
    Require(LastUnit(text, u'a') == 2);
    Require(LastCodePointIn(text, 'a', 0, 2) == 0);
    Require(LastUnits(text, array + 1, 2, 0) == 1);
    Require(LastText(text, Guest(needle)) == 1);
    Require(LastTextIn(text, text, 0, 3) == 0);
    Require(LastUnits(text, array + 3, 0, 0) == -1);
    Require(LastUnits(text, array - 4000, 4003, 0) == -1);
    Require(errno == 71);
    RequireThrows([&] { LastUnits(text, array + 3, 1, 0); });
    RequireThrows([&] { LastUnits(text, array + 3, -1, 0); });
    RequireThrows([&] { LastUnits(text, array, -1, 0); });
    RequireThrows([&] { LastUnit(inaccessible, u'a'); });
    RequireThrows([&] { LastCodePoint(inaccessible, 'a'); });
    RequireThrows([&] { LastCodePointIn(inaccessible, 'a', 0, 1); });
    RequireThrows([&] { LastUnits(inaccessible, u"a", 1, 0); });
    RequireThrows([&] { LastText(text, inaccessible); });
    RequireThrows([&] { LastTextIn(inaccessible, text, 0, 1); });
}

}

int main() {
    Expected();
    MatchesIcu();
    SpecialStrings();
    const char16_t sample[] = u" \u200exy! ";
    Require(_ZN6icu_6812PatternProps8isSyntaxEi_nid_postfix('!'));
    Require(!_ZN6icu_6812PatternProps8isSyntaxEi_nid_postfix(-1));
    Require(_ZN6icu_6812PatternProps12isWhiteSpaceEi_nid_postfix(0x200e));
    Require(!_ZN6icu_6812PatternProps12isWhiteSpaceEi_nid_postfix(0xa0));
    Require(_ZN6icu_6812PatternProps20isSyntaxOrWhiteSpaceEi_nid_postfix(' '));
    Require(_ZN6icu_6812PatternProps14skipWhiteSpaceEPKDsi_nid_postfix(sample, 6) == sample + 2);
    Require(_ZN6icu_6812PatternProps14skipIdentifierEPKDsi_nid_postfix(sample + 2, 4) == sample + 4);
    Require(_ZN6icu_6812PatternProps12isIdentifierEPKDsi_nid_postfix(sample + 2, 2));
    Require(!_ZN6icu_6812PatternProps12isIdentifierEPKDsi_nid_postfix(sample + 2, 3));
    Require(!_ZN6icu_6812PatternProps12isIdentifierEPKDsi_nid_postfix(nullptr, 0));
    std::int32_t size = 6;
    Require(_ZN6icu_6812PatternProps14trimWhiteSpaceEPKDsRi_nid_postfix(sample, &size) == sample + 2 && size == 3);
    size = 2;
    Require(_ZN6icu_6812PatternProps14trimWhiteSpaceEPKDsRi_nid_postfix(sample, &size) == sample + 2 && size == 0);
    Require(_ZN6icu_6812PatternProps14skipWhiteSpaceERKNS_13UnicodeStringEi_nid_postfix(Guest(icu::UnicodeString(sample)), 1) == 2);
    GuestMemory();
}
