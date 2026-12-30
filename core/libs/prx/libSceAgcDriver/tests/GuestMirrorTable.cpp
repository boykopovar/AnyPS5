#include "prx/libSceAgcDriver/Graphics/include/GuestMirror.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::GuestMirrorOldWork;
using AgcDriver::Graphics::GuestMirrorTable;
using AgcDriver::Graphics::GuestMirrorWaits;
using State = GuestMirrorTable::State;

constexpr std::uint64_t Block = GuestMirrorTable::BlockBytes;
constexpr std::uint64_t Base = 0x10'0000'0000ull;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

void makeResident(GuestMirrorTable& table, std::uint64_t block, std::uint64_t stamp) {
    Require(table.Request(block), "block " + std::to_string(block) + " was not requested");
    const auto slot = table.Bind(block);
    Require(slot.has_value(), "block " + std::to_string(block) + " found no free slot");
    table.Bound(block);
    table.Fill(block, stamp);
}

void residencyTableTests() {
    GuestMirrorTable table(Base, 16 * Block, 4);
    Require(table.Blocks() == 16 && table.Slots() == 4 && table.FreeSlots() == 4, "a table of 16 blocks and 4 slots reported another shape");
    Require(table.BlockOf(Base + 3 * Block + 5) == 3u && !table.BlockOf(Base - 1).has_value() && !table.BlockOf(Base + 16 * Block).has_value(), "addresses did not map to their blocks");
    Require(table.Contains(Base, Base + 16 * Block) && !table.Contains(Base, Base + 16 * Block + 1) && !table.Contains(Base - 4, Base + 4), "the window did not contain exactly its 16 blocks");
    for (std::uint64_t block = 0; block < table.Blocks(); ++block) Require(table.Entry(block) == GuestMirrorTable::NotResident && table.StateOf(block) == State::Absent, "a new table held a resident or busy block");
    Require(table.Request(2) && !table.Request(2), "a block was requested twice");
    Require(table.StateOf(2) == State::Requested && table.Entry(2) == GuestMirrorTable::NotResident, "a requested block was resident before it was bound and filled");
    const auto slot = table.Bind(2);
    Require(slot.has_value() && table.StateOf(2) == State::Binding && table.FreeSlots() == 3, "binding a requested block took no slot");
    table.Bound(2);
    Require(table.StateOf(2) == State::Bound && table.Entry(2) == GuestMirrorTable::NotResident && table.BoundBlocks() == std::vector<std::uint64_t>{2}, "a bound block was resident before it was filled");
    table.Fill(2, 7);
    Require(table.StateOf(2) == State::Resident && table.Entry(2) == *slot + 1u, "a filled block's entry is not its slot plus one");
    Require(table.ResidentRange(Base + 2 * Block, Base + 3 * Block) && !table.ResidentRange(Base + 2 * Block, Base + 3 * Block + 1) && table.ResidentBlocks() == 1, "the resident range did not end at the resident block");
    std::cout << "residency table: requested, bound and filled blocks carry one entry each\n";
}

void budgetTests() {
    GuestMirrorTable table(Base, 16 * Block, 4);
    for (std::uint64_t block = 0; block < 5; ++block) Require(table.Request(block), "block " + std::to_string(block) + " was not requested");
    for (std::uint64_t block = 0; block < 4; ++block) Require(table.Bind(block).has_value(), "block " + std::to_string(block) + " found no slot within the budget");
    Require(!table.Bind(4).has_value() && table.FreeSlots() == 0 && table.StateOf(4) == State::Requested, "a block past the budget of 4 slots was bound");
    Require(table.Requests() == std::vector<std::uint64_t>{4}, "the request past the budget did not stay queued");
    std::vector<std::uint32_t> slots;
    for (std::uint64_t block = 0; block < 4; ++block) {
        table.Bound(block);
        table.Fill(block, 10 + block);
        slots.push_back(table.Entry(block) - 1u);
    }
    std::sort(slots.begin(), slots.end());
    Require(std::adjacent_find(slots.begin(), slots.end()) == slots.end(), "two resident blocks share a slot");
    std::cout << "budget: a block past the slots stays requested\n";
}

void evictionTests() {
    GuestMirrorTable table(Base, 16 * Block, 4);
    for (std::uint64_t block = 0; block < 4; ++block) makeResident(table, block, 10 * (block + 1));
    Require(table.Oldest(100) == 0u, "the least recently used block was not the oldest");
    table.Touch(0, 50);
    Require(table.Oldest(100) == 1u, "touching the oldest block did not make the next one the oldest");
    Require(!table.Oldest(20).has_value(), "a block used at or after the open serial was offered for eviction");
    const auto slot = table.Entry(1) - 1u;
    Require(table.Retire(1, 60) && table.StateOf(1) == State::Retiring && table.Entry(1) == GuestMirrorTable::NotResident, "a retired block kept its entry");
    Require(table.Oldest(100) == 2u, "a retiring block was still offered for eviction");
    Require(table.TakeRetired(59).empty(), "a block was released before the GPU work that used it completed");
    const auto retired = table.TakeRetired(60);
    Require(retired.size() == 1 && retired.front().block == 1 && retired.front().slot == slot && table.StateOf(1) == State::Unbinding, "a retired block was not released once its serial completed");
    Require(table.FreeSlots() == 0 && table.Freeing() == 1, "a block's slot was freed before its unbind completed");
    table.Unbound(1);
    Require(table.StateOf(1) == State::Absent && table.FreeSlots() == 1, "an unbound block kept its slot");
    Require(table.Request(5) && table.Bind(5) == slot, "the evicted block's slot was not given to the next request");
    table.Bound(5);
    table.Fill(5, 70);
    Require(table.Request(1) && !table.Bind(1).has_value(), "a fifth block was bound into a table of four slots");
}

void evictionThenResidencyTests() {
    evictionTests();
    GuestMirrorTable table(Base, 16 * Block, 2);
    makeResident(table, 3, 1);
    makeResident(table, 4, 2);
    Require(table.Request(5) && !table.Bind(5).has_value(), "a third block was bound into two slots");
    const auto oldest = table.Oldest(10);
    Require(oldest == 3u && table.Retire(3, 9), "the oldest block was not retired for the waiting request");
    for (const auto& released : table.TakeRetired(9)) table.Unbound(released.block);
    Require(table.Bind(5).has_value(), "the waiting request found no slot after the eviction");
    table.Bound(5);
    table.Fill(5, 11);
    Require(table.Request(3), "an evicted block could not be requested again");
    Require(table.Oldest(12) == 4u && table.Retire(4, 12), "the next oldest block was not retired");
    for (const auto& released : table.TakeRetired(12)) table.Unbound(released.block);
    Require(table.Bind(3).has_value(), "the evicted block found no slot to become resident again");
    table.Bound(3);
    table.Fill(3, 13);
    Require(table.StateOf(3) == State::Resident && table.Entry(3) != GuestMirrorTable::NotResident && table.ResidentBlocks() == 2, "the evicted block did not become resident again");
    const auto counts = table.Totals();
    Require(counts.retired == 2 && counts.unbound == 2 && counts.filled == 4, "the eviction counts were not 2 retired, 2 unbound and 4 filled");
    std::cout << "eviction: the least recently used block leaves once its GPU work completed and can come back\n";
}

void refusalTests() {
    GuestMirrorTable table(Base, 256 * Block, 8);
    makeResident(table, 10, 1);
    Require(table.Request(11), "block 11 was not requested");
    Require(table.Request(12) && table.Bind(12).has_value(), "block 12 was not bound");
    const auto held = table.Refuse(9, 200);
    Require(held == std::vector<std::uint64_t>({10, 11, 12}), "refusing a range did not return the blocks it held");
    Require(table.Refused(9) && table.Refused(200) && !table.Refused(8) && !table.Refused(201) && table.StateOf(150) == State::Refused, "the refused range was not exactly 9 to 200");
    Require(table.AllRefused(9, 200) && table.AllRefused(64, 127) && !table.AllRefused(8, 200) && !table.AllRefused(9, 201), "the refused range did not test as wholly refused exactly over 9 to 200");
    Require(!table.Request(150) && !table.Request(9), "a refused block was requested");
    Require(table.Retire(10, 4) && table.Entry(10) == GuestMirrorTable::NotResident, "a refused resident block kept its entry");
    Require(!table.Retire(11, 4) && table.Requests().empty(), "a refused request stayed queued");
    table.Bound(12);
    Require(table.Retire(12, 4), "a bound refused block was not retired");
    for (const auto& released : table.TakeRetired(4)) table.Unbound(released.block);
    Require(table.StateOf(10) == State::Refused && table.StateOf(12) == State::Refused && table.FreeSlots() == 8, "a released refused block was offered again");
    Require(table.Totals().refused == 192, "the refusal counted " + std::to_string(table.Totals().refused) + " blocks, not 192");
    Require(table.Refuse(250, 400).empty() && table.Refused(255) && table.Totals().refused == 198, "a refusal past the window's end was not clipped to it");
    std::cout << "refusal: blocks the GPU writes leave the table and are never requested again\n";
}

void allowTests() {
    GuestMirrorTable table(Base, 256 * Block, 8);
    using Runs = std::vector<std::pair<std::uint64_t, std::uint64_t>>;
    static_cast<void>(table.Refuse(3, 3));
    static_cast<void>(table.Refuse(60, 130));
    static_cast<void>(table.Refuse(255, 255));
    Require(table.RefusedRuns(0, 255) == Runs({{3, 3}, {60, 130}, {255, 255}}), "the refused runs are not the refused ranges");
    Require(table.RefusedRuns(61, 64) == Runs({{61, 64}}) && table.RefusedRuns(4, 59).empty() && table.RefusedRuns(256, 300).empty(), "refused runs were not clipped to the range asked for");
    Require(table.Allow(0, 2).empty() && table.Totals().allowed == 0, "a range that holds no refused block was changed");
    Require(table.Allow(64, 127) == Runs({{64, 127}}) && table.Totals().allowed == 64, "allowing part of a refused range did not return that part");
    Require(table.RefusedRuns(0, 500) == Runs({{3, 3}, {60, 63}, {128, 130}, {255, 255}}), "allowing part of a refused range changed its neighbours");
    Require(table.StateOf(64) == State::Absent && table.Request(64) && !table.Request(63) && !table.Request(128), "exactly the allowed blocks could not be requested");
    makeResident(table, 70, 1);
    makeResident(table, 72, 1);
    Require(table.ResidentWithin(70, 72) == std::vector<std::uint64_t>({70, 72}) && table.ResidentWithin(71, 71).empty(), "the resident blocks of a range are not those inside it");
    static_cast<void>(table.Refuse(70, 70));
    static_cast<void>(table.Allow(70, 70));
    Require(table.StateOf(70) == State::Resident, "a resident block refused and allowed before it was retired lost its state");
    std::cout << "allowed: exactly the refused blocks of a range can be requested again\n";
}

void pinTests() {
    GuestMirrorTable table(Base, 16 * Block, 4);
    for (std::uint64_t block = 0; block < 3; ++block) makeResident(table, block, block + 1);
    table.Pin(0);
    table.Pin(0);
    Require(table.Pinned(0) && !table.Pinned(1), "a pinned block was not reported as pinned");
    Require(table.Oldest(100) == 1u, "a pinned block was offered for eviction");
    Require(table.Retire(0, 5) && table.Entry(0) == GuestMirrorTable::NotResident, "a pinned block could not leave the table");
    Require(table.TakeRetired(100).empty() && table.Freeing() == 1, "a pinned block was released while a build still held its descriptor");
    table.Unpin(0, 7);
    Require(table.TakeRetired(100).empty(), "a block pinned twice was released after one unpin");
    table.Unpin(0, 9);
    Require(table.TakeRetired(8).empty(), "a block was released before the work recorded under its pin completed");
    const auto retired = table.TakeRetired(9);
    Require(retired.size() == 1 && retired.front().block == 0, "an unpinned block was not released once its work completed");
    table.Pin(1);
    table.Unpin(1, 12);
    Require(table.Oldest(100) == 1u && table.StateOf(1) == State::Resident, "a block unpinned while resident could not be evicted");
    std::cout << "pins: a block a build holds is neither evicted nor released until the work recorded under it completed\n";
}

void failedBindTests() {
    GuestMirrorTable table(Base, 16 * Block, 2);
    Require(table.Request(0) && table.Bind(0).has_value(), "block 0 was not bound");
    table.BindFailed(0);
    Require(table.StateOf(0) == State::Absent && table.FreeSlots() == 2 && table.Request(0), "a failed bind kept its slot");
    Require(table.Bind(0).has_value(), "block 0 was not bound again");
    table.BindUnconfirmed(0);
    Require(table.StateOf(0) == State::Retiring && table.FreeSlots() == 1 && table.Entry(0) == GuestMirrorTable::NotResident && table.BoundBlocks().empty(), "a bind whose completion is unknown gave its slot back or was filled");
    Require(table.TakeRetired(0).size() == 1 && table.Freeing() == 1, "a bind whose completion is unknown was not offered for an unbind");
    table.UnbindFailed(0);
    Require(table.StateOf(0) == State::Retiring && table.FreeSlots() == 1 && table.Freeing() == 1, "a failed unbind gave its slot back");
    Require(table.TakeRetired(0).size() == 1, "a failed unbind was not offered again");
    table.Unbound(0);
    Require(table.StateOf(0) == State::Absent && table.FreeSlots() == 2 && table.Freeing() == 0, "an unbind that succeeded at the second attempt kept its slot");
    std::cout << "failures: a slot returns only when its bind surely never happened or its unbind completed\n";
}

void coverageTests() {
    GuestMirrorTable table(Base, 16 * Block, 8);
    for (const std::uint64_t block : {0, 1, 2, 5, 9, 15}) makeResident(table, block, 1);
    using Runs = std::vector<std::pair<std::uint64_t, std::uint64_t>>;
    using Blocks = std::vector<std::uint64_t>;
    Require(table.ResidentOutside(Runs{{Base - Block, Base + 17 * Block}}).empty(), "a block inside one covering range was reported outside");
    Require(table.ResidentOutside(Runs{{Base, Base + 2 * Block}, {Base + 2 * Block, Base + 16 * Block}}).empty(), "a seam between two ranges was reported as a gap");
    Require(table.ResidentOutside(Runs{}) == Blocks({0, 1, 2, 5, 9, 15}), "blocks with no covering range were not all reported");
    Require(table.ResidentOutside(Runs{{Base, Base + Block}, {Base + Block + 4096, Base + 9 * Block + 8192}, {Base + 9 * Block + 12288, Base + 16 * Block - 1}}) == Blocks({1, 9, 15}), "blocks with a partial gap were not reported once each");
    std::cout << "coverage: every resident block that lost a byte of its readable memory is found\n";
}

void waitingTableTests() {
    GuestMirrorTable table(Base, 16 * Block, 4);
    makeResident(table, 3, 1);
    Require(table.Retire(3, 5) && table.PutOff(3) && !table.PutOff(3), "a block was put off twice");
    Require(table.StateOf(3) == State::Retiring && table.Waiting(3) && table.Entry(3) == GuestMirrorTable::NotResident, "a block put off while it retires lost its slot early");
    Require(table.DeviceEntry(3) != GuestMirrorTable::NotResident && table.DeviceEntry(4) == GuestMirrorTable::NotResident, "a waiting block tells shaders to report a miss");
    for (const auto& released : table.TakeRetired(5)) table.Unbound(released.block);
    Require(table.StateOf(3) == State::Waiting && !table.Request(3) && table.FreeSlots() == 4, "a waiting block was requested or kept its slot");
    Require(table.PutOff(9) && table.WaitingWithin(3, 8) == std::vector<std::uint64_t>{3} && table.WaitingBlocks() == 2, "the waiting blocks of a range are not those inside it");
    Require(table.TakeBack(3) && !table.TakeBack(3) && table.DeviceEntry(3) == GuestMirrorTable::NotResident && table.Request(3), "a block that stopped waiting could not be requested");
    Require(table.Joinable(3, 8) && !table.Joinable(3, 9) && !table.Joinable(9, 12), "a range that holds a waiting block counts as one that can join");
    Require(table.TakeBack(9) && table.Joinable(3, 12) && !table.Joinable(12, 16) && !table.Joinable(4, 3), "a range that waits no more, or one past the table, is told wrong");
    static_cast<void>(table.Refuse(8, 10));
    Require(!table.Joinable(3, 8) && !table.Joinable(10, 12) && table.Joinable(3, 7) && table.Joinable(11, 12), "a range that holds a refused block counts as one that can join");
    std::cout << "waiting: a block put off holds no slot, reports no miss and is not requested until it is taken back\n";
}

void waitTests() {
    using Blocks = std::vector<std::uint64_t>;
    GuestMirrorWaits waits;
    waits.PutOff(7, 100);
    Require(waits.Due(100, 8) == Blocks{7}, "a block put off once was not looked at again at once");
    waits.AwaitEnd(7, 100);
    Require(waits.Due(99 + GuestMirrorWaits::CheckedAfter, 8).empty(), "a block whose cause lasts was looked at again without an event before its check");
    waits.Ended(0, 6);
    waits.Ended(8, 90);
    Require(waits.Due(99 + GuestMirrorWaits::CheckedAfter, 8).empty(), "the end of a cause elsewhere woke a waiting block");
    waits.Ended(5, 7);
    Require(waits.Due(100, 8) == Blocks{7} && waits.Free(7, 100) == GuestMirrorWaits::Wake::Now, "the end of its cause did not wake a waiting block");
    waits.AwaitEnd(7, 200);
    const auto check = 200 + GuestMirrorWaits::CheckDelay(7, GuestMirrorWaits::CheckedAfter);
    Require(waits.Due(check - 1u, 8).empty(), "a block without a notice was checked early");
    Require(waits.Due(check, 8) == Blocks{7} && waits.Free(7, check) == GuestMirrorWaits::Wake::CheckAgain, "a block without a notice was not checked, or not checked twice");
    Require(waits.Due(check + GuestMirrorWaits::FirstWait, 8) == Blocks{7} && waits.Free(7, check + GuestMirrorWaits::FirstWait) == GuestMirrorWaits::Wake::Missed, "a block found free twice without a notice was not told apart");
    waits.Woken(7, 100000);
    GuestMirrorWaits lasting;
    lasting.PutOff(7, 0);
    std::uint64_t at = 0;
    std::vector<std::uint64_t> intervals;
    for (int fruitless = 0; fruitless < 6; ++fruitless) {
        Require(lasting.Due(at, 8) == Blocks{7}, "a block whose cause lasts was not checked when its check is due");
        lasting.AwaitEnd(7, at);
        const auto from = at;
        while (lasting.Due(at, 8).empty()) ++at;
        intervals.push_back(at - from);
    }
    for (std::size_t index = 0; index < intervals.size(); ++index) {
        const auto interval = std::min(GuestMirrorWaits::CheckedAfter << index, GuestMirrorWaits::LongestCheck);
        Require(intervals[index] == GuestMirrorWaits::CheckDelay(7, interval), "check " + std::to_string(index) + " of a block whose cause lasts came after " + std::to_string(intervals[index]) + " ms");
    }
    lasting.PutOff(7, at + 1000000u);
    lasting.AwaitEnd(7, at + 1000000u);
    Require(lasting.Due(at + 1000000u + GuestMirrorWaits::CheckDelay(7, GuestMirrorWaits::CheckedAfter), 8) == Blocks{7}, "a block put off for a new cause kept the check interval of the last one");
    constexpr std::uint64_t Sleepers = 3000;
    constexpr std::uint64_t Step = 32;
    GuestMirrorWaits many;
    for (std::uint64_t block = 0; block < Sleepers; ++block) many.PutOff(block, 0);
    Require(many.Due(0, Sleepers).size() == Sleepers && many.Due(0, Sleepers).size() == Sleepers, "a block that is due was dropped before it was handled");
    for (std::uint64_t block = 0; block < Sleepers; ++block) many.AwaitEnd(block, 0);
    std::uint64_t checked = 0;
    std::size_t most = 0;
    for (std::uint64_t time = Step; time < 2u * GuestMirrorWaits::CheckedAfter; time += Step) {
        const auto due = many.Due(time, Sleepers);
        most = std::max(most, due.size());
        checked += due.size();
        for (const auto block : due) many.AwaitEnd(block, time);
    }
    Require(checked == Sleepers && most <= 32, std::to_string(checked) + " checks of " + std::to_string(Sleepers) + " blocks put to sleep together, and up to " + std::to_string(most) + " in " + std::to_string(Step) + " ms");
    std::uint64_t now = 100000;
    std::uint64_t tries = 0;
    for (; now < 100000 + 65536; ++now) {
        if (tries != 0 && waits.Due(now, 8).empty()) continue;
        waits.Woken(7, now);
        waits.PutOff(7, now);
        ++tries;
    }
    Require(tries > 8 && tries < 32, "a block that rejoins and is put off at once was tried " + std::to_string(tries) + " times in 65536 ms");
    const auto last = now + GuestMirrorWaits::LongestWait;
    Require(waits.Due(last, 8) == Blocks{7}, "the longest wait is longer than " + std::to_string(GuestMirrorWaits::LongestWait) + " ms");
    waits.Woken(7, last);
    waits.PutOff(7, last + GuestMirrorWaits::LongestWait);
    Require(waits.Due(last + GuestMirrorWaits::LongestWait, 8).empty(), "a block put off again soon after it joined forgot its wait");
    const auto settled = last + 4 * GuestMirrorWaits::LongestWait;
    Require(waits.Due(settled, 8) == Blocks{7}, "a waiting block was lost");
    waits.Woken(7, settled);
    waits.PutOff(7, settled + 2 * GuestMirrorWaits::LongestWait);
    Require(waits.Due(settled + 2 * GuestMirrorWaits::LongestWait, 8) == Blocks{7}, "a block that stayed resident for long kept its old wait");
    waits.Forget(0, 100);
    Require(waits.Size() == 0 && waits.Due(settled * 2, 8).empty(), "a forgotten block still waits");
    for (std::uint64_t block = 0; block < 6000; ++block) {
        waits.PutOff(block, 10);
        static_cast<void>(waits.Due(10, 1));
        waits.Woken(block, 10);
        waits.PutOff(block, 10);
    }
    Require(waits.Due(10, 6000).empty() && waits.Size() == 6000, "6000 waiting blocks did not all keep their wait");
    const auto later = 10 + GuestMirrorWaits::FirstWait;
    Require(waits.Due(later, 256).size() == 256, "more or fewer blocks than asked for were due at once");
    std::uint64_t woken = 0;
    for (auto due = waits.Due(later, 256); !due.empty(); due = waits.Due(later, 256)) {
        woken += due.size();
        for (const auto block : due) waits.Woken(block, later);
    }
    Require(woken == 6000, "only " + std::to_string(woken) + " of 6000 waiting blocks were due");
    Require(waits.Due(later + 2 * GuestMirrorWaits::SettledAfter, 1).empty() && waits.Size() == 0, "blocks that settled are still remembered");
    std::cout << "waits: a block waits for the end of its cause, keeps its delay until it settles, and is then forgotten\n";
}

void oldWorkTests() {
    GuestMirrorOldWork work;
    work.Add(10, 20, 3);
    work.Add(21, 25, 3);
    Require(work.Size() == 1, "two neighbouring runs of one serial were kept apart");
    work.Add(14, 16, 5);
    Require(work.Size() == 3 && work.Awaits(10, 2) && work.Awaits(15, 4) && !work.Awaits(13, 3) && !work.Awaits(17, 3) && !work.Awaits(26, 0) && !work.Awaits(9, 0), "a later run did not replace exactly its part of an earlier one");
    work.Complete(3);
    Require(work.Size() == 1 && work.Awaits(16, 4) && !work.Awaits(17, 0), "completed runs were kept");
    for (std::uint64_t round = 0; round < 1000; ++round) work.Add(0, 63, 6 + round);
    Require(work.Size() == 1 && work.Awaits(0, 1004) && !work.Awaits(0, 1005), "a range changed 1000 times kept more than its last run");
    work.Complete(1005);
    Require(work.Size() == 0, "the last completed run was kept");
    std::cout << "old work: overlapping runs keep the latest serial and leave when it completes\n";
}

}

int main() {
    try {
        residencyTableTests();
        budgetTests();
        evictionThenResidencyTests();
        refusalTests();
        allowTests();
        pinTests();
        failedBindTests();
        coverageTests();
        waitingTableTests();
        waitTests();
        oldWorkTests();
        std::cout << "guest mirror table tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
