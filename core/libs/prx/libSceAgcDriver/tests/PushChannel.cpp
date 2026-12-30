#include "prx/libSceAgcDriver/Execution/include/PushChannel.hpp"
#include "prx/libSceAgcDriver/Execution/include/TablePushWatch.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using AgcDriver::PushChannel;
using AgcDriver::PushCoverage;
using AgcDriver::PushDirtyPages;
using AgcDriver::PushNotice;
using AgcDriver::PushPages;
using AgcDriver::PushSubscription;

constexpr std::uint64_t Block = PushSubscription::BlockBytes;
constexpr std::uint64_t Page = PushSubscription::PageBytes;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::uint64_t Count(const PushSubscription& subscription, PushNotice kind) {
    return subscription.Notices()[static_cast<std::size_t>(kind)];
}

class FakePages final : public PushPages {
public:
    bool Arm(std::uint64_t address, std::size_t bytes) override {
        if (!armable) return false;
        armed.emplace_back(address, address + bytes);
        if (duringArm) duringArm();
        return true;
    }
    bool Armed(std::uint64_t address, std::size_t bytes) override {
        const bool covered = std::ranges::any_of(armed, [&](const auto& range) { return range.first <= address && address + bytes <= range.second; });
        if (covered && afterArmed) std::exchange(afterArmed, nullptr)();
        return covered;
    }
    bool ArmingHeld(std::uint64_t, std::size_t) override { return held; }
    bool armable = true;
    bool held = false;
    void (*duringArm)() = nullptr;
    std::function<void()> afterArmed;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> armed;
};

void idleTests() {
    Require(!PushChannel::Live(), "the channel was live before any subscription");
    PushChannel::Notify(0x10'0000'0000ull, 0x10'0001'0000ull, PushNotice::Cpu);
    PushChannel::NoteProducerWrite(0x10'0000'0000ull, 0x10'0001'0000ull, nullptr);
}

void heldBlocksTests() {
    PushSubscription subscription;
    const std::uint64_t base = 0x10'0000'0000ull;
    subscription.Hold(base, base + 3u * Block);
    Require(subscription.Held(base + Block, base + Block + 16u), "a held range did not report its middle block as held");
    Require(!subscription.Held(base + 3u * Block, base + 4u * Block), "the block after a held range reported as held");
    PushChannel::Notify(base + 5u * Block, base + 6u * Block, PushNotice::Store);
    Require(subscription.TakeDirtyPages().empty() && Count(subscription, PushNotice::Store) == 0u, "a notice outside every held block dirtied a block or was counted");
    for (int notice = 0; notice < 1000; ++notice) PushChannel::Notify(base + Block + 64u, base + Block + 128u, PushNotice::Cpu);
    PushChannel::Notify(base + 2u * Block - 8u, base + 2u * Block + 8u, PushNotice::Release);
    const auto blocks = subscription.TakeDirtyPages();
    Require(blocks == std::vector<PushDirtyPages>{{base / Block + 1u, 0x8001u}, {base / Block + 2u, 0x0001u}}, "notices over held blocks did not coalesce into the pages they touched");
    Require(subscription.TakeDirtyPages().empty(), "taking the dirty pages did not clear them");
    Require(Count(subscription, PushNotice::Cpu) == 1000u && Count(subscription, PushNotice::Release) == 1u, "the per-kind notice counts are wrong");
    PushChannel::Notify(0u, ~std::uint64_t{0}, PushNotice::Mapping);
    Require(subscription.TakeDirtyPages() == std::vector<PushDirtyPages>{{base / Block, 0xffffu}, {base / Block + 1u, 0xffffu}, {base / Block + 2u, 0xffffu}}, "a notice wider than the held blocks did not dirty all of them");
    const std::uint64_t edge = std::uint64_t{1} << 40u;
    subscription.Hold(edge - Block, edge + Block);
    PushChannel::Notify(edge - Page, edge + Page, PushNotice::Store);
    Require(subscription.TakeDirtyPages() == std::vector<PushDirtyPages>{{edge / Block - 1u, 0x8000u}, {edge / Block, 0x0001u}}, "a notice across a region boundary lost a side");
    bool refused = false;
    try {
        subscription.Hold(std::uint64_t{128} << 40u, (std::uint64_t{128} << 40u) + Block);
    } catch (const std::exception&) {
        refused = true;
    }
    Require(refused, "a range above the 128 TiB the notices cover was held");
}

void fanOutTests() {
    PushSubscription images;
    PushSubscription buffers;
    Require(PushChannel::Live(), "the channel was not live with two subscriptions");
    const std::uint64_t image = 0x20'0000'0000ull;
    const std::uint64_t buffer = 0x20'0010'0000ull;
    images.Hold(image, image + Block);
    buffers.Hold(buffer, buffer + Block);
    buffers.Hold(image, image + Block);
    PushChannel::Notify(image, image + Page, PushNotice::Store);
    PushChannel::Notify(buffer, buffer + Page, PushNotice::Store);
    Require(images.TakeDirtyPages() == std::vector<PushDirtyPages>{{image / Block, 1u}}, "a subscription saw a write outside its held blocks or missed one inside");
    Require(buffers.TakeDirtyPages() == std::vector<PushDirtyPages>{{image / Block, 1u}, {buffer / Block, 1u}}, "the second subscription did not see every write in its held blocks");
    const int producer = 0;
    PushChannel::NoteProducerWrite(image, image + Page, &producer);
    PushChannel::NoteProducerWrite(image, image + Page, &producer);
    PushChannel::NoteProducerWrite(buffer + 2u * Block, buffer + 3u * Block, &producer);
    const auto writes = images.TakeProducerWrites();
    Require(writes.size() == 1u && writes.begin()->producer == &producer && writes.begin()->begin == image, "repeated producer writes were not deduplicated or lost their producer");
    Require(Count(images, PushNotice::Device) == 2u, "producer writes over held blocks were not counted");
    Require(buffers.TakeProducerWrites().size() == 1u, "the second subscription did not see the producer write into its held block");
    buffers.Leave();
    Require(!buffers.Live() && images.Live(), "leaving the channel left the wrong subscription registered");
    PushChannel::Notify(buffer, buffer + Page, PushNotice::Store);
    Require(buffers.TakeDirtyPages().empty(), "a subscription that left the channel still received notices");
    buffers.Leave();
    Require(PushChannel::Live(), "leaving the channel twice ended another subscription");
}

void limitTests() {
    std::vector<std::unique_ptr<PushSubscription>> all;
    for (std::size_t index = 0; index < PushChannel::MaxSubscriptions; ++index) all.push_back(std::make_unique<PushSubscription>());
    bool refused = false;
    try {
        PushSubscription extra;
    } catch (const std::exception&) {
        refused = true;
    }
    Require(refused, "a subscription above the limit was accepted");
    all.pop_back();
    const PushSubscription reused;
    Require(reused.Live(), "the place of a subscription that ended was not reused");
}

std::uint64_t racedAddress = 0;

void coverageTests() {
    PushSubscription subscription;
    FakePages pages;
    const std::uint64_t base = 0x30'0000'0000ull;
    racedAddress = base + Page;
    pages.duringArm = [] { PushChannel::Notify(racedAddress, racedAddress + 4u, PushNotice::Store); };
    Require(subscription.HoldAndArm(pages, base, base + 2u * Page), "arming two pages was refused");
    Require(subscription.TakeDirtyPages() == std::vector<PushDirtyPages>{{base / Block, 2u}}, "a store while the pages were being armed was lost");
    Require(subscription.Cover(pages, base, base + 2u * Page) == PushCoverage::Trapped, "an armed range was not trapped");
    pages.armable = false;
    Require(!subscription.HoldAndArm(pages, base + Block, base + Block + Page), "a refused arm was reported as armed");
    Require(subscription.Cover(pages, base + Block, base + Block + Page) == PushCoverage::None, "memory that is not armed was covered");
    Require(subscription.Cover(pages, base, base) == PushCoverage::None, "an empty range was covered");
}

void tableWatchTests() {
    const std::vector<std::byte> memory(2u * Block);
    const auto address = (static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(memory.data())) + Block - 1u) & ~(Block - 1u);
    constexpr std::uint64_t bytes = 256u;
    FakePages pages;
    AgcDriver::TablePushWatch watch(pages);
    const auto store = [&] {
        if (pages.armed.empty()) return;
        pages.armed.clear();
        PushChannel::Notify(address + 64u, address + 68u, PushNotice::Store);
    };
    pages.afterArmed = store;
    const auto raced = watch.Watch(address, bytes);
    store();
    Require(raced == 0u || !watch.Unchanged(address, bytes, raced), "a table whose pages were opened by a store while they were being watched was vouched for after a later store");
    const auto token = watch.Watch(address, bytes);
    Require(token != 0u && watch.Unchanged(address, bytes, token), "an armed table was not vouched for");
    store();
    Require(!watch.Unchanged(address, bytes, token), "a table was vouched for after a store into it");
    pages.held = true;
    const auto arms = pages.armed.size();
    const auto deferred = watch.Watch(address, bytes);
    Require(deferred == AgcDriver::TablePushWatch::Deferred && !watch.Unchanged(address, bytes, deferred) && pages.armed.size() == arms, "a table whose arming is held was armed, vouched for or not reported as deferred");
    pages.held = false;
    const auto released = watch.Watch(address, bytes);
    Require(released != 0u && released != AgcDriver::TablePushWatch::Deferred && watch.Unchanged(address, bytes, released), "a table was not vouched for once its arming was released");
    pages.armed.clear();
    pages.armable = false;
    Require(watch.Watch(address, bytes) == 0u, "a table that cannot be armed was reported as deferred");
}

void trackerNoticeTests() {
    PushSubscription subscription;
    constexpr std::uint32_t guestReadWrite = 0x04u;
    auto* const memory = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(Block, Block));
    Require(memory != nullptr, "cannot allocate guest memory for the tracker notices");
    GuestArena::GuestArenaCommit_nid_postfix(memory, Block, guestReadWrite, Block);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
#ifndef _WIN32
    if (AgcDriver::GuestMemory::CollectWrites(address, Block) == 0u) {
        std::cout << "tracker notices: guest memory is not write-watched here, not checked\n";
        GuestArena::GuestArenaReset_nid_postfix(memory, Block);
        return;
    }
#endif
    subscription.Hold(address, address + Block);
    const auto store = [&] {
        AgcDriver::GuestMemory::StoreOwnBytes(address + Page, 16u, [&] { memory[Page] = std::byte{1}; });
    };
    store();
    Require(Count(subscription, PushNotice::Driver) != 0u && !subscription.TakeDirtyPages().empty(), "a driver store into a held block gave no notice");
    Require(subscription.TakeProducerWrites().empty(), "a driver store outside a store-back scope named a producer");
    const int producer = 0;
    {
        const PushChannel::StoreBack storing(&producer);
        store();
    }
    const auto writes = subscription.TakeProducerWrites();
    Require(!writes.empty() && std::ranges::all_of(writes, [&](const auto& write) { return write.producer == &producer; }), "a driver store inside a store-back scope did not name its producer");
    Require(subscription.TakeDirtyPages().empty(), "a driver store inside a store-back scope also dirtied the block");
    store();
    Require(!subscription.TakeDirtyPages().empty(), "a driver store after a store-back scope did not dirty the block");
    GuestArena::GuestArenaReset_nid_postfix(memory, Block);
}

void leaveRaceTests() {
    const std::uint64_t base = 0x40'0000'0000ull;
    std::atomic<bool> stop{false};
    std::vector<std::thread> writers;
    for (int writer = 0; writer < 4; ++writer) writers.emplace_back([&, writer] {
        while (!stop.load(std::memory_order_relaxed)) {
            PushChannel::Notify(base, base + Block, PushNotice::Store);
            PushChannel::NoteProducerWrite(base, base + Block, reinterpret_cast<const void*>(static_cast<std::uintptr_t>(writer + 1)));
        }
    });
    for (int round = 0; round < 200; ++round) {
        auto subscription = std::make_unique<PushSubscription>();
        subscription->Hold(base, base + Block);
        static_cast<void>(subscription->TakeDirtyPages());
        static_cast<void>(subscription->TakeProducerWrites());
    }
    stop.store(true);
    for (auto& writer : writers) writer.join();
    Require(!PushChannel::Live(), "the channel stayed live after every subscription ended");
}

}

int main() {
    try {
        idleTests();
        heldBlocksTests();
        fanOutTests();
        limitTests();
        coverageTests();
        tableWatchTests();
        trackerNoticeTests();
        leaveRaceTests();
        std::cout << "push channel tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
