// Derived from icu4c/source/common/uvectr32.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uvectr32.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2015, International Business Machines Corporation and
//   others. All Rights Reserved.

#include "prx/libSceIcu/UVector32Object.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace {

using Slot = const void*;

constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t DefaultCapacity = 8;
constexpr std::int32_t LargestCapacity = std::numeric_limits<std::int32_t>::max() / static_cast<std::int32_t>(sizeof(std::int32_t));

template <std::size_t Count>
struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    Slot slots[Count];
};

struct Vector32 {
    const Slot* vtable;
    std::int32_t count;
    std::int32_t capacity;
    std::int32_t maxCapacity;
    std::int32_t* elements;
};

static_assert(sizeof(Vector32) == 32 && offsetof(Vector32, count) == 8 && offsetof(Vector32, capacity) == 12 && offsetof(Vector32, maxCapacity) == 16 &&
              offsetof(Vector32, elements) == 24);

template <typename TObject>
TObject Read(const void* address, const char* caller) {
    TObject object{};
    if (!address || !GuestCopyIn_nid_no_patch(&object, address, sizeof(object))) GuestFault_nid_no_patch(caller);
    return object;
}

template <typename TObject>
void Write(void* address, const TObject& object, const char* caller) {
    if (!address || !GuestCopyOut_nid_no_patch(address, &object, sizeof(object))) GuestFault_nid_no_patch(caller);
}

template <typename TFunction>
Slot At(TFunction function) {
    return reinterpret_cast<Slot>(function);
}

const Vtable<3>& Table() {
    static const Vtable<3> table{0,
                                 nullptr,
                                 {At(&_ZN6icu_689UVector32D1Ev_nid_postfix), At(&_ZN6icu_689UVector32D0Ev_nid_postfix),
                                  At(&_ZNK6icu_689UVector3217getDynamicClassIDEv_nid_postfix)}};
    return table;
}

void Construct(void* self, std::int32_t initialCapacity, std::int32_t* status, const char* caller) {
    Vector32 vector{Table().slots, 0, 0, 0, nullptr};
    Write(self, vector, caller);
    if (initialCapacity < 1) initialCapacity = DefaultCapacity;
    if (initialCapacity > LargestCapacity) initialCapacity = std::min(DefaultCapacity, vector.maxCapacity);
    vector.elements = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(sizeof(std::int32_t) * static_cast<std::size_t>(initialCapacity)));
    if (!vector.elements) {
        Write(status, MemoryAllocationError, caller);
        return;
    }
    vector.capacity = initialCapacity;
    Write(self, vector, caller);
}

void Destroy(void* self, const char* caller) {
    if (!self) GuestFault_nid_no_patch(caller);
    auto* elements = static_cast<unsigned char*>(self) + offsetof(Vector32, elements);
    uprv_free_nid_postfix(Read<std::int32_t*>(elements, caller));
    Write(elements, static_cast<std::int32_t*>(nullptr), caller);
}

}

extern "C" {

void APS5_VABI _ZN6icu_689UVector32C1ER10UErrorCode_nid_postfix(void* self, std::int32_t* status) {
    Construct(self, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_689UVector32C2ER10UErrorCode_nid_postfix(void* self, std::int32_t* status) {
    Construct(self, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_689UVector32C1EiR10UErrorCode_nid_postfix(void* self, std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_689UVector32C2EiR10UErrorCode_nid_postfix(void* self, std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_689UVector32D0Ev_nid_postfix(void* self) {
    Destroy(self, __func__);
    uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_689UVector32D1Ev_nid_postfix(void* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_689UVector32D2Ev_nid_postfix(void* self) {
    Destroy(self, __func__);
}

}
