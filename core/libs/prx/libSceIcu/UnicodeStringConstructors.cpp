// Derived from icu4c/source/common/unicode/unistr.h and unistr.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/unistr.h
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unistr.cpp
//
// The upstream files' notices, verbatim (unicode/unistr.h):
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1998-2016, International Business Machines
//   Corporation and others.  All Rights Reserved.
// unistr.cpp:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2016, International Business Machines Corporation and
//   others. All Rights Reserved.

#include "prx/libSceIcu/UnicodeStringConstructors.hpp"
#include "prx/libc/include/GuestWindow.hpp"
#include <cstddef>
#include <cstdint>

namespace {

constexpr std::size_t FlagsOffset = 8;
constexpr std::size_t LongLengthOffset = 12;
constexpr std::size_t CapacityOffset = 16;
constexpr std::size_t ArrayOffset = 24;
constexpr std::int16_t IsBogus = 1;
constexpr std::int16_t ShortString = 2;
constexpr std::int32_t LengthShift = 5;
constexpr std::int32_t MaxShortLength = 0x3ff;
constexpr std::int32_t LengthIsLarge = 0xffe0;

template<class TValue>
void Store(void* object, std::size_t offset, TValue value, const char* function) {
    GuestCopyOutOrThrow(static_cast<unsigned char*>(object) + offset, &value, sizeof(value), function);
}

void ConstructEmpty(void* self, const char* function) {
    Store(self, FlagsOffset, ShortString, function);
}

void ConstructBogus(void* self, const char* function) {
    Store(self, FlagsOffset, IsBogus, function);
    Store<std::int32_t>(self, CapacityOffset, 0, function);
    Store<const std::uint16_t*>(self, ArrayOffset, nullptr, function);
}

std::int32_t TerminatedLength(const std::uint16_t* buffer, std::int32_t capacity, const char* function) {
    GuestSourceWindow<std::uint16_t> units(buffer, static_cast<std::size_t>(capacity), function);
    std::int32_t length = 0;
    while (length < capacity && units[static_cast<std::size_t>(length)] != 0) ++length;
    return length;
}

}

extern "C" {

void APS5_VABI _ZN6icu_6813UnicodeStringC1Ev_nid_postfix(void* self) {
    ConstructEmpty(self, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2EDn_nid_postfix(void* self, std::nullptr_t) {
    ConstructEmpty(self, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC1EDni_nid_postfix(void* self, std::nullptr_t, std::int32_t) {
    ConstructEmpty(self, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2EDni_nid_postfix(void* self, std::nullptr_t, std::int32_t) {
    ConstructEmpty(self, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC2EDnii_nid_postfix(void* self, std::nullptr_t, std::int32_t, std::int32_t) {
    ConstructEmpty(self, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeStringC1EPtii_nid_postfix(void* self, std::uint16_t* buffer, std::int32_t length, std::int32_t capacity) {
    if (!buffer) return ConstructEmpty(self, __func__);
    if (length < -1 || capacity < 0 || length > capacity) return ConstructBogus(self, __func__);
    if (length == -1) length = TerminatedLength(buffer, capacity, __func__);
    const bool large = length > MaxShortLength;
    Store(self, FlagsOffset, static_cast<std::int16_t>(large ? LengthIsLarge : length << LengthShift), __func__);
    if (large) Store(self, LongLengthOffset, length, __func__);
    Store(self, ArrayOffset, buffer, __func__);
    Store(self, CapacityOffset, capacity, __func__);
}

}
