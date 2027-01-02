// Derived from icu4c/source/common/uvector.cpp, uvector.h and ustack.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uvector.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uvector.h
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/ustack.cpp
//
// The upstream files' notices, verbatim (uvector.cpp):
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2013, International Business Machines Corporation and
//   others. All Rights Reserved.
// uvector.h:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2016, International Business Machines
//   Corporation and others.  All Rights Reserved.
// ustack.cpp:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2003-2011, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/VectorObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/VectorElements.hpp"
#include "prx/libc/include/General.hpp"

using namespace Icu::Elements;

namespace {

constexpr std::int32_t DefaultCapacity = 8;
constexpr std::int32_t MaximumCapacity = INT32_MAX / static_cast<std::int32_t>(sizeof(Icu::Element));
constexpr std::int32_t IllegalArgumentError = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int8_t KeyIsPointer = 1;
constexpr std::int8_t KeyIsInteger = 0;

struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    const void* slots[3];
};

const Vtable& VectorTable() {
    static const Vtable table{0, nullptr,
                              {reinterpret_cast<const void*>(_ZN6icu_687UVectorD1Ev_nid_postfix),
                               reinterpret_cast<const void*>(_ZN6icu_687UVectorD0Ev_nid_postfix),
                               reinterpret_cast<const void*>(_ZNK6icu_687UVector17getDynamicClassIDEv_nid_postfix)}};
    return table;
}

const Vtable& StackTable() {
    static const Vtable table{0, nullptr,
                              {reinterpret_cast<const void*>(_ZN6icu_686UStackD1Ev_nid_postfix),
                               reinterpret_cast<const void*>(_ZN6icu_686UStackD0Ev_nid_postfix),
                               reinterpret_cast<const void*>(_ZNK6icu_686UStack17getDynamicClassIDEv_nid_postfix)}};
    return table;
}

Icu::Element PointerElement(void* pointer) {
    Icu::Element element{};
    element.pointer = pointer;
    return element;
}

Icu::Element IntegerElement(std::int32_t integer) {
    Icu::Element element{};
    element.integer = integer;
    return element;
}

Icu::Element ElementOf(const Icu::Vector* self, std::int32_t index, const char* caller) {
    return Get(At(Get(self, &Icu::Vector::elements, caller), index), caller);
}

void Delete(const Icu::Vector* self, void* pointer, const char* caller) {
    if (!pointer) return;
    if (const Icu::ElementDeleter deleter = Get(self, &Icu::Vector::deleter, caller)) deleter(pointer);
}

void Initialize(Icu::Vector* self, std::int32_t initialCapacity, std::int32_t* status, const char* caller) {
    if (Get(status, caller) > 0) return;
    if (initialCapacity < 1 || initialCapacity > MaximumCapacity) initialCapacity = DefaultCapacity;
    auto* elements = static_cast<Icu::Element*>(uprv_malloc_nid_postfix(sizeof(Icu::Element) * static_cast<std::size_t>(initialCapacity)));
    Set(self, &Icu::Vector::elements, elements, caller);
    if (elements) Set(self, &Icu::Vector::capacity, initialCapacity, caller);
    else Set(status, MemoryAllocationError, caller);
}

void Construct(Icu::Vector* self, const Vtable& table, Icu::ElementDeleter deleter, Icu::ElementsAreEqual comparer, std::int32_t initialCapacity,
               std::int32_t* status, const char* caller) {
    Set(self, Icu::Vector{table.slots, 0, 0, nullptr, deleter, comparer}, caller);
    Initialize(self, initialCapacity, status, caller);
}

std::int32_t Grow(Icu::Vector* self, std::int32_t minimumCapacity, const char* caller) {
    if (minimumCapacity < 0) return IllegalArgumentError;
    const std::int32_t capacity = Get(self, &Icu::Vector::capacity, caller);
    if (capacity >= minimumCapacity) return 0;
    if (capacity > (INT32_MAX - 1) / 2) return IllegalArgumentError;
    const std::int32_t newCapacity = std::max(capacity * 2, minimumCapacity);
    if (newCapacity > MaximumCapacity) return IllegalArgumentError;
    auto* elements = static_cast<Icu::Element*>(
        uprv_realloc_nid_postfix(Get(self, &Icu::Vector::elements, caller), sizeof(Icu::Element) * static_cast<std::size_t>(newCapacity)));
    if (!elements) return MemoryAllocationError;
    Set(self, &Icu::Vector::elements, elements, caller);
    Set(self, &Icu::Vector::capacity, newCapacity, caller);
    return 0;
}

bool EnsureCapacity(Icu::Vector* self, std::int32_t minimumCapacity, std::int32_t* status, const char* caller) {
    const std::int32_t error = Grow(self, minimumCapacity, caller);
    if (error) Set(status, error, caller);
    return error == 0;
}

void Insert(Icu::Vector* self, Icu::Element element, std::int32_t index, std::int32_t* status, const char* caller) {
    const std::int32_t count = Get(self, &Icu::Vector::count, caller);
    if (index < 0 || index > count || !EnsureCapacity(self, count + 1, status, caller)) return;
    Icu::Element* const elements = Get(self, &Icu::Vector::elements, caller);
    Move(At(elements, index + 1), At(elements, index), count - index, caller);
    Set(At(elements, index), element, caller);
    Set(self, &Icu::Vector::count, count + 1, caller);
}

void Append(Icu::Vector* self, Icu::Element element, std::int32_t* status, const char* caller) {
    const std::int32_t count = Get(self, &Icu::Vector::count, caller);
    if (!EnsureCapacity(self, count + 1, status, caller)) return;
    Set(At(Get(self, &Icu::Vector::elements, caller), count), element, caller);
    Set(self, &Icu::Vector::count, count + 1, caller);
}

void Replace(Icu::Vector* self, Icu::Element element, std::int32_t index, const char* caller) {
    if (index < 0 || index >= Get(self, &Icu::Vector::count, caller)) return;
    Delete(self, ElementOf(self, index, caller).pointer, caller);
    Set(At(Get(self, &Icu::Vector::elements, caller), index), element, caller);
}

Icu::Element ElementOrZero(const Icu::Vector* self, std::int32_t index, const char* caller) {
    if (index < 0 || index >= Get(self, &Icu::Vector::count, caller)) return PointerElement(nullptr);
    return ElementOf(self, index, caller);
}

Icu::Element LastElement(const Icu::Vector* self, const char* caller) {
    return ElementOrZero(self, Get(self, &Icu::Vector::count, caller) - 1, caller);
}

std::int32_t IndexOf(const Icu::Vector* self, Icu::Element key, std::int32_t startIndex, std::int8_t hint, const char* caller) {
    if (Get(self, &Icu::Vector::comparer, caller)) {
        for (std::int32_t index = startIndex; index < Get(self, &Icu::Vector::count, caller); ++index)
            if (Callable(Get(self, &Icu::Vector::comparer, caller), caller)(key, ElementOf(self, index, caller))) return index;
        return -1;
    }
    const std::int32_t count = Get(self, &Icu::Vector::count, caller);
    if (startIndex >= count) return -1;
    Window<Icu::Element> elements(Get(self, &Icu::Vector::elements, caller), caller);
    for (std::int32_t index = startIndex; index < count; ++index) {
        const Icu::Element& element = elements[index];
        if (hint & KeyIsPointer ? key.pointer == element.pointer : key.integer == element.integer) return index;
    }
    return -1;
}

bool Contains(const Icu::Vector* self, const Icu::Vector* other, std::int32_t index, const char* caller) {
    return IndexOf(self, ElementOf(other, index, caller), 0, KeyIsInteger, caller) >= 0;
}

void* Orphan(Icu::Vector* self, std::int32_t index, const char* caller) {
    const std::int32_t count = Get(self, &Icu::Vector::count, caller);
    if (index < 0 || index >= count) return nullptr;
    Icu::Element* const elements = Get(self, &Icu::Vector::elements, caller);
    void* const pointer = Get(At(elements, index), caller).pointer;
    Move(At(elements, index), At(elements, index + 1), count - 1 - index, caller);
    Set(self, &Icu::Vector::count, count - 1, caller);
    return pointer;
}

void Remove(Icu::Vector* self, std::int32_t index, const char* caller) {
    Delete(self, Orphan(self, index, caller), caller);
}

void RemoveAll(Icu::Vector* self, const char* caller) {
    if (Get(self, &Icu::Vector::deleter, caller)) {
        for (std::int32_t index = 0; index < Get(self, &Icu::Vector::count, caller); ++index) {
            void* const pointer = ElementOf(self, index, caller).pointer;
            if (pointer) Callable(Get(self, &Icu::Vector::deleter, caller), caller)(pointer);
        }
    }
    Set(self, &Icu::Vector::count, 0, caller);
}

void Resize(Icu::Vector* self, std::int32_t newSize, std::int32_t* status, const char* caller) {
    if (newSize < 0) return;
    const std::int32_t count = Get(self, &Icu::Vector::count, caller);
    if (newSize > count) {
        if (!EnsureCapacity(self, newSize, status, caller)) return;
        Clear(At(Get(self, &Icu::Vector::elements, caller), count), newSize - count, caller);
    } else {
        for (std::int32_t index = count - 1; index >= newSize; --index) Remove(self, index, caller);
    }
    Set(self, &Icu::Vector::count, newSize, caller);
}

bool SameByComparer(const Icu::Vector* self, const Icu::Vector* other, const char* caller) {
    if (Get(self, &Icu::Vector::count, caller) != Get(other, &Icu::Vector::count, caller)) return false;
    if (!Get(self, &Icu::Vector::comparer, caller)) return true;
    for (std::int32_t index = 0; index < Get(self, &Icu::Vector::count, caller); ++index) {
        const Icu::Element mine = ElementOf(self, index, caller);
        if (!Callable(Get(self, &Icu::Vector::comparer, caller), caller)(mine, ElementOf(other, index, caller))) return false;
    }
    return true;
}

void InsertSorted(Icu::Vector* self, Icu::Element element, Icu::ElementComparator compare, std::int32_t* status, const char* caller) {
    std::int32_t low = 0;
    std::int32_t high = Get(self, &Icu::Vector::count, caller);
    while (low != high) {
        const std::int32_t probe = (low + high) / 2;
        if (Callable(compare, caller)(ElementOf(self, probe, caller), element) > 0) high = probe;
        else low = probe + 1;
    }
    Insert(self, element, low, status, caller);
}

std::int32_t APS5_VABI CompareElements(const void* context, const void* left, const void* right) {
    const auto compare = *static_cast<const Icu::ElementComparator*>(context);
    const Icu::Element first = Get(static_cast<const Icu::Element*>(left), __func__);
    const Icu::Element second = Get(static_cast<const Icu::Element*>(right), __func__);
    return Callable(compare, __func__)(first, second);
}

std::int32_t APS5_VABI CompareIntegers(const void*, const void* left, const void* right) {
    const std::int32_t first = Get(static_cast<const Icu::Element*>(left), __func__).integer;
    const std::int32_t second = Get(static_cast<const Icu::Element*>(right), __func__).integer;
    return first < second ? -1 : first == second ? 0 : 1;
}

void Sort(Icu::Vector* self, Icu::ArrayComparator compare, const void* context, std::int8_t stable, std::int32_t* status, const char* caller) {
    if (Get(status, caller) > 0) return;
    uprv_sortArray_nid_postfix(Get(self, &Icu::Vector::elements, caller), Get(self, &Icu::Vector::count, caller), sizeof(Icu::Element), compare,
                               context, stable, status);
}

void Destroy(Icu::Vector* self, const char* caller) {
    Set(self, &Icu::Vector::vtable, static_cast<const void* const*>(VectorTable().slots), caller);
    RemoveAll(self, caller);
    uprv_free_nid_postfix(Get(self, &Icu::Vector::elements, caller));
    Set(self, &Icu::Vector::elements, static_cast<Icu::Element*>(nullptr), caller);
}

Icu::Element Pop(Icu::Vector* self, const char* caller) {
    const std::int32_t last = Get(self, &Icu::Vector::count, caller) - 1;
    if (last < 0) return PointerElement(nullptr);
    const Icu::Element element = ElementOf(self, last, caller);
    Remove(self, last, caller);
    return element;
}

}

extern "C" {

void APS5_VABI _ZN6icu_687UVectorC1ER10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t* status) {
    Construct(self, VectorTable(), nullptr, nullptr, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_687UVectorC2ER10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t* status) {
    Construct(self, VectorTable(), nullptr, nullptr, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_687UVectorC1EiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, VectorTable(), nullptr, nullptr, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_687UVectorC2EiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, VectorTable(), nullptr, nullptr, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_687UVectorC1EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix(Icu::Vector* self, Icu::ElementDeleter deleter,
                                                                                      Icu::ElementsAreEqual comparer, std::int32_t* status) {
    Construct(self, VectorTable(), deleter, comparer, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_687UVectorC2EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix(Icu::Vector* self, Icu::ElementDeleter deleter,
                                                                                      Icu::ElementsAreEqual comparer, std::int32_t* status) {
    Construct(self, VectorTable(), deleter, comparer, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_687UVectorC1EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix(Icu::Vector* self, Icu::ElementDeleter deleter,
                                                                                       Icu::ElementsAreEqual comparer,
                                                                                       std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, VectorTable(), deleter, comparer, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_687UVectorC2EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix(Icu::Vector* self, Icu::ElementDeleter deleter,
                                                                                       Icu::ElementsAreEqual comparer,
                                                                                       std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, VectorTable(), deleter, comparer, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_687UVectorD0Ev_nid_postfix(Icu::Vector* self) {
    Destroy(self, __func__);
    _ZN6icu_687UMemorydlEPv_nid_postfix(self);
}

void APS5_VABI _ZN6icu_687UVectorD1Ev_nid_postfix(Icu::Vector* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_687UVectorD2Ev_nid_postfix(Icu::Vector* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_687UVector5_initEiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t initialCapacity, std::int32_t* status) {
    Initialize(self, initialCapacity, status, __func__);
}

void* APS5_VABI _ZN6icu_687UVector16getStaticClassIDEv_nid_postfix() {
    static char classId = 0;
    return &classId;
}

void* APS5_VABI _ZNK6icu_687UVector17getDynamicClassIDEv_nid_postfix(const Icu::Vector*) {
    return _ZN6icu_687UVector16getStaticClassIDEv_nid_postfix();
}

void APS5_VABI _ZN6icu_687UVector6assignERKS0_PFvP8UElementS4_ER10UErrorCode_nid_postfix(Icu::Vector* self, const Icu::Vector* other,
                                                                                             Icu::ElementAssigner assigner,
                                                                                             std::int32_t* status) {
    if (!EnsureCapacity(self, Get(other, &Icu::Vector::count, __func__), status, __func__)) return;
    Resize(self, Get(other, &Icu::Vector::count, __func__), status, __func__);
    if (Get(status, __func__) > 0) return;
    for (std::int32_t index = 0; index < Get(other, &Icu::Vector::count, __func__); ++index) {
        Delete(self, ElementOf(self, index, __func__).pointer, __func__);
        Callable(assigner, __func__)(At(Get(self, &Icu::Vector::elements, __func__), index), At(Get(other, &Icu::Vector::elements, __func__), index));
    }
}

std::int8_t APS5_VABI _ZN6icu_687UVectoreqERKS0__nid_postfix(Icu::Vector* self, const Icu::Vector* other) {
    return SameByComparer(self, other, __func__);
}

std::int8_t APS5_VABI _ZN6icu_687UVectorneERKS0__nid_postfix(Icu::Vector* self, const Icu::Vector* other) {
    return !SameByComparer(self, other, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_687UVector6equalsERKS0__nid_postfix(const Icu::Vector* self, const Icu::Vector* other) {
    const std::int32_t count = Get(self, &Icu::Vector::count, __func__);
    if (count != Get(other, &Icu::Vector::count, __func__)) return 0;
    if (count <= 0) return 1;
    if (Get(self, &Icu::Vector::comparer, __func__)) {
        for (std::int32_t index = 0; index < Get(self, &Icu::Vector::count, __func__); ++index) {
            const Icu::Element key = PointerElement(At(Get(other, &Icu::Vector::elements, __func__), index));
            if (!Callable(Get(self, &Icu::Vector::comparer, __func__), __func__)(key, ElementOf(self, index, __func__))) return 0;
        }
        return 1;
    }
    Window<Icu::Element> mine(Get(self, &Icu::Vector::elements, __func__), __func__);
    Window<Icu::Element> theirs(Get(other, &Icu::Vector::elements, __func__), __func__);
    for (std::int32_t index = 0; index < count; ++index)
        if (mine[index].pointer != theirs[index].pointer) return 0;
    return 1;
}

void APS5_VABI _ZN6icu_687UVector10addElementEPvR10UErrorCode_nid_postfix(Icu::Vector* self, void* object, std::int32_t* status) {
    Append(self, PointerElement(object), status, __func__);
}

void APS5_VABI _ZN6icu_687UVector10addElementEiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t integer, std::int32_t* status) {
    Append(self, IntegerElement(integer), status, __func__);
}

void APS5_VABI _ZN6icu_687UVector12setElementAtEPvi_nid_postfix(Icu::Vector* self, void* object, std::int32_t index) {
    Replace(self, PointerElement(object), index, __func__);
}

void APS5_VABI _ZN6icu_687UVector12setElementAtEii_nid_postfix(Icu::Vector* self, std::int32_t integer, std::int32_t index) {
    Replace(self, IntegerElement(integer), index, __func__);
}

void APS5_VABI _ZN6icu_687UVector15insertElementAtEPviR10UErrorCode_nid_postfix(Icu::Vector* self, void* object, std::int32_t index,
                                                                                 std::int32_t* status) {
    Insert(self, PointerElement(object), index, status, __func__);
}

void APS5_VABI _ZN6icu_687UVector15insertElementAtEiiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t integer, std::int32_t index,
                                                                                std::int32_t* status) {
    Insert(self, IntegerElement(integer), index, status, __func__);
}

void* APS5_VABI _ZNK6icu_687UVector9elementAtEi_nid_postfix(const Icu::Vector* self, std::int32_t index) {
    return ElementOrZero(self, index, __func__).pointer;
}

std::int32_t APS5_VABI _ZNK6icu_687UVector10elementAtiEi_nid_postfix(const Icu::Vector* self, std::int32_t index) {
    return ElementOrZero(self, index, __func__).integer;
}

void* APS5_VABI _ZNK6icu_687UVectorixEi_nid_postfix(const Icu::Vector* self, std::int32_t index) {
    return ElementOrZero(self, index, __func__).pointer;
}

void* APS5_VABI _ZNK6icu_687UVector12firstElementEv_nid_postfix(const Icu::Vector* self) {
    return ElementOrZero(self, 0, __func__).pointer;
}

void* APS5_VABI _ZNK6icu_687UVector11lastElementEv_nid_postfix(const Icu::Vector* self) {
    return LastElement(self, __func__).pointer;
}

std::int32_t APS5_VABI _ZNK6icu_687UVector12lastElementiEv_nid_postfix(const Icu::Vector* self) {
    return LastElement(self, __func__).integer;
}

std::int32_t APS5_VABI _ZNK6icu_687UVector7indexOfEPvi_nid_postfix(const Icu::Vector* self, void* object, std::int32_t startIndex) {
    return IndexOf(self, PointerElement(object), startIndex, KeyIsPointer, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_687UVector7indexOfEii_nid_postfix(const Icu::Vector* self, std::int32_t integer, std::int32_t startIndex) {
    return IndexOf(self, IntegerElement(integer), startIndex, KeyIsInteger, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_687UVector7indexOfE8UElementia_nid_postfix(const Icu::Vector* self, Icu::Element key, std::int32_t startIndex,
                                                                            std::int8_t hint) {
    return IndexOf(self, key, startIndex, hint, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_687UVector8containsEPv_nid_postfix(const Icu::Vector* self, void* object) {
    return IndexOf(self, PointerElement(object), 0, KeyIsPointer, __func__) >= 0;
}

std::int8_t APS5_VABI _ZNK6icu_687UVector11containsAllERKS0__nid_postfix(const Icu::Vector* self, const Icu::Vector* other) {
    for (std::int32_t index = 0; index < Get(other, &Icu::Vector::count, __func__); ++index)
        if (!Contains(self, other, index, __func__)) return 0;
    return 1;
}

std::int8_t APS5_VABI _ZNK6icu_687UVector12containsNoneERKS0__nid_postfix(const Icu::Vector* self, const Icu::Vector* other) {
    for (std::int32_t index = 0; index < Get(other, &Icu::Vector::count, __func__); ++index)
        if (Contains(self, other, index, __func__)) return 0;
    return 1;
}

std::int8_t APS5_VABI _ZN6icu_687UVector9removeAllERKS0__nid_postfix(Icu::Vector* self, const Icu::Vector* other) {
    std::int8_t changed = 0;
    for (std::int32_t index = 0; index < Get(other, &Icu::Vector::count, __func__); ++index) {
        const std::int32_t found = IndexOf(self, ElementOf(other, index, __func__), 0, KeyIsInteger, __func__);
        if (found < 0) continue;
        Remove(self, found, __func__);
        changed = 1;
    }
    return changed;
}

std::int8_t APS5_VABI _ZN6icu_687UVector9retainAllERKS0__nid_postfix(Icu::Vector* self, const Icu::Vector* other) {
    std::int8_t changed = 0;
    for (std::int32_t index = Get(self, &Icu::Vector::count, __func__) - 1; index >= 0; --index) {
        if (Contains(other, self, index, __func__)) continue;
        Remove(self, index, __func__);
        changed = 1;
    }
    return changed;
}

void* APS5_VABI _ZN6icu_687UVector15orphanElementAtEi_nid_postfix(Icu::Vector* self, std::int32_t index) {
    return Orphan(self, index, __func__);
}

void APS5_VABI _ZN6icu_687UVector15removeElementAtEi_nid_postfix(Icu::Vector* self, std::int32_t index) {
    Remove(self, index, __func__);
}

std::int8_t APS5_VABI _ZN6icu_687UVector13removeElementEPv_nid_postfix(Icu::Vector* self, void* object) {
    const std::int32_t index = IndexOf(self, PointerElement(object), 0, KeyIsPointer, __func__);
    if (index < 0) return 0;
    Remove(self, index, __func__);
    return 1;
}

void APS5_VABI _ZN6icu_687UVector17removeAllElementsEv_nid_postfix(Icu::Vector* self) {
    RemoveAll(self, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_687UVector7isEmptyEv_nid_postfix(const Icu::Vector* self) {
    return Get(self, &Icu::Vector::count, __func__) == 0;
}

std::int8_t APS5_VABI _ZN6icu_687UVector14ensureCapacityEiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t minimumCapacity,
                                                                                       std::int32_t* status) {
    return EnsureCapacity(self, minimumCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_687UVector7setSizeEiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t newSize, std::int32_t* status) {
    Resize(self, newSize, status, __func__);
}

void** APS5_VABI _ZNK6icu_687UVector7toArrayEPPv_nid_postfix(const Icu::Vector* self, void** result) {
    const std::int32_t count = Get(self, &Icu::Vector::count, __func__);
    for (std::int32_t index = 0; index < count; ++index) Set(At(result, index), ElementOf(self, index, __func__).pointer, __func__);
    return result;
}

Icu::ElementDeleter APS5_VABI _ZN6icu_687UVector10setDeleterEPFvPvE_nid_postfix(Icu::Vector* self, Icu::ElementDeleter deleter) {
    const Icu::ElementDeleter previous = Get(self, &Icu::Vector::deleter, __func__);
    Set(self, &Icu::Vector::deleter, deleter, __func__);
    return previous;
}

Icu::ElementsAreEqual APS5_VABI _ZN6icu_687UVector11setComparerEPFa8UElementS1_E_nid_postfix(Icu::Vector* self, Icu::ElementsAreEqual comparer) {
    const Icu::ElementsAreEqual previous = Get(self, &Icu::Vector::comparer, __func__);
    Set(self, &Icu::Vector::comparer, comparer, __func__);
    return previous;
}

void APS5_VABI _ZN6icu_687UVector12sortedInsertEPvPFa8UElementS2_ER10UErrorCode_nid_postfix(Icu::Vector* self, void* object,
                                                                                               Icu::ElementComparator compare,
                                                                                               std::int32_t* status) {
    InsertSorted(self, PointerElement(object), compare, status, __func__);
}

void APS5_VABI _ZN6icu_687UVector12sortedInsertEiPFa8UElementS1_ER10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t integer,
                                                                                              Icu::ElementComparator compare,
                                                                                              std::int32_t* status) {
    InsertSorted(self, IntegerElement(integer), compare, status, __func__);
}

void APS5_VABI _ZN6icu_687UVector12sortedInsertE8UElementPFaS1_S1_ER10UErrorCode_nid_postfix(Icu::Vector* self, Icu::Element element,
                                                                                               Icu::ElementComparator compare,
                                                                                               std::int32_t* status) {
    InsertSorted(self, element, compare, status, __func__);
}

void APS5_VABI _ZN6icu_687UVector5sortiER10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t* status) {
    Sort(self, CompareIntegers, nullptr, 0, status, __func__);
}

void APS5_VABI _ZN6icu_687UVector4sortEPFa8UElementS1_ER10UErrorCode_nid_postfix(Icu::Vector* self, Icu::ElementComparator compare,
                                                                                   std::int32_t* status) {
    Sort(self, CompareElements, &compare, 0, status, __func__);
}

void APS5_VABI _ZN6icu_687UVector19sortWithUComparatorEPFiPKvS2_S2_ES2_R10UErrorCode_nid_postfix(Icu::Vector* self,
                                                                                                    Icu::ArrayComparator compare,
                                                                                                    const void* context, std::int32_t* status) {
    Sort(self, compare, context, 1, status, __func__);
}

void APS5_VABI _ZN6icu_686UStackC1ER10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t* status) {
    Construct(self, StackTable(), nullptr, nullptr, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_686UStackC2ER10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t* status) {
    Construct(self, StackTable(), nullptr, nullptr, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_686UStackC1EiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, StackTable(), nullptr, nullptr, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_686UStackC2EiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, StackTable(), nullptr, nullptr, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_686UStackC1EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix(Icu::Vector* self, Icu::ElementDeleter deleter,
                                                                                     Icu::ElementsAreEqual comparer, std::int32_t* status) {
    Construct(self, StackTable(), deleter, comparer, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_686UStackC2EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix(Icu::Vector* self, Icu::ElementDeleter deleter,
                                                                                     Icu::ElementsAreEqual comparer, std::int32_t* status) {
    Construct(self, StackTable(), deleter, comparer, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_686UStackC1EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix(Icu::Vector* self, Icu::ElementDeleter deleter,
                                                                                      Icu::ElementsAreEqual comparer,
                                                                                      std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, StackTable(), deleter, comparer, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_686UStackC2EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix(Icu::Vector* self, Icu::ElementDeleter deleter,
                                                                                      Icu::ElementsAreEqual comparer,
                                                                                      std::int32_t initialCapacity, std::int32_t* status) {
    Construct(self, StackTable(), deleter, comparer, initialCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_686UStackD0Ev_nid_postfix(Icu::Vector* self) {
    Destroy(self, __func__);
    _ZN6icu_687UMemorydlEPv_nid_postfix(self);
}

void APS5_VABI _ZN6icu_686UStackD1Ev_nid_postfix(Icu::Vector* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_686UStackD2Ev_nid_postfix(Icu::Vector* self) {
    Destroy(self, __func__);
}

void* APS5_VABI _ZN6icu_686UStack16getStaticClassIDEv_nid_postfix() {
    static char classId = 0;
    return &classId;
}

void* APS5_VABI _ZNK6icu_686UStack17getDynamicClassIDEv_nid_postfix(const Icu::Vector*) {
    return _ZN6icu_686UStack16getStaticClassIDEv_nid_postfix();
}

void* APS5_VABI _ZN6icu_686UStack3popEv_nid_postfix(Icu::Vector* self) {
    return Pop(self, __func__).pointer;
}

std::int32_t APS5_VABI _ZN6icu_686UStack4popiEv_nid_postfix(Icu::Vector* self) {
    return Pop(self, __func__).integer;
}

std::int32_t APS5_VABI _ZN6icu_686UStack4pushEiR10UErrorCode_nid_postfix(Icu::Vector* self, std::int32_t integer, std::int32_t* status) {
    Append(self, IntegerElement(integer), status, __func__);
    return integer;
}

std::int32_t APS5_VABI _ZNK6icu_686UStack6searchEPv_nid_postfix(const Icu::Vector* self, void* object) {
    const std::int32_t index = IndexOf(self, PointerElement(object), 0, KeyIsPointer, __func__);
    return index >= 0 ? Get(self, &Icu::Vector::count, __func__) - index : index;
}

}
