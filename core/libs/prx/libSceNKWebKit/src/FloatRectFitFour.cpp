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
// https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/platform/graphics/FloatRect.cpp

#include "prx/libSceNKWebKit/include/FloatRectFitFourExports.hpp"
#include "prx/libSceNKWebKit/src/WebCoreTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <cerrno>

namespace {

struct ErrnoGuard {
    const int value = errno;
    ~ErrnoGuard() { errno = value; }
};

}

extern "C" {

void APS5_VABI _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_S3_(WebCore::FloatRect* self, const WebCore::FloatPoint& p0, const WebCore::FloatPoint& p1, const WebCore::FloatPoint& p2, const WebCore::FloatPoint& p3) {
    const ErrnoGuard errnoGuard;
    WebCore::FloatPoint point0{};
    if (!GuestCopyIn_nid_no_patch(&point0, &p0, sizeof(point0))) NotImplemented_nid_no_patch(__func__);
    WebCore::FloatPoint point1{};
    if (!GuestCopyIn_nid_no_patch(&point1, &p1, sizeof(point1))) NotImplemented_nid_no_patch(__func__);
    WebCore::FloatPoint point2{};
    if (!GuestCopyIn_nid_no_patch(&point2, &p2, sizeof(point2))) NotImplemented_nid_no_patch(__func__);
    WebCore::FloatPoint point3{};
    if (!GuestCopyIn_nid_no_patch(&point3, &p3, sizeof(point3))) NotImplemented_nid_no_patch(__func__);
    const float left = std::min(std::min(point0.m_x, point1.m_x), std::min(point2.m_x, point3.m_x));
    const float top = std::min(std::min(point0.m_y, point1.m_y), std::min(point2.m_y, point3.m_y));
    const float right = std::max(std::max(point0.m_x, point1.m_x), std::max(point2.m_x, point3.m_x));
    const float bottom = std::max(std::max(point0.m_y, point1.m_y), std::max(point2.m_y, point3.m_y));
    const WebCore::FloatRect result{{left, top}, {right - left, bottom - top}};
    const GuestArena::HostWrite guard(self, sizeof(result));
    if (!guard.Open() || !GuestWritable_nid_no_patch(self, sizeof(result)) ||
        !GuestCopyOut_nid_no_patch(self, &result, sizeof(result))) NotImplemented_nid_no_patch(__func__);
}

}
