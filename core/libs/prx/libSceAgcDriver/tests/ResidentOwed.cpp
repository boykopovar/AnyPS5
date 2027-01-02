#include "prx/libSceAgcDriver/Graphics/include/ResidentOwed.hpp"
#include "AllocationFailure.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <new>
#include <set>
#include <span>
#include <utility>
#include <vector>

using namespace AgcDriver::Graphics::ResidentOwed;

namespace {

int failures = 0;

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
}

void testRanges() {
    Ranges ranges;
    Add(ranges, 30, 40);
    Add(ranges, 10, 20);
    Expect(ranges == Ranges{{10, 20}, {30, 40}}, "disjoint ranges do not stay apart and sorted");
    Add(ranges, 20, 25);
    Expect(ranges == Ranges{{10, 25}, {30, 40}}, "a range does not join the one it starts at the end of");
    Add(ranges, 12, 14);
    Expect(ranges == Ranges{{10, 25}, {30, 40}}, "a range inside another changes the list");
    Add(ranges, 5, 50);
    Expect(ranges == Ranges{{5, 50}}, "a covering range does not take the others in");
    Add(ranges, 60, 60);
    Add(ranges, 70, 65);
    Expect(ranges == Ranges{{5, 50}} && Bytes(ranges) == 45, "an empty or reversed range is added");
    Expect(Overlaps(ranges, 49, 60) && !Overlaps(ranges, 50, 60) && !Overlaps(ranges, 0, 5) && Overlaps(ranges, 0, 6), "ranges are not half open");

    const Ranges listed{{10, 20}, {30, 40}};
    Expect(Outside(listed, 0, 50) == Ranges{{0, 10}, {20, 30}, {40, 50}}, "the rest of a span around two ranges is wrong");
    Expect(Outside(listed, 12, 35) == Ranges{{20, 30}}, "the rest of a span cut by both ranges is wrong");
    Expect(Outside(listed, 10, 20).empty() && Outside({}, 1, 2) == Ranges{{1, 2}}, "the rest of a covered or an uncovered span is wrong");
    Expect(Outside(listed, 41, 45) == Ranges{{41, 45}} && Outside(listed, 0, 5) == Ranges{{0, 5}}, "the rest of a span beside the ranges is wrong");
}

void testChangedBlocks() {
    constexpr std::uint64_t block = 65536;
    const std::uint64_t begin = 7 * block + 4096;
    const std::uint64_t end = 40 * block + 512;
    const auto run = [&](const std::set<std::uint64_t>& dirty) {
        Ranges changed;
        std::size_t asked = 0;
        AddChangedBlocks(begin, end, block, [&](std::uint64_t from, std::uint64_t to) {
            ++asked;
            const auto next = dirty.lower_bound(from);
            return next == dirty.end() || *next >= to;
        }, changed);
        for (auto at = begin; at < end; at = (at / block + 1) * block) {
            const auto stop = std::min(end, (at / block + 1) * block);
            const auto next = dirty.lower_bound(at);
            Expect(Overlaps(changed, at, stop) == (next != dirty.end() && *next < stop), "the listed blocks are not exactly the changed ones");
        }
        for (const auto& [from, to] : changed) Expect(from >= begin && to <= end, "a listed block leaves the span");
        return asked;
    };
    Expect(run({}) == 1, "an unchanged span is asked about more than once");
    run({begin});
    run({end - 1});
    run({begin, 20 * block, 20 * block + 8, 21 * block - 1, end - 1});
    run({8 * block - 1, 8 * block});
}

void testDecide() {
    Use use;
    use.singleView = true;
    use.bytes = 1000;
    Expect(Decide(use).action == Action::Whole && Decide(use).reason == CopyIn::First, "a first use does not copy everything in");
    use.valid = use.sameRecorder = use.sameImport = use.sameMapping = use.sameForget = use.watched = true;
    const auto current = use;
    Expect(Decide(current).action == Action::Keep, "an unchanged range is copied in");
    const auto whole = [&](CopyIn reason, const auto& change, const char* what) {
        auto changed = current;
        change(changed);
        const auto decision = Decide(changed);
        Expect(decision.action == Action::Whole && decision.reason == reason, what);
    };
    whole(CopyIn::First, [](Use& u) { u.unfinished = true; }, "an unfinished use does not copy everything in");
    whole(CopyIn::Moved, [](Use& u) { u.sameRecorder = false; }, "another recorder does not copy everything in");
    whole(CopyIn::Moved, [](Use& u) { u.sameImport = false; }, "a new import does not copy everything in");
    whole(CopyIn::Moved, [](Use& u) { u.sameMapping = false; }, "a changed mapping does not copy everything in");
    whole(CopyIn::Moved, [](Use& u) { u.sameForget = false; }, "a forgotten range does not copy everything in");
    whole(CopyIn::Foreign, [](Use& u) { u.foreignWriter = true; }, "a foreign writer does not copy everything in");
    whole(CopyIn::Unwatched, [](Use& u) { u.watched = false; }, "an unwatched range does not copy everything in");
    whole(CopyIn::CpuStore, [](Use& u) { u.staleBytes = 501; }, "stores into more than half of the range do not copy everything in");
    whole(CopyIn::Foreign, [](Use& u) { u.foreignWriter = true; u.staleBytes = 500; }, "a list of CPU stores hides a foreign writer");
    auto stale = current;
    stale.staleBytes = 500;
    Expect(Decide(stale).action == Action::Blocks, "stores into half of the range copy more than their blocks in");
    auto aliased = current;
    aliased.singleView = false;
    Expect(Decide(aliased).action == Action::Refuse, "a range with another guest view is deferred");
    aliased.valid = false;
    Expect(Decide(aliased).action == Action::Refuse, "a range with another guest view is deferred at its first use");

    const auto invalidated = [&](const auto& change) {
        auto changed = current;
        change(changed);
        return Invalidated(changed);
    };
    Expect(!Invalidated(current) && !Invalidated(Use{}), "a current range or a first use counts as invalidated");
    Expect(invalidated([](Use& u) { u.staleBytes = 1; }) && invalidated([](Use& u) { u.staleBytes = 501; }), "a CPU store does not count as an invalidation");
    Expect(invalidated([](Use& u) { u.foreignWriter = true; }) && invalidated([](Use& u) { u.watched = false; }) && invalidated([](Use& u) { u.sameMapping = false; }), "a foreign writer, a lost watch or a changed mapping does not count as an invalidation");
    Expect(!invalidated([](Use& u) { u.sameImport = false; }) && !invalidated([](Use& u) { u.sameForget = false; u.staleBytes = 1; }) && !invalidated([](Use& u) { u.unfinished = true; u.watched = false; }), "a new import, a forgotten range or an unfinished use counts as an invalidation");
}

struct State {
    int id = 0;
};

using TestLedger = Ledger<State>;

bool OwedOver(const TestLedger& ledger, std::uint64_t begin, std::uint64_t end, std::uint64_t mapping, std::span<const Key> own = {}) {
    return ledger.Has([&](const TestLedger::Entry& entry) { return TestLedger::Touches(entry, begin, end, mapping) && !TestLedger::Owns(own, entry); });
}

void testLedger() {
    TestLedger ledger;
    const int first = 0, second = 0;
    const Key keyA{0x1000, 0x9000, &first};
    const Key keyB{0x20000, 0x30000, &second};
    const auto a = std::make_shared<State>(State{1});
    const auto b = std::make_shared<State>(State{2});
    Expect(!ledger.Any() && !OwedOver(ledger, 0, ~std::uint64_t{0}, 1), "an empty ledger owes something");
    const Ranges writes{{0, 0x2000}, {0x4000, 0x5000}, {0xf000, 0x10000}};
    ledger.Owe(keyA, 1, a, writes);
    Expect(ledger.Any() && ledger.Size() == 1, "the ledger does not list a range's results");
    Expect(OwedOver(ledger, 0x1000, 0x1001, 1) && !OwedOver(ledger, 0, 0x1000, 1) && !OwedOver(ledger, 0xf000, 0x10000, 1), "writes outside the range are owed");
    Expect(!OwedOver(ledger, 0x2000, 0x4000, 1) && OwedOver(ledger, 0x3fff, 0x4001, 1), "bytes between two writes are owed");
    Expect(!OwedOver(ledger, 0x4000, 0x4000, 1), "an empty access overlaps an owed range");
    const Ranges more{{0x2000, 0x4000}};
    ledger.Owe(keyA, 1, a, more);
    Expect(ledger.Size() == 1 && OwedOver(ledger, 0x3000, 0x3001, 1), "later results do not join the range's entry");
    const Ranges outside{{0x90000, 0x91000}};
    ledger.Owe(keyB, 1, b, outside);
    Expect(ledger.Size() == 1, "a range nothing was written into owes something");
    const Ranges whole{{0x20000, 0x30000}};
    ledger.Owe(keyB, 1, b, whole);
    Expect(ledger.Size() == 2, "a second range has no entry of its own");
    Expect(ledger.Has([&](const TestLedger::Entry& entry) { return entry.state == b; }) && !ledger.Has([](const TestLedger::Entry& entry) { return entry.owed.empty(); }), "the ledger does not find an entry by its state");

    Expect(!OwedOver(ledger, 0x1000, 0x2000, 1, std::span(&keyA, 1)), "the access through the owner's buffer overlaps");
    Expect(OwedOver(ledger, 0x1000, 0x2000, 1, std::span(&keyB, 1)), "another owner's access does not overlap");
    const Key replaced{keyA.begin, keyA.end, &second};
    const Key wider{keyA.begin, keyA.end + 0x1000, &first};
    Expect(OwedOver(ledger, 0x1000, 0x2000, 1, std::span(&replaced, 1)) && OwedOver(ledger, 0x1000, 0x2000, 1, std::span(&wider, 1)), "another buffer over the range, or the buffer over another range, passes for the owner");

    Expect(OwedOver(ledger, 0x70000000, 0x70000001, 2) && !OwedOver(ledger, 0x70000000, 0x70000001, 1), "a changed mapping does not make every access overlap");
    const auto c = std::make_shared<State>(State{3});
    const Key keyC{0x40000, 0x50000, &first};
    const Ranges writesC{{0x40000, 0x41000}};
    ledger.Owe(keyC, 1, c, writesC);
    ledger.Owe(keyC, 2, c, writesC);
    Expect(OwedOver(ledger, 0x70000000, 0x70000001, 1) && OwedOver(ledger, 0x70000000, 0x70000001, 2), "results from both sides of a mapping change do not overlap every access");

    auto taken = ledger.Take([&](const TestLedger::Entry& entry) { return entry.state == a; });
    Expect(taken.size() == 1 && taken[0].owed == Ranges{{0x1000, 0x5000}} && taken[0].key == keyA, "a taken entry does not carry everything the range owes");
    Expect(ledger.Size() == 2 && !OwedOver(ledger, 0x1000, 0x9000, 3, std::vector<Key>{keyB, keyC}), "a taken entry is still owed");
    ledger.Owe(taken[0].key, taken[0].mapping, taken[0].state, taken[0].owed);
    Expect(ledger.Size() == 3 && OwedOver(ledger, 0x4fff, 0x5000, 1, std::vector<Key>{keyB, keyC}) && !OwedOver(ledger, 0x5000, 0x9000, 1, std::vector<Key>{keyB, keyC}), "an entry given back does not owe what it owed");
    taken = ledger.Take([](const TestLedger::Entry&) { return true; });
    Expect(taken.size() == 3 && !ledger.Any(), "taking everything leaves something owed");
    Expect(ledger.Take([](const TestLedger::Entry&) { return true; }).empty(), "an empty ledger gives an entry");
}

void OweWhole(TestLedger& ledger, std::uint64_t ranges) {
    for (std::uint64_t index = 0; index < ranges; ++index) {
        const Key key{index * 0x10000, (index + 1) * 0x10000, nullptr};
        const Ranges writes{{key.begin, key.end}};
        ledger.Owe(key, 1, std::make_shared<State>(), writes);
    }
}

void testTakeWithoutMemory() {
    using AgcDriver::Tests::SetAllocationFailureCountdown;
    constexpr std::size_t count = 3;
    for (int allocations = 0; allocations < 3; ++allocations) {
        TestLedger ledger;
        OweWhole(ledger, count);
        std::size_t taken = 0;
        SetAllocationFailureCountdown(allocations);
        try {
            taken = ledger.Take([](const TestLedger::Entry&) { return true; }).size();
        } catch (const std::bad_alloc&) {
        }
        SetAllocationFailureCountdown(-1);
        std::size_t left = 0;
        static_cast<void>(ledger.Has([&](const TestLedger::Entry&) {
            ++left;
            return false;
        }));
        Expect(taken + left == count && ledger.Size() == left, "taking entries without memory for them loses some");
    }
}

void testRestoreAndDropWithoutMemory() {
    using AgcDriver::Tests::SetAllocationFailureCountdown;
    constexpr std::size_t count = 4;
    TestLedger ledger;
    OweWhole(ledger, count);
    auto taken = ledger.Take([](const TestLedger::Entry&) { return true; });
    Expect(taken.size() == count && !ledger.Any(), "taking everything leaves something owed");
    bool failed = false;
    bool owed = false;
    std::size_t dropped = 0;
    SetAllocationFailureCountdown(0);
    try {
        for (auto& entry : taken) ledger.Restore(std::move(entry));
        owed = ledger.Size() == count && OwedOver(ledger, 0, 1, 1) && OwedOver(ledger, count * 0x10000 - 1, count * 0x10000, 1);
        dropped = ledger.Drop([](const TestLedger::Entry& entry) { return entry.key.begin != 0; });
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    SetAllocationFailureCountdown(-1);
    Expect(!failed, "giving entries back or dropping them needs memory");
    Expect(owed, "entries given back do not owe what they owed");
    Expect(dropped == count - 1 && ledger.Size() == 1 && OwedOver(ledger, 0, 0x10000, 1) && !OwedOver(ledger, 0x10000, count * 0x10000, 1), "dropping entries leaves some of them or drops another");
}

void testAgainstCopiesAfterEveryDispatch() {
    constexpr std::size_t words = 64;
    constexpr std::size_t block = 8;
    using Memory = std::vector<std::uint32_t>;
    std::uint32_t seed = 12345;
    const auto random = [&](std::uint32_t limit) {
        seed = seed * 1664525u + 1013904223u;
        return (seed >> 8u) % limit;
    };
    const auto differingBytes = [](std::uint32_t left, std::uint32_t right) {
        std::uint32_t mask = 0;
        for (std::uint32_t byte = 0xffu; byte != 0; byte <<= 8u) {
            if (((left ^ right) & byte) != 0) mask |= byte;
        }
        return mask;
    };
    const auto merge = [&](Memory& guest, const Memory& buffer, const Memory& baseline, std::uint64_t from, std::uint64_t to) {
        for (auto word = from; word < to; ++word) {
            const auto results = differingBytes(buffer[word], baseline[word]) & ~differingBytes(guest[word], baseline[word]);
            guest[word] = (guest[word] & ~results) | (buffer[word] & results);
        }
    };
    std::size_t landings = 0, copyIns = 0, dispatches = 0;
    std::uint32_t stored = 1000000u;
    for (int round = 0; round < 400; ++round) {
        Memory eager(words, 1), guest(words, 1), buffer(words, 0), baseline(words, 0);
        TestLedger ledger;
        const auto state = std::make_shared<State>();
        const Key key{0, words, state.get()};
        bool valid = false;
        bool foreign = false;
        Ranges stale;
        const auto land = [&] {
            for (const auto& entry : ledger.Take([](const TestLedger::Entry&) { return true; })) {
                ++landings;
                for (const auto& [from, to] : entry.owed) {
                    merge(guest, buffer, baseline, from, to);
                    std::copy(buffer.begin() + static_cast<std::ptrdiff_t>(from), buffer.begin() + static_cast<std::ptrdiff_t>(to), baseline.begin() + static_cast<std::ptrdiff_t>(from));
                }
            }
        };
        for (int step = 0; step < 40; ++step) {
            switch (random(6)) {
                case 0: {
                    const auto word = random(words);
                    if (OwedOver(ledger, word, word + 1, 0)) break;
                    eager[word] = guest[word] = ++stored;
                    Add(stale, word / block * block, word / block * block + block);
                    break;
                }
                case 1: {
                    const auto from = random(words);
                    const auto to = std::min<std::uint64_t>(words, from + 1 + random(16));
                    if (OwedOver(ledger, from, to, 0)) land();
                    Expect(std::equal(guest.begin() + static_cast<std::ptrdiff_t>(from), guest.begin() + static_cast<std::ptrdiff_t>(to), eager.begin() + static_cast<std::ptrdiff_t>(from)), "a reader of guest memory does not see what copies after every dispatch show");
                    break;
                }
                case 2: {
                    const auto word = random(words);
                    if (OwedOver(ledger, word, word + 1, 0)) land();
                    eager[word] = guest[word] = ++stored;
                    foreign = true;
                    break;
                }
                default: {
                    Use use;
                    use.valid = valid;
                    use.singleView = use.sameRecorder = use.sameImport = use.sameMapping = use.sameForget = use.watched = true;
                    use.foreignWriter = foreign;
                    use.bytes = words;
                    use.staleBytes = Bytes(stale);
                    const auto decision = Decide(use);
                    if (decision.action != Action::Keep) land();
                    if (decision.action == Action::Whole) stale = {{0, words}};
                    if (decision.action != Action::Keep) {
                        ++copyIns;
                        for (const auto& [from, to] : stale) {
                            for (auto word = from; word < to; ++word) buffer[word] = baseline[word] = guest[word];
                        }
                        stale.clear();
                    }
                    valid = true;
                    foreign = false;
                    Expect(buffer == eager, "a dispatch does not read what copies around every dispatch give it");
                    ++dispatches;
                    const auto from = random(words);
                    const auto to = std::min<std::uint64_t>(words, from + 1 + random(24));
                    const auto value = 1 + random(100000);
                    for (auto word = from; word < to; ++word) {
                        buffer[word] = value + static_cast<std::uint32_t>(word);
                        eager[word] = buffer[word];
                    }
                    const Ranges writes{{from, to}};
                    ledger.Owe(key, 0, state, writes);
                    break;
                }
            }
            if (failures != 0) return;
        }
        land();
        Expect(guest == eager, "after the batch guest memory does not hold what copies after every dispatch leave");
    }
    Expect(landings < dispatches && copyIns < dispatches, "the deferral copies as often as copies around every dispatch");
}

}

int main() {
    testRanges();
    testChangedBlocks();
    testDecide();
    testLedger();
    testTakeWithoutMemory();
    testRestoreAndDropWithoutMemory();
    testAgainstCopiesAfterEveryDispatch();
    if (failures != 0) return 1;
    std::puts("resident owed tests passed");
    return 0;
}
