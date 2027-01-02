#include "prx/libSceNKWebKit/include/WtfAutomaticThreadExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfParkingLotExports.hpp"
#include "prx/libSceNKWebKit/include/WtfThreadExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

using namespace NKWebKit::WtfAbi;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "check failed at line %d\n", line);
    std::fflush(stderr);
    std::abort();
}

#define Require(value) Check((value), __LINE__)

struct Guard {
    explicit Guard(Lock& held) : lock(held) {
        std::uint8_t expected = 0;
        if (!std::atomic_ref(lock.byte).compare_exchange_strong(expected, 1)) _ZN3WTF4Lock8lockSlowEv(&lock);
    }
    ~Guard() {
        std::uint8_t expected = 1;
        if (!std::atomic_ref(lock.byte).compare_exchange_strong(expected, 0)) _ZN3WTF4Lock10unlockSlowEv(&lock);
    }
    Lock& lock;
};

struct Fixture {
    LockBox lock{1, {}};
    AutomaticThreadCondition* condition;

    Fixture() : condition(static_cast<AutomaticThreadCondition*>(_ZN3WTF10fastMallocEm(sizeof(AutomaticThreadCondition)))) {
        _ZN3WTF24AutomaticThreadConditionC1Ev(condition);
        Require(condition->refCount == 1 && condition->condition.hasWaiters == 0 && condition->threads.size == 0);
    }
    ~Fixture() {
        Require(condition->refCount == 1 && condition->threads.size == 0);
        _ZN3WTF24AutomaticThreadConditionD1Ev(condition);
        _ZN3WTF8fastFreeEPv(condition);
        Require(lock.refCount == 1 && lock.lock.byte == 0);
    }
    void NotifyOne() {
        const Guard guard(lock.lock);
        _ZN3WTF24AutomaticThreadCondition9notifyOneERKNS_14AbstractLockerE(condition, nullptr);
    }
    void NotifyAll() {
        const Guard guard(lock.lock);
        _ZN3WTF24AutomaticThreadCondition9notifyAllERKNS_14AbstractLockerE(condition, nullptr);
    }
};

struct ScriptedThread : AutomaticThread {
    Fixture* fixture;
    std::string* log;
    std::string script;
    std::size_t position;
    int refusals;
    std::string threadName;
};

std::atomic<int> liveThreads{0};

Thread& CurrentThreadObject() {
    for (PthreadKey key = 0; key < 1024; ++key) {
        auto* thread = static_cast<Thread*>(pthread_getspecific_nid_postfix(key));
        if (thread && _ZN3WTF37canCurrentThreadAccessThreadLocalDataERNS_6ThreadE(thread)) return *thread;
    }
    std::abort();
}

ScriptedThread& Scripted(AutomaticThread* self) {
    return *static_cast<ScriptedThread*>(self);
}

void APS5_VABI DestroyScripted(AutomaticThread* self) {
    ScriptedThread& thread = Scripted(self);
    if (thread.log) *thread.log += '~';
    _ZN3WTF15AutomaticThreadD2Ev(self);
    Require(self->vtable->name(self) == _ZNK3WTF15AutomaticThread4nameEv(self));
}

void APS5_VABI DeleteScripted(AutomaticThread* self) {
    DestroyScripted(self);
    delete &Scripted(self);
    --liveThreads;
}

const char* APS5_VABI ScriptedName(const AutomaticThread*) {
    return "Scripted Thread";
}

PollResult APS5_VABI PollScripted(AutomaticThread* self, const LockHolder*) {
    ScriptedThread& thread = Scripted(self);
    Require(thread.lock->lock.byte & 1);
    const char step = thread.position < thread.script.size() ? thread.script[thread.position++] : 'p';
    if (thread.log) *thread.log += step;
    if (step == 's') return PollResult::Stop;
    return step == 'p' ? PollResult::Wait : PollResult::Work;
}

WorkResult APS5_VABI WorkScripted(AutomaticThread* self) {
    ScriptedThread& thread = Scripted(self);
    const Guard guard(thread.lock->lock);
    if (thread.log) *thread.log += '.';
    Require(std::atomic_ref(thread.refCount).load() == 3);
    return thread.script[thread.position - 1] == 'q' ? WorkResult::Stop : WorkResult::Continue;
}

void APS5_VABI ScriptedDidStart(AutomaticThread* self) {
    ScriptedThread& thread = Scripted(self);
    Require(CurrentThreadObject().handle == pthread_self_nid_postfix());
    char name[32] = {};
    Require(pthread_getname_np_nid_postfix(pthread_self_nid_postfix(), name) == 0);
    const Guard guard(thread.lock->lock);
    thread.threadName = name;
    if (thread.log) *thread.log += '(';
}

void APS5_VABI ScriptedIsStopping(AutomaticThread* self, const LockHolder*) {
    ScriptedThread& thread = Scripted(self);
    Require(thread.lock->lock.byte & 1);
    if (thread.log) *thread.log += ')';
}

bool APS5_VABI ScriptedShouldSleep(AutomaticThread* self, const LockHolder*) {
    ScriptedThread& thread = Scripted(self);
    if (thread.log) *thread.log += '?';
    return thread.refusals-- <= 0;
}

const AutomaticThreadVtable scriptedVtable{DestroyScripted, DeleteScripted, ScriptedName, PollScripted, WorkScripted, ScriptedDidStart, ScriptedIsStopping, ScriptedShouldSleep};

ScriptedThread& CreateScripted(Fixture& fixture, std::string* log, const char* script, double timeout) {
    auto* thread = new ScriptedThread{};
    ++liveThreads;
    thread->vtable = &scriptedVtable;
    thread->refCount = 1;
    thread->lock = &fixture.lock;
    thread->condition = fixture.condition;
    thread->timeout = timeout;
    thread->isRunning = true;
    thread->fixture = &fixture;
    thread->log = log;
    thread->script = script;
    const Guard guard(fixture.lock.lock);
    ++fixture.lock.refCount;
    ++fixture.condition->refCount;
    fixture.condition->threads.append(thread);
    return *thread;
}

unsigned CountOf(ScriptedThread& thread) {
    return std::atomic_ref(thread.refCount).load();
}

void WaitUntilAlone(ScriptedThread& thread) {
    while (CountOf(thread) != 1) std::this_thread::yield();
}

template<typename TCondition>
void WaitUntil(Fixture& fixture, TCondition condition) {
    for (;;) {
        {
            const Guard guard(fixture.lock.lock);
            if (condition()) return;
        }
        std::this_thread::yield();
    }
}

void Delete(ScriptedThread& thread) {
    WaitUntilAlone(thread);
    thread.vtable->deletingDestructor(&thread);
}

void TestScripts() {
    const std::vector<std::pair<const char*, const char*>> cases{{"s", "(s)"}, {"q", "(q.)"}, {"ws", "(w.s)"}, {"wwq", "(w.w.q.)"}};
    for (const auto& [script, expected] : cases) {
        for (int how = 0; how < 3; ++how) {
            Fixture fixture;
            std::string log;
            ScriptedThread& thread = CreateScripted(fixture, &log, script, 10);
            Require(!_ZNK3WTF15AutomaticThread19hasUnderlyingThreadERKNS_14AbstractLockerE(&thread, nullptr));
            if (how == 0) {
                fixture.NotifyOne();
            } else if (how == 1) {
                fixture.NotifyAll();
            } else {
                const Guard guard(fixture.lock.lock);
                _ZN3WTF15AutomaticThread5startERKNS_14AbstractLockerE(&thread, nullptr);
                Require(_ZNK3WTF15AutomaticThread19hasUnderlyingThreadERKNS_14AbstractLockerE(&thread, nullptr));
            }
            _ZN3WTF15AutomaticThread4joinEv(&thread);
            WaitUntilAlone(thread);
            Require(log == expected);
            Require(thread.threadName == "Scripted Thread");
            Require(!thread.isRunning && !thread.isWaiting && !thread.hasUnderlyingThread);
            Require(_ZN3WTF15AutomaticThread7tryStopERKNS_14AbstractLockerE(&thread, nullptr));
            Delete(thread);
            Require(log == std::string(expected) + "~");
        }
    }
}

void TestWaitingAndNotifying() {
    Fixture fixture;
    std::string log;
    ScriptedThread& thread = CreateScripted(fixture, &log, "wpwpps", 1000);
    fixture.NotifyOne();
    for (int round = 0; round < 3; ++round) {
        WaitUntil(fixture, [&] { return thread.isWaiting; });
        const Guard guard(fixture.lock.lock);
        Require(_ZN3WTF15AutomaticThread9isWaitingERKNS_14AbstractLockerE(&thread, nullptr));
        Require(!_ZN3WTF15AutomaticThread7tryStopERKNS_14AbstractLockerE(&thread, nullptr));
        if (round == 0) _ZN3WTF24AutomaticThreadCondition9notifyOneERKNS_14AbstractLockerE(fixture.condition, nullptr);
        if (round == 1) Require(_ZN3WTF15AutomaticThread6notifyERKNS_14AbstractLockerE(&thread, nullptr));
        if (round == 2) _ZN3WTF24AutomaticThreadCondition9notifyAllERKNS_14AbstractLockerE(fixture.condition, nullptr);
        Require(!_ZN3WTF15AutomaticThread9isWaitingERKNS_14AbstractLockerE(&thread, nullptr));
    }
    _ZN3WTF15AutomaticThread4joinEv(&thread);
    WaitUntilAlone(thread);
    Require(log == "(w.pw.pps)");
    Require(!_ZN3WTF15AutomaticThread6notifyERKNS_14AbstractLockerE(&thread, nullptr));
    Delete(thread);
}

void TestIdleThreadsSleep() {
    Fixture fixture;
    std::string log;
    ScriptedThread& thread = CreateScripted(fixture, &log, "", 0.005);
    thread.refusals = 2;
    fixture.NotifyOne();
    WaitUntilAlone(thread);
    Require(log == "(p?p?p?)");
    Require(thread.isRunning && !thread.isWaiting && !thread.hasUnderlyingThread);
    log.clear();
    thread.script = "wps";
    fixture.NotifyAll();
    WaitUntil(fixture, [&] { return !thread.hasUnderlyingThread; });
    WaitUntilAlone(thread);
    Require(log == "(w.p?)");
    fixture.NotifyOne();
    _ZN3WTF15AutomaticThread4joinEv(&thread);
    WaitUntilAlone(thread);
    Require(log == "(w.p?)(s)");
    bool faulted = false;
    try {
        fixture.NotifyOne();
    } catch (const GuestFaultError&) {
        faulted = true;
    }
    Require(faulted);
    Delete(thread);
}

void TestConditionPicksOneThread() {
    Fixture fixture;
    std::vector<ScriptedThread*> threads;
    for (int index = 0; index < 4; ++index) threads.push_back(&CreateScripted(fixture, nullptr, "", 1000));
    const auto states = [&] {
        const Guard guard(fixture.lock.lock);
        std::string text;
        for (ScriptedThread* thread : threads) text += thread->isWaiting ? 'w' : thread->hasUnderlyingThread ? 'r' : '-';
        return text;
    };
    fixture.NotifyOne();
    WaitUntil(fixture, [&] { return threads[0]->isWaiting; });
    Require(states() == "w---");
    fixture.NotifyOne();
    WaitUntil(fixture, [&] { return threads[0]->isWaiting; });
    Require(states() == "w---");
    {
        const Guard guard(fixture.lock.lock);
        _ZN3WTF15AutomaticThread6notifyERKNS_14AbstractLockerE(threads[0], nullptr);
        _ZN3WTF24AutomaticThreadCondition9notifyOneERKNS_14AbstractLockerE(fixture.condition, nullptr);
        Require(threads[1]->hasUnderlyingThread && !threads[2]->hasUnderlyingThread);
    }
    fixture.NotifyAll();
    WaitUntil(fixture, [&] { return threads[0]->isWaiting && threads[1]->isWaiting && threads[2]->isWaiting && threads[3]->isWaiting; });
    {
        const Guard guard(fixture.lock.lock);
        for (ScriptedThread* thread : threads) thread->script = "s";
        _ZN3WTF24AutomaticThreadCondition9notifyAllERKNS_14AbstractLockerE(fixture.condition, nullptr);
    }
    for (ScriptedThread* thread : threads) _ZN3WTF15AutomaticThread4joinEv(thread);
    Delete(*threads[1]);
    Require(fixture.condition->threads.size == 3);
    Require(fixture.condition->threads[0] == threads[0] && fixture.condition->threads[1] == threads[2] && fixture.condition->threads[2] == threads[3]);
    for (int index : {3, 0, 2}) Delete(*threads[index]);
}

void TestConditionWait() {
    Fixture fixture;
    int stage = 0;
    {
        const Guard guard(fixture.lock.lock);
        Require(!_ZN3WTF24AutomaticThreadCondition7waitForERNS_4LockENS_7SecondsE(fixture.condition, &fixture.lock.lock, 0.002));
    }
    std::thread waiter([&] {
        const Guard guard(fixture.lock.lock);
        stage = 1;
        _ZN3WTF24AutomaticThreadCondition4waitERNS_4LockE(fixture.condition, &fixture.lock.lock);
        Require(stage == 2);
        stage = 3;
        Require(_ZN3WTF24AutomaticThreadCondition7waitForERNS_4LockENS_7SecondsE(fixture.condition, &fixture.lock.lock, 1000));
        Require(stage == 4);
    });
    WaitUntil(fixture, [&] { return stage == 1; });
    {
        const Guard guard(fixture.lock.lock);
        stage = 2;
        _ZN3WTF24AutomaticThreadCondition9notifyOneERKNS_14AbstractLockerE(fixture.condition, nullptr);
    }
    WaitUntil(fixture, [&] { return stage == 3; });
    {
        const Guard guard(fixture.lock.lock);
        stage = 4;
        _ZN3WTF24AutomaticThreadCondition9notifyAllERKNS_14AbstractLockerE(fixture.condition, nullptr);
    }
    waiter.join();
}

void TestNeverStarted() {
    Fixture fixture;
    std::string log;
    ScriptedThread& thread = CreateScripted(fixture, &log, "", 10);
    Require(_ZN3WTF15AutomaticThread7tryStopERKNS_14AbstractLockerE(&thread, nullptr));
    Require(!thread.isRunning);
    _ZN3WTF15AutomaticThread4joinEv(&thread);
    Delete(thread);
    Require(log == "~");
    Require(std::strcmp(_ZNK3WTF15AutomaticThread4nameEv(nullptr), "WTF::AutomaticThread") == 0);
}

void TestDeletingDestructor() {
    Fixture fixture;
    auto* thread = new (_ZN3WTF10fastMallocEm(sizeof(AutomaticThread))) AutomaticThread{};
    thread->lock = &fixture.lock;
    thread->condition = fixture.condition;
    ++fixture.lock.refCount;
    ++fixture.condition->refCount;
    fixture.condition->threads.append(thread);
    _ZN3WTF15AutomaticThreadD0Ev(thread);
    Require(fixture.condition->threads.size == 0);
}

void TestTheThreadDropsTheLastReference() {
    Fixture fixture;
    ScriptedThread& thread = CreateScripted(fixture, nullptr, "wps", 1000);
    fixture.NotifyOne();
    WaitUntil(fixture, [&] { return thread.isWaiting; });
    {
        const Guard guard(fixture.lock.lock);
        Require(std::atomic_ref(thread.refCount).fetch_sub(1) > 1);
        _ZN3WTF24AutomaticThreadCondition9notifyAllERKNS_14AbstractLockerE(fixture.condition, nullptr);
    }
    while (liveThreads) std::this_thread::yield();
    Require(fixture.condition->threads.size == 0);
}

void TestManyShortRounds() {
    for (int round = 0; round < 100; ++round) {
        Fixture fixture;
        std::string log;
        std::vector<ScriptedThread*> threads;
        for (int index = 0; index < 4; ++index) threads.push_back(&CreateScripted(fixture, &log, "wwws", round % 3 * 0.00005));
        fixture.NotifyAll();
        for (ScriptedThread* thread : threads) _ZN3WTF15AutomaticThread4joinEv(thread);
        for (ScriptedThread* thread : threads) Delete(*thread);
        std::size_t work = 0;
        for (char event : log) work += event == '.';
        Require(work == 12);
    }
}

#ifdef _WIN32
void TestNewThreadsWaitForTheirCreator() {
    DWORD_PTR cores = 0;
    DWORD_PTR systemCores = 0;
    Require(GetProcessAffinityMask(GetCurrentProcess(), &cores, &systemCores));
    for (int round = 0; round < 3; ++round) {
        Fixture fixture;
        ScriptedThread& thread = CreateScripted(fixture, nullptr, "s", 10);
        Require(SetProcessAffinityMask(GetCurrentProcess(), DWORD_PTR{1} << GetCurrentProcessorNumber()));
        Require(SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL));
        fixture.NotifyOne();
        Require(SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL));
        Require(SetProcessAffinityMask(GetCurrentProcess(), cores));
        _ZN3WTF15AutomaticThread4joinEv(&thread);
        Delete(thread);
    }
}
#endif

}

int main() {
#ifdef _WIN32
    TestNewThreadsWaitForTheirCreator();
#endif
    TestScripts();
    TestWaitingAndNotifying();
    TestIdleThreadsSleep();
    TestConditionPicksOneThread();
    TestConditionWait();
    TestNeverStarted();
    TestDeletingDestructor();
    TestTheThreadDropsTheLastReference();
    TestManyShortRounds();
    Require(liveThreads == 0);
    std::printf("WTF automatic thread tests passed\n");
    return 0;
}
