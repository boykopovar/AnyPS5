#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/libkernel.hpp"
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

extern "C" std::size_t ThreadSignalsForTests_nid_no_patch();

#define Require(condition) RequireAt((condition), __LINE__)

namespace {

constexpr int Threads = 100;
constexpr int Alarm = 14;
constexpr std::uintptr_t Ignored = 1;

enum class End { Return, Exit, Cancel };

void RequireAt(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "failed at line %d, errno %d, %zu records\n", line, *__error_nid_postfix(), ThreadSignalsForTests_nid_no_patch());
    std::fflush(stderr);
    std::_Exit(1);
}

void* APS5_VABI Run(void* argument) {
    GuestSignalSet blocked{};
    Require(sigprocmask_nid_postfix(3, nullptr, &blocked) == 0);
    switch (*static_cast<End*>(argument)) {
        case End::Return: break;
        case End::Exit: scePthreadExit(argument);
        case End::Cancel: for (;;) {
            scePthreadTestcancel();
            scePthreadYield();
        }
    }
    return argument;
}

void* APS5_VABI ArmAlarm(void*) {
    GuestItimerval soon{};
    soon.value.tv_usec = 20000;
    Require(setitimer_nid_postfix(0, &soon, nullptr) == 0);
    return nullptr;
}

void Join(Pthread thread) {
    Require(scePthreadJoin(thread, nullptr) == 0);
}

void AwaitRecords(std::size_t expected) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (ThreadSignalsForTests_nid_no_patch() != expected) {
        Require(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

}

int main() {
    Pthread thread = nullptr;
    std::array ends{End::Return, End::Exit, End::Cancel};
    Require(scePthreadCreate(&thread, nullptr, Run, &ends[0], "first") == 0);
    Join(thread);
    const auto records = ThreadSignalsForTests_nid_no_patch();
    for (auto& end : ends) {
        for (int index = 0; index < Threads; ++index) {
            Require(scePthreadCreate(&thread, nullptr, Run, &end, "ends") == 0);
            if (end == End::Cancel) Require(scePthreadCancel(thread) == 0);
            if (index % 2 == 0) Join(thread);
            else Require(scePthreadDetach(thread) == 0);
        }
        AwaitRecords(records);
    }
    GuestSigaction ignore{};
    ignore.handler = Ignored;
    Require(sigaction_nid_postfix(Alarm, &ignore, nullptr) == 0);
    Require(scePthreadCreate(&thread, nullptr, ArmAlarm, nullptr, "arms") == 0);
    Join(thread);
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    Require(ThreadSignalsForTests_nid_no_patch() <= records + 1);
    return 0;
}
