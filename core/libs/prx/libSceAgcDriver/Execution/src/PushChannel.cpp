#include "prx/libSceAgcDriver/Execution/include/PushChannel.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/HostThreadSlot.hpp"
#include <algorithm>
#include <bit>
#include <stdexcept>
#include <string>
#include <thread>

namespace AgcDriver {

namespace {

constexpr std::uint64_t RegionShift = 40u;
constexpr std::size_t Regions = 128u;
constexpr std::uint64_t RegionBlocks = (std::uint64_t{1} << RegionShift) / PushSubscription::BlockBytes;
constexpr std::uint64_t RegionWords = RegionBlocks / 64u;
constexpr std::uint64_t SummaryWords = RegionWords / 64u;
constexpr std::uint64_t TopWords = SummaryWords / 64u;

struct Slot {
    std::atomic<PushSubscription*> subscription{nullptr};
    std::atomic<std::uint32_t> users{0};
};

Slot slots[PushChannel::MaxSubscriptions];
std::once_flag sinksInstalled;
std::atomic<std::uint32_t> liveSubscriptions{0};

struct StoringProducerTag;
using StoringProducer = HostThreadSlot<const void*, StoringProducerTag>;

class SlotUse {
public:
    explicit SlotUse(Slot& slot) noexcept : slot(slot) {
        slot.users.fetch_add(1u);
    }
    ~SlotUse() {
        slot.users.fetch_sub(1u);
    }
    SlotUse(const SlotUse&) = delete;
    SlotUse& operator=(const SlotUse&) = delete;

private:
    Slot& slot;
};

template <typename Visit>
void forSubscriptions(Visit&& visit) {
    if (!PushChannel::Live()) return;
    for (auto& slot : slots) {
        if (slot.subscription.load(std::memory_order_acquire) == nullptr) continue;
        const SlotUse use(slot);
        if (auto* subscription = slot.subscription.load()) visit(*subscription);
    }
}

void storeSink(std::uintptr_t begin, std::uintptr_t end) noexcept {
    PushChannel::Notify(begin, end, PushNotice::Store);
}

void stampListener(std::uint64_t address, std::uint64_t bytes, GuestMemory::WriteBumpSource source) {
    using Source = GuestMemory::WriteBumpSource;
    switch (source) {
        case Source::Pending: return;
        case Source::Cpu: PushChannel::Notify(address, address + bytes, PushNotice::Cpu); return;
        case Source::Driver:
            if (const auto* producer = StoringProducer::Get(); producer != nullptr) PushChannel::NoteProducerWrite(address, address + bytes, producer, PushNotice::Driver);
            else PushChannel::Notify(address, address + bytes, PushNotice::Driver);
            return;
        case Source::Release: PushChannel::Notify(address, address + bytes, PushNotice::Release); return;
        default: PushChannel::Notify(address, address + bytes, PushNotice::Mapping); return;
    }
}

std::uint16_t pagesOf(std::uint64_t block, std::uint64_t begin, std::uint64_t end) {
    const auto blockBegin = block * PushSubscription::BlockBytes;
    const auto from = std::max(begin, blockBegin) - blockBegin;
    const auto to = std::min(end, blockBegin + PushSubscription::BlockBytes) - blockBegin;
    const auto first = static_cast<std::uint32_t>(from / PushSubscription::PageBytes);
    const auto last = static_cast<std::uint32_t>((to - 1u) / PushSubscription::PageBytes);
    return static_cast<std::uint16_t>(((std::uint32_t{1} << (last + 1u)) - 1u) & ~((std::uint32_t{1} << first) - 1u));
}

}

struct PushRegion {
    std::atomic<std::uint64_t> held[RegionWords];
    std::atomic<std::uint64_t> dirty[RegionWords];
    std::atomic<std::uint64_t> summary[SummaryWords];
    std::atomic<std::uint64_t> top[TopWords];
    std::atomic<std::atomic<std::uint16_t>*> pages[RegionWords];

    ~PushRegion() {
        for (auto& chunk : pages) delete[] chunk.load(std::memory_order_acquire);
    }
};

bool GuestPushPages::Arm(std::uint64_t address, std::size_t bytes) {
    if (GuestArena::GuestArenaArmWriteNotices_nid_no_patch(static_cast<std::uintptr_t>(address), bytes)) return true;
#ifdef _WIN32
    if (ArmingHeld(address, bytes)) return false;
    return GuestMemory::CollectWrites(address, bytes) != 0u && GuestArena::GuestArenaArmWriteNotices_nid_no_patch(static_cast<std::uintptr_t>(address), bytes);
#else
    return false;
#endif
}

bool GuestPushPages::Armed(std::uint64_t address, std::size_t bytes) {
    return GuestArena::GuestArenaWriteNoticesArmed_nid_no_patch(static_cast<std::uintptr_t>(address), bytes);
}

bool GuestPushPages::ArmingHeld(std::uint64_t address, std::size_t bytes) {
    return GuestArena::GuestArenaArmingHeld_nid_no_patch(static_cast<std::uintptr_t>(address), bytes);
}

bool GuestPushPages::ArmingPostponed(std::uint64_t address, std::size_t bytes) {
    return GuestArena::GuestArenaArmingPostponed_nid_no_patch(static_cast<std::uintptr_t>(address), bytes);
}

std::uint64_t GuestPushPages::ArmingReleases() {
    return GuestArena::GuestArenaArmingReleases_nid_no_patch();
}

PushSubscription::PushSubscription() : regions(new std::atomic<PushRegion*>[Regions]{}), dirtyRegions(new std::atomic<std::uint64_t>[Regions / 64u]{}) {
    std::call_once(sinksInstalled, [] {
        GuestMemory::SetWriteNoticeListener(&stampListener);
        GuestArena::GuestArenaSetWriteSink_nid_no_patch(&storeSink);
    });
    slot.store(PushChannel::Subscribe(*this), std::memory_order_release);
}

PushSubscription::~PushSubscription() {
    Leave();
    for (std::size_t region = 0; region < Regions; ++region) delete regions[region].load(std::memory_order_acquire);
}

template <typename Visit>
void PushSubscription::forWords(std::uint64_t begin, std::uint64_t end, Visit&& visit) const {
    if (end <= begin) return;
    const auto firstBlock = begin / BlockBytes;
    const auto lastBlock = std::min((end - 1u) / BlockBytes, Regions * RegionBlocks - 1u);
    for (auto block = firstBlock; block <= lastBlock;) {
        const auto index = block / RegionBlocks;
        const auto regionLast = std::min(lastBlock, (index + 1u) * RegionBlocks - 1u);
        if (auto* region = regions[index].load(std::memory_order_acquire)) {
            const auto first = block % RegionBlocks;
            const auto last = regionLast % RegionBlocks;
            for (auto word = first / 64u; word <= last / 64u; ++word) {
                auto mask = ~std::uint64_t{0};
                if (word == first / 64u) mask &= ~std::uint64_t{0} << (first % 64u);
                if (word == last / 64u) mask &= ~std::uint64_t{0} >> (63u - last % 64u);
                if (!visit(index, *region, word, mask)) return;
            }
        }
        block = regionLast + 1u;
    }
}

void PushSubscription::Hold(std::uint64_t begin, std::uint64_t end) {
    if (end <= begin) return;
    if ((end - 1u) >> RegionShift >= Regions) throw std::runtime_error("AGC driver: a pushed range lies above the 128 TiB the write notices cover");
    for (auto index = begin >> RegionShift; index <= (end - 1u) >> RegionShift; ++index) {
        if (regions[index].load(std::memory_order_acquire) != nullptr) continue;
        auto fresh = std::make_unique<PushRegion>();
        PushRegion* expected = nullptr;
        if (regions[index].compare_exchange_strong(expected, fresh.get(), std::memory_order_acq_rel)) static_cast<void>(fresh.release());
    }
    forWords(begin, end, [](std::uint64_t, PushRegion& region, std::uint64_t word, std::uint64_t mask) {
        if (region.pages[word].load(std::memory_order_acquire) == nullptr) {
            auto chunk = std::make_unique<std::atomic<std::uint16_t>[]>(64u);
            std::atomic<std::uint16_t>* expected = nullptr;
            if (region.pages[word].compare_exchange_strong(expected, chunk.get(), std::memory_order_acq_rel)) static_cast<void>(chunk.release());
        }
        region.held[word].fetch_or(mask);
        return true;
    });
}

bool PushSubscription::Held(std::uint64_t begin, std::uint64_t end) const {
    bool held = false;
    forWords(begin, end, [&](std::uint64_t, PushRegion& region, std::uint64_t word, std::uint64_t mask) {
        held = (region.held[word].load() & mask) != 0u;
        return !held;
    });
    return held;
}

bool PushSubscription::HoldAndArm(PushPages& pages, std::uint64_t begin, std::uint64_t end) {
    if (end <= begin) return false;
    Hold(begin, end);
    return pages.Arm(begin, static_cast<std::size_t>(end - begin));
}

PushCoverage PushSubscription::Cover(PushPages& pages, std::uint64_t begin, std::uint64_t end) const {
    return end > begin && pages.Armed(begin, static_cast<std::size_t>(end - begin)) ? PushCoverage::Trapped : PushCoverage::None;
}

void PushSubscription::Mark(std::uint64_t begin, std::uint64_t end, PushNotice kind) noexcept {
    bool marked = false;
    forWords(begin, end, [&](std::uint64_t index, PushRegion& region, std::uint64_t word, std::uint64_t mask) {
        const auto bits = region.held[word].load() & mask;
        if (bits == 0u) return true;
        auto* chunk = region.pages[word].load(std::memory_order_acquire);
        for (auto remaining = bits; remaining != 0u; remaining &= remaining - 1u) {
            const auto bit = static_cast<std::uint64_t>(std::countr_zero(remaining));
            chunk[bit].fetch_or(pagesOf(index * RegionBlocks + word * 64u + bit, begin, end));
        }
        region.dirty[word].fetch_or(bits);
        region.summary[word / 64u].fetch_or(std::uint64_t{1} << (word % 64u));
        region.top[word / 4096u].fetch_or(std::uint64_t{1} << ((word / 64u) % 64u));
        dirtyRegions[index / 64u].fetch_or(std::uint64_t{1} << (index % 64u));
        marked = true;
        return true;
    });
    if (marked) notices[static_cast<std::size_t>(kind)].fetch_add(1u, std::memory_order_relaxed);
}

void PushSubscription::NoteProducerWrite(std::uint64_t begin, std::uint64_t end, const void* producer, PushNotice kind) {
    if (!Held(begin, end)) return;
    notices[static_cast<std::size_t>(kind)].fetch_add(1u, std::memory_order_relaxed);
    const std::lock_guard lock(producerMutex);
    producerWrites.insert(PushProducerWrite{begin, end, producer});
}

std::vector<PushDirtyPages> PushSubscription::TakeDirtyPages() {
    std::vector<PushDirtyPages> blocks;
    const auto take = [](std::atomic<std::uint64_t>& bits, auto&& visit) {
        for (auto remaining = bits.exchange(0u); remaining != 0u; remaining &= remaining - 1u) visit(static_cast<std::uint64_t>(std::countr_zero(remaining)));
    };
    for (std::uint64_t group = 0; group < Regions / 64u; ++group) take(dirtyRegions[group], [&](std::uint64_t regionBit) {
        const auto index = group * 64u + regionBit;
        auto& region = *regions[index].load(std::memory_order_acquire);
        for (std::uint64_t topWord = 0; topWord < TopWords; ++topWord) take(region.top[topWord], [&](std::uint64_t topBit) {
            const auto summaryWord = topWord * 64u + topBit;
            take(region.summary[summaryWord], [&](std::uint64_t summaryBit) {
                const auto word = summaryWord * 64u + summaryBit;
                auto* chunk = region.pages[word].load(std::memory_order_acquire);
                take(region.dirty[word], [&](std::uint64_t bit) {
                    const auto pages = chunk[bit].exchange(0u);
                    blocks.push_back({index * RegionBlocks + word * 64u + bit, pages != 0u ? pages : std::uint16_t{0xffffu}});
                });
            });
        });
    });
    return blocks;
}

std::set<PushProducerWrite> PushSubscription::TakeProducerWrites() {
    std::set<PushProducerWrite> taken;
    const std::lock_guard lock(producerMutex);
    taken.swap(producerWrites);
    return taken;
}

PushSubscription::Counts PushSubscription::Notices() const {
    Counts counts{};
    for (std::size_t kind = 0; kind < counts.size(); ++kind) counts[kind] = notices[kind].load(std::memory_order_relaxed);
    return counts;
}

void PushSubscription::Leave() {
    PushChannel::Unsubscribe(slot.exchange(PushChannel::MaxSubscriptions, std::memory_order_acq_rel));
}

bool PushSubscription::Live() const {
    return slot.load(std::memory_order_acquire) < PushChannel::MaxSubscriptions;
}

bool PushChannel::Live() noexcept {
    return Subscriptions() != 0u;
}

std::uint32_t PushChannel::Subscriptions() noexcept {
    return liveSubscriptions.load(std::memory_order_acquire);
}

void PushChannel::Notify(std::uint64_t begin, std::uint64_t end, PushNotice kind) noexcept {
    forSubscriptions([&](PushSubscription& subscription) noexcept { subscription.Mark(begin, end, kind); });
}

void PushChannel::NoteProducerWrite(std::uint64_t begin, std::uint64_t end, const void* producer, PushNotice kind) {
    forSubscriptions([&](PushSubscription& subscription) { subscription.NoteProducerWrite(begin, end, producer, kind); });
}

std::size_t PushChannel::Subscribe(PushSubscription& subscription) {
    for (std::size_t index = 0; index < MaxSubscriptions; ++index) {
        PushSubscription* expected = nullptr;
        if (slots[index].subscription.compare_exchange_strong(expected, &subscription)) {
            liveSubscriptions.fetch_add(1u);
            return index;
        }
    }
    throw std::runtime_error("AGC driver: more than " + std::to_string(MaxSubscriptions) + " push channel subscriptions are live");
}

void PushChannel::Unsubscribe(std::size_t slot) {
    if (slot >= MaxSubscriptions) return;
    slots[slot].subscription.store(nullptr);
    liveSubscriptions.fetch_sub(1u);
    while (slots[slot].users.load() != 0u) std::this_thread::yield();
}

PushChannel::StoreBack::StoreBack(const void* producer) : previous(StoringProducer::Get()) {
    StoringProducer::Set(producer);
}

PushChannel::StoreBack::~StoreBack() {
    StoringProducer::Set(previous);
}

}
