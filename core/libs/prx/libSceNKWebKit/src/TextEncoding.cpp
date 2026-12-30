/*
 * Copyright (C) 2004-2019 Apple Inc. All rights reserved.
 * Copyright (C) 2006 Alexey Proskuryakov <ap@nypop.com>
 * Copyright (C) 2007-2009 Torch Mobile, Inc.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/text/TextEncoding.cpp
 */

/*
 * Copyright (C) 2004-2020 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/PAL/pal/text/TextCodecUTF8.cpp
 */

#include "prx/libSceNKWebKit/include/TextEncodingExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfVector.hpp"
#include "prx/libc/include/General.hpp"

#include <unicode/utf16.h>
#include <unicode/utf8.h>

#include <limits>
#include <memory>
#include <stdexcept>

namespace {

using NKWebKit::WtfAbi::StringView;
using NKWebKit::WtfAbi::StringViewWithUnderlyingString;
using WebCore::EncodedBytes;
using WebCore::TextEncoding;
using Bytes = NKWebKit::WtfAbi::Vector<std::uint8_t>;

constexpr char utf8Name[] = "UTF-8";
constexpr unsigned maxUnits = std::numeric_limits<unsigned>::max() / 3;

Bytes EncodeUTF8(StringView view) {
    if (view.length > maxUnits) throw std::length_error("UTF-8 vector exceeds maximum capacity");
    Bytes bytes(view.length * 3);
    if (view.is8Bit) {
        auto* characters = static_cast<const std::uint8_t*>(view.data);
        for (unsigned i = 0; i < view.length; ++i)
            U8_APPEND_UNSAFE(bytes.buffer, bytes.size, characters[i]);
    } else {
        auto* characters = static_cast<const char16_t*>(view.data);
        for (unsigned i = 0; i < view.length;) {
            UChar32 point;
            U16_NEXT(characters, i, view.length, point);
            U8_APPEND_UNSAFE(bytes.buffer, bytes.size, point);
        }
    }
    return bytes;
}

Bytes EncodeQuery(StringView view) {
    const bool normalize = !view.is8Bit && NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610;
    const unsigned limit = normalize ? std::numeric_limits<std::int32_t>::max() : maxUnits;
    if (view.length > limit) throw std::length_error("URL text exceeds maximum length");
    const std::size_t size = view.length * (view.is8Bit ? sizeof(std::uint8_t) : sizeof(char16_t));
    alignas(char16_t) std::byte local[256];
    std::unique_ptr<std::byte[]> heap;
    if (size > sizeof(local)) {
        if (!GuestReadable_nid_no_patch(view.data, size)) throw std::invalid_argument("unreadable URL text");
        heap = std::make_unique_for_overwrite<std::byte[]>(size);
    }
    auto* copy = heap ? heap.get() : local;
    if (!GuestCopyIn_nid_no_patch(copy, view.data, size)) throw std::invalid_argument("unreadable URL text");
    view.data = copy;
    if (!normalize) return EncodeUTF8(view);

    using Normalized = StringViewWithUnderlyingString;
    alignas(Normalized) std::byte storage[sizeof(Normalized)];
    auto* value = static_cast<Normalized*>(_ZN3WTF13normalizedNFCENS_10StringViewE(storage, view));
    auto destroy = [](Normalized* result) { std::destroy_at(result); };
    std::unique_ptr<Normalized, decltype(destroy)> normalized(value, destroy);
    return EncodeUTF8(normalized->view);
}

EncodedBytes* APS5_VABI EncodeForURLParsing(EncodedBytes* result, const TextEncoding* self, StringView view) {
    TextEncoding encoding;
    if (!GuestCopyIn_nid_no_patch(&encoding, self, sizeof(encoding))) throw std::invalid_argument("unreadable TextEncoding");
    if (encoding.name && encoding.name != utf8Name) throw std::invalid_argument("unknown TextEncoding atom");
    Bytes bytes;
    if (encoding.name && view.length) bytes = EncodeQuery(view);
    const EncodedBytes output{bytes.buffer, bytes.capacity, bytes.size};
    if (!GuestCopyOut_nid_no_patch(result, &output, sizeof(output))) throw std::invalid_argument("unwritable URL byte vector");
    bytes.buffer = nullptr;
    return result;
}

void APS5_VABI CompleteTextEncodingDestructor(TextEncoding*) {
}

void APS5_VABI RejectStaticTextEncodingDeletion(TextEncoding*) {
    throw std::invalid_argument("cannot delete a static TextEncoding");
}

const void* const* EncodingVtable() {
    static const void* const table[] = {
        reinterpret_cast<const void*>(&EncodeForURLParsing),
        reinterpret_cast<const void*>(&CompleteTextEncodingDestructor),
        reinterpret_cast<const void*>(&RejectStaticTextEncodingDeletion),
    };
    return table;
}

}  // namespace

extern "C" {

const WebCore::TextEncoding* APS5_VABI _ZN7WebCore12UTF8EncodingEv() {
    static const WebCore::TextEncoding encoding{EncodingVtable(), utf8Name, u'\\'};
    return &encoding;
}

const WebCore::TextEncoding* APS5_VABI _ZN7WebCore21WindowsLatin1EncodingEv() {
    static const WebCore::TextEncoding encoding{EncodingVtable(), nullptr, u'\\'};
    return &encoding;
}

}
