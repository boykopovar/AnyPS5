// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/platform/graphics/transforms/ScaleTransformOperation.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/platform/graphics/transforms/ScaleTransformOperation.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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

bool IsScaleType(Type type) {
    return type == Type::ScaleX || type == Type::ScaleY || type == Type::Scale || type == Type::ScaleZ || type == Type::Scale3D;
}

Type PrimitiveTypeOf(Type type) {
    return type == Type::ScaleZ || type == Type::Scale3D ? Type::Scale3D : Type::Scale;
}

double Blend(double from, double to, double progress) {
    return from + (to - from) * progress;
}

WebCore::TransformOperationRef* RefSelf(WebCore::TransformOperationRef* result, WebCore::ScaleTransformOperation* self, const char* function) {
    auto* refCount = reinterpret_cast<std::uint32_t*>(reinterpret_cast<unsigned char*>(self) + offsetof(WebCore::TransformOperation, m_refCount));
    Write(refCount, Read(refCount, function) + 1, function);
    Write(result, WebCore::TransformOperationRef{self}, function);
    return result;
}

WebCore::TransformOperationRef* APS5_VABI ScaleSelfOrCopyWithResolvedCalculatedValues(WebCore::TransformOperationRef* result, WebCore::ScaleTransformOperation* self, const WebCore::FloatSize&) {
    return RefSelf(result, self, __func__);
}

Type APS5_VABI ScalePrimitiveType(const WebCore::ScaleTransformOperation* self) {
    return PrimitiveTypeOf(Read(self, __func__).m_type);
}

struct ScaleVtable {
    void (APS5_VABI* completeDestructor)(WebCore::ScaleTransformOperation*);
    void (APS5_VABI* deletingDestructor)(WebCore::ScaleTransformOperation*);
    WebCore::TransformOperationRef* (APS5_VABI* clone)(WebCore::TransformOperationRef*, const WebCore::ScaleTransformOperation*);
    WebCore::TransformOperationRef* (APS5_VABI* selfOrCopyWithResolvedCalculatedValues)(WebCore::TransformOperationRef*, WebCore::ScaleTransformOperation*, const WebCore::FloatSize&);
    bool (APS5_VABI* equal)(const WebCore::ScaleTransformOperation*, const WebCore::TransformOperation&);
    bool (APS5_VABI* isIdentity)(const WebCore::ScaleTransformOperation*);
    bool (APS5_VABI* apply)(const WebCore::ScaleTransformOperation*, WebCore::TransformationMatrix&, const WebCore::FloatSize&);
    WebCore::TransformOperationRef* (APS5_VABI* blend)(WebCore::TransformOperationRef*, WebCore::ScaleTransformOperation*, const WebCore::TransformOperation*, double, bool);
    Type (APS5_VABI* primitiveType)(const WebCore::ScaleTransformOperation*);
    bool (APS5_VABI* isAffectedByTransformOrigin)(const WebCore::ScaleTransformOperation*);
    bool (APS5_VABI* isRepresentableIn2D)(const WebCore::ScaleTransformOperation*);
    void (APS5_VABI* dump)(const WebCore::ScaleTransformOperation*, TextStream&);
};

struct ScaleVtableStorage {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    ScaleVtable dispatch;
};

const ScaleVtableStorage ScaleVtableInstance = {
    0,
    nullptr,
    {
        &_ZN7WebCore23ScaleTransformOperationD1Ev,
        &_ZN7WebCore23ScaleTransformOperationD0Ev,
        &_ZNK7WebCore23ScaleTransformOperation5cloneEv,
        &ScaleSelfOrCopyWithResolvedCalculatedValues,
        &_ZNK7WebCore23ScaleTransformOperationeqERKNS_18TransformOperationE,
        &_ZNK7WebCore23ScaleTransformOperation10isIdentityEv,
        &_ZNK7WebCore23ScaleTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE,
        &_ZN7WebCore23ScaleTransformOperation5blendEPKNS_18TransformOperationEdb,
        &ScalePrimitiveType,
        &_ZNK7WebCore23ScaleTransformOperation27isAffectedByTransformOriginEv,
        &_ZNK7WebCore23ScaleTransformOperation19isRepresentableIn2DEv,
        &_ZNK7WebCore23ScaleTransformOperation4dumpERN3WTF10TextStreamE,
    },
};

WebCore::ScaleTransformOperation Make(double x, double y, double z, Type type) {
    if (!IsScaleType(type)) throw std::invalid_argument("WebCore::ScaleTransformOperation: non-scale operation type");
    WebCore::ScaleTransformOperation object{};
    object.m_vptr = &ScaleVtableInstance.dispatch;
    object.m_refCount = 1;
    object.m_type = type;
    object.m_x = x;
    object.m_y = y;
    object.m_z = z;
    return object;
}

WebCore::TransformOperationRef* Create(WebCore::TransformOperationRef* result, double x, double y, double z, Type type, const char* function) {
    const WebCore::ScaleTransformOperation object = Make(x, y, z, type);
    auto* memory = static_cast<WebCore::ScaleTransformOperation*>(_ZN3WTF10fastMallocEm(sizeof(WebCore::ScaleTransformOperation)));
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
    case Type::ScaleX: return "scaleX";
    case Type::ScaleY: return "scaleY";
    case Type::Scale: return "scale";
    case Type::ScaleZ: return "scaleX";
    case Type::Scale3D: return "scale3d";
    default: APS5_INVALID_ARG_EX;
    }
}

}  // namespace

extern "C" {

WebCore::TransformOperationRef* APS5_VABI _ZN7WebCore23ScaleTransformOperation6createEddNS_18TransformOperation13OperationTypeE(WebCore::TransformOperationRef* result, double sx, double sy, Type type) {
    return Create(result, sx, sy, 1, type, __func__);
}

WebCore::TransformOperationRef* APS5_VABI _ZN7WebCore23ScaleTransformOperation6createEdddNS_18TransformOperation13OperationTypeE(WebCore::TransformOperationRef* result, double sx, double sy, double sz, Type type) {
    return Create(result, sx, sy, sz, type, __func__);
}

void APS5_VABI _ZN7WebCore23ScaleTransformOperationC1EdddNS_18TransformOperation13OperationTypeE(WebCore::ScaleTransformOperation* self, double sx, double sy, double sz, Type type) {
    Write(self, Make(sx, sy, sz, type), __func__);
}

void APS5_VABI _ZN7WebCore23ScaleTransformOperationC2EdddNS_18TransformOperation13OperationTypeE(WebCore::ScaleTransformOperation* self, double sx, double sy, double sz, Type type) {
    Write(self, Make(sx, sy, sz, type), __func__);
}

void APS5_VABI _ZN7WebCore23ScaleTransformOperationD2Ev(WebCore::ScaleTransformOperation*) {}

void APS5_VABI _ZN7WebCore23ScaleTransformOperationD1Ev(WebCore::ScaleTransformOperation*) {}

void APS5_VABI _ZN7WebCore23ScaleTransformOperationD0Ev(WebCore::ScaleTransformOperation* self) {
    _ZN3WTF8fastFreeEPv(self);
}

double APS5_VABI _ZNK7WebCore23ScaleTransformOperation1xEv(const WebCore::ScaleTransformOperation* self) {
    return Read(self, __func__).m_x;
}

double APS5_VABI _ZNK7WebCore23ScaleTransformOperation1yEv(const WebCore::ScaleTransformOperation* self) {
    return Read(self, __func__).m_y;
}

double APS5_VABI _ZNK7WebCore23ScaleTransformOperation1zEv(const WebCore::ScaleTransformOperation* self) {
    return Read(self, __func__).m_z;
}

bool APS5_VABI _ZNK7WebCore23ScaleTransformOperation10isIdentityEv(const WebCore::ScaleTransformOperation* self) {
    const auto local = Read(self, __func__);
    return local.m_x == 1 && local.m_y == 1 && local.m_z == 1;
}

bool APS5_VABI _ZNK7WebCore23ScaleTransformOperation19isRepresentableIn2DEv(const WebCore::ScaleTransformOperation* self) {
    return Read(self, __func__).m_z == 1;
}

bool APS5_VABI _ZNK7WebCore23ScaleTransformOperation27isAffectedByTransformOriginEv(const WebCore::ScaleTransformOperation* self) {
    return !_ZNK7WebCore23ScaleTransformOperation10isIdentityEv(self);
}

bool APS5_VABI _ZNK7WebCore23ScaleTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE(const WebCore::ScaleTransformOperation* self, WebCore::TransformationMatrix& transform, const WebCore::FloatSize&) {
    const auto local = Read(self, __func__);
    _ZN7WebCore20TransformationMatrix7scale3dEddd(&transform, local.m_x, local.m_y, local.m_z);
    return false;
}

WebCore::TransformOperationRef* APS5_VABI _ZNK7WebCore23ScaleTransformOperation5cloneEv(WebCore::TransformOperationRef* result, const WebCore::ScaleTransformOperation* self) {
    const auto local = Read(self, __func__);
    return Create(result, local.m_x, local.m_y, local.m_z, local.m_type, __func__);
}

bool APS5_VABI _ZNK7WebCore23ScaleTransformOperationeqERKNS_18TransformOperationE(const WebCore::ScaleTransformOperation* self, const WebCore::TransformOperation& other) {
    const auto local = Read(self, __func__);
    if (local.m_type != Read(&other, __func__).m_type) return false;
    const auto scale = Read(static_cast<const WebCore::ScaleTransformOperation*>(&other), __func__);
    return local.m_x == scale.m_x && local.m_y == scale.m_y && local.m_z == scale.m_z;
}

WebCore::TransformOperationRef* APS5_VABI _ZN7WebCore23ScaleTransformOperation5blendEPKNS_18TransformOperationEdb(WebCore::TransformOperationRef* result, WebCore::ScaleTransformOperation* self, const WebCore::TransformOperation* from, double progress, bool blendToIdentity) {
    const auto local = Read(self, __func__);
    if (blendToIdentity)
        return Create(result, Blend(local.m_x, 1.0, progress), Blend(local.m_y, 1.0, progress), Blend(local.m_z, 1.0, progress), local.m_type, __func__);
    if (!from) return Create(result, Blend(1.0, local.m_x, progress), Blend(1.0, local.m_y, progress), Blend(1.0, local.m_z, progress), local.m_type, __func__);
    const Type fromType = Read(from, __func__).m_type;
    Type outputType = local.m_type;
    if (fromType != local.m_type) {
        if (!IsScaleType(fromType)) return RefSelf(result, self, __func__);
        const Type primitive = PrimitiveTypeOf(local.m_type);
        outputType = PrimitiveTypeOf(fromType) == primitive ? primitive : Type::Scale3D;
    }
    const auto fromScale = Read(static_cast<const WebCore::ScaleTransformOperation*>(from), __func__);
    return Create(result, Blend(fromScale.m_x, local.m_x, progress), Blend(fromScale.m_y, local.m_y, progress), Blend(fromScale.m_z, local.m_z, progress), outputType, __func__);
}

void APS5_VABI _ZNK7WebCore23ScaleTransformOperation4dumpERN3WTF10TextStreamE(const WebCore::ScaleTransformOperation* self, TextStream& stream) {
    const auto local = Read(self, __func__);
    _ZN3WTF10TextStreamlsEPKc(&stream, TypeName(local.m_type));
    _ZN3WTF10TextStreamlsEPKc(&stream, "(");
    NKWebKit::WtfAbi::AppendRespectingIntegers(stream, local.m_x);
    _ZN3WTF10TextStreamlsEPKc(&stream, ", ");
    NKWebKit::WtfAbi::AppendRespectingIntegers(stream, local.m_y);
    _ZN3WTF10TextStreamlsEPKc(&stream, ", ");
    NKWebKit::WtfAbi::AppendRespectingIntegers(stream, local.m_z);
    _ZN3WTF10TextStreamlsEPKc(&stream, ")");
}

}
