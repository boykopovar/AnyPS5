// Derived from Source/JavaScriptCore/inspector/InspectorTarget.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2018 Apple Inc. All rights reserved.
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

#pragma once

#include "prx/libSceNKWebKit/src/InspectorFrontendRouterAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfFunctionAbi.hpp"

#include <cstddef>
#include <cstdint>

namespace NKWebKit::InspectorAbi {

struct InspectorTarget;

enum class InspectorTargetType : std::uint8_t {
    Page,
    DedicatedWorker,
    ServiceWorker
};

struct InspectorTargetVtable {
    void (APS5_VABI *completeDestructor)(InspectorTarget*);
    void (APS5_VABI *deletingDestructor)(InspectorTarget*);
    WtfAbi::String (APS5_VABI *identifier)(const InspectorTarget*);
    InspectorTargetType (APS5_VABI *type)(const InspectorTarget*);
    bool (APS5_VABI *isProvisional)(const InspectorTarget*);
    void (APS5_VABI *connect)(InspectorTarget*, ConnectionType);
    void (APS5_VABI *disconnect)(InspectorTarget*);
    void (APS5_VABI *sendMessageToTargetBackend)(InspectorTarget*, const WtfAbi::String& message);
};

struct InspectorTarget {
    const InspectorTargetVtable* vtable;
    WtfAbi::VoidFunction resumeCallback;
    bool isPaused;
};

static_assert(sizeof(InspectorTargetVtable) == 64);
static_assert(sizeof(InspectorTarget) == 24);
static_assert(offsetof(InspectorTarget, vtable) == 0);
static_assert(offsetof(InspectorTarget, resumeCallback) == 8);
static_assert(offsetof(InspectorTarget, isPaused) == 16);

}  // namespace NKWebKit::InspectorAbi
