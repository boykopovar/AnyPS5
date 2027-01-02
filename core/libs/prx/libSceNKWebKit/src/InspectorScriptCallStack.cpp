// Derived from Sony PS5 WebKit 11.x revision 80f77e94c6, Source/JavaScriptCore/inspector/ScriptCallStack.cpp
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

// Derived from Sony PS5 WebKit 11.x revision 80f77e94c6, Source/JavaScriptCore/inspector/ScriptCallStack.h
/*
 * Copyright (C) 2014 Apple Inc. All rights reserved.
 * Copyright (c) 2008, 2010 Google Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/InspectorCallStackExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/JsonExports.hpp"
#include "prx/libSceNKWebKit/src/WtfJsonAccess.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace {

using NKWebKit::InspectorAbi::ScriptCallFrame;
using NKWebKit::InspectorAbi::ScriptCallStack;
using NKWebKit::InspectorAbi::ScriptCallStackRef;
using NKWebKit::InspectorAbi::WithScriptCallStackLayout;
using NKWebKit::WtfAbi::StringImpl;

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

void RequireWritable(void* destination, std::size_t size, const char* caller) {
    const ErrnoGuard saved;
    const GuestArena::HostWrite guard(destination, size);
    if (!guard.Open() || !GuestWritable_nid_no_patch(destination, size))
        GuestFault_nid_no_patch(caller);
}

ScriptCallStack& Checked(ScriptCallStack* stack) {
    if (!stack) throw std::invalid_argument("null Inspector::ScriptCallStack");
    return *stack;
}

const ScriptCallStack& Checked(const ScriptCallStack* stack) {
    if (!stack) throw std::invalid_argument("null Inspector::ScriptCallStack");
    return *stack;
}

template<typename Stack>
void CheckFrames(const Stack& stack) {
    if (stack.frames.size && !stack.frames.buffer) throw std::invalid_argument("null Inspector::ScriptCallFrame buffer");
}

const ScriptCallFrame* FrameAt(const ScriptCallStack& stack, std::size_t index) {
    return WithScriptCallStackLayout([&]<typename Stack>(std::type_identity<Stack>) { return reinterpret_cast<const ScriptCallFrame*>(&reinterpret_cast<const Stack&>(stack).frames.buffer[index]); });
}

void Construct(ScriptCallStack& self, const char* caller) {
    WithScriptCallStackLayout([&self, caller]<typename Stack>(std::type_identity<Stack>) {
        RequireWritable(&self, sizeof(Stack), caller);
        auto& stack = reinterpret_cast<Stack&>(self);
        stack.refCount = 1;
        stack.frames = {};
        if constexpr (std::is_same_v<Stack, ScriptCallStack>) {
            stack.truncated = false;
            stack.parentStackTrace = nullptr;
        }
    });
}

void Destroy(ScriptCallStack& self, const char* caller) {
    WithScriptCallStackLayout([&self, caller]<typename Stack>(std::type_identity<Stack>) {
        const Stack snapshot = ReadGuest(reinterpret_cast<const Stack*>(&self), caller);
        CheckFrames(snapshot);
        RequireWritable(&self, sizeof(Stack), caller);
        if (snapshot.frames.size) RequireWritable(snapshot.frames.buffer, snapshot.frames.size * sizeof(*snapshot.frames.buffer), caller);
        auto& stack = reinterpret_cast<Stack&>(self);
        if constexpr (std::is_same_v<Stack, ScriptCallStack>) NKWebKit::InspectorAbi::Release(std::exchange(stack.parentStackTrace, nullptr));
        auto& frames = stack.frames;
        std::destroy_n(frames.buffer, frames.size);
        if (frames.buffer) _ZN3WTF8fastFreeEPv(frames.buffer);
    });
}

template<typename Stack>
bool LoadStack(Stack& stack, const ScriptCallStack* source) {
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(&stack, source, sizeof(stack))) return false;
    CheckFrames(stack);
    return true;
}

template<typename Frame>
bool LoadFrames(unsigned char* destination, const Frame* source, std::size_t count) {
    const ErrnoGuard saved;
    return GuestCopyIn_nid_no_patch(destination, source, count * sizeof(Frame));
}

template<typename Stack>
std::optional<bool> StacksEqual(const ScriptCallStack* self, const ScriptCallStack* other) {
    using Frame = std::remove_pointer_t<decltype(Stack::frames.buffer)>;
    constexpr std::size_t framesPerChunk = 4096 / sizeof(Frame);
    Stack stack;
    if (!LoadStack(stack, self)) return std::nullopt;
    if (!other) return false;
    Stack peer;
    if (!LoadStack(peer, other)) return std::nullopt;
    if (peer.frames.size != stack.frames.size) return false;
    alignas(Frame) unsigned char mine[framesPerChunk * sizeof(Frame)];
    alignas(Frame) unsigned char theirs[framesPerChunk * sizeof(Frame)];
    for (std::size_t offset = 0; offset < stack.frames.size;) {
        std::size_t count = std::min<std::size_t>(framesPerChunk, stack.frames.size - offset);
        if (!LoadFrames(mine, stack.frames.buffer + offset, count) || !LoadFrames(theirs, peer.frames.buffer + offset, count)) return std::nullopt;
        for (std::size_t i = 0; i < count; ++i) {
            if (!NKWebKit::InspectorAbi::FramesEqual(reinterpret_cast<const Frame*>(mine)[i], reinterpret_cast<const Frame*>(theirs)[i])) return false;
        }
        offset += count;
    }
    return true;
}

}

namespace NKWebKit::InspectorAbi {

void Retain(ScriptCallStack* stack) {
    if (!stack) return;
    std::atomic_ref<unsigned> refCount(stack->refCount);
    unsigned count = refCount.load(std::memory_order_relaxed);
    for (;;) {
        if (count == std::numeric_limits<unsigned>::max())
            throw std::logic_error("Inspector::ScriptCallStack reference count overflow");
        if (refCount.compare_exchange_weak(count, count + 1, std::memory_order_acq_rel, std::memory_order_relaxed))
            return;
    }
}

void Release(ScriptCallStack* stack) {
    if (!stack) return;
    std::atomic_ref<unsigned> refCount(stack->refCount);
    unsigned count = refCount.load(std::memory_order_relaxed);
    for (;;) {
        if (!count) throw std::logic_error("Inspector::ScriptCallStack released at reference count 0");
        if (count != 1) {
            if (refCount.compare_exchange_weak(count, count - 1, std::memory_order_acq_rel, std::memory_order_relaxed))
                return;
            continue;
        }
        if (refCount.compare_exchange_weak(count, 0, std::memory_order_acq_rel, std::memory_order_relaxed))
            break;
    }
    Destroy(*stack, __func__);
    _ZN3WTF8fastFreeEPv(stack);
}

ScriptCallStackRef::~ScriptCallStackRef() {
    Release(ptr);
}

}

extern "C" {

ScriptCallStackRef APS5_VABI _ZN9Inspector15ScriptCallStack6createEv() {
    const std::size_t size = WithScriptCallStackLayout([]<typename Stack>(std::type_identity<Stack>) { return sizeof(Stack); });
    auto* stack = static_cast<ScriptCallStack*>(_ZN3WTF10fastMallocEm(size));
    Construct(*stack, __func__);
    return ScriptCallStackRef(stack);
}

void APS5_VABI _ZN9Inspector15ScriptCallStackC1Ev(ScriptCallStack* self) {
    Construct(Checked(self), __func__);
}

void APS5_VABI _ZN9Inspector15ScriptCallStackC2Ev(ScriptCallStack* self) {
    Construct(Checked(self), __func__);
}

void APS5_VABI _ZN9Inspector15ScriptCallStackD1Ev(ScriptCallStack* self) {
    Destroy(Checked(self), __func__);
}

void APS5_VABI _ZN9Inspector15ScriptCallStackD2Ev(ScriptCallStack* self) {
    Destroy(Checked(self), __func__);
}

const ScriptCallFrame& APS5_VABI _ZNK9Inspector15ScriptCallStack2atEm(const ScriptCallStack* self, std::size_t index) {
    Checked(self);
    const char* const caller = __func__;
    return *WithScriptCallStackLayout([self, index, caller]<typename Stack>(std::type_identity<Stack>) -> const ScriptCallFrame* {
        const Stack stack = ReadGuest(reinterpret_cast<const Stack*>(self), caller);
        CheckFrames(stack);
        if (index >= stack.frames.size) throw std::out_of_range("Inspector::ScriptCallStack::at");
        return reinterpret_cast<const ScriptCallFrame*>(&stack.frames.buffer[index]);
    });
}

NKWebKit::JsonAbi::Ref<NKWebKit::JsonAbi::Array> APS5_VABI _ZNK9Inspector15ScriptCallStack19buildInspectorArrayEv(const ScriptCallStack* self) {
    Checked(self);
    const char* const caller = __func__;
    auto frames = _ZN3WTF8JSONImpl5Array6createEv();
    WithScriptCallStackLayout([self, &frames, caller]<typename Stack>(std::type_identity<Stack>) {
        const Stack stack = ReadGuest(reinterpret_cast<const Stack*>(self), caller);
        CheckFrames(stack);
        for (unsigned i = 0; i < stack.frames.size; ++i)
            NKWebKit::JsonAbi::PushValue(*frames, _ZNK9Inspector15ScriptCallFrame20buildInspectorObjectEv(reinterpret_cast<const ScriptCallFrame*>(&stack.frames.buffer[i])));
    });
    return frames;
}

const ScriptCallFrame* APS5_VABI _ZNK9Inspector15ScriptCallStack23firstNonNativeCallFrameEv(const ScriptCallStack* self) {
    Checked(self);
    const char* const caller = __func__;
    static constexpr unsigned char nativeCode[] = "[native code]";
    return WithScriptCallStackLayout([self, caller]<typename Stack>(std::type_identity<Stack>) -> const ScriptCallFrame* {
        const Stack stack = ReadGuest(reinterpret_cast<const Stack*>(self), caller);
        CheckFrames(stack);
        for (unsigned i = 0; i < stack.frames.size; ++i) {
            const auto* const frame = &stack.frames.buffer[i];
            StringImpl* const impl = ReadGuest(&frame->scriptName.impl, caller);
            if (!_ZN3WTF5equalEPKNS_10StringImplEPKhj(impl, nativeCode, 13))
                return reinterpret_cast<const ScriptCallFrame*>(frame);
        }
        return nullptr;
    });
}

bool APS5_VABI _ZNK9Inspector15ScriptCallStack7isEqualEPS0_(const ScriptCallStack* self, ScriptCallStack* other) {
    Checked(self);
    const auto equal = WithScriptCallStackLayout([self, other]<typename Stack>(std::type_identity<Stack>) { return StacksEqual<Stack>(self, other); });
    if (!equal)
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    return *equal;
}

}
