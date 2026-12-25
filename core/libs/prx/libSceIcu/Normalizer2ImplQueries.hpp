#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

namespace Icu {
struct Normalizer2Impl;
} // namespace Icu

extern "C" {
std::uint8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl21getCCFromYesOrMaybeCPEi_nid_postfix(const Icu::Normalizer2Impl*, std::int32_t);
std::uint16_t APS5_VABI _ZNK6icu_6815Normalizer2Impl8getFCD16Ei_nid_postfix(const Icu::Normalizer2Impl*, std::int32_t);
std::uint16_t APS5_VABI _ZNK6icu_6815Normalizer2Impl20getFCD16FromNormDataEi_nid_postfix(const Icu::Normalizer2Impl*, std::int32_t);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl19hasFCDBoundaryAfterEi_nid_postfix(const Icu::Normalizer2Impl*, std::int32_t);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl20hasFCDBoundaryBeforeEi_nid_postfix(const Icu::Normalizer2Impl*, std::int32_t);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl11isCompInertEia_nid_postfix(const Icu::Normalizer2Impl*, std::int32_t, std::int8_t);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl13isDecompInertEi_nid_postfix(const Icu::Normalizer2Impl*, std::int32_t);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl10isFCDInertEi_nid_postfix(const Icu::Normalizer2Impl*, std::int32_t);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl31singleLeadMightHaveNonZeroFCD16Ei_nid_postfix(const Icu::Normalizer2Impl*,
                                                                                                std::int32_t);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl21isCanonSegmentStarterEi_nid_postfix(const Icu::Normalizer2Impl*, std::int32_t);
}
