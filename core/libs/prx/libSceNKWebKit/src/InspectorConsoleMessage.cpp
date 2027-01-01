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

#include "prx/libSceNKWebKit/include/InspectorConsoleMessageExports.hpp"

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"

#include <stdexcept>
#include <utility>

namespace {

using NKWebKit::InspectorAbi::ConsoleMessage;
using NKWebKit::InspectorAbi::ScriptArguments;

template<typename TObject>
TObject& Checked(TObject* object) {
    if (!object) throw std::invalid_argument("null Inspector console object");
    return *object;
}

template<typename TElement>
void DestroyVector(TElement*& buffer, unsigned size) {
    TElement* const elements = std::exchange(buffer, nullptr);
    for (unsigned i = 0; i < size; ++i) elements[i].~TElement();
    if (elements) _ZN3WTF8fastFreeEPv(elements);
}

void Destroy(ScriptArguments& arguments) {
    DestroyVector(arguments.arguments, std::exchange(arguments.argumentCount, 0));
    arguments.globalObject.Clear();
}

void Release(ScriptArguments* arguments) {
    if (!arguments || --arguments->refCount) return;
    Destroy(*arguments);
    _ZN3WTF8fastFreeEPv(arguments);
}

void Destroy(ConsoleMessage* self) {
    ConsoleMessage& message = Checked(self);
    message.requestId = {};
    message.globalObject.Clear();
    message.url = {};
    DestroyVector(message.logValues, std::exchange(message.logValueCount, 0));
    NKWebKit::InspectorAbi::Release(std::exchange(message.callStack, nullptr));
    Release(std::exchange(message.arguments, nullptr));
    message.message = {};
}

}  // namespace

extern "C" {

void APS5_VABI _ZN9Inspector14ConsoleMessageD2Ev(ConsoleMessage* self) {
    Destroy(self);
}

void APS5_VABI _ZN9Inspector14ConsoleMessageD1Ev(ConsoleMessage* self) {
    Destroy(self);
}

void APS5_VABI _ZN9Inspector14ConsoleMessage5clearEv(ConsoleMessage* self) {
    ConsoleMessage& message = Checked(self);
    if (!message.message.impl) message.message = NKWebKit::JsonAbi::MakeString({"<message collected>"});
    Release(std::exchange(message.arguments, nullptr));
    if (message.globalObject) message.globalObject.Clear();
}

void APS5_VABI _ZN9Inspector14ConsoleMessage14incrementCountEv(ConsoleMessage* self) {
    ++Checked(self).repeatCount;
}

unsigned APS5_VABI _ZNK9Inspector14ConsoleMessage13argumentCountEv(const ConsoleMessage* self) {
    const ScriptArguments* arguments = Checked(self).arguments;
    return arguments ? arguments->argumentCount : 0;
}

void* APS5_VABI _ZNK9Inspector14ConsoleMessage12globalObjectEv(const ConsoleMessage* self) {
    const ConsoleMessage& message = Checked(self);
    return reinterpret_cast<void*>((message.arguments ? message.arguments->globalObject : message.globalObject).Get());
}

std::uint8_t APS5_VABI _ZNK9Inspector14ConsoleMessage6sourceEv(const ConsoleMessage* self) {
    return Checked(self).source;
}

std::uint8_t APS5_VABI _ZNK9Inspector14ConsoleMessage4typeEv(const ConsoleMessage* self) {
    return Checked(self).type;
}

std::uint8_t APS5_VABI _ZNK9Inspector14ConsoleMessage5levelEv(const ConsoleMessage* self) {
    return Checked(self).level;
}

void APS5_VABI _ZN9Inspector15ScriptArgumentsD2Ev(ScriptArguments* self) {
    Destroy(Checked(self));
}

void APS5_VABI _ZN9Inspector15ScriptArgumentsD1Ev(ScriptArguments* self) {
    Destroy(Checked(self));
}

std::uint64_t APS5_VABI _ZNK9Inspector15ScriptArguments10argumentAtEm(const ScriptArguments* self, std::size_t index) {
    const ScriptArguments& arguments = Checked(self);
    if (index >= arguments.argumentCount) throw std::out_of_range("Inspector::ScriptArguments::argumentAt");
    return arguments.arguments[index].Get();
}

void* APS5_VABI _ZNK9Inspector15ScriptArguments12globalObjectEv(const ScriptArguments* self) {
    return reinterpret_cast<void*>(Checked(self).globalObject.Get());
}

}
