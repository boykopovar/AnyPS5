#include "prx/libSceAgcDriver/Graphics/include/GuestMirror.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::GuestMirrorTable;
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

}

int main() {
    try {
        residencyTableTests();
        budgetTests();
        evictionThenResidencyTests();
        refusalTests();
        std::cout << "guest mirror table tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
