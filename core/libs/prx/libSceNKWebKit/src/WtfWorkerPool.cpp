// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/WorkerPool.cpp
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

#include "prx/libSceNKWebKit/include/WtfAutomaticThreadExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfWorkerPoolExports.hpp"
#include "prx/libSceNKWebKit/src/WtfThreadSafeRefCounted.hpp"
#include "prx/libc/include/General.hpp"

#include <cmath>
#include <limits>
#include <new>
#include <utility>

using namespace NKWebKit::WtfAbi;

namespace {

struct Worker : AutomaticThread {
    WorkerPool* pool;
    VoidCallableWrapper* task;
};

static_assert(sizeof(Worker) == 64);

template<typename TObject>
TObject& Checked(TObject* object, const char* function) {
    if (!object) GuestFault_nid_no_patch(function);
    return *object;
}

void ReleaseCallable(VoidCallableWrapper*& callable) {
    if (VoidCallableWrapper* released = std::exchange(callable, nullptr)) released->vtable->deletingDestructor(released);
}

bool ShouldSleep(WorkerPool& pool) {
    if (pool.timeout > 0 && std::isinf(pool.timeout)) return false;
    const double now = _ZN3WTF13MonotonicTime3nowEv().m_value;
    if (!std::isnan(pool.lastTimeoutTime) && now < pool.lastTimeoutTime + pool.timeout) return false;
    pool.lastTimeoutTime = now;
    return true;
}

void DestroyWorker(AutomaticThread* self) {
    ReleaseCallable(static_cast<Worker*>(self)->task);
    _ZN3WTF15AutomaticThreadD2Ev(self);
}

void APS5_VABI CompleteWorkerDestructor_nid_no_patch(AutomaticThread* self) {
    DestroyWorker(self);
}

void APS5_VABI DeletingWorkerDestructor_nid_no_patch(AutomaticThread* self) {
    DestroyWorker(self);
    _ZN3WTF8fastFreeEPv(self);
}

const char* APS5_VABI WorkerName_nid_no_patch(const AutomaticThread* self) {
    return static_cast<const Worker*>(self)->pool->name;
}

PollResult APS5_VABI PollWorker_nid_no_patch(AutomaticThread* self, const LockHolder*) {
    auto& worker = *static_cast<Worker*>(self);
    if (worker.pool->tasks.IsEmpty()) return PollResult::Wait;
    worker.task = worker.pool->tasks.TakeFirst();
    return worker.task ? PollResult::Work : PollResult::Stop;
}

WorkResult APS5_VABI RunWorker_nid_no_patch(AutomaticThread* self) {
    auto& worker = *static_cast<Worker*>(self);
    worker.task->vtable->call(worker.task);
    ReleaseCallable(worker.task);
    return WorkResult::Continue;
}

void APS5_VABI WorkerDidStart_nid_no_patch(AutomaticThread* self) {
    WorkerPool& pool = *static_cast<Worker*>(self)->pool;
    const LockHolder locker(pool.lock->lock);
    ++pool.activeWorkers;
}

void APS5_VABI WorkerIsStopping_nid_no_patch(AutomaticThread* self, const LockHolder*) {
    --static_cast<Worker*>(self)->pool->activeWorkers;
}

bool APS5_VABI WorkerShouldSleep_nid_no_patch(AutomaticThread* self, const LockHolder*) {
    return ShouldSleep(*static_cast<Worker*>(self)->pool);
}

const AutomaticThreadVtableStorage workerVtable = {
    0,
    nullptr,
    {
        &CompleteWorkerDestructor_nid_no_patch,
        &DeletingWorkerDestructor_nid_no_patch,
        &WorkerName_nid_no_patch,
        &PollWorker_nid_no_patch,
        &RunWorker_nid_no_patch,
        &WorkerDidStart_nid_no_patch,
        &WorkerIsStopping_nid_no_patch,
        &WorkerShouldSleep_nid_no_patch,
    },
};

AutomaticThread* CreateWorker(WorkerPool& pool) {
    auto* worker = new (_ZN3WTF10fastMallocEm(sizeof(Worker))) Worker{};
    InitializeAutomaticThread(*worker, *pool.lock, *pool.condition, ThreadType::Unknown, pool.timeout);
    worker->vtable = &workerVtable.dispatch;
    worker->pool = &pool;
    return worker;
}

void Construct(WorkerPool* self, const char* name, unsigned numberOfWorkers, double timeout, const char* function) {
    auto* pool = new (&Checked(self, function)) WorkerPool{};
    pool->refCount = 1;
    pool->lock = &CreateLockBox();
    pool->condition = &CreateAutomaticThreadCondition();
    pool->timeout = timeout;
    pool->lastTimeoutTime = std::numeric_limits<double>::quiet_NaN();
    pool->name = name;
    const LockHolder locker(pool->lock->lock);
    for (unsigned index = 0; index < numberOfWorkers; ++index) pool->workers.append(CreateWorker(*pool));
}

void Destroy(WorkerPool* self, const char* function) {
    WorkerPool& pool = Checked(self, function);
    {
        const LockHolder locker(Checked(pool.lock, function).lock);
        for (unsigned index = 0; index < pool.workers.size; ++index) pool.tasks.Append(nullptr);
        _ZN3WTF24AutomaticThreadCondition9notifyAllERKNS_14AbstractLockerE(pool.condition, &locker);
    }
    for (AutomaticThread* worker : pool.workers) _ZN3WTF15AutomaticThread4joinEv(worker);
    while (!pool.tasks.IsEmpty()) {
        VoidCallableWrapper* task = pool.tasks.TakeFirst();
        ReleaseCallable(task);
    }
    pool.tasks.Destroy();
    for (AutomaticThread* worker : pool.workers) ReleaseAutomaticThread(*worker);
    ReleaseAutomaticThreadCondition(pool.condition);
    ReleaseLockBox(pool.lock);
    pool.~WorkerPool();
}

}  // namespace

extern "C" {

void APS5_VABI _ZN3WTF10WorkerPoolC1ENS_12ASCIILiteralEjNS_7SecondsE(WorkerPool* self, const char* name, unsigned numberOfWorkers, double timeout) {
    Construct(self, name, numberOfWorkers, timeout, __func__);
}

void APS5_VABI _ZN3WTF10WorkerPoolC2ENS_12ASCIILiteralEjNS_7SecondsE(WorkerPool* self, const char* name, unsigned numberOfWorkers, double timeout) {
    Construct(self, name, numberOfWorkers, timeout, __func__);
}

void APS5_VABI _ZN3WTF10WorkerPoolD1Ev(WorkerPool* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN3WTF10WorkerPoolD2Ev(WorkerPool* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN3WTF10WorkerPool8postTaskEONS_8FunctionIFvvEEE(WorkerPool* self, VoidFunction* task) {
    WorkerPool& pool = Checked(self, __func__);
    VoidFunction& function = Checked(task, __func__);
    const LockHolder locker(Checked(pool.lock, __func__).lock);
    pool.tasks.Append(std::exchange(function.callableWrapper, nullptr));
    _ZN3WTF24AutomaticThreadCondition9notifyOneERKNS_14AbstractLockerE(pool.condition, &locker);
}

}
