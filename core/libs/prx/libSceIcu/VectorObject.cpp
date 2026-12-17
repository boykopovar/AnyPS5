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

#include "prx/libSceIcu/VectorObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include "uarrsort.h"
#include <cstddef>
#include <cstdint>

namespace {

using Icu::ArrayComparator;
using Icu::Element;
using Icu::ElementAssigner;
using Icu::ElementComparator;
using Icu::VectorObject;
using Slot = const void*;

static_assert(sizeof(Element) == 8);
static_assert(sizeof(VectorObject) == 40 && offsetof(VectorObject, count) == 8 && offsetof(VectorObject, capacity) == 12 &&
              offsetof(VectorObject, elements) == 16 && offsetof(VectorObject, deleter) == 24 && offsetof(VectorObject, comparer) == 32);

constexpr std::int32_t DefaultCapacity = 8;
constexpr std::int32_t MaxCapacity = INT32_MAX / static_cast<std::int32_t>(sizeof(Element));
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int8_t IntegerKey = 0;
constexpr std::int8_t PointerKey = 1;

char vectorClassId;
char stackClassId;

struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    Slot slots[3];
};

const Slot* VectorTable() {
    static const Vtable table{0, nullptr,
                              {reinterpret_cast<Slot>(&_ZN6icu_687UVectorD1Ev_nid_postfix), reinterpret_cast<Slot>(&_ZN6icu_687UVectorD0Ev_nid_postfix),
                               reinterpret_cast<Slot>(&_ZNK6icu_687UVector17getDynamicClassIDEv_nid_postfix)}};
    return table.slots;
}

const Slot* StackTable() {
    static const Vtable table{0, nullptr,
                              {reinterpret_cast<Slot>(&_ZN6icu_686UStackD1Ev_nid_postfix), reinterpret_cast<Slot>(&_ZN6icu_686UStackD0Ev_nid_postfix),
                               reinterpret_cast<Slot>(&_ZNK6icu_686UStack17getDynamicClassIDEv_nid_postfix)}};
    return table.slots;
}

Element Integer(std::int32_t value) {
    Element element{};
    element.integer = value;
    return element;
}

std::int32_t CompareIntegers(const void*, const void* left, const void* right) {
    const std::int32_t first = static_cast<const Element*>(left)->integer;
    const std::int32_t second = static_cast<const Element*>(right)->integer;
    return first < second ? -1 : first == second ? 0 : 1;
}

std::int32_t CompareElements(const void* context, const void* left, const void* right) {
    const auto compare = *static_cast<const ElementComparator*>(context);
    if (!compare) GuestFault_nid_no_patch(__func__);
    return compare(*static_cast<const Element*>(left), *static_cast<const Element*>(right));
}

struct ContextComparator {
    ArrayComparator compare;
    const void* context;
};

std::int32_t CompareWithContext(const void* context, const void* left, const void* right) {
    const auto& comparator = *static_cast<const ContextComparator*>(context);
    return comparator.compare(comparator.context, left, right);
}

class Vector {
public:
    Vector(const void* self, const char* caller) : object(static_cast<VectorObject*>(const_cast<void*>(self))), caller(caller) {
        if (!object) GuestFault_nid_no_patch(caller);
    }

    void Construct(const Slot* vtable, GuestUObjectDeleter deleter, UKeyComparator comparer, std::int32_t initialCapacity, std::int32_t* status) {
        write(object, VectorObject{vtable, 0, 0, nullptr, deleter, comparer});
        Init(initialCapacity, status);
    }

    void Init(std::int32_t initialCapacity, std::int32_t* status) {
        if (read(status) > 0) return;
        if (initialCapacity < 1 || initialCapacity > MaxCapacity) initialCapacity = DefaultCapacity;
        auto* elements = static_cast<Element*>(uprv_malloc_nid_postfix(sizeof(Element) * static_cast<std::size_t>(initialCapacity)));
        write(&object->elements, elements);
        if (elements) {
            write(&object->capacity, initialCapacity);
        } else {
            write(status, MemoryAllocationError);
        }
    }

    void Destroy() {
        write(&object->vtable, VectorTable());
        Clear();
        uprv_free_nid_postfix(read(&object->elements));
        write(&object->elements, static_cast<Element*>(nullptr));
    }

    void Assign(const Vector& other, ElementAssigner assign, std::int32_t* status) {
        if (!EnsureCapacity(other.count(), status)) return;
        SetSize(other.count(), status);
        if (read(status) > 0) return;
        for (std::int32_t i = 0; i < other.count(); ++i) {
            release(element(i).pointer);
            if (!assign) GuestFault_nid_no_patch(caller);
            assign(read(&object->elements) + i, read(&other.object->elements) + i);
        }
    }

    bool SameByComparer(const Vector& other) const {
        if (count() != other.count()) return false;
        if (!read(&object->comparer)) return true;
        for (std::int32_t i = 0; i < count(); ++i)
            if (!read(&object->comparer)(element(i), other.element(i))) return false;
        return true;
    }

    bool Equals(const Vector& other) const {
        if (count() != other.count()) return false;
        const bool comparePointers = !read(&object->comparer);
        for (std::int32_t i = 0; i < count(); ++i) {
            const bool same = comparePointers ? element(i).pointer == other.element(i).pointer
                                              : read(&object->comparer)({.pointer = read(&other.object->elements) + i}, element(i)) != 0;
            if (!same) return false;
        }
        return true;
    }

    void Add(Element value, std::int32_t* status) {
        const std::int32_t size = count();
        if (!EnsureCapacity(size + 1, status)) return;
        setElement(size, value);
        write(&object->count, size + 1);
    }

    void Set(Element value, std::int32_t index) {
        if (index < 0 || index >= count()) return;
        release(element(index).pointer);
        setElement(index, value);
    }

    void Insert(Element value, std::int32_t index, std::int32_t* status) {
        const std::int32_t size = count();
        if (index < 0 || index > size || !EnsureCapacity(size + 1, status)) return;
        for (std::int32_t i = size; i > index; --i) setElement(i, element(i - 1));
        setElement(index, value);
        write(&object->count, size + 1);
    }

    Element At(std::int32_t index) const {
        return index >= 0 && index < count() ? element(index) : Element{};
    }

    std::int32_t IndexOf(Element key, std::int32_t startIndex, std::int8_t hint) const {
        const bool compare = read(&object->comparer) != nullptr;
        for (std::int32_t i = startIndex; i < count(); ++i) {
            const Element candidate = element(i);
            const bool same = compare              ? read(&object->comparer)(key, candidate) != 0
                              : hint & PointerKey ? key.pointer == candidate.pointer
                                                  : key.integer == candidate.integer;
            if (same) return i;
        }
        return -1;
    }

    bool ContainsAll(const Vector& other) const {
        for (std::int32_t i = 0; i < other.count(); ++i)
            if (IndexOf(other.element(i), 0, IntegerKey) < 0) return false;
        return true;
    }

    bool ContainsNone(const Vector& other) const {
        for (std::int32_t i = 0; i < other.count(); ++i)
            if (IndexOf(other.element(i), 0, IntegerKey) >= 0) return false;
        return true;
    }

    bool RemoveAll(const Vector& other) {
        bool changed = false;
        for (std::int32_t i = 0; i < other.count(); ++i) {
            const std::int32_t index = IndexOf(other.element(i), 0, IntegerKey);
            if (index < 0) continue;
            RemoveAt(index);
            changed = true;
        }
        return changed;
    }

    bool RetainAll(const Vector& other) {
        bool changed = false;
        for (std::int32_t i = count() - 1; i >= 0; --i) {
            if (other.IndexOf(element(i), 0, IntegerKey) >= 0) continue;
            RemoveAt(i);
            changed = true;
        }
        return changed;
    }

    void RemoveAt(std::int32_t index) {
        release(OrphanAt(index));
    }

    bool Remove(void* value) {
        const std::int32_t index = IndexOf({.pointer = value}, 0, PointerKey);
        if (index < 0) return false;
        RemoveAt(index);
        return true;
    }

    void Clear() {
        if (read(&object->deleter))
            for (std::int32_t i = 0; i < count(); ++i) release(element(i).pointer);
        write(&object->count, 0);
    }

    void* OrphanAt(std::int32_t index) {
        const std::int32_t size = count();
        if (index < 0 || index >= size) return nullptr;
        void* orphan = element(index).pointer;
        for (std::int32_t i = index; i < size - 1; ++i) setElement(i, element(i + 1));
        write(&object->count, size - 1);
        return orphan;
    }

    bool EnsureCapacity(std::int32_t minimumCapacity, std::int32_t* status) {
        const std::int32_t capacity = read(&object->capacity);
        if (minimumCapacity >= 0 && capacity >= minimumCapacity) return true;
        std::int32_t newCapacity = 0;
        if (minimumCapacity >= 0 && capacity <= (INT32_MAX - 1) / 2) newCapacity = capacity * 2 < minimumCapacity ? minimumCapacity : capacity * 2;
        if (newCapacity == 0 || newCapacity > MaxCapacity) {
            write(status, Icu::IllegalArgument);
            return false;
        }
        auto* elements = static_cast<Element*>(uprv_realloc_nid_postfix(read(&object->elements), sizeof(Element) * static_cast<std::size_t>(newCapacity)));
        if (!elements) {
            write(status, MemoryAllocationError);
            return false;
        }
        write(&object->elements, elements);
        write(&object->capacity, newCapacity);
        return true;
    }

    void SetSize(std::int32_t size, std::int32_t* status) {
        if (size < 0) return;
        if (size > count()) {
            if (!EnsureCapacity(size, status)) return;
            for (std::int32_t i = count(); i < size; ++i) setElement(i, Element{});
        } else {
            for (std::int32_t i = count() - 1; i >= size; --i) RemoveAt(i);
        }
        write(&object->count, size);
    }

    void** ToArray(void** result) const {
        for (std::int32_t i = 0; i < count(); ++i) write(result + i, element(i).pointer);
        return result;
    }

    GuestUObjectDeleter SetDeleter(GuestUObjectDeleter deleter) {
        return exchange(&object->deleter, deleter);
    }

    UKeyComparator SetComparer(UKeyComparator comparer) {
        return exchange(&object->comparer, comparer);
    }

    void SortedInsert(Element value, ElementComparator compare, std::int32_t* status) {
        std::int32_t minimum = 0;
        std::int32_t maximum = count();
        while (minimum != maximum) {
            const std::int32_t probe = (minimum + maximum) / 2;
            if (!compare) GuestFault_nid_no_patch(caller);
            if (compare(element(probe), value) > 0) {
                maximum = probe;
            } else {
                minimum = probe + 1;
            }
        }
        Insert(value, minimum, status);
    }

    void Sort(UComparator* compare, const void* context, bool stable, std::int32_t* status) {
        if (read(status) > 0) return;
        const std::int32_t size = count();
        auto* elements = read(&object->elements);
        if (size > 0 && elements && !GuestWritable_nid_no_patch(elements, sizeof(Element) * static_cast<std::size_t>(size)))
            GuestFault_nid_no_patch(caller);
        UErrorCode error = U_ZERO_ERROR;
        uprv_sortArray(elements, size, sizeof(Element), compare, context, stable, &error);
        if (U_FAILURE(error)) write(status, static_cast<std::int32_t>(error));
    }

    void SortWithContext(ArrayComparator compare, const void* context, std::int32_t* status) {
        const ContextComparator comparator{compare, context};
        Sort(compare ? CompareWithContext : nullptr, &comparator, true, status);
    }

    Element Pop() {
        const std::int32_t top = count() - 1;
        const Element result = At(top);
        RemoveAt(top);
        return result;
    }

    std::int32_t Search(void* value) const {
        const std::int32_t index = IndexOf({.pointer = value}, 0, PointerKey);
        return index >= 0 ? count() - index : index;
    }

private:
    template <typename T>
    T read(const T* source) const {
        T value{};
        if (!source || !GuestCopyIn_nid_no_patch(&value, source, sizeof(value))) GuestFault_nid_no_patch(caller);
        return value;
    }

    template <typename T>
    void write(T* destination, const T& value) const {
        if (!destination || !GuestCopyOut_nid_no_patch(destination, &value, sizeof(value))) GuestFault_nid_no_patch(caller);
    }

    template <typename T>
    T exchange(T* field, T value) {
        const T previous = read(field);
        write(field, value);
        return previous;
    }

    std::int32_t count() const {
        return read(&object->count);
    }

    Element element(std::int32_t index) const {
        return read(read(&object->elements) + index);
    }

    void setElement(std::int32_t index, Element value) {
        write(read(&object->elements) + index, value);
    }

    void release(void* value) {
        const auto deleter = read(&object->deleter);
        if (value && deleter) deleter(value);
    }

    VectorObject* object;
    const char* caller;
};

}

extern "C" {

void APS5_VABI _ZN6icu_687UVectorC1ER10UErrorCode_nid_postfix(void* self, std::int32_t* status) {
    Vector(self, __func__).Construct(VectorTable(), nullptr, nullptr, DefaultCapacity, status);
}

void APS5_VABI _ZN6icu_687UVectorC1EiR10UErrorCode_nid_postfix(void* self, std::int32_t initialCapacity, std::int32_t* status) {
    Vector(self, __func__).Construct(VectorTable(), nullptr, nullptr, initialCapacity, status);
}

void APS5_VABI _ZN6icu_687UVectorC1EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix(void* self, GuestUObjectDeleter deleter, UKeyComparator comparer, std::int32_t* status) {
    Vector(self, __func__).Construct(VectorTable(), deleter, comparer, DefaultCapacity, status);
}

void APS5_VABI _ZN6icu_687UVectorC1EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix(void* self, GuestUObjectDeleter deleter, UKeyComparator comparer, std::int32_t initialCapacity, std::int32_t* status) {
    Vector(self, __func__).Construct(VectorTable(), deleter, comparer, initialCapacity, status);
}

void APS5_VABI _ZN6icu_687UVectorC2ER10UErrorCode_nid_postfix(void* self, std::int32_t* status) {
    Vector(self, __func__).Construct(VectorTable(), nullptr, nullptr, DefaultCapacity, status);
}

void APS5_VABI _ZN6icu_687UVectorC2EiR10UErrorCode_nid_postfix(void* self, std::int32_t initialCapacity, std::int32_t* status) {
    Vector(self, __func__).Construct(VectorTable(), nullptr, nullptr, initialCapacity, status);
}

void APS5_VABI _ZN6icu_687UVectorC2EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix(void* self, GuestUObjectDeleter deleter, UKeyComparator comparer, std::int32_t* status) {
    Vector(self, __func__).Construct(VectorTable(), deleter, comparer, DefaultCapacity, status);
}

void APS5_VABI _ZN6icu_687UVectorC2EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix(void* self, GuestUObjectDeleter deleter, UKeyComparator comparer, std::int32_t initialCapacity, std::int32_t* status) {
    Vector(self, __func__).Construct(VectorTable(), deleter, comparer, initialCapacity, status);
}

void APS5_VABI _ZN6icu_687UVectorD0Ev_nid_postfix(void* self) {
    Vector(self, __func__).Destroy();
    uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_687UVectorD1Ev_nid_postfix(void* self) {
    Vector(self, __func__).Destroy();
}

void APS5_VABI _ZN6icu_687UVectorD2Ev_nid_postfix(void* self) {
    Vector(self, __func__).Destroy();
}

void* APS5_VABI _ZN6icu_687UVector16getStaticClassIDEv_nid_postfix() {
    return &vectorClassId;
}

void* APS5_VABI _ZNK6icu_687UVector17getDynamicClassIDEv_nid_postfix(const void*) {
    return _ZN6icu_687UVector16getStaticClassIDEv_nid_postfix();
}

void APS5_VABI _ZN6icu_686UStackC1ER10UErrorCode_nid_postfix(void* self, std::int32_t* status) {
    Vector(self, __func__).Construct(StackTable(), nullptr, nullptr, DefaultCapacity, status);
}

void APS5_VABI _ZN6icu_686UStackC1EiR10UErrorCode_nid_postfix(void* self, std::int32_t initialCapacity, std::int32_t* status) {
    Vector(self, __func__).Construct(StackTable(), nullptr, nullptr, initialCapacity, status);
}

void APS5_VABI _ZN6icu_686UStackC1EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix(void* self, GuestUObjectDeleter deleter, UKeyComparator comparer, std::int32_t* status) {
    Vector(self, __func__).Construct(StackTable(), deleter, comparer, DefaultCapacity, status);
}

void APS5_VABI _ZN6icu_686UStackC1EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix(void* self, GuestUObjectDeleter deleter, UKeyComparator comparer, std::int32_t initialCapacity, std::int32_t* status) {
    Vector(self, __func__).Construct(StackTable(), deleter, comparer, initialCapacity, status);
}

void APS5_VABI _ZN6icu_686UStackC2ER10UErrorCode_nid_postfix(void* self, std::int32_t* status) {
    Vector(self, __func__).Construct(StackTable(), nullptr, nullptr, DefaultCapacity, status);
}

void APS5_VABI _ZN6icu_686UStackC2EiR10UErrorCode_nid_postfix(void* self, std::int32_t initialCapacity, std::int32_t* status) {
    Vector(self, __func__).Construct(StackTable(), nullptr, nullptr, initialCapacity, status);
}

void APS5_VABI _ZN6icu_686UStackC2EPFvPvEPFa8UElementS4_ER10UErrorCode_nid_postfix(void* self, GuestUObjectDeleter deleter, UKeyComparator comparer, std::int32_t* status) {
    Vector(self, __func__).Construct(StackTable(), deleter, comparer, DefaultCapacity, status);
}

void APS5_VABI _ZN6icu_686UStackC2EPFvPvEPFa8UElementS4_EiR10UErrorCode_nid_postfix(void* self, GuestUObjectDeleter deleter, UKeyComparator comparer, std::int32_t initialCapacity, std::int32_t* status) {
    Vector(self, __func__).Construct(StackTable(), deleter, comparer, initialCapacity, status);
}

void APS5_VABI _ZN6icu_686UStackD0Ev_nid_postfix(void* self) {
    Vector(self, __func__).Destroy();
    uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_686UStackD1Ev_nid_postfix(void* self) {
    Vector(self, __func__).Destroy();
}

void APS5_VABI _ZN6icu_686UStackD2Ev_nid_postfix(void* self) {
    Vector(self, __func__).Destroy();
}

void* APS5_VABI _ZN6icu_686UStack16getStaticClassIDEv_nid_postfix() {
    return &stackClassId;
}

void* APS5_VABI _ZNK6icu_686UStack17getDynamicClassIDEv_nid_postfix(const void*) {
    return _ZN6icu_686UStack16getStaticClassIDEv_nid_postfix();
}

void APS5_VABI _ZN6icu_687UVector5_initEiR10UErrorCode_nid_postfix(void* self, std::int32_t initialCapacity, std::int32_t* status) {
    Vector(self, __func__).Init(initialCapacity, status);
}

void APS5_VABI _ZN6icu_687UVector6assignERKS0_PFvP8UElementS4_ER10UErrorCode_nid_postfix(void* self, const void* other, Icu::ElementAssigner assign, std::int32_t* status) {
    Vector(self, __func__).Assign(Vector(other, __func__), assign, status);
}

std::int8_t APS5_VABI _ZN6icu_687UVectoreqERKS0__nid_postfix(void* self, const void* other) {
    return Vector(self, __func__).SameByComparer(Vector(other, __func__));
}

std::int8_t APS5_VABI _ZNK6icu_687UVector6equalsERKS0__nid_postfix(const void* self, const void* other) {
    return Vector(self, __func__).Equals(Vector(other, __func__));
}

void APS5_VABI _ZN6icu_687UVector10addElementEPvR10UErrorCode_nid_postfix(void* self, void* object, std::int32_t* status) {
    Vector(self, __func__).Add({.pointer = object}, status);
}

void APS5_VABI _ZN6icu_687UVector10addElementEiR10UErrorCode_nid_postfix(void* self, std::int32_t value, std::int32_t* status) {
    Vector(self, __func__).Add(Integer(value), status);
}

void APS5_VABI _ZN6icu_687UVector12setElementAtEPvi_nid_postfix(void* self, void* object, std::int32_t index) {
    Vector(self, __func__).Set({.pointer = object}, index);
}

void APS5_VABI _ZN6icu_687UVector12setElementAtEii_nid_postfix(void* self, std::int32_t value, std::int32_t index) {
    Vector(self, __func__).Set(Integer(value), index);
}

void APS5_VABI _ZN6icu_687UVector15insertElementAtEPviR10UErrorCode_nid_postfix(void* self, void* object, std::int32_t index, std::int32_t* status) {
    Vector(self, __func__).Insert({.pointer = object}, index, status);
}

void APS5_VABI _ZN6icu_687UVector15insertElementAtEiiR10UErrorCode_nid_postfix(void* self, std::int32_t value, std::int32_t index, std::int32_t* status) {
    Vector(self, __func__).Insert(Integer(value), index, status);
}

void* APS5_VABI _ZNK6icu_687UVector9elementAtEi_nid_postfix(const void* self, std::int32_t index) {
    return Vector(self, __func__).At(index).pointer;
}

std::int32_t APS5_VABI _ZNK6icu_687UVector10elementAtiEi_nid_postfix(const void* self, std::int32_t index) {
    return Vector(self, __func__).At(index).integer;
}

std::int32_t APS5_VABI _ZNK6icu_687UVector7indexOfEPvi_nid_postfix(const void* self, void* object, std::int32_t startIndex) {
    return Vector(self, __func__).IndexOf({.pointer = object}, startIndex, PointerKey);
}

std::int32_t APS5_VABI _ZNK6icu_687UVector7indexOfEii_nid_postfix(const void* self, std::int32_t value, std::int32_t startIndex) {
    return Vector(self, __func__).IndexOf(Integer(value), startIndex, IntegerKey);
}

std::int32_t APS5_VABI _ZNK6icu_687UVector7indexOfE8UElementia_nid_postfix(const void* self, Icu::Element key, std::int32_t startIndex, std::int8_t hint) {
    return Vector(self, __func__).IndexOf(key, startIndex, hint);
}

std::int8_t APS5_VABI _ZNK6icu_687UVector11containsAllERKS0__nid_postfix(const void* self, const void* other) {
    return Vector(self, __func__).ContainsAll(Vector(other, __func__));
}

std::int8_t APS5_VABI _ZNK6icu_687UVector12containsNoneERKS0__nid_postfix(const void* self, const void* other) {
    return Vector(self, __func__).ContainsNone(Vector(other, __func__));
}

std::int8_t APS5_VABI _ZN6icu_687UVector9removeAllERKS0__nid_postfix(void* self, const void* other) {
    return Vector(self, __func__).RemoveAll(Vector(other, __func__));
}

std::int8_t APS5_VABI _ZN6icu_687UVector9retainAllERKS0__nid_postfix(void* self, const void* other) {
    return Vector(self, __func__).RetainAll(Vector(other, __func__));
}

void APS5_VABI _ZN6icu_687UVector15removeElementAtEi_nid_postfix(void* self, std::int32_t index) {
    Vector(self, __func__).RemoveAt(index);
}

std::int8_t APS5_VABI _ZN6icu_687UVector13removeElementEPv_nid_postfix(void* self, void* object) {
    return Vector(self, __func__).Remove(object);
}

void APS5_VABI _ZN6icu_687UVector17removeAllElementsEv_nid_postfix(void* self) {
    Vector(self, __func__).Clear();
}

void* APS5_VABI _ZN6icu_687UVector15orphanElementAtEi_nid_postfix(void* self, std::int32_t index) {
    return Vector(self, __func__).OrphanAt(index);
}

std::int8_t APS5_VABI _ZN6icu_687UVector14ensureCapacityEiR10UErrorCode_nid_postfix(void* self, std::int32_t minimumCapacity, std::int32_t* status) {
    return Vector(self, __func__).EnsureCapacity(minimumCapacity, status);
}

void APS5_VABI _ZN6icu_687UVector7setSizeEiR10UErrorCode_nid_postfix(void* self, std::int32_t size, std::int32_t* status) {
    Vector(self, __func__).SetSize(size, status);
}

void** APS5_VABI _ZNK6icu_687UVector7toArrayEPPv_nid_postfix(const void* self, void** result) {
    return Vector(self, __func__).ToArray(result);
}

GuestUObjectDeleter APS5_VABI _ZN6icu_687UVector10setDeleterEPFvPvE_nid_postfix(void* self, GuestUObjectDeleter deleter) {
    return Vector(self, __func__).SetDeleter(deleter);
}

UKeyComparator APS5_VABI _ZN6icu_687UVector11setComparerEPFa8UElementS1_E_nid_postfix(void* self, UKeyComparator comparer) {
    return Vector(self, __func__).SetComparer(comparer);
}

void APS5_VABI _ZN6icu_687UVector12sortedInsertEPvPFa8UElementS2_ER10UErrorCode_nid_postfix(void* self, void* object, Icu::ElementComparator compare, std::int32_t* status) {
    Vector(self, __func__).SortedInsert({.pointer = object}, compare, status);
}

void APS5_VABI _ZN6icu_687UVector12sortedInsertEiPFa8UElementS1_ER10UErrorCode_nid_postfix(void* self, std::int32_t value, Icu::ElementComparator compare, std::int32_t* status) {
    Vector(self, __func__).SortedInsert(Integer(value), compare, status);
}

void APS5_VABI _ZN6icu_687UVector12sortedInsertE8UElementPFaS1_S1_ER10UErrorCode_nid_postfix(void* self, Icu::Element element, Icu::ElementComparator compare, std::int32_t* status) {
    Vector(self, __func__).SortedInsert(element, compare, status);
}

void APS5_VABI _ZN6icu_687UVector5sortiER10UErrorCode_nid_postfix(void* self, std::int32_t* status) {
    Vector(self, __func__).Sort(CompareIntegers, nullptr, false, status);
}

void APS5_VABI _ZN6icu_687UVector4sortEPFa8UElementS1_ER10UErrorCode_nid_postfix(void* self, Icu::ElementComparator compare, std::int32_t* status) {
    Vector(self, __func__).Sort(CompareElements, &compare, false, status);
}

void APS5_VABI _ZN6icu_687UVector19sortWithUComparatorEPFiPKvS2_S2_ES2_R10UErrorCode_nid_postfix(void* self, Icu::ArrayComparator compare, const void* context, std::int32_t* status) {
    Vector(self, __func__).SortWithContext(compare, context, status);
}

void* APS5_VABI _ZN6icu_686UStack3popEv_nid_postfix(void* self) {
    return Vector(self, __func__).Pop().pointer;
}

std::int32_t APS5_VABI _ZN6icu_686UStack4popiEv_nid_postfix(void* self) {
    return Vector(self, __func__).Pop().integer;
}

std::int32_t APS5_VABI _ZNK6icu_686UStack6searchEPv_nid_postfix(const void* self, void* object) {
    return Vector(self, __func__).Search(object);
}

}
