#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PageDigest.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#if defined(__linux__)
#include <unistd.h>
#endif

namespace {

namespace GuestMemory = AgcDriver::GuestMemory;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

constexpr std::size_t Bytes = 64 * 1024;
constexpr std::size_t WriteLogRecords = 4096;
#ifdef _WIN32
constexpr bool RangedWrites = true;
#else
constexpr bool RangedWrites = false;
#endif
constexpr auto HostWriteReason = RangedWrites ? &GuestMemory::DigestMemoCounts::hostWritesOver : &GuestMemory::DigestMemoCounts::hostWritesAnywhere;

std::uintptr_t pendingBegin = 0;
std::uintptr_t pendingEnd = 0;

bool PendingOver(std::uint64_t address, std::size_t bytes) {
    return address < pendingEnd && pendingBegin < address + bytes;
}

std::atomic<int> openWritePhase{0};

void PauseOpenWrite() {
    int armed = 1;
    if (!openWritePhase.compare_exchange_strong(armed, 2)) return;
    while (openWritePhase.load() != 3) std::this_thread::yield();
}

std::uintptr_t flushTarget = 0;
bool flushArmed = false;

void WriteBackOnFlush(std::uint64_t, std::size_t) {
    if (!flushArmed) return;
    flushArmed = false;
    const std::array<std::byte, 1> written{*reinterpret_cast<const std::byte*>(flushTarget) ^ std::byte{0x10}};
    GuestMemory::StoreOwnBytes(flushTarget, written);
}

class Fixture {
public:
    explicit Fixture([[maybe_unused]] int shared = -1) {
#ifdef _WIN32
        source = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(Bytes, 65536));
        Require(source != nullptr, "cannot reserve the memo fixture");
        GuestArena::GuestArenaCommit_nid_postfix(source, Bytes, PAGE_READWRITE, Bytes);
#else
        const int flags = shared < 0 ? MAP_PRIVATE | MAP_ANONYMOUS : MAP_SHARED;
        void* mapped = mmap(nullptr, Bytes, PROT_READ | PROT_WRITE, flags, shared, 0);
        Require(mapped != MAP_FAILED, "cannot map the memo fixture");
        source = static_cast<std::byte*>(mapped);
#endif
        { GuestAllocations::Mutation mutation; mutation.Add(source, Bytes, true, true, false); }
        for (std::size_t index = 0; index < Bytes; ++index) source[index] = static_cast<std::byte>(index * 13 >> 2);
#ifndef _WIN32
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(source, Bytes);
#endif
    }

    ~Fixture() {
        { GuestAllocations::Mutation mutation; mutation.Remove(source); }
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(source, Bytes);
        GuestArena::GuestArenaRelease_nid_postfix(source, Bytes);
#else
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(source, Bytes);
        munmap(source, Bytes);
#endif
    }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;

    void Remap() {
        GuestAllocations::Mutation mutation;
        mutation.Protect(source, Bytes, true, true, false, [] {});
    }

    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(source); }

    std::byte* source = nullptr;
};

void Run(std::string_view mode) {
    const auto expected = mode == "on" ? GuestMemory::DigestMemoMode::On : mode == "verify" ? GuestMemory::DigestMemoMode::Verify : GuestMemory::DigestMemoMode::Off;
    const bool memo = expected != GuestMemory::DigestMemoMode::Off;
    Fixture fixture;
    constexpr std::size_t offset = 0x123;
    constexpr std::size_t length = 5 * GuestMemory::DigestPageBytes + 77;
    const auto address = fixture.Address() + offset;
    GuestMemory::DigestMemo state;
    const std::span snapshot(fixture.source + offset, length);
    state.Reset(address, snapshot);
    GuestMemory::BumpCollectEpoch();
    Require(GuestMemory::CollectEpoch() != 0, "the test thread has no collect epoch");
    auto* const byte = fixture.source + offset + 3 * GuestMemory::DigestPageBytes + 5;
    const auto check = [&](bool pending = false) { return GuestMemory::EqualsCommittedDigestsOnce(address, length, state, pending); };

    Require(check(), "unchanged guest memory did not match its digests");
    auto before = GuestMemory::DigestMemoCounted();
    Require(check(), "a repeat check of unchanged guest memory did not match");
    auto after = GuestMemory::DigestMemoCounted();
    Require(after.hits - before.hits == (memo ? 1u : 0u), memo ? "a repeat check inside one collect epoch was not answered from the memo" : "the memo answered with the switch off");

    const std::vector<std::byte> different(length);
    state.Reset(address, different);
    Require(!check(), "replacing the expected digests reused an earlier match");
    Require(GuestMemory::DigestMemoCounted().mismatches == after.mismatches, "changing the expected digests registered as a verify mismatch");
    state.Reset(address, snapshot);
    Require(check(), "restoring the expected digests did not match");

    *byte ^= std::byte{0x40};
    before = GuestMemory::DigestMemoCounted();
    const bool unsignalled = check();
    after = GuestMemory::DigestMemoCounted();
    if (expected == GuestMemory::DigestMemoMode::On) Require(unsignalled, "a store with no ordering point since the last match was compared, the memo should have answered");
    if (expected == GuestMemory::DigestMemoMode::Off) Require(!unsignalled, "with the switch off a store was missed");
    if (expected == GuestMemory::DigestMemoMode::Verify) {
        Require(!unsignalled, "verify mode answered from the memo over a changed byte");
        Require(after.mismatches - before.mismatches == 1, "verify mode did not count the store it caught as a mismatch");
    }
    *byte ^= std::byte{0x40};
    Require(check(), "guest memory changed back did not match");

    struct Invalidator {
        const char* name;
        std::function<void()> run;
        std::uint64_t GuestMemory::DigestMemoCounts::* reason;
    };
    std::vector<Invalidator> invalidators{
        {"a collect epoch bump (a submission, wait, drain or reap)", [] { GuestMemory::BumpCollectEpoch(); }, &GuestMemory::DigestMemoCounts::epoch},
        {"an unranged driver store", [] { GuestMemory::BreakProofs(); }, &GuestMemory::DigestMemoCounts::storesAnywhere},
        {"a host write over the range", [&] { const GuestArena::HostWrite write(byte, 1); }, HostWriteReason},
        {"a guest signal (EOP interrupt or flip)", [] { GuestMemory::NoteGuestSignal(); }, &GuestMemory::DigestMemoCounts::signals},
        {"a mapping change", [&] { fixture.Remap(); }, &GuestMemory::DigestMemoCounts::mapping},
    };
    if (RangedWrites || GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(fixture.Address(), Bytes)) {
        invalidators.push_back({"an unwatch", [&] { GuestMemory::Unwatch(fixture.Address(), Bytes); }, &GuestMemory::DigestMemoCounts::unwatched});
    }
    for (const auto& invalidator : invalidators) {
        Require(check(), std::string("unchanged guest memory did not match before ") + invalidator.name);
        *byte ^= std::byte{0x08};
        invalidator.run();
        before = GuestMemory::DigestMemoCounted();
        Require(!check(), std::string("a store followed by ") + invalidator.name + " was not caught");
        after = GuestMemory::DigestMemoCounted();
        if (memo && invalidator.reason != nullptr) Require(after.*invalidator.reason - before.*invalidator.reason == 1, std::string("the miss after ") + invalidator.name + " was not counted under its reason");
        *byte ^= std::byte{0x08};
        Require(check(), std::string("guest memory changed back after ") + invalidator.name + " did not match");
    }

    Require(check(), "unchanged guest memory did not match before a host write elsewhere");
    { const GuestArena::HostWrite write(fixture.source + Bytes - 64, 16); }
    before = GuestMemory::DigestMemoCounted();
    Require(check(), "unchanged guest memory did not match after a host write elsewhere");
    after = GuestMemory::DigestMemoCounted();
    if (RangedWrites) Require(after.hits - before.hits == (memo ? 1u : 0u), memo ? "a host write outside the range ended the match" : "the memo answered with the switch off");
    else if (memo) Require(after.hostWritesAnywhere - before.hostWritesAnywhere == 1, "a host write recorded anywhere did not end the match");

    Require(check(), "unchanged guest memory did not match before a host write");
    {
        GuestArena::HostWrite write(byte, 1);
        before = GuestMemory::DigestMemoCounted();
        Require(check(), "unchanged guest memory did not match while a host write was open over it");
        after = GuestMemory::DigestMemoCounted();
        if (memo) Require(after.*HostWriteReason - before.*HostWriteReason == 1 && after.openWrites - before.openWrites == 1, "a match taken while a host write was open over the range was kept");
        before = GuestMemory::DigestMemoCounted();
        Require(check(), "unchanged guest memory did not match on a second check while a host write was open over it");
        after = GuestMemory::DigestMemoCounted();
        Require(after.hits == before.hits, "a check while a host write was open over the range was answered from the memo");
        *byte ^= std::byte{0x04};
    }
    before = GuestMemory::DigestMemoCounted();
    Require(!check(), "a host write that wrote before it closed was not caught");
    after = GuestMemory::DigestMemoCounted();
    if (memo) Require(after.first - before.first == 1, "the check after an open host write closed did not start from an empty memo");
    *byte ^= std::byte{0x04};
    Require(check(), "guest memory changed back after a host write did not match");

    Require(check(), "unchanged guest memory did not match before a driver store elsewhere");
    const std::array<std::byte, 8> outside{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}, std::byte{5}, std::byte{6}, std::byte{7}, std::byte{8}};
    GuestMemory::StoreOwnBytes(fixture.Address() + Bytes - 256, outside);
    before = GuestMemory::DigestMemoCounted();
    Require(check(), "unchanged guest memory did not match after a driver store elsewhere");
    after = GuestMemory::DigestMemoCounted();
    if (RangedWrites) Require(after.hits - before.hits == (memo ? 1u : 0u), memo ? "a driver store outside the range ended the match" : "the memo answered with the switch off");
    else if (memo) Require(after.storesAnywhere - before.storesAnywhere == 1, "a driver store recorded as a store anywhere did not end the match");
    const std::array<std::byte, 1> inside{*byte ^ std::byte{0x20}};
    GuestMemory::StoreOwnBytes(reinterpret_cast<std::uintptr_t>(byte), inside);
    before = GuestMemory::DigestMemoCounted();
    Require(!check(), "a driver store inside the range was not caught");
    after = GuestMemory::DigestMemoCounted();
    if (memo) Require(after.*(RangedWrites ? &GuestMemory::DigestMemoCounts::storesOver : &GuestMemory::DigestMemoCounts::storesAnywhere) - before.*(RangedWrites ? &GuestMemory::DigestMemoCounts::storesOver : &GuestMemory::DigestMemoCounts::storesAnywhere) == 1, "the miss after a driver store inside the range was not counted as a store");
    *byte ^= std::byte{0x20};
    Require(check(), "guest memory changed back after a driver store did not match");

    Require(check(), "unchanged guest memory did not match before a driver store was open over it");
    bool openMatched = false;
    bool openStale = true;
    std::uint64_t openRefused = 0;
    GuestMemory::StoreOwnBytes(reinterpret_cast<std::uintptr_t>(byte), 1, [&] {
        const auto start = GuestMemory::DigestMemoCounted();
        openMatched = check();
        openRefused = GuestMemory::DigestMemoCounted().openWrites - start.openWrites;
        *byte ^= std::byte{0x80};
        openStale = check();
    });
    Require(openMatched, "unchanged guest memory did not match while a driver store was open over it");
    Require(!openStale, "a driver store that wrote before it closed was answered from a match taken while it was open");
    if (memo) Require(openRefused == 1, "a match taken while a driver store was open over the range was kept");
    Require(!check(), "a driver store that closed was not caught");
    *byte ^= std::byte{0x80};
    Require(check(), "guest memory changed back after an open driver store did not match");

    if (memo) {
        Require(check(), "unchanged guest memory did not match before a host write was registered over it");
        openWritePhase.store(1);
        GuestArena::GuestArenaSetOpenWriteHook_nid_no_patch(&PauseOpenWrite);
        std::thread writer([&] {
            const GuestArena::HostWrite write(byte, 1);
            *byte ^= std::byte{0x01};
        });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (openWritePhase.load() == 1 && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
        const bool paused = openWritePhase.load() == 2;
        before = GuestMemory::DigestMemoCounted();
        const bool registered = check();
        after = GuestMemory::DigestMemoCounted();
        openWritePhase.store(3);
        writer.join();
        GuestArena::GuestArenaSetOpenWriteHook_nid_no_patch(nullptr);
        Require(paused, "the host write never stopped between its registration and its write record");
        Require(registered, "unchanged guest memory did not match while a host write was registered over it");
        Require(after.hits == before.hits && after.openWrites - before.openWrites == 1, "a check while a host write was registered over the range but not yet logged was answered from the memo");
        Require(!check(), "a host write registered during a check was hidden after it closed");
        *byte ^= std::byte{0x01};
        Require(check(), "guest memory changed back after a host write registered during a check did not match");
    }

    flushTarget = reinterpret_cast<std::uintptr_t>(byte);
    flushArmed = true;
    const auto previousHook = GuestMemory::CurrentFlushHook();
    GuestMemory::SetFlushHook(&WriteBackOnFlush);
    const bool flushed = check();
    GuestMemory::SetFlushHook(previousHook);
    Require(!flushArmed, "the flush hook did not run on a memo check");
    Require(!flushed, "a write-back made by the flush of a memo check was not caught");
    *byte ^= std::byte{0x10};
    Require(check(), "guest memory changed back after the flush write-back did not match");

    Require(check(), "unchanged guest memory did not match before a pending GPU write");
    *byte ^= std::byte{0x02};
    Require(!check(true), "a store under a pending GPU write was answered from the memo");
    *byte ^= std::byte{0x02};
    Require(check(true), "guest memory under a pending GPU write did not match");
    before = GuestMemory::DigestMemoCounted();
    Require(check(true), "guest memory under a pending GPU write did not match on the second check");
    after = GuestMemory::DigestMemoCounted();
    Require(after.hits == before.hits, "a check under a pending GPU write was answered from the memo");

    Require(check(), "unchanged guest memory did not match before a shorter range");
    Require(!GuestMemory::EqualsCommittedDigestsOnce(address, length - 1, state, false), "a memo taken over one range answered for another");

    Require(check(), "unchanged guest memory did not match before another thread's check");
    bool otherEqual = false;
    bool otherEmpty = false;
    std::uint64_t otherNoEpoch = 0;
    std::uint64_t adopted = 0;
    std::thread other([&] {
        GuestMemory::AdoptLatestCollectEpoch();
        adopted = GuestMemory::CollectEpoch();
        auto copied = state;
        const auto start = GuestMemory::DigestMemoCounted();
        otherEqual = GuestMemory::EqualsCommittedDigestsOnce(address, length, copied, false);
        otherNoEpoch = GuestMemory::DigestMemoCounted().noEpoch - start.noEpoch;
        otherEmpty = !copied.HasMatch();
    });
    other.join();
    Require(otherEqual, "unchanged guest memory did not match on a thread that adopted a collect epoch");
    if (memo) {
        Require(adopted != 0, "the second thread did not adopt a collect epoch");
        Require(otherNoEpoch == 1 && otherEmpty, "a thread that adopted a collect epoch without bumping its own took a memo");
    }

    Require(check(), "unchanged guest memory did not match before the GPU lock was taken");
    { const std::lock_guard gpuLock(GuestMemory::GpuMutex()); }
    before = GuestMemory::DigestMemoCounted();
    Require(check(), "unchanged guest memory did not match after the GPU lock was taken");
    after = GuestMemory::DigestMemoCounted();
    Require(after.hits - before.hits == (memo ? 1u : 0u), memo ? "taking the GPU lock ended the match" : "the memo answered with the switch off");

    Require(check(), "unchanged guest memory did not match before the write log overflowed");
    for (std::size_t round = 0; round < WriteLogRecords / 2 + 1; ++round) {
        GuestMemory::StoreOwnBytes(fixture.Address() + Bytes - 256, outside);
        const GuestArena::HostWrite write(fixture.source + Bytes - 64, 16);
    }
    before = GuestMemory::DigestMemoCounted();
    Require(check(), "unchanged guest memory did not match after the write log overflowed");
    after = GuestMemory::DigestMemoCounted();
    if (memo) Require(after.hostWritesAnywhere - before.hostWritesAnywhere == 1 && after.hits == before.hits, "a write log overflow did not end the match");
#ifndef _WIN32
    pendingBegin = fixture.Address();
    pendingEnd = pendingBegin + Bytes;
    const auto checkUnlisted = [&] { return GuestMemory::EqualsCommittedDigestsOnce(address, length, state, false, &PendingOver); };
    Require(checkUnlisted(), "unchanged guest memory did not match while a GPU write was pending through aliases that cannot be listed");
    before = GuestMemory::DigestMemoCounted();
    Require(checkUnlisted(), "unchanged guest memory did not match on a second check while a GPU write was pending through aliases that cannot be listed");
    after = GuestMemory::DigestMemoCounted();
    Require(after.hits == before.hits && !state.HasMatch(), "a check whose aliases could not be listed was answered from the memo or kept its match");
    if (memo) Require(after.unlisted - before.unlisted == 1, "a check whose aliases could not be listed was not counted as unlisted");
    *byte ^= std::byte{0x01};
    Require(!checkUnlisted(), "a store after checks whose aliases could not be listed was hidden");
    *byte ^= std::byte{0x01};
    pendingBegin = pendingEnd = 0;
#endif
    std::printf("%s", GuestMemory::DigestMemoReport().c_str());
}

#if defined(__linux__)
void RunUnwatchedAlias(std::string_view mode) {
    if (mode == "off" || !GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) return;
    struct Backing {
        int fd = memfd_create("digest-alias", MFD_CLOEXEC);
        ~Backing() { if (fd >= 0) close(fd); }
    } backing;
    Require(backing.fd >= 0 && ftruncate(backing.fd, Bytes) == 0, "cannot create the shared digest backing");
    const Fixture first(backing.fd);
    const Fixture peer(backing.fd);
    if (!GuestWriteWatch::GuestWriteWatchAlias_nid_postfix(first.source, peer.source, Bytes)) {
        std::puts("mapped alias digest test skipped: shared views could not be watched");
        return;
    }
    GuestMemory::DigestMemo state;
    state.Reset(first.Address(), std::span(first.source, Bytes));
    GuestMemory::BumpCollectEpoch();
    const auto check = [&] { return GuestMemory::EqualsCommittedDigestsOnce(first.Address(), Bytes, state, false); };
    Require(check() && state.HasMatch(), "a complete alias listing did not permit a digest memo");
    GuestMemory::Unwatch(peer.Address(), Bytes);
    Require(check() && !state.HasMatch(), "a digest memo was kept while a mapped peer was unwatched");
    peer.source[17] ^= std::byte{1};
    Require(!check(), "a write through a mapped unwatched peer was hidden by a digest memo");
    std::puts("mapped unwatched alias digest test passed");
}
#endif

#ifdef _WIN32
void RunAliases(std::string_view mode) {
    const bool memo = mode != "off";
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Bytes, nullptr);
    Require(section != nullptr, "cannot create the alias backing");
    auto* const memory = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(5 * Bytes, 65536));
    Require(memory != nullptr, "cannot reserve the alias views");
    GuestArena::GuestArenaMap_nid_postfix(memory, Bytes, section, 0, PAGE_READWRITE);
    GuestArena::GuestArenaMap_nid_postfix(memory + Bytes, Bytes, section, 0, PAGE_READWRITE);
    { GuestAllocations::Mutation mutation; mutation.Add(memory, 2 * Bytes, true, true, false); }
    auto* const view = memory;
    auto* const alias = memory + Bytes;
    {
        const GuestArena::HostWrite fill(view, Bytes);
        for (std::size_t index = 0; index < Bytes; ++index) view[index] = static_cast<std::byte>(index * 7 >> 1);
    }
    Require(alias[Bytes / 2] == view[Bytes / 2], "the two views do not share their backing");
    constexpr std::size_t offset = 0x40;
    constexpr std::size_t length = 2 * GuestMemory::DigestPageBytes;
    const auto address = reinterpret_cast<std::uintptr_t>(view + offset);
    GuestMemory::DigestMemo state;
    const std::span snapshot(view + offset, length);
    state.Reset(address, snapshot);
    GuestMemory::BumpCollectEpoch();
    const auto check = [&] { return GuestMemory::EqualsCommittedDigestsOnce(address, length, state, false); };
    auto* const shared = alias + offset + GuestMemory::DigestPageBytes + 9;

    Require(check(), "the first view did not match its digests");
    { const GuestArena::HostWrite elsewhere(alias + Bytes - 128, 16); }
    auto before = GuestMemory::DigestMemoCounted();
    Require(check(), "the first view did not match after a host write to another part of the backing");
    auto after = GuestMemory::DigestMemoCounted();
    Require(after.hits - before.hits == (memo ? 1u : 0u), memo ? "a host write through the alias to another part of the backing ended the match" : "the memo answered with the switch off");

    {
        const GuestArena::HostWrite write(shared, 1);
        *shared ^= std::byte{0x40};
    }
    before = GuestMemory::DigestMemoCounted();
    Require(!check(), "a host write through another alias of the backing was answered from the memo");
    after = GuestMemory::DigestMemoCounted();
    if (memo) Require(after.hostWritesOver - before.hostWritesOver == 1, "the miss after a host write through another alias was not counted as an overlapping host write");
    {
        const GuestArena::HostWrite write(shared, 1);
        *shared ^= std::byte{0x40};
    }
    Require(check(), "the first view changed back did not match");

    Require(check(), "the first view did not match before a driver store through the alias");
    const std::array<std::byte, 1> stored{*shared ^ std::byte{0x20}};
    GuestMemory::StoreOwnBytes(reinterpret_cast<std::uintptr_t>(shared), stored);
    before = GuestMemory::DigestMemoCounted();
    Require(!check(), "a driver store through another alias of the backing was answered from the memo");
    after = GuestMemory::DigestMemoCounted();
    if (memo) Require(after.storesOver - before.storesOver == 1, "the miss after a driver store through another alias was not counted as an overlapping store");
    {
        const GuestArena::HostWrite write(shared, 1);
        *shared = view[offset + GuestMemory::DigestPageBytes + 9] ^ std::byte{0x20};
    }
    Require(check(), "the first view changed back after a driver store through the alias did not match");

    const auto checkPending = [&] { return GuestMemory::EqualsCommittedDigestsOnce(address, length, state, false, &PendingOver); };
    Require(checkPending(), "the first view did not match before a GPU write was pending through the alias");
    auto* const device = static_cast<std::byte*>(MapViewOfFile(section, FILE_MAP_ALL_ACCESS, 0, 0, Bytes));
    Require(device != nullptr, "cannot map a host view of the alias backing");
    pendingBegin = reinterpret_cast<std::uintptr_t>(alias + offset);
    pendingEnd = pendingBegin + length;
    Require(checkPending(), "the first view did not match while a GPU write was pending through the alias");
    device[offset + GuestMemory::DigestPageBytes + 9] ^= std::byte{0x08};
    const bool pendingStale = checkPending();
    device[offset + GuestMemory::DigestPageBytes + 9] ^= std::byte{0x08};
    pendingBegin = pendingEnd = 0;
    UnmapViewOfFile(device);
    Require(!pendingStale, "a GPU write pending through another alias of the backing was answered from the memo");
    Require(checkPending(), "the first view did not match after the GPU write through the alias was undone");

    auto* const late = memory + 2 * Bytes;
    const auto lateAddress = reinterpret_cast<std::uintptr_t>(late + offset);
    GuestMemory::DigestMemo lateState;
    lateState.Reset(lateAddress, snapshot);
    const auto checkLate = [&] { return GuestMemory::EqualsCommittedDigestsOnce(lateAddress, length, lateState, false); };
    bool lateMatched = false;
    bool lateStale = true;
    std::uint64_t lateRefused = 0;
    {
        const GuestArena::HostWrite write(view + offset, length);
        GuestArena::GuestArenaMap_nid_postfix(late, Bytes, section, 0, PAGE_READWRITE);
        { GuestAllocations::Mutation mutation; mutation.Add(late, Bytes, true, true, false); }
        const auto start = GuestMemory::DigestMemoCounted();
        lateMatched = checkLate();
        lateRefused = GuestMemory::DigestMemoCounted().openWrites - start.openWrites;
        view[offset + 3] ^= std::byte{0x10};
        lateStale = checkLate();
    }
    Require(lateMatched, "a view mapped while a host write was open did not match its digests");
    Require(!lateStale, "a view mapped while a host write was open through another view was answered from the memo after the write");
    if (memo) Require(lateRefused == 1, "a match on a view mapped while a host write was open through another view was kept");
    {
        const GuestArena::HostWrite write(view + offset + 3, 1);
        view[offset + 3] ^= std::byte{0x10};
    }

    for (std::size_t index = 3; index < 5; ++index) {
        GuestArena::GuestArenaMap_nid_postfix(memory + index * Bytes, Bytes, section, 0, PAGE_READWRITE);
        GuestAllocations::Mutation mutation;
        mutation.Add(memory + index * Bytes, Bytes, true, true, false);
    }
    Require(check(), "the first view did not match before a host write needing more than four ranges");
    { const GuestArena::HostWrite elsewhere(alias + Bytes - 128, 16); }
    before = GuestMemory::DigestMemoCounted();
    Require(check(), "the first view did not match after a host write needing more than four ranges");
    after = GuestMemory::DigestMemoCounted();
    if (memo) Require(after.hits - before.hits == 1 && after.hostWritesAnywhere == before.hostWritesAnywhere, "a host write to another part of five views of one backing ended the match");
    for (std::size_t index = 0; index < 5; ++index) {
        auto* const written = memory + index * Bytes + offset + GuestMemory::DigestPageBytes + 9;
        const auto flip = [&] {
            const GuestArena::HostWrite write(written, 1);
            *written ^= std::byte{0x20};
        };
        flip();
        before = GuestMemory::DigestMemoCounted();
        Require(!check(), "a host write through one of five views of one backing was answered from the memo");
        after = GuestMemory::DigestMemoCounted();
        if (memo) Require(after.hostWritesOver - before.hostWritesOver == 1, "a host write through one of five views of one backing was not counted as an overlapping host write");
        flip();
        Require(check(), "the first view did not match after a host write through one of five views was undone");
    }
    {
        const GuestArena::HostWrite write(memory + 3 * Bytes + offset, 1);
        before = GuestMemory::DigestMemoCounted();
        Require(check(), "the first view did not match while a host write was open through one of five views");
        after = GuestMemory::DigestMemoCounted();
        if (memo) Require(after.openWrites - before.openWrites == 1 && after.hits == before.hits && !state.HasMatch(), "a match was kept while a host write was open through one of five views");
    }
    Require(check(), "the first view did not match after a host write open through one of five views ended");
    pendingBegin = reinterpret_cast<std::uintptr_t>(memory + 4 * Bytes + offset);
    pendingEnd = pendingBegin + length;
    Require(checkPending(), "the first view did not match while a GPU write was pending through one of five views");
    before = GuestMemory::DigestMemoCounted();
    Require(checkPending(), "the first view did not match on a second check while a GPU write was pending through one of five views");
    after = GuestMemory::DigestMemoCounted();
    pendingBegin = pendingEnd = 0;
    Require(after.hits == before.hits && !state.HasMatch(), "a check whose five views could not be listed was answered from the memo or kept its match");
    if (memo) Require(after.unlisted - before.unlisted == 1, "a check whose five views could not be listed was not counted as unlisted");

    {
        GuestAllocations::Mutation mutation;
        mutation.Remove(memory);
        for (std::size_t index = 2; index < 5; ++index) mutation.Remove(memory + index * Bytes);
    }
    GuestArena::GuestArenaReset_nid_postfix(memory, 5 * Bytes);
    GuestArena::GuestArenaRelease_nid_postfix(memory, 5 * Bytes);
    GuestArena::GuestArenaForgetSection_nid_postfix(section);
    CloseHandle(section);
    std::printf("%s", GuestMemory::DigestMemoReport().c_str());
}

void RunSpacedAliases(std::string_view mode) {
    const bool memo = mode != "off";
    constexpr std::array<std::size_t, 5> slots{0, 1, 5, 8, 11};
    constexpr std::size_t length = 2 * GuestMemory::DigestPageBytes;
    constexpr std::size_t middle = Bytes / 2;
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Bytes, nullptr);
    Require(section != nullptr, "cannot create the backing of spaced views");
    auto* const memory = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix((slots.back() + 1) * Bytes, 65536));
    Require(memory != nullptr, "cannot reserve spaced views");
    for (const auto slot : slots) {
        GuestArena::GuestArenaMap_nid_postfix(memory + slot * Bytes, Bytes, section, 0, PAGE_READWRITE);
        GuestAllocations::Mutation mutation;
        mutation.Add(memory + slot * Bytes, Bytes, true, true, false);
    }
    {
        const GuestArena::HostWrite fill(memory, Bytes);
        for (std::size_t index = 0; index < Bytes; ++index) memory[index] = static_cast<std::byte>(index * 3 >> 1);
    }
    GuestMemory::BumpCollectEpoch();
    const auto check = [&](std::byte* checked, GuestMemory::DigestMemo& state) { return GuestMemory::EqualsCommittedDigestsOnce(reinterpret_cast<std::uintptr_t>(checked), length, state, false); };
    const auto flip = [&](std::byte* written) {
        const GuestArena::HostWrite write(written, 1);
        *written ^= std::byte{0x20};
    };
    for (const auto checkedSlot : slots) {
        auto* const checked = memory + checkedSlot * Bytes;
        GuestMemory::DigestMemo state;
        state.Reset(reinterpret_cast<std::uintptr_t>(checked), std::span(checked, length));
        Require(check(checked, state), "a spaced view did not match its digests");
        for (const auto writtenSlot : slots) {
            auto* const written = memory + writtenSlot * Bytes + GuestMemory::DigestPageBytes + 9;
            flip(written);
            Require(!check(checked, state), "a host write through one spaced view was answered from the memo of another");
            flip(written);
            Require(check(checked, state), "a spaced view did not match after a host write through another was undone");
        }
    }

    auto* const joined = memory + middle;
    auto* const apart = memory + 5 * Bytes + middle;
    GuestMemory::DigestMemo joinedState;
    GuestMemory::DigestMemo apartState;
    joinedState.Reset(reinterpret_cast<std::uintptr_t>(joined), std::span(joined, length));
    apartState.Reset(reinterpret_cast<std::uintptr_t>(apart), std::span(apart, length));
    Require(check(joined, joinedState) && check(apart, apartState), "the middle of a spaced view did not match its digests");
    { const GuestArena::HostWrite elsewhere(memory + 9, 1); }
    auto before = GuestMemory::DigestMemoCounted();
    Require(check(joined, joinedState), "memory between two joined ranges did not match after a host write beside it");
    auto after = GuestMemory::DigestMemoCounted();
    if (memo) Require(after.hostWritesOver - before.hostWritesOver == 1 && after.hits == before.hits, "the closest two of five ranges were not joined");
    before = GuestMemory::DigestMemoCounted();
    Require(check(apart, apartState), "memory between two ranges far apart did not match after a host write beside it");
    after = GuestMemory::DigestMemoCounted();
    if (memo) Require(after.hits - before.hits == 1, "a host write ended a match between two ranges that are not the closest");

    {
        GuestAllocations::Mutation mutation;
        for (const auto slot : slots) mutation.Remove(memory + slot * Bytes);
    }
    GuestArena::GuestArenaReset_nid_postfix(memory, (slots.back() + 1) * Bytes);
    GuestArena::GuestArenaRelease_nid_postfix(memory, (slots.back() + 1) * Bytes);
    GuestArena::GuestArenaForgetSection_nid_postfix(section);
    CloseHandle(section);
}

void RunManyAliases(std::string_view mode) {
    const bool memo = mode != "off";
    constexpr std::size_t Listed = 64;
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Bytes, nullptr);
    Require(section != nullptr, "cannot create the backing of many views");
    auto* const memory = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix((Listed + 1) * Bytes, 65536));
    Require(memory != nullptr, "cannot reserve many views");
    const auto map = [&](std::size_t index) {
        GuestArena::GuestArenaMap_nid_postfix(memory + index * Bytes, Bytes, section, 0, PAGE_READWRITE);
        GuestAllocations::Mutation mutation;
        mutation.Add(memory + index * Bytes, Bytes, true, true, false);
    };
    for (std::size_t index = 0; index < Listed; ++index) map(index);
    {
        const GuestArena::HostWrite fill(memory, Bytes);
        for (std::size_t index = 0; index < Bytes; ++index) memory[index] = static_cast<std::byte>(index * 5 >> 1);
    }
    constexpr std::size_t length = 2 * GuestMemory::DigestPageBytes;
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    GuestMemory::DigestMemo state;
    state.Reset(address, std::span(memory, length));
    GuestMemory::BumpCollectEpoch();
    const auto check = [&] { return GuestMemory::EqualsCommittedDigestsOnce(address, length, state, false); };
    const auto flip = [&](std::byte* written) {
        const GuestArena::HostWrite write(written, 1);
        *written ^= std::byte{0x20};
    };
    Require(check(), "the first of 64 views did not match its digests");
    { const GuestArena::HostWrite elsewhere(memory + Bytes - 128, 16); }
    auto before = GuestMemory::DigestMemoCounted();
    Require(check(), "the first of 64 views did not match after a host write to another part of the backing");
    auto after = GuestMemory::DigestMemoCounted();
    if (memo) Require(after.hits - before.hits == 1, "a host write to another part of 64 views of one backing ended the match");
    for (std::size_t index = 0; index < Listed; ++index) {
        auto* const written = memory + index * Bytes + GuestMemory::DigestPageBytes + 9;
        flip(written);
        Require(!check(), "a host write through one of 64 views of one backing was answered from the memo");
        flip(written);
        Require(check(), "the first of 64 views did not match after a host write through one of them was undone");
    }
    map(Listed);
    Require(check(), "the first of 65 views did not match its digests");
    { const GuestArena::HostWrite elsewhere(memory + Bytes - 128, 16); }
    before = GuestMemory::DigestMemoCounted();
    Require(check(), "the first of 65 views did not match after a host write to another part of the backing");
    after = GuestMemory::DigestMemoCounted();
    if (memo) Require(after.hostWritesAnywhere - before.hostWritesAnywhere == 1 && after.hits == before.hits, "a host write over 65 views of one backing was not recorded as a write anywhere");
    {
        GuestAllocations::Mutation mutation;
        for (std::size_t index = 0; index <= Listed; ++index) mutation.Remove(memory + index * Bytes);
    }
    GuestArena::GuestArenaReset_nid_postfix(memory, (Listed + 1) * Bytes);
    GuestArena::GuestArenaRelease_nid_postfix(memory, (Listed + 1) * Bytes);
    GuestArena::GuestArenaForgetSection_nid_postfix(section);
    CloseHandle(section);
}

void RunRepeatedLargeWrites(std::string_view mode) {
    const bool memo = mode != "off";
    const auto backing = [] {
        HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Bytes, nullptr);
        Require(section != nullptr, "cannot create a backing for repeated large writes");
        return section;
    };
    HANDLE first = backing();
    HANDLE second = backing();
    auto* const memory = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(3 * Bytes, 65536));
    Require(memory != nullptr, "cannot reserve the views for repeated large writes");
    const auto map = [&](std::size_t index, HANDLE section) {
        GuestArena::GuestArenaMap_nid_postfix(memory + index * Bytes, Bytes, section, 0, PAGE_READWRITE);
        GuestAllocations::Mutation mutation;
        mutation.Add(memory + index * Bytes, Bytes, true, true, false);
    };
    const auto unmap = [&](std::size_t index) {
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(memory + index * Bytes);
        }
        GuestArena::GuestArenaReset_nid_postfix(memory + index * Bytes, Bytes);
    };
    const auto touch = [&] { const GuestArena::HostWrite write(memory, Bytes); };
    const auto flip = [&] {
        const GuestArena::HostWrite write(memory, Bytes);
        memory[GuestMemory::DigestPageBytes + 9] ^= std::byte{0x20};
    };
    constexpr std::size_t length = 2 * GuestMemory::DigestPageBytes;
    const auto seen = [&](std::size_t index, const std::string& when) {
        auto* const view = memory + index * Bytes;
        const auto address = reinterpret_cast<std::uintptr_t>(view);
        GuestMemory::DigestMemo state;
        state.Reset(address, std::span(view, length));
        const auto check = [&] { return GuestMemory::EqualsCommittedDigestsOnce(address, length, state, false); };
        Require(check(), when + ": the view did not match its digests");
        for (std::size_t repeat = 0; repeat < 2; ++repeat) {
            flip();
            Require(!check(), when + ": a repeated large write was answered from the memo");
            flip();
            Require(check(), when + ": the view did not match after a repeated large write was undone");
        }
    };
    const auto unseen = [&](std::size_t index, const std::string& when) {
        auto* const view = memory + index * Bytes;
        const auto address = reinterpret_cast<std::uintptr_t>(view);
        GuestMemory::DigestMemo state;
        state.Reset(address, std::span(view, length));
        Require(GuestMemory::EqualsCommittedDigestsOnce(address, length, state, false), when + ": the view did not match its digests");
        touch();
        const auto before = GuestMemory::DigestMemoCounted();
        Require(GuestMemory::EqualsCommittedDigestsOnce(address, length, state, false), when + ": the view did not match after a large write elsewhere");
        const auto after = GuestMemory::DigestMemoCounted();
        if (memo) Require(after.hits - before.hits == 1, when + ": a repeated large write to another backing ended the match");
    };

    map(0, first);
    GuestMemory::BumpCollectEpoch();
    touch();
    const auto listed = GuestMemory::DigestMemoCounted();
    touch();
    if (memo) Require(GuestMemory::DigestMemoCounted().reusedListings > listed.reusedListings, "a repeated large write was listed again");
    seen(0, "one view");
    map(1, first);
    seen(1, "a second view mapped after the write was listed");
    unmap(1);
    touch();
    map(1, second);
    unseen(1, "the second view moved to another backing");
    unmap(0);
    map(0, second);
    seen(1, "the written view moved to the backing of the second");
    map(2, first);
    unseen(2, "a view of the backing the written view left");

    auto* const view = memory + Bytes;
    const auto address = reinterpret_cast<std::uintptr_t>(view);
    GuestMemory::DigestMemo state;
    state.Reset(address, std::span(view, length));
    const auto check = [&] { return GuestMemory::EqualsCommittedDigestsOnce(address, length, state, false); };
    for (std::size_t round = 0; round < 8; ++round) {
        Require(check(), "the view did not match before a large write from a thread");
        std::thread([&] { touch(); flip(); }).join();
        Require(!check(), "a large write from a thread that ended was answered from the memo");
        std::thread(flip).join();
    }
    Require(check(), "the view did not match after the large writes from threads were undone");

    for (std::size_t index = 0; index < 3; ++index) unmap(index);
    GuestArena::GuestArenaRelease_nid_postfix(memory, 3 * Bytes);
    for (HANDLE section : {first, second}) {
        GuestArena::GuestArenaForgetSection_nid_postfix(section);
        CloseHandle(section);
    }
}

void RunAliasReuse(std::string_view mode, bool reuse) {
    const bool memo = mode != "off";
    const bool verifyAliases = std::getenv("APS5_VERIFY_DIGEST_ALIAS_MEMO") != nullptr;
    const std::string arm = reuse ? "alias reuse: " : "alias reuse off: ";
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Bytes, nullptr);
    Require(section != nullptr, arm + "cannot create the alias backing");
    auto* const memory = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(3 * Bytes, 65536));
    Require(memory != nullptr, arm + "cannot reserve the alias views");
    GuestArena::GuestArenaMap_nid_postfix(memory, Bytes, section, 0, PAGE_READWRITE);
    GuestArena::GuestArenaMap_nid_postfix(memory + Bytes, Bytes, section, 0, PAGE_READWRITE);
    { GuestAllocations::Mutation mutation; mutation.Add(memory, 2 * Bytes, true, true, false); }
    auto* const view = memory;
    auto* const late = memory + 2 * Bytes;
    {
        const GuestArena::HostWrite fill(view, Bytes);
        for (std::size_t index = 0; index < Bytes; ++index) view[index] = static_cast<std::byte>(index * 5 >> 1);
    }
    constexpr std::size_t offset = 0x40;
    constexpr std::size_t length = 2 * GuestMemory::DigestPageBytes;
    const auto address = reinterpret_cast<std::uintptr_t>(view + offset);
    GuestMemory::DigestMemo state;
    state.Reset(address, std::span(view + offset, length));
    GuestMemory::BumpCollectEpoch();
    const auto check = [&] { return GuestMemory::EqualsCommittedDigestsOnce(address, length, state, false, &PendingOver, reuse); };
    const auto start = GuestMemory::DigestMemoCounted();

    Require(check(), arm + "the first view did not match its digests");
    auto before = GuestMemory::DigestMemoCounted();
    Require(check(), arm + "the first view did not match again");
    auto after = GuestMemory::DigestMemoCounted();
    if (memo) Require(after.hits - before.hits == 1, arm + "a repeat with nothing changed was not answered from the memo");
    if (memo && reuse) Require(after.aliasesReused - before.aliasesReused == 1 && after.aliasesListed == before.aliasesListed, arm + "a memo hit with no guest view mapped since listed the aliases again");
    if (memo && !reuse) Require(after.aliasesReused == before.aliasesReused && after.aliasesListed - before.aliasesListed == 1, arm + "a memo hit reused its kept alias list with reuse off");

    pendingBegin = reinterpret_cast<std::uintptr_t>(memory + Bytes + offset);
    pendingEnd = pendingBegin + length;
    before = GuestMemory::DigestMemoCounted();
    const bool keptPending = check();
    after = GuestMemory::DigestMemoCounted();
    pendingBegin = pendingEnd = 0;
    Require(keptPending, arm + "the first view did not match while a GPU write was pending through a guest view on the kept alias list");
    if (memo) Require(after.hits == before.hits && after.pending - before.pending == 1, arm + "a GPU write pending through a guest view on the kept alias list was answered from the memo");
    if (memo && reuse) Require(after.aliasesReused - before.aliasesReused == 1 && after.aliasesListed == before.aliasesListed, arm + "a GPU write pending through a kept alias was not checked against the kept alias list");
    if (memo && !reuse) Require(after.aliasesReused == before.aliasesReused && after.aliasesListed - before.aliasesListed == 1, arm + "a pending GPU write check reused its kept alias list with reuse off");
    Require(check(), arm + "the first view did not match after the GPU write pending through the kept alias retired");

    auto* const keptDevice = static_cast<std::byte*>(MapViewOfFile(section, FILE_MAP_ALL_ACCESS, 0, 0, Bytes));
    Require(keptDevice != nullptr, arm + "cannot map a host view of the alias backing");
    pendingBegin = reinterpret_cast<std::uintptr_t>(memory + Bytes + offset);
    pendingEnd = pendingBegin + length;
    keptDevice[offset + 21] ^= std::byte{0x08};
    const bool keptStale = check();
    keptDevice[offset + 21] ^= std::byte{0x08};
    pendingBegin = pendingEnd = 0;
    UnmapViewOfFile(keptDevice);
    Require(!keptStale, arm + "a GPU write through a guest view on the kept alias list was answered from the memo");
    Require(check(), arm + "the first view did not match after the GPU write through the kept alias was undone");

    GuestArena::GuestArenaMap_nid_postfix(late, Bytes, section, 0, PAGE_READWRITE);
    auto* const device = static_cast<std::byte*>(MapViewOfFile(section, FILE_MAP_ALL_ACCESS, 0, 0, Bytes));
    Require(device != nullptr, arm + "cannot map a host view of the alias backing");
    pendingBegin = reinterpret_cast<std::uintptr_t>(late + offset);
    pendingEnd = pendingBegin + length;
    device[offset + GuestMemory::DigestPageBytes + 21] ^= std::byte{0x04};
    before = GuestMemory::DigestMemoCounted();
    const bool stale = check();
    after = GuestMemory::DigestMemoCounted();
    device[offset + GuestMemory::DigestPageBytes + 21] ^= std::byte{0x04};
    pendingBegin = pendingEnd = 0;
    UnmapViewOfFile(device);
    Require(!stale, arm + "a GPU write pending through a guest view mapped after the memo was answered from the memo");
    if (memo) Require(after.mismatches == before.mismatches && after.pending - before.pending == 1, arm + "a GPU write pending through a guest view mapped after the memo was not counted as a pending GPU write miss");
    if (memo && reuse) Require(after.aliasesReused == before.aliasesReused, arm + "a guest view mapped after the memo kept the earlier alias list");
    Require(check(), arm + "the first view did not match after the GPU write through the late view was undone");
    before = GuestMemory::DigestMemoCounted();
    Require(check(), arm + "the first view did not match with the late view mapped");
    after = GuestMemory::DigestMemoCounted();
    if (memo && reuse) Require(after.hits - before.hits == 1 && after.aliasesReused - before.aliasesReused == 1, arm + "a hit after the late view was listed did not reuse the new list");

    GuestArena::GuestArenaReset_nid_postfix(late, Bytes);
    before = GuestMemory::DigestMemoCounted();
    Require(check(), arm + "the first view did not match after the late view was unmapped");
    after = GuestMemory::DigestMemoCounted();
    if (memo) Require(after.hits - before.hits == 1, arm + "unmapping a guest view of the backing refused the memo");
    if (memo && reuse) Require(after.aliasesReused == before.aliasesReused && after.aliasesListed - before.aliasesListed == 1, arm + "unmapping a guest view did not make the next hit list the aliases again");

    const auto end = GuestMemory::DigestMemoCounted();
    if (memo && reuse && verifyAliases) Require(end.aliasesVerified > start.aliasesVerified, arm + "APS5_VERIFY_DIGEST_ALIAS_MEMO did not list a reused alias list again");
    Require(end.aliasesWrong == start.aliasesWrong, arm + "a reused alias list differed from a fresh listing");
    { GuestAllocations::Mutation mutation; mutation.Remove(memory); }
    GuestArena::GuestArenaReset_nid_postfix(memory, 2 * Bytes);
    GuestArena::GuestArenaRelease_nid_postfix(memory, 3 * Bytes);
    GuestArena::GuestArenaForgetSection_nid_postfix(section);
    CloseHandle(section);
}
#endif

}

int main(int argc, char** argv) {
    try {
        const std::string_view mode = argc > 2 && std::string_view(argv[1]) == "--mode" ? std::string_view(argv[2]) : std::string_view("off");
        Run(mode);
#ifdef _WIN32
        RunAliases(mode);
        RunSpacedAliases(mode);
        RunManyAliases(mode);
        RunRepeatedLargeWrites(mode);
        RunAliasReuse(mode, true);
        RunAliasReuse(mode, false);
#elif defined(__linux__)
        RunUnwatchedAlias(mode);
#endif
        std::printf("digest epoch memo tests passed (%.*s)\n", static_cast<int>(mode.size()), mode.data());
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        return 1;
    }
}
