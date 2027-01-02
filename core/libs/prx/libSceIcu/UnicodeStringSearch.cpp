// © 2016 and later: Unicode, Inc. and others.
// License & terms of use: http://www.unicode.org/copyright.html
/*
******************************************************************************
* Copyright (C) 1999-2016, International Business Machines Corporation and
* others. All Rights Reserved.
******************************************************************************
*/
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unistr.cpp

#include "prx/libSceIcu/UnicodeStringSearch.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libc/include/General.hpp"
#include "patternprops.h"
#include "prx/libSceIcu/GuestUnicodeString.hpp"
#include "prx/libSceIcu/Utf16Search.hpp"
#include <algorithm>
#include <cstdint>

namespace {

icu::UnicodeString Read(const Icu::UnicodeString* object, const char* caller) {
    icu::UnicodeString result;
    Icu::ReadGuestUnicodeString_nid_no_patch(result, object, caller);
    return result;
}

}

extern "C" {

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString11lastIndexOfEDs_nid_postfix(const Icu::UnicodeString* self, char16_t unit) {
    return Read(self, __func__).lastIndexOf(unit);
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString11lastIndexOfEi_nid_postfix(const Icu::UnicodeString* self, std::int32_t codePoint) {
    return Read(self, __func__).lastIndexOf(static_cast<UChar32>(codePoint));
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString11lastIndexOfEiii_nid_postfix(const Icu::UnicodeString* self, std::int32_t codePoint,
                                                                               std::int32_t start, std::int32_t length) {
    return Read(self, __func__).lastIndexOf(static_cast<UChar32>(codePoint), start, length);
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString11lastIndexOfEPKDsii_nid_postfix(const Icu::UnicodeString* self,
                                                                                  const char16_t* source,
                                                                                  std::int32_t sourceLength, std::int32_t start) {
    const auto text = Read(self, __func__);
    if (text.isBogus() || !source || sourceLength == 0) return -1;
    if (sourceLength < 0 && Icu::GuestUnitReader(source, __func__)[0] == 0) return -1;
    start = std::clamp(start, std::int32_t{0}, text.length());
    if (sourceLength < -1) return start;
    const char16_t* array = text.getBuffer();
    const char16_t* match = u_strFindLast_nid_postfix(array + start, text.length() - start, source, sourceLength);
    return match ? static_cast<std::int32_t>(match - array) : -1;
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString11lastIndexOfERKS0__nid_postfix(const Icu::UnicodeString* self,
                                                                                 const Icu::UnicodeString* source) {
    return Read(self, __func__).lastIndexOf(Read(source, __func__));
}

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString11lastIndexOfERKS0_ii_nid_postfix(const Icu::UnicodeString* self,
                                                                                   const Icu::UnicodeString* source,
                                                                                   std::int32_t start, std::int32_t length) {
    return Read(self, __func__).lastIndexOf(Read(source, __func__), start, length);
}

std::int8_t APS5_VABI _ZN6icu_6812PatternProps8isSyntaxEi_nid_postfix(std::int32_t point) {
    return icu::PatternProps::isSyntax(point);
}

std::int8_t APS5_VABI _ZN6icu_6812PatternProps12isWhiteSpaceEi_nid_postfix(std::int32_t point) {
    return icu::PatternProps::isWhiteSpace(point);
}

std::int8_t APS5_VABI _ZN6icu_6812PatternProps20isSyntaxOrWhiteSpaceEi_nid_postfix(std::int32_t point) {
    return icu::PatternProps::isSyntaxOrWhiteSpace(point);
}

const char16_t* APS5_VABI _ZN6icu_6812PatternProps14skipWhiteSpaceEPKDsi_nid_postfix(const char16_t* text, std::int32_t length) {
    if (length <= 0) return text;
    Icu::GuestUnitReader units(text, __func__);
    std::int32_t index = 0;
    while (index < length && icu::PatternProps::isWhiteSpace(units[index])) ++index;
    return text + index;
}

const char16_t* APS5_VABI _ZN6icu_6812PatternProps14skipIdentifierEPKDsi_nid_postfix(const char16_t* text, std::int32_t length) {
    if (length <= 0) return text;
    Icu::GuestUnitReader units(text, __func__);
    std::int32_t index = 0;
    while (index < length && !icu::PatternProps::isSyntaxOrWhiteSpace(units[index])) ++index;
    return text + index;
}

std::int8_t APS5_VABI _ZN6icu_6812PatternProps12isIdentifierEPKDsi_nid_postfix(const char16_t* text, std::int32_t length) {
    return length > 0 && _ZN6icu_6812PatternProps14skipIdentifierEPKDsi_nid_postfix(text, length) == text + length;
}

const char16_t* APS5_VABI _ZN6icu_6812PatternProps14trimWhiteSpaceEPKDsRi_nid_postfix(const char16_t* text, std::int32_t* length) {
    std::int32_t limit = 0;
    if (!GuestCopyIn_nid_no_patch(&limit, length, sizeof(limit))) GuestFault_nid_no_patch(__func__);
    if (limit <= 0) return text;
    Icu::GuestUnitReader units(text, __func__);
    std::int32_t first = 0;
    while (first < limit && icu::PatternProps::isWhiteSpace(units[first])) ++first;
    const auto end = limit;
    while (limit > first && icu::PatternProps::isWhiteSpace(units[limit - 1])) --limit;
    if (first == 0 && limit == end) return text;
    const auto size = limit - first;
    if (!GuestCopyOut_nid_no_patch(length, &size, sizeof(size))) GuestFault_nid_no_patch(__func__);
    return text + first;
}

std::int32_t APS5_VABI _ZN6icu_6812PatternProps14skipWhiteSpaceERKNS_13UnicodeStringEi_nid_postfix(const void* text, std::int32_t start) {
    icu::UnicodeString value;
    Icu::ReadGuestUnicodeString_nid_no_patch(value, text, __func__);
    return icu::PatternProps::skipWhiteSpace(value, start);
}

}
