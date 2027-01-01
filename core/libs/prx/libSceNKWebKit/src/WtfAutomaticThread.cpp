// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/AutomaticThread.cpp
/*
 * Copyright (C) 2016-2020 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/InventoryExports.hpp"
#include "prx/libSceNKWebKit/include/WtfAutomaticThreadExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WtfThreadSafeRefCounted.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <memory>
#include <new>
#include <type_traits>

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

template<typename TObject>
TObject& CheckedGuest(TObject* object, const char* caller) {
    if (!object) GuestFault_nid_no_patch(caller);
    if constexpr (std::is_const_v<TObject>)
        RequireReadable(object, sizeof(*object), caller);
    else
        RequireWritable(object, sizeof(*object), caller);
    return *object;
}

struct AutomaticThreadReference {
    explicit AutomaticThreadReference(AutomaticThread& held) : thread(held) { AddReference(thread); }
    ~AutomaticThreadReference() { ReleaseAutomaticThread(thread); }
    AutomaticThreadReference(const AutomaticThreadReference&) = delete;
    AutomaticThreadReference& operator=(const AutomaticThreadReference&) = delete;
    AutomaticThread& thread;
};

const AutomaticThreadVtable* VtableOf(const AutomaticThread& thread, const char* caller) {
    const auto* const vtable = ReadGuest(&thread.vtable, caller);
    if (!vtable) GuestFault_nid_no_patch(caller);
    return vtable;
}

PollResult CheckedPoll(AutomaticThread& thread, const LockHolder& locker, const char* caller) {
    const auto poll = ReadGuest(&VtableOf(thread, caller)->poll, caller);
    if (!poll) GuestFault_nid_no_patch(caller);
    const PollResult result = poll(&thread, &locker);
    if (result != PollResult::Work && result != PollResult::Stop && result != PollResult::Wait) GuestFault_nid_no_patch("WTF::AutomaticThread::poll");
    return result;
}

WorkResult CheckedWork(AutomaticThread& thread, const char* caller) {
    const auto work = ReadGuest(&VtableOf(thread, caller)->work, caller);
    if (!work) GuestFault_nid_no_patch(caller);
    const WorkResult result = work(&thread);
    if (result != WorkResult::Continue && result != WorkResult::Stop) GuestFault_nid_no_patch("WTF::AutomaticThread::work");
    return result;
}

void StopForTimeout(AutomaticThread& thread, const LockHolder& locker, const char* caller) {
    const auto stopping = ReadGuest(&VtableOf(thread, caller)->threadIsStopping, caller);
    if (!stopping) GuestFault_nid_no_patch(caller);
    stopping(&thread, &locker);
    WriteGuest(&thread.hasUnderlyingThread, false, caller);
}

void StopPermanently(AutomaticThread& thread, const LockHolder& locker, const char* caller) {
    WriteGuest(&thread.isRunning, false, caller);
    ConditionNotifyAll(thread.isRunningCondition);
    StopForTimeout(thread, locker, caller);
}

bool WaitForWork(AutomaticThread& thread, const char* caller) {
    auto* const lockBox = ReadGuest(&thread.lock, caller);
    const LockHolder locker(CheckedGuest(lockBox, caller).lock);
    for (;;) {
        const PollResult result = CheckedPoll(thread, locker, caller);
        if (result == PollResult::Work) return true;
        if (result == PollResult::Stop) {
            StopPermanently(thread, locker, caller);
            return false;
        }
        WriteGuest(&thread.isWaiting, true, caller);
        ConditionWaitFor(thread.waitCondition, CheckedGuest(lockBox, caller).lock, ReadGuest(&thread.timeout, caller));
        if (ReadGuest(&thread.isWaiting, caller)) {
            const auto shouldSleep = ReadGuest(&VtableOf(thread, caller)->shouldSleep, caller);
            if (!shouldSleep) GuestFault_nid_no_patch(caller);
            if (shouldSleep(&thread, &locker)) {
                WriteGuest(&thread.isWaiting, false, caller);
                StopForTimeout(thread, locker, caller);
                return false;
            }
        }
    }
}

void RunAutomaticThread(AutomaticThread& automaticThread) {
    const char* const caller = __func__;
    const AutomaticThreadReference reference(automaticThread);
    AutomaticThread& thread = reference.thread;
    const auto didStart = ReadGuest(&VtableOf(thread, caller)->threadDidStart, caller);
    if (!didStart) GuestFault_nid_no_patch(caller);
    didStart(&thread);
    while (WaitForWork(thread, caller)) {
        if (CheckedWork(thread, caller) == WorkResult::Stop) {
            auto* const lockBox = ReadGuest(&thread.lock, caller);
            const LockHolder locker(CheckedGuest(lockBox, caller).lock);
            StopPermanently(thread, locker, caller);
            return;
        }
    }
}

void StartAutomaticThread(AutomaticThread& thread, const char* caller) {
    if (!ReadGuest(&thread.isRunning, caller)) GuestFault_nid_no_patch("WTF::AutomaticThread::start");
    auto reference = std::make_shared<AutomaticThreadReference>(thread);
    WriteGuest(&thread.hasUnderlyingThread, true, caller);
    try {
        const auto name = ReadGuest(&VtableOf(thread, caller)->name, caller);
        if (!name) GuestFault_nid_no_patch(caller);
        Thread& underlying = CreateThread(
            name(&thread), [reference = std::move(reference)] { RunAutomaticThread(reference->thread); }, static_cast<ThreadType>(ReadGuest(&thread.threadType, caller)));
        DetachThread(underlying);
        DerefThread(underlying);
    } catch (...) {
        WriteGuest(&thread.hasUnderlyingThread, false, caller);
        throw;
    }
}

bool NotifyAutomaticThread(AutomaticThread& thread, const char* caller) {
    WriteGuest(&thread.isWaiting, false, caller);
    return ConditionNotifyOne(thread.waitCondition);
}

bool IsAutomaticThreadWaiting(const AutomaticThread& thread, const char* caller) {
    return ReadGuest(&thread.hasUnderlyingThread, caller) && ReadGuest(&thread.isWaiting, caller);
}

void RemoveFirst(Vector<AutomaticThread*>& threads, AutomaticThread* thread, const char* caller) {
    const unsigned size = ReadGuest(&threads.size, caller);
    AutomaticThread** const buffer = ReadGuest(&threads.buffer, caller);
    for (unsigned i = 0; i < size; ++i) {
        if (ReadGuest(&buffer[i], caller) != thread) continue;
        for (unsigned j = i + 1; j < size; ++j) WriteGuest(&buffer[j - 1], ReadGuest(&buffer[j], caller), caller);
        WriteGuest(&threads.size, size - 1, caller);
        return;
    }
}

const AutomaticThreadVtableStorage automaticThreadVtable = {
    0,
    nullptr,
    {
        &_ZN3WTF15AutomaticThreadD1Ev,
        &_ZN3WTF15AutomaticThreadD0Ev,
        &_ZNK3WTF15AutomaticThread4nameEv,
        reinterpret_cast<decltype(AutomaticThreadVtable::poll)>(&__cxa_pure_virtual_nid_postfix),
        reinterpret_cast<decltype(AutomaticThreadVtable::work)>(&__cxa_pure_virtual_nid_postfix),
        reinterpret_cast<decltype(AutomaticThreadVtable::threadDidStart)>(&_ZN3WTF15AutomaticThread14threadDidStartEv),
        reinterpret_cast<decltype(AutomaticThreadVtable::threadIsStopping)>(&_ZN3WTF15AutomaticThread16threadIsStoppingERKNS_14AbstractLockerE),
        reinterpret_cast<decltype(AutomaticThreadVtable::shouldSleep)>(reinterpret_cast<void*>(&_ZN3WTF15AutomaticThread11shouldSleepERKNS_14AbstractLockerE)),
    },
};

}  // namespace

LockBox& CreateLockBox() {
    auto* box = new (_ZN3WTF10fastMallocEm(sizeof(LockBox))) LockBox{};
    box->refCount = 1;
    return *box;
}

void ReleaseLockBox(LockBox* box) {
    if (box && DropReference(*box)) _ZN3WTF8fastFreeEPv(box);
}

AutomaticThreadCondition& CreateAutomaticThreadCondition() {
    auto* condition = static_cast<AutomaticThreadCondition*>(_ZN3WTF10fastMallocEm(sizeof(AutomaticThreadCondition)));
    _ZN3WTF24AutomaticThreadConditionC1Ev(condition);
    return *condition;
}

void ReleaseAutomaticThreadCondition(AutomaticThreadCondition* condition) {
    if (!condition || !DropReference(*condition)) return;
    condition->~AutomaticThreadCondition();
    _ZN3WTF8fastFreeEPv(condition);
}

void InitializeAutomaticThread(AutomaticThread& thread, LockBox& lock, AutomaticThreadCondition& condition, ThreadType type, double timeout) {
    thread = {};
    thread.vtable = &automaticThreadVtable.dispatch;
    thread.refCount = 1;
    thread.lock = &lock;
    thread.condition = &condition;
    thread.timeout = timeout;
    thread.threadType = static_cast<std::uint8_t>(type);
    thread.isRunning = true;
    AddReference(lock);
    AddReference(condition);
    condition.threads.append(&thread);
}

void ReleaseAutomaticThread(AutomaticThread& thread) {
    if (!DropReference(thread)) return;
    const char* const caller = __func__;
    const auto deletingDestructor = ReadGuest(&VtableOf(thread, caller)->deletingDestructor, caller);
    if (!deletingDestructor) GuestFault_nid_no_patch(caller);
    deletingDestructor(&thread);
}

}  // namespace NKWebKit::WtfAbi

using namespace NKWebKit::WtfAbi;

namespace {

template<typename TObject>
TObject& Checked(TObject* object, const char* function) {
    return CheckedGuest(object, function);
}

void RemoveThread(Vector<AutomaticThread*>& threads, AutomaticThread* thread, const char* caller) {
    RemoveFirst(threads, thread, caller);
}

void ConstructCondition(AutomaticThreadCondition* self, const char* function) {
    new (&Checked(self, function)) AutomaticThreadCondition{};
    WriteGuest(&self->refCount, decltype(self->refCount){1}, function);
}

void DestroyAutomaticThread(AutomaticThread* self, const char* function) {
    AutomaticThread& thread = Checked(self, function);
    const AutomaticThreadVtable* const vtable = &automaticThreadVtable.dispatch;
    WriteGuest(&thread.vtable, vtable, function);
    LockBox* const lock = ReadGuest(&thread.lock, function);
    AutomaticThreadCondition* const condition = ReadGuest(&thread.condition, function);
    {
        const LockHolder locker(Checked(lock, function).lock);
        RemoveThread(Checked(condition, function).threads, self, function);
    }
    AutomaticThreadCondition* const nullCondition = nullptr;
    LockBox* const nullLock = nullptr;
    WriteGuest(&thread.condition, nullCondition, function);
    ReleaseAutomaticThreadCondition(condition);
    WriteGuest(&thread.lock, nullLock, function);
    ReleaseLockBox(lock);
}

}  // namespace

extern "C" {

void APS5_VABI _ZN3WTF24AutomaticThreadConditionC1Ev(AutomaticThreadCondition* self) {
    ConstructCondition(self, __func__);
}

void APS5_VABI _ZN3WTF24AutomaticThreadConditionC2Ev(AutomaticThreadCondition* self) {
    ConstructCondition(self, __func__);
}

void APS5_VABI _ZN3WTF24AutomaticThreadConditionD1Ev(AutomaticThreadCondition* self) {
    Checked(self, __func__).~AutomaticThreadCondition();
}

void APS5_VABI _ZN3WTF24AutomaticThreadConditionD2Ev(AutomaticThreadCondition* self) {
    Checked(self, __func__).~AutomaticThreadCondition();
}

void APS5_VABI _ZN3WTF24AutomaticThreadCondition9notifyOneERKNS_14AbstractLockerE(AutomaticThreadCondition* self, const LockHolder*) {
    const char* const caller = __func__;
    AutomaticThreadCondition& condition = Checked(self, caller);
    const unsigned size = ReadGuest(&condition.threads.size, caller);
    AutomaticThread* const* const buffer = ReadGuest(&condition.threads.buffer, caller);
    for (unsigned i = 0; i < size; ++i) {
        AutomaticThread* const thread = ReadGuest(&buffer[i], caller);
        if (!IsAutomaticThreadWaiting(Checked(thread, caller), caller)) continue;
        NotifyAutomaticThread(*thread, caller);
        return;
    }
    for (unsigned i = 0; i < size; ++i) {
        AutomaticThread* const thread = ReadGuest(&buffer[i], caller);
        if (ReadGuest(&Checked(thread, caller).hasUnderlyingThread, caller)) continue;
        StartAutomaticThread(*thread, caller);
        return;
    }
    ConditionNotifyOne(condition.condition);
}

void APS5_VABI _ZN3WTF24AutomaticThreadCondition9notifyAllERKNS_14AbstractLockerE(AutomaticThreadCondition* self, const LockHolder*) {
    const char* const caller = __func__;
    AutomaticThreadCondition& condition = Checked(self, caller);
    ConditionNotifyAll(condition.condition);
    const unsigned size = ReadGuest(&condition.threads.size, caller);
    AutomaticThread* const* const buffer = ReadGuest(&condition.threads.buffer, caller);
    for (unsigned i = 0; i < size; ++i) {
        AutomaticThread* const thread = ReadGuest(&buffer[i], caller);
        if (IsAutomaticThreadWaiting(Checked(thread, caller), caller)) NotifyAutomaticThread(*thread, caller);
        else if (!ReadGuest(&thread->hasUnderlyingThread, caller)) StartAutomaticThread(*thread, caller);
    }
}

void APS5_VABI _ZN3WTF24AutomaticThreadCondition4waitERNS_4LockE(AutomaticThreadCondition* self, Lock* lock) {
    ConditionWait(Checked(self, __func__).condition, Checked(lock, __func__));
}

bool APS5_VABI _ZN3WTF24AutomaticThreadCondition7waitForERNS_4LockENS_7SecondsE(AutomaticThreadCondition* self, Lock* lock, double seconds) {
    return ConditionWaitFor(Checked(self, __func__).condition, Checked(lock, __func__), seconds);
}

void APS5_VABI _ZN3WTF15AutomaticThreadD0Ev(AutomaticThread* self) {
    DestroyAutomaticThread(self, __func__);
    _ZN3WTF8fastFreeEPv(self);
}

void APS5_VABI _ZN3WTF15AutomaticThreadD1Ev(AutomaticThread* self) {
    DestroyAutomaticThread(self, __func__);
}

void APS5_VABI _ZN3WTF15AutomaticThreadD2Ev(AutomaticThread* self) {
    DestroyAutomaticThread(self, __func__);
}

bool APS5_VABI _ZN3WTF15AutomaticThread7tryStopERKNS_14AbstractLockerE(AutomaticThread* self, const LockHolder*) {
    const char* const caller = __func__;
    AutomaticThread& thread = Checked(self, caller);
    if (!ReadGuest(&thread.isRunning, caller)) return true;
    if (ReadGuest(&thread.hasUnderlyingThread, caller)) return false;
    WriteGuest(&thread.isRunning, false, caller);
    return true;
}

bool APS5_VABI _ZN3WTF15AutomaticThread9isWaitingERKNS_14AbstractLockerE(AutomaticThread* self, const LockHolder*) {
    const char* const caller = __func__;
    return IsAutomaticThreadWaiting(Checked(self, caller), caller);
}

bool APS5_VABI _ZN3WTF15AutomaticThread6notifyERKNS_14AbstractLockerE(AutomaticThread* self, const LockHolder*) {
    const char* const caller = __func__;
    return NotifyAutomaticThread(Checked(self, caller), caller);
}

void APS5_VABI _ZN3WTF15AutomaticThread4joinEv(AutomaticThread* self) {
    const char* const caller = __func__;
    AutomaticThread& thread = Checked(self, caller);
    LockBox* const lockBox = ReadGuest(&thread.lock, caller);
    const LockHolder locker(Checked(lockBox, caller).lock);
    while (ReadGuest(&thread.isRunning, caller)) ConditionWait(thread.isRunningCondition, Checked(lockBox, caller).lock);
}

void APS5_VABI _ZN3WTF15AutomaticThread5startERKNS_14AbstractLockerE(AutomaticThread* self, const LockHolder*) {
    const char* const caller = __func__;
    StartAutomaticThread(Checked(self, caller), caller);
}

bool APS5_VABI _ZNK3WTF15AutomaticThread19hasUnderlyingThreadERKNS_14AbstractLockerE(const AutomaticThread* self, const LockHolder*) {
    const char* const caller = __func__;
    return ReadGuest(&Checked(self, caller).hasUnderlyingThread, caller);
}

const char* APS5_VABI _ZNK3WTF15AutomaticThread4nameEv(const AutomaticThread*) {
    return "WTF::AutomaticThread";
}

}
