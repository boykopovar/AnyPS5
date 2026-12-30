#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>

namespace Icu {

struct ParsePosition {
    const void* const* vtable;
    std::int32_t index;
    std::int32_t errorIndex;
};

static_assert(sizeof(ParsePosition) == 16);
static_assert(offsetof(ParsePosition, vtable) == 0);
static_assert(offsetof(ParsePosition, index) == 8);
static_assert(offsetof(ParsePosition, errorIndex) == 12);

}

extern "C" {
void APS5_VABI _ZN6icu_6813ParsePositionC1Ev_nid_postfix(Icu::ParsePosition* self);
void APS5_VABI _ZN6icu_6813ParsePositionC2Ev_nid_postfix(Icu::ParsePosition* self);
void APS5_VABI _ZN6icu_6813ParsePositionC2Ei_nid_postfix(Icu::ParsePosition* self, std::int32_t newIndex);
void APS5_VABI _ZN6icu_6813ParsePositionC2ERKS0__nid_postfix(Icu::ParsePosition* self, const Icu::ParsePosition* copy);
void APS5_VABI _ZN6icu_6813ParsePositionD0Ev_nid_postfix(Icu::ParsePosition* self);
void APS5_VABI _ZN6icu_6813ParsePositionD1Ev_nid_postfix(Icu::ParsePosition* self);
void APS5_VABI _ZN6icu_6813ParsePositionD2Ev_nid_postfix(Icu::ParsePosition* self);
Icu::ParsePosition* APS5_VABI _ZN6icu_6813ParsePositionaSERKS0__nid_postfix(Icu::ParsePosition* self,
                                                                         const Icu::ParsePosition* copy);
bool APS5_VABI _ZNK6icu_6813ParsePositioneqERKS0__nid_postfix(const Icu::ParsePosition* self,
                                                              const Icu::ParsePosition* copy);
Icu::ParsePosition* APS5_VABI _ZNK6icu_6813ParsePosition5cloneEv_nid_postfix(const Icu::ParsePosition* self);
std::int32_t APS5_VABI _ZNK6icu_6813ParsePosition8getIndexEv_nid_postfix(const Icu::ParsePosition* self);
std::int32_t APS5_VABI _ZNK6icu_6813ParsePosition13getErrorIndexEv_nid_postfix(const Icu::ParsePosition* self);
}
