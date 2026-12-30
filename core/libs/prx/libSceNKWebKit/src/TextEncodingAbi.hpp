/*
 * Copyright (C) 2004-2017 Apple Inc. All rights reserved.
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
 * https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/text/TextEncoding.h
 */

#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstddef>
#include <cstdint>

namespace WebCore {

struct TextEncoding {
    const void* const* vtable;
    const char* name;
    char16_t backslashAsCurrencySymbol;
};

struct EncodedBytes {
    std::uint8_t* buffer;
    unsigned capacity;
    unsigned size;
};

using EncodeForURLParsing = EncodedBytes* (APS5_VABI*)(EncodedBytes*, const TextEncoding*, NKWebKit::WtfAbi::StringView);

static_assert(sizeof(TextEncoding) == 24);
static_assert(alignof(TextEncoding) == 8);
static_assert(offsetof(TextEncoding, vtable) == 0);
static_assert(offsetof(TextEncoding, name) == 8);
static_assert(offsetof(TextEncoding, backslashAsCurrencySymbol) == 16);
static_assert(sizeof(EncodedBytes) == 16);
static_assert(offsetof(EncodedBytes, buffer) == 0);
static_assert(offsetof(EncodedBytes, capacity) == 8);
static_assert(offsetof(EncodedBytes, size) == 12);

}  // namespace WebCore
