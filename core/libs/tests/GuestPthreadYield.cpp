#include "prx/libkernel/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string_view>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <pthread.h>
#include <sched.h>
#endif

static constexpr int SCE_OK = 0;
static constexpr int LONE_YIELDS = 4096;
static constexpr int ROUNDS = 64;
static constexpr std::uint64_t YIELD_LIMIT = 100000ull;

static void Require(bool value) { if (!value) std::abort(); }

static unsigned CurrentHostCpu() {
#ifdef _WIN32
    return GetCurrentProcessorNumber();
#else
    const int cpu = sched_getcpu();
    Require(cpu >= 0 && cpu < CPU_SETSIZE);
    return static_cast<unsigned>(cpu);
#endif
}

static bool PinHostThread(unsigned cpu) {
#ifdef _WIN32
    return SetThreadAffinityMask(GetCurrentThread(), DWORD_PTR{1} << cpu) != 0;
#else
    cpu_set_t one;
    CPU_ZERO(&one);
    CPU_SET(cpu, &one);
    return pthread_setaffinity_np(pthread_self(), sizeof(one), &one) == 0;
#endif
}

static std::atomic<bool> workerPinned{false};
static std::atomic<bool> workerReady{false};
static std::atomic<bool> start{false};
static std::atomic<int> turn{0};

static void WaitTurn(int value, std::uint64_t& yields) {
    while (turn.load() != value) {
        scePthreadYield();
        Require(++yields < YIELD_LIMIT);
    }
}

static void* APS5_VABI PingPong(void* arg) {
    const auto cpu = *static_cast<const unsigned*>(arg);
    workerPinned.store(PinHostThread(cpu));
    workerReady.store(true);
    workerReady.notify_one();
    start.wait(false);
    std::uint64_t yields = 0;
    for (int round = 0; round < ROUNDS; ++round) {
        WaitTurn(2 * round + 1, yields);
        turn.store(2 * round + 2);
    }
    return nullptr;
}

#ifdef __linux__
static void* APS5_VABI CheckHostMask(void* arg) {
    cpu_set_t actual;
    Require(sched_getaffinity(0, sizeof(actual), &actual) == 0);
    Require(CPU_EQUAL(&actual, static_cast<const cpu_set_t*>(arg)));
    return nullptr;
}

static int TestHostMask() {
    cpu_set_t inherited;
    Require(sched_getaffinity(0, sizeof(inherited), &inherited) == 0);
    int first = -1;
    int other = -1;
    for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
        if (!CPU_ISSET(cpu, &inherited)) continue;
        if (first < 0 && cpu < 64) first = cpu;
        else other = cpu;
    }
    if (first < 0 || other < 0) return 77;
    char mask[17];
    std::snprintf(mask, sizeof(mask), "%llx", 1ull << first);
    Require(setenv("APS5_GUEST_PTHREAD_CPU_MASK", mask, 1) == 0);
    for (const auto cpu : {first, other}) {
        if (cpu == other) Require(PinHostThread(other));
        cpu_set_t expected;
        CPU_ZERO(&expected);
        CPU_SET(cpu, &expected);
        Pthread worker = nullptr;
        Require(scePthreadCreate(&worker, nullptr, CheckHostMask, &expected, nullptr) == SCE_OK);
        Require(scePthreadJoin(worker, nullptr) == SCE_OK);
    }
    return 0;
}
#endif

int main(int argc, char** argv) {
#ifdef __linux__
    if (argc == 2 && std::string_view(argv[1]) == "--host-mask") return TestHostMask();
#else
    static_cast<void>(argc);
    static_cast<void>(argv);
#endif
    unsigned cpu = CurrentHostCpu();
    Require(PinHostThread(cpu));

    for (int call = 0; call < LONE_YIELDS; ++call) scePthreadYield();

    Pthread worker = nullptr;
    Require(scePthreadCreate(&worker, nullptr, PingPong, &cpu, nullptr) == SCE_OK);
    workerReady.wait(false);
    Require(workerPinned.load());

    std::uint64_t yields = 0;
    start.store(true);
    start.notify_one();
    for (int round = 0; round < ROUNDS; ++round) {
        Require(turn.load() == 2 * round);
        turn.store(2 * round + 1);
        WaitTurn(2 * round + 2, yields);
    }
    Require(scePthreadJoin(worker, nullptr) == SCE_OK);
    return 0;
}
