// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/Path.h
/*
 * Copyright (C) 2003-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2006 Rob Buis <buis@kde.org>
 * Copyright (C) 2007-2008 Torch Mobile, Inc.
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
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/Path.cpp
/*
 * Copyright (C) 2003, 2006 Apple Inc.  All rights reserved.
 *                     2006 Rob Buis <buis@kde.org>
 * Copyright (C) 2007 Eric Seidel <eric@webkit.org>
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
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/cairo/PathCairo.cpp
/*
    Copyright (C) 2007 Krzysztof Kowalczyk <kkowalczyk@gmail.com>
    Copyright (C) 2004, 2005, 2006 Nikolas Zimmermann <wildfox@kde.org>
                  2004, 2005, 2006 Rob Buis <buis@kde.org>
                  2005, 2007 Apple Inc. All Rights reserved.
                  2007 Alp Toker <alp@atoker.com>
                  2008 Dirk Schulze <krit@webkit.org>
                  2011, 2020 Igalia S.L.

    This library is free software; you can redistribute it and/or
    modify it under the terms of the GNU Library General Public
    License as published by the Free Software Foundation; either
    version 2 of the License, or (at your option) any later version.

    This library is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
    Library General Public License for more details.

    You should have received a copy of the GNU Library General Public License
    aint with this library; see the file COPYING.LIB.  If not, write to
    the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
    Boston, MA 02110-1301, USA.
*/
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/FloatRoundedRect.cpp
/*
 * Copyright (C) 2013 Adobe Systems Incorporated. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1. Redistributions of source code must retain the above
 *    copyright notice, this list of conditions and the following
 *    disclaimer.
 * 2. Redistributions in binary form must reproduce the above
 *    copyright notice, this list of conditions and the following
 *    disclaimer in the documentation and/or other materials
 *    provided with the distribution.
 * 
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS
 * FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE
 * COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT,
 * INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
 * SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT,
 * STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED
 * OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/include/PathExports.hpp"
#include "prx/libSceNKWebKit/src/GuestValue.hpp"
#include "prx/libSceNKWebKit/src/RequiredWebKitVersion.hpp"
#include "prx/libcairo/include/Path.hpp"

#include <algorithm>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

using WebCore::FloatPoint;

namespace NKWebKit::WebCoreAbi {
namespace {

enum class CairoPathType {
    MoveTo,
    LineTo,
    CurveTo,
    ClosePath,
};

template<typename TPath>
CairoContext* EnsureContext(TPath& self) {
    if (!self.context) self.context = CairoCreatePathContext_nid_no_patch();
    return self.context;
}

template<typename TPath>
void ReplaceContext(TPath& self, CairoContext* context) {
    CairoContext* const old = std::exchange(self.context, context);
    if (old) CairoDestroyPathContext_nid_no_patch(old);
}

template<typename TPath>
void CopyElements(TPath& self, const TPath& other) {
    if (!other.elements) {
        self.elements.reset();
        return;
    }
    if (!self.elements) {
        self.elements.emplace();
        if constexpr (std::is_same_v<TPath, Path610>) self.elements->Reserve(other.elements->Capacity());
    }
    if (other.elements->Size() > self.elements->Capacity()) self.elements->Clear();
    self.elements->Reserve(other.elements->Size());
    self.elements->Resize(0);
    self.elements->Append(other.elements->begin(), other.elements->Size());
}

template<typename TPath>
void CopyContents(TPath& self, const TPath& other) {
    CairoAppendPathAndMatrix_nid_no_patch(EnsureContext(self), other.context);
    CopyElements(self, other);
}

void AppendCurrentPoint(Path& self) {
    double x = 0;
    double y = 0;
    if (!CairoGetCurrentPoint_nid_no_patch(self.context, x, y)) return;
    self.elements->Append({{{static_cast<float>(x), static_cast<float>(y)}}, PathElementType::MoveTo});
}

FloatPoint ToPoint(const CairoPathData& data) {
    return {static_cast<float>(data.point.x), static_cast<float>(data.point.y)};
}

template<typename TCallback>
void ApplyCairoPath(const CairoPath& path, TCallback&& callback) {
    PathElement element{};
    for (int i = 0; i < path.num_data; i += path.data[i].header.length) {
        const CairoPathData* const data = path.data + i;
        switch (static_cast<CairoPathType>(data->header.type)) {
        case CairoPathType::MoveTo:
            element.type = PathElementType::MoveTo;
            element.points[0] = ToPoint(data[1]);
            break;
        case CairoPathType::LineTo:
            element.type = PathElementType::LineTo;
            element.points[0] = ToPoint(data[1]);
            break;
        case CairoPathType::CurveTo:
            element.type = PathElementType::CurveTo;
            for (int point = 0; point < 3; ++point) element.points[point] = ToPoint(data[point + 1]);
            break;
        case CairoPathType::ClosePath:
            element.type = PathElementType::CloseSubpath;
            break;
        default:
            continue;
        }
        callback(element);
    }
}

template<typename TCallback>
void ForEachElement(const Path& self, TCallback&& callback) {
    if (!self.context) return;
    if (self.elements) {
        for (const PathElement& element : *self.elements) callback(element);
        return;
    }
    constexpr auto destroy = [](CairoPath* path) { CairoDestroyPath_nid_no_patch(path); };
    const std::unique_ptr<CairoPath, decltype(destroy)> path(CairoCopyPath_nid_no_patch(self.context));
    ApplyCairoPath(*path, callback);
}

template<typename TPath>
void ClearPath(TPath& self) {
    if (!self.context) return;
    CairoResetPath_nid_no_patch(self.context);
    self.elements.emplace();
}

template<typename TPath>
TPath& Checked(TPath* self, const char* function) {
    RequireWebKit613(function);
    return CheckedGuest(self, function);
}

void MoveTo(Path& path, FloatPoint target) {
    CairoMoveTo_nid_no_patch(EnsureContext(path), target.m_x, target.m_y);
    if (path.elements) path.elements->Append({{target}, PathElementType::MoveTo});
}

void LineTo(Path& path, FloatPoint end) {
    CairoLineTo_nid_no_patch(EnsureContext(path), end.m_x, end.m_y);
    if (path.elements) path.elements->Append({{end}, PathElementType::LineTo});
}

void CurveTo(Path& path, FloatPoint control1, FloatPoint control2, FloatPoint end) {
    CairoCurveTo_nid_no_patch(EnsureContext(path), control1.m_x, control1.m_y, control2.m_x, control2.m_y, end.m_x, end.m_y);
    if (path.elements) path.elements->Append({{control1, control2, end}, PathElementType::CurveTo});
}

void CloseSubpath(Path& path) {
    CairoClosePath_nid_no_patch(EnsureContext(path));
    if (!path.elements) return;
    path.elements->Append({{}, PathElementType::CloseSubpath});
    AppendCurrentPoint(path);
}

void AppendRoundedRect(Path& path, const WebCore::FloatRect613& rect, const WebCore::FloatRoundedRect613::Radii& radii) {
    const float left = rect.x();
    const float top = rect.y();
    const float right = left + rect.width();
    const float bottom = top + rect.height();
    const auto& [topLeft, topRight, bottomLeft, bottomRight] = radii;
    const auto valid = [](WebCore::FloatSize613 size) { return size.m_width >= 0 && size.m_height >= 0; };
    const bool fits = valid(topLeft) && valid(topRight) && valid(bottomLeft) && valid(bottomRight)
        && topLeft.m_width + topRight.m_width <= rect.width() && bottomLeft.m_width + bottomRight.m_width <= rect.width()
        && topLeft.m_height + bottomLeft.m_height <= rect.height() && topRight.m_height + bottomRight.m_height <= rect.height();
    if (!fits) {
        CairoRectangle_nid_no_patch(EnsureContext(path), left, top, rect.width(), rect.height());
        if (!path.elements) return;
        path.elements->Append({{{left, top}}, PathElementType::MoveTo});
        path.elements->Append({{{right, top}}, PathElementType::LineTo});
        path.elements->Append({{{right, bottom}}, PathElementType::LineTo});
        path.elements->Append({{{right - rect.width(), bottom}}, PathElementType::LineTo});
        path.elements->Append({{}, PathElementType::CloseSubpath});
        AppendCurrentPoint(path);
        return;
    }

    constexpr float inset = 0.447715f;
    const auto corner = [&](FloatPoint vertex, FloatPoint incoming, FloatPoint outgoing) {
        const auto offset = [&](FloatPoint delta, float scale) -> FloatPoint {
            return {vertex.m_x + delta.m_x * scale, vertex.m_y + delta.m_y * scale};
        };
        LineTo(path, offset(incoming, 1));
        if (incoming.m_x != 0 || incoming.m_y != 0 || outgoing.m_x != 0 || outgoing.m_y != 0)
            CurveTo(path, offset(incoming, inset), offset(outgoing, inset), offset(outgoing, 1));
    };
    MoveTo(path, {left + topLeft.m_width, top});
    corner({right, top}, {-topRight.m_width, 0}, {0, topRight.m_height});
    corner({right, bottom}, {0, -bottomRight.m_height}, {-bottomRight.m_width, 0});
    corner({left, bottom}, {bottomLeft.m_width, 0}, {0, -bottomLeft.m_height});
    corner({left, top}, {0, topLeft.m_height}, {topLeft.m_width, 0});
    CloseSubpath(path);
}

void ConstructPath(Path& self) {
    (new (&self) Path)->elements.emplace();
}

void ConstructPath(Path& self, Path&& other) {
    new (&self) Path{std::exchange(other.context, nullptr), std::move(other.elements)};
}

}  // namespace

template<typename TPath>
void ConstructPath(TPath& self, const TPath& other) {
    new (&self) TPath;
    if (other.context) CopyContents(self, other);
}

template<typename TPath>
void AssignPath(TPath& self, const TPath& other) {
    if (&self == &other) return;
    if (!other.context) {
        ReplaceContext(self, nullptr);
        self.elements.emplace();
        return;
    }
    ClearPath(self);
    CopyContents(self, other);
}

template<typename TPath>
void DestroyPath(TPath& self) {
    self.elements.reset();
    ReplaceContext(self, nullptr);
}

template void ConstructPath(Path& self, const Path& other);
template void ConstructPath(Path610& self, const Path610& other);
template void AssignPath(Path& self, const Path& other);
template void AssignPath(Path610& self, const Path610& other);
template void DestroyPath(Path& self);
template void DestroyPath(Path610& self);

}  // namespace NKWebKit::WebCoreAbi

using namespace NKWebKit::WebCoreAbi;

extern "C" {

void APS5_VABI _ZN7WebCore4PathC1Ev(Path* self) {
    ConstructPath(Checked(self, __func__));
}

void APS5_VABI _ZN7WebCore4PathC2Ev(Path* self) {
    ConstructPath(Checked(self, __func__));
}

void APS5_VABI _ZN7WebCore4PathC1EOS0_(Path* self, Path& other) {
    ConstructPath(Checked(self, __func__), std::move(NKWebKit::CheckedGuest(&other, __func__)));
}

void APS5_VABI _ZN7WebCore4PathC2EOS0_(Path* self, Path& other) {
    ConstructPath(Checked(self, __func__), std::move(NKWebKit::CheckedGuest(&other, __func__)));
}

void APS5_VABI _ZN7WebCore4PathC1ERKS0_(Path* self, const Path& other) {
    ConstructPath(Checked(self, __func__), NKWebKit::CheckedGuest(&other, __func__));
}

void APS5_VABI _ZN7WebCore4PathC2ERKS0_(Path* self, const Path& other) {
    ConstructPath(Checked(self, __func__), NKWebKit::CheckedGuest(&other, __func__));
}

void APS5_VABI _ZN7WebCore4PathD1Ev(Path* self) {
    DestroyPath(Checked(self, __func__));
}

void APS5_VABI _ZN7WebCore4PathD2Ev(Path* self) {
    DestroyPath(Checked(self, __func__));
}

Path* APS5_VABI _ZN7WebCore4PathaSEOS0_(Path* self, Path& other) {
    Path& path = Checked(self, __func__);
    Path& source = NKWebKit::CheckedGuest(&other, __func__);
    ReplaceContext(path, std::exchange(source.context, nullptr));
    if (path.elements && source.elements) path.elements->Swap(*source.elements);
    else if (source.elements) path.elements.emplace(std::move(*source.elements));
    else path.elements.reset();
    return self;
}

Path* APS5_VABI _ZN7WebCore4PathaSERKS0_(Path* self, const Path& other) {
    AssignPath(Checked(self, __func__), NKWebKit::CheckedGuest(&other, __func__));
    return self;
}

void APS5_VABI _ZN7WebCore4Path5clearEv(Path* self) {
    ClearPath(Checked(self, __func__));
}

bool APS5_VABI _ZNK7WebCore4Path6isNullEv(const Path* self) {
    return !Checked(self, __func__).context;
}

std::size_t APS5_VABI _ZNK7WebCore4Path12elementCountEv(const Path* self) {
    std::size_t count = 0;
    ForEachElement(Checked(self, __func__), [&count](const PathElement&) { ++count; });
    return count;
}

void APS5_VABI _ZNK7WebCore4Path5applyERKN3WTF8FunctionIFvRKNS_11PathElementEEEE(const Path* self, const PathFunction& function) {
    const Path& path = Checked(self, __func__);
    PathFunctionWrapper* const wrapper = NKWebKit::LoadGuest(&function, __func__).wrapper;
    ForEachElement(path, [wrapper](const PathElement& element) { wrapper->vtable->call(wrapper, element); });
}

void APS5_VABI _ZN7WebCore4Path6moveToERKNS_10FloatPointE(Path* self, const FloatPoint& point) {
    Path& path = Checked(self, __func__);
    MoveTo(path, NKWebKit::LoadGuest(&point, __func__));
}

void APS5_VABI _ZN7WebCore4Path9addLineToERKNS_10FloatPointE(Path* self, const FloatPoint& point) {
    Path& path = Checked(self, __func__);
    LineTo(path, NKWebKit::LoadGuest(&point, __func__));
}

void APS5_VABI _ZN7WebCore4Path14addQuadCurveToERKNS_10FloatPointES3_(Path* self, const FloatPoint& controlPoint, const FloatPoint& endPoint) {
    Path& path = Checked(self, __func__);
    const FloatPoint control = NKWebKit::LoadGuest(&controlPoint, __func__);
    const FloatPoint end = NKWebKit::LoadGuest(&endPoint, __func__);
    CairoContext* const context = EnsureContext(path);
    double x = 0;
    double y = 0;
    CairoGetCurrentPoint_nid_no_patch(context, x, y);
    const double controlX = control.m_x;
    const double controlY = control.m_y;
    const double endX = end.m_x;
    const double endY = end.m_y;
    CairoCurveTo_nid_no_patch(context, x + 2.0 / 3.0 * (controlX - x), y + 2.0 / 3.0 * (controlY - y),
                              endX + 2.0 / 3.0 * (controlX - endX), endY + 2.0 / 3.0 * (controlY - endY), endX, endY);
    if (path.elements) path.elements->Append({{control, end}, PathElementType::QuadCurveTo});
}

void APS5_VABI _ZN7WebCore4Path16addBezierCurveToERKNS_10FloatPointES3_S3_(Path* self, const FloatPoint& controlPoint1, const FloatPoint& controlPoint2, const FloatPoint& endPoint) {
    Path& path = Checked(self, __func__);
    const FloatPoint control1 = NKWebKit::LoadGuest(&controlPoint1, __func__);
    const FloatPoint control2 = NKWebKit::LoadGuest(&controlPoint2, __func__);
    const FloatPoint end = NKWebKit::LoadGuest(&endPoint, __func__);
    CurveTo(path, control1, control2, end);
}

void APS5_VABI _ZN7WebCore4Path12closeSubpathEv(Path* self) {
    Path& path = Checked(self, __func__);
    CloseSubpath(path);
}

void APS5_VABI _ZN7WebCore4Path14addRoundedRectERKNS_9FloatRectERKNS_9FloatSizeENS0_19RoundedRectStrategyE(
    Path* self, const WebCore::FloatRect613& rect, const WebCore::FloatSize613& size, std::uint8_t) {
    Path& path = Checked(self, __func__);
    const auto bounds = NKWebKit::LoadGuest(&rect, __func__);
    if (bounds.width() <= 0 || bounds.height() <= 0) return;
    auto radius = NKWebKit::LoadGuest(&size, __func__);
    if (radius.m_width < 0) radius.m_width = radius.m_height < 0 ? 0 : radius.m_height;
    if (radius.m_height < 0) radius.m_height = radius.m_width;
    radius.m_width = std::min(radius.m_width, bounds.width() / 2);
    radius.m_height = std::min(radius.m_height, bounds.height() / 2);
    AppendRoundedRect(path, bounds, {radius, radius, radius, radius});
}

void APS5_VABI _ZN7WebCore4Path14addRoundedRectERKNS_16FloatRoundedRectENS0_19RoundedRectStrategyE(
    Path* self, const WebCore::FloatRoundedRect613& rounded, std::uint8_t) {
    Path& path = Checked(self, __func__);
    const auto bounds = NKWebKit::LoadGuest(&rounded, __func__);
    if (bounds.m_rect.width() <= 0 || bounds.m_rect.height() <= 0) return;
    AppendRoundedRect(path, bounds.m_rect, bounds.m_radii);
}

WebCore::FloatRect613 APS5_VABI _ZNK7WebCore4Path16fastBoundingRectEv(const Path* self) {
    const Path& path = Checked(self, __func__);
    if (!path.context) return {};
    if (path.elements && path.elements->Size() == 1 && path.elements->begin()->type == PathElementType::MoveTo)
        return {path.elements->begin()->points[0], {}};
    double x1 = 0;
    double y1 = 0;
    double x2 = 0;
    double y2 = 0;
    CairoGetPathExtents_nid_no_patch(path.context, x1, y1, x2, y2);
    return {{static_cast<float>(x1), static_cast<float>(y1)}, {static_cast<float>(x2 - x1), static_cast<float>(y2 - y1)}};
}
}
