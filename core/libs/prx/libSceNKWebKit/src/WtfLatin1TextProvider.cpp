// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/icu/UTextProviderLatin1.cpp
/*
 * Copyright (C) 2014 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/src/WtfLatin1TextProvider.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>

namespace NKWebKit::WtfAbi {

namespace {

void CopyCharacters(char16_t* destination, const void* source, std::int64_t start, std::int32_t length) {
    const auto* characters = static_cast<const unsigned char*>(source) + start;
    std::copy(characters, characters + length, destination);
}

void ClearBuffer(UText* text) {
    std::memset(const_cast<char16_t*>(text->chunkContents), 0, sizeof(char16_t) * Latin1TextBufferCapacity);
}

UText* Clone(UText* destination, const UText* source, UBool deep, UErrorCode* status);

std::int64_t NativeLength(UText* text) {
    return text->a;
}

UBool Access(UText* text, std::int64_t index, UBool forward) {
    const std::int64_t length = text->a;
    index = std::clamp<std::int64_t>(index, 0, length);
    if (forward) {
        if (index < text->chunkNativeLimit && index >= text->chunkNativeStart) {
            text->chunkOffset = static_cast<std::int32_t>(index - text->chunkNativeStart);
            return true;
        }
        if (index >= length && text->chunkNativeLimit == length) {
            text->chunkOffset = static_cast<std::int32_t>(index - text->chunkNativeStart);
            return false;
        }
        text->chunkNativeStart = index;
        text->chunkNativeLimit = std::min(text->chunkNativeStart + Latin1TextBufferCapacity, length);
        text->chunkOffset = 0;
    } else {
        if (index <= text->chunkNativeLimit && index > text->chunkNativeStart) {
            text->chunkOffset = static_cast<std::int32_t>(index - text->chunkNativeStart);
            return true;
        }
        if (!index && !text->chunkNativeStart) {
            text->chunkOffset = 0;
            return false;
        }
        text->chunkNativeLimit = index;
        text->chunkNativeStart = std::max<std::int64_t>(text->chunkNativeLimit - Latin1TextBufferCapacity, 0);
        text->chunkOffset = static_cast<std::int32_t>(index - text->chunkNativeStart);
    }
    text->chunkLength = static_cast<std::int32_t>(text->chunkNativeLimit - text->chunkNativeStart);
    CopyCharacters(const_cast<char16_t*>(text->chunkContents), text->context, text->chunkNativeStart, text->chunkLength);
    text->nativeIndexingLimit = text->chunkLength;
    return true;
}

std::int32_t Extract(UText* text, std::int64_t start, std::int64_t limit, char16_t* destination, std::int32_t capacity, UErrorCode* status) {
    if (U_FAILURE(*status)) return 0;
    if (capacity < 0 || (!destination && capacity > 0)) {
        *status = U_ILLEGAL_ARGUMENT_ERROR;
        return 0;
    }
    if (start < 0 || start > limit || limit - start > std::numeric_limits<std::int32_t>::max()) {
        *status = U_INDEX_OUTOFBOUNDS_ERROR;
        return 0;
    }
    const auto length = static_cast<std::int32_t>(std::min(limit, text->a) - std::min(start, text->a));
    if (!length) return 0;
    if (destination) CopyCharacters(destination, text->context, std::min(start, text->a), std::min(length, capacity));
    if (length < capacity) {
        if (destination) destination[length] = 0;
        if (*status == U_STRING_NOT_TERMINATED_WARNING) *status = U_ZERO_ERROR;
    } else {
        *status = length == capacity ? U_STRING_NOT_TERMINATED_WARNING : U_BUFFER_OVERFLOW_ERROR;
    }
    return length;
}

std::int64_t MapOffsetToNative(const UText* text) {
    return text->chunkNativeStart + text->chunkOffset;
}

std::int32_t MapNativeIndexToUTF16(const UText*, std::int64_t nativeIndex) {
    return static_cast<std::int32_t>(nativeIndex);
}

void Close(UText* text) {
    text->context = nullptr;
}

constexpr UTextFuncs Functions{sizeof(UTextFuncs), 0, 0, 0, Clone, NativeLength, Access, Extract, nullptr, nullptr, MapOffsetToNative, MapNativeIndexToUTF16, Close, nullptr, nullptr, nullptr};

UText* Clone(UText* destination, const UText* source, UBool, UErrorCode* status) {
    if (U_FAILURE(*status)) return nullptr;
    UText* result = utext_setup(destination, sizeof(char16_t) * Latin1TextBufferCapacity, status);
    if (U_FAILURE(*status)) return destination;
    result->providerProperties = source->providerProperties;
    result->chunkNativeStart = source->chunkNativeStart;
    result->chunkNativeLimit = source->chunkNativeStart;
    result->nativeIndexingLimit = static_cast<std::int32_t>(source->chunkNativeStart);
    result->chunkOffset = 0;
    result->context = source->context;
    result->a = source->a;
    result->pFuncs = &Functions;
    result->chunkContents = static_cast<char16_t*>(result->pExtra);
    ClearBuffer(result);
    return result;
}

}  // namespace

UText* OpenLatin1Text(UText* text, const unsigned char* characters, unsigned length, UErrorCode* status) {
    if (U_FAILURE(*status)) return nullptr;
    if (!characters || length > static_cast<unsigned>(std::numeric_limits<std::int32_t>::max())) {
        *status = U_ILLEGAL_ARGUMENT_ERROR;
        return nullptr;
    }
    UText* result = utext_setup(text, sizeof(char16_t) * Latin1TextBufferCapacity, status);
    if (U_FAILURE(*status)) return nullptr;
    result->context = characters;
    result->a = length;
    result->pFuncs = &Functions;
    result->chunkContents = static_cast<char16_t*>(result->pExtra);
    ClearBuffer(result);
    return result;
}

}  // namespace NKWebKit::WtfAbi
