// Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/graphics/FloatRect.cpp
/*
 * Copyright (C) 2003, 2006, 2007 Apple Inc.  All rights reserved.
 * Copyright (C) 2005 Nokia.  All rights reserved.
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
// Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WebCore/platform/graphics/FloatRect.h
/*
 * Copyright (C) 2003-2016 Apple Inc.  All rights reserved.
 * Copyright (C) 2005 Nokia.  All rights reserved.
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

#include "prx/libSceNKWebKit/include/FloatRectFitExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramFloatTypes.hpp"

#include <algorithm>

namespace {

void SetEdges(WebCore::FloatRect* self, const WebCore::FloatPoint& topLeft, const WebCore::FloatPoint& bottomRight, const char* caller) {
    WebCore::FloatRect613 rect = WebCore::LoadProgramFloats(self, caller);
    rect.m_location = topLeft;
    rect.m_size.m_width = bottomRight.m_x - topLeft.m_x;
    rect.m_size.m_height = bottomRight.m_y - topLeft.m_y;
    WebCore::StoreProgramFloats(self, rect, caller);
}

WebCore::FloatPoint Lowest(const WebCore::FloatPoint& first, const WebCore::FloatPoint& second) {
    return {std::min(first.m_x, second.m_x), std::min(first.m_y, second.m_y)};
}

WebCore::FloatPoint Highest(const WebCore::FloatPoint& first, const WebCore::FloatPoint& second) {
    return {std::max(first.m_x, second.m_x), std::max(first.m_y, second.m_y)};
}

}  // namespace

extern "C" {

void APS5_VABI _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_(WebCore::FloatRect* self, const WebCore::FloatPoint& p0, const WebCore::FloatPoint& p1) {
    const WebCore::FloatPoint point0 = NKWebKit::LoadGuest(&p0, __func__);
    const WebCore::FloatPoint point1 = NKWebKit::LoadGuest(&p1, __func__);
    SetEdges(self, Lowest(point0, point1), Highest(point0, point1), __func__);
}

void APS5_VABI _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_(WebCore::FloatRect* self, const WebCore::FloatPoint& p0, const WebCore::FloatPoint& p1, const WebCore::FloatPoint& p2) {
    const WebCore::FloatPoint point0 = NKWebKit::LoadGuest(&p0, __func__);
    const WebCore::FloatPoint point1 = NKWebKit::LoadGuest(&p1, __func__);
    const WebCore::FloatPoint point2 = NKWebKit::LoadGuest(&p2, __func__);
    SetEdges(self, Lowest(Lowest(point0, point1), point2), Highest(Highest(point0, point1), point2), __func__);
}

void APS5_VABI _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_S3_(WebCore::FloatRect* self, const WebCore::FloatPoint& p0, const WebCore::FloatPoint& p1, const WebCore::FloatPoint& p2, const WebCore::FloatPoint& p3) {
    const WebCore::FloatPoint point0 = NKWebKit::LoadGuest(&p0, __func__);
    const WebCore::FloatPoint point1 = NKWebKit::LoadGuest(&p1, __func__);
    const WebCore::FloatPoint point2 = NKWebKit::LoadGuest(&p2, __func__);
    const WebCore::FloatPoint point3 = NKWebKit::LoadGuest(&p3, __func__);
    SetEdges(self, Lowest(Lowest(point0, point1), Lowest(point2, point3)), Highest(Highest(point0, point1), Highest(point2, point3)), __func__);
}

}
