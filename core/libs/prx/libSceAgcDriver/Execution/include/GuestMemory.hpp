#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_GUESTMEMORY_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_GUESTMEMORY_HPP

#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#ifdef __linux__
#include <link.h>
#endif

namespace AgcDriver::GuestMemory {

#ifdef __linux__
void MergeGuestImageExtent(const dl_phdr_info& image, std::uintptr_t& first, std::uintptr_t& last) noexcept;
#endif

void CheckRange(const void* pointer, std::size_t bytes, std::size_t alignment, bool writable = false);
enum class Protection : std::uint8_t { Host, Logical };
// CheckRange without throwing: whether the whole range is mapped with the requested access.
bool Accessible(const void* pointer, std::size_t bytes, bool writable = false, Protection protection = Protection::Host);
bool PageStateCachedForTest(std::uintptr_t address, std::size_t bytes);
void SetClosedRunHookForTest(void (*hook)());
// The accessible parts [begin, end) of a range, in address order. GPU heaps are often bound whole while
// the guest commits their pages on demand, so a binding can cover reserved but uncommitted pages.
std::vector<std::pair<std::uint64_t, std::uint64_t>> CommittedRanges(std::uint64_t address, std::size_t bytes, bool writable = false);
// Both facts from one walk of the page tables: the accessible parts of a range and whether they cover
// all of it (`whole`, what Accessible answers). Reserved pages are queried each time, so asking twice
// costs two VirtualQuery per run.
struct Commitment {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    bool whole = false;
};
Commitment DescribeCommitted(std::uint64_t address, std::size_t bytes, bool writable = false, Protection protection = Protection::Host);
void CopyGuestBytes(void* destination, const void* source, std::size_t bytes);
void Read(std::uint64_t address, std::span<std::byte> destination, std::size_t alignment = 1);
inline void RequireLabel(std::uint64_t address, std::size_t bytes) {
    if (bytes != sizeof(std::uint32_t) && bytes != sizeof(std::uint64_t)) throw std::invalid_argument("a guest label is 4 or 8 bytes");
    if (address % bytes != 0) throw std::invalid_argument("a guest label is aligned to its width");
}
inline void RequireLabels(std::uint64_t address, std::size_t bytes, std::size_t width) {
    RequireLabel(address, width);
    if (bytes == 0 || bytes % width != 0) throw std::invalid_argument("guest labels are whole words of their width");
}
inline std::uint64_t LoadAlignedLabel(std::uint64_t address, std::size_t bytes) {
    RequireLabel(address, bytes);
    if (bytes == sizeof(std::uint64_t)) return std::atomic_ref<std::uint64_t>(*reinterpret_cast<std::uint64_t*>(address)).load(std::memory_order_acquire);
    return std::atomic_ref<std::uint32_t>(*reinterpret_cast<std::uint32_t*>(address)).load(std::memory_order_acquire);
}
std::uint64_t ReadLabel(std::uint64_t address, std::size_t bytes);
// Variants for resources in heaps the guest commits on demand (partially resident textures, GPU
// scratch heaps): uncommitted pages read as zeros, are not compared, and are never stored.
void ReadCommitted(std::uint64_t address, std::span<std::byte> destination);
void ReadCommittedUnsynced(std::uint64_t address, std::span<std::byte> destination);
void ReadCommittedCheckedUnsynced(std::uint64_t address, std::span<std::byte> destination);
bool EqualsCommitted(std::uint64_t address, std::span<const std::byte> bytes);
bool RepeatsCommitted(std::uint64_t address, std::uint64_t stride, std::size_t count, std::span<const std::byte> element);
// EqualsCommitted without the flush hook: the caller has decided that the recorded GPU work
// writing the range need not be waited for (the dispatch-cache validation in Driver.cpp).
bool EqualsCommittedUnsynced(std::uint64_t address, std::span<const std::byte> bytes);
void PageDigests(std::uint64_t address, std::span<const std::byte> bytes, std::vector<std::uint64_t>& digests);
bool EqualsCommittedDigests(std::uint64_t address, std::size_t bytes, std::span<const std::uint64_t> digests);
bool EqualsCommittedDigestsUnsynced(std::uint64_t address, std::size_t bytes, std::span<const std::uint64_t> digests);
struct DigestAliases {
    std::uint64_t serial = 0;
    std::size_t count = 0;
    std::array<std::uintptr_t, 8> ranges{};
    bool operator==(const DigestAliases&) const = default;
};
class DigestMemo {
public:
    struct Stamp {
        std::uint64_t thread = 0;
        std::uint64_t address = 0;
        std::uint64_t bytes = 0;
        std::uint64_t epoch = 0;
        std::uint64_t writes = 0;
        std::uint64_t unwatched = 0;
        std::uint64_t mapping = 0;
        std::uint64_t signals = 0;
        DigestAliases aliases{};
        bool operator==(const Stamp&) const = default;
    };

    void Reset(std::uint64_t address, std::span<const std::byte> bytes);
    const std::vector<std::uint64_t>& Digests() const { return digests; }
    bool HasMatch() const { return stamp.epoch != 0 && !digests.empty(); }

private:
    friend bool EqualsCommittedDigestsOnce(std::uint64_t, std::size_t, DigestMemo&, bool, bool (*)(std::uint64_t, std::size_t), bool);
    std::vector<std::uint64_t> digests;
    Stamp stamp;
};
enum class DigestMemoMode : std::uint8_t { Off, On, Verify };
DigestMemoMode DigestEpochMemo();
bool EqualsCommittedDigestsOnce(std::uint64_t address, std::size_t bytes, DigestMemo& memo, bool gpuWritePending, bool (*writePendingOver)(std::uint64_t address, std::size_t bytes) = nullptr, bool reuseAliases = true);
void NoteGuestSignal();
struct DigestMemoCounts {
    std::uint64_t hits = 0, verified = 0, mismatches = 0, unequal = 0;
    std::uint64_t first = 0, epoch = 0, storesOver = 0, storesAnywhere = 0, unwatched = 0, mapping = 0, hostWritesOver = 0, hostWritesAnywhere = 0, signals = 0, pending = 0, noEpoch = 0, openWrites = 0, unlisted = 0;
    std::uint64_t writeBumps = 0, hostWriteNotes = 0, hostWriteNotesAnywhere = 0, aliasedNotes = 0, signalBumps = 0;
    std::uint64_t aliasesReused = 0, aliasesListed = 0, aliasesVerified = 0, aliasesWrong = 0, aliasesKeptListed = 0, reusedListings = 0;
};
DigestMemoCounts DigestMemoCounted();
std::string DigestMemoReport();
// EqualsCommittedUnsynced for a caller that treats an unmapped page as a miss (the dispatch-cache
// validation's per-run compare): one walk of the page states, one memcmp per mapped run, no profile
// counter and no reason string. Unmapped: some page of the range is not readable (or the address
// space cannot be queried).
enum class Compare : std::uint8_t { Equal, Differs, Unmapped };
Compare CompareMapped(std::uint64_t address, std::span<const std::byte> bytes);
void SetCompareMappedHook(void (*hook)(std::uint64_t address, std::size_t bytes));
void NoteCompareMapped(std::uint64_t address, std::size_t bytes);
Compare CopyMapped(std::uint64_t address, std::span<std::byte> out);
void WriteChangedCommitted(std::uint64_t address, std::span<const std::byte> current, std::span<const std::byte> original, bool keepGuest = false);
constexpr std::size_t LabelStoreWidth(std::uint64_t address, std::size_t bytes) noexcept {
    if (bytes == sizeof(std::uint64_t) && address % sizeof(std::uint64_t) == 0) return sizeof(std::uint64_t);
    if ((bytes == sizeof(std::uint32_t) || bytes == sizeof(std::uint64_t)) && address % sizeof(std::uint32_t) == 0) return sizeof(std::uint32_t);
    return 0;
}
void Write(std::uint64_t address, std::span<const std::byte> source, std::size_t alignment = 1, const std::function<void()>& stored = {});
void StoreLabelWords(std::uint64_t address, std::span<const std::byte> source, std::size_t width);
void WriteLabels(std::uint64_t address, std::span<const std::byte> source, std::size_t width, const std::function<void()>& stored = {});
// Stores the parts of `current` that differ from `original` (the guest bytes the GPU started from), so
// guest writes made meanwhile to untouched bytes survive. Compares in 256-byte blocks.
void WriteChanged(std::uint64_t address, std::span<const std::byte> current, std::span<const std::byte> original);
void WriteChanged(std::uint64_t address, std::span<const std::byte> current, std::span<const std::byte> original, std::uint32_t byteStoreLimit);
void WriteChanged(std::uint64_t address, std::span<const std::byte> current, std::span<const std::byte> original, std::vector<std::pair<std::uint64_t, std::uint64_t>>& stored);
std::size_t WriteChangedIfHeld(std::uint64_t address, std::span<const std::byte> current, std::span<const std::byte> original, std::uint64_t unchangedSince);
std::uint32_t ChangedByteStoreLimit();
void WriteChangedKeepingGuest(std::uint64_t address, std::span<const std::byte> current, std::span<const std::byte> original);

// Write tracking. The guest arena is reserved with page write watching, so CollectWrites learns which
// pages of a range the CPU wrote since they were last collected, stamps their 64 KiB blocks with a new
// generation and returns it; a snapshot of the range taken after that call is current while
// UnchangedSince(range, that generation) holds. Every validation collects its own range first, so
// resources sharing pages see each other's writes. GPU writes into host-imported memory bypass the
// page tables and are reported with MarkWritten. Without write watching CollectWrites returns 0 and
// UnchangedSince is always false, so callers fall back to comparing bytes.
bool WriteWatched();
void Unwatch(std::uint64_t address, std::size_t bytes);
void UnwatchImportBookkeeping(std::uint64_t address, std::size_t bytes);
bool RewatchSupported();
void Rewatch(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges);
void RewatchSettled(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges);
bool ImportWatched(std::uint64_t address, std::size_t bytes, const std::function<bool()>& import, bool staysWatched = true, bool importMayWriteGuest = true);
void SetUnwatchHook(void (*hook)(std::uint64_t address, std::size_t bytes));
bool UnwatchWritesProven();
void SetImportWalkFailureForTest(int walk, std::uint64_t span = 0);
#ifdef _WIN32
using FreshCollectHook = bool (*)(std::uintptr_t address, std::size_t bytes, void (*written)(void*, std::uintptr_t, std::uintptr_t), void* context);
void SetFreshCollectHook(FreshCollectHook hook);
#endif
bool Watched(std::uint64_t address, std::size_t bytes);
bool OnlyRewatchedSince(std::uint64_t address, std::size_t bytes, std::uint64_t generation);
bool StoredOnlyUnwatchedSince(std::uint64_t address, std::size_t bytes, std::uint64_t generation);
bool Rewatched(std::uint64_t address, std::size_t bytes);
void RewatchedBlocks(std::uint64_t address, std::size_t bytes, std::span<const std::uint64_t> since, std::span<std::uint8_t> rewatched);
std::uint64_t CollectWrites(std::uint64_t address, std::size_t bytes);
struct WriteSubscription;
bool WriteIndexEnabled();
std::shared_ptr<WriteSubscription> SubscribeWrites(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges);
std::uint64_t SubscriptionGeneration(const WriteSubscription& subscription);
std::span<const std::pair<std::uint64_t, std::uint64_t>> SubscriptionSpans(const WriteSubscription& subscription);
bool SweepSubscription(const WriteSubscription& subscription);
bool SubscriptionBumpsSince(const WriteSubscription& subscription, std::uint64_t generation, std::vector<std::uint64_t>& blocks, std::vector<std::uint64_t>& lookupBlocks);
void TrimSubscriptionBumps(WriteSubscription& subscription, std::uint64_t generation);
std::uint64_t WriteBlockOf(std::uint64_t address);
enum class WriterSource : std::uint8_t { Cpu, Gpu, Unproven };
void SetWriterHook(void (*hook)(WriterSource source, std::uint64_t address, std::size_t bytes));
void NoteGpuWrite(std::uint64_t address, std::size_t bytes);
void NoteGpuPending(std::uint64_t address, std::size_t bytes);
void NoteTextureReleased(std::uint64_t address);
enum class WriteBumpSource : std::uint8_t { Cpu, Driver, Pending, Unwatch, Forget, Release, Import, Count };
struct WriteIndexStats {
    std::uint64_t subscriptions = 0;
    std::uint64_t blocks = 0;
    std::uint64_t bumps = 0;
    std::uint64_t lookups = 0;
    std::uint64_t sweeps = 0;
    std::uint64_t sweepFailures = 0;
    std::uint64_t overflows = 0;
    std::uint64_t lookupNanoseconds = 0;
    std::array<std::uint64_t, static_cast<std::size_t>(WriteBumpSource::Count)> bySource{};
};
WriteIndexStats WriteIndexCounted();
void ResetWriteIndexCounts();
bool UnchangedSince(std::uint64_t address, std::size_t bytes, std::uint64_t generation);
// UnchangedSince for several ranges under one tracker lock: true only when every one holds.
struct UnchangedQuery {
    std::uint64_t address;
    std::size_t bytes;
    std::uint64_t generation;
};
bool WrittenSince(std::uint64_t address, std::size_t bytes, std::uint64_t generation);
bool WrittenBesidesImageSavesSince(std::uint64_t address, std::size_t bytes, std::uint64_t generation);
class ImageSaveScope {
public:
    ImageSaveScope();
    ~ImageSaveScope();
    ImageSaveScope(const ImageSaveScope&) = delete;
    ImageSaveScope& operator=(const ImageSaveScope&) = delete;

private:
    bool previous;
};
bool AliasTracking();
void AliasWrittenRanges(std::uint64_t address, std::size_t bytes, std::uint64_t generation, std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges);
void CollectWatchedParts(std::uint64_t address, std::size_t bytes);
bool CpuStoredSince(std::uint64_t address, std::size_t bytes, std::uint64_t generation);
bool UnchangedSinceAll(std::span<const UnchangedQuery> queries);
bool StoreUnchangedSince(std::uint64_t address, std::size_t bytes, std::uint64_t generation);
std::uint64_t CollectCommittedWrites(std::uint64_t address, std::size_t bytes, std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges);
std::uint64_t WriteGeneration();
// With `unproven`, the ranges of the blocks only a failed walk stamped go there instead of `written`.
std::uint64_t CollectWrittenBlocks(std::uint64_t address, std::size_t bytes, std::uint64_t since, std::vector<std::pair<std::uint64_t, std::uint64_t>>& written, bool skipRewatch = false, std::vector<std::pair<std::uint64_t, std::uint64_t>>* unproven = nullptr);
std::uint64_t ChangedSince(std::uint64_t address, std::size_t bytes, std::uint64_t since, std::vector<std::pair<std::uint64_t, std::uint64_t>>& changed);
void SetChangedSinceWalkFailureForTest(bool fail);
bool UnchangedCommittedSince(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges, std::uint64_t generation);
// Returns the generation the blocks were stamped with (0 when the arena is not write-watched):
// UnchangedSince(range, it) holds until the next store over the range.
std::uint64_t MarkWritten(std::uint64_t address, std::size_t bytes);
std::uint64_t MarkPossiblyWritten(std::uint64_t address, std::size_t bytes);
std::uint64_t MarkPossiblyWritten(std::uint64_t address, std::size_t bytes, std::uint64_t& order);
void ForgetKnownZero(std::uint64_t address, std::size_t bytes);
std::uint64_t KnownZeroMarks();
void MaterializeKnownZero(std::uint64_t address, std::size_t bytes);
void MaterializeCommitted_nid_no_patch(std::uint64_t address, std::size_t bytes);
std::uint64_t StoreOwnBytes(std::uint64_t address, std::size_t bytes, const std::function<void()>& store);
std::uint64_t StoreOwnBytes(std::uint64_t address, std::size_t bytes, const std::function<void(std::span<std::byte>)>& store);
std::uint64_t StoreOwnBytes(std::uint64_t address, std::span<const std::byte> source, const std::function<void()>& stored = {});
std::uint64_t StoreOwnLabels(std::uint64_t address, std::span<const std::byte> source, std::size_t width, const std::function<void()>& stored = {});
void SetOwnStoreCompare(bool compare);
void SetStoreGuard(void (*guard)(std::uint64_t address, std::size_t bytes));
void SetLeftWatchCompare(bool compare);
void SeedComparedPages(std::uint64_t address, std::span<const std::byte> bytes);
void UpdateComparedPages(std::uint64_t address, std::span<const std::byte> bytes);
void ForgetComparedPages(std::uint64_t address, std::size_t bytes);
void ChangedComparedPages(std::uint64_t address, std::size_t bytes, std::vector<std::pair<std::uint64_t, std::uint64_t>>& changed);
void SetComparedDecisionHookForTest(void (*hook)());
bool StoredOver(std::uint64_t address, std::size_t bytes, std::uint64_t generation);
bool DriverStoredOver(std::uint64_t address, std::size_t bytes, std::uint64_t generation);
bool StoredAllSince_nid_no_patch(std::uint64_t address, std::size_t bytes, std::uint64_t generation);
// The byte ranges the driver stored over [address, address + bytes) after `generation`, merged and in
// address order; nullopt when they are not known exactly (a CPU store, a dropped or possible piece,
// a page written beside the pieces, an unwatched part).
std::optional<std::vector<std::pair<std::uint64_t, std::uint64_t>>> DriverStoredRanges_nid_no_patch(std::uint64_t address, std::size_t bytes, std::uint64_t generation);
bool OverwrittenAllSince_nid_no_patch(std::uint64_t address, std::size_t bytes, std::uint64_t generation);
// Collect epoch: within one epoch a range already collected is not walked again, CollectWrites
// returns the current generation instead. A guest write landing between two collects of the same
// epoch is seen by the next epoch, which is the ordering real hardware gives a CPU write made while a
// submission runs. The driver's own writes (Write, WriteChanged, MarkWritten) stamp their blocks, so
// they are never hidden. APS5_NO_COLLECT_MEMO=1 disables the memo. CollectWritesUncached always walks:
// for decisions about which blocks the CPU wrote while a GPU result was pending (a stale answer there
// stores old texels over reused memory). The collect that starts such a pending period
// (StorageTexture::markLayersPending) may be memoized: its caller reads TrackerGeneration after it,
// so a store the memoized walk missed is stamped above that generation by a later walk (at the
// latest the decision's own uncached one) and counts as made while the result was pending, while a
// store ordered before the draw was made before the epoch's ordering point, so the memoized walk,
// which started after that point, stamped it. APS5_NO_MEMO_PENDING_COLLECT walks there again.
// The epoch is per queue worker: BumpCollectEpoch advances the calling thread's epoch to a value no
// other thread ever holds. Each 64 KiB block records the counter value read before its last complete
// walk, and a request of epoch e is answered by any walk of the block made at or after e, by
// whichever thread: such a walk started after the bump that produced e. A mapping or unwatch change
// invalidates every recorded walk. The calling thread's epoch advances at the hardware
// ordering points of its queue: the start of a submission, a WAIT_REG_MEM the CPU may have satisfied
// (at entry, polled, timed out, or by another queue's recorded label; a label this queue recorded
// itself orders no CPU write), a device drain, and before reaping completions outside a submission.
// A thread that never bumps (the presenter, game threads inside the flush hook) gets a fresh epoch
// for every collect: nothing is reused without an ordering point. APS5_PACKET_EPOCH=1 makes the
// workers bump before every packet as before. CollectEpochBumps counts the bumps ([guestmem] line).
void BumpCollectEpoch();
void BumpCollectEpochSince(std::uint64_t since);
void RaiseCollectSince(std::uint64_t since);
void ShareCollectWalks(bool share);
bool CollectWalksShared();
std::uint64_t CollectSince();
std::uint64_t SteadyNanoseconds();
void AdoptLatestCollectEpoch();
std::uint64_t ProofSerial();
enum class StoreSite : std::uint8_t { Driver, NonDraw, CopiedWriters, CompletionLabel, WriteBack, OwnStore, Written, GuestWriteBack, HeldWriteBack, LateCompletionLabel, GpuMutex, Count };
const char* StoreSiteName(StoreSite site);
inline constexpr std::size_t StoreSiteCount = static_cast<std::size_t>(StoreSite::Count);
struct ProofBreakCounts {
    std::array<std::uint64_t, StoreSiteCount> sites{};
    std::uint64_t emptyWriteBacks = 0;
    std::uint64_t unchangedWriteBacks = 0;
};
bool ProofBreaksCounted();
void HoldProofBreaksForTest(bool held);
ProofBreakCounts TakeProofBreakCounts();
std::uint64_t OwnProofBreaks();
void BreakProofs(StoreSite site = StoreSite::Driver);
void BreakProofs(std::uint64_t address, std::size_t bytes, StoreSite site = StoreSite::Driver);
struct ProofBreak {
    StoreSite site = StoreSite::Driver;
    std::uint64_t address = 0;
    std::uint64_t bytes = 0;
};
class ProofBreakTrace {
public:
    ProofBreakTrace();
    ~ProofBreakTrace();
    ProofBreakTrace(const ProofBreakTrace&) = delete;
    ProofBreakTrace& operator=(const ProofBreakTrace&) = delete;
    void Note(const ProofBreak& entry);
    const std::vector<ProofBreak>& Breaks() const { return breaks; }
    std::uint64_t Count() const { return count; }

private:
    std::vector<ProofBreak> breaks;
    std::uint64_t count = 0;
    ProofBreakTrace* previous = nullptr;
};
void MarkProofThread();
std::uint64_t CollectEpoch();
std::uint64_t CollectEpochBumps();
void SetCollectPrefetch(bool enabled);
std::uint64_t CollectPrefetchWalks();
std::uint64_t ThreadCollectEpoch();
std::uint64_t UnwatchSerial();
bool UnwatchChangesSince(std::uint64_t since, std::vector<std::pair<std::uint64_t, std::uint64_t>>& spans, std::uint64_t& current);
std::uint64_t CollectWritesUncached(std::uint64_t address, std::size_t bytes);
struct GpuUseObservation {
    std::uint64_t address = 0;
    std::size_t bytes = 0;
    std::uint64_t generation = 0;
    std::uint64_t epoch = 0;
    std::uint64_t unwatched = 0;
    std::uint64_t mapping = 0;
    std::uint64_t walked = 0;
};
void CollectWritesForGpuUse(const UnchangedQuery& range, GpuUseObservation& observation);
struct Observation {
    enum class Status { Complete, Refused, Uncovered, Failed };
    Status status = Status::Failed;
    std::uint64_t generation = 0;
};
Observation Observe(std::uint64_t address, std::size_t bytes);
void SetObservationHookForTest(void (*hook)(int point));
void SetObservationFailureForTest(bool fail);
void SetWriteChangedIfHeldHookForTest(void (*hook)(std::uint64_t address, std::size_t bytes));
// The tracker's current generation (every collect and MarkWritten bumps it): a stamp taken after
// a set of driver stores, for UnchangedSinceCollected to compare against later. Read under the
// tracker mutex, so every collect that bumped before it has finished its walk and every later
// collect stamps newer.
std::uint64_t TrackerGeneration();
void AdvanceTrackerGenerationForTest(std::uint64_t generation);
std::uint64_t NewestStamp(std::uint64_t address, std::size_t bytes);
std::uint64_t UntrackedHint(std::uint64_t address, std::size_t bytes);
// Whether no CPU write touched the range since `generation`: an uncached resetting collect of the
// range's pages first (a game store not collected yet becomes a block stamp), then the compare over
// the stamps collects make (dirty pages), not the MarkWritten stamps of the driver's own GPU label
// records, which share the title's label blocks. False when the arena is not write-watched.
bool UnchangedSinceCollected(std::uint64_t address, std::size_t bytes, std::uint64_t generation);
bool CpuWroteSince(std::uint64_t address, std::size_t bytes, std::uint64_t generation);
bool UnchangedSinceLastCollect(std::uint64_t address, std::size_t bytes, std::uint64_t generation);
bool CpuWroteSinceLastCollect(std::uint64_t address, std::size_t bytes, std::uint64_t generation);
bool CpuUnchangedSinceLastCollect(std::uint64_t address, std::size_t bytes, std::uint64_t generation);
bool StoreUnchangedSinceLastCollect(std::uint64_t address, std::size_t bytes, std::uint64_t generation);
// Per 64 KiB tracker block of [address, address + bytes) (block 0 holds `address`): `changed[k]`
// receives whether the block was stamped after generations[k] (UnchangedSince over that block
// alone), `cpu[k]`, when given, whether a collect stamped it after (a CPU store, as
// UnchangedSinceCollected tells them apart from the driver's MarkWritten stamps, but without its
// walk: the caller collected the range first). One tracker lock for the whole range. Outside the
// watched arena, or for a generation of 0, a block reads as changed.
constexpr std::uint8_t BlockUnchanged = 0;
constexpr std::uint8_t BlockWritten = 1;
bool ChangedBlocks(std::uint64_t address, std::size_t bytes, std::span<const std::uint64_t> generations, std::span<std::uint8_t> changed, std::span<std::uint8_t> cpu = {}, std::uint64_t* observedGeneration = nullptr);
bool ChangedBlocks(std::uint64_t address, std::size_t bytes, std::span<const std::uint64_t> generations, std::span<std::uint8_t> changed, std::span<std::uint8_t> cpu, std::span<std::uint8_t> unknown);
void BlocksUnchangedSince(std::span<const UnchangedQuery> queries, std::span<std::uint8_t> unchanged);

// Serializes device work: draws, dispatches, presentation and the deferred write-backs below. The
// mutex is recursive; it is wrapped so every acquisition (std::lock_guard at any site) measures how
// long it waited: the graphics worker's frame is mostly spent waiting for this lock behind the
// compute workers, and that wait has to stay visible. Under APS5_PROFILE_DRAW each thread reports its
// waits in a [lock] line every 10 s (APS5_NO_LOCK_PROFILE=1 turns the timing off); a queue worker tags
// its thread with TagGpuLockThread so the line names the queue.
class GpuMutexType {
public:
    void lock();
    bool try_lock();
    void unlock();
    // Whether the calling thread holds the mutex (at any depth): the APS5_ASSERT_GPU_LOCK checks
    // (AssertGpuLockHeld) and code that must know whether it runs inside the device lock.
    bool HeldByThisThread() const;
    // The calling thread's recursion depth (0 when it does not hold the mutex): 1 means its
    // current acquisition is the outermost, so code that releases the mutex around a wait
    // (Recorder::SyncThrough for the flush hook) gives up no caller's hold.
    std::uint32_t DepthOnThisThread() const;
    std::uint32_t Waiters() const { return waiters.load(std::memory_order_relaxed); }

private:
    void enter();
    void block();
    bool tryEnter();
    void acquired();
    Mutex mutex;
    std::atomic<std::uint32_t> waiters{0};
    // The holder's thread token and recursion depth, written by the holder only; another thread
    // reads the owner just to see that it is not itself.
    std::atomic<const void*> owner{nullptr};
    std::uint32_t depth = 0;
};
GpuMutexType& GpuMutex();
void SetGpuMutexBlockHookForTest(void (*hook)());
std::function<bool()> YieldToGpuMutexWaiters(std::function<bool()> stop);
// Called on the thread that just gave up its outermost hold, right after the mutex was released:
// work the hold deferred to run without it (the recorder's release of the objects completed batches
// kept). One hook, set once; it must not take GpuMutex itself.
void SetGpuUnlockHook(void (*hook)());
std::uint64_t GpuHoldSerial();
// Debug aid (APS5_ASSERT_GPU_LOCK=1): aborts with a [lock] line naming `where` when the calling
// thread does not hold GpuMutex. Recording, submits, command batches and the detiler's pools must
// only be reached under it (a resource build's stage A runs without it, see ShaderResources).
void AssertGpuLockHeld(const char* where);
void TagGpuLockThread(std::uint32_t queue);
// The presenter stays untagged (its tag is a queue id to the recorder) but takes its own column
// of the [lock] holder matrix, apart from the game threads.
void MarkPresenterThread();
// The queue tag of the calling thread (0xffffffff when untagged), for reports that name the thread.
std::uint32_t GpuLockThreadTag();
// Lock sites (APS5_PROFILE_DRAW): a caller names the site of its next lock() so the [lock] line
// splits acquisitions and waits per site (whose holds queue 0 waits behind is then measurable). The
// tag is consumed by that acquisition, so a nested lock inside the flush hook is attributed to the
// hook, and an acquisition nobody tagged counts as "other". Try-only acquisitions are not counted
// as acquisitions; the hold they start is timed under "try". Holds are timed per site as well (the
// outermost acquisition of a thread until its unlock; APS5_NO_HOLD_PROFILE=1 turns that off), so
// the line shows who holds the mutex, not only who waits for it.
enum class GpuLockSite : std::uint8_t { Other = 0, Dispatch, Indirect, Draw, Hook, Wait, Label, Flush, Present, Fill, Copy, End, Try, Count };
void TagGpuLockSite(GpuLockSite site);
// A GPU wait (a fence or timeline wait that found its work unfinished) made while the calling
// thread holds GpuMutex: counted on the thread's [lock] line as 'locked GPU waits' (APS5_PROFILE_DRAW).
void NoteLockedGpuWait(double ms);
// Bytes the calling thread's write-watch collects walked so far (0 without the memory profile):
// a caller reads the difference across a span of its own work.
std::uint64_t ThreadCollectedBytes();
// A code address (a return address) as an offset into its module, in the form of the [guestmem]
// callers (symbolized with nm against the driver's image). Takes the loader lock: for reports only.
unsigned long long CodeOffset(const void* address);

// Deferred GPU writes. The graphics layer keeps the results of storage images on the GPU until guest
// memory is read; it registers a hook that stores every pending result overlapping a range, which
// every read and store through this interface calls first. Code that reads guest memory directly
// calls FlushGpuWrites itself.
void SetFlushHook(void (*hook)(std::uint64_t address, std::size_t bytes), bool (*mayWait)(std::uint64_t address, std::size_t bytes) = nullptr);
void SetQueuedWriteRecorder(bool (*recorder)(std::uint64_t address, std::size_t bytes));
bool RecordQueuedWrites(std::uint64_t address, std::size_t bytes);
void SetQueuedWriteSubmitter(void (*submitter)());
void SubmitQueuedWrites();
auto CurrentFlushHook() -> void (*)(std::uint64_t address, std::size_t bytes);
using ReadGuard = void (*)(std::uint64_t address, std::size_t bytes);
using ReadMayWait = bool (*)(std::uint64_t address, std::size_t bytes);
void SetReadGuard(ReadGuard guard, ReadMayWait mayWait = nullptr);
void SetReadGuards(ReadGuard access, ReadGuard observation, ReadMayWait mayWait = nullptr);
enum class WaitRefusal : std::uint8_t { None, Flush, ReadGuard, Drain, GpuMutex, PendingWrite, Preparation, Callees, Budget };
class WouldWait : public std::runtime_error {
public:
    explicit WouldWait(WaitRefusal reason);
    WaitRefusal Reason() const { return reason; }

private:
    WaitRefusal reason;
};
class RefuseWaits {
public:
    RefuseWaits();
    ~RefuseWaits();
    RefuseWaits(const RefuseWaits&) = delete;
    RefuseWaits& operator=(const RefuseWaits&) = delete;
    WaitRefusal Refused() const;

private:
    WaitRefusal previous;
};
bool RefusingWaits();
[[noreturn]] void RefuseWait(WaitRefusal reason);
void NoteWaitPoint();
std::uint64_t ThreadWaitPoints();
void GuardRead(std::uint64_t address, std::size_t bytes);
void FlushGpuWrites(std::uint64_t address, std::size_t bytes);
void RetireFlushHook();
void PrepareHostWrite(std::uintptr_t address, std::size_t bytes);
bool StopHostWrites(std::uint32_t boundMs);
std::uint64_t LockedHostWrites();
struct HostWriteCounts {
    std::uint64_t calls = 0;
    std::uint64_t waited = 0;
    double waitedMs = 0;
    double maxWaitedMs = 0;
};
HostWriteCounts HostWritesCounted();
void SetWaitedMsProvider(double (*provider)());
std::string HostWriteReport();
// Moves with every ForgetPages call (the libc invalidator: memory unmapped or re-registered): odd
// while the call stores its page states, moved past it after, so a reader that loads an even
// value before consulting the page states and reading directly, and the same value after, knows
// the states it consulted were current and no page it read changed its mapping meanwhile.
std::uint64_t ForgetSerial();
std::uint64_t ForgetStamp(std::uint64_t address, std::size_t bytes);
bool ForgetTracked();

// Attribution of guest memory accesses (the [hooksync] line in Recorder.cpp and the read-site
// counts of the [guestmem] line, APS5_PROFILE_DRAW): a sync the flush hook makes for an access has
// to be charged to the PM4 packet and the driver code that made the access. A queue worker names
// the packet it executes at the top of its packet loop (SetCurrentPacket; opcode 0xffff is the
// flip); a thread that runs no packets (the presenter, game threads) reads back NoPacket. The main
// read paths name themselves with a ReadSiteScope; an access made by none of them is attributed by
// its return addresses instead (CaptureCallerOffsets).
struct PacketTag {
    std::uint32_t opcode;
    std::uint32_t queue;
};
constexpr std::uint32_t NoPacket = 0xfffffffeu;
void SetCurrentPacket(std::uint32_t opcode, std::uint32_t queue);
PacketTag CurrentPacket();

// Store: a CPU write (Write/WriteChanged) rather than a read; a hook sync made for one orders a
// write after a pending GPU write, so whether the bytes change says nothing about its necessity.
// MirrorRefresh: an address-based build bringing an image mirror up to date with guest memory
// (GuestBufferMemory.cpp: the flush before a writable mirror's compare, a new mirror's fill).
// DrawCache: a draw entry's per-stage value validation (Driver.cpp drawCache), where a draw
// capture's hook waits reappear on a hit.
// Every enumerator needs its name in ReadSiteName's table (GuestMemory.cpp).
enum class ReadSite : std::uint8_t { Unknown = 0, Capture, DispatchCache, TextureCompare, TextureRead, BufferUpload, IndexBuffer, VertexBuffer, Registers, IndirectArguments, Wait, Label, Scanout, Store, MirrorRefresh, DrawCache, HostWrite, Count };
const char* ReadSiteName(ReadSite site);
bool WritesGuestMemory(ReadSite site);
// Sets the calling thread's read site and returns the previous one (nested scopes restore it).
ReadSite SetReadSite(ReadSite site);
ReadSite CurrentReadSite();
class ReadSiteScope {
public:
    explicit ReadSiteScope(ReadSite site) : previous(SetReadSite(site)) {}
    ~ReadSiteScope() { SetReadSite(previous); }
    ReadSiteScope(const ReadSiteScope&) = delete;
    ReadSiteScope& operator=(const ReadSiteScope&) = delete;

private:
    ReadSite previous;
};
// Return addresses above the caller as offsets into the driver's module (the same form as the
// [guestmem] callers, symbolized with nm against the driver's image; an address outside the module
// is written as 0), newest first, skipping `skip` frames above the caller; returns how many were
// written. Stack unwinding, so only for rare, profiled events.
std::size_t CaptureCallerOffsets(std::span<unsigned long long> frames, unsigned skip);

}

extern "C" void AgcDriverCheckGuestMemory_nid_postfix(const void* pointer, std::size_t bytes, std::size_t alignment, bool writable = false);
extern "C" void AgcDriverStoreGuestLabel_nid_postfix(std::uint64_t* pointer, std::uint64_t value);

#endif
