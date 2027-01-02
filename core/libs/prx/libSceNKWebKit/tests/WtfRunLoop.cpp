#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfRunLoopExports.hpp"
#include "prx/libSceNKWebKit/include/WtfThreadFlagsExports.hpp"
#include "prx/libSceNKWebKit/src/WtfLocking.hpp"
#include "prx/libSceNKWebKit/src/WtfThreadSafeRefCounted.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace NKWebKit::WtfAbi;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "check failed at line %d\n", line);
    std::fflush(stderr);
    std::abort();
}

#define Require(value) Check((value), __LINE__)

std::atomic<int> liveCallables{0};
std::atomic<int> liveTimers{0};

struct Callable : VoidCallableWrapper {
    std::function<void()> body;
};

void APS5_VABI DeleteCallable(VoidCallableWrapper* self) {
    delete static_cast<Callable*>(self);
    --liveCallables;
}

void APS5_VABI CallCallable(VoidCallableWrapper* self) {
    static_cast<Callable*>(self)->body();
}

const VoidCallableWrapperVtable callableVtable{nullptr, DeleteCallable, CallCallable};

VoidFunction Function(std::function<void()> body) {
    auto* callable = new Callable{};
    callable->vtable = &callableVtable;
    callable->body = std::move(body);
    ++liveCallables;
    return {callable};
}

void Dispatch(RunLoop& loop, std::function<void()> body) {
    VoidFunction function = Function(std::move(body));
    _ZN3WTF7RunLoop8dispatchEONS_8FunctionIFvvEEE(&loop, &function);
    Require(!function.callableWrapper);
}

RunLoop& Current() {
    return *_ZN3WTF7RunLoop7currentEv();
}

void Stop(RunLoop& loop) {
    _ZN3WTF7RunLoop4stopEv(&loop);
}

std::size_t LoopDepth(RunLoop& loop) {
    const LockHolder locker(loop.loopLock);
    return loop.mainLoops.size;
}

void Cycle() {
    Require(_ZN3WTF7RunLoop5cycleEj(0) == RunLoopCycleResult::Continue);
}

struct Timer : TimerBase {
    explicit Timer(RunLoop& loop, std::function<void(Timer&)> action = {}) : TimerBase{}, body(std::move(action)) {
        _ZN3WTF7RunLoop9TimerBaseC2ERS0_(this, &loop);
        vtable = &timerVtable;
        ++liveTimers;
    }
    Timer(const Timer&) = delete;
    Timer& operator=(const Timer&) = delete;
    ~Timer() {
        _ZN3WTF7RunLoop9TimerBaseD2Ev(this);
        --liveTimers;
    }
    void Start(double interval, bool repeating = false) { _ZN3WTF7RunLoop9TimerBase5startENS_7SecondsEb(this, interval, repeating); }
    void Stop() { _ZN3WTF7RunLoop9TimerBase4stopEv(this); }
    bool IsActive() const { return _ZNK3WTF7RunLoop9TimerBase8isActiveEv(this); }
    double SecondsUntilFire() const { return _ZNK3WTF7RunLoop9TimerBase16secondsUntilFireEv(this); }

    static void APS5_VABI Fired(TimerBase* self) {
        auto& timer = *static_cast<Timer*>(self);
        ++timer.count;
        if (timer.body) timer.body(timer);
    }

    static const TimerBaseVtable timerVtable;
    std::function<void(Timer&)> body;
    int count = 0;
};

const TimerBaseVtable Timer::timerVtable{nullptr, nullptr, &Timer::Fired};

void OnThread(const std::function<void()>& body) {
    std::thread(body).join();
}

void TestFunctionsRunInOrder() {
    RunLoop& loop = Current();
    Require(&loop == &Current() && loop.refCount == 1);
    std::string order;
    for (char name = 'a'; name <= 't'; ++name) {
        Dispatch(loop, [&order, &loop, name] {
            order += name;
            if (name % 5 == 0) Dispatch(loop, [&order, name] { order += static_cast<char>(name - 32); });
        });
    }
    Require(loop.pendingTasks && order.empty());
    Cycle();
    Require(order == "abcdefghijklmnopqrst" && loop.pendingTasks);
    Cycle();
    Require(order == "abcdefghijklmnopqrstDINS" && !loop.pendingTasks && liveCallables == 0);
    Cycle();
    Require(order.size() == 24 && loop.mainLoops.size == 0);
}

void TestRunUntilStopped() {
    RunLoop& loop = Current();
    std::string order;
    Stop(loop);
    Dispatch(loop, [&] {
        order += 'a';
        Stop(loop);
        Dispatch(loop, [&] { order += 'c'; });
    });
    Dispatch(loop, [&] { order += 'b'; });
    _ZN3WTF7RunLoop3runEv();
    Require(order == "ab" && loop.pendingTasks && liveCallables == 1);
    Cycle();
    Require(order == "abc");
}

void TestNestedLoops() {
    RunLoop& loop = Current();
    std::string order;
    Dispatch(loop, [&] {
        order += 'a';
        Dispatch(loop, [&] {
            order += 'd';
            Stop(loop);
        });
        _ZN3WTF7RunLoop3runEv();
        Require(loop.mainLoops.size == 1);
        order += 'A';
    });
    Dispatch(loop, [&] { order += 'b'; });
    Dispatch(loop, [&] {
        order += 'c';
        Dispatch(loop, [&] {
            order += 'e';
            Stop(loop);
        });
    });
    _ZN3WTF7RunLoop3runEv();
    Require(order == "abcdAe" && loop.mainLoops.size == 0 && !loop.pendingTasks);
}

void TestNestedLoopsSleepWhileOlderFunctionsWait() {
    RunLoop& loop = Current();
    std::string order;
    Dispatch(loop, [&] {
        for (int nested = 0; nested < 2; ++nested) {
            std::thread stopper([&] {
                while (LoopDepth(loop) != 2) std::this_thread::yield();
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                Stop(loop);
            });
            _ZN3WTF7RunLoop3runEv();
            stopper.join();
            Require(order.empty() && loop.mainLoops.size == 1);
        }
        order += 'a';
        Stop(loop);
    });
    Dispatch(loop, [&] { order += 'b'; });
    _ZN3WTF7RunLoop3runEv();
    Require(order == "ab" && loop.mainLoops.size == 0 && liveCallables == 0);
}

void TestSuspension() {
    RunLoop& loop = Current();
    std::string order;
    const auto suspend = [&] { _ZN3WTF7RunLoop38suspendFunctionDispatchForCurrentCycleEv(&loop); };
    const auto dispatch = [&](char first, char last) {
        for (char name = first; name <= last; ++name) {
            Dispatch(loop, [&order, suspend, name] {
                order += name;
                if (name == 'b' || name == 'g') suspend();
            });
        }
    };
    dispatch('a', 'e');
    suspend();
    Require(loop.isFunctionDispatchSuspended);
    Cycle();
    Require(order.empty() && !loop.isFunctionDispatchSuspended && loop.hasSuspendedFunctions && loop.pendingTasks);
    suspend();
    Require(!loop.isFunctionDispatchSuspended);
    Cycle();
    Require(order == "abcde" && !loop.hasSuspendedFunctions && !loop.pendingTasks);
    dispatch('f', 'i');
    Cycle();
    Require(order == "abcdefg" && loop.hasSuspendedFunctions && loop.pendingTasks);
    dispatch('j', 'j');
    Cycle();
    Require(order == "abcdefghij" && !loop.hasSuspendedFunctions && liveCallables == 0);
    int runs = 0;
    for (int index = 0; index < 6; ++index) {
        Dispatch(loop, [&] {
            suspend();
            if (++runs == 6) Stop(loop);
        });
    }
    _ZN3WTF7RunLoop3runEv();
    Require(runs == 6);
    Dispatch(loop, [&] {
        ++runs;
        Stop(loop);
    });
    suspend();
    _ZN3WTF7RunLoop3runEv();
    Require(runs == 7);
}

void TestWakeUpCallback() {
    RunLoop& loop = Current();
    int calls = 0;
    VoidFunction callback = Function([&] { ++calls; });
    _ZN3WTF7RunLoop17setWakeUpCallbackEONS_8FunctionIFvvEEE(&callback);
    Require(!callback.callableWrapper);
    Dispatch(loop, [] {});
    Dispatch(loop, [] {});
    Require(calls == 1);
    Timer timer(loop);
    timer.Start(5);
    Require(calls == 2);
    timer.Stop();
    Require(calls == 2);
    Cycle();
    _ZN3WTF7RunLoop17setWakeUpCallbackEONS_8FunctionIFvvEEE(&callback);
    Require(liveCallables == 0);
    Dispatch(loop, [] {});
    Cycle();
    Require(calls == 2);
}

void TestTimers() {
    RunLoop& loop = Current();
    {
        Timer timer(loop);
        Require(loop.refCount == 2 && !timer.IsActive() && timer.SecondsUntilFire() == 0);
        timer.Start(50);
        Require(timer.IsActive() && timer.SecondsUntilFire() > 40 && timer.SecondsUntilFire() <= 50);
        timer.Start(9, true);
        Require(timer.SecondsUntilFire() <= 9 && loop.schedules.size == 1 && loop.schedules[0] == timer.scheduledTask);
        timer.Stop();
        Require(!timer.IsActive() && timer.SecondsUntilFire() == 0 && loop.schedules.size == 0);
        timer.Start(-1);
        Require(timer.IsActive() && timer.SecondsUntilFire() == 0);
    }
    Require(loop.refCount == 1 && loop.schedules.size == 0);

    std::string order;
    std::vector<std::unique_ptr<Timer>> timers;
    for (int index = 0; index < 8; ++index) {
        timers.push_back(std::make_unique<Timer>(loop, [&order, &loop, index](Timer& timer) {
            Require(!timer.IsActive());
            order += static_cast<char>('a' + index);
            if (order.size() == 8) Stop(loop);
        }));
    }
    for (int index = 0; index < 8; ++index) timers[index]->Start(0.002 + 0.006 * (index * 3 % 8));
    std::string expected = "abcdefgh";
    std::ranges::stable_sort(expected, {}, [&](char name) { return timers[name - 'a']->scheduledTask->scheduledTimePoint; });
    _ZN3WTF7RunLoop3runEv();
    Require(order == expected);

    const double begin = _ZN3WTF13MonotonicTime3nowEv().m_value;
    double due = 0;
    Timer repeating(loop, [&](Timer& timer) {
        Require(timer.IsActive() && timer.scheduledTask->scheduledTimePoint >= due + 0.004);
        due = timer.scheduledTask->scheduledTimePoint;
        if (timer.count < 4) return;
        timer.Stop();
        Stop(loop);
    });
    repeating.Start(0.004, true);
    due = repeating.scheduledTask->scheduledTimePoint;
    _ZN3WTF7RunLoop3runEv();
    Require(repeating.count == 4 && !repeating.IsActive() && _ZN3WTF13MonotonicTime3nowEv().m_value - begin >= 0.016);
}

void TestTimersChangeWhileFiring() {
    RunLoop& loop = Current();
    std::string order;
    auto* never = new Timer(loop, [&](Timer&) { order += '!'; });
    auto* own = new Timer(loop, [&](Timer& timer) {
        order += 'o';
        delete never;
        delete &timer;
    });
    Timer restarted(loop, [&](Timer& timer) {
        order += 'r';
        Dispatch(loop, [&] { order += 'f'; });
        if (timer.count < 3) timer.Start(0);
    });
    own->Start(0, true);
    never->Start(0);
    restarted.Start(0);
    Cycle();
    Require(order == "orf" && restarted.IsActive() && liveTimers == 1);
    Cycle();
    Cycle();
    Cycle();
    Require(order == "orfrfrf" && !restarted.IsActive() && loop.schedules.size == 0);
}

void TestTimersOfOneRound() {
    RunLoop& loop = Current();
    std::string order;
    Timer started(loop, [&](Timer&) { order += 's'; });
    Timer repeating(loop, [&](Timer& timer) {
        order += 'r';
        if (timer.count != 1) return;
        const double begin = _ZN3WTF13MonotonicTime3nowEv().m_value;
        while (_ZN3WTF13MonotonicTime3nowEv().m_value <= begin) std::this_thread::yield();
        started.Start(0);
    });
    repeating.Start(0, true);
    Cycle();
    Require(order == "r" && started.IsActive());
    Cycle();
    Require(order == "rrs" && !started.IsActive());
    repeating.Stop();

    double interval = 0;
    Timer second(loop, [&](Timer&) { order += '2'; });
    Timer first(loop, [&](Timer&) {
        order += '1';
        second.Start(interval);
    });
    first.Start(0);
    second.Start(0);
    Cycle();
    Require(order == "rrs12" && !second.IsActive());
    Cycle();
    Require(order == "rrs12" && loop.schedules.size == 0);

    interval = 60;
    first.Start(0);
    second.Start(0);
    Cycle();
    Require(order == "rrs1212" && !second.IsActive() && second.SecondsUntilFire() == 0 && loop.schedules.size == 1);
    Cycle();
    Require(order == "rrs1212");
    second.Stop();
    Require(loop.schedules.size == 0);
}

void DispatchAfter(RunLoop& loop, double delay, std::function<void()> body) {
    VoidFunction function = Function(std::move(body));
    _ZN3WTF7RunLoop13dispatchAfterENS_7SecondsEONS_8FunctionIFvvEEE(&loop, delay, &function, nullptr);
    Require(!function.callableWrapper);
}

SharedDispatchTimer* SharedDispatchAfter(RunLoop& loop, double delay, std::function<void()> body) {
    VoidFunction function = Function(std::move(body));
    SharedDispatchTimer* timer = nullptr;
    Require(_ZN3WTF7RunLoop13dispatchAfterENS_7SecondsEONS_8FunctionIFvvEEE(&timer, delay, &loop, &function) == &timer);
    Require(!function.callableWrapper && timer->base.runLoop == &loop);
    return timer;
}

void Release(SharedDispatchTimer* timer) {
    if (--timer->refCount == 0) timer->base.vtable->deletingDestructor(&timer->base);
}

void TestSharedDispatchAfter() {
    RunLoop& loop = Current();
    std::string order;
    SharedDispatchTimer* timer = SharedDispatchAfter(loop, 0, [&] {
        Require(timer->refCount == 2 && liveCallables == 1);
        order += 'x';
    });
    Require(timer->refCount == 2 && loop.refCount == 2 && loop.schedules.size == 1 && _ZNK3WTF7RunLoop9TimerBase8isActiveEv(&timer->base));
    Cycle();
    Require(order == "x" && timer->refCount == 1 && liveCallables == 1 && loop.refCount == 2 && loop.schedules.size == 0);
    Require(!_ZNK3WTF7RunLoop9TimerBase8isActiveEv(&timer->base));
    Release(timer);
    Require(liveCallables == 0 && loop.refCount == 1);

    Release(SharedDispatchAfter(loop, 0, [&] { order += 'y'; }));
    Require(liveCallables == 1 && loop.refCount == 2);
    Cycle();
    Require(order == "xy" && liveCallables == 0 && loop.refCount == 1);

    timer = SharedDispatchAfter(loop, 0, [&] {
        order += 'z';
        _ZN3WTF7RunLoop9TimerBase5startENS_7SecondsEb(&timer->base, 0, false);
    });
    Cycle();
    Require(order == "xyz" && loop.schedules.size == 0);
    Cycle();
    Require(order == "xyz" && timer->refCount == 1);
    Release(timer);

    timer = SharedDispatchAfter(loop, 100, [&] { order += '!'; });
    _ZN3WTF7RunLoop9TimerBase4stopEv(&timer->base);
    Require(timer->refCount == 2 && loop.schedules.size == 0);
    timer->base.vtable->deletingDestructor(&timer->base);
    Require(order == "xyz" && liveCallables == 0 && loop.refCount == 1);
}

void TestDispatchAfter() {
    RunLoop& loop = Current();
    std::string order;
    DispatchAfter(loop, 0.001, [&] {
        Require(loop.refCount == 2 && loop.schedules.size == 0);
        order += 'x';
        Stop(loop);
    });
    Require(loop.refCount == 2 && loop.schedules.size == 1 && liveCallables == 1);
    _ZN3WTF7RunLoop3runEv();
    Require(order == "x" && liveCallables == 0 && loop.refCount == 1);

    order.clear();
    std::vector<double> due(5);
    for (int index = 0; index < 5; ++index) {
        std::vector<ScheduledTask*> known(loop.schedules.begin(), loop.schedules.end());
        DispatchAfter(loop, 0.02 - 0.004 * index, [&order, &loop, index] {
            order += static_cast<char>('0' + index);
            if (order.size() == 5) Stop(loop);
        });
        due[index] = (*std::ranges::find_if(loop.schedules, [&](ScheduledTask* task) { return std::ranges::find(known, task) == known.end(); }))->scheduledTimePoint;
    }
    std::string expected = "01234";
    std::ranges::stable_sort(expected, {}, [&](char name) { return due[name - '0']; });
    _ZN3WTF7RunLoop3runEv();
    Require(order == expected && liveCallables == 0 && loop.refCount == 1);

    DispatchAfter(loop, -3, [&] { order = "y"; });
    TimerBase* timer = loop.schedules[0]->timer;
    _ZN3WTF7RunLoop9TimerBase4stopEv(timer);
    Cycle();
    Require(order == expected && loop.schedules.size == 0 && loop.refCount == 2);
    _ZN3WTF7RunLoop9TimerBase5startENS_7SecondsEb(timer, 0, false);
    Cycle();
    Require(order == "y" && liveCallables == 0 && loop.refCount == 1);

    DispatchAfter(loop, 0, [&] {
        order = "z";
        _ZN3WTF7RunLoop9TimerBase5startENS_7SecondsEb(timer, 0, false);
        Require(loop.schedules.size == 1);
    });
    timer = loop.schedules[0]->timer;
    Cycle();
    Require(order == "z" && loop.schedules.size == 0 && liveCallables == 0 && loop.refCount == 1);

    DispatchAfter(loop, 100, [] { Require(false); });
    timer = loop.schedules[0]->timer;
    timer->vtable->deletingDestructor(timer);
    Require(loop.schedules.size == 0 && liveCallables == 0 && loop.refCount == 1);
}

template<typename TField>
const TField& At(const void* object, std::size_t offset) {
    return *reinterpret_cast<const TField*>(static_cast<const std::byte*>(object) + offset);
}

void TestLayout() {
    RunLoop& loop = Current();
    VoidFunction callback = Function([] {});
    VoidCallableWrapper* const wakeUpCallback = callback.callableWrapper;
    _ZN3WTF7RunLoop17setWakeUpCallbackEONS_8FunctionIFvvEEE(&callback);
    Require(At<unsigned>(&loop, 8) == 1 && !At<bool>(&loop, 129) && At<VoidCallableWrapper*>(&loop, 136) == wakeUpCallback);
    Require(At<unsigned>(&loop, 108) == 0 && At<unsigned>(&loop, 124) == 0);

    DispatchAfter(loop, 50, [] { Require(false); });
    DispatchAfter(loop, 20, [] {});
    Require(At<unsigned>(&loop, 8) == 3 && At<unsigned>(&loop, 108) == 2 && At<bool>(&loop, 129));
    void* const* tasks = At<void* const*>(&loop, 96);
    for (void* task : {tasks[0], tasks[1]}) {
        void* timer = At<void*>(task, 8);
        Require(At<unsigned>(task, 0) == 2 && At<bool>(task, 32) && !At<bool>(task, 33));
        Require(At<void*>(timer, 8) == &loop && At<void*>(timer, 16) == task && At<VoidCallableWrapper*>(timer, 24)->vtable);
    }
    Require(At<double>(tasks[0], 24) == 20 && At<double>(tasks[1], 24) == 50 && At<double>(tasks[0], 16) < At<double>(tasks[1], 16));

    Dispatch(loop, [&] {
        Require(At<unsigned>(&loop, 124) == 1 && !At<bool>(&loop, 88));
        _ZN3WTF7RunLoop38suspendFunctionDispatchForCurrentCycleEv(&loop);
        Require(At<bool>(&loop, 88) && !At<bool>(&loop, 89));
    });
    Dispatch(loop, [] {});
    Cycle();
    Require(!At<bool>(&loop, 88) && At<bool>(&loop, 89));
    Cycle();
    Require(!At<bool>(&loop, 89) && At<unsigned>(&loop, 124) == 0);
    for (int index = 0; index < 2; ++index) {
        TimerBase* timer = loop.schedules[0]->timer;
        timer->vtable->deletingDestructor(timer);
    }
    _ZN3WTF7RunLoop17setWakeUpCallbackEONS_8FunctionIFvvEEE(&callback);
}

void TestScheduleOrder() {
    RunLoop& loop = Current();
    constexpr double never = std::numeric_limits<double>::infinity();
    Timer timers[] = {Timer(loop), Timer(loop), Timer(loop), Timer(loop)};
    const auto order = [&] {
        std::string names;
        for (const ScheduledTask* task : loop.schedules) names += static_cast<char>('0' + (static_cast<const Timer*>(task->timer) - timers));
        return names;
    };
    for (Timer& timer : timers) timer.Start(never);
    Require(order() == "0123" && timers[0].scheduledTask->refCount == 2);
    timers[1].Start(never);
    Require(order() == "0231");
    timers[3].Start(100);
    timers[2].Start(200);
    Require(order() == "3201");
    timers[2].Stop();
    Require(order() == "301" && timers[2].scheduledTask->refCount == 1);
    Cycle();
    Require(order() == "301");
}

void TestExceptionsLeaveTheLoop() {
    RunLoop& loop = Current();
    std::string order;
    Timer other(loop, [&](Timer&) { order += 't'; });
    Timer failing(loop, [](Timer&) { throw std::runtime_error("timer"); });
    for (int round = 0; round < 3; ++round) {
        if (round == 2) {
            order.clear();
            Dispatch(loop, [&] {
                order += 'f';
                Stop(loop);
            });
        }
        if (round) {
            failing.Start(0);
            other.Start(0);
        } else {
            Dispatch(loop, [] { throw std::runtime_error("function"); });
            Dispatch(loop, [&] {
                order += 'f';
                Stop(loop);
            });
        }
        bool failed = false;
        try {
            _ZN3WTF7RunLoop3runEv();
        } catch (const std::runtime_error&) {
            failed = true;
        }
        Require(failed && loop.pendingTasks && loop.mainLoops.size == 0 && loop.refCount == 3);
        if (round == 1) Cycle();
        else _ZN3WTF7RunLoop3runEv();
        Require(order == (round == 0 ? "f" : round == 1 ? "ft" : "tf") && liveCallables == 0 && loop.schedules.size == 0);
    }
}

bool CycleThrows() {
    try {
        Cycle();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void TestExceptionsFreeADelayedCall() {
    RunLoop& loop = Current();
    DispatchAfter(loop, 0, [] { throw std::runtime_error("delayed"); });
    Require(loop.refCount == 2 && liveCallables == 1);
    Require(CycleThrows() && loop.refCount == 1 && loop.schedules.size == 0 && liveCallables == 0);
}

void TestExceptionsFreeASharedDelayedCall() {
    RunLoop& loop = Current();
    Release(SharedDispatchAfter(loop, 0, [] { throw std::runtime_error("delayed"); }));
    Require(loop.refCount == 2 && liveCallables == 1);
    Require(CycleThrows() && loop.refCount == 1 && loop.schedules.size == 0 && liveCallables == 0);

    SharedDispatchTimer* timer = SharedDispatchAfter(loop, 0, [&] {
        _ZN3WTF7RunLoop9TimerBase5startENS_7SecondsEb(&timer->base, 0, false);
        throw std::runtime_error("delayed");
    });
    Require(CycleThrows() && timer->refCount == 1 && loop.refCount == 2 && loop.schedules.size == 0);
    Release(timer);
    Require(liveCallables == 0 && loop.refCount == 1);
}

void TestExceptionsLeaveANestedLoop() {
    RunLoop& loop = Current();
    std::string order;
    Timer failing(loop, [](Timer&) { throw std::runtime_error("timer"); });
    const auto runNested = [&] {
        try {
            _ZN3WTF7RunLoop3runEv();
        } catch (const std::runtime_error&) {
            Require(loop.mainLoops.size == 1 && loop.pendingTasks);
            return;
        }
        Require(false);
    };
    Dispatch(loop, [&] {
        order += 'a';
        failing.Start(0);
        runNested();
        order += 'b';
        Dispatch(loop, [&] {
            order += 'e';
            Stop(loop);
        });
        runNested();
        order += 'd';
    });
    Dispatch(loop, [&] {
        order += 'c';
        throw std::runtime_error("function");
    });
    _ZN3WTF7RunLoop3runEv();
    Require(order == "abcde" && loop.mainLoops.size == 0 && loop.refCount == 2 && loop.schedules.size == 0 && liveCallables == 0);
}

void TestThreadExitKeepsTheCurrentLoop() {
    bool same = false;
    OnThread([&] {
        RunLoop& loop = Current();
        std::shared_ptr<RunLoop> watched(&loop, [&same](RunLoop* own) { same = own == &Current(); });
        Dispatch(loop, [watched] {});
    });
    Require(same && liveCallables == 0);
}

void TestThreadExitDropsFunctions() {
    RunLoop* kept = nullptr;
    OnThread([&] {
        RunLoop& loop = Current();
        for (int index = 0; index < 20; ++index) Dispatch(loop, [] { Require(false); });
        VoidFunction callback = Function([] {});
        _ZN3WTF7RunLoop17setWakeUpCallbackEONS_8FunctionIFvvEEE(&callback);
        AddReference(loop);
        kept = &loop;
        Require(liveCallables == 21);
    });
    Require(liveCallables == 1 && kept->refCount == 1);
    Require(DropReference(*kept));
    bool callbackDestroyed = false;
    std::shared_ptr<bool> watched(&callbackDestroyed, [](bool* destroyed) { *destroyed = true; });
    static_cast<Callable*>(kept->wakeUpCallback)->body = [watched] {};
    bool functionDestroyed = false;
    std::shared_ptr<bool> last(&functionDestroyed, [&callbackDestroyed](bool* destroyed) {
        Require(callbackDestroyed);
        *destroyed = true;
    });
    Dispatch(*kept, [last] {});
    watched.reset();
    last.reset();
    Require(!callbackDestroyed && !functionDestroyed);
    kept->vtable->deletingDestructor(kept);
    Require(callbackDestroyed && functionDestroyed && liveCallables == 0);
}

void TestThreadsDispatchUnderLoad() {
    RunLoop& loop = Current();
    for (int round = 0; round < 60; ++round) {
        const int senders = 1 + round % 4;
        std::vector<int> next(senders);
        int received = 0;
        std::vector<std::thread> threads;
        for (int sender = 0; sender < senders; ++sender) {
            threads.emplace_back([&, sender] {
                for (int index = 0; index < 50; ++index) {
                    Dispatch(loop, [&, sender, index] {
                        Require(next[sender]++ == index);
                        if (++received == senders * 50) Stop(loop);
                    });
                }
            });
        }
        _ZN3WTF7RunLoop3runEv();
        for (std::thread& thread : threads) thread.join();
        Require(received == senders * 50 && liveCallables == 0);
    }
}

void TestThreadsUseTimersUnderLoad() {
    RunLoop& loop = Current();
    for (int round = 0; round < 40; ++round) {
        Timer busy(loop);
        Timer last(loop, [&](Timer& timer) {
            if (timer.count == 5) Stop(loop);
        });
        std::thread worker([&] {
            for (int index = 0; index < 40; ++index) {
                busy.Start(index % 3 * 0.00002, index % 2);
                busy.SecondsUntilFire();
                busy.Stop();
                Require(!busy.IsActive());
            }
            last.Start(0.00005, true);
        });
        _ZN3WTF7RunLoop3runEv();
        worker.join();
    }
    Require(loop.schedules.size == 0 && loop.refCount == 1);
}

void TestStopFromAnotherThread() {
    for (int round = 0; round < 60; ++round) {
        std::atomic<RunLoop*> loop{nullptr};
        std::thread runner([&] {
            RunLoop& own = Current();
            AddReference(own);
            Dispatch(own, [&] { loop = &own; });
            _ZN3WTF7RunLoop3runEv();
        });
        while (!loop) std::this_thread::yield();
        Stop(*loop);
        runner.join();
        Require(DropReference(*loop));
        loop.load()->vtable->deletingDestructor(loop);
    }
}

void TestDestructionWaitsForTheRunningLoop() {
    for (int round = 0; round < 20; ++round) {
        std::atomic<RunLoop*> loop{nullptr};
        std::atomic<bool> destroying{false};
        std::atomic<bool> finished{false};
        std::thread runner([&] {
            RunLoop& own = Current();
            AddReference(own);
            Dispatch(own, [&] {
                loop = &own;
                while (!destroying) std::this_thread::yield();
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                finished = true;
            });
            _ZN3WTF7RunLoop3runEv();
        });
        while (!loop) std::this_thread::yield();
        destroying = true;
        loop.load()->vtable->completeDestructor(loop);
        Require(finished && At<bool>(loop, 128));
        runner.join();
        _ZN3WTF8fastFreeEPv(loop);
    }
}

void APS5_VABI AppendB(void* context) {
    *static_cast<std::string*>(context) += 'b';
}

template<typename TAction>
bool Faults(TAction action) {
    try {
        action();
    } catch (const GuestFaultError&) {
        return true;
    }
    return false;
}

void TestBeforeInitialization() {
    Require(!_ZN3WTF7RunLoop4mainEv() && !_ZN3WTF13isMainRunLoopEv());
    std::string order;
    Require(Faults([] { WKRunLoopStopMain(); }));
    Require(Faults([&] { WKRunLoopCallOnMainThread(AppendB, &order); }));
    for (const auto call : {_ZN3WTF16callOnMainThreadEONS_8FunctionIFvvEEE, _ZN3WTF17callOnMainRunLoopEONS_8FunctionIFvvEEE, _ZN3WTF23callOnMainThreadAndWaitEONS_8FunctionIFvvEEE, _ZN3WTF24callOnMainRunLoopAndWaitEONS_8FunctionIFvvEEE}) {
        VoidFunction function = Function([] {});
        Require(Faults([&] { call(&function); }));
        if (function.callableWrapper) DeleteCallable(function.callableWrapper);
        Require(liveCallables == 0);
    }
    OnThread([] {
        _ZN3WTF6Thread16registerGCThreadENS_12GCThreadTypeE(GCThreadType::Main);
        for (int attempt = 0; attempt < 2; ++attempt) Require(Faults([] { _ZN3WTF20initializeMainThreadEv(); }));
        Require(!_ZN3WTF12isMainThreadEv());
    });
    Require(!_ZN3WTF7RunLoop4mainEv() && !_ZN3WTF12isMainThreadEv() && order.empty());
}

void TestMainLoop() {
    WKRunLoopInitializeMain();
    WKRunLoopStopMain();
    RunLoop& loop = Current();
    Require(_ZN3WTF7RunLoop4mainEv() == &loop && _ZN3WTF13isMainRunLoopEv() && _ZN3WTF12isMainThreadEv());
    std::string order;
    VoidFunction function = Function([&] { order += 'a'; });
    _ZN3WTF16callOnMainThreadEONS_8FunctionIFvvEEE(&function);
    WKRunLoopCallOnMainThread(AppendB, &order);
    Dispatch(loop, [&] { order += 'c'; });
    function = Function([&] {
        order += 'd';
        WKRunLoopStopMain();
    });
    _ZN3WTF17callOnMainRunLoopEONS_8FunctionIFvvEEE(&function);
    WKRunLoopRunMain();
    Require(order == "abcd");
    OnThread([&] {
        _ZN3WTF20initializeMainThreadEv();
        Require(_ZN3WTF7RunLoop4mainEv() == &loop && &Current() != &loop);
        Require(!_ZN3WTF13isMainRunLoopEv() && !_ZN3WTF22isMainThreadOrGCThreadEv());
        _ZN3WTF6Thread16registerGCThreadENS_12GCThreadTypeE(GCThreadType::Helper);
        Require(!_ZN3WTF12isMainThreadEv() && _ZN3WTF22isMainThreadOrGCThreadEv());
    });
}

void TestRefusals() {
    RunLoop& loop = Current();
    VoidFunction empty{nullptr};
    Require(Faults([&] { _ZN3WTF7RunLoop8dispatchEONS_8FunctionIFvvEEE(&loop, &empty); }));
    Require(Faults([&] { _ZN3WTF7RunLoop8dispatchEONS_8FunctionIFvvEEE(nullptr, &empty); }));
    Require(Faults([&] { _ZN3WTF7RunLoop13dispatchAfterENS_7SecondsEONS_8FunctionIFvvEEE(&loop, 0, &empty, nullptr); }));
    Require(Faults([&] { _ZN3WTF7RunLoop13dispatchAfterENS_7SecondsEONS_8FunctionIFvvEEE(nullptr, 0, &empty, nullptr); }));
    ProgramSdk::Use(ProgramSdk::Sdk900);
    SharedDispatchTimer* timer = nullptr;
    Require(Faults([&] { _ZN3WTF7RunLoop13dispatchAfterENS_7SecondsEONS_8FunctionIFvvEEE(&timer, 0, &loop, &empty); }));
    Require(Faults([&] { _ZN3WTF7RunLoop13dispatchAfterENS_7SecondsEONS_8FunctionIFvvEEE(&timer, 0, nullptr, &empty); }));
    Require(Faults([&] { _ZN3WTF7RunLoop13dispatchAfterENS_7SecondsEONS_8FunctionIFvvEEE(nullptr, 0, &loop, &empty); }));
    Require(!timer);
    ProgramSdk::Use(0);
    Require(Faults([] { _ZN3WTF7RunLoop4stopEv(nullptr); }));
    Require(Faults([] { _ZN3WTF7RunLoop9TimerBase4stopEv(nullptr); }));
    OnThread([] {
        _ZN3WTF6Thread16registerGCThreadENS_12GCThreadTypeE(GCThreadType::Main);
        Require(Faults([] { _ZN3WTF7RunLoop7currentEv(); }));
    });
}

}

int main() {
    ProgramSdk::Install();
    for (const auto& test : {TestFunctionsRunInOrder, TestRunUntilStopped, TestNestedLoops, TestNestedLoopsSleepWhileOlderFunctionsWait, TestSuspension, TestWakeUpCallback, TestTimers, TestTimersChangeWhileFiring, TestTimersOfOneRound, TestDispatchAfter, TestLayout, TestScheduleOrder, TestExceptionsLeaveTheLoop, TestExceptionsLeaveANestedLoop, TestExceptionsFreeADelayedCall, TestThreadsDispatchUnderLoad, TestThreadsUseTimersUnderLoad}) {
        OnThread(test);
        Require(liveCallables == 0 && liveTimers == 0);
    }
    ProgramSdk::Use(ProgramSdk::Sdk900);
    OnThread(TestSharedDispatchAfter);
    OnThread(TestExceptionsFreeASharedDelayedCall);
    ProgramSdk::Use(ProgramSdk::Sdk300);
    OnThread(TestDispatchAfter);
    ProgramSdk::Use(0);
    Require(liveCallables == 0 && liveTimers == 0);
    TestThreadExitKeepsTheCurrentLoop();
    TestThreadExitDropsFunctions();
    TestStopFromAnotherThread();
    TestDestructionWaitsForTheRunningLoop();
    TestBeforeInitialization();
    TestMainLoop();
    TestRefusals();
    Require(liveCallables == 0 && liveTimers == 0);
    std::printf("WTF run loop tests passed\n");
    return 0;
}
