// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/platform/graphics/transforms/RotateTransformOperation.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/platform/graphics/transforms/RotateTransformOperation.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebCore/platform/graphics/transforms/TransformationMatrix.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/RotateTransformOperationExports.hpp"
#include "prx/libSceNKWebKit/include/WebCoreExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace {

using NKWebKit::WtfAbi::TextStream;
using Type = WebCore::TransformOperation::Type;

constexpr double kPi = 3.141592653589793;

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

bool IsRotateType(Type type) {
    return type == Type::RotateX || type == Type::RotateY || type == Type::RotateZ || type == Type::Rotate || type == Type::Rotate3D;
}

Type PrimitiveTypeOf(Type type) {
    return type == Type::Rotate ? Type::Rotate : Type::Rotate3D;
}

double Blend(double from, double to, double progress) {
    return from + (to - from) * progress;
}

struct NormalizedVector {
    float x;
    float y;
    float z;

    bool operator==(const NormalizedVector&) const = default;
};

NormalizedVector Normalize(const WebCore::RotateTransformOperation& operation) {
    const double length = std::hypot(operation.m_x, operation.m_y, operation.m_z);
    return {static_cast<float>(operation.m_x / length), static_cast<float>(operation.m_y / length), static_cast<float>(operation.m_z / length)};
}

WebCore::TransformOperationRef* RefSelf(WebCore::TransformOperationRef* result, WebCore::RotateTransformOperation* self, const char* function) {
    auto* refCount = reinterpret_cast<std::uint32_t*>(reinterpret_cast<unsigned char*>(self) + offsetof(WebCore::TransformOperation, m_refCount));
    Write(refCount, Read(refCount, function) + 1, function);
    Write(result, WebCore::TransformOperationRef{self}, function);
    return result;
}

WebCore::TransformOperationRef* APS5_VABI RotateSelfOrCopyWithResolvedCalculatedValues(WebCore::TransformOperationRef* result, WebCore::RotateTransformOperation* self, const WebCore::FloatSize&) {
    return RefSelf(result, self, __func__);
}

Type APS5_VABI RotatePrimitiveType(const WebCore::RotateTransformOperation* self) {
    return PrimitiveTypeOf(Read(self, __func__).m_type);
}

struct RotateVtable {
    void (APS5_VABI* completeDestructor)(WebCore::RotateTransformOperation*);
    void (APS5_VABI* deletingDestructor)(WebCore::RotateTransformOperation*);
    WebCore::TransformOperationRef* (APS5_VABI* clone)(WebCore::TransformOperationRef*, const WebCore::RotateTransformOperation*);
    WebCore::TransformOperationRef* (APS5_VABI* selfOrCopyWithResolvedCalculatedValues)(WebCore::TransformOperationRef*, WebCore::RotateTransformOperation*, const WebCore::FloatSize&);
    bool (APS5_VABI* equal)(const WebCore::RotateTransformOperation*, const WebCore::TransformOperation&);
    bool (APS5_VABI* isIdentity)(const WebCore::RotateTransformOperation*);
    bool (APS5_VABI* apply)(const WebCore::RotateTransformOperation*, WebCore::TransformationMatrix&, const WebCore::FloatSize&);
    WebCore::TransformOperationRef* (APS5_VABI* blend)(WebCore::TransformOperationRef*, WebCore::RotateTransformOperation*, const WebCore::TransformOperation*, double, bool);
    Type (APS5_VABI* primitiveType)(const WebCore::RotateTransformOperation*);
    bool (APS5_VABI* isAffectedByTransformOrigin)(const WebCore::RotateTransformOperation*);
    bool (APS5_VABI* isRepresentableIn2D)(const WebCore::RotateTransformOperation*);
    void (APS5_VABI* dump)(const WebCore::RotateTransformOperation*, TextStream&);
};

struct RotateVtableStorage {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    RotateVtable dispatch;
};

const RotateVtableStorage RotateVtableInstance = {
    0,
    nullptr,
    {
        &_ZN7WebCore24RotateTransformOperationD1Ev,
        &_ZN7WebCore24RotateTransformOperationD0Ev,
        &_ZNK7WebCore24RotateTransformOperation5cloneEv,
        &RotateSelfOrCopyWithResolvedCalculatedValues,
        &_ZNK7WebCore24RotateTransformOperationeqERKNS_18TransformOperationE,
        &_ZNK7WebCore24RotateTransformOperation10isIdentityEv,
        &_ZNK7WebCore24RotateTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE,
        &_ZN7WebCore24RotateTransformOperation5blendEPKNS_18TransformOperationEdb,
        &RotatePrimitiveType,
        &_ZNK7WebCore24RotateTransformOperation27isAffectedByTransformOriginEv,
        &_ZNK7WebCore24RotateTransformOperation19isRepresentableIn2DEv,
        &_ZNK7WebCore24RotateTransformOperation4dumpERN3WTF10TextStreamE,
    },
};

WebCore::RotateTransformOperation Make(double x, double y, double z, double angle, Type type) {
    if (!IsRotateType(type)) throw std::invalid_argument("WebCore::RotateTransformOperation: non-rotate operation type");
    WebCore::RotateTransformOperation object{};
    object.m_vptr = &RotateVtableInstance.dispatch;
    object.m_refCount = 1;
    object.m_type = type;
    object.m_x = x;
    object.m_y = y;
    object.m_z = z;
    object.m_angle = angle;
    return object;
}

WebCore::TransformOperationRef* Create(WebCore::TransformOperationRef* result, double x, double y, double z, double angle, Type type, const char* function) {
    const WebCore::RotateTransformOperation object = Make(x, y, z, angle, type);
    auto* memory = static_cast<WebCore::RotateTransformOperation*>(_ZN3WTF10fastMallocEm(sizeof(WebCore::RotateTransformOperation)));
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
    case Type::RotateX: return "rotateX";
    case Type::RotateY: return "rotateY";
    case Type::RotateZ: return "rotateZ";
    case Type::Rotate: return "rotate";
    case Type::Rotate3D: return "rotate3d";
    default: APS5_INVALID_ARG_EX;
    }
}

}  // namespace

extern "C" {

WebCore::TransformationMatrix& APS5_VABI _ZN7WebCore20TransformationMatrix8rotate3dEdddd(WebCore::TransformationMatrix* self, double x, double y, double z, double angle) {
    const double length = std::hypot(x, y, z);
    if (length == 0) return *self;
    if (length != 1) {
        x /= length;
        y /= length;
        z /= length;
    }
    const double radians = angle * kPi / 180.0;
    const double sinTheta = std::sin(radians);
    const double cosTheta = std::cos(radians);
    WebCore::TransformationMatrix mat;
    if (x == 1.0 && y == 0.0 && z == 0.0) {
        mat.m_matrix[1][1] = cosTheta;
        mat.m_matrix[1][2] = sinTheta;
        mat.m_matrix[2][1] = -sinTheta;
        mat.m_matrix[2][2] = cosTheta;
    } else if (x == 0.0 && y == 1.0 && z == 0.0) {
        mat.m_matrix[0][0] = cosTheta;
        mat.m_matrix[0][2] = -sinTheta;
        mat.m_matrix[2][0] = sinTheta;
        mat.m_matrix[2][2] = cosTheta;
    } else if (x == 0.0 && y == 0.0 && z == 1.0) {
        mat.m_matrix[0][0] = cosTheta;
        mat.m_matrix[0][1] = sinTheta;
        mat.m_matrix[1][0] = -sinTheta;
        mat.m_matrix[1][1] = cosTheta;
    } else {
        const double oneMinusCosTheta = 1 - cosTheta;
        mat.m_matrix[0][0] = cosTheta + x * x * oneMinusCosTheta;
        mat.m_matrix[0][1] = y * x * oneMinusCosTheta + z * sinTheta;
        mat.m_matrix[0][2] = z * x * oneMinusCosTheta - y * sinTheta;
        mat.m_matrix[1][0] = x * y * oneMinusCosTheta - z * sinTheta;
        mat.m_matrix[1][1] = cosTheta + y * y * oneMinusCosTheta;
        mat.m_matrix[1][2] = z * y * oneMinusCosTheta + x * sinTheta;
        mat.m_matrix[2][0] = x * z * oneMinusCosTheta + y * sinTheta;
        mat.m_matrix[2][1] = y * z * oneMinusCosTheta - x * sinTheta;
        mat.m_matrix[2][2] = cosTheta + z * z * oneMinusCosTheta;
    }
    return _ZN7WebCore20TransformationMatrix8multiplyERKS0_(self, mat);
}

WebCore::TransformOperationRef* APS5_VABI _ZN7WebCore24RotateTransformOperation6createEdNS_18TransformOperation13OperationTypeE(WebCore::TransformOperationRef* result, double angle, Type type) {
    return Create(result, 0, 0, 1, angle, type, __func__);
}

WebCore::TransformOperationRef* APS5_VABI _ZN7WebCore24RotateTransformOperation6createEddddNS_18TransformOperation13OperationTypeE(WebCore::TransformOperationRef* result, double x, double y, double z, double angle, Type type) {
    return Create(result, x, y, z, angle, type, __func__);
}

void APS5_VABI _ZN7WebCore24RotateTransformOperationC1EddddNS_18TransformOperation13OperationTypeE(WebCore::RotateTransformOperation* self, double x, double y, double z, double angle, Type type) {
    Write(self, Make(x, y, z, angle, type), __func__);
}

void APS5_VABI _ZN7WebCore24RotateTransformOperationC2EddddNS_18TransformOperation13OperationTypeE(WebCore::RotateTransformOperation* self, double x, double y, double z, double angle, Type type) {
    Write(self, Make(x, y, z, angle, type), __func__);
}

void APS5_VABI _ZN7WebCore24RotateTransformOperationD2Ev(WebCore::RotateTransformOperation*) {}

void APS5_VABI _ZN7WebCore24RotateTransformOperationD1Ev(WebCore::RotateTransformOperation*) {}

void APS5_VABI _ZN7WebCore24RotateTransformOperationD0Ev(WebCore::RotateTransformOperation* self) {
    _ZN3WTF8fastFreeEPv(self);
}

double APS5_VABI _ZNK7WebCore24RotateTransformOperation1xEv(const WebCore::RotateTransformOperation* self) {
    return Read(self, __func__).m_x;
}

double APS5_VABI _ZNK7WebCore24RotateTransformOperation1yEv(const WebCore::RotateTransformOperation* self) {
    return Read(self, __func__).m_y;
}

double APS5_VABI _ZNK7WebCore24RotateTransformOperation1zEv(const WebCore::RotateTransformOperation* self) {
    return Read(self, __func__).m_z;
}

double APS5_VABI _ZNK7WebCore24RotateTransformOperation5angleEv(const WebCore::RotateTransformOperation* self) {
    return Read(self, __func__).m_angle;
}

bool APS5_VABI _ZNK7WebCore24RotateTransformOperation10isIdentityEv(const WebCore::RotateTransformOperation* self) {
    return !Read(self, __func__).m_angle;
}

bool APS5_VABI _ZNK7WebCore24RotateTransformOperation19isRepresentableIn2DEv(const WebCore::RotateTransformOperation* self) {
    const auto local = Read(self, __func__);
    return (!local.m_x && !local.m_y) || !local.m_angle;
}

bool APS5_VABI _ZNK7WebCore24RotateTransformOperation27isAffectedByTransformOriginEv(const WebCore::RotateTransformOperation* self) {
    return !_ZNK7WebCore24RotateTransformOperation10isIdentityEv(self);
}

bool APS5_VABI _ZNK7WebCore24RotateTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE(const WebCore::RotateTransformOperation* self, WebCore::TransformationMatrix& transform, const WebCore::FloatSize&) {
    const auto local = Read(self, __func__);
    if (local.m_type == Type::Rotate)
        _ZN7WebCore20TransformationMatrix6rotateEd(&transform, local.m_angle);
    else
        _ZN7WebCore20TransformationMatrix8rotate3dEdddd(&transform, local.m_x, local.m_y, local.m_z, local.m_angle);
    return false;
}

WebCore::TransformOperationRef* APS5_VABI _ZNK7WebCore24RotateTransformOperation5cloneEv(WebCore::TransformOperationRef* result, const WebCore::RotateTransformOperation* self) {
    const auto local = Read(self, __func__);
    return Create(result, local.m_x, local.m_y, local.m_z, local.m_angle, local.m_type, __func__);
}

bool APS5_VABI _ZNK7WebCore24RotateTransformOperationeqERKNS_18TransformOperationE(const WebCore::RotateTransformOperation* self, const WebCore::TransformOperation& other) {
    const auto local = Read(self, __func__);
    if (local.m_type != Read(&other, __func__).m_type) return false;
    const auto rotate = Read(static_cast<const WebCore::RotateTransformOperation*>(&other), __func__);
    return local.m_x == rotate.m_x && local.m_y == rotate.m_y && local.m_z == rotate.m_z && local.m_angle == rotate.m_angle;
}

WebCore::TransformOperationRef* APS5_VABI _ZN7WebCore24RotateTransformOperation5blendEPKNS_18TransformOperationEdb(WebCore::TransformOperationRef* result, WebCore::RotateTransformOperation* self, const WebCore::TransformOperation* from, double progress, bool blendToIdentity) {
    const auto local = Read(self, __func__);
    if (blendToIdentity) return Create(result, local.m_x, local.m_y, local.m_z, local.m_angle - local.m_angle * progress, local.m_type, __func__);
    Type outputType = local.m_type;
    double fromAngle = 0.0;
    NormalizedVector fromVector{0, 0, 1};
    if (from) {
        const Type fromType = Read(from, __func__).m_type;
        if (fromType != local.m_type) {
            if (!IsRotateType(fromType)) return RefSelf(result, self, __func__);
            const Type primitive = PrimitiveTypeOf(local.m_type);
            outputType = PrimitiveTypeOf(fromType) == primitive ? primitive : Type::Rotate3D;
        }
        const auto fromRotate = Read(static_cast<const WebCore::RotateTransformOperation*>(from), __func__);
        fromAngle = fromRotate.m_angle;
        fromVector = Normalize(fromRotate);
    }
    const NormalizedVector toVector = Normalize(local);
    if (!fromAngle || !local.m_angle || fromVector == toVector) {
        const NormalizedVector vector = (!fromAngle && local.m_angle) ? toVector : fromVector;
        return Create(result, vector.x, vector.y, vector.z, Blend(fromAngle, local.m_angle, progress), outputType, __func__);
    }
    NotImplemented_nid_no_patch(__func__);
}

void APS5_VABI _ZNK7WebCore24RotateTransformOperation4dumpERN3WTF10TextStreamE(const WebCore::RotateTransformOperation* self, TextStream& stream) {
    const auto local = Read(self, __func__);
    _ZN3WTF10TextStreamlsEPKc(&stream, TypeName(local.m_type));
    _ZN3WTF10TextStreamlsEPKc(&stream, "(");
    NKWebKit::WtfAbi::AppendRespectingIntegers(stream, local.m_x);
    _ZN3WTF10TextStreamlsEPKc(&stream, ", ");
    NKWebKit::WtfAbi::AppendRespectingIntegers(stream, local.m_y);
    _ZN3WTF10TextStreamlsEPKc(&stream, ", ");
    NKWebKit::WtfAbi::AppendRespectingIntegers(stream, local.m_z);
    _ZN3WTF10TextStreamlsEPKc(&stream, ", ");
    NKWebKit::WtfAbi::AppendRespectingIntegers(stream, local.m_angle);
    _ZN3WTF10TextStreamlsEPKc(&stream, "deg)");
}

}
