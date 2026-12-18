/*
 * Copyright (C) 2005, 2006, 2013 Apple Inc.  All rights reserved.
 * Copyright (C) 2009 Torch Mobile, Inc.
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
// https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/transforms/TransformationMatrix.cpp

#include "prx/libSceNKWebKit/include/TransformationMatrixScale3dExports.hpp"
#include "prx/libSceNKWebKit/src/WebCoreTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>

namespace {

struct ErrnoGuard {
    const int value = errno;
    ~ErrnoGuard() { errno = value; }
};

}

extern "C" {

WebCore::TransformationMatrix& APS5_VABI _ZN7WebCore20TransformationMatrix7scale3dEddd(WebCore::TransformationMatrix* self, double sx, double sy, double sz) {
    const ErrnoGuard errnoGuard;
    WebCore::TransformationMatrix result;
    if (!GuestCopyIn_nid_no_patch(&result, self, sizeof(result))) NotImplemented_nid_no_patch(__func__);
    for (unsigned row = 0; row < 4; ++row) result.m_matrix[0][row] *= sx;
    for (unsigned row = 0; row < 4; ++row) result.m_matrix[1][row] *= sy;
    for (unsigned row = 0; row < 4; ++row) result.m_matrix[2][row] *= sz;
    const GuestArena::HostWrite guard(self, sizeof(result));
    if (!guard.Open() || !GuestWritable_nid_no_patch(self, sizeof(result)) ||
        !GuestCopyOut_nid_no_patch(self, &result, sizeof(result))) NotImplemented_nid_no_patch(__func__);
    return *self;
}

}
