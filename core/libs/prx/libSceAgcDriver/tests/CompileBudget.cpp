#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <iostream>
#include <map>
#include <sstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;
using AgcDriver::BackgroundCompileLimitFor;
using AgcDriver::CompileBudget;
using AgcDriver::CompileMemory;
using AgcDriver::CompileReserveFor;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

void CheckLimitPolicy() {
    Require(BackgroundCompileLimitFor(nullptr) == 8192u * 1024u, "an unset APS5_BACKGROUND_COMPILE_KIB is not 8 MiB");
    Require(BackgroundCompileLimitFor("16") == 16u * 1024u, "APS5_BACKGROUND_COMPILE_KIB=16 is not 16 KiB");
    Require(BackgroundCompileLimitFor("0") == 0u, "APS5_BACKGROUND_COMPILE_KIB=0 leaves room");
    Require(CompileReserveFor(nullptr) == 0u, "an unset APS5_COMPILE_RESERVE_MB reserves memory");
    Require(CompileReserveFor("8192") == 8192ull << 20u, "APS5_COMPILE_RESERVE_MB=8192 is not 8 GiB");
    Require(CompileReserveFor("17592186044415") == (std::numeric_limits<std::uint64_t>::max() >> 20u) << 20u, "the largest representable reserve was rejected");
    for (const auto invalid : {"", "-1", "12MB", "17592186044416", "18446744073709551616"}) {
        Require(CompileReserveFor(invalid) == 0, "an invalid compile reserve was accepted");
    }
}

std::uint64_t MostHeldAtOnce(CompileBudget& budget, const std::vector<std::uint64_t>& sizes) {
    std::atomic<std::uint64_t> held{0};
    std::atomic<std::uint64_t> most{0};
    std::vector<std::thread> threads;
    for (const auto bytes : sizes) {
        threads.emplace_back([&, bytes] {
            const CompileBudget::Hold hold(budget, bytes);
            const auto now = held.fetch_add(bytes) + bytes;
            auto seen = most.load();
            while (seen < now && !most.compare_exchange_weak(seen, now)) {}
            std::this_thread::sleep_for(20ms);
            held.fetch_sub(bytes);
        });
    }
    for (auto& thread : threads) thread.join();
    return most.load();
}

void CheckSharedLimit() {
    CompileBudget budget(100);
    const auto most = MostHeldAtOnce(budget, std::vector<std::uint64_t>(8, 40));
    Require(most <= 80, "eight 40-byte holds under a 100-byte budget held " + std::to_string(most) + " bytes at once");
    Require(budget.Peak() >= 40 && budget.Peak() <= 80, "eight 40-byte holds under a 100-byte budget peaked at " + std::to_string(budget.Peak()) + " bytes");
}

void CheckZeroLimitRunsOneAtATime() {
    CompileBudget budget(0);
    const auto most = MostHeldAtOnce(budget, std::vector<std::uint64_t>(6, 1));
    Require(most == 1 && budget.Peak() == 1, "a zero budget let " + std::to_string(most) + " one-byte holds run at once");
}

void CheckLargerHoldRunsAlone() {
    CompileBudget budget(100);
    const auto most = MostHeldAtOnce(budget, {500, 10, 10, 10});
    Require(most == 500 && budget.Peak() == 500, "a 500-byte hold under a 100-byte budget did not run alone: " + std::to_string(most) + " bytes were held at once");
}

void CheckWaitingLargerHoldKeepsNewHoldsOut() {
    CompileBudget budget(100);
    std::atomic<bool> firstHeld{false};
    std::atomic<bool> releaseFirst{false};
    std::atomic<int> entries{0};
    std::atomic<int> largeEntry{-1};
    std::atomic<int> smallEntry{-1};
    std::thread first([&] {
        const CompileBudget::Hold hold(budget, 40);
        firstHeld = true;
        while (!releaseFirst) std::this_thread::sleep_for(1ms);
    });
    while (!firstHeld) std::this_thread::sleep_for(1ms);
    std::thread large([&] {
        const CompileBudget::Hold hold(budget, 500);
        largeEntry = entries++;
        std::this_thread::sleep_for(10ms);
    });
    while (budget.WaitingAlone() == 0) std::this_thread::sleep_for(1ms);
    std::thread small([&] {
        const CompileBudget::Hold hold(budget, 40);
        smallEntry = entries++;
    });
    std::this_thread::sleep_for(20ms);
    const bool enteredEarly = smallEntry != -1;
    releaseFirst = true;
    first.join();
    large.join();
    small.join();
    Require(!enteredEarly, "a 40-byte hold that fits entered while a 500-byte hold was waiting to run alone");
    Require(largeEntry == 0 && smallEntry == 1, "the waiting 500-byte hold did not run before the 40-byte hold that came after it");
}

bool Eventually(const std::function<bool()>& condition) {
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!condition()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(1ms);
    }
    return true;
}

void WaitForGatedWorker(const std::function<bool()>& condition, std::atomic<bool>& release, std::thread& worker, const std::string& message) {
    const bool ready = Eventually(condition);
    if (!ready) {
        release = true;
        worker.join();
    }
    Require(ready, message);
}

constexpr std::uint64_t Module = 1u << 20u;
constexpr std::uint64_t ModuleCost = Module * CompileMemory::HostBytesPerSpirvByte;

void CheckEstimate() {
    Require(CompileMemory::EstimateHostBytes(6659472u) >= 2800000000ull, "the estimate for the 6.66 MB module is below the 2.8 GB NVVM measured");
    Require(CompileMemory::EstimateHostBytes(0) == 0, "an empty module has a host cost");
}

void CheckUnknownHeadroomAdmits() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{}; }, 1ms);
    const CompileMemory::Background admission(memory, Module);
    Require(admission.Admitted() && memory.BackgroundInFlight() == 1, "a background compile was held with no headroom measurement");
}

void CheckBackgroundThatFitsAlonePasses() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{ModuleCost}; }, 1ms);
    const CompileMemory::Background admission(memory, Module);
    Require(admission.Admitted(), "a background compile whose estimate equals the headroom was held");
}

void CheckBackgroundThatNeverFitsIsSkipped() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{ModuleCost - 1}; }, 1ms);
    const CompileMemory::Background admission(memory, Module);
    Require(!admission.Admitted() && memory.Skipped() == 1 && memory.BackgroundInFlight() == 0, "a background compile larger than the headroom with nothing in flight was not skipped");
}

void CheckBackgroundLeavesTheReserve() {
    constexpr std::uint64_t reserve = ModuleCost * 2;
    CompileMemory tight([] { return std::optional<std::uint64_t>{ModuleCost + reserve - 1}; }, 1ms, reserve);
    const CompileMemory::Background skipped(tight, Module);
    Require(!skipped.Admitted() && tight.Skipped() == 1, "a background compile that would use the reserve with nothing in flight was not skipped");
    CompileMemory exact([] { return std::optional<std::uint64_t>{ModuleCost + reserve}; }, 1ms, reserve);
    const CompileMemory::Background admitted(exact, Module);
    Require(admitted.Admitted(), "a background compile that leaves exactly the reserve was held");
    const auto unavailable = [] { return std::optional<std::uint64_t>{}; };
    CompileMemory unknown(unavailable, 1ms, reserve);
    const CompileMemory::Background admittedWithoutMeasurement(unknown, Module);
    Require(admittedWithoutMeasurement.Admitted(), "background compilation with a reserve needed a host measurement");
    CompileMemory noReserve(unavailable, 1ms);
    const CompileMemory::Background allowed(noReserve, Module);
    Require(allowed.Admitted(), "background compilation with no reserve needed a host measurement");
    CompileMemory starved([] { return std::optional<std::uint64_t>{reserve - 1}; }, 1ms, reserve);
    const CompileMemory::Background empty(starved, 0);
    Require(!empty.Admitted(), "a background compile was admitted with less headroom than the reserve");
}

void CheckBackgroundBesideForegroundLeavesTheReserve() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{ModuleCost * 2}; }, 1ms, ModuleCost);
    std::atomic<bool> foregroundRunning{false};
    std::atomic<bool> releaseForeground{false};
    std::thread foreground([&] {
        static_cast<void>(memory.Compile(Module, "test", [&] {
            foregroundRunning = true;
            while (!releaseForeground) std::this_thread::sleep_for(1ms);
            return VK_SUCCESS;
        }));
    });
    WaitForGatedWorker([&] { return foregroundRunning.load(); }, releaseForeground, foreground, "the foreground compile never started");
    std::atomic<bool> admitted{false};
    std::thread background([&] {
        const CompileMemory::Background admission(memory, Module / 2);
        admitted = admission.Admitted();
    });
    std::this_thread::sleep_for(50ms);
    const bool early = admitted.load();
    releaseForeground = true;
    foreground.join();
    background.join();
    Require(!early, "a background compile that fits beside a foreground compile only by using the reserve started");
    Require(admitted.load(), "a background compile that leaves the reserve once the foreground compile ended was not admitted");
}

void CheckForegroundIsNeverHeld() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{0}; }, 1ms, ModuleCost);
    int calls = 0;
    const auto result = memory.Compile(Module, "test", [&] { ++calls; return VK_SUCCESS; });
    Require(result == VK_SUCCESS && calls == 1 && memory.Retries() == 0, "a foreground compile did not run at once with no headroom");
}

void CheckBackgroundWaitsForForeground() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{ModuleCost * 3 / 2}; }, 1ms);
    std::atomic<bool> foregroundRunning{false};
    std::atomic<bool> releaseForeground{false};
    std::thread foreground([&] {
        static_cast<void>(memory.Compile(Module, "test", [&] {
            foregroundRunning = true;
            while (!releaseForeground) std::this_thread::sleep_for(1ms);
            return VK_SUCCESS;
        }));
    });
    WaitForGatedWorker([&] { return foregroundRunning.load(); }, releaseForeground, foreground, "the foreground compile never started");
    std::atomic<bool> admitted{false};
    std::thread background([&] {
        const CompileMemory::Background admission(memory, Module);
        admitted = admission.Admitted();
    });
    std::this_thread::sleep_for(50ms);
    const bool early = admitted.load();
    releaseForeground = true;
    foreground.join();
    background.join();
    Require(!early, "a background compile started while a foreground compile held the headroom it needed");
    Require(admitted.load(), "a background compile that fits once the foreground compile ended was not admitted");
}

void CheckBackgroundWaitsForHeadroom() {
    std::atomic<std::uint64_t> headroom{ModuleCost};
    CompileMemory memory([&] { return std::optional<std::uint64_t>{headroom.load()}; }, 1ms);
    const CompileMemory::Background first(memory, Module);
    Require(first.Admitted(), "the first background compile was held");
    std::atomic<bool> admitted{false};
    std::thread second([&] {
        const CompileMemory::Background admission(memory, Module);
        admitted = admission.Admitted();
    });
    std::this_thread::sleep_for(30ms);
    const bool early = admitted.load();
    headroom = ModuleCost * 2;
    second.join();
    Require(!early, "a second background compile started without headroom for both");
    Require(admitted.load(), "a background compile was not admitted once the headroom grew");
}

void CheckRetryWaitsForBackground() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{ModuleCost * 4}; }, 1ms, 0, {}, 60s);
    std::atomic<bool> backgroundHeld{false};
    std::atomic<bool> releaseBackground{false};
    std::thread background([&] {
        const CompileMemory::Background admission(memory, Module);
        backgroundHeld = admission.Admitted();
        while (!releaseBackground) std::this_thread::sleep_for(1ms);
    });
    WaitForGatedWorker([&] { return backgroundHeld.load(); }, releaseBackground, background, "the background compile was not admitted");
    std::atomic<int> calls{0};
    std::atomic<bool> releaseRetry{false};
    std::atomic<bool> retryFinished{false};
    std::atomic<VkResult> result{VK_NOT_READY};
    std::thread foreground([&] {
        result = memory.Compile(Module, "test", [&] {
            if (calls.fetch_add(1) == 0) return VK_ERROR_UNKNOWN;
            while (!releaseRetry) std::this_thread::sleep_for(1ms);
            retryFinished = true;
            return VK_SUCCESS;
        });
    });
    const bool retried = Eventually([&] { return memory.Retries() == 1; });
    std::atomic<bool> lateFinished{false};
    bool lateAdmitted = false;
    bool lateEarly = false;
    std::thread late([&] {
        const CompileMemory::Background admission(memory, 1);
        lateAdmitted = admission.Admitted();
        lateEarly = lateAdmitted && !retryFinished.load();
        lateFinished = true;
    });
    Eventually([&] { return lateFinished.load() || memory.BackgroundWaiting() == 1; });
    const bool lateWaited = memory.BackgroundWaiting() == 1;
    releaseBackground = true;
    background.join();
    releaseRetry = true;
    foreground.join();
    late.join();
    Require(retried, "a VK_ERROR_UNKNOWN foreground compile was not retried");
    Require(memory.DrainedRetries() == 1 && memory.ExpiredRetries() == 0, "the retry ran before background compiles drained");
    Require(lateWaited && !lateEarly && lateAdmitted, "a late background compile was not held until the retry finished");
    Require(calls.load() == 2 && result.load() == VK_SUCCESS, "the retried foreground compile did not succeed on its second attempt");
}

void CheckRetryAfterDrainTimeout() {
    constexpr auto timeout = 20ms;
    CompileMemory memory([] { return std::optional<std::uint64_t>{ModuleCost * 4}; }, 1ms, 0, {}, timeout);
    std::atomic<bool> backgroundHeld{false};
    std::atomic<bool> releaseBackground{false};
    std::thread background([&] {
        const CompileMemory::Background admission(memory, Module);
        backgroundHeld = admission.Admitted();
        while (!releaseBackground) std::this_thread::sleep_for(1ms);
    });
    WaitForGatedWorker([&] { return backgroundHeld.load(); }, releaseBackground, background, "the background compile was not admitted");
    int calls = 0;
    std::chrono::steady_clock::time_point failedAt, retriedAt;
    const auto result = memory.Compile(Module, "test", [&] {
        if (calls++ == 0) {
            failedAt = std::chrono::steady_clock::now();
            return VK_ERROR_UNKNOWN;
        }
        retriedAt = std::chrono::steady_clock::now();
        return VK_SUCCESS;
    });
    const auto held = memory.BackgroundInFlight();
    releaseBackground = true;
    background.join();
    Require(calls == 2 && result == VK_SUCCESS, "a foreground compile was not retried after the drain timeout");
    Require(held == 1 && memory.ExpiredRetries() == 1 && memory.DrainedRetries() == 0, "the retry did not record an expired drain while a background compile stayed held");
    Require(retriedAt - failedAt >= timeout, "the retry ran before the drain timeout elapsed");
}

void CheckRetryOnlyOnce() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{0}; }, 1ms);
    int calls = 0;
    auto result = memory.Compile(Module, "test", [&] { ++calls; return VK_ERROR_OUT_OF_HOST_MEMORY; });
    Require(result == VK_ERROR_OUT_OF_HOST_MEMORY && calls == 2 && memory.Retries() == 1, "a compile out of host memory twice was not tried exactly twice");
    calls = 0;
    result = memory.Compile(Module, "test", [&] { ++calls; return VK_ERROR_OUT_OF_DEVICE_MEMORY; });
    Require(result == VK_ERROR_OUT_OF_DEVICE_MEMORY && calls == 1 && memory.Retries() == 1, "a compile out of device memory was retried");
}

void CheckRetryWithBackgroundStillHeld() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{ModuleCost * 4}; });
    std::atomic<VkResult> result{VK_NOT_READY};
    int calls = 0;
    std::thread foreground;
    bool completed = false;
    {
        const CompileMemory::Background admission(memory, Module);
        Require(admission.Admitted(), "the background compile was not admitted");
        foreground = std::thread([&] {
            result = memory.Compile(Module, "test", [&] { return ++calls == 1 ? VK_ERROR_OUT_OF_HOST_MEMORY : VK_SUCCESS; });
        });
        completed = Eventually([&] { return result.load() != VK_NOT_READY; });
    }
    foreground.join();
    Require(completed && result == VK_SUCCESS && calls == 2, "the foreground compile did not retry while background still held its admission");
}

void CheckCgroupHeadroom() {
    const std::string root = "/fake-cgroup";
    std::map<std::string, std::uint64_t> files{
        {root + "/user.slice/app.scope/memory.current", 100},
        {root + "/user.slice/memory.max", 1000},
        {root + "/user.slice/memory.current", 800},
        {root + "/memory.max", 2000},
        {root + "/memory.current", 1500},
    };
    const auto readNumber = [&](const std::string& path) -> std::optional<std::uint64_t> {
        const auto found = files.find(path);
        if (found == files.end()) return std::nullopt;
        return found->second;
    };
    const auto headroom = [&] { return AgcDriver::CgroupHeadroom(root, "/user.slice/app.scope/", readNumber); };
    Require(headroom() == 200u, "an unlimited leaf hid its parent's available memory");
    files[root + "/user.slice/app.scope/memory.max"] = 250u;
    Require(headroom() == 150u, "a tighter leaf allowance was ignored");
    files[root + "/memory.current"] = 1950u;
    Require(headroom() == 50u, "a tighter root allowance was ignored");
    Require(AgcDriver::CgroupHeadroom(root, "/../outside", readNumber) == 50u, "the walk did not stay inside the mount root");
    files[root + "/memory.current"] = 2500u;
    Require(headroom() == 0u, "usage above the limit did not leave zero headroom");
    files.clear();
    Require(!headroom(), "a cgroup without readable limits reported headroom");
}

void CheckMountedCgroupHeadroom() {
    std::istringstream mounts("36 25 0:32 /container /cgroup\\040mount rw - cgroup2 cgroup rw\n"
        "37 25 0:32 /container2 /unrelated rw - cgroup2 cgroup rw\n");
    const std::map<std::string, std::uint64_t> files{
        {"/cgroup mount/work/memory.max", 250},
        {"/cgroup mount/work/memory.current", 200},
        {"/cgroup mount/memory.max", 2000},
        {"/cgroup mount/memory.current", 1500},
        {"/unrelated/memory.max", 100},
        {"/unrelated/memory.current", 100},
    };
    const auto readNumber = [&](const std::string& path) -> std::optional<std::uint64_t> {
        const auto found = files.find(path);
        if (found == files.end()) return std::nullopt;
        return found->second;
    };
    Require(AgcDriver::MountedCgroupHeadroom(mounts, "/container/work", readNumber) == 50u, "the cgroup subtree mount hid the tighter leaf allowance");
    const std::string inherited = "36 25 0:32 /.. /cgroup\\040mount rw - cgroup2 cgroup rw\n";
    std::istringstream mapped(inherited);
    Require(AgcDriver::MountedCgroupHeadroom(mapped, "/../work", readNumber) == 50u, "the inherited mount hid the matching leaf allowance");
    std::istringstream unresolved(inherited);
    Require(AgcDriver::MountedCgroupHeadroom(unresolved, "/work", readNumber) == 0u, "an unresolved inherited mount allowed a background compile");
    std::istringstream remounted(inherited + "37 25 0:32 / /cgroup\\040mount rw - cgroup2 cgroup rw\n");
    Require(AgcDriver::MountedCgroupHeadroom(remounted, "/work", readNumber) == 50u, "an inherited mount hid a matching namespace mount");
}

void CheckJobLimitDoesNotConsumeTheHostReserve() {
    auto jobRoom = ModuleCost;
    CompileMemory memory([] { return std::optional<std::uint64_t>{ModuleCost * 4}; }, 1ms, ModuleCost * 3, [&] { return std::optional<std::uint64_t>{jobRoom}; });
    {
        const CompileMemory::Background admission(memory, Module);
        Require(admission.Admitted(), "the host reserve was subtracted from the job allowance");
    }
    --jobRoom;
    const CompileMemory::Background admission(memory, Module);
    Require(!admission.Admitted(), "the job allowance did not constrain admission");
}

void CheckCompileInsideBackgroundRunsDirectly() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{ModuleCost}; }, 1ms);
    const CompileMemory::Background admission(memory, Module);
    int calls = 0;
    const auto result = memory.Compile(Module, "test", [&] { ++calls; return VK_ERROR_UNKNOWN; });
    Require(result == VK_ERROR_UNKNOWN && calls == 1 && memory.Retries() == 0, "a background compile waited on itself to retry");
}

void CheckIdleReleasesTheAdmission() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{ModuleCost}; }, 1ms);
    const CompileMemory::Background admission(memory, Module);
    {
        const CompileMemory::Idle idle;
        Require(memory.BackgroundInFlight() == 0, "a background compile waiting on another build still counts as in flight");
        const CompileMemory::Background other(memory, Module);
        Require(other.Admitted(), "the headroom of an idle background compile was not available");
    }
    Require(memory.BackgroundInFlight() == 1, "a background compile was not counted again after its wait");
}

void CheckHostHeadroom() {
#if defined(_WIN32) || defined(__linux__)
    const auto headroom = AgcDriver::HostCompileHeadroom();
    Require(headroom.has_value(), "the host reports no memory headroom");
#endif
}

}

int main() {
    try {
        CheckLimitPolicy();
        CheckSharedLimit();
        CheckZeroLimitRunsOneAtATime();
        CheckLargerHoldRunsAlone();
        CheckWaitingLargerHoldKeepsNewHoldsOut();
        CheckEstimate();
        CheckUnknownHeadroomAdmits();
        CheckBackgroundThatFitsAlonePasses();
        CheckBackgroundThatNeverFitsIsSkipped();
        CheckBackgroundLeavesTheReserve();
        CheckBackgroundBesideForegroundLeavesTheReserve();
        CheckForegroundIsNeverHeld();
        CheckBackgroundWaitsForForeground();
        CheckBackgroundWaitsForHeadroom();
        CheckRetryWaitsForBackground();
        CheckRetryAfterDrainTimeout();
        CheckRetryOnlyOnce();
        CheckRetryWithBackgroundStillHeld();
        CheckCgroupHeadroom();
        CheckMountedCgroupHeadroom();
        CheckJobLimitDoesNotConsumeTheHostReserve();
        CheckCompileInsideBackgroundRunsDirectly();
        CheckIdleReleasesTheAdmission();
        CheckHostHeadroom();
        std::cout << "compile budget tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
