// Derived from icu4c/source/common/uvectr32.cpp and uvectr32.h@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uvectr32.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uvectr32.h
//
// The upstream files' notices, verbatim (uvectr32.cpp):
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2015, International Business Machines Corporation and
//   others. All Rights Reserved.
// uvectr32.h:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2011, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/VectorElements.hpp"
#include "prx/libSceIcu/VectorObject.hpp"
#include "prx/libc/include/General.hpp"

using namespace Icu::Elements;

namespace {

constexpr std::int32_t DefaultCapacity = 8;
constexpr std::int32_t MaximumCapacity = INT32_MAX / static_cast<std::int32_t>(sizeof(std::int32_t));
constexpr std::int32_t IllegalArgumentError = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t BufferOverflowError = 15;

struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    const void* slots[3];
};

const Vtable& VectorTable() {
    static const Vtable table{0, nullptr,
                              {reinterpret_cast<const void*>(_ZN6icu_689UVector32D1Ev_nid_postfix),
                               reinterpret_cast<const void*>(_ZN6icu_689UVector32D0Ev_nid_postfix),
                               reinterpret_cast<const void*>(_ZNK6icu_689UVector3217getDynamicClassIDEv_nid_postfix)}};
    return table;
}

std::size_t Bytes(std::int32_t capacity) {
    return sizeof(std::int32_t) * static_cast<std::size_t>(capacity);
}

std::int32_t ElementOf(const Icu::Vector32* self, std::int32_t index, const char* caller) {
    return Get(At(Get(self, &Icu::Vector32::elements, caller), index), caller);
}

void Initialize(Icu::Vector32* self, std::int32_t initialCapacity, std::int32_t* status, const char* caller) {
    const std::int32_t maxCapacity = Get(self, &Icu::Vector32::maxCapacity, caller);
    if (initialCapacity < 1) initialCapacity = DefaultCapacity;
    if (maxCapacity > 0 && maxCapacity < initialCapacity) initialCapacity = maxCapacity;
    if (initialCapacity > MaximumCapacity) initialCapacity = std::min(DefaultCapacity, maxCapacity);
    auto* elements = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(Bytes(initialCapacity)));
    Set(self, &Icu::Vector32::elements, elements, caller);
    if (elements) Set(self, &Icu::Vector32::capacity, initialCapacity, caller);
    else Set(status, MemoryAllocationError, caller);
}

void Construct(Icu::Vector32* self, std::int32_t initialCapacity, std::int32_t* status, const char* caller) {
    Set(self, Icu::Vector32{VectorTable().slots, 0, 0, 0, nullptr}, caller);
    Initialize(self, initialCapacity, status, caller);
}

std::int32_t Grow(Icu::Vector32* self, std::int32_t minimumCapacity, const char* caller) {
    if (minimumCapacity < 0) return IllegalArgumentError;
    const std::int32_t capacity = Get(self, &Icu::Vector32::capacity, caller);
    if (capacity >= minimumCapacity) return 0;
    const std::int32_t maxCapacity = Get(self, &Icu::Vector32::maxCapacity, caller);
    if (maxCapacity > 0 && minimumCapacity > maxCapacity) return BufferOverflowError;
    if (capacity > (INT32_MAX - 1) / 2) return IllegalArgumentError;
    std::int32_t newCapacity = std::max(capacity * 2, minimumCapacity);
    if (maxCapacity > 0) newCapacity = std::min(newCapacity, maxCapacity);
    if (newCapacity > MaximumCapacity) return IllegalArgumentError;
    auto* elements = static_cast<std::int32_t*>(uprv_realloc_nid_postfix(Get(self, &Icu::Vector32::elements, caller), Bytes(newCapacity)));
    if (!elements) return MemoryAllocationError;
    Set(self, &Icu::Vector32::elements, elements, caller);
    Set(self, &Icu::Vector32::capacity, newCapacity, caller);
    return 0;
}

bool ExpandCapacity(Icu::Vector32* self, std::int32_t minimumCapacity, std::int32_t* status, const char* caller) {
    if (Get(status, caller) > 0) return false;
    const std::int32_t error = Grow(self, minimumCapacity, caller);
    if (error) Set(status, error, caller);
    return error == 0;
}

bool EnsureCapacity(Icu::Vector32* self, std::int32_t minimumCapacity, std::int32_t* status, const char* caller) {
    if (minimumCapacity >= 0 && Get(self, &Icu::Vector32::capacity, caller) >= minimumCapacity) return true;
    return ExpandCapacity(self, minimumCapacity, status, caller);
}

void Insert(Icu::Vector32* self, std::int32_t element, std::int32_t index, std::int32_t* status, const char* caller) {
    const std::int32_t count = Get(self, &Icu::Vector32::count, caller);
    if (!EnsureCapacity(self, count + 1, status, caller)) return;
    std::int32_t* const elements = Get(self, &Icu::Vector32::elements, caller);
    Move(At(elements, index + 1), At(elements, index), count - index, caller);
    Set(At(elements, index), element, caller);
    Set(self, &Icu::Vector32::count, count + 1, caller);
}

void Resize(Icu::Vector32* self, std::int32_t newSize, const char* caller) {
    if (newSize < 0) return;
    const std::int32_t count = Get(self, &Icu::Vector32::count, caller);
    if (newSize > count) {
        if (Grow(self, newSize, caller)) return;
        Clear(At(Get(self, &Icu::Vector32::elements, caller), count), static_cast<std::int64_t>(newSize) - count, caller);
    }
    Set(self, &Icu::Vector32::count, newSize, caller);
}

bool Same(const Icu::Vector32* self, const Icu::Vector32* other, const char* caller) {
    const std::int32_t count = Get(self, &Icu::Vector32::count, caller);
    if (count != Get(other, &Icu::Vector32::count, caller)) return false;
    Window<std::int32_t> mine(Get(self, &Icu::Vector32::elements, caller), caller);
    Window<std::int32_t> theirs(Get(other, &Icu::Vector32::elements, caller), caller);
    for (std::int32_t index = 0; index < count; ++index)
        if (mine[index] != theirs[index]) return false;
    return true;
}

std::int32_t IndexOf(const Icu::Vector32* self, std::int32_t key, std::int32_t startIndex, const char* caller) {
    const std::int32_t count = Get(self, &Icu::Vector32::count, caller);
    if (startIndex >= count) return -1;
    Window<std::int32_t> elements(Get(self, &Icu::Vector32::elements, caller), caller);
    for (std::int32_t index = startIndex; index < count; ++index)
        if (elements[index] == key) return index;
    return -1;
}

void Remove(Icu::Vector32* self, std::int32_t index, const char* caller) {
    if (index < 0) return;
    const std::int32_t count = Get(self, &Icu::Vector32::count, caller);
    if (index < count - 1) {
        std::int32_t* const elements = Get(self, &Icu::Vector32::elements, caller);
        Move(At(elements, index), At(elements, index + 1), count - 1 - index, caller);
    }
    Set(self, &Icu::Vector32::count, count - 1, caller);
}

void Destroy(Icu::Vector32* self, const char* caller) {
    Set(self, &Icu::Vector32::vtable, static_cast<const void* const*>(VectorTable().slots), caller);
    uprv_free_nid_postfix(Get(self, &Icu::Vector32::elements, caller));
    Set(self, &Icu::Vector32::elements, static_cast<std::int32_t*>(nullptr), caller);
}

}

extern "C" {

void APS5_VABI _ZN6icu_689UVector32C1ER10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t* status) {
    Construct(self, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_689UVector32C2ER10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t* status) {
    Construct(self, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_689UVector32C1EiR10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_689UVector32C2EiR10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_689UVector32D0Ev_nid_postfix(Icu::Vector32* self) {
    Destroy(self, __func__);
    _ZN6icu_687UMemorydlEPv_nid_postfix(self);
}

void APS5_VABI _ZN6icu_689UVector32D1Ev_nid_postfix(Icu::Vector32* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_689UVector32D2Ev_nid_postfix(Icu::Vector32* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_689UVector325_initEiR10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t initialCapacity, std::int32_t* status) {
    Initialize(self, initialCapacity, status, __func__);
}

void* APS5_VABI _ZN6icu_689UVector3216getStaticClassIDEv_nid_postfix() {
    static char classId = 0;
    return &classId;
}

void* APS5_VABI _ZNK6icu_689UVector3217getDynamicClassIDEv_nid_postfix(const Icu::Vector32*) {
    return _ZN6icu_689UVector3216getStaticClassIDEv_nid_postfix();
}

void APS5_VABI _ZN6icu_689UVector326assignERKS0_R10UErrorCode_nid_postfix(Icu::Vector32* self, const Icu::Vector32* other, std::int32_t* status) {
    const std::int32_t count = Get(other, &Icu::Vector32::count, __func__);
    if (!EnsureCapacity(self, count, status, __func__)) return;
    Resize(self, count, __func__);
    Move(Get(self, &Icu::Vector32::elements, __func__), Get(other, &Icu::Vector32::elements, __func__), count, __func__);
}

std::int8_t APS5_VABI _ZN6icu_689UVector32eqERKS0__nid_postfix(Icu::Vector32* self, const Icu::Vector32* other) {
    return Same(self, other, __func__);
}

std::int8_t APS5_VABI _ZN6icu_689UVector32neERKS0__nid_postfix(Icu::Vector32* self, const Icu::Vector32* other) {
    return !Same(self, other, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_689UVector326equalsERKS0__nid_postfix(const Icu::Vector32* self, const Icu::Vector32* other) {
    return Same(self, other, __func__);
}

void APS5_VABI _ZN6icu_689UVector3212setElementAtEii_nid_postfix(Icu::Vector32* self, std::int32_t element, std::int32_t index) {
    if (index < 0 || index >= Get(self, &Icu::Vector32::count, __func__)) return;
    Set(At(Get(self, &Icu::Vector32::elements, __func__), index), element, __func__);
}

void APS5_VABI _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t element, std::int32_t index,
                                                                                  std::int32_t* status) {
    if (index < 0 || index > Get(self, &Icu::Vector32::count, __func__)) return;
    Insert(self, element, index, status, __func__);
}

std::int32_t APS5_VABI _ZN6icu_689UVector324pushEiR10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t element, std::int32_t* status) {
    Insert(self, element, Get(self, &Icu::Vector32::count, __func__), status, __func__);
    return element;
}

std::int32_t APS5_VABI _ZNK6icu_689UVector3212lastElementiEv_nid_postfix(const Icu::Vector32* self) {
    const std::int32_t count = Get(self, &Icu::Vector32::count, __func__);
    return count > 0 ? ElementOf(self, count - 1, __func__) : 0;
}

std::int32_t APS5_VABI _ZNK6icu_689UVector327indexOfEii_nid_postfix(const Icu::Vector32* self, std::int32_t element, std::int32_t startIndex) {
    return IndexOf(self, element, startIndex, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_689UVector3211containsAllERKS0__nid_postfix(const Icu::Vector32* self, const Icu::Vector32* other) {
    const std::int32_t count = Get(other, &Icu::Vector32::count, __func__);
    for (std::int32_t index = 0; index < count; ++index)
        if (IndexOf(self, ElementOf(other, index, __func__), 0, __func__) < 0) return 0;
    return 1;
}

std::int8_t APS5_VABI _ZNK6icu_689UVector3212containsNoneERKS0__nid_postfix(const Icu::Vector32* self, const Icu::Vector32* other) {
    const std::int32_t count = Get(other, &Icu::Vector32::count, __func__);
    for (std::int32_t index = 0; index < count; ++index)
        if (IndexOf(self, ElementOf(other, index, __func__), 0, __func__) >= 0) return 0;
    return 1;
}

std::int8_t APS5_VABI _ZN6icu_689UVector329removeAllERKS0__nid_postfix(Icu::Vector32* self, const Icu::Vector32* other) {
    std::int8_t changed = 0;
    for (std::int32_t index = 0; index < Get(other, &Icu::Vector32::count, __func__); ++index) {
        const std::int32_t found = IndexOf(self, ElementOf(other, index, __func__), 0, __func__);
        if (found < 0) continue;
        Remove(self, found, __func__);
        changed = 1;
    }
    return changed;
}

std::int8_t APS5_VABI _ZN6icu_689UVector329retainAllERKS0__nid_postfix(Icu::Vector32* self, const Icu::Vector32* other) {
    std::int8_t changed = 0;
    for (std::int32_t index = Get(self, &Icu::Vector32::count, __func__) - 1; index >= 0; --index) {
        if (IndexOf(other, ElementOf(self, index, __func__), 0, __func__) >= 0) continue;
        Remove(self, index, __func__);
        changed = 1;
    }
    return changed;
}

void APS5_VABI _ZN6icu_689UVector3215removeElementAtEi_nid_postfix(Icu::Vector32* self, std::int32_t index) {
    Remove(self, index, __func__);
}

void APS5_VABI _ZN6icu_689UVector3217removeAllElementsEv_nid_postfix(Icu::Vector32* self) {
    Set(self, &Icu::Vector32::count, 0, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_689UVector324sizeEv_nid_postfix(const Icu::Vector32* self) {
    return Get(self, &Icu::Vector32::count, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_689UVector325emptyEv_nid_postfix(const Icu::Vector32* self) {
    return Get(self, &Icu::Vector32::count, __func__) == 0;
}

std::int8_t APS5_VABI _ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t minimumCapacity,
                                                                                         std::int32_t* status) {
    return EnsureCapacity(self, minimumCapacity, status, __func__);
}

std::int8_t APS5_VABI _ZN6icu_689UVector3214expandCapacityEiR10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t minimumCapacity,
                                                                                         std::int32_t* status) {
    return ExpandCapacity(self, minimumCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(Icu::Vector32* self, std::int32_t limit) {
    limit = std::max(limit, 0);
    if (limit > MaximumCapacity) return;
    Set(self, &Icu::Vector32::maxCapacity, limit, __func__);
    if (limit == 0 || Get(self, &Icu::Vector32::capacity, __func__) <= limit) return;
    auto* elements = static_cast<std::int32_t*>(uprv_realloc_nid_postfix(Get(self, &Icu::Vector32::elements, __func__), Bytes(limit)));
    if (!elements) return;
    Set(self, &Icu::Vector32::elements, elements, __func__);
    Set(self, &Icu::Vector32::capacity, limit, __func__);
    if (Get(self, &Icu::Vector32::count, __func__) > limit) Set(self, &Icu::Vector32::count, limit, __func__);
}

void APS5_VABI _ZN6icu_689UVector327setSizeEi_nid_postfix(Icu::Vector32* self, std::int32_t newSize) {
    Resize(self, newSize, __func__);
}

void APS5_VABI _ZN6icu_689UVector3212sortedInsertEiR10UErrorCode_nid_postfix(Icu::Vector32* self, std::int32_t element, std::int32_t* status) {
    std::int32_t low = 0;
    std::int32_t high = Get(self, &Icu::Vector32::count, __func__);
    while (low != high) {
        const std::int32_t probe = (low + high) / 2;
        if (ElementOf(self, probe, __func__) > element) high = probe;
        else low = probe + 1;
    }
    Insert(self, element, low, status, __func__);
}

}
