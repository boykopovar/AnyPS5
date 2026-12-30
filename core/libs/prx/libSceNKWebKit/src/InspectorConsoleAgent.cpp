// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/agents/InspectorConsoleAgent.cpp
/*
 * Copyright (C) 2014-2019 Apple Inc. All rights reserved.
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

// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/ConsoleMessage.cpp
/*
 * Copyright (C) 2007, 2008, 2014, 2015 Apple Inc. All rights reserved.
 * Copyright (C) 2008 Matt Lilek <webkit@mattlilek.com>
 * Copyright (C) 2009, 2010 Google Inc. All rights reserved.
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

// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/ScriptCallStack.cpp
/*
 * Copyright (C) 2014 Apple Inc. All rights reserved.
 * Copyright (c) 2008, Google Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/InspectorConsoleAgentExports.hpp"

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/InspectorCallStackExports.hpp"
#include "prx/libSceNKWebKit/include/InspectorConsoleMessageExports.hpp"
#include "prx/libSceNKWebKit/include/InspectorProtocolExports.hpp"
#include "prx/libSceNKWebKit/include/JsonExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/InspectorFrontendEvents.hpp"
#include "prx/libSceNKWebKit/src/InspectorInjectedScriptAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"
#include "prx/libSceNKWebKit/src/WtfStringKey.hpp"

#include <array>
#include <new>
#include <string>
#include <string_view>
#include <utility>

namespace {

using NKWebKit::InspectorAbi::AgentAt;
using NKWebKit::InspectorAbi::AgentBaseVtable;
using NKWebKit::InspectorAbi::AgentContext;
using NKWebKit::InspectorAbi::AgentDestructors;
using NKWebKit::InspectorAbi::BackendDispatcher;
using NKWebKit::InspectorAbi::ConsoleAgentCommands;
using NKWebKit::InspectorAbi::ConsoleAgentCommands610;
using NKWebKit::InspectorAbi::ConsoleCounter;
using NKWebKit::InspectorAbi::ConsoleMessage;
using NKWebKit::InspectorAbi::ConsoleTimer;
using NKWebKit::InspectorAbi::DisconnectReason;
using NKWebKit::InspectorAbi::ExpectedLoggingChannels;
using NKWebKit::InspectorAbi::FrontendRouter;
using NKWebKit::InspectorAbi::HandlerOffset;
using NKWebKit::InspectorAbi::IgnoreAgentEvent;
using NKWebKit::InspectorAbi::InspectorConsoleAgent;
using NKWebKit::InspectorAbi::MakeAgentVtable;
using NKWebKit::InspectorAbi::MakeObject;
using NKWebKit::InspectorAbi::SendEvent;
using NKWebKit::InspectorAbi::StoreError;
using NKWebKit::JsonAbi::Array;
using NKWebKit::JsonAbi::MakeString;
using NKWebKit::JsonAbi::Object;
using NKWebKit::JsonAbi::Ref;
using NKWebKit::JsonAbi::RefPtr;
using NKWebKit::JsonAbi::Value;
using NKWebKit::JsonAbi::Vector;
using NKWebKit::WtfAbi::ExpectedVoidString;
using NKWebKit::WtfAbi::HashTable;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringKeyTraits;

using CounterTable = HashTable<StringKeyTraits<ConsoleCounter, &ConsoleCounter::label>>;
using TimerTable = HashTable<StringKeyTraits<ConsoleTimer, &ConsoleTimer::label>>;

constexpr std::array<std::string_view, 17> SourceNames = {
    "xml", "javascript", "network", "console-api", "storage", "appcache", "rendering", "css", "security",
    "content-blocker", "media", "mediasource", "webrtc", "itp-debug", "private-click-measurement", "payment-request", "other"};
constexpr std::array<std::string_view, 14> TypeNames = {
    "log", "dir", "dirxml", "table", "trace", "startGroup", "startGroupCollapsed", "endGroup", "clear", "assert", "timing", "profile", "profileEnd", "image"};
constexpr std::array<std::string_view, 5> LevelNames = {"log", "warning", "error", "debug", "info"};

constexpr std::uint8_t AdClickAttributionSource610 = 14;
constexpr std::uint8_t OtherSource610 = 15;
constexpr std::uint8_t NetworkSource = 2;
constexpr std::uint8_t OtherSource = 16;
constexpr std::uint8_t WarningLevel = 1;

template<std::size_t TCount>
std::string_view NameAt(const std::array<std::string_view, TCount>& names, std::uint8_t index, std::string_view fallback) {
    return index < names.size() ? names[index] : fallback;
}

bool IsWebKit610() { return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610; }

std::string_view SourceName(std::uint8_t source) {
    if (IsWebKit610() && source == AdClickAttributionSource610) return "ad-click-attribution";
    if (IsWebKit610() && source == OtherSource610) return "other";
    return NameAt(SourceNames, source, "other");
}

template<typename TValue>
RefPtr<Value> Optional(Ref<TValue>&& value) {
    return RefPtr<Value>::Adopt(value.Leak());
}

void AddToFrontend(const InspectorConsoleAgent& agent, const ConsoleMessage& message) {
    const bool hasScriptValues = _ZNK9Inspector14ConsoleMessage13argumentCountEv(&message) || message.logValueCount;
    if (hasScriptValues && CanUseInjectedScript(*agent.injectedScriptManager, _ZNK9Inspector14ConsoleMessage12globalObjectEv(&message))) NotImplemented_nid_no_patch(__func__);
    RefPtr<Value> requestId;
    if (message.source == NetworkSource && message.requestId.impl && message.requestId.impl->length) requestId = Optional(_ZN3WTF8JSONImpl5Value6createERKNS_6StringE(message.requestId));
    RefPtr<Value> stackTrace;
    if (message.callStack) stackTrace = Optional(_ZNK9Inspector15ScriptCallStack19buildInspectorArrayEv(message.callStack));
    SendEvent(agent.frontendDispatcher, "Console.messageAdded", {{"message", MakeObject({
        {"source", SourceName(message.source)},
        {"level", NameAt(LevelNames, message.level, "log")},
        {"text", message.message},
        {"type", NameAt(TypeNames, message.type, "log")},
        {"line", static_cast<int>(message.line)},
        {"column", static_cast<int>(message.column)},
        {"url", message.url},
        {"repeatCount", static_cast<int>(message.repeatCount)},
        {"networkRequestId", std::move(requestId)},
        {"stackTrace", std::move(stackTrace)}})}});
}

struct TakenMessages {
    Vector<ConsoleMessage*> messages;

    explicit TakenMessages(InspectorConsoleAgent& agent) : messages(std::exchange(agent.messages, {})) {}
    TakenMessages(const TakenMessages&) = delete;
    TakenMessages& operator=(const TakenMessages&) = delete;
    ~TakenMessages() {
        for (unsigned i = 0; i < messages.size; ++i) {
            if (!messages.buffer[i]) continue;
            _ZN9Inspector14ConsoleMessageD1Ev(messages.buffer[i]);
            _ZN3WTF8fastFreeEPv(messages.buffer[i]);
        }
        if (messages.buffer) _ZN3WTF8fastFreeEPv(messages.buffer);
    }
};

void DiscardMessages(InspectorConsoleAgent& agent) {
    { const TakenMessages discarded(agent); }
    agent.expiredMessageCount = 0;
}

void ClearLabels(InspectorConsoleAgent& agent) {
    TimerTable{std::exchange(agent.timers, nullptr)}.Destroy();
    CounterTable{std::exchange(agent.counters, nullptr)}.Destroy();
}

void Destroy(InspectorConsoleAgent& agent) {
    ClearLabels(agent);
    DiscardMessages(agent);
    ReleaseDispatchers(agent.frontendDispatcher, agent.backendDispatcher);
    agent.name.~String();
}

using ConsoleDestructors = AgentDestructors<InspectorConsoleAgent, &Destroy>;

void APS5_VABI IgnoreFrontendAndBackend(void*, FrontendRouter*, BackendDispatcher*) {}

void APS5_VABI WillDestroyFrontendAndBackend(void* self, DisconnectReason) {
    AgentAt<InspectorConsoleAgent>(self).isEnabled = false;
}

void APS5_VABI DiscardValues(void* self) {
    DiscardMessages(AgentAt<InspectorConsoleAgent>(self));
}

void SendExpiredMessage(const InspectorConsoleAgent& agent) {
    ConsoleMessage message{};
    message.source = IsWebKit610() ? OtherSource610 : OtherSource;
    message.level = WarningLevel;
    const std::string count = std::to_string(agent.expiredMessageCount);
    message.message = MakeString({std::string_view(count), " console messages are not shown."});
    message.repeatCount = 1;
    AddToFrontend(agent, message);
}

template<std::ptrdiff_t TOffset>
ExpectedVoidString APS5_VABI Enable(void* self) {
    InspectorConsoleAgent& agent = AgentAt<InspectorConsoleAgent>(self, TOffset);
    if (agent.isEnabled) return {};
    agent.isEnabled = true;
    if (agent.expiredMessageCount) SendExpiredMessage(agent);
    const TakenMessages taken(agent);
    for (unsigned i = 0; i < taken.messages.size; ++i) AddToFrontend(agent, *taken.messages.buffer[i]);
    return {};
}

template<std::ptrdiff_t TOffset>
ExpectedVoidString APS5_VABI Disable(void* self) {
    AgentAt<InspectorConsoleAgent>(self, TOffset).isEnabled = false;
    return {};
}

template<std::ptrdiff_t TOffset>
ExpectedVoidString APS5_VABI ClearMessages(void* self) {
    InspectorConsoleAgent& agent = AgentAt<InspectorConsoleAgent>(self, TOffset);
    DiscardMessages(agent);
    if (HasInjectedScripts(*agent.injectedScriptManager)) NotImplemented_nid_no_patch(__func__);
    if (agent.isEnabled) SendEvent(agent.frontendDispatcher, "Console.messagesCleared");
    return {};
}

ExpectedLoggingChannels APS5_VABI GetLoggingChannels(void*) {
    return {_ZN3WTF8JSONImpl5Array6createEv(), true};
}

ExpectedVoidString APS5_VABI SetLoggingChannelLevel(void*, int, int) {
    return ExpectedVoidString(MakeString({"Not supported"}));
}

template<std::ptrdiff_t TOffset>
constexpr ConsoleAgentCommands CommandsAt = {&Enable<TOffset>, &Disable<TOffset>, &ClearMessages<TOffset>, &GetLoggingChannels, &SetLoggingChannelLevel};

template<std::ptrdiff_t TOffset>
constexpr ConsoleAgentCommands610 CommandsAt610 = {
    [](void* self, String&) APS5_VABI { Enable<TOffset>(self); },
    [](void* self, String&) APS5_VABI { Disable<TOffset>(self); },
    [](void* self, String&) APS5_VABI { ClearMessages<TOffset>(self); },
    [](void*, String&, RefPtr<Array>& channels) APS5_VABI { channels = RefPtr<Array>::Adopt(_ZN3WTF8JSONImpl5Array6createEv().Leak()); },
    [](void*, String& error, const String&, const String&) APS5_VABI { StoreError(error, SetLoggingChannelLevel(nullptr, 0, 0)); }};

constexpr AgentBaseVtable BaseVtable = {&ConsoleDestructors::DestroyAt<0>, &ConsoleDestructors::DeleteAt<0>, &IgnoreFrontendAndBackend, &WillDestroyFrontendAndBackend, &DiscardValues, IgnoreAgentEvent};
constexpr auto ConsoleAgentVtable = MakeAgentVtable<ConsoleDestructors>(BaseVtable, CommandsAt<0>, CommandsAt<HandlerOffset>);
constexpr auto ConsoleAgentVtable610 = MakeAgentVtable<ConsoleDestructors>(BaseVtable, CommandsAt610<0>, CommandsAt610<HandlerOffset>);

template<typename TCommands>
const TCommands& CommandsOf(const InspectorConsoleAgent& agent) {
    return *reinterpret_cast<const TCommands*>(reinterpret_cast<const AgentBaseVtable*>(agent.vtable) + 1);
}

void CallClearMessages(InspectorConsoleAgent& agent) {
    if (IsWebKit610()) {
        String ignored;
        CommandsOf<ConsoleAgentCommands610>(agent).clearMessages(&agent, ignored);
        return;
    }
    const ExpectedVoidString ignored = CommandsOf<ConsoleAgentCommands>(agent).clearMessages(&agent);
}

}  // namespace

extern "C" {

void APS5_VABI _ZN9Inspector21InspectorConsoleAgentC2ERNS_12AgentContextE(InspectorConsoleAgent* self, AgentContext& context) {
    InspectorConsoleAgent& agent = AgentAt<InspectorConsoleAgent>(self);
    ConstructAgentBase(agent, "Console", ConsoleAgentVtable610, ConsoleAgentVtable);
    agent.injectedScriptManager = static_cast<NKWebKit::InspectorAbi::InjectedScriptManager*>(context.injectedScriptManager);
    agent.frontendDispatcher = NKWebKit::InspectorAbi::MakeFrontendDispatcher(*context.frontendRouter);
    agent.backendDispatcher = _ZN9Inspector24ConsoleBackendDispatcher6createERNS_17BackendDispatcherEPNS_31ConsoleBackendDispatcherHandlerE(*context.backendDispatcher, &agent.handler).Leak();
    agent.heapAgent = nullptr;
    agent.messages = {};
    agent.expiredMessageCount = 0;
    agent.counters = nullptr;
    agent.timers = nullptr;
    agent.isEnabled = false;
}

void APS5_VABI _ZN9Inspector21InspectorConsoleAgentC1ERNS_12AgentContextE(InspectorConsoleAgent* self, AgentContext& context) {
    _ZN9Inspector21InspectorConsoleAgentC2ERNS_12AgentContextE(self, context);
}

void APS5_VABI _ZN9Inspector21InspectorConsoleAgentD2Ev(InspectorConsoleAgent* self) {
    ConsoleDestructors::DestroyAt<0>(self);
}

void APS5_VABI _ZN9Inspector21InspectorConsoleAgentD1Ev(InspectorConsoleAgent* self) {
    ConsoleDestructors::DestroyAt<0>(self);
}

void APS5_VABI _ZN9Inspector21InspectorConsoleAgentD0Ev(InspectorConsoleAgent* self) {
    ConsoleDestructors::DeleteAt<0>(self);
}

void APS5_VABI _ZThn16_N9Inspector21InspectorConsoleAgentD1Ev(void* handler) {
    ConsoleDestructors::DestroyAt<HandlerOffset>(handler);
}

void APS5_VABI _ZThn16_N9Inspector21InspectorConsoleAgentD0Ev(void* handler) {
    ConsoleDestructors::DeleteAt<HandlerOffset>(handler);
}

void APS5_VABI _ZN9Inspector21InspectorConsoleAgent29willDestroyFrontendAndBackendENS_16DisconnectReasonE(InspectorConsoleAgent* self, DisconnectReason reason) {
    WillDestroyFrontendAndBackend(self, reason);
}

void APS5_VABI _ZN9Inspector21InspectorConsoleAgent13discardValuesEv(InspectorConsoleAgent* self) {
    DiscardValues(self);
}

bool APS5_VABI _ZNK9Inspector21InspectorConsoleAgent7enabledEv(const InspectorConsoleAgent* self) {
    return AgentAt<const InspectorConsoleAgent>(self).isEnabled;
}

bool APS5_VABI _ZNK9Inspector21InspectorConsoleAgent22developerExtrasEnabledEv(const InspectorConsoleAgent* self) {
    const auto* environment = AgentAt<const InspectorConsoleAgent>(self).injectedScriptManager->environment;
    return environment->vtable->developerExtrasEnabled(environment);
}

void APS5_VABI _ZN9Inspector21InspectorConsoleAgent5resetEv(InspectorConsoleAgent* self) {
    InspectorConsoleAgent& agent = AgentAt<InspectorConsoleAgent>(self);
    CallClearMessages(agent);
    ClearLabels(agent);
}

}
