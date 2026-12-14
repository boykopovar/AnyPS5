// Derived from icu4c/source/common/brkiter.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/brkiter.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1997-2015, International Business Machines Corporation and
//   others. All Rights Reserved.

#include "prx/libSceIcu/BreakIteratorLocales.hpp"
#include "prx/libSceIcu/BreakIteratorObject.hpp"
#include <cstdint>

namespace {

constexpr std::int32_t ActualLocale = 0;
constexpr std::int32_t ValidLocale = 1;

char* Field(const void* self, std::int32_t type) {
    std::int32_t status = 0;
    return const_cast<char*>(_ZNK6icu_6813BreakIterator11getLocaleIDE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(self, type, &status));
}

}

extern "C" {

const Icu::Locale* APS5_VABI _ZN6icu_6813BreakIterator19getAvailableLocalesERi_nid_postfix(std::int32_t* count) {
    return _ZN6icu_686Locale19getAvailableLocalesERi_nid_postfix(count);
}

Icu::Locale* APS5_VABI _ZNK6icu_6813BreakIterator9getLocaleE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(
    Icu::Locale* result, const void* self, std::int32_t type, std::int32_t* status) {
    const Icu::LocaleBased based{Field(self, ValidLocale), Field(self, ActualLocale)};
    return _ZNK6icu_6811LocaleBased9getLocaleE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(result, &based, type, status);
}

}
