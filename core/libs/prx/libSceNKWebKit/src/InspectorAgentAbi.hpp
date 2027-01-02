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

// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/InspectorEnvironment.h
/*
 * Copyright (C) 2013 Apple Inc. All rights reserved.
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

// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/agents/InspectorAgent.h
/*
 * Copyright (C) 2007-2010, 2015 Apple Inc. All rights reserved.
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

// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/agents/InspectorTargetAgent.h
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

#pragma once

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/InspectorFrontendEvents.hpp"
#include "prx/libSceNKWebKit/src/InspectorProtocol.hpp"
#include "prx/libSceNKWebKit/src/InspectorTargetAbi.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfExpectedAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"

#include <cstddef>
#include <new>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>

namespace NKWebKit::InspectorAbi {

struct InspectorEnvironment;

struct Stopwatch {
    unsigned refCount;
    double elapsedTime;
    double lastStartTime;
};

struct InspectorEnvironmentVtable {
    void (APS5_VABI *completeDestructor)(InspectorEnvironment*);
    void (APS5_VABI *deletingDestructor)(InspectorEnvironment*);
    bool (APS5_VABI *developerExtrasEnabled)(const InspectorEnvironment*);
    bool (APS5_VABI *canAccessInspectedScriptState)(const InspectorEnvironment*, void* globalObject);
    void* (APS5_VABI *functionCallHandler)(const InspectorEnvironment*);
    void* (APS5_VABI *evaluateHandler)(const InspectorEnvironment*);
    void (APS5_VABI *frontendInitialized)(InspectorEnvironment*);
    Stopwatch* (APS5_VABI *executionStopwatch)(const InspectorEnvironment*);
    void* (APS5_VABI *debugger)(InspectorEnvironment*);
    void* (APS5_VABI *vm)(InspectorEnvironment*);
};

struct InspectorEnvironment {
    const InspectorEnvironmentVtable* vtable;
};

struct AgentContext {
    InspectorEnvironment* environment;
    void* injectedScriptManager;
    FrontendRouter* frontendRouter;
    BackendDispatcher* backendDispatcher;
};

struct AgentBaseVtable {
    void (APS5_VABI *completeDestructor)(void* self);
    void (APS5_VABI *deletingDestructor)(void* self);
    void (APS5_VABI *didCreateFrontendAndBackend)(void* self, FrontendRouter*, BackendDispatcher*);
    void (APS5_VABI *willDestroyFrontendAndBackend)(void* self, DisconnectReason);
    void (APS5_VABI *discardValues)(void* self);
    void (APS5_VABI *discardAgent)(void* self);
};

template<typename TCommands>
struct AgentVtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    AgentBaseVtable base;
    TCommands commands;
    std::ptrdiff_t handlerOffsetToTop;
    const void* handlerTypeInfo;
    TCommands handlerCommands;
    void (APS5_VABI *handlerCompleteDestructor)(void* self);
    void (APS5_VABI *handlerDeletingDestructor)(void* self);
};

inline constexpr std::ptrdiff_t HandlerOffset = 16;

struct PendingInspectData {
    JsonAbi::RefPtr<JsonAbi::Object> object;
    JsonAbi::RefPtr<JsonAbi::Object> hints;
};

struct InspectorAgent {
    void* const* vtable;
    WtfAbi::String name;
    BackendDispatcherHandler handler;
    InspectorEnvironment* environment;
    FrontendDispatcher* frontendDispatcher;
    DomainBackendDispatcher* backendDispatcher;
    JsonAbi::Vector<WtfAbi::String> pendingEvaluateTestCommands;
    PendingInspectData pendingInspectData;
    bool isEnabled;
};

struct InspectorAgentCommands {
    WtfAbi::ExpectedVoidString (APS5_VABI *enable)(void* self);
    WtfAbi::ExpectedVoidString (APS5_VABI *disable)(void* self);
    WtfAbi::ExpectedVoidString (APS5_VABI *initialized)(void* self);
};

struct InspectorAgentCommands610 {
    void (APS5_VABI *enable)(void* self, WtfAbi::String& error);
    void (APS5_VABI *disable)(void* self, WtfAbi::String& error);
    void (APS5_VABI *initialized)(void* self, WtfAbi::String& error);
};

struct TargetEntry {
    WtfAbi::String identifier;
    InspectorTarget* target;
};

struct InspectorTargetAgent {
    void* const* vtable;
    WtfAbi::String name;
    BackendDispatcherHandler handler;
    FrontendRouter* router;
    FrontendDispatcher* frontendDispatcher;
    DomainBackendDispatcher* backendDispatcher;
    TargetEntry* targets;
    bool isConnected;
    bool shouldPauseOnStart;
};

struct TargetAgentCommands {
    WtfAbi::ExpectedVoidString (APS5_VABI *setPauseOnStart)(void* self, bool pauseOnStart);
    WtfAbi::ExpectedVoidString (APS5_VABI *resume)(void* self, const WtfAbi::String& targetId);
    WtfAbi::ExpectedVoidString (APS5_VABI *sendMessageToTarget)(void* self, const WtfAbi::String& targetId, const WtfAbi::String& message);
};

struct TargetAgentCommands610 {
    void (APS5_VABI *setPauseOnStart)(void* self, WtfAbi::String& error, bool pauseOnStart);
    void (APS5_VABI *resume)(void* self, WtfAbi::String& error, const WtfAbi::String& targetId);
    void (APS5_VABI *sendMessageToTarget)(void* self, WtfAbi::String& error, const WtfAbi::String& targetId, const WtfAbi::String& message);
};

FrontendDispatcher* MakeFrontendDispatcher(FrontendRouter& router);
void ReleaseDispatchers(FrontendDispatcher* frontendDispatcher, DomainBackendDispatcher* backendDispatcher);
double ElapsedTime(const InspectorEnvironment& environment);

inline constexpr auto IgnoreAgentEvent = [](void*) APS5_VABI {};

template<typename TAgent, typename TSelf>
TAgent& AgentAt(TSelf* self, std::ptrdiff_t offset = 0) {
    using Address = std::conditional_t<std::is_const_v<TSelf>, const char*, char*>;
    if (!self) throw std::invalid_argument("null Inspector agent");
    return *reinterpret_cast<TAgent*>(reinterpret_cast<Address>(self) - offset);
}

template<typename TAgent, typename TCommands>
void SetAgentVtable(TAgent& agent, const AgentVtable<TCommands>& vtable) {
    agent.vtable = reinterpret_cast<void* const*>(&vtable.base);
    agent.handler.vtable = reinterpret_cast<const void* const*>(&vtable.handlerCommands);
}

template<typename TAgent, typename TCommands610, typename TCommands>
void ConstructAgentBase(TAgent& agent, std::string_view name, const AgentVtable<TCommands610>& vtable610, const AgentVtable<TCommands>& vtable) {
    if (ProgramWebKitVersion() == WebKitVersion::V610) SetAgentVtable(agent, vtable610);
    else SetAgentVtable(agent, vtable);
    new (&agent.name) WtfAbi::String(JsonAbi::MakeString({name}));
}

inline void StoreError(WtfAbi::String& error, WtfAbi::ExpectedVoidString&& result) {
    if (!result.hasValue) error = WtfAbi::String(std::exchange(result.error, nullptr));
}

template<typename TAgent, void (*TDestroy)(TAgent&)>
struct AgentDestructors {
    template<std::ptrdiff_t TOffset>
    static void APS5_VABI DestroyAt(void* self) {
        TDestroy(AgentAt<TAgent>(self, TOffset));
    }

    template<std::ptrdiff_t TOffset>
    static void APS5_VABI DeleteAt(void* self) {
        TAgent& agent = AgentAt<TAgent>(self, TOffset);
        TDestroy(agent);
        _ZN3WTF8fastFreeEPv(&agent);
    }
};

template<typename TDestructors, typename TCommands>
constexpr AgentVtable<TCommands> MakeAgentVtable(const AgentBaseVtable& base, const TCommands& commands, const TCommands& handlerCommands) {
    return {0, nullptr, base, commands, -HandlerOffset, nullptr, handlerCommands, &TDestructors::template DestroyAt<HandlerOffset>, &TDestructors::template DeleteAt<HandlerOffset>};
}

static_assert(sizeof(Stopwatch) == 24);
static_assert(offsetof(Stopwatch, elapsedTime) == 8);
static_assert(offsetof(Stopwatch, lastStartTime) == 16);
static_assert(sizeof(InspectorEnvironmentVtable) == 80);
static_assert(sizeof(AgentContext) == 32);
static_assert(sizeof(AgentBaseVtable) == 48);
static_assert(sizeof(InspectorAgent) == 88);
static_assert(offsetof(InspectorAgent, handler) == HandlerOffset);
static_assert(offsetof(InspectorAgent, environment) == 24);
static_assert(offsetof(InspectorAgent, frontendDispatcher) == 32);
static_assert(offsetof(InspectorAgent, backendDispatcher) == 40);
static_assert(offsetof(InspectorAgent, pendingEvaluateTestCommands) == 48);
static_assert(offsetof(InspectorAgent, pendingInspectData) == 64);
static_assert(offsetof(InspectorAgent, isEnabled) == 80);
static_assert(sizeof(AgentVtable<InspectorAgentCommands>) == 144);
static_assert(sizeof(AgentVtable<InspectorAgentCommands610>) == 144);
static_assert(offsetof(AgentVtable<InspectorAgentCommands>, handlerCommands) == 104);
static_assert(sizeof(TargetEntry) == 16);
static_assert(sizeof(InspectorTargetAgent) == 64);
static_assert(offsetof(InspectorTargetAgent, handler) == HandlerOffset);
static_assert(offsetof(InspectorTargetAgent, router) == 24);
static_assert(offsetof(InspectorTargetAgent, frontendDispatcher) == 32);
static_assert(offsetof(InspectorTargetAgent, backendDispatcher) == 40);
static_assert(offsetof(InspectorTargetAgent, targets) == 48);
static_assert(offsetof(InspectorTargetAgent, isConnected) == 56);
static_assert(offsetof(InspectorTargetAgent, shouldPauseOnStart) == 57);
static_assert(sizeof(AgentVtable<TargetAgentCommands>) == 144);
static_assert(sizeof(AgentVtable<TargetAgentCommands610>) == 144);

}  // namespace NKWebKit::InspectorAbi
