#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

extern "C" {
void* APS5_VABI _ZN6icu_6810StringPair6createERKNS_13UnicodeStringES3_R10UErrorCode_nid_postfix(
    const void*, const void*, std::int32_t*);
void APS5_VABI _ZN6icu_6810StringPairC2ERKNS_13UnicodeStringES3__nid_postfix(void*, const void*, const void*);
void APS5_VABI _ZN6icu_6810StringPairC1ERKNS_13UnicodeStringES3__nid_postfix(void*, const void*, const void*);
std::int8_t APS5_VABI _ZNK6icu_6810StringPair7isBogusEv_nid_postfix(const void*);
}
