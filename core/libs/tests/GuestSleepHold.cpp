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

static bool WaitFor(const std::atomic<bool>& flag, std::chrono::milliseconds limit) {
    const auto start = Clock::now();
    while (!flag.load()) {
        if (Since(start) >= limit) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return true;
}

struct Sleeper {
    std::atomic<bool> started{false};
    std::atomic<bool> done{false};
    std::thread thread;

    explicit Sleeper(KernelUseconds microseconds) : thread([this, microseconds] {
        started.store(true);
        sceKernelUsleep_nid_postfix(microseconds);
        done.store(true);
    }) {
        Require(WaitFor(started, std::chrono::milliseconds(5000)));
    }

    ~Sleeper() {
        if (thread.joinable()) thread.join();
    }
};

static void LongSleepWaitsForTheStall() {
    const auto stall = KernelBeginHostStall_nid_no_patch();
    Sleeper sleeper(500000);
    const auto start = Clock::now();
    std::this_thread::sleep_for(std::chrono::milliseconds(900));
    const bool held = !sleeper.done.load();
    KernelEndHostStall_nid_no_patch(stall);
    const bool woke = WaitFor(sleeper.done, std::chrono::milliseconds(5000));
    Require(held && woke && Since(start) >= std::chrono::milliseconds(900));
}

static void NestedStallsHoldUntilTheLastEnds() {
    const auto outer = KernelBeginHostStall_nid_no_patch();
    const auto inner = KernelBeginHostStall_nid_no_patch();
    Sleeper sleeper(500000);
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    KernelEndHostStall_nid_no_patch(inner);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const bool held = !sleeper.done.load();
    KernelEndHostStall_nid_no_patch(outer);
    Require(held && WaitFor(sleeper.done, std::chrono::milliseconds(5000)));
}

static void SleepEndsWithTheStallOpenAtItsDeadline() {
    const auto first = KernelBeginHostStall_nid_no_patch();
    Sleeper sleeper(500000);
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    std::atomic<bool> laterOpen{false};
    std::atomic<bool> endLater{false};
    std::thread owner([&] {
        const auto later = KernelBeginHostStall_nid_no_patch();
        laterOpen.store(true);
        WaitFor(endLater, std::chrono::milliseconds(10000));
        KernelEndHostStall_nid_no_patch(later);
    });
    const bool opened = WaitFor(laterOpen, std::chrono::milliseconds(5000));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const bool held = !sleeper.done.load();
    KernelEndHostStall_nid_no_patch(first);
    const bool woke = WaitFor(sleeper.done, std::chrono::milliseconds(2000));
    endLater.store(true);
    owner.join();
    Require(opened && held && woke);
}

static void SleepWaitsForTheStallOpenAtItsDeadlineWhenALaterOneEnds() {
    const auto first = KernelBeginHostStall_nid_no_patch();
    Sleeper sleeper(500000);
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    std::thread owner([] {
        const auto later = KernelBeginHostStall_nid_no_patch();
        KernelEndHostStall_nid_no_patch(later);
    });
    owner.join();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const bool held = !sleeper.done.load();
    KernelEndHostStall_nid_no_patch(first);
    Require(held && WaitFor(sleeper.done, std::chrono::milliseconds(5000)));
}

static void NanosleepWaitsForTheStall() {
    const auto stall = KernelBeginHostStall_nid_no_patch();
    std::atomic<bool> started{false};
    std::atomic<bool> done{false};
    std::thread sleeper([&] {
        const KernelTimespec request{0, 600000000};
        started.store(true);
        Require(nanosleep_nid_postfix(&request, nullptr) == 0);
        done.store(true);
    });
    const bool ready = WaitFor(started, std::chrono::milliseconds(5000));
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    const bool held = !done.load();
    KernelEndHostStall_nid_no_patch(stall);
    const bool woke = WaitFor(done, std::chrono::milliseconds(5000));
    sleeper.join();
    Require(ready && held && woke);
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
