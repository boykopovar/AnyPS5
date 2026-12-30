#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_TEXTURESERVICE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_TEXTURESERVICE_HPP

#include "prx/libSceAgcDriver/Execution/include/PushChannel.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BindlessTable.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DeviceImageKeys.hpp"
#include "BindlessImageAbi.hpp"
#include "DeviceImageTableAbi.hpp"
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <list>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ShaderRecompiler {
struct RecompileResult;
}

namespace AgcDriver::Graphics {

class Recorder;

using BindlessUse = ShaderRecompiler::BindlessImageAbi::TableUse;
using BindlessTableRegistration = ShaderRecompiler::BindlessImageAbi::TableRegistration;

class BindlessKeyRefusal : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

enum class BindlessRefusalKind : std::uint32_t { Storage, Multisample, ColorCompare, Unmapped, NoMode, Sampler, Interface, BorderTable, Other, Count };

BindlessRefusalKind ClassifyBindlessRefusal(std::string_view reason);

struct BindlessPrepared {
    DeviceImageKeys::Key key{};
    std::optional<DeviceImageValue> settled;
    std::string refusal;
    bool permanent = false;
    std::uint64_t mappingSerial = 0;
    std::uint64_t address = 0;
    std::uint64_t bytes = 0;
    std::uint64_t generation = 0;
    std::uint64_t inputAddress = 0;
    std::uint64_t inputBytes = 0;
    std::uint64_t inputGeneration = 0;
    bool armingHeld = false;
    std::shared_ptr<void> state;
};

struct BindlessResolution {
    DeviceImageValue value;
    std::shared_ptr<void> owner;
    VkImageView view = VK_NULL_HANDLE;
    VkImageLayout layout = VK_IMAGE_LAYOUT_GENERAL;
    std::shared_ptr<void> samplerOwner;
    VkSampler sampler = VK_NULL_HANDLE;
    std::uint64_t address = 0;
    std::uint64_t bytes = 0;
    std::uint64_t generation = 0;
    VkImage storageImage = VK_NULL_HANDLE;
    bool externalImage = false;
    bool perUse = false;
    bool converted = false;
    bool dcc = false;
    std::uint64_t inputAddress = 0;
    std::uint64_t inputBytes = 0;
    std::uint64_t inputGeneration = 0;
    bool armingHeld = false;
    const void* follows = nullptr;
    std::shared_ptr<void> state;
    std::uint64_t keyAddress = 0;
    std::uint64_t keyBytes = 0;
    std::uint64_t keyGeneration = 0;
    std::uint64_t lookupSerial = 0;
};

struct BindlessProducerQuery {
    const BindlessResolution* resolution = nullptr;
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    bool pending = false;
    bool refresh = false;
};

class BindlessResolver {
public:
    virtual ~BindlessResolver() = default;
    virtual BindlessPrepared Prepare(const DeviceImageKeys::Key& key) = 0;
    virtual BindlessResolution Commit(const BindlessPrepared& prepared) = 0;
    virtual bool Current(const BindlessResolution& resolution) = 0;
    virtual void ScanProducers(std::span<BindlessProducerQuery> queries) { static_cast<void>(queries); }
    virtual std::optional<std::uint64_t> ProducerSerial() { return std::nullopt; }
    virtual std::optional<std::uint64_t> LookupSerial() { return std::nullopt; }
    virtual bool Reuse(const BindlessResolution& resolution) { return Current(resolution); }
    virtual bool RefreshGeneration(BindlessPrepared& prepared) {
        static_cast<void>(prepared);
        return false;
    }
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

private:
    std::unordered_map<std::uint64_t, std::vector<const Item*>> blocks;
};

class BindlessMemory : public PushPages {
public:
    virtual bool Read(std::uint64_t address, std::span<std::uint32_t> words) = 0;
    virtual std::uint64_t Collect(std::uint64_t address, std::size_t bytes) = 0;
    virtual std::uint64_t CollectNow(std::uint64_t address, std::size_t bytes) { return Collect(address, bytes); }
    virtual bool CollectForPresent(std::uint64_t address, std::size_t bytes) { return Collect(address, bytes) != 0u; }
    virtual bool Unchanged(std::uint64_t address, std::size_t bytes, std::uint64_t generation) = 0;
    virtual std::uint64_t MappingSerial() = 0;
    virtual bool Mapped(std::uint64_t address, std::size_t bytes) = 0;
    virtual bool WritePending(std::uint64_t address, std::size_t bytes) {
        static_cast<void>(address);
        static_cast<void>(bytes);
        return true;
    }
};

class TextureService {
public:
    static constexpr std::uint64_t PageBytes = 4096u;
    static constexpr std::size_t MaxRejectionDetails = 64u;
    static constexpr std::size_t MaxRefusalReasons = 256u;

    static constexpr std::uint64_t LowFreeFloor = 2ull << 30u;
    static constexpr std::uint64_t HighFreeFloor = 3584ull << 20u;

    struct DeviceRoom {
        std::uint64_t free = 0;
        std::uint64_t budget = 0;
    };

    struct Options {
        bool lazy = false;
        bool worker = true;
        std::uint32_t commitChunk = 256u;
        std::uint64_t budgetBytes = 0;
        std::function<std::uint64_t()> budgetSource;
        std::function<DeviceRoom()> deviceRoomSource;
        std::uint64_t idleSubmits = 64u;
        std::uint64_t keepPresents = 64u;
        std::size_t maxIdleTables = 4096u;
        bool lateBinding = false;
        bool lateLines = false;
        std::uint64_t lateLinePeriodNanoseconds = 10'000'000'000ull;
    };

    struct Counts {
        std::uint64_t registered = 0;
        std::uint64_t primed = 0;
        std::uint64_t primedRecords = 0;
        std::uint64_t primedKeys = 0;
        std::uint64_t primerNanoseconds = 0;
        std::uint64_t workerPrepared = 0;
        std::uint64_t workerCommitted = 0;
        std::uint64_t created = 0;
        std::uint64_t refused = 0;
        std::array<std::uint64_t, static_cast<std::size_t>(BindlessRefusalKind::Count)> refusals{};
        std::uint64_t keptRefusals = 0;
        std::uint64_t misses = 0;
        std::uint64_t missesResolved = 0;
        std::uint64_t deferredKeys = 0;
        std::uint64_t pagesChanged = 0;
        std::uint64_t recordsRead = 0;
        std::uint64_t recordsChanged = 0;
        std::uint64_t revalidated = 0;
        std::uint64_t stale = 0;
        std::uint64_t servedChecked = 0;
        std::uint64_t deferredArmChecks = 0;
        std::uint64_t servedStale = 0;
        std::uint64_t surfaceRebuilds = 0;
        std::uint64_t refreshed = 0;
        std::uint64_t dccRefreshed = 0;
        std::uint64_t dccKept = 0;
        std::uint64_t retired = 0;
        std::uint64_t unmapped = 0;
        std::uint64_t evicted = 0;
        std::uint64_t fullEvictions = 0;
        std::uint64_t servingEvictions = 0;
        std::uint64_t onDemandTables = 0;
        std::uint64_t postponedKeys = 0;
        std::uint64_t serves = 0;
        std::uint64_t serveNanoseconds = 0;
        std::uint64_t presentWaits = 0;
        std::uint64_t presentWaitNanoseconds = 0;
        std::uint64_t queued = 0;
        std::uint64_t entries = 0;
        std::uint64_t imageSlots = 0;
        std::uint64_t samplerSlots = 0;
        std::uint64_t idleSamplerScans = 0;
        std::uint64_t pinnedBytes = 0;
        std::uint64_t budgetBytes = 0;
        std::uint64_t tables = 0;
        std::uint64_t tableHostBytes = 0;
        std::uint64_t entryHostBytes = 0;
        std::uint64_t rejections = 0;
        std::uint64_t rejectionHostBytes = 0;
        std::uint64_t revalidateNanoseconds = 0;
        std::uint64_t revalidateCollectNanoseconds = 0;
        std::uint64_t revalidateCheckNanoseconds = 0;
        std::uint64_t replacePrepareNanoseconds = 0;
        std::uint64_t replaceCommitNanoseconds = 0;
        std::uint64_t publishNanoseconds = 0;
        std::uint64_t earlyNanoseconds = 0;
        std::uint64_t earlyPrepared = 0;
        std::uint64_t earlyUsed = 0;
        std::uint64_t earlyDropped = 0;
        std::uint64_t followEntries = 0;
        std::uint64_t convertedEntries = 0;
        std::uint64_t snapshotEntries = 0;
        std::uint64_t oldEntries = 0;
        std::uint64_t oldPerUse = 0;
        std::uint64_t oldShared = 0;
        std::uint64_t oldOther = 0;
        PushSubscription::Counts notices{};
        std::uint64_t noticesDirtied = 0;
        std::uint64_t noticesFollowed = 0;
        std::uint64_t dirtyBlocks = 0;
        std::uint64_t noticesFiltered = 0;
        std::uint64_t noticesBeside = 0;
        std::uint64_t reproved = 0;
        std::uint64_t reproveNanoseconds = 0;
        std::uint64_t oldChecked = 0;
        std::uint64_t armed = 0;
        std::uint64_t armNanoseconds = 0;
        std::uint64_t maxServeNanoseconds = 0;
        std::uint64_t unwaitedPresents = 0;
        std::uint64_t composedImages = 0;
        std::uint64_t composedCopies = 0;
        std::uint64_t composingWaits = 0;
        std::uint64_t cpuWriteWaits = 0;
        std::uint64_t lateLines = 0;
        std::uint64_t keptRecent = 0;
    };

    TextureService(BindlessTable& table, std::shared_ptr<BindlessResolver> resolver, std::shared_ptr<BindlessMemory> memory, Options options);
    ~TextureService();
    TextureService(const TextureService&) = delete;
    TextureService& operator=(const TextureService&) = delete;

    static Options OptionsFromEnvironment(std::uint64_t defaultBudgetBytes);
    static std::uint64_t ReprovedTotal();
    void ReleaseNotices();
    bool Subscribed() const;
    bool LateBinding() const { return options.lateBinding; }

    BindlessTable& Table() { return table; }
    const BindlessTable& Table() const { return table; }
    std::uint64_t Register(const BindlessTableRegistration& registration);
    void StopWorker();
    void StopAndJoinWorker();
    bool WorkerRunning() const;
    bool Primed(std::uint64_t id) const;
    std::vector<BindlessTableRegistration> Registrations() const;
    bool WaitPrimed(std::uint64_t id, std::uint32_t milliseconds);
    void Serve(std::span<const std::uint64_t> ids, Recorder& recorder);
    void Publish(Recorder& recorder);
    std::uint64_t PresentSerial(Recorder& recorder);
    void AfterPresentWait(Recorder& recorder, std::uint64_t waitedNanoseconds);
    void PrepareRevalidation();
    void Revalidate(Recorder& recorder);
    std::optional<DeviceImageValue> Find(const DeviceImageKeys::Key& key) const;
    std::shared_ptr<void> Owner(const DeviceImageKeys::Key& key) const;
    bool AppendStorageImages(std::vector<std::pair<VkImage, bool>>& out) const;
    VkImageView ImageSlotView(std::uint32_t slot) const;
    std::optional<std::string> Rejection(std::uint32_t fault) const;
    Counts Totals() const;
    std::string TakeFrameLine(std::uint64_t oldPathNanoseconds);
    std::optional<std::string> TakeLateBindingLine(std::uint64_t nowNanoseconds);
    void NotePresent(Recorder& recorder);

private:
    enum class TableState { Queued, Reading, Prepared, Done };
    enum class InstallPhase { Tables, Misses, Samplers };
    struct SamplerVariants {
        std::set<std::pair<std::uint64_t, std::uint32_t>> values;
        bool imagesResident = true;
    };
    struct Tracked {
        std::uint64_t id = 0;
        BindlessTableRegistration registration;
        TableState state = TableState::Queued;
        std::uint64_t readTicket = 0u;
        std::uint64_t readMapping = 0u;
        std::vector<std::uint32_t> words;
        std::vector<std::uint64_t> pageGenerations;
        std::uint64_t oldest = 0;
        std::uint64_t firstPage = 0;
        std::uint64_t span = 0;
        std::vector<BindlessPrepared> pending;
        std::uint64_t lastUsed = 0;
        std::uint64_t primedSerial = 0;
        std::uint64_t evictionEpoch = 0;
        std::uint64_t surfaceEpoch = ~std::uint64_t{0};
        std::vector<DeviceImageKeys::Key> surfaceKeys;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> surfaces;
        std::uint64_t registeredAt = 0;
        std::uint64_t primerNanoseconds = 0;
        bool unmapped = false;
        bool onDemand = false;
        std::vector<DeviceImageKeys::Key> perUse;
        std::uint64_t perUseEpoch = ~std::uint64_t{0};
        std::vector<BindlessUse> keyUses;
        std::uint64_t samplerEpoch = ~std::uint64_t{0};
        SamplerVariants variants;
        std::uint64_t variantEpoch = ~std::uint64_t{0};
    };
    enum class Binding : std::uint8_t { Old, Follows, Snapshot, Converted };
    struct TableReadJob {
        std::uint64_t id;
        std::uint64_t ticket;
        std::uint64_t span;
        std::uint64_t firstPage;
        BindlessTableRegistration registration;
        bool onDemand = false;
    };
    struct Entry {
        DeviceImageValue value;
        BindlessResolution resolution;
        std::uint64_t lastUsed = 0;
        std::uint64_t createdFrame = 0;
        Binding binding = Binding::Old;
        bool dirty = false;
        bool retryProducer = false;
        bool producerPending = false;
        bool producerRefresh = false;
        bool HasSurface() const { return (resolution.owner != nullptr || retryProducer) && resolution.bytes != 0u; }
    };
    struct SlotRef {
        std::uint32_t slot = 0;
        std::uint32_t references = 0;
    };
    struct OwnerRef {
        std::uint64_t bytes = 0;
        std::uint32_t references = 0;
    };
    struct KeyHash {
        std::size_t operator()(const DeviceImageKeys::Key& key) const noexcept;
    };
    using Lock = std::unique_lock<std::mutex>;

    void workerLoop();
    TableReadJob beginRead(Tracked& tracked);
    bool readTable(TableReadJob& job);
    bool failRead(const TableReadJob& job);
    std::vector<DeviceImageKeys::Key> recordKeys(const Tracked& table, std::uint32_t record) const;
    BindlessPrepared prepare(const DeviceImageKeys::Key& key);
    void prepareServedTable(Tracked& table, Lock& lock);
    void commitTable(Tracked& table, Recorder& recorder, Lock& lock, std::size_t limit);
    void commitPrepared(std::vector<BindlessPrepared>& prepared, Recorder& recorder, Lock& lock, bool missed = false, const Tracked* primed = nullptr);
    bool serveLargestOnDemand(const char* reason);
    void install(const DeviceImageKeys::Key& key, BindlessResolution resolution, Recorder& recorder, Lock& lock);
    void place(const DeviceImageKeys::Key& key, BindlessResolution resolution, Recorder& recorder, Lock& lock, std::uint64_t lastUsed);
    BindlessResolution take(const DeviceImageKeys::Key& key);
    void replace(const DeviceImageKeys::Key& key, Recorder& recorder, Lock& lock, const BindlessPrepared* early = nullptr, bool producerPending = false, bool retrySampler = true);
    void scanProducers(std::span<const DeviceImageKeys::Key> keys);
    bool pendingNow(const DeviceImageKeys::Key& key, bool pending);
    BindlessResolution settle(const BindlessPrepared& prepared);
    std::uint32_t refuse(const DeviceImageKeys::Key& key, const std::string& reason, bool permanent);
    std::uint32_t acquireImage(VkImageView view, VkImageLayout layout, Recorder& recorder, Lock& lock);
    std::uint32_t acquireSampler(VkSampler sampler, Recorder& recorder, Lock& lock);
    void reclaimSlots(DescriptorHeap::Array array, Recorder& recorder, Lock& lock);
    bool evictSlots(DescriptorHeap::Array array, Recorder& recorder, Lock& lock);
    std::uint64_t idleSerial(const Recorder& recorder) const;
    std::array<std::uint64_t, 3> idleStamp(std::uint64_t idleBefore) const { return {idleEpoch, evictionEpoch, idleBefore}; }
    bool freshImageSlot(VkImageView view) const;
    bool freshSamplerSlot(VkSampler sampler) const;
    void releaseResolution(const BindlessResolution& resolution, Recorder& recorder, bool imageFresh = false, bool samplerFresh = false);
    static void discard(const BindlessResolution& resolution, Recorder& recorder);
    void insertValue(const DeviceImageKeys::Key& key, const DeviceImageValue& value, Recorder& recorder);
    bool evictIdle(Recorder& recorder, std::size_t wanted, std::uint64_t idleBefore, std::uint64_t targetBytes, bool keepRecent, std::optional<DescriptorHeap::Array> slots = std::nullopt, bool plainlyIdle = false, std::uint64_t floorBytes = 0);
    bool evictUnserved(Recorder& recorder, std::size_t wanted);
    bool evictSamplers(Recorder& recorder, std::size_t wanted);
    std::size_t keysToInstall() const;
    void enterPhase(InstallPhase next);
    void deferReplacement(const DeviceImageKeys::Key& key, Recorder& recorder);
    std::uint64_t currentBudget();
    void redecode(Tracked& table, Lock& lock);
    void reverify(Tracked& table, Recorder& recorder, Lock& lock);
    void completeSamplers(Tracked& table, Recorder& recorder, Lock& lock, bool afterMisses);
    bool addVariant(SamplerVariants& variants, const DeviceImageKeys::Key& key) const;
    SamplerVariants scanVariants(const Tracked& table) const;
    static std::set<DeviceImageKeys::Key> samplerKeys(const Tracked& table, const SamplerVariants& variants);
    void revalidateServed(Tracked& table, Recorder& recorder, Lock& lock);
    void resolveMisses(Recorder& recorder, Lock& lock);
    void commitMisses(Recorder& recorder, Lock& lock, bool background);
    std::vector<DeviceImageKeys::Key> unresolved(std::span<const DeviceImageMiss> misses);
    bool stageMissedSamplers(Lock& lock);
    void stageMisses(Lock& lock);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> collectPerUse(const std::set<DeviceImageKeys::Key>& keys, Lock& lock);
    bool keepsPerUse(const BindlessResolution& resolution, std::span<const std::pair<std::uint64_t, std::uint64_t>> untracked);
    void refreshPerUse(std::span<const std::uint64_t> served, Recorder& recorder, Lock& lock);
    void checkMapping(Recorder& recorder);
    void checkRefusalMapping(Recorder& recorder);
    void commitEviction(std::set<DeviceImageKeys::Key>& staged, Recorder& recorder);
    void retireNow(Recorder& recorder);
    std::size_t queueDepth() const;
    Binding classify(const BindlessResolution& resolution);
    bool armFor(std::uint64_t address, std::uint64_t bytes);
    bool armFor(const BindlessPrepared& prepared);
    void index(const DeviceImageKeys::Key& key, const Entry& entry);
    void unindex(const DeviceImageKeys::Key& key, const Entry& entry);
    void countBinding(const Entry& entry, bool add);
    void rebind(const DeviceImageKeys::Key& key, Entry& entry);
    void noteDeferredArm(const DeviceImageKeys::Key& key, const Entry& entry);
    void retryDeferredArms();
    void drainNotices();
    void applyNotice(std::uint64_t begin, std::uint64_t end, PushNotice kind, const void* image);
    PushSubscription::Counts noticeCounts() const;
    void reproveDirty(Recorder& recorder, Lock& lock);
    void withholdPending(Recorder& recorder, Lock& lock);
    void hostBytes(Counts& counts) const;
    void pinOwner(const BindlessResolution& resolution, std::map<const void*, OwnerRef>& stagedOwners, std::map<VkImage, std::uint32_t>& stagedStorage);

    BindlessTable& table;
    std::shared_ptr<BindlessResolver> resolver;
    std::shared_ptr<BindlessMemory> memory;
    Options options;
    mutable std::mutex mutex;
    std::condition_variable changed;
    std::map<std::uint64_t, Tracked> tables;
    std::size_t preparedTables = 0;
    std::map<BindlessTableRegistration, std::uint64_t> ids;
    std::deque<std::uint64_t> queue;
    std::vector<DeviceImageMiss> unpreparedMisses;
    std::list<std::vector<BindlessPrepared>> missBatches;
    std::set<std::pair<DeviceImageKeys::Key, std::array<std::uint32_t, ShaderRecompiler::DeviceImageTableAbi::SamplerWords>>> missedSamplers;
    std::set<DeviceImageKeys::Key> missPendingKeys;
    std::unordered_map<DeviceImageKeys::Key, Entry, KeyHash> entries;
    std::unordered_set<DeviceImageKeys::Key, KeyHash> missedKeys;
    std::map<VkImageView, SlotRef> imageSlots;
    std::map<VkSampler, SlotRef> samplerSlots;
    std::map<const void*, OwnerRef> owners;
    std::map<VkImage, std::uint32_t> storageImages;
    std::size_t externalImages = 0;
    std::set<DeviceImageKeys::Key> retiring;
    std::vector<std::uint64_t> serving;
    InstallPhase phase = InstallPhase::Tables;
    std::span<const BindlessPrepared> installing;
    std::set<DeviceImageKeys::Key> perUseKeys;
    std::set<DeviceImageKeys::Key> permanentRefusals;
    std::map<std::string, std::uint32_t> refusalReasons;
    std::vector<std::string> rejections;
    std::map<DeviceImageKeys::Key, std::uint32_t> rejectionIndex;
    std::uint64_t nextId = 1;
    std::uint64_t evictionEpoch = 0;
    std::uint64_t victimEpoch = 0;
    std::uint64_t idleEpoch = 0;
    std::array<std::optional<std::array<std::uint64_t, 3>>, 2> noIdleSampler;
    std::optional<std::array<std::uint64_t, 3>> samplersBlocked;
    bool backgroundMisses = false;
    std::optional<std::array<std::uint64_t, 4>> noVictim;
    std::uint64_t perUseEpoch = 0;
    std::uint64_t samplerEpoch = 0;
    std::uint64_t mappingSerial = 0;
    std::uint64_t refusalMappingSerial = 0;
    std::uint64_t surfaceEpoch = 0;
    std::uint64_t pinnedBytes = 0;
    std::uint64_t budgetBytes = 0;
    std::uint64_t fallbackBytes = 0;
    bool roomShort = false;
    std::uint64_t roomShortStarts = 0;
    std::uint64_t failedAllocationEvictions = 0;
    std::uint64_t dropScanIdle = 0;
    std::uint64_t dropScanFrame = 0;
    std::uint64_t dropScanBytes = 0;
    std::uint64_t lastRings = 0;
    std::uint64_t lastDropped = 0;
    std::uint64_t lastRecords = 0;
    std::uint64_t lastSeenClears = 0;
    std::uint64_t frame = 0;
    std::uint64_t seenSerial = 0;
    std::uint64_t serveSerial = 0;
    Counts totals;
    Counts reported;
    std::uint64_t reportedOldPath = 0;
    std::unordered_map<DeviceImageKeys::Key, BindlessPrepared, KeyHash> early;
    std::uint64_t earlyMapping = 0;
    bool stopping = false;
    bool takingMisses = false;
    std::unique_ptr<PushSubscription> notices;
    PushBlockIndex<DeviceImageKeys::Key> byBlock;
    std::vector<DeviceImageKeys::Key> dirtyKeys;
    std::set<DeviceImageKeys::Key> deferredArms;
    std::optional<std::uint64_t> deferredArmsRetriedAt;
    std::vector<DeviceImageKeys::Key> unscannedKeys;
    std::uint64_t lateLineAt = 0;
    Counts lateReported;
    std::uint64_t lateMissesReported = 0;
    std::thread worker;
};

std::vector<std::pair<std::uint64_t, std::uint64_t>> BindlessReadableRanges(const ShaderRecompiler::RecompileResult& program);
void PrimeBindlessTables(const Context& context, std::span<const BindlessTableRegistration> tables);
void ServeBindlessTables(const Context& context, Recorder& recorder, std::span<const BindlessTableRegistration> tables);
std::uint64_t BindlessOldPathNanoseconds();
void AddBindlessOldPathNanoseconds(std::uint64_t nanoseconds);
bool BindlessStatsRequested();

}

#endif
