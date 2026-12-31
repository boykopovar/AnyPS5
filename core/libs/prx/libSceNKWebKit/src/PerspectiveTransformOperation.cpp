/*
 * Copyright (C) 2009 Apple Inc. All rights reserved.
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
/*
 * Derived from Source/WebCore/platform/graphics/transforms/PerspectiveTransformOperation.h@c55364d53f971f63a709976f168d932d558b8909
 * Derived from Source/WebCore/platform/graphics/transforms/PerspectiveTransformOperation.cpp@c55364d53f971f63a709976f168d932d558b8909
 */
/*
    Copyright (C) 1999 Lars Knoll (knoll@kde.org)
    Copyright (C) 2006, 2008, 2014 Apple Inc. All rights reserved.
    Copyright (C) 2011 Rik Cabanier (cabanier@adobe.com)
    Copyright (C) 2011 Adobe Systems Incorporated. All rights reserved.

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

    Derived from Source/WebCore/platform/Length.h@c55364d53f971f63a709976f168d932d558b8909
*/

#include "prx/libSceNKWebKit/include/PerspectiveTransformOperationExports.hpp"

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/LegacyExports.hpp"
#include "prx/libSceNKWebKit/include/WebCoreExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/LengthValue.hpp"
#include "prx/libSceNKWebKit/src/WtfTextAbi.hpp"

#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

using WebCore::LegacyLength;
using WebCore::LegacyLengthType;

template<typename T>
T ReadGuestValue(const T* pointer, const char* function) {
    T value{};
    if (!GuestCopyIn_nid_no_patch(&value, pointer, sizeof(T)))
        throw std::invalid_argument(std::string(function) + ": unreadable guest value");
    return value;
}

void RequireWritableGuestBytes(void* pointer, std::size_t size, const char* function) {
    if (!size) return;
    bool ok = false;
    {
        const GuestArena::HostWrite guard(pointer, size);
        ok = guard.Open() && GuestWritable_nid_no_patch(pointer, size);
    }
    if (!ok) throw std::invalid_argument(std::string(function) + ": unwritable guest value");
}

template<typename T>
void RequireWritableGuestValue(T* pointer, const char* function) {
    RequireWritableGuestBytes(pointer, sizeof(T), function);
}

template<typename T>
bool TryPublishGuestValue(T* pointer, const T& value, const T& previous, bool canRestore) {
    if (GuestCopyOut_nid_no_patch(pointer, &value, sizeof(T))) return true;
    if (canRestore) static_cast<void>(GuestCopyOut_nid_no_patch(pointer, &previous, sizeof(T)));
    return false;
}

template<typename T>
bool TrySnapshotGuestValue(const T* pointer, T& value) {
    try {
        return GuestCopyIn_nid_no_patch(&value, pointer, sizeof(T));
    } catch (const std::runtime_error&) {
        return false;
    }
}

struct FastMallocGuard {
    void* ptr = nullptr;

    ~FastMallocGuard() {
        if (ptr) {
            try {
                _ZN3WTF8fastFreeEPv(ptr);
            } catch (...) {
            }
        }
    }
};

float LengthValue(const LegacyLength& length) {
    return length.m_isFloat ? length.m_floatValue : static_cast<float>(length.m_intValue);
}

WebCore::Length ToLength(const LegacyLength& legacy) {
    WebCore::Length length{};
    if (legacy.m_isFloat) length.m_floatValue = legacy.m_floatValue;
    else length.m_intValue = legacy.m_intValue;
    length.m_type = static_cast<WebCore::LengthType>(legacy.m_type);
    length.m_hasQuirk = legacy.m_hasQuirk;
    length.m_isFloat = legacy.m_isFloat;
    if (legacy.m_type == LegacyLengthType::Undefined) length.m_type = WebCore::LengthType::Undefined;
    return length;
}

float PerspectiveValue(const LegacyLength& length) {
    switch (length.m_type) {
    case LegacyLengthType::Fixed:
        return LengthValue(length);
    case LegacyLengthType::Percent:
        return static_cast<float>(1.0f * LengthValue(length) / 100.0f);
    case LegacyLengthType::FillAvailable:
    case LegacyLengthType::Auto:
        return 1.0f;
    case LegacyLengthType::Calculated:
        throw std::invalid_argument("calculated WebCore length");
    default:
        return 0.0f;
    }
}

constexpr std::uint32_t PerspectiveOperationType = 19;

struct OperationVtable {
    void (APS5_VABI* completeDestructor)(WebCore::PerspectiveTransformOperation*);
    void (APS5_VABI* deletingDestructor)(WebCore::PerspectiveTransformOperation*);
    WebCore::LegacyTransformOperation** (APS5_VABI* clone)(WebCore::LegacyTransformOperation**, const WebCore::PerspectiveTransformOperation*);
    bool (APS5_VABI* equals)(const WebCore::PerspectiveTransformOperation*, const WebCore::LegacyTransformOperation&);
    bool (APS5_VABI* isIdentity)(const WebCore::PerspectiveTransformOperation*);
    bool (APS5_VABI* apply)(const WebCore::PerspectiveTransformOperation*, WebCore::TransformationMatrix&, const WebCore::FloatSize&);
    int (APS5_VABI* blend)();
    bool (APS5_VABI* isAffectedByTransformOrigin)(const WebCore::PerspectiveTransformOperation*);
    bool (APS5_VABI* isRepresentableIn2D)(const WebCore::PerspectiveTransformOperation*);
    void (APS5_VABI* dump)(const WebCore::PerspectiveTransformOperation*, NKWebKit::WtfAbi::TextStream&);
};

struct OperationVtableStorage {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    OperationVtable dispatch;
};

const OperationVtableStorage PerspectiveVtable = {
    0,
    nullptr,
    {
        &_ZN7WebCore29PerspectiveTransformOperationD1Ev,
        &_ZN7WebCore29PerspectiveTransformOperationD0Ev,
        &_ZNK7WebCore29PerspectiveTransformOperation5cloneEv,
        &_ZNK7WebCore29PerspectiveTransformOperationeqERKNS_18TransformOperationE,
        &_ZNK7WebCore29PerspectiveTransformOperation10isIdentityEv,
        &_ZNK7WebCore29PerspectiveTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE,
        &_ZN7WebCore29PerspectiveTransformOperation5blendEPKNS_18TransformOperationEdb,
        &_ZNK7WebCore29PerspectiveTransformOperation27isAffectedByTransformOriginEv,
        &_ZNK7WebCore29PerspectiveTransformOperation19isRepresentableIn2DEv,
        &_ZNK7WebCore29PerspectiveTransformOperation4dumpERN3WTF10TextStreamE,
    },
};

void ConstructHost(WebCore::PerspectiveTransformOperation* self, const LegacyLength& length) {
    std::memset(self, 0, sizeof(*self));
    self->m_base.m_vptr = const_cast<OperationVtable*>(&PerspectiveVtable.dispatch);
    self->m_base.m_refCount = 1;
    self->m_base.m_type = PerspectiveOperationType;
    self->m_p = length;
}

WebCore::PerspectiveTransformOperation* Allocate(const LegacyLength& length) {
    if (length.m_type == LegacyLengthType::Calculated) throw std::invalid_argument("calculated WebCore length");
    auto* operation = static_cast<WebCore::PerspectiveTransformOperation*>(_ZN3WTF10fastMallocEm(sizeof(WebCore::PerspectiveTransformOperation)));
    ConstructHost(operation, length);
    return operation;
}

void Destroy(WebCore::PerspectiveTransformOperation* self) {
    if (!self) throw std::invalid_argument("WebCore::PerspectiveTransformOperation: null this");
    const auto local = ReadGuestValue(self, __func__);
    if (local.m_p.m_type == LegacyLengthType::Calculated) throw std::invalid_argument("calculated WebCore length");
}

}  // namespace

extern "C" {

WebCore::PerspectiveTransformOperation** APS5_VABI _ZN7WebCore29PerspectiveTransformOperation6createERKNS_6LengthE(
    WebCore::PerspectiveTransformOperation** result, const LegacyLength* p) {
    if (!result) throw std::invalid_argument("WebCore::PerspectiveTransformOperation::create: null result");
    if (!p) throw std::invalid_argument("WebCore::PerspectiveTransformOperation: null length");
    const LegacyLength length = ReadGuestValue(p, __func__);
    if (length.m_type == LegacyLengthType::Calculated) throw std::invalid_argument("calculated WebCore length");
    WebCore::PerspectiveTransformOperation* previous = nullptr;
    const bool canRestore = TrySnapshotGuestValue(result, previous);
    RequireWritableGuestValue(result, __func__);
    WebCore::PerspectiveTransformOperation* created = Allocate(length);
    FastMallocGuard createdGuard{created};
    if (!TryPublishGuestValue(result, created, previous, canRestore))
        throw std::invalid_argument(std::string(__func__) + ": unwritable guest value");
    createdGuard.ptr = nullptr;
    return result;
}

void APS5_VABI _ZN7WebCore29PerspectiveTransformOperationC1ERKNS_6LengthE(WebCore::PerspectiveTransformOperation* self,
                                                                        const LegacyLength* p) {
    if (!self) throw std::invalid_argument("WebCore::PerspectiveTransformOperation: null this");
    if (!p) throw std::invalid_argument("WebCore::PerspectiveTransformOperation: null length");
    const LegacyLength length = ReadGuestValue(p, __func__);
    if (length.m_type == LegacyLengthType::Calculated) throw std::invalid_argument("calculated WebCore length");
    WebCore::PerspectiveTransformOperation previous{};
    const bool canRestore = TrySnapshotGuestValue(self, previous);
    RequireWritableGuestValue(self, __func__);
    WebCore::PerspectiveTransformOperation constructed{};
    ConstructHost(&constructed, length);
    if (!TryPublishGuestValue(self, constructed, previous, canRestore))
        throw std::invalid_argument(std::string(__func__) + ": unwritable guest value");
}

void APS5_VABI _ZN7WebCore29PerspectiveTransformOperationC2ERKNS_6LengthE(WebCore::PerspectiveTransformOperation* self,
                                                                        const LegacyLength* p) {
    _ZN7WebCore29PerspectiveTransformOperationC1ERKNS_6LengthE(self, p);
}

void APS5_VABI _ZN7WebCore29PerspectiveTransformOperationD1Ev(WebCore::PerspectiveTransformOperation* self) {
    Destroy(self);
}

void APS5_VABI _ZN7WebCore29PerspectiveTransformOperationD2Ev(WebCore::PerspectiveTransformOperation* self) {
    Destroy(self);
}

void APS5_VABI _ZN7WebCore29PerspectiveTransformOperationD0Ev(WebCore::PerspectiveTransformOperation* self) {
    Destroy(self);
    _ZN3WTF8fastFreeEPv(self);
}

WebCore::LegacyTransformOperation** APS5_VABI _ZNK7WebCore29PerspectiveTransformOperation5cloneEv(
    WebCore::LegacyTransformOperation** result, const WebCore::PerspectiveTransformOperation* self) {
    if (!result) throw std::invalid_argument("WebCore::PerspectiveTransformOperation::clone: null result");
    if (!self) throw std::invalid_argument("WebCore::PerspectiveTransformOperation::clone: null this");
    const auto local = ReadGuestValue(self, __func__);
    if (local.m_p.m_type == LegacyLengthType::Calculated) throw std::invalid_argument("calculated WebCore length");
    WebCore::LegacyTransformOperation* previous = nullptr;
    const bool canRestore = TrySnapshotGuestValue(result, previous);
    RequireWritableGuestValue(result, __func__);
    WebCore::PerspectiveTransformOperation* copy = Allocate(local.m_p);
    FastMallocGuard copyGuard{copy};
    WebCore::LegacyTransformOperation* value = &copy->m_base;
    if (!TryPublishGuestValue(result, value, previous, canRestore))
        throw std::invalid_argument(std::string(__func__) + ": unwritable guest value");
    copyGuard.ptr = nullptr;
    return result;
}

bool APS5_VABI _ZNK7WebCore29PerspectiveTransformOperation10isIdentityEv(const WebCore::PerspectiveTransformOperation* self) {
    if (!self) throw std::invalid_argument("WebCore::PerspectiveTransformOperation::isIdentity: null this");
    const auto local = ReadGuestValue(self, __func__);
    return !PerspectiveValue(local.m_p);
}

bool APS5_VABI _ZNK7WebCore29PerspectiveTransformOperation27isAffectedByTransformOriginEv(
    const WebCore::PerspectiveTransformOperation* self) {
    return !_ZNK7WebCore29PerspectiveTransformOperation10isIdentityEv(self);
}

bool APS5_VABI _ZNK7WebCore29PerspectiveTransformOperation19isRepresentableIn2DEv(const WebCore::PerspectiveTransformOperation*) {
    return false;
}

WebCore::LegacyLength* APS5_VABI _ZNK7WebCore29PerspectiveTransformOperation11perspectiveEv(
    WebCore::LegacyLength* result, const WebCore::PerspectiveTransformOperation* self) {
    if (!self) throw std::invalid_argument("WebCore::PerspectiveTransformOperation::perspective: null this");
    const auto local = ReadGuestValue(self, __func__);
    if (local.m_p.m_type == LegacyLengthType::Calculated) NotImplemented_nid_no_patch(__func__);
    if (!result) throw std::invalid_argument("WebCore::PerspectiveTransformOperation::perspective: null result");
    WebCore::LegacyLength previous{};
    const bool canRestore = TrySnapshotGuestValue(result, previous);
    RequireWritableGuestValue(result, __func__);
    if (!TryPublishGuestValue(result, local.m_p, previous, canRestore))
        throw std::invalid_argument(std::string(__func__) + ": unwritable guest value");
    return result;
}

bool APS5_VABI _ZNK7WebCore29PerspectiveTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE(
    const WebCore::PerspectiveTransformOperation* self, WebCore::TransformationMatrix& transform, const WebCore::FloatSize& size) {
    (void)size;
    if (!self) throw std::invalid_argument("WebCore::PerspectiveTransformOperation::apply: null this");
    const auto local = ReadGuestValue(self, __func__);
    const float perspective = PerspectiveValue(local.m_p);
    WebCore::TransformationMatrix localTransform = ReadGuestValue(&transform, __func__);
    const WebCore::TransformationMatrix previousTransform = localTransform;
    RequireWritableGuestValue(&transform, __func__);
    _ZN7WebCore20TransformationMatrix16applyPerspectiveEd(&localTransform, perspective);
    if (!TryPublishGuestValue(&transform, localTransform, previousTransform, true))
        throw std::invalid_argument(std::string(__func__) + ": unwritable guest value");
    return false;
}

bool APS5_VABI _ZNK7WebCore29PerspectiveTransformOperationeqERKNS_18TransformOperationE(
    const WebCore::PerspectiveTransformOperation* self, const WebCore::LegacyTransformOperation& other) {
    if (!self) throw std::invalid_argument("WebCore::PerspectiveTransformOperation::operator==: null this");
    const auto local = ReadGuestValue(self, __func__);
    const auto otherBase = ReadGuestValue(&other, __func__);
    if (otherBase.m_type != local.m_base.m_type) return false;
    const auto otherPerspective = ReadGuestValue(reinterpret_cast<const WebCore::PerspectiveTransformOperation*>(&other), __func__);
    const LegacyLength& left = local.m_p;
    const LegacyLength& right = otherPerspective.m_p;
    if (left.m_type != right.m_type || left.m_hasQuirk != right.m_hasQuirk) return false;
    if (left.m_type == LegacyLengthType::Undefined) return true;
    if (left.m_type == LegacyLengthType::Calculated) NotImplemented_nid_no_patch(__func__);
    return LengthValue(left) == LengthValue(right);
}

void APS5_VABI _ZNK7WebCore29PerspectiveTransformOperation4dumpERN3WTF10TextStreamE(
    const WebCore::PerspectiveTransformOperation* self, NKWebKit::WtfAbi::TextStream& stream) {
    if (!self) throw std::invalid_argument("WebCore::PerspectiveTransformOperation::dump: null this");
    const auto local = ReadGuestValue(self, __func__);
    if (local.m_p.m_type == LegacyLengthType::Calculated) NotImplemented_nid_no_patch(__func__);
    RequireWritableGuestBytes(&stream, sizeof(NKWebKit::WtfAbi::TextStream), __func__);
    RequireWritableGuestBytes(&stream, NKWebKit::WtfAbi::StreamSize(stream), __func__);
    NKWebKit::Lengths::Write(stream, "perspective(");
    NKWebKit::Lengths::DumpLength(stream, NKWebKit::Lengths::Owned(ToLength(local.m_p)));
    NKWebKit::Lengths::Write(stream, ")");
}

}
