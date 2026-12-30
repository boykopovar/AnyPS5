// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/InspectorAgentRegistry.cpp
/*
 * Copyright (C) 2013, 2015 Apple Inc. All rights reserved.
 * Copyright (C) 2011 Google Inc. All rights reserved.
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
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <stdexcept>

namespace {

struct AgentVector {
    void** buffer;
    unsigned capacity;
    unsigned size;
};

static_assert(sizeof(AgentVector) == 16);
static_assert(offsetof(AgentVector, capacity) == 8);
static_assert(offsetof(AgentVector, size) == 12);

struct StorageRange {
    std::uintptr_t begin;
    std::uintptr_t end;

    bool Overlaps(StorageRange other) const {
        return begin < other.end && other.begin < end;
    }
};

template<typename T>
StorageRange StorageFor(const void* pointer, std::size_t bytes = sizeof(T)) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    if (!address || address % alignof(T) || bytes > UINTPTR_MAX - address)
        throw std::invalid_argument("Inspector::AgentRegistry::append: invalid storage range");
    return {address, address + bytes};
}

void Commit(void* self, void* agent, void* value, const AgentVector& updated) {
    void* empty = nullptr;
    if (!GuestCopyOut_nid_no_patch(agent, &empty, sizeof(empty)))
        throw std::invalid_argument("Inspector::AgentRegistry::append: unwritable owner");
    if (!GuestCopyOut_nid_no_patch(self, &updated, sizeof(updated))) {
        GuestCopyOut_nid_no_patch(agent, &value, sizeof(value));
        throw std::invalid_argument("Inspector::AgentRegistry::append: unwritable registry");
    }
}

}

extern "C" {

void APS5_VABI _ZN9Inspector13AgentRegistry6appendESt10unique_ptrINS_18InspectorAgentBaseESt14default_deleteIS2_EE(void* self, void* agent) {
    const auto header = StorageFor<AgentVector>(self);
    const auto owner = StorageFor<void*>(agent);
    if (header.Overlaps(owner))
        throw std::invalid_argument("Inspector::AgentRegistry::append: owner overlaps registry");
    AgentVector registry{};
    void* value = nullptr;
    if (!GuestCopyIn_nid_no_patch(&registry, self, sizeof(registry)) || !GuestWritable_nid_no_patch(self, sizeof(registry)))
        throw std::invalid_argument("Inspector::AgentRegistry::append: invalid registry");
    if (!GuestCopyIn_nid_no_patch(&value, agent, sizeof(value)) || !GuestWritable_nid_no_patch(agent, sizeof(value)))
        throw std::invalid_argument("Inspector::AgentRegistry::append: invalid owner");
    if (registry.size > registry.capacity || (registry.buffer != nullptr) != (registry.capacity != 0))
        throw std::invalid_argument("Inspector::AgentRegistry::append: inconsistent vector");

    constexpr std::size_t maxCapacity = std::numeric_limits<unsigned>::max() / sizeof(void*);
    const std::size_t capacity = registry.capacity;
    const bool grow = registry.size == capacity;
    const std::size_t next = grow ? std::max<std::size_t>(16, capacity + capacity / 4 + 1) : capacity;
    if (next > maxCapacity) throw std::length_error("Inspector::AgentRegistry::append: capacity overflow");
    if (capacity) {
        const auto buffer = StorageFor<void*>(registry.buffer, capacity * sizeof(void*));
        if (buffer.Overlaps(header) || buffer.Overlaps(owner))
            throw std::invalid_argument("Inspector::AgentRegistry::append: overlapping vector storage");
    }
    const auto bytes = registry.size * sizeof(void*);
    if (bytes && (!GuestReadable_nid_no_patch(registry.buffer, bytes) || !GuestWritable_nid_no_patch(registry.buffer, bytes)))
        throw std::invalid_argument("Inspector::AgentRegistry::append: invalid buffer");

    if (!grow) {
        if (!GuestCopyOut_nid_no_patch(registry.buffer + registry.size, &value, sizeof(value)))
            throw std::invalid_argument("Inspector::AgentRegistry::append: unwritable slot");
        ++registry.size;
        Commit(self, agent, value, registry);
        return;
    }

    const auto* allocator = Jsc::WtfAbi::RegisteredFastMalloc();
    if (!allocator || !allocator->allocate || !allocator->deallocate)
        throw std::runtime_error("Inspector::AgentRegistry::append: growth requires libSceNKWebKit fastMalloc");
    std::unique_ptr<void, void (*)(void*)> storage(allocator->allocate(next * sizeof(void*)), allocator->deallocate);
    if (!storage) throw std::bad_alloc();
    auto** buffer = static_cast<void**>(storage.get());
    if (bytes && !GuestCopyIn_nid_no_patch(buffer, registry.buffer, bytes))
        throw std::invalid_argument("Inspector::AgentRegistry::append: unreadable agents");
    buffer[registry.size] = value;
    Commit(self, agent, value, {buffer, static_cast<unsigned>(next), registry.size + 1});
    storage.release();
    if (registry.buffer) allocator->deallocate(registry.buffer);
}

}
