// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/RunLoop.cpp
// Derived from https://www.playstation.com/en-us/oss/ps5/webkit/ (WebKit-800.zip): Source/WTF/wtf/generic/RunLoopGeneric.cpp
/*
 * Copyright (C) 2010 Apple Inc. All rights reserved.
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

/*
 * Copyright (C) 2016 Konstantin Tokavev <annulen@yandex.ru>
 * Copyright (C) 2016 Yusuke Suzuki <utatane.tea@gmail.com>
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
#include "prx/libSceNKWebKit/include/WtfRunLoopExports.hpp"
#include "prx/libSceNKWebKit/include/WtfThreadFlagsExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/WtfLocking.hpp"
#include "prx/libSceNKWebKit/src/WtfThreadSafeRefCounted.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <algorithm>
#include <atomic>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>

using namespace NKWebKit::WtfAbi;

namespace {

enum class RunMode { Iterate, Drain };

std::atomic<RunLoop*> mainRunLoop{nullptr};

template<typename TObject>
TObject& Checked(TObject* object, const char* function) {
    if (!object) GuestFault_nid_no_patch(function);
    return *object;
}

VoidCallableWrapper* TakeCallable(VoidFunction* function, const char* caller) {
    return &Checked(std::exchange(Checked(function, caller).callableWrapper, nullptr), caller);
}

class CallableReference {
public:
    explicit CallableReference(VoidCallableWrapper* owned) : callable(owned) {}
    CallableReference(const CallableReference&) = delete;
    CallableReference& operator=(const CallableReference&) = delete;
    ~CallableReference() {
        if (callable) callable->vtable->deletingDestructor(callable);
    }

    void Call() const { callable->vtable->call(callable); }

private:
    VoidCallableWrapper* callable;
};

void DestroyFunctions(Deque<VoidCallableWrapper*>& functions) {
    while (!functions.IsEmpty()) const CallableReference function(functions.TakeFirst());
    functions.Destroy();
}

void ReleaseTask(ScheduledTask* task) {
    if (DropReference(*task)) _ZN3WTF8fastFreeEPv(task);
}

void ReleaseRunLoop(RunLoop* loop) {
    if (DropReference(*loop)) loop->vtable->deletingDestructor(loop);
}

bool IsScheduled(const RunLoop& loop, const ScheduledTask& task) {
    return std::find(loop.schedules.begin(), loop.schedules.end(), &task) != loop.schedules.end();
}

void ScheduleOwned(RunLoop& loop, ScheduledTask* task) {
    Vector<ScheduledTask*>& schedules = loop.schedules;
    const auto runsEarlier = [](const ScheduledTask* first, const ScheduledTask* second) { return first->scheduledTimePoint < second->scheduledTimePoint; };
    const auto position = std::upper_bound(schedules.begin(), schedules.end(), task, runsEarlier) - schedules.begin();
    schedules.append(task);
    std::rotate(schedules.begin() + position, schedules.end() - 1, schedules.end());
}

ScheduledTask* TakeFirstSchedule(RunLoop& loop) {
    Vector<ScheduledTask*>& schedules = loop.schedules;
    std::rotate(schedules.begin(), schedules.begin() + 1, schedules.end());
    return schedules[--schedules.size];
}

void Unschedule(RunLoop& loop, ScheduledTask& task) {
    Vector<ScheduledTask*>& schedules = loop.schedules;
    auto* end = std::remove(schedules.begin(), schedules.end(), &task);
    while (schedules.end() != end) {
        --schedules.size;
        ReleaseTask(&task);
    }
}

void UpdateReadyTime(ScheduledTask& task) {
    task.scheduledTimePoint = _ZN3WTF13MonotonicTime3nowEv().m_value;
    if (task.fireInterval != 0) task.scheduledTimePoint += task.fireInterval;
}

void Fire(ScheduledTask& task) {
    if (!task.isActive) return;
    if (!task.isRepeating) task.isActive = false;
    if (task.isActive) UpdateReadyTime(task);
    task.timer->vtable->fired(task.timer);
}

void WakeUpLocked(RunLoop& loop) {
    loop.pendingTasks = true;
    ConditionNotifyOne(loop.readyToRun);
    if (loop.wakeUpCallback) loop.wakeUpCallback->vtable->call(loop.wakeUpCallback);
}

void WakeUp(RunLoop& loop) {
    const LockHolder locker(loop.loopLock);
    WakeUpLocked(loop);
}

void PerformWork(RunLoop& loop) {
    {
        const LockHolder locker(loop.nextIterationLock);
        while (!loop.currentIteration.IsEmpty()) loop.nextIteration.Prepend(loop.currentIteration.TakeLast());
        loop.currentIteration.Destroy();
        loop.currentIteration = std::exchange(loop.nextIteration, {});
    }
    bool didSuspendFunctions = false;
    while (!loop.currentIteration.IsEmpty()) {
        if (loop.isFunctionDispatchSuspended) {
            didSuspendFunctions = true;
            break;
        }
        const CallableReference function(loop.currentIteration.TakeFirst());
        function.Call();
    }
    loop.isFunctionDispatchSuspended = false;
    loop.hasSuspendedFunctions = didSuspendFunctions;
    if (didSuspendFunctions) WakeUp(loop);
}

class RunningLoop {
public:
    explicit RunningLoop(RunLoop& target) : loop(target) {
        const LockHolder locker(loop.loopLock);
        loop.mainLoops.append(&status);
    }
    RunningLoop(const RunningLoop&) = delete;
    RunningLoop& operator=(const RunningLoop&) = delete;

    ~RunningLoop() {
        while (!firedTimers.IsEmpty()) FinishFirstTimer();
        firedTimers.Destroy();
        if (hasFinished) return;
        const LockHolder locker(loop.loopLock);
        loop.pendingTasks = true;
        FinishLocked();
    }

    bool PopulateTasks(RunMode mode) {
        const LockHolder locker(loop.loopLock);
        if (mode == RunMode::Drain) WaitForWork();
        if (IsStopped()) {
            FinishLocked();
            return false;
        }
        loop.pendingTasks = false;
        if (mode == RunMode::Iterate) status = RunLoopStatus::Stopping;
        const double now = _ZN3WTF13MonotonicTime3nowEv().m_value;
        while (loop.schedules.size && !(loop.schedules[0]->scheduledTimePoint > now)) firedTimers.Append(TakeFirstSchedule(loop));
        return true;
    }

    void FireTimers() {
        while (!firedTimers.IsEmpty()) {
            Fire(*firedTimers.First());
            FinishFirstTimer();
        }
    }

private:
    bool IsStopped() const { return status == RunLoopStatus::Stopping || loop.shutdown; }

    void FinishLocked() {
        hasFinished = true;
        if (!--loop.mainLoops.size) ConditionNotifyOne(loop.stopCondition);
    }

    void WaitForWork() {
        const double sleepUntil = loop.schedules.size ? loop.schedules[0]->scheduledTimePoint : std::numeric_limits<double>::infinity();
        while (!loop.pendingTasks && !IsStopped()) {
            if (!ConditionWaitUntil(loop.readyToRun, loop.loopLock, {sleepUntil, WTF::ClockType::Monotonic})) return;
        }
    }

    void FinishFirstTimer() {
        ScheduledTask* task = firedTimers.TakeFirst();
        {
            const LockHolder locker(loop.loopLock);
            if (task->isActive && !IsScheduled(loop, *task)) return ScheduleOwned(loop, task);
        }
        ReleaseTask(task);
    }

    RunLoop& loop;
    RunLoopStatus status = RunLoopStatus::Clear;
    bool hasFinished = false;
    Deque<ScheduledTask*> firedTimers{};
};

void Run(RunLoop& loop, RunMode mode) {
    RunningLoop running(loop);
    while (running.PopulateTasks(mode)) {
        running.FireTimers();
        PerformWork(loop);
    }
}

void DestroyRunLoop(RunLoop& loop) {
    {
        const LockHolder locker(loop.loopLock);
        loop.shutdown = true;
        ConditionNotifyOne(loop.readyToRun);
        if (loop.mainLoops.size) ConditionWait(loop.stopCondition, loop.loopLock);
    }
    { const CallableReference wakeUpCallback(std::exchange(loop.wakeUpCallback, nullptr)); }
    DestroyFunctions(loop.nextIteration);
    DestroyFunctions(loop.currentIteration);
    loop.~RunLoop();
}

void APS5_VABI CompleteRunLoopDestructor_nid_no_patch(RunLoop* self) {
    DestroyRunLoop(*self);
}

void APS5_VABI DeletingRunLoopDestructor_nid_no_patch(RunLoop* self) {
    DestroyRunLoop(*self);
    _ZN3WTF8fastFreeEPv(self);
}

const struct {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    RunLoopVtable dispatch;
} runLoopVtable = {
    0,
    nullptr,
    {
        &CompleteRunLoopDestructor_nid_no_patch,
        &DeletingRunLoopDestructor_nid_no_patch,
        &_ZN3WTF7RunLoop8dispatchEONS_8FunctionIFvvEEE,
    },
};

void Check(int result, const char* call) {
    if (result != 0) throw std::runtime_error(std::string("WTF::RunLoop: ") + call + " failed with " + std::to_string(result));
}

void APS5_VABI DestroyCurrentRunLoop_nid_no_patch(void* data);

PthreadKey CurrentRunLoopKey() {
    static const PthreadKey key = [] {
        PthreadKey created{};
        Check(pthread_key_create_nid_postfix(&created, reinterpret_cast<pthread_key_destructor_func_t>(DestroyCurrentRunLoop_nid_no_patch)), "pthread_key_create");
        return created;
    }();
    return key;
}

RunLoop* CurrentRunLoopIfExists() {
    return static_cast<RunLoop*>(pthread_getspecific_nid_postfix(CurrentRunLoopKey()));
}

void SetCurrentRunLoop(RunLoop* loop) {
    Check(pthread_setspecific_nid_postfix(CurrentRunLoopKey(), loop), "pthread_setspecific");
}

void APS5_VABI DestroyCurrentRunLoop_nid_no_patch(void* data) {
    auto* loop = static_cast<RunLoop*>(data);
    SetCurrentRunLoop(loop);
    if (loop != mainRunLoop) {
        DestroyFunctions(loop->currentIteration);
        Deque<VoidCallableWrapper*> next;
        {
            const LockHolder locker(loop->nextIterationLock);
            next = std::exchange(loop->nextIteration, {});
        }
        DestroyFunctions(next);
    }
    ReleaseRunLoop(loop);
    SetCurrentRunLoop(nullptr);
}

RunLoop& CurrentRunLoop(const char* function) {
    if (RunLoop* loop = CurrentRunLoopIfExists()) return *loop;
    if (_ZN3WTF6Thread13mayBeGCThreadEv()) GuestFault_nid_no_patch(function);
    auto* loop = new (_ZN3WTF10fastMallocEm(sizeof(RunLoop))) RunLoop{};
    loop->vtable = &runLoopVtable.dispatch;
    loop->refCount = 1;
    SetCurrentRunLoop(loop);
    return *loop;
}

LockHolder LockLoop(const TimerBase* timer, const char* function) {
    return LockHolder(Checked(Checked(timer, function).runLoop, function).loopLock);
}

void StopLocked(TimerBase& timer) {
    Unschedule(*timer.runLoop, *timer.scheduledTask);
    timer.scheduledTask->isActive = false;
}

void DestroyTimer(TimerBase* timer, const char* function) {
    {
        const LockHolder locker = LockLoop(timer, function);
        StopLocked(*timer);
    }
    ReleaseTask(std::exchange(timer->scheduledTask, nullptr));
    ReleaseRunLoop(std::exchange(timer->runLoop, nullptr));
}

void APS5_VABI DeletingTimerDestructor_nid_no_patch(TimerBase* self) {
    DestroyTimer(self, "WTF::RunLoop::TimerBase::~TimerBase");
    _ZN3WTF8fastFreeEPv(self);
}

struct TimerVtableStorage {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    TimerBaseVtable dispatch;
};

const TimerVtableStorage timerBaseVtable = {
    0,
    nullptr,
    {
        &_ZN3WTF7RunLoop9TimerBaseD1Ev,
        &DeletingTimerDestructor_nid_no_patch,
        reinterpret_cast<decltype(TimerBaseVtable::fired)>(&__cxa_pure_virtual_nid_postfix),
    },
};

template<typename TTimer>
void DestroyDispatchTimer(TimerBase* self) {
    { const CallableReference function(std::exchange(reinterpret_cast<TTimer*>(self)->function, nullptr)); }
    DestroyTimer(self, "WTF::RunLoop::DispatchTimer::~DispatchTimer");
}

template<typename TTimer>
void APS5_VABI CompleteDispatchTimerDestructor_nid_no_patch(TimerBase* self) {
    DestroyDispatchTimer<TTimer>(self);
}

template<typename TTimer>
void APS5_VABI DeletingDispatchTimerDestructor_nid_no_patch(TimerBase* self) {
    DestroyDispatchTimer<TTimer>(self);
    _ZN3WTF8fastFreeEPv(self);
}

template<typename TTimer>
void APS5_VABI FireDispatchTimer_nid_no_patch(TimerBase* self) {
    VoidCallableWrapper* function = reinterpret_cast<TTimer*>(self)->function;
    function->vtable->call(function);
}

template<typename TTimer>
const TimerVtableStorage dispatchTimerVtable = {
    0,
    nullptr,
    {
        &CompleteDispatchTimerDestructor_nid_no_patch<TTimer>,
        &DeletingDispatchTimerDestructor_nid_no_patch<TTimer>,
        &FireDispatchTimer_nid_no_patch<TTimer>,
    },
};

void FinishDispatchTimer(DispatchTimer& timer) {
    timer.base.vtable->deletingDestructor(&timer.base);
}

void FinishDispatchTimer(SharedDispatchTimer& timer) {
    _ZN3WTF7RunLoop9TimerBase4stopEv(&timer.base);
    if (DropReference(timer)) timer.base.vtable->deletingDestructor(&timer.base);
}

template<typename TTimer>
struct DelayedCall : VoidCallableWrapper {
    DelayedCall(const VoidCallableWrapperVtable& table, TTimer* target, VoidCallableWrapper* callable) : VoidCallableWrapper{&table}, timer(target), function(callable) {}

    TTimer* timer;
    CallableReference function;
};

template<typename TTimer>
void APS5_VABI CompleteDelayedCallDestructor_nid_no_patch(VoidCallableWrapper* self) {
    static_cast<DelayedCall<TTimer>*>(self)->~DelayedCall();
}

template<typename TTimer>
void APS5_VABI DeletingDelayedCallDestructor_nid_no_patch(VoidCallableWrapper* self) {
    static_cast<DelayedCall<TTimer>*>(self)->~DelayedCall();
    _ZN3WTF8fastFreeEPv(self);
}

template<typename TTimer>
void APS5_VABI RunDelayedCall_nid_no_patch(VoidCallableWrapper* self) {
    auto& call = *static_cast<DelayedCall<TTimer>*>(self);
    TTimer& timer = Checked(std::exchange(call.timer, nullptr), "WTF::RunLoop::DispatchTimer::fired");
    try {
        call.function.Call();
    } catch (...) {
        FinishDispatchTimer(timer);
        throw;
    }
    FinishDispatchTimer(timer);
}

template<typename TTimer>
const VoidCallableWrapperVtable delayedCallVtable = {
    &CompleteDelayedCallDestructor_nid_no_patch<TTimer>,
    &DeletingDelayedCallDestructor_nid_no_patch<TTimer>,
    &RunDelayedCall_nid_no_patch<TTimer>,
};

template<typename TTimer>
TTimer* DispatchAfter(RunLoop* target, double delay, VoidFunction* function, const char* caller) {
    RunLoop& loop = Checked(target, caller);
    VoidCallableWrapper* callable = TakeCallable(function, caller);
    auto* timer = new (_ZN3WTF10fastMallocEm(sizeof(TTimer))) TTimer{};
    _ZN3WTF7RunLoop9TimerBaseC2ERS0_(&timer->base, &loop);
    timer->base.vtable = &dispatchTimerVtable<TTimer>.dispatch;
    timer->function = new (_ZN3WTF10fastMallocEm(sizeof(DelayedCall<TTimer>))) DelayedCall<TTimer>(delayedCallVtable<TTimer>, timer, callable);
    if constexpr (requires { timer->refCount; }) timer->refCount = 2;
    _ZN3WTF7RunLoop9TimerBase5startENS_7SecondsEb(&timer->base, std::max(delay, 0.0), false);
    return timer;
}

}  // namespace

namespace NKWebKit::WtfAbi {

void InitializeMainRunLoop() {
    RunLoop* loop = _ZN3WTF7RunLoop7currentEv();
    AddReference(*loop);
    mainRunLoop = loop;
}

bool IsMainRunLoop() {
    const RunLoop* loop = CurrentRunLoopIfExists();
    return loop && loop == mainRunLoop;
}

void WakeUpRunLoop(RunLoop& loop) {
    WakeUp(loop);
}

void StartMainRunLoopTimer(VoidFunction& function, double delay) {
    DispatchAfter<DispatchTimer>(mainRunLoop, delay, &function, __func__);
}

}  // namespace NKWebKit::WtfAbi

extern "C" {

RunLoop* APS5_VABI _ZN3WTF7RunLoop7currentEv() {
    return &CurrentRunLoop(__func__);
}

RunLoop* APS5_VABI _ZN3WTF7RunLoop4mainEv() {
    return mainRunLoop;
}

void APS5_VABI _ZN3WTF7RunLoop8dispatchEONS_8FunctionIFvvEEE(RunLoop* self, VoidFunction* function) {
    RunLoop& loop = Checked(self, __func__);
    VoidCallableWrapper* callable = TakeCallable(function, __func__);
    bool needsWakeUp = false;
    {
        const LockHolder locker(loop.nextIterationLock);
        needsWakeUp = loop.nextIteration.IsEmpty();
        loop.nextIteration.Append(callable);
    }
    if (needsWakeUp) WakeUp(loop);
}

void* APS5_VABI _ZN3WTF7RunLoop13dispatchAfterENS_7SecondsEONS_8FunctionIFvvEEE(void* resultOrSelf, double delay, void* selfOrFunction, VoidFunction* functionAfterSelf) {
    if (NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V616) {
        auto& result = Checked(static_cast<SharedDispatchTimer**>(resultOrSelf), __func__);
        result = DispatchAfter<SharedDispatchTimer>(static_cast<RunLoop*>(selfOrFunction), delay, functionAfterSelf, __func__);
    } else {
        DispatchAfter<DispatchTimer>(static_cast<RunLoop*>(resultOrSelf), delay, static_cast<VoidFunction*>(selfOrFunction), __func__);
    }
    return resultOrSelf;
}

void APS5_VABI _ZN3WTF7RunLoop38suspendFunctionDispatchForCurrentCycleEv(RunLoop* self) {
    RunLoop& loop = Checked(self, __func__);
    if (loop.isFunctionDispatchSuspended || loop.hasSuspendedFunctions) return;
    loop.isFunctionDispatchSuspended = true;
    WakeUp(loop);
}

void APS5_VABI _ZN3WTF7RunLoop3runEv() {
    Run(CurrentRunLoop(__func__), RunMode::Drain);
}

RunLoopCycleResult APS5_VABI _ZN3WTF7RunLoop5cycleEj(unsigned) {
    Run(CurrentRunLoop(__func__), RunMode::Iterate);
    return RunLoopCycleResult::Continue;
}

void APS5_VABI _ZN3WTF7RunLoop4stopEv(RunLoop* self) {
    RunLoop& loop = Checked(self, __func__);
    const LockHolder locker(loop.loopLock);
    if (!loop.mainLoops.size) return;
    RunLoopStatus& status = *loop.mainLoops[loop.mainLoops.size - 1];
    if (status == RunLoopStatus::Stopping) return;
    status = RunLoopStatus::Stopping;
    ConditionNotifyOne(loop.readyToRun);
}

void APS5_VABI _ZN3WTF7RunLoop17setWakeUpCallbackEONS_8FunctionIFvvEEE(VoidFunction* function) {
    VoidCallableWrapper* callable = std::exchange(Checked(function, __func__).callableWrapper, nullptr);
    const CallableReference replaced(std::exchange(CurrentRunLoop(__func__).wakeUpCallback, callable));
}

void APS5_VABI _ZN3WTF7RunLoop9TimerBaseC2ERS0_(TimerBase* self, RunLoop* runLoop) {
    TimerBase& timer = Checked(self, __func__);
    AddReference(Checked(runLoop, __func__));
    timer.vtable = &timerBaseVtable.dispatch;
    timer.runLoop = runLoop;
    timer.scheduledTask = new (_ZN3WTF10fastMallocEm(sizeof(ScheduledTask))) ScheduledTask{};
    timer.scheduledTask->refCount = 1;
    timer.scheduledTask->timer = self;
}

void APS5_VABI _ZN3WTF7RunLoop9TimerBaseD1Ev(TimerBase* self) {
    DestroyTimer(self, __func__);
}

void APS5_VABI _ZN3WTF7RunLoop9TimerBaseD2Ev(TimerBase* self) {
    DestroyTimer(self, __func__);
}

void APS5_VABI _ZN3WTF7RunLoop9TimerBase5startENS_7SecondsEb(TimerBase* self, double interval, bool repeating) {
    const LockHolder locker = LockLoop(self, __func__);
    StopLocked(*self);
    ScheduledTask& task = *self->scheduledTask;
    task.fireInterval = interval;
    task.isRepeating = repeating;
    UpdateReadyTime(task);
    task.isActive = true;
    AddReference(task);
    ScheduleOwned(*self->runLoop, &task);
    WakeUpLocked(*self->runLoop);
}

void APS5_VABI _ZN3WTF7RunLoop9TimerBase4stopEv(TimerBase* self) {
    const LockHolder locker = LockLoop(self, __func__);
    StopLocked(*self);
}

bool APS5_VABI _ZNK3WTF7RunLoop9TimerBase8isActiveEv(const TimerBase* self) {
    const LockHolder locker = LockLoop(self, __func__);
    return self->scheduledTask->isActive;
}

double APS5_VABI _ZNK3WTF7RunLoop9TimerBase16secondsUntilFireEv(const TimerBase* self) {
    const LockHolder locker = LockLoop(self, __func__);
    const ScheduledTask& task = *self->scheduledTask;
    if (!task.isActive) return 0;
    return std::max(task.scheduledTimePoint - _ZN3WTF13MonotonicTime3nowEv().m_value, 0.0);
}

}
