/*
    Copyright (C) 1999 Lars Knoll (knoll@kde.org)
    Copyright (C) 2006, 2008 Apple Inc. All rights reserved.
    Copyright (C) 2011 Rik Cabanier (cabanier@adobe.com)
    Copyright (C) 2011 Adobe Systems Incorporated. All rights reserved.
    Copyright (C) 2012 Motorola Mobility, Inc. All rights reserved.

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

    Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/LengthFunctions.cpp
*/
/*
 * Copyright (C) 2012 Google Inc. All rights reserved.
 * Copyright (C) 2013-2017 Igalia S.L.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/rendering/style/GridPosition.h
 */
/*
 * Copyright (C) 2017 Igalia S.L.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/rendering/style/GridPosition.cpp
 */
/*
 * Copyright (C) 2008 Apple Inc. All rights reserved.
 * Copyright (C) 2012 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) 2013 Xidorn Quan (quanxunzhen@gmail.com)
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer. 
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution. 
 * 3.  Neither the name of Apple Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission. 
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 * Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/FloatQuad.cpp
 */

#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/WebCoreExports.hpp"
#include "prx/libSceNKWebKit/include/WebCoreLayoutExports.hpp"
#include "prx/libSceNKWebKit/src/FloatGeometry.hpp"
#include "prx/libSceNKWebKit/src/LengthValue.hpp"
#include "prx/libSceNKWebKit/src/ProgramFormExport.hpp"
#include "prx/libSceNKWebKit/src/ProgramLength.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

namespace {

using NKWebKit::WtfAbi::String;

constexpr int GridMaxPosition = 1000000;
std::optional<int> g_maxPositionForTesting;

template<typename T> T& Checked(T* value) {
    if (!value) throw std::invalid_argument("null WebCore object");
    return *value;
}

int GridMax() {
    return g_maxPositionForTesting.value_or(GridMaxPosition);
}

int ClampGridPosition(int value) {
    int max = GridMax();
    int min = -max;
    if (value >= max) return max;
    if (value <= min) return min;
    return value;
}

void Assign(String& target, const String& source) {
    String retained(source);
    std::swap(target.impl, retained.impl);
}

int ClampToInteger(double value) {
    if (value >= static_cast<double>(std::numeric_limits<int>::max())) return std::numeric_limits<int>::max();
    if (!(value > static_cast<double>(std::numeric_limits<int>::min()))) return std::numeric_limits<int>::min();
    return static_cast<int>(value);
}

constexpr int FixedPointDenominator = 64;

float LengthValue(const WebCore::Length& length) {
    return length.m_isFloat ? length.m_floatValue : static_cast<float>(length.m_intValue);
}

float CalculatedValue(const WebCore::Length& length, float maximumValue, const char* caller) {
    return NKWebKit::Lengths::NonNanCalculatedValue(length.m_calculationValueHandle, maximumValue, caller);
}

float Min4(float a, float b, float c, float d) {
    return std::min(std::min(a, b), std::min(c, d));
}

float Max4(float a, float b, float c, float d) {
    return std::max(std::max(a, b), std::max(c, d));
}

template<typename TRect>
TRect BoundingBoxAs(const WebCore::FloatQuad& quad) {
    const WebCore::FloatRect box = WebCore::BoundingBox(quad);
    return TRect{box.m_location, {box.m_size.m_width, box.m_size.m_height}};
}

template<typename TRect>
TRect APS5_VABI FloatQuadBoundingBox(const WebCore::FloatQuad* self) {
    return BoundingBoxAs<TRect>(Checked(self));
}

template<typename TRect>
TRect APS5_VABI UnitedBoundingBoxes(const WebCore::FloatQuadVector& quads) {
    if (!quads.m_size) return TRect{};
    if (!quads.m_buffer) throw std::invalid_argument("null WTF vector buffer");
    TRect result = BoundingBoxAs<TRect>(quads.m_buffer[0]);
    for (unsigned i = 1; i < quads.m_size; ++i) {
        const TRect other = BoundingBoxAs<TRect>(quads.m_buffer[i]);
        float minX = std::min(result.m_location.m_x, other.m_location.m_x);
        float minY = std::min(result.m_location.m_y, other.m_location.m_y);
        float maxX = std::max(result.m_location.m_x + result.m_size.m_width, other.m_location.m_x + other.m_size.m_width);
        float maxY = std::max(result.m_location.m_y + result.m_size.m_height, other.m_location.m_y + other.m_size.m_height);
        result.m_location = WebCore::FloatPoint{minX, minY};
        result.m_size = {maxX - minX, maxY - minY};
    }
    return result;
}

}  // namespace

namespace WebCore {

FloatRect BoundingBox(const FloatQuad& quad) {
    float left = Min4(quad.m_p1.m_x, quad.m_p2.m_x, quad.m_p3.m_x, quad.m_p4.m_x);
    float top = Min4(quad.m_p1.m_y, quad.m_p2.m_y, quad.m_p3.m_y, quad.m_p4.m_y);
    float right = Max4(quad.m_p1.m_x, quad.m_p2.m_x, quad.m_p3.m_x, quad.m_p4.m_x);
    float bottom = Max4(quad.m_p1.m_y, quad.m_p2.m_y, quad.m_p3.m_y, quad.m_p4.m_y);
    return FloatRect{FloatPoint{left, top}, FloatSize{right - left, bottom - top}};
}

}  // namespace WebCore

extern "C" {

void APS5_VABI _ZN7WebCore12GridPosition19setExplicitPositionEiRKN3WTF6StringE(WebCore::GridPosition* self, int position, const String& namedGridLine) {
    auto& grid = Checked(self);
    grid.m_type = WebCore::ExplicitPosition;
    grid.m_integerPosition = ClampGridPosition(position);
    Assign(grid.m_namedGridLine, namedGridLine);
}

void APS5_VABI _ZN7WebCore12GridPosition15setSpanPositionEiRKN3WTF6StringE(WebCore::GridPosition* self, int position, const String& namedGridLine) {
    auto& grid = Checked(self);
    grid.m_type = WebCore::SpanPosition;
    grid.m_integerPosition = ClampGridPosition(position);
    Assign(grid.m_namedGridLine, namedGridLine);
}

void APS5_VABI _ZN7WebCore12GridPosition24setMaxPositionForTestingEj(unsigned maxPosition) {
    g_maxPositionForTesting = static_cast<int>(maxPosition);
}

float APS5_VABI _ZN7WebCore19floatValueForLengthERKNS_6LengthEf(const WebCore::Length& programLength, float maximumValue) {
    const WebCore::Length length = WebCore::FromProgramLength(programLength);
    switch (length.m_type) {
    case WebCore::LengthType::Fixed:
        return LengthValue(length);
    case WebCore::LengthType::Percent:
        return static_cast<float>(maximumValue * LengthValue(length) / 100.0f);
    case WebCore::LengthType::FillAvailable:
    case WebCore::LengthType::Auto:
        return maximumValue;
    case WebCore::LengthType::Calculated:
        return CalculatedValue(length, maximumValue, __func__);
    default:
        return 0;
    }
}

WebCore::LayoutUnit APS5_VABI _ZN7WebCore14valueForLengthERKNS_6LengthENS_10LayoutUnitE(const WebCore::Length& programLength, WebCore::LayoutUnit maximumValue) {
    const WebCore::Length length = WebCore::FromProgramLength(programLength);
    switch (length.m_type) {
    case WebCore::LengthType::Fixed:
        return WebCore::LayoutUnit{ClampToInteger(static_cast<double>(LengthValue(length)) * FixedPointDenominator)};
    case WebCore::LengthType::Percent: {
        float maximum = static_cast<float>(maximumValue.m_value) / FixedPointDenominator;
        float value = static_cast<float>(maximum * LengthValue(length) / 100.0f);
        return WebCore::LayoutUnit{ClampToInteger(static_cast<double>(value) * FixedPointDenominator)};
    }
    case WebCore::LengthType::FillAvailable:
    case WebCore::LengthType::Auto:
        return maximumValue;
    case WebCore::LengthType::Calculated: {
        const bool takesInteger = NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610;
        const float maximum = takesInteger ? static_cast<float>(maximumValue.m_value / FixedPointDenominator) : static_cast<float>(maximumValue.m_value) / FixedPointDenominator;
        return WebCore::LayoutUnit{ClampToInteger(static_cast<double>(CalculatedValue(length, maximum, __func__)) * FixedPointDenominator)};
    }
    default:
        return WebCore::LayoutUnit{0};
    }
}

[[gnu::used]] const void* APS5_VABI FloatQuadBoundingBox_nid_no_patch() {
    return NKWebKit::ProgramForm(FloatQuadBoundingBox<WebCore::FloatRect>, FloatQuadBoundingBox<WebCore::FloatRect613>);
}

[[gnu::used]] const void* APS5_VABI UnitedBoundingBoxes_nid_no_patch() {
    return NKWebKit::ProgramForm(UnitedBoundingBoxes<WebCore::FloatRect>, UnitedBoundingBoxes<WebCore::FloatRect613>);
}

__asm__(".text\n.p2align 4\n" APS5_ASM_FUNCTION("_ZNK7WebCore9FloatQuad11boundingBoxEv")
        NKWEBKIT_JUMP_TO_PROGRAM_FORM("FloatQuadBoundingBox_nid_no_patch")
        APS5_ASM_FUNCTION_END("_ZNK7WebCore9FloatQuad11boundingBoxEv"));

__asm__(".text\n.p2align 4\n" APS5_ASM_FUNCTION("_ZN7WebCore19unitedBoundingBoxesERKN3WTF6VectorINS_9FloatQuadELm0ENS0_15CrashOnOverflowELm16ENS0_10FastMallocEEE")
        NKWEBKIT_JUMP_TO_PROGRAM_FORM("UnitedBoundingBoxes_nid_no_patch")
        APS5_ASM_FUNCTION_END("_ZN7WebCore19unitedBoundingBoxesERKN3WTF6VectorINS_9FloatQuadELm0ENS0_15CrashOnOverflowELm16ENS0_10FastMallocEEE"));

}
