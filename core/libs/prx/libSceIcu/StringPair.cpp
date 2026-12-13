// Derived from icu4c/source/common/serv.cpp and unistr.cpp@049e0d6a420629ac7db77256987d083a563287b5:
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/serv.cpp
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/unistr.cpp
//
// The upstream files' notices, verbatim (serv.cpp):
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2001-2014, International Business Machines Corporation.
//   All Rights Reserved.
// unistr.cpp:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2016, International Business Machines Corporation and
//   others. All Rights Reserved.

#include "prx/libSceIcu/StringPair.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/Normalizer2Guest.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/unistr.h"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using Slot = const void*;

constexpr std::int16_t IsBogus = 1;
constexpr std::int16_t UsingStackBuffer = 2;
constexpr std::int16_t RefCounted = 4;
constexpr std::int16_t OpenGetBuffer = 16;
constexpr int LengthShift = 5;
constexpr std::int32_t MaxShortLength = 0x3ff;
constexpr std::int16_t LengthIsLarge = static_cast<std::int16_t>(0xffe0);
constexpr std::int32_t StackCapacity = 27;
constexpr std::int32_t MaxCapacity = 0x7ffffff5;

constexpr std::size_t FlagsOffset = 8;
constexpr std::size_t StackOffset = 10;
constexpr std::size_t LongLengthOffset = 12;
constexpr std::size_t CapacityOffset = 16;
constexpr std::size_t ArrayOffset = 24;

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() noexcept { errno = saved; }
};

struct GuestUnicodeString {
    alignas(8) unsigned char raw[64]{};
};

struct GuestStringPair {
    GuestUnicodeString displayName;
    GuestUnicodeString id;
};

static_assert(sizeof(GuestUnicodeString) == 64);
static_assert(sizeof(GuestStringPair) == 128);
static_assert(offsetof(GuestStringPair, id) == 64);

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

template <typename T>
T Load(const void* address, const char* caller) {
    T value{};
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, sizeof(value)) || !GuestCopyIn_nid_no_patch(&value, address, sizeof(value))) {
        throw std::invalid_argument(std::string(caller) + ": unreadable guest memory");
    }
    return value;
}

template <typename T>
void Store(void* address, const T& value, const char* caller) {
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, sizeof(value)) || !GuestCopyOut_nid_no_patch(address, &value, sizeof(value))) {
        throw std::invalid_argument(std::string(caller) + ": unwritable guest memory");
    }
}

template <typename T>
std::vector<T> LoadArray(const T* address, std::size_t count, const char* caller) {
    std::vector<T> result(count);
    if (count == 0) return result;
    if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
        throw std::invalid_argument(std::string(caller) + ": array size overflow");
    }
    const std::size_t bytes = count * sizeof(T);
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, bytes) || !GuestCopyIn_nid_no_patch(result.data(), address, bytes)) {
        throw std::invalid_argument(std::string(caller) + ": unreadable guest array");
    }
    return result;
}

template <typename T>
void StoreArray(T* address, const T* values, std::size_t count, const char* caller) {
    if (count == 0) return;
    if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
        throw std::invalid_argument(std::string(caller) + ": array size overflow");
    }
    const std::size_t bytes = count * sizeof(T);
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, bytes) || !GuestCopyOut_nid_no_patch(address, values, bytes)) {
        throw std::invalid_argument(std::string(caller) + ": unwritable guest array");
    }
}

template <typename T>
T Field(const GuestUnicodeString& str, std::size_t offset) {
    T value{};
    std::memcpy(&value, str.raw + offset, sizeof(value));
    return value;
}

template <typename T>
void SetField(GuestUnicodeString& str, std::size_t offset, T value) {
    std::memcpy(str.raw + offset, &value, sizeof(value));
}

void ReleaseGuestUnicodeString(GuestUnicodeString& str, const char* caller) {
    const auto flags = Field<std::int16_t>(str, FlagsOffset);
    if (!(flags & RefCounted)) return;
    auto* array = Field<char16_t*>(str, ArrayOffset);
    if (!array) return;
    auto* refCount = reinterpret_cast<std::int32_t*>(array) - 1;
    const auto refs = Load<std::int32_t>(refCount, caller) - 1;
    Store(refCount, refs, caller);
    if (refs == 0) uprv_free_nid_postfix(refCount);
}

void APS5_VABI GuestStringCompleteDestructor(void* self) {
    if (!self) return;
    auto str = Load<GuestUnicodeString>(self, __func__);
    ReleaseGuestUnicodeString(str, __func__);
    SetField<std::int16_t>(str, FlagsOffset, UsingStackBuffer);
    SetField<char16_t*>(str, ArrayOffset, nullptr);
    SetField<std::int32_t>(str, CapacityOffset, 0);
    Store(self, str, __func__);
}

void APS5_VABI GuestStringDeletingDestructor(void* self) {
    if (!self) return;
    GuestStringCompleteDestructor(self);
    uprv_free_nid_postfix(self);
}

const Slot* UnicodeStringVtable() {
    static const struct {
        std::ptrdiff_t offsetToTop;
        const void* typeInfo;
        Slot slots[3];
    } table{0, nullptr,
            {reinterpret_cast<Slot>(&GuestStringCompleteDestructor),
             reinterpret_cast<Slot>(&GuestStringDeletingDestructor),
             reinterpret_cast<Slot>(&_ZNK6icu_6813UnicodeString17getDynamicClassIDEv_nid_postfix)}};
    return table.slots;
}

bool AssignGuestUnicodeString(void* address, const icu::UnicodeString& source, const char* caller) {
    GuestUnicodeString str{};
    SetField<Slot>(str, 0, UnicodeStringVtable());
    if (source.isBogus()) {
        SetField<std::int16_t>(str, FlagsOffset, IsBogus);
        Store(address, str, caller);
        return true;
    }
    const std::int32_t length = source.length();
    if (length == 0) {
        SetField<std::int16_t>(str, FlagsOffset, UsingStackBuffer);
        Store(address, str, caller);
        return true;
    }
    const char16_t* units = source.getBuffer();
    if (length <= StackCapacity) {
        SetField<std::int16_t>(str, FlagsOffset, static_cast<std::int16_t>(UsingStackBuffer | (length << LengthShift)));
        std::memcpy(str.raw + StackOffset, units, static_cast<std::size_t>(length) * sizeof(char16_t));
        Store(address, str, caller);
        return true;
    }
    if (length > MaxCapacity) {
        SetField<std::int16_t>(str, FlagsOffset, IsBogus);
        Store(address, str, caller);
        return false;
    }
    std::size_t bytes = sizeof(std::int32_t) + (static_cast<std::size_t>(length) + 1) * sizeof(char16_t);
    bytes = (bytes + 15) & ~std::size_t{15};
    auto* memory = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(bytes));
    if (!memory) {
        SetField<std::int16_t>(str, FlagsOffset, IsBogus);
        Store(address, str, caller);
        return false;
    }
    Store(memory, std::int32_t{1}, caller);
    auto* array = reinterpret_cast<char16_t*>(memory + 1);
    StoreArray(array, units, static_cast<std::size_t>(length), caller);
    const char16_t nul = u'\0';
    Store(array + length, nul, caller);
    const auto capacity = static_cast<std::int32_t>((bytes - sizeof(std::int32_t)) / sizeof(char16_t));
    if (length <= MaxShortLength) {
        SetField<std::int16_t>(str, FlagsOffset, static_cast<std::int16_t>(RefCounted | (length << LengthShift)));
    } else {
        SetField<std::int16_t>(str, FlagsOffset, static_cast<std::int16_t>(RefCounted | LengthIsLarge));
        SetField<std::int32_t>(str, LongLengthOffset, length);
    }
    SetField<std::int32_t>(str, CapacityOffset, capacity);
    SetField<char16_t*>(str, ArrayOffset, array);
    Store(address, str, caller);
    return true;
}

icu::UnicodeString ReadGuestString(const void* address, const char* caller) {
    const auto raw = Load<GuestUnicodeString>(address, caller);
    const auto flags = Field<std::int16_t>(raw, FlagsOffset);
    icu::UnicodeString result;
    if (flags & OpenGetBuffer) return result;
    if (flags & IsBogus) {
        result.setToBogus();
        return result;
    }
    const std::int32_t length = flags >= 0 ? (flags >> LengthShift) : Field<std::int32_t>(raw, LongLengthOffset);
    if (length < 0) throw std::invalid_argument(std::string(caller) + ": negative UnicodeString length");
    if (length == 0) return result;
    if (flags & UsingStackBuffer) {
        if (length > StackCapacity) throw std::invalid_argument(std::string(caller) + ": invalid stack UnicodeString length");
        char16_t chars[StackCapacity];
        std::memcpy(chars, raw.raw + StackOffset, static_cast<std::size_t>(length) * sizeof(char16_t));
        result.setTo(chars, length);
        return result;
    }
    const auto* array = Field<const char16_t*>(raw, ArrayOffset);
    if (!array) throw std::invalid_argument(std::string(caller) + ": null UnicodeString buffer");
    const std::vector<char16_t> units = LoadArray(array, static_cast<std::size_t>(length), caller);
    result.setTo(units.data(), length);
    return result;
}

void* DisplayField(void* self) {
    return static_cast<char*>(self) + offsetof(GuestStringPair, displayName);
}

void* IdField(void* self) {
    return static_cast<char*>(self) + offsetof(GuestStringPair, id);
}

void ConstructImpl(void* self, const void* displayName, const void* id, const char* caller) {
    if (!self) throw std::invalid_argument(std::string(caller) + ": null StringPair");
    if (!displayName || !id) throw std::invalid_argument(std::string(caller) + ": null string argument");
    const icu::UnicodeString hostDisplay = ReadGuestString(displayName, caller);
    const icu::UnicodeString hostId = ReadGuestString(id, caller);
    AssignGuestUnicodeString(DisplayField(self), hostDisplay, caller);
    AssignGuestUnicodeString(IdField(self), hostId, caller);
}

std::int8_t IsBogusImpl(const void* self, const char* caller) {
    if (!self) throw std::invalid_argument(std::string(caller) + ": null StringPair");
    const auto pair = Load<GuestStringPair>(self, caller);
    const auto dFlags = Field<std::int16_t>(pair.displayName, FlagsOffset);
    const auto iFlags = Field<std::int16_t>(pair.id, FlagsOffset);
    return static_cast<std::int8_t>(((dFlags & IsBogus) != 0 || (iFlags & IsBogus) != 0) ? 1 : 0);
}

void* CreateImpl(const void* displayName, const void* id, std::int32_t* error, const char* caller) {
    return Icu::Normalizer2Guest::WithStatus<void*>(error, caller, [&](UErrorCode& status) -> void* {
        if (U_FAILURE(status)) return nullptr;
        if (!displayName || !id) throw std::invalid_argument(std::string(caller) + ": null string argument");
        const icu::UnicodeString hostDisplay = ReadGuestString(displayName, caller);
        const icu::UnicodeString hostId = ReadGuestString(id, caller);
        void* allocated = uprv_malloc_nid_postfix(sizeof(GuestStringPair));
        if (!allocated) {
            status = U_MEMORY_ALLOCATION_ERROR;
            return nullptr;
        }
        const bool okDisplay = AssignGuestUnicodeString(DisplayField(allocated), hostDisplay, caller);
        const bool okId = AssignGuestUnicodeString(IdField(allocated), hostId, caller);
        if (!okDisplay || !okId || IsBogusImpl(allocated, caller)) {
            GuestStringCompleteDestructor(DisplayField(allocated));
            GuestStringCompleteDestructor(IdField(allocated));
            uprv_free_nid_postfix(allocated);
            status = U_MEMORY_ALLOCATION_ERROR;
            return nullptr;
        }
        return allocated;
    });
}

}

extern "C" {

void* APS5_VABI _ZN6icu_6810StringPair6createERKNS_13UnicodeStringES3_R10UErrorCode_nid_postfix(
    const void* displayName, const void* id, std::int32_t* error) {
    return CreateImpl(displayName, id, error, __func__);
}

void APS5_VABI _ZN6icu_6810StringPairC2ERKNS_13UnicodeStringES3__nid_postfix(
    void* self, const void* displayName, const void* id) {
    ConstructImpl(self, displayName, id, __func__);
}

void APS5_VABI _ZN6icu_6810StringPairC1ERKNS_13UnicodeStringES3__nid_postfix(
    void* self, const void* displayName, const void* id) {
    ConstructImpl(self, displayName, id, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_6810StringPair7isBogusEv_nid_postfix(const void* self) {
    return IsBogusImpl(self, __func__);
}

}
