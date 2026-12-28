// Derived from icu4c/source/common/uvectr32.cpp and uvectr32.h@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uvectr32.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uvectr32.h
//
// The upstream uvectr32.cpp notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2015, International Business Machines Corporation and
//   others. All Rights Reserved.
//
// The upstream uvectr32.h notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2011, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/UVector32.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cerrno>
#include <limits>
#include <optional>
#include <type_traits>
#include <vector>

namespace {

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocation = 7;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t DefaultCapacity = 8;
constexpr std::int32_t Largest = std::numeric_limits<std::int32_t>::max();
constexpr std::int32_t LargestCapacity = Largest / 4;

char classId;

struct Table {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    const void* slots[3];
};

const Table& VectorTable() {
    static const Table table{0, nullptr,
                             {reinterpret_cast<const void*>(&_ZN6icu_689UVector32D1Ev_nid_postfix), reinterpret_cast<const void*>(&_ZN6icu_689UVector32D0Ev_nid_postfix),
                              reinterpret_cast<const void*>(&_ZNK6icu_689UVector3217getDynamicClassIDEv_nid_postfix)}};
    return table;
}

void Read(void* destination, const void* source, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!copied) NotImplemented_nid_no_patch(caller);
}

void Write(void* destination, const void* source, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!copied) NotImplemented_nid_no_patch(caller);
}

std::size_t Bytes(std::int32_t elements) {
    return static_cast<std::size_t>(elements) * sizeof(std::int32_t);
}

class Vector {
public:
    Vector(const Icu::UVector32* object, const char* function) : caller(function) { Read(&fields, object, sizeof(fields), caller); }

    void Store(Icu::UVector32* object) const { Write(object, &fields, sizeof(fields), caller); }

    std::int32_t Count() const { return fields.count; }

    std::int32_t At(std::int32_t index) const {
        std::int32_t element = 0;
        Read(&element, fields.elements + index, sizeof(element), caller);
        return element;
    }

    void Set(std::int32_t index, std::int32_t element) const { Write(fields.elements + index, &element, sizeof(element), caller); }

    std::int32_t IndexOf(std::int32_t element, std::int32_t index = 0) const {
        for (; index < fields.count; ++index) {
            if (At(index) == element) return index;
        }
        return -1;
    }

    bool Equals(const Vector& other) const {
        if (fields.count != other.fields.count) return false;
        for (std::int32_t index = 0; index < fields.count; ++index) {
            if (At(index) != other.At(index)) return false;
        }
        return true;
    }

    bool HoldsEvery(const Vector& other, bool present) const {
        for (std::int32_t index = 0; index < other.fields.count; ++index) {
            if ((IndexOf(other.At(index)) >= 0) != present) return false;
        }
        return true;
    }

    void Allocate(std::int32_t capacity, std::int32_t* status) {
        if (capacity < 1) capacity = DefaultCapacity;
        if (fields.maxCapacity > 0 && fields.maxCapacity < capacity) capacity = fields.maxCapacity;
        if (capacity > LargestCapacity) capacity = std::min(DefaultCapacity, fields.maxCapacity);
        fields.elements = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(static_cast<std::int64_t>(capacity)) * sizeof(std::int32_t)));
        if (fields.elements) fields.capacity = capacity;
        else Report(MemoryAllocation, status);
    }

    bool Ensure(std::int32_t minimum, std::int32_t* status) { return (minimum >= 0 && fields.capacity >= minimum) || Expand(minimum, status); }

    bool Expand(std::int32_t minimum, std::int32_t* status) {
        std::int32_t current = 0;
        if (status) Read(&current, status, sizeof(current), caller);
        else NotImplemented_nid_no_patch(caller);
        const auto error = Grow(current, minimum);
        if (error > 0 && current <= 0) Report(error, status);
        return error <= 0;
    }

    void Resize(std::int32_t size) {
        if (size < 0) return;
        if (size > fields.count) {
            if ((fields.capacity < size) && Grow(0, size) > 0) return;
            for (auto index = fields.count; index < size; ++index) Set(index, 0);
        }
        fields.count = size;
    }

    void Limit(std::int32_t limit) {
        limit = std::max(limit, 0);
        if (limit > LargestCapacity) return;
        fields.maxCapacity = limit;
        if (fields.capacity <= limit || limit == 0) return;
        auto* elements = static_cast<std::int32_t*>(uprv_realloc_nid_postfix(fields.elements, Bytes(limit)));
        if (!elements) return;
        fields.elements = elements;
        fields.capacity = limit;
        fields.count = std::min(fields.count, limit);
    }

    void Insert(std::int32_t index, std::int32_t element) {
        std::vector<std::int32_t> moved(static_cast<std::size_t>(std::max(fields.count - index, 0)) + 1, element);
        if (moved.size() > 1) Read(moved.data() + 1, fields.elements + index, (moved.size() - 1) * sizeof(element), caller);
        Write(fields.elements + index, moved.data(), moved.size() * sizeof(element), caller);
        ++fields.count;
    }

    void Remove(std::int32_t index) {
        if (index < 0) return;
        if (index < fields.count - 1) {
            std::vector<std::int32_t> moved(static_cast<std::size_t>(fields.count - 1 - index));
            Read(moved.data(), fields.elements + index + 1, moved.size() * sizeof(std::int32_t), caller);
            Write(fields.elements + index, moved.data(), moved.size() * sizeof(std::int32_t), caller);
        }
        --fields.count;
    }

    void Clear() { fields.count = 0; }

    void Release() {
        uprv_free_nid_postfix(fields.elements);
        fields.elements = nullptr;
    }

private:
    void Report(std::int32_t error, std::int32_t* status) const { Write(status, &error, sizeof(error), caller); }

    std::int32_t Grow(std::int32_t status, std::int32_t minimum) {
        if (status > 0) return status;
        if (minimum < 0) return IllegalArgument;
        if (fields.capacity >= minimum) return 0;
        if (fields.maxCapacity > 0 && minimum > fields.maxCapacity) return BufferOverflow;
        if (fields.capacity > (Largest - 1) / 2) return IllegalArgument;
        auto capacity = std::max(fields.capacity * 2, minimum);
        if (fields.maxCapacity > 0) capacity = std::min(capacity, fields.maxCapacity);
        if (capacity > LargestCapacity) return IllegalArgument;
        auto* elements = static_cast<std::int32_t*>(uprv_realloc_nid_postfix(fields.elements, Bytes(capacity)));
        if (!elements) return MemoryAllocation;
        fields.elements = elements;
        fields.capacity = capacity;
        return 0;
    }

    Icu::UVector32 fields{};
    const char* caller;
};

template <typename Change>
auto Update(Icu::UVector32* self, const char* caller, Change change) {
    Vector vector(self, caller);
    if constexpr (std::is_void_v<decltype(change(vector))>) {
        change(vector);
        vector.Store(self);
    } else {
        const auto result = change(vector);
        vector.Store(self);
        return result;
    }
}

class Other {
public:
    Other(const Icu::UVector32* self, const Vector& vector, const Icu::UVector32* other, const char* caller) {
        if (other != self) separate.emplace(other, caller);
        view = separate ? &*separate : &vector;
    }

    const Vector& operator*() const { return *view; }

private:
    std::optional<Vector> separate;
    const Vector* view;
};

void Construct(Icu::UVector32* self, std::int32_t capacity, std::int32_t* status, const char* caller) {
    const Icu::UVector32 empty{VectorTable().slots, 0, 0, 0, nullptr};
    Write(self, &empty, sizeof(empty), caller);
    Update(self, caller, [&](Vector& vector) { vector.Allocate(capacity, status); });
}

void Destroy(Icu::UVector32* self, const char* caller) {
    Update(self, caller, [](Vector& vector) { vector.Release(); });
}

bool Same(const Icu::UVector32* self, const Icu::UVector32* other, const char* caller) {
    return Vector(self, caller).Equals(Vector(other, caller));
}

}

extern "C" {

void APS5_VABI _ZN6icu_689UVector32C1ER10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t* status) {
    Construct(self, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_689UVector32C2ER10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t* status) {
    Construct(self, DefaultCapacity, status, __func__);
}

void APS5_VABI _ZN6icu_689UVector32C1EiR10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t capacity, std::int32_t* status) {
    Construct(self, capacity, status, __func__);
}

void APS5_VABI _ZN6icu_689UVector32C2EiR10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t capacity, std::int32_t* status) {
    Construct(self, capacity, status, __func__);
}

void APS5_VABI _ZN6icu_689UVector325_initEiR10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t capacity, std::int32_t* status) {
    Update(self, __func__, [&](Vector& vector) { vector.Allocate(capacity, status); });
}

void APS5_VABI _ZN6icu_689UVector32D0Ev_nid_postfix(Icu::UVector32* self) {
    Destroy(self, __func__);
    uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_689UVector32D1Ev_nid_postfix(Icu::UVector32* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_689UVector32D2Ev_nid_postfix(Icu::UVector32* self) {
    Destroy(self, __func__);
}

const void* APS5_VABI _ZN6icu_689UVector3216getStaticClassIDEv_nid_postfix() {
    return &classId;
}

const void* APS5_VABI _ZNK6icu_689UVector3217getDynamicClassIDEv_nid_postfix(const Icu::UVector32*) {
    return &classId;
}

void APS5_VABI _ZN6icu_689UVector326assignERKS0_R10UErrorCode_nid_postfix(Icu::UVector32* self, const Icu::UVector32* other, std::int32_t* status) {
    const char* caller = __func__;
    Update(self, caller, [&](Vector& vector) {
        const Other source(self, vector, other, caller);
        const auto count = (*source).Count();
        if (!vector.Ensure(count, status)) return;
        vector.Resize(count);
        for (std::int32_t index = 0; index < count; ++index) vector.Set(index, (*source).At(index));
    });
}

std::int8_t APS5_VABI _ZN6icu_689UVector32eqERKS0__nid_postfix(Icu::UVector32* self, const Icu::UVector32* other) {
    return Same(self, other, __func__) ? 1 : 0;
}

std::int8_t APS5_VABI _ZN6icu_689UVector32neERKS0__nid_postfix(Icu::UVector32* self, const Icu::UVector32* other) {
    return Same(self, other, __func__) ? 0 : 1;
}

std::int8_t APS5_VABI _ZNK6icu_689UVector326equalsERKS0__nid_postfix(const Icu::UVector32* self, const Icu::UVector32* other) {
    return Same(self, other, __func__) ? 1 : 0;
}

void APS5_VABI _ZN6icu_689UVector3212setElementAtEii_nid_postfix(Icu::UVector32* self, std::int32_t element, std::int32_t index) {
    const Vector vector(self, __func__);
    if (index >= 0 && index < vector.Count()) vector.Set(index, element);
}

void APS5_VABI _ZN6icu_689UVector3215insertElementAtEiiR10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t element, std::int32_t index, std::int32_t* status) {
    Update(self, __func__, [&](Vector& vector) {
        if (index >= 0 && index <= vector.Count() && vector.Ensure(vector.Count() + 1, status)) vector.Insert(index, element);
    });
}

void APS5_VABI _ZN6icu_689UVector3212sortedInsertEiR10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t element, std::int32_t* status) {
    Update(self, __func__, [&](Vector& vector) {
        std::int32_t low = 0;
        auto high = vector.Count();
        while (low != high) {
            const auto middle = (low + high) / 2;
            if (vector.At(middle) > element) high = middle;
            else low = middle + 1;
        }
        if (vector.Ensure(vector.Count() + 1, status)) vector.Insert(low, element);
    });
}

std::int32_t APS5_VABI _ZN6icu_689UVector324pushEiR10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t element, std::int32_t* status) {
    Update(self, __func__, [&](Vector& vector) {
        if (vector.Ensure(vector.Count() + 1, status)) vector.Insert(vector.Count(), element);
    });
    return element;
}

void APS5_VABI _ZN6icu_689UVector3215removeElementAtEi_nid_postfix(Icu::UVector32* self, std::int32_t index) {
    Update(self, __func__, [&](Vector& vector) { vector.Remove(index); });
}

void APS5_VABI _ZN6icu_689UVector3217removeAllElementsEv_nid_postfix(Icu::UVector32* self) {
    Update(self, __func__, [](Vector& vector) { vector.Clear(); });
}

std::int8_t APS5_VABI _ZN6icu_689UVector329removeAllERKS0__nid_postfix(Icu::UVector32* self, const Icu::UVector32* other) {
    const char* caller = __func__;
    return Update(self, caller, [&](Vector& vector) {
        const Other source(self, vector, other, caller);
        bool changed = false;
        for (std::int32_t index = 0; index < (*source).Count(); ++index) {
            const auto found = vector.IndexOf((*source).At(index));
            if (found < 0) continue;
            vector.Remove(found);
            changed = true;
        }
        return changed;
    }) ? 1 : 0;
}

std::int8_t APS5_VABI _ZN6icu_689UVector329retainAllERKS0__nid_postfix(Icu::UVector32* self, const Icu::UVector32* other) {
    const char* caller = __func__;
    return Update(self, caller, [&](Vector& vector) {
        const Other source(self, vector, other, caller);
        bool changed = false;
        for (auto index = vector.Count() - 1; index >= 0; --index) {
            if ((*source).IndexOf(vector.At(index)) >= 0) continue;
            vector.Remove(index);
            changed = true;
        }
        return changed;
    }) ? 1 : 0;
}

std::int8_t APS5_VABI _ZNK6icu_689UVector3211containsAllERKS0__nid_postfix(const Icu::UVector32* self, const Icu::UVector32* other) {
    return Vector(self, __func__).HoldsEvery(Vector(other, __func__), true) ? 1 : 0;
}

std::int8_t APS5_VABI _ZNK6icu_689UVector3212containsNoneERKS0__nid_postfix(const Icu::UVector32* self, const Icu::UVector32* other) {
    return Vector(self, __func__).HoldsEvery(Vector(other, __func__), false) ? 1 : 0;
}

std::int32_t APS5_VABI _ZNK6icu_689UVector327indexOfEii_nid_postfix(const Icu::UVector32* self, std::int32_t element, std::int32_t start) {
    return Vector(self, __func__).IndexOf(element, start);
}

std::int32_t APS5_VABI _ZNK6icu_689UVector3212lastElementiEv_nid_postfix(const Icu::UVector32* self) {
    const Vector vector(self, __func__);
    return vector.Count() > 0 ? vector.At(vector.Count() - 1) : 0;
}

std::int32_t APS5_VABI _ZNK6icu_689UVector324sizeEv_nid_postfix(const Icu::UVector32* self) {
    return Vector(self, __func__).Count();
}

std::int8_t APS5_VABI _ZNK6icu_689UVector325emptyEv_nid_postfix(const Icu::UVector32* self) {
    return Vector(self, __func__).Count() == 0 ? 1 : 0;
}

std::int8_t APS5_VABI _ZN6icu_689UVector3214ensureCapacityEiR10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t minimum, std::int32_t* status) {
    return Update(self, __func__, [&](Vector& vector) { return vector.Ensure(minimum, status); }) ? 1 : 0;
}

std::int8_t APS5_VABI _ZN6icu_689UVector3214expandCapacityEiR10UErrorCode_nid_postfix(Icu::UVector32* self, std::int32_t minimum, std::int32_t* status) {
    return Update(self, __func__, [&](Vector& vector) { return vector.Expand(minimum, status); }) ? 1 : 0;
}

void APS5_VABI _ZN6icu_689UVector3214setMaxCapacityEi_nid_postfix(Icu::UVector32* self, std::int32_t limit) {
    Update(self, __func__, [&](Vector& vector) { vector.Limit(limit); });
}

void APS5_VABI _ZN6icu_689UVector327setSizeEi_nid_postfix(Icu::UVector32* self, std::int32_t size) {
    Update(self, __func__, [&](Vector& vector) { vector.Resize(size); });
}

}
