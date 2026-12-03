#include "prx/libkernel/Time/include/Time.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <thread>

static void Require(bool value) { if (!value) std::abort(); }

using Clock = std::chrono::steady_clock;

static std::chrono::milliseconds Since(Clock::time_point start) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
}

static void LongSleepWaitsForTheStall() {
    const auto stall = KernelBeginHostStall_nid_no_patch();
    std::atomic<bool> done{false};
    const auto start = Clock::now();
    std::thread sleeper([&] {
        sceKernelUsleep_nid_postfix(500000);
        done.store(true);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(900));
    Require(!done.load());
    KernelEndHostStall_nid_no_patch(stall);
    sleeper.join();
    Require(done.load() && Since(start) >= std::chrono::milliseconds(900));
}

static void NestedStallsHoldUntilTheLastEnds() {
    const auto outer = KernelBeginHostStall_nid_no_patch();
    const auto inner = KernelBeginHostStall_nid_no_patch();
    std::atomic<bool> done{false};
    std::thread sleeper([&] {
        sceKernelUsleep_nid_postfix(500000);
        done.store(true);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    KernelEndHostStall_nid_no_patch(inner);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    Require(!done.load());
    KernelEndHostStall_nid_no_patch(outer);
    sleeper.join();
    Require(done.load());
}

static void SleepEndsWithTheStallOpenAtItsDeadline() {
    const auto first = KernelBeginHostStall_nid_no_patch();
    std::atomic<bool> done{false};
    std::thread sleeper([&] {
        sceKernelUsleep_nid_postfix(500000);
        done.store(true);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    std::atomic<bool> laterOpen{false};
    std::atomic<bool> endLater{false};
    std::thread owner([&] {
        const auto later = KernelBeginHostStall_nid_no_patch();
        laterOpen.store(true);
        while (!endLater.load()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        KernelEndHostStall_nid_no_patch(later);
    });
    while (!laterOpen.load()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    Require(!done.load());
    KernelEndHostStall_nid_no_patch(first);
    sleeper.join();
    Require(done.load());
    endLater.store(true);
    owner.join();
}

static void SleepWaitsForTheStallOpenAtItsDeadlineWhenALaterOneEnds() {
    const auto first = KernelBeginHostStall_nid_no_patch();
    std::atomic<bool> done{false};
    std::thread sleeper([&] {
        sceKernelUsleep_nid_postfix(500000);
        done.store(true);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    std::thread owner([] {
        const auto later = KernelBeginHostStall_nid_no_patch();
        KernelEndHostStall_nid_no_patch(later);
    });
    owner.join();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    Require(!done.load());
    KernelEndHostStall_nid_no_patch(first);
    sleeper.join();
    Require(done.load());
}

static void NanosleepWaitsForTheStall() {
    const auto stall = KernelBeginHostStall_nid_no_patch();
    std::atomic<bool> done{false};
    std::thread sleeper([&] {
        const KernelTimespec request{0, 600000000};
        Require(nanosleep_nid_postfix(&request, nullptr) == 0);
        done.store(true);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    Require(!done.load());
    KernelEndHostStall_nid_no_patch(stall);
    sleeper.join();
    Require(done.load());
}

static void ShortSleepIsNotHeld() {
    const auto stall = KernelBeginHostStall_nid_no_patch();
    const auto start = Clock::now();
    sceKernelUsleep_nid_postfix(100000);
    const auto slept = Since(start);
    KernelEndHostStall_nid_no_patch(stall);
    Require(slept >= std::chrono::milliseconds(90) && slept < std::chrono::milliseconds(400));
}

static void LongSleepWithoutAStallReturnsOnTime() {
    const auto start = Clock::now();
    sceKernelUsleep_nid_postfix(500000);
    const auto slept = Since(start);
    Require(slept >= std::chrono::milliseconds(490) && slept < std::chrono::milliseconds(900));
}

static void SwitchedOffLongSleepReturnsDuringAStall() {
    const auto stall = KernelBeginHostStall_nid_no_patch();
    const auto start = Clock::now();
    sceKernelUsleep_nid_postfix(500000);
    const auto slept = Since(start);
    KernelEndHostStall_nid_no_patch(stall);
    Require(slept >= std::chrono::milliseconds(490) && slept < std::chrono::milliseconds(900));
}

int main() {
    if (std::getenv("APS5_NO_SLEEP_HOLD") != nullptr) {
        SwitchedOffLongSleepReturnsDuringAStall();
        return 0;
    }
    LongSleepWaitsForTheStall();
    NestedStallsHoldUntilTheLastEnds();
    SleepEndsWithTheStallOpenAtItsDeadline();
    SleepWaitsForTheStallOpenAtItsDeadlineWhenALaterOneEnds();
    NanosleepWaitsForTheStall();
    ShortSleepIsNotHeld();
    LongSleepWithoutAStallReturnsOnTime();
    return 0;
}
