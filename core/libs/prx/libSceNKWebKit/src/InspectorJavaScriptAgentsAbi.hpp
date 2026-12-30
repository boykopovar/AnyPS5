// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/agents/InspectorAuditAgent.h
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

// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/agents/InspectorHeapAgent.h
/*
 * Copyright (C) 2015-2016 Apple Inc. All rights reserved.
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

// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/agents/InspectorRuntimeAgent.h
/*
 * Copyright (C) 2013, 2015-2016 Apple Inc. All rights reserved.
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

// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/agents/InspectorScriptProfilerAgent.h
/*
 * Copyright (C) 2015-2016 Apple Inc. All rights reserved.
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

#pragma once

#include "prx/libSceNKWebKit/src/InspectorAgentAbi.hpp"
#include "prx/libSceNKWebKit/src/JscStrongHandle.hpp"

#include <cstddef>
#include <cstdint>

namespace NKWebKit::InspectorAbi {

struct InjectedScriptManager;

enum class CollectionScope : std::uint8_t {
    Eden,
    Full
};

enum class ProfilingReason : std::uint8_t {
    API,
    Microtask,
    Other
};

enum class GarbageCollectionType : int {};

struct InspectorAuditAgent {
    void* const* vtable;
    WtfAbi::String name;
    BackendDispatcherHandler handler;
    DomainBackendDispatcher* backendDispatcher;
    InjectedScriptManager* injectedScriptManager;
    void* debugger;
    JscAbi::Strong injectedWebInspectorAuditValue;
};

struct InspectorHeapAgent {
    void* const* vtable;
    WtfAbi::String name;
    BackendDispatcherHandler handler;
    const void* const* observerVtable;
    InjectedScriptManager* injectedScriptManager;
    FrontendDispatcher* frontendDispatcher;
    DomainBackendDispatcher* backendDispatcher;
    InspectorEnvironment* environment;
    bool isEnabled;
    bool isTracking;
    double collectionStartTime;
};

struct HeapAgentVtable {
    AgentBaseVtable base;
    const void* commands[8];
    void (APS5_VABI *willGarbageCollect)(InspectorHeapAgent*);
    void (APS5_VABI *didGarbageCollect)(InspectorHeapAgent*, CollectionScope scope);
    void (APS5_VABI *dispatchGarbageCollectedEvent)(InspectorHeapAgent*, GarbageCollectionType type, double startTime, double endTime);
};

struct InspectorRuntimeAgent {
    void* const* vtable;
    WtfAbi::String name;
    BackendDispatcherHandler handler;
    InjectedScriptManager* injectedScriptManager;
    void* debugger;
    void* vm;
    bool isEnabled;
    bool isTypeProfilingEnabled;
    bool isControlFlowProfilingEnabled;
};

struct InspectorScriptProfilerAgent {
    void* const* vtable;
    WtfAbi::String name;
    BackendDispatcherHandler handler;
    const void* const* profilingClientVtable;
    FrontendDispatcher* frontendDispatcher;
    DomainBackendDispatcher* backendDispatcher;
    InspectorEnvironment* environment;
    bool isTracking;
    bool isSamplingProfilerEnabled;
    bool isEvaluatingScript;
};

inline constexpr std::ptrdiff_t HeapObserverOffset = 24;
inline constexpr std::ptrdiff_t ProfilingClientOffset = 24;

static_assert(sizeof(InspectorAuditAgent) == 56);
static_assert(offsetof(InspectorAuditAgent, backendDispatcher) == 24);
static_assert(offsetof(InspectorAuditAgent, injectedScriptManager) == 32);
static_assert(offsetof(InspectorAuditAgent, debugger) == 40);
static_assert(offsetof(InspectorAuditAgent, injectedWebInspectorAuditValue) == 48);
static_assert(sizeof(InspectorHeapAgent) == 80);
static_assert(offsetof(InspectorHeapAgent, observerVtable) == HeapObserverOffset);
static_assert(offsetof(InspectorHeapAgent, injectedScriptManager) == 32);
static_assert(offsetof(InspectorHeapAgent, frontendDispatcher) == 40);
static_assert(offsetof(InspectorHeapAgent, backendDispatcher) == 48);
static_assert(offsetof(InspectorHeapAgent, environment) == 56);
static_assert(offsetof(InspectorHeapAgent, isEnabled) == 64);
static_assert(offsetof(InspectorHeapAgent, isTracking) == 65);
static_assert(offsetof(InspectorHeapAgent, collectionStartTime) == 72);
static_assert(offsetof(HeapAgentVtable, willGarbageCollect) == 112);
static_assert(offsetof(HeapAgentVtable, dispatchGarbageCollectedEvent) == 128);
static_assert(sizeof(InspectorRuntimeAgent) == 56);
static_assert(offsetof(InspectorRuntimeAgent, injectedScriptManager) == 24);
static_assert(offsetof(InspectorRuntimeAgent, debugger) == 32);
static_assert(offsetof(InspectorRuntimeAgent, vm) == 40);
static_assert(offsetof(InspectorRuntimeAgent, isEnabled) == 48);
static_assert(offsetof(InspectorRuntimeAgent, isControlFlowProfilingEnabled) == 50);
static_assert(sizeof(InspectorScriptProfilerAgent) == 64);
static_assert(offsetof(InspectorScriptProfilerAgent, profilingClientVtable) == ProfilingClientOffset);
static_assert(offsetof(InspectorScriptProfilerAgent, frontendDispatcher) == 32);
static_assert(offsetof(InspectorScriptProfilerAgent, backendDispatcher) == 40);
static_assert(offsetof(InspectorScriptProfilerAgent, environment) == 48);
static_assert(offsetof(InspectorScriptProfilerAgent, isTracking) == 56);
static_assert(offsetof(InspectorScriptProfilerAgent, isSamplingProfilerEnabled) == 57);
static_assert(offsetof(InspectorScriptProfilerAgent, isEvaluatingScript) == 58);

}  // namespace NKWebKit::InspectorAbi
