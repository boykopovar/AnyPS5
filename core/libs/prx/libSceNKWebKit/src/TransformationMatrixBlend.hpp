// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/animation/AnimationUtilities.h
/*
 * Copyright (C) 2011-2019 Apple Inc.  All rights reserved.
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

#include "prx/libSceNKWebKit/src/WebCoreTypes.hpp"

#include <cstddef>
#include <cmath>
#include <cstdint>

namespace NKWebKit::Transforms {

enum class CompositeOperation : std::uint8_t { Replace, Add, Accumulate };

struct BlendingContext {
    double progress{0};
    bool isDiscrete{false};
    CompositeOperation compositeOperation{CompositeOperation::Replace};
};

static_assert(sizeof(BlendingContext) == 16);
static_assert(offsetof(BlendingContext, isDiscrete) == 8);
static_assert(offsetof(BlendingContext, compositeOperation) == 9);

template<typename TValue>
TValue Blend(TValue from, TValue to, const BlendingContext& context) {
    if (context.compositeOperation == CompositeOperation::Replace) return static_cast<TValue>(from + (to - from) * context.progress);
    return static_cast<TValue>(from + from + (to - from) * context.progress);
}

struct Decomposed4 {
    double scale[3];
    double skewXY, skewXZ, skewYZ;
    double quaternion[4];
    double translate[3];
    double perspective[4];
};

bool IsIdentity(const WebCore::TransformationMatrix& matrix);
bool IsAffine(const WebCore::TransformationMatrix& matrix);
bool Equal(const WebCore::TransformationMatrix& first, const WebCore::TransformationMatrix& second);
WebCore::TransformationMatrix AffineMatrix(double a, double b, double c, double d, double e, double f);
double Rad2Deg(double radians);
void Multiply(WebCore::TransformationMatrix& self, const WebCore::TransformationMatrix& other);
inline double Magnitude(double x, double y, double z) {
    return std::sqrt(x * x + y * y + z * z);
}

void Scale3d(WebCore::TransformationMatrix& self, double sx, double sy, double sz);
void Skew(WebCore::TransformationMatrix& self, double angleX, double angleY);
void Translate3d(WebCore::TransformationMatrix& self, double tx, double ty, double tz);
void Rotate(WebCore::TransformationMatrix& self, double angle);
void Rotate3d(WebCore::TransformationMatrix& self, double x, double y, double z, double angle);
bool Decompose4(const WebCore::TransformationMatrix& self, Decomposed4& result);
void BlendMatrix(WebCore::TransformationMatrix& self, const WebCore::TransformationMatrix& from, double progress, CompositeOperation operation = CompositeOperation::Replace);

}  // namespace NKWebKit::Transforms
