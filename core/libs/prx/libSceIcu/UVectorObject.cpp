// Derived from icu4c/source/common/uvector.cpp and ustack.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uvector.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/ustack.cpp
//
// The upstream files' notices, verbatim (uvector.cpp):
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2013, International Business Machines Corporation and
//   others. All Rights Reserved.
// ustack.cpp:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2003-2011, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/UVectorObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libc/include/General.hpp"
#include <cstddef>
#include <cstdint>
#include <limits>

namespace {

using Slot = const void*;

constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t DefaultCapacity = 8;
constexpr std::int32_t LargestCapacity = std::numeric_limits<std::int32_t>::max() / static_cast<std::int32_t>(sizeof(Icu::Element));

template <std::size_t Count>
struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    Slot slots[Count];
};

struct Vector {
    const Slot* vtable;
    std::int32_t count;
    std::int32_t capacity;
    Icu::Element* elements;
    GuestUObjectDeleter deleter;
    UKeyComparator comparer;
};

static_assert(sizeof(Icu::Element) == 8);
static_assert(sizeof(Vector) == 40 && offsetof(Vector, count) == 8 && offsetof(Vector, capacity) == 12 && offsetof(Vector, elements) == 16 &&
              offsetof(Vector, deleter) == 24 && offsetof(Vector, comparer) == 32);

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

template <typename TObject>
void WriteAt(void* object, std::size_t offset, const TObject& value, const char* caller) {
    if (!object) GuestFault_nid_no_patch(caller);
    Write(static_cast<unsigned char*>(object) + offset, value, caller);
}

template <typename TFunction>
Slot At(TFunction function) {
    return reinterpret_cast<Slot>(function);
}

const Vtable<3>& VectorTable() {
    static const Vtable<3> table{0,
                                 nullptr,
                                 {At(&_ZN6icu_687UVectorD1Ev_nid_postfix), At(&_ZN6icu_687UVectorD0Ev_nid_postfix),
                                  At(&_ZNK6icu_687UVector17getDynamicClassIDEv_nid_postfix)}};
    return table;
}

const Vtable<3>& StackTable() {
    static const Vtable<3> table{0,
                                 nullptr,
                                 {At(&_ZN6icu_686UStackD1Ev_nid_postfix), At(&_ZN6icu_686UStackD0Ev_nid_postfix),
                                  At(&_ZNK6icu_686UStack17getDynamicClassIDEv_nid_postfix)}};
    return table;
}

void Construct(void* self, const Slot* vtable, GuestUObjectDeleter deleter, UKeyComparator comparer, std::int32_t initialCapacity, std::int32_t* status,
               const char* caller) {
    Vector vector{vtable, 0, 0, nullptr, deleter, comparer};
    Write(self, vector, caller);
    if (Read<std::int32_t>(status, caller) > 0) return;
    if (initialCapacity < 1 || initialCapacity > LargestCapacity) initialCapacity = DefaultCapacity;
    vector.elements = static_cast<Icu::Element*>(uprv_malloc_nid_postfix(sizeof(Icu::Element) * static_cast<std::size_t>(initialCapacity)));
    if (!vector.elements) {
        Write(status, MemoryAllocationError, caller);
        return;
    }
    vector.capacity = initialCapacity;
    Write(self, vector, caller);
}

void Destroy(void* self, const char* caller) {
    const auto vector = Read<Vector>(self, caller);
    if (vector.deleter) {
        for (std::int32_t index = 0; index < vector.count; ++index) {
            const auto element = Read<Icu::Element>(vector.elements + index, caller);
            if (element.pointer) vector.deleter(element.pointer);
        }
    }
    WriteAt(self, offsetof(Vector, count), std::int32_t{0}, caller);
    uprv_free_nid_postfix(vector.elements);
    WriteAt(self, offsetof(Vector, elements), static_cast<Icu::Element*>(nullptr), caller);
}

void Delete(void* self, const char* caller) {
    Destroy(self, caller);
    uprv_free_nid_postfix(self);
}

}

extern "C" {

void APS5_VABI _ZN6icu_687UVectorC1ER10UErrorCode_nid_postfix(void* self, std::int32_t* status) {
    Construct(self, VectorTable().slots, nullptr, nullptr, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_687UVectorC2ER10UErrorCode_nid_postfix(void* self, std::int32_t* status) {
    Construct(self, VectorTable().slots, nullptr, nullptr, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_687UVectorC1EiR10UErrorCode_nid_postfix(void* self, std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, VectorTable().slots, nullptr, nullptr, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_687UVectorC2EiR10UErrorCode_nid_postfix(void* self, std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, VectorTable().slots, nullptr, nullptr, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_687UVectorC1EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix(void* self, GuestUObjectDeleter deleter, UKeyComparator comparer,
                                                                                    std::int32_t* status) {
    Construct(self, VectorTable().slots, deleter, comparer, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_687UVectorC2EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix(void* self, GuestUObjectDeleter deleter, UKeyComparator comparer,
                                                                                    std::int32_t* status) {
    Construct(self, VectorTable().slots, deleter, comparer, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_687UVectorC1EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix(void* self, GuestUObjectDeleter deleter, UKeyComparator comparer,
                                                                                    std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, VectorTable().slots, deleter, comparer, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_687UVectorC2EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix(void* self, GuestUObjectDeleter deleter, UKeyComparator comparer,
                                                                                    std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, VectorTable().slots, deleter, comparer, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_687UVectorD0Ev_nid_postfix(void* self) {
    Delete(self, __func__);
}

void APS5_VABI _ZN6icu_687UVectorD1Ev_nid_postfix(void* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_687UVectorD2Ev_nid_postfix(void* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_686UStackC1ER10UErrorCode_nid_postfix(void* self, std::int32_t* status) {
    Construct(self, StackTable().slots, nullptr, nullptr, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_686UStackC2ER10UErrorCode_nid_postfix(void* self, std::int32_t* status) {
    Construct(self, StackTable().slots, nullptr, nullptr, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_686UStackC1EiR10UErrorCode_nid_postfix(void* self, std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, StackTable().slots, nullptr, nullptr, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_686UStackC2EiR10UErrorCode_nid_postfix(void* self, std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, StackTable().slots, nullptr, nullptr, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_686UStackC1EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix(void* self, GuestUObjectDeleter deleter, UKeyComparator comparer,
                                                                                   std::int32_t* status) {
    Construct(self, StackTable().slots, deleter, comparer, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_686UStackC2EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix(void* self, GuestUObjectDeleter deleter, UKeyComparator comparer,
                                                                                   std::int32_t* status) {
    Construct(self, StackTable().slots, deleter, comparer, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_686UStackC1EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix(void* self, GuestUObjectDeleter deleter, UKeyComparator comparer,
                                                                                   std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, StackTable().slots, deleter, comparer, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_686UStackC2EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix(void* self, GuestUObjectDeleter deleter, UKeyComparator comparer,
                                                                                   std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, StackTable().slots, deleter, comparer, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_686UStackD0Ev_nid_postfix(void* self) {
    Delete(self, __func__);
}

void APS5_VABI _ZN6icu_686UStackD1Ev_nid_postfix(void* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_686UStackD2Ev_nid_postfix(void* self) {
    Destroy(self, __func__);
}

}
