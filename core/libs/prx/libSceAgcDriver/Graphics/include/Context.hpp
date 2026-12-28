#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_CONTEXT_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_CONTEXT_HPP

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <mutex>
#include <vulkan/vulkan.h>
#include "prx/libc/include/PrimedSharedMutex.hpp"
#include "prx/libSceAgcDriver/Graphics/include/CommandList.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MemoryBudget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MemoryPolicy.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace AgcDriver {
class CompileMemory;
}

namespace AgcDriver::Graphics {


class Buffer;
class TextureDetiler;
class GpuColorTransfer;
class BufferPool;
class TextureCache;
class RenderCache;
class DrawQueue;
class GraphicsPipelineCache;
class Recorder;
class StorageImageFormatCache;
class CommandState;
class DescriptorCache;
class BindlessTable;
class TextureService;
class SamplerCache;
class ShaderResources;
class PlaceholderImages;
class VertexInputCache;
class VertexBufferFormats;

class PipelineCacheSynchronization {
public:
    using PipelineUseLock = std::shared_lock<std::shared_mutex>;
    using SnapshotLock = std::unique_lock<std::shared_mutex>;

    PipelineUseLock LockForPipelineUse() const { return PipelineUseLock(mutex); }
    SnapshotLock LockForSnapshot() const { return SnapshotLock(mutex); }
    SnapshotLock TryLockForSnapshot() const { return SnapshotLock(mutex, std::try_to_lock); }

private:
    mutable PrimedSharedMutex mutex;
};

struct OverBudgetReclaimScope {
    struct State {
        bool active = false;
        bool exhausted = false;
        bool skipped = false;
        VkPhysicalDevice physical = VK_NULL_HANDLE;
        std::uint32_t heap = 0;
        VkDeviceSize budget = 0;
        VkDeviceSize usage = 0;
        VkPhysicalDeviceMemoryBudgetPropertiesEXT reported{};
        std::uint64_t generation = 0;
    };

    static std::atomic<std::uint64_t>& Generation() noexcept;

    static State& Current() noexcept;

    static void Invalidate() noexcept {
        Generation().fetch_add(1, std::memory_order_release);
        Current().exhausted = false;
    }

    static void MarkSkipped() noexcept {
        auto& state = Current();
        if (state.active) state.skipped = true;
    }

    State previous;

    OverBudgetReclaimScope() noexcept : previous(Current()) {
        auto& state = Current();
        state = {};
        state.active = true;
    }

    ~OverBudgetReclaimScope() noexcept {
        Current() = previous;
    }
};

inline void Require(bool condition, const std::string& reason) {
    if (!condition) throw std::runtime_error("AGC graphics: " + reason);
}

inline std::function<void()>& DeviceLostHook() {
    static std::function<void()> hook;
    return hook;
}

inline std::mutex& DeviceLostMutex() {
    static std::mutex mutex;
    return mutex;
}

void SetDeviceLostHook(std::function<void()> hook);

inline const void*& DeviceLostOwner() {
    static const void* owner = nullptr;
    return owner;
}

inline void ReportDeviceLost() {
    static std::atomic<bool> reported{false};
    if (reported.load()) return;
    const std::unique_lock lock(DeviceLostMutex(), std::try_to_lock);
    if (lock && DeviceLostHook() && !reported.exchange(true)) DeviceLostHook()();
}

class VulkanCallError : public std::runtime_error {
public:
    VulkanCallError(VkResult result, const char* operation)
        : std::runtime_error(std::string("AGC graphics: ") + operation + ": Vulkan result " + std::to_string(result)), result(result) {}

    bool AllocationFailed() const {
        return result == VK_ERROR_OUT_OF_DEVICE_MEMORY || result == VK_ERROR_OUT_OF_HOST_MEMORY ||
            result == VK_ERROR_TOO_MANY_OBJECTS;
    }

private:
    VkResult result;
};

inline void Check(VkResult result, const char* operation) {
    if (result == VK_ERROR_DEVICE_LOST) ReportDeviceLost();
    if (result != VK_SUCCESS) throw VulkanCallError(result, operation);
}

inline VkShaderModule CreateShaderModule(PFN_vkCreateShaderModule create, VkDevice device, bool graphicsPipelineLibrary, const std::uint32_t* code, std::size_t bytes, const char* operation) {
    std::vector<std::uint32_t> keyed(code, code + bytes / sizeof(std::uint32_t));
    if (!graphicsPipelineLibrary && keyed.size() > 2) keyed[2] ^= 0x8000u;
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = keyed.size() * sizeof(std::uint32_t);
    info.pCode = keyed.data();
    VkShaderModule module = VK_NULL_HANDLE;
    Check(create(device, &info, nullptr, &module), operation);
    return module;
}

inline void Require(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(std::string("AGC graphics: ") + reason);
}

struct DescriptorRejected : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct BdaUnalignedAccess : std::runtime_error {
    BdaUnalignedAccess(const std::string& message, std::uint32_t instruction) : std::runtime_error(message), instruction(instruction) {}
    std::uint32_t instruction;
};

void TrackedCommandOutsideCommandState();

class FunctionName {
public:
    consteval FunctionName(const char* name) : value(name) {
        constexpr std::array<std::string_view, 33> tracked{
            "vkCmdBindPipeline", "vkCmdSetViewport", "vkCmdSetViewportWithCount", "vkCmdSetViewportWithCountEXT",
            "vkCmdSetScissor", "vkCmdSetScissorWithCount", "vkCmdSetScissorWithCountEXT", "vkCmdSetColorWriteMaskEXT", "vkCmdSetDepthBias",
            "vkCmdSetDepthBias2EXT", "vkCmdSetDepthBounds", "vkCmdSetCullMode", "vkCmdSetCullModeEXT",
            "vkCmdSetFrontFace", "vkCmdSetFrontFaceEXT", "vkCmdSetDepthTestEnable", "vkCmdSetDepthTestEnableEXT",
            "vkCmdSetDepthWriteEnable", "vkCmdSetDepthWriteEnableEXT", "vkCmdSetDepthCompareOp", "vkCmdSetDepthCompareOpEXT",
            "vkCmdSetDepthBoundsTestEnable", "vkCmdSetDepthBoundsTestEnableEXT", "vkCmdSetStencilTestEnable", "vkCmdSetStencilTestEnableEXT",
            "vkCmdSetStencilOp", "vkCmdSetStencilOpEXT", "vkCmdSetStencilCompareMask", "vkCmdSetStencilWriteMask",
            "vkCmdSetStencilReference", "vkCmdBindShadersEXT", "vkCmdExecuteCommands", "vkCmdSetDepthBiasEnableEXT"};
        for (const auto entry : tracked) {
            if (entry == name) TrackedCommandOutsideCommandState();
        }
    }
    constexpr const char* Value() const { return value; }

private:
    const char* value;
};

template<typename TFunction>
class TrackedFunction {
public:
    TrackedFunction& operator=(TFunction bound) {
        function = bound;
        return *this;
    }

private:
    friend struct Context;
    TFunction function = nullptr;
};

// Device entry points resolved once per device (VulkanDevice's State fills it after setup): the
// loader's vkGetDeviceProcAddr is a name lookup under its global mutex per call, paid at every
// record site otherwise. Null members (tests, APS5_NO_PROC_TABLE=1) resolve per call (Resolved).
struct DeviceFunctions {
    PFN_vkCmdPipelineBarrier cmdPipelineBarrier = nullptr;
    PFN_vkCmdCopyBuffer cmdCopyBuffer = nullptr;
    PFN_vkCmdUpdateBuffer cmdUpdateBuffer = nullptr;
    PFN_vkCmdFillBuffer cmdFillBuffer = nullptr;
    TrackedFunction<PFN_vkCmdBindPipeline> cmdBindPipeline;
    TrackedFunction<PFN_vkCmdExecuteCommands> cmdExecuteCommands;
    PFN_vkCmdBindDescriptorSets cmdBindDescriptorSets = nullptr;
    PFN_vkCmdPushConstants cmdPushConstants = nullptr;
    PFN_vkCmdDispatch cmdDispatch = nullptr;
    PFN_vkCmdDispatchIndirect cmdDispatchIndirect = nullptr;
    PFN_vkCmdBeginRenderPass cmdBeginRenderPass = nullptr;
    PFN_vkCmdEndRenderPass cmdEndRenderPass = nullptr;
    PFN_vkCmdBeginRenderingKHR cmdBeginRendering = nullptr;
    PFN_vkCmdEndRenderingKHR cmdEndRendering = nullptr;
    TrackedFunction<PFN_vkCmdSetViewport> cmdSetViewport;
    TrackedFunction<PFN_vkCmdSetScissor> cmdSetScissor;
    TrackedFunction<PFN_vkCmdSetColorWriteMaskEXT> cmdSetColorWriteMask;
    TrackedFunction<PFN_vkCmdSetDepthBounds> cmdSetDepthBounds;
    TrackedFunction<PFN_vkCmdSetDepthBias> cmdSetDepthBias;
    TrackedFunction<PFN_vkCmdSetDepthBias2EXT> cmdSetDepthBias2;
    TrackedFunction<PFN_vkCmdSetCullModeEXT> cmdSetCullMode;
    TrackedFunction<PFN_vkCmdSetFrontFaceEXT> cmdSetFrontFace;
    TrackedFunction<PFN_vkCmdSetDepthTestEnableEXT> cmdSetDepthTestEnable;
    TrackedFunction<PFN_vkCmdSetDepthBiasEnableEXT> cmdSetDepthBiasEnable;
    TrackedFunction<PFN_vkCmdSetDepthWriteEnableEXT> cmdSetDepthWriteEnable;
    TrackedFunction<PFN_vkCmdSetDepthCompareOpEXT> cmdSetDepthCompareOp;
    TrackedFunction<PFN_vkCmdSetDepthBoundsTestEnableEXT> cmdSetDepthBoundsTestEnable;
    TrackedFunction<PFN_vkCmdSetStencilTestEnableEXT> cmdSetStencilTestEnable;
    TrackedFunction<PFN_vkCmdSetStencilOpEXT> cmdSetStencilOp;
    TrackedFunction<PFN_vkCmdSetStencilCompareMask> cmdSetStencilCompareMask;
    TrackedFunction<PFN_vkCmdSetStencilWriteMask> cmdSetStencilWriteMask;
    TrackedFunction<PFN_vkCmdSetStencilReference> cmdSetStencilReference;
    PFN_vkCmdBindVertexBuffers cmdBindVertexBuffers = nullptr;
    PFN_vkCmdBindIndexBuffer cmdBindIndexBuffer = nullptr;
    PFN_vkCmdDraw cmdDraw = nullptr;
    PFN_vkCmdDrawIndexed cmdDrawIndexed = nullptr;
    PFN_vkCmdDrawIndirect cmdDrawIndirect = nullptr;
    PFN_vkCmdDrawIndexedIndirect cmdDrawIndexedIndirect = nullptr;
    PFN_vkCmdCopyBufferToImage cmdCopyBufferToImage = nullptr;
    PFN_vkCmdCopyImageToBuffer cmdCopyImageToBuffer = nullptr;
    PFN_vkCmdClearColorImage cmdClearColorImage = nullptr;
    PFN_vkCmdBeginQuery cmdBeginQuery = nullptr;
    PFN_vkCmdEndQuery cmdEndQuery = nullptr;
    PFN_vkUpdateDescriptorSets updateDescriptorSets = nullptr;
    PFN_vkAllocateDescriptorSets allocateDescriptorSets = nullptr;
    PFN_vkGetFenceStatus getFenceStatus = nullptr;
    PFN_vkCreateBuffer createBuffer = nullptr;
    PFN_vkDestroyBuffer destroyBuffer = nullptr;
    PFN_vkGetBufferMemoryRequirements getBufferMemoryRequirements = nullptr;
    PFN_vkBindBufferMemory bindBufferMemory = nullptr;
    PFN_vkAllocateMemory allocateMemory = nullptr;
    PFN_vkFreeMemory freeMemory = nullptr;
    PFN_vkMapMemory mapMemory = nullptr;
    PFN_vkUnmapMemory unmapMemory = nullptr;
};

// Per-thread count of vkGetDeviceProcAddr lookups made through Context::Function (the [vk] line).
std::uint64_t& DeviceProcLookups();

inline constexpr std::size_t EmptyBufferBytes = 16;

struct Context {
    VkDevice device;
    VkPhysicalDevice physical;
    VkQueue queue;
    VkCommandPool pool;
    PFN_vkGetDeviceProcAddr deviceProc;
    PFN_vkGetPhysicalDeviceFormatProperties formatProperties;
    PFN_vkGetPhysicalDeviceImageFormatProperties imageFormatProperties;
    VkPhysicalDeviceMemoryProperties memory;
    VkPhysicalDeviceLimits limits;
    bool tessellationShader = false;
    bool meshShader = false;
    VkPhysicalDeviceMeshShaderPropertiesEXT meshLimits{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_PROPERTIES_EXT};
    bool depthClipControl = false;
    bool depthRangeUnrestricted = false;
    bool bufferDeviceAddress = false;
    VkPhysicalDeviceSubgroupProperties subgroup{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
    bool fragmentShaderBarycentric = false;
    bool samplerAnisotropy = false;
    bool textureCompressionBC = false;
    TextureDetiler* detiler = nullptr;
    GpuColorTransfer* colorTransfer = nullptr;
    mutable std::shared_ptr<BufferPool> bufferPool;
    TextureCache* textureCache = nullptr;
    VkPipelineCache pipelineCache = VK_NULL_HANDLE;
    bool depthClamp = false;
    VkDeviceSize hostImportAlignment = 0;
    mutable std::vector<std::pair<std::pair<VkFormat, std::uint32_t>, bool>> stencilShadowCopyProbes;
    mutable std::vector<std::pair<std::pair<VkFormat, std::uint32_t>, bool>> depthSampleCopyProbes;
    MemoryPolicy memoryPolicy{};
    bool hostPointerImport = true;
    bool dmaBufImport = false;
    bool sparseBinding = false;
    bool sparseResidencyBuffer = false;
    bool sparseResidencyAliased = false;
    bool sparseResidencyImage2D = false;
    PFN_vkGetPhysicalDeviceSparseImageFormatProperties sparseImageFormatProperties = nullptr;
    std::uint32_t queueFamily = 0;
    std::uint32_t sparseFamily = VK_QUEUE_FAMILY_IGNORED;
    VkQueue sparseQueue = VK_NULL_HANDLE;
    std::mutex* sparseQueueMutex = nullptr;
    VkQueue settleQueue = VK_NULL_HANDLE;
    VkCommandPool settlePool = VK_NULL_HANDLE;
    std::uint32_t settleFamily = 0;
    std::mutex* settleQueueMutex = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties2 memoryProperties2 = nullptr;
    VkDeviceSize (*cacheReclaim)(VkDeviceSize bytes, bool newImage) = nullptr;
    VkDeviceSize (*retainedImageReclaim)(const Context& context, VkDeviceSize bytes) = nullptr;
    static constexpr std::chrono::milliseconds FruitlessReclaimPause{100};
    std::shared_ptr<std::atomic<std::chrono::steady_clock::rep>> reclaimPausedUntil = std::make_shared<std::atomic<std::chrono::steady_clock::rep>>(0);
    RenderCache* renderCache = nullptr;
    DrawQueue* drawQueue = nullptr;
    GraphicsPipelineCache* graphicsPipelines = nullptr;
    // Batches GPU work across guest commands (see Recorder); null before the device finished setup.
    Recorder* recorder = nullptr;
    // Per-device caches of the immutable descriptor objects a ShaderResources build needs (set
    // layouts, descriptor pools, samplers); null (tests) means every build makes and destroys its own.
    DescriptorCache* descriptorCache = nullptr;
    SamplerCache* samplerCache = nullptr;
    // Indirect draw features of the device: records with a non-zero first instance, several records
    // per call, and a GPU-side draw count (VK_KHR_draw_indirect_count).
    bool drawIndirectFirstInstance = false;
    bool multiDrawIndirect = false;
    bool drawIndirectCount = false;
    bool occlusionQueryPrecise = false;
    bool depthBounds = false;
    bool depthBiasClamp = false;
    bool depthClipEnable = false;
    bool dualSrcBlend = false;
    bool logicOp = false;
    bool samplerFilterMinmax = false;
    bool samplerFilterMinmaxAcrossMips = false;
    bool samplerMirrorClampToEdge = false;
    bool nonSeamlessCubeMap = false;
    bool borderColorSwizzle = false;
    bool borderColorSwizzleFromImage = false;
    VkSampleCountFlags mergedCoverageSampleCounts = 0;
    bool customBorderColor = false;
    std::uint32_t maxCustomBorderColorSamplers = 0;
    std::atomic<std::uint32_t>* customBorderColorSamplers = nullptr;
    std::optional<std::uint64_t> borderColorTable;
    VkSampleCountFlags truncatedCoverageSampleCounts = 0;
    bool mixedAttachmentSamples = false;
    bool conservativeRasterization = false;
    bool meshWave32 = false;
    bool pixelWave32 = false;
    VkBuffer emptyBuffer = VK_NULL_HANDLE;
    VkBuffer oversizedBuffer = VK_NULL_HANDLE;
    bool exactRobustLoads = false;
    // The device's list of recorded dispatches whose copied written buffers await a CPU write-back
    // (VulkanDevice's State::copiedWriters; the draw counterpart is DrawCopiedWriters): an indirect
    // draw whose records one of them produces reads them on the CPU. Null in tests.
    const std::vector<std::shared_ptr<ShaderResources>>* copiedWriters = nullptr;
    // The device's resolved entry points (see DeviceFunctions); null until the device set up.
    const DeviceFunctions* functions = nullptr;
    // VK_EXT_descriptor_indexing with non-uniform sampled/storage image array indexing enabled
    // (bindless image tables in graphics stages).
    bool descriptorIndexing = false;
    VkPhysicalDeviceDescriptorIndexingPropertiesEXT descriptorIndexingLimits{};
    bool imageInt64Atomics = false;
    bool runtimeDescriptorArray = false;
    bool partiallyBound = false;
    bool variableDescriptorCount = false;
    bool sampledImageUpdateAfterBind = false;
    bool storageBufferUpdateAfterBind = false;
    std::uint32_t imageTableCapacity = 0;
    std::uint32_t samplerTableCapacity = 0;
    bool individuallyFreeDescriptorSets = false;
    bool hostImportsInHeapUsage = false;
    bool queryBatchesNeedFence = false;
    bool tessellationPipelineCache = true;
    bool orderedInterlockEpilogs = false;
    bool imageTableUpdateAfterBind = false;
    bool samplerTableUpdateAfterBind = false;
    bool geometryShader = false;
    bool multiViewport = false;
    bool largePoints = false;
    bool sampleRateShading = false;
    bool fillModeNonSolid = false;
    bool wideLines = false;
    bool maintenance5 = false;
    bool storageImageMultisample = false;
    bool storageImageWriteWithoutFormat = false;
    bool imageFormatList = false;
    bool shaderClipDistance = false;
    bool shaderCullDistance = false;
    bool nullDescriptors = false;
    bool bufferInt64Atomics = false;
    VkDeviceAddress atomicLockTable = 0;
    Buffer* shaderSampleCounter = nullptr;
    const PlaceholderImages* placeholderImages = nullptr;
    BindlessTable* bindlessTable = nullptr;
    TextureService* textureService = nullptr;
    bool viewportIndexLayer = false;
    bool demoteToHelperInvocation = false;
    bool earlyFragmentSampleMaskTestBeforeSampleCounting = false;
    bool staticSampleMaskStopsShading = true;
    bool fmaFloat16 = false;
    bool primitiveListRestart = false;
    bool imageViewMinLod = false;
    bool imageViewMinLodExtension = false;
    bool shaderResourceMinLod = false;
    bool shaderImageMinLod = false;
    bool pipelineExecutableInfo = false;
    bool maintenance8 = false;
    bool pushDescriptors = false;
    bool depthUploadImage = false;
    bool graphicsPipelineLibrary = false;
    bool pipelineLinkTimeOptimization = true;
    bool dynamicColorWriteMask = false;
    bool dynamicDepthBiasEnable = false;
    bool depthBiasControl = false;
    bool depthBiasForceUnorm = false;
    bool depthBiasFloat = false;
    bool depthBiasExact = false;
    std::uint32_t srgbDecodeFormats = 0;
    std::uint32_t srgbCopyFormats = 0;
    std::uint32_t scaledSampledFormats = 0;
    std::uint32_t optionalSampledFormats = 0;
    bool provokingVertexLast = false;
    bool provokingVertexModePerPipeline = false;
    bool singlePassStorage = false;
    VkSampleCountFlags sampleLocationSampleCounts = 0;
    VkSampleCountFlags sampleLocationGridSampleCounts = 0;
    std::array<VkExtent2D, 4> sampleLocationGridSizes{};
    bool shaderStencilExport = false;
    PipelineCacheSynchronization* pipelineCacheSynchronization = nullptr;
    CompileMemory* compileMemory = nullptr;
    VkDriverId driverId = VK_DRIVER_ID_MAX_ENUM;
    bool shaderTerminateInvocation = false;

    PipelineCacheSynchronization::PipelineUseLock LockPipelineCacheForUse() const {
        return pipelineCacheSynchronization != nullptr ? pipelineCacheSynchronization->LockForPipelineUse() : PipelineCacheSynchronization::PipelineUseLock{};
    }
    VertexInputCache* vertexInputs = nullptr;
    VertexBufferFormats* vertexFormats = nullptr;
    PFN_vkGetPhysicalDeviceImageFormatProperties2 imageFormatProperties2 = nullptr;
    StorageImageFormatCache* storageImageFormats = nullptr;
    bool imageViewFormatReinterpretation = true;

    template<typename TFunction>
    TFunction Function(FunctionName name, std::source_location where = std::source_location::current()) const {
        return lookup<TFunction>(name.Value(), where);
    }

    // The table's entry point, or a per-call lookup while the table is absent or lacks it.
    const DeviceFunctions* Table() const { return functions; }

    template<typename TFunction>
    TFunction Resolved(TFunction DeviceFunctions::*member, FunctionName name) const {
        if (const auto* table = Table(); table != nullptr && table->*member != nullptr) return table->*member;
        return lookup<TFunction>(name.Value());
    }

    const CommandFunctions* BatchFor(const CommandFunctions* batch) const noexcept {
        return batch != nullptr && batch->listed == Table() ? batch : nullptr;
    }

    template<typename TFunction>
    TFunction ForBatch(const CommandFunctions* batch, TFunction CommandFunctions::*command, TFunction DeviceFunctions::*member, FunctionName name) const {
        if (batch != nullptr && batch->*command != nullptr) return batch->*command;
        return Resolved(member, name);
    }

    template<typename TFunction>
    TFunction ForBatch(const CommandFunctions* batch, TFunction CommandFunctions::*command, TrackedFunction<TFunction> DeviceFunctions::*member, const char* name) const {
        if (batch != nullptr && batch->*command != nullptr) return batch->*command;
        return tracked(member, name);
    }

    void OverlayCommands(CommandFunctions& target, const CommandFunctions& real) const {
        const auto* table = Table();
        if (table == nullptr) return;
        forEachOverlay([&](auto command, auto member, const char* name) { overlay(target.*command, real.*command, entry(*table, member), name); });
    }

    bool OverlayMatches(const DeviceFunctions& snapshot) const {
        const auto* table = Table();
        if (table == nullptr) return true;
        bool same = true;
        forEachOverlay([&](auto, auto member, const char*) { same = same && entry(*table, member) == entry(snapshot, member); });
        return same;
    }

    class ComputeBinder {
    public:
        void operator()(VkCommandBuffer commands, VkPipeline pipeline) const {
            bind(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        }

    private:
        friend struct Context;
        explicit ComputeBinder(PFN_vkCmdBindPipeline function) : bind(function) {}
        PFN_vkCmdBindPipeline bind;
    };

    ComputeBinder ComputeBinding() const {
        return ComputeBinder(tracked(&DeviceFunctions::cmdBindPipeline, "vkCmdBindPipeline"));
    }

    void BindComputePipeline(VkCommandBuffer commands, VkPipeline pipeline) const {
        ComputeBinding()(commands, pipeline);
    }

    std::uint32_t MemoryType(std::uint32_t mask, VkMemoryPropertyFlags flags) const {
        for (std::uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
            if ((mask & (1u << i)) != 0 && (memory.memoryTypes[i].propertyFlags & flags) == flags) return i;
        }
        throw std::runtime_error("AGC graphics: required Vulkan memory type is unavailable");
    }

    std::uint32_t BufferMemoryType(std::uint32_t mask, VkMemoryPropertyFlags flags, VkDeviceSize bytes) const {
        constexpr VkMemoryPropertyFlags coherent = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        auto type = MemoryType(mask, flags);
        if (flags == coherent) {
            for (std::uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
                if ((mask & (1u << i)) != 0 && (memory.memoryTypes[i].propertyFlags & (coherent | VK_MEMORY_PROPERTY_HOST_CACHED_BIT)) == (coherent | VK_MEMORY_PROPERTY_HOST_CACHED_BIT)) {
                    type = i;
                    break;
                }
            }
        }
        if ((flags & coherent) != coherent || memoryProperties2 == nullptr || physical == VK_NULL_HANDLE) return type;
        const auto reported = ReportedBudget();
        const auto heap = memory.memoryTypes[type].heapIndex;
        const auto fits = [&](std::uint32_t candidate) {
            return reported.heapBudget[candidate] != 0 && reported.heapUsage[candidate] < reported.heapBudget[candidate] && bytes <= reported.heapBudget[candidate] - reported.heapUsage[candidate];
        };
        if (reported.heapBudget[heap] == 0 || fits(heap)) return type;
        for (std::uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
            const auto& candidate = memory.memoryTypes[i];
            if ((mask & (1u << i)) != 0 && (candidate.propertyFlags & flags) == flags && candidate.heapIndex != heap && fits(candidate.heapIndex)) return i;
        }
        return type;
    }

    struct HeapReport {
        VkDeviceSize budget = 0;
        VkDeviceSize usage = 0;
        bool Fits(VkDeviceSize bytes) const { return budget == 0 || (usage < budget && bytes <= budget - usage); }
    };

    VkPhysicalDeviceMemoryBudgetPropertiesEXT ReportedBudget() const {
        return ReadMemoryBudget(memoryProperties2, physical, memory);
    }

    VkPhysicalDeviceMemoryProperties BudgetMemory() const {
        return CappedDeviceLocalHeaps(memory);
    }

    HeapReport ReportedHeap(std::uint32_t heap) const {
        if (memoryProperties2 == nullptr || physical == VK_NULL_HANDLE) return {};
        const auto reported = ReportedBudget();
        return {reported.heapBudget[heap], reported.heapUsage[heap]};
    }

    bool DeviceLocalFits(std::uint32_t mask, VkDeviceSize bytes) const {
        return ReportedHeap(memory.memoryTypes[MemoryType(mask, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)].heapIndex).Fits(bytes);
    }

    std::uint32_t DeviceMemoryType(std::uint32_t mask, VkDeviceSize bytes, const char* what) const {
        const auto type = MemoryType(mask, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        const auto heap = memory.memoryTypes[type].heapIndex;
        static std::atomic<std::uint64_t> placements{0}, placedBytes{0}, kept{0}, keptBytes{0};
        const auto recordKept = [&](VkDeviceSize heapUsage, VkDeviceSize heapBudget) {
            const auto count = kept.fetch_add(1) + 1;
            const auto total = keptBytes.fetch_add(bytes) + bytes;
            if (count <= 5 || (count & (count - 1)) == 0) std::fprintf(stderr, "[gpu] %s: device-local heap %u uses %llu of its %llu MiB budget and no allowed host heap has room, %llu bytes kept in device-local memory type %u; %llu such allocations, %llu MiB\n", what, heap, static_cast<unsigned long long>(heapUsage >> 20u), static_cast<unsigned long long>(heapBudget >> 20u), static_cast<unsigned long long>(bytes), type, static_cast<unsigned long long>(count), static_cast<unsigned long long>(total >> 20u));
            return type;
        };
        const auto recordHostPlacement = [&](std::uint32_t hostType, VkDeviceSize heapUsage, VkDeviceSize heapBudget) {
            const auto count = placements.fetch_add(1) + 1;
            const auto total = placedBytes.fetch_add(bytes) + bytes;
            if (count <= 5 || (count & (count - 1)) == 0) std::fprintf(stderr, "[gpu] %s: device-local heap %u uses %llu of its %llu MiB budget, %llu bytes placed in host memory type %u; %llu such allocations, %llu MiB\n", what, heap, static_cast<unsigned long long>(heapUsage >> 20u), static_cast<unsigned long long>(heapBudget >> 20u), static_cast<unsigned long long>(bytes), hostType, static_cast<unsigned long long>(count), static_cast<unsigned long long>(total >> 20u));
            return hostType;
        };
        const auto chargeHostUsage = [&](VkPhysicalDeviceMemoryBudgetPropertiesEXT& budget, std::uint32_t hostType) {
            auto& hostUsage = budget.heapUsage[memory.memoryTypes[hostType].heapIndex];
            hostUsage = hostUsage <= std::numeric_limits<VkDeviceSize>::max() - bytes ? hostUsage + bytes : std::numeric_limits<VkDeviceSize>::max();
        };
        auto& scope = OverBudgetReclaimScope::Current();
        const auto generation = OverBudgetReclaimScope::Generation().load(std::memory_order_acquire);
        if (scope.active && scope.exhausted && scope.physical == physical && scope.heap == heap && scope.generation == generation && !HeapReport{scope.budget, scope.usage}.Fits(bytes)) {
            if (!HostMemoryType(mask)) return type;
            const auto roomy = HostMemoryTypeWithRoom(mask, bytes, scope.reported);
            if (!roomy) return recordKept(scope.usage, scope.budget);
            chargeHostUsage(scope.reported, *roomy);
            return recordHostPlacement(*roomy, scope.usage, scope.budget);
        }
        if (memoryProperties2 == nullptr || physical == VK_NULL_HANDLE) return type;
        auto reported = ReportedBudget();
        const HeapReport report{reported.heapBudget[heap], reported.heapUsage[heap]};
        if (report.Fits(bytes)) return type;
        const auto host = HostMemoryType(mask);
        if (!host) return type;
        bool latched = false;
        const auto latchExhausted = [&] {
            if (scope.active && !scope.skipped && OverBudgetReclaimScope::Generation().load(std::memory_order_acquire) == generation) {
                scope.physical = physical;
                scope.heap = heap;
                scope.budget = report.budget;
                scope.usage = report.usage;
                scope.reported = reported;
                scope.generation = generation;
                scope.exhausted = true;
                latched = true;
            }
        };
        auto wanted = bytes + (report.usage > report.budget ? report.usage - report.budget : 0u);
        if (retainedImageReclaim != nullptr) {
            const auto released = retainedImageReclaim(*this, wanted);
            if (released != 0) {
                static std::atomic<std::uint64_t> releases{0}, releasedBytes{0};
                const auto count = releases.fetch_add(1) + 1;
                const auto total = releasedBytes.fetch_add(released) + released;
                if (count <= 5 || (count & (count - 1)) == 0) std::fprintf(stderr, "[gpu] %s: released %llu bytes of retained image memory for an allocation over the budget; %llu releases, %llu MiB in total\n", what, static_cast<unsigned long long>(released), static_cast<unsigned long long>(count), static_cast<unsigned long long>(total >> 20u));
                if (released >= wanted || ReportedHeap(heap).Fits(bytes)) return type;
                wanted -= released;
            }
        }
        if (cacheReclaim != nullptr) {
            const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
            if (now >= reclaimPausedUntil->load(std::memory_order_relaxed)) {
                scope.skipped = false;
                const auto released = cacheReclaim(wanted, true);
                if (released >= wanted) return type;
                if (released == 0) {
                    if (!scope.skipped) reclaimPausedUntil->store((std::chrono::steady_clock::now() + FruitlessReclaimPause).time_since_epoch().count(), std::memory_order_relaxed);
                    latchExhausted();
                } else {
                    reported = ReportedBudget();
                    const HeapReport after{reported.heapBudget[heap], reported.heapUsage[heap]};
                    if (after.Fits(bytes)) return type;
                }
            } else {
                scope.skipped = false;
                latchExhausted();
            }
        }
        const auto roomy = HostMemoryTypeWithRoom(mask, bytes, reported);
        if (!roomy) return recordKept(report.usage, report.budget);
        if (latched) chargeHostUsage(scope.reported, *roomy);
        return recordHostPlacement(*roomy, report.usage, report.budget);
    }

    bool DeviceLocalHeadroom(std::uint32_t type, VkDeviceSize bytes) const {
        if (memoryProperties2 == nullptr || physical == VK_NULL_HANDLE || type >= memory.memoryTypeCount) return true;
        const auto heap = memory.memoryTypes[type].heapIndex;
        if ((memory.memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) == 0) return true;
        const auto reported = ReportedBudget();
        const auto budget = reported.heapBudget[heap];
        if (budget == 0) return true;
        const auto limit = budget - budget / 8u;
        const auto usage = reported.heapUsage[heap];
        return usage < limit && bytes <= limit - usage;
    }

    std::optional<std::uint32_t> HostMemoryType(std::uint32_t mask) const {
        for (std::uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
            if ((mask & (1u << i)) != 0 && (memory.memoryHeaps[memory.memoryTypes[i].heapIndex].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) == 0) return i;
        }
        return std::nullopt;
    }

    std::optional<std::uint32_t> HostMemoryTypeWithRoom(std::uint32_t mask, VkDeviceSize bytes, const VkPhysicalDeviceMemoryBudgetPropertiesEXT& reported) const {
        for (std::uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
            const auto heap = memory.memoryTypes[i].heapIndex;
            const HeapReport report{reported.heapBudget[heap], reported.heapUsage[heap]};
            if ((mask & (1u << i)) != 0 && (memory.memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) == 0 && report.budget != 0 && report.Fits(bytes)) return i;
        }
        return std::nullopt;
    }

    std::optional<std::uint32_t> HostMemoryTypeWithRoom(std::uint32_t mask, VkDeviceSize bytes) const {
        return HostMemoryTypeWithRoom(mask, bytes, ReportedBudget());
    }

    std::optional<std::uint32_t> RefusedDeviceMemoryFallback(std::uint32_t mask, std::uint32_t refused) const {
        if (refused >= memory.memoryTypeCount || (memory.memoryHeaps[memory.memoryTypes[refused].heapIndex].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) == 0) return std::nullopt;
        return HostMemoryType(mask);
    }

private:
    friend class CommandState;
    friend void FillDeviceFunctions(const Context& context, DeviceFunctions& functions);

    template<typename TFunction>
    TFunction lookup(const char* name, [[maybe_unused]] std::source_location where = std::source_location::current()) const {
        Require(deviceProc != nullptr, "missing Vulkan device function resolver");
        ++DeviceProcLookups();
        const auto function = deviceProc(device, name);
        if (function == nullptr) throw std::runtime_error(std::string("AGC graphics: missing Vulkan function: ") + name);
        if (IsCommandName(name)) return reinterpret_cast<TFunction>(CommandThunk(name, function, device));
        return reinterpret_cast<TFunction>(function);
    }

    template<typename TVisit>
    static void forEachOverlay(TVisit&& visit) {
        visit(&CommandFunctions::CmdBindDescriptorSets, &DeviceFunctions::cmdBindDescriptorSets, "vkCmdBindDescriptorSets");
        visit(&CommandFunctions::CmdBindIndexBuffer, &DeviceFunctions::cmdBindIndexBuffer, "vkCmdBindIndexBuffer");
        visit(&CommandFunctions::CmdBindPipeline, &DeviceFunctions::cmdBindPipeline, "vkCmdBindPipeline");
        visit(&CommandFunctions::CmdBindVertexBuffers, &DeviceFunctions::cmdBindVertexBuffers, "vkCmdBindVertexBuffers");
        visit(&CommandFunctions::CmdDraw, &DeviceFunctions::cmdDraw, "vkCmdDraw");
        visit(&CommandFunctions::CmdDrawIndexed, &DeviceFunctions::cmdDrawIndexed, "vkCmdDrawIndexed");
        visit(&CommandFunctions::CmdDrawIndexedIndirect, &DeviceFunctions::cmdDrawIndexedIndirect, "vkCmdDrawIndexedIndirect");
        visit(&CommandFunctions::CmdDrawIndirect, &DeviceFunctions::cmdDrawIndirect, "vkCmdDrawIndirect");
        visit(&CommandFunctions::CmdSetColorWriteMaskEXT, &DeviceFunctions::cmdSetColorWriteMask, "vkCmdSetColorWriteMaskEXT");
        visit(&CommandFunctions::CmdSetCullModeEXT, &DeviceFunctions::cmdSetCullMode, "vkCmdSetCullModeEXT");
        visit(&CommandFunctions::CmdSetDepthBias, &DeviceFunctions::cmdSetDepthBias, "vkCmdSetDepthBias");
        visit(&CommandFunctions::CmdSetDepthBiasEnableEXT, &DeviceFunctions::cmdSetDepthBiasEnable, "vkCmdSetDepthBiasEnableEXT");
        visit(&CommandFunctions::CmdSetDepthBounds, &DeviceFunctions::cmdSetDepthBounds, "vkCmdSetDepthBounds");
        visit(&CommandFunctions::CmdSetDepthBoundsTestEnableEXT, &DeviceFunctions::cmdSetDepthBoundsTestEnable, "vkCmdSetDepthBoundsTestEnableEXT");
        visit(&CommandFunctions::CmdSetDepthCompareOpEXT, &DeviceFunctions::cmdSetDepthCompareOp, "vkCmdSetDepthCompareOpEXT");
        visit(&CommandFunctions::CmdSetDepthTestEnableEXT, &DeviceFunctions::cmdSetDepthTestEnable, "vkCmdSetDepthTestEnableEXT");
        visit(&CommandFunctions::CmdSetDepthWriteEnableEXT, &DeviceFunctions::cmdSetDepthWriteEnable, "vkCmdSetDepthWriteEnableEXT");
        visit(&CommandFunctions::CmdSetFrontFaceEXT, &DeviceFunctions::cmdSetFrontFace, "vkCmdSetFrontFaceEXT");
        visit(&CommandFunctions::CmdSetScissor, &DeviceFunctions::cmdSetScissor, "vkCmdSetScissor");
        visit(&CommandFunctions::CmdSetStencilCompareMask, &DeviceFunctions::cmdSetStencilCompareMask, "vkCmdSetStencilCompareMask");
        visit(&CommandFunctions::CmdSetStencilOpEXT, &DeviceFunctions::cmdSetStencilOp, "vkCmdSetStencilOpEXT");
        visit(&CommandFunctions::CmdSetStencilReference, &DeviceFunctions::cmdSetStencilReference, "vkCmdSetStencilReference");
        visit(&CommandFunctions::CmdSetStencilTestEnableEXT, &DeviceFunctions::cmdSetStencilTestEnable, "vkCmdSetStencilTestEnableEXT");
        visit(&CommandFunctions::CmdSetStencilWriteMask, &DeviceFunctions::cmdSetStencilWriteMask, "vkCmdSetStencilWriteMask");
        visit(&CommandFunctions::CmdSetViewport, &DeviceFunctions::cmdSetViewport, "vkCmdSetViewport");
    }

    template<typename TFunction>
    static TFunction entry(const DeviceFunctions& table, TFunction DeviceFunctions::*member) {
        return table.*member;
    }

    template<typename TFunction>
    static TFunction entry(const DeviceFunctions& table, TrackedFunction<TFunction> DeviceFunctions::*member) {
        return (table.*member).function;
    }

    template<typename TFunction>
    void overlay(TFunction& target, TFunction real, TFunction listed, const char* name) const {
        if (listed == nullptr) return;
        if (real != nullptr && (listed == real || CommandThunk(name, reinterpret_cast<PFN_vkVoidFunction>(real), device) == reinterpret_cast<PFN_vkVoidFunction>(listed))) return;
        target = listed;
    }

    template<typename TFunction>
    TFunction tracked(TrackedFunction<TFunction> DeviceFunctions::*member, const char* name) const {
        if (const auto* table = Table(); table != nullptr && (table->*member).function != nullptr) return (table->*member).function;
        return lookup<TFunction>(name);
    }
};

inline Context WithBorderColorTable(const Context& context, std::optional<std::uint64_t> base) {
    auto result = context;
    result.borderColorTable = base;
    return result;
}

inline VkShaderModule CreateShaderModule(const Context& context, const std::uint32_t* code, std::size_t bytes, const char* operation) {
    return CreateShaderModule(context.Function<PFN_vkCreateShaderModule>("vkCreateShaderModule"), context.device, context.graphicsPipelineLibrary, code, bytes, operation);
}

inline void EndRenderPass(const Context& context, VkCommandBuffer commands) {
    if (context.graphicsPipelineLibrary) context.Resolved(&DeviceFunctions::cmdEndRendering, "vkCmdEndRenderingKHR")(commands);
    else context.Resolved(&DeviceFunctions::cmdEndRenderPass, "vkCmdEndRenderPass")(commands);
}

std::uint32_t ImageTableCapacity(const Context& context);
std::uint32_t StorageTableCapacity(const Context& context);
std::uint32_t SamplerTableCapacity(const Context& context);
bool ImageTableUpdateAfterBind(const Context& context);
bool SamplerTableUpdateAfterBind(const Context& context);

void DestroyRecordingPools(const Context& context);

}

#endif
