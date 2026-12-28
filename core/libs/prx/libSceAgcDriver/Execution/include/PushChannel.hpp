#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PUSHCHANNEL_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PUSHCHANNEL_HPP

#include <array>
#include <atomic>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <set>
#include <vector>

namespace AgcDriver {

enum class PushNotice : std::uint32_t { Store, Cpu, Driver, Device, Release, Mapping, Count };

class PushPages {
public:
    virtual ~PushPages() = default;
    virtual bool Arm(std::uint64_t address, std::size_t bytes) = 0;
    virtual bool Armed(std::uint64_t address, std::size_t bytes) = 0;
    virtual bool ArmingHeld(std::uint64_t, std::size_t) { return false; }
    virtual bool ArmingPostponed(std::uint64_t, std::size_t) { return false; }
    virtual std::uint64_t ArmingReleases() { return 0; }
};

class GuestPushPages : public PushPages {
public:
    bool Arm(std::uint64_t address, std::size_t bytes) override;
    bool Armed(std::uint64_t address, std::size_t bytes) override;
    bool ArmingHeld(std::uint64_t address, std::size_t bytes) override;
    bool ArmingPostponed(std::uint64_t address, std::size_t bytes) override;
    std::uint64_t ArmingReleases() override;
};

enum class PushCoverage : std::uint8_t { None, Trapped };

struct PushProducerWrite {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    const void* producer = nullptr;
    auto operator<=>(const PushProducerWrite&) const = default;
};

struct PushRegion;

struct PushDirtyPages {
    std::uint64_t block = 0;
    std::uint16_t pages = 0;
    bool operator==(const PushDirtyPages&) const = default;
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
    bool HoldAndArm(PushPages& pages, std::uint64_t begin, std::uint64_t end);
    PushCoverage Cover(PushPages& pages, std::uint64_t begin, std::uint64_t end) const;
    std::vector<PushDirtyPages> TakeDirtyPages();
    std::set<PushProducerWrite> TakeProducerWrites();
    Counts Notices() const;
    void Leave();
    bool Live() const;

    void Mark(std::uint64_t begin, std::uint64_t end, PushNotice kind) noexcept;
    void NoteProducerWrite(std::uint64_t begin, std::uint64_t end, const void* producer, PushNotice kind);

private:
    template <typename Visit>
    void forWords(std::uint64_t begin, std::uint64_t end, Visit&& visit) const;

    std::unique_ptr<std::atomic<PushRegion*>[]> regions;
    std::unique_ptr<std::atomic<std::uint64_t>[]> dirtyRegions;
    std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(PushNotice::Count)> notices{};
    std::mutex producerMutex;
    std::set<PushProducerWrite> producerWrites;
    std::atomic<std::size_t> slot{0};
};

class PushChannel {
public:
    static constexpr std::size_t MaxSubscriptions = 8u;

    static bool Live() noexcept;
    static std::uint32_t Subscriptions() noexcept;
    static void Notify(std::uint64_t begin, std::uint64_t end, PushNotice kind) noexcept;
    static void NoteProducerWrite(std::uint64_t begin, std::uint64_t end, const void* producer, PushNotice kind = PushNotice::Device);
    static std::size_t Subscribe(PushSubscription& subscription);
    static void Unsubscribe(std::size_t slot);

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

}

#endif
