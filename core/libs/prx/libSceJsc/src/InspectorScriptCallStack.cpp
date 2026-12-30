// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/ScriptCallStack.cpp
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

// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/Vector.h
/*
 *  Copyright (C) 2005-2020 Apple Inc. All rights reserved.
 *
 *  This library is free software; you can redistribute it and/or
 *  modify it under the terms of the GNU Library General Public
 *  License as published by the Free Software Foundation; either
 *  version 2 of the License, or (at your option) any later version.
 *
 *  This library is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *  Library General Public License for more details.
 *
 *  You should have received a copy of the GNU Library General Public License
 *  along with this library; see the file COPYING.LIB.  If not, write to
 *  the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 *  Boston, MA 02110-1301, USA.
 *
 */

#include "prx/libSceJsc/include/Api.hpp"
#include "prx/libSceJsc/src/WtfFastMalloc.hpp"
#include "prx/libSceNKWebKit/src/InspectorCallStackAbi.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace {

using NKWebKit::InspectorAbi::WithScriptCallStackLayout;
using Storage = std::unique_ptr<void, void (*)(void*)>;

template<typename T>
bool Aligned(const void* pointer) {
    return pointer && reinterpret_cast<std::uintptr_t>(pointer) % alignof(T) == 0;
}

template<typename T>
Storage Allocate(std::size_t count) {
    const auto* allocator = Jsc::WtfAbi::RegisteredFastMalloc();
    if (!allocator || !allocator->allocate || !allocator->deallocate)
        throw std::runtime_error("Inspector::ScriptCallStack: requires libSceNKWebKit fastMalloc");
    Storage storage(allocator->allocate(count * sizeof(T)), allocator->deallocate);
    if (!storage) throw std::bad_alloc();
    if (!Aligned<T>(storage.get())) throw std::runtime_error("Inspector::ScriptCallStack: misaligned allocation");
    return storage;
}

bool Overlaps(const void* left, std::size_t leftSize, const void* right, std::size_t rightSize) {
    if (!leftSize || !rightSize) return false;
    const auto a = reinterpret_cast<std::uintptr_t>(left);
    const auto b = reinterpret_cast<std::uintptr_t>(right);
    return a <= b ? b - a < leftSize : a - b < rightSize;
}

template<typename Vector>
Vector ReadVector(void* source) {
    Vector frames{};
    if (!Aligned<Vector>(source) || !GuestCopyIn_nid_no_patch(&frames, source, sizeof(frames)) ||
        !GuestWritable_nid_no_patch(source, sizeof(frames)))
        throw std::invalid_argument("Inspector::ScriptCallStack: invalid vector");
    if (frames.size > frames.capacity || (frames.buffer != nullptr) != (frames.capacity != 0))
        throw std::invalid_argument("Inspector::ScriptCallStack: inconsistent vector");
    if (frames.capacity > std::numeric_limits<unsigned>::max() / sizeof(*frames.buffer))
        throw std::length_error("Inspector::ScriptCallStack: capacity overflow");
    using Frame = std::remove_pointer_t<decltype(frames.buffer)>;
    const auto bytes = frames.capacity * sizeof(Frame);
    if (bytes && (!Aligned<Frame>(frames.buffer) || !GuestReadable_nid_no_patch(frames.buffer, bytes) ||
                  !GuestWritable_nid_no_patch(frames.buffer, bytes)))
        throw std::invalid_argument("Inspector::ScriptCallStack: invalid frames");
    if (Overlaps(source, sizeof(Vector), frames.buffer, bytes))
        throw std::invalid_argument("Inspector::ScriptCallStack: overlapping vector and buffer");
    return frames;
}

class WriteAccess {
public:
    WriteAccess(void* destination, std::size_t size) : guard(destination, size) {
        if (!guard.Open() || !GuestWritable_nid_no_patch(destination, size))
            throw std::invalid_argument("Inspector::ScriptCallStack: unwritable storage");
    }

private:
    GuestArena::HostWrite guard;
};

template<typename Vector, typename Result>
void Transfer(void* frames, const Vector& original, void* destination, const Result& result) {
    if (Overlaps(destination, sizeof(Result), frames, sizeof(Vector)) ||
        Overlaps(destination, sizeof(Result), original.buffer, original.capacity * sizeof(*original.buffer)))
        throw std::invalid_argument("Inspector::ScriptCallStack: overlapping result and input");
    const WriteAccess sourceWrite(frames, sizeof(Vector));
    const WriteAccess resultWrite(destination, sizeof(Result));
    const Vector empty{};
    std::memcpy(frames, &empty, sizeof(empty));
    std::memcpy(destination, &result, sizeof(result));
}

void Construct(void* self, void* frames) {
    WithScriptCallStackLayout([&]<typename Stack>(std::type_identity<Stack>) {
        if (!Aligned<Stack>(self) || !GuestWritable_nid_no_patch(self, sizeof(Stack)))
            throw std::invalid_argument("Inspector::ScriptCallStack: unwritable stack");
        Stack stack{};
        stack.refCount = 1;
        stack.frames = ReadVector<decltype(stack.frames)>(frames);
        Transfer(frames, stack.frames, self, stack);
    });
}

template<typename Stack>
void Append(void* self, const void* frame) {
    using Vector = decltype(Stack::frames);
    using Frame = std::remove_pointer_t<decltype(Vector::buffer)>;
    using StringImpl = NKWebKit::WtfAbi::StringImpl;
    static_assert(std::is_nothrow_default_constructible_v<Frame>);
    static_assert(std::is_nothrow_move_constructible_v<Frame>);
    constexpr auto fieldBytes = offsetof(Frame, column) + sizeof(unsigned);
    constexpr auto stringCount = offsetof(Frame, sourceID) / sizeof(void*);
    constexpr auto numberBytes = fieldBytes - offsetof(Frame, sourceID);

    auto* destination = static_cast<std::byte*>(self) + offsetof(Stack, frames);
    auto frames = ReadVector<Vector>(destination);
    const auto bufferBytes = frames.capacity * sizeof(Frame);
    if (Overlaps(self, sizeof(Stack), frames.buffer, bufferBytes))
        throw std::invalid_argument("Inspector::ScriptCallStack::append: overlapping stack and frames");

    std::array<std::byte, fieldBytes> copy{};
    if (!Aligned<Frame>(frame) || !GuestCopyIn_nid_no_patch(copy.data(), frame, copy.size()))
        throw std::invalid_argument("Inspector::ScriptCallStack::append: unreadable frame");
    std::array<StringImpl*, stringCount> strings{};
    std::memcpy(strings.data(), copy.data(), stringCount * sizeof(StringImpl*));
    std::array<std::optional<WriteAccess>, stringCount> counts;
    for (std::size_t i = 0; i < stringCount; ++i) {
        auto* impl = strings[i];
        if (!impl || std::find(strings.begin(), strings.begin() + i, impl) != strings.begin() + i) continue;
        unsigned original{};
        const auto increment = 2u * static_cast<unsigned>(std::count(strings.begin(), strings.end(), impl));
        if (!Aligned<StringImpl>(impl) || Overlaps(impl, sizeof(original), self, sizeof(Stack)) ||
            Overlaps(impl, sizeof(original), frames.buffer, bufferBytes) || Overlaps(impl, sizeof(original), frame, fieldBytes) ||
            !GuestCopyIn_nid_no_patch(&original, impl, sizeof(original)) || !original ||
            original > std::numeric_limits<unsigned>::max() - increment)
            throw std::invalid_argument("Inspector::ScriptCallStack::append: invalid string reference count");
        counts[i].emplace(impl, sizeof(original));
    }

    const bool grow = frames.size == frames.capacity;
    Storage storage(nullptr, nullptr);
    if (grow) {
        const std::size_t capacity = frames.capacity;
        const auto next = std::max<std::size_t>(16, capacity + capacity / 4 + 1);
        if (next > std::numeric_limits<unsigned>::max() / sizeof(Frame))
            throw std::length_error("Inspector::ScriptCallStack::append: capacity overflow");
        storage = Allocate<Frame>(next);
        frames.capacity = static_cast<unsigned>(next);
    }

    auto* const old = frames.buffer;
    {
        const WriteAccess vectorWrite(destination, sizeof(Vector));
        std::optional<WriteAccess> bufferWrite;
        if (grow) {
            if (bufferBytes) bufferWrite.emplace(old, bufferBytes);
            frames.buffer = static_cast<Frame*>(storage.get());
            for (unsigned i = 0; i < frames.size; ++i)
                ::new (static_cast<void*>(frames.buffer + i)) Frame(std::move(old[i]));
        } else {
            bufferWrite.emplace(old + frames.size, fieldBytes);
        }

        auto* added = ::new (static_cast<void*>(frames.buffer + frames.size)) Frame;
        added->functionName.impl = strings[0];
        added->scriptName.impl = strings[1];
        if constexpr (stringCount == 3) added->preRedirectURL.impl = strings[2];
        std::memcpy(reinterpret_cast<std::byte*>(added) + offsetof(Frame, sourceID), copy.data() + offsetof(Frame, sourceID), numberBytes);
        for (auto* string : strings) {
            if (string) string->refCount += 2;
        }
        ++frames.size;
        std::memcpy(destination, &frames, sizeof(frames));
        if (grow) storage.release();
    }
    if (grow && old) storage.get_deleter()(old);
}

}

extern "C" {

void APS5_VABI _ZN9Inspector15ScriptCallStackC1ERN3WTF6VectorINS_15ScriptCallFrameELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(void* self, void* frames) {
    Construct(self, frames);
}

void APS5_VABI _ZN9Inspector15ScriptCallStackC2ERN3WTF6VectorINS_15ScriptCallFrameELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(void* self, void* frames) {
    Construct(self, frames);
}

void* APS5_VABI _ZN9Inspector15ScriptCallStack6createERN3WTF6VectorINS_15ScriptCallFrameELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE(void* result, void* frames) {
    if (!Aligned<void*>(result) || !GuestWritable_nid_no_patch(result, sizeof(void*)))
        throw std::invalid_argument("Inspector::ScriptCallStack::create: unwritable result");
    WithScriptCallStackLayout([&]<typename Stack>(std::type_identity<Stack>) {
        Stack stack{};
        stack.refCount = 1;
        stack.frames = ReadVector<decltype(stack.frames)>(frames);
        auto storage = Allocate<Stack>(1);
        std::memcpy(storage.get(), &stack, sizeof(stack));
        Transfer(frames, stack.frames, result, storage.get());
        storage.release();
    });
    return result;
}

void APS5_VABI _ZN9Inspector15ScriptCallStack6appendERKNS_15ScriptCallFrameE(void* self, const void* frame) {
    WithScriptCallStackLayout([&]<typename Stack>(std::type_identity<Stack>) {
        if (!Aligned<Stack>(self) || !GuestReadable_nid_no_patch(self, sizeof(Stack)))
            throw std::invalid_argument("Inspector::ScriptCallStack::append: invalid stack");
        Append<Stack>(self, frame);
    });
}

}
