// Derived from icu4c/source/common/unicode/edits.h@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/edits.h
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html

#include "prx/libSceIcu/EditsObject.hpp"
#include "prx/libc/include/GuestWindow.hpp"
#include <cstddef>
#include <cstdint>

static_assert(offsetof(Icu::EditsObject, array) == 0);
static_assert(offsetof(Icu::EditsObject, capacity) == 8);
static_assert(offsetof(Icu::EditsObject, length) == 12);
static_assert(offsetof(Icu::EditsObject, delta) == 16);
static_assert(offsetof(Icu::EditsObject, numChanges) == 20);
static_assert(offsetof(Icu::EditsObject, errorCode) == 24);
static_assert(offsetof(Icu::EditsObject, stackArray) == 28);
static_assert(sizeof(Icu::EditsObject) == 232);
static_assert(offsetof(Icu::EditsIteratorObject, array) == 0);
static_assert(offsetof(Icu::EditsIteratorObject, index) == 8);
static_assert(offsetof(Icu::EditsIteratorObject, length) == 12);
static_assert(offsetof(Icu::EditsIteratorObject, remaining) == 16);
static_assert(offsetof(Icu::EditsIteratorObject, onlyChanges) == 20);
static_assert(offsetof(Icu::EditsIteratorObject, coarse) == 21);
static_assert(offsetof(Icu::EditsIteratorObject, direction) == 22);
static_assert(offsetof(Icu::EditsIteratorObject, changed) == 23);
static_assert(offsetof(Icu::EditsIteratorObject, oldLength) == 24);
static_assert(offsetof(Icu::EditsIteratorObject, newLength) == 28);
static_assert(offsetof(Icu::EditsIteratorObject, sourceIndex) == 32);
static_assert(offsetof(Icu::EditsIteratorObject, replacementIndex) == 36);
static_assert(offsetof(Icu::EditsIteratorObject, destinationIndex) == 40);
static_assert(sizeof(Icu::EditsIteratorObject) == 48);

namespace {

constexpr std::int32_t NoUnit = 0xffff;

template<class TValue>
TValue Load(const TValue* source, const char* function) {
    TValue value;
    GuestCopyInOrThrow(&value, source, sizeof(value), function);
    return value;
}

}

extern "C" {

std::int8_t APS5_VABI _ZNK6icu_685Edits10hasChangesEv_nid_postfix(const Icu::EditsObject* self) {
    return Load(&self->numChanges, __func__) != 0;
}

std::int32_t APS5_VABI _ZNK6icu_685Edits8lastUnitEv_nid_postfix(const Icu::EditsObject* self) {
    const std::int32_t length = Load(&self->length, __func__);
    if (length <= 0) return NoUnit;
    return Load(Load(&self->array, __func__) + length - 1, __func__);
}

void APS5_VABI _ZN6icu_685Edits8IteratorC2Ev_nid_postfix(Icu::EditsIteratorObject* self) {
    const Icu::EditsIteratorObject empty{};
    GuestCopyOutOrThrow(self, &empty, sizeof(empty), __func__);
}

std::int8_t APS5_VABI _ZNK6icu_685Edits8Iterator9hasChangeEv_nid_postfix(const Icu::EditsIteratorObject* self) {
    return Load(&self->changed, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_685Edits8Iterator9oldLengthEv_nid_postfix(const Icu::EditsIteratorObject* self) {
    return Load(&self->oldLength, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_685Edits8Iterator9newLengthEv_nid_postfix(const Icu::EditsIteratorObject* self) {
    return Load(&self->newLength, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_685Edits8Iterator11sourceIndexEv_nid_postfix(const Icu::EditsIteratorObject* self) {
    return Load(&self->sourceIndex, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_685Edits8Iterator16replacementIndexEv_nid_postfix(const Icu::EditsIteratorObject* self) {
    return Load(&self->replacementIndex, __func__);
}

}
