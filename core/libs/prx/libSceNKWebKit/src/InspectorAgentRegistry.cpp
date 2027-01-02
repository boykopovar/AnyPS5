// Derived from Sony PS5 WebKit 11.x revision 80f77e94c6, Source/JavaScriptCore/inspector/InspectorAgentRegistry.cpp
/*
 * Copyright (C) 2013, 2015 Apple Inc. All rights reserved.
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

// Derived from Sony PS5 WebKit 11.x revision 80f77e94c6, Source/JavaScriptCore/inspector/InspectorAgentRegistry.h
/*
 * Copyright (C) 2013, 2015 Apple Inc. All rights reserved.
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

// Derived from Sony PS5 WebKit 11.x revision 80f77e94c6, Source/JavaScriptCore/inspector/InspectorAgentBase.h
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

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/InspectorFrontendRouterExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <cerrno>
#include <stdexcept>
#include <vector>

namespace {

using NKWebKit::InspectorAbi::AgentRegistry;
using NKWebKit::InspectorAbi::BackendDispatcher;
using NKWebKit::InspectorAbi::DisconnectReason;
using NKWebKit::InspectorAbi::FrontendRouter;
using NKWebKit::InspectorAbi::InspectorAgentBase;

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

template<typename T>
T ReadGuest(const T* source, const char* caller) {
    T value{};
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        GuestFault_nid_no_patch(caller);
    return value;
}

template<typename T>
void WriteGuest(T* destination, const T& value, const char* caller) {
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value)))
        GuestFault_nid_no_patch(caller);
}

AgentRegistry* RequireRegistry(AgentRegistry* self) {
    if (!self) throw std::invalid_argument("null Inspector::AgentRegistry");
    return self;
}

InspectorAgentBase* RequireAgent(InspectorAgentBase* agent) {
    if (!agent) throw std::invalid_argument("null Inspector::InspectorAgentBase");
    return agent;
}

const void* AgentSlot(InspectorAgentBase* agent, std::size_t slot, const char* caller) {
    const void* const* const vtable = ReadGuest(&RequireAgent(agent)->vtable, caller);
    if (!vtable) GuestFault_nid_no_patch(caller);
    return ReadGuest(&vtable[slot], caller);
}

std::vector<InspectorAgentBase*> SnapshotAgents(const AgentRegistry* registry, const char* caller) {
    const unsigned size = ReadGuest(&registry->size, caller);
    std::vector<InspectorAgentBase*> agents;
    if (!size) return agents;
    InspectorAgentBase* const* const buffer = ReadGuest(&registry->buffer, caller);
    if (!buffer) GuestFault_nid_no_patch(caller);
    agents.reserve(size);
    for (unsigned i = 0; i < size; ++i) agents.push_back(RequireAgent(ReadGuest(&buffer[i], caller)));
    return agents;
}

void DidCreateFrontendAndBackend(InspectorAgentBase* agent, FrontendRouter* frontendRouter, BackendDispatcher* backendDispatcher, const char* caller) {
    using Function = void (APS5_VABI*)(InspectorAgentBase*, FrontendRouter*, BackendDispatcher*);
    reinterpret_cast<Function>(const_cast<void*>(AgentSlot(agent, 2, caller)))(agent, frontendRouter, backendDispatcher);
}

void WillDestroyFrontendAndBackend(InspectorAgentBase* agent, DisconnectReason reason, const char* caller) {
    using Function = void (APS5_VABI*)(InspectorAgentBase*, DisconnectReason);
    reinterpret_cast<Function>(const_cast<void*>(AgentSlot(agent, 3, caller)))(agent, reason);
}

void DiscardValues(InspectorAgentBase* agent, const char* caller) {
    using Function = void (APS5_VABI*)(InspectorAgentBase*);
    reinterpret_cast<Function>(const_cast<void*>(AgentSlot(agent, 4, caller)))(agent);
}

void DiscardAgent(InspectorAgentBase* agent, const char* caller) {
    using Function = void (APS5_VABI*)(InspectorAgentBase*);
    reinterpret_cast<Function>(const_cast<void*>(AgentSlot(agent, 5, caller)))(agent);
}

void DeleteAgent(InspectorAgentBase* agent, const char* caller) {
    using Function = void (APS5_VABI*)(InspectorAgentBase*);
    reinterpret_cast<Function>(const_cast<void*>(AgentSlot(agent, 1, caller)))(agent);
}

void Destroy(AgentRegistry* registry, const char* caller) {
    RequireRegistry(registry);
    const auto agents = SnapshotAgents(registry, caller);
    InspectorAgentBase** const buffer = ReadGuest(&registry->buffer, caller);
    for (InspectorAgentBase* agent : agents) DiscardAgent(agent, caller);
    for (InspectorAgentBase* agent : agents) DeleteAgent(agent, caller);
    if (buffer) _ZN3WTF8fastFreeEPv(buffer);
    InspectorAgentBase** const nullBuffer = nullptr;
    const unsigned zero = 0;
    WriteGuest(&registry->buffer, nullBuffer, caller);
    WriteGuest(&registry->capacity, zero, caller);
}

}

extern "C" {

void APS5_VABI _ZN9Inspector13AgentRegistryC2Ev(AgentRegistry* self) {
    RequireRegistry(self);
    InspectorAgentBase** const nullBuffer = nullptr;
    const unsigned zero = 0;
    WriteGuest(&self->buffer, nullBuffer, __func__);
    WriteGuest(&self->capacity, zero, __func__);
    WriteGuest(&self->size, zero, __func__);
}

void APS5_VABI _ZN9Inspector13AgentRegistryD1Ev(AgentRegistry* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN9Inspector13AgentRegistryD2Ev(AgentRegistry* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN9Inspector13AgentRegistry13discardValuesEv(AgentRegistry* self) {
    const auto agents = SnapshotAgents(RequireRegistry(self), __func__);
    for (InspectorAgentBase* agent : agents) DiscardValues(agent, __func__);
}

void APS5_VABI _ZN9Inspector13AgentRegistry27didCreateFrontendAndBackendEPNS_14FrontendRouterEPNS_17BackendDispatcherE(AgentRegistry* self, FrontendRouter* frontendRouter, BackendDispatcher* backendDispatcher) {
    const auto agents = SnapshotAgents(RequireRegistry(self), __func__);
    for (InspectorAgentBase* agent : agents) DidCreateFrontendAndBackend(agent, frontendRouter, backendDispatcher, __func__);
}

void APS5_VABI _ZN9Inspector13AgentRegistry29willDestroyFrontendAndBackendENS_16DisconnectReasonE(AgentRegistry* self, DisconnectReason reason) {
    const auto agents = SnapshotAgents(RequireRegistry(self), __func__);
    for (InspectorAgentBase* agent : agents) WillDestroyFrontendAndBackend(agent, reason, __func__);
}

}
