/*
 * Copyright (C) 2013-2021 Apple Inc. All rights reserved.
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

 *
 * Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/MediaSample.h
 */

/*
 * Copyright (C) 2003-2023 Apple Inc.  All rights reserved.§
 * Copyright (C) 2014 Google Inc.  All rights reserved.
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

 *
 * Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/FloatSize.cpp
 */

#include "prx/libSceNKWebKit/include/JsonExports.hpp"
#include "prx/libSceNKWebKit/include/MediaExports.hpp"
#include "prx/libSceNKWebKit/include/WtfObjectDumpExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramBuiltBefore.hpp"
#include "prx/libSceNKWebKit/src/ProgramFloatTypes.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"
#include "prx/libc/include/General.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>

namespace {

using NKWebKit::JsonAbi::MakeString;
using NKWebKit::JsonAbi::Object;
using NKWebKit::JsonAbi::SetValue;

enum SampleFlag : std::uint32_t {
    IsSync = 1u << 0,
    IsNonDisplaying = 1u << 1,
    HasAlpha = 1u << 2,
};

std::size_t FlagsSlot() {
    if (NKWebKit::ProgramBuiltBefore(0x03000000)) return 17;
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616 ? 13 : 15;
}

template<typename Result>
Result CallSample(const void* self, std::size_t slot) {
    std::uintptr_t table{};
    if (!GuestCopyIn_nid_no_patch(&table, self, sizeof(table)) || !table)
        throw std::invalid_argument("WebCore::MediaSample requires a vtable");

    const auto offset = slot * sizeof(void*);
    if (table > std::numeric_limits<std::uintptr_t>::max() - offset)
        throw std::invalid_argument("WebCore::MediaSample slot address overflow");
    std::uintptr_t address{};
    if (!GuestCopyIn_nid_no_patch(&address, reinterpret_cast<const void*>(table + offset), sizeof(address))
        || !address || !GuestExecutableAddress_nid_no_patch(address))
        throw std::invalid_argument("WebCore::MediaSample requires a callable method");

    using Method = Result (APS5_VABI*)(const void*);
    return reinterpret_cast<Method>(address)(self);
}

bool HasFlag(const void* self, SampleFlag flag) {
    return (CallSample<std::uint32_t>(self, FlagsSlot()) & flag) != 0;
}

void SetTime(Object& object, const char* key, const void* self, std::size_t slot) {
    const auto time = CallSample<WTF::MediaTime>(self, slot);
    SetValue(object, MakeString({key}), _ZNK3WTF9MediaTime12toJSONObjectEv(&time));
}

WebCore::FloatSize PresentationSize(const void* self) {
    if (WebCore::ProgramUsesFloats613())
        return static_cast<WebCore::FloatSize>(CallSample<WebCore::FloatSize613>(self, 8));
    const auto slot = NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616 ? 7 : 8;
    return CallSample<WebCore::FloatSize>(self, slot);
}

}  // namespace

extern "C" {

bool APS5_VABI _ZNK7WebCore11MediaSample6isSyncEv(const void* self) {
    return HasFlag(self, IsSync);
}

bool APS5_VABI _ZNK7WebCore11MediaSample15isNonDisplayingEv(const void* self) {
    return HasFlag(self, IsNonDisplaying);
}

bool APS5_VABI _ZNK7WebCore11MediaSample8hasAlphaEv(const void* self) {
    return HasFlag(self, HasAlpha);
}

NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore11MediaSample12toJSONStringEv(const void* self) {
    if (NKWebKit::ProgramBuiltBefore(0x03000000)) return {};

    auto object = _ZN3WTF8JSONImpl6Object6createEv();
    SetTime(*object, "pts", self, 2);
    SetTime(*object, "dts", self, 3);
    SetTime(*object, "duration", self, 4);
    const auto flags = CallSample<std::uint32_t>(self, FlagsSlot());
    SetValue(*object, MakeString({"flags"}), _ZN3WTF8JSONImpl5Value6createEi(static_cast<int>(flags)));

    const auto size = PresentationSize(self);
    auto dimensions = _ZN3WTF8JSONImpl6Object6createEv();
    SetValue(*dimensions, MakeString({"width"}), _ZN3WTF8JSONImpl5Value6createEd(size.m_width));
    SetValue(*dimensions, MakeString({"height"}), _ZN3WTF8JSONImpl5Value6createEd(size.m_height));
    SetValue(*object, MakeString({"presentationSize"}), std::move(dimensions));
    return NKWebKit::JsonAbi::ToJSONString(*object);
}

}
