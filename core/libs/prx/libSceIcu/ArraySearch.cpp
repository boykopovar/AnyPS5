// Derived from icu4c/source/common/uarrsort.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uarrsort.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2003-2013, International Business Machines
//   Corporation and others.  All Rights Reserved.
//

#include "prx/libc/include/General.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"

#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr std::int32_t MinQsort = 9;

void ReadElement(char* destination, const char* source, std::size_t bytes) {
    if (!GuestCopyIn_nid_no_patch(destination, source, bytes))
        throw std::invalid_argument("uprv_stableBinarySearch: unreadable array element");
}

}

extern "C" {

std::int32_t APS5_VABI uprv_stableBinarySearch_nid_postfix(char* array, std::int32_t limit, void* item, std::int32_t itemSize,
                                                            std::int32_t (APS5_VABI* cmp)(const void*, const void*, const void*),
                                                            const void* context) {
    const std::size_t itemBytes = static_cast<std::size_t>(itemSize);
    std::vector<char> itemCopy(itemBytes);
    std::vector<char> element(itemBytes);
    ReadElement(itemCopy.data(), static_cast<const char*>(item), itemBytes);
    std::int32_t start = 0;
    bool found = false;

    while ((limit - start) >= MinQsort) {
        const std::int32_t i = (start + limit) / 2;
        ReadElement(element.data(), array + i * itemSize, itemBytes);
        const std::int32_t diff = cmp(context, itemCopy.data(), element.data());
        if (diff == 0) {
            found = true;
            start = i + 1;
        } else if (diff < 0) {
            limit = i;
        } else {
            start = i;
        }
    }

    while (start < limit) {
        ReadElement(element.data(), array + start * itemSize, itemBytes);
        const std::int32_t diff = cmp(context, itemCopy.data(), element.data());
        if (diff == 0) {
            found = true;
        } else if (diff < 0) {
            break;
        }
        ++start;
    }
    return found ? (start - 1) : ~start;
}

}
