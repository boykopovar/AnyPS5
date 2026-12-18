#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Cond.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <vector>

namespace {

struct GuestSharedMutex {
    PthreadMutex mutex;
    PthreadCond gate1;
    PthreadCond gate2;
    unsigned state;
    unsigned padding;
};
static_assert(sizeof(GuestSharedMutex) == 32);

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

template <typename Predicate>
void WaitUntil(Predicate predicate, const char* message) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!predicate()) {
        Require(std::chrono::steady_clock::now() < deadline, message);
        std::this_thread::yield();
    }
}

unsigned ReadState(GuestSharedMutex* self) {
    _ZNSt3__15mutex4lockEv_nid_postfix(&self->mutex);
    const unsigned state = self->state;
    _ZNSt3__15mutex6unlockEv_nid_postfix(&self->mutex);
    return state;
}

bool GateReady(GuestSharedMutex* self, PthreadCond GuestSharedMutex::* gate) {
    _ZNSt3__15mutex4lockEv_nid_postfix(&self->mutex);
    const bool ready = (self->*gate) != nullptr;
    _ZNSt3__15mutex6unlockEv_nid_postfix(&self->mutex);
    return ready;
}

void CheckFastPathsLeaveSyncPrimitivesNull() {
    GuestSharedMutex fast{};
    _ZNSt3__119__shared_mutex_baseC1Ev_nid_postfix(&fast);
    for (int i = 0; i < 64; ++i) {
        _ZNSt3__119__shared_mutex_base11lock_sharedEv_nid_postfix(&fast);
        Require(fast.state == 1U, "uncontended lock_shared state mismatch");
        _ZNSt3__119__shared_mutex_base13unlock_sharedEv_nid_postfix(&fast);
        Require(fast.state == 0U, "uncontended unlock_shared did not clear state");

        _ZNSt3__119__shared_mutex_base4lockEv_nid_postfix(&fast);
        Require(fast.state == 0x80000000U, "uncontended lock state mismatch");
        _ZNSt3__119__shared_mutex_base6unlockEv_nid_postfix(&fast);
        Require(fast.state == 0U, "uncontended unlock did not clear state");
    }
    Require(fast.mutex == nullptr && fast.gate1 == nullptr && fast.gate2 == nullptr && fast.padding == 0U,
            "uncontended fast paths initialized fallback synchronization objects");
}

void CheckConcurrentStressExclusion() {
    GuestSharedMutex shared{};
    _ZNSt3__119__shared_mutex_baseC1Ev_nid_postfix(&shared);
    std::atomic<int> activeReaders{0};
    std::atomic<int> activeWriters{0};
    std::atomic<int> violations{0};
    std::atomic<std::uint64_t> protectedValue{0};

    std::vector<std::thread> threads;
    for (int r = 0; r < 4; ++r) {
        threads.emplace_back([&] {
            std::uint64_t lastSeen = 0;
            for (int iter = 0; iter < 4000; ++iter) {
                _ZNSt3__119__shared_mutex_base11lock_sharedEv_nid_postfix(&shared);
                activeReaders.fetch_add(1, std::memory_order_acq_rel);
                if (activeWriters.load(std::memory_order_acquire) != 0) violations.fetch_add(1);
                const std::uint64_t v = protectedValue.load(std::memory_order_relaxed);
                if (v < lastSeen) violations.fetch_add(1);
                lastSeen = v;
                activeReaders.fetch_sub(1, std::memory_order_acq_rel);
                _ZNSt3__119__shared_mutex_base13unlock_sharedEv_nid_postfix(&shared);
            }
        });
    }
    for (int w = 0; w < 2; ++w) {
        threads.emplace_back([&] {
            for (int iter = 0; iter < 1500; ++iter) {
                _ZNSt3__119__shared_mutex_base4lockEv_nid_postfix(&shared);
                if (activeWriters.fetch_add(1, std::memory_order_acq_rel) != 0 ||
                    activeReaders.load(std::memory_order_acquire) != 0)
                    violations.fetch_add(1);
                protectedValue.store(protectedValue.load(std::memory_order_relaxed) + 1U, std::memory_order_relaxed);
                activeWriters.fetch_sub(1, std::memory_order_acq_rel);
                _ZNSt3__119__shared_mutex_base6unlockEv_nid_postfix(&shared);
            }
        });
    }
    for (auto& t : threads) t.join();
    Require(violations.load() == 0, "concurrent shared_mutex stress observed mutual exclusion violation");
    Require(protectedValue.load() == 3000U, "concurrent writers lost updates under shared_mutex");
    Require(shared.state == 0U && shared.padding == 0U, "shared_mutex left non-zero state after stress");
    if (shared.gate1 != nullptr) _ZNSt3__118condition_variableD1Ev_nid_postfix(&shared.gate1);
    if (shared.gate2 != nullptr) _ZNSt3__118condition_variableD1Ev_nid_postfix(&shared.gate2);
    if (shared.mutex != nullptr) _ZNSt3__15mutexD1Ev_nid_postfix(&shared.mutex);
}

void CheckMultipleGate1WaitersDrain() {
    GuestSharedMutex shared{};
    _ZNSt3__119__shared_mutex_baseC1Ev_nid_postfix(&shared);
    Require(pthread_mutex_init_nid_postfix(&shared.mutex, nullptr) == 0, "pthread mutex init failed for multi-waiter test");
    _ZNSt3__119__shared_mutex_base4lockEv_nid_postfix(&shared);

    std::atomic<int> passed{0};
    std::vector<std::thread> waiters;
    for (int i = 0; i < 2; ++i) {
        waiters.emplace_back([&] {
            _ZNSt3__119__shared_mutex_base4lockEv_nid_postfix(&shared);
            passed.fetch_add(1, std::memory_order_relaxed);
            _ZNSt3__119__shared_mutex_base6unlockEv_nid_postfix(&shared);
        });
        waiters.emplace_back([&] {
            _ZNSt3__119__shared_mutex_base11lock_sharedEv_nid_postfix(&shared);
            passed.fetch_add(1, std::memory_order_relaxed);
            _ZNSt3__119__shared_mutex_base13unlock_sharedEv_nid_postfix(&shared);
        });
    }
    WaitUntil([&] {
        _ZNSt3__15mutex4lockEv_nid_postfix(&shared.mutex);
        const bool allWaiting = shared.padding == 4U && (shared.state & (1U << 30)) != 0U;
        _ZNSt3__15mutex6unlockEv_nid_postfix(&shared.mutex);
        return allWaiting;
    }, "gate1 waiters did not register");

    _ZNSt3__119__shared_mutex_base6unlockEv_nid_postfix(&shared);
    for (auto& w : waiters) w.join();
    Require(passed.load() == 4, "not all gate1 waiters completed");
    Require(ReadState(&shared) == 0U && shared.padding == 0U, "gate1WaiterBit or waiter count did not drain to zero");

    _ZNSt3__119__shared_mutex_base11lock_sharedEv_nid_postfix(&shared);
    Require(shared.state == 1U, "fast-path lock_shared failed after gate1 drain");
    _ZNSt3__119__shared_mutex_base13unlock_sharedEv_nid_postfix(&shared);
    _ZNSt3__119__shared_mutex_base4lockEv_nid_postfix(&shared);
    Require(shared.state == 0x80000000U, "fast-path lock failed after gate1 drain");
    _ZNSt3__119__shared_mutex_base6unlockEv_nid_postfix(&shared);

    _ZNSt3__118condition_variableD1Ev_nid_postfix(&shared.gate1);
    if (shared.gate2 != nullptr) _ZNSt3__118condition_variableD1Ev_nid_postfix(&shared.gate2);
    _ZNSt3__15mutexD1Ev_nid_postfix(&shared.mutex);
}

unsigned ReadPaddingLocked(GuestSharedMutex* shared) {
    _ZNSt3__15mutex4lockEv_nid_postfix(&shared->mutex);
    const unsigned padding = shared->padding;
    _ZNSt3__15mutex6unlockEv_nid_postfix(&shared->mutex);
    return padding;
}

void CheckThrowingGate1WaitPreservesSurvivingWaiter() {
    GuestSharedMutex shared{};
    _ZNSt3__119__shared_mutex_baseC1Ev_nid_postfix(&shared);
    _ZNSt3__119__shared_mutex_base4lockEv_nid_postfix(&shared);

    PthreadCond badCond = nullptr;
    Require(scePthreadCondInit(&badCond, nullptr, nullptr) == 0 && scePthreadCondDestroy(&badCond) == 0,
            "failed to create destroyed condition variable");

    std::atomic<bool> survivingAcquired{false};
    std::thread survivingWaiter([&] {
        _ZNSt3__119__shared_mutex_base11lock_sharedEv_nid_postfix(&shared);
        survivingAcquired.store(true, std::memory_order_release);
        _ZNSt3__119__shared_mutex_base13unlock_sharedEv_nid_postfix(&shared);
    });
    WaitUntil([&] {
        return GateReady(&shared, &GuestSharedMutex::gate1) && ReadPaddingLocked(&shared) == 1U;
    }, "surviving gate1 waiter did not register");

    _ZNSt3__15mutex4lockEv_nid_postfix(&shared.mutex);
    const PthreadCond savedGate1 = shared.gate1;
    shared.gate1 = badCond;
    _ZNSt3__15mutex6unlockEv_nid_postfix(&shared.mutex);

    bool threw = false;
    try {
        _ZNSt3__119__shared_mutex_base11lock_sharedEv_nid_postfix(&shared);
    } catch (const std::system_error&) {
        threw = true;
    }
    Require(threw, "destroyed gate1 condition variable did not throw during lock_shared");

    _ZNSt3__15mutex4lockEv_nid_postfix(&shared.mutex);
    shared.gate1 = savedGate1;
    _ZNSt3__15mutex6unlockEv_nid_postfix(&shared.mutex);

    Require(ReadPaddingLocked(&shared) == 1U, "surviving gate1 waiter count was not preserved");
    Require((ReadState(&shared) & 0x40000000U) != 0U, "gate1WaiterBit was cleared while a surviving waiter remained");
    Require(!survivingAcquired.load(std::memory_order_acquire), "surviving waiter entered before exclusive unlock");

    _ZNSt3__119__shared_mutex_base6unlockEv_nid_postfix(&shared);
    survivingWaiter.join();
    Require(survivingAcquired.load(std::memory_order_acquire), "surviving waiter did not wake after exclusive unlock");
    Require(ReadState(&shared) == 0U && ReadPaddingLocked(&shared) == 0U, "shared_mutex did not drain cleanly");

    _ZNSt3__119__shared_mutex_base4lockEv_nid_postfix(&shared);
    _ZNSt3__15mutex4lockEv_nid_postfix(&shared.mutex);
    shared.gate1 = badCond;
    _ZNSt3__15mutex6unlockEv_nid_postfix(&shared.mutex);

    bool sharedThrew = false;
    try {
        _ZNSt3__119__shared_mutex_base11lock_sharedEv_nid_postfix(&shared);
    } catch (const std::system_error&) {
        sharedThrew = true;
    }
    Require(sharedThrew, "sole waiter lock_shared did not throw on destroyed gate1");
    Require(ReadPaddingLocked(&shared) == 0U, "sole throwing lock_shared waiter leaked padding");
    Require(ReadState(&shared) == 0x80000000U, "sole throwing lock_shared waiter did not clear gate1WaiterBit");

    bool writeThrew = false;
    try {
        _ZNSt3__119__shared_mutex_base4lockEv_nid_postfix(&shared);
    } catch (const std::system_error&) {
        writeThrew = true;
    }
    Require(writeThrew, "sole waiter lock did not throw on destroyed gate1");
    Require(ReadPaddingLocked(&shared) == 0U, "sole throwing lock waiter leaked padding");
    Require(ReadState(&shared) == 0x80000000U, "sole throwing lock waiter did not clear gate1WaiterBit");

    _ZNSt3__15mutex4lockEv_nid_postfix(&shared.mutex);
    shared.gate1 = savedGate1;
    _ZNSt3__15mutex6unlockEv_nid_postfix(&shared.mutex);

    _ZNSt3__119__shared_mutex_base6unlockEv_nid_postfix(&shared);
    Require(ReadState(&shared) == 0U, "shared_mutex state was not zero after unlock");

    _ZNSt3__118condition_variableD1Ev_nid_postfix(&shared.gate1);
    if (shared.gate2 != nullptr) _ZNSt3__118condition_variableD1Ev_nid_postfix(&shared.gate2);
    _ZNSt3__15mutexD1Ev_nid_postfix(&shared.mutex);
}

}

int main() {
    GuestSharedMutex shared{};
    shared.state = 123;
    _ZNSt3__119__shared_mutex_baseC1Ev_nid_postfix(&shared);
    Require(shared.mutex == nullptr && shared.gate1 == nullptr && shared.gate2 == nullptr && shared.state == 0,
            "constructor did not initialize the guest object");
    Require(pthread_mutex_init_nid_postfix(&shared.mutex, nullptr) == 0, "pthread mutex init failed");

    _ZNSt3__119__shared_mutex_base11lock_sharedEv_nid_postfix(&shared);
    std::atomic<bool> secondReaderHolding{false};
    std::atomic<bool> releaseSecondReader{false};
    std::thread secondReader([&] {
        _ZNSt3__119__shared_mutex_base11lock_sharedEv_nid_postfix(&shared);
        secondReaderHolding = true;
        while (!releaseSecondReader) std::this_thread::yield();
        _ZNSt3__119__shared_mutex_base13unlock_sharedEv_nid_postfix(&shared);
    });
    WaitUntil([&] { return secondReaderHolding.load(); }, "second reader did not enter concurrently");
    Require(ReadState(&shared) == 2, "concurrent readers were not counted");
    _ZNSt3__119__shared_mutex_base13unlock_sharedEv_nid_postfix(&shared);

    std::atomic<bool> writerAcquired{false};
    std::atomic<bool> releaseWriter{false};
    std::thread writer([&] {
        _ZNSt3__119__shared_mutex_base4lockEv_nid_postfix(&shared);
        writerAcquired = true;
        while (!releaseWriter) std::this_thread::yield();
        _ZNSt3__119__shared_mutex_base6unlockEv_nid_postfix(&shared);
    });
    WaitUntil([&] { return ReadState(&shared) == 0x80000001U; }, "writer did not wait for the reader");
    WaitUntil([&] { return GateReady(&shared, &GuestSharedMutex::gate2); }, "writer did not wait on the reader gate");
    Require(!writerAcquired, "writer entered while a reader held the mutex");

    std::atomic<bool> lateReaderStarted{false};
    std::atomic<bool> lateReaderAcquired{false};
    std::thread lateReader([&] {
        lateReaderStarted = true;
        _ZNSt3__119__shared_mutex_base11lock_sharedEv_nid_postfix(&shared);
        lateReaderAcquired = true;
        _ZNSt3__119__shared_mutex_base13unlock_sharedEv_nid_postfix(&shared);
    });
    WaitUntil([&] { return lateReaderStarted.load(); }, "late reader did not start");
    WaitUntil([&] { return GateReady(&shared, &GuestSharedMutex::gate1); }, "reader did not wait behind the writer");
    Require(!lateReaderAcquired, "reader bypassed a waiting writer");

    releaseSecondReader = true;
    secondReader.join();
    WaitUntil([&] { return writerAcquired.load(); }, "writer did not acquire after readers exited");
    Require(!lateReaderAcquired, "reader bypassed an active writer");
    releaseWriter = true;
    writer.join();
    lateReader.join();
    Require(lateReaderAcquired && ReadState(&shared) == 0, "reader did not resume after writer exit");
    Require(shared.gate1 != nullptr && shared.gate2 != nullptr, "condition variables were not initialized lazily");

    _ZNSt3__118condition_variableD1Ev_nid_postfix(&shared.gate1);
    _ZNSt3__118condition_variableD1Ev_nid_postfix(&shared.gate2);
    _ZNSt3__15mutexD1Ev_nid_postfix(&shared.mutex);

    bool rejected = false;
    try {
        _ZNSt3__119__shared_mutex_baseC1Ev_nid_postfix(reinterpret_cast<void*>(std::uintptr_t{1}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected, "invalid guest address was accepted");
    CheckFastPathsLeaveSyncPrimitivesNull();
    CheckConcurrentStressExclusion();
    CheckMultipleGate1WaitersDrain();
    CheckThrowingGate1WaitPreservesSurvivingWaiter();
    return 0;
}
