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
#include "prx/libSceIcu/GuestUnicodeString.hpp"
#include "prx/libSceIcu/Utf16Search.hpp"
#include "prx/libSceIcu/Utf32.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libc/include/General.hpp"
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

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString7toUTF32EPiiR10UErrorCode_nid_postfix(const Icu::UnicodeString* self, std::int32_t* output,
    std::int32_t capacity, std::int32_t* error) {
    std::int32_t raw = 0;
    if (!GuestCopyIn_nid_no_patch(&raw, error, sizeof(raw))) GuestFault_nid_no_patch(__func__);
    if (raw > 0) return 0;
    const auto text = Read(self, __func__);
    std::int32_t length = 0;
    u_strToUTF32WithSub_nid_postfix(output, capacity, &length, text.getBuffer(), text.length(), 0xfffd, nullptr, error);
    return length;
}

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

}
