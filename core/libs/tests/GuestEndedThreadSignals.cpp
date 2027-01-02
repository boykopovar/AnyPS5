#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/libkernel.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

extern "C" std::size_t ThreadSignalsForTests_nid_no_patch();
extern "C" void AioHoldWorkerForTest_nid_no_patch(bool hold);

#define Require(condition) RequireAt((condition), __LINE__)

namespace {

constexpr int Threads = 100;
constexpr int Alarm = 14;
constexpr int User1 = 30;
constexpr int Block = 1;
constexpr int NotifyBySignal = 1;
constexpr int ClockMonotonic = 4;
constexpr int Create = 0x200;
constexpr int ReadWrite = 2;
constexpr std::uintptr_t Ignored = 1;

enum class End { Return, Exit, Cancel };

void RequireAt(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "failed at line %d, errno %d, %zu records\n", line, *__error_nid_postfix(), ThreadSignalsForTests_nid_no_patch());
    std::fflush(stderr);
    std::_Exit(1);
}

std::atomic<int> g_started{0};

void* APS5_VABI Run(void* argument) {
    GuestSignalSet blocked{};
    Require(sigprocmask_nid_postfix(3, nullptr, &blocked) == 0);
    ++g_started;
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

GuestSignalSet User1Set() {
    GuestSignalSet set{};
    set.bits[(User1 - 1) / 32] = 1u << ((User1 - 1) % 32);
    return set;
}

void BlockUser1() {
    const auto set = User1Set();
    Require(sigprocmask_nid_postfix(Block, &set, nullptr) == 0);
}

void TakeUser1() {
    const auto set = User1Set();
    const KernelTimespec limit{5, 0};
    unsigned char info[80]{};
    Require(sigtimedwait_nid_postfix(&set, info, &limit) == User1);
}

int g_timer = -1;
KernelTimespec g_first{};

void* APS5_VABI ArmTimer(void* period) {
    BlockUser1();
    const GuestSigevent event{NotifyBySignal, User1, 0, {}};
    Require(ktimer_create_nid_postfix(ClockMonotonic, &event, &g_timer) == 0);
    const GuestItimerspec spec{{0, static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>(period))}, g_first};
    Require(ktimer_settime_nid_postfix(g_timer, 0, &spec, nullptr) == 0);
    return nullptr;
}

void* APS5_VABI SubmitRead(void* request) {
    BlockUser1();
    Require(aio_read_nid_postfix(static_cast<GuestAiocb*>(request)) == 0);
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

void CheckTimer(KernelTimespec first, std::int64_t period, int signals, std::size_t records) {
    Pthread thread = nullptr;
    g_first = first;
    Require(scePthreadCreate(&thread, nullptr, ArmTimer, reinterpret_cast<void*>(static_cast<std::uintptr_t>(period)), "timer") == 0);
    Join(thread);
    if (period != 0 || signals == 0) Require(ThreadSignalsForTests_nid_no_patch() == records + 2);
    for (int taken = 0; taken < signals; ++taken) TakeUser1();
    if (period == 0 && signals != 0) AwaitRecords(records);
    Require(ktimer_delete_nid_postfix(g_timer) == 0);
    AwaitRecords(records);
}

std::atomic<int> g_handled{0};
std::atomic<int> g_checked{0};

void APS5_VABI CountUser1(int) {
    ++g_handled;
}

void RequireAllBlocked() {
    GuestSignalSet blocked{};
    Require(sigprocmask_nid_postfix(Block, nullptr, &blocked) == 0);
    for (const auto word : blocked.bits) Require(word == 0xffffffffu);
}

void APS5_VABI SuspendAtExit(void* suspends) {
    RequireAllBlocked();
    if (suspends != nullptr) {
        const GuestSignalSet none{};
        Require(sigsuspend_nid_postfix(&none) == -1 && *__error_nid_postfix() == 4);
        RequireAllBlocked();
    }
    ++g_checked;
}

void* APS5_VABI LeaveDestructor(void* suspends) {
    BlockUser1();
    Require(__cxa_thread_atexit_nid_postfix(SuspendAtExit, suspends, nullptr) == 0);
    return nullptr;
}

void CheckSuspend(std::size_t records) {
    GuestSigaction count{};
    count.handler = reinterpret_cast<std::uintptr_t>(&CountUser1);
    Require(sigaction_nid_postfix(User1, &count, nullptr) == 0);
    Require(kill_nid_postfix(getpid_nid_postfix(), User1) == 0);
    for (int index = 0; index < 2; ++index) {
        Pthread thread = nullptr;
        Require(scePthreadCreate(&thread, nullptr, LeaveDestructor, index == 0 ? &g_handled : nullptr, "suspends") == 0);
        Join(thread);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (g_checked != index + 1) {
            Require(std::chrono::steady_clock::now() < deadline);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        AwaitRecords(records);
    }
    Require(g_handled == 1);
}

void CheckRead(std::size_t records) {
    Require(mkdir_nid_postfix("/temp0", 0777) == 0 || *__error_nid_postfix() == 17);
    const int descriptor = open_nid_postfix("/temp0/ended_thread_signals", Create | ReadWrite, 0666);
    Require(descriptor >= 0 && write_nid_postfix(descriptor, "data", 4) == 4);
    std::array<char, 4> buffer{};
    GuestAiocb request{};
    request.fildes = descriptor;
    request.buf = buffer.data();
    request.nbytes = buffer.size();
    request.sigevent = {NotifyBySignal, User1, 0, {}};
    AioHoldWorkerForTest_nid_no_patch(true);
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, SubmitRead, &request, "read") == 0);
    Join(thread);
    Require(ThreadSignalsForTests_nid_no_patch() == records + 2);
    AioHoldWorkerForTest_nid_no_patch(false);
    TakeUser1();
    AwaitRecords(records);
    Require(aio_return_nid_postfix(&request) == 4);
    Require(close_nid_postfix(descriptor) == 0 && unlink_nid_postfix("/temp0/ended_thread_signals") == 0);
}

}

int main() {
    Pthread thread = nullptr;
    std::array ends{End::Return, End::Exit, End::Cancel};
    Require(scePthreadCreate(&thread, nullptr, Run, &ends[0], "first") == 0);
    Join(thread);
    const auto records = ThreadSignalsForTests_nid_no_patch();
    for (auto& end : ends) {
        g_started = 0;
        for (int index = 0; index < Threads; ++index) {
            Require(scePthreadCreate(&thread, nullptr, Run, &end, "ends") == 0);
            if (end == End::Cancel) Require(scePthreadCancel(thread) == 0);
            if (index % 2 == 0) Join(thread);
            else Require(scePthreadDetach(thread) == 0);
        }
        while (g_started != Threads) std::this_thread::yield();
        AwaitRecords(records);
    }
    BlockUser1();
    const auto registered = ThreadSignalsForTests_nid_no_patch();
    CheckTimer({3600, 0}, 0, 0, registered);
    CheckTimer({0, 50000000}, 0, 1, registered);
    CheckTimer({0, 50000000}, 10000000, 3, registered);
    CheckRead(registered);
    CheckSuspend(registered);
    GuestSigaction ignore{};
    ignore.handler = Ignored;
    Require(sigaction_nid_postfix(Alarm, &ignore, nullptr) == 0);
    Require(scePthreadCreate(&thread, nullptr, ArmAlarm, nullptr, "arms") == 0);
    Join(thread);
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    Require(ThreadSignalsForTests_nid_no_patch() <= registered + 1);
    return 0;
}
