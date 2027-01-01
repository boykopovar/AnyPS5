// Derived from Sony PS5 WebKit 11.x revision 80f77e94c6, Source/JavaScriptCore/inspector/AsyncStackTrace.cpp
/*
 * Copyright (C) 2017 Apple Inc. All rights reserved.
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

// Derived from Sony PS5 WebKit 11.x revision 80f77e94c6, Source/JavaScriptCore/inspector/AsyncStackTrace.h
/*
 * Copyright (C) 2017 Apple Inc. All rights reserved.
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

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/InspectorCallStackExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/JsonExports.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"

#include <atomic>
#include <cerrno>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <utility>

namespace {

using NKWebKit::InspectorAbi::AsyncStackTrace;
using NKWebKit::InspectorAbi::AsyncStackTraceState;
using NKWebKit::InspectorAbi::ScriptCallStack;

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

void RequireReadable(const void* source, std::size_t size, const char* caller) {
    if (!size) return;
    const ErrnoGuard saved;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, size);
    if (!GuestReadable_nid_no_patch(source, size))
        GuestFault_nid_no_patch(caller);
}

void RequireWritable(void* destination, std::size_t size, const char* caller) {
    const ErrnoGuard saved;
    const GuestArena::HostWrite guard(destination, size);
    if (!guard.Open() || !GuestWritable_nid_no_patch(destination, size))
        GuestFault_nid_no_patch(caller);
}

AsyncStackTrace& Checked(AsyncStackTrace* trace, const char* caller) {
    if (!trace) throw std::invalid_argument("null Inspector::AsyncStackTrace");
    RequireWritable(trace, sizeof(*trace), caller);
    return *trace;
}

const AsyncStackTrace& Checked(const AsyncStackTrace* trace, const char* caller) {
    if (!trace) throw std::invalid_argument("null Inspector::AsyncStackTrace");
    RequireReadable(trace, sizeof(*trace), caller);
    return *trace;
}

ScriptCallStack* Stack(const AsyncStackTrace& trace, const char* caller) {
    auto* callStack = ReadGuest(&trace.callStack, caller);
    if (!callStack) throw std::invalid_argument("null Inspector::ScriptCallStack");
    return callStack;
}

std::size_t Size(const AsyncStackTrace& trace, const char* caller) {
    auto* callStack = Stack(trace, caller);
    return ReadGuest(&callStack->frames.size, caller);
}

bool StackKeepsParentTrace() {
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616;
}

bool IsLocked(const AsyncStackTrace& trace, const char* caller) {
    const auto state = ReadGuest(&trace.state, caller);
    return state == AsyncStackTraceState::Pending
        || state == AsyncStackTraceState::Active
        || ReadGuest(&trace.childCount, caller) > 1;
}

AsyncStackTrace* Create(ScriptCallStack* callStack, bool singleShot, AsyncStackTrace* parent, const char* caller) {
    auto* trace = static_cast<AsyncStackTrace*>(_ZN3WTF10fastMallocEm(sizeof(AsyncStackTrace)));
    WriteGuest(&trace->refCount, 1u, caller);
    WriteGuest(&trace->callStack, callStack, caller);
    WriteGuest(&trace->parent, parent, caller);
    WriteGuest(&trace->childCount, decltype(trace->childCount){0}, caller);
    WriteGuest(&trace->state, AsyncStackTraceState::Pending, caller);
    WriteGuest(&trace->truncated, false, caller);
    WriteGuest(&trace->singleShot, singleShot, caller);
    if (parent) {
        const auto count = ReadGuest(&parent->childCount, caller);
        WriteGuest(&parent->childCount, static_cast<decltype(parent->childCount)>(count + 1), caller);
    }
    return trace;
}

void RequireRemovable(const AsyncStackTrace& trace, const char* caller) {
    AsyncStackTrace* parent = ReadGuest(&trace.parent, caller);
    if (!parent) return;
    if (StackKeepsParentTrace() && !ReadGuest(&trace.callStack, caller)) throw std::invalid_argument("null Inspector::ScriptCallStack");
    if (!ReadGuest(&parent->childCount, caller)) throw std::logic_error("Inspector::AsyncStackTrace: parent has no children");
}

void Remove(AsyncStackTrace& trace, const char* caller) {
    RequireRemovable(trace, caller);
    AsyncStackTrace* parent = ReadGuest(&trace.parent, caller);
    if (!parent) return;
    ScriptCallStack* callStack = ReadGuest(&trace.callStack, caller);
    const auto parentChildren = ReadGuest(&parent->childCount, caller);
    WriteGuest(&parent->childCount, static_cast<decltype(parent->childCount)>(parentChildren - 1), caller);
    AsyncStackTrace* const nullParent = nullptr;
    WriteGuest(&trace.parent, nullParent, caller);
    NKWebKit::InspectorAbi::Release(parent);
    if (StackKeepsParentTrace()) {
        AsyncStackTrace* const oldParentTrace = ReadGuest(&callStack->parentStackTrace, caller);
        WriteGuest(&callStack->parentStackTrace, nullParent, caller);
        NKWebKit::InspectorAbi::Release(oldParentTrace);
    }
}

void Destroy(AsyncStackTrace& trace, const char* caller) {
    if (ReadGuest(&trace.parent, caller)) Remove(trace, caller);
    Stack(trace, caller);
    ScriptCallStack* const oldStack = ReadGuest(&trace.callStack, caller);
    ScriptCallStack* const nullStack = nullptr;
    WriteGuest(&trace.callStack, nullStack, caller);
    NKWebKit::InspectorAbi::Release(oldStack);
}

void Truncate(AsyncStackTrace& trace, std::size_t maxDepth, const char* caller) {
    AsyncStackTrace* lastUnlockedAncestor = nullptr;
    std::size_t depth = 0;

    AsyncStackTrace* newStackTraceRoot = &trace;
    while (newStackTraceRoot) {
        depth += Size(*newStackTraceRoot, caller);
        if (depth >= maxDepth) break;

        AsyncStackTrace* parent = ReadGuest(&newStackTraceRoot->parent, caller);
        if (!lastUnlockedAncestor && parent && IsLocked(*parent, caller)) lastUnlockedAncestor = newStackTraceRoot;

        newStackTraceRoot = parent;
    }

    if (!newStackTraceRoot || !ReadGuest(&newStackTraceRoot->parent, caller)) return;

    if (!lastUnlockedAncestor) {
        WriteGuest(&newStackTraceRoot->truncated, true, caller);
        Remove(*newStackTraceRoot, caller);
        return;
    }

    AsyncStackTrace* previousNode = lastUnlockedAncestor;

    AsyncStackTrace* sourceNode = ReadGuest(&lastUnlockedAncestor->parent, caller);
    RequireRemovable(*lastUnlockedAncestor, caller);
    NKWebKit::InspectorAbi::Retain(sourceNode);
    Remove(*lastUnlockedAncestor, caller);

    while (sourceNode) {
        ScriptCallStack* callStack = Stack(*sourceNode, caller);
        NKWebKit::InspectorAbi::Retain(callStack);
        AsyncStackTrace* clone = Create(callStack, true, nullptr, caller);
        AsyncStackTrace* const oldParent = ReadGuest(&previousNode->parent, caller);
        WriteGuest(&previousNode->parent, clone, caller);
        NKWebKit::InspectorAbi::Release(oldParent);
        WriteGuest(&clone->childCount, decltype(clone->childCount){1}, caller);
        previousNode = clone;

        if (sourceNode == newStackTraceRoot) break;

        AsyncStackTrace* next = ReadGuest(&sourceNode->parent, caller);
        NKWebKit::InspectorAbi::Retain(next);
        NKWebKit::InspectorAbi::Release(sourceNode);
        sourceNode = next;
    }

    WriteGuest(&previousNode->truncated, true, caller);
    NKWebKit::InspectorAbi::Release(sourceNode);
}

}

namespace NKWebKit::InspectorAbi {

void Retain(AsyncStackTrace* trace) {
    if (!trace) return;
    const char* const caller = __func__;
    {
        const ErrnoGuard saved;
        const GuestArena::HostWrite guard(&trace->refCount, sizeof(trace->refCount));
        if (!guard.Open() || !GuestWritable_nid_no_patch(&trace->refCount, sizeof(trace->refCount)))
            GuestFault_nid_no_patch(caller);
        std::atomic_ref<unsigned> refCount(trace->refCount);
        unsigned count = refCount.load(std::memory_order_relaxed);
        for (;;) {
            if (count == std::numeric_limits<unsigned>::max())
                throw std::logic_error("Inspector::AsyncStackTrace reference count overflow");
            if (refCount.compare_exchange_weak(count, count + 1, std::memory_order_acq_rel, std::memory_order_relaxed))
                return;
        }
    }
}

void Release(AsyncStackTrace* trace) {
    if (!trace) return;
    const char* const caller = __func__;
    {
        const ErrnoGuard saved;
        const GuestArena::HostWrite guard(&trace->refCount, sizeof(trace->refCount));
        if (!guard.Open() || !GuestWritable_nid_no_patch(&trace->refCount, sizeof(trace->refCount)))
            GuestFault_nid_no_patch(caller);
        std::atomic_ref<unsigned> refCount(trace->refCount);
        unsigned count = refCount.load(std::memory_order_relaxed);
        for (;;) {
            if (!count) throw std::logic_error("Inspector::AsyncStackTrace released at reference count 0");
            if (count != 1) {
                if (refCount.compare_exchange_weak(count, count - 1, std::memory_order_acq_rel, std::memory_order_relaxed))
                    return;
                continue;
            }
            if (refCount.compare_exchange_weak(count, 0, std::memory_order_acq_rel, std::memory_order_relaxed))
                break;
        }
    }
    Destroy(*trace, caller);
    _ZN3WTF8fastFreeEPv(trace);
}

}

extern "C" {

void APS5_VABI _ZN9Inspector15AsyncStackTrace18didCancelAsyncCallEv(AsyncStackTrace* self) {
    const char* const caller = __func__;
    auto& trace = Checked(self, caller);
    const auto state = ReadGuest(&trace.state, caller);
    if (state == AsyncStackTraceState::Canceled) return;
    if (state == AsyncStackTraceState::Pending && !ReadGuest(&trace.childCount, caller)) Remove(trace, caller);
    WriteGuest(&trace.state, AsyncStackTraceState::Canceled, caller);
}

void APS5_VABI _ZN9Inspector15AsyncStackTrace20didDispatchAsyncCallEv(AsyncStackTrace* self) {
    const char* const caller = __func__;
    auto& trace = Checked(self, caller);
    if (ReadGuest(&trace.state, caller) == AsyncStackTraceState::Active && !ReadGuest(&trace.singleShot, caller)) {
        WriteGuest(&trace.state, AsyncStackTraceState::Pending, caller);
        return;
    }
    WriteGuest(&trace.state, AsyncStackTraceState::Dispatched, caller);
    if (!ReadGuest(&trace.childCount, caller)) Remove(trace, caller);
}

void APS5_VABI _ZN9Inspector15AsyncStackTrace21willDispatchAsyncCallEm(AsyncStackTrace* self, std::size_t maxDepth) {
    const char* const caller = __func__;
    auto& trace = Checked(self, caller);
    WriteGuest(&trace.state, AsyncStackTraceState::Active, caller);
    Truncate(trace, maxDepth, caller);
}

void APS5_VABI _ZN9Inspector15AsyncStackTrace6removeEv(AsyncStackTrace* self) {
    const char* const caller = __func__;
    Remove(Checked(self, caller), caller);
}

void APS5_VABI _ZN9Inspector15AsyncStackTrace8truncateEm(AsyncStackTrace* self, std::size_t maxDepth) {
    const char* const caller = __func__;
    Truncate(Checked(self, caller), maxDepth, caller);
}

void APS5_VABI _ZN9Inspector15AsyncStackTraceD1Ev(AsyncStackTrace* self) {
    const char* const caller = __func__;
    Destroy(Checked(self, caller), caller);
}

void APS5_VABI _ZN9Inspector15AsyncStackTraceD2Ev(AsyncStackTrace* self) {
    const char* const caller = __func__;
    Destroy(Checked(self, caller), caller);
}

NKWebKit::JsonAbi::Ref<NKWebKit::JsonAbi::Object> APS5_VABI _ZNK9Inspector15AsyncStackTrace20buildInspectorObjectEv(const AsyncStackTrace* self) {
    const char* const caller = __func__;
    const auto& trace = Checked(self, caller);
    if (!ReadGuest(&trace.callStack, caller)) throw std::invalid_argument("null Inspector::ScriptCallStack");
    auto top = _ZN3WTF8JSONImpl6Object6createEv();
    auto object = top;
    for (const AsyncStackTrace* current = &trace;;) {
        using NKWebKit::JsonAbi::MakeString;
        using NKWebKit::JsonAbi::SetValue;
        ScriptCallStack* const callStack = ReadGuest(&current->callStack, caller);
        SetValue(*object, MakeString({"callFrames"}), _ZNK9Inspector15ScriptCallStack19buildInspectorArrayEv(callStack));
        if (ReadGuest(&current->truncated, caller)) SetValue(*object, MakeString({"truncated"}), _ZN3WTF8JSONImpl5Value6createEb(true));
        if (NKWebKit::InspectorAbi::IsNative(_ZNK9Inspector15ScriptCallStack2atEm(callStack, 0).scriptName))
            SetValue(*object, MakeString({"topCallFrameIsBoundary"}), _ZN3WTF8JSONImpl5Value6createEb(true));
        current = ReadGuest(&current->parent, caller);
        if (!current) return top;
        auto parent = _ZN3WTF8JSONImpl6Object6createEv();
        SetValue(*object, MakeString({"parentStackTrace"}), NKWebKit::JsonAbi::Ref<NKWebKit::JsonAbi::Value>(parent));
        object = std::move(parent);
    }
}

bool APS5_VABI _ZNK9Inspector15AsyncStackTrace8isLockedEv(const AsyncStackTrace* self) {
    const char* const caller = __func__;
    return IsLocked(Checked(self, caller), caller);
}

bool APS5_VABI _ZNK9Inspector15AsyncStackTrace9isPendingEv(const AsyncStackTrace* self) {
    const char* const caller = __func__;
    return ReadGuest(&Checked(self, caller).state, caller) == AsyncStackTraceState::Pending;
}

}
