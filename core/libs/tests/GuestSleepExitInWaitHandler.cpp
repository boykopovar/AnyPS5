#include "SceTypes.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/System/include/UserContext.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <array>
#endif

extern "C" void KernelWakeSleepers_nid_no_patch();

static constexpr int SigUsr1 = 30;
static constexpr auto Limit = std::chrono::seconds(5);
static constexpr KernelUseconds WakeableMicros = 1000;
static constexpr KernelUseconds ShortestMicros = 1;
static constexpr int Rounds = 20;
static constexpr int LaterSleeps = 5;
static constexpr std::size_t LeftFrameBytes = 16 * 1024;
static constexpr unsigned char Reused = 0x5a;
#ifdef _WIN32
static constexpr int ShortestRounds = 20;
static constexpr std::size_t ReusedHandles = 64;
#else
static constexpr int ShortestRounds = 200;
static constexpr int RaisePhases = 40;
static constexpr int RaisesDuringSleep = 10;
static constexpr auto RaiseStep = std::chrono::microseconds(25);
static constexpr auto SleepUnderway = std::chrono::microseconds(100);
static constexpr auto SleepAlmostOver = std::chrono::microseconds(900);
static constexpr int LeftRounds = 40;
static constexpr std::size_t LandingBytes = 256 * 1024;
static constexpr std::uint64_t RedZoneBytes = 128;
static constexpr std::uint64_t StackAlignment = 16;
#endif

static std::atomic<bool> started{false};
static std::atomic<bool> slept{false};
static std::atomic<bool> jumping{false};
static std::atomic<bool> nesting{false};
static std::atomic<bool> handled{false};
static void* beforeSleep[5];
#ifndef _WIN32
static std::atomic<bool> recording{false};
static std::atomic<bool> leaving{false};
static std::atomic<bool> stopped{false};
static std::atomic<std::chrono::steady_clock::time_point> sleepBegan{};
static std::atomic<std::chrono::steady_clock::duration> handledAfter{};
static unsigned char* landing = nullptr;
static unsigned char* leftFrames = nullptr;
#endif

static void Check(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::fflush(stderr);
    std::_Exit(1);
}

static void Await(const std::atomic<bool>& flag, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!flag.load()) {
        Check(std::chrono::steady_clock::now() < deadline, what);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void WakeSleepers() {
    std::atomic<bool> woken{false};
    std::thread waker([&] {
        KernelWakeSleepers_nid_no_patch();
        woken.store(true);
    });
    Await(woken, "waking the sleepers did not return after a sleeper had exited");
    waker.join();
}

#ifndef _WIN32
[[gnu::no_sanitize("address")]] static void APS5_VABI LandOutsideSleep() {
    for (volatile unsigned char* byte = leftFrames; byte != landing; ++byte) *byte = Reused;
    WakeSleepers();
    for (const volatile unsigned char* byte = leftFrames; byte != landing; ++byte) Check(*byte == Reused, "waking the sleepers wrote to the stack of a sleep that a handler had left");
    scePthreadExit(nullptr);
}
#endif

static void SleepBesideAnother() {
    static const std::atomic<std::uint64_t> completions{0};
    constexpr std::uint64_t nanos = WakeableMicros * std::uint64_t{1000};
    Check(!TimedWait::SleepNanosUnlessChanged(nanos, completions, 0, nanos), "a sleep beside one that has not ended was woken");
}

[[noreturn]] static void APS5_VABI JumpOutOfSleep() {
    __builtin_longjmp(beforeSleep, 1);
}

static void APS5_VABI ExitingHandler(int, [[maybe_unused]] void* opaque) {
    if (nesting.load()) {
        SleepBesideAnother();
        handled.store(true);
        return;
    }
#ifdef _WIN32
    if (jumping.load()) JumpOutOfSleep();
#else
    if (jumping.load()) {
        auto& context = static_cast<UserUcontext*>(opaque)->mcontext;
        context.rip = reinterpret_cast<std::uint64_t>(&JumpOutOfSleep);
        context.rsp = (context.rsp - RedZoneBytes) / StackAlignment * StackAlignment - sizeof(std::uint64_t);
        return;
    }
    if (leaving.load()) {
        auto& context = static_cast<UserUcontext*>(opaque)->mcontext;
        leftFrames = reinterpret_cast<unsigned char*>(context.rsp);
        context.rip = reinterpret_cast<std::uint64_t>(&LandOutsideSleep);
        context.rsp = reinterpret_cast<std::uint64_t>(landing + LandingBytes) - sizeof(std::uint64_t);
        return;
    }
    if (recording.load()) {
        handledAfter.store(std::chrono::steady_clock::now() - sleepBegan.load());
        handled.store(true);
        return;
    }
#endif
    scePthreadExit(nullptr);
}

static void* APS5_VABI Sleeper(void* micros) {
    const auto sleep = *static_cast<const KernelUseconds*>(micros);
    started.store(true);
    for (;;) Check(sceKernelUsleep_nid_postfix(sleep) == 0, "sleep");
}

[[gnu::noinline, gnu::no_sanitize("address")]] static void ReuseLeftFrames() {
    volatile unsigned char frames[LeftFrameBytes];
    for (auto& byte : frames) byte = Reused;
}

template <bool Exits>
static void* APS5_VABI JumpingSleeper(void* micros) {
    if (__builtin_setjmp(beforeSleep) == 0) Sleeper(micros);
    ReuseLeftFrames();
    SleepBesideAnother();
    if (Exits) scePthreadExit(nullptr);
    return nullptr;
}

static void* APS5_VABI NestingSleeper(void* micros) {
    const auto sleep = *static_cast<const KernelUseconds*>(micros);
    started.store(true);
    while (!handled.load()) Check(sceKernelUsleep_nid_postfix(sleep) == 0, "a sleep with a sleeping handler");
    return nullptr;
}

static void* APS5_VABI LaterSleeper(void*) {
    for (int sleep = 0; sleep < LaterSleeps; ++sleep) Check(sceKernelUsleep_nid_postfix(WakeableMicros) == 0, "later sleep");
    slept.store(true);
    return nullptr;
}

static void ExitInSleep(void* (APS5_VABI* sleeper)(void*), KernelUseconds micros) {
    Pthread thread = nullptr;
    started.store(false);
    handled.store(false);
    Check(scePthreadCreate(&thread, nullptr, sleeper, &micros, "sleeper") == 0, "create");
    Await(started, "the sleeper did not start");
    Check(sceKernelRaiseException(thread, SigUsr1) == 0, "raise");
    Await(thread->_finished, "the sleeper did not exit from the handler");
    Check(scePthreadJoin(thread, nullptr) == 0, "join");
}

#ifndef _WIN32
static void* APS5_VABI RaisedSleeper(void*) {
    while (!stopped.load()) {
        sleepBegan.store(std::chrono::steady_clock::now());
        started.store(true);
        Check(sceKernelUsleep_nid_postfix(WakeableMicros) == 0, "a sleep with a raise");
    }
    return nullptr;
}

static void RaiseInSleep() {
    Pthread thread = nullptr;
    started.store(false);
    recording.store(true);
    Check(scePthreadCreate(&thread, nullptr, RaisedSleeper, nullptr, "raised") == 0, "create a raised sleeper");
    Await(started, "the raised sleeper did not start");
    int during = 0;
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    for (int round = 0; during < RaisesDuringSleep; ++round) {
        Check(std::chrono::steady_clock::now() < deadline, "raises into a sleep were held back until the sleep had ended");
        std::this_thread::sleep_for(round % RaisePhases * RaiseStep);
        handled.store(false);
        Check(sceKernelRaiseException(thread, SigUsr1) == 0, "raise into a sleep");
        Await(handled, "a raise into a sleep was not delivered");
        const auto after = handledAfter.load();
        if (after > SleepUnderway && after < SleepAlmostOver) ++during;
    }
    stopped.store(true);
    Check(scePthreadJoin(thread, nullptr) == 0, "join the raised sleeper");
    recording.store(false);
}

static void* APS5_VABI LeftSleeper(void* micros) {
    alignas(16) unsigned char stack[LandingBytes];
    landing = stack;
    return Sleeper(micros);
}

static void LeaveSleep() {
    leaving.store(true);
    for (int round = 0; round < LeftRounds; ++round) ExitInSleep(LeftSleeper, WakeableMicros);
    leaving.store(false);
}
#endif

static void SleepAgain() {
    Pthread thread = nullptr;
    slept.store(false);
    Check(scePthreadCreate(&thread, nullptr, LaterSleeper, nullptr, "later") == 0, "create a later sleeper");
    Await(slept, "a later sleep did not return after a sleeper had exited");
    Check(scePthreadJoin(thread, nullptr) == 0, "join the later sleeper");
}

int main() {
    Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&ExitingHandler)) == 0, "install the handler");
#ifndef _WIN32
    RaiseInSleep();
    LeaveSleep();
#endif
    const struct {
        void* (APS5_VABI* sleeper)(void*);
        KernelUseconds micros;
        int rounds;
        bool jumps;
        bool nests;
    } exits[] = {
        {Sleeper, WakeableMicros, Rounds, false, false},
        {Sleeper, ShortestMicros, ShortestRounds, false, false},
        {JumpingSleeper<true>, WakeableMicros, Rounds, true, false},
        {JumpingSleeper<false>, WakeableMicros, Rounds, true, false},
        {NestingSleeper, WakeableMicros, Rounds, false, true},
    };
    for (const auto& [sleeper, micros, rounds, jumps, nests] : exits) {
        jumping.store(jumps);
        nesting.store(nests);
        for (int round = 0; round < rounds; ++round) {
            ExitInSleep(sleeper, micros);
#ifdef _WIN32
            std::array<HANDLE, ReusedHandles> events{};
            for (auto& event : events) Check((event = CreateEventW(nullptr, TRUE, FALSE, nullptr)) != nullptr, "create an event");
#endif
            WakeSleepers();
#ifdef _WIN32
            for (const auto event : events) {
                Check(WaitForSingleObject(event, 0) == WAIT_TIMEOUT, "waking the sleepers set an event that reuses a handle of the exited thread");
                CloseHandle(event);
            }
#endif
            SleepAgain();
        }
    }
    return 0;
}
