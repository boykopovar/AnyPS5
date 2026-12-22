#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>

extern "C" {
void APS5_VABI _ZN6icu_6813UnicodeStringC1Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6813UnicodeStringC2EDn_nid_postfix(void* self, std::nullptr_t);
void APS5_VABI _ZN6icu_6813UnicodeStringC1EDni_nid_postfix(void* self, std::nullptr_t, std::int32_t);
void APS5_VABI _ZN6icu_6813UnicodeStringC2EDni_nid_postfix(void* self, std::nullptr_t, std::int32_t);
void APS5_VABI _ZN6icu_6813UnicodeStringC2EDnii_nid_postfix(void* self, std::nullptr_t, std::int32_t, std::int32_t);
void APS5_VABI _ZN6icu_6813UnicodeStringC1EPtii_nid_postfix(void* self, std::uint16_t* buffer, std::int32_t length, std::int32_t capacity);
}
