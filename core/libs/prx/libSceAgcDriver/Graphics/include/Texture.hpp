#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_TEXTURE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_TEXTURE_HPP

#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ImageMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitFlags.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstddef>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <functional>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {

class Buffer;
class ResidentColor;
class CommandBatch;
class FlushExclusion {
public:
    FlushExclusion();
    ~FlushExclusion();
    FlushExclusion(const FlushExclusion&) = delete;
    FlushExclusion& operator=(const FlushExclusion&) = delete;
    static bool SelectionExcludedForTest();

private:
    std::unique_lock<GuestMemory::GpuMutexType> gpu;
};

class StorageTexture;
class SampleZeroColor;
struct HostImportCopy;

class StorageImageFormatCache {
public:
    bool ColorAttachment(const Context& context, VkFormat format);
    std::optional<VkImageFormatProperties> Properties(const Context& context, const VkImageCreateInfo& image);

private:
    struct Key {
        std::uintptr_t physical;
        std::uintptr_t query;
        VkFormat format;
        VkImageType type;
        VkImageTiling tiling;
        VkImageUsageFlags usage;
        VkImageCreateFlags flags;
        std::vector<VkFormat> viewFormats;

        auto operator<=>(const Key&) const = default;
    };

    AgcDriver::Mutex mutex;
    std::map<std::tuple<std::uintptr_t, std::uintptr_t, VkFormat>, bool> colorAttachments;
    std::map<Key, std::optional<VkImageFormatProperties>> formats;
};

bool LabelTrapBypassed();
bool LabelTrapResolveWaits(std::uint64_t address, std::size_t bytes);
bool LabelReadTrapsReady();

// The Vulkan format storage images of a guest format use (sRGB formats store as their UNORM form).
// Throws when the format has no storage form; the query is cached per format (a lookup cost a
// vkGetPhysicalDeviceFormatProperties call before).
VkFormat StorageFormatForGuest(const Context& context, std::uint32_t guestFormat);
// Whether StorageFormatForGuest would succeed, without throwing (unknown guest formats included).
bool StorageFormatAvailable(const Context& context, std::uint32_t guestFormat);
std::array<std::uint64_t, 2> StorageReadFormats(PFN_vkGetPhysicalDeviceFormatProperties2 formatProperties, VkPhysicalDevice physical);
bool StorageSegmentsServe(const Context& context, const GuestTextureResource& descriptor, std::uint64_t guestBytes);
bool StorageSegmentsServe(const Context& context, const StorageTexture& image);
VkFormat HostStorageFormat(const Context& context, VkFormat format);
bool StorageClearAvailable(const Context& context, std::uint32_t guestFormat, bool alphaOnMsb, DccKeys keys);
std::uint64_t SampledTextureMemory();
std::array<std::uint64_t, VK_MAX_MEMORY_HEAPS> SampledTextureMemory(VkDevice device);

struct SparseLevelBinds {
    std::vector<VkSparseImageMemoryBind> levels;
    std::vector<VkSparseMemoryBind> tails;
    VkDeviceSize bytes = 0;
};

std::optional<SparseLevelBinds> PlanSparseLevels(VkExtent3D extent, std::uint32_t mipLevels, std::uint32_t arrayLayers, VkDeviceSize alignment, std::span<const VkSparseImageMemoryRequirements> requirements, std::uint32_t firstLevel, VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT, std::uint32_t imageLayers = 0);
bool SparseLayersShareTail(std::span<const VkSparseImageMemoryRequirements> requirements, std::uint32_t mipLevels, VkImageAspectFlags aspect);
bool SparseImageSupported(const Context& context, const VkImageCreateInfo& info, VkImageAspectFlags aspect);
std::vector<VkSparseImageMemoryRequirements> SparseRequirements(const Context& context, VkImage image);
struct OwnedImage;
VkDeviceSize BindSparseLevels(const Context& context, OwnedImage& owned, SparseLevelBinds& plan, const VkMemoryRequirements& requirements);
bool ClearKeepsDenormals(const Context& context, VkFormat format);
bool IntegerFormat(VkFormat format);
bool ClearColorForTexel(VkFormat format, std::uint32_t elementBytes, std::span<const std::uint32_t, 4> pattern, VkClearColorValue& clear);

// A sampled texture's own VkImage with its memory, shared with the recorder while a recorded upload
// still writes it (see the snapshot constructor), so the texture may go before the batch completes.
struct OwnedImage {
    OwnedImage(const Context& context, VkImage image, VkDeviceMemory memory) : context(context), image(image), memory(memory) {}
    OwnedImage(const OwnedImage&) = delete;
    OwnedImage& operator=(const OwnedImage&) = delete;
    ~OwnedImage();
    void Allocate(const Context& device, const VkImageCreateInfo& imageInfo, const char* operation, bool newImage = false, bool budgeted = false);
    void CountSampled();
    std::optional<std::uint32_t> MemoryHeap() const;
    Context context;
    VkImage image;
    VkDeviceMemory memory;
    VkDeviceSize memoryBytes = 0;
    std::uint32_t memoryType = 0;
    bool countedSampled = false;
    ImageAllocation allocation;
};

class Texture {
public:
    Texture(const Context& context, TextureDetiler& detiler, const GuestTextureResource& descriptor, VkComponentMapping components, std::span<const std::byte> snapshot, bool depthCompare = false, bool layerRows = false, const VkClearColorValue* clear = nullptr, std::optional<std::span<const std::uint32_t>> packedSlabs = std::nullopt, std::span<const HostImportCopy> sources = {}, bool unormView = false);
    Texture(const Context& context, TextureDetiler& detiler, const GuestTextureResource& descriptor, VkComponentMapping components, std::shared_ptr<Buffer> staging, bool depthCompare = false, bool layerRows = false, std::optional<std::span<const std::uint32_t>> packedSlabs = std::nullopt, bool unormView = false);
    Texture(const Context& context, const std::shared_ptr<ResidentColor>& source, const GuestTextureResource& descriptor, VkComponentMapping components);
    // A view of a storage image's own VkImage: the sampled texture follows the image's content, so a
    // compute pass writing it and the next pass sampling it share one image and copy nothing.
    // CanCopyFrom says whether the two descriptors address the same surface compatibly.
    Texture(const Context& context, const std::shared_ptr<StorageTexture>& source, const GuestTextureResource& descriptor, VkComponentMapping components);
    Texture(const Context& context, VkImage depthImage, VkFormat depthFormat, VkImageAspectFlags aspect, VkComponentMapping components, VkImageViewType viewType = VK_IMAGE_VIEW_TYPE_2D, std::uint32_t baseLayer = 0, std::shared_ptr<OwnedImage> owner = {}, VkImageUsageFlags usage = 0, std::uint32_t layerCount = VK_REMAINING_ARRAY_LAYERS);
    struct DepthCopyTag {};
    Texture(const Context& context, const std::shared_ptr<StorageTexture>& source, const GuestTextureResource& descriptor, VkComponentMapping components, DepthCopyTag);
    struct SrgbExpandTag {};
    Texture(const Context& context, const std::shared_ptr<StorageTexture>& source, const GuestTextureResource& descriptor, VkComponentMapping components, SrgbExpandTag);
    static bool CanSrgbExpandFrom(const Context& context, const StorageTexture& source, const GuestTextureResource& descriptor);
    static VkFormat DepthCopyFormat(VkFormat colorFormat);
    static bool CanDepthCopyFrom(const StorageTexture& source, const GuestTextureResource& descriptor);
    struct BlockCopyTag {};
    Texture(const Context& context, const std::shared_ptr<StorageTexture>& source, const GuestTextureResource& descriptor, VkComponentMapping components, BlockCopyTag, bool unormView = false);
    static bool CanBlockCopyFrom(const StorageTexture& source, const GuestTextureResource& descriptor);
    struct RepackCopyTag {};
    Texture(const Context& context, const std::shared_ptr<StorageTexture>& source, const GuestTextureResource& descriptor, VkComponentMapping components, RepackCopyTag);
    static bool CanRepackCopyFrom(const StorageTexture& source, const GuestTextureResource& descriptor);
    bool IsDepthCopy() const { return perUseCopy == PerUseCopy::RefreshedOnReuse; }
    bool RefreshDepthCopy();
    struct DepthCopyCounts {
        std::uint64_t textures;
        std::uint64_t refreshes;
    };
    static DepthCopyCounts TakeDepthCopyCounts();
    static bool CanCopyFrom(const StorageTexture& source, const GuestTextureResource& descriptor);
    ~Texture();
    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;

    VkImageView View() const;
    VkImageView FirstLayerView() const { return firstLayerView; }
    VkImageView BaseLevelView() const;
    bool HasSrgbView() const { return srgbInfo.has_value(); }
    bool HasUnormView() const { return unormInfo.has_value(); }
    bool HasArrayView() const { return arrayInfo.has_value(); }
    VkImageView ArrayView() const;
    VkImageView SrgbView(bool firstLayer, bool baseLevel) const;
    VkImageView SampledGammaView(bool firstLayer, bool baseLevel, bool srgb) const;
    struct ViewRange {
        VkImageViewType type;
        std::uint32_t levels;
        std::uint32_t layers;
    };
    ViewRange SampledViewRange(bool firstLayer) const { return firstLayer ? firstLayerRange : viewRange; }
    // The layout the image is kept in while sampled.
    VkImageLayout Layout() const { return layout; }
    VkDeviceSize AllocationBytes() const { return allocationBytes; }
    std::optional<std::uint32_t> AllocationHeap() const { return owned ? owned->MemoryHeap() : std::nullopt; }
    VkFormat ViewFormat() const { return viewFormat; }
    const VkComponentMapping& ViewComponents() const { return viewComponents; }
    // Whether this texture is a view of a storage image (no snapshot of its own).
    bool ViewsStorageImage() const { return storageSource != nullptr; }
    const StorageTexture* StorageSource() const { return storageSource.get(); }
    bool ViewsExternalImage() const { return image == VK_NULL_HANDLE && storageSource == nullptr; }
    const OwnedImage* Owner() const { return owned.get(); }
    const std::shared_ptr<StorageTexture>& SharedStorageSource() const { return storageSource; }
    // The last key scan of the sampled surface (ProvedClearKeys), for surfaces whose keys are not
    // the source image's own (snapshots, views over other metadata); one per cache entry, so every
    // object binding the texture shares it. Under GuestMemory::GpuMutex only.
    DccKeyProof& KeyProof() const { return keyProof; }
    enum class PerUseCopy : std::uint8_t { None, RefreshedOnReuse, RemadePerUse };
    PerUseCopy CopyKind() const { return perUseCopy; }
    bool RefreshedPerUse() const { return perUseCopy == PerUseCopy::RemadePerUse; }
    void MarkRefreshedPerUse() { perUseCopy = PerUseCopy::RemadePerUse; }
    void SetReuseLookup(std::function<std::shared_ptr<Texture>()> lookup) { reuseLookup = std::move(lookup); }
    bool HasReuseLookup() const { return static_cast<bool>(reuseLookup); }
    bool ReuseLookupHolds() const;
    struct ReuseLookupCounts {
        std::uint64_t held;
        std::uint64_t changed;
    };
    static ReuseLookupCounts TakeReuseLookupCounts();
    bool Released() const { return released.load(std::memory_order_acquire); }
    void MarkReleased() { released.store(true, std::memory_order_release); }
    struct KeptUse {
        std::uint64_t present;
        std::chrono::steady_clock::time_point used;
    };
    void NoteKept() const;
    KeptUse LastKept() const { return {keptPresent.load(std::memory_order_relaxed), std::chrono::steady_clock::time_point(std::chrono::steady_clock::duration(keptAt.load(std::memory_order_relaxed)))}; }

private:
    Texture(const Context& context, TextureDetiler& detiler, const GuestTextureResource& descriptor, VkComponentMapping components, std::span<const std::byte> snapshot, std::shared_ptr<Buffer> staging, bool depthCompare, bool layerRows, const VkClearColorValue* clear, std::optional<std::span<const std::uint32_t>> packedSlabs, std::span<const HostImportCopy> sources, bool unormView);
    void release() noexcept;
    bool refreshBlockCopy();
    bool refreshSrgbExpand();
    void createFirstLayerView(const GuestTextureResource& descriptor, VkImageViewCreateInfo viewInfo);
    void prepareBaseLevelView(const GuestTextureResource& descriptor, VkImageViewCreateInfo viewInfo);
    void prepareSrgbView(const GuestTextureResource& descriptor, VkImageViewCreateInfo viewInfo, bool unormView = false);

    // Held by value: cached textures outlive the Context of the draw that created them.
    Context context;
    mutable std::atomic<std::uint64_t> keptPresent{0};
    mutable std::atomic<std::chrono::steady_clock::rep> keptAt{0};
    mutable DccKeyProof keyProof;
    // The snapshot constructor's image (null for a view of a storage image); `owned` frees it.
    VkImage image = VK_NULL_HANDLE;
    std::shared_ptr<OwnedImage> owned;
    VkImageView view = VK_NULL_HANDLE;
    VkImageView firstLayerView = VK_NULL_HANDLE;
    ViewRange viewRange{};
    ViewRange firstLayerRange{};
    std::optional<VkImageViewCreateInfo> baseLevelInfo;
    mutable std::mutex baseLevelMutex;
    mutable VkImageView baseLevelView = VK_NULL_HANDLE;
    std::optional<VkImageViewCreateInfo> srgbInfo;
    std::optional<VkImageViewCreateInfo> unormInfo;
    float srgbMinLod = 0.0f;
    mutable std::mutex srgbMutex;
    mutable std::array<VkImageView, 3> srgbViews{};
    mutable std::array<VkImageView, 3> unormViews{};
    std::optional<VkImageViewCreateInfo> arrayInfo;
    float arrayMinLod = 0.0f;
    mutable std::mutex arrayMutex;
    mutable VkImageView arrayView = VK_NULL_HANDLE;
    VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkDeviceSize allocationBytes = 0;
    VkFormat viewFormat = VK_FORMAT_UNDEFINED;
    VkComponentMapping viewComponents{};
    std::shared_ptr<ResidentColor> source;
    std::shared_ptr<StorageTexture> storageSource;
    std::unique_ptr<CommandBatch> upload;
    PerUseCopy perUseCopy = PerUseCopy::None;
    std::function<std::shared_ptr<Texture>()> reuseLookup;
    std::atomic<bool> released{false};
    bool copiedOnce = false;
    bool srgbExpand = false;
    GuestTextureResource sourceDescriptor{};
    std::uint64_t copiedVersion = 0;
    VkFormat depthFormat = VK_FORMAT_UNDEFINED;
    VkFormat blockFormat = VK_FORMAT_UNDEFINED;
    bool repackCopy = false;
    TextureRepack copyRepack = TextureRepack::Float10_11_11;
    std::uint32_t copyWidth = 0, copyHeight = 0, copyLevels = 0, copyLayers = 0, copyElementBytes = 0;
    std::uint32_t copyTexelsPerElement = 4;
    std::uint32_t copyDepth = 1;
};

VkFormat AttachmentProxyFormat(const Context& context, VkFormat format);
VkFormat SrgbTwinFormat(const Context& context, VkFormat format, bool unormView = false);

// A guest texture a shader writes through a storage image. It is uploaded like a sampled texture;
// after the GPU work completes its results are stored to guest memory (retiled, changed bytes only),
// either at once (WriteBack) or deferred: MarkDirty keeps them on the GPU until something reads that
// memory (FlushPending, through the GuestMemory flush hook), the image is refreshed after a CPU write,
// or it leaves the cache. Dispatches reusing the image meanwhile skip the round trip entirely.
class TextureWriteBackObserver : public std::enable_shared_from_this<TextureWriteBackObserver> {
public:
    using Sink = std::function<void(std::uint64_t, std::span<const std::byte>)>;
    using Report = std::function<void(const Sink&)>;
    explicit TextureWriteBackObserver(Sink sink) : sink(std::move(sink)) {}
    void Record(Recorder* recorder, Report report);
    void Store(std::uint64_t address, std::span<const std::byte> bytes);
    bool Await();

private:
    struct Write {
        Recorder* recorder;
        std::weak_ptr<Report> scheduled;
        Report ready;
    };
    void drain();
    Sink sink;
    std::deque<Write> writes;
    bool failed = false;
};

class StorageTexture : public std::enable_shared_from_this<StorageTexture> {
public:
    struct CreationHandOver {
        DccKeys keys = DccKeys::Uncompressed;
        std::vector<std::shared_ptr<StorageTexture>> sources;
        std::shared_ptr<StorageTexture> detached;
        bool handed = false;
        CreationHandOver() = default;
        CreationHandOver(CreationHandOver&&) = default;
        CreationHandOver& operator=(CreationHandOver&&) = default;
        ~CreationHandOver();
    };
    static std::shared_ptr<StorageTexture> Create(const Context& context, TextureDetiler& detiler, const GuestTextureResource& descriptor, std::uint32_t mipLevel);
    static std::shared_ptr<StorageTexture> CreateRaw16Depth(const Context& context, TextureDetiler& detiler, const GuestTextureResource& descriptor, std::uint32_t mipLevel);
    static CreationHandOver PrepareCreation(const Context& context, const GuestTextureResource& descriptor, std::uint64_t guestBytes, std::shared_ptr<StorageTexture> detached, bool& flushed);
    void AdoptHandOver(CreationHandOver handOver);
    ~StorageTexture();
    StorageTexture(const StorageTexture&) = delete;
    StorageTexture& operator=(const StorageTexture&) = delete;

    VkImageView View() const;
    // The image holds every mip of the surface; one storage view per written mip is made on demand,
    // so successive mip writes of a chain share one image and one write-back.
    VkImageView View(std::uint32_t mip);
    VkImageView FirstLayerView(std::uint32_t mip);
    VkImageView StorageView(std::uint32_t mip, bool firstLayer, bool uintStorage = false, bool layered = false);
    VkImageView ElementView();
    VkImageView AtomicView(std::uint32_t mip, bool firstLayer, bool layered = false);
    VkImageView Atomic64View(std::uint32_t mip, bool firstLayer, bool layered = false);
    // Render targets live in the same images: draws attach mip 0 through a view of the color
    // buffer's format and mark the image dirty like a storage write.
    bool Attachable() const { return attachable; }
    VkImageView AttachmentView(VkFormat format, std::uint32_t mip = 0, std::uint32_t depthSlice = 0, std::uint32_t layers = 1, std::uint32_t layer = 0);
    VkImageView AttachmentProxyView();
    std::shared_ptr<SampleZeroColor> SampleZeroAttachment(VkFormat format, std::uint32_t mip, std::uint32_t layer, std::uint32_t samples);
    void RecordAttachmentProxyLoad(VkCommandBuffer commands, VkImageLayout attachmentLayout) const;
    void RecordAttachmentProxyStore(VkCommandBuffer commands, VkImageLayout attachmentLayout) const;
    void WriteBack();
    // Deferred write-back (APS5_EAGER_WRITEBACK=1 stores at once instead).
    void MarkDirty(std::optional<std::uint64_t> streamPosition = std::nullopt);
    void RequireDccKeysWritableForFirstWrite() const;
    void MarkWholeWritten(std::optional<std::uint64_t> streamPosition = std::nullopt);
    void MarkUnitsWritten(const std::vector<bool>& units, std::optional<std::uint64_t> streamPosition = std::nullopt);
    std::vector<VkRect2D> UnitRects(const std::vector<bool>& units) const;
    bool BlockUnits() const { return blockUnits; }
    std::uint32_t TrackedUnits() const { return trackedLayers; }
    void MarkSliceDirty(std::uint32_t slice, std::uint32_t count = 1);
    bool MarkDrawn(std::uint32_t slice, std::uint32_t count, VkRect2D scissor);
    void Flush(const char* reason = "cache eviction");
    void Evict(const char* reason);
    void Detach();
    bool Dirty() const;
    bool HasUnstoredResults() const;
    bool CanReclaimCompleted(const Recorder& recorder) const;
    // Stores every pending image overlapping the range, except `except`; returns whether any was.
    // Stores into host-imported memory are recorded (not waited for): a CPU reader syncs afterwards.
    // Then the unit shadows over the range are published into their imports as `scope` says (see
    // UnitShadow.hpp; the reason string picks the publish reason), `published` receiving whether
    // any unit was: a reader of the import must sync for a publish as for a store. Only images
    // with a pending unit inside the range are stored (APS5_NO_FLUSH_PRETEST=1 lists every
    // overlapping pending image, as before).
    static bool FlushPending(std::uint64_t address, std::size_t bytes, const StorageTexture* except = nullptr, const char* reason = "memory access", PublishScope scope = PublishScope::Whole, bool* published = nullptr, bool waited = false, VkDevice device = VK_NULL_HANDLE);
    static bool FlushPendingForGpuAccess(std::uint64_t address, std::size_t bytes, const char* reason);
    static void FlushAllPending(const char* reason, VkDevice device = VK_NULL_HANDLE);
    static bool FlushAllPendingUntil(const char* reason, const std::function<bool()>& stop, VkDevice device = VK_NULL_HANDLE);
    static bool WaitForFlushing(std::uint64_t address, std::size_t bytes, const StorageTexture* except = nullptr);
    static void InstallUnwatchHook();
    static void SaveBeforeUnwatch(std::uint64_t address, std::size_t bytes);
    static bool UnwatchHookLocksGpu(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges);
    static void AgeTrafficReportForTest(std::chrono::steady_clock::duration age);
    static void SetPublishHookForTest(void (*hook)());
    static void SetFlushSelectedHookForTest(void (*hook)());
    static void SetFlushingHookForTest(void (*hook)());
    static void SetPendingHookForTest(void (*hook)(std::uint64_t address, std::size_t bytes));
    static void SetFlushingRangeHookForTest(void (*hook)(std::uint64_t address, std::size_t bytes));
    static void SetFlushingCheckHookForTest(void (*hook)(std::uint64_t address, std::size_t bytes));
    static constexpr std::uint64_t SmallStoreBytes = 64 * 1024;
    static constexpr std::uint64_t OccasionalStoreBytes = 1024 * 1024;
    static constexpr std::uint64_t FirstStoreBytes = 64 * 1024 * 1024;
    static constexpr std::uint64_t OccasionalWriteFlips = 8;
    static std::size_t StoreSmallPending(const char* reason);
    static void StoreReadbackBeforeLabel(const char* reason, VkDevice device = VK_NULL_HANDLE, bool completionLabel = false);
    static std::size_t StoreDrawnLinear(const char* reason);
    static void NoteFlip();
    static std::uint64_t FlipSerial();
    static std::size_t StoreDrawnLinearTouching(const char* reason, const std::function<bool(std::uint64_t, std::uint64_t)>& touches, bool all);
    static bool AnyPending();
    static void FlushDumpSelected(const char* reason);
    static bool StoreAtFlipRequested(const char* value);
    static bool StoreAtLabelRequested(const char* value);
    // See PendingSerial: a change of a surface's source outside the registry (a unit shadow
    // retile) moves it too.
    static void BumpPendingSerial();
    // Whether an image with results pending, or one a FlushPending is storing right now, overlaps
    // any of the [begin, end) ranges: one acquisition of the registry's mutex.
    static bool AnyPendingOverlaps(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges);
    static bool AnyPendingInside(std::uint64_t address, std::size_t bytes, const StorageTexture* except);
    static bool AnyPendingInside(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges);
    static void AppendPendingRanges(std::uint64_t address, std::size_t bytes, std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges);
    static bool AnyPendingUnitsOverlap(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges);
    static bool AnyLiveOverlaps(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges);
    static std::uint64_t StampKeepingNewerResults(std::uint64_t address, std::size_t bytes, std::uint64_t recorded, const std::function<std::uint64_t()>& stamp);
    // Moves with every change of the pending registry (an image marked dirty, stored, flushed or
    // dropped; after the store for a flush), bumped under the registry's mutex with the change, so
    // a reader that loads it before and after its own reads knows the registry it consulted stayed
    // as it was, and one that finds it unchanged since an earlier read knows the registry is what
    // it was then.
    static std::uint64_t PendingSerial();
    static bool PendingClearOnThread(std::uint64_t address, std::size_t bytes);
    static std::uint64_t OwnPendingMoves();
    static std::uint64_t OwnRefreshWork();
    static void NoteRefreshWork();
    // One registry scan for several ranges (the fast Revalidate): each query's `overlaps` receives
    // whether an image other than `except` has results pending, or is being stored right now, over
    // [begin, end), and `found` the image FindPending would return for the range (null: none);
    // returns whether every query's `pending` image, when given, is still that image.
    struct PendingQuery {
        std::uint64_t begin;
        std::uint64_t end;
        const StorageTexture* except;
        const StorageTexture* pending;
        bool overlaps;
        const StorageTexture* found = nullptr;
    };
    static bool ScanPending(std::span<PendingQuery> queries);
    // APS5_PROFILE_DRAW, for the flush hook's recorded-store attribution ([hooksync]): the pending
    // images overlapping a CPU access, whether a store of them would leave every 64 KiB block of the
    // access to the CPU (the write-back keep rule, after an uncached collect; a generation-0 layer
    // is stored whole), and how many of them no consumer proved current for DeadImagePresents
    // presents. No state changes.
    struct AccessClassification {
        std::size_t images = 0;
        std::size_t dead = 0;
        std::size_t live = 0;
        bool allCpuWritten = false;
        // Accesses over a megabyte are not scanned.
        bool checked = false;
    };
    static constexpr std::uint64_t DeadImagePresents = 2;
    static constexpr std::uint64_t CapIdlePresents = 120;
    static void ClassifyAccess(std::uint64_t address, std::size_t bytes, AccessClassification& out);
    // The flush hook's skip (C4, Recorder.cpp FlushForAccess): whether every image FlushPending
    // would store for the access keeps every 64 KiB block of it (the keep rule of writeBackLayers,
    // decided after an uncached collect over the access), so
    // the access reads the same bytes with or without the store and the images stay pending, dirty
    // and at their generation, except the layers a store for the access would leave empty-handed
    // (evictStale; `evicted` receives the images that left the registry so). False when no image
    // overlaps (`images` receives how many do), for an access over ClassifyLimit, or with a
    // generation-0 layer (stored whole). The decision is taken under GuestMemory::GpuMutex (a
    // short hold, no GPU wait), the collect before it.
    static constexpr std::size_t ClassifyLimit = 1u << 20u;
    static bool AccessKeptByCpu(std::uint64_t address, std::size_t bytes, std::size_t* images = nullptr, std::size_t* evicted = nullptr);
    // FlushPending's publish of the unit shadows over the range without the image stores (what it
    // does when it lists no image, and all an access AccessKeptByCpu approved needs): whether any
    // unit was published.
    static bool PublishShadowsOnly(std::uint64_t address, std::size_t bytes, PublishScope scope, const char* reason = "memory access", bool waited = false);
    class MirrorPublishScope {
    public:
        MirrorPublishScope(std::vector<std::shared_ptr<StorageTexture>>& deferred, std::uint64_t address, std::size_t bytes);
        ~MirrorPublishScope();
        MirrorPublishScope(const MirrorPublishScope&) = delete;
        MirrorPublishScope& operator=(const MirrorPublishScope&) = delete;

    private:
        MirrorPublishScope* previous;
        std::vector<std::shared_ptr<StorageTexture>>& deferred;
        std::uint64_t address;
        std::size_t bytes;
        friend class StorageTexture;
    };
    static bool MirrorPublishEnabled();
    static bool DeferToMirror(std::uint64_t address, std::size_t bytes);
    std::optional<std::vector<std::pair<std::uint64_t, std::uint64_t>>> MirrorPublishRanges(std::uint64_t begin, std::uint64_t end) const;
    struct MirrorTarget {
        VkBuffer buffer = VK_NULL_HANDLE;
        std::uint64_t origin = 0;
        std::uint64_t serial = 0;
        std::uint64_t uploads = 0;
        std::shared_ptr<void> keep;
    };
    bool MirrorPublishCurrent(const MirrorTarget& target, std::uint64_t begin, std::uint64_t end) const;
    std::uint64_t PublishIntoMirror(const MirrorTarget& target, std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges, std::uint64_t begin, std::uint64_t end);
    enum class MirrorFallback : std::uint8_t { ReadTrap, DccKeys, DrawnRect, Unwatched, NoGeneration, Copied, Written, Untracked, NoRecorder, Unsettled, Count };
    static constexpr std::size_t MirrorFallbackReasons = static_cast<std::size_t>(MirrorFallback::Count);
    static const char* MirrorFallbackName(MirrorFallback reason);
    struct MirrorPublishCounts {
        std::uint64_t published = 0;
        std::uint64_t bytes = 0;
        std::uint64_t skipped = 0;
        std::uint64_t fallbacks = 0;
        std::uint64_t refreshed = 0;
        std::array<std::uint64_t, MirrorFallbackReasons> reasons{};
        std::array<std::uint64_t, MirrorFallbackReasons> reasonBytes{};
    };
    static MirrorPublishCounts MirrorPublishTotals();
    static void NoteMirrorPublishFallback(MirrorFallback reason, std::uint64_t bytes);
    static void NoteMirrorPublishRefresh();
    // For the [hooksync] recorded-store line: images a FlushPending stored after a hook skip of
    // theirs (AccessKeptByCpu), of which by the hook for the same read site as the last skip; 10 s deltas.
    struct HookSkipCounts {
        std::uint64_t flushedAfterSkip;
        std::uint64_t flushedAfterSkipSameSite;
    };
    static HookSkipCounts TakeHookSkipCounts();
    struct OrderedSkipCounts {
        std::uint64_t flushes;
        std::uint64_t refreshes;
    };
    static OrderedSkipCounts TakeOrderedSkipCounts();
    static std::uint64_t GpuClears();
    static void SetFlushFailureForTest(bool fail);
    static int TakeFlushFailureForTest();
    static void SetStoreFailureForTest(bool fail);
    static bool OrderedFlushArmedForTest();
    struct DrawnStoreCounts {
        std::uint64_t stores;
        std::uint64_t regions;
    };
    static DrawnStoreCounts TakeDrawnStoreCounts();
    // A consumer found the image current and used it (Refresh, the fast revalidation).
    void NoteProved() const;
    std::uint64_t ProvedPresent() const { return provedPresent.load(std::memory_order_relaxed); }
    void NoteUsed(std::uint64_t submittedBatches) const {
        if (!usedUnlisted.load(std::memory_order_relaxed)) usedUnlisted.store(true, std::memory_order_relaxed);
        if (usedAtBatch.load(std::memory_order_relaxed) != submittedBatches) usedAtBatch.store(submittedBatches, std::memory_order_relaxed);
    }
    std::uint64_t UsedAtBatch() const { return usedAtBatch.load(std::memory_order_relaxed); }
    bool TakeUsed() const { return usedUnlisted.load(std::memory_order_relaxed) && usedUnlisted.exchange(false, std::memory_order_relaxed); }
    // Whether the storage cache holds this image (set and cleared by the cache under its mutex, the
    // clear before the eviction's flush): what a lookup of its surface would return.
    bool Cached() const { return cached.load(std::memory_order_acquire); }
    void SetCached(bool value) { cached.store(value, std::memory_order_release); }
    // The pending image whose surface starts at `address` and covers at least `bytes` (a mip chain
    // contains a descriptor of its first mips), if any; the caller decides whether the geometry fits
    // (Texture::CanCopyFrom, ResidentPresentable).
    static std::shared_ptr<StorageTexture> FindPending(std::uint64_t address, std::uint64_t bytes);
    bool PendingOverlapsRange(std::uint64_t address, std::size_t bytes) const;
    bool IsPendingAlias(const StorageTexture& pending) const;
    VkDevice Device() const;
    static std::uint64_t EightBitWrites();
    static std::shared_ptr<StorageTexture> FindPendingSlice(std::uint64_t address, std::uint64_t bytes);
    struct WriteRecord {
        std::uint32_t width;
        std::uint32_t height;
        TextureTileMode tileMode;
        TextureDimension dimension;
        std::uint32_t format;
        std::uint64_t serial;
    };
    static std::optional<WriteRecord> LastWrite(std::uint64_t address);
    // How a buffer fill of [address, address + bytes) (Driver.cpp's fill HLE) meets the storage
    // images alive: none of them; a whole surface (Exact) or one array layer of a surface (Layer),
    // `image` and `layer` naming it, whatever other images lie over the range (`others`, of which
    // `inside` wholly inside it: stale images of earlier uses of the memory, which the title's
    // transient allocator hands out again); otherwise part of one image (the fill inside the
    // surface, the surface inside the fill, or straddling), several, or a fill of one surface's DCC
    // keys (Keys: at its dccAddress and at least one key long, and while other images overlap it no
    // longer than its key extent; see keysFillMatches). Images the cache let go (see Flush) do not count.
    enum class FillCover { None, Exact, Inside, Around, Straddle, Several, Keys, Layer };
    struct FillCoverage {
        FillCover cover = FillCover::None;
        std::shared_ptr<StorageTexture> image;
        std::uint32_t layer = 0;
        std::size_t others = 0;
        std::size_t inside = 0;
    };
    static FillCoverage ClassifyFill(std::uint64_t address, std::size_t bytes);
    static std::size_t NoteKeysFill(std::uint64_t address, std::size_t bytes, std::uint8_t key);
    struct DccKeyWriterHit {
        std::uint64_t surfaceAddress;
        std::uint64_t surfaceBytes;
        std::uint64_t keysAddress;
        std::uint64_t keysBytes;
        DccKeys uploadedKeys;
        std::uint64_t writeBegin;
        std::uint64_t writeEnd;
        std::uint64_t hitBegin;
        std::uint64_t hitEnd;
    };
    static std::vector<DccKeyWriterHit> DccKeyWriterHits(std::span<const std::pair<std::uint64_t, std::uint64_t>> writes);
    static void TraceDccKeyWriters(const char* writer, std::span<const std::pair<std::uint64_t, std::uint64_t>> writes);
    static std::size_t ClearByKeysFill(std::uint64_t address, std::size_t bytes, std::uint8_t key);
    // Results pending in images lying wholly inside the range are dead (a fill overwrites every
    // byte of them): they are dropped instead of stored. Returns how many images were.
    static std::size_t DiscardPendingInside(std::uint64_t address, std::size_t bytes);
    static bool Created();
    static void NoteUnmapped(std::uint64_t address, std::size_t bytes);
    struct OverwriteClaim {
        std::uint64_t baseAddress = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> bytes;
    };
    static const OverwriteClaim*& ClaimedOverwrite();
    class OverwriteScope {
    public:
        explicit OverwriteScope(const OverwriteClaim* claim) : previous(ClaimedOverwrite()) { ClaimedOverwrite() = claim; }
        ~OverwriteScope() { ClaimedOverwrite() = previous; }
        OverwriteScope(const OverwriteScope&) = delete;
        OverwriteScope& operator=(const OverwriteScope&) = delete;

    private:
        const OverwriteClaim* previous;
    };
    static std::size_t DiscardPendingCovered(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges, const StorageTexture* self);
    void ForgetUpload();
    // A fill of the whole surface (`layer` WholeImage) or of one array layer with the 16-byte
    // `pattern`, done as a GPU clear of the image instead of a store into guest memory: the
    // pattern must be one texel of the storage format repeated, exactly representable as a clear
    // value, the surface's DCC keys (if any) must read as uncompressed and not be written by
    // recorded work, the memory must be host-imported so the write-back that eventually publishes
    // the texels is GPU-direct, and for one layer the rest of the surface must be unchanged since
    // the image matched it. Records into the active recorder under GuestMemory::GpuMutex and leaves
    // the image dirty like a shader write: the guest bytes follow through the deferred write-back,
    // the range is stamped written so every other reader of it (other images over the memory,
    // captures, snapshots) takes the bytes through the flush hook, and this image alone is current.
    // False, naming why in `refusal`, when the fill must be stored as before.
    static constexpr std::uint32_t WholeImage = ~0u;
    using FillBytes = std::function<void(std::uint64_t address, std::size_t bytes)>;
    bool FillClear(std::span<const std::uint32_t, 4> pattern, std::uint32_t layer, const char*& refusal, bool allowRegisterClear = false, const FillBytes& fillBetweenTexels = {});
    bool ClearMip(const std::array<std::byte, 16>& texel, std::uint32_t level, bool verifiedCodeClear, const char*& refusal);
    // The cached, live image whose surface is exactly [address, address + bytes), if any (the newest
    // of several: see ClassifyFill).
    static std::shared_ptr<StorageTexture> FindLive(std::uint64_t address, std::uint64_t bytes);
    static std::pair<VkDeviceSize, VkDeviceSize> CachedMemoryOnHeap(VkDevice device, std::uint32_t heap);
    static std::vector<std::pair<std::shared_ptr<StorageTexture>, std::vector<bool>>> DepthPlaneWriters(const StorageTexture& mirror, const std::vector<bool>& units);
    static std::uint64_t LiveBudgetBytes();
    static std::uint64_t LiveBudgetBytes(VkDevice device, std::uint32_t heap);
    static std::pair<std::size_t, std::uint64_t> LiveUncached(VkDevice device);
    // Whether the two surfaces differ in nothing but their address (and DCC metadata).
    bool SameSurfaceShape(const StorageTexture& other) const;
    bool ImageCoversGuestBytes() const;
    // The copy HLE's buffer copy of one whole surface into another (VulkanDevice::CopyBuffer,
    // APS5_NO_COPY_ALIAS=1 disables): the source image's content is copied on the device into this
    // image, which is then dirty like a shader-written one (the guest bytes follow through the
    // deferred write-back; the range is stamped so every other reader takes them through the flush
    // hook), and the source's pending results stay pending. The shapes must match, neither surface
    // may carry DCC metadata, and this surface must be host-imported (the write-back is GPU-direct).
    // False, naming why, when the copy must be a transfer.
    bool CopyFrom(StorageTexture& source, const char*& refusal);
    static const char* CopyRefusal(const Context& context, const StorageTexture* destination, const StorageTexture& source, std::uint64_t address);
    VkImage Image() const { return image; }
    VkImage Image(std::uint32_t mip) const;
    std::uint32_t ImageMipLevel(std::uint32_t mip) const;
    const GuestTextureResource& Descriptor() const { return descriptor; }
    std::size_t GuestCopyCapacity() const { return original.capacity(); }
    std::uint32_t ImageLayers() const { return geometry.imageLayers; }
    std::uint32_t ImageDepth() const { return geometry.imageDepth; }
    VkFormat ImageFormat() const { return imageFormat; }
    bool AllowsViewFormat(VkFormat format) const;
    bool AllowsSampledFormat(std::uint32_t guestFormat) const;
    // Content version: advances when the image is re-uploaded or a shader wrote it. Together with
    // Generation (the write generation guest memory was last known to match the content at) it
    // validates textures copied from this image.
    std::uint64_t Version() const { return version; }
    std::uint64_t WritePosition() const { return writePosition; }
    std::uint64_t Generation() const { return generation; }
    std::uint64_t GenerationFor(std::uint64_t address, std::uint64_t bytes) const;
    // The DCC keys the content was uploaded under and the last scan of the surface's keys
    // (ProvedClearKeys): Refresh's own key rule for the fast revalidation. Under
    // GuestMemory::GpuMutex only, as Refresh is; never from a build's stage A.
    DccKeys UploadedKeys() const { return uploadedKeys; }
    DccKeys FilledKeys() const { return filledKeys; }
    bool GuestSnapshotValid() const { return originalHolds(descriptor.baseAddress, static_cast<std::size_t>(guestBytes)); }
    void ShareWriteBackObserver(std::shared_ptr<TextureWriteBackObserver> observer) { writeBackObserver = std::move(observer); }
    void SetWriteBackObserver(TextureWriteBackObserver::Sink sink) { writeBackObserver = sink ? std::make_shared<TextureWriteBackObserver>(std::move(sink)) : nullptr; }
    bool AwaitWriteBackSnapshot() {
        const auto observer = writeBackObserver;
        return !observer || observer->Await();
    }
    DccKeyProof& KeyProof() const { return keyProof; }
    DccRangeProof& TargetKeyProof() const { return targetKeyProof; }
    DccKeys ProvedKeys() const;
    bool ServesKeysAt(std::uint64_t dccAddress, bool alphaOnMsb) const;
    std::array<std::pair<std::uint64_t, std::uint64_t>, 2> KeySpansServing(std::uint64_t dccAddress) const;
    // Brings the image up to date with guest memory before another use; returns whether its content
    // was still current (nothing uploaded).
    // Keeps the image current with guest memory (see GuestMemory::CollectWrites).
    bool Refresh();
    bool ChangedOutsideWatch() const;
    bool RefreshLayers(std::uint32_t first, std::uint32_t count);
    static void SetRefreshUnchangedHookForTest(void (*hook)(std::uint64_t address, std::size_t bytes));
    static std::uint64_t SinglePassMoves();
    static std::uint64_t SlabRetiles();
    static std::uint64_t PaddingSeedCopies();
    static std::uint64_t LinearImportRetiles();
    static std::uint64_t RefreshesProved();
    const char* RefreshObligation(std::uint32_t first = 0, std::uint32_t count = 0) const;
    bool OtherPendingOverlaps() const;
    static std::uint64_t ClearHandOvers();
    static std::uint64_t CreationHandOvers();
    static std::uint64_t HandedOverSuperseded();
    static void SetClearHandOver(bool enabled);
    static std::uint64_t UntrackedCompares();
    static std::uint64_t RewatchedConfirms();
    static std::uint64_t GuestSnapshots();
    static std::uint64_t OccasionalLabelStores();
    static std::uint64_t CompletionLabelStores();
    std::uint64_t GuestBytes() const;
    std::uint64_t BudgetBytes() const;
    std::uint64_t SampleZeroBytes() const;
    std::uint64_t HeldBytes() const { return BudgetBytes() + SampleZeroBytes(); }
    std::uint64_t HeldBytesOn(std::uint32_t heap) const;
    std::size_t OriginalSnapshotBytes() const { return original.capacity(); }
    std::size_t HeldBaselineBytes() const {
        std::size_t bytes = 0;
        for (const auto& digests : baselineDigests) bytes += digests.capacity() * sizeof(std::uint64_t);
        return bytes;
    }
    VkDeviceSize AllocationBytes() const { return memoryBytes + extraMipMemoryBytes; }
    VkDeviceSize AllocationBytesOnHeap(std::uint32_t heap) const;
    std::optional<std::uint32_t> MemoryHeap() const;
    VkDeviceSize AllocationFootprint() const;
    bool StandaloneAllocation() const { return imageAllocation && !imageAllocation.Slab(); }
    std::uint64_t StandaloneAllocationCount() const;
    VkDeviceSize StandaloneAllocationPages() const;

    bool AnyLayerPending() const;

private:
    std::atomic<std::uint64_t> provedEpoch{0};
    std::atomic<std::uint64_t> provedProof{0};
    std::atomic<std::uint64_t> provedPending{0};
    static std::shared_ptr<StorageTexture> CreateWithStorageFormat(const Context& context, TextureDetiler& detiler, const GuestTextureResource& descriptor, std::uint32_t mipLevel, VkFormat storageFormat, VkFormat guestTypedViewFormat = VK_FORMAT_UNDEFINED, VkFormat rawUINTViewFormat = VK_FORMAT_UNDEFINED);
    StorageTexture(const Context& context, TextureDetiler& detiler, const GuestTextureResource& descriptor, std::uint32_t mipLevel, VkFormat storageFormat = VK_FORMAT_UNDEFINED, VkFormat guestTypedViewFormat = VK_FORMAT_UNDEFINED, VkFormat rawUINTViewFormat = VK_FORMAT_UNDEFINED);
    std::pair<VkDeviceSize, VkDeviceSize> memoryOnHeapLocked(std::uint32_t heap) const;
    void countImageHeapBytesLocked(bool added) const;
    void allocateExtraMipImages(VkImageCreateInfo info);
    std::vector<std::pair<VkImage, bool>> imageAccesses(bool written) const;
    void imageBarrier(VkCommandBuffer commands, VkPipelineStageFlags source, VkPipelineStageFlags destination, VkDependencyFlags flags, std::uint32_t memoryCount, const VkMemoryBarrier* memoryBarriers, std::uint32_t bufferCount, const VkBufferMemoryBarrier* bufferBarriers, std::uint32_t imageCount, const VkImageMemoryBarrier* imageBarriers) const;
    void forEachCopyImage(std::span<const VkBufferImageCopy> regions, const auto& copy) const;
    void copyBufferToImage(VkCommandBuffer commands, VkBuffer source, std::span<const VkBufferImageCopy> regions) const;
    void copyImageToBuffer(VkCommandBuffer commands, VkBuffer destination, std::span<const VkBufferImageCopy> regions) const;
    void clearColorImage(VkCommandBuffer commands, VkImage destination, VkImageLayout layout, const VkClearColorValue* value, std::uint32_t count, const VkImageSubresourceRange* ranges) const;
    // The regions of every array layer, or of the tracked layers `layers` selects.
    std::vector<VkBufferImageCopy> CopyRegions(const std::vector<bool>* layers = nullptr) const;
    void upload(const std::vector<bool>* layers = nullptr);
    VkClearColorValue imageClearValue(VkClearColorValue value) const;
    void clearImage(VkCommandBuffer commands, VkClearColorValue value, const VkImageSubresourceRange& range);
    std::vector<bool> cpuUploadLayers(const std::vector<bool>& units) const;
    void captureGuestBytes(const std::vector<bool>* layers, bool keepWritten = false);
    bool keepWrittenSince(std::uint32_t unit);
    enum class BaselineMiss : std::uint8_t {
        None,
        LeftWatchWhilePending,
        SaveInFlight,
        SavedBytesDropped,
        NoUploadCopy,
        UploadCopyDiffers,
        NoUnwatchHash,
        UnwatchUnproven,
        UnwatchSawCpuWrites,
        UnwatchWhileSaved,
        HashDiffers,
    };
    static const char* BaselineMissText(BaselineMiss miss);
    BaselineMiss baselineMiss(std::uint32_t unit) const;
    bool unitChangedOutsideWatch(std::uint32_t unit) const;
    enum class StoreDiscard : std::uint8_t { None, Partial, Whole };
    std::uint64_t writableBytes(std::span<const std::pair<std::uint64_t, std::uint64_t>> writable, std::uint32_t unit) const;
    std::vector<StoreDiscard> discardedStores(std::uint32_t first, std::uint32_t last) const;
    void noteDiscarded(std::uint32_t unit, std::span<const std::pair<std::uint64_t, std::uint64_t>> writable);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> withoutDiscarded(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) const;
    void settleDiscarded(std::span<const std::uint32_t> units);
    std::array<std::uint64_t, 2> unitContentHash(std::uint32_t unit) const;
    void hashBeforeUnwatch(std::uint64_t address, std::size_t bytes, bool proven);
    void forgetUnwatchHash(std::uint32_t first, std::uint32_t count);
    void rebaseBeforeUnwatch(std::uint64_t address, std::size_t bytes, bool proven);
    void applyRebase(std::uint64_t ticket, std::uint32_t unit);
    void readBaseline(std::uint32_t unit);
    bool baselineHeld() const { return !baselineDigests.empty(); }
    bool matchesBaseline(std::uint32_t unit, std::uint64_t from, std::uint64_t to) const;
    void awaitRebase(std::uint32_t unit);
    bool originalHolds(std::uint64_t address, std::size_t bytes) const;
    bool guestBytesStillHeld() const;
    bool compareUntracked(std::uint64_t address, std::size_t bytes, std::span<std::uint8_t> changed, bool memoize = false) const;
    enum class RewatchProof { None, Unchanged, Changed };
    RewatchProof rewatchProof(std::uint64_t begin, std::uint64_t end, bool queried) const;
    void confirmRewatched(std::uint64_t spanBegin, std::span<std::uint8_t> stamped, std::span<std::uint8_t> cpu, std::vector<bool>* comparedUnits) const;
    // Stores the pending tracked layers overlapping [address, address + bytes) to guest memory; in
    // each, 64 KiB blocks the CPU wrote since the layer's generation keep the CPU's bytes. Block
    // units asked for in pieces too often are all stored at once for a while (the hysteresis:
    // APS5_BLOCK_WRITEBACK_PIECES within APS5_BLOCK_WRITEBACK_FRAMES presents, defaults 4 and 8;
    // APS5_BLOCK_WRITEBACK_EACH=1 stores the touched units only).
    static bool flushPending(std::uint64_t address, std::size_t bytes, const StorageTexture* except, const char* reason, PublishScope scope, bool* published, bool waited, VkDevice device, bool gpuAccess);
    void writeBack(std::uint64_t address, std::size_t bytes, bool gpuAccess = false);
    void writeBackLayers(const std::vector<bool>& layers, std::pair<std::uint64_t, std::uint64_t> accessBlocks = {});
    void noteGpuWrite(std::uint32_t first, std::uint32_t count);
    [[nodiscard]] bool keepGuestNewer(const std::vector<bool>& layers, std::vector<std::pair<std::uint64_t, std::uint64_t>>& stores, std::vector<bool>& skippedLayer, std::vector<bool>& cutLayer, bool byPage);
    struct SharedReadTrap {
        SharedReadTrap(std::uint64_t address, std::size_t bytes);
        SharedReadTrap(const SharedReadTrap&) = delete;
        SharedReadTrap& operator=(const SharedReadTrap&) = delete;
        ~SharedReadTrap();
        void Release() const;

        std::uint64_t address;
        std::size_t bytes;
        mutable std::atomic<bool> released{false};
    };

    void releaseOwnReadTrap(bool shared = false) const;
    void takeReadTraps(const StorageTexture& source, const std::vector<std::pair<std::uint64_t, std::uint64_t>>& superseded) const;
    bool guardsReads() const;
    bool takenOwnReadTrap() const;
    bool sharesReadTrap(const StorageTexture& other) const;
    void releaseReadTraps(bool sharingPages);
    void storeTrappedOverlaps(const char* reason);
    void storeLayers(const std::vector<bool>& layers, std::pair<std::uint64_t, std::uint64_t> accessBlocks = {});
    void storeUnits(const std::vector<bool>& layers, std::pair<std::uint64_t, std::uint64_t> accessBlocks, bool& dropped);
    bool changedByPartialStoreOnly(std::uint32_t layer) const;
    bool unchangedSinceBaseline(std::uint32_t unit, std::uint64_t from, std::uint64_t to) const;
    bool cpuLeftUnchanged(std::uint32_t layer, std::uint64_t from, std::uint64_t to, bool edge) const;
    bool storedOverByCpu(std::uint32_t unit, std::uint64_t from, std::uint64_t to) const;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> pagesLeftToGpu(std::uint32_t unit, std::uint64_t from, std::uint64_t to) const;
    bool keptByCpu(std::uint32_t unit, std::uint64_t from, std::uint64_t to) const;
    bool unitKeptByCpu(std::uint32_t unit) const;
    void saveBeforeUnwatch(std::uint64_t address, std::size_t bytes);
    void forgetKeptAtUnwatch(std::uint32_t unit);
    bool keptAtUnwatchHolds(std::uint64_t from, std::uint32_t unit) const;
    bool keptForCpu(std::uint32_t unit) const;
    // Drops the saved guest bytes of the units over [address, address + bytes) (another image's fill
    // or copy supersedes them there); the other units' bytes stay valid.
    void forgetSavedOver(std::uint64_t address, std::size_t bytes);
    // A write-back stored on the GPU over memory outside the write watch: the stored units' bytes are
    // copied from its retile scratch into `savedBytes` behind the store and become `original` once
    // the batch completed (`savedTicket` names that write-back per unit; anything that replaces or
    // drops a unit's saved bytes first clears it).
    std::vector<std::uint32_t> prepareStoredSave(const std::vector<bool>& layers, const std::vector<bool>& skippedLayer);
    void commitStoredSave(const std::vector<std::uint32_t>& units, const std::vector<std::pair<std::uint64_t, std::uint64_t>>& stored);
    void applyStoredSave(std::uint64_t ticket, const std::vector<std::uint32_t>& units, const std::shared_ptr<Buffer>& bytes);
    void cancelStoredSave(std::uint32_t unit);
    void cancelStoredSaves();
    void releaseUnheldOriginal();
    // Lets the batches holding the saves of the units `layers` selects (every unit for none) complete.
    void awaitStoredSave(const std::vector<bool>* layers);
    bool unitSettled(std::uint32_t unit) const;
    // Tracked units as 64 KiB write-stamp blocks (`blockUnits`: a thin tiled surface at a 64 KiB
    // aligned base; APS5_NO_BLOCK_TRACKING=1 tracks array layers as above instead): a fill of one
    // layer, a CPU write or another image's store then costs the blocks it touched, moved through
    // windows of their (layer, mip) slices (whole tile blocks in whole rows, see
    // TextureDetiler::DetileWindow), not the surface. The last unit may be short.
    std::uint64_t layerBytes(std::uint32_t layer) const { return std::min<std::uint64_t>(trackedLayerBytes, guestBytes - static_cast<std::uint64_t>(layer) * trackedLayerBytes); }
    // Contiguous runs of the selected units, surface-relative [begin, end).
    std::vector<std::pair<std::uint64_t, std::uint64_t>> unitRuns(const std::vector<bool>& units) const;
    struct SliceWindow {
        std::uint32_t layer;
        std::uint32_t level;
        // The window's tiled bytes, surface-relative, and the detiler window (mip-relative) that
        // moves them out of a linear window of `linearBytes`.
        std::uint64_t tiledBegin;
        std::uint64_t tiledEnd;
        DetileWindow window;
        std::uint64_t linearBytes;
        // Its tile blocks as buffer-image regions, bufferOffset relative to the linear window.
        std::vector<VkBufferImageCopy> regions;
    };
    // The windows moving the surface-relative runs: whole tile blocks of thin tiled mips, a tail
    // mip whole (its block holds every tail level), in slice order.
    std::vector<SliceWindow> sliceWindows(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs) const;
    // The bytes of the surface-relative runs no element of the surface holds (the padding of partly
    // covered tile blocks and of linear rows, tail blocks, the bytes between mips; every byte of a
    // thick surface), ascending: a write-back keeps the guest's bytes there.
    std::vector<std::pair<std::uint64_t, std::uint64_t>> uncoveredBytes(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs) const;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> bytesBetweenTexels(std::uint32_t layer) const;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> coveredBytes(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs) const;
    // The seed of a write-back's tiled scratch where its copies would carry bytes no element holds:
    // those bytes' current contents (a fresh unit shadow's, else the import's), copied into the
    // scratch before the retile, so the copies out of the scratch store them unchanged. `copied`
    // lists the surface-relative [begin, end) ranges the write-back copies out of the scratch, each
    // with the scratch offset of its begin.
    struct CopiedBytes {
        std::uint64_t begin;
        std::uint64_t end;
        std::uint64_t scratch;
    };
    struct PaddingSeeds {
        std::vector<std::pair<VkBuffer, std::vector<VkBufferCopy>>> copies;
        std::vector<std::shared_ptr<ShadowSlab>> slabs;
        // Guest ranges read from the import.
        std::vector<std::pair<std::uint64_t, std::uint64_t>> importReads;
    };
    PaddingSeeds paddingSeeds(const HostImport& import, std::vector<CopiedBytes> copied) const;
    struct ImportSegment {
        const HostImport* import;
        std::uint64_t begin;
        std::uint64_t end;
    };
    std::vector<ImportSegment> importSegments() const;
    struct SegmentMemo {
        bool valid = false;
        std::uint64_t generation = 0;
        VkDevice device = VK_NULL_HANDLE;
        std::uint64_t importEpoch = 0;
        std::uint64_t importRefreshed = 0;
        std::vector<ImportSegment> segments;
    };
    mutable std::mutex segmentMemoMutex;
    mutable SegmentMemo segmentMemo;
    PaddingSeeds paddingSeeds(std::span<const ImportSegment> segments, const std::vector<CopiedBytes>& copied) const;
    // The direct upload and GPU-direct write-back of the runs through their windows (block units);
    // both return the bytes moved. The upload reads each unit from its unit shadow while fresh,
    // else from the import (`discard`: the image has no layout yet, a whole-surface first upload).
    // The write-back retiles into the import's unit shadow where a slab takes the piece
    // (`shadowed` receives those guest ranges, `imported` the pieces written to the import).
    std::uint64_t uploadWindows(std::span<const ImportSegment> segments, std::span<const std::pair<std::uint64_t, std::uint64_t>> runs, bool discard = false, bool singleBlocks = false);
    bool singleBlocksDetilable() const;
    std::uint64_t writeBackWindows(std::span<const ImportSegment> segments, std::span<const std::pair<std::uint64_t, std::uint64_t>> keep, std::uint64_t firstStored, std::uint64_t lastStored, std::vector<ShadowedRange>& shadowed, std::vector<std::pair<std::uint64_t, std::uint64_t>>& imported, Buffer* save = nullptr);
    struct DrawnRect {
        std::uint32_t left = 0;
        std::uint32_t top = 0;
        std::uint32_t right = 0;
        std::uint32_t bottom = 0;
    };
    struct DrawnArea {
        bool drawn = false;
        bool rect = false;
        std::uint32_t left = 0;
        std::uint32_t top = 0;
        std::uint32_t right = 0;
        std::uint32_t bottom = 0;
        std::vector<DrawnRect> rects;
    };
    DrawnArea drawnArea() const;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> drawnSpans(const DrawnArea& area, std::span<const std::pair<std::uint64_t, std::uint64_t>> keep) const;
    std::uint64_t storeDrawnRect(const DrawnArea& area, std::span<const ImportSegment> segments, std::span<const std::pair<std::uint64_t, std::uint64_t>> stores, const std::vector<std::uint32_t>& saveUnits);
    void addDrawnRect(DrawnRect rect);
    void forgetDrawn();
    void noteStore(std::uint64_t note);
    // Per-layer validity (thin array surfaces whose layers are 64 KiB-aligned guest slices; every
    // other surface is one tracked layer): a layer's generation is the write generation its guest
    // bytes were last known to match the image at, and a pending layer holds results (a clear, a
    // shader write, a device copy) guest memory has not received. `generation` stays the oldest
    // layer generation (the whole-surface fast check), `dirty` whether any layer is pending.
    std::uint64_t layerBegin(std::uint32_t layer) const { return descriptor.baseAddress + static_cast<std::uint64_t>(layer) * trackedLayerBytes; }
    bool anyLayerPending() const;
    bool refresh(std::uint32_t firstLayer, std::uint32_t lastLayer, bool borrows = true);
    void noteLayersBehind(std::uint32_t firstLayer, std::uint32_t lastLayer, const std::vector<bool>& outside);
    void refreshGeneration();
    std::uint64_t advanceUnchanged(std::uint32_t unit, std::uint64_t to);
    std::uint64_t collectedLayerGeneration(std::uint32_t layer, std::uint64_t whole, bool uncached = false) const;
    bool refreshProved();
    std::pair<std::uint32_t, std::uint32_t> refreshUnits(std::uint32_t first, std::uint32_t count) const;
    bool keysReplacedByClear() const;
    void takeRefreshProof(bool aliased);
    bool otherPendingOverlaps() const;
    bool otherPendingInside(std::uint64_t address, std::size_t bytes) const;
    // Marks `count` tracked layers from `first` pending and registers the image (MarkDirty's
    // registration; APS5_EAGER_WRITEBACK=1 stores at once instead).
    void markLayersPending(std::uint32_t first, std::uint32_t count, bool countForFlip = true, std::optional<std::uint64_t> streamPosition = std::nullopt);
    bool hasTiledReadbackEdges() const;
    bool unitUnmapped(std::uint32_t unit) const;
    std::optional<std::vector<bool>> withoutUnmapped(const std::vector<bool>& layers);
    // Registers or unregisters the image as its pending layers say (after a write-back).
    void reconcilePending();
    void listPending();
    void returnSlot();
    // Pending images whose surface shares one of the 64 KiB write-stamp blocks firstBlock..lastBlock
    // (the span a write-back stamps) without overlapping this one: the tracked layer of theirs
    // holding the shared block, when its memory is unchanged since its generation (see writeBack),
    // with the generation seen at the check.
    struct Adjacent {
        std::shared_ptr<StorageTexture> texture;
        std::uint32_t layer;
        std::uint64_t generation;
    };
    std::vector<Adjacent> adjacentPendingUnchanged(std::uint64_t firstBlock, std::uint64_t lastBlock) const;
    // Advances the entries' layers still at their seen generation to `now`, the generation this
    // write-back's stamps of blocks firstBlock..lastBlock are below, unless the layer's other
    // blocks were stamped since the check.
    static void advanceAdjacent(const std::vector<Adjacent>& adjacent, std::uint64_t now, std::uint64_t firstBlock, std::uint64_t lastBlock);
    // Per 64 KiB tracker block of the surface (block 0 holds the base address): the generation of
    // the tracked layer it belongs to, for GuestMemory::ChangedBlocks.
    void blockGenerations(std::vector<std::uint64_t>& generations) const;
    std::uint64_t unitBlockGeneration(std::uint32_t unit, std::uint64_t at) const;
    // Another image of exactly this surface under another storage format with results pending
    // (block units, uncompressed, still cached), if any: Refresh takes its pending units from its
    // image on the device (borrowUnits) instead of having them stored and re-read, and the alias
    // stays responsible for storing them until this image's own results supersede them
    // (markLayersPending). APS5_NO_ALIAS_BORROW=1 stores and re-reads as before.
    // With `layerShift`, an array image tracked per layer also accepts a pending image that is
    // whole array layers of it (the same format, extent, mips, tile mode and samples, its base
    // this base plus *layerShift layers): its unit j is this image's unit *layerShift + j.
    std::shared_ptr<StorageTexture> pendingAlias(std::uint32_t* layerShift = nullptr, bool shorter = false) const;
    // Per unit of this image, whether anything stamped the alias's unit there since the alias's
    // generation of it (GuestMemory::BlockWritten, also for units the alias does not cover);
    // false when the alias's memory is not tracked.
    bool aliasStamps(const StorageTexture& alias, std::uint32_t shift, std::span<std::uint8_t> stamped) const;
    std::optional<DccKeys> clearHandOver();
    void supersedeHandedOver(std::uint32_t first, std::uint32_t count);
    // The pending images FlushPending(address, bytes) would store (not the one a Refresh validates,
    // a pending unit inside the range), kept alive across the caller's use.
    static std::vector<std::shared_ptr<StorageTexture>> overlappingPending(std::uint64_t address, std::size_t bytes);
    static bool blocksKept(std::span<const std::shared_ptr<StorageTexture>> images, std::uint64_t address, std::size_t bytes);
    // Under GuestMemory::GpuMutex, after blocksKept approved the access: the layers a write-back for
    // it would select (see writeBack; every pending one of an image no consumer proved current for
    // DeadImagePresents presents with APS5_STALE_EVICT=1, H3) are left as that write-back would
    // leave them when its keep rule leaves every one of their blocks to the CPU (it would store
    // nothing: no results pending, the generation unchanged, `original` no longer vouching).
    // Returns whether they were; `dropped` counts the image once it left the registry.
    bool evictStale(std::uint64_t address, std::size_t bytes, std::size_t& dropped);
    // Whether the results the last hook skip left pending over its access (AccessKeptByCpu) are
    // still the pending ones and a write-back for the range would store them.
    bool skippedResultsInside(std::uint64_t address, std::size_t bytes) const;
    bool unitInside(const StorageTexture& source, std::uint32_t unit) const;
    std::uint64_t borrowUnits(StorageTexture& source, const std::vector<bool>& units, std::uint32_t shift);
    void forgetBorrowed(std::uint32_t first, std::uint32_t count);
    bool clearByKeysFill(DccKeys keys, std::uint8_t key);
    bool overlaps(std::uint64_t address, std::size_t bytes) const;
    bool pendingUnitsOverlap(std::uint64_t address, std::size_t bytes) const;
    bool pendingOverlapsRange(std::uint64_t address, std::size_t bytes) const;
    static bool trapReadsAtLabel(const StorageTexture* texture);
    // Whether the image is live (not released) and overlaps the fill: the test that gives ClassifyFill
    // its overlapping images, and that NoteKeysFill and ClearByKeysFill use to bound the key match.
    bool overlapsLive(std::uint64_t address, std::size_t bytes) const;
    bool hashedAtUnwatch(std::uint64_t address, std::size_t bytes) const;
    // Whether a fill of [address, address + bytes) is a fill of this image's DCC keys, `overlapped`
    // saying whether any live image overlaps the fill (see Texture.cpp).
    bool keysFillMatches(std::uint64_t address, std::size_t bytes, bool overlapped) const;
    bool pendingUnitInside(std::uint64_t address, std::size_t bytes) const;
    std::optional<MirrorFallback> mirrorPublishRefusal() const;
    struct MirrorPublishMemo {
        std::uint64_t mirror = 0;
        std::uint64_t begin = 0;
        std::uint64_t end = 0;
        std::uint64_t version = 0;
        std::uint64_t uploads = 0;
        std::uint64_t tracker = 0;
    };
    std::vector<MirrorPublishMemo> mirrorMemos;
    bool storesWhole() const;
    void appendStoredLayers(std::uint64_t address, std::size_t bytes, std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges) const;
    VkImageView createView(std::uint32_t mip, bool firstLayer, VkFormat format, bool layered = false) const;
    VkImageView layeredView(std::uint32_t mip);
    bool singlePass();
    VkImageView elementLayerView(std::uint32_t level, std::uint32_t layer);
    void recordDirectUploadBarrier(VkCommandBuffer commands, bool discard);
    void recordDirectUploadDone(VkCommandBuffer commands);
    void release() noexcept;

    Context context;
    TextureDetiler& detiler;
    GuestTextureResource descriptor;
    std::vector<TileMipLayout> mips;
    std::uint32_t arrayLayers = 1;
    std::uint64_t guestBytes = 0;
    std::uint64_t sliceLinearBytes = 0;
    SurfaceGeometry geometry;
    std::vector<std::byte> original;
    struct ComparedRange {
        std::uint64_t address = 0;
        std::size_t bytes = 0;
        std::array<std::uint64_t, 5> stamp{};
    };
    mutable std::array<ComparedRange, 4> comparedRanges{};
    mutable std::uint32_t nextComparedRange = 0;
    std::vector<std::vector<std::uint64_t>> baselineDigests;
    struct UnwatchHash {
        std::array<std::uint64_t, 2> hash{};
        std::uint64_t generation = 0;
        BaselineMiss skipped = BaselineMiss::None;
        std::uint64_t skippedGeneration = 0;
    };
    std::vector<UnwatchHash> unwatchHash;
    std::vector<BaselineMiss> pendingMiss;
    // DCC keys the image content was uploaded under: a fast-cleared surface starts as its clear value.
    DccKeys uploadedKeys = DccKeys::Uncompressed;
    mutable DccKeys filledKeys = DccKeys::Uncompressed;
    bool holdsClearFill = false;
    mutable DccKeyProof keyProof;
    mutable DccRangeProof targetKeyProof;
    DccSingleProof singleProof;
    struct RefreshProof {
        std::uint64_t generation = 0;
        std::uint64_t pendingSerial = 0;
        std::uint64_t keyGeneration = 0;
        DccKeys keys = DccKeys::Uncompressed;
    };
    RefreshProof refreshProof;
    struct ForeignKeyProof {
        std::uint64_t dccAddress = 0;
        DccKeyProof proof;
    };
    mutable std::array<ForeignKeyProof, 4> foreignKeyProofs{};
    mutable std::uint32_t nextForeignKeyProof = 0;
    // Write generation `original` is known current at (the oldest of layerGeneration).
    std::uint64_t generation = 0;
    std::uint32_t trackedLayers = 1;
    std::uint64_t trackedLayerBytes = 0;
    std::vector<std::uint64_t> layerGeneration;
    std::vector<std::uint64_t> layerStoredStamp;
    std::vector<std::uint64_t> layerResultsSince;
    void stampStored(std::uint64_t from, std::uint64_t to);
    std::vector<std::uint64_t> layerPendingSince;
    std::vector<std::uint64_t> layerRecorded;
    std::vector<std::uint64_t> gpuWrittenAt;
    std::vector<std::byte> pendingSnapshot;
    std::vector<bool> pendingSnapshotHeld;
    std::vector<std::uint64_t> completionKept;
    PendingUnitFlags layerPending;
    PendingUnitFlags blocksResolved;
    std::vector<bool> layerBehind;
    bool blockUnits = false;
    // Write-back hysteresis (block units, see writeBack): partial stores in the current window of
    // presents, its first present, and the present until which every pending unit is stored.
    std::uint32_t partialStores = 0;
    std::uint64_t partialWindowStart = 0;
    std::uint64_t storeWholeUntil = 0;
    // Units holding the alias's results (see pendingAlias), at the alias's version then.
    std::weak_ptr<StorageTexture> borrowedFrom;
    std::uint64_t borrowedVersion = 0;
    // The alias's unit of this image's unit u is u - borrowedShift (0 for an alias of the surface).
    std::uint32_t borrowedShift = 0;
    UnitFlags borrowedUnits;
    std::vector<std::pair<std::weak_ptr<StorageTexture>, std::uint64_t>> handedOver;
    std::vector<bool> handedUnits;
    std::vector<std::shared_ptr<StorageTexture>> adoptedSources;
    void pruneAdoptedSources();
    // Units of this image were borrowed since it was last written: the borrower's proofs
    // (the resource cache's serial memo) hold only while this image's version does, so the next
    // write here bumps the pending serial although the image was pending already.
    bool lent = false;
    VkImage image = VK_NULL_HANDLE;
    std::vector<std::unique_ptr<OwnedImage>> extraMipImages;
    ImageAllocation imageAllocation;
    VkDeviceSize memoryBytes = 0;
    VkDeviceSize extraMipMemoryBytes = 0;
    VkImageView view = VK_NULL_HANDLE;
    std::uint32_t defaultMip = 0;
    std::map<std::uint32_t, VkImageView> extraViews;
    std::map<std::uint32_t, VkImageView> firstLayerViews;
    std::map<std::uint32_t, VkImageView> layeredViews;
    std::map<std::tuple<std::uint32_t, bool, bool>, VkImageView> atomicViews;
    std::map<std::tuple<std::uint32_t, bool, bool>, VkImageView> uintViews;
    std::map<std::tuple<std::uint32_t, bool, bool>, VkImageView> typedViews;
    VkImageView elementView = VK_NULL_HANDLE;
    std::map<std::uint32_t, VkImageView> elementLayerViews;
    std::int8_t singlePassState = -1;
    bool attachable = false;
    std::map<std::tuple<VkFormat, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t>, VkImageView> attachmentViews;
    std::map<std::tuple<VkFormat, std::uint32_t, std::uint32_t, std::uint32_t>, std::shared_ptr<SampleZeroColor>> sampleZeroColors;
    VkImage proxyImage = VK_NULL_HANDLE;
    ImageAllocation proxyAllocation;
    VkImageView proxyView = VK_NULL_HANDLE;
    VkFormat storageFormat = VK_FORMAT_UNDEFINED;
    VkFormat imageFormat = VK_FORMAT_UNDEFINED;
    VkFormat guestTypedStorageViewFormat = VK_FORMAT_UNDEFINED;
    VkFormat rawUINTViewFormat = VK_FORMAT_UNDEFINED;
    std::array<VkFormat, 3> allowedViewFormats{};
    std::uint32_t allowedViewFormatCount = 0;
    // Results are on the GPU only (guarded by the pending-write registry lock).
    bool dirty = false;
    bool holdsSlot = false;
    bool drawnListed = false;
    mutable std::atomic<bool> readTrapped{false};
    mutable std::atomic<bool> holdsTakenTraps{false};
    mutable std::vector<std::shared_ptr<const SharedReadTrap>> takenReadTraps;
    mutable std::uint64_t readTrapGeneration = 0;
    bool drawnWhole = false;
    bool drawingTarget = false;
    bool pendingFromOthers = false;
    std::vector<DrawnRect> drawnRects;
    std::vector<std::uint64_t> storeNotes;
    std::vector<std::uint64_t> flushNotes;
    std::uint64_t writtenFlip = 0;
    std::atomic<bool> writtenOccasionally{false};
    std::atomic<bool> repeatedWriteThisFlip{false};
    std::uint64_t version = 0;
    std::uint64_t writes = 0;
    std::uint64_t writePosition = 0;
    std::uint64_t zeroForgetMarks = 0;
    std::uint64_t zeroForgetBegin = 0;
    std::uint64_t zeroForgetEnd = 0;
    // `original` holds the guest bytes; false after a GPU-side clear, which never read them.
    std::vector<bool> layerOriginal;
    std::vector<bool> layerUnmapped;
    std::atomic<bool> anyUnmapped{false};
    UnitFlags discardingUnits;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> discardedRanges;
    std::atomic<bool> storesMayDiscard{false};
    std::map<std::uint64_t, std::uint64_t> keptAtUnwatch;
    std::shared_ptr<Buffer> savedBytes;
    std::vector<std::uint64_t> savedTicket;
    std::uint64_t lastSaveTicket = 0;
    std::vector<bool> baselineDue;
    std::atomic<bool> anyBaselineDue{false};
    std::vector<std::uint64_t> rebaseTicket;
    std::uint64_t lastRebaseTicket = 0;
    std::shared_ptr<TextureWriteBackObserver> writeBackObserver;
    // The storage cache let the image go (Flush): a lookup makes a new image of the surface, so
    // no fill may put results into this one (guarded by the live-image registry lock).
    bool released = false;
    std::atomic<bool> cached{false};
    std::atomic<bool> evicted{false};
    // The present a consumer last proved the image current at (NoteProved).
    mutable std::atomic<std::uint64_t> provedPresent{0};
    mutable std::atomic<bool> usedUnlisted{false};
    mutable std::atomic<std::uint64_t> usedAtBatch{0};
    // Hook skips of this image since FlushPending last listed it (AccessKeptByCpu), the read site
    // of the last one (a GuestMemory::ReadSite), and the first pending layer under its access with
    // the version and layer generation seen: a listing counts a flush after a skip only while that
    // layer is pending with those results (skippedResultsInside), for TakeHookSkipCounts.
    std::atomic<std::uint32_t> hookSkips{0};
    std::atomic<std::uint8_t> hookSkipSite{0};
    std::uint32_t hookSkipLayer = 0;
    std::uint64_t hookSkipVersion = 0;
    std::uint64_t hookSkipGeneration = 0;
    // The present evictStale last walked this image's layers beyond the access (once per present).
    std::uint64_t staleCheckPresent = ~0ull;
    // The generation at which a one-layer FillClear was refused as 'surface changed': the check
    // fails again until `generation` moves, so ClassifyFill skips the layer match meanwhile.
    std::uint64_t layerRefusedGeneration = ~0ull;
};

// APS5_PROFILE_DRAW: what the image lookups on this thread did since the last reset, by outcome
// (count and time), so a caller running them under the GPU mutex can name what its hold spent on
// (VulkanDevice's [indirect] line resets and reads it around stage B). The sampled rows are per
// element (a fast miss is followed by a full lookup); the refresh, upload, DCC scan and pending
// flush rows lie inside the storage and sampled rows.
struct LookupOutcomes {
    enum Kind : std::size_t { SampledFast, SampledFastMiss, SampledHitView, SampledHitClearedView, SampledHitSnapshot, SampledMadeView, SampledMadeSnapshot, StorageHit, StorageMade, RefreshUnchanged, RefreshCompared, RefreshProved, UploadDirect, UploadCpu, UploadClear, DccScan, PendingFlush, Release, Count };
    static const char* Name(Kind kind);
    static bool Profiled();
    // Charges the time since `start` to `kind` on this thread and returns now.
    static std::chrono::steady_clock::time_point Add(Kind kind, std::chrono::steady_clock::time_point start);
    std::array<std::uint64_t, Count> counts{};
    std::array<double, Count> ms{};
};
LookupOutcomes& ThreadLookupOutcomes();

bool FlushTableKeys(std::span<const std::pair<std::uint64_t, std::uint64_t>> keyRanges);
bool TableKeyFlushEnabled();

}

#endif
