// Derived from icu4c/source/common/uvectr32.h and uvectr32.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uvectr32.h
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uvectr32.cpp
//
// The upstream files' notices, verbatim (uvectr32.h):
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2011, International Business Machines
//   Corporation and others.  All Rights Reserved.
// uvectr32.cpp:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2015, International Business Machines Corporation and
//   others. All Rights Reserved.

#include "prx/libSceIcu/UVector32Object.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libc/include/GuestWindow.hpp"
#include <cstddef>
#include <cstdint>

static_assert(offsetof(Icu::UVector32Object, count) == 8);
static_assert(offsetof(Icu::UVector32Object, capacity) == 12);
static_assert(offsetof(Icu::UVector32Object, maxCapacity) == 16);
static_assert(offsetof(Icu::UVector32Object, elements) == 24);
static_assert(sizeof(Icu::UVector32Object) == 32);

namespace {

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t BufferOverflow = 15;
constexpr auto MaxElements = static_cast<std::int32_t>(INT32_MAX / sizeof(std::int32_t));

template<class TValue>
TValue Load(const TValue* source, const char* function) {
    TValue value;
    GuestCopyInOrThrow(&value, source, sizeof(value), function);
    return value;
}

template<class TValue>
void Store(TValue* destination, const TValue& value, const char* function) {
    GuestCopyOutOrThrow(destination, &value, sizeof(value), function);
}

bool Fail(std::int32_t* status, std::int32_t error, const char* function) {
    Store(status, error, function);
    return false;
}

bool EnsureCapacity(Icu::UVector32Object* self, Icu::UVector32Object& vector, std::int32_t minimumCapacity, std::int32_t* status,
                    const char* function) {
    if (minimumCapacity >= 0 && vector.capacity >= minimumCapacity) return true;
    if (Load(status, function) > 0) return false;
    if (minimumCapacity < 0) return Fail(status, IllegalArgument, function);
    if (vector.maxCapacity > 0 && minimumCapacity > vector.maxCapacity) return Fail(status, BufferOverflow, function);
    if (vector.capacity > (INT32_MAX - 1) / 2) return Fail(status, IllegalArgument, function);
    std::int32_t capacity = vector.capacity * 2;
    if (capacity < minimumCapacity) capacity = minimumCapacity;
    if (vector.maxCapacity > 0 && capacity > vector.maxCapacity) capacity = vector.maxCapacity;
    if (capacity > MaxElements) return Fail(status, IllegalArgument, function);
    void* elements = uprv_realloc_nid_postfix(vector.elements, static_cast<std::size_t>(capacity) * sizeof(std::int32_t));
    if (!elements) return Fail(status, MemoryAllocationError, function);
    vector.elements = static_cast<std::int32_t*>(elements);
    vector.capacity = capacity;
    Store(&self->elements, vector.elements, function);
    Store(&self->capacity, vector.capacity, function);
    return true;
}

}

extern "C" {

std::int32_t APS5_VABI _ZNK6icu_689UVector324sizeEv_nid_postfix(const Icu::UVector32Object* self) {
    return Load(&self->count, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_689UVector3212lastElementiEv_nid_postfix(const Icu::UVector32Object* self) {
    const Icu::UVector32Object vector = Load(self, __func__);
    return vector.count > 0 ? Load(vector.elements + vector.count - 1, __func__) : 0;
}

std::int8_t APS5_VABI _ZN6icu_689UVector32neERKS0__nid_postfix(Icu::UVector32Object* self, const Icu::UVector32Object* other) {
    const Icu::UVector32Object left = Load(self, __func__);
    const Icu::UVector32Object right = Load(other, __func__);
    if (left.count != right.count) return 1;
    for (std::int32_t index = 0; index < left.count; ++index) {
        if (Load(left.elements + index, __func__) != Load(right.elements + index, __func__)) return 1;
    }
    return 0;
}

std::int8_t APS5_VABI _ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(Icu::UVector32Object* self, std::int32_t minimumCapacity, std::int32_t* status) {
    Icu::UVector32Object vector = Load(self, __func__);
    return EnsureCapacity(self, vector, minimumCapacity, status, __func__);
}

std::int32_t APS5_VABI _ZN6icu_689UVector324pushEiR10UErrorCode_nid_postfix(Icu::UVector32Object* self, std::int32_t value, std::int32_t* status) {
    Icu::UVector32Object vector = Load(self, __func__);
    const auto needed = static_cast<std::int32_t>(static_cast<std::uint32_t>(vector.count) + 1);
    if (EnsureCapacity(self, vector, needed, status, __func__)) {
        Store(vector.elements + vector.count, value, __func__);
        Store(&self->count, needed, __func__);
    }
    return value;
}

}
