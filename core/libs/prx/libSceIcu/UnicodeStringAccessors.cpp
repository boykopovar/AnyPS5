// Derived from icu4c/source/common/unicode/unistr.h@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/unistr.h
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1998-2016, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/UnicodeStringAccessors.hpp"
#include "prx/libc/include/GuestWindow.hpp"
#include <cstddef>
#include <cstdint>

namespace {

constexpr std::size_t FlagsOffset = 8;
constexpr std::size_t StackBufferOffset = 10;
constexpr std::size_t LongLengthOffset = 12;
constexpr std::size_t CapacityOffset = 16;
constexpr std::size_t ArrayOffset = 24;
constexpr std::int32_t IsBogus = 1;
constexpr std::int32_t UsingStackBuffer = 2;
constexpr std::int32_t RefCounted = 4;
constexpr std::int32_t BufferIsReadonly = 8;
constexpr std::int32_t OpenGetBuffer = 16;
constexpr std::int32_t AllStorageFlags = 0x1f;
constexpr std::int32_t LengthShift = 5;
constexpr std::int32_t MaxShortLength = 0x3ff;
constexpr std::int32_t LengthIsLarge = 0xffe0;
constexpr char16_t InvalidUnit = 0xffff;

template<class TValue>
TValue Load(const void* object, std::size_t offset, const char* function) {
    TValue value;
    GuestCopyInOrThrow(&value, static_cast<const unsigned char*>(object) + offset, sizeof(value), function);
    return value;
}

template<class TValue>
void Store(void* object, std::size_t offset, TValue value, const char* function) {
    GuestCopyOutOrThrow(static_cast<unsigned char*>(object) + offset, &value, sizeof(value), function);
}

std::int16_t Flags(const void* self, const char* function) {
    return Load<std::int16_t>(self, FlagsOffset, function);
}

std::int32_t Length(const void* self, std::int16_t flags, const char* function) {
    return flags >= 0 ? flags >> LengthShift : Load<std::int32_t>(self, LongLengthOffset, function);
}

const char16_t* ArrayStart(const void* self, std::int16_t flags, const char* function) {
    if (flags & UsingStackBuffer) return reinterpret_cast<const char16_t*>(static_cast<const unsigned char*>(self) + StackBufferOffset);
    return Load<const char16_t*>(self, ArrayOffset, function);
}

}

extern "C" {

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString6lengthEv_nid_postfix(const void* self) {
    return Length(self, Flags(self, __func__), __func__);
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString14hasShortLengthEv_nid_postfix(const void* self) {
    return Flags(self, __func__) >= 0;
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString10isWritableEv_nid_postfix(const void* self) {
    return (Flags(self, __func__) & (OpenGetBuffer | IsBogus)) == 0;
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString16isBufferWritableEv_nid_postfix(const void* self) {
    const std::int16_t flags = Flags(self, __func__);
    if (flags & (OpenGetBuffer | IsBogus | BufferIsReadonly)) return 0;
    if ((flags & RefCounted) == 0) return 1;
    return Load<std::int32_t>(Load<const std::int32_t*>(self, ArrayOffset, __func__) - 1, 0, __func__) == 1;
}

char16_t APS5_VABI _ZNK6icu_6813UnicodeString8doCharAtEi_nid_postfix(const void* self, std::int32_t offset) {
    const std::int16_t flags = Flags(self, __func__);
    if (static_cast<std::uint32_t>(offset) >= static_cast<std::uint32_t>(Length(self, flags, __func__))) return InvalidUnit;
    return Load<char16_t>(ArrayStart(self, flags, __func__) + offset, 0, __func__);
}

char16_t* APS5_VABI _ZN6icu_6813UnicodeString13getArrayStartEv_nid_postfix(void* self) {
    return const_cast<char16_t*>(ArrayStart(self, Flags(self, __func__), __func__));
}

void APS5_VABI _ZN6icu_6813UnicodeString8setArrayEPDsii_nid_postfix(void* self, char16_t* array, std::int32_t length, std::int32_t capacity) {
    const std::int16_t storage = static_cast<std::int16_t>(Flags(self, __func__) & AllStorageFlags);
    const bool large = length > MaxShortLength;
    Store(self, FlagsOffset, static_cast<std::int16_t>(large ? storage | LengthIsLarge : storage | (length << LengthShift)), __func__);
    if (large) Store(self, LongLengthOffset, length, __func__);
    Store(self, ArrayOffset, array, __func__);
    Store(self, CapacityOffset, capacity, __func__);
}

}
