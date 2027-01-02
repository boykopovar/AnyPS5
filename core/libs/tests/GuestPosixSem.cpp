#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Cancel.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#include <thread>

static void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

template<typename TAction>
static bool Faults(const char* name, TAction action) {
    try { action(); } catch (const std::runtime_error& error) {
        const char* message = error.what();
        return std::strncmp(message, name, std::strlen(name)) == 0 && std::strstr(message, "faults on") != nullptr;
    }
    return false;
}

static void CheckRetire() {
    constexpr int rounds = 20000;
    std::atomic<std::uintptr_t*> published{nullptr};
    std::thread poster([&] {
        for (int round = 0; round < rounds; ++round) {
            published.wait(nullptr, std::memory_order_acquire);
            std::uintptr_t* target = published.exchange(nullptr, std::memory_order_acq_rel);
            Require(sem_post_nid_postfix(target) == 0, "post to a semaphore its waiter destroys must succeed");
        }
    });
    for (int round = 0; round < rounds; ++round) {
        std::uintptr_t slot = 0;
        Require(sem_init_nid_postfix(&slot, 0, 0) == 0, "retired semaphore must initialize");
        published.store(&slot, std::memory_order_release);
        published.notify_one();
        for (int spins = 0; sem_trywait_nid_postfix(&slot) != 0; ++spins) {
            if (spins >= 4096) std::this_thread::yield();
        }
        Require(sem_destroy_nid_postfix(&slot) == 0, "semaphore must be destroyable once its count is taken");
    }
    poster.join();
}

static void CheckBlockingRetire() {
    constexpr int rounds = 5000;
    std::atomic<std::uintptr_t*> published{nullptr};
    std::thread poster([&] {
        for (int round = 0; round < rounds; ++round) {
            published.wait(nullptr, std::memory_order_acquire);
            std::uintptr_t* target = published.exchange(nullptr, std::memory_order_acq_rel);
            Require(sem_post_nid_postfix(target) == 0, "post to a blocking semaphore its waiter destroys must succeed");
        }
    });
    for (int round = 0; round < rounds; ++round) {
        std::uintptr_t slot = 0;
        Require(sem_init_nid_postfix(&slot, 0, 0) == 0, "blocking retired semaphore must initialize");
        published.store(&slot, std::memory_order_release);
        published.notify_one();
        Require(sem_wait_nid_postfix(&slot) == 0, "blocking wait on retired semaphore must succeed");
        Require(sem_destroy_nid_postfix(&slot) == 0, "semaphore must be destroyable immediately after blocking wait");
    }
    poster.join();
}

static void CheckMultiThreadContentions() {
    constexpr int ThreadPairs = 4;
    constexpr int OpsPerThread = 10000;
    std::uintptr_t sem = 0;
    Require(sem_init_nid_postfix(&sem, 0, 0) == 0, "contention semaphore must initialize");
    std::atomic<int> ready{0};
    std::thread producers[ThreadPairs];
    std::thread consumers[ThreadPairs];
    for (int t = 0; t < ThreadPairs; ++t) {
        producers[t] = std::thread([&] {
            ready.fetch_add(1, std::memory_order_acq_rel);
            while (ready.load(std::memory_order_acquire) < ThreadPairs * 2) std::this_thread::yield();
            for (int i = 0; i < OpsPerThread; ++i) {
                Require(sem_post_nid_postfix(&sem) == 0, "concurrent sem_post must succeed");
            }
        });
        consumers[t] = std::thread([&] {
            ready.fetch_add(1, std::memory_order_acq_rel);
            while (ready.load(std::memory_order_acquire) < ThreadPairs * 2) std::this_thread::yield();
            for (int i = 0; i < OpsPerThread; ++i) {
                Require(sem_wait_nid_postfix(&sem) == 0, "concurrent sem_wait must succeed");
            }
        });
    }
    for (auto& producer : producers) producer.join();
    for (auto& consumer : consumers) consumer.join();
    int value = -1;
    Require(sem_getvalue_nid_postfix(&sem, &value) == 0 && value == 0, "balanced contention semaphore count must end at zero");
    *__error_nid_postfix() = 0;
    Require(sem_trywait_nid_postfix(&sem) == -1 && *__error_nid_postfix() == 35, "drained contention semaphore must report EAGAIN");
    Require(sem_destroy_nid_postfix(&sem) == 0, "contention semaphore destroy must succeed");
}

static KernelTimespec RealtimeAfter(std::int64_t nanoseconds) {
    KernelTimespec now{};
    Require(sceKernelClockGettime(0, &now) == 0, "realtime clock must be readable");
    const auto total = now.tv_nsec + nanoseconds;
    return KernelTimespec{now.tv_sec + total / 1000000000, total % 1000000000};
}

static void CheckFutureDeadline() {
    std::uintptr_t sem = 0;
    int value = -1;
    Require(sem_init_nid_postfix(&sem, 0, 0) == 0, "deadline semaphore must initialize");
    const auto soon = RealtimeAfter(50000000);
    const auto start = std::chrono::steady_clock::now();
    *__error_nid_postfix() = 0;
    Require(sem_timedwait_nid_postfix(&sem, &soon) == -1 && *__error_nid_postfix() == 60, "future deadline must expire with ETIMEDOUT");
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(40), "future deadline expired early");
    Require(sem_getvalue_nid_postfix(&sem, &value) == 0 && value == 0, "expired deadline must preserve the count");

    int waitResult = -2;
    const auto later = RealtimeAfter(5000000000);
    std::thread waiter([&] { waitResult = sem_timedwait_nid_postfix(&sem, &later); });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const auto posted = std::chrono::steady_clock::now();
    Require(sem_post_nid_postfix(&sem) == 0, "post must release a timed waiter");
    waiter.join();
    Require(waitResult == 0, "timed waiter must succeed after a post before its deadline");
    Require(std::chrono::steady_clock::now() - posted < std::chrono::seconds(4), "timed waiter waited for its deadline");
    Require(sem_getvalue_nid_postfix(&sem, &value) == 0 && value == 0, "timed waiter must consume the posted count");
    Require(sem_destroy_nid_postfix(&sem) == 0, "deadline semaphore destroy must succeed");
}

static void CheckRelativeTimeout() {
    std::uintptr_t sem = 0;
    int value = -1;
    Require(sem_init_nid_postfix(&sem, 0, 2) == 0, "relative-timeout semaphore must initialize");
    Require(sem_reltimedwait_np_nid_postfix(&sem, 50000) == 0, "relative wait on an available semaphore must succeed");
    Require(sem_getvalue_nid_postfix(&sem, &value) == 0 && value == 1, "relative wait must decrement");
    Require(sem_wait_nid_postfix(&sem) == 0, "wait on an available semaphore must succeed");
    Require(sem_getvalue_nid_postfix(&sem, &value) == 0 && value == 0, "wait must decrement");

    const auto start = std::chrono::steady_clock::now();
    *__error_nid_postfix() = 0;
    Require(sem_reltimedwait_np_nid_postfix(&sem, 50000) == -1 && *__error_nid_postfix() == 60, "relative timeout must expire with ETIMEDOUT");
    Require(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(40), "relative timeout expired early");
    Require(sem_getvalue_nid_postfix(&sem, &value) == 0 && value == 0, "expired relative timeout must preserve the count");

    int waitResult = -2;
    std::thread waiter([&] { waitResult = sem_reltimedwait_np_nid_postfix(&sem, 5000000); });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    const auto posted = std::chrono::steady_clock::now();
    Require(sem_post_nid_postfix(&sem) == 0, "post must release a relative-timeout waiter");
    waiter.join();
    Require(waitResult == 0, "relative-timeout waiter must succeed after a post before its timeout");
    Require(std::chrono::steady_clock::now() - posted < std::chrono::seconds(4), "relative-timeout waiter waited for its timeout");
    Require(sem_getvalue_nid_postfix(&sem, &value) == 0 && value == 0, "relative-timeout waiter must consume the posted count");
    Require(sem_destroy_nid_postfix(&sem) == 0, "relative-timeout semaphore destroy must succeed");
}

int main(int argc, char** argv) {
    constexpr unsigned int maximum = 0x7fffffffu;
    std::uintptr_t sem = 0;
    int value = -1;
    if (argc > 1 && std::strcmp(argv[1], "init") == 0) {
        for (const unsigned int initial : {maximum + 1, 0xffffffffu}) {
            sem = 0x1234;
            *__error_nid_postfix() = 0;
            const int result = sem_init_nid_postfix(&sem, 0, initial);
            std::fprintf(stderr, "sem_init(%u): result=%d errno=%d\n", initial, result, *__error_nid_postfix());
            Require(result == -1 && *__error_nid_postfix() == 22, "initial count above maximum must fail with EINVAL");
            Require(sem == 0x1234, "failed initialization changed semaphore storage");
        }
        return 0;
    }
    *__error_nid_postfix() = 0;
    Require(sem_post_nid_postfix(nullptr) == -1 && *__error_nid_postfix() == 22, "null semaphore pointer in sem_post must fail with EINVAL");
    Require(sem_init_nid_postfix(&sem, 0, maximum) == 0, "maximum count must initialize");
    Require(sem_getvalue_nid_postfix(&sem, &value) == 0 && value == static_cast<int>(maximum), "maximum count must be readable");
    *__error_nid_postfix() = 0;
    const int result = sem_post_nid_postfix(&sem);
    std::fprintf(stderr, "sem_post(maximum): result=%d errno=%d\n", result, *__error_nid_postfix());
    Require(result == -1 && *__error_nid_postfix() == 84, "post at maximum must fail with guest EOVERFLOW");
    Require(sem_getvalue_nid_postfix(&sem, &value) == 0 && value == static_cast<int>(maximum), "overflow changed count");
    Require(sem_trywait_nid_postfix(&sem) == 0, "wait at maximum must succeed");
    Require(sem_getvalue_nid_postfix(&sem, &value) == 0 && value == static_cast<int>(maximum - 1), "wait must decrement");
    Require(sem_post_nid_postfix(&sem) == 0, "post below maximum must succeed");
    Require(sem_getvalue_nid_postfix(&sem, &value) == 0 && value == static_cast<int>(maximum), "post must reach maximum");
    Require(sem_post_nid_postfix(&sem) == -1 && *__error_nid_postfix() == 84, "repeated overflow must fail");
    Require(sem_getvalue_nid_postfix(&sem, &value) == 0 && value == static_cast<int>(maximum), "repeated overflow changed count");
    Require(sem_destroy_nid_postfix(&sem) == 0, "destroy must succeed");
    Require(sem_init_nid_postfix(&sem, 0, 0) == 0, "zero count must initialize");
    *__error_nid_postfix() = 0;
    Require(sem_trywait_nid_postfix(nullptr) == -1 && *__error_nid_postfix() == 22, "null semaphore pointer must report EINVAL");
    std::uintptr_t invalidSem = 0;
    *__error_nid_postfix() = 0;
    Require(sem_trywait_nid_postfix(&invalidSem) == -1 && *__error_nid_postfix() == 22, "uninitialized semaphore descriptor must report EINVAL");
    Require(sem_wait_nid_postfix(nullptr) == -1 && *__error_nid_postfix() == 22, "null semaphore pointer must report EINVAL");
    *__error_nid_postfix() = 0;
    Require(sem_wait_nid_postfix(&invalidSem) == -1 && *__error_nid_postfix() == 22, "uninitialized semaphore descriptor must report EINVAL");
    Require(sem_trywait_nid_postfix(&sem) == -1 && *__error_nid_postfix() == 35, "empty semaphore must report EAGAIN");
    Require(sem_post_nid_postfix(&sem) == 0, "normal post must succeed");
    Require(sem_getvalue_nid_postfix(&sem, &value) == 0 && value == 1, "normal post must increment");
    Require(sem_trywait_nid_postfix(&sem) == 0, "normal wait must succeed");
    Require(sem_getvalue_nid_postfix(&sem, &value) == 0 && value == 0, "normal wait must decrement");
    Require(sem_destroy_nid_postfix(&sem) == 0, "normal destroy must succeed");

    KernelTimespec invalidTimeout{0, 1000000000};
    Require(sem_init_nid_postfix(&sem, 0, 1) == 0, "available semaphore must initialize");
    Require(sem_timedwait_nid_postfix(&sem, nullptr) == 0, "available semaphore must ignore null timeout");
    Require(sem_getvalue_nid_postfix(&sem, &value) == 0 && value == 0, "null-timeout wait must consume the available count");
    Require(sem_destroy_nid_postfix(&sem) == 0, "null-timeout semaphore destroy must succeed");

    Require(sem_init_nid_postfix(&sem, 0, 1) == 0, "invalid-timeout semaphore must initialize");
    Require(sem_timedwait_nid_postfix(&sem, &invalidTimeout) == 0, "available semaphore must ignore invalid timeout");
    Require(sem_getvalue_nid_postfix(&sem, &value) == 0 && value == 0, "invalid-timeout wait must consume the available count");
    Require(sem_destroy_nid_postfix(&sem) == 0, "invalid-timeout semaphore destroy must succeed");

    Require(sem_init_nid_postfix(&sem, 0, 0) == 0, "blocked semaphore must initialize");
    std::atomic<bool> entered = false;
    std::atomic<bool> completed = false;
    int waitResult = -2;
    std::thread waiter([&] {
        entered.store(true, std::memory_order_release);
        waitResult = sem_timedwait_nid_postfix(&sem, nullptr);
        completed.store(true, std::memory_order_release);
    });
    while (!entered.load(std::memory_order_acquire)) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    Require(!completed.load(std::memory_order_acquire), "blocked null-timeout wait must remain blocked");
    Require(sem_post_nid_postfix(&sem) == 0, "post must release a null-timeout waiter");
    waiter.join();
    Require(waitResult == 0, "null-timeout waiter must succeed after a post");
    Require(sem_getvalue_nid_postfix(&sem, &value) == 0 && value == 0, "null-timeout waiter must consume the posted count");

    Require(sem_init_nid_postfix(&sem, 0, 0) == 0, "invalid-timeout blocked semaphore must initialize");
    *__error_nid_postfix() = 0;
    Require(sem_timedwait_nid_postfix(&sem, &invalidTimeout) == -1 && *__error_nid_postfix() == 22, "blocked invalid-timeout wait must report EINVAL");
    KernelTimespec expiredTimeout{0, 0};
    *__error_nid_postfix() = 0;
    Require(sem_timedwait_nid_postfix(&sem, &expiredTimeout) == -1 && *__error_nid_postfix() == 60, "blocked expired-timeout wait must report ETIMEDOUT");
    Require(sem_getvalue_nid_postfix(&sem, &value) == 0 && value == 0, "failed timed waits must preserve the count");
    Require(sem_destroy_nid_postfix(&sem) == 0, "blocked semaphore destroy must succeed");
    CheckFutureDeadline();
    CheckRelativeTimeout();
    CheckRetire();
    CheckBlockingRetire();
    CheckMultiThreadContentions();
    {
        struct CancelWaitArg {
            std::uintptr_t* sem;
            bool timed;
            std::atomic<bool> started{false};
            std::atomic<bool> acquired{false};
        };
        const auto waitEntry = +[](void* raw) -> void* APS5_VABI {
            auto& arg = *static_cast<CancelWaitArg*>(raw);
            arg.started.store(true, std::memory_order_release);
            const int rc = arg.timed
                ? sem_reltimedwait_np_nid_postfix(arg.sem, 10000000)
                : sem_wait_nid_postfix(arg.sem);
            Require(rc == 0, "uncanceled semaphore waiter must acquire");
            arg.acquired.store(true, std::memory_order_release);
            return raw;
        };
        for (const bool timed : {false, true}) {
            std::uintptr_t cancelSem = 0;
            Require(sem_init_nid_postfix(&cancelSem, 0, 0) == 0, "cancel test semaphore must initialize");
            CancelWaitArg waiter{&cancelSem, timed};
            Pthread thread = nullptr;
            Require(scePthreadCreate(&thread, nullptr, waitEntry, &waiter, nullptr) == 0, "create canceled waiter");
            while (!waiter.started.load(std::memory_order_acquire)) std::this_thread::yield();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            Require(scePthreadCancel(thread) == 0, "cancel blocked waiter");
            void* joined = nullptr;
            Require(scePthreadJoin(thread, &joined) == 0 && joined == GUEST_CANCELED, "blocked waiter must exit canceled");
            Require(!waiter.acquired.load(std::memory_order_acquire), "canceled waiter must not claim a token");
            int val = -1;
            Require(sem_getvalue_nid_postfix(&cancelSem, &val) == 0 && val == 0, "canceled wait must leave count zero");
            Require(sem_post_nid_postfix(&cancelSem) == 0, "post after canceled waiter must succeed");
            Require(sem_trywait_nid_postfix(&cancelSem) == 0, "trywait after canceled waiter must consume token");
            Require(sem_destroy_nid_postfix(&cancelSem) == 0, "destroy after canceled waiter must succeed");
        }
        for (int round = 0; round < 2000; ++round) {
            std::uintptr_t raceSem = 0;
            Require(sem_init_nid_postfix(&raceSem, 0, 0) == 0, "cancel-destroy race semaphore must initialize");
            CancelWaitArg first{&raceSem, (round & 1) != 0};
            CancelWaitArg second{&raceSem, (round & 1) != 0};
            Pthread t1 = nullptr;
            Pthread t2 = nullptr;
            Require(scePthreadCreate(&t1, nullptr, waitEntry, &first, nullptr) == 0, "create first race waiter");
            Require(scePthreadCreate(&t2, nullptr, waitEntry, &second, nullptr) == 0, "create second race waiter");
            while (!first.started.load(std::memory_order_acquire) || !second.started.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            std::atomic<int> go{0};
            std::thread poster([&] {
                go.store(1, std::memory_order_release);
                while (go.load(std::memory_order_acquire) != 2) {}
                Require(sem_post_nid_postfix(&raceSem) == 0, "post to race semaphore");
            });
            while (go.load(std::memory_order_acquire) != 1) std::this_thread::yield();
            const auto parkUntil = std::chrono::steady_clock::now() + std::chrono::microseconds(100);
            while (std::chrono::steady_clock::now() < parkUntil) std::this_thread::yield();
            go.store(2, std::memory_order_release);
            const auto until = std::chrono::steady_clock::now() + std::chrono::nanoseconds((round % 200) * 250);
            while (std::chrono::steady_clock::now() < until) {}
            Require(scePthreadCancel(t1) == 0, "cancel first race waiter");
            poster.join();
            void* j1 = nullptr;
            Require(scePthreadJoin(t1, &j1) == 0 && (j1 == GUEST_CANCELED || j1 == &first), "join first race waiter");
            if (j1 == &first) {
                Require(sem_post_nid_postfix(&raceSem) == 0, "post for surviving waiter after first acquired");
            }
            const auto waitStart = std::chrono::steady_clock::now();
            const auto spinUntil = waitStart + std::chrono::milliseconds(5);
            const auto deadline = waitStart + std::chrono::milliseconds(300);
            while (!second.acquired.load(std::memory_order_acquire)) {
                const auto now = std::chrono::steady_clock::now();
                if (now >= deadline) break;
                if (now < spinUntil) std::this_thread::yield();
                else std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            Require(second.acquired.load(std::memory_order_acquire), "surviving race waiter lost wakeup after canceled waiter");
            void* j2 = nullptr;
            Require(scePthreadJoin(t2, &j2) == 0 && j2 == &second, "join surviving race waiter");
            Require(sem_destroy_nid_postfix(&raceSem) == 0, "destroy after both waiters finish");
        }
    }

    Require(sem_init_nid_postfix(&sem, 0, 1) == 0, "renamed semaphore must initialize");
    Require(sem_setname_nid_postfix(&sem, "semaphore") == 0, "first setname must succeed");
    *__error_nid_postfix() = 0;
    Require(sem_setname_nid_postfix(&sem, "other") == -1 && *__error_nid_postfix() == 35, "second setname must report EAGAIN");
    *__error_nid_postfix() = 0;
    Require(sem_setname_nid_postfix(&sem, "") == -1 && *__error_nid_postfix() == 35, "second setname with an empty name must report EAGAIN");
    Require(sem_getvalue_nid_postfix(&sem, &value) == 0 && value == 1, "setname must preserve the count");
    Require(Faults("sem_setname_nid_postfix", [] { sem_setname_nid_postfix(nullptr, "semaphore"); }), "null semaphore must fault");
    Require(sem_trywait_nid_postfix(&sem) == 0, "renamed semaphore must stay usable");
    Require(sem_destroy_nid_postfix(&sem) == 0, "renamed semaphore destroy must succeed");
    *__error_nid_postfix() = 0;
    Require(sem_setname_nid_postfix(&sem, "semaphore") == -1 && *__error_nid_postfix() == 35, "destroyed semaphore must report EAGAIN like a zeroed one");
    Require(sem_init_nid_postfix(&sem, 0, 0) == 0, "reinitialized semaphore must initialize");
    Require(sem_setname_nid_postfix(&sem, "again") == 0, "a reinitialized semaphore can be named again");
    *__error_nid_postfix() = 0;
    Require(sem_getvalue_nid_postfix(&sem, nullptr) == -1 && *__error_nid_postfix() == 22, "getvalue with null value pointer must return EINVAL");
    Require(sem_destroy_nid_postfix(&sem) == 0, "reinitialized semaphore destroy must succeed");
    Require(sem_init_nid_postfix(&sem, 0, 0) == 0, "fresh semaphore must initialize");
    *__error_nid_postfix() = 0;
    Require(sem_setname_nid_postfix(&sem, nullptr) == -1 && *__error_nid_postfix() == 22, "null name must report EINVAL");
    *__error_nid_postfix() = 0;
    Require(sem_setname_nid_postfix(&sem, reinterpret_cast<const char*>(0x10)) == -1 && *__error_nid_postfix() == 22, "unreadable name must report EINVAL");
    *__error_nid_postfix() = 0;
    Require(sem_setname_nid_postfix(&sem, "01234567890123456789012345678901") == -1 && *__error_nid_postfix() == 63, "name of 32 characters must report ENAMETOOLONG");
    Require(sem_setname_nid_postfix(&sem, "0123456789012345678901234567890") == 0, "name of 31 characters must be accepted");
    Require(sem_destroy_nid_postfix(&sem) == 0, "named semaphore destroy must succeed");
    *__error_nid_postfix() = 0;
    Require(sem_getvalue_nid_postfix(nullptr, &value) == -1 && *__error_nid_postfix() == 22, "getvalue with null semaphore pointer must return EINVAL");
    *__error_nid_postfix() = 0;
    Require(sem_getvalue_nid_postfix(&invalidSem, &value) == -1 && *__error_nid_postfix() == 22, "getvalue with invalid semaphore descriptor must return EINVAL");
}
