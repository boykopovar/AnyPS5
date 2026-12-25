#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

extern "C" {
const char* const* APS5_VABI ulocimp_getKnownCanonicalizedLocaleForTest_nid_postfix(std::int32_t* length);
}
