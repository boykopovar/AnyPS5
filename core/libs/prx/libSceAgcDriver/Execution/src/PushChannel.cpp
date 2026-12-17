#include "prx/libSceAgcDriver/Execution/include/PushChannel.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <bit>
#include <mutex>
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
thread_local const void* storingProducer = nullptr;

class SlotUse {
public:
    explicit SlotUse(Slot& slot) noexcept : slot(slot) {
        slot.users.fetch_add(1u, std::memory_order_acq_rel);
    }
    ~SlotUse() {
        slot.users.fetch_sub(1u, std::memory_order_acq_rel);
    }
    SlotUse(const SlotUse&) = delete;
    SlotUse& operator=(const SlotUse&) = delete;

private:
    Slot& slot;
};

std::atomic<std::uint32_t> liveSubscriptions{0};
std::atomic<bool> everSubscribed{false};

template <typename Visit>
void ForSubscriptions(Visit&& visit) {
    if (liveSubscriptions.load(std::memory_order_acquire) == 0u) return;
    for (auto& slot : slots) {
        if (slot.subscription.load(std::memory_order_acquire) == nullptr) continue;
        const SlotUse use(slot);
        if (auto* subscription = slot.subscription.load(std::memory_order_acquire)) visit(*subscription);
    }
}

void MarkAll(std::uint64_t begin, std::uint64_t end, PushNotice kind) noexcept {
    if (liveSubscriptions.load(std::memory_order_acquire) == 0u) return;
    for (auto& slot : slots) {
        if (slot.subscription.load(std::memory_order_acquire) == nullptr) continue;
        const SlotUse use(slot);
        if (auto* subscription = slot.subscription.load(std::memory_order_acquire)) static_cast<void>(subscription->Mark(begin, end, kind));
    }
}

void TrapSink(std::uintptr_t begin, std::uintptr_t end, unsigned reason) {
    const auto kind = storingProducer != nullptr ? PushNotice::Driver : reason == GuestWriteWatch::GuestWriteTrapHost ? PushNotice::Host : PushNotice::Title;
    MarkAll(begin, end, kind);
}

void SharedSink(std::uintptr_t begin, std::uintptr_t end) {
    MarkAll(begin, end, PushNotice::Shared);
}

void StampSink(std::uint64_t address, std::uint64_t bytes, GuestMemory::WriteBumpSource source) {
    using Source = GuestMemory::WriteBumpSource;
    switch (source) {
        case Source::Pending: return;
        case Source::Cpu: PushChannel::Notify(address, address + bytes, PushNotice::Cpu); return;
        case Source::Driver: PushChannel::Notify(address, address + bytes, PushNotice::Driver); return;
        case Source::Release: PushChannel::Notify(address, address + bytes, PushNotice::Release); return;
        default: PushChannel::Notify(address, address + bytes, PushNotice::Mapping); return;
    }
}

void InstallSinks() {
    std::call_once(sinksInstalled, [] {
        GuestMemory::SetWriteNoticeListener(&StampSink);
        GuestWriteWatch::GuestWriteWatchSetWriteTrapSink_nid_postfix(&TrapSink);
#ifdef _WIN32
        GuestArena::GuestArenaSetSharedWriteNotice_nid_no_patch(&SharedSink);
#endif
    });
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

namespace {

std::uint16_t PagesOf(std::uint64_t block, std::uint64_t begin, std::uint64_t end) {
    const auto blockBegin = block * PushSubscription::BlockBytes;
    const auto from = std::max(begin, blockBegin) - blockBegin;
    const auto to = std::min(end, blockBegin + PushSubscription::BlockBytes) - blockBegin;
    if (to <= from) return 0u;
    const auto first = static_cast<std::uint32_t>(from / PushSubscription::PageBytes);
    const auto last = static_cast<std::uint32_t>((to - 1u) / PushSubscription::PageBytes);
    return static_cast<std::uint16_t>(((std::uint32_t{1} << (last + 1u)) - 1u) & ~((std::uint32_t{1} << first) - 1u));
}

}

std::uint64_t GuestPushPages::Collect(std::uint64_t address, std::size_t bytes) {
    return GuestMemory::CollectWrites(address, bytes);
}

bool GuestPushPages::Unchanged(std::uint64_t address, std::size_t bytes, std::uint64_t generation) {
    return generation != 0 && GuestMemory::UnchangedSince(address, bytes, generation);
}

std::size_t GuestPushPages::Arm(std::uint64_t address, std::size_t bytes) {
    return GuestWriteWatch::GuestWriteWatchArmWrites_nid_postfix(static_cast<std::uintptr_t>(address), bytes);
}

bool GuestPushPages::Armed(std::uint64_t address, std::size_t bytes) {
    if (GuestWriteWatch::GuestWriteWatchWritesArmed_nid_postfix(static_cast<std::uintptr_t>(address), bytes)) return true;
#ifdef _WIN32
    return GuestArena::GuestArenaSharedWritesArmed_nid_no_patch(static_cast<std::uintptr_t>(address), bytes);
#else
    return false;
#endif
}

bool GuestPushPages::Watched(std::uint64_t address, std::size_t bytes) {
    return GuestMemory::Watched(address, bytes);
}

PushSubscription::PushSubscription() : regions(new std::atomic<PushRegion*>[Regions]), dirtyRegions(new std::atomic<std::uint64_t>[Regions / 64u]) {
    for (std::size_t region = 0; region < Regions; ++region) regions[region].store(nullptr, std::memory_order_relaxed);
    for (std::size_t group = 0; group < Regions / 64u; ++group) dirtyRegions[group].store(0u, std::memory_order_relaxed);
    InstallSinks();
    slot.store(PushChannel::Subscribe(*this), std::memory_order_release);
}

PushSubscription::~PushSubscription() {
    Leave();
    for (std::size_t region = 0; region < Regions; ++region) delete regions[region].load(std::memory_order_acquire);
}

PushRegion* PushSubscription::regionAt(std::uint64_t region) const {
    return region < Regions ? regions[region].load(std::memory_order_acquire) : nullptr;
}

template <typename Visit>
void PushSubscription::forWords(std::uint64_t begin, std::uint64_t end, Visit&& visit) const {
    if (end <= begin) return;
    const auto firstBlock = begin / BlockBytes;
    const auto lastBlock = (end - 1u) / BlockBytes;
    for (auto block = firstBlock; block <= lastBlock;) {
        const auto region = block / RegionBlocks;
        const auto regionEnd = std::min(lastBlock, (region + 1u) * RegionBlocks - 1u);
        if (auto* held = regionAt(region)) {
            const auto first = block % RegionBlocks;
            const auto last = regionEnd % RegionBlocks;
            for (auto word = first / 64u; word <= last / 64u; ++word) {
                auto mask = ~std::uint64_t{0};
                if (word == first / 64u) mask &= ~std::uint64_t{0} << (first % 64u);
                if (word == last / 64u) mask &= ~std::uint64_t{0} >> (63u - last % 64u);
                if (!visit(region, *held, word, mask)) return;
            }
        }
        if (region + 1u >= Regions) return;
        block = regionEnd + 1u;
    }
}

void PushSubscription::Hold(std::uint64_t begin, std::uint64_t end) {
    if (end <= begin) return;
    if ((end - 1u) >> RegionShift >= Regions) throw std::runtime_error("AGC driver: a pushed range lies above the 128 TiB the write notices cover");
    for (auto region = begin >> RegionShift; region <= (end - 1u) >> RegionShift; ++region) {
        if (regions[region].load(std::memory_order_acquire) != nullptr) continue;
        auto* fresh = new PushRegion();
        PushRegion* expected = nullptr;
        if (!regions[region].compare_exchange_strong(expected, fresh, std::memory_order_acq_rel)) delete fresh;
    }
    forWords(begin, end, [](std::uint64_t, PushRegion& region, std::uint64_t word, std::uint64_t mask) {
        if (region.pages[word].load(std::memory_order_acquire) == nullptr) {
            auto* chunk = new std::atomic<std::uint16_t>[64]{};
            std::atomic<std::uint16_t>* expected = nullptr;
            if (!region.pages[word].compare_exchange_strong(expected, chunk, std::memory_order_acq_rel)) delete[] chunk;
        }
        region.held[word].fetch_or(mask, std::memory_order_relaxed);
        return true;
    });
}

bool PushSubscription::Held(std::uint64_t begin, std::uint64_t end) const {
    bool held = false;
    forWords(begin, end, [&](std::uint64_t, PushRegion& region, std::uint64_t word, std::uint64_t mask) {
        held = (region.held[word].load(std::memory_order_relaxed) & mask) != 0u;
        return !held;
    });
    return held;
}

PushCoverage PushSubscription::Cover(PushPages& pages, std::uint64_t begin, std::uint64_t end) const {
    if (end <= begin) return PushCoverage::None;
    const auto bytes = static_cast<std::size_t>(end - begin);
    if (pages.Armed(begin, bytes)) return PushCoverage::Trapped;
    if (pages.Watched(begin, bytes)) return PushCoverage::Swept;
    return PushCoverage::None;
}

std::size_t PushSubscription::HoldAndArm(PushPages& pages, std::uint64_t begin, std::uint64_t end, bool sweepWatched) {
    if (end <= begin) return 0;
    Hold(begin, end);
    const auto bytes = static_cast<std::size_t>(end - begin);
    if (sweepWatched && pages.Watched(begin, bytes)) return 0;
    return pages.Arm(begin, bytes);
}

void PushSubscription::AddSwept(std::uint64_t begin, std::uint64_t end) {
    if (end > begin) swept.emplace(begin, end);
}

void PushSubscription::RemoveSwept(std::uint64_t begin, std::uint64_t end) {
    for (auto [it, stop] = swept.equal_range(begin); it != stop; ++it) {
        if (it->second != end) continue;
        swept.erase(it);
        return;
    }
}

std::optional<std::vector<std::pair<std::uint64_t, std::uint64_t>>> PushSubscription::SweepDue() {
    if (swept.empty()) return std::nullopt;
    const auto bumps = GuestMemory::CollectEpochBumps();
    if (bumps == lastSweepBumps) return std::nullopt;
    lastSweepBumps = bumps;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    for (const auto& range : swept) {
        if (!ranges.empty() && range.first <= ranges.back().second) ranges.back().second = std::max(ranges.back().second, range.second);
        else ranges.push_back(range);
    }
    return ranges;
}

bool PushSubscription::Mark(std::uint64_t begin, std::uint64_t end, PushNotice kind) noexcept {
    bool marked = false;
    forWords(begin, end, [&](std::uint64_t index, PushRegion& region, std::uint64_t word, std::uint64_t mask) {
        const auto bits = region.held[word].load(std::memory_order_relaxed) & mask;
        if (bits == 0u) return true;
        if (auto* chunk = region.pages[word].load(std::memory_order_acquire)) {
            for (auto remaining = bits; remaining != 0u; remaining &= remaining - 1u) {
                const auto bit = static_cast<std::uint64_t>(std::countr_zero(remaining));
                chunk[bit].fetch_or(PagesOf(index * RegionBlocks + word * 64u + bit, begin, end), std::memory_order_acq_rel);
            }
        }
        region.dirty[word].fetch_or(bits, std::memory_order_acq_rel);
        region.summary[word / 64u].fetch_or(std::uint64_t{1} << (word % 64u), std::memory_order_acq_rel);
        region.top[word / 4096u].fetch_or(std::uint64_t{1} << ((word / 64u) % 64u), std::memory_order_acq_rel);
        dirtyRegions[index / 64u].fetch_or(std::uint64_t{1} << (index % 64u), std::memory_order_acq_rel);
        marked = true;
        return true;
    });
    if (marked) notices[static_cast<std::size_t>(kind)].fetch_add(1u, std::memory_order_relaxed);
    return marked;
}

void PushSubscription::NoteProducerWrite(std::uint64_t begin, std::uint64_t end, const void* producer, PushNotice kind) {
    if (!Held(begin, end)) return;
    notices[static_cast<std::size_t>(kind)].fetch_add(1u, std::memory_order_relaxed);
    const std::lock_guard lock(producerMutex);
    producerWrites.insert(PushProducerWrite{begin, end, producer});
}

std::vector<std::uint64_t> PushSubscription::TakeDirtyBlocks() {
    std::vector<std::uint64_t> blocks;
    for (const auto& dirty : TakeDirtyPages()) blocks.push_back(dirty.block);
    return blocks;
}

std::vector<PushDirtyPages> PushSubscription::TakeDirtyPages() {
    std::vector<PushDirtyPages> blocks;
    for (std::size_t group = 0; group < Regions / 64u; ++group) {
        for (auto marked = dirtyRegions[group].exchange(0u, std::memory_order_acq_rel); marked != 0u; marked &= marked - 1u) {
            const auto index = group * 64u + static_cast<std::size_t>(std::countr_zero(marked));
            auto* region = regionAt(index);
            if (region == nullptr) continue;
            for (std::uint64_t topWord = 0; topWord < TopWords; ++topWord) {
                for (auto tops = region->top[topWord].exchange(0u, std::memory_order_acq_rel); tops != 0u; tops &= tops - 1u) {
                    const auto summaryWord = topWord * 64u + static_cast<std::uint64_t>(std::countr_zero(tops));
                    for (auto words = region->summary[summaryWord].exchange(0u, std::memory_order_acq_rel); words != 0u; words &= words - 1u) {
                        const auto word = summaryWord * 64u + static_cast<std::uint64_t>(std::countr_zero(words));
                        auto* chunk = region->pages[word].load(std::memory_order_acquire);
                        for (auto bits = region->dirty[word].exchange(0u, std::memory_order_acq_rel); bits != 0u; bits &= bits - 1u) {
                            const auto bit = static_cast<std::uint64_t>(std::countr_zero(bits));
                            const auto pages = chunk != nullptr ? chunk[bit].exchange(0u, std::memory_order_acq_rel) : std::uint16_t{0};
                            blocks.push_back({static_cast<std::uint64_t>(index) * RegionBlocks + word * 64u + bit, pages != 0u ? pages : std::uint16_t{0xffffu}});
                        }
                    }
                }
            }
        }
    }
    return blocks;
}

std::set<PushProducerWrite> PushSubscription::TakeProducerWrites() {
    std::set<PushProducerWrite> taken;
    const std::lock_guard lock(producerMutex);
    taken.swap(producerWrites);
    return taken;
}

void PushSubscription::Discard() {
    static_cast<void>(TakeDirtyBlocks());
    static_cast<void>(TakeProducerWrites());
}

void PushSubscription::Leave() {
    PushChannel::Unsubscribe(slot.exchange(PushChannel::MaxSubscriptions, std::memory_order_acq_rel));
}

bool PushSubscription::Live() const {
    return slot.load(std::memory_order_acquire) < PushChannel::MaxSubscriptions;
}

PushSubscription::Counts PushSubscription::Notices() const {
    Counts counts{};
    for (std::size_t kind = 0; kind < counts.size(); ++kind) counts[kind] = notices[kind].load(std::memory_order_relaxed);
    return counts;
}

void PushChannel::Notify(std::uint64_t begin, std::uint64_t end, PushNotice kind, const void* producer) {
    if (end <= begin) return;
    if (kind == PushNotice::Driver && storingProducer != nullptr) producer = storingProducer;
    static const char unnamedDevice = 0;
    if (kind == PushNotice::Device && producer == nullptr) producer = &unnamedDevice;
    if ((kind == PushNotice::Device || kind == PushNotice::Driver) && producer != nullptr) {
        NoteProducerWrite(begin, end, producer, kind);
        return;
    }
    MarkAll(begin, end, kind);
}

void PushChannel::NoteProducerWrite(std::uint64_t begin, std::uint64_t end, const void* producer, PushNotice kind) {
    if (end <= begin) return;
    ForSubscriptions([&](PushSubscription& subscription) { subscription.NoteProducerWrite(begin, end, producer, kind); });
}

std::size_t PushChannel::Subscribe(PushSubscription& subscription) {
    for (std::size_t index = 0; index < MaxSubscriptions; ++index) {
        PushSubscription* expected = nullptr;
        if (slots[index].subscription.compare_exchange_strong(expected, &subscription, std::memory_order_acq_rel)) {
            liveSubscriptions.fetch_add(1u, std::memory_order_acq_rel);
            everSubscribed.store(true, std::memory_order_release);
            return index;
        }
    }
    throw std::runtime_error("AGC driver: more than " + std::to_string(MaxSubscriptions) + " push channel subscriptions are live");
}

void PushChannel::Unsubscribe(std::size_t slot) {
    if (slot >= MaxSubscriptions) return;
    if (slots[slot].subscription.exchange(nullptr, std::memory_order_acq_rel) != nullptr) liveSubscriptions.fetch_sub(1u, std::memory_order_acq_rel);
    while (slots[slot].users.load(std::memory_order_acquire) != 0u) std::this_thread::yield();
}

bool PushChannel::EverSubscribed() {
    return everSubscribed.load(std::memory_order_acquire);
}

std::size_t PushChannel::Subscriptions() {
    std::size_t live = 0;
    for (const auto& slot : slots) live += slot.subscription.load(std::memory_order_acquire) != nullptr ? 1u : 0u;
    return live;
}

PushChannel::StoreBack::StoreBack(const void* producer) : previous(storingProducer) {
    storingProducer = producer;
}

PushChannel::StoreBack::~StoreBack() {
    storingProducer = previous;
}

}
