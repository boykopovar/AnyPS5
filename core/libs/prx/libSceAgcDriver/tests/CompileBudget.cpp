#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include <atomic>
#include <functional>
#include <chrono>
#include <cstdint>
#include <functional>
#include <iostream>
#include <limits>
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
using AgcDriver::BackgroundCompileBudgets;
using AgcDriver::Cgroup2MountFor;
using AgcDriver::Cgroup2MountsIn;
using AgcDriver::CgroupHeadroomUnder;
using AgcDriver::CgroupPathUnderMount;
using AgcDriver::CompileBudget;
using AgcDriver::CompileMemory;
using AgcDriver::CompileReserveFor;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

constexpr std::uint64_t MiB = std::uint64_t{1} << 20u;
constexpr std::uint64_t GiB = std::uint64_t{1} << 30u;

void CheckLimitPolicy() {
    Require(!BackgroundCompileLimitFor(nullptr, VK_DRIVER_ID_NVIDIA_PROPRIETARY).has_value(), "an unset APS5_BACKGROUND_COMPILE_KIB set a byte limit on NVIDIA's driver");
    for (const auto driver : {VK_DRIVER_ID_AMD_PROPRIETARY, VK_DRIVER_ID_AMD_OPEN_SOURCE, VK_DRIVER_ID_MESA_RADV, VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS, VK_DRIVER_ID_INTEL_OPEN_SOURCE_MESA, VK_DRIVER_ID_MOLTENVK, VK_DRIVER_ID_MESA_LLVMPIPE, VK_DRIVER_ID_MESA_NVK}) {
        Require(BackgroundCompileLimitFor(nullptr, driver) == 8192u * 1024u, "an unset APS5_BACKGROUND_COMPILE_KIB is not 8 MiB on driver " + std::to_string(static_cast<int>(driver)));
    }
    for (const auto driver : {VK_DRIVER_ID_NVIDIA_PROPRIETARY, VK_DRIVER_ID_AMD_PROPRIETARY}) {
        Require(BackgroundCompileLimitFor("16", driver) == 16u * 1024u, "APS5_BACKGROUND_COMPILE_KIB=16 is not 16 KiB on driver " + std::to_string(static_cast<int>(driver)));
        Require(BackgroundCompileLimitFor("0", driver) == 0u, "APS5_BACKGROUND_COMPILE_KIB=0 leaves room on driver " + std::to_string(static_cast<int>(driver)));
        Require(BackgroundCompileLimitFor("", driver) == 0u, "an empty APS5_BACKGROUND_COMPILE_KIB is not a zero limit on driver " + std::to_string(static_cast<int>(driver)));
    }
    Require(CompileReserveFor(nullptr) == 0u, "an unset APS5_COMPILE_RESERVE_MB reserves memory");
    Require(CompileReserveFor("8192") == 8192ull << 20u, "APS5_COMPILE_RESERVE_MB=8192 is not 8 GiB");
    Require(CompileReserveFor("17592186044415") == (std::numeric_limits<std::uint64_t>::max() >> 20u) << 20u, "the largest representable reserve was rejected");
    for (const auto invalid : {"", "-1", "12MB", "17592186044416", "18446744073709551616"}) {
        Require(CompileReserveFor(invalid) == 0, "an invalid compile reserve was accepted");
    }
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
    std::atomic<unsigned> holders{0};
    std::vector<std::thread> threads;
    for (const auto bytes : sizes) {
        threads.emplace_back([&, bytes] {
            const CompileBudget::Hold hold(budget, bytes);
            const auto now = held.fetch_add(bytes) + bytes;
            auto seen = most.load();
            while (seen < now && !most.compare_exchange_weak(seen, now)) {}
            ++holders;
            const auto deadline = std::chrono::steady_clock::now() + 300ms;
            while (holders.load() < 2 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(1ms);
            std::this_thread::sleep_for(20ms);
            --holders;
            held.fetch_sub(bytes);
        });
    }
    for (auto& thread : threads) thread.join();
    return most.load();
}

void CheckBuildCountLimit() {
    CompileBudget budget(MemoryWith(3, [] { return std::optional<std::uint64_t>{100 * GiB}; }));
    const auto most = MostHeldAtOnce(budget, std::vector<std::uint64_t>(8, 1));
    Require(most <= 3 && budget.PeakBuilds() <= 3, "eight builds under a three-build limit ran " + std::to_string(budget.PeakBuilds()) + " at once");
    Require(budget.PeakBuilds() >= 2, "eight builds under a three-build limit never overlapped");
}

void CheckUnreadableHeadroomUsesByteLimit() {
    auto memory = MemoryWith(8, [] { return std::optional<std::uint64_t>{}; });
    memory.unreadableLimit = 8 * MiB;
    CompileBudget budget(memory);
    const auto most = MostHeldAtOnce(budget, std::vector<std::uint64_t>(6, 3 * MiB));
    Require(most <= 8 * MiB && budget.PeakBuilds() <= 2, "with the free memory unreadable, six 3 MiB builds under an 8 MiB limit ran " + std::to_string(budget.PeakBuilds()) + " at once");
    Require(budget.PeakBuilds() == 2, "with the free memory unreadable, two 3 MiB builds never ran together under an 8 MiB limit");
    CompileBudget oversized(memory);
    const auto alone = MostHeldAtOnce(oversized, {12 * MiB, 1, 1, 1});
    Require(alone == 12 * MiB, "with the free memory unreadable, a 12 MiB build ran beside others under an 8 MiB limit");
    Require(BackgroundCompileMemoryFor(32, 64 * GiB).unreadableLimit == 8 * MiB, "the host-sized budget does not fall back to 8 MiB when the free memory is unreadable");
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
    while (budget.Waiting() == 0 && !secondRan) std::this_thread::sleep_for(1ms);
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
    Require(!HeadroomIn(limitedRoot, "/../outside/app.scope").has_value(), "a path outside the cgroup namespace was read from the mount root");
    Require(!HeadroomIn(limitedRoot, "/a/../b").has_value(), "a path with a .. component was read from the mount root");
    const std::map<std::string, std::string> dottedName{{"/cg/..foo/app/memory.max", "500"}, {"/cg/..foo/app/memory.current", "100"}, {"/cg/memory.max", "4000"}, {"/cg/memory.current", "1000"}};
    Require(HeadroomIn(dottedName, "/..foo/app") == 400u, "a group named ..foo was taken for a path outside the namespace");
    Require(!HeadroomIn({}, "/a/b").has_value(), "no readable limit gave a room instead of none");
}

void CheckCgroupMount() {
    const std::string usual = "22 1 0:21 / /sys rw,nosuid shared:7 - sysfs sysfs rw\n30 22 0:26 / /sys/fs/cgroup rw,nosuid,nodev,noexec,relatime shared:4 - cgroup2 cgroup2 rw,nsdelegate,memory_recursiveprot\n";
    const auto mounts = Cgroup2MountsIn(usual);
    Require(mounts.size() == 1 && mounts[0].mountPoint == "/sys/fs/cgroup" && mounts[0].root == "/", "the usual cgroup2 mount was not found");
    const std::string unified = "33 25 0:28 / /sys/fs/cgroup/systemd rw,nosuid shared:9 - cgroup cgroup rw,xattr,name=systemd\n32 25 0:27 / /sys/fs/cgroup/unified rw,nosuid shared:10 - cgroup2 cgroup2 rw,nsdelegate\n";
    const auto hybrid = Cgroup2MountsIn(unified);
    Require(hybrid.size() == 1 && hybrid[0].mountPoint == "/sys/fs/cgroup/unified", "a cgroup2 mount at /sys/fs/cgroup/unified was not found");
    const std::string container = "1205 1190 0:30 /docker/abc /sys/fs/cgroup ro,nosuid master:9 - cgroup2 cgroup rw\n";
    const auto inner = Cgroup2MountsIn(container);
    Require(inner.size() == 1 && inner[0].root == "/docker/abc", "a container's cgroup2 mount root was not read");
    const auto escaped = Cgroup2MountsIn("40 22 0:31 / /mnt/my\\040groups rw - cgroup2 none rw\n");
    Require(escaped.size() == 1 && escaped[0].mountPoint == "/mnt/my groups", "an escaped space in the mount point was not decoded");
    Require(Cgroup2MountsIn("22 1 0:21 / /sys rw - sysfs sysfs rw\n").empty(), "a host without cgroup2 gave a mount");
    Require(Cgroup2MountsIn("").empty(), "an empty mountinfo gave a mount");
    const auto both = Cgroup2MountsIn("50 22 0:40 /unrelated /mnt/other rw - cgroup2 none rw\n30 22 0:26 / /sys/fs/cgroup rw - cgroup2 cgroup2 rw\n");
    const auto chosen = Cgroup2MountFor(both, "/user.slice/app.scope");
    Require(chosen.has_value() && chosen->mountPoint == "/sys/fs/cgroup", "an unrelated cgroup2 mount listed first hid the mount that contains the process");
    const auto nested = Cgroup2MountsIn("51 22 0:40 /user.slice /mnt/slice rw - cgroup2 none rw\n30 22 0:26 / /sys/fs/cgroup rw - cgroup2 cgroup2 rw\n");
    const auto widest = Cgroup2MountFor(nested, "/user.slice/app.scope");
    Require(widest.has_value() && widest->root == "/", "a mount that shows fewer ancestors was chosen over the root mount");
    Require(!Cgroup2MountFor(Cgroup2MountsIn("50 22 0:40 /unrelated /mnt/other rw - cgroup2 none rw\n"), "/user.slice/app.scope").has_value(), "a mount that does not contain the process was chosen");
    Require(CgroupPathUnderMount("/user.slice/app.scope", "/") == "/user.slice/app.scope", "a path under a root mount changed");
    Require(CgroupPathUnderMount("/docker/abc", "/docker/abc") == "/", "the mount root itself was not mapped to /");
    Require(CgroupPathUnderMount("/docker/abc/worker", "/docker/abc") == "/worker", "a path under a container mount root was not made relative");
    Require(!CgroupPathUnderMount("/docker/abcd", "/docker/abc").has_value(), "a sibling of the mount root was taken as inside it");
    Require(!CgroupPathUnderMount("/../outside/app.scope", "/").has_value(), "a path outside the cgroup namespace was mapped under the mount");
    const std::map<std::string, std::string> files{{"/mnt/cg/worker/memory.max", "2000"}, {"/mnt/cg/worker/memory.current", "500"}};
    const auto room = CgroupHeadroomUnder("/mnt/cg", *CgroupPathUnderMount("/docker/abc/worker", "/docker/abc"), [&](const std::string& path) -> std::optional<std::string> {
        const auto found = files.find(path);
        if (found == files.end()) return std::nullopt;
        return found->second;
    });
    Require(room == 1500u, "a limit under a container's own mount root was not read");
}

void CheckBudgetPerPolicy() {
    CompileBudget::Memory memory;
    memory.builds = 8;
    memory.unreadableLimit = 8 * MiB;
    memory.headroom = [] { return std::optional<std::uint64_t>{100 * GiB}; };
    BackgroundCompileBudgets automatic(nullptr, memory);
    auto& nvidia = automatic.For(VK_DRIVER_ID_NVIDIA_PROPRIETARY);
    auto& amd = automatic.For(VK_DRIVER_ID_AMD_PROPRIETARY);
    Require(&nvidia != &amd, "NVIDIA's driver and AMD's driver share one background compile budget");
    Require(&automatic.For(VK_DRIVER_ID_MESA_RADV) == &amd, "two drivers on the 8 MiB rule use different budgets");
    Require(&automatic.For(VK_DRIVER_ID_NVIDIA_PROPRIETARY) == &nvidia, "NVIDIA's driver got a second budget");
    Require(MostHeldAtOnce(amd, {6 * MiB, 6 * MiB}) == 6 * MiB, "two 6 MiB builds on AMD's driver overlapped after NVIDIA's driver took a budget first");
    Require(MostHeldAtOnce(nvidia, {6 * MiB, 6 * MiB}) == 12 * MiB, "two 6 MiB builds on NVIDIA's driver did not overlap with memory free after AMD's driver took a budget");
    BackgroundCompileBudgets configured("16", memory);
    Require(&configured.For(VK_DRIVER_ID_NVIDIA_PROPRIETARY) == &configured.For(VK_DRIVER_ID_AMD_PROPRIETARY), "a configured APS5_BACKGROUND_COMPILE_KIB gave NVIDIA's driver its own budget");
}

void CheckFailedAdmissionLeavesTheLine() {
    std::atomic<bool> failNext{true};
    CompileBudget budget(MemoryWith(4, [&]() -> std::optional<std::uint64_t> {
        if (failNext.exchange(false)) throw std::runtime_error("headroom read failed");
        return 100 * GiB;
    }));
    std::atomic<bool> firstHeld{false};
    std::atomic<bool> releaseFirst{false};
    std::thread first([&] {
        const CompileBudget::Hold hold(budget, 1);
        firstHeld = true;
        while (!releaseFirst) std::this_thread::sleep_for(1ms);
    });
    while (!firstHeld) std::this_thread::sleep_for(1ms);
    bool threw = false;
    try {
        const CompileBudget::Hold hold(budget, 1);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    const auto waitingAfter = budget.Waiting();
    std::atomic<bool> thirdRan{false};
    std::thread third([&] {
        const CompileBudget::Hold hold(budget, 1);
        thirdRan = true;
    });
    for (int waited = 0; waited < 2000 && !thirdRan; ++waited) std::this_thread::sleep_for(1ms);
    const bool ran = thirdRan;
    releaseFirst = true;
    first.join();
    third.join();
    Require(threw, "the failed headroom read did not reach the caller");
    Require(waitingAfter == 0, "a build whose admission failed stayed in the line");
    Require(ran, "a build after a failed admission did not start while memory had room");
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
    const bool reached = Eventually([&] { return memory.BackgroundWaiting() == 1 || admitted.load(); });
    const bool early = admitted.load();
    releaseForeground = true;
    foreground.join();
    background.join();
    Require(reached, "the background compile never reached admission");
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
    const bool reached = Eventually([&] { return memory.BackgroundWaiting() == 1 || admitted.load(); });
    const bool early = admitted.load();
    releaseForeground = true;
    foreground.join();
    background.join();
    Require(reached, "the background compile never reached admission");
    Require(!early, "a background compile started while a foreground compile held the headroom it needed");
    Require(admitted.load(), "a background compile that fits once the foreground compile ended was not admitted");
}

void CheckOnlyABlockedCompileReportsTheWait() {
    unsigned reads = 0;
    unsigned blocked = 0;
    CompileMemory roomy([&] {
        ++reads;
        return std::optional<std::uint64_t>{ModuleCost};
    }, 1ms);
    {
        const CompileMemory::Background admission(roomy, Module, [&] { ++blocked; });
        Require(admission.Admitted() && reads == 1 && blocked == 0, "a background compile with enough memory reported that it was blocked");
    }
    CompileMemory tight([] { return std::optional<std::uint64_t>{ModuleCost - 1}; }, 1ms);
    const CompileMemory::Background skipped(tight, Module, [&] { ++blocked; });
    Require(!skipped.Admitted() && blocked == 0, "a background compile that is skipped without waiting reported that it was blocked");
}

void CheckReleaseBeforeTheWaitIsNotLost() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{ModuleCost * 3 / 2}; }, 10s);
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
    unsigned blocked = 0;
    const auto start = std::chrono::steady_clock::now();
    const CompileMemory::Background admission(memory, Module, [&] {
        ++blocked;
        releaseForeground = true;
        foreground.join();
    });
    const auto waited = std::chrono::steady_clock::now() - start;
    if (foreground.joinable()) {
        releaseForeground = true;
        foreground.join();
    }
    Require(blocked == 1, "a background compile held by a foreground compile reported the wait " + std::to_string(blocked) + " times");
    Require(admission.Admitted() && waited < 5s, "a background compile slept through memory released between its check and its wait");
}

void CheckBlockedCompileReportsTheWaitOnce() {
    std::atomic<std::uint64_t> headroom{ModuleCost};
    CompileMemory memory([&] { return std::optional<std::uint64_t>{headroom.load()}; }, 1ms);
    const CompileMemory::Background first(memory, Module);
    std::atomic<unsigned> blocked{0};
    std::atomic<bool> admitted{false};
    std::thread second([&] {
        const CompileMemory::Background admission(memory, Module, [&] { ++blocked; });
        admitted = admission.Admitted();
    });
    const bool waiting = Eventually([&] { return memory.BackgroundWaiting() == 1; });
    const auto reported = blocked.load();
    std::this_thread::sleep_for(20ms);
    headroom = ModuleCost * 2;
    second.join();
    Require(waiting && reported == 1, "a background compile waited for memory without reporting it first");
    Require(admitted.load() && blocked == 1, "a background compile reported one wait " + std::to_string(blocked.load()) + " times");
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
    const bool reached = Eventually([&] { return memory.BackgroundWaiting() == 1 || admitted.load(); });
    const bool early = admitted.load();
    headroom = ModuleCost * 2;
    second.join();
    Require(reached, "the second background compile never reached admission");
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
        CheckMemoryPolicy();
        CheckCgroupHeadroom();
        CheckCgroupMount();
        CheckBudgetPerPolicy();
        CheckBuildCountLimit();
        CheckUnreadableHeadroomUsesByteLimit();
        CheckLargeModuleDoesNotRunAlone();
        CheckNoHeadroomStillProgresses();
        CheckHeadroomBoundsBuilds();
        CheckHeadroomIsReadLive();
        CheckWaitingLargeBuildIsNotOvertaken();
        CheckFailedAdmissionLeavesTheLine();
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
        CheckOnlyABlockedCompileReportsTheWait();
        CheckReleaseBeforeTheWaitIsNotLost();
        CheckBlockedCompileReportsTheWaitOnce();
        CheckBackgroundWaitsForHeadroom();
        CheckRetryWaitsForBackground();
        CheckRetryAfterDrainTimeout();
        CheckRetryOnlyOnce();
        CheckRetryWithBackgroundStillHeld();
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
