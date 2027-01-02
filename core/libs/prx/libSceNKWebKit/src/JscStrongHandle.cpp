// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/heap/HandleSet.h
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/heap/HandleSet.cpp
/*
 * Copyright (C) 2011-2021 Apple Inc. All rights reserved.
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

// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/heap/HandleBlockInlines.h
/*
 * Copyright (C) 2013 Apple Inc. All rights reserved.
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

// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/heap/Strong.h
/*
 * Copyright (C) 2011-2019 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/JscHandleExports.hpp"

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <new>
#include <stdexcept>

namespace {

using NKWebKit::JscAbi::HandleBlock;
using NKWebKit::JscAbi::HandleBlockSize;
using NKWebKit::JscAbi::HandleNode;
using NKWebKit::JscAbi::HandleSet;
using NKWebKit::JscAbi::HandlesPerBlock;

constexpr std::uint64_t NotCellMask = 0xfffe000000000000 | 0x2;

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

bool IsCell(std::uint64_t value) {
    return !(value & NotCellMask);
}

HandleNode& NodeOf(std::uint64_t* slot) {
    return *reinterpret_cast<HandleNode*>(slot);
}

HandleSet& HandleSetOf(std::uint64_t* slot, const char* caller) {
    auto* const block = reinterpret_cast<HandleBlock*>(reinterpret_cast<std::uintptr_t>(slot) & ~(HandleBlockSize - 1));
    HandleSet* const handleSet = ReadGuest(&block->handleSet, caller);
    if (!handleSet) GuestFault_nid_no_patch(caller);
    return *handleSet;
}

void Remove(HandleNode& node, const char* caller) {
    HandleNode* const prev = ReadGuest(&node.prev, caller);
    HandleNode* const next = ReadGuest(&node.next, caller);
    if (!prev || !next) GuestFault_nid_no_patch(caller);
    WriteGuest(&prev->next, next, caller);
    WriteGuest(&next->prev, prev, caller);
    HandleNode* const nullNode = nullptr;
    WriteGuest(&node.prev, nullNode, caller);
    WriteGuest(&node.next, nullNode, caller);
}

void Push(HandleNode& sentinel, HandleNode& node, const char* caller) {
    HandleNode* const first = ReadGuest(&sentinel.next, caller);
    if (!first) GuestFault_nid_no_patch(caller);
    HandleNode* const sentinelPtr = &sentinel;
    HandleNode* const nodePtr = &node;
    WriteGuest(&node.prev, sentinelPtr, caller);
    WriteGuest(&node.next, first, caller);
    WriteGuest(&first->prev, nodePtr, caller);
    WriteGuest(&sentinel.next, nodePtr, caller);
}

void PushFree(HandleSet& handles, HandleNode& node, const char* caller) {
    HandleNode* const head = ReadGuest(&handles.freeList, caller);
    WriteGuest(&node.next, head, caller);
    HandleNode* const nodePtr = &node;
    WriteGuest(&handles.freeList, nodePtr, caller);
}

std::uint64_t* Allocate(HandleSet& handles, const char* caller) {
    if (!ReadGuest(&handles.freeList, caller)) _ZN3JSC9HandleSet4growEv(&handles);
    HandleNode* const node = ReadGuest(&handles.freeList, caller);
    if (!node) GuestFault_nid_no_patch(caller);
    HandleNode* const nextFree = ReadGuest(&node->next, caller);
    WriteGuest(&handles.freeList, nextFree, caller);
    const HandleNode empty{};
    WriteGuest(node, empty, caller);
    Push(handles.immediateList, *node, caller);
    return &node->value;
}

void Write(std::uint64_t* slot, std::uint64_t value, const char* caller) {
    const std::uint64_t previous = ReadGuest(slot, caller);
    if (!value != !previous || IsCell(value) != IsCell(previous)) {
        HandleSet& handles = HandleSetOf(slot, caller);
        HandleNode& node = NodeOf(slot);
        Remove(node, caller);
        Push(value && IsCell(value) ? handles.strongList : handles.immediateList, node, caller);
    }
    WriteGuest(slot, value, caller);
}

}  // namespace

namespace NKWebKit::JscAbi {

void RequireKnownHandles(const char* name) {
    if (ProgramWebKitVersion() != WebKitVersion::V613) NotImplemented_nid_no_patch(name);
}

Strong::Strong(const Strong& other) {
    std::uint64_t* const otherSlot = ReadGuest(&other.slot, __func__);
    if (!otherSlot) return;
    RequireKnownHandles("JSC::HandleSet of another WebKit than 613");
    slot = Allocate(HandleSetOf(otherSlot, __func__), __func__);
    Write(slot, ReadGuest(otherSlot, __func__), __func__);
}

Strong& Strong::operator=(const Strong& other) {
    std::uint64_t* const otherSlot = ReadGuest(&other.slot, __func__);
    if (!otherSlot) {
        Clear();
        return *this;
    }
    RequireKnownHandles("JSC::HandleSet of another WebKit than 613");
    if (!slot) slot = Allocate(HandleSetOf(otherSlot, __func__), __func__);
    Write(slot, ReadGuest(otherSlot, __func__), __func__);
    return *this;
}

void Strong::Clear() {
    if (!slot) return;
    RequireKnownHandles("JSC::HandleSet of another WebKit than 613");
    HandleNode& node = NodeOf(slot);
    Remove(node, __func__);
    PushFree(HandleSetOf(slot, __func__), node, __func__);
    slot = nullptr;
}

}  // namespace NKWebKit::JscAbi

extern "C" {

void APS5_VABI _ZN3JSC9HandleSet4growEv(HandleSet* self) {
    if (!self) throw std::invalid_argument("null JSC::HandleSet");
    NKWebKit::JscAbi::RequireKnownHandles(__func__);
    HandleBlock* const lastBlock = ReadGuest(&self->lastBlock, __func__);
    auto* const block = static_cast<HandleBlock*>(_ZN3WTF17fastAlignedMallocEmm(HandleBlockSize, HandleBlockSize));
    if (!block) GuestFault_nid_no_patch(__func__);
    const HandleBlock header{lastBlock, nullptr, self};
    WriteGuest(block, header, __func__);
    if (lastBlock) WriteGuest(&lastBlock->next, block, __func__);
    else WriteGuest(&self->firstBlock, block, __func__);
    WriteGuest(&self->lastBlock, block, __func__);
    auto* const nodes = reinterpret_cast<HandleNode*>(block + 1);
    const HandleNode empty{};
    for (std::size_t i = HandlesPerBlock; i--;) {
        WriteGuest(nodes + i, empty, __func__);
        PushFree(*self, *(nodes + i), __func__);
    }
}

}
