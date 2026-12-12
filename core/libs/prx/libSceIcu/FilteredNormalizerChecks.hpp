#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

namespace Icu {
struct Normalizer2;
} // namespace Icu

extern "C" {
std::uint8_t APS5_VABI _ZNK6icu_6819FilteredNormalizer217getCombiningClassEi_nid_postfix(const Icu::Normalizer2*, std::int32_t);
std::int8_t APS5_VABI _ZNK6icu_6819FilteredNormalizer216hasBoundaryAfterEi_nid_postfix(const Icu::Normalizer2*, std::int32_t);
std::int8_t APS5_VABI _ZNK6icu_6819FilteredNormalizer216isNormalizedUTF8ENS_11StringPieceER10UErrorCode_nid_postfix(
    const Icu::Normalizer2*, const char*, std::int32_t, std::int32_t*);
}
