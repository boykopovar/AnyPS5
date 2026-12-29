#include "prx/libSceIcu/FilteredNormalizerChecks.hpp"
#include "prx/libSceIcu/Normalization.hpp"
#include "prx/libSceIcu/Set.hpp"
#include "prx/libSceIcu/tests/RecoveredSignatureChecks.hpp"
#include "tests/GuardedBuffer.hpp"
#include "unicode/unistr.h"
#include "unicode/unorm.h"
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace {

using IcuRecoveredTest::Require;
using IcuRecoveredTest::RequireThrows;

constexpr auto QuickCheck = _ZN6icu_6810Normalizer10quickCheckERKNS_13UnicodeStringE18UNormalizationModeiR10UErrorCode_nid_postfix;
constexpr auto IsNormalized = _ZN6icu_6810Normalizer12isNormalizedERKNS_13UnicodeStringE18UNormalizationModeiR10UErrorCode_nid_postfix;
constexpr auto IsNormalizedDefault = _ZN6icu_6810Normalizer12isNormalizedERKNS_13UnicodeStringE18UNormalizationModeR10UErrorCode_nid_postfix;
constexpr auto FilteredQuickCheck = _ZNK6icu_6819FilteredNormalizer210quickCheckERKNS_13UnicodeStringER10UErrorCode_nid_postfix;
constexpr auto FilteredIsNormalized = _ZNK6icu_6819FilteredNormalizer212isNormalizedERKNS_13UnicodeStringER10UErrorCode_nid_postfix;
constexpr auto FilteredSpan = _ZNK6icu_6819FilteredNormalizer217spanQuickCheckYesERKNS_13UnicodeStringER10UErrorCode_nid_postfix;

static_assert(sizeof(icu::UnicodeString) == 64);

const Icu::UnicodeString* Guest(const icu::UnicodeString& text) {
    return reinterpret_cast<const Icu::UnicodeString*>(&text);
}

void Check(std::u16string_view input, std::int32_t mode, std::int32_t options,
           UNormalizationCheckResult quick, bool normalized) {
    const icu::UnicodeString text(input.data(), static_cast<std::int32_t>(input.size()));
    std::int32_t status = U_ZERO_ERROR;
    Require(QuickCheck(Guest(text), mode, options, &status) == quick);
    Require(status == U_ZERO_ERROR);
    status = U_USING_DEFAULT_WARNING;
    Require(IsNormalized(Guest(text), mode, options, &status) == normalized);
    Require(status == U_USING_DEFAULT_WARNING);
    if (options != 0) return;
    Require(IsNormalizedDefault(Guest(text), mode, &status) == normalized);
    Require(status == U_USING_DEFAULT_WARNING);
}

void Modes() {
    Check(u"", UNORM_NFC, 0, UNORM_YES, true);
    Check(u"\u00e9", UNORM_NFC, 0, UNORM_YES, true);
    Check(u"\u00e9", UNORM_NFD, 0, UNORM_NO, false);
    Check(u"e\u0301", UNORM_NFD, 0, UNORM_YES, true);
    Check(u"e\u0301", UNORM_NFC, 0, UNORM_MAYBE, false);
    Check(u"\u0301", UNORM_NFC, 0, UNORM_MAYBE, true);
    Check(u"\u00e9\u0327", UNORM_FCD, 0, UNORM_NO, false);
    Check(u"\ufb01", UNORM_NFKD, 0, UNORM_NO, false);
    Check(u"\u1d2c", UNORM_NFKC, 0, UNORM_NO, false);
    Check(u"\u1d2c", UNORM_NFKC, UNORM_UNICODE_3_2, UNORM_YES, true);
    Check(u"\ufb01", UNORM_NFKC, UNORM_UNICODE_3_2, UNORM_NO, false);
    Check(u"e\u0301", UNORM_NONE, 0, UNORM_YES, true);
    Check(u"e\u0301", -1, 0, UNORM_YES, true);
    std::u16string text(1100, u'x');
    text[256] = 0;
    text += u"e\u0301";
    Check(text, UNORM_NFC, 0, UNORM_MAYBE, false);
}

void Filters() {
    std::int32_t status = U_ZERO_ERROR;
    const auto* nfd = unorm2_getNFDInstance_nid_postfix(&status);
    const auto* nfc = unorm2_getNFCInstance_nid_postfix(&status);
    Require(nfd && nfc && status == U_ZERO_ERROR);
    auto* set = uset_openEmpty_nid_postfix();
    Require(set != nullptr);
    uset_add_nid_postfix(set, 0x00e9);
    auto* filtered = unorm2_openFiltered_nid_postfix(nfd, set, &status);
    Require(filtered && status == U_ZERO_ERROR);
    const icu::UnicodeString excluded(u"\u00c5");
    Require(FilteredQuickCheck(filtered, Guest(excluded), &status) == UNORM_YES);
    Require(FilteredIsNormalized(filtered, Guest(excluded), &status) == 1);
    Require(FilteredSpan(filtered, Guest(excluded), &status) == 1);
    const icu::UnicodeString mixed(u"\U0001f642\u00c5\u00e9");
    Require(FilteredQuickCheck(filtered, Guest(mixed), &status) == UNORM_NO);
    Require(FilteredIsNormalized(filtered, Guest(mixed), &status) == 0);
    Require(FilteredSpan(filtered, Guest(mixed), &status) == 3);
    Require(status == U_ZERO_ERROR);
    unorm2_close_nid_postfix(filtered);

    uset_add_nid_postfix(set, u'e');
    uset_add_nid_postfix(set, 0x301);
    filtered = unorm2_openFiltered_nid_postfix(nfc, set, &status);
    Require(filtered && status == U_ZERO_ERROR);
    uset_close_nid_postfix(set);
    const icu::UnicodeString decomposed(u"xe\u0301");
    Require(FilteredQuickCheck(filtered, Guest(decomposed), &status) == UNORM_MAYBE);
    Require(FilteredIsNormalized(filtered, Guest(decomposed), &status) == 0);
    Require(FilteredSpan(filtered, Guest(decomposed), &status) == 1);
    Require(status == U_ZERO_ERROR);

    icu::UnicodeString bogus;
    bogus.setToBogus();
    Require(FilteredQuickCheck(filtered, Guest(bogus), &status) == UNORM_MAYBE);
    Require(status == U_ILLEGAL_ARGUMENT_ERROR);
    status = U_ZERO_ERROR;
    Require(FilteredSpan(filtered, Guest(bogus), &status) == 0);
    Require(status == U_ILLEGAL_ARGUMENT_ERROR);
    unorm2_close_nid_postfix(filtered);
}

void GuestMemory() {
    GuardedBuffer storage;
    char16_t* array = storage.At<char16_t>(3);
    array[0] = u'x';
    array[1] = 0;
    array[2] = 0x00e9;
    storage.ReadOnly();
    alignas(8) unsigned char raw[64]{};
    const std::int16_t flags = (3 << 5) | 4;
    std::memcpy(raw + 8, &flags, sizeof(flags));
    std::memcpy(raw + 24, &array, sizeof(array));
    const auto* text = reinterpret_cast<const Icu::UnicodeString*>(raw);
    std::int32_t status = U_ZERO_ERROR;
    Require(QuickCheck(text, UNORM_NFD, 0, &status) == UNORM_NO);
    Require(IsNormalized(text, UNORM_NFD, 0, &status) == 0);
    Require(IsNormalizedDefault(text, UNORM_NFD, &status) == 0);
    Require(status == U_ZERO_ERROR);

    icu::UnicodeString open;
    Require(open.getBuffer(0) != nullptr);
    Require(QuickCheck(Guest(open), UNORM_NFC, 0, &status) == UNORM_MAYBE);
    Require(status == U_ILLEGAL_ARGUMENT_ERROR);
    status = U_ZERO_ERROR;
    Require(IsNormalizedDefault(Guest(open), UNORM_NFC, &status) == 0);
    Require(status == U_ILLEGAL_ARGUMENT_ERROR);
    open.releaseBuffer(0);
    status = U_ZERO_ERROR;

    const auto* inaccessible = reinterpret_cast<const Icu::UnicodeString*>(array + 3);
    RequireThrows([&] { QuickCheck(inaccessible, UNORM_NFC, 0, &status); });
    RequireThrows([&] { IsNormalized(text, UNORM_NFC, 0, nullptr); });
    RequireThrows([&] { IsNormalizedDefault(inaccessible, UNORM_NFC, &status); });
    RequireThrows([&] { IsNormalizedDefault(text, UNORM_NFC, nullptr); });
    GuardedBuffer errors;
    auto* failure = errors.At<std::int32_t>(1);
    *failure = U_MEMORY_ALLOCATION_ERROR;
    errors.ReadOnly();
    Require(QuickCheck(inaccessible, UNORM_NFC, 0, failure) == UNORM_MAYBE);
    Require(IsNormalized(inaccessible, UNORM_NFC, 0, failure) == 0);
    Require(IsNormalizedDefault(inaccessible, UNORM_NFC, failure) == 0);
    Require(FilteredQuickCheck(nullptr, inaccessible, failure) == UNORM_MAYBE);
    Require(FilteredIsNormalized(nullptr, inaccessible, failure) == 0);
    Require(FilteredSpan(nullptr, inaccessible, failure) == 0);
    Require(*failure == U_MEMORY_ALLOCATION_ERROR);
}

}

int main() {
    Modes();
    Filters();
    GuestMemory();
}
