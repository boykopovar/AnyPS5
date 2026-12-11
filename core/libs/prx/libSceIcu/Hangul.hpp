#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

extern "C" {
std::int32_t APS5_VABI _ZN6icu_686Hangul9decomposeEiPDs_nid_postfix(std::int32_t, char16_t*);
void APS5_VABI _ZN6icu_686Hangul19getRawDecompositionEiPDs_nid_postfix(std::int32_t, char16_t*);
std::int8_t APS5_VABI _ZN6icu_686Hangul8isHangulEi_nid_postfix(std::int32_t);
std::int8_t APS5_VABI _ZN6icu_686Hangul10isHangulLVEi_nid_postfix(std::int32_t);
std::int8_t APS5_VABI _ZN6icu_686Hangul6isJamoEi_nid_postfix(std::int32_t);
std::int8_t APS5_VABI _ZN6icu_686Hangul7isJamoLEi_nid_postfix(std::int32_t);
std::int8_t APS5_VABI _ZN6icu_686Hangul7isJamoTEi_nid_postfix(std::int32_t);
std::int8_t APS5_VABI _ZN6icu_686Hangul7isJamoVEi_nid_postfix(std::int32_t);
}
