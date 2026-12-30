// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/API/C/neko/WKRunLoop.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2021 Sony Interactive Entertainment Inc.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/src/RunLoop.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfRunLoopExports.hpp"

#include <utility>

namespace {

using NKWebKit::WtfAbi::VoidCallableWrapper;
using NKWebKit::WtfAbi::VoidCallableWrapperVtable;
using NKWebKit::WtfAbi::VoidFunction;

struct HostCallable : VoidCallableWrapper {
    HostCallable(const VoidCallableWrapperVtable& table, std::function<void()> body) : VoidCallableWrapper{&table}, task(std::move(body)) {}

    std::function<void()> task;
};

void APS5_VABI CompleteDestructor_nid_no_patch(VoidCallableWrapper* self) {
    static_cast<HostCallable*>(self)->~HostCallable();
}

void APS5_VABI DeletingDestructor_nid_no_patch(VoidCallableWrapper* self) {
    delete static_cast<HostCallable*>(self);
}

void APS5_VABI Call_nid_no_patch(VoidCallableWrapper* self) {
    static_cast<HostCallable*>(self)->task();
}

const VoidCallableWrapperVtable callableVtable{&CompleteDestructor_nid_no_patch, &DeletingDestructor_nid_no_patch, &Call_nid_no_patch};

struct OwnedFunction {
    explicit OwnedFunction(std::function<void()> task) : function{new HostCallable(callableVtable, std::move(task))} {}
    OwnedFunction(const OwnedFunction&) = delete;
    OwnedFunction& operator=(const OwnedFunction&) = delete;
    ~OwnedFunction() { delete static_cast<HostCallable*>(function.callableWrapper); }

    VoidFunction function;
};

}

namespace NKWebKit {

void DispatchOnRunLoop(WtfAbi::RunLoop& loop, std::function<void()> task) {
    OwnedFunction owned(std::move(task));
    _ZN3WTF7RunLoop8dispatchEONS_8FunctionIFvvEEE(&loop, &owned.function);
}

void DispatchOnMainRunLoop(std::function<void()> task) {
    OwnedFunction owned(std::move(task));
    _ZN3WTF7RunLoop8dispatchEONS_8FunctionIFvvEEE(_ZN3WTF7RunLoop4mainEv(), &owned.function);
}

void FireTimerOnMainRunLoop(std::function<void()> timer) {
    OwnedFunction owned(std::move(timer));
    WtfAbi::StartMainRunLoopTimer(owned.function);
}

}  // namespace NKWebKit

extern "C" {

void APS5_VABI WKRunLoopInitializeMain() {
    _ZN3WTF20initializeMainThreadEv();
}

void APS5_VABI WKRunLoopRunMain() {
    auto* loop = _ZN3WTF7RunLoop7currentEv();
    if (!loop->currentIteration.IsEmpty()) NKWebKit::WtfAbi::WakeUpRunLoop(*loop);
    _ZN3WTF7RunLoop3runEv();
}

void APS5_VABI WKRunLoopStopMain() {
    _ZN3WTF7RunLoop4stopEv(_ZN3WTF7RunLoop4mainEv());
}

void APS5_VABI WKRunLoopCallOnMainThread(WKRunLoopFunction function, void* context) {
    if (function) NKWebKit::DispatchOnMainRunLoop([function, context] { function(context); });
}

}
