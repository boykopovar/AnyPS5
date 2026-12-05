#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;
using AgcDriver::BackgroundCompileBuildsFor;
using AgcDriver::BackgroundCompileLimitFor;
using AgcDriver::CgroupHeadroom;
using AgcDriver::CompileBudget;
using AgcDriver::CompileMemory;
using AgcDriver::CompileReserveFor;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

constexpr std::uint64_t MiB = std::uint64_t{1} << 20u;
constexpr std::uint64_t GiB = std::uint64_t{1} << 30u;

bool Eventually(const std::function<bool()>& condition) {
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!condition()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(1ms);
    }
    return true;
}

void WaitUntil(const std::function<bool()>& condition, const std::string& message) {
    Require(Eventually(condition), message);
}

bool ObservedBackgroundWait(CompileMemory& memory, const std::atomic<bool>& done) {
    return Eventually([&] { return done.load() || memory.BackgroundWaiting() != 0; }) && memory.BackgroundWaiting() != 0;
}

void WaitForGatedWorker(const std::function<bool()>& condition, std::atomic<bool>& release, std::thread& worker, const std::string& message) {
    const bool ready = Eventually(condition);
    if (!ready) {
        release = true;
        worker.join();
    }
    Require(ready, message);
}

void CheckLimitPolicy() {
    Require(!BackgroundCompileLimitFor(nullptr).has_value(), "an unset APS5_BACKGROUND_COMPILE_KIB set a byte limit");
    Require(!BackgroundCompileLimitFor("").has_value(), "an empty APS5_BACKGROUND_COMPILE_KIB set a byte limit");
    Require(BackgroundCompileLimitFor("16") == 16u * 1024u, "APS5_BACKGROUND_COMPILE_KIB=16 is not 16 KiB");
    Require(BackgroundCompileLimitFor("0") == 0u, "APS5_BACKGROUND_COMPILE_KIB=0 leaves room");
    for (const char* rejected : {"-1", "abc", "16k", " 16", "+16", "18014398509481984", "99999999999999999999999"}) Require(!BackgroundCompileLimitFor(rejected).has_value(), std::string("APS5_BACKGROUND_COMPILE_KIB=") + rejected + " set a byte limit");
    Require(BackgroundCompileLimitFor("18014398509481983") == std::uint64_t{18014398509481983u} * 1024u, "the largest APS5_BACKGROUND_COMPILE_KIB that fits in bytes was not taken");
}

void CheckBuildCountPolicy() {
    Require(BackgroundCompileBuildsFor(nullptr, 32) == 3, "an unset APS5_BACKGROUND_COMPILE_BUILDS allowed " + std::to_string(BackgroundCompileBuildsFor(nullptr, 32)) + " builds on 32 hardware threads, not 3");
    Require(BackgroundCompileBuildsFor("", 32) == 3, "an empty APS5_BACKGROUND_COMPILE_BUILDS did not take the default of 3");
    Require(BackgroundCompileBuildsFor(nullptr, 8) == 2, "an unset APS5_BACKGROUND_COMPILE_BUILDS on 8 hardware threads did not allow a quarter of them");
    Require(BackgroundCompileBuildsFor(nullptr, 3) == 1 && BackgroundCompileBuildsFor(nullptr, 0) == 1, "a host with fewer than four hardware threads allowed no build or more than one");
    Require(BackgroundCompileBuildsFor("5", 8) == 5, "APS5_BACKGROUND_COMPILE_BUILDS=5 did not allow five builds");
    Require(BackgroundCompileBuildsFor("0", 32) == 1, "APS5_BACKGROUND_COMPILE_BUILDS=0 allowed no build");
    Require(BackgroundCompileBuildsFor("4294967295", 32) == 4294967295u, "the largest APS5_BACKGROUND_COMPILE_BUILDS was not taken");
    for (const char* rejected : {"-1", "-0", "three", "3 ", "0x3", "4294967296", "18446744073709551617"}) Require(BackgroundCompileBuildsFor(rejected, 32) == 3, std::string("APS5_BACKGROUND_COMPILE_BUILDS=") + rejected + " allowed " + std::to_string(BackgroundCompileBuildsFor(rejected, 32)) + " builds instead of the default of 3");
}

void CheckReservePolicy() {
    Require(CompileReserveFor(0, nullptr) == 0u, "no installed memory and no APS5_COMPILE_RESERVE_MB reserved memory");
    Require(CompileReserveFor(0, "8192") == 8 * GiB, "APS5_COMPILE_RESERVE_MB=8192 is not 8 GiB");
    Require(CompileReserveFor(64 * GiB, nullptr) == 8 * GiB, "no configured reserve did not keep an eighth of installed memory");
    Require(CompileReserveFor(64 * GiB, "10240") == 10 * GiB, "APS5_COMPILE_RESERVE_MB=10240 on a 64 GiB host kept " + std::to_string(CompileReserveFor(64 * GiB, "10240") / MiB) + " MiB free, not 10240");
    Require(CompileReserveFor(128 * GiB, "10240") == 16 * GiB, "a configured reserve below an eighth of installed memory lowered the reserve");
    Require(CompileReserveFor(0, "17592186044415") == std::uint64_t{17592186044415u} << 20u, "the largest APS5_COMPILE_RESERVE_MB that fits in bytes was not taken");
    for (const char* rejected : {"-1", "-10240", "10G", "1e4", "17592186044416", "99999999999999999999999"}) Require(CompileReserveFor(64 * GiB, rejected) == 8 * GiB, std::string("APS5_COMPILE_RESERVE_MB=") + rejected + " reserved " + std::to_string(CompileReserveFor(64 * GiB, rejected) / MiB) + " MiB instead of an eighth of installed memory");
}

void CheckEstimate() {
    Require(CompileMemory::EstimateHostBytes(0) == 128 * MiB, "an empty module is not charged the 128 MiB every build takes");
    Require(CompileMemory::EstimateHostBytes(6659472u) >= 2800000000ull, "the estimate for the 6.66 MB module is below the 2.8 GB NVVM measured");
    Require(CompileMemory::EstimateHostBytes(1597920u * 4u) >= std::uint64_t{2950} * MiB, "the estimate for a 1.6 M-word module is below the 2,950 MiB one build was measured at");
}

constexpr std::uint64_t Giant = 1597920u * 4u;

struct Builds {
    std::atomic<unsigned> running{0};
    std::atomic<unsigned> most{0};
    std::atomic<unsigned> skipped{0};
    std::atomic<bool> release{false};
    std::vector<std::thread> threads;

    Builds(CompileBudget& budget, CompileMemory& memory, unsigned count, std::uint64_t spirvBytes) {
        for (unsigned index = 0; index < count; ++index) {
            threads.emplace_back([&, spirvBytes] {
                const CompileBudget::Hold hold(budget, spirvBytes);
                const CompileMemory::Background admission(memory, spirvBytes);
                if (!admission.Admitted()) {
                    ++skipped;
                    return;
                }
                const auto now = running.fetch_add(1) + 1;
                auto seen = most.load();
                while (seen < now && !most.compare_exchange_weak(seen, now)) {}
                while (!release) std::this_thread::sleep_for(1ms);
                running.fetch_sub(1);
            });
        }
    }

    ~Builds() {
        release = true;
        for (auto& thread : threads) thread.join();
    }
};

void CheckGiantsLeaveRoomForOneAtUse() {
    const auto cost = CompileMemory::EstimateHostBytes(Giant);
    const auto reserve = 10 * GiB;
    CompileMemory memory([] { return std::optional<std::uint64_t>{17 * GiB + 512 * MiB}; }, 1ms, reserve);
    CompileBudget budget(std::nullopt, 3);
    const Builds builds(budget, memory, 3, Giant);
    WaitUntil([&] { return builds.running >= 1; }, "no 1.6 M-word giant started with 17.5 GiB free above a 10 GiB reserve");
    std::this_thread::sleep_for(100ms);
    Require(builds.running == 1, std::to_string(builds.running.load()) + " 1.6 M-word giants of " + std::to_string(cost / MiB) + " MiB ran with 17.5 GiB free and a 10 GiB reserve, leaving no room for one more needed at use");
}

void CheckFirstBuildKeepsTheReserve() {
    const auto cost = CompileMemory::EstimateHostBytes(Giant);
    const auto reserve = 10 * GiB;
    {
        CompileMemory memory([&] { return std::optional<std::uint64_t>{reserve + 2 * cost - 1}; }, 1ms, reserve);
        CompileBudget budget(std::nullopt, 3);
        const CompileBudget::Hold hold(budget, Giant);
        const CompileMemory::Background admission(memory, Giant);
        Require(!admission.Admitted() && memory.Skipped() == 1, "a first giant that leaves the reserve but no room for a giant at use was not skipped");
    }
    CompileMemory memory([&] { return std::optional<std::uint64_t>{reserve + 2 * cost}; }, 1ms, reserve);
    CompileBudget budget(std::nullopt, 3);
    const CompileBudget::Hold hold(budget, Giant);
    const CompileMemory::Background admission(memory, Giant);
    Require(admission.Admitted(), "a first giant that leaves the reserve and room for a giant at use was skipped");
}

void CheckGiantsByFreeMemory() {
    const auto cost = CompileMemory::EstimateHostBytes(Giant);
    const auto reserve = 10 * GiB;
    std::atomic<std::uint64_t> free{reserve + 4 * cost - 1};
    CompileMemory memory([&] { return std::optional<std::uint64_t>{free.load()}; }, 1ms, reserve);
    CompileBudget budget(std::nullopt, 3);
    const Builds builds(budget, memory, 5, Giant);
    WaitUntil([&] { return builds.running >= 2; }, "two giants did not start with room for two, the one at use and the reserve");
    std::this_thread::sleep_for(100ms);
    const unsigned shortOfThree = builds.running.load();
    free = reserve + 8 * cost;
    WaitUntil([&] { return builds.running >= 3; }, "a third giant did not start once free memory covered it");
    std::this_thread::sleep_for(100ms);
    const unsigned withRoom = builds.running.load();
    Require(shortOfThree == 2, std::to_string(shortOfThree) + " giants ran while free memory covered the reserve, two estimates and one at use but one byte less than three");
    Require(withRoom == 3 && budget.PeakBuilds() == 3, std::to_string(withRoom) + " giants ran with room for seven under the default of 3");
    Require(builds.skipped == 0, "a giant was skipped while others were running");
}

void CheckLargestSeenIsKeptForUse() {
    const auto giant = CompileMemory::EstimateHostBytes(Giant);
    const auto small = CompileMemory::EstimateHostBytes(MiB);
    const auto reserve = 10 * GiB;
    {
        CompileMemory memory([&] { return std::optional<std::uint64_t>{reserve + giant + small - 1}; }, 1ms, reserve);
        static_cast<void>(memory.Compile(Giant, "test", [] { return VK_SUCCESS; }));
        const CompileMemory::Background admission(memory, MiB);
        Require(!admission.Admitted(), "a small build ahead started with no room left for a giant like the one built at use before it");
    }
    CompileMemory memory([&] { return std::optional<std::uint64_t>{reserve + giant + small}; }, 1ms, reserve);
    static_cast<void>(memory.Compile(Giant, "test", [] { return VK_SUCCESS; }));
    const CompileMemory::Background admission(memory, MiB);
    Require(admission.Admitted(), "a small build ahead was held although it left room for the largest build at use and the reserve");
}

void CheckConcurrentUseIsKeptForUse() {
    const auto cost = CompileMemory::EstimateHostBytes(MiB);
    const auto reserve = 10 * GiB;
    const auto run = [&](std::uint64_t free) {
        CompileMemory memory([free] { return std::optional<std::uint64_t>{free}; }, 1ms, reserve);
        std::atomic<int> running{0};
        std::atomic<bool> release{false};
        std::vector<std::thread> compiles;
        for (int index = 0; index < 2; ++index) {
            compiles.emplace_back([&] {
                static_cast<void>(memory.Compile(MiB, "test", [&] {
                    ++running;
                    while (!release) std::this_thread::sleep_for(1ms);
                    return VK_SUCCESS;
                }));
            });
        }
        const bool concurrent = Eventually([&] { return running == 2; });
        release = true;
        for (auto& compile : compiles) compile.join();
        Require(concurrent, "two compiles at use never ran at once");
        const CompileMemory::Background admission(memory, MiB);
        return admission.Admitted();
    };
    Require(!run(reserve + 3 * cost - 1), "a build ahead started with no room left for two compiles at use like the two that ran at once before it");
    Require(run(reserve + 3 * cost), "a build ahead was held although it left room for the two compiles at use seen at once and the reserve");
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

void CheckBuildCountLimit() {
    CompileBudget budget(std::nullopt, 3);
    const auto most = MostHeldAtOnce(budget, std::vector<std::uint64_t>(8, 1));
    Require(most <= 3 && budget.PeakBuilds() <= 3, "eight builds under a three-build limit ran " + std::to_string(budget.PeakBuilds()) + " at once");
    Require(budget.PeakBuilds() >= 2, "eight builds under a three-build limit never overlapped");
    CompileBudget none(std::nullopt, 0);
    Require(MostHeldAtOnce(none, std::vector<std::uint64_t>(3, 1)) == 1, "a budget of no builds did not run them one at a time");
}

void CheckHoldsStartInOrder() {
    CompileBudget budget(std::nullopt, 1);
    std::atomic<bool> firstHeld{false};
    std::atomic<bool> releaseFirst{false};
    std::atomic<int> entries{0};
    std::atomic<int> earlier{-1};
    std::atomic<int> later{-1};
    std::thread first([&] {
        const CompileBudget::Hold hold(budget, 1);
        firstHeld = true;
        while (!releaseFirst) std::this_thread::sleep_for(1ms);
    });
    WaitForGatedWorker([&] { return firstHeld.load(); }, releaseFirst, first, "the first build never started");
    std::thread second([&] {
        const CompileBudget::Hold hold(budget, 4 * GiB);
        earlier = entries++;
        std::this_thread::sleep_for(10ms);
    });
    const bool secondWaited = Eventually([&] { return budget.Waiting() == 1; });
    std::thread third([&] {
        const CompileBudget::Hold hold(budget, 1);
        later = entries++;
    });
    const bool thirdWaited = Eventually([&] { return budget.Waiting() == 2; });
    releaseFirst = true;
    first.join();
    second.join();
    third.join();
    Require(secondWaited, "the second build never waited");
    Require(thirdWaited, "the third build never waited");
    Require(earlier == 0 && later == 1, "a build that asked later started before one that waited for the slot first");
}

void CheckIdleGivesBackTheSlot() {
    CompileBudget budget(std::nullopt, 1);
    const CompileBudget::Hold hold(budget, 1);
    std::atomic<bool> otherRan{false};
    {
        const CompileBudget::Idle idle;
        Require(budget.Running() == 0, "a build waiting on another thread's build still took its background slot");
        std::thread other([&] {
            const CompileBudget::Hold inner(budget, 1);
            otherRan = true;
        });
        other.join();
    }
    Require(otherRan, "a build could not start while the only slot's holder waited on another build");
    Require(budget.Running() == 1, "a build was not counted again after its wait");
    std::thread none([] { const CompileBudget::Idle idle; });
    none.join();
    Require(budget.Running() == 1, "an idle wait on a thread with no build changed the count");
}

void CheckThrowingHeadroomLeavesNothingBehind() {
    CompileBudget budget(std::nullopt, 1);
    CompileMemory memory([]() -> std::optional<std::uint64_t> { throw std::runtime_error("the free memory could not be read"); }, 1ms);
    std::atomic<bool> releaseFirst{false};
    std::atomic<bool> firstHeld{false};
    std::thread first([&] {
        const CompileBudget::Hold hold(budget, 1);
        firstHeld = true;
        while (!releaseFirst) std::this_thread::sleep_for(1ms);
    });
    WaitForGatedWorker([&] { return firstHeld.load(); }, releaseFirst, first, "the first build never started");
    std::atomic<bool> threw{false};
    std::thread failing([&] {
        try {
            const CompileBudget::Hold hold(budget, 1);
            const CompileMemory::Background admission(memory, MiB);
        } catch (const std::runtime_error&) {
            threw = true;
        }
    });
    const bool failingWaited = Eventually([&] { return budget.Waiting() == 1; });
    releaseFirst = true;
    first.join();
    failing.join();
    Require(failingWaited, "the failing build never waited for the slot");
    Require(threw, "a headroom read that threw was swallowed");
    Require(budget.Running() == 0 && budget.Waiting() == 0 && memory.BackgroundInFlight() == 0, "a build whose headroom read threw left " + std::to_string(budget.Running()) + " running, " + std::to_string(budget.Waiting()) + " waiting and " + std::to_string(memory.BackgroundInFlight()) + " in flight");
    std::atomic<bool> nextRan{false};
    std::thread next([&] {
        const CompileBudget::Hold hold(budget, 1);
        nextRan = true;
    });
    const bool started = Eventually([&] { return nextRan.load(); });
    next.join();
    Require(started, "a build could not start after one whose headroom read threw");
}

std::optional<std::uint64_t> HeadroomIn(const std::map<std::string, std::string>& files, const std::string& leaf) {
    return CgroupHeadroom("/cg", leaf, [&](const std::string& path) -> std::optional<std::uint64_t> {
        const auto found = files.find(path);
        if (found == files.end() || found->second == "max") return std::nullopt;
        return std::stoull(found->second);
    });
}

void CheckCgroupHeadroom() {
    const std::map<std::string, std::string> unlimitedLeaf{
        {"/cg/user.slice/app.scope/memory.max", "max"}, {"/cg/user.slice/app.scope/memory.high", "max"}, {"/cg/user.slice/app.scope/memory.current", "100"},
        {"/cg/user.slice/memory.max", "1000"}, {"/cg/user.slice/memory.high", "max"}, {"/cg/user.slice/memory.current", "400"}};
    Require(HeadroomIn(unlimitedLeaf, "/user.slice/app.scope") == 600u, "an unlimited scope under a limited slice did not take the slice's room");
    Require(HeadroomIn(unlimitedLeaf, "/user.slice/app.scope/") == 600u, "a trailing slash in the cgroup path changed the room");
    const std::map<std::string, std::string> tighterParent{
        {"/cg/a/b/memory.max", "5000"}, {"/cg/a/b/memory.current", "100"},
        {"/cg/a/memory.max", "1000"}, {"/cg/a/memory.current", "800"}};
    Require(HeadroomIn(tighterParent, "/a/b") == 200u, "a looser leaf limit hid its parent's tighter room");
    const std::map<std::string, std::string> unreadableLeaf{{"/cg/a/memory.max", "1000"}, {"/cg/a/memory.current", "250"}};
    Require(HeadroomIn(unreadableLeaf, "/a/b") == 750u, "an unreadable level stopped the walk before a limited parent");
    const std::map<std::string, std::string> highOnly{{"/cg/a/memory.max", "max"}, {"/cg/a/memory.high", "300"}, {"/cg/a/memory.current", "100"}};
    Require(HeadroomIn(highOnly, "/a") == 200u, "memory.high was not counted as a limit");
    const std::map<std::string, std::string> over{{"/cg/a/memory.max", "1000"}, {"/cg/a/memory.current", "1500"}};
    Require(HeadroomIn(over, "/a") == 0u, "a cgroup over its limit did not leave zero room");
    Require(!HeadroomIn(unlimitedLeaf, "/").has_value(), "the root cgroup without limit files gave a room");
    const std::map<std::string, std::string> limitedRoot{{"/cg/memory.max", "4000"}, {"/cg/memory.current", "1000"}};
    Require(HeadroomIn(limitedRoot, "/") == 3000u, "a namespace root with a limit was not read");
    Require(HeadroomIn(limitedRoot, "/../outside/app.scope") == 3000u, "a path outside the cgroup namespace was not read from the mount root");
    Require(!HeadroomIn({}, "/a/b").has_value(), "no readable limit gave a room instead of none");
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

void CheckCancelledBudgetWait() {
    CompileBudget budget(100);
    std::atomic<bool> done{false};
    bool admitted = false;
    bool waited = false;
    bool cancelledWhileHeld = false;
    std::jthread waiter;
    {
        const CompileBudget::Hold running(budget, 100);
        waiter = std::jthread([&](std::stop_token stop) {
            const CompileBudget::Hold hold(budget, 10, stop);
            admitted = hold.Admitted();
            done = true;
        });
        waited = Eventually([&] { return budget.Waiting() == 1; });
        waiter.request_stop();
        cancelledWhileHeld = Eventually([&] { return done.load(); });
    }
    waiter.join();
    Require(waited && cancelledWhileHeld && !admitted, "a cancelled compiler waited for the active budget holder");
    Require(budget.Waiting() == 0 && budget.Running() == 0, "a cancelled compiler left budget accounting behind");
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

constexpr std::uint64_t Module = 1u << 20u;
const std::uint64_t ModuleCost = CompileMemory::EstimateHostBytes(Module);

void CheckUnknownHeadroomUsesWorkerLimit() {
    CompileBudget budget(std::nullopt, 1);
    CompileMemory memory([] { return std::optional<std::uint64_t>{}; }, 1ms, ModuleCost);
    std::thread second;
    bool secondAdmitted = false;
    bool secondWaited = false;
    {
        const CompileBudget::Hold hold(budget, Module);
        const CompileMemory::Background first(memory, Module);
        Require(first.Admitted() && memory.BackgroundInFlight() == 1, "unknown headroom blocked the first background compile");
        second = std::thread([&] {
            const CompileBudget::Hold hold(budget, Module);
            const CompileMemory::Background admission(memory, Module);
            secondAdmitted = admission.Admitted();
        });
        secondWaited = Eventually([&] { return budget.Waiting() == 1; });
    }
    second.join();
    Require(secondWaited && budget.PeakBuilds() == 1, "unknown headroom bypassed the background worker limit");
    Require(secondAdmitted && memory.Skipped() == 0, "unknown headroom refused a background compile that acquired a worker slot");
}

void CheckBackgroundThatFitsAlonePasses() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{2 * ModuleCost}; }, 1ms);
    const CompileMemory::Background admission(memory, Module);
    Require(admission.Admitted(), "a background compile whose estimate and room for one like it at use equal the headroom was held");
}

void CheckBackgroundThatNeverFitsIsSkipped() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{2 * ModuleCost - 1}; }, 1ms);
    const CompileMemory::Background admission(memory, Module);
    Require(!admission.Admitted() && memory.Skipped() == 1 && memory.BackgroundInFlight() == 0, "a background compile that leaves no room for one like it at use with nothing in flight was not skipped");
}

void CheckRefusedBuildDoesNotRaiseTheEstimate() {
    auto headroom = 3 * ModuleCost;
    CompileMemory memory([&] { return std::optional<std::uint64_t>{headroom}; }, 1ms, ModuleCost);
    {
        const CompileMemory::Background oversized(memory, Giant);
        Require(!oversized.Admitted(), "the oversized build was admitted");
    }
    {
        const CompileMemory::Background small(memory, Module);
        Require(small.Admitted(), "a refused build raised the estimate for a later build");
    }
    headroom = ModuleCost + 2 * CompileMemory::EstimateHostBytes(Giant);
    {
        const CompileMemory::Background large(memory, Giant);
        Require(large.Admitted(), "the large build did not fit once headroom grew");
    }
    headroom = 3 * ModuleCost;
    const CompileMemory::Background small(memory, Module);
    Require(!small.Admitted(), "a successful large admission did not raise the estimate for first use");
}

void CheckBackgroundLeavesTheReserve() {
    const std::uint64_t reserve = ModuleCost * 2;
    CompileMemory tight([&] { return std::optional<std::uint64_t>{2 * ModuleCost + reserve - 1}; }, 1ms, reserve);
    const CompileMemory::Background skipped(tight, Module);
    Require(!skipped.Admitted() && tight.Skipped() == 1, "a background compile that would use the reserve with nothing in flight was not skipped");
    CompileMemory exact([&] { return std::optional<std::uint64_t>{2 * ModuleCost + reserve}; }, 1ms, reserve);
    const CompileMemory::Background admitted(exact, Module);
    Require(admitted.Admitted(), "a background compile that leaves exactly the reserve was held");
    const auto unavailable = [] { return std::optional<std::uint64_t>{}; };
    CompileMemory unknown(unavailable, 1ms, reserve);
    const CompileMemory::Background admittedWithoutMeasurement(unknown, Module);
    Require(admittedWithoutMeasurement.Admitted(), "background compilation with a reserve needed a host measurement");
    CompileMemory noReserve(unavailable, 1ms);
    const CompileMemory::Background allowed(noReserve, Module);
    Require(allowed.Admitted(), "background compilation with no reserve needed a host measurement");
    CompileMemory starved([&] { return std::optional<std::uint64_t>{reserve - 1}; }, 1ms, reserve);
    const CompileMemory::Background empty(starved, 0);
    Require(!empty.Admitted(), "a background compile was admitted with less headroom than the reserve");
}

void CheckBackgroundBesideForegroundLeavesTheReserve() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{ModuleCost * 3}; }, 1ms, ModuleCost);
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
    std::atomic<bool> done{false};
    std::thread background([&] {
        const CompileMemory::Background admission(memory, Module / 2);
        admitted = admission.Admitted();
        done = true;
    });
    const bool waited = ObservedBackgroundWait(memory, done);
    releaseForeground = true;
    foreground.join();
    background.join();
    Require(waited, "a background compile did not wait for the foreground compile to free the reserve");
    Require(admitted.load(), "a background compile that leaves the reserve once the foreground compile ended was not admitted");
}

void CheckForegroundIsNeverHeld() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{0}; }, 1ms, ModuleCost);
    int calls = 0;
    const auto result = memory.Compile(Module, "test", [&] { ++calls; return VK_SUCCESS; });
    Require(result == VK_SUCCESS && calls == 1 && memory.Retries() == 0, "a foreground compile did not run at once with no headroom");
}

void CheckBackgroundWaitsForForeground() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{ModuleCost * 5 / 2}; }, 1ms);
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
    std::atomic<bool> done{false};
    std::thread background([&] {
        const CompileMemory::Background admission(memory, Module);
        admitted = admission.Admitted();
        done = true;
    });
    const bool waited = ObservedBackgroundWait(memory, done);
    releaseForeground = true;
    foreground.join();
    background.join();
    Require(waited, "a background compile did not wait for the foreground compile's headroom");
    Require(admitted.load(), "a background compile that fits once the foreground compile ended was not admitted");
}

void CheckBackgroundWaitsForHeadroom() {
    std::atomic<std::uint64_t> headroom{2 * ModuleCost};
    CompileMemory memory([&] { return std::optional<std::uint64_t>{headroom.load()}; }, 1ms);
    std::atomic<bool> admitted{false};
    std::atomic<bool> done{false};
    std::jthread second;
    bool waited = false;
    bool finishedWithFirstHeld = false;
    {
        const CompileMemory::Background first(memory, Module);
        Require(first.Admitted(), "the first background compile was held");
        second = std::jthread([&](std::stop_token stop) {
            const CompileMemory::Background admission(memory, Module, stop);
            admitted = admission.Admitted();
            done = true;
        });
        waited = ObservedBackgroundWait(memory, done);
        headroom = ModuleCost * 3;
        finishedWithFirstHeld = Eventually([&] { return done.load(); });
    }
    if (!finishedWithFirstHeld) second.request_stop();
    second.join();
    Require(waited, "a second background compile did not wait for headroom for both and one at use");
    Require(finishedWithFirstHeld && admitted, "a background compile did not finish after headroom grew with the first build still held");
}

void CheckRetryWaitsForBackground() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{ModuleCost * 4}; }, 1ms);
    std::atomic<bool> backgroundHeld{false};
    std::atomic<bool> releaseBackground{false};
    std::thread background([&] {
        const CompileMemory::Background admission(memory, Module);
        backgroundHeld = admission.Admitted();
        while (!releaseBackground) std::this_thread::sleep_for(1ms);
    });
    WaitForGatedWorker([&] { return backgroundHeld.load(); }, releaseBackground, background, "the background compile was not admitted");
    int calls = 0;
    std::chrono::steady_clock::time_point failedAt, retryStartedAt;
    bool backgroundHeldAtRetry = false;
    std::atomic<bool> retryStarted{false};
    std::atomic<bool> releaseRetry{false};
    VkResult result = VK_NOT_READY;
    std::thread foreground([&] {
        result = memory.Compile(Module, "test", [&] {
            if (calls++ == 0) {
                failedAt = std::chrono::steady_clock::now();
                return VK_ERROR_UNKNOWN;
            }
            retryStartedAt = std::chrono::steady_clock::now();
            backgroundHeldAtRetry = memory.BackgroundInFlight() != 0;
            retryStarted = true;
            while (!releaseRetry) std::this_thread::sleep_for(1ms);
            return VK_SUCCESS;
        });
    });
    const bool retried = Eventually([&] { return memory.Retries() == 1; });
    releaseBackground = true;
    background.join();
    const bool retryEntered = Eventually([&] { return retryStarted.load(); });
    std::atomic<bool> lateAdmitted{false};
    std::atomic<bool> lateFinished{false};
    std::thread late([&] {
        const CompileMemory::Background admission(memory, 1);
        lateAdmitted = admission.Admitted();
        lateFinished = true;
    });
    Eventually([&] { return lateFinished.load() || memory.BackgroundWaiting() == 1; });
    const bool lateWaited = memory.BackgroundWaiting() == 1;
    releaseRetry = true;
    foreground.join();
    late.join();
    Require(retried && retryEntered, "a VK_ERROR_UNKNOWN foreground compile was not retried");
    Require(!backgroundHeldAtRetry || retryStartedAt - failedAt >= CompileMemory::RetryDrainTimeout, "the retry ran before background compiles drained or the drain timeout elapsed");
    Require(lateWaited, "a late background compile did not wait while the retry callback ran");
    Require(calls == 2 && result == VK_SUCCESS, "the retried foreground compile did not succeed on its second attempt");
    Require(lateAdmitted, "the late background compile was not admitted after the retry");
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

void CheckCgroupChangingLimits() {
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
    auto jobRoom = ModuleCost * 2;
    CompileMemory memory([] { return std::optional<std::uint64_t>{ModuleCost * 5}; }, 1ms, ModuleCost * 3, [&] { return std::optional<std::uint64_t>{jobRoom}; });
    {
        const CompileMemory::Background admission(memory, Module);
        Require(admission.Admitted(), "the host reserve was subtracted from the job allowance");
    }
    --jobRoom;
    const CompileMemory::Background admission(memory, Module);
    Require(!admission.Admitted(), "the job allowance did not constrain admission");
}

void CheckUnknownHostHeadroomStillHonorsTheJobLimit() {
    auto jobRoom = ModuleCost * 2 - 1;
    CompileMemory memory([] { return std::optional<std::uint64_t>{}; }, 1ms, ModuleCost, [&] { return std::optional<std::uint64_t>{jobRoom}; });
    {
        const CompileMemory::Background admission(memory, Module);
        Require(!admission.Admitted(), "unknown host headroom bypassed a measured job allowance");
    }
    ++jobRoom;
    const CompileMemory::Background admission(memory, Module);
    Require(admission.Admitted(), "unknown host headroom blocked a compile that fit in the measured job allowance");
}

void CheckCompileInsideBackgroundRunsDirectly() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{2 * ModuleCost}; }, 1ms);
    const CompileMemory::Background admission(memory, Module);
    Require(admission.Admitted(), "the background compile was not admitted");
    int calls = 0;
    const auto result = memory.Compile(Module, "test", [&] { ++calls; return VK_ERROR_UNKNOWN; });
    Require(result == VK_ERROR_UNKNOWN && calls == 1 && memory.Retries() == 0, "a background compile waited on itself to retry");
}

void CheckIdleReleasesTheAdmission() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{2 * ModuleCost}; }, 1ms);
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
    if (headroom.has_value()) Require(AgcDriver::InstalledHostMemory() >= *headroom, "the host reports more free memory than it has installed");
#endif
}

}

int main() {
    try {
        CheckLimitPolicy();
        CheckBuildCountPolicy();
        CheckReservePolicy();
        CheckEstimate();
        CheckGiantsLeaveRoomForOneAtUse();
        CheckFirstBuildKeepsTheReserve();
        CheckGiantsByFreeMemory();
        CheckLargestSeenIsKeptForUse();
        CheckConcurrentUseIsKeptForUse();
        CheckBuildCountLimit();
        CheckHoldsStartInOrder();
        CheckIdleGivesBackTheSlot();
        CheckThrowingHeadroomLeavesNothingBehind();
        CheckCgroupHeadroom();
        CheckSharedLimit();
        CheckZeroLimitRunsOneAtATime();
        CheckLargerHoldRunsAlone();
        CheckWaitingLargerHoldKeepsNewHoldsOut();
        CheckCancelledBudgetWait();
        CheckUnknownHeadroomUsesWorkerLimit();
        CheckBackgroundThatFitsAlonePasses();
        CheckBackgroundThatNeverFitsIsSkipped();
        CheckRefusedBuildDoesNotRaiseTheEstimate();
        CheckBackgroundLeavesTheReserve();
        CheckBackgroundBesideForegroundLeavesTheReserve();
        CheckForegroundIsNeverHeld();
        CheckBackgroundWaitsForForeground();
        CheckBackgroundWaitsForHeadroom();
        CheckRetryWaitsForBackground();
        CheckRetryOnlyOnce();
        CheckRetryWithBackgroundStillHeld();
        CheckCgroupChangingLimits();
        CheckMountedCgroupHeadroom();
        CheckJobLimitDoesNotConsumeTheHostReserve();
        CheckUnknownHostHeadroomStillHonorsTheJobLimit();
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
