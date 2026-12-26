// Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/graphics/Color.h
/*
 * Copyright (C) 2003-2020 Apple Inc. All rights reserved.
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
 */
// Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/graphics/ExtendedColor.h
/*
 * Copyright (C) 2016 Apple Inc. All rights reserved.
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
 */
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/Color.h
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/Color.h
/*
 * Copyright (C) 2003-2021 Apple Inc. All rights reserved.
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
 */
#pragma once

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WebCoreTypes.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace WebCore {

struct StoredColor {
    std::uint32_t refCount;
    float components[4];
};

struct StoredColor610 : StoredColor {
    std::uint8_t colorSpace;
};

static_assert(sizeof(StoredColor) == 20);
static_assert(sizeof(StoredColor610) == 24);

enum class ColorSpace610 : std::uint8_t { SRGB, LinearRGB, DisplayP3 };

inline bool IsColorOf610() {
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610;
}

inline bool IsOutOfLine(const Color& color) {
    return IsColorOf610() ? !(color.m_colorAndFlags & 1) : color.m_colorAndFlags >> 51 & 1;
}

inline bool IsSemantic(const Color& color) {
    return IsColorOf610() ? (color.m_colorAndFlags & 5) == 5 : color.m_colorAndFlags >> 48 & 1;
}

inline bool UsesColorFunction(const Color& color) {
    return !IsColorOf610() && color.m_colorAndFlags >> 49 & 1;
}

inline StoredColor* Stored(const Color& color) {
    return reinterpret_cast<StoredColor*>(IsColorOf610() ? color.m_colorAndFlags : color.m_colorAndFlags & ((1ULL << 48) - 1));
}

inline StoredColor610 ReadStored(const Color& color, const char* function) {
    StoredColor610 stored{};
    const std::size_t size = IsColorOf610() ? sizeof(StoredColor610) : sizeof(StoredColor);
    if (!GuestCopyIn_nid_no_patch(&stored, Stored(color), size)) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    if (!IsColorOf610()) stored.colorSpace = static_cast<std::uint8_t>(color.m_colorAndFlags >> 56);
    return stored;
}

inline SRGBA<std::uint8_t> InlineComponents(const Color& color) {
    const auto rgba = static_cast<std::uint32_t>(IsColorOf610() ? color.m_colorAndFlags >> 32 : color.m_colorAndFlags);
    return {static_cast<std::uint8_t>(rgba >> 24), static_cast<std::uint8_t>(rgba >> 16), static_cast<std::uint8_t>(rgba >> 8), static_cast<std::uint8_t>(rgba)};
}

inline Color InlineColor(SRGBA<std::uint8_t> color, bool isSemantic = false) {
    const std::uint64_t rgba = static_cast<std::uint32_t>(color.red) << 24 | color.green << 16 | color.blue << 8 | color.alpha;
    if (IsColorOf610()) return Color{rgba << 32 | (isSemantic ? 7 : 3)};
    return Color{rgba | 17ULL << 56 | 1ULL << 50 | static_cast<std::uint64_t>(isSemantic) << 48};
}

inline Color InvalidColor() {
    return Color{IsColorOf610() ? 1ULL : 0ULL};
}

bool IsReleasable(const Color& color);
void Deref(const Color& color);

template<typename TResult>
TResult CallOnColor610(std::uint8_t colorSpace, const std::array<float, 4>& components, TResult (APS5_VABI* onSRGB)(const SRGBA<float>&), TResult (APS5_VABI* onLinearRGB)(const LinearSRGBA<float>&), TResult (APS5_VABI* onDisplayP3)(const DisplayP3<float>&)) {
    const auto [first, second, third, alpha] = components;
    switch (static_cast<ColorSpace610>(colorSpace)) {
        case ColorSpace610::LinearRGB:
            return onLinearRGB({first, second, third, alpha});
        case ColorSpace610::DisplayP3:
            return onDisplayP3({first, second, third, alpha});
        default:
            return onSRGB({first, second, third, alpha});
    }
}

}  // namespace WebCore
