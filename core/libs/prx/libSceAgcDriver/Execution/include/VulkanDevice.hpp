#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_VULKANDEVICE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_VULKANDEVICE_HPP

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include "Recompiler.hpp"
#include "prx/libSceAgcDriver/Execution/include/Presentation.hpp"
#include "prx/libSceAgcDriver/Execution/include/DisplayBuffer.hpp"
#include "prx/libSceAgcDriver/Execution/include/Recipe.hpp"
#include "prx/libSceAgcDriver/Execution/include/ComputeCompileHelper.hpp"
#include "prx/libSceAgcDriver/Execution/include/ComputePipelineCapture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <system_error>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace AgcDriver {

namespace Graphics {
class StorageTexture;
class TextureService;
struct HtileMaskClear;
enum class ComputePipelineReplayStatus;
}

// Stage A of a dispatch's resource build (see VulkanDevice::PrepareDispatch); opaque to callers.
struct PreparedDispatch;
struct ComputePipelineObjects;
enum class LabelWriteKind { Store, Completion };
// The unlocked pre-checks of a recipe hit (see VulkanDevice::PrepareRecipe); opaque to callers.
struct RecipeHit;
// The record tail shared by an ordinary dispatch and a recipe hit (VulkanDevice::recordDispatch).
struct RecordedDispatch;
struct DispatchCompletion;
// The module, layout and pipeline a compute dispatch binds (VulkanDevice::createComputePipeline).
struct ComputePipelineObjects;

class PipelineBuildClockPause {
public:
    explicit PipelineBuildClockPause(bool wanted);
    ~PipelineBuildClockPause();
    PipelineBuildClockPause(const PipelineBuildClockPause&) = delete;
    PipelineBuildClockPause& operator=(const PipelineBuildClockPause&) = delete;
    static bool Enabled();

private:
    const bool paused;
};

struct DeviceQueuePlan {
    std::uint32_t mainCount = 1;
    bool settle = false;
    std::uint32_t settleFamily = 0;
    std::uint32_t settleIndex = 0;
    bool sparseBinding = false;
    std::uint32_t sparseFamily = VK_QUEUE_FAMILY_IGNORED;
    std::uint32_t sparseIndex = 0;
    bool present = false;
    std::uint32_t presentIndex = 0;
    bool headset = false;
    std::uint32_t headsetIndex = 0;
};

DeviceQueuePlan PlanDeviceQueues(std::span<const VkQueueFamilyProperties> families, std::uint32_t family, bool settles, bool sparseBinding, bool presents, bool headset = false);

enum class PresentationRejection { None, MissingSwapchain, NoSurfaceQueue };

std::string SoftwareFallbackWarning(VkPhysicalDeviceType selectedType, std::string_view selectedName, std::string_view hardwareName, PresentationRejection rejection, bool requested);

struct SpirvShape {
    std::size_t functions = 0;
    std::size_t largestFunctionWords = 0;
    std::size_t loops = 0;
    std::size_t switches = 0;
    std::size_t selections = 0;
    std::size_t calls = 0;
};

enum class ComputeBuildOrigin { AtUse, Ahead, JournalReplay };

SpirvShape DescribeSpirvShape(std::span<const std::uint32_t> words);
std::string ComputePipelineBuildDetails(std::uint64_t program, ComputeBuildOrigin origin, const SpirvShape& shape);

class VulkanUnavailable final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class VulkanDevice {
public:
    explicit VulkanDevice(const PresentationWindow* window = nullptr);
    struct CompileOnly {
        enum class Warm { None, Build, DryRun };
        Warm warm = Warm::None;
        bool probe = false;
    };
    explicit VulkanDevice(CompileOnly options);
    struct PipelineWarmTotals {
        std::uint64_t needed = 0;
        std::uint64_t created = 0;
        std::uint64_t resident = 0;
        std::uint64_t wouldCompile = 0;
        std::uint64_t unprobed = 0;
        std::uint64_t skipped = 0;
        std::uint64_t refused = 0;
        std::uint64_t cancelled = 0;
        std::uint64_t failed = 0;
        double longestMilliseconds = 0;
    };
    PipelineWarmTotals WarmPipelineJournal();
    void CancelPipelineWarm();
    bool ProbesPipelineCompiles() const;
    ComputePipelineReplayResult ReplayComputePipeline(const ComputePipelineCapture& capture, std::span<const std::byte> initialCache = {}, bool validateSpirv = true, bool exportCache = true, bool exactSpecialization = false);
    ComputePipelineCapture DescribeComputePipeline(const ShaderRecompiler::RecompileResult& shader, bool pushConstants);
    std::uint64_t JournalDeviceFingerprint() const;
    Graphics::ComputePipelineReplayStatus ReplayComputePipeline(const ShaderRecompiler::RecompileResult& shader, bool pushConstants, std::stop_token stop = {});
    bool HasComputePipeline(const ShaderRecompiler::RecompileResult& shader) const;
    bool HasReadyComputePipeline(const ShaderRecompiler::RecompileResult& shader) const;
    enum class ColdIndirectResult : std::uint8_t { Empty, NonEmpty, Unreadable };
    ColdIndirectResult CheckColdIndirectArguments(std::uint64_t arguments, std::array<std::uint32_t, 3>& counts);
    bool ComputePipelineReady(const ShaderRecompiler::RecompileResult& shader) const;
    void PrebuildComputePipeline(const ShaderRecompiler::RecompileResult& shader, std::uint64_t programAddress = 0, bool background = true);
    enum class PipelineAhead { Built, Building, Start, Unavailable };
    enum class AheadDemand { Dispatch, Speculative };
    PipelineAhead ComputePipelineAhead(const ShaderRecompiler::RecompileResult& shader, AheadDemand demand = AheadDemand::Dispatch);
    void AbandonComputePipelineAhead(const ShaderRecompiler::RecompileResult& shader);
    void ReleaseComputePipelineAhead(const ShaderRecompiler::RecompileResult& shader);
    bool AwaitComputePipelineAhead(const ShaderRecompiler::RecompileResult& shader, std::chrono::steady_clock::time_point deadline, std::chrono::steady_clock::duration total = std::chrono::steady_clock::duration::max());
    bool ComputePipelineWaitSpent(const ShaderRecompiler::RecompileResult& shader, std::chrono::steady_clock::duration total);
    // Starts the journal replay if the device has not (a headless device starts it at its first
    // draw or dispatch) and joins it (tests; the teardown joins it anyway).
    void WaitForPipelineJournalReplay();
    void SavePipelineCache();
    // Compute pipelines this device built, by dispatches and by the journal replay (tests).
    std::uint64_t ComputePipelinesCreated() const;
    std::uint64_t ComputePipelinesCompiledByHelper() const;
    std::uint64_t ComputeHelperCapturesNotPrepared() const;
    std::uint64_t ComputeHelperRuns() const;
    bool PipelineCreationCacheControl() const;
    static bool RunComputeCompileHelperProcess(const std::filesystem::path& helper, const std::filesystem::path& capturePath, const std::filesystem::path& cacheOutPath, std::string& error, std::chrono::milliseconds timeout = std::chrono::seconds(600));
    static bool RunComputeCompileHelperOnceMore(const std::filesystem::path& helper, const std::filesystem::path& capturePath, const std::filesystem::path& cacheOutPath, std::string& error, unsigned& runs, const std::function<void(std::uint64_t)>& observe = {}, const std::function<ComputeHelperMemory::Admission()>& awaitRoom = {}, std::string_view label = {}, const std::function<void(const std::string&)>& log = {}, const std::function<bool()>& cancelled = {}, std::atomic<bool>* unstartable = nullptr);
    static std::filesystem::path CreateComputeCompileHelperDirectory(std::error_code& error);
    static std::filesystem::path FindComputeCompileHelper(const std::vector<std::filesystem::path>& directories);
    static std::filesystem::path ComputeCompileHelperLibraries(const std::filesystem::path& driverDirectory);
    static void RemoveComputeCompileHelperDirectory(const std::filesystem::path& directory) noexcept;
#ifdef _WIN32
    static std::vector<wchar_t> ComputeCompileHelperEnvironment(const wchar_t* block, const std::filesystem::path& libraries);
#endif
#ifndef _WIN32
    static ComputeHelperReaper ReapStoppedComputeCompileHelper(int process);
#endif
    ~VulkanDevice();
    VulkanDevice(const VulkanDevice&) = delete;
    VulkanDevice& operator=(const VulkanDevice&) = delete;
    std::string DeviceName() const;
    bool MatchesCaptureDevice(const ComputePipelineCapture& capture) const;
    bool BindlessImagesEnabled() const;
    const std::string& BindlessUnsupportedReason() const;
    bool TextureServiceRunning() const;
    const Graphics::TextureService* BindlessService() const;
    void BindlessPresentWait();
    void PrimeBindlessDraw(std::span<const std::shared_ptr<const ShaderRecompiler::RecompileResult>> programs) const;
    std::string DriverInfo() const;
    VkDriverId DriverId() const;
    std::uint64_t PipelineJournalFingerprint() const;
    bool SupportsImageFormat(VkFormat format, VkImageUsageFlags usage) const;
    bool SupportsVertexBufferFormat(VkFormat format) const;
    bool BdaAtomicsUsable() const;
    bool RasterOrderGroupUsable() const;
    bool CalibrateClock(double& gpuNs, std::chrono::steady_clock::time_point& cpu) const;
    ShaderRecompiler::SpirvTarget Target() const;
    Graphics::SampleOrder HostSampleOrder(const Graphics::State& graphics) const;
    std::optional<ShaderRecompiler::GeometryStageLimits> GeometryLimits() const;
    std::uint32_t MaxFragmentInputComponents() const;
    const std::uint32_t* WorkGroupCountLimit() const;
    std::uint64_t StorageBufferRangeLimit() const;
    std::uint64_t DeviceLocalBytes() const;
    std::uint32_t VendorId() const;
    ShaderRecompiler::SpirvTarget ComputeTarget(std::uint32_t waveSize) const;
    bool ComputeFullSubgroups() const;
    // Distinguishes this device from every earlier one in the process (a memo keyed by the device
    // cannot rely on the pointer, which a replacement may reuse).
    std::uint64_t Serial() const { return serial; }
    // The Vulkan device handle (a Recipe names the device it was built on).
    VkDevice Device() const;
    bool DmaBufImportSelected() const;
    // Drains everything under the caller's GpuMutex: recorder Sync plus vkDeviceWaitIdle. For suspend,
    // resize, device replacement, CPU fill fallback and APS5_DRAIN_ALL; the packet-loop drains use the
    // three-step form below so the GPU wait happens without the mutex.
    void WaitIdle();
    void EndHeadsetSession();
    void PrepareForReplacement();
    void CloseHandoverRequests();
    void DropGraphicsPipelines();
    void startJournalReplay();
    bool ImportGuestMemory(const GuestAllocations::Mapped& ranges, std::uint64_t generation, bool adoptDevice);
    // Sends recorded work to the GPU without waiting for it. With `reapFirst` it first retires batches
    // that already finished, so the in-flight list stays short (APS5_NO_OPPORTUNISTIC_REAP=1 skips
    // that). A reap runs completion actions, and a write-back can wait for a later batch under the
    // mutex through the flush hook, so a thread submitting on another queue's behalf (a WAIT_REG_MEM
    // poller, a compute worker's between-packet flush) passes false: it must only submit, never wait.
    void SubmitRecorded(bool reapFirst = true);
    bool StoreIdleResults(bool reapFirst = true, const std::function<bool()>& stop = [] { return false; });
    // Unlocked drain: SubmitAndEpoch (under the mutex) returns the serial covering every recorded
    // batch (0: nothing in flight); WaitRecorded(serial) waits for it WITHOUT the mutex (the caller
    // holds a shared_ptr to this device); ReapRecorded(serial) (under the mutex) runs the completions
    // of the batches up to it. CanWaitUnlocked is false without timeline semaphores: use WaitIdle.
    bool CanWaitUnlocked() const;
    bool SubmittedWorkRunning() const;
    std::uint64_t SubmitAndEpoch();
    void WaitRecorded(std::uint64_t serial);
    std::uint64_t SubmittedEpoch() const;
    bool WaitRecordedFor(std::uint64_t serial, std::uint64_t timeoutNanos);
    void ReapRecorded(std::uint64_t serial);
    // Completes the batches that already finished (non-blocking); under the mutex.
    void ReapRecorded();
    // Records a store of `bytes` at a guest address behind the recorded work, so the value appears
    // once that work completed; the batch is submitted by the queue worker's flush rules (or at once
    // with APS5_LABEL_SUBMIT_NOW=1). `stamp` is the record-order stamp and `queue` the recording
    // queue for the recorder's pending-label table. Returns 0 when recorded on the GPU, 5 when stored
    // by a completion behind pending CPU write-backs or completion stores, else why the CPU must
    // write it: 1 nothing recorded (the write is already ordered), 2 write-backs pending (only with
    // APS5_DRAIN_COMPLETION_LABELS=1) and 3 memory not imported, 4 unsuitable size or alignment.
    // `reapFirst` retires finished batches before the checks; a caller recording a group of labels
    // under one lock passes it for the first label only.
    int WriteLabelOnGpu(std::uint64_t address, std::span<const std::byte> bytes, std::size_t labelWidth, std::uint64_t stamp, std::uint32_t queue, bool reapFirst = true, LabelWriteKind kind = LabelWriteKind::Store);
    void ReapAfterEarlyLabel(std::uint32_t queue);
    void DropEarlyLabelReap();
    bool AfterRecordedWork(std::function<void()> action, bool reapFirst);
    // Pending-label table lookup and open-batch overlap test for WAIT_REG_MEM (see Recorder).
    std::optional<Graphics::Recorder::LabelHit> PendingLabel(std::uint64_t address, std::size_t bytes, std::uint64_t afterStamp, Graphics::Recorder::LabelRefusal* refusal = nullptr) const;
    bool OpenWriteOverlaps(std::uint64_t address, std::size_t bytes) const;
    bool PendingLabelIn(std::uint64_t address, std::size_t bytes) const;
    bool OpenCompletionPending() const;
    void SealPassWriteOnly();
    bool RecordedWritesSettled(std::uint64_t address, std::size_t bytes) const;
    bool StoresPendingOver(std::uint64_t address, std::size_t bytes) const;
    bool ReadsPendingOver(std::uint64_t address, std::size_t bytes) const;
    bool CpuReadSettled(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) const;
    // Fills [address, address + bytes) of host-imported guest memory with a repeating 16-byte pattern,
    // recorded behind the open batch; false when the range is not imported (the caller stores it).
    // Recorded GPU stores over the range are ordered before the fill by its barrier; finished
    // batches are retired first, and it waits only for stores a batch's completion makes on the
    // CPU (a copied buffer's write-back, a deferred label). Debug aid: APS5_FILL_SYNC=1 waits for
    // every recorded store over the range.
    bool FillBuffer(std::uint64_t address, std::size_t bytes, std::span<const std::uint32_t, 4> pattern);
    bool DumpSamplesOnGpu(std::uint64_t address, std::uint32_t blocks);
    void NoteHtileMask(const Graphics::HtileMaskClear& clear) const;
    // Copies `bytes` of guest memory from `source` to `destination` (disjoint ranges) in place of the
    // engine's memcpy kernel (Driver.cpp copyBuffer). `path` 0: copied on the CPU at once, when
    // every test of the rule holds (each a pure query, nothing flushed or recorded before the
    // decision): at most `cpuMax` bytes; no storage image with results pending over either range;
    // the source settled (no recorded write, or every batch writing it signaled and no completion
    // store or label pending in it); no recorded write and no label (recorded or queued) in the
    // destination; and no unexecuted batch reads the destination in place (Recorder read tracking;
    // with APS5_COPY_READ_TRACKING=0 the recorder must be idle instead). The bytes are then settled:
    // later CPU readers never wait for a batch, and no GPU work sees them early. 1: recorded as a
    // transfer between the host imports behind the open batch, ordered like FillBuffer (recorded GPU
    // stores by its barrier, a completion's CPU store over either range by a wait, counted in
    // `synced`/`syncMs`), with the source noted as an in-place read, only for at most `gpuMax`
    // bytes (APS5_COPY_HLE_GPU_MAX; a larger copy answers 8 and the caller runs the kernel: its
    // dispatch costs the GPU the same as the transfer); 2: a range is not host-imported (the
    // caller runs the kernel). `reason` says which test refused the CPU path.
    // `queue` is the calling queue (the wait experiment below never waits on queue 0).
    // `noteWriter` is called for paths 1 and 3 right BEFORE the destination's pending write is
    // noted (the caller's evidence ring entry then precedes the note, as a dispatch's elements do)
    // with the destination's post-copy bytes when they are known now (path 1, at most `knownMax`
    // bytes, and the source CPU-current at the note: no recorded write, pending image, unpublished
    // shadow, pending label or copied writer over it; 0 disables) and the write-watch generation
    // MarkWritten(destination) stamped, else an empty span and 0.
    // `programAddress` keys the transfer's [gputime] range. Debug aids: APS5_COPY_SYNC=1 waits for
    // every recorded store over either range; APS5_COPY_WAIT_SOURCE=1 waits (unlocked) for a
    // source whose only unfinished writer is the oldest in-flight batch and decides again
    // (`waitedForSource`/`waitMs`); APS5_COPY_VERIFY=1 follows every CPU copy with a full sync and
    // byte compares (CopyVerifyCounts).
    struct CopyOutcome {
        // 0 a CPU copy, 1 a transfer between the host imports, 2 refused (not imported), 3 a
        // device copy between the surfaces' storage images (StorageTexture::CopyFrom; the
        // destination's write-back is deferred; APS5_NO_COPY_ALIAS=1 disables), 8 refused (over
        // `gpuMax`; Driver.cpp's CopyOverGpuMax).
        int path;
        bool synced;
        double syncMs;
        // DestinationPending: an unsignaled batch writes the destination; DestinationUnsettled:
        // every writer signaled but a completion store of one is still to land (as for the source).
        // Shadow: a unit shadow holds unpublished results over either range (the GPU path
        // publishes them; see UnitShadow.hpp).
        enum Refusal { None = 0, Size, Image, SourcePending, SourceUnsettled, DestinationPending, DestinationUnsettled, Label, Reader, Shadow, Refusals };
        int reason;
        // Path 0 taken although a batch had written the source: every such batch had signaled.
        bool sourceSettledBySignal;
        bool waitedForSource;
        double waitMs;
        // The reader that refused (reason Reader): batch serial, its queue, the reader kind
        // (Graphics::Recorder::ReadKind) and whether it is the open batch.
        std::uint64_t readerSerial;
        std::uint32_t readerQueue;
        int readerKind;
        bool readerOpen;
    };
    using CopyWriterNote = std::function<void(std::span<const std::byte> value, std::uint64_t generation)>;
    CopyOutcome CopyBuffer(std::uint64_t destination, std::uint64_t source, std::size_t bytes, std::size_t cpuMax, std::size_t gpuMax, std::size_t knownMax, std::uint64_t programAddress, std::uint32_t queue, const CopyWriterNote& noteWriter);
    bool GpuCopyPossible(std::uint64_t destination, std::uint64_t source, std::size_t bytes) const;
    // APS5_COPY_VERIFY=1 totals: CPU copies verified, whose source bytes changed over the sync (a
    // producer the rule missed), whose destination bytes were overwritten (a store the rule
    // missed), and whose destination an unsignaled batch read in place (the rule's own answer
    // re-checked without the fence shortcut).
    struct CopyVerification {
        std::uint64_t verified, sourceChanged, destinationChanged, readerMissed;
    };
    static CopyVerification CopyVerifyCounts();
    // Aliased copies (path 3): made, destination images created for them, and the transfers
    // taken instead because the source had no live image, the destination's image differed in
    // shape, or the image copy refused (keys, not imported, released).
    struct CopyAliasing {
        std::uint64_t aliased, created, noSource, shape, refused;
    };
    static CopyAliasing CopyAliasCounts();
    struct ComputePipelineCreation {
        std::uint64_t created, underGpuMutex, ahead, backgroundFallbacks, joined;
    };
    static ComputePipelineCreation ComputePipelineCounts();
    struct ComputeBuildInFlight {
        std::uint64_t program;
        std::uint64_t words;
        std::chrono::steady_clock::time_point started;
        bool ahead;
    };
    std::vector<ComputeBuildInFlight> ComputeBuildsInFlight() const;
    static void SetComputeCreateHookForTest(void (*hook)(bool background));
    struct ColdIndirectCheck {
        std::uint64_t checked, emptySkipped, nonEmpty, unreadable;
        double checkMs;
    };
    static ColdIndirectCheck ColdIndirectCounts();
    struct DispatchMoveCount {
        std::uint64_t checked, exact, moved, refused, filtered, rebuilt, kept, served, inPlace, recipeMoved;
    };
    static DispatchMoveCount DispatchMoveCounts();
    void ResolveMemory(std::uint64_t address, std::size_t bytes, bool writable);
    void* Window() const;
    void Resize(std::uint32_t width, std::uint32_t height);
    void SelectDynamicRange(const DisplayBuffer* buffer);
    bool Presentable() const;
    bool DualSrcBlend() const;
    bool PrimitiveListRestart() const;
    bool SamplerFilterMinmax() const;
    bool SamplerMirrorClampToEdge() const;
    bool BorderColorSwizzle() const;
    bool ConservativeRasterization() const;
    VkShaderStageFlags SubgroupStages() const;
    bool ProvokingVertexLast() const;
    bool GraphicsPipelineLibraries() const;
    // A presentation is a few steps so the presenter holds GuestMemory::GpuMutex only while it
    // touches the main queue. Presentations are slots (FlipInFlight() + 1, each with its own command
    // buffer, fence, kept resident image and dump buffer): RetirePresents(keep) (no mutex) retires
    // the slots whose fence signaled, oldest first, and waits for the oldest ones until at most
    // `keep` are in flight (the only CPU wait of the flip path; it returns the time spent waiting);
    // AcquireImage takes the next swapchain image (no mutex needed: the swapchain and its fences
    // are the presenter's own, and in FIFO mode this is where a frame waits for the vblank);
    // PresentClear/PresentDisplayBuffer record and submit the frame into the next slot (under the
    // mutex; the blit follows the frame's batches in queue order, so the displayed image is always
    // complete) and return whether one was submitted; QueuePresent hands the image to the swapchain
    // (on the device's presentation queue under that queue's mutex, with the GPU mutex released,
    // when the presentation family had a free queue; otherwise on the main queue under the GPU
    // mutex). FinishPresent = RetirePresents(0): the render fence wait of the
    // synchronous paths (APS5_FLIP_INFLIGHT=0, APS5_SYNC_FLIP, PresentPixels). AcquireImage returns
    // false when the swapchain is out of date (the frame is dropped; the next Resize recreates it);
    // a present without a prior AcquireImage acquires itself, one whose slot is in flight waits for
    // it. PresentPixels does all steps itself. Retiring a slot releases its kept image and writes
    // its frame dump; WaitIdle, Resize and the destructor retire every slot before destroying what
    // an in-flight blit reads.
    // APS5_FLIP_INFLIGHT=<n>: presentations whose fence may be unsignaled when the next blit is
    // submitted (0: today's render fence wait before the flip completes, 1 default, 2; larger
    // values are refused; 0 when APS5_SYNC_FLIP is set).
    static std::size_t FlipInFlight();
    static void LoseDeviceAtTeardownForTest();
    double RetirePresents(std::size_t keepInFlight);
    // Whether presenting `buffer` will use the single scaler source, staging or upload objects (a
    // GPU frame dump, the guest-memory path, a source-size change) while an in-flight blit still
    // reads them, i.e. wait for every slot: the presenter then retires them before taking the
    // mutex (the same wait under it is only the fallback when the answer changes in between).
    bool PresentWaitsForSlots(const DisplayBuffer* buffer) const;
    void PrepareDisplayRead(const DisplayBuffer& buffer) const;
    bool AcquireImage();
    bool PresentClear(std::uint32_t width, std::uint32_t height, bool opaque, const DisplayBuffer* plane = nullptr);
    void PresentPixels(std::uint32_t width, std::uint32_t height, std::span<const std::byte> pixels);
    bool PresentDisplayBuffer(const DisplayBuffer& buffer, const DisplayBuffer* plane = nullptr);
    bool HmdBlit(const DisplayBuffer& buffer, std::span<const VkImage> eyes, std::span<const VkExtent2D> extents);
    double FinishPresent();
    void QueuePresent();
    bool TakePresentTrace(std::uint32_t& width, std::uint32_t& height, std::uint64_t& serial);
    bool PresentsOnOwnQueue() const;
    // At the flip packet (under the mutex): the recorder's submissions so far and, under
    // APS5_PROFILE_DRAW, how many in flight have not signaled (the frame record's batches_at_flip).
    void FlipBatches(std::uint64_t& submissions, std::uint64_t& unsignaled) const;
    // Cumulative presentation counters for the [present] line (APS5_PROFILE_DRAW): presentations
    // submitted; over the batches the retired blits waited for: GPU busy time, idle gaps and the
    // batches whose completion record was missing; sums of the batches submitted between the flip
    // packet and the blit (ahead of it) and behind the blit (after_flip), of the last-submit and
    // blit-submit times after the flip packet; noted in-place reads checked
    // (APS5_FLIP_READ_CHECK=1) and found overwritten before the blit's fence.
    struct PresentStatistics {
        std::uint64_t presents, gpuUnread, batchesAheadOfBlit, batchesAfterFlip, readsChecked, readsOverwritten, acquireDrops, planes, keyWriterWaits;
        double gpuBusyMs, gpuGapMs, lastSubmitAfterFlipMs, blitSubmitAfterFlipMs, keyWriterWaitMs;
    };
    static PresentStatistics PresentCounts();
    static std::uint64_t FillCompletionSyncCount();
    struct PresyncStatistics {
        std::uint64_t checked, presyncs, keyChecks, keyWaits;
    };
    static PresyncStatistics PresyncCounts();
    static std::uint64_t UpscaledPresents();
    // Stage A of a dispatch's resource build, run WITHOUT GuestMemory::GpuMutex before Dispatch or
    // DispatchIndirect: the binding plan, data buffers, imports already serving the guest buffers,
    // read-only copies and the descriptor set (see ShaderResources). The dispatch completes it
    // under the mutex (stage B: texture lookups, the rest of the upload, descriptor writes) and
    // records. Null when nothing is prepared: the resource cache may serve the dispatch (its
    // Revalidate stays under the mutex), or APS5_LOCKED_BUILD=1 keeps the whole build under it as
    // before. `shader` and `snapshots` must outlive the dispatch.
    std::shared_ptr<PreparedDispatch> PrepareDispatch(const ShaderRecompiler::RecompileResult& shader, std::span<const Graphics::GuestMemorySnapshot> snapshots, std::uint64_t dispatchThreads = 0, std::uint64_t programAddress = 0, std::optional<std::pair<std::uint64_t, std::size_t>> htileClear = std::nullopt, const std::vector<ShaderRecompiler::RegisteredImageView>* registeredImageViews = nullptr, std::optional<std::uint64_t> borderColorTable = std::nullopt);
    // APS5_PROFILE_DRAW: the parts of a PrepareDispatch in milliseconds, in the order key, find,
    // precollect, presync, stage A (the driver's 'prepare:' rows).
    static std::span<const double, 5> PreparePhaseMs(const PreparedDispatch& prepared);
    static bool PreparedUnlockedAddress(const PreparedDispatch& prepared);
    static bool PreparedStaleUnlockedAddress(const PreparedDispatch& prepared);
    // `recipe`, when given, receives the Recipe a successful call built for its dispatch-cache
    // variant (design_cpu_final M4): only when the resource cache served or took the object
    // (reusable, cacheable) and recipes are on (APS5_NO_DISPATCH_RECIPE=1 builds none); else null.
    void Dispatch(const ShaderRecompiler::RecompileResult& shader, std::uint32_t x, std::uint32_t y, std::uint32_t z, std::span<const Graphics::GuestMemorySnapshot> snapshots = {}, std::uint64_t programAddress = 0, std::shared_ptr<PreparedDispatch> prepared = nullptr, std::shared_ptr<const Recipe>* recipe = nullptr, std::optional<std::pair<std::uint64_t, std::size_t>> htileClear = std::nullopt, const std::vector<ShaderRecompiler::RegisteredImageView>* registeredImageViews = nullptr, std::optional<std::uint64_t> borderColorTable = std::nullopt);
    struct IndirectOutcome {
        int cpuReason;
        double argumentReadMs;
    };
    IndirectOutcome DispatchIndirect(const ShaderRecompiler::RecompileResult& shader, std::uint64_t arguments, std::span<const Graphics::GuestMemorySnapshot> snapshots = {}, std::uint64_t programAddress = 0, std::shared_ptr<PreparedDispatch> prepared = nullptr, std::shared_ptr<const Recipe>* recipe = nullptr, const std::array<std::uint32_t, 3>& threadGroup = {}, const std::vector<ShaderRecompiler::RegisteredImageView>* registeredImageViews = nullptr, std::optional<std::uint64_t> borderColorTable = std::nullopt);
    // A value-equal dispatch-cache hit with a recipe (design_cpu_final M4), in two steps.
    // PrepareRecipe, WITHOUT GuestMemory::GpuMutex: the pre-checks (recipes on, the recipe's
    // device is this one, its template and pipeline objects still alive), the template's
    // precollect and the pre-sync from the recipe's surface list (recomputed from the template when
    // the host-import identity it was made under moved). Null when a pre-check fails (counted on
    // the [recipe] line by reason): the caller takes the ordinary path. `indirect` files the
    // counters under the indirect rows.
    std::shared_ptr<RecipeHit> PrepareRecipe(const std::shared_ptr<const Recipe>& recipe, bool indirect);
    // DispatchRecipe, under the mutex after the packet's labels: reaps the pre-synced batches,
    // proves the template current (ShaderResources::ProveCurrent, the authoritative check),
    // touches the resource cache's LRU, decides an indirect dispatch's argument path as
    // DispatchIndirect does, and records from the recipe's objects (the template refreshed by
    // vkCmdUpdateBuffer only when its data-word hash differs from the recipe's). Rebuild when the
    // proof failed (the template is removed from the cache and kept by the batch) or the device
    // changed: nothing was recorded, the caller releases the mutex and restarts at
    // PrepareDispatch. `arguments` non-zero is a DISPATCH_INDIRECT (`outcome` as DispatchIndirect
    // reports it). `verify` (APS5_VERIFY_RECIPE=1): the PrepareDispatch made beside the hit, whose
    // found object, the pipeline map's objects and the per-word RefreshData decision must agree
    // with the recipe's, else the process aborts. `refreshByWords`: the driver's data-only hit
    // (`shader` carries live flat-SRT words the recipe's hash does not name), so the template's
    // data refresh is decided by the per-word compare instead of the hash.
    RecipeOutcome DispatchRecipe(const ShaderRecompiler::RecompileResult& shader, std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint64_t arguments, std::uint64_t programAddress, const std::shared_ptr<RecipeHit>& hit, IndirectOutcome& outcome, const std::shared_ptr<PreparedDispatch>& verify = nullptr, bool refreshByWords = false, const std::array<std::uint32_t, 3>& threadGroup = {});
    // Whether dispatch-cache hits use recipes (APS5_NO_DISPATCH_RECIPE unset) and whether every
    // hit is verified (APS5_VERIFY_RECIPE=1).
    static bool DispatchRecipes();
    static bool VerifyRecipes();
    // Whether compute templates refresh their data buffers with a hit's words instead of keying
    // them (APS5_NO_TEMPLATE_DATA_REFRESH unset); the driver's data-only hits require it.
    static bool TemplateDataRefresh();
    // The driver's recipe events for the [recipe] line: a restart after Rebuild, an attach; the
    // rows are the dispatch, indirect and draw kinds. NoteDrawRecipeMiss files a draw hit's
    // pre-check miss made in the driver (no recipe for the matched variants, or a device mismatch).
    enum class RecipeEvent { Restart, Attach };
    enum class RecipeKind : std::size_t { Dispatch, Indirect, Draw };
    static void NoteRecipe(RecipeEvent event, bool indirect);
    static void NoteRecipe(RecipeEvent event, RecipeKind kind);
    enum class DrawRecipePrecheck : std::size_t { NoRecipe, Device };
    static void NoteDrawRecipeMiss(DrawRecipePrecheck miss);
    static std::uint64_t WindowSelectDispatches();
    static std::uint64_t SplitWaveDispatches();
    using DrawTraceContext = Graphics::DrawTraceContext;
    static std::uint64_t DrawRecipeHits();
    // `recipe`, when given, receives the DrawRecipe a recorded, cacheable, reusable, direct draw
    // built for its draw-cache entry (design_cpu_final M8); null otherwise.
    Graphics::DrawResult Draw(const Graphics::State& graphics, const Pm4::DrawParameters& draw, std::span<const Graphics::CompiledShader> shaders, std::span<const Graphics::GuestMemorySnapshot> snapshots = {}, std::shared_ptr<const DrawRecipe>* recipe = nullptr, const DrawTraceContext* trace = nullptr, std::uint64_t shape = 0, const Graphics::PreparedDraw* prepared = nullptr, std::optional<std::uint64_t> borderColorTable = std::nullopt, const std::function<bool()>& deviceCurrent = {});
    Graphics::PreparedDrawPtr PrepareDraw(const Graphics::State& graphics, const Pm4::DrawParameters& draw, std::span<const Graphics::CompiledShader> shaders, bool plan) const;
    bool DrawInputsInPlace() const;
    std::optional<std::string> KnownDrawRejection(const Graphics::State& graphics, std::span<const Graphics::CompiledShader> shaders) const;
    bool DrawDescriptorsFit(const Graphics::State& graphics, std::span<const Graphics::CompiledShader> shaders) const;
    struct DescriptorLimitsForTest {
        std::uint32_t stageStorageBuffers = 0;
        std::uint32_t stageResources = 0;
        std::uint32_t setStorageBuffers = 0;
        std::uint32_t updateAfterBindStageStorageBuffers = 0;
        std::uint32_t updateAfterBindStageResources = 0;
        bool storageBufferUpdateAfterBind = true;
    };
    static void ClampDescriptorLimitsForTest(std::uint32_t stageStorageBuffers, std::uint32_t stageResources, std::uint32_t setStorageBuffers);
    static void ClampDescriptorLimitsForTest(const DescriptorLimitsForTest& limits);
    void ColorMetadataPass(const Graphics::ColorMetadataPass& pass);
    void DepthExpandPass(const Graphics::DepthExpandPass& pass);
    // A draw-cache hit recorded from its recipe (Graphics::DrawWithRecipe), under the mutex after
    // the packet's labels; Rebuild when the recipe's device is not this one or DrawWithRecipe
    // missed (nothing recorded: the caller runs Draw with the hit's stages and re-attaches).
    RecipeOutcome DrawFromRecipe(const Graphics::State& graphics, const Pm4::DrawParameters& draw, std::span<const Graphics::CompiledShader> shaders, std::span<const Graphics::GuestMemorySnapshot> snapshots, const std::shared_ptr<const DrawRecipe>& recipe, const DrawTraceContext* trace = nullptr, const std::function<bool()>& deviceCurrent = {});
    // The indirect draw features the device enabled, for the driver's decision whether an indirect
    // draw's records can be read by the GPU (Graphics::Draw) or must be resolved on the CPU.
    struct IndirectDrawSupport {
        bool firstInstance;
        bool multi;
        bool count;
        bool indexedPatches;
    };
    IndirectDrawSupport DrawIndirectSupport() const;
    void EnqueueDraw(const Graphics::State& graphics, const Pm4::DrawParameters& draw, std::span<const Graphics::CompiledShader> shaders, std::span<const Graphics::GuestMemorySnapshot> snapshots = {});
    bool PrebuildGraphicsLibraries(const Graphics::ShaderStages& stages, std::span<const Graphics::CompiledShader> shaders);
    bool PrebuildGraphicsLibrariesAhead(const Graphics::ShaderStages& stages, std::span<const Graphics::CompiledShader> shaders);
    bool PrebuildGraphicsLibrariesOnFirstVisit(const Graphics::ShaderStages& stages, std::span<const Graphics::CompiledShader> shaders, bool queued = false);
    bool QueueGraphicsLibrariesAhead(std::span<const Graphics::CompiledShader> shaders);
    struct GraphicsLibraryVisits {
        std::uint64_t queued, builtAhead, takenOver;
    };
    static GraphicsLibraryVisits GraphicsLibraryVisitCounts();
    bool RequestDrawPipeline(const Graphics::State& graphics, std::span<const Graphics::CompiledShader> shaders);
    std::shared_ptr<Graphics::Pipeline> PrebuildDrawPipeline(const Graphics::State& graphics, std::span<const Graphics::CompiledShader> shaders);

public:
    // The device's Graphics::Context: a copy of the one built at setup (its instance functions
    // resolved then, its function table filled then), or with APS5_NO_CONTEXT_CACHE=1 built anew.
    Graphics::Context graphicsContext() const;
    VkPipelineCreateFlags computePipelineFlags() const;
    std::uint32_t computeSubgroupSize(const ShaderRecompiler::RecompileResult& shader) const;
    VkPipelineShaderStageCreateFlags computeStageFlags(const ShaderRecompiler::RecompileResult& shader) const;
    ComputePipelineCapture computePipelineCapture(const ShaderRecompiler::RecompileResult& shader, std::span<const std::uint32_t> layoutKey, std::span<const VkDescriptorBindingFlags> bindingFlags, VkShaderStageFlags pushStages) const;
    std::shared_ptr<ComputePipelineObjects> createComputePipeline(const Graphics::Context& context, const ShaderRecompiler::RecompileResult& shader, VkDescriptorSetLayout setLayout, std::span<const std::uint32_t> layoutKey, VkShaderStageFlags pushStages, std::uint64_t programAddress, ComputeBuildOrigin origin, std::stop_token stop, bool probe = false);
    bool completionStoresOver(std::uint64_t address, std::size_t bytes) const;
    bool copyWaitsOnCompletions(std::uint64_t address, std::size_t bytes) const;
    struct SplitSlice {
        std::uint32_t capacity = 0;
        std::uint32_t groupBase = 0;
        std::uint32_t groups = 0;
        std::uint32_t slots = 0;
        bool readTargets = false;
        std::uint32_t targetSlot = 0;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> runs;
        std::uint32_t listTargets = 0;
        std::int32_t listed = -1;
        std::uint32_t lanesPerGroup = 0;
        std::vector<std::uint64_t> selectTargets;
        bool selectBegin = false;
        std::uint64_t guestDispatch = 0;
    };
    void SetSplitSlice(const std::optional<SplitSlice>& slice);
    std::span<const std::uint32_t> SplitTargets();
    static constexpr std::uint32_t SplitSelectMaxTargets = 64u;

private:
    static constexpr std::uint32_t SplitSelectTargetWords = 4u;
    static constexpr std::uint32_t SplitSelectCountWords = SplitSelectTargetWords + 2u * SplitSelectMaxTargets;
    static constexpr std::uint32_t SplitSelectArgumentWords = SplitSelectCountWords + SplitSelectMaxTargets + 4u;
    static constexpr std::uint32_t SplitSelectWords = SplitSelectArgumentWords + 4u * (SplitSelectMaxTargets + 1u);
    void recordSplitSelect(const Graphics::Context& context, VkCommandBuffer commands, VkDescriptorSet stateSet, const SplitSlice& slice, std::uint64_t listBase);
    std::optional<SplitSlice> splitSlice;
    VulkanDevice(const PresentationWindow* window, bool compileOnly, CompileOnly options);
    Graphics::ComputePipelineReplayStatus warmComputePipeline(const ShaderRecompiler::RecompileResult& shader, bool pushConstants, std::stop_token stop);
    friend struct VulkanDeviceTestAccess;
    void setWorkGroupCountLimitX(std::uint32_t limit);
    void setWorkGroupCountLimitY(std::uint32_t limit);
    std::pair<VkBuffer, std::uint64_t> scratchPoolHeader(const ShaderRecompiler::RecompileResult& shader) const;
    VkPipeline specializedComputePipeline(const Graphics::Context& context, const ShaderRecompiler::RecompileResult& shader, ComputePipelineObjects& objects, const std::array<std::uint32_t, 3>& base, bool storePages, std::uint64_t programAddress);
    ShaderRecompiler::SpirvTarget buildTarget() const;
    Graphics::Context buildContext() const;
    void describeDescriptorIndexing(Graphics::Context& context) const;
    // Body of Dispatch and DispatchIndirect: `arguments` 0 dispatches x, y, z groups.
    IndirectOutcome dispatch(const ShaderRecompiler::RecompileResult& shader, std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint64_t arguments, std::span<const Graphics::GuestMemorySnapshot> snapshots, std::uint64_t programAddress, std::shared_ptr<PreparedDispatch> prepared, std::shared_ptr<const Recipe>* recipe, const std::array<std::uint32_t, 3>& threadGroup = {}, std::optional<std::pair<std::uint64_t, std::size_t>> htileClear = std::nullopt, const std::vector<ShaderRecompiler::RegisteredImageView>* registeredImageViews = nullptr, std::optional<std::uint64_t> borderColorTable = std::nullopt);
    IndirectOutcome recordCompletedDispatch(const ShaderRecompiler::RecompileResult& shader, std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint64_t arguments, std::uint64_t programAddress, std::shared_ptr<const Recipe>* recipeOut, const std::array<std::uint32_t, 3>& threadGroup, std::optional<std::pair<std::uint64_t, std::size_t>> htileClear, DispatchCompletion& completion);
    // The stage-A pre-sync over `surfaces` (see PrepareDispatch): the serial waited for, 0 none.
    std::uint64_t presync(std::span<const Graphics::PresyncSurface> surfaces);
    std::shared_ptr<ComputePipelineObjects> computePipeline(const Graphics::Context& context, const ShaderRecompiler::RecompileResult& shader, VkDescriptorSetLayout setLayout, std::span<const std::uint32_t> layoutKey, VkShaderStageFlags pushStages, std::uint64_t programAddress);
    // A DISPATCH_INDIRECT's argument path (see DispatchIndirect): GPU-side from the host import, or
    // the counts read on the CPU (the record then continues as a direct dispatch).
    void decideIndirect(RecordedDispatch& record, IndirectOutcome& outcome, char* groupsText);
    // The tail of a dispatch's device call from the open batch's command buffer to the completion
    // registration: keeps, the template data refresh, barriers, bind, push, dispatch, marks.
    void recordDispatch(RecordedDispatch& record);
    bool present(std::uint32_t width, std::uint32_t height, bool opaque, std::span<const std::byte> pixels, const DisplayBuffer* display = nullptr, const std::shared_ptr<Graphics::StorageTexture>& resident = nullptr, VkFilter residentFilter = VK_FILTER_LINEAR, bool dumpFrame = false, bool residentConvert = false, const VkClearColorValue* uniform = nullptr, std::uint32_t residentLayer = 0, bool passthrough = false, const DisplayBuffer* plane = nullptr);
    bool takeScreenshot(bool dumpFrame);
    void recreateSwapchain(std::uint32_t width, std::uint32_t height, bool force);
    void refreshSurfaceFormats();
    void setHdrMetadata();
    void ensureHdrScaler(VkFormat source);
    void useSurfaceFormat(VkSurfaceFormatKHR format);
    struct State;
    std::unique_ptr<State> state;
    std::uint64_t serial;
};

}

#endif
