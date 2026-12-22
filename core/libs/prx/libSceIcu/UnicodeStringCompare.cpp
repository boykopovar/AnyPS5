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

#include "prx/libSceIcu/UnicodeStringCompare.hpp"
#include "prx/libSceIcu/GuestUnicodeString.hpp"
#include "prx/libc/include/GuestWindow.hpp"
#include "unicode/unistr.h"
#include <cstddef>
#include <cstdint>
#include <string>

namespace {

icu::UnicodeString Read(const void* object, const char* function) {
    icu::UnicodeString string;
    Icu::ReadGuestUnicodeString_nid_no_patch(string, object, function);
    return string;
}

std::u16string Units(const char16_t* source, std::int32_t length, const char* function) {
    const std::size_t limit = length < 0 ? SIZE_MAX / sizeof(char16_t) : static_cast<std::size_t>(length);
    GuestSourceWindow<char16_t> window(source, limit, function);
    std::u16string units;
    while (units.size() < limit) {
        const char16_t unit = window[units.size()];
        if (length < 0 && unit == 0) break;
        units.push_back(unit);
    }
    return units;
}

std::int8_t CaseCompare(const void* self, std::int32_t start, std::int32_t length, const char16_t* text, std::int32_t textStart,
                        std::int32_t textLength, std::uint32_t options, const char* function) {
    const icu::UnicodeString string = Read(self, function);
    if (string.isBogus()) return -1;
    const std::u16string units = text ? Units(text + textStart, textLength, function) : std::u16string();
    return string.caseCompare(start, length, units.data(), 0, static_cast<std::int32_t>(units.size()), options);
}

}

extern "C" {

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeStringneERKS0__nid_postfix(const void* self, const void* text) {
    return Read(self, __func__) != Read(text, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString7compareEiiRKS0__nid_postfix(const void* self, std::int32_t start, std::int32_t length, const void* text) {
    return Read(self, __func__).compare(start, length, Read(text, __func__));
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString7compareEiiRKS0_ii_nid_postfix(const void* self, std::int32_t start, std::int32_t length, const void* text, std::int32_t textStart,
                                                                       std::int32_t textLength) {
    return Read(self, __func__).compare(start, length, Read(text, __func__), textStart, textLength);
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString8endsWithERKS0__nid_postfix(const void* self, const void* text) {
    return Read(self, __func__).endsWith(Read(text, __func__));
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString8endsWithEPKDsii_nid_postfix(const void* self, const char16_t* text, std::int32_t textStart, std::int32_t textLength) {
    const icu::UnicodeString string = Read(self, __func__);
    if (!text && textLength >= 0) return !string.isBogus() && textLength == 0;
    const std::u16string units = Units(text + textStart, textLength, __func__);
    return string.endsWith(units.data(), static_cast<std::int32_t>(units.size()));
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString11caseCompareEiiPKDsiij_nid_postfix(const void* self, std::int32_t start, std::int32_t length, const char16_t* text,
                                                                            std::int32_t textStart, std::int32_t textLength, std::uint32_t options) {
    return CaseCompare(self, start, length, text, textStart, textLength, options, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString13doCaseCompareEiiPKDsiij_nid_postfix(const void* self, std::int32_t start, std::int32_t length, const char16_t* text,
                                                                              std::int32_t textStart, std::int32_t textLength, std::uint32_t options) {
    return CaseCompare(self, start, length, text, textStart, textLength, options, __func__);
}

}
