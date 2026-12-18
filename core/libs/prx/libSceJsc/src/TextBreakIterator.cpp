/*
 * (C) 1999 Lars Knoll (knoll@kde.org)
 * Copyright (C) 2004-2016 Apple Inc. All rights reserved.
 * Copyright (C) 2007-2009 Torch Mobile, Inc.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 * Derived from Source/WTF/wtf/text/TextBreakIterator.cpp@c55364d53f971f63a709976f168d932d558b8909
 */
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
 * Derived from Source/WTF/wtf/text/icu/UTextProviderLatin1.cpp@c55364d53f971f63a709976f168d932d558b8909
 */

#include "prx/libSceJsc/include/TextBreakIteratorExports.hpp"
#include "prx/libc/include/General.hpp"

#include <unicode/ubrk.h>
#include <unicode/udata.h>
#include <unicode/ustring.h>
#include <unicode/utext.h>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

namespace Jsc {

const void* BreakIteratorCommonData();

}

namespace {

using Jsc::WtfAbi::AtomString;
using Jsc::WtfAbi::StringImpl;
using Jsc::WtfAbi::StringImplFlag8Bit;
using Jsc::WtfAbi::StringView;
using Jsc::WtfAbi::TextBreakIterator;
using Jsc::WtfAbi::TextBreakIteratorMode;

constexpr std::size_t UTextWithBufferInlineCapacity = 120;

struct UTextWithBuffer {
    UText text;
    UChar buffer[UTextWithBufferInlineCapacity];
};

bool CopyLatin1ToUtf16(UChar* dest, const std::uint8_t* source, unsigned length) {
    std::uint8_t scratch[UTextWithBufferInlineCapacity];
    unsigned offset = 0;
    while (offset < length) {
        const unsigned chunk = std::min<unsigned>(length - offset, static_cast<unsigned>(sizeof(scratch)));
        const int savedErrno = errno;
        const bool ok = GuestCopyIn_nid_no_patch(scratch, source + offset, chunk);
        errno = savedErrno;
        if (!ok) return false;
        for (unsigned i = 0; i < chunk; ++i) dest[offset + i] = scratch[i];
        offset += chunk;
    }
    return true;
}

template<typename T>
T ReadGuest(const T* source, const char* message) {
    if (!source) throw std::invalid_argument(message);
    T copy{};
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(&copy, source, sizeof(copy));
    errno = savedErrno;
    if (!ok) throw std::invalid_argument(message);
    return copy;
}

template<typename T>
std::vector<T> ReadGuestArray(const T* source, std::size_t count, const char* message) {
    if (!count) return {};
    if (!source) throw std::invalid_argument(message);
    std::vector<T> result(count);
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(result.data(), source, count * sizeof(T));
    errno = savedErrno;
    if (!ok) throw std::invalid_argument(message);
    return result;
}

UText* UTextLatin1Clone(UText*, const UText*, UBool, UErrorCode*);
std::int64_t UTextLatin1NativeLength(UText*);
UBool UTextLatin1Access(UText*, std::int64_t, UBool);
std::int32_t UTextLatin1Extract(UText*, std::int64_t, std::int64_t, UChar*, std::int32_t, UErrorCode*);
std::int64_t UTextLatin1MapOffsetToNative(const UText*);
std::int32_t UTextLatin1MapNativeIndexToUTF16(const UText*, std::int64_t);
void UTextLatin1Close(UText*);

const UTextFuncs UTextLatin1Funcs = {
    sizeof(UTextFuncs),
    0,
    0,
    0,
    UTextLatin1Clone,
    UTextLatin1NativeLength,
    UTextLatin1Access,
    UTextLatin1Extract,
    nullptr,
    nullptr,
    UTextLatin1MapOffsetToNative,
    UTextLatin1MapNativeIndexToUTF16,
    UTextLatin1Close,
    nullptr,
    nullptr,
    nullptr
};

UText* UTextLatin1Clone(UText* destination, const UText* source, UBool, UErrorCode* status) {
    if (U_FAILURE(*status)) return nullptr;
    UText* result = utext_setup(destination, static_cast<int32_t>(sizeof(UChar) * UTextWithBufferInlineCapacity), status);
    if (U_FAILURE(*status)) return destination;

    result->providerProperties = source->providerProperties;
    result->chunkNativeStart = source->chunkNativeStart;
    result->chunkNativeLimit = source->chunkNativeStart;
    result->nativeIndexingLimit = static_cast<std::int32_t>(source->chunkNativeStart);
    result->chunkOffset = 0;
    result->context = source->context;
    result->a = source->a;
    result->pFuncs = &UTextLatin1Funcs;
    result->chunkContents = static_cast<UChar*>(result->pExtra);
    std::memset(const_cast<UChar*>(result->chunkContents), 0, sizeof(UChar) * UTextWithBufferInlineCapacity);
    return result;
}

std::int64_t UTextLatin1NativeLength(UText* uText) {
    return uText->a;
}

UBool UTextLatin1Access(UText* uText, std::int64_t index, UBool forward) {
    const std::int64_t length = uText->a;
    if (index < 0) {
        index = 0;
    } else if (index > length) {
        index = length;
    }

    if (forward) {
        if (index < uText->chunkNativeLimit && index >= uText->chunkNativeStart) {
            uText->chunkOffset = static_cast<std::int32_t>(index - uText->chunkNativeStart);
            return 1;
        }
        if (index == length) {
            if (uText->chunkNativeLimit == length) {
                uText->chunkOffset = uText->chunkLength;
            } else {
                uText->chunkNativeStart = length;
                uText->chunkNativeLimit = length;
                uText->chunkLength = 0;
                uText->chunkOffset = 0;
                uText->nativeIndexingLimit = 0;
            }
            return 0;
        }
    } else {
        if (index <= uText->chunkNativeLimit && index > uText->chunkNativeStart) {
            uText->chunkOffset = static_cast<std::int32_t>(index - uText->chunkNativeStart);
            return 1;
        }
        if (!index) {
            if (!uText->chunkNativeStart) {
                uText->chunkOffset = 0;
            } else {
                uText->chunkNativeStart = 0;
                uText->chunkNativeLimit = 0;
                uText->chunkLength = 0;
                uText->chunkOffset = 0;
                uText->nativeIndexingLimit = 0;
            }
            return 0;
        }
    }

    const auto capacity = static_cast<std::int64_t>(UTextWithBufferInlineCapacity);
    if (forward) {
        uText->chunkNativeStart = index;
        uText->chunkNativeLimit = std::min(length, uText->chunkNativeStart + capacity);
        uText->chunkOffset = 0;
    } else {
        uText->chunkNativeLimit = index;
        uText->chunkNativeStart = std::max<std::int64_t>(0, uText->chunkNativeLimit - capacity);
        uText->chunkOffset = static_cast<std::int32_t>(index - uText->chunkNativeStart);
    }

    uText->chunkLength = static_cast<std::int32_t>(uText->chunkNativeLimit - uText->chunkNativeStart);
    if (!CopyLatin1ToUtf16(
            const_cast<UChar*>(uText->chunkContents),
            static_cast<const std::uint8_t*>(uText->context) + uText->chunkNativeStart,
            static_cast<unsigned>(uText->chunkLength))) {
        uText->chunkNativeLimit = uText->chunkNativeStart;
        uText->chunkLength = 0;
        uText->chunkOffset = 0;
        uText->nativeIndexingLimit = 0;
        return 0;
    }
    uText->nativeIndexingLimit = uText->chunkLength;
    return 1;
}

std::int32_t UTextLatin1Extract(UText* uText, std::int64_t start, std::int64_t limit, UChar* dest, std::int32_t destCapacity, UErrorCode* status) {
    if (U_FAILURE(*status)) return 0;
    if (destCapacity < 0 || (!dest && destCapacity > 0)) {
        *status = U_ILLEGAL_ARGUMENT_ERROR;
        return 0;
    }
    if (start < 0 || start > limit || (limit - start) > std::numeric_limits<std::int32_t>::max()) {
        *status = U_INDEX_OUTOFBOUNDS_ERROR;
        return 0;
    }

    const std::int64_t totalLength = uText->a;
    if (start > totalLength) start = totalLength;
    if (limit > totalLength) limit = totalLength;
    const std::int64_t length = limit - start;
    if (!length) return 0;

    if (dest) {
        std::int32_t trimmedLength = static_cast<std::int32_t>(length);
        if (trimmedLength > destCapacity) trimmedLength = destCapacity;
        if (!CopyLatin1ToUtf16(dest, static_cast<const std::uint8_t*>(uText->context) + start, static_cast<unsigned>(trimmedLength))) {
            *status = U_ILLEGAL_ARGUMENT_ERROR;
            return 0;
        }
    }

    if (length < destCapacity) {
        if (dest) dest[length] = 0;
        if (*status == U_STRING_NOT_TERMINATED_WARNING) *status = U_ZERO_ERROR;
    } else if (length == destCapacity) {
        *status = U_STRING_NOT_TERMINATED_WARNING;
    } else {
        *status = U_BUFFER_OVERFLOW_ERROR;
    }
    return static_cast<std::int32_t>(length);
}

std::int64_t UTextLatin1MapOffsetToNative(const UText* uText) {
    return uText->chunkNativeStart + uText->chunkOffset;
}

std::int32_t UTextLatin1MapNativeIndexToUTF16(const UText*, std::int64_t nativeIndex) {
    return static_cast<std::int32_t>(nativeIndex);
}

void UTextLatin1Close(UText* uText) {
    uText->context = nullptr;
}

UText* OpenLatin1UTextProvider(UTextWithBuffer* utWithBuffer, const std::uint8_t* string, unsigned length, UErrorCode* status) {
    if (U_FAILURE(*status)) return nullptr;
    if (!string || length > static_cast<unsigned>(std::numeric_limits<std::int32_t>::max())) {
        *status = U_ILLEGAL_ARGUMENT_ERROR;
        return nullptr;
    }
    UText* text = utext_setup(&utWithBuffer->text, static_cast<int32_t>(sizeof(utWithBuffer->buffer)), status);
    if (U_FAILURE(*status)) return nullptr;

    text->context = string;
    text->a = length;
    text->pFuncs = &UTextLatin1Funcs;
    text->chunkContents = static_cast<UChar*>(text->pExtra);
    std::memset(const_cast<UChar*>(text->chunkContents), 0, sizeof(UChar) * UTextWithBufferInlineCapacity);
    return text;
}

std::string ReadLocaleUtf8(StringImpl* implPtr, StringImpl& impl) {
    if (!implPtr || !impl.length) return {};
    if (!impl.data) throw std::invalid_argument("WTF::TextBreakIterator: null locale string data");
    if (impl.hashAndFlags & StringImplFlag8Bit) {
        const auto bytes = ReadGuestArray(static_cast<const std::uint8_t*>(impl.data), impl.length, "WTF::TextBreakIterator: unreadable 8-bit locale");
        std::string result;
        result.reserve(bytes.size());
        for (std::uint8_t ch : bytes) {
            if (ch < 0x80u) {
                result.push_back(static_cast<char>(ch));
            } else {
                result.push_back(static_cast<char>(0xC0u | (ch >> 6)));
                result.push_back(static_cast<char>(0x80u | (ch & 0x3Fu)));
            }
        }
        return result;
    }

    const auto units = ReadGuestArray(static_cast<const UChar*>(impl.data), impl.length, "WTF::TextBreakIterator: unreadable 16-bit locale");
    if (units.size() > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())) {
        throw std::invalid_argument("WTF::TextBreakIterator: locale exceeds INT32_MAX");
    }
    UErrorCode status = U_ZERO_ERROR;
    std::int32_t utf8Length = 0;
    u_strToUTF8(nullptr, 0, &utf8Length, units.data(), static_cast<std::int32_t>(units.size()), &status);
    if (status != U_BUFFER_OVERFLOW_ERROR && U_FAILURE(status)) {
        throw std::invalid_argument("WTF::TextBreakIterator: invalid UTF-16 locale");
    }
    std::string result(static_cast<std::size_t>(utf8Length), '\0');
    status = U_ZERO_ERROR;
    u_strToUTF8(result.data(), utf8Length, nullptr, units.data(), static_cast<std::int32_t>(units.size()), &status);
    if (U_FAILURE(status)) throw std::invalid_argument("WTF::TextBreakIterator: invalid UTF-16 locale");
    return result;
}

UBreakIteratorType BreakTypeForMode(TextBreakIteratorMode mode) {
    switch (mode) {
        case TextBreakIteratorMode::Line:
            return UBRK_LINE;
        case TextBreakIteratorMode::Caret:
        case TextBreakIteratorMode::Delete:
            return UBRK_CHARACTER;
    }
    throw std::invalid_argument("WTF::TextBreakIterator: invalid Mode");
}

void EnsureBreakIteratorData() {
    static std::once_flag once;
    static UErrorCode initStatus = U_ZERO_ERROR;
    std::call_once(once, [] {
        const void* data = Jsc::BreakIteratorCommonData();
        if (!data) {
            initStatus = U_INTERNAL_PROGRAM_ERROR;
            return;
        }
        udata_setCommonData(data, &initStatus);
    });
    if (U_FAILURE(initStatus)) {
        throw std::runtime_error("WTF::TextBreakIterator: udata_setCommonData failed");
    }
}

class LocaleRefGuard {
public:
    LocaleRefGuard() = default;
    LocaleRefGuard(const LocaleRefGuard&) = delete;
    LocaleRefGuard& operator=(const LocaleRefGuard&) = delete;

    ~LocaleRefGuard() {
        if (!implPtr_) return;
        unsigned currentRefCount = 0;
        const int savedErrno = errno;
        const bool readOk = GuestCopyIn_nid_no_patch(&currentRefCount, &implPtr_->refCount, sizeof(currentRefCount));
        if (readOk && !(currentRefCount & 1u) && currentRefCount >= 2u) {
            const unsigned nextRefCount = currentRefCount - 2u;
            const bool writable = GuestWritable_nid_no_patch(&implPtr_->refCount, sizeof(implPtr_->refCount));
            if (writable) {
                (void)GuestCopyOut_nid_no_patch(&implPtr_->refCount, &nextRefCount, sizeof(nextRefCount));
            }
        }
        errno = savedErrno;
    }

    void Retain(StringImpl* implPtr, const StringImpl& impl) {
        if (!implPtr || (impl.refCount & 1u)) return;
        const unsigned nextRefCount = impl.refCount + 2u;
        const int savedErrno = errno;
        const bool writable = GuestWritable_nid_no_patch(&implPtr->refCount, sizeof(implPtr->refCount));
        const bool ok = writable && GuestCopyOut_nid_no_patch(&implPtr->refCount, &nextRefCount, sizeof(nextRefCount));
        errno = savedErrno;
        if (!ok) throw std::invalid_argument("WTF::TextBreakIterator: unwritable locale StringImpl");
        implPtr_ = implPtr;
    }

    void ReleaseOwnership() {
        implPtr_ = nullptr;
    }

private:
    StringImpl* implPtr_ = nullptr;
};

}

extern "C" {

void APS5_VABI _ZN3WTF17TextBreakIteratorC1ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
    TextBreakIterator* self,
    StringView string,
    TextBreakIteratorMode mode,
    const AtomString* locale) {
    if (!self) throw std::invalid_argument("WTF::TextBreakIterator: null self");
    const int savedErrno = errno;
    const bool writable = GuestWritable_nid_no_patch(self, sizeof(*self));
    errno = savedErrno;
    if (!writable) throw std::invalid_argument("WTF::TextBreakIterator: unwritable self");

    if (string.length > static_cast<unsigned>(std::numeric_limits<std::int32_t>::max())) {
        throw std::invalid_argument("WTF::TextBreakIterator: string length exceeds INT32_MAX");
    }
    if (string.length && !string.characters) {
        throw std::invalid_argument("WTF::TextBreakIterator: null characters with nonzero length");
    }
    if (string.length) {
        const std::size_t length = static_cast<std::size_t>(string.length);
        if (!string.is8Bit && length > std::numeric_limits<std::size_t>::max() / sizeof(UChar)) {
            throw std::invalid_argument("WTF::TextBreakIterator: 16-bit string byte length overflow");
        }
        const std::size_t byteLength = string.is8Bit ? length : length * sizeof(UChar);
        const int readErrno = errno;
        const bool readable = GuestReadable_nid_no_patch(string.characters, byteLength);
        errno = readErrno;
        if (!readable) {
            throw std::invalid_argument(string.is8Bit
                ? "WTF::TextBreakIterator: unreadable 8-bit string"
                : "WTF::TextBreakIterator: unreadable 16-bit string");
        }
    }

    const UBreakIteratorType type = BreakTypeForMode(mode);
    const AtomString localeCopy = ReadGuest(locale, "WTF::TextBreakIterator: null or unreadable locale");
    StringImpl localeImpl{};
    if (localeCopy.impl) {
        localeImpl = ReadGuest(localeCopy.impl, "WTF::TextBreakIterator: unreadable locale StringImpl");
    }
    const std::string localeUtf8 = ReadLocaleUtf8(localeCopy.impl, localeImpl);

    EnsureBreakIteratorData();

    UErrorCode status = U_ZERO_ERROR;
    const UChar* initialText = string.is8Bit ? nullptr : static_cast<const UChar*>(string.characters);
    const std::int32_t initialLength = string.is8Bit ? 0 : static_cast<std::int32_t>(string.length);
    std::unique_ptr<UBreakIterator, decltype(&ubrk_close)> iteratorGuard(
        ubrk_open(type, localeUtf8.c_str(), initialText, initialLength, &status),
        ubrk_close);
    if (!iteratorGuard || U_FAILURE(status)) {
        throw std::runtime_error("WTF::TextBreakIterator: ubrk_open failed");
    }

    if (string.is8Bit && string.length) {
        UTextWithBuffer textLocal{};
        textLocal.text = UTEXT_INITIALIZER;
        textLocal.text.extraSize = static_cast<std::int32_t>(sizeof(textLocal.buffer));
        textLocal.text.pExtra = textLocal.buffer;

        UErrorCode utextStatus = U_ZERO_ERROR;
        std::unique_ptr<UText, decltype(&utext_close)> textGuard(
            OpenLatin1UTextProvider(&textLocal, static_cast<const std::uint8_t*>(string.characters), string.length, &utextStatus),
            utext_close);
        if (!textGuard || U_FAILURE(utextStatus)) {
            throw std::runtime_error("WTF::TextBreakIterator: openLatin1UTextProvider failed");
        }

        UErrorCode setStatus = U_ZERO_ERROR;
        ubrk_setUText(iteratorGuard.get(), textGuard.get(), &setStatus);
        if (U_FAILURE(setStatus)) {
            throw std::runtime_error("WTF::TextBreakIterator: ubrk_setUText failed");
        }
    }

    LocaleRefGuard localeGuard;
    localeGuard.Retain(localeCopy.impl, localeImpl);

    TextBreakIterator result{};
    result.backing.iterator = iteratorGuard.get();
    result.backing.index = 0;
    result.mode = mode;
    result.locale = localeCopy;

    const int outErrno = errno;
    const bool outOk = GuestCopyOut_nid_no_patch(self, &result, sizeof(result));
    errno = outErrno;
    if (!outOk) {
        throw std::invalid_argument("WTF::TextBreakIterator: failed to write self");
    }

    localeGuard.ReleaseOwnership();
    (void)iteratorGuard.release();
}

void APS5_VABI _ZN3WTF17TextBreakIteratorC2ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(
    TextBreakIterator* self,
    StringView string,
    TextBreakIteratorMode mode,
    const AtomString* locale) {
    _ZN3WTF17TextBreakIteratorC1ENS_10StringViewENS0_4ModeERKNS_10AtomStringE(self, string, mode, locale);
}

}
