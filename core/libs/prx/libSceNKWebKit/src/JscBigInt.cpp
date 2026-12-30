// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/runtime/JSBigInt.cpp#L1420-L1434
/*
 * Copyright (C) 2017 Caio Lima <ticaiolima@gmail.com>
 * Copyright (C) 2017-2021 Apple Inc. All rights reserved.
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
 * Parts of the implementation below:
 *
 * Copyright 2017 the V8 project authors. All rights reserved.
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 *
 *
 * Copyright (c) 2014 the Dart project authors.  Please see the AUTHORS file [1]
 * for details. All rights reserved. Use of this source code is governed by a
 * BSD-style license that can be found in the LICENSE file [2].
 *
 * [1] https://github.com/dart-lang/sdk/blob/master/AUTHORS
 * [2] https://github.com/dart-lang/sdk/blob/master/LICENSE
 *
 * Copyright 2009 The Go Authors. All rights reserved.
 * Use of this source code is governed by a BSD-style
 * license that can be found in the LICENSE file [3].
 *
 * [3] https://golang.org/LICENSE
 */
#include "prx/libSceNKWebKit/include/JscBigIntExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramBuiltBefore.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libc/include/General.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace {

struct BigIntLayout {
    std::size_t sign;
    std::size_t digits;
    bool inlineDigits;
};

BigIntLayout Layout() {
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610)
        return {12, 16, NKWebKit::ProgramBuiltBefore(0x03000000)};
    return {16, 24, false};
}

constexpr std::size_t LengthOffset = 8;
constexpr std::uint32_t MaxDigits = 1024 * 1024 / 64;

template<typename T>
T Read(const void* base, std::size_t offset) {
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    T value;
    if (!base || offset > UINTPTR_MAX - address ||
        !GuestCopyIn_nid_no_patch(&value, reinterpret_cast<const void*>(address + offset), sizeof(value)))
        throw std::invalid_argument("JSBigInt: unreadable field or digit");
    return value;
}

struct Digits {
    const void* base;
    std::size_t offset;

    std::uint64_t operator[](std::uint32_t index) const {
        return Read<std::uint64_t>(base, offset + index * sizeof(std::uint64_t));
    }
};

Digits DigitsOf(const void* cell, BigIntLayout layout) {
    if (layout.inlineDigits) return {cell, layout.digits};
    return {Read<const void*>(cell, layout.digits), 0};
}

}

extern "C" {

bool APS5_VABI _ZN3JSC8JSBigInt6equalsEPS0_S1_(const void* left, const void* right) {
    const auto layout = Layout();
    if ((Read<std::uint8_t>(left, layout.sign) != 0) != (Read<std::uint8_t>(right, layout.sign) != 0)) return false;
    const auto length = Read<std::uint32_t>(left, LengthOffset);
    if (length != Read<std::uint32_t>(right, LengthOffset)) return false;
    if (!length) return true;
    if (length > MaxDigits) throw std::invalid_argument("JSBigInt: digit count exceeds the WebKit limit");

    const auto leftDigits = DigitsOf(left, layout);
    const auto rightDigits = DigitsOf(right, layout);
    for (std::uint32_t i = 0; i < length; ++i) {
        if (leftDigits[i] != rightDigits[i]) return false;
    }
    return true;
}

bool APS5_VABI _ZN3JSC8JSBigInt13equalsToInt32Ei(const void* self, std::int32_t value) {
    const auto length = Read<std::uint32_t>(self, LengthOffset);
    if (!value) return !length;
    if (length != 1) return false;
    const auto layout = Layout();
    if ((Read<std::uint8_t>(self, layout.sign) != 0) != (value < 0)) return false;
    const std::uint64_t magnitude = value < 0 ? -static_cast<std::int64_t>(value) : value;
    return DigitsOf(self, layout)[0] == magnitude;
}

}
