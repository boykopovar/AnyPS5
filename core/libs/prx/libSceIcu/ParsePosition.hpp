#pragma once

#include "SceTypes.hpp"
#include <cstddef>
#include <cstdint>

namespace Icu {

struct ParsePosition {
    const void* const* vtable;
    std::int32_t index;
    std::int32_t errorIndex;
};

static_assert(sizeof(ParsePosition) == 16 && offsetof(ParsePosition, index) == 8 && offsetof(ParsePosition, errorIndex) == 12);

}

extern "C" {

void APS5_VABI _ZN6icu_6813ParsePositionC1Ev_nid_postfix(Icu::ParsePosition* self);
void APS5_VABI _ZN6icu_6813ParsePositionC2Ev_nid_postfix(Icu::ParsePosition* self);
void APS5_VABI _ZN6icu_6813ParsePositionC2Ei_nid_postfix(Icu::ParsePosition* self, std::int32_t index);
void APS5_VABI _ZN6icu_6813ParsePositionC2ERKS0__nid_postfix(Icu::ParsePosition* self, const Icu::ParsePosition* other);
void APS5_VABI _ZN6icu_6813ParsePositionD0Ev_nid_postfix(Icu::ParsePosition* self);
void APS5_VABI _ZN6icu_6813ParsePositionD1Ev_nid_postfix(Icu::ParsePosition* self);
void APS5_VABI _ZN6icu_6813ParsePositionD2Ev_nid_postfix(Icu::ParsePosition* self);
Icu::ParsePosition* APS5_VABI _ZN6icu_6813ParsePositionaSERKS0__nid_postfix(Icu::ParsePosition* self, const Icu::ParsePosition* other);
std::int8_t APS5_VABI _ZNK6icu_6813ParsePositioneqERKS0__nid_postfix(const Icu::ParsePosition* self, const Icu::ParsePosition* other);
Icu::ParsePosition* APS5_VABI _ZNK6icu_6813ParsePosition5cloneEv_nid_postfix(const Icu::ParsePosition* self);
std::int32_t APS5_VABI _ZNK6icu_6813ParsePosition8getIndexEv_nid_postfix(const Icu::ParsePosition* self);
std::int32_t APS5_VABI _ZNK6icu_6813ParsePosition13getErrorIndexEv_nid_postfix(const Icu::ParsePosition* self);

}
