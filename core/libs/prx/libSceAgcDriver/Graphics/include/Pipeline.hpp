#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PIPELINE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_PIPELINE_HPP

#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineLibrary.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineSpecialization.hpp"
#include <array>
#include <functional>
#include <set>

namespace AgcDriver::Graphics {

struct VertexInputLayout;
class CommandState;

void LogPipelineStatistics_nid_no_patch(const Context& context, VkPipeline pipeline, std::span<const CompiledShader> shaders = {});
[[nodiscard]] bool PipelineBuildStartLogging();
[[nodiscard]] std::string PipelineBuildStartLine(std::uint64_t thread, std::string_view kind, std::span<const CompiledShader> shaders);
[[nodiscard]] std::string ComputePipelineBuildStartLine(std::uint64_t thread, const ShaderRecompiler::RecompileResult& shader);
void LogPipelineBuildStart(std::string_view kind, std::span<const CompiledShader> shaders);
void LogComputePipelineBuildStart(const ShaderRecompiler::RecompileResult& shader);

// The attachments of one render pass instance. Work recorded with it references the handle until
// the batch completes, so a recorded draw keeps the object (Recorder::Keep) like its pipeline.
class Framebuffer {
public:
    Framebuffer(const Context& context, VkRenderPass renderPass, std::span<const VkImageView> targets, VkExtent2D extent, std::uint32_t layers = 1, std::uint64_t depthReleases = 0);
    ~Framebuffer();
    Framebuffer(const Framebuffer&) = delete;
    Framebuffer& operator=(const Framebuffer&) = delete;
    VkFramebuffer Handle() const { return framebuffer; }
    std::span<const VkImageView> Views() const { return views; }
    std::uint64_t DepthReleases() const { return depthReleases; }
    // Forgets the handle without destroying it (the device it belongs to is already gone).
    void Abandon() noexcept;

private:
    Context context;
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
    std::vector<VkImageView> views;
    std::uint64_t depthReleases;
};

// The shader modules, layout, render pass and VkPipeline of one draw configuration. Viewport,
// scissor, depth bounds and depth bias are dynamic state set at Begin, so pipelines are shared by draws that differ only there
// (see CachedPipeline).
class Pipeline {
public:
    // `state` carries the blend states with the outputs the pixel shader lacks already masked and
    // `vertexInput` the layout of the draw's vertex descriptors; the shaders were validated by the
    // caller (ValidateShaders). `attachmentLayout` is the layout the color attachments are in
    // before, during and after the pass (GENERAL for resident targets, which then need no
    // transitions).
    Pipeline(const Context& context, const State& state, const VertexInputLayout& vertexInput, const ShaderResources& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    Pipeline(const Context& context, const State& state, const VertexInputLayout& vertexInput, const PipelineSetLayouts& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    ~Pipeline();
    static bool Prebuild(const Context& context, const State& state, const VertexInputLayout& vertexInput, const PipelineSetLayouts& resources, std::span<const CompiledShader> shaders);
    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;
    VkPipelineLayout Layout() const;
    VkShaderStageFlags HeapStages() const { return heapStages; }
    std::shared_ptr<Framebuffer> AcquireFramebuffer(std::span<const VkImageView> targets, std::span<const std::shared_ptr<void>> owners, VkExtent2D extent, std::uint32_t layers = 1);
    // Begins the render pass on the framebuffer, binds the pipeline and sets its dynamic state.
    void Begin(CommandState& recording, const Framebuffer& framebuffer, VkExtent2D extent, const State& state, const State* masked = nullptr, bool secondaryContents = false, VkImageLayout colorLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, bool samplesDepth = false) const;
    // The same inside a render pass another pipeline of the same attachments began (compatible by
    // construction: the attachment formats alone decide).
    void Continue(CommandState& recording, const State& state, const State* masked = nullptr) const;
    bool SplitsFaces() const { return backFaces != VK_NULL_HANDLE; }
    bool Optimized() const { return optimized != nullptr && optimized->handle.load() != VK_NULL_HANDLE; }
    void ContinueBackFaces(CommandState& recording, const State& state, const State* masked = nullptr) const;
    bool SplitsSecondChannel() const { return secondChannel != VK_NULL_HANDLE; }
    VkPipeline MeshCompute() const { return meshCompute; }
    VkPipelineLayout MeshComputeLayout() const { return meshComputeLayout; }
    void PushMeshCompute(VkCommandBuffer commands, std::span<const std::byte, PipelinePushConstantBytes> bytes) const;
    void ContinueSecondChannel(CommandState& recording, const State& state, const State* masked = nullptr) const;
    bool MasksStencilReplayPasses(const State& state) const;
    void SetStencilReplayMasks(CommandState& recording, const State& state, const State* masked, bool colorAndDepth, std::uint32_t stencilBits) const;
    const SampleOrder& HostSampleOrder() const { return sampleOrder; }
    bool ReordersSamples() const { return Graphics::ReordersSamples(sampleOrder); }
    bool SampleLocationsEnabled() const { return sampleLocationsEnabled; }
    bool NarrowLibraryKeys() const { return narrowLibraryKeys; }
    VkFormat DepthFormat() const { return depthFormat; }
    bool DynamicRendering() const { return dynamicRendering; }
    std::uint32_t ColorSlotCount() const { return static_cast<std::uint32_t>(colorSlots.size()); }
    bool BindsColor() const {
        for (const auto slot : colorSlots) {
            if (slot != ~0u) return true;
        }
        return false;
    }
    VkExtent2D HostSampleLocationGrid() const { return sampleLocationGrid; }
    void PushConstants(VkCommandBuffer commands, VkShaderStageFlags stages, std::span<const std::byte, PipelinePushConstantBytes> bytes) const;
    // Forgets the Vulkan objects without destroying them: for entries of a device that is already gone.
    void Abandon() noexcept;

private:
    struct CachedFramebuffer {
        std::vector<VkImageView> views;
        std::vector<std::weak_ptr<void>> owners;
        std::vector<const void*> ownerPointers;
        std::vector<bool> owned;
        VkExtent2D extent;
        std::uint32_t layers = 1;
        std::shared_ptr<Framebuffer> framebuffer;
    };
    void release() noexcept;
    void setLibraryState(CommandState& recording, const State& state) const;
    void setColorWriteMasks(CommandState& recording, const State& state, const State* masked, bool secondChannel) const;
    void setViewports(CommandState& recording, const State& state) const;
    Context context;
    std::vector<VkShaderModule> _modules;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkShaderStageFlags heapStages = 0;
    VkRenderPass renderPass = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipeline backFaces = VK_NULL_HANDLE;
    VkPipeline secondChannel = VK_NULL_HANDLE;
    VkPipeline meshCompute = VK_NULL_HANDLE;
    VkPipelineLayout meshComputeLayout = VK_NULL_HANDLE;
    std::size_t attachments = 0;
    std::size_t colorAttachments = 0;
    std::vector<bool> boundAttachments;
    bool depthBounds = false;
    bool depthBias = false;
    bool libraries = false;
    bool narrowLibraryKeys = false;
    bool dynamicDepthBiasEnable = false;
    bool dynamicColorWriteMask = false;
    bool staticDiscard = false;
    bool overrideNoCull = false;
    bool overrideNoDepthTest = false;
    bool overrideDepthWrite = false;
    std::uint32_t dynamicSlots = 0;
    std::shared_ptr<OptimizedPipeline> optimized;
    bool dynamicRendering = false;
    VkFormat depthFormat = VK_FORMAT_UNDEFINED;
    std::vector<std::uint32_t> colorSlots;
    bool sampleLocationsEnabled = false;
    VkExtent2D sampleLocationGrid{1, 1};
    SampleOrder sampleOrder{};
    std::vector<CachedFramebuffer> framebuffers;
};

// The pipeline for this configuration, shared across draws and frames: keyed by the stages'
// identities (the rect-list tessellation pair and the geometry stage by the vertex and fragment
// results that generate them), the vertex input layout, the descriptor set layout key, push constant
// stages and every pipeline state field. A configuration whose stage has no module gets a private
// pipeline. A miss builds the pipeline outside the store's mutex (a concurrent build of the same
// key keeps the first inserted) and records its recipe in the pipeline journal. Entries are
// LRU-bounded and only evicted once no recorded draw holds them. The bound starts at 1024 and
// doubles up to 4096 for a journal replay that does not fit and while pipelines it evicted keep
// coming back; it never shrinks during a run. APS5_PIPELINE_STORE_ENTRIES fixes it. Debug aid:
// APS5_NO_PIPELINE_CACHE=1 builds one per draw as before.
std::shared_ptr<Pipeline> CachedPipeline(const Context& context, const State& state, const VertexInputLayout& vertexInput, const ShaderResources& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
enum class PipelineStoreDisposition { Created, Resident, Full, Private };
// `created` reports whether this call built the pipeline (false: served from the store or private).
std::shared_ptr<Pipeline> CachedPipeline(const Context& context, const State& state, const VertexInputLayout& vertexInput, const PipelineSetLayouts& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, bool* created = nullptr, std::uint64_t* storeHash = nullptr, PipelineStoreDisposition* disposition = nullptr);
std::shared_ptr<Pipeline> PrebuildCachedPipeline(const Context& context, const State& state, const VertexInputLayout& vertexInput, const PipelineSetLayouts& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout);
bool DefersPipelineBuild(std::span<const CompiledShader> shaders);
struct GraphicsStageCreateInfos {
    std::vector<PipelineSpecialization> specializations;
    std::vector<VkPipelineShaderStageCreateInfo> stages;
    std::vector<std::size_t> shaders;
};
GraphicsStageCreateInfos GraphicsStageInfos(const Context& context, const State& state, std::span<const CompiledShader> shaders);
std::string TracedGraphicsStages(const Context& context, const State& state, std::span<const CompiledShader> shaders);
bool DefersDrawPipelineBuild(const Context& context, const State& state, std::span<const CompiledShader> shaders);
std::shared_ptr<Pipeline> ResidentPipelineOrDeferredBuild(const Context& context, const State& state, const VertexInputLayout& vertexInput, const PipelineSetLayouts& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout, std::uint64_t* storeHash);
std::shared_ptr<Pipeline> TouchCachedPipeline(const Context& context, std::uint64_t hash, const std::weak_ptr<Pipeline>& expected);
// Cumulative pipeline store outcomes since start-up (the [pipecache] line reports 10 s windows).
struct PipelineStoreCounters {
    std::uint64_t hits = 0;
    std::uint64_t misses = 0;
    std::uint64_t uncached = 0;
    std::uint64_t evicted = 0;
    std::uint64_t cached = 0;
    std::uint64_t bound = 0;
};
PipelineStoreCounters PipelineStoreTotals();
enum class HandoverRefusal : std::size_t { Unready, TessellationGeometry, MeshLayerWindows, StencilReplay, EarlyTestsSampleMask, ProxiedFormat, DeferredBuild, Unkeyed, Unpredictable, Retired, Count };
struct HandoverPipelineCounters {
    std::uint64_t requested = 0;
    std::uint64_t resident = 0;
    std::uint64_t inFlight = 0;
    std::uint64_t saturated = 0;
    std::uint64_t prebuilt = 0;
    std::uint64_t dropped = 0;
    std::uint64_t memoryRefused = 0;
    std::uint64_t failed = 0;
    std::uint64_t joined = 0;
    std::uint64_t joinFailed = 0;
    std::uint64_t takenOver = 0;
    std::uint64_t createdAtUse = 0;
    std::uint64_t createdLocked = 0;
    std::uint64_t constructed = 0;
    std::uint64_t constructedForRequests = 0;
    std::array<std::uint64_t, static_cast<std::size_t>(HandoverRefusal::Count)> refused{};
};
HandoverPipelineCounters HandoverPipelineTotals();
void NoteHandoverRefusal(HandoverRefusal reason);
void RetireHandoverRequests(VkDevice device);
void SetHandoverRunningHookForTest(void (*hook)());
bool RequestCachedPipeline(const Context& context, const State& state, const VertexInputLayout& vertexInput, const PipelineSetLayouts& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout, const std::function<bool(std::function<void()>)>& submit);
// Whether the store may still raise its bound (not fixed by APS5_PIPELINE_STORE_ENTRIES, below 4096).
bool PipelineStoreCanGrow();
// The pipeline store's key of a configuration (empty when the configuration gets a private pipeline).
void BuildPipelineStoreKey(std::vector<std::byte>& key, const Context& context, const State& state, const VertexInputLayout& vertexInput, const PipelineSetLayouts& resources, std::span<const CompiledShader> shaders, VkImageLayout attachmentLayout);
struct DescribedSetLayouts {
    PipelineSetLayouts layouts;
    std::vector<std::uint32_t> mainKey;
    std::vector<std::uint32_t> fragmentKey;
    std::vector<VkDescriptorBindingFlags> mainFlags;
    PipelineSetLayouts View() const { return {layouts.main, layouts.fragment, layouts.split, mainKey, fragmentKey}; }
};
DescribedSetLayouts DescribeSetLayouts(const Context& context, std::span<const CompiledShader> shaders);
ShaderRecompiler::PipelineIdentity DescribedPipelineIdentity(const ShaderRecompiler::RecompileResult& shader);
bool SplitsSets(const Context& context, std::span<const CompiledShader> shaders);
bool DrawDescriptorsFit(const Context& context, std::span<const CompiledShader> shaders, std::uint32_t colorAttachments);
std::array<std::vector<CompiledShader>, 2> TessellationGeometryPasses(std::span<const CompiledShader> shaders);
bool DrawDescriptorsFit(const Context& context, const State& state, std::span<const CompiledShader> shaders);
// Destroys the cached pipelines of a device; to be called before the device goes away. Without it,
// entries of a gone device are recognised by their buffer pool (made and reset with the device, so
// it tells device instances apart when the loader reuses a VkDevice handle) and forgotten unused.
void ClearCachedPipelines(VkDevice device);
bool HasStencil(VkFormat format);
// Device limit checks of the viewport, which is dynamic state and so no longer checked by Pipeline.
void ValidateViewport(const Context& context, const VkViewport& viewport);
void ValidateDepthBounds(const Context& context, const State& state);
void ValidateMeshLimits(const Context& context, const ShaderRecompiler::MeshConfiguration& mesh, std::uint32_t invocations);
void ValidateLineWidth(const Context& context, float width);
float LinePrimitiveWidth(const Context& context, float width);
void ValidateProvokingVertex(const Context& context, const State& state, std::span<const CompiledShader> shaders = {});
bool BarycentricPatches(const State& state, std::span<const CompiledShader> shaders);
bool GeneratedAfterVertex(const State& state, std::span<const CompiledShader> shaders);
bool StereoGeometryStage(const State& state, std::span<const CompiledShader> shaders);
bool ReadsFrontFacing(std::span<const CompiledShader> shaders);
bool BarycentricPatchTopology(const State& state, bool primitiveListRestart, bool indexed);
bool LastVertexPatches(const State& state, std::span<const CompiledShader> shaders, bool provokingVertexLast, bool tessellation, bool primitiveListRestart, bool indexed);
bool LastVertexPerVertexInputs(const State& state, std::span<const CompiledShader> shaders, bool provokingVertexLast);
bool BarycentricGeometryRoute(const ShaderRecompiler::RecompileResult& vertex, bool lastVertexPatches, bool geometryShaders, bool tessellation);
bool ValidateSampleLocations(const Context& context, const State& state);

void ValidateShaderPair(const ShaderRecompiler::RecompileResult& vertex, const ShaderRecompiler::RecompileResult& fragment);
bool ShadersWriteMemory(std::span<const CompiledShader> shaders);
bool ShadersObserveVertexIndex(std::span<const CompiledShader> shaders);
bool DeclaresEarlyFragmentTests(const ShaderRecompiler::RecompileResult& program);
bool SampleMaskAfterEarlyTests(const Context& context, const State& state, std::span<const CompiledShader> shaders);
std::vector<std::uint32_t> WithEarlyFragmentTests(std::span<const std::uint32_t> words);
void ValidateSampleMask(const Context& context, const State& state, std::span<const CompiledShader> shaders);
void ValidateLeadingSamples(const State& state, std::span<const CompiledShader> shaders);
// Returns the color attachment locations the pixel shader writes.
std::set<std::uint32_t> ValidateShaders(std::span<const CompiledShader> shaders, const State& state, const VkPhysicalDeviceSubgroupProperties& subgroup, bool fragmentShaderBarycentric, bool descriptorIndexing = false, bool imageInt64Atomics = false, bool geometryShader = false, bool sampleRateShading = false, bool bufferInt64Atomics = false, bool shaderClipDistance = false, bool shaderCullDistance = false, bool viewportIndexLayer = false, bool runtimeDescriptorArray = false, bool demoteToHelperInvocation = false, bool shaderTerminateInvocation = false, bool meshShader = true, bool shaderResourceMinLod = false, bool fmaFloat16 = false, bool fmaFloat32 = false);

}

#endif
