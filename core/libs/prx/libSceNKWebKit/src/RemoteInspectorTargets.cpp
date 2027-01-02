// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/remote/RemoteControllableTarget.cpp
/*
 * Copyright (C) 2015 Apple Inc. All rights reserved.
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

// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/remote/RemoteAutomationTarget.cpp
/*
 * Copyright (C) 2015, 2016 Apple Inc. All rights reserved.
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

// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/remote/RemoteInspectionTarget.cpp
/*
 * Copyright (C) 2013, 2015 Apple Inc. All Rights Reserved.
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

#include "prx/libSceNKWebKit/include/RemoteInspectorExports.hpp"

#include "prx/libSceNKWebKit/include/InventoryExports.hpp"
#include "prx/libSceNKWebKit/include/NoOpExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <cstddef>
#include <stdexcept>
#include <utility>

namespace NKWebKit::InspectorAbi {

namespace {

enum Inspectable : std::uint8_t { Yes, No };

bool HasInspectable() { return ProgramWebKitVersion() == WebKitVersion::V616; }

void CopyInspection(RemoteInspectionTarget& target, const RemoteInspectionTarget& source) {
    target.inspection = source.inspection;
    if (HasInspectable()) static_cast<RemoteInspectionTarget616&>(target).presentingApplication = static_cast<const RemoteInspectionTarget616&>(source).presentingApplication;
}

}  // namespace

bool AllowsInspection(const RemoteInspectionTarget& target) {
    return HasInspectable() ? target.inspection == Inspectable::Yes : target.inspection != 0;
}

}  // namespace NKWebKit::InspectorAbi

namespace {

using NKWebKit::InspectorAbi::AllowsInspection;
using NKWebKit::InspectorAbi::CopyInspection;
using NKWebKit::InspectorAbi::HasInspectable;
using NKWebKit::InspectorAbi::Inspectable;
using NKWebKit::InspectorAbi::RemoteAutomationTarget;
using NKWebKit::InspectorAbi::RemoteAutomationTargetVtable;
using NKWebKit::InspectorAbi::RemoteControllableTarget;
using NKWebKit::InspectorAbi::RemoteControllableTargetVtable;
using NKWebKit::InspectorAbi::RemoteInspectionTarget;
using NKWebKit::InspectorAbi::RemoteInspectionTarget616;
using NKWebKit::InspectorAbi::RemoteInspectionTargetVtable;
using NKWebKit::InspectorAbi::RemoteInspectorSingleton;
using NKWebKit::WtfAbi::String;

template<typename T>
T& Checked(T* target) {
    if (!target) throw std::invalid_argument("null Inspector remote target");
    return *target;
}

RemoteControllableTarget* Base(RemoteAutomationTarget* target) {
    return reinterpret_cast<RemoteControllableTarget*>(target);
}

RemoteControllableTarget* Base(RemoteInspectionTarget* target) {
    return reinterpret_cast<RemoteControllableTarget*>(target);
}

template<typename TSlot, typename TFunction>
TSlot Slot(TFunction function) {
    return reinterpret_cast<TSlot>(reinterpret_cast<void*>(function));
}

template<typename TSlot>
TSlot PureVirtual() {
    return Slot<TSlot>(&__cxa_pure_virtual_nid_postfix);
}

template<typename TVtable>
struct VtableStorage {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    TVtable dispatch;
};

bool APS5_VABI IsNotPaired(const RemoteControllableTarget* self) {
    return !reinterpret_cast<const RemoteAutomationTarget&>(Checked(self)).isPaired;
}

void APS5_VABI DeleteInspectionTarget(RemoteControllableTarget*) {
    GuestFault_nid_no_patch(__func__);
}

void APS5_VABI PauseWaitingForAutomaticInspection(RemoteControllableTarget* self) {
    if (_ZN9Inspector15RemoteInspector29waitingForAutomaticInspectionEj(&RemoteInspectorSingleton(), Checked(self).identifier)) NotImplemented_nid_no_patch(__func__);
}

using Controllable = RemoteControllableTargetVtable;
using Automation = RemoteAutomationTargetVtable;
using Inspection = RemoteInspectionTargetVtable;

const VtableStorage<Controllable> ControllableVtable = {0, nullptr, {
    &_ZN9Inspector24RemoteControllableTargetD1Ev,
    &_ZN9Inspector24RemoteControllableTargetD0Ev,
    PureVirtual<decltype(Controllable::connect)>(),
    PureVirtual<decltype(Controllable::disconnect)>(),
    PureVirtual<decltype(Controllable::type)>(),
    PureVirtual<decltype(Controllable::remoteControlAllowed)>(),
    PureVirtual<decltype(Controllable::dispatchMessageFromRemote)>()}};

const VtableStorage<Automation> AutomationVtable = {0, nullptr, {
    {Slot<decltype(Controllable::completeDestructor)>(&_ZN9Inspector22RemoteAutomationTargetD1Ev),
     Slot<decltype(Controllable::deletingDestructor)>(&_ZN9Inspector22RemoteAutomationTargetD0Ev),
     PureVirtual<decltype(Controllable::connect)>(),
     PureVirtual<decltype(Controllable::disconnect)>(),
     Slot<decltype(Controllable::type)>(&_ZNK9Inspector22RemoteAutomationTarget4typeEv),
     &IsNotPaired,
     PureVirtual<decltype(Controllable::dispatchMessageFromRemote)>()},
    PureVirtual<decltype(Automation::name)>()}};

const VtableStorage<Inspection> InspectionVtable = {0, nullptr, {
    {Slot<decltype(Controllable::completeDestructor)>(&_ZN9Inspector22RemoteInspectionTargetD1Ev),
     &DeleteInspectionTarget,
     PureVirtual<decltype(Controllable::connect)>(),
     PureVirtual<decltype(Controllable::disconnect)>(),
     PureVirtual<decltype(Controllable::type)>(),
     Slot<decltype(Controllable::remoteControlAllowed)>(&_ZNK9Inspector22RemoteInspectionTarget20remoteControlAllowedEv),
     PureVirtual<decltype(Controllable::dispatchMessageFromRemote)>()},
    Slot<decltype(Inspection::name)>(&_ZNK9Inspector22RemoteInspectionTarget4nameEv),
    Slot<decltype(Inspection::url)>(&_ZNK9Inspector22RemoteInspectionTarget3urlEv),
    PureVirtual<decltype(Inspection::hasLocalDebugger)>(),
    Slot<decltype(Inspection::setIndicating)>(&_ZN9Inspector22RemoteInspectionTarget13setIndicatingEb),
    Slot<decltype(Inspection::automaticInspectionAllowed)>(&_ZNK9Inspector22RemoteInspectionTarget26automaticInspectionAllowedEv),
    &PauseWaitingForAutomaticInspection,
    Slot<decltype(Inspection::unpauseForInitializedInspector)>(&_ZN9Inspector22RemoteInspectionTarget30unpauseForInitializedInspectorEv)}};

}  // namespace

extern "C" {

void APS5_VABI _ZN9Inspector24RemoteControllableTargetC2Ev(RemoteControllableTarget* self) {
    RemoteControllableTarget& target = Checked(self);
    target.vtable = &ControllableVtable.dispatch;
    target.identifier = 0;
}

void APS5_VABI _ZN9Inspector24RemoteControllableTargetC2ERKS0_(RemoteControllableTarget* self, const RemoteControllableTarget* other) {
    const unsigned identifier = Checked(other).identifier;
    RemoteControllableTarget& target = Checked(self);
    target.vtable = &ControllableVtable.dispatch;
    target.identifier = identifier;
}

RemoteControllableTarget& APS5_VABI _ZN9Inspector24RemoteControllableTargetaSERKS0_(RemoteControllableTarget* self, const RemoteControllableTarget* other) {
    RemoteControllableTarget& target = Checked(self);
    target.identifier = Checked(other).identifier;
    return target;
}

void APS5_VABI _ZN9Inspector24RemoteControllableTargetD2Ev(RemoteControllableTarget* self) {
    Checked(self).vtable = &ControllableVtable.dispatch;
    _ZN9Inspector15RemoteInspector16unregisterTargetEPNS_24RemoteControllableTargetE(&RemoteInspectorSingleton(), self);
}

void APS5_VABI _ZN9Inspector24RemoteControllableTargetD1Ev(RemoteControllableTarget* self) {
    _ZN9Inspector24RemoteControllableTargetD2Ev(self);
}

void APS5_VABI _ZN9Inspector24RemoteControllableTargetD0Ev(RemoteControllableTarget*) {
    GuestFault_nid_no_patch(__func__);
}

void APS5_VABI _ZN9Inspector24RemoteControllableTarget4initEv(RemoteControllableTarget* self) {
    _ZN9Inspector15RemoteInspector14registerTargetEPNS_24RemoteControllableTargetE(&RemoteInspectorSingleton(), self);
}

void APS5_VABI _ZN9Inspector24RemoteControllableTarget6updateEv(RemoteControllableTarget* self) {
    _ZN9Inspector15RemoteInspector12updateTargetEPNS_24RemoteControllableTargetE(&RemoteInspectorSingleton(), self);
}

void APS5_VABI _ZN9Inspector22RemoteAutomationTargetC2Ev(RemoteAutomationTarget* self) {
    _ZN9Inspector24RemoteControllableTargetC2Ev(Base(self));
    self->vtable = &AutomationVtable.dispatch;
    self->isPaired = false;
    self->isPendingTermination = false;
}

void APS5_VABI _ZN9Inspector22RemoteAutomationTargetD2Ev(RemoteAutomationTarget* self) {
    _ZN9Inspector24RemoteControllableTargetD2Ev(Base(self));
}

void APS5_VABI _ZN9Inspector22RemoteAutomationTargetD1Ev(RemoteAutomationTarget* self) {
    _ZN9Inspector22RemoteAutomationTargetD2Ev(self);
}

void APS5_VABI _ZN9Inspector22RemoteAutomationTargetD0Ev(RemoteAutomationTarget*) {
    GuestFault_nid_no_patch(__func__);
}

bool APS5_VABI _ZNK9Inspector22RemoteAutomationTarget8isPairedEv(const RemoteAutomationTarget* self) {
    return Checked(self).isPaired;
}

void APS5_VABI _ZN9Inspector22RemoteAutomationTarget11setIsPairedEb(RemoteAutomationTarget* self, bool paired) {
    if (std::exchange(Checked(self).isPaired, paired) != paired) _ZN9Inspector24RemoteControllableTarget6updateEv(Base(self));
}

void APS5_VABI _ZN9Inspector22RemoteInspectionTargetC2Ev(RemoteInspectionTarget* self) {
    _ZN9Inspector24RemoteControllableTargetC2Ev(Base(self));
    self->vtable = &InspectionVtable.dispatch;
    self->inspection = HasInspectable() ? Inspectable::No : 0;
    if (HasInspectable()) static_cast<RemoteInspectionTarget616*>(self)->presentingApplication.hasValue = false;
}

void APS5_VABI _ZN9Inspector22RemoteInspectionTargetC2ERKS0_(RemoteInspectionTarget* self, const RemoteInspectionTarget* other) {
    const RemoteInspectionTarget& source = Checked(other);
    RemoteInspectionTarget& target = Checked(self);
    target.identifier = source.identifier;
    CopyInspection(target, source);
    target.vtable = &InspectionVtable.dispatch;
}

RemoteInspectionTarget& APS5_VABI _ZN9Inspector22RemoteInspectionTargetaSERKS0_(RemoteInspectionTarget* self, const RemoteInspectionTarget* other) {
    RemoteInspectionTarget& target = Checked(self);
    const RemoteInspectionTarget& source = Checked(other);
    target.identifier = source.identifier;
    CopyInspection(target, source);
    return target;
}

void APS5_VABI _ZN9Inspector22RemoteInspectionTargetD1Ev(RemoteInspectionTarget* self) {
    _ZN9Inspector24RemoteControllableTargetD2Ev(Base(self));
}

String APS5_VABI _ZNK9Inspector22RemoteInspectionTarget4nameEv(const RemoteInspectionTarget*) {
    return String();
}

String APS5_VABI _ZNK9Inspector22RemoteInspectionTarget3urlEv(const RemoteInspectionTarget*) {
    return String();
}

bool APS5_VABI _ZNK9Inspector22RemoteInspectionTarget20remoteControlAllowedEv(const RemoteInspectionTarget* self) {
    const RemoteInspectionTarget& target = Checked(self);
    return AllowsInspection(target) || target.vtable->hasLocalDebugger(reinterpret_cast<const RemoteControllableTarget*>(self));
}

void APS5_VABI _ZN9Inspector22RemoteInspectionTarget30unpauseForInitializedInspectorEv(RemoteInspectionTarget* self) {
    _ZN9Inspector15RemoteInspector14setupCompletedEj(&RemoteInspectorSingleton(), Checked(self).identifier);
}

}
