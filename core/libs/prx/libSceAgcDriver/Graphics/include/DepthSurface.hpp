#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_DEPTHSURFACE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_DEPTHSURFACE_HPP

#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SampleOrder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {

class Texture;
class StorageTexture;

VkImageView DepthSurfaceView(const Context& context, const DepthTarget& target, bool depthWritten = true, bool stencilTested = false);
VkImageView DepthSurfaceViewWithStencilWriteIntent(const Context& context, const DepthTarget& target, bool depthWritten, bool stencilTested, bool stencilWritten, std::optional<std::uint8_t> overwrittenStencil = std::nullopt);
VkImageView RepeatDepthSurfaceView(const Context& context, const DepthTarget& target, bool depthWritten, bool stencilWritten);
bool DepthTargetOverlaps(const DepthTarget& target, std::uint64_t address, std::uint64_t bytes);
const char* DepthPlanesObligation(VkDevice device, std::uint64_t address, std::uint64_t bytes);
const char* DepthTargetObligation(const Context& context, const DepthTarget& target, bool depthWritten);
SampleOrderTarget DepthSurfaceOrderTarget(const Context& context, const DepthTarget& target);
SampleOrderTarget DepthSurfaceMaskedTarget(const Context& context, const DepthTarget& target);
DepthSampleLocations DepthSurfaceSampleLocations(const Context& context, const DepthTarget& target);
SampleOrderTarget DepthSurfaceAnchorSource(const Context& context, const DepthTarget& target, std::optional<RenderedSampleLocations>& rendered);
SampleOrderTarget DepthSurfaceAnchorTwin(const Context& context, const DepthTarget& target, std::uint32_t samples);
enum class DepthPlaneScope { Overlapped, Whole };
std::vector<std::pair<std::uint64_t, std::uint64_t>> FlushDepthPlanes(std::uint64_t address, std::size_t bytes, DepthPlaneScope scope = DepthPlaneScope::Overlapped, PublishScope publish = PublishScope::Whole);
bool DepthPlanesStale();
std::uint64_t NextRecordOrder();
std::uint64_t KeepNewerDepthUnits(std::uint64_t address, std::size_t bytes, std::uint64_t recorded, const std::function<std::uint64_t()>& stamp);
bool DepthSurfacePendingResultsOverlap(std::uint64_t address, std::size_t bytes);
bool DepthPlanesStaleOver(std::uint64_t address, std::size_t bytes);
bool StencilUnwatchLocksGpu(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges);
void SaveStencilBeforeUnwatch(std::uint64_t address, std::size_t bytes);
void SetStencilUnwatchHookForTest(void (*hook)(std::uint64_t address, std::size_t bytes, bool checked));
std::uint64_t StalePlanesSerial();
struct DepthResultsQuery {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    const Texture* sampled = nullptr;
    bool over = false;
};
void DepthSurfacesPendingResultsOverlap(std::span<DepthResultsQuery> queries);
std::uint64_t DepthProducerSerial();
void HostWrittenDepthGuardsOverlap(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges, std::span<bool> over);
struct DepthPlaneStoreStatistics {
    std::uint64_t stores = 0;
    std::uint64_t units = 0;
    std::uint64_t bytes = 0;
};
DepthPlaneStoreStatistics DepthPlaneStoreCounts();
struct HostDepthPlanes {
    std::size_t read = 0;
    std::size_t left = 0;
};
HostDepthPlanes ReadHostDepthPlanes(const std::function<void(std::uint64_t address, std::span<const std::byte> bytes)>& visit);
bool DepthSnapshotUnwatchLocksGpu(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges);
void SaveDepthSnapshotsBeforeUnwatch(std::uint64_t address, std::size_t bytes);
void SetDepthSnapshotDueHookForTest(void (*hook)(std::uint64_t address));
std::optional<RenderedSampleLocations> NoteDepthSurfaceWrite(const Context& context, const DepthTarget& target);
void KeepDrawnDepthPlanesStale(bool depthWritten, bool stencilWritten);
void NoteDepthSurfaceRendered(const Context& context, const DepthTarget& target, const RenderedSampleLocations& rendered);
bool SampleLocationsCompatibleDepth(const Context& context, VkFormat format, std::uint32_t samples);
std::uint64_t DepthSurfacesSerial();
std::uint64_t DepthSurfaceStorageScans();
std::uint64_t DepthSurfacesReleased();
std::uint64_t DepthSliceBytes(VkExtent2D extent, std::uint32_t bytesPerTexel);
std::uint64_t DepthPlaneBytes(const DepthTarget& target, std::uint32_t bytesPerTexel);
bool MultisampleDepthCopyWorks(const Context& context, VkFormat format, std::uint32_t samples);
bool DirectDepthCopy(const Context& context, VkFormat depthFormat, VkImageAspectFlagBits aspect, VkFormat colorFormat);
void SetDirectDepthCopy(bool enabled);
bool DepthUploadImage(const Context& context);
void SetDepthUploadImage(bool enabled);
std::uint64_t DepthUploadCount();
std::uint64_t DirectDepthCopyCount();
void SetDepthTransferPasses(bool enabled);
std::uint64_t DepthTransferPassCount();
std::uint64_t MultisampledDepthBytes_nid_no_patch(VkExtent2D extent, std::uint32_t bytesPerTexel, std::uint32_t samples);
enum class DepthReadCause { Access, Reuse, Attachment, Write };
void RequireNoResidentDepthRead_nid_no_patch(std::uint64_t address, std::size_t bytes, std::optional<std::pair<std::uint64_t, std::size_t>> htileClear = std::nullopt, bool allowPublication = true, DepthReadCause cause = DepthReadCause::Access);
void AppendHostWrittenDepthRanges(std::uint64_t address, std::size_t bytes, std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges);
void AppendStaleDepthPlanes(std::uint64_t address, std::size_t bytes, std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges);
enum class DepthPublicationStage { ReadCaptured, GuestCopied, BeforeCommit, PlaneCommitted, StencilPlaneRead };
void SetDepthPublicationHookForTest(void (*hook)(DepthPublicationStage));
bool HasResidentDepthGuards_nid_no_patch();
bool ResidentDepthGuardOverlaps_nid_no_patch(std::uint64_t address, std::size_t bytes);
void RetireUnmappedDepth_nid_no_patch(std::uintptr_t address, std::size_t bytes);
struct RetiredDepth {
    std::size_t owners = 0;
    std::size_t surfaces = 0;
    std::size_t planes = 0;
};
RetiredDepth RetireReplacedDepth_nid_no_patch(std::uintptr_t address, std::size_t bytes);
std::size_t ResidentDepthOwnersOver(std::uint64_t address, std::size_t bytes, bool gpuOnly);
bool SamplesNativeDepthTarget_nid_no_patch(const Context& context, const DepthTarget& target, std::span<const std::shared_ptr<Texture>> sampled);
void ClearDepthSurfaces(VkDevice device);
void RetireDepthSurfaces(VkDevice device, std::uint64_t address, std::uint64_t bytes);
struct WrittenStorageExtent {
    std::uint64_t address;
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t bytesPerElement;
    std::array<std::uint32_t, 3> block;
    std::uint32_t blocksPerRow;
};
void RetireCoveredDepthSurfaces(VkDevice device, std::span<const std::pair<std::uint64_t, std::uint64_t>> written, std::span<const WrittenStorageExtent> extents);
bool DepthSurfaceAt(std::uint64_t address);
bool Depth16SurfaceAt(std::uint64_t address);
bool DepthSurfaceOverlaps(VkDevice device, std::uint64_t address, std::uint64_t bytes);
bool DepthSurfaceAt(const Context& context, std::span<const std::uint32_t> words, const GuestTextureResource& resource);
bool DepthSurfaceMayServeSampled(const Context& context, const GuestTextureResource& resource, bool hasStorageSource);
std::uint64_t HtileDepthClearAddress(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, const std::array<std::uint32_t, 3>& numThreads);
std::size_t HtileDepthClearBytes_nid_no_patch(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, const ShaderRecompiler::ShaderComputeStageInfo& compute, std::span<const std::uint32_t> packet, std::uint64_t indirectArguments);
bool NoteHtileDepthClear(std::uint64_t htileAddress, std::size_t bytes, std::size_t nativeBytes = 0u);
struct HtileFillNote {
    std::uint64_t address = 0u;
    std::uint64_t serial = 0u;
    std::optional<std::size_t> previousBytes;
    std::uint64_t previousSerial = 0u;
    bool previousPending = false;
    std::uint64_t copyAddress = 0u;
    std::size_t copyBytes = 0u;
    std::uint64_t copiesBefore = 0u;
    std::uint64_t spanId = 0u;
    std::uint64_t surfaceNote = 0u;
};
bool NoteHtileDepthClear(std::uint64_t htileAddress, std::size_t bytes, std::size_t nativeBytes, HtileFillNote& pending);
void CommitHtileFill(HtileFillNote& note);
void DropHtileFill(HtileFillNote& note) noexcept;
std::size_t RegisteredHtileFillCount();
bool HtileFillPendingOver(std::uint64_t address, std::size_t bytes);
std::size_t EvictedCopyRangeCount();
class PendingHtileFill {
public:
    PendingHtileFill() = default;
    PendingHtileFill(const PendingHtileFill&) = delete;
    PendingHtileFill& operator=(const PendingHtileFill&) = delete;
    ~PendingHtileFill() { DropHtileFill(note); }
    void Commit() { CommitHtileFill(note); }
    bool Noted() const { return note.serial != 0u || note.spanId != 0u; }
    HtileFillNote note;
};
enum class HtileSample { Unknown, Stored, ClearZero, ClearOne };
HtileSample SampledHtileClear(const GuestTextureResource& resource);
void NoteCopyDestination(std::uint64_t address, std::size_t bytes);
void ArmHtileDepthClear(std::uint64_t htileAddress, std::size_t bytes);
struct HtileClearDispatch {
    std::vector<std::shared_ptr<const std::atomic<bool>>> surfaces;
};
void QueueHtileDepthClear(HtileClearDispatch& dispatch, std::uint64_t htileAddress, std::size_t bytes);
void CompleteHtileDepthClear(const HtileClearDispatch& dispatch, std::uint64_t htileAddress, std::size_t bytes);
void DiscardHtileDepthClear(const HtileClearDispatch& dispatch, std::uint64_t htileAddress, std::size_t bytes);
std::uint64_t ArmedHtileDepthClearCount();
std::uint64_t DiscardedHtileDepthClearCount();
std::uint32_t PendingHtileDepthClearDispatches(std::uint64_t htileAddress);
struct HtileMaskClear {
    std::uint64_t address = 0;
    std::size_t bytes = 0;
    std::uint32_t mask = 0;
    std::uint32_t value = 0;
    std::uint64_t afterNote = 0;
    std::uint64_t recorderId = 0;
    bool fromHiZPatch = false;
    bool fromCurrent = false;
    std::uint64_t depthKept = 0;
    std::uint64_t stencilKept = 0;
};
std::optional<HtileMaskClear> MatchHtileBufferMaskClear(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, const ShaderRecompiler::ShaderComputeStageInfo& compute, std::span<const std::uint32_t> packet, std::uint64_t indirectArguments);
struct HtileClearedHiZPatch {
    std::uint64_t address = 0;
    std::size_t bytes = 0;
    std::uint32_t value = 0;
    bool keepLow12 = true;
};
std::optional<HtileClearedHiZPatch> MatchHtileClearedHiZPatch(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, const ShaderRecompiler::ShaderComputeStageInfo& compute, std::span<const std::uint32_t> packet, std::uint64_t indirectArguments);
bool SkipNoOpHtileHiZPatch(const HtileClearedHiZPatch& patch);
std::optional<HtileMaskClear> HtileHiZPatchAfter(const Context& context, const HtileClearedHiZPatch& patch);
struct HtileHiZPatchStatistics {
    std::uint64_t matched = 0;
    std::uint64_t wholeWord = 0;
    std::uint64_t skipped = 0;
    std::uint64_t fromFill = 0;
    std::uint64_t fromMask = 0;
    std::uint64_t fromCurrent = 0;
    std::uint64_t noPending = 0;
    std::uint64_t unknown = 0;
    std::uint64_t finishedWrite = 0;
    std::uint64_t registered = 0;
    std::uint64_t taken = 0;
    std::uint64_t kept = 0;
    std::uint64_t switchedOff = 0;
    std::uint64_t bindNone = 0;
    std::uint64_t bindUncovered = 0;
    std::uint64_t bindNewer = 0;
    std::uint64_t bindUnexpressed = 0;
    std::uint64_t bindStoreRefused = 0;
    std::uint64_t bindSwitchedOff = 0;
    std::uint64_t bindSettled = 0;
    std::uint64_t bindNative = 0;
};
HtileHiZPatchStatistics HtileHiZPatchCounts();
void NoteHtileMaskOnGpu(const Context& context, const HtileMaskClear& clear);
void ForgetHtileMasks_nid_no_patch(std::uint64_t recorderId);
struct MemoryValueFill {
    std::uint64_t address;
    std::size_t bytes;
    std::uint64_t valueAddress;
    std::uint64_t countAddress = 0;
};
std::optional<MemoryValueFill> MatchMemoryValueFill(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, const std::array<std::uint32_t, 3>& numThreads, const std::array<std::uint32_t, 3>& groups);
void NoteMemoryValueFill(const MemoryValueFill& fill);
bool DepthSurfaceHolds(const Context& context, const GuestTextureResource& resource, const Texture* texture);
void NoteDepthMetadataFill(std::uint64_t address, std::size_t bytes, std::uint32_t pattern);
std::size_t DiscardFilledDepthPlanes(std::uint64_t address, std::size_t bytes, std::uint32_t pattern);
bool NativeStencilPlaneOver(std::uint64_t address, std::size_t bytes);
void NoteDepthRenderControl(const DepthRenderControl& draw);
bool DepthRenderControlDrains(const DepthRenderControl& draw);
VkImageAspectFlags HtileFillClears(std::uint32_t pattern, bool stencilInHtile);
std::uint64_t HtileMetadataBytes(VkExtent2D extent, bool pipeAligned = true);
std::uint64_t DepthHtileBytes(const DepthTarget& target);
bool HtileFillCovers(std::uint64_t htile, VkExtent2D extent, std::uint64_t address, std::size_t bytes);
bool HtileFillCovers(const DepthTarget& target, std::uint64_t address, std::size_t bytes);
std::shared_ptr<Texture> DepthSurfaceTexture(const Context& context, std::span<const std::uint32_t> words, const GuestTextureResource& resource, VkComponentMapping components, VkImageViewType multisampleViewType = VK_IMAGE_VIEW_TYPE_2D);
std::optional<VkExtent2D> ActiveDepthExtent(VkDevice device, std::uint64_t address);
std::shared_ptr<Texture> DepthSurfaceFirstSample(const Context& context, std::span<const std::uint32_t> words, const GuestTextureResource& resource, VkComponentMapping components);
std::size_t DepthPlaneCopyCount();
VkDeviceSize DepthPlaneCopyBytes();
bool DepthPlaneCopyCanBeSparse(const Context& context, VkExtent2D extent, VkFormat format, std::uint32_t layers);
VkDeviceSize DepthPlaneCopyBudget(const VkPhysicalDeviceMemoryProperties& memory, const VkPhysicalDeviceMemoryBudgetPropertiesEXT* reported = nullptr, bool integratedGpu = false);
VkDeviceSize DepthPlaneCopyBudget(const Context& context);
VkFormat HostDepthFormat(const Context& context, VkFormat format);
struct DepthBiasConstant {
    float value;
    VkDepthBiasRepresentationEXT representation;
};
DepthBiasConstant HostDepthBiasConstant(const Context& context, VkFormat format, DepthBiasUnits units, float constant, const VkViewport* clippedViewport = nullptr);
std::shared_ptr<StorageTexture> DepthSurfaceStorage(const Context& context, std::span<const std::uint32_t> words, const GuestTextureResource& resource, std::uint32_t mip);
bool DepthSurfaceStoreBack(const Context& context, const StorageTexture& storage, bool wholePlaneWritten = false);
void RunDepthExpandPass(const Context& context, const DepthExpandPass& pass);
void StoreDepthExpandWrites(const Context& context);
struct DepthExpandStatistics {
    std::uint64_t expands = 0;
    std::uint64_t skipped = 0;
    std::uint64_t stored = 0;
};
DepthExpandStatistics DepthExpandCounts();
std::array<std::uint32_t, 8> DepthCopySourceWords(const DepthTarget& target, bool stencil = false);
class DepthCopySourceScope {
public:
    explicit DepthCopySourceScope(bool active);
    ~DepthCopySourceScope();
    DepthCopySourceScope(const DepthCopySourceScope&) = delete;
    DepthCopySourceScope& operator=(const DepthCopySourceScope&) = delete;

private:
    bool previous;
};

struct StorageImageClear {
    std::array<std::uint32_t, 8> image{};
    std::array<std::uint32_t, 4> color{};
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};
std::optional<StorageImageClear> MatchStorageImageClear(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, const ShaderRecompiler::ShaderComputeStageInfo& compute, const std::array<std::uint32_t, 3>& groups);
std::uint64_t StorageImageClearAddress(const StorageImageClear& clear);
struct DepthPlaneOverwrite {
    std::array<std::uint32_t, 8> image{};
    GuestTextureResource view{};
    std::uint32_t bits = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t raw = 0;
    std::uint64_t colorAddress = 0;
    std::uint32_t colorBits = 0;
    float depth = 0.0f;
};
class DepthPlaneClear {
public:
    explicit DepthPlaneClear(const StorageImageClear& clear);
    ~DepthPlaneClear();
    DepthPlaneClear(const DepthPlaneClear&) = delete;
    DepthPlaneClear& operator=(const DepthPlaneClear&) = delete;
    bool Active() const { return installed; }

private:
    DepthPlaneOverwrite value;
    DepthPlaneOverwrite* previous = nullptr;
    bool installed = false;
};
struct DepthClearStatistics {
    std::uint64_t matched = 0;
    std::uint64_t taken = 0;
    std::uint64_t copiesSkipped = 0;
    std::uint64_t clears = 0;
    std::uint64_t bytesSkipped = 0;
    std::array<std::uint64_t, 8> declined{};
};
DepthClearStatistics DepthClearCounts();
void SetDepthPlaneClearForTest(bool enabled);

}

#endif
