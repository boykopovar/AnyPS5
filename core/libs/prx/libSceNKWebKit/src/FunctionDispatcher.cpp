/*
 * Copyright (C) 2013 Apple Inc. All rights reserved.
 *
 * Derived from Source/WTF/wtf/FunctionDispatcher.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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

#include "prx/libc/include/Api.hpp"
#include "prx/libSceNKWebKit/include/FunctionDispatcherExports.hpp"
#include "prx/libSceNKWebKit/include/NoOpExports.hpp"

#include <stdexcept>

namespace {

using NKWebKit::WtfAbi::FunctionDispatcher;
using NKWebKit::WtfAbi::FunctionDispatcherVtableStorage;
using NKWebKit::WtfAbi::VoidFunction;

FunctionDispatcher& Checked(FunctionDispatcher* self) {
    if (!self) throw std::invalid_argument("null WTF::FunctionDispatcher");
    return *self;
}

void APS5_VABI CompleteDestructor(FunctionDispatcher*) {
    _ZN3WTF18FunctionDispatcherD1Ev();
}

void APS5_VABI PureVirtualDispatch(FunctionDispatcher*, VoidFunction*) {
    throw std::logic_error("WTF::FunctionDispatcher::dispatch is pure virtual");
}

const FunctionDispatcherVtableStorage Vtable = {
    0,
    nullptr,
    {
        &CompleteDestructor,
        &_ZN3WTF18FunctionDispatcherD0Ev,
        &PureVirtualDispatch,
    },
};

} // namespace

extern "C" {

void APS5_VABI _ZN3WTF18FunctionDispatcherC2Ev(FunctionDispatcher* self) {
    Checked(self).vptr = &Vtable.methods;
}

void APS5_VABI _ZN3WTF18FunctionDispatcherD0Ev(FunctionDispatcher* self) {
    Checked(self).vptr = &Vtable.methods;
    _ZN3WTF18FunctionDispatcherD2Ev();
    _ZdlPv_nid_postfix(self);
}

}
