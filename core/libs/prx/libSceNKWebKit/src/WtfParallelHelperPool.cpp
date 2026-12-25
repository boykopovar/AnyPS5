// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/ParallelHelperPool.cpp
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/WeakRandom.h
/*
 * Copyright (C) 2015-2017 Apple Inc. All rights reserved.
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
 * Copyright (C) 2009, 2015 Apple Inc. All rights reserved.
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
 *
 * Vigna, Sebastiano (2014). "Further scramblings of Marsaglia's xorshift
 * generators". arXiv:1404.0390 (http://arxiv.org/abs/1404.0390)
 *
 * See also https://en.wikipedia.org/wiki/Xorshift.
 */

#include "prx/libSceNKWebKit/include/InventoryExports.hpp"
#include "prx/libSceNKWebKit/include/WtfAutomaticThreadExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfParallelHelperExports.hpp"
#include "prx/libSceNKWebKit/src/WtfThreadSafeRefCounted.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <limits>
#include <new>
#include <utility>

using namespace NKWebKit::WtfAbi;

namespace {

constexpr double HelperTimeoutSeconds = 10;

struct Helper : AutomaticThread {
    ParallelHelperPool* pool;
    ParallelHelperClient* client;
    SharedTask* task;
};

static_assert(sizeof(Helper) == 72);

template<typename TObject>
TObject& Checked(TObject* object, const char* function) {
    if (!object) GuestFault_nid_no_patch(function);
    return *object;
}

void ReleaseTask(SharedTask*& task) {
    SharedTask* const released = std::exchange(task, nullptr);
    if (released && DropReference(*released)) released->vtable->deletingDestructor(released);
}

std::uint64_t Advance(WeakRandom& random) {
    std::uint64_t next = random.low;
    const std::uint64_t high = random.high;
    random.low = high;
    next ^= next << 23;
    next ^= next >> 17;
    next ^= high ^ (high >> 26);
    random.high = next;
    return random.high + random.low;
}

unsigned RandomBelow(WeakRandom& random, unsigned limit) {
    if (limit <= 1) return 0;
    const std::uint64_t cutoff = (std::uint64_t{std::numeric_limits<unsigned>::max()} + 1) / limit * limit;
    for (;;) {
        const std::uint64_t value = static_cast<unsigned>(Advance(random));
        if (value < cutoff) return static_cast<unsigned>(value % limit);
    }
}

void Seed(WeakRandom& random) {
    _ZN3WTF29cryptographicallyRandomValuesEPvm(&random.seed, sizeof(random.seed));
    random.low = random.seed ? random.seed : 1;
    random.high = random.low;
    Advance(random);
}

ParallelHelperClient* ClientWithTask(ParallelHelperPool& pool) {
    const unsigned startIndex = RandomBelow(pool.random, pool.clients.size);
    for (unsigned offset = 0; offset < pool.clients.size; ++offset) {
        ParallelHelperClient* client = pool.clients[(startIndex + offset) % pool.clients.size];
        if (client->task) return client;
    }
    return nullptr;
}

SharedTask* ClaimTask(ParallelHelperClient& client) {
    if (!client.task) return nullptr;
    ++client.activeCount;
    AddReference(*client.task);
    return client.task;
}

void RunTask(ParallelHelperClient& client, SharedTask* task) {
    if (!client.activeCount || !task) GuestFault_nid_no_patch("WTF::ParallelHelperClient::runTask");
    task->vtable->run(task);
    const LockHolder locker(client.pool->lock->lock);
    if (!client.activeCount || (client.task && client.task != task)) GuestFault_nid_no_patch("WTF::ParallelHelperClient::runTask");
    ReleaseTask(client.task);
    if (!--client.activeCount) ConditionNotifyAll(client.pool->workComplete);
}

void FinishWithLock(ParallelHelperClient& client) {
    ReleaseTask(client.task);
    while (client.activeCount) ConditionWait(client.pool->workComplete, client.pool->lock->lock);
}

void DestroyHelper(AutomaticThread* self) {
    ReleaseTask(static_cast<Helper*>(self)->task);
    _ZN3WTF15AutomaticThreadD2Ev(self);
}

void APS5_VABI CompleteHelperDestructor_nid_no_patch(AutomaticThread* self) {
    DestroyHelper(self);
}

void APS5_VABI DeletingHelperDestructor_nid_no_patch(AutomaticThread* self) {
    DestroyHelper(self);
    _ZN3WTF8fastFreeEPv(self);
}

const char* APS5_VABI HelperName_nid_no_patch(const AutomaticThread* self) {
    const CStringBuffer* buffer = static_cast<const Helper*>(self)->pool->threadName.buffer;
    return buffer ? reinterpret_cast<const char*>(buffer + 1) : nullptr;
}

PollResult APS5_VABI PollHelper_nid_no_patch(AutomaticThread* self, const LockHolder*) {
    auto& helper = *static_cast<Helper*>(self);
    if (helper.pool->isDying) return PollResult::Stop;
    helper.client = ClientWithTask(*helper.pool);
    if (!helper.client) return PollResult::Wait;
    helper.task = ClaimTask(*helper.client);
    return PollResult::Work;
}

WorkResult APS5_VABI WorkHelper_nid_no_patch(AutomaticThread* self) {
    auto& helper = *static_cast<Helper*>(self);
    RunTask(*helper.client, helper.task);
    helper.client = nullptr;
    ReleaseTask(helper.task);
    return WorkResult::Continue;
}

const AutomaticThreadVtableStorage helperVtable = {
    0,
    nullptr,
    {
        &CompleteHelperDestructor_nid_no_patch,
        &DeletingHelperDestructor_nid_no_patch,
        &HelperName_nid_no_patch,
        &PollHelper_nid_no_patch,
        &WorkHelper_nid_no_patch,
        reinterpret_cast<decltype(AutomaticThreadVtable::threadDidStart)>(&_ZN3WTF15AutomaticThread14threadDidStartEv),
        reinterpret_cast<decltype(AutomaticThreadVtable::threadIsStopping)>(&_ZN3WTF15AutomaticThread16threadIsStoppingERKNS_14AbstractLockerE),
        reinterpret_cast<decltype(AutomaticThreadVtable::shouldSleep)>(reinterpret_cast<const void*>(&_ZN3WTF15AutomaticThread11shouldSleepERKNS_14AbstractLockerE)),
    },
};

AutomaticThread* CreateHelper(ParallelHelperPool& pool) {
    auto* helper = new (_ZN3WTF10fastMallocEm(sizeof(Helper))) Helper{};
    InitializeAutomaticThread(*helper, *pool.lock, *pool.workAvailable, ThreadType::Unknown, HelperTimeoutSeconds);
    helper->vtable = &helperVtable.dispatch;
    helper->pool = &pool;
    return helper;
}

void DidMakeWorkAvailable(ParallelHelperPool& pool, const LockHolder& locker) {
    while (pool.numThreads > pool.threads.size) pool.threads.append(CreateHelper(pool));
    _ZN3WTF24AutomaticThreadCondition9notifyAllERKNS_14AbstractLockerE(pool.workAvailable, &locker);
}

void ConstructPool(ParallelHelperPool* self, CString* threadName, const char* function) {
    CString& name = Checked(threadName, function);
    auto* pool = new (&Checked(self, function)) ParallelHelperPool{};
    pool->refCount = 1;
    pool->lock = &CreateLockBox();
    pool->workAvailable = &CreateAutomaticThreadCondition();
    Seed(pool->random);
    std::swap(pool->threadName.buffer, name.buffer);
}

void DestroyPool(ParallelHelperPool* self, const char* function) {
    ParallelHelperPool& pool = Checked(self, function);
    if (pool.clients.size) GuestFault_nid_no_patch(function);
    {
        const LockHolder locker(pool.lock->lock);
        pool.isDying = true;
        _ZN3WTF24AutomaticThreadCondition9notifyAllERKNS_14AbstractLockerE(pool.workAvailable, &locker);
    }
    for (AutomaticThread* thread : pool.threads) _ZN3WTF15AutomaticThread4joinEv(thread);
    for (AutomaticThread* thread : pool.threads) ReleaseAutomaticThread(*thread);
    ReleaseAutomaticThreadCondition(pool.workAvailable);
    ReleaseLockBox(pool.lock);
    pool.~ParallelHelperPool();
}

void DestroyClient(ParallelHelperClient* self, const char* function) {
    ParallelHelperClient& client = Checked(self, function);
    ParallelHelperPool& pool = Checked(client.pool, function);
    {
        const LockHolder locker(pool.lock->lock);
        FinishWithLock(client);
        ParallelHelperClient** const found = std::find(pool.clients.begin(), pool.clients.end(), self);
        if (found != pool.clients.end()) *found = pool.clients[--pool.clients.size];
    }
    client.pool = nullptr;
    if (!DropReference(pool)) return;
    DestroyPool(&pool, function);
    _ZN3WTF8fastFreeEPv(&pool);
}

}  // namespace

extern "C" {

void APS5_VABI _ZN3WTF18ParallelHelperPoolC1EONS_7CStringE(ParallelHelperPool* self, CString* threadName) {
    ConstructPool(self, threadName, __func__);
}

void APS5_VABI _ZN3WTF18ParallelHelperPoolC2EONS_7CStringE(ParallelHelperPool* self, CString* threadName) {
    ConstructPool(self, threadName, __func__);
}

void APS5_VABI _ZN3WTF18ParallelHelperPoolD1Ev(ParallelHelperPool* self) {
    DestroyPool(self, __func__);
}

void APS5_VABI _ZN3WTF18ParallelHelperPoolD2Ev(ParallelHelperPool* self) {
    DestroyPool(self, __func__);
}

void APS5_VABI _ZN3WTF18ParallelHelperPool13ensureThreadsEj(ParallelHelperPool* self, unsigned numThreads) {
    ParallelHelperPool& pool = Checked(self, __func__);
    const LockHolder locker(pool.lock->lock);
    if (numThreads < pool.numThreads) return;
    pool.numThreads = numThreads;
    if (ClientWithTask(pool)) DidMakeWorkAvailable(pool, locker);
}

void APS5_VABI _ZN3WTF18ParallelHelperPool13doSomeHelpingEv(ParallelHelperPool* self) {
    ParallelHelperPool& pool = Checked(self, __func__);
    ParallelHelperClient* client = nullptr;
    SharedTask* task = nullptr;
    {
        const LockHolder locker(pool.lock->lock);
        client = ClientWithTask(pool);
        if (!client) return;
        task = ClaimTask(*client);
    }
    RunTask(*client, task);
    ReleaseTask(task);
}

void APS5_VABI _ZN3WTF20ParallelHelperClientD1Ev(ParallelHelperClient* self) {
    DestroyClient(self, __func__);
}

void APS5_VABI _ZN3WTF20ParallelHelperClientD2Ev(ParallelHelperClient* self) {
    DestroyClient(self, __func__);
}

void APS5_VABI _ZN3WTF20ParallelHelperClient6finishEv(ParallelHelperClient* self) {
    ParallelHelperClient& client = Checked(self, __func__);
    const LockHolder locker(Checked(client.pool, __func__).lock->lock);
    FinishWithLock(client);
}

void APS5_VABI _ZN3WTF20ParallelHelperClient13doSomeHelpingEv(ParallelHelperClient* self) {
    ParallelHelperClient& client = Checked(self, __func__);
    SharedTask* task = nullptr;
    {
        const LockHolder locker(Checked(client.pool, __func__).lock->lock);
        task = ClaimTask(client);
        if (!task) return;
    }
    RunTask(client, task);
    ReleaseTask(task);
}

}
