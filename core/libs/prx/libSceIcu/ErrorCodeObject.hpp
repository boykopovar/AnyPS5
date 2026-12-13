#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

extern "C" {
void APS5_VABI _ZN6icu_689ErrorCodeD2Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_689ErrorCodeD1Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_689ErrorCodeD0Ev_nid_postfix(void* self);
std::int32_t APS5_VABI _ZN6icu_689ErrorCode5resetEv_nid_postfix(void* self);
void APS5_VABI _ZNK6icu_689ErrorCode13assertSuccessEv_nid_postfix(const void* self);
void APS5_VABI _ZNK6icu_689ErrorCode13handleFailureEv_nid_postfix(const void* self);
const char* APS5_VABI _ZNK6icu_689ErrorCode9errorNameEv_nid_postfix(const void* self);
}
