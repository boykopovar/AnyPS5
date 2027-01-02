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

// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/ScriptArguments.cpp
/*
 * Copyright (C) 2014-2018 Apple Inc. All rights reserved.
 * Copyright (c) 2010 Google Inc. All rights reserved.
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

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/InspectorConsoleMessageExports.hpp"

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"

#include <cerrno>
#include <stdexcept>
#include <utility>

namespace {

using NKWebKit::InspectorAbi::ConsoleMessage;
using NKWebKit::InspectorAbi::ScriptArguments;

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

void RequireWritable(void* destination, std::size_t size, const char* caller) {
    const ErrnoGuard saved;
    const GuestArena::HostWrite guard(destination, size);
    if (!guard.Open() || !GuestWritable_nid_no_patch(destination, size))
        GuestFault_nid_no_patch(caller);
}

std::uint64_t ReadStrongValue(const NKWebKit::JscAbi::Strong* strong, const char* caller) {
    std::uint64_t* const slot = ReadGuest(&strong->slot, caller);
    return slot ? ReadGuest(slot, caller) : 0;
}

template<typename TObject>
TObject* RequireObject(TObject* object) {
    if (!object) throw std::invalid_argument("null Inspector console object");
    return object;
}

template<typename TElement>
void DestroyVector(TElement*& buffer, unsigned size, const char* caller) {
    TElement* const elements = ReadGuest(&buffer, caller);
    TElement* const nullElements = nullptr;
    WriteGuest(&buffer, nullElements, caller);
    if (size) {
        if (!elements) GuestFault_nid_no_patch(caller);
        RequireWritable(elements, static_cast<std::size_t>(size) * sizeof(TElement), caller);
        for (unsigned i = 0; i < size; ++i) elements[i].~TElement();
    }
    if (elements) _ZN3WTF8fastFreeEPv(elements);
}

void Destroy(ScriptArguments* arguments, const char* caller) {
    RequireWritable(arguments, sizeof(*arguments), caller);
    const unsigned count = ReadGuest(&arguments->argumentCount, caller);
    const unsigned zero = 0;
    WriteGuest(&arguments->argumentCount, zero, caller);
    DestroyVector(arguments->arguments, count, caller);
    arguments->globalObject.Clear();
}

void Release(ScriptArguments* arguments, const char* caller) {
    if (!arguments) return;
    const unsigned remaining = ReadGuest(&arguments->refCount, caller) - 1;
    WriteGuest(&arguments->refCount, remaining, caller);
    if (remaining) return;
    Destroy(arguments, caller);
    _ZN3WTF8fastFreeEPv(arguments);
}

void Destroy(ConsoleMessage* self, const char* caller) {
    ConsoleMessage* const message = RequireObject(self);
    RequireWritable(message, sizeof(*message), caller);
    message->requestId = {};
    message->globalObject.Clear();
    message->url = {};
    const unsigned logCount = ReadGuest(&message->logValueCount, caller);
    const unsigned zero = 0;
    WriteGuest(&message->logValueCount, zero, caller);
    DestroyVector(message->logValues, logCount, caller);
    auto* const callStack = ReadGuest(&message->callStack, caller);
    decltype(message->callStack) nullCallStack = nullptr;
    WriteGuest(&message->callStack, nullCallStack, caller);
    NKWebKit::InspectorAbi::Release(callStack);
    auto* const arguments = ReadGuest(&message->arguments, caller);
    ScriptArguments* const nullArguments = nullptr;
    WriteGuest(&message->arguments, nullArguments, caller);
    Release(arguments, caller);
    message->message = {};
}

}  // namespace

extern "C" {

void APS5_VABI _ZN9Inspector14ConsoleMessageD2Ev(ConsoleMessage* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN9Inspector14ConsoleMessageD1Ev(ConsoleMessage* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN9Inspector14ConsoleMessage5clearEv(ConsoleMessage* self) {
    ConsoleMessage* const message = RequireObject(self);
    RequireWritable(message, sizeof(*message), __func__);
    if (!ReadGuest(&message->message.impl, __func__)) message->message = NKWebKit::JsonAbi::MakeString({"<message collected>"});
    ScriptArguments* const arguments = ReadGuest(&message->arguments, __func__);
    ScriptArguments* const nullArguments = nullptr;
    WriteGuest(&message->arguments, nullArguments, __func__);
    Release(arguments, __func__);
    if (ReadStrongValue(&message->globalObject, __func__)) message->globalObject.Clear();
}

void APS5_VABI _ZN9Inspector14ConsoleMessage14incrementCountEv(ConsoleMessage* self) {
    ConsoleMessage* const message = RequireObject(self);
    const unsigned count = ReadGuest(&message->repeatCount, __func__);
    WriteGuest(&message->repeatCount, count + 1, __func__);
}

unsigned APS5_VABI _ZNK9Inspector14ConsoleMessage13argumentCountEv(const ConsoleMessage* self) {
    const ScriptArguments* arguments = ReadGuest(&RequireObject(self)->arguments, __func__);
    return arguments ? ReadGuest(&arguments->argumentCount, __func__) : 0;
}

void* APS5_VABI _ZNK9Inspector14ConsoleMessage12globalObjectEv(const ConsoleMessage* self) {
    const ConsoleMessage* const message = RequireObject(self);
    const ScriptArguments* const arguments = ReadGuest(&message->arguments, __func__);
    const NKWebKit::JscAbi::Strong* const strong = arguments ? &arguments->globalObject : &message->globalObject;
    return reinterpret_cast<void*>(ReadStrongValue(strong, __func__));
}

std::uint8_t APS5_VABI _ZNK9Inspector14ConsoleMessage6sourceEv(const ConsoleMessage* self) {
    return ReadGuest(&RequireObject(self)->source, __func__);
}

std::uint8_t APS5_VABI _ZNK9Inspector14ConsoleMessage4typeEv(const ConsoleMessage* self) {
    return ReadGuest(&RequireObject(self)->type, __func__);
}

std::uint8_t APS5_VABI _ZNK9Inspector14ConsoleMessage5levelEv(const ConsoleMessage* self) {
    return ReadGuest(&RequireObject(self)->level, __func__);
}

void APS5_VABI _ZN9Inspector15ScriptArgumentsD2Ev(ScriptArguments* self) {
    Destroy(RequireObject(self), __func__);
}

void APS5_VABI _ZN9Inspector15ScriptArgumentsD1Ev(ScriptArguments* self) {
    Destroy(RequireObject(self), __func__);
}

std::uint64_t APS5_VABI _ZNK9Inspector15ScriptArguments10argumentAtEm(const ScriptArguments* self, std::size_t index) {
    const ScriptArguments* const arguments = RequireObject(self);
    const unsigned count = ReadGuest(&arguments->argumentCount, __func__);
    if (index >= count) throw std::out_of_range("Inspector::ScriptArguments::argumentAt");
    const NKWebKit::JscAbi::Strong* const buffer = ReadGuest(&arguments->arguments, __func__);
    if (!buffer) GuestFault_nid_no_patch(__func__);
    return ReadStrongValue(&buffer[index], __func__);
}

void* APS5_VABI _ZNK9Inspector15ScriptArguments12globalObjectEv(const ScriptArguments* self) {
    return reinterpret_cast<void*>(ReadStrongValue(&RequireObject(self)->globalObject, __func__));
}

}
