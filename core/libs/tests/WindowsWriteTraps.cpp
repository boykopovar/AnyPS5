#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#include <windows.h>

using namespace GuestWriteWatch;

namespace {

constexpr std::size_t Page = 4096;
constexpr std::size_t Block = 65536;

struct Notice {
    std::uintptr_t begin;
    std::uintptr_t end;
    unsigned reason;
};

std::atomic<std::size_t> notices{0};
std::array<Notice, 1u << 16u> noticeLog{};

void Sink(std::uintptr_t begin, std::uintptr_t end, unsigned reason) {
    const auto index = notices.fetch_add(1, std::memory_order_acq_rel);
    if (index < noticeLog.size()) noticeLog[index] = {begin, end, reason};
}

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

DWORD Protection(const void* page) {
    MEMORY_BASIC_INFORMATION memory{};
    Require(VirtualQuery(page, &memory, sizeof(memory)) == sizeof(memory), "cannot query the page");
    return memory.State == MEM_COMMIT ? memory.Protect : 0;
}

struct Region {
    explicit Region(std::size_t bytes, DWORD protection = PAGE_READWRITE) : bytes(bytes) {
        base = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block));
        Require(base != nullptr, "cannot reserve guest memory");
        GuestArena::GuestArenaCommit_nid_postfix(base, bytes, PAGE_READWRITE, bytes);
        std::memset(base, 0x11, bytes);
        if (protection != PAGE_READWRITE) {
            DWORD previous = 0;
            Require(VirtualProtect(base, bytes, protection, &previous) != 0, "cannot protect the region");
        }
    }

    ~Region() {
        if (base == nullptr) return;
        GuestWriteWatchDisarmWrites_nid_postfix(Address(), bytes);
        GuestArena::GuestArenaReset_nid_postfix(base, bytes);
        GuestArena::GuestArenaRelease_nid_postfix(base, bytes);
    }

    std::uintptr_t Address(std::size_t page = 0) const {
        return reinterpret_cast<std::uintptr_t>(base) + page * Page;
    }

    std::size_t bytes;
    std::uint8_t* base = nullptr;
};

void CheckArm() {
    Region region(Block);
    Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(1), 2 * Page) == 2u, "two read-write pages were not armed");
    Require(GuestWriteWatchWritesArmed_nid_postfix(region.Address(1), 2 * Page), "armed pages do not read as armed");
    Require(Protection(region.base + Page) == PAGE_READONLY && Protection(region.base + 2 * Page) == PAGE_READONLY, "an armed page stayed writable");
    Require(Protection(region.base) == PAGE_READWRITE && Protection(region.base + 3 * Page) == PAGE_READWRITE, "arming took a page outside its range");
    Require(region.base[Page + 7] == 0x11, "an armed page cannot be read");
    region.base[2 * Page + 9] = 0x22;
    Require(region.base[2 * Page + 9] == 0x22, "the store to an armed page was lost");
    Require(notices.load() == 1u && noticeLog[0].begin == region.Address(2) && noticeLog[0].end == region.Address(3) && noticeLog[0].reason == GuestWriteTrapTitle, "a store to an armed page did not push one notice for its page");
    Require(Protection(region.base + 2 * Page) == PAGE_READWRITE, "a fired page was not given back");
    Require(Protection(region.base + Page) == PAGE_READONLY && GuestWriteWatchWritesArmed_nid_postfix(region.Address(1), Page), "a fault reopened more than its page");
    region.base[2 * Page + 10] = 0x44;
    Require(notices.load() == 1u, "a second store to a fired page pushed another notice");
    region.base[Page] = 0x33;
    Require(notices.load() == 2u && noticeLog[1].begin == region.Address(1) && noticeLog[1].end == region.Address(2), "a store to the run's other page did not push a notice for that page");
    Require(!GuestWriteWatchWritesArmed_nid_postfix(region.Address(1), 2 * Page), "a run whose pages both fired still reads as armed");
    std::uint64_t fired = 0;
    GuestWriteWatchWriteTrapCounts_nid_postfix(&fired, nullptr, nullptr, nullptr, nullptr);
    Require(fired == 2u, "the trap counter did not count the two faults");
}

void CheckRearm() {
    Region region(Block);
    Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(), Page) == 1u, "a page was not armed");
    region.base[0] = 1;
    Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(), Page) == 1u, "a fired page was not armed again");
    region.base[1] = 2;
    Require(notices.load() == 2u, "a re-armed page did not push a notice on its next store");
}

void CheckOverlap() {
    Region region(Block);
    Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(), 2 * Page) == 2u, "two pages were not armed");
    Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(1), 2 * Page) == 2u, "an arm over one armed and one unarmed page did not report both armed");
    Require(Protection(region.base) == PAGE_READONLY && Protection(region.base + Page) == PAGE_READONLY && Protection(region.base + 2 * Page) == PAGE_READONLY, "an overlapping arm left a page writable");
    region.base[Page + 5] = 7;
    Require(notices.load() == 1u && noticeLog[0].begin == region.Address(1) && noticeLog[0].end == region.Address(2) && noticeLog[0].reason == GuestWriteTrapTitle, "an overlapping arm lifted and re-protected the run armed before it: the store reported " + std::to_string((noticeLog[0].end - noticeLog[0].begin) / Page) + " pages from page " + std::to_string((noticeLog[0].begin - region.Address()) / Page));
    Require(GuestWriteWatchWritesArmed_nid_postfix(region.Address(2), Page), "the page only the overlapping arm covered is not armed");
    region.base[2 * Page] = 8;
    Require(notices.load() == 2u && noticeLog[1].begin == region.Address(2) && noticeLog[1].end == region.Address(3), "the page only the overlapping arm covered did not fire as its own run");
    Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(), 3 * Page) == 3u, "fired runs were not armed again under an overlapping arm");
    region.base[0] = 9;
    Require(notices.load() == 3u, "a store after re-arming over fired runs did not push a notice");
}

void CheckDisarm() {
    Region region(Block);
    Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(), 4 * Page) == 4u, "four pages were not armed");
    GuestWriteWatchDisarmWrites_nid_postfix(region.Address(1), Page);
    Require(Protection(region.base + Page) == PAGE_READWRITE, "a disarmed page stayed read-only");
    Require(Protection(region.base) == PAGE_READONLY && Protection(region.base + 2 * Page) == PAGE_READONLY, "disarming one page opened its neighbours");
    region.base[Page] = 4;
    Require(notices.load() == 0u, "a store to a disarmed page pushed a notice");
    region.base[3 * Page] = 5;
    Require(notices.load() == 1u && noticeLog[0].begin == region.Address(3) && noticeLog[0].end == region.Address(4), "the store after a disarmed page did not fire for its own page");
}

void CheckGuestProtect() {
    Region region(Block);
    Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(), 2 * Page) == 2u, "two pages were not armed");
    const auto before = notices.load();
    GuestArena::GuestArenaSetProtection_nid_postfix(region.Address(), Page, PAGE_READWRITE);
    Require(notices.load() == before + 1u && noticeLog[before].reason == GuestWriteTrapHost && noticeLog[before].begin == region.Address() && noticeLog[before].end == region.Address(1), "a guest protection change over an armed page did not open it with a notice");
    Require(!GuestWriteWatchWritesArmed_nid_postfix(region.Address(), Page), "a page the guest re-protected still reads as armed");
    Require(GuestWriteWatchWritesArmed_nid_postfix(region.Address(1), Page), "a guest protection change opened a page outside its range");
    region.base[0] = 3;
    Require(notices.load() == before + 1u, "a store after the guest's protection change pushed a second notice");
}

void CheckQuiet() {
    Region region(Block);
    bool installed = true;
    bool everArmed = true;
    std::size_t registered = 1;
    std::size_t quiet = 1;
    {
        const GuestArena::HostWrite write(region.base, 16);
        GuestWriteWatchWriteTrapState_nid_no_patch(&installed, &everArmed, &registered, &quiet);
        Require(!installed && !everArmed && registered == 0u && quiet == 0u, "a host write before any arm installed the trap handler, registered its range or counted itself");
        {
            const GuestArena::KernelWrite kernel(region.base + 64, 16);
            GuestWriteWatchWriteTrapState_nid_no_patch(&installed, &everArmed, &registered, &quiet);
            Require(registered == 0u && quiet == 1u, "a kernel write before any arm took the full bracket");
        }
    }
    GuestWriteWatchWriteTrapState_nid_no_patch(&installed, &everArmed, &registered, &quiet);
    Require(!installed && !everArmed && registered == 0u && quiet == 0u, "brackets before any arm left state behind");
    Require(!GuestWriteWatchWritesArmed_nid_postfix(region.Address(), Page), "a page reads as armed before any arm");
    std::uint32_t protection = 0;
    Require(!GuestArena::GuestArenaProtection_nid_postfix(region.Address(), &protection), "a protection query before any arm consulted the write traps");
    {
        const GuestArena::KernelWrite kernel(region.base, 16);
        Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(), Page) == 0u, "the first arm protected a page while a kernel write that began before it was open");
        Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(4), Page) == 1u, "a kernel write held open over one page kept another page from being armed");
    }
    Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(), Page) == 1u, "the first arm after the kernel write ended armed nothing");
    GuestWriteWatchWriteTrapState_nid_no_patch(&installed, &everArmed, &registered, &quiet);
    Require(installed && everArmed && quiet == 0u, "the first arm did not install the trap handler");
    {
        const GuestArena::KernelWrite kernel(region.base + Page, 16);
        GuestWriteWatchWriteTrapState_nid_no_patch(&installed, &everArmed, &registered, &quiet);
        Require(registered == 1u && quiet == 0u, "a kernel write after the first arm did not register its range");
    }
}

void CheckHostWrite() {
    Region region(Block);
    Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(), 2 * Page) == 2u, "two pages were not armed");
    {
        const GuestArena::HostWrite write(region.base, 16);
        Require(write.Open(), "a host write over read-write guest memory was refused");
        Require(notices.load() == 1u && noticeLog[0].reason == GuestWriteTrapHost && noticeLog[0].begin == region.Address() && noticeLog[0].end == region.Address(1), "a host write did not push a host notice for the pages it opened");
        Require(Protection(region.base) == PAGE_READWRITE, "a host write did not open its page");
        Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(), Page) == 0u, "a page under a host write was armed");
        region.base[0] = 6;
    }
    Require(Protection(region.base + Page) == PAGE_READONLY, "a host write opened a page outside its range");
    Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(), Page) == 1u, "a page was not armed after its host write ended");
}

void CheckImport() {
    Region region(Block);
    Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(), 2 * Page) == 2u, "two pages were not armed");
    {
        const GuestArena::HostImportAccess access(region.base, 2 * Page);
        Require(Protection(region.base) == PAGE_READWRITE && Protection(region.base + Page) == PAGE_READWRITE, "a host import scope did not open armed pages");
        Require(notices.load() == 1u && noticeLog[0].reason == GuestWriteTrapHost, "a host import scope over armed pages did not push a host notice");
        Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(), Page) == 0u && Protection(region.base) == PAGE_READWRITE, "a page inside an open host import scope was armed");
    }
    Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(), Page) == 1u, "a page was not armed after its host import scope ended");
    GuestWriteWatchDisarmWrites_nid_postfix(region.Address(), Page);
    Require(!GuestWriteWatchWritesArmed_nid_postfix(region.Address(), Page), "pages opened for an import still read as armed");
}

void CheckReadArmRace() {
    Region region(Page);
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix([](std::uintptr_t, std::uintptr_t) {}), "no read trap resolver");
    std::atomic<bool> done{false};
    std::thread armer([&] {
        while (!done.load(std::memory_order_relaxed)) GuestWriteWatchArmWrites_nid_postfix(region.Address(), Page);
    });
    int taken = 0;
    int stale = 0;
    for (int round = 0; round < 20000; ++round) {
        if (GuestWriteWatchTrapReads_nid_postfix(region.Address(), Page)) {
            ++taken;
            GuestWriteWatchReleaseReads_nid_postfix(region.Address(), Page);
        }
        if (GuestWriteWatchWritesArmed_nid_postfix(region.Address(), Page) && Protection(region.base) != PAGE_READONLY) ++stale;
    }
    done.store(true, std::memory_order_relaxed);
    armer.join();
    Require(stale == 0, "a write-trap run stayed armed over a writable page after a read trap took it, in " + std::to_string(stale) + " of 20000 rounds");
    std::printf("read and arm race: %d read traps taken while another thread armed the page, no armed run left over a writable page\n", taken);
}

void CheckBlockArmRace() {
    GuestArena::GuestArenaSetArmGate_nid_no_patch([] { return true; });
    struct Gate {
        ~Gate() { GuestArena::GuestArenaSetArmGate_nid_no_patch(nullptr); }
    } gate;
    Region region(Block);
    const auto collect = [&] {
        std::array<void*, 16> pages{};
        std::size_t count = pages.size();
        Require(GuestArena::GuestArenaCollectWrites_nid_postfix(region.Address(), Block, pages.data(), &count, true), "a private block was not collected");
        return count;
    };
    const auto settle = [&] {
        GuestWriteWatchDisarmWrites_nid_postfix(region.Address(), Block);
        GuestArena::GuestArenaSetProtection_nid_postfix(region.Address(), Block, PAGE_READWRITE);
        static_cast<void>(collect());
        for (int walk = 0; walk < 2; ++walk) Require(collect() == 0u, "a clean private block reported writes");
        Require(Protection(region.base) == PAGE_READWRITE, "a private block was armed before its last clean walk");
    };
    settle();
    static_cast<void>(collect());
    Require(Protection(region.base) == PAGE_READONLY, "a clean private block was not armed");
    Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(5), Page) == 0u, "a page of a block armed for write collection was armed again");
    Require(Protection(region.base) == PAGE_READONLY, "a refused arm opened a block armed for write collection");
    for (int round = 0; round < 4000; ++round) {
        settle();
        std::atomic<int> ready{0};
        const auto meet = [&] {
            ready.fetch_add(1, std::memory_order_acq_rel);
            while (ready.load(std::memory_order_acquire) != 2) {}
        };
        std::thread walker([&] {
            meet();
            static_cast<void>(collect());
        });
        meet();
        static_cast<void>(GuestWriteWatchArmWrites_nid_postfix(region.Address(5), Page));
        walker.join();
        const bool trapped = GuestWriteWatchWritesArmed_nid_postfix(region.Address(5), Page);
        const bool block = Protection(region.base) == PAGE_READONLY;
        Require(!trapped || !block, "a page and the block around it were armed by both write trackers in round " + std::to_string(round));
        const auto before = notices.load();
        region.base[5 * Page] = static_cast<std::uint8_t>(round);
        Require(notices.load() == before + (trapped ? 1u : 0u), "a store to a trapped page beside a block arm pushed no notice");
    }
}

void CheckReadTrap() {
    Region region(Block);
    Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(), Page) == 1u, "a page was not armed");
    static std::atomic<unsigned> resolved{0};
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix([](std::uintptr_t, std::uintptr_t) { resolved.fetch_add(1); }), "no read trap resolver");
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(), Page), "an armed page could not take a read trap");
    Require(notices.load() == 1u && noticeLog[0].reason == GuestWriteTrapHost, "a read trap over an armed page did not push a notice first");
    Require(!GuestWriteWatchWritesArmed_nid_postfix(region.Address(), Page), "a read-trapped page still reads as armed");
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(), Page);
}

void CheckReset() {
    Region region(Block);
    Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(2), Page) == 1u, "a page was not armed");
    GuestArena::GuestArenaReset_nid_postfix(region.base, region.bytes);
    Require(notices.load() == 1u, "resetting an armed range did not push a notice");
    GuestArena::GuestArenaRelease_nid_postfix(region.base, region.bytes);
    region.base = nullptr;
}

void CheckRefused() {
    Region readOnly(Block, PAGE_READONLY);
    Require(GuestWriteWatchArmWrites_nid_postfix(readOnly.Address(), Page) == 0u, "a read-only page was armed");
    Require(Protection(readOnly.base) == PAGE_READONLY, "a refused arm changed the page");
    auto* host = VirtualAlloc(nullptr, Page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(host != nullptr, "cannot allocate host memory");
    if (GuestArena::GuestArenaContains_nid_postfix(host, Page)) {
        VirtualFree(host, 0, MEM_RELEASE);
        return;
    }
    Require(GuestWriteWatchArmWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(host), Page) == 0u, "memory outside the guest arena was armed");
    Require(Protection(host) == PAGE_READWRITE, "a refused arm changed host memory");
    VirtualFree(host, 0, MEM_RELEASE);
}

void CheckThreads() {
    Region region(64 * Page);
    for (std::size_t page = 0; page < 64; ++page) Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(page), Page) == 1u, "a page was not armed");
    std::vector<std::thread> writers;
    for (unsigned thread = 0; thread < 8; ++thread) {
        writers.emplace_back([&, thread] {
            for (std::size_t page = thread; page < 64; page += 8) region.base[page * Page + thread] = static_cast<std::uint8_t>(thread + 1);
            for (std::size_t page = 0; page < 64; ++page) region.base[page * Page + 64 + thread] = static_cast<std::uint8_t>(thread + 1);
        });
    }
    for (auto& writer : writers) writer.join();
    Require(notices.load() == 64u, "concurrent stores to 64 armed pages did not push exactly 64 notices, got " + std::to_string(notices.load()));
    for (std::size_t page = 0; page < 64; ++page)
        for (unsigned thread = 0; thread < 8; ++thread) Require(region.base[page * Page + 64 + thread] == thread + 1, "a concurrent store was lost");
}

void CheckProtection() {
    Region region(2 * Page);
    Region readOnly(Page, PAGE_READONLY);
    Require(GuestWriteWatchArmWrites_nid_postfix(region.Address(), Page) == 1u, "a page was not armed");
    std::uint32_t armed = PAGE_READONLY;
    Require(GuestArena::GuestArenaProtection_nid_postfix(region.Address(), &armed) && armed == PAGE_READWRITE, "an armed page does not read as writable to the logical protection");
    std::uint32_t untouched = PAGE_READWRITE;
    Require(!GuestArena::GuestArenaProtection_nid_postfix(region.Address(1), &untouched) && untouched == PAGE_READWRITE, "an unarmed read-write page changed its logical protection");
    std::uint32_t genuine = PAGE_READONLY;
    Require(!GuestArena::GuestArenaProtection_nid_postfix(readOnly.Address(), &genuine) && genuine == PAGE_READONLY, "a read-only page that is not armed read as writable");
    Require(GuestWritable_nid_no_patch(region.base + 8, 16), "an armed page reads as not writable to the guest writability check");
    Require(GuestWritable_nid_no_patch(region.base + Page - 8, 16), "a range over an armed page and a read-write page reads as not writable");
    Require(!GuestWritable_nid_no_patch(readOnly.base, 16), "a read-only page that is not armed reads as writable to the guest writability check");
    Require(notices.load() == 0u && GuestWriteWatchWritesArmed_nid_postfix(region.Address(), Page), "the writability check fired or lifted an armed page");
    region.base[9] = 0x33;
    std::uint32_t fired = PAGE_READWRITE;
    Require(!GuestArena::GuestArenaProtection_nid_postfix(region.Address(), &fired) && fired == PAGE_READWRITE, "a fired page changed its logical protection");
}

void RunStoreRace(const char* label, unsigned writers, int rounds) {
    constexpr auto Budget = std::chrono::seconds(20);
    Region region(Page);
    std::atomic<bool> done{false};
    std::vector<std::thread> threads;
    for (unsigned writer = 0; writer < writers; ++writer) {
        threads.emplace_back([&, writer] {
            auto* volatile target = region.base + 64 + writer;
            std::uint8_t value = 0;
            while (!done.load(std::memory_order_relaxed)) *target = ++value;
        });
    }
    const auto started = std::chrono::steady_clock::now();
    int round = 0;
    for (; round < rounds && std::chrono::steady_clock::now() - started < Budget; ++round) {
        const auto before = notices.load();
        if (GuestWriteWatchArmWrites_nid_postfix(region.Address(), Page) != 1u) break;
        while (notices.load() == before && std::chrono::steady_clock::now() - started < Budget) std::this_thread::yield();
        if (notices.load() == before) break;
    }
    done.store(true, std::memory_order_relaxed);
    for (auto& thread : threads) thread.join();
    Require(round == rounds, std::string(label) + ": only " + std::to_string(round) + " of " + std::to_string(rounds) + " arms were fired within the time budget");
    std::printf("%s: %d arms of a page that %u threads keep storing to, each fired by a store\n", label, rounds, writers);
}

void CheckArmRace() {
    RunStoreRace("arm race", 1u, 20000);
}

void CheckOpenRace() {
    RunStoreRace("open race", 2u, 2000);
}

double Microseconds(std::chrono::steady_clock::duration duration) {
    return std::chrono::duration<double, std::micro>(duration).count();
}

double Median(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}

void Cost() {
    constexpr std::size_t Pages = 4096;
    constexpr int Rounds = 5;
    Region region(Pages * Page);
    std::vector<double> armOne;
    std::vector<double> trap;
    std::vector<double> runArm16;
    std::vector<double> runArm256;
    std::vector<double> runArm4096;
    std::vector<double> streamTrapped;
    std::vector<double> streamOneRun;
    std::vector<double> streamPlain;
    std::vector<std::uint8_t> source(Pages * Page, 0x5a);
    for (int round = 0; round < Rounds; ++round) {
        auto started = std::chrono::steady_clock::now();
        for (std::size_t page = 0; page < Pages; ++page) GuestWriteWatchArmWrites_nid_postfix(region.Address(page), Page);
        armOne.push_back(Microseconds(std::chrono::steady_clock::now() - started) / Pages);
        const auto before = notices.load();
        started = std::chrono::steady_clock::now();
        for (std::size_t page = 0; page < Pages; ++page) region.base[page * Page] = static_cast<std::uint8_t>(round);
        trap.push_back(Microseconds(std::chrono::steady_clock::now() - started) / Pages);
        Require(notices.load() - before == Pages, "not every armed page fired once");
        for (auto [runPages, results] : {std::pair{std::size_t{16}, &runArm16}, std::pair{std::size_t{256}, &runArm256}, std::pair{Pages, &runArm4096}}) {
            started = std::chrono::steady_clock::now();
            for (std::size_t page = 0; page < Pages; page += runPages) GuestWriteWatchArmWrites_nid_postfix(region.Address(page), runPages * Page);
            results->push_back(Microseconds(std::chrono::steady_clock::now() - started) / (Pages / runPages));
            GuestWriteWatchDisarmWrites_nid_postfix(region.Address(), Pages * Page);
        }
        for (std::size_t page = 0; page < Pages; ++page) GuestWriteWatchArmWrites_nid_postfix(region.Address(page), Page);
        started = std::chrono::steady_clock::now();
        std::memcpy(region.base, source.data(), source.size());
        streamTrapped.push_back(Microseconds(std::chrono::steady_clock::now() - started) / 1000.0);
        GuestWriteWatchArmWrites_nid_postfix(region.Address(), Pages * Page);
        started = std::chrono::steady_clock::now();
        std::memcpy(region.base, source.data(), source.size());
        streamOneRun.push_back(Microseconds(std::chrono::steady_clock::now() - started) / 1000.0);
        started = std::chrono::steady_clock::now();
        std::memcpy(region.base, source.data(), source.size());
        streamPlain.push_back(Microseconds(std::chrono::steady_clock::now() - started) / 1000.0);
    }
    std::uint64_t fired = 0;
    std::uint64_t handlerNanoseconds = 0;
    GuestWriteWatchWriteTrapCounts_nid_postfix(&fired, &handlerNanoseconds, nullptr, nullptr, nullptr);
    std::printf("[write-trap cost] pages %zu, rounds %d, medians\n", Pages, Rounds);
    std::printf("[write-trap cost] arm one page: %.2f us\n", Median(armOne));
    std::printf("[write-trap cost] one trap (store, fault, handler, reprotect, notice): %.2f us per page; handler body %.2f us of it\n", Median(trap), fired == 0 ? 0.0 : static_cast<double>(handlerNanoseconds) / static_cast<double>(fired) / 1000.0);
    std::printf("[write-trap cost] arm a run: 16 pages %.2f us, 256 pages %.2f us, 4096 pages %.2f us per run\n", Median(runArm16), Median(runArm256), Median(runArm4096));
    std::printf("[write-trap cost] 16 MiB memcpy: every page its own armed run %.2f ms, one armed run %.2f ms, unarmed %.2f ms\n", Median(streamTrapped), Median(streamOneRun), Median(streamPlain));
    constexpr std::size_t SweepBytes = std::size_t{1} << 30u;
    auto* watched = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, SweepBytes, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE));
    Require(watched != nullptr, "cannot allocate 1 GiB of write-watched memory");
    const std::size_t sweepPages = SweepBytes / Page;
    std::vector<void*> written(sweepPages);
    for (std::size_t page = 0; page < sweepPages; ++page) watched[page * Page] = 1;
    for (const auto [label, stride] : {std::pair{"0%", std::size_t{0}}, std::pair{"1%", std::size_t{100}}, std::pair{"100%", std::size_t{1}}}) {
        std::vector<double> sweeps;
        std::size_t found = 0;
        for (int round = 0; round < Rounds; ++round) {
            ULONG_PTR count = sweepPages;
            DWORD granularity = 0;
            ResetWriteWatch(watched, SweepBytes);
            if (stride != 0)
                for (std::size_t page = 0; page < sweepPages; page += stride) watched[page * Page] = 2;
            count = sweepPages;
            const auto started = std::chrono::steady_clock::now();
            Require(GetWriteWatch(WRITE_WATCH_FLAG_RESET, watched, SweepBytes, written.data(), &count, &granularity) == 0, "GetWriteWatch failed");
            sweeps.push_back(Microseconds(std::chrono::steady_clock::now() - started) / 1000.0);
            found = count;
        }
        std::printf("[write-trap cost] write-watch sweep of 1 GiB with %s of pages dirty: %.3f ms (%zu pages reported)\n", label, Median(sweeps), found);
    }
    VirtualFree(watched, 0, MEM_RELEASE);
}

}

int main(int argc, char** argv) {
    try {
        if (argc != 2) throw std::invalid_argument("expected one mode");
        if (std::string_view(argv[1]) == "quiet") {
            CheckQuiet();
            std::printf("write trap quiet tests passed\n");
            return 0;
        }
        if (!GuestWriteWatchWriteTrapsAvailable_nid_postfix()) {
            std::printf("write traps unavailable\n");
            return 77;
        }
        GuestWriteWatchSetWriteTrapSink_nid_postfix(&Sink);
        const std::string_view mode(argv[1]);
        if (mode == "guestprotect") CheckGuestProtect();
        else if (mode == "arm") CheckArm();
        else if (mode == "rearm") CheckRearm();
        else if (mode == "disarm") CheckDisarm();
        else if (mode == "overlap") CheckOverlap();
        else if (mode == "host") CheckHostWrite();
        else if (mode == "readtrap") CheckReadTrap();
        else if (mode == "readarmrace") CheckReadArmRace();
        else if (mode == "blockarmrace") CheckBlockArmRace();
        else if (mode == "import") CheckImport();
        else if (mode == "reset") CheckReset();
        else if (mode == "refused") CheckRefused();
        else if (mode == "threads") CheckThreads();
        else if (mode == "protection") CheckProtection();
        else if (mode == "armrace") CheckArmRace();
        else if (mode == "openrace") CheckOpenRace();
        else if (mode == "cost") Cost();
        else throw std::invalid_argument("unknown mode");
        std::printf("windows write trap %s passed\n", argv[1]);
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
