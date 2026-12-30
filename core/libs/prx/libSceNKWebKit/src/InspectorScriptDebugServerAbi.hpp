// Derived from https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/JavaScriptCore/inspector/ScriptDebugServer.h
/*
 * Copyright (C) 2008, 2013, 2014 Apple Inc. All rights reserved.
 * Copyright (C) 2010-2011 Google Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace NKWebKit::InspectorAbi {

struct BreakpointAction {
    int type;
    int identifier;
    WtfAbi::String data;
};

struct BreakpointActions {
    std::uint64_t breakpoint{0};
    BreakpointAction* actions{nullptr};
    unsigned actionCapacity{0};
    unsigned actionCount{0};

    BreakpointActions() = default;
    BreakpointActions(BreakpointActions&& other) noexcept
        : breakpoint(other.breakpoint),
          actions(std::exchange(other.actions, nullptr)),
          actionCapacity(std::exchange(other.actionCapacity, 0)),
          actionCount(std::exchange(other.actionCount, 0)) {}
    ~BreakpointActions();
};

struct ScriptDebugServer {
    unsigned char debugger[160];
    BreakpointActions* breakpointActions;
};

static_assert(sizeof(BreakpointAction) == 16);
static_assert(offsetof(BreakpointAction, identifier) == 4);
static_assert(offsetof(BreakpointAction, data) == 8);
static_assert(sizeof(BreakpointActions) == 24);
static_assert(offsetof(BreakpointActions, actions) == 8);
static_assert(offsetof(BreakpointActions, actionCapacity) == 16);
static_assert(offsetof(BreakpointActions, actionCount) == 20);
static_assert(offsetof(ScriptDebugServer, breakpointActions) == 160);

}  // namespace NKWebKit::InspectorAbi
