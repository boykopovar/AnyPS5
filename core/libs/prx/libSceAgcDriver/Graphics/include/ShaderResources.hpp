#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SHADERRESOURCES_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_SHADERRESOURCES_HPP

#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BdaResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Sampler.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "Recompiler.hpp"
#include "IntermediateRepresentation/IrMetadata/ResourcePlan.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Shaders.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <deque>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace AgcDriver { class VulkanDevice; }
namespace AgcDriver::GuestMemory {
struct WriteSubscription;
class ProofBreakTrace;
}

namespace ShaderRecompiler {
struct ShaderBufferResource;
}

namespace AgcDriver::Graphics {
class ProofWorkTrace;

class Recorder;

void FlushCachedTextures(VkDevice device);
void ClearCachedTextures(VkDevice device);
void NoteReleasedTexture(const std::shared_ptr<Texture>& texture, std::uint64_t address);
struct WriteIndexOutcomes {
    std::uint64_t accepted = 0;
    std::uint64_t partial = 0;
    std::uint64_t fallback = 0;
    std::uint64_t bumped = 0;
    std::uint64_t lookedUp = 0;
    std::uint64_t rebound = 0;
    std::uint64_t compared = 0;
    std::uint64_t builds = 0;
};
WriteIndexOutcomes WriteIndexOutcomesCounted();
std::uint64_t ReleaseTextureCaches(std::uint64_t bytes, bool newImage = false);
bool ReclaimCompletedStorageImage(const Context& context, const Recorder& recorder);
bool StorageCacheOverCap(const Context& context);
std::uint64_t StorageReclaimScans();
struct StorageTextureBudgetSnapshot {
    std::optional<std::uint32_t> heap;
    std::uint64_t sampledBytes = 0;
    std::uint64_t storageBytes = 0;
    std::uint64_t reserved = 0;
    std::uint64_t available = 0;
    std::uint64_t ceiling = 0;
    std::uint64_t selectedBudget = 0;
    std::uint64_t deficit = 0;
};

StorageTextureBudgetSnapshot CalculateStorageTextureBudget(const VkPhysicalDeviceMemoryProperties& memory, const VkPhysicalDeviceMemoryBudgetPropertiesEXT* reported, std::uint64_t sampledBytes, std::uint64_t storageBytes, bool demand = false);
struct SampledRelease {
    std::uint64_t unmoved = 0;
    std::uint64_t whole = 0;
};
SampledRelease SampledReleaseForStorage(const StorageTextureBudgetSnapshot& snapshot, std::uint64_t needed, bool demand);
std::uint64_t TextureCacheBudget(const VkPhysicalDeviceMemoryProperties& memory);
std::uint64_t StorageTextureCeiling(const VkPhysicalDeviceMemoryProperties& memory, const VkPhysicalDeviceMemoryBudgetPropertiesEXT* reported);
std::uint64_t StorageTextureBudget(const VkPhysicalDeviceMemoryProperties& memory, const VkPhysicalDeviceMemoryBudgetPropertiesEXT* reported, std::uint64_t sampledBytes, std::uint64_t storageBytes, bool demand = false);
std::uint64_t SampledTextureBudget(const VkPhysicalDeviceMemoryProperties& memory, const VkPhysicalDeviceMemoryBudgetPropertiesEXT* reported, std::uint64_t textureBytes, std::uint64_t storageBytes = 0, bool demand = false);
bool SampledBudgetReportDue(std::uint64_t reported, std::uint64_t budget, std::chrono::steady_clock::duration sinceReport);
std::optional<std::uint32_t> LargestDeviceLocalHeap(const VkPhysicalDeviceMemoryProperties& memory);
std::uint64_t StorageTextureCacheBudget(const Context& context, std::uint64_t required = 0, bool evictsRecent = false);
inline constexpr std::uint64_t SpareSnapshotPresents = 16;
struct TextureCacheUse {
    std::size_t sampledEntries = 0;
    std::size_t spareEntries = 0;
    std::uint64_t sampledBytes = 0;
    std::uint64_t spareBytes = 0;
    std::uint64_t storageBytes = 0;
    std::size_t snapshotEntries = 0;
    std::uint64_t snapshotBytes = 0;
    std::size_t digestEntries = 0;
    std::uint64_t digestBytes = 0;
};
TextureCacheUse TextureCacheUsage();
void RechargeCachedStorageImage(const StorageTexture& image);
void AgeSampledRescanForTest(std::chrono::steady_clock::duration age);
void OverrideCacheBudgetForTest(std::uint64_t bytes);
void SampledFromStorageForTest(bool enabled);
std::uint64_t SampledTextureCacheBudget(const Context& context);
std::uint64_t HostBackedAdmissionBudgetForTest(const Context& context);
std::shared_ptr<Texture> CachedSampledTexture(const Context& context, std::span<const std::uint32_t> words, VkImageViewType multisampleViewType = VK_IMAGE_VIEW_TYPE_2D, bool unormView = false);
std::shared_ptr<Texture> CachedSampledTableTexture(const Context& context, std::span<const std::uint32_t> words);
std::shared_ptr<Texture> CachedTableTexture(const Context& context, std::span<const std::uint32_t> words, const GuestTextureResource& resource, std::uint64_t guestBytes, bool depthCompare);
bool PendingSourceServesSample(const Context& context, const StorageTexture& source, const GuestTextureResource& resource, std::uint64_t guestBytes, bool depthCompare);
bool SampledTexturesShareEntry(std::span<const std::uint32_t> first, std::span<const std::uint32_t> second);
bool AnyPendingCpuWrites(const Context& context);
bool CompletePendingCpuWrites(const Context& context, std::uint64_t address, std::size_t bytes);
enum class AddressStores { None, OutsideGuestMemory, GuestMemory };
AddressStores SpirvAddressStores(std::span<const std::uint32_t> words);
bool SpirvStoresThroughAddresses(std::span<const std::uint32_t> words);
bool SpirvFaultReportOnly(std::span<const std::uint32_t> words, std::uint32_t set, std::uint32_t binding);
bool ShaderStoresThroughAddresses(const ShaderRecompiler::SharedSpirv& spirv);
bool ProgramStoresThroughAddresses(const ShaderRecompiler::RecompileResult& program);
void LastRecordIndicesSorted(std::span<const void* const> logged, std::span<const void* const> objects, std::vector<std::size_t>& indices);
void LastRecordIndices(std::span<const void* const> logged, std::span<const void* const> objects, std::vector<std::size_t>& indices);

// The cached storage image of a surface (render targets use it as their resident image); brought up
// to date with guest memory before it is returned.
std::shared_ptr<StorageTexture> CachedStorageSurface(const Context& context, const GuestTextureResource& resource);
GuestTextureResource UnmappedArrayViewSlice(const GuestTextureResource& resource);
const ShaderRecompiler::ImageOverwriteDispatch*& OverwriteDispatch();
class OverwriteDispatchScope {
public:
    explicit OverwriteDispatchScope(const ShaderRecompiler::ImageOverwriteDispatch* dispatch) : previous(OverwriteDispatch()) { OverwriteDispatch() = dispatch; }
    ~OverwriteDispatchScope() { OverwriteDispatch() = previous; }
    OverwriteDispatchScope(const OverwriteDispatchScope&) = delete;
    OverwriteDispatchScope& operator=(const OverwriteDispatchScope&) = delete;

private:
    const ShaderRecompiler::ImageOverwriteDispatch* previous;
};
std::shared_ptr<StorageTexture> CachedStorageLayers(const Context& context, const GuestTextureResource& resource, std::uint32_t firstLayer, std::uint32_t layerCount);
// Whether `image` is still the storage cache's image of its surface (what CachedStorageSurface
// would return); a true answer counts as a use for the cache's eviction order, as a lookup would.
bool StorageImageCached(const Context& context, const StorageTexture* image);
struct StorageImageKeys {
    std::uint64_t dccAddress = 0;
    bool dccAlphaOnMsb = false;
};
bool StorageImageServesKeys(const StorageTexture& image, StorageImageKeys keys);
bool StorageImageServesMetadata(const StorageTexture& image, const GuestTextureResource& resource);
struct VariantKeySpan {
    std::uint64_t dccAddress = 0;
    std::uint64_t bytes = 0;
    DccKeys keys = DccKeys::Uncompressed;
    bool requireSameKeys = false;
};
struct VariantWrite {
    std::uint64_t base = 0;
    std::optional<StorageTexture::WriteRecord> write;
};
std::shared_ptr<StorageTexture> RepeatStorageSurface(const Context& context, const GuestTextureResource& resource, const std::shared_ptr<StorageTexture>& stored);

// Defined in Texture.cpp beside the pending-results registry, for the fast Revalidate below: whether
// a storage image other than `except` has results pending in [address, address + bytes).
bool PendingStorageOverlaps(std::uint64_t address, std::size_t bytes, const StorageTexture* except);

struct PipelineSetLayouts {
    VkDescriptorSetLayout main = VK_NULL_HANDLE;
    VkDescriptorSetLayout fragment = VK_NULL_HANDLE;
    bool split = false;
    std::span<const std::uint32_t> mainKey;
    std::span<const std::uint32_t> fragmentKey;
};

struct TableDescriptors {
    std::uint32_t binding = 0;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> runs;
    std::vector<VkDescriptorImageInfo> images;
    std::shared_ptr<const std::vector<std::weak_ptr<Texture>>> textures;
};

class DescriptorCache {
public:
    explicit DescriptorCache(const Context& context);
    ~DescriptorCache();
    DescriptorCache(const DescriptorCache&) = delete;
    DescriptorCache& operator=(const DescriptorCache&) = delete;

    // The layout for `key` (binding, type, count, stage flags per binding, as ShaderResources builds
    // it from `bindings`), created on first use.
    VkDescriptorSetLayout Layout(std::span<const std::uint32_t> key, std::span<const VkDescriptorSetLayoutBinding> bindings, bool updateAfterBind = false, std::span<const VkDescriptorBindingFlags> flags = {});
    std::optional<std::vector<VkDescriptorBindingFlags>> BindingFlags(VkDescriptorSetLayout layout) const;
    struct SetAllocation {
        VkDescriptorSet set = VK_NULL_HANDLE;
        VkDescriptorPool pool = VK_NULL_HANDLE;
        std::size_t poolIndex = 0;
        bool updateAfterBind = false;
        VkDescriptorSetLayout layout = VK_NULL_HANDLE;
        std::vector<VkDescriptorPoolSize> sizes;
        std::optional<std::uint32_t> variableCount;
        std::shared_ptr<const TableDescriptors> table;
    };
    SetAllocation Allocate(VkDescriptorSetLayout layout, std::span<const VkDescriptorPoolSize> sizes, bool updateAfterBind = false, std::optional<std::uint32_t> variableCount = std::nullopt);
    void Free(const SetAllocation& allocation, std::shared_ptr<const TableDescriptors> table = {}) noexcept;
    SetAllocation AllocateRewritten(VkDescriptorSetLayout layout, std::span<const VkDescriptorPoolSize> sizes, bool updateAfterBind = false, std::optional<std::uint32_t> variableCount = std::nullopt);
    bool TakeRewritten(VkDescriptorSetLayout layout, std::optional<std::uint32_t> variableCount, SetAllocation& taken);
    void Recycle(VkDescriptorSetLayout layout, SetAllocation&& allocation) noexcept;
    // APS5_PROFILE_DRAW counters: layouts served from the map / created, sets allocated, pools opened.
    struct Stats {
        std::uint64_t layoutHits = 0;
        std::uint64_t layoutMisses = 0;
        std::uint64_t sets = 0;
        std::uint64_t pools = 0;
        std::uint64_t dedicatedPools = 0;
        std::uint64_t keptSets = 0;
        std::uint64_t reusedSets = 0;
        std::size_t liveDedicatedPools = 0;
        std::size_t liveKept = 0;
        std::size_t recycledSets = 0;
        std::size_t recycledKeys = 0;
        std::size_t recycledDedicatedSets = 0;
    };
    Stats Counters() const;

private:
    Context context;
    PFN_vkDestroyDescriptorSetLayout destroyLayout;
    PFN_vkDestroyDescriptorPool destroyPool;
    PFN_vkResetDescriptorPool resetPool;
    PFN_vkFreeDescriptorSets freeDescriptorSets = nullptr;
    mutable AgcDriver::Mutex mutex;
    std::map<std::vector<std::uint32_t>, VkDescriptorSetLayout> layouts;
    std::unordered_map<VkDescriptorSetLayout, std::vector<VkDescriptorBindingFlags>> layoutFlags;
    struct Pool {
        VkDescriptorPool handle = VK_NULL_HANDLE;
        std::size_t liveSets = 0;
        bool exhausted = false;
    };
    std::vector<Pool> pools;
    std::vector<Pool> updateAfterBindPools;
    std::unordered_set<VkDescriptorPool> dedicated;
    using RecycleKey = std::pair<VkDescriptorSetLayout, std::uint32_t>;
    struct Recycled {
        RecycleKey key;
        SetAllocation allocation;
    };
    std::list<Recycled> recycleOrder;
    std::list<Recycled> spareRecycleEntries;
    std::map<RecycleKey, std::deque<std::list<Recycled>::iterator>> recycled;
    decltype(recycled)::node_type spareRecycleBucket;
    std::list<Recycled> recycledDedicated;
    std::vector<SetAllocation> kept;
    Stats stats;
    void release(const SetAllocation& allocation, std::shared_ptr<const TableDescriptors> table) noexcept;
};

enum class ContentKeyComponent : std::size_t { Layout, BufferWord0, BufferWord1, BufferWord2, BufferWord3, Image, Sampler, ShaderData, Other, DrawTarget, Count };

using ContentKeyDiff = std::array<bool, static_cast<std::size_t>(ContentKeyComponent::Count)>;

struct ImageTableReuseCounts {
    std::uint64_t reused = 0;
    std::uint64_t resolved = 0;
    std::uint64_t replayed = 0;
    std::uint64_t writesKept = 0;
    std::uint64_t writesMade = 0;
    std::uint64_t variantSurfaces = 0;
    std::uint64_t variantSubstituted = 0;
    std::uint64_t variantRejected = 0;
    std::uint64_t arrayViewsShared = 0;
    std::uint64_t entryMemoHits = 0;
    std::uint64_t precompared = 0;
    std::uint64_t precompareUsed = 0;
    std::uint64_t lookupsSkipped = 0;
};
ImageTableReuseCounts ImageTableReuses();
enum class TableVramClass : std::uint8_t { CompressedKept, Decompressed, Uncompressed, Widened, StorageView, Other, Count };
enum class TableVramDuplicate : std::uint8_t { StorageCopy, Extent, Layers, Levels, Swizzle, Nothing, Count };
enum class TableVramMiss : std::uint8_t { DepthCopy, OtherCopy, CopyBesideSnapshot, DepthCompare, Dcc, MinLod, Format, Extent, Pitch, Tile, Layers, Levels, Fits, Count };
struct TableVramImage {
    const void* identity = nullptr;
    std::uint64_t base = 0;
    std::uint64_t guestBytes = 0;
    std::uint64_t viewedGuestBytes = 0;
    std::uint64_t required = 0;
    std::uint64_t allocated = 0;
    std::uint32_t format = 0;
    TableVramClass kind = TableVramClass::Other;
    bool standalone = false;
    bool storageCopy = false;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t layers = 0;
    std::uint32_t levels = 0;
    std::uint32_t swizzle = 0;
    GuestTextureResource surface{};
    bool depthCopy = false;
    bool depthCompare = false;
    bool residentLevels = false;
    std::uint32_t viewedLevels = 0;
};
TableVramMiss StorageViewMiss(const TableVramImage& view, const TableVramImage& other);
struct TableVramSummary {
    std::uint64_t images = 0;
    std::uint64_t bases = 0;
    std::uint64_t guest = 0;
    std::uint64_t viewedGuest = 0;
    std::uint64_t required = 0;
    std::uint64_t allocated = 0;
    std::uint64_t unviewed = 0;
    std::uint64_t standalone = 0;
    std::uint64_t standalonePages = 0;
    std::uint64_t overlapping = 0;
    std::uint64_t sameBaseFormat = 0;
    std::array<std::uint64_t, static_cast<std::size_t>(TableVramDuplicate::Count)> duplicates{};
    std::array<std::uint64_t, static_cast<std::size_t>(TableVramDuplicate::Count)> duplicateImages{};
    std::array<std::uint64_t, static_cast<std::size_t>(TableVramMiss::Count)> misses{};
    std::array<std::uint64_t, static_cast<std::size_t>(TableVramMiss::Count)> missImages{};
    std::array<std::uint64_t, static_cast<std::size_t>(TableVramClass::Count)> classImages{};
    std::array<std::uint64_t, static_cast<std::size_t>(TableVramClass::Count)> classGuest{};
    std::array<std::uint64_t, static_cast<std::size_t>(TableVramClass::Count)> classAllocated{};
};
TableVramSummary SummarizeTableVram(std::vector<TableVramImage> images);
std::string TableVramLine(std::uint32_t entries, const char* outcome, std::uint64_t bound, const TableVramSummary& summary);
std::uint64_t SampledTexturesCleared();
std::uint64_t SampledSnapshotsDigested();
std::uint64_t SampledTexturesImported();
std::uint64_t SampledLookupKeyScans();
std::uint64_t SampledLookupKeyProofs();

struct PresyncSurface {
    std::uint64_t address;
    std::uint64_t bytes;
    bool dccKeys;
};

class StorageTexture;
struct ThinDrawWords {
    std::span<const std::span<const std::uint32_t>> userData;
    std::span<const std::span<const std::uint32_t>> shaderData;
    std::span<const std::span<const std::uint32_t>> flat;
    std::span<const std::span<const std::uint32_t>> buffers;
};
void SetThinDrawWords(const ThinDrawWords* words);
const ThinDrawWords* ThinDrawWordsInUse();

class ShaderResources {
public:
    struct ExitStamp {
        std::uint64_t epoch = 0;
        std::uint64_t proof = 0;
        std::uint64_t pending = 0;
        std::uint64_t releases = 0;
        std::uint64_t unwatch = 0;
        std::uint64_t importSet = 0;
        std::uint64_t allocations = 0;
        std::uint64_t retired = 0;
        std::uint64_t surfaces = 0;
        bool operator==(const ExitStamp&) const = default;
    };
    enum class StampAge : std::uint8_t { Current, OwnFlushes, OwnWalk, OtherThreads, Pending, OtherInput, Count };
    ShaderResources(const Context& context, const ShaderRecompiler::RecompileResult& vertex, const ShaderRecompiler::RecompileResult& fragment, const ColorTarget& target, std::uint64_t indexAddress, std::size_t indexBytes);
    ShaderResources(const Context& context, std::span<const CompiledShader> shaders, const ColorTarget& target, std::uint32_t colorAttachments, std::uint64_t indexAddress, std::size_t indexBytes, std::span<const GuestMemorySnapshot> snapshots = {}, bool deviceStaging = false);
    ShaderResources(const Context& context, const CompiledShader& compute, std::span<const GuestMemorySnapshot> snapshots = {});
    // Two-stage build for dispatches (see build): with `deferred` the constructor runs stage A only,
    // which needs no device lock, and Complete() runs stage B under GuestMemory::GpuMutex; until
    // then no other member may be used. `compute` and `snapshots` must outlive Complete(). An
    // address-based shader (BDA tables) builds entirely in Complete(): its lease acquisition
    // reconciles imports and refreshes mirrors, which needs the lock.
    ShaderResources(const Context& context, const CompiledShader& compute, std::span<const GuestMemorySnapshot> snapshots, bool deferred, std::uint64_t dispatchThreads = 0, std::optional<std::pair<std::uint64_t, std::size_t>> htileClear = std::nullopt);
    void Complete();
    bool Completed() const { return completed; }
    bool StaleUnlockedAddress() const;
    bool UnlockedAddressPrepare() const { return unlockedAddress; }
    ~ShaderResources();
    ShaderResources(const ShaderResources&) = delete;
    ShaderResources& operator=(const ShaderResources&) = delete;
    VkDescriptorSetLayout Layout() const;
    std::vector<VkDescriptorSetLayoutBinding> LayoutBindings() const;
    bool LayoutUpdateAfterBind() const;
    std::span<const VkDescriptorBindingFlags> LayoutBindingFlags() const { return layoutBindingFlags; }
    VkDescriptorSetLayout FragmentLayout() const { return fragment.layout; }
    bool SplitSets() const { return splitSets; }
    PipelineSetLayouts SetLayouts() const { return {_layout, fragment.layout, splitSets, layoutKey, fragmentLayoutKey}; }
    void RequireGuestBuffers() const { requireGuestBuffers(); }
    void Bind(VkCommandBuffer commands, VkPipelineBindPoint bindPoint, VkPipelineLayout layout) const;
    struct DrawBindings {
        DrawBindings() = default;
        DrawBindings(const DrawBindings&) = delete;
        DrawBindings& operator=(const DrawBindings&) = delete;
        struct Snapshot {
            std::size_t allocation;
            std::uint64_t address;
            std::shared_ptr<Buffer> buffer;
            VkDeviceSize offset = 0;
            std::size_t bytes = 0;
            VkBuffer handle = VK_NULL_HANDLE;
            std::span<std::byte> Bytes() const { return buffer->Bytes().subspan(static_cast<std::size_t>(offset), bytes); }
        };
        DescriptorCache* cache = nullptr;
        VkDescriptorSetLayout layout = VK_NULL_HANDLE;
        VkDescriptorSetLayout fragmentLayout = VK_NULL_HANDLE;
        DescriptorCache::SetAllocation fragmentAllocation;
        DescriptorCache::SetAllocation allocation;
        std::vector<Snapshot> snapshots;
        using DynamicOffsets = std::array<std::array<std::uint32_t, 32>, 2>;
        std::unique_ptr<DynamicOffsets> dynamicOffsets;
        std::shared_ptr<DrawBindings> sharedSets;
        const BdaResources* faultRecord = nullptr;
        struct Held {
            std::size_t allocation;
            std::uint64_t address;
            std::weak_ptr<Buffer> buffer;
            VkDeviceSize offset;
            std::size_t bytes;
            VkBuffer handle;
        };
        std::vector<Held> held;
        std::shared_ptr<DrawBindings> sets;
        ~DrawBindings();
    };
    struct MovedBuffer {
        std::size_t allocation;
        std::uint64_t address;
        std::size_t size;
        std::span<const std::uint32_t> words;
        VkBuffer inPlace = VK_NULL_HANDLE;
        VkDeviceSize inPlaceOffset = 0;
        std::uint32_t adjustment = 0;
    };
    struct DrawSlot {
        std::shared_ptr<BdaResources> record;
        std::shared_ptr<DrawBindings> bindings;
        std::uint64_t generation = 0;
        bool busy = false;
    };
    struct DrawSlotPool {
        std::mutex mutex;
        std::vector<std::shared_ptr<DrawSlot>> slots;
    };
    struct DrawUse {
        DrawUse() = default;
        DrawUse(const DrawUse&) = delete;
        DrawUse& operator=(const DrawUse&) = delete;
        ~DrawUse();
        void Release(bool completed) noexcept;
        std::shared_ptr<BdaResources> record;
        std::shared_ptr<DrawBindings> bindings;
        std::shared_ptr<std::atomic<bool>> ownRecord;
        std::shared_ptr<DrawSlotPool> slotPool;
        std::shared_ptr<DrawSlot> slot;
    };
    std::shared_ptr<DrawUse> BeginDrawUse(Recorder& recorder, bool separateBindings) const;
    void CompleteDrawUse(DrawUse& use) const;
    void BindDrawBindings(VkCommandBuffer commands, VkPipelineLayout layout, const DrawBindings& bindings, VkPipelineBindPoint bindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS) const;
    void BindDrawUse(VkCommandBuffer commands, VkPipelineLayout layout, const DrawUse* use) const;
    void PrepareDrawUse(const DrawUse* use) const;
    void RecordDrawUse(VkCommandBuffer commands, VkPipelineLayout layout, const DrawUse* use) const;
    std::shared_ptr<DrawBindings> PrepareDrawBindings(Recorder& recorder, std::span<const MovedBuffer> moved = {}, bool movedOnly = false, const BdaResources* faultRecord = nullptr, DrawUse* use = nullptr) const;
    void RetainDrawBindings(Recorder& recorder, const std::shared_ptr<DrawBindings>& bindings, const DrawUse* use) const;
    std::optional<std::vector<MovedBuffer>> MovedReadOnlyBuffers(std::span<const CompiledShader> shaders, Recorder& recorder, const ColorTarget* target) const;
    static std::uint64_t GuestBufferBytes(const ShaderRecompiler::DescriptorBinding& binding, std::size_t element);
    static std::uint64_t GuestBufferBytes(const ShaderRecompiler::DescriptorBinding& binding, std::size_t element, std::span<const std::uint32_t> words);
    std::uint64_t guestBufferBytes(const ShaderRecompiler::DescriptorBinding& binding, std::size_t element) const;
    std::uint64_t guestBufferBytes(const ShaderRecompiler::DescriptorBinding& binding, std::size_t element, std::span<const std::uint32_t> words) const;
    bool sizeFollowsWords(const ShaderRecompiler::DescriptorBinding& binding, std::size_t element) const;
    static std::uint64_t SwizzledBytesUpTo(const ShaderRecompiler::ShaderBufferResource& descriptor, std::uint64_t bytes, std::uint64_t other);
    static std::uint64_t BytesUpToTarget(std::uint64_t address, std::uint64_t bytes, std::uint64_t stride, const ColorTarget* target);
    enum class MoveRefusal : std::size_t { None, Shape, NotGuest, Written, Limit, Inaccessible, Overlap, Bindings, OldInputPending, Count };
    struct MoveProof {
        MoveRefusal refusal = MoveRefusal::None;
        std::size_t buffers = 0;
        std::size_t bytes = 0;
        std::size_t inPlace = 0;
    };
    static const char* MoveRefusalName(MoveRefusal refusal);
    std::optional<std::vector<MovedBuffer>> MovedDispatchBuffers(const CompiledShader& shader, Recorder* recorder, std::size_t maxBytes, MoveProof& proof) const;
    bool MovedInputsPending(const CompiledShader& shader) const;
    static std::size_t MaxDrawSnapshotBytes();
    static std::size_t DrawUploadLimit();
    void WriteBack();
    // Deferred completion: MarkGpuWrites registers the results the recorded work leaves on the GPU
    // (storage images stay there; buffer ranges are noted so CPU reads wait); WriteBackBuffers runs
    // once the work completed.
    void MarkGpuWrites(Recorder& recorder, const DrawBindings* bindings = nullptr, const CompiledShader* compute = nullptr, std::span<const CompiledShader> drawShaders = {});
    void RequireStorageDccKeysWritable() const;
    void WriteBackBuffers();
    // Whether WriteBackBuffers has anything the CPU must see (copied written buffers, BDA faults).
    bool NeedsCompletion() const { return (bda != nullptr && faultChecks) || guestMemory.HasCopiedWrites(); }
    // Whether a written buffer was copied (its results reach guest memory by the CPU write-back).
    bool HasCopiedWrites() const { return guestMemory.HasCopiedWrites(); }
    bool HasGpuCopies() const { return guestMemory.HasGpuCopies(); }
    bool HasHostGpuCopies() const { return guestMemory.HasHostGpuCopies(); }
    bool HasStagedCopies() const { return guestMemory.HasStagedCopies(); }
    const void* MemoryOwner() const { return &guestMemory; }
    std::vector<ResidentOwed::Key> ResidentOwnerKeys() const { return guestMemory.ResidentOwnerKeys(); }
    void CopyBacksAfterRun(std::shared_ptr<ShaderResources> self) { afterRunSelf = std::move(self); }
    void RunAccesses(std::vector<std::array<std::uint64_t, 3>>& out, bool dataWritten = true, bool unknownImageReads = false) const;
    void MovedRunAccesses(const DrawBindings& bindings, std::vector<std::array<std::uint64_t, 3>>& out) const;
    bool HoldsLease() const { return guestMemory.HoldsLease(); }
    VkDescriptorBufferInfo guestFillTarget(std::uint64_t address, std::size_t bytes) const { return guestMemory.FillTarget(address, bytes); }
    bool StorePages() const;
    bool SpaceReuse() const { return spaceReuse; }
    static bool SpaceReuseDisabled();
    bool BdaReadOnly() const { return usesBda && bdaReadOnly; }
    const Context& OwnerContext() const { return context; }
    struct ThinDataSlot {
        std::size_t stage;
        ShaderRecompiler::DescriptorRole role;
        std::size_t allocation;
    };
    const std::vector<ThinDataSlot>& ThinDataSlots() const { return thinDataSlots; }
    std::shared_ptr<DrawBindings> ThinBindings(Recorder& recorder, std::span<const std::span<const std::uint32_t>> words) const;
    bool ThinEligible(const ThinDrawWords& words, int* reason = nullptr) const;
    std::vector<ThinDataSlot> thinDataSlots;
    bool RetakeSpace() { return guestMemory.RetakeSpace(); }
    bool RebaseSpace();
    bool TakeSpaceRebased() { return std::exchange(spaceRebased, false); }
    static std::uint64_t DrawSetWrites();
    bool SpaceHeld() const { return guestMemory.SpaceHeld(); }
    SnapshotService SnapshotsServedInPlace(std::span<const GuestMemorySnapshot> snapshots) const { return guestMemory.SnapshotsServedInPlace(snapshots); }
    std::shared_ptr<const void> ReleaseSpace() { return guestMemory.ReleaseSpace(); }
    void HoldSpaceThrough(std::uint64_t recorder, std::uint64_t serial) { guestMemory.HoldSpaceThrough(recorder, serial); }
    bool ReleaseCompletedSpace(std::uint64_t recorder, std::uint64_t completedThrough) { return guestMemory.ReleaseCompletedSpace(recorder, completedThrough); }
    bool UsesAddressTable() const { return usesBda; }
    std::span<const std::byte> AddressTableBytes() const;
    bool AddressTableGuardCurrent();
    std::size_t CopiedBytes() const { return guestMemory.CopiedBytes(); }
    bool WritesOverlap(std::uint64_t address, std::size_t bytes) const { return guestMemory.WritesOverlap(address, bytes); }
    bool CopiedWritesOverlap(std::uint64_t address, std::size_t bytes) const { return guestMemory.CopiedWritesOverlap(address, bytes); }
    // Whether a region the recorded work reads in place through a host import overlaps the range.
    bool ReadsOverlap(std::uint64_t address, std::size_t bytes) const;
    bool DescriptorRangesOverlap(std::uint64_t address, std::size_t bytes, std::span<const MovedBuffer> moved = {}) const;
    // The recorder's hazard tracker inputs (Recorder::NoteAccess): the written elements' guest
    // ranges, the regions read in place, and the storage images with whether each is written.
    const std::vector<std::pair<std::uint64_t, std::uint64_t>>& GpuWrites() const { return guestMemory.Writes(); }
    void PartialDwordStores(std::vector<std::pair<std::uint64_t, std::uint64_t>>& out, std::span<const std::pair<std::uint64_t, std::uint64_t>> except = {}) const { guestMemory.PartialDwordStores(out, except); }
    const std::vector<std::pair<std::uint64_t, std::uint64_t>>& WriteOnlyRanges() const { return writeOnlyRanges; }
    std::vector<std::pair<std::uint64_t, std::uint64_t>> InPlaceReads() const { return guestMemory.InPlaceReads(); }
    void InPlaceReads(std::vector<std::pair<std::uint64_t, std::uint64_t>>& out) const { guestMemory.InPlaceReads(out); }
    std::vector<std::pair<VkImage, bool>> StorageImages() const;
    void StorageImages(std::vector<std::pair<VkImage, bool>>& out) const;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> DeviceReads() const { return guestMemory.DeviceReads(); }
    void DeviceReads(std::vector<std::pair<std::uint64_t, std::uint64_t>>& out) const { guestMemory.DeviceReads(out); }
    bool ReadsImage(const StorageTexture* image) const;
    struct ImageReaders {
        bool used = false;
        bool unused = false;
    };
    void NoteReadImages(std::unordered_map<const StorageTexture*, ImageReaders>& images, bool unused) const;
    bool ReadsImageRange(std::uint64_t address, std::size_t bytes) const;
    bool HasCachedStorageImages() const;
    bool HoldsReleasedTexture() const;
    std::uint32_t TableElements() const { return tableElements[0] + tableElements[1]; }
    const std::vector<std::uint32_t>& LayoutKey() const { return layoutKey; }
    const std::vector<std::uint32_t>& FragmentLayoutKey() const { return fragmentLayoutKey; }
    // Debug aid: each bound guest resource with the fraction of sampled bytes that are nonzero.
    std::string Describe() const;

    // Reuse across dispatches of identical content (see the resource cache in VulkanDevice): the
    // key is everything a compute build consumes from its compiled shader (variant, and per binding
    // kind, role, slot, count, guest descriptor words, written images, depth-compare samplers); push
    // constants are not part of it because every dispatch pushes its own. Reusable says whether this
    // object can serve a later dispatch with the same key: nothing needs completion work and every
    // guest buffer is read in place through a host import. Revalidate brings a reusable object up to
    // date for another use, or says it cannot be reused any more (a buffer's import went away, or a
    // texture or storage image the set references is no longer the one its memory maps to).
    // Without `dataWords` the ShaderData and FlattenedSrt descriptor words stay out of the key
    // (their count and size remain): a compute template then serves dispatches whose constants
    // differ, and the hit refreshes its data buffers with the dispatch's words (RefreshData).
    static std::vector<std::uint32_t> ContentKey(const CompiledShader& shader, bool dataWords = true, bool movableBuffers = false);
    static void AppendContentKey(const CompiledShader& shader, bool dataWords, bool movableBuffers, std::vector<std::uint32_t>& key);
    static bool DiffContentKeys(std::span<const std::uint32_t> previous, std::span<const std::uint32_t> key, bool draw, ContentKeyDiff& diff);
    // Records the shader's ShaderData and FlattenedSrt words into this object's data buffers
    // (vkCmdUpdateBuffer, a transfer write the caller's pre-dispatch barrier makes visible; a
    // buffer already holding the words is left alone). Returns whether anything was recorded. With
    // `recorder` the updates are one [gputime] range of class TemplateDataRefresh.
    bool RefreshData(VkCommandBuffer commands, const CompiledShader& shader, Recorder* recorder = nullptr);
    // Walks the write watch over every image surface of a completed object (no device lock: the
    // ranges are fixed by the build), so a Revalidate's collects on the same worker are memo hits.
    void PrecollectSurfaces() const;
    bool Reusable() const { return reusable; }
    void KeepStorageImageBytes(Recorder& recorder) const;
    std::size_t RefreshStorageChangedOutsideWatch();
    const std::vector<std::uint64_t>& MultisampleSources() const { return multisampleSources; }
    static bool NeverReusable(std::span<const CompiledShader> shaders);
    static std::uint64_t DepthGuardRefusals();
    static std::uint64_t TextureReleases();
    const std::vector<std::shared_ptr<Texture>>& SampledTextures() const { return textures; }
    static std::size_t LookupLogCapacity();
    bool ChecksFaults() const { return bda != nullptr; }
    void CheckFaults() const;
    // `shaders` are the stages the object was built from, in build order (a recorded draw's vertex
    // and fragment stages, or one compute stage): their bindings are walked like the build did.
    // How a Revalidate proved (or refused) the object, for the [recipe] line: the proof path taken
    // and, on a refusal, what failed.
    enum class ProofPath : std::size_t { Fast, OwnRefreshed, Full, Count };
    enum class ProofFailure : std::size_t { None, Imports, Evicted, Pending, Changed, Keys, Other, Count };
    struct ProofReport {
        ProofPath path = ProofPath::Fast;
        ProofFailure failure = ProofFailure::None;
        bool audited = false;
        bool epochHit = false;
    };
    bool Revalidate(std::span<const CompiledShader> shaders, ProofReport* report = nullptr);
    static bool EpochProofs();
    void AgeLastFullWalkForTest(std::chrono::steady_clock::duration age) { lastFullWalk = std::chrono::steady_clock::now() - age; }
    bool Revalidate(const CompiledShader& shader, ProofReport* report = nullptr) { return Revalidate(std::span<const CompiledShader>(&shader, 1), report); }
    // The proof a recipe hit runs on its template (design_cpu_final M4): Revalidate by that name.
    bool ProveCurrent(std::span<const CompiledShader> shaders, ProofReport* report = nullptr) { return Revalidate(shaders, report); }
    void SnapshotProofBlocks(std::vector<std::pair<std::uint64_t, std::uint32_t>>& out) const;
    bool ProofBlocksUnchanged() const;
    void KeepProofBlocks(std::vector<std::pair<std::uint64_t, std::uint32_t>>&& blocks) const;
    void ForgetProofBlocks() const;
    std::uint32_t ChangedBlockSource() const;
    bool ProofBlocksValid() const { return proofBlocksValid; }
    bool ProveCurrent(const CompiledShader& shader, ProofReport* report = nullptr) { return Revalidate(shader, report); }
    // FNV over the ShaderData/FlattenedSrt words, in binding order: of this object's data buffers
    // as the recorded work will find them (maintained by addDataBuffer and RefreshData), and of a
    // compiled shader's descriptors. A recipe hit refreshes the template iff the two differ.
    std::uint64_t DataWordsHash() const { return dataWordsHash; }
    static std::uint64_t DataWordsHash(const CompiledShader& shader);
    void PatchPushConstants(std::span<std::byte, PipelinePushConstantBytes> bytes) const {
        for (const auto& [position, adjustment] : pushPatches) bytes[position] = static_cast<std::byte>(adjustment);
    }
    bool PatchMovedPushConstants(std::span<std::byte, PipelinePushConstantBytes> bytes, std::span<const MovedBuffer> moved) const {
        bool patched = false;
        for (const auto& entry : moved) {
            if (entry.inPlace == VK_NULL_HANDLE || allocations[entry.allocation].pushByte < 0) continue;
            bytes[static_cast<std::size_t>(allocations[entry.allocation].pushByte)] = static_cast<std::byte>(entry.adjustment);
            patched = true;
        }
        return patched;
    }
    static bool MovedPushPatches(std::span<const MovedBuffer> moved) {
        return std::any_of(moved.begin(), moved.end(), [](const MovedBuffer& entry) { return entry.inPlace != VK_NULL_HANDLE; });
    }
    // Whether RefreshData would record anything for `shader` (the per-word compare; verification).
    bool DataWordsDiffer(const CompiledShader& shader) const;
    std::size_t BindingCount() const { return bindings.size(); }
    // Why the fast proof of a Revalidate left the object to the full walk (the [rescache]
    // revalidate line's reasons); Count: it did not.
    enum class FastFail : std::size_t { NoRecord, Collect, Pending, Evicted, Changed, Keys, ClearedView, StorageKeys, Depth, Replaced, Audit, PerUse, Count };
    struct CollectRefusals {
        std::uint64_t sampled = 0;
        std::uint64_t storage = 0;
        std::uint64_t uncommitted = 0;
        std::uint64_t unwatched = 0;
        std::uint64_t other = 0;
        std::uint64_t surfaces = 0;
        std::uint64_t bytes = 0;
    };
    static CollectRefusals CollectRefusalCounts();
    struct PendingFails {
        std::uint64_t foreign = 0;
        std::uint64_t snapshot = 0;
        std::uint64_t t1Eligible = 0;
    };
    static PendingFails PendingFailCounts();
    static std::array<std::uint64_t, static_cast<std::size_t>(FastFail::Count)> FullWalkNanoseconds();
    // Why a Pending failure was left to the full walk instead of the own-object refresh (T1, see
    // refreshOwnObjects); Count: it was not.
    enum class OwnRefreshFallback : std::size_t { Disabled, Snapshot, Keys, ForeignView, SurfaceKey, NotImported, Uncached, Rerun, Count };
    // APS5_PROFILE_DRAW: the build's sub-phases ([resources] totals) and their times in
    // milliseconds (zero when not profiling), so the draw path can total them separately from
    // dispatches. bindingsMs covers the binding plan (stage A) and the image lookups (stage B);
    // prepareMs/completeMs are the two stages' totals.
    enum class BuildPhase : std::size_t { Bindings, Precollect, Upload, Descriptors, StageA, Images, Bda, StageB, Count };
    struct BuildTiming {
        double bindingsMs = 0;
        double uploadMs = 0;
        double descriptorsMs = 0;
        double prepareMs = 0;
        double completeMs = 0;
    };
    const BuildTiming& Timing() const { return timing; }
    // The image surfaces (address, bytes) whose stage-B lookup reads guest memory on the CPU and so
    // would wait, under the device lock, for recorded work writing them: a surface without a host
    // import, or a sampled one that stays a CPU snapshot (block compressed, or the storage-view path
    // is off). VulkanDevice::PrepareDispatch waits for that work before the lock (the pre-sync).
    // Usable right after the deferred constructor, for address-based builds too (it decodes the
    // compiled shader's bindings itself when stage A has not run), and on a completed object from
    // the resource cache (its Revalidate repeats the same lookups), without the device lock.
    std::vector<PresyncSurface> PresyncSurfaces() const;

private:
    friend class AgcDriver::VulkanDevice;
    bool refreshData(VkCommandBuffer commands, const CompiledShader& shader, Recorder* recorder);
    std::optional<std::size_t> shaderDataAllocation(const CompiledShader& shader) const;
    struct BoundData {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceSize offset = 0;
        const DrawBindings::Snapshot* snapshot = nullptr;
    };
    std::optional<BoundData> boundShaderData(const CompiledShader& shader, const DrawBindings* overlay) const;
    void forgetShaderDataWords(const CompiledShader& shader);
    struct DescribedRange {
        const char* kind;
        std::uint64_t address;
        std::uint64_t bytes;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t format = 0;
        int tileMode = 0;
        std::uint64_t dccAddress = 0;
        bool imageTable = false;
        std::optional<std::array<std::uint32_t, 8>> storedWords;
        std::uint32_t storedMip = 0;
        bool storedFirstLayer = false;
    };
    std::vector<DescribedRange> describedRanges;
    struct Allocation {
        std::uint64_t address;
        std::size_t size;
        bool guest;
        std::unique_ptr<Buffer> buffer;
        ShaderRecompiler::DescriptorRole role = ShaderRecompiler::DescriptorRole::ShaderData;
        // Guest buffers: whether the shader may store to the range (see addGuestBuffer).
        bool written = true;
        bool stored = false;
        bool writeOnly = false;
        // Data buffers: the words the buffer holds once the recorded work ran (see RefreshData).
        std::vector<std::uint32_t> dataWords;
        std::uint32_t adjustment = 0;
        std::int32_t pushByte = -1;
        std::int64_t dataAllocation = -1;
        std::uint32_t dataByte = 0;
        bool oversized = false;
        bool atomic = false;
        std::array<std::uint32_t, 4> guestWords{};
        std::uint64_t guestTargetAddress = 0;
        bool hasGuestWords = false;
        bool guestTargetIndependent = false;
    };
    struct DataPatch {
        std::size_t allocation;
        std::uint32_t byte;
        std::uint32_t adjustment;
    };
    void writeDataWords(VkCommandBuffer commands, std::size_t allocation, std::span<const std::uint32_t> words) const;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> readsLeftInPlace(const DrawBindings& bindings) const;
    bool dataBufferHolds(std::size_t allocation, std::span<const std::uint32_t> words) const;

    struct Binding {
        VkDescriptorSetLayoutBinding layout;
        std::vector<std::size_t> allocations;
        std::vector<std::size_t> imageAllocations;
        VkDescriptorBindingFlags flags = 0;
        std::int32_t set = -1;
    };

    struct TableStage {
        ShaderRecompiler::ShaderStage stage = ShaderRecompiler::ShaderStage::Compute;
        const ShaderRecompiler::RecompileResult* program = nullptr;
        const ShaderRecompiler::DescriptorBinding* images = nullptr;
        std::size_t mapAllocation = std::numeric_limits<std::size_t>::max();
        std::vector<std::uint32_t> map;
        std::vector<ShaderRecompiler::ImageTableEntryPoison> poison;
        std::vector<std::shared_ptr<const std::string>> messages;
        std::uint32_t elementBase = 0;
        std::uint32_t set = 0;
        std::size_t firstSampler = 0;
        std::size_t samplerCount = 0;
        bool sampled = false;
        bool storage = false;
        std::vector<std::size_t> elementTextures;
        std::vector<std::uint32_t> representatives;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> samplerRejections;
    };
    std::vector<TableStage> tableStages;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> imageTableRanges;
    std::vector<VariantKeySpan> variantKeySpans;
    bool variantKeySpansHold() const;
    std::vector<VariantWrite> variantWrites;
    bool variantWritesHold() const;
    std::array<std::size_t, 2> tableBindings{std::numeric_limits<std::size_t>::max(), std::numeric_limits<std::size_t>::max()};
    std::array<std::uint32_t, 2> tableElements{};
    std::array<std::size_t, 2> storageTableBindings{std::numeric_limits<std::size_t>::max(), std::numeric_limits<std::size_t>::max()};
    TableStage& tableStage(const CompiledShader& shader);
    static const ShaderRecompiler::DescriptorBinding* tableImages(std::span<const CompiledShader> shaders, ShaderRecompiler::ShaderStage stage);
    std::uint32_t rejectTableElement(TableStage& table, std::span<const std::uint32_t> words, const std::string& message);
    void addSamplerTable(const ShaderRecompiler::DescriptorBinding& binding, VkShaderStageFlags flags, TableStage& table);
    void resolveImageTables();
    void finishImageTables();

    // A host-imported buffer region the set reads in place, with its import's identity at build time.
    struct DirectRegion {
        std::uint64_t begin;
        std::uint64_t end;
        std::uint64_t serial;
        std::uint64_t regionEnd = 0;
        std::uint64_t committedEnd = 0;
    };

    // The build is two stages. A (buildPrepare, no device lock): the binding plan with its layout
    // entries, samplers, data buffers, the upload's prepare stage (imports already serving the
    // regions, read-only copies), the set layout and the descriptor set. B (buildComplete, under
    // GuestMemory::GpuMutex): the texture and storage image lookups (they refresh, upload and flush
    // through the recorder), the rest of the upload, the BDA objects, the descriptor writes and the
    // reusability record. build runs both.
    void build(std::span<const CompiledShader> shaders, const ColorTarget* target, std::uint32_t colorAttachments, std::uint64_t indexAddress, std::size_t indexBytes);
    void buildPrepare(std::span<const CompiledShader> shaders, const ColorTarget* target, std::uint32_t colorAttachments, std::uint64_t indexAddress, std::size_t indexBytes);
    void buildComplete();
    // APS5_PROFILE_DRAW: closes the current sub-phase of the build into the [resources] totals.
    double phase(BuildPhase which);
    // `written` is the element's DescriptorBinding::bufferWritten: a read-only element binds the
    // same way but is left out of the write set (no write-back, no pending-write note). `atomic`
    // is its bufferAtomic (see GuestBufferMemory::AddWritable).
    std::size_t addGuestBuffer(const ShaderRecompiler::DescriptorBinding& binding, std::uint32_t element, const ColorTarget* target, std::uint64_t indexAddress, std::size_t indexBytes, bool written, bool atomic, bool read, std::uint32_t extent);
    std::size_t addDataBuffer(std::span<const std::uint32_t> words);
    void requireGuestBuffers(std::span<const MovedBuffer> moved = {}, bool claim = true) const;
    bool movedInPlace(Recorder& recorder, const Allocation& item, std::uint64_t address, std::uint64_t size, MovedBuffer& entry, bool counted = true) const;
    // Stage A: the layout entry of an image binding (samplers are taken at once, the sampler cache
    // locks itself); stage B looks the sampled textures and storage images up (resolveImageBinding).
    void addImageBinding(const ShaderRecompiler::DescriptorBinding& binding, VkShaderStageFlags flags);
    // Stage A: one record per planned image element (ImageRecord), in plan order: the decoded
    // descriptor and its surface size (computed once for the build), the write watch walked so stage
    // B's collects are memo hits (APS5_NO_PRECOLLECT=1 skips the pass entirely), and for a sampled
    // element the cache entry it maps to, taken now so stage B needs only the fastRevalidate
    // predicate under the lock (APS5_NO_STAGE_A_IMAGES=1 leaves every element to the full lookup).
    // Whether it ran.
    bool precollectImages();
    struct ImageRecord {
        bool sampled = false;
        // The descriptor decoded and its surface described; false leaves the element to stage B's
        // own decode (which reports the error).
        bool decoded = false;
        std::array<std::uint32_t, 8> words{};
        GuestTextureResource resource{};
        std::uint64_t guestBytes = 0;
        VkComponentMapping components{};
        std::uint64_t generation = 0;
        // The cache entry's object, storage source, keys and generation as of stage A (texture null:
        // no entry, the full lookup makes one).
        std::shared_ptr<Texture> texture;
        std::shared_ptr<StorageTexture> source;
        DccKeys entryKeys = DccKeys::Uncompressed;
        std::uint64_t entryGeneration = 0;
    };
    std::vector<ImageRecord> imageRecords;
    struct PreviousSampled {
        std::array<std::uint32_t, 8> words{};
        bool depthCompare = false;
        VkImageViewType multisampleViewType = VK_IMAGE_VIEW_TYPE_2D;
        bool firstSample = false;
        bool layerRows = false;
        std::shared_ptr<Texture> texture;
    };
    PreviousSampled previousSampled;
    // The next record resolveImageBinding consumes (records follow the deferredImages order).
    std::size_t nextImageRecord = 0;
    // Stage B: the record's texture when the fastRevalidate predicate proves it current under the
    // lock and the cache still holds it; null sends the element to cachedTexture.
    std::shared_ptr<Texture> fastTexture(ImageRecord& record);
    void resolveImageBinding(const ShaderRecompiler::DescriptorBinding& binding, Binding& item, std::span<const std::shared_ptr<Sampler>> shaderSamplers);
    void applySamplerVariants();
    void forgetDeferredInputs();
    void release() noexcept;
    bool prepareAddressBindings(std::span<const CompiledShader> shaders, std::span<const GuestMemorySnapshot> snapshots, bool cachedOnly = false);
    VkDescriptorBufferInfo descriptor(Allocation& allocation);
    VkDescriptorBufferInfo wholeDwordRange(VkDescriptorBufferInfo info, bool written) const;
    void noteReusable();
    std::optional<BorderColor> readBorderColor(std::span<const std::uint32_t> words);
    void reportDescriptorCaches() const;
    // What a sampled texture was proved current against when the build (or the last full Revalidate)
    // looked it up, so the next Revalidate can repeat the proof from write stamps and the DCC keys
    // alone instead of repeating the lookup (see fastRevalidate). One record per textures[] entry; an
    // element without a record always takes the full lookup. Storage images need no record: their
    // proof comes from the image itself (its own surface and generation).
    struct ValidatedSurface {
        GuestTextureResource resource{};
        std::uint64_t bytes = 0;
        // Keys read at the lookup (a snapshot texture holds its clear texels while they are unchanged).
        DccKeys keys = DccKeys::Uncompressed;
        // Snapshot textures: write generation the content was known current at, always from a
        // collect issued before the checks that proved it.
        std::uint64_t generation = 0;
        // The collect of the check in progress, moved into `generation` once every element passed.
        std::uint64_t collected = 0;
        // Storage-sourced textures: the image the view follows (kept alive by the texture).
        const StorageTexture* source = nullptr;
        bool depth = false;
        bool valid = false;
        std::uint64_t committedGeneration = 0;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> committed;
        bool committedProved = false;
        std::uint64_t cleanTick = 0;
        bool cleanNow = false;
    };
    bool keepsTemplateRecords() const;
    bool recordsEveryTexture() const;
    void captureValidation(bool spaceReusable);
    // A surface of this object the fast proof found a foreign image pending over: the element
    // (index into textures, or into storageTextures when `storage`) whose own object stands in for
    // the full walk's lookup (refreshOwnObjects). `viewUncompressed`: a storage-sourced view under
    // uncompressed keys, which the lookup serves by its own source whenever FindPending names it.
    // `sourceEligible` (set by refreshOwnObjects on a resolved view): the lookup views the cached
    // image of the surface's key, i.e. the view's source, when FindPending names nothing.
    struct PendingOverlap {
        std::size_t element;
        bool storage;
        bool viewUncompressed;
        bool sourceEligible = false;
        bool depthCompare = false;
        bool sourceRefreshed = false;
        const StorageTexture* alias = nullptr;
    };
    // `serialBefore` is StorageTexture::PendingSerial() loaded before any check of this Revalidate;
    // `refreshed` the surfaces refreshOwnObjects resolved earlier in the same Revalidate (empty on
    // the first run): a foreign image still pending over one of them (the own image's alias, an
    // image whose pending units lie outside the surface) is no failure, since the lookup's answer
    // for the surface is the own object its Refresh just brought current, whatever the registry
    // holds; `reason` receives why the proof failed (Count: it passed), `overlapping` the surfaces
    // of a Pending failure in element order (empty otherwise), `accepted` whether a foreign overlap
    // was accepted by either rule (the verify switch then runs the full walk beside the proof).
    bool fastRevalidate(std::uint64_t serialBefore, std::span<const PendingOverlap> refreshed, FastFail& reason, std::vector<PendingOverlap>& overlapping, bool& accepted, const std::vector<std::size_t>* only = nullptr, bool withStorage = true);
    enum class IndexOutcome : std::uint8_t { Accepted, Partial, Fallback };
    IndexOutcome indexRevalidate(std::span<const CompiledShader> shaders, std::uint64_t serialBefore);
    void subscribeIndex(std::span<const CompiledShader> shaders);
    void subscribeBuilt(std::span<const CompiledShader> shaders);
    void noteIndexProof(std::uint64_t generation, std::uint64_t serialBefore);
    bool reresolveElements(const std::vector<std::size_t>& elements, std::vector<std::size_t>& replacedElements);
    struct IndexElement {
        std::array<std::uint32_t, 8> words{};
        std::uint32_t count = 0;
        std::optional<ShaderRecompiler::DescriptorImageShape> shape;
        bool depthCompare = false;
        bool table = false;
        bool known = false;
        bool variant = false;
    };
    std::shared_ptr<GuestMemory::WriteSubscription> writeSubscription;
    std::uint64_t subscribedGeneration = 0;
    std::uint64_t subscribedPendingSerial = 0;
    std::vector<std::pair<std::uint64_t, std::size_t>> subscribedBlocks;
    std::vector<std::size_t> perElementTextures;
    std::vector<std::size_t> comparedTextures;
    std::vector<std::size_t> depthCopyTextures;
    std::vector<std::pair<std::uint64_t, std::vector<std::byte>>> comparedTableSpans;
    std::vector<IndexElement> indexElements;
    struct ImagePosition {
        std::size_t texture;
        std::size_t position;
        bool table;
    };
    std::vector<ImagePosition> indexImagePositions;
    bool rebound = false;
    bool spaceRebased = false;
    std::uint64_t descriptorGeneration = 0;
    // T1 (design_cpu_final M3): brings the overlapping surfaces' own objects up to date exactly as
    // the full walk's lookups would, in the walk's binding order, without the lookups: a storage
    // image's Refresh (which stores the foreign images over its surface first), a view's source's
    // Refresh when the lookup would refresh the cached image of the view's surface key, nothing
    // when FindPending names the source itself (the lookup hits on it). Count, or the fallback
    // reason: a surface whose lookup could return another object (a snapshot texture, a view under
    // fast-clear keys, a foreign pending image the lookup would view, a surface key mapping to
    // another cached image, a surface outside the host imports, an object no longer cached), which
    // leaves the whole object to the full walk. Under GuestMemory::GpuMutex, as Revalidate is.
    OwnRefreshFallback refreshOwnObjects(std::span<const CompiledShader> shaders, std::span<PendingOverlap> overlapping);
    // Today's per-element walk (APS5_NO_EPOCH_REVALIDATE=1).
    bool fastRevalidateEach();
    Context context;
    std::vector<std::uint32_t> layoutKey;
    GuestBufferMemory guestMemory;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> bindlessReads;
    std::shared_ptr<ShaderResources> afterRunSelf;
    std::size_t maxDrawSnapshotBytes = MaxDrawSnapshotBytes();
    std::unique_ptr<BdaResources> bda;
    std::vector<BdaResources::SrtGuardFaults> srtGuardFaults;
    bool usesBda = false;
    bool bdaReadOnly = true;
    bool spaceReuse = false;
    bool faultReportOnly = true;
    std::vector<std::uint64_t> multisampleSources;
    bool usesFaultBuffer = false;
    bool faultChecks = false;
    VkDescriptorSetLayout _layout = VK_NULL_HANDLE;
    // Whether the layout is this object's own (no cache) and destroyed with it.
    bool ownsLayout = false;
    VkDescriptorSet _set = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    // The cache pool the set was allocated from, freed back to it on release.
    DescriptorCache::SetAllocation cacheAllocation;
    struct SetObjects {
        VkDescriptorSetLayout layout = VK_NULL_HANDLE;
        bool ownsLayout = false;
        VkDescriptorSet set = VK_NULL_HANDLE;
        VkDescriptorPool pool = VK_NULL_HANDLE;
        DescriptorCache::SetAllocation cacheAllocation;
    };
    bool splitSets = false;
    std::vector<std::uint32_t> fragmentLayoutKey;
    SetObjects fragment;
    struct TableWrites {
        bool recorded = false;
        bool written = false;
        std::uint32_t binding = 0;
        std::size_t firstImage = 0;
        std::size_t images = 0;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> runs;
    };
    std::array<TableWrites, 2> tableWrites;
    std::shared_ptr<const TableDescriptors> keptTable(std::size_t set, std::shared_ptr<const std::vector<std::weak_ptr<Texture>>>& held) noexcept;
    std::uint32_t setOf(const Binding& binding) const;
    std::vector<Allocation> allocations;
    mutable std::vector<VkDescriptorBufferInfo> descriptorBuffers;
    std::vector<VkDescriptorImageInfo> descriptorImages;
    std::vector<VkWriteDescriptorSet> descriptorWrites;
    struct FaultDescriptor {
        std::size_t write;
        std::size_t buffer;
        std::uint32_t element;
    };
    std::vector<FaultDescriptor> faultDescriptors;
    std::vector<std::size_t> tableDescriptors;
    void prepareFaultSlot() const;
    void writeDrawSets(DrawBindings& result, std::span<const std::size_t> selected, const BdaResources* faultRecord, const std::vector<DrawBindings::Snapshot>* snapshotsFrom = nullptr, bool zeroDynamic = false) const;
    bool writeCachedDrawSets(DrawBindings& result, std::span<const std::size_t> selected) const;
    struct CachedDrawSets {
        std::vector<std::pair<VkBuffer, VkDeviceSize>> key;
        std::vector<std::weak_ptr<Buffer>> owners;
        std::shared_ptr<DrawBindings> sets;
    };
    mutable std::unordered_map<std::uint64_t, CachedDrawSets> cachedDrawSets;
    mutable std::uint64_t cachedDrawSetsBase = 0;
    mutable std::uint64_t cachedDrawSetsRetired = 0;
    mutable std::array<std::vector<std::size_t>, 2> dynamicSlots;
    mutable std::vector<std::size_t> slotAllocation;
    mutable bool dynamicSlotsUsable = false;
    mutable std::once_flag dynamicSlotsOnce;
    std::shared_ptr<std::atomic<bool>> ownRecordBusy = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<DrawSlotPool> drawSlotPool = std::make_shared<DrawSlotPool>();
    mutable std::shared_ptr<DrawBindings> baseDrawBindings;
    mutable std::uint64_t baseBindingsGeneration = 0;
    mutable std::vector<VkDescriptorPoolSize> drawPoolSizes;
    mutable std::uint64_t drawSetBase = 1;
    bool dynamicBuffers = false;
    std::array<std::uint32_t, 2> dynamicBufferCounts{};
    mutable std::once_flag drawSetCountsOnce;
    mutable std::vector<std::pair<std::uint64_t, std::uint32_t>> proofBlocks;
    mutable bool proofBlocksValid = false;
    mutable std::array<std::vector<VkDescriptorPoolSize>, 2> drawSetCounts;
    mutable std::array<bool, 2> drawSetDescribed{};
    // Guest buffer elements bound read-only: each use of this object skips that many pending-write
    // notes (counted in MarkGpuWrites for the [buffers] line).
    std::size_t readOnlyBuffers = 0;
    std::chrono::steady_clock::time_point lastFullWalk = std::chrono::steady_clock::now();
    std::uint64_t walkImportGeneration = HostImportSetGeneration();
    std::vector<std::pair<std::uint64_t, std::uint64_t>> writeOnlyRanges;
    bool drawBuild = false;
    std::uint64_t dispatchThreads = 0;
    std::optional<std::pair<std::uint64_t, std::size_t>> htileClear;
    std::vector<std::shared_ptr<Texture>> textures;
    std::vector<bool> textureFirstLayer;
    std::unordered_set<std::size_t> arrayViewTextures;
    std::vector<bool> textureBaseLevel;
    std::vector<std::uint8_t> textureGamma;
    std::vector<std::shared_ptr<StorageTexture>> storageTextures;
    std::vector<VkImageView> multisampleStorageViews;
    std::vector<std::uint32_t> storageMips;
    std::vector<StorageImageKeys> storageKeys;
    std::vector<bool> storageFirstLayer;
    std::vector<bool> storageLayered;
    std::vector<bool> storageWritten;
    std::vector<bool> storageAtomic;
    std::vector<bool> storageAtomic64;
    std::vector<bool> storageUint;
    std::vector<std::shared_ptr<Sampler>> samplers;
    std::shared_ptr<Sampler> paddingSampler;
    struct SamplerSource {
        std::array<std::uint32_t, 4> words{};
        bool compareEnable = false;
        bool unnormalized = false;
        bool integerBorder = false;
        bool scaled = false;
        bool singleLevelImage = false;
        bool mipmappedImage = false;
        std::optional<std::uint32_t> pinnedLod;
        std::vector<OpaqueBlackPairing> opaqueBlackPairings;
        std::optional<BorderComponentMapping> borderMapping;
        std::optional<BorderColor> tableColor;
    };
    std::vector<SamplerSource> samplerSources;
    bool readsBorderColorTable = false;
    bool reusable = false;
    bool unresolvedLiveTableEntry = false;
    bool perUseTextures = false;
    std::vector<DirectRegion> directRegions;
    std::vector<ValidatedSurface> validatedTextures;
    std::vector<std::uint64_t> storageCleanTicks;
    std::vector<ShaderRecompiler::RegisteredImageView> registeredImageViews;
    // The pending registry's serial at the last Revalidate that proved this object, taken before
    // its checks and kept only when unchanged after them (0: none): while it is still the serial,
    // no image other than the object's own sources has results pending over its surfaces and
    // regions, so those checks are skipped (see fastRevalidate).
    std::uint64_t pendingSerialSeen = 0;
    ExitStamp currentExitStamp() const;
    ExitStamp proved;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> flushRanges;
    bool flushUnscoped = true;
    std::uint64_t planesClean = 0;
    std::uint64_t mappingsClean = 0;
    template<typename Visit>
    void visitKeySpans(Visit&& visit) const;
    void recordFlushRanges();
    bool stalePlanesRead();
    bool imagesRemapped(std::uint64_t generation);
    std::string rangeOwner(std::uint64_t address, std::uint64_t bytes) const;
    void reportVerifiedWork(const ProofWorkTrace& work) const;
    void reportVerifiedStore(std::uint64_t exitSerial, std::uint64_t startSerial, std::uint64_t endSerial, const GuestMemory::ProofBreakTrace& trace) const;
    bool refreshPerUseCopies();
    StampAge provedAge = StampAge::Current;
    bool revalidateFull(std::span<const CompiledShader> shaders, ProofReport* report, std::uint64_t* flushBreaks = nullptr, const GuestMemory::ProofBreakTrace* trace = nullptr);
    std::uint64_t depthSerialSeen = 0;
    // The import table's identity when the direct regions' serials were last proved.
    HostImportsProof importsProof;
    bool importsReconcilable = false;
    // FNV-1a offset basis: the hash of no data buffers (DataWordsHash).
    std::uint64_t dataWordsHash = 14695981039346656037ull;
    void rehashDataWords();
    std::vector<std::pair<std::uint32_t, std::uint32_t>> pushPatches;
    std::vector<DataPatch> dataPatches;
    BuildTiming timing;
    // Build state carried from stage A to stage B: the bindings in plan order, the image bindings
    // still to look up (index into `bindings`; the DescriptorBinding lives in the compiled shader),
    // the descriptor counts the set was sized for, and the compute stage of a deferred build.
    std::vector<Binding> bindings;
    std::vector<VkDescriptorBindingFlags> layoutBindingFlags;
    std::vector<VkDescriptorBindingFlags> fragmentBindingFlags;
    std::vector<std::uint32_t> refreshResourceKey;
    struct DeferredImages {
        const ShaderRecompiler::DescriptorBinding* binding;
        std::size_t index;
        std::size_t firstSampler = 0;
        std::size_t samplerCount = 0;
    };
    std::vector<DeferredImages> deferredImages;
    std::uint64_t storageBuffers = 0;
    bool updateAfterBind = false;
    std::uint32_t plannedSampledImages = 0;
    std::uint32_t plannedStorageImages = 0;
    // The compute constructor's shader and captured regions: the caller's objects, valid only until
    // the build (Complete() for a deferred one) is done, and reset then (forgetDeferredInputs).
    CompiledShader deferredCompute{};
    std::span<const GuestMemorySnapshot> deferredSnapshots;
    // The deferred build is address-based: everything runs in Complete().
    bool lockedBuild = false;
    bool unlockedAddress = false;
    std::uint64_t addressStageForget = 0;
    std::uint64_t addressStageGeneration = 0;
    // Stage A runs without the device lock (a deferred, non-address-based build).
    bool unlockedPrepare = false;
    bool completed = false;
    std::chrono::steady_clock::time_point phaseStart;
};

// Built ShaderResources by the content the build consumed (see ShaderResources::ContentKey), so a
// dispatch or recorded draw repeating an earlier one binds the earlier descriptor set instead of
// building one (import lookups, sampler and descriptor objects, guest buffer uploads). Only reusable
// objects (nothing to complete, every buffer read in place) are kept, and an entry serves a later
// use only after ShaderResources::Revalidate brought it up to date. Entries hold their object alive;
// the recorder keeps it as well while its batch runs. One LRU bound covers dispatch and draw entries
// together (APS5_RESOURCE_CACHE_ENTRIES, default 1024); the map has its own mutex and locks itself:
// VulkanDevice::PrepareDispatch probes it without GuestMemory::GpuMutex (a hit there is revalidated
// under the lock by the dispatch; inserts and Revalidate stay under it). Compute keys start with the
// stage, draw keys with a marker word, so the two never meet, and both name the device handle: the driver replaces
// the headless device with the windowed one while workers may still hold the old one, so a replaced
// device's entries (whose descriptor sets and pooled buffers belong to it) are unreachable by key
// and dropped by that device's Clear(). APS5_NO_RESOURCE_CACHE=1 (dispatches) and
// APS5_NO_DRAW_RESOURCE_CACHE=1 (draws) build every object as before; the device clears the cache at
// teardown before its descriptor caches go.
class ResourceCache {
public:
    using Key = std::vector<std::uint32_t>;
    std::shared_ptr<ShaderResources> Find(const Key& key);
    // `evicted`, when given, receives the objects the insert displaces (the entry replaced under the
    // key, the ones over the bound) instead of their being destroyed here: a caller under the GPU
    // mutex hands them to the recorder so the destruction runs off the lock (VulkanDevice::dispatch).
    void Insert(const Key& key, std::shared_ptr<ShaderResources> resources, std::vector<std::shared_ptr<ShaderResources>>* evicted = nullptr);
    // With `object`, erases the entry only while it still holds that object (a replacement made
    // meanwhile by another worker stays).
    void Remove(const Key& key, const ShaderResources* object = nullptr);
    void DropReleasedTextures(std::vector<std::shared_ptr<ShaderResources>>* evicted = nullptr);
    bool TryDropReleasedTextures(std::vector<std::shared_ptr<ShaderResources>>* evicted = nullptr);
    void RemoveImage(const StorageTexture* image, std::vector<std::shared_ptr<ShaderResources>>* evicted = nullptr);
    bool TryRemoveImage(const StorageTexture* image, std::vector<std::shared_ptr<ShaderResources>>* evicted = nullptr);
    bool TryNoteReaders(std::unordered_map<const StorageTexture*, ShaderResources::ImageReaders>& images) const;
    bool TryRemoveUnusedImage(const StorageTexture* image, std::vector<std::shared_ptr<ShaderResources>>& evicted);
    bool TryDropSampled(std::size_t maxEntries, std::vector<std::shared_ptr<ShaderResources>>& evicted, bool keepRecent = false);
    // Moves the entry to the front of the LRU (a recipe hit uses its template without Find, and a
    // hot template must not age out under the recipes that depend on it); false when no entry.
    bool Touch(const Key& key);
    // Find and Touch calls so far (the [rescache] line: a recipe hit touches instead of finding).
    static std::uint64_t Finds();
    static std::uint64_t Touches();
    void Clear();
    std::size_t Size() const;
    std::size_t Capacity() const;
    void SetBase(std::size_t entries, std::size_t shrinkWindow);
    std::uint64_t TableElements() const;
    static std::uint64_t TableElementBudget();
    static constexpr std::size_t InitialEntries = 1024;
    static constexpr std::size_t MaximumEntries = 16384;

private:
    void erase(const Key& key);
    void noteMiss(const Key& key);
    void dropReleasedTextures(std::vector<std::shared_ptr<ShaderResources>>* evicted);
    void noteEvicted(const Key& key);
    void noteReturn(const Key& key);
    void noteUse(const Key& key);
    void removeImage(const StorageTexture* image, std::vector<std::shared_ptr<ShaderResources>>* evicted, bool unusedOnly = false);
    struct KeyHash {
        std::size_t operator()(const Key& key) const noexcept {
            constexpr std::uint64_t Prime = 0x9e3779b97f4a7c15ull;
            std::uint64_t lanes[4] = {0x243f6a8885a308d3ull, 0x13198a2e03707344ull, 0xa4093822299f31d0ull, 0x082efa98ec4e6c89ull};
            const auto* words = key.data();
            const auto count = key.size();
            std::size_t at = 0;
            for (; at + 8u <= count; at += 8u) {
                for (std::size_t lane = 0; lane < 4u; ++lane) {
                    const auto value = static_cast<std::uint64_t>(words[at + lane * 2u]) | static_cast<std::uint64_t>(words[at + lane * 2u + 1u]) << 32u;
                    lanes[lane] = (lanes[lane] ^ value) * Prime;
                    lanes[lane] ^= lanes[lane] >> 29u;
                }
            }
            std::uint64_t hash = lanes[0] ^ (lanes[1] << 17u | lanes[1] >> 47u) ^ (lanes[2] << 31u | lanes[2] >> 33u) ^ (lanes[3] << 47u | lanes[3] >> 17u) ^ count;
            for (; at < count; ++at) hash = (hash ^ words[at]) * Prime;
            hash ^= hash >> 33u;
            hash *= 0xff51afd7ed558ccdull;
            hash ^= hash >> 33u;
            hash *= 0xc4ceb9fe1a85ec53ull;
            hash ^= hash >> 33u;
            return static_cast<std::size_t>(hash);
        }
    };
    mutable AgcDriver::Mutex mutex;
    struct Entry {
        Key first;
        std::shared_ptr<ShaderResources> second;
        std::uint64_t present = 0;
    };
    std::list<Entry> entries;
    std::unordered_map<Key, decltype(entries)::iterator, KeyHash> index;
    std::size_t capacity = 0;
    bool fixedCapacity = false;
    std::list<std::size_t> evictedOrder;
    std::unordered_map<std::size_t, decltype(evictedOrder)::iterator> evictedKeys;
    std::size_t evictionsSinceCheck = 0;
    std::size_t returnsSinceCheck = 0;
    std::unordered_set<std::size_t> usedKeys;
    std::size_t usesSinceCheck = 0;
    static constexpr std::size_t InitialShrinkWindow = 8;
    static constexpr std::size_t MaximumShrinkWindow = 1024;
    std::size_t baseEntries = InitialEntries;
    std::size_t baseShrinkWindow = InitialShrinkWindow;
    std::size_t shrinkWindow = InitialShrinkWindow;
    bool shrankLast = false;
};

// The process-wide cache the device and the draw path share (keys name the device; a device clears
// it when it goes). Never destroyed: entries belong to the device, not to static teardown.
ResourceCache& SharedResourceCache();

}

#endif
