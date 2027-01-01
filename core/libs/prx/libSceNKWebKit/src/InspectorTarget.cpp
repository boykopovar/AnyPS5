// Derived from Source/JavaScriptCore/inspector/InspectorTarget.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2019 Microsoft Corporation. All rights reserved.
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
 *     * Neither the name of Microsoft Corporation nor the names of its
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

// Derived from Source/JavaScriptCore/inspector/InspectorTarget.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2018 Apple Inc. All rights reserved.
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

// Derived from Source/WTF/wtf/Function.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2016-2019 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/include/InspectorTargetExports.hpp"

#include "prx/libSceNKWebKit/include/InventoryExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace {

using NKWebKit::InspectorAbi::InspectorTarget;
using NKWebKit::InspectorAbi::InspectorTargetVtable;
using NKWebKit::WtfAbi::VoidCallableWrapper;
using NKWebKit::WtfAbi::VoidFunction;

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

template<typename T>
void WriteGuest(T* destination, const T& value, const char* caller) {
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value)))
        GuestFault_nid_no_patch(caller);
}

template<typename T>
T* RequireTarget(T* self) {
    if (!self) throw std::invalid_argument("null Inspector::InspectorTarget");
    return self;
}

const NKWebKit::WtfAbi::VoidCallableWrapperVtable* VtableOf(const VoidCallableWrapper* wrapper, const char* caller) {
    const auto* const vtable = ReadGuest(&wrapper->vtable, caller);
    if (!vtable) throw std::invalid_argument("Inspector::InspectorTarget: WTF::Function wrapper without vtable");
    return vtable;
}

void SetCallback(VoidFunction* function, VoidCallableWrapper* wrapper, const char* caller) {
    VoidCallableWrapper* const previous = ReadGuest(&function->callableWrapper, caller);
    WriteGuest(&function->callableWrapper, wrapper, caller);
    if (previous) {
        const auto* const vtable = VtableOf(previous, caller);
        const auto deletingDestructor = ReadGuest(&vtable->deletingDestructor, caller);
        if (!deletingDestructor) GuestFault_nid_no_patch(caller);
        deletingDestructor(previous);
    }
}

template<typename TSlot, typename TFunction>
TSlot Slot(TFunction function) {
    return reinterpret_cast<TSlot>(reinterpret_cast<void*>(function));
}

template<typename TSlot>
TSlot PureVirtual() {
    return Slot<TSlot>(&__cxa_pure_virtual_nid_postfix);
}

const struct {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    InspectorTargetVtable dispatch;
} TargetVtable = {0, nullptr, {
    &_ZN9Inspector15InspectorTargetD1Ev,
    &_ZN9Inspector15InspectorTargetD0Ev,
    PureVirtual<decltype(InspectorTargetVtable::identifier)>(),
    PureVirtual<decltype(InspectorTargetVtable::type)>(),
    Slot<decltype(InspectorTargetVtable::isProvisional)>(&_ZNK9Inspector15InspectorTarget13isProvisionalEv),
    PureVirtual<decltype(InspectorTargetVtable::connect)>(),
    PureVirtual<decltype(InspectorTargetVtable::disconnect)>(),
    PureVirtual<decltype(InspectorTargetVtable::sendMessageToTargetBackend)>()}};

}  // namespace

extern "C" {

void APS5_VABI _ZN9Inspector15InspectorTargetC2Ev(InspectorTarget* self) {
    RequireTarget(self);
    const InspectorTargetVtable* const vtable = &TargetVtable.dispatch;
    VoidCallableWrapper* const nullWrapper = nullptr;
    const bool notPaused = false;
    WriteGuest(&self->vtable, vtable, __func__);
    WriteGuest(&self->resumeCallback.callableWrapper, nullWrapper, __func__);
    WriteGuest(&self->isPaused, notPaused, __func__);
}

void APS5_VABI _ZN9Inspector15InspectorTargetD2Ev(InspectorTarget* self) {
    RequireTarget(self);
    const InspectorTargetVtable* const vtable = &TargetVtable.dispatch;
    WriteGuest(&self->vtable, vtable, __func__);
    SetCallback(&self->resumeCallback, nullptr, __func__);
}

void APS5_VABI _ZN9Inspector15InspectorTargetD1Ev(InspectorTarget* self) {
    _ZN9Inspector15InspectorTargetD2Ev(self);
}

void APS5_VABI _ZN9Inspector15InspectorTargetD0Ev(InspectorTarget*) {
    GuestFault_nid_no_patch(__func__);
}

bool APS5_VABI _ZNK9Inspector15InspectorTarget8isPausedEv(const InspectorTarget* self) {
    return ReadGuest(&RequireTarget(self)->isPaused, __func__);
}

void APS5_VABI _ZN9Inspector15InspectorTarget5pauseEv(InspectorTarget* self) {
    const bool paused = true;
    WriteGuest(&RequireTarget(self)->isPaused, paused, __func__);
}

void APS5_VABI _ZN9Inspector15InspectorTarget6resumeEv(InspectorTarget* self) {
    RequireTarget(self);
    const bool notPaused = false;
    WriteGuest(&self->isPaused, notPaused, __func__);
    VoidCallableWrapper* const callback = ReadGuest(&self->resumeCallback.callableWrapper, __func__);
    if (!callback) return;
    const auto* const vtable = VtableOf(callback, __func__);
    const auto call = ReadGuest(&vtable->call, __func__);
    if (!call) GuestFault_nid_no_patch(__func__);
    call(callback);
    SetCallback(&self->resumeCallback, nullptr, __func__);
}

void APS5_VABI _ZN9Inspector15InspectorTarget17setResumeCallbackEON3WTF8FunctionIFvvEEE(InspectorTarget* self, VoidFunction& callback) {
    RequireTarget(self);
    VoidCallableWrapper* const next = ReadGuest(&callback.callableWrapper, __func__);
    VoidCallableWrapper* const nullWrapper = nullptr;
    WriteGuest(&callback.callableWrapper, nullWrapper, __func__);
    SetCallback(&self->resumeCallback, next, __func__);
}

}
