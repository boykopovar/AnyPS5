#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PUSHCHANNEL_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PUSHCHANNEL_HPP

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <unordered_map>
#include <utility>
#include <vector>

namespace AgcDriver {

enum class PushNotice : std::uint32_t { Title, Host, Cpu, Driver, Device, Release, Mapping, Shared, Count };

class PushPages {
public:
    virtual ~PushPages() = default;
    virtual std::uint64_t Collect(std::uint64_t address, std::size_t bytes) = 0;
    virtual bool Unchanged(std::uint64_t address, std::size_t bytes, std::uint64_t generation) = 0;
    virtual std::size_t Arm(std::uint64_t address, std::size_t bytes) {
        static_cast<void>(address);
        static_cast<void>(bytes);
        return 0;
    }
    virtual bool Armed(std::uint64_t address, std::size_t bytes) {
        static_cast<void>(address);
        static_cast<void>(bytes);
        return false;
    }
    virtual bool Watched(std::uint64_t address, std::size_t bytes) {
        static_cast<void>(address);
        static_cast<void>(bytes);
        return false;
    }
};

class GuestPushPages : public PushPages {
public:
    std::uint64_t Collect(std::uint64_t address, std::size_t bytes) override;
    bool Unchanged(std::uint64_t address, std::size_t bytes, std::uint64_t generation) override;
    std::size_t Arm(std::uint64_t address, std::size_t bytes) override;
    bool Armed(std::uint64_t address, std::size_t bytes) override;
    bool Watched(std::uint64_t address, std::size_t bytes) override;
};

enum class PushCoverage : std::uint8_t { None, Trapped, Swept };

struct PushProducerWrite {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    const void* producer = nullptr;
    auto operator<=>(const PushProducerWrite&) const = default;
};

struct PushRegion;

struct PushDirtyPages {
    std::uint64_t block;
    std::uint16_t pages;
};

class PushSubscription {
public:
    static constexpr std::uint64_t BlockBytes = 65536u;
    static constexpr std::uint64_t PageBytes = 4096u;
    using Counts = std::array<std::uint64_t, static_cast<std::size_t>(PushNotice::Count)>;

    PushSubscription();
    ~PushSubscription();
    PushSubscription(const PushSubscription&) = delete;
    PushSubscription& operator=(const PushSubscription&) = delete;

    void Hold(std::uint64_t begin, std::uint64_t end);
    bool Held(std::uint64_t begin, std::uint64_t end) const;
    PushCoverage Cover(PushPages& pages, std::uint64_t begin, std::uint64_t end) const;
    std::size_t HoldAndArm(PushPages& pages, std::uint64_t begin, std::uint64_t end, bool sweepWatched);
    void AddSwept(std::uint64_t begin, std::uint64_t end);
    void RemoveSwept(std::uint64_t begin, std::uint64_t end);
    std::optional<std::vector<std::pair<std::uint64_t, std::uint64_t>>> SweepDue();
    std::vector<std::uint64_t> TakeDirtyBlocks();
    std::vector<PushDirtyPages> TakeDirtyPages();
    std::set<PushProducerWrite> TakeProducerWrites();
    void Discard();
    Counts Notices() const;
    void Leave();
    bool Live() const;

    bool Mark(std::uint64_t begin, std::uint64_t end, PushNotice kind) noexcept;
    void NoteProducerWrite(std::uint64_t begin, std::uint64_t end, const void* producer, PushNotice kind);

private:
    PushRegion* regionAt(std::uint64_t region) const;
    template <typename Visit>
    void forWords(std::uint64_t begin, std::uint64_t end, Visit&& visit) const;

    std::unique_ptr<std::atomic<PushRegion*>[]> regions;
    std::unique_ptr<std::atomic<std::uint64_t>[]> dirtyRegions;
    std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(PushNotice::Count)> notices{};
    std::mutex producerMutex;
    std::set<PushProducerWrite> producerWrites;
    std::multimap<std::uint64_t, std::uint64_t> swept;
    std::uint64_t lastSweepBumps = ~std::uint64_t{0};
    std::atomic<std::size_t> slot{0};
};

class PushChannel {
public:
    static constexpr std::size_t MaxSubscriptions = 8u;

    static void Notify(std::uint64_t begin, std::uint64_t end, PushNotice kind, const void* producer = nullptr);
    static void NoteProducerWrite(std::uint64_t begin, std::uint64_t end, const void* producer, PushNotice kind = PushNotice::Device);
    static std::size_t Subscribe(PushSubscription& subscription);
    static void Unsubscribe(std::size_t slot);
    static bool EverSubscribed();
    static std::size_t Subscriptions();

    class StoreBack {
    public:
        explicit StoreBack(const void* producer);
        ~StoreBack();
        StoreBack(const StoreBack&) = delete;
        StoreBack& operator=(const StoreBack&) = delete;

    private:
        const void* previous;
    };
};

template <typename Item>
class PushBlockIndex {
public:
    void Add(std::uint64_t begin, std::uint64_t end, const Item* item) {
        if (end <= begin) return;
        for (auto block = begin / PushSubscription::BlockBytes; block <= (end - 1u) / PushSubscription::BlockBytes; ++block) blocks[block].push_back(item);
    }

    void Remove(std::uint64_t begin, std::uint64_t end, const Item* item) {
        if (end <= begin) return;
        for (auto block = begin / PushSubscription::BlockBytes; block <= (end - 1u) / PushSubscription::BlockBytes; ++block) {
            const auto found = blocks.find(block);
            if (found == blocks.end()) continue;
            std::erase(found->second, item);
            if (found->second.empty()) blocks.erase(found);
        }
    }

    template <typename Visit>
    void ForBlock(std::uint64_t block, Visit&& visit) const {
        const auto found = blocks.find(block);
        if (found == blocks.end()) return;
        for (const auto* item : found->second) visit(*item);
    }

    template <typename Visit>
    void ForRange(std::uint64_t begin, std::uint64_t end, Visit&& visit) const {
        if (end <= begin) return;
        const auto first = begin / PushSubscription::BlockBytes;
        const auto last = (end - 1u) / PushSubscription::BlockBytes;
        if (last - first >= blocks.size()) {
            for (const auto& [block, items] : blocks) {
                if (block < first || block > last) continue;
                for (const auto* item : items) visit(*item);
            }
            return;
        }
        for (auto block = first; block <= last; ++block) ForBlock(block, visit);
    }

    std::size_t Blocks() const {
        return blocks.size();
    }

    std::size_t Bytes() const {
        std::size_t bytes = blocks.size() * (sizeof(std::uint64_t) + sizeof(std::vector<const Item*>));
        for (const auto& [block, items] : blocks) bytes += items.capacity() * sizeof(const Item*);
        return bytes;
    }

private:
    std::unordered_map<std::uint64_t, std::vector<const Item*>> blocks;
};

}

#endif
