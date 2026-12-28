#pragma once

#include "SceTypes.hpp"
#include <cstdint>

extern "C" {

std::int8_t APS5_VABI _ZN6icu_6812PatternProps8isSyntaxEi_nid_postfix(std::int32_t character);
std::int8_t APS5_VABI _ZN6icu_6812PatternProps20isSyntaxOrWhiteSpaceEi_nid_postfix(std::int32_t character);
std::int8_t APS5_VABI _ZN6icu_6812PatternProps12isWhiteSpaceEi_nid_postfix(std::int32_t character);
std::int8_t APS5_VABI _ZN6icu_6812PatternProps12isIdentifierEPKDsi_nid_postfix(const char16_t* text, std::int32_t length);
const char16_t* APS5_VABI _ZN6icu_6812PatternProps14skipIdentifierEPKDsi_nid_postfix(const char16_t* text, std::int32_t length);
const char16_t* APS5_VABI _ZN6icu_6812PatternProps14skipWhiteSpaceEPKDsi_nid_postfix(const char16_t* text, std::int32_t length);
std::int32_t APS5_VABI _ZN6icu_6812PatternProps14skipWhiteSpaceERKNS_13UnicodeStringEi_nid_postfix(const void* text, std::int32_t start);
const char16_t* APS5_VABI _ZN6icu_6812PatternProps14trimWhiteSpaceEPKDsRi_nid_postfix(const char16_t* text, std::int32_t* length);

}
