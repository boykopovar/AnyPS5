#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

extern "C" {
void APS5_VABI ucln_registerCleanup_nid_postfix(std::int32_t, std::int8_t (APS5_VABI*)());
void APS5_VABI ucln_cleanupOne_nid_postfix(std::int32_t);
}
