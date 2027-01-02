#include "prx/libSceAgcDriver/Graphics/include/MemoryAccounting.hpp"
#include "prx/libSceAgcDriver/Graphics/include/EpochProofCounters.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileSettings.hpp"
#include "prx/libSceAgcDriver/Execution/include/ResultWarnings.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MapImportGate.hpp"
#include "prx/libSceAgcDriver/Graphics/include/AdaptiveStaging.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "ThreadOwned.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SnapshotCopies.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BdaResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ParallelCompare.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ReadbackRings.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ResidentMirror.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ReferenceStorage.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/CaptureTrace.hpp"
#include "prx/libSceAgcDriver/Graphics/include/QueueSubmitter.hpp"
#include "prx/libSceAgcDriver/Execution/include/SubmissionSnapshots.hpp"
#include "prx/libc/include/CpuTopology.hpp"
#include "prx/libc/include/HostThread.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libc/include/general/AtomicSharedPtr.hpp"
#include "prx/libkernel/include/Api.hpp"
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#ifdef __APPLE__
struct udmabuf_create {
    std::uint32_t memfd;
    std::uint32_t flags;
    std::uint64_t offset;
    std::uint64_t size;
};
struct udmabuf_create_item {
    std::uint32_t memfd;
    std::uint32_t pad;
    std::uint64_t offset;
    std::uint64_t size;
};
struct udmabuf_create_list {
    std::uint32_t flags;
    std::uint32_t count;
    udmabuf_create_item list[];
};
constexpr std::uint32_t UDMABUF_FLAGS_CLOEXEC = 0x01;
constexpr unsigned long UDMABUF_CREATE = 0;
constexpr unsigned long UDMABUF_CREATE_LIST = 0;
#include <mach/mach.h>
#include <mach/mach_vm.h>
#else
#include <linux/fs.h>
#include <linux/udmabuf.h>
#endif
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#include <array>
#include <vector>
#include <span>
#include <atomic>
#include <tuple>
#include <utility>
#include <functional>
#include <bit>
#include <condition_variable>
#include <deque>
#include <iterator>
#include <list>
#include <map>
#include <mutex>
#include <new>
#include <optional>
#include <set>
#include <unordered_set>
#include <thread>
#include <stop_token>
#include <cerrno>
#include <cstdlib>
#include <cstdio>
#include <chrono>
#include <algorithm>
#include <numeric>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace AgcDriver::Graphics {

std::uint64_t GuestAliasSerial() {
#ifdef _WIN32
    return GuestArena::GuestArenaAliasSerial_nid_no_patch();
#else
    return GuestWriteWatch::GuestWriteWatchAliasSerial_nid_postfix();
#endif
}

namespace {

using GuestViews = std::vector<std::pair<std::uint64_t, std::uint64_t>>;

enum class ViewListing : std::uint8_t { Listed, Unwatched, Refused, Capped };

struct GuestTopology {
    ViewListing listing = ViewListing::Refused;
    std::uint64_t stamp = 0;
    GuestViews views;
    std::uint64_t serial = 0;

    bool operator==(const GuestTopology& other) const {
        return listing == other.listing && stamp == other.stamp && views == other.views;
    }
};

GuestTopology guestTopology(std::uint64_t begin, std::uint64_t end);

bool singleGuestView(const GuestTopology& topology, std::uint64_t begin, std::uint64_t end) {
    if (topology.listing == ViewListing::Unwatched) return true;
    return topology.listing == ViewListing::Listed && topology.views.size() == 1 && topology.views.front() == std::pair{begin, end};
}

}

GuestViews GuestViewsOf(std::uint64_t address, std::size_t bytes) {
    auto topology = guestTopology(address, address + bytes);
    if (topology.listing != ViewListing::Listed) return {{address, address + bytes}};
    return std::move(topology.views);
}

void FlushGpuWritesAtEveryView(std::uint64_t address, std::size_t bytes) {
    for (const auto& [begin, end] : GuestViewsOf(address, bytes)) GuestMemory::FlushGpuWrites(begin, static_cast<std::size_t>(end - begin));
}

// Image mirrors. The main guest image (the PE at 0x7ff6b...) is MEM_IMAGE memory, which
// VK_EXT_external_memory_host refuses, and address-based shaders map every registered range, so each
// of their builds copied the whole image (~55 MiB: ~40 MiB of read-only sections snapshotted and copied
// again, ~15 MiB of writable ones copied twice). Instead one host-cached device buffer per registered
// image range persists here. Read-only ranges are filled once: their pages change only through an
// mprotect, which replaces the registered Range object, and a mirror whose Range is gone is rebuilt.
// Writable ranges keep a shadow of the guest bytes and copy the 64 KiB blocks that differ on each use.
// A mirror never holds the Range shared_ptr: a pinned range makes the guest's mprotect spin and fail.
struct ImageMirror {
    std::uint64_t base = 0;
    std::uint64_t bytes = 0;
    bool writable = false;
    bool heap = false;
    bool joinedHeap = false;
    bool sparse = false;
    std::uint64_t reserved = 0;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> committed;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> spans;
    std::vector<std::uint64_t> generations;
    std::vector<std::uint8_t> imagePublished;
    std::weak_ptr<const GuestAllocations::Range> range;
    std::shared_ptr<Buffer> buffer;
    std::shared_ptr<ResidentBuffer> resident;
    std::uint64_t accounted = 0;
    bool listed = false;
    // Writable ranges only: the guest bytes the mirror holds, compared on refresh and at write-back.
    std::vector<std::byte> shadow;
    // Identity for the life of this mirror (see ImageMirrorSerial); the top bit keeps mirror serials
    // apart from host import serials.
    std::uint64_t serial = 0;
    std::atomic<std::uint64_t> watchedSerial{0};
    std::uint64_t lastDispatch = 0;
    std::atomic<std::uint64_t> refills{0};
    std::uint64_t refillsTried = 0;
};

// The address space. An address-based build maps every readable registered range; building that
// list per build (the lease's ~1200 shared_ptrs, an import lookup per range, the sort and merge, the
// upload loop, the BDA table) repeated the same result while the registry stood still. One space is
// cached per device and taken by every build made while it is current: a pure function of the
// registry generation read BEFORE its lease was acquired (a mutation bumps the generation before it
// releases the registry, so an unchanged generation means the lease is the one a build would
// acquire now), the import registry's epoch (bumped by every retire, so the `direct` pointers of
// its regions stand) and the device. `base` holds the ranges served in place (imports, mirrors),
// sorted and free of per-build state; the ranges copied per build are `copied`, re-added to each
// build's own regions, as are the V#s and snapshots outside the space. The space's lease pins its
// ranges while any build, batch or the cache holds it; the registry's pin waiter (WaitForLeases)
// drops the cache's reference first, lock-free, so a guest free of a range held only by the cache
// costs no GPU wait. APS5_NO_ADDRESS_SPACE_CACHE=1 restores the per-build path.
struct GuestBufferMemory::AddressSpace {
    std::uint64_t generation = 0;
    std::uint64_t importsEpoch = 0;
    VkDevice device = VK_NULL_HANDLE;
    // Identity for the life of this space (see CachedAddressTable).
    std::uint64_t serial = 0;
    GuestAllocations::Lease lease;
    std::vector<Region> base;
    struct HeapRun {
        std::uint64_t begin;
        std::uint64_t bytes;
        std::size_t first;
        std::size_t last;
    };
    bool mirrored = false;
    std::vector<ImageMirror*> mirrors;
    std::vector<std::size_t> writableMirrors;
    std::vector<ImageMirror*> heapMirrors;
    std::vector<HeapRun> heapRuns;
    std::vector<ImageMirror*> sparseMirrors;
    std::unique_ptr<std::atomic<std::uint64_t>[]> verified;
    mutable std::atomic<std::uint64_t> refreshedEpoch{0};
    mutable std::atomic<std::uint64_t> refreshedProof{0};
    std::vector<CopiedRange> copied;
    // The BDA table entries of `base`, in its order.
    std::vector<ShaderRecompiler::BdaAbi::Range> ranges;
    std::shared_ptr<const std::vector<std::pair<std::uint64_t, std::uint64_t>>> directReads;
    mutable AgcDriver::Mutex tableMutex;
    struct Table {
        std::uint64_t serial;
        std::shared_ptr<const std::vector<ShaderRecompiler::BdaAbi::Range>> ranges;
        std::list<const std::vector<std::uint64_t>*>::iterator recent;
    };
    mutable std::map<std::vector<std::uint64_t>, Table> tables;
    mutable std::list<const std::vector<std::uint64_t>*> tableRecency;
};

std::atomic<std::uint64_t> testHeapMirrorBudget{0};

void SetHeapMirrorBudget(std::uint64_t bytes) {
    testHeapMirrorBudget.store(bytes, std::memory_order_release);
}

std::uint64_t HeapMirrorSlabBudget() {
    static const std::uint64_t bytes = [] {
        const char* value = std::getenv("APS5_HEAP_MIRROR_MIB");
        return (value ? std::strtoull(value, nullptr, 10) : 24576ull) << 20u;
    }();
    const auto test = testHeapMirrorBudget.load(std::memory_order_acquire);
    return test != 0 ? test : bytes;
}

bool unlessZero(const char* text) {
    return text == nullptr || *text != '0';
}

std::atomic<bool> heapMirrorRetry{unlessZero(std::getenv("APS5_HEAP_MIRROR_RETRY"))};

void SetHeapMirrorRetry(bool enabled) {
    heapMirrorRetry.store(enabled, std::memory_order_relaxed);
}

std::atomic<bool> importRetireCredit{unlessZero(std::getenv("APS5_IMPORT_RETIRE_CREDIT"))};

void SetImportRetireCredit(bool enabled) {
    importRetireCredit.store(enabled, std::memory_order_relaxed);
}

namespace {
void clearCarriedShadows(VkDevice device);

void landResidentForRetire(VkDevice device, VkBuffer buffer, const std::function<bool(std::uint64_t, std::uint64_t)>& registered);
bool residentOwedOn(VkDevice device, VkBuffer buffer);
bool residentUse(const Context& context, std::uint64_t begin, std::uint64_t end, bool count);
bool residentHolds(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer);
void residentRefuse(std::uint64_t begin, std::uint64_t end);
std::vector<ShadowBdaOverlay> residentBdaOverlays(const Context& context, std::uint64_t begin, std::uint64_t end, std::span<const std::pair<std::uint64_t, std::uint64_t>> written, std::vector<std::pair<std::uint64_t, std::uint64_t>>& keys);

class ResidentAliasFence {
public:
    ResidentAliasFence(std::uint64_t base, std::uint64_t bytes);
    ~ResidentAliasFence();
    ResidentAliasFence(const ResidentAliasFence&) = delete;
    ResidentAliasFence& operator=(const ResidentAliasFence&) = delete;
    bool Held() const { return held; }

private:
    std::pair<std::uint64_t, std::uint64_t> span{};
    bool registered = false;
    bool held = true;
};

struct RefreshBlock;
static thread_local GuestBufferMemory* buildingBufferMemory = nullptr;
static thread_local std::vector<RefreshBlock>* buildingBlocks = nullptr;
static thread_local std::vector<MirrorPublishEntry>* publishing = nullptr;

std::atomic<std::uint64_t> importSetGeneration{1};

struct RetiredImport;

std::atomic<std::uint64_t> retiredPinnedBytes{0};
std::atomic<std::uint64_t> retiredLabelBytes{0};
std::atomic<bool> retiredPinnedReleased{false};
constexpr std::uint64_t HeapRetryBuilds = 64;

bool importUseTraced() {
    static const bool traced = std::getenv("APS5_TRACE_HOST_MEMORY") != nullptr;
    return traced;
}

struct SpaceOutline {
    struct Direct {
        std::uint64_t begin;
        std::uint64_t end;
        bool writable;
    };
    std::uint64_t generation = 0;
    VkDevice device = VK_NULL_HANDLE;
    std::uint64_t window = 0;
    std::vector<Direct> direct;
};

struct AddressSpaceCache {
    AtomicSharedPtr<const GuestBufferMemory::AddressSpace> current;
    AtomicSharedPtr<const SpaceOutline> outline;
    std::atomic<std::uint64_t> serials{0};
    // Set by the waiter's drop, cleared by the next publish: the rebuild's reason.
    std::atomic<bool> droppedByWaiter{false};
    std::atomic<std::uint64_t> hits{0};
    std::atomic<std::uint64_t> rebuiltFirst{0};
    std::atomic<std::uint64_t> rebuiltGeneration{0};
    std::atomic<std::uint64_t> rebuiltEpoch{0};
    std::atomic<std::uint64_t> rebuiltDevice{0};
    std::atomic<std::uint64_t> rebuiltWaiterDrop{0};
    std::atomic<std::uint64_t> unpublished{0};
    std::atomic<std::uint64_t> dissolvedOverlap{0};
    std::atomic<std::uint64_t> dissolvedImports{0};
    std::atomic<std::uint64_t> waiterDrops{0};
    std::atomic<std::uint64_t> patchedEpoch{0};
    std::atomic<std::uint64_t> rebuiltGrowth{0};
    std::atomic<std::uint64_t> releasesWithoutRoom{0};
    std::atomic<std::uint64_t> rebuiltGrowthRelease{0};
    std::atomic<std::uint64_t> heapRetries{0};
    std::atomic<std::uint64_t> heapRetryImports{0};
    std::atomic<std::uint64_t> heapRetryOwed{0};
    std::atomic<std::uint64_t> heapRetryRetakes{0};
    std::atomic<std::uint64_t> updated{0};
    std::atomic<std::uint64_t> updateKeptRanges{0};
    std::atomic<std::uint64_t> updateRanges{0};
};

AddressSpaceCache& Spaces() {
    static AddressSpaceCache cache;
    return cache;
}

std::atomic<RetainedAddressSpace*> retainedSpaces{nullptr};

void pushRetained(RetainedAddressSpace* node) noexcept {
    node->next = retainedSpaces.load(std::memory_order_acquire);
    while (!retainedSpaces.compare_exchange_weak(node->next, node, std::memory_order_acq_rel, std::memory_order_acquire)) {}
}

template <typename Done>
void pruneRetained(Done done) {
    auto* node = retainedSpaces.exchange(nullptr, std::memory_order_acq_rel);
    while (node != nullptr) {
        auto* const next = node->next;
        if (done(*node)) delete node;
        else pushRetained(node);
        node = next;
    }
}

bool addressSpaceCacheEnabled() {
    static const bool disabled = std::getenv("APS5_NO_ADDRESS_SPACE_CACHE") != nullptr;
    return !disabled;
}

struct DmaBufImportFailure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct DeviceLostImportFailure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

[[noreturn]] void throwDeviceLostImport(const char* step, VkResult result) {
    ReportDeviceLost();
    char message[200];
    std::snprintf(message, sizeof(message), "AGC graphics: %s: Vulkan result %d", step, static_cast<int>(result));
    throw DeviceLostImportFailure(message);
}

struct ImportFailure {
    std::uint64_t base;
    std::uint64_t bytes;
    GuestAllocations::Mapped ranges;
};

struct ImportRefusal {
    std::uint64_t base;
    std::uint64_t bytes;
    GuestAllocations::Mapped ranges;
    std::uint64_t pinnedBytes;
    std::uint64_t budget;
};

struct GateRefusal {
    std::uint64_t base;
    std::uint64_t bytes;
    GuestAllocations::Mapped ranges;
    std::uint64_t commits;
    std::uint64_t watches;
};

struct EvictingRefusal {
    std::uint64_t base;
    std::uint64_t bytes;
    GuestAllocations::Mapped ranges;
    std::uint64_t epoch;
    std::uint64_t frames;
    std::uint64_t pinnedBytes;
    std::uint64_t budget;
    std::uint64_t room;
    std::uint64_t window;
    std::uint64_t floor;
    std::uint64_t ready;
    std::uint64_t readyHeld;
    bool joined;
    bool immediate;
};

#ifdef _WIN32
constexpr std::size_t settleBatchCount = 4;
constexpr std::uint32_t settleBatchCopies = 256;

struct SettleBatch {
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    std::vector<std::uint64_t> bases;
    std::vector<VkBuffer> aliases;
    std::vector<std::shared_ptr<RetiredImport>> retired;
    bool busy = false;
};

enum class SettlePhase : std::uint8_t { Wanted, Submitted, Settled };

struct PendingSettle {
    SettlePhase phase = SettlePhase::Wanted;
    std::size_t batch = 0;
    VkDevice device = VK_NULL_HANDLE;
};
#endif

struct ImportSettle {
    VkBuffer settleTarget = VK_NULL_HANDLE;
    VkDeviceMemory settleMemory = VK_NULL_HANDLE;
    VkCommandBuffer settleCommands = VK_NULL_HANDLE;
    VkFence settleFence = VK_NULL_HANDLE;
    PFN_vkDestroyFence destroyFence = nullptr;
    PFN_vkDestroyBuffer settleDestroyBuffer = nullptr;
    PFN_vkFreeMemory settleFreeMemory = nullptr;
#ifdef _WIN32
    PFN_vkWaitForFences waitForFences = nullptr;
    VkBuffer batchTarget = VK_NULL_HANDLE;
    VkDeviceMemory batchMemory = VK_NULL_HANDLE;
    std::array<SettleBatch, settleBatchCount> batches{};
#endif
};

const bool importsLockOrderChecked = MapImportGate::LockOrderChecked();

thread_local std::uint32_t importsHeld = 0;

class ImportsMutex {
public:
    void lock() noexcept {
        if (importsLockOrderChecked && MapImportGate::LeafLockHeld()) {
            std::fprintf(stderr, "[lock] ASSERT: the host imports mutex is taken while this thread holds the live or pending storage image mutex\n");
            std::abort();
        }
        mutex.lock();
        if (importsLockOrderChecked) ++importsHeld;
    }

    bool try_lock() noexcept {
        if (!mutex.try_lock()) return false;
        if (importsLockOrderChecked) ++importsHeld;
        return true;
    }

    void unlock() noexcept {
        if (importsLockOrderChecked) --importsHeld;
        mutex.unlock();
    }

private:
    AgcDriver::Mutex mutex;
};

// Imports persist across draws, keyed by allocation base, and are dropped when their allocation leaves
// the registered set; a dropped import is destroyed once the recorded work that may read it completed.
struct RefreshedRange {
    std::uint64_t address;
    std::uint64_t bytes;
    std::weak_ptr<const GuestAllocations::Range> range;
};

struct TrapRefusal {
    std::uint64_t frame = 0;
    std::uint64_t order = 0;
    std::uint64_t generation = 0;
};

enum class GrowthBlock : std::uint8_t { Untried, Held, Budget, Failed };

struct GrowthRun {
    std::uint64_t end = 0;
    GrowthBlock blocked = GrowthBlock::Untried;
    std::uint64_t budget = 0;
    std::uint64_t pinnedBytes = 0;
};

#ifdef _WIN32
struct RetiredDirectImport {
    std::uint64_t base;
    std::uint64_t bytes;
    std::shared_ptr<const std::atomic<bool>> released;
    std::uint64_t hold = 0;
    bool settle = false;
    bool parked = false;
};
#endif

struct UseMark {
    std::chrono::steady_clock::time_point at;
    std::uint64_t counter;
};

struct HostImports {
    ImportsMutex mutex;
    VkDevice device = VK_NULL_HANDLE;
    PFN_vkDestroyBuffer destroyBuffer = nullptr;
    PFN_vkFreeMemory freeMemory = nullptr;
    std::map<std::uint64_t, HostImport> imports;
    std::map<VkDevice, std::vector<std::shared_ptr<RetiredImport>>> parked;
#ifdef _WIN32
    std::vector<RetiredDirectImport> retiredDirect;
    struct WaitingJoin {
        std::uint64_t bytes = 0;
        std::uint64_t frame = 0;
        std::uint64_t attempts = 0;
        std::uint64_t retired = 0;
        std::uint64_t retiredBytes = 0;
        std::uint64_t drainedHold = 0;
        bool waitingNow = false;
    };
    std::map<std::uint64_t, WaitingJoin> waitingJoins;
#endif
    std::uint64_t liveBytes = 0;
    std::uint64_t labelBytes = 0;
    std::map<std::uint64_t, ImportFailure> failed;
    std::map<std::uint64_t, ImportFailure> failedJoins;
    std::map<std::uint64_t, ImportFailure> failedPieces;
    std::map<std::uint64_t, std::uint64_t> sparseRunEnds;
    std::map<std::uint64_t, std::uint32_t> sparseRunJoins;
    std::set<std::pair<std::uint64_t, std::size_t>> importedAtMap;
    std::map<std::pair<std::uint64_t, std::uint64_t>, ImportFailure> failedBlocks;
    std::map<std::pair<std::uint64_t, std::uint64_t>, ImportRefusal> refusals;
    std::map<std::pair<std::uint64_t, std::uint64_t>, EvictingRefusal> evictingRefusals;
    std::map<std::pair<std::uint64_t, std::uint64_t>, GateRefusal> gateRefusals;
    std::map<std::pair<std::uint64_t, std::uint64_t>, TrapRefusal> trapRefusals;
    std::uint64_t trapRefusalOrder = 0;
    std::uint64_t mapGeneration = 0;
    const GuestAllocations::Mapped* mapping = nullptr;
    std::atomic<std::size_t> trapRefusalCount{0};
    // Registry generation the imports were last reconciled with.
    std::uint64_t refreshedGeneration = 0;
    std::vector<RefreshedRange> refreshedRanges;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> loggedChanges;
    std::vector<const HostImport*> loggedImports;
    GuestAllocations::Mapped loggedMapped;
    std::uint64_t refreshedWindow = 0;
    std::set<std::uint64_t> pendingImports;
    std::map<std::uint64_t, GrowthRun> growth;
    std::uint64_t growthFloor = std::numeric_limits<std::uint64_t>::max();
    bool growthDue = false;
    std::set<std::pair<std::uint64_t, std::uint64_t>> trappedBuilds;
    std::optional<std::uint64_t> trappedBuildsChecked;
    std::set<std::pair<std::uint64_t, std::uint64_t>> storedBuilds;
    std::optional<std::uint64_t> storedBuildsChecked;
    std::optional<std::uint64_t> storedBuildsWoken;
    std::uint64_t heapBuilds = 0;
    std::uint64_t heapTriedAt = 0;
    std::uint64_t heapOwedBase = 0;
    std::uint64_t heapOwedBytes = 0;
    std::uint64_t heapOwedAt = 0;
    bool heapOwedFired = false;
    std::uint64_t credited = 0;
    std::uint64_t creditedBytes = 0;
    bool heapRetrying = false;
    std::uint64_t budgetChecks = 0;
    // Bumped whenever an import is dropped, so HostImport pointers taken under the lock earlier can be
    // reused while it is unchanged.
    std::uint64_t epoch = 1;
    std::uint64_t inserted = 0;
    VkDevice watchDevice = VK_NULL_HANDLE;
    bool unwatchImports = false;
    bool unwatchDmaBufImports = false;
    // dma-buf imports are assumed CPU-coherent until the probe measures otherwise, so the
    // fallback keeps main's pre-probe behaviour and only an incoherent measurement skips it.
    bool dmaBufImportsCoherent = true;
    bool sparseDmaBufImportsCoherent = false;
    bool watchPrivateImports = false;
    std::map<VkDevice, ImportSettle> settles;
#ifdef _WIN32
    std::map<std::uint64_t, PendingSettle> pendingSettles;
    std::vector<std::uint64_t> settleWanted;
    std::vector<std::uint64_t> settleReady;
    std::chrono::steady_clock::time_point settlePolled{};
    std::uint64_t settlesSubmitted = 0;
    std::uint64_t settlesWaited = 0;
    std::uint64_t settlesRewatched = 0;
    std::uint64_t settlesKeptCompared = 0;
    std::uint64_t settlesParked = 0;
    std::uint64_t settleUnmapWaits = 0;
#endif
    std::uint64_t useCounter = 0;
    std::uint64_t buildFloor = 0;
    std::uint64_t frameFloor = 0;
    std::uint64_t previousFrameFloor = 0;
    std::uint64_t framesEnded = 0;
    bool mirrorsYield = false;
    bool lastResort = false;
    std::array<HostImportRequesterCounts, ImportRequesterCount> counts{};
    VkPhysicalDevice reportedDevice = VK_NULL_HANDLE;
    std::chrono::steady_clock::time_point reportedAt{};
    std::uint64_t reportedBudget = 0;
    std::uint64_t grownBudget = 0;
    std::uint32_t reportedHeap = 0;
    std::uint64_t reportedHeapBudget = 0;
    std::uint64_t reportedHeapUsage = 0;
    std::uint64_t ceiling = 0;
    std::uint32_t allocationFailures = 0;
    bool allocationFailed = false;
    std::uint8_t reportNoted = 0;
    std::map<std::uint64_t, std::uint64_t> spaceUses;
    bool dmaBufSelected = false;
    std::uint64_t budgetRefusals = 0;
    std::array<const HostImport*, 16> recentImports{};
    std::uint64_t recentEpoch = std::numeric_limits<std::uint64_t>::max();
    std::size_t recentSize = 0;
    std::size_t recentNext = 0;
    std::deque<UseMark> useMarks;
    std::chrono::steady_clock::time_point idleSweptAt{};
    std::uint64_t idleReleased = 0;
    std::uint64_t idleReleasedBytes = 0;
};

HostImports& Imports() {
    static auto& imports = *new HostImports;
    return imports;
}

bool recentImportsEnabled() {
    static const bool enabled = std::getenv("APS5_NO_RECENT_IMPORTS") == nullptr;
    return enabled;
}

const HostImport* recentImport(HostImports& state, std::uint64_t begin, std::uint64_t end) {
    if (state.recentEpoch != state.epoch || state.recentSize != state.imports.size()) return nullptr;
    for (const auto* entry : state.recentImports) {
        if (entry != nullptr && begin >= entry->base && end <= entry->base + entry->bytes) {
            entry->lastUse = ++state.useCounter;
            return entry;
        }
    }
    return nullptr;
}

void rememberImport(HostImports& state, const HostImport* entry) {
    if (state.recentEpoch != state.epoch || state.recentSize != state.imports.size()) {
        state.recentImports = {};
        state.recentEpoch = state.epoch;
        state.recentSize = state.imports.size();
        state.recentNext = 0;
    }
    state.recentImports[state.recentNext++ % state.recentImports.size()] = entry;
}

void importSetChanged() {
    importSetGeneration.fetch_add(1, std::memory_order_release);
}

void bumpEpoch(HostImports& state) {
    ++state.epoch;
    importSetChanged();
}

#ifdef _WIN32
void waitSettleBatch(const ImportSettle& settle, VkDevice device, const SettleBatch& batch) {
    if (batch.busy && settle.waitForFences != nullptr) Check(settle.waitForFences(device, 1, &batch.fence, VK_TRUE, 60'000'000'000ull), "vkWaitForFences (settle batch)");
}

bool settleBatchRunning(const ImportSettle& settle, VkDevice device, const SettleBatch& batch) {
    return batch.busy && settle.waitForFences != nullptr && settle.waitForFences(device, 1, &batch.fence, VK_TRUE, 0) == VK_TIMEOUT;
}

SettleBatch* forgetSettle(HostImports& state, std::uint64_t base) {
    const auto found = state.pendingSettles.find(base);
    if (found == state.pendingSettles.end()) return nullptr;
    SettleBatch* running = nullptr;
    if (const auto settle = state.settles.find(found->second.device); found->second.phase == SettlePhase::Submitted && settle != state.settles.end()) {
        auto& batch = settle->second.batches[found->second.batch];
        if (batch.busy) running = &batch;
    }
    state.pendingSettles.erase(found);
    return running;
}

void drainSettles(HostImports& state) {
    for (auto& [device, settle] : state.settles) {
        for (auto& batch : settle.batches) {
            waitSettleBatch(settle, device, batch);
            for (const auto alias : batch.aliases) settle.settleDestroyBuffer(device, alias, nullptr);
            batch.aliases.clear();
            batch.retired.clear();
            batch.bases.clear();
            batch.busy = false;
        }
    }
    state.pendingSettles.clear();
    state.settleWanted.clear();
    state.settleReady.clear();
}

void releaseSettleBatches(VkDevice device, ImportSettle& settle) {
    for (auto& batch : settle.batches) {
        waitSettleBatch(settle, device, batch);
        for (const auto alias : batch.aliases) settle.settleDestroyBuffer(device, alias, nullptr);
        if (batch.fence != VK_NULL_HANDLE) settle.destroyFence(device, batch.fence, nullptr);
        batch = SettleBatch{};
    }
    if (settle.batchTarget != VK_NULL_HANDLE) settle.settleDestroyBuffer(device, settle.batchTarget, nullptr);
    if (settle.batchMemory != VK_NULL_HANDLE) MemoryAccounting::Free(settle.settleFreeMemory, device, settle.batchMemory);
    settle.batchTarget = VK_NULL_HANDLE;
    settle.batchMemory = VK_NULL_HANDLE;
}
#endif

void countImportFreed(const HostImport& entry) noexcept {
    if (entry.memory != VK_NULL_HANDLE) AgcDriver::PerformanceTrace::Freed(AgcDriver::AllocationPool::HostImport, entry.bytes);
}

void destroyImport(const Context& context, const HostImport& entry) {
    context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")(context.device, entry.buffer, nullptr);
    countImportFreed(entry);
    MemoryAccounting::Free(context, entry.memory);
#ifdef _WIN32
    GuestArena::GuestArenaUnmapAlias_nid_postfix(entry.alias);
#endif
}

#ifndef _WIN32
void discardFailedImport(const Context& context, HostImport& entry) {
    if (entry.buffer != VK_NULL_HANDLE || entry.memory != VK_NULL_HANDLE) destroyImport(context, entry);
    entry.buffer = VK_NULL_HANDLE;
    entry.memory = VK_NULL_HANDLE;
    entry.address = 0;
    entry.lead = 0;
    entry.chunk.reset();
    entry.dmaBuf = false;
}
#endif

using ImportNode = std::map<std::uint64_t, HostImport>::node_type;

// Frees a dropped import's Vulkan objects when it is released. Never copied: a copy would destroy the
// same handles twice (and a temporary would destroy them at once).
struct RetiredImport {
    RetiredImport(VkDevice device, PFN_vkDestroyBuffer destroyBuffer, PFN_vkFreeMemory freeMemory, ImportNode node)
        : device(device), destroyBuffer(destroyBuffer), freeMemory(freeMemory), node(std::move(node)) {}
    RetiredImport(const RetiredImport&) = delete;
    RetiredImport& operator=(const RetiredImport&) = delete;
    ~RetiredImport() {
        const auto& entry = node.mapped();
        destroyBuffer(device, entry.buffer, nullptr);
        countImportFreed(entry);
        MemoryAccounting::Free(freeMemory, device, entry.memory);
#ifdef _WIN32
        GuestArena::GuestArenaUnmapAlias_nid_postfix(entry.alias);
        if (released != nullptr) released->store(true, std::memory_order_release);
#endif
        if (!pinned) return;
        retiredPinnedBytes.fetch_sub(entry.pinnedBytes, std::memory_order_acq_rel);
        if (entry.label) retiredLabelBytes.fetch_sub(entry.pinnedBytes, std::memory_order_acq_rel);
        retiredPinnedReleased.store(true, std::memory_order_release);
    }
    void Pin() {
        if (pinned) return;
        pinned = true;
        retiredPinnedBytes.fetch_add(node.mapped().pinnedBytes, std::memory_order_acq_rel);
        if (node.mapped().label) retiredLabelBytes.fetch_add(node.mapped().pinnedBytes, std::memory_order_acq_rel);
    }
    VkDevice device;
    PFN_vkDestroyBuffer destroyBuffer;
    PFN_vkFreeMemory freeMemory;
    ImportNode node;
    bool pinned = false;
#ifdef _WIN32
    std::shared_ptr<std::atomic<bool>> released;
#endif
};

#ifdef _WIN32
void forgetReleasedDirectImports(HostImports& state) {
    std::erase_if(state.retiredDirect, [](const auto& entry) { return entry.released->load(std::memory_order_acquire); });
}

void rememberRetiredDirectImport(HostImports& state, RetiredImport& holder, bool settle, bool parked = false) {
    const auto& entry = holder.node.mapped();
    if (entry.alias != nullptr) return;
    forgetReleasedDirectImports(state);
    holder.released = std::make_shared<std::atomic<bool>>(false);
    state.retiredDirect.push_back({entry.memoryBase, entry.pinnedBytes, holder.released, GuestMemory::GpuHoldSerial(), settle, parked});
}

bool aliasOverlapsDirectImport(HostImports& state, std::uint64_t base, std::uint64_t bytes) {
    const auto end = base + bytes;
    const auto overlapsResident = [&](std::uint64_t importBase, std::uint64_t importBytes) {
        const auto first = std::max(base, importBase);
        const auto last = std::min(end, importBase + importBytes);
        std::uintptr_t residentBase = 0;
        std::uintptr_t residentEnd = 0;
        return first < last && GuestArena::GuestArenaResidentSpan_nid_postfix(first, last - first, &residentBase, &residentEnd);
    };
    auto it = state.imports.lower_bound(base);
    if (it != state.imports.begin()) --it;
    for (; it != state.imports.end() && it->first < end; ++it) {
        const auto& entry = it->second;
        if (entry.alias == nullptr && overlapsResident(entry.memoryBase, entry.pinnedBytes)) return true;
    }
    forgetReleasedDirectImports(state);
    return std::any_of(state.retiredDirect.begin(), state.retiredDirect.end(), [&](const auto& entry) { return overlapsResident(entry.base, entry.bytes); });
}
#endif

std::uint64_t importedTotal(const HostImports& state) {
    return state.liveBytes + retiredPinnedBytes.load(std::memory_order_acquire);
}

std::uint64_t budgetedLive(const HostImports& state) {
    return state.liveBytes - state.labelBytes;
}

std::uint64_t pinnedTotal(const HostImports& state) {
    return budgetedLive(state) + retiredPinnedBytes.load(std::memory_order_acquire) - retiredLabelBytes.load(std::memory_order_acquire);
}

constexpr std::size_t TrapRefusalLimit = 16;
constexpr std::uint64_t TrapRefusalFrames = 8;

template<typename Forgotten>
void forgetTrapRefusals(HostImports& state, Forgotten forgotten) {
    if (state.trapRefusals.empty()) return;
    std::erase_if(state.trapRefusals, forgotten);
    state.trapRefusalCount.store(state.trapRefusals.size(), std::memory_order_release);
}

void forgetTrapRefusals(HostImports& state) {
    forgetTrapRefusals(state, [](const auto&) { return true; });
}

#ifdef _WIN32
constexpr std::uint64_t WaitingJoinFrames = 8;
#endif

void forgetWaitingJoins(HostImports& state) {
#ifdef _WIN32
    state.waitingJoins.clear();
#else
    static_cast<void>(state);
#endif
}

void forgetTrapRefusalsBefore(HostImports& state, std::uint64_t generation) {
    if (state.trapRefusals.empty()) return;
    for (auto it = state.trapRefusals.begin(); it != state.trapRefusals.end();) {
        auto& refusal = it->second;
        if (refusal.generation >= generation) {
            ++it;
            continue;
        }
        std::vector<std::pair<std::uint64_t, std::uint64_t>> spans;
        std::uint64_t current = 0;
        const auto begin = it->first.first;
        const auto end = begin + it->first.second;
        if (!GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(refusal.generation, spans, current) || std::any_of(spans.begin(), spans.end(), [&](const auto& span) { return span.first < end && begin < span.second; })) {
            it = state.trapRefusals.erase(it);
            continue;
        }
        refusal.generation = std::max(generation, current);
        ++it;
    }
    state.trapRefusalCount.store(state.trapRefusals.size(), std::memory_order_release);
}

void rememberTrapRefusal(HostImports& state, std::uint64_t base, std::uint64_t bytes, std::uint64_t generation) {
    state.trapRefusals.insert_or_assign(std::pair{base, bytes}, TrapRefusal{state.framesEnded, ++state.trapRefusalOrder, generation});
    if (state.trapRefusals.size() > TrapRefusalLimit) state.trapRefusals.erase(std::min_element(state.trapRefusals.begin(), state.trapRefusals.end(), [](const auto& left, const auto& right) { return left.second.order < right.second.order; }));
    state.trapRefusalCount.store(state.trapRefusals.size(), std::memory_order_release);
}

class UntrappedImport {
public:
    UntrappedImport(std::uint64_t base, std::uint64_t bytes) : pointer(reinterpret_cast<const void*>(base)), size(static_cast<std::size_t>(bytes)), held(GuestWriteWatch::GuestWriteWatchBeginUntrappedAccess_nid_postfix(pointer, size)) {}
    ~UntrappedImport() {
        if (held) GuestWriteWatch::GuestWriteWatchEndUntrappedAccess_nid_postfix(pointer, size);
    }
    UntrappedImport(const UntrappedImport&) = delete;
    UntrappedImport& operator=(const UntrappedImport&) = delete;
    bool Held() const { return held; }

private:
    const void* pointer;
    std::size_t size;
    bool held;
};

bool holdsRangeOver(const HostImport& entry, std::uint64_t begin, std::uint64_t end) {
    const auto over = [&](const std::shared_ptr<const GuestAllocations::Range>& range) { return range != nullptr && range->address < end && begin < range->address + range->bytes; };
    return (entry.base < end && begin < entry.base + entry.bytes) || over(entry.range) || std::any_of(entry.ranges.begin(), entry.ranges.end(), over);
}

const GuestAllocations::Range* containingRange(const GuestAllocations::Lease& lease, std::uint64_t begin, std::uint64_t end);
bool runCovers(const GuestAllocations::Lease& lease, std::uint64_t begin, std::uint64_t end);
bool joinedCovers(const GuestAllocations::Lease& lease, std::uint64_t begin, std::uint64_t end);

bool retireFreesAtOnce(bool hold) {
    const auto* recorder = Recorder::Active();
    return recorder == nullptr || (!hold && recorder->Idle());
}

std::atomic<std::uint64_t> retiredImports{0};

void retireImport(VkDevice device, HostImports& state, std::map<std::uint64_t, HostImport>::iterator it, const GuestAllocations::Lease& lease, bool hold = true) {
#ifdef _WIN32
    auto* reading = forgetSettle(state, it->first);
#endif
    state.pendingImports.erase(it->first);
    // Results shadowed for the import reach its (old) buffer first where the memory is still a
    // readable registered range (the import retires because its registration vanished or changed
    // size); the holder below outlives the batch that copies them.
    RetireShadow(device, it->second, [&lease, joined = it->second.joined](std::uint64_t begin, std::uint64_t end) { return runCovers(lease, begin, end) || (joined && joinedCovers(lease, begin, end)); });
    landResidentForRetire(device, it->second.buffer, [&lease, joined = it->second.joined](std::uint64_t begin, std::uint64_t end) { return runCovers(lease, begin, end) || (joined && joinedCovers(lease, begin, end)); });
    bumpEpoch(state);
    retiredImports.fetch_add(1, std::memory_order_release);
    state.liveBytes -= it->second.pinnedBytes;
    if (it->second.label) state.labelBytes -= std::min(state.labelBytes, it->second.pinnedBytes);
    auto holder = std::make_shared<RetiredImport>(state.device, state.destroyBuffer, state.freeMemory, state.imports.extract(it));
#ifdef _WIN32
    rememberRetiredDirectImport(state, *holder, reading != nullptr);
    if (reading != nullptr) {
        holder->Pin();
        reading->retired.push_back(holder);
        ++state.settlesParked;
    }
#endif
    if (retireFreesAtOnce(hold)) return;
    auto* recorder = Recorder::Active();
    if (hold) {
        holder->Pin();
        recorder->KeepThroughHold(std::move(holder));
    } else {
        holder->Pin();
        recorder->Keep(std::move(holder));
    }
}

bool releaseParkedImports(HostImports& state, std::uint64_t begin, std::uint64_t end) {
    std::vector<std::shared_ptr<RetiredImport>> released;
    {
        std::lock_guard lock(state.mutex);
        for (auto device = state.parked.begin(); device != state.parked.end();) {
            auto& list = device->second;
            for (auto it = list.begin(); it != list.end();) {
                if (holdsRangeOver((*it)->node.mapped(), begin, end)) {
                    released.push_back(std::move(*it));
                    it = list.erase(it);
                } else {
                    ++it;
                }
            }
            device = list.empty() ? state.parked.erase(device) : std::next(device);
        }
    }
    return !released.empty();
}

#ifdef _WIN32
bool releaseSettleRetired(HostImports& state, std::uint64_t begin, std::uint64_t end) {
    std::vector<std::shared_ptr<RetiredImport>> released;
    {
        std::lock_guard lock(state.mutex);
        for (auto& [device, settle] : state.settles) {
            for (auto& batch : settle.batches) {
                const bool overlaps = std::any_of(batch.retired.begin(), batch.retired.end(), [&](const std::shared_ptr<RetiredImport>& holder) { return holdsRangeOver(holder->node.mapped(), begin, end); });
                if (!overlaps) continue;
                if (settleBatchRunning(settle, device, batch)) {
                    ++state.settleUnmapWaits;
                    waitSettleBatch(settle, device, batch);
                }
                for (const auto alias : batch.aliases) settle.settleDestroyBuffer(device, alias, nullptr);
                batch.aliases.clear();
                for (auto& holder : batch.retired) released.push_back(std::move(holder));
                batch.retired.clear();
            }
        }
    }
    return !released.empty();
}
#endif

#ifndef _WIN32
struct ImportFamilies {
    std::array<std::uint32_t, 3> indices{};
    std::uint32_t count = 0;
};

// A dma-buf import's buffer is used on the main queue, on the settle queue (settleImport) and, when
// sparse, on the sparse queue.
void shareDmaBufImport(const Context& context, VkBufferCreateInfo& info, ImportFamilies& families, bool sparse) {
    const auto add = [&](std::uint32_t family) {
        if (std::find(families.indices.begin(), families.indices.begin() + families.count, family) == families.indices.begin() + families.count) families.indices[families.count++] = family;
    };
    add(context.queueFamily);
    if (context.settleQueue != VK_NULL_HANDLE) add(context.settleFamily);
    if (sparse && context.sparseQueue != VK_NULL_HANDLE) add(context.sparseFamily);
    const bool concurrent = families.count > 1;
    info.sharingMode = concurrent ? VK_SHARING_MODE_CONCURRENT : VK_SHARING_MODE_EXCLUSIVE;
    info.queueFamilyIndexCount = concurrent ? families.count : 0u;
    info.pQueueFamilyIndices = concurrent ? families.indices.data() : nullptr;
}
#endif

std::optional<std::uint32_t> coherentImportType(const Context& context, std::uint32_t types) {
    constexpr VkMemoryPropertyFlags coherent = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    std::optional<std::uint32_t> plain;
    for (std::uint32_t i = 0; i < context.memory.memoryTypeCount; ++i) {
        if ((types & (1u << i)) == 0) continue;
        const auto flags = context.memory.memoryTypes[i].propertyFlags;
        if ((flags & coherent) != coherent) continue;
        if ((flags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) != 0) return i;
        if (!plain.has_value()) plain = i;
    }
    return plain;
}

const char* bindImport(const Context& context, HostImport& entry, VkExternalMemoryHandleTypeFlagBits handleType, const void* import, std::uint32_t importTypes, bool& allocated, VkResult& failure, bool hostCoherent = false) {
    const auto failed = [&](const char* step, VkResult result) -> const char* {
        if (entry.buffer) context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")(context.device, entry.buffer, nullptr);
        if (allocated && entry.memory) {
            countImportFreed(entry);
            MemoryAccounting::Free(context, entry.memory);
        }
        entry.buffer = VK_NULL_HANDLE;
        entry.memory = VK_NULL_HANDLE;
        failure = result;
        return step;
    };
    allocated = false;
    const VkExternalMemoryBufferCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO, nullptr, static_cast<VkExternalMemoryHandleTypeFlags>(handleType)};
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, &external};
    info.size = entry.bytes;
    // INDIRECT_BUFFER: DISPATCH_INDIRECT group counts are read in place (VulkanDevice::DispatchIndirect).
    info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
#ifndef _WIN32
    ImportFamilies families;
    if (handleType == VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT) shareDmaBufImport(context, info, families, false);
#endif
    VkBuffer buffer = VK_NULL_HANDLE;
    if (const auto result = context.Function<PFN_vkCreateBuffer>("vkCreateBuffer")(context.device, &info, nullptr, &buffer); result != VK_SUCCESS) return failed("vkCreateBuffer", result);
    entry.buffer = buffer;
    VkMemoryRequirements requirements{};
    context.Function<PFN_vkGetBufferMemoryRequirements>("vkGetBufferMemoryRequirements")(context.device, entry.buffer, &requirements);
    const auto types = requirements.memoryTypeBits & importTypes;
    if (types == 0) return failed("memory type selection", VK_ERROR_FORMAT_NOT_SUPPORTED);
    std::uint32_t type = static_cast<std::uint32_t>(std::countr_zero(types));
    if (hostCoherent && context.memory.memoryTypeCount != 0) {
        const auto coherent = coherentImportType(context, types);
        if (!coherent.has_value()) return failed("memory type selection without host coherency", VK_ERROR_FORMAT_NOT_SUPPORTED);
        type = *coherent;
    }
    const VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, import, VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT, 0};
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &flags};
    allocation.allocationSize = entry.bytes;
    allocation.memoryTypeIndex = type;
    if (const auto result = MemoryAccounting::Allocate(context, allocation, "guest memory import", &entry.memory); result != VK_SUCCESS) return failed("vkAllocateMemory", result);
    allocated = true;
    AgcDriver::PerformanceTrace::Allocated(AgcDriver::AllocationPool::HostImport, allocation.allocationSize);
    entry.memoryType = allocation.memoryTypeIndex;
    if (const auto result = context.Function<PFN_vkBindBufferMemory>("vkBindBufferMemory")(context.device, entry.buffer, entry.memory, 0); result != VK_SUCCESS) return failed("vkBindBufferMemory", result);
    const VkBufferDeviceAddressInfo addressInfo{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, nullptr, entry.buffer};
    entry.address = context.Function<PFN_vkGetBufferDeviceAddressKHR>("vkGetBufferDeviceAddressKHR")(context.device, &addressInfo);
    if (entry.address == 0) return failed("vkGetBufferDeviceAddressKHR", VK_ERROR_UNKNOWN);
    return nullptr;
}

#ifdef _WIN32
constexpr const char* hostStoresOpen = "open host stores";
#endif

const char* createHostPointerImport(const Context& context, HostImport& entry, VkResult& failure) {
    if (!context.hostPointerImport) {
        failure = VK_ERROR_EXTENSION_NOT_PRESENT;
        return "VK_EXT_external_memory_host";
    }
#ifdef _WIN32
    const GuestArena::PointerImportWindow window(reinterpret_cast<const void*>(entry.base), static_cast<std::size_t>(entry.bytes), entry.alias != nullptr);
    if (!window.Open()) {
        failure = VK_NOT_READY;
        return hostStoresOpen;
    }
#endif
    void* const host = entry.alias != nullptr ? entry.alias : reinterpret_cast<void*>(entry.base);
    VkMemoryHostPointerPropertiesEXT pointer{VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT};
    if (const auto result = context.Function<PFN_vkGetMemoryHostPointerPropertiesEXT>("vkGetMemoryHostPointerPropertiesEXT")(context.device, VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, host, &pointer); result != VK_SUCCESS) {
        failure = result;
        return "vkGetMemoryHostPointerPropertiesEXT";
    }
    const VkImportMemoryHostPointerInfoEXT import{VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT, nullptr, VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, host};
    bool allocated = false;
    return bindImport(context, entry, VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, &import, pointer.memoryTypeBits, allocated, failure, true);
}

#ifndef _WIN32
int udmabufDevice() {
#ifdef __APPLE__
    return -1;
#endif
    static const int device = [] {
        const int result = open("/dev/udmabuf", O_RDWR | O_CLOEXEC);
        if (result < 0) {
            const int error = errno;
            std::fprintf(stderr, "[gpu] open /dev/udmabuf: %s; shared direct memory is copied instead of imported, and GPU stores through FLAT/GLOBAL addresses do not reach it%s\n",
                std::strerror(error), error == EACCES ? " (give the user read-write access to /dev/udmabuf, for example through the kvm group)" : "");
        }
        return result;
    }();
    return device;
}

struct OwnedDescriptor {
    explicit OwnedDescriptor(int descriptor) : file(descriptor) {}
    OwnedDescriptor(const OwnedDescriptor&) = delete;
    OwnedDescriptor& operator=(const OwnedDescriptor&) = delete;
    ~OwnedDescriptor() {
        if (file >= 0) close(file);
    }
    int Release() { return std::exchange(file, -1); }
    int file;
};

constexpr std::size_t DmaBufRunLimit = 1024;

const char* createDmaBufImport(const Context& context, HostImport& entry, int file, std::span<const GuestArena::SharedBackingRun> runs, VkResult& failure) {
    OwnedDescriptor owned(file);
    const int device = udmabufDevice();
    int buffer = -1;
    if (device >= 0 && runs.size() == 1) {
        udmabuf_create request{};
        request.memfd = static_cast<std::uint32_t>(file);
        request.flags = UDMABUF_FLAGS_CLOEXEC;
        request.offset = runs[0].offset;
        request.size = runs[0].bytes;
        buffer = ioctl(device, UDMABUF_CREATE, &request);
    } else if (device >= 0) {
        std::vector<std::byte> storage(sizeof(udmabuf_create_list) + runs.size() * sizeof(udmabuf_create_item));
        auto* request = reinterpret_cast<udmabuf_create_list*>(storage.data());
        request->flags = UDMABUF_FLAGS_CLOEXEC;
        request->count = static_cast<std::uint32_t>(runs.size());
        for (std::size_t index = 0; index < runs.size(); ++index) request->list[index] = udmabuf_create_item{static_cast<std::uint32_t>(file), 0, runs[index].offset, runs[index].bytes};
        buffer = ioctl(device, UDMABUF_CREATE_LIST, request);
    }
    close(owned.Release());
    if (buffer < 0) {
        failure = VK_ERROR_INVALID_EXTERNAL_HANDLE;
        return device < 0 ? "open /dev/udmabuf" : runs.size() == 1 ? "UDMABUF_CREATE" : "UDMABUF_CREATE_LIST";
    }
    VkMemoryFdPropertiesKHR properties{VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR};
    if (const auto result = context.Function<PFN_vkGetMemoryFdPropertiesKHR>("vkGetMemoryFdPropertiesKHR")(context.device, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, buffer, &properties); result != VK_SUCCESS) {
        close(buffer);
        failure = result;
        return "vkGetMemoryFdPropertiesKHR";
    }
    const VkImportMemoryFdInfoKHR import{VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR, nullptr, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, buffer};
    bool allocated = false;
    const char* step = bindImport(context, entry, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, &import, properties.memoryTypeBits, allocated, failure);
    if (!allocated) close(buffer);
    entry.dmaBuf = step == nullptr;
    return step;
}
#endif

#ifndef _WIN32
constexpr std::uint64_t ImportChunkBytes = std::uint64_t{64} << 20u;
constexpr VkBufferUsageFlags ChunkImportUsage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
constexpr std::uint64_t SparseBlockBytes = 65536;

struct ImportChunk {
    VkDevice device = VK_NULL_HANDLE;
    PFN_vkFreeMemory freeMemory = nullptr;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    std::uint32_t memoryType = 0;
    ImportChunk() = default;
    ImportChunk(const ImportChunk&) = delete;
    ImportChunk& operator=(const ImportChunk&) = delete;
    ~ImportChunk() {
        if (memory != VK_NULL_HANDLE) MemoryAccounting::Free(freeMemory, device, memory);
    }
};

struct ImportChunks {
    AgcDriver::Mutex mutex;
    VkDevice device = VK_NULL_HANDLE;
    std::map<std::tuple<dev_t, ino_t, std::uint64_t>, std::weak_ptr<ImportChunk>> chunks;
};

ImportChunks& Chunks() {
    static ImportChunks chunks;
    return chunks;
}

std::shared_ptr<ImportChunk> importChunk(const Context& context, int file, std::uint64_t start, std::uint32_t bufferTypes, const char*& step, VkResult& failure) {
    struct stat info {};
    if (fstat(file, &info) != 0) {
        failure = VK_ERROR_INVALID_EXTERNAL_HANDLE;
        step = "fstat of the shared backing";
        return nullptr;
    }
    auto& chunks = Chunks();
    std::lock_guard lock(chunks.mutex);
    if (chunks.device != context.device) {
        chunks.chunks.clear();
        chunks.device = context.device;
    }
    const auto key = std::make_tuple(info.st_dev, info.st_ino, start);
    if (const auto found = chunks.chunks.find(key); found != chunks.chunks.end()) {
        if (auto chunk = found->second.lock()) return chunk;
        chunks.chunks.erase(found);
    }
    if (static_cast<std::uint64_t>(info.st_size) < start + ImportChunkBytes) {
        failure = VK_ERROR_INVALID_EXTERNAL_HANDLE;
        step = "a chunk past the end of the shared backing";
        return nullptr;
    }
    udmabuf_create request{};
    request.memfd = static_cast<std::uint32_t>(file);
    request.flags = UDMABUF_FLAGS_CLOEXEC;
    request.offset = start;
    request.size = ImportChunkBytes;
    const int device = udmabufDevice();
    const int buffer = device < 0 ? -1 : ioctl(device, UDMABUF_CREATE, &request);
    if (buffer < 0) {
        failure = VK_ERROR_INVALID_EXTERNAL_HANDLE;
        step = device < 0 ? "open /dev/udmabuf" : "UDMABUF_CREATE";
        return nullptr;
    }
    VkMemoryFdPropertiesKHR properties{VK_STRUCTURE_TYPE_MEMORY_FD_PROPERTIES_KHR};
    if (const auto result = context.Function<PFN_vkGetMemoryFdPropertiesKHR>("vkGetMemoryFdPropertiesKHR")(context.device, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, buffer, &properties); result != VK_SUCCESS) {
        close(buffer);
        failure = result;
        step = "vkGetMemoryFdPropertiesKHR";
        return nullptr;
    }
    const auto types = properties.memoryTypeBits & bufferTypes;
    if (types == 0) {
        close(buffer);
        failure = VK_ERROR_FORMAT_NOT_SUPPORTED;
        step = "memory type selection";
        return nullptr;
    }
    const VkImportMemoryFdInfoKHR import{VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR, nullptr, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT, buffer};
    const VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, &import, VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT, 0};
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &flags};
    allocation.allocationSize = ImportChunkBytes;
    allocation.memoryTypeIndex = static_cast<std::uint32_t>(std::countr_zero(types));
    auto chunk = std::make_shared<ImportChunk>();
    if (const auto result = MemoryAccounting::Allocate(context, allocation, "dma-buf import", &chunk->memory); result != VK_SUCCESS) {
        close(buffer);
        failure = result;
        step = "vkAllocateMemory";
        return nullptr;
    }
    chunk->device = context.device;
    chunk->freeMemory = context.Function<PFN_vkFreeMemory>("vkFreeMemory");
    chunk->memoryType = allocation.memoryTypeIndex;
    for (auto it = chunks.chunks.begin(); it != chunks.chunks.end();) it = it->second.expired() ? chunks.chunks.erase(it) : std::next(it);
    chunks.chunks[key] = chunk;
    return chunk;
}

const char* createChunkedDmaBufImport(const Context& context, HostImport& entry, int file, std::uint64_t offset, bool& fits, VkResult& failure) {
    auto start = offset / ImportChunkBytes * ImportChunkBytes;
    if (offset - start + entry.bytes > ImportChunkBytes && offset >= ImportChunkBytes / 2) start = (offset - ImportChunkBytes / 2) / ImportChunkBytes * ImportChunkBytes + ImportChunkBytes / 2;
    const auto within = offset - start;
    fits = entry.bytes != 0 && within + entry.bytes <= ImportChunkBytes;
    if (!fits) return nullptr;
    const VkExternalMemoryBufferCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO, nullptr, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, &external};
    info.size = entry.bytes;
    info.usage = ChunkImportUsage;
    ImportFamilies families;
    shareDmaBufImport(context, info, families, false);
    VkBuffer buffer = VK_NULL_HANDLE;
    if (const auto result = context.Function<PFN_vkCreateBuffer>("vkCreateBuffer")(context.device, &info, nullptr, &buffer); result != VK_SUCCESS) {
        failure = result;
        return "vkCreateBuffer";
    }
    const auto destroy = [&] { context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")(context.device, buffer, nullptr); };
    VkMemoryRequirements requirements{};
    context.Function<PFN_vkGetBufferMemoryRequirements>("vkGetBufferMemoryRequirements")(context.device, buffer, &requirements);
    if (requirements.alignment == 0 || within % requirements.alignment != 0 || within + requirements.size > ImportChunkBytes) {
        destroy();
        fits = false;
        return nullptr;
    }
    const char* step = nullptr;
    auto chunk = importChunk(context, file, start, requirements.memoryTypeBits, step, failure);
    if (chunk == nullptr) {
        destroy();
        return step;
    }
    if (((requirements.memoryTypeBits >> chunk->memoryType) & 1u) == 0) {
        destroy();
        fits = false;
        return nullptr;
    }
    if (const auto result = context.Function<PFN_vkBindBufferMemory>("vkBindBufferMemory")(context.device, buffer, chunk->memory, within); result != VK_SUCCESS) {
        destroy();
        failure = result;
        return "vkBindBufferMemory";
    }
    const VkBufferDeviceAddressInfo addressInfo{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, nullptr, buffer};
    entry.buffer = buffer;
    entry.memory = VK_NULL_HANDLE;
    entry.address = context.Function<PFN_vkGetBufferDeviceAddressKHR>("vkGetBufferDeviceAddressKHR")(context.device, &addressInfo);
    entry.chunk = std::move(chunk);
    entry.dmaBuf = true;
    return nullptr;
}

constexpr VkBufferUsageFlags SparseImportUsage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;

[[noreturn]] void throwSparseImport(const HostImport& entry, const char* step, VkResult result) {
    if (result == VK_ERROR_DEVICE_LOST) ReportDeviceLost();
    char text[256];
    std::snprintf(text, sizeof(text), "AGC graphics: sparse dma-buf import of 0x%llx+0x%llx failed at %s (%d)", static_cast<unsigned long long>(entry.base), static_cast<unsigned long long>(entry.bytes), step, static_cast<int>(result));
    throw std::runtime_error(text);
}

VkMemoryRequirements dmaBufBufferRequirements(const Context& context, const HostImport& entry, VkBufferCreateFlags flags, VkBufferUsageFlags usage, VkDeviceSize size, VkBuffer* kept) {
    const VkExternalMemoryBufferCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO, nullptr, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, &external};
    info.flags = flags;
    info.size = size;
    info.usage = usage;
    ImportFamilies families;
    shareDmaBufImport(context, info, families, (flags & VK_BUFFER_CREATE_SPARSE_BINDING_BIT) != 0);
    VkBuffer buffer = VK_NULL_HANDLE;
    if (const auto result = context.Function<PFN_vkCreateBuffer>("vkCreateBuffer")(context.device, &info, nullptr, &buffer); result != VK_SUCCESS) throwSparseImport(entry, "vkCreateBuffer", result);
    VkMemoryRequirements requirements{};
    context.Function<PFN_vkGetBufferMemoryRequirements>("vkGetBufferMemoryRequirements")(context.device, buffer, &requirements);
    if (kept != nullptr) {
        *kept = buffer;
    } else {
        context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")(context.device, buffer, nullptr);
    }
    return requirements;
}

bool createSparseDmaBufImport(const Context& context, HostImport& entry, int file, std::span<const GuestArena::SharedBackingRun> runs) {
    if (runs.empty() || !Imports().sparseDmaBufImportsCoherent) return false;
    const auto lead = runs[0].offset % SparseBlockBytes;
    const bool ownQueue = context.sparseQueue != VK_NULL_HANDLE && context.sparseQueueMutex != nullptr;
    if (!context.sparseBinding || (runs.size() == 1 && entry.bytes <= ImportChunkBytes / 2) || (!ownQueue && !GuestMemory::GpuMutex().HeldByThisThread()) || udmabufDevice() < 0) return false;
    struct stat backing {};
    if (fstat(file, &backing) != 0) throwSparseImport(entry, "fstat of the shared backing", VK_ERROR_INVALID_EXTERNAL_HANDLE);
    const auto chunkTypes = dmaBufBufferRequirements(context, entry, 0, ChunkImportUsage, ImportChunkBytes, nullptr).memoryTypeBits;
    VkBuffer buffer = VK_NULL_HANDLE;
    const auto requirements = dmaBufBufferRequirements(context, entry, VK_BUFFER_CREATE_SPARSE_BINDING_BIT, SparseImportUsage, lead + entry.bytes, &buffer);
    const auto alignment = requirements.alignment;
    struct Piece {
        std::uint64_t fileOffset;
        VkDeviceSize resource;
        VkDeviceSize bytes;
    };
    std::vector<Piece> pieces;
    bool chosen = alignment != 0 && ImportChunkBytes % alignment == 0 && (chunkTypes & ~requirements.memoryTypeBits) == 0 && (requirements.memoryTypeBits & chunkTypes) != 0;
    VkDeviceSize resource = 0;
    for (std::size_t index = 0; chosen && index < runs.size(); ++index) {
        const auto fileOffset = index == 0 ? runs[0].offset - lead : runs[index].offset;
        const VkDeviceSize bytes = index == 0 ? lead + runs[0].bytes : runs[index].bytes;
        const auto length = index + 1 == runs.size() ? requirements.size - resource : bytes;
        chosen = fileOffset % alignment == 0 && resource % alignment == 0 && (index + 1 == runs.size() || bytes % alignment == 0) && resource + bytes <= requirements.size &&
            (fileOffset + length + ImportChunkBytes - 1) / ImportChunkBytes * ImportChunkBytes <= static_cast<std::uint64_t>(backing.st_size);
        pieces.push_back({fileOffset, resource, length});
        resource += bytes;
    }
    const auto fail = [&](const char* step, VkResult result) {
        context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")(context.device, buffer, nullptr);
        throwSparseImport(entry, step, result);
    };
    if (!chosen) {
        context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")(context.device, buffer, nullptr);
        return false;
    }
    auto chunks = std::make_shared<std::vector<std::shared_ptr<ImportChunk>>>();
    std::vector<VkSparseMemoryBind> binds;
    for (const auto& piece : pieces) {
        for (VkDeviceSize done = 0; done < piece.bytes;) {
            const auto position = piece.fileOffset + done;
            const auto index = position / ImportChunkBytes;
            const auto within = position - index * ImportChunkBytes;
            const auto size = std::min<VkDeviceSize>(ImportChunkBytes - within, piece.bytes - done);
            const char* step = nullptr;
            VkResult failure = VK_SUCCESS;
            auto chunk = importChunk(context, file, index * ImportChunkBytes, requirements.memoryTypeBits, step, failure);
            if (chunk == nullptr) fail(step, failure);
            if (((requirements.memoryTypeBits >> chunk->memoryType) & 1u) == 0) fail("the memory type of a chunk import", VK_ERROR_FORMAT_NOT_SUPPORTED);
            binds.push_back({piece.resource + done, size, chunk->memory, within, 0});
            chunks->push_back(std::move(chunk));
            done += size;
        }
    }
    const VkSparseBufferMemoryBindInfo bufferBinds{buffer, static_cast<std::uint32_t>(binds.size()), binds.data()};
    VkBindSparseInfo bind{VK_STRUCTURE_TYPE_BIND_SPARSE_INFO};
    bind.bufferBindCount = 1;
    bind.pBufferBinds = &bufferBinds;
    const VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence = VK_NULL_HANDLE;
    if (const auto result = context.Function<PFN_vkCreateFence>("vkCreateFence")(context.device, &fenceInfo, nullptr, &fence); result != VK_SUCCESS) fail("vkCreateFence", result);
    VkResult bound = VK_SUCCESS;
    VkResult waited = VK_SUCCESS;
    {
        std::unique_lock<std::mutex> queueLock;
        if (ownQueue) queueLock = std::unique_lock(*context.sparseQueueMutex);
        const QueueAccess access(ownQueue ? VK_NULL_HANDLE : context.queue);
        bound = context.Function<PFN_vkQueueBindSparse>("vkQueueBindSparse")(ownQueue ? context.sparseQueue : context.queue, 1, &bind, fence);
        if (bound == VK_SUCCESS) waited = context.Function<PFN_vkWaitForFences>("vkWaitForFences")(context.device, 1, &fence, VK_TRUE, UINT64_MAX);
    }
    context.Function<PFN_vkDestroyFence>("vkDestroyFence")(context.device, fence, nullptr);
    if (bound != VK_SUCCESS) fail("vkQueueBindSparse", bound);
    if (waited != VK_SUCCESS) fail("vkWaitForFences", waited);
    const VkBufferDeviceAddressInfo addressInfo{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, nullptr, buffer};
    const auto address = context.Function<PFN_vkGetBufferDeviceAddressKHR>("vkGetBufferDeviceAddressKHR")(context.device, &addressInfo);
    if (address == 0) fail("vkGetBufferDeviceAddressKHR", VK_ERROR_UNKNOWN);
    entry.buffer = buffer;
    entry.memory = VK_NULL_HANDLE;
    entry.address = address + lead;
    entry.chunk = std::move(chunks);
    entry.dmaBuf = true;
    entry.lead = lead;
    return true;
}
#endif

#ifndef _WIN32
// The shared-backing resolver hands out a duplicated descriptor, so this function owns it on every
// exit. Neither import path below consumes it: a udmabuf holds its own reference to the memfd, so
// without closing the duplicate here every imported buffer leaks one descriptor.
const char* createBackingImport(const Context& context, HostImport& entry, int file, const GuestArena::SharedBackingRun* runs, std::size_t count, VkResult& failure) {
    bool fits = false;
    VkResult chunkFailure = VK_SUCCESS;
    OwnedDescriptor owned(file);
    if (count == 1 && createChunkedDmaBufImport(context, entry, owned.file, runs[0].offset, fits, chunkFailure) == nullptr && fits) return nullptr;
    if ((count > 1 || !fits) && createSparseDmaBufImport(context, entry, owned.file, std::span<const GuestArena::SharedBackingRun>(runs, count))) return nullptr;
    return createDmaBufImport(context, entry, owned.Release(), std::span<const GuestArena::SharedBackingRun>(runs, count), failure);
}

bool resolveBackingRuns(std::uint64_t rangeBase, std::uint64_t rangeBytes, int& file, std::array<GuestArena::SharedBackingRun, DmaBufRunLimit>& runs, std::size_t& count) {
    const auto base = static_cast<std::uintptr_t>(rangeBase);
    const auto bytes = static_cast<std::size_t>(rangeBytes);
    if (GuestArena::GuestArenaSharedBackingRuns_nid_postfix(base, bytes, &file, runs.data(), runs.size(), &count)) return true;
    std::uint64_t offset = 0;
    if (!GuestArena::GuestArenaSharedBacking_nid_postfix(base, bytes, &file, &offset)) return false;
    runs[0] = GuestArena::SharedBackingRun{offset, bytes};
    count = 1;
    return true;
}

bool resolveBackingRuns(const HostImport& entry, int& file, std::array<GuestArena::SharedBackingRun, DmaBufRunLimit>& runs, std::size_t& count) {
    return resolveBackingRuns(entry.base, entry.bytes, file, runs, count);
}

bool sharedBacked(const Context& context, std::uint64_t base, std::uint64_t bytes) {
    if (!context.dmaBufImport) return false;
    int file = -1;
    std::array<GuestArena::SharedBackingRun, DmaBufRunLimit> runs{};
    std::size_t count = 0;
    if (!resolveBackingRuns(base, bytes, file, runs, count)) return false;
    OwnedDescriptor owned(file);
    return true;
}

const char* createSharedBackingImport(const Context& context, HostImport& entry, VkResult& failure) {
    int file = -1;
    std::array<GuestArena::SharedBackingRun, DmaBufRunLimit> runs{};
    std::size_t count = 0;
    if (resolveBackingRuns(entry, file, runs, count)) return createBackingImport(context, entry, file, runs.data(), count, failure);
    failure = VK_ERROR_INVALID_EXTERNAL_HANDLE;
    return "shared backing runs";
}
#endif

const char* createImport(const Context& context, HostImport& entry, VkResult& failure, bool dmaBufFallback) {
    const char* step = createHostPointerImport(context, entry, failure);
#ifndef _WIN32
    if (step != nullptr && dmaBufFallback && context.dmaBufImport) step = createSharedBackingImport(context, entry, failure);
#else
    static_cast<void>(dmaBufFallback);
#endif
    return step;
}

#ifndef _WIN32
enum class ImportWatchRequest : std::uint8_t { Probe, Watch, Unwatch };

ImportWatchRequest importWatchRequest() {
    static const auto request = [] {
        const char* value = std::getenv("APS5_WRITE_WATCH_IMPORTS");
        if (value == nullptr || std::strcmp(value, "probe") == 0) return ImportWatchRequest::Probe;
        if (std::strcmp(value, "watch") == 0) return ImportWatchRequest::Watch;
        if (std::strcmp(value, "unwatch") == 0) return ImportWatchRequest::Unwatch;
        throw std::runtime_error(std::string("APS5_WRITE_WATCH_IMPORTS=") + value + ": expected probe, watch or unwatch");
    }();
    return request;
}
#endif

bool importsStale(const Context& context, const HostImports& state);

constexpr std::uint64_t settleFloorBytes = 0x100000;
constexpr std::uint64_t writeWatchBlockBytes = 0x10000;
#ifdef _WIN32
constexpr std::uint64_t settleBlockBytes = writeWatchBlockBytes;
constexpr std::uint64_t settlePageBytes = 0x1000;
std::uint64_t PrivateSettleFloorBytes() {
    static const std::uint64_t bytes = [] {
        const char* text = std::getenv("APS5_SETTLE_FLOOR_KIB");
        return text != nullptr ? std::strtoull(text, nullptr, 10) << 10u : settleBlockBytes + 1;
    }();
    return bytes;
}
constexpr auto settlePollPeriod = std::chrono::microseconds(100);
std::atomic<bool> deferredSettles{std::getenv("APS5_NO_DEFERRED_SETTLES") == nullptr};
#endif

ImportSettle& settleFor(const Context& context, HostImports& state) {
    auto& settle = state.settles[context.device];
    settle.destroyFence = context.Function<PFN_vkDestroyFence>("vkDestroyFence");
    settle.settleDestroyBuffer = context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer");
    settle.settleFreeMemory = context.Function<PFN_vkFreeMemory>("vkFreeMemory");
#ifdef _WIN32
    settle.waitForFences = context.Function<PFN_vkWaitForFences>("vkWaitForFences");
#endif
    return settle;
}

std::atomic<std::uint64_t> settledImports{0};

const char* settleImport(const Context& context, HostImports& state, const HostImport& entry, VkResult& result) {
    std::unique_lock queueLock(*context.settleQueueMutex);
    auto& settle = settleFor(context, state);
    if (settle.settleTarget == VK_NULL_HANDLE) {
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = 256;
        info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        if ((result = context.Function<PFN_vkCreateBuffer>("vkCreateBuffer")(context.device, &info, nullptr, &settle.settleTarget)) != VK_SUCCESS) {
            settle.settleTarget = VK_NULL_HANDLE;
            return "vkCreateBuffer (settle)";
        }
        VkMemoryRequirements requirements{};
        context.Function<PFN_vkGetBufferMemoryRequirements>("vkGetBufferMemoryRequirements")(context.device, settle.settleTarget, &requirements);
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = static_cast<std::uint32_t>(std::countr_zero(requirements.memoryTypeBits));
        if ((result = MemoryAccounting::Allocate(context, allocation, "host import settle", &settle.settleMemory)) != VK_SUCCESS || (result = context.Function<PFN_vkBindBufferMemory>("vkBindBufferMemory")(context.device, settle.settleTarget, settle.settleMemory, 0)) != VK_SUCCESS) {
            context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")(context.device, settle.settleTarget, nullptr);
            if (settle.settleMemory != VK_NULL_HANDLE) MemoryAccounting::Free(context, settle.settleMemory);
            settle.settleTarget = VK_NULL_HANDLE;
            settle.settleMemory = VK_NULL_HANDLE;
            return "the settle target";
        }
        VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocate.commandPool = context.settlePool;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 1;
        if ((result = context.Function<PFN_vkAllocateCommandBuffers>("vkAllocateCommandBuffers")(context.device, &allocate, &settle.settleCommands)) != VK_SUCCESS) {
            settle.settleCommands = VK_NULL_HANDLE;
            return "vkAllocateCommandBuffers (settle)";
        }
        const VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if ((result = context.Function<PFN_vkCreateFence>("vkCreateFence")(context.device, &fenceInfo, nullptr, &settle.settleFence)) != VK_SUCCESS) {
            settle.settleFence = VK_NULL_HANDLE;
            return "vkCreateFence (settle)";
        }
    }
    if (settle.settleCommands == VK_NULL_HANDLE || settle.settleFence == VK_NULL_HANDLE) return "the settle commands";
    VkBuffer source = entry.buffer;
    VkBuffer alias = VK_NULL_HANDLE;
    const auto run = [&]() -> const char* {
#ifdef _WIN32
        if (context.settleFamily != context.queueFamily) {
            VkExternalMemoryBufferCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO};
            external.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
            VkBufferCreateInfo aliasInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, &external};
            aliasInfo.size = std::min<VkDeviceSize>(entry.bytes, 65536);
            aliasInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            if ((result = context.Function<PFN_vkCreateBuffer>("vkCreateBuffer")(context.device, &aliasInfo, nullptr, &alias)) != VK_SUCCESS) return "vkCreateBuffer (settle alias)";
            if ((result = context.Function<PFN_vkBindBufferMemory>("vkBindBufferMemory")(context.device, alias, entry.memory, 0)) != VK_SUCCESS) return "vkBindBufferMemory (settle alias)";
            source = alias;
        }
#endif
        if ((result = context.Function<PFN_vkResetFences>("vkResetFences")(context.device, 1, &settle.settleFence)) != VK_SUCCESS) return "vkResetFences (settle)";
        if ((result = context.Function<PFN_vkResetCommandBuffer>("vkResetCommandBuffer")(settle.settleCommands, 0)) != VK_SUCCESS) return "vkResetCommandBuffer (settle)";
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if ((result = context.Function<PFN_vkBeginCommandBuffer>("vkBeginCommandBuffer")(settle.settleCommands, &begin)) != VK_SUCCESS) return "vkBeginCommandBuffer (settle)";
        const VkBufferCopy region{0, 0, 4};
        context.Function<PFN_vkCmdCopyBuffer>("vkCmdCopyBuffer")(settle.settleCommands, source, settle.settleTarget, 1, &region);
        if ((result = context.Function<PFN_vkEndCommandBuffer>("vkEndCommandBuffer")(settle.settleCommands)) != VK_SUCCESS) return "vkEndCommandBuffer (settle)";
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &settle.settleCommands;
        if ((result = context.Function<PFN_vkQueueSubmit>("vkQueueSubmit")(context.settleQueue, 1, &submit, settle.settleFence)) != VK_SUCCESS) return "vkQueueSubmit (settle)";
#ifdef _WIN32
        ++state.settlesWaited;
#endif
        if ((result = context.Function<PFN_vkWaitForFences>("vkWaitForFences")(context.device, 1, &settle.settleFence, VK_TRUE, 10'000'000'000ull)) != VK_SUCCESS) return "vkWaitForFences (settle)";
        return nullptr;
    };
    const char* step = run();
    if (step != nullptr) {
        const VkResult idle = context.Function<PFN_vkQueueWaitIdle>("vkQueueWaitIdle")(context.settleQueue);
        if (result != VK_ERROR_DEVICE_LOST && idle == VK_ERROR_DEVICE_LOST) {
            result = idle;
            step = "vkQueueWaitIdle (settle)";
        }
    }
    if (alias != VK_NULL_HANDLE) context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")(context.device, alias, nullptr);
    if (step == nullptr) settledImports.fetch_add(1, std::memory_order_relaxed);
    return step;
}

#ifdef _WIN32
const char* prepareSettleBatch(const Context& context, ImportSettle& settle, SettleBatch& batch, VkResult& result) {
    if (settle.batchTarget == VK_NULL_HANDLE) {
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = VkDeviceSize{settleBatchCount} * settleBatchCopies * 4u;
        info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        if ((result = context.Function<PFN_vkCreateBuffer>("vkCreateBuffer")(context.device, &info, nullptr, &settle.batchTarget)) != VK_SUCCESS) {
            settle.batchTarget = VK_NULL_HANDLE;
            return "vkCreateBuffer (settle batch)";
        }
        VkMemoryRequirements requirements{};
        context.Function<PFN_vkGetBufferMemoryRequirements>("vkGetBufferMemoryRequirements")(context.device, settle.batchTarget, &requirements);
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = static_cast<std::uint32_t>(std::countr_zero(requirements.memoryTypeBits));
        if ((result = MemoryAccounting::Allocate(context, allocation, "host import batch", &settle.batchMemory)) != VK_SUCCESS || (result = context.Function<PFN_vkBindBufferMemory>("vkBindBufferMemory")(context.device, settle.batchTarget, settle.batchMemory, 0)) != VK_SUCCESS) {
            context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")(context.device, settle.batchTarget, nullptr);
            if (settle.batchMemory != VK_NULL_HANDLE) MemoryAccounting::Free(context, settle.batchMemory);
            settle.batchTarget = VK_NULL_HANDLE;
            settle.batchMemory = VK_NULL_HANDLE;
            return "the settle batch target";
        }
    }
    if (batch.commands == VK_NULL_HANDLE) {
        VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocate.commandPool = context.pool;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 1;
        if ((result = context.Function<PFN_vkAllocateCommandBuffers>("vkAllocateCommandBuffers")(context.device, &allocate, &batch.commands)) != VK_SUCCESS) {
            batch.commands = VK_NULL_HANDLE;
            return "vkAllocateCommandBuffers (settle batch)";
        }
    }
    if (batch.fence == VK_NULL_HANDLE) {
        const VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if ((result = context.Function<PFN_vkCreateFence>("vkCreateFence")(context.device, &fenceInfo, nullptr, &batch.fence)) != VK_SUCCESS) {
            batch.fence = VK_NULL_HANDLE;
            return "vkCreateFence (settle batch)";
        }
    }
    return nullptr;
}

void forgetFailedSettle(HostImports& state, std::uint64_t base) {
    state.pendingSettles.erase(base);
    if (const auto import = state.imports.find(base); import != state.imports.end() && import->second.unwatched) import->second.settleOnDemand = true;
}

void dropWantedSettles(HostImports& state) {
    for (const auto base : state.settleWanted) {
        if (const auto settle = state.pendingSettles.find(base); settle != state.pendingSettles.end() && settle->second.phase == SettlePhase::Wanted) forgetFailedSettle(state, base);
    }
    state.settleWanted.clear();
}

void submitSettleBatch(const Context& context, HostImports& state) {
    if (state.settleWanted.empty()) return;
    auto& deviceSettle = settleFor(context, state);
    const auto free = std::find_if(deviceSettle.batches.begin(), deviceSettle.batches.end(), [](const SettleBatch& batch) { return !batch.busy; });
    if (free == deviceSettle.batches.end()) return;
    const auto index = static_cast<std::size_t>(free - deviceSettle.batches.begin());
    auto& batch = *free;
    std::unique_lock queueLock(*context.settleQueueMutex);
    VkResult result = VK_SUCCESS;
    const auto destroyBuffer = context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer");
    const auto fail = [&](const char* step) {
        for (const auto alias : batch.aliases) destroyBuffer(context.device, alias, nullptr);
        batch.aliases.clear();
        for (const auto base : batch.bases) forgetFailedSettle(state, base);
        batch.bases.clear();
        dropWantedSettles(state);
        std::fprintf(stderr, "[gpu] settling host imports under %llu KiB without waiting failed at %s (%d); they stay compared\n", static_cast<unsigned long long>(PrivateSettleFloorBytes() >> 10u), step, static_cast<int>(result));
    };
    if (const char* step = prepareSettleBatch(context, deviceSettle, batch, result)) return fail(step);
    if ((result = context.Function<PFN_vkResetFences>("vkResetFences")(context.device, 1, &batch.fence)) != VK_SUCCESS) return fail("vkResetFences (settle batch)");
    if ((result = context.Function<PFN_vkResetCommandBuffer>("vkResetCommandBuffer")(batch.commands, 0)) != VK_SUCCESS) return fail("vkResetCommandBuffer (settle batch)");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if ((result = context.Function<PFN_vkBeginCommandBuffer>("vkBeginCommandBuffer")(batch.commands, &begin)) != VK_SUCCESS) return fail("vkBeginCommandBuffer (settle batch)");
    const auto copy = context.Resolved(&DeviceFunctions::cmdCopyBuffer, "vkCmdCopyBuffer");
    RecordMemoryBarrier(context, batch.commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
    std::size_t consumed = 0;
    for (; consumed < state.settleWanted.size() && batch.bases.size() < settleBatchCopies; ++consumed) {
        const auto base = state.settleWanted[consumed];
        const auto settle = state.pendingSettles.find(base);
        if (settle == state.pendingSettles.end() || settle->second.phase != SettlePhase::Wanted) continue;
        const auto import = state.imports.find(base);
        if (import == state.imports.end() || !import->second.unwatched) {
            state.pendingSettles.erase(settle);
            continue;
        }
        const VkBufferCopy region{0, (VkDeviceSize{index} * settleBatchCopies + batch.bases.size()) * 4u, 4};
        copy(batch.commands, import->second.buffer, deviceSettle.batchTarget, 1, &region);
        settle->second = PendingSettle{SettlePhase::Submitted, index, context.device};
        batch.bases.push_back(base);
    }
    state.settleWanted.erase(state.settleWanted.begin(), state.settleWanted.begin() + static_cast<std::ptrdiff_t>(consumed));
    RecordMemoryBarrier(context, batch.commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_WRITE_BIT);
    if ((result = context.Function<PFN_vkEndCommandBuffer>("vkEndCommandBuffer")(batch.commands)) != VK_SUCCESS) return fail("vkEndCommandBuffer (settle batch)");
    if (batch.bases.empty()) return;
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &batch.commands;
    {
        const QueueAccess access(context.queue);
        result = context.Function<PFN_vkQueueSubmit>("vkQueueSubmit")(context.queue, 1, &submit, batch.fence);
    }
    if (result != VK_SUCCESS) return fail("vkQueueSubmit (settle batch)");
    batch.busy = true;
    state.settlesSubmitted += batch.bases.size();
}

void reapSettleBatches(const Context& context, HostImports& state) {
    const auto found = state.settles.find(context.device);
    if (found == state.settles.end()) return;
    auto& deviceSettle = found->second;
    const auto status = context.Resolved(&DeviceFunctions::getFenceStatus, "vkGetFenceStatus");
    for (std::size_t index = 0; index < deviceSettle.batches.size(); ++index) {
        auto& batch = deviceSettle.batches[index];
        if (!batch.busy) continue;
        const auto result = status(context.device, batch.fence);
        if (result == VK_NOT_READY) continue;
        for (const auto base : batch.bases) {
            const auto settle = state.pendingSettles.find(base);
            if (settle == state.pendingSettles.end() || settle->second.phase != SettlePhase::Submitted || settle->second.batch != index || settle->second.device != context.device) continue;
            if (result != VK_SUCCESS) {
                forgetFailedSettle(state, base);
                continue;
            }
            settle->second.phase = SettlePhase::Settled;
            state.settleReady.push_back(base);
        }
        for (const auto alias : batch.aliases) deviceSettle.settleDestroyBuffer(context.device, alias, nullptr);
        batch.aliases.clear();
        batch.retired.clear();
        batch.bases.clear();
        batch.busy = false;
    }
}

bool comparedImportShares(const HostImports& state, std::uint64_t own, std::uint64_t begin, std::uint64_t end) {
    const auto shares = [&](const HostImport& entry) { return entry.unwatched && entry.memoryBase < end && begin < entry.memoryBase + entry.pinnedBytes; };
    for (const auto& [base, entry] : state.imports) {
        if (base != own && shares(entry)) return true;
    }
    for (const auto& [device, list] : state.parked) {
        for (const auto& retired : list) {
            if (shares(retired->node.mapped())) return true;
        }
    }
    return false;
}

void rewatchSettledImports(HostImports& state) {
    if (state.settleReady.empty()) return;
    std::vector<std::uint64_t> bases;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    for (const auto base : state.settleReady) {
        const auto settle = state.pendingSettles.find(base);
        if (settle == state.pendingSettles.end() || settle->second.phase != SettlePhase::Settled) continue;
        state.pendingSettles.erase(settle);
        const auto import = state.imports.find(base);
        if (import == state.imports.end() || !import->second.unwatched) continue;
        const auto first = base & ~(settleBlockBytes - 1);
        const auto stop = (base + import->second.bytes + settleBlockBytes - 1) & ~(settleBlockBytes - 1);
        if ((first != base || stop != base + import->second.bytes) && comparedImportShares(state, base, first, stop)) continue;
        const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> span{{{first, stop}}};
        if (MultisampleDccUnwatchLocksGpu(span)) {
            ++state.settlesKeptCompared;
            continue;
        }
        static const bool keepUnderImages = std::getenv("APS5_NO_REWATCH_UNDER_IMAGES") != nullptr;
        if (keepUnderImages && StorageTexture::AnyLiveOverlaps(span)) {
            ++state.settlesKeptCompared;
            continue;
        }
        if (DepthSurfacePendingResultsOverlap(first, stop - first)) {
            ++state.settlesKeptCompared;
            continue;
        }
        bases.push_back(base);
        ranges.emplace_back(base & ~(settlePageBytes - 1), (base + import->second.bytes + settlePageBytes - 1) & ~(settlePageBytes - 1));
    }
    state.settleReady.clear();
    if (ranges.empty()) return;
    GuestMemory::RewatchSettled(ranges);
    for (const auto base : bases) {
        const auto import = state.imports.find(base);
        if (import == state.imports.end() || !GuestMemory::Watched(base, static_cast<std::size_t>(import->second.bytes))) continue;
        import->second.unwatched = false;
        ++state.settlesRewatched;
    }
}

void settleUnwatchedImports(const Context& context, HostImports& state) {
    if (state.pendingSettles.empty() || importsStale(context, state) || context.settleQueue == VK_NULL_HANDLE || context.settleQueueMutex == nullptr || !GuestMemory::GpuMutex().HeldByThisThread()) return;
    const auto now = std::chrono::steady_clock::now();
    if (now - state.settlePolled < settlePollPeriod) return;
    state.settlePolled = now;
    reapSettleBatches(context, state);
    rewatchSettledImports(state);
    submitSettleBatch(context, state);
}

bool settleImportsNow(const Context& context, HostImports& state, std::uint64_t begin, std::uint64_t end) {
    if (context.settleQueue == VK_NULL_HANDLE || context.settleQueueMutex == nullptr || !GuestMemory::GpuMutex().HeldByThisThread()) return true;
    std::vector<std::uint64_t> needed;
    auto it = state.imports.lower_bound(begin);
    if (it != state.imports.begin()) --it;
    for (; it != state.imports.end() && it->first < end; ++it) {
        auto& entry = it->second;
        if (entry.base + entry.bytes <= begin || !entry.unwatched) continue;
        auto settle = state.pendingSettles.find(it->first);
        if (settle == state.pendingSettles.end()) {
            if (!entry.settleOnDemand || !deferredSettles.load(std::memory_order_relaxed)) continue;
            entry.settleOnDemand = false;
            settle = state.pendingSettles.insert_or_assign(it->first, PendingSettle{}).first;
        }
        if (settle->second.phase == SettlePhase::Wanted) {
            std::erase(state.settleWanted, it->first);
            state.settleWanted.insert(state.settleWanted.begin(), it->first);
        }
        needed.push_back(it->first);
    }
    if (needed.empty()) return true;
    auto& deviceSettle = settleFor(context, state);
    const auto wanted = [&] {
        return std::any_of(needed.begin(), needed.end(), [&](std::uint64_t base) {
            const auto settle = state.pendingSettles.find(base);
            return settle != state.pendingSettles.end() && settle->second.phase == SettlePhase::Wanted;
        });
    };
    while (wanted()) {
        if (std::all_of(deviceSettle.batches.begin(), deviceSettle.batches.end(), [](const SettleBatch& batch) { return batch.busy; })) {
            for (const auto& batch : deviceSettle.batches) waitSettleBatch(deviceSettle, context.device, batch);
            reapSettleBatches(context, state);
        }
        submitSettleBatch(context, state);
    }
    for (const auto base : needed) {
        const auto settle = state.pendingSettles.find(base);
        if (settle != state.pendingSettles.end() && settle->second.phase == SettlePhase::Submitted && settle->second.device == context.device) waitSettleBatch(deviceSettle, context.device, deviceSettle.batches[settle->second.batch]);
    }
    reapSettleBatches(context, state);
    rewatchSettledImports(state);
    return std::none_of(needed.begin(), needed.end(), [&](std::uint64_t base) {
        const auto import = state.imports.find(base);
        return import != state.imports.end() && import->second.settleOnDemand;
    });
}
#endif

#ifndef _WIN32
void decideSparseDmaBufCoherence(const Context& context, HostImports& state) {
    state.sparseDmaBufImportsCoherent = false;
    if (!context.dmaBufImport || !context.sparseBinding || !state.dmaBufImportsCoherent) return;
    const auto probe = ProbeDmaBufImportWriteProtection(context, true);
    if (probe.failure != nullptr) {
        std::fprintf(stderr, "[write-watch] sparse dma-buf coherence probe failed at %s (%d); sparse imports are disabled\n", probe.failure, static_cast<int>(probe.result));
        return;
    }
    state.sparseDmaBufImportsCoherent = probe.staleAfterFill == 0;
    std::fprintf(stderr, "[write-watch] sparse dma-buf imports are %sCPU-coherent (%u of %u pages stale after a GPU store); sparse imports are %s\n", state.sparseDmaBufImportsCoherent ? "" : "not ", probe.staleAfterFill, probe.pages, state.sparseDmaBufImportsCoherent ? "enabled" : "disabled");
}
#endif

void decideImportWatch(const Context& context, HostImports& state) {
    if (state.watchDevice == context.device) return;
    state.sparseDmaBufImportsCoherent = false;
#ifdef _WIN32
    state.watchDevice = context.device;
    state.unwatchImports = true;
    state.unwatchDmaBufImports = false;
    state.watchPrivateImports = false;
    state.dmaBufSelected = false;
    if (context.hostImportAlignment == 0 || !GuestMemory::WriteWatched()) return;
    if (context.settleQueue == VK_NULL_HANDLE || context.settleQueueMutex == nullptr) {
        std::fprintf(stderr, "[write-watch] Windows direct host imports use comparisons (no second queue to settle imports on); separate shared aliases retain guest write tracking\n");
        return;
    }
    const auto probe = ProbeImportWriteProtection(context);
    if (probe.failure != nullptr) {
        std::fprintf(stderr, "[write-watch] host imports of write-watched memory keep the write watch: unknown (probe failed at %s, %d); direct host imports use comparisons, separate shared aliases retain guest write tracking\n", probe.failure, static_cast<int>(probe.result));
        return;
    }
    state.watchPrivateImports = probe.writtenAfterSettle == 0 && probe.writtenAfterSubmit == 0 && probe.writtenAfterSecondSubmit == 0 && probe.writtenAfterFill == 0 && probe.writtenByCpu != 0;
    std::fprintf(stderr, "[write-watch] host imports of write-watched memory keep the write watch: %s (%u of %u scratch pages reported written at the import, %u by its 4-byte settle read, %u after it, %u after a full GPU read, %u after a second, %u after a GPU write, %u after a CPU store); direct host imports of private memory %s, separate shared aliases retain guest write tracking\n", state.watchPrivateImports ? "yes" : "no", probe.writtenAtImport, probe.pages, probe.writtenDuringSettle, probe.writtenAfterSettle, probe.writtenAfterSubmit, probe.writtenAfterSecondSubmit, probe.writtenAfterFill, probe.writtenByCpu, state.watchPrivateImports ? "are settled and stay watched" : "use comparisons");
#else
    const auto request = importWatchRequest();
    state.watchDevice = context.device;
    state.unwatchImports = false;
    state.unwatchDmaBufImports = false;
    state.dmaBufSelected = false;
    if (context.hostImportAlignment == 0) return;
    if (!GuestMemory::WriteWatched()) {
        // Without a write watch the write-protection probes cannot measure, but the dma-buf
        // coherence probe still runs: its stale measurement is a plain CPU read after a GPU
        // fill. Leaving it unmeasured kept dmaBufImportsCoherent at its default and skipped
        // the dma-buf fallback, which forced the copy path on these devices.
        if (context.dmaBufImport) {
            const auto dmaBuf = ProbeDmaBufImportWriteProtection(context);
            if (dmaBuf.failure != nullptr) {
                std::fprintf(stderr, "[write-watch] no write watch: host imports are compared; dma-buf coherence not measured (probe failed at %s, %d), dma-buf imports %s used\n", dmaBuf.failure, static_cast<int>(dmaBuf.result), state.dmaBufImportsCoherent ? "are" : "are not");
            } else {
                state.dmaBufImportsCoherent = dmaBuf.staleAfterFill == 0;
                std::fprintf(stderr, "[write-watch] no write watch: host imports are compared; dma-buf imports %s CPU-coherent (%u of %u pages stale after a GPU store over CPU writes)\n", state.dmaBufImportsCoherent ? "are" : "are not", dmaBuf.staleAfterFill, dmaBuf.pages);
            }
        }
        decideSparseDmaBufCoherence(context, state);
        return;
    }
    if (request == ImportWatchRequest::Watch) {
        decideSparseDmaBufCoherence(context, state);
        std::fprintf(stderr, "[write-watch] host imports stay watched (APS5_WRITE_WATCH_IMPORTS=watch)\n");
        return;
    }
    if (request == ImportWatchRequest::Unwatch) {
        decideSparseDmaBufCoherence(context, state);
        state.unwatchImports = true;
        state.unwatchDmaBufImports = true;
        std::fprintf(stderr, "[write-watch] host imports are compared, not watched (APS5_WRITE_WATCH_IMPORTS=unwatch)\n");
        return;
    }
    const auto probe = context.hostPointerImport ? ProbeImportWriteProtection(context) : ImportProbe{};
    if (!context.hostPointerImport) {
        state.unwatchImports = true;
        std::fprintf(stderr, "[write-watch] no host pointer imports (the device has no VK_EXT_external_memory_host); only dma-buf imports are probed\n");
    } else if (probe.failure != nullptr) {
        state.unwatchImports = true;
        std::fprintf(stderr, "[write-watch] host imports resolve write protection: unknown (probe failed at %s, %d); imported ranges are compared\n", probe.failure, static_cast<int>(probe.result));
    } else {
        state.unwatchImports = probe.writtenAfterSubmit != 0 || probe.writtenAfterFill != 0;
        std::fprintf(stderr, "[write-watch] host imports resolve write protection: %s (%u of %u scratch pages written after a GPU read, %u after a GPU write, %u after the import); imported ranges %s\n", state.unwatchImports ? "yes" : "no", probe.writtenAfterSubmit, probe.pages, probe.writtenAfterFill, probe.writtenAtImport, state.unwatchImports ? "are compared" : "stay watched");
    }
    state.unwatchDmaBufImports = state.unwatchImports;
    if (!context.dmaBufImport) return;
    const auto dmaBuf = ProbeDmaBufImportWriteProtection(context);
    if (dmaBuf.failure != nullptr) {
        state.unwatchDmaBufImports = true;
        std::fprintf(stderr, "[write-watch] dma-buf imports keep write protection: unknown (probe failed at %s, %d); imported ranges are compared\n", dmaBuf.failure, static_cast<int>(dmaBuf.result));
        return;
    }
    state.unwatchDmaBufImports = dmaBuf.writtenAfterSubmit != 0 || dmaBuf.writtenAfterFill != 0 || dmaBuf.writtenByCpu == 0;
    state.dmaBufImportsCoherent = dmaBuf.staleAfterFill == 0;
    std::fprintf(stderr, "[write-watch] dma-buf imports keep write protection: %s (%u of %u scratch pages written after a GPU read, %u after a GPU write, %u after the import, %u seen after a CPU store, %u stale after a GPU store over CPU writes); imported ranges %s%s\n", state.unwatchDmaBufImports ? "no" : "yes", dmaBuf.writtenAfterSubmit, dmaBuf.pages, dmaBuf.writtenAfterFill, dmaBuf.writtenAtImport, dmaBuf.writtenByCpu, dmaBuf.staleAfterFill, state.unwatchDmaBufImports ? "are compared" : "stay watched", state.dmaBufImportsCoherent ? "" : "; dma-buf imports are not CPU-coherent and are not used");
    decideSparseDmaBufCoherence(context, state);
    state.dmaBufSelected = state.unwatchImports && !state.unwatchDmaBufImports && state.dmaBufImportsCoherent;
#endif
}

#ifdef _WIN32
bool settlesPrivateImports(const Context& context, const HostImports& state) {
    return state.watchPrivateImports && context.settleQueue != VK_NULL_HANDLE && context.settleQueueMutex != nullptr;
}
#endif

struct ImportWatching {
    bool settled = false;
    bool hostPointer = false;
    bool dmaBuf = false;
};

ImportWatching importWatching(const Context& context, HostImports& state, bool alias, bool writable, std::uint64_t bytes, bool needsWatch = false) {
    decideImportWatch(context, state);
#ifdef _WIN32
    const bool settled = !alias && settlesPrivateImports(context, state) && writable && (needsWatch || bytes >= PrivateSettleFloorBytes());
    const bool watched = alias || !state.unwatchImports || settled;
    return {settled, watched, watched};
#else
    static_cast<void>(alias);
    static_cast<void>(writable);
    static_cast<void>(bytes);
    static_cast<void>(needsWatch);
    return {false, !state.unwatchImports, !state.unwatchDmaBufImports};
#endif
}

#ifdef _WIN32
struct ImportPages {
    bool committed = true;
    bool writable = true;
    bool readOnly = true;
    bool shared = true;
    MEMORY_BASIC_INFORMATION refused{};
};

bool writableProtection(std::uint32_t protection) {
    protection &= 0xffu;
    return protection == PAGE_READWRITE || protection == PAGE_EXECUTE_READWRITE || protection == PAGE_WRITECOPY || protection == PAGE_EXECUTE_WRITECOPY;
}

bool committedPages(std::uint64_t address, MEMORY_BASIC_INFORMATION& info) {
    if (VirtualQuery(reinterpret_cast<const void*>(address), &info, sizeof(info)) == 0) return false;
    if (info.State != MEM_COMMIT) static_cast<void>(GuestArena::GuestArenaQuerySettled_nid_no_patch(address, &info));
    return info.State == MEM_COMMIT;
}

ImportPages importPages(std::uint64_t base, std::uint64_t bytes, bool opening = false) {
    ImportPages pages;
    for (std::uint64_t cursor = base; cursor < base + bytes;) {
        MEMORY_BASIC_INFORMATION info{};
        if (!committedPages(cursor, info) || (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) {
            pages.committed = false;
            return pages;
        }
        const auto protection = info.Protect & 0xffu;
        const bool pageWritable = (info.Type == MEM_PRIVATE || info.Type == MEM_IMAGE) && writableProtection(protection);
        const bool pageReadOnly = (info.Type != MEM_MAPPED || (info.AllocationProtect & 0xffu) == PAGE_READONLY) && (protection == PAGE_READONLY || protection == PAGE_EXECUTE_READ);
        if (!pageReadOnly) pages.readOnly = false;
        if (info.Type != MEM_MAPPED) pages.shared = false;
        if (info.Type != MEM_MAPPED && !pageWritable && !pageReadOnly && pages.refused.BaseAddress == nullptr) pages.refused = info;
        if (!pageWritable) pages.writable = false;
        if (opening && !pages.writable && !pages.shared) return pages;
        cursor = reinterpret_cast<std::uint64_t>(info.BaseAddress) + info.RegionSize;
    }
    return pages;
}
#endif

std::shared_ptr<const GuestAllocations::Range> leasedRangeOwner(const GuestAllocations::Lease& lease, std::uint64_t base) {
    const auto found = std::lower_bound(lease.begin(), lease.end(), base, [](const auto& range, std::uint64_t value) { return range->address < value; });
    return found != lease.end() && (*found)->address == base ? *found : nullptr;
}

std::shared_ptr<const GuestAllocations::Range> leasedRangeOwner(const GuestAllocations::Lease& lease, std::uint64_t begin, std::uint64_t end) {
    const auto found = std::upper_bound(lease.begin(), lease.end(), begin, [](std::uint64_t value, const auto& range) { return value < range->address; });
    if (found == lease.begin()) return nullptr;
    const auto& range = *std::prev(found);
    return begin >= range->address && end <= range->address + range->bytes ? range : nullptr;
}

struct ImportRun {
    std::uint64_t base = 0;
    std::uint64_t bytes = 0;
    std::vector<std::shared_ptr<const GuestAllocations::Range>> ranges;
};

bool importStaysWatched(const Context& context, HostImports& state, const ImportRun& run) {
    if (std::any_of(run.ranges.begin(), run.ranges.end(), [](const auto& range) { return !range->HostWritable(); })) return false;
    if (!GuestMemory::Watched(run.base, static_cast<std::size_t>(run.bytes))) return false;
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION first{};
    if (!importWatching(context, state, false, true, run.bytes, true).hostPointer && (VirtualQuery(reinterpret_cast<const void*>(run.base), &first, sizeof(first)) == 0 || first.Type != MEM_MAPPED)) return false;
    const auto pages = importPages(run.base, run.bytes, true);
    if (!pages.committed || (!pages.writable && !pages.shared)) return false;
    return importWatching(context, state, !pages.writable, pages.writable, run.bytes, true).hostPointer;
#else
    const auto watching = importWatching(context, state, false, true, run.bytes);
    return sharedBacked(context, run.base, run.bytes) ? watching.dmaBuf && (watching.hostPointer || state.dmaBufSelected) : watching.hostPointer;
#endif
}

bool sameAccess(const GuestAllocations::Range& before, const GuestAllocations::Range& after) {
    return before.HostReadable() && after.HostReadable() && before.readable == after.readable && before.writable == after.writable && before.gpu == after.gpu && before.HostWritable() == after.HostWritable();
}

bool continuesRun(const GuestAllocations::Range& before, const GuestAllocations::Range& after) {
    return before.address + before.bytes == after.address && sameAccess(before, after);
}

std::size_t leasedIndexContaining(const GuestAllocations::Lease& lease, std::uint64_t address) {
    const auto found = std::upper_bound(lease.begin(), lease.end(), address, [](std::uint64_t value, const auto& range) { return value < range->address; });
    if (found == lease.begin()) return lease.size();
    const auto index = static_cast<std::size_t>(std::prev(found) - lease.begin());
    const auto& range = *lease[index];
    return range.HostReadable() && address < range.address + range.bytes ? index : lease.size();
}

std::atomic<std::uint64_t> importWindow{0};

ImportRun leasedRun(const GuestAllocations::Lease& lease, std::size_t first, std::size_t last) {
    ImportRun run{lease[first]->address, lease[last]->address + lease[last]->bytes - lease[first]->address, {}};
    run.ranges.assign(lease.begin() + static_cast<std::ptrdiff_t>(first), lease.begin() + static_cast<std::ptrdiff_t>(last) + 1);
    return run;
}

template<typename Remembered>
const Remembered* rememberedRun(const std::map<std::pair<std::uint64_t, std::uint64_t>, Remembered>& runs, const GuestAllocations::Lease& lease, std::size_t first, std::size_t last) {
    const auto base = lease[first]->address;
    const auto found = runs.find({base, lease[last]->address + lease[last]->bytes - base});
    if (found == runs.end() || found->second.ranges.size() != last - first + 1) return nullptr;
    for (std::size_t index = first; index <= last; ++index) {
        const auto& remembered = found->second.ranges[index - first];
        if (remembered.owner_before(lease[index]) || lease[index].owner_before(remembered)) return nullptr;
    }
    return &found->second;
}

bool stillRefused(const HostImports& state, const ImportRefusal* refusal, std::uint64_t budget) {
    return refusal != nullptr && budget != 0 && budget <= refusal->budget && pinnedTotal(state) >= refusal->pinnedBytes;
}

struct RunBounds {
    std::size_t first = 0;
    std::size_t last = 0;
    bool found = false;
};

std::pair<std::size_t, std::size_t> walkRun(const GuestAllocations::Lease& lease, std::size_t index, std::uint64_t low, std::uint64_t high) {
    auto first = index;
    while (first > 0 && lease[first - 1]->address >= low && continuesRun(*lease[first - 1], *lease[first])) --first;
    auto last = index;
    while (last + 1 < lease.size() && lease[last + 1]->address + lease[last + 1]->bytes <= high && continuesRun(*lease[last], *lease[last + 1])) ++last;
    return {first, last};
}

std::pair<std::size_t, std::size_t> continuedRun(const GuestAllocations::Lease& lease, std::size_t index, std::uint64_t window, std::uint64_t low, std::uint64_t high) {
    static const bool memo = std::getenv("APS5_NO_RUN_MEMO") == nullptr;
    if (!memo) return walkRun(lease, index, low, high);
    struct Memo {
        std::weak_ptr<const GuestAllocations::RangeList> snapshot;
        std::size_t index = 0;
        std::uint64_t window = 0;
        std::uint64_t low = 0;
        std::pair<std::size_t, std::size_t> run;
    };
    struct MemoStorage {};
    auto& memos = HostThreadLocal<std::array<Memo, 1024>, MemoStorage>();
    const auto& snapshot = lease.Snapshot();
    const auto block = window != 0 ? low / window : 0;
    const auto slot = (reinterpret_cast<std::uintptr_t>(snapshot.get()) / 16u ^ index * 0x9e3779b1u ^ block * 0x85ebca6bu) % memos.size();
    auto& entry = memos[slot];
    if (!entry.snapshot.owner_before(snapshot) && !snapshot.owner_before(entry.snapshot) && entry.index == index && entry.window == window && entry.low == low) return entry.run;
    entry = Memo{snapshot, index, window, low, walkRun(lease, index, low, high)};
    return entry.run;
}

bool joinedWithin(const HostImports& state, std::uint64_t begin, std::uint64_t end) {
    auto it = state.imports.lower_bound(begin);
    if (it != state.imports.begin() && std::prev(it)->second.joined && std::prev(it)->first + std::prev(it)->second.bytes > begin) return true;
    for (; it != state.imports.end() && it->first < end; ++it) {
        if (it->second.joined) return true;
    }
    return false;
}

RunBounds importRunBounds(const GuestAllocations::Lease& lease, std::uint64_t address, std::uint64_t largest = std::numeric_limits<std::uint64_t>::max(), std::uint64_t budget = 0) {
    const auto index = leasedIndexContaining(lease, address);
    if (index == lease.size()) return {};
    const RunBounds single{index, index, true};
    const auto& containing = *lease[index];
    const auto& state = Imports();
    const auto window = importWindow.load(std::memory_order_relaxed);
    std::uint64_t low = 0;
    std::uint64_t high = std::numeric_limits<std::uint64_t>::max();
    if (window != 0) {
        low = address / window * window;
        high = low + window;
        if (containing.address < low || containing.address + containing.bytes > high) return single;
    }
    const auto [first, last] = continuedRun(lease, index, window, low, high);
    const auto skipped = [&](std::size_t from, std::size_t to) { return rememberedRun(state.failedBlocks, lease, from, to) != nullptr || stillRefused(state, rememberedRun(state.refusals, lease, from, to), budget); };
    if (window == 0) return first == last || lease[last]->address + lease[last]->bytes - lease[first]->address > largest || skipped(first, last) ? single : RunBounds{first, last, true};
    const auto bounding = [&](std::size_t from, std::size_t to, std::uint64_t value, bool start) {
        const auto found = std::lower_bound(lease.begin() + static_cast<std::ptrdiff_t>(from), lease.begin() + static_cast<std::ptrdiff_t>(to) + 1, value, [start](const auto& range, std::uint64_t wanted) { return (start ? range->address : range->address + range->bytes) < wanted; });
        const auto position = static_cast<std::size_t>(found - lease.begin());
        return position <= to && (start ? (*found)->address : (*found)->address + (*found)->bytes) == value ? position : lease.size();
    };
    for (auto size = window; size >= containing.bytes; size /= 2) {
        if (size > largest) continue;
        const auto blockLow = address / size * size;
        const auto blockHigh = blockLow + size;
        if (containing.address < blockLow || containing.address + containing.bytes > blockHigh) break;
        if (blockLow < lease[first]->address || blockHigh > lease[last]->address + lease[last]->bytes) continue;
        const auto blockFirst = bounding(first, index, blockLow, true);
        const auto blockLast = bounding(index, last, blockHigh, false);
        if (blockFirst == lease.size() || blockLast == lease.size()) continue;
        if (blockFirst == blockLast) break;
        if (skipped(blockFirst, blockLast) || joinedWithin(state, blockLow, blockHigh)) continue;
        return {blockFirst, blockLast, true};
    }
    return single;
}

ImportRun importRun(const GuestAllocations::Lease& lease, std::uint64_t address, std::uint64_t largest = std::numeric_limits<std::uint64_t>::max(), std::uint64_t budget = 0) {
    const auto bounds = importRunBounds(lease, address, largest, budget);
    return bounds.found ? leasedRun(lease, bounds.first, bounds.last) : ImportRun{};
}

template<typename Entry>
bool sameRun(const Entry& entry, const GuestAllocations::Lease& lease, const RunBounds& bounds) {
    if (!bounds.found || lease[bounds.first]->address != entry.base || lease[bounds.last]->address + lease[bounds.last]->bytes - entry.base != entry.bytes || bounds.last - bounds.first + 1 != entry.ranges.size()) return false;
    for (std::size_t index = 0; index < entry.ranges.size(); ++index) {
        if (entry.ranges[index].owner_before(lease[bounds.first + index]) || lease[bounds.first + index].owner_before(entry.ranges[index])) return false;
    }
    return true;
}

ImportRun exactRun(const GuestAllocations::Lease& lease, std::uint64_t base, std::uint64_t bytes) {
    const auto first = leasedIndexContaining(lease, base);
    if (first == lease.size() || lease[first]->address != base) return {};
    auto last = first;
    while (lease[last]->address + lease[last]->bytes < base + bytes) {
        if (last + 1 == lease.size() || !continuesRun(*lease[last], *lease[last + 1])) return {};
        ++last;
    }
    return lease[last]->address + lease[last]->bytes == base + bytes ? leasedRun(lease, first, last) : ImportRun{};
}

bool runCovers(const GuestAllocations::Lease& lease, std::uint64_t begin, std::uint64_t end) {
    const auto bounds = importRunBounds(lease, begin);
    return bounds.found && end <= lease[bounds.last]->address + lease[bounds.last]->bytes;
}

ImportRun crossedRun(const GuestAllocations::Lease& lease, std::uint64_t begin, std::uint64_t end) {
    auto last = leasedIndexContaining(lease, begin);
    if (last == lease.size()) return {};
    const auto first = last;
    while (lease[last]->address + lease[last]->bytes < end) {
        if (last + 1 == lease.size() || !continuesRun(*lease[last], *lease[last + 1])) return {};
        ++last;
    }
    if (first == last) return {};
    ImportRun run{lease[first]->address, lease[last]->address + lease[last]->bytes - lease[first]->address, {}};
    run.ranges.assign(lease.begin() + static_cast<std::ptrdiff_t>(first), lease.begin() + static_cast<std::ptrdiff_t>(last) + 1);
    return run;
}

ImportRun joinedRun(const GuestAllocations::Lease& lease, std::uint64_t begin, std::uint64_t end, bool straddling = false) {
    const auto window = importWindow.load(std::memory_order_relaxed);
    if (window == 0) return {};
    auto run = crossedRun(lease, begin, end);
    if (run.ranges.empty()) return run;
    if (std::all_of(run.ranges.begin(), run.ranges.end(), [window](const auto& range) { return range->bytes > window; })) return run;
    if (begin == run.base) return run;
    if (run.ranges.front()->bytes > window && run.bytes - run.ranges.front()->bytes <= window) return run;
    if (straddling && run.ranges.front()->bytes <= window && run.bytes <= end - begin + 2 * window) return run;
    return {};
}

bool joinedCovers(const GuestAllocations::Lease& lease, std::uint64_t begin, std::uint64_t end) {
    return !crossedRun(lease, begin, end).ranges.empty();
}

template<typename Entry>
bool sameRun(const Entry& entry, const ImportRun& run) {
    if (run.base != entry.base || run.bytes != entry.bytes || run.ranges.size() != entry.ranges.size()) return false;
    for (std::size_t index = 0; index < run.ranges.size(); ++index) {
        if (entry.ranges[index].owner_before(run.ranges[index]) || run.ranges[index].owner_before(entry.ranges[index])) return false;
    }
    return true;
}

bool wouldRetireImport(const HostImports& state, const ImportRun& run) {
    if (run.ranges.empty()) return false;
    const auto next = state.imports.lower_bound(run.base);
    if (next != state.imports.end()) {
        if (next->first == run.base && sameRun(next->second, run)) return false;
        if (next->first < run.base + run.bytes) return true;
    }
    if (next == state.imports.begin()) return false;
    const auto& previous = std::prev(next)->second;
    return previous.base + previous.bytes > run.base;
}

bool sameRange(const ImportFailure& entry, const GuestAllocations::Lease& lease, std::uint64_t budget = 0) {
    const auto current = entry.ranges.size() == 1 ? leasedRangeOwner(lease, entry.base, entry.base + entry.bytes) : nullptr;
    if (current != nullptr && entry.bytes < current->bytes) return !entry.ranges.front().owner_before(current) && !current.owner_before(entry.ranges.front());
    return sameRun(entry, lease, importRunBounds(lease, entry.base, std::numeric_limits<std::uint64_t>::max(), budget));
}

bool carriedInto(const HostImport& entry, const GuestAllocations::Range* current) {
    const auto& part = *entry.range;
    return current != nullptr && current->mappingSerial == part.mappingSerial && current->allocationAddress == part.allocationAddress && current->releasable == part.releasable && sameAccess(part, *current);
}

bool sameRange(const HostImport& entry, const GuestAllocations::Lease& lease) {
    if (entry.carried) return carriedInto(entry, leasedRangeOwner(lease, entry.base, entry.base + entry.bytes).get());
    return std::all_of(entry.ranges.begin(), entry.ranges.end(), [&](const auto& range) {
        const auto current = leasedRangeOwner(lease, range->address);
        return current != nullptr && !range.owner_before(current) && !current.owner_before(range);
    });
}

bool canCarry(const HostImport& entry) {
    if (entry.joined || entry.label || entry.alias != nullptr || entry.chunk != nullptr || entry.range == nullptr || entry.ranges.size() != 1 || entry.ranges.front() != entry.range) return false;
    return entry.base >= entry.range->address && entry.base + entry.bytes <= entry.range->address + entry.range->bytes;
}

bool stillRegistered(const HostImport& entry) {
    if (entry.carried) return carriedInto(entry, GuestAllocations::GuestAllocationsReadablePart_nid_no_patch(entry.base, entry.bytes).get());
    if (std::all_of(entry.ranges.begin(), entry.ranges.end(), [](const auto& range) { return GuestAllocations::GuestAllocationsPinReadable_nid_no_patch(range->address, range->bytes) == range; })) return true;
    return canCarry(entry) && GuestAllocations::GuestAllocationsReadablePart_nid_no_patch(entry.base, entry.bytes) == entry.range;
}

void settleCarried(HostImport& entry) {
    if (!entry.carried) return;
    auto current = GuestAllocations::GuestAllocationsPinReadable_nid_no_patch(entry.base, entry.bytes);
    if (!carriedInto(entry, current.get())) return;
    entry.ranges.assign(1, current);
    entry.range = std::move(current);
    entry.carried = false;
}

std::uint64_t effectiveUse(const HostImports& state, const HostImport& entry) {
    if (entry.spaceSerial == 0) return entry.lastUse;
    const auto found = state.spaceUses.find(entry.spaceSerial);
    return found == state.spaceUses.end() ? entry.lastUse : std::max(entry.lastUse, found->second);
}

bool pointerHeld(const HostImports& state, const HostImport& entry) {
    return effectiveUse(state, entry) >= state.buildFloor;
}

constexpr std::uint64_t ProtectedUses = 256;

bool mirrorsEnabled();

bool mirrorStandsIn(const HostImport& entry) {
    return mirrorsEnabled() && !entry.joined && entry.ranges.size() == 1 && entry.range != nullptr && entry.range->releasable && GuestMemory::Watched(entry.range->address, entry.range->bytes);
}

bool hasFrameHistory(const HostImports& state) {
    return state.previousFrameFloor != 0;
}

bool evictable(const HostImports& state, const HostImport& entry) {
    if (pointerHeld(state, entry)) return false;
    if (state.lastResort) return true;
    if (state.mirrorsYield && mirrorStandsIn(entry)) return true;
    if (!hasFrameHistory(state)) return effectiveUse(state, entry) + ProtectedUses < state.useCounter;
    return effectiveUse(state, entry) < state.previousFrameFloor;
}

struct MirrorsYield {
    HostImports& state;
    std::uint64_t floor;
    MirrorsYield(HostImports& state, std::uint64_t buildFloor) : state(state), floor(state.buildFloor) {
        state.mirrorsYield = true;
        state.buildFloor = buildFloor;
    }
    ~MirrorsYield() {
        state.mirrorsYield = false;
        state.buildFloor = floor;
    }
    MirrorsYield(const MirrorsYield&) = delete;
    MirrorsYield& operator=(const MirrorsYield&) = delete;
};

struct LastResort {
    HostImports& state;
    explicit LastResort(HostImports& state) : state(state) {
        state.lastResort = true;
    }
    ~LastResort() {
        state.lastResort = false;
    }
    LastResort(const LastResort&) = delete;
    LastResort& operator=(const LastResort&) = delete;
};

std::atomic<std::uint64_t> lastResortImports{0};
std::atomic<std::uint64_t> addressCopyOverflows{0};

bool evictingRefusalCurrent(const HostImports& state, const EvictingRefusal& refusal, std::uint64_t budget) {
    return !state.lastResort && refusal.epoch == state.epoch && refusal.frames == state.framesEnded && refusal.pinnedBytes == pinnedTotal(state) && refusal.immediate == retireFreesAtOnce(true) && budget <= refusal.budget && refusal.window == importWindow.load(std::memory_order_relaxed) && state.useCounter < refusal.ready && (state.buildFloor <= refusal.floor || state.useCounter < refusal.readyHeld);
}

void noteRetiredUnwatched(std::vector<std::pair<std::uint64_t, std::uint64_t>>& spans, const HostImport& entry, const GuestAllocations::Lease& lease) {
    if (!entry.unwatched) return;
    for (const auto& range : entry.ranges) {
        if (leasedRangeOwner(lease, range->address) != range) continue;
        const auto begin = std::max(range->address, entry.base);
        const auto end = std::min(range->address + range->bytes, entry.base + entry.bytes);
        if (begin < end) spans.emplace_back(begin, end);
    }
}

void rewatchRetired(const HostImports& state, std::vector<std::pair<std::uint64_t, std::uint64_t>> spans) {
    std::erase_if(spans, [&](const auto& span) {
        auto it = state.imports.upper_bound(span.first);
        if (it != state.imports.begin()) --it;
        for (; it != state.imports.end() && it->first < span.second; ++it) {
            if (it->second.unwatched && span.first < it->first + it->second.bytes) return true;
        }
        const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> one{{span}};
        if (StorageTexture::AnyLiveOverlaps(one)) return true;
        const auto first = span.first & ~(writeWatchBlockBytes - 1);
        const auto stop = (span.second + writeWatchBlockBytes - 1) & ~(writeWatchBlockBytes - 1);
        return DepthSurfacePendingResultsOverlap(first, stop - first);
    });
    if (!spans.empty()) GuestMemory::RewatchSettled(spans);
}

std::uint64_t retireLeastRecent(const Context& context, HostImports& state, const GuestAllocations::Lease& lease, std::uint64_t wanted, std::uint64_t begin, std::uint64_t end) {
    std::uint64_t freed = 0;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> unwatched;
    while (freed < wanted) {
        auto oldest = state.imports.end();
        for (auto it = state.imports.begin(); it != state.imports.end(); ++it) {
            if (it->second.label || (it->second.base + it->second.bytes > begin && it->second.base < end)) continue;
            if (evictable(state, it->second) && (oldest == state.imports.end() || effectiveUse(state, it->second) < effectiveUse(state, oldest->second))) oldest = it;
        }
        if (oldest == state.imports.end()) break;
        freed += oldest->second.pinnedBytes;
        noteRetiredUnwatched(unwatched, oldest->second, lease);
        retireImport(context.device, state, oldest, lease);
    }
    rewatchRetired(state, std::move(unwatched));
    return freed;
}

constexpr std::size_t UseMarkLimit = 1024;
std::atomic<std::chrono::steady_clock::rep> idleOverride{0};

std::chrono::steady_clock::duration importIdle() {
    if (const auto set = idleOverride.load(std::memory_order_relaxed); set != 0) return std::chrono::steady_clock::duration(set);
    static const auto configured = [] {
        const char* value = std::getenv("APS5_HOST_IMPORT_IDLE_MS");
        return std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::milliseconds(value != nullptr ? std::strtoull(value, nullptr, 10) : 0u));
    }();
    return configured;
}

void markUses(HostImports& state, std::chrono::steady_clock::time_point now) {
    const auto keep = std::max<std::chrono::steady_clock::duration>(std::chrono::minutes(1), importIdle()) + std::chrono::seconds(1);
    const auto every = std::max<std::chrono::steady_clock::duration>(std::chrono::milliseconds(1), keep / UseMarkLimit);
    if (!state.useMarks.empty() && now - state.useMarks.back().at < every) return;
    state.useMarks.push_back({now, state.useCounter});
    while (state.useMarks.size() > 1 && (now - state.useMarks[1].at >= keep || state.useMarks.size() > 2 * UseMarkLimit)) state.useMarks.pop_front();
}

std::uint64_t usedBy(const HostImports& state, std::chrono::steady_clock::time_point at) {
    std::uint64_t counter = 0;
    for (const auto& mark : state.useMarks) {
        if (mark.at > at) break;
        counter = mark.counter;
    }
    return counter;
}

bool idleSweepDue(HostImports& state) {
    const auto idle = importIdle();
    if (idle <= std::chrono::steady_clock::duration::zero() || !GuestMemory::GpuMutex().HeldByThisThread()) return false;
    const auto now = std::chrono::steady_clock::now();
    markUses(state, now);
    return now - state.idleSweptAt >= std::clamp<std::chrono::steady_clock::duration>(idle / 4, std::chrono::milliseconds(1), std::chrono::seconds(1));
}

void retireIdleImports(const Context& context, HostImports& state, const GuestAllocations::Lease& lease, std::uint64_t begin, std::uint64_t end) {
    const auto now = std::chrono::steady_clock::now();
    state.idleSweptAt = now;
    const auto cutoff = usedBy(state, now - importIdle());
    if (cutoff == 0) return;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> unwatched;
    for (auto it = state.imports.begin(); it != state.imports.end();) {
        const auto& entry = it->second;
        if (entry.label || (entry.base < end && begin < entry.base + entry.bytes) || effectiveUse(state, entry) > cutoff || !evictable(state, entry)) {
            ++it;
            continue;
        }
        const auto next = std::next(it);
        ++state.idleReleased;
        state.idleReleasedBytes += entry.pinnedBytes;
        noteRetiredUnwatched(unwatched, entry, lease);
        retireImport(context.device, state, it, lease);
        it = next;
    }
    rewatchRetired(state, std::move(unwatched));
}

std::uint64_t queryPhysicalMemoryBytes() {
#ifdef _WIN32
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    return GlobalMemoryStatusEx(&status) ? status.ullTotalPhys : 0;
#else
    const auto pages = sysconf(_SC_PHYS_PAGES);
    const auto pageSize = sysconf(_SC_PAGESIZE);
    return pages > 0 && pageSize > 0 ? static_cast<std::uint64_t>(pages) * static_cast<std::uint64_t>(pageSize) : 0;
#endif
}

std::uint64_t physicalMemoryBytes() {
    static const std::uint64_t bytes = queryPhysicalMemoryBytes();
    return bytes;
}

std::atomic<std::uint64_t> budgetOverride{0};
std::atomic<std::uint64_t> addressCopyLimitOverride{0};

std::uint64_t addressCopyLimit() {
    static const std::uint64_t configured = [] {
        const char* value = std::getenv("APS5_ADDRESS_COPY_MAX_MIB");
        return (value ? std::strtoull(value, nullptr, 10) : 64ull) << 20u;
    }();
    const auto limit = addressCopyLimitOverride.load(std::memory_order_relaxed);
    return limit != 0 ? limit : configured;
}

constexpr unsigned AddressCopyEpochShift = 48;
constexpr std::uint64_t AddressCopyEpochMask = 0xffff;
constexpr std::uint64_t AddressCopyLargestMask = (std::uint64_t{1} << AddressCopyEpochShift) - 1;
std::atomic<std::uint64_t> addressCopyEpoch{0};

struct AddressCopyRegistry {
    std::mutex mutex;
    std::deque<AddressCopyCounters> counters;
    std::vector<AddressCopyCounters*> unused;
};

AddressCopyRegistry& addressCopyRegistry() {
    static auto* registry = new AddressCopyRegistry;
    return *registry;
}

struct AddressCopyLease {
    AddressCopyCounters* counters = nullptr;
    ~AddressCopyLease() {
        if (counters == nullptr) return;
        auto& registry = addressCopyRegistry();
        std::lock_guard lock(registry.mutex);
        registry.unused.push_back(counters);
    }
};

// Pinned imports count against the driver's system memory heap, which imports, type-3 mirrors, buffers and textures
// placed in host memory share; past it ordinary host allocations fail. The budget is APS5_HOST_IMPORT_MIB, else
// HostImportBudget.
std::uint64_t configuredBudget() {
    if (const auto set = budgetOverride.load(std::memory_order_relaxed); set != 0) return set;
    static const std::uint64_t configured = []() -> std::uint64_t {
        const char* value = std::getenv("APS5_HOST_IMPORT_MIB");
        return value != nullptr ? std::strtoull(value, nullptr, 10) << 20u : 0u;
    }();
    return configured;
}

std::uint64_t importBudget(const Context& context) {
    if (const auto configured = configuredBudget(); configured != 0) return configured;
    return HostImportBudget(context.memory, physicalMemoryBytes());
}

std::optional<std::uint32_t> hostHeapIndex(const VkPhysicalDeviceMemoryProperties& memory) {
    std::optional<std::uint32_t> heap;
    for (std::uint32_t index = 0; index < memory.memoryHeapCount; ++index) {
        if ((memory.memoryHeaps[index].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) == 0 && (!heap || memory.memoryHeaps[index].size > memory.memoryHeaps[*heap].size)) heap = index;
    }
    if (heap) return heap;
    constexpr VkMemoryPropertyFlags shared = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for (std::uint32_t index = 0; index < std::min<std::uint32_t>(memory.memoryTypeCount, VK_MAX_MEMORY_TYPES); ++index) {
        const auto candidate = memory.memoryTypes[index].heapIndex;
        if ((memory.memoryTypes[index].propertyFlags & shared) == shared && candidate < memory.memoryHeapCount && (!heap || memory.memoryHeaps[candidate].size > memory.memoryHeaps[*heap].size)) heap = candidate;
    }
    return heap;
}

void noteReportedBudget(HostImports& state, std::uint64_t configured, bool set, std::uint64_t reported) {
    if (reported >= configured || state.reportedHeapBudget == 0) return;
    const std::uint8_t stage = !set && state.allocationFailed ? 2 : 1;
    if (state.reportNoted >= stage) return;
    state.reportNoted = stage;
    const char* outcome = set ? "the setting stays, as the report never lowers it" : stage == 2 ? "imports are held to it since an import's vkAllocateMemory failed" : "the default stays until an import's vkAllocateMemory fails";
    std::fprintf(stderr, "[gpu] host import budget: host heap %u reports a VK_EXT_memory_budget budget of %llu MiB and a usage of %llu MiB with %llu MiB of imports live, which leaves imports %llu MiB of the %llu MiB %s; %s\n", state.reportedHeap, static_cast<unsigned long long>(state.reportedHeapBudget >> 20u), static_cast<unsigned long long>(state.reportedHeapUsage >> 20u), static_cast<unsigned long long>(state.liveBytes >> 20u), static_cast<unsigned long long>(reported >> 20u), static_cast<unsigned long long>(configured >> 20u), set ? "APS5_HOST_IMPORT_MIB sets" : "of the default", outcome);
}

std::uint64_t effectiveBudget(const Context& context, HostImports& state) {
    ++state.budgetChecks;
    const auto configured = importBudget(context);
    const bool set = configuredBudget() != 0;
    auto reported = std::numeric_limits<std::uint64_t>::max();
    if (context.memoryProperties2 != nullptr && context.physical != VK_NULL_HANDLE) {
        const auto now = std::chrono::steady_clock::now();
        if (state.reportedDevice != context.physical || now - state.reportedAt >= std::chrono::seconds(1)) {
            const auto report = context.ReportedBudget();
            state.reportedBudget = HostImportBudgetFor(context.memory, &report, std::numeric_limits<std::uint64_t>::max(), importedTotal(state));
            const auto heap = hostHeapIndex(context.memory);
            state.reportedHeap = heap.value_or(0);
            state.reportedHeapBudget = heap ? report.heapBudget[*heap] : 0;
            state.reportedHeapUsage = heap ? report.heapUsage[*heap] : 0;
            state.grownBudget = GrownHostImportBudget(HostImportBudget(context.memory, physicalMemoryBytes()), state.reportedHeapBudget, state.reportedHeapUsage, importedTotal(state));
            state.reportedDevice = context.physical;
            state.reportedAt = now;
        }
        reported = state.reportedBudget;
    }
    noteReportedBudget(state, configured, set, reported);
    const bool grows = !set && !state.allocationFailed && reported != std::numeric_limits<std::uint64_t>::max();
    const auto budget = HostImportBudgetWith(grows ? state.grownBudget : configured, set, reported, state.allocationFailed, state.ceiling);
    if (budget > state.growthFloor) state.growthDue = true;
    return budget;
}

std::string budgetSource(const Context& context, const HostImports& state, std::uint64_t budget) {
    const auto configured = importBudget(context);
    const char* source = state.ceiling != 0 && budget == state.ceiling ? "lowered after vkAllocateMemory failed" : budget < configured ? "the host heap's VK_EXT_memory_budget report" : configuredBudget() != 0 ? "APS5_HOST_IMPORT_MIB" : budget > configured ? "the default, raised into the host heap's free memory" : "the default";
    if (state.reportedHeapBudget == 0) return source;
    char text[192];
    std::snprintf(text, sizeof(text), "%s; host heap %u reports a budget of %llu MiB and a usage of %llu MiB", source, state.reportedHeap, static_cast<unsigned long long>(state.reportedHeapBudget >> 20u), static_cast<unsigned long long>(state.reportedHeapUsage >> 20u));
    return text;
}

constexpr std::uint64_t LabelImportWindow = 64ull << 10u;
constexpr std::uint64_t LabelImportLimit = 16ull << 20u;
std::atomic<std::uint64_t> rangeImportWindow{64ull << 20u};
std::atomic<std::uint64_t> importMaxBytes{0};
std::atomic<std::uint64_t> importPieceBytes{0};

// The import of an access to a registered range larger than the range window: the cells the access touches, grown to
// the union of the range's imports it overlaps, so accesses across neighbouring cell edges share one import instead of
// replacing each other's.
std::optional<std::pair<std::uint64_t, std::uint64_t>> importWindowBounds(const GuestAllocations::Range& range, std::uint64_t begin, std::uint64_t end, std::uint64_t alignment, std::uint64_t window = rangeImportWindow.load(std::memory_order_relaxed)) {
    if (window == 0 || alignment == 0 || window % alignment != 0 || range.bytes <= window || begin < range.address || end > range.address + range.bytes || end <= begin) return std::nullopt;
    const auto lastCell = range.bytes / window - 1;
    const auto cell = [&](std::uint64_t address) { return std::min((address - range.address) / window, lastCell); };
    const auto windowBegin = range.address + cell(begin) * window;
    const auto endCell = cell(end - 1);
    const auto windowEnd = endCell == lastCell ? range.address + range.bytes : range.address + (endCell + 1) * window;
    if (windowBegin % alignment != 0 || (windowEnd - windowBegin) % alignment != 0) return std::nullopt;
    return std::pair{windowBegin, windowEnd};
}

bool importsInPieces(const Context& context, const GuestAllocations::Range& range) {
    const auto window = rangeImportWindow.load(std::memory_order_relaxed);
    const auto alignment = context.hostImportAlignment;
    return range.releasable && GuestMemory::Watched(range.address, range.bytes) && window != 0 && alignment != 0 && window % alignment == 0 && range.address % alignment == 0 && range.bytes > window;
}

std::optional<std::uint64_t> pieceEnd(const GuestAllocations::Range& range, std::uint64_t cursor, std::uint64_t room, std::uint64_t alignment) {
    const auto window = rangeImportWindow.load(std::memory_order_relaxed);
    if (room < window) return std::nullopt;
    auto wanted = cursor + std::min(range.address + range.bytes - cursor, window);
    if (const auto bounds = importWindowBounds(range, cursor, wanted, alignment); bounds && bounds->second - bounds->first > room) {
        wanted = range.address + (range.bytes / window - 1) * window;
        if (wanted <= cursor) return std::nullopt;
    }
    return wanted;
}

ImportRun windowRun(const HostImports& state, ImportRun run, std::uint64_t begin, std::uint64_t end, std::uint64_t alignment, std::uint64_t window = rangeImportWindow.load(std::memory_order_relaxed)) {
    if (run.ranges.size() != 1) return run;
    const auto& range = *run.ranges.front();
    const auto bounds = importWindowBounds(range, begin, end, alignment, window);
    if (!bounds) return run;
    auto [windowBegin, windowEnd] = *bounds;
    for (bool grown = true; grown;) {
        grown = false;
        auto it = state.imports.upper_bound(windowBegin);
        if (it != state.imports.begin()) --it;
        for (; it != state.imports.end() && it->first < windowEnd; ++it) {
            const auto importEnd = it->second.base + it->second.bytes;
            if (importEnd <= windowBegin || it->second.base < range.address || importEnd > range.address + range.bytes) continue;
            if (it->second.base < windowBegin || importEnd > windowEnd) grown = true;
            windowBegin = std::min(windowBegin, it->second.base);
            windowEnd = std::max(windowEnd, importEnd);
        }
    }
    if (windowBegin % alignment != 0 || (windowEnd - windowBegin) % alignment != 0) return run;
    const auto committed = GuestMemory::DescribeCommitted(windowBegin, windowEnd - windowBegin);
    if (!committed.whole) {
        const auto part = std::find_if(committed.ranges.begin(), committed.ranges.end(), [&](const auto& span) { return span.first <= begin && span.second >= end; });
        if (part == committed.ranges.end()) return run;
        const auto clippedBegin = part->first + (alignment - part->first % alignment) % alignment;
        const auto clippedEnd = part->second - part->second % alignment;
        if (clippedBegin > begin || clippedEnd < end) return run;
        auto it = state.imports.upper_bound(clippedBegin);
        if (it != state.imports.begin()) --it;
        for (; it != state.imports.end() && it->first < clippedEnd; ++it) {
            const auto importEnd = it->second.base + it->second.bytes;
            if (importEnd > clippedBegin && (it->second.base < clippedBegin || importEnd > clippedEnd)) return run;
        }
        windowBegin = clippedBegin;
        windowEnd = clippedEnd;
    }
    run.base = windowBegin;
    run.bytes = windowEnd - windowBegin;
    return run;
}

const HostImport* peekImport(const HostImports& state, std::uint64_t begin, std::uint64_t end);
const HostImport* findImport(HostImports& state, std::uint64_t begin, std::uint64_t end);
const HostImport* importRunAt(const Context& context, HostImports& state, ImportRun run, bool joined, std::uint64_t address, const GuestAllocations::Lease& lease, std::uint64_t end, bool evict, ImportRequester requester);

std::optional<std::pair<std::uint64_t, std::uint64_t>> desiredRun(const GuestAllocations::Lease& lease, std::uint64_t address, std::uint64_t alignment) {
    const auto limit = importMaxBytes.load(std::memory_order_relaxed);
    const auto bounds = importRunBounds(lease, address, limit != 0 ? limit : std::numeric_limits<std::uint64_t>::max());
    if (!bounds.found || bounds.first == bounds.last) return std::nullopt;
    const auto begin = lease[bounds.first]->address;
    const auto end = lease[bounds.last]->address + lease[bounds.last]->bytes;
    if (alignment == 0 || begin % alignment != 0 || (end - begin) % alignment != 0) return std::nullopt;
    return std::pair{begin, end};
}

std::map<std::uint64_t, GrowthRun>::iterator growthAt(HostImports& state, std::uint64_t begin, std::uint64_t end) {
    auto it = state.growth.lower_bound(begin);
    if (it != state.growth.begin() && std::prev(it)->second.end > begin) --it;
    while (it != state.growth.end() && it->first < end) {
        if (it->first == begin && it->second.end == end) return it;
        it = state.growth.erase(it);
    }
    return state.growth.emplace_hint(it, begin, GrowthRun{end});
}

void oweGrowth(const Context& context, HostImports& state, const GuestAllocations::Lease& lease, std::uint64_t base, std::uint64_t bytes, GrowthBlock blocked, std::uint64_t budget) {
    const auto desired = desiredRun(lease, base, context.hostImportAlignment);
    if (!desired || desired->first != base || desired->second != base + bytes) return;
    auto& run = growthAt(state, base, base + bytes)->second;
    run.blocked = blocked;
    run.budget = budget;
    run.pinnedBytes = pinnedTotal(state);
    if (blocked == GrowthBlock::Budget) state.growthFloor = std::min(state.growthFloor, budget);
}

void resetGrowthFloor(HostImports& state) {
    state.growthFloor = std::numeric_limits<std::uint64_t>::max();
    for (const auto& [begin, run] : state.growth) {
        if (run.blocked == GrowthBlock::Budget) state.growthFloor = std::min(state.growthFloor, run.budget);
    }
}

void wakeTrappedBuilds(HostImports& state) {
    if (state.trappedBuilds.empty() || state.growthDue) return;
    const auto generation = GuestWriteWatch::GuestWriteWatchReadTrapGeneration_nid_postfix();
    if (state.trappedBuildsChecked == generation) return;
    state.trappedBuildsChecked = generation;
    state.growthDue = std::any_of(state.trappedBuilds.begin(), state.trappedBuilds.end(), [](const auto& run) { return UntrappedImport(run.first, run.second).Held(); });
}

#ifdef _WIN32
void deferToHostStores(HostImports& state, std::uint64_t base, std::uint64_t bytes, ImportRequester requester) {
    ++state.counts[static_cast<std::size_t>(requester)].deferredByHostStores;
    if (requester != ImportRequester::Build) return;
    state.storedBuilds.emplace(base, bytes);
    state.storedBuildsChecked.reset();
}
#endif

void wakeStoredBuilds([[maybe_unused]] HostImports& state, [[maybe_unused]] bool rebuilding = false) {
#ifdef _WIN32
    if (state.storedBuilds.empty() || (!rebuilding && state.storedBuildsWoken == state.framesEnded)) return;
    const auto ended = GuestArena::GuestArenaHostStoresEnded_nid_no_patch();
    if (state.storedBuildsChecked == ended) return;
    state.storedBuildsChecked = ended;
    std::erase_if(state.storedBuilds, [&](const auto& run) {
        if (GuestArena::GuestArenaHostStoresOverlap_nid_no_patch(reinterpret_cast<const void*>(run.first), static_cast<std::size_t>(run.second))) return false;
        if (const auto grown = state.growth.find(run.first); grown != state.growth.end() && grown->second.end == run.first + run.second && grown->second.blocked == GrowthBlock::Failed) grown->second.blocked = GrowthBlock::Untried;
        state.growthDue = true;
        if (!rebuilding) state.storedBuildsWoken = state.framesEnded;
        return true;
    });
#endif
}

std::uint64_t replacedWithin(const HostImports& state, std::uint64_t base, std::uint64_t bytes) {
    auto it = state.imports.lower_bound(base);
    if (it != state.imports.begin() && std::prev(it)->second.base + std::prev(it)->second.bytes > base) --it;
    std::uint64_t replaced = 0;
    for (; it != state.imports.end() && it->first < base + bytes; ++it) {
        if (!it->second.label) replaced += it->second.pinnedBytes;
    }
    return replaced;
}

bool releaseMadeRoom(const Context& context, HostImports& state, const GuestAllocations::Lease& lease) {
    if (state.growthFloor == std::numeric_limits<std::uint64_t>::max() || !retiredPinnedReleased.exchange(false, std::memory_order_acq_rel)) return false;
    const auto budget = effectiveBudget(context, state);
    if (state.growthDue) return true;
    const auto pinned = pinnedTotal(state);
    const bool freed = retireFreesAtOnce(true);
    const auto allowance = !freed && importRetireCredit.load(std::memory_order_relaxed) ? budget / 4 : 0;
    const auto retired = pinned - budgetedLive(state);
    const auto fits = [&](std::uint64_t base, std::uint64_t bytes) {
        const auto replaced = replacedWithin(state, base, bytes);
        const bool immediate = freed || (allowance != 0 && retired + replaced <= allowance);
        return pinned - (immediate ? std::min(pinned, replaced) : 0) + bytes <= budget;
    };
    const auto alignment = context.hostImportAlignment;
    const auto limit = importMaxBytes.load(std::memory_order_relaxed);
    const auto importable = [&](const ImportRun& run) {
        if (alignment == 0 || run.base % alignment != 0 || run.bytes % alignment != 0 || (limit != 0 && run.bytes > limit)) return false;
        const auto failed = state.failed.find(run.base);
        return (failed == state.failed.end() || !sameRun(failed->second, run)) && fits(run.base, run.bytes);
    };
    const auto whole = [&](std::size_t index) {
        const auto& range = *lease[index];
        return range.HostReadable() && range.gpu && peekImport(state, range.address, range.address + range.bytes) == nullptr && importable(leasedRun(lease, index, index));
    };
    const auto pieceRoom = std::min(budget - std::min(budget, pinned), limit != 0 ? limit : std::numeric_limits<std::uint64_t>::max());
    const auto piece = [&](std::size_t index) {
        const auto& range = *lease[index];
        if (!range.HostReadable() || !range.gpu || !mirrorsEnabled() || !importsInPieces(context, range)) return false;
        const auto end = range.address + range.bytes;
        auto cursor = range.address;
        while (cursor < end) {
            const auto* previous = peekImport(state, cursor, cursor + 1);
            if (previous == nullptr || previous->base < range.address || previous->base + previous->bytes > end) break;
            cursor = previous->base + previous->bytes;
        }
        if (cursor >= end) return false;
        const auto wanted = pieceEnd(range, cursor, pieceRoom, alignment);
        if (!wanted || !importWindowBounds(range, cursor, *wanted, alignment)) return false;
        const auto run = windowRun(state, leasedRun(lease, index, index), cursor, *wanted, alignment);
        return run.base <= cursor && importable(run);
    };
    for (const auto& [begin, run] : state.growth) {
        if (run.blocked == GrowthBlock::Failed || (run.blocked == GrowthBlock::Budget && budget <= run.budget && pinned >= run.pinnedBytes)) continue;
        if (fits(begin, run.end - begin)) return true;
        for (auto index = leasedIndexContaining(lease, begin); index < lease.size() && lease[index]->address < run.end; ++index) {
            if (whole(index) || piece(index)) return true;
        }
    }
    Spaces().releasesWithoutRoom.fetch_add(1, std::memory_order_relaxed);
    return false;
}

void coverGrowth(HostImports& state, std::uint64_t base, std::uint64_t bytes) {
    const auto first = state.growth.lower_bound(base);
    auto last = first;
    while (last != state.growth.end() && last->second.end <= base + bytes) ++last;
    if (first == last) return;
    state.growth.erase(first, last);
    resetGrowthFloor(state);
}

// The bytes retireLeastRecent could free outside [begin, end). Before two frames have ended the imports age by lookups as they
// did before frames existed. After that readyHeld is 0 when an import a build still holds is already two frames old: it becomes
// evictable as soon as that build's floor rises, which ends a remembered refusal.
std::uint64_t evictableBytes(const HostImports& state, std::uint64_t begin, std::uint64_t end, std::uint64_t& ready, std::uint64_t& readyHeld) {
    std::uint64_t bytes = 0;
    for (const auto& [base, entry] : state.imports) {
        if (entry.label || (entry.base + entry.bytes > begin && entry.base < end)) continue;
        if (evictable(state, entry)) {
            bytes += entry.pinnedBytes;
            continue;
        }
        if (!hasFrameHistory(state)) {
            auto& horizon = pointerHeld(state, entry) ? readyHeld : ready;
            horizon = std::min(horizon, effectiveUse(state, entry) + ProtectedUses + 1);
        } else if (pointerHeld(state, entry) && effectiveUse(state, entry) < state.previousFrameFloor) readyHeld = 0;
    }
    return bytes;
}

struct ImportConstruction {
    ImportConstruction(const Context& context, std::uint64_t base, std::uint64_t bytes)
        : device(context.device), destroyBuffer(context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")), freeMemory(context.Function<PFN_vkFreeMemory>("vkFreeMemory")), entry{base, bytes, VK_NULL_HANDLE, VK_NULL_HANDLE, 0} {}
    ImportConstruction(const ImportConstruction&) = delete;
    ImportConstruction& operator=(const ImportConstruction&) = delete;
    ~ImportConstruction() {
        if (!armed) return;
        if (entry.buffer != VK_NULL_HANDLE) destroyBuffer(device, entry.buffer, nullptr);
        countImportFreed(entry);
        if (entry.memory != VK_NULL_HANDLE) MemoryAccounting::Free(freeMemory, device, entry.memory);
#ifdef _WIN32
        GuestArena::GuestArenaUnmapAlias_nid_postfix(entry.alias);
#endif
    }
    VkDevice device;
    PFN_vkDestroyBuffer destroyBuffer;
    PFN_vkFreeMemory freeMemory;
    HostImport entry;
    bool armed = true;
};

void ensurePinWaiter();

const HostImport* importAllocation(const Context& context, HostImports& state, std::uint64_t address, const GuestAllocations::Lease& lease, ImportRequester requester, std::uint64_t end = 0, bool evict = true, std::uint64_t largest = std::numeric_limits<std::uint64_t>::max()) {
    ensurePinWaiter();
#ifdef _WIN32
    settleUnwatchedImports(context, state);
#endif
    const bool fresh = !importsStale(context, state);
    if (fresh && end != 0) {
        if (const auto* current = findImport(state, address, end)) return current;
    } else if (!fresh) {
        if (const auto* current = peekImport(state, address, address + 1); current != nullptr && current->joined && sameRange(*current, lease)) {
            current->lastUse = ++state.useCounter;
            return current;
        }
    }
    const auto budget = evict ? 0 : effectiveBudget(context, state);
    const auto index = leasedIndexContaining(lease, address);
    const auto window = requester == ImportRequester::Label ? std::max<std::uint64_t>(LabelImportWindow, context.hostImportAlignment) : rangeImportWindow.load(std::memory_order_relaxed);
    const auto windowBounds = index != lease.size() && end != 0 ? importWindowBounds(*lease[index], address, end, context.hostImportAlignment, window) : std::nullopt;
    if (requester == ImportRequester::Label && !windowBounds) return nullptr;
    const bool complete = !windowBounds || (windowBounds->first == lease[index]->address && windowBounds->second == lease[index]->address + lease[index]->bytes);
    if (budget != 0 && index != lease.size() && complete && stillRefused(state, rememberedRun(state.refusals, lease, index, index), budget) && findImport(state, address, address + 1) == nullptr) {
        auto& counts = state.counts[static_cast<std::size_t>(requester)];
        ++counts.refused;
        counts.refusedBytes += lease[index]->bytes;
        ++counts.remembered;
        ++state.budgetRefusals;
        return nullptr;
    }
    const auto bounds = importRunBounds(lease, address, largest, budget);
    // Without an end the caller views the whole run through the import (AcquireRegistered): a window that holds the
    // first byte is shorter than that, so only an import of the whole run is a hit; a window is replaced below.
    if (fresh && end == 0) {
        if (const auto* current = findImport(state, address, bounds.found ? lease[bounds.last]->address + lease[bounds.last]->bytes : address + 1)) return current;
    }
    auto run = bounds.found ? leasedRun(lease, bounds.first, bounds.last) : ImportRun{};
    if (end != 0) run = windowRun(state, std::move(run), address, end, context.hostImportAlignment, window);
    if (run.ranges.empty()) return nullptr;
    return importRunAt(context, state, std::move(run), false, address, lease, end, evict, requester);
}

struct ImportPiece {
    std::uint64_t begin;
    std::uint64_t end;
    const HostImport* entry;
};

std::vector<ImportPiece> importPieces(const Context& context, HostImports& state, const GuestAllocations::Range& range, const GuestAllocations::Lease& lease) {
    const auto limit = importMaxBytes.load(std::memory_order_relaxed);
    const auto window = rangeImportWindow.load(std::memory_order_relaxed);
    const auto alignment = context.hostImportAlignment;
    if (limit < 2 * window || window == 0 || alignment == 0 || window % alignment != 0 || range.address % alignment != 0) return {};
    const auto step = (limit / window - 1) * window;
    const auto end = range.address + range.bytes;
    std::vector<ImportPiece> pieces;
    for (auto cursor = range.address; cursor < end;) {
        const auto wanted = end - cursor < step + window ? end : cursor + step;
        const auto* entry = importAllocation(context, state, cursor, lease, ImportRequester::Build, wanted, false);
        if (entry == nullptr || entry->base > cursor || entry->bytes > limit) return {};
        const auto to = std::min(end, entry->base + entry->bytes);
        if (to <= cursor) return {};
        pieces.push_back({cursor, to, entry});
        cursor = to;
    }
    return pieces;
}

#ifdef _WIN32
bool SplitsMixedImports() {
    static const bool splits = std::getenv("APS5_NO_MIXED_IMPORT_SPLIT") == nullptr;
    return splits;
}

struct ImportKind {
    std::uint64_t begin;
    std::uint64_t end;
    bool shared;
};

std::vector<ImportKind> importKinds(const GuestAllocations::Range& range, std::uint64_t alignment) {
    std::vector<ImportKind> kinds;
    const auto end = range.address + range.bytes;
    for (auto cursor = range.address; cursor < end;) {
        MEMORY_BASIC_INFORMATION info{};
        if (!committedPages(cursor, info)) return {};
        const auto next = std::min(end, reinterpret_cast<std::uint64_t>(info.BaseAddress) + info.RegionSize);
        const bool shared = info.Type == MEM_MAPPED;
        if (!kinds.empty() && kinds.back().shared == shared) {
            kinds.back().end = next;
        } else {
            if (cursor % alignment != 0) return {};
            kinds.push_back({cursor, next, shared});
        }
        cursor = next;
    }
    return kinds;
}

std::uint64_t mappedPieceEnd(const HostImports& state, std::uint64_t cursor, std::uint64_t end) {
    for (auto it = state.imports.lower_bound(cursor); it != state.imports.end() && it->first < end; ++it) {
        const auto importEnd = it->second.base + it->second.bytes;
        if (it->second.label || importEnd > end) continue;
        return it->first == cursor ? importEnd : it->first;
    }
    return end;
}

std::vector<ImportPiece> mixedImportPieces(const Context& context, HostImports& state, const std::shared_ptr<const GuestAllocations::Range>& range, const GuestAllocations::Lease& lease) {
    const auto alignment = context.hostImportAlignment;
    if (!SplitsMixedImports() || alignment == 0 || range->address % alignment != 0 || range->bytes % alignment != 0) return {};
    const auto kinds = importKinds(*range, alignment);
    if (kinds.empty() || (kinds.size() == 1 && !kinds.front().shared)) return {};
    std::vector<ImportPiece> pieces;
    for (const auto& [begin, end, shared] : kinds) {
        for (auto cursor = begin; cursor < end;) {
            const auto stop = shared ? mappedPieceEnd(state, cursor, end) : end;
            const auto* entry = importRunAt(context, state, ImportRun{cursor, stop - cursor, {range}}, false, cursor, lease, stop, false, ImportRequester::Build);
            if (entry == nullptr || entry->base > cursor || entry->base + entry->bytes < stop) return {};
            pieces.push_back({cursor, stop, entry});
            cursor = stop;
        }
    }
    return pieces;
}
#endif

constexpr std::size_t SteadyImportKinds = 64;

std::vector<ImportPiece> steadyImportPieces(const Context& context, HostImports& state, const std::shared_ptr<const GuestAllocations::Range>& range, const GuestAllocations::Lease& lease) {
    const auto grid = importPieceBytes.load(std::memory_order_relaxed);
    const auto limit = importMaxBytes.load(std::memory_order_relaxed);
    const auto alignment = context.hostImportAlignment;
    if (grid == 0 || range->bytes <= grid || (limit != 0 && grid > limit) || alignment == 0 || grid % alignment != 0 || range->address % alignment != 0 || range->bytes % alignment != 0) return {};
    const auto end = range->address + range->bytes;
    if (const auto* whole = peekImport(state, range->address, end); whole != nullptr) return {};
    const ImportRun wholeRun{range->address, range->bytes, {range}};
    if (const auto failed = state.failedPieces.find(range->address); failed != state.failedPieces.end() && sameRun(failed->second, wholeRun)) return {};
    std::uint64_t missing = range->bytes;
    for (auto it = state.imports.lower_bound(range->address); it != state.imports.end() && it->first < end; ++it) {
        if (!it->second.label && it->first + it->second.bytes <= end) missing -= std::min(missing, it->second.bytes);
    }
    if (missing != 0 && pinnedTotal(state) + missing > effectiveBudget(context, state)) return {};
    std::vector<ImportPiece> pieces;
    const auto import = [&](std::uint64_t begin, std::uint64_t finish) {
        const ImportRun run{begin, finish - begin, {range}};
        const auto* entry = importRunAt(context, state, run, false, begin, lease, finish, false, ImportRequester::Build);
        if (entry == nullptr || entry->base > begin || entry->base + entry->bytes < finish) {
            if (const auto failed = state.failed.find(begin); entry == nullptr && failed != state.failed.end() && sameRun(failed->second, run)) state.failedPieces.insert_or_assign(range->address, ImportFailure{range->address, range->bytes, GuestAllocations::Mapped(wholeRun.ranges.begin(), wholeRun.ranges.end())});
            return false;
        }
        pieces.push_back({begin, finish, entry});
        return true;
    };
    const auto split = [&](std::uint64_t begin, std::uint64_t finish) {
        for (auto cursor = begin; cursor < finish;) {
            const auto stop = std::min(finish, (cursor / grid + 1) * grid);
            if (!import(cursor, stop)) return false;
            cursor = stop;
        }
        return true;
    };
    const auto fill = [&](std::uint64_t begin, std::uint64_t finish) {
#ifdef _WIN32
        auto part = *range;
        part.address = begin;
        part.bytes = static_cast<std::size_t>(finish - begin);
        const auto kinds = importKinds(part, alignment);
        if (kinds.empty() || kinds.size() > SteadyImportKinds || (kinds.size() > 1 && !SplitsMixedImports())) return false;
        for (const auto& [first, last, shared] : kinds) {
            if (shared ? !import(first, last) : !split(first, last)) return false;
        }
        return true;
#else
        return split(begin, finish);
#endif
    };
#ifdef _WIN32
    if (missing == range->bytes) {
        MEMORY_BASIC_INFORMATION info{};
        if (VirtualQuery(reinterpret_cast<const void*>(range->address), &info, sizeof(info)) == 0) return {};
        if (info.Type == MEM_MAPPED) {
            if (const auto kinds = importKinds(*range, alignment); kinds.size() == 1) return {};
        }
    }
#endif
    std::vector<std::pair<std::uint64_t, std::uint64_t>> kept;
    for (auto it = state.imports.lower_bound(range->address); it != state.imports.end() && it->first < end; ++it) {
        const auto& entry = it->second;
        if (entry.label || entry.joined || it->first + entry.bytes > end || (!kept.empty() && it->first < kept.back().second)) continue;
        if (entry.range == range || (entry.carried && carriedInto(entry, range.get()))) kept.emplace_back(it->first, it->first + entry.bytes);
    }
    auto cursor = range->address;
    for (const auto& [begin, finish] : kept) {
        if (cursor < begin && !fill(cursor, begin)) return {};
        const auto* entry = findImport(state, begin, finish);
        if (entry == nullptr) return {};
        pieces.push_back({begin, finish, entry});
        cursor = finish;
    }
    if (cursor < end && !fill(cursor, end)) return {};
    return pieces;
}

std::vector<ImportPiece> budgetedImportPieces(const Context& context, HostImports& state, const GuestAllocations::Range& range, const GuestAllocations::Lease& lease) {
    const auto alignment = context.hostImportAlignment;
    if (!importsInPieces(context, range)) return {};
    const auto end = range.address + range.bytes;
    std::vector<ImportPiece> pieces;
    for (auto cursor = range.address; cursor < end;) {
        const HostImport* entry = nullptr;
        if (const auto* previous = peekImport(state, cursor, cursor + 1); previous != nullptr && previous->base >= range.address && previous->base + previous->bytes <= end) {
            entry = importAllocation(context, state, cursor, lease, ImportRequester::Build, std::min(end, previous->base + previous->bytes), false);
        }
        if (entry == nullptr) {
            const auto budget = effectiveBudget(context, state);
            auto room = budget - std::min(budget, pinnedTotal(state));
            if (const auto limit = importMaxBytes.load(std::memory_order_relaxed); limit != 0) room = std::min(room, limit);
            const auto wanted = pieceEnd(range, cursor, room, alignment);
            if (!wanted) break;
            entry = importAllocation(context, state, cursor, lease, ImportRequester::Build, *wanted, false);
        }
        if (entry == nullptr || entry->base > cursor) break;
        const auto to = std::min(end, entry->base + entry->bytes);
        if (to <= cursor) break;
        pieces.push_back({cursor, to, entry});
        cursor = to;
    }
    if (pieces.empty()) return {};
    if (pieces.back().end != end) pieces.push_back({pieces.back().end, end, nullptr});
    return pieces;
}

#ifdef _WIN32
bool joinRetiresDirectImports() {
    return !RuntimeSwitches::Set(RuntimeSwitch::NoJoinRetiresDirectImports);
}

bool residentInside(std::uint64_t base, std::uint64_t end, std::uint64_t otherBase, std::uint64_t otherBytes) {
    const auto first = std::max(base, otherBase);
    const auto last = std::min(end, otherBase + otherBytes);
    std::uintptr_t residentBase = 0;
    std::uintptr_t residentEnd = 0;
    return first < last && GuestArena::GuestArenaResidentSpan_nid_postfix(first, last - first, &residentBase, &residentEnd);
}

std::pair<std::uint64_t, std::uint64_t> retireDirectImportsUnderJoin(const Context& context, HostImports& state, const GuestAllocations::Lease& lease, std::uint64_t base, std::uint64_t bytes) {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> unwatched;
    std::pair<std::uint64_t, std::uint64_t> retired{0, 0};
    const auto end = base + bytes;
    auto it = state.imports.lower_bound(base);
    if (it != state.imports.begin()) --it;
    while (it != state.imports.end() && it->first < end) {
        const auto next = std::next(it);
        if (it->second.alias == nullptr && residentInside(base, end, it->second.memoryBase, it->second.pinnedBytes)) {
            ++retired.first;
            retired.second += it->second.pinnedBytes;
            noteRetiredUnwatched(unwatched, it->second, lease);
            retireImport(context.device, state, it, lease);
        }
        it = next;
    }
    rewatchRetired(state, std::move(unwatched));
    return retired;
}

bool waitingJoinCovers(const HostImports& state, std::uint64_t base, std::uint64_t bytes) {
    if (state.waitingJoins.empty() || !joinRetiresDirectImports()) return false;
    return std::any_of(state.waitingJoins.begin(), state.waitingJoins.end(), [&](const auto& waiting) { return residentInside(base, base + bytes, waiting.first, waiting.second.bytes); });
}

void releaseRetiredForWaitingJoins() {
    if (!joinRetiresDirectImports() || Recorder::InCompletion() || !GuestMemory::GpuMutex().HeldByThisThread()) return;
    auto* recorder = Recorder::Active();
    if (recorder == nullptr) return;
    auto& state = Imports();
    const auto hold = GuestMemory::GpuHoldSerial();
    std::uint64_t joinBase = 0;
    std::uint64_t joinBytes = 0;
    std::uint64_t attempts = 0;
    std::size_t held = 0;
    bool settlePinned = false;
    {
        std::lock_guard lock(state.mutex);
        if (state.waitingJoins.empty()) return;
        forgetReleasedDirectImports(state);
        for (auto& [base, waiting] : state.waitingJoins) {
            if (waiting.drainedHold == hold) continue;
            std::size_t blocking = 0;
            bool keptHere = false;
            bool pinned = false;
            for (const auto& entry : state.retiredDirect) {
                if (!residentInside(base, base + waiting.bytes, entry.base, entry.bytes)) continue;
                ++blocking;
                keptHere = keptHere || entry.hold == hold || entry.parked;
                pinned = pinned || entry.settle;
            }
            if (blocking == 0 || keptHere) continue;
            waiting.drainedHold = hold;
            joinBase = base;
            joinBytes = waiting.bytes;
            attempts = waiting.attempts;
            held = blocking;
            settlePinned = pinned;
            break;
        }
    }
    if (held == 0) return;
    const auto started = std::chrono::steady_clock::now();
    const auto batches = recorder->InFlightBatches() + (recorder->Recording() ? 1u : 0u);
    Recorder::CountSync(4);
    recorder->Sync();
    Recorder::DestroyThreadDeferred();
    if (settlePinned) releaseSettleRetired(state, joinBase, joinBase + joinBytes);
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    std::size_t left = 0;
    {
        std::lock_guard lock(state.mutex);
        forgetReleasedDirectImports(state);
        left = static_cast<std::size_t>(std::count_if(state.retiredDirect.begin(), state.retiredDirect.end(), [&](const auto& entry) { return residentInside(joinBase, joinBase + joinBytes, entry.base, entry.bytes); }));
    }
    static std::atomic<std::uint64_t> drains{0};
    static std::atomic<std::uint64_t> drainsLeaving{0};
    const auto count = drains.fetch_add(1, std::memory_order_relaxed) + 1;
    const auto leaving = left != 0 ? drainsLeaving.fetch_add(1, std::memory_order_relaxed) + 1 : 0;
    if ((count & (count - 1)) == 0 || (leaving != 0 && (leaving & (leaving - 1)) == 0)) std::fprintf(stderr, "[gpu] join of 0x%llx+0x%llx (%llu MiB) drained the recorder (%zu batches, %.1f ms) in a later GPU hold than the one that retired its %zu direct imports: %zu still alive (after attempt %llu, #%llu)\n", static_cast<unsigned long long>(joinBase), static_cast<unsigned long long>(joinBytes), static_cast<unsigned long long>(joinBytes >> 20u), batches, ms, held, left, static_cast<unsigned long long>(attempts), static_cast<unsigned long long>(count));
}

bool finishCardWritesBeforeJoin(std::unique_lock<ImportsMutex>& lock, std::uint64_t base, std::uint64_t bytes) {
    if (!GuestMemory::GpuMutex().HeldByThisThread() || Recorder::InCompletion()) return false;
    auto* recorder = Recorder::Active();
    const auto size = static_cast<std::size_t>(bytes);
    if (recorder == nullptr || !recorder->PendingWriteOverlaps(base, size)) return false;
    const auto started = std::chrono::steady_clock::now();
    lock.unlock();
    Recorder::CountSync(4);
    recorder->SyncThrough(base, size);
    lock.lock();
    static std::atomic<std::uint64_t> waits{0};
    const auto count = waits.fetch_add(1, std::memory_order_relaxed) + 1;
    if ((count & (count - 1)) == 0) std::fprintf(stderr, "[gpu] join of 0x%llx+0x%llx waited %.2f ms for recorded work that writes into its pages (#%llu)\n", static_cast<unsigned long long>(base), static_cast<unsigned long long>(bytes), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count(), static_cast<unsigned long long>(count));
    return true;
}

bool joinRefusalRemembered(const Context& context, HostImports& state, const ImportRun& run) {
    if (state.mirrorsYield) return false;
    const auto remembered = state.evictingRefusals.find({run.base, run.bytes});
    return remembered != state.evictingRefusals.end() && remembered->second.joined && evictingRefusalCurrent(state, remembered->second, effectiveBudget(context, state)) && sameRun(remembered->second, run);
}
#endif

const HostImport* importJoined(const Context& context, HostImports& state, std::uint64_t begin, std::uint64_t end, const GuestAllocations::Lease& lease, bool straddling = false, std::unique_lock<ImportsMutex>* lock = nullptr) {
    const auto requestedBegin = begin;
    const auto requestedEnd = end;
    if (const auto* low = peekImport(state, begin, begin + 1); low != nullptr && low->joined) begin = low->base;
    if (const auto* high = peekImport(state, end - 1, end); high != nullptr && high->joined) end = high->base + high->bytes;
    auto run = joinedRun(lease, begin, end, straddling);
    if (run.ranges.empty()) return nullptr;
    if (const auto failed = state.failedJoins.find(run.base); failed != state.failedJoins.end() && sameRun(failed->second, run)) return nullptr;
    const auto existing = state.imports.find(run.base);
    const bool existed = existing != state.imports.end() && sameRun(existing->second, run);
#ifdef _WIN32
    if (!existed && lock != nullptr && !joinRefusalRemembered(context, state, run) && finishCardWritesBeforeJoin(*lock, run.base, run.bytes)) return importJoined(context, state, requestedBegin, requestedEnd, lease, straddling);
    const auto runBase = run.base;
    const auto runBytes = run.bytes;
    if (const auto waiting = state.waitingJoins.find(runBase); waiting != state.waitingJoins.end()) waiting->second.waitingNow = false;
#else
    static_cast<void>(lock);
    static_cast<void>(requestedBegin);
    static_cast<void>(requestedEnd);
#endif
    const auto* entry = importRunAt(context, state, std::move(run), true, begin, lease, end, true, ImportRequester::Join);
    if (entry != nullptr && !existed) ++state.epoch;
#ifdef _WIN32
    if (const auto waiting = state.waitingJoins.find(runBase); waiting != state.waitingJoins.end() && !waiting->second.waitingNow) {
        if (entry != nullptr) {
            static std::atomic<std::uint64_t> made{0};
            const auto count = made.fetch_add(1, std::memory_order_relaxed) + 1;
            if ((count & (count - 1)) == 0) std::fprintf(stderr, "[gpu] join of 0x%llx+0x%llx (%llu MiB) made after the %llu direct imports (%llu MiB) retired for it were released: attempt %llu, %llu flips after the first (#%llu)\n", static_cast<unsigned long long>(runBase), static_cast<unsigned long long>(runBytes), static_cast<unsigned long long>(runBytes >> 20u), static_cast<unsigned long long>(waiting->second.retired), static_cast<unsigned long long>(waiting->second.retiredBytes >> 20u), static_cast<unsigned long long>(waiting->second.attempts), static_cast<unsigned long long>(state.framesEnded - waiting->second.frame), static_cast<unsigned long long>(count));
        }
        state.waitingJoins.erase(waiting);
    }
#endif
    return entry;
}

bool reserveLabelImport(const Context& context, HostImports& state, const GuestAllocations::Lease& lease, std::uint64_t base, std::uint64_t bytes) {
    if (bytes > LabelImportLimit) return false;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> unwatched;
    bool reserved = true;
    while (state.labelBytes + bytes > LabelImportLimit) {
        auto oldest = state.imports.end();
        for (auto it = state.imports.begin(); it != state.imports.end(); ++it) {
            if (!it->second.label || !evictable(state, it->second) || (it->second.base < base + bytes && base < it->second.base + it->second.bytes)) continue;
            if (oldest == state.imports.end() || effectiveUse(state, it->second) < effectiveUse(state, oldest->second)) oldest = it;
        }
        if (oldest == state.imports.end()) {
            reserved = false;
            break;
        }
        noteRetiredUnwatched(unwatched, oldest->second, lease);
        retireImport(context.device, state, oldest, lease);
    }
    rewatchRetired(state, std::move(unwatched));
    return reserved;
}

#ifdef _WIN32
bool importsOnlyNewMappings(const HostImports& state, const ImportRun& run, ImportRequester requester) {
    if (requester != ImportRequester::Map || state.mapping == nullptr) return false;
    return std::all_of(run.ranges.begin(), run.ranges.end(), [&](const auto& range) {
        return std::any_of(state.mapping->begin(), state.mapping->end(), [&](const auto& mapped) { return !mapped.owner_before(range) && !range.owner_before(mapped); });
    });
}
#endif

const HostImport* importRunAt(const Context& context, HostImports& state, ImportRun run, bool joined, std::uint64_t address, const GuestAllocations::Lease& lease, std::uint64_t end, bool evict, ImportRequester requester) {
    auto& counts = state.counts[static_cast<std::size_t>(requester)];
    const auto base = run.base;
    const auto bytes = run.bytes;
    auto& failures = joined ? state.failedJoins : state.failed;
    const bool stepDown = !joined && run.ranges.size() > 1 && importWindow.load(std::memory_order_relaxed) != 0;
    const auto alignment = context.hostImportAlignment;
    if (joined && (alignment == 0 || base % alignment != 0 || bytes % alignment != 0)) {
        failures.insert_or_assign(base, ImportFailure{base, bytes, GuestAllocations::Mapped(run.ranges.begin(), run.ranges.end())});
        return nullptr;
    }
    if (const auto found = state.imports.find(base); found != state.imports.end() && sameRun(found->second, run)) {
        found->second.lastUse = ++state.useCounter;
        return &found->second;
    }
    if (alignment == 0 || base % alignment != 0 || bytes % alignment != 0) return nullptr;
    if (const auto limit = importMaxBytes.load(std::memory_order_relaxed); limit != 0 && bytes > limit) return nullptr;
#ifdef __APPLE__
    if (GuestWriteWatch::GuestWriteWatchResolveReadTrapsLater_nid_postfix(static_cast<std::uintptr_t>(base), static_cast<std::size_t>(bytes))) return nullptr;
#endif
#ifdef _WIN32
    const bool inUse = !importsOnlyNewMappings(state, run, requester);
    const bool aliasable = inUse && GuestArena::GuestArenaAliasable_nid_no_patch(static_cast<std::uintptr_t>(base), static_cast<std::size_t>(bytes));
    const bool overlapsDirect = aliasOverlapsDirectImport(state, base, bytes);
    const bool fenced = aliasable && (stepDown || !overlapsDirect);
    if (overlapsDirect) {
        const auto pages = importPages(base, bytes);
        if (pages.committed && !pages.readOnly && (!pages.writable || fenced)) {
            if (stepDown) return importAllocation(context, state, address, lease, requester, end, evict, bytes / 2);
            if (!joined || !joinRetiresDirectImports()) return nullptr;
            const auto [retired, retiredBytes] = retireDirectImportsUnderJoin(context, state, lease, base, bytes);
            auto& waiting = state.waitingJoins[base];
            if (waiting.bytes != bytes) waiting = HostImports::WaitingJoin{bytes, state.framesEnded};
            ++waiting.attempts;
            waiting.retired += retired;
            waiting.retiredBytes += retiredBytes;
            waiting.waitingNow = aliasOverlapsDirectImport(state, base, bytes);
            if (waiting.waitingNow) {
                static std::atomic<std::uint64_t> waits{0};
                const auto count = waits.fetch_add(1, std::memory_order_relaxed) + 1;
                if ((count & (count - 1)) == 0) std::fprintf(stderr, "[gpu] join of 0x%llx+0x%llx (%llu MiB) waits for the direct imports over its resident pages to be released: retired %llu (%llu MiB) now, %llu so far, attempt %llu (#%llu)\n", static_cast<unsigned long long>(base), static_cast<unsigned long long>(bytes), static_cast<unsigned long long>(bytes >> 20u), static_cast<unsigned long long>(retired), static_cast<unsigned long long>(retiredBytes >> 20u), static_cast<unsigned long long>(waiting.retired), static_cast<unsigned long long>(waiting.attempts), static_cast<unsigned long long>(count));
                return nullptr;
            }
        }
    }
    if (!joined && waitingJoinCovers(state, base, bytes)) return nullptr;
#endif
    if (const auto failed = failures.find(base); !stepDown && failed != failures.end()) {
        if (sameRun(failed->second, run)) return nullptr;
        failures.erase(failed);
    }
    const auto budget = effectiveBudget(context, state);
    const auto containing = std::find_if(run.ranges.begin(), run.ranges.end(), [address](const auto& range) { return address >= range->address && address < range->address + range->bytes; });
    if (const auto remembered = state.evictingRefusals.find({base, bytes}); evict && requester != ImportRequester::Label && !state.mirrorsYield && remembered != state.evictingRefusals.end()) {
        if (remembered->second.joined == joined && evictingRefusalCurrent(state, remembered->second, budget) && sameRun(remembered->second, run)) {
            ++counts.refused;
            counts.refusedBytes += bytes;
            ++counts.remembered;
            if (!joined) oweGrowth(context, state, lease, base, bytes, GrowthBlock::Budget, budget);
            const auto room = remembered->second.room - std::min(remembered->second.room, remembered->second.budget - budget);
            if (stepDown && containing != run.ranges.end() && room >= (*containing)->bytes) return importAllocation(context, state, address, lease, requester, end, evict, std::min(bytes / 2, room));
            return nullptr;
        }
        state.evictingRefusals.erase(remembered);
    }
    if (requester == ImportRequester::ColorTarget) {
#ifdef _WIN32
        const auto commits = GuestArena::GuestArenaCommitGeneration_nid_postfix();
#else
        const std::uint64_t commits = 0;
#endif
        const auto watches = GuestMemory::UnwatchSerial();
        const std::pair key{base, bytes};
        if (const auto refused = state.gateRefusals.find(key); refused != state.gateRefusals.end() && refused->second.commits == commits && refused->second.watches == watches && sameRun(refused->second, run)) return nullptr;
        if (!importStaysWatched(context, state, run)) {
            state.gateRefusals.insert_or_assign(key, GateRefusal{base, bytes, GuestAllocations::Mapped(run.ranges.begin(), run.ranges.end()), commits, watches});
            return nullptr;
        }
        state.gateRefusals.erase(key);
    }
    auto first = state.imports.lower_bound(base);
    if (first != state.imports.begin() && std::prev(first)->second.base + std::prev(first)->second.bytes > base) --first;
    std::uint64_t replaced = 0;
    // A join may replace imports this build already looked up: it runs before any region confirms an import
    // (UploadFinish's pre-pass re-resolves every pointer after it), and a retired import stays alive through the
    // hold (KeepThroughHold). Refusing it there would keep the run copied for good.
    const auto held = [&](const HostImport& entry) {
        if (joined || !pointerHeld(state, entry)) return false;
        const bool expandedWindow = run.ranges.size() == 1 && entry.ranges.size() == 1 && entry.range == run.ranges.front() && base <= entry.base && base + bytes >= entry.base + entry.bytes && bytes > entry.bytes;
        return !expandedWindow || Recorder::Active() == nullptr;
    };
    for (auto it = first; it != state.imports.end() && it->first < base + bytes; ++it) {
        if (held(it->second)) {
            oweGrowth(context, state, lease, base, bytes, GrowthBlock::Held, budget);
            return stepDown ? importAllocation(context, state, address, lease, requester, end, evict, bytes / 2) : nullptr;
        }
        if (!it->second.label) replaced += it->second.pinnedBytes;
    }
    const bool freed = retireFreesAtOnce(true);
    const auto pinned = pinnedTotal(state);
    const auto retired = pinned - budgetedLive(state);
    const auto allowance = !freed && importRetireCredit.load(std::memory_order_relaxed) ? budget / 4 : 0;
    const bool immediate = freed || (allowance != 0 && retired + replaced <= allowance);
    const auto reserved = state.heapOwedBytes != 0 && requester != ImportRequester::Build && (base + bytes <= state.heapOwedBase || base >= state.heapOwedBase + state.heapOwedBytes) ? state.heapOwedBytes : 0;
    const auto live = pinned - (immediate ? replaced : 0) + reserved;
    auto ready = std::numeric_limits<std::uint64_t>::max();
    auto readyHeld = std::numeric_limits<std::uint64_t>::max();
    const bool label = requester == ImportRequester::Label;
    if (label && !reserveLabelImport(context, state, lease, base, bytes)) {
        ++counts.refused;
        counts.refusedBytes += bytes;
        return nullptr;
    }
    const auto evictable = !label && evict && live + bytes > budget ? std::min(evictableBytes(state, base, base + bytes, ready, readyHeld), freed ? std::numeric_limits<std::uint64_t>::max() : immediate ? allowance - retired - replaced : 0) : 0;
    if (!label && live + bytes > budget + evictable) {
        if (state.heapRetrying && !immediate && !joined && state.heapOwedBytes == 0) {
            auto idleReady = std::numeric_limits<std::uint64_t>::max();
            auto idleReadyHeld = std::numeric_limits<std::uint64_t>::max();
            if (const auto idle = evictableBytes(state, base, base + bytes, idleReady, idleReadyHeld); idle != 0 && live + bytes <= budget + idle) {
                retireLeastRecent(context, state, lease, live + bytes - budget, base, base + bytes);
                state.heapOwedBase = base;
                state.heapOwedBytes = bytes;
                state.heapOwedAt = state.heapBuilds;
                state.heapOwedFired = false;
            }
        }
        // A refused import turns every later use of the range into CPU copies, so say so.
        static auto lastReport = std::chrono::steady_clock::now() - std::chrono::seconds(60);
        ++counts.refused;
        counts.refusedBytes += bytes;
        const auto remember = [&](std::uint64_t at, std::uint64_t size, GuestAllocations::Mapped ranges) {
            if (!evict && !joined) state.refusals.insert_or_assign(std::pair{at, size}, ImportRefusal{at, size, std::move(ranges), pinned, budget});
        };
        remember(base, bytes, GuestAllocations::Mapped(run.ranges.begin(), run.ranges.end()));
        if (!joined) oweGrowth(context, state, lease, base, bytes, GrowthBlock::Budget, budget);
        if (std::chrono::steady_clock::now() - lastReport > std::chrono::seconds(10)) {
            lastReport = std::chrono::steady_clock::now();
            std::uint64_t refused = 0;
            std::uint64_t refusedBytes = 0;
            std::uint64_t remembered = 0;
            for (const auto& requested : state.counts) {
                refused += requested.refused;
                refusedBytes += requested.refusedBytes;
                remembered += requested.remembered;
            }
            std::fprintf(stderr, "[gpu] host import budget: %llu MiB pinned of %llu MiB (%s); %llu imports (%llu MiB) refused so far, %llu of them remembered, last 0x%llx+0x%llx by %s\n", static_cast<unsigned long long>(pinned >> 20u), static_cast<unsigned long long>(budget >> 20u), budgetSource(context, state, budget).c_str(), static_cast<unsigned long long>(refused), static_cast<unsigned long long>(refusedBytes >> 20u), static_cast<unsigned long long>(remembered), static_cast<unsigned long long>(base), static_cast<unsigned long long>(bytes), ImportRequesterName(requester));
        }
        const auto room = budget + evictable > live ? budget + evictable - live : 0;
        if (evict) state.evictingRefusals.insert_or_assign(std::pair{base, bytes}, EvictingRefusal{base, bytes, GuestAllocations::Mapped(run.ranges.begin(), run.ranges.end()), state.epoch, state.framesEnded, pinned, budget, room, importWindow.load(std::memory_order_relaxed), state.buildFloor, ready, readyHeld, joined, freed});
        if (stepDown && containing != run.ranges.end() && room >= (*containing)->bytes) return importAllocation(context, state, address, lease, requester, end, evict, std::min(bytes / 2, room));
        if (containing != run.ranges.end() && run.ranges.size() > 1) remember((*containing)->address, (*containing)->bytes, GuestAllocations::Mapped{*containing});
        ++state.budgetRefusals;
        return nullptr;
    }
#ifdef _WIN32
    if (GuestArena::GuestArenaHostStoresOverlap_nid_no_patch(reinterpret_cast<const void*>(base), static_cast<std::size_t>(bytes))) {
        deferToHostStores(state, base, bytes, requester);
        return nullptr;
    }
#endif
    const UntrappedImport untrapped(base, bytes);
    const ResidentAliasFence residentFence(base, bytes);
    if (!untrapped.Held() || !residentFence.Held()) {
        rememberTrapRefusal(state, base, bytes, requester == ImportRequester::Map ? std::max(state.refreshedGeneration, state.mapGeneration) : state.refreshedGeneration);
        if (requester == ImportRequester::Build) {
            state.trappedBuilds.emplace(base, bytes);
            state.trappedBuildsChecked.reset();
        }
        return nullptr;
    }
    if (!label && live + bytes > budget) retireLeastRecent(context, state, lease, live + bytes - budget, base, base + bytes);
    ImportConstruction owner(context, base, bytes);
    auto& entry = owner.entry;
    entry.range = run.ranges.front();
    entry.ranges = std::move(run.ranges);
    entry.memoryBase = base;
    entry.pinnedBytes = bytes;
    entry.backingSerial = entry.ranges.size() == 1 ? entry.range->backingSerial : 0;
    const auto failedBlockImport = [&]() -> const HostImport* {
        ++counts.failed;
        state.failedBlocks.insert_or_assign(std::pair{base, bytes}, ImportFailure{base, bytes, GuestAllocations::Mapped(entry.ranges.begin(), entry.ranges.end())});
        return importAllocation(context, state, address, lease, requester, end, evict);
    };
    const auto failedImport = [&]() -> const HostImport* {
        if (stepDown) return failedBlockImport();
        ++counts.failed;
        failures.insert_or_assign(base, ImportFailure{base, bytes, GuestAllocations::Mapped(entry.ranges.begin(), entry.ranges.end())});
        if (!joined) oweGrowth(context, state, lease, base, bytes, GrowthBlock::Failed, budget);
        return nullptr;
    };
#ifdef _WIN32
    if (importUseTraced()) {
        GuestArena::GuestArenaKnownZero_nid_no_patch(static_cast<std::uintptr_t>(base), static_cast<std::size_t>(bytes), [](void* context, std::uintptr_t first, std::uintptr_t last) { *static_cast<std::uint64_t*>(context) += last - first; }, &entry.knownZeroBytes);
    }
    // Drivers pin imported pages, so every page must be committed and accessible.
    const GuestArena::HostImportAccess importAccess(reinterpret_cast<void*>(base), static_cast<std::size_t>(bytes));
    const auto pages = importPages(base, bytes);
    if (!pages.committed) return failedImport();
    const bool writable = pages.writable && !fenced;
    if (!pages.writable && pages.readOnly) return failedImport();
    if (!writable) {
        if (!pages.writable && pages.refused.BaseAddress != nullptr) {
            char text[256];
            std::snprintf(text, sizeof(text), "AGC graphics: host import of 0x%llx+0x%llx: memory at 0x%llx (type 0x%lx, protection 0x%lx) is neither read-write, read-only nor a shared mapping", static_cast<unsigned long long>(base), static_cast<unsigned long long>(bytes), reinterpret_cast<unsigned long long>(pages.refused.BaseAddress), pages.refused.Type, pages.refused.Protect);
            throw std::runtime_error(text);
        }
        if (stepDown && !pages.writable && !pages.shared) {
            state.failedBlocks.insert_or_assign(std::pair{base, bytes}, ImportFailure{base, bytes, GuestAllocations::Mapped(entry.ranges.begin(), entry.ranges.end())});
            return importAllocation(context, state, address, lease, requester, end, evict);
        }
        if (aliasOverlapsDirectImport(state, base, bytes)) return nullptr;
        std::erase_if(state.gateRefusals, [&](const auto& refusal) { return refusal.first.first < base + bytes && base < refusal.first.first + refusal.first.second; });
        bool boundsRefused = false;
        try {
            entry.alias = entry.ranges.size() == 1
                ? GuestArena::GuestArenaMapAliasForImport_nid_no_patch(static_cast<std::uintptr_t>(base), static_cast<std::size_t>(bytes), &boundsRefused)
                : GuestArena::GuestArenaMapAlias_nid_postfix(static_cast<std::uintptr_t>(base), static_cast<std::size_t>(bytes));
        } catch (const std::runtime_error&) {
            if (entry.ranges.size() == 1) {
                if (!boundsRefused) throw;
                return failedImport();
            }
            return joined ? failedImport() : failedBlockImport();
        }
        if (entry.alias == nullptr) return nullptr;
        if (fenced) GuestArena::GuestArenaKeepTracking_nid_no_patch(static_cast<std::uintptr_t>(base), static_cast<std::size_t>(bytes));
    }
#else
    if (!GuestMemory::Accessible(reinterpret_cast<const void*>(base), static_cast<std::size_t>(bytes), true)) return failedImport();
#endif
    VkResult result = VK_SUCCESS;
    const char* step = nullptr;
#ifdef _WIN32
    const auto watching = importWatching(context, state, entry.alias != nullptr, writable, bytes, requester == ImportRequester::ColorTarget);
    const bool settled = watching.settled;
#else
    const auto watching = importWatching(context, state, false, true, bytes);
#endif
    const bool watchedHostPointer = watching.hostPointer;
    const bool watchedDmaBuf = watching.dmaBuf;
#ifndef _WIN32
    const bool dmaBufOnly = state.dmaBufSelected && sharedBacked(context, base, bytes);
#else
    constexpr bool dmaBufOnly = false;
#endif
    static constexpr const char* readTrapped = "read-trapped pages";
    if (!dmaBufOnly) step = readTrapped;
    if (!dmaBufOnly) GuestMemory::ImportWatched(base, bytes, [&] {
        step = watchedDmaBuf == watchedHostPointer ? createImport(context, entry, result, state.dmaBufImportsCoherent) : createHostPointerImport(context, entry, result);
#ifdef _WIN32
        if (step == nullptr && settled && (step = settleImport(context, state, entry, result)) != nullptr) {
            destroyImport(context, entry);
            entry.buffer = VK_NULL_HANDLE;
            entry.memory = VK_NULL_HANDLE;
        }
#endif
        return step == nullptr;
    }, watchedHostPointer);
    if (step == readTrapped) return nullptr;
#ifdef _WIN32
    if (step == hostStoresOpen) {
        deferToHostStores(state, base, bytes, requester);
        return nullptr;
    }
#endif
#ifndef _WIN32
    if (dmaBufOnly) {
        const bool hostFallback = GuestArena::GuestArenaSharedBackingHostFallback_nid_no_patch(static_cast<std::uintptr_t>(base), static_cast<std::size_t>(bytes));
        GuestMemory::ImportWatched(base, bytes, [&] {
            try {
                step = createSharedBackingImport(context, entry, result);
            } catch (const std::exception& error) {
                if (!hostFallback) throw DmaBufImportFailure(error.what());
                std::fprintf(stderr, "[gpu] dma-buf import of 0x%llx+0x%llx failed (%s)\n", static_cast<unsigned long long>(base), static_cast<unsigned long long>(bytes), error.what());
                step = "dma-buf import";
            }
            return step == nullptr;
        }, watchedDmaBuf);
        const bool refused = step != nullptr && (std::strcmp(step, "UDMABUF_CREATE") == 0 || std::strcmp(step, "UDMABUF_CREATE_LIST") == 0);
        if (step != nullptr && (refused || hostFallback)) {
            if (requester == ImportRequester::ColorTarget && !watchedHostPointer) return failedImport();
            std::fprintf(stderr, "[gpu] dma-buf import of 0x%llx+0x%llx %s at %s; host-pointer import\n", static_cast<unsigned long long>(base), static_cast<unsigned long long>(bytes), refused ? "refused by udmabuf" : "of flexible memory failed", step);
            discardFailedImport(context, entry);
            GuestMemory::ImportWatched(base, bytes, [&] {
                step = createHostPointerImport(context, entry, result);
                return step == nullptr;
            }, watchedHostPointer);
        } else if (step != nullptr) {
            if (result == VK_ERROR_DEVICE_LOST) throwDeviceLostImport(step, result);
            char message[160];
            std::snprintf(message, sizeof(message), "AGC graphics: dma-buf import of 0x%llx+0x%llx failed at %s (%d)", static_cast<unsigned long long>(base), static_cast<unsigned long long>(bytes), step, static_cast<int>(result));
            throw DmaBufImportFailure(message);
        }
    } else if (step != nullptr && watchedDmaBuf != watchedHostPointer && state.dmaBufImportsCoherent) {
        int runsFile = -1;
        std::array<GuestArena::SharedBackingRun, DmaBufRunLimit> runs{};
        std::size_t count = 0;
        if (resolveBackingRuns(entry, runsFile, runs, count)) {
            OwnedDescriptor owned(runsFile);
            GuestMemory::ImportWatched(base, bytes, [&] {
                step = createBackingImport(context, entry, owned.Release(), runs.data(), count, result);
                return step == nullptr;
            }, watchedDmaBuf, false);
        }
    }
    if (step == nullptr && entry.dmaBuf && bytes >= settleFloorBytes && context.settleQueue != VK_NULL_HANDLE && context.settleQueueMutex != nullptr) {
        static const bool traceSettle = std::getenv("APS5_TRACE_HOST_IMPORT") != nullptr;
        const auto start = std::chrono::steady_clock::now();
        if ((step = settleImport(context, state, entry, result)) != nullptr) {
            destroyImport(context, entry);
            entry.buffer = VK_NULL_HANDLE;
            entry.memory = VK_NULL_HANDLE;
            entry.chunk.reset();
            if (dmaBufOnly) {
                if (result == VK_ERROR_DEVICE_LOST) throwDeviceLostImport(step, result);
                char message[160];
                std::snprintf(message, sizeof(message), "AGC graphics: dma-buf import of 0x%llx+0x%llx failed at %s (%d)", static_cast<unsigned long long>(base), static_cast<unsigned long long>(bytes), step, static_cast<int>(result));
                throw DmaBufImportFailure(message);
            }
        } else if (traceSettle) {
            std::fprintf(stderr, "[gpu] settled the dma-buf import of 0x%llx+0x%llx on the settle queue in %.2f ms\n", static_cast<unsigned long long>(base), static_cast<unsigned long long>(bytes), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        }
    }
#endif
    entry.unwatched = step == nullptr && !(entry.dmaBuf ? watchedDmaBuf : watchedHostPointer);
    if (step != nullptr) {
#ifdef _WIN32
        GuestArena::GuestArenaUnmapAlias_nid_postfix(std::exchange(entry.alias, nullptr));
#endif
        if (result == VK_ERROR_DEVICE_LOST) throwDeviceLostImport(step, result);
        std::fprintf(stderr, "[gpu] host import of 0x%llx+0x%llx failed at %s (%d); falling back to copies, requested by %s\n", static_cast<unsigned long long>(base), static_cast<unsigned long long>(bytes), step, static_cast<int>(result), ImportRequesterName(requester));
        const bool exhausted = result == VK_ERROR_OUT_OF_HOST_MEMORY || result == VK_ERROR_OUT_OF_DEVICE_MEMORY;
        if (std::string_view(step) == "vkAllocateMemory") {
            state.allocationFailed = true;
            if (!exhausted) state.allocationFailures = 0;
            if (exhausted && (++state.allocationFailures >= 3 || live + bytes + budget / 8 >= budget)) {
                state.ceiling = std::max<std::uint64_t>(pinnedTotal(state), 1);
                std::fprintf(stderr, "[gpu] host import budget lowered to the %.1f MiB pinned after vkAllocateMemory failed %s\n", pinnedTotal(state) / 1048576.0, state.allocationFailures >= 3 ? "3 times in a row" : "within an eighth of the budget");
            }
        }
#ifdef _WIN32
        static const bool trace = std::getenv("APS5_TRACE_HOST_IMPORT") != nullptr;
        for (std::uint64_t cursor = base; trace && cursor < base + bytes;) {
            MEMORY_BASIC_INFORMATION info{};
            if (VirtualQuery(reinterpret_cast<const void*>(cursor), &info, sizeof(info)) == 0) break;
            const auto regionEnd = reinterpret_cast<std::uint64_t>(info.BaseAddress) + info.RegionSize;
            std::fprintf(stderr, "[gpu]   0x%llx+0x%llx state 0x%lx protect 0x%lx type 0x%lx allocation 0x%llx\n", static_cast<unsigned long long>(cursor), static_cast<unsigned long long>(std::min(regionEnd, base + bytes) - cursor), info.State, info.Protect, info.Type, reinterpret_cast<unsigned long long>(info.AllocationBase));
            cursor = regionEnd;
        }
#else
        static const bool trace = std::getenv("APS5_TRACE_HOST_IMPORT") != nullptr;
        if (std::FILE* maps = trace ? std::fopen("/proc/self/maps", "r") : nullptr) {
            char line[512];
            while (std::fgets(line, sizeof(line), maps) != nullptr) {
                unsigned long long first = 0;
                unsigned long long last = 0;
                if (std::sscanf(line, "%llx-%llx", &first, &last) != 2 || last <= base || first >= base + bytes) continue;
                std::fprintf(stderr, "[gpu]   %s", line);
            }
            std::fclose(maps);
        }
#endif
        return failedImport();
    }
    if (requester == ImportRequester::ColorTarget && !GuestMemory::Watched(base, static_cast<std::size_t>(bytes))) return failedImport();
    first = state.imports.lower_bound(base);
    if (first != state.imports.begin() && std::prev(first)->second.base + std::prev(first)->second.bytes > base) --first;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> unwatched;
    for (auto it = first; it != state.imports.end() && it->first < base + bytes;) {
        const auto next = std::next(it);
        noteRetiredUnwatched(unwatched, it->second, lease);
        retireImport(context.device, state, it, lease);
        it = next;
    }
    if (const auto held = !freed && immediate ? budgetedLive(state) : pinnedTotal(state); !label && held + bytes > budget) retireLeastRecent(context, state, lease, held + bytes - budget, base, base + bytes);
    static std::uint64_t importedBytes = 0;
    importedBytes += bytes;
    static const bool trace = std::getenv("APS5_TRACE_HOST_IMPORT") != nullptr;
    state.liveBytes += bytes;
    if (label) {
        entry.label = true;
        state.labelBytes += bytes;
    }
    state.allocationFailures = 0;
#ifdef _WIN32
    if (entry.alias != nullptr) ++counts.fenced;
    else if (inUse) ++counts.unfenced;
#endif
    ++counts.made;
    counts.madeBytes += bytes;
    if (!freed && immediate && pinned + reserved + bytes > budget) {
        ++state.credited;
        state.creditedBytes += bytes;
    }
    for (auto it = state.refusals.lower_bound({base, 0}); it != state.refusals.end() && it->first.first < base + bytes;) it = it->first.first + it->first.second <= base + bytes ? state.refusals.erase(it) : std::next(it);
    if (trace) std::fprintf(stderr, "[gpu] host import of 0x%llx+0x%llx ok (%zu live, %.1f MiB live, %.1f MiB ever)%s by %s\n", static_cast<unsigned long long>(base), static_cast<unsigned long long>(bytes), state.imports.size() + 1, state.liveBytes / 1048576.0, importedBytes / 1048576.0, joined ? ", joined at bind" : "", ImportRequesterName(requester));
    forgetTrapRefusals(state, [&](const auto& refusal) { return base <= refusal.first.first && refusal.first.first + refusal.first.second <= base + bytes; });
    entry.joined = joined;
    entry.lastUse = ++state.useCounter;
    state.pendingImports.insert(base);
#ifdef _WIN32
    if (deferredSettles.load(std::memory_order_relaxed) && entry.alias == nullptr && settlesPrivateImports(context, state) && writable) {
        if (entry.unwatched) {
            state.pendingSettles.insert_or_assign(base, PendingSettle{});
            state.settleWanted.push_back(base);
        } else if (base % settleBlockBytes == 0 && bytes % settleBlockBytes == 0 && settled && !GuestMemory::Watched(base, static_cast<std::size_t>(bytes))) {
            entry.unwatched = true;
            state.pendingSettles.insert_or_assign(base, PendingSettle{SettlePhase::Settled, 0});
            state.settleReady.push_back(base);
        }
    }
#endif
    const auto [placed, added] = state.imports.emplace(base, entry);
    if (added) {
        ++state.inserted;
        importSetChanged();
    }
    coverGrowth(state, base, bytes);
    owner.armed = false;
    rewatchRetired(state, std::move(unwatched));
    return &placed->second;
}

// The readable registered range containing [begin, end), or null.
const GuestAllocations::Range* containingRange(const GuestAllocations::Lease& lease, std::uint64_t begin, std::uint64_t end) {
    const auto found = std::upper_bound(lease.begin(), lease.end(), begin, [](std::uint64_t value, const auto& range) { return value < range->address; });
    if (found == lease.begin()) return nullptr;
    const auto& range = *std::prev(found);
    return range->HostReadable() && begin >= range->address && end <= range->address + range->bytes ? range.get() : nullptr;
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> changedSpans(std::vector<RefreshedRange>& refreshed, const GuestAllocations::Lease& lease) {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> spans;
    std::vector<RefreshedRange> next;
    next.reserve(lease.size());
    const auto add = [&](std::uint64_t address, std::uint64_t bytes) {
        if (!spans.empty() && address <= spans.back().second) spans.back().second = std::max(spans.back().second, address + bytes);
        else spans.emplace_back(address, address + bytes);
    };
    const auto take = [&](const std::shared_ptr<const GuestAllocations::Range>& range) {
        add(range->address, range->bytes);
        next.push_back({range->address, range->bytes, range});
    };
    std::size_t first = 0;
    std::size_t second = 0;
    while (first < refreshed.size() || second < lease.size()) {
        if (second == lease.size() || (first < refreshed.size() && refreshed[first].address < lease[second]->address)) {
            add(refreshed[first].address, refreshed[first].bytes);
            ++first;
        } else if (first == refreshed.size() || lease[second]->address < refreshed[first].address) {
            take(lease[second++]);
        } else {
            if (refreshed[first].range.owner_before(lease[second]) || lease[second].owner_before(refreshed[first].range)) {
                add(refreshed[first].address, refreshed[first].bytes);
                take(lease[second]);
            } else {
                next.push_back(std::move(refreshed[first]));
            }
            ++first;
            ++second;
        }
    }
    refreshed = std::move(next);
    return spans;
}

// Drops imports whose registered range changed or disappeared: their pages may no longer back the
// guest addresses. Walks the imports only when the registry changed since the last walk.
void refreshImports(const Context& context, HostImports& state, const GuestAllocations::Lease& lease) {
    if (state.device != context.device) {
#ifdef _WIN32
        drainSettles(state);
#endif
        while (!state.imports.empty()) {
            auto node = state.imports.extract(state.imports.begin());
            if (state.device != VK_NULL_HANDLE && state.destroyBuffer != nullptr && state.freeMemory != nullptr) {
                auto parked = std::make_shared<RetiredImport>(state.device, state.destroyBuffer, state.freeMemory, std::move(node));
#ifdef _WIN32
                rememberRetiredDirectImport(state, *parked, false, true);
#endif
                parked->Pin();
                state.parked[state.device].push_back(std::move(parked));
                continue;
            }
#ifdef _WIN32
            GuestArena::GuestArenaUnmapAlias_nid_postfix(node.mapped().alias);
#endif
        }
        state.liveBytes = 0;
        state.labelBytes = 0;
        state.failed.clear();
        state.failedJoins.clear();
        state.failedPieces.clear();
        state.failedBlocks.clear();
        state.refusals.clear();
        state.evictingRefusals.clear();
        state.gateRefusals.clear();
        forgetTrapRefusals(state);
        forgetWaitingJoins(state);
        state.ceiling = 0;
        state.allocationFailures = 0;
        state.allocationFailed = false;
        state.reportNoted = 0;
        state.sparseRunEnds.clear();
        state.sparseRunJoins.clear();
        state.importedAtMap.clear();
        state.device = context.device;
        state.destroyBuffer = context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer");
        state.freeMemory = context.Function<PFN_vkFreeMemory>("vkFreeMemory");
        state.refreshedRanges.clear();
        state.refreshedWindow = 0;
        state.pendingImports.clear();
        state.growth.clear();
        state.growthFloor = std::numeric_limits<std::uint64_t>::max();
        state.growthDue = false;
        state.trappedBuilds.clear();
        state.storedBuilds.clear();
        state.storedBuildsWoken.reset();
        state.heapOwedBytes = 0;
        state.heapOwedFired = false;
        state.refreshedGeneration = 0;
        bumpEpoch(state);
    }
    if (state.destroyBuffer == nullptr) state.destroyBuffer = context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer");
    if (state.freeMemory == nullptr) state.freeMemory = context.Function<PFN_vkFreeMemory>("vkFreeMemory");
    const auto generation = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
    if (generation == state.refreshedGeneration) return;
    state.refreshedGeneration = generation;
    state.gateRefusals.clear();
    forgetTrapRefusalsBefore(state, generation);
    const auto budget = effectiveBudget(context, state);
    const auto window = importWindow.load(std::memory_order_relaxed);
    const bool whole = window == 0 || window != state.refreshedWindow;
    const auto changed = changedSpans(state.refreshedRanges, lease);
    state.refreshedWindow = window;
    auto pending = std::exchange(state.pendingImports, {});
    const auto affected = [&](std::uint64_t base, std::uint64_t bytes) {
        if (whole) return true;
        const auto low = base / window * window;
        const auto high = std::max(low + window, base + bytes);
        const auto found = std::upper_bound(changed.begin(), changed.end(), low, [](std::uint64_t value, const auto& span) { return value < span.second; });
        return found != changed.end() && found->first < high;
    };
    const auto starts = [&](std::uint64_t address) {
        const auto index = leasedIndexContaining(lease, address);
        return index != lease.size() && lease[index]->address == address;
    };
    std::erase_if(state.sparseRunEnds, [&](const auto& entry) { return affected(entry.first, 1) && !starts(entry.first); });
    std::erase_if(state.sparseRunJoins, [&](const auto& entry) { return affected(entry.first, 1) && !starts(entry.first); });
    std::vector<std::pair<std::uint64_t, std::uint64_t>> unwatched;
    std::vector<std::uint64_t> kept;
    static const bool trace = std::getenv("APS5_TRACE_HOST_IMPORT") != nullptr;
    const auto check = [&](std::map<std::uint64_t, HostImport>::iterator it) {
        const bool leased = sameRange(it->second, lease);
        if (leased || stillRegistered(it->second)) {
            settleCarried(it->second);
            if (it->second.unwatched) GuestMemory::UnwatchImportBookkeeping(it->first, it->second.bytes);
            if (leased) kept.push_back(it->first);
            else state.pendingImports.insert(it->first);
            if (trace && !leased) std::fprintf(stderr, "[gpu] host import of 0x%llx+0x%llx kept: the range is missing only from an older lease\n", static_cast<unsigned long long>(it->first), static_cast<unsigned long long>(it->second.bytes));
            return std::next(it);
        }
        if (trace && leasedRangeOwner(lease, it->first, it->first + it->second.bytes) != nullptr) std::fprintf(stderr, "[gpu] host import of 0x%llx+0x%llx retired: the range was mapped again\n", static_cast<unsigned long long>(it->first), static_cast<unsigned long long>(it->second.bytes));
        const auto next = std::next(it);
        noteRetiredUnwatched(unwatched, it->second, lease);
        retireImport(context.device, state, it, lease);
        return next;
    };
    if (whole) {
        for (auto it = state.imports.begin(); it != state.imports.end();) it = check(it);
    } else {
        std::uint64_t unchecked = 0;
        for (const auto& [begin, end] : changed) {
            auto it = state.imports.lower_bound(std::max(begin / window * window, unchecked));
            if (it != state.imports.begin() && std::prev(it)->first >= unchecked && std::prev(it)->first + std::prev(it)->second.bytes > begin) --it;
            while (it != state.imports.end() && it->first / window * window < end) {
                pending.erase(it->first);
                it = check(it);
            }
            unchecked = it == state.imports.end() ? std::numeric_limits<std::uint64_t>::max() : it->first;
        }
        for (const auto base : pending) {
            if (const auto it = state.imports.find(base); it != state.imports.end()) check(it);
        }
    }
    rewatchRetired(state, std::move(unwatched));
    for (auto it = state.failed.begin(); it != state.failed.end();) it = !affected(it->second.base, it->second.bytes) || sameRange(it->second, lease, budget) ? std::next(it) : state.failed.erase(it);
    for (auto it = state.failedPieces.begin(); it != state.failedPieces.end();) it = !affected(it->second.base, it->second.bytes) || sameRun(it->second, exactRun(lease, it->second.base, it->second.bytes)) ? std::next(it) : state.failedPieces.erase(it);
    for (auto it = state.failedJoins.begin(); it != state.failedJoins.end();) it = !affected(it->second.base, it->second.bytes) || sameRun(it->second, joinedRun(lease, it->second.base, it->second.base + it->second.bytes)) ? std::next(it) : state.failedJoins.erase(it);
#ifdef _WIN32
    std::erase_if(state.waitingJoins, [&](const auto& waiting) {
        if (!affected(waiting.first, waiting.second.bytes)) return false;
        const auto run = joinedRun(lease, waiting.first, waiting.first + waiting.second.bytes);
        return run.base != waiting.first || run.bytes != waiting.second.bytes;
    });
#endif
    for (auto it = state.failedBlocks.begin(); it != state.failedBlocks.end();) it = !affected(it->first.first, it->first.second) || sameRun(it->second, exactRun(lease, it->first.first, it->first.second)) ? std::next(it) : state.failedBlocks.erase(it);
    for (auto it = state.refusals.begin(); it != state.refusals.end();) it = !affected(it->first.first, it->first.second) || (stillRefused(state, &it->second, budget) && sameRun(it->second, exactRun(lease, it->first.first, it->first.second))) ? std::next(it) : state.refusals.erase(it);
    for (auto it = state.evictingRefusals.begin(); it != state.evictingRefusals.end();) it = !affected(it->first.first, it->first.second) || (evictingRefusalCurrent(state, it->second, budget) && sameRun(it->second, exactRun(lease, it->first.first, it->first.second))) ? std::next(it) : state.evictingRefusals.erase(it);
    const auto alignment = context.hostImportAlignment;
    for (auto it = state.growth.begin(); it != state.growth.end();) {
        if (!affected(it->first, it->second.end - it->first)) {
            ++it;
            continue;
        }
        const auto desired = desiredRun(lease, it->first, alignment);
        if (!desired || desired->first != it->first || desired->second != it->second.end || peekImport(state, it->first, it->second.end) != nullptr) {
            it = state.growth.erase(it);
            continue;
        }
        if (it->second.blocked == GrowthBlock::Failed) it->second.blocked = GrowthBlock::Untried;
        ++it;
    }
    for (const auto base : kept) {
        const auto found = state.imports.find(base);
        if (found == state.imports.end() || found->second.joined) continue;
        const auto desired = desiredRun(lease, base, alignment);
        if (!desired || desired->first > base || base + found->second.bytes > desired->second || peekImport(state, desired->first, desired->second) != nullptr) continue;
        auto& run = growthAt(state, desired->first, desired->second)->second;
        if (run.blocked == GrowthBlock::Failed) run.blocked = GrowthBlock::Untried;
    }
    resetGrowthFloor(state);
}

void promoteGrowth(const Context& context, HostImports& state, const GuestAllocations::Lease& lease) {
    wakeStoredBuilds(state, true);
    state.growthDue = false;
    state.trappedBuilds.clear();
    retiredPinnedReleased.store(false, std::memory_order_release);
    if (state.growth.empty()) return;
    const auto budget = effectiveBudget(context, state);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> due;
    for (const auto& [begin, run] : state.growth) {
        if (run.blocked == GrowthBlock::Untried || run.blocked == GrowthBlock::Held || (run.blocked == GrowthBlock::Budget && (budget > run.budget || pinnedTotal(state) < run.pinnedBytes))) due.emplace_back(begin, run.end);
    }
    const auto owed = [&](std::uint64_t begin, std::uint64_t end) {
        const auto found = state.growth.find(begin);
        return found != state.growth.end() && found->second.end == end ? found : state.growth.end();
    };
    for (const auto& [begin, end] : due) {
        auto found = owed(begin, end);
        if (found == state.growth.end()) continue;
        found->second.blocked = GrowthBlock::Failed;
        importAllocation(context, state, begin, lease, ImportRequester::Build, 0, false);
        found = owed(begin, end);
        if (found == state.growth.end()) continue;
        const auto desired = desiredRun(lease, begin, context.hostImportAlignment);
        if (!desired || desired->first != begin || desired->second != end || peekImport(state, begin, end) != nullptr) {
            state.growth.erase(found);
            continue;
        }
        if (const auto refused = state.refusals.find({begin, end - begin}); found->second.blocked == GrowthBlock::Failed && refused != state.refusals.end()) found->second = GrowthRun{end, GrowthBlock::Budget, refused->second.budget, refused->second.pinnedBytes};
    }
    resetGrowthFloor(state);
    state.growthDue = false;
}

const HostImport* peekImport(const HostImports& state, std::uint64_t begin, std::uint64_t end) {
    auto found = state.imports.upper_bound(begin);
    if (found == state.imports.begin()) return nullptr;
    --found;
    const auto& entry = found->second;
    return begin < entry.base || end > entry.base + entry.bytes ? nullptr : &entry;
}

const HostImport* findImport(HostImports& state, std::uint64_t begin, std::uint64_t end) {
    if (recentImportsEnabled()) {
        if (const auto* recent = recentImport(state, begin, end)) return recent;
    }
    const auto* entry = peekImport(state, begin, end);
    if (entry != nullptr) {
        entry->lastUse = ++state.useCounter;
        if (recentImportsEnabled()) rememberImport(state, entry);
    }
    return entry;
}

const HostImport* importAccess(const Context& context, HostImports& state, std::uint64_t begin, std::uint64_t end, const GuestAllocations::Lease& lease, ImportRequester requester) {
    if (!runCovers(lease, begin, end)) return findImport(state, begin, end);
    const auto* entry = importAllocation(context, state, begin, lease, requester, end);
    return entry != nullptr && findImport(state, begin, end) == entry ? entry : nullptr;
}

// Whether the imports need reconciling before a lookup: the registry changed since the last walk.
bool importsStale(const Context& context, const HostImports& state) {
    return state.device != context.device || GuestAllocations::GuestAllocationsGeneration_nid_postfix() != state.refreshedGeneration;
}

bool refreshedFromLoggedChanges(const Context& context, HostImports& state) {
    const auto window = importWindow.load(std::memory_order_relaxed);
    if (state.device != context.device || window == 0 || window != state.refreshedWindow) return false;
    auto& spans = state.loggedChanges;
    spans.clear();
    std::uint64_t current = 0;
    if (!GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(state.refreshedGeneration, spans, current)) return false;
    std::sort(spans.begin(), spans.end());
    std::size_t merged = 0;
    for (const auto& span : spans) {
        if (merged != 0 && span.first <= spans[merged - 1].second) spans[merged - 1].second = std::max(spans[merged - 1].second, span.second);
        else spans[merged++] = span;
    }
    spans.resize(merged);
    const auto touched = [&](std::uint64_t base, std::uint64_t bytes) {
        const auto low = base / window * window;
        const auto high = std::max(low + window, base + bytes);
        const auto found = std::upper_bound(spans.begin(), spans.end(), low, [](std::uint64_t value, const auto& span) { return value < span.second; });
        return found != spans.end() && found->first < high;
    };
    for (const auto& [key, failure] : state.failed) {
        if (touched(failure.base, failure.bytes)) return false;
    }
    for (const auto& [key, failure] : state.failedJoins) {
        if (touched(failure.base, failure.bytes)) return false;
    }
#ifdef _WIN32
    for (const auto& [base, waiting] : state.waitingJoins) {
        if (touched(base, waiting.bytes)) return false;
    }
#endif
    for (const auto& [key, failure] : state.failedBlocks) {
        if (touched(key.first, key.second)) return false;
    }
    for (const auto& [key, refusal] : state.refusals) {
        if (touched(key.first, key.second)) return false;
    }
    for (const auto& [key, refusal] : state.evictingRefusals) {
        if (touched(key.first, key.second)) return false;
    }
    for (const auto& [begin, run] : state.growth) {
        if (touched(begin, run.end - begin)) return false;
    }
    for (const auto& [base, end] : state.sparseRunEnds) {
        if (touched(base, 1)) return false;
    }
    for (const auto& [base, joins] : state.sparseRunJoins) {
        if (touched(base, 1)) return false;
    }
    auto& checked = state.loggedImports;
    checked.clear();
    std::uint64_t unchecked = 0;
    for (const auto& [begin, end] : spans) {
        auto it = state.imports.lower_bound(std::max(begin / window * window, unchecked));
        if (it != state.imports.begin() && std::prev(it)->first >= unchecked && std::prev(it)->first + std::prev(it)->second.bytes > begin) --it;
        for (; it != state.imports.end() && it->first / window * window < end; ++it) checked.push_back(&it->second);
        unchecked = it == state.imports.end() ? std::numeric_limits<std::uint64_t>::max() : it->first;
    }
    const auto walked = checked.size();
    for (const auto base : state.pendingImports) {
        const auto seen = std::lower_bound(checked.begin(), checked.begin() + walked, base, [](const HostImport* entry, std::uint64_t value) { return entry->base < value; });
        if (seen != checked.begin() + walked && (*seen)->base == base) continue;
        if (const auto found = state.imports.find(base); found != state.imports.end()) checked.push_back(&found->second);
    }
    auto& mapped = state.loggedMapped;
    mapped.clear();
    for (const auto* entry : checked) {
        if (entry->carried) return false;
        for (const auto& range : entry->ranges) mapped.emplace_back(range);
    }
    const auto local = mapped.empty() ? GuestAllocations::Lease{} : GuestAllocations::GuestAllocationsAcquireMapped_nid_no_patch(mapped);
    mapped.clear();
    for (const auto* entry : checked) {
        if (!sameRange(*entry, local)) return false;
    }
    const auto alignment = context.hostImportAlignment;
    for (const auto* entry : checked) {
        if (entry->unwatched) GuestMemory::UnwatchImportBookkeeping(entry->base, entry->bytes);
        if (entry->joined) continue;
        const auto desired = desiredRun(local, entry->base, alignment);
        if (!desired || desired->first > entry->base || entry->base + entry->bytes > desired->second || peekImport(state, desired->first, desired->second) != nullptr) continue;
        auto& run = growthAt(state, desired->first, desired->second)->second;
        if (run.blocked == GrowthBlock::Failed) run.blocked = GrowthBlock::Untried;
    }
    resetGrowthFloor(state);
    state.refreshedGeneration = current;
    state.gateRefusals.clear();
    forgetTrapRefusalsBefore(state, current);
    state.pendingImports.clear();
    return true;
}

// The mirror registry: by range base. The map is protected by `mutex` (findMirror runs in a build's
// unlocked stage A, UploadPrepare); the mirrors' contents (fills, refreshes, sweeps) change under
// GuestMemory::GpuMutex only (every completion and every stage B holds it). APS5_NO_LEASE_MIRROR=1
// restores copies.
struct ImageMirrors {
    AgcDriver::Mutex mutex;
    VkDevice device = VK_NULL_HANDLE;
    std::map<std::uint64_t, std::shared_ptr<ImageMirror>> entries;
    std::set<std::uint64_t> failed;
    std::uint64_t heapBytes = 0;
    // APS5_PROFILE_DRAW counters, reported every 10 s as [buffers] image mirrors.
    std::uint64_t builds = 0;
    std::uint64_t heapRefills = 0;
    std::uint64_t heapUnwatched = 0;
    std::uint64_t heapImported = 0;
    std::uint64_t heapImportedBytes = 0;
    std::uint64_t subranges = 0;
    std::uint64_t sparseBinds = 0;
    std::uint64_t rebuilds = 0;
    std::uint64_t refreshes = 0;
    std::uint64_t blocksCompared = 0;
    std::uint64_t blocksCopied = 0;
    // Refreshes that had to wait for recorded work writing the range.
    std::uint64_t syncs = 0;
    std::uint64_t serials = 0;
    std::uint64_t version = 0;
    std::uint64_t pinnedSpace = 0;
    std::uint64_t pinnedVersion = 0;
    std::uint64_t sweeps = 0;
    std::uint64_t heapChecks = 0;
    std::uint64_t evictions = 0;
    std::uint64_t dispatchCounter = 0;
    std::chrono::steady_clock::time_point lastReport = std::chrono::steady_clock::now();
};

// APS5_PROFILE_DRAW: the parts of one address-based build (see GuestBufferMemory::CountAddressBuild),
// timed on the building thread by AcquireRegistered, summed into the totals with the caller's
// snapshot compares and printed as the [address] line every 10 s.
struct AddressBuildTiming {
    double leaseUs = 0;
    double importsUs = 0;
    double mirrorsUs = 0;
    double compareUs = 0;
    std::uint64_t blocksCompared = 0;
    std::uint64_t blocksCopied = 0;
};

AddressBuildTiming& ThreadAddressTiming() {
    thread_local AddressBuildTiming timing;
    return timing;
}

struct AddressBuildTotals {
    AgcDriver::Mutex mutex;
    std::uint64_t builds = 0;
    AddressBuildTiming sums;
    double snapshotsUs = 0;
    BdaResources::TableCacheStats tableSeen;
    AddressSpaceStats spaceSeen;
    std::chrono::steady_clock::time_point lastReport = std::chrono::steady_clock::now();
};

AddressBuildTotals& AddressBuilds() {
    static AddressBuildTotals totals;
    return totals;
}

ImageMirrors& Mirrors() {
    static ImageMirrors mirrors;
    return mirrors;
}

using SnapshotCopies = Detail::SnapshotCopies;

SnapshotCopies& SnapshotCopyCache() {
    static SnapshotCopies copies;
    return copies;
}

std::shared_ptr<Buffer> snapshotCopy(const Context& context, std::uint64_t address, std::span<const std::byte> bytes, VkBufferUsageFlags usage, bool& copied) {
    copied = false;
    auto& copies = SnapshotCopyCache();
    std::lock_guard lock(copies.mutex);
    if (copies.device != context.device) {
        copies.Clear();
        copies.device = context.device;
    }
    const SnapshotCopies::Key key{address, bytes.size(), usage};
    if (const auto found = copies.entries.find(key); found != copies.entries.end()) {
        if (std::memcmp(found->second.bytes.data(), bytes.data(), bytes.size()) == 0) {
            copies.recency.splice(copies.recency.end(), copies.recency, found->second.recent);
            return found->second.buffer;
        }
        copies.recency.erase(found->second.recent);
        copies.bytes -= bytes.size();
        copies.entries.erase(found);
    }
    auto buffer = std::make_shared<Buffer>(context, bytes.size(), usage);
    std::memcpy(buffer->Bytes().data(), bytes.data(), bytes.size());
    copied = true;
    if (bytes.size() > SnapshotCopies::Budget) return buffer;
    while (!copies.recency.empty() && (copies.bytes + bytes.size() > SnapshotCopies::Budget || copies.entries.size() >= SnapshotCopies::MaxEntries)) {
        const auto oldest = copies.entries.find(copies.recency.front());
        copies.bytes -= std::get<1>(oldest->first);
        copies.entries.erase(oldest);
        copies.recency.pop_front();
    }
    copies.Insert(key, buffer, bytes);
    return buffer;
}

struct UploadCopies {
    struct SparseSpan {
        std::uint64_t first;
        std::uint64_t last;
        std::uint64_t generation;
    };
    using Spans = std::vector<SparseSpan>;
    using Key = std::tuple<std::uint64_t, std::size_t, VkBufferUsageFlags>;
    using Pieces = std::vector<std::pair<std::uint64_t, std::uint64_t>>;
    AgcDriver::Mutex mutex;
    VkDevice device = VK_NULL_HANDLE;
    struct Entry {
        std::shared_ptr<Buffer> buffer;
        std::uint64_t generation = 0;
        Pieces pieces;
        std::shared_ptr<const Spans> sparseSpans;
        std::list<Key>::iterator recent;
    };
    std::map<Key, Entry> entries;
    std::list<Key> recency;
    std::size_t bytes = 0;
    std::optional<Key> oversized;
    std::uint64_t oversizedPresent = 0;
};

std::size_t uploadCacheBudget() {
    static const std::size_t bytes = [] {
        const char* value = std::getenv("APS5_UPLOAD_CACHE_MIB");
        return static_cast<std::size_t>(value != nullptr ? std::strtoull(value, nullptr, 10) : 512ull) << 20u;
    }();
    return bytes;
}

constexpr std::size_t uploadCacheEntries = 256;

UploadCopies& UploadCopyCache() {
    static UploadCopies copies;
    return copies;
}

void resetUploadCache(UploadCopies& copies, VkDevice device) {
    copies.entries.clear();
    copies.recency.clear();
    copies.bytes = 0;
    copies.oversized.reset();
    copies.device = device;
}

void eraseUploaded(UploadCopies& copies, std::map<UploadCopies::Key, UploadCopies::Entry>::iterator found) {
    if (copies.oversized == found->first) {
        copies.oversized.reset();
    } else {
        copies.recency.erase(found->second.recent);
        copies.bytes -= std::get<1>(found->first);
    }
    copies.entries.erase(found);
}

std::uint64_t collectUploadWrites(std::uint64_t begin, bool sparse, const UploadCopies::Pieces& backed, std::size_t bytes) {
    if (!GuestMemory::WriteWatched()) return 0;
    if (!sparse) return GuestMemory::CollectWrites(begin, bytes);
    std::uint64_t generation = 0;
    for (const auto& [first, last] : backed) {
        generation = GuestMemory::CollectWrites(first, static_cast<std::size_t>(last - first));
        if (generation == 0) return 0;
    }
    return generation;
}

bool uploadUnchanged(std::uint64_t begin, bool sparse, const UploadCopies::Pieces& backed, std::size_t bytes, std::uint64_t generation) {
    if (generation == 0) return false;
    if (!sparse) return GuestMemory::CollectWritesUncached(begin, bytes) != 0 && GuestMemory::UnchangedSince(begin, bytes, generation);
    for (const auto& [first, last] : backed) {
        const auto size = static_cast<std::size_t>(last - first);
        if (GuestMemory::CollectWritesUncached(first, size) == 0 || !GuestMemory::UnchangedSince(first, size, generation)) return false;
    }
    return true;
}

std::shared_ptr<Buffer> findUploaded(const Context& context, std::uint64_t begin, bool sparse, const UploadCopies::Pieces& backed, std::size_t bytes, VkBufferUsageFlags usage, std::uint64_t& generation) {
    generation = 0;
    if (uploadCacheBudget() == 0) return nullptr;
    auto& copies = UploadCopyCache();
    const UploadCopies::Key key{begin, bytes, usage};
    {
        std::lock_guard lock(copies.mutex);
        if (copies.device != context.device) {
            resetUploadCache(copies, context.device);
            return nullptr;
        }
        const auto found = copies.entries.find(key);
        if (found == copies.entries.end() || found->second.pieces != backed) return nullptr;
        generation = found->second.generation;
    }
    if (!uploadUnchanged(begin, sparse, backed, bytes, generation)) return nullptr;
    std::lock_guard lock(copies.mutex);
    const auto found = copies.entries.find(key);
    if (found == copies.entries.end() || found->second.generation != generation) return nullptr;
    if (copies.oversized == key) copies.oversizedPresent = Recorder::Presents();
    else copies.recency.splice(copies.recency.end(), copies.recency, found->second.recent);
    return found->second.buffer;
}

void observeSparseSpans(const UploadCopies::Pieces& pieces, UploadCopies::Spans& spans) {
    constexpr std::uint64_t blockBytes = 64 * 1024;
    spans.clear();
    for (const auto& [first, last] : pieces) {
        const auto generation = GuestMemory::CollectWritesUncached(first, last - first);
        if (generation || last - first <= blockBytes || !GuestMemory::WriteWatched()) {
            spans.push_back({first, last, generation});
            continue;
        }
        for (auto address = first; address < last;) {
            const auto bytes = std::min(blockBytes - address % blockBytes, last - address);
            const auto stamp = GuestMemory::CollectWritesUncached(address, bytes);
            if (address != first && (spans.back().generation == 0) == (stamp == 0)) {
                spans.back().last = address + bytes;
                spans.back().generation = std::min(spans.back().generation, stamp);
            } else {
                spans.push_back({address, address + bytes, stamp});
            }
            address += bytes;
        }
    }
}

std::shared_ptr<Buffer> refreshSparseUpload(const Context& context, const UploadCopies::Key& key, const UploadCopies::Pieces& pieces, UploadCopies::Spans& spans) {
    auto& copies = UploadCopyCache();
    std::shared_ptr<Buffer> buffer;
    bool exclusive = false;
    {
        std::lock_guard lock(copies.mutex);
        if (copies.device != context.device) return nullptr;
        const auto found = copies.entries.find(key);
        if (found == copies.entries.end() || !found->second.sparseSpans || found->second.pieces != pieces) return nullptr;
        spans = *found->second.sparseSpans;
        exclusive = (std::get<2>(key) & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) == 0 && found->second.buffer.use_count() == 1;
        buffer = found->second.buffer;
        if (exclusive) eraseUploaded(copies, found);
    }

    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::BufferUpload);
    const auto target = buffer->Bytes();
    const auto begin = std::get<0>(key);
    const bool copyUntracked = exclusive && std::none_of(spans.begin(), spans.end(), [](const auto& span) { return span.generation != 0; });
    if (!copyUntracked) {
        for (const auto& [first, last] : pieces) {
            GuestMemory::GuardRead(first, last - first);
            GuestMemory::FlushGpuWrites(first, last - first);
        }
    }
    std::size_t compared = 0, copied = 0, tracked = 0;
    for (auto& [first, last, generation] : spans) {
        const auto size = static_cast<std::size_t>(last - first);
        const auto previous = generation;
        if (copyUntracked) {
            generation = GuestMemory::CollectWritesUncached(first, size);
            GuestMemory::Read(first, target.subspan(first - begin, size));
            copied += size;
            continue;
        }
        generation = GuestMemory::CollectWritesUncached(first, size);
        if (previous && generation && GuestMemory::UnchangedSince(first, size, previous)) {
            tracked += size;
            continue;
        }
        constexpr std::size_t refreshBytes = 256 * 1024;
        for (auto address = first; address < last;) {
            const auto count = exclusive ? std::min<std::uint64_t>(refreshBytes, last - address) : last - address;
            const auto chunk = target.subspan(address - begin, count);
            compared += count;
            if (GuestMemory::CompareMapped(address, chunk) != GuestMemory::Compare::Equal) {
                if (!exclusive) return nullptr;
                GuestMemory::Read(address, chunk);
                copied += count;
            }
            address += count;
        }
    }
    static const bool trace = std::getenv("APS5_TRACE_BIGBUF") != nullptr;
    if (trace) std::fprintf(stderr, "[sparse-refresh] begin=%llx bytes=%zu exclusive=%d tracked=%zu compared=%zu copied=%zu\n", static_cast<unsigned long long>(std::get<0>(key)), std::get<1>(key), exclusive, tracked, compared, copied);
    AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::BufferUpload, copied);
    return buffer;
}

void insertUploaded(const Context& context, std::uint64_t begin, const UploadCopies::Pieces& backed, std::size_t bytes, VkBufferUsageFlags usage, const std::shared_ptr<Buffer>& buffer, std::uint64_t generation, std::shared_ptr<const UploadCopies::Spans> sparseSpans = {}) {
    const auto budget = uploadCacheBudget();
    if (budget == 0 || (!generation && !sparseSpans)) return;
    auto& copies = UploadCopyCache();
    const UploadCopies::Key key{begin, bytes, usage};
    std::lock_guard lock(copies.mutex);
    if (copies.device != context.device) resetUploadCache(copies, context.device);
    if (const auto found = copies.entries.find(key); found != copies.entries.end()) eraseUploaded(copies, found);
    if (bytes > budget) {
        if (copies.oversized) eraseUploaded(copies, copies.entries.find(*copies.oversized));
        copies.entries.emplace(key, UploadCopies::Entry{buffer, generation, backed, std::move(sparseSpans), copies.recency.end()});
        copies.oversized = key;
        copies.oversizedPresent = Recorder::Presents();
        return;
    }
    while (!copies.recency.empty() && (copies.bytes + bytes > budget || copies.recency.size() >= uploadCacheEntries)) eraseUploaded(copies, copies.entries.find(copies.recency.front()));
    copies.recency.push_back(key);
    copies.entries.emplace(key, UploadCopies::Entry{buffer, generation, backed, std::move(sparseSpans), std::prev(copies.recency.end())});
    copies.bytes += bytes;
}

void forgetUploaded(const Context& context, std::uint64_t begin, std::size_t bytes, VkBufferUsageFlags usage) {
    auto& copies = UploadCopyCache();
    std::lock_guard lock(copies.mutex);
    if (copies.device != context.device) return;
    if (const auto found = copies.entries.find({begin, bytes, usage}); found != copies.entries.end()) eraseUploaded(copies, found);
}

void forgetOversizedUpload(const Context& context) {
    auto& copies = UploadCopyCache();
    std::lock_guard lock(copies.mutex);
    if (copies.device == context.device && copies.oversized) eraseUploaded(copies, copies.entries.find(*copies.oversized));
}

bool mirrorsEnabled() {
    static const bool disabled = std::getenv("APS5_NO_LEASE_MIRROR") != nullptr;
    return !disabled;
}

std::atomic<std::uint64_t> heapMirrorMemoryLimit{std::numeric_limits<std::uint64_t>::max()};

std::atomic<std::int64_t> heapMirrorLimitLoweredMs{0};

std::uint64_t heapMirrorBudget() {
    auto limit = heapMirrorMemoryLimit.load(std::memory_order_acquire);
    if (limit != std::numeric_limits<std::uint64_t>::max()) {
        const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        if (nowMs - heapMirrorLimitLoweredMs.load(std::memory_order_acquire) >= 30000 && heapMirrorMemoryLimit.compare_exchange_strong(limit, std::numeric_limits<std::uint64_t>::max(), std::memory_order_acq_rel)) limit = std::numeric_limits<std::uint64_t>::max();
    }
    if (const auto test = testHeapMirrorBudget.load(std::memory_order_acquire); test != 0) return std::min(test, limit);
    static const std::uint64_t bytes = [] {
        const char* value = std::getenv("APS5_HEAP_MIRROR_MIB");
        return (value ? std::strtoull(value, nullptr, 10) : 24576ull) << 20u;
    }();
    return std::min(bytes, limit);
}

std::string heapMirrorError(std::uint64_t address, std::uint64_t bytes, std::uint64_t held, std::string_view reason) {
    constexpr std::string_view prefix = "AGC graphics: ";
    if (reason.starts_with(prefix)) reason.remove_prefix(prefix.size());
    char where[64];
    std::snprintf(where, sizeof(where), "heap mirror of 0x%llx+0x%llx: ", static_cast<unsigned long long>(address), static_cast<unsigned long long>(bytes));
    char holding[96];
    std::snprintf(holding, sizeof(holding), "; heap mirrors hold %llu MiB of %llu MiB (APS5_HEAP_MIRROR_MIB)", static_cast<unsigned long long>(held >> 20u), static_cast<unsigned long long>(heapMirrorBudget() >> 20u));
    return std::string(prefix) + where + std::string(reason) + holding;
}

void sweepMirrors(std::uint64_t neededBytes = 0, std::uint64_t protectAddress = 0);

void unlistMirror(ImageMirrors& state, ImageMirror& mirror) {
    if (!mirror.listed) return;
    state.heapBytes -= mirror.accounted;
    mirror.listed = false;
}

struct JoinedHeapRange {
    std::vector<std::weak_ptr<const GuestAllocations::Range>> members;
    std::shared_ptr<const GuestAllocations::Range> range;
};

struct JoinedHeapRanges {
    std::mutex mutex;
    std::map<std::uint64_t, JoinedHeapRange> entries;
};

JoinedHeapRanges& JoinedHeaps() {
    static JoinedHeapRanges ranges;
    return ranges;
}

bool releaseExpiredJoinedHeaps() {
    std::vector<std::shared_ptr<const GuestAllocations::Range>> released;
    {
        auto& joined = JoinedHeaps();
        std::lock_guard lock(joined.mutex);
        for (auto it = joined.entries.begin(); it != joined.entries.end();) {
            const auto& members = it->second.members;
            if (std::none_of(members.begin(), members.end(), [](const auto& member) { return member.expired(); })) {
                ++it;
                continue;
            }
            released.push_back(std::move(it->second.range));
            it = joined.entries.erase(it);
        }
    }
    return !released.empty();
}

std::uint64_t blockBytes(const GuestRuns& runs) {
    constexpr std::uint64_t block = ResidentBuffer::BlockBytes;
    std::uint64_t blocks = 0;
    std::uint64_t last = 0;
    bool any = false;
    for (const auto& [first, end] : runs) {
        if (first >= end) continue;
        auto index = first / block;
        if (any && index == last) ++index;
        if (index <= (end - 1) / block) blocks += (end - 1) / block - index + 1;
        last = (end - 1) / block;
        any = true;
    }
    return blocks * block;
}

void reserveHeapBytes(std::uint64_t address, std::uint64_t bytes, std::uint64_t need) {
    auto& state = Mirrors();
    for (int attempt = 0;; ++attempt) {
        {
            std::lock_guard lock(state.mutex);
            std::uint64_t held = state.heapBytes;
            if (const auto found = state.entries.find(address); found != state.entries.end() && found->second->heap && found->second->listed) held -= found->second->accounted;
            if (held + need <= heapMirrorBudget()) {
                state.heapBytes += need;
                return;
            }
            if (attempt != 0 && (held == 0 || heapMirrorBudget() < HeapMirrorSlabBudget()) && held + need <= HeapMirrorSlabBudget()) {
                state.heapBytes += need;
                return;
            }
            if (attempt != 0) throw std::runtime_error(heapMirrorError(address, bytes, held, "past the budget"));
        }
        sweepMirrors(need, address);
    }
}

bool shrinkHeapMirrorBudget(const std::runtime_error& error) {
    constexpr std::uint64_t step = std::uint64_t{256} << 20u;
    if (dynamic_cast<const HeapMirrorSlabRefused*>(&error) == nullptr) return false;
    auto& state = Mirrors();
    std::uint64_t held = 0;
    {
        std::lock_guard lock(state.mutex);
        held = state.heapBytes;
    }
    if (held <= step) return false;
    heapMirrorLimitLoweredMs.store(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(), std::memory_order_release);
    heapMirrorMemoryLimit.store(held - step, std::memory_order_release);
    std::fprintf(stderr, "[gpu] device memory refused a heap mirror slab; heap mirror budget lowered to %llu MiB\n", static_cast<unsigned long long>((held - step) >> 20u));
    return true;
}

void growResident(ImageMirror& mirror, const GuestRuns& runs) {
    if (mirror.resident == nullptr) return;
    const auto need = mirror.resident->UnboundBytes(runs);
    if (need == 0) return;
    auto& state = Mirrors();
    bool counted = false;
    for (int attempt = 0; !counted; ++attempt) {
        {
            std::lock_guard lock(state.mutex);
            if (!mirror.listed) break;
            if (state.heapBytes + need <= heapMirrorBudget() || (attempt != 0 && (state.heapBytes <= mirror.accounted || heapMirrorBudget() < HeapMirrorSlabBudget()) && state.heapBytes + need <= HeapMirrorSlabBudget())) {
                state.heapBytes += need;
                mirror.accounted += need;
                counted = true;
                break;
            }
            if (attempt != 0) throw std::runtime_error(heapMirrorError(mirror.base, mirror.reserved, state.heapBytes, "past the budget"));
        }
        sweepMirrors(need, mirror.base);
    }
    bool waive = false;
    for (int attempt = 0;; ++attempt) try {
        const WaiveHeapMirrorSlabRefusal waived(waive);
        mirror.resident->Bind(runs);
        break;
    } catch (const std::runtime_error& error) {
        if (attempt < 8 && shrinkHeapMirrorBudget(error)) {
            sweepMirrors(need, mirror.base);
            continue;
        }
        if (!waive && dynamic_cast<const HeapMirrorSlabRefused*>(&error) != nullptr) {
            waive = true;
            continue;
        }
        std::uint64_t held = 0;
        {
            std::lock_guard lock(state.mutex);
            if (counted && mirror.listed) {
                state.heapBytes -= need;
                mirror.accounted -= need;
            }
            held = state.heapBytes;
        }
        throw std::runtime_error(heapMirrorError(mirror.base, mirror.reserved, held, error.what()));
    }
}

std::uint64_t mirrorStart(const ImageMirror& mirror) {
    return mirror.resident != nullptr ? mirror.resident->Origin() : mirror.base;
}

VkBuffer mirrorHandle(const ImageMirror& mirror) {
    return mirror.resident != nullptr ? mirror.resident->Handle() : mirror.buffer->Handle();
}

VkDeviceAddress mirrorAddress(const ImageMirror& mirror) {
    return mirror.resident != nullptr ? mirror.resident->DeviceAddress() : mirror.buffer->DeviceAddress();
}

bool sameRange(const std::weak_ptr<const GuestAllocations::Range>& mirrored, const std::shared_ptr<const GuestAllocations::Range>& range) {
    return !mirrored.owner_before(range) && !range.owner_before(mirrored);
}

// One 64 KiB (or shorter, at a range's ends) block of a writable mirror to compare with guest memory.
struct RefreshBlock {
    ImageMirror* mirror;
    std::uint64_t address;
    std::size_t length;
    std::uint64_t generation = 0;
    std::uint8_t fill = 0;
    mutable bool unchanged = false;
};

constexpr std::uint8_t SparseCopy = 1;
constexpr std::uint8_t SparseZero = 2;

// Compares a block's guest bytes with the mirror's shadow and copies a changed block into the device
bool compareBlock(const RefreshBlock& block) {
    const auto offset = static_cast<std::size_t>(block.address - block.mirror->base);
    const auto* guest = reinterpret_cast<const std::byte*>(block.address);
    if (block.mirror->resident != nullptr) {
        auto* target = block.mirror->resident->Block(block.address);
        if (block.fill == SparseZero) {
            if (target != nullptr) std::memset(target, 0, block.length);
            return true;
        }
        const auto index = static_cast<std::size_t>(block.address / 65536 - block.mirror->base / 65536);
        if (target != nullptr && block.fill == 0 && block.generation != 0 && block.mirror->imagePublished[index] == 0 && std::memcmp(target, guest, block.length) == 0) {
            block.mirror->generations[index] = block.generation;
            block.unchanged = true;
            return false;
        }
        if (target != nullptr) std::memcpy(target, guest, block.length);
        if (block.fill == 0) {
            block.mirror->generations[index] = block.generation;
            block.mirror->imagePublished[index] = 0;
        }
        return target != nullptr;
    }
    if (block.fill != 0) {
        auto* target = block.mirror->buffer->Bytes().data() + offset;
        if (block.fill == SparseZero) std::memset(target, 0, block.length);
        else std::memcpy(target, guest, block.length);
        AgcDriver::PerformanceTrace::Transferred(block.mirror->heap ? AgcDriver::TransferReason::ResidentMirror : AgcDriver::TransferReason::InputMirror, block.length);
        return true;
    }
    if (block.mirror->heap) {
        const auto index = static_cast<std::size_t>(block.address / 65536 - block.mirror->base / 65536);
        auto* target = block.mirror->buffer->Bytes().data() + offset;
        const bool same = block.generation != 0 && std::memcmp(target, guest, block.length) == 0;
        if (!same) {
            std::memcpy(target, guest, block.length);
            AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::ResidentMirror, block.length);
        }
        block.mirror->generations[index] = block.generation;
        return !same;
    }
    if (std::memcmp(block.mirror->shadow.data() + offset, guest, block.length) == 0) return false;
    std::memcpy(block.mirror->buffer->Bytes().data() + offset, guest, block.length);
    std::memcpy(block.mirror->shadow.data() + offset, guest, block.length);
    AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::InputMirror, block.length);
    return true;
}

class RefreshPool {
public:
    static RefreshPool& Get() {
        if (instance == nullptr) instance = new RefreshPool;
        return *instance;
    }

    static void Shutdown() {
        delete std::exchange(instance, nullptr);
    }

    // Compares `blocks` and returns how many were copied.
    std::uint64_t Run(std::span<const RefreshBlock> blocks) {
        // Small jobs are not worth waking the helpers (a sub-range refresh at Upload is a few blocks).
        if (helpers == 0 || blocks.size() < 8) {
            std::uint64_t copied = 0;
            for (const auto& block : blocks) copied += compareBlock(block) ? 1 : 0;
            return copied;
        }
        // Every caller holds the device lock today; the pool serializes its jobs regardless.
        std::lock_guard running(runMutex);
        const bool gpuHolder = GuestMemory::GpuMutex().HeldByThisThread();
        {
            std::lock_guard lock(mutex);
            job = blocks;
            jobGpuHolder = gpuHolder;
            next.store(0, std::memory_order_relaxed);
            copiedBlocks.store(0, std::memory_order_relaxed);
            finished = 0;
            ++serial;
        }
        wake.notify_all();
        work(blocks);
        std::unique_lock lock(mutex);
        done.wait(lock, [&] { return finished == helpers; });
        job = {};
        jobGpuHolder = false;
        return copiedBlocks.load(std::memory_order_relaxed);
    }

private:
    RefreshPool() {
        static const bool disabled = std::getenv("APS5_NO_PARALLEL_MIRROR_REFRESH") != nullptr;
        const char* text = std::getenv("APS5_MIRROR_REFRESH_THREADS");
        const auto requested = text != nullptr ? std::atoi(text) : 3;
        const auto wanted = disabled ? 0u : static_cast<unsigned>(std::clamp(requested, 0, 16));
        for (unsigned i = 0; i < wanted; ++i) {
            threads.push_back(Libc::StartHostJThread([this](std::stop_token token) {
                CpuTopology::PinHelperThread("mirror refresh");
                helper(token);
            }));
            ++helpers;
        }
    }

    // Takes blocks until none is left.
    void work(std::span<const RefreshBlock> blocks) {
        std::uint64_t copied = 0;
        for (auto index = next.fetch_add(1, std::memory_order_relaxed); index < blocks.size(); index = next.fetch_add(1, std::memory_order_relaxed)) copied += compareBlock(blocks[index]) ? 1 : 0;
        copiedBlocks.fetch_add(copied, std::memory_order_relaxed);
    }

    void helper(std::stop_token token) {
        std::uint64_t seen = 0;
        for (;;) {
            std::span<const RefreshBlock> blocks;
            bool gpuHolder = false;
            {
                std::unique_lock lock(mutex);
                if (!wake.wait(lock, token, [&] { return serial != seen; })) return;
                seen = serial;
                blocks = job;
                gpuHolder = jobGpuHolder;
            }
            {
                const CompareHelperScope scope(gpuHolder);
                work(blocks);
            }
            {
                std::lock_guard lock(mutex);
                ++finished;
            }
            done.notify_all();
        }
    }

    inline static RefreshPool* instance = nullptr;
    unsigned helpers = 0;
    AgcDriver::Mutex runMutex;
    std::mutex mutex;
    std::condition_variable_any wake;
    std::condition_variable done;
    std::span<const RefreshBlock> job;
    bool jobGpuHolder = false;
    std::uint64_t serial = 0;
    unsigned finished = 0;
    std::atomic<std::size_t> next{0};
    std::atomic<std::uint64_t> copiedBlocks{0};
    std::vector<std::jthread> threads;
};

// The device-lock work before [address, address + bytes) of a writable mirror can be compared with
// guest memory: recorded GPU work that writes the range (a descriptor dispatch bound to a sub-range)
// completes first, so its results reach the guest and the shadow before the compare and no batch
// writes a block being replaced; GPU reads of the mirror by earlier recorded work (an address-based
// dispatch whose lease is released at completion) see the newer bytes, as they would on hardware.
void syncRange(std::uint64_t address, std::uint64_t bytes) {
    // Named for the [hooksync] attribution: the flush goes through the hook, which waits when
    // recorded work notes a write inside the range (a descriptor written inside a writable exe
    // range; the lease itself maps the range read-only). The access is the whole range.
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::MirrorRefresh);
    GuestMemory::FlushGpuWrites(address, static_cast<std::size_t>(bytes));
    auto& state = Mirrors();
    if (auto* recorder = Recorder::Active(); recorder != nullptr && recorder->PendingWriteOverlaps(address, static_cast<std::size_t>(bytes))) {
        Recorder::CountSync(4);
        ++state.syncs;
        recorder->Sync();
    }
    ++state.refreshes;
}

void prepareRange(std::uint64_t address, std::uint64_t bytes) {
    Require(GuestMemory::Accessible(reinterpret_cast<const void*>(address), static_cast<std::size_t>(bytes), false, GuestMemory::Protection::Logical), "image mirror range became inaccessible");
    syncRange(address, bytes);
}

void syncHeapRange(std::uint64_t address, std::uint64_t bytes, std::span<ImageMirror* const> mirrors) {
    const bool resident = !mirrors.empty() && std::all_of(mirrors.begin(), mirrors.end(), [](const ImageMirror* mirror) { return mirror->resident != nullptr; });
    if (publishing == nullptr || !resident || !StorageTexture::MirrorPublishEnabled()) {
        if (publishing != nullptr && !resident && StorageTexture::MirrorPublishEnabled() && StorageTexture::AnyPendingOverlaps(std::array<std::pair<std::uint64_t, std::uint64_t>, 1>{{{address, address + bytes}}})) StorageTexture::NoteMirrorPublishFallback(StorageTexture::MirrorFallback::Copied, bytes);
        syncRange(address, bytes);
        return;
    }
    std::vector<std::shared_ptr<StorageTexture>> deferred;
    const auto since = GuestMemory::TrackerGeneration();
    {
        const StorageTexture::MirrorPublishScope scope(deferred, address, static_cast<std::size_t>(bytes));
        syncRange(address, bytes);
    }
    for (auto& image : deferred) {
        const auto imageBegin = image->Descriptor().baseAddress;
        const auto imageEnd = imageBegin + image->GuestBytes();
        for (auto* mirror : mirrors) {
            if (imageBegin < mirror->base + mirror->bytes && mirror->base < imageEnd) publishing->push_back({image, mirror->base, mirror->serial, since});
        }
    }
}

void prepareHeapRange(std::uint64_t address, std::uint64_t bytes, std::span<ImageMirror* const> mirrors) {
    Require(GuestMemory::Accessible(reinterpret_cast<const void*>(address), static_cast<std::size_t>(bytes), false, GuestMemory::Protection::Logical), "image mirror range became inaccessible");
    syncHeapRange(address, bytes, mirrors);
}

bool prepareRefresh(ImageMirror& mirror, std::uint64_t address, std::uint64_t bytes) {
    if ((!mirror.writable && !mirror.heap) || bytes == 0) return false;
    prepareRange(address, bytes);
    return true;
}

void appendBlocks(std::vector<RefreshBlock>& blocks, ImageMirror& mirror, std::uint64_t address, std::uint64_t bytes) {
    constexpr std::uint64_t block = 65536;
    const auto end = address + bytes;
    for (auto at = address; at < end;) {
        const auto next = std::min(end, (at / block + 1) * block);
        blocks.push_back({&mirror, at, static_cast<std::size_t>(next - at)});
        at = next;
    }
}

// Compares the gathered blocks (of one or many mirrors) and counts them.
void bindHeapBlocks(std::span<const RefreshBlock> blocks) {
    std::vector<std::pair<ImageMirror*, GuestRuns>> wanted;
    for (const auto& block : blocks) {
        if (block.mirror->resident == nullptr || block.fill == SparseZero) continue;
        if (block.mirror->resident->Block(block.address) == nullptr && GuestBytesZero(block.address, block.address + block.length)) continue;
        if (wanted.empty() || wanted.back().first != block.mirror) {
            const auto found = std::find_if(wanted.begin(), wanted.end(), [&](const auto& entry) { return entry.first == block.mirror; });
            if (found == wanted.end()) wanted.emplace_back(block.mirror, GuestRuns{});
            else std::rotate(found, std::next(found), wanted.end());
        }
        auto& runs = wanted.back().second;
        if (!runs.empty() && runs.back().second == block.address) runs.back().second = block.address + block.length;
        else runs.emplace_back(block.address, block.address + block.length);
    }
    for (auto& [mirror, runs] : wanted) {
        std::sort(runs.begin(), runs.end());
        growResident(*mirror, runs);
    }
}

void compareBlocks(std::span<const RefreshBlock> blocks) {
    if (blocks.empty()) return;
    bindHeapBlocks(blocks);
    const auto copied = RefreshPool::Get().Run(blocks);
    for (const auto& block : blocks) {
        if (!block.unchanged && block.mirror->resident != nullptr && block.mirror->resident->Block(block.address) != nullptr) block.mirror->resident->MarkChanged(block.address, block.address + block.length);
    }
    auto& state = Mirrors();
    state.blocksCompared += blocks.size();
    state.blocksCopied += copied;
}

// Brings [address, address + bytes) of a writable mirror up to date with guest memory.
void refreshMirror(ImageMirror& mirror, std::uint64_t address, std::uint64_t bytes) {
    if (!prepareRefresh(mirror, address, bytes)) return;
    std::vector<RefreshBlock> blocks;
    appendBlocks(blocks, mirror, address, bytes);
    compareBlocks(blocks);
}

void appendChangedBlocks(std::span<ImageMirror* const> mirrors, std::uint64_t generation, std::vector<RefreshBlock>& blocks) {
    constexpr std::uint64_t block = 65536;
    thread_local std::vector<std::uint8_t>* changedSlot = nullptr;
    auto& changed = ShaderRecompiler::ThreadOwned(changedSlot);
    Mirrors().heapChecks += mirrors.size();
    for (auto* const pointer : mirrors) {
        auto& mirror = *pointer;
        changed.assign(mirror.generations.size(), 0);
        GuestMemory::ChangedBlocks(mirror.base, static_cast<std::size_t>(mirror.bytes), mirror.generations, changed);
        const auto aligned = mirror.base / block * block;
        const auto end = mirror.base + mirror.bytes;
        bool refilled = false;
        for (std::size_t at = 0; at < changed.size(); ++at) {
            if (changed[at] == 0) continue;
            const auto from = std::max(mirror.base, aligned + at * block);
            blocks.push_back({&mirror, from, static_cast<std::size_t>(std::min(end, aligned + (at + 1) * block) - from), generation});
            refilled = true;
        }
        if (refilled) {
            ++Mirrors().heapRefills;
            mirror.refills.fetch_add(1, std::memory_order_relaxed);
        }
    }
}

void markUnwatched(ImageMirror& mirror) {
    ++Mirrors().heapUnwatched;
    std::fill(mirror.generations.begin(), mirror.generations.end(), 0);
}

void appendHeapRun(std::span<ImageMirror* const> mirrors, std::uint64_t generation, std::vector<RefreshBlock>& blocks) {
    if (generation != 0) {
        appendChangedBlocks(mirrors, generation, blocks);
        return;
    }
    for (std::size_t index = 0; index < mirrors.size(); ++index) {
        auto& mirror = *mirrors[index];
        const auto own = GuestMemory::CollectWrites(mirror.base, static_cast<std::size_t>(mirror.bytes));
        if (own == 0) markUnwatched(mirror);
        appendChangedBlocks(mirrors.subspan(index, 1), own, blocks);
    }
}

void refreshHeapMirrors(std::vector<ImageMirror*>& mirrors, std::vector<RefreshBlock>& blocks) {
    std::sort(mirrors.begin(), mirrors.end(), [](const ImageMirror* left, const ImageMirror* right) { return left->base < right->base; });
    for (std::size_t first = 0; first < mirrors.size();) {
        auto last = first + 1;
        while (last < mirrors.size() && mirrors[last]->base == mirrors[last - 1]->base + mirrors[last - 1]->bytes) ++last;
        const auto begin = mirrors[first]->base;
        const auto bytes = mirrors[last - 1]->base + mirrors[last - 1]->bytes - begin;
        prepareHeapRange(begin, bytes, std::span<ImageMirror* const>(mirrors).subspan(first, last - first));
        const auto generation = GuestMemory::CollectWrites(begin, static_cast<std::size_t>(bytes));
        appendHeapRun(std::span<ImageMirror* const>(mirrors).subspan(first, last - first), generation, blocks);
        first = last;
    }
}

bool sparseMirrorsEnabled() {
    static const bool disabled = std::getenv("APS5_NO_SPARSE_HEAP_MIRROR") != nullptr;
    return !disabled;
}

constexpr std::uint32_t MaxSparseRunJoins = 64;

using Pieces = std::vector<std::pair<std::uint64_t, std::uint64_t>>;

std::uint64_t sparseExtent(std::uint64_t base, std::uint64_t reserved, const Pieces& pieces) {
    constexpr std::uint64_t granule = std::uint64_t{1} << 20u;
    const auto used = pieces.empty() ? 0 : pieces.back().second - base;
    const auto wanted = used + used / 8;
    return std::min(reserved, std::max<std::uint64_t>(granule, (wanted + granule - 1) / granule * granule));
}

std::uint64_t collectPieces(const Pieces& pieces) {
    std::uint64_t generation = 0;
    for (const auto& [first, last] : pieces) {
        generation = GuestMemory::CollectWrites(first, static_cast<std::size_t>(last - first));
        if (generation == 0) return 0;
    }
    return generation != 0 ? generation : GuestMemory::TrackerGeneration();
}

bool covers(const Pieces& pieces, std::uint64_t address) {
    return std::any_of(pieces.begin(), pieces.end(), [&](const auto& piece) { return piece.first <= address && address < piece.second; });
}

void forgetCommitChanges(ImageMirror& mirror, const Pieces& pieces) {
    if (pieces == mirror.committed) return;
    std::vector<std::uint64_t> edges;
    for (const auto* list : std::array<const Pieces*, 2>{&pieces, &mirror.committed}) {
        for (const auto& [first, last] : *list) {
            edges.push_back(first);
            edges.push_back(last);
        }
    }
    std::sort(edges.begin(), edges.end());
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    constexpr std::uint64_t block = 65536;
    const auto end = mirror.base + mirror.bytes;
    for (std::size_t at = 0; at + 1 < edges.size(); ++at) {
        const auto from = std::max(edges[at], mirror.base);
        const auto to = std::min(edges[at + 1], end);
        if (from >= to || covers(pieces, from) == covers(mirror.committed, from)) continue;
        for (auto index = from / block - mirror.base / block; index <= (to - 1) / block - mirror.base / block; ++index) mirror.generations[static_cast<std::size_t>(index)] = 0;
    }
}

Pieces piecesWithin(const Pieces& pieces, const Pieces& spans) {
    Pieces result;
    std::size_t at = 0;
    for (const auto& [first, last] : pieces) {
        while (at < spans.size() && spans[at].second <= first) ++at;
        for (auto next = at; next < spans.size() && spans[next].first < last; ++next) result.emplace_back(std::max(first, spans[next].first), std::min(last, spans[next].second));
    }
    return result;
}

Pieces committedPieces(std::uint64_t base, std::uint64_t reserved, const Pieces& spans) {
    auto pieces = GuestMemory::DescribeCommitted(base, static_cast<std::size_t>(reserved), false, GuestMemory::Protection::Logical).ranges;
    return spans.empty() ? pieces : piecesWithin(pieces, spans);
}

bool mirrorWatched(const ImageMirror& mirror) {
    if (mirror.spans.empty()) return GuestMemory::Watched(mirror.base, static_cast<std::size_t>(mirror.bytes));
    const auto end = mirror.base + mirror.bytes;
    return std::all_of(mirror.spans.begin(), mirror.spans.end(), [&](const auto& span) { return span.first >= end || GuestMemory::Watched(span.first, static_cast<std::size_t>(std::min(span.second, end) - span.first)); });
}

void changedMirrorBlocks(const ImageMirror& mirror, std::vector<std::uint8_t>& changed) {
    changed.assign(mirror.generations.size(), GuestMemory::BlockUnchanged);
    if (mirror.spans.empty()) {
        GuestMemory::ChangedBlocks(mirror.base, static_cast<std::size_t>(mirror.bytes), mirror.generations, changed);
        return;
    }
    constexpr std::uint64_t block = 65536;
    const auto origin = mirror.base / block;
    const auto end = mirror.base + mirror.bytes;
    for (std::size_t at = 0; at < changed.size(); ++at) {
        if (mirror.generations[at] == 0) changed[at] = GuestMemory::BlockWritten;
    }
    thread_local std::vector<std::uint8_t>* partSlot = nullptr;
    auto& part = ShaderRecompiler::ThreadOwned(partSlot);
    for (const auto& [first, last] : mirror.spans) {
        const auto stop = std::min(last, end);
        if (first >= stop) continue;
        const auto from = static_cast<std::size_t>(first / block - origin);
        const auto count = static_cast<std::size_t>((stop - 1) / block - origin) + 1 - from;
        part.assign(count, GuestMemory::BlockUnchanged);
        GuestMemory::ChangedBlocks(first, static_cast<std::size_t>(stop - first), std::span<const std::uint64_t>(mirror.generations).subspan(from, count), part);
        for (std::size_t index = 0; index < count; ++index) {
            if (part[index] != GuestMemory::BlockUnchanged) changed[from + index] = GuestMemory::BlockWritten;
        }
    }
}

void appendSparseBlocks(ImageMirror& mirror, Pieces pieces, std::uint64_t generation, std::vector<RefreshBlock>& blocks) {
    constexpr std::uint64_t block = 65536;
    thread_local std::vector<std::uint8_t>* changedSlot = nullptr;
    auto& changed = ShaderRecompiler::ThreadOwned(changedSlot);
    forgetCommitChanges(mirror, pieces);
    ++Mirrors().heapChecks;
    changedMirrorBlocks(mirror, changed);
    const auto aligned = mirror.base / block * block;
    const auto end = mirror.base + mirror.bytes;
    bool refilled = false;
    std::size_t piece = 0;
    for (std::size_t at = 0; at < changed.size(); ++at) {
        if (changed[at] == 0) continue;
        refilled = true;
        mirror.generations[at] = generation;
        const auto from = std::max(mirror.base, aligned + at * block);
        const auto to = std::min(end, aligned + (at + 1) * block);
        auto cursor = from;
        while (piece < pieces.size() && pieces[piece].second <= from) ++piece;
        for (auto next = piece; next < pieces.size() && pieces[next].first < to; ++next) {
            const auto first = std::max(pieces[next].first, from);
            const auto last = std::min(pieces[next].second, to);
            if (cursor < first) blocks.push_back({&mirror, cursor, static_cast<std::size_t>(first - cursor), 0, SparseZero});
            blocks.push_back({&mirror, first, static_cast<std::size_t>(last - first), 0, SparseCopy});
            cursor = last;
        }
        if (cursor < to) blocks.push_back({&mirror, cursor, static_cast<std::size_t>(to - cursor), 0, SparseZero});
    }
    if (refilled) ++Mirrors().heapRefills;
    mirror.committed = std::move(pieces);
}

Pieces clipPieces(const Pieces& pieces, std::uint64_t begin, std::uint64_t end) {
    Pieces result;
    for (const auto& [first, last] : pieces) {
        if (std::max(first, begin) < std::min(last, end)) result.emplace_back(std::max(first, begin), std::min(last, end));
    }
    return result;
}

bool refreshSparseMirror(ImageMirror& mirror, std::vector<RefreshBlock>& blocks) {
    auto pieces = committedPieces(mirror.base, mirror.reserved, mirror.spans);
    if (!pieces.empty() && pieces.back().second > mirror.base + mirror.bytes) return false;
    ImageMirror* const heap[1]{&mirror};
    syncHeapRange(mirror.base, mirror.bytes, heap);
    const auto generation = collectPieces(pieces);
    if (generation == 0) markUnwatched(mirror);
    appendSparseBlocks(mirror, std::move(pieces), generation, blocks);
    return true;
}

void planSpaceMirrors(GuestBufferMemory::AddressSpace& space) {
    for (std::size_t index = 0; index < space.base.size(); ++index) {
        const auto& region = space.base[index];
        if (region.mirror == nullptr) continue;
        space.mirrored = true;
        space.mirrors.push_back(region.mirror.get());
        if (!region.mirror->heap) {
            if (region.mirror->writable) space.writableMirrors.push_back(index);
            continue;
        }
        auto* mirror = region.mirror.get();
        if (mirror->sparse) {
            space.sparseMirrors.push_back(mirror);
            continue;
        }
        if (space.heapRuns.empty() || mirror->base != space.heapMirrors.back()->base + space.heapMirrors.back()->bytes) space.heapRuns.push_back({mirror->base, 0, space.heapMirrors.size(), 0});
        space.heapMirrors.push_back(mirror);
        auto& run = space.heapRuns.back();
        run.bytes = mirror->base + mirror->bytes - run.begin;
        run.last = space.heapMirrors.size();
    }
    space.verified = std::make_unique<std::atomic<std::uint64_t>[]>(space.heapRuns.size());
}

std::vector<std::pair<std::size_t, std::uint64_t>> refreshHeapRuns(const GuestBufferMemory::AddressSpace& space, std::vector<RefreshBlock>& blocks) {
    std::vector<std::pair<std::size_t, std::uint64_t>> checked;
    checked.reserve(space.heapRuns.size());
    for (std::size_t index = 0; index < space.heapRuns.size(); ++index) {
        const auto& run = space.heapRuns[index];
        prepareHeapRange(run.begin, run.bytes, std::span<ImageMirror* const>(space.heapMirrors).subspan(run.first, run.last - run.first));
        const auto generation = GuestMemory::CollectWrites(run.begin, static_cast<std::size_t>(run.bytes));
        const auto since = space.verified[index].load(std::memory_order_relaxed);
        if (since == 0 || !GuestMemory::UnchangedSince(run.begin, static_cast<std::size_t>(run.bytes), since)) appendHeapRun(std::span<ImageMirror* const>(space.heapMirrors).subspan(run.first, run.last - run.first), generation, blocks);
        checked.emplace_back(index, generation);
    }
    return checked;
}

bool heapMirrorWatched(ImageMirror& mirror) {
    const auto serial = GuestMemory::UnwatchSerial();
    if (mirror.watchedSerial.load(std::memory_order_relaxed) == serial) return true;
    if (!mirrorWatched(mirror)) return false;
    mirror.watchedSerial.store(serial, std::memory_order_relaxed);
    return true;
}

bool importsNow(const Context& context, HostImports& state, const GuestAllocations::Lease& lease, std::uint64_t address) {
    if (context.hostImportAlignment == 0) return false;
    if (importsStale(context, state)) return true;
    const MirrorsYield yield(state, state.useCounter + 1);
    return importAllocation(context, state, address, lease, ImportRequester::Build, 0, true) != nullptr;
}

const char* heapCopyReason(bool overBudget, bool watched) {
    if (overBudget) return watched ? "import over the host import budget, heap mirror refused" : "import over the host import budget, heap not fully write-watched";
    return watched ? "heap mirror refused" : "heap not fully write-watched";
}

// The mirror for a leased image range: the existing one, or a new one when none exists or the
// registered Range object changed (a protection change). Null when the range cannot be mirrored. An
// existing writable mirror's blocks are appended to `blocks` for the caller's one compare of every
std::shared_ptr<ImageMirror> acquireMirror(const Context& context, const std::shared_ptr<const GuestAllocations::Range>& range, std::vector<RefreshBlock>& blocks, bool heap, std::uint64_t begin = 0, std::uint64_t bytes = 0, bool joinedHeap = false, const Pieces& spans = {}) {
    auto selected = *range;
    if (bytes != 0) {
        Require(begin >= range->address && bytes <= range->bytes && begin - range->address <= range->bytes - bytes, "heap mirror selection exceeds its registered range");
        selected.address = begin;
        selected.bytes = static_cast<std::size_t>(bytes);
    }
    auto& state = Mirrors();
    std::shared_ptr<ImageMirror> mirror;
    {
        std::lock_guard lock(state.mutex);
        if (state.device != context.device) {
            for (auto& [base, entry] : state.entries) entry->listed = false;
            state.entries.clear();
            state.failed.clear();
            state.heapBytes = 0;
            state.device = context.device;
            ++state.version;
        }
        if (state.failed.contains(selected.address)) return nullptr;
        const auto found = state.entries.find(selected.address);
        if (found != state.entries.end() && sameRange(found->second->range, range) && found->second->reserved == selected.bytes && found->second->writable == range->HostWritable() && found->second->heap == heap && found->second->joinedHeap == joinedHeap) mirror = found->second;
    }
    if (mirror != nullptr) {
        if (!mirror->sparse) {
            if (!heap && prepareRefresh(*mirror, selected.address, selected.bytes)) appendBlocks(blocks, *mirror, selected.address, selected.bytes);
            return mirror;
        }
        if (refreshSparseMirror(*mirror, blocks)) return mirror;
    }
    Pieces pieces;
    if (!spans.empty() || !GuestMemory::Accessible(reinterpret_cast<const void*>(selected.address), selected.bytes, range->HostWritable() && !heap, GuestMemory::Protection::Logical)) {
        if (!heap || !sparseMirrorsEnabled()) return nullptr;
        pieces = committedPieces(selected.address, selected.bytes, spans);
        if (pieces.empty()) return nullptr;
    }
    const bool sparse = !pieces.empty();
    mirror = std::make_shared<ImageMirror>();
    mirror->base = selected.address;
    mirror->bytes = sparse ? sparseExtent(selected.address, selected.bytes, pieces) : selected.bytes;
    mirror->reserved = selected.bytes;
    mirror->sparse = sparse;
    mirror->writable = range->HostWritable();
    mirror->heap = heap;
    mirror->joinedHeap = joinedHeap;
    mirror->spans = spans;
    mirror->range = range;
    GuestRuns backed;
    if (heap) {
        std::uint64_t generation = 0;
        const auto serial = GuestMemory::UnwatchSerial();
        if (sparse) {
            syncRange(mirror->base, mirror->bytes);
            if (mirrorWatched(*mirror)) generation = collectPieces(pieces);
        } else {
            prepareRefresh(*mirror, selected.address, selected.bytes);
            generation = GuestMemory::CollectWrites(selected.address, selected.bytes);
        }
        constexpr std::uint64_t block = 65536;
        mirror->generations.assign(static_cast<std::size_t>(((mirror->base + mirror->bytes + block - 1) / block) - mirror->base / block), generation);
        mirror->imagePublished.assign(mirror->generations.size(), 0);
        if (generation == 0) {
            std::shared_ptr<ImageMirror> stale;
            std::lock_guard lock(state.mutex);
            ++state.heapUnwatched;
            if (const auto found = state.entries.find(selected.address); found != state.entries.end() && found->second->heap) {
                unlistMirror(state, *found->second);
                stale = std::move(found->second);
                state.entries.erase(found);
                ++state.version;
            }
            return nullptr;
        }
        mirror->watchedSerial.store(serial, std::memory_order_relaxed);
        if (context.sparseBinding && context.sparseResidencyBuffer && context.sparseResidencyAliased) backed = GuestNonzeroBlocks(sparse ? clipPieces(pieces, mirror->base, mirror->base + mirror->bytes) : GuestRuns{{mirror->base, mirror->base + mirror->bytes}});
        auto need = blockBytes(backed);
        reserveHeapBytes(selected.address, selected.bytes, need);
        bool waive = false;
        for (int attempt = 0;; ++attempt) try {
            const WaiveHeapMirrorSlabRefusal waived(waive);
            mirror->resident = ResidentBuffer::Create(context, mirror->base, mirror->bytes, backed);
            break;
        } catch (const std::runtime_error& error) {
            if (attempt < 8 && shrinkHeapMirrorBudget(error)) {
                sweepMirrors(need, selected.address);
                continue;
            }
            if (!waive && dynamic_cast<const HeapMirrorSlabRefused*>(&error) != nullptr) {
                waive = true;
                continue;
            }
            std::uint64_t held = 0;
            {
                std::lock_guard lock(state.mutex);
                state.heapBytes -= need;
                held = state.heapBytes;
            }
            throw std::runtime_error(heapMirrorError(selected.address, selected.bytes, held, error.what()));
        }
        if (mirror->resident == nullptr) {
            {
                std::lock_guard lock(state.mutex);
                state.heapBytes -= need;
            }
            need = mirror->bytes;
            reserveHeapBytes(selected.address, selected.bytes, need);
        }
        mirror->accounted = need;
    }
    if (mirror->resident != nullptr) {
        {
            const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::MirrorRefresh);
            for (const auto& [first, last] : backed) {
                for (auto at = first; at < last;) {
                    const auto next = std::min(last, (at / ResidentBuffer::BlockBytes + 1) * ResidentBuffer::BlockBytes);
                    GuestMemory::Read(at, std::span<std::byte>(mirror->resident->Block(at), static_cast<std::size_t>(next - at)));
                    at = next;
                }
                mirror->resident->MarkChanged(first / ResidentBuffer::BlockBytes * ResidentBuffer::BlockBytes, (last + ResidentBuffer::BlockBytes - 1) / ResidentBuffer::BlockBytes * ResidentBuffer::BlockBytes);
            }
        }
        mirror->committed = std::move(pieces);
        std::lock_guard lock(state.mutex);
        ++state.rebuilds;
        mirror->serial = (1ull << 63u) | ++state.serials;
        if (const auto found = state.entries.find(selected.address); found != state.entries.end() && found->second->heap) unlistMirror(state, *found->second);
        mirror->listed = true;
        state.entries[selected.address] = mirror;
        ++state.version;
        return mirror;
    }
    try {
        mirror->buffer = std::make_shared<Buffer>(context, static_cast<std::size_t>(mirror->bytes), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | (heap ? VK_BUFFER_USAGE_TRANSFER_SRC_BIT : VkBufferUsageFlags{0}));
    } catch (const std::runtime_error& error) {
        if (heap) {
            std::uint64_t held = 0;
            {
                std::lock_guard lock(state.mutex);
                state.heapBytes -= mirror->accounted;
                held = state.heapBytes;
            }
            throw std::runtime_error(heapMirrorError(selected.address, selected.bytes, held, error.what()));
        }
        std::fprintf(stderr, "[gpu] image mirror of 0x%llx+0x%llx failed: %s; falling back to copies\n", static_cast<unsigned long long>(selected.address), static_cast<unsigned long long>(selected.bytes), error.what());
        std::lock_guard lock(state.mutex);
        state.failed.insert(selected.address);
        return nullptr;
    }
    // Read stores GPU results pending in the range first (write-backs of earlier copies of it);
    // named for the [hooksync] attribution like the refresh's flush.
    {
        const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::MirrorRefresh);
        const auto target = mirror->buffer->Bytes().first(static_cast<std::size_t>(mirror->bytes));
        if (!sparse) GuestMemory::Read(selected.address, target);
        std::size_t cursor = 0;
        for (const auto& [first, last] : pieces) {
            const auto at = static_cast<std::size_t>(first - mirror->base);
            std::memset(target.data() + cursor, 0, at - cursor);
            GuestMemory::Read(first, target.subspan(at, static_cast<std::size_t>(last - first)));
            cursor = static_cast<std::size_t>(last - mirror->base);
        }
        if (sparse) std::memset(target.data() + cursor, 0, target.size() - cursor);
        AgcDriver::PerformanceTrace::Transferred(heap ? AgcDriver::TransferReason::ResidentMirror : AgcDriver::TransferReason::InputMirror, target.size());
        mirror->committed = std::move(pieces);
    }
    if (range->HostWritable() && !heap) mirror->shadow.assign(mirror->buffer->Bytes().begin(), mirror->buffer->Bytes().end());
    std::lock_guard lock(state.mutex);
    ++state.rebuilds;
    mirror->serial = (1ull << 63u) | ++state.serials;
    // A replaced mirror lives on in the regions of recorded work that bound it.
    if (const auto found = state.entries.find(selected.address); found != state.entries.end() && found->second->heap) unlistMirror(state, *found->second);
    mirror->listed = heap;
    state.entries[selected.address] = mirror;
    ++state.version;
    return mirror;
}

std::shared_ptr<ImageMirror> findMirror(const Context& context, std::uint64_t begin, std::uint64_t end) {
    auto& state = Mirrors();
    std::lock_guard lock(state.mutex);
    if (state.device != context.device || state.entries.empty()) return nullptr;
    auto found = state.entries.upper_bound(begin);
    if (found == state.entries.begin()) return nullptr;
    --found;
    const auto& mirror = found->second;
    if (mirror->heap || begin < mirror->base || end > mirror->base + mirror->bytes || mirror->range.expired()) return nullptr;
    return mirror;
}

std::shared_ptr<const GuestAllocations::Range> fixedImageRange(std::uint64_t begin, std::uint64_t end) {
    const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
    auto found = std::upper_bound(lease.begin(), lease.end(), begin, [](std::uint64_t address, const auto& range) { return address < range->address; });
    if (found == lease.begin()) return nullptr;
    const auto& range = *--found;
    if (!range->readable || range->HostWritable() || range->releasable || end > range->address + range->bytes) return nullptr;
    return range;
}

void sweepMirrors(std::uint64_t neededBytes, std::uint64_t protectAddress) {
    ReferenceStorage::Shared().ReleaseIdle();
    const bool released = releaseExpiredJoinedHeaps();
    auto space = Spaces().current.load();
    auto& state = Mirrors();
    std::vector<std::shared_ptr<ImageMirror>> dropped;
    std::lock_guard lock(state.mutex);
    if (released) ++state.version;
    if (neededBytes == 0 && space != nullptr && state.pinnedSpace == space->serial && state.pinnedVersion == state.version) return;
    if (neededBytes != 0 && state.heapBytes + neededBytes > heapMirrorBudget()) {
        if (auto cached = Spaces().current.exchange(nullptr); cached != nullptr) {
            space.reset();
            cached.reset();
        }
    }
    ++state.sweeps;
    bool pinned = space != nullptr;
    std::size_t leased = 0;
    for (auto it = state.entries.begin(); it != state.entries.end();) {
        if (!it->second->range.expired()) {
            if (pinned) {
                while (leased < space->lease.size() && space->lease[leased]->address < it->first) ++leased;
                pinned = leased < space->lease.size() && sameRange(it->second->range, space->lease[leased]);
            }
            ++it;
            continue;
        }
        if (it->second->heap) unlistMirror(state, *it->second);
        dropped.push_back(std::move(it->second));
        it = state.entries.erase(it);
        ++state.version;
    }
    if (neededBytes != 0 && state.heapBytes + neededBytes > heapMirrorBudget()) {
        std::unordered_set<const ImageMirror*> queued;
        if (buildingBlocks != nullptr) {
            for (const auto& block : *buildingBlocks) queued.insert(block.mirror);
        }
        std::unordered_set<const ImageMirror*> held;
        if (buildingBufferMemory != nullptr) {
            const auto mirrors = buildingBufferMemory->HeldMirrors();
            held.insert(mirrors.begin(), mirrors.end());
        }
        std::vector<std::map<std::uint64_t, std::shared_ptr<ImageMirror>>::iterator> candidates;
        for (auto it = state.entries.begin(); it != state.entries.end(); ++it) {
            if (!it->second->heap || it->first == protectAddress || queued.count(it->second.get()) != 0) continue;
            const bool buildingHolds = held.count(it->second.get()) != 0;
            const auto allowedCount = (buildingHolds && !it->second->writable) ? 2 : 1;
            if (it->second.use_count() == allowedCount) candidates.push_back(it);
        }
        std::sort(candidates.begin(), candidates.end(), [](const auto& left, const auto& right) {
            if (left->second->lastDispatch != right->second->lastDispatch) return left->second->lastDispatch < right->second->lastDispatch;
            if (left->second->writable != right->second->writable) return !left->second->writable;
            return left->first < right->first;
        });
        for (const auto& victim : candidates) {
            if (state.heapBytes + neededBytes <= heapMirrorBudget()) break;
            if (buildingBufferMemory != nullptr) {
                buildingBufferMemory->RecordEvicted(victim->first);
                if (held.erase(victim->second.get()) != 0) {
                    buildingBufferMemory->EvictMirror(victim->second);
                }
            }
            unlistMirror(state, *victim->second);
            dropped.push_back(std::move(victim->second));
            state.entries.erase(victim);
            ++state.version;
            ++state.evictions;
        }
    }
    state.pinnedSpace = pinned ? space->serial : 0;
    state.pinnedVersion = state.version;
}

void releaseImportedMirrors(const Context& context, std::span<const std::pair<std::uint64_t, std::uint64_t>> imported) {
    if (imported.empty()) return;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> coverage(imported.begin(), imported.end());
    std::sort(coverage.begin(), coverage.end());
    std::size_t count = 0;
    for (const auto& interval : coverage) {
        if (count != 0 && interval.first <= coverage[count - 1].second) coverage[count - 1].second = std::max(coverage[count - 1].second, interval.second);
        else coverage[count++] = interval;
    }
    coverage.resize(count);
    std::vector<std::shared_ptr<ImageMirror>> released;
    auto& state = Mirrors();
    std::lock_guard lock(state.mutex);
    if (state.device != context.device || state.entries.empty()) return;
    for (const auto& [begin, end] : imported) {
        auto it = state.entries.upper_bound(begin);
        if (it != state.entries.begin()) --it;
        while (it != state.entries.end() && it->first < end) {
            const auto& mirror = it->second;
            if (!mirror->heap || mirror->base + mirror->bytes <= begin) {
                ++it;
                continue;
            }
            if (mirror->joinedHeap) {
                const auto covered = std::upper_bound(coverage.begin(), coverage.end(), mirror->base, [](std::uint64_t address, const auto& interval) { return address < interval.first; });
                if (covered == coverage.begin() || std::prev(covered)->second < mirror->base + mirror->reserved) {
                    ++it;
                    continue;
                }
            }
            ++state.heapImported;
            state.heapImportedBytes += mirror->accounted;
            unlistMirror(state, *mirror);
            released.push_back(std::move(it->second));
            it = state.entries.erase(it);
            ++state.version;
        }
    }
}

void reportMirrors() {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile) return;
    auto& state = Mirrors();
    const auto now = std::chrono::steady_clock::now();
    if (now - state.lastReport < std::chrono::seconds(10)) return;
    state.lastReport = now;
    std::size_t count = 0;
    std::size_t writable = 0;
    std::size_t heaps = 0;
    std::uint64_t bytes = 0;
    std::uint64_t heapBytes = 0;
    {
        std::lock_guard lock(state.mutex);
        for (const auto& [base, mirror] : state.entries) {
            ++count;
            bytes += mirror->bytes;
            if (mirror->writable) ++writable;
            if (mirror->heap) ++heaps;
        }
        heapBytes = state.heapBytes;
    }
    AgcDriver::ProfilePrint_nid_no_patch("[buffers] image mirrors: %zu ranges (%.1f MiB, %zu writable, %zu heap %.1f MiB), %llu address-based builds served, %llu descriptor sub-ranges bound, %llu sparse heaps bound, %llu rebuilds, %llu refreshes: %llu blocks compared, %llu copied, %llu refresh syncs; heap refills %llu, unwatched heaps %llu, %llu heap mirrors evicted for budget, %llu heap mirrors released for imports (%.1f MiB)\n", count, bytes / 1048576.0, writable, heaps, heapBytes / 1048576.0, static_cast<unsigned long long>(state.builds), static_cast<unsigned long long>(state.subranges), static_cast<unsigned long long>(state.sparseBinds), static_cast<unsigned long long>(state.rebuilds), static_cast<unsigned long long>(state.refreshes), static_cast<unsigned long long>(state.blocksCompared), static_cast<unsigned long long>(state.blocksCopied), static_cast<unsigned long long>(state.syncs), static_cast<unsigned long long>(state.heapRefills), static_cast<unsigned long long>(state.heapUnwatched), static_cast<unsigned long long>(state.evictions), static_cast<unsigned long long>(state.heapImported), state.heapImportedBytes / 1048576.0);
#ifdef _WIN32
    auto& imports = Imports();
    std::lock_guard importsLock(imports.mutex);
    if (imports.settlesSubmitted != 0 || imports.settlesWaited != 0 || !imports.settles.empty()) AgcDriver::ProfilePrint_nid_no_patch("[buffers] host imports under %llu KiB: %llu settle reads submitted, %llu back in the write watch, %llu kept compared under a storage image, %llu retired during their read (%llu unmaps waited for it), %zu pending; %llu larger imports settled inside their window\n", static_cast<unsigned long long>(PrivateSettleFloorBytes() >> 10u), static_cast<unsigned long long>(imports.settlesSubmitted), static_cast<unsigned long long>(imports.settlesRewatched), static_cast<unsigned long long>(imports.settlesKeptCompared), static_cast<unsigned long long>(imports.settlesParked), static_cast<unsigned long long>(imports.settleUnmapWaits), imports.settles.size(), static_cast<unsigned long long>(imports.settlesWaited));
#endif
}

// Deferred lease release. The lease an address-based build takes (AcquireRegistered) is dropped by its
// write-back, which runs as a completion action when the batch that recorded the work finished; the
// work is no longer synced as soon as it is recorded (that sync was ~30000 waits per 200 s). A guest
// thread that unmaps, mprotects or frees a leased allocation finds it pinned in the registry and calls
// this waiter (with the registry lock released, see GuestAllocationsRequireUnpinned): under the device
// lock it submits the recorder and finishes its batches up to the newest one that was recorded with a
// lease (CountLeaseOutcome notes that serial); the completions release the leases, later batches stay
// in flight, and the registry rescans. A lease held by a build in progress belongs to a worker holding
// the device lock, so the waiter waits for that worker first; once it holds the lock every lease of
// recorded work is in a batch. A lease whose batch was not noted (the record threw between the keep
// and the note) is covered by draining the recorder when the noted serial is already finished. The
// waiter yields instead when its own thread holds the device lock (a driver thread mutating the
// registry mid-packet, as the plain spin did) and reports whether it finished any work.
struct LeaseState {
    AgcDriver::Mutex mutex;
    LeaseStats stats;
    std::chrono::steady_clock::time_point lastReport = std::chrono::steady_clock::now();
    // Under GuestMemory::GpuMutex: the recorder whose batches hold leases (serials restart with a
    // replaced device's recorder), the serial of its newest batch recorded with a lease, and the
    // newest one a waiter finished.
    const Recorder* leaseRecorder = nullptr;
    std::uint64_t newestLeaseSerial = 0;
    std::uint64_t finishedLeaseSerial = 0;
    std::uint64_t newestWritingLeaseSerial = 0;
    std::atomic<std::uint64_t> notedWritingLeases{0};
    std::atomic<std::uint64_t> finishedWritingLeases{0};
};

LeaseState& Leases() {
    static LeaseState state;
    return state;
}

// APS5_PROFILE_DRAW: AddSnapshot's consistency compares of a captured region against the region
// serving it, made and skipped (see AddSnapshot); printed in the [address-sync] line. Atomic: the
// unlocked stage A of descriptor builds adds snapshots too.
struct SnapshotStats {
    std::atomic<std::uint64_t> checked{0};
    std::atomic<std::uint64_t> skipped{0};
    std::atomic<std::uint64_t> mismatched{0};
};

SnapshotStats& Snapshots() {
    static SnapshotStats stats;
    return stats;
}

bool retireImportsOver(HostImports& imports, std::uint64_t address, std::uint64_t end) {
    GuestAllocations::Lease lease;
    bool leased = false;
    bool retired = false;
    for (;;) {
        bool needed = false;
        {
            std::lock_guard importsLock(imports.mutex);
            for (auto it = imports.imports.begin(); it != imports.imports.end();) {
                if (!holdsRangeOver(it->second, address, end)) {
                    ++it;
                    continue;
                }
                if (!leased && (RetireShadowReadsRegistered(it->second) || residentOwedOn(imports.device, it->second.buffer))) {
                    needed = true;
                    break;
                }
                const auto next = std::next(it);
                retireImport(imports.device, imports, it, lease, false);
                it = next;
                retired = true;
            }
        }
        if (!needed) break;
        lease = GuestAllocations::GuestAllocationsAcquireRegistered_nid_postfix();
        leased = true;
    }
    if (leased || retired) {
        auto& state = Leases();
        std::lock_guard lock(state.mutex);
        ++(leased ? state.stats.retireSnapshots : state.stats.retireSnapshotsSkipped);
    }
    return retired;
}

std::atomic<std::uint64_t> carriedImports{0};

bool carryImportsBeside(HostImports& imports, std::uint64_t address, std::uint64_t end) {
    bool carried = false;
    std::lock_guard importsLock(imports.mutex);
    for (auto& [base, entry] : imports.imports) {
        if (entry.carried || !canCarry(entry)) continue;
        if (!holdsRangeOver(entry, address, end) || (entry.base < end && address < entry.base + entry.bytes)) continue;
        auto part = *entry.range;
        part.address = entry.base;
        part.bytes = static_cast<std::size_t>(entry.bytes);
        auto pin = std::make_shared<const GuestAllocations::Range>(part);
        GuestAllocations::GuestAllocationsCarryPin_nid_no_patch(pin);
        entry.ranges.assign(1, pin);
        entry.range = std::move(pin);
        entry.carried = true;
        carriedImports.fetch_add(1, std::memory_order_relaxed);
        carried = true;
    }
    return carried;
}

bool WaitForLeasesAndImports(std::uintptr_t address, std::size_t bytes) {
    const auto start = std::chrono::steady_clock::now();
    bool synced = false;
    bool drained = false;
    bool retiredImport = false;
    bool droppedAddressSpace = false;
    bool carriedImport = false;
    // A range pinned only by the cached address space is released by dropping the cache's
    // reference: no GPU wait, no device lock (the mutating thread may be a driver thread holding
    // it). The registry rescans; a range still pinned by a build or a batch holding the space comes
    // back here and finishes lease batches below.
    if (auto dropped = Spaces().current.exchange(nullptr); dropped != nullptr) {
        Spaces().droppedByWaiter.store(true, std::memory_order_relaxed);
        Spaces().waiterDrops.fetch_add(1, std::memory_order_relaxed);
        dropped.reset();
        droppedAddressSpace = true;
        auto& imports = Imports();
        const auto end = static_cast<std::uint64_t>(address) + bytes;
        bool overlapsImport = false;
        {
            std::lock_guard importsLock(imports.mutex);
            const auto next = imports.imports.lower_bound(address);
            const auto previous = next == imports.imports.begin() ? imports.imports.end() : std::prev(next);
            overlapsImport = (next != imports.imports.end() && next->first < end) || (previous != imports.imports.end() && previous->first + previous->second.bytes > address);
        }
        if (!overlapsImport) {
            auto& state = Leases();
            std::lock_guard lock(state.mutex);
            ++state.stats.contentionWaits;
            ++state.stats.cacheDrops;
            state.stats.contentionMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            return true;
        }
    }
    if (Recorder::InCompletion()) throw std::runtime_error("guest allocation mutation cannot wait for an active GPU completion");
    if (GuestMemory::GpuMutex().HeldByThisThread()) {
        auto* recorder = Recorder::Active();
        if (recorder != nullptr && !recorder->Idle()) {
            Recorder::CountSync(4);
            recorder->Sync();
            synced = true;
            drained = true;
        }
        if (recorder != nullptr) recorder->FlushDeferredReleases();
        if (recorder != nullptr) GuestBufferMemory::ReleaseRetainedSpaces(recorder->Id(), recorder->CompletedThrough());
        const auto end = static_cast<std::uint64_t>(address) + bytes;
        auto& imports = Imports();
        if (releaseParkedImports(imports, address, end)) retiredImport = true;
        const bool carried = carryImportsBeside(imports, address, end);
        if (retireImportsOver(imports, address, end)) retiredImport = true;
        carriedImport = carried;
#ifdef _WIN32
        if (releaseSettleRetired(imports, address, end)) retiredImport = true;
#endif
        if (retiredImport && recorder != nullptr && !recorder->Idle()) {
            Recorder::CountSync(4);
            recorder->Sync();
            synced = true;
            drained = true;
        }
        if (retiredImport && recorder != nullptr) recorder->FlushDeferredReleases();
    } else {
        std::lock_guard lock(GuestMemory::GpuMutex());
        auto& state = Leases();
        auto* recorder = Recorder::Active();
        const auto target = state.newestLeaseSerial;
        if (recorder != nullptr && recorder == state.leaseRecorder && target > state.finishedLeaseSerial) {
            Recorder::CountSync(4);
            recorder->Submit();
            recorder->FinishUpTo(target);
            state.finishedLeaseSerial = target;
            synced = true;
        } else if (recorder != nullptr && !recorder->Idle()) {
            Recorder::CountSync(4);
            recorder->Sync();
            synced = true;
            drained = true;
        } else {
            std::this_thread::yield();
        }
        if (recorder != nullptr) recorder->FlushDeferredReleases();
        if (recorder != nullptr) GuestBufferMemory::ReleaseRetainedSpaces(recorder->Id(), recorder->CompletedThrough());

        const auto end = static_cast<std::uint64_t>(address) + bytes;
        auto& imports = Imports();
        if (releaseParkedImports(imports, address, end)) retiredImport = true;
        carriedImport = carryImportsBeside(imports, address, end);
        bool overlapsImport = false;
        {
            std::lock_guard importsLock(imports.mutex);
            for (const auto& [base, entry] : imports.imports) {
                if (holdsRangeOver(entry, address, end)) {
                    overlapsImport = true;
                    break;
                }
            }
        }
        if (overlapsImport) {
            if (recorder != nullptr && !recorder->Idle()) {
                Recorder::CountSync(4);
                recorder->Sync();
                synced = true;
                drained = true;
            }
            if (retireImportsOver(imports, address, end)) retiredImport = true;
            if (retiredImport && recorder != nullptr && !recorder->Idle()) {
                Recorder::CountSync(4);
                recorder->Sync();
                synced = true;
                drained = true;
            }
        }
#ifdef _WIN32
        if (releaseSettleRetired(imports, address, end)) retiredImport = true;
#endif
    }
    auto& state = Leases();
    std::lock_guard lock(state.mutex);
    ++state.stats.contentionWaits;
    if (droppedAddressSpace) ++state.stats.cacheDrops;
    if (synced) ++state.stats.contentionSyncs;
    if (drained) ++state.stats.contentionDrains;
    state.stats.contentionMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return synced || retiredImport || carriedImport;
}

void ensurePinWaiter() {
    static const bool registered = [] {
        GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(&WaitForLeasesAndImports);
        return true;
    }();
    static_cast<void>(registered);
}

void finishLeaseBatches(std::uint64_t target, const void* site) {
    const auto& state = Leases();
    auto* recorder = Recorder::Active();
    if (recorder == nullptr || recorder != state.leaseRecorder || target <= recorder->CompletedThrough()) return;
    if (target >= recorder->OpenSerial()) recorder->Submit();
    Recorder::AnnounceSyncSite(site);
    recorder->FinishUpTo(target);
}

}

bool SyncLeaseWork() {
    static const bool sync = std::getenv("APS5_SYNC_LEASE_DISPATCH") != nullptr;
    return sync;
}

void CountLeaseOutcome(bool synced, std::uint64_t batchSerial, bool writes) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    auto& state = Leases();
    if (!synced) {
        // Serials grow with the submissions, so the newest noted one covers every earlier lease batch
        // of the same recorder.
        GuestMemory::AssertGpuLockHeld("CountLeaseOutcome");
        if (const auto* recorder = Recorder::Active(); recorder != state.leaseRecorder) {
            state.leaseRecorder = recorder;
            state.newestLeaseSerial = 0;
            state.finishedLeaseSerial = 0;
            state.newestWritingLeaseSerial = 0;
        }
        state.newestLeaseSerial = std::max(state.newestLeaseSerial, batchSerial);
        if (writes) {
            state.newestWritingLeaseSerial = std::max(state.newestWritingLeaseSerial, batchSerial);
            state.notedWritingLeases.fetch_add(1);
        }
    }
    std::lock_guard lock(state.mutex);
    ++(synced ? state.stats.synced : state.stats.deferred);
    if (writes) ++state.stats.writing;
    if (!profile) return;
    // APS5_PROFILE_DRAW: the leases (dispatches and draws) deferred and synced, the guest's
    // pin-contention waits and the BDA table cache, every 10 s (cumulative counts, like the
    // [recorder] line's), printed by whichever path counts a lease.
    const auto now = std::chrono::steady_clock::now();
    if (now - state.lastReport < std::chrono::seconds(10)) return;
    state.lastReport = now;
    const auto& stats = state.stats;
    const auto table = BdaResources::TableCacheCounters();
    const auto& snapshots = Snapshots();
    AgcDriver::ProfilePrint_nid_no_patch("[address-sync] leases: %llu released at completion, %llu synced at once; %llu by builds that store through addresses; %llu pin-contention waits by guest threads (%llu finished the lease batch, %llu drained the recorder, %llu cache-only drops) %.1f s; BDA table cache %llu hits / %llu misses (%zu tables held); snapshot compares: %llu skipped (live-backed region), %llu made; retire registry snapshots: %llu taken, %llu skipped (no live shadow unit)\n", static_cast<unsigned long long>(stats.deferred), static_cast<unsigned long long>(stats.synced), static_cast<unsigned long long>(stats.writing), static_cast<unsigned long long>(stats.contentionWaits), static_cast<unsigned long long>(stats.contentionSyncs), static_cast<unsigned long long>(stats.contentionDrains), static_cast<unsigned long long>(stats.cacheDrops), stats.contentionMs / 1000, static_cast<unsigned long long>(table.hits), static_cast<unsigned long long>(table.misses), table.held, static_cast<unsigned long long>(snapshots.skipped.load(std::memory_order_relaxed)), static_cast<unsigned long long>(snapshots.checked.load(std::memory_order_relaxed)), static_cast<unsigned long long>(stats.retireSnapshots), static_cast<unsigned long long>(stats.retireSnapshotsSkipped));
}

void FinishLeaseWork() {
    GuestMemory::AssertGpuLockHeld("FinishLeaseWork");
    finishLeaseBatches(Leases().newestLeaseSerial, __builtin_return_address(0));
}

void FinishLeaseWrites() {
    GuestMemory::AssertGpuLockHeld("FinishLeaseWrites");
    auto& state = Leases();
    const auto noted = state.notedWritingLeases.load();
    finishLeaseBatches(state.newestWritingLeaseSerial, __builtin_return_address(0));
    state.finishedWritingLeases.store(noted);
}

bool LeaseWorkPending() {
    GuestMemory::AssertGpuLockHeld("LeaseWorkPending");
    const auto& state = Leases();
    const auto* recorder = Recorder::Active();
    return recorder != nullptr && recorder == state.leaseRecorder && state.newestLeaseSerial > recorder->CompletedThrough();
}

bool LeaseWritesPending() {
    GuestMemory::AssertGpuLockHeld("LeaseWritesPending");
    const auto& state = Leases();
    const auto* recorder = Recorder::Active();
    return recorder != nullptr && recorder == state.leaseRecorder && state.newestWritingLeaseSerial > recorder->CompletedThrough();
}

bool LeaseWritesMayBePending() {
    const auto& state = Leases();
    return state.notedWritingLeases.load() > state.finishedWritingLeases.load();
}

LeaseStats LeaseCounters() {
    auto& state = Leases();
    std::lock_guard lock(state.mutex);
    return state.stats;
}

AddressSpaceStats AddressSpaceCounters() {
    const auto& cache = Spaces();
    const auto load = [](const std::atomic<std::uint64_t>& counter) { return counter.load(std::memory_order_relaxed); };
    return {addressSpaceCacheEnabled(), load(cache.hits), load(cache.rebuiltFirst), load(cache.rebuiltGeneration), load(cache.rebuiltEpoch), load(cache.rebuiltDevice), load(cache.rebuiltWaiterDrop), load(cache.unpublished), load(cache.dissolvedOverlap), load(cache.dissolvedImports), load(cache.waiterDrops), load(cache.patchedEpoch), load(cache.rebuiltGrowth), load(cache.heapRetries), load(cache.heapRetryImports), load(cache.heapRetryOwed), load(cache.heapRetryRetakes), load(cache.releasesWithoutRoom), load(cache.rebuiltGrowthRelease), load(cache.updated), load(cache.updateKeptRanges), load(cache.updateRanges)};
}

std::string AddressCopyOverflow(std::vector<AddressCopy> copies, std::uint64_t limit) {
    std::uint64_t total = 0;
    for (const auto& copy : copies) total += copy.committed;
    if (total <= limit) return {};
    std::sort(copies.begin(), copies.end(), [](const AddressCopy& left, const AddressCopy& right) { return left.committed > right.committed; });
    char text[256];
    std::snprintf(text, sizeof(text), "an address-based build copies %llu MiB of %zu registered ranges, past %llu MiB (APS5_ADDRESS_COPY_MAX_MIB); the largest:", static_cast<unsigned long long>(total >> 20u), copies.size(), static_cast<unsigned long long>(limit >> 20u));
    std::string message = text;
    for (std::size_t index = 0; index < copies.size() && index < 8; ++index) {
        const auto& copy = copies[index];
        const char* reason = copy.heap ? heapCopyReason(copy.overBudget, GuestMemory::Watched(copy.begin, copy.end - copy.begin)) : copy.reason;
        std::snprintf(text, sizeof(text), " 0x%llx+0x%llx (%.1f MiB committed, %s)", static_cast<unsigned long long>(copy.begin), static_cast<unsigned long long>(copy.end - copy.begin), copy.committed / 1048576.0, reason);
        message += text;
    }
    return message;
}

AddressCopyBudgetCounts AddressCopyBudgetCounters() {
    return {lastResortImports.load(std::memory_order_relaxed), addressCopyOverflows.load(std::memory_order_relaxed)};
}

MirrorStats MirrorCounters() {
    auto& state = Mirrors();
    std::lock_guard lock(state.mutex);
    MirrorStats stats{0, state.heapBytes, state.rebuilds, state.blocksCopied, state.heapRefills, state.sweeps, state.heapChecks, state.sparseBinds, state.evictions};
    for (const auto& [base, mirror] : state.entries) {
        stats.heapMirrors += mirror->heap ? 1 : 0;
        stats.rangeMirrors += mirror->heap ? 0 : 1;
    }
    return stats;
}

std::uint64_t SnapshotMismatches() {
    return Snapshots().mismatched.load(std::memory_order_relaxed);
}

std::shared_ptr<void> HoldHeapMirror(std::uint64_t address) {
    auto& state = Mirrors();
    std::lock_guard lock(state.mutex);
    auto it = state.entries.find(address);
    if (it != state.entries.end()) return it->second;
    return nullptr;
}

HeapMirrorHold HeapMirrorsWithin(std::uint64_t begin, std::uint64_t end) {
    auto& state = Mirrors();
    std::lock_guard lock(state.mutex);
    HeapMirrorHold hold;
    for (auto it = state.entries.lower_bound(begin); it != state.entries.end() && it->first < end; ++it) {
        if (!it->second->heap || it->second->range.expired()) continue;
        ++hold.mirrors;
        if (it->second->resident != nullptr) ++hold.resident;
        if (it->second->listed) hold.bytes += it->second->accounted;
    }
    return hold;
}

AddressTableInputs AddressTableInputsOver(std::span<const ShaderRecompiler::BdaAbi::Range> space, std::span<const std::pair<std::uint64_t, std::uint64_t>> writes, std::span<const AddressTableRegion> regions) {
    const auto firstEndingAfter = [&](std::uint64_t address) { return std::partition_point(space.begin(), space.end(), [&](const auto& range) { return range.end <= address; }); };
    const auto covered = [&](const ShaderRecompiler::BdaAbi::Range& range) {
        auto reached = range.begin;
        for (auto at = firstEndingAfter(range.begin); at != space.end() && at->begin <= reached && reached < range.end; ++at) reached = at->end;
        return reached >= range.end;
    };
    const auto overReadOnly = [&](std::uint64_t begin, std::uint64_t end) {
        for (auto at = firstEndingAfter(begin); at != space.end() && at->begin < end; ++at) {
            if ((at->permissions & ShaderRecompiler::BdaAbi::Write) == 0u) return true;
        }
        return false;
    };
    AddressTableInputs inputs;
    for (const auto& region : regions) {
        if (region.overlay || !covered(region.range)) inputs.regions.push_back(region.range);
    }
    for (const auto& [begin, end] : writes) {
        const bool overRegion = std::any_of(inputs.regions.begin(), inputs.regions.end(), [&](const auto& range) { return range.begin < end && begin < range.end; });
        if (overRegion || overReadOnly(begin, end)) inputs.writes.emplace_back(begin, end);
    }
    if (inputs.writes.empty()) return inputs;
    inputs.regions.clear();
    for (const auto& region : regions) inputs.regions.push_back(region.range);
    return inputs;
}

std::vector<std::uint64_t> AddressTableKey(std::span<const std::pair<std::uint64_t, std::uint64_t>> writes, std::span<const ShaderRecompiler::BdaAbi::Range> own, bool addressStores) {
    std::vector<std::uint64_t> key;
    key.reserve(writes.size() * 2u + 1u + own.size() * 4u);
    for (const auto& [begin, end] : writes) key.insert(key.end(), {begin, end});
    key.push_back(std::numeric_limits<std::uint64_t>::max() - (addressStores ? 1u : 0u));
    for (const auto& range : own) key.insert(key.end(), {range.begin, range.end, range.deviceAddress, (static_cast<std::uint64_t>(range.written) << 32u) | range.permissions});
    return key;
}

void ClearSnapshotCopies(VkDevice device) {
    auto& copies = SnapshotCopyCache();
    std::lock_guard lock(copies.mutex);
    if (copies.device != device) return;
    copies.Clear();
    copies.device = VK_NULL_HANDLE;
}

void ClearImageMirrors(VkDevice device) {
    auto space = Spaces().current.load();
    if (space != nullptr && space->device == device) {
        Spaces().current.compare_exchange_strong(space, std::shared_ptr<const GuestBufferMemory::AddressSpace>{});
    }
    auto& state = Mirrors();
    std::map<std::uint64_t, std::shared_ptr<ImageMirror>> entries;
    {
        std::lock_guard lock(state.mutex);
        if (state.device != device) return;
        entries.swap(state.entries);
        for (auto& [base, entry] : entries) entry->listed = false;
        state.failed.clear();
        state.heapBytes = 0;
        state.device = VK_NULL_HANDLE;
    }
}

void ClearHostImports(VkDevice device, bool retiringDevice) {
    clearCarriedShadows(device);
    ClearResidentRanges(device);
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    if (retiringDevice && state.watchDevice == device) {
        state.watchDevice = VK_NULL_HANDLE;
        state.sparseDmaBufImportsCoherent = false;
    }
    state.parked.erase(device);
    state.importedAtMap.clear();
#ifdef _WIN32
    if (device == state.device) drainSettles(state);
#endif
    if (const auto found = state.settles.find(device); found != state.settles.end()) {
#ifdef _WIN32
        releaseSettleBatches(device, found->second);
        std::erase_if(state.pendingSettles, [device](const auto& settle) { return settle.second.phase == SettlePhase::Submitted && settle.second.device == device; });
#endif
        const auto& settle = found->second;
        if (settle.settleFence != VK_NULL_HANDLE) settle.destroyFence(device, settle.settleFence, nullptr);
        if (settle.settleTarget != VK_NULL_HANDLE) settle.settleDestroyBuffer(device, settle.settleTarget, nullptr);
        if (settle.settleMemory != VK_NULL_HANDLE) MemoryAccounting::Free(settle.settleFreeMemory, device, settle.settleMemory);
        state.settles.erase(found);
    }
    if (state.device != device) return;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> unwatched;
    GuestAllocations::Lease lease;
    if (std::any_of(state.imports.begin(), state.imports.end(), [](const auto& import) { return import.second.unwatched; })) {
        lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        for (const auto& [address, entry] : state.imports) noteRetiredUnwatched(unwatched, entry, lease);
    }
    for (const auto& [address, entry] : state.imports) {
        state.destroyBuffer(state.device, entry.buffer, nullptr);
        countImportFreed(entry);
        MemoryAccounting::Free(state.freeMemory, state.device, entry.memory);
#ifdef _WIN32
        GuestArena::GuestArenaUnmapAlias_nid_postfix(entry.alias);
#endif
    }
    state.imports.clear();
    rewatchRetired(state, std::move(unwatched));
    state.pendingImports.clear();
    state.growth.clear();
    state.growthFloor = std::numeric_limits<std::uint64_t>::max();
    state.growthDue = false;
    state.trappedBuilds.clear();
    state.storedBuilds.clear();
    state.storedBuildsWoken.reset();
    state.liveBytes = 0;
    state.labelBytes = 0;
    state.failed.clear();
    state.failedJoins.clear();
    state.failedPieces.clear();
    state.failedBlocks.clear();
    state.refusals.clear();
    state.evictingRefusals.clear();
    state.gateRefusals.clear();
    forgetTrapRefusals(state);
    forgetWaitingJoins(state);
    state.ceiling = 0;
    state.allocationFailures = 0;
    state.allocationFailed = false;
    state.reportNoted = 0;
    state.device = VK_NULL_HANDLE;
    state.refreshedGeneration = 0;
    bumpEpoch(state);
}

namespace {

void runImportProbe(const Context& context, std::uint64_t base, std::uint64_t bytes, const std::function<const char*(HostImport&, VkResult&)>& importStep, const std::function<bool(std::uint32_t&)>& collect, ImportProbe& probe, const std::function<const char*(HostImport&, VkResult&)>& settleStep = {}) {
    HostImport import{base, bytes, VK_NULL_HANDLE, VK_NULL_HANDLE, 0};
    VkBuffer destination = VK_NULL_HANDLE;
    VkDeviceMemory destinationMemory = VK_NULL_HANDLE;
    VkCommandBuffer commands[3]{};
    VkFence fence = VK_NULL_HANDLE;
    bool submitted = false;
    const auto run = [&]() -> const char* {
        std::uint32_t quiet = 0;
        if (!collect(quiet)) return "the first collect";
        if (!collect(quiet)) return "the second collect";
        if (quiet != 0) return "an unwritten scratch range";
        if (const char* step = importStep(import, probe.result)) return step;
        if (!collect(probe.writtenAtImport)) return "the collect after the import";
        if (settleStep) {
            if (const char* step = settleStep(import, probe.result)) return step;
            if (!collect(probe.writtenDuringSettle)) return "the collect after the settle";
            if (!collect(probe.writtenAfterSettle)) return "the collect after a settled import";
        }
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = bytes;
        info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if ((probe.result = context.Function<PFN_vkCreateBuffer>("vkCreateBuffer")(context.device, &info, nullptr, &destination)) != VK_SUCCESS) return "vkCreateBuffer";
        VkMemoryRequirements requirements{};
        context.Function<PFN_vkGetBufferMemoryRequirements>("vkGetBufferMemoryRequirements")(context.device, destination, &requirements);
        if (requirements.memoryTypeBits == 0) return "the destination memory type";
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = requirements.size;
        allocation.memoryTypeIndex = static_cast<std::uint32_t>(std::countr_zero(requirements.memoryTypeBits));
        if ((probe.result = MemoryAccounting::Allocate(context, allocation, "host import probe", &destinationMemory)) != VK_SUCCESS) return "vkAllocateMemory";
        if ((probe.result = context.Function<PFN_vkBindBufferMemory>("vkBindBufferMemory")(context.device, destination, destinationMemory, 0)) != VK_SUCCESS) return "vkBindBufferMemory";
        VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocate.commandPool = context.pool;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 3;
        if ((probe.result = context.Function<PFN_vkAllocateCommandBuffers>("vkAllocateCommandBuffers")(context.device, &allocate, commands)) != VK_SUCCESS) return "vkAllocateCommandBuffers";
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        if ((probe.result = context.Function<PFN_vkBeginCommandBuffer>("vkBeginCommandBuffer")(commands[0], &begin)) != VK_SUCCESS) return "vkBeginCommandBuffer";
        const VkBufferCopy region{0, 0, bytes};
        context.Function<PFN_vkCmdCopyBuffer>("vkCmdCopyBuffer")(commands[0], import.buffer, destination, 1, &region);
        if ((probe.result = context.Function<PFN_vkEndCommandBuffer>("vkEndCommandBuffer")(commands[0])) != VK_SUCCESS) return "vkEndCommandBuffer";
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if ((probe.result = context.Function<PFN_vkBeginCommandBuffer>("vkBeginCommandBuffer")(commands[1], &begin)) != VK_SUCCESS) return "vkBeginCommandBuffer";
        context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands[1], import.buffer, 0, bytes, 0x02020202u);
        if ((probe.result = context.Function<PFN_vkEndCommandBuffer>("vkEndCommandBuffer")(commands[1])) != VK_SUCCESS) return "vkEndCommandBuffer";
        if ((probe.result = context.Function<PFN_vkBeginCommandBuffer>("vkBeginCommandBuffer")(commands[2], &begin)) != VK_SUCCESS) return "vkBeginCommandBuffer";
        context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands[2], import.buffer, 0, bytes, 0x05050505u);
        if ((probe.result = context.Function<PFN_vkEndCommandBuffer>("vkEndCommandBuffer")(commands[2])) != VK_SUCCESS) return "vkEndCommandBuffer";
        const VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if ((probe.result = context.Function<PFN_vkCreateFence>("vkCreateFence")(context.device, &fenceInfo, nullptr, &fence)) != VK_SUCCESS) return "vkCreateFence";
        const auto execute = [&](VkCommandBuffer buffer) -> const char* {
            if ((probe.result = context.Function<PFN_vkResetFences>("vkResetFences")(context.device, 1, &fence)) != VK_SUCCESS) return "vkResetFences";
            VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
            submit.commandBufferCount = 1;
            submit.pCommandBuffers = &buffer;
            {
                const QueueAccess access(context.queue);
                probe.result = context.Function<PFN_vkQueueSubmit>("vkQueueSubmit")(context.queue, 1, &submit, fence);
            }
            if (probe.result != VK_SUCCESS) return "vkQueueSubmit";
            submitted = true;
            if ((probe.result = context.Function<PFN_vkWaitForFences>("vkWaitForFences")(context.device, 1, &fence, VK_TRUE, 10'000'000'000ull)) != VK_SUCCESS) return "vkWaitForFences";
            submitted = false;
            return nullptr;
        };
        if (const char* step = execute(commands[0])) return step;
        if (!collect(probe.writtenAfterSubmit)) return "the collect after the submission";
        if (const char* step = execute(commands[0])) return step;
        if (!collect(probe.writtenAfterSecondSubmit)) return "the collect after the second submission";
        if (const char* step = execute(commands[1])) return step;
        if (!collect(probe.writtenAfterFill)) return "the collect after the fill";
        *reinterpret_cast<volatile std::uint8_t*>(base) = 2;
        if (!collect(probe.writtenByCpu)) return "the collect after a CPU store";
        for (std::uint64_t offset = 0; offset < bytes; offset += 4096) reinterpret_cast<volatile std::uint8_t*>(base)[offset] = 4;
        if (const char* step = execute(commands[2])) return step;
        for (std::uint64_t offset = 0; offset < bytes; offset += 4096) {
            if (reinterpret_cast<volatile std::uint8_t*>(base)[offset] != 5) ++probe.staleAfterFill;
        }
        return nullptr;
    };
    probe.failure = run();
    if (submitted) {
        const QueueAccess access(context.queue);
        context.Function<PFN_vkQueueWaitIdle>("vkQueueWaitIdle")(context.queue);
    }
    if (fence != VK_NULL_HANDLE) context.Function<PFN_vkDestroyFence>("vkDestroyFence")(context.device, fence, nullptr);
    if (commands[0] != VK_NULL_HANDLE) context.Function<PFN_vkFreeCommandBuffers>("vkFreeCommandBuffers")(context.device, context.pool, 3, commands);
    if (destination != VK_NULL_HANDLE) context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")(context.device, destination, nullptr);
    if (destinationMemory != VK_NULL_HANDLE) MemoryAccounting::Free(context, destinationMemory);
    if (import.buffer != VK_NULL_HANDLE) destroyImport(context, import);
}

void checkImportProbeDeviceLost(const ImportProbe& probe) {
    if (probe.result == VK_ERROR_DEVICE_LOST) Check(probe.result, probe.failure != nullptr ? probe.failure : "import probe");
}

#ifndef _WIN32
bool collectWriteWatch(std::uint64_t base, std::uint64_t bytes, std::uint32_t& pages) {
    pages = 0;
    return GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(static_cast<std::uintptr_t>(base), static_cast<std::size_t>(bytes), [](void* count, std::uintptr_t begin, std::uintptr_t end) { *static_cast<std::uint32_t*>(count) += static_cast<std::uint32_t>((end - begin) / 4096); }, &pages);
}
#endif

}

ImportProbe ProbeImportWriteProtection(const Context& context) {
    ImportProbe probe;
#ifdef _WIN32
    if (context.hostImportAlignment == 0) {
        probe.failure = "host import support";
        return probe;
    }
    constexpr std::uint64_t page = 4096;
    const std::uint64_t alignment = std::max<std::uint64_t>(context.hostImportAlignment, page);
    const std::uint64_t bytes = (4096 * page + alignment - 1) / alignment * alignment;
    probe.pages = static_cast<std::uint32_t>(bytes / page);
    void* raw = VirtualAlloc(nullptr, static_cast<SIZE_T>(bytes + alignment), MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE);
    if (raw == nullptr) {
        probe.failure = "VirtualAlloc";
        return probe;
    }
    const auto base = (reinterpret_cast<std::uint64_t>(raw) + alignment - 1) / alignment * alignment;
    auto* scratch = reinterpret_cast<volatile std::uint8_t*>(base);
    for (std::uint64_t offset = 0; offset < bytes; offset += page) scratch[offset] = 1;
    std::vector<void*> written(static_cast<std::size_t>(bytes / page));
    const auto collect = [&](std::uint32_t& pages) {
        ULONG_PTR count = written.size();
        DWORD granularity = 0;
        if (GetWriteWatch(WRITE_WATCH_FLAG_RESET, reinterpret_cast<void*>(base), static_cast<SIZE_T>(bytes), written.data(), &count, &granularity) != 0) return false;
        pages = static_cast<std::uint32_t>(count);
        return true;
    };
    std::uint32_t touched = 0;
    if (!collect(touched)) probe.failure = "GetWriteWatch";
    else if (context.settleQueue == VK_NULL_HANDLE || context.settleQueueMutex == nullptr) probe.failure = "the settle queue";
    else runImportProbe(context, base, bytes, [&](HostImport& import, VkResult& result) { return createImport(context, import, result, false); }, collect, probe, [&](HostImport& import, VkResult& result) { return settleImport(context, Imports(), import, result); });
    VirtualFree(raw, 0, MEM_RELEASE);
    checkImportProbeDeviceLost(probe);
    return probe;
#else
    if (context.hostImportAlignment == 0) {
        probe.failure = "host import support";
        return probe;
    }
    // Without a write watch the write-protection fields stay empty (the collect reports none),
    // but the coherence measurement still runs: a plain CPU read after a GPU fill.
    constexpr std::uint64_t page = 4096;
    const std::uint64_t alignment = std::max<std::uint64_t>(context.hostImportAlignment, page);
    const std::uint64_t bytes = (4 * page + alignment - 1) / alignment * alignment;
    probe.pages = static_cast<std::uint32_t>(bytes / page);
    void* raw = mmap(nullptr, bytes + alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (raw == MAP_FAILED) {
        probe.failure = "mmap";
        return probe;
    }
    const auto base = (reinterpret_cast<std::uint64_t>(raw) + alignment - 1) / alignment * alignment;
    auto* scratch = reinterpret_cast<volatile std::uint8_t*>(base);
    for (std::uint64_t offset = 0; offset < bytes; offset += page) scratch[offset] = 1;
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(reinterpret_cast<const void*>(base), bytes);
    runImportProbe(context, base, bytes, [&](HostImport& import, VkResult& result) { return createImport(context, import, result, false); }, [&](std::uint32_t& pages) { return collectWriteWatch(base, bytes, pages); }, probe);
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(reinterpret_cast<const void*>(base), bytes);
    munmap(raw, bytes + alignment);
    checkImportProbeDeviceLost(probe);
    return probe;
#endif
}

ImportProbe ProbeDmaBufImportWriteProtection(const Context& context, bool sparse) {
    ImportProbe probe;
#ifdef _WIN32
    static_cast<void>(context);
    static_cast<void>(sparse);
    probe.failure = "the Linux write watch";
    return probe;
#elif defined(__APPLE__)
    static_cast<void>(context);
    static_cast<void>(sparse);
    probe.failure = "dma-buf import support";
    return probe;
#else
    if (!context.dmaBufImport || (sparse && !context.sparseBinding)) {
        probe.failure = sparse ? "sparse dma-buf import support" : "dma-buf import support";
        return probe;
    }
    constexpr std::uint64_t page = 4096;
    const std::uint64_t alignment = std::max<std::uint64_t>(context.hostImportAlignment, sparse ? SparseBlockBytes : page);
    const std::uint64_t bytes = (4 * page + alignment - 1) / alignment * alignment;
    probe.pages = static_cast<std::uint32_t>(bytes / page);
    const int file = memfd_create("aps5-dma-buf-import-probe", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (file < 0) {
        probe.failure = "memfd_create";
        return probe;
    }
    void* mapped = MAP_FAILED;
    if (ftruncate(file, static_cast<off_t>(bytes)) == 0 && fcntl(file, F_ADD_SEALS, F_SEAL_SHRINK) == 0) mapped = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, file, 0);
    if (mapped == MAP_FAILED) {
        close(file);
        probe.failure = "the shared scratch mapping";
        return probe;
    }
    const auto base = reinterpret_cast<std::uint64_t>(mapped);
    auto* scratch = reinterpret_cast<volatile std::uint8_t*>(base);
    for (std::uint64_t offset = 0; offset < bytes; offset += page) scratch[offset] = 1;
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(reinterpret_cast<const void*>(base), bytes);
    runImportProbe(context, base, bytes, [&](HostImport& import, VkResult& result) -> const char* {
        const int copy = dup(file);
        if (copy < 0) {
            result = VK_ERROR_INITIALIZATION_FAILED;
            return "dup";
        }
        const GuestArena::SharedBackingRun whole{0, import.bytes};
        const char* step = createDmaBufImport(context, import, copy, std::span<const GuestArena::SharedBackingRun>(&whole, 1), result);
        if (step != nullptr || !sparse) return step;
        const VkExternalMemoryBufferCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO, nullptr, VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT};
        VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, &external};
        bufferInfo.flags = VK_BUFFER_CREATE_SPARSE_BINDING_BIT;
        bufferInfo.size = bytes;
        bufferInfo.usage = SparseImportUsage;
        ImportFamilies families;
        shareDmaBufImport(context, bufferInfo, families, true);
        VkBuffer buffer = VK_NULL_HANDLE;
        if ((result = context.Function<PFN_vkCreateBuffer>("vkCreateBuffer")(context.device, &bufferInfo, nullptr, &buffer)) != VK_SUCCESS) return "vkCreateBuffer";
        VkMemoryRequirements requirements{};
        context.Function<PFN_vkGetBufferMemoryRequirements>("vkGetBufferMemoryRequirements")(context.device, buffer, &requirements);
        if (requirements.size > bytes || ((requirements.memoryTypeBits >> import.memoryType) & 1u) == 0) {
            context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")(context.device, buffer, nullptr);
            result = VK_ERROR_FORMAT_NOT_SUPPORTED;
            return "sparse probe memory requirements";
        }
        context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")(context.device, import.buffer, nullptr);
        import.buffer = buffer;
        const VkSparseMemoryBind memory{0, requirements.size, import.memory, 0, 0};
        const VkSparseBufferMemoryBindInfo buffers{buffer, 1, &memory};
        VkBindSparseInfo bind{VK_STRUCTURE_TYPE_BIND_SPARSE_INFO};
        bind.bufferBindCount = 1;
        bind.pBufferBinds = &buffers;
        const VkFenceCreateInfo info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VkFence fence = VK_NULL_HANDLE;
        if ((result = context.Function<PFN_vkCreateFence>("vkCreateFence")(context.device, &info, nullptr, &fence)) != VK_SUCCESS) return "vkCreateFence";
        const bool ownQueue = context.sparseQueue != VK_NULL_HANDLE && context.sparseQueueMutex != nullptr;
        {
            std::unique_lock<std::mutex> queueLock;
            if (ownQueue) queueLock = std::unique_lock(*context.sparseQueueMutex);
            result = context.Function<PFN_vkQueueBindSparse>("vkQueueBindSparse")(ownQueue ? context.sparseQueue : context.queue, 1, &bind, fence);
            if (result == VK_SUCCESS) {
                result = context.Function<PFN_vkWaitForFences>("vkWaitForFences")(context.device, 1, &fence, VK_TRUE, 10'000'000'000ull);
                if (result != VK_SUCCESS) context.Function<PFN_vkQueueWaitIdle>("vkQueueWaitIdle")(ownQueue ? context.sparseQueue : context.queue);
            }
        }
        context.Function<PFN_vkDestroyFence>("vkDestroyFence")(context.device, fence, nullptr);
        return result == VK_SUCCESS ? nullptr : "sparse probe binding";
    }, [&](std::uint32_t& pages) { return GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix() ? collectWriteWatch(base, bytes, pages) : (pages = 0, true); }, probe);
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(reinterpret_cast<const void*>(base), bytes);
    munmap(mapped, bytes);
    close(file);
    checkImportProbeDeviceLost(probe);
    return probe;
#endif
}

ImportWatch PrepareImportWatch(const Context& context) {
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    decideImportWatch(context, state);
    return state.unwatchImports ? ImportWatch::Unwatch : ImportWatch::Watch;
}

bool DmaBufImportSelected(const Context& context) {
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    decideImportWatch(context, state);
    return state.dmaBufSelected;
}

bool SparseDmaBufImportSelected(const Context& context) {
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    decideImportWatch(context, state);
    return state.dmaBufSelected && context.sparseBinding && state.sparseDmaBufImportsCoherent;
}

void SetImportWatch(const Context& context, ImportWatch watch) {
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    if (state.watchDevice != context.device) state.sparseDmaBufImportsCoherent = false;
    state.watchDevice = context.device;
    state.unwatchImports = watch == ImportWatch::Unwatch;
    state.unwatchDmaBufImports = state.unwatchImports;
    state.dmaBufSelected = false;
    state.gateRefusals.clear();
}

void SetHostImportWindow(std::uint64_t bytes) {
    importWindow.store(bytes, std::memory_order_relaxed);
}

void SetHostImportRangeWindow(std::uint64_t bytes) {
    rangeImportWindow.store(bytes, std::memory_order_relaxed);
}

void SetHostImportPieceBytes(std::uint64_t bytes) {
    importPieceBytes.store(bytes, std::memory_order_relaxed);
}

std::uint64_t CarriedHostImports() {
    return carriedImports.load(std::memory_order_relaxed);
}

void SetHostImportMaxBytes(std::uint64_t bytes) {
    importMaxBytes.store(bytes, std::memory_order_relaxed);
}

void NoteHostImportFrame() {
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    state.previousFrameFloor = state.frameFloor;
    state.frameFloor = state.useCounter + 1;
    ++state.framesEnded;
    forgetTrapRefusals(state, [&](const auto& refusal) { return state.framesEnded - refusal.second.frame >= TrapRefusalFrames; });
#ifdef _WIN32
    std::erase_if(state.waitingJoins, [&](const auto& waiting) { return state.framesEnded - waiting.second.frame >= WaitingJoinFrames; });
#endif
    markUses(state, std::chrono::steady_clock::now());
}

void SetHostImportIdle(std::chrono::steady_clock::duration idle) {
    idleOverride.store(idle.count(), std::memory_order_relaxed);
}

std::uint64_t HostImportEpoch() {
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    return state.epoch;
}

std::uint64_t HostImportFramesEnded() {
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    return state.framesEnded;
}

void SetHostImportBudget(std::uint64_t bytes) {
    budgetOverride.store(bytes, std::memory_order_relaxed);
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    state.ceiling = 0;
    state.allocationFailures = 0;
    state.allocationFailed = false;
    state.reportNoted = 0;
    state.growthDue = state.growthFloor != std::numeric_limits<std::uint64_t>::max();
}

std::uint64_t HostImportBudgetFor(const VkPhysicalDeviceMemoryProperties& memory, const VkPhysicalDeviceMemoryBudgetPropertiesEXT* reported, std::uint64_t configured, std::uint64_t liveBytes) {
    const auto heap = hostHeapIndex(memory);
    if (reported == nullptr || !heap || reported->heapBudget[*heap] == 0) return configured;
    const auto granted = reported->heapBudget[*heap];
    const auto others = reported->heapUsage[*heap] - std::min<std::uint64_t>(reported->heapUsage[*heap], liveBytes);
    const auto held = others + granted / 8u;
    constexpr std::uint64_t step = 64ull << 20u;
    return std::min(configured, granted > held ? (granted - held) / step * step : 0u);
}

bool HostImportsInHeapUsage(VkDriverId driver) {
    return driver == VK_DRIVER_ID_MOLTENVK;
}

VkPhysicalDeviceMemoryBudgetPropertiesEXT UsageWithoutHostImports(const VkPhysicalDeviceMemoryProperties& memory, VkPhysicalDeviceMemoryBudgetPropertiesEXT reported, std::uint64_t liveBytes, bool importsInUsage) {
    if (!importsInUsage) return reported;
    if (const auto heap = hostHeapIndex(memory)) reported.heapUsage[*heap] -= std::min<VkDeviceSize>(reported.heapUsage[*heap], liveBytes);
    return reported;
}

std::uint64_t GrownHostImportBudget(std::uint64_t configured, std::uint64_t granted, std::uint64_t usage, std::uint64_t liveBytes) {
#ifdef _WIN32
    constexpr std::uint64_t largest = 6144ull << 20u;
    constexpr std::uint64_t reserve = 2048ull << 20u;
    constexpr std::uint64_t step = 256ull << 20u;
    if (granted == 0 || usage < liveBytes) return configured;
    const auto held = usage - liveBytes + reserve;
    return std::max(configured, std::min(largest, granted > held ? (granted - held) / step * step : 0u));
#else
    static_cast<void>(granted);
    static_cast<void>(usage);
    static_cast<void>(liveBytes);
    return configured;
#endif
}

std::uint64_t HostImportBudgetWith(std::uint64_t configured, bool set, std::uint64_t reported, bool allocationFailed, std::uint64_t ceiling) {
    const auto budget = set || !allocationFailed ? configured : std::max<std::uint64_t>(std::min(configured, reported), 1);
    return ceiling != 0 ? std::min(budget, ceiling) : budget;
}

void SetAddressCopyLimit(std::uint64_t bytes) {
    addressCopyLimitOverride.store(bytes, std::memory_order_relaxed);
}

AddressCopyCounters& AddressCopyCounters::ThisThread() {
    auto& lease = HostThreadLocal<AddressCopyLease, AddressCopyLease>();
    if (lease.counters == nullptr) {
        auto& registry = addressCopyRegistry();
        std::lock_guard lock(registry.mutex);
        if (registry.unused.empty()) {
            lease.counters = &registry.counters.emplace_back();
        } else {
            lease.counters = registry.unused.back();
            registry.unused.pop_back();
        }
    }
    return *lease.counters;
}

void AddressCopyCounters::Count(std::uint64_t copied) {
    bytes.store(bytes.load(std::memory_order_relaxed) + copied, std::memory_order_relaxed);
    const auto epoch = addressCopyEpoch.load(std::memory_order_relaxed) & AddressCopyEpochMask;
    const auto kept = largest.load(std::memory_order_relaxed);
    const auto clamped = std::min(copied, AddressCopyLargestMask);
    if ((kept >> AddressCopyEpochShift) != epoch || (kept & AddressCopyLargestMask) < clamped) largest.store(epoch << AddressCopyEpochShift | clamped, std::memory_order_relaxed);
}

AddressCopyCounters::Totals AddressCopyCounters::Fold() {
    auto& registry = addressCopyRegistry();
    std::lock_guard lock(registry.mutex);
    const auto epoch = addressCopyEpoch.load(std::memory_order_relaxed);
    Totals totals;
    for (const auto& counters : registry.counters) {
        totals.bytes += counters.bytes.load(std::memory_order_relaxed);
        const auto kept = counters.largest.load(std::memory_order_relaxed);
        if ((kept >> AddressCopyEpochShift) == (epoch & AddressCopyEpochMask)) totals.largest = std::max(totals.largest, kept & AddressCopyLargestMask);
    }
    addressCopyEpoch.store(epoch + 1, std::memory_order_relaxed);
    return totals;
}

std::uint64_t AddressCopyCounters::Limit() {
    return addressCopyLimit();
}

void SetHostImportDeferredSettles(bool enabled) {
#ifdef _WIN32
    deferredSettles.store(enabled, std::memory_order_relaxed);
#else
    static_cast<void>(enabled);
#endif
}

std::uint64_t HostImportBudget(const VkPhysicalDeviceMemoryProperties& memory, const std::uint64_t physicalBytes) {
    std::uint64_t hostHeap = 0;
    for (std::uint32_t index = 0; index < std::min<std::uint32_t>(memory.memoryHeapCount, VK_MAX_MEMORY_HEAPS); ++index) {
        if ((memory.memoryHeaps[index].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) == 0) hostHeap = std::max<std::uint64_t>(hostHeap, memory.memoryHeaps[index].size);
    }
    const auto fromMemory = std::max<std::uint64_t>(6144ull << 20u, physicalBytes / 2);
    const auto reserve = std::max<std::uint64_t>(2048ull << 20u, std::min<std::uint64_t>(hostHeap / 2, 4096ull << 20u));
    return hostHeap > reserve ? std::min(fromMemory, hostHeap - reserve) : fromMemory;
}

std::uint64_t HostImportLiveBytes() {
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    return state.liveBytes;
}

std::uint64_t HostImportBudgetRemaining(const Context& context) {
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    const auto budget = effectiveBudget(context, state);
    const auto pinned = pinnedTotal(state);
    return budget > pinned ? budget - pinned : 0;
}

const char* ImportRequesterName(ImportRequester requester) {
    switch (requester) {
        case ImportRequester::Map: return "map";
        case ImportRequester::Build: return "build";
        case ImportRequester::Access: return "access";
        case ImportRequester::Join: return "join";
        case ImportRequester::Segment: return "segment";
        case ImportRequester::ColorTarget: return "color target";
        case ImportRequester::Label: return "label";
    }
    return "unknown";
}

HostImportCounts HostImportCounters() {
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    return {state.imports.size(), state.liveBytes, state.counts, state.growth.size(), state.budgetChecks, retiredPinnedBytes.load(std::memory_order_acquire), state.credited, state.creditedBytes, state.labelBytes, state.idleReleased, state.idleReleasedBytes};
}

std::string FormatHostImportCounts(const HostImportCounts& counts) {
    HostImportRequesterCounts total;
    std::string requesters;
    for (std::size_t index = 0; index < counts.requesters.size(); ++index) {
        const auto& requested = counts.requesters[index];
        total.made += requested.made;
        total.madeBytes += requested.madeBytes;
        total.refused += requested.refused;
        total.refusedBytes += requested.refusedBytes;
        total.failed += requested.failed;
        total.remembered += requested.remembered;
        total.deferredByHostStores += requested.deferredByHostStores;
        total.fenced += requested.fenced;
        total.unfenced += requested.unfenced;
        char part[96];
        std::snprintf(part, sizeof(part), "%s%s %llu/%llu/%llu", index == 0 ? "" : ", ", ImportRequesterName(static_cast<ImportRequester>(index)), static_cast<unsigned long long>(requested.made), static_cast<unsigned long long>(requested.refused), static_cast<unsigned long long>(requested.failed));
        requesters += part;
    }
    char text[256];
    std::snprintf(text, sizeof(text), "%llu live (%.1f MiB); made %llu (%.1f MiB), refused %llu (%.1f MiB, %llu remembered), failed %llu; by requester (made/refused/failed): ", static_cast<unsigned long long>(counts.live), counts.liveBytes / 1048576.0, static_cast<unsigned long long>(total.made), total.madeBytes / 1048576.0, static_cast<unsigned long long>(total.refused), total.refusedBytes / 1048576.0, static_cast<unsigned long long>(total.remembered), static_cast<unsigned long long>(total.failed));
    if (counts.retiredPinnedBytes != 0) {
        char pinned[64];
        std::snprintf(pinned, sizeof(pinned), "; %.1f MiB retired and still pinned", counts.retiredPinnedBytes / 1048576.0);
        requesters += pinned;
    }
    if (counts.credited != 0) {
        char credited[96];
        std::snprintf(credited, sizeof(credited), "; %llu (%.1f MiB) admitted on retire credit", static_cast<unsigned long long>(counts.credited), counts.creditedBytes / 1048576.0);
        requesters += credited;
    }
    if (total.deferredByHostStores != 0) {
        char deferred[96];
        std::snprintf(deferred, sizeof(deferred), "; %llu deferred while host stores were open", static_cast<unsigned long long>(total.deferredByHostStores));
        requesters += deferred;
    }
    if (total.fenced != 0 || total.unfenced != 0) {
        char stores[128];
        std::snprintf(stores, sizeof(stores), "; %llu made while guest stores waited, %llu without holding guest stores back", static_cast<unsigned long long>(total.fenced), static_cast<unsigned long long>(total.unfenced));
        requesters += stores;
    }
    if (counts.labelBytes != 0) {
        char label[64];
        std::snprintf(label, sizeof(label), "; %.1f MiB of label windows", counts.labelBytes / 1048576.0);
        requesters += label;
    }
    if (counts.idleReleased != 0) {
        char idle[96];
        std::snprintf(idle, sizeof(idle), "; %llu (%.1f MiB) released while idle", static_cast<unsigned long long>(counts.idleReleased), counts.idleReleasedBytes / 1048576.0);
        requesters += idle;
    }
    return text + requesters;
}

void ReportHostImports() {
    const auto counts = HostImportCounters();
    if (std::all_of(counts.requesters.begin(), counts.requesters.end(), [](const HostImportRequesterCounts& requested) { return requested.made == 0 && requested.refused == 0 && requested.failed == 0 && requested.deferredByHostStores == 0; })) return;
    std::fprintf(stderr, "[gpu] host imports at shutdown: %s\n", FormatHostImportCounts(counts).c_str());
}

HostImportUse MeasureHostImportUse() {
    const auto start = std::chrono::steady_clock::now();
    HostImportUse use;
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> spans;
    {
        auto& state = Imports();
        std::unique_lock lock(state.mutex, std::try_to_lock);
        if (!lock.owns_lock()) return use;
        spans.reserve(state.imports.size());
        for (const auto& [base, entry] : state.imports) {
            const auto first = entry.pinnedBytes != 0 ? entry.memoryBase : entry.base;
            const auto bytes = entry.pinnedBytes != 0 ? entry.pinnedBytes : entry.bytes;
            spans.emplace_back(first, first + bytes);
            use.knownZero += entry.knownZeroBytes;
        }
        use.imports = state.imports.size();
        use.retiredPinned = retiredPinnedBytes.load(std::memory_order_acquire);
    }
    std::sort(spans.begin(), spans.end());
    std::vector<std::uintptr_t> bounds;
    bounds.reserve(spans.size() * 2);
    for (const auto& [first, end] : spans) {
        if (!bounds.empty() && first <= bounds.back()) {
            bounds.back() = std::max(bounds.back(), end);
            continue;
        }
        bounds.push_back(first);
        bounds.push_back(end);
    }
    for (std::size_t index = 0; index < bounds.size(); index += 2) use.bytes += bounds[index + 1] - bounds[index];
    if (!DirectMemoryUse_nid_no_patch(bounds.data(), bounds.size() / 2, &use.direct, &use.mapped)) return use;
    use.measured = true;
    use.walkMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    return use;
}

std::string FormatHostImportUse(const HostImportUse& use) {
    const auto mib = [](std::uint64_t bytes) { return static_cast<double>(bytes) / 1048576.0; };
    const auto pages = [](std::uint64_t bytes) { return static_cast<unsigned long long>(bytes / 4096u); };
    const auto outside = use.bytes - use.direct;
    const auto unmapped = use.direct - use.mapped;
    char text[512];
    std::snprintf(text, sizeof(text), "[import-use] %llu live imports over %.1f MiB/%llu pages, retired and still pinned %.1f MiB; in direct memory %.1f/%llu (mapped by the title %.1f/%llu, allocated but not mapped %.1f/%llu), outside direct memory %.1f/%llu; known-zero when imported %.1f/%llu; walk %.2f ms",
        static_cast<unsigned long long>(use.imports), mib(use.bytes), pages(use.bytes), mib(use.retiredPinned), mib(use.direct), pages(use.direct), mib(use.mapped), pages(use.mapped), mib(unmapped), pages(unmapped), mib(outside), pages(outside), mib(use.knownZero), pages(use.knownZero), use.walkMs);
    return text;
}

void ReportHostImportUse() {
    if (!importUseTraced()) return;
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    static std::atomic<std::int64_t> lastReport{0};
    auto last = lastReport.load(std::memory_order_relaxed);
    if (now - last < 1000 || !lastReport.compare_exchange_strong(last, now, std::memory_order_relaxed)) return;
    if (const auto use = MeasureHostImportUse(); use.measured) std::fprintf(stderr, "%s\n", FormatHostImportUse(use).c_str());
}

HostImportSettleCounts HostImportSettles() {
#ifdef _WIN32
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    return {state.settlesSubmitted, state.settlesWaited, state.settlesRewatched, state.settlesParked, state.settleUnmapWaits, state.settlesKeptCompared};
#else
    return {};
#endif
}

std::uint64_t HostImportsSettled() {
    return settledImports.load(std::memory_order_relaxed);
}

const HostImport* HostImportFor(const Context& context, std::uint64_t address, std::size_t bytes, ImportRequester requester) {
    if (context.hostImportAlignment == 0 || bytes == 0 || bytes > std::numeric_limits<std::uint64_t>::max() - address) return nullptr;
    ensurePinWaiter();
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
#ifdef _WIN32
    settleUnwatchedImports(context, state);
#endif
    const bool sweep = idleSweepDue(state);
    // A hit is only valid while the registry has not changed since the imports were reconciled.
    if (!sweep && (!importsStale(context, state) || refreshedFromLoggedChanges(context, state))) {
        if (const auto* entry = findImport(state, address, address + bytes)) return entry;
    }
    const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
    refreshImports(context, state, lease);
    if (sweep) retireIdleImports(context, state, lease, address, address + bytes);
    return importAccess(context, state, address, address + bytes, lease, requester);
}

void RequireGpuLockBeforeImports(const char* where) {
    if (!importsLockOrderChecked || importsHeld == 0 || GuestMemory::GpuMutex().HeldByThisThread()) return;
    std::fprintf(stderr, "[lock] ASSERT: %s takes GuestMemory::GpuMutex while this thread holds the host imports mutex without it\n", where);
    std::abort();
}

bool ImportsHeldByThisThread() {
    return importsHeld != 0;
}

bool HostImportUsesDmaBuf(const Context& context, std::uint64_t address, std::size_t bytes) {
    if (context.hostImportAlignment == 0 || bytes == 0 || bytes > std::numeric_limits<std::uint64_t>::max() - address) return false;
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    if (importsStale(context, state)) return false;
    const auto* entry = peekImport(state, address, address + bytes);
    return entry != nullptr && entry->dmaBuf;
}

const HostImport* HostImportJoinedFor(const Context& context, std::uint64_t address, std::size_t bytes) {
    if (context.hostImportAlignment == 0 || bytes == 0 || bytes > std::numeric_limits<std::uint64_t>::max() - address) return nullptr;
    ensurePinWaiter();
#ifdef _WIN32
    releaseRetiredForWaitingJoins();
#endif
    auto& state = Imports();
    std::unique_lock lock(state.mutex);
#ifdef _WIN32
    settleUnwatchedImports(context, state);
#endif
    const auto end = address + bytes;
    if (!importsStale(context, state) || refreshedFromLoggedChanges(context, state)) {
        if (const auto* entry = findImport(state, address, end)) return entry;
    }
    const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
    refreshImports(context, state, lease);
    if (const auto* entry = importAccess(context, state, address, end, lease, ImportRequester::Access)) return entry;
    if (!joinedCovers(lease, address, end)) return nullptr;
    const auto* entry = importJoined(context, state, address, end, lease, true, &lock);
    return entry != nullptr && entry->base <= address && entry->base + entry->bytes >= end ? entry : nullptr;
}

const HostImport* ExistingHostImportFor(const Context& context, std::uint64_t address, std::size_t bytes) {
    if (context.hostImportAlignment == 0 || bytes == 0 || bytes > std::numeric_limits<std::uint64_t>::max() - address) return nullptr;
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    if (importsStale(context, state)) return nullptr;
    return findImport(state, address, address + bytes);
}

std::vector<HostImportCopy> ExistingHostImportCopies(const Context& context, std::uint64_t address, std::size_t bytes) {
    if (context.hostImportAlignment == 0 || bytes == 0 || bytes > std::numeric_limits<std::uint64_t>::max() - address) return {};
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    if (importsStale(context, state)) return {};
    std::vector<HostImportCopy> copies;
    const auto end = address + bytes;
    for (auto cursor = address; cursor < end;) {
        const auto* entry = peekImport(state, cursor, cursor + 1);
        if (entry == nullptr) return {};
        const auto next = std::min(end, entry->base + entry->bytes);
        copies.push_back({entry->buffer, HostImportOffset(*entry, cursor), next - cursor});
        cursor = next;
    }
    auto cursor = address;
    for (const auto& copy : copies) {
        static_cast<void>(findImport(state, cursor, cursor + copy.bytes));
        cursor += copy.bytes;
    }
    return copies;
}

bool WatchedAfterSettle(const Context& context, std::uint64_t address, std::size_t bytes) {
#ifdef _WIN32
    if (context.hostImportAlignment != 0 && bytes != 0 && bytes <= std::numeric_limits<std::uint64_t>::max() - address && GuestMemory::GpuMutex().HeldByThisThread()) {
        ensurePinWaiter();
        auto& state = Imports();
        std::lock_guard lock(state.mutex);
        if (importsStale(context, state)) {
            const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
            refreshImports(context, state, lease);
        }
        settleImportsNow(context, state, address, address + bytes);
    }
#endif
    return GuestMemory::Watched(address, bytes);
}

bool SettleOwnImports(const Context& context, std::uint64_t address, std::size_t bytes) {
#ifdef _WIN32
    if (context.hostImportAlignment == 0 || bytes == 0 || bytes > std::numeric_limits<std::uint64_t>::max() - address || !GuestMemory::GpuMutex().HeldByThisThread()) return true;
    ensurePinWaiter();
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    if (state.device != context.device) return true;
    if (importsStale(context, state)) {
        const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        refreshImports(context, state, lease);
    }
    return settleImportsNow(context, state, address, address + bytes);
#else
    static_cast<void>(context);
    static_cast<void>(address);
    static_cast<void>(bytes);
    return true;
#endif
}

#ifndef _WIN32
namespace {

bool privateAnonymousReadWrite(std::uint64_t begin, std::uint64_t end) {
#ifdef __APPLE__
    const auto region = [&](vm_region_flavor_t flavor, auto& info, mach_msg_type_number_t count) {
        mach_vm_address_t address = begin;
        mach_vm_size_t size = 0;
        mach_port_t object = MACH_PORT_NULL;
        const bool found = mach_vm_region(mach_task_self(), &address, &size, flavor, reinterpret_cast<vm_region_info_t>(&info), &count, &object) == KERN_SUCCESS;
        if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);
        return found && address <= begin && end <= address + size;
    };
    vm_region_basic_info_data_64_t basic{};
    vm_region_extended_info_data_t extended{};
    if (!region(VM_REGION_BASIC_INFO_64, basic, VM_REGION_BASIC_INFO_COUNT_64) || !region(VM_REGION_EXTENDED_INFO, extended, VM_REGION_EXTENDED_INFO_COUNT)) return false;
    return basic.protection == (VM_PROT_READ | VM_PROT_WRITE) && basic.inheritance == VM_INHERIT_COPY && extended.external_pager == 0;
#else
#ifdef PROCMAP_QUERY
    static const int mapsFile = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (mapsFile >= 0) {
        procmap_query query{};
        query.size = sizeof(query);
        query.query_addr = begin;
        if (ioctl(mapsFile, PROCMAP_QUERY, &query) == 0) return end <= query.vma_end && query.vma_flags == (PROCMAP_QUERY_VMA_READABLE | PROCMAP_QUERY_VMA_WRITABLE) && query.inode == 0;
        if (errno == ENOENT) return false;
    }
#endif
    std::FILE* maps = std::fopen("/proc/self/maps", "r");
    if (maps == nullptr) return false;
    bool covered = false;
    char line[512];
    while (std::fgets(line, sizeof(line), maps) != nullptr) {
        unsigned long long first = 0;
        unsigned long long last = 0;
        char permissions[5] = {};
        unsigned long long offset = 0;
        unsigned major = 0;
        unsigned minor = 0;
        unsigned long long inode = 0;
        if (std::sscanf(line, "%llx-%llx %4s %llx %x:%x %llu", &first, &last, permissions, &offset, &major, &minor, &inode) != 7 || begin < first || begin >= last) continue;
        covered = end <= last && std::strcmp(permissions, "rw-p") == 0 && inode == 0;
        break;
    }
    std::fclose(maps);
    return covered;
#endif
}

}
#endif

std::shared_ptr<HostImport> UnregisteredHostImport(const Context& context, std::uint64_t address, std::size_t bytes) {
    const auto alignment = context.hostImportAlignment;
    if (alignment == 0 || bytes == 0 || address > std::numeric_limits<std::uint64_t>::max() - bytes - 2 * alignment) return nullptr;
    const auto base = address / alignment * alignment;
    const auto end = (address + bytes + alignment - 1) / alignment * alignment;
    if (const auto range = GuestAllocations::GuestAllocationsLookup_nid_postfix(static_cast<std::uintptr_t>(base), true); range != nullptr && range->address < end) return nullptr;
#ifdef _WIN32
    const void* allocation = nullptr;
    for (std::uint64_t cursor = base; cursor < end;) {
        MEMORY_BASIC_INFORMATION info{};
        if (VirtualQuery(reinterpret_cast<const void*>(cursor), &info, sizeof(info)) == 0 || info.State != MEM_COMMIT || info.Type != MEM_PRIVATE || info.Protect != PAGE_READWRITE) return nullptr;
        if (allocation == nullptr) allocation = info.AllocationBase;
        if (info.AllocationBase != allocation) return nullptr;
        cursor = reinterpret_cast<std::uint64_t>(info.BaseAddress) + info.RegionSize;
    }
#else
    if (!privateAnonymousReadWrite(base, end)) return nullptr;
#endif
    std::map<std::uint64_t, HostImport> made;
    auto& entry = made.emplace(base, HostImport{base, end - base, VK_NULL_HANDLE, VK_NULL_HANDLE, 0}).first->second;
    VkResult failure = VK_SUCCESS;
    if (createHostPointerImport(context, entry, failure) != nullptr) return nullptr;
    auto holder = std::make_shared<RetiredImport>(context.device, context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer"), context.Function<PFN_vkFreeMemory>("vkFreeMemory"), made.extract(base));
    return std::shared_ptr<HostImport>(holder, &holder->node.mapped());
}

bool ImportMappedRanges(const Context& context, const GuestAllocations::Mapped& ranges, std::uint64_t generation, bool adoptDevice) {
    if (context.hostImportAlignment == 0) return true;
    ensurePinWaiter();
    const bool withoutGpu = !GuestMemory::GpuMutex().HeldByThisThread();
    auto& state = Imports();
    std::unique_lock lock(state.mutex);
    if (!adoptDevice && (state.device != context.device || state.watchDevice != context.device)) return false;
    const bool adopting = state.device != context.device;
    GuestAllocations::Lease current;
    if (adopting) {
        current = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        refreshImports(context, state, current);
    } else if (state.refreshedGeneration > generation) {
        return true;
    }
    for (const auto& mapped : ranges) {
        const auto range = mapped.lock();
        if (range == nullptr || range->bytes <= 0x10000) continue;
        if (current.empty()) current = GuestAllocations::GuestAllocationsAcquireMapped_nid_no_patch(ranges);
        if (leasedRangeOwner(current, range->address) != range) continue;
        try {
            auto run = importRun(current, range->address, std::numeric_limits<std::uint64_t>::max(), effectiveBudget(context, state));
            std::optional<MapImportGate::ImportHold> hold;
            if (withoutGpu) {
                auto stripes = MapImportGate::StripesOf(run.base, run.base + run.bytes);
                bool owned = true;
                for (;;) {
                    lock.unlock();
                    hold.reset();
                    hold.emplace(stripes);
                    MapImportGate::RunUnlockedHookForTest();
                    lock.lock();
                    if (state.device != context.device || state.watchDevice != context.device) return false;
                    if (state.refreshedGeneration > generation) return true;
                    current = GuestAllocations::GuestAllocationsAcquireMapped_nid_no_patch(ranges);
                    owned = leasedRangeOwner(current, range->address) == range;
                    if (!owned) break;
                    run = importRun(current, range->address, std::numeric_limits<std::uint64_t>::max(), effectiveBudget(context, state));
                    if (hold->Covers(run.base, run.base + run.bytes)) break;
                    MapImportGate::CountRetry();
                    stripes |= MapImportGate::StripesOf(run.base, run.base + run.bytes);
                }
                if (!owned) continue;
            }
            const bool replacing = wouldRetireImport(state, run);
            if (withoutGpu) {
                const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> span{{{run.base, run.base + run.bytes}}};
                if (replacing || StorageTexture::UnwatchHookLocksGpu(span)) return false;
            } else if (replacing) {
                current = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
                if (leasedRangeOwner(current, range->address) != range) continue;
            }
            if (!state.importedAtMap.emplace(range->address, range->bytes).second && findImport(state, range->address, range->address + range->bytes) == nullptr) continue;
            state.mapGeneration = generation;
            struct Mapping {
                HostImports& state;
                ~Mapping() { state.mapping = nullptr; }
            } mapping{state};
            state.mapping = &ranges;
            importAllocation(context, state, range->address, current, ImportRequester::Map, 0, false);
        } catch (const DmaBufImportFailure&) {
            throw;
        } catch (const DeviceLostImportFailure&) {
            throw;
        } catch (const std::exception& error) {
            std::fprintf(stderr, "[gpu] import of GPU memory mapped at 0x%llx+0x%zx failed: %s\n", static_cast<unsigned long long>(range->address), range->bytes, error.what());
        }
    }
    return true;
}

bool RegisteredReadableCovers(std::uint64_t address, std::size_t bytes, std::vector<RegisteredPiece>* pieces) {
    if (pieces == nullptr) return GuestAllocations::GuestAllocationsRegisteredReadableEnd_nid_postfix(address, bytes, nullptr) != 0;
    pieces->clear();
    std::vector<GuestAllocations::Range> ranges;
    if (GuestAllocations::GuestAllocationsRegisteredReadableEnd_nid_postfix(address, bytes, &ranges) == 0) return false;
    pieces->reserve(ranges.size());
    for (const auto& range : ranges) pieces->push_back({range.address, range.bytes, range.HostWritable(), range.gpu});
    return true;
}

bool RegisteredAroundUnreadable(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) {
    const auto lease = GuestAllocations::GuestAllocationsAcquireAll_nid_postfix();
    std::vector<std::uint64_t> readable;
    std::vector<std::uint64_t> unreadable;
    for (const auto& [begin, end] : ranges) {
        for (auto at = begin; at < end;) {
            const auto found = std::upper_bound(lease.begin(), lease.end(), at, [](std::uint64_t value, const auto& range) { return value < range->address; });
            if (found == lease.begin()) return false;
            const auto& range = *std::prev(found);
            if (range->address + range->bytes <= at) return false;
            (range->HostReadable() ? readable : unreadable).push_back(range->allocationAddress);
            at = range->address + range->bytes;
        }
    }
    return !readable.empty() && std::all_of(unreadable.begin(), unreadable.end(), [&](std::uint64_t allocation) { return std::find(readable.begin(), readable.end(), allocation) != readable.end(); });
}

std::uint64_t RegisteredReadableEnd(std::uint64_t address) {
    return GuestAllocations::GuestAllocationsRegisteredReadableEnd_nid_postfix(address, 1, nullptr);
}

std::uint64_t RegisteredReadableRunEnd(std::uint64_t address, std::uint64_t bytes) {
    return GuestAllocations::GuestAllocationsRegisteredReadableRunEnd_nid_postfix(address, bytes);
}

std::uint64_t HostImportSetGeneration() {
    return importSetGeneration.load(std::memory_order_acquire);
}

bool HostImportCovers(const Context& context, std::uint64_t address, std::size_t bytes) {
    if (context.hostImportAlignment == 0 || bytes == 0 || bytes > std::numeric_limits<std::uint64_t>::max() - address) return false;
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    // Imports of a replaced device are not this device's; a stale registry only means an import
    // may be dropped at the next reconcile, which the binding path handles.
    return state.device == context.device && peekImport(state, address, address + bytes) != nullptr;
}

bool ReadTrappableHostImportCovers(const Context& context, std::uint64_t address, std::size_t bytes, std::uint64_t page) {
    if (context.hostImportAlignment == 0 || bytes == 0 || page == 0 || (page & (page - 1)) != 0 || bytes > std::numeric_limits<std::uint64_t>::max() - address - page) return false;
    const auto first = address & ~(page - 1);
    const auto last = (address + bytes + page - 1) & ~(page - 1);
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    if (state.device != context.device || peekImport(state, address, address + bytes) == nullptr) return false;
    auto it = state.imports.upper_bound(first);
    if (it != state.imports.begin()) --it;
    for (; it != state.imports.end() && it->first < last; ++it) {
        const auto& entry = it->second;
        if (entry.base + entry.bytes <= first) continue;
        if (!entry.dmaBuf && !context.memoryPolicy.readTrapsOverHostPointerImports) return false;
    }
    return true;
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> HostImportsRefusedOverReadTraps() {
    auto& state = Imports();
    if (state.trapRefusalCount.load(std::memory_order_acquire) == 0) return {};
    std::lock_guard lock(state.mutex);
    forgetTrapRefusalsBefore(state, GuestAllocations::GuestAllocationsGeneration_nid_postfix());
    std::vector<std::pair<std::uint64_t, std::uint64_t>> refused;
    refused.reserve(state.trapRefusals.size());
    for (const auto& [run, refusal] : state.trapRefusals) refused.push_back(run);
    return refused;
}

bool HostImportSegmentsCover(const Context& context, std::uint64_t address, std::size_t bytes) {
    if (context.hostImportAlignment == 0 || bytes == 0 || bytes > std::numeric_limits<std::uint64_t>::max() - address) return false;
    std::vector<RegisteredPiece> pieces;
    if (!RegisteredReadableCovers(address, bytes, &pieces) || pieces.size() < 2) return false;
    if (std::any_of(pieces.begin(), pieces.end(), [&](const RegisteredPiece& piece) { return piece.writable != pieces.front().writable || piece.gpu != pieces.front().gpu; })) return false;
    const auto end = address + bytes;
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    if (state.device != context.device) return false;
    const HostImport* previous = nullptr;
    for (const auto& piece : pieces) {
        const auto from = std::max(piece.address, address);
        const auto to = std::min(piece.address + piece.bytes, end);
        const auto* import = peekImport(state, from, to);
        if (import == nullptr) return false;
        if (import != previous && previous != nullptr && from % 65536 != 0) return false;
        previous = import;
    }
    return true;
}

bool HostImportOverlaps(const Context& context, std::uint64_t address, std::size_t bytes) {
    if (context.hostImportAlignment == 0 || bytes == 0 || bytes > std::numeric_limits<std::uint64_t>::max() - address) return false;
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    if (state.device != context.device) return false;
    const auto next = state.imports.lower_bound(address);
    if (next != state.imports.end() && next->first < address + bytes) return true;
    return next != state.imports.begin() && std::prev(next)->second.base + std::prev(next)->second.bytes > address;
}

bool ComparedHostImportCovers(const Context& context, std::uint64_t address, std::size_t bytes) {
    if (context.hostImportAlignment == 0 || bytes == 0 || bytes > std::numeric_limits<std::uint64_t>::max() - address) return false;
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
#ifdef _WIN32
    if (settlesPrivateImports(context, state)) return false;
#endif
    const auto* import = state.device == context.device ? peekImport(state, address, address + bytes) : nullptr;
    return import != nullptr && import->unwatched;
}

GuestBufferMemory::GuestBufferMemory(const Context& context) : context(context) {}

bool GuestBufferMemory::WritesOverlap(std::uint64_t address, std::size_t bytes) const {
    return std::any_of(writes.begin(), writes.end(), [&](const auto& range) { return address < range.second && range.first < address + bytes; });
}

void GuestBufferMemory::CountAddressBuild(double snapshotsUs) {
    auto& totals = AddressBuilds();
    auto& timing = ThreadAddressTiming();
    std::lock_guard lock(totals.mutex);
    ++totals.builds;
    totals.sums.leaseUs += timing.leaseUs;
    totals.sums.importsUs += timing.importsUs;
    totals.sums.mirrorsUs += timing.mirrorsUs;
    totals.sums.compareUs += timing.compareUs;
    totals.sums.blocksCompared += timing.blocksCompared;
    totals.sums.blocksCopied += timing.blocksCopied;
    totals.snapshotsUs += snapshotsUs;
    timing = {};
    const auto now = std::chrono::steady_clock::now();
    if (now - totals.lastReport < std::chrono::seconds(10)) return;
    totals.lastReport = now;
    const auto per = [&](double us) { return us / static_cast<double>(totals.builds); };
    const auto table = BdaResources::TableCacheCounters();
    const auto& seen = totals.tableSeen;
    const auto delta = [](std::uint64_t now, std::uint64_t before) { return static_cast<unsigned long long>(now - before); };
    const auto space = AddressSpaceCounters();
    const auto& spaceSeen = totals.spaceSeen;
    AgcDriver::ProfilePrint_nid_no_patch("[address] %llu address-based builds (10 s), us per build: lease %.0f, imports pass %.0f, mirror prepare %.0f, compare %.0f (%.0f blocks, %.1f copied), snapshots %.0f; space hits %llu (patched after an import change %llu) / rebuilds: generation %llu, epoch %llu, growth %llu (after a release that made room for a refused run %llu, releases that left none %llu), device %llu, waiter drop %llu, first %llu; updated from the change log %llu (%llu of %llu ranges kept); unpublished %llu, dissolved: overlap %llu, imports %llu%s; heap mirror retries %llu (imported %llu, owed %llu, %llu reuses sent to a build); [bda-table] hits %llu / misses %llu (space tables %llu), first entry: expired %llu, hash differs low %llu / heap %llu, same hash %llu, none held %llu\n", static_cast<unsigned long long>(totals.builds), per(totals.sums.leaseUs), per(totals.sums.importsUs), per(totals.sums.mirrorsUs), per(totals.sums.compareUs), per(static_cast<double>(totals.sums.blocksCompared)), per(static_cast<double>(totals.sums.blocksCopied)), per(totals.snapshotsUs), delta(space.hits, spaceSeen.hits), delta(space.patchedEpoch, spaceSeen.patchedEpoch), delta(space.rebuiltGeneration, spaceSeen.rebuiltGeneration), delta(space.rebuiltEpoch, spaceSeen.rebuiltEpoch), delta(space.rebuiltGrowth, spaceSeen.rebuiltGrowth), delta(space.rebuiltGrowthRelease, spaceSeen.rebuiltGrowthRelease), delta(space.releasesWithoutRoom, spaceSeen.releasesWithoutRoom), delta(space.rebuiltDevice, spaceSeen.rebuiltDevice), delta(space.rebuiltWaiterDrop, spaceSeen.rebuiltWaiterDrop), delta(space.rebuiltFirst, spaceSeen.rebuiltFirst), delta(space.updated, spaceSeen.updated), delta(space.updateKeptRanges, spaceSeen.updateKeptRanges), delta(space.updateRanges, spaceSeen.updateRanges), delta(space.unpublished, spaceSeen.unpublished), delta(space.dissolvedOverlap, spaceSeen.dissolvedOverlap), delta(space.dissolvedImports, spaceSeen.dissolvedImports), space.enabled ? "" : " (cache off)", delta(space.heapRetries, spaceSeen.heapRetries), delta(space.heapRetryImports, spaceSeen.heapRetryImports), delta(space.heapRetryOwed, spaceSeen.heapRetryOwed), delta(space.heapRetryRetakes, spaceSeen.heapRetryRetakes), delta(table.hits, seen.hits), delta(table.misses, seen.misses), delta(table.spaceTables, seen.spaceTables), delta(table.firstExpired, seen.firstExpired), delta(table.firstDiffersLow, seen.firstDiffersLow), delta(table.firstDiffersHeap, seen.firstDiffersHeap), delta(table.firstSameHash, seen.firstSameHash), delta(table.firstEmpty, seen.firstEmpty));
    static StorageTexture::MirrorPublishCounts publishSeen{};
    const auto publish = StorageTexture::MirrorPublishTotals();
    std::string fallbackReasons;
    for (std::size_t reason = 0; reason < StorageTexture::MirrorFallbackReasons; ++reason) {
        const auto count = publish.reasons[reason] - publishSeen.reasons[reason];
        if (count == 0) continue;
        char text[96];
        std::snprintf(text, sizeof(text), "%s%s %llu/%.1f MiB", fallbackReasons.empty() ? "" : ", ", StorageTexture::MirrorFallbackName(static_cast<StorageTexture::MirrorFallback>(reason)), static_cast<unsigned long long>(count), static_cast<double>(publish.reasonBytes[reason] - publishSeen.reasonBytes[reason]) / 1048576.0);
        fallbackReasons += text;
    }
    AgcDriver::ProfilePrint_nid_no_patch("[address] mirror publish (10 s): published %llu (%.1f MiB), skipped unchanged %llu, fallbacks %llu (%s), refreshes %llu%s\n", delta(publish.published, publishSeen.published), static_cast<double>(publish.bytes - publishSeen.bytes) / 1048576.0, delta(publish.skipped, publishSeen.skipped), delta(publish.fallbacks, publishSeen.fallbacks), fallbackReasons.empty() ? "none" : fallbackReasons.c_str(), delta(publish.refreshed, publishSeen.refreshed), StorageTexture::MirrorPublishEnabled() ? "" : " (off)");
    publishSeen = publish;
    totals.tableSeen = table;
    totals.spaceSeen = space;
    totals.builds = 0;
    totals.sums = {};
    totals.snapshotsUs = 0;
}

std::vector<const ImageMirror*> GuestBufferMemory::HeldMirrors() const {
    std::vector<const ImageMirror*> held;
    for (const auto& region : regions) {
        if (region.mirror != nullptr) held.push_back(region.mirror.get());
    }
    return held;
}

bool GuestBufferMemory::EvictMirror(const std::shared_ptr<ImageMirror>& mirror) {
    bool found = false;
    for (auto& region : regions) {
        if (region.mirror == mirror) {
            region.mirror.reset();
            region.hostBacked = !region.writable;
            auto committed = GuestMemory::DescribeCommitted(region.begin, region.end - region.begin);
            if (!committed.whole) {
                region.sparse = true;
                region.backed = std::move(committed.ranges);
            } else {
                region.sparse = false;
                region.backed.clear();
            }
            found = true;
        }
    }
    return found;
}

bool GuestBufferMemory::WasEvicted(std::uint64_t address) const {
    return std::find(evictedRanges.begin(), evictedRanges.end(), address) != evictedRanges.end();
}

void GuestBufferMemory::RecordEvicted(std::uint64_t address) {
    if (!WasEvicted(address)) evictedRanges.push_back(address);
}

namespace {

void verifyKeptRange(const Context& context, const GuestAllocations::Range& range, const GuestAllocations::Lease& lease, std::uint64_t begin, std::uint64_t end, bool writable, const HostImport* entry) {
    Require(range.address >= begin && range.address + range.bytes <= end, "an address space update kept a region that a range leaves");
    Require(range.HostWritable() == writable, "an address space update kept a range whose protection changed");
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    Require(importAllocation(context, state, range.address, lease, ImportRequester::Build, 0, false) == entry, "an address space update kept another import than building the space again");
}

struct KeptRegion {
    std::uint64_t begin;
    std::uint64_t end;
    bool writable;
    const HostImport* entry;
};

std::vector<KeptRegion> keptRegions(const Context& context, HostImports& state, const SpaceOutline& outline) {
    std::vector<KeptRegion> kept;
    const auto window = importWindow.load(std::memory_order_relaxed);
    if (outline.device != context.device || window == 0 || window != outline.window) return kept;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> spans;
    std::uint64_t current = 0;
    if (!GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(outline.generation, spans, current, &spans)) return kept;
    std::sort(spans.begin(), spans.end());
    std::size_t merged = 0;
    for (const auto& span : spans) {
        if (merged != 0 && span.first <= spans[merged - 1].second) spans[merged - 1].second = std::max(spans[merged - 1].second, span.second);
        else spans[merged++] = span;
    }
    spans.resize(merged);
    kept.reserve(outline.direct.size());
    const auto stamp = ++state.useCounter;
    for (const auto& region : outline.direct) {
        const auto low = region.begin / window * window;
        const auto top = (region.end - 1) / window * window;
        const auto high = top <= std::numeric_limits<std::uint64_t>::max() - window ? top + window : std::numeric_limits<std::uint64_t>::max();
        const auto found = std::upper_bound(spans.begin(), spans.end(), low, [](std::uint64_t value, const auto& span) { return value < span.second; });
        if (found != spans.end() && found->first < high) continue;
        const auto* entry = peekImport(state, region.begin, region.end);
        if (entry == nullptr) continue;
        entry->lastUse = stamp;
        kept.push_back({region.begin, region.end, region.writable, entry});
    }
    return kept;
}

void stampSpaceUse(HostImports& state, const GuestBufferMemory::AddressSpace& space) {
    const auto stamp = ++state.useCounter;
    static const bool stampOnce = std::getenv("APS5_NO_SPACE_STAMP_ONCE") == nullptr;
    auto& spaceUse = state.spaceUses[space.serial];
    if (!stampOnce || spaceUse == 0) {
        for (const auto& region : space.base) {
            if (region.direct == nullptr) continue;
            region.direct->lastUse = stamp;
            if (stampOnce) region.direct->spaceSerial = space.serial;
        }
    }
    spaceUse = stamp;
    if (state.spaceUses.size() > 64) {
        const auto oldest = std::min_element(state.spaceUses.begin(), state.spaceUses.end(), [](const auto& left, const auto& right) { return left.second < right.second; });
        for (auto& [base, entry] : state.imports) {
            if (entry.spaceSerial != oldest->first) continue;
            entry.lastUse = std::max(entry.lastUse, oldest->second);
            entry.spaceSerial = 0;
        }
        state.spaceUses.erase(oldest);
    }
}

}

bool GuestBufferMemory::AcquireRegisteredCached() {
    Require(!uploaded && regions.empty() && lease.empty() && space == nullptr, "guest allocation lease must precede resource registration");
    if (!addressSpaceCacheEnabled()) return false;
    ensurePinWaiter();
    static const bool sortedLookup = std::getenv("APS5_NO_SORTED_SNAPSHOT_LOOKUP") == nullptr;
    auto& spaces = Spaces();
    const auto generation = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
    auto current = spaces.current.load();
    if (current == nullptr || !current->writableMirrors.empty() || !current->heapMirrors.empty() || !current->sparseMirrors.empty()) return false;
    {
        auto& state = Imports();
        std::lock_guard lock(state.mutex);
        if (current->device != context.device || current->generation != generation || current->importsEpoch != state.epoch) return false;
        wakeTrappedBuilds(state);
        wakeStoredBuilds(state);
        if (state.growthDue || (state.growthFloor != std::numeric_limits<std::uint64_t>::max() && retiredPinnedReleased.load(std::memory_order_acquire))) return false;
        if (state.heapOwedBytes != 0 && !state.heapOwedFired && pinnedTotal(state) + state.heapOwedBytes <= effectiveBudget(context, state)) return false;
        importFloor = state.useCounter + 1;
        stampSpaceUse(state, *current);
    }
    spaces.hits.fetch_add(1, std::memory_order_relaxed);
    ensureRetention();
    space = std::move(current);
    for (const auto& range : space->copied) addCopiedRange(range);
    regionsSorted = sortedLookup;
    offLockSpace = true;
    return true;
}

void GuestBufferMemory::AcquireRegistered() {
    struct BuildingScope {
        explicit BuildingScope(GuestBufferMemory* self) {
            buildingBufferMemory = self;
            self->mirrorPublishes.clear();
            publishing = &self->mirrorPublishes;
        }
        ~BuildingScope() {
            buildingBufferMemory = nullptr;
            buildingBlocks = nullptr;
            publishing = nullptr;
        }
    };
    const BuildingScope buildingScope(this);
    Require(!uploaded && regions.empty() && lease.empty() && space == nullptr, "guest allocation lease must precede resource registration");
    ensurePinWaiter();
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    auto& timing = ThreadAddressTiming();
    const auto lap = [&](double& into, std::chrono::steady_clock::time_point& from) {
        if (!profile) return;
        const auto now = std::chrono::steady_clock::now();
        into += std::chrono::duration<double, std::micro>(now - from).count();
        from = now;
    };
    auto at = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    const bool importable = context.hostImportAlignment != 0;
    // APS5_NO_SORTED_SNAPSHOT_LOOKUP=1: AddSnapshot scans the regions as before instead of searching.
    static const bool sortedLookup = std::getenv("APS5_NO_SORTED_SNAPSHOT_LOOKUP") == nullptr;
    std::vector<RefreshBlock> blocks;
    buildingBlocks = &blocks;
    std::vector<ImageMirror*> heaps;
    bool mirrored = false;
    bool served = false;
    auto& spaces = Spaces();
    // Read before the lease below is acquired: a mutation ending in between leaves the space
    // stale by its generation, never newer than it (see AddressSpace).
    const auto generation = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
    if (addressSpaceCacheEnabled()) {
        auto current = spaces.current.load();
        const auto published = current;
        bool hit = false;
        static const bool patchSpaces = std::getenv("APS5_NO_SPACE_PATCH") == nullptr;
        const auto patchedSpace = [&](HostImports& state, std::shared_ptr<const AddressSpace> old) -> std::shared_ptr<const AddressSpace> {
            if (!patchSpaces) return nullptr;
            if (heapMirrorRetry.load(std::memory_order_relaxed) && !old->heapMirrors.empty()) return nullptr;
            if (importable) refreshImports(context, state, old->lease);
            if (old->generation != GuestAllocations::GuestAllocationsGeneration_nid_postfix()) return nullptr;
            auto built = std::make_shared<AddressSpace>();
            built->base = old->base;
            for (auto& region : built->base) {
                if (region.direct == nullptr) continue;
                const auto* entry = peekImport(state, region.begin, region.end);
                if (entry == nullptr) return nullptr;
                region.direct = entry;
            }
            built->generation = old->generation;
            built->importsEpoch = state.epoch;
            built->device = old->device;
            built->serial = spaces.serials.fetch_add(1, std::memory_order_relaxed) + 1;
            built->lease = old->lease;
            built->copied = old->copied;
            built->directReads = old->directReads;
            built->ranges.reserve(built->base.size());
            for (const auto& region : built->base) built->ranges.push_back(addressRange(region));
            planSpaceMirrors(*built);
            const auto imported = [&](ImageMirror* mirror) { return importsNow(context, state, old->lease, mirror->base); };
            if (std::any_of(built->heapMirrors.begin(), built->heapMirrors.end(), imported) || std::any_of(built->sparseMirrors.begin(), built->sparseMirrors.end(), imported)) return nullptr;
            for (std::size_t index = 0; index < built->heapRuns.size() && index < old->heapRuns.size(); ++index) built->verified[index].store(old->verified[index].load(std::memory_order_relaxed), std::memory_order_relaxed);
            return built;
        };
        {
            auto& state = Imports();
            std::lock_guard lock(state.mutex);
            const bool retry = heapMirrorRetry.load(std::memory_order_relaxed);
            if (retry) ++state.heapBuilds;
            if (state.heapOwedBytes != 0 && (!retry || state.heapBuilds - state.heapOwedAt >= HeapRetryBuilds || peekImport(state, state.heapOwedBase, state.heapOwedBase + state.heapOwedBytes) != nullptr)) state.heapOwedBytes = 0;
            wakeTrappedBuilds(state);
            wakeStoredBuilds(state);
            const auto keeps = [&](ImageMirror* mirror) { return heapMirrorWatched(*mirror) || !importsNow(context, state, current->lease, mirror->base); };
            if (current == nullptr) (spaces.droppedByWaiter.exchange(false, std::memory_order_relaxed) ? spaces.rebuiltWaiterDrop : spaces.rebuiltFirst).fetch_add(1, std::memory_order_relaxed);
            else if (current->device != context.device) spaces.rebuiltDevice.fetch_add(1, std::memory_order_relaxed);
            else if (current->generation != generation) spaces.rebuiltGeneration.fetch_add(1, std::memory_order_relaxed);
            else if (current->importsEpoch != state.epoch && (current = patchedSpace(state, std::move(current))) == nullptr) spaces.rebuiltEpoch.fetch_add(1, std::memory_order_relaxed);
            else if (state.growthDue || releaseMadeRoom(context, state, current->lease)) {
                spaces.rebuiltGrowth.fetch_add(1, std::memory_order_relaxed);
                if (!state.growthDue) spaces.rebuiltGrowthRelease.fetch_add(1, std::memory_order_relaxed);
            }
            else if (state.heapOwedBytes != 0 && !state.heapOwedFired && pinnedTotal(state) + state.heapOwedBytes <= effectiveBudget(context, state)) {
                state.heapOwedFired = true;
                spaces.rebuiltGrowth.fetch_add(1, std::memory_order_relaxed);
            } else hit = std::all_of(current->heapMirrors.begin(), current->heapMirrors.end(), keeps) && std::all_of(current->sparseMirrors.begin(), current->sparseMirrors.end(), keeps);
            if (hit && retry && state.heapOwedBytes == 0 && state.heapBuilds - state.heapTriedAt >= HeapRetryBuilds) {
                state.heapTriedAt = state.heapBuilds;
                for (auto* mirror : current->heapMirrors) {
                    const auto refills = mirror->refills.load(std::memory_order_relaxed);
                    const bool hot = refills - mirror->refillsTried >= HeapRetryBuilds / 2;
                    mirror->refillsTried = refills;
                    if (!hot) continue;
                    spaces.heapRetries.fetch_add(1, std::memory_order_relaxed);
                    state.heapRetrying = true;
                    const bool imported = importsNow(context, state, current->lease, mirror->base);
                    state.heapRetrying = false;
                    if (imported) {
                        spaces.heapRetryImports.fetch_add(1, std::memory_order_relaxed);
                        hit = false;
                    } else if (state.heapOwedBytes != 0) spaces.heapRetryOwed.fetch_add(1, std::memory_order_relaxed);
                    if (!hit || state.heapOwedBytes != 0) break;
                }
                if (hit && current->importsEpoch != state.epoch) hit = false;
                if (!hit) spaces.rebuiltEpoch.fetch_add(1, std::memory_order_relaxed);
            }
            if (hit && current != published) {
                spaces.patchedEpoch.fetch_add(1, std::memory_order_relaxed);
                auto expected = published;
                spaces.current.compare_exchange_strong(expected, current);
            }
            importFloor = state.useCounter + 1;
            if (hit) {
                stampSpaceUse(state, *current);
            }
        }
        if (hit) {
            for (auto* mirror : current->sparseMirrors) {
                if (refreshSparseMirror(*mirror, blocks)) continue;
                hit = false;
                blocks.clear();
                spaces.current.compare_exchange_strong(current, std::shared_ptr<const AddressSpace>{});
                break;
            }
        }
        if (hit) {
            spaces.hits.fetch_add(1, std::memory_order_relaxed);
            ensureRetention();
            space = std::move(current);
            lap(timing.leaseUs, at);
            for (const auto& range : space->copied) addCopiedRange(range);
            regionsSorted = sortedLookup;
            lap(timing.importsUs, at);
            // Writable mirrors are compared with guest memory per build, as acquireMirror does for
            // an existing mirror. The preparation may wait for recorded work, whose completions can
            // retire an import the space's regions point at: UploadFinish re-checks the epoch
            // before any of them is dereferenced.
            served = true;
            mirrored = space->mirrored;
            for (const auto index : space->writableMirrors) {
                const auto& region = space->base[index];
                if (prepareRefresh(*region.mirror, region.begin, region.end - region.begin)) appendBlocks(blocks, *region.mirror, region.begin, region.end - region.begin);
            }
            lap(timing.mirrorsUs, at);
        }
    }
    if (space == nullptr) {
        // Pending GPU results in these ranges are stored when Upload prepares each region.
        lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        lap(timing.leaseUs, at);
        std::vector<KeptRegion> kept;
        {
            auto& state = Imports();
            std::lock_guard lock(state.mutex);
            if (importable) refreshImports(context, state, lease);
            if (importFloor == 0) importFloor = state.useCounter + 1;
            state.buildFloor = importFloor;
            if (importable) promoteGrowth(context, state, lease);
            // Taken before the pass: the imports it takes are the registry's ones (just reconciled, so
            // none is retired by a make below), and a mirror's preparation may sync the recorder, whose
            // completions can retire an import already taken; that moves the epoch, and Upload then
            // re-checks every pointer instead of trusting it.
            importsEpoch = state.epoch;
            static const bool updatesSpaces = std::getenv("APS5_NO_SPACE_UPDATE") == nullptr;
            if (updatesSpaces && importable && addressSpaceCacheEnabled()) {
                if (const auto outline = spaces.outline.load(); outline != nullptr) kept = keptRegions(context, state, *outline);
            }
        }
        lap(timing.importsUs, at);
        // One pass in the registry's (ascending) order, so the regions come out sorted for AddSnapshot.
        // The import lock is taken per range: a mirror's preparation may wait for recorded work, which
        // must not happen under it.
        regions.reserve(kept.empty() ? lease.size() : kept.size() + 64);
        static const std::uint64_t copyLimit = [] {
            const char* value = std::getenv("APS5_ADDRESS_COPY_MAX_MIB");
            return (value ? std::strtoull(value, nullptr, 10) : 64ull) << 20u;
        }();
        const auto copyOverride = addressCopyLimitOverride.load(std::memory_order_relaxed);
        const auto cap = copyOverride != 0 ? copyOverride : copyLimit;
        std::vector<AddressCopy> copies;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> imported;
        const HostImport* covering = nullptr;
        std::uint64_t coveredBegin = 0;
        std::uint64_t coveredEnd = 0;
        std::uint64_t copiedBytes = 0;
        static const bool verifyUpdates = std::getenv("APS5_VERIFY_SPACE_UPDATE") != nullptr;
        std::size_t nextKept = 0;
        std::uint64_t keptRanges = 0;
        std::uint64_t passedRanges = 0;
        std::uint64_t keptEnd = 0;
        for (const auto& range : lease) {
            if (!range->HostReadable() || !range->gpu) continue;
            ++passedRanges;
            if (range->address < keptEnd) {
                ++keptRanges;
                if (verifyUpdates) verifyKeptRange(context, *range, lease, regions.back().begin, regions.back().end, regions.back().writable, regions.back().direct);
                continue;
            }
            while (nextKept < kept.size() && kept[nextKept].begin < range->address) ++nextKept;
            if (nextKept < kept.size() && kept[nextKept].begin == range->address && range->bytes <= kept[nextKept].end - range->address) {
                const auto& held = kept[nextKept++];
                ++keptRanges;
                if (verifyUpdates) verifyKeptRange(context, *range, lease, held.begin, held.end, held.writable, held.entry);
                auto& region = regions.emplace_back(Region{held.begin, held.end, held.writable, {}, nullptr});
                region.hostBacked = true;
                region.direct = held.entry;
                imported.emplace_back(held.begin, held.end);
                covering = held.entry;
                coveredBegin = held.entry->base;
                coveredEnd = held.entry->base + held.entry->bytes;
                keptEnd = held.end;
                continue;
            }
            validate(range->address, range->bytes);
            Region region{range->address, range->address + range->bytes, range->HostWritable(), {}, nullptr};
            const HostImport* entry = nullptr;
            bool overBudget = false;
            std::vector<ImportPiece> pieces;
            const auto limit = importMaxBytes.load(std::memory_order_relaxed);
            if (importable && covering != nullptr && range->address >= coveredBegin && range->address + range->bytes <= coveredEnd) {
                entry = covering;
            } else if (importable) {
                auto& state = Imports();
                std::lock_guard lock(state.mutex);
                pieces = steadyImportPieces(context, state, range, lease);
            }
            const bool unresolved = importable && entry == nullptr && pieces.empty();
            if (unresolved && limit != 0 && range->bytes > limit) {
                auto& state = Imports();
                std::lock_guard lock(state.mutex);
                pieces = importPieces(context, state, *range, lease);
            } else if (unresolved) {
                auto& state = Imports();
                std::lock_guard lock(state.mutex);
                const auto refusals = state.budgetRefusals;
                entry = importAllocation(context, state, range->address, lease, ImportRequester::Build, 0, false);
                overBudget = state.budgetRefusals != refusals;
                covering = entry;
                if (entry != nullptr) {
                    coveredBegin = entry->base;
                    coveredEnd = entry->base + entry->bytes;
                }
#ifdef _WIN32
                if (entry == nullptr && !overBudget) pieces = mixedImportPieces(context, state, range, lease);
#endif
            }
            if (importable && mirrorsEnabled() && entry == nullptr && pieces.empty()) {
                auto& state = Imports();
                std::lock_guard lock(state.mutex);
                pieces = budgetedImportPieces(context, state, *range, lease);
            }
            lap(timing.importsUs, at);
            if (!pieces.empty()) {
                const auto firstImported = imported.size();
                for (const auto& piece : pieces) if (piece.entry != nullptr) imported.emplace_back(piece.begin, piece.end);
                releaseImportedMirrors(context, std::span(imported).subspan(firstImported));
                for (const auto& piece : pieces) {
                    Region part{piece.begin, piece.end, range->HostWritable(), {}, nullptr};
                    if (piece.entry != nullptr) {
                        part.hostBacked = true;
                        part.direct = piece.entry;
                    } else {
                        part.mirror = acquireMirror(context, range, blocks, true, piece.begin, piece.end - piece.begin);
                        lap(timing.mirrorsUs, at);
                        Require(part.mirror != nullptr, "a partial heap import has no mirror for its remaining bytes");
                        mirrored = true;
                        if (part.mirror->sparse) {
                            part.sparse = true;
                            part.backed = part.mirror->committed;
                        }
                    }
                    regions.push_back(std::move(part));
                }
                continue;
            }
            if (entry != nullptr) {
                region.hostBacked = true;
                // Reused by Upload while no import was dropped since (see importsEpoch).
                region.direct = entry;
                regions.push_back(std::move(region));
                imported.emplace_back(range->address, range->address + range->bytes);
                continue;
            }
            if (mirrorsEnabled() && !WasEvicted(range->address)) {
                region.mirror = acquireMirror(context, range, blocks, range->releasable);
                lap(timing.mirrorsUs, at);
                if (region.mirror != nullptr) {
                    mirrored = true;
                    if (region.mirror->sparse) {
                        region.sparse = true;
                        region.backed = region.mirror->committed;
                    }
                    regions.push_back(std::move(region));
                    continue;
                }
            }
            addCopiedRange({range->address, range->address + range->bytes, range->HostWritable()});
            const auto& copied = regions.back();
            std::uint64_t committed = copied.end - copied.begin;
            if (copied.sparse) {
                committed = 0;
                for (const auto& [first, last] : copied.backed) committed += last - first;
            }
            if (overBudget && copiedBytes + committed > cap) {
                auto& state = Imports();
                std::lock_guard lock(state.mutex);
                bool usedLastResort = false;
                {
                    const MirrorsYield yield(state, state.buildFloor);
                    entry = importAllocation(context, state, range->address, lease, ImportRequester::Build, 0, true);
                }
                if (entry == nullptr) {
                    const LastResort resort(state);
                    entry = importAllocation(context, state, range->address, lease, ImportRequester::Build, 0, true);
                    if (entry != nullptr) {
                        usedLastResort = true;
                        lastResortImports.fetch_add(1, std::memory_order_relaxed);
                        static auto lastResortReport = std::chrono::steady_clock::now() - std::chrono::seconds(60);
                        if (std::chrono::steady_clock::now() - lastResortReport > std::chrono::seconds(10)) {
                            lastResortReport = std::chrono::steady_clock::now();
                            std::fprintf(stderr, "[gpu] host import budget: 0x%llx+0x%llx imported by evicting imports the current or the previous frame used, as no older import could make room and copying it would pass APS5_ADDRESS_COPY_MAX_MIB (%llu so far)\n", static_cast<unsigned long long>(range->address), static_cast<unsigned long long>(range->bytes), static_cast<unsigned long long>(lastResortImports.load(std::memory_order_relaxed)));
                        }
                    }
                }
                if (entry != nullptr) {
                    covering = entry;
                    coveredBegin = entry->base;
                    coveredEnd = entry->base + entry->bytes;
                }
                static auto lastReport = std::chrono::steady_clock::now() - std::chrono::seconds(60);
                if (entry != nullptr && !usedLastResort && std::chrono::steady_clock::now() - lastReport > std::chrono::seconds(10)) {
                    lastReport = std::chrono::steady_clock::now();
                    std::fprintf(stderr, "[gpu] host import budget: 0x%llx+0x%llx imported by evicting idle imports, as copying it would pass APS5_ADDRESS_COPY_MAX_MIB\n", static_cast<unsigned long long>(range->address), static_cast<unsigned long long>(range->bytes));
                }
            }
            if (entry != nullptr) {
                regions.pop_back();
                region.hostBacked = true;
                region.direct = entry;
                regions.push_back(std::move(region));
                imported.emplace_back(range->address, range->address + range->bytes);
                continue;
            }
            copiedBytes += committed;
            const char* reason = !mirrorsEnabled() ? "mirrors disabled by APS5_NO_LEASE_MIRROR" : copied.sparse ? "unreadable pages" : !range->releasable ? "image mirror refused" : nullptr;
            copies.push_back({copied.begin, copied.end, committed, reason, reason == nullptr, overBudget});
        }
        if (!kept.empty()) {
            spaces.updated.fetch_add(1, std::memory_order_relaxed);
            spaces.updateKeptRanges.fetch_add(keptRanges, std::memory_order_relaxed);
            spaces.updateRanges.fetch_add(passedRanges, std::memory_order_relaxed);
        }
        releaseImportedMirrors(context, imported);
        for (const auto& region : regions) {
            if (region.mirror != nullptr && region.mirror->heap && !region.mirror->sparse) heaps.push_back(region.mirror.get());
        }
        regionsSorted = sortedLookup;
        if (!copies.empty()) {
            std::uint64_t copied = 0;
            for (const auto& copy : copies) copied += copy.committed;
            AddressCopyCounters::ThisThread().Count(copied);
        }
        if (const auto overflow = AddressCopyOverflow(std::move(copies), cap); !overflow.empty()) {
            const auto overflows = addressCopyOverflows.fetch_add(1, std::memory_order_relaxed) + 1;
            static std::atomic<std::chrono::steady_clock::rep> nextOverflowReport{0};
            const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
            if (auto due = nextOverflowReport.load(std::memory_order_relaxed); now >= due && nextOverflowReport.compare_exchange_strong(due, now + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::seconds(10)).count(), std::memory_order_relaxed)) {
                std::fprintf(stderr, "[gpu] %s; copied anyway, which is slow (%llu builds past the cap so far)\n", overflow.c_str(), static_cast<unsigned long long>(overflows));
            }
        }
        lap(timing.importsUs, at);
        if (addressSpaceCacheEnabled()) {
            // Published only while the imports the regions point at stand: the table entries below
            // read them, and a retire during the pass (a mirror preparation's sync) has already
            // moved the epoch, in which case this build keeps the per-build form and Upload
            // re-resolves every pointer as before.
            std::vector<ShaderRecompiler::BdaAbi::Range> ranges;
            bool publish = true;
            {
                auto& state = Imports();
                std::lock_guard lock(state.mutex);
                if (state.epoch != importsEpoch) {
                    publish = false;
                    spaces.unpublished.fetch_add(1, std::memory_order_relaxed);
                } else {
                    std::size_t kept = 0;
                    for (std::size_t index = 0; index < regions.size(); ++index) {
                        auto& region = regions[index];
                        if (kept != 0) {
                            auto& previous = regions[kept - 1];
                            if (region.direct != nullptr && previous.direct == region.direct && previous.end == region.begin && previous.writable == region.writable && region.mirror == nullptr && previous.mirror == nullptr && !region.sparse && !previous.sparse && region.end <= region.direct->base + region.direct->bytes) {
                                previous.end = region.end;
                                continue;
                            }
                        }
                        if (kept != index) regions[kept] = std::move(region);
                        ++kept;
                    }
                    regions.erase(regions.begin() + static_cast<std::ptrdiff_t>(kept), regions.end());
                    for (const auto& region : regions) {
                        if (region.direct != nullptr || region.mirror != nullptr) ranges.push_back(addressRange(region));
                    }
                }
            }
            if (publish) {
                auto built = std::make_shared<AddressSpace>();
                built->generation = generation;
                built->importsEpoch = importsEpoch;
                built->device = context.device;
                built->serial = spaces.serials.fetch_add(1, std::memory_order_relaxed) + 1;
                built->lease = std::move(lease);
                built->ranges = std::move(ranges);
                std::vector<Region> extras;
                for (auto& region : regions) {
                    if (region.direct != nullptr || region.mirror != nullptr) {
                        built->base.push_back(std::move(region));
                    } else {
                        built->copied.push_back({region.begin, region.end, region.writable});
                        extras.push_back(std::move(region));
                    }
                }
                regions = std::move(extras);
                lease.clear();
                planSpaceMirrors(*built);
                {
                    auto reads = std::make_shared<Recorder::ReadList>();
                    for (const auto& region : built->base) {
                        if (region.direct != nullptr) reads->emplace_back(region.begin, region.end);
                    }
                    if (Recorder::ValidReadList(*reads)) built->directReads = std::move(reads);
                }
                {
                    auto outline = std::make_shared<SpaceOutline>();
                    outline->generation = built->generation;
                    outline->device = built->device;
                    outline->window = importWindow.load(std::memory_order_relaxed);
                    outline->direct.reserve(built->base.size());
                    for (const auto& region : built->base) {
                        if (region.direct != nullptr) outline->direct.push_back({region.begin, region.end, region.writable});
                    }
                    spaces.outline.store(std::move(outline));
                }
                ensureRetention();
                space = std::move(built);
                spaces.droppedByWaiter.store(false, std::memory_order_relaxed);
                if (evictedRanges.empty()) spaces.current.store(space);
            }
        }
    }
    std::vector<std::pair<std::size_t, std::uint64_t>> checked;
    if (served) checked = refreshHeapRuns(*space, blocks);
    else refreshHeapMirrors(heaps, blocks);
    lap(timing.mirrorsUs, at);
    const auto copiedBefore = Mirrors().blocksCopied;
    compareBlocks(blocks);
    for (const auto& [run, collected] : checked) space->verified[run].store(collected, std::memory_order_relaxed);
    lap(timing.compareUs, at);
    if (profile) {
        timing.blocksCompared += blocks.size();
        timing.blocksCopied += Mirrors().blocksCopied - copiedBefore;
    }
    if (mirrorsEnabled()) {
        if (mirrored) ++Mirrors().builds;
        sweepMirrors();
        reportMirrors();
    }
}

void GuestBufferMemory::validate(std::uint64_t address, std::size_t bytes) const {
    Require(!uploaded, "guest memory ownership is frozen for GPU execution");
    Require(address != 0 && bytes != 0, "empty guest memory range");
    Require(bytes <= std::numeric_limits<std::uint64_t>::max() - address, "guest memory range overflow");
}

void GuestBufferMemory::addCopiedRange(const CopiedRange& range) {
    validate(range.begin, range.end - range.begin);
    Region region{range.begin, range.end, range.writable, {}, nullptr};
    // Read-only ranges are read from live guest memory at Upload: the lease pins them and the guest
    // cannot write them, so that equals a snapshot taken now without the extra copy. Reserved heaps
    // are registered whole while the guest commits pages on demand: committed pages only.
    region.hostBacked = !range.writable;
    auto committed = GuestMemory::DescribeCommitted(range.begin, range.end - range.begin);
    if (!committed.whole) {
        region.sparse = true;
        region.backed = std::move(committed.ranges);
    }
    regions.push_back(std::move(region));
}

GuestBufferMemory::BaseOverlap GuestBufferMemory::baseOverlap(std::uint64_t begin, std::uint64_t end, const Region** owner) const {
    if (space == nullptr || space->base.empty()) return BaseOverlap::None;
    const auto& base = space->base;
    const auto found = std::upper_bound(base.begin(), base.end(), begin, [](std::uint64_t value, const Region& region) { return value < region.begin; });
    if (found != base.begin()) {
        const auto& previous = *std::prev(found);
        if (begin < previous.end) {
            if (end > previous.end) return BaseOverlap::Partial;
            if (owner != nullptr) *owner = &previous;
            return BaseOverlap::Inside;
        }
    }
    return found != base.end() && found->begin < end ? BaseOverlap::Partial : BaseOverlap::None;
}

void GuestBufferMemory::dissolveSpace(bool resolve) {
    Require(space != nullptr, "no address space to dissolve");
    std::vector<Region> merged;
    merged.reserve(space->base.size() + regions.size());
    if (prepared) {
        std::merge(space->base.begin(), space->base.end(), std::make_move_iterator(regions.begin()), std::make_move_iterator(regions.end()), std::back_inserter(merged), [](const Region& left, const Region& right) { return left.begin < right.begin; });
        std::uint64_t reached = 0;
        for (const auto& region : merged) {
            regionsOverlap = regionsOverlap || region.begin < reached;
            reached = std::max(reached, region.end);
        }
    } else {
        merged.assign(space->base.begin(), space->base.end());
        merged.insert(merged.end(), std::make_move_iterator(regions.begin()), std::make_move_iterator(regions.end()));
        regionsSorted = false;
    }
    if (resolve) {
        for (auto& region : merged) {
            if (region.direct == nullptr) continue;
            region.pending = true;
            region.writable = region.writable || WritesOverlap(region.begin, static_cast<std::size_t>(region.end - region.begin));
        }
    }
    lease = space->lease;
    importsEpoch = space->importsEpoch;
    regions = std::move(merged);
    space.reset();
}

const GuestBufferMemory::Region* GuestBufferMemory::owner(std::uint64_t address, std::uint64_t end) const {
    const auto candidate = [address, end](const std::vector<Region>& list, bool overlapping) -> const Region* {
        const auto found = std::upper_bound(list.begin(), list.end(), address, [](std::uint64_t value, const Region& region) { return value < region.begin; });
        if (found == list.begin()) return nullptr;
        if (overlapping) {
            const Region* fallback = nullptr;
            for (auto it = found; it != list.begin();) {
                --it;
                if (end <= it->end) {
                    if (it->overlay) return &*it;
                    if (fallback == nullptr) fallback = &*it;
                }
            }
            if (fallback != nullptr) return fallback;
        }
        return &*std::prev(found);
    };
    const auto* own = candidate(regions, regionsOverlap);
    const auto* shared = space != nullptr ? candidate(space->base, false) : nullptr;
    const auto holds = [end](const Region* region) { return region != nullptr && end <= region->end; };
    if (holds(own) != holds(shared)) return holds(own) ? own : shared;
    if (holds(own) && own->overlay) return own;
    if (own == nullptr || (shared != nullptr && shared->begin > own->begin)) return shared;
    return own;
}

namespace {

bool bdaStagingEnabled() {
    static const bool disabled = ProfileOr("APS5_NO_BDA_STAGING", std::getenv("APS5_NO_BDA_STAGING")) != nullptr;
    return !disabled;
}

template<typename Regions>
bool mirrorOverlaps(const Regions& base, std::uint64_t begin, std::uint64_t end) {
    auto found = std::upper_bound(base.begin(), base.end(), begin, [](std::uint64_t value, const auto& region) { return value < region.begin; });
    if (found != base.begin()) --found;
    for (; found != base.end() && found->begin < end; ++found) {
        if (found->end > begin && found->mirror != nullptr) return true;
    }
    return false;
}

bool mergedImportExceedsBudget(const Context& context, std::uint64_t mergedBytes) {
    if (context.hostImportAlignment == 0) return false;
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    const auto budget = effectiveBudget(context, state);
    if (budget == 0) return false;
    const auto pinned = pinnedTotal(state);
    const auto remaining = budget > pinned ? budget - pinned : 0;
    return mergedBytes > remaining;
}

template<typename Regions>
bool partialBaseOverlayable(const Context& context, const Regions& base, std::uint64_t begin, std::uint64_t end) {
    auto found = std::upper_bound(base.begin(), base.end(), begin, [](std::uint64_t value, const auto& region) { return value < region.begin; });
    if (found == base.begin()) return false;
    --found;
    if (found->end <= begin) return false;
    const auto mergedBegin = found->begin;
    auto mergedEnd = found->end;
    std::uint64_t covered = begin;
    for (; found != base.end() && covered < end; ++found) {
        if (found->begin > covered || found->direct == nullptr || found->mirror != nullptr || found->sparse) return false;
        covered = std::max(covered, found->end);
        mergedEnd = std::max(mergedEnd, found->end);
    }
    return covered >= end && mergedImportExceedsBudget(context, mergedEnd - mergedBegin);
}

}

void GuestBufferMemory::addDescriptorRegion(std::uint64_t address, std::size_t bytes, bool atomic, bool swept, bool readOnly) {
    validate(address, bytes);
    const auto begin = address & ~std::uint64_t{3};
    const auto end = (address + bytes + 3) & ~std::uint64_t{3};
    const Region* inside = nullptr;
    bool overlay = false;
    bool partialOverlay = false;
    switch (baseOverlap(begin, end, &inside)) {
        case BaseOverlap::Inside:
            if (!servesView(*inside, begin)) {
                dissolveSpace(false);
                break;
            }
            if (overlayCandidate(*inside, readOnly) && GuestMemory::DescribeCommitted(begin, static_cast<std::size_t>(end - begin)).whole) {
                overlay = true;
                break;
            }
            if (bdaStagingEnabled() && stagingAllowed) servedInsideBase.emplace_back(begin, end);
            return;
        case BaseOverlap::Partial:
            if (readOnly && !mirrorOverlaps(space->base, begin, end) && !WritesOverlap(begin, static_cast<std::size_t>(end - begin))) {
                readsOverBase.emplace_back(begin, end);
                break;
            }
            if (overlayStagingAvailable(readOnly) && partialBaseOverlayable(context, space->base, begin, end) && GuestMemory::DescribeCommitted(begin, static_cast<std::size_t>(end - begin)).whole) {
                overlay = true;
                partialOverlay = true;
                break;
            }
            Spaces().dissolvedOverlap.fetch_add(1, std::memory_order_relaxed);
            dissolveSpace(false);
            break;
        case BaseOverlap::None:
            break;
    }
    // `writable` here means the bytes come from live guest memory (not a snapshot), whether or not
    // the shader stores to them; what is written back is decided by Writes() alone.
    Region region{begin, end, true, {}, nullptr};
    region.atomic = atomic;
    region.swept = swept;
    region.lastView = begin;
    region.overlay = overlay;
    region.partialOverlay = partialOverlay;
    auto committed = GuestMemory::DescribeCommitted(begin, static_cast<std::size_t>(end - begin));
    if (!committed.whole) {
        // A GPU heap bound whole while the guest commits its pages on demand, or a descriptor left
        region.sparse = true;
        region.sparseHeap = true;
        region.backed = std::move(committed.ranges);
    }
    regions.push_back(std::move(region));
    regionsSorted = false;
}

bool GuestBufferMemory::servesView(const Region& region, std::uint64_t view) {
    return region.mirror == nullptr || view + 4 <= region.mirror->base + region.mirror->bytes;
}

bool GuestBufferMemory::sparseHeapCandidate(const Region& region) {
    return region.sparseHeap && region.sparse && region.mirror == nullptr && region.direct == nullptr && (region.hostBacked || region.writable) && mirrorsEnabled() && sparseMirrorsEnabled();
}

ImportRun wholeReleasableRun(const GuestAllocations::Lease& lease, std::uint64_t begin, std::uint64_t end) {
    auto first = leasedIndexContaining(lease, begin);
    if (first == lease.size()) return {};
    auto low = lease[first]->allocationAddress;
    auto high = low + lease[first]->allocationBytes;
    const auto continues = [&](const GuestAllocations::Range& before, const GuestAllocations::Range& after) {
        if (continuesRun(before, after)) return true;
        if (!sameAccess(before, after)) return false;
        for (const auto* range : {&before, &after}) {
            const auto from = range->allocationAddress;
            const auto to = from + range->allocationBytes;
            if (from <= low && high <= to) {
                low = from;
                high = to;
            }
        }
        return low <= before.address && after.address + after.bytes <= high;
    };
    auto last = first;
    while (lease[last]->address + lease[last]->bytes < end) {
        if (last + 1 == lease.size() || !continues(*lease[last], *lease[last + 1])) return {};
        ++last;
    }
    if (first == last) return {};
    while (first > 0 && lease[first - 1]->releasable && continues(*lease[first - 1], *lease[first])) --first;
    while (last + 1 < lease.size() && lease[last + 1]->releasable && continues(*lease[last], *lease[last + 1])) ++last;
    ImportRun run;
    run.base = lease[first]->address;
    run.bytes = lease[last]->address + lease[last]->bytes - run.base;
    run.ranges.assign(lease.begin() + static_cast<std::ptrdiff_t>(first), lease.begin() + static_cast<std::ptrdiff_t>(last) + 1);
    return run;
}

std::shared_ptr<const GuestAllocations::Range> joinedHeapRange(const GuestAllocations::Lease& lease, std::uint64_t begin, std::uint64_t end, Pieces& spans) {
    const auto run = wholeReleasableRun(lease, begin, end);
    if (run.ranges.size() < 2 || std::any_of(run.ranges.begin(), run.ranges.end(), [](const auto& range) { return !range->releasable; })) return nullptr;
    for (const auto& range : run.ranges) {
        if (!spans.empty() && spans.back().second == range->address) spans.back().second += range->bytes;
        else spans.emplace_back(range->address, range->address + range->bytes);
    }
    if (spans.size() == 1) spans.clear();
    releaseExpiredJoinedHeaps();
    std::vector<std::shared_ptr<const GuestAllocations::Range>> superseded;
    std::shared_ptr<const GuestAllocations::Range> owner;
    {
        auto& joined = JoinedHeaps();
        std::lock_guard lock(joined.mutex);
        auto& entry = joined.entries[run.base];
        bool same = entry.range != nullptr && entry.members.size() == run.ranges.size();
        for (std::size_t index = 0; same && index < run.ranges.size(); ++index) same = sameRange(entry.members[index], run.ranges[index]);
        if (!same) {
            const auto& first = *run.ranges.front();
            entry.members.assign(run.ranges.begin(), run.ranges.end());
            entry.range = std::make_shared<const GuestAllocations::Range>(GuestAllocations::Range{run.base, static_cast<std::size_t>(run.bytes), first.readable, first.writable, first.allocationAddress, first.allocationBytes, true, first.gpu, first.backingSerial, first.gpuWritable});
            for (auto it = joined.entries.begin(); it != joined.entries.end();) {
                const auto& other = it->second.range;
                if (it->first == run.base || other == nullptr || other->address >= run.base + run.bytes || other->address + other->bytes <= run.base) {
                    ++it;
                    continue;
                }
                superseded.push_back(std::move(it->second.range));
                it = joined.entries.erase(it);
            }
        }
        owner = entry.range;
    }
    if (!superseded.empty()) {
        auto& state = Mirrors();
        std::lock_guard lock(state.mutex);
        ++state.version;
    }
    return owner;
}

bool GuestBufferMemory::bindSparseMirror(Region& region, const GuestAllocations::Lease& lease) {
    const auto backedEnd = region.backed.empty() ? region.begin : region.backed.back().second;
    const auto neededEnd = std::min(region.end, std::max(backedEnd, std::max(region.lastView, region.begin) + 4u));
    std::shared_ptr<const GuestAllocations::Range> owner;
    bool joined = false;
    Pieces spans;
    if (const auto* range = containingRange(lease, region.begin, neededEnd); range != nullptr) {
        if (!range->releasable) return false;
        owner = leasedRangeOwner(lease, range->address);
    } else {
        joined = true;
        owner = joinedHeapRange(lease, region.begin, neededEnd, spans);
        if (owner == nullptr) return false;
    }
    std::vector<RefreshBlock> blocks;
    std::shared_ptr<ImageMirror> mirror;
    static const bool traceBig = std::getenv("APS5_TRACE_BIGBUF") != nullptr;
    const auto rebuildsBefore = traceBig && joined ? MirrorCounters().rebuilds : 0;
    const auto began = std::chrono::steady_clock::now();
    try {
        mirror = acquireMirror(context, owner, blocks, true, 0, 0, joined, spans);
    } catch (const std::runtime_error& error) {
        static std::atomic<int> reported{0};
        if (reported.fetch_add(1, std::memory_order_relaxed) < 4) std::fprintf(stderr, "[gpu] %s; copying the sparse heap instead\n", error.what());
        return false;
    }
    if (traceBig && joined) {
        const auto milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
        const bool rebuilt = MirrorCounters().rebuilds != rebuildsBefore;
        if (rebuilt || mirror == nullptr || milliseconds >= 1.0) std::fprintf(stderr, "[bigbuf] joined sparse heap 0x%llx+0x%llx in %zu piece(s): %s in %.1f ms\n", static_cast<unsigned long long>(owner->address), static_cast<unsigned long long>(owner->bytes), spans.empty() ? std::size_t{1} : spans.size(), mirror == nullptr ? "not mirrored" : rebuilt ? "mirror built" : "mirror reused", milliseconds);
    }
    if (mirror != nullptr && mirror->heap && !mirror->sparse) {
        std::vector<ImageMirror*> whole{mirror.get()};
        refreshHeapMirrors(whole, blocks);
    }
    compareBlocks(blocks);
    if (mirror == nullptr || !mirror->heap || region.begin < mirror->base || (region.begin - mirrorStart(*mirror)) % context.limits.minStorageBufferOffsetAlignment != 0) return false;
    region.mirror = std::move(mirror);
    if (!servesView(region, std::max(region.lastView, region.begin))) {
        region.mirror = nullptr;
        return false;
    }
    if (region.mirror->sparse) region.backed = clipPieces(region.mirror->committed, region.begin, region.end);
    else region.backed = clipPieces({{region.mirror->base, region.mirror->base + region.mirror->bytes}}, region.begin, region.end);
    region.snapshot.clear();
    std::lock_guard lock(Mirrors().mutex);
    ++Mirrors().sparseBinds;
    return true;
}

void GuestBufferMemory::AddWritable(std::uint64_t address, std::size_t bytes, bool atomic, bool swept) {
    if (space != nullptr && std::any_of(readsOverBase.begin(), readsOverBase.end(), [&](const auto& range) { return address < range.second && range.first < address + bytes; })) {
        Spaces().dissolvedOverlap.fetch_add(1, std::memory_order_relaxed);
        dissolveSpace(false);
    }
    addDescriptorRegion(address, bytes, atomic, swept, false);
    writes.emplace_back(address, address + bytes);
}

void GuestBufferMemory::AddFillTarget(std::uint64_t address, std::size_t bytes) {
    fillTargets.emplace_back(address, address + bytes);
}

void GuestBufferMemory::AddReadable(std::uint64_t address, std::size_t bytes) {
    // Not in `writes`: no reference copy (copyRegion), no write-back, no pending-write note, no
    // direct-write mark, and UploadPrepare copies it without the device lock. A written descriptor
    // overlapping the range still covers it through its own Writes() entry.
    addDescriptorRegion(address, bytes, false, false, true);
    reads.emplace_back(address, address + bytes);
}

bool GuestBufferMemory::SpaceOnly() const {
    return space != nullptr && lease.empty() && regions.empty() && space->sparseMirrors.empty() && space->copied.empty() && shadowOverlays.empty();
}

bool GuestBufferMemory::SpaceHeld() const {
    GuestMemory::AssertGpuLockHeld("GuestBufferMemory::SpaceHeld");
    return space != nullptr;
}

void GuestBufferMemory::HoldSpaceThrough(std::uint64_t recorder, std::uint64_t serial) {
    GuestMemory::AssertGpuLockHeld("GuestBufferMemory::HoldSpaceThrough");
    if (space == nullptr) return;
    spaceHeldBy = recorder;
    spaceHeldThrough = serial;
}

bool GuestBufferMemory::ReleaseCompletedSpace(std::uint64_t recorder, std::uint64_t completedThrough) {
    GuestMemory::AssertGpuLockHeld("GuestBufferMemory::ReleaseCompletedSpace");
    if (space == nullptr || spaceHeldThrough == 0) return false;
    if (spaceHeldBy == recorder ? spaceHeldThrough > completedThrough : Recorder::Alive(spaceHeldBy)) return false;
    static_cast<void>(ReleaseSpace());
    return true;
}

static std::uint64_t NextHostImportSerial();

namespace {

std::uint64_t importSerialLocked(const HostImport& import) {
    if (import.serial == 0) import.serial = NextHostImportSerial();
    return import.serial;
}

}

void GuestBufferMemory::noteSpaceOwners() {
    spaceOwnersNoted = true;
    spaceOwnersUsable = false;
    spaceOwners.clear();
    if (space == nullptr || !lease.empty() || !regions.empty() || !writes.empty()) return;
    const auto& base = space->base;
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    if (space->importsEpoch != state.epoch) return;
    for (const auto& [begin, end] : reads) {
        const auto found = std::upper_bound(base.begin(), base.end(), begin, [](std::uint64_t value, const Region& region) { return value < region.begin; });
        if (found == base.begin()) return;
        const auto& region = *std::prev(found);
        if (end > region.end) return;
        if (std::any_of(spaceOwners.begin(), spaceOwners.end(), [&](const SpaceOwner& owner) { return owner.begin == region.begin; })) continue;
        if (region.direct == nullptr && region.mirror == nullptr) return;
        spaceOwners.push_back({region.begin, region.end, region.bufferEnd, region.direct != nullptr ? importSerialLocked(*region.direct) : 0, region.mirror, region.buffer, region.writable, region.runCut, region.sparse, region.hostBacked});
    }
    spaceOwnersUsable = true;
}

std::shared_ptr<const void> GuestBufferMemory::ReleaseSpace() {
    GuestMemory::AssertGpuLockHeld("GuestBufferMemory::ReleaseSpace");
    mirrorPublishes.clear();
    if (space == nullptr) return {};
    if (!spaceOwnersNoted) noteSpaceOwners();
    spaceHeldThrough = 0;
    spaceHeldBy = 0;
    releasedSpace = space;
    return std::move(space);
}

void GuestBufferMemory::ensureRetention() {
    if (retention == nullptr) retention = std::make_unique<RetainedAddressSpace>();
}

void GuestBufferMemory::ReleaseRetainedSpaces(std::uint64_t recorder, std::uint64_t completedThrough) {
    GuestMemory::AssertGpuLockHeld("GuestBufferMemory::ReleaseRetainedSpaces");
    if (retainedSpaces.load(std::memory_order_acquire) == nullptr) return;
    pruneRetained([&](const RetainedAddressSpace& node) { return node.recorder == recorder ? node.serial <= completedThrough : !Recorder::Alive(node.recorder); });
}

void ClearRetainedSpaces(VkDevice device) {
    pruneRetained([device](const RetainedAddressSpace& node) { return node.device == device; });
}

void ClearUploadCopies(VkDevice device) {
    auto& copies = UploadCopyCache();
    std::lock_guard lock(copies.mutex);
    if (copies.device == device) resetUploadCache(copies, VK_NULL_HANDLE);
}

void ReleaseIdleUploadCopy() {
    constexpr std::uint64_t idlePresents = 8;
    auto& copies = UploadCopyCache();
    std::shared_ptr<Buffer> released;
    std::lock_guard lock(copies.mutex);
    if (!copies.oversized || Recorder::Presents() < copies.oversizedPresent + idlePresents) return;
    const auto found = copies.entries.find(*copies.oversized);
    released = std::move(found->second.buffer);
    eraseUploaded(copies, found);
}

std::size_t RetainedSpaceCount() {
    std::size_t count = 0;
    pruneRetained([&count](const RetainedAddressSpace&) {
        ++count;
        return false;
    });
    return count;
}

namespace {

bool epochMirrors() {
    return ShaderResources::EpochProofs();
}

void noteEpochMirrors(bool reused, const GuestBufferMemory::AddressSpace& space) {
    (reused ? EpochProofCounts().mirrorReuses : EpochProofCounts().mirrorRefreshes).Add();
    static const bool verify = std::getenv("APS5_VERIFY_DRAW_PIPELINE") != nullptr;
    thread_local std::uint64_t reuses = 0;
    if (!reused || !verify || reuses++ % 64u != 0u) return;
    static std::atomic<std::uint64_t> compared{0}, differing{0};
    for (const auto index : space.writableMirrors) {
        const auto& region = space.base[index];
        const auto& mirror = *region.mirror;
        if (!mirror.writable || mirror.heap || mirror.shadow.empty()) continue;
        constexpr std::uint64_t block = 65536;
        for (auto at = region.begin; at < region.end;) {
            const auto next = std::min(region.end, (at / block + 1) * block);
            const auto offset = static_cast<std::size_t>(at - mirror.base);
            compared.fetch_add(1, std::memory_order_relaxed);
            if (std::memcmp(mirror.shadow.data() + offset, reinterpret_cast<const void*>(at), static_cast<std::size_t>(next - at)) != 0) differing.fetch_add(1, std::memory_order_relaxed);
            at = next;
        }
    }
    const auto checks = reuses / 64u + 1u;
    if ((checks & (checks - 1u)) == 0u || checks % 1024u == 0u) {
        AgcDriver::ProfilePrint_nid_no_patch("[epoch-mirrors] verify: %llu blocks compared, %llu differ\n", static_cast<unsigned long long>(compared.load()), static_cast<unsigned long long>(differing.load()));
    }
}

}

bool GuestBufferMemory::RetakeSpace() {
    GuestMemory::AssertGpuLockHeld("GuestBufferMemory::RetakeSpace");
    if (space != nullptr) return true;
    ensureRetention();
    auto kept = releasedSpace.lock();
    if (kept == nullptr) return false;
    auto current = Spaces().current.load();
    if (current != kept) return false;
    return takeSpace(std::move(current));
}

bool GuestBufferMemory::RebaseSpace() {
    GuestMemory::AssertGpuLockHeld("GuestBufferMemory::RebaseSpace");
    if (space != nullptr || !spaceOwnersUsable || !lease.empty() || !regions.empty() || !writes.empty()) return false;
    ensureRetention();
    auto current = Spaces().current.load();
    if (current == nullptr || current == releasedSpace.lock() || !current->sparseMirrors.empty() || !current->copied.empty()) return false;
    const auto& base = current->base;
    {
        auto& state = Imports();
        std::lock_guard lock(state.mutex);
        if (current->importsEpoch != state.epoch) return false;
        for (const auto& owner : spaceOwners) {
            const auto found = std::upper_bound(base.begin(), base.end(), owner.begin, [](std::uint64_t value, const Region& region) { return value < region.begin; });
            if (found == base.begin()) return false;
            const auto& region = *std::prev(found);
            if (region.begin != owner.begin || region.end != owner.end || region.bufferEnd != owner.bufferEnd || region.writable != owner.writable || region.runCut != owner.runCut || region.sparse != owner.sparse || region.hostBacked != owner.hostBacked) return false;
            if ((region.direct != nullptr ? importSerialLocked(*region.direct) : 0) != owner.directSerial) return false;
            if (region.mirror != owner.mirror.lock() || region.buffer != owner.buffer.lock()) return false;
        }
    }
    if (!takeSpace(std::move(current))) return false;
    tableSerial = 0;
    tableRanges.reset();
    return true;
}

void GuestBufferMemory::AbandonSpace() {
    GuestMemory::AssertGpuLockHeld("GuestBufferMemory::AbandonSpace");
    static_cast<void>(ReleaseSpace());
    releasedSpace.reset();
    spaceOwnersNoted = true;
    spaceOwnersUsable = false;
    spaceOwners.clear();
}

bool GuestBufferMemory::takeSpace(std::shared_ptr<const AddressSpace> current) {
    auto& spaces = Spaces();
    const auto generation = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
    {
        auto& state = Imports();
        std::lock_guard lock(state.mutex);
        if (current->device != context.device || current->generation != generation || current->importsEpoch != state.epoch) return false;
        if (heapMirrorRetry.load(std::memory_order_relaxed) && !current->heapMirrors.empty()) {
            ++state.heapBuilds;
            const bool due = state.heapOwedBytes == 0 ? state.heapBuilds - state.heapTriedAt >= HeapRetryBuilds : state.heapBuilds - state.heapOwedAt >= HeapRetryBuilds || (!state.heapOwedFired && pinnedTotal(state) + state.heapOwedBytes <= effectiveBudget(context, state));
            if (due) {
                spaces.heapRetryRetakes.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
        }
        importFloor = state.useCounter + 1;
        stampSpaceUse(state, *current);
    }
    spaces.hits.fetch_add(1, std::memory_order_relaxed);
    space = std::move(current);
    StoreDepthExpandWrites(context);
    completeSpaceWrites();
    for (const auto& [begin, end] : reads) StorageTexture::FlushPendingForGpuAccess(begin, static_cast<std::size_t>(end - begin), "imported buffer region");
    if (!space->base.empty()) {
        const auto begin = space->base.front().begin;
        StorageTexture::PublishShadowsOnly(begin, static_cast<std::size_t>(space->base.back().end - begin), PublishScope::Whole, "address-based heaps");
    }
    std::vector<RefreshBlock> blocks;
    const auto epoch = GuestMemory::CollectEpoch();
    const auto proof = GuestMemory::ProofSerial();
    const bool reuse = epochMirrors() && epoch != 0 && space->refreshedEpoch.load(std::memory_order_relaxed) == epoch && space->refreshedProof.load(std::memory_order_relaxed) == proof;
    if (reuse) {
        noteEpochMirrors(true, *space);
    } else {
        for (const auto index : space->writableMirrors) {
            const auto& region = space->base[index];
            if (prepareRefresh(*region.mirror, region.begin, region.end - region.begin)) appendBlocks(blocks, *region.mirror, region.begin, region.end - region.begin);
        }
        if (epochMirrors()) noteEpochMirrors(false, *space);
    }
    mirrorPublishes.clear();
    struct PublishingScope {
        explicit PublishingScope(std::vector<MirrorPublishEntry>& entries) { publishing = &entries; }
        ~PublishingScope() { publishing = nullptr; }
    };
    const PublishingScope publishingScope(mirrorPublishes);
    const auto checked = refreshHeapRuns(*space, blocks);
    compareBlocks(blocks);
    for (const auto& [run, collected] : checked) space->verified[run].store(collected, std::memory_order_relaxed);
    if (!reuse && epoch != 0) {
        space->refreshedEpoch.store(epoch, std::memory_order_relaxed);
        space->refreshedProof.store(proof, std::memory_order_relaxed);
    }
    {
        auto& state = Imports();
        std::lock_guard lock(state.mutex);
        if (space->importsEpoch != state.epoch) {
            releasedSpace = space;
            space.reset();
            mirrorPublishes.clear();
            return false;
        }
    }
    if (mirrorsEnabled()) reportMirrors();
    return true;
}

SnapshotService GuestBufferMemory::SnapshotsServedInPlace(std::span<const GuestMemorySnapshot> snapshots) const {
    if (space == nullptr) return SnapshotService::Outside;
    for (const auto& snapshot : snapshots) {
        const Region* owner = nullptr;
        const auto overlap = baseOverlap(snapshot.address, snapshot.address + snapshot.bytes.size(), &owner);
        if (overlap == BaseOverlap::Partial) return SnapshotService::Partial;
        if (overlap != BaseOverlap::Inside || owner == nullptr) return SnapshotService::Outside;
        if (!(owner->writable || owner->hostBacked || owner->mirror != nullptr)) return SnapshotService::Outside;
        if (AnyShadowedOverlaps(snapshot.address, snapshot.bytes.size())) return SnapshotService::Changed;
        if (std::memcmp(reinterpret_cast<const void*>(snapshot.address), snapshot.bytes.data(), snapshot.bytes.size()) != 0) return SnapshotService::Changed;
    }
    return SnapshotService::Served;
}

void GuestBufferMemory::AddSnapshot(const GuestMemorySnapshot& snapshot) {
    validate(snapshot.address, snapshot.bytes.size());
    const auto end = snapshot.address + snapshot.bytes.size();
    // A snapshot inside a region needs no copy: the region's bytes serve it (they are checked to
    // agree). Right after AcquireRegistered the regions are sorted and non-overlapping (registered
    // ranges), so the one that can contain the snapshot is found by search rather than by scanning
    // the ~1200 of an address-based build for each captured region.
    const Region* owner = nullptr;
    if (baseOverlap(snapshot.address, end, &owner) == BaseOverlap::Partial) {
        Spaces().dissolvedOverlap.fetch_add(1, std::memory_order_relaxed);
        dissolveSpace(false);
    }
    if (owner == nullptr && regionsSorted) {
        const auto found = std::upper_bound(regions.begin(), regions.end(), snapshot.address, [](std::uint64_t value, const Region& region) { return value < region.begin; });
        if (found != regions.begin() && end <= std::prev(found)->end) owner = &*std::prev(found);
    } else if (owner == nullptr) {
        for (const auto& region : regions) {
            if (region.begin <= snapshot.address && end <= region.end) {
                owner = &region;
                break;
            }
        }
    }
    if (owner != nullptr) {
        // A region read live (an import or mirror bound in place, a copy of live bytes) serves the
        // GPU whatever the snapshot holds: the compare only checked that the capture (made before
        // the device lock) still agreed with memory the guest, or a dispatch writing a descriptor
        // range around the captured words, may since have changed, and a difference failed the
        // whole dispatch where hardware would have run with the bytes in memory. A snapshot-backed
        // region uploads its own snapshot, so two snapshots of one range must agree. The live
        // compare reads the pages directly (no flush hook), so it costs no sync, only the memcmp;
        // it stays on because it is the one check that the words the recompiler baked into
        // descriptors and specialization still equal what the GPU reads. APS5_NO_SNAPSHOT_CHECK=1
        // skips the compare of live-backed regions (the region serves the GPU whatever the snapshot
        // held; only the diagnostic is lost).
        static const bool checkLive = std::getenv("APS5_NO_SNAPSHOT_CHECK") == nullptr;
        static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
        const bool live = owner->writable || owner->hostBacked || owner->mirror != nullptr;
        // A live region over a unit shadow's fresh results reads the import's stale bytes here
        // (the publish happens when the region is bound, under the device lock): not compared.
        if (live && (!checkLive || snapshot.compared || AnyShadowedOverlaps(snapshot.address, snapshot.bytes.size()))) {
            if (profile) Snapshots().skipped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        const auto offset = static_cast<std::size_t>(snapshot.address - owner->begin);
        const auto* source = live ? reinterpret_cast<const std::byte*>(snapshot.address) : owner->snapshot.data() + offset;
        if (std::memcmp(source, snapshot.bytes.data(), snapshot.bytes.size()) != 0) {
            std::size_t first = 0;
            while (first < snapshot.bytes.size() && source[first] == snapshot.bytes[first]) ++first;
            char text[256];
            std::snprintf(text, sizeof(text), "guest snapshot differs from registered memory: snapshot 0x%llx+0x%zx (%s region 0x%llx+0x%llx%s%s%s) differs first at +0x%zx", static_cast<unsigned long long>(snapshot.address), snapshot.bytes.size(), live ? "live" : "snapshot-backed", static_cast<unsigned long long>(owner->begin), static_cast<unsigned long long>(owner->end - owner->begin), owner->writable ? ", writable" : "", owner->hostBacked ? ", host-backed" : "", owner->mirror != nullptr ? ", mirrored" : "", first);
            static const bool fatal = std::getenv("APS5_SNAPSHOT_CHECK_FATAL") != nullptr;
            if (!live || fatal) throw std::runtime_error(text);
            NoteResultWarning(ResultWarning::SnapshotChanged);
            static AgcDriver::Mutex reportMutex;
            static auto lastReport = std::chrono::steady_clock::now() - std::chrono::seconds(60);
            std::lock_guard lock(reportMutex);
            const auto mismatches = Snapshots().mismatched.fetch_add(1, std::memory_order_relaxed) + 1;
            const auto now = std::chrono::steady_clock::now();
            if (now - lastReport >= std::chrono::seconds(10)) {
                lastReport = now;
                std::fprintf(stderr, "[gpu] %s; the live region serves the GPU (%llu mismatches so far; APS5_SNAPSHOT_CHECK_FATAL=1 fails the dispatch instead)\n", text, static_cast<unsigned long long>(mismatches));
            }
            return;
        }
        if (profile) Snapshots().checked.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    regions.push_back({snapshot.address, end, false, {snapshot.bytes.begin(), snapshot.bytes.end()}, nullptr});
    regionsSorted = false;
}

void GuestBufferMemory::Upload(bool addressable) {
    UploadPrepare(addressable);
    UploadFinish(addressable);
}

namespace {

// APS5_PROFILE_DRAW: sub-phase totals of the uploads in microseconds, reported every 2000 uploads
// ([buffers] line); atomic because the prepare stage of several builds runs at once.
std::atomic<std::uint64_t> importUs{0};
std::atomic<std::uint64_t> allocateUs{0};
std::atomic<std::uint64_t> readUs{0};
std::atomic<std::uint64_t> uploadsProfiled{0};

std::uint64_t microsecondsSince(std::chrono::steady_clock::time_point start) {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count());
}

// GPU-side copies. A descriptor sub-range inside a host import whose offset is not a multiple of
// minStorageBufferOffsetAlignment cannot be bound in place; ~31000 of them per run (about 34 bytes
// each) were copied through the CPU, and every such read went through the flush hook and waited
// for the producer batch ([hooksync] 'buffer-upload'). Instead the copy is a vkCmdCopyBuffer from
// the import into the region's buffer, recorded into the open batch after the producer, and the
// written sub-ranges are copied back into the import by the GPU (RecordCopyBacks), so neither
// direction touches guest memory from the CPU. APS5_CPU_COPIES=1 copies on the CPU as before;
// APS5_GPU_COPY_MAX_KIB (default 1024) bounds the region size the GPU copies (larger ones and
// regions outside imports keep the CPU path).
bool gpuCopiesEnabled() {
    static const bool disabled = std::getenv("APS5_CPU_COPIES") != nullptr;
    return !disabled;
}

bool joinStraddleEnabled() {
    static const bool disabled = std::getenv("APS5_NO_JOIN_STRADDLE") != nullptr;
    return !disabled;
}

std::uint64_t gpuCopyLimit() {
    static const std::uint64_t limit = [] {
        const char* value = std::getenv("APS5_GPU_COPY_MAX_KIB");
        return (value != nullptr ? std::strtoull(value, nullptr, 10) : 1024ull) << 10u;
    }();
    return limit;
}

std::uint64_t copyReadbackMinBytes() {
    static const std::uint64_t bytes = [] {
        const char* value = std::getenv("APS5_COPY_READBACK_MIN_KIB");
        return (value != nullptr ? std::strtoull(value, nullptr, 10) : 64ull) << 10u;
    }();
    return bytes;
}

bool changedCopyBacks(const Context& context) {
    static const bool disabled = std::getenv("APS5_NO_CHANGED_COPY_BACK") != nullptr;
    return !disabled && (context.pushDescriptors || context.bufferDeviceAddress);
}

bool addressedChangedCopyBacks(const Context& context) {
    return changedCopyBacks(context) && !context.pushDescriptors;
}

VkBufferUsageFlags gpuCopyUsage(const Context& context, bool addressable) {
    return VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | (addressable || addressedChangedCopyBacks(context) ? VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT : 0u);
}

// Device-local staging. A written V# element bound in place makes the shader store into host
// memory over PCIe: the froxel culling kernel's ~248K scattered 4-byte stores took 2.8 ms per
// dispatch and the histogram kernels' ~60K atomics on a 1 KB bin table 1.4 ms, on a GPU that is
// otherwise idle. Instead an element the recompiler marks written (DescriptorBinding::bufferWritten,
// within a size window) or atomic (bufferAtomic, up to its own cap) that lies inside a host import
// takes the gpuCopy path above with a DEVICE_LOCAL buffer: copied in from the import before the
// work (never skipped for a write-only element: the copy-back is the whole written range, so every
// byte the shader leaves alone must hold the import's bytes), bound in the import's place, and
// copied back by RecordCopyBacks after the work, with the pending-write note and the direct-write
// marks of an in-place write. Only builds whose every use records the work and calls
// RecordCopyBacks take it (dispatches and recorded draws without BDA page tables, see
// AllowDeviceStaging; a synchronous draw would store the staging bytes from the CPU, which a
// device-local buffer cannot serve, so a draw that ends up synchronous is rebuilt unstaged).
// APS5_NO_DRAW_STAGING=1 keeps draws' elements in place. In an address-based build
// a written element inside one direct import region of the space becomes an overlay region
// (resolveOverlays), and AddressRanges cuts the import's range around it so that its pointers reach
// the shadow as its descriptor does. The
// shadow is per use, not resident: a reused build records its copy-in anew (RecordStagingCopies).
// Accepted trade-off, as for the misaligned copies above: the copy-back stores only the bytes the
// shader changed where the import still holds the copy-in (RecordChangedCopy), but a CPU write
// between the copy-in and the copy-back is rolled back at the unaligned ends of a range, in a region
// that is not 4-byte aligned and without a shadow copy; the staging window keeps the exposure to
// the elements named on the [buffers] staging line and APS5_TRACE_STAGING.
// APS5_NO_WRITTEN_SHADOW=1 and APS5_NO_ATOMIC_STAGING=1 bind those elements in place as before;
// APS5_WRITTEN_SHADOW_MIN_KIB / APS5_WRITTEN_SHADOW_MAX_KIB (16 / 2048, 8192 on a discrete GPU) bound
// the written window: on an integrated GPU a kernel streaming once through a large buffer (the
// engine's memcpy kernel over 4-8 MiB video frames) would only gain the two copies, while on a
// discrete GPU its stores into the host import cross the bus and cost more than the copies, so the
// window takes those elements there. APS5_ATOMIC_STAGE_MAX_KIB (1024) bounds the atomic one.
bool writtenShadowEnabled() {
    static const bool disabled = std::getenv("APS5_NO_WRITTEN_SHADOW") != nullptr;
    return !disabled;
}

bool atomicStagingEnabled() {
    static const bool disabled = ProfileOr("APS5_NO_ATOMIC_STAGING", std::getenv("APS5_NO_ATOMIC_STAGING")) != nullptr;
    return !disabled;
}

std::uint64_t kibSetting(const char* name, std::uint64_t defaultKib) {
    const char* value = std::getenv(name);
    return (value != nullptr ? std::strtoull(value, nullptr, 10) : defaultKib) << 10u;
}

std::uint64_t writtenShadowMin() {
    static const std::uint64_t bytes = kibSetting("APS5_WRITTEN_SHADOW_MIN_KIB", 16);
    return bytes;
}

std::uint64_t atomicStageMax() {
    static const std::uint64_t bytes = kibSetting("APS5_ATOMIC_STAGE_MAX_KIB", 1024);
    return bytes;
}

constexpr std::uint64_t ResidentMinBytes = 65536;

std::uint64_t residentWrittenMax() {
    static const std::uint64_t bytes = kibSetting("APS5_RESIDENT_WRITTEN_MAX_KIB", 65536);
    return bytes;
}

VkMemoryPropertyFlags copyBufferProperties(bool deviceLocal) {
    return deviceLocal ? VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT : (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
}

// [gputime] classes (APS5_PROFILE_GPU) of a build's GPU copies, barriers included: the copy-ins
// of its regions and their copy-backs (staged or host shadows alike).
constexpr auto StagingCopyInKey = Recorder::CommandClass::StagingIn;
constexpr auto StagingCopyBackKey = Recorder::CommandClass::StagingOut;

// APS5_PROFILE_DRAW: the GPU copies, reported in the [buffers] uploads line (cumulative), and the
// device-local staging counts, reported as [buffers] staging every 10 s (see reportStaging).
struct CopyStats {
    std::atomic<std::uint64_t> gpuCopies{0};
    std::atomic<std::uint64_t> gpuCopyBytes{0};
    std::atomic<std::uint64_t> gpuCopyBacks{0};
    std::atomic<std::uint64_t> gpuCopyBackBytes{0};
    // Written gpuCopy regions of a use that recorded no copy-back (a synchronous draw): stored
    // from the staging buffer by the CPU in WriteBack.
    std::atomic<std::uint64_t> stagingStores{0};
    // Staged regions copied in (every use), those with an atomic element, those of a reused build,
    // the bytes copied in and back, staged regions whose use recorded a copy-in but no copy-back
    // (counted when the build is reused or destroyed), and shadows the device refused.
    std::atomic<std::uint64_t> staged{0};
    std::atomic<std::uint64_t> stagedAtomic{0};
    std::atomic<std::uint64_t> stagedReused{0};
    std::atomic<std::uint64_t> stagedInBytes{0};
    std::atomic<std::uint64_t> stagedOutBytes{0};
    std::atomic<std::uint64_t> stagedLost{0};
    std::atomic<std::uint64_t> stagingRefused{0};
    std::atomic<std::int64_t> lastStagingReport{0};
};

CopyStats& Copies() {
    static CopyStats stats;
    return stats;
}

// A shadow the device cannot provide (device memory or the allocation count exhausted: every
// shadow is its own VkDeviceMemory, retained by cached builds) is no error: nullptr, and the
// region takes the path it would take without staging (Region::unstaged).
std::atomic<bool> deviceLocalFullForTests{false};

std::atomic<std::uint64_t> liveShadowBytes{0};
std::atomic<std::uint64_t> liveShadowLimit{std::numeric_limits<std::uint64_t>::max()};

std::uint64_t shadowBytesLimit(std::uint64_t heapBytes) {
    static const char* const setting = std::getenv("APS5_STAGING_SHADOW_MAX_MIB");
    if (setting != nullptr) return std::strtoull(setting, nullptr, 10) << 20u;
    return std::max<std::uint64_t>(std::uint64_t{256} << 20u, heapBytes / 16u);
}

bool deviceLocalHasRoom(const Context& context, std::size_t bytes) {
    if (deviceLocalFullForTests.load(std::memory_order_relaxed)) return false;
    static std::atomic<std::int64_t> checkedMs{std::numeric_limits<std::int64_t>::min()};
    static std::atomic<std::uint64_t> room{std::numeric_limits<std::uint64_t>::max()};
    static std::atomic<VkDevice> checkedDevice{VK_NULL_HANDLE};
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (const auto last = checkedMs.load(std::memory_order_relaxed); last == std::numeric_limits<std::int64_t>::min() || nowMs - last >= 250 || checkedDevice.load(std::memory_order_relaxed) != context.device) {
        checkedDevice.store(context.device, std::memory_order_relaxed);
        VkPhysicalDeviceMemoryBudgetPropertiesEXT reported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
        if (context.memoryProperties2 != nullptr && context.physical != VK_NULL_HANDLE) reported = context.ReportedBudget();
        std::optional<std::uint32_t> deviceHeap;
        for (std::uint32_t index = 0; index < context.memory.memoryTypeCount && !deviceHeap; ++index) {
            if ((context.memory.memoryTypes[index].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != 0) deviceHeap = context.memory.memoryTypes[index].heapIndex;
        }
        if (!deviceHeap) {
            room.store(0, std::memory_order_relaxed);
            liveShadowLimit.store(shadowBytesLimit(0), std::memory_order_relaxed);
        } else {
            const auto heap = *deviceHeap;
            const auto budget = reported.heapBudget[heap];
            const auto usage = reported.heapUsage[heap];
            room.store(budget == 0 ? std::numeric_limits<std::uint64_t>::max() : usage + budget / 8u < budget ? budget - budget / 8u - usage : 0u, std::memory_order_relaxed);
            liveShadowLimit.store(shadowBytesLimit(budget != 0 ? budget : context.BudgetMemory().memoryHeaps[heap].size), std::memory_order_relaxed);
        }
        checkedMs.store(nowMs, std::memory_order_relaxed);
    }
    return bytes <= room.load(std::memory_order_relaxed);
}

std::shared_ptr<Buffer> stagingBuffer(const Context& context, std::size_t bytes, VkBufferUsageFlags usage, bool counted = true) {
    const bool room = deviceLocalHasRoom(context, bytes);
    const auto limit = liveShadowLimit.load(std::memory_order_relaxed);
    if ((!room && (deviceLocalFullForTests.load(std::memory_order_relaxed) || RuntimeSwitches::Set(RuntimeSwitch::NoStagePoolReuse))) || (counted ? liveShadowBytes.load(std::memory_order_relaxed) + bytes > limit : limit == 0)) {
        Copies().stagingRefused.fetch_add(1, std::memory_order_relaxed);
        return nullptr;
    }
    try {
        if (auto buffer = Buffer::WithinDeviceLocalHeadroom(context, bytes, usage)) {
            if (counted) liveShadowBytes.fetch_add(bytes, std::memory_order_relaxed);
            AgcDriver::PerformanceTrace::Allocated(AgcDriver::AllocationPool::StagingShadow, bytes);
            auto* shadow = buffer.get();
            return std::shared_ptr<Buffer>(shadow, [owner = std::move(buffer), bytes, counted](Buffer*) mutable {
                owner.reset();
                if (counted) liveShadowBytes.fetch_sub(bytes, std::memory_order_relaxed);
                AgcDriver::PerformanceTrace::Freed(AgcDriver::AllocationPool::StagingShadow, bytes);
            });
        }
        static std::atomic<int> reported{0};
        if (reported.fetch_add(1, std::memory_order_relaxed) < 4) std::fprintf(stderr, "[buffers] staging shadow of %zu bytes refused: its device-local heap is within an eighth of its budget\n", bytes);
        Copies().stagingRefused.fetch_add(1, std::memory_order_relaxed);
        return nullptr;
    } catch (const std::exception& error) {
        static std::atomic<int> reported{0};
        if (reported.fetch_add(1, std::memory_order_relaxed) < 4) std::fprintf(stderr, "[buffers] staging shadow of %zu bytes refused: %s\n", bytes, error.what());
        Copies().stagingRefused.fetch_add(1, std::memory_order_relaxed);
        return nullptr;
    }
}

namespace {

struct DeferredResident {
    Context context;
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    std::shared_ptr<Buffer> buffer;
    std::shared_ptr<Buffer> baseline;
    bool valid = false;
    bool unfinished = false;
    std::uint64_t recorderId = 0;
    std::uint64_t trackedRecorder = 0;
    std::uint64_t trackedBatch = 0;
    VkBuffer copySource = VK_NULL_HANDLE;
    std::uint64_t copySourceBase = 0;
    VkDeviceAddress copySourceAddress = 0;
    std::uint64_t importSerial = 0;
    std::uint64_t mapping = 0;
    std::uint64_t forget = 0;
    std::uint64_t sync = 0;
    std::uint64_t ownNote = 0;
    ResidentOwed::Ranges stale;
};

using DeferredLedger = ResidentOwed::Ledger<DeferredResident>;

DeferredLedger& Owed() {
    static auto* ledger = new DeferredLedger;
    return *ledger;
}

constexpr std::array<const char*, static_cast<std::size_t>(ResidentOwed::CopyIn::Count)> CopyInScopes{"Graphics.ResidentDefer.CopyInFirst", "Graphics.ResidentDefer.CopyInMoved", "Graphics.ResidentDefer.CopyInForeign", "Graphics.ResidentDefer.CopyInUnwatched", "Graphics.ResidentDefer.CopyInCpuStore"};
constexpr std::array<const char*, static_cast<std::size_t>(ResidentOwed::Landing::Count)> LandingScopes{"Graphics.ResidentDefer.LandSubmit", "Graphics.ResidentDefer.LandLabel", "Graphics.ResidentDefer.LandCommand", "Graphics.ResidentDefer.LandDispatch", "Graphics.ResidentDefer.LandDraw", "Graphics.ResidentDefer.LandUse"};

struct DeferCounters {
    std::atomic<std::uint64_t> current{0}, whole{0}, partial{0}, copiedBytes{0}, direct{0}, landed{0}, landedBytes{0}, late{0}, dropped{0};
};

DeferCounters& Defers() {
    static DeferCounters counters;
    return counters;
}

MirrorPublishHook mirrorPublishHook = nullptr;

}

// APS5_TRACE_STAGING=1: every distinct staged range once, with its size and whether an atomic
// element lies in it, to see which elements the staging window admits at a stage.
void traceStaged(std::uint64_t begin, std::uint64_t end, bool atomic) {
    static const bool trace = std::getenv("APS5_TRACE_STAGING") != nullptr;
    if (!trace) return;
    static AgcDriver::Mutex mutex;
    static std::set<std::pair<std::uint64_t, std::uint64_t>> seen;
    std::lock_guard lock(mutex);
    if (!seen.insert({begin, end}).second) return;
    std::fprintf(stderr, "[staging] 0x%llx+0x%llx (%.1f KiB)%s\n", static_cast<unsigned long long>(begin), static_cast<unsigned long long>(end - begin), (end - begin) / 1024.0, atomic ? " atomic" : "");
}

class AdaptiveStagingGate {
public:
    static AdaptiveStagingGate& Get() {
        static AdaptiveStagingGate instance;
        return instance;
    }

    static bool Enabled() {
        static const bool disabled = std::getenv("APS5_NO_ADAPTIVE_STAGING") != nullptr;
        return !disabled;
    }

    bool InPlace(std::uint64_t begin, std::uint64_t end, bool use) {
        if (!Enabled()) return false;
        std::lock_guard lock(mutex);
        if (!stampsRequested) {
            Recorder::RequestBatchStamps();
            policy.report = [](const std::string& line) { AgcDriver::ProfilePrint_nid_no_patch("%s\n", line.c_str()); };
            stampsRequested = true;
        }
        const auto [frames, busyMs] = Recorder::FrameGpuBusy();
        const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        return policy.InPlace(begin, end, use, frames, busyMs, nowMs);
    }

private:
    std::mutex mutex;
    AdaptiveStaging policy;
    bool stampsRequested = false;
};


std::atomic<std::uint64_t> carriedShadowCopies{0};

void reportStaging() {
    auto& stats = Copies();
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto last = stats.lastStagingReport.load();
    if (nowMs - last < 10000 || !stats.lastStagingReport.compare_exchange_strong(last, nowMs)) return;
    // One reporter per period (the exchange above), so the previous totals need no lock.
    static std::uint64_t lastStaged = 0, lastIn = 0, lastOut = 0;
    const auto staged = stats.staged.load();
    const auto in = stats.stagedInBytes.load();
    const auto out = stats.stagedOutBytes.load();
    AgcDriver::ProfilePrint_nid_no_patch("[buffers] staging: %llu regions staged device-local (%llu with atomics, %llu of reused builds), %.0f KiB copied in, %.0f KiB copied back, %llu without copy-back, %llu shadows refused, %llu MiB in live shadows (limit %llu MiB); last 10 s: %llu regions, %.0f KiB in, %.0f KiB back\n", static_cast<unsigned long long>(staged), static_cast<unsigned long long>(stats.stagedAtomic.load()), static_cast<unsigned long long>(stats.stagedReused.load()), in / 1024.0, out / 1024.0, static_cast<unsigned long long>(stats.stagedLost.load()), static_cast<unsigned long long>(stats.stagingRefused.load()), static_cast<unsigned long long>(liveShadowBytes.load() >> 20u), static_cast<unsigned long long>(liveShadowLimit.load() >> 20u), static_cast<unsigned long long>(staged - lastStaged), (in - lastIn) / 1024.0, (out - lastOut) / 1024.0);
    lastStaged = staged;
    lastIn = in;
    lastOut = out;
}

}

void ShutdownGuestBufferWorkers() {
    RefreshPool::Shutdown();
}

GuestBufferMemory::~GuestBufferMemory() {
    if (space != nullptr && spaceHeldThrough != 0 && retention != nullptr) {
        retention->device = space->device;
        retention->recorder = spaceHeldBy;
        retention->serial = spaceHeldThrough;
        retention->space = std::move(space);
        pushRetained(retention.release());
    }
    releaseHeapReferences();
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile) return;
    // A staged region whose last use recorded its copy-in but no copy-back (the use threw before
    // RecordCopyBacks, or never dispatched): whatever the shader stored stayed in the shadow.
    for (const auto& region : regions) {
        if (region.gpuCopy && region.deviceLocal && !region.copiedBack) Copies().stagedLost.fetch_add(1, std::memory_order_relaxed);
    }
}

namespace {

std::vector<ShaderRecompiler::BdaAbi::Range> applyShadowOverlays(std::span<const ShadowBdaOverlay> shadowOverlays, std::vector<ShaderRecompiler::BdaAbi::Range> ranges) {
    if (shadowOverlays.empty() || ranges.empty()) return ranges;
    std::vector<ShaderRecompiler::BdaAbi::Range> out;
    out.reserve(ranges.size() + shadowOverlays.size() * 2u);
    std::size_t first = 0;
    for (const auto& range : ranges) {
        if ((range.permissions & ShaderRecompiler::BdaAbi::Spill) != 0u) {
            out.push_back(range);
            continue;
        }
        while (first < shadowOverlays.size() && shadowOverlays[first].end <= range.begin) ++first;
        auto cursor = range.begin;
        for (auto index = first; index < shadowOverlays.size() && shadowOverlays[index].begin < range.end; ++index) {
            const auto& ov = shadowOverlays[index];
            if (ov.importBase > range.begin) continue;
            if (range.deviceAddress != ov.importAddress + (range.begin - ov.importBase)) continue;
            const auto subBegin = std::max(cursor, ov.begin);
            const auto subEnd = std::min(range.end, ov.end);
            if (subEnd <= subBegin) continue;
            if (cursor < subBegin) {
                auto prefix = range;
                prefix.begin = cursor;
                prefix.end = subBegin;
                prefix.deviceAddress = range.deviceAddress + (cursor - range.begin);
                out.push_back(prefix);
            }
            auto piece = range;
            piece.begin = subBegin;
            piece.end = subEnd;
            piece.deviceAddress = ov.deviceAddress + (subBegin - ov.begin);
            out.push_back(piece);
            cursor = subEnd;
        }
        if (cursor < range.end) {
            auto suffix = range;
            suffix.begin = cursor;
            suffix.end = range.end;
            suffix.deviceAddress = range.deviceAddress + (cursor - range.begin);
            out.push_back(suffix);
        }
    }
    return out;
}

struct ShadowOverlayKey {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    VkDeviceAddress deviceAddress = 0;
    bool operator==(const ShadowOverlayKey&) const = default;
};

std::uint64_t hashShadowOverlays(std::span<const ShadowBdaOverlay> overlays) {
    std::uint64_t hash = 14695981039346656037ull;
    const auto mix = [&](std::uint64_t value) {
        hash ^= value;
        hash *= 1099511628211ull;
    };
    mix(overlays.size());
    for (const auto& ov : overlays) {
        mix(ov.begin);
        mix(ov.end);
        mix(static_cast<std::uint64_t>(ov.deviceAddress));
    }
    return hash;
}

struct ShadowTableCache {
    std::mutex mutex;
    VkDevice device = VK_NULL_HANDLE;
    std::uint64_t spaceSerial = 0;
    std::uint64_t overlayDigest = 0;
    std::vector<ShadowOverlayKey> key;
    std::uint64_t serial = 0;
    std::shared_ptr<const std::vector<ShaderRecompiler::BdaAbi::Range>> ranges;
};

ShadowTableCache& shadowTableCache() {
    static ShadowTableCache cache;
    return cache;
}

} // namespace

bool GuestBufferMemory::gpuCopyEligible(const Region& region) const {
    if (!gpuCopiesEnabled() || region.sparse || !(region.hostBacked || region.writable)) return false;
    return region.end - region.begin <= gpuCopyLimit();
}

bool GuestBufferMemory::copyBehindGpuWork(const Region& region, bool locked) const {
    if (!gpuCopiesEnabled() || region.sparse || !(region.hostBacked || region.writable)) return false;
    const auto* recorder = Recorder::Active();
    if (recorder == nullptr) return false;
    const auto bytes = static_cast<std::size_t>(region.end - region.begin);
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{region.begin, region.end}}};
    const bool written = locked ? recorder->PendingWriteOverlaps(region.begin, bytes) : Recorder::SnapshotWriteOverlaps(region.begin, bytes);
    return written || StorageTexture::AnyPendingOverlaps(range) || AnyShadowedOverlaps(region.begin, bytes);
}

bool GuestBufferMemory::bindableInPlace(std::uint64_t offset, bool addressable) const {
    if (adjustedRegions && !addressable) return offset % 4 == 0;
    return offset % context.limits.minStorageBufferOffsetAlignment == 0;
}

bool GuestBufferMemory::stagingEligible(const Region& region, bool addressable) const {
    return !region.adaptiveInPlace && stagingWanted(region, addressable);
}

bool GuestBufferMemory::adaptiveInPlace(const Region& region, bool use) const {
    if (!region.swept || region.atomic || region.overlay) return false;
    return AdaptiveStagingGate::Get().InPlace(region.begin, region.end, use);
}

bool GuestBufferMemory::StagingDecisionsCurrent() {
    if (passStaging) {
        const bool shared = sharedStagingOn();
        for (const auto& region : regions) {
            if (region.gpuCopy && region.deviceLocal && !region.residentOnly && region.sharedShadow != (shared && (region.sharedEligible || !residentOnly))) return false;
        }
    }
    for (auto& region : regions) {
        if (!region.residentOnly) continue;
        if (!(region.gpuCopy && region.deviceLocal)) {
            if (region.direct != nullptr && residentUse(context, region.begin, region.end, true)) return false;
            continue;
        }
        if (!residentHolds(region.begin, region.end, region.buffer)) return false;
        if (!residentSnapshot(region)) {
            residentRefuse(region.begin, region.end);
            return false;
        }
    }
    if (!AdaptiveStagingGate::Enabled()) return true;
    for (const auto& region : regions) {
        if (!(region.gpuCopy && region.deviceLocal) && !region.adaptiveInPlace) continue;
        if (adaptiveInPlace(region, true) != region.adaptiveInPlace) return false;
    }
    return true;
}

bool GuestBufferMemory::stagingWanted(const Region& region, bool addressable) const {
    const auto window = stagingWindow(region, addressable);
    return window == StagingWindow::Shadow || (window == StagingWindow::ResidentOnly && residentUse(context, region.begin, region.end, false));
}

GuestBufferMemory::StagingWindow GuestBufferMemory::stagingWindow(const Region& region, bool addressable) const {
    if (!stagingAllowed || (addressable && !region.overlay) || region.unstaged || !gpuCopiesEnabled() || region.sparse || region.mirror != nullptr) return StagingWindow::None;
    const auto bytes = region.end - region.begin;
    if (!WritesOverlap(region.begin, static_cast<std::size_t>(bytes))) return StagingWindow::None;
    if (region.atomic && atomicStagingEnabled() && bytes <= atomicStageMax()) return StagingWindow::Shadow;
    if (!writtenShadowEnabled() || bytes < writtenShadowMin()) return StagingWindow::None;
    if (bytes <= (region.swept ? context.memoryPolicy.sweptShadowMax : context.memoryPolicy.writtenShadowMax)) return StagingWindow::Shadow;
    return context.memoryPolicy.residentOnlyStaging && !region.swept && !region.overlay && bytes >= ResidentMinBytes && bytes <= residentWrittenMax() && changedCopyBacks(context) && region.begin % 4u == 0 ? StagingWindow::ResidentOnly : StagingWindow::None;
}

bool GuestBufferMemory::overlayStagingAvailable(bool readOnly) const {
    return !readOnly && bdaStagingEnabled() && stagingAllowed && addressStaging && gpuCopiesEnabled() && writtenShadowEnabled() && Recorder::Active() != nullptr;
}

bool GuestBufferMemory::overlayCandidate(const Region& inside, bool readOnly) const {
    return overlayStagingAvailable(readOnly) && inside.direct != nullptr && inside.mirror == nullptr && !inside.sparse;
}

void GuestBufferMemory::resolveOverlays() {
    std::vector<std::size_t> members;
    for (std::size_t index = 0; index < regions.size(); ++index) {
        if (regions[index].overlay) members.push_back(index);
    }
    if (members.empty()) return;
    std::vector<bool> drop(regions.size(), false);
    if (space == nullptr) {
        for (const auto member : members) {
            if (regions[member].partialOverlay) {
                regions[member].overlay = false;
                regions[member].partialOverlay = false;
            } else {
                drop[member] = true;
            }
        }
    }
    std::sort(members.begin(), members.end(), [&](std::size_t left, std::size_t right) { return regions[left].begin < regions[right].begin; });
    bool dissolve = false;
    for (std::size_t first = 0; space != nullptr && first < members.size();) {
        Region cluster{regions[members[first]].begin, regions[members[first]].end, true, {}, nullptr};
        cluster.overlay = true;
        bool hasPartial = false;
        auto last = first;
        for (; last < members.size() && (last == first || regions[members[last]].begin < cluster.end); ++last) {
            cluster.end = std::max(cluster.end, regions[members[last]].end);
            cluster.atomic = cluster.atomic || regions[members[last]].atomic;
            cluster.swept = cluster.swept || regions[members[last]].swept;
            hasPartial = hasPartial || regions[members[last]].partialOverlay;
        }
        const auto crosses = [&](std::uint64_t begin, std::uint64_t end) { return begin < cluster.end && cluster.begin < end && (begin < cluster.begin || end > cluster.end); };
        const auto overlaps = [&](std::uint64_t begin, std::uint64_t end) { return begin < cluster.end && cluster.begin < end; };
        bool keep = false;
        if (hasPartial) {
            keep = overlayStagingAvailable(false) && partialBaseOverlayable(context, space->base, cluster.begin, cluster.end);
            keep = keep && std::none_of(servedInsideBase.begin(), servedInsideBase.end(), [&](const auto& range) { return overlaps(range.first, range.second); });
            keep = keep && std::none_of(regions.begin(), regions.end(), [&](const Region& region) { return !region.overlay && overlaps(region.begin, region.end); });
            keep = keep && std::none_of(readsOverBase.begin(), readsOverBase.end(), [&](const auto& range) { return overlaps(range.first, range.second); });
            if (!keep) {
                dissolve = true;
                break;
            }
        } else {
            const Region* inside = nullptr;
            keep = baseOverlap(cluster.begin, cluster.end, &inside) == BaseOverlap::Inside && inside != nullptr && inside->direct != nullptr && inside->mirror == nullptr && stagingEligible(cluster, true);
            keep = keep && std::none_of(servedInsideBase.begin(), servedInsideBase.end(), [&](const auto& range) { return crosses(range.first, range.second); });
            keep = keep && std::none_of(regions.begin(), regions.end(), [&](const Region& region) { return !region.overlay && region.begin < cluster.end && cluster.begin < region.end; });
        }
        for (auto member = first; member < last; ++member) drop[members[member]] = !keep;
        first = last;
    }
    if (dissolve) {
        dissolveSpace(false);
        Spaces().dissolvedOverlap.fetch_add(1, std::memory_order_relaxed);
        std::size_t kept = 0;
        for (std::size_t index = 0; index < regions.size(); ++index) {
            if (regions[index].partialOverlay) {
                regions[index].overlay = false;
                regions[index].partialOverlay = false;
            } else if (regions[index].overlay) {
                continue;
            }
            if (kept != index) regions[kept] = std::move(regions[index]);
            ++kept;
        }
        regions.erase(regions.begin() + static_cast<std::ptrdiff_t>(kept), regions.end());
        return;
    }
    std::size_t kept = 0;
    for (std::size_t index = 0; index < regions.size(); ++index) {
        if (drop[index]) continue;
        if (kept != index) regions[kept] = std::move(regions[index]);
        ++kept;
    }
    regions.erase(regions.begin() + static_cast<std::ptrdiff_t>(kept), regions.end());
}

void GuestBufferMemory::alignRegionsForAtomics() {
    if (std::none_of(regions.begin(), regions.end(), [](const Region& region) { return region.atomic; })) return;
    const auto rangeLimit = context.limits.maxStorageBufferRange & ~std::uint64_t{DwordBytes - 1};
    const auto fillsRangeLimit = [&](const Region& region) {
        const auto bytes = region.end - region.begin;
        return bytes <= rangeLimit && bytes + region.begin % WidestAtomicBytes > rangeLimit;
    };
    const bool anyFillsRangeLimit = std::any_of(regions.begin(), regions.end(), fillsRangeLimit);
    for (auto& region : regions) {
        const auto aligned = region.begin & ~std::uint64_t{WidestAtomicBytes - 1};
        if (!region.writable || aligned == region.begin) continue;
        const bool snapshotBelow = std::any_of(regions.begin(), regions.end(), [&](const Region& other) { return !other.writable && other.begin < region.begin && aligned < other.end; });
        if (snapshotBelow) continue;
        if (anyFillsRangeLimit && std::any_of(regions.begin(), regions.end(), [&](const Region& other) { return other.begin < region.end && region.begin < other.end && fillsRangeLimit(other); })) continue;
        region.alignmentLead = static_cast<std::uint32_t>(region.begin - aligned);
        region.begin = aligned;
    }
}

void GuestBufferMemory::UploadPrepare(bool addressable) {
    Require(!prepared && !uploaded, "guest memory was already uploaded");
    alignRegionsForAtomics();
    resolveOverlays();
    prepared = true;
    servedInsideBase.clear();
    const bool orderedDisjoint = std::adjacent_find(regions.begin(), regions.end(), [](const Region& previous, const Region& next) {
        return previous.begin >= next.begin || previous.end > next.begin;
    }) == regions.end();
    std::vector<std::uint32_t> order;
    if (!orderedDisjoint) {
        order.resize(regions.size());
        std::iota(order.begin(), order.end(), 0u);
        std::sort(order.begin(), order.end(), [&](std::uint32_t left, std::uint32_t right) { return regions[left].begin < regions[right].begin; });
    }
    // Merged regions stay sparse when either part covered uncommitted pages.
    const auto mergeBacked = [](Region& into, const Region& from) {
        if (!into.sparse && !from.sparse) return;
        auto ranges = into.sparse ? into.backed : decltype(into.backed){{into.begin, into.end}};
        if (from.sparse) ranges.insert(ranges.end(), from.backed.begin(), from.backed.end());
        else ranges.emplace_back(from.begin, from.end);
        std::sort(ranges.begin(), ranges.end());
        into.backed.clear();
        for (const auto& range : ranges) {
            if (!into.backed.empty() && range.first <= into.backed.back().second) into.backed.back().second = std::max(into.backed.back().second, range.second);
            else into.backed.push_back(range);
        }
        const auto end = std::max(into.end, from.end);
        into.sparse = !(into.backed.size() == 1 && into.backed.front().first <= into.begin && into.backed.front().second >= end);
        if (!into.sparse) into.backed.clear();
    };
    std::vector<Region> merged;
    merged.reserve(order.size());
    for (const auto index : order) {
        auto& region = regions[index];
        if (!merged.empty() && region.begin < merged.back().end) {
            auto& previous = merged.back();
            if (previous.mirror != nullptr || region.mirror != nullptr) {
                // A descriptor range inside a mirrored image range binds the mirror's bytes (registered
                // ranges never overlap, so the other part is such a descriptor; it sorts first when it
                // starts at the range's base). Writes into a read-only mirror are never stored. One
                // crossing the mirror's end cannot be served by it: this build copies the range.
                if (previous.mirror == nullptr) std::swap(previous, region);
                Require(region.mirror == nullptr, "image mirrors overlap");
                if (region.begin >= previous.begin && region.end <= previous.end && servesView(previous, std::max(region.lastView, region.begin))) continue;
                if (previous.mirror->sparse) previous.backed = clipPieces(previous.mirror->committed, previous.begin, previous.end);
                previous.mirror = nullptr;
                previous.hostBacked = true;
            }
            mergeBacked(previous, region);
            previous.lastView = std::max({previous.lastView, region.lastView, region.begin});
            if (region.end > previous.end) previous.direct = nullptr;
            previous.atomic = previous.atomic || region.atomic;
            previous.swept = previous.swept || region.swept;
            previous.sparseHeap = previous.sparseHeap || region.sparseHeap;
            // A range starting before the mirror (only possible after the swap) keeps its prefix; the
            // earlier merged region ends at or before it, so the merged list stays sorted.
            const auto bound = std::min(previous.begin + previous.alignmentLead, region.begin + region.alignmentLead);
            previous.begin = std::min(previous.begin, region.begin);
            previous.alignmentLead = static_cast<std::uint32_t>(bound - previous.begin);
            if (previous.hostBacked || region.hostBacked) {
                // Live guest bytes back the merged range, so snapshots inside it add nothing.
                previous.hostBacked = true;
                previous.writable = previous.writable || region.writable;
                previous.snapshot.clear();
                previous.end = std::max(previous.end, region.end);
                continue;
            }
            Require(previous.writable == region.writable, "writable guest memory overlaps an immutable snapshot");
            if (!region.writable) {
                const auto offset = static_cast<std::size_t>(region.begin - previous.begin);
                const auto overlap = static_cast<std::size_t>(std::min(previous.end, region.end) - region.begin);
                Require(std::memcmp(previous.snapshot.data() + offset, region.snapshot.data(), overlap) == 0, "inconsistent overlapping guest snapshots");
                if (region.end > previous.end) previous.snapshot.insert(previous.snapshot.end(), region.snapshot.begin() + overlap, region.snapshot.end());
            }
            previous.end = std::max(previous.end, region.end);
        } else {
            merged.push_back(std::move(region));
        }
    }
    if (!orderedDisjoint) regions = std::move(merged);
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    const auto started = std::chrono::steady_clock::now();
    for (auto& region : regions) {
        Require(region.end - region.begin <= std::numeric_limits<std::size_t>::max(), "guest GPU allocation size overflow");
        // Served by a lease mirror, brought up to date when it was acquired.
        if (region.mirror != nullptr || region.direct != nullptr || !mirrorsEnabled()) continue;
        // A descriptor range inside a mirrored image range binds the mirror's sub-range. Looked up
        // before the imports: the image can never be imported, and the import fallback would acquire
        // a registry lease for it on nearly every descriptor upload.
        auto mirror = findMirror(context, region.begin, region.end);
        if (mirror == nullptr) {
            const auto range = fixedImageRange(region.begin, region.end);
            if (range != nullptr && (region.begin - range->address) % context.limits.minStorageBufferOffsetAlignment == 0) {
                std::vector<RefreshBlock> unused;
                mirror = acquireMirror(context, range, unused, false);
                if (mirror != nullptr) sweepMirrors();
            }
        }
        if (mirror == nullptr || (region.begin - mirror->base) % context.limits.minStorageBufferOffsetAlignment != 0) continue;
        // A read-only mirror's bytes never change while its Range exists; a writable one is
        // refreshed by UploadFinish (the refresh may wait for recorded work). Either is confirmed
        // there, under the lock, before it serves the region: the Range can go between the stages,
        // and until then the region keeps its snapshot for the copy it would need instead.
        region.pending = mirror->writable;
        region.mirror = std::move(mirror);
        region.subrangeMirror = true;
    }
    // Imports already serving regions, taken under one hold of the import lock so every pointer
    // belongs to the same registry epoch (UploadFinish trusts them while the epoch is unchanged). No
    // reconcile and no new import here: retiring one hands its buffer to the recorder, and a region
    // without an import waits for UploadFinish, which may make one.
    if (context.hostImportAlignment != 0) {
        auto& state = Imports();
        std::lock_guard lock(state.mutex);
        if (importFloor == 0) importFloor = state.useCounter + 1;
        const bool stale = importsStale(context, state);
        for (auto& region : regions) {
            if (region.mirror != nullptr) continue;
            if (sparseHeapCandidate(region)) {
                region.direct = nullptr;
                region.pending = true;
                continue;
            }
            // An import found when the lease was acquired is reused while none was dropped since.
            const HostImport* entry = region.direct != nullptr && state.epoch == importsEpoch ? region.direct : nullptr;
            region.direct = nullptr;
            if (stale) {
                region.pending = true;
                continue;
            }
            if (entry == nullptr) entry = findImport(state, region.begin, region.end);
            if (entry == nullptr) {
                region.pending = true;
                continue;
            }
            // Misaligned inside an import: copied, whatever the registry does meanwhile. By the GPU
            // when eligible (see Region::gpuCopy): UploadFinish records the copy from the import it
            // confirms then (the pointer is provisional, as for an aligned region); the buffer the
            // copy fills is made here, without the device lock, and serves the CPU fallback too. A
            // staged region (see stagingEligible) takes the same path, aligned or not, with a
            // device-local buffer that the CPU fallback replaces (none without a recorder to
            // record the copies: UploadFinish then binds the region in place).
            region.adaptiveInPlace = Recorder::Active() != nullptr && stagingWanted(region, addressable) && adaptiveInPlace(region, true);
            region.residentOnly = Recorder::Active() != nullptr && stagingWindow(region, addressable) == StagingWindow::ResidentOnly;
            bool staged = Recorder::Active() != nullptr && stagingEligible(region, addressable);
            const bool misaligned = !bindableInPlace(HostImportOffset(*entry, region.begin), addressable);
            if (staged) {
                const auto allocateStart = std::chrono::steady_clock::now();
                region.buffer = regionShadow(region, addressable);
                if (profile) allocateUs.fetch_add(microsecondsSince(allocateStart), std::memory_order_relaxed);
                if (region.buffer == nullptr) {
                    // No shadow to be had: in place when aligned, else the host copy below.
                    region.unstaged = true;
                    staged = false;
                }
            }
            if (misaligned || staged) {
                if (!staged) {
                    if (!gpuCopyEligible(region) && !copyBehindGpuWork(region, false)) continue;
                    const auto allocateStart = std::chrono::steady_clock::now();
                    region.buffer = std::make_shared<Buffer>(context, static_cast<std::size_t>(region.end - region.begin), gpuCopyUsage(context, addressable), copyBufferProperties(false));
                    if (profile) allocateUs.fetch_add(microsecondsSince(allocateStart), std::memory_order_relaxed);
                }
                region.deviceLocal = staged;
                region.direct = entry;
                region.pending = true;
                continue;
            }
            // Provisional until UploadFinish confirms it against the epoch; the snapshot stays for
            // the copy the region falls back to when the import is gone and none can be made.
            region.direct = entry;
            // Storage results pending in the range are flushed by UploadFinish.
            region.pending = true;
        }
        importsEpoch = state.epoch;
    }
    if (profile) importUs.fetch_add(microsecondsSince(started), std::memory_order_relaxed);
    // Copies that need no device work: a range no descriptor writes needs no reference copy, and
    // GuestMemory::Read stores pending GPU results first (the flush hook locks for itself).
    for (auto& region : regions) {
        if (region.pending || region.mirror != nullptr || region.direct != nullptr) continue;
        if (sparseHeapCandidate(region) || (region.writable && (offLockSpace || WritesOverlap(region.begin, static_cast<std::size_t>(region.end - region.begin))))) {
            region.pending = true;
            continue;
        }
        copyRegion(region, addressable);
    }
}

void GuestBufferMemory::completeSpaceWrites() const {
    auto* recorder = Recorder::Active();
    if (recorder == nullptr || Recorder::InCompletion() || !AnyPendingCpuWrites(context)) return;
    const auto& base = space->base;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> writes;
    std::vector<std::size_t> candidates;
    std::size_t next = 0;
    while (next < base.size()) {
        recorder->PendingWriteRanges(writes);
        OverlappedRanges(std::span<const Region>(base), next, writes, candidates);
        next = base.size();
        for (const auto index : candidates) {
            if (!CompletePendingCpuWrites(context, base[index].begin, static_cast<std::size_t>(base[index].end - base[index].begin))) continue;
            next = index + 1;
            break;
        }
    }
}

namespace {

void flushStorageOverViews(std::uint64_t begin, std::uint64_t end, const char* reason);

}

void GuestBufferMemory::UploadFinish(bool addressable, std::optional<std::pair<std::uint64_t, std::size_t>> htileClear) {
    Require(prepared && !uploaded, "guest memory upload was not prepared");
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    const auto started = std::chrono::steady_clock::now();
    if (addressable) StoreDepthExpandWrites(context);
    for (const auto& region : regions) CompletePendingCpuWrites(context, region.begin, static_cast<std::size_t>(region.end - region.begin));
    if (space != nullptr) completeSpaceWrites();
    uploaded = true;
    const auto joinKeys = residentJoinKeys(addressable);
    std::optional<ResidentJoinScope> joinScope;
    if (!joinKeys.empty()) joinScope.emplace(joinKeys);
    {
        auto& state = Mirrors();
        std::lock_guard lock(state.mutex);
        const auto stamp = ++state.dispatchCounter;
        for (const auto& region : regions) {
            if (region.mirror != nullptr) region.mirror->lastDispatch = stamp;
        }
        if (space != nullptr) {
            for (auto* mirror : space->mirrors) mirror->lastDispatch = stamp;
        }
    }
    for (const auto& region : regions) static_cast<void>(FlushDepthPlanes(region.begin, static_cast<std::size_t>(region.end - region.begin)));
    for (const auto& [begin, end] : writes) RequireNoResidentDepthRead_nid_no_patch(begin, static_cast<std::size_t>(end - begin), htileClear);
    for (const auto& [begin, end] : writes) StorageTexture::FlushPendingForGpuAccess(begin, static_cast<std::size_t>(end - begin), "written buffer range");
    if (addressable) {
        for (const auto& [begin, end] : reads) StorageTexture::FlushPendingForGpuAccess(begin, static_cast<std::size_t>(end - begin), "imported buffer region");
    }
    if (context.hostImportAlignment != 0) {
        auto& state = Imports();
        std::lock_guard lock(state.mutex);
        state.buildFloor = importFloor != 0 ? importFloor : state.useCounter + 1;
    }
    // Registered ranges to import from. Address-based shaders hold their lease until write-back;
    // descriptor-only uploads acquire one only when the registry changed or an import must be made
    // (a lease copies every registered range's shared_ptr under the registry lock), so the guest can
    // keep managing memory.
    GuestAllocations::Lease acquired;
    const auto importRanges = [&]() -> const GuestAllocations::Lease& {
        if (!lease.empty()) return lease;
        if (space != nullptr) return space->lease;
        if (acquired.empty()) acquired = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        return acquired;
    };
    // Sub-range mirrors were found by UploadPrepare, possibly long before this lock was taken: one
    // whose Range went meanwhile (the guest reprotected its image) is dropped as findMirror would
    // have dropped it, and the region takes the import or copy path below instead; a confirmed one
    // serves the region, so its snapshot goes. (Lease mirrors need no check: the lease pins their
    // Range.)
    for (auto& region : regions) {
        if (region.mirror == nullptr || !region.subrangeMirror) continue;
        if (region.mirror->range.expired()) {
            region.mirror = nullptr;
            region.subrangeMirror = false;
            region.pending = true;
            continue;
        }
        region.snapshot.clear();
        std::lock_guard lock(Mirrors().mutex);
        ++Mirrors().subranges;
    }
    bool importsRefreshed = false;
    if (context.hostImportAlignment != 0) {
#ifdef _WIN32
        releaseRetiredForWaitingJoins();
#endif
        auto& state = Imports();
        std::unique_lock lock(state.mutex);
        if (importsStale(context, state)) refreshImports(context, state, importRanges());
        importsRefreshed = true;
        const bool straddleJoins = joinStraddleEnabled();
        for (const auto& region : regions) {
            if (!region.pending || region.mirror != nullptr || region.direct != nullptr || sparseHeapCandidate(region)) continue;
            if (findImport(state, region.begin, region.end) != nullptr || runCovers(importRanges(), region.begin, region.end)) continue;
            static_cast<void>(importJoined(context, state, region.begin, region.end, importRanges(), straddleJoins && !region.sparse && (region.hostBacked || region.writable), &lock));
        }
    }
    if (space != nullptr && context.hostImportAlignment != 0) {
        // The space's regions were confirmed against the imports when it was built; one check that
        // none was retired since (a mirror refresh or a flush between the stages can reconcile
        // them). If one was, every region takes the per-build path below, which re-resolves each
        // pointer instead of trusting it.
        auto& state = Imports();
        std::lock_guard lock(state.mutex);
        if (importsStale(context, state)) refreshImports(context, state, importRanges());
        importsRefreshed = true;
        if (state.epoch != space->importsEpoch) {
            Spaces().dissolvedImports.fetch_add(1, std::memory_order_relaxed);
            dissolveSpace(true);
        }
    }
    // Regions the GPU copies out of their import (see Region::gpuCopy), recorded together below.
    // No recorder (tests) keeps them on the CPU path.
    auto* recorder = Recorder::Active();
    std::vector<Region*> gpuCopies;
    // One clock pair around the loop (an address-based build has ~1200 regions): the [buffers]
    // 'import lookup' is the loop less the mirror refreshes and the CPU copies, timed apart.
    const auto loopStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    std::uint64_t refreshUs = 0;
    std::uint64_t copyUs = 0;
    std::uint64_t heapsBegin = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t heapsEnd = 0;
    if (addressable && space != nullptr && !space->base.empty()) {
        heapsBegin = space->base.front().begin;
        heapsEnd = space->base.back().end;
    }
    static std::atomic<int> sparseImports{0};
    for (auto& region : regions) {
        if (!region.pending) continue;
        region.pending = false;
        const auto bytes = region.end - region.begin;
        if (region.mirror != nullptr) {
            // A writable sub-range mirror: refreshed here, where waiting for recorded work is allowed.
            // Read-only mirrors are never written back; a writable one is diffed for this sub-range
            // at write-back.
            const auto refreshStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            refreshMirror(*region.mirror, region.begin, bytes);
            if (profile) refreshUs += microsecondsSince(refreshStart);
            continue;
        }
        bool copyOnGpu = false;
        if (context.hostImportAlignment != 0) {
            auto& state = Imports();
            std::lock_guard lock(state.mutex);
            // Imports are made on demand for the registered range around each region.
            if (!importsRefreshed) {
                if (importsStale(context, state)) refreshImports(context, state, importRanges());
                importsRefreshed = true;
            }
            // An import taken by UploadPrepare (or at the lease) is still the registry's unless one
            // was dropped since.
            const HostImport* entry = region.direct != nullptr && state.epoch == importsEpoch ? region.direct : nullptr;
            region.direct = nullptr;
            if (entry == nullptr) entry = findImport(state, region.begin, region.end);
            const bool sparseRun = region.sparseHeap && region.sparse;
            if (entry == nullptr && !sparseRun) {
                entry = importAccess(context, state, region.begin, region.end, importRanges(), ImportRequester::Build);
            }
            bool runImport = false;
            static const bool sparseImport = std::getenv("APS5_NO_SPARSE_HEAP_IMPORT") == nullptr;
            if (sparseImport && entry == nullptr && sparseRun && !region.backed.empty() && region.backed.front().first == region.begin) {
                const auto committedEnd = region.backed.back().second;
                const auto neededEnd = std::min(region.end, std::max(committedEnd, std::max(region.lastView, region.begin) + 4u));
                const auto covers = [&](const HostImport* candidate) { return candidate != nullptr && candidate->base <= region.begin && candidate->base + candidate->bytes >= neededEnd; };
                entry = findImport(state, region.begin, neededEnd);
                if (entry == nullptr && runCovers(importRanges(), region.begin, neededEnd)) entry = importAllocation(context, state, region.begin, importRanges(), ImportRequester::Build, neededEnd);
                if (!covers(entry)) entry = nullptr;
                const auto& lease = importRanges();
                const auto index = leasedIndexContaining(lease, region.begin);
                if (entry == nullptr && index != lease.size() && lease[index]->address == region.begin) {
                    const auto* low = peekImport(state, region.begin, region.begin + 1);
                    const auto joinBase = low != nullptr && low->joined ? low->base : region.begin;
                    const auto joins = state.sparseRunJoins.find(joinBase);
                    const auto made = joins == state.sparseRunJoins.end() ? 0u : joins->second;
                    const auto seen = state.sparseRunEnds.find(region.begin);
                    if (seen != state.sparseRunEnds.end() && seen->second == committedEnd && made < MaxSparseRunJoins) {
                        entry = importJoined(context, state, region.begin, neededEnd, lease);
                        if (covers(entry) && ++state.sparseRunJoins[entry->base] == MaxSparseRunJoins) std::fprintf(stderr, "[gpu] the sparse heap at 0x%llx was joined into one import %u times; it is not joined again and is copied once its run outgrows the import\n", static_cast<unsigned long long>(entry->base), MaxSparseRunJoins);
                    }
                    state.sparseRunEnds[region.begin] = committedEnd;
                }
                if (!covers(entry)) entry = nullptr;
                runImport = entry != nullptr;
            }
            // A staged region (see stagingEligible) is copied out of the import even when aligned;
            // without a recorder to record the copies it binds in place like any other.
            region.residentOnly = region.residentOnly || (recorder != nullptr && stagingWindow(region, addressable) == StagingWindow::ResidentOnly);
            bool staged = recorder != nullptr && stagingEligible(region, addressable);
            if (region.residentOnly && !(staged && stageResident(region, entry, addressable))) {
                staged = false;
                unstageResident(region);
            }
            if (entry != nullptr && !staged && bindableInPlace(HostImportOffset(*entry, region.begin), addressable)) {
                if (region.residentOnly) static_cast<void>(residentUse(context, region.begin, region.end, true));
                region.direct = entry;
                region.runCut = runImport;
                if (runImport && profile) {
                    const auto count = sparseImports.fetch_add(1, std::memory_order_relaxed) + 1;
                    if (count <= 8 || count % 1000 == 0) AgcDriver::ProfilePrint_nid_no_patch("[buffers] sparse heap imported in place: 0x%llx+0x%llx, %d times\n", static_cast<unsigned long long>(region.begin), static_cast<unsigned long long>(entry->bytes), count);
                }
                region.snapshot.clear();
                // A buffer UploadPrepare made for a GPU copy is not needed: the import serves the
                // region in place (Descriptor prefers `direct`), and a kept buffer would count as copied.
                region.buffer.reset();
                region.deviceLocal = false;
            } else if (entry != nullptr && recorder != nullptr && (staged || gpuCopyEligible(region) || copyBehindGpuWork(region, true))) {
                // Misaligned in the import (or staged): the GPU copies the sub-range out of it. The
                // handle and base are taken now, under the import lock: a reconcile by the flush
                // below could retire the entry (the batch opened below keeps a retired import's
                // buffer alive).
                copyOnGpu = true;
                region.deviceLocal = staged;
                region.copySource = entry->buffer;
                const auto start = HostImportBufferStart(*entry);
                region.copySourceBase = start.guest;
                region.copySourceAddress = start.device;
            }
        }
        if (region.direct != nullptr) {
            // The GPU reads this range in place, so storage results pending in it must be stored first
            // (outside the import lock: the store may import memory itself). The whole registered heaps
            // an address-based shader maps are exempt (they hold every pending image, and such shaders
            // do not read texture memory through pointers); APS5_BDA_FLUSH=1 flushes for them too.
            static const bool bdaFlush = std::getenv("APS5_BDA_FLUSH") != nullptr;
            if (!(addressable && region.hostBacked) || bdaFlush) {
                StorageTexture::FlushPendingForGpuAccess(region.begin, static_cast<std::size_t>(bytes), "imported buffer region");
            } else {
                heapsBegin = std::min(heapsBegin, region.begin);
                heapsEnd = std::max(heapsEnd, region.end);
            }
            continue;
        }
        if (copyOnGpu) {
            // As for a direct region, storage results pending in the range reach the import before
            // the copy reads it: the flush is recorded (GPU-direct into the import) ahead of the copy
            // in the same batch. The batch is opened first so that an import the flush's own
            // reconcile retires is handed to it (retireImport keeps nothing while the recorder is
            // idle) and outlives the copy.
            recorder->OpenBatch();
            flushStorageOverViews(region.begin, region.end, "copied buffer region");
            region.gpuCopy = true;
            gpuCopies.push_back(&region);
            continue;
        }
        if (sparseHeapCandidate(region)) {
            const auto refreshStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            const bool bound = bindSparseMirror(region, importRanges());
            if (profile) refreshUs += microsecondsSince(refreshStart);
            if (bound) continue;
        }
        if (region.deviceLocal) {
            // The staging shadow UploadPrepare made cannot take the CPU copy (no host mapping): the
            // region falls back to a host buffer of its own.
            region.buffer.reset();
            region.deviceLocal = false;
        }
        if (std::find(joinKeys.begin(), joinKeys.end(), std::pair{region.begin, region.end}) != joinKeys.end()) static_cast<void>(LandResidentShadows(region.begin, static_cast<std::size_t>(bytes), ResidentLand::Unstaged, true));
        const auto copyStart = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        copyRegion(region, addressable);
        if (profile) copyUs += microsecondsSince(copyStart);
    }
    if (AgcDriver::PerformanceTrace::Recording()) {
        for (const auto& region : regions) {
            if (region.direct != nullptr) AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::HostImportBound, inPlaceEnd(region) - region.begin);
        }
    }
    if (addressable) StoreDepthExpandWrites(context);
    if (heapsEnd > heapsBegin) {
        const auto queried = static_cast<std::size_t>(heapsEnd - heapsBegin);
        residentOverlays = false;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> overlaidKeys;
        auto resident = addressStores || !shadowOverlayAllowed ? std::vector<ShadowBdaOverlay>{} : residentBdaOverlays(context, heapsBegin, heapsEnd, writes, overlaidKeys);
        {
            std::optional<ResidentJoinScope> overlaidScope;
            if (!overlaidKeys.empty()) {
                overlaidKeys.insert(overlaidKeys.end(), joinKeys.begin(), joinKeys.end());
                overlaidScope.emplace(overlaidKeys);
            }
            static_cast<void>(LandResidentShadows(heapsBegin, queried, ResidentLand::Access));
        }
        if (shadowOverlayAllowed && context.bufferDeviceAddress && UnitShadowEnabled()) {
            for (const auto* descriptorRanges : {&writes, &reads}) {
                for (const auto& [begin, end] : *descriptorRanges) {
                    const auto from = std::max(begin, heapsBegin);
                    const auto to = std::min(end, heapsEnd);
                    if (to > from) StorageTexture::PublishShadowsOnly(from, static_cast<std::size_t>(to - from), PublishScope::Whole, "address-based heaps");
                }
            }
            shadowOverlays = CollectShadowBdaOverlays(context.device, heapsBegin, queried, addressStores);
            if (recorder != nullptr) {
                for (const auto& ov : shadowOverlays) recorder->Keep(ov.slab);
            }
        } else {
            StorageTexture::PublishShadowsOnly(heapsBegin, queried, PublishScope::Whole, "address-based heaps");
        }
        for (const auto& overlay : resident) {
            if (std::any_of(shadowOverlays.begin(), shadowOverlays.end(), [&](const ShadowBdaOverlay& other) { return other.begin < overlay.end && overlay.begin < other.end; })) {
                static_cast<void>(LandResidentShadows(overlay.begin, static_cast<std::size_t>(overlay.end - overlay.begin), ResidentLand::Access));
                continue;
            }
            shadowOverlays.push_back(overlay);
            residentOverlays = true;
        }
        if (residentOverlays) std::sort(shadowOverlays.begin(), shadowOverlays.end(), [](const ShadowBdaOverlay& a, const ShadowBdaOverlay& b) { return a.begin < b.begin; });
    }
    joinScope.reset();
    landUnjoinedResidents(joinKeys);
    if (!gpuCopies.empty()) recordGpuCopies(gpuCopies, addressable, true);
    addAddressStoreSpans();
    if (!shadowOverlays.empty() && space != nullptr && writes.empty() && regions.empty()) {
        const auto digest = hashShadowOverlays(shadowOverlays);
        auto& cache = shadowTableCache();
        {
            std::lock_guard lock(cache.mutex);
            if (cache.device == context.device && cache.spaceSerial == space->serial && cache.overlayDigest == digest && cache.ranges != nullptr && cache.key.size() == shadowOverlays.size()) {
                bool match = true;
                for (std::size_t i = 0; i < shadowOverlays.size(); ++i) {
                    const auto& ov = shadowOverlays[i];
                    if (cache.key[i].begin != ov.begin || cache.key[i].end != ov.end || cache.key[i].deviceAddress != ov.deviceAddress) {
                        match = false;
                        break;
                    }
                }
                if (match) {
                    tableSerial = cache.serial;
                    tableRanges = cache.ranges;
                }
            }
        }
        if (tableRanges == nullptr) {
            auto built = std::make_shared<const std::vector<ShaderRecompiler::BdaAbi::Range>>(applyShadowOverlays(shadowOverlays, space->ranges));
            std::vector<ShadowOverlayKey> key;
            key.reserve(shadowOverlays.size());
            for (const auto& ov : shadowOverlays) key.push_back({ov.begin, ov.end, ov.deviceAddress});
            std::lock_guard lock(cache.mutex);
            if (cache.device == context.device && cache.spaceSerial == space->serial && cache.overlayDigest == digest && cache.ranges != nullptr && cache.key == key) {
                tableSerial = cache.serial;
                tableRanges = cache.ranges;
            } else {
                const auto serial = Spaces().serials.fetch_add(1, std::memory_order_relaxed) + 1;
                cache.device = context.device;
                cache.spaceSerial = space->serial;
                cache.overlayDigest = digest;
                cache.key = std::move(key);
                cache.serial = serial;
                cache.ranges = built;
                tableSerial = serial;
                tableRanges = std::move(built);
            }
        }
    }
    publishIntoMirrors();
    takeHeapReferences();
    ResidentBuffer::FlushChanged(context);
    recordHeapReferences();
    if (!profile) return;
    const auto loopUs = microsecondsSince(loopStart);
    readUs.fetch_add(refreshUs, std::memory_order_relaxed);
    importUs.fetch_add(loopUs > refreshUs + copyUs ? loopUs - refreshUs - copyUs : 0, std::memory_order_relaxed);
    const auto uploads = uploadsProfiled.fetch_add(1, std::memory_order_relaxed) + 1;
    if (uploads % 2000 == 0) {
        const auto& copies = Copies();
        AgcDriver::ProfilePrint_nid_no_patch("[buffers] %llu uploads: import lookup %.0f ms, buffer allocation %.0f ms, guest read %.0f ms; copies on the GPU: %llu regions (%.0f KiB) copied out of imports, %llu written sub-ranges (%.0f KiB) copied back, %llu staging stores by the CPU at write-back\n", static_cast<unsigned long long>(uploads), importUs.load(std::memory_order_relaxed) / 1000.0, allocateUs.load(std::memory_order_relaxed) / 1000.0, readUs.load(std::memory_order_relaxed) / 1000.0, static_cast<unsigned long long>(copies.gpuCopies.load(std::memory_order_relaxed)), copies.gpuCopyBytes.load(std::memory_order_relaxed) / 1024.0, static_cast<unsigned long long>(copies.gpuCopyBacks.load(std::memory_order_relaxed)), copies.gpuCopyBackBytes.load(std::memory_order_relaxed) / 1024.0, static_cast<unsigned long long>(copies.stagingStores.load(std::memory_order_relaxed)));
    }
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
    if (ms > 50) {
        std::uint64_t total = 0;
        std::uint64_t largest = 0;
        std::uint64_t copied = 0;
        for (const auto& region : regions) {
            total += region.end - region.begin;
            largest = std::max<std::uint64_t>(largest, region.end - region.begin);
            if (region.buffer != nullptr) copied += region.end - region.begin;
        }
        AgcDriver::ProfilePrint_nid_no_patch("[resources] guest upload of %zu regions, %.1f MiB (largest %.1f MiB, copied %.1f MiB, addressable %d) took %.0f ms to finish\n", regions.size(), total / 1048576.0, largest / 1048576.0, copied / 1048576.0, addressable ? 1 : 0, ms);
    }
    // Debug aid: APS5_TRACE_BIGBUF lists every copied region of at least 1 MiB.
    static const bool traceBig = std::getenv("APS5_TRACE_BIGBUF") != nullptr;
    if (traceBig) {
        for (const auto& region : regions) {
            if (region.buffer != nullptr && region.end - region.begin >= (1u << 20u)) std::fprintf(stderr, "[bigbuf] upload 0x%llx+0x%llx writable=%d hostBacked=%d sparse=%d addressable=%d original=%zu\n", static_cast<unsigned long long>(region.begin), static_cast<unsigned long long>(region.end - region.begin), region.writable ? 1 : 0, region.hostBacked ? 1 : 0, region.sparse ? 1 : 0, addressable ? 1 : 0, region.uploaded.size());
        }
    }
}

void GuestBufferMemory::copyRegion(Region& region, bool addressable) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    const auto bytes = region.end - region.begin;
    const bool fillable = std::any_of(fillTargets.begin(), fillTargets.end(), [&](const auto& range) { return range.first < region.end && region.begin < range.second; });
    const auto usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | (fillable ? VK_BUFFER_USAGE_TRANSFER_DST_BIT : 0u) | (addressable ? VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT : 0u);
    std::uint64_t readBytes = 0;
    bool inImport = false;
    if (profile && context.hostImportAlignment != 0) {
        auto& state = Imports();
        std::lock_guard lock(state.mutex);
        inImport = peekImport(state, region.begin, region.end) != nullptr;
    }
    const auto allocateStart = std::chrono::steady_clock::now();
    if (region.sparse && region.buffer == nullptr && (region.hostBacked || region.writable)) {
        const auto backedEnd = region.backed.empty() ? region.begin : region.backed.back().second;
        const auto viewEnd = std::max(region.lastView, region.begin) + 4u;
        constexpr std::uint64_t granule = 256;
        const auto extent = std::max(backedEnd, viewEnd) - region.begin;
        const auto end = region.begin + std::min<std::uint64_t>((extent + granule - 1) / granule * granule, bytes);
        region.bufferEnd = end < region.end ? end : 0;
    }
    const auto allocated = region.bufferEnd != 0 ? region.bufferEnd - region.begin : bytes;
    auto writtenBegin = region.end;
    auto writtenEnd = region.begin;
    if (region.writable) {
        for (const auto& [begin, end] : writes) {
            if (begin >= region.end || end <= region.begin) continue;
            writtenBegin = std::min(writtenBegin, std::max(begin, region.begin));
            writtenEnd = std::max(writtenEnd, std::min(end, region.end));
        }
    }
    const bool written = writtenBegin < writtenEnd;
    const bool cacheable = region.buffer == nullptr && (region.hostBacked || region.writable) && !written;
    std::uint64_t uploadGeneration = 0;
    if (cacheable) {
        if (auto cached = findUploaded(context, region.begin, region.sparse, region.backed, static_cast<std::size_t>(allocated), usage, uploadGeneration)) {
            bool unchanged = true;
            {
                const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::BufferUpload);
                if (GuestMemory::CurrentFlushHook() != nullptr) {
                    if (!region.sparse) {
                        GuestMemory::FlushGpuWrites(region.begin, static_cast<std::size_t>(allocated));
                    } else {
                        for (const auto& [first, last] : region.backed) GuestMemory::FlushGpuWrites(first, static_cast<std::size_t>(last - first));
                    }
                    unchanged = uploadUnchanged(region.begin, region.sparse, region.backed, static_cast<std::size_t>(allocated), uploadGeneration);
                }
            }
            if (unchanged) {
                region.buffer = std::move(cached);
                region.snapshot.clear();
                static std::atomic<std::uint64_t> hits{0}, hitBytes{0};
                const auto hit = hits.fetch_add(1, std::memory_order_relaxed) + 1;
                hitBytes.fetch_add(allocated, std::memory_order_relaxed);
                if (profile && hit % 1000 == 0) {
                    AgcDriver::ProfilePrint_nid_no_patch("[buffers] %llu upload cache hits, %.0f MiB served\n", static_cast<unsigned long long>(hit), static_cast<double>(hitBytes.load(std::memory_order_relaxed)) / 1048576.0);
                }
                return;
            }
            forgetUploaded(context, region.begin, static_cast<std::size_t>(allocated), usage);
        }
        uploadGeneration = collectUploadWrites(region.begin, region.sparse, region.backed, static_cast<std::size_t>(allocated));
        if (uploadGeneration != 0 && allocated > uploadCacheBudget()) forgetOversizedUpload(context);
    } else if (written) {
        forgetUploaded(context, region.begin, static_cast<std::size_t>(allocated), usage);
    }
    static const bool compareSparse = std::getenv("APS5_COMPARE_SPARSE_UPLOADS") != nullptr;
    const bool fullyBacked = region.backed.size() == 1 && region.backed.front().first == region.begin && region.backed.front().second == region.begin + allocated;
    std::shared_ptr<UploadCopies::Spans> sparseSpans;
    if (compareSparse && cacheable && region.sparse && !region.backed.empty() && !uploadGeneration && allocated <= uploadCacheBudget() &&
        (!addressable || (!fullyBacked && !addressWritable(region) && !WritesOverlap(region.begin, static_cast<std::size_t>(bytes))))) {
        sparseSpans = std::make_shared<UploadCopies::Spans>();
        std::shared_ptr<Buffer> cached;
        try {
            cached = refreshSparseUpload(context, {region.begin, allocated, usage}, region.backed, *sparseSpans);
        } catch (const std::runtime_error&) {
            if (std::ranges::all_of(region.backed, [](const auto& piece) { return GuestMemory::Accessible(reinterpret_cast<const void*>(piece.first), static_cast<std::size_t>(piece.second - piece.first)); })) throw;
            cached.reset();
        }
        if (cached) {
            region.buffer = std::move(cached);
            region.snapshot.clear();
            insertUploaded(context, region.begin, region.backed, allocated, usage, region.buffer, 0, std::move(sparseSpans));
            return;
        }
        observeSparseSpans(region.backed, *sparseSpans);
    }
    // A buffer made by UploadPrepare for a GPU copy that fell back here (its import went) is kept.
    const bool shared = region.buffer == nullptr && !region.hostBacked && !region.writable && !region.sparse && region.bufferEnd == 0 && region.snapshot.size() == bytes;
    bool snapshotCopied = false;
    if (shared) region.buffer = snapshotCopy(context, region.begin, region.snapshot, usage, snapshotCopied);
    else if (region.buffer == nullptr) region.buffer = std::make_shared<Buffer>(context, static_cast<std::size_t>(allocated), usage);
    const auto readStart = std::chrono::steady_clock::now();
    if (profile) allocateUs.fetch_add(microsecondsSince(allocateStart), std::memory_order_relaxed);
    // Named for the [hooksync] attribution: the reads below go through the flush hook.
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::BufferUpload);
    if (region.hostBacked || region.writable) {
        // Only ranges a descriptor may write need the copy the write-back diffs against; the
        // registered ranges of an address-based shader are read-only to it (AddressRanges).
        if (!region.sparse) {
            try {
                GuestMemory::Read(region.begin, region.buffer->Bytes());
            } catch (const std::runtime_error&) {
                if (GuestMemory::Accessible(reinterpret_cast<const void*>(region.begin), region.buffer->Bytes().size())) throw;
                GuestMemory::ReadCommitted(region.begin, region.buffer->Bytes());
                uploadGeneration = 0;
            }
            readBytes += region.buffer->Bytes().size();
            if (written) {
                const auto original = region.buffer->Bytes().subspan(static_cast<std::size_t>(writtenBegin - region.begin), static_cast<std::size_t>(writtenEnd - writtenBegin));
                region.uploaded.assign(original.begin(), original.end());
                region.uploadedBegin = writtenBegin;
            }
        } else {
            // `uploaded` holds the backed pieces back to back.
            const auto target = region.buffer->Bytes().first(static_cast<std::size_t>(allocated));
            std::size_t cursor = 0;
            for (const auto& [first, last] : region.backed) {
                const auto at = static_cast<std::size_t>(first - region.begin);
                if (at > cursor) std::memset(target.data() + cursor, 0, at - cursor);
                const auto piece = target.subspan(at, static_cast<std::size_t>(last - first));
                const auto mappings = GuestMemory::ForgetSerial();
                const bool readable = GuestMemory::Accessible(reinterpret_cast<const void*>(first), piece.size());
                GuestMemory::ReadCommitted(first, piece);
                if (!readable || (mappings & 1u) != 0u || GuestMemory::ForgetSerial() != mappings) {
                    uploadGeneration = 0;
                    sparseSpans.reset();
                }
                readBytes += piece.size();
                if (written) region.uploaded.insert(region.uploaded.end(), piece.begin(), piece.end());
                cursor = at + piece.size();
            }
            if (cursor < target.size()) std::memset(target.data() + cursor, 0, target.size() - cursor);
        }
    }
    else {
        if (!shared) std::memcpy(region.buffer->Bytes().data(), region.snapshot.data(), region.snapshot.size());
        if (!shared || snapshotCopied) readBytes += region.snapshot.size();
    }
    if (sparseSpans) insertUploaded(context, region.begin, region.backed, allocated, usage, region.buffer, 0, std::move(sparseSpans));
    AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::BufferUpload, readBytes);
    region.snapshot.clear();
    if (uploadGeneration != 0 && uploadUnchanged(region.begin, region.sparse, region.backed, static_cast<std::size_t>(allocated), uploadGeneration)) insertUploaded(context, region.begin, region.backed, static_cast<std::size_t>(allocated), usage, region.buffer, uploadGeneration);
    if (profile) readUs.fetch_add(microsecondsSince(readStart), std::memory_order_relaxed);
    if (profile) {
        static AgcDriver::Mutex reasonsMutex;
        static std::uint64_t uploads = 0, noImport = 0, noImportBytes = 0, misaligned = 0, misalignedBytes = 0, snapshotOnly = 0, snapshotBytes = 0;
        static std::uint64_t logicalBytes = 0, readTotalBytes = 0;
        static std::map<std::uint64_t, std::pair<std::uint64_t, std::uint64_t>> outside;
        std::lock_guard lock(reasonsMutex);
        const auto bufferBytes = region.buffer->Bytes().size();
        logicalBytes += bytes;
        readTotalBytes += readBytes;
        if (!region.hostBacked && !region.writable) { ++snapshotOnly; snapshotBytes += bufferBytes; }
        else if (inImport) { ++misaligned; misalignedBytes += bufferBytes; }
        else {
            ++noImport;
            noImportBytes += bufferBytes;
            auto& bucket = outside[region.begin >> 28u];
            ++bucket.first;
            bucket.second += bufferBytes;
        }
        if (++uploads % 1000 == 0) {
            AgcDriver::ProfilePrint_nid_no_patch("[buffers] %llu completed CPU-copy operations: logical spans %.0f MiB, buffer spans %.0f MiB, bytes read %.0f MiB; %llu snapshots (%.0f MiB), %llu misaligned in imports (%.0f MiB), %llu outside imports (%.0f MiB):", static_cast<unsigned long long>(uploads), logicalBytes / 1048576.0, (snapshotBytes + misalignedBytes + noImportBytes) / 1048576.0, readTotalBytes / 1048576.0, static_cast<unsigned long long>(snapshotOnly), snapshotBytes / 1048576.0, static_cast<unsigned long long>(misaligned), misalignedBytes / 1048576.0, static_cast<unsigned long long>(noImport), noImportBytes / 1048576.0);
            for (const auto& [granule, counts] : outside) AgcDriver::ProfilePrint_nid_no_patch(" 0x%llx0000000:%llu/%.0fMiB", static_cast<unsigned long long>(granule), static_cast<unsigned long long>(counts.first), counts.second / 1048576.0);
            AgcDriver::ProfilePrint_nid_no_patch("\n");
        }
    }
}

namespace {

std::atomic<std::uint64_t> changedCopySnapshotBytes{0};
std::atomic<std::uint64_t> changedCopySnapshotsMade{0};

std::shared_ptr<Buffer> changedCopySnapshot(const Context& context, std::size_t bytes, bool addressed) {
    auto buffer = stagingBuffer(context, bytes, gpuCopyUsage(context, addressed));
    if (buffer == nullptr) return nullptr;
    changedCopySnapshotBytes.fetch_add(bytes, std::memory_order_relaxed);
    changedCopySnapshotsMade.fetch_add(1, std::memory_order_relaxed);
    auto* snapshot = buffer.get();
    return std::shared_ptr<Buffer>(snapshot, [owner = std::move(buffer), bytes](Buffer*) mutable {
        owner.reset();
        changedCopySnapshotBytes.fetch_sub(bytes, std::memory_order_relaxed);
    });
}

std::shared_ptr<Buffer> hostCopySnapshot(const Context& context, std::size_t bytes, bool addressed) {
    static std::atomic<std::uint64_t> made{0};
    static std::atomic<int> reported{0};
    try {
        auto buffer = Buffer::WithinDeviceLocalHeadroom(context, bytes, gpuCopyUsage(context, addressed), copyBufferProperties(false));
        if (buffer == nullptr) {
            if (reported.fetch_add(1, std::memory_order_relaxed) < 4) std::fprintf(stderr, "[buffers] copy-back snapshot of %zu bytes refused in host memory too: its memory type is in a device-local heap within the last eighth of its budget and no host heap has room for it\n", bytes);
            return nullptr;
        }
        if (const auto count = made.fetch_add(1, std::memory_order_relaxed) + 1; std::has_single_bit(count)) std::fprintf(stderr, "[buffers] copy-back snapshot of %zu bytes made in host memory, the device-local heap had no room for it (%llu so far)\n", bytes, static_cast<unsigned long long>(count));
        changedCopySnapshotBytes.fetch_add(bytes, std::memory_order_relaxed);
        changedCopySnapshotsMade.fetch_add(1, std::memory_order_relaxed);
        auto* snapshot = buffer.get();
        return std::shared_ptr<Buffer>(snapshot, [owner = std::move(buffer), bytes](Buffer*) mutable {
            owner.reset();
            changedCopySnapshotBytes.fetch_sub(bytes, std::memory_order_relaxed);
        });
    } catch (const std::exception& error) {
        if (reported.fetch_add(1, std::memory_order_relaxed) < 4) std::fprintf(stderr, "[buffers] copy-back snapshot of %zu bytes refused in host memory too: %s\n", bytes, error.what());
        return nullptr;
    }
}

GuestTopology listGuestViews(std::uint64_t begin, std::uint64_t end) {
    constexpr std::size_t MaxViews = 32;
    std::array<std::uintptr_t, 2 * MaxViews> ranges{};
    std::size_t count = 0;
    GuestTopology topology;
    const auto bytes = static_cast<std::size_t>(end - begin);
#ifdef _WIN32
    const bool listed = GuestArena::GuestArenaAliasRanges_nid_no_patch(static_cast<std::uintptr_t>(begin), bytes, ranges.data(), MaxViews, &count, &topology.stamp);
    const bool watched = true;
#else
    const bool listed = GuestWriteWatch::GuestWriteWatchAliasRanges_nid_postfix(static_cast<std::uintptr_t>(begin), bytes, ranges.data(), MaxViews, &count, &topology.stamp);
    const bool watched = listed || count != 0 || GuestWriteWatch::GuestWriteWatchOverlaps_nid_postfix(static_cast<std::uintptr_t>(begin), bytes);
#endif
    if (!listed || count == 0) {
        topology.listing = count == MaxViews ? ViewListing::Capped : watched ? ViewListing::Refused : ViewListing::Unwatched;
        topology.stamp = 0;
        return topology;
    }
    for (std::size_t index = 0; index < count; ++index) topology.views.emplace_back(ranges[2 * index], ranges[2 * index + 1]);
    std::sort(topology.views.begin(), topology.views.end());
    std::size_t merged = 0;
    for (const auto& view : topology.views) {
        if (merged != 0 && view.first <= topology.views[merged - 1].second) {
            topology.views[merged - 1].second = std::max(topology.views[merged - 1].second, view.second);
            continue;
        }
        topology.views[merged++] = view;
    }
    topology.views.resize(merged);
    topology.listing = ViewListing::Listed;
    return topology;
}

struct GuestTopologies {
    static constexpr std::size_t MaxEntries = 4096;
    AgcDriver::Mutex mutex;
    std::map<std::pair<std::uint64_t, std::uint64_t>, std::pair<std::uint64_t, GuestTopology>> entries;
};

GuestTopologies& Topologies() {
    static GuestTopologies topologies;
    return topologies;
}

GuestTopology guestTopology(std::uint64_t begin, std::uint64_t end) {
    const auto serial = GuestAliasSerial();
    auto& topologies = Topologies();
    if (serial != 0) {
        std::lock_guard lock(topologies.mutex);
        const auto found = topologies.entries.find({begin, end});
        if (found != topologies.entries.end() && found->second.first == serial) {
            return found->second.second;
        }
    }
    auto topology = listGuestViews(begin, end);
    topology.serial = serial;
    if (serial == 0) return topology;
    std::lock_guard lock(topologies.mutex);
    if (topologies.entries.size() >= GuestTopologies::MaxEntries) topologies.entries.clear();
    topologies.entries.insert_or_assign(std::pair{begin, end}, std::pair{serial, topology});
    return topology;
}


void noteReadOverViews(Recorder& recorder, const GuestTopology& topology, std::uint64_t begin, std::uint64_t end) {
    const bool unknown = topology.listing == ViewListing::Capped || topology.listing == ViewListing::Refused;
    if (unknown || topology.serial != 0) recorder.NoteGpuCopyAliases(unknown ? 0u : topology.serial);
    recorder.NotePendingRead(begin, static_cast<std::size_t>(end - begin), Recorder::ReadKind::GpuCopy);
    for (const auto& [from, to] : topology.views) {
        if (from != begin || to != end) recorder.NotePendingRead(from, static_cast<std::size_t>(to - from), Recorder::ReadKind::GpuCopy);
    }
}

void flushStorageOverViews(std::uint64_t begin, std::uint64_t end, const char* reason) {
    const auto topology = guestTopology(begin, end);
    if (topology.listing != ViewListing::Listed) {
        StorageTexture::FlushPending(begin, static_cast<std::size_t>(end - begin), nullptr, reason);
        if (topology.listing == ViewListing::Unwatched) return;
        constexpr auto entireSpace = std::numeric_limits<std::size_t>::max();
        auto pending = LiveShadowedRanges(0u, entireSpace, PublishScope::Whole);
        for (auto& range : pending) range.second -= range.first;
        StorageTexture::AppendPendingRanges(0u, entireSpace, pending);
        std::ranges::sort(pending);
        pending.erase(std::unique(pending.begin(), pending.end()), pending.end());
        for (const auto& [address, bytes] : pending) {
            if (begin <= address && address + bytes <= end) continue;
            const auto candidates = guestTopology(address, address + bytes);
            if (candidates.listing == ViewListing::Unwatched) continue;
            if (candidates.listing == ViewListing::Listed && std::ranges::none_of(candidates.views, [&](const auto& view) { return view.first < end && begin < view.second; })) continue;
            StorageTexture::FlushPending(address, static_cast<std::size_t>(bytes), nullptr, reason);
        }
        return;
    }
    for (const auto& [from, to] : topology.views) StorageTexture::FlushPending(from, static_cast<std::size_t>(to - from), nullptr, reason);
}

GuestViews partsBeside(const GuestViews& views, std::uint64_t begin, std::uint64_t end) {
    GuestViews parts;
    for (const auto& [from, to] : views) {
        if (from < begin) parts.emplace_back(from, std::min(to, begin));
        if (to > end) parts.emplace_back(std::max(from, end), to);
    }
    return parts;
}

std::optional<std::uint64_t> collectEveryView(std::uint64_t begin, std::uint64_t end) {
    const auto topology = guestTopology(begin, end);
    if (topology.listing != ViewListing::Listed) return std::nullopt;
    auto views = partsBeside(topology.views, begin, end);
    if (views.empty()) return std::nullopt;
    views.emplace_back(begin, end);
    for (const auto& [from, to] : views) static_cast<void>(GuestMemory::CollectWrites(from, static_cast<std::size_t>(to - from)));
    return GuestMemory::TrackerGeneration();
}

bool otherViewsUnchanged(const GuestTopology& topology, std::uint64_t begin, std::uint64_t end, std::uint64_t generation) {
    for (const auto& [from, to] : partsBeside(topology.views, begin, end)) {
        const auto bytes = static_cast<std::size_t>(to - from);
        static_cast<void>(GuestMemory::CollectWrites(from, bytes));
        if (!GuestMemory::UnchangedSince(from, bytes, generation)) return false;
    }
    return true;
}

std::uint64_t newestViewNote(const Recorder& recorder, const GuestViews& views) {
    std::uint64_t newest = 0;
    for (const auto& [from, to] : views) newest = std::max(newest, recorder.NewestWriteNote(from, static_cast<std::size_t>(to - from)));
    return newest;
}

bool writesOtherView(const GuestViews& views, std::uint64_t begin, std::uint64_t end, std::span<const std::pair<std::uint64_t, std::uint64_t>> written) {
    for (const auto& [from, to] : partsBeside(views, begin, end)) {
        if (std::ranges::any_of(written, [&](const auto& range) { return range.first < to && from < range.second; })) return true;
    }
    return false;
}

bool carriedShadowsEnabled() {
    static const bool enabled = std::getenv("APS5_NO_CARRIED_SHADOWS") == nullptr;
    return enabled;
}


struct CarriedShadow;
using CarriedMap = std::map<std::pair<std::uint64_t, std::uint64_t>, CarriedShadow>;
using CarriedRecency = std::list<CarriedMap::iterator>;

struct CarriedShadow {
    std::shared_ptr<Buffer> buffer;
    VkDevice device = VK_NULL_HANDLE;
    std::uint64_t recorderId = 0;
    std::uint64_t importSerial = 0;
    std::uint64_t note = 0;
    std::uint64_t generation = 0;
    std::uint64_t aliasGeneration = 0;
    GuestTopology topology;
    CarriedRecency::iterator recent{};
};

struct CarriedShadows {
    static constexpr std::size_t MaxEntries = 1024;
    static constexpr std::uint64_t MaxBytes = std::uint64_t{512} << 20u;
    AgcDriver::Mutex mutex;
    CarriedMap entries;
    CarriedRecency recency;
    std::uint64_t bytes = 0;
};

CarriedShadows& Carried() {
    static CarriedShadows shadows;
    return shadows;
}

void clearCarriedShadows(VkDevice device) {
    auto& shadows = Carried();
    std::lock_guard lock(shadows.mutex);
    for (auto entry = shadows.entries.begin(); entry != shadows.entries.end();) {
        if (entry->second.device != device) {
            ++entry;
            continue;
        }
        shadows.bytes -= entry->first.second - entry->first.first;
        shadows.recency.erase(entry->second.recent);
        entry = shadows.entries.erase(entry);
    }
}

CarriedShadow takeCarriedShadow(const Context& context, const Recorder& recorder, std::uint64_t begin, std::uint64_t end) {
    if (!carriedShadowsEnabled()) return {};
    auto& shadows = Carried();
    CarriedShadow shadow;
    {
        std::lock_guard lock(shadows.mutex);
        const auto found = shadows.entries.find({begin, end});
        if (found == shadows.entries.end()) return {};
        shadow = std::move(found->second);
        shadows.bytes -= end - begin;
        shadows.recency.erase(shadow.recent);
        shadows.entries.erase(found);
    }
    const auto bytes = static_cast<std::size_t>(end - begin);
    if (shadow.device != context.device || shadow.recorderId != recorder.Id() || shadow.note == 0) return {};
    const auto topology = guestTopology(begin, end);
    if (topology.listing != ViewListing::Listed) {
        return {};
    }
    if (topology != shadow.topology) {
        return {};
    }
    if (newestViewNote(recorder, topology.views) != shadow.note) {
        return {};
    }
    if (shadow.importSerial == 0 || HostImportSerial(context, begin, bytes, false) != shadow.importSerial) {
        return {};
    }
    const auto acceptedGeneration = GuestMemory::TrackerGeneration();
    static_cast<void>(GuestMemory::CollectWrites(begin, bytes));
    if (!GuestMemory::UnchangedSince(begin, bytes, shadow.generation)) {
        return {};
    }
    if (!otherViewsUnchanged(topology, begin, end, shadow.aliasGeneration)) {
        return {};
    }
    shadow.aliasGeneration = acceptedGeneration;
    return shadow;
}


struct StagedCopyBack {
    const std::shared_ptr<Buffer>& buffer;
    const std::shared_ptr<Buffer>& snapshot;
    VkBuffer copySource;
    std::uint64_t copySourceBase;
    VkDeviceAddress copySourceAddress;
    std::uint64_t begin;
    std::uint64_t end;
};

void recordStagedCopyBack(const Context& context, Recorder& recorder, VkCommandBuffer commands, const StagedCopyBack& staged, std::uint64_t from, std::uint64_t to) {
    auto whole = from;
    auto wholeEnd = to;
    const bool addressed = addressedChangedCopyBacks(context);
    if (staged.snapshot != nullptr && (addressed ? staged.copySourceAddress != 0 : staged.copySource != VK_NULL_HANDLE) && staged.begin % 4u == 0 && staged.copySourceBase % 4u == 0) {
        const auto alignedFrom = (from + 3u) & ~std::uint64_t{3};
        const auto alignedTo = to & ~std::uint64_t{3};
        static const bool traceDivergence = std::getenv("APS5_TRACE_COPY_BACK") != nullptr;
        std::shared_ptr<Buffer> counter;
        if (traceDivergence && alignedFrom < alignedTo) {
            counter = std::make_shared<Buffer>(context, 16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | (addressed ? VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT : 0u));
            std::memset(counter->Bytes().data(), 0, 16);
        }
        const auto dwords = static_cast<std::uint32_t>((alignedTo - alignedFrom) / 4u);
        const auto recordChanged = [&] {
            if (addressed) return recorder.RecordChangedCopy(commands, staged.buffer->DeviceAddress() + (alignedFrom - staged.begin), staged.snapshot->DeviceAddress() + (alignedFrom - staged.begin), staged.copySourceAddress + (alignedFrom - staged.copySourceBase), dwords, counter != nullptr ? counter->DeviceAddress() : 0);
            return recorder.RecordBoundChangedCopy(commands, {staged.buffer->Handle(), alignedFrom - staged.begin}, {staged.snapshot->Handle(), alignedFrom - staged.begin}, {staged.copySource, alignedFrom - staged.copySourceBase}, dwords, counter != nullptr ? counter->Handle() : VK_NULL_HANDLE);
        };
        if (alignedFrom < alignedTo && recordChanged()) {
            if (counter != nullptr) {
                recorder.Keep(counter);
                recorder.OnComplete([counter, alignedFrom, alignedTo, regionBegin = staged.begin, regionEnd = staged.end] {
                    std::uint32_t diverged = 0;
                    std::memcpy(&diverged, counter->Bytes().data(), sizeof(diverged));
                    static const bool alwaysCopy = std::getenv("APS5_CHANGED_COPY_ALWAYS") != nullptr;
                    if (diverged != 0) std::fprintf(stderr, "[copy-back] 0x%llx+0x%llx (region 0x%llx+0x%llx): %u dwords where the shader and the CPU changed the same bytes; %s\n", static_cast<unsigned long long>(alignedFrom), static_cast<unsigned long long>(alignedTo - alignedFrom), static_cast<unsigned long long>(regionBegin), static_cast<unsigned long long>(regionEnd - regionBegin), diverged, alwaysCopy ? "the shader's bytes were stored (APS5_CHANGED_COPY_ALWAYS)" : "the CPU's bytes were kept");
                });
            }
            if (from < alignedFrom) CopyBuffer(context, commands, staged.buffer->Handle(), from - staged.begin, staged.copySource, from - staged.copySourceBase, alignedFrom - from);
            if (alignedTo < to) CopyBuffer(context, commands, staged.buffer->Handle(), alignedTo - staged.begin, staged.copySource, alignedTo - staged.copySourceBase, to - alignedTo);
            whole = wholeEnd;
            recorder.Keep(staged.snapshot);
        }
    }
    if (whole < wholeEnd) CopyBuffer(context, commands, staged.buffer->Handle(), whole - staged.begin, staged.copySource, whole - staged.copySourceBase, wholeEnd - whole);
    recorder.Keep(staged.buffer);
}

struct ResidentShadow : std::enable_shared_from_this<ResidentShadow> {
    struct CopyIn {
        std::uint64_t note = 0;
        std::uint64_t generation = 0;
        std::uint64_t forgetStamp = 0;
        std::uint64_t topologyStamp = 0;
        std::uint64_t importSerial = 0;
        std::vector<std::byte> host;
    };
    struct ClosedProof {
        std::uint64_t changes = 0;
        std::uint64_t generation = 0;
        std::uint64_t reachSerial = 0;
        bool operator==(const ClosedProof&) const = default;
    };
    struct CopyBack {
        std::shared_ptr<Buffer> snapshot;
        VkBuffer source = VK_NULL_HANDLE;
        std::uint64_t sourceBase = 0;
        VkDeviceAddress sourceAddress = 0;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> owed;
        std::weak_ptr<void> passEnd;
        std::optional<Context> context;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> reach;
        std::uint64_t reachSerial = 0;
        bool reachUnknown = false;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> filtered;
        bool counted = false;
        bool trapped = false;
        bool landing = false;
        std::uint64_t trapRelease = 0;
        std::uint64_t trapGeneration = 0;
        ClosedProof closed;
    };
    bool promoted = false;
    VkDevice device = VK_NULL_HANDLE;
    std::uint64_t recorderId = 0;
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    std::shared_ptr<Buffer> buffer;
    bool boundInWindow = true;
    CopyIn in;
    CopyBack back;
    std::shared_ptr<DeferredResident> deferred;
};

using Range = std::pair<std::uint64_t, std::uint64_t>;

struct SharedBuffer {
    std::weak_ptr<Buffer> buffer;
    VkDevice device = VK_NULL_HANDLE;
    VkBufferUsageFlags usage = 0;
};

struct Registry {
    static constexpr std::size_t MaxEntries = 256;
    static constexpr std::uint64_t MaxBytes = std::uint64_t{256} << 20u;
    AgcDriver::Mutex mutex;
    std::map<Range, std::shared_ptr<ResidentShadow>> entries;
    std::vector<std::shared_ptr<ResidentShadow>> detached;
    std::vector<std::shared_ptr<ResidentShadow>> live;
    std::map<Range, SharedBuffer> shared;
    std::vector<Range> aliasing;
    std::map<std::uint64_t, std::pair<std::uint64_t, Range>> unlistedLandings;
    std::uint64_t unlistedSerial = 0;
    VkDevice promotedDevice = VK_NULL_HANDLE;
    std::map<Range, std::uint32_t> heat;
    std::uint64_t promoted = 0, bound = 0, skipped = 0, skippedBytes = 0, copied = 0, invalidated = 0, refusedAliased = 0;
    std::chrono::steady_clock::time_point reported = std::chrono::steady_clock::now();
};

Registry& Shadows() {
    static auto* registry = new Registry;
    return *registry;
}

class OwedFilter {
public:
    void Add(const std::vector<Range>& ranges, std::uint32_t delta) {
        for (const auto& [begin, end] : ranges) {
            for (std::uint64_t granule = begin >> GranuleBits, probes = 0; granule <= (end - 1) >> GranuleBits && probes < Slots; ++granule, ++probes) counts[granule % Slots].fetch_add(delta, std::memory_order_release);
        }
    }

    bool MayOverlap(std::uint64_t address, std::uint64_t end) const {
        if (end <= address) return false;
        const auto first = address >> GranuleBits;
        const auto last = (end - 1) >> GranuleBits;
        if (last - first >= MaxProbes) return true;
        for (auto granule = first; granule <= last; ++granule) {
            if (counts[granule % Slots].load(std::memory_order_acquire) != 0) return true;
        }
        return false;
    }

private:
    static constexpr unsigned GranuleBits = 20;
    static constexpr std::uint64_t Slots = 4096;
    static constexpr std::uint64_t MaxProbes = 64;
    std::array<std::atomic<std::uint32_t>, Slots> counts{};
};

constexpr std::size_t ResidentLimit = 32;
constexpr std::uint32_t ResidentPromoteAfter = 8;
constexpr std::uint32_t ResidentRefused = std::numeric_limits<std::uint32_t>::max();
constexpr std::uint64_t ResidentShadowMaxBytes = std::uint64_t{16} << 20;
ResidentCopyHook residentCopyHook = nullptr;

std::atomic<std::uint64_t> passShadowsJoined{0};
std::atomic<std::uint64_t> passShadowsDeferred{0};
std::atomic<std::uint64_t> passShadowsLanded{0};
std::atomic<std::uint64_t> passShadowsShared{0};
std::atomic<std::uint64_t> owedShadows{0};
OwedFilter owedFilter;
std::atomic<std::uint64_t> owedReachSerial{0};
constexpr std::uint64_t MixedReachSerial = std::numeric_limits<std::uint64_t>::max();
std::atomic<std::size_t> entryCap{Registry::MaxEntries};
std::array<std::atomic<std::uint64_t>, 6> landedBy{};
std::atomic<std::uint64_t> trappedShadows{0};
std::atomic<std::uint64_t> trapsLive{0};
std::atomic<std::uint64_t> lostShadows{0};
std::atomic<std::uint64_t> unlistedInFlight{0};
std::atomic<std::size_t> landFailures{0};
std::atomic<std::size_t> landListFailures{0};
thread_local const std::vector<Range>* joinExemptKeys = nullptr;

struct PromotedTotals {
    std::size_t count = 0;
    std::uint64_t bytes = 0;
    std::uint64_t host = 0;
};

PromotedTotals promotedTotals(const Registry& registry) {
    PromotedTotals totals;
    for (const auto& [range, shadow] : registry.entries) {
        if (!shadow->promoted) continue;
        ++totals.count;
        totals.bytes += range.second - range.first;
        totals.host += shadow->in.host.size();
    }
    return totals;
}

void reportDeferred() {
    static ResidentDeferStatistics last;
    const auto now = ResidentDeferCounts();
    std::fprintf(stderr, "[resident-defer] (10 s) uses: %llu current, %llu copied in whole, %llu by blocks (%.1f MiB in), %llu not deferred; copy-backs: %llu (%.1f MiB), %llu dropped; late accesses %llu\n", static_cast<unsigned long long>(now.current - last.current), static_cast<unsigned long long>(now.whole - last.whole), static_cast<unsigned long long>(now.partial - last.partial), (now.copiedBytes - last.copiedBytes) / 1048576.0, static_cast<unsigned long long>(now.direct - last.direct), static_cast<unsigned long long>(now.landed - last.landed), (now.landedBytes - last.landedBytes) / 1048576.0, static_cast<unsigned long long>(now.dropped - last.dropped), static_cast<unsigned long long>(now.late - last.late));
    last = now;
}

void reportPromoted(Registry& registry) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    const auto now = std::chrono::steady_clock::now();
    if (now - registry.reported < std::chrono::seconds(10)) return;
    registry.reported = now;
    const auto totals = promotedTotals(registry);
    if (profile) std::fprintf(stderr, "[resident-ranges] (10 s) %zu resident (%.1f MiB device, %.1f MiB shadow), %llu promoted, %llu refused as aliased, %llu bound by builds, copy-ins %llu skipped (%.1f MiB) / %llu made, %llu invalidated by other stamps\n", totals.count, totals.bytes / 1048576.0, totals.host / 1048576.0, static_cast<unsigned long long>(registry.promoted), static_cast<unsigned long long>(registry.refusedAliased), static_cast<unsigned long long>(registry.bound), static_cast<unsigned long long>(registry.skipped), registry.skippedBytes / 1048576.0, static_cast<unsigned long long>(registry.copied), static_cast<unsigned long long>(registry.invalidated));
    if (profile && ResidentDeferEnabled()) reportDeferred();
    registry.promoted = registry.refusedAliased = registry.bound = registry.skipped = registry.skippedBytes = registry.copied = registry.invalidated = 0;
    registry.heat.clear();
    std::erase_if(registry.entries, [](const auto& entry) { return entry.second->promoted && !entry.second->boundInWindow; });
    for (const auto& [range, shadow] : registry.entries) shadow->boundInWindow = false;
}

std::shared_ptr<ResidentShadow> findPromoted(Registry& registry, std::uint64_t begin, std::uint64_t end, const Buffer* buffer) {
    const auto found = registry.entries.find({begin, end});
    if (found == registry.entries.end() || !found->second->promoted || found->second->buffer.get() != buffer) return nullptr;
    return found->second;
}

void dropCopyIn(ResidentShadow& shadow) {
    shadow.in.generation = 0;
    shadow.in.note = 0;
    shadow.in.host.clear();
}

void detach(Registry& registry, const std::shared_ptr<ResidentShadow>& shadow) {
    std::erase_if(registry.detached, [](const auto& entry) { return !entry->back.counted && !entry->back.trapped; });
    if ((shadow->back.counted || shadow->back.trapped) && std::find(registry.detached.begin(), registry.detached.end(), shadow) == registry.detached.end()) registry.detached.push_back(shadow);
}

void forget(Registry& registry, const std::shared_ptr<ResidentShadow>& shadow) {
    const auto found = registry.entries.find({shadow->begin, shadow->end});
    if (found == registry.entries.end() || found->second != shadow) return;
    detach(registry, shadow);
    registry.entries.erase(found);
}

bool copyInCurrent(Registry& registry, const std::shared_ptr<ResidentShadow>& shadow, const Recorder& recorder, bool pendingWriter) {
    const auto begin = shadow->begin;
    const auto bytes = static_cast<std::size_t>(shadow->end - begin);
    auto& in = shadow->in;
    if (const auto forget = GuestMemory::ForgetStamp(begin, bytes); in.forgetStamp != forget) {
        ++registry.invalidated;
        in.forgetStamp = forget;
        dropCopyIn(*shadow);
        return false;
    }
    if (const auto topology = guestTopology(begin, shadow->end); topology.stamp != in.topologyStamp || !singleGuestView(topology, begin, shadow->end)) {
        ++registry.invalidated;
        forget(registry, shadow);
        return false;
    }
    if (pendingWriter && (shadow->recorderId != recorder.Id() || recorder.NewestWriteNote(begin, bytes) != in.note)) {
        ++registry.invalidated;
        dropCopyIn(*shadow);
        return false;
    }
    if (in.generation == 0) {
        if (in.host.empty()) return false;
        if (in.host.size() != bytes || std::memcmp(in.host.data(), reinterpret_cast<const void*>(static_cast<std::uintptr_t>(begin)), bytes) != 0) {
            ++registry.invalidated;
            in.host.clear();
            in.note = 0;
            return false;
        }
    } else {
        static_cast<void>(GuestMemory::CollectWrites(begin, bytes));
        if (!GuestMemory::UnchangedSince(begin, bytes, in.generation)) {
            ++registry.invalidated;
            in.generation = 0;
            in.note = 0;
            return false;
        }
    }
    ++registry.skipped;
    registry.skippedBytes += bytes;
    return true;
}

template <typename Visit>
void forEachTracked(const Registry& registry, Visit&& visit) {
    for (const auto& [range, shadow] : registry.entries) {
        if (!shadow->promoted) visit(shadow);
    }
    for (const auto& shadow : registry.detached) {
        const auto listed = registry.entries.find({shadow->begin, shadow->end});
        if (listed == registry.entries.end() || listed->second != shadow) visit(shadow);
    }
}

template <typename Test>
bool anyLive(const Registry& registry, Test&& test) {
    return std::any_of(registry.live.begin(), registry.live.end(), [&](const std::shared_ptr<ResidentShadow>& shadow) { return test(*shadow); });
}

void retrack(ResidentShadow& shadow) {
    auto& registry = Shadows();
    const auto wanted = !shadow.back.counted ? std::vector<Range>{} : shadow.back.reachUnknown ? std::vector<Range>{{0, std::numeric_limits<std::uint64_t>::max()}} : shadow.back.reach;
    if (wanted != shadow.back.filtered) {
        owedFilter.Add(wanted, 1u);
        owedFilter.Add(shadow.back.filtered, ~0u);
        shadow.back.filtered = wanted;
    }
    std::optional<std::uint64_t> common;
    const auto note = [&](const ResidentShadow& other) {
        if (other.back.counted) common = !common.has_value() || *common == other.back.reachSerial ? other.back.reachSerial : MixedReachSerial;
    };
    const auto listed = std::find_if(registry.live.begin(), registry.live.end(), [&](const auto& entry) { return entry.get() == &shadow; });
    for (const auto& entry : registry.live) note(*entry);
    if (listed == registry.live.end()) note(shadow);
    if (common.has_value()) owedReachSerial.store(*common, std::memory_order_release);
    const bool live = shadow.back.counted || shadow.back.trapped;
    if (live && listed == registry.live.end()) registry.live.push_back(shadow.shared_from_this());
    else if (!live && listed != registry.live.end()) registry.live.erase(listed);
}

bool mayBeOwed(std::uint64_t address, std::uint64_t end) {
    const auto serial = GuestAliasSerial();
    if (serial != 0 && serial != owedReachSerial.load(std::memory_order_acquire)) return true;
    return owedFilter.MayOverlap(address, end);
}

void uncount(ResidentShadow& shadow) {
    if (!shadow.back.counted) return;
    shadow.back.counted = false;
    owedShadows.fetch_sub(1, std::memory_order_acq_rel);
    retrack(shadow);
}

void releaseTrap(ResidentShadow& shadow) {
    if (!std::exchange(shadow.back.trapped, false)) return;
    trapsLive.fetch_sub(1, std::memory_order_acq_rel);
#ifdef _WIN32
    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(static_cast<std::uintptr_t>(shadow.begin), static_cast<std::size_t>(shadow.end - shadow.begin));
#endif
    retrack(shadow);
}

void drop(ResidentShadow& shadow) {
    uncount(shadow);
    releaseTrap(shadow);
    shadow.back.owed.clear();
    lostShadows.fetch_add(1, std::memory_order_relaxed);
}

bool reachOverlaps(const ResidentShadow& shadow, std::uint64_t address, std::uint64_t end) {
    return shadow.back.reachUnknown || std::any_of(shadow.back.reach.begin(), shadow.back.reach.end(), [&](const auto& range) { return range.first < end && address < range.second; });
}

bool joinExempt(const ResidentShadow& shadow) {
    const auto* keys = joinExemptKeys;
    return keys != nullptr && std::find(keys->begin(), keys->end(), Range{shadow.begin, shadow.end}) != keys->end();
}

void assignReach(ResidentShadow& shadow, const GuestTopology& topology) {
    shadow.back.reachSerial = topology.serial;
    shadow.back.reachUnknown = topology.listing == ViewListing::Capped || topology.listing == ViewListing::Refused;
    if (!shadow.back.reachUnknown || shadow.back.reach.empty()) {
        shadow.back.reach.assign(1, {shadow.begin, shadow.end});
        for (const auto& view : topology.views) {
            if (view != Range{shadow.begin, shadow.end}) shadow.back.reach.push_back(view);
        }
    }
    retrack(shadow);
}

void refreshReach() {
    const auto serial = GuestAliasSerial();
    if (serial == 0) return;
    std::vector<std::shared_ptr<ResidentShadow>> stale;
    auto& registry = Shadows();
    {
        std::lock_guard lock(registry.mutex);
        for (const auto& shadow : registry.live) {
            if (shadow->back.counted && shadow->back.reachSerial != serial) stale.push_back(shadow);
        }
    }
    for (const auto& shadow : stale) {
        const auto topology = guestTopology(shadow->begin, shadow->end);
        std::lock_guard lock(registry.mutex);
        if (shadow->back.counted && shadow->back.reachSerial != serial) assignReach(*shadow, topology);
    }
}

std::vector<std::shared_ptr<ResidentShadow>> owedOver(std::uint64_t address, std::uint64_t end, bool honourExempt) {
    std::vector<std::shared_ptr<ResidentShadow>> found;
    if (owedShadows.load(std::memory_order_acquire) == 0 || !mayBeOwed(address, end)) return found;
    refreshReach();
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    for (const auto& shadow : registry.live) {
        if (shadow->back.counted && reachOverlaps(*shadow, address, end) && !(honourExempt && joinExempt(*shadow))) found.push_back(shadow);
    }
    const auto order = [&](const std::shared_ptr<ResidentShadow>& shadow) {
        const auto listed = registry.entries.find({shadow->begin, shadow->end});
        return std::tuple{listed == registry.entries.end() || listed->second != shadow, shadow->begin, shadow->end};
    };
    std::sort(found.begin(), found.end(), [&](const auto& left, const auto& right) { return order(left) < order(right); });
    return found;
}

void reportPassStaging() {
    static std::atomic<std::int64_t> reported{0};
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto last = reported.load();
    if (nowMs - last < 10000 || !reported.compare_exchange_strong(last, nowMs)) return;
    AgcDriver::ProfilePrint_nid_no_patch("[buffers] pass staging: %llu uses joined a resident shadow, %llu armed one, %llu copy-backs landed at a pass end, %llu builds bound a shared shadow\n", static_cast<unsigned long long>(passShadowsJoined.load()), static_cast<unsigned long long>(passShadowsDeferred.load()), static_cast<unsigned long long>(passShadowsLanded.load()), static_cast<unsigned long long>(passShadowsShared.load()));
    if (!RuntimeSwitches::Set(RuntimeSwitch::ResidentStaging)) return;
    const auto landed = [](ResidentLand cause) { return static_cast<unsigned long long>(landedBy[static_cast<std::size_t>(cause)].load(std::memory_order_relaxed)); };
    AgcDriver::ProfilePrint_nid_no_patch("[buffers] resident staging: %llu shadows owed; copied back at a CPU access %llu, at a label %llu, for a use that could not join %llu, past the cap %llu, at an import retire %llu, for an unstaged use %llu; %llu kept owed behind a read trap, %llu dropped without copy-back\n", static_cast<unsigned long long>(owedShadows.load()), landed(ResidentLand::Access), landed(ResidentLand::Label), landed(ResidentLand::Refused), landed(ResidentLand::Evicted), landed(ResidentLand::Retired), landed(ResidentLand::Unstaged), static_cast<unsigned long long>(trappedShadows.load()), static_cast<unsigned long long>(lostShadows.load()));
}

void recordOwedCopyBack(const Context& context, Recorder& recorder, const StagedCopyBack& staged, std::span<const std::pair<std::uint64_t, std::uint64_t>> owed, const BarrierMask& leading) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    VkAccessFlags covered = 0;
    VkPipelineStageFlags coveredStages = 0;
    const auto commands = recorder.Commands(PassBreak::WriteBack, &covered, &coveredStages);
    const auto timing = recorder.BeginGpuTiming(StagingCopyBackKey);
    if (!Recorder::ElideCovered(Recorder::CommandClass::StagingOut, leading, covered, coveredStages)) {
        RecordMemoryBarrier(context, commands, leading.srcStage, leading.dstStage, leading.srcAccess, leading.dstAccess);
        Recorder::CountBarriers(Recorder::CommandClass::StagingOut);
    }
    std::uint64_t copiedBytes = 0;
    for (const auto& [from, to] : owed) {
        recordStagedCopyBack(context, recorder, commands, staged, from, to);
        copiedBytes += to - from;
        AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::StagingCopyBack, to - from);
        if (profile) {
            Copies().gpuCopyBacks.fetch_add(1, std::memory_order_relaxed);
            Copies().gpuCopyBackBytes.fetch_add(to - from, std::memory_order_relaxed);
            Copies().stagedOutBytes.fetch_add(to - from, std::memory_order_relaxed);
        }
    }
    if (landFailures.load(std::memory_order_acquire) != 0) {
        landFailures.fetch_sub(1, std::memory_order_acq_rel);
        throw std::runtime_error("a resident shadow copy-back failed (injected by a test)");
    }
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
    Recorder::CountBarriers(Recorder::CommandClass::StagingOut);
    for (const auto& [from, to] : owed) CopyBuffer(context, commands, staged.buffer->Handle(), from - staged.begin, staged.snapshot->Handle(), from - staged.begin, to - from);
    recorder.Keep(staged.snapshot);
    if (Recorder::BarrierValidate()) recorder.NoteAccess(Recorder::CommandClass::StagingOut, Recorder::Access{{}, owed, {}, VK_PIPELINE_STAGE_TRANSFER_BIT});
    constexpr VkAccessFlags copiedAccess = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_HOST_READ_BIT;
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT, copiedAccess);
    Recorder::CountBarriers(Recorder::CommandClass::StagingOut);
    recorder.MarkCovered(copiedAccess);
    recorder.EndGpuTiming(timing, copiedBytes);
}

void recordCopyBack(const Context& context, ResidentShadow& shadow, Recorder& recorder) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    const auto owed = std::move(shadow.back.owed);
    shadow.back.owed.clear();
    shadow.back.passEnd.reset();
    if (owed.empty()) return;
    constexpr BarrierMask leading{VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT};
    recordOwedCopyBack(context, recorder, StagedCopyBack{shadow.buffer, shadow.back.snapshot, shadow.back.source, shadow.back.sourceBase, shadow.back.sourceAddress, shadow.begin, shadow.end}, owed, leading);
    passShadowsLanded.fetch_add(1, std::memory_order_relaxed);
    if (profile) reportPassStaging();
}

void addOwedRange(std::vector<Range>& ranges, std::uint64_t begin, std::uint64_t end) {
    ranges.emplace_back(begin, end);
    std::sort(ranges.begin(), ranges.end());
    std::size_t out = 0;
    for (std::size_t index = 0; index < ranges.size(); ++index) {
        const auto range = ranges[index];
        if (out != 0 && range.first <= ranges[out - 1].second) ranges[out - 1].second = std::max(ranges[out - 1].second, range.second);
        else ranges[out++] = range;
    }
    ranges.resize(out);
}

void releaseLandedTrap(ResidentShadow& shadow, std::uint64_t release) {
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    if (shadow.back.trapRelease != release || shadow.back.counted || shadow.back.landing) return;
    releaseTrap(shadow);
    std::erase_if(registry.detached, [](const auto& entry) { return !entry->back.counted && !entry->back.trapped; });
}

void releaseTrapAfterCopyBack(const std::shared_ptr<ResidentShadow>& shadow, Recorder& recorder) {
    std::uint64_t release = 0;
    {
        std::lock_guard lock(Shadows().mutex);
        if (!shadow->back.trapped || shadow->back.counted || shadow->back.landing) return;
        release = ++shadow->back.trapRelease;
    }
    const auto action = [shadow, release] { releaseLandedTrap(*shadow, release); };
    recorder.OnDiscard(action);
    recorder.OnComplete(action);
}

std::vector<Range> landList(const std::vector<Range>& ranges) {
    if (landListFailures.load(std::memory_order_acquire) != 0) {
        landListFailures.fetch_sub(1, std::memory_order_acq_rel);
        throw std::bad_alloc();
    }
    return ranges;
}

void oweAgain(const std::shared_ptr<ResidentShadow>& shadow, const std::vector<Range>& owed) {
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    for (const auto& [from, to] : owed) addOwedRange(shadow->back.owed, from, to);
    dropCopyIn(*shadow);
    if (!shadow->back.counted) {
        shadow->back.counted = true;
        retrack(*shadow);
        owedShadows.fetch_add(1, std::memory_order_acq_rel);
    }
    const auto listed = registry.entries.find({shadow->begin, shadow->end});
    if ((listed == registry.entries.end() || listed->second != shadow) && std::find(registry.detached.begin(), registry.detached.end(), shadow) == registry.detached.end()) registry.detached.push_back(shadow);
}

void holdUnlistedLanding(const ResidentShadow& shadow, Recorder& recorder) {
    std::uint64_t token = 0;
    {
        auto& registry = Shadows();
        std::lock_guard lock(registry.mutex);
        token = ++registry.unlistedSerial;
        registry.unlistedLandings.emplace(token, std::pair{recorder.Id(), Range{shadow.begin, shadow.end}});
        unlistedInFlight.fetch_add(1, std::memory_order_acq_rel);
    }
    const auto action = [token] {
        auto& registry = Shadows();
        std::lock_guard lock(registry.mutex);
        if (registry.unlistedLandings.erase(token) != 0) unlistedInFlight.fetch_sub(1, std::memory_order_acq_rel);
    };
    recorder.OnDiscard(action);
    recorder.OnComplete(action);
}

void addUnlistedLandings(const Recorder& recorder, std::vector<Range>& ranges) {
    if (unlistedInFlight.load(std::memory_order_acquire) == 0) return;
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    for (const auto& [token, landing] : registry.unlistedLandings) {
        if (landing.first == recorder.Id()) ranges.push_back(landing.second);
    }
}

bool ownedElsewhere(const ResidentShadow& shadow, VkDevice device, const Recorder* recorder) {
    return (device != VK_NULL_HANDLE && shadow.device != device) || (recorder != nullptr && shadow.device != recorder->Device());
}

bool land(const std::shared_ptr<ResidentShadow>& shadow, Recorder& recorder, ResidentLand cause) {
    std::vector<Range> views;
    std::vector<Range> owed;
    bool unlisted = false;
    {
        std::lock_guard lock(Shadows().mutex);
        if (!shadow->back.counted || shadow->back.landing) return false;
        if (!shadow->back.context.has_value() || shadow->device != recorder.Device() || shadow->recorderId != recorder.Id()) {
            drop(*shadow);
            return false;
        }
        owed = landList(shadow->back.owed);
        unlisted = shadow->back.reachUnknown;
        for (const auto& view : shadow->back.reach) {
            if (view != Range{shadow->begin, shadow->end}) views.push_back(view);
        }
        shadow->back.landing = true;
    }
    const auto bytes = static_cast<std::size_t>(shadow->end - shadow->begin);
    static_cast<void>(GuestMemory::CollectWrites(shadow->begin, bytes));
    const bool unchanged = GuestMemory::UnchangedSince(shadow->begin, bytes, shadow->in.generation);
    if (residentCopyHook != nullptr) residentCopyHook(shadow->begin, shadow->end, false);
    try {
        recordCopyBack(*shadow->back.context, *shadow, recorder);
        if (!owed.empty()) {
            recorder.NotePendingWrites(owed);
            for (const auto& [from, to] : owed) GuestMemory::MarkWritten(from, static_cast<std::size_t>(to - from));
            if (!views.empty()) {
                recorder.NotePendingWrites(views);
                for (const auto& [from, to] : views) GuestMemory::MarkWritten(from, static_cast<std::size_t>(to - from));
            }
        }
        const auto settle = [&] {
            std::lock_guard lock(Shadows().mutex);
            if (!owed.empty() && unchanged && GuestMemory::UnchangedSinceCollected(shadow->begin, bytes, shadow->in.generation)) {
                shadow->in.generation = GuestMemory::TrackerGeneration();
                shadow->in.forgetStamp = GuestMemory::ForgetStamp(shadow->begin, bytes);
                shadow->in.note = recorder.NewestWriteNote(shadow->begin, bytes);
            } else if (!owed.empty()) {
                dropCopyIn(*shadow);
            }
            shadow->back.landing = false;
            uncount(*shadow);
        };
        if (owed.empty()) settle();
        else recorder.ChangeUndoneOnDiscard(settle, [shadow, owed] { oweAgain(shadow, owed); });
    } catch (...) {
        std::lock_guard lock(Shadows().mutex);
        for (const auto& [from, to] : owed) addOwedRange(shadow->back.owed, from, to);
        shadow->back.landing = false;
        throw;
    }
    releaseTrapAfterCopyBack(shadow, recorder);
    if (owed.empty()) return false;
    if (unlisted) holdUnlistedLanding(*shadow, recorder);
    landedBy[static_cast<std::size_t>(cause)].fetch_add(1, std::memory_order_relaxed);
    return true;
}

std::pair<std::uint64_t, std::uint64_t> trapPages(std::uint64_t begin, std::uint64_t end) {
    constexpr std::uint64_t TrapPage = 4096;
    return {begin & ~(TrapPage - 1), (end + TrapPage - 1) & ~(TrapPage - 1)};
}

bool trapPagesClosed(ResidentShadow& shadow) {
#ifdef _WIN32
    ResidentShadow::ClosedProof proof{GuestWriteWatch::GuestWriteWatchReadTrapChanges_nid_postfix(), GuestWriteWatch::GuestWriteWatchReadTrapGeneration_nid_postfix(), 0};
    {
        std::lock_guard lock(Shadows().mutex);
        proof.reachSerial = shadow.back.reachSerial;
    }
    if (proof == shadow.back.closed) return true;
    const auto [first, last] = trapPages(shadow.begin, shadow.end);
    std::uint64_t closed = 0;
    GuestWriteWatch::GuestWriteWatchReadTraps_nid_postfix(static_cast<std::uintptr_t>(shadow.begin), static_cast<std::size_t>(shadow.end - shadow.begin), +[](void* context, std::uintptr_t begin, std::uintptr_t end) { *static_cast<std::uint64_t*>(context) += end - begin; }, &closed);
    if (closed != last - first) return false;
    shadow.back.closed = proof;
    return true;
#else
    static_cast<void>(shadow);
    return true;
#endif
}

bool pagesOverlap(Range left, Range right) {
    const auto [leftFirst, leftLast] = trapPages(left.first, left.second);
    const auto [rightFirst, rightLast] = trapPages(right.first, right.second);
    return leftFirst < rightLast && rightFirst < leftLast;
}

std::optional<Range> aliasSpan(std::uint64_t base, std::uint64_t bytes) {
#ifdef _WIN32
    std::uintptr_t start = 0;
    std::uintptr_t stop = 0;
    if (!GuestArena::GuestArenaResidentSpan_nid_postfix(static_cast<std::uintptr_t>(base), static_cast<std::size_t>(bytes), &start, &stop)) return std::nullopt;
    return Range{std::min<std::uint64_t>(base, start), std::max<std::uint64_t>(base + bytes, stop)};
#else
    static_cast<void>(base);
    static_cast<void>(bytes);
    return std::nullopt;
#endif
}

void promotedOn(Registry& registry, VkDevice device) {
    if (registry.promotedDevice == device) return;
    std::erase_if(registry.entries, [](const auto& entry) { return entry.second->promoted; });
    registry.heat.clear();
    registry.promotedDevice = device;
}

bool residentUse(const Context& context, std::uint64_t begin, std::uint64_t end, bool count) {
    if (RuntimeSwitches::Set(RuntimeSwitch::NoResidentRanges)) return false;
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    promotedOn(registry, context.device);
    if (count) reportPromoted(registry);
    const Range key{begin, end};
    if (const auto found = registry.entries.find(key); found != registry.entries.end() && found->second->promoted) return true;
    if (!count) {
        const auto found = registry.heat.find(key);
        return found != registry.heat.end() && found->second >= ResidentPromoteAfter && found->second != ResidentRefused;
    }
    auto& heat = registry.heat[key];
    if (heat < ResidentPromoteAfter) ++heat;
    return heat >= ResidentPromoteAfter && heat != ResidentRefused;
}

bool residentHolds(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer) {
    if (RuntimeSwitches::Set(RuntimeSwitch::NoResidentRanges)) return false;
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    const auto shadow = findPromoted(registry, begin, end, buffer.get());
    if (shadow == nullptr) return false;
    shadow->boundInWindow = true;
    return true;
}

void residentRefuse(std::uint64_t begin, std::uint64_t end) {
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    const Range key{begin, end};
    if (const auto found = registry.entries.find(key); found != registry.entries.end() && found->second->promoted) forget(registry, found->second);
    registry.heat[key] = ResidentRefused;
}

std::shared_ptr<Buffer> residentBuffer(const Context& context, std::uint64_t begin, std::uint64_t end, bool only) {
    if (RuntimeSwitches::Set(RuntimeSwitch::NoResidentRanges) || end - begin < ResidentMinBytes || end - begin > (only ? residentWrittenMax() : ResidentShadowMaxBytes)) return nullptr;
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    promotedOn(registry, context.device);
    reportPromoted(registry);
    const auto forget = GuestMemory::ForgetStamp(begin, static_cast<std::size_t>(end - begin));
    const Range key{begin, end};
    if (const auto found = registry.entries.find(key); found != registry.entries.end()) {
        if (!found->second->promoted) return nullptr;
        if (found->second->in.forgetStamp == forget || found->second->deferred != nullptr) {
            ++registry.bound;
            found->second->boundInWindow = true;
            return found->second->buffer;
        }
        registry.entries.erase(found);
    }
    auto& heat = registry.heat[key];
    if (heat < ResidentPromoteAfter) ++heat;
    if (heat < ResidentPromoteAfter || (only && heat == ResidentRefused)) return nullptr;
    const auto refuse = [&]() -> std::shared_ptr<Buffer> {
        if (only) heat = ResidentRefused;
        return nullptr;
    };
    const auto totals = promotedTotals(registry);
    if (totals.count >= ResidentLimit || totals.bytes + (end - begin) > context.memoryPolicy.residentBudget) return refuse();
    const auto topology = guestTopology(begin, end);
    if (!singleGuestView(topology, begin, end)) {
        ++registry.refusedAliased;
        return refuse();
    }
    auto buffer = stagingBuffer(context, static_cast<std::size_t>(end - begin), gpuCopyUsage(context, true), !only);
    if (buffer == nullptr) return refuse();
    auto shadow = std::make_shared<ResidentShadow>();
    shadow->promoted = true;
    shadow->device = context.device;
    shadow->begin = begin;
    shadow->end = end;
    shadow->buffer = buffer;
    shadow->in.forgetStamp = forget;
    shadow->in.topologyStamp = topology.stamp;
    registry.entries[key] = std::move(shadow);
    ++registry.promoted;
    ++registry.bound;
    return buffer;
}

bool residentCurrent(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer, const Recorder& recorder, bool pendingWriter) {
    if (RuntimeSwitches::Set(RuntimeSwitch::NoResidentRanges)) return false;
    auto& registry = Shadows();
    {
        std::lock_guard lock(registry.mutex);
        reportPromoted(registry);
        const auto shadow = findPromoted(registry, begin, end, buffer.get());
        if (shadow == nullptr || !copyInCurrent(registry, shadow, recorder, pendingWriter)) return false;
    }
    if (residentCopyHook != nullptr) residentCopyHook(begin, end, false);
    return true;
}

void residentCopied(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer) {
    {
        auto& registry = Shadows();
        std::lock_guard lock(registry.mutex);
        if (const auto shadow = findPromoted(registry, begin, end, buffer.get())) {
            ++registry.copied;
            const auto bytes = static_cast<std::size_t>(end - begin);
            auto& in = shadow->in;
            in.generation = GuestMemory::CollectWrites(begin, bytes);
            if (in.generation != 0 || bytes > ResidentShadowMaxBytes) {
                in.host.clear();
                in.host.shrink_to_fit();
            } else {
                const auto* guest = reinterpret_cast<const std::byte*>(static_cast<std::uintptr_t>(begin));
                in.host.assign(guest, guest + bytes);
            }
        }
    }
    if (residentCopyHook != nullptr) residentCopyHook(begin, end, true);
}

void residentStagedWrite(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer, std::uint64_t generation) {
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    const auto shadow = findPromoted(registry, begin, end, buffer.get());
    if (shadow == nullptr || shadow->in.generation == 0) return;
    if (!GuestMemory::CpuUnchangedSinceLastCollect(begin, static_cast<std::size_t>(end - begin), shadow->in.generation)) {
        dropCopyIn(*shadow);
        ++registry.invalidated;
        return;
    }
    shadow->in.generation = std::max(shadow->in.generation, generation);
}

bool residentShadowed(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer) {
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    const auto shadow = findPromoted(registry, begin, end, buffer.get());
    return shadow != nullptr && shadow->in.generation == 0 && !shadow->in.host.empty();
}

void residentCopiedBack(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer, std::uint64_t from, Buffer& readback) {
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    const auto shadow = findPromoted(registry, begin, end, buffer.get());
    if (shadow == nullptr || shadow->in.host.size() != end - begin) return;
    const auto bytes = readback.Bytes();
    std::memcpy(shadow->in.host.data() + (from - begin), bytes.data(), bytes.size());
}

bool residentOwedOn(VkDevice device, VkBuffer buffer) {
    if (owedShadows.load(std::memory_order_acquire) == 0) return false;
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    return anyLive(registry, [&](const ResidentShadow& shadow) { return shadow.back.counted && shadow.device == device && shadow.back.source == buffer; });
}

void landResidentForRetire(VkDevice device, VkBuffer buffer, const std::function<bool(std::uint64_t, std::uint64_t)>& registered) {
    if (owedShadows.load(std::memory_order_acquire) == 0) return;
    std::vector<std::shared_ptr<ResidentShadow>> owed;
    {
        auto& registry = Shadows();
        std::lock_guard lock(registry.mutex);
        for (const auto& shadow : registry.live) {
            if (shadow->back.counted && shadow->device == device && shadow->back.source == buffer) owed.push_back(shadow);
        }
    }
    auto* recorder = GuestMemory::GpuMutex().HeldByThisThread() && !Recorder::InCompletion() ? Recorder::Active() : nullptr;
    for (const auto& shadow : owed) {
        if (recorder != nullptr && registered(shadow->begin, shadow->end) && land(shadow, *recorder, ResidentLand::Retired)) continue;
        std::lock_guard lock(Shadows().mutex);
        if (shadow->back.counted) drop(*shadow);
    }
}

std::vector<ShadowBdaOverlay> residentBdaOverlays(const Context& context, std::uint64_t begin, std::uint64_t end, std::span<const Range> written, std::vector<Range>& keys) {
    std::vector<ShadowBdaOverlay> overlays;
    auto* recorder = Recorder::Active();
    if (recorder == nullptr || !context.bufferDeviceAddress || !RuntimeSwitches::Set(RuntimeSwitch::ResidentStaging)) return overlays;
    auto owed = owedOver(begin, end, false);
    std::sort(owed.begin(), owed.end(), [](const auto& left, const auto& right) { return left->begin < right->begin; });
    std::uint64_t covered = 0;
    for (const auto& shadow : owed) {
        if (shadow->begin < begin || shadow->end > end || shadow->begin < covered) continue;
        if (shadow->device != context.device || shadow->recorderId != recorder->Id() || shadow->buffer == nullptr || !shadow->buffer->HasDeviceAddress() || shadow->back.sourceAddress == 0) continue;
        if (std::any_of(written.begin(), written.end(), [&](const auto& range) { return range.first < shadow->end && shadow->begin < range.second; })) continue;
        const auto bytes = static_cast<std::size_t>(shadow->end - shadow->begin);
        if (AnyShadowedOverlaps(shadow->begin, bytes) || StorageTexture::AnyPendingOverlaps(std::array<Range, 1>{{{shadow->begin, shadow->end}}})) continue;
        if (shadow->in.importSerial == 0 || HostImportSerial(context, shadow->begin, bytes, false) != shadow->in.importSerial) continue;
        static_cast<void>(GuestMemory::CollectWrites(shadow->begin, bytes));
        if (!GuestMemory::UnchangedSince(shadow->begin, bytes, shadow->in.generation)) continue;
        {
            std::lock_guard lock(Shadows().mutex);
            if (!shadow->back.counted || shadow->back.reachUnknown || shadow->back.reach.size() != 1 || shadow->back.reach.front() != Range{shadow->begin, shadow->end}) continue;
        }
        recorder->Keep(shadow->buffer);
        noteReadOverViews(*recorder, guestTopology(shadow->begin, shadow->end), shadow->begin, shadow->end);
        overlays.push_back({shadow->begin, shadow->end, shadow->buffer->DeviceAddress(), shadow->back.sourceBase, shadow->back.sourceAddress, 0, nullptr, nullptr});
        keys.emplace_back(shadow->begin, shadow->end);
        covered = shadow->end;
    }
    return overlays;
}

std::shared_ptr<Buffer> sharedStagingBuffer(const Context& context, std::uint64_t begin, std::uint64_t end, VkBufferUsageFlags usage) {
    auto& registry = Shadows();
    const Range key{begin, end};
    const auto live = [&]() -> std::shared_ptr<Buffer> {
        const auto found = registry.shared.find(key);
        if (found == registry.shared.end() || found->second.device != context.device || found->second.usage != usage) return nullptr;
        return found->second.buffer.lock();
    };
    {
        std::lock_guard lock(registry.mutex);
        if (auto buffer = live()) {
            passShadowsShared.fetch_add(1, std::memory_order_relaxed);
            return buffer;
        }
    }
    auto made = stagingBuffer(context, static_cast<std::size_t>(end - begin), usage);
    if (made == nullptr) return nullptr;
    std::lock_guard lock(registry.mutex);
    if (auto buffer = live()) {
        passShadowsShared.fetch_add(1, std::memory_order_relaxed);
        return buffer;
    }
    std::erase_if(registry.shared, [](const auto& entry) { return entry.second.buffer.expired(); });
    registry.shared[key] = SharedBuffer{made, context.device, usage};
    return made;
}

std::shared_ptr<ResidentShadow> currentPassShadow(const Context& context, const Recorder& recorder, std::uint64_t begin, std::uint64_t end, const Buffer& buffer, VkBuffer copySource, std::uint64_t copySourceBase) {
    const auto bytes = static_cast<std::size_t>(end - begin);
    const auto importSerial = HostImportSerial(context, begin, bytes, false);
    const bool pendingWriter = recorder.NewestWriteNote(begin, bytes) != 0;
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    const auto found = registry.entries.find({begin, end});
    if (found == registry.entries.end() || found->second->promoted) return nullptr;
    const auto shadow = found->second;
    if (shadow->device != context.device || shadow->recorderId != recorder.Id() || shadow->buffer == nullptr || shadow->back.snapshot == nullptr || shadow->buffer->Handle() != buffer.Handle()) return nullptr;
    if (shadow->back.source != copySource || shadow->back.sourceBase != copySourceBase) return nullptr;
    if (!shadow->back.owed.empty() && shadow->back.passEnd.expired() && !shadow->back.counted) return nullptr;
    if (shadow->in.importSerial == 0 || importSerial != shadow->in.importSerial) return nullptr;
    return copyInCurrent(registry, shadow, recorder, pendingWriter) ? shadow : nullptr;
}

void forgetPassShadow(std::uint64_t begin, std::uint64_t end) {
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    const auto found = registry.entries.find(Range{begin, end});
    if (found != registry.entries.end() && !found->second->promoted) forget(registry, found->second);
}

std::shared_ptr<ResidentShadow> keepPassShadow(const Context& context, Recorder& recorder, const StagedCopyBack& kept) {
    auto shadow = std::make_shared<ResidentShadow>();
    shadow->device = context.device;
    shadow->recorderId = recorder.Id();
    shadow->begin = kept.begin;
    shadow->end = kept.end;
    shadow->buffer = kept.buffer;
    shadow->back.snapshot = kept.snapshot;
    shadow->back.source = kept.copySource;
    shadow->back.sourceBase = kept.copySourceBase;
    shadow->back.sourceAddress = kept.copySourceAddress;
    std::vector<std::shared_ptr<ResidentShadow>> evicted;
    {
        auto& registry = Shadows();
        std::lock_guard lock(registry.mutex);
        auto& slot = registry.entries[{shadow->begin, shadow->end}];
        if (slot != nullptr && slot != shadow) {
            if (slot->back.counted) evicted.push_back(slot);
            detach(registry, slot);
        }
        slot = shadow;
        std::size_t shared = 0;
        std::uint64_t bytes = 0;
        for (const auto& [range, entry] : registry.entries) {
            if (entry->promoted) continue;
            ++shared;
            bytes += 2u * (range.second - range.first);
        }
        if (shared > std::min(Registry::MaxEntries, entryCap.load(std::memory_order_relaxed)) || bytes > Registry::MaxBytes) {
            for (auto entry = registry.entries.begin(); entry != registry.entries.end();) {
                if (entry->second == shadow || entry->second->promoted) {
                    ++entry;
                    continue;
                }
                if (entry->second->back.counted) evicted.push_back(entry->second);
                detach(registry, entry->second);
                entry = registry.entries.erase(entry);
            }
        }
    }
    for (const auto& entry : evicted) static_cast<void>(land(entry, recorder, ResidentLand::Evicted));
    passShadowsDeferred.fetch_add(1, std::memory_order_relaxed);
    return shadow;
}

void settlePassShadow(Recorder& recorder, const Context& context, const std::shared_ptr<ResidentShadow>& shadow, bool resident) {
    const auto topology = resident && !shadow->back.owed.empty() ? guestTopology(shadow->begin, shadow->end) : GuestTopology{};
    if (topology.listing == ViewListing::Listed) {
        std::lock_guard lock(Shadows().mutex);
        shadow->back.context = context;
        assignReach(*shadow, topology);
        if (shadow->back.counted) return;
        shadow->back.counted = true;
        retrack(*shadow);
        owedShadows.fetch_add(1, std::memory_order_acq_rel);
        return;
    }
    {
        std::lock_guard lock(Shadows().mutex);
        uncount(*shadow);
    }
    if (!shadow->back.passEnd.expired()) return;
    if (!recorder.RenderPassOpen()) {
        recordCopyBack(context, *shadow, recorder);
        releaseTrapAfterCopyBack(shadow, recorder);
        return;
    }
    const auto token = std::make_shared<int>(0);
    shadow->back.passEnd = token;
    recorder.AfterRenderPass([context, shadow, token](Recorder& after) {
        static_cast<void>(token);
        recordCopyBack(context, *shadow, after);
        releaseTrapAfterCopyBack(shadow, after);
    });
}

void notePassShadow(ResidentShadow& shadow, const Context& context, const Recorder& recorder) {
    const auto bytes = static_cast<std::size_t>(shadow.end - shadow.begin);
    const auto importSerial = HostImportSerial(context, shadow.begin, bytes, false);
    const auto topologyStamp = guestTopology(shadow.begin, shadow.end).stamp;
    std::lock_guard lock(Shadows().mutex);
    auto& in = shadow.in;
    in.importSerial = importSerial;
    in.topologyStamp = topologyStamp;
    in.forgetStamp = GuestMemory::ForgetStamp(shadow.begin, bytes);
    in.note = recorder.NewestWriteNote(shadow.begin, bytes);
    in.generation = in.generation == 0 ? GuestMemory::CollectWrites(shadow.begin, bytes) : GuestMemory::TrackerGeneration();
}

ResidentAliasFence::ResidentAliasFence(std::uint64_t base, std::uint64_t bytes) {
    if (!RuntimeSwitches::Set(RuntimeSwitch::ResidentStaging) && owedShadows.load(std::memory_order_acquire) == 0 && trapsLive.load(std::memory_order_acquire) == 0) return;
    const auto widened = aliasSpan(base, bytes);
    if (!widened.has_value()) return;
    span = *widened;
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    if (anyLive(registry, [&](const ResidentShadow& shadow) { return shadow.back.trapped && pagesOverlap({shadow.begin, shadow.end}, span); })) {
        held = false;
        return;
    }
    registry.aliasing.push_back(span);
    registered = true;
}

ResidentAliasFence::~ResidentAliasFence() {
    if (!registered) return;
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    const auto found = std::find(registry.aliasing.begin(), registry.aliasing.end(), span);
    if (found != registry.aliasing.end()) registry.aliasing.erase(found);
}

}

namespace {

constexpr std::uint64_t StaleBlockBytes = 65536;

std::atomic<std::uint32_t> injectedLandingFailures{0};

std::shared_ptr<DeferredResident> deferredResident(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer) {
    if (RuntimeSwitches::Set(RuntimeSwitch::NoResidentRanges)) return nullptr;
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    reportPromoted(registry);
    const auto shadow = findPromoted(registry, begin, end, buffer.get());
    if (shadow == nullptr) return nullptr;
    shadow->in.generation = 0;
    shadow->in.host.clear();
    shadow->in.note = 0;
    shadow->boundInWindow = true;
    return shadow->deferred;
}

std::shared_ptr<Buffer> deferredBaseline(std::uint64_t begin, std::uint64_t end) {
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    const auto found = registry.entries.find({begin, end});
    return found != registry.entries.end() && found->second->deferred != nullptr ? found->second->deferred->baseline : nullptr;
}

std::shared_ptr<Buffer> adoptBaseline(const Context& context, std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer, const std::shared_ptr<Buffer>& snapshot) {
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    const auto shadow = findPromoted(registry, begin, end, buffer.get());
    if (shadow == nullptr) return snapshot;
    auto& deferred = shadow->deferred;
    if (deferred == nullptr) {
        deferred = std::make_shared<DeferredResident>();
        deferred->context = context;
        deferred->begin = begin;
        deferred->end = end;
        deferred->buffer = buffer;
        deferred->baseline = snapshot;
    }
    return deferred->baseline;
}

void countDeferredUse(const DeferredResident& state, const ResidentOwed::Decision& decision, std::uint64_t copiedBytes, bool invalidated) {
    const bool copied = copiedBytes != 0;
    {
        auto& registry = Shadows();
        std::lock_guard lock(registry.mutex);
        if (invalidated) ++registry.invalidated;
        if (copied) ++registry.copied;
        else {
            ++registry.skipped;
            registry.skippedBytes += state.end - state.begin;
        }
    }
    auto& counters = Defers();
    counters.copiedBytes.fetch_add(copiedBytes, std::memory_order_relaxed);
    if (copied) {
        (decision.action == ResidentOwed::Action::Blocks ? counters.partial : counters.whole).fetch_add(1, std::memory_order_relaxed);
        AgcDriver::PerformanceTrace::Amount(CopyInScopes[static_cast<std::size_t>(decision.reason)], 1);
    } else {
        counters.current.fetch_add(1, std::memory_order_relaxed);
        AgcDriver::PerformanceTrace::Amount("Graphics.ResidentDefer.Current", 1);
    }
    if (residentCopyHook != nullptr) residentCopyHook(state.begin, state.end, copied);
}

std::uint64_t addStaleBlocks(const DeferredResident& state, std::uint64_t since, ResidentOwed::Ranges& stale) {
    ResidentOwed::Ranges changed;
    const auto generation = GuestMemory::ChangedSince(state.begin, static_cast<std::size_t>(state.end - state.begin), since, changed);
    if (generation == 0) return 0;
    std::vector<GuestMemory::UnchangedQuery> rest;
    for (const auto& [from, to] : ResidentOwed::Outside(changed, state.begin, state.end)) rest.push_back({from, static_cast<std::size_t>(to - from), since});
    if (!rest.empty() && !GuestMemory::UnchangedSinceAll(rest)) return 0;
    for (const auto& [from, to] : changed) ResidentOwed::Add(stale, from, to);
    return generation;
}

void trackDeferredBatch(Recorder& recorder, const std::shared_ptr<DeferredResident>& state) {
    recorder.OpenBatch();
    if (state->trackedRecorder == recorder.Id() && state->trackedBatch == recorder.OpenSerial()) return;
    recorder.OnDiscard([state, id = recorder.Id()] {
        if (state->trackedRecorder != id) return;
        state->trackedRecorder = 0;
        state->trackedBatch = 0;
        state->valid = false;
        if (Owed().Drop([&](const DeferredLedger::Entry& entry) { return entry.state == state; }) == 0) return;
        Defers().dropped.fetch_add(1, std::memory_order_relaxed);
        AgcDriver::PerformanceTrace::Amount("Graphics.ResidentDefer.Dropped", 1);
    });
    state->trackedRecorder = recorder.Id();
    state->trackedBatch = recorder.OpenSerial();
}

void landDeferred(Recorder& recorder, const DeferredLedger::Entry& entry, ResidentOwed::Landing reason) {
    const auto& state = *entry.state;
    if (injectedLandingFailures.load(std::memory_order_relaxed) != 0 && injectedLandingFailures.fetch_sub(1, std::memory_order_relaxed) != 0) throw std::runtime_error("resident copy-back: injected failure");
    constexpr BarrierMask leading{VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
    recordOwedCopyBack(state.context, recorder, StagedCopyBack{state.buffer, state.baseline, state.copySource, state.copySourceBase, state.copySourceAddress, state.begin, state.end}, entry.owed, leading);
    Defers().landed.fetch_add(1, std::memory_order_relaxed);
    Defers().landedBytes.fetch_add(ResidentOwed::Bytes(entry.owed), std::memory_order_relaxed);
    AgcDriver::PerformanceTrace::Amount(LandingScopes[static_cast<std::size_t>(reason)], 1);
}

template<typename TSelected>
bool landSelected(Recorder& recorder, ResidentOwed::Landing reason, const TSelected& selected) {
    auto entries = Owed().Take([&](const DeferredLedger::Entry& entry) { return entry.state->recorderId == recorder.Id() && selected(entry); });
    std::exception_ptr failure;
    for (auto& entry : entries) {
        try {
            landDeferred(recorder, entry, reason);
        } catch (...) {
            Owed().Restore(std::move(entry));
            if (failure == nullptr) failure = std::current_exception();
        }
    }
    if (failure != nullptr) std::rethrow_exception(failure);
    return !entries.empty();
}

void copyDeferredIn(Recorder& recorder, const DeferredResident& state, std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    const auto& context = state.context;
    VkAccessFlags covered = 0;
    VkPipelineStageFlags coveredStages = 0;
    const auto commands = recorder.Commands(PassBreak::Upload, &covered, &coveredStages);
    const auto timing = recorder.BeginGpuTiming(StagingCopyInKey);
    if (Recorder::BarrierValidate()) recorder.NoteAccess(Recorder::CommandClass::StagingIn, Recorder::Access{ranges, {}, {}, VK_PIPELINE_STAGE_TRANSFER_BIT});
    constexpr auto& leading = StagedBufferCopyBarrier;
    if (!Recorder::ElideCovered(Recorder::CommandClass::StagingIn, leading, covered, coveredStages)) {
        RecordMemoryBarrier(context, commands, leading.srcStage, leading.dstStage, leading.srcAccess, leading.dstAccess);
        Recorder::CountBarriers(Recorder::CommandClass::StagingIn);
    }
    for (const auto& [from, to] : ranges) CopyBuffer(context, commands, state.copySource, from - state.copySourceBase, state.buffer->Handle(), from - state.begin, to - from);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    for (const auto& [from, to] : ranges) CopyBuffer(context, commands, state.buffer->Handle(), from - state.begin, state.baseline->Handle(), from - state.begin, to - from);
    constexpr VkAccessFlags stagedAccess = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_UNIFORM_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, stagedAccess);
    Recorder::CountBarriers(Recorder::CommandClass::StagingIn, 2);
    recorder.MarkCovered(stagedAccess);
    const auto bytes = ResidentOwed::Bytes(ranges);
    recorder.EndGpuTiming(timing, bytes);
    AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::StagingCopyIn, bytes);
    for (const auto& [from, to] : ranges) noteReadOverViews(recorder, guestTopology(from, to), from, to);
    if (!profile) return;
    Copies().gpuCopies.fetch_add(1, std::memory_order_relaxed);
    Copies().gpuCopyBytes.fetch_add(bytes, std::memory_order_relaxed);
    Copies().staged.fetch_add(1, std::memory_order_relaxed);
    Copies().stagedInBytes.fetch_add(bytes, std::memory_order_relaxed);
    reportStaging();
}

}

bool ResidentDeferEnabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("APS5_RESIDENT_DEFER");
        return value != nullptr && value[0] != '\0' && std::strcmp(value, "0") != 0;
    }();
    return enabled;
}

bool ResidentOwedAny() {
    return ResidentDeferEnabled() && Owed().Any();
}

void LandResidentOwed(Recorder& recorder, std::uint64_t address, std::size_t bytes, ResidentOwed::Landing reason) {
    if (!ResidentOwedAny()) return;
    const auto end = bytes > std::numeric_limits<std::uint64_t>::max() - address ? std::numeric_limits<std::uint64_t>::max() : address + bytes;
    static_cast<void>(landSelected(recorder, reason, [&, mapping = GuestAliasSerial()](const DeferredLedger::Entry& entry) { return DeferredLedger::Touches(entry, address, end, mapping); }));
}

bool LandResidentOwedTouching(Recorder& recorder, const std::function<bool(std::uint64_t, std::uint64_t)>& touches, bool all, std::span<const ResidentOwed::Key> own, ResidentOwed::Landing reason) {
    if (!ResidentOwedAny()) return false;
    return landSelected(recorder, reason, [&, mapping = GuestAliasSerial()](const DeferredLedger::Entry& entry) {
        if (all) return true;
        if (DeferredLedger::Owns(own, entry)) return false;
        return entry.mapping != mapping || std::any_of(entry.owed.begin(), entry.owed.end(), [&](const auto& range) { return touches(range.first, range.second); });
    });
}

void LandAllResidentOwed(Recorder& recorder, ResidentOwed::Landing reason) {
    if (!ResidentOwedAny()) return;
    static_cast<void>(landSelected(recorder, reason, [](const DeferredLedger::Entry&) { return true; }));
}

void NoteResidentLateAccess(const Recorder& recorder, std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges, std::span<const ResidentOwed::Key> own) {
    if (!ResidentOwedAny()) return;
    const auto mapping = GuestAliasSerial();
    for (const auto& range : ranges) {
        if (!Owed().Has([&](const DeferredLedger::Entry& entry) { return entry.state->recorderId == recorder.Id() && DeferredLedger::Touches(entry, range.first, range.second, mapping) && !DeferredLedger::Owns(own, entry); })) continue;
        AgcDriver::PerformanceTrace::Amount("Graphics.ResidentDefer.Late", 1);
        if (Defers().late.fetch_add(1, std::memory_order_relaxed) < 8) std::fprintf(stderr, "[resident-defer] GPU work over 0x%llx+0x%llx was recorded before the results owed to it landed\n", static_cast<unsigned long long>(range.first), static_cast<unsigned long long>(range.second - range.first));
    }
}

ResidentDeferStatistics ResidentDeferCounts() {
    const auto& counters = Defers();
    return {Owed().Size(), counters.current.load(), counters.whole.load(), counters.partial.load(), counters.copiedBytes.load(), counters.direct.load(), counters.landed.load(), counters.landedBytes.load(), counters.late.load(), counters.dropped.load()};
}

void FailNextResidentLandingsForTests(std::uint32_t count) {
    injectedLandingFailures.store(count, std::memory_order_relaxed);
}

std::vector<ResidentOwed::Key> GuestBufferMemory::ResidentOwnerKeys() const {
    std::vector<ResidentOwed::Key> keys;
    if (!residentDefer) return keys;
    for (const auto& region : regions) {
        if (region.deferBack && region.buffer != nullptr) keys.push_back({region.begin, region.end, region.buffer.get()});
    }
    return keys;
}

bool GuestBufferMemory::ResidentUseUnfinished() const {
    return residentDefer && std::any_of(regions.begin(), regions.end(), [](const Region& region) {
        const auto* state = region.deferBack ? static_cast<const DeferredResident*>(region.deferred.get()) : nullptr;
        return state != nullptr && (!state->valid || state->unfinished);
    });
}

bool GuestBufferMemory::useDeferredResident(Recorder& recorder, Region& region) {
    region.deferBack = false;
    region.deferred.reset();
    if (!region.residentOnly || !region.deviceLocal || !region.resident || region.buffer == nullptr) return false;
    const auto refuse = [] {
        Defers().direct.fetch_add(1, std::memory_order_relaxed);
        AgcDriver::PerformanceTrace::Amount("Graphics.ResidentDefer.Direct", 1);
        return false;
    };
    const bool addressed = addressedChangedCopyBacks(context);
    const auto bytes = static_cast<std::size_t>(region.end - region.begin);
    const bool wholeDwords = std::all_of(writes.begin(), writes.end(), [&](const auto& range) { return range.second <= region.begin || range.first >= region.end || (std::max(range.first, region.begin) % 4u == 0 && std::min(range.second, region.end) % 4u == 0); });
    if (!recorder.ChangedCopyReady(addressed) || !wholeDwords || region.begin % 4u != 0 || region.copySourceBase % 4u != 0 || (addressed ? region.copySourceAddress == 0 : region.copySource == VK_NULL_HANDLE)) return refuse();
    const auto state = deferredResident(region.begin, region.end, region.buffer);
    if (state == nullptr || state->baseline == nullptr) return refuse();
    const auto ownEntry = [&](const DeferredLedger::Entry& entry) { return entry.state == state; };
    ResidentOwed::Use use;
    use.sameRecorder = state->recorderId == recorder.Id();
    if (!use.sameRecorder && Owed().Has(ownEntry)) return refuse();
    recorder.FlushKeyStoresOverlapping(region.begin, bytes);
    recorder.FlushQueuedStoresOverlapping(region.begin, bytes);
    static_cast<void>(landSelected(recorder, ResidentOwed::Landing::Use, [&, mapping = GuestAliasSerial()](const DeferredLedger::Entry& entry) { return !ownEntry(entry) && DeferredLedger::Touches(entry, region.begin, region.end, mapping); }));
    const auto forget = GuestMemory::ForgetStamp(region.begin, bytes);
    const auto topology = guestTopology(region.begin, region.end);
    const auto importSerial = HostImportSerial(context, region.begin, bytes, false);
    use.bytes = bytes;
    use.valid = state->valid;
    use.unfinished = state->unfinished;
    use.sameImport = importSerial != 0 && state->importSerial == importSerial && state->copySource == region.copySource && state->copySourceBase == region.copySourceBase && state->copySourceAddress == region.copySourceAddress;
    use.singleView = importSerial != 0 && singleGuestView(topology, region.begin, region.end);
    use.sameMapping = state->mapping == topology.stamp;
    use.sameForget = state->forget == forget;
    use.foreignWriter = recorder.PendingWriteOverlaps(region.begin, bytes) && recorder.NewestWriteNote(region.begin, bytes) != state->ownNote;
    auto generation = state->sync;
    if (use.valid && use.singleView && !use.unfinished && use.sameRecorder && !use.foreignWriter) {
        static_cast<void>(GuestMemory::CollectWrites(region.begin, bytes));
        if (!GuestMemory::UnchangedSince(region.begin, bytes, state->sync)) generation = addStaleBlocks(*state, state->sync, state->stale);
        use.watched = generation != 0;
        use.staleBytes = ResidentOwed::Bytes(state->stale);
    }
    const auto decision = ResidentOwed::Decide(use);
    if (decision.action != ResidentOwed::Action::Keep) static_cast<void>(landSelected(recorder, ResidentOwed::Landing::Use, ownEntry));
    if (decision.action == ResidentOwed::Action::Refuse) {
        state->valid = false;
        auto& registry = Shadows();
        std::lock_guard lock(registry.mutex);
        if (findPromoted(registry, region.begin, region.end, region.buffer.get()) != nullptr) {
            ++registry.invalidated;
            registry.entries.erase({region.begin, region.end});
        }
        return refuse();
    }
    trackDeferredBatch(recorder, state);
    std::uint64_t copiedBytes = 0;
    if (decision.action != ResidentOwed::Action::Keep) {
        state->valid = false;
        if (decision.action == ResidentOwed::Action::Whole) {
            generation = GuestMemory::CollectWrites(region.begin, bytes);
            if (generation == 0) return refuse();
            state->recorderId = recorder.Id();
            state->copySource = region.copySource;
            state->copySourceBase = region.copySourceBase;
            state->copySourceAddress = region.copySourceAddress;
            state->importSerial = importSerial;
            state->mapping = topology.stamp;
            state->forget = forget;
            state->stale = {{region.begin, region.end}};
        }
        copyDeferredIn(recorder, *state, state->stale);
        copiedBytes = ResidentOwed::Bytes(state->stale);
        state->stale.clear();
        state->valid = true;
        if (decision.action == ResidentOwed::Action::Whole) state->ownNote = recorder.NewestWriteNote(region.begin, bytes);
    }
    state->sync = generation;
    state->unfinished = true;
    recorder.Keep(state->buffer);
    recorder.Keep(state->baseline);
    region.shadowCopy = state->baseline;
    region.carriedAliasGeneration = std::nullopt;
    region.snapshot.clear();
    region.deferred = state;
    region.deferBack = true;
    traceStaged(region.begin, region.end, region.atomic);
    countDeferredUse(*state, decision, copiedBytes, ResidentOwed::Invalidated(use));
    return true;
}

void GuestBufferMemory::DeferResidentCopyBacks(Recorder& recorder) {
    if (!residentDefer || !uploaded || committed) return;
    for (auto& region : regions) {
        if (!region.deferBack || region.deferred == nullptr) continue;
        const auto state = std::static_pointer_cast<DeferredResident>(region.deferred);
        trackDeferredBatch(recorder, state);
        Owed().Owe({region.begin, region.end, region.buffer.get()}, GuestAliasSerial(), state, writes);
        state->unfinished = false;
        region.copiedBack = true;
    }
}

GuestBufferMemory::PassStagingCounts GuestBufferMemory::PassStagingTotals() {
    const auto landed = [](ResidentLand cause) { return landedBy[static_cast<std::size_t>(cause)].load(std::memory_order_relaxed); };
    return {passShadowsJoined.load(std::memory_order_relaxed), passShadowsDeferred.load(std::memory_order_relaxed), passShadowsLanded.load(std::memory_order_relaxed), passShadowsShared.load(std::memory_order_relaxed), owedShadows.load(std::memory_order_relaxed), landed(ResidentLand::Access), landed(ResidentLand::Label), landed(ResidentLand::Refused), landed(ResidentLand::Evicted), landed(ResidentLand::Retired), landed(ResidentLand::Unstaged), trappedShadows.load(std::memory_order_relaxed), lostShadows.load(std::memory_order_relaxed)};
}

bool ResidentShadowsOverlap(std::uint64_t address, std::size_t bytes) {
    if (bytes != 0 && unlistedInFlight.load(std::memory_order_acquire) != 0) return true;
    if (owedShadows.load(std::memory_order_acquire) == 0 || bytes == 0 || !mayBeOwed(address, address + bytes)) return false;
    const auto end = address + bytes;
    const auto serial = GuestAliasSerial();
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    return anyLive(registry, [&](const ResidentShadow& shadow) { return shadow.back.counted && ((serial != 0 && shadow.back.reachSerial != serial) || reachOverlaps(shadow, address, end)); });
}

bool ResidentTrapsShareBlocks(std::uint64_t address, std::size_t bytes) {
    if (trapsLive.load(std::memory_order_acquire) == 0 || bytes == 0) return false;
    constexpr std::uint64_t TrapBlock = 65536;
    const auto first = address & ~(TrapBlock - 1);
    const auto last = (address + bytes + TrapBlock - 1) & ~(TrapBlock - 1);
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    return anyLive(registry, [&](const ResidentShadow& shadow) { return shadow.back.trapped && (shadow.begin & ~(TrapBlock - 1)) < last && first < ((shadow.end + TrapBlock - 1) & ~(TrapBlock - 1)); });
}

bool LandResidentShadows(std::uint64_t address, std::size_t bytes, ResidentLand cause, bool wait, VkDevice device) {
    const bool unlisted = wait && unlistedInFlight.load(std::memory_order_acquire) != 0;
    if ((owedShadows.load(std::memory_order_acquire) == 0 && !unlisted) || bytes == 0 || Recorder::InCompletion()) return false;
    const auto end = address + bytes;
    auto owed = owedOver(address, end, cause == ResidentLand::Access);
    if (owed.empty() && !unlisted) return false;
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
    std::lock_guard gpu(GuestMemory::GpuMutex());
    auto* recorder = Recorder::Active();
    bool landed = false;
    std::vector<Range> landedRanges;
    for (const auto& shadow : owed) {
        if (ownedElsewhere(*shadow, device, recorder)) continue;
        if (recorder == nullptr) continue;
        if (wait) landedRanges.emplace_back(shadow->begin, shadow->end);
        if (land(shadow, *recorder, cause)) landed = true;
    }
    if (wait && recorder != nullptr) addUnlistedLandings(*recorder, landedRanges);
    if (wait && recorder != nullptr && !landedRanges.empty()) {
        auto first = landedRanges.front().first;
        auto last = landedRanges.front().second;
        for (const auto& [begin, rangeEnd] : landedRanges) {
            first = std::min(first, begin);
            last = std::max(last, rangeEnd);
        }
        Recorder::CountSync(2);
        recorder->SyncThrough(first, static_cast<std::size_t>(last - first), true);
    }
    return landed;
}

void SettleResidentShadowsAtLabel(bool (*trap)(std::uint64_t address, std::size_t bytes), VkDevice device) {
    if (owedShadows.load(std::memory_order_acquire) == 0 || Recorder::InCompletion()) return;
    auto owed = owedOver(0, std::numeric_limits<std::uint64_t>::max(), false);
    if (owed.empty()) return;
    constexpr std::uint64_t TrapBlock = 65536;
    const auto blocks = [](const ResidentShadow& shadow) { return Range{shadow.begin & ~(TrapBlock - 1), (shadow.end + TrapBlock - 1) & ~(TrapBlock - 1)}; };
    std::vector<Range> refused;
    if (trap != nullptr) {
        for (const auto& [base, bytes] : HostImportsRefusedOverReadTraps()) refused.push_back(aliasSpan(base, bytes).value_or(Range{base, base + bytes}));
    }
    const auto blocksImport = [&](const ResidentShadow& shadow) { return std::any_of(refused.begin(), refused.end(), [&](const auto& span) { return pagesOverlap({shadow.begin, shadow.end}, span); }); };
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Label);
    std::lock_guard gpu(GuestMemory::GpuMutex());
    auto* recorder = Recorder::Active();
    auto& registry = Shadows();
    for (const auto& shadow : owed) {
        if (ownedElsewhere(*shadow, device, recorder)) continue;
        bool keep = false;
        const auto bytes = static_cast<std::size_t>(shadow->end - shadow->begin);
        if (trap != nullptr && recorder != nullptr && shadow->back.context.has_value() && !blocksImport(*shadow) && (shadow->back.trapped || ReadTrappableHostImportCovers(*shadow->back.context, shadow->begin, bytes, 4096))) {
            bool claimed = false;
            bool recheck = false;
            {
                std::lock_guard lock(registry.mutex);
                const bool aliased = std::any_of(registry.aliasing.begin(), registry.aliasing.end(), [&](const auto& span) { return pagesOverlap({shadow->begin, shadow->end}, span); });
                if (!shadow->back.counted || shadow->back.landing || aliased) {
                } else if (shadow->back.trapped) {
                    keep = shadow->back.trapGeneration == GuestWriteWatch::GuestWriteWatchReadTrapGeneration_nid_postfix();
                    recheck = !keep;
                } else {
                    const auto [first, last] = blocks(*shadow);
                    claimed = !anyLive(registry, [&](const ResidentShadow& other) {
                        if (&other == shadow.get() || (!other.back.counted && !other.back.trapped)) return false;
                        const auto [otherFirst, otherLast] = blocks(other);
                        return otherFirst < last && first < otherLast;
                    });
                    if (claimed) {
                        shadow->back.trapped = true;
                        trapsLive.fetch_add(1, std::memory_order_acq_rel);
                        retrack(*shadow);
                    }
                }
            }
            if (keep) ReadbackRings::StillTrapped(shadow->begin, shadow->end, StorageTexture::FlipSerial());
            if (claimed || recheck) {
                const auto generation = GuestWriteWatch::GuestWriteWatchReadTrapGeneration_nid_postfix();
                keep = trap(shadow->begin, bytes);
                std::lock_guard lock(registry.mutex);
                if (keep) {
                    shadow->back.trapGeneration = generation;
                    if (claimed) trappedShadows.fetch_add(1, std::memory_order_relaxed);
                } else if (claimed && std::exchange(shadow->back.trapped, false)) {
                    trapsLive.fetch_sub(1, std::memory_order_acq_rel);
                    retrack(*shadow);
                }
            }
            keep = keep && trapPagesClosed(*shadow);
        }
        if (keep || recorder == nullptr) continue;
        if (land(shadow, *recorder, ResidentLand::Label)) ReadbackRings::Stored(shadow->begin, shadow->end);
    }
}

void SetResidentLandFailuresForTests(std::size_t failures) {
    landFailures.store(failures, std::memory_order_release);
}

void SetResidentLandListFailuresForTests(std::size_t failures) {
    landListFailures.store(failures, std::memory_order_release);
}

void SetResidentShadowCapForTests(std::size_t entries) {
    entryCap.store(entries != 0 ? entries : Registry::MaxEntries, std::memory_order_relaxed);
}

ResidentJoinScope::ResidentJoinScope(std::vector<std::pair<std::uint64_t, std::uint64_t>> keys) : keys(std::move(keys)), previous(joinExemptKeys) {
    joinExemptKeys = &this->keys;
}

ResidentJoinScope::~ResidentJoinScope() {
    joinExemptKeys = previous;
}

void SetResidentCopyHookForTests(ResidentCopyHook hook) {
    residentCopyHook = hook;
}

void SetMirrorPublishHookForTests(MirrorPublishHook hook) {
    mirrorPublishHook = hook;
}

ResidentStatistics ResidentCounts() {
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    return ResidentStatistics{promotedTotals(registry).count, registry.promoted, registry.bound, registry.skipped, registry.copied, registry.invalidated};
}

void ClearResidentRanges(VkDevice device) {
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    static_cast<void>(Owed().Drop([device](const DeferredLedger::Entry& entry) { return entry.state->context.device == device; }));
    forEachTracked(registry, [&](const std::shared_ptr<ResidentShadow>& shadow) {
        if (shadow->device != device) return;
        releaseTrap(*shadow);
        if (!shadow->back.counted) return;
        uncount(*shadow);
        lostShadows.fetch_add(1, std::memory_order_relaxed);
    });
    std::erase_if(registry.entries, [&](const auto& entry) { return entry.second->device == device; });
    std::erase_if(registry.detached, [&](const auto& entry) { return entry->device == device; });
    std::erase_if(registry.shared, [&](const auto& entry) { return entry.second.device == device; });
    if (registry.promotedDevice != device) return;
    registry.heat.clear();
    registry.promotedDevice = VK_NULL_HANDLE;
}

std::uint64_t GuestBufferMemory::CarriedShadowCopies() {
    return carriedShadowCopies.load(std::memory_order_relaxed);
}

bool GuestBufferMemory::sharedStagingOn() const {
    return passStaging && (RuntimeSwitches::Set(RuntimeSwitch::ResidentStaging) || (!residentOnly && RuntimeSwitches::Set(RuntimeSwitch::PassStaging)));
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> GuestBufferMemory::residentJoinKeys(bool addressable) const {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> keys;
    if (addressable || owedShadows.load(std::memory_order_acquire) == 0 || !sharedStagingOn()) return keys;
    for (const auto& region : regions) {
        if (region.writable && stagingEligible(region, addressable)) keys.emplace_back(region.begin, region.end);
    }
    return keys;
}

void GuestBufferMemory::landUnjoinedResidents(std::span<const std::pair<std::uint64_t, std::uint64_t>> keys) const {
    for (const auto& [begin, end] : keys) {
        const bool staged = std::any_of(regions.begin(), regions.end(), [&](const Region& region) { return region.begin == begin && region.end == end && region.gpuCopy && region.deviceLocal; });
        if (!staged) static_cast<void>(LandResidentShadows(begin, static_cast<std::size_t>(end - begin), ResidentLand::Unstaged));
    }
}

void GuestBufferMemory::LandResidentUses() const {
    if (owedShadows.load(std::memory_order_acquire) == 0) return;
    const ResidentJoinScope joinScope(StagedJoinKeys());
    for (const auto& region : regions) {
        if (region.gpuCopy && region.deviceLocal && region.sharedShadow) continue;
        static_cast<void>(LandResidentShadows(region.begin, static_cast<std::size_t>(region.end - region.begin), ResidentLand::Access));
    }
    if (space != nullptr && !space->base.empty()) static_cast<void>(LandResidentShadows(space->base.front().begin, static_cast<std::size_t>(space->base.back().end - space->base.front().begin), ResidentLand::Access));
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> GuestBufferMemory::StagedJoinKeys() const {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> keys;
    if (owedShadows.load(std::memory_order_acquire) == 0 || !sharedStagingOn()) return keys;
    for (const auto& region : regions) {
        if (region.gpuCopy && region.deviceLocal && region.sharedShadow) keys.emplace_back(region.begin, region.end);
    }
    return keys;
}

std::shared_ptr<Buffer> GuestBufferMemory::regionShadow(Region& region, bool addressable) const {
    region.sharedEligible = !region.residentOnly && !addressable;
    region.sharedShadow = region.sharedEligible && sharedStagingOn();
    const auto usage = gpuCopyUsage(context, addressable) | (region.sharedShadow && context.bufferDeviceAddress && RuntimeSwitches::Set(RuntimeSwitch::ResidentStaging) ? VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT : 0u);
    if (region.sharedShadow) return sharedStagingBuffer(context, region.begin, region.end, usage);
    const bool defer = residentDefer && region.residentOnly;
    if (defer) {
        if (auto baseline = deferredBaseline(region.begin, region.end)) region.shadowCopy = std::move(baseline);
    }
    if (region.residentOnly && !residentSnapshot(region)) {
        residentRefuse(region.begin, region.end);
        unstageResident(region);
        return nullptr;
    }
    region.buffer = residentBuffer(context, region.begin, region.end, region.residentOnly);
    region.resident = region.buffer != nullptr;
    if (!region.residentOnly) return region.resident ? region.buffer : stagingBuffer(context, static_cast<std::size_t>(region.end - region.begin), usage);
    if (region.resident && !(addressedChangedCopyBacks(context) && region.buffer->DeviceAddress() == 0)) {
        if (defer) region.shadowCopy = adoptBaseline(context, region.begin, region.end, region.buffer, region.shadowCopy);
        return region.buffer;
    }
    residentRefuse(region.begin, region.end);
    region.buffer.reset();
    unstageResident(region);
    return nullptr;
}

bool GuestBufferMemory::residentSnapshot(Region& region) const {
    const bool addressed = addressedChangedCopyBacks(context);
    if (region.shadowCopy == nullptr) region.shadowCopy = region.releasedShadowCopy.lock();
    if (region.shadowCopy == nullptr) region.shadowCopy = changedCopySnapshot(context, static_cast<std::size_t>(region.end - region.begin), addressed);
    if (region.shadowCopy != nullptr && addressed && region.shadowCopy->DeviceAddress() == 0) region.shadowCopy = nullptr;
    return region.shadowCopy != nullptr;
}

bool GuestBufferMemory::stageResident(Region& region, const HostImport* entry, bool addressable) const {
    bool changedCopy = false;
    if (entry != nullptr) {
        const auto start = HostImportBufferStart(*entry);
        changedCopy = start.guest % 4u == 0 && (addressedChangedCopyBacks(context) ? start.device != 0 : entry->buffer != VK_NULL_HANDLE);
    }
    if (changedCopy && ((region.deviceLocal && region.buffer != nullptr && region.shadowCopy != nullptr) || regionShadow(region, addressable) != nullptr)) return true;
    residentRefuse(region.begin, region.end);
    region.unstaged = true;
    return false;
}

void GuestBufferMemory::unstageResident(Region& region) const {
    if (region.deviceLocal) region.buffer.reset();
    region.deviceLocal = false;
    region.resident = false;
    region.shadowCopy = nullptr;
    region.deferBack = false;
    region.deferred.reset();
}

std::vector<GuestBufferMemory::Region*> GuestBufferMemory::joinPassShadows(Recorder& recorder, std::span<Region* const> copies) {
    const auto land = [](const Region& region) { static_cast<void>(LandResidentShadows(region.begin, static_cast<std::size_t>(region.end - region.begin), ResidentLand::Refused)); };
    std::vector<Region*> rest(copies.begin(), copies.end());
    if (!sharedStagingOn()) {
        for (const auto* region : copies) land(*region);
        return rest;
    }
    const bool partial = RuntimeSwitches::Set(RuntimeSwitch::ResidentStaging);
    std::vector<std::shared_ptr<ResidentShadow>> joined(copies.size());
    std::size_t count = 0;
    for (std::size_t index = 0; index < copies.size(); ++index) {
        const auto* region = copies[index];
        if (region->deviceLocal && region->sharedShadow && region->buffer != nullptr && !region->sparse && region->mirror == nullptr && region->bufferEnd == 0) joined[index] = currentPassShadow(context, recorder, region->begin, region->end, *region->buffer, region->copySource, region->copySourceBase);
        if (joined[index] != nullptr) {
            ++count;
        } else if (!partial) {
            break;
        }
    }
    if (count == 0 || (!partial && count != copies.size())) {
        for (const auto* region : copies) land(*region);
        for (const auto* region : copies) forgetPassShadow(region->begin, region->end);
        return rest;
    }
    rest.clear();
    for (std::size_t index = 0; index < copies.size(); ++index) {
        auto* region = copies[index];
        if (joined[index] == nullptr) {
            land(*region);
            forgetPassShadow(region->begin, region->end);
            rest.push_back(region);
            continue;
        }
        region->passShadow = std::move(joined[index]);
        region->copiedBack = true;
        region->shadowCopy = nullptr;
        region->snapshot.clear();
        recorder.Keep(region->buffer);
        noteReadOverViews(recorder, guestTopology(region->begin, region->end), region->begin, region->end);
    }
    passShadowsJoined.fetch_add(count, std::memory_order_relaxed);
    return rest;
}

bool GuestBufferMemory::ArmsResidentShadows() const {
    return RuntimeSwitches::Set(RuntimeSwitch::ResidentStaging) && std::any_of(regions.begin(), regions.end(), [](const Region& region) { return region.gpuCopy && region.deviceLocal && region.sharedShadow; });
}

void GuestBufferMemory::DeferCopyBacks(Recorder& recorder) {
    if (!uploaded || committed || !passStaging) return;
    const bool resident = RuntimeSwitches::Set(RuntimeSwitch::ResidentStaging);
    const bool defer = sharedStagingOn() && (resident || recorder.RenderPassOpen()) && changedCopyBacks(context);
    const bool addressed = addressedChangedCopyBacks(context);
    for (auto& region : regions) {
        if (!region.gpuCopy || !region.deviceLocal) continue;
        auto shadow = std::static_pointer_cast<ResidentShadow>(region.passShadow);
        if (shadow == nullptr) {
            if (!defer || region.copiedBack || !region.sharedShadow || region.buffer == nullptr || region.shadowCopy == nullptr || region.sparse || region.mirror != nullptr || region.bufferEnd != 0) continue;
            if (region.begin % 4u != 0 || region.copySourceBase % 4u != 0 || (addressed ? region.copySourceAddress == 0 : region.copySource == VK_NULL_HANDLE)) continue;
            shadow = keepPassShadow(context, recorder, StagedCopyBack{region.buffer, region.shadowCopy, region.copySource, region.copySourceBase, region.copySourceAddress, region.begin, region.end});
            region.shadowCopy = nullptr;
            region.releasedShadowCopy.reset();
            region.passShadow = shadow;
            region.copiedBack = true;
        }
        for (const auto& [begin, end] : writes) {
            const auto from = std::max(begin, region.begin);
            const auto to = std::min(end, region.end);
            if (from < to) addOwedRange(shadow->back.owed, from, to);
        }
        settlePassShadow(recorder, context, shadow, resident);
    }
}

void GuestBufferMemory::NotePassShadows(const Recorder& recorder) {
    if (!passStaging) return;
    for (auto& region : regions) {
        const auto shadow = std::static_pointer_cast<ResidentShadow>(std::exchange(region.passShadow, nullptr));
        if (shadow == nullptr) continue;
        notePassShadow(*shadow, context, recorder);
    }
}

void GuestBufferMemory::NoteCarriedShadows(const Recorder& recorder, std::span<const std::pair<std::uint64_t, std::uint64_t>> reach, bool copyBacksOwed) const {
    if (!carriedShadowsEnabled()) return;
    auto& shadows = Carried();
    const auto forget = [&](const Region& region) {
        std::lock_guard lock(shadows.mutex);
        const auto found = shadows.entries.find({region.begin, region.end});
        if (found == shadows.entries.end()) return;
        shadows.bytes -= region.end - region.begin;
        shadows.recency.erase(found->second.recent);
        shadows.entries.erase(found);
    };
    std::uint64_t generation = 0;
    for (const auto& region : regions) {
        if (!region.gpuCopy || !region.deviceLocal || !(region.copiedBack || copyBacksOwed) || region.buffer == nullptr || region.sparse || region.mirror != nullptr || region.bufferEnd != 0 || region.resident) continue;
        const auto bytes = region.end - region.begin;
        const auto serial = HostImportSerial(context, region.begin, static_cast<std::size_t>(bytes), false);
        if (serial == 0 || (region.carriedAliasGeneration && !GuestMemory::UnchangedSinceCollected(region.begin, static_cast<std::size_t>(bytes), *region.carriedAliasGeneration))) {
            forget(region);
            continue;
        }
        if (generation == 0) generation = GuestMemory::TrackerGeneration();
        auto topology = guestTopology(region.begin, region.end);
        if (topology.listing != ViewListing::Listed) {
            forget(region);
            continue;
        }
        if (writesOtherView(topology.views, region.begin, region.end, writes) || writesOtherView(topology.views, region.begin, region.end, reach)) {
            forget(region);
            continue;
        }
        const auto note = newestViewNote(recorder, topology.views);
        std::lock_guard lock(shadows.mutex);
        const std::pair<std::uint64_t, std::uint64_t> key{region.begin, region.end};
        const auto aliasGeneration = region.carriedAliasGeneration.value_or(generation);
        if (const auto entry = shadows.entries.find(key); entry != shadows.entries.end()) {
            const auto recent = entry->second.recent;
            shadows.recency.splice(shadows.recency.end(), shadows.recency, recent);
            entry->second = {region.buffer, context.device, recorder.Id(), serial, note, generation, aliasGeneration, std::move(topology), recent};
        } else {
            CarriedRecency node;
            node.emplace_back();
            const auto [inserted, added] = shadows.entries.try_emplace(key, CarriedShadow{region.buffer, context.device, recorder.Id(), serial, note, generation, aliasGeneration, std::move(topology), node.begin()});
            node.front() = inserted;
            shadows.recency.splice(shadows.recency.end(), node);
            shadows.bytes += bytes;
        }
        while (!shadows.recency.empty() && (shadows.entries.size() > CarriedShadows::MaxEntries || shadows.bytes > CarriedShadows::MaxBytes)) {
            const auto oldest = shadows.recency.front();
            shadows.recency.pop_front();
            shadows.bytes -= oldest->first.second - oldest->first.first;
            shadows.entries.erase(oldest);
        }
    }
}

void GuestBufferMemory::recordGpuCopies(std::span<Region* const> requested, bool addressable, bool fresh) {
    std::vector<Region*> remaining;
    std::span<Region* const> copies = requested;
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    static const bool capture = std::getenv("APS5_CAPTURE_GPU_COPIES") != nullptr;
    Require(!capture || CaptureTrace::Enabled(), "GPU copy capture requires APS5_CAPTURE_TRACE");
    auto* recorder = Recorder::Active();
    Require(recorder != nullptr, "GPU buffer copies need an active recorder");
    std::vector<Region*> direct;
    if (residentDefer && !capture) {
        for (auto* region : copies) {
            if (!useDeferredResident(*recorder, *region)) direct.push_back(region);
        }
        if (direct.empty()) return;
        copies = direct;
    }
    for (const auto* region : copies) {
        const auto topology = guestTopology(region->begin, region->end);
        if (topology.listing == ViewListing::Listed) {
            for (const auto& [from, to] : topology.views) {
                recorder->FlushKeyStoresOverlapping(from, static_cast<std::size_t>(to - from));
                recorder->FlushStoresOverlapping(from, static_cast<std::size_t>(to - from));
            }
        } else if (topology.listing == ViewListing::Unwatched) {
            recorder->FlushKeyStoresOverlapping(region->begin, static_cast<std::size_t>(region->end - region->begin));
            recorder->FlushStoresOverlapping(region->begin, static_cast<std::size_t>(region->end - region->begin));
        } else {
            if (recorder->HasQueuedKeyStores()) recorder->FlushKeyStores();
            if (recorder->HasQueuedStores()) recorder->FlushStores();
            LandResidentOwed(*recorder, region->begin, static_cast<std::size_t>(region->end - region->begin), ResidentOwed::Landing::Command);
        }
    }
    if (capture) {
        for (const auto* region : copies) static_cast<void>(LandResidentShadows(region->begin, static_cast<std::size_t>(region->end - region->begin), ResidentLand::Refused));
    } else {
        remaining = joinPassShadows(*recorder, copies);
        if (remaining.empty() && !requested.empty()) return;
        copies = remaining;
    }
    VkAccessFlags covered = 0;
    VkPipelineStageFlags coveredStages = 0;
    bool inRun = false;
    struct RunAccessesStorage {};
    auto& runAccesses = HostThreadLocal<std::vector<Recorder::RunAccess>, RunAccessesStorage>();
    runAccesses.clear();
    const bool canShareStaging = !addressable && sharedStagingOn();
    const auto runKey = !canShareStaging && Recorder::DispatchOverlapEnabled() && recorder->RunOpen() ? Recorder::PeekUnorderedDispatch() : 0u;
    if (runKey != 0) RunAccesses(runAccesses);
    const auto commands = runKey != 0 ? recorder->RunCommands(runKey, this, runAccesses, inRun, &covered, PassBreak::Upload, &coveredStages) : recorder->Commands(PassBreak::Upload, &covered, &coveredStages);
    const auto timing = recorder->BeginGpuTiming(StagingCopyInKey);
    if (Recorder::BarrierValidate()) {
        std::vector<std::pair<std::uint64_t, std::uint64_t>> reads;
        for (const auto* region : copies) reads.emplace_back(region->begin, region->end);
        recorder->NoteAccess(Recorder::CommandClass::StagingIn, Recorder::Access{reads, {}, {}, VK_PIPELINE_STAGE_TRANSFER_BIT});
    }
    constexpr auto& leading = StagedBufferCopyBarrier;
    if (!inRun && (canShareStaging || !Recorder::ElideCovered(Recorder::CommandClass::StagingIn, leading, covered, coveredStages))) {
        RecordMemoryBarrier(context, commands, leading.srcStage, leading.dstStage, leading.srcAccess, leading.dstAccess);
        Recorder::CountBarriers(Recorder::CommandClass::StagingIn);
    }
    bool stagedAny = false;
    std::uint64_t copiedBytes = 0;
    for (auto* region : copies) {
        const auto bytes = region->end - region->begin;
        copiedBytes += bytes;
        if (region->buffer == nullptr) {
            // Not made by UploadPrepare (the registry was stale then): made here, under the lock.
            const auto allocateStart = std::chrono::steady_clock::now();
            if (region->deviceLocal) region->buffer = regionShadow(*region, addressable);
            if (region->buffer == nullptr) {
                // Or no shadow to be had: a host copy serves the region instead, aligned or not.
                region->deviceLocal = false;
                region->unstaged = true;
                region->buffer = std::make_shared<Buffer>(context, static_cast<std::size_t>(bytes), gpuCopyUsage(context, addressable), copyBufferProperties(false));
            }
            if (profile) allocateUs.fetch_add(microsecondsSince(allocateStart), std::memory_order_relaxed);
        }
        std::vector<std::byte> expected;
        const auto address = region->begin;
        const auto batch = static_cast<unsigned long long>(recorder->Submissions() + 1);
        const bool writable = WritesOverlap(address, static_cast<std::size_t>(bytes));
        const bool pendingHere = recorder->PendingWriteOverlaps(address, static_cast<std::size_t>(bytes));
        const auto readViews = writable || pendingHere ? GuestTopology{} : guestTopology(address, address + bytes);
        const bool pendingWriter = pendingHere || (!writable && (readViews.listing == ViewListing::Listed ? std::any_of(readViews.views.begin(), readViews.views.end(), [&](const auto& view) { return recorder->PendingWriteOverlaps(view.first, static_cast<std::size_t>(view.second - view.first)); }) : readViews.listing != ViewListing::Unwatched));
        std::shared_ptr<Buffer> inputSnapshot;
        auto copySource = region->copySource;
        auto copyOffset = region->begin - region->copySourceBase;
        Require(!region->resident || writable, "a resident range lost its descriptor write before its copy-in");
        if (!pendingWriter && !writable) {
            inputSnapshot = std::make_shared<Buffer>(context, static_cast<std::size_t>(bytes), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
            std::memcpy(inputSnapshot->Bytes().data(), reinterpret_cast<const void*>(address), static_cast<std::size_t>(bytes));
            copySource = inputSnapshot->Handle();
            copyOffset = 0;
            recorder->Keep(inputSnapshot, inputSnapshot->Bytes().size());
            CaptureTrace::Log("copy-input-snapshot batch=%llu address=%llx bytes=%llu", batch, static_cast<unsigned long long>(address), static_cast<unsigned long long>(bytes));
        }
        if (capture && bytes == 32) {
            CaptureTrace::Log("copy-input-candidate batch=%llu address=%llx bytes=%llu pendingWriter=%d writable=%d", batch, static_cast<unsigned long long>(address), static_cast<unsigned long long>(bytes), pendingWriter, writable);
            if (inputSnapshot != nullptr) {
                const auto snapshotBytes = inputSnapshot->Bytes();
                expected.assign(snapshotBytes.begin(), snapshotBytes.end());
            }
        }
        if (region->resident && region->deviceLocal && residentCurrent(region->begin, region->end, region->buffer, *recorder, pendingWriter)) {
            recorder->Keep(region->buffer);
            copiedBytes -= bytes;
            region->snapshot.clear();
            continue;
        }
        CarriedShadow carried;
        region->carriedAliasGeneration.reset();
        if (region->deviceLocal && inputSnapshot == nullptr && !region->sparse && region->mirror == nullptr && region->bufferEnd == 0 && !region->resident) {
            carried = takeCarriedShadow(context, *recorder, region->begin, region->end);
            region->carriedAliasGeneration = carried.buffer != nullptr ? carried.aliasGeneration : collectEveryView(region->begin, region->end);
        }
        if (carried.buffer != nullptr) {
            carriedShadowCopies.fetch_add(1, std::memory_order_relaxed);
            if (carried.buffer->Handle() == region->buffer->Handle()) {
                recorder->Keep(region->buffer);
            } else if (fresh && (!addressable || carried.buffer->HasDeviceAddress()) && carried.buffer->Size() >= bytes) {
                region->buffer = carried.buffer;
                recorder->Keep(region->buffer);
            } else {
                recorder->Keep(carried.buffer);
                recorder->Keep(region->buffer);
                CopyBuffer(context, commands, carried.buffer->Handle(), 0, region->buffer->Handle(), 0, bytes);
            }
        } else {
            recorder->Keep(region->buffer);
            CopyBuffer(context, commands, copySource, copyOffset, region->buffer->Handle(), 0, bytes);
            AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::StagingCopyIn, bytes);
        }
        if (region->resident) residentCopied(region->begin, region->end, region->buffer);
        if (!expected.empty()) {
            auto readback = std::make_shared<Buffer>(context, expected.size(), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
            recorder->Keep(readback, readback->Bytes().size());
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            CopyBuffer(context, commands, region->buffer->Handle(), 0, readback->Handle(), 0, bytes);
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_HOST_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
            recorder->OnComplete([readback, expected = std::move(expected), address, batch] {
                const auto actual = readback->Bytes();
                std::size_t changed = 0;
                for (std::size_t index = 0; index < expected.size(); ++index) {
                    if (expected[index] == actual[index]) continue;
                    ++changed;
                    CaptureTrace::Log("copy-input-byte batch=%llu address=%llx offset=%zu cpu=%02x gpu=%02x", batch, static_cast<unsigned long long>(address), index, std::to_integer<unsigned>(expected[index]), std::to_integer<unsigned>(actual[index]));
                }
                CaptureTrace::Log("copy-input-result batch=%llu address=%llx bytes=%zu changed=%zu", batch, static_cast<unsigned long long>(address), expected.size(), changed);
            });
        }
        if (inputSnapshot == nullptr) noteReadOverViews(*recorder, writable || pendingHere ? guestTopology(region->begin, region->end) : readViews, region->begin, region->end);
        region->snapshot.clear();
        if (region->deviceLocal) traceStaged(region->begin, region->end, region->atomic);
        if (profile) {
            Copies().gpuCopies.fetch_add(1, std::memory_order_relaxed);
            Copies().gpuCopyBytes.fetch_add(bytes, std::memory_order_relaxed);
            if (region->deviceLocal) {
                stagedAny = true;
                Copies().staged.fetch_add(1, std::memory_order_relaxed);
                Copies().stagedInBytes.fetch_add(bytes, std::memory_order_relaxed);
                if (region->atomic) Copies().stagedAtomic.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }
    std::vector<Region*> shadowed;
    for (auto* region : copies) {
        const auto bytes = static_cast<std::size_t>(region->end - region->begin);
        const bool addressed = addressedChangedCopyBacks(context);
        if (!changedCopyBacks(context) || (addressed && !region->buffer->HasDeviceAddress()) || !WritesOverlap(region->begin, bytes)) {
            region->shadowCopy = nullptr;
            continue;
        }
        if (region->shadowCopy == nullptr) region->shadowCopy = region->releasedShadowCopy.lock();
        if (region->shadowCopy == nullptr) region->shadowCopy = changedCopySnapshot(context, bytes, addressed);
        if (region->shadowCopy == nullptr) region->shadowCopy = hostCopySnapshot(context, bytes, addressed);
        if (region->shadowCopy == nullptr || (addressed && !region->shadowCopy->HasDeviceAddress())) {
            region->shadowCopy = nullptr;
            continue;
        }
        shadowed.push_back(region);
    }
    if (!shadowed.empty()) {
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        Recorder::CountBarriers(Recorder::CommandClass::StagingIn);
        for (auto* region : shadowed) {
            CopyBuffer(context, commands, region->buffer->Handle(), 0, region->shadowCopy->Handle(), 0, region->end - region->begin);
            recorder->Keep(region->shadowCopy);
        }
    }
    for (const auto* region : copies) Require(!(region->residentOnly && region->deviceLocal) || region->shadowCopy != nullptr, "a resident-only range was staged without its copy-back snapshot");
    if (stagedAny) reportStaging();
    // The copied bytes are visible to the shaders bound to the buffers, which may also store into
    // them. Every stage: dispatches and draws share this path, and draws run mesh, task and
    // tessellation shaders too (the batch's own barriers around dispatches are as wide).
    constexpr VkAccessFlags stagedAccess = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_UNIFORM_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, stagedAccess);
    Recorder::CountBarriers(Recorder::CommandClass::StagingIn);
    recorder->MarkCovered(stagedAccess);
    recorder->EndGpuTiming(timing, copiedBytes);
}

namespace {

std::vector<std::pair<std::uint64_t, std::uint64_t>> mergeWrites(std::vector<std::pair<std::uint64_t, std::uint64_t>> writes);

struct AddressStoreTally {
    std::atomic<std::uint64_t> spanBytes{0};
    std::atomic<std::uint64_t> comparedBytes{0};
    std::atomic<std::uint64_t> copiedReferenceBytes{0};
    std::atomic<std::uint64_t> readReferenceBytes{0};
    std::atomic<std::uint64_t> gatheredBytes{0};
    std::atomic<std::uint64_t> spilledBytes{0};
    std::atomic<std::uint64_t> readbackBytes{0};
    std::atomic<std::uint64_t> maskedBytes{0};
};

std::atomic<bool> copyReadbackForced{false};

constexpr VkMemoryPropertyFlags CachedStaging = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;

bool hasCachedStaging(const Context& context, VkDeviceSize bytes) {
    for (std::uint32_t type = 0; type < context.memory.memoryTypeCount; ++type) {
        if ((context.memory.memoryTypes[type].propertyFlags & CachedStaging) == CachedStaging) return context.ReportedHeap(context.memory.memoryTypes[type].heapIndex).Fits(bytes);
    }
    return false;
}

std::atomic<std::uint64_t>& CopyReadbackBytesRecorded() {
    static std::atomic<std::uint64_t> bytes{0};
    return bytes;
}

AddressStoreTally& AddressStoreTallies() {
    static AddressStoreTally tally;
    return tally;
}

}

void GuestBufferMemory::RecordCopyBacks(Recorder& recorder) {
    if (!uploaded || committed) return;
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    // The written ranges, merged: a V# bound twice would otherwise copy the same bytes twice.
    std::vector<std::pair<std::uint64_t, std::uint64_t>> merged;
    bool recording = false;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    auto timing = Recorder::NoTiming;
    std::uint64_t copiedBytes = 0;
    if (!writes.empty()) {
        auto sorted = writes;
        std::sort(sorted.begin(), sorted.end());
        for (const auto& range : sorted) {
            if (!merged.empty() && range.first < merged.back().second) merged.back().second = std::max(merged.back().second, range.second);
            else merged.push_back(range);
        }
    }
    const auto declaredReadbacks = addressStores ? mergeWrites(Pieces(writes.begin(), writes.begin() + static_cast<std::ptrdiff_t>(declaredWrites))) : Pieces{};
    for (const auto& [begin, end] : addressStores ? declaredReadbacks : merged) {
        const auto* found = owner(begin, end);
        if (found == nullptr) {
            continue;
        }
        const auto& region = *found;
        const bool heapMirror = region.mirror != nullptr && region.mirror->heap && region.mirror->writable && region.mirror->resident != nullptr;
        // Only a copy the CPU cannot read through its cache gains from a readback into cached staging.
        const bool writableCopy = region.direct == nullptr && region.mirror == nullptr && !region.gpuCopy && region.buffer != nullptr && region.writable && (!region.buffer->HostCached() || copyReadbackForced.load(std::memory_order_relaxed));
        if (!heapMirror && !writableCopy) {
            continue;
        }
        const auto from = begin;
        const auto to = heapMirror ? std::min(end, servedEnd(region)) : std::min(end, region.bufferEnd != 0 ? region.bufferEnd : region.end);
        if (from >= to || (writableCopy && to - from < copyReadbackMinBytes())) {
            continue;
        }
        auto& readbacks = heapMirror ? heapReadbacks : copyReadbacks;
        if (std::any_of(readbacks.begin(), readbacks.end(), [&](const auto& entry) { return entry.first == from; })) {
            continue;
        }
        // A full cached heap keeps the direct read: allocating the staging there anyway can throw.
        if (writableCopy && !hasCachedStaging(context, to - from)) {
            continue;
        }
        if (!recording) {
            commands = recorder.Commands(PassBreak::WriteBack);
            timing = recorder.BeginGpuTiming(StagingCopyBackKey);
            // Also covers the changed-copy dispatches below, which skip their own barrier once recording is set.
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT);
            Recorder::CountBarriers(Recorder::CommandClass::StagingOut);
            recording = true;
        }
        if (heapMirror) {
            readbacks.emplace_back(from, region.mirror->resident->RecordReadback(commands, from, to - from));
        } else {
            auto staging = std::make_shared<Buffer>(context, static_cast<std::size_t>(to - from), VK_BUFFER_USAGE_TRANSFER_DST_BIT, CachedStaging);
            CopyBuffer(context, commands, region.buffer->Handle(), from - region.begin, staging->Handle(), 0, to - from);
            readbacks.emplace_back(from, std::move(staging));
            CopyReadbackBytesRecorded().fetch_add(to - from, std::memory_order_relaxed);
        }
        recorder.Keep(readbacks.back().second);
        copiedBytes += to - from;
        if (heapMirror && addressStores) AddressStoreTallies().readbackBytes.fetch_add(to - from, std::memory_order_relaxed);
    }
    for (auto& region : regions) {
        if (!region.gpuCopy || region.copiedBack) continue;
        for (const auto& [begin, end] : merged) {
            const auto from = std::max(begin, region.begin);
            const auto to = std::min(end, region.end);
            if (from >= to) continue;
            if (!recording) {
                VkAccessFlags covered = 0;
                VkPipelineStageFlags coveredStages = 0;
                commands = recorder.Commands(PassBreak::WriteBack, &covered, &coveredStages);
                timing = recorder.BeginGpuTiming(StagingCopyBackKey);
                constexpr BarrierMask leading{VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT};
                if (!Recorder::ElideCovered(Recorder::CommandClass::StagingOut, leading, covered, coveredStages)) {
                    RecordMemoryBarrier(context, commands, leading.srcStage, leading.dstStage, leading.srcAccess, leading.dstAccess);
                    Recorder::CountBarriers(Recorder::CommandClass::StagingOut);
                }
                recording = true;
            }
            // Exactly the sub-range the shader may write, in place in the import: what the shader
            // would have stored there itself had the range been bindable.
            recordStagedCopyBack(context, recorder, commands, StagedCopyBack{region.buffer, region.shadowCopy, region.copySource, region.copySourceBase, region.copySourceAddress, region.begin, region.end}, from, to);
            copiedBytes += to - from;
            AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::StagingCopyBack, to - from);
            if (region.resident && residentShadowed(region.begin, region.end, region.buffer)) {
                auto readback = std::make_shared<Buffer>(context, to - from, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
                RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
                CopyBuffer(context, commands, region.buffer->Handle(), from - region.begin, readback->Handle(), 0, to - from);
                RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_HOST_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
                recorder.Keep(readback);
                recorder.OnComplete([begin = region.begin, end = region.end, buffer = region.buffer, from, readback] { residentCopiedBack(begin, end, buffer, from, *readback); });
            }
            if (profile) {
                Copies().gpuCopyBacks.fetch_add(1, std::memory_order_relaxed);
                Copies().gpuCopyBackBytes.fetch_add(to - from, std::memory_order_relaxed);
                if (region.deviceLocal) Copies().stagedOutBytes.fetch_add(to - from, std::memory_order_relaxed);
            }
        }
        // Only once its copies are recorded: a throw above leaves the region counted by
        // HasCopiedWrites, so the caller still registers the CPU write-back that stores the
        // staging bytes, instead of losing the shader's results.
        region.copiedBack = true;
        region.releasedShadowCopy = region.shadowCopy;
        region.shadowCopy = nullptr;
    }
    if (!recording) return;
    if (Recorder::BarrierValidate()) recorder.NoteAccess(Recorder::CommandClass::StagingOut, Recorder::Access{{}, merged, {}, VK_PIPELINE_STAGE_TRANSFER_BIT});
    // As a GPU label store or fill: visible to everything recorded after (shaders, transfers, an
    // indirect dispatch's arguments) and to the host once the batch completed; the caller's
    // pending-write note makes CPU readers wait for that.
    constexpr VkAccessFlags copiedAccess = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_HOST_READ_BIT;
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT, copiedAccess);
    Recorder::CountBarriers(Recorder::CommandClass::StagingOut);
    recorder.MarkCovered(copiedAccess);
    recorder.EndGpuTiming(timing, copiedBytes);
}

VkDescriptorBufferInfo GuestBufferMemory::Descriptor(std::uint64_t address, std::size_t bytes, std::uint32_t& adjustment, std::uint32_t elementBytes) const {
    Require(uploaded && !committed, "guest GPU memory is not available");
    Require(bytes != 0 && bytes <= std::numeric_limits<std::uint64_t>::max() - address, "invalid guest buffer view");
    const auto* found = owner(address, address + bytes);
    Require(found != nullptr, "guest buffer has no GPU owner");
    const auto& region = *found;
    const auto describe = [&](const char* what) {
        char text[256];
        std::snprintf(text, sizeof(text), "guest buffer view 0x%llx+0x%llx %s its GPU owner 0x%llx-0x%llx (buffer %d, direct %d, mirror %d)", static_cast<unsigned long long>(address), static_cast<unsigned long long>(bytes), what, static_cast<unsigned long long>(region.begin), static_cast<unsigned long long>(region.end), region.buffer != nullptr, region.direct != nullptr, region.mirror != nullptr);
        return std::string(text);
    };
    if (!(address >= region.begin && address + bytes <= region.end && (region.buffer != nullptr || region.direct != nullptr || region.mirror != nullptr))) Require(false, describe("exceeds"));
    const auto base = region.direct != nullptr ? region.direct->base - region.direct->lead : region.mirror != nullptr ? mirrorStart(*region.mirror) : region.begin;
    const auto offset = address - base;
    Require(context.limits.minStorageBufferOffsetAlignment != 0, "no storage buffer offset alignment");
    Require(base % 4 == 0, "a guest buffer view in a GPU owner that does not start at a DWORD boundary is not implemented");
    const auto rangeLimit = context.limits.maxStorageBufferRange & ~std::uint64_t{DwordBytes - 1};
    const auto deviceAdjustment = offset % std::max<VkDeviceSize>(context.limits.minStorageBufferOffsetAlignment, DwordBytes);
    const auto elementAdjustment = offset % std::max<VkDeviceSize>(context.limits.minStorageBufferOffsetAlignment, elementBytes);
    adjustment = static_cast<std::uint32_t>(bytes + elementAdjustment <= rangeLimit ? elementAdjustment : deviceAdjustment);
    auto range = ViewBytes(bytes, adjustment);
    const auto end = region.direct != nullptr ? region.direct->base + region.direct->bytes : servedEnd(region);
    const bool cut = (region.direct == nullptr || region.runCut) && end < region.end;
    if (cut) {
        Require(address - adjustment < end, "guest buffer view starts past its copy");
        range = std::min<std::uint64_t>(range, end - (address - adjustment));
    }
    if (bytes <= context.limits.maxStorageBufferRange) range = std::min<std::uint64_t>(range, rangeLimit);
    if (address - adjustment + range > end) Require(false, describe("rounded up to its view range exceeds"));
    Require(range <= context.limits.maxStorageBufferRange, "guest buffer view exceeds descriptor range limit");
    const auto handle = region.direct != nullptr ? region.direct->buffer : region.mirror != nullptr ? mirrorHandle(*region.mirror) : region.buffer->Handle();
    return {handle, offset - adjustment, range};
}

VkDescriptorBufferInfo GuestBufferMemory::FillTarget(std::uint64_t address, std::size_t bytes) const {
    const auto* found = owner(address, address + bytes);
    Require(found != nullptr && std::any_of(fillTargets.begin(), fillTargets.end(), [&](const auto& range) { return range.first <= address && address + bytes <= range.second; }), "guest fill target was not added before the upload");
    Require(found->mirror == nullptr, "a guest fill target served by an image mirror is not implemented");
    std::uint32_t adjustment = 0;
    const auto info = Descriptor(address, bytes, adjustment);
    return {info.buffer, info.offset + adjustment, bytes};
}

std::uint64_t GuestBufferMemory::ViewBytes(std::uint64_t bytes, std::uint32_t adjustment) {
    const auto dwords = adjustment / 4 + bytes / 4 + (adjustment % 4 + bytes % 4 + 3) / 4;
    Require(dwords <= std::numeric_limits<std::uint64_t>::max() / 4, "guest buffer view range overflow");
    return 4 * dwords;
}

ShaderRecompiler::BdaAbi::Range GuestBufferMemory::addressRange(const Region& region) {
    Require(region.buffer != nullptr || region.direct != nullptr || region.mirror != nullptr, "incomplete guest GPU upload");
    const auto address = region.direct != nullptr ? region.direct->address + (region.begin - region.direct->base) : region.mirror != nullptr ? mirrorAddress(*region.mirror) + (region.begin - region.mirror->base) : region.buffer->DeviceAddress();
    Require(region.end - region.begin <= std::numeric_limits<std::uint64_t>::max() - address, "GPU address range overflow");
    const auto permissions = ShaderRecompiler::BdaAbi::Read | (addressWritable(region) ? ShaderRecompiler::BdaAbi::Write : 0u);
    return {region.begin + region.alignmentLead, region.direct != nullptr ? inPlaceEnd(region) : servedEnd(region), address + region.alignmentLead, permissions, 0};
}

std::uint64_t GuestBufferMemory::servedEnd(const Region& region) {
    if (region.mirror != nullptr) return std::min(region.end, region.mirror->base + region.mirror->bytes);
    return region.bufferEnd != 0 ? region.bufferEnd : region.end;
}

namespace {

using AddressRange = ShaderRecompiler::BdaAbi::Range;

void AppendFrom(const AddressRange& range, std::uint64_t begin, std::uint64_t end, std::vector<AddressRange>& result) {
    if (begin >= end) return;
    auto part = range;
    part.begin = begin;
    part.end = end;
    part.deviceAddress += begin - range.begin;
    result.push_back(part);
}

void AppendDisjoint(const std::vector<AddressRange>& ranges, std::vector<AddressRange>& result) {
    std::uint64_t reached = 0;
    for (const auto& range : ranges) {
        AppendFrom(range, std::max(range.begin, reached), range.end, result);
        reached = std::max(reached, range.end);
    }
}

void AppendUncovered(const std::vector<AddressRange>& ranges, const std::vector<AddressRange>& covering, std::vector<AddressRange>& result) {
    for (const auto& range : ranges) {
        auto cursor = range.begin;
        auto cover = std::partition_point(covering.begin(), covering.end(), [&](const AddressRange& candidate) { return candidate.end <= range.begin; });
        for (; cover != covering.end() && cover->begin < range.end && cursor < range.end; ++cover) {
            AppendFrom(range, cursor, std::min(cover->begin, range.end), result);
            cursor = std::max(cursor, cover->end);
        }
        AppendFrom(range, cursor, range.end, result);
    }
}

std::vector<AddressRange> MergeByBegin(const std::vector<AddressRange>& left, const std::vector<AddressRange>& right) {
    std::vector<AddressRange> merged;
    merged.reserve(left.size() + right.size());
    std::merge(left.begin(), left.end(), right.begin(), right.end(), std::back_inserter(merged), [](const AddressRange& first, const AddressRange& second) { return first.begin < second.begin; });
    return merged;
}

}

std::vector<ShaderRecompiler::BdaAbi::Range> GuestBufferMemory::AddressRanges() const {
    Require(uploaded && !committed, "guest GPU address ranges are not available");
    std::vector<ShaderRecompiler::BdaAbi::Range> result;
    if (space != nullptr) {
        std::vector<ShaderRecompiler::BdaAbi::Range> own;
        std::vector<ShaderRecompiler::BdaAbi::Range> overlays;
        own.reserve(regions.size());
        for (const auto& region : regions) (region.overlay ? overlays : own).push_back(addressRange(region));
        std::vector<ShaderRecompiler::BdaAbi::Range> uncovered;
        uncovered.reserve(own.size());
        AppendUncovered(own, space->ranges, uncovered);
        result = MergeByBegin(space->ranges, uncovered);
        if (!overlays.empty()) {
            std::sort(overlays.begin(), overlays.end(), [](const auto& left, const auto& right) { return left.begin < right.begin; });
            std::vector<ShaderRecompiler::BdaAbi::Range> cut;
            cut.reserve(result.size() + overlays.size());
            AppendUncovered(result, overlays, cut);
            result = MergeByBegin(cut, overlays);
        }
    } else if (regionsOverlap) {
        std::vector<ShaderRecompiler::BdaAbi::Range> live;
        std::vector<ShaderRecompiler::BdaAbi::Range> copies;
        std::vector<ShaderRecompiler::BdaAbi::Range> overlays;
        for (const auto& region : regions) {
            if (region.overlay) overlays.push_back(addressRange(region));
            else (region.direct != nullptr || region.mirror != nullptr ? live : copies).push_back(addressRange(region));
        }
        std::vector<ShaderRecompiler::BdaAbi::Range> liveParts;
        AppendDisjoint(live, liveParts);
        std::vector<ShaderRecompiler::BdaAbi::Range> copyParts;
        AppendDisjoint(copies, copyParts);
        std::vector<ShaderRecompiler::BdaAbi::Range> uncovered;
        AppendUncovered(copyParts, liveParts, uncovered);
        result = MergeByBegin(liveParts, uncovered);
        if (!overlays.empty()) {
            std::sort(overlays.begin(), overlays.end(), [](const auto& left, const auto& right) { return left.begin < right.begin; });
            std::vector<ShaderRecompiler::BdaAbi::Range> overlayParts;
            AppendDisjoint(overlays, overlayParts);
            std::vector<ShaderRecompiler::BdaAbi::Range> cut;
            cut.reserve(result.size() + overlayParts.size());
            AppendUncovered(result, overlayParts, cut);
            result = MergeByBegin(cut, overlayParts);
        }
    } else {
        result.reserve(regions.size());
        for (const auto& region : regions) result.push_back(addressRange(region));
    }
    if (writes.empty()) return applyShadowOverlays(shadowOverlays, std::move(result));
    auto sortedWrites = writes;
    std::sort(sortedWrites.begin(), sortedWrites.end());
    std::vector<std::pair<std::uint64_t, std::uint64_t>> intervals;
    for (const auto& interval : sortedWrites) {
        if (!intervals.empty() && interval.first <= intervals.back().second) intervals.back().second = std::max(intervals.back().second, interval.second);
        else intervals.push_back(interval);
    }
    std::vector<ShaderRecompiler::BdaAbi::Range> merged;
    merged.reserve(result.size() + intervals.size() * 2u);
    std::size_t firstWrite = 0;
    for (const auto& range : result) {
        if ((range.permissions & ShaderRecompiler::BdaAbi::Write) != 0u) {
            merged.push_back(range);
            continue;
        }
        while (firstWrite < intervals.size() && intervals[firstWrite].second <= range.begin) ++firstWrite;
        auto cursor = range.begin;
        const auto append = [&](std::uint64_t end, bool written) {
            if (cursor == end) return;
            auto part = range;
            part.begin = cursor;
            part.end = end;
            part.deviceAddress += cursor - range.begin;
            if (written) {
                const auto* region = owner(cursor, end);
                if (region == nullptr || !region->writable || (region->mirror != nullptr && !region->mirror->writable)) {
                    char text[256];
                    std::snprintf(text, sizeof(text), "runtime buffer write 0x%llx-0x%llx has no writable GPU owner (nearest owner 0x%llx-0x%llx, writable %d, mirror %d)", static_cast<unsigned long long>(cursor),
                                  static_cast<unsigned long long>(end), static_cast<unsigned long long>(region != nullptr ? region->begin : 0), static_cast<unsigned long long>(region != nullptr ? region->end : 0),
                                  region != nullptr && region->writable ? 1 : 0, region == nullptr || region->mirror == nullptr ? -1 : region->mirror->writable ? 1 : 0);
                    Require(false, text);
                }
                part.permissions |= ShaderRecompiler::BdaAbi::Write;
                if (addressStores && region->mirror != nullptr && region->mirror->heap && region->mirror->resident == nullptr) part.permissions |= ShaderRecompiler::BdaAbi::Masked;
                if (addressStores && region->mirror != nullptr && region->mirror->heap && region->mirror->resident != nullptr) {
                    const auto& resident = *region->mirror->resident;
                    constexpr auto block = ResidentBuffer::BlockBytes;
                    for (auto at = cursor; at < end;) {
                        const bool bound = resident.Block(at) != nullptr;
                        auto next = std::min(end, (at / block + 1) * block);
                        while (next < end && (resident.Block(next) != nullptr) == bound) next = std::min(end, next + block);
                        auto piece = part;
                        piece.begin = at;
                        piece.end = next;
                        piece.deviceAddress = range.deviceAddress + (at - range.begin);
                        if (!bound) piece.permissions |= ShaderRecompiler::BdaAbi::Spill | ShaderRecompiler::BdaAbi::Masked;
                        merged.push_back(piece);
                        at = next;
                    }
                    cursor = end;
                    return;
                }
            }
            merged.push_back(part);
            cursor = end;
        };
        for (auto index = firstWrite; index < intervals.size() && intervals[index].first < range.end; ++index) {
            append(std::max(cursor, intervals[index].first), false);
            append(std::min(range.end, intervals[index].second), true);
        }
        append(range.end, false);
    }
    return applyShadowOverlays(shadowOverlays, std::move(merged));
}

std::optional<std::pair<std::uint64_t, std::shared_ptr<const std::vector<ShaderRecompiler::BdaAbi::Range>>>> GuestBufferMemory::TrySnapshotAddressSpace() noexcept {
    try {
        const auto space = Spaces().current.load();
        if (space == nullptr) return std::nullopt;
        return std::make_pair(space->serial, std::make_shared<const std::vector<ShaderRecompiler::BdaAbi::Range>>(space->ranges));
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<GuestBufferMemory::CachedTable> GuestBufferMemory::CachedAddressTable() const {
    if (space == nullptr) return std::nullopt;
    Require(uploaded && !committed, "guest GPU address ranges are not available");
    if (tableRanges != nullptr) return CachedTable{tableSerial, tableRanges.get()};
    std::vector<AddressTableRegion> own;
    own.reserve(regions.size());
    for (const auto& region : regions) own.push_back({addressRange(region), region.overlay});
    const auto inputs = AddressTableInputsOver(space->ranges, writes, own);
    if (inputs.writes.empty() && inputs.regions.empty() && shadowOverlays.empty()) return CachedTable{space->serial, &space->ranges};
    auto key = AddressTableKey(inputs.writes, inputs.regions, addressStores);
    for (auto at = writes.begin() + static_cast<std::ptrdiff_t>(addressStores ? declaredWrites : writes.size()); at != writes.end(); ++at) {
        if (std::find(inputs.writes.begin(), inputs.writes.end(), *at) == inputs.writes.end()) continue;
        const auto* region = owner(at->first, at->second);
        if (region != nullptr && region->mirror != nullptr && region->mirror->resident != nullptr) key.insert(key.end(), {at->first, region->mirror->resident->BoundBytes()});
    }
    if (!shadowOverlays.empty()) {
        key.push_back(std::numeric_limits<std::uint64_t>::max() - 2u);
        for (const auto& overlay : shadowOverlays) key.insert(key.end(), {overlay.begin, overlay.end, overlay.deviceAddress, overlay.importBase, overlay.importAddress});
    }
    static const bool verify = std::getenv("APS5_VERIFY_BDA_TABLES") != nullptr;
    std::lock_guard lock(space->tableMutex);
    const auto found = space->tables.find(key);
    if (found != space->tables.end()) {
        space->tableRecency.splice(space->tableRecency.end(), space->tableRecency, found->second.recent);
        tableSerial = found->second.serial;
        tableRanges = found->second.ranges;
        if (verify) {
            const auto built = AddressRanges();
            Require(built.size() == tableRanges->size() && (built.empty() || std::memcmp(built.data(), tableRanges->data(), built.size() * sizeof(built.front())) == 0), "a cached BDA table differs from the ranges of the build that found it");
        }
    } else {
        tableRanges = std::make_shared<const std::vector<ShaderRecompiler::BdaAbi::Range>>(AddressRanges());
        tableSerial = Spaces().serials.fetch_add(1, std::memory_order_relaxed) + 1;
        if (space->tables.size() >= 64u) {
            space->tables.erase(*space->tableRecency.front());
            space->tableRecency.pop_front();
        }
        const auto inserted = space->tables.emplace(std::move(key), AddressSpace::Table{tableSerial, tableRanges, {}}).first;
        inserted->second.recent = space->tableRecency.insert(space->tableRecency.end(), &inserted->first);
    }
    return CachedTable{tableSerial, tableRanges.get()};
}

bool GuestBufferMemory::HasCopiedWrites() const {
    for (const auto& [begin, end] : writes) {
        const auto* found = owner(begin, end);
        if (found == nullptr) continue;
        const auto& region = *found;
        if (region.direct != nullptr) continue;
        // A GPU copy whose written sub-ranges were copied back by the GPU lands like a direct
        // write; until RecordCopyBacks ran it still counts (a use without it stores in WriteBack).
        // A staged copy never counts: its use always records the copy-back (AllowDeviceStaging),
        // and nothing could be stored from it by the CPU.
        if (region.gpuCopy && (region.copiedBack || region.deviceLocal)) continue;
        // Writes into a read-only image mirror are never stored (its pages could not take them).
        if (region.mirror != nullptr && !region.mirror->writable) continue;
        return true;
    }
    return false;
}

bool GuestBufferMemory::CopiedWritesOverlap(std::uint64_t address, std::size_t bytes) const {
    if (bytes == 0) return false;
    for (const auto& [begin, end] : writes) {
        if (!(address < end && begin < address + bytes)) continue;
        const auto* found = owner(begin, end);
        if (found == nullptr) continue;
        const auto& region = *found;
        if (region.direct != nullptr) continue;
        if (region.gpuCopy && (region.copiedBack || region.deviceLocal)) continue;
        if (region.mirror != nullptr && !region.mirror->writable) continue;
        return true;
    }
    return false;
}

void GuestBufferMemory::RunAccesses(std::vector<std::array<std::uint64_t, 3>>& out) const {
    if (HoldsLease()) out.push_back({0, std::numeric_limits<std::uint64_t>::max(), addressStores ? Recorder::RunAccessWritten : 0u});
    const auto add = [&](std::uint64_t begin, std::uint64_t end, std::uint64_t flags) {
        out.push_back({begin, end, flags});
        const auto topology = guestTopology(begin, end);
        if (topology.listing == ViewListing::Unwatched) return;
        if (topology.listing != ViewListing::Listed) {
            out.push_back({0, std::numeric_limits<std::uint64_t>::max(), flags});
            return;
        }
        for (const auto& [from, to] : topology.views) {
            if (from != begin || to != end) out.push_back({from, to, flags});
        }
    };
    for (const auto& region : regions) add(region.begin, region.end, 0);
    for (const auto& [begin, end] : writes) add(begin, end, Recorder::RunAccessWritten);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> partial;
    PartialDwordStores(partial);
    for (const auto& [begin, end] : partial) add(begin, end, Recorder::RunAccessWritten);
}

void GuestBufferMemory::MarkStagedWrites() const {
    std::uint64_t recordOrder = 0;
    for (const auto& [begin, end] : writes) {
        const auto* found = owner(begin, end);
        if (found == nullptr || !found->gpuCopy || found->direct != nullptr || found->deferBack) continue;
        if (recordOrder == 0) recordOrder = NextRecordOrder();
        directWritesOrder = recordOrder;
        std::uint64_t order = 0;
        const auto generation = GuestMemory::MarkPossiblyWritten(begin, static_cast<std::size_t>(end - begin), order);
        directWritesGeneration = std::max(directWritesGeneration, order);
        if (found->resident) residentStagedWrite(found->begin, found->end, found->buffer, generation);
    }
}

void GuestBufferMemory::PartialDwordStores(std::vector<std::pair<std::uint64_t, std::uint64_t>>& out, std::span<const std::pair<std::uint64_t, std::uint64_t>> except) const {
    for (const auto& [begin, end] : writes) {
        if (((begin | end) & 3u) == 0 || std::find(except.begin(), except.end(), std::pair(begin, end)) != except.end()) continue;
        const auto* found = owner(begin, end);
        if (found != nullptr && found->direct != nullptr) out.emplace_back(begin & ~std::uint64_t{3}, (end + 3) & ~std::uint64_t{3});
    }
}

void GuestBufferMemory::MarkDirectWrites(const Recorder& recorder, bool copyBacksOwed) const {
    std::uint64_t recordOrder = 0;
    struct ResidentMark {
        const Region* region;
        bool current;
        std::uint64_t marked;
    };
    thread_local std::vector<ResidentMark>* residentSlot = nullptr;
    auto& resident = ShaderRecompiler::ThreadOwned(residentSlot);
    resident.clear();
    auto& registry = Shadows();
    for (const auto& region : regions) {
        if (!region.resident || !region.gpuCopy || !(region.copiedBack || copyBacksOwed) || region.deferBack) continue;
        std::lock_guard lock(registry.mutex);
        const auto shadow = findPromoted(registry, region.begin, region.end, region.buffer.get());
        if (shadow == nullptr) continue;
        resident.push_back({&region, shadow->in.generation != 0 ? GuestMemory::UnchangedSince(region.begin, static_cast<std::size_t>(region.end - region.begin), shadow->in.generation) : !shadow->in.host.empty(), 0});
    }
    struct DeferredMark {
        const Region* region;
        std::shared_ptr<DeferredResident> state;
        std::uint64_t marked;
        bool refused;
    };
    std::vector<DeferredMark> deferred;
    for (const auto& region : regions) {
        if (!region.deferBack || region.deferred == nullptr) continue;
        const auto state = std::static_pointer_cast<DeferredResident>(region.deferred);
        if (state->valid && !GuestMemory::UnchangedSince(region.begin, static_cast<std::size_t>(region.end - region.begin), state->sync)) {
            state->sync = addStaleBlocks(*state, state->sync, state->stale);
            state->valid = state->sync != 0;
            if (!state->valid) {
                auto& registry = Shadows();
                std::lock_guard lock(registry.mutex);
                ++registry.invalidated;
            }
        }
        deferred.push_back({&region, state, 0, false});
    }
    for (const auto& [begin, end] : writes) {
        const auto* found = owner(begin, end);
        if (found == nullptr) continue;
        const auto& region = *found;
        if (region.direct != nullptr || (region.gpuCopy && region.copiedBack)) {
            if (recordOrder == 0) recordOrder = NextRecordOrder();
            directWritesOrder = recordOrder;
            std::uint64_t order = 0;
            const auto first = region.direct != nullptr ? begin & ~std::uint64_t{3} : begin;
            const auto last = region.direct != nullptr ? (end + 3) & ~std::uint64_t{3} : end;
            const auto generation = GuestMemory::MarkPossiblyWritten(first, static_cast<std::size_t>(last - first), order);
            directWritesGeneration = std::max(directWritesGeneration, order);
            for (auto& entry : resident) {
                if (entry.region == &region) entry.marked = std::max(entry.marked, generation);
            }
            for (auto& entry : deferred) {
                if (entry.region != &region) continue;
                entry.marked = std::max(entry.marked, generation);
                entry.refused = entry.refused || generation == 0;
            }
        }
    }
    for (const auto& mark : deferred) {
        const auto begin = mark.region->begin;
        const auto end = mark.region->end;
        auto& state = *mark.state;
        state.ownNote = recorder.NewestWriteNote(begin, static_cast<std::size_t>(end - begin));
        if (!state.valid) continue;
        if (mark.refused || mark.marked == 0) {
            state.valid = false;
            continue;
        }
        ResidentOwed::AddChangedBlocks(begin, end, StaleBlockBytes, [&](std::uint64_t from, std::uint64_t to) { return GuestMemory::CpuUnchangedSinceLastCollect(from, static_cast<std::size_t>(to - from), state.sync); }, state.stale);
        state.sync = std::max(state.sync, mark.marked);
    }
    if (resident.empty()) return;
    std::lock_guard lock(registry.mutex);
    for (const auto& [region, current, marked] : resident) {
        const auto shadow = findPromoted(registry, region->begin, region->end, region->buffer.get());
        if (shadow == nullptr) continue;
        const auto bytes = static_cast<std::size_t>(region->end - region->begin);
        if (!current || (marked != 0 && shadow->in.generation != 0 && !GuestMemory::CpuUnchangedSinceLastCollect(region->begin, bytes, shadow->in.generation))) {
            if (shadow->in.generation != 0) ++registry.invalidated;
            dropCopyIn(*shadow);
            continue;
        }
        if (shadow->in.generation != 0 && marked != 0) shadow->in.generation = std::max(shadow->in.generation, marked);
        shadow->in.note = recorder.NewestWriteNote(region->begin, bytes);
        shadow->recorderId = recorder.Id();
    }
}

namespace {

using ChangedStore = void (*)(std::uint64_t, std::span<const std::byte>, std::span<const std::byte>);

void writeChanged(std::uint64_t address, std::span<const std::byte> current, std::span<const std::byte> original, ChangedStore store, Pieces* stored) {
    if (stored != nullptr) GuestMemory::WriteChanged(address, current, original, *stored);
    else store(address, current, original);
}

Pieces outside(const Pieces& runs, const Pieces& covered) {
    Pieces result;
    auto cover = covered.begin();
    for (auto [begin, end] : runs) {
        while (cover != covered.end() && cover->second <= begin) ++cover;
        for (auto it = cover; it != covered.end() && it->first < end && begin < end; ++it) {
            if (begin < it->first) result.emplace_back(begin, it->first);
            begin = std::max(begin, it->second);
        }
        if (begin < end) result.emplace_back(begin, end);
    }
    return result;
}

void storeChanged(std::uint64_t address, std::span<const std::byte> current, std::span<const std::byte> original, ChangedStore store, Pieces* stored = nullptr) {
    const auto writable = GuestMemory::DescribeCommitted(address, current.size(), true, GuestMemory::Protection::Logical);
    if (writable.whole) {
        writeChanged(address, current, original, store, stored);
        return;
    }
    const auto unchanged = [&](std::uint64_t from, std::uint64_t to) {
        const auto at = static_cast<std::size_t>(from - address);
        if (std::memcmp(current.data() + at, original.data() + at, static_cast<std::size_t>(to - from)) == 0) return;
        char message[192];
        std::snprintf(message, sizeof(message), "the GPU changed guest memory 0x%llx+0x%llx that is not writable (a direct memory page shared by several views; aliased writes are not implemented)", static_cast<unsigned long long>(from), static_cast<unsigned long long>(to - from));
        throw std::runtime_error(message);
    };
    auto cursor = address;
    for (const auto& [first, last] : writable.ranges) {
        if (cursor < first) unchanged(cursor, first);
        const auto at = static_cast<std::size_t>(first - address);
        const auto length = static_cast<std::size_t>(last - first);
        writeChanged(first, current.subspan(at, length), original.subspan(at, length), store, stored);
        cursor = last;
    }
    if (cursor < address + current.size()) unchanged(cursor, address + current.size());
}

void storeSparse(ImageMirror& mirror, std::uint64_t address, std::span<const std::byte> current, std::span<const std::byte> original, Pieces* stored = nullptr) {
    constexpr std::uint64_t block = 65536;
    const auto end = address + current.size();
    const auto forget = [&](std::uint64_t from, std::uint64_t to) {
        const auto at = static_cast<std::size_t>(from - address);
        if (from >= to || std::memcmp(current.data() + at, original.data() + at, static_cast<std::size_t>(to - from)) == 0) return;
        for (auto index = from / block - mirror.base / block; index <= (to - 1) / block - mirror.base / block; ++index) mirror.generations[static_cast<std::size_t>(index)] = 0;
    };
    auto pieces = GuestMemory::DescribeCommitted(address, current.size(), true, GuestMemory::Protection::Logical).ranges;
    if (!mirror.spans.empty()) pieces = piecesWithin(pieces, mirror.spans);
    auto cursor = address;
    for (const auto& [first, last] : pieces) {
        forget(cursor, first);
        const auto at = static_cast<std::size_t>(first - address);
        const auto length = static_cast<std::size_t>(last - first);
        writeChanged(first, current.subspan(at, length), original.subspan(at, length), GuestMemory::WriteChanged, stored);
        cursor = last;
    }
    forget(cursor, end);
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> mergeWrites(std::vector<std::pair<std::uint64_t, std::uint64_t>> writes) {
    std::sort(writes.begin(), writes.end());
    std::vector<std::pair<std::uint64_t, std::uint64_t>> merged;
    for (const auto& range : writes) {
        if (!merged.empty() && range.first < merged.back().second) merged.back().second = std::max(merged.back().second, range.second);
        else merged.push_back(range);
    }
    return merged;
}


}

void ForceCopyReadback(bool force) {
    copyReadbackForced.store(force, std::memory_order_relaxed);
}

std::uint64_t CopyReadbackBytes() {
    return CopyReadbackBytesRecorded().load(std::memory_order_relaxed);
}

AddressStoreStats AddressStoreCounters() {
    const auto& tally = AddressStoreTallies();
    return {tally.spanBytes.load(std::memory_order_relaxed), tally.comparedBytes.load(std::memory_order_relaxed), tally.copiedReferenceBytes.load(std::memory_order_relaxed), tally.readReferenceBytes.load(std::memory_order_relaxed), tally.gatheredBytes.load(std::memory_order_relaxed), tally.spilledBytes.load(std::memory_order_relaxed), tally.readbackBytes.load(std::memory_order_relaxed), tally.maskedBytes.load(std::memory_order_relaxed)};
}

void GuestBufferMemory::FilterShadowOverlayWrites(std::span<const std::pair<std::uint64_t, std::uint64_t>> pages) const {
    ::AgcDriver::Graphics::FilterShadowOverlayWrites(context.device, shadowOverlays, pages);
}

void GuestBufferMemory::NoteAddressStores(std::vector<std::pair<std::uint64_t, std::uint64_t>> pages, std::uint64_t generation, bool complete) {
    storedPages = mergeWrites(std::move(pages));
    if (!complete && addressStores) {
        for (const auto& ov : shadowOverlays) StorageTexture::PublishShadowsOnly(ov.begin, static_cast<std::size_t>(ov.end - ov.begin), PublishScope::Whole, "address-based heaps");
    } else if (!shadowOverlays.empty() && !storedPages->empty() && generation != 0) {
        AdvanceShadowOverlayWrites(context.device, shadowOverlays, *storedPages, generation);
    }
    for (auto& ov : shadowOverlays) ov.pin.reset();
}

void GuestBufferMemory::NoteStorePages(std::vector<StorePage> pages) {
    std::sort(pages.begin(), pages.end(), [](const StorePage& left, const StorePage& right) { return left.address < right.address; });
    storePageEntries = std::move(pages);
}

std::vector<GuestBufferMemory::StoreSpan> GuestBufferMemory::AddressStoreSpans() const {
    std::vector<StoreSpan> spans;
    if (!addressStores) return spans;
    for (auto at = writes.begin() + static_cast<std::ptrdiff_t>(declaredWrites); at != writes.end(); ++at) {
        const auto* region = owner(at->first, at->second);
        if (region == nullptr || region->mirror == nullptr) continue;
        const auto& mirror = *region->mirror;
        spans.push_back({at->first, at->second, mirrorAddress(mirror) + (at->first - mirror.base), mirror.resident != nullptr});
    }
    std::sort(spans.begin(), spans.end(), [](const StoreSpan& left, const StoreSpan& right) { return left.begin < right.begin; });
    return spans;
}

void GuestBufferMemory::addAddressStoreSpans() {
    if (!addressStores) return;
    declaredWrites = writes.size();
    const auto add = [&](const Region& region) {
        if (region.mirror == nullptr || !region.mirror->heap || !region.mirror->writable || !region.writable) return;
        const auto served = servedEnd(region);
        if (region.begin >= served) return;
        if (!region.mirror->sparse) {
            writes.emplace_back(region.begin, served);
            return;
        }
        for (const auto& [first, last] : clipPieces(region.mirror->committed, region.begin, served)) writes.emplace_back(first, last);
    };
    if (space != nullptr) {
        for (const auto& region : space->base) add(region);
    }
    for (const auto& region : regions) add(region);
}

void GuestBufferMemory::releaseHeapReferences() noexcept {
    for (auto& reference : heapReferences) ReferenceStorage::Shared().Return(std::move(reference.second));
    heapReferences.clear();
    heapReadbacks.clear();
    copyReadbacks.clear();
}

namespace {

constexpr std::uint32_t MirrorPublishRounds = 4;

void refreshResidentRange(ImageMirror& mirror, std::uint64_t begin, std::uint64_t end, bool whole = false) {
    constexpr std::uint64_t block = 65536;
    const auto from = std::max(mirror.base, begin / block * block);
    const auto to = std::min(mirror.base + mirror.bytes, (end + block - 1) / block * block);
    if (from >= to) return;
    std::vector<RefreshBlock> blocks;
    appendBlocks(blocks, mirror, from, to - from);
    const auto generation = GuestMemory::CollectWrites(from, static_cast<std::size_t>(to - from));
    for (auto& entry : blocks) entry.generation = whole ? 0 : generation;
    compareBlocks(blocks);
    StorageTexture::NoteMirrorPublishRefresh();
}

}

void GuestBufferMemory::publishIntoMirrors() {
    if (mirrorPublishes.empty()) return;
    GuestMemory::AssertGpuLockHeld("GuestBufferMemory::publishIntoMirrors");
    auto entries = std::move(mirrorPublishes);
    mirrorPublishes.clear();
    struct Work {
        StorageTexture* image;
        std::shared_ptr<ImageMirror> mirror;
        std::uint64_t begin;
        std::uint64_t end;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    };
    auto& state = Mirrors();
    const auto store = [](std::uint64_t begin, std::size_t bytes) {
        StorageTexture::NoteMirrorPublishFallback(StorageTexture::MirrorFallback::Copied, bytes);
        StorageTexture::FlushPending(begin, bytes, nullptr, "memory access");
    };
    std::vector<std::shared_ptr<ImageMirror>> held(entries.size());
    {
        std::lock_guard lock(state.mutex);
        for (std::size_t index = 0; index < entries.size(); ++index) {
            const auto found = state.entries.find(entries[index].base);
            if (found != state.entries.end() && found->second->serial == entries[index].serial && found->second->listed && found->second->resident != nullptr) held[index] = found->second;
        }
    }
    std::vector<Work> work;
    const auto* active = Recorder::Active();
    const bool recording = active != nullptr && active->Device() == context.device;
    for (std::size_t index = 0; index < entries.size(); ++index) {
        const auto& entry = entries[index];
        if (held[index] == nullptr) {
            store(entry.image->Descriptor().baseAddress, static_cast<std::size_t>(entry.image->GuestBytes()));
            continue;
        }
        auto& mirror = *held[index];
        const auto begin = std::max(entry.image->Descriptor().baseAddress, mirror.base);
        const auto end = std::min(entry.image->Descriptor().baseAddress + entry.image->GuestBytes(), mirror.base + mirror.bytes);
        if (begin >= end) continue;
        const auto bytes = static_cast<std::size_t>(end - begin);
        std::optional<std::vector<std::pair<std::uint64_t, std::uint64_t>>> ranges;
        const bool written = mirror.writable && WritesOverlap(begin, bytes);
        const auto pick = [&] {
            auto picked = entry.image->MirrorPublishRanges(begin, end);
            if (mirrorPublishHook != nullptr) mirrorPublishHook(true);
            return picked;
        };
        if (!recording) StorageTexture::NoteMirrorPublishFallback(StorageTexture::MirrorFallback::NoRecorder, bytes);
        else if (written) StorageTexture::NoteMirrorPublishFallback(StorageTexture::MirrorFallback::Written, bytes);
        else {
            if (mirrorPublishHook != nullptr) mirrorPublishHook(false);
            ranges = pick();
        }
        bool settled = true;
        if (ranges.has_value() && !ranges->empty() && !GuestMemory::UnchangedSince(begin, bytes, entry.since)) {
            settled = false;
            for (std::uint32_t round = 0; !settled && round < MirrorPublishRounds; ++round) {
                refreshResidentRange(mirror, begin, end);
                auto picked = pick();
                settled = !picked.has_value() || picked->empty() || *picked == *ranges;
                ranges = std::move(picked);
            }
            if (!settled) {
                StorageTexture::NoteMirrorPublishFallback(StorageTexture::MirrorFallback::Unsettled, bytes);
                ranges.reset();
            }
        }
        if (!ranges.has_value() || ranges->empty()) {
            if (!ranges.has_value()) StorageTexture::FlushPending(begin, bytes, nullptr, "memory access");
            if (auto* recorder = Recorder::Active(); recorder != nullptr && recorder->PendingWriteOverlaps(begin, bytes)) {
                Recorder::CountSync(4);
                ++state.syncs;
                recorder->Sync();
            }
            refreshResidentRange(mirror, begin, end, !settled);
            continue;
        }
        growResident(mirror, *ranges);
        work.push_back({entry.image.get(), held[index], begin, end, std::move(*ranges)});
    }
    ResidentBuffer::FlushChanged(context);
    for (auto& item : work) {
        std::shared_ptr<ResidentBuffer> resident;
        {
            std::lock_guard lock(state.mutex);
            if (item.mirror->listed) resident = item.mirror->resident;
        }
        if (resident == nullptr) {
            store(item.begin, static_cast<std::size_t>(item.end - item.begin));
            continue;
        }
        const StorageTexture::MirrorTarget target{resident->Handle(), resident->Origin(), item.mirror->serial, resident->UploadSerial(item.begin, item.end), resident};
        if (item.image->MirrorPublishCurrent(target, item.begin, item.end)) continue;
        static_cast<void>(item.image->PublishIntoMirror(target, item.ranges, item.begin, item.end));
        for (const auto& [from, to] : item.ranges) {
            for (auto index = from / 65536 - item.mirror->base / 65536; index <= (to - 1) / 65536 - item.mirror->base / 65536; ++index) item.mirror->imagePublished[static_cast<std::size_t>(index)] = 1;
        }
    }
}

void GuestBufferMemory::takeHeapReferences() {
    releaseHeapReferences();
    heapReferenceCopies.clear();
    pendingReferenceCopies.clear();
    const bool copied = !Recorder::InCompletion() && Recorder::Active() != nullptr;
    std::uint64_t readBytes = 0;
    for (const auto& [begin, end] : mergeWrites(Pieces(writes.begin(), writes.begin() + static_cast<std::ptrdiff_t>(addressStores ? declaredWrites : writes.size())))) {
        const auto* found = owner(begin, end);
        if (found == nullptr || found->mirror == nullptr || !found->mirror->heap || !found->mirror->writable) continue;
        Require(end <= found->end, "written range exceeds its heap mirror");
        auto& mirror = *found->mirror;
        const auto served = std::min(end, servedEnd(*found));
        if (begin >= served) continue;
        growResident(mirror, {{begin, served}});
        if (mirror.resident != nullptr) continue;
        if (copied) {
            pendingReferenceCopies.emplace_back(begin, served);
            continue;
        }
        const auto size = static_cast<std::size_t>(served - begin);
        auto storage = ReferenceStorage::Shared().Copy(mirror.buffer->Bytes().subspan(static_cast<std::size_t>(begin - mirror.base), size));
        heapReferences.emplace_back(begin, std::move(storage));
        readBytes += served - begin;
    }
    if (addressStores) AddressStoreTallies().readReferenceBytes.fetch_add(readBytes, std::memory_order_relaxed);
}

void GuestBufferMemory::recordHeapReferences() {
    if (pendingReferenceCopies.empty()) return;
    auto* recorder = Recorder::Active();
    Require(recorder != nullptr && !Recorder::InCompletion(), "heap mirror reference copies need an active recorder");
    VkAccessFlags covered = 0;
    VkPipelineStageFlags coveredStages = 0;
    const auto commands = recorder->Commands(PassBreak::WriteBack, &covered, &coveredStages);
    const auto timing = recorder->BeginGpuTiming(StagingCopyBackKey);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    Recorder::CountBarriers(Recorder::CommandClass::StagingOut);
    std::uint64_t copiedBytes = 0;
    for (const auto& [begin, end] : pendingReferenceCopies) {
        const auto& mirror = *owner(begin, end)->mirror;
        const auto bytes = end - begin;
        std::shared_ptr<Buffer> reference;
        if (mirror.resident != nullptr) {
            reference = mirror.resident->RecordReadback(commands, begin, bytes);
        } else {
            reference = std::make_shared<Buffer>(context, static_cast<std::size_t>(bytes), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
            CopyBuffer(context, commands, mirror.buffer->Handle(), begin - mirror.base, reference->Handle(), 0, bytes);
        }
        recorder->Keep(reference, static_cast<std::size_t>(bytes));
        heapReferenceCopies.emplace_back(begin, std::move(reference));
        copiedBytes += bytes;
    }
    pendingReferenceCopies.clear();
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
    Recorder::CountBarriers(Recorder::CommandClass::StagingOut);
    recorder->MarkCovered(covered, coveredStages);
    recorder->EndGpuTiming(timing, copiedBytes);
    if (addressStores) AddressStoreTallies().copiedReferenceBytes.fetch_add(copiedBytes, std::memory_order_relaxed);
}

std::span<const std::byte> GuestBufferMemory::heapReference(std::uint64_t begin) {
    if (const auto copied = std::find_if(heapReferenceCopies.begin(), heapReferenceCopies.end(), [&](const auto& entry) { return entry.first == begin; }); copied != heapReferenceCopies.end()) return copied->second->Bytes();
    if (const auto read = std::find_if(heapReferences.begin(), heapReferences.end(), [&](const auto& entry) { return entry.first == begin; }); read != heapReferences.end()) return read->second;
    return {};
}

void GuestBufferMemory::WriteBack() {
    Require(uploaded && !committed, "guest memory cannot be committed twice or before upload");
    const auto merged = mergeWrites(writes);
    const auto declared = addressStores ? mergeWrites(Pieces(writes.begin(), writes.begin() + static_cast<std::ptrdiff_t>(declaredWrites))) : Pieces{};
    // The CPU keeps running while the GPU works, so storing whole ranges would roll back its writes to
    // bytes the shader never touched. Only runs that differ from the uploaded copy are stored, and a
    // host copy leaves the bytes the CPU changed since its upload as they are.
    for (const auto& [begin, end] : merged) {
        const auto* found = owner(begin, end);
        Require(found != nullptr, "write-back range has no GPU owner");
        const auto& region = *found;
        const bool storeRuns = addressStores && region.mirror != nullptr && region.mirror->heap && region.mirror->writable;
        Pieces stored;
        Pieces* runs = storeRuns ? &stored : nullptr;
        // Every branch below but the direct, copied-back and staged ones stores from the CPU.
        if (storeRuns) {
            for (const auto& [first, last] : clipPieces(declared, begin, end)) Recorder::NoteWrittenBack(first, static_cast<std::size_t>(last - first));
        } else if (region.direct == nullptr && !(region.gpuCopy && (region.copiedBack || region.deviceLocal)) && !(region.mirror != nullptr && !region.mirror->writable)) {
            Recorder::NoteWrittenBack(begin, static_cast<std::size_t>(end - begin));
        }
        if (region.direct != nullptr) {
            // The GPU wrote imported guest memory directly; page write watching did not see it.
            StorageTexture::StampKeepingNewerResults(begin, static_cast<std::size_t>(end - begin), directWritesGeneration, [&] { return KeepNewerDepthUnits(begin, static_cast<std::size_t>(end - begin), directWritesOrder, [&] { return GuestMemory::MarkPossiblyWritten(begin, static_cast<std::size_t>(end - begin)); }); });
            continue;
        }
        if (region.mirror != nullptr) {
            if (!region.mirror->writable) continue;
            Require(end <= region.end, "write-back range exceeds its GPU owner");
            // The shadow is what the GPU started from; it then takes the mirror's bytes so the next
            // refresh does not mistake the GPU's results for a guest change.
            auto& mirror = *region.mirror;
            const auto offset = static_cast<std::size_t>(begin - mirror.base);
            const auto served = std::min(end, servedEnd(region));
            if (mirror.heap && begin >= served) continue;
            const auto length = static_cast<std::size_t>((mirror.heap ? served : end) - begin);
            if (mirror.heap) {
                auto& tally = AddressStoreTallies();
                if (storeRuns) tally.spanBytes.fetch_add(length, std::memory_order_relaxed);
                const auto store = [&](std::uint64_t first, std::span<const std::byte> current, std::span<const std::byte> original) {
                    if (mirror.sparse) storeSparse(mirror, first, current, original, runs);
                    else storeChanged(first, current, original, GuestMemory::WriteChanged, runs);
                };
                const auto maskedOriginal = [](const StorePage& entry, std::uint64_t at, std::uint64_t first, std::span<const std::byte> current) {
                    std::vector<std::byte> original(current.begin(), current.end());
                    for (std::size_t index = 0; index < current.size(); ++index) {
                        const auto bit = static_cast<std::size_t>(first - at) + index;
                        if (((entry.mask[bit / 32u] >> (bit % 32u)) & 1u) != 0u) original[index] = ~current[index];
                    }
                    return original;
                };
                if (mirror.resident != nullptr) {
                    auto& resident = *mirror.resident;
                    const auto exact = [&](std::uint64_t first, std::span<const std::byte> current) {
                        std::vector<std::byte> original(current.size());
                        resident.Read(first, original);
                        store(first, current, original);
                        resident.Store(first, current);
                        if (storeRuns) tally.comparedBytes.fetch_add(current.size(), std::memory_order_relaxed);
                    };
                    for (const auto& [first, last] : addressStores ? clipPieces(declared, begin, served) : Pieces{{begin, served}}) {
                        const auto readback = std::find_if(heapReadbacks.begin(), heapReadbacks.end(), [&](const auto& entry) { return entry.first <= first && last - entry.first <= entry.second->Bytes().size(); });
                        std::vector<std::byte> current(static_cast<std::size_t>(last - first));
                        if (readback != heapReadbacks.end()) std::memcpy(current.data(), readback->second->Bytes().data() + (first - readback->first), current.size());
                        else resident.ReadDevice(first, current);
                        exact(first, current);
                    }
                    const auto pages = storeRuns && storedPages.has_value() ? clipPieces(*storedPages, begin, served) : Pieces{};
                    constexpr std::uint64_t page = ShaderRecompiler::BdaAbi::StorePageBytes;
                    for (const auto& [from, to] : pages) {
                        for (auto at = from / page * page; at < to; at += page) {
                            const auto first = std::max(at, from);
                            const auto last = std::min(at + page, to);
                            const auto entry = std::lower_bound(storePageEntries.begin(), storePageEntries.end(), at, [](const StorePage& candidate, std::uint64_t address) { return candidate.address < address; });
                            const bool found = entry != storePageEntries.end() && entry->address == at;
                            std::vector<std::byte> current(static_cast<std::size_t>(last - first));
                            if (found) std::memcpy(current.data(), entry->data.data() + (first - at), current.size());
                            if (resident.Block(first) == nullptr) {
                                Require(found, "a page stored through an address into an unbound heap mirror block has no store page");
                                store(first, current, maskedOriginal(*entry, at, first, current));
                                tally.spilledBytes.fetch_add(current.size(), std::memory_order_relaxed);
                                tally.comparedBytes.fetch_add(current.size(), std::memory_order_relaxed);
                                continue;
                            }
                            if (found) {
                                tally.gatheredBytes.fetch_add(current.size(), std::memory_order_relaxed);
                            } else {
                                Require(!Recorder::InCompletion(), "a page stored through an address into a resident heap mirror was not gathered");
                                resident.ReadDevice(first, current);
                                tally.readbackBytes.fetch_add(current.size(), std::memory_order_relaxed);
                            }
                            exact(first, current);
                        }
                    }
                } else {
                    const auto mapped = [&](std::uint64_t first, std::uint64_t last) { return mirror.buffer->Bytes().subspan(static_cast<std::size_t>(first - mirror.base), static_cast<std::size_t>(last - first)); };
                    for (const auto& [first, last] : addressStores ? clipPieces(declared, begin, served) : Pieces{{begin, served}}) {
                        const auto reference = heapReference(first);
                        Require(reference.size() == last - first, "heap mirror write-back has no reference");
                        if (storeRuns) tally.comparedBytes.fetch_add(last - first, std::memory_order_relaxed);
                        store(first, mapped(first, last), reference);
                        AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::BufferWriteBack, last - first);
                    }
                    const auto pages = storeRuns && storedPages.has_value() ? clipPieces(*storedPages, begin, served) : Pieces{};
                    constexpr std::uint64_t page = ShaderRecompiler::BdaAbi::StorePageBytes;
                    for (const auto& [from, to] : pages) {
                        for (auto at = from / page * page; at < to; at += page) {
                            const auto first = std::max(at, from);
                            const auto last = std::min(at + page, to);
                            const auto entry = std::lower_bound(storePageEntries.begin(), storePageEntries.end(), at, [](const StorePage& candidate, std::uint64_t address) { return candidate.address < address; });
                            Require(entry != storePageEntries.end() && entry->address == at, "a page stored through an address into a copy-backed heap mirror has no store mask");
                            const auto current = mapped(first, last);
                            store(first, current, maskedOriginal(*entry, at, first, current));
                            tally.maskedBytes.fetch_add(current.size(), std::memory_order_relaxed);
                            AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::BufferWriteBack, current.size());
                            tally.comparedBytes.fetch_add(current.size(), std::memory_order_relaxed);
                        }
                    }
                }
                if (runs != nullptr) Recorder::NoteWrittenBack(outside(stored, declared));
                continue;
            }
            const auto current = mirror.buffer->Bytes().subspan(offset, length);
            GuestMemory::WriteChanged(begin, current, std::span<const std::byte>(mirror.shadow).subspan(offset, length));
            std::memcpy(mirror.shadow.data() + offset, current.data(), length);
            AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::BufferWriteBack, length);
            continue;
        }
        if (region.gpuCopy) {
            Require(region.buffer != nullptr && end <= region.end, "write-back range exceeds its GPU owner");
            if (region.copiedBack) {
                // The GPU copied the written sub-range back into the import; page write watching
                // did not see it.
                StorageTexture::StampKeepingNewerResults(begin, static_cast<std::size_t>(end - begin), directWritesGeneration, [&] { return KeepNewerDepthUnits(begin, static_cast<std::size_t>(end - begin), directWritesOrder, [&] { return GuestMemory::MarkPossiblyWritten(begin, static_cast<std::size_t>(end - begin)); }); });
                continue;
            }
            static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
            if (region.deviceLocal) {
                // A staged region's use recorded no copy-back (it threw before RecordCopyBacks):
                // the results stay in the shadow, which has no mapping to store from; counted
                // once, when the build is destroyed or reused.
                continue;
            }
            // No copy-back was recorded (a synchronous draw): the staging bytes of the written
            // sub-range are stored whole, which is what the copy-back would have done. There is no
            // reference copy to diff against (the copy in never passed through the CPU).
            GuestMemory::Write(begin, region.buffer->Bytes().subspan(static_cast<std::size_t>(begin - region.begin), static_cast<std::size_t>(end - begin)));
            AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::BufferWriteBack, end - begin);
            if (profile) Copies().stagingStores.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        Require(region.buffer != nullptr && region.writable && end <= region.end, "write-back range exceeds its GPU owner");
        static const bool traceBig = std::getenv("APS5_TRACE_BIGBUF") != nullptr;
        const auto readback = std::find_if(copyReadbacks.begin(), copyReadbacks.end(), [&](const auto& entry) { return entry.first == begin; });
        if (traceBig && end - begin >= (1u << 20u)) std::fprintf(stderr, "[bigbuf] writeback 0x%llx+0x%llx sparse=%d readback=%d\n", static_cast<unsigned long long>(begin), static_cast<unsigned long long>(end - begin), region.sparse ? 1 : 0, readback != copyReadbacks.end() ? 1 : 0);
        if (!region.sparse) {
            const auto first = static_cast<std::size_t>(begin - region.begin);
            // The readback stops at the buffer end, so it can be shorter than the written range: store what was read back.
            const auto length = readback != copyReadbacks.end() ? std::min(static_cast<std::size_t>(end - begin), readback->second->Bytes().size()) : static_cast<std::size_t>(end - begin);
            const auto current = readback != copyReadbacks.end() ? readback->second->Bytes().first(length) : region.buffer->Bytes().subspan(first, length);
            Require(current.size() == length, "copy readback does not match its write-back");
            storeChanged(begin, current, std::span<const std::byte>(region.uploaded).subspan(static_cast<std::size_t>(begin - region.uploadedBegin), length), GuestMemory::WriteChangedKeepingGuest);
            AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::BufferWriteBack, length);
            continue;
        }
        std::size_t packed = 0;
        for (const auto& [first, last] : region.backed) {
            const auto from = std::max(first, begin);
            const auto to = std::min({last, end, readback != copyReadbacks.end() ? begin + readback->second->Bytes().size() : end});
            if (from < to) {
                const auto length = static_cast<std::size_t>(to - from);
                const auto current = readback != copyReadbacks.end() ? readback->second->Bytes().subspan(static_cast<std::size_t>(from - begin), length) : region.buffer->Bytes().subspan(static_cast<std::size_t>(from - region.begin), length);
                storeChanged(from, current, std::span<const std::byte>(region.uploaded).subspan(packed + static_cast<std::size_t>(from - first), length), GuestMemory::WriteChangedKeepingGuest);
                AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::BufferWriteBack, length);
            }
            packed += static_cast<std::size_t>(last - first);
        }
    }
    committed = true;
    lease.clear();
    space.reset();
    releaseHeapReferences();
    heapReferenceCopies.clear();
    storedPages.reset();
    storePageEntries.clear();
    for (auto& ov : shadowOverlays) ov.pin.reset();
    shadowOverlays.clear();
    residentOverlays = false;
}

std::optional<std::vector<std::pair<std::uint64_t, std::uint64_t>>> GuestBufferMemory::DirectRegions() const {
    if (!uploaded || committed || !shadowOverlays.empty()) return std::nullopt;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> result;
    if (space != nullptr) {
        for (const auto& region : space->base) {
            if (region.direct == nullptr && (region.mirror == nullptr || region.mirror->writable || region.mirror->heap)) return std::nullopt;
            result.emplace_back(region.begin, region.end);
        }
    }
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    const bool sameDevice = state.device == context.device;
    for (const auto& region : regions) {
        // A read-only mirror is as fixed as an import: its bytes and VkBuffer never change while its
        // A staged region is keyed by its import like one bound in place: the import is the source
        // of its copy-in and the destination of its copy-back, both recorded per use.
        const bool fixedMirror = region.mirror != nullptr && !region.mirror->writable && !region.mirror->heap;
        const bool staged = region.gpuCopy && region.deviceLocal;
        if (region.direct == nullptr && !fixedMirror && !staged) return std::nullopt;
        if (staged) {
            // A later use copies from `copySource` again, so it must still be the import serving
            // the range (the flush before the copy-in can retire and remake imports): the serial
            // the caller records names the current import, and its buffer must be that one.
            const auto* entry = sameDevice ? findImport(state, region.begin, region.end) : nullptr;
            if (entry == nullptr || entry->buffer != region.copySource) return std::nullopt;
        }
        if (region.direct != nullptr && (!sameDevice || findImport(state, region.begin, region.begin + 1) != region.direct)) return std::nullopt;
        result.emplace_back(region.begin, inPlaceEnd(region));
    }
    return result;
}

std::vector<GuestBufferMemory::CutRegion> GuestBufferMemory::CutRegions() const {
    std::vector<CutRegion> result;
    if (!uploaded || committed) return result;
    for (const auto& region : regions) {
        if (region.direct == nullptr || !region.runCut) continue;
        result.push_back({region.begin, region.end, inPlaceEnd(region)});
    }
    return result;
}

std::uint64_t GuestBufferMemory::inPlaceEnd(const Region& region) {
    return region.direct != nullptr && region.runCut ? std::min(region.end, region.direct->base + region.direct->bytes) : region.end;
}

bool GuestBufferMemory::addressWritable(const Region& region) {
    return region.direct != nullptr && region.writable;
}

void GuestBufferMemory::InPlaceReads(std::vector<std::pair<std::uint64_t, std::uint64_t>>& result) const {
    result.clear();
    if (!uploaded || committed) return;
    if (space != nullptr) {
        for (const auto& region : space->base) {
            if (region.direct != nullptr) result.emplace_back(region.begin, region.end);
        }
    }
    for (const auto& region : regions) {
        if (region.direct != nullptr) result.emplace_back(region.begin, inPlaceEnd(region));
    }
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> GuestBufferMemory::InPlaceReads() const {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> result;
    InPlaceReads(result);
    return result;
}

std::optional<GuestBufferMemory::SplitReads> GuestBufferMemory::SplitInPlaceReads() const {
    if (!uploaded || committed || space == nullptr || space->directReads == nullptr) return std::nullopt;
    SplitReads split{space->directReads, {}};
    for (const auto& region : regions) {
        if (region.direct != nullptr) split.own.emplace_back(region.begin, region.end);
    }
    return split;
}

bool GuestBufferMemory::InPlaceReadsOverlap(std::uint64_t address, std::size_t bytes) const {
    if (!uploaded || committed) return false;
    const auto end = address + bytes;
    const auto overlaps = [&](const auto& region, std::uint64_t regionEnd) { return region.direct != nullptr && address < regionEnd && region.begin < end; };
    if (space != nullptr && std::any_of(space->base.begin(), space->base.end(), [&](const auto& region) { return overlaps(region, region.end); })) return true;
    return std::any_of(regions.begin(), regions.end(), [&](const auto& region) { return overlaps(region, inPlaceEnd(region)); });
}

bool GuestBufferMemory::DescriptorRangesOverlap(std::uint64_t address, std::size_t bytes, std::span<const std::pair<std::uint64_t, std::uint64_t>> superseded) const {
    const auto end = address + bytes;
    const auto overlaps = [&](const auto& range) { return address < range.second && range.first < end; };
    if (std::any_of(writes.begin(), writes.end(), overlaps)) return true;
    std::vector<bool> used(superseded.size(), false);
    for (const auto& range : reads) {
        if (!overlaps(range)) continue;
        std::size_t match = 0;
        while (match < superseded.size() && (used[match] || superseded[match] != range)) ++match;
        if (match == superseded.size()) return true;
        used[match] = true;
    }
    return false;
}

void GuestBufferMemory::DeviceReads(std::vector<std::pair<std::uint64_t, std::uint64_t>>& result) const {
    result.clear();
    if (!uploaded || committed) return;
    if (space != nullptr) {
        for (const auto& region : space->base) {
            if (region.direct != nullptr || region.mirror != nullptr) result.emplace_back(region.begin, region.end);
        }
    }
    for (const auto& region : regions) {
        if (region.direct != nullptr || region.mirror != nullptr) result.emplace_back(region.begin, region.end);
    }
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> GuestBufferMemory::DeviceReads() const {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> result;
    DeviceReads(result);
    return result;
}

void GuestBufferMemory::AddressStores(std::vector<std::pair<std::uint64_t, std::uint64_t>>& result) const {
    result.clear();
    if (!uploaded || committed) return;
    if (space != nullptr) {
        for (const auto& region : space->base) {
            if (addressWritable(region)) result.emplace_back(region.begin, inPlaceEnd(region));
        }
    }
    for (const auto& region : regions) {
        if (addressWritable(region)) result.emplace_back(region.begin, inPlaceEnd(region));
    }
}

void GuestBufferMemory::RecordStagingCopies(Recorder& recorder) {
    ResidentBuffer::FlushChanged(context);
    publishIntoMirrors();
    if (!uploaded || committed) return;
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    std::vector<Region*> copies;
    if (std::any_of(regions.begin(), regions.end(), [](const Region& region) { return region.gpuCopy && region.deviceLocal && (!region.copiedBack || region.deferBack); })) recorder.CloseRunOwing(this);
    for (auto& region : regions) {
        if (!region.gpuCopy || !region.deviceLocal) continue;
        // The previous use's copy-back was recorded by its MarkGpuWrites (or never, when that use
        // threw first: counted); this use records its own after its work, from the shadow this
        // copy-in refills. The import is the one the region was taken from (the caller checked its
        // serial), so the copy source still stands.
        if (!region.copiedBack && profile) Copies().stagedLost.fetch_add(1, std::memory_order_relaxed);
        region.copiedBack = false;
        region.passShadow.reset();
        copies.push_back(&region);
    }
    if (copies.empty()) return;
    Require(Recorder::Active() == &recorder, "staging copies recorded into a recorder that is not the device's");
    for (const auto* region : copies) {
        recorder.OpenBatch();
        flushStorageOverViews(region->begin, region->end, "cached copied buffer region");
    }
    if (profile) Copies().stagedReused.fetch_add(copies.size(), std::memory_order_relaxed);
    recordGpuCopies(copies, false, false);
}

std::uint64_t ImageMirrorSerial(const Context& context, std::uint64_t address, std::size_t bytes) {
    if (bytes == 0 || bytes > std::numeric_limits<std::uint64_t>::max() - address || !mirrorsEnabled()) return 0;
    // A replaced Range expires the mirror (findMirror), and a replacement mirror has a new serial.
    const auto mirror = findMirror(context, address, address + bytes);
    return mirror != nullptr && !mirror->writable ? mirror->serial : 0;
}

static std::uint64_t NextHostImportSerial() {
    static std::uint64_t serials = 0;
    return ++serials;
}

std::uint64_t HostImportSerial(const Context& context, std::uint64_t address, std::size_t bytes, bool reconcile) {
    if (context.hostImportAlignment == 0 || bytes == 0 || bytes > std::numeric_limits<std::uint64_t>::max() - address) return 0;
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    // An import whose registered range changed must not be reused: reconcile first, as an upload
    // does (the walk only runs when the registry changed since the last one).
    if (reconcile && GuestAllocations::GuestAllocationsGeneration_nid_postfix() != state.refreshedGeneration && !refreshedFromLoggedChanges(context, state)) static_cast<void>(refreshImports(context, state, GuestAllocations::GuestAllocationsAcquire_nid_postfix()));
    auto found = state.imports.upper_bound(address);
    if (found == state.imports.begin()) return 0;
    --found;
    auto& entry = found->second;
    if (address < entry.base || address + bytes > entry.base + entry.bytes) return 0;
    // Serials are handed out on first use: a fresh import starts at 0, so one made after an earlier
    // import of the same range was dropped can never repeat that import's serial.
    if (entry.serial == 0) entry.serial = NextHostImportSerial();
    return entry.serial;
}

bool HostImportView(const Context& context, std::uint64_t address, std::size_t bytes, VkDescriptorBufferInfo& view, std::uint64_t& serial) {
    if (context.hostImportAlignment == 0 || bytes == 0 || bytes > std::numeric_limits<std::uint64_t>::max() - address) return false;
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    auto found = state.imports.upper_bound(address);
    if (found == state.imports.begin()) return false;
    --found;
    auto& entry = found->second;
    if (entry.buffer == VK_NULL_HANDLE || address < entry.base || address + bytes > entry.base + entry.bytes) return false;
    const auto offset = address - (entry.base - entry.lead);
    const auto alignment = std::max<VkDeviceSize>(context.limits.minStorageBufferOffsetAlignment, 4);
    if (offset % alignment != 0) return false;
    if (entry.serial == 0) entry.serial = NextHostImportSerial();
    serial = entry.serial;
    view = {entry.buffer, static_cast<VkDeviceSize>(offset), static_cast<VkDeviceSize>(bytes)};
    return true;
}

bool HostImportsUnchanged(const Context& context, const HostImportsProof& proof) {
    if (proof.device == VK_NULL_HANDLE || proof.device != context.device) return false;
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    return state.device == proof.device && state.epoch == proof.epoch && state.refreshedGeneration == proof.refreshedGeneration && !importsStale(context, state);
}

bool TouchHostImportsIfUnchanged(const Context& context, const HostImportsProof& proof, std::span<const HostImport* const> imports) {
    if (proof.device == VK_NULL_HANDLE || proof.device != context.device) return false;
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    if (state.device != proof.device || state.epoch != proof.epoch || state.refreshedGeneration != proof.refreshedGeneration || importsStale(context, state)) return false;
    for (const auto* import : imports) import->lastUse = ++state.useCounter;
    return true;
}

bool HostImportsReconciledUnchanged(const Context& context, const HostImportsProof& proof) {
    if (proof.device == VK_NULL_HANDLE || proof.device != context.device) return false;
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    if (state.device != proof.device) return false;
    if (GuestAllocations::GuestAllocationsGeneration_nid_postfix() != state.refreshedGeneration && !refreshedFromLoggedChanges(context, state)) refreshImports(context, state, GuestAllocations::GuestAllocationsAcquire_nid_postfix());
    return state.device == proof.device && state.epoch == proof.epoch && state.inserted == proof.inserted;
}

std::uint64_t RetiredImportSerial() {
    return retiredImports.load(std::memory_order_acquire);
}

void SetDeviceLocalFullForTests(bool full) {
    deviceLocalFullForTests.store(full, std::memory_order_relaxed);
}

std::uint64_t StagingShadowsRefused() {
    return Copies().stagingRefused.load(std::memory_order_relaxed);
}

std::uint64_t ChangedCopySnapshotBytes() {
    return changedCopySnapshotBytes.load(std::memory_order_relaxed);
}

std::uint64_t ChangedCopySnapshotsMade() {
    return changedCopySnapshotsMade.load(std::memory_order_relaxed);
}

HostImportsProof HostImportsIdentity(const Context& context) {
    auto& state = Imports();
    std::lock_guard lock(state.mutex);
    if (importsStale(context, state)) return {};
    return {state.device, state.epoch, state.refreshedGeneration, state.inserted};
}

}
