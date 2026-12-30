// Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/graphics/Color.cpp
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
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/Color.cpp
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/Color.cpp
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
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/ColorSpaceExports.hpp"
#include "prx/libSceNKWebKit/include/WebCoreExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/GuestValue.hpp"
#include "prx/libSceNKWebKit/src/ProgramColor.hpp"
#include "prx/libSceNKWebKit/src/RequiredWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WebCoreColorConversion.hpp"
#include "prx/libSceNKWebKit/src/WebCoreTypes.hpp"
#include <algorithm>
#include <atomic>
#include <bit>
#include <cerrno>
#include <cmath>
#include <cstdint>

namespace WebCore {

namespace {

constexpr std::uint8_t kColorSpaceSRGB = 17;

Color* StoreColor(Color* result, const Color& value, const char* function) {
    if (!GuestCopyOut_nid_no_patch(result, &value, sizeof(value))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return result;
}

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() { errno = saved; }
};

bool IsGuestWritable(void* address, std::size_t size) {
    const ErrnoGuard errnoGuard;
    const GuestArena::HostWrite guard(address, size);
    return guard.Open() && GuestWritable_nid_no_patch(address, size);
}

bool SameColor(const Color& a, const Color& b, const char* function) {
    if (!IsOutOfLine(a) && !IsOutOfLine(b)) return a.m_colorAndFlags == b.m_colorAndFlags;
    if (!IsOutOfLine(a) || !IsOutOfLine(b)) return false;
    if (!IsColorOf610() && (a.m_colorAndFlags >> 48) != (b.m_colorAndFlags >> 48)) return false;
    const StoredColor610 first = ReadStored(a, function);
    const StoredColor610 second = ReadStored(b, function);
    const bool isMissingEqual = NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616;
    const auto same = [isMissingEqual](float x, float y) { return x == y || (isMissingEqual && std::isnan(x) && std::isnan(y)); };
    return first.colorSpace == second.colorSpace && std::equal(std::begin(first.components), std::end(first.components), std::begin(second.components), same);
}

}  // namespace

static_assert(offsetof(StoredColor, refCount) == 0);

bool IsReleasable(const Color& color) {
    if (!IsOutOfLine(color)) return true;
    StoredColor* const stored = Stored(color);
    return reinterpret_cast<std::uintptr_t>(stored) % alignof(StoredColor) == 0 && IsGuestWritable(stored, sizeof(stored->refCount));
}

void Deref(const Color& color) {
    if (IsOutOfLine(color) && std::atomic_ref(Stored(color)->refCount).fetch_sub(1) == 1) _ZN3WTF8fastFreeEPv(Stored(color));
}

namespace {

void RequireWritableRefCount(const Color& c, const char* function) {
    if (!IsReleasable(c)) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

void Ref(const Color& c) {
    if (IsOutOfLine(c)) std::atomic_ref(Stored(c)->refCount).fetch_add(1);
}

void CopyConstruct(Color* self, const Color& other, const char* function) {
    Color source{};
    if (!GuestCopyIn_nid_no_patch(&source, &other, sizeof(source))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    RequireWritableRefCount(source, function);
    StoreColor(self, source, function);
    Ref(source);
}

void MoveConstruct(Color* self, Color& other, const char* function) {
    Color source{};
    if (!GuestCopyIn_nid_no_patch(&source, &other, sizeof(source))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    if (!IsGuestWritable(&other, sizeof(other))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    StoreColor(self, source, function);
    StoreColor(&other, InvalidColor(), function);
}

struct UnderlyingColor {
    bool isInline;
    std::uint8_t colorSpace;
    ColorComponentArray components;
};

UnderlyingColor Underlying(const Color* self, const char* function) {
    Color color{};
    if (!GuestCopyIn_nid_no_patch(&color, self, sizeof(color))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    if (!IsOutOfLine(color)) {
        const auto [red, green, blue, alpha] = InlineComponents(color);
        return {true, IsColorOf610() ? static_cast<std::uint8_t>(ColorSpace610::SRGB) : kColorSpaceSRGB, {red / 255.0f, green / 255.0f, blue / 255.0f, alpha / 255.0f}};
    }
    const StoredColor610 stored = ReadStored(color, function);
    return {false, stored.colorSpace, std::to_array(stored.components)};
}

SRGBA<float> APS5_VABI SameSRGB(const SRGBA<float>& color) {
    return color;
}

SRGBA<float> SRGB610(const UnderlyingColor& color) {
    return CallOnColor610(color.colorSpace, color.components, SameSRGB, _ZN7WebCore7toSRGBAERKNS_11LinearSRGBAIfEE, _ZN7WebCore7toSRGBAERKNS_9DisplayP3IfEE);
}

ColorComponentArray SRGBComponents(const UnderlyingColor& color, const char* function) {
    if (IsColorOf610()) {
        const auto [red, green, blue, alpha] = SRGB610(color);
        return {red, green, blue, alpha};
    }
    const auto srgb = ResolvedSRGB(color.colorSpace, color.components);
    if (!srgb) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return *srgb;
}

double FloatResult(float value) {
    return std::bit_cast<double>(static_cast<std::uint64_t>(std::bit_cast<std::uint32_t>(value)));
}

std::uint8_t ByteFromFloat(float value) {
    if (std::isnan(value)) return 0;
    return static_cast<std::uint8_t>(std::clamp(std::llround(value * 255.0f), 0ll, 255ll));
}

Color ScaledSRGBA(const ColorComponentArray& c, float multiplier) {
    return InlineColor({ByteFromFloat(multiplier * c[0]), ByteFromFloat(multiplier * c[1]), ByteFromFloat(multiplier * c[2]), ByteFromFloat(c[3])});
}

Color OutOfLineWithAlpha(const Color& color, float alpha, const char* function) {
    const UnderlyingColor source = Underlying(&color, function);
    const std::size_t size = IsColorOf610() ? sizeof(StoredColor610) : sizeof(StoredColor);
    auto* const stored = static_cast<StoredColor*>(_ZN3WTF10fastMallocEm(size));
    *stored = {1, {source.components[0], source.components[1], source.components[2], std::clamp(alpha, 0.0f, 1.0f)}};
    if (IsColorOf610()) {
        static_cast<StoredColor610*>(stored)->colorSpace = source.colorSpace;
        return Color{reinterpret_cast<std::uintptr_t>(stored)};
    }
    const std::uint64_t space = source.colorSpace < 20 ? source.colorSpace : kColorSpaceSRGB;
    return Color{reinterpret_cast<std::uintptr_t>(stored) | space << 56 | 12ULL << 48 | static_cast<std::uint64_t>(IsSemantic(color)) << 48};
}

}  // namespace
}  // namespace WebCore

extern "C" {
void APS5_VABI _ZN7WebCore5ColorC1EOS0_(WebCore::Color* self, WebCore::Color&& other) {
    WebCore::MoveConstruct(self, other, __func__);
}

void APS5_VABI _ZN7WebCore5ColorC2EOS0_(WebCore::Color* self, WebCore::Color&& other) {
    WebCore::MoveConstruct(self, other, __func__);
}

void APS5_VABI _ZN7WebCore5ColorC1ERKS0_(WebCore::Color* self, const WebCore::Color& other) {
    WebCore::CopyConstruct(self, other, __func__);
}

void APS5_VABI _ZN7WebCore5ColorC2ERKS0_(WebCore::Color* self, const WebCore::Color& other) {
    WebCore::CopyConstruct(self, other, __func__);
}

WebCore::Color* APS5_VABI _ZN7WebCore5ColoraSEOS0_(WebCore::Color* self, WebCore::Color&& other) {
    WebCore::Color target{};
    if (!GuestCopyIn_nid_no_patch(&target, self, sizeof(target))) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    WebCore::Color source{};
    if (!GuestCopyIn_nid_no_patch(&source, &other, sizeof(source))) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    if (WebCore::SameColor(target, source, __func__)) {
        return self;
    }
    if (!WebCore::IsGuestWritable(&other, sizeof(other))) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    WebCore::RequireWritableRefCount(target, __func__);
    WebCore::StoreColor(self, source, __func__);
    WebCore::StoreColor(&other, WebCore::InvalidColor(), __func__);
    WebCore::Deref(target);
    return self;
}

WebCore::Color* APS5_VABI _ZN7WebCore5ColoraSERKS0_(WebCore::Color* self, const WebCore::Color& other) {
    WebCore::Color target{};
    if (!GuestCopyIn_nid_no_patch(&target, self, sizeof(target))) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    WebCore::Color source{};
    if (!GuestCopyIn_nid_no_patch(&source, &other, sizeof(source))) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    if (WebCore::SameColor(target, source, __func__)) {
        return self;
    }
    WebCore::RequireWritableRefCount(target, __func__);
    WebCore::RequireWritableRefCount(source, __func__);
    WebCore::StoreColor(self, source, __func__);
    WebCore::Ref(source);
    WebCore::Deref(target);
    return self;
}

WebCore::Color* APS5_VABI _ZNK7WebCore5Color14colorWithAlphaEf(WebCore::Color* result, const WebCore::Color* self, float alpha) {
    WebCore::Color color{};
    if (!GuestCopyIn_nid_no_patch(&color, self, sizeof(color))) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    if (WebCore::IsOutOfLine(color)) {
        const WebCore::Color value = WebCore::OutOfLineWithAlpha(color, alpha, __func__);
        try {
            return WebCore::StoreColor(result, value, __func__);
        } catch (...) {
            WebCore::Deref(value);
            throw;
        }
    }
    auto components = WebCore::InlineComponents(color);
    components.alpha = static_cast<std::uint8_t>(std::clamp(static_cast<long>(std::lround(alpha * 255.0f)), 0l, 255l));
    return WebCore::StoreColor(result, WebCore::InlineColor(components, WebCore::IsSemantic(color)), __func__);
}

WebCore::Color* APS5_VABI _ZNK7WebCore5Color8darkenedEv(WebCore::Color* result, const WebCore::Color* self) {
    const auto color = WebCore::Underlying(self, __func__);
    if (color.isInline && color.components == WebCore::ColorComponentArray{1.0f, 1.0f, 1.0f, 1.0f}) {
        return WebCore::StoreColor(result, WebCore::InlineColor({171, 171, 171, 255}), __func__);
    }
    const auto srgb = WebCore::SRGBComponents(color, __func__);
    const float v = std::max({srgb[0], srgb[1], srgb[2]});
    const float multiplier = std::max(0.0f, (v - 0.33f) / v);
    return WebCore::StoreColor(result, WebCore::ScaledSRGBA(srgb, multiplier), __func__);
}

WebCore::Color* APS5_VABI _ZNK7WebCore5Color9lightenedEv(WebCore::Color* result, const WebCore::Color* self) {
    const auto color = WebCore::Underlying(self, __func__);
    if (color.isInline && color.components == WebCore::ColorComponentArray{0.0f, 0.0f, 0.0f, 1.0f}) {
        return WebCore::StoreColor(result, WebCore::InlineColor({84, 84, 84, 255}), __func__);
    }
    const auto srgb = WebCore::SRGBComponents(color, __func__);
    const float v = std::max({srgb[0], srgb[1], srgb[2]});
    if (v == 0.0f) {
        return WebCore::StoreColor(result, WebCore::InlineColor({84, 84, 84, WebCore::ByteFromFloat(color.components[3])}), __func__);
    }
    const float multiplier = std::min(1.0f, v + 0.33f) / v;
    return WebCore::StoreColor(result, WebCore::ScaledSRGBA(srgb, multiplier), __func__);
}

WebCore::ColorSpaceAndComponents* APS5_VABI _ZNK7WebCore5Color23colorSpaceAndComponentsEv(WebCore::ColorSpaceAndComponents* result, const WebCore::Color* self) {
    NKWebKit::RequireWebKitFrom610(__func__);
    NKWebKit::RequireWebKit610(__func__);
    const auto color = WebCore::Underlying(self, __func__);
    NKWebKit::StoreGuest(result, WebCore::ColorSpaceAndComponents{color.colorSpace, {}, color.components}, __func__);
    return result;
}

double APS5_VABI _ZNK7WebCore5Color9lightnessEv(const WebCore::Color* self) {
    const auto srgb = WebCore::SRGBComponents(WebCore::Underlying(self, __func__), __func__);
    const auto [minimum, maximum] = std::minmax({srgb[0], srgb[1], srgb[2]});
    if (WebCore::IsColorOf610()) return WebCore::FloatResult(0.5f * (maximum + minimum));
    return 0.5 * static_cast<double>(maximum + minimum);
}

double APS5_VABI _ZNK7WebCore5Color9luminanceEv(const WebCore::Color* self) {
    const auto color = WebCore::Underlying(self, __func__);
    if (WebCore::IsColorOf610()) {
        const auto linear = _ZN7WebCore13toLinearSRGBAERKNS_5SRGBAIfEE(WebCore::SRGB610(color));
        return WebCore::FloatResult(0.2126f * linear.red + 0.7152f * linear.green + 0.0722f * linear.blue);
    }
    return WebCore::RelativeLuminance(color.colorSpace, color.components);
}

}
