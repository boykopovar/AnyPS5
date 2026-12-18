#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceJsc/libSceJsc.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <stdexcept>
#include <thread>

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WTF RunLoop check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

template<typename Function> bool ThrowsInvalidArgument(Function function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

void TestMainThreadIdentity() {
    Require(!_ZN3WTF7RunLoop6isMainEv());

    _ZN3WTF7RunLoop14initializeMainEv();
    Require(_ZN3WTF7RunLoop6isMainEv());

    std::atomic<bool> workerSawMainBefore{true};
    std::atomic<bool> workerSawMainAfterInit{true};
    std::thread worker([&] {
        workerSawMainBefore.store(_ZN3WTF7RunLoop6isMainEv());
        _ZN3WTF7RunLoop14initializeMainEv();
        workerSawMainAfterInit.store(_ZN3WTF7RunLoop6isMainEv());
        _ZN3WTF7RunLoop7iterateEv();
    });
    worker.join();

    Require(!workerSawMainBefore.load());
    Require(!workerSawMainAfterInit.load());
    Require(_ZN3WTF7RunLoop6isMainEv());
}

void TestIterateAndWakeUp() {
    _ZN3WTF7RunLoop7iterateEv();
    Require(ThrowsInvalidArgument([] { _ZN3WTF7RunLoop6wakeUpEv(nullptr); }));

    Jsc::WtfAbi::RunLoop loop{};
    _ZN3WTF7RunLoop6wakeUpEv(&loop);

    std::thread worker([&] { _ZN3WTF7RunLoop6wakeUpEv(&loop); });
    worker.join();

    for (int i = 0; i < 3; ++i) {
        std::thread ephemeral([] { _ZN3WTF7RunLoop7iterateEv(); });
        ephemeral.join();
    }

    _ZN3WTF7RunLoop7iterateEv();
}

void TestTimerBaseDeletingDestructor() {
    Require(ThrowsInvalidArgument([] { _ZN3WTF7RunLoop9TimerBaseD0Ev(nullptr); }));

    void* emptyRaw = _Znwm_nid_postfix(sizeof(Jsc::WtfAbi::RunLoopTimerBase));
    Require(emptyRaw != nullptr);
    auto* emptyTimer = new (emptyRaw) Jsc::WtfAbi::RunLoopTimerBase{nullptr, nullptr, nullptr};
    _ZN3WTF7RunLoop9TimerBaseD0Ev(emptyTimer);

    Jsc::WtfAbi::RunLoop loop{};
    _ZN3WTF7RunLoop6wakeUpEv(&loop);
    int taskDummy = 0;
    void* boundRaw = _Znwm_nid_postfix(sizeof(Jsc::WtfAbi::RunLoopTimerBase));
    Require(boundRaw != nullptr);
    auto* boundTimer = new (boundRaw) Jsc::WtfAbi::RunLoopTimerBase{nullptr, &loop, &taskDummy};
    _ZN3WTF7RunLoop9TimerBaseD0Ev(boundTimer);
}

} // namespace

int main() {
    TestMainThreadIdentity();
    TestIterateAndWakeUp();
    TestTimerBaseDeletingDestructor();
    return 0;
}
