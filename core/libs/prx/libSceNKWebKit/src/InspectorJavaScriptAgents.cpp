// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/agents/InspectorAuditAgent.cpp
/*
 * Copyright (C) 2019 Apple Inc. All rights reserved.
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

// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/agents/InspectorHeapAgent.cpp
/*
 * Copyright (C) 2015-2021 Apple Inc. All rights reserved.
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

// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/agents/InspectorRuntimeAgent.cpp
/*
 * Copyright (C) 2013-2019 Apple Inc. All rights reserved.
 * Copyright (C) 2011 Google Inc. All rights reserved.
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

// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/agents/InspectorScriptProfilerAgent.cpp
/*
 * Copyright (C) 2015-2021 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/InspectorJavaScriptAgentsExports.hpp"

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/src/InspectorFrontendEvents.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <array>
#include <cmath>
#include <limits>
#include <string_view>

namespace {

using NKWebKit::InspectorAbi::AgentAt;
using NKWebKit::InspectorAbi::AgentDestructors;
using NKWebKit::InspectorAbi::CollectionScope;
using NKWebKit::InspectorAbi::ElapsedTime;
using NKWebKit::InspectorAbi::EnumName;
using NKWebKit::InspectorAbi::GarbageCollectionType;
using NKWebKit::InspectorAbi::HandlerOffset;
using NKWebKit::InspectorAbi::HeapAgentVtable;
using NKWebKit::InspectorAbi::HeapObserverOffset;
using NKWebKit::InspectorAbi::InspectorAuditAgent;
using NKWebKit::InspectorAbi::InspectorHeapAgent;
using NKWebKit::InspectorAbi::InspectorRuntimeAgent;
using NKWebKit::InspectorAbi::InspectorScriptProfilerAgent;
using NKWebKit::InspectorAbi::MakeObject;
using NKWebKit::InspectorAbi::ProfilingClientOffset;
using NKWebKit::InspectorAbi::ProfilingReason;
using NKWebKit::InspectorAbi::SendEvent;
using NKWebKit::WtfAbi::String;

void Destroy(InspectorAuditAgent& agent) {
    agent.injectedWebInspectorAuditValue.Clear();
    ReleaseDispatchers(nullptr, agent.backendDispatcher);
    agent.name.~String();
}

void Destroy(InspectorHeapAgent& agent) {
    ReleaseDispatchers(agent.frontendDispatcher, agent.backendDispatcher);
    agent.name.~String();
}

void Destroy(InspectorRuntimeAgent& agent) {
    agent.name.~String();
}

void Destroy(InspectorScriptProfilerAgent& agent) {
    ReleaseDispatchers(agent.frontendDispatcher, agent.backendDispatcher);
    agent.name.~String();
}

using AuditDestructors = AgentDestructors<InspectorAuditAgent, &Destroy>;
using HeapDestructors = AgentDestructors<InspectorHeapAgent, &Destroy>;
using RuntimeDestructors = AgentDestructors<InspectorRuntimeAgent, &Destroy>;
using ScriptProfilerDestructors = AgentDestructors<InspectorScriptProfilerAgent, &Destroy>;

std::string_view NameOf(ProfilingReason reason) {
    switch (reason) {
    case ProfilingReason::API: return "API";
    case ProfilingReason::Microtask: return "Microtask";
    default: return "Other";
    }
}

constexpr std::array<int, 3> GarbageCollectionTypeStarts = {126, 134, 148};
constexpr std::array<std::string_view, 2> GarbageCollectionTypeNames = {"full", "partial"};

GarbageCollectionType TypeOf(CollectionScope scope) {
    return static_cast<GarbageCollectionType>(GarbageCollectionTypeStarts[static_cast<std::size_t>(NKWebKit::ProgramWebKitVersion())] + (scope == CollectionScope::Eden));
}

void WillGarbageCollect(InspectorHeapAgent& agent) {
    if (agent.isEnabled) agent.collectionStartTime = ElapsedTime(*agent.environment);
}

void DidGarbageCollect(InspectorHeapAgent& agent, CollectionScope scope) {
    if (agent.isEnabled && !std::isnan(agent.collectionStartTime)) {
        const double endTime = ElapsedTime(*agent.environment);
        reinterpret_cast<const HeapAgentVtable*>(agent.vtable)->dispatchGarbageCollectedEvent(&agent, TypeOf(scope), agent.collectionStartTime, endTime);
    }
    agent.collectionStartTime = std::numeric_limits<double>::quiet_NaN();
}

void AddEvent(const InspectorScriptProfilerAgent& agent, double startTime, double endTime, ProfilingReason reason) {
    SendEvent(agent.frontendDispatcher, "ScriptProfiler.trackingUpdate", {{"event", MakeObject({{"startTime", startTime}, {"endTime", endTime}, {"type", NameOf(reason)}})}});
}

void DidEvaluateScript(InspectorScriptProfilerAgent& agent, double startTime, ProfilingReason reason) {
    agent.isEvaluatingScript = false;
    AddEvent(agent, startTime, ElapsedTime(*agent.environment), reason);
}

}  // namespace

extern "C" {

bool APS5_VABI _ZNK9Inspector19InspectorAuditAgent14hasActiveAuditEv(const InspectorAuditAgent* self) {
    return static_cast<bool>(AgentAt<const InspectorAuditAgent>(self).injectedWebInspectorAuditValue);
}

void APS5_VABI _ZN9Inspector19InspectorAuditAgentD2Ev(InspectorAuditAgent* self) {
    AuditDestructors::DestroyAt<0>(self);
}

void APS5_VABI _ZN9Inspector19InspectorAuditAgentD1Ev(InspectorAuditAgent* self) {
    AuditDestructors::DestroyAt<0>(self);
}

void APS5_VABI _ZN9Inspector19InspectorAuditAgentD0Ev(InspectorAuditAgent*) {
    GuestFault_nid_no_patch(__func__);
}

void APS5_VABI _ZThn16_N9Inspector19InspectorAuditAgentD0Ev(void*) {
    GuestFault_nid_no_patch(__func__);
}

void APS5_VABI _ZN9Inspector18InspectorHeapAgentD2Ev(InspectorHeapAgent* self) {
    HeapDestructors::DestroyAt<0>(self);
}

void APS5_VABI _ZN9Inspector18InspectorHeapAgentD1Ev(InspectorHeapAgent* self) {
    HeapDestructors::DestroyAt<0>(self);
}

void APS5_VABI _ZN9Inspector18InspectorHeapAgentD0Ev(InspectorHeapAgent* self) {
    HeapDestructors::DeleteAt<0>(self);
}

void APS5_VABI _ZThn16_N9Inspector18InspectorHeapAgentD1Ev(void* handler) {
    HeapDestructors::DestroyAt<HandlerOffset>(handler);
}

void APS5_VABI _ZThn16_N9Inspector18InspectorHeapAgentD0Ev(void* handler) {
    HeapDestructors::DeleteAt<HandlerOffset>(handler);
}

void APS5_VABI _ZThn24_N9Inspector18InspectorHeapAgentD1Ev(void* observer) {
    HeapDestructors::DestroyAt<HeapObserverOffset>(observer);
}

void APS5_VABI _ZN9Inspector18InspectorHeapAgent18willGarbageCollectEv(InspectorHeapAgent* self) {
    WillGarbageCollect(AgentAt<InspectorHeapAgent>(self));
}

void APS5_VABI _ZThn24_N9Inspector18InspectorHeapAgent18willGarbageCollectEv(void* observer) {
    WillGarbageCollect(AgentAt<InspectorHeapAgent>(observer, HeapObserverOffset));
}

void APS5_VABI _ZN9Inspector18InspectorHeapAgent17didGarbageCollectEN3JSC15CollectionScopeE(InspectorHeapAgent* self, CollectionScope scope) {
    DidGarbageCollect(AgentAt<InspectorHeapAgent>(self), scope);
}

void APS5_VABI _ZThn24_N9Inspector18InspectorHeapAgent17didGarbageCollectEN3JSC15CollectionScopeE(void* observer, CollectionScope scope) {
    DidGarbageCollect(AgentAt<InspectorHeapAgent>(observer, HeapObserverOffset), scope);
}

void APS5_VABI _ZN9Inspector18InspectorHeapAgent29dispatchGarbageCollectedEventENS_8Protocol4Heap17GarbageCollection4TypeEN3WTF7SecondsES6_(InspectorHeapAgent* self, GarbageCollectionType type, double startTime, double endTime) {
    SendEvent(AgentAt<InspectorHeapAgent>(self).frontendDispatcher, "Heap.garbageCollected", {{"collection", MakeObject({{"type", EnumName(__func__, GarbageCollectionTypeNames, GarbageCollectionTypeStarts, type)}, {"startTime", startTime}, {"endTime", endTime}})}});
}

void APS5_VABI _ZN9Inspector21InspectorRuntimeAgentD2Ev(InspectorRuntimeAgent* self) {
    RuntimeDestructors::DestroyAt<0>(self);
}

void APS5_VABI _ZN9Inspector21InspectorRuntimeAgentD1Ev(InspectorRuntimeAgent* self) {
    RuntimeDestructors::DestroyAt<0>(self);
}

void APS5_VABI _ZN9Inspector21InspectorRuntimeAgentD0Ev(InspectorRuntimeAgent*) {
    GuestFault_nid_no_patch(__func__);
}

void APS5_VABI _ZThn16_N9Inspector21InspectorRuntimeAgentD1Ev(void* handler) {
    RuntimeDestructors::DestroyAt<HandlerOffset>(handler);
}

void APS5_VABI _ZThn16_N9Inspector21InspectorRuntimeAgentD0Ev(void*) {
    GuestFault_nid_no_patch(__func__);
}

void APS5_VABI _ZN9Inspector21InspectorRuntimeAgent6enableERN3WTF6StringE(InspectorRuntimeAgent* self, String&) {
    AgentAt<InspectorRuntimeAgent>(self).isEnabled = true;
}

void APS5_VABI _ZN9Inspector28InspectorScriptProfilerAgentD1Ev(InspectorScriptProfilerAgent* self) {
    ScriptProfilerDestructors::DestroyAt<0>(self);
}

void APS5_VABI _ZN9Inspector28InspectorScriptProfilerAgentD0Ev(InspectorScriptProfilerAgent* self) {
    ScriptProfilerDestructors::DeleteAt<0>(self);
}

void APS5_VABI _ZThn16_N9Inspector28InspectorScriptProfilerAgentD1Ev(void* handler) {
    ScriptProfilerDestructors::DestroyAt<HandlerOffset>(handler);
}

void APS5_VABI _ZThn16_N9Inspector28InspectorScriptProfilerAgentD0Ev(void* handler) {
    ScriptProfilerDestructors::DeleteAt<HandlerOffset>(handler);
}

void APS5_VABI _ZThn24_N9Inspector28InspectorScriptProfilerAgentD1Ev(void* profilingClient) {
    ScriptProfilerDestructors::DestroyAt<ProfilingClientOffset>(profilingClient);
}

void APS5_VABI _ZThn24_N9Inspector28InspectorScriptProfilerAgentD0Ev(void* profilingClient) {
    ScriptProfilerDestructors::DeleteAt<ProfilingClientOffset>(profilingClient);
}

bool APS5_VABI _ZNK9Inspector28InspectorScriptProfilerAgent18isAlreadyProfilingEv(const InspectorScriptProfilerAgent* self) {
    return AgentAt<const InspectorScriptProfilerAgent>(self).isEvaluatingScript;
}

bool APS5_VABI _ZThn24_NK9Inspector28InspectorScriptProfilerAgent18isAlreadyProfilingEv(const void* profilingClient) {
    return AgentAt<const InspectorScriptProfilerAgent>(profilingClient, ProfilingClientOffset).isEvaluatingScript;
}

void APS5_VABI _ZN9Inspector28InspectorScriptProfilerAgent17didEvaluateScriptEN3WTF7SecondsEN3JSC15ProfilingReasonE(InspectorScriptProfilerAgent* self, double startTime, ProfilingReason reason) {
    DidEvaluateScript(AgentAt<InspectorScriptProfilerAgent>(self), startTime, reason);
}

void APS5_VABI _ZThn24_N9Inspector28InspectorScriptProfilerAgent17didEvaluateScriptEN3WTF7SecondsEN3JSC15ProfilingReasonE(void* profilingClient, double startTime, ProfilingReason reason) {
    DidEvaluateScript(AgentAt<InspectorScriptProfilerAgent>(profilingClient, ProfilingClientOffset), startTime, reason);
}

void APS5_VABI _ZN9Inspector28InspectorScriptProfilerAgent8addEventEN3WTF7SecondsES2_N3JSC15ProfilingReasonE(InspectorScriptProfilerAgent* self, double startTime, double endTime, ProfilingReason reason) {
    AddEvent(AgentAt<InspectorScriptProfilerAgent>(self), startTime, endTime, reason);
}

}
