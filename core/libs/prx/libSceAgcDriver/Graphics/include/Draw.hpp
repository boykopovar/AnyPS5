#include <string>
#include <optional>
#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_DRAW_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_DRAW_HPP

#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Execution/include/Recipe.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

namespace AgcDriver::Graphics {

struct VkDrawCounts {
    std::uint64_t direct = 0;
    std::uint64_t indexed = 0;
    std::uint64_t indirect = 0;
    std::uint64_t mesh = 0;
};
VkDrawCounts TakeVkDrawCounts();

struct HostImport;

struct DrawTraceContext {
    std::uint64_t token = 0;
    std::uint64_t submission = 0;
    std::uint32_t queue = 0;
    std::size_t offset = 0;
    std::uint64_t target = 0;
};

enum class DrawResult { Handled, NeedsIndividualRecords };

// `recipe`, when given, receives the DrawRecipe a recorded, cacheable, reusable, non-indirect draw
// built for its draw-cache entry (design_cpu_final M8; null otherwise, and always under
// APS5_NO_DRAW_RECIPE=1).
struct PreparedDraw;
struct PreparedDrawRelease {
    void operator()(PreparedDraw* prepared) const noexcept;
};
using PreparedDrawPtr = std::unique_ptr<PreparedDraw, PreparedDrawRelease>;
PreparedDrawPtr PrepareDraw(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, bool plan);
struct PreparedDrawCounts {
    std::uint64_t prepared = 0;
    std::uint64_t planned = 0;
    std::uint64_t failed = 0;
    std::uint64_t planNs = 0;
    std::uint64_t used = 0;
    std::uint64_t otherDevice = 0;
    std::uint64_t inlinePlans = 0;
    std::uint64_t inlinePlanNs = 0;
};
PreparedDrawCounts TakePreparedDrawCounts();
struct DrawPlanVerifyCounts {
    std::uint64_t selectedPrepared = 0;
    std::uint64_t selectedInline = 0;
    std::uint64_t takenPrepared = 0;
    std::uint64_t takenInline = 0;
    std::uint64_t afterRecordWorkPrepared = 0;
    std::uint64_t afterRecordWorkInline = 0;
};
DrawPlanVerifyCounts ReadDrawPlanVerifyCounts();

DrawResult Draw(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, std::span<const GuestMemorySnapshot> snapshots = {}, std::shared_ptr<const DrawRecipe>* recipe = nullptr, const DrawTraceContext* trace = nullptr, std::uint64_t shape = 0, const PreparedDraw* prepared = nullptr);
std::shared_ptr<Pipeline> PrebuildDrawPipeline(const Context& context, const State& state, std::span<const CompiledShader> shaders);

struct PixelFunctionLdsLayouts {
    VkDescriptorSetLayout empty = VK_NULL_HANDLE;
    VkDescriptorSetLayout buffer = VK_NULL_HANDLE;
};

PixelFunctionLdsLayouts PixelFunctionLdsSetLayouts(const Context& context);
void PreparePixelFunctionLds(const Context& context, VkCommandBuffer commands, std::uint32_t subgroupSize);
void BindPixelFunctionLds(const Context& context, VkCommandBuffer commands, VkPipelineLayout layout);
void CheckPixelFunctionLds(const Context& context);
void ReleasePixelFunctionLds(VkDevice device);
bool UsesMeshWindow(std::span<const CompiledShader> shaders);
bool ValidationKey(const Context& context, std::span<const CompiledShader> shaders, const State& state, std::vector<std::uint64_t>& key);
VkDescriptorSetLayout MeshWindowSetLayout(const Context& context);
void PrepareMeshWindow(const Context& context);
void BindMeshWindow(const Context& context, VkCommandBuffer commands, VkPipelineLayout layout);
void ReleaseMeshWindow(VkDevice device);
std::optional<std::string> KnownValidationFailure(const Context& context, std::span<const CompiledShader> shaders, const State& state);
std::uint64_t DrawRenderPassKey(const Context& context, const State& state, std::span<const VkImageView> targetViews);

struct DrawInputCopy {
    std::shared_ptr<Buffer> buffer;
    bool reused = false;
    std::uint32_t derived = 0;
    std::uint32_t lowest = 0;
    std::size_t from = 0;
    std::size_t guestBytes = 0;
    std::uint64_t generation = 0;
    std::uint64_t registryGeneration = 0;
    Recorder::OwnedDrawInputProof owned;
    VkDeviceSize offset = 0;
    bool ringSlice = false;
    std::size_t ringCacheSlot = std::numeric_limits<std::size_t>::max();
};
DrawInputCopy CopyDrawInput(const Context& context, Recorder* recorder, std::uint64_t address, std::size_t bytes, std::size_t alignment, Recorder::SnapshotUse use, std::size_t from = 0, bool hostOnly = false, std::size_t growLimit = 0, std::size_t bindingBytes = 0, bool allowRing = false);
bool BindsIndexCopy(const State& state);
std::size_t GrownVertexCopyBytes(std::size_t bytes, std::size_t growLimit);
std::size_t VertexBindingBytes(std::size_t bytes, std::uint32_t stride);
std::uint64_t VertexCopyGrowEnd(const State& state, std::uint64_t end, std::uint64_t limit);
DrawInputCopy CopyZeroPaddedDrawInput(const Context& context, std::uint64_t address, std::size_t bytes, std::size_t validBytes, std::size_t stride = 0);
void KeepDrawInput(Recorder* recorder, std::uint64_t address, const DrawInputCopy& copy, Recorder::SnapshotUse use, std::uint32_t derived, std::uint32_t lowest = 0);
inline constexpr std::uint64_t InPlaceDrawInputMaxReads = 512;
const HostImport* InPlaceDrawInput(const Context& context, std::uint64_t address, std::size_t bytes, std::size_t alignment, bool* behindGpuWrite = nullptr, std::size_t fetched = std::numeric_limits<std::size_t>::max(), std::uint64_t reads = std::numeric_limits<std::uint64_t>::max(), std::size_t bindingBytes = 0);
enum class IndexBehindWriter : std::uint8_t { Taken, Off, NoWriter, IndexLimit, MeshStage, PrimitiveRestart, VertexOffset, UnitShadow, PendingStorage, LabelOrStore, CopiedWriter, NoImport, Refused, Count };
std::array<std::uint64_t, static_cast<std::size_t>(IndexBehindWriter::Count)> IndexBehindWriterCounts();
const HostImport* InPlaceIndexBehindWriter(const Context& context, std::uint64_t address, std::size_t bytes, std::uint32_t indexSize, bool meshStage, bool primitiveRestart, std::uint32_t firstVertex, IndexBehindWriter* outcome = nullptr);
struct InPlaceIndices {
    std::optional<std::uint32_t> highest;
    std::uint32_t lowest = 0;
    bool reused = false;
};
InPlaceIndices InPlaceIndexRange(Recorder& recorder, std::uint64_t address, std::size_t bytes, std::uint32_t indexSize, bool skipRestart);

std::array<std::uint32_t, 4> MeshIndexBufferDescriptor(const Pm4::DrawParameters& draw);

struct MeshArguments {
    std::uint32_t groups;
    std::uint32_t instances;
    std::uint32_t layers;
    std::uint32_t indexCount;
    std::uint32_t firstIndex;
};
static_assert(sizeof(MeshArguments) == ShaderRecompiler::MeshArgumentBytes);
struct MeshArgumentRules {
    std::uint32_t indexCount;
    std::uint32_t inputSize;
    std::uint32_t step;
    std::uint32_t primitivesPerGroup;
    std::uint32_t maxGroups;
    std::uint32_t maxInstances;
    std::uint32_t maxTotal;
    std::uint32_t firstIgnored;
    std::uint32_t maxLayers;
    std::uint32_t layerStride;
};
MeshArgumentRules MeshArgumentRulesFor(const Context& context, const ShaderRecompiler::MeshConfiguration& mesh, std::uint32_t indexCount);
MeshArgumentRules MeshArgumentRulesFor(const Context& context, const ShaderRecompiler::MeshConfiguration& mesh, const Pm4::DrawParameters& draw);
struct MeshGrid {
    std::uint32_t groups;
    std::uint32_t instances;
    std::uint32_t layers;
    std::uint32_t layerStride;
};
std::optional<MeshGrid> MeshGridFor(const Context& context, std::uint32_t groups, std::uint32_t instances);
MeshArguments ResolveMeshArguments(const Pm4::DrawArguments& record, const MeshArgumentRules& rules);

// Why DrawWithRecipe did not record from the recipe (the caller then runs Draw): the draw is not
// recordable (no recorder, APS5_SYNC_DRAWS, APS5_DUMP_TARGETS), a resident target is gone from the
// storage cache, the template is gone, the pipeline is gone from the pipeline store, or the
// template's proof failed (ShaderResources::ProveCurrent; the template is removed from the
// resource cache and kept by the batch).
enum class DrawRecipeMiss : std::uint8_t { None, NotRecordable, TargetGone, TemplateGone, ObjectsGone, Proof, Buffers, Count };
const char* DrawRecipeMissName(DrawRecipeMiss miss);
struct PreuploadedDrawInput {
    std::uint64_t address = 0;
    std::size_t bytes = 0;
    std::uint64_t generation = 0;
    std::uint64_t registryGeneration = 0;
    VkDeviceSize offset = 0;
    std::shared_ptr<Buffer> owner;
};
void PreuploadDynamicDrawInputs(const Context& context, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, std::vector<PreuploadedDrawInput>& out);
void ClearFinisherUploadRing(VkDevice device);
struct PreuploadedDrawInputScope {
    const std::vector<PreuploadedDrawInput>* previous = nullptr;
    explicit PreuploadedDrawInputScope(const std::vector<PreuploadedDrawInput>* inputs);
    ~PreuploadedDrawInputScope();
    PreuploadedDrawInputScope(const PreuploadedDrawInputScope&) = delete;
    PreuploadedDrawInputScope& operator=(const PreuploadedDrawInputScope&) = delete;
};
struct DrawRecipeOutcome {
    bool recorded = false;
    DrawRecipeMiss miss = DrawRecipeMiss::None;
    ShaderResources::ProofReport proof;
    // APS5_PROFILE_DRAW: the proof's and the record's time.
    double proofUs = 0;
    double recordUs = 0;
};
// A draw-cache hit recorded from its recipe, under GuestMemory::GpuMutex after the packet's labels
// (design_cpu_final M8, step 8b): the validation with the recipe's stored outputs, the index and
// vertex work as Draw's, the resident-target proof on the stored images (Refresh while Cached()),
// the template's proof (ProveCurrent) with the alias checks repeated, the pipeline and framebuffer
// from the recipe, then the record as Draw's (pass continued or begun, Kept, MarkGpuWrites). A
// miss records nothing.
DrawRecipeOutcome DrawWithRecipe(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, std::span<const GuestMemorySnapshot> snapshots, const DrawRecipe& recipe, const DrawTraceContext* trace = nullptr);
struct WavefrontDrawSpec {
    Context context{};
    const State* state = nullptr;
    Pm4::DrawParameters draw{};
    std::span<const CompiledShader> shaders;
    const DrawRecipe* recipe = nullptr;
    const std::vector<PreuploadedDrawInput>* preuploaded = nullptr;
    std::shared_ptr<ShaderResources> resources;
    std::shared_ptr<Pipeline> pipeline;
    std::shared_ptr<Framebuffer> framebuffer;
    std::shared_ptr<void> bindingsKeep;
    std::vector<std::shared_ptr<StorageTexture>> targets;
    VkDescriptorSet mainSet = VK_NULL_HANDLE;
    VkDescriptorSet fragmentSet = VK_NULL_HANDLE;
    std::vector<std::uint32_t> mainOffsets;
    std::vector<std::uint32_t> fragOffsets;
    std::array<std::byte, PipelinePushConstantBytes> pushBytes{};
    VkShaderStageFlags pushStages = 0;
    std::uint64_t passKey = 0;
    bool hasPrecomputedPush = false;
    bool hasPendingLabelsOrStores = true;
    bool ready = false;
    void Reset() {
        state = nullptr;
        shaders = {};
        recipe = nullptr;
        preuploaded = nullptr;
        resources.reset();
        pipeline.reset();
        framebuffer.reset();
        bindingsKeep.reset();
        targets.clear();
        mainSet = VK_NULL_HANDLE;
        fragmentSet = VK_NULL_HANDLE;
        mainOffsets.clear();
        fragOffsets.clear();
        pushStages = 0;
        passKey = 0;
        hasPrecomputedPush = false;
        hasPendingLabelsOrStores = true;
        ready = false;
    }
};
class WavefrontMemoScope {
public:
    WavefrontMemoScope();
    ~WavefrontMemoScope();
    WavefrontMemoScope(const WavefrontMemoScope&) = delete;
    WavefrontMemoScope& operator=(const WavefrontMemoScope&) = delete;
private:
    void* previous = nullptr;
};
bool PrepareWavefrontDraw(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, const DrawRecipe& recipe, const std::vector<PreuploadedDrawInput>* preuploaded, WavefrontDrawSpec& out);
bool RecordWavefrontGroup(VkCommandBuffer commands, std::span<const WavefrontDrawSpec> group, std::vector<std::shared_ptr<void>>& retainedOut, bool fullBarrier = true);
void CommitWavefrontGroup(Recorder& recorder, VkCommandBuffer commands, std::shared_ptr<void> cbRelease, std::span<const WavefrontDrawSpec> group, std::vector<std::shared_ptr<void>>& retained);
void CommitWavefrontRetainOnly(Recorder& recorder, std::span<const WavefrontDrawSpec> group, std::vector<std::shared_ptr<void>>& retained);
bool DrawRecipes();

// How an indirect draw's records were read, for the [draws] line (APS5_PROFILE_DRAW): Gpu is
// vkCmdDrawIndirect from the host import; every other value names why the CPU read them instead,
// either decided by the driver before the draw (its patched-SGPR fold rules, the shader path, the
// draw index, the vertex ranges, the device features, APS5_NO_GPU_INDIRECT_DRAW) or under the device
// lock in Draw (the memory state of the records). `readMs` is the CPU read's time (its sync);
// `rewritten` counts a GPU-side draw whose records were copied and patched with a constant.
enum class IndirectDrawPath : std::uint8_t { Gpu, NotFolded, FetchUnknown, NonVertexPath, IndxOffset, DrawIndex, VertexRange, FeatureGap, PendingImage, PendingLabelOrCopy, NotImported, Disabled, IndexRange, IndexLimitUnknown, Settled, StripPatches, QuadList, Count };
void CountIndirectDraw(IndirectDrawPath path, double readMs, bool rewritten = false);
std::array<std::uint64_t, static_cast<std::size_t>(IndirectDrawPath::Count)> IndirectDrawCounts();
void CountEmptyIndirectDraw(double readMs);
std::uint64_t EmptyIndirectDrawCount();

struct DrawPassCounts {
    std::uint64_t draws = 0;
    std::uint64_t passesBegun = 0;
    std::uint64_t passesContinued = 0;
    std::uint64_t keyStoreFlushes = 0;
    std::uint64_t storeFlushes = 0;
};
std::array<DrawPassCounts, 2> DrawPassTotals();
std::array<std::uint64_t, PassBreakCount> DrawPassBreaks();

enum class DirectCensusReason : std::uint8_t { Qualifies, Indirect, Address, Image, Writes, Fetch, QuadList, Restart, Mesh, Count };
constexpr std::size_t DirectCensusReasonCount = static_cast<std::size_t>(DirectCensusReason::Count);
constexpr std::array<const char*, DirectCensusReasonCount> DirectCensusScopeNames{"Graphics.DirectCensus.qualifies", "Graphics.DirectCensus.indirect", "Graphics.DirectCensus.address", "Graphics.DirectCensus.image", "Graphics.DirectCensus.writes", "Graphics.DirectCensus.fetch", "Graphics.DirectCensus.quad-list", "Graphics.DirectCensus.restart", "Graphics.DirectCensus.mesh"};
DirectCensusReason ClassifyDirectDraw(const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders, bool primitiveListRestart);
void CountDirectDraw(DirectCensusReason reason);
const char* IndirectDrawPathName(IndirectDrawPath path);

// Draw packets that drew nothing, for the [draws] line: Nothing (an empty count, or no color writes
// and no pixel shader), Prechecked (State.hpp's DrawRejection refused it before the decode) and
// Thrown (the decode or the build threw); `us` is the packet's time in the driver.
enum class DrawSkip : std::uint8_t { Nothing, Prechecked, Thrown, Count };
void CountDrawSkip(DrawSkip kind, double us);

// Recorded draws whose written guest buffers were copied (their results reach guest memory by a CPU
// write-back when their batch completes), listed until that write-back ran. It is the draw
// counterpart of VulkanDevice's State::copiedWriters for dispatches, which VulkanDevice.cpp consults
// in two places: DispatchIndirect (an indirect dispatch whose arguments such a writer produced reads
// them on the CPU, behind the write-back, instead of from the host import on the GPU) and the fill
// HLE (a vkCmdFillBuffer over a range a listed write-back will land on must wait for it, or the
// write-back overwrites the fill). Draws are listed here only under APS5_RECORD_COPIED_DRAWS=1,
// which is safe only once BOTH of those checks also test this list, i.e. each extends its
// `std::any_of(state->copiedWriters ...)` with
// `|| std::any_of(Graphics::DrawCopiedWriters()->begin(), Graphics::DrawCopiedWriters()->end(), [&](const auto& writer) { return writer->WritesOverlap(<its range>); })`;
// cleaner still, State::copiedWriters can become this list (one registry for both producers), after
// which the switch can turn into APS5_NO_RECORD_COPIED_DRAWS. Until then such draws are recorded and
// waited for at once. Read and written under GuestMemory::GpuMutex, like the device's list.
std::shared_ptr<std::vector<std::shared_ptr<ShaderResources>>> DrawCopiedWriters();

void RunColorMetadataPass(const Context& context, const ColorMetadataPass& pass);
std::vector<std::pair<std::uint64_t, std::uint64_t>> PipelinedColorMetadataPassWrites(const ColorMetadataPass& pass);
bool DrawPipelineEnabled();
bool CommitTrims();
struct FragmentOutputLookups {
    std::uint64_t last = 0;
    std::uint64_t memo = 0;
    std::uint64_t validated = 0;
};
FragmentOutputLookups ThreadFragmentOutputLookups();
enum class AddressDrawReuse : std::uint8_t { Reused, Built, NotReadOnly, NotSpaceOnly, SnapshotOutside, PartialOverlap, SnapshotChanged, MovedBuffer, SpaceChanged, InUse, Revalidation, Count };
using AddressDrawReuseCounts = std::array<std::uint64_t, static_cast<std::size_t>(AddressDrawReuse::Count)>;
AddressDrawReuseCounts AddressDrawReuseCounters();
const char* AddressDrawReuseName(AddressDrawReuse outcome);
std::uint64_t AddressDrawReuseVerifications();
std::uint64_t AddressDrawRebases();
struct VertexPlanScratchState {
    bool busy = false;
    std::size_t resting = 0;
    std::size_t capacity = 0;
};
VertexPlanScratchState ThreadVertexPlanScratch();
enum class DrawStopForTest { None = 0, ReturnAfterResolve = 1, ThrowAfterResolve = 2 };
void SetSpaceKeepFailuresForTest(std::uint32_t count);
void SetDrawStopAfterResolveForTest(DrawStopForTest stop);
void SetPreparedDrawDeviceForTest(PreparedDraw& prepared, VkDevice device);
void SetPreparedDrawContentKeyForTest(PreparedDraw& prepared, std::vector<std::uint32_t> key);
const std::vector<std::uint32_t>* PreparedDrawContentKeyForTest(const PreparedDraw& prepared);
std::vector<std::uint32_t> CommitterContentKeyForTest(const Context& context, const State& state, const Pm4::DrawParameters& draw, std::span<const CompiledShader> shaders);
enum class TargetMemoEvent : std::uint8_t {
    Lookup, Hit, OverlapCached, OverlapComputed, Accept, AcceptWithDepthMiss, DepthHit, AvoidedRefreshLookups,
    Invalid, ThreadChanged, Descriptor, ResidentGone, ResidentEvicted, DepthOverlap, Metadata,
    Epoch, Proofs, Pending, Unwatch, Allocations, Surfaces, Released, Claims, Recorder, Device,
    PostDepthInvalidated, DepthFallback, Admission, RecipeInvalidated, Build, VerifyChecked, Count
};
std::uint64_t TargetMemoEvents(TargetMemoEvent event);
const char* TargetMemoEventName(TargetMemoEvent event);
std::uint64_t TargetMemoBuildsForTest();
std::uint64_t TargetMemoHitNanosecondsForTest(const Context& context, const State& state, std::size_t repeats, std::size_t& hits);

}

#endif
