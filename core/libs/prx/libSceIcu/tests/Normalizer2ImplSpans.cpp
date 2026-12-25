#include "prx/libSceIcu/libSceIcu.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>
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

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t Failure = 2;
constexpr std::int32_t Compose = 0;
constexpr std::int32_t Decompose = 1;
constexpr std::int32_t Fcd = 2;
constexpr std::int32_t ComposeContiguous = 3;
constexpr std::int32_t CheckNo = 0;
constexpr std::int32_t CheckMaybe = 2;
constexpr std::int32_t Untouched = 77;

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::abort();
}

void ExpectInt(std::int64_t actual, std::int64_t expected, const char* what) {
    if (actual == expected) return;
    std::fprintf(stderr, "%s returned %lld, expected %lld\n", what, static_cast<long long>(actual), static_cast<long long>(expected));
    std::abort();
}

template <typename T>
void ExpectAt(const T* actual, const T* text, std::int64_t expected, const char* what) {
    if (actual == text + expected) return;
    std::fprintf(stderr, "%s returned %p, expected %p\n", what, static_cast<const void*>(actual), static_cast<const void*>(text + expected));
    std::abort();
}

template <typename Exception, typename Function>
void ExpectThrow(Function function, const char* what) {
    try {
        function();
    } catch (const Exception&) {
        return;
    }
    Expect(false, what);
}

template <typename Function>
void ExpectAnyThrow(Function function, const char* what) {
    try {
        function();
    } catch (...) {
        return;
    }
    Expect(false, what);
}

template <typename Function>
void ExpectNotImplemented(Function function, const char* name, const char* what) {
    try {
        function();
    } catch (const std::runtime_error& error) {
        Expect(std::string(error.what()).rfind(name, 0) == 0, what);
        return;
    }
    Expect(false, what);
}

const Icu::Normalizer2* Instance(const char* name, std::int32_t mode) {
    std::int32_t error = Success;
    const auto* result =
        _ZN6icu_6811Normalizer211getInstanceEPKcS2_19UNormalization2ModeR10UErrorCode_nid_postfix(nullptr, name, mode, &error);
    ExpectInt(error, Success, "getInstance status");
    Expect(result != nullptr, "getInstance");
    return result;
}

void TestFactories() {
    std::int32_t error = Success;
    const auto* nfc = _ZN6icu_6811Normalizer214getNFCInstanceER10UErrorCode_nid_postfix(&error);
    const auto* nfd = _ZN6icu_6811Normalizer214getNFDInstanceER10UErrorCode_nid_postfix(&error);
    const auto* nfkcCasefold = _ZN6icu_6811Normalizer223getNFKCCasefoldInstanceER10UErrorCode_nid_postfix(&error);
    const auto* nfkc = _ZN6icu_6811Normalizer215getNFKCInstanceER10UErrorCode_nid_postfix(&error);
    const auto* nfkd = _ZN6icu_6811Normalizer215getNFKDInstanceER10UErrorCode_nid_postfix(&error);
    const auto* fcd = _ZN6icu_6818Normalizer2Factory14getFCDInstanceER10UErrorCode_nid_postfix(&error);
    const auto* fcc = _ZN6icu_6818Normalizer2Factory14getFCCInstanceER10UErrorCode_nid_postfix(&error);
    const auto* nfcImpl = _ZN6icu_6818Normalizer2Factory10getNFCImplER10UErrorCode_nid_postfix(&error);
    ExpectInt(error, Success, "factory status");
    Expect(nfc && nfd && nfkcCasefold && nfkc && nfkd && fcd && fcc && nfcImpl, "factories return instances");
    Expect(nfkc == unorm2_getNFKCInstance(&error), "getNFKCInstance matches unorm2_getNFKCInstance");
    Expect(nfkd == unorm2_getNFKDInstance(&error), "getNFKDInstance matches unorm2_getNFKDInstance");
    Expect(nfkc != nfkd && nfkc != nfc && fcd != fcc && fcd != nfc && fcc != nfc, "factories return distinct modes");
    Expect(nfcImpl == _ZN6icu_6818Normalizer2Factory7getImplEPKNS_11Normalizer2E_nid_postfix(nfc), "getNFCImpl is the NFC data");
    Expect(nfcImpl == _ZN6icu_6818Normalizer2Factory7getImplEPKNS_11Normalizer2E_nid_postfix(fcd), "FCD uses the NFC data");
    Expect(nfcImpl == _ZN6icu_6818Normalizer2Factory7getImplEPKNS_11Normalizer2E_nid_postfix(fcc), "FCC uses the NFC data");

    Expect(Instance("nfc", Compose) == nfc, "getInstance nfc compose");
    Expect(Instance("nfc", Decompose) == nfd, "getInstance nfc decompose");
    Expect(Instance("nfc", Fcd) == fcd, "getInstance nfc fcd");
    Expect(Instance("nfc", ComposeContiguous) == fcc, "getInstance nfc compose contiguous");
    Expect(Instance("nfkc", Compose) == nfkc, "getInstance nfkc compose");
    Expect(Instance("nfkc", Decompose) == nfkd, "getInstance nfkc decompose");
    Expect(Instance("nfkc_cf", Compose) == nfkcCasefold, "getInstance nfkc_cf compose");
    Expect(Instance("nfc", Fcd) == unorm2_getInstance_nid_postfix(nullptr, "nfc", Fcd, &error), "getInstance matches unorm2_getInstance");

    const auto getInstance = _ZN6icu_6811Normalizer211getInstanceEPKcS2_19UNormalization2ModeR10UErrorCode_nid_postfix;
    const char* const getInstanceName = "_ZN6icu_6811Normalizer211getInstanceEPKcS2_19UNormalization2ModeR10UErrorCode_nid_postfix";
    for (std::int32_t mode : {4, -1, INT32_MAX, INT32_MIN}) {
        error = Success;
        Expect(getInstance(nullptr, "nfc", mode, &error) == nullptr, "getInstance with an unknown mode");
        ExpectInt(error, Success, "getInstance with an unknown mode status");
        Expect(getInstance(nullptr, nullptr, mode, &error) == nullptr, "getInstance with an unknown mode and a null name");
        ExpectInt(error, IllegalArgument, "getInstance with an unknown mode and a null name status");
        Expect(getInstance(nullptr, "nfkc", mode, &error) == nullptr, "getInstance with an unknown mode after a failure");
        ExpectInt(error, IllegalArgument, "getInstance with an unknown mode keeps a failure");
        error = Success;
        ExpectNotImplemented([&] { getInstance(nullptr, "custom", mode, &error); }, getInstanceName,
                             "getInstance with an unknown mode and a name that needs a data file");
    }
    error = Success;
    Expect(getInstance(nullptr, nullptr, Compose, &error) == nullptr, "getInstance with a null name");
    ExpectInt(error, IllegalArgument, "getInstance with a null name status");
    error = Success;
    Expect(getInstance("package", "", Compose, &error) == nullptr, "getInstance with an empty name");
    ExpectInt(error, IllegalArgument, "getInstance with an empty name status");
    error = Failure;
    Expect(getInstance("package", "custom", Compose, &error) == nullptr, "getInstance after a failure");
    ExpectInt(error, Failure, "getInstance after a failure status");
    Expect(_ZN6icu_6811Normalizer215getNFKCInstanceER10UErrorCode_nid_postfix(&error) == nullptr, "getNFKCInstance after a failure");
    Expect(_ZN6icu_6818Normalizer2Factory14getFCDInstanceER10UErrorCode_nid_postfix(&error) == nullptr, "getFCDInstance after a failure");
    Expect(_ZN6icu_6818Normalizer2Factory10getNFCImplER10UErrorCode_nid_postfix(&error) == nullptr, "getNFCImpl after a failure");
    ExpectInt(error, Failure, "factories keep a failure");

    error = Success;
    ExpectNotImplemented([&] { getInstance(nullptr, "custom", Compose, &error); }, getInstanceName, "getInstance with a name that needs a data file");
    ExpectNotImplemented([&] { getInstance("package", "nfc", Compose, &error); }, getInstanceName, "getInstance with a package");
    ExpectThrow<std::invalid_argument>([] { _ZN6icu_6811Normalizer215getNFKDInstanceER10UErrorCode_nid_postfix(nullptr); },
                                       "getNFKDInstance with a null status");
    ExpectThrow<std::invalid_argument>([] { _ZN6icu_6818Normalizer2Factory14getFCCInstanceER10UErrorCode_nid_postfix(nullptr); },
                                       "getFCCInstance with a null status");

    for (std::int32_t outside : {INT32_MAX, 0x10502, 0x40000}) {
        error = outside;
        Expect(getInstance(nullptr, "nfc", Compose, &error) == nullptr, "getInstance with a failure outside UErrorCode");
        Expect(getInstance(nullptr, nullptr, Compose, &error) == nullptr, "getInstance with a null name and a failure outside UErrorCode");
        Expect(_ZN6icu_6811Normalizer215getNFKCInstanceER10UErrorCode_nid_postfix(&error) == nullptr,
               "getNFKCInstance with a failure outside UErrorCode");
        Expect(_ZN6icu_6818Normalizer2Factory10getNFCImplER10UErrorCode_nid_postfix(&error) == nullptr,
               "getNFCImpl with a failure outside UErrorCode");
        ExpectInt(error, outside, "a failure outside UErrorCode is kept");
    }
    for (std::int32_t outside : {INT32_MIN, -129, -0x40000}) {
        error = outside;
        Expect(getInstance(nullptr, "nfkc", Decompose, &error) == nfkd, "getInstance with a warning outside UErrorCode");
        Expect(_ZN6icu_6811Normalizer215getNFKCInstanceER10UErrorCode_nid_postfix(&error) == nfkc,
               "getNFKCInstance with a warning outside UErrorCode");
        ExpectInt(error, outside, "a warning outside UErrorCode is kept");
        Expect(getInstance(nullptr, "", Compose, &error) == nullptr, "getInstance with an empty name and a warning outside UErrorCode");
        ExpectInt(error, IllegalArgument, "a warning outside UErrorCode is replaced by an error");
    }
}

void TestFiltered() {
    std::int32_t error = Success;
    const auto* nfc = _ZN6icu_6811Normalizer214getNFCInstanceER10UErrorCode_nid_postfix(&error);
    auto* set = uset_openEmpty_nid_postfix();
    uset_addRange_nid_postfix(set, 'A', 'Z');
    uset_addRange_nid_postfix(set, 0x300, 0x30f);
    auto* filtered = unorm2_openFiltered_nid_postfix(nfc, set, &error);
    Expect(filtered != nullptr && error == Success, "unorm2_openFiltered");

    const auto combiningClass = _ZNK6icu_6819FilteredNormalizer217getCombiningClassEi_nid_postfix;
    const auto boundaryAfter = _ZNK6icu_6819FilteredNormalizer216hasBoundaryAfterEi_nid_postfix;
    ExpectInt(combiningClass(filtered, 0x301), 230, "getCombiningClass U+0301 in the filter");
    ExpectInt(combiningClass(filtered, 0x316), 0, "getCombiningClass U+0316 outside the filter");
    ExpectInt(combiningClass(filtered, 'A'), 0, "getCombiningClass A");
    ExpectInt(boundaryAfter(filtered, 'A'), 0, "hasBoundaryAfter A in the filter");
    ExpectInt(boundaryAfter(filtered, 'a'), 1, "hasBoundaryAfter a outside the filter");
    for (std::int32_t c = -1; c <= 0x3000; ++c) {
        ExpectInt(combiningClass(filtered, c), unorm2_getCombiningClass_nid_postfix(filtered, c), "getCombiningClass matches the C API");
        ExpectInt(boundaryAfter(filtered, c), unorm2_hasBoundaryAfter_nid_postfix(filtered, c), "hasBoundaryAfter matches the C API");
    }

    const auto normalized = _ZNK6icu_6819FilteredNormalizer216isNormalizedUTF8ENS_11StringPieceER10UErrorCode_nid_postfix;
    error = Success;
    ExpectInt(normalized(filtered, "A\xcc\x81", 3, &error), 0, "isNormalizedUTF8 A U+0301");
    ExpectInt(normalized(filtered, "a\xcc\x81", 3, &error), 1, "isNormalizedUTF8 a U+0301 with a outside the filter");
    ExpectInt(normalized(filtered, "\xc3\x81", 2, &error), 1, "isNormalizedUTF8 U+00C1");
    ExpectInt(normalized(filtered, "A\xcc\x81", 1, &error), 1, "isNormalizedUTF8 honours the length");
    ExpectInt(normalized(filtered, nullptr, 0, &error), 1, "isNormalizedUTF8 empty");
    ExpectInt(normalized(filtered, "A\xcc\x81", -1, &error), 1, "isNormalizedUTF8 negative length");
    ExpectInt(error, Success, "isNormalizedUTF8 status");
    error = Failure;
    ExpectInt(normalized(filtered, "a", 1, &error), 0, "isNormalizedUTF8 after a failure");
    ExpectInt(error, Failure, "isNormalizedUTF8 keeps a failure");
    error = INT32_MAX;
    ExpectInt(normalized(filtered, "a", 1, &error), 0, "isNormalizedUTF8 after a failure outside UErrorCode");
    ExpectInt(error, INT32_MAX, "isNormalizedUTF8 keeps a failure outside UErrorCode");
    error = INT32_MIN;
    ExpectInt(normalized(filtered, "A\xcc\x81", 3, &error), 0, "isNormalizedUTF8 after a warning outside UErrorCode");
    ExpectInt(error, INT32_MIN, "isNormalizedUTF8 keeps a warning outside UErrorCode");
    error = Success;
    ExpectThrow<std::invalid_argument>([&] { normalized(filtered, nullptr, 3, &error); }, "isNormalizedUTF8 null text");
    ExpectThrow<std::invalid_argument>([&] { normalized(filtered, "a", 1, nullptr); }, "isNormalizedUTF8 null status");
    ExpectThrow<std::invalid_argument>([&] { normalized(nullptr, "a", 1, &error); }, "isNormalizedUTF8 null normalizer");
    ExpectNotImplemented([&] { normalized(nfc, "a", 1, &error); },
                         "_ZNK6icu_6819FilteredNormalizer216isNormalizedUTF8ENS_11StringPieceER10UErrorCode_nid_postfix",
                         "isNormalizedUTF8 on a normalizer that is not filtered");
    ExpectNotImplemented([&] { combiningClass(nfc, 0x301); }, "_ZNK6icu_6819FilteredNormalizer217getCombiningClassEi_nid_postfix",
                         "getCombiningClass on a normalizer that is not filtered");
    ExpectNotImplemented([&] { boundaryAfter(nfc, 'a'); }, "_ZNK6icu_6819FilteredNormalizer216hasBoundaryAfterEi_nid_postfix",
                         "hasBoundaryAfter on a normalizer that is not filtered");
    ExpectThrow<std::invalid_argument>([&] { boundaryAfter(nullptr, 'a'); }, "hasBoundaryAfter null normalizer");
    unorm2_close_nid_postfix(filtered);
    uset_close_nid_postfix(set);
}

void TestCompBoundaries(const Icu::Normalizer2Impl* impl) {
    const char16_t text[] = u"aéb1";
    const char16_t mark[] = u"e\u0301";
    const auto* unreadable = reinterpret_cast<const char16_t*>(std::uintptr_t{0x10});
    const auto next = _ZNK6icu_6815Normalizer2Impl20findNextCompBoundaryEPKDsS2_a_nid_postfix;
    const auto previous = _ZNK6icu_6815Normalizer2Impl24findPreviousCompBoundaryEPKDsS2_a_nid_postfix;
    for (std::int8_t contiguous : {std::int8_t{0}, std::int8_t{1}}) {
        ExpectAt(next(impl, text, text + 5, contiguous), text, 0, "findNextCompBoundary at a");
        ExpectAt(next(impl, text + 2, text + 5, contiguous), text, 3, "findNextCompBoundary after U+0301");
        ExpectAt(next(impl, text + 2, text + 3, contiguous), text, 3, "findNextCompBoundary at the limit");
        ExpectAt(next(impl, text + 4, text + 4, contiguous), text, 4, "findNextCompBoundary empty");
        ExpectAt(previous(impl, text, text + 3, contiguous), text, 1, "findPreviousCompBoundary before e");
        ExpectAt(previous(impl, text, text + 4, contiguous), text, 3, "findPreviousCompBoundary before b");
        ExpectAt(previous(impl, text, text + 5, contiguous), text, 5, "findPreviousCompBoundary after 1");
        ExpectAt(previous(impl, text + 2, text + 3, contiguous), text, 2, "findPreviousCompBoundary at the start");
        ExpectThrow<std::invalid_argument>([&] { next(impl, text + 3, text + 1, contiguous); }, "findNextCompBoundary reversed");
        ExpectAt(next(impl, text, nullptr, contiguous), text, 0, "findNextCompBoundary terminated at a");
        ExpectAt(next(impl, text + 2, nullptr, contiguous), text, 3, "findNextCompBoundary terminated after U+0301");
        ExpectAt(next(impl, text + 5, nullptr, contiguous), text, 5, "findNextCompBoundary terminated empty");
        ExpectAt(next(impl, mark + 1, nullptr, contiguous), mark, 2, "findNextCompBoundary terminated stops at the terminator");
        Expect(next(impl, nullptr, nullptr, contiguous) == nullptr, "findNextCompBoundary null empty");
        ExpectThrow<std::invalid_argument>([&] { next(impl, unreadable, nullptr, contiguous); }, "findNextCompBoundary unreadable terminated text");
        ExpectThrow<std::invalid_argument>([&] { previous(impl, text + 3, text + 1, contiguous); }, "findPreviousCompBoundary reversed");
    }

    const auto before16 = _ZNK6icu_6815Normalizer2Impl21hasCompBoundaryBeforeEPKDsS2__nid_postfix;
    const auto after16 = _ZNK6icu_6815Normalizer2Impl20hasCompBoundaryAfterEPKDsS2_a_nid_postfix;
    ExpectInt(before16(impl, text, text + 5), 1, "hasCompBoundaryBefore a");
    ExpectInt(before16(impl, text + 2, text + 5), 0, "hasCompBoundaryBefore U+0301");
    ExpectInt(before16(impl, text + 2, text + 2), 1, "hasCompBoundaryBefore empty");
    ExpectInt(before16(impl, nullptr, nullptr), 1, "hasCompBoundaryBefore null empty");
    const char16_t stem[] = u"\U0001D165";
    ExpectInt(before16(impl, text, nullptr), 1, "hasCompBoundaryBefore a with a null limit");
    ExpectInt(before16(impl, text + 2, nullptr), 0, "hasCompBoundaryBefore U+0301 with a null limit");
    ExpectInt(before16(impl, stem, nullptr), 0, "hasCompBoundaryBefore U+1D165 with a null limit");
    ExpectThrow<std::invalid_argument>([&] { before16(impl, unreadable, nullptr); }, "hasCompBoundaryBefore unreadable text with a null limit");
    ExpectInt(after16(impl, text, text + 2, 0), 0, "hasCompBoundaryAfter e");
    ExpectInt(after16(impl, text, text + 3, 0), 0, "hasCompBoundaryAfter U+0301");
    ExpectInt(after16(impl, text, text + 5, 0), 1, "hasCompBoundaryAfter 1");
    ExpectInt(after16(impl, text, text, 0), 1, "hasCompBoundaryAfter empty");

    const char hangul[] = "\xE1\x84\x80\xE1\x85\xA1\xEA\xB0\x80";
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(hangul);
    const auto before8 = _ZNK6icu_6815Normalizer2Impl21hasCompBoundaryBeforeEPKhS2__nid_postfix;
    const auto after8 = _ZNK6icu_6815Normalizer2Impl20hasCompBoundaryAfterEPKhS2_a_nid_postfix;
    ExpectInt(before8(impl, bytes, bytes + 9), 1, "hasCompBoundaryBefore U+1100");
    ExpectInt(before8(impl, bytes + 3, bytes + 9), 0, "hasCompBoundaryBefore U+1161");
    ExpectInt(before8(impl, bytes + 6, bytes + 9), 1, "hasCompBoundaryBefore U+AC00");
    ExpectInt(before8(impl, bytes + 9, bytes + 9), 1, "hasCompBoundaryBefore UTF-8 empty");
    ExpectInt(after8(impl, bytes, bytes + 3, 0), 0, "hasCompBoundaryAfter U+1100");
    ExpectInt(after8(impl, bytes, bytes + 9, 0), 0, "hasCompBoundaryAfter U+AC00 takes a trailing jamo");
    ExpectInt(after8(impl, bytes, bytes, 0), 1, "hasCompBoundaryAfter UTF-8 empty");
    const char ascii[] = "xyz1";
    const auto* plain = reinterpret_cast<const std::uint8_t*>(ascii);
    ExpectInt(after8(impl, plain, plain + 4, 1), 1, "hasCompBoundaryAfter 1 contiguous");
    ExpectInt(before8(impl, plain, plain + 4), 1, "hasCompBoundaryBefore x");
    ExpectThrow<std::invalid_argument>([&] { before8(impl, bytes + 3, bytes); }, "hasCompBoundaryBefore reversed");
    ExpectThrow<std::invalid_argument>([&] { after16(impl, text + 3, text, 0); }, "hasCompBoundaryAfter reversed");
}

void TestQuickCheck(const Icu::Normalizer2Impl* impl) {
    const auto check = _ZNK6icu_6815Normalizer2Impl17composeQuickCheckEPKDsS2_aP25UNormalizationCheckResult_nid_postfix;
    const char16_t maybe[] = u"aéb";
    std::int32_t result = Untouched;
    ExpectAt(check(impl, maybe, maybe + 4, 0, &result), maybe, 4, "composeQuickCheck with a result runs to the limit");
    ExpectInt(result, CheckMaybe, "composeQuickCheck e U+0301 is maybe");
    ExpectAt(check(impl, maybe, maybe + 4, 0, nullptr), maybe, 1, "composeQuickCheck stops before e");
    ExpectAt(check(impl, maybe, nullptr, 0, nullptr), maybe, 1, "composeQuickCheck terminated stops before e");
    result = Untouched;
    ExpectAt(check(impl, maybe, nullptr, 0, &result), maybe, 4, "composeQuickCheck terminated runs to the terminator");
    ExpectInt(result, CheckMaybe, "composeQuickCheck terminated result");

    const char16_t no[] = u"àb";
    result = Untouched;
    ExpectAt(check(impl, no, no + 3, 0, &result), no, 0, "composeQuickCheck U+0340");
    ExpectInt(result, CheckNo, "composeQuickCheck U+0340 is no");

    const char16_t composed[] = u"가éxyz";
    result = Untouched;
    ExpectAt(check(impl, composed, composed + 5, 1, &result), composed, 5, "composeQuickCheck composed text");
    ExpectInt(result, Untouched, "composeQuickCheck composed text leaves the result");
    ExpectAt(check(impl, composed, nullptr, 0, &result), composed, 5, "composeQuickCheck terminated composed text");

    const char16_t jamo[] = u"가";
    result = Untouched;
    ExpectAt(check(impl, jamo, jamo + 2, 0, &result), jamo, 2, "composeQuickCheck jamo");
    ExpectInt(result, CheckMaybe, "composeQuickCheck jamo is maybe");
    ExpectAt(check(impl, jamo, jamo + 2, 0, nullptr), jamo, 0, "composeQuickCheck jamo stops before L");
    ExpectThrow<std::invalid_argument>([&] { check(impl, jamo + 2, jamo, 0, nullptr); }, "composeQuickCheck reversed");
    ExpectThrow<std::invalid_argument>([&] { check(impl, nullptr, nullptr, 0, nullptr); }, "composeQuickCheck null terminated text");
}

void TestFcd(const Icu::Normalizer2Impl* impl) {
    const char16_t text[] = u"á̖b\U0001d15e";
    const auto next = _ZNK6icu_6815Normalizer2Impl19findNextFCDBoundaryEPKDsS2__nid_postfix;
    const auto previous = _ZNK6icu_6815Normalizer2Impl23findPreviousFCDBoundaryEPKDsS2__nid_postfix;
    ExpectAt(next(impl, text, text + 6), text, 0, "findNextFCDBoundary at a");
    ExpectAt(next(impl, text + 1, text + 6), text, 3, "findNextFCDBoundary after the marks");
    ExpectAt(next(impl, text + 1, text + 2), text, 2, "findNextFCDBoundary at the limit");
    ExpectAt(next(impl, text + 3, text + 1), text, 3, "findNextFCDBoundary reversed");
    ExpectAt(previous(impl, text, text + 3), text, 1, "findPreviousFCDBoundary before the marks");
    ExpectAt(previous(impl, text, text + 6), text, 4, "findPreviousFCDBoundary before U+1D15E");
    ExpectAt(previous(impl, text + 2, text + 3), text, 2, "findPreviousFCDBoundary at the start");
    ExpectAt(previous(impl, text + 3, text + 1), text, 1, "findPreviousFCDBoundary reversed");

    const auto trail16 = _ZNK6icu_6815Normalizer2Impl18getPreviousTrailCCEPKDsS2__nid_postfix;
    ExpectInt(trail16(impl, text, text + 1), 0, "getPreviousTrailCC a");
    ExpectInt(trail16(impl, text, text + 2), 230, "getPreviousTrailCC U+0301");
    ExpectInt(trail16(impl, text, text + 3), 220, "getPreviousTrailCC U+0316");
    ExpectInt(trail16(impl, text, text + 6), 216, "getPreviousTrailCC U+1D15E");
    ExpectInt(trail16(impl, text + 5, text + 6), 0, "getPreviousTrailCC lone trail surrogate");
    ExpectInt(trail16(impl, text, text), 0, "getPreviousTrailCC empty");
    const char utf8[] = "e\xC3\xA9\xF0\x9D\x85\x9E";
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(utf8);
    const auto trail8 = _ZNK6icu_6815Normalizer2Impl18getPreviousTrailCCEPKhS2__nid_postfix;
    ExpectInt(trail8(impl, bytes, bytes + 1), 0, "getPreviousTrailCC UTF-8 e");
    ExpectInt(trail8(impl, bytes, bytes + 3), 230, "getPreviousTrailCC UTF-8 U+00E9");
    ExpectInt(trail8(impl, bytes, bytes + 7), 216, "getPreviousTrailCC UTF-8 U+1D15E");
    ExpectInt(trail8(impl, bytes, bytes), 0, "getPreviousTrailCC UTF-8 empty");
    ExpectThrow<std::invalid_argument>([&] { trail8(impl, bytes + 3, bytes); }, "getPreviousTrailCC reversed");

    const auto nextFcd = _ZNK6icu_6815Normalizer2Impl9nextFCD16ERPKDsS2__nid_postfix;
    const char16_t* cursor = text;
    ExpectInt(nextFcd(impl, &cursor, text + 6), 0, "nextFCD16 a");
    ExpectAt(cursor, text, 1, "nextFCD16 a cursor");
    ExpectInt(nextFcd(impl, &cursor, text + 6), 0xe6e6, "nextFCD16 U+0301");
    ExpectAt(cursor, text, 2, "nextFCD16 U+0301 cursor");
    cursor = text + 4;
    ExpectInt(nextFcd(impl, &cursor, text + 6), 0x00d8, "nextFCD16 U+1D15E");
    ExpectAt(cursor, text, 6, "nextFCD16 U+1D15E cursor");
    cursor = text + 4;
    ExpectInt(nextFcd(impl, &cursor, text + 5), 0, "nextFCD16 lead surrogate at the limit");
    ExpectAt(cursor, text, 5, "nextFCD16 lead surrogate cursor");

    const auto previousFcd = _ZNK6icu_6815Normalizer2Impl13previousFCD16EPKDsRS2__nid_postfix;
    cursor = text + 6;
    ExpectInt(previousFcd(impl, text, &cursor), 0x00d8, "previousFCD16 U+1D15E");
    ExpectAt(cursor, text, 4, "previousFCD16 U+1D15E cursor");
    cursor = text + 3;
    ExpectInt(previousFcd(impl, text, &cursor), 0xdcdc, "previousFCD16 U+0316");
    ExpectAt(cursor, text, 2, "previousFCD16 U+0316 cursor");
    cursor = text + 6;
    ExpectInt(previousFcd(impl, text + 5, &cursor), 0, "previousFCD16 trail surrogate at the start");
    ExpectAt(cursor, text, 5, "previousFCD16 trail surrogate cursor");
    cursor = text + 2;
    ExpectThrow<std::invalid_argument>([&] { previousFcd(impl, text + 2, &cursor); }, "previousFCD16 cursor at the start");
    ExpectAt(cursor, text, 2, "previousFCD16 cursor at the start unchanged");
    ExpectThrow<std::invalid_argument>([&] { previousFcd(impl, text + 3, &cursor); }, "previousFCD16 cursor before the start");
    ExpectAt(cursor, text, 2, "previousFCD16 cursor before the start unchanged");
    ExpectThrow<std::invalid_argument>([&] { nextFcd(impl, nullptr, text); }, "nextFCD16 null cursor");
    cursor = nullptr;
    ExpectThrow<std::invalid_argument>([&] { previousFcd(impl, nullptr, &cursor); }, "previousFCD16 null text");
}

void TestPagedBoundaries(const Icu::Normalizer2Impl* impl) {
    constexpr std::uintptr_t PageBytes = 0x1000;
    constexpr std::size_t PageUnits = PageBytes / sizeof(char16_t);
    std::vector<char16_t> storage(4 * PageUnits, u'b');
    const auto address = reinterpret_cast<std::uintptr_t>(storage.data());
    char16_t* page = storage.data() + (PageBytes - address % PageBytes) % PageBytes / sizeof(char16_t);
    char16_t* boundary = page + PageUnits;
    const char16_t* end = page + 3 * PageUnits;
    const auto* distant = reinterpret_cast<const char16_t*>(reinterpret_cast<std::uintptr_t>(page) + (std::uintptr_t{1} << 46));
    const auto* low = reinterpret_cast<const char16_t*>(std::uintptr_t{0x10});
    const auto nextComp = _ZNK6icu_6815Normalizer2Impl20findNextCompBoundaryEPKDsS2_a_nid_postfix;
    const auto previousComp = _ZNK6icu_6815Normalizer2Impl24findPreviousCompBoundaryEPKDsS2_a_nid_postfix;
    const auto nextFcd = _ZNK6icu_6815Normalizer2Impl19findNextFCDBoundaryEPKDsS2__nid_postfix;
    const auto previousFcd = _ZNK6icu_6815Normalizer2Impl23findPreviousFCDBoundaryEPKDsS2__nid_postfix;

    for (std::int8_t contiguous : {std::int8_t{0}, std::int8_t{1}}) {
        ExpectAt(nextComp(impl, page + 8, distant, contiguous), page, 8, "findNextCompBoundary stops before an unreadable limit");
        ExpectAt(previousComp(impl, low, page + 8, contiguous), page, 7, "findPreviousCompBoundary stops after an unreadable start");
    }
    ExpectAt(nextFcd(impl, page + 8, distant), page, 8, "findNextFCDBoundary stops before an unreadable limit");
    ExpectAt(previousFcd(impl, low, page + 8), page, 8, "findPreviousFCDBoundary stops after an unreadable start");

    boundary[-2] = 0x301;
    boundary[-1] = 0x301;
    boundary[0] = 0x302;
    boundary[1] = u'b';
    for (const char16_t* limit : {end, distant}) {
        for (std::int8_t contiguous : {std::int8_t{0}, std::int8_t{1}}) {
            ExpectAt(nextComp(impl, boundary - 2, limit, contiguous), boundary, 1, "findNextCompBoundary across a page");
        }
        ExpectAt(nextFcd(impl, boundary - 2, limit), boundary, 1, "findNextFCDBoundary across a page");
    }

    boundary[-1] = 0xd834;
    boundary[0] = 0xdd65;
    for (const char16_t* limit : {end, distant}) {
        for (std::int8_t contiguous : {std::int8_t{0}, std::int8_t{1}}) {
            ExpectAt(nextComp(impl, boundary - 2, limit, contiguous), boundary, 1, "findNextCompBoundary with a pair across a page");
        }
        ExpectAt(nextFcd(impl, boundary - 2, limit), boundary, 1, "findNextFCDBoundary with a pair across a page");
    }

    boundary[-2] = u'b';
    boundary[1] = 0x301;
    for (const char16_t* start : {static_cast<const char16_t*>(page), low}) {
        for (std::int8_t contiguous : {std::int8_t{0}, std::int8_t{1}}) {
            ExpectAt(previousComp(impl, start, boundary + 2, contiguous), boundary, -2, "findPreviousCompBoundary with a pair across a page");
        }
        ExpectAt(previousFcd(impl, start, boundary + 2), boundary, -1, "findPreviousFCDBoundary with a pair across a page");
    }
}

class GuardedPage {
public:
    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        memory = static_cast<char*>(VirtualAlloc(nullptr, size * 3, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        Expect(memory != nullptr, "VirtualAlloc");
#else
        const auto page = sysconf(_SC_PAGESIZE);
        Expect(page > 0, "sysconf");
        size = static_cast<std::size_t>(page);
        void* mapped = mmap(nullptr, size * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Expect(mapped != MAP_FAILED, "mmap");
        memory = static_cast<char*>(mapped);
#endif
        Unreadable(0);
        Unreadable(2);
    }

    ~GuardedPage() {
#ifdef _WIN32
        VirtualFree(memory, 0, MEM_RELEASE);
#else
        munmap(memory, size * 3);
#endif
    }

    GuardedPage(const GuardedPage&) = delete;
    GuardedPage& operator=(const GuardedPage&) = delete;

    char16_t* Begin() const {
        return reinterpret_cast<char16_t*>(memory + size);
    }

    char16_t* End() const {
        return reinterpret_cast<char16_t*>(memory + 2 * size);
    }

    const char16_t* Below() const {
        return reinterpret_cast<const char16_t*>(memory);
    }

    const char16_t* Above() const {
        return reinterpret_cast<const char16_t*>(memory + 3 * size);
    }

private:
    void Unreadable(std::size_t page) {
#ifdef _WIN32
        DWORD previous = 0;
        Expect(VirtualProtect(memory + page * size, size, PAGE_NOACCESS, &previous) != 0, "VirtualProtect");
#else
        Expect(mprotect(memory + page * size, size, PROT_NONE) == 0, "mprotect");
#endif
    }

    char* memory = nullptr;
    std::size_t size = 0;
};

void TestPageEdges(const Icu::Normalizer2Impl* impl) {
    GuardedPage page;
    char16_t* begin = page.Begin();
    char16_t* end = page.End();
    const auto nextComp = _ZNK6icu_6815Normalizer2Impl20findNextCompBoundaryEPKDsS2_a_nid_postfix;
    const auto previousComp = _ZNK6icu_6815Normalizer2Impl24findPreviousCompBoundaryEPKDsS2_a_nid_postfix;
    const auto nextFcd = _ZNK6icu_6815Normalizer2Impl19findNextFCDBoundaryEPKDsS2__nid_postfix;
    const auto previousFcd = _ZNK6icu_6815Normalizer2Impl23findPreviousFCDBoundaryEPKDsS2__nid_postfix;

    begin[0] = u'b';
    begin[1] = 0x301;
    for (std::int8_t contiguous : {std::int8_t{0}, std::int8_t{1}}) {
        ExpectAt(previousComp(impl, page.Below(), begin + 2, contiguous), begin, 0,
                 "findPreviousCompBoundary at a page start does not read the page before");
    }
    begin[0] = 0xc0;
    ExpectAt(previousFcd(impl, page.Below(), begin + 2), begin, 0, "findPreviousFCDBoundary at a page start does not read the page before");

    begin[0] = 0x301;
    for (std::int8_t contiguous : {std::int8_t{0}, std::int8_t{1}}) {
        ExpectThrow<std::invalid_argument>([&] { previousComp(impl, page.Below(), begin + 2, contiguous); },
                                           "findPreviousCompBoundary reads the page before when it needs it");
        ExpectAt(previousComp(impl, begin, begin + 2, contiguous), begin, 0, "findPreviousCompBoundary stops at the start");
    }
    ExpectThrow<std::invalid_argument>([&] { previousFcd(impl, page.Below(), begin + 2); },
                                       "findPreviousFCDBoundary reads the page before when it needs it");

    end[-2] = 0x301;
    end[-1] = 0x301;
    for (std::int8_t contiguous : {std::int8_t{0}, std::int8_t{1}}) {
        ExpectThrow<std::invalid_argument>([&] { nextComp(impl, end - 2, page.Above(), contiguous); },
                                           "findNextCompBoundary reads the page after when it needs it");
        ExpectAt(nextComp(impl, end - 2, end, contiguous), end, 0, "findNextCompBoundary stops at the limit");
    }
    ExpectThrow<std::invalid_argument>([&] { nextFcd(impl, end - 2, page.Above()); }, "findNextFCDBoundary reads the page after when it needs it");
    end[-1] = u'b';
    for (std::int8_t contiguous : {std::int8_t{0}, std::int8_t{1}}) {
        ExpectAt(nextComp(impl, end - 2, page.Above(), contiguous), end, -1, "findNextCompBoundary before the last unit of a page");
    }
    ExpectAt(nextFcd(impl, end - 2, page.Above()), end, -1, "findNextFCDBoundary before the last unit of a page");
}

void TestNullImpl() {
    const char16_t text[] = u"a";
    const char16_t* cursor = text;
    ExpectThrow<std::invalid_argument>(
        [&] { _ZNK6icu_6815Normalizer2Impl17composeQuickCheckEPKDsS2_aP25UNormalizationCheckResult_nid_postfix(nullptr, text, text + 1, 0, nullptr); },
        "composeQuickCheck null");
    ExpectThrow<std::invalid_argument>([&] { _ZNK6icu_6815Normalizer2Impl20findNextCompBoundaryEPKDsS2_a_nid_postfix(nullptr, text, text + 1, 0); },
                                       "findNextCompBoundary null");
    ExpectThrow<std::invalid_argument>([&] { _ZNK6icu_6815Normalizer2Impl19findNextFCDBoundaryEPKDsS2__nid_postfix(nullptr, text, text + 1); },
                                       "findNextFCDBoundary null");
    ExpectThrow<std::invalid_argument>([&] { _ZNK6icu_6815Normalizer2Impl18getPreviousTrailCCEPKDsS2__nid_postfix(nullptr, text, text + 1); },
                                       "getPreviousTrailCC null");
    ExpectThrow<std::invalid_argument>([&] { _ZNK6icu_6815Normalizer2Impl9nextFCD16ERPKDsS2__nid_postfix(nullptr, &cursor, text + 1); },
                                       "nextFCD16 null");
    ExpectThrow<std::invalid_argument>([&] { _ZNK6icu_6815Normalizer2Impl13previousFCD16EPKDsRS2__nid_postfix(nullptr, text, &cursor); },
                                       "previousFCD16 null");
}

}

int main() {
    TestFactories();
    TestFiltered();
    std::int32_t error = Success;
    const auto* impl = _ZN6icu_6818Normalizer2Factory10getNFCImplER10UErrorCode_nid_postfix(&error);
    Expect(impl != nullptr && error == Success, "getNFCImpl");
    TestCompBoundaries(impl);
    TestQuickCheck(impl);
    TestFcd(impl);
    TestPagedBoundaries(impl);
    TestPageEdges(impl);
    TestNullImpl();
    std::puts("normalizer2 impl span tests passed");
    return 0;
}
