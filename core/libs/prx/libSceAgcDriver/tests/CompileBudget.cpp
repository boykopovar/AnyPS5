#include "prx/libSceAgcDriver/Execution/include/CompileBudget.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace std::chrono_literals;
using AgcDriver::BackgroundCompileBudgets;
using AgcDriver::BackgroundCompileBuildsFor;
using AgcDriver::BackgroundCompileLimitFor;
using AgcDriver::BackgroundCompileMemoryFor;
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
    Require(!BackgroundCompileLimitFor(nullptr, VK_DRIVER_ID_NVIDIA_PROPRIETARY).has_value(), "an unset APS5_BACKGROUND_COMPILE_KIB set a byte limit on NVIDIA's driver");
    for (const auto driver : {VK_DRIVER_ID_AMD_PROPRIETARY, VK_DRIVER_ID_AMD_OPEN_SOURCE, VK_DRIVER_ID_MESA_RADV, VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS, VK_DRIVER_ID_INTEL_OPEN_SOURCE_MESA, VK_DRIVER_ID_MOLTENVK, VK_DRIVER_ID_MESA_LLVMPIPE, VK_DRIVER_ID_MESA_NVK}) {
        Require(BackgroundCompileLimitFor(nullptr, driver) == 8192u * 1024u, "an unset APS5_BACKGROUND_COMPILE_KIB is not 8 MiB on driver " + std::to_string(static_cast<int>(driver)));
    }
    for (const auto driver : {VK_DRIVER_ID_NVIDIA_PROPRIETARY, VK_DRIVER_ID_AMD_PROPRIETARY}) {
        Require(BackgroundCompileLimitFor("16", driver) == 16u * 1024u, "APS5_BACKGROUND_COMPILE_KIB=16 is not 16 KiB on driver " + std::to_string(static_cast<int>(driver)));
        Require(BackgroundCompileLimitFor("0", driver) == 0u, "APS5_BACKGROUND_COMPILE_KIB=0 leaves room on driver " + std::to_string(static_cast<int>(driver)));
        Require(BackgroundCompileLimitFor("", driver) == 0u, "an empty APS5_BACKGROUND_COMPILE_KIB is not a zero limit on driver " + std::to_string(static_cast<int>(driver)));
    }
}

void CheckBuildCountPolicy() {
    Require(!BackgroundCompileBuildsFor(nullptr).has_value() && !BackgroundCompileBuildsFor("").has_value(), "an unset or empty APS5_BACKGROUND_COMPILE_BUILDS set a build count");
    Require(BackgroundCompileBuildsFor("5") == 5u, "APS5_BACKGROUND_COMPILE_BUILDS=5 did not allow five builds");
    Require(BackgroundCompileBuildsFor("0") == 1u, "APS5_BACKGROUND_COMPILE_BUILDS=0 allowed no build");
    Require(BackgroundCompileBuildsFor("4294967295") == 4294967295u, "the largest APS5_BACKGROUND_COMPILE_BUILDS was not taken");
    for (const char* rejected : {"-1", "-0", "three", "3 ", "0x3", "4294967296", "18446744073709551617"}) Require(!BackgroundCompileBuildsFor(rejected).has_value(), std::string("APS5_BACKGROUND_COMPILE_BUILDS=") + rejected + " set a build count");
}

void CheckReservePolicy() {
    Require(CompileReserveFor(0, nullptr) == 0u, "no installed memory and no APS5_COMPILE_RESERVE_MB reserved memory");
    Require(CompileReserveFor(0, "8192") == 8 * GiB, "APS5_COMPILE_RESERVE_MB=8192 is not 8 GiB");
    Require(CompileReserveFor(64 * GiB, nullptr) == 8 * GiB, "no configured reserve did not keep an eighth of installed memory");
    Require(CompileReserveFor(64 * GiB, "10240") == 10 * GiB, "APS5_COMPILE_RESERVE_MB=10240 on a 64 GiB host kept " + std::to_string(CompileReserveFor(64 * GiB, "10240") / MiB) + " MiB free, not 10240");
    Require(CompileReserveFor(128 * GiB, "10240") == 10 * GiB, "a configured reserve below an eighth of installed memory did not replace it");
    Require(CompileReserveFor(64 * GiB, "0") == 0u, "APS5_COMPILE_RESERVE_MB=0 kept a reserve");
    Require(CompileReserveFor(0, "17592186044415") == std::uint64_t{17592186044415u} << 20u, "the largest APS5_COMPILE_RESERVE_MB that fits in bytes was not taken");
    for (const char* rejected : {"-1", "-10240", "10G", "1e4", "17592186044416", "99999999999999999999999"}) Require(CompileReserveFor(64 * GiB, rejected) == 8 * GiB, std::string("APS5_COMPILE_RESERVE_MB=") + rejected + " reserved " + std::to_string(CompileReserveFor(64 * GiB, rejected) / MiB) + " MiB instead of an eighth of installed memory");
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

CompileBudget::Memory Slots(unsigned builds) {
    return MemoryWith(builds, [] { return std::optional<std::uint64_t>{1024 * GiB}; });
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

void CheckByteLimitKeepsTheBuildLimit() {
    CompileBudget budget(1024, 2);
    const auto most = MostHeldAtOnce(budget, std::vector<std::uint64_t>(6, 1));
    Require(most <= 2 && budget.PeakBuilds() <= 2, "six one-byte builds under a 1 KiB budget and a two-build limit ran " + std::to_string(budget.PeakBuilds()) + " at once");
    Require(budget.PeakBuilds() == 2, "six one-byte builds under a 1 KiB budget and a two-build limit never overlapped");
    BackgroundCompileBudgets configured("1", BackgroundCompileMemoryFor(32, 64 * GiB), 1);
    Require(MostHeldAtOnce(configured.For(VK_DRIVER_ID_AMD_PROPRIETARY), {1, 1, 1}) == 1, "a configured byte limit did not keep the configured build count");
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

void CheckCancelledBudgetWait() {
    for (const bool byteLimit : {true, false}) {
        std::optional<CompileBudget> budget;
        if (byteLimit) budget.emplace(std::uint64_t{100});
        else budget.emplace(Slots(1));
        const std::string kind = byteLimit ? "under a byte limit" : "under a build limit";
        std::atomic<bool> done{false};
        bool admitted = false;
        bool waited = false;
        bool cancelledWhileHeld = false;
        std::jthread waiter;
        {
            const CompileBudget::Hold running(*budget, 100);
            waiter = std::jthread([&](std::stop_token stop) {
                const CompileBudget::Hold hold(*budget, 10, stop);
                admitted = hold.Admitted();
                done = true;
            });
            waited = Eventually([&] { return budget->Waiting() == 1; });
            waiter.request_stop();
            cancelledWhileHeld = Eventually([&] { return done.load(); });
        }
        waiter.join();
        Require(waited && cancelledWhileHeld && !admitted, "a cancelled compiler waited for the active budget holder " + kind);
        Require(budget->Waiting() == 0 && budget->Running() == 0, "a cancelled compiler left budget accounting behind " + kind);
    }
}

void CheckIdleGivesBackTheSlot() {
    CompileBudget budget(Slots(1));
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
    CompileBudget budget(Slots(1));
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
    CompileBudget budget(Slots(3));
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
        CompileBudget budget(Slots(3));
        const CompileBudget::Hold hold(budget, Giant);
        const CompileMemory::Background admission(memory, Giant);
        Require(!admission.Admitted() && memory.Skipped() == 1, "a first giant that leaves the reserve but no room for a giant at use was not skipped");
    }
    CompileMemory memory([&] { return std::optional<std::uint64_t>{reserve + 2 * cost}; }, 1ms, reserve);
    CompileBudget budget(Slots(3));
    const CompileBudget::Hold hold(budget, Giant);
    const CompileMemory::Background admission(memory, Giant);
    Require(admission.Admitted(), "a first giant that leaves the reserve and room for a giant at use was skipped");
}

void CheckGiantsByFreeMemory() {
    const auto cost = CompileMemory::EstimateHostBytes(Giant);
    const auto reserve = 10 * GiB;
    std::atomic<std::uint64_t> free{reserve + 4 * cost - 1};
    CompileMemory memory([&] { return std::optional<std::uint64_t>{free.load()}; }, 1ms, reserve);
    CompileBudget budget(Slots(3));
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

void CheckBatchedUseKeepsOneMemberForUse() {
    const auto giant = CompileMemory::EstimateHostBytes(Giant);
    const auto small = CompileMemory::EstimateHostBytes(0);
    const auto reserve = 10 * GiB;
    const auto run = [&](std::uint64_t free) {
        CompileMemory memory([free] { return std::optional<std::uint64_t>{free}; }, 1ms, reserve);
        std::atomic<int> running{0};
        std::atomic<bool> release{false};
        std::vector<std::thread> compiles;
        for (int index = 0; index < 3; ++index) {
            compiles.emplace_back([&] {
                const CompileMemory::Batch batch;
                static_cast<void>(memory.Compile(Giant, "test", [&] {
                    ++running;
                    while (!release) std::this_thread::sleep_for(1ms);
                    return VK_SUCCESS;
                }));
            });
        }
        const bool concurrent = Eventually([&] { return running == 3; });
        release = true;
        for (auto& compile : compiles) compile.join();
        Require(concurrent, "three batched compiles at use never ran at once");
        const CompileMemory::Background admission(memory, 0);
        return admission.Admitted();
    };
    Require(!run(reserve + giant + small - 1), "a small build ahead started with no room left for one giant compile at use of a finished batch");
    Require(run(reserve + giant + small), "a small build ahead was held for more than one giant compile at use of a finished batch");
}

void CheckUseBesideABatchKeepsBoth() {
    const auto giant = CompileMemory::EstimateHostBytes(Giant);
    const auto cost = CompileMemory::EstimateHostBytes(MiB);
    const auto small = CompileMemory::EstimateHostBytes(0);
    const auto reserve = 10 * GiB;
    const auto run = [&](std::uint64_t free) {
        CompileMemory memory([free] { return std::optional<std::uint64_t>{free}; }, 1ms, reserve);
        std::atomic<bool> running{false};
        std::atomic<bool> release{false};
        std::thread batched([&] {
            const CompileMemory::Batch batch;
            static_cast<void>(memory.Compile(Giant, "test", [&] {
                running = true;
                while (!release) std::this_thread::sleep_for(1ms);
                return VK_SUCCESS;
            }));
        });
        const bool started = Eventually([&] { return running.load(); });
        if (started) static_cast<void>(memory.Compile(MiB, "test", [] { return VK_SUCCESS; }));
        release = true;
        batched.join();
        Require(started, "the batched compile at use never started");
        const CompileMemory::Background admission(memory, 0);
        return admission.Admitted();
    };
    Require(!run(reserve + giant + cost + small - 1), "a small build ahead started with no room left for a compile at use that ran beside a batched one");
    Require(run(reserve + giant + cost + small), "a small build ahead was held although it left room for a compile at use and the batched one beside it");
}

constexpr std::uint64_t Module = 1u << 20u;
const std::uint64_t ModuleCost = CompileMemory::EstimateHostBytes(Module);

void CheckUnknownHeadroomUsesWorkerLimit() {
    CompileBudget budget(Slots(1));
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

void CheckOnlyABlockedCompileReportsTheWait() {
    unsigned reads = 0;
    unsigned blocked = 0;
    CompileMemory roomy([&] {
        ++reads;
        return std::optional<std::uint64_t>{2 * ModuleCost};
    }, 1ms);
    {
        const CompileMemory::Background admission(roomy, Module, [&] { ++blocked; });
        Require(admission.Admitted() && reads == 1 && blocked == 0, "a background compile with enough memory reported that it was blocked");
    }
    CompileMemory tight([] { return std::optional<std::uint64_t>{2 * ModuleCost - 1}; }, 1ms);
    const CompileMemory::Background skipped(tight, Module, [&] { ++blocked; });
    Require(!skipped.Admitted() && blocked == 0, "a background compile that is skipped without waiting reported that it was blocked");
}

void CheckReleaseBeforeTheWaitIsNotLost() {
    CompileMemory memory([] { return std::optional<std::uint64_t>{ModuleCost * 5 / 2}; }, 10s);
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
    std::atomic<std::uint64_t> headroom{2 * ModuleCost};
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
    headroom = ModuleCost * 3;
    second.join();
    Require(waiting && reported == 1, "a background compile waited for memory without reporting it first");
    Require(admitted.load() && blocked == 1, "a background compile reported one wait " + std::to_string(blocked.load()) + " times");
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
    CompileMemory memory([] { return std::optional<std::uint64_t>{ModuleCost * 4}; }, 1ms, 0, {}, 60s);
    std::atomic<bool> backgroundHeld{false};
    std::atomic<bool> releaseBackground{false};
    std::thread background([&] {
        const CompileMemory::Background admission(memory, Module);
        backgroundHeld = admission.Admitted();
        while (!releaseBackground) std::this_thread::sleep_for(1ms);
    });
    WaitForGatedWorker([&] { return backgroundHeld.load(); }, releaseBackground, background, "the background compile was not admitted");
    int calls = 0;
    std::atomic<bool> retryStarted{false};
    std::atomic<bool> releaseRetry{false};
    VkResult result = VK_NOT_READY;
    std::thread foreground([&] {
        result = memory.Compile(Module, "test", [&] {
            if (calls++ == 0) return VK_ERROR_UNKNOWN;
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
    Require(memory.DrainedRetries() == 1 && memory.ExpiredRetries() == 0, "the retry ran before background compiles drained");
    Require(lateWaited, "a late background compile did not wait while the retry callback ran");
    Require(calls == 2 && result == VK_SUCCESS, "the retried foreground compile did not succeed on its second attempt");
    Require(lateAdmitted, "the late background compile was not admitted after the retry");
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

void CheckIdleBuildQueuesAgain() {
    CompileBudget budget(Slots(1));
    CompileMemory memory([] { return std::optional<std::uint64_t>{2 * ModuleCost}; }, 1ms);
    {
        const CompileBudget::Hold hold(budget, Module);
        const CompileMemory::Background admission(memory, Module);
        Require(hold.Admitted() && admission.Admitted(), "the first background build was not admitted");
        const CompileBudget::Idle slot;
        const CompileMemory::Idle room;
        std::atomic<bool> release{false};
        std::atomic<bool> held{false};
        std::thread other([&] {
            const CompileBudget::Hold otherHold(budget, Module);
            const CompileMemory::Background otherAdmission(memory, Module);
            held = otherHold.Admitted() && otherAdmission.Admitted();
            while (!release) std::this_thread::sleep_for(1ms);
        });
        WaitForGatedWorker([&] { return held.load(); }, release, other, "another build could not take the slot and memory of a build that compiles in a helper");
        std::thread releasing([&] {
            Eventually([&] { return budget.Waiting() == 1; });
            release = true;
        });
        {
            const CompileBudget::Hold again(budget, Module);
            const bool alone = release;
            const CompileMemory::Background readmission(memory, Module);
            releasing.join();
            other.join();
            Require(again.Admitted() && alone, "a build that fell back to an in-process compile did not wait for the slot another build had taken");
            Require(readmission.Admitted(), "a build that fell back to an in-process compile was not admitted to free memory");
            Require(budget.Running() == 1 && memory.BackgroundInFlight() == 1, "a build that fell back to an in-process compile was not counted once");
        }
        Require(budget.Running() == 0 && memory.BackgroundInFlight() == 0, "an in-process fallback kept its slot or memory after it finished");
        std::stop_source stop;
        stop.request_stop();
        const CompileBudget::Hold stopped(budget, Module, stop.get_token());
        Require(!stopped.Admitted() && budget.Running() == 0, "a cancelled build took a slot for its in-process fallback");
    }
    Require(budget.Running() == 0 && memory.BackgroundInFlight() == 0, "a build that compiled in a helper left its slot or memory counted");
}

void CheckHostHeadroom() {
#if defined(_WIN32) || defined(__linux__)
    const auto headroom = AgcDriver::HostCompileHeadroom();
    Require(headroom.has_value(), "the host reports no memory headroom");
    Require(AgcDriver::InstalledHostMemory() >= *headroom, "the host reports more free memory than it has installed");
#endif
}

}

int main() {
    try {
        CheckLimitPolicy();
        CheckBuildCountPolicy();
        CheckReservePolicy();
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
        CheckByteLimitKeepsTheBuildLimit();
        CheckLargerHoldRunsAlone();
        CheckWaitingLargerHoldKeepsNewHoldsOut();
        CheckCancelledBudgetWait();
        CheckIdleGivesBackTheSlot();
        CheckThrowingHeadroomLeavesNothingBehind();
        CheckEstimate();
        CheckGiantsLeaveRoomForOneAtUse();
        CheckFirstBuildKeepsTheReserve();
        CheckGiantsByFreeMemory();
        CheckLargestSeenIsKeptForUse();
        CheckConcurrentUseIsKeptForUse();
        CheckBatchedUseKeepsOneMemberForUse();
        CheckUseBesideABatchKeepsBoth();
        CheckUnknownHeadroomUsesWorkerLimit();
        CheckBackgroundThatFitsAlonePasses();
        CheckBackgroundThatNeverFitsIsSkipped();
        CheckRefusedBuildDoesNotRaiseTheEstimate();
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
        CheckUnknownHostHeadroomStillHonorsTheJobLimit();
        CheckCompileInsideBackgroundRunsDirectly();
        CheckIdleReleasesTheAdmission();
        CheckIdleBuildQueuesAgain();
        CheckHostHeadroom();
        std::cout << "compile budget tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
