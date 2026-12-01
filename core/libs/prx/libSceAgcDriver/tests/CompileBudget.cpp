#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include <atomic>
#include <functional>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;
using AgcDriver::BackgroundCompileLimitFor;
using AgcDriver::BackgroundCompileMemoryFor;
using AgcDriver::CgroupHeadroomUnder;
using AgcDriver::CompileBudget;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

constexpr std::uint64_t MiB = std::uint64_t{1} << 20u;
constexpr std::uint64_t GiB = std::uint64_t{1} << 30u;

void CheckLimitPolicy() {
    Require(!BackgroundCompileLimitFor(nullptr).has_value(), "an unset APS5_BACKGROUND_COMPILE_KIB set a byte limit");
    Require(!BackgroundCompileLimitFor("").has_value(), "an empty APS5_BACKGROUND_COMPILE_KIB set a byte limit");
    Require(BackgroundCompileLimitFor("16") == 16u * 1024u, "APS5_BACKGROUND_COMPILE_KIB=16 is not 16 KiB");
    Require(BackgroundCompileLimitFor("0") == 0u, "APS5_BACKGROUND_COMPILE_KIB=0 leaves room");
}

void CheckMemoryPolicy() {
    const auto large = BackgroundCompileMemoryFor(32, 64 * GiB);
    Require(large.builds == 8, "32 hardware threads allowed " + std::to_string(large.builds) + " builds, not 8");
    Require(large.reserve == 8 * GiB, "a 64 GiB host keeps " + std::to_string(large.reserve / MiB) + " MiB free, not 8192");
    const auto small = BackgroundCompileMemoryFor(3, 8 * GiB);
    Require(small.builds == 1, "three hardware threads allowed " + std::to_string(small.builds) + " builds");
    Require(small.reserve == 1 * GiB, "an 8 GiB host keeps " + std::to_string(small.reserve / MiB) + " MiB free, not 1024");
    Require(BackgroundCompileMemoryFor(0, 0).builds == 1, "an unknown thread count allowed no build");
}

CompileBudget::Memory MemoryWith(unsigned builds, std::function<std::optional<std::uint64_t>()> headroom) {
    CompileBudget::Memory memory;
    memory.builds = builds;
    memory.reserve = 1 * GiB;
    memory.buildBytes = 1 * GiB;
    memory.bytesPerSpirvByte = 0;
    memory.headroom = std::move(headroom);
    return memory;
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
    CompileBudget budget(MemoryWith(3, [] { return std::optional<std::uint64_t>{}; }));
    const auto most = MostHeldAtOnce(budget, std::vector<std::uint64_t>(8, 1));
    Require(most <= 3 && budget.PeakBuilds() <= 3, "eight builds under a three-build limit ran " + std::to_string(budget.PeakBuilds()) + " at once");
    Require(budget.PeakBuilds() >= 2, "eight builds under a three-build limit never overlapped while the free memory could not be read");
}

void CheckLargeModuleDoesNotRunAlone() {
    CompileBudget budget(MemoryWith(4, [] { return std::optional<std::uint64_t>{100 * GiB}; }));
    std::atomic<bool> largeHeld{false};
    std::atomic<bool> releaseLarge{false};
    std::thread large([&] {
        const CompileBudget::Hold hold(budget, 64 * MiB);
        largeHeld = true;
        while (!releaseLarge) std::this_thread::sleep_for(1ms);
    });
    while (!largeHeld) std::this_thread::sleep_for(1ms);
    std::atomic<bool> smallRan{false};
    std::thread small([&] {
        const CompileBudget::Hold hold(budget, 40);
        smallRan = true;
    });
    for (int waited = 0; waited < 2000 && !smallRan; ++waited) std::this_thread::sleep_for(1ms);
    const bool overlapped = smallRan;
    releaseLarge = true;
    large.join();
    small.join();
    Require(overlapped, "a small build waited for a 64 MiB module to finish although memory had room for both");
}

void CheckNoHeadroomStillProgresses() {
    std::atomic<int> reads{0};
    CompileBudget budget(MemoryWith(8, [&] {
        ++reads;
        return std::optional<std::uint64_t>{0};
    }));
    const auto most = MostHeldAtOnce(budget, std::vector<std::uint64_t>(5, 1));
    Require(most == 1 && budget.PeakBuilds() == 1, "with no memory free " + std::to_string(budget.PeakBuilds()) + " builds ran at once, not one");
    Require(reads > 0, "the budget never read the free memory");
}

void CheckHeadroomBoundsBuilds() {
    CompileBudget budget(MemoryWith(8, [] { return std::optional<std::uint64_t>{3 * GiB + 512 * MiB}; }));
    const auto most = MostHeldAtOnce(budget, std::vector<std::uint64_t>(6, 1));
    Require(budget.PeakBuilds() == 2, "free memory for two 1 GiB builds above the reserve let " + std::to_string(budget.PeakBuilds()) + " run at once");
    Require(most == 2, "free memory for two builds held " + std::to_string(most) + " bytes at once");
}

void CheckHeadroomIsReadLive() {
    std::atomic<std::uint64_t> free{0};
    CompileBudget budget(MemoryWith(8, [&] { return std::optional<std::uint64_t>{free.load()}; }));
    std::atomic<bool> firstHeld{false};
    std::atomic<bool> releaseFirst{false};
    std::thread first([&] {
        const CompileBudget::Hold hold(budget, 1);
        firstHeld = true;
        while (!releaseFirst) std::this_thread::sleep_for(1ms);
    });
    while (!firstHeld) std::this_thread::sleep_for(1ms);
    std::atomic<bool> secondRan{false};
    std::thread second([&] {
        const CompileBudget::Hold hold(budget, 1);
        secondRan = true;
    });
    std::this_thread::sleep_for(50ms);
    const bool early = secondRan;
    free = 10 * GiB;
    for (int waited = 0; waited < 2000 && !secondRan; ++waited) std::this_thread::sleep_for(1ms);
    const bool late = secondRan;
    releaseFirst = true;
    first.join();
    second.join();
    Require(!early, "a second build started while no memory was free");
    Require(late, "a second build did not start once memory became free while the first still ran");
}

void CheckWaitingLargeBuildIsNotOvertaken() {
    std::atomic<std::uint64_t> free{3 * GiB + 512 * MiB};
    CompileBudget::Memory memory = MemoryWith(8, [&] { return std::optional<std::uint64_t>{free.load()}; });
    memory.bytesPerSpirvByte = 1;
    CompileBudget budget(std::move(memory));
    std::atomic<bool> firstHeld{false};
    std::atomic<bool> releaseFirst{false};
    std::atomic<int> entries{0};
    std::atomic<int> largeEntry{-1};
    std::atomic<int> smallEntry{-1};
    std::thread first([&] {
        const CompileBudget::Hold hold(budget, 1);
        firstHeld = true;
        while (!releaseFirst) std::this_thread::sleep_for(1ms);
    });
    while (!firstHeld) std::this_thread::sleep_for(1ms);
    std::thread large([&] {
        const CompileBudget::Hold hold(budget, 4 * GiB);
        largeEntry = entries++;
    });
    while (budget.Waiting() == 0) std::this_thread::sleep_for(1ms);
    std::thread small([&] {
        const CompileBudget::Hold hold(budget, 1);
        smallEntry = entries++;
    });
    std::this_thread::sleep_for(50ms);
    const bool overtaken = smallEntry != -1;
    releaseFirst = true;
    first.join();
    large.join();
    small.join();
    Require(!overtaken, "a small build overtook a large one that was waiting for memory");
    Require(largeEntry == 0 && smallEntry == 1, "the waiting large build did not run before the small build that came after it");
}

std::optional<std::uint64_t> HeadroomIn(const std::map<std::string, std::string>& files, const std::string& leaf) {
    return CgroupHeadroomUnder("/cg", leaf, [&](const std::string& path) -> std::optional<std::string> {
        const auto found = files.find(path);
        if (found == files.end()) return std::nullopt;
        return found->second;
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

}

int main() {
    try {
        CheckLimitPolicy();
        CheckMemoryPolicy();
        CheckCgroupHeadroom();
        CheckBuildCountLimit();
        CheckLargeModuleDoesNotRunAlone();
        CheckNoHeadroomStillProgresses();
        CheckHeadroomBoundsBuilds();
        CheckHeadroomIsReadLive();
        CheckWaitingLargeBuildIsNotOvertaken();
        CheckSharedLimit();
        CheckZeroLimitRunsOneAtATime();
        CheckLargerHoldRunsAlone();
        CheckWaitingLargerHoldKeepsNewHoldsOut();
        std::cout << "compile budget tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
