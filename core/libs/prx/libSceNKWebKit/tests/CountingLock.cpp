#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {

using NKWebKit::WtfAbi::CountingLock;

constexpr std::uint32_t IsHeldBit = 1;
constexpr std::uint32_t HasParkedBit = 2;
constexpr std::uint32_t Mask = IsHeldBit | HasParkedBit;
constexpr std::uint32_t CountUnit = 4;

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "CountingLock check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

template<typename Exception, typename Action>
bool Throws(Action action) {
    try {
        action();
    } catch (const Exception&) {
        return true;
    }
    return false;
}

std::uint32_t Load(const CountingLock& lock) {
    return std::atomic_ref<std::uint32_t>(const_cast<std::uint32_t&>(lock.word)).load();
}

void GuestLock(CountingLock& lock) {
    std::atomic_ref<std::uint32_t> word(lock.word);
    std::uint32_t value = word.load(std::memory_order_relaxed);
    for (;;) {
        if (value & IsHeldBit) {
            _ZN3WTF12CountingLock8lockSlowEv(&lock);
            return;
        }
        if (word.compare_exchange_weak(value, (value | IsHeldBit) + CountUnit, std::memory_order_acquire)) return;
    }
}

void GuestUnlock(CountingLock& lock) {
    std::atomic_ref<std::uint32_t> word(lock.word);
    std::uint32_t value = word.load(std::memory_order_relaxed);
    for (;;) {
        if ((value & Mask) != IsHeldBit) {
            _ZN3WTF12CountingLock10unlockSlowEv(&lock);
            return;
        }
        if (word.compare_exchange_weak(value, value & ~IsHeldBit, std::memory_order_release)) return;
    }
}

std::uint32_t TryOptimisticRead(const CountingLock& lock) {
    const std::uint32_t value = Load(lock);
    if (value & IsHeldBit) return 0;
    return value | Mask;
}

bool ValidateRead(const CountingLock& lock, std::uint32_t count) {
    std::atomic_thread_fence(std::memory_order_acquire);
    return (Load(lock) | Mask) == count;
}

void TestNullAndInvalidStates() {
    Require(Throws<std::invalid_argument>([] { _ZN3WTF12CountingLock8lockSlowEv(nullptr); }));
    Require(Throws<std::invalid_argument>([] { _ZN3WTF12CountingLock10unlockSlowEv(nullptr); }));

    for (const std::uint32_t invalidWord : {0u, 2u, 4u, 6u, 256u, 258u}) {
        CountingLock lock{invalidWord};
        Require(Throws<std::logic_error>([&] { _ZN3WTF12CountingLock10unlockSlowEv(&lock); }));
        Require(Load(lock) == invalidWord);
    }
}

void TestSlowPathCountPreservation() {
    CountingLock lock{0};
    _ZN3WTF12CountingLock8lockSlowEv(&lock);
    Require(Load(lock) == (CountUnit | IsHeldBit));
    _ZN3WTF12CountingLock10unlockSlowEv(&lock);
    Require(Load(lock) == CountUnit);

    _ZN3WTF12CountingLock8lockSlowEv(&lock);
    Require(Load(lock) == ((CountUnit * 2) | IsHeldBit));
    _ZN3WTF12CountingLock10unlockSlowEv(&lock);
    Require(Load(lock) == (CountUnit * 2));

    lock.word = 256u;
    _ZN3WTF12CountingLock8lockSlowEv(&lock);
    Require(Load(lock) == 261u);
    _ZN3WTF12CountingLock10unlockSlowEv(&lock);
    Require(Load(lock) == 260u);

    lock.word = 257u | HasParkedBit;
    _ZN3WTF12CountingLock10unlockSlowEv(&lock);
    Require(Load(lock) == 256u);

    lock.word = 0xFFFFFFFCu;
    _ZN3WTF12CountingLock8lockSlowEv(&lock);
    Require(Load(lock) == 1u);
    _ZN3WTF12CountingLock10unlockSlowEv(&lock);
    Require(Load(lock) == 0u);
}

void TestParkedWaiterAndOptimisticRead() {
    CountingLock lock{CountUnit | IsHeldBit};
    std::atomic<bool> waiterAcquired{false};

    std::thread waiter([&] {
        _ZN3WTF12CountingLock8lockSlowEv(&lock);
        waiterAcquired.store(true);
        Require((Load(lock) & IsHeldBit) != 0);
        _ZN3WTF12CountingLock10unlockSlowEv(&lock);
    });

    while ((Load(lock) & HasParkedBit) == 0) std::this_thread::yield();
    Require(TryOptimisticRead(lock) == 0);
    Require(!waiterAcquired.load());

    _ZN3WTF12CountingLock10unlockSlowEv(&lock);
    waiter.join();

    Require(waiterAcquired.load());
    Require((Load(lock) & Mask) == 0);
    Require(Load(lock) >= CountUnit);

    const std::uint32_t readToken = TryOptimisticRead(lock);
    Require(readToken != 0);
    Require(ValidateRead(lock, readToken));

    _ZN3WTF12CountingLock8lockSlowEv(&lock);
    Require(!ValidateRead(lock, readToken));
    _ZN3WTF12CountingLock10unlockSlowEv(&lock);
    Require(!ValidateRead(lock, readToken));
    Require(TryOptimisticRead(lock) == (Load(lock) | Mask));
}

void TestContention() {
    for (const bool forceSlow : {false, true}) {
        CountingLock lock{0};
        std::uint64_t sharedCounter = 0;
        constexpr int threadCount = 4;
        constexpr int iterations = 250;
        std::vector<std::thread> threads;
        threads.reserve(threadCount);

        for (int t = 0; t < threadCount; ++t) {
            threads.emplace_back([&] {
                for (int i = 0; i < iterations; ++i) {
                    if (forceSlow) {
                        _ZN3WTF12CountingLock8lockSlowEv(&lock);
                    } else {
                        GuestLock(lock);
                    }
                    ++sharedCounter;
                    if (forceSlow) {
                        _ZN3WTF12CountingLock10unlockSlowEv(&lock);
                    } else {
                        GuestUnlock(lock);
                    }
                }
            });
        }
        for (auto& thread : threads) thread.join();

        Require(sharedCounter == static_cast<std::uint64_t>(threadCount * iterations));
        const std::uint32_t finalWord = Load(lock);
        Require((finalWord & Mask) == 0);
        const std::uint32_t acquisitions = finalWord >> 2;
        Require(acquisitions >= 1 && acquisitions <= static_cast<std::uint32_t>(threadCount * iterations));
    }
}

}  // namespace

int main() {
    TestNullAndInvalidStates();
    TestSlowPathCountPreservation();
    TestParkedWaiterAndOptimisticRead();
    TestContention();
    std::puts("CountingLock passed");
    return 0;
}
