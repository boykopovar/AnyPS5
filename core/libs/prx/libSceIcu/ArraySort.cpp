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
constexpr std::size_t ChunkBytes = 4 * 1024;

using Comparator = std::int32_t (APS5_VABI*)(const void*, const void*, const void*);

void ReadElement(char* destination, const char* source, std::size_t bytes) {
    if (!GuestCopyIn_nid_no_patch(destination, source, bytes))
        throw std::invalid_argument("uprv_sortArray: unreadable array element");
}

void WriteElement(char* destination, const char* source, std::size_t bytes) {
    if (!GuestCopyOut_nid_no_patch(destination, source, bytes))
        throw std::invalid_argument("uprv_sortArray: unwritable array element");
}

char* ElementAt(char* array, std::int32_t index, std::size_t itemBytes) {
    return array + static_cast<std::size_t>(index) * itemBytes;
}

void InsertionSort(char* array, std::int32_t length, std::int32_t itemSize, Comparator cmp, const void* context, char* pivot,
                   char* largeBuffer) {
    const std::size_t itemBytes = static_cast<std::size_t>(itemSize);
    char stackBuffer[ChunkBytes];
    char* const buffer = largeBuffer != nullptr ? largeBuffer : stackBuffer;
    const std::int32_t chunkItems = largeBuffer != nullptr ? 1 : static_cast<std::int32_t>(ChunkBytes / itemBytes);
    for (std::int32_t j = 1; j < length; ++j) {
        char* item = ElementAt(array, j, itemBytes);
        std::int32_t insertionPoint = uprv_stableBinarySearch_nid_postfix(array, j, item, itemSize, cmp, context);
        if (insertionPoint < 0) {
            insertionPoint = ~insertionPoint;
        } else {
            ++insertionPoint;
        }
        if (insertionPoint < j) {
            ReadElement(pivot, item, itemBytes);
            for (std::int32_t first = insertionPoint; first <= j;) {
                const std::int32_t take = (j - first + 1) < chunkItems ? (j - first + 1) : chunkItems;
                const std::size_t bytes = static_cast<std::size_t>(take) * itemBytes;
                ReadElement(buffer, ElementAt(array, first, itemBytes), bytes);
                WriteElement(ElementAt(array, first, itemBytes), buffer, bytes);
                first += take;
            }
            for (std::int32_t offset = j - insertionPoint; offset > 0;) {
                const std::int32_t take = offset < chunkItems ? offset : chunkItems;
                offset -= take;
                const std::int32_t first = insertionPoint + offset;
                const std::size_t bytes = static_cast<std::size_t>(take) * itemBytes;
                ReadElement(buffer, ElementAt(array, first, itemBytes), bytes);
                WriteElement(ElementAt(array, first + 1, itemBytes), buffer, bytes);
            }
            WriteElement(ElementAt(array, insertionPoint, itemBytes), pivot, itemBytes);
        }
    }
}

void SubQuickSort(char* array, std::int32_t start, std::int32_t limit, std::int32_t itemSize, Comparator cmp, const void* context,
                  char* px, char* pw, char* pt, char* largeBuffer) {
    const std::size_t itemBytes = static_cast<std::size_t>(itemSize);
    std::int32_t left, right;
    do {
        if ((limit - start) <= MinQsort) {
            InsertionSort(ElementAt(array, start, itemBytes), limit - start, itemSize, cmp, context, px, largeBuffer);
            break;
        }
        left = start;
        right = limit;
        ReadElement(px, ElementAt(array, start + (limit - start) / 2, itemBytes), itemBytes);
        do {
            while (cmp(context, ElementAt(array, left, itemBytes), px) < 0) ++left;
            while (cmp(context, px, ElementAt(array, right - 1, itemBytes)) < 0) --right;
            if (left < right) {
                --right;
                if (left < right) {
                    char* const leftAddress = ElementAt(array, left, itemBytes);
                    char* const rightAddress = ElementAt(array, right, itemBytes);
                    ReadElement(pw, leftAddress, itemBytes);
                    ReadElement(pt, rightAddress, itemBytes);
                    WriteElement(rightAddress, pt, itemBytes);
                    WriteElement(leftAddress, pw, itemBytes);
                    WriteElement(leftAddress, pt, itemBytes);
                    WriteElement(rightAddress, pw, itemBytes);
                }
                ++left;
            }
        } while (left < right);

        if ((right - start) < (limit - left)) {
            if (start < right - 1) SubQuickSort(array, start, right, itemSize, cmp, context, px, pw, pt, largeBuffer);
            start = left;
        } else {
            if (left < limit - 1) SubQuickSort(array, left, limit, itemSize, cmp, context, px, pw, pt, largeBuffer);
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
        std::vector<char> largeBuffer;
        if (static_cast<std::size_t>(itemSize) > ChunkBytes) largeBuffer.resize(static_cast<std::size_t>(itemSize));
        char* const largeBytes = largeBuffer.empty() ? nullptr : largeBuffer.data();
        if (length < MinQsort || sortStable != 0) {
            std::vector<char> pivot(static_cast<std::size_t>(itemSize));
            InsertionSort(static_cast<char*>(array), length, itemSize, cmp, context, pivot.data(), largeBytes);
            return;
        }
        std::vector<char> scratch(3 * static_cast<std::size_t>(itemSize));
        SubQuickSort(static_cast<char*>(array), 0, length, itemSize, cmp, context,
                     scratch.data(), scratch.data() + static_cast<std::size_t>(itemSize),
                     scratch.data() + 2 * static_cast<std::size_t>(itemSize), largeBytes);
    } catch (const std::bad_alloc&) {
        writeError(MemoryAllocationError);
    }
}

}
