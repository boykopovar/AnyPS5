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

#include <cstddef>
#include <stdexcept>
#include <utility>

namespace {

using NKWebKit::InspectorAbi::InspectorTarget;
using NKWebKit::InspectorAbi::InspectorTargetVtable;
using NKWebKit::WtfAbi::VoidCallableWrapper;
using NKWebKit::WtfAbi::VoidFunction;

template<typename T>
T& Checked(T* self) {
    if (!self) throw std::invalid_argument("null Inspector::InspectorTarget");
    return *self;
}

const NKWebKit::WtfAbi::VoidCallableWrapperVtable& VtableOf(const VoidCallableWrapper& wrapper) {
    if (!wrapper.vtable) throw std::invalid_argument("Inspector::InspectorTarget: WTF::Function wrapper without vtable");
    return *wrapper.vtable;
}

void SetCallback(VoidFunction& function, VoidCallableWrapper* wrapper) {
    if (VoidCallableWrapper* previous = std::exchange(function.callableWrapper, wrapper)) VtableOf(*previous).deletingDestructor(previous);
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
    InspectorTarget& target = Checked(self);
    target.vtable = &TargetVtable.dispatch;
    target.resumeCallback.callableWrapper = nullptr;
    target.isPaused = false;
}

void APS5_VABI _ZN9Inspector15InspectorTargetD2Ev(InspectorTarget* self) {
    InspectorTarget& target = Checked(self);
    target.vtable = &TargetVtable.dispatch;
    SetCallback(target.resumeCallback, nullptr);
}

void APS5_VABI _ZN9Inspector15InspectorTargetD1Ev(InspectorTarget* self) {
    _ZN9Inspector15InspectorTargetD2Ev(self);
}

void APS5_VABI _ZN9Inspector15InspectorTargetD0Ev(InspectorTarget*) {
    GuestFault_nid_no_patch(__func__);
}

bool APS5_VABI _ZNK9Inspector15InspectorTarget8isPausedEv(const InspectorTarget* self) {
    return Checked(self).isPaused;
}

void APS5_VABI _ZN9Inspector15InspectorTarget5pauseEv(InspectorTarget* self) {
    Checked(self).isPaused = true;
}

void APS5_VABI _ZN9Inspector15InspectorTarget6resumeEv(InspectorTarget* self) {
    InspectorTarget& target = Checked(self);
    target.isPaused = false;
    VoidCallableWrapper* callback = target.resumeCallback.callableWrapper;
    if (!callback) return;
    VtableOf(*callback).call(callback);
    SetCallback(target.resumeCallback, nullptr);
}

void APS5_VABI _ZN9Inspector15InspectorTarget17setResumeCallbackEON3WTF8FunctionIFvvEEE(InspectorTarget* self, VoidFunction& callback) {
    SetCallback(Checked(self).resumeCallback, std::exchange(callback.callableWrapper, nullptr));
}

}
