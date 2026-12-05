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
 *
 * Derived from Source/WTF/wtf/text/icu/UTextProviderLatin1.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 */

// © 2016 and later: Unicode, Inc. and others.
// License & terms of use: http://www.unicode.org/copyright.html
/*
*******************************************************************************
*
*   Copyright (C) 2005-2016, International Business Machines
*   Corporation and others.  All Rights Reserved.
*
*******************************************************************************
*/
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/utext.cpp

#include "prx/libSceJsc/include/WtfTextBreakExports.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <unicode/utext.h>

namespace {

using Jsc::WtfAbi::UText;
using Jsc::WtfAbi::UTextFuncs;
using Jsc::WtfAbi::UTextWithBuffer;
using Jsc::WtfAbi::UTextWithBufferInlineCapacity;

static_assert(sizeof(::UText) == sizeof(UText));
static_assert(offsetof(::UText, magic) == offsetof(UText, magic));
static_assert(offsetof(::UText, flags) == offsetof(UText, flags));
static_assert(offsetof(::UText, providerProperties) == offsetof(UText, providerProperties));
static_assert(offsetof(::UText, sizeOfStruct) == offsetof(UText, sizeOfStruct));
static_assert(offsetof(::UText, chunkNativeLimit) == offsetof(UText, chunkNativeLimit));
static_assert(offsetof(::UText, extraSize) == offsetof(UText, extraSize));
static_assert(offsetof(::UText, nativeIndexingLimit) == offsetof(UText, nativeIndexingLimit));
static_assert(offsetof(::UText, chunkNativeStart) == offsetof(UText, chunkNativeStart));
static_assert(offsetof(::UText, chunkOffset) == offsetof(UText, chunkOffset));
static_assert(offsetof(::UText, chunkLength) == offsetof(UText, chunkLength));
static_assert(offsetof(::UText, chunkContents) == offsetof(UText, chunkContents));
static_assert(offsetof(::UText, pFuncs) == offsetof(UText, pFuncs));
static_assert(offsetof(::UText, pExtra) == offsetof(UText, pExtra));
static_assert(offsetof(::UText, context) == offsetof(UText, context));
static_assert(offsetof(::UText, p) == offsetof(UText, p));
static_assert(offsetof(::UText, q) == offsetof(UText, q));
static_assert(offsetof(::UText, r) == offsetof(UText, r));
static_assert(offsetof(::UText, privP) == offsetof(UText, privP));
static_assert(offsetof(::UText, a) == offsetof(UText, a));
static_assert(offsetof(::UText, b) == offsetof(UText, b));
static_assert(offsetof(::UText, c) == offsetof(UText, c));
static_assert(offsetof(::UText, privA) == offsetof(UText, privA));
static_assert(offsetof(::UText, privB) == offsetof(UText, privB));
static_assert(offsetof(::UText, privC) == offsetof(UText, privC));
static_assert(sizeof(::UTextFuncs) == sizeof(UTextFuncs));
static_assert(offsetof(::UTextFuncs, clone) == offsetof(UTextFuncs, clone));
static_assert(offsetof(::UTextFuncs, nativeLength) == offsetof(UTextFuncs, nativeLength));
static_assert(offsetof(::UTextFuncs, access) == offsetof(UTextFuncs, access));
static_assert(offsetof(::UTextFuncs, extract) == offsetof(UTextFuncs, extract));
static_assert(offsetof(::UTextFuncs, mapOffsetToNative) == offsetof(UTextFuncs, mapOffsetToNative));
static_assert(offsetof(::UTextFuncs, mapNativeIndexToUTF16) == offsetof(UTextFuncs, mapNativeIndexToUTF16));
static_assert(offsetof(::UTextFuncs, close) == offsetof(UTextFuncs, close));
static_assert(offsetof(::UTextFuncs, spare3) == offsetof(UTextFuncs, spare3));
static_assert(static_cast<std::uint32_t>(UTEXT_MAGIC) == Jsc::WtfAbi::UTextMagic);

constexpr std::int32_t ZeroError = 0;
constexpr std::int32_t IllegalArgumentError = 1;
constexpr std::int32_t MemoryAllocationError = 7;
constexpr std::int32_t IndexOutOfBoundsError = 8;
constexpr std::int32_t BufferOverflowError = 15;
constexpr std::int32_t StringNotTerminatedWarning = -124;
constexpr std::int32_t ExtendedTextSize = static_cast<std::int32_t>(sizeof(UText));
constexpr std::size_t CopyBlock = 4096;

bool Failure(std::int32_t status) {
    return status > ZeroError;
}

template <typename T>
T Load(const void* source, const char* caller, const char* what) {
    if (!source) throw std::invalid_argument(std::string(caller) + ": null " + what);
    T value{};
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        throw std::invalid_argument(std::string(caller) + ": unreadable " + what);
    return value;
}

template <typename T>
void Store(void* destination, const T& value, const char* caller, const char* what) {
    if (!destination) throw std::invalid_argument(std::string(caller) + ": null " + what);
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value)))
        throw std::invalid_argument(std::string(caller) + ": unwritable " + what);
}

void Zero(void* destination, std::size_t bytes, const char* caller) {
    static constexpr std::array<std::uint8_t, CopyBlock> zeros{};
    auto* cursor = static_cast<std::uint8_t*>(destination);
    while (bytes) {
        const std::size_t count = (std::min)(bytes, zeros.size());
        if (!GuestCopyOut_nid_no_patch(cursor, zeros.data(), count))
            throw std::invalid_argument(std::string(caller) + ": unwritable UText extra storage");
        cursor += count;
        bytes -= count;
    }
}

void CopyCharacters(char16_t* destination, const std::uint8_t* source, std::size_t length, const char* caller) {
    std::array<std::uint8_t, CopyBlock> narrow;
    std::array<char16_t, CopyBlock> wide;
    while (length) {
        const std::size_t count = (std::min)(length, narrow.size());
        if (!GuestCopyIn_nid_no_patch(narrow.data(), source, count))
            throw std::invalid_argument(std::string(caller) + ": unreadable Latin-1 characters");
        std::copy_n(narrow.data(), count, wide.data());
        if (!GuestCopyOut_nid_no_patch(destination, wide.data(), count * sizeof(char16_t)))
            throw std::invalid_argument(std::string(caller) + ": unwritable UTF-16 buffer");
        destination += count;
        source += count;
        length -= count;
    }
}

UText EmptyText() {
    UText text{};
    text.magic = Jsc::WtfAbi::UTextMagic;
    text.sizeOfStruct = static_cast<std::int32_t>(sizeof(UText));
    return text;
}

UText* SetupText(UText* destination, std::int32_t extraSpace, std::int32_t& status, const char* caller) {
    if (Failure(status)) return destination;
    UText text;
    if (!destination) {
        std::int32_t spaceRequired = static_cast<std::int32_t>(sizeof(UText));
        if (extraSpace > 0) spaceRequired = ExtendedTextSize + extraSpace;
        destination = static_cast<UText*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(spaceRequired)));
        if (!destination) {
            status = MemoryAllocationError;
            return nullptr;
        }
        text = EmptyText();
        text.flags |= Jsc::WtfAbi::UTextHeapAllocated;
        text.extraSize = extraSpace;
        text.pExtra = reinterpret_cast<std::uint8_t*>(destination) + ExtendedTextSize;
    } else {
        text = Load<UText>(destination, caller, "UText");
        if (text.magic != Jsc::WtfAbi::UTextMagic) {
            status = IllegalArgumentError;
            return destination;
        }
        if (text.flags & Jsc::WtfAbi::UTextOpen) {
            const auto functions = Load<UTextFuncs>(text.pFuncs, caller, "UText function table");
            if (functions.close) {
                functions.close(destination);
                text = Load<UText>(destination, caller, "UText");
            }
        }
        text.flags &= ~Jsc::WtfAbi::UTextOpen;
        if (extraSpace > text.extraSize) {
            if (text.flags & Jsc::WtfAbi::UTextExtraHeapAllocated) {
                IcuReleaseMemory_nid_no_patch(text.pExtra);
                text.extraSize = 0;
            }
            text.pExtra = uprv_malloc_nid_postfix(static_cast<std::size_t>(extraSpace));
            if (!text.pExtra)
                status = MemoryAllocationError;
            else {
                text.extraSize = extraSpace;
                text.flags |= Jsc::WtfAbi::UTextExtraHeapAllocated;
            }
        }
    }
    if (!Failure(status)) {
        text.flags |= Jsc::WtfAbi::UTextOpen;
        text.context = nullptr;
        text.chunkContents = nullptr;
        text.p = nullptr;
        text.q = nullptr;
        text.r = nullptr;
        text.a = 0;
        text.b = 0;
        text.c = 0;
        text.chunkOffset = 0;
        text.chunkLength = 0;
        text.chunkNativeStart = 0;
        text.chunkNativeLimit = 0;
        text.nativeIndexingLimit = 0;
        text.providerProperties = 0;
        text.privA = 0;
        text.privB = 0;
        text.privC = 0;
        text.privP = nullptr;
    }
    Store(destination, text, caller, "UText");
    if (!Failure(status) && text.pExtra && text.extraSize > 0)
        Zero(text.pExtra, static_cast<std::size_t>(text.extraSize), caller);
    return destination;
}

UText* APS5_VABI Latin1Clone(UText* destination, const UText* source, std::int8_t, std::int32_t* status);
std::int64_t APS5_VABI Latin1NativeLength(UText* text);
std::int8_t APS5_VABI Latin1Access(UText* text, std::int64_t index, std::int8_t forward);
std::int32_t APS5_VABI Latin1Extract(UText* text, std::int64_t start, std::int64_t limit, char16_t* destination, std::int32_t destinationCapacity,
                                      std::int32_t* status);
std::int64_t APS5_VABI Latin1MapOffsetToNative(const UText* text);
std::int32_t APS5_VABI Latin1MapNativeIndexToUTF16(const UText* text, std::int64_t nativeIndex);
void APS5_VABI Latin1Close(UText* text);

constexpr UTextFuncs Latin1Funcs = {
    static_cast<std::int32_t>(sizeof(UTextFuncs)),
    0,
    0,
    0,
    Latin1Clone,
    Latin1NativeLength,
    Latin1Access,
    Latin1Extract,
    nullptr,
    nullptr,
    Latin1MapOffsetToNative,
    Latin1MapNativeIndexToUTF16,
    Latin1Close,
    nullptr,
    nullptr,
    nullptr,
};

void ClearChunk(const UText& text, const char* caller) {
    Zero(const_cast<char16_t*>(text.chunkContents), sizeof(char16_t) * UTextWithBufferInlineCapacity, caller);
}

UText* APS5_VABI Latin1Clone(UText* destination, const UText* source, std::int8_t, std::int32_t* status) {
    std::int32_t local = Load<std::int32_t>(status, __func__, "status");
    if (Failure(local)) return nullptr;
    static_cast<void>(Load<UText>(source, __func__, "source UText"));
    UText* result = SetupText(destination, sizeof(char16_t) * UTextWithBufferInlineCapacity, local, __func__);
    if (Failure(local)) {
        Store(status, local, __func__, "status");
        return destination;
    }
    const auto from = Load<UText>(source, __func__, "source UText");
    auto text = Load<UText>(result, __func__, "UText");
    text.providerProperties = from.providerProperties;
    text.chunkNativeStart = from.chunkNativeStart;
    text.chunkNativeLimit = from.chunkNativeStart;
    text.nativeIndexingLimit = static_cast<std::int32_t>(from.chunkNativeStart);
    text.chunkOffset = 0;
    text.context = from.context;
    text.a = from.a;
    text.pFuncs = &Latin1Funcs;
    text.chunkContents = static_cast<const char16_t*>(text.pExtra);
    Store(result, text, __func__, "UText");
    ClearChunk(text, __func__);
    return result;
}

std::int64_t APS5_VABI Latin1NativeLength(UText* text) {
    return Load<UText>(text, __func__, "UText").a;
}

std::int8_t APS5_VABI Latin1Access(UText* uText, std::int64_t index, std::int8_t forward) {
    auto text = Load<UText>(uText, __func__, "UText");
    const std::int64_t length = text.a;
    if (forward) {
        if (index < text.chunkNativeLimit && index >= text.chunkNativeStart) {
            text.chunkOffset = static_cast<std::int32_t>(index - text.chunkNativeStart);
            Store(uText, text, __func__, "UText");
            return 1;
        }
        if (index >= length && text.chunkNativeLimit == length) {
            text.chunkOffset = static_cast<std::int32_t>(index - text.chunkNativeStart);
            Store(uText, text, __func__, "UText");
            return 0;
        }
    } else {
        if (index <= text.chunkNativeLimit && index > text.chunkNativeStart) {
            text.chunkOffset = static_cast<std::int32_t>(index - text.chunkNativeStart);
            Store(uText, text, __func__, "UText");
            return 1;
        }
        if (!index && !text.chunkNativeStart) {
            text.chunkOffset = 0;
            Store(uText, text, __func__, "UText");
            return 0;
        }
    }
    if (forward) {
        text.chunkNativeStart = index;
        text.chunkNativeLimit = text.chunkNativeStart + UTextWithBufferInlineCapacity;
        if (text.chunkNativeLimit > length) text.chunkNativeLimit = length;
        text.chunkOffset = 0;
    } else {
        text.chunkNativeLimit = index;
        if (text.chunkNativeLimit > length) text.chunkNativeLimit = length;
        text.chunkNativeStart = text.chunkNativeLimit - UTextWithBufferInlineCapacity;
        if (text.chunkNativeStart < 0) text.chunkNativeStart = 0;
        text.chunkOffset = static_cast<std::int32_t>(index - text.chunkNativeStart);
    }
    text.chunkLength = static_cast<std::int32_t>(text.chunkNativeLimit - text.chunkNativeStart);
    if (text.chunkNativeStart < 0 || text.chunkLength < 0) NotImplemented_nid_no_patch(__func__);
    if (!text.context && text.chunkLength) throw std::invalid_argument(std::string(__func__) + ": null Latin-1 context");
    if (!text.chunkContents && text.chunkLength) throw std::invalid_argument(std::string(__func__) + ": null chunk buffer");
    CopyCharacters(const_cast<char16_t*>(text.chunkContents), static_cast<const std::uint8_t*>(text.context) + text.chunkNativeStart,
                   static_cast<std::size_t>(text.chunkLength), __func__);
    text.nativeIndexingLimit = text.chunkLength;
    Store(uText, text, __func__, "UText");
    return 1;
}

std::int32_t APS5_VABI Latin1Extract(UText* uText, std::int64_t start, std::int64_t limit, char16_t* destination, std::int32_t destinationCapacity,
                                      std::int32_t* status) {
    const auto text = Load<UText>(uText, __func__, "UText");
    std::int64_t length = text.a;
    std::int32_t local = Load<std::int32_t>(status, __func__, "status");
    if (Failure(local)) return 0;
    if (destinationCapacity < 0 || (!destination && destinationCapacity > 0)) {
        Store(status, IllegalArgumentError, __func__, "status");
        return 0;
    }
    if (start < 0 || start > limit || (limit - start) > std::numeric_limits<std::int32_t>::max()) {
        Store(status, IndexOutOfBoundsError, __func__, "status");
        return 0;
    }
    if (start > length) start = length;
    if (limit > length) limit = length;
    length = limit - start;
    if (!length) return 0;
    if (destination) {
        std::int32_t trimmedLength = static_cast<std::int32_t>(length);
        if (trimmedLength > destinationCapacity) trimmedLength = destinationCapacity;
        if (!text.context && trimmedLength) throw std::invalid_argument(std::string(__func__) + ": null Latin-1 context");
        CopyCharacters(destination, static_cast<const std::uint8_t*>(text.context) + start, static_cast<std::size_t>(trimmedLength), __func__);
    }
    if (length < destinationCapacity) {
        if (destination) Store(destination + length, char16_t{0}, __func__, "destination");
        if (local == StringNotTerminatedWarning) Store(status, ZeroError, __func__, "status");
    } else if (length == destinationCapacity)
        Store(status, StringNotTerminatedWarning, __func__, "status");
    else
        Store(status, BufferOverflowError, __func__, "status");
    return static_cast<std::int32_t>(length);
}

std::int64_t APS5_VABI Latin1MapOffsetToNative(const UText* uText) {
    const auto text = Load<UText>(uText, __func__, "UText");
    return text.chunkNativeStart + text.chunkOffset;
}

std::int32_t APS5_VABI Latin1MapNativeIndexToUTF16(const UText* uText, std::int64_t nativeIndex) {
    static_cast<void>(Load<UText>(uText, __func__, "UText"));
    return static_cast<std::int32_t>(nativeIndex);
}

void APS5_VABI Latin1Close(UText* uText) {
    if (!uText) throw std::invalid_argument(std::string(__func__) + ": null UText");
    Store(&uText->context, static_cast<const void*>(nullptr), __func__, "UText");
}

}

extern "C" {

Jsc::WtfAbi::UText* APS5_VABI _ZN3WTF23openLatin1UTextProviderEPNS_15UTextWithBufferEPKhjP10UErrorCode(
    Jsc::WtfAbi::UTextWithBuffer* textWithBuffer, const std::uint8_t* string, unsigned length, std::int32_t* status) {
    std::int32_t local = Load<std::int32_t>(status, __func__, "status");
    if (Failure(local)) return nullptr;
    if (!string || length > static_cast<unsigned>(std::numeric_limits<std::int32_t>::max())) {
        Store(status, IllegalArgumentError, __func__, "status");
        return nullptr;
    }
    if (!textWithBuffer) throw std::invalid_argument(std::string(__func__) + ": null UTextWithBuffer");
    Jsc::WtfAbi::UText* result = SetupText(&textWithBuffer->text, sizeof(textWithBuffer->buffer), local, __func__);
    if (Failure(local)) {
        Store(status, local, __func__, "status");
        return nullptr;
    }
    auto text = Load<Jsc::WtfAbi::UText>(result, __func__, "UText");
    text.context = string;
    text.a = length;
    text.pFuncs = &Latin1Funcs;
    text.chunkContents = static_cast<const char16_t*>(text.pExtra);
    Store(result, text, __func__, "UText");
    ClearChunk(text, __func__);
    return result;
}

}
