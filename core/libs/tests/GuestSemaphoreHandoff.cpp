#include "prx/libkernel/Semaphore/include/Semaphore.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <thread>

static constexpr int SCE_OK = 0;
static constexpr std::uint32_t SemaFifo = 1;
static constexpr std::uint32_t SemaPriority = 2;

static void Require(bool value) { if (!value) std::abort(); }

struct Waiter {
    KernelSema sem = nullptr;
    int result = -1;
};

static void* APS5_VABI Wait(void* arg) {
    auto& waiter = *static_cast<Waiter*>(arg);
    KernelUseconds timeout = 1000000;
    waiter.result = sceKernelWaitSema(waiter.sem, 1, &timeout);
    return nullptr;
}

static std::atomic<int> released{0};
static std::mutex releaseMutex;

static int QueuedCount(KernelSema sem) {
    const auto object = KernelSemaObjectForTests_nid_no_patch(sem);
    Require(object != nullptr);
    std::lock_guard<std::mutex> lock(object->mutex);
    return static_cast<int>(object->queue.size());
}

struct QueuedWaiter {
    KernelSema sem = nullptr;
    int need = 1;
    int priority = 0;
    int result = -1;
    std::atomic<int> order{0};
    KernelUseconds timeout = 5000000;
    bool timed = true;
};

static void* APS5_VABI WaitInQueue(void* arg) {
    auto& waiter = *static_cast<QueuedWaiter*>(arg);
    if (waiter.priority != 0) Require(scePthreadSetprio(scePthreadSelf(), waiter.priority) == SCE_OK);
    KernelUseconds timeout = waiter.timeout;
    waiter.result = sceKernelWaitSema(waiter.sem, waiter.need, waiter.timed ? &timeout : nullptr);
    std::lock_guard lock(releaseMutex);
    const int order = released.load() + 1;
    waiter.order = order;
    released.store(order);
    return nullptr;
}

static void WaitForQueue(KernelSema sem, int count) {
    for (int i = 0; i < 5000 && QueuedCount(sem) != count; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(QueuedCount(sem) == count);
}

static void WaitForReleased(int count) {
    for (int i = 0; i < 5000 && released.load() < count; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(released.load() == count);
}

static Pthread StartQueued(QueuedWaiter& waiter, int queued) {
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, WaitInQueue, &waiter, nullptr) == SCE_OK);
    WaitForQueue(waiter.sem, queued);
    return thread;
}

static void CheckStopsAtALargerNeed(std::uint32_t attr) {
    released = 0;
    KernelSema sem = nullptr;
    Require(sceKernelCreateSema(&sem, "handoff-head", attr, 0, 4, nullptr) == SCE_OK);
    QueuedWaiter large{sem, 2};
    QueuedWaiter small{sem, 1};
    const Pthread largeThread = StartQueued(large, 1);
    const Pthread smallThread = StartQueued(small, 2);
    Require(sceKernelSignalSema(sem, 1) == SCE_OK);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    Require(released.load() == 0 && QueuedCount(sem) == 2);
    Require(sceKernelPollSema(sem, 1) == SCE_OK && sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);
    Require(sceKernelSignalSema(sem, 2) == SCE_OK);
    WaitForReleased(1);
    Require(large.order == 1 && large.result == SCE_OK && small.order == 0);
    Require(QueuedCount(sem) == 1);
    Require(sceKernelSignalSema(sem, 1) == SCE_OK);
    WaitForReleased(2);
    Require(small.order == 2 && small.result == SCE_OK);
    Require(scePthreadJoin(largeThread, nullptr) == SCE_OK && scePthreadJoin(smallThread, nullptr) == SCE_OK);
    Require(sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);
    Require(sceKernelDeleteSema(sem) == SCE_OK);
}

static void CheckTimedOutHeadStaysBlocking(std::uint32_t attr) {
    released = 0;
    KernelSema sem = nullptr;
    Require(sceKernelCreateSema(&sem, "handoff-timed-out", attr, 0, 4, nullptr) == SCE_OK);
    QueuedWaiter head{sem, 3};
    head.timeout = 400000;
    QueuedWaiter next{sem, 1};
    next.timeout = 1000000;
    const Pthread headThread = StartQueued(head, 1);
    const Pthread nextThread = StartQueued(next, 2);
    Require(sceKernelSignalSema(sem, 1) == SCE_OK);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    Require(released.load() == 0 && QueuedCount(sem) == 2);
    WaitForReleased(1);
    Require(head.order == 1 && head.result == SCE_KERNEL_ERROR_ETIMEDOUT && QueuedCount(sem) == 1);
    WaitForReleased(2);
    Require(next.order == 2 && next.result == SCE_KERNEL_ERROR_ETIMEDOUT);
    Require(scePthreadJoin(headThread, nullptr) == SCE_OK && scePthreadJoin(nextThread, nullptr) == SCE_OK);
    Require(sceKernelPollSema(sem, 1) == SCE_OK && sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);
    Require(sceKernelDeleteSema(sem) == SCE_OK);
}

static void CheckDeletedRefusesFreeTokens() {
    KernelSema sem = nullptr;
    Require(sceKernelCreateSema(&sem, "handoff-deleted", SemaFifo, 2, 2, nullptr) == SCE_OK);
    const auto object = KernelSemaObjectForTests_nid_no_patch(sem);
    Require(object != nullptr);
    {
        std::lock_guard<std::mutex> lock(object->mutex);
        object->deleted = true;
    }
    Require(sceKernelWaitSema(sem, 1, nullptr) == SCE_KERNEL_ERROR_EACCES);
    {
        std::lock_guard<std::mutex> lock(object->mutex);
        Require(object->tokenCount == 2);
        object->deleted = false;
    }
    Require(sceKernelDeleteSema(sem) == SCE_OK);
}

static void CheckServesInOrder(std::uint32_t attr, int firstPriority, int secondPriority, bool firstServedFirst) {
    released = 0;
    KernelSema sem = nullptr;
    Require(sceKernelCreateSema(&sem, "handoff-order", attr, 0, 2, nullptr) == SCE_OK);
    QueuedWaiter first{sem, 1, firstPriority};
    QueuedWaiter second{sem, 1, secondPriority};
    const Pthread firstThread = StartQueued(first, 1);
    const Pthread secondThread = StartQueued(second, 2);
    Require(sceKernelSignalSema(sem, 1) == SCE_OK);
    WaitForReleased(1);
    Require((firstServedFirst ? first.order : second.order) == 1);
    Require(QueuedCount(sem) == 1);
    Require(sceKernelSignalSema(sem, 1) == SCE_OK);
    WaitForReleased(2);
    Require(first.result == SCE_OK && second.result == SCE_OK);
    Require(scePthreadJoin(firstThread, nullptr) == SCE_OK && scePthreadJoin(secondThread, nullptr) == SCE_OK);
    Require(sceKernelDeleteSema(sem) == SCE_OK);
}

static void CheckServesManyInOrder(std::uint32_t attr) {
    released = 0;
    KernelSema sem = nullptr;
    Require(sceKernelCreateSema(&sem, "handoff-many", attr, 0, 4, nullptr) == SCE_OK);
    constexpr int Count = 4;
    const int priorities[Count] = {700, 256, 767, 400};
    const int expected[Count] = {3, 1, 4, 2};
    QueuedWaiter waiters[Count];
    Pthread threads[Count];
    for (int index = 0; index < Count; ++index) {
        waiters[index].sem = sem;
        waiters[index].priority = priorities[index];
        threads[index] = StartQueued(waiters[index], index + 1);
    }
    for (int round = 1; round <= Count; ++round) {
        Require(sceKernelSignalSema(sem, 1) == SCE_OK);
        WaitForReleased(round);
        Require(QueuedCount(sem) == Count - round);
    }
    for (int index = 0; index < Count; ++index) {
        Require(scePthreadJoin(threads[index], nullptr) == SCE_OK && waiters[index].result == SCE_OK);
        Require(waiters[index].order == (attr == SemaPriority ? expected[index] : index + 1));
    }
    Require(sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);
    Require(sceKernelDeleteSema(sem) == SCE_OK);
}

static void CheckSignalReleasesWhatFits(std::uint32_t attr) {
    released = 0;
    KernelSema sem = nullptr;
    Require(sceKernelCreateSema(&sem, "handoff-fits", attr, 0, 8, nullptr) == SCE_OK);
    constexpr int Count = 5;
    const int needs[Count] = {1, 2, 1, 1, 3};
    QueuedWaiter waiters[Count];
    Pthread threads[Count];
    for (int index = 0; index < Count; ++index) {
        waiters[index].sem = sem;
        waiters[index].need = needs[index];
        threads[index] = StartQueued(waiters[index], index + 1);
    }
    Require(sceKernelSignalSema(sem, 3) == SCE_OK);
    WaitForReleased(2);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    Require(released.load() == 2 && QueuedCount(sem) == 3);
    Require(waiters[0].order != 0 && waiters[1].order != 0 && waiters[2].order == 0);
    Require(sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);
    Require(sceKernelSignalSema(sem, 4) == SCE_OK);
    WaitForReleased(4);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    Require(released.load() == 4 && QueuedCount(sem) == 1 && waiters[4].order == 0);
    Require(sceKernelPollSema(sem, 2) == SCE_OK && sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);
    Require(sceKernelSignalSema(sem, 5) == SCE_OK);
    WaitForReleased(5);
    for (int index = 0; index < Count; ++index) Require(scePthreadJoin(threads[index], nullptr) == SCE_OK && waiters[index].result == SCE_OK);
    Require(sceKernelPollSema(sem, 2) == SCE_OK && sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);
    Require(sceKernelDeleteSema(sem) == SCE_OK);
}

static void CheckSignalRacingTimeoutKeepsToken() {
    KernelSema sem = nullptr;
    Require(sceKernelCreateSema(&sem, "handoff-race", SemaFifo, 0, 1, nullptr) == SCE_OK);
    int taken = 0;
    int kept = 0;
    for (int round = 0; round < 200; ++round) {
        released = 0;
        QueuedWaiter waiter{sem};
        waiter.timeout = 2000;
        Pthread thread = nullptr;
        Require(scePthreadCreate(&thread, nullptr, WaitInQueue, &waiter, nullptr) == SCE_OK);
        while (QueuedCount(sem) == 0 && released.load() == 0) std::this_thread::yield();
        const auto offset = std::chrono::steady_clock::now() + std::chrono::microseconds(1000 + round % 21 * 100);
        while (std::chrono::steady_clock::now() < offset) {}
        Require(sceKernelSignalSema(sem, 1) == SCE_OK);
        Require(scePthreadJoin(thread, nullptr) == SCE_OK);
        Require(waiter.result == SCE_OK || waiter.result == SCE_KERNEL_ERROR_ETIMEDOUT);
        const bool left = sceKernelPollSema(sem, 1) == SCE_OK;
        Require((waiter.result == SCE_OK) != left);
        Require(sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY && QueuedCount(sem) == 0);
        (left ? kept : taken) += 1;
    }
    Require(taken + kept == 200);
    Require(sceKernelDeleteSema(sem) == SCE_OK);
}

struct Contender {
    KernelSema sem = nullptr;
    std::atomic<bool>* stop = nullptr;
    std::atomic<int>* running = nullptr;
    std::uint64_t seed = 0;
    long acquired = 0;
};

static void* APS5_VABI Contend(void* arg) {
    auto& contender = *static_cast<Contender*>(arg);
    while (!contender.stop->load()) {
        contender.seed ^= contender.seed << 13;
        contender.seed ^= contender.seed >> 7;
        contender.seed ^= contender.seed << 17;
        const auto requested = static_cast<KernelUseconds>(contender.seed % 400);
        KernelUseconds timeout = requested;
        const int result = sceKernelWaitSema(contender.sem, 1, requested == 0 ? nullptr : &timeout);
        Require(result == SCE_OK || (requested != 0 && result == SCE_KERNEL_ERROR_ETIMEDOUT));
        if (result == SCE_OK) ++contender.acquired;
    }
    contender.running->fetch_sub(1);
    return nullptr;
}

static void CheckTokensSurviveRacingWaiters() {
    KernelSema sem = nullptr;
    Require(sceKernelCreateSema(&sem, "handoff-tokens", SemaFifo, 0, 1000000, nullptr) == SCE_OK);
    constexpr int Count = 6;
    std::atomic<bool> stop{false};
    std::atomic<int> running{Count};
    Contender contenders[Count];
    Pthread threads[Count];
    for (int index = 0; index < Count; ++index) {
        contenders[index] = Contender{sem, &stop, &running, 0x9e3779b97f4a7c15ULL + static_cast<std::uint64_t>(index)};
        Require(scePthreadCreate(&threads[index], nullptr, Contend, &contenders[index], nullptr) == SCE_OK);
    }
    long signaled = 0;
    for (; signaled < 20000; ++signaled) {
        Require(sceKernelSignalSema(sem, 1) == SCE_OK);
        if (signaled % 64 == 0) std::this_thread::yield();
    }
    stop.store(true);
    while (running.load() != 0) {
        Require(sceKernelSignalSema(sem, 1) == SCE_OK);
        ++signaled;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    long acquired = 0;
    for (int index = 0; index < Count; ++index) {
        Require(scePthreadJoin(threads[index], nullptr) == SCE_OK);
        acquired += contenders[index].acquired;
    }
    long remaining = 0;
    while (sceKernelPollSema(sem, 1) == SCE_OK) ++remaining;
    Require(acquired + remaining == signaled);
    Require(QueuedCount(sem) == 0);
    Require(sceKernelDeleteSema(sem) == SCE_OK);
}

static void CheckReleasedWaiterSurvivesCancelAndDelete() {
    for (int round = 0; round < 20; ++round) {
        for (const bool deleting : {false, true}) {
            released = 0;
            KernelSema sem = nullptr;
            Require(sceKernelCreateSema(&sem, "handoff-release-first", SemaFifo, 0, 2, nullptr) == SCE_OK);
            QueuedWaiter first{sem};
            QueuedWaiter second{sem};
            first.timed = second.timed = round % 2 != 0;
            const Pthread firstThread = StartQueued(first, 1);
            const Pthread secondThread = StartQueued(second, 2);
            Require(sceKernelSignalSema(sem, 1) == SCE_OK);
            if (deleting) {
                Require(sceKernelDeleteSema(sem) == SCE_OK);
            } else {
                int waiting = -1;
                Require(sceKernelCancelSema(sem, 0, &waiting) == SCE_OK && waiting == 1);
            }
            Require(scePthreadJoin(firstThread, nullptr) == SCE_OK && scePthreadJoin(secondThread, nullptr) == SCE_OK);
            Require(first.result == SCE_OK);
            Require(second.result == (deleting ? SCE_KERNEL_ERROR_EACCES : SCE_KERNEL_ERROR_ECANCELED));
            if (!deleting) {
                Require(sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);
                Require(sceKernelDeleteSema(sem) == SCE_OK);
            }
        }
    }
}

static void CheckCancelAndDeleteWakeEveryWaiter() {
    for (const bool deleting : {false, true}) {
        released = 0;
        KernelSema sem = nullptr;
        Require(sceKernelCreateSema(&sem, "handoff-wake-all", SemaPriority, 0, 8, nullptr) == SCE_OK);
        constexpr int Count = 6;
        const int needs[Count] = {3, 1, 2, 4, 1, 2};
        const int priorities[Count] = {700, 256, 767, 400, 700, 300};
        QueuedWaiter waiters[Count];
        Pthread threads[Count];
        for (int index = 0; index < Count; ++index) {
            waiters[index].sem = sem;
            waiters[index].need = needs[index];
            waiters[index].priority = priorities[index];
            waiters[index].timed = index % 2 != 0;
            threads[index] = StartQueued(waiters[index], index + 1);
        }
        Require(released.load() == 0);
        if (deleting) {
            Require(sceKernelDeleteSema(sem) == SCE_OK);
        } else {
            int waiting = -1;
            Require(sceKernelCancelSema(sem, 5, &waiting) == SCE_OK && waiting == Count);
        }
        for (int index = 0; index < Count; ++index) {
            Require(scePthreadJoin(threads[index], nullptr) == SCE_OK);
            Require(waiters[index].result == (deleting ? SCE_KERNEL_ERROR_EACCES : SCE_KERNEL_ERROR_ECANCELED));
        }
        if (!deleting) {
            Require(QueuedCount(sem) == 0);
            Require(sceKernelPollSema(sem, 5) == SCE_OK && sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);
            Require(sceKernelDeleteSema(sem) == SCE_OK);
        }
    }
}

static void CheckCanceledWaitersKeepTheReasonWhenDeleted() {
    for (int round = 0; round < 20; ++round) {
        released = 0;
        KernelSema sem = nullptr;
        Require(sceKernelCreateSema(&sem, "handoff-cancel-delete", SemaFifo, 0, 2, nullptr) == SCE_OK);
        constexpr int Count = 4;
        QueuedWaiter waiters[Count];
        Pthread threads[Count];
        for (int index = 0; index < Count; ++index) {
            waiters[index].sem = sem;
            waiters[index].timed = index % 2 != 0;
            threads[index] = StartQueued(waiters[index], index + 1);
        }
        int waiting = -1;
        const int canceled = sceKernelCancelSema(sem, 0, &waiting);
        Require(sceKernelDeleteSema(sem) == SCE_OK);
        Require(canceled == SCE_OK && waiting == Count);
        for (int index = 0; index < Count; ++index) {
            Require(scePthreadJoin(threads[index], nullptr) == SCE_OK);
            Require(waiters[index].result == SCE_KERNEL_ERROR_ECANCELED);
        }
    }
}

int main() {
    for (int i = 0; i < 20; ++i) {
        KernelSema sem = nullptr;
        Require(sceKernelCreateSema(&sem, "handoff", 1, 0, 1, nullptr) == SCE_OK);
        Waiter waiter{sem};
        Pthread thread = nullptr;
        Require(scePthreadCreate(&thread, nullptr, Wait, &waiter, nullptr) == SCE_OK);
        WaitForQueue(sem, 1);
        Require(sceKernelSignalSema(sem, 1) == SCE_OK);
        Require(sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);
        Require(scePthreadJoin(thread, nullptr) == SCE_OK);
        Require(waiter.result == SCE_OK);
        Require(sceKernelPollSema(sem, 1) == SCE_KERNEL_ERROR_EBUSY);
        Require(sceKernelDeleteSema(sem) == SCE_OK);
    }
    CheckStopsAtALargerNeed(SemaFifo);
    CheckStopsAtALargerNeed(SemaPriority);
    CheckStopsAtALargerNeed(0);
    CheckTimedOutHeadStaysBlocking(SemaFifo);
    CheckTimedOutHeadStaysBlocking(SemaPriority);
    CheckTimedOutHeadStaysBlocking(0);
    CheckDeletedRefusesFreeTokens();
    CheckServesInOrder(SemaFifo, 700, 700, true);
    CheckServesInOrder(SemaFifo, 767, 256, true);
    CheckServesInOrder(SemaPriority, 767, 256, false);
    CheckServesInOrder(SemaPriority, 256, 767, true);
    CheckServesInOrder(SemaPriority, 700, 700, true);
    CheckServesManyInOrder(SemaFifo);
    CheckServesManyInOrder(SemaPriority);
    CheckSignalReleasesWhatFits(SemaFifo);
    CheckSignalReleasesWhatFits(SemaPriority);
    CheckSignalRacingTimeoutKeepsToken();
    CheckTokensSurviveRacingWaiters();
    CheckReleasedWaiterSurvivesCancelAndDelete();
    CheckCancelAndDeleteWakeEveryWaiter();
    CheckCanceledWaitersKeepTheReasonWhenDeleted();
    return 0;
}
