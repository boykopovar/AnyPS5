#pragma once
#include <cstdint>
#include "prx/libc/include/general/VabiMacros.hpp"

extern "C" {
const char* APS5_VABI locale_getKeywordsStart_nid_postfix(const char* localeID);
int APS5_VABI res_countArrayItems_nid_postfix();
int APS5_VABI res_getAlias_nid_postfix();
int APS5_VABI res_getArrayItem_nid_postfix();
int APS5_VABI res_getBinaryNoTrace_nid_postfix();
int APS5_VABI res_getIntVectorNoTrace_nid_postfix();
std::int32_t APS5_VABI res_getPublicType_nid_postfix(std::uint32_t resource);
int APS5_VABI res_getResource_nid_postfix();
int APS5_VABI res_getStringNoTrace_nid_postfix();
int APS5_VABI res_getTableItemByIndex_nid_postfix();
int APS5_VABI res_getTableItemByKey_nid_postfix();
int APS5_VABI res_read_nid_postfix();
int APS5_VABI u_charDigitValue_nid_postfix(std::int32_t character);
using GuestEnumCharNamesFn = std::int8_t(APS5_VABI*)(void* context, std::int32_t code,
                                                  std::int32_t nameChoice, const char* name,
                                                  std::int32_t length);
std::int32_t APS5_VABI u_charFromName_nid_postfix(std::int32_t nameChoice, const char* name, std::int32_t* status);
std::int32_t APS5_VABI u_charName_nid_postfix(std::int32_t code, std::int32_t nameChoice, char* buffer,
                                              std::int32_t bufferLength, std::int32_t* status);
int APS5_VABI u_digit_nid_postfix(std::int32_t character, std::int8_t radix);
void APS5_VABI u_enumCharNames_nid_postfix(std::int32_t start, std::int32_t limit, GuestEnumCharNamesFn fn,
                                           void* context, std::int32_t nameChoice, std::int32_t* status);
}
