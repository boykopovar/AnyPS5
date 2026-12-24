#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_RECORDER_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_RECORDER_HPP

#include "prx/libSceAgcDriver/Graphics/include/BarrierBatch.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PassHazards.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ResidentOwed.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "prx/libSceAgcDriver/Execution/include/SubmissionSnapshots.hpp"
#include <unordered_map>
#include <exception>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <array>
#include <deque>
#include <mutex>
#include <functional>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <tuple>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <string>
#include <vector>

namespace AgcDriver::Graphics {

inline bool QueryBatchesNeedFence(VkDriverId driver) {
    return driver == VK_DRIVER_ID_MOLTENVK;
}

class Buffer;
class DeviceBuffer;
class QueueSubmitter;

class CommandState {
public:
    enum Slot : std::uint32_t {
        Viewport,
        Scissor,
        DepthBias,
        DepthBounds,
        CullMode,
        FrontFace,
        DepthTest,
        DepthWrite,
        DepthCompare,
        DepthBoundsTest,
        StencilTest,
        StencilOpFront,
        StencilOpBack,
        CompareMaskFront,
        CompareMaskBack,
        WriteMaskFront,
        WriteMaskBack,
        ReferenceFront,
        ReferenceBack,
        ColorWriteMask,
        DepthBiasEnable,
        SlotCount
    };
    static constexpr std::uint32_t Mask(Slot slot) { return 1u << slot; }
    static std::uint32_t DynamicSlots(std::span<const VkDynamicState> states);

    CommandState() = default;
    CommandState(const CommandState&) = delete;
    CommandState& operator=(const CommandState&) = delete;

    void Begin(VkCommandBuffer commands, bool suppress = true);
    void Invalidate() noexcept;
    VkCommandBuffer Commands() const { return commands; }
    bool Known(Slot slot) const { return (valid & Mask(slot)) != 0; }
    VkPipeline BoundPipeline() const { return pipelineKnown ? pipeline : VK_NULL_HANDLE; }
    void BindPipeline(const Context& context, VkPipeline pipeline, std::uint32_t dynamicSlots);
    void ExecuteCommands(const Context& context, std::uint32_t count, const VkCommandBuffer* buffers);
    void SetViewport(const Context& context, const VkViewport& viewport);
    void SetScissor(const Context& context, const VkRect2D& scissor);
    void SetViewports(const Context& context, std::span<const VkViewport> viewports, std::span<const VkRect2D> scissors);
    void SetDepthBias(const Context& context, float constant, float clamp, float slope, VkDepthBiasRepresentationEXT representation = VK_DEPTH_BIAS_REPRESENTATION_LEAST_REPRESENTABLE_VALUE_FORMAT_EXT);
    void SetDepthBounds(const Context& context, float minimum, float maximum);
    void SetCullMode(const Context& context, VkCullModeFlags mode);
    void SetFrontFace(const Context& context, VkFrontFace face);
    void SetDepthTestEnable(const Context& context, VkBool32 enable);
    void SetDepthWriteEnable(const Context& context, VkBool32 enable);
    void SetDepthCompareOp(const Context& context, VkCompareOp compare);
    void SetDepthBoundsTestEnable(const Context& context, VkBool32 enable);
    void SetStencilTestEnable(const Context& context, VkBool32 enable);
    void SetStencilOp(const Context& context, VkStencilFaceFlags faces, VkStencilOp failOp, VkStencilOp passOp, VkStencilOp depthFailOp, VkCompareOp compareOp);
    void SetStencilCompareMask(const Context& context, VkStencilFaceFlags faces, std::uint32_t mask);
    void SetStencilWriteMask(const Context& context, VkStencilFaceFlags faces, std::uint32_t mask);
    void SetStencilReference(const Context& context, VkStencilFaceFlags faces, std::uint32_t reference);
    void SetColorWriteMasks(const Context& context, std::span<const VkColorComponentFlags> masks);
    void SetDepthBiasEnable(const Context& context, VkBool32 enable);

private:
    struct StencilOps {
        VkStencilOp failOp;
        VkStencilOp passOp;
        VkStencilOp depthFailOp;
        VkCompareOp compareOp;
        bool operator==(const StencilOps&) const = default;
    };
    struct ColorWriteMasks {
        std::uint32_t count;
        std::array<VkColorComponentFlags, 8> masks;
    };
    struct DepthBiasFactors {
        std::array<float, 3> factors;
        VkDepthBiasRepresentationEXT representation;
    };
    void wrote(std::uint32_t slots) { valid |= slots & trackable; overwritten |= slots; }
    template<typename TValue, typename TEqual, typename TEmit>
    void apply(Slot slot, TValue CommandState::*field, const TValue& value, TEqual equal, TEmit emit);
    template<typename TValue, typename TEmit>
    void applyFaces(Slot first, VkStencilFaceFlags faces, std::array<TValue, 2> CommandState::*field, const TValue& value, TEmit emit);

    VkCommandBuffer commands = VK_NULL_HANDLE;
    std::uint32_t trackable = 0;
    std::uint32_t valid = 0;
    std::uint32_t overwritten = 0;
    std::uint32_t dynamicSlots = 0;
    VkPipeline pipeline = VK_NULL_HANDLE;
    bool pipelineKnown = false;
    VkViewport viewport{};
    VkRect2D scissor{};
    DepthBiasFactors depthBias{};
    std::array<float, 2> depthBounds{};
    VkCullModeFlags cullMode = 0;
    VkFrontFace frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    VkBool32 depthTest = 0;
    VkBool32 depthWrite = 0;
    VkCompareOp depthCompare = VK_COMPARE_OP_NEVER;
    VkBool32 depthBoundsTest = 0;
    VkBool32 stencilTest = 0;
    std::array<StencilOps, 2> stencilOps{};
    std::array<std::uint32_t, 2> compareMasks{};
    std::array<std::uint32_t, 2> writeMasks{};
    std::array<std::uint32_t, 2> references{};
    ColorWriteMasks colorWriteMasks{};
    VkBool32 depthBiasEnable = 0;
};

// Accumulates GPU work across guest commands so the CPU does not wait for each one. Dispatches and the
// copies that feed them record into one open batch; Submit sends it to the queue without waiting and
// Sync waits for every batch, then runs its completion actions (write-backs) in order. Objects handed
// to Keep live until the batch that recorded them completed. Guest memory ranges the recorded work
// will write are noted, so a CPU access to such a range (the GuestMemory flush hook) syncs first.
// Every call happens under GuestMemory::GpuMutex, except WaitSerial and the static lock-free readers
// below. The noted ranges are also published as an immutable snapshot (rebuilt under the mutex at
// every note and after a batch's completions ran) that the flush hook reads without the mutex, so
// accesses overlapping nothing never wait behind device work.
//
// Submissions are numbered (serials) and, when the device has timeline semaphores, every Submit
// signals a timeline semaphore with its serial: a thread can then wait for "everything submitted
// up to serial S" WITHOUT the mutex (WaitSerial), because the monotonic value cannot be reset or
// recycled the way the pooled batch fences are, and afterwards run the completions under the mutex
// (FinishUpTo). Without timeline semaphores callers use the locked Sync as before.
class Recorder {
public:
    // `timelineSemaphores`: the device enabled VK_KHR_timeline_semaphore (WaitSerial is usable).
    explicit Recorder(const Context& context, bool timelineSemaphores = false);
    ~Recorder();
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

    // The open batch's command buffer, starting a batch when none is open. `coveredAccess`, when
    // given, receives the destination access mask of the last recorded command's trailing barrier
    // when that barrier had ALL_COMMANDS as its destination stage (MarkCovered), else 0: every
    // write recorded so far is then available and visible to those accesses of any later stage,
    // so a dispatch, fill or copy whose leading barrier asks for a subset of them may skip it
    // (the [barriers] line counts the merges). The call clears the mask (whatever the caller
    // records is assumed uncovered until it marks); a new batch starts uncovered.
    VkCommandBuffer Commands(VkAccessFlags* coveredAccess = nullptr, VkPipelineStageFlags* coveredStages = nullptr) { return Commands(PassBreak::Command, coveredAccess, coveredStages); }
    VkCommandBuffer Commands(PassBreak closedBy, VkAccessFlags* coveredAccess = nullptr, VkPipelineStageFlags* coveredStages = nullptr);
    void MarkCovered(VkAccessFlags access, VkPipelineStageFlags stages = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, bool hostReadOwed = false);
    void MarkShaderReadsCovered() { MarkCovered(VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT); }
    void NoteGraphicsWrites();
    void ClearGraphicsWrites();
    bool HasUncoveredGraphicsWrites() const;
    static bool DispatchOverlapEnabled();
    static void SetDispatchOrder(std::uint32_t queueKey, bool unordered);
    static std::uint32_t TakeDispatchOrder(bool& unordered);
    static constexpr std::uint64_t RunAccessWritten = DispatchRunAccess::Written, RunAccessImage = DispatchRunAccess::Image, RunAccessBuffer = DispatchRunAccess::Buffer;
    using RunAccess = DispatchRunAccess::Access;
    static constexpr RunAccess RunAccessAnyImageRead{0, ~std::uint64_t{0}, RunAccessImage};
    static std::uint32_t PeekUnorderedDispatch();
    VkCommandBuffer OverlapCommands(std::uint32_t queueKey, std::span<const void* const> owners, std::span<const RunAccess> accesses, VkAccessFlags* coveredAccess, bool& overlapped, PassBreak closedBy, VkPipelineStageFlags* coveredStages = nullptr);
    void DeferDispatchBarrier(std::uint32_t queueKey, std::span<const void* const> owners, std::span<const RunAccess> accesses);
    VkCommandBuffer RunCommands(std::uint32_t queueKey, const void* owner, std::span<const RunAccess> accesses, bool& inRun, VkAccessFlags* coveredAccess, PassBreak closedBy, VkPipelineStageFlags* coveredStages = nullptr);
    void OpenBatch() { ensureOpen(); }
    bool RunOpen() const { return open != nullptr && open->deferredDispatchQueue != 0; }
    void AfterRun(std::function<void(Recorder&)> work);
    bool CloseRunOwing(const void* owner);
    struct OverlapStatistics {
        std::uint64_t deferred, overlapped, flushed;
    };
    static OverlapStatistics OverlapCounts();
    struct DrawPassStart {
        VkCommandBuffer commands = VK_NULL_HANDLE;
        bool continued = false;
        bool barrier = true;
        PassBreak reason = PassBreak::Continued;
    };
    DrawPassStart StartDrawPass(std::uint64_t key, bool forced, bool fenced, const PassAccess& access, bool secondaryContents = false);
    void LeaveRenderPassOpen(std::uint64_t key, std::uint32_t timing, bool fenced, const PassAccess& access, std::function<void(CommandState&)> afterPass = {}, bool secondaryContents = false);
    void AfterRenderPass(std::function<void(Recorder&)> work);
    static constexpr std::size_t MaxDeferredPastPass = 256;
    bool DeferPastPass(std::pair<std::uint64_t, std::uint64_t> writes, std::function<void(Recorder&)> work);
    void SealPassWriteOnly();
    static bool HasWriteOnlyHazards();
    // DCC "uncompressed" key stores (DccMetadata.cpp StoreUncompressedOnGpu): queued on the open
    // batch and recorded as one run (one barrier pair for every queued fill) at Submit, before a
    // label store (RecordStore), or before a command that writes or reads a queued range (the
    // fill must precede a later key writer or reader in the batch: FlushKeyStores by the callers
    // that know their ranges). `seed` (kept) supplies an
    // unaligned head or tail; [begin, end) is the guest range. Debug aid: APS5_DCC_KEYS_EACH=1
    // records every store at once, as before (QueueKeyStore then records and returns).
    void QueueKeyStore(VkBuffer buffer, VkDeviceSize first, VkDeviceSize last, std::shared_ptr<void> seed, std::uint64_t begin, std::uint64_t end, VkDeviceAddress target = 0);
    bool HasQueuedKeyStores() const { return open != nullptr && !open->keyStores.empty(); }
    bool QueuedKeyStoreOverlaps(std::uint64_t address, std::size_t bytes) const;
    // Whether `overlaps(begin, end)` holds for a queued store's range.
    bool AnyQueuedKeyStore(const std::function<bool(std::uint64_t, std::uint64_t)>& overlaps) const;
    void FlushKeyStores();
    void FlushKeyStoresOverlapping(std::uint64_t address, std::size_t bytes) { if (HasQueuedKeyStores() && QueuedKeyStoreOverlaps(address, bytes)) FlushKeyStores(); }
    bool Recording() const { return open != nullptr; }
    bool Idle() const { return open == nullptr && inFlight.empty(); }
    std::uint64_t OpenSerial() const { return submissions + 1; }
    const StalledBatches& FaultBatchProgress() const { return faultBatchProgress; }
    std::uint64_t CompletedThrough() const { return inFlight.empty() ? submissions : inFlight.front()->serial - 1; }
    // Whether recorded work still has completion actions (write-backs the CPU must see) to run.
    bool HasCompletions() const;
    void Keep(std::shared_ptr<void> object, std::size_t bytes = 0);
    void ExecuteSecondary(VkCommandBuffer commands, std::shared_ptr<void> release);
    bool KeepWithOutstanding(const std::shared_ptr<void>& object) noexcept;
    void KeepThroughHold(std::shared_ptr<void> object);
    void ReserveRetention(std::size_t additional);
    template<typename T>
    void Retain(const std::shared_ptr<T>& object) {
        if (object == nullptr) return;
        if (open == nullptr) ensureOpen();
        prepareRetention();
        const auto mask = retention.size() - 1;
        auto index = retentionHash(object.get()) & mask;
        while (retention[index].epoch == retentionEpoch) {
            const auto& kept = open->kept[retention[index].index];
            if (kept.get() == object.get() && !kept.owner_before(object) && !object.owner_before(kept)) return;
            index = (index + 1) & mask;
        }
        const auto keptIndex = open->kept.size();
        open->kept.push_back(object);
        retention[index] = {object.get(), retentionEpoch, keptIndex};
        ++retentionCount;
    }

    void KeepBytes(const void* owner, std::size_t bytes);
    void CountRetainedBytes(const void* owner, std::size_t bytes);
    void ForgetKeptBytes(const void* owner);
    enum class UploadScratch : std::uint8_t { Tiled = 0, Linear, Repack, Count };
    std::shared_ptr<DeviceBuffer> UploadScratchBuffer(UploadScratch kind, std::size_t bytes);
    static constexpr VkPipelineStageFlags UploadScratchReuseStages = VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    std::size_t OpenKeptBytes() const { return open != nullptr ? open->keptBytes : 0; }
    void FlushDeferredReleases();
    static void ReleaseFinishedKeeps();
    static constexpr std::size_t KeptBytesBudget = std::size_t{512} << 20u;
    void BoundKeptBytes();
    std::size_t InFlightKeptBytes() const { return inFlightKeptBytes; }
    enum class SnapshotUse : std::uint8_t { Storage, Vertex, Index16, Index32, Index16Restart, Index32Restart, PaddedVertex };
    static constexpr std::size_t DrawSnapshotBudget = std::size_t{1024} << 20u;
    static constexpr std::size_t DrawSnapshotEntries = 1024;
    static constexpr std::size_t UnwrittenSnapshotEntries = 4096;
    static constexpr std::size_t DrawInputBudget = std::size_t{1024} << 20u;
    static constexpr std::size_t DrawInputEntries = 16384;
    static constexpr std::size_t DrawInputMirrorBudget = std::size_t{512} << 20u;
    static constexpr std::chrono::milliseconds RefusedMirrorPause{100};
    static bool DrawInputMirrors();
    static bool KeepInputMirrors();
    enum class MirrorDrop : std::uint8_t { Registry = 0, Remap, Changed, Replaced, GrownWindow, Budget, Owned, NotSole, Failed, Count };
    struct InputMirrorCounts {
        std::uint64_t made = 0;
        std::uint64_t madeBytes = 0;
        std::uint64_t refreshed = 0;
        std::uint64_t refreshedSpans = 0;
        std::uint64_t refreshedBytes = 0;
        std::uint64_t unchangedRefreshes = 0;
        std::uint64_t refused = 0;
        std::array<std::uint64_t, static_cast<std::size_t>(MirrorDrop::Count)> drops{};
    };
    static InputMirrorCounts InputMirrorTotals();
    static const char* MirrorDropName(MirrorDrop reason);
    std::pair<std::size_t, std::size_t> DrawInputBytes() const;
    std::shared_ptr<Buffer> TessellationCaptureItems(const Context& context, std::size_t bytes);
    std::shared_ptr<Buffer> UnwrittenDrawSnapshot(std::uint64_t address, std::size_t bytes, const std::array<std::uint64_t, 3>& stamp, VkDeviceSize* offset = nullptr);
    void NoteUnwrittenDrawSnapshot(std::uint64_t address, std::size_t bytes, const std::array<std::uint64_t, 3>& stamp, std::shared_ptr<Buffer> buffer, VkDeviceSize offset = 0);
    std::shared_ptr<Buffer> ReusableDrawSnapshot(std::uint64_t address, std::size_t bytes, SnapshotUse use = SnapshotUse::Storage, std::uint32_t* derived = nullptr, std::uint64_t generation = 0, VkDeviceSize* offset = nullptr, std::size_t from = 0, std::uint32_t* lowest = nullptr, bool mirrored = false);
    bool ShorterDrawSnapshotKept(std::uint64_t address, std::size_t bytes, SnapshotUse use) const;
    bool GuestWritesPendingIn(std::uint64_t address, std::size_t bytes) const;
    struct OwnedDrawInputProof {
        std::vector<std::uint64_t> words;
        std::uint64_t since = 0;
        std::uint64_t registry = 0;
        std::uint64_t forget = 0;
        std::uint64_t note = 0;
    };
    std::size_t OwnedDrawInputEntries() const { return ownedDrawInputs; }
    OwnedDrawInputProof ArmOwnedDrawInput(std::uint64_t address, std::size_t bytes, SnapshotUse use) const;
    std::shared_ptr<Buffer> ReusableOwnedDrawInput(std::uint64_t address, std::size_t bytes, SnapshotUse use, std::uint32_t* derived, std::size_t from = 0, std::uint32_t* lowest = nullptr);
    void KeepOwnedDrawInput(std::uint64_t address, std::size_t bytes, const OwnedDrawInputProof& proof, std::shared_ptr<Buffer> buffer, SnapshotUse use, std::uint32_t derived, std::size_t from = 0, std::uint32_t lowest = 0);
    static constexpr std::size_t ContainingSnapshotProbes = 16;
    void KeepDrawSnapshot(std::uint64_t address, std::size_t bytes, std::uint64_t generation, std::uint64_t forgetSerial, std::shared_ptr<Buffer> buffer, SnapshotUse use = SnapshotUse::Storage, std::uint32_t derived = 0, std::size_t from = 0, std::uint32_t lowest = 0, bool ownedInsertion = false);
    static constexpr std::size_t DrawUploadChunk = std::size_t{1} << 20u;
    struct UploadSlice {
        std::shared_ptr<Buffer> buffer;
        VkDeviceSize offset = 0;
        std::byte* bytes = nullptr;
    };
    UploadSlice DrawUpload(std::size_t bytes);
    static constexpr std::size_t DispatchArgumentChunk = std::size_t{64} << 10u;
    struct DispatchArgumentSlice {
        std::shared_ptr<Buffer> buffer;
        VkDeviceSize offset = 0;
        VkDeviceAddress address = 0;
    };
    DispatchArgumentSlice DispatchArguments(std::size_t bytes);
    struct DispatchArgumentStatistics {
        std::uint64_t chunks = 0;
        std::uint64_t slices = 0;
    };
    static DispatchArgumentStatistics DispatchArgumentCounts();
    static constexpr std::size_t IndexRangeEntries = 16384;
    static constexpr std::size_t KeptIndexRangeIndices = 4096;
    bool KnownHighestIndex(std::uint64_t address, std::size_t bytes, SnapshotUse use, std::optional<std::uint32_t>& highest, std::uint32_t* lowest = nullptr);
    void KeepHighestIndex(std::uint64_t address, std::size_t bytes, SnapshotUse use, std::uint64_t generation, std::uint64_t forgetSerial, std::optional<std::uint32_t> highest, std::uint32_t lowest = 0);
    void OweHostRead();
    void OnComplete(std::function<void()> action);
    using Validation = std::function<void()>;
    void OnValidated(Validation validation);
    void OnDiscard(std::function<void()> action);
    void ChangeUndoneOnDiscard(const std::function<void()>& change, std::function<void()> undo);
    void OnWriteComplete(std::uint64_t address, std::size_t bytes, std::function<void()> action);
    void NotePendingWrite(std::uint64_t address, std::size_t bytes);
    void NotePendingFill(std::uint64_t address, std::size_t bytes, std::uint8_t value);
    void NotePendingWordFill(std::uint64_t address, std::size_t bytes, std::uint32_t word);
    // Notes several [begin, end) ranges and publishes the snapshot once (a dispatch writes many buffers).
    void NotePendingWrites(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges);
    void NoteStampedWrites(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges);
    static constexpr std::int16_t ReachValue = -2;
    void NotePendingReach(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges);
    struct WriteSource {
        std::uint64_t program = 0;
        std::uint32_t queue = 0;
        bool indirect = false;
    };
    static std::uint64_t CurrentWriterProgram();
    class WriterProgramScope {
    public:
        WriterProgramScope(std::uint64_t program, bool indirect);
        ~WriterProgramScope();
        WriterProgramScope(const WriterProgramScope&) = delete;
        WriterProgramScope& operator=(const WriterProgramScope&) = delete;

    private:
        std::uint64_t previousProgram;
        bool previousIndirect;
    };
    bool PendingWriteOverlaps(std::uint64_t address, std::size_t bytes) const;
    bool PendingStoreOverlaps(std::uint64_t address, std::size_t bytes) const;
    // Whether no unfinished batch writes the range any more: no open-batch overlap, and every
    // overlapping in-flight batch's fence has signaled (its in-place GPU stores are final in host
    // memory; its completion stores are the caller's business, see VulkanDevice::CopyBuffer).
    bool PendingWriteSettled(std::uint64_t address, std::size_t bytes) const;
    bool FinishedWriteOverlaps(std::uint64_t address, std::size_t bytes) const;
    std::uint64_t LastWriteNote(std::uint64_t address, std::size_t bytes) const;
    std::uint64_t WriteNoteCount() const { return writeNoteCount; }
    std::vector<std::uint64_t> StampedNotesSince(std::uint64_t note) const;
    std::uint64_t NewestWriteNote(std::uint64_t address, std::size_t bytes) const;
    std::uint64_t NewestStoreNote(std::uint64_t address, std::size_t bytes) const;
    struct PendingWrite {
        std::uint64_t begin;
        std::uint64_t end;
        std::uint64_t note;
        int value;
        std::int64_t word = -1;
        bool finished = false;
    };
    std::vector<PendingWrite> PendingWritesOver(std::uint64_t address, std::size_t bytes) const;
    void PendingWriteRanges(std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges) const;
    // Batch read tracking: the guest ranges the recorded work reads IN PLACE through a host import
    // and the GPU has not executed yet (a V# element bound in place, a region the GPU copies out of
    // an import, an address-based build's leased heaps, indirect arguments, a GPU-direct storage
    // upload, the copy HLE's source). A CPU store into such a range before the batch ran would be
    // seen by the reader early (WAR); VulkanDevice::CopyBuffer refuses its CPU path on a hit. Noted
    // on the open batch, no snapshot: the only reader holds the mutex. `kind` names the reader for
    // the [recorder] hit counters. APS5_COPY_READ_TRACKING=0 notes nothing (ReadTracking() is then
    // false and the CPU copy falls back to Idle()).
    enum class ReadKind : std::uint8_t { DispatchElement = 0, GpuCopy, AddressBased, Indirect, StorageUpload, CopySource, DrawInput, AddressBasedReadOnly, Count };
    static bool ReadTracking();
    void NotePendingRead(std::uint64_t address, std::size_t bytes, ReadKind kind);
    void NoteGpuCopyAliases(std::uint64_t serial);
    void NotePendingReads(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges, ReadKind kind);
    using ReadList = std::vector<std::pair<std::uint64_t, std::uint64_t>>;
    void NotePendingReadList(std::shared_ptr<const ReadList> ranges, ReadKind kind);
    static bool ValidReadList(const ReadList& ranges);
    // Whether an unexecuted batch (open, or in flight with its fence unsignaled) reads the range in
    // place. A hit in an in-flight batch whose fence signaled meanwhile is a miss (one status
    // query per hit). `ignoreSignaled` false: every in-flight batch counts, whatever its fence.
    bool PendingReadOverlaps(std::uint64_t address, std::size_t bytes, bool ignoreSignaled = true) const;
    enum class GuestTouch : std::uint8_t { None = 0, Reads, Writes, Stores, Completions, Count };
    GuestTouch UnfinishedGuestTouch() const;
    // The newest batch whose noted read overlaps the range (for the [copyhle] trace and the verify
    // switch): its serial (the open batch reports the serial it will get), recording queue, reader
    // kind, and whether its fence has signaled. Nullopt: no overlap.
    struct PendingReadInfo {
        std::uint64_t serial;
        std::uint32_t queue;
        ReadKind kind;
        bool open;
        bool signaled;
    };
    std::optional<PendingReadInfo> DescribePendingRead(std::uint64_t address, std::size_t bytes) const;
    // Counters of the read tracking (cumulative, for the [recorder] line): ranges noted, overlap
    // queries, hits by reader kind, and hits ignored because the reader's fence had signaled.
    struct ReadStatistics {
        std::uint64_t noted, queries, staleIgnored;
        std::array<std::uint64_t, static_cast<std::size_t>(ReadKind::Count)> hits;
    };
    static ReadStatistics ReadCounts();
    bool TransferLane() const;
    VkCommandBuffer TransferCommands(VkPipelineStageFlags readerStages);
    bool CopyOnTransferQueue(const Buffer& source, const Buffer& destination, VkDeviceSize bytes, VkPipelineStageFlags readerStages);
    void HoldNextTransfer(VkSemaphore semaphore, std::uint64_t value);
    struct LaneBuffer {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkDeviceSize size = 0;
        bool hostAllocation = false;
        VkDeviceSize offset = 0;
    };
    bool CopyBackLane() const;
    bool CopyBackAfterBatch(const LaneBuffer& source, const LaneBuffer& destination, std::span<const VkBufferCopy> regions, std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges, std::shared_ptr<void> sourceOwner);
    struct TransferStatistics {
        std::uint64_t submits, copies, bytes, refused, copyBacks, copyBackBytes, copyBackRefused, copyBackWaits, mirrorsBehindCopyBack, copyBackImports;
    };
    static TransferStatistics TransferCounts();
    // Whether the OPEN (unsubmitted) batch writes the range: a wait on such a range must submit it.
    bool OpenWriteOverlaps(std::uint64_t address, std::size_t bytes) const;
    bool OpenCompletionPending() const;
    std::uint64_t PendingWriterSerial(std::uint64_t address, std::size_t bytes) const;
    std::uint64_t PendingWriterSerial(std::uint64_t address, std::size_t bytes, std::span<const std::uint64_t> exceptNotes) const;
    std::uint64_t PendingLeaseSerial(std::uint64_t address, std::size_t bytes) const;
    // What SyncThrough(address, bytes) would wait for, for the [hooksync] attribution: the newest
    // batch whose noted range overlaps the access (the open batch counts first, with the serial it
    // will get), whether that batch's fence has already signaled (its GPU work is done, so the
    // access's bytes are already final; never for the open batch), that noted range, and how many
    // batches the wait finishes. Nullopt: no overlap.
    struct PendingWriteInfo {
        std::uint64_t serial;
        bool open;
        bool signaled;
        std::uint64_t rangeBegin;
        std::uint64_t rangeEnd;
        std::size_t batchesToFinish;
        bool reachOnly = false;
        WriteSource writer;
        std::uint64_t reachBytes = 0;
    };
    std::optional<PendingWriteInfo> DescribePendingWrite(std::uint64_t address, std::size_t bytes, bool classifyReach = false) const;
    // Ends and submits the open batch without waiting.
    void Submit();
    void HoldNextSubmit(VkSemaphore semaphore, std::uint64_t value);
    bool SubmitHeld() const;
    // Submits the open batch and returns the serial of the newest submitted batch (0 when nothing was
    // ever submitted); WaitSerial(serial) then covers all recorded work.
    std::uint64_t SubmitAndEpoch();
    std::uint64_t OpenBatchSerial();
    bool HasTimeline() const { return timeline != VK_NULL_HANDLE; }
    struct IndirectSite {
        std::uint64_t program = 0;
        std::uint64_t variant = 0;
        std::uint64_t arguments = 0;
        std::uint32_t queue = 0;
    };
    static bool CheckGpuIndirect();
    static std::string IndirectFault();
    static std::string TakeIndirectFault();
    bool DispatchArgumentsReady();
    bool RecordDispatchArguments(VkCommandBuffer commands, VkDeviceAddress source, VkDeviceAddress arguments, const std::array<std::uint32_t, 3>* threadGroup = nullptr, const IndirectSite* site = nullptr);
    struct StorePageGather {
        VkDeviceAddress fault = 0;
        VkDeviceAddress pages = 0;
        VkDeviceAddress targets = 0;
        std::uint64_t base = 0;
        std::uint32_t count = 0;
        std::uint32_t slots = 0;
    };
    void RecordStorePageGather(VkCommandBuffer commands, const StorePageGather& gather);
    std::unique_ptr<Buffer> TakeStorePagePool(std::size_t bytes);
    void KeepStorePagePool(std::unique_ptr<Buffer> pool);
    // Waits until every batch up to `serial` completed on the GPU. Called WITHOUT GuestMemory::GpuMutex:
    // it touches only the immutable timeline semaphore (the caller keeps the device alive). Requires
    // HasTimeline(); the debug switch APS5_NO_TIMELINE makes the device create the recorder without one.
    void WaitSerial(std::uint64_t serial);
    bool WaitSerialFor(std::uint64_t serial, std::uint64_t timeoutNanos);
    // Under the mutex: finishes (completions, release) the in-flight batches up to `serial`, from the
    // front only; tolerates batches another thread finished meanwhile. Later batches stay in flight.
    void FinishUpTo(std::uint64_t serial);
    // Submits and waits for every batch, running completions in order.
    void Sync();
    void CountSamples();
    bool CountingSamples() const { return countingSamples; }
    bool CountsSamplesInSegments() const { return segmentMode(); }
    bool CountsDraw(bool enabled) const { return countingSamples && (enabled || !segmentMode()); }
    bool RecordMeshArguments(VkCommandBuffer commands, VkDeviceAddress record, VkDeviceAddress arguments, std::span<const std::uint32_t, 10> rules);
    bool RecordChangedCopy(VkCommandBuffer commands, VkDeviceAddress result, VkDeviceAddress snapshot, VkDeviceAddress target, std::uint32_t dwords, VkDeviceAddress counter = 0);
    struct BoundWords {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceSize offset = 0;
    };
    bool RecordBoundChangedCopy(VkCommandBuffer commands, BoundWords result, BoundWords snapshot, BoundWords target, std::uint32_t dwords, VkBuffer counter = VK_NULL_HANDLE);
    bool ChangedCopyReady(bool addressed);
    static void RefuseChangedCopiesForTest(bool refuse);
    std::uint64_t SamplesTotal();
    bool DumpSamples(VkDeviceAddress target, std::uint64_t address = 0, std::uint32_t blocks = 0xffffu);
    void NoteSampledDraw(VkCommandBuffer commands, bool counted = true);
    void NoteShaderCountedDraw(VkCommandBuffer commands, std::uint64_t program = 0);
    bool CountsShaderSamples() const;
    void NoteDrawTraceToken(std::uint64_t token) noexcept;
    void NoteFaultToken(AgcDriver::FaultToken token) noexcept;
    bool QueuesSampleDumps() const;
    void PrepareSampleSlot();
    void EndPassSamples();
    bool CanHoldSampledDraws(std::uint32_t resumes) const;
    void HoldSampledDraws();
    void ResumeSampledDraws();
    void RecordUncounted(const std::function<void(CommandState&)>& record);
    CommandState& GraphicsState();
    struct SampleDumpStatistics {
        std::uint64_t queued;
        std::uint64_t queuedInPass;
        std::uint64_t recordedAtOnce;
        std::uint64_t segments;
        std::uint64_t folds;
        std::uint64_t capacityFolds;
    };
    static SampleDumpStatistics SampleDumpCounts();
    struct QueuedWrite {
        std::uint64_t begin;
        std::uint64_t end;
        bool computed;
    };
    static std::vector<std::size_t> QueuedWriteOrder(std::span<const QueuedWrite> writes);
    static std::vector<std::size_t> QueuedWriteGroups(std::span<const QueuedWrite> writes);
    // Waits only for the batches up to the newest one that writes the range (submitting the open
    // batch when it is that one); later batches stay in flight. Fences of one queue signal in
    // submission order, so completions still run in order. Debug aid: APS5_NO_SYNC_THROUGH=1 syncs all.
    // `waitUnlocked` (the flush hook): when the caller's GpuMutex acquisition is the outermost one
    // on this thread and the device has a timeline, the GPU wait runs WITHOUT the mutex (released
    // and retaken here; the caller must hold nothing else that orders after it) and only the
    // completions run under it, so other queues do not queue behind a CPU read's wait. Inside a
    // batch's completion action no wait is made at all: every batch still in flight was recorded
    // after the completing one, and its store is that batch's in-order write (see Recorder.cpp).
    void SyncThrough(std::uint64_t address, std::size_t bytes, bool waitUnlocked = false);
    // Completes batches that already finished; returns whether nothing is in flight.
    bool Reap();
    std::exception_ptr ReapForSubmission();
    void RequestStorageReclaim() { storageReclaimRequested = true; }
    std::uint64_t Submissions() const { return submissions; }
    std::uint64_t TimingPoolsCreated() const { return timingPoolsCreated; }
    // Batches submitted and not yet finished (what a full Sync() waits for); under GuestMemory::GpuMutex.
    std::size_t InFlightBatches() const { return inFlight.size(); }
    bool SubmittedWorkRunning() const;
    // Reaps that retired at least one batch so far (the [recorder] line's 'with work' count).
    static std::uint64_t ReapsWithWork();
    static void DestroyThreadDeferred();

    // A store of `bytes` into a host import (a label, or a COPY_DATA/DMA_DATA/DUMP_CONST_RAM store
    // of up to 64 KiB; `address` is its guest address) recorded into the open batch: ordered
    // after everything recorded before it and visible to the host and to later work. The stores
    // of a batch form one run recorded as the batch's last commands at Submit: one barrier
    // (everything so far -> transfer and host: every result of the batch reaches host memory
    // before any label of it lands, the order the title's pollers rely on), the
    // vkCmdUpdateBuffers, one transfer -> host barrier. A later command of the batch that writes
    // over a queued store's bytes or reads them in place must find the store recorded (the
    // callers that know their ranges call FlushStoresOverlapping, or FlushStores when they do
    // not, before recording): the run is then recorded in place, with a trailing barrier toward
    // the later work, and the next store starts a new run. Within a run a store contiguous with
    // the last queued one joins its vkCmdUpdateBuffer, one inside it replaces its bytes (the
    // later store wins, as in program order), and every store after the first of its group gets a
    // transfer-to-transfer barrier first (WAW for one overlapping a store queued earlier, program
    // order otherwise), so the run's stores land for a polling host in program order too and each
    // earlier one is available to it. Debug
    // aids: APS5_LABEL_RUNS_INLINE=1 records the stores at once and closes the run at the next
    // command (Commands()) or at Submit, as before; APS5_NO_LABEL_RUNS=1 gives every store
    // barriers of its own.
    void RecordStore(VkBuffer buffer, VkDeviceSize offset, std::span<const std::byte> bytes, std::uint64_t address);
    bool HasQueuedStores() const { return open != nullptr && !open->run.queued.empty(); }
    bool QueuedStoreOverlaps(std::uint64_t address, std::size_t bytes) const;
    bool QueuedStoreMayOverlap(std::uint64_t address, std::size_t bytes) const;
    // Whether `overlaps(begin, end)` holds for a queued store's guest range.
    bool AnyQueuedStore(const std::function<bool(std::uint64_t, std::uint64_t)>& overlaps) const;
    void FlushStores();
    void FlushStoresOverlapping(std::uint64_t address, std::size_t bytes);
    void FlushQueuedStoresOverlapping(std::uint64_t address, std::size_t bytes) { if (HasQueuedStores() && QueuedStoreOverlaps(address, bytes)) FlushStores(); }

    // Pending-label table. A GPU label (RELEASE_MEM/WRITE_DATA recorded as a store into the batch)
    // is noted per 4-byte dword with the value it will store and a record-order stamp (the driver's
    // event serial, taken when the label is recorded). A WAIT_REG_MEM whose submission was received
    // (stamped) BEFORE the label was recorded may take the value from the table instead of waiting
    // for the GPU: any CPU store the game ordered before that submit call precedes the label in
    // program order exactly as on hardware, and later recorded work follows the label in queue
    // order. Entries recorded before the submission (the previous frame's label at the same address)
    // are trusted only under the late rule below (APS5_LABEL_TRUST_LATE=0 never trusts them).
    // Entries leave the table with their batch (a memory bound only). The note also enters the
    // label's range as a pending write of the open batch (the flush hook syncs CPU reads), marked
    // as the label's own so it does not count as an overwrite of the entry.
    static constexpr std::size_t LabelTableBytes = 64;
    void NoteLabel(std::uint64_t address, std::span<const std::byte> bytes, std::uint64_t stamp, std::uint32_t queue, bool covered = false);
    // Late rule: an entry whose stamp is not newer than the wait's submission is still the value
    // memory will hold, unless a CPU store touched the dword since it was recorded (the table
    // cannot see CPU stores; the title recycles label slots by CPU writes) or a later recorded
    // non-label GPU write covers it. The table refuses a queued entry, one flagged `overwritten`
    // (noteWrite), and one whose record group has not closed (generation 0); the caller checks the
    // CPU side with GuestMemory::UnchangedSinceCollected against the hit's generation. Labels are
    // noted in groups (a worker's deferred labels recorded back to back, or one immediate label
    // or store): CloseLabelGroup, called by the recording thread after the group's last
    // MarkWritten, stamps the group's entries with the write tracker's generation at that point;
    // per-entry capture would fail, as the next label of the group stamps the shared 64 KiB block
    // newer. A generation of 0 leaves the entries unclosed (a failed record), as does a batch
    // already submitted at the close (its value may have landed before the generation was taken).
    static void CloseLabelGroup(std::uint64_t trackerGeneration);
    static bool LateTrust();
    struct LabelHit {
        std::uint64_t value;
        // The recording queue of the first dword, and its record stamp.
        std::uint32_t queue;
        std::uint64_t stamp;
        // Taken under the late rule: `generation` is the oldest group generation of the dwords.
        bool late;
        std::uint64_t generation;
    };
    // Why a lookup refused a late candidate (an entry with stamp <= afterStamp), for the trace.
    // BehindCompletion replaces the other reasons when the refused entry's value reaches memory
    // only through a completion action of its batch (AfterCompletions: the GPU has no view of the
    // range, or a write-back overwrote the GPU's store): a poller must reap that batch to converge.
    enum class LabelRefusal : std::uint8_t { None = 0, TrustOff, Queued, Overwritten, Unclosed, BehindCompletion };
    // Per calling thread (lookups run on the waiting worker): late candidates seen, in both modes,
    // and the refusals by reason ([packets] line deltas).
    struct LateStatistics {
        std::uint64_t candidates, queued, overwritten, unclosed;
    };
    static LateStatistics LateCounts();
    // The 4- or 8-byte value the table holds for `address` when every dword is present with a stamp
    // newer than `afterStamp`, or trustable under the late rule.
    std::optional<LabelHit> PendingLabel(std::uint64_t address, std::size_t bytes, std::uint64_t afterStamp, LabelRefusal* refusal = nullptr) const;
    std::size_t PendingLabels() const;
    // Whether any tracked label dword (recorded, or queued by a worker and not recorded yet) lies
    // inside [address, address + bytes): a range query for large ranges (a fill of megabytes),
    // where a per-dword lookup would not do.
    bool PendingLabelIn(std::uint64_t address, std::size_t bytes) const;
    bool CompletionLabelIn(std::uint64_t address, std::size_t bytes) const;
    // PendingLabel of the active recorder WITHOUT GuestMemory::GpuMutex: the table has a small mutex
    // of its own (every mutation holds both), so a WAIT_REG_MEM consults it without queueing behind
    // device work. Nothing is done under the table mutex but the lookup (it never takes the GPU mutex).
    static std::optional<LabelHit> LookupLabel(std::uint64_t address, std::size_t bytes, std::uint64_t afterStamp, LabelRefusal* refusal = nullptr);
    // The value alone, for callers asking whether any label is pending in a dword (afterStamp 0).
    static std::optional<std::uint64_t> LookupLabelValue(std::uint64_t address, std::size_t bytes, std::uint64_t afterStamp);
    struct OwnLabel {
        std::uint64_t value = 0;
        std::uint64_t mask = 0;
        std::array<std::vector<std::uint32_t>, 2> sinceCovered;
    };
    static OwnLabel UnlandedOwnLabel(std::uint64_t address, std::size_t bytes, std::uint32_t queue);
    static bool WideLabelIn(std::uint64_t address, std::size_t bytes);
    static bool LookupStoredBytes(std::uint64_t address, std::span<std::byte> bytes);
    enum class OwnLabelLookup : std::uint8_t { NotLabels, Served, Refused };
    static OwnLabelLookup LookupOwnLabelBytes(std::uint64_t address, std::span<std::byte> bytes, std::uint32_t queue);
    static bool RecordQueuedLabelsOver(std::uint64_t address, std::size_t bytes);
    static void SubmitActiveBatch();
    static std::uint64_t HookSyncCount();
    // A label a queue worker decoded but has not recorded yet (Driver.cpp DeferredLabels): it
    // enters the table with no batch, and only a lookup made on the noting thread (a WAIT_REG_MEM
    // of the same queue) takes its value, since that queue's later work follows the label in queue
    // order whenever the group is recorded; other queues and the CPU see it once it is recorded.
    // The range is also kept per thread, so a CPU access of it by the same worker (the flush hook)
    // has the group recorded first through the function SetQueuedLabelRecorder installed. Takes
    // the table mutex only. The queued entries live apart from the recorded ones: a recorded
    // label of the same dword (an older store still pending on the GPU) keeps serving the other
    // queues' waits and the driver's pending-label checks until the queued one is recorded.
    // Debug aid: APS5_NO_SEPARATE_QUEUED_LABELS=1 lets a queued entry replace the recorded one.
    static void NoteQueuedLabel(std::uint64_t address, std::span<const std::byte> bytes, std::uint64_t stamp, std::uint32_t queue);
    // After the calling worker recorded (or dropped) its queued labels: its ranges are cleared and
    // the entries of its dwords still without a batch (stored by the CPU, or dropped) leave the table.
    static void ForgetQueuedLabels();
    static std::uint64_t ThreadClearAccesses();
    static bool QueuedLabelsPending();
    // The function the flush hook calls, on the accessing thread (which may hold the GPU mutex),
    // when an access overlaps one of that thread's queued labels; it records them. Set once.
    static void SetQueuedLabelRecorder(void (*recorder)());
    static void RefuseGpuSampleCounterForTest(bool refuse);
    static void FailNextSubmitsForTest(unsigned count);
    static void FailNextOpensForTest(unsigned count);
    static void FailNextCopyBackSubmitsForTest(unsigned count);
    static void ReleaseAbandonedOwnersForTest();
    static void FailNextDiscardRegistrationsForTest(unsigned count);
    static void FailNextSecondaryRetentionsForTest(unsigned count);
    // Whether the lock-free pending-write snapshot (open, in-flight and finishing batches) overlaps
    // the range: false means no recorded work writes it, so a wait on it has nothing to submit.
    static bool SnapshotWriteOverlaps(std::uint64_t address, std::size_t bytes);
    // The snapshot itself (the sorted, merged union of the pending ranges; null when none), for a
    // reader that tests many ranges against one loaded snapshot: one atomic shared_ptr load per
    // validation instead of one per run, and every test sees the same snapshot (design13 R1's p0).
    using WriteRanges = std::vector<std::pair<std::uint64_t, std::uint64_t>>;
    static std::shared_ptr<const WriteRanges> PendingWriteSnapshot();
    static bool SnapshotOverlaps(const WriteRanges* snapshot, std::uint64_t address, std::size_t bytes);
    // A label behind pending completions (CPU write-backs the label must not precede): stored to
    // guest memory by a completion action appended to the open batch, or to the newest in-flight
    // batch when none is open (no empty submission), so it runs after every earlier write-back in
    // submission order. The range is noted as a pending write of that batch so CPU reads through the
    // flush hook still sync, and the label enters the table like a GPU one.
    // `storedOnGpu`: the same bytes were also recorded into the open batch (a host import), so the
    // completion re-stores them only when a CPU write-back noted by NoteWrittenBack overlapped the
    // range since; the plain store of a label the GPU has no view of always runs. An unconditional
    // completion store would land on memory the game may have reused by then (a stale label value
    // over a fresh command buffer). Debug aid: APS5_LABEL_STORE_ALWAYS=1 stores unconditionally.
    void AfterCompletions(std::uint64_t address, std::span<const std::byte> bytes, std::size_t labelWidth, std::uint64_t stamp, std::uint32_t queue, bool storedOnGpu);
    bool AfterRecordedWork(std::function<void()> action);
    // A CPU store of GPU results into guest memory (GuestBufferMemory::WriteBack): recorded so a
    // completion label store can tell whether its bytes were overwritten. Under GuestMemory::
    // GpuMutex (every write-back runs inside finish() or a synchronous draw's wait): the first
    // write-back overlapping a completion label stored on the GPU is what makes that label's
    // completion store necessary, so it is counted into PendingCompletionLabels here rather than
    // at registration (APS5_COUNT_ALL_COMPLETION_LABELS=1 counts every one at registration, as
    // before). A write-back over any tracked label dword is counted on the [recorder] line (must
    // stay 0: it would mean a CPU store landed over a label recorded on the GPU).
    static void NoteWrittenBack(std::uint64_t address, std::size_t bytes);
    static void NoteWrittenBack(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs);
    static std::uint64_t WriteBacksOverLabels();

    // Lock-free readers for the queue workers' packet loops and WAIT_REG_MEM polls (values of the
    // active recorder; a torn-down recorder never publishes):
    // when the open batch received its first label (nullopt: none pending), so the label's
    // submission can be bounded (APS5_LABEL_FLUSH_US) without taking the mutex to look;
    static std::optional<std::chrono::steady_clock::time_point> PendingLabelSince();
    static std::optional<std::chrono::steady_clock::time_point> PendingUncoveredLabelSince();
    static bool UncoverPendingLabels();
    // bumped by every note of a pending write into the open batch, so a poller learns that the
    // producer may have recorded the label it waits for;
    static std::uint64_t WriteGeneration();
    // bumped right AFTER every store of the pending-write snapshot (the generation above moves
    // before the store), so a reader that loads it before and after a set of in-place reads knows
    // the snapshot it consulted in between was the one in force for all of them;
    static std::uint64_t PublishGeneration();
    // labels waiting in completion actions (the CPU must reap their batch for them to land);
    static std::uint64_t PendingCompletionLabels();
    static std::uint64_t PendingCompletionStores();
    // write-back completions (OnComplete) of unfinished batches: a reaper retires them when every
    // worker sleeps, as for the labels above;
    static std::uint64_t PendingWriteBackCompletions();
    static std::uint64_t ParkSleeps();
    static void NoteParkSleep();
    // dispatches and draws recorded since the last submit (the driver counts them: CountRecordedWork),
    // so a batch is submitted after a bounded amount of work (APS5_BATCH_CAP).
    static std::uint64_t RecordedWorkSinceSubmit();
    static void CountRecordedWork();
    static std::uint64_t OpenGuestWork();
    static bool HasOpenWork();
    static bool IdleProbeDue(std::uint64_t step);
    static void NoteIdleProbe();
    static void NoteEarlySubmit();
    bool NoteGuestWork(VkCommandBuffer commands);
    bool OpenGuestWorkForTest() const;

    // The recorder of the current device, for code that only has guest addresses (the flush hook)
    // and for helpers that must not recycle resources the recorded work still uses.
    static Recorder* Active();
    void NoteDeviceLost() const noexcept { deviceLost.store(true, std::memory_order_relaxed); }
    bool DeviceLost() const noexcept { return deviceLost.load(std::memory_order_relaxed); }
    static bool CanReadWithoutFlush(std::uint64_t address, std::size_t bytes);
    bool RenderPassOpen() const;
    std::uint64_t RenderPassGeneration() const { return passGeneration; }
    VkDevice Device() const { return context.device; }
    std::uint64_t Id() const { return id; }
    static bool Alive(std::uint64_t id);
    static bool FlushDrawIndices(Recorder* recorder, std::uint64_t address, std::size_t bytes, const std::function<bool()>& deviceCurrent = {});
    // Whether the calling thread runs inside a batch's completion action (finish()): a store made
    // there must not have a publish recorded for it (UnitShadow), see SyncThrough.
    static bool InCompletion();
    void Activate();
    // APS5_PROFILE_DRAW: syncs by source (0 device idle, 1 CPU access to pending writes, 2 CPU read
    // after a recorded store, 3 address-based dispatch, 4 other). Contract: the call announces the
    // source for the Sync/SyncThrough this thread makes NEXT, which consumes it (a sync without a
    // preceding CountSync counts as "other"); call it right before the sync and never without one,
    // or the announcement attributes an unrelated later wait. `site` names the call site for the
    // [recorder] "top sync sites" table (a return address, printed as a module offset like the
    // [guestmem] callers): a caller that syncs on behalf of others (VulkanDevice::WaitIdle) passes
    // its own return address, so the table names the driver site, not the wrapper; without it the
    // return address of the Sync/SyncThrough call itself is taken, so an unannounced sync still
    // names its real caller.
    static void CountSync(int source, const void* site = nullptr);
    // Names only the site for the sync or drain this thread makes next (its source stays as
    // announced, or as the drain counts it): for a wrapper (VulkanDevice::ReapRecorded) whose
    // FinishUpTo counts the drain itself, so a CountSync there would count it twice.
    static void AnnounceSyncSite(const void* site);
    // APS5_PROFILE_DRAW: the calling thread's fence and timeline waits so far, in milliseconds (0
    // when not profiling): a caller reads it around a span of its own work to learn how much of
    // that span waited for the GPU (a resource build's nested flush-hook waits, a draw's).
    static double ThreadWaitedMs();
    // The calling thread's flush-hook syncs (SyncThrough) that waited for a target batch whose
    // fence had not signaled when the wait began: a read whose bytes are compared around such a
    // sync observed the GPU's work; one that found the fence signaled already read the GPU's bytes
    // both times and observed nothing (Driver.cpp's dword evidence reads it before and after).
    static std::uint64_t ThreadHookWaits();
    static std::uint64_t HookWaits();
    // Cumulative counts for the [labels] line (APS5_PROFILE_DRAW): stores recorded (RecordStore),
    // the runs they formed (one barrier pair each), stores joined to a pending contiguous one,
    // stores that replaced pending bytes, WAW barriers inside runs, joins refused because the
    // joined store would overlap one the run already recorded, queued labels noted (of which
    // over a recorded entry of the same dword), lookups a queued label satisfied on its own
    // queue, flush-hook accesses that had queued labels recorded first, and hook accesses made
    // by a completion action whose queued-label record was skipped.
    struct StoreStatistics {
        std::uint64_t stores, runs, joined, replaced, wawBarriers, joinsRefused, queuedNoted, queuedOverRecorded, queuedHits, queuedHookRecords, queuedHookInCompletion;
        // DCC key stores queued, the runs that recorded them (at Submit, or before a writer of a
        // queued range), and the queued stores a duplicate range joined.
        std::uint64_t keyStores, keyStoreRuns, keyStoreRunsForWriter, keyStoresJoined, keyStoresGuarded, keyBlocksLeftToCpu;
        // Store runs recorded at Submit, and in place before a later writer or reader of a queued
        // store's bytes (FlushStores).
        std::uint64_t runsAtSubmit, runsForced;
    };
    static StoreStatistics StoreCounts();
    // APS5_PROFILE_GPU=1: GPU time of recorded work by key (a guest program address), from timestamp
    // queries around each timed range; the totals per key are reported every 10 s. Begin returns the
    // range index to pass to End, or NoTiming when timing is off or the batch's queries are used up.
    static constexpr std::uint32_t NoTiming = 0xffffffffu;
    static std::uint64_t TimestampTicks(std::uint64_t begin, std::uint64_t end);
    struct GpuTimingTotals {
        std::uint64_t copies = 0;
        double copyMs = 0;
        double classMs = 0;
        double coveredMs = 0;
        double batchMs = 0;
    };
    static GpuTimingTotals GpuTimingTotalsForTest();
    static constexpr std::uint64_t DrawTimingFlag = std::uint64_t{1} << 63u;
    static constexpr std::uint64_t DrawStageTimingFlag = std::uint64_t{1} << 62u;
    static constexpr std::uint64_t DrawTimingKey(std::uint64_t variantId) { return variantId | DrawTimingFlag; }
    static bool DrawStageTimingEnabled();
    static std::uint64_t DrawStageTimingKey(std::span<const std::pair<std::uint32_t, std::uint64_t>> stages);
    static std::string TimingKeyLabel(std::uint64_t key);
    static bool GpuTimingEnabled();
    static bool BatchStampsEnabled();
    static std::uint64_t ClassTimingPeriod();
    static bool ClassTimingSampled();
    static std::uint64_t TimedPresents();
    static std::pair<std::uint64_t, std::uint64_t> PresentBatchMark();
    std::uint32_t BeginGpuTiming(std::uint64_t key);
    std::uint32_t BeginInPassGpuTiming(std::uint64_t key);
    // `bytes`: what the range moved (a fill's, a copy's), summed per key on the [gputime] line.
    void EndGpuTiming(std::uint32_t index, std::uint64_t bytes = 0);
    // The key of the whole-batch range (first to last command; reported as "batch" on the [gputime]
    // line, apart from the per-program totals).
    static constexpr std::uint64_t BatchTimingKey = 0x3;
    // The driver's own command classes: their [gputime] ranges take the reserved keys 0x10 + class
    // (printed by name, with counts and bytes, per 10 s and per present) and their barriers are
    // counted on the [barriers] line (CountBarriers, printed every 10 s under APS5_PROFILE_DRAW
    // or APS5_PROFILE_GPU). A class range covers the command with its own barriers (a dispatch's
    // barriers are classes of their own, its program range stays keyed by the program), so the
    // union of every range of a batch and the batch span differ by what no class times ('untimed').
    enum class CommandClass : std::uint8_t { DispatchLeading = 0, DispatchTrailing, IndirectArguments, LabelRun, Fill, FillClear, Copy, StagingIn, StagingOut, Draw, StorageUpload, StorageWriteBack, DccClear, DccKeyStore, PresentBlit, ShadowPublish, TemplateDataRefresh, InputMirror, MirrorPublish, Count };
    static constexpr std::uint64_t ClassKey(CommandClass which) { return 0x10 + static_cast<std::uint64_t>(which); }
    std::uint32_t BeginGpuTiming(CommandClass which) { return BeginGpuTiming(ClassKey(which)); }
    static void CountBarriers(CommandClass which, std::uint32_t count = 1);
    // A leading barrier a command left out because the previous trailing barrier covered its
    // accesses (see Commands), on the [barriers] line as 'merged'. Debug aid: APS5_FULL_BARRIERS=1
    // (or APS5_NO_BARRIER_ELISION=1) records every leading barrier, as before.
    static bool MergeBarriers();
    static void CountMerged(CommandClass which);
    static bool BarrierBatch();
    static bool ElideCovered(CommandClass which, const BarrierMask& wanted, VkAccessFlags covered, VkPipelineStageFlags coveredStages = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    // Hazard tracker, counting mode (APS5_BARRIER_VALIDATE=1): every command tells the tracker
    // what it reads and writes (guest ranges through host imports, images) with its stage before
    // it is recorded; the tracker simulates barriers emitted only on a hazard against the accesses
    // since its last simulated barrier (RAW, WAW, WAR, an image written; a command whose ranges are
    // unknown, an address-based build or a BDA draw, is a hazard by itself) and counts, per class,
    // the leading barriers a hazard-driven recorder would have emitted and skipped, on the
    // [barriers] line; the real barriers are recorded as before. APS5_TRACE_BARRIERS=<n> prints
    // the first n skipped decisions with their ranges. Costs nothing when off.
    struct Access {
        std::span<const std::pair<std::uint64_t, std::uint64_t>> reads;
        std::span<const std::pair<std::uint64_t, std::uint64_t>> writes;
        // (image, written)
        std::span<const std::pair<VkImage, bool>> images;
        VkPipelineStageFlags stages;
        bool conservative = false;
        std::span<const ResidentOwed::Key> own = {};
    };
    static bool BarrierValidate();
    void NoteAccess(CommandClass which, const Access& access);
    // A range timed outside the recorder's batches (the presenter's blit, stamped into its own
    // pool and read after its fence): enters the class totals like a recorded one.
    static void AddGpuTiming(CommandClass which, double nanoseconds, std::uint64_t bytes);
    // Presentations, so the [gputime] class totals can be given per present.
    static void CountPresent();
    // Presentations so far (never reset): a frame clock for policies that count per frame, such as
    // StorageTexture's write-back hysteresis.
    static std::uint64_t Presents();
    static std::uint64_t SubmittedBatches();
    static std::uint64_t BatchesSincePresent();
    static void NoteFrameGpuBusy(double milliseconds);
    static std::pair<std::uint64_t, double> FrameGpuBusy();
    static void RequestBatchStamps();
    static std::pair<std::uint64_t, std::uint64_t> StampedBatches();

    // What the presenter learns about finished batches (Driver::Present's [present] line and the
    // frame record): finish() writes an entry per submitted batch into a ring of the last 128,
    // under GuestMemory::GpuMutex and the ring's own mutex; the readers below take only the ring
    // mutex, so the presenter reads them WITHOUT the GpuMutex. gpuStartNs/gpuEndNs are the
    // whole-batch stamps (0 unless BatchStampsEnabled); `reads` and `readGeneration` (the
    // write-watch generation collected over the noted in-place reads at submit) are filled with
    // APS5_FLIP_READ_CHECK=1 only.
    struct Completed {
        std::uint64_t serial = 0;
        double gpuStartNs = 0;
        double gpuEndNs = 0;
        std::chrono::steady_clock::time_point submittedAt{};
        std::chrono::steady_clock::time_point fenceSeenAt{};
        std::uint64_t readGeneration = 0;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> reads;
    };
    // The entries with serial in (afterSerial, throughSerial], oldest first; `missing` counts the
    // serials of that range not in the ring (not finished yet, or overwritten by newer batches).
    // An entry is overwritten once the batch CompletedRingSize serials later finishes.
    static constexpr std::size_t CompletedRingSize = 4096;
    std::vector<Completed> CompletedBatches(std::uint64_t afterSerial, std::uint64_t throughSerial, std::size_t& missing) const;
    // The newest submitted serial and its vkQueueSubmit time (ring mutex only).
    std::uint64_t NewestSubmitted(std::chrono::steady_clock::time_point* submittedAt = nullptr) const;
    // In-flight batches whose fence has not signaled (one status query each); under the mutex.
    std::size_t UnsignaledBatches() const;
    static bool FlipReadCheck();

    friend struct RecorderTestAccess;

private:
    struct Batch;
    struct WideLabel {
        std::uint64_t end;
        std::vector<std::byte> bytes;
        std::uint64_t sequence;
        bool overwritten = false;
        const Batch* batch = nullptr;
        std::uint32_t queue = 0;
        std::uint64_t stamp = 0;
    };
    struct SampleSegment {
        std::shared_ptr<void> pool;
        VkQueryPool handle;
        std::uint32_t slot = 0;
        std::uint64_t batch = 0;
        VkBuffer counted = VK_NULL_HANDLE;
    };
    static_assert(std::is_nothrow_move_constructible_v<SampleSegment> && std::is_nothrow_move_assignable_v<SampleSegment>);
    struct Stranded {
        std::vector<std::shared_ptr<void>> kept;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> writes;
    };
    struct Batch {
        ~Batch() {
            while (parked != nullptr) {
                auto current = std::move(parked);
                parked = std::move(current->parked);
            }
        }
        std::uint64_t sampleBatch = 0;
        std::vector<SampleSegment> foldedSamples;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        QueueSubmitter* submitter = nullptr;
        std::uint64_t submitPosition = 0;
        VkResult submitResult = VK_SUCCESS;
        CommandState graphicsState;
        VkFence fence = VK_NULL_HANDLE;
        bool fenceUnconfirmed = false;
        std::vector<std::shared_ptr<void>> kept;
        std::vector<std::shared_ptr<void>> keptPastFence;
        std::size_t keptBytes = 0;
        std::unique_ptr<Batch> parked;
        std::size_t parkedBytes = 0;
        std::unordered_map<const void*, std::size_t> keptOwners;
        Batch* nextFinishing = nullptr;
        std::array<std::shared_ptr<DeviceBuffer>, static_cast<std::size_t>(UploadScratch::Count)> uploadScratch;
        std::shared_ptr<Buffer> dispatchArguments;
        VkDeviceSize dispatchArgumentsUsed = 0;
        std::vector<std::function<void()>> completions;
        std::vector<Validation> validations;
        std::uint32_t validationCount = 0;
        std::vector<std::function<void()>> discards;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> writes;
        std::vector<std::uint64_t> writeNotes;
        std::vector<std::uint64_t> stampedNotes;
        std::vector<std::int16_t> writeValues;
        std::vector<std::int64_t> writeWords;
        std::vector<WriteSource> writeSources;
        // In-place reads (see NotePendingRead), dying with the batch: a finished batch's reads are done.
        struct Read {
            std::uint64_t begin;
            std::uint64_t end;
            ReadKind kind;
        };
        std::vector<Read> reads;
        bool gpuCopyWithUnknownAliases = false;
        std::uint64_t gpuCopyAliasSerial = 0;
        struct ReadListNote {
            std::shared_ptr<const ReadList> ranges;
            std::size_t position;
            ReadKind kind;
        };
        std::vector<ReadListNote> readLists;
        // Submission number (1-based): identifies a batch after its allocation may have been reused.
        std::uint64_t serial = 0;
        std::uint64_t predictedSerial = 0;
        AgcDriver::FaultToken firstToken = 0;
        AgcDriver::FaultToken lastToken = 0;
        std::shared_ptr<Buffer> indirectFault;
        std::vector<IndirectSite> indirectSites;
        std::uint64_t traceId = 0;
        bool submitted = false;
        VkCommandBuffer transferCommands = VK_NULL_HANDLE;
        VkPipelineStageFlags transferReaders = 0;
        std::uint64_t transferSignal = 0;
        VkCommandBuffer copyBackCommands = VK_NULL_HANDLE;
        std::uint64_t copyBackSignal = 0;
        std::uint64_t copyBackWait = 0;
        std::list<Stranded> strandSlot;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> copyBackRanges;
        std::vector<const void*> copyBackSources;
        bool guestWork = false;
        std::atomic<bool> submitStarted{false};
        // The GpuMutex queue tag of the thread that opened the batch, and when it was submitted
        // (the [syncwait] line reports what a wait's target and the batches ahead of it were).
        std::uint32_t queue = 0xffffffffu;
        std::chrono::steady_clock::time_point submittedAt{};
        VkQueryPool queries = VK_NULL_HANDLE;
        std::vector<VkQueryPool> morePools;
        VkQueryPool samples = VK_NULL_HANDLE;
        std::shared_ptr<void> samplePool;
        std::vector<VkQueryPool> endedSamples;
        bool sampleActive = false;
        bool samplesDrawn = false;
        VkQueryPool segments = VK_NULL_HANDLE;
        std::shared_ptr<void> segmentPool;
        std::uint32_t segmentNext = 0;
        std::uint32_t segmentSlot = 0;
        bool segmentActive = false;
        bool shaderSamples = false;
        bool countingStarted = false;
        std::uint32_t queuedDumps = 0;
        std::vector<std::uint64_t> timedKeys;
        std::vector<std::uint64_t> timedBytes;
        // The whole-batch timed range (BatchTimingKey) and its stamps once read (see Completed).
        std::uint32_t batchTiming = NoTiming;
        bool classTimed = false;
        double gpuStartNs = 0;
        double gpuEndNs = 0;
        std::uint64_t readGeneration = 0;
        // Dword addresses this batch noted in the label table (removed when it finishes).
        std::vector<std::uint64_t> labelDwords;
        std::vector<std::multimap<std::uint64_t, WideLabel>::iterator> wideLabels;
        // Labels stored by this batch's completion actions (see AfterCompletions); subtracted from
        // the lock-free pending count when the batch finishes, whether or not its completions ran.
        std::uint32_t completionLabelCount = 0;
        std::uint32_t completionStoreCount = 0;
        // Write-back completions (OnComplete), likewise.
        std::uint32_t writeBackCompletionCount = 0;
        std::shared_ptr<std::atomic<bool>> cpuWork;
        // The ranges of the completion labels also stored on the GPU, and whether each entered the
        // pending count (NoteWrittenBack counts one the first time a write-back overlaps it).
        struct CompletionLabel {
            std::uint64_t begin;
            std::uint64_t end;
            bool counted;
        };
        std::vector<CompletionLabel> completionLabelRanges;
        // The store run in progress (RecordStore): whether its leading barrier was recorded and
        // the trailing one is still owed, the store not yet recorded (joined by contiguous ones),
        // and the [buffer, offset, end) of the stores already recorded (the WAW check).
        struct StoreRun {
            bool open = false;
            VkBuffer buffer = VK_NULL_HANDLE;
            VkDeviceSize offset = 0;
            std::vector<std::byte> bytes;
            std::vector<std::tuple<VkBuffer, VkDeviceSize, VkDeviceSize>> recorded;
            // The run's [gputime] range (leading barrier to trailing barrier) and its stored bytes.
            std::uint32_t timing = NoTiming;
            std::uint64_t storedBytes = 0;
            // The stores queued for the batch's run (per-batch runs; see RecordStore), in order.
            struct Queued {
                VkBuffer buffer;
                VkDeviceSize offset;
                std::vector<std::byte> bytes;
                std::uint64_t address;
                VkDeviceAddress dumpTarget = 0;
                std::uint32_t dumpSegments = 0;
                std::uint32_t dumpBlocks = 0;
                std::uint64_t End() const;
            };
            std::vector<Queued> queued;
        } run;
        // See Commands(): the accesses the last recorded command's trailing barrier covers.
        VkAccessFlags coveredAccess = 0;
        VkPipelineStageFlags coveredStages = 0;
        std::uint32_t deferredDispatchQueue = 0;
        std::vector<const void*> deferredRun;
        DispatchRunAccess runAccess;
        std::vector<std::function<void(Recorder&)>> afterRun;
        // The hazard tracker's accesses since its last simulated barrier (see NoteAccess).
        struct Tracker {
            struct Range {
                std::uint64_t begin;
                std::uint64_t end;
                VkPipelineStageFlags stages;
            };
            std::vector<Range> reads;
            std::vector<Range> writes;
            struct Image {
                VkImage image;
                bool written;
                VkPipelineStageFlags stages;
            };
            std::vector<Image> images;
        } tracker;
        struct RenderPass {
            bool open = false;
            bool fenced = false;
            bool secondaryContents = false;
            std::uint64_t key = 0;
            std::uint32_t timing = NoTiming;
            std::function<void(CommandState&)> afterPass;
            std::vector<std::function<void(Recorder&)>> afterEnd;
            std::size_t deferredPastPass = 0;
            PassBreak closedBy = PassBreak::NewBatch;
        } renderPass;
        PassHazards passHazards;
        // A pass ended in this batch: Submit records the host-read barrier its draws left out.
        enum class GraphicsWrites {
            Unchanged,
            Pending,
            Cleared
        };
        GraphicsWrites graphicsWrites = GraphicsWrites::Unchanged;
        bool hostReadOwed = false;
        // Queued DCC key stores (see QueueKeyStore).
        struct KeyStore {
            VkBuffer buffer;
            VkDeviceSize first;
            VkDeviceSize last;
            std::shared_ptr<void> seed;
            std::uint64_t begin;
            std::uint64_t end;
            std::shared_ptr<Buffer> snapshot;
            VkDeviceAddress target = 0;
            std::uint64_t cpuGeneration = 0;
        };
        std::vector<KeyStore> keyStores;
        std::vector<std::uint64_t> drawTraceTokens;
        std::unordered_set<std::uint64_t> drawTraceTokenSet;
    };
    struct LabelEntry {
        std::uint32_t value;
        std::uint32_t queue;
        std::uint64_t stamp;
        // Null for a queued label (NoteQueuedLabel): not recorded yet, so no batch removes it.
        const Batch* batch;
        // Write-tracker generation at the close of the entry's record group (CloseLabelGroup);
        // 0 while the group is open. A recorded non-label GPU write over the dword noted after the
        // entry sets `overwritten`: memory will not end with `value`. Both serve the late rule only.
        std::uint64_t generation = 0;
        bool overwritten = false;
        // The value lands in memory only when the batch's completion actions run (LabelRefusal::BehindCompletion).
        bool behindCompletion = false;
        bool overPending = false;
    };
    void readGpuTiming(Batch& batch);
    VkQueryPool timingPool();
    static VkQueryPool timingQueries(const Batch& batch, std::size_t index);
    void beginSamples(Batch& batch);
    void readSamples(Batch& batch);
    bool gpuSampleCounter();
    void endSamples(Batch& batch);
    void foldSamples(Batch& batch, VkDeviceAddress target, std::uint32_t blocks = 0xffffu);
    bool segmentMode() const;
    bool segmentSlotReady(const Batch& batch) const;
    void takeSegmentPool(Batch& batch);
    void beginSegment(Batch& batch);
    void endSegment(Batch& batch);
    void copySegments(VkCommandBuffer commands, std::uint32_t count);
    void retireSegments(std::uint32_t count);
    void recordQueuedDumps(VkCommandBuffer commands, std::span<const Batch::StoreRun::Queued> writes);
    void dispatchDumps(VkCommandBuffer commands, std::uint32_t firstDump, std::uint32_t dumps, std::uint32_t firstSegment, std::uint32_t lastSegment);
    void foldSegments();
    void foldQueuedDumps(VkCommandBuffer commands, std::span<const Batch::StoreRun::Queued> writes, std::size_t first, std::size_t end, std::uint32_t& dumpIndex, std::uint32_t& consumed);
    void reserveSampleRestore(const Batch& batch);
    void startCounting();
    void settleShaderSamples();
    void copySegment(VkCommandBuffer commands, const SampleSegment& segment, std::uint32_t index, std::uint32_t run = 1);
    std::uint64_t segmentSamples(const SampleSegment& segment);
    void traceShaderSamples(std::uint64_t dump, VkDeviceAddress target, std::uint64_t address, std::uint32_t blocks, std::size_t first);
    std::vector<SampleSegment> pendingSamples;
    std::uint64_t sampleBatches = 0;
    bool countingSamples = false;
    bool sampledDrawsHeld = false;
    bool shaderSamplesDirty = false;
    std::shared_ptr<Buffer> shaderSlots;
    std::uint32_t shaderSlotNext = 0;
    std::uint64_t sampleDumps = 0;
    std::vector<std::uint64_t> shaderCountedPrograms;
    int meshArgumentState = 0;
    VkPipelineLayout meshArgumentLayout = VK_NULL_HANDLE;
    VkPipeline meshArgumentPipeline = VK_NULL_HANDLE;
    bool addressedChangedCopyReady();
    bool boundChangedCopyReady();
    int changedCopyState = 0;
    std::shared_ptr<Buffer> onesBuffer;
    VkPipelineLayout changedCopyLayout = VK_NULL_HANDLE;
    VkPipeline changedCopyPipeline = VK_NULL_HANDLE;
    int boundChangedCopyState = 0;
    VkDescriptorSetLayout boundChangedCopySetLayout = VK_NULL_HANDLE;
    VkPipelineLayout boundChangedCopyLayout = VK_NULL_HANDLE;
    VkPipeline boundChangedCopyPipeline = VK_NULL_HANDLE;
    PFN_vkCmdPushDescriptorSetKHR cmdPushChangedCopySet = nullptr;
    int sampleCounterState = 0;
    std::unique_ptr<Buffer> sampleCounter;
    VkPipelineLayout sampleLayout = VK_NULL_HANDLE;
    VkPipeline samplePipeline = VK_NULL_HANDLE;
    std::shared_ptr<void> samplePools;
    VkPipelineLayout dumpLayout = VK_NULL_HANDLE;
    VkPipeline dumpPipeline = VK_NULL_HANDLE;
    std::shared_ptr<void> segmentPools;
    int dispatchArgumentState = 0;
    VkPipelineLayout dispatchArgumentLayout = VK_NULL_HANDLE;
    VkPipeline dispatchArgumentPipeline = VK_NULL_HANDLE;
    VkPipelineLayout storePageGatherLayout = VK_NULL_HANDLE;
    VkPipeline storePageGatherPipeline = VK_NULL_HANDLE;
    AgcDriver::Mutex storePagePoolsMutex;
    std::vector<std::unique_ptr<Buffer>> storePagePools;
    // BeginGpuTiming on the open batch without Commands() (RecordStore times its own run, which
    // Commands() would close).
    std::uint32_t beginTiming(std::uint64_t key, bool insidePass = false);
    // Vulkan entry points resolved once (constructor): the loader's vkGetDeviceProcAddr is a name
    // lookup per call, paid by every reap, store and submit otherwise. APS5_NO_PROC_TABLE=1 leaves
    // them null and resolves per call as before; vkWaitSemaphoresKHR stays a lazy lookup (timeline
    // semaphores are optional).
    PFN_vkGetFenceStatus getFenceStatus = nullptr;
    PFN_vkGetSemaphoreCounterValueKHR getSemaphoreCounterValue = nullptr;
    PFN_vkResetFences resetFences = nullptr;
    PFN_vkWaitForFences waitForFences = nullptr;
    PFN_vkCmdUpdateBuffer cmdUpdateBuffer = nullptr;
    PFN_vkBeginCommandBuffer beginCommandBuffer = nullptr;
    PFN_vkEndCommandBuffer endCommandBuffer = nullptr;
    PFN_vkQueueSubmit queueSubmit = nullptr;
    PFN_vkCmdPipelineBarrier cmdPipelineBarrier = nullptr;
    PFN_vkCmdBeginQuery cmdBeginQuery = nullptr;
    PFN_vkCmdEndQuery cmdEndQuery = nullptr;
    PFN_vkCmdResetQueryPool cmdResetQueryPool = nullptr;
    PFN_vkCmdCopyQueryPoolResults cmdCopyQueryPoolResults = nullptr;
    PFN_vkCmdPushConstants cmdPushConstants = nullptr;
    PFN_vkCmdDispatch cmdDispatch = nullptr;
    template<typename TFunction>
    TFunction function(TFunction resolved, FunctionName name) const {
        return resolved != nullptr ? resolved : context.Function<TFunction>(name);
    }
    VkResult fenceStatus(VkFence fence) const { return noteLoss(function(getFenceStatus, "vkGetFenceStatus")(context.device, fence)); }
    VkResult noteLoss(VkResult result) const {
        if (result == VK_ERROR_DEVICE_LOST) deviceLost.store(true, std::memory_order_relaxed);
        return result;
    }
    bool gpuDone(const Batch& batch) const;
    VkFence takeFence();
    std::uint64_t readTimeline() const;
    void recordBarrier(VkCommandBuffer commands, VkPipelineStageFlags sourceStage, VkPipelineStageFlags destinationStage, VkAccessFlags sourceAccess, VkAccessFlags destinationAccess) const;
    // Opens a batch when none is open, without closing a store run (Commands() does both).
    void ensureOpen();
    void flushDeferredDispatch();
    bool joinsRun(std::uint32_t queueKey, std::span<const void* const> owners, std::span<const RunAccess> accesses) const;
    void dropStaleHoldKept();
    // Records the run's pending store (vkCmdUpdateBuffer), if any.
    void flushPendingStore();
    // Records the pending store and the run's trailing barrier; the next store starts a new run.
    // Per-batch runs: records the queued stores with their barriers (`atSubmit`: the batch-end
    // form, toward the host only); returns whether the batch's host-read barrier was included.
    bool closeStoreRun(bool atSubmit = false);
    void noteQueuedStore(std::uint64_t address, std::uint64_t end);
    // Ends the render pass a draw left open (vkCmdEndRenderPass, the pass's trailing barrier).
    void endOpenRenderPass(PassBreak by, bool barrier = true);
    // Records the queued key stores as one run (`forWriter`: before a command writing, reading or
    // labelling over one, not at Submit).
    void recordKeyStores(bool forWriter);

    // The unlocked wait of SyncThrough(waitUnlocked): the target batch (submitting the open one when
    // it is the target), the timeline wait with the mutex released, then the completions up to it.
    // Returns false when the locked path must run instead (no timeline, nested acquisition, off).
    bool syncThroughUnlocked(std::uint64_t address, std::uint64_t end, int source, const void* site);
    // `source` is the CountSync source the wait is attributed to.
    VkResult awaitBatch(Batch& batch, int source, const char*& failedWait);
    VkResult idleDevice() const;
    void idleAfterLostSubmit() const;
    VkResult awaitSubmit(const Batch& batch) const;
    VkResult awaitFenceAfterIdle(Batch& batch);
    void finish(bool wait, int source, bool releaseNow = false, bool publishActions = true);
    void DrainValidationFailure();
    void latchIndirectFault(const Batch& batch);
    void discard(std::unique_ptr<Batch> batch) noexcept;
    static void runDiscards(Batch& batch) noexcept;
    static void skipCompletions(Batch& batch, bool skipped) noexcept;
    void park(std::unique_ptr<Batch> batch) noexcept;
    void removeLabels(Batch& batch);
    void release(Batch& batch) noexcept;
    static bool overlaps(const Batch& batch, std::uint64_t address, std::uint64_t end);
    static std::optional<ReadKind> readOverlap(const Batch& batch, std::uint64_t address, std::uint64_t end, std::optional<ReadKind> only = std::nullopt);
    static std::vector<std::pair<std::uint64_t, std::uint64_t>> notedReads(const Batch& batch);
    bool signaled(const Batch& batch) const;
    // Rebuilds the lock-free snapshot of pending writes from open, inFlight and finishing.
    void publishPendingWrites(std::span<const std::pair<std::uint64_t, std::uint64_t>> additions = {}) const;
    void publishSettleState() const;
    void publishSubmitted(const Batch& batch) const;
    void noteOpenWrite(std::uint64_t address, std::uint64_t end) const;
    void noteOpenWrites(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) const;
    static void markCpuWork(Batch& batch);
    // Appends one range to the open batch; returns whether the snapshot must be rebuilt for it.
    // `ownLabel`: the range is a label's own store (NoteLabel, AfterCompletions), which does not
    // overwrite the table entries it covers; any other range flags them (table mutex, briefly).
    bool noteWrite(std::uint64_t address, std::size_t bytes, bool ownLabel = false, int value = -1, std::int64_t word = -1, bool openNote = true);
    void notePendingRanges(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges, int value);
    std::uint64_t newestNote(std::uint64_t address, std::size_t bytes, bool reach) const;
    // Appends one range to `batch` (open or in flight) and publishes the snapshot if needed.
    void noteWriteOn(Batch& batch, std::uint64_t address, std::size_t bytes, bool ownLabel = false);
    void noteLabelOn(Batch& batch, std::uint64_t address, std::span<const std::byte> bytes, std::uint64_t stamp, std::uint32_t queue, bool behindCompletion = false);
    // Flags the recorded entries of `batch` over [begin, end) as stored by a completion action.
    void markBehindCompletion(const Batch& batch, std::uint64_t begin, std::uint64_t end);
    // Flags the recorded entries of the dwords overlapping [address, end) as overwritten.
    void markOverwritten(std::uint64_t address, std::uint64_t end);
    // Whether a write-back noted after `sequence` overlapped [begin, end); true when the ring no
    // longer reaches back to `sequence` (conservative: the store runs as before).
    bool writtenBackSince(std::uint64_t sequence, std::uint64_t begin, std::uint64_t end);
    AgcDriver::Mutex writtenBackMutex;
    std::deque<std::array<std::uint64_t, 3>> writtenBack;
    std::uint64_t writtenBackSequence = 0;
    // PendingLabel without the table mutex (the caller holds it, or the GPU mutex).
    std::optional<LabelHit> lookupLabel(std::uint64_t address, std::size_t bytes, std::uint64_t afterStamp, LabelRefusal* refusal) const;
    bool storedBytesLocked(std::uint64_t address, std::span<std::byte> bytes) const;
    OwnLabel unlandedOwnLabel(std::uint64_t address, std::size_t bytes, std::uint32_t queue) const;
    std::optional<LabelEntry> wideLabelDword(std::uint64_t dword) const;
    static LabelEntry wideLabelEntry(const std::pair<const std::uint64_t, WideLabel>& label, std::uint64_t dword);
    std::vector<std::uint32_t> valuesSinceOwn(std::uint64_t dword, std::uint32_t queue) const;
    void coverLabel(const std::pair<const std::uint64_t, LabelEntry>& label);
    // Whether the in-flight batch with that serial has not signaled its fence (false when it is
    // not in flight any more): what makes a wait for it a real GPU wait (ThreadHookWaits).
    bool unsignaled(std::uint64_t serial) const;

    Context context;
    VkSemaphore timeline = VK_NULL_HANDLE;
    VkSemaphore transferTimeline = VK_NULL_HANDLE;
    VkCommandPool transferPool = VK_NULL_HANDLE;
    std::uint64_t transferValue = 0;
    VkSemaphore transferHold = VK_NULL_HANDLE;
    std::uint64_t transferHoldValue = 0;
    struct CopyBackInFlight {
        std::uint64_t signal = 0;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
        std::vector<const void*> sources;
    };
    std::vector<CopyBackInFlight> copyBacksInFlight;
    std::uint64_t copyBackNewest = 0;
    mutable std::uint64_t transferReached = 0;
    void submitTransfer(Batch& batch);
    void releaseTransfer(Batch& batch) noexcept;
    VkCommandBuffer beginTransferCommands();
    std::uint64_t readTransfer() const;
    bool copyBackReached(const Batch& batch) const;
    std::uint64_t copyBackHazard(const Batch& batch);
    void submitCopyBack(Batch& batch);
    VkResult waitTransfer(std::uint64_t value, const char* what) const noexcept;
    VkResult waitCopyBack(const Batch& batch) const noexcept;
    bool transferIdle(VkResult waited) const noexcept;
    bool fenceless = false;
    mutable std::uint64_t reachedSerial = 0;
    mutable std::atomic<bool> deviceLost{false};
    bool tearingDown = false;
    VkSemaphore submitHold = VK_NULL_HANDLE;
    std::uint64_t submitHoldValue = 0;
    std::uint64_t heldSerial = 0;
    struct ProgressWatcher;
    std::unique_ptr<ProgressWatcher> progressWatcher;
    // Identity for a thread that released the mutex around a wait (syncThroughUnlocked): the
    // recorder may have been torn down meanwhile, so it is looked up by this id, not by pointer.
    std::uint64_t id = 0;
    mutable StalledBatches faultBatchProgress;
    // Every access holds the table mutex (Recorder.cpp): the recorded entries are mutated under
    // GuestMemory::GpuMutex as well, the queued ones (NoteQueuedLabel) under the table mutex alone.
    // Ordered, so a range (a noted write, PendingLabelIn) finds its dwords by lower_bound.
    std::map<std::uint64_t, LabelEntry> labels;
    // The queued entries (batch always null), by dword; a lookup on the noting queue's thread
    // prefers them (its newest store in program order), every other lookup sees `labels` alone.
    std::map<std::uint64_t, LabelEntry> queuedLabels;
    std::multimap<std::uint64_t, LabelEntry> coveredLabels;
    std::multimap<std::uint64_t, WideLabel> wideLabels;
    std::uint64_t wideLabelBytes = 0;
    std::uint64_t wideLabelSequence = 0;
    std::atomic<std::size_t> recordedWideLabels{0};
    bool wideLabelInLocked(std::uint64_t address, std::size_t bytes) const;
    bool pendingLabelInLocked(std::uint64_t address, std::size_t bytes) const;
    // labels.size(), readable without the table mutex: a noted write skips the mutex while the
    // table is empty (most of the time between label groups).
    std::atomic<std::size_t> recordedLabels{0};
    std::unique_ptr<Batch> open;
    std::atomic<std::uint64_t> queuedStoreBegin{std::numeric_limits<std::uint64_t>::max()};
    std::atomic<std::uint64_t> queuedStoreEnd{0};
    struct RetentionSlot {
        const void* object = nullptr;
        std::uint64_t epoch = 0;
        std::size_t index = 0;
    };
    std::vector<RetentionSlot> retention;
    std::size_t retentionCount = 0;
    std::uint64_t retentionEpoch = 0;
    void prepareRetention(std::size_t additional = 1);
    void retainSecondary(std::shared_ptr<void> release);
    static std::size_t retentionHash(const void* object) {
        return static_cast<std::size_t>((reinterpret_cast<std::uintptr_t>(object) >> 4u) * 0x9e3779b97f4a7c15ull >> 32u);
    }
    std::uint64_t passGeneration = 0;
    bool graphicsWritesPending = false;
    std::vector<std::shared_ptr<void>> holdKept;
    std::list<Stranded> stranded;
    void strand(Batch& batch);
    std::uint64_t holdKeptSerial = 0;
    std::deque<std::unique_ptr<Batch>> inFlight;
    std::exception_ptr validationFailure;
    bool storageReclaimRequested = false;
    // Batches popped from inFlight whose completions have not run yet: their writes stay in the
    // snapshot (a rebuild from inside a completion must not drop them) until finish returns.
    Batch* finishing = nullptr;
    mutable std::shared_ptr<const WriteRanges> published;
    std::uint64_t submissions = 0;
    std::size_t inFlightKeptBytes = 0;
    std::uint64_t writeNoteCount = 0;
    std::shared_ptr<Buffer> drawUpload;
    std::shared_ptr<Buffer> captureItems;
    std::size_t captureItemBytes = 0;
    VkDeviceSize drawUploadUsed = 0;
    std::vector<VkFence> spare;
    std::vector<VkQueryPool> sparePools;
    std::uint64_t timingPoolsCreated = 0;
    mutable AgcDriver::Mutex completedMutex;
    std::vector<Completed> completed = std::vector<Completed>(CompletedRingSize);
    std::uint64_t newestSubmitted = 0;
    std::chrono::steady_clock::time_point newestSubmittedAt{};
    using DrawSnapshotKey = std::tuple<std::uint64_t, SnapshotUse, std::size_t>;
    struct DrawSnapshot {
        std::uint64_t generation;
        std::uint64_t forgetSerial;
        std::list<DrawSnapshotKey>::iterator recent;
        std::shared_ptr<Buffer> buffer;
        std::uint32_t derived;
        std::size_t from;
        std::uint32_t lowest;
        std::shared_ptr<Buffer> mirror;
        OwnedDrawInputProof owned;
    };
    struct DrawSnapshotPool {
        std::list<DrawSnapshotKey> recency;
        std::size_t bytes = 0;
    };
    std::map<DrawSnapshotKey, DrawSnapshot> drawSnapshots;
    struct UnwrittenSnapshot {
        std::size_t bytes;
        std::shared_ptr<Buffer> buffer;
        VkDeviceSize offset = 0;
    };
    std::unordered_map<std::uint64_t, UnwrittenSnapshot> unwrittenSnapshots;
    std::array<std::uint64_t, 3> unwrittenStamp{};
    std::size_t unwrittenBytes = 0;
    void retireUnwrittenSnapshots(const std::array<std::uint64_t, 3>& stamp);
    std::array<DrawSnapshotPool, 2> drawSnapshotPools;
    std::size_t ownedDrawInputs = 0;
    void eraseDrawSnapshot(std::map<DrawSnapshotKey, DrawSnapshot>::iterator entry, MirrorDrop reason);
    std::size_t drawInputMirrorBytes = 0;
    std::chrono::steady_clock::time_point mirrorsRefusedUntil{};
    std::size_t mirrorsRefusedFrom = 0;
    void dropDrawInputMirror(std::map<DrawSnapshotKey, DrawSnapshot>::iterator entry, MirrorDrop reason);
    std::shared_ptr<Buffer> mirrorDrawInput(std::map<DrawSnapshotKey, DrawSnapshot>::iterator entry);
    bool refreshDrawInput(std::map<DrawSnapshotKey, DrawSnapshot>::iterator entry, std::uint64_t address, std::size_t held, std::size_t guestBytes, MirrorDrop* reason);
    void patchDrawInputMirror(std::map<DrawSnapshotKey, DrawSnapshot>::iterator found, std::span<const std::pair<std::size_t, std::size_t>> spans);
    struct IndexRange {
        std::uint64_t generation;
        std::uint64_t forgetSerial;
        std::list<DrawSnapshotKey>::iterator recent;
        std::optional<std::uint32_t> highest;
        std::uint32_t lowest;
    };
    std::map<DrawSnapshotKey, IndexRange> indexRanges;
    std::list<DrawSnapshotKey> indexRangeRecency;
    bool ownedDrawInputHolds(std::uint64_t address, std::size_t bytes, const OwnedDrawInputProof& proof, SnapshotUse use) const;
    bool refreshDrawSnapshot(DrawSnapshot& entry, std::uint64_t address, std::size_t bytes);
    std::shared_ptr<Buffer> containingDrawSnapshot(std::uint64_t address, std::size_t bytes, VkDeviceSize* offset);
    mutable std::weak_ptr<const WriteRanges> publishedWriteRanges;
    mutable bool publishedWriteRangesValid = false;
    void setWriteOnlyHazards(bool present);
    bool hasWriteOnlyHazards = false;
};

inline void EmitNvCheckpointToken(VkCommandBuffer commands, AgcDriver::FaultToken token, PFN_vkCmdSetCheckpointNV setCheckpoint) noexcept {
    try {
        if (commands == VK_NULL_HANDLE || setCheckpoint == nullptr || token == 0) return;
        setCheckpoint(commands, reinterpret_cast<const void*>(static_cast<std::uintptr_t>(token)));
    } catch (...) {
    }
}

}

#endif
