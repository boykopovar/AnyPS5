#include "prx/libc/include/GuestAllocations.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

namespace {

using Spans = std::vector<std::pair<std::uint64_t, std::uint64_t>>;

constexpr std::size_t RegionBytes = 0x40000;
constexpr std::size_t Alignment = 0x10000;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "guest allocation changes: %s\n", message);
    std::exit(1);
}

std::uint64_t Generation() {
    return GuestAllocations::GuestAllocationsGeneration_nid_postfix();
}

bool Since(std::uint64_t since, Spans& spans, std::uint64_t& current) {
    spans.clear();
    return GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(since, spans, current);
}

bool Covers(Spans spans, std::uint64_t begin, std::uint64_t end) {
    std::sort(spans.begin(), spans.end());
    auto reached = begin;
    for (const auto& [first, last] : spans) {
        if (first > reached) break;
        reached = std::max(reached, last);
        if (reached >= end) return true;
    }
    return reached >= end;
}

struct Region {
    std::unique_ptr<unsigned char[]> storage{new unsigned char[RegionBytes + Alignment]};
    unsigned char* base = reinterpret_cast<unsigned char*>((reinterpret_cast<std::uintptr_t>(storage.get()) + Alignment - 1) & ~(Alignment - 1));
    std::uint64_t At(std::size_t offset) const { return reinterpret_cast<std::uintptr_t>(base) + offset; }
};

void Logged(const Region& region) {
    Spans spans;
    std::uint64_t current = 0;
    Require(!Since(0, spans, current), "a generation older than the log is answered");
    const auto start = Generation();
    Require(Since(start, spans, current) && spans.empty() && current == start, "the current generation reports changes");
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(region.base, 0x10000, true, true, false);
    }
    Require(Since(start, spans, current) && current == start + 1 && Covers(spans, region.At(0), region.At(0x10000)), "an added range is not logged");
    const auto added = current;
    {
        GuestAllocations::Mutation mutation;
        mutation.Protect(region.base + 0x4000, 0x4000, true, false, false, [] {});
    }
    Require(Since(added, spans, current) && Covers(spans, region.At(0), region.At(0x10000)), "a protection does not log the pieces it re-creates");
    Require(!Covers(spans, region.At(0x10000), region.At(0x10001)), "a protection logs memory outside its ranges");
    const auto protectedAt = current;
    {
        GuestAllocations::Mutation mutation;
        mutation.RequireUnpinned(region.base + 0x9000, 0x1000);
    }
    Require(Since(protectedAt, spans, current) && current == protectedAt + 1 && Covers(spans, region.At(0x8000), region.At(0x10000)), "a renewed backing is not logged over its whole range");
    const auto renewed = current;
    {
        GuestAllocations::Mutation mutation;
        mutation.Remove(region.base);
    }
    Require(Since(renewed, spans, current) && Covers(spans, region.At(0), region.At(0x10000)), "a removed allocation is not logged");
    const auto removed = current;
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(region.At(0x20000), 0x1000);
    Require(Since(removed, spans, current) && current == removed + 1 && Covers(spans, region.At(0x20000), region.At(0x21000)), "an invalidation is not logged");
    Require(Since(start, spans, current) && Covers(spans, region.At(0), region.At(0x10000)) && Covers(spans, region.At(0x20000), region.At(0x21000)), "older changes are not reported with newer ones");
}

void Overflow(const Region& region) {
    Spans spans;
    std::uint64_t current = 0;
    const auto old = Generation();
    for (std::size_t index = 0; index < 20000; ++index) GuestAllocations::GuestAllocationsInvalidate_nid_postfix(region.At(0x30000), 0x10);
    Require(!Since(old, spans, current), "a generation whose changes were dropped is answered");
    const auto recent = Generation();
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(region.At(0x31000), 0x10);
    Require(Since(recent, spans, current) && spans.size() == 1 && Covers(spans, region.At(0x31000), region.At(0x31010)), "a recent generation is refused after an overflow");
}

std::atomic<std::size_t> waitRounds{0};
std::atomic<unsigned char*> toggledGap{nullptr};
std::atomic<bool> gapAdded{false};

bool CountRound(std::uintptr_t, std::size_t) {
    waitRounds.fetch_add(1);
    std::this_thread::yield();
    return false;
}

bool ToggleGap(std::uintptr_t, std::size_t) {
    const bool add = !gapAdded.load();
    {
        GuestAllocations::Mutation mutation;
        if (add) mutation.Add(toggledGap.load(), 0x4000, true, true, false);
        else mutation.Remove(toggledGap.load());
    }
    gapAdded.store(add);
    waitRounds.fetch_add(1);
    return false;
}

void AwaitRounds(std::size_t rounds) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (waitRounds.load() < rounds && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    Require(waitRounds.load() >= rounds, "the waiting mutation stopped calling its pin waiter");
}

std::uint64_t Lapses() {
    return GuestAllocations::GuestAllocationsRetiringLapsesForTest_nid_no_patch();
}

void Retiring(const Region& region) {
    Spans spans;
    std::uint64_t current = 0;
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(region.base, 0x10000, true, true, false);
    }
    const auto before = Generation();
    Require(!GuestAllocations::GuestAllocationsRetiring_nid_no_patch(), "a range is retiring before any mutation");
    auto pin = GuestAllocations::GuestAllocationsPinReadable_nid_no_patch(region.At(0x1000), 0x3000);
    Require(pin != nullptr && pin->address == region.At(0), "the readable pin misses its registered range");
    waitRounds.store(0);
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(CountRound);
    const auto lapses = Lapses();
    std::atomic<bool> done{false};
    std::thread remover([&] {
        GuestAllocations::Mutation mutation;
        mutation.Remove(region.base);
        done.store(true);
    });
    bool refused = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!refused && std::chrono::steady_clock::now() < deadline) {
        refused = !Since(before, spans, current);
        if (!refused) std::this_thread::yield();
    }
    Require(refused, "changes are answered while a range waits for its lease");
    Require(GuestAllocations::GuestAllocationsRetiring_nid_no_patch(), "a range waiting for its lease is not reported retiring");
    AwaitRounds(16);
    Require(Lapses() == lapses, "a range waiting for its lease stopped being reported retiring between wait rounds");
    Require(!done.load(), "a leased range was removed");
    Spans retiring;
    spans.clear();
    Require(GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(before, spans, current, &retiring), "changes are refused to a caller that takes the waiting ranges");
    Require(retiring.size() == 1 && Covers(retiring, region.At(0), region.At(0x10000)) && !Covers(spans, region.At(0), region.At(0x10000)), "a range that waits for its lease is not reported as retiring");
    {
        const auto taken = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        Require(std::none_of(taken.begin(), taken.end(), [&](const auto& range) { return range->address == region.At(0); }), "a lease taken while a range retires holds it");
    }
    Require(GuestAllocations::GuestAllocationsPinReadable_nid_no_patch(region.At(0x1000), 0x1000) == nullptr, "a retiring range accepts a new pin");
    const auto during = Generation();
    pin.reset();
    remover.join();
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(nullptr);
    Require(!GuestAllocations::GuestAllocationsRetiring_nid_no_patch(), "a range stays retiring after its mutation ended");
    retiring.clear();
    spans.clear();
    Require(GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(during, spans, current, &retiring) && retiring.empty() && Covers(spans, region.At(0), region.At(0x10000)), "a range that retired after a generation is not logged past it");
    Require(Since(before, spans, current) && Covers(spans, region.At(0), region.At(0x10000)), "the removal after the lease is not logged");
}

void MultiRangeRetiring(const Region& region) {
    using GuestAllocations::GuestAllocationsPinReadable_nid_no_patch;
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(region.base, 0x4000, true, true, false);
        mutation.Add(region.base + 0x8000, 0x4000, true, true, false);
    }
    const auto before = Generation();
    auto second = GuestAllocationsPinReadable_nid_no_patch(region.At(0x8000), 0x1000);
    Require(second != nullptr, "the second range could not be pinned");
    std::thread mutator([&] {
        GuestAllocations::Mutation mutation;
        mutation.RequireUnpinned(region.base, 0x4000);
        mutation.RequireUnpinned(region.base + 0x8000, 0x4000);
    });
    Spans spans;
    std::uint64_t current = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (Since(before, spans, current) && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    Require(!Since(before, spans, current), "the multi-range mutation did not wait for the second lease");
    bool answered = false;
    bool bothRetiring = false;
    do {
        Spans retiring;
        spans.clear();
        answered = GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(before, spans, current, &retiring);
        bothRetiring = Covers(retiring, region.At(0), region.At(0x4000)) && Covers(retiring, region.At(0x8000), region.At(0xc000));
        if (!bothRetiring) std::this_thread::yield();
    } while (answered && !bothRetiring && std::chrono::steady_clock::now() < deadline);
    const auto rechecked = GuestAllocationsPinReadable_nid_no_patch(region.At(0), 0x1000);
    second.reset();
    mutator.join();
    Require(answered && bothRetiring, "a range checked before the one that waits is not reported as retiring");
    Require(rechecked == nullptr, "the first range accepted a fresh pin while the mutation waited for the second");
    Require(GuestAllocationsPinReadable_nid_no_patch(region.At(0), 0x1000) != nullptr, "the first range stayed retired after the mutation ended");
    Require(GuestAllocationsPinReadable_nid_no_patch(region.At(0x8000), 0x1000) != nullptr, "the second range stayed retired after the mutation ended");
    GuestAllocations::Mutation().Remove(region.base);
    GuestAllocations::Mutation().Remove(region.base + 0x8000);
}

void ChangedSpanRetiring(const Region& region) {
    using GuestAllocations::GuestAllocationsPinReadable_nid_no_patch;
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(region.base, 0x4000, true, true, false);
        mutation.Add(region.base + 0x8000, 0x4000, true, true, false);
    }
    auto pin = GuestAllocationsPinReadable_nid_no_patch(region.At(0x8000), 0x1000);
    Require(pin != nullptr, "the second range could not be pinned");
    toggledGap.store(region.base + 0x4000);
    gapAdded.store(false);
    waitRounds.store(0);
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(ToggleGap);
    const auto lapses = Lapses();
    std::thread mutator([&] {
        GuestAllocations::Mutation mutation;
        const auto deadline = GuestAllocations::GuestAllocationsPinDeadline_nid_postfix();
        GuestAllocations::Spans spans;
        do {
            spans.clear();
            mutation.ForRegistered(region.base, 0xc000, [&](const void* span, std::size_t bytes) { spans.emplace_back(reinterpret_cast<std::uintptr_t>(span), bytes); });
        } while (mutation.WaitedForPins(spans, deadline));
    });
    AwaitRounds(64);
    Require(Lapses() == lapses, "the retiring count fell to zero while a waiting mutation merged and split its spans");
    Require(GuestAllocations::GuestAllocationsRetiring_nid_no_patch(), "a mutation whose spans changed while it waited is not reported retiring");
    Require(GuestAllocationsPinReadable_nid_no_patch(region.At(0), 0x1000) == nullptr, "a range accepted a new pin while the waiting mutation changed its spans");
    pin.reset();
    mutator.join();
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(nullptr);
    Require(!GuestAllocations::GuestAllocationsRetiring_nid_no_patch(), "a range stays retiring after a mutation with changed spans ended");
    if (gapAdded.load()) GuestAllocations::Mutation().Remove(region.base + 0x4000);
    GuestAllocations::Mutation().Remove(region.base);
    GuestAllocations::Mutation().Remove(region.base + 0x8000);
}

void ReadablePin(const Region& region) {
    using GuestAllocations::GuestAllocationsPinReadable_nid_no_patch;
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(region.base, 0x10000, true, true, false);
        mutation.Protect(region.base + 0x4000, 0x4000, false, false, false, [] {});
    }
    Require(GuestAllocationsPinReadable_nid_no_patch(region.At(0x3000), 0x1000) != nullptr, "a readable range ending on the boundary is refused");
    Require(GuestAllocationsPinReadable_nid_no_patch(region.At(0x3000), 0x1001) == nullptr, "a pin crosses into a separate range");
    Require(GuestAllocationsPinReadable_nid_no_patch(region.At(0x4000), 0x1000) == nullptr, "an unreadable range is pinned");
    Require(GuestAllocationsPinReadable_nid_no_patch(region.At(0), 0) == nullptr, "an empty range is pinned");
    Require(GuestAllocationsPinReadable_nid_no_patch(std::numeric_limits<std::uintptr_t>::max() - 1u, 2u) == nullptr, "a wrapping range is pinned");
    Require(GuestAllocationsPinReadable_nid_no_patch(region.At(0x20000), 0x1000) == nullptr, "an unregistered range is pinned");
    GuestAllocations::Mutation().Remove(region.base);
}

void Waiting(const Region& region) {
    Spans spans;
    Spans retiring;
    std::uint64_t current = 0;
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(region.base, 0x10000, true, true, false);
    }
    const auto before = Generation();
    auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(region.base + 0x30000, 0x8000, true, true, false);
    }
    const auto replacedSince = Generation();
    std::atomic<bool> done{false};
    std::thread changer([&] {
        GuestAllocations::Mutation mutation;
        mutation.Add(region.base + 0x20000, 0x8000, true, true, false);
        mutation.Protect(region.base + 0x30000, 0x4000, true, false, false, [] {});
        mutation.Protect(region.base + 0x4000, 0x4000, true, false, false, [] {});
        done.store(true);
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!Covers(retiring, region.At(0), region.At(0x10000)) && std::chrono::steady_clock::now() < deadline) {
        retiring.clear();
        spans.clear();
        Require(GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(before, spans, current, &retiring), "changes are refused while a protection waits");
        if (!Covers(retiring, region.At(0), region.At(0x10000))) std::this_thread::yield();
    }
    Require(!retiring.empty() && !done.load(), "a protection did not wait for the lease of its range");
    Require(Covers(retiring, region.At(0), region.At(0x10000)), "a protection of a part does not report the whole range that leaves the leases");
    const auto takenAt = Generation();
    auto taken = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
    const auto holds = [](const GuestAllocations::Lease& ranges, std::uint64_t address) {
        return std::any_of(ranges.begin(), ranges.end(), [&](const auto& range) { return range->address <= address && address < range->address + range->bytes; });
    };
    Require(!holds(taken, region.At(0)) && !holds(taken, region.At(0x8000)), "a lease taken while a part of a range waits holds the range");
    Require(holds(taken, region.At(0x20000)), "a lease taken in the middle of a mutation misses the range it added");
    spans.clear();
    Require(GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(before, spans, current, &retiring) && Covers(spans, region.At(0x20000), region.At(0x28000)), "a change a lease already shows is not logged before its mutation ends");
    spans.clear();
    Require(GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(replacedSince, spans, current, &retiring) && Covers(spans, region.At(0x34000), region.At(0x38000)), "the range a protection replaced is not logged before its mutation ends");
    lease.clear();
    changer.join();
    retiring.clear();
    spans.clear();
    Require(GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(takenAt, spans, current, &retiring) && retiring.empty() && Covers(spans, region.At(0), region.At(0x10000)) && Covers(spans, region.At(0x20000), region.At(0x28000)), "the changes after a lease taken in the middle of a mutation are not all logged");
    const auto afterAt = Generation();
    Require(afterAt > before && Since(afterAt, spans, current) && spans.empty(), "the current generation reports changes after a mutation that waited");
    taken.clear();
    GuestAllocations::Mutation().Remove(region.base);
    GuestAllocations::Mutation().Remove(region.base + 0x20000);
    GuestAllocations::Mutation().Remove(region.base + 0x30000);
}

void ReleasedPart(const Region& region) {
    Spans spans;
    Spans retiring;
    std::uint64_t current = 0;
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(region.base, 0x10000, true, true, false);
    }
    const auto before = Generation();
    auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
    {
        GuestAllocations::Mutation mutation;
        const auto deadline = GuestAllocations::GuestAllocationsPinDeadline_nid_postfix();
        const GuestAllocations::Spans part{{region.At(0x4000), 0x4000}};
        Require(mutation.WaitedForPins(part, deadline), "a mutation did not wait for the lease of a part of a range");
        Require(GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(before, spans, current, &retiring) && Covers(retiring, region.At(0), region.At(0x10000)), "a part that waits does not report its whole range as retiring");
        const GuestAllocations::Spans elsewhere{{region.At(0x30000), 0x1000}};
        Require(!mutation.WaitedForPins(elsewhere, deadline), "a mutation waited for a range nothing leases");
        retiring.clear();
        spans.clear();
        Require(GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(before, spans, current, &retiring) && retiring.empty(), "a part that stopped waiting is still reported as retiring");
    }
    lease.clear();
    GuestAllocations::Mutation().Remove(region.base);
}

void ReplacedWaits(const Region& region) {
    constexpr std::size_t Bytes = 0x4000;
    constexpr std::size_t First = 0;
    constexpr std::size_t Second = 0x8000;
    constexpr std::size_t Third = 0x10000;
    constexpr std::size_t Fourth = 0x18000;
    {
        GuestAllocations::Mutation mutation;
        for (const auto offset : {First, Second, Third, Fourth}) mutation.Add(region.base + offset, Bytes, true, true, false);
    }
    const auto before = Generation();
    auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
    const auto reported = [&](const std::vector<std::size_t>& offsets) {
        Spans spans;
        Spans retiring;
        std::uint64_t current = 0;
        if (!GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(before, spans, current, &retiring)) return false;
        Spans expected;
        for (const auto offset : offsets) expected.emplace_back(region.At(offset), region.At(offset + Bytes));
        std::sort(retiring.begin(), retiring.end());
        return retiring == expected;
    };
    {
        GuestAllocations::Mutation mutation;
        const auto deadline = GuestAllocations::GuestAllocationsPinDeadline_nid_postfix();
        const auto wait = [&](const std::vector<std::size_t>& offsets) {
            GuestAllocations::Spans spans;
            for (const auto offset : offsets) spans.emplace_back(region.At(offset), Bytes);
            Require(mutation.WaitedForPins(spans, deadline), "a mutation did not wait for leased ranges");
        };
        wait({First, Second, Third});
        Require(reported({First, Second, Third}), "the ranges a mutation waits for are not each reported once");
        wait({First, Second, Third});
        Require(reported({First, Second, Third}), "a second wait for the same ranges changes what is reported");
        wait({First, Third, Fourth});
        Require(reported({First, Third, Fourth}), "a range that replaces a waiting one is not reported in its place");
        wait({Second, Fourth});
        Require(reported({Second, Fourth}), "a range that waits again is not reported again");
        wait({First, Second, Third, Fourth});
        Require(reported({First, Second, Third, Fourth}), "ranges added to a waiting one are not each reported once");
    }
    Require(reported({}), "a range is still reported as retiring after its mutation ended");
    lease.clear();
    for (const auto offset : {First, Second, Third, Fourth}) GuestAllocations::Mutation().Remove(region.base + offset);
}

void Untracked() {
    Spans spans;
    std::uint64_t current = 0;
    const auto before = Generation();
    {
        GuestAllocations::Mutation mutation;
        mutation.RegisterMainImage();
    }
    Require(!Since(before, spans, current), "changes are answered across an image registration");
    const auto after = Generation();
    Require(Since(after, spans, current) && spans.empty(), "generations after an image registration are refused");
}

}

int main() {
    const Region region;
    Logged(region);
    Overflow(region);
    ReadablePin(region);
    Retiring(region);
    MultiRangeRetiring(region);
    ChangedSpanRetiring(region);
    Waiting(region);
    ReleasedPart(region);
    ReplacedWaits(region);
    Untracked();
    return 0;
}
