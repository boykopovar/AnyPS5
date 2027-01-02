// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/agents/InspectorDebuggerAgent.cpp
/*
 * Copyright (C) 2010-2017 Apple Inc. All rights reserved.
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

// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/debugger/Breakpoint.cpp
/*
 *  Copyright (C) 2008-2020 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/InspectorDebuggerAgentExports.hpp"

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/InspectorFrontendDispatcherExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"
#include "prx/libSceNKWebKit/src/WtfScalarKey.hpp"
#include "prx/libSceNKWebKit/src/WtfStringKey.hpp"

#include <cstdint>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>

namespace {

using NKWebKit::ProgramWebKitVersion;
using NKWebKit::WebKitVersion;
using NKWebKit::InspectorAbi::AgentAt;
using NKWebKit::InspectorAbi::AgentDestructors;
using NKWebKit::InspectorAbi::AsyncCallEntry;
using NKWebKit::InspectorAbi::AsyncCallIdentifier;
using NKWebKit::InspectorAbi::DebuggerAgentVtable;
using NKWebKit::InspectorAbi::DebuggerBreakpointsEntry;
using NKWebKit::InspectorAbi::DebuggerClientOffset;
using NKWebKit::InspectorAbi::DebuggerListenerEntry;
using NKWebKit::InspectorAbi::HandlerOffset;
using NKWebKit::InspectorAbi::InspectorDebuggerAgent;
using NKWebKit::InspectorAbi::InspectorDebuggerAgent610;
using NKWebKit::InspectorAbi::PauseReason;
using NKWebKit::InspectorAbi::ProtocolBreakpointEntry;
using NKWebKit::InspectorAbi::ScriptEntry;
using NKWebKit::JscAbi::Breakpoint;
using NKWebKit::JscAbi::BreakpointsActivatedFlag;
using NKWebKit::JscAbi::IsPausedFlag;
using NKWebKit::JscAbi::SuppressAllPausesFlag;
using NKWebKit::JsonAbi::MakeString;
using NKWebKit::JsonAbi::Object;
using NKWebKit::JsonAbi::RefPtr;
using NKWebKit::WtfAbi::HashTable;
using NKWebKit::WtfAbi::PointerKeyTraits;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringKeyTraits;

struct ScriptTraits {
    using Entry = ScriptEntry;
    using Key = NKWebKit::JscAbi::SourceID;
    static bool IsEmpty(const Entry& entry) { return !entry.sourceID; }
    static bool IsDeleted(const Entry& entry) { return entry.sourceID == std::numeric_limits<Key>::max(); }
};

struct AsyncCallTraits {
    using Entry = AsyncCallEntry;
    using Key = AsyncCallIdentifier;
    static bool IsEmpty(const Entry& entry) { return !entry.identifier.type && !entry.identifier.callback; }
    static bool IsDeleted(const Entry& entry) { return entry.identifier.type == std::numeric_limits<unsigned>::max(); }
};

using ScriptTable = HashTable<ScriptTraits>;
using AsyncCallTable = HashTable<AsyncCallTraits>;
using ListenerTable = HashTable<PointerKeyTraits<DebuggerListenerEntry, &DebuggerListenerEntry::listener>>;
using ProtocolBreakpointTable = HashTable<StringKeyTraits<ProtocolBreakpointEntry, &ProtocolBreakpointEntry::key>>;
using DebuggerBreakpointsTable = HashTable<StringKeyTraits<DebuggerBreakpointsEntry, &DebuggerBreakpointsEntry::key>>;

template<typename TAgent>
TAgent& AgentOf613(TAgent* self, const char* function) {
    TAgent& agent = AgentAt<TAgent>(self);
    if (ProgramWebKitVersion() != WebKitVersion::V613) NotImplemented_nid_no_patch(function);
    return agent;
}

InspectorDebuggerAgent& AgentSince613(InspectorDebuggerAgent* self, const char* function) {
    InspectorDebuggerAgent& agent = AgentAt<InspectorDebuggerAgent>(self);
    if (ProgramWebKitVersion() == WebKitVersion::V610) NotImplemented_nid_no_patch(function);
    return agent;
}

void Destroy(InspectorDebuggerAgent& agent) {
    AgentOf613(&agent, "_ZN9Inspector22InspectorDebuggerAgentD2Ev");
    agent.pauseOnMicrotasksBreakpoint.Reset();
    agent.pauseOnAssertionsBreakpoint.Reset();
    AsyncCallTable{std::exchange(agent.pendingAsyncCalls, nullptr)}.Destroy();
    agent.preBlackboxPauseData = RefPtr<Object>();
    agent.pauseData = RefPtr<Object>();
    agent.continueToLocationBreakpoint.Reset();
    DebuggerBreakpointsTable{std::exchange(agent.debuggerBreakpoints, nullptr)}.Destroy();
    ProtocolBreakpointTable{std::exchange(agent.protocolBreakpoints, nullptr)}.Destroy();
    agent.currentCallStack.Clear();
    ListenerTable{std::exchange(agent.listeners, nullptr)}.Destroy();
    agent.blackboxedURLs.Clear();
    ScriptTable{std::exchange(agent.scripts, nullptr)}.Destroy();
    ReleaseDispatchers(agent.frontendDispatcher, agent.backendDispatcher);
    agent.name.~String();
}

using Destructors = AgentDestructors<InspectorDebuggerAgent, &Destroy>;

void ClearPauseDetails(InspectorDebuggerAgent& agent) {
    if (agent.pauseReason != PauseReason::BlackboxedScript) {
        agent.preBlackboxPauseReason = agent.pauseReason;
        agent.preBlackboxPauseData = std::move(agent.pauseData);
    }
    agent.pauseReason = PauseReason::Other;
    agent.pauseData = RefPtr<Object>();
}

}  // namespace

namespace NKWebKit::JscAbi {

void Release(SourceProvider* provider) {
    if (provider->refCount == 1) provider->vtable->deletingDestructor(provider);
    else --provider->refCount;
}

void Release(Breakpoint* breakpoint) {
    if (--breakpoint->refCount) return;
    breakpoint->~Breakpoint();
    _ZN3WTF8fastFreeEPv(breakpoint);
}

}  // namespace NKWebKit::JscAbi

extern "C" {

void APS5_VABI _ZN9Inspector22InspectorDebuggerAgentD2Ev(InspectorDebuggerAgent* self) {
    Destructors::DestroyAt<0>(self);
}

void APS5_VABI _ZN9Inspector22InspectorDebuggerAgentD1Ev(InspectorDebuggerAgent* self) {
    Destructors::DestroyAt<0>(self);
}

void APS5_VABI _ZN9Inspector22InspectorDebuggerAgentD0Ev(InspectorDebuggerAgent*) {
    GuestFault_nid_no_patch(__func__);
}

void APS5_VABI _ZThn16_N9Inspector22InspectorDebuggerAgentD1Ev(void* handler) {
    Destructors::DestroyAt<HandlerOffset>(handler);
}

void APS5_VABI _ZThn16_N9Inspector22InspectorDebuggerAgentD0Ev(void*) {
    GuestFault_nid_no_patch(__func__);
}

void APS5_VABI _ZThn24_N9Inspector22InspectorDebuggerAgentD1Ev(void* client) {
    Destructors::DestroyAt<DebuggerClientOffset>(client);
}

void APS5_VABI _ZThn24_N9Inspector22InspectorDebuggerAgentD0Ev(void*) {
    GuestFault_nid_no_patch(__func__);
}

bool APS5_VABI _ZNK9Inspector22InspectorDebuggerAgent7enabledEv(const InspectorDebuggerAgent* self) {
    return AgentOf613(self, __func__).isEnabled;
}

bool APS5_VABI _ZNK9Inspector22InspectorDebuggerAgent27pauseOnNextStatementEnabledEv(const InspectorDebuggerAgent* self) {
    return AgentOf613(self, __func__).isPauseScheduled;
}

bool APS5_VABI _ZNK9Inspector22InspectorDebuggerAgent8isPausedEv(const InspectorDebuggerAgent* self) {
    return AgentOf613(self, __func__).debugger->flags & IsPausedFlag;
}

bool APS5_VABI _ZNK9Inspector22InspectorDebuggerAgent17breakpointsActiveEv(const InspectorDebuggerAgent* self) {
    return AgentOf613(self, __func__).debugger->flags & BreakpointsActivatedFlag;
}

void APS5_VABI _ZN9Inspector22InspectorDebuggerAgent20setSuppressAllPausesEb(InspectorDebuggerAgent* self, bool suppress) {
    std::uint16_t& flags = AgentOf613(self, __func__).debugger->flags;
    flags = static_cast<std::uint16_t>(suppress ? flags | SuppressAllPausesFlag : flags & ~SuppressAllPausesFlag);
}

void APS5_VABI _ZN9Inspector22InspectorDebuggerAgent20setPauseOnAssertionsERN3WTF6StringEb(InspectorDebuggerAgent* self, String&, bool enabled) {
    auto& agent = AgentAt<InspectorDebuggerAgent610>(self);
    if (ProgramWebKitVersion() != WebKitVersion::V610) NotImplemented_nid_no_patch(__func__);
    agent.pausesOnAssertionFailures = enabled;
}

bool APS5_VABI _ZN9Inspector22InspectorDebuggerAgent12assertPausedERN3WTF6StringE(InspectorDebuggerAgent* self, String& errorString) {
    const bool is610 = ProgramWebKitVersion() == WebKitVersion::V610;
    if (is610 ? AgentAt<InspectorDebuggerAgent610>(self).pausedGlobalObject : AgentAt<InspectorDebuggerAgent>(self).pausedGlobalObject) return true;
    errorString = MakeString({"Must be paused"});
    return false;
}

void APS5_VABI _ZN9Inspector22InspectorDebuggerAgent17clearPauseDetailsEv(InspectorDebuggerAgent* self) {
    ClearPauseDetails(AgentOf613(self, __func__));
}

void APS5_VABI _ZN9Inspector22InspectorDebuggerAgent24clearAsyncStackTraceDataEv(InspectorDebuggerAgent* self) {
    InspectorDebuggerAgent& agent = AgentOf613(self, __func__);
    AsyncCallTable{std::exchange(agent.pendingAsyncCalls, nullptr)}.Destroy();
    agent.currentAsyncCall.isSet = false;
    reinterpret_cast<const DebuggerAgentVtable*>(agent.vtable)->didClearAsyncStackTraceData(&agent);
}

void APS5_VABI _ZN9Inspector22InspectorDebuggerAgent11addListenerERNS0_8ListenerE(InspectorDebuggerAgent* self, void* listener) {
    InspectorDebuggerAgent& agent = AgentSince613(self, __func__);
    if (!listener) throw std::invalid_argument("null Inspector debugger listener");
    ListenerTable table{agent.listeners};
    table.Add(listener);
    agent.listeners = table.table;
}

void APS5_VABI _ZN9Inspector22InspectorDebuggerAgent14removeListenerERNS0_8ListenerE(InspectorDebuggerAgent* self, void* listener) {
    InspectorDebuggerAgent& agent = AgentSince613(self, __func__);
    ListenerTable table{agent.listeners};
    if (DebuggerListenerEntry* entry = table.Find(listener)) table.Remove(entry);
    agent.listeners = table.table;
}

void APS5_VABI _ZN9Inspector22InspectorDebuggerAgent19failedToParseSourceERKN3WTF6StringES4_iiS4_(InspectorDebuggerAgent* self, const String& url, const String& data, int firstLine, int errorLine, const String& errorMessage) {
    _ZN9Inspector26DebuggerFrontendDispatcher19scriptFailedToParseERKN3WTF6StringES4_iiS4_(AgentSince613(self, __func__).frontendDispatcher, url, data, firstLine, errorLine, errorMessage);
}

void APS5_VABI _ZN9Inspector22InspectorDebuggerAgent21breakpointActionSoundEi(InspectorDebuggerAgent* self, int identifier) {
    _ZN9Inspector26DebuggerFrontendDispatcher25playBreakpointActionSoundEi(AgentSince613(self, __func__).frontendDispatcher, identifier);
}

}
