// Derived from icu4c/source/common/patternprops.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/patternprops.cpp
//
// The upstream notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2011, International Business Machines
//   Corporation and others.  All Rights Reserved.
//   created by: Markus W. Scherer

#include "prx/libSceIcu/PatternProps.hpp"
#include "patternprops.h"
#include "prx/libSceIcu/GuestUnicodeString.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>

namespace {

void Require(bool copied, int savedErrno, const char* caller) {
    errno = savedErrno;
    if (!copied) NotImplemented_nid_no_patch(caller);
}

char16_t UnitAt(const char16_t* position, const char* caller) {
    const int savedErrno = errno;
    char16_t unit = 0;
    Require(GuestCopyIn_nid_no_patch(&unit, position, sizeof(unit)), savedErrno, caller);
    return unit;
}

bool IsWhiteSpace(const char16_t* position, const char* caller) {
    return icu::PatternProps::isWhiteSpace(UnitAt(position, caller));
}

bool IsIdentifier(const char16_t* position, const char* caller) {
    return !icu::PatternProps::isSyntaxOrWhiteSpace(UnitAt(position, caller));
}

const char16_t* Skip(const char16_t* text, std::int32_t length, bool (*matches)(const char16_t*, const char*), const char* caller) {
    for (; length > 0 && matches(text, caller); --length) ++text;
    return text;
}

}

extern "C" {

std::int8_t APS5_VABI _ZN6icu_6812PatternProps8isSyntaxEi_nid_postfix(std::int32_t character) {
    return icu::PatternProps::isSyntax(character);
}

std::int8_t APS5_VABI _ZN6icu_6812PatternProps20isSyntaxOrWhiteSpaceEi_nid_postfix(std::int32_t character) {
    return icu::PatternProps::isSyntaxOrWhiteSpace(character);
}

std::int8_t APS5_VABI _ZN6icu_6812PatternProps12isWhiteSpaceEi_nid_postfix(std::int32_t character) {
    return icu::PatternProps::isWhiteSpace(character);
}

std::int8_t APS5_VABI _ZN6icu_6812PatternProps12isIdentifierEPKDsi_nid_postfix(const char16_t* text, std::int32_t length) {
    return length > 0 && Skip(text, length, IsIdentifier, __func__) == text + length ? 1 : 0;
}

const char16_t* APS5_VABI _ZN6icu_6812PatternProps14skipIdentifierEPKDsi_nid_postfix(const char16_t* text, std::int32_t length) {
    return Skip(text, length, IsIdentifier, __func__);
}

const char16_t* APS5_VABI _ZN6icu_6812PatternProps14skipWhiteSpaceEPKDsi_nid_postfix(const char16_t* text, std::int32_t length) {
    return Skip(text, length, IsWhiteSpace, __func__);
}

std::int32_t APS5_VABI _ZN6icu_6812PatternProps14skipWhiteSpaceERKNS_13UnicodeStringEi_nid_postfix(const void* text, std::int32_t start) {
    icu::UnicodeString string;
    Icu::ReadGuestUnicodeString_nid_no_patch(string, text, __func__);
    return icu::PatternProps::skipWhiteSpace(string, start);
}

const char16_t* APS5_VABI _ZN6icu_6812PatternProps14trimWhiteSpaceEPKDsRi_nid_postfix(const char16_t* text, std::int32_t* length) {
    const int savedErrno = errno;
    std::int32_t limit = 0;
    Require(GuestCopyIn_nid_no_patch(&limit, length, sizeof(limit)), savedErrno, __func__);
    if (limit <= 0 || (!IsWhiteSpace(text, __func__) && !IsWhiteSpace(text + limit - 1, __func__))) return text;
    const auto* start = Skip(text, limit, IsWhiteSpace, __func__);
    const auto* end = text + limit;
    while (start < end && IsWhiteSpace(end - 1, __func__)) --end;
    limit = static_cast<std::int32_t>(end - start);
    Require(GuestCopyOut_nid_no_patch(length, &limit, sizeof(limit)), savedErrno, __func__);
    return start;
}

}
