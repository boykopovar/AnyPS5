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

#include <new>
#include <stdexcept>

namespace {

using NKWebKit::JscAbi::HandleBlock;
using NKWebKit::JscAbi::HandleBlockSize;
using NKWebKit::JscAbi::HandleNode;
using NKWebKit::JscAbi::HandleSet;
using NKWebKit::JscAbi::HandlesPerBlock;

constexpr std::uint64_t NotCellMask = 0xfffe000000000000 | 0x2;

bool IsCell(std::uint64_t value) {
    return !(value & NotCellMask);
}

HandleNode& NodeOf(std::uint64_t* slot) {
    return *reinterpret_cast<HandleNode*>(slot);
}

HandleSet& HandleSetOf(std::uint64_t* slot) {
    return *reinterpret_cast<HandleBlock*>(reinterpret_cast<std::uintptr_t>(slot) & ~(HandleBlockSize - 1))->handleSet;
}

void Remove(HandleNode& node) {
    node.prev->next = node.next;
    node.next->prev = node.prev;
    node.prev = nullptr;
    node.next = nullptr;
}

void Push(HandleNode& sentinel, HandleNode& node) {
    node.prev = &sentinel;
    node.next = sentinel.next;
    sentinel.next->prev = &node;
    sentinel.next = &node;
}

void PushFree(HandleSet& handles, HandleNode& node) {
    node.next = handles.freeList;
    handles.freeList = &node;
}

std::uint64_t* Allocate(HandleSet& handles) {
    if (!handles.freeList) _ZN3JSC9HandleSet4growEv(&handles);
    HandleNode* const node = handles.freeList;
    handles.freeList = node->next;
    new (node) HandleNode{};
    Push(handles.immediateList, *node);
    return &node->value;
}

void Write(std::uint64_t* slot, std::uint64_t value) {
    if (!value != !*slot || IsCell(value) != IsCell(*slot)) {
        HandleSet& handles = HandleSetOf(slot);
        HandleNode& node = NodeOf(slot);
        Remove(node);
        Push(value && IsCell(value) ? handles.strongList : handles.immediateList, node);
    }
    *slot = value;
}

}  // namespace

namespace NKWebKit::JscAbi {

void RequireKnownHandles(const char* name) {
    if (ProgramWebKitVersion() != WebKitVersion::V613) NotImplemented_nid_no_patch(name);
}

Strong::Strong(const Strong& other) {
    if (!other.slot) return;
    RequireKnownHandles("JSC::HandleSet of another WebKit than 613");
    slot = Allocate(HandleSetOf(other.slot));
    Write(slot, other.Get());
}

Strong& Strong::operator=(const Strong& other) {
    if (!other.slot) {
        Clear();
        return *this;
    }
    RequireKnownHandles("JSC::HandleSet of another WebKit than 613");
    if (!slot) slot = Allocate(HandleSetOf(other.slot));
    Write(slot, other.Get());
    return *this;
}

void Strong::Clear() {
    if (!slot) return;
    RequireKnownHandles("JSC::HandleSet of another WebKit than 613");
    HandleNode& node = NodeOf(slot);
    Remove(node);
    PushFree(HandleSetOf(slot), node);
    slot = nullptr;
}

}  // namespace NKWebKit::JscAbi

extern "C" {

void APS5_VABI _ZN3JSC9HandleSet4growEv(HandleSet* self) {
    if (!self) throw std::invalid_argument("null JSC::HandleSet");
    NKWebKit::JscAbi::RequireKnownHandles(__func__);
    auto* const block = new (_ZN3WTF17fastAlignedMallocEmm(HandleBlockSize, HandleBlockSize)) HandleBlock{self->lastBlock, nullptr, self};
    (self->lastBlock ? self->lastBlock->next : self->firstBlock) = block;
    self->lastBlock = block;
    auto* const nodes = reinterpret_cast<HandleNode*>(block + 1);
    for (std::size_t i = HandlesPerBlock; i--;) PushFree(*self, *new (nodes + i) HandleNode{});
}

}
