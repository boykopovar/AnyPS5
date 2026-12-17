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

#include "prx/libSceIcu/Vector32Object.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace {

using Icu::Vector32Object;
using Slot = const void*;

static_assert(sizeof(Vector32Object) == 32 && offsetof(Vector32Object, count) == 8 && offsetof(Vector32Object, capacity) == 12 &&
              offsetof(Vector32Object, maxCapacity) == 16 && offsetof(Vector32Object, elements) == 24);

constexpr std::int32_t DefaultCapacity = 8;
constexpr std::int32_t MaxCapacity = INT32_MAX / static_cast<std::int32_t>(sizeof(std::int32_t));
constexpr std::int32_t MemoryAllocationError = 7;

char classId;

struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    Slot slots[3];
};

const Slot* Table() {
    static const Vtable table{0, nullptr,
                              {reinterpret_cast<Slot>(&_ZN6icu_689UVector32D1Ev_nid_postfix), reinterpret_cast<Slot>(&_ZN6icu_689UVector32D0Ev_nid_postfix),
                               reinterpret_cast<Slot>(&_ZNK6icu_689UVector3217getDynamicClassIDEv_nid_postfix)}};
    return table.slots;
}

std::int32_t Wrapped(std::int64_t value) {
    return static_cast<std::int32_t>(value);
}

class Vector32 {
public:
    Vector32(const void* self, const char* caller) : object(static_cast<Vector32Object*>(const_cast<void*>(self))), caller(caller) {
        if (!object) GuestFault_nid_no_patch(caller);
    }

    void Construct(std::int32_t initialCapacity, std::int32_t* status) {
        write(&object->vtable, Table());
        write(&object->count, 0);
        write(&object->capacity, 0);
        write(&object->maxCapacity, 0);
        write(&object->elements, static_cast<std::int32_t*>(nullptr));
        Init(initialCapacity, status);
    }

    void Init(std::int32_t initialCapacity, std::int32_t* status) {
        if (initialCapacity < 1) initialCapacity = DefaultCapacity;
        const std::int32_t limit = read(&object->maxCapacity);
        if (limit > 0 && limit < initialCapacity) initialCapacity = limit;
        if (initialCapacity > MaxCapacity) initialCapacity = std::min(DefaultCapacity, limit);
        auto* elements = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(sizeof(std::int32_t) * static_cast<std::size_t>(initialCapacity)));
        write(&object->elements, elements);
        if (elements) {
            write(&object->capacity, initialCapacity);
        } else {
            write(status, MemoryAllocationError);
        }
    }

    void Destroy() {
        write(&object->vtable, Table());
        uprv_free_nid_postfix(read(&object->elements));
        write(&object->elements, static_cast<std::int32_t*>(nullptr));
    }

    void Assign(const Vector32& other, std::int32_t* status) {
        if (!EnsureCapacity(other.count(), status)) return;
        SetSize(other.count());
        for (std::int32_t i = 0; i < other.count(); ++i) setElement(i, other.element(i));
    }

    bool Equals(const Vector32& other) const {
        if (count() != other.count()) return false;
        for (std::int32_t i = 0; i < count(); ++i)
            if (element(i) != other.element(i)) return false;
        return true;
    }

    void Set(std::int32_t value, std::int32_t index) {
        if (0 <= index && index < count()) setElement(index, value);
    }

    void Insert(std::int32_t value, std::int32_t index, std::int32_t* status) {
        if (index < 0 || index > count() || !EnsureCapacity(Wrapped(std::int64_t{count()} + 1), status)) return;
        for (std::int32_t i = count(); i > index; --i) setElement(i, element(i - 1));
        setElement(index, value);
        write(&object->count, Wrapped(std::int64_t{count()} + 1));
    }

    std::int32_t IndexOf(std::int32_t value, std::int32_t startIndex) const {
        for (std::int32_t i = startIndex; i < count(); ++i)
            if (value == element(i)) return i;
        return -1;
    }

    bool ContainsAll(const Vector32& other) const {
        for (std::int32_t i = 0; i < other.count(); ++i)
            if (IndexOf(other.element(i), 0) < 0) return false;
        return true;
    }

    bool ContainsNone(const Vector32& other) const {
        for (std::int32_t i = 0; i < other.count(); ++i)
            if (IndexOf(other.element(i), 0) >= 0) return false;
        return true;
    }

    bool RemoveAll(const Vector32& other) {
        bool changed = false;
        for (std::int32_t i = 0; i < other.count(); ++i) {
            const std::int32_t index = IndexOf(other.element(i), 0);
            if (index < 0) continue;
            RemoveAt(index);
            changed = true;
        }
        return changed;
    }

    bool RetainAll(const Vector32& other) {
        bool changed = false;
        for (std::int32_t i = Wrapped(std::int64_t{count()} - 1); i >= 0; --i) {
            if (other.IndexOf(element(i), 0) >= 0) continue;
            RemoveAt(i);
            changed = true;
        }
        return changed;
    }

    void RemoveAt(std::int32_t index) {
        if (index < 0) return;
        for (std::int32_t i = index; i < Wrapped(std::int64_t{count()} - 1); ++i) setElement(i, element(i + 1));
        write(&object->count, Wrapped(std::int64_t{count()} - 1));
    }

    void Clear() {
        write(&object->count, 0);
    }

    bool EnsureCapacity(std::int32_t minimumCapacity, std::int32_t* status) {
        if (minimumCapacity >= 0 && read(&object->capacity) >= minimumCapacity) return true;
        return ExpandCapacity(minimumCapacity, status);
    }

    bool ExpandCapacity(std::int32_t minimumCapacity, std::int32_t* status) {
        if (read(status) > 0) return false;
        if (minimumCapacity < 0) return fail(status, Icu::IllegalArgument);
        const std::int32_t capacity = read(&object->capacity);
        if (capacity >= minimumCapacity) return true;
        const std::int32_t limit = read(&object->maxCapacity);
        if (limit > 0 && minimumCapacity > limit) return fail(status, Icu::BufferOverflow);
        if (capacity > (INT32_MAX - 1) / 2) return fail(status, Icu::IllegalArgument);
        std::int32_t newCapacity = Wrapped(std::int64_t{capacity} * 2);
        if (newCapacity < minimumCapacity) newCapacity = minimumCapacity;
        if (limit > 0 && newCapacity > limit) newCapacity = limit;
        if (newCapacity > MaxCapacity) return fail(status, Icu::IllegalArgument);
        auto* elements = static_cast<std::int32_t*>(uprv_realloc_nid_postfix(read(&object->elements), sizeof(std::int32_t) * static_cast<std::size_t>(newCapacity)));
        if (!elements) return fail(status, MemoryAllocationError);
        write(&object->elements, elements);
        write(&object->capacity, newCapacity);
        return true;
    }

    void SetMaxCapacity(std::int32_t limit) {
        if (limit < 0) limit = 0;
        if (limit > MaxCapacity) return;
        write(&object->maxCapacity, limit);
        if (read(&object->capacity) <= limit || limit == 0) return;
        auto* elements = static_cast<std::int32_t*>(uprv_realloc_nid_postfix(read(&object->elements), sizeof(std::int32_t) * static_cast<std::size_t>(limit)));
        if (!elements) return;
        write(&object->elements, elements);
        write(&object->capacity, limit);
        if (count() > limit) write(&object->count, limit);
    }

    void SetSize(std::int32_t size) {
        if (size < 0) return;
        if (size > count()) {
            std::int32_t status = 0;
            if (!EnsureCapacity(size, &status)) return;
            for (std::int32_t i = count(); i < size; ++i) setElement(i, 0);
        }
        write(&object->count, size);
    }

    void SortedInsert(std::int32_t value, std::int32_t* status) {
        std::int32_t minimum = 0;
        std::int32_t maximum = count();
        while (minimum != maximum) {
            const std::int32_t probe = Wrapped(std::int64_t{minimum} + maximum) / 2;
            if (element(probe) > value) {
                maximum = probe;
            } else {
                minimum = Wrapped(std::int64_t{probe} + 1);
            }
        }
        if (!EnsureCapacity(Wrapped(std::int64_t{count()} + 1), status)) return;
        for (std::int32_t i = count(); i > minimum; --i) setElement(i, element(i - 1));
        setElement(minimum, value);
        write(&object->count, Wrapped(std::int64_t{count()} + 1));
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

    bool fail(std::int32_t* status, std::int32_t error) const {
        write(status, error);
        return false;
    }

    std::int32_t count() const {
        return read(&object->count);
    }

    std::int32_t element(std::int32_t index) const {
        return read(read(&object->elements) + index);
    }

    void setElement(std::int32_t index, std::int32_t value) {
        write(read(&object->elements) + index, value);
    }

    Vector32Object* object;
    const char* caller;
};

}

extern "C" {

void APS5_VABI _ZN6icu_689UVector32C1ER10UErrorCode_nid_postfix(void* self, std::int32_t* status) {
    Vector32(self, __func__).Construct(DefaultCapacity, status);
}

void APS5_VABI _ZN6icu_689UVector32C1EiR10UErrorCode_nid_postfix(void* self, std::int32_t initialCapacity, std::int32_t* status) {
    Vector32(self, __func__).Construct(initialCapacity, status);
}

void APS5_VABI _ZN6icu_689UVector32C2ER10UErrorCode_nid_postfix(void* self, std::int32_t* status) {
    Vector32(self, __func__).Construct(DefaultCapacity, status);
}

void APS5_VABI _ZN6icu_689UVector32C2EiR10UErrorCode_nid_postfix(void* self, std::int32_t initialCapacity, std::int32_t* status) {
    Vector32(self, __func__).Construct(initialCapacity, status);
}

void APS5_VABI _ZN6icu_689UVector32D0Ev_nid_postfix(void* self) {
    Vector32(self, __func__).Destroy();
    uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_689UVector32D1Ev_nid_postfix(void* self) {
    Vector32(self, __func__).Destroy();
}

void APS5_VABI _ZN6icu_689UVector32D2Ev_nid_postfix(void* self) {
    Vector32(self, __func__).Destroy();
}

void* APS5_VABI _ZN6icu_689UVector3216getStaticClassIDEv_nid_postfix() {
    return &classId;
}

void* APS5_VABI _ZNK6icu_689UVector3217getDynamicClassIDEv_nid_postfix(const void*) {
    return _ZN6icu_689UVector3216getStaticClassIDEv_nid_postfix();
}

void APS5_VABI _ZN6icu_689UVector325_initEiR10UErrorCode_nid_postfix(void* self, std::int32_t initialCapacity, std::int32_t* status) {
    Vector32(self, __func__).Init(initialCapacity, status);
}

void APS5_VABI _ZN6icu_689UVector326assignERKS0_R10UErrorCode_nid_postfix(void* self, const void* other, std::int32_t* status) {
    Vector32(self, __func__).Assign(Vector32(other, __func__), status);
}

std::int8_t APS5_VABI _ZN6icu_689UVector32eqERKS0__nid_postfix(void* self, const void* other) {
    return Vector32(self, __func__).Equals(Vector32(other, __func__));
}

std::int8_t APS5_VABI _ZNK6icu_689UVector326equalsERKS0__nid_postfix(const void* self, const void* other) {
    return Vector32(self, __func__).Equals(Vector32(other, __func__));
}

void APS5_VABI _ZN6icu_689UVector3212setElementAtEii_nid_postfix(void* self, std::int32_t value, std::int32_t index) {
    Vector32(self, __func__).Set(value, index);
}

void APS5_VABI _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(void* self, std::int32_t value, std::int32_t index, std::int32_t* status) {
    Vector32(self, __func__).Insert(value, index, status);
}

std::int32_t APS5_VABI _ZNK6icu_689UVector327indexOfEii_nid_postfix(const void* self, std::int32_t value, std::int32_t startIndex) {
    return Vector32(self, __func__).IndexOf(value, startIndex);
}

std::int8_t APS5_VABI _ZNK6icu_689UVector3211containsAllERKS0__nid_postfix(const void* self, const void* other) {
    return Vector32(self, __func__).ContainsAll(Vector32(other, __func__));
}

std::int8_t APS5_VABI _ZNK6icu_689UVector3212containsNoneERKS0__nid_postfix(const void* self, const void* other) {
    return Vector32(self, __func__).ContainsNone(Vector32(other, __func__));
}

std::int8_t APS5_VABI _ZN6icu_689UVector329removeAllERKS0__nid_postfix(void* self, const void* other) {
    return Vector32(self, __func__).RemoveAll(Vector32(other, __func__));
}

std::int8_t APS5_VABI _ZN6icu_689UVector329retainAllERKS0__nid_postfix(void* self, const void* other) {
    return Vector32(self, __func__).RetainAll(Vector32(other, __func__));
}

void APS5_VABI _ZN6icu_689UVector3215removeElementAtEi_nid_postfix(void* self, std::int32_t index) {
    Vector32(self, __func__).RemoveAt(index);
}

void APS5_VABI _ZN6icu_689UVector3217removeAllElementsEv_nid_postfix(void* self) {
    Vector32(self, __func__).Clear();
}

std::int8_t APS5_VABI _ZN6icu_689UVector3214expandCapacityEiR10UErrorCode_nid_postfix(void* self, std::int32_t minimumCapacity, std::int32_t* status) {
    return Vector32(self, __func__).ExpandCapacity(minimumCapacity, status);
}

void APS5_VABI _ZN6icu_689UVector327setSizeEi_nid_postfix(void* self, std::int32_t size) {
    Vector32(self, __func__).SetSize(size);
}

void APS5_VABI _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(void* self, std::int32_t limit) {
    Vector32(self, __func__).SetMaxCapacity(limit);
}

void APS5_VABI _ZN6icu_689UVector3212sortedInsertEiR10UErrorCode_nid_postfix(void* self, std::int32_t value, std::int32_t* status) {
    Vector32(self, __func__).SortedInsert(value, status);
}

}
