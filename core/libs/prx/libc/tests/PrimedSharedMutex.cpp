#include "prx/libc/include/PrimedSharedMutex.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <shared_mutex>
#include <stdexcept>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void TryLocks() {
    PrimedSharedMutex mutex;
    const auto elsewhere = [&](auto&& body) {
        bool result = false;
        std::thread([&] { result = body(); }).join();
        return result;
    };
    const auto exclusive = [&] {
        std::unique_lock lock(mutex, std::try_to_lock);
        return lock.owns_lock();
    };
    const auto shared = [&] {
        std::shared_lock lock(mutex, std::try_to_lock);
        return lock.owns_lock();
    };
    {
        std::shared_lock held(mutex);
        Require(elsewhere(shared), "a shared lock keeps another reader out");
        Require(!elsewhere(exclusive), "a shared lock lets a writer in");
    }
    {
        std::unique_lock held(mutex);
        Require(!elsewhere(shared), "an exclusive lock lets a reader in");
        Require(!elsewhere(exclusive), "an exclusive lock lets another writer in");
    }
    Require(elsewhere(exclusive) && elsewhere(shared), "a released lock is still held");
}

void WritersExclude() {
    static PrimedSharedMutex mutex;
    std::size_t first = 0;
    std::size_t second = 0;
    std::atomic<bool> torn{false};
    std::vector<std::thread> threads;
    for (int index = 0; index < 4; ++index) {
        threads.emplace_back([&] {
            for (int round = 0; round < 20000; ++round) {
                std::unique_lock lock(mutex);
                ++first;
                ++second;
            }
        });
        threads.emplace_back([&] {
            for (int round = 0; round < 20000; ++round) {
                std::shared_lock lock(mutex);
                if (first != second) torn.store(true);
            }
        });
    }
    for (auto& thread : threads) thread.join();
    Require(!torn.load(), "a reader saw a writer's half-finished change");
    Require(first == 80000 && second == 80000, "writers lost changes to each other");
}

#ifdef _WIN32

void PreemptedHolderRuns() {
    static PrimedSharedMutex jobs;
    static PrimedSharedMutex other;
    DWORD_PTR process = 0;
    DWORD_PTR system = 0;
    Require(GetProcessAffinityMask(GetCurrentProcess(), &process, &system) != 0 && process != 0, "the process affinity is unknown");
    const auto one = process & (~process + 1);
    std::atomic<bool> stop{false};
    std::thread holder([&] {
        SetThreadAffinityMask(GetCurrentThread(), one);
        while (!stop.load()) {
            other.lock_shared();
            other.unlock_shared();
        }
    });
    double busy = 0.0;
    double elapsed = 0.0;
    std::thread job([&] {
        SetThreadAffinityMask(GetCurrentThread(), one);
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        const auto begin = std::chrono::steady_clock::now();
        for (int round = 0; round < 100; ++round) {
            jobs.lock_shared();
            jobs.unlock_shared();
            Sleep(1);
        }
        elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
        FILETIME created{};
        FILETIME exited{};
        FILETIME kernel{};
        FILETIME user{};
        GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user);
        const auto seconds = [](const FILETIME& time) { return static_cast<double>((static_cast<unsigned long long>(time.dwHighDateTime) << 32u) | time.dwLowDateTime) * 1e-7; };
        busy = seconds(kernel) + seconds(user);
    });
    job.join();
    stop.store(true);
    holder.join();
    std::printf("a job thread of higher priority ran %.3f s of %.3f s\n", busy, elapsed);
    Require(busy < elapsed * 0.25, "a thread of higher priority spins while the preempted holder of another lock cannot run");
}

#endif

}

int main() {
    try {
        TryLocks();
        WritersExclude();
#ifdef _WIN32
        PreemptedHolderRuns();
#endif
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return 0;
}
