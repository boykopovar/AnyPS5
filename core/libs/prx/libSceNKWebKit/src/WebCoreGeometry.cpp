// Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/graphics/GeometryUtilities.cpp
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/GeometryUtilities.cpp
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

// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/GeometryUtilities.cpp
/*
 * Copyright (C) 2014-2023 Apple Inc. All rights reserved.
 * Copyright (C) 2013 Google Inc. All rights reserved.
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

// Derived from Source/WebCore/platform/graphics/texmap/TextureMapperBackingStore.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 Copyright (C) 2012 Nokia Corporation and/or its subsidiary(-ies)

 This library is free software; you can redistribute it and/or
 modify it under the terms of the GNU Library General Public
 License as published by the Free Software Foundation; either
 version 2 of the License, or (at your option) any later version.

 This library is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 Library General Public License for more details.

 You should have received a copy of the GNU Library General Public License
 along with this library; see the file COPYING.LIB.  If not, write to
 the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 Boston, MA 02110-1301, USA.
 */

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/WebCoreExports.hpp"
#include "prx/libSceNKWebKit/src/WebCoreLayoutUnit.hpp"
#include "prx/libSceNKWebKit/src/ProgramFloatTypes.hpp"
#include "prx/libSceNKWebKit/src/ProgramFormExport.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>

namespace WebCore {

namespace {

int TruncateToIntegerOrMin(float value) {
    if (!(value >= -2147483648.0f && value < 2147483648.0f)) {
        return std::numeric_limits<int>::min();
    }
    return static_cast<int>(value);
}

bool AreEssentiallyEqual(float u, float v) {
    if (u == v) {
        return true;
    }
    float delta = std::abs(u - v);
    float eps = std::numeric_limits<float>::epsilon();
    auto safeDiv = [](float num, float den) {
        if (std::abs(num) < std::abs(den) * std::numeric_limits<float>::max()) {
            return num / den;
        }
        return std::numeric_limits<float>::max();
    };
    return safeDiv(delta, std::abs(u)) <= eps && safeDiv(delta, std::abs(v)) <= eps;
}

template <typename T>
T LoadGuest(const T* source, const char* function) {
    T value;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(T))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return value;
}

template <typename T>
void StoreGuest(T* destination, const T& value, const char* function) {
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(T))) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

float FindSlope(const FloatPoint& first, const FloatPoint& second, float& offset) {
    if (second.m_x == first.m_x) return std::numeric_limits<float>::infinity();
    const float slope = (second.m_y - first.m_y) / (second.m_x - first.m_x);
    offset = first.m_y - slope * first.m_x;
    return slope;
}

bool IsPointInTriangle(const FloatPoint& p, const FloatPoint& t1, const FloatPoint& t2, const FloatPoint& t3) {
    float v0x = t3.m_x - t1.m_x;
    float v0y = t3.m_y - t1.m_y;
    float v1x = t2.m_x - t1.m_x;
    float v1y = t2.m_y - t1.m_y;
    float v2x = p.m_x - t1.m_x;
    float v2y = p.m_y - t1.m_y;

    float dot00 = v0x * v0x + v0y * v0y;
    float dot01 = v0x * v1x + v0y * v1y;
    float dot02 = v0x * v2x + v0y * v2y;
    float dot11 = v1x * v1x + v1y * v1y;
    float dot12 = v1x * v2x + v1y * v2y;

    float denom = dot00 * dot11 - dot01 * dot01;
    if (denom == 0.0f) {
        return false;
    }
    float invDenom = 1.0f / denom;
    float u = (dot11 * dot02 - dot01 * dot12) * invDenom;
    float v = (dot00 * dot12 - dot01 * dot02) * invDenom;
    return (u >= 0.0f) && (v >= 0.0f) && (u + v <= 1.0f);
}

bool EllipseContainsPoint(const FloatPoint& center, float rx, float ry, const FloatPoint& point) {
    if (rx <= 0.0f || ry <= 0.0f) {
        return false;
    }
    FloatPoint transformed{point.m_x - center.m_x, point.m_y - center.m_y};
    if (transformed.m_x < -rx || transformed.m_x > rx || transformed.m_y < -ry || transformed.m_y > ry) {
        return false;
    }
    transformed.m_x *= ry;
    transformed.m_y *= rx;
    float radius = rx * ry;
    if (std::abs(transformed.m_x) + std::abs(transformed.m_y) <= radius) {
        return true;
    }
    return (transformed.m_x * transformed.m_x + transformed.m_y * transformed.m_y) <= (radius * radius);
}

bool IsRoundedRectRenderable(const RoundedRect& rr) {
    int w = rr.m_rect.m_size.m_width.m_value;
    int h = rr.m_rect.m_size.m_height.m_value;
    int tlw = rr.m_radii.m_topLeft.m_width.m_value;
    int tlh = rr.m_radii.m_topLeft.m_height.m_value;
    int trw = rr.m_radii.m_topRight.m_width.m_value;
    int trh = rr.m_radii.m_topRight.m_height.m_value;
    int blw = rr.m_radii.m_bottomLeft.m_width.m_value;
    int blh = rr.m_radii.m_bottomLeft.m_height.m_value;
    int brw = rr.m_radii.m_bottomRight.m_width.m_value;
    int brh = rr.m_radii.m_bottomRight.m_height.m_value;
    auto saturatedSum = [](int a, int b) {
        return static_cast<int>(std::min<std::int64_t>(static_cast<std::int64_t>(a) + b, std::numeric_limits<int>::max()));
    };
    return tlw >= 0 && tlh >= 0 && blw >= 0 && blh >= 0
        && trw >= 0 && trh >= 0 && brw >= 0 && brh >= 0
        && saturatedSum(tlw, trw) <= w && saturatedSum(blw, brw) <= w
        && saturatedSum(tlh, blh) <= h && saturatedSum(trh, brh) <= h;
}

int LayoutMaxX(const LayoutRect& rect) {
    return SaturatedSum(rect.m_location.m_x.m_value, rect.m_size.m_width.m_value);
}

int LayoutMaxY(const LayoutRect& rect) {
    return SaturatedSum(rect.m_location.m_y.m_value, rect.m_size.m_height.m_value);
}

bool LayoutRectContains(const LayoutRect& rect, const LayoutRect& other) {
    return rect.m_location.m_x.m_value <= other.m_location.m_x.m_value
        && LayoutMaxX(rect) >= LayoutMaxX(other)
        && rect.m_location.m_y.m_value <= other.m_location.m_y.m_value
        && LayoutMaxY(rect) >= LayoutMaxY(other);
}

float LayoutToFloat(int value) {
    return static_cast<float>(value) / 64.0f;
}

template <typename TRect>
void SetLocationAndSizeFromEdges(TRect& rect, float left, float top, float right, float bottom) {
    rect.m_location = {left, top};
    rect.m_size.m_width = right - left;
    rect.m_size.m_height = bottom - top;
}

template <typename TRect>
void Unite(TRect& self, const TRect& other) {
    if (other.m_size.m_width <= 0.0f || other.m_size.m_height <= 0.0f) {
        return;
    }
    if (self.m_size.m_width <= 0.0f || self.m_size.m_height <= 0.0f) {
        self = other;
        return;
    }
    float minX = std::min(self.m_location.m_x, other.m_location.m_x);
    float minY = std::min(self.m_location.m_y, other.m_location.m_y);
    float maxX = std::max(self.m_location.m_x + self.m_size.m_width, other.m_location.m_x + other.m_size.m_width);
    float maxY = std::max(self.m_location.m_y + self.m_size.m_height, other.m_location.m_y + other.m_size.m_height);
    SetLocationAndSizeFromEdges(self, minX, minY, maxX, maxY);
}

template <typename TSize>
TSize APS5_VABI ConstrainedBetween(const TSize* guestSelf, const TSize& guestMin, const TSize& guestMax) {
    constexpr const char* function = "_ZNK7WebCore9FloatSize18constrainedBetweenERKS0_S2_";
    const auto self = LoadGuest(guestSelf, function);
    const auto min = LoadGuest(&guestMin, function);
    const auto max = LoadGuest(&guestMax, function);
    return TSize{
        std::max(min.m_width, std::min(max.m_width, self.m_width)),
        std::max(min.m_height, std::min(max.m_height, self.m_height))
    };
}

template <typename TRect>
TRect APS5_VABI UnionRect(const NKWebKit::WtfAbi::Vector<TRect>& rects) {
    constexpr const char* function = "_ZN7WebCore9unionRectERKN3WTF6VectorINS_9FloatRectELm0ENS0_15CrashOnOverflowELm16ENS0_10FastMallocEEE";
    TRect result;
    for (const auto& rect : rects) {
        Unite(result, LoadGuest(&rect, function));
    }
    return result;
}

}  // namespace
}  // namespace WebCore

extern "C" {
bool APS5_VABI _ZN7WebCore16findIntersectionERKNS_10FloatPointES2_S2_S2_RS0_(
    const WebCore::FloatPoint* guestP1, const WebCore::FloatPoint* guestP2, const WebCore::FloatPoint* guestD1,
    const WebCore::FloatPoint* guestD2, WebCore::FloatPoint* intersection) {
    const auto p1 = WebCore::LoadGuest(guestP1, __func__);
    const auto p2 = WebCore::LoadGuest(guestP2, __func__);
    const auto d1 = WebCore::LoadGuest(guestD1, __func__);
    const auto d2 = WebCore::LoadGuest(guestD2, __func__);

    WebCore::FloatPoint result;
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616) {
        const float px = p2.m_x - p1.m_x;
        const float py = p2.m_y - p1.m_y;
        const float dx = d2.m_x - d1.m_x;
        const float dy = d2.m_y - d1.m_y;
        const float denominator = px * dy - py * dx;
        if (denominator == 0) return false;

        const float parameter = ((d1.m_x - p1.m_x) * dy - (d1.m_y - p1.m_y) * dx) / denominator;
        result = {p1.m_x + parameter * px, p1.m_y + parameter * py};
    } else {
        float pOffset = 0;
        float dOffset = 0;
        const float pSlope = WebCore::FindSlope(p1, p2, pOffset);
        const float dSlope = WebCore::FindSlope(d1, d2, dOffset);
        if (dSlope == pSlope) return false;

        if (pSlope == std::numeric_limits<float>::infinity()) {
            result = {p1.m_x, dSlope * p1.m_x + dOffset};
        } else if (dSlope == std::numeric_limits<float>::infinity()) {
            result = {d1.m_x, pSlope * d1.m_x + pOffset};
        } else {
            const float x = (dOffset - pOffset) / (pSlope - dSlope);
            result = {x, pSlope * x + pOffset};
        }
    }

    WebCore::StoreGuest(intersection, result, __func__);
    return true;
}

WebCore::FloatPoint APS5_VABI _ZN7WebCore10FloatPoint15narrowPrecisionEdd(double x, double y) {
    return WebCore::FloatPoint{static_cast<float>(x), static_cast<float>(y)};
}

void APS5_VABI _ZN7WebCore10FloatPoint9normalizeEv(WebCore::FloatPoint* guestSelf) {
    auto selfValue = WebCore::LoadGuest(guestSelf, __func__);
    auto* self = &selfValue;
    float length = std::hypot(self->m_x, self->m_y);
    if (length != 0.0f) {
        self->m_x /= length;
        self->m_y /= length;
    }
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore10FloatPointC1ERKNS_8IntPointE(WebCore::FloatPoint* guestSelf, const WebCore::IntPoint& guestP) {
    WebCore::FloatPoint selfValue{};
    auto* self = &selfValue;
    const auto p = WebCore::LoadGuest(&guestP, __func__);
    self->m_x = static_cast<float>(p.m_x);
    self->m_y = static_cast<float>(p.m_y);
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore10FloatPointC2ERKNS_8IntPointE(WebCore::FloatPoint* guestSelf, const WebCore::IntPoint& guestP) {
    WebCore::FloatPoint selfValue{};
    auto* self = &selfValue;
    const auto p = WebCore::LoadGuest(&guestP, __func__);
    self->m_x = static_cast<float>(p.m_x);
    self->m_y = static_cast<float>(p.m_y);
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

WebCore::FloatPoint APS5_VABI _ZNK7WebCore10FloatPoint15matrixTransformERKNS_15AffineTransformE(
    const WebCore::FloatPoint* guestSelf, const WebCore::AffineTransform& guestT) {
    const auto selfValue = WebCore::LoadGuest(guestSelf, __func__);
    const auto* self = &selfValue;
    const auto t = WebCore::LoadGuest(&guestT, __func__);
    double x = static_cast<double>(self->m_x);
    double y = static_cast<double>(self->m_y);
    double newX = t.m_transform[0] * x + t.m_transform[2] * y + t.m_transform[4];
    double newY = t.m_transform[1] * x + t.m_transform[3] * y + t.m_transform[5];
    return WebCore::FloatPoint{static_cast<float>(newX), static_cast<float>(newY)};
}

WebCore::FloatPoint APS5_VABI _ZNK7WebCore10FloatPoint15matrixTransformERKNS_20TransformationMatrixE(
    const WebCore::FloatPoint* guestSelf, const WebCore::TransformationMatrix& guestT) {
    const auto selfValue = WebCore::LoadGuest(guestSelf, __func__);
    const auto* self = &selfValue;
    const auto t = WebCore::LoadGuest(&guestT, __func__);
    double x = static_cast<double>(self->m_x);
    double y = static_cast<double>(self->m_y);
    double resultX = t.m_matrix[3][0] + x * t.m_matrix[0][0] + y * t.m_matrix[1][0];
    double resultY = t.m_matrix[3][1] + x * t.m_matrix[0][1] + y * t.m_matrix[1][1];
    double w = t.m_matrix[3][3] + x * t.m_matrix[0][3] + y * t.m_matrix[1][3];
    if (w != 1.0 && w != 0.0) {
        resultX /= w;
        resultY /= w;
    }
    return WebCore::FloatPoint{static_cast<float>(resultX), static_cast<float>(resultY)};
}

WebCore::FloatPoint APS5_VABI _ZNK7WebCore10FloatPoint18constrainedBetweenERKS0_S2_(
    const WebCore::FloatPoint* guestSelf, const WebCore::FloatPoint& guestMin, const WebCore::FloatPoint& guestMax) {
    const auto selfValue = WebCore::LoadGuest(guestSelf, __func__);
    const auto* self = &selfValue;
    const auto min = WebCore::LoadGuest(&guestMin, __func__);
    const auto max = WebCore::LoadGuest(&guestMax, __func__);
    return WebCore::FloatPoint{
        std::max(min.m_x, std::min(max.m_x, self->m_x)),
        std::max(min.m_y, std::min(max.m_y, self->m_y))
    };
}

[[gnu::used]] const void* APS5_VABI FloatSizeConstrainedBetween_nid_no_patch() {
    return NKWebKit::ProgramForm(WebCore::ConstrainedBetween<WebCore::FloatSize>, WebCore::ConstrainedBetween<WebCore::FloatSize613>);
}

__asm__(".text\n.p2align 4\n" APS5_ASM_FUNCTION("_ZNK7WebCore9FloatSize18constrainedBetweenERKS0_S2_")
        NKWEBKIT_JUMP_TO_PROGRAM_FORM("FloatSizeConstrainedBetween_nid_no_patch")
        APS5_ASM_FUNCTION_END("_ZNK7WebCore9FloatSize18constrainedBetweenERKS0_S2_"));

bool APS5_VABI _ZNK7WebCore9FloatSize6isZeroEv(const WebCore::FloatSize* guestSelf) {
    const auto selfValue = WebCore::LoadProgramFloats(guestSelf, __func__);
    const auto* self = &selfValue;
    return std::abs(self->m_width) < std::numeric_limits<float>::epsilon()
        && std::abs(self->m_height) < std::numeric_limits<float>::epsilon();
}

void APS5_VABI _ZN7WebCore9FloatRect5scaleEff(WebCore::FloatRect* guestSelf, float sx, float sy) {
    auto selfValue = WebCore::LoadProgramFloats(guestSelf, __func__);
    auto* self = &selfValue;
    self->m_location.m_x *= sx;
    self->m_location.m_y *= sy;
    self->m_size.m_width *= sx;
    self->m_size.m_height *= sy;
    WebCore::StoreProgramFloats(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore9FloatRect5uniteERKS0_(WebCore::FloatRect* guestSelf, const WebCore::FloatRect& guestOther) {
    auto selfValue = WebCore::LoadProgramFloats(guestSelf, __func__);
    const auto other = WebCore::LoadProgramFloats(&guestOther, __func__);
    WebCore::Unite(selfValue, other);
    WebCore::StoreProgramFloats(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore9FloatRect6extendERKNS_10FloatPointE(WebCore::FloatRect* guestSelf, const WebCore::FloatPoint& guestP) {
    auto selfValue = WebCore::LoadProgramFloats(guestSelf, __func__);
    auto* self = &selfValue;
    const auto p = WebCore::LoadGuest(&guestP, __func__);
    float minX = std::min(self->m_location.m_x, p.m_x);
    float minY = std::min(self->m_location.m_y, p.m_y);
    float maxX = std::max(self->m_location.m_x + self->m_size.m_width, p.m_x);
    float maxY = std::max(self->m_location.m_y + self->m_size.m_height, p.m_y);
    WebCore::SetLocationAndSizeFromEdges(*self, minX, minY, maxX, maxY);
    WebCore::StoreProgramFloats(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore9FloatRect9intersectERKS0_(WebCore::FloatRect* guestSelf, const WebCore::FloatRect& guestOther) {
    auto selfValue = WebCore::LoadProgramFloats(guestSelf, __func__);
    auto* self = &selfValue;
    const auto other = WebCore::LoadProgramFloats(&guestOther, __func__);
    float l = std::max(self->m_location.m_x, other.m_location.m_x);
    float t = std::max(self->m_location.m_y, other.m_location.m_y);
    float r = std::min(self->m_location.m_x + self->m_size.m_width, other.m_location.m_x + other.m_size.m_width);
    float b = std::min(self->m_location.m_y + self->m_size.m_height, other.m_location.m_y + other.m_size.m_height);
    if (l >= r || t >= b) {
        l = t = r = b = 0.0f;
    }
    WebCore::SetLocationAndSizeFromEdges(*self, l, t, r, b);
    WebCore::StoreProgramFloats(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore9FloatRectC1ERKNS_7IntRectE(WebCore::FloatRect* guestSelf, const WebCore::IntRect& guestR) {
    WebCore::FloatRect613 selfValue{};
    auto* self = &selfValue;
    const auto r = WebCore::LoadGuest(&guestR, __func__);
    self->m_location.m_x = static_cast<float>(r.m_location.m_x);
    self->m_location.m_y = static_cast<float>(r.m_location.m_y);
    self->m_size.m_width = static_cast<float>(r.m_size.m_width);
    self->m_size.m_height = static_cast<float>(r.m_size.m_height);
    WebCore::StoreProgramFloats(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore9FloatRectC2ERKNS_7IntRectE(WebCore::FloatRect* guestSelf, const WebCore::IntRect& guestR) {
    WebCore::FloatRect613 selfValue{};
    auto* self = &selfValue;
    const auto r = WebCore::LoadGuest(&guestR, __func__);
    self->m_location.m_x = static_cast<float>(r.m_location.m_x);
    self->m_location.m_y = static_cast<float>(r.m_location.m_y);
    self->m_size.m_width = static_cast<float>(r.m_size.m_width);
    self->m_size.m_height = static_cast<float>(r.m_size.m_height);
    WebCore::StoreProgramFloats(guestSelf, selfValue, __func__);
}

bool APS5_VABI _ZNK7WebCore9FloatRect10intersectsERKS0_(const WebCore::FloatRect* guestSelf, const WebCore::FloatRect& guestOther) {
    const auto selfValue = WebCore::LoadProgramFloats(guestSelf, __func__);
    const auto* self = &selfValue;
    const auto other = WebCore::LoadProgramFloats(&guestOther, __func__);
    return self->m_size.m_width > 0.0f && self->m_size.m_height > 0.0f
        && other.m_size.m_width > 0.0f && other.m_size.m_height > 0.0f
        && self->m_location.m_x < other.m_location.m_x + other.m_size.m_width
        && other.m_location.m_x < self->m_location.m_x + self->m_size.m_width
        && self->m_location.m_y < other.m_location.m_y + other.m_size.m_height
        && other.m_location.m_y < self->m_location.m_y + self->m_size.m_height;
}

bool APS5_VABI _ZNK7WebCore9FloatRect21inclusivelyIntersectsERKS0_(const WebCore::FloatRect* guestSelf, const WebCore::FloatRect& guestOther) {
    const auto selfValue = WebCore::LoadProgramFloats(guestSelf, __func__);
    const auto* self = &selfValue;
    const auto other = WebCore::LoadProgramFloats(&guestOther, __func__);
    return self->m_size.m_width >= 0.0f && self->m_size.m_height >= 0.0f
        && other.m_size.m_width >= 0.0f && other.m_size.m_height >= 0.0f
        && self->m_location.m_x <= other.m_location.m_x + other.m_size.m_width
        && other.m_location.m_x <= self->m_location.m_x + self->m_size.m_width
        && self->m_location.m_y <= other.m_location.m_y + other.m_size.m_height
        && other.m_location.m_y <= self->m_location.m_y + self->m_size.m_height;
}

bool APS5_VABI _ZNK7WebCore9FloatRect8containsERKNS_10FloatPointENS0_12ContainsModeE(
    const WebCore::FloatRect* guestSelf, const WebCore::FloatPoint& guestPoint, std::uint32_t containsMode) {
    const auto selfValue = WebCore::LoadProgramFloats(guestSelf, __func__);
    const auto* self = &selfValue;
    const auto point = WebCore::LoadGuest(&guestPoint, __func__);
    if (containsMode == 0) {
        return point.m_x >= self->m_location.m_x
            && point.m_x <= self->m_location.m_x + self->m_size.m_width
            && point.m_y >= self->m_location.m_y
            && point.m_y <= self->m_location.m_y + self->m_size.m_height;
    }
    return point.m_x > self->m_location.m_x
        && point.m_x < self->m_location.m_x + self->m_size.m_width
        && point.m_y > self->m_location.m_y
        && point.m_y < self->m_location.m_y + self->m_size.m_height;
}

bool APS5_VABI _ZNK7WebCore9FloatRect8containsERKS0_(const WebCore::FloatRect* guestSelf, const WebCore::FloatRect& guestOther) {
    const auto selfValue = WebCore::LoadProgramFloats(guestSelf, __func__);
    const auto* self = &selfValue;
    const auto other = WebCore::LoadProgramFloats(&guestOther, __func__);
    return self->m_location.m_x <= other.m_location.m_x
        && self->m_location.m_x + self->m_size.m_width >= other.m_location.m_x + other.m_size.m_width
        && self->m_location.m_y <= other.m_location.m_y
        && self->m_location.m_y + self->m_size.m_height >= other.m_location.m_y + other.m_size.m_height;
}

bool APS5_VABI _ZNK7WebCore9FloatQuad12containsQuadERKS0_(const WebCore::FloatQuad* guestSelf, const WebCore::FloatQuad& guestOther) {
    const auto selfValue = WebCore::LoadGuest(guestSelf, __func__);
    const auto* self = &selfValue;
    const auto other = WebCore::LoadGuest(&guestOther, __func__);
    auto containsPoint = [self](const WebCore::FloatPoint& p) {
        return WebCore::IsPointInTriangle(p, self->m_p1, self->m_p2, self->m_p3)
            || WebCore::IsPointInTriangle(p, self->m_p1, self->m_p3, self->m_p4);
    };
    return containsPoint(other.m_p1) && containsPoint(other.m_p2) && containsPoint(other.m_p3) && containsPoint(other.m_p4);
}

bool APS5_VABI _ZNK7WebCore9FloatQuad13containsPointERKNS_10FloatPointE(const WebCore::FloatQuad* guestSelf, const WebCore::FloatPoint& guestPoint) {
    const auto selfValue = WebCore::LoadGuest(guestSelf, __func__);
    const auto* self = &selfValue;
    const auto point = WebCore::LoadGuest(&guestPoint, __func__);
    return WebCore::IsPointInTriangle(point, self->m_p1, self->m_p2, self->m_p3)
        || WebCore::IsPointInTriangle(point, self->m_p1, self->m_p3, self->m_p4);
}

bool APS5_VABI _ZNK7WebCore9FloatQuad13isRectilinearEv(const WebCore::FloatQuad* guestSelf) {
    const auto selfValue = WebCore::LoadGuest(guestSelf, __func__);
    const auto* self = &selfValue;
    return (WebCore::AreEssentiallyEqual(self->m_p1.m_x, self->m_p2.m_x)
            && WebCore::AreEssentiallyEqual(self->m_p2.m_y, self->m_p3.m_y)
            && WebCore::AreEssentiallyEqual(self->m_p3.m_x, self->m_p4.m_x)
            && WebCore::AreEssentiallyEqual(self->m_p4.m_y, self->m_p1.m_y))
        || (WebCore::AreEssentiallyEqual(self->m_p1.m_y, self->m_p2.m_y)
            && WebCore::AreEssentiallyEqual(self->m_p2.m_x, self->m_p3.m_x)
            && WebCore::AreEssentiallyEqual(self->m_p3.m_y, self->m_p4.m_y)
            && WebCore::AreEssentiallyEqual(self->m_p4.m_x, self->m_p1.m_x));
}

void APS5_VABI _ZN7WebCore16FloatRoundedRectC1ERKNS_9FloatRectERKNS0_5RadiiE(
    WebCore::FloatRoundedRect* guestSelf, const WebCore::FloatRect& guestRect, const WebCore::FloatRoundedRect::Radii& guestRadii) {
    WebCore::FloatRoundedRect613 selfValue{};
    auto* self = &selfValue;
    const auto rect = WebCore::LoadProgramFloats(&guestRect, __func__);
    const auto radii = WebCore::LoadProgramFloats(&guestRadii, __func__);
    self->m_rect = rect;
    self->m_radii = radii;
    WebCore::StoreProgramFloats(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore16FloatRoundedRectC2ERKNS_9FloatRectERKNS0_5RadiiE(
    WebCore::FloatRoundedRect* guestSelf, const WebCore::FloatRect& guestRect, const WebCore::FloatRoundedRect::Radii& guestRadii) {
    WebCore::FloatRoundedRect613 selfValue{};
    auto* self = &selfValue;
    const auto rect = WebCore::LoadProgramFloats(&guestRect, __func__);
    const auto radii = WebCore::LoadProgramFloats(&guestRadii, __func__);
    self->m_rect = rect;
    self->m_radii = radii;
    WebCore::StoreProgramFloats(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore8IntPointC1ERKNS_10FloatPointE(WebCore::IntPoint* guestSelf, const WebCore::FloatPoint& guestP) {
    WebCore::IntPoint selfValue{};
    auto* self = &selfValue;
    const auto p = WebCore::LoadGuest(&guestP, __func__);
    self->m_x = WebCore::ClampToInteger(p.m_x);
    self->m_y = WebCore::ClampToInteger(p.m_y);
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore8IntPointC2ERKNS_10FloatPointE(WebCore::IntPoint* guestSelf, const WebCore::FloatPoint& guestP) {
    WebCore::IntPoint selfValue{};
    auto* self = &selfValue;
    const auto p = WebCore::LoadGuest(&guestP, __func__);
    self->m_x = WebCore::ClampToInteger(p.m_x);
    self->m_y = WebCore::ClampToInteger(p.m_y);
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

WebCore::IntPoint APS5_VABI _ZNK7WebCore8IntPoint18constrainedBetweenERKS0_S2_(
    const WebCore::IntPoint* guestSelf, const WebCore::IntPoint& guestMin, const WebCore::IntPoint& guestMax) {
    const auto selfValue = WebCore::LoadGuest(guestSelf, __func__);
    const auto* self = &selfValue;
    const auto min = WebCore::LoadGuest(&guestMin, __func__);
    const auto max = WebCore::LoadGuest(&guestMax, __func__);
    return WebCore::IntPoint{
        std::max(min.m_x, std::min(max.m_x, self->m_x)),
        std::max(min.m_y, std::min(max.m_y, self->m_y))
    };
}

void APS5_VABI _ZN7WebCore7IntSizeC1ERKNS_9FloatSizeE(WebCore::IntSize* guestSelf, const WebCore::FloatSize& guestS) {
    WebCore::IntSize selfValue{};
    auto* self = &selfValue;
    const auto s = WebCore::LoadProgramFloats(&guestS, __func__);
    self->m_width = WebCore::ClampToInteger(s.m_width);
    self->m_height = WebCore::ClampToInteger(s.m_height);
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore7IntSizeC2ERKNS_9FloatSizeE(WebCore::IntSize* guestSelf, const WebCore::FloatSize& guestS) {
    WebCore::IntSize selfValue{};
    auto* self = &selfValue;
    const auto s = WebCore::LoadProgramFloats(&guestS, __func__);
    self->m_width = WebCore::ClampToInteger(s.m_width);
    self->m_height = WebCore::ClampToInteger(s.m_height);
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

WebCore::IntSize APS5_VABI _ZNK7WebCore7IntSize18constrainedBetweenERKS0_S2_(
    const WebCore::IntSize* guestSelf, const WebCore::IntSize& guestMin, const WebCore::IntSize& guestMax) {
    const auto selfValue = WebCore::LoadGuest(guestSelf, __func__);
    const auto* self = &selfValue;
    const auto min = WebCore::LoadGuest(&guestMin, __func__);
    const auto max = WebCore::LoadGuest(&guestMax, __func__);
    return WebCore::IntSize{
        std::max(min.m_width, std::min(max.m_width, self->m_width)),
        std::max(min.m_height, std::min(max.m_height, self->m_height))
    };
}

void APS5_VABI _ZN7WebCore7IntRect5scaleEf(WebCore::IntRect* guestSelf, float s) {
    auto selfValue = WebCore::LoadGuest(guestSelf, __func__);
    auto* self = &selfValue;
    self->m_location.m_x = WebCore::TruncateToIntegerOrMin(self->m_location.m_x * s);
    self->m_location.m_y = WebCore::TruncateToIntegerOrMin(self->m_location.m_y * s);
    self->m_size.m_width = WebCore::TruncateToIntegerOrMin(self->m_size.m_width * s);
    self->m_size.m_height = WebCore::TruncateToIntegerOrMin(self->m_size.m_height * s);
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore7IntRect5uniteERKS0_(WebCore::IntRect* guestSelf, const WebCore::IntRect& guestOther) {
    auto selfValue = WebCore::LoadGuest(guestSelf, __func__);
    auto* self = &selfValue;
    const auto other = WebCore::LoadGuest(&guestOther, __func__);
    [&] {
        if (other.m_size.m_width <= 0 || other.m_size.m_height <= 0) {
            return;
        }
        if (self->m_size.m_width <= 0 || self->m_size.m_height <= 0) {
            *self = other;
            return;
        }
        int l = std::min(self->m_location.m_x, other.m_location.m_x);
        int t = std::min(self->m_location.m_y, other.m_location.m_y);
        int r = std::max(self->m_location.m_x + self->m_size.m_width, other.m_location.m_x + other.m_size.m_width);
        int b = std::max(self->m_location.m_y + self->m_size.m_height, other.m_location.m_y + other.m_size.m_height);
        self->m_location = {l, t};
        self->m_size = {r - l, b - t};
    }();
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore7IntRect9intersectERKS0_(WebCore::IntRect* guestSelf, const WebCore::IntRect& guestOther) {
    auto selfValue = WebCore::LoadGuest(guestSelf, __func__);
    auto* self = &selfValue;
    const auto other = WebCore::LoadGuest(&guestOther, __func__);
    int l = std::max(self->m_location.m_x, other.m_location.m_x);
    int t = std::max(self->m_location.m_y, other.m_location.m_y);
    int r = std::min(self->m_location.m_x + self->m_size.m_width, other.m_location.m_x + other.m_size.m_width);
    int b = std::min(self->m_location.m_y + self->m_size.m_height, other.m_location.m_y + other.m_size.m_height);
    if (l >= r || t >= b) {
        self->m_location = {0, 0};
        self->m_size = {0, 0};
    } else {
        self->m_location = {l, t};
        self->m_size = {r - l, b - t};
    }
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore7IntRectC1ERKNS_10LayoutRectE(WebCore::IntRect* guestSelf, const WebCore::LayoutRect& guestR) {
    WebCore::IntRect selfValue{};
    auto* self = &selfValue;
    const auto r = WebCore::LoadGuest(&guestR, __func__);
    self->m_location.m_x = r.m_location.m_x.m_value / 64;
    self->m_location.m_y = r.m_location.m_y.m_value / 64;
    self->m_size.m_width = r.m_size.m_width.m_value / 64;
    self->m_size.m_height = r.m_size.m_height.m_value / 64;
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore7IntRectC1ERKNS_9FloatRectE(WebCore::IntRect* guestSelf, const WebCore::FloatRect& guestR) {
    WebCore::IntRect selfValue{};
    auto* self = &selfValue;
    const auto r = WebCore::LoadProgramFloats(&guestR, __func__);
    self->m_location.m_x = WebCore::ClampToInteger(r.m_location.m_x);
    self->m_location.m_y = WebCore::ClampToInteger(r.m_location.m_y);
    self->m_size.m_width = WebCore::ClampToInteger(r.m_size.m_width);
    self->m_size.m_height = WebCore::ClampToInteger(r.m_size.m_height);
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore7IntRectC2ERKNS_10LayoutRectE(WebCore::IntRect* guestSelf, const WebCore::LayoutRect& guestR) {
    WebCore::IntRect selfValue{};
    auto* self = &selfValue;
    const auto r = WebCore::LoadGuest(&guestR, __func__);
    self->m_location.m_x = r.m_location.m_x.m_value / 64;
    self->m_location.m_y = r.m_location.m_y.m_value / 64;
    self->m_size.m_width = r.m_size.m_width.m_value / 64;
    self->m_size.m_height = r.m_size.m_height.m_value / 64;
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore7IntRectC2ERKNS_9FloatRectE(WebCore::IntRect* guestSelf, const WebCore::FloatRect& guestR) {
    WebCore::IntRect selfValue{};
    auto* self = &selfValue;
    const auto r = WebCore::LoadProgramFloats(&guestR, __func__);
    self->m_location.m_x = WebCore::ClampToInteger(r.m_location.m_x);
    self->m_location.m_y = WebCore::ClampToInteger(r.m_location.m_y);
    self->m_size.m_width = WebCore::ClampToInteger(r.m_size.m_width);
    self->m_size.m_height = WebCore::ClampToInteger(r.m_size.m_height);
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

bool APS5_VABI _ZNK7WebCore7IntRect10intersectsERKS0_(const WebCore::IntRect* guestSelf, const WebCore::IntRect& guestOther) {
    const auto selfValue = WebCore::LoadGuest(guestSelf, __func__);
    const auto* self = &selfValue;
    const auto other = WebCore::LoadGuest(&guestOther, __func__);
    return self->m_size.m_width > 0 && self->m_size.m_height > 0
        && other.m_size.m_width > 0 && other.m_size.m_height > 0
        && self->m_location.m_x < other.m_location.m_x + other.m_size.m_width
        && other.m_location.m_x < self->m_location.m_x + self->m_size.m_width
        && self->m_location.m_y < other.m_location.m_y + other.m_size.m_height
        && other.m_location.m_y < self->m_location.m_y + self->m_size.m_height;
}

bool APS5_VABI _ZNK7WebCore7IntRect8containsERKS0_(const WebCore::IntRect* guestSelf, const WebCore::IntRect& guestOther) {
    const auto selfValue = WebCore::LoadGuest(guestSelf, __func__);
    const auto* self = &selfValue;
    const auto other = WebCore::LoadGuest(&guestOther, __func__);
    return self->m_location.m_x <= other.m_location.m_x
        && self->m_location.m_x + self->m_size.m_width >= other.m_location.m_x + other.m_size.m_width
        && self->m_location.m_y <= other.m_location.m_y
        && self->m_location.m_y + self->m_size.m_height >= other.m_location.m_y + other.m_size.m_height;
}

void APS5_VABI _ZN7WebCore10LayoutRect5scaleEf(WebCore::LayoutRect* guestSelf, float s) {
    auto selfValue = WebCore::LoadGuest(guestSelf, __func__);
    auto* self = &selfValue;
    [&] {
        constexpr int minVal = (std::numeric_limits<int>::min() + 64 / 2) / 2;
        constexpr int maxVal = std::numeric_limits<int>::max() - 64 / 2;
        if (self->m_location.m_x.m_value == minVal && self->m_location.m_y.m_value == minVal
            && self->m_size.m_width.m_value == maxVal && self->m_size.m_height.m_value == maxVal) {
            return;
        }
        self->m_location.m_x.m_value = WebCore::ClampToInteger(self->m_location.m_x.m_value * s);
        self->m_location.m_y.m_value = WebCore::ClampToInteger(self->m_location.m_y.m_value * s);
        self->m_size.m_width.m_value = WebCore::ClampToInteger(self->m_size.m_width.m_value * s);
        self->m_size.m_height.m_value = WebCore::ClampToInteger(self->m_size.m_height.m_value * s);
    }();
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore10LayoutRect5uniteERKS0_(WebCore::LayoutRect* guestSelf, const WebCore::LayoutRect& guestOther) {
    auto selfValue = WebCore::LoadGuest(guestSelf, __func__);
    auto* self = &selfValue;
    const auto other = WebCore::LoadGuest(&guestOther, __func__);
    [&] {
        if (other.m_size.m_width.m_value <= 0 || other.m_size.m_height.m_value <= 0) {
            return;
        }
        if (self->m_size.m_width.m_value <= 0 || self->m_size.m_height.m_value <= 0) {
            *self = other;
            return;
        }
        int minX = std::min(self->m_location.m_x.m_value, other.m_location.m_x.m_value);
        int minY = std::min(self->m_location.m_y.m_value, other.m_location.m_y.m_value);
        int maxX = std::max(WebCore::LayoutMaxX(*self), WebCore::LayoutMaxX(other));
        int maxY = std::max(WebCore::LayoutMaxY(*self), WebCore::LayoutMaxY(other));
        self->m_location.m_x.m_value = minX;
        self->m_location.m_y.m_value = minY;
        self->m_size.m_width.m_value = WebCore::SaturatedDifference(maxX, minX);
        self->m_size.m_height.m_value = WebCore::SaturatedDifference(maxY, minY);
    }();
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore10LayoutRectC1ERKNS_9FloatRectE(WebCore::LayoutRect* guestSelf, const WebCore::FloatRect& guestR) {
    WebCore::LayoutRect selfValue{};
    auto* self = &selfValue;
    const auto r = WebCore::LoadProgramFloats(&guestR, __func__);
    self->m_location.m_x.m_value = WebCore::ClampToInteger(r.m_location.m_x * 64.0f);
    self->m_location.m_y.m_value = WebCore::ClampToInteger(r.m_location.m_y * 64.0f);
    self->m_size.m_width.m_value = WebCore::ClampToInteger(r.m_size.m_width * 64.0f);
    self->m_size.m_height.m_value = WebCore::ClampToInteger(r.m_size.m_height * 64.0f);
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore10LayoutRectC2ERKNS_9FloatRectE(WebCore::LayoutRect* guestSelf, const WebCore::FloatRect& guestR) {
    WebCore::LayoutRect selfValue{};
    auto* self = &selfValue;
    const auto r = WebCore::LoadProgramFloats(&guestR, __func__);
    self->m_location.m_x.m_value = WebCore::ClampToInteger(r.m_location.m_x * 64.0f);
    self->m_location.m_y.m_value = WebCore::ClampToInteger(r.m_location.m_y * 64.0f);
    self->m_size.m_width.m_value = WebCore::ClampToInteger(r.m_size.m_width * 64.0f);
    self->m_size.m_height.m_value = WebCore::ClampToInteger(r.m_size.m_height * 64.0f);
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

bool APS5_VABI _ZNK7WebCore10LayoutRect8containsERKS0_(const WebCore::LayoutRect* guestSelf, const WebCore::LayoutRect& guestOther) {
    const auto selfValue = WebCore::LoadGuest(guestSelf, __func__);
    const auto* self = &selfValue;
    const auto other = WebCore::LoadGuest(&guestOther, __func__);
    return WebCore::LayoutRectContains(*self, other);
}

void APS5_VABI _ZN7WebCore11RoundedRectC1ERKNS_10LayoutRectERKNS_10LayoutSizeES6_S6_S6_(
    WebCore::RoundedRect* guestSelf, const WebCore::LayoutRect& guestRect, const WebCore::LayoutSize& guestTopLeft, const WebCore::LayoutSize& guestTopRight, const WebCore::LayoutSize& guestBottomLeft, const WebCore::LayoutSize& guestBottomRight) {
    WebCore::RoundedRect selfValue{};
    auto* self = &selfValue;
    const auto rect = WebCore::LoadGuest(&guestRect, __func__);
    const auto topLeft = WebCore::LoadGuest(&guestTopLeft, __func__);
    const auto topRight = WebCore::LoadGuest(&guestTopRight, __func__);
    const auto bottomLeft = WebCore::LoadGuest(&guestBottomLeft, __func__);
    const auto bottomRight = WebCore::LoadGuest(&guestBottomRight, __func__);
    self->m_rect = rect;
    self->m_radii.m_topLeft = topLeft;
    self->m_radii.m_topRight = topRight;
    self->m_radii.m_bottomLeft = bottomLeft;
    self->m_radii.m_bottomRight = bottomRight;
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

void APS5_VABI _ZN7WebCore11RoundedRectC2ERKNS_10LayoutRectERKNS_10LayoutSizeES6_S6_S6_(
    WebCore::RoundedRect* guestSelf, const WebCore::LayoutRect& guestRect, const WebCore::LayoutSize& guestTopLeft, const WebCore::LayoutSize& guestTopRight, const WebCore::LayoutSize& guestBottomLeft, const WebCore::LayoutSize& guestBottomRight) {
    WebCore::RoundedRect selfValue{};
    auto* self = &selfValue;
    const auto rect = WebCore::LoadGuest(&guestRect, __func__);
    const auto topLeft = WebCore::LoadGuest(&guestTopLeft, __func__);
    const auto topRight = WebCore::LoadGuest(&guestTopRight, __func__);
    const auto bottomLeft = WebCore::LoadGuest(&guestBottomLeft, __func__);
    const auto bottomRight = WebCore::LoadGuest(&guestBottomRight, __func__);
    self->m_rect = rect;
    self->m_radii.m_topLeft = topLeft;
    self->m_radii.m_topRight = topRight;
    self->m_radii.m_bottomLeft = bottomLeft;
    self->m_radii.m_bottomRight = bottomRight;
    WebCore::StoreGuest(guestSelf, selfValue, __func__);
}

bool APS5_VABI _ZNK7WebCore11RoundedRect8containsERKNS_10LayoutRectE(
    const WebCore::RoundedRect* guestSelf, const WebCore::LayoutRect& guestOther) {
    const auto selfValue = WebCore::LoadGuest(guestSelf, __func__);
    const auto* self = &selfValue;
    const auto other = WebCore::LoadGuest(&guestOther, __func__);
    bool rectContains = WebCore::LayoutRectContains(self->m_rect, other);
    if (!rectContains || !WebCore::IsRoundedRectRenderable(*self)) {
        return false;
    }
    const int rectX = self->m_rect.m_location.m_x.m_value;
    const int rectY = self->m_rect.m_location.m_y.m_value;
    const int rectMaxX = WebCore::LayoutMaxX(self->m_rect);
    const int rectMaxY = WebCore::LayoutMaxY(self->m_rect);
    float ox = WebCore::LayoutToFloat(other.m_location.m_x.m_value);
    float oy = WebCore::LayoutToFloat(other.m_location.m_y.m_value);
    float omx = WebCore::LayoutToFloat(WebCore::LayoutMaxX(other));
    float omy = WebCore::LayoutToFloat(WebCore::LayoutMaxY(other));

    if (self->m_radii.m_topLeft.m_width.m_value > 0 && self->m_radii.m_topLeft.m_height.m_value > 0) {
        float radW = static_cast<float>(self->m_radii.m_topLeft.m_width.m_value) / 64.0f;
        float radH = static_cast<float>(self->m_radii.m_topLeft.m_height.m_value) / 64.0f;
        WebCore::FloatPoint center{
            WebCore::LayoutToFloat(WebCore::SaturatedSum(rectX, self->m_radii.m_topLeft.m_width.m_value)),
            WebCore::LayoutToFloat(WebCore::SaturatedSum(rectY, self->m_radii.m_topLeft.m_height.m_value))};
        if (ox <= center.m_x && oy <= center.m_y) {
            if (!WebCore::EllipseContainsPoint(center, radW, radH, WebCore::FloatPoint{ox, oy})) {
                return false;
            }
        }
    }
    if (self->m_radii.m_topRight.m_width.m_value > 0 && self->m_radii.m_topRight.m_height.m_value > 0) {
        float radW = static_cast<float>(self->m_radii.m_topRight.m_width.m_value) / 64.0f;
        float radH = static_cast<float>(self->m_radii.m_topRight.m_height.m_value) / 64.0f;
        WebCore::FloatPoint center{
            WebCore::LayoutToFloat(WebCore::SaturatedDifference(rectMaxX, self->m_radii.m_topRight.m_width.m_value)),
            WebCore::LayoutToFloat(WebCore::SaturatedSum(rectY, self->m_radii.m_topRight.m_height.m_value))};
        if (omx >= center.m_x && oy <= center.m_y) {
            if (!WebCore::EllipseContainsPoint(center, radW, radH, WebCore::FloatPoint{omx, oy})) {
                return false;
            }
        }
    }
    if (self->m_radii.m_bottomLeft.m_width.m_value > 0 && self->m_radii.m_bottomLeft.m_height.m_value > 0) {
        float radW = static_cast<float>(self->m_radii.m_bottomLeft.m_width.m_value) / 64.0f;
        float radH = static_cast<float>(self->m_radii.m_bottomLeft.m_height.m_value) / 64.0f;
        WebCore::FloatPoint center{
            WebCore::LayoutToFloat(WebCore::SaturatedSum(rectX, self->m_radii.m_bottomLeft.m_width.m_value)),
            WebCore::LayoutToFloat(WebCore::SaturatedDifference(rectMaxY, self->m_radii.m_bottomLeft.m_height.m_value))};
        if (ox <= center.m_x && omy >= center.m_y) {
            if (!WebCore::EllipseContainsPoint(center, radW, radH, WebCore::FloatPoint{ox, omy})) {
                return false;
            }
        }
    }
    if (self->m_radii.m_bottomRight.m_width.m_value > 0 && self->m_radii.m_bottomRight.m_height.m_value > 0) {
        float radW = static_cast<float>(self->m_radii.m_bottomRight.m_width.m_value) / 64.0f;
        float radH = static_cast<float>(self->m_radii.m_bottomRight.m_height.m_value) / 64.0f;
        WebCore::FloatPoint center{
            WebCore::LayoutToFloat(WebCore::SaturatedDifference(rectMaxX, self->m_radii.m_bottomRight.m_width.m_value)),
            WebCore::LayoutToFloat(WebCore::SaturatedDifference(rectMaxY, self->m_radii.m_bottomRight.m_height.m_value))};
        if (omx >= center.m_x && omy >= center.m_y) {
            if (!WebCore::EllipseContainsPoint(center, radW, radH, WebCore::FloatPoint{omx, omy})) {
                return false;
            }
        }
    }
    return true;
}

[[gnu::used]] const void* APS5_VABI UnionRect_nid_no_patch() {
    return NKWebKit::ProgramForm(WebCore::UnionRect<WebCore::FloatRect>, WebCore::UnionRect<WebCore::FloatRect613>);
}

__asm__(".text\n.p2align 4\n" APS5_ASM_FUNCTION("_ZN7WebCore9unionRectERKN3WTF6VectorINS_9FloatRectELm0ENS0_15CrashOnOverflowELm16ENS0_10FastMallocEEE")
        NKWEBKIT_JUMP_TO_PROGRAM_FORM("UnionRect_nid_no_patch")
        APS5_ASM_FUNCTION_END("_ZN7WebCore9unionRectERKN3WTF6VectorINS_9FloatRectELm0ENS0_15CrashOnOverflowELm16ENS0_10FastMallocEEE"));

unsigned APS5_VABI _ZN7WebCore25TextureMapperBackingStore25calculateExposedTileEdgesERKNS_9FloatRectES3_(
    const WebCore::FloatRect& guestTotalRect, const WebCore::FloatRect& guestTileRect) {
    const auto totalRect = WebCore::LoadProgramFloats(&guestTotalRect, __func__);
    const auto tileRect = WebCore::LoadProgramFloats(&guestTileRect, __func__);
    unsigned exposedEdges = WebCore::TextureMapper::NoEdges;
    if (!tileRect.x()) {
        exposedEdges |= WebCore::TextureMapper::LeftEdge;
    }
    if (!tileRect.y()) {
        exposedEdges |= WebCore::TextureMapper::TopEdge;
    }
    if (tileRect.width() + tileRect.x() >= totalRect.width()) {
        exposedEdges |= WebCore::TextureMapper::RightEdge;
    }
    if (tileRect.height() + tileRect.y() >= totalRect.height()) {
        exposedEdges |= WebCore::TextureMapper::BottomEdge;
    }
    return exposedEdges;
}

}
