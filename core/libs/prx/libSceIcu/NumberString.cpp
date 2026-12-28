// Derived from icu4c/source/common/ustrfmt.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/ustrfmt.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2001-2006, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <vector>

extern "C" {

std::int32_t APS5_VABI uprv_itou_nid_postfix(char16_t* buffer, std::int32_t capacity, std::uint32_t value, std::uint32_t radix, std::int32_t minWidth) {
    if (!buffer || radix == 0) APS5_INVALID_ARG_EX;
    std::int32_t digits = 0;
    std::uint32_t rest = value;
    do {
        rest /= radix;
        ++digits;
    } while (rest != 0 && digits < capacity);
    const auto length = std::max(digits, minWidth);

    const std::size_t units = static_cast<std::size_t>(length) + (length < capacity ? 1 : 0);
    const int savedErrno = errno;
    const bool writable = GuestWritable_nid_no_patch(buffer, units * sizeof(char16_t));
    errno = savedErrno;
    if (!writable) NotImplemented_nid_no_patch(__func__);

    std::vector<char16_t> text(units, u'0');
    if (length < capacity) text.back() = 0;
    for (std::int32_t index = length; index-- > length - digits;) {
        const auto digit = static_cast<std::int32_t>(value % radix);
        text[index] = static_cast<char16_t>(static_cast<std::uint32_t>(digit) + (digit <= 9 ? 0x30u : 0x37u));
        value /= radix;
    }
    const bool copied = GuestCopyOut_nid_no_patch(buffer, text.data(), units * sizeof(char16_t));
    errno = savedErrno;
    if (!copied) NotImplemented_nid_no_patch(__func__);
    return length;
}

}
