// https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/GeometryUtilities.cpp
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

#include "prx/libSceNKWebKit/include/LineIntersectionExports.hpp"
#include "prx/libc/include/General.hpp"

namespace {

WebCore::FloatPoint ReadPoint(const WebCore::FloatPoint& point, const char* function) {
    WebCore::FloatPoint value;
    if (!GuestCopyIn_nid_no_patch(&value, &point, sizeof(value))) NotImplemented_nid_no_patch(function);
    return value;
}

}

extern "C" bool APS5_VABI _ZN7WebCore16findIntersectionERKNS_10FloatPointES2_S2_S2_RS0_(const WebCore::FloatPoint& p1, const WebCore::FloatPoint& p2, const WebCore::FloatPoint& d1, const WebCore::FloatPoint& d2, WebCore::FloatPoint& intersection) {
    const auto first = ReadPoint(p1, __func__);
    const auto second = ReadPoint(p2, __func__);
    const auto third = ReadPoint(d1, __func__);
    const auto fourth = ReadPoint(d2, __func__);
    const float pxLength = second.m_x - first.m_x;
    const float pyLength = second.m_y - first.m_y;
    const float dxLength = fourth.m_x - third.m_x;
    const float dyLength = fourth.m_y - third.m_y;
    const float denominator = pxLength * dyLength - pyLength * dxLength;
    if (!denominator) return false;
    const float parameter = ((third.m_x - first.m_x) * dyLength - (third.m_y - first.m_y) * dxLength) / denominator;
    const WebCore::FloatPoint result{first.m_x + parameter * pxLength, first.m_y + parameter * pyLength};
    if (!GuestCopyOut_nid_no_patch(&intersection, &result, sizeof(result))) NotImplemented_nid_no_patch(__func__);
    return true;
}
