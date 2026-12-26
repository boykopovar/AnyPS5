// © 2016 and later: Unicode, Inc. and others.
// License & terms of use: http://www.unicode.org/copyright.html
/*
 *************************************************************************
 * COPYRIGHT:
 * Copyright (c) 1996-2012, International Business Machines Corporation and
 * others. All Rights Reserved.
 *************************************************************************
 */
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/normlzr.cpp

#include "prx/libSceIcu/FilteredNormalizerChecks.hpp"
#include "prx/libSceIcu/GuestUnicodeString.hpp"
#include "prx/libSceIcu/Normalizer2Guest.hpp"
#include "prx/libc/include/General.hpp"
#include "normalizer2impl.h"
#include "uprops.h"
#include "unicode/normalizer2.h"
#include "unicode/stringpiece.h"
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

const icu::FilteredNormalizer2* Filtered(const Icu::Normalizer2* normalizer, const char* caller) {
    if (!normalizer) throw std::invalid_argument(std::string(caller) + ": null normalizer");
    const auto* filtered = dynamic_cast<const icu::FilteredNormalizer2*>(reinterpret_cast<const icu::Normalizer2*>(normalizer));
    if (!filtered) NotImplemented_nid_no_patch(caller);
    return filtered;
}

template <typename TResult>
using StringCheck = TResult (icu::Normalizer2::*)(const icu::UnicodeString&, UErrorCode&) const;

template <typename TResult>
TResult CheckMode(const Icu::UnicodeString* source, std::int32_t mode, std::int32_t options, std::int32_t* error,
                  const char* caller, StringCheck<TResult> check, TResult failure) {
    return Icu::Normalizer2Guest::WithStatus<TResult>(error, caller, [&](UErrorCode& status) {
        const auto form = mode >= UNORM_NONE && mode <= UNORM_FCD ? static_cast<UNormalizationMode>(mode) : UNORM_NONE;
        const auto* normalizer = icu::Normalizer2Factory::getInstance(form, status);
        if (U_FAILURE(status)) return failure;
        icu::UnicodeString text;
        if (form != UNORM_NONE || (options & UNORM_UNICODE_3_2)) {
            Icu::ReadGuestUnicodeString_nid_no_patch(text, source, caller);
        }
        if (!(options & UNORM_UNICODE_3_2)) return (normalizer->*check)(text, status);
        const auto* filter = icu::uniset_getUnicode32Instance(status);
        if (U_FAILURE(status)) return failure;
        const icu::FilteredNormalizer2 filtered(*normalizer, *filter);
        return (filtered.*check)(text, status);
    });
}

template <typename TResult>
TResult CheckFiltered(const Icu::Normalizer2* normalizer, const Icu::UnicodeString* source, std::int32_t* error,
                      const char* caller, StringCheck<TResult> check, TResult failure) {
    return Icu::Normalizer2Guest::WithStatus<TResult>(error, caller, [&](UErrorCode& status) {
        if (U_FAILURE(status)) return failure;
        const auto* filtered = Filtered(normalizer, caller);
        icu::UnicodeString text;
        Icu::ReadGuestUnicodeString_nid_no_patch(text, source, caller);
        return (filtered->*check)(text, status);
    });
}

}

extern "C" {

std::uint8_t APS5_VABI _ZNK6icu_6819FilteredNormalizer217getCombiningClassEi_nid_postfix(const Icu::Normalizer2* normalizer,
                                                                                        std::int32_t character) {
    return Filtered(normalizer, __func__)->icu::FilteredNormalizer2::getCombiningClass(character);
}

std::int8_t APS5_VABI _ZNK6icu_6819FilteredNormalizer216hasBoundaryAfterEi_nid_postfix(const Icu::Normalizer2* normalizer,
                                                                                     std::int32_t character) {
    return static_cast<std::int8_t>(Filtered(normalizer, __func__)->icu::FilteredNormalizer2::hasBoundaryAfter(character));
}

std::int8_t APS5_VABI _ZNK6icu_6819FilteredNormalizer216isNormalizedUTF8ENS_11StringPieceER10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, const char* data, std::int32_t length, std::int32_t* error) {
    const char* caller = __func__;
    const auto* filtered = Filtered(normalizer, caller);
    return Icu::Normalizer2Guest::WithStatus<std::int8_t>(error, caller, [filtered, data, length, caller](UErrorCode& status) {
        if (U_FAILURE(status)) return std::int8_t{0};
        std::vector<char> bytes(length > 0 ? static_cast<std::size_t>(length) : 0);
        if (!bytes.empty() && !GuestCopyIn_nid_no_patch(bytes.data(), data, bytes.size()))
            throw std::invalid_argument(std::string(caller) + ": unreadable text");
        const icu::StringPiece text(bytes.empty() ? data : bytes.data(), length);
        return static_cast<std::int8_t>(filtered->icu::FilteredNormalizer2::isNormalizedUTF8(text, status));
    });
}

std::int32_t APS5_VABI _ZN6icu_6810Normalizer10quickCheckERKNS_13UnicodeStringE18UNormalizationModeiR10UErrorCode_nid_postfix(
    const Icu::UnicodeString* source, std::int32_t mode, std::int32_t options, std::int32_t* error) {
    return CheckMode(source, mode, options, error, __func__, &icu::Normalizer2::quickCheck, UNORM_MAYBE);
}

std::int8_t APS5_VABI _ZN6icu_6810Normalizer12isNormalizedERKNS_13UnicodeStringE18UNormalizationModeiR10UErrorCode_nid_postfix(
    const Icu::UnicodeString* source, std::int32_t mode, std::int32_t options, std::int32_t* error) {
    return CheckMode(source, mode, options, error, __func__, &icu::Normalizer2::isNormalized, UBool{false});
}

std::int8_t APS5_VABI _ZN6icu_6810Normalizer12isNormalizedERKNS_13UnicodeStringE18UNormalizationModeR10UErrorCode_nid_postfix(
    const Icu::UnicodeString* source, std::int32_t mode, std::int32_t* error) {
    return CheckMode(source, mode, 0, error, __func__, &icu::Normalizer2::isNormalized, UBool{false});
}

std::int32_t APS5_VABI _ZNK6icu_6819FilteredNormalizer210quickCheckERKNS_13UnicodeStringER10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, const Icu::UnicodeString* source, std::int32_t* error) {
    return CheckFiltered(normalizer, source, error, __func__, &icu::Normalizer2::quickCheck, UNORM_MAYBE);
}

std::int8_t APS5_VABI _ZNK6icu_6819FilteredNormalizer212isNormalizedERKNS_13UnicodeStringER10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, const Icu::UnicodeString* source, std::int32_t* error) {
    return CheckFiltered(normalizer, source, error, __func__, &icu::Normalizer2::isNormalized, UBool{false});
}

std::int32_t APS5_VABI _ZNK6icu_6819FilteredNormalizer217spanQuickCheckYesERKNS_13UnicodeStringER10UErrorCode_nid_postfix(
    const Icu::Normalizer2* normalizer, const Icu::UnicodeString* source, std::int32_t* error) {
    return CheckFiltered(normalizer, source, error, __func__, &icu::Normalizer2::spanQuickCheckYes, std::int32_t{0});
}

}
