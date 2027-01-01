// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/agents/InspectorDebuggerAgent.h
/*
 * Copyright (C) 2010, 2013, 2015-2016 Apple Inc. All rights reserved.
 * Copyright (C) 2010, 2011 Google Inc. All rights reserved.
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

// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/debugger/Breakpoint.h
/*
 * Copyright (C) 2013-2019 Apple Inc. All rights reserved.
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

// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/debugger/Debugger.h
/*
 *  Copyright (C) 1999-2001 Harri Porten (porten@kde.org)
 *  Copyright (C) 2001 Peter Kelly (pmk@post.com)
 *  Copyright (C) 2008, 2009, 2013, 2014 Apple Inc. All rights reserved.
 *
 *  This library is free software; you can redistribute it and/or
 *  modify it under the terms of the GNU Lesser General Public
 *  License as published by the Free Software Foundation; either
 *  version 2 of the License, or (at your option) any later version.
 *
 *  This library is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *  Lesser General Public License for more details.
 *
 *  You should have received a copy of the GNU Lesser General Public
 *  License along with this library; if not, write to the Free Software
 *  Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 */

// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/parser/SourceProvider.h
/*
 * Copyright (C) 2008-2021 Apple Inc. All rights reserved.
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

#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/InspectorAgentAbi.hpp"
#include "prx/libSceNKWebKit/src/InspectorCallStackAbi.hpp"
#include "prx/libSceNKWebKit/src/JscStrongHandle.hpp"
#include "prx/libSceNKWebKit/src/WtfOwnership.hpp"

#include <cstddef>
#include <cstdint>

namespace NKWebKit::JscAbi {

using SourceID = std::uint32_t;

struct SourceProvider;

struct SourceProviderVtable {
    void (APS5_VABI *completeDestructor)(SourceProvider*);
    void (APS5_VABI *deletingDestructor)(SourceProvider*);
};

struct SourceProvider {
    const SourceProviderVtable* vtable;
    unsigned refCount;
};

struct BreakpointAction {
    std::uint8_t type;
    WtfAbi::String data;
    int identifier;
    bool emulateUserGesture;
};

struct Breakpoint {
    unsigned refCount;
    std::uint64_t identifier;
    SourceID sourceID;
    unsigned lineNumber;
    unsigned columnNumber;
    bool isResolved;
    WtfAbi::String condition;
    WtfAbi::OwnedVector<BreakpointAction> actions;
    bool autoContinue;
    std::size_t ignoreCount;
    std::size_t hitCount;
};

struct Debugger {
    const void* const* vtable;
    void* vm;
    void* globalObjects;
    void* parseData;
    void* blackboxedScripts;
    std::uint16_t flags;
};

void Release(SourceProvider* provider);
void Release(Breakpoint* breakpoint);

inline constexpr unsigned IsPausedFlag = 1U << 4;
inline constexpr unsigned BreakpointsActivatedFlag = 1U << 5;
inline constexpr unsigned SuppressAllPausesFlag = 1U << 7;

static_assert(sizeof(SourceProviderVtable) == 16);
static_assert(offsetof(SourceProvider, refCount) == 8);
static_assert(sizeof(BreakpointAction) == 24);
static_assert(offsetof(BreakpointAction, data) == 8);
static_assert(offsetof(BreakpointAction, identifier) == 16);
static_assert(offsetof(BreakpointAction, emulateUserGesture) == 20);
static_assert(sizeof(Breakpoint) == 80);
static_assert(offsetof(Breakpoint, identifier) == 8);
static_assert(offsetof(Breakpoint, sourceID) == 16);
static_assert(offsetof(Breakpoint, lineNumber) == 20);
static_assert(offsetof(Breakpoint, columnNumber) == 24);
static_assert(offsetof(Breakpoint, isResolved) == 28);
static_assert(offsetof(Breakpoint, condition) == 32);
static_assert(offsetof(Breakpoint, actions) == 40);
static_assert(offsetof(Breakpoint, autoContinue) == 56);
static_assert(offsetof(Breakpoint, ignoreCount) == 64);
static_assert(offsetof(Breakpoint, hitCount) == 72);
static_assert(offsetof(Debugger, vm) == 8);
static_assert(offsetof(Debugger, flags) == 40);

}  // namespace NKWebKit::JscAbi

namespace NKWebKit::InspectorAbi {

struct InjectedScriptManager;

struct ScriptEntry {
    JscAbi::SourceID sourceID;
    WtfAbi::String url;
    WtfAbi::String source;
    WtfAbi::String sourceURL;
    WtfAbi::String sourceMappingURL;
    WtfAbi::Held<JscAbi::SourceProvider> sourceProvider;
    int startLine;
    int startColumn;
    int endLine;
    int endColumn;
    bool isContentScript;
};

struct BlackboxedURL {
    WtfAbi::String url;
    bool isCaseSensitive;
    bool isRegex;
};

struct DebuggerListenerEntry {
    void* listener;
};

struct ProtocolBreakpointEntry {
    WtfAbi::String key;
    WtfAbi::String identifier;
    WtfAbi::String url;
    bool isRegex;
    unsigned lineNumber;
    unsigned columnNumber;
    WtfAbi::String condition;
    WtfAbi::OwnedVector<JscAbi::BreakpointAction> actions;
    bool autoContinue;
    std::size_t ignoreCount;
};

struct DebuggerBreakpointsEntry {
    WtfAbi::String key;
    WtfAbi::OwnedVector<WtfAbi::Held<JscAbi::Breakpoint>> breakpoints;
};

struct AsyncCallIdentifier {
    unsigned type;
    int callback;
};

struct AsyncCallEntry {
    AsyncCallIdentifier identifier;
    WtfAbi::Held<AsyncStackTrace> stackTrace;
};

struct CurrentAsyncCall {
    AsyncCallIdentifier identifier;
    bool isSet;
};

enum class PauseReason : int {
    Other = 74,
    BlackboxedScript = 256
};

struct InspectorDebuggerAgent {
    void* const* vtable;
    WtfAbi::String name;
    BackendDispatcherHandler handler;
    const void* const* clientVtable;
    const void* const* observerVtable;
    FrontendDispatcher* frontendDispatcher;
    DomainBackendDispatcher* backendDispatcher;
    JscAbi::Debugger* debugger;
    InjectedScriptManager* injectedScriptManager;
    ScriptEntry* scripts;
    WtfAbi::OwnedVector<BlackboxedURL> blackboxedURLs;
    DebuggerListenerEntry* listeners;
    void* pausedGlobalObject;
    JscAbi::Strong currentCallStack;
    ProtocolBreakpointEntry* protocolBreakpoints;
    DebuggerBreakpointsEntry* debuggerBreakpoints;
    std::uint64_t nextDebuggerBreakpointID;
    WtfAbi::Held<JscAbi::Breakpoint> continueToLocationBreakpoint;
    int conditionToDispatchResumed;
    PauseReason pauseReason;
    JsonAbi::RefPtr<JsonAbi::Object> pauseData;
    PauseReason preBlackboxPauseReason;
    JsonAbi::RefPtr<JsonAbi::Object> preBlackboxPauseData;
    AsyncCallEntry* pendingAsyncCalls;
    CurrentAsyncCall currentAsyncCall;
    int asyncStackTraceDepth;
    WtfAbi::Held<JscAbi::Breakpoint> pauseOnAssertionsBreakpoint;
    WtfAbi::Held<JscAbi::Breakpoint> pauseOnMicrotasksBreakpoint;
    bool isEnabled;
    bool enablePauseWhenIdle;
    bool pauseForInternalScripts;
    bool isPauseScheduled;
    bool didPauseStopwatch;
    bool hasExceptionValue;
    bool isIdleCallbackRegistered;
};

struct InspectorDebuggerAgent610 {
    unsigned char fieldsBefore[96];
    void* pausedGlobalObject;
    unsigned char fieldsBetween[98];
    bool pausesOnAssertionFailures;
};

struct DebuggerAgentVtable {
    AgentBaseVtable base;
    const void* functions[41];
    void (APS5_VABI *didClearAsyncStackTraceData)(InspectorDebuggerAgent*);
};

inline constexpr std::ptrdiff_t DebuggerClientOffset = 24;

static_assert(sizeof(ScriptEntry) == 72);
static_assert(offsetof(ScriptEntry, url) == 8);
static_assert(offsetof(ScriptEntry, sourceProvider) == 40);
static_assert(offsetof(ScriptEntry, startLine) == 48);
static_assert(offsetof(ScriptEntry, isContentScript) == 64);
static_assert(sizeof(BlackboxedURL) == 16);
static_assert(sizeof(DebuggerListenerEntry) == 8);
static_assert(sizeof(ProtocolBreakpointEntry) == 80);
static_assert(offsetof(ProtocolBreakpointEntry, lineNumber) == 28);
static_assert(offsetof(ProtocolBreakpointEntry, condition) == 40);
static_assert(offsetof(ProtocolBreakpointEntry, actions) == 48);
static_assert(offsetof(ProtocolBreakpointEntry, ignoreCount) == 72);
static_assert(sizeof(DebuggerBreakpointsEntry) == 24);
static_assert(sizeof(AsyncCallIdentifier) == 8);
static_assert(sizeof(AsyncCallEntry) == 16);
static_assert(sizeof(CurrentAsyncCall) == 12);
static_assert(offsetof(CurrentAsyncCall, isSet) == 8);
static_assert(sizeof(InspectorDebuggerAgent) == 232);
static_assert(offsetof(InspectorDebuggerAgent, clientVtable) == DebuggerClientOffset);
static_assert(offsetof(InspectorDebuggerAgent, frontendDispatcher) == 40);
static_assert(offsetof(InspectorDebuggerAgent, debugger) == 56);
static_assert(offsetof(InspectorDebuggerAgent, injectedScriptManager) == 64);
static_assert(offsetof(InspectorDebuggerAgent, scripts) == 72);
static_assert(offsetof(InspectorDebuggerAgent, listeners) == 96);
static_assert(offsetof(InspectorDebuggerAgent, pausedGlobalObject) == 104);
static_assert(offsetof(InspectorDebuggerAgent, currentCallStack) == 112);
static_assert(offsetof(InspectorDebuggerAgent, continueToLocationBreakpoint) == 144);
static_assert(offsetof(InspectorDebuggerAgent, pauseReason) == 156);
static_assert(offsetof(InspectorDebuggerAgent, pauseData) == 160);
static_assert(offsetof(InspectorDebuggerAgent, preBlackboxPauseReason) == 168);
static_assert(offsetof(InspectorDebuggerAgent, preBlackboxPauseData) == 176);
static_assert(offsetof(InspectorDebuggerAgent, pendingAsyncCalls) == 184);
static_assert(offsetof(InspectorDebuggerAgent, currentAsyncCall) == 192);
static_assert(offsetof(InspectorDebuggerAgent, asyncStackTraceDepth) == 204);
static_assert(offsetof(InspectorDebuggerAgent, pauseOnAssertionsBreakpoint) == 208);
static_assert(offsetof(InspectorDebuggerAgent, pauseOnMicrotasksBreakpoint) == 216);
static_assert(offsetof(InspectorDebuggerAgent, isEnabled) == 224);
static_assert(offsetof(InspectorDebuggerAgent, isPauseScheduled) == 227);
static_assert(offsetof(InspectorDebuggerAgent, isIdleCallbackRegistered) == 230);
static_assert(offsetof(InspectorDebuggerAgent610, pausedGlobalObject) == 96);
static_assert(offsetof(InspectorDebuggerAgent610, pausesOnAssertionFailures) == 202);
static_assert(offsetof(DebuggerAgentVtable, didClearAsyncStackTraceData) == 376);

}  // namespace NKWebKit::InspectorAbi
