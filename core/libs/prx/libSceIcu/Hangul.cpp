// Derived from icu4c/source/common/normalizer2impl.h@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/normalizer2impl.h
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2009-2014, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/Hangul.hpp"
#include "prx/libc/include/General.hpp"
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace {

constexpr std::int32_t HangulBase = 0xac00;
constexpr std::int32_t JamoLBase = 0x1100;
constexpr std::int32_t JamoLEnd = 0x1112;
constexpr std::int32_t JamoVBase = 0x1161;
constexpr std::int32_t JamoVEnd = 0x1175;
constexpr std::int32_t JamoTBase = 0x11a7;
constexpr std::int32_t JamoTEnd = 0x11c2;
constexpr std::int32_t JamoLCount = 19;
constexpr std::int32_t JamoVCount = 21;
constexpr std::int32_t JamoTCount = 28;
constexpr std::int32_t HangulCount = JamoLCount * JamoVCount * JamoTCount;
constexpr std::int32_t HangulLimit = HangulBase + HangulCount;

std::int32_t Offset(std::int32_t c, std::int32_t base) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(c) - static_cast<std::uint32_t>(base));
}

std::int32_t Wrap(std::int32_t base, std::int32_t delta) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(base) + static_cast<std::uint32_t>(delta));
}

void Store(char16_t* buffer, const char16_t* units, std::size_t count, const char* caller) {
    if (!buffer) throw std::invalid_argument(std::string(caller) + ": null buffer");
    if (!GuestCopyOut_nid_no_patch(buffer, units, sizeof(char16_t) * count))
        throw std::invalid_argument(std::string(caller) + ": unwritable buffer");
}

}

extern "C" {

std::int32_t APS5_VABI _ZN6icu_686Hangul9decomposeEiPDs_nid_postfix(std::int32_t c, char16_t* buffer) {
    std::int32_t index = Offset(c, HangulBase);
    const std::int32_t trail = index % JamoTCount;
    index /= JamoTCount;
    char16_t units[3] = {static_cast<char16_t>(JamoLBase + index / JamoVCount), static_cast<char16_t>(JamoVBase + index % JamoVCount),
                         static_cast<char16_t>(JamoTBase + trail)};
    const std::int32_t length = trail == 0 ? 2 : 3;
    Store(buffer, units, static_cast<std::size_t>(length), __func__);
    return length;
}

void APS5_VABI _ZN6icu_686Hangul19getRawDecompositionEiPDs_nid_postfix(std::int32_t c, char16_t* buffer) {
    std::int32_t index = Offset(c, HangulBase);
    const std::int32_t trail = index % JamoTCount;
    char16_t units[2] = {};
    if (trail == 0) {
        index /= JamoTCount;
        units[0] = static_cast<char16_t>(JamoLBase + index / JamoVCount);
        units[1] = static_cast<char16_t>(JamoVBase + index % JamoVCount);
    } else {
        units[0] = static_cast<char16_t>(Wrap(c, -trail));
        units[1] = static_cast<char16_t>(JamoTBase + trail);
    }
    Store(buffer, units, 2, __func__);
}

std::int8_t APS5_VABI _ZN6icu_686Hangul8isHangulEi_nid_postfix(std::int32_t c) {
    return static_cast<std::int8_t>(HangulBase <= c && c < HangulLimit);
}

std::int8_t APS5_VABI _ZN6icu_686Hangul10isHangulLVEi_nid_postfix(std::int32_t c) {
    const std::int32_t index = Offset(c, HangulBase);
    return static_cast<std::int8_t>(0 <= index && index < HangulCount && index % JamoTCount == 0);
}

std::int8_t APS5_VABI _ZN6icu_686Hangul6isJamoEi_nid_postfix(std::int32_t c) {
    return static_cast<std::int8_t>(JamoLBase <= c && c <= JamoTEnd && (c <= JamoLEnd || (JamoVBase <= c && c <= JamoVEnd) || JamoTBase < c));
}

std::int8_t APS5_VABI _ZN6icu_686Hangul7isJamoLEi_nid_postfix(std::int32_t c) {
    return static_cast<std::int8_t>(static_cast<std::uint32_t>(Offset(c, JamoLBase)) < static_cast<std::uint32_t>(JamoLCount));
}

std::int8_t APS5_VABI _ZN6icu_686Hangul7isJamoTEi_nid_postfix(std::int32_t c) {
    const std::int32_t t = Offset(c, JamoTBase);
    return static_cast<std::int8_t>(0 < t && t < JamoTCount);
}

std::int8_t APS5_VABI _ZN6icu_686Hangul7isJamoVEi_nid_postfix(std::int32_t c) {
    return static_cast<std::int8_t>(static_cast<std::uint32_t>(Offset(c, JamoVBase)) < static_cast<std::uint32_t>(JamoVCount));
}

}
