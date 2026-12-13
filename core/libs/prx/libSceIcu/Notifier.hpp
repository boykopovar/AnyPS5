#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

extern "C" {
void APS5_VABI _ZN6icu_6811ICUNotifierC2Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6811ICUNotifierD2Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6811ICUNotifierD1Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6811ICUNotifierD0Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6811ICUNotifier11addListenerEPKNS_13EventListenerER10UErrorCode_nid_postfix(
    void*, const void*, std::int32_t*);
void APS5_VABI _ZN6icu_6811ICUNotifier14removeListenerEPKNS_13EventListenerER10UErrorCode_nid_postfix(
    void*, const void*, std::int32_t*);
void APS5_VABI _ZN6icu_6811ICUNotifier13notifyChangedEv_nid_postfix(void*);
}
