// Derived from icu4c/source/common/uvector.h@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uvector.h
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2016, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/UVectorObject.hpp"
#include "prx/libc/include/GuestWindow.hpp"
#include <cstddef>
#include <cstdint>

static_assert(offsetof(Icu::UVectorObject, count) == 8);
static_assert(offsetof(Icu::UVectorObject, capacity) == 12);
static_assert(offsetof(Icu::UVectorObject, elements) == 16);
static_assert(offsetof(Icu::UVectorObject, deleter) == 24);
static_assert(offsetof(Icu::UVectorObject, comparer) == 32);
static_assert(sizeof(Icu::UVectorObject) == 40);

namespace {

template<class TValue>
TValue Load(const TValue* source, const char* function) {
    TValue value;
    GuestCopyInOrThrow(&value, source, sizeof(value), function);
    return value;
}

Icu::Element ElementAt(const Icu::UVectorObject* self, std::int32_t index, const char* function) {
    const Icu::UVectorObject vector = Load(self, function);
    if (index < 0 || index >= vector.count) return {};
    return Load(vector.elements + index, function);
}

}

extern "C" {

std::int8_t APS5_VABI _ZNK6icu_687UVector7isEmptyEv_nid_postfix(const Icu::UVectorObject* self) {
    return Load(&self->count, __func__) == 0;
}

void* APS5_VABI _ZNK6icu_687UVectorixEi_nid_postfix(const Icu::UVectorObject* self, std::int32_t index) {
    return ElementAt(self, index, __func__).pointer;
}

void* APS5_VABI _ZNK6icu_687UVector11lastElementEv_nid_postfix(const Icu::UVectorObject* self) {
    return ElementAt(self, Load(&self->count, __func__) - 1, __func__).pointer;
}

std::int32_t APS5_VABI _ZNK6icu_687UVector12lastElementiEv_nid_postfix(const Icu::UVectorObject* self) {
    return ElementAt(self, Load(&self->count, __func__) - 1, __func__).integer;
}

std::int8_t APS5_VABI _ZNK6icu_687UVector8containsEPv_nid_postfix(const Icu::UVectorObject* self, void* object) {
    Icu::Element key{};
    key.pointer = object;
    for (std::int32_t index = 0;; ++index) {
        const Icu::UVectorObject vector = Load(self, __func__);
        if (index >= vector.count) return 0;
        const Icu::Element element = Load(vector.elements + index, __func__);
        if (vector.comparer ? vector.comparer(key, element) != 0 : key.pointer == element.pointer) return 1;
    }
}

std::int8_t APS5_VABI _ZN6icu_687UVectorneERKS0__nid_postfix(Icu::UVectorObject* self, const Icu::UVectorObject* other) {
    if (Load(&self->count, __func__) != Load(&other->count, __func__)) return 1;
    for (std::int32_t index = 0;; ++index) {
        const Icu::UVectorObject vector = Load(self, __func__);
        if (!vector.comparer || index >= vector.count) return 0;
        const Icu::Element left = Load(vector.elements + index, __func__);
        const Icu::Element right = Load(Load(&other->elements, __func__) + index, __func__);
        if (!vector.comparer(left, right)) return 1;
    }
}

}
