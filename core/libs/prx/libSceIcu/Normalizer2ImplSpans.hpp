#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

namespace Icu {
struct Normalizer2Impl;
} // namespace Icu

extern "C" {
const char16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl17composeQuickCheckEPKDsS2_aP25UNormalizationCheckResult_nid_postfix(
    const Icu::Normalizer2Impl*, const char16_t*, const char16_t*, std::int8_t, std::int32_t*);
const char16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl20findNextCompBoundaryEPKDsS2_a_nid_postfix(const Icu::Normalizer2Impl*,
                                                                                                const char16_t*, const char16_t*,
                                                                                                std::int8_t);
const char16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl19findNextFCDBoundaryEPKDsS2__nid_postfix(const Icu::Normalizer2Impl*,
                                                                                               const char16_t*, const char16_t*);
const char16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl24findPreviousCompBoundaryEPKDsS2_a_nid_postfix(const Icu::Normalizer2Impl*,
                                                                                                    const char16_t*,
                                                                                                    const char16_t*, std::int8_t);
const char16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl23findPreviousFCDBoundaryEPKDsS2__nid_postfix(const Icu::Normalizer2Impl*,
                                                                                                   const char16_t*,
                                                                                                   const char16_t*);
std::uint8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl18getPreviousTrailCCEPKDsS2__nid_postfix(const Icu::Normalizer2Impl*,
                                                                                          const char16_t*, const char16_t*);
std::uint8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl18getPreviousTrailCCEPKhS2__nid_postfix(const Icu::Normalizer2Impl*,
                                                                                         const std::uint8_t*, const std::uint8_t*);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl20hasCompBoundaryAfterEPKDsS2_a_nid_postfix(const Icu::Normalizer2Impl*,
                                                                                            const char16_t*, const char16_t*,
                                                                                            std::int8_t);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl20hasCompBoundaryAfterEPKhS2_a_nid_postfix(const Icu::Normalizer2Impl*,
                                                                                           const std::uint8_t*, const std::uint8_t*,
                                                                                           std::int8_t);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl21hasCompBoundaryBeforeEPKDsS2__nid_postfix(const Icu::Normalizer2Impl*,
                                                                                             const char16_t*, const char16_t*);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl21hasCompBoundaryBeforeEPKhS2__nid_postfix(const Icu::Normalizer2Impl*,
                                                                                            const std::uint8_t*,
                                                                                            const std::uint8_t*);
std::uint16_t APS5_VABI _ZNK6icu_6815Normalizer2Impl9nextFCD16ERPKDsS2__nid_postfix(const Icu::Normalizer2Impl*, const char16_t**,
                                                                                  const char16_t*);
std::uint16_t APS5_VABI _ZNK6icu_6815Normalizer2Impl13previousFCD16EPKDsRS2__nid_postfix(const Icu::Normalizer2Impl*,
                                                                                       const char16_t*, const char16_t**);
}
