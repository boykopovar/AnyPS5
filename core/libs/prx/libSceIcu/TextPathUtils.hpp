#pragma once
#include "prx/libSceIcu/DataSwapper.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

extern "C" {
std::int32_t APS5_VABI uprv_itou_nid_postfix(char16_t*, std::int32_t, std::uint32_t, std::uint32_t, std::int32_t);
std::int8_t APS5_VABI uprv_pathIsAbsolute_nid_postfix(const char*);
std::int32_t APS5_VABI uprv_ebcdicFromAscii_nid_postfix(const Icu::DataSwapper*, const void*, std::int32_t, void*,
                                                          std::int32_t*);
}
