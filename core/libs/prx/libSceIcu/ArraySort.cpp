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
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr std::int32_t ZeroError = 0;
constexpr std::int32_t IllegalArgumentError = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t MinQsort = 9;

using Comparator = std::int32_t (APS5_VABI*)(const void*, const void*, const void*);

void ReadElement(char* destination, const char* source, std::int32_t itemSize) {
    if (!GuestCopyIn_nid_no_patch(destination, source, static_cast<std::size_t>(itemSize)))
        throw std::invalid_argument("uprv_sortArray: unreadable array element");
}

void WriteElement(char* destination, const char* source, std::int32_t itemSize) {
    if (!GuestCopyOut_nid_no_patch(destination, source, static_cast<std::size_t>(itemSize)))
        throw std::invalid_argument("uprv_sortArray: unwritable array element");
}

void InsertionSort(char* array, std::int32_t length, std::int32_t itemSize, Comparator cmp, const void* context) {
    std::vector<char> pivot(static_cast<std::size_t>(itemSize));
    std::vector<char> moved(static_cast<std::size_t>(itemSize));
    for (std::int32_t j = 1; j < length; ++j) {
        char* item = array + j * itemSize;
        std::int32_t insertionPoint = uprv_stableBinarySearch_nid_postfix(array, j, item, itemSize, cmp, context);
        if (insertionPoint < 0) {
            insertionPoint = ~insertionPoint;
        } else {
            ++insertionPoint;
        }
        if (insertionPoint < j) {
            ReadElement(pivot.data(), item, itemSize);
            for (std::int32_t k = j; k > insertionPoint; --k) {
                ReadElement(moved.data(), array + (k - 1) * itemSize, itemSize);
                WriteElement(array + k * itemSize, moved.data(), itemSize);
            }
            WriteElement(array + insertionPoint * itemSize, pivot.data(), itemSize);
        }
    }
}

void SubQuickSort(char* array, std::int32_t start, std::int32_t limit, std::int32_t itemSize, Comparator cmp, const void* context,
                  char* px, char* pw, char* pt) {
    std::int32_t left, right;
    do {
        if ((start + MinQsort) >= limit) {
            InsertionSort(array + start * itemSize, limit - start, itemSize, cmp, context);
            break;
        }
        left = start;
        right = limit;
        ReadElement(px, array + ((start + limit) / 2) * itemSize, itemSize);
        do {
            while (cmp(context, array + left * itemSize, px) < 0) ++left;
            while (cmp(context, px, array + (right - 1) * itemSize) < 0) --right;
            if (left < right) {
                --right;
                if (left < right) {
                    ReadElement(pw, array + left * itemSize, itemSize);
                    ReadElement(pt, array + right * itemSize, itemSize);
                    WriteElement(array + left * itemSize, pt, itemSize);
                    WriteElement(array + right * itemSize, pw, itemSize);
                }
                ++left;
            }
        } while (left < right);

        if ((right - start) < (limit - left)) {
            if (start < right - 1) SubQuickSort(array, start, right, itemSize, cmp, context, px, pw, pt);
            start = left;
        } else {
            if (left < limit - 1) SubQuickSort(array, left, limit, itemSize, cmp, context, px, pw, pt);
            limit = right;
        }
    } while (start < limit - 1);
}

}

extern "C" {

void APS5_VABI uprv_sortArray_nid_postfix(void* array, std::int32_t length, std::int32_t itemSize,
                                          std::int32_t (APS5_VABI* cmp)(const void*, const void*, const void*), const void* context,
                                          std::int8_t sortStable, std::int32_t* pErrorCode) {
    if (pErrorCode == nullptr) return;
    std::int32_t errorCode = 0;
    if (!GuestCopyIn_nid_no_patch(&errorCode, pErrorCode, sizeof(errorCode)))
        throw std::invalid_argument("uprv_sortArray: unreadable error code");
    if (errorCode > ZeroError) return;
    const auto writeError = [&](std::int32_t value) {
        if (!GuestCopyOut_nid_no_patch(pErrorCode, &value, sizeof(value)))
            throw std::invalid_argument("uprv_sortArray: unwritable error code");
    };
    if ((length > 0 && array == nullptr) || length < 0 || itemSize <= 0 || cmp == nullptr) {
        writeError(IllegalArgumentError);
        return;
    }
    if (length <= 1) return;
    try {
        if (length < MinQsort || sortStable != 0) {
            InsertionSort(static_cast<char*>(array), length, itemSize, cmp, context);
            return;
        }
        std::vector<char> scratch(3 * static_cast<std::size_t>(itemSize));
        SubQuickSort(static_cast<char*>(array), 0, length, itemSize, cmp, context,
                     scratch.data(), scratch.data() + itemSize, scratch.data() + 2 * itemSize);
    } catch (const std::bad_alloc&) {
        writeError(MemoryAllocationError);
    }
}

}
