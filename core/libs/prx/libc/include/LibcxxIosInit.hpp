#pragma once

#include "general/VabiMacros.hpp"
#include <cstdint>

extern "C" {

void APS5_VABI _ZNSt3__18ios_base4initEPv_nid_postfix(void* self, void* buffer);
void* APS5_VABI _ZNKSt3__18ios_base6getlocEv_nid_postfix(void* result, const void* self);
void* APS5_VABI _ZNSt3__18ios_base5imbueERKNS_6localeE_nid_postfix(void* result, void* self, const void* locale);
void APS5_VABI _ZNSt3__18ios_base4swapERS0__nid_postfix(void* self, void* other);
void APS5_VABI _ZNSt3__18ios_base4moveERS0__nid_postfix(void* self, void* other);
void APS5_VABI _ZNSt3__19basic_iosIcNS_11char_traitsIcEEED2Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt3__114basic_ofstreamIcNS_11char_traitsIcEEE4openEPKcj_nid_postfix(void* self, const char* path, std::uint32_t mode);
void APS5_VABI _ZNSt3__18ios_base5clearEj_nid_postfix(void* self, std::uint32_t state);
void APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE6sentryC1ERS3__nid_postfix(void* self, void* stream);
void APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE6sentryD1Ev_nid_postfix(void* self);
void* APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE3putEc_nid_postfix(void* self, char value);
void* APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE5writeEPKcl_nid_postfix(void* self, const char* data, std::int64_t count);
void* APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEE5flushEv_nid_postfix(void* self);
void APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED1Ev_nid_postfix(void* self);
void APS5_VABI _ZNSt3__113basic_ostreamIcNS_11char_traitsIcEEED2Ev_nid_postfix(void* self, const void* const* vtt);

}
