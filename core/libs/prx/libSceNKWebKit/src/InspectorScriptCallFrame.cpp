// Derived from Sony PS5 WebKit 11.x revision 80f77e94c6, Source/JavaScriptCore/inspector/ScriptCallFrame.cpp
/*
 * Copyright (C) 2014 Apple Inc. All rights reserved.
 * Copyright (c) 2010 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

// Derived from Sony PS5 WebKit 11.x revision 80f77e94c6, Source/JavaScriptCore/inspector/ScriptCallFrame.h
/*
 * Copyright (C) 2014 Apple Inc. All rights reserved.
 * Copyright (c) 2010 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/include/InspectorCallStackExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/JsonExports.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace {

using NKWebKit::InspectorAbi::ScriptCallFrame;
using NKWebKit::InspectorAbi::WithScriptCallFrameLayout;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

template<typename T>
T ReadGuest(const T* source, const char* caller) {
    T value{};
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        GuestFault_nid_no_patch(caller);
    return value;
}

void CopyGuestInBytes(void* destination, const void* source, std::size_t size, const char* caller) {
    if (!size) return;
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(destination, source, size))
        GuestFault_nid_no_patch(caller);
}

void RequireWritable(void* destination, std::size_t size, const char* caller) {
    const ErrnoGuard saved;
    const GuestArena::HostWrite guard(destination, size);
    if (!guard.Open() || !GuestWritable_nid_no_patch(destination, size))
        GuestFault_nid_no_patch(caller);
}

ScriptCallFrame& Checked(ScriptCallFrame* frame) {
    if (!frame) throw std::invalid_argument("null Inspector::ScriptCallFrame");
    return *frame;
}

const ScriptCallFrame& Checked(const ScriptCallFrame* frame) {
    if (!frame) throw std::invalid_argument("null Inspector::ScriptCallFrame");
    return *frame;
}

void Destroy(ScriptCallFrame* frame, const char* caller) {
    Checked(frame);
    WithScriptCallFrameLayout([frame, caller]<typename Frame>(std::type_identity<Frame>) {
        constexpr std::size_t frameFieldBytes = offsetof(Frame, column) + sizeof(unsigned);
        RequireWritable(frame, frameFieldBytes, caller);
        reinterpret_cast<Frame*>(frame)->~Frame();
    });
}

bool CopyConstruct(ScriptCallFrame* self, const ScriptCallFrame* other) {
    if (!self || !other) throw std::invalid_argument("null Inspector::ScriptCallFrame");
    return WithScriptCallFrameLayout([self, other]<typename Frame>(std::type_identity<Frame>) {
        constexpr std::size_t frameFieldBytes = offsetof(Frame, column) + sizeof(unsigned);
        alignas(Frame) unsigned char source[sizeof(Frame)];
        const ErrnoGuard saved;
        if (!GuestCopyIn_nid_no_patch(source, other, frameFieldBytes)) return false;
        alignas(Frame) unsigned char copy[sizeof(Frame)];
        auto* frame = ::new (static_cast<void*>(copy)) Frame(*reinterpret_cast<const Frame*>(source));
        if (GuestCopyOut_nid_no_patch(self, copy, frameFieldBytes)) return true;
        frame->~Frame();
        return false;
    });
}

bool Equal(const String& a, const String& b) {
    return _ZN3WTF5equalEPKNS_10StringImplES2_(a.impl, b.impl);
}

}

namespace NKWebKit::InspectorAbi {

bool IsNative(const String& scriptName) {
    static constexpr unsigned char nativeCode[] = "[native code]";
    return _ZN3WTF5equalEPKNS_10StringImplEPKhj(scriptName.impl, nativeCode, 13);
}

template<typename Frame>
bool FramesEqual(const Frame& a, const Frame& b) {
    if constexpr (std::is_same_v<Frame, ScriptCallFrame>) {
        if (!Equal(a.preRedirectURL, b.preRedirectURL)) return false;
    }
    return Equal(a.functionName, b.functionName)
        && Equal(a.scriptName, b.scriptName)
        && a.lineNumber == b.lineNumber
        && a.column == b.column;
}

template bool FramesEqual(const ScriptCallFrame610& a, const ScriptCallFrame610& b);
template bool FramesEqual(const ScriptCallFrame613& a, const ScriptCallFrame613& b);
template bool FramesEqual(const ScriptCallFrame& a, const ScriptCallFrame& b);

}

extern "C" {

void APS5_VABI _ZN9Inspector15ScriptCallFrameC1ERKS0_(ScriptCallFrame* self, const ScriptCallFrame* other) {
    if (!CopyConstruct(self, other))
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
}

void APS5_VABI _ZN9Inspector15ScriptCallFrameC2ERKS0_(ScriptCallFrame* self, const ScriptCallFrame* other) {
    if (!CopyConstruct(self, other))
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
}

void APS5_VABI _ZN9Inspector15ScriptCallFrameD1Ev(ScriptCallFrame* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN9Inspector15ScriptCallFrameD2Ev(ScriptCallFrame* self) {
    Destroy(self, __func__);
}

ScriptCallFrame& APS5_VABI _ZN9Inspector15ScriptCallFrameaSERKS0_(ScriptCallFrame* self, const ScriptCallFrame* other) {
    auto& frame = Checked(self);
    const auto& source = Checked(other);
    const char* const caller = __func__;
    WithScriptCallFrameLayout([&]<typename Frame>(std::type_identity<Frame>) {
        constexpr std::size_t frameFieldBytes = offsetof(Frame, column) + sizeof(unsigned);
        alignas(Frame) unsigned char sourceBytes[sizeof(Frame)]{};
        CopyGuestInBytes(sourceBytes, &source, frameFieldBytes, caller);
        RequireWritable(&frame, frameFieldBytes, caller);
        reinterpret_cast<Frame&>(frame) = *reinterpret_cast<const Frame*>(sourceBytes);
    });
    return frame;
}

NKWebKit::JsonAbi::Ref<NKWebKit::JsonAbi::Object> APS5_VABI _ZNK9Inspector15ScriptCallFrame20buildInspectorObjectEv(const ScriptCallFrame* self) {
    const auto& checked = Checked(self);
    const char* const caller = __func__;
    auto object = _ZN3WTF8JSONImpl6Object6createEv();
    const auto set = [&object](std::string_view name, NKWebKit::JsonAbi::Ref<NKWebKit::JsonAbi::Value>&& value) {
        NKWebKit::JsonAbi::SetValue(*object, NKWebKit::JsonAbi::MakeString({name}), std::move(value));
    };
    WithScriptCallFrameLayout([&]<typename Frame>(std::type_identity<Frame>) {
        constexpr std::size_t frameFieldBytes = offsetof(Frame, column) + sizeof(unsigned);
        alignas(Frame) unsigned char frameBytes[sizeof(Frame)]{};
        CopyGuestInBytes(frameBytes, &checked, frameFieldBytes, caller);
        const auto& frame = *reinterpret_cast<const Frame*>(frameBytes);
        set("functionName", _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(frame.functionName));
        set("url", _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(frame.scriptName));
        set("scriptId", _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(NKWebKit::JsonAbi::MakeString({std::string_view(std::to_string(frame.sourceID))})));
        set("lineNumber", _ZN3WTF8JSONImpl5Value6createEi(static_cast<int>(frame.lineNumber)));
        set("columnNumber", _ZN3WTF8JSONImpl5Value6createEi(static_cast<int>(frame.column)));
    });
    return object;
}

bool APS5_VABI _ZNK9Inspector15ScriptCallFrame7isEqualERKS0_(const ScriptCallFrame* self, const ScriptCallFrame& other) {
    const auto& frame = Checked(self);
    const char* const caller = __func__;
    return WithScriptCallFrameLayout([&]<typename Frame>(std::type_identity<Frame>) {
        constexpr std::size_t frameFieldBytes = offsetof(Frame, column) + sizeof(unsigned);
        alignas(Frame) unsigned char leftBytes[sizeof(Frame)]{};
        alignas(Frame) unsigned char rightBytes[sizeof(Frame)]{};
        CopyGuestInBytes(leftBytes, &frame, frameFieldBytes, caller);
        CopyGuestInBytes(rightBytes, &other, frameFieldBytes, caller);
        return NKWebKit::InspectorAbi::FramesEqual(*reinterpret_cast<const Frame*>(leftBytes), *reinterpret_cast<const Frame*>(rightBytes));
    });
}

bool APS5_VABI _ZNK9Inspector15ScriptCallFrame8isNativeEv(const ScriptCallFrame* self) {
    StringImpl* const impl = ReadGuest(&Checked(self).scriptName.impl, __func__);
    static constexpr unsigned char nativeCode[] = "[native code]";
    return _ZN3WTF5equalEPKNS_10StringImplEPKhj(impl, nativeCode, 13);
}

}
