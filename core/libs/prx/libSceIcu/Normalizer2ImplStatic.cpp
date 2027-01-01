// Derived from icu4c/source/common/normalizer2impl.h@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/normalizer2impl.h
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2009-2014, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/include/Normalizer2ImplStatic.hpp"

namespace {

constexpr std::uint16_t Inert = 1;
constexpr std::uint16_t JamoL = 2;
constexpr std::uint16_t JamoVT = 0xfe00;
constexpr std::uint16_t MinNormalMaybeYes = 0xfc00;
constexpr unsigned OffsetShift = 1;

std::uint8_t CCFromNormalYesOrMaybe(std::uint16_t norm16) {
    return static_cast<std::uint8_t>(norm16 >> OffsetShift);
}

}

extern "C" {

std::uint8_t APS5_VABI _ZN6icu_6815Normalizer2Impl25getCCFromNormalYesOrMaybeEt_nid_postfix(std::uint16_t norm16) {
    return CCFromNormalYesOrMaybe(norm16);
}

std::uint8_t APS5_VABI _ZN6icu_6815Normalizer2Impl19getCCFromYesOrMaybeEt_nid_postfix(std::uint16_t norm16) {
    return norm16 >= MinNormalMaybeYes ? CCFromNormalYesOrMaybe(norm16) : 0;
}

std::int8_t APS5_VABI _ZN6icu_6815Normalizer2Impl7isInertEt_nid_postfix(std::uint16_t norm16) {
    return norm16 == Inert;
}

std::int8_t APS5_VABI _ZN6icu_6815Normalizer2Impl7isJamoLEt_nid_postfix(std::uint16_t norm16) {
    return norm16 == JamoL;
}

std::int8_t APS5_VABI _ZN6icu_6815Normalizer2Impl8isJamoVTEt_nid_postfix(std::uint16_t norm16) {
    return norm16 == JamoVT;
}

}
