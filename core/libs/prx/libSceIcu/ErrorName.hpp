#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

extern "C" {
const char* APS5_VABI u_errorName_nid_postfix(std::int32_t);
const char* APS5_VABI _ZNK6icu_689ErrorCode9errorNameEv_nid_postfix(const void* self);
std::int32_t APS5_VABI _ZN6icu_689ErrorCode5resetEv_nid_postfix(void* self);
}
