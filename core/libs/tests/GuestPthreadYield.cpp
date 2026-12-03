#include "prx/libkernel/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libc/include/CpuPartition.hpp"
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <thread>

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
static CpuPartition::CpuMask AllowedHostCpus() {
    CpuPartition::CpuMask cpus;
    cpu_set_t native;
    CPU_ZERO(&native);
    Require(pthread_getaffinity_np(pthread_self(), sizeof(native), &native) == 0);
    for (unsigned cpu = 0; cpu < cpus.size(); ++cpu) {
        if (CPU_ISSET(cpu, &native)) cpus.set(cpu);
    }
    return cpus;
}

struct GuestPlacement {
    CpuPartition::CpuMask first;
    CpuPartition::CpuMask last;
    std::atomic<int> phase{0};
};

static void* APS5_VABI CheckGuestPlacement(void* arg) {
    auto& test = *static_cast<GuestPlacement*>(arg);
    Require(AllowedHostCpus() == test.last);
    test.phase.store(1);
    test.phase.notify_one();
    test.phase.wait(1);
    Require(AllowedHostCpus() == test.first);
    return nullptr;
}

static int PartitionIntegration() {
    const auto launch = AllowedHostCpus();
    if (launch.count() < 3) return 77;
    unsigned cpus[3] = {};
    unsigned count = 0;
    for (unsigned cpu = 0; cpu < launch.size() && count < 3; ++cpu) {
        if (launch.test(cpu)) cpus[count++] = cpu;
    }
    GuestPlacement placement;
    placement.first.set(cpus[1]);
    placement.last.set(cpus[2]);
    const auto guest = placement.first | placement.last;
    CpuPartition::CpuMask driver;
    driver.set(cpus[0]);
    Require(setenv("APS5_CPU_PARTITION", "auto", 1) == 0);
    Require(setenv("APS5_DRIVER_CPUS", std::to_string(cpus[0]).c_str(), 1) == 0);
    const auto guestList = std::to_string(cpus[1]) + ',' + std::to_string(cpus[2]);
    Require(setenv("APS5_GUEST_CPUS", guestList.c_str(), 1) == 0);

    std::atomic<bool> initialized{false};
    std::thread existing([&] {
        initialized.wait(false);
        Require(AllowedHostCpus() == guest);
    });

    PthreadAttr attr = nullptr;
    Require(scePthreadAttrInit(&attr) == SCE_OK);
    const KernelCpumask last = KernelCpumask{1} << (std::bit_width(DEFAULT_THREAD_AFFINITY) - 1);
    Require(scePthreadAttrSetaffinity(&attr, last) == SCE_OK);
    Pthread worker = nullptr;
    Require(scePthreadCreate(&worker, &attr, CheckGuestPlacement, &placement, nullptr) == SCE_OK);
    Require(scePthreadAttrDestroy(&attr) == SCE_OK);
    Require(AllowedHostCpus() == guest);
    initialized.store(true);
    initialized.notify_one();
    existing.join();

    placement.phase.wait(0);
    Require(scePthreadSetaffinity(worker, 1) == SCE_OK);
    placement.phase.store(2);
    placement.phase.notify_one();
    Require(scePthreadJoin(worker, nullptr) == SCE_OK);

    std::thread queue([&] {
        Require(CpuPartition::CpuPartitionPinDriver_nid_no_patch(CpuPartition::DriverThread::Worker));
        Require(AllowedHostCpus() == driver);
        std::thread helper([&] { Require(AllowedHostCpus() == guest); });
        helper.join();
    });
    queue.join();
    return 0;
}
#endif

int main(int argc, char** argv) {
#ifdef __linux__
    if (argc == 2 && std::string_view(argv[1]) == "partition") return PartitionIntegration();
    Require(setenv("APS5_CPU_PARTITION", "off", 1) == 0);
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
