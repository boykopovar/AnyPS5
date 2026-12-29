// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/ConsoleMessage.h
/*
 * Copyright (C) 2007, 2008, 2015 Apple Inc. All rights reserved.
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

// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/ScriptArguments.h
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

#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/InspectorCallStackAbi.hpp"
#include "prx/libSceNKWebKit/src/JscStrongHandle.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstddef>
#include <cstdint>

namespace NKWebKit::InspectorAbi {

struct ScriptArguments {
    unsigned refCount;
    JscAbi::Strong globalObject;
    JscAbi::Strong* arguments;
    unsigned argumentCapacity;
    unsigned argumentCount;
};

struct JsonLogValue {
    unsigned type;
    WtfAbi::String value;
};

struct ConsoleMessage {
    std::uint8_t source;
    std::uint8_t type;
    std::uint8_t level;
    WtfAbi::String message;
    ScriptArguments* arguments;
    ScriptCallStack* callStack;
    JsonLogValue* logValues;
    unsigned logValueCapacity;
    unsigned logValueCount;
    WtfAbi::String url;
    JscAbi::Strong globalObject;
    unsigned line;
    unsigned column;
    unsigned repeatCount;
    WtfAbi::String requestId;
};

static_assert(sizeof(ScriptArguments) == 32);
static_assert(offsetof(ScriptArguments, globalObject) == 8);
static_assert(offsetof(ScriptArguments, arguments) == 16);
static_assert(offsetof(ScriptArguments, argumentCount) == 28);
static_assert(sizeof(JsonLogValue) == 16);
static_assert(offsetof(JsonLogValue, value) == 8);
static_assert(sizeof(ConsoleMessage) == 88);
static_assert(offsetof(ConsoleMessage, type) == 1);
static_assert(offsetof(ConsoleMessage, level) == 2);
static_assert(offsetof(ConsoleMessage, message) == 8);
static_assert(offsetof(ConsoleMessage, arguments) == 16);
static_assert(offsetof(ConsoleMessage, callStack) == 24);
static_assert(offsetof(ConsoleMessage, logValues) == 32);
static_assert(offsetof(ConsoleMessage, logValueCount) == 44);
static_assert(offsetof(ConsoleMessage, url) == 48);
static_assert(offsetof(ConsoleMessage, globalObject) == 56);
static_assert(offsetof(ConsoleMessage, line) == 64);
static_assert(offsetof(ConsoleMessage, column) == 68);
static_assert(offsetof(ConsoleMessage, repeatCount) == 72);
static_assert(offsetof(ConsoleMessage, requestId) == 80);

}  // namespace NKWebKit::InspectorAbi
