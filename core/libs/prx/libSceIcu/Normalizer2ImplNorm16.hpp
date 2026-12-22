#pragma once
#include "prx/libSceIcu/Normalizer2ImplQueries.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

extern "C" {
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl8isCompNoEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl7isMaybeEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl18isMaybeOrNonZeroCCEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl11isHangulLVTEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl18isCompYesAndZeroCCEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl21isDecompNoAlgorithmicEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16);
std::uint8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl30getTrailCCFromCompYesAndZeroCCEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16);
std::int32_t APS5_VABI _ZNK6icu_6815Normalizer2Impl19getAlgorithmicDeltaEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16);
const std::uint16_t* APS5_VABI _ZNK6icu_6815Normalizer2Impl10getMappingEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl21hasCompBoundaryBeforeEit_nid_postfix(const Icu::Normalizer2Impl* impl, std::int32_t c, std::uint16_t norm16);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl26norm16HasCompBoundaryAfterEta_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16, std::int8_t onlyContiguous);
std::int8_t APS5_VABI _ZNK6icu_6815Normalizer2Impl31isTrailCC01ForCompBoundaryAfterEt_nid_postfix(const Icu::Normalizer2Impl* impl, std::uint16_t norm16);
}
