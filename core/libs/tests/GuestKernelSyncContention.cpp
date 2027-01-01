#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/Pthread/include/Cond.hpp"
#include "prx/libkernel/Pthread/include/Mutex.hpp"
#include "prx/libkernel/Pthread/include/Rwlock.hpp"
#include "prx/libkernel/Semaphore/include/Semaphore.hpp"
#include "SceTypes.hpp"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sched.h>
#include <time.h>
#endif

namespace {

constexpr std::uint64_t Seed = 0x9e3779b97f4a7c15ULL;
constexpr std::uint32_t WaitAnd = 0x01;
constexpr std::uint32_t WaitOr = 0x02;
constexpr std::uint32_t ClearPattern = 0x20;
constexpr std::uint32_t MultipleWaiters = 0x20;
constexpr int Crowd = 8;

void Require(bool value, const char* message) {
    if (!value) {
        std::fprintf(stderr, "FAILED: %s\n", message);
        std::fflush(stderr);
        std::abort();
    }
}

std::uint64_t WallNanos() {
#ifdef _WIN32
    static const std::uint64_t frequency = [] {
        LARGE_INTEGER value{};
        QueryPerformanceFrequency(&value);
        return static_cast<std::uint64_t>(value.QuadPart);
    }();
    LARGE_INTEGER counter{};
    QueryPerformanceCounter(&counter);
    const auto ticks = static_cast<std::uint64_t>(counter.QuadPart);
    return ticks / frequency * 1000000000ULL + ticks % frequency * 1000000000ULL / frequency;
#else
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return static_cast<std::uint64_t>(now.tv_sec) * 1000000000ULL + static_cast<std::uint64_t>(now.tv_nsec);
#endif
}

#ifdef _WIN32
constexpr const char* CpuUnit = "cyc";
std::uint64_t ProcessCpu() {
    ULONG64 cycles = 0;
    QueryProcessCycleTime(GetCurrentProcess(), &cycles);
    return cycles;
}
#else
constexpr const char* CpuUnit = "ns";
std::uint64_t ProcessCpu() {
    timespec used{};
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &used);
    return static_cast<std::uint64_t>(used.tv_sec) * 1000000000ULL + static_cast<std::uint64_t>(used.tv_nsec);
}
#endif

std::uint64_t NextRandom(std::uint64_t& state) {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
}

void Work(std::uint64_t steps) {
    static thread_local volatile std::uint32_t sink = 0;
    for (std::uint64_t step = 0; step < steps; ++step) sink = sink + 1;
}

struct Options {
    bool bench = false;
    long scale = 1;
    std::string filter;
};

Options options;

bool Selected(const char* name) {
    return options.filter.empty() || std::strstr(name, options.filter.c_str()) != nullptr;
}

long Count(long benchCount) {
    return options.bench ? benchCount * options.scale : std::max(1L, benchCount / 200);
}

struct Meter {
    std::uint64_t wall = WallNanos();
    std::uint64_t cpu = ProcessCpu();

    void Report(const char* name, long ops, const char* extra = "") const {
        const double elapsed = static_cast<double>(WallNanos() - wall);
        const double used = static_cast<double>(ProcessCpu() - cpu);
        std::printf("%-26s wall_ns=%.1f cpu_%s=%.1f ops=%ld%s\n", name, elapsed / static_cast<double>(ops), CpuUnit, used / static_cast<double>(ops), ops, extra);
        std::fflush(stdout);
    }
};

struct Shared {
    long rounds = 0;
    int crowd = 0;
    KernelSema first = nullptr;
    KernelSema second = nullptr;
    KernelSema ack = nullptr;
    KernelEventFlag flag = nullptr;
    PthreadMutex mutex = nullptr;
    PthreadCond cond = nullptr;
    PthreadRwlock rwlock = nullptr;
    unsigned writeEvery = 0;
    std::uint32_t word = 0;
    long turn = 0;
    long counter = 0;
    std::atomic<bool> stop{false};
};

struct Worker {
    void (*body)(Worker&) = nullptr;
    Shared* shared = nullptr;
    int index = 0;
    std::atomic<bool>* gate = nullptr;
    std::atomic<int>* arrived = nullptr;
};

void* APS5_VABI Entry(void* opaque) {
    auto& worker = *static_cast<Worker*>(opaque);
    worker.arrived->fetch_add(1);
    while (!worker.gate->load(std::memory_order_acquire)) std::this_thread::yield();
    worker.body(worker);
    return nullptr;
}

void RunWorkers(const char* name, long ops, std::vector<Worker>& workers) {
    std::atomic<bool> gate{false};
    std::atomic<int> arrived{0};
    std::vector<Pthread> threads;
    for (auto& worker : workers) {
        worker.gate = &gate;
        worker.arrived = &arrived;
        Pthread thread = nullptr;
        Require(scePthreadCreate(&thread, nullptr, Entry, &worker, nullptr) == 0, "thread create");
        threads.push_back(thread);
    }
    while (arrived.load() != static_cast<int>(workers.size())) std::this_thread::yield();
    const Meter meter;
    gate.store(true, std::memory_order_release);
    for (auto thread : threads) Require(scePthreadJoin(thread, nullptr) == 0, "thread join");
    meter.Report(name, ops);
}

KernelSema CreateSema(int init, int max) {
    KernelSema sema = nullptr;
    Require(sceKernelCreateSema(&sema, "bench", 0x01, init, max, nullptr) == 0, "create semaphore");
    return sema;
}

KernelEventFlag CreateFlag() {
    KernelEventFlag flag = nullptr;
    Require(sceKernelCreateEventFlag(&flag, "bench", MultipleWaiters, 0, nullptr) == 0, "create event flag");
    return flag;
}

PthreadMutex CreateMutex() {
    PthreadMutex mutex = nullptr;
    Require(scePthreadMutexInit(&mutex, nullptr, nullptr) == 0, "mutex init");
    return mutex;
}

PthreadCond CreateCond() {
    PthreadCond cond = nullptr;
    Require(scePthreadCondInit(&cond, nullptr, nullptr) == 0, "cond init");
    return cond;
}

PthreadRwlock CreateRwlock() {
    PthreadRwlock rwlock = nullptr;
    Require(scePthreadRwlockInit(&rwlock, nullptr, nullptr) == 0, "rwlock init");
    return rwlock;
}

void Release(Shared& shared) {
    if (shared.first) Require(sceKernelDeleteSema(shared.first) == 0, "delete semaphore");
    if (shared.second) Require(sceKernelDeleteSema(shared.second) == 0, "delete semaphore");
    if (shared.ack) Require(sceKernelDeleteSema(shared.ack) == 0, "delete semaphore");
    if (shared.flag) Require(sceKernelDeleteEventFlag(shared.flag) == 0, "delete event flag");
    if (shared.cond) Require(scePthreadCondDestroy(&shared.cond) == 0, "cond destroy");
    if (shared.mutex) Require(scePthreadMutexDestroy(&shared.mutex) == 0, "mutex destroy");
    if (shared.rwlock) Require(scePthreadRwlockDestroy(&shared.rwlock) == 0, "rwlock destroy");
}

void UncontendedMutex() {
    const long ops = Count(2000000);
    PthreadMutex mutex = CreateMutex();
    const Meter meter;
    for (long op = 0; op < ops; ++op) {
        Require(scePthreadMutexLock(&mutex) == 0, "lock");
        Require(scePthreadMutexUnlock(&mutex) == 0, "unlock");
    }
    meter.Report("uncontended.mutex", ops);
    Require(scePthreadMutexDestroy(&mutex) == 0, "mutex destroy");
}

void UncontendedSema() {
    const long ops = Count(1000000);
    KernelSema sema = CreateSema(0, 1);
    const Meter meter;
    for (long op = 0; op < ops; ++op) {
        Require(sceKernelSignalSema(sema, 1) == 0, "signal");
        Require(sceKernelWaitSema(sema, 1, nullptr) == 0, "wait");
    }
    meter.Report("uncontended.sema", ops);
    Require(sceKernelDeleteSema(sema) == 0, "delete semaphore");
}

void UncontendedEventFlag() {
    const long ops = Count(1000000);
    KernelEventFlag flag = CreateFlag();
    const Meter meter;
    for (long op = 0; op < ops; ++op) {
        std::uint64_t result = 0;
        Require(sceKernelSetEventFlag(flag, 1) == 0, "set");
        Require(sceKernelPollEventFlag(flag, 1, WaitOr | ClearPattern, &result) == 0 && result == 1, "poll");
    }
    meter.Report("uncontended.evf", ops);
    Require(sceKernelDeleteEventFlag(flag) == 0, "delete event flag");
}

void UncontendedCondSignal() {
    const long ops = Count(1000000);
    PthreadCond cond = CreateCond();
    const Meter meter;
    for (long op = 0; op < ops; ++op) Require(scePthreadCondSignal(&cond) == 0, "signal");
    meter.Report("uncontended.cond_signal", ops);
    Require(scePthreadCondDestroy(&cond) == 0, "cond destroy");
}

void UncontendedAddressWake() {
    const long ops = Count(1000000);
    std::uint32_t word = 0;
    const Meter meter;
    for (long op = 0; op < ops; ++op) Require(sceKernelSyncOnAddressWake(&word, 1) >= 0, "wake");
    meter.Report("uncontended.addr_wake", ops);
}

void UncontendedRwlockRd() {
    const long ops = Count(2000000);
    PthreadRwlock rwlock = CreateRwlock();
    const Meter meter;
    for (long op = 0; op < ops; ++op) {
        Require(scePthreadRwlockRdlock(&rwlock) == 0, "rdlock");
        Require(scePthreadRwlockUnlock(&rwlock) == 0, "unlock");
    }
    meter.Report("uncontended.rwlock_rd", ops);
    Require(scePthreadRwlockDestroy(&rwlock) == 0, "rwlock destroy");
}

void UncontendedRwlockWr() {
    const long ops = Count(2000000);
    PthreadRwlock rwlock = CreateRwlock();
    const Meter meter;
    for (long op = 0; op < ops; ++op) {
        Require(scePthreadRwlockWrlock(&rwlock) == 0, "wrlock");
        Require(scePthreadRwlockUnlock(&rwlock) == 0, "unlock");
    }
    meter.Report("uncontended.rwlock_wr", ops);
    Require(scePthreadRwlockDestroy(&rwlock) == 0, "rwlock destroy");
}

void SemaDriver(Worker& worker) {
    auto& shared = *worker.shared;
    for (long round = 0; round < shared.rounds; ++round) {
        Require(sceKernelSignalSema(shared.first, 1) == 0, "driver signal");
        Require(sceKernelWaitSema(shared.second, 1, nullptr) == 0, "driver wait");
    }
}

void SemaEcho(Worker& worker) {
    auto& shared = *worker.shared;
    for (long round = 0; round < shared.rounds; ++round) {
        Require(sceKernelWaitSema(shared.first, 1, nullptr) == 0, "echo wait");
        Require(sceKernelSignalSema(shared.second, 1) == 0, "echo signal");
    }
}

void FlagDriver(Worker& worker) {
    auto& shared = *worker.shared;
    for (long round = 0; round < shared.rounds; ++round) {
        std::uint64_t result = 0;
        Require(sceKernelSetEventFlag(shared.flag, 1) == 0, "driver set");
        Require(sceKernelWaitEventFlag(shared.flag, 2, WaitOr | ClearPattern, &result, nullptr) == 0, "driver wait");
    }
}

void FlagEcho(Worker& worker) {
    auto& shared = *worker.shared;
    for (long round = 0; round < shared.rounds; ++round) {
        std::uint64_t result = 0;
        Require(sceKernelWaitEventFlag(shared.flag, 1, WaitOr | ClearPattern, &result, nullptr) == 0, "echo wait");
        Require(sceKernelSetEventFlag(shared.flag, 2) == 0, "echo set");
    }
}

void AwaitWord(std::uint32_t& word, std::uint32_t leave) {
    for (;;) {
        const std::uint32_t seen = std::atomic_ref<std::uint32_t>(word).load();
        if (seen != leave) return;
        const int result = sceKernelSyncOnAddressWait32(&word, leave, nullptr, nullptr);
        Require(result == 0 || result == static_cast<int>(SCE_KERNEL_ERROR_EAGAIN), "address wait");
    }
}

void AddressDriver(Worker& worker) {
    auto& shared = *worker.shared;
    for (long round = 0; round < shared.rounds; ++round) {
        std::atomic_ref<std::uint32_t>(shared.word).store(1);
        Require(sceKernelSyncOnAddressWake(&shared.word, 1) >= 0, "driver wake");
        AwaitWord(shared.word, 1);
    }
}

void AddressEcho(Worker& worker) {
    auto& shared = *worker.shared;
    for (long round = 0; round < shared.rounds; ++round) {
        AwaitWord(shared.word, 0);
        std::atomic_ref<std::uint32_t>(shared.word).store(0);
        Require(sceKernelSyncOnAddressWake(&shared.word, 1) >= 0, "echo wake");
    }
}

void CondDriver(Worker& worker) {
    auto& shared = *worker.shared;
    for (long round = 0; round < shared.rounds; ++round) {
        Require(scePthreadMutexLock(&shared.mutex) == 0, "driver lock");
        shared.turn = 1;
        Require(scePthreadCondSignal(&shared.cond) == 0, "driver signal");
        while (shared.turn != 0) Require(scePthreadCondWait(&shared.cond, &shared.mutex) == 0, "driver wait");
        Require(scePthreadMutexUnlock(&shared.mutex) == 0, "driver unlock");
    }
}

void CondEcho(Worker& worker) {
    auto& shared = *worker.shared;
    for (long round = 0; round < shared.rounds; ++round) {
        Require(scePthreadMutexLock(&shared.mutex) == 0, "echo lock");
        while (shared.turn != 1) Require(scePthreadCondWait(&shared.cond, &shared.mutex) == 0, "echo wait");
        shared.turn = 0;
        Require(scePthreadCondSignal(&shared.cond) == 0, "echo signal");
        Require(scePthreadMutexUnlock(&shared.mutex) == 0, "echo unlock");
    }
}

enum class Primitive { Sema, Flag, Address, Cond };

void PingPong(const char* name, Primitive primitive, int pairs, long benchRounds) {
    if (!Selected(name)) return;
    const long rounds = Count(benchRounds);
    std::vector<Shared> shared(static_cast<std::size_t>(pairs));
    std::vector<Worker> workers;
    for (auto& pair : shared) {
        pair.rounds = rounds;
        void (*driver)(Worker&) = nullptr;
        void (*echo)(Worker&) = nullptr;
        switch (primitive) {
        case Primitive::Sema:
            pair.first = CreateSema(0, 1);
            pair.second = CreateSema(0, 1);
            driver = SemaDriver;
            echo = SemaEcho;
            break;
        case Primitive::Flag:
            pair.flag = CreateFlag();
            driver = FlagDriver;
            echo = FlagEcho;
            break;
        case Primitive::Address:
            driver = AddressDriver;
            echo = AddressEcho;
            break;
        case Primitive::Cond:
            pair.mutex = CreateMutex();
            pair.cond = CreateCond();
            driver = CondDriver;
            echo = CondEcho;
            break;
        }
        workers.push_back(Worker{driver, &pair, 0});
        workers.push_back(Worker{echo, &pair, 1});
    }
    RunWorkers(name, rounds * pairs, workers);
    for (auto& pair : shared) Release(pair);
}

void MutexContender(Worker& worker) {
    auto& shared = *worker.shared;
    std::uint64_t state = Seed + static_cast<std::uint64_t>(worker.index);
    for (long round = 0; round < shared.rounds; ++round) {
        const std::uint64_t random = NextRandom(state);
        Require(scePthreadMutexLock(&shared.mutex) == 0, "contender lock");
        Work(random & 31);
        ++shared.counter;
        Require(scePthreadMutexUnlock(&shared.mutex) == 0, "contender unlock");
        Work((random >> 8) & 63);
    }
}

void ContendedMutex(const char* name, int threads, long benchOps) {
    if (!Selected(name)) return;
    Shared shared;
    shared.rounds = Count(benchOps) / threads;
    shared.mutex = CreateMutex();
    std::vector<Worker> workers;
    for (int index = 0; index < threads; ++index) workers.push_back(Worker{MutexContender, &shared, index});
    RunWorkers(name, shared.rounds * threads, workers);
    Require(shared.counter == shared.rounds * threads, "a contended increment was lost");
    Release(shared);
}

void RwlockReaderWorker(Worker& worker) {
    auto& shared = *worker.shared;
    for (long round = 0; round < shared.rounds; ++round) {
        Require(scePthreadRwlockRdlock(&shared.rwlock) == 0, "rwlock rdlock");
        Require(scePthreadRwlockUnlock(&shared.rwlock) == 0, "rwlock unlock");
    }
}

void RwlockMixedWorker(Worker& worker) {
    auto& shared = *worker.shared;
    std::uint64_t observed = 0;
    for (long round = 0; round < shared.rounds; ++round) {
        if (shared.writeEvery != 0 && ((static_cast<unsigned long>(round) + static_cast<unsigned long>(worker.index) * 131UL) % shared.writeEvery) == 0) {
            Require(scePthreadRwlockWrlock(&shared.rwlock) == 0, "rwlock wrlock");
            ++shared.counter;
            Require(scePthreadRwlockUnlock(&shared.rwlock) == 0, "rwlock unlock");
        } else {
            Require(scePthreadRwlockRdlock(&shared.rwlock) == 0, "rwlock rdlock");
            observed += static_cast<std::uint64_t>(shared.counter);
            Require(scePthreadRwlockUnlock(&shared.rwlock) == 0, "rwlock unlock");
        }
    }
    static std::atomic<std::uint64_t> sink{0};
    sink.fetch_add(observed, std::memory_order_relaxed);
}

void RwlockWriterWorker(Worker& worker) {
    auto& shared = *worker.shared;
    for (long round = 0; round < shared.rounds; ++round) {
        Require(scePthreadRwlockWrlock(&shared.rwlock) == 0, "rwlock wrlock");
        ++shared.counter;
        Require(scePthreadRwlockUnlock(&shared.rwlock) == 0, "rwlock unlock");
    }
}

void ContendedRwlockReaders(const char* name, int threads, long benchOps) {
    if (!Selected(name)) return;
    Shared shared;
    shared.rounds = std::max(1L, Count(benchOps) / threads);
    shared.rwlock = CreateRwlock();
    std::vector<Worker> workers;
    for (int index = 0; index < threads; ++index) workers.push_back(Worker{RwlockReaderWorker, &shared, index});
    RunWorkers(name, shared.rounds * threads, workers);
    Release(shared);
}

void ContendedRwlockMixed(const char* name, int threads, long benchOps, unsigned writeEvery) {
    if (!Selected(name)) return;
    Shared shared;
    shared.rounds = std::max(1L, Count(benchOps) / threads);
    shared.writeEvery = writeEvery;
    shared.rwlock = CreateRwlock();
    std::vector<Worker> workers;
    for (int index = 0; index < threads; ++index) workers.push_back(Worker{RwlockMixedWorker, &shared, index});
    RunWorkers(name, shared.rounds * threads, workers);
    Release(shared);
}

void ContendedRwlockWriters(const char* name, int threads, long benchOps) {
    if (!Selected(name)) return;
    Shared shared;
    shared.rounds = std::max(1L, Count(benchOps) / threads);
    shared.rwlock = CreateRwlock();
    std::vector<Worker> workers;
    for (int index = 0; index < threads; ++index) workers.push_back(Worker{RwlockWriterWorker, &shared, index});
    RunWorkers(name, shared.rounds * threads, workers);
    Require(shared.counter == shared.rounds * threads, "a contended rwlock increment was lost");
    Release(shared);
}

void SemaHandoffProducer(Worker& worker) {
    auto& shared = *worker.shared;
    for (long round = 0; round < shared.rounds; ++round) {
        Require(sceKernelSignalSema(shared.first, 1) == 0, "producer signal");
        Require(sceKernelWaitSema(shared.ack, 1, nullptr) == 0, "producer ack");
    }
    shared.stop.store(true);
    Require(sceKernelSignalSema(shared.first, shared.crowd) == 0, "producer release");
}

void SemaBurstProducer(Worker& worker) {
    auto& shared = *worker.shared;
    for (long round = 0; round < shared.rounds; ++round) {
        Require(sceKernelSignalSema(shared.first, shared.crowd) == 0, "producer signal");
        Require(sceKernelWaitSema(shared.ack, shared.crowd, nullptr) == 0, "producer ack");
    }
    shared.stop.store(true);
    Require(sceKernelSignalSema(shared.first, shared.crowd) == 0, "producer release");
}

void SemaCrowdWaiter(Worker& worker) {
    auto& shared = *worker.shared;
    for (;;) {
        Require(sceKernelWaitSema(shared.first, 1, nullptr) == 0, "crowd wait");
        if (shared.stop.load()) return;
        Require(sceKernelSignalSema(shared.ack, 1) == 0, "crowd ack");
    }
}

std::uint64_t RoundBit(long round) {
    return std::uint64_t{1} << (round & 1);
}

void FlagBurstProducer(Worker& worker) {
    auto& shared = *worker.shared;
    for (long round = 0; round < shared.rounds; ++round) {
        Require(sceKernelClearEventFlag(shared.flag, ~RoundBit(round + 1)) == 0, "producer clear");
        Require(sceKernelSetEventFlag(shared.flag, RoundBit(round)) == 0, "producer set");
        Require(sceKernelWaitSema(shared.ack, shared.crowd, nullptr) == 0, "producer ack");
    }
}

void FlagCrowdWaiter(Worker& worker) {
    auto& shared = *worker.shared;
    for (long round = 0; round < shared.rounds; ++round) {
        std::uint64_t result = 0;
        Require(sceKernelWaitEventFlag(shared.flag, RoundBit(round), WaitAnd, &result, nullptr) == 0, "crowd wait");
        Require(sceKernelSignalSema(shared.ack, 1) == 0, "crowd ack");
    }
}

void CondBurstProducer(Worker& worker) {
    auto& shared = *worker.shared;
    for (long round = 0; round < shared.rounds; ++round) {
        Require(scePthreadMutexLock(&shared.mutex) == 0, "producer lock");
        shared.turn = round + 1;
        Require(scePthreadCondBroadcast(&shared.cond) == 0, "producer broadcast");
        Require(scePthreadMutexUnlock(&shared.mutex) == 0, "producer unlock");
        Require(sceKernelWaitSema(shared.ack, shared.crowd, nullptr) == 0, "producer ack");
    }
}

void CondCrowdWaiter(Worker& worker) {
    auto& shared = *worker.shared;
    for (long round = 0; round < shared.rounds; ++round) {
        Require(scePthreadMutexLock(&shared.mutex) == 0, "crowd lock");
        while (shared.turn <= round) Require(scePthreadCondWait(&shared.cond, &shared.mutex) == 0, "crowd wait");
        Require(scePthreadMutexUnlock(&shared.mutex) == 0, "crowd unlock");
        Require(sceKernelSignalSema(shared.ack, 1) == 0, "crowd ack");
    }
}

void FanOut(const char* name, void (*producer)(Worker&), void (*waiter)(Worker&), long benchRounds) {
    if (!Selected(name)) return;
    Shared shared;
    shared.rounds = Count(benchRounds);
    shared.crowd = Crowd;
    shared.first = CreateSema(0, Crowd);
    shared.ack = CreateSema(0, Crowd);
    shared.flag = CreateFlag();
    shared.mutex = CreateMutex();
    shared.cond = CreateCond();
    std::vector<Worker> workers;
    workers.push_back(Worker{producer, &shared, 0});
    for (int index = 0; index < Crowd; ++index) workers.push_back(Worker{waiter, &shared, index + 1});
    RunWorkers(name, shared.rounds, workers);
    Release(shared);
}

template <class TWait>
void TimedWaits(const char* name, long benchWaits, KernelUseconds timeout, TWait wait) {
    if (!Selected(name)) return;
    const long waits = options.bench ? benchWaits * options.scale : std::max(2L, benchWaits / 20);
    std::vector<std::uint64_t> late;
    long early = 0;
    const Meter meter;
    for (long index = 0; index < waits; ++index) {
        const std::uint64_t start = WallNanos();
        wait(timeout);
        const std::uint64_t elapsed = WallNanos() - start;
        const std::uint64_t requested = static_cast<std::uint64_t>(timeout) * 1000ULL;
        Require(elapsed + 1000ULL >= requested, "a timed wait returned early");
        if (elapsed < requested) ++early;
        late.push_back(elapsed > requested ? elapsed - requested : 0);
    }
    std::sort(late.begin(), late.end());
    const auto lateMicros = [&](std::size_t percent) {
        return static_cast<double>(late[late.size() * percent / 100]) / 1000.0;
    };
    char extra[128];
    std::snprintf(extra, sizeof(extra), " late_us_p50=%.1f late_us_p90=%.1f late_us_p99=%.1f early=%ld", lateMicros(50), lateMicros(90), lateMicros(99), early);
    meter.Report(name, waits, extra);
}

void TimedSema(const char* name, long benchWaits, KernelUseconds timeout) {
    KernelSema sema = CreateSema(0, 1);
    TimedWaits(name, benchWaits, timeout, [&](KernelUseconds requested) {
        KernelUseconds remaining = requested;
        Require(sceKernelWaitSema(sema, 1, &remaining) == static_cast<int>(SCE_KERNEL_ERROR_ETIMEDOUT), "timed semaphore wait");
    });
    Require(sceKernelDeleteSema(sema) == 0, "delete semaphore");
}

void TimedAddress(const char* name, long benchWaits, KernelUseconds timeout) {
    std::uint32_t word = 0;
    TimedWaits(name, benchWaits, timeout, [&](KernelUseconds requested) {
        KernelUseconds remaining = requested;
        Require(sceKernelSyncOnAddressWait32(&word, 0, &remaining, nullptr) == static_cast<int>(SCE_KERNEL_ERROR_ETIMEDOUT), "timed address wait");
    });
}

void TimedCond(const char* name, long benchWaits, KernelUseconds timeout) {
    PthreadMutex mutex = CreateMutex();
    PthreadCond cond = CreateCond();
    TimedWaits(name, benchWaits, timeout, [&](KernelUseconds requested) {
        Require(scePthreadMutexLock(&mutex) == 0, "lock");
        Require(scePthreadCondTimedwait(&cond, &mutex, requested) == static_cast<int>(SCE_KERNEL_ERROR_ETIMEDOUT), "timed cond wait");
        Require(scePthreadMutexUnlock(&mutex) == 0, "unlock");
    });
    Require(scePthreadCondDestroy(&cond) == 0, "cond destroy");
    Require(scePthreadMutexDestroy(&mutex) == 0, "mutex destroy");
}

bool Pin(const char* text) {
    const unsigned long long mask = std::strtoull(text, nullptr, 0);
    if (mask == 0) return false;
#ifdef _WIN32
    return SetProcessAffinityMask(GetCurrentProcess(), static_cast<DWORD_PTR>(mask)) != 0;
#elif defined(__linux__)
    cpu_set_t set;
    CPU_ZERO(&set);
    for (int cpu = 0; cpu < 64; ++cpu) {
        if ((mask >> cpu) & 1ULL) CPU_SET(cpu, &set);
    }
    return sched_setaffinity(0, sizeof(set), &set) == 0;
#else
    return false;
#endif
}

}

int main(int argc, char** argv) {
    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument == "--bench") {
            options.bench = true;
        } else if (argument.rfind("--scale=", 0) == 0) {
            options.scale = std::max(1L, std::strtol(argument.c_str() + 8, nullptr, 10));
        } else if (argument.rfind("--filter=", 0) == 0) {
            options.filter = argument.substr(9);
        } else if (argument.rfind("--affinity=", 0) == 0) {
            Require(Pin(argument.c_str() + 11), "cannot pin the process to the requested CPUs");
        } else {
            std::fprintf(stderr, "usage: %s [--bench] [--scale=N] [--filter=TEXT] [--affinity=MASK]\n", argv[0]);
            return 2;
        }
    }
    if (Selected("uncontended.mutex")) UncontendedMutex();
    if (Selected("uncontended.sema")) UncontendedSema();
    if (Selected("uncontended.evf")) UncontendedEventFlag();
    if (Selected("uncontended.cond_signal")) UncontendedCondSignal();
    if (Selected("uncontended.addr_wake")) UncontendedAddressWake();
    if (Selected("uncontended.rwlock_rd")) UncontendedRwlockRd();
    if (Selected("uncontended.rwlock_wr")) UncontendedRwlockWr();
    PingPong("pingpong.sema", Primitive::Sema, 1, 40000);
    PingPong("pingpong.evf", Primitive::Flag, 1, 40000);
    PingPong("pingpong.addr", Primitive::Address, 1, 40000);
    PingPong("pingpong.cond", Primitive::Cond, 1, 40000);
    PingPong("pairs4.sema", Primitive::Sema, 4, 20000);
    PingPong("pairs4.cond", Primitive::Cond, 4, 20000);
    ContendedMutex("contended.mutex4", 4, 400000);
    ContendedMutex("contended.mutex8", 8, 400000);
    ContendedRwlockReaders("contended.rwlock_rd4", 4, 1000000);
    ContendedRwlockReaders("contended.rwlock_rd8", 8, 1600000);
    ContendedRwlockReaders("contended.rwlock_rd12", 12, 1800000);
    ContendedRwlockMixed("contended.rwlock_999", 8, 1600000, 1000);
    ContendedRwlockMixed("contended.rwlock_99", 8, 1600000, 100);
    ContendedRwlockMixed("contended.rwlock_90", 8, 800000, 10);
    ContendedRwlockWriters("contended.rwlock_wr4", 4, 400000);
    ContendedRwlockWriters("contended.rwlock_wr8", 8, 800000);
    FanOut("crowd8.sema_wake_one", SemaHandoffProducer, SemaCrowdWaiter, 20000);
    FanOut("crowd8.sema_wake_all", SemaBurstProducer, SemaCrowdWaiter, 10000);
    FanOut("crowd8.evf_wake_all", FlagBurstProducer, FlagCrowdWaiter, 10000);
    FanOut("crowd8.cond_broadcast", CondBurstProducer, CondCrowdWaiter, 10000);
    TimedSema("timed.sema_0", 200000, 0);
    TimedSema("timed.sema_1ms", 200, 1000);
    TimedSema("timed.sema_10ms", 30, 10000);
    TimedAddress("timed.addr_1ms", 200, 1000);
    TimedCond("timed.cond_1ms", 200, 1000);
    std::printf("guest_kernel_sync_contention: ok\n");
    return 0;
}
