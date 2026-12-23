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
 *
 * Derived from Source/JavaScriptCore/heap/HandleSet.cpp@c55364d53f971f63a709976f168d932d558b8909
 */

#include "prx/libSceJsc/include/HandleSetExports.hpp"
#include "prx/libc/include/General.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>

namespace {

using Jsc::HandleAbi::HandleNode;
using Jsc::HandleAbi::HandleNodeList;
using Jsc::HandleAbi::HandleSet;

constexpr std::uint64_t NotCellMask = 0xfffe000000000000ull | 0x2;
constexpr const char* HandleMemoryError = "JSC::HandleSet::writeBarrier: unreadable or unwritable handle memory";

bool IsCell(std::uint64_t value) {
    return !(value & NotCellMask);
}

std::uintptr_t LoadWord(const unsigned char* address) {
    std::uint64_t value = 0;
    if (!GuestCopyIn_nid_no_patch(&value, address, sizeof(value))) throw std::invalid_argument(HandleMemoryError);
    return static_cast<std::uintptr_t>(value);
}

void StoreWord(unsigned char* address, std::uintptr_t value) {
    const std::uint64_t raw = value;
    if (!GuestWritable_nid_no_patch(address, sizeof(raw)) || !GuestCopyOut_nid_no_patch(address, &raw, sizeof(raw)))
        throw std::invalid_argument(HandleMemoryError);
}

void RequireWritableWord(const unsigned char* address) {
    if (!GuestWritable_nid_no_patch(const_cast<unsigned char*>(address), sizeof(std::uintptr_t)))
        throw std::invalid_argument(HandleMemoryError);
}

} // namespace

extern "C" {

void APS5_VABI _ZN3JSC9HandleSet12writeBarrierEPNS_7JSValueERKS1_(Jsc::HandleAbi::HandleSet* self, std::uint64_t* slot, const std::uint64_t* value) {
    if (!self || !slot || !value) throw std::invalid_argument("JSC::HandleSet::writeBarrier requires a handle set, slot and value");
    const auto newValue = LoadWord(reinterpret_cast<const unsigned char*>(value));
    const auto oldValue = LoadWord(reinterpret_cast<const unsigned char*>(slot));
    if (!newValue == !oldValue && IsCell(oldValue) == IsCell(newValue)) return;

    auto* node = reinterpret_cast<unsigned char*>(slot);
    const auto prev = LoadWord(node + offsetof(HandleNode, prev));
    const auto next = LoadWord(node + offsetof(HandleNode, next));
    if (prev == 0 || next == 0) throw std::invalid_argument("JSC::HandleSet::writeBarrier: handle is not in a list");

    auto* list = reinterpret_cast<unsigned char*>(self) +
        (newValue && IsCell(newValue) ? offsetof(HandleSet, strongList) : offsetof(HandleSet, immediateList));
    auto* headLink = list + offsetof(HandleNodeList, headSentinel) + offsetof(HandleNode, next);
    const auto head = LoadWord(headLink);
    const auto newHead = prev == reinterpret_cast<std::uintptr_t>(list) ? next : head;
    RequireWritableWord(reinterpret_cast<unsigned char*>(prev) + offsetof(HandleNode, next));
    RequireWritableWord(reinterpret_cast<unsigned char*>(next) + offsetof(HandleNode, prev));
    RequireWritableWord(node + offsetof(HandleNode, prev));
    RequireWritableWord(node + offsetof(HandleNode, next));
    RequireWritableWord(headLink);
    RequireWritableWord(reinterpret_cast<unsigned char*>(newHead) + offsetof(HandleNode, prev));

    StoreWord(reinterpret_cast<unsigned char*>(prev) + offsetof(HandleNode, next), next);
    StoreWord(reinterpret_cast<unsigned char*>(next) + offsetof(HandleNode, prev), prev);
    StoreWord(node + offsetof(HandleNode, prev), reinterpret_cast<std::uintptr_t>(list));
    StoreWord(node + offsetof(HandleNode, next), newHead);
    StoreWord(headLink, reinterpret_cast<std::uintptr_t>(node));
    StoreWord(reinterpret_cast<unsigned char*>(newHead) + offsetof(HandleNode, prev), reinterpret_cast<std::uintptr_t>(node));
}

}
