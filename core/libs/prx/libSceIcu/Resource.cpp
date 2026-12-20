// Derived from icu4c/source/common/uresdata.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uresdata.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2016, International Business Machines Corporation
//                 and others. All Rights Reserved.

#include "prx/libSceIcu/Identified.hpp"
#include <array>
#include <cstdint>

extern "C" std::int32_t APS5_VABI res_getPublicType_nid_postfix(std::uint32_t resource) {
    static constexpr std::array<std::int32_t, 16> publicTypes{0, 1, 2, 3, 2, 2, 0, 7, 8, 8, -1, -1, -1, -1, 14, -1};
    return publicTypes[resource >> 28];
}
