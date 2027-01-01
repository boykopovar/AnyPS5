// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/ThreadGroup.cpp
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

#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfThreadExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <atomic>
#include <cerrno>
#include <new>

namespace NKWebKit::WtfAbi {

namespace {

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

void RequireReadable(const void* source, std::size_t size, const char* caller) {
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

struct SharedCountVtable {
    void (APS5_VABI* completeDestructor)(LibcxxWeakCount* self);
    void (APS5_VABI* deletingDestructor)(LibcxxWeakCount* self);
    void (APS5_VABI* onZeroShared)(LibcxxWeakCount* self);
};

void Unlink(ThreadGroup& group, ThreadGroupMember& member) {
    (member.previous ? member.previous->next : group.head) = member.next;
    (member.next ? member.next->previous : group.tail) = member.previous;
}

ThreadGroupAddResult AddLocked(ThreadGroup& group, Thread& thread, const char* function) {
    LibcxxWeakCount* const control = ReadGuest(&group.weakControl, function);
    if (!control) GuestFault_nid_no_patch(function);
    RequireReadable(&control->sharedOwners, sizeof(control->sharedOwners), function);
    if (std::atomic_ref(control->sharedOwners).load() == ~std::uint64_t{0}) GuestFault_nid_no_patch(function);
    return AddToThreadGroup(thread, group);
}

}  // namespace

void ThreadGroupMemberTraits::Store(Entry& entry, Key key) {
    entry = new (_ZN3WTF10fastMallocEm(sizeof(ThreadGroupMember))) ThreadGroupMember{key, nullptr, nullptr};
}

bool AddMember(ThreadGroup& group, Thread& thread) {
    const auto result = group.members.Add(&thread);
    if (!result.isNewEntry) return false;
    ThreadGroupMember& member = **result.entry;
    RefThread(thread);
    member.previous = group.tail;
    (group.tail ? group.tail->next : group.head) = &member;
    group.tail = &member;
    return true;
}

void RemoveMember(ThreadGroup& group, Thread& thread) {
    ThreadGroupMember** entry = group.members.Find(&thread);
    if (!entry) return;
    ThreadGroupMember* member = *entry;
    group.members.Remove(entry);
    Unlink(group, *member);
    _ZN3WTF8fastFreeEPv(member);
    DerefThread(thread);
}

void ReleaseSharedGroup(LibcxxWeakCount& control) {
    if (std::atomic_ref(control.sharedOwners).fetch_sub(1) != 0) return;
    static_cast<const SharedCountVtable*>(control.vtable)->onZeroShared(&control);
    _ZNSt3__119__shared_weak_count14__release_weakEv_nid_postfix(&control);
}

}  // namespace NKWebKit::WtfAbi

using namespace NKWebKit::WtfAbi;

extern "C" {

void APS5_VABI _ZN3WTF11ThreadGroupD2Ev(ThreadGroup* self) {
    if (!self) GuestFault_nid_no_patch(__func__);
    RequireWritable(self, sizeof(*self), __func__);
    {
        const WordLockHolder locker(self->lock);
        for (ThreadGroupMember* member = ReadGuest(&self->head, __func__); member; member = ReadGuest(&member->next, __func__)) {
            Thread* const thread = ReadGuest(&member->thread, __func__);
            if (!thread) GuestFault_nid_no_patch(__func__);
            RemoveFromThreadGroup(*thread, *self);
        }
    }
    for (ThreadGroupMember* member = ReadGuest(&self->head, __func__); member;) {
        ThreadGroupMember* next = ReadGuest(&member->next, __func__);
        Thread* const thread = ReadGuest(&member->thread, __func__);
        if (!thread) GuestFault_nid_no_patch(__func__);
        _ZN3WTF8fastFreeEPv(member);
        DerefThread(*thread);
        member = next;
    }
    self->members.Destroy();
    if (LibcxxWeakCount* const control = ReadGuest(&self->weakControl, __func__)) _ZNSt3__119__shared_weak_count14__release_weakEv_nid_postfix(control);
}

ThreadGroupAddResult APS5_VABI _ZN3WTF11ThreadGroup3addERKNS_14AbstractLockerERNS_6ThreadE(ThreadGroup* self, const void*, Thread* thread) {
    if (!self || !thread) GuestFault_nid_no_patch(__func__);
    RequireWritable(self, sizeof(*self), __func__);
    RequireWritable(thread, sizeof(*thread), __func__);
    return AddLocked(*self, *thread, __func__);
}

ThreadGroupAddResult APS5_VABI _ZN3WTF11ThreadGroup3addERNS_6ThreadE(ThreadGroup* self, Thread* thread) {
    if (!self || !thread) GuestFault_nid_no_patch(__func__);
    RequireWritable(self, sizeof(*self), __func__);
    RequireWritable(thread, sizeof(*thread), __func__);
    const WordLockHolder locker(self->lock);
    return AddLocked(*self, *thread, __func__);
}

}
