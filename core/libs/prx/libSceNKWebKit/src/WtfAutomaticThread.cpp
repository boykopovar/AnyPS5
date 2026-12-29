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

#include <algorithm>
#include <memory>
#include <new>

namespace NKWebKit::WtfAbi {

namespace {

struct AutomaticThreadReference {
    explicit AutomaticThreadReference(AutomaticThread& held) : thread(held) { AddReference(thread); }
    ~AutomaticThreadReference() { ReleaseAutomaticThread(thread); }
    AutomaticThreadReference(const AutomaticThreadReference&) = delete;
    AutomaticThreadReference& operator=(const AutomaticThreadReference&) = delete;
    AutomaticThread& thread;
};

PollResult CheckedPoll(AutomaticThread& thread, const LockHolder& locker) {
    const PollResult result = thread.vtable->poll(&thread, &locker);
    if (result != PollResult::Work && result != PollResult::Stop && result != PollResult::Wait) GuestFault_nid_no_patch("WTF::AutomaticThread::poll");
    return result;
}

WorkResult CheckedWork(AutomaticThread& thread) {
    const WorkResult result = thread.vtable->work(&thread);
    if (result != WorkResult::Continue && result != WorkResult::Stop) GuestFault_nid_no_patch("WTF::AutomaticThread::work");
    return result;
}

void StopForTimeout(AutomaticThread& thread, const LockHolder& locker) {
    thread.vtable->threadIsStopping(&thread, &locker);
    thread.hasUnderlyingThread = false;
}

void StopPermanently(AutomaticThread& thread, const LockHolder& locker) {
    thread.isRunning = false;
    ConditionNotifyAll(thread.isRunningCondition);
    StopForTimeout(thread, locker);
}

bool WaitForWork(AutomaticThread& thread) {
    const LockHolder locker(thread.lock->lock);
    for (;;) {
        const PollResult result = CheckedPoll(thread, locker);
        if (result == PollResult::Work) return true;
        if (result == PollResult::Stop) {
            StopPermanently(thread, locker);
            return false;
        }
        thread.isWaiting = true;
        ConditionWaitFor(thread.waitCondition, thread.lock->lock, thread.timeout);
        if (thread.isWaiting && thread.vtable->shouldSleep(&thread, &locker)) {
            thread.isWaiting = false;
            StopForTimeout(thread, locker);
            return false;
        }
    }
}

void RunAutomaticThread(AutomaticThread& automaticThread) {
    const AutomaticThreadReference reference(automaticThread);
    AutomaticThread& thread = reference.thread;
    thread.vtable->threadDidStart(&thread);
    while (WaitForWork(thread)) {
        if (CheckedWork(thread) == WorkResult::Stop) {
            const LockHolder locker(thread.lock->lock);
            StopPermanently(thread, locker);
            return;
        }
    }
}

void StartAutomaticThread(AutomaticThread& thread) {
    if (!thread.isRunning) GuestFault_nid_no_patch("WTF::AutomaticThread::start");
    auto reference = std::make_shared<AutomaticThreadReference>(thread);
    thread.hasUnderlyingThread = true;
    try {
        Thread& underlying = CreateThread(
            thread.vtable->name(&thread), [reference = std::move(reference)] { RunAutomaticThread(reference->thread); }, static_cast<ThreadType>(thread.threadType));
        DetachThread(underlying);
        DerefThread(underlying);
    } catch (...) {
        thread.hasUnderlyingThread = false;
        throw;
    }
}

bool NotifyAutomaticThread(AutomaticThread& thread) {
    thread.isWaiting = false;
    return ConditionNotifyOne(thread.waitCondition);
}

bool IsAutomaticThreadWaiting(const AutomaticThread& thread) {
    return thread.hasUnderlyingThread && thread.isWaiting;
}

void RemoveFirst(Vector<AutomaticThread*>& threads, AutomaticThread* thread) {
    AutomaticThread** const found = std::find(threads.begin(), threads.end(), thread);
    if (found == threads.end()) return;
    std::copy(found + 1, threads.end(), found);
    --threads.size;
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
        reinterpret_cast<decltype(AutomaticThreadVtable::shouldSleep)>(reinterpret_cast<const void*>(&_ZN3WTF15AutomaticThread11shouldSleepERKNS_14AbstractLockerE)),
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
    if (DropReference(thread)) thread.vtable->deletingDestructor(&thread);
}

}  // namespace NKWebKit::WtfAbi

using namespace NKWebKit::WtfAbi;

template<typename TObject>
static TObject& Checked(TObject* object, const char* function) {
    if (!object) GuestFault_nid_no_patch(function);
    return *object;
}

static void ConstructCondition(AutomaticThreadCondition* self, const char* function) {
    new (&Checked(self, function)) AutomaticThreadCondition{};
    self->refCount = 1;
}

static void DestroyAutomaticThread(AutomaticThread* self, const char* function) {
    AutomaticThread& thread = Checked(self, function);
    thread.vtable = &automaticThreadVtable.dispatch;
    {
        const LockHolder locker(Checked(thread.lock, function).lock);
        RemoveFirst(Checked(thread.condition, function).threads, self);
    }
    ReleaseAutomaticThreadCondition(std::exchange(thread.condition, nullptr));
    ReleaseLockBox(std::exchange(thread.lock, nullptr));
}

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
    AutomaticThreadCondition& condition = Checked(self, __func__);
    for (AutomaticThread* thread : condition.threads) {
        if (!IsAutomaticThreadWaiting(*thread)) continue;
        NotifyAutomaticThread(*thread);
        return;
    }
    for (AutomaticThread* thread : condition.threads) {
        if (thread->hasUnderlyingThread) continue;
        StartAutomaticThread(*thread);
        return;
    }
    ConditionNotifyOne(condition.condition);
}

void APS5_VABI _ZN3WTF24AutomaticThreadCondition9notifyAllERKNS_14AbstractLockerE(AutomaticThreadCondition* self, const LockHolder*) {
    AutomaticThreadCondition& condition = Checked(self, __func__);
    ConditionNotifyAll(condition.condition);
    for (AutomaticThread* thread : condition.threads) {
        if (IsAutomaticThreadWaiting(*thread)) NotifyAutomaticThread(*thread);
        else if (!thread->hasUnderlyingThread) StartAutomaticThread(*thread);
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
    AutomaticThread& thread = Checked(self, __func__);
    if (!thread.isRunning) return true;
    if (thread.hasUnderlyingThread) return false;
    thread.isRunning = false;
    return true;
}

bool APS5_VABI _ZN3WTF15AutomaticThread9isWaitingERKNS_14AbstractLockerE(AutomaticThread* self, const LockHolder*) {
    return IsAutomaticThreadWaiting(Checked(self, __func__));
}

bool APS5_VABI _ZN3WTF15AutomaticThread6notifyERKNS_14AbstractLockerE(AutomaticThread* self, const LockHolder*) {
    return NotifyAutomaticThread(Checked(self, __func__));
}

void APS5_VABI _ZN3WTF15AutomaticThread4joinEv(AutomaticThread* self) {
    AutomaticThread& thread = Checked(self, __func__);
    const LockHolder locker(Checked(thread.lock, __func__).lock);
    while (thread.isRunning) ConditionWait(thread.isRunningCondition, thread.lock->lock);
}

void APS5_VABI _ZN3WTF15AutomaticThread5startERKNS_14AbstractLockerE(AutomaticThread* self, const LockHolder*) {
    StartAutomaticThread(Checked(self, __func__));
}

bool APS5_VABI _ZNK3WTF15AutomaticThread19hasUnderlyingThreadERKNS_14AbstractLockerE(const AutomaticThread* self, const LockHolder*) {
    return Checked(self, __func__).hasUnderlyingThread;
}

const char* APS5_VABI _ZNK3WTF15AutomaticThread4nameEv(const AutomaticThread*) {
    return "WTF::AutomaticThread";
}

}
