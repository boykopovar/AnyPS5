// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/Threading.h
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/ThreadGroup.h
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/ListHashSet.h
/*
 * Copyright (C) 2007-2020 Apple Inc. All rights reserved.
 * Copyright (C) 2007 Justin Haygood <jhaygood@reaktix.com>
 * Copyright (C) 2017 Yusuke Suzuki <utatane.tea@gmail.com>
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer. 
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution. 
 * 3.  Neither the name of Apple Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission. 
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Copyright (C) 2017 Yusuke Suzuki <utatane.tea@gmail.com>.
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

/*
 * Copyright (C) 2005-2019 Apple Inc. All rights reserved.
 * Copyright (C) 2011, Benjamin Poulain <ikipou@gmail.com>
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
 */

#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfHashTable.hpp"
#include "prx/libSceNKWebKit/src/WtfLocking.hpp"
#include "prx/libSceNKWebKit/src/WtfMemoryTypes.hpp"
#include "prx/libc/include/LibcxxWeakCount.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>

namespace NKWebKit::WtfAbi {

struct ThreadGroup;

struct ThreadGroupReference {
    ThreadGroup* key{nullptr};
    ThreadGroup* group{nullptr};
    LibcxxWeakCount* control{nullptr};

    ThreadGroupReference() = default;
    ThreadGroupReference(const ThreadGroupReference&) = delete;
    ThreadGroupReference& operator=(const ThreadGroupReference&) = delete;
    ThreadGroupReference(ThreadGroupReference&& other) noexcept
        : key(other.key), group(other.group), control(std::exchange(other.control, nullptr)) {}
    ~ThreadGroupReference();
};

struct ThreadGroupMapTraits {
    using Entry = ThreadGroupReference;
    using Key = ThreadGroup*;

    static unsigned Hash(Key key) { return HashPointer(key); }
    static Key KeyOf(const Entry& entry) { return entry.key; }
    static bool Matches(const Entry& entry, Key key) { return entry.key == key; }
    static bool IsEmpty(const Entry& entry) { return !entry.key; }
    static bool IsDeleted(const Entry& entry) { return reinterpret_cast<std::intptr_t>(entry.key) == -1; }
    static void Store(Entry& entry, Key key) { entry.key = key; }
    static void MarkDeleted(Entry& entry) { entry.key = reinterpret_cast<ThreadGroup*>(std::intptr_t{-1}); }
};

enum class ThreadType : int { Unknown, JavaScript, Compiler, GarbageCollection, Network, Graphics, Audio };

enum class JoinableState : std::uint8_t { Joinable, Joined, Detached };

inline constexpr std::uint8_t ThreadIsShuttingDown = 1 << 0;
inline constexpr std::uint8_t ThreadDidExit = 1 << 1;
inline constexpr std::uint8_t ThreadIsDestroyedOnce = 1 << 2;
inline constexpr std::uint8_t ThreadIsCompilationThread = 1 << 3;
inline constexpr std::uint8_t ThreadDidUnregisterFromAllThreads616 = 1 << 4;

inline unsigned ThreadGCTypeShift() {
    return ProgramWebKitVersion() == WebKitVersion::V616 ? 6 : 4;
}

inline std::uint8_t ThreadGCTypeMask() {
    return static_cast<std::uint8_t>(3 << ThreadGCTypeShift());
}

struct Thread {
    std::uint32_t refCount;
    JoinableState joinableState;
    std::uint8_t flags;
    bool didUnregisterFromAllThreads;
    WordLock mutex;
    WTF::StackBounds stack;
    HashTable<ThreadGroupMapTraits> threadGroupMap;
    Pthread handle;
};

struct ThreadState {
    void* platformRegisters;
    unsigned suspendCount;
    void* currentAtomStringTable;
    void* defaultAtomStringTable;
    void* savedStackPointerAtVMEntry;
    void* savedLastStackTop;
    void* apiData;
};

struct ThreadClientData;

struct ThreadClientDataVtable {
    void (APS5_VABI* completeDestructor)(ThreadClientData* self);
    void (APS5_VABI* deletingDestructor)(ThreadClientData* self);
};

struct ThreadClientData {
    const ThreadClientDataVtable* vtable;
    std::uint32_t refCount;
};

struct Thread610 {
    Thread thread;
    ThreadState state;
};

struct Thread613 {
    Thread thread;
    std::uint32_t uid;
    ThreadState state;
};

struct Thread616 {
    Thread thread;
    std::uint32_t uid;
    ThreadState state;
    ThreadClientData* clientData;
};

struct ThreadGroupMember {
    Thread* thread;
    ThreadGroupMember* previous;
    ThreadGroupMember* next;
};

struct ThreadGroupMemberTraits {
    using Entry = ThreadGroupMember*;
    using Key = Thread*;

    static unsigned Hash(Key key) { return HashPointer(key); }
    static Key KeyOf(Entry entry) { return entry->thread; }
    static bool Matches(Entry entry, Key key) { return entry->thread == key; }
    static bool IsEmpty(Entry entry) { return !entry; }
    static bool IsDeleted(Entry entry) { return reinterpret_cast<std::intptr_t>(entry) == -1; }
    static void Store(Entry& entry, Key key);
    static void MarkDeleted(Entry& entry) { entry = reinterpret_cast<ThreadGroupMember*>(std::intptr_t{-1}); }
};

struct ThreadGroup {
    ThreadGroup* weakSelf;
    LibcxxWeakCount* weakControl;
    WordLock lock;
    HashTable<ThreadGroupMemberTraits> members;
    ThreadGroupMember* head;
    ThreadGroupMember* tail;
};

enum class ThreadGroupAddResult : int { NewlyAdded, AlreadyAdded, NotAdded };

Thread* CurrentThreadMayBeNull();
Thread& CurrentThread();
Thread& CreateThread(const char* name, std::function<void()> entryPoint, ThreadType type);
void RefThread(Thread& thread);
void DerefThread(Thread& thread);
void DetachThread(Thread& thread);

ThreadGroupAddResult AddToThreadGroup(Thread& thread, ThreadGroup& group);
void RemoveFromThreadGroup(Thread& thread, ThreadGroup& group);
bool AddMember(ThreadGroup& group, Thread& thread);
void RemoveMember(ThreadGroup& group, Thread& thread);
void ReleaseSharedGroup(LibcxxWeakCount& control);

static_assert(sizeof(ThreadGroupReference) == 24);
static_assert(sizeof(Thread) == 48);
static_assert(offsetof(Thread, joinableState) == 4);
static_assert(offsetof(Thread, flags) == 5);
static_assert(offsetof(Thread, didUnregisterFromAllThreads) == 6);
static_assert(offsetof(Thread, mutex) == 8);
static_assert(offsetof(Thread, stack) == 16);
static_assert(offsetof(Thread, threadGroupMap) == 32);
static_assert(offsetof(Thread, handle) == 40);
static_assert(sizeof(ThreadState) == 56);
static_assert(offsetof(ThreadState, suspendCount) == 8);
static_assert(offsetof(ThreadState, currentAtomStringTable) == 16);
static_assert(offsetof(ThreadState, defaultAtomStringTable) == 24);
static_assert(offsetof(ThreadState, savedStackPointerAtVMEntry) == 32);
static_assert(offsetof(ThreadState, savedLastStackTop) == 40);
static_assert(offsetof(ThreadState, apiData) == 48);
static_assert(sizeof(ThreadClientData) == 16);
static_assert(offsetof(ThreadClientData, refCount) == 8);
static_assert(sizeof(Thread610) == 104);
static_assert(offsetof(Thread610, state) == 48);
static_assert(sizeof(Thread613) == 112);
static_assert(offsetof(Thread613, uid) == 48);
static_assert(offsetof(Thread613, state) == 56);
static_assert(sizeof(Thread616) == 120);
static_assert(offsetof(Thread616, uid) == 48);
static_assert(offsetof(Thread616, state) == 56);
static_assert(offsetof(Thread616, clientData) == 112);
static_assert(sizeof(ThreadGroupMember) == 24);
static_assert(sizeof(ThreadGroup) == 48);
static_assert(offsetof(ThreadGroup, lock) == 16);
static_assert(offsetof(ThreadGroup, members) == 24);
static_assert(offsetof(ThreadGroup, head) == 32);
static_assert(offsetof(ThreadGroup, tail) == 40);

}  // namespace NKWebKit::WtfAbi
