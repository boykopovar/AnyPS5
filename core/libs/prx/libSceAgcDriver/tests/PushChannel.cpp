#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/PushChannel.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::PushBlockIndex;
using AgcDriver::PushChannel;
using AgcDriver::PushCoverage;
using AgcDriver::PushNotice;
using AgcDriver::PushPages;
using AgcDriver::PushSubscription;

constexpr std::uint64_t Block = PushSubscription::BlockBytes;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::uint64_t Count(const PushSubscription& subscription, PushNotice kind) {
    return subscription.Notices()[static_cast<std::size_t>(kind)];
}

class FakePages final : public PushPages {
public:
    std::uint64_t Collect(std::uint64_t, std::size_t) override {
        return ++collects;
    }
    bool Unchanged(std::uint64_t, std::size_t, std::uint64_t) override {
        return true;
    }
    std::size_t Arm(std::uint64_t address, std::size_t bytes) override {
        if (!armable) return 0;
        armed.emplace_back(address, address + bytes);
        return (bytes + 4095u) / 4096u;
    }
    bool Armed(std::uint64_t address, std::size_t bytes) override {
        return std::ranges::any_of(armed, [&](const auto& range) { return range.first <= address && address + bytes <= range.second; });
    }
    bool Watched(std::uint64_t, std::size_t) override {
        return watched;
    }
    bool armable = true;
    bool watched = false;
    std::uint64_t collects = 0;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> armed;
};

void heldBlocksTests() {
    PushSubscription subscription;
    const std::uint64_t base = 0x10'0000'0000ull;
    subscription.Hold(base, base + 3u * Block);
    Require(subscription.Held(base + Block, base + Block + 16u), "a held range did not report its middle block as held");
    Require(!subscription.Held(base + 3u * Block, base + 4u * Block), "the block after a held range reported as held");
    PushChannel::Notify(base + 5u * Block, base + 6u * Block, PushNotice::Title);
    Require(subscription.TakeDirtyBlocks().empty(), "a notice outside every held block dirtied a block");
    Require(Count(subscription, PushNotice::Title) == 0u, "a notice outside every held block was counted");
    for (int notice = 0; notice < 100000; ++notice) PushChannel::Notify(base + Block + 64u, base + Block + 128u, PushNotice::Cpu);
    PushChannel::Notify(base + 2u * Block - 8u, base + 2u * Block + 8u, PushNotice::Release);
    const auto blocks = subscription.TakeDirtyBlocks();
    Require(blocks == std::vector<std::uint64_t>{base / Block + 1u, base / Block + 2u}, "a burst of notices over held blocks did not coalesce into one dirty bit per block: " + std::to_string(blocks.size()) + " blocks");
    Require(subscription.TakeDirtyBlocks().empty(), "taking the dirty blocks did not clear them");
    Require(Count(subscription, PushNotice::Cpu) == 100000u && Count(subscription, PushNotice::Release) == 1u, "the per-kind notice counts are wrong");
    bool refused = false;
    try {
        subscription.Hold(std::uint64_t{128} << 40u, (std::uint64_t{128} << 40u) + Block);
    } catch (const std::exception&) {
        refused = true;
    }
    Require(refused, "a range above the 128 TiB the notices cover was held");
}

void fanOutTests() {
    const auto live = PushChannel::Subscriptions();
    PushSubscription images;
    PushSubscription buffers;
    Require(PushChannel::Subscriptions() == live + 2u, "two subscriptions did not both register");
    const std::uint64_t image = 0x20'0000'0000ull;
    const std::uint64_t buffer = 0x20'0010'0000ull;
    images.Hold(image, image + Block);
    buffers.Hold(buffer, buffer + Block);
    buffers.Hold(image, image + Block);
    PushChannel::Notify(image, image + 4096u, PushNotice::Title);
    PushChannel::Notify(buffer, buffer + 4096u, PushNotice::Title);
    Require(images.TakeDirtyBlocks() == std::vector<std::uint64_t>{image / Block}, "a subscription saw a write outside its held blocks or missed one inside");
    Require(buffers.TakeDirtyBlocks() == std::vector<std::uint64_t>{image / Block, buffer / Block}, "the second subscription did not see every write in its held blocks");
    const int producer = 0;
    PushChannel::NoteProducerWrite(image, image + 4096u, &producer);
    PushChannel::NoteProducerWrite(image, image + 4096u, &producer);
    PushChannel::NoteProducerWrite(buffer + 2u * Block, buffer + 3u * Block, &producer);
    const auto writes = images.TakeProducerWrites();
    Require(writes.size() == 1u && writes.begin()->producer == &producer && writes.begin()->begin == image, "repeated producer writes were not deduplicated or lost their producer");
    Require(Count(images, PushNotice::Device) == 2u, "producer writes over held blocks were not counted");
    Require(buffers.TakeProducerWrites().size() == 1u, "the second subscription did not see the producer write into its held block");
    {
        const PushChannel::StoreBack storing(&producer);
        PushChannel::Notify(image, image + 4096u, PushNotice::Driver);
    }
    const auto stored = images.TakeProducerWrites();
    Require(stored.size() == 1u && stored.begin()->producer == &producer, "a driver store inside a store-back scope did not become a producer write naming the producer");
    Require(images.TakeDirtyBlocks().empty(), "a driver store inside a store-back scope also dirtied the block");
    PushChannel::Notify(image, image + 4096u, PushNotice::Driver);
    Require(images.TakeDirtyBlocks().size() == 1u, "a driver store outside a store-back scope did not dirty the block");
    buffers.Discard();
    buffers.Leave();
    Require(!buffers.Live() && PushChannel::Subscriptions() == live + 1u, "leaving the channel left the subscription registered");
    PushChannel::Notify(buffer, buffer + 4096u, PushNotice::Title);
    Require(buffers.TakeDirtyBlocks().empty(), "a subscription that left the channel still received notices");
    buffers.Leave();
}

void coverageTests() {
    PushSubscription subscription;
    FakePages pages;
    const std::uint64_t base = 0x30'0000'0000ull;
    Require(subscription.HoldAndArm(pages, base, base + 8192u, false) == 2u, "arming two pages did not report two pages");
    Require(subscription.Held(base, base + 1u), "arming a range did not hold it");
    Require(subscription.Cover(pages, base, base + 8192u) == PushCoverage::Trapped, "an armed range was not trapped");
    pages.armable = false;
    pages.watched = true;
    Require(subscription.HoldAndArm(pages, base + Block, base + Block + 4096u, true) == 0u && pages.armed.size() == 1u, "the sweep policy armed watched memory");
    Require(subscription.Cover(pages, base + Block, base + Block + 4096u) == PushCoverage::Swept, "watched memory that is not armed was not swept");
    pages.watched = false;
    Require(subscription.Cover(pages, base + 2u * Block, base + 2u * Block + 4096u) == PushCoverage::None, "memory neither armed nor watched was covered");
    Require(!subscription.SweepDue().has_value(), "a sweep was due with no swept ranges");
    subscription.AddSwept(base + Block, base + Block + 4096u);
    subscription.AddSwept(base + Block + 2048u, base + Block + 8192u);
    const auto due = subscription.SweepDue();
    Require(due.has_value() && due->size() == 1u && due->front() == std::pair{base + Block, base + Block + 8192u}, "overlapping swept ranges were not merged into one sweep");
    subscription.RemoveSwept(base + Block, base + Block + 4096u);
    subscription.RemoveSwept(base + Block + 2048u, base + Block + 8192u);
    Require(!subscription.SweepDue().has_value(), "removed swept ranges were still swept");
}

bool hostStackTests() {
    alignas(4096) std::array<std::uint32_t, 2048> table{};
    const auto begin = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(table.data()));
    const auto end = begin + sizeof(table);
    if (!GuestArena::GuestArenaContains_nid_postfix(table.data(), sizeof(table))) return false;
    PushSubscription subscription;
    AgcDriver::GuestPushPages pages;
    Require(subscription.HoldAndArm(pages, begin, end, false) == 0u, "a table on the calling thread's stack inside the guest window was armed");
    Require(subscription.Cover(pages, begin, end) != PushCoverage::Trapped, "a table on the calling thread's stack inside the guest window was covered by write traps");
    for (std::uint32_t index = 0; index < table.size(); ++index) table[index] = index + 1u;
    Require(table.front() == 1u && table.back() == table.size(), "a table on the calling thread's stack lost a store after it was offered to the write traps");
    return true;
}

bool mixedAccessTests() {
    constexpr std::size_t Page = 4096u;
    if (!GuestWriteWatch::GuestWriteWatchWriteTrapsAvailable_nid_postfix()) return false;
    for (const bool trappedFirst : {true, false}) {
        auto* base = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Block, Block));
        Require(base != nullptr, "cannot reserve guest memory");
        const auto address = reinterpret_cast<std::uintptr_t>(base);
        GuestArena::GuestArenaCommit_nid_postfix(base, Block, 0x04u, Block);
        GuestArena::GuestArenaSetProtection_nid_postfix(address + Page, Page, 0x02u);
        for (const std::size_t page : {0u, 2u}) Require(GuestWriteWatch::GuestWriteWatchArmWrites_nid_postfix(address + page * Page, Page) == 1u, "a page beside a read-only page was not armed");
        const auto writable = [&](std::size_t page) { return AgcDriver::GuestMemory::Accessible(base + page * Page, Page, true); };
        if (trappedFirst) Require(writable(0u), "an armed page beside a read-only page reads as not writable");
        Require(!writable(1u), "a read-only page between two armed pages reads as writable");
        Require(writable(0u) && writable(2u), "a read-only page between two armed pages made them read as not writable");
        Require(!AgcDriver::GuestMemory::Accessible(base, 3u * Page, true) && AgcDriver::GuestMemory::Accessible(base, 3u * Page), "a range over armed and read-only pages has the wrong access");
        base[2u * Page] = 1u;
        Require(writable(2u) && !writable(1u), "a fired page changed the access of its read-only neighbour");
        GuestWriteWatch::GuestWriteWatchDisarmWrites_nid_postfix(address, Block);
        GuestArena::GuestArenaReset_nid_postfix(base, Block);
        GuestArena::GuestArenaRelease_nid_postfix(base, Block);
    }
    return true;
}

void blockIndexTests() {
    PushBlockIndex<int> index;
    const int first = 1;
    const int second = 2;
    const std::uint64_t base = 0x40'0000'0000ull;
    index.Add(base, base + 2u * Block + 1u, &first);
    index.Add(base + Block, base + Block + 64u, &second);
    std::multiset<int> seen;
    index.ForRange(base + Block, base + Block + 1u, [&](int item) { seen.insert(item); });
    Require(seen == std::multiset<int>{1, 2}, "a range query did not find both items over the block");
    seen.clear();
    index.ForBlock(base / Block + 2u, [&](int item) { seen.insert(item); });
    Require(seen == std::multiset<int>{1}, "a block query did not find only the item reaching that block");
    seen.clear();
    index.ForRange(0, ~std::uint64_t{0}, [&](int item) { seen.insert(item); });
    Require(seen == std::multiset<int>{1, 1, 1, 2}, "a query wider than the index did not visit each item once per block");
    index.Remove(base, base + 2u * Block + 1u, &first);
    Require(index.Blocks() == 1u, "removing an item left its blocks");
    index.Remove(base + Block, base + Block + 64u, &second);
    Require(index.Blocks() == 0u, "removing the last item left a block");
}

}

int main() {
    try {
        heldBlocksTests();
        fanOutTests();
        coverageTests();
        blockIndexTests();
        const bool mixed = mixedAccessTests();
        const bool stack = hostStackTests();
        std::cout << "push channel tests passed" << (stack ? "" : " (the calling thread's stack is outside the guest window)") << (mixed ? "" : " (write traps are not available)") << "\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
