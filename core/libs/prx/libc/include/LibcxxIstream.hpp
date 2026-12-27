#pragma once

#include "general/VabiMacros.hpp"
#include "prx/libc/include/LibcxxStreamPosition.hpp"
#include <cstdint>

extern "C" {

int APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE3getEv_nid_postfix(void* self);
int APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE4peekEv_nid_postfix(void* self);
void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE4readEPcl_nid_postfix(void* self, char* destination, std::int64_t count);
void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE5ungetEv_nid_postfix(void* self);
void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE6ignoreEli_nid_postfix(void* self, std::int64_t count, int delimiter);
void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE7putbackEc_nid_postfix(void* self, char value);
void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE7getlineEPclc_nid_postfix(void* self, char* destination, std::int64_t count, char delimiter);
LibcxxStreamPosition APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE5tellgEv_nid_postfix(void* self);
void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE5seekgENS_4fposI11__mbstate_tEE_nid_postfix(void* self, LibcxxStreamPosition position);
void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE5seekgExNS_8ios_base7seekdirE_nid_postfix(void* self, std::int64_t offset, std::int32_t direction);
LibcxxStreamPosition APS5_VABI _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEE5tellgEv_nid_postfix(void* self);
void* APS5_VABI _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEE5seekgENS_4fposI11__mbstate_tEE_nid_postfix(void* self, LibcxxStreamPosition position);
void* APS5_VABI _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEE5seekgExNS_8ios_base7seekdirE_nid_postfix(void* self, std::int64_t offset, std::int32_t direction);
void* APS5_VABI _ZNSt3__113basic_istreamIwNS_11char_traitsIwEEE4readEPwl_nid_postfix(void* self, char16_t* destination, std::int64_t count);

}
