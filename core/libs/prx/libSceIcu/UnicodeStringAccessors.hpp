#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

extern "C" {
std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString6lengthEv_nid_postfix(const void* self);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString14hasShortLengthEv_nid_postfix(const void* self);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString10isWritableEv_nid_postfix(const void* self);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString16isBufferWritableEv_nid_postfix(const void* self);
char16_t APS5_VABI _ZNK6icu_6813UnicodeString8doCharAtEi_nid_postfix(const void* self, std::int32_t offset);
char16_t* APS5_VABI _ZN6icu_6813UnicodeString13getArrayStartEv_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6813UnicodeString8setArrayEPDsii_nid_postfix(void* self, char16_t* array, std::int32_t length, std::int32_t capacity);
}
