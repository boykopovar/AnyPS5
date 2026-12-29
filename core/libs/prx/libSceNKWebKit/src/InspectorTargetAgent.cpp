// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/agents/InspectorTargetAgent.cpp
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

#include "prx/libSceNKWebKit/include/InspectorAgentExports.hpp"

#include "prx/libSceNKWebKit/include/InspectorFrontendDispatcherExports.hpp"
#include "prx/libSceNKWebKit/include/InspectorFrontendRouterExports.hpp"
#include "prx/libSceNKWebKit/include/InspectorProtocolExports.hpp"
#include "prx/libSceNKWebKit/include/InspectorTargetExports.hpp"
#include "prx/libSceNKWebKit/include/JsonExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"
#include "prx/libSceNKWebKit/src/WtfStringKey.hpp"

#include <new>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace {

using NKWebKit::InspectorAbi::AgentAt;
using NKWebKit::InspectorAbi::AgentBaseVtable;
using NKWebKit::InspectorAbi::AgentDestructors;
using NKWebKit::InspectorAbi::BackendDispatcher;
using NKWebKit::InspectorAbi::ConnectionType;
using NKWebKit::InspectorAbi::DisconnectReason;
using NKWebKit::InspectorAbi::FrontendRouter;
using NKWebKit::InspectorAbi::HandlerOffset;
using NKWebKit::InspectorAbi::IgnoreAgentEvent;
using NKWebKit::InspectorAbi::InspectorTarget;
using NKWebKit::InspectorAbi::InspectorTargetAgent;
using NKWebKit::InspectorAbi::InspectorTargetType;
using NKWebKit::InspectorAbi::MakeAgentVtable;
using NKWebKit::InspectorAbi::StoreError;
using NKWebKit::InspectorAbi::TargetAgentCommands;
using NKWebKit::InspectorAbi::TargetAgentCommands610;
using NKWebKit::InspectorAbi::TargetEntry;
using NKWebKit::JsonAbi::MakeString;
using NKWebKit::JsonAbi::Object;
using NKWebKit::JsonAbi::Ref;
using NKWebKit::JsonAbi::RefPtr;
using NKWebKit::JsonAbi::SetValue;
using NKWebKit::WtfAbi::ExpectedVoidString;
using NKWebKit::WtfAbi::String;

struct TargetProbe {
    unsigned growth;
    unsigned step;

    explicit TargetProbe(unsigned hash)
        : growth(NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616 ? 1 : 0), step(growth ? 0 : NKWebKit::WtfAbi::DoubleHashProbe(hash).step) {}
    unsigned Next() { return step += growth; }
};

using TargetTable = NKWebKit::WtfAbi::HashTable<NKWebKit::WtfAbi::StringKeyTraits<TargetEntry, &TargetEntry::identifier>, TargetProbe>;

InspectorTarget* FindTarget(const InspectorTargetAgent& agent, const String& identifier) {
    const TargetEntry* entry = TargetTable{agent.targets}.Find(identifier);
    return entry ? entry->target : nullptr;
}

ExpectedVoidString Failure(std::string_view message) {
    return ExpectedVoidString(MakeString({message}));
}

std::string_view ProtocolType(InspectorTargetType type) {
    switch (type) {
    case InspectorTargetType::DedicatedWorker: return "worker";
    case InspectorTargetType::ServiceWorker: return "service-worker";
    default: return "page";
    }
}

void SendTargetCreated(const InspectorTargetAgent& agent, const InspectorTarget& target) {
    Ref<Object> info = _ZN3WTF8JSONImpl6Object6createEv();
    SetValue(*info, MakeString({"targetId"}), _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(target.vtable->identifier(&target)));
    SetValue(*info, MakeString({"type"}), _ZN3WTF8JSONImpl5Value6createERKNS_6StringE(MakeString({ProtocolType(target.vtable->type(&target))})));
    if (target.vtable->isProvisional(&target)) SetValue(*info, MakeString({"isProvisional"}), _ZN3WTF8JSONImpl5Value6createEb(true));
    if (target.isPaused) SetValue(*info, MakeString({"isPaused"}), _ZN3WTF8JSONImpl5Value6createEb(true));
    SendEvent(agent.frontendDispatcher, "Target.targetCreated", {{"targetInfo", RefPtr<Object>::Adopt(info.Leak())}});
}

ConnectionType ConnectionTypeOf(const InspectorTargetAgent& agent) {
    return _ZNK9Inspector14FrontendRouter16hasLocalFrontendEv(agent.router) ? ConnectionType::Local : ConnectionType::Remote;
}

void Connect(const InspectorTargetAgent& agent, InspectorTarget& target) {
    target.vtable->connect(&target, ConnectionTypeOf(agent));
    SendTargetCreated(agent, target);
}

void ConnectToTargets(const InspectorTargetAgent& agent) {
    TargetTable{agent.targets}.ForEach([&agent](const TargetEntry& entry) { Connect(agent, *entry.target); });
}

void DisconnectFromTargets(const InspectorTargetAgent& agent) {
    TargetTable{agent.targets}.ForEach([](const TargetEntry& entry) { entry.target->vtable->disconnect(entry.target); });
}

void Destroy(InspectorTargetAgent& agent) {
    TargetTable{std::exchange(agent.targets, nullptr)}.Destroy();
    ReleaseDispatchers(agent.frontendDispatcher, agent.backendDispatcher);
    agent.name.~String();
}

using Destructors = AgentDestructors<InspectorTargetAgent, &Destroy>;

void APS5_VABI DidCreateFrontendAndBackend(void* self, FrontendRouter*, BackendDispatcher*) {
    InspectorTargetAgent& agent = AgentAt<InspectorTargetAgent>(self);
    agent.isConnected = true;
    ConnectToTargets(agent);
}

void APS5_VABI WillDestroyFrontendAndBackend(void* self, DisconnectReason) {
    InspectorTargetAgent& agent = AgentAt<InspectorTargetAgent>(self);
    DisconnectFromTargets(agent);
    agent.isConnected = false;
    agent.shouldPauseOnStart = false;
}

template<std::ptrdiff_t TOffset>
ExpectedVoidString APS5_VABI SetPauseOnStart(void* self, bool pauseOnStart) {
    AgentAt<InspectorTargetAgent>(self, TOffset).shouldPauseOnStart = pauseOnStart;
    return {};
}

template<std::ptrdiff_t TOffset>
ExpectedVoidString APS5_VABI Resume(void* self, const String& targetId) {
    InspectorTarget* target = FindTarget(AgentAt<InspectorTargetAgent>(self, TOffset), targetId);
    if (!target) return Failure("Missing target for given targetId");
    if (!target->isPaused) return Failure("Target for given targetId is not paused");
    _ZN9Inspector15InspectorTarget6resumeEv(target);
    return {};
}

template<std::ptrdiff_t TOffset>
ExpectedVoidString APS5_VABI SendMessageToTarget(void* self, const String& targetId, const String& message) {
    InspectorTarget* target = FindTarget(AgentAt<InspectorTargetAgent>(self, TOffset), targetId);
    if (!target) return Failure("Missing target for given targetId");
    target->vtable->sendMessageToTargetBackend(target, message);
    return {};
}

template<std::ptrdiff_t TOffset>
constexpr TargetAgentCommands CommandsAt = {&SetPauseOnStart<TOffset>, &Resume<TOffset>, &SendMessageToTarget<TOffset>};

template<std::ptrdiff_t TOffset>
constexpr TargetAgentCommands610 CommandsAt610 = {
    [](void* self, String&, bool pauseOnStart) APS5_VABI { SetPauseOnStart<TOffset>(self, pauseOnStart); },
    [](void* self, String& error, const String& targetId) APS5_VABI { StoreError(error, Resume<TOffset>(self, targetId)); },
    [](void* self, String& error, const String& targetId, const String& message) APS5_VABI { StoreError(error, SendMessageToTarget<TOffset>(self, targetId, message)); }};

constexpr AgentBaseVtable BaseVtable = {&Destructors::DestroyAt<0>, &Destructors::DeleteAt<0>, &DidCreateFrontendAndBackend, &WillDestroyFrontendAndBackend, IgnoreAgentEvent, IgnoreAgentEvent};
constexpr auto TargetAgentVtable = MakeAgentVtable<Destructors>(BaseVtable, CommandsAt<0>, CommandsAt<HandlerOffset>);
constexpr auto TargetAgentVtable610 = MakeAgentVtable<Destructors>(BaseVtable, CommandsAt610<0>, CommandsAt610<HandlerOffset>);

}  // namespace

extern "C" {

void APS5_VABI _ZN9Inspector20InspectorTargetAgentC2ERNS_14FrontendRouterERNS_17BackendDispatcherE(InspectorTargetAgent* self, FrontendRouter& frontendRouter, BackendDispatcher& backendDispatcher) {
    InspectorTargetAgent& agent = AgentAt<InspectorTargetAgent>(self);
    ConstructAgentBase(agent, "Target", TargetAgentVtable610, TargetAgentVtable);
    agent.router = &frontendRouter;
    agent.frontendDispatcher = NKWebKit::InspectorAbi::MakeFrontendDispatcher(frontendRouter);
    agent.backendDispatcher = _ZN9Inspector23TargetBackendDispatcher6createERNS_17BackendDispatcherEPNS_30TargetBackendDispatcherHandlerE(backendDispatcher, &agent.handler).Leak();
    agent.targets = nullptr;
    agent.isConnected = false;
    agent.shouldPauseOnStart = false;
}

void APS5_VABI _ZN9Inspector20InspectorTargetAgentC1ERNS_14FrontendRouterERNS_17BackendDispatcherE(InspectorTargetAgent* self, FrontendRouter& frontendRouter, BackendDispatcher& backendDispatcher) {
    _ZN9Inspector20InspectorTargetAgentC2ERNS_14FrontendRouterERNS_17BackendDispatcherE(self, frontendRouter, backendDispatcher);
}

void APS5_VABI _ZN9Inspector20InspectorTargetAgentD2Ev(InspectorTargetAgent* self) {
    Destructors::DestroyAt<0>(self);
}

void APS5_VABI _ZN9Inspector20InspectorTargetAgentD1Ev(InspectorTargetAgent* self) {
    Destructors::DestroyAt<0>(self);
}

void APS5_VABI _ZN9Inspector20InspectorTargetAgentD0Ev(InspectorTargetAgent* self) {
    Destructors::DeleteAt<0>(self);
}

void APS5_VABI _ZThn16_N9Inspector20InspectorTargetAgentD1Ev(void* handler) {
    Destructors::DestroyAt<HandlerOffset>(handler);
}

void APS5_VABI _ZThn16_N9Inspector20InspectorTargetAgentD0Ev(void* handler) {
    Destructors::DeleteAt<HandlerOffset>(handler);
}

void APS5_VABI _ZN9Inspector20InspectorTargetAgent27didCreateFrontendAndBackendEPNS_14FrontendRouterEPNS_17BackendDispatcherE(InspectorTargetAgent* self, FrontendRouter* frontendRouter, BackendDispatcher* backendDispatcher) {
    DidCreateFrontendAndBackend(self, frontendRouter, backendDispatcher);
}

void APS5_VABI _ZN9Inspector20InspectorTargetAgent29willDestroyFrontendAndBackendENS_16DisconnectReasonE(InspectorTargetAgent* self, DisconnectReason reason) {
    WillDestroyFrontendAndBackend(self, reason);
}

ConnectionType APS5_VABI _ZNK9Inspector20InspectorTargetAgent14connectionTypeEv(const InspectorTargetAgent* self) {
    return ConnectionTypeOf(AgentAt<const InspectorTargetAgent>(const_cast<InspectorTargetAgent*>(self)));
}

void APS5_VABI _ZN9Inspector20InspectorTargetAgent16connectToTargetsEv(InspectorTargetAgent* self) {
    ConnectToTargets(AgentAt<InspectorTargetAgent>(self));
}

void APS5_VABI _ZN9Inspector20InspectorTargetAgent21disconnectFromTargetsEv(InspectorTargetAgent* self) {
    DisconnectFromTargets(AgentAt<InspectorTargetAgent>(self));
}

void APS5_VABI _ZN9Inspector20InspectorTargetAgent13targetCreatedERNS_15InspectorTargetE(InspectorTargetAgent* self, InspectorTarget& target) {
    InspectorTargetAgent& agent = AgentAt<InspectorTargetAgent>(self);
    TargetTable table{agent.targets};
    table.Add(target.vtable->identifier(&target)).entry->target = &target;
    agent.targets = table.table;
    if (!agent.isConnected) return;
    if (agent.shouldPauseOnStart) _ZN9Inspector15InspectorTarget5pauseEv(&target);
    Connect(agent, target);
}

void APS5_VABI _ZN9Inspector20InspectorTargetAgent15targetDestroyedERNS_15InspectorTargetE(InspectorTargetAgent* self, InspectorTarget& target) {
    InspectorTargetAgent& agent = AgentAt<InspectorTargetAgent>(self);
    TargetTable table{agent.targets};
    if (TargetEntry* entry = table.Find(target.vtable->identifier(&target))) table.Remove(entry);
    agent.targets = table.table;
    if (agent.isConnected) _ZN9Inspector24TargetFrontendDispatcher15targetDestroyedERKN3WTF6StringE(agent.frontendDispatcher, target.vtable->identifier(&target));
}

void APS5_VABI _ZN9Inspector20InspectorTargetAgent26didCommitProvisionalTargetERKN3WTF6StringES4_(InspectorTargetAgent* self, const String& oldTargetId, const String& committedTargetId) {
    const InspectorTargetAgent& agent = AgentAt<InspectorTargetAgent>(self);
    if (!agent.isConnected || !FindTarget(agent, committedTargetId)) return;
    _ZN9Inspector24TargetFrontendDispatcher26didCommitProvisionalTargetERKN3WTF6StringES4_(agent.frontendDispatcher, oldTargetId, committedTargetId);
}

void APS5_VABI _ZN9Inspector20InspectorTargetAgent31sendMessageFromTargetToFrontendERKN3WTF6StringES4_(InspectorTargetAgent* self, const String& targetId, const String& message) {
    _ZN9Inspector24TargetFrontendDispatcher25dispatchMessageFromTargetERKN3WTF6StringES4_(AgentAt<InspectorTargetAgent>(self).frontendDispatcher, targetId, message);
}

}
