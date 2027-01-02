#include "SceTypes.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/System/include/RaiseHold.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <thread>

namespace {

constexpr int GuestSigBlock = 1;
constexpr int GuestSigUnblock = 2;
constexpr auto Limit = std::chrono::seconds(5);
constexpr auto Settle = std::chrono::milliseconds(100);

std::atomic<bool> g_started{false};
std::atomic<bool> g_leaveHandler{false};
std::atomic<bool> g_paused{false};
std::atomic<bool> g_goOn{false};
std::atomic<bool> g_block{false};
std::atomic<bool> g_blocked{false};
std::atomic<bool> g_unblock{false};
std::atomic<bool> g_stop{false};
std::atomic<int> g_entered{0};
std::atomic<int> g_result{-1};
std::atomic<RaiseStep> g_step{RaiseStep::None};
thread_local bool t_races = false;

void Check(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::fflush(stderr);
    std::_Exit(1);
}

template <typename Condition>
bool Within(std::chrono::steady_clock::duration limit, Condition condition) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!condition()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

void Pause(RaiseStep step) {
    if (!t_races || step != g_step.load()) return;
    t_races = false;
    g_paused.store(true);
    Check(Within(Limit, [] { return g_goOn.load(); }), "the paused thread was not let go on");
}

void APS5_VABI Handler(int, void*) {
    if (g_entered.fetch_add(1) == 0) Check(Within(Limit, [] { return g_leaveHandler.load(); }), "the first handler was not let go on");
}

void ChangeRaisedSignal(int how) {
    GuestSignalSet set{};
    set.bits[0] = 1u << (RaisedSignal - 1);
    Check(pthread_sigmask_nid_postfix(how, &set, nullptr) == 0, "changing the mask");
}

void* APS5_VABI Target(void*) {
    t_races = g_step.load() == RaiseStep::Released;
    g_started.store(true);
    while (!g_stop.load()) {
        if (g_block.exchange(false)) {
            ChangeRaisedSignal(GuestSigBlock);
            g_blocked.store(true);
        }
        if (g_unblock.exchange(false)) ChangeRaisedSignal(GuestSigUnblock);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return nullptr;
}

void* APS5_VABI Raiser(void* target) {
    t_races = true;
    g_result.store(sceKernelRaiseException(static_cast<Pthread>(target), RaisedSignal));
    return nullptr;
}

void RaiseWhileTheTargetBlocks(Pthread target) {
    Pthread raiser = nullptr;
    Check(scePthreadCreate(&raiser, nullptr, Raiser, target, "raiser") == 0, "creating the raiser");
    Check(Within(Limit, [] { return g_paused.load(); }), "the third raise did not look at the held ones");
    g_leaveHandler.store(true);
    Check(Within(Limit, [] { return g_entered.load() == 2; }), "the held raise did not arrive");
    g_block.store(true);
    Check(Within(Limit, [] { return g_blocked.load(); }), "the target did not block the signal");
    g_goOn.store(true);
    Check(scePthreadJoin(raiser, nullptr) == 0 && g_result.load() == 0, "the third raise");
    std::this_thread::sleep_for(Settle);
    Check(g_entered.load() == 2, "a raise arrived while the target blocks the signal");
    g_unblock.store(true);
}

void RaiseBeforeTheHandlerReturns(Pthread target) {
    g_leaveHandler.store(true);
    Check(Within(Limit, [] { return g_paused.load(); }), "the handler of the first raise did not end");
    Check(sceKernelRaiseException(target, RaisedSignal) == 0, "the third raise");
    g_goOn.store(true);
}

}

int main(int argc, char** argv) {
    Check(argc == 2, "arguments: mask or return");
    const bool mask = std::string_view(argv[1]) == "mask";
    g_step.store(mask ? RaiseStep::Counting : RaiseStep::Released);
    Check(sceKernelInstallExceptionHandler(RaisedSignal, reinterpret_cast<void*>(&Handler)) == 0, "installing the handler");
    RaiseRaceForTests_nid_no_patch(Pause);
    Pthread target = nullptr;
    Check(scePthreadCreate(&target, nullptr, Target, nullptr, "target") == 0, "creating the target");
    Check(Within(Limit, [] { return g_started.load(); }), "the target did not start");
    Check(sceKernelRaiseException(target, RaisedSignal) == 0, "the first raise");
    Check(Within(Limit, [] { return g_entered.load() == 1; }), "the first raise did not arrive");
    Check(sceKernelRaiseException(target, RaisedSignal) == 0, "the second raise");
    if (mask) RaiseWhileTheTargetBlocks(target);
    else RaiseBeforeTheHandlerReturns(target);
    static_cast<void>(Within(Limit, [] { return g_entered.load() == 3; }));
    std::this_thread::sleep_for(Settle);
    std::printf("%s: %d of 3 raises arrived\n", argv[1], g_entered.load());
    std::fflush(stdout);
    Check(g_entered.load() == 3, "a raise was lost or doubled");
    g_stop.store(true);
    Check(scePthreadJoin(target, nullptr) == 0, "joining the target");
}
