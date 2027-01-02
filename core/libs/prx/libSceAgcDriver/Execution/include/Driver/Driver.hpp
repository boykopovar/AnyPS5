#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_DRIVER_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_DRIVER_DRIVER_HPP

#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/Submission.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/SubmissionRing.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/SubmissionRoom.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/DeviceAccess.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Packets/PacketHistory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Dispatch/DispatchCache.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawCache.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/ThinDraw.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Dispatch/DispatchTiming.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawTiming.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/BufferCopy.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Dispatch/IndirectDispatch.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/WriteEvidence.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Packets/PacketTiming.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/LabelTakes.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/WaitMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderInputState.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <concepts>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace AgcDriver {
class PerformanceTimer;
struct OverlayDriverCounters;
enum class SubmitCause : std::size_t;
}

namespace AgcDriver::DriverDetail {

inline std::uint32_t ThreadDimensionGroups(std::uint32_t threads, std::uint32_t groupThreads) {
    return static_cast<std::uint32_t>((std::uint64_t{threads} + groupThreads - 1u) / groupThreads);
}

struct DrawTail;
struct SplitTableCallParts;

struct MeshLayerLocation {
    template <std::same_as<std::uint32_t> Location>
    MeshLayerLocation(Location location) : value(location) {}
    std::uint32_t value;
};

std::uint64_t DispatchRelocationsMade();
struct PrecheckMemoCounts {
    std::uint64_t hits = 0;
    std::uint64_t records = 0;
};

class Driver {
public:
    static Driver& Get();
    static std::uint64_t GpuMapImportThreads();
    ~Driver();
    void Shutdown();
    void WaitIdle();
    void WaitForVideoOutReopen(std::uint32_t handle, std::uint64_t address, std::size_t bytes);
    std::uint64_t DispatchesAdoptedAhead() const;
    std::uint64_t DispatchesRejectedAhead() const;
    void SetAheadAdoptHook(void (*hook)());
    void CheckFailure();
    bool Failed() const;
    void ReportFailure(std::exception_ptr error);
    void WakeDormantQueue0();
    void Submit(const Packet* packet, std::uint32_t queue, bool cpuFlip = false);
    void SubmitFlip(const FlipInfo& info);
    void SuspendPoint();
    void WaitDeviceIdle();
    bool WaitSubmissionPacedFor(std::chrono::milliseconds timeout, bool allowGraphicsLabelWait);
    void ResetReplayQueueState();
    void SetPacketObserver(IPacketObserver* observer);
    void FinishObservedWork(std::uint32_t queue);
    std::uint32_t ReserveEopFlip(const FlipInfo& info);
    std::uint32_t ReserveEopFlipAt(const FlipInfo& info, std::uint32_t token);
    std::vector<std::uint32_t> PendingEopFlipTokens();
    std::pair<std::uint64_t, std::uint64_t> SerialProgress();
    std::pair<std::uint64_t, std::uint64_t> WorkProgress();
    std::uint64_t FlipSubmissions() const;
    std::uint64_t RewindTailFlips() const;
    std::vector<AwaitedWait> AwaitedWaits();
    void TrackRewindTails();
    bool RewindTailsUnread();
    void WaitForPipelineJournal();
    bool WaitIdleFor(std::chrono::milliseconds timeout);
    bool WaitIdleUnlessTitleWaitsFor(std::chrono::milliseconds timeout);
    bool WaitSubmissionPacedFor(std::chrono::milliseconds timeout);
    bool WaitSettledFor(std::chrono::milliseconds timeout);
    bool WaitSettledAtReleasedRewindFor(std::uint32_t queue, std::chrono::milliseconds timeout);
    void ReleaseSettled();
    bool SettledHeld();
    bool Settled();
    AgcDriver::UnsettledState Unsettled();
    void RegisterVideoOutput(std::uint32_t handle, const std::shared_ptr<IVideoOutput>& output);
    void UnregisterVideoOutput(std::uint32_t handle, const std::shared_ptr<IVideoOutput>& output);
    bool VideoOutputRegistered(std::uint32_t handle);
    bool HmdBlit(const DisplayBuffer& buffer, std::span<const VkImage> eyes, std::span<const VkExtent2D> extents);
    void AttachWindow(const PresentationWindow& window);
    void Present(const PresentationWindow& window, const DisplayBuffer* buffer, const DisplayBuffer* plane, bool opaque, void (*gpuReady)(void*), void* context);
    void TracePresent(std::uint32_t width, std::uint32_t height);
    void ReleaseWindow(void* window);
    void RegisterShader(const Shader* shader);
    void ResolveShaderAbi(const Shader* shader, std::span<const ShaderRegister> context, std::span<const ShaderRegister> primitive);
    void ResolveGraphicsStagesAbi(std::span<const Shader* const> stages, std::span<const ShaderRegister> context, std::span<const ShaderRegister> primitive);
    void ResolveGraphicsAbi(const Shader* vertex, const Shader* pixel, std::uint32_t primitiveType);
    void SettleShaderPreparations(std::span<const Shader* const> stages);
    [[nodiscard]] std::size_t PreparedEntries(const Shader* shader);
    struct DeferredAbiUseCounts {
        std::uint64_t firstUses;
        std::uint64_t found;
        std::uint64_t own;
        std::uint64_t entries;
        std::uint64_t unmatchedEntries;
    };
    [[nodiscard]] static DeferredAbiUseCounts DeferredAbiUses();
    [[nodiscard]] std::vector<std::array<std::uint64_t, 2>> PreparedEntryHashes(const Shader* shader);
    [[nodiscard]] std::array<std::uint64_t, 4> PrebuiltLibraries();
    [[nodiscard]] std::uint64_t SettledPipelineLibraryWork();
    static void FoldDrawOffsets(const ShaderRecompiler::RecompileResult& result, const DrawProgram& program, Pm4::DrawParameters& parameters);
    static std::optional<Graphics::IndirectDrawPath> ClassifyIndirectDraw(const ShaderRecompiler::RecompileResult& result, const Graphics::State& graphics, const DrawProgram& frontProgram, const std::shared_ptr<VulkanDevice>& localDevice, Pm4::DrawParameters& drawParameters, bool traceIndirect);
    static void tagVariantRuns(DispatchVariant& variant, std::span<const ShaderRecompiler::MemoryRegion> regions, const ShaderRecompiler::SrtUserDataUse& use, bool eligible, std::uint32_t hiddenWords, std::span<const std::shared_ptr<const ShaderRecompiler::SrtGuestWords>> supplied = {});
    static void tagUserValueWords(DispatchVariant& variant, const DrawProgram& program);
    static std::uint64_t relocatedContentKey(const RelocatableUserWord& word, std::uint32_t value, bool& readable);
    static void applyShaderDataPatches(DispatchVariant& variant, const std::vector<std::uint32_t>* dataWords = nullptr);
    static std::string dumpRequest(std::uint64_t address, const ShaderRecompiler::RecompileRequest& request, std::string_view suffix = {});
    static void reportSkip(const char* kind, const std::string& what);
    DrawEntryCounters DrawCacheCounters();
    OverlayDriverCounters OverlayCounters();
    EntryCounters DispatchCacheCounters();
    struct DispatchCacheFootprint {
        std::size_t entries = 0;
        std::uint64_t variantBytes = 0;
    };
    DispatchCacheFootprint DispatchCacheSize();
    DispatchCacheFootprint DrawCacheSize();
    CapturedChunkFootprint DrawCacheChunks();
    CapturedChunkFootprint DispatchCacheChunks();
    static bool DrawCacheSharedPages();
    static bool DispatchCacheSharedPages();
    static void ShareDispatchWords(DispatchVariant& variant);
    static std::uint64_t DispatchCacheBytes();
    static std::size_t DrawCacheEntries();
    static std::size_t DrawKeySightingKeys();
    static std::uint64_t DrawCacheBytes();
    static std::uint64_t DecodeBytesForTest(const DrawDecode& decode);
    static std::uint64_t DrawCacheEntryBytes();
    static std::uint64_t DrawCacheEntryLimit(std::uint64_t budget, const char* configured);
    static ShaderMemory::PendingWrite QueryPendingSpan(std::uint64_t address, std::size_t bytes, std::span<std::byte> known);
    std::shared_ptr<const ShaderRegistry> RegisteredShaders();
    static void SetCaptureCheckHook(void (*hook)());
    using IndirectRecordHook = void (*)(const VulkanDevice& device, const Graphics::State& graphics, std::span<const Graphics::CompiledShader> stages, std::uint32_t record);
    static void SetIndirectRecordHook(IndirectRecordHook hook);
    static void SetDrawEntryHook(void (*hook)());
    static void NotePendingWaitForTest(std::span<const std::uint32_t> packet);
    void HotReloadShaders();
    static void SetDispatchItemHook(void (*hook)(std::span<const Graphics::GuestMemorySnapshot>));

private:
    class RecaptureScope {
    public:
        RecaptureScope();
        ~RecaptureScope();
        RecaptureScope(const RecaptureScope&) = delete;
        RecaptureScope& operator=(const RecaptureScope&) = delete;
    };
    class SpecializedSelectorsScope {
    public:
        SpecializedSelectorsScope();
        ~SpecializedSelectorsScope();
        SpecializedSelectorsScope(const SpecializedSelectorsScope&) = delete;
        SpecializedSelectorsScope& operator=(const SpecializedSelectorsScope&) = delete;
    private:
        bool previous;
    };
    static bool& specializedImageSelectors();
    friend class SampledReadScope;
    friend struct PendingView;
    friend struct PacketTimer;
    friend struct DriverTestAccess;
    void checkShaderHotReload();
    void stop();
    Driver();
    void rethrowFailure() const;
    void raiseIndirectFault();
    void checkStopping() const;
    std::uint32_t reserveEopFlip(const FlipInfo& info, std::uint32_t token);
    static bool& onWorkerThread();
    static void copyCommands(Submission& submission, const std::uint32_t* guest, std::size_t words);
    static void copyRewindTail(Submission& tail, const std::uint32_t* guest, std::size_t words, std::span<const Submission::RewindReturn> returns);
    static constexpr std::size_t MaximumSegmentDepth = 64;
    static bool copySegment(Submission& submission, const std::uint32_t* guest, std::size_t words, std::size_t& budget, std::size_t depth, const std::uint32_t* origin = nullptr);
    static bool copyLink(Submission& submission, const std::uint32_t* guest, std::size_t words, std::size_t& budget, std::size_t depth, const std::uint32_t*& chained, std::size_t& chainedWords, const std::uint32_t* origin);
    static void readRegisterLists(Submission& submission);
    bool settleStoresOver(std::uint32_t queue, std::uint64_t address, std::size_t bytes, std::uint64_t copiedAt, bool copiedUnderWrite);
    bool refreshIndirectSegment(Submission& submission, std::size_t index);
    void waitForFlipRoom(const Submission& submission);
    void waitForSubmissionRoom(std::unique_lock<std::mutex>& lock);
    bool holdFlipBehindWorker(const Submission& submission, bool cpuFlip);
    void holdFlipBehindWork(const std::shared_ptr<FlipWork>& earlier);
    static bool flipWorkDone(const std::shared_ptr<FlipWork>& work);
    bool awaitsTitle(std::uint64_t awaited) const;
    bool parkedOnTitle(std::optional<std::uint32_t> releasing = std::nullopt) const;
    bool submissionPaced() const;
    void noteAwaitingTitle(std::uint32_t queue, std::uint64_t awaited);
    void releaseFlipHold();
    void beginFlipReady(std::uint32_t handle);
    void endFlipReady(std::uint32_t handle);
    void finishFlipWork(const std::shared_ptr<FlipWork>& work, std::uint64_t workSerial);
    std::uint64_t submitFlipWork(std::uint32_t queue, SubmitCause cause);
    void waitFlipWork(std::uint64_t workSerial);
    static void waitRecordedWork(std::shared_ptr<VulkanDevice> localDevice, std::uint64_t workSerial);
    static void noteCensusCommands(Submission& submission);
    static QueueCensusSegment censusSegment(const Submission& submission);
    static void censusFailureReport() noexcept;
    void startQueueCensus();
    void runQueueCensus();
    void stopQueueCensus();
    void reportQueueCensus(const char* reason, bool failing);
    bool outputClosedSince(const Submission& submission, std::uint32_t handle) const;
    std::shared_ptr<IRenderingWait> captureWait(const Submission& submission, std::uint32_t handle, std::uint32_t index, bool late);
    void reserveOutputs(Submission& submission, bool late);
    void executeRewindTail(Submission& stalled);
    void executeCommandsAt(Submission& source, PerformanceTimer& timing, bool rewritten = false);
    bool executeRewrittenRoot(Submission& submission);
    bool rootRewritten(Submission& submission);
    bool queueBusy(std::uint32_t queue);
    void enqueue(Submission submission);
    void noteHeldAtSubmit(Submission& submission, std::size_t cursor);
    static void forgetUnfinishedWrites(QueueWorker& worker, const Submission& submission);
    static void forgetUnfinishedWrites(QueueWorker& worker, std::span<const std::uint64_t> labelWrites);
    static bool& completionDeferred();
    void deferCompletion(const Submission& submission);
    void submitOpenWork(const std::shared_ptr<SubmissionProgress>& progress, SubmitCause cause);
    void wakeQueueZeroForCompletions();
    void completeSubmission(std::uint64_t serial, std::uint64_t received, std::span<const std::uint64_t> labelWrites, const std::shared_ptr<SubmissionProgress>& progress, const std::shared_ptr<FlipWork>& flipWork);
    static bool waitFree(const Submission& submission);
    static bool endWaitFree(QueueWorker& worker, const Submission& submission);
    bool queue0Before(std::uint64_t received) const;
    bool waitFreeBefore(std::uint64_t received) const;
    bool orderReleased(std::uint32_t queue, std::uint64_t received) const;
    void noteWaitBlocked(std::uint32_t queue, std::uint64_t awaited, bool blocked);
    void reportPresents(double waitedMs, std::size_t inFlight);
    static bool stampValidate();
    static bool dataHits();
    static bool verifyDataHits();
    static std::vector<ShaderRecompiler::MemoryRegion> dispatchRegions(std::span<const ShaderRecompiler::MemoryRegion> memory, std::span<const ShaderRecompiler::MemoryRegion> captured, const PreparedShaderState::UserDataLink* linking);
    static bool pipelineDispatch();
    static std::size_t dispatchVariants();
    static bool insertCompare();
    static std::size_t dispatchCacheEntries();
    static std::uint64_t variantBytes(const DispatchVariant& variant);
    static std::uint64_t decodeBytes(const DrawDecode& decode);
    void acquireDecode(const std::shared_ptr<const DrawDecode>& decode);
    void releaseDecode(const std::shared_ptr<const DrawDecode>& decode);
    void accountVariant(const DispatchVariant& variant, bool added);
    void eraseDispatchEntry(std::unordered_map<std::uint64_t, std::shared_ptr<DispatchEntry>>::iterator it);
    void storeDispatchVariant(std::uint64_t key, std::shared_ptr<DispatchVariant> fresh, const std::shared_ptr<DispatchEntry>& missedEntry, std::shared_ptr<DispatchVariant>& attachVariant);
    void classifyDiffering(std::uint64_t program, std::uint64_t key, const DispatchVariant& old, const DispatchVariant& fresh, const ShaderRecompiler::ResourceCapture* capture, EntryCounters& counters);
    void reportDispatchCache(EntryCounters& counters);
    void lookupDispatch(std::uint64_t address, const Submission& submission, std::uint64_t key, bool noDispatchCache, bool traceCache, bool profile, std::span<const ShaderRecompiler::MemoryRegion> memory, DispatchPhaseTiming& phaseTiming, std::array<double, DriverPhaseCount>& phaseMs, std::shared_ptr<const ShaderRecompiler::RecompileResult>& compiledResult, std::shared_ptr<DispatchVariant>& keepVariant, std::vector<ShaderRecompiler::MemoryRegion>& captured, std::vector<std::uint32_t>& liveWords, bool& dataHit, bool& cached, bool& validated, std::shared_ptr<DispatchEntry>& missedEntry, bool& missedDiffering);
    void insertDispatch(std::uint64_t address, std::uint64_t key, bool noDispatchCache, bool profile, const std::shared_ptr<const ShaderSnapshot>& registeredShader, std::uint64_t forgetAtCapture, std::span<const ShaderRecompiler::MemoryRegion> memory, const std::shared_ptr<ShaderMemory>& shaderMemory, const std::vector<ShaderRecompiler::MemoryRegion>& captured, const std::shared_ptr<const ShaderRecompiler::ResourceCapture>& capture, const std::shared_ptr<const ShaderRecompiler::RecompileResult>& compiledResult, const std::shared_ptr<DispatchEntry>& missedEntry, bool missedDiffering, std::shared_ptr<DispatchVariant>& attachVariant, DispatchPhaseTiming& phaseTiming, const std::shared_ptr<const PreparedShaderState::UserDataLink>& linking = {}, std::uint64_t identity = 0, std::span<const std::uint32_t> userData = {});
    void dispatch(QueueState& queue, std::span<const std::uint32_t> packet, const Submission& submission, std::uint64_t indirectArguments = 0);
    void dispatchSplitTableCall(QueueState& queue, std::span<const std::uint32_t> packet, const Submission& submission, std::uint64_t indirectArguments, SplitTableCallParts& split, const ShaderRecompiler::RecompileRequest& request, std::span<const ShaderRecompiler::MemoryRegion> memory, std::uint64_t address, const ShaderRecompiler::ShaderComputeStageInfo& compute, const std::array<std::uint32_t, 3>& threadGroup, const std::shared_ptr<VulkanDevice>& localDevice);
    void verifyDataHit(const ShaderSnapshot& snapshot, std::size_t codeOffset, ShaderRecompiler::RecompileRequest request, std::span<const ShaderRecompiler::MemoryRegion> memory, std::uint64_t address, const DispatchVariant& variant, std::span<const std::uint32_t> liveWords, const ShaderRecompiler::RecompileResult& patched);
    static bool drawEntries();
    bool drawEntriesThisDraw();
    static std::atomic<std::uint64_t>& drawCacheUseful();
    static bool drawDataHits();
    static bool verifyDrawDataHits();
    static bool drawStageDataHits();
    static bool verifyDrawEntries();
    static bool registerKeyEnabled();
    static bool verifyDrawRecipe();
    static bool drawCacheIndirect();
    static bool drawCachePushWord();
    static bool verifyDrawPushWord();
    void chargeDrawEntry(DrawEntry& entry);
    void dischargeDrawEntry(DrawEntry& entry);
    void replaceDrawEntry(std::shared_ptr<DrawEntry>& entry, std::shared_ptr<DrawEntry> replacement);
    void promoteDrawEntry(std::shared_ptr<DrawEntry>& entry, std::span<const std::size_t> ranks, std::span<const std::shared_ptr<DispatchVariant>> matched);
    void trimDrawCache();
    void accountDrawVariant(const DispatchVariant& variant, bool added);
    bool insertDrawEntry(std::uint64_t key, std::vector<std::shared_ptr<DispatchVariant>>& fresh, std::shared_ptr<const DrawDecode> decode, std::uint64_t shape = 0, bool replaceShape = false);
    bool admitDrawKey(std::uint64_t key, std::uint64_t shape);
    void eraseDrawEntry(std::uint64_t key, const std::shared_ptr<DrawEntry>& expected);
    std::shared_ptr<const DrawRecipe> findDrawRecipe(std::uint64_t key, const std::vector<std::shared_ptr<DispatchVariant>>& stages, const std::shared_ptr<DrawEntry>& donor = nullptr);
    void attachDrawRecipe(std::uint64_t key, const std::vector<std::shared_ptr<DispatchVariant>>& stages, std::shared_ptr<const DrawRecipe> recipe, const std::shared_ptr<DrawEntry>& donor = nullptr);
    static bool traceDrawCache();
    static void traceInsert(std::unordered_set<std::uint64_t>& set, std::uint64_t key);
    void maybeReportDrawCache(bool profile);
    void reportDrawCache(DrawEntryCounters& counters, bool profile);
    std::string profileDrawCacheLines(const DrawEntryCounters& counters);
    static std::uint64_t drawRegisterKey(const QueueState& queue, const ShaderRegistry& registry, std::uint64_t deviceSerial, std::uint64_t* shape = nullptr, std::array<std::uint64_t, 5>* components = nullptr, const DrawRelocation* relocation = nullptr, std::uint64_t* alias = nullptr);
    void traceDrawKeyLookup(const std::array<std::uint64_t, 5>& components, bool cacheMiss);
    static std::uint64_t drawIdentityKey(const QueueState& queue, const ShaderRegistry& registry);
    static bool drawRelocationEnabled();
    static void patchForwardedWord(ShaderRecompiler::RecompileResult& result, std::uint32_t slot, std::uint32_t value);
    void learnPendingRelocation(std::uint64_t key);
    void learnPendingRelocation(const DrawRelocationPending& pending);
    void findRelocationDonor(const QueueState& queue, std::uint64_t alias, std::shared_ptr<DrawEntry>& donor, std::shared_ptr<const DrawDecode>& decode, std::vector<DrawUserPatch>& patches);
    static std::shared_ptr<DrawEntry> relocateDrawEntry(const std::shared_ptr<DrawEntry>& donor, std::span<const DrawUserPatch> patches, std::uint64_t& refused);
    void reportDrawRelocation();
    static bool dispatchRelocationEnabled();
    void learnDispatchRelocation(std::uint64_t identity, std::uint64_t key, const DispatchVariant& variant, std::span<const std::uint32_t> userData);
    void addDispatchDonor(std::uint64_t identity, std::uint64_t key, std::span<const std::uint32_t> userData);
    static std::shared_ptr<DispatchVariant> relocatedVariant(const DispatchVariant& donor, std::span<const DispatchUserMove> moves, std::span<const DispatchDescriptorMove> userDescriptors, std::span<const std::uint32_t> userData, DispatchRelocationCounters& counters);
    void relocateDispatchEntry(std::uint64_t identity, std::uint64_t key, std::span<const std::uint32_t> userData);
    void reportDispatchRelocation();
    static bool sameVertexInfo(const ShaderRecompiler::ShaderVertexStageInfo& a, const ShaderRecompiler::ShaderVertexStageInfo& b);
    static bool sameDecode(const DrawDecode& a, const DrawDecode& b);
    std::shared_ptr<DrawDecode> decodeDraw(const QueueState& queue, const Submission& submission, const Graphics::Context& context);
    void resolveDrawDecode(const QueueState& queue, const Submission& submission, const Graphics::Context& context, std::shared_ptr<const DrawDecode>& decode, bool registerKey, std::uint64_t drawKey, bool profile);
    void lookupDraw(const Submission& submission, const std::shared_ptr<VulkanDevice>& localDevice, const Graphics::State& graphics, const ShaderRecompiler::ShaderPixelStageInfo& pixel, const std::vector<DrawProgram>& programs, const std::vector<ShaderRecompiler::ProgramRole>& roles, const std::vector<std::optional<ShaderRecompiler::ShaderVertexStageInfo>>& vertexInfos, bool useDrawEntries, bool registerKey, bool profile, std::uint64_t& drawKey, std::shared_ptr<DrawEntry>& entry, std::vector<std::shared_ptr<DispatchVariant>>& matched, std::vector<std::vector<ShaderRecompiler::MemoryRegion>>& matchedRegions, bool& drawHit, bool& verifyHit, DrawPhaseTiming& phaseTiming, std::array<double, DrawDriverPhaseCount>& phaseMs, const std::shared_ptr<DrawEntry>& dataEntry, DrawDataCandidates& dataCandidates, std::vector<StageDataHit>& stageData);
    std::shared_ptr<const ShaderRecompiler::RecompileResult> materializeDrawStage(std::size_t i, std::uint32_t pushOffset, const QueueState& queue, const Submission& submission, std::size_t packetOffset, std::uint64_t traceToken, const std::vector<DrawProgram>& programs, const Graphics::State& graphics, const ShaderRecompiler::ShaderPixelStageInfo& pixel, const std::vector<std::optional<ShaderRecompiler::ShaderVertexStageInfo>>& vertexInfos, std::vector<ShaderRecompiler::MemoryRegion>& memory, const std::vector<ShaderRecompiler::LinkedProgram>& linked, const Pm4::DrawParameters& drawParameters, const std::shared_ptr<VulkanDevice>& localDevice, ShaderMemory& shaderMemory, std::vector<StageCapture>& stageCaptures, std::vector<bool>& recompiled, bool drawHit, const std::vector<std::shared_ptr<DispatchVariant>>& matched, const std::vector<std::vector<ShaderRecompiler::MemoryRegion>>& matchedRegions, bool profile, std::uint64_t dumpTarget, std::uint64_t dumpSlot1, std::uint64_t& captures, DrawPhaseTiming& phaseTiming, std::array<double, DrawDriverPhaseCount>& phaseMs, std::string& rejected, const std::optional<ShaderRecompiler::MeshBarycentricLayout>& meshBarycentrics, MeshLayerLocation meshLayerLocation, bool emulateBarycentrics = false);
    static void recordStageDataPositions(DispatchVariant& variant, const ShaderRecompiler::ResourceCapture& capture, const std::vector<Graphics::DecodeRead>& decodeReads);
    void cacheDrawStages(bool useDrawEntries, bool drawHit, const Pm4::DrawParameters& drawParameters, const std::optional<Graphics::IndirectDrawPath>& indirectCpu, const std::vector<DrawProgram>& programs, const std::vector<StageCapture>& stageCaptures, const std::vector<std::optional<ShaderRecompiler::ShaderVertexStageInfo>>& vertexInfos, const std::vector<std::vector<Graphics::DecodeRead>>& decodeReads, bool verifyHit, const std::vector<std::shared_ptr<DispatchVariant>>& matched, const std::vector<StageDataHit>& stageData, std::vector<std::shared_ptr<DispatchVariant>>& fresh, std::uint64_t drawKey, bool registerKey, const std::shared_ptr<const DrawDecode>& decode, DrawPhaseTiming& phaseTiming, const std::vector<bool>& reused, const std::shared_ptr<DrawEntry>& entry, std::uint64_t shapeKey, bool shapeNeedsEntry = false);
    static bool drawPrecheck();
    static PrecheckMemoCounts precheckMemoCounts();
    static void resetPrecheckMemo();
    std::optional<DrawVerdict> precheckDraw(QueueState& queue, const Submission& submission, std::size_t packetOffset, std::span<const std::uint32_t> packet, const Pm4::DrawParameters& drawParameters, std::string& rejected, bool& traceIndirect);
    static std::uint32_t drawUserWord(const DrawProgram& program, std::int32_t sgpr);
    DrawVerdict draw(QueueState& queue, std::span<const std::uint32_t> packet, const Submission& submission, std::size_t packetOffset, std::string& rejected, DrawSplit& split);
    DrawVerdict drawLateTestMergeSplit(QueueState& queue, std::span<const std::uint32_t> packet, const Submission& submission, std::size_t packetOffset, const DrawSplit& split, std::string& rejected);
    void resolveDrawStages(DrawTail& tail);
    DrawVerdict finishDraw(DrawTail& tail, PerformanceTimer& timing);
    void restartFinishedDraw(DrawTail& tail);
    void addDriverPhases(DispatchClass which, const std::array<double, DriverPhaseCount>& ms, bool hit, bool validated);
    static PendingDispatchPhases& pendingDispatchPhases();
    static std::chrono::steady_clock::time_point& packetStartedAt();
    static PendingDrawPhases& pendingDrawPhases();
    void addDrawPhases(const std::array<double, DrawDriverPhaseCount>& ms, bool drawn, std::uint64_t captures);
    void addFinisherDrawPhases(const std::array<double, DrawDriverPhaseCount>& ms, bool drawn, std::uint64_t captures, double queueMs);
    std::uint64_t issueLabelStore(std::uint32_t queue, std::uint64_t address, std::size_t bytes);
    void noteLabelStore(std::uint64_t address, std::span<const std::byte> bytes, std::uint64_t stamp, std::uint32_t queue, bool ordered = true, std::uint64_t issued = 0);
    void noteLabelPass(std::span<const std::uint32_t> packet, std::uint32_t queue);
    void noteLabelIssue(std::span<const std::uint32_t> packet, std::uint32_t queue);
    void retireLabelTakes(std::uint32_t queue, std::uint64_t received);
    bool findWaitProducer(std::uint64_t address, std::size_t bytes, std::uint64_t& token);
    bool storedSince(std::span<const std::uint32_t> packet, std::uint64_t address, std::size_t bytes, std::uint64_t received, std::uint32_t queue, std::uint32_t* writer = nullptr);
    static void traceLabel(std::span<const std::uint32_t> packet, std::uint32_t queue);
    static std::array<WriteRecord, 16384>& writeHistory();
    static AgcDriver::Mutex& writeHistoryMutex();
    static std::size_t& writeCursor();
    static void dumpPackets(std::span<const std::uint32_t> commands, std::uint32_t queue, const std::uint32_t* guest = nullptr);
    static void validate(const Submission& submission, const std::uint32_t* guest = nullptr, bool report = true);
    static bool matchesFillKernel(std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, const ShaderRecompiler::ShaderComputeStageInfo& compute);
    static bool fillClearEnabled();
    static bool fillClearExactOnly();
    static void fillClearCount(const Graphics::StorageTexture::FillCoverage& coverage, std::size_t bytes, std::span<const std::uint32_t, 4> pattern, std::size_t discarded, bool cleared, const char* refusal);
    void storeBufferFill(std::uint32_t queueId, std::uint64_t base, std::size_t bytes, const std::array<std::uint32_t, 4>& pattern, const std::shared_ptr<VulkanDevice>& localDevice, bool memoryValueFill, bool noteMetadata);
    bool fillBuffer(QueueState& queue, std::uint32_t queueId, std::span<const std::uint32_t> packet, std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, const ShaderRecompiler::ShaderComputeStageInfo& compute, const std::shared_ptr<VulkanDevice>& localDevice);
    static bool matchesCopyKernel(std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, const ShaderRecompiler::ShaderComputeStageInfo& compute);
    static void countCopy(int path, std::size_t bytes, std::chrono::steady_clock::time_point started, std::chrono::steady_clock::time_point locked, const VulkanDevice::CopyOutcome* outcome = nullptr);
    void noteCopyWriter(std::uint64_t program, std::uint64_t begin, std::uint64_t end, std::uint32_t queue, std::span<const std::byte> value = {}, std::uint64_t generation = 0);
    static bool copyKnownValues();
    static bool storedKnownValues();
    static bool knownValueVerify();
    bool copyBuffer(QueueState& queue, std::uint32_t queueId, std::span<const std::uint32_t> packet, std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, const ShaderRecompiler::ShaderComputeStageInfo& compute, const std::shared_ptr<VulkanDevice>& localDevice, std::uint64_t programAddress);
    void traceCopyRefused(const VulkanDevice::CopyOutcome& outcome, std::uint64_t source, std::uint64_t destination, std::size_t bytes, const std::shared_ptr<VulkanDevice>& localDevice);
    static bool traceCopy();
    void traceCopyPending(const char* what, std::uint64_t address, std::size_t bytes, std::uint64_t source, std::uint64_t destination, std::size_t copyBytes, const std::shared_ptr<VulkanDevice>& localDevice);
    static void countIndirect(int path, double readMs);
    static void noteColdIndirectSkip(std::uint64_t address, std::size_t words, std::uint64_t arguments, const std::array<std::uint32_t, 3>& counts);
    static int indirectArgumentsPath(std::span<const std::uint32_t> packet, std::uint64_t arguments);
    enum class IndirectDispatchResult { DispatchPath, SkippedEmpty };
    IndirectDispatchResult dispatchIndirect(QueueState& queue, std::span<const std::uint32_t> packet, const Submission& submission);
    void stopOverLimit(QueueState& queue, const std::array<std::uint32_t, 5>& counts, std::uint64_t arguments, const Submission& submission);
    enum class AheadArguments { None, Matched, Differed };
    struct IndirectSource {
        std::uint64_t arguments = 0;
        int path = IndirectGpu;
        std::uint32_t queue = 0;
        AheadArguments ahead = AheadArguments::None;
    };
    static IndirectSource& indirectSource();
    static std::string describeIndirectSource();
    std::array<std::uint32_t, 5> readDispatchArguments(std::uint32_t queue, std::uint64_t arguments, std::uint32_t initiator);
    static bool sampledRead();
    static void setSampledRead(bool sampled);
    static bool writeEvidenceEnabled();
    static bool writerKeyedEvidence();
    static bool foreignWriters();
    static bool observationGuard();
    static bool siteSampling();
    static std::uint64_t hookWaits();
    static ShaderMemory::HookWaitCounter hookWaitCounter();
    static bool validateSkipEnabled();
    static bool vouchedValidation();
    static bool validateLegacy();
    static bool gateRetry();
    static bool validateSkipVerify();
    static std::uint32_t writeEvidenceAfter();
    static std::uint32_t writeEvidenceSampleEvery();
    static std::uint64_t writeEvidenceMaxBytes();
    static bool traceCapSync();
    void observeDword(std::uint64_t address, bool unchanged);
    void observeRange(std::uint64_t address, std::span<const std::byte> before);
    static void observePendingWrite(std::uint64_t address, bool unchanged);
    static bool knownValueCurrent(const WrittenBuffer& writer);
    ShaderMemory::PendingWrite classifyPendingWrite(std::uint64_t address, std::size_t bytes, std::uint64_t ValidateCounters::*& reason, const PendingView& pending, std::span<std::byte> known = {});
    static ShaderMemory::PendingWrite queryPendingWrite(std::uint64_t address, std::size_t bytes, std::span<std::byte> known);
    template<typename TVisit>
    static void forEachWrittenBuffer(const ShaderRecompiler::RecompileResult& compiled, TVisit&& visit);
    void noteWrittenBuffers(std::uint64_t program, std::uint32_t queue, const ShaderRecompiler::RecompileResult& compiled);
    static void appendWrittenRanges(const ShaderRecompiler::RecompileResult& compiled, std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges);
    void noteForeignWriter(std::uint64_t begin, std::uint64_t end, std::uint32_t queue);
    void noteDrawWriters(std::span<const Graphics::CompiledShader> stages, std::uint32_t queue);
    static std::vector<std::pair<std::uint64_t, std::uint64_t>> drawWriteRanges(const Graphics::State& graphics, std::span<const Graphics::CompiledShader> stages);
    void commitDraw(std::shared_ptr<VulkanDevice> localDevice, std::uint32_t queue, const Graphics::State& graphics, const Pm4::DrawParameters& drawParameters, std::span<const Graphics::CompiledShader> stages, std::span<const Graphics::GuestMemorySnapshot> snapshots, const std::shared_ptr<const DrawRecipe>& recipe, const std::vector<std::shared_ptr<DispatchVariant>>& recipeStages, std::uint64_t drawKey, const std::shared_ptr<DrawEntry>& recipeDonor, VulkanDevice::DrawTraceContext trace = {}, std::uint64_t shape = 0, const Graphics::PreparedDraw* prepared = nullptr, std::optional<std::uint64_t> borderColorTable = std::nullopt, bool allowIndexWait = false, bool pipelineRequested = false);
    bool thinDraw(QueueState& queue, const Submission& submission, std::span<const std::uint32_t> packet, const Pm4::DrawParameters& draw, const std::shared_ptr<VulkanDevice>& localDevice, std::uint64_t& thinKey, std::uint64_t& thinShape, std::shared_ptr<const ThinDrawWordsJob>& thinJob);
    std::shared_ptr<ThinTask> thinPrepare(QueueState& queue, const Submission& submission, std::span<const std::uint32_t> packet, const Pm4::DrawParameters& draw, const std::shared_ptr<VulkanDevice>& localDevice, std::uint64_t& thinShape, bool decodeNow = false);
    bool runAheadDispatch(QueueState& queue, const Submission& submission, std::span<const std::uint32_t> packet, std::size_t packetOffset, std::shared_ptr<ThinTask> task);
    void runAheadRetire(QueueState& queue, const Submission& submission, bool all);
    void runAheadDrain(QueueState& queue, const Submission& submission);
    void runAheadDiscard();
    bool runAheadPending() const { return runAheadUsed.load(std::memory_order_relaxed) && runAheadPendingState(); }
    bool runAheadPendingState() const;
    std::atomic<bool> runAheadUsed{false};
    static bool RunAheadEnabled();
    static bool RunAheadSafePacket(std::uint32_t opcode);
    struct ForcedThin {
        std::uint64_t key = 0;
        std::uint64_t shape = 0;
        std::shared_ptr<const ThinDrawWordsJob> job;
    };
    std::optional<ForcedThin> forcedThin;
    bool thinFinish(const ThinTask& task, ThinResult& result, std::shared_ptr<const ThinDrawWordsJob>& thinJob);
    bool thinFinishOutcome(const ThinTask& task, ThinResult& result, std::shared_ptr<const ThinDrawWordsJob>& thinJob);
    void commitThinDraw(std::shared_ptr<VulkanDevice> localDevice, std::uint32_t queue, ThinDrawEntry& entry, const Pm4::DrawParameters& draw, const ThinDrawWordsJob& job, std::optional<std::uint64_t> borderColorTable);
    static void registerThinShape(std::uint64_t key, std::span<const DrawProgram> programs, std::span<const StageCapture> captures, std::span<const std::optional<ShaderRecompiler::ShaderVertexStageInfo>> vertexInfos);
    static void registerThinEntry(std::uint64_t key, const std::shared_ptr<const DrawRecipe>& recipe, const Graphics::State& graphics, std::span<const Graphics::CompiledShader> stages, const ThinDrawWordsJob* job);
    bool labelPacketQueues(std::span<const std::uint32_t> packet, std::uint32_t opcode);
    bool enqueueLabelPacket(std::span<const std::uint32_t> packet, std::uint32_t opcode, std::uint32_t queue, std::optional<std::uint32_t> interrupt);
    bool copyOnGpuBehindPendingSource(const Pm4::MemoryCopy& copy, std::uint32_t queue);
    static std::vector<std::byte> knownCopySource(const Pm4::MemoryCopy& copy);
    bool enqueueDmaPacket(std::span<const std::uint32_t> packet, std::uint32_t opcode, std::uint32_t queue, const QueueState& state);
    bool enqueueSampleDumpPacket(std::span<const std::uint32_t> packet, std::uint32_t opcode, std::uint32_t queue, std::uint32_t blocks);
    bool enqueueConstantRamDump(std::span<const std::uint32_t> packet, std::uint32_t opcode, std::uint32_t queue, const QueueState& state);
    void commitStore(std::uint32_t queue, std::uint64_t address, std::span<const std::byte> bytes, std::uint64_t issued = 0);
    void commitLabel(std::uint32_t queue, std::uint64_t issued, std::uint32_t opcode, std::uint64_t address, std::span<const std::byte> bytes, std::size_t width, std::optional<std::uint32_t> interrupt);
    void submitDueAfterCommit(VulkanDevice* localDevice);
    std::optional<WrittenBuffer> newestWriterLocked(std::uint64_t begin, std::uint64_t end) const;
    std::optional<WrittenBuffer> newestWriter(std::uint64_t begin, std::uint64_t end);
    std::string describeWriters(std::uint64_t begin, std::uint64_t end);
    static std::string describeSelf(const ShaderRecompiler::RecompileResult& compiled, std::uint64_t begin, std::uint64_t end);
    static bool traceBudget();
    void traceCapture(const char* what, std::uint64_t program, std::uint32_t queue, std::span<const ShaderRecompiler::MemoryRegion> regions, double waitedMs);
    void reportValidation(ValidateCounters& counters);
    bool captureStable(std::span<const ShaderRecompiler::MemoryRegion> captured);
    bool validateCaptured(std::uint64_t program, std::uint32_t queue, std::span<const ShaderRecompiler::MemoryRegion> captured, const ShaderRecompiler::RecompileResult& compiled, bool inPlace, const PendingView& view, bool* unmapped = nullptr, std::optional<SampledReadScope>* sampling = nullptr, const DataMask* data = nullptr, std::span<const VouchedRegions> vouched = {});
    static void appendEntryRegions(const DispatchVariant& variant, std::vector<ShaderRecompiler::MemoryRegion>& regions, const std::vector<std::uint32_t>* words = nullptr);
    static void writeDataWords(ShaderRecompiler::RecompileResult& result, const DispatchVariant& variant, const std::vector<std::uint32_t>& words);
    static std::shared_ptr<const ShaderRecompiler::RecompileResult> patchDataWords(const DispatchVariant& variant, const std::vector<std::uint32_t>& words);
    bool syncPendingRuns(std::uint64_t program, std::uint32_t queue, const ShaderRecompiler::RecompileResult& compiled, std::span<const ShaderRecompiler::MemoryRegion> regions, std::uint64_t& synced, PendingView& pending, std::optional<SampledReadScope>& sampling, std::span<const VouchedRegions> skipped = {}, const PreparedShaderState::UserDataLink* linking = nullptr);
    EntryOutcome validateVariant(std::uint64_t program, std::uint32_t queue, const DispatchVariant& variant, std::span<const ShaderRecompiler::MemoryRegion> regions, std::uint64_t& imagesFlushed, std::uint64_t& runsSynced, std::optional<SampledReadScope>& sampling, std::vector<std::pair<std::uint32_t, std::uint32_t>>* live = nullptr);
    static int waitTimeoutMs();
    static bool pollReapAll();
    static bool pollTryEach();
    static bool traceLateLabels();
    void waitMemory(std::span<const std::uint32_t> packet, std::uint32_t queue, const PacketHistory& context, std::uint64_t received, bool heldAtSubmit, bool requireMemory = false, std::span<const std::uint32_t> following = {});
    void waitSemaphore(std::span<const std::uint32_t> packet, std::uint32_t queue);
    void parkOnSemaphore(std::span<const std::uint32_t> packet, std::uint32_t queue);
    struct PendingWait {
        std::array<std::uint32_t, 9> words;
        std::size_t count;
        std::uint64_t received;
        bool landed = false;
    };
    static std::vector<PendingWait>& pendingWaits();
    static void notePendingWait(std::span<const std::uint32_t> packet, std::uint64_t received);
    static void dropSatisfiedWaits(std::uint64_t awaited);
    static bool unsatisfiedWaitPending();
    void landPendingWaits(std::uint32_t queue);
    struct ResolvedDispatch {
        std::uint64_t address = 0, key = 0, indirectArguments = 0, forgetAtCapture = 0, identity = 0;
        std::vector<std::uint32_t> userData;
        std::array<std::uint32_t, 5> packet{};
        std::shared_ptr<const ShaderSnapshot> registeredShader;
        std::shared_ptr<const ShaderRecompiler::RecompileResult> compiledResult;
        std::shared_ptr<DispatchVariant> keepVariant, attachVariant;
        std::shared_ptr<DispatchEntry> missedEntry;
        std::shared_ptr<ShaderMemory> shaderMemory;
        std::shared_ptr<const PreparedShaderState::UserDataLink> linking;
        std::vector<ShaderRecompiler::MemoryRegion> captured;
        std::vector<std::uint32_t> liveWords;
        std::shared_ptr<const ShaderRecompiler::ResourceCapture> capture;
        bool dataHit = false, cached = false, validated = false, missedDiffering = false, noDispatchCache = false;
        std::chrono::steady_clock::time_point resolvedAt{};
    };
    struct GroupCaptureStats {
        std::uint64_t runs = 0, resolved = 0, resolvedHits = 0, adopted = 0, addressMismatches = 0, keyMismatches = 0, memoryMismatches = 0, failures = 0, stale = 0, labelOverlaps = 0, writtenBefore = 0, unknownWrites = 0, deviceRejects = 0, argumentMismatches = 0;
        double resolveMs = 0, resolveMaxMs = 0, ageMs = 0, ageMaxMs = 0;
        std::chrono::steady_clock::time_point reported = std::chrono::steady_clock::now();
    };
    static std::map<std::size_t, ResolvedDispatch>& resolvedAhead();
    static std::size_t& skippedEmptyIndirectEnd();
    static GroupCaptureStats& groupCaptureStats();
    static std::size_t& currentPacketOffset();
    static bool& resolvingAhead();
    static bool& gateOpened();
    void resolveGroupAhead(const Submission& submission, const QueueState& live, std::size_t from, bool gateOpen);
    static void clearResolvedAhead();
    static void reportGroupCapture(std::uint32_t queue);
    static PollStats& pollStats();
    static WaitOutcomes& waitOutcomes();
    static Graphics::Recorder::LateStatistics& lateCountsSeen();
    static EpochBumps& epochBumps();
    static void bumpEpoch(std::uint64_t EpochBumps::*counter);
    static void bumpEpochSince(std::uint64_t EpochBumps::*counter, std::uint64_t since);
    static void raiseEpochSince(std::uint64_t since);
    static void publishReadPoint();
    static std::uint32_t& epochQueue();
    static std::uint64_t queueEpochSince(std::uint32_t queue);
    std::uint64_t storeOrderingSince(std::span<const std::uint32_t> packet, std::uint64_t address, std::size_t bytes, std::uint64_t received, std::uint32_t queue);
    static void bumpWaitEpoch(std::uint64_t address, std::size_t bytes, std::uint64_t since = 0);
    static std::chrono::steady_clock::time_point& lastEpochBump();
    static std::deque<const std::uint32_t*>& releasedTails();
    void noteReleasedTails(const Submission& submission);
    static bool packetEpoch();
    static bool labelTryEachPacket();
    static std::chrono::microseconds labelFlushDeadline();
    static std::chrono::microseconds labelIdleDeadline();
    static std::chrono::microseconds labelIdleFallbackDeadline();
    static std::chrono::microseconds labelFlushBusyDeadline();
    static bool labelFlushDue();
    static std::chrono::microseconds labelTrappedDeadline();
    static bool pendingLabelDue(std::chrono::steady_clock::time_point now, std::chrono::microseconds deadline);
    static bool completionsPending();
    static bool reapEachPacket();
    static std::uint64_t batchCap();
    static std::uint64_t batchIdleCap();
    static bool submitIfGpuIdle(VulkanDevice& localDevice, bool draws);
    bool submitStrandedWork(VulkanDevice& localDevice);
    void recordDeferredLabels(VulkanDevice* localDevice, std::uint32_t queue);
    bool recordLabelsForPacket(VulkanDevice* localDevice, std::uint32_t queue);
    void recordQueuedLabelsBeforeRead(std::uint32_t queue);
    bool recordQueuedLabelsAfterCapture(std::uint32_t queue, std::span<const ShaderRecompiler::MemoryRegion> regions);
    static void runCaptureCheckHook();
    static void runDrawEntryHook();
    static bool capturedCurrent(std::span<const ShaderRecompiler::MemoryRegion> captured, const ShaderSnapshot& code, const PreparedShaderState::UserDataLink* linking);
    static bool capturedMemoryChanged(std::span<const ShaderRecompiler::MemoryRegion> regions, std::span<Graphics::GuestMemorySnapshot> compared, const PreparedShaderState::UserDataLink* linking, bool required);
    void noteQueuedLabels(std::uint32_t queue);
    void recordQueuedLabelsByTry(std::uint32_t queue, std::atomic<std::uint64_t>& counter);
    static void recordQueuedLabelsFromHook();
    void flushBetweenPackets(std::uint32_t queue, std::uint32_t header, bool labelPacket);
    bool preparePacketMemory(const Submission& submission, QueueState& queue, std::span<const std::uint32_t> packet, std::uint32_t header, std::uint32_t opcode, std::optional<std::uint32_t> interrupt, bool& wroteOnGpu, bool& endOfPipeInterrupt, bool& interruptDeferred, bool& drawPacket, bool& sampleDump);
    void dumpSampleCounters(std::uint64_t address, std::uint32_t blocks);
    template <typename TWork>
    static void timed(double WorkerProfile::*bucket, TWork&& work);
    FrameTiming* frameTiming();
    FrameTiming* includeTimingSubmission(const Submission& submission, bool firstSegment);
    void execute(Submission& submission);
    void deliverGuestEopInterrupt(std::uint32_t queue, std::uint32_t context);
    static std::optional<std::uint32_t> releaseInterrupt(std::span<const std::uint32_t> packet, std::uint32_t opcode, bool carriesFlip);
    void markCompleted(std::uint64_t serial);
    void waitVulkanIdle();
    static const std::atomic<std::uint64_t>*& workerQueued();
    static std::atomic<std::uint64_t>*& workerPacket();
    void reapCompletionLabels();
    void run(std::uint32_t id) noexcept;

    std::mutex mutex;
    AgcDriver::Mutex shutdownMutex;
    std::condition_variable changed;

    std::map<std::uint32_t, QueueWorker> workers;
    std::atomic<std::uint64_t> frameSerial{0};
    std::shared_ptr<FrameTiming> pendingFrameTiming;

    std::atomic<std::uint64_t> flipsCounted{0};
    std::atomic<std::uint64_t> rewindTailFlips{0};
    struct AwaitedSlot {
        std::atomic<std::uint64_t> address{0};
        std::atomic<std::uint64_t> reference{0};
        std::atomic<std::uint64_t> mask{0};
        std::atomic<std::uint64_t> shape{0};
        std::atomic<std::uint64_t> generation{0};
    };
    struct AwaitedFields {
        std::uint64_t address;
        std::uint64_t reference;
        std::uint64_t mask;
        std::uint64_t shape;
        std::uint64_t generation;
    };
    static std::optional<AwaitedFields> readAwaited(const AwaitedSlot& slot, std::uint64_t awaited);
    static bool awaitedUnchanged(const AwaitedSlot& slot, const AwaitedFields& fields);
    static bool awaitedSatisfied(const AwaitedFields& fields);
    std::array<AwaitedSlot, SubmissionQueueEnd - 0x20 + 1> awaitedSlots{};
    std::atomic<bool> tracksTails{false};
    std::mutex tailsMutex;
    std::vector<std::pair<std::uint32_t, const std::uint32_t*>> unreadTails;
    void noteTailRead(const std::uint32_t* read, std::uint32_t queue, const std::uint32_t* next);
    static std::optional<AwaitedFields> blockedOn(const AwaitedSlot& slot, std::uint64_t awaited);
    static bool stillAwaited(const AwaitedSlot& slot, std::uint64_t awaited);
    using HeldSlot = std::pair<const AwaitedSlot*, AwaitedFields>;
    bool slotsHeldStill(std::span<const HeldSlot> held) const;
    void noteWaitFields(std::uint32_t queue, std::span<const std::uint32_t> packet);
    void noteRewindWaitFields(std::uint32_t queue);
    std::atomic<bool> captureHold{false};
    std::atomic<std::uint64_t> flipSerial{0};
    std::atomic<std::uint64_t> flipBatchesUnsignaled{0};

    alignas(64) std::atomic<int> packetsInFlight{0};
    std::atomic<std::uint64_t> packetsDone{0};

    std::atomic<std::uint64_t> eventSerial{0};
    alignas(64) std::shared_ptr<ShaderRegistry> shaders = std::make_shared<ShaderRegistry>();

    std::unordered_map<std::uint64_t, std::shared_ptr<DispatchEntry>> dispatchCache;

    std::list<std::uint64_t> dispatchOrder;
    AgcDriver::Mutex dispatchCacheMutex;
    AgcDriver::Mutex splitTableCallMutex;
    std::unordered_map<std::uint64_t, std::vector<DispatchDonor>> dispatchDonors;
    DispatchRelocationCounters dispatchRelocationCounters;
    std::uint64_t dispatchCacheHits = 0;
    std::uint64_t dispatchCacheEvictions = 0;

    std::uint64_t dispatchCacheVariants = 0;
    std::uint64_t dispatchCacheVariantBytes = 0;
    std::unordered_map<const ShaderRecompiler::RecompileResult*, std::size_t> dispatchCacheResultReferences;
    CapturedChunkTable dispatchCacheChunks;

    EntryCounters entryCounters;

    std::atomic<std::uint64_t> dataPendingMisses{0};

    std::unordered_map<std::uint64_t, std::deque<std::uint64_t>> priorValueSets;

    std::unordered_map<std::uint64_t, std::shared_ptr<DrawEntry>> drawCache;
    std::unordered_map<const ShaderRecompiler::RecompileResult*, std::size_t> drawCacheResultReferences;
    std::unordered_map<const DrawDecode*, std::size_t> drawCacheDecodeReferences;
    CapturedChunkTable drawCacheChunks;
    std::unordered_map<std::uint64_t, std::uint64_t> drawShapes;
    std::unordered_set<std::uint64_t> traceShapes, traceKeysSeen, traceKeysEvicted;
    std::list<std::uint64_t> drawOrder;
    std::unordered_map<std::uint64_t, std::shared_ptr<const DrawRelocation>> drawRelocations;
    std::unordered_map<std::uint64_t, std::uint64_t> drawAliases;
    std::unordered_map<std::uint64_t, DrawRelocationPending> drawRelocationsPending;
    std::unordered_map<std::uint64_t, DrawRelocationTrial> drawRelocationTrials;
    DrawRelocationCounters drawRelocationCounters;
    AgcDriver::Mutex drawCacheMutex;
    std::uint64_t drawCacheHits = 0, drawCacheEvictions = 0, drawCacheVariants = 0, drawCacheVariantBytes = 0;
    std::optional<DrawKeySightings> drawKeySightings;
    std::optional<DrawKeySightings> drawShapeSightings;
    std::uint64_t drawCacheByteEvictions = 0;

    DrawEntryCounters drawEntryCounters;

    AgcDriver::Mutex driverPhasesMutex;
    std::array<DriverPhaseTotals, DispatchClassCount> driverPhaseTotals{};
    std::chrono::steady_clock::time_point driverPhasesReport = std::chrono::steady_clock::now();

    AgcDriver::Mutex drawPhasesMutex;
    DrawPhaseTotals drawPhaseTotals;

    std::map<std::uint32_t, QueueState> queues;
    std::map<std::uint32_t, std::shared_ptr<IVideoOutput>> outputs;
    struct EopFlip {
        FlipInfo info;
        std::shared_ptr<IFlipRequest> request;
    };
    std::map<std::uint32_t, EopFlip> eopFlips;
    std::uint32_t nextEopToken = EopFlipTokenBase;
    struct ReopenExemption {
        std::uint32_t flipHandle = 0;
        std::uint64_t address = 0;
        std::size_t bytes = 0;
        bool passed = false;
    };
    std::map<std::uint64_t, ReopenExemption> reopenExemptions;
    static std::optional<ReopenExemption> reopenExemptionOf(const Submission& submission);
    DevicePointer device;

    AgcDriver::Mutex labelStoresMutex;
    std::unordered_map<std::uint64_t, std::array<LabelStore, LabelStoreHistory>> labelStores;
    LabelTakes labelTakes;

    std::vector<std::shared_ptr<VulkanDevice>> replacedDevices;
    std::stop_token shutdownToken = LibcShutdownToken_nid_postfix();
    DeviceUseGate deviceReplacement;
    std::atomic<IPacketObserver*> packetObserver{nullptr};
    std::uint64_t accepted = 0;
    std::uint64_t completed = 0;
    std::uint64_t queue0ExecutingSerial = 0;
    std::set<std::uint64_t> queue0Deferred;
    SubmissionRoom submissionRoom;
    std::set<std::uint64_t> completedOutOfOrder;
    std::exception_ptr failure;

    std::atomic<bool> failed{false};
    std::atomic<bool> stopping{false};
    bool stopped = false;
    bool resetGraphics = false;

    std::uint32_t idleWaiters = 0;
    std::uint64_t queue0Executing = 0;
    std::deque<std::uint64_t> queue0Uncommitted;
    std::atomic<std::uint32_t> orderHolders{0};
    std::atomic<std::uint32_t> runningWorkers{0};
    std::atomic<std::uint64_t> idleEpoch{0};
    std::atomic<std::uint64_t> queue0Awaited{0};
    std::atomic<std::uint32_t> flipsAhead{0};
    std::map<std::uint32_t, std::uint32_t> flipsReadying;
    std::atomic<std::uint32_t> flipHolders{0};
    std::shared_ptr<FlipWork> lastFlipWork;
    std::atomic<bool> queue0AwaitsTitle{false};
    std::once_flag censusStarted;
    std::thread censusThread;
    std::mutex censusMutex;
    std::condition_variable censusChanged;
    bool censusStopping = false;

    std::atomic<std::uint64_t> evidenceReads{0};
    std::atomic<std::uint64_t> evidenceValidations{0};
    std::atomic<std::uint64_t> dispatchesAdoptedAhead{0};
    std::atomic<std::uint64_t> dispatchesRejectedAhead{0};
    std::atomic<void (*)()> aheadAdoptHook{nullptr};

    AgcDriver::Mutex writtenBuffersMutex;
    WrittenBufferIndex writtenBuffers;
    std::uint64_t writtenBufferSerial = 0;
    std::unordered_map<std::uint64_t, DwordEvidence> dwordEvidence;
    std::atomic<std::uint64_t> observedUnchanged{0};
    std::atomic<std::uint64_t> observedChanged{0};

    std::atomic<std::uint64_t> observationsNoWait{0};
    std::atomic<std::uint64_t> observationsNotReached{0};

    AgcDriver::Mutex validateMutex;
    ValidateCounters validateCounters;

};

}

#endif
