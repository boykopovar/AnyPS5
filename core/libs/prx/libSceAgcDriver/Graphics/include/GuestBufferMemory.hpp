#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_GUESTBUFFERMEMORY_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_GUESTBUFFERMEMORY_HPP

#include "prx/libSceAgcDriver/Graphics/include/ResidentOwed.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "BdaAbi.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {

std::uint64_t GuestAliasSerial();

std::vector<std::pair<std::uint64_t, std::uint64_t>> GuestViewsOf(std::uint64_t address, std::size_t bytes);
void FlushGpuWritesAtEveryView(std::uint64_t address, std::size_t bytes);

void ShutdownGuestBufferWorkers();

struct GuestMemorySnapshot {
    std::uint64_t address;
    std::span<const std::byte> bytes;
    bool compared = false;
};

// A guest allocation imported with VK_EXT_external_memory_host, usable by the GPU in place.
struct HostImport {
    std::uint64_t base;
    std::uint64_t bytes;
    VkBuffer buffer;
    VkDeviceMemory memory;
    VkDeviceAddress address;
    void* alias = nullptr;
    std::shared_ptr<const GuestAllocations::Range> range {};
    std::vector<std::shared_ptr<const GuestAllocations::Range>> ranges {};
    // Identity for the life of this import (see HostImportSerial); 0 until first asked for.
    mutable std::uint64_t serial = 0;
    bool unwatched = false;
    bool settleOnDemand = false;
    bool dmaBuf = false;
    bool joined = false;
    bool label = false;
    std::shared_ptr<void> chunk;
    mutable std::uint64_t lastUse = 0;
    std::uint64_t lead = 0;
    std::uint64_t memoryBase = 0;
    std::uint64_t pinnedBytes = 0;
    std::uint64_t knownZeroBytes = 0;
    std::uint32_t memoryType = std::numeric_limits<std::uint32_t>::max();
    std::uint64_t backingSerial = 0;
    mutable std::uint64_t spaceSerial = 0;
    bool carried = false;
};

inline VkDeviceSize HostImportOffset(const HostImport& import, std::uint64_t address) {
    return address - import.base + import.lead;
}

inline bool HostImportDeviceLocal(const Context& context, const HostImport& import) {
    return import.memoryType < context.memory.memoryTypeCount && (context.memory.memoryHeaps[context.memory.memoryTypes[import.memoryType].heapIndex].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0;
}

struct HostImportStart {
    std::uint64_t guest;
    VkDeviceAddress device;
};

inline HostImportStart HostImportBufferStart(const HostImport& import) {
    return {import.base - import.lead, import.address - import.lead};
}

inline VkDeviceAddress HostImportDeviceAddress(const HostImport& import, std::uint64_t address) {
    return HostImportBufferStart(import).device + HostImportOffset(import, address);
}

enum class ImportWatch : std::uint8_t { Watch, Unwatch };
enum class SnapshotService : std::uint8_t { Served, Outside, Partial, Changed };

struct ImportProbe {
    const char* failure = nullptr;
    VkResult result = VK_SUCCESS;
    std::uint32_t pages = 0;
    std::uint32_t writtenAtImport = 0;
    std::uint32_t writtenAfterSubmit = 0;
    std::uint32_t writtenAfterSecondSubmit = 0;
    std::uint32_t writtenDuringSettle = 0;
    std::uint32_t writtenAfterSettle = 0;
    std::uint32_t writtenByCpu = 0;
    std::uint32_t writtenAfterFill = 0;
    std::uint32_t staleAfterFill = 0;
};

ImportProbe ProbeImportWriteProtection(const Context& context);
ImportProbe ProbeDmaBufImportWriteProtection(const Context& context, bool sparse = false);
ImportWatch PrepareImportWatch(const Context& context);
void SetImportWatch(const Context& context, ImportWatch watch);
bool DmaBufImportSelected(const Context& context);
bool SparseDmaBufImportSelected(const Context& context);

enum class ImportRequester : std::uint8_t { Map, Build, Access, Join, Segment, ColorTarget, Label };
inline constexpr std::size_t ImportRequesterCount = 7;

struct HostImportRequesterCounts {
    std::uint64_t made = 0;
    std::uint64_t madeBytes = 0;
    std::uint64_t refused = 0;
    std::uint64_t refusedBytes = 0;
    std::uint64_t failed = 0;
    std::uint64_t remembered = 0;
    std::uint64_t deferredByHostStores = 0;
    std::uint64_t fenced = 0;
    std::uint64_t unfenced = 0;
};

struct HostImportCounts {
    std::uint64_t live = 0;
    std::uint64_t liveBytes = 0;
    std::array<HostImportRequesterCounts, ImportRequesterCount> requesters{};
    std::uint64_t growing = 0;
    std::uint64_t budgetChecks = 0;
    std::uint64_t retiredPinnedBytes = 0;
    std::uint64_t credited = 0;
    std::uint64_t creditedBytes = 0;
    std::uint64_t labelBytes = 0;
    std::uint64_t idleReleased = 0;
    std::uint64_t idleReleasedBytes = 0;
};

const char* ImportRequesterName(ImportRequester requester);
HostImportCounts HostImportCounters();
std::string FormatHostImportCounts(const HostImportCounts& counts);
void ReportHostImports();
void SetHostImportIdle(std::chrono::steady_clock::duration idle);

struct HostImportUse {
    bool measured = false;
    std::uint64_t imports = 0;
    std::uint64_t bytes = 0;
    std::uint64_t retiredPinned = 0;
    std::uint64_t direct = 0;
    std::uint64_t mapped = 0;
    std::uint64_t knownZero = 0;
    double walkMs = 0.0;
};

HostImportUse MeasureHostImportUse();
std::string FormatHostImportUse(const HostImportUse& use);
void ReportHostImportUse();

// The host import of the registered allocation containing [address, address + bytes), made on demand
// (alignment and budget permitting), or null. Bytes at `address` are at `HostImportOffset(*import,
// address)` in the import's buffer.
const HostImport* HostImportFor(const Context& context, std::uint64_t address, std::size_t bytes, ImportRequester requester = ImportRequester::Access);
bool HostImportUsesDmaBuf(const Context& context, std::uint64_t address, std::size_t bytes);
const HostImport* ExistingHostImportFor(const Context& context, std::uint64_t address, std::size_t bytes);
const HostImport* HostImportJoinedFor(const Context& context, std::uint64_t address, std::size_t bytes);
struct HostImportCopy {
    VkBuffer buffer;
    VkDeviceSize offset;
    VkDeviceSize bytes;
};
std::vector<HostImportCopy> ExistingHostImportCopies(const Context& context, std::uint64_t address, std::size_t bytes);
void RequireGpuLockBeforeImports(const char* where);
bool ImportsHeldByThisThread();
bool WatchedAfterSettle(const Context& context, std::uint64_t address, std::size_t bytes);
bool SettleOwnImports(const Context& context, std::uint64_t address, std::size_t bytes);
std::shared_ptr<HostImport> UnregisteredHostImport(const Context& context, std::uint64_t address, std::size_t bytes);
void SetHostImportWindow(std::uint64_t bytes);
// Tests: the window of one large registered range (64 MiB) and the import budget (0: the configured one).
void SetHostImportRangeWindow(std::uint64_t bytes);
void SetHostImportBudget(std::uint64_t bytes);
std::uint64_t HostImportBudgetFor(const VkPhysicalDeviceMemoryProperties& memory, const VkPhysicalDeviceMemoryBudgetPropertiesEXT* reported, std::uint64_t configured, std::uint64_t liveBytes);
bool HostImportsInHeapUsage(VkDriverId driver);
VkPhysicalDeviceMemoryBudgetPropertiesEXT UsageWithoutHostImports(const VkPhysicalDeviceMemoryProperties& memory, VkPhysicalDeviceMemoryBudgetPropertiesEXT reported, std::uint64_t liveBytes, bool importsInUsage);
std::uint64_t GrownHostImportBudget(std::uint64_t configured, std::uint64_t granted, std::uint64_t usage, std::uint64_t liveBytes);
std::uint64_t HostImportBudgetWith(std::uint64_t configured, bool set, std::uint64_t reported, bool allocationFailed, std::uint64_t ceiling);
void SetAddressCopyLimit(std::uint64_t bytes);
void SetHostImportDeferredSettles(bool enabled);
void SetHeapMirrorRetry(bool enabled);
void SetImportRetireCredit(bool enabled);
// The larger of 6 GiB and half the physical memory, at most the largest host heap less the larger of 2 GiB and half
// that heap: the other half stays for the buffers, mirrors and textures that share it.
std::uint64_t HostImportBudget(const VkPhysicalDeviceMemoryProperties& memory, std::uint64_t physicalBytes);
void SetHostImportMaxBytes(std::uint64_t bytes);
void SetHostImportPieceBytes(std::uint64_t bytes);
std::uint64_t CarriedHostImports();
std::uint64_t HostImportLiveBytes();
// A flip ends a frame: an import used in the current or the previous frame is never evicted for another one.
void NoteHostImportFrame();
std::uint64_t HostImportFramesEnded();
std::uint64_t HostImportEpoch();
std::uint64_t HostImportBudgetRemaining(const Context& context);
struct HostImportSettleCounts {
    std::uint64_t submitted = 0;
    std::uint64_t waited = 0;
    std::uint64_t rewatched = 0;
    std::uint64_t parked = 0;
    std::uint64_t unmapWaits = 0;
    std::uint64_t keptCompared = 0;
};
HostImportSettleCounts HostImportSettles();
// Tests: how many imports settleImport has used on the settle queue.
std::uint64_t HostImportsSettled();
bool ImportMappedRanges(const Context& context, const GuestAllocations::Mapped& ranges, std::uint64_t generation, bool adoptDevice);
// Whether an existing import covers [address, address + bytes), without reconciling the imports
// with the registry or making one (HostImportFor may take a registry lease): a hint for choices
// made outside the device lock (a sampled texture's path, a dispatch's pre-sync); the path taken
// re-checks with HostImportFor when it binds the import.
bool HostImportOverlaps(const Context& context, std::uint64_t address, std::size_t bytes);
bool HostImportCovers(const Context& context, std::uint64_t address, std::size_t bytes);
bool HostImportSegmentsCover(const Context& context, std::uint64_t address, std::size_t bytes);
bool ReadTrappableHostImportCovers(const Context& context, std::uint64_t address, std::size_t bytes, std::uint64_t page);
std::vector<std::pair<std::uint64_t, std::uint64_t>> HostImportsRefusedOverReadTraps();
bool ComparedHostImportCovers(const Context& context, std::uint64_t address, std::size_t bytes);
std::uint64_t HostImportSetGeneration();
struct RegisteredPiece {
    std::uint64_t address;
    std::uint64_t bytes;
    bool writable;
    bool gpu;
};
bool RegisteredReadableCovers(std::uint64_t address, std::size_t bytes, std::vector<RegisteredPiece>* pieces = nullptr);
bool RegisteredAroundUnreadable(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges);
std::uint64_t RegisteredReadableEnd(std::uint64_t address);
std::uint64_t RegisteredReadableRunEnd(std::uint64_t address, std::uint64_t bytes);

// A persistent device copy of one registered range of the main guest image (which cannot be host
// imported); see GuestBufferMemory.cpp.
struct ImageMirror;
class Recorder;
class StorageTexture;

struct MirrorPublishEntry {
    std::shared_ptr<StorageTexture> image;
    std::uint64_t base = 0;
    std::uint64_t serial = 0;
    std::uint64_t since = 0;
};

template<typename TRange>
void OverlappedRanges(std::span<const TRange> sorted, std::size_t first, std::span<const std::pair<std::uint64_t, std::uint64_t>> writes, std::vector<std::size_t>& indices) {
    indices.clear();
    for (const auto& [begin, end] : writes) {
        auto it = std::partition_point(sorted.begin() + static_cast<std::ptrdiff_t>(first), sorted.end(), [&](const TRange& range) { return range.end <= begin; });
        for (; it != sorted.end() && it->begin < end; ++it) indices.push_back(static_cast<std::size_t>(it - sorted.begin()));
    }
    std::sort(indices.begin(), indices.end());
    indices.erase(std::unique(indices.begin(), indices.end()), indices.end());
}

// Identity of the import serving [address, address + bytes): a serial unique for the life of one
// import, 0 when no import serves the range. An equal serial later means the same VkBuffer still
// backs the range (a re-import gets a new serial), which is what a descriptor set written against it
// needs to stay valid (see the ShaderResources cache). With `reconcile`, imports whose registered
// range changed are dropped first, as an upload does; without it (right after an upload, before the
// work using the import is recorded) the imports are left as they are.
std::uint64_t HostImportSerial(const Context& context, std::uint64_t address, std::size_t bytes, bool reconcile);

bool HostImportView(const Context& context, std::uint64_t address, std::size_t bytes, VkDescriptorBufferInfo& view, std::uint64_t& serial);


// The import table's identity (the fast Revalidate): serials proved under one identity stand
// while the table still has it, i.e. the same device, the same epoch (bumped by every retire)
// and the registry generation it was reconciled with, which must still be the live one.
struct HostImportsProof {
    VkDevice device = VK_NULL_HANDLE;
    std::uint64_t epoch = 0;
    std::uint64_t refreshedGeneration = 0;
    std::uint64_t inserted = 0;
};
// Whether the table still matches `proof` (one lock); false for an empty or stale proof.
bool HostImportsUnchanged(const Context& context, const HostImportsProof& proof);
bool TouchHostImportsIfUnchanged(const Context& context, const HostImportsProof& proof, std::span<const HostImport* const> imports);
bool HostImportsReconciledUnchanged(const Context& context, const HostImportsProof& proof);
// The table's identity when it is reconciled with the live registry (one lock), else empty.
HostImportsProof HostImportsIdentity(const Context& context);
std::uint64_t RetiredImportSerial();
void SetDeviceLocalFullForTests(bool full);
std::uint64_t StagingShadowsRefused();
enum class ResidentLand : std::uint8_t { Access, Label, Refused, Evicted, Retired, Unstaged };
bool ResidentShadowsOverlap(std::uint64_t address, std::size_t bytes);
bool ResidentTrapsShareBlocks(std::uint64_t address, std::size_t bytes);
bool LandResidentShadows(std::uint64_t address, std::size_t bytes, ResidentLand cause, bool wait = false, VkDevice device = VK_NULL_HANDLE);
void SettleResidentShadowsAtLabel(bool (*trap)(std::uint64_t address, std::size_t bytes), VkDevice device = VK_NULL_HANDLE);
void SetResidentShadowCapForTests(std::size_t entries);
void SetResidentLandFailuresForTests(std::size_t failures);
void SetResidentLandListFailuresForTests(std::size_t failures);

class ResidentJoinScope {
public:
    explicit ResidentJoinScope(std::vector<std::pair<std::uint64_t, std::uint64_t>> keys);
    ~ResidentJoinScope();
    ResidentJoinScope(const ResidentJoinScope&) = delete;
    ResidentJoinScope& operator=(const ResidentJoinScope&) = delete;

private:
    std::vector<std::pair<std::uint64_t, std::uint64_t>> keys;
    const std::vector<std::pair<std::uint64_t, std::uint64_t>>* previous;
};
std::uint64_t ChangedCopySnapshotBytes();
std::uint64_t ChangedCopySnapshotsMade();

// Identity of the read-only image mirror serving [address, address + bytes) (the counterpart of
// HostImportSerial for main-image ranges, which no import serves): a serial unique for the life of
// one mirror with its top bit set, 0 when no read-only mirror whose registered range still exists
// covers the range. A read-only mirror's bytes and VkBuffer never change, so a descriptor set written
// against it stays valid while the serial is unchanged.
std::uint64_t ImageMirrorSerial(const Context& context, std::uint64_t address, std::size_t bytes);

// Deferred lease release (see GuestBufferMemory.cpp). An address-based build leases every readable
// registered allocation until its write-back, which runs when its batch completed; the guest's
// unmap/mprotect/free of a leased allocation waits for that through the registry's pin waiter, which
// submits the recorder and finishes its batches up to the newest one recorded with a lease. SyncLeaseWork
// says whether the build's work must instead be synced as soon as it is recorded
// (APS5_SYNC_LEASE_DISPATCH=1, the behaviour before deferral). The driver and the draw path count
// their choice with CountLeaseOutcome right after the lease-holding resources were kept by the open
// batch: `batchSerial` is that batch's serial (Recorder::Submissions() + 1 under the device lock), 0
// when synced, and the waiter targets the newest of them. Under APS5_PROFILE_DRAW CountLeaseOutcome
// prints the [address-sync] leases line every 10 s from LeaseCounters (cumulative).
bool SyncLeaseWork();
void CountLeaseOutcome(bool synced, std::uint64_t batchSerial, bool writes);
void FinishLeaseWork();
void FinishLeaseWrites();
bool LeaseWorkPending();
bool LeaseWritesPending();
bool LeaseWritesMayBePending();
struct LeaseStats {
    std::uint64_t deferred = 0;
    std::uint64_t synced = 0;
    std::uint64_t writing = 0;
    // Pin-contention waits made by guest threads (the waiter calls), how many of them finished the
    // newest lease batch, how many had to drain the whole recorder instead (no lease batch noted),
    // how many only dropped the cached address space (no GPU wait, see AddressSpaceStats), and
    // their total time.
    std::uint64_t contentionWaits = 0;
    std::uint64_t contentionSyncs = 0;
    std::uint64_t contentionDrains = 0;
    std::uint64_t cacheDrops = 0;
    double contentionMs = 0;
    std::uint64_t retireSnapshots = 0;
    std::uint64_t retireSnapshotsSkipped = 0;
};
LeaseStats LeaseCounters();

// The cached address space of address-based builds (see GuestBufferMemory.cpp): builds served by
// the cached space, rebuilds by reason, builds whose space could not be published (an import
// retired while it was built) and the pin waiter's drops (cumulative). `enabled` is false under
// APS5_NO_ADDRESS_SPACE_CACHE=1, when every build takes the per-build path.
struct AddressSpaceStats {
    bool enabled = true;
    std::uint64_t hits = 0;
    std::uint64_t rebuiltFirst = 0;
    std::uint64_t rebuiltGeneration = 0;
    std::uint64_t rebuiltEpoch = 0;
    std::uint64_t rebuiltDevice = 0;
    std::uint64_t rebuiltWaiterDrop = 0;
    std::uint64_t unpublished = 0;
    // Builds that left the space for the per-build path: a region partially overlapping one of
    // its regions, or an import retired under it before the upload.
    std::uint64_t dissolvedOverlap = 0;
    std::uint64_t dissolvedImports = 0;
    std::uint64_t waiterDrops = 0;
    std::uint64_t patchedEpoch = 0;
    std::uint64_t rebuiltGrowth = 0;
    std::uint64_t heapRetries = 0;
    std::uint64_t heapRetryImports = 0;
    std::uint64_t heapRetryOwed = 0;
    std::uint64_t heapRetryRetakes = 0;
    std::uint64_t releasesWithoutRoom = 0;
    std::uint64_t rebuiltGrowthRelease = 0;
    std::uint64_t updated = 0;
    std::uint64_t updateKeptRanges = 0;
    std::uint64_t updateRanges = 0;
};
AddressSpaceStats AddressSpaceCounters();

struct MirrorStats {
    std::uint64_t heapMirrors = 0;
    std::uint64_t heapBytes = 0;
    std::uint64_t rebuilds = 0;
    std::uint64_t blocksCopied = 0;
    std::uint64_t heapRefills = 0;
    std::uint64_t sweeps = 0;
    std::uint64_t heapChecks = 0;
    std::uint64_t sparseBinds = 0;
    std::uint64_t evictions = 0;
    std::uint64_t rangeMirrors = 0;
};
MirrorStats MirrorCounters();
struct AddressStoreStats {
    std::uint64_t spanBytes = 0;
    std::uint64_t comparedBytes = 0;
    std::uint64_t copiedReferenceBytes = 0;
    std::uint64_t readReferenceBytes = 0;
    std::uint64_t gatheredBytes = 0;
    std::uint64_t spilledBytes = 0;
    std::uint64_t readbackBytes = 0;
    std::uint64_t maskedBytes = 0;
};
AddressStoreStats AddressStoreCounters();
// Bytes of writable GPU copies written back through a GPU readback since the process started.
std::uint64_t CopyReadbackBytes();
// Tests only: reads a writable copy back even when its buffer is already in cached host memory.
void ForceCopyReadback(bool force);
std::uint64_t SnapshotMismatches();
struct HeapMirrorHold {
    std::uint64_t mirrors = 0;
    std::uint64_t bytes = 0;
    std::uint64_t resident = 0;
};
HeapMirrorHold HeapMirrorsWithin(std::uint64_t begin, std::uint64_t end);
void ClearSnapshotCopies(VkDevice device);
struct AddressTableRegion {
    ShaderRecompiler::BdaAbi::Range range;
    bool overlay = false;
};
struct AddressTableInputs {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> writes;
    std::vector<ShaderRecompiler::BdaAbi::Range> regions;
};
AddressTableInputs AddressTableInputsOver(std::span<const ShaderRecompiler::BdaAbi::Range> space, std::span<const std::pair<std::uint64_t, std::uint64_t>> writes, std::span<const AddressTableRegion> regions);
std::vector<std::uint64_t> AddressTableKey(std::span<const std::pair<std::uint64_t, std::uint64_t>> writes, std::span<const ShaderRecompiler::BdaAbi::Range> own, bool addressStores = false);
void ClearImageMirrors(VkDevice device);
void ClearHostImports(VkDevice device, bool retiringDevice = false);
void ClearResidentRanges(VkDevice device);
struct ResidentStatistics {
    std::size_t resident = 0;
    std::uint64_t promoted = 0, bound = 0, skipped = 0, copied = 0, invalidated = 0;
};
ResidentStatistics ResidentCounts();
using ResidentCopyHook = void (*)(std::uint64_t begin, std::uint64_t end, bool copied);
void SetResidentCopyHookForTests(ResidentCopyHook hook);
using MirrorPublishHook = void (*)(bool picked);
void SetMirrorPublishHookForTests(MirrorPublishHook hook);

bool ResidentDeferEnabled();
bool ResidentOwedAny();
void LandResidentOwed(Recorder& recorder, std::uint64_t address, std::size_t bytes, ResidentOwed::Landing reason);
bool LandResidentOwedTouching(Recorder& recorder, const std::function<bool(std::uint64_t, std::uint64_t)>& touches, bool all, std::span<const ResidentOwed::Key> own, ResidentOwed::Landing reason);
void LandAllResidentOwed(Recorder& recorder, ResidentOwed::Landing reason);
void NoteResidentLateAccess(const Recorder& recorder, std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges, std::span<const ResidentOwed::Key> own);
void FailNextResidentLandingsForTests(std::uint32_t count);

struct ResidentDeferStatistics {
    std::uint64_t owed = 0;
    std::uint64_t current = 0;
    std::uint64_t whole = 0;
    std::uint64_t partial = 0;
    std::uint64_t copiedBytes = 0;
    std::uint64_t direct = 0;
    std::uint64_t landed = 0;
    std::uint64_t landedBytes = 0;
    std::uint64_t late = 0;
    std::uint64_t dropped = 0;
};
ResidentDeferStatistics ResidentDeferCounts();

struct RetainedAddressSpace {
    std::shared_ptr<const void> space;
    VkDevice device = VK_NULL_HANDLE;
    std::uint64_t recorder = 0;
    std::uint64_t serial = 0;
    RetainedAddressSpace* next = nullptr;
};
void ClearRetainedSpaces(VkDevice device);
void ClearUploadCopies(VkDevice device);
void ReleaseIdleUploadCopy();
std::size_t RetainedSpaceCount();

struct AddressCopy {
    std::uint64_t begin;
    std::uint64_t end;
    std::uint64_t committed;
    const char* reason;
    bool heap = false;
    bool overBudget = false;
};
std::string AddressCopyOverflow(std::vector<AddressCopy> copies, std::uint64_t limit);
struct AddressCopyBudgetCounts {
    std::uint64_t lastResortImports = 0;
    std::uint64_t overflows = 0;
};
AddressCopyBudgetCounts AddressCopyBudgetCounters();

class AddressCopyCounters {
public:
    struct Totals {
        std::uint64_t bytes = 0;
        std::uint64_t largest = 0;
    };

    static AddressCopyCounters& ThisThread();
    static Totals Fold();
    static std::uint64_t Limit();

    void Count(std::uint64_t copied);

private:
    alignas(64) std::atomic<std::uint64_t> bytes{0};
    std::atomic<std::uint64_t> largest{0};
};

class GuestBufferMemory {
public:
    explicit GuestBufferMemory(const Context& context);
    ~GuestBufferMemory();
    void AcquireRegistered();
    bool AcquireRegisteredCached();
    // APS5_PROFILE_DRAW: the parts of one address-based build ([address] line every 10 s): the
    // registry lease, the imports pass, the mirror preparation and the mirror compare (blocks and
    // copied blocks) are timed by AcquireRegistered on the calling thread; the caller adds the
    // snapshot compares it made after it (ShaderResources::prepareAddressBindings).
    static void CountAddressBuild(double snapshotsUs);
    // A guest range bound through a descriptor. Both read live guest memory at upload and bind the
    // same way (a storage buffer); AddWritable also notes the range in Writes(), so it gets the
    // write-back's reference copy, a write-back, the recorder's pending-write note and the
    // direct-write marks. AddReadable is for an element the shader is proved never to store to
    // (DescriptorBinding::bufferWritten): the CPU never has to wait for it. `atomic` marks an
    // element the shader updates atomically (DescriptorBinding::bufferAtomic), staged in device
    // memory whatever its size (see AllowDeviceStaging).
    void AddWritable(std::uint64_t address, std::size_t bytes, bool atomic = false, bool swept = false);
    void AddFillTarget(std::uint64_t address, std::size_t bytes);
    void AddReadable(std::uint64_t address, std::size_t bytes);
    // Device-local staging of written and atomic elements inside host imports (see
    // GuestBufferMemory.cpp): allowed only for a build whose every use records its work and then
    // calls RecordCopyBacks (a dispatch or a recorded draw), since a staged region's results reach
    // guest memory by that copy alone. Call before Upload.
    void AllowDeviceStaging() { stagingAllowed = true; }
    void AllowPassStaging() { passStaging = true; }
    void AllowResidentDefer() { residentDefer = ResidentDeferEnabled(); }
    std::vector<ResidentOwed::Key> ResidentOwnerKeys() const;
    bool ResidentUseUnfinished() const;
    void DeferResidentCopyBacks(Recorder& recorder);
    void AllowResidentStaging() {
        passStaging = true;
        residentOnly = true;
    }
    void DisallowAddressStaging() { addressStaging = false; }
    void AllowAdjustedRegions() { adjustedRegions = true; }
    std::vector<const ImageMirror*> HeldMirrors() const;
    bool EvictMirror(const std::shared_ptr<ImageMirror>& mirror);
    bool WasEvicted(std::uint64_t address) const;
    void RecordEvicted(std::uint64_t address);
    void AllowAddressStores() { addressStores = true; }
    bool AllowsAddressStores() const { return addressStores; }
    void AllowShadowOverlay() { shadowOverlayAllowed = true; }
    bool HasShadowOverlays() const { return !shadowOverlays.empty(); }
    bool HasResidentOverlays() const { return residentOverlays; }
    void FilterShadowOverlayWrites(std::span<const std::pair<std::uint64_t, std::uint64_t>> pages) const;
    void NoteAddressStores(std::vector<std::pair<std::uint64_t, std::uint64_t>> pages, std::uint64_t generation = 0, bool complete = true);
    struct StoreSpan {
        std::uint64_t begin = 0;
        std::uint64_t end = 0;
        VkDeviceAddress device = 0;
        bool resident = false;
    };
    struct StorePage {
        std::uint64_t address = 0;
        std::vector<std::byte> data;
        std::array<std::uint32_t, ShaderRecompiler::BdaAbi::StoreMaskWords> mask{};
    };
    std::vector<StoreSpan> AddressStoreSpans() const;
    void NoteStorePages(std::vector<StorePage> pages);
    // Records the copy-in of every staged region anew for another use of this upload (a resource
    // cache hit, from ShaderResources::Revalidate, under GuestMemory::GpuMutex, once the imports
    // were confirmed unchanged): the previous use's copy-back left the shadow behind, and the next
    // RecordCopyBacks copies it back again. Nothing to do without staged regions.
    void RecordStagingCopies(Recorder& recorder);
    bool StagingDecisionsCurrent();
    void AddSnapshot(const GuestMemorySnapshot& snapshot);
    // Upload is the two stages below back to back. UploadPrepare needs no device lock: it merges the
    // regions, binds the image mirrors and host imports that already serve them (an import pointer is
    // re-checked against the registry epoch later) and copies read-only regions. UploadFinish runs
    // under GuestMemory::GpuMutex: it reconciles and makes imports (retiring one hands its buffer to
    // the recorder), refreshes writable mirrors and flushes pending results (both may wait for
    // recorded work) and copies the regions a descriptor may write, so the window between that copy
    // and the recorder's pending-write note stays closed.
    void Upload(bool addressable);
    void UploadPrepare(bool addressable);
    void UploadFinish(bool addressable, std::optional<std::pair<std::uint64_t, std::size_t>> htileClear = std::nullopt);
    static constexpr std::uint32_t DwordBytes = 4;
    static constexpr std::uint32_t WidestAtomicBytes = 8;
    VkDescriptorBufferInfo Descriptor(std::uint64_t address, std::size_t bytes, std::uint32_t& adjustment, std::uint32_t elementBytes = DwordBytes) const;
    VkDescriptorBufferInfo FillTarget(std::uint64_t address, std::size_t bytes) const;
    static std::uint64_t ViewBytes(std::uint64_t bytes, std::uint32_t adjustment);
    std::vector<ShaderRecompiler::BdaAbi::Range> AddressRanges() const;
    // The BDA table of the cached address space when it serves this upload alone (an address-based
    // build with no region outside it): its ranges, immutable while the space lives, and the
    // space's serial, by which BdaResources reuses the table buffer built for it without a
    // compare. Nothing when a region of this build is not in the space (AddressRanges then merges).
    struct CachedTable {
        std::uint64_t serial;
        const std::vector<ShaderRecompiler::BdaAbi::Range>* ranges;
    };
    std::optional<CachedTable> CachedAddressTable() const;
    static std::optional<std::pair<std::uint64_t, std::shared_ptr<const std::vector<ShaderRecompiler::BdaAbi::Range>>>> TrySnapshotAddressSpace() noexcept;
    // The registered memory an address-based build maps, shared by consecutive builds (see
    // GuestBufferMemory.cpp): its lease and the sorted, immutable regions of the ranges served in
    // place by imports and mirrors. Opaque outside GuestBufferMemory.cpp.
    struct AddressSpace;
    void WriteBack();
    bool WritesOverlap(std::uint64_t address, std::size_t bytes) const;
    bool CopiedWritesOverlap(std::uint64_t address, std::size_t bytes) const;
    // Guest ranges the shader may write through descriptors, as [begin, end).
    const std::vector<std::pair<std::uint64_t, std::uint64_t>>& Writes() const { return writes; }
    std::span<const std::pair<std::uint64_t, std::uint64_t>> DeclaredWrites() const { return {writes.data(), addressStores ? declaredWrites : writes.size()}; }
    // Whether any written range lives in a copied buffer, so a write-back must run once the GPU is done.
    bool HasCopiedWrites() const;
    // Reports writes into host-imported memory (made by the GPU in place, or copied back into it by
    // RecordCopyBacks) to the write tracking now.
    void MarkDirectWrites(const Recorder& recorder, bool copyBacksOwed = false) const;
    void PartialDwordStores(std::vector<std::pair<std::uint64_t, std::uint64_t>>& out, std::span<const std::pair<std::uint64_t, std::uint64_t>> except = {}) const;
    // Records, into the recorder's open batch, the copy of every written sub-range of a region the
    // GPU copied out of a host import (see Region::gpuCopy) back into the import: what the shader
    // wrote lands in guest memory by the GPU, ordered after the recorded work, so the region needs
    // no CPU write-back (HasCopiedWrites no longer counts it) and the caller notes the ranges as
    // pending writes and marks them as MarkDirectWrites does. Called right after the work using the
    // regions was recorded (ShaderResources::MarkGpuWrites), under GuestMemory::GpuMutex. A use that
    // never calls it (a synchronous draw) stores the staging bytes from the CPU in WriteBack.
    void RecordCopyBacks(Recorder& recorder);
    void DeferCopyBacks(Recorder& recorder);
    void NotePassShadows(const Recorder& recorder);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> StagedJoinKeys() const;
    void LandResidentUses() const;
    struct PassStagingCounts {
        std::uint64_t joined = 0;
        std::uint64_t deferred = 0;
        std::uint64_t landed = 0;
        std::uint64_t shared = 0;
        std::uint64_t owed = 0;
        std::uint64_t landedAccess = 0;
        std::uint64_t landedLabel = 0;
        std::uint64_t landedRefused = 0;
        std::uint64_t landedEvicted = 0;
        std::uint64_t landedRetired = 0;
        std::uint64_t landedUnstaged = 0;
        std::uint64_t trapped = 0;
        std::uint64_t lost = 0;
    };
    static PassStagingCounts PassStagingTotals();
    bool HasGpuCopies() const {
        for (const auto& region : regions) if (region.gpuCopy) return true;
        return false;
    }
    void RunAccesses(std::vector<std::array<std::uint64_t, 3>>& out) const;
    bool HasHostGpuCopies() const {
        for (const auto& region : regions) if (region.gpuCopy && !region.deviceLocal) return true;
        return false;
    }
    bool ArmsResidentShadows() const;
    bool HasJoinedShadows() const {
        for (const auto& region : regions) if (region.passShadow != nullptr) return true;
        return false;
    }
    bool HasStagedCopies() const {
        for (const auto& region : regions) if (region.gpuCopy && region.deviceLocal) return true;
        return false;
    }
    void MarkStagedWrites() const;
    void NoteCarriedShadows(const Recorder& recorder, std::span<const std::pair<std::uint64_t, std::uint64_t>> reach = {}, bool copyBacksOwed = false) const;
    static std::uint64_t CarriedShadowCopies();
    // Whether registered allocations are pinned until write-back (address-based shaders): by this
    // build's own lease, or by the cached address space it holds.
    bool HoldsLease() const { return !lease.empty() || space != nullptr; }
    bool SpaceOnly() const;
    std::shared_ptr<const void> ReleaseSpace();
    bool RetakeSpace();
    bool RebaseSpace();
    void AbandonSpace();
    bool SpaceHeld() const;
    void HoldSpaceThrough(std::uint64_t recorder, std::uint64_t serial);
    bool ReleaseCompletedSpace(std::uint64_t recorder, std::uint64_t completedThrough);
    static void ReleaseRetainedSpaces(std::uint64_t recorder, std::uint64_t completedThrough);
    SnapshotService SnapshotsServedInPlace(std::span<const GuestMemorySnapshot> snapshots) const;
    std::size_t CopiedBytes() const {
        std::size_t bytes = 0;
        for (const auto& region : regions) if (region.buffer != nullptr && !region.deferBack) bytes += static_cast<std::size_t>((region.bufferEnd != 0 ? region.bufferEnd : region.end) - region.begin);
        return bytes;
    }
    // Every uploaded region as [begin, end) when all of them are served by host imports, in place or
    // through a device-local staging copy of the import (nothing was copied through the CPU, so the
    // upload can serve a later identical build), else nothing.
    std::optional<std::vector<std::pair<std::uint64_t, std::uint64_t>>> DirectRegions() const;
    struct CutRegion {
        std::uint64_t begin;
        std::uint64_t end;
        std::uint64_t committedEnd;
    };
    std::vector<CutRegion> CutRegions() const;
    // Every region the recorded work reads in place through a host import, as [begin, end): the
    // regions bound in place (`direct`), an address-based build's leased heaps included. A region
    // the GPU copies out of an import (gpuCopy) notes its read itself when the copy is recorded.
    // For the recorder's read tracking (ShaderResources::MarkGpuWrites); nothing once committed.
    std::vector<std::pair<std::uint64_t, std::uint64_t>> InPlaceReads() const;
    void InPlaceReads(std::vector<std::pair<std::uint64_t, std::uint64_t>>& out) const;
    struct SplitReads {
        std::shared_ptr<const std::vector<std::pair<std::uint64_t, std::uint64_t>>> space;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> own;
    };
    std::optional<SplitReads> SplitInPlaceReads() const;
    bool InPlaceReadsOverlap(std::uint64_t address, std::size_t bytes) const;
    bool DescriptorRangesOverlap(std::uint64_t address, std::size_t bytes, std::span<const std::pair<std::uint64_t, std::uint64_t>> superseded = {}) const;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> DeviceReads() const;
    void DeviceReads(std::vector<std::pair<std::uint64_t, std::uint64_t>>& out) const;
    void AddressStores(std::vector<std::pair<std::uint64_t, std::uint64_t>>& out) const;

private:
    struct Region {
        std::uint64_t begin;
        std::uint64_t end;
        bool writable;
        std::vector<std::byte> snapshot;
        // Shared so a recorded GPU copy into it (see gpuCopy) can keep it in the batch itself, before
        // the caller keeps the whole resources: a throw between the two would otherwise return it to
        // the pool under an unsubmitted copy command.
        std::shared_ptr<Buffer> buffer;
        // Guest bytes as uploaded; write-back only stores bytes the GPU changed.
        std::vector<std::byte> uploaded {};
        std::uint64_t uploadedBegin = 0;
        // Registered allocation that is imported: its bytes are read from live guest memory, not a snapshot.
        bool hostBacked = false;
        // Set when the region is served by an imported allocation; nothing is copied or written back.
        const HostImport* direct = nullptr;
        // Set when the region covers uncommitted pages: only the `backed` parts (possibly none) are guest
        // memory; the rest reads as zeros and is never stored.
        bool sparse = false;
        bool sparseHeap = false;
        bool runCut = false;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> backed {};
        std::uint64_t lastView = 0;
        std::uint64_t bufferEnd = 0;
        std::uint32_t alignmentLead = 0;
        // Set when the region is served by an image mirror: nothing is copied; writable mirrors are
        // written back by comparing with the mirror's shadow. Kept alive here for recorded work.
        std::shared_ptr<ImageMirror> mirror {};
        // The mirror is a descriptor sub-range one found by UploadPrepare (not a lease mirror), which
        // UploadFinish confirms still has its Range before the region binds it.
        bool subrangeMirror = false;
        // Set by UploadPrepare when UploadFinish still has device-lock work for the region: a copy a
        // descriptor writes, a writable mirror's refresh, an import to reconcile or make, or the
        // pending-results flush of an import it took.
        bool pending = false;
        // The region lies inside a host import but is misaligned for binding in place: `buffer` is
        // filled by a vkCmdCopyBuffer from the import recorded into the batch (no CPU read, so no
        // flush-hook wait), from `copySource` (the import's VkBuffer, alive until the batch
        // completed, with the guest address of its first byte). `copiedBack` once RecordCopyBacks
        // recorded the written sub-ranges' copies back into the import.
        bool gpuCopy = false;
        VkBuffer copySource = VK_NULL_HANDLE;
        std::uint64_t copySourceBase = 0;
        VkDeviceAddress copySourceAddress = 0;
        std::optional<std::uint64_t> carriedAliasGeneration;
        bool copiedBack = false;
        std::shared_ptr<Buffer> shadowCopy;
        std::weak_ptr<Buffer> releasedShadowCopy;
        // An element the shader updates atomically lies inside (AddWritable's `atomic`).
        bool atomic = false;
        bool swept = false;
        // The gpuCopy buffer is a device-local staging shadow (see stagingEligible): no host
        // mapping, so nothing is ever stored from it by the CPU, and the region is taken even when
        // the import could bind it in place.
        bool deviceLocal = false;
        // The device refused the shadow (memory or allocations exhausted): the region takes the
        // path it would take without staging, in both upload stages.
        bool unstaged = false;
        bool resident = false;
        bool residentOnly = false;
        bool overlay = false;
        bool partialOverlay = false;
        bool adaptiveInPlace = false;
        bool sharedShadow = false;
        bool sharedEligible = false;
        std::shared_ptr<void> passShadow;
        bool deferBack = false;
        std::shared_ptr<void> deferred;
    };

    // How [begin, end) lies against the space's base regions.
    enum class BaseOverlap { None, Inside, Partial };
    BaseOverlap baseOverlap(std::uint64_t begin, std::uint64_t end, const Region** owner) const;
    // Copies the space's base regions into this build's own regions (today's per-build form) and
    // drops the space: for a region that partially overlaps a base region, and for a build whose
    // imports changed under the space (`resolve`: the direct regions are re-resolved by UploadFinish).
    void dissolveSpace(bool resolve);
    void completeSpaceWrites() const;
    // The region containing `address`: this build's own regions (sorted after UploadPrepare) or
    // the space's base regions, or null.
    const Region* owner(std::uint64_t address, std::uint64_t end) const;
    // Builds this build's regions from a lease as the per-build path always did: `base` gets the
    // ranges served in place (imports, mirrors), `copied` the ones copied per build.
    struct CopiedRange {
        std::uint64_t begin;
        std::uint64_t end;
        bool writable;
    };
    void addCopiedRange(const CopiedRange& range);
    // The BDA table entry of an uploaded region.
    static ShaderRecompiler::BdaAbi::Range addressRange(const Region& region);
    static std::uint64_t servedEnd(const Region& region);
    static std::uint64_t inPlaceEnd(const Region& region);
    static bool addressWritable(const Region& region);
    void validate(std::uint64_t address, std::size_t bytes) const;
    // The region of a descriptor-bound range (AddWritable/AddReadable), committed pages only. A
    // range inside a base region of the space adds nothing: the region serves it, as today's merge
    // of the two did.
    void addDescriptorRegion(std::uint64_t address, std::size_t bytes, bool atomic, bool swept, bool readOnly);
    void alignRegionsForAtomics();
    static bool servesView(const Region& region, std::uint64_t view);
    static bool sparseHeapCandidate(const Region& region);
    bool bindSparseMirror(Region& region, const GuestAllocations::Lease& lease);
    // Gives a region a buffer of its own with its bytes (guest memory for host-backed and writable
    // ranges, plus the write-back's reference copy for a range a descriptor writes; else its snapshot).
    void copyRegion(Region& region, bool addressable);
    // Whether a region inside a host import that cannot be bound in place is copied by the GPU
    // instead of the CPU (see Region::gpuCopy): live guest bytes, not sparse, at most the size
    // APS5_GPU_COPY_MAX_KIB allows, and APS5_CPU_COPIES unset.
    bool gpuCopyEligible(const Region& region) const;
    bool copyBehindGpuWork(const Region& region, bool locked) const;
    // Whether a region inside a host import is staged in device memory instead of bound in place
    // (see GuestBufferMemory.cpp): staging allowed, not address-based unless an overlay region, a
    // written element inside, and an atomic element or a size within the written-shadow window.
    // Independent of the import, so UploadPrepare and UploadFinish decide alike.
    enum class StagingWindow { None, Shadow, ResidentOnly };
    bool stagingEligible(const Region& region, bool addressable) const;
    bool stagingWanted(const Region& region, bool addressable) const;
    StagingWindow stagingWindow(const Region& region, bool addressable) const;
    bool adaptiveInPlace(const Region& region, bool use) const;
    bool overlayStagingAvailable(bool readOnly) const;
    bool overlayCandidate(const Region& inside, bool readOnly) const;
    void resolveOverlays();
    bool bindableInPlace(std::uint64_t offset, bool addressable) const;
    // Records the import-to-buffer copies of the given gpuCopy regions into the open batch, with
    // the barriers that order them after earlier recorded writes and before the shaders reading them.
    void recordGpuCopies(std::span<Region* const> requested, bool addressable, bool fresh);
    void addAddressStoreSpans();
    std::vector<Region*> joinPassShadows(Recorder& recorder, std::span<Region* const> copies);
    bool sharedStagingOn() const;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> residentJoinKeys(bool addressable) const;
    void landUnjoinedResidents(std::span<const std::pair<std::uint64_t, std::uint64_t>> keys) const;
    std::shared_ptr<Buffer> regionShadow(Region& region, bool addressable) const;
    bool residentSnapshot(Region& region) const;
    bool stageResident(Region& region, const HostImport* entry, bool addressable) const;
    void unstageResident(Region& region) const;
    bool useDeferredResident(Recorder& recorder, Region& region);
    void takeHeapReferences();
    void recordHeapReferences();
    std::span<const std::byte> heapReference(std::uint64_t begin);
    void releaseHeapReferences() noexcept;
    void publishIntoMirrors();
    std::vector<MirrorPublishEntry> mirrorPublishes;
    Context context;
    bool stagingAllowed = false;
    bool passStaging = false;
    bool residentDefer = false;
    bool residentOnly = false;
    bool addressStaging = true;
    bool adjustedRegions = false;
    bool addressStores = false;
    bool shadowOverlayAllowed = false;
    std::vector<ShadowBdaOverlay> shadowOverlays;
    bool residentOverlays = false;
    std::size_t declaredWrites = 0;
    std::optional<std::vector<std::pair<std::uint64_t, std::uint64_t>>> storedPages;
    std::vector<StorePage> storePageEntries;
    GuestAllocations::Lease lease;
    // The cached address space this build maps through (its lease pins the ranges); `regions` then
    // holds only the regions outside it (V#s, snapshots, ranges copied per build).
    std::shared_ptr<const AddressSpace> space;
    std::weak_ptr<const AddressSpace> releasedSpace;
    std::uint64_t spaceHeldThrough = 0;
    std::uint64_t spaceHeldBy = 0;
    std::unique_ptr<RetainedAddressSpace> retention;
    void ensureRetention();
    bool takeSpace(std::shared_ptr<const AddressSpace> current);
    struct SpaceOwner {
        std::uint64_t begin;
        std::uint64_t end;
        std::uint64_t bufferEnd;
        std::uint64_t directSerial;
        std::weak_ptr<ImageMirror> mirror;
        std::weak_ptr<Buffer> buffer;
        bool writable;
        bool runCut;
        bool sparse;
        bool hostBacked;
    };
    std::vector<SpaceOwner> spaceOwners;
    bool spaceOwnersNoted = false;
    bool spaceOwnersUsable = false;
    void noteSpaceOwners();
    mutable std::uint64_t tableSerial = 0;
    mutable std::shared_ptr<const std::vector<ShaderRecompiler::BdaAbi::Range>> tableRanges;
    // Import registry epoch when `direct` pointers were taken at acquire time; they are reused while
    // no import was destroyed since.
    std::uint64_t importsEpoch = 0;
    std::uint64_t importFloor = 0;
    std::vector<Region> regions;
    // Whether `regions` is in ascending address order (true right after AcquireRegistered, whose
    // regions follow the registry's order), so AddSnapshot can search instead of scanning.
    bool regionsSorted = false;
    bool regionsOverlap = false;
    bool offLockSpace = false;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> writes;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> fillTargets;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> reads;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> readsOverBase;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> servedInsideBase;
    std::vector<std::pair<std::uint64_t, std::vector<std::byte>>> heapReferences;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> pendingReferenceCopies;
    std::vector<std::pair<std::uint64_t, std::shared_ptr<Buffer>>> heapReferenceCopies;
    std::vector<std::pair<std::uint64_t, std::shared_ptr<Buffer>>> heapReadbacks;
    std::vector<std::pair<std::uint64_t, std::shared_ptr<Buffer>>> copyReadbacks;
    std::vector<std::uint64_t> evictedRanges;
    // UploadPrepare ran (regions are frozen); `uploaded` once UploadFinish ran.
    bool prepared = false;
    bool uploaded = false;
    bool committed = false;
    mutable std::uint64_t directWritesGeneration = 0;
    mutable std::uint64_t directWritesOrder = 0;
};

}

#endif
