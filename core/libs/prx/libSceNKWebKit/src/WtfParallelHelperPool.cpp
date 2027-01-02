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

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceNKWebKit/include/InventoryExports.hpp"
#include "prx/libSceNKWebKit/include/WtfAutomaticThreadExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfParallelHelperExports.hpp"
#include "prx/libSceNKWebKit/src/WtfThreadSafeRefCounted.hpp"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <limits>
#include <new>
#include <type_traits>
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
TObject& Checked(TObject* object, const char* function) {
    if (!object) GuestFault_nid_no_patch(function);
    if constexpr (std::is_const_v<TObject>)
        RequireReadable(object, sizeof(*object), function);
    else
        RequireWritable(object, sizeof(*object), function);
    return *object;
}

void ReleaseTask(SharedTask*& task, const char* caller) {
    SharedTask* const released = ReadGuest(&task, caller);
    SharedTask* const nullTask = nullptr;
    WriteGuest(&task, nullTask, caller);
    if (released && DropReference(*released)) {
        const auto* const vtable = ReadGuest(&released->vtable, caller);
        if (!vtable) GuestFault_nid_no_patch(caller);
        const auto deletingDestructor = ReadGuest(&vtable->deletingDestructor, caller);
        if (!deletingDestructor) GuestFault_nid_no_patch(caller);
        deletingDestructor(released);
    }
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

ParallelHelperClient* ClientWithTask(ParallelHelperPool& pool, const char* caller) {
    const unsigned size = ReadGuest(&pool.clients.size, caller);
    if (!size) return nullptr;
    WeakRandom random = ReadGuest(&pool.random, caller);
    const unsigned startIndex = RandomBelow(random, size);
    WriteGuest(&pool.random, random, caller);
    ParallelHelperClient* const* const buffer = ReadGuest(&pool.clients.buffer, caller);
    for (unsigned offset = 0; offset < size; ++offset) {
        ParallelHelperClient* client = ReadGuest(&buffer[(startIndex + offset) % size], caller);
        if (ReadGuest(&Checked(client, caller).task, caller)) return client;
    }
    return nullptr;
}

SharedTask* ClaimTask(ParallelHelperClient& client, const char* caller) {
    SharedTask* const task = ReadGuest(&client.task, caller);
    if (!task) return nullptr;
    const auto activeCount = ReadGuest(&client.activeCount, caller);
    WriteGuest(&client.activeCount, static_cast<decltype(activeCount)>(activeCount + 1), caller);
    AddReference(*task);
    return task;
}

void RunTask(ParallelHelperClient& client, SharedTask* task, const char* caller) {
    if (!task) GuestFault_nid_no_patch(caller);
    const auto* const vtable = ReadGuest(&task->vtable, caller);
    if (!vtable) GuestFault_nid_no_patch(caller);
    const auto run = ReadGuest(&vtable->run, caller);
    if (!run) GuestFault_nid_no_patch(caller);
    run(task);
    auto* const pool = ReadGuest(&client.pool, caller);
    auto* const lockBox = ReadGuest(&Checked(pool, caller).lock, caller);
    const LockHolder locker(Checked(lockBox, caller).lock);
    const auto activeCount = ReadGuest(&client.activeCount, caller);
    SharedTask* const currentTask = ReadGuest(&client.task, caller);
    if (!activeCount || (currentTask && currentTask != task)) GuestFault_nid_no_patch(caller);
    ReleaseTask(client.task, caller);
    const auto remaining = static_cast<decltype(activeCount)>(activeCount - 1);
    WriteGuest(&client.activeCount, remaining, caller);
    if (!remaining) ConditionNotifyAll(pool->workComplete);
}

void FinishWithLock(ParallelHelperClient& client, const char* caller) {
    ReleaseTask(client.task, caller);
    auto* const pool = ReadGuest(&client.pool, caller);
    auto* const lockBox = ReadGuest(&Checked(pool, caller).lock, caller);
    while (ReadGuest(&client.activeCount, caller)) ConditionWait(pool->workComplete, Checked(lockBox, caller).lock);
}

void DestroyHelper(AutomaticThread* self, const char* caller) {
    ReleaseTask(Checked(static_cast<Helper*>(self), caller).task, caller);
    _ZN3WTF15AutomaticThreadD2Ev(self);
}

void APS5_VABI CompleteHelperDestructor_nid_no_patch(AutomaticThread* self) {
    DestroyHelper(self, __func__);
}

void APS5_VABI DeletingHelperDestructor_nid_no_patch(AutomaticThread* self) {
    DestroyHelper(self, __func__);
    _ZN3WTF8fastFreeEPv(self);
}

const char* APS5_VABI HelperName_nid_no_patch(const AutomaticThread* self) {
    const char* const caller = __func__;
    const auto* const pool = ReadGuest(&Checked(static_cast<const Helper*>(self), caller).pool, caller);
    const CStringBuffer* buffer = ReadGuest(&Checked(pool, caller).threadName.buffer, caller);
    return buffer ? reinterpret_cast<const char*>(buffer + 1) : nullptr;
}

PollResult APS5_VABI PollHelper_nid_no_patch(AutomaticThread* self, const LockHolder*) {
    const char* const caller = __func__;
    auto& helper = Checked(static_cast<Helper*>(self), caller);
    auto* const pool = ReadGuest(&helper.pool, caller);
    if (ReadGuest(&Checked(pool, caller).isDying, caller)) return PollResult::Stop;
    ParallelHelperClient* const client = ClientWithTask(*pool, caller);
    WriteGuest(&helper.client, client, caller);
    if (!client) return PollResult::Wait;
    WriteGuest(&helper.task, ClaimTask(*client, caller), caller);
    return PollResult::Work;
}

WorkResult APS5_VABI WorkHelper_nid_no_patch(AutomaticThread* self) {
    const char* const caller = __func__;
    auto& helper = Checked(static_cast<Helper*>(self), caller);
    RunTask(Checked(ReadGuest(&helper.client, caller), caller), ReadGuest(&helper.task, caller), caller);
    ParallelHelperClient* const nullClient = nullptr;
    WriteGuest(&helper.client, nullClient, caller);
    ReleaseTask(helper.task, caller);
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
        reinterpret_cast<decltype(AutomaticThreadVtable::shouldSleep)>(reinterpret_cast<void*>(&_ZN3WTF15AutomaticThread11shouldSleepERKNS_14AbstractLockerE)),
    },
};

AutomaticThread* CreateHelper(ParallelHelperPool& pool, const char* caller) {
    auto* helper = new (_ZN3WTF10fastMallocEm(sizeof(Helper))) Helper{};
    InitializeAutomaticThread(*helper, *ReadGuest(&pool.lock, caller), *ReadGuest(&pool.workAvailable, caller), ThreadType::Unknown, HelperTimeoutSeconds);
    helper->vtable = &helperVtable.dispatch;
    helper->pool = &pool;
    return helper;
}

void DidMakeWorkAvailable(ParallelHelperPool& pool, const LockHolder& locker, const char* caller) {
    while (ReadGuest(&pool.numThreads, caller) > ReadGuest(&pool.threads.size, caller)) pool.threads.append(CreateHelper(pool, caller));
    _ZN3WTF24AutomaticThreadCondition9notifyAllERKNS_14AbstractLockerE(ReadGuest(&pool.workAvailable, caller), &locker);
}

void ConstructPool(ParallelHelperPool* self, CString* threadName, const char* function) {
    CString& name = Checked(threadName, function);
    auto* pool = new (&Checked(self, function)) ParallelHelperPool{};
    pool->refCount = 1;
    pool->lock = &CreateLockBox();
    pool->workAvailable = &CreateAutomaticThreadCondition();
    Seed(pool->random);
    CStringBuffer* const buffer = ReadGuest(&name.buffer, function);
    WriteGuest(&pool->threadName.buffer, buffer, function);
    CStringBuffer* const nullBuffer = nullptr;
    WriteGuest(&name.buffer, nullBuffer, function);
}

void DestroyPool(ParallelHelperPool* self, const char* function) {
    ParallelHelperPool& pool = Checked(self, function);
    if (ReadGuest(&pool.clients.size, function)) GuestFault_nid_no_patch(function);
    {
        auto* const lockBox = ReadGuest(&pool.lock, function);
        const LockHolder locker(Checked(lockBox, function).lock);
        WriteGuest(&pool.isDying, true, function);
        _ZN3WTF24AutomaticThreadCondition9notifyAllERKNS_14AbstractLockerE(ReadGuest(&pool.workAvailable, function), &locker);
    }
    const unsigned threadCount = ReadGuest(&pool.threads.size, function);
    AutomaticThread* const* const threads = ReadGuest(&pool.threads.buffer, function);
    for (unsigned i = 0; i < threadCount; ++i) _ZN3WTF15AutomaticThread4joinEv(ReadGuest(&threads[i], function));
    for (unsigned i = 0; i < threadCount; ++i) ReleaseAutomaticThread(*ReadGuest(&threads[i], function));
    ReleaseAutomaticThreadCondition(ReadGuest(&pool.workAvailable, function));
    ReleaseLockBox(ReadGuest(&pool.lock, function));
    pool.~ParallelHelperPool();
}

void DestroyClient(ParallelHelperClient* self, const char* function) {
    ParallelHelperClient& client = Checked(self, function);
    ParallelHelperPool& pool = Checked(ReadGuest(&client.pool, function), function);
    {
        auto* const lockBox = ReadGuest(&pool.lock, function);
        const LockHolder locker(Checked(lockBox, function).lock);
        FinishWithLock(client, function);
        const unsigned size = ReadGuest(&pool.clients.size, function);
        ParallelHelperClient** const buffer = ReadGuest(&pool.clients.buffer, function);
        for (unsigned i = 0; i < size; ++i) {
            if (ReadGuest(&buffer[i], function) != self) continue;
            const unsigned newSize = size - 1;
            WriteGuest(&buffer[i], ReadGuest(&buffer[newSize], function), function);
            WriteGuest(&pool.clients.size, newSize, function);
            break;
        }
    }
    ParallelHelperPool* const nullPool = nullptr;
    WriteGuest(&client.pool, nullPool, function);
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
    const char* const caller = __func__;
    ParallelHelperPool& pool = Checked(self, caller);
    auto* const lockBox = ReadGuest(&pool.lock, caller);
    const LockHolder locker(Checked(lockBox, caller).lock);
    if (numThreads < ReadGuest(&pool.numThreads, caller)) return;
    WriteGuest(&pool.numThreads, numThreads, caller);
    if (ClientWithTask(pool, caller)) DidMakeWorkAvailable(pool, locker, caller);
}

void APS5_VABI _ZN3WTF18ParallelHelperPool13doSomeHelpingEv(ParallelHelperPool* self) {
    const char* const caller = __func__;
    ParallelHelperPool& pool = Checked(self, caller);
    ParallelHelperClient* client = nullptr;
    SharedTask* task = nullptr;
    {
        auto* const lockBox = ReadGuest(&pool.lock, caller);
        const LockHolder locker(Checked(lockBox, caller).lock);
        client = ClientWithTask(pool, caller);
        if (!client) return;
        task = ClaimTask(*client, caller);
    }
    RunTask(*client, task, caller);
    ReleaseTask(task, caller);
}

void APS5_VABI _ZN3WTF20ParallelHelperClientD1Ev(ParallelHelperClient* self) {
    DestroyClient(self, __func__);
}

void APS5_VABI _ZN3WTF20ParallelHelperClientD2Ev(ParallelHelperClient* self) {
    DestroyClient(self, __func__);
}

void APS5_VABI _ZN3WTF20ParallelHelperClient6finishEv(ParallelHelperClient* self) {
    const char* const caller = __func__;
    ParallelHelperClient& client = Checked(self, caller);
    auto* const pool = ReadGuest(&client.pool, caller);
    auto* const lockBox = ReadGuest(&Checked(pool, caller).lock, caller);
    const LockHolder locker(Checked(lockBox, caller).lock);
    FinishWithLock(client, caller);
}

void APS5_VABI _ZN3WTF20ParallelHelperClient13doSomeHelpingEv(ParallelHelperClient* self) {
    const char* const caller = __func__;
    ParallelHelperClient& client = Checked(self, caller);
    SharedTask* task = nullptr;
    {
        auto* const pool = ReadGuest(&client.pool, caller);
        auto* const lockBox = ReadGuest(&Checked(pool, caller).lock, caller);
        const LockHolder locker(Checked(lockBox, caller).lock);
        task = ClaimTask(client, caller);
        if (!task) return;
    }
    RunTask(client, task, caller);
    ReleaseTask(task, caller);
}

}
