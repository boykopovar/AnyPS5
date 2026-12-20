// Derived from WebKit-300/Source/WebCore/platform/graphics/transforms/IdentityTransformOperation.h in https://www.playstation.com/content/dam/global_pdc/en-us/external-resources/oss/PS5/webkit/WebKit-300.zip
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
// Derived from WebKit-300/Source/WebCore/platform/graphics/transforms/TransformOperation.h in https://www.playstation.com/content/dam/global_pdc/en-us/external-resources/oss/PS5/webkit/WebKit-300.zip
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
// Derived from WebKit-300/Source/WebCore/platform/graphics/transforms/TransformOperation.cpp in https://www.playstation.com/content/dam/global_pdc/en-us/external-resources/oss/PS5/webkit/WebKit-300.zip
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
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/LegacyTransformOperationExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/TransformOperationGuest.hpp"

#include <cstddef>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace {

using NKWebKit::WtfAbi::TextStream;
using namespace NKWebKit::TransformOperationGuest;
using Identity = WebCore::IdentityTransformOperation;
using Base = WebCore::LegacyTransformOperation;

static_assert(std::is_trivially_copyable_v<Identity>);

template<typename T>
T* Checked(T* self, const char* operation) {
    if (!self) throw std::invalid_argument(std::string("WebCore::IdentityTransformOperation::") + operation + ": null this");
    return self;
}

bool APS5_VABI IsAffectedByTransformOrigin(const Identity*) {
    return false;
}

bool APS5_VABI IsRepresentableIn2D(const Identity*) {
    return true;
}

struct IdentityVtable {
    void (APS5_VABI* completeDestructor)(Identity*);
    void (APS5_VABI* deletingDestructor)(Identity*);
    Base** (APS5_VABI* clone)(Base**, const Identity*);
    bool (APS5_VABI* equal)(const Identity*, const Base&);
    bool (APS5_VABI* isIdentity)(const Identity*);
    bool (APS5_VABI* apply)(const Identity*, WebCore::TransformationMatrix&, const WebCore::FloatSize&);
    Base** (APS5_VABI* blend)(Base**, Identity*, const Base*, double, bool);
    bool (APS5_VABI* isAffectedByTransformOrigin)(const Identity*);
    bool (APS5_VABI* isRepresentableIn2D)(const Identity*);
    void (APS5_VABI* dump)(const Identity*, TextStream&);
};

struct IdentityVtableStorage {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    IdentityVtable dispatch;
};

const IdentityVtableStorage IdentityVtableInstance = {
    0,
    nullptr,
    {
        &_ZN7WebCore26IdentityTransformOperationD1Ev,
        &_ZN7WebCore26IdentityTransformOperationD0Ev,
        &_ZNK7WebCore26IdentityTransformOperation5cloneEv,
        &_ZNK7WebCore26IdentityTransformOperationeqERKNS_18TransformOperationE,
        &_ZNK7WebCore26IdentityTransformOperation10isIdentityEv,
        &_ZNK7WebCore26IdentityTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE,
        &_ZN7WebCore26IdentityTransformOperation5blendEPKNS_18TransformOperationEdb,
        &IsAffectedByTransformOrigin,
        &IsRepresentableIn2D,
        &_ZNK7WebCore26IdentityTransformOperation4dumpERN3WTF10TextStreamE,
    },
};

}  // namespace

extern "C" {

Identity** APS5_VABI _ZN7WebCore26IdentityTransformOperation6createEv(Identity** result) {
    RequireWritableGuestValue(result, __func__);
    FastMallocGuard alloc{_ZN3WTF10fastMallocEm(sizeof(Identity))};
    auto* object = static_cast<Identity*>(alloc.ptr);
    _ZN7WebCore26IdentityTransformOperationC1Ev(object);
    StoreLegacyRef(result, object, __func__);
    alloc.ptr = nullptr;
    return result;
}

void APS5_VABI _ZN7WebCore26IdentityTransformOperationC1Ev(Identity* self) {
    Checked(self, "IdentityTransformOperation");
    const auto previous = ReadGuestValue(self, __func__);
    RequireWritableGuestValue(self, __func__);
    Identity constructed{};
    constructed.m_vptr = const_cast<IdentityVtable*>(&IdentityVtableInstance.dispatch);
    constructed.m_refCount = 1;
    constructed.m_type = static_cast<std::uint32_t>(WebCore::LegacyTransformOperationType::Identity);
    if (!TryPublishGuestValue(self, constructed, previous))
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
}

void APS5_VABI _ZN7WebCore26IdentityTransformOperationC2Ev(Identity* self) {
    _ZN7WebCore26IdentityTransformOperationC1Ev(self);
}

void APS5_VABI _ZN7WebCore26IdentityTransformOperationD2Ev(Identity*) {
}

void APS5_VABI _ZN7WebCore26IdentityTransformOperationD1Ev(Identity* self) {
    _ZN7WebCore26IdentityTransformOperationD2Ev(self);
}

void APS5_VABI _ZN7WebCore26IdentityTransformOperationD0Ev(Identity* self) {
    _ZN7WebCore26IdentityTransformOperationD1Ev(self);
    _ZN3WTF8fastFreeEPv(self);
}

Base** APS5_VABI _ZNK7WebCore26IdentityTransformOperation5cloneEv(Base** result, const Identity*) {
    return _ZN7WebCore26IdentityTransformOperation6createEv(result);
}

bool APS5_VABI _ZNK7WebCore26IdentityTransformOperation10isIdentityEv(const Identity*) {
    return true;
}

bool APS5_VABI _ZNK7WebCore26IdentityTransformOperationeqERKNS_18TransformOperationE(const Identity* self, const Base& other) {
    const auto local = ReadGuestValue(Checked(self, "operator=="), __func__);
    const auto otherBase = ReadGuestValue(&other, __func__);
    return local.m_type == otherBase.m_type;
}

bool APS5_VABI _ZNK7WebCore26IdentityTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE(const Identity*, WebCore::TransformationMatrix&, const WebCore::FloatSize&) {
    return false;
}

Base** APS5_VABI _ZN7WebCore26IdentityTransformOperation5blendEPKNS_18TransformOperationEdb(Base** result, Identity* self, const Base*, double, bool) {
    return RefLegacySelf(result, Checked(self, "blend"), __func__);
}

void APS5_VABI _ZNK7WebCore26IdentityTransformOperation4dumpERN3WTF10TextStreamE(const Identity* self, TextStream& stream) {
    const auto local = ReadGuestValue(Checked(self, "dump"), __func__);
    RequireWritableGuestBytes(&stream, sizeof(TextStream), __func__);
    DumpOperationType(stream, static_cast<WebCore::LegacyTransformOperationType>(local.m_type));
}

}
