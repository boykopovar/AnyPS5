// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/agents/InspectorConsoleAgent.h
/*
* Copyright (C) 2014, 2015 Apple Inc. All rights reserved.
* Copyright (C) 2011 Google Inc. All rights reserved.
*
* Redistribution and use in source and binary forms, with or without
* modification, are permitted provided that the following conditions
* are met:
* 1.  Redistributions of source code must retain the above copyright
*     notice, this list of conditions and the following disclaimer.
* 2.  Redistributions in binary form must reproduce the above copyright
*     notice, this list of conditions and the following disclaimer in the
*     documentation and/or other materials provided with the distribution.
*
* THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS'' AND ANY
* EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
* WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
* DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS BE LIABLE FOR ANY
* DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
* (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
* LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
* ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
* (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
* SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
*/

#pragma once

#include "prx/libSceNKWebKit/src/InspectorAgentAbi.hpp"
#include "prx/libSceNKWebKit/src/InspectorConsoleMessageAbi.hpp"

#include <cstddef>

namespace NKWebKit::InspectorAbi {

struct InjectedScriptManager;

struct ConsoleCounter {
    WtfAbi::String label;
    unsigned count;
};

struct ConsoleTimer {
    WtfAbi::String label;
    double startTime;
};

struct InspectorConsoleAgent {
    void* const* vtable;
    WtfAbi::String name;
    BackendDispatcherHandler handler;
    InjectedScriptManager* injectedScriptManager;
    FrontendDispatcher* frontendDispatcher;
    DomainBackendDispatcher* backendDispatcher;
    void* heapAgent;
    JsonAbi::Vector<ConsoleMessage*> messages;
    int expiredMessageCount;
    ConsoleCounter* counters;
    ConsoleTimer* timers;
    bool isEnabled;
};

struct ExpectedLoggingChannels {
    JsonAbi::Ref<JsonAbi::Array> channels;
    bool hasValue;
};

struct ConsoleAgentCommands {
    WtfAbi::ExpectedVoidString (APS5_VABI *enable)(void* self);
    WtfAbi::ExpectedVoidString (APS5_VABI *disable)(void* self);
    WtfAbi::ExpectedVoidString (APS5_VABI *clearMessages)(void* self);
    ExpectedLoggingChannels (APS5_VABI *getLoggingChannels)(void* self);
    WtfAbi::ExpectedVoidString (APS5_VABI *setLoggingChannelLevel)(void* self, int source, int level);
};

struct ConsoleAgentCommands610 {
    void (APS5_VABI *enable)(void* self, WtfAbi::String& error);
    void (APS5_VABI *disable)(void* self, WtfAbi::String& error);
    void (APS5_VABI *clearMessages)(void* self, WtfAbi::String& error);
    void (APS5_VABI *getLoggingChannels)(void* self, WtfAbi::String& error, JsonAbi::RefPtr<JsonAbi::Array>& channels);
    void (APS5_VABI *setLoggingChannelLevel)(void* self, WtfAbi::String& error, const WtfAbi::String& source, const WtfAbi::String& level);
};

static_assert(sizeof(ConsoleCounter) == 16);
static_assert(sizeof(ConsoleTimer) == 16);
static_assert(sizeof(InspectorConsoleAgent) == 104);
static_assert(offsetof(InspectorConsoleAgent, injectedScriptManager) == 24);
static_assert(offsetof(InspectorConsoleAgent, frontendDispatcher) == 32);
static_assert(offsetof(InspectorConsoleAgent, backendDispatcher) == 40);
static_assert(offsetof(InspectorConsoleAgent, heapAgent) == 48);
static_assert(offsetof(InspectorConsoleAgent, messages) == 56);
static_assert(offsetof(InspectorConsoleAgent, expiredMessageCount) == 72);
static_assert(offsetof(InspectorConsoleAgent, counters) == 80);
static_assert(offsetof(InspectorConsoleAgent, timers) == 88);
static_assert(offsetof(InspectorConsoleAgent, isEnabled) == 96);
static_assert(sizeof(ExpectedLoggingChannels) == 16);
static_assert(offsetof(ExpectedLoggingChannels, hasValue) == 8);
static_assert(sizeof(AgentVtable<ConsoleAgentCommands>) == 176);
static_assert(sizeof(AgentVtable<ConsoleAgentCommands610>) == 176);

}  // namespace NKWebKit::InspectorAbi
