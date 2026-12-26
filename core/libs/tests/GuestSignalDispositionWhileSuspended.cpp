#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

using Handler = void (APS5_VABI *)(int);

static constexpr int SigUsr1 = 30;
static constexpr int SigUsr2 = 31;
static constexpr int SigBlock = 1;
static constexpr int Rounds = 2000;
static constexpr int DelaySteps = 10000;

static void Require(bool value) { if (!value) std::abort(); }

static std::atomic<int> handled{0};
static std::atomic<bool> done{false};
static std::atomic<bool> blocked{false};

static void APS5_VABI Count(int) { handled.fetch_add(1); }

struct Suspender {
    int interrupted = 0;
};

static void* APS5_VABI SuspendRounds(void* arg) {
    auto& state = *static_cast<Suspender*>(arg);
    const GuestSignalSet user1{{1u << (SigUsr1 - 1), 0, 0, 0}};
    const GuestSignalSet empty{{0, 0, 0, 0}};
    Require(sigprocmask_nid_postfix(SigBlock, &user1, nullptr) == 0);
    blocked.store(true);
    for (int round = 0; round < Rounds; ++round) {
        if (sigsuspend_nid_postfix(&empty) == -1 && *__error_nid_postfix() == 4) ++state.interrupted;
    }
    done.store(true);
    return nullptr;
}

static void* APS5_VABI SendRounds(void* arg) {
    const auto target = static_cast<Pthread>(arg);
    while (!blocked.load()) std::this_thread::yield();
    for (int round = 0; round < Rounds; ++round) {
        while (handled.load() < round) std::this_thread::yield();
        Require(pthread_kill_nid_postfix(target, SigUsr1) == 0);
    }
    return nullptr;
}

struct Waiter {
    bool suspend = false;
    std::atomic<int> allowed{0};
    std::atomic<int> entered{0};
    std::atomic<int> returned{0};
};

static void* APS5_VABI WaitForInstalledHandler(void* arg) {
    auto& waiter = *static_cast<Waiter*>(arg);
    const GuestSignalSet user2{{1u << (SigUsr2 - 1), 0, 0, 0}};
    const GuestSignalSet empty{{0, 0, 0, 0}};
    if (waiter.suspend) Require(sigprocmask_nid_postfix(SigBlock, &user2, nullptr) == 0);
    for (int round = 1; round <= Rounds; ++round) {
        while (waiter.allowed.load() < round) std::this_thread::yield();
        waiter.entered.store(round);
        Require((waiter.suspend ? sigsuspend_nid_postfix(&empty) : pause_nid_postfix()) == -1);
        Require(*__error_nid_postfix() == 4);
        waiter.returned.store(round);
    }
    return nullptr;
}

static void HandlerInstalledDuringWait(bool suspend) {
    handled.store(0);
    Waiter waiter;
    waiter.suspend = suspend;
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, WaitForInstalledHandler, &waiter, nullptr) == 0);
    for (int round = 1; round <= Rounds; ++round) {
        signal_nid_postfix(SigUsr2, nullptr);
        waiter.allowed.store(round);
        while (waiter.entered.load() < round) std::this_thread::yield();
        for (int step = 0; step < round * 37 % DelaySteps; ++step) std::atomic_signal_fence(std::memory_order_seq_cst);
        signal_nid_postfix(SigUsr2, Count);
        Require(pthread_kill_nid_postfix(thread, SigUsr2) == 0);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (waiter.returned.load() < round) {
            if (std::chrono::steady_clock::now() >= deadline) {
                std::fputs(suspend ? "sigsuspend slept through a signal sent after its handler was installed\n" : "pause slept through a signal sent after its handler was installed\n", stderr);
                std::abort();
            }
            std::this_thread::yield();
        }
        Require(handled.load() == round);
    }
    Require(scePthreadJoin(thread, nullptr) == 0);
}

int main() {
    const auto ignore = reinterpret_cast<Handler>(std::uintptr_t{1});
    Require(signal_nid_postfix(SigUsr1, Count) != reinterpret_cast<Handler>(std::uintptr_t(-1)));
    Suspender state;
    Pthread suspender = nullptr;
    Require(scePthreadCreate(&suspender, nullptr, SuspendRounds, &state, nullptr) == 0);
    Pthread sender = nullptr;
    Require(scePthreadCreate(&sender, nullptr, SendRounds, suspender, nullptr) == 0);
    while (!done.load()) {
        signal_nid_postfix(SigUsr2, ignore);
        signal_nid_postfix(SigUsr2, nullptr);
    }
    Require(scePthreadJoin(sender, nullptr) == 0);
    Require(scePthreadJoin(suspender, nullptr) == 0);
    Require(state.interrupted == Rounds);
    Require(handled.load() == Rounds);
    HandlerInstalledDuringWait(true);
    HandlerInstalledDuringWait(false);
    return 0;
}
