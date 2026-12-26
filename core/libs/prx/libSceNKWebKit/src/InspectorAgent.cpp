// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/InspectorAgentBase.h
/*
 * Copyright (C) 2013, 2015 Apple Inc. All Rights Reserved.
 * Copyright (C) 2011 Google Inc. All rights reserved.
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

// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/agents/InspectorAgent.cpp
/*
 * Copyright (C) 2007-2010, 2015 Apple Inc. All rights reserved.
 * Copyright (C) 2008 Matt Lilek <webkit@mattlilek.com>
 * Copyright (C) 2011 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 * 3.  Neither the name of Apple Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/include/InspectorAgentExports.hpp"

#include "prx/libSceNKWebKit/include/InspectorFrontendDispatcherExports.hpp"
#include "prx/libSceNKWebKit/include/InspectorProtocolExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"
#include "prx/libSceNKWebKit/src/WtfVectorGrowth.hpp"

#include <cmath>
#include <new>
#include <stdexcept>
#include <utility>

namespace NKWebKit::InspectorAbi {

FrontendDispatcher* MakeFrontendDispatcher(FrontendRouter& router) {
    return new (_ZN3WTF10fastMallocEm(sizeof(FrontendDispatcher))) FrontendDispatcher{&router};
}

void ReleaseDispatchers(FrontendDispatcher* frontendDispatcher, DomainBackendDispatcher* backendDispatcher) {
    { const DomainBackendDispatcherRef released(backendDispatcher); }
    if (frontendDispatcher) _ZN3WTF8fastFreeEPv(frontendDispatcher);
}

double ElapsedTime(const InspectorEnvironment& environment) {
    const Stopwatch& stopwatch = *environment.vtable->executionStopwatch(&environment);
    if (std::isnan(stopwatch.lastStartTime)) return stopwatch.elapsedTime;
    return stopwatch.elapsedTime + (_ZN3WTF13MonotonicTime3nowEv().m_value - stopwatch.lastStartTime);
}

}  // namespace NKWebKit::InspectorAbi

namespace {

using NKWebKit::InspectorAbi::AgentAt;
using NKWebKit::InspectorAbi::AgentBaseVtable;
using NKWebKit::InspectorAbi::AgentContext;
using NKWebKit::InspectorAbi::AgentDestructors;
using NKWebKit::InspectorAbi::BackendDispatcher;
using NKWebKit::InspectorAbi::DisconnectReason;
using NKWebKit::InspectorAbi::FrontendRouter;
using NKWebKit::InspectorAbi::HandlerOffset;
using NKWebKit::InspectorAbi::IgnoreAgentEvent;
using NKWebKit::InspectorAbi::InspectorAgent;
using NKWebKit::InspectorAbi::InspectorAgentCommands;
using NKWebKit::InspectorAbi::InspectorAgentCommands610;
using NKWebKit::InspectorAbi::MakeAgentVtable;
using NKWebKit::JsonAbi::Object;
using NKWebKit::JsonAbi::RefPtr;
using NKWebKit::JsonAbi::Vector;
using NKWebKit::WtfAbi::ExpectedVoidString;
using NKWebKit::WtfAbi::String;

void Clear(Vector<String>& commands) {
    String* const buffer = std::exchange(commands.buffer, nullptr);
    const unsigned size = std::exchange(commands.size, 0);
    commands.capacity = 0;
    for (unsigned i = 0; i < size; ++i) buffer[i].~String();
    if (buffer) _ZN3WTF8fastFreeEPv(buffer);
}

void EvaluateForTestInFrontend(const InspectorAgent& agent, const String& script) {
    _ZN9Inspector27InspectorFrontendDispatcher25evaluateForTestInFrontendERKN3WTF6StringE(agent.frontendDispatcher, script);
}

void Destroy(InspectorAgent& agent) {
    agent.pendingInspectData.~PendingInspectData();
    Clear(agent.pendingEvaluateTestCommands);
    ReleaseDispatchers(agent.frontendDispatcher, agent.backendDispatcher);
    agent.name.~String();
}

using Destructors = AgentDestructors<InspectorAgent, &Destroy>;

void APS5_VABI IgnoreFrontendAndBackend(void*, FrontendRouter*, BackendDispatcher*) {}

void APS5_VABI WillDestroyFrontendAndBackend(void* self, DisconnectReason) {
    InspectorAgent& agent = AgentAt<InspectorAgent>(self);
    Clear(agent.pendingEvaluateTestCommands);
    agent.isEnabled = false;
}

template<std::ptrdiff_t TOffset>
ExpectedVoidString APS5_VABI Enable(void* self) {
    InspectorAgent& agent = AgentAt<InspectorAgent>(self, TOffset);
    agent.isEnabled = true;
    auto& [object, hints] = agent.pendingInspectData;
    if (object) {
        SendEvent(agent.frontendDispatcher, "Inspector.inspect", {{"object", RefPtr<Object>::Adopt(object.Leak())}, {"hints", RefPtr<Object>::Adopt(hints.Leak())}});
    }
    for (unsigned i = 0; i < agent.pendingEvaluateTestCommands.size; ++i) EvaluateForTestInFrontend(agent, agent.pendingEvaluateTestCommands.buffer[i]);
    Clear(agent.pendingEvaluateTestCommands);
    return {};
}

template<std::ptrdiff_t TOffset>
ExpectedVoidString APS5_VABI Disable(void* self) {
    AgentAt<InspectorAgent>(self, TOffset).isEnabled = false;
    return {};
}

template<std::ptrdiff_t TOffset>
ExpectedVoidString APS5_VABI Initialized(void* self) {
    auto* environment = AgentAt<InspectorAgent>(self, TOffset).environment;
    environment->vtable->frontendInitialized(environment);
    return {};
}

template<std::ptrdiff_t TOffset>
constexpr InspectorAgentCommands CommandsAt = {&Enable<TOffset>, &Disable<TOffset>, &Initialized<TOffset>};

template<std::ptrdiff_t TOffset>
constexpr InspectorAgentCommands610 CommandsAt610 = {
    [](void* self, String&) APS5_VABI { Enable<TOffset>(self); },
    [](void* self, String&) APS5_VABI { Disable<TOffset>(self); },
    [](void* self, String&) APS5_VABI { Initialized<TOffset>(self); }};

constexpr AgentBaseVtable BaseVtable = {&Destructors::DestroyAt<0>, &Destructors::DeleteAt<0>, &IgnoreFrontendAndBackend, &WillDestroyFrontendAndBackend, IgnoreAgentEvent, IgnoreAgentEvent};
constexpr auto InspectorAgentVtable = MakeAgentVtable<Destructors>(BaseVtable, CommandsAt<0>, CommandsAt<HandlerOffset>);
constexpr auto InspectorAgentVtable610 = MakeAgentVtable<Destructors>(BaseVtable, CommandsAt610<0>, CommandsAt610<HandlerOffset>);

}  // namespace

extern "C" {

void APS5_VABI _ZN9Inspector14InspectorAgentC2ERNS_12AgentContextE(InspectorAgent* self, AgentContext& context) {
    InspectorAgent& agent = AgentAt<InspectorAgent>(self);
    ConstructAgentBase(agent, "Inspector", InspectorAgentVtable610, InspectorAgentVtable);
    agent.environment = context.environment;
    agent.frontendDispatcher = NKWebKit::InspectorAbi::MakeFrontendDispatcher(*context.frontendRouter);
    agent.backendDispatcher = _ZN9Inspector26InspectorBackendDispatcher6createERNS_17BackendDispatcherEPNS_33InspectorBackendDispatcherHandlerE(*context.backendDispatcher, &agent.handler).Leak();
    agent.pendingEvaluateTestCommands = {};
    new (&agent.pendingInspectData) NKWebKit::InspectorAbi::PendingInspectData{};
    agent.isEnabled = false;
}

void APS5_VABI _ZN9Inspector14InspectorAgentD2Ev(InspectorAgent* self) {
    Destructors::DestroyAt<0>(self);
}

void APS5_VABI _ZN9Inspector14InspectorAgentD0Ev(InspectorAgent* self) {
    Destructors::DeleteAt<0>(self);
}

void APS5_VABI _ZThn16_N9Inspector14InspectorAgentD1Ev(void* handler) {
    Destructors::DestroyAt<HandlerOffset>(handler);
}

void APS5_VABI _ZThn16_N9Inspector14InspectorAgentD0Ev(void* handler) {
    Destructors::DeleteAt<HandlerOffset>(handler);
}

void APS5_VABI _ZN9Inspector14InspectorAgent25evaluateForTestInFrontendERKN3WTF6StringE(InspectorAgent* self, const String& script) {
    InspectorAgent& agent = AgentAt<InspectorAgent>(self);
    if (agent.isEnabled) return EvaluateForTestInFrontend(agent, script);
    auto& commands = agent.pendingEvaluateTestCommands;
    new (NKWebKit::WtfAbi::AppendSlot(commands.buffer, commands.capacity, commands.size)) String(script);
}

}
