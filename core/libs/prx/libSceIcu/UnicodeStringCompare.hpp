#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

extern "C" {
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeStringneERKS0__nid_postfix(const void* self, const void* text);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString7compareEiiRKS0__nid_postfix(const void* self, std::int32_t start, std::int32_t length, const void* text);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString7compareEiiRKS0_ii_nid_postfix(const void* self, std::int32_t start, std::int32_t length, const void* text, std::int32_t textStart,
                                                                       std::int32_t textLength);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString8endsWithERKS0__nid_postfix(const void* self, const void* text);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString8endsWithEPKDsii_nid_postfix(const void* self, const char16_t* text, std::int32_t textStart, std::int32_t textLength);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString11caseCompareEiiPKDsiij_nid_postfix(const void* self, std::int32_t start, std::int32_t length, const char16_t* text,
                                                                            std::int32_t textStart, std::int32_t textLength, std::uint32_t options);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString13doCaseCompareEiiPKDsiij_nid_postfix(const void* self, std::int32_t start, std::int32_t length, const char16_t* text,
                                                                              std::int32_t textStart, std::int32_t textLength, std::uint32_t options);
}
