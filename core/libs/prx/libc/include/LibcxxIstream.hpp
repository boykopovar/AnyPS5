#pragma once

#include "general/VabiMacros.hpp"
#include <cstdint>

extern "C" {

int APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE3getEv_nid_postfix(void* self);
int APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE4peekEv_nid_postfix(void* self);
void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE4readEPcl_nid_postfix(void* self, char* destination, std::int64_t count);
void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE5ungetEv_nid_postfix(void* self);
void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE6ignoreEli_nid_postfix(void* self, std::int64_t count, int delimiter);
void* APS5_VABI _ZNSt3__113basic_istreamIcNS_11char_traitsIcEEE7putbackEc_nid_postfix(void* self, char value);

}
