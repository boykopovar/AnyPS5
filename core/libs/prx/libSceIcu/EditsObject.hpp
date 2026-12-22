#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

namespace Icu {

struct EditsObject {
    std::uint16_t* array;
    std::int32_t capacity;
    std::int32_t length;
    std::int32_t delta;
    std::int32_t numChanges;
    std::int32_t errorCode;
    std::uint16_t stackArray[100];
};

struct EditsIteratorObject {
    const std::uint16_t* array;
    std::int32_t index;
    std::int32_t length;
    std::int32_t remaining;
    std::int8_t onlyChanges;
    std::int8_t coarse;
    std::int8_t direction;
    std::int8_t changed;
    std::int32_t oldLength;
    std::int32_t newLength;
    std::int32_t sourceIndex;
    std::int32_t replacementIndex;
    std::int32_t destinationIndex;
};

}

extern "C" {
std::int8_t APS5_VABI _ZNK6icu_685Edits10hasChangesEv_nid_postfix(const Icu::EditsObject* self);
std::int32_t APS5_VABI _ZNK6icu_685Edits8lastUnitEv_nid_postfix(const Icu::EditsObject* self);
void APS5_VABI _ZN6icu_685Edits8IteratorC2Ev_nid_postfix(Icu::EditsIteratorObject* self);
std::int8_t APS5_VABI _ZNK6icu_685Edits8Iterator9hasChangeEv_nid_postfix(const Icu::EditsIteratorObject* self);
std::int32_t APS5_VABI _ZNK6icu_685Edits8Iterator9oldLengthEv_nid_postfix(const Icu::EditsIteratorObject* self);
std::int32_t APS5_VABI _ZNK6icu_685Edits8Iterator9newLengthEv_nid_postfix(const Icu::EditsIteratorObject* self);
std::int32_t APS5_VABI _ZNK6icu_685Edits8Iterator11sourceIndexEv_nid_postfix(const Icu::EditsIteratorObject* self);
std::int32_t APS5_VABI _ZNK6icu_685Edits8Iterator16replacementIndexEv_nid_postfix(const Icu::EditsIteratorObject* self);
}
