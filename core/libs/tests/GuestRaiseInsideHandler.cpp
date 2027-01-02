#include "SceTypes.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/Semaphore/include/Semaphore.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <thread>

namespace {

constexpr int SigWinch = 28;
constexpr int SigUsr1 = 30;
constexpr int SigUsr2 = 31;
constexpr auto Limit = std::chrono::seconds(5);
constexpr auto Settle = std::chrono::milliseconds(100);
constexpr int ManyRaises = 200;

enum class Leave { Return, Exit, Jump, JumpWithoutMask, Context };

Leave g_leave = Leave::Return;
bool g_waits = false;
bool g_otherSignal = false;
bool g_jumpsInside = false;
bool g_many = false;
KernelSema g_idle{};
KernelSema g_idleAfterJump{};
KernelSema g_resume{};
std::atomic<bool> g_started{false};
std::atomic<bool> g_stop{false};
std::atomic<bool> g_jumped{false};
std::atomic<int> g_entered{0};
std::atomic<int> g_otherEntered{0};
std::atomic<int> g_depth{0};
std::atomic<int> g_deepest{0};
std::array<std::uint64_t, 16> g_jump{};
std::array<std::uint64_t, 16> g_innerJump{};
UserUcontext g_context{};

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

void APS5_VABI JumpingHandler(int) { longjmp_nid_postfix(g_innerJump.data(), 1); }

void APS5_VABI OtherHandler(int) {
    if (g_jumpsInside && setjmp_nid_postfix(g_innerJump.data()) == 0) static_cast<void>(raise_nid_postfix(SigWinch));
    g_otherEntered.fetch_add(1);
}

void LeaveHandler() {
    if (g_leave == Leave::Exit) scePthreadExit(nullptr);
    g_jumped.store(g_leave != Leave::Return);
    if (g_leave == Leave::Jump) longjmp_nid_postfix(g_jump.data(), 1);
    if (g_leave == Leave::JumpWithoutMask) _longjmp_nid_postfix(g_jump.data(), 1);
    if (g_leave == Leave::Context) setcontext_nid_postfix(&g_context);
}

void APS5_VABI Handler(int, void*) {
    const int depth = g_depth.fetch_add(1) + 1;
    if (depth > g_deepest.load()) g_deepest.store(depth);
    if (g_entered.fetch_add(1) != 0) {
        g_depth.fetch_sub(1);
        LeaveHandler();
        return;
    }
    if (g_otherSignal) Check(raise_nid_postfix(SigUsr2) == 0 && g_otherEntered.load() == 1, "another signal did not reach the handler that runs");
    for (int raise = 0; g_many && raise < ManyRaises; ++raise) Check(sceKernelRaiseException(scePthreadSelf(), SigUsr1) == 0, "raising on the handler's own thread");
    Check(sceKernelWaitSema(g_resume, 1, nullptr) == 0, "waiting in the handler");
    g_depth.fetch_sub(1);
    LeaveHandler();
}

void Idle() {
    g_started.store(true);
    while (!g_stop.load())
        if (g_waits) sceKernelWaitSema(g_jumped.load() ? g_idleAfterJump : g_idle, 1, nullptr);
}

void* APS5_VABI Target(void*) {
    if (g_leave == Leave::Jump) static_cast<void>(setjmp_nid_postfix(g_jump.data()));
    if (g_leave == Leave::JumpWithoutMask) static_cast<void>(_setjmp_nid_postfix(g_jump.data()));
    if (g_leave == Leave::Context) static_cast<void>(getcontext_nid_postfix(&g_context));
    Idle();
    return nullptr;
}

}

int main(int argc, char** argv) {
    Check(argc == 3, "arguments: return, other, outer, many, exit, longjmp, _longjmp or setcontext, then spin or wait");
    const std::string_view way = argv[1];
    g_leave = way == "exit" ? Leave::Exit : way == "longjmp" ? Leave::Jump : way == "_longjmp" ? Leave::JumpWithoutMask : way == "setcontext" ? Leave::Context : Leave::Return;
    g_jumpsInside = way == "outer";
    g_otherSignal = way == "other" || g_jumpsInside;
    g_many = way == "many";
    g_waits = std::string_view(argv[2]) == "wait";
    Check(sceKernelCreateSema(&g_idle, "idle", 0, 0, 1, nullptr) == 0 && sceKernelCreateSema(&g_idleAfterJump, "jumped", 0, 0, 1, nullptr) == 0 && sceKernelCreateSema(&g_resume, "resume", 0, 0, 1, nullptr) == 0, "semaphores");
    Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&Handler)) == 0, "installing the handler");
    const GuestSigaction other{reinterpret_cast<std::uintptr_t>(&OtherHandler), 0, {{1u << (SigUsr1 - 1)}}};
    const GuestSigaction jumping{reinterpret_cast<std::uintptr_t>(&JumpingHandler), 0, {}};
    Check(sigaction_nid_postfix(SigUsr2, &other, nullptr) == 0 && sigaction_nid_postfix(SigWinch, &jumping, nullptr) == 0, "installing the other handlers");
    Pthread thread = nullptr;
    Check(scePthreadCreate(&thread, nullptr, Target, nullptr, "target") == 0, "creating the target");
    Check(Within(Limit, [] { return g_started.load(); }), "the target did not start");
    if (g_waits) std::this_thread::sleep_for(Settle);
    Check(sceKernelRaiseException(thread, SigUsr1) == 0, "the first raise");
    Check(Within(Limit, [] { return g_entered.load() >= 1; }), "the first raise did not arrive");
    Check(sceKernelRaiseException(thread, SigUsr1) == 0, "the second raise");
    std::this_thread::sleep_for(Settle);
    const bool inside = g_entered.load() != 1;
    Check(sceKernelSignalSema(g_resume, 1) == 0, "letting the handler go on");
    const int expected = g_leave == Leave::Exit || g_leave == Leave::JumpWithoutMask ? 1 : g_many ? 2 + ManyRaises : 2;
    if (g_leave == Leave::Exit) Check(scePthreadJoin(thread, nullptr) == 0, "joining the thread that ended in the handler");
    else static_cast<void>(Within(expected == 1 ? Settle : Limit, [expected] { return g_entered.load() == expected; }));
    std::this_thread::sleep_for(Settle);
    std::printf("%s %s: %d raises arrived, %d expected, deepest %d%s\n", argv[1], argv[2], g_entered.load(), expected, g_deepest.load(), inside ? ", the second inside the handler of the first" : "");
    std::fflush(stdout);
    Check(!inside && g_deepest.load() == 1, "a raise ran inside the handler of the one before it");
    Check(g_entered.load() == expected, "a raise that came while the handler ran was lost or doubled");
    if (g_leave == Leave::Exit) return 0;
    g_stop.store(true);
    if (g_waits) Check(sceKernelSignalSema(g_jumped.load() ? g_idleAfterJump : g_idle, 1) == 0, "waking the target");
    Check(scePthreadJoin(thread, nullptr) == 0, "joining the target");
}
