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

void ReadElement(char* destination, const char* source, std::size_t bytes) {
    if (!GuestCopyIn_nid_no_patch(destination, source, bytes))
        throw std::invalid_argument("uprv_sortArray: unreadable array element");
}

void WriteElement(char* destination, const char* source, std::size_t bytes) {
    if (!GuestCopyOut_nid_no_patch(destination, source, bytes))
        throw std::invalid_argument("uprv_sortArray: unwritable array element");
}

void InsertionSort(char* array, std::int32_t length, std::int32_t itemSize, Comparator cmp, const void* context) {
    const std::size_t itemBytes = static_cast<std::size_t>(itemSize);
    std::vector<char> pivot(itemBytes);
    std::vector<char> moved;
    std::vector<char> probe;
    for (std::int32_t j = 1; j < length; ++j) {
        char* item = array + j * itemSize;
        std::int32_t insertionPoint = uprv_stableBinarySearch_nid_postfix(array, j, item, itemSize, cmp, context);
        if (insertionPoint < 0) {
            insertionPoint = ~insertionPoint;
        } else {
            ++insertionPoint;
        }
        if (insertionPoint < j) {
            const std::size_t movedBytes = static_cast<std::size_t>(j - insertionPoint) * itemBytes;
            ReadElement(pivot.data(), item, itemBytes);
            moved.resize(movedBytes);
            ReadElement(moved.data(), array + insertionPoint * itemSize, movedBytes);
            probe.resize(movedBytes);
            ReadElement(probe.data(), array + (insertionPoint + 1) * itemSize, movedBytes);
            WriteElement(array + insertionPoint * itemSize, moved.data(), itemBytes);
            WriteElement(array + (insertionPoint + 1) * itemSize, probe.data(), movedBytes);
            WriteElement(array + (insertionPoint + 1) * itemSize, moved.data(), movedBytes);
            WriteElement(array + insertionPoint * itemSize, pivot.data(), itemBytes);
        }
    }
}

void SubQuickSort(char* array, std::int32_t start, std::int32_t limit, std::int32_t itemSize, Comparator cmp, const void* context,
                  char* px, char* cx, char* cy) {
    const std::size_t itemBytes = static_cast<std::size_t>(itemSize);
    std::int32_t left, right;
    do {
        if ((start + MinQsort) >= limit) {
            InsertionSort(array + start * itemSize, limit - start, itemSize, cmp, context);
            break;
        }
        left = start;
        right = limit;
        ReadElement(px, array + ((start + limit) / 2) * itemSize, itemBytes);
        do {
            for (;;) {
                ReadElement(cx, array + left * itemSize, itemBytes);
                if (!(cmp(context, cx, px) < 0)) break;
                ++left;
            }
            for (;;) {
                ReadElement(cy, array + (right - 1) * itemSize, itemBytes);
                if (!(cmp(context, px, cy) < 0)) break;
                --right;
            }
            if (left < right) {
                --right;
                if (left < right) {
                    char* const leftAddress = array + left * itemSize;
                    char* const rightAddress = array + right * itemSize;
                    ReadElement(cx, leftAddress, itemBytes);
                    ReadElement(cy, rightAddress, itemBytes);
                    WriteElement(rightAddress, cy, itemBytes);
                    WriteElement(leftAddress, cx, itemBytes);
                    WriteElement(leftAddress, cy, itemBytes);
                    WriteElement(rightAddress, cx, itemBytes);
                }
                ++left;
            }
        } while (left < right);

        if ((right - start) < (limit - left)) {
            if (start < right - 1) SubQuickSort(array, start, right, itemSize, cmp, context, px, cx, cy);
            start = left;
        } else {
            if (left < limit - 1) SubQuickSort(array, left, limit, itemSize, cmp, context, px, cx, cy);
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
