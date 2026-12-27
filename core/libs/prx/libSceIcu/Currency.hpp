#pragma once
#include "prx/libSceIcu/Enumeration.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

using UCurrRegistryKey = const void*;

extern "C" {
std::int32_t APS5_VABI ucurr_countCurrencies_nid_postfix(const char* locale, double date, std::int32_t* status);
std::int32_t APS5_VABI ucurr_forLocale_nid_postfix(const char* locale, char16_t* buffer, std::int32_t capacity,
                                                   std::int32_t* status);
std::int32_t APS5_VABI ucurr_forLocaleAndDate_nid_postfix(const char* locale, double date, std::int32_t index,
                                                          char16_t* buffer, std::int32_t capacity, std::int32_t* status);
std::int32_t APS5_VABI ucurr_getDefaultFractionDigits_nid_postfix(const char16_t* currency, std::int32_t* status);
std::int32_t APS5_VABI ucurr_getDefaultFractionDigitsForUsage_nid_postfix(const char16_t* currency, std::int32_t usage,
                                                                          std::int32_t* status);
UEnumeration* APS5_VABI ucurr_getKeywordValuesForLocale_nid_postfix(const char* key, const char* locale,
                                                                    std::int8_t commonlyUsed, std::int32_t* status);
std::int32_t APS5_VABI ucurr_getNumericCode_nid_postfix(const char16_t* currency);
const char16_t* APS5_VABI ucurr_getPluralName_nid_postfix(const char16_t* currency, const char* locale,
                                                          std::int8_t* isChoiceFormat, const char* pluralCount,
                                                          std::int32_t* length, std::int32_t* status);
double APS5_VABI ucurr_getRoundingIncrement_nid_postfix(const char16_t* currency, std::int32_t* status);
double APS5_VABI ucurr_getRoundingIncrementForUsage_nid_postfix(const char16_t* currency, std::int32_t usage,
                                                                std::int32_t* status);
std::int8_t APS5_VABI ucurr_isAvailable_nid_postfix(const char16_t* currency, double from, double to, std::int32_t* status);
UCurrRegistryKey APS5_VABI ucurr_register_nid_postfix(const char16_t* currency, const char* locale, std::int32_t* status);
std::int8_t APS5_VABI ucurr_unregister_nid_postfix(UCurrRegistryKey key, std::int32_t* status);
}
