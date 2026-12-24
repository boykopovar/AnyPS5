#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

namespace Icu {
struct Normalizer2;
struct UnicodeString;
} // namespace Icu

extern "C" {
std::uint8_t APS5_VABI _ZNK6icu_6819FilteredNormalizer217getCombiningClassEi_nid_postfix(const Icu::Normalizer2*, std::int32_t);
std::int8_t APS5_VABI _ZNK6icu_6819FilteredNormalizer216hasBoundaryAfterEi_nid_postfix(const Icu::Normalizer2*, std::int32_t);
std::int8_t APS5_VABI _ZNK6icu_6819FilteredNormalizer216isNormalizedUTF8ENS_11StringPieceER10UErrorCode_nid_postfix(
    const Icu::Normalizer2*, const char*, std::int32_t, std::int32_t*);
std::int32_t APS5_VABI _ZN6icu_6810Normalizer10quickCheckERKNS_13UnicodeStringE18UNormalizationModeiR10UErrorCode_nid_postfix(
    const Icu::UnicodeString*, std::int32_t, std::int32_t, std::int32_t*);
std::int8_t APS5_VABI _ZN6icu_6810Normalizer12isNormalizedERKNS_13UnicodeStringE18UNormalizationModeiR10UErrorCode_nid_postfix(
    const Icu::UnicodeString*, std::int32_t, std::int32_t, std::int32_t*);
std::int8_t APS5_VABI _ZN6icu_6810Normalizer12isNormalizedERKNS_13UnicodeStringE18UNormalizationModeR10UErrorCode_nid_postfix(
    const Icu::UnicodeString*, std::int32_t, std::int32_t*);
std::int32_t APS5_VABI _ZNK6icu_6819FilteredNormalizer210quickCheckERKNS_13UnicodeStringER10UErrorCode_nid_postfix(
    const Icu::Normalizer2*, const Icu::UnicodeString*, std::int32_t*);
std::int8_t APS5_VABI _ZNK6icu_6819FilteredNormalizer212isNormalizedERKNS_13UnicodeStringER10UErrorCode_nid_postfix(
    const Icu::Normalizer2*, const Icu::UnicodeString*, std::int32_t*);
std::int32_t APS5_VABI _ZNK6icu_6819FilteredNormalizer217spanQuickCheckYesERKNS_13UnicodeStringER10UErrorCode_nid_postfix(
    const Icu::Normalizer2*, const Icu::UnicodeString*, std::int32_t*);
}
