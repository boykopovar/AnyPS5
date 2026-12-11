// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/platform/graphics/transforms/SkewTransformOperation.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 1999 Antti Koivisto (koivisto@kde.org)
 * Copyright (C) 2004, 2005, 2006, 2007, 2008 Apple Inc. All rights reserved.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/platform/graphics/transforms/SkewTransformOperation.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2000 Lars Knoll (knoll@kde.org)
 *           (C) 2000 Antti Koivisto (koivisto@kde.org)
 *           (C) 2000 Dirk Mueller (mueller@kde.org)
 * Copyright (C) 2003, 2005-2008, 2017 Apple Inc. All rights reserved.
 * Copyright (C) 2006 Graham Dennis (graham.dennis@gmail.com)
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/platform/graphics/transforms/TransformOperation.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2016 Apple Inc.  All rights reserved.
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
#include "prx/libSceNKWebKit/include/WebCoreExports.hpp"
#include "prx/libSceNKWebKit/include/WebCoreTransformExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace {

using NKWebKit::WtfAbi::TextStream;
using Type = WebCore::TransformOperation::Type;

template<typename T>
T Read(const T* pointer, const char* function) {
    T value{};
    if (!GuestCopyIn_nid_no_patch(&value, pointer, sizeof(T))) GuestFault_nid_no_patch(function);
    return value;
}

template<typename T>
void Write(T* pointer, const T& value, const char* function) {
    if (!GuestCopyOut_nid_no_patch(pointer, &value, sizeof(T))) GuestFault_nid_no_patch(function);
}

bool IsSkewType(Type type) {
    return type == Type::SkewX || type == Type::SkewY || type == Type::Skew;
}

double Blend(double from, double to, double progress) {
    return from + (to - from) * progress;
}

WebCore::TransformOperationRef* RefSelf(WebCore::TransformOperationRef* result, WebCore::SkewTransformOperation* self, const char* function) {
    auto* refCount = reinterpret_cast<std::uint32_t*>(reinterpret_cast<unsigned char*>(self) + offsetof(WebCore::TransformOperation, m_refCount));
    Write(refCount, Read(refCount, function) + 1, function);
    Write(result, WebCore::TransformOperationRef{self}, function);
    return result;
}

WebCore::TransformOperationRef* APS5_VABI SkewSelfOrCopyWithResolvedCalculatedValues(WebCore::TransformOperationRef* result, WebCore::SkewTransformOperation* self, const WebCore::FloatSize&) {
    return RefSelf(result, self, __func__);
}

Type APS5_VABI SkewPrimitiveType(const WebCore::SkewTransformOperation* self) {
    return Read(self, __func__).m_type;
}

bool APS5_VABI SkewIsRepresentableIn2D(const WebCore::SkewTransformOperation*) {
    return true;
}

struct SkewVtable {
    void (APS5_VABI* completeDestructor)(WebCore::SkewTransformOperation*);
    void (APS5_VABI* deletingDestructor)(WebCore::SkewTransformOperation*);
    WebCore::TransformOperationRef* (APS5_VABI* clone)(WebCore::TransformOperationRef*, const WebCore::SkewTransformOperation*);
    WebCore::TransformOperationRef* (APS5_VABI* selfOrCopyWithResolvedCalculatedValues)(WebCore::TransformOperationRef*, WebCore::SkewTransformOperation*, const WebCore::FloatSize&);
    bool (APS5_VABI* equal)(const WebCore::SkewTransformOperation*, const WebCore::TransformOperation&);
    bool (APS5_VABI* isIdentity)(const WebCore::SkewTransformOperation*);
    bool (APS5_VABI* apply)(const WebCore::SkewTransformOperation*, WebCore::TransformationMatrix&, const WebCore::FloatSize&);
    WebCore::TransformOperationRef* (APS5_VABI* blend)(WebCore::TransformOperationRef*, WebCore::SkewTransformOperation*, const WebCore::TransformOperation*, double, bool);
    Type (APS5_VABI* primitiveType)(const WebCore::SkewTransformOperation*);
    bool (APS5_VABI* isAffectedByTransformOrigin)(const WebCore::SkewTransformOperation*);
    bool (APS5_VABI* isRepresentableIn2D)(const WebCore::SkewTransformOperation*);
    void (APS5_VABI* dump)(const WebCore::SkewTransformOperation*, TextStream&);
};

struct SkewVtableStorage {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    SkewVtable dispatch;
};

const SkewVtableStorage SkewVtableInstance = {
    0,
    nullptr,
    {
        &_ZN7WebCore22SkewTransformOperationD1Ev,
        &_ZN7WebCore22SkewTransformOperationD0Ev,
        &_ZNK7WebCore22SkewTransformOperation5cloneEv,
        &SkewSelfOrCopyWithResolvedCalculatedValues,
        &_ZNK7WebCore22SkewTransformOperationeqERKNS_18TransformOperationE,
        &_ZNK7WebCore22SkewTransformOperation10isIdentityEv,
        &_ZNK7WebCore22SkewTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE,
        &_ZN7WebCore22SkewTransformOperation5blendEPKNS_18TransformOperationEdb,
        &SkewPrimitiveType,
        &_ZNK7WebCore22SkewTransformOperation27isAffectedByTransformOriginEv,
        &SkewIsRepresentableIn2D,
        &_ZNK7WebCore22SkewTransformOperation4dumpERN3WTF10TextStreamE,
    },
};

WebCore::SkewTransformOperation Make(double angleX, double angleY, Type type) {
    if (!IsSkewType(type)) throw std::invalid_argument("WebCore::SkewTransformOperation: non-skew operation type");
    WebCore::SkewTransformOperation object{};
    object.m_vptr = &SkewVtableInstance.dispatch;
    object.m_refCount = 1;
    object.m_type = type;
    object.m_angleX = angleX;
    object.m_angleY = angleY;
    return object;
}

WebCore::TransformOperationRef* Create(WebCore::TransformOperationRef* result, double angleX, double angleY, Type type, const char* function) {
    const WebCore::SkewTransformOperation object = Make(angleX, angleY, type);
    auto* memory = static_cast<WebCore::SkewTransformOperation*>(_ZN3WTF10fastMallocEm(sizeof(WebCore::SkewTransformOperation)));
    *memory = object;
    const WebCore::TransformOperationRef reference{memory};
    if (!GuestCopyOut_nid_no_patch(result, &reference, sizeof(reference))) {
        _ZN3WTF8fastFreeEPv(memory);
        GuestFault_nid_no_patch(function);
    }
    return result;
}

const char* TypeName(Type type) {
    switch (type) {
    case Type::SkewX: return "skewX";
    case Type::SkewY: return "skewY";
    case Type::Skew: return "skew";
    default: APS5_INVALID_ARG_EX;
    }
}

}  // namespace

extern "C" {

WebCore::TransformOperationRef* APS5_VABI _ZN7WebCore22SkewTransformOperation6createEddNS_18TransformOperation13OperationTypeE(WebCore::TransformOperationRef* result, double angleX, double angleY, Type type) {
    return Create(result, angleX, angleY, type, __func__);
}

void APS5_VABI _ZN7WebCore22SkewTransformOperationC1EddNS_18TransformOperation13OperationTypeE(WebCore::SkewTransformOperation* self, double angleX, double angleY, Type type) {
    Write(self, Make(angleX, angleY, type), __func__);
}

void APS5_VABI _ZN7WebCore22SkewTransformOperationC2EddNS_18TransformOperation13OperationTypeE(WebCore::SkewTransformOperation* self, double angleX, double angleY, Type type) {
    Write(self, Make(angleX, angleY, type), __func__);
}

void APS5_VABI _ZN7WebCore22SkewTransformOperationD2Ev(WebCore::SkewTransformOperation*) {}

void APS5_VABI _ZN7WebCore22SkewTransformOperationD1Ev(WebCore::SkewTransformOperation*) {}

void APS5_VABI _ZN7WebCore22SkewTransformOperationD0Ev(WebCore::SkewTransformOperation* self) {
    _ZN3WTF8fastFreeEPv(self);
}

double APS5_VABI _ZNK7WebCore22SkewTransformOperation6angleXEv(const WebCore::SkewTransformOperation* self) {
    return Read(self, __func__).m_angleX;
}

double APS5_VABI _ZNK7WebCore22SkewTransformOperation6angleYEv(const WebCore::SkewTransformOperation* self) {
    return Read(self, __func__).m_angleY;
}

bool APS5_VABI _ZNK7WebCore22SkewTransformOperation10isIdentityEv(const WebCore::SkewTransformOperation* self) {
    const auto local = Read(self, __func__);
    return local.m_angleX == 0 && local.m_angleY == 0;
}

bool APS5_VABI _ZNK7WebCore22SkewTransformOperation27isAffectedByTransformOriginEv(const WebCore::SkewTransformOperation* self) {
    return !_ZNK7WebCore22SkewTransformOperation10isIdentityEv(self);
}

bool APS5_VABI _ZNK7WebCore22SkewTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE(const WebCore::SkewTransformOperation* self, WebCore::TransformationMatrix& transform, const WebCore::FloatSize&) {
    const auto local = Read(self, __func__);
    _ZN7WebCore20TransformationMatrix4skewEdd(&transform, local.m_angleX, local.m_angleY);
    return false;
}

WebCore::TransformOperationRef* APS5_VABI _ZNK7WebCore22SkewTransformOperation5cloneEv(WebCore::TransformOperationRef* result, const WebCore::SkewTransformOperation* self) {
    const auto local = Read(self, __func__);
    return Create(result, local.m_angleX, local.m_angleY, local.m_type, __func__);
}

bool APS5_VABI _ZNK7WebCore22SkewTransformOperationeqERKNS_18TransformOperationE(const WebCore::SkewTransformOperation* self, const WebCore::TransformOperation& other) {
    const auto local = Read(self, __func__);
    if (local.m_type != Read(&other, __func__).m_type) return false;
    const auto skew = Read(static_cast<const WebCore::SkewTransformOperation*>(&other), __func__);
    return local.m_angleX == skew.m_angleX && local.m_angleY == skew.m_angleY;
}

WebCore::TransformOperationRef* APS5_VABI _ZN7WebCore22SkewTransformOperation5blendEPKNS_18TransformOperationEdb(WebCore::TransformOperationRef* result, WebCore::SkewTransformOperation* self, const WebCore::TransformOperation* from, double progress, bool blendToIdentity) {
    const auto local = Read(self, __func__);
    if (blendToIdentity)
        return Create(result, Blend(local.m_angleX, 0.0, progress), Blend(local.m_angleY, 0.0, progress), local.m_type, __func__);
    if (!from) return Create(result, Blend(0.0, local.m_angleX, progress), Blend(0.0, local.m_angleY, progress), local.m_type, __func__);
    if (Read(from, __func__).m_type != local.m_type) return RefSelf(result, self, __func__);
    const auto fromSkew = Read(static_cast<const WebCore::SkewTransformOperation*>(from), __func__);
    return Create(result, Blend(fromSkew.m_angleX, local.m_angleX, progress), Blend(fromSkew.m_angleY, local.m_angleY, progress), local.m_type, __func__);
}

void APS5_VABI _ZNK7WebCore22SkewTransformOperation4dumpERN3WTF10TextStreamE(const WebCore::SkewTransformOperation* self, TextStream& stream) {
    const auto local = Read(self, __func__);
    _ZN3WTF10TextStreamlsEPKc(&stream, TypeName(local.m_type));
    _ZN3WTF10TextStreamlsEPKc(&stream, "(");
    NKWebKit::WtfAbi::AppendRespectingIntegers(stream, local.m_angleX);
    _ZN3WTF10TextStreamlsEPKc(&stream, "deg, ");
    NKWebKit::WtfAbi::AppendRespectingIntegers(stream, local.m_angleY);
    _ZN3WTF10TextStreamlsEPKc(&stream, "deg)");
}

}
