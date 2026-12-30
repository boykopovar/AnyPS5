#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_STATE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_STATE_HPP

#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Execution/include/QueueState.hpp"
#include <vector>
#include <bit>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include "Recompiler.hpp"

namespace AgcDriver::Graphics {

class Buffer;

struct TessellationCapture {
    std::shared_ptr<Buffer> header;
    std::shared_ptr<Buffer> items;
};

enum class DepthBiasUnits : std::uint8_t {
    Target,
    Unorm16,
    Float
};

enum class ShaderPath {
    Vertex,
    Geometry,
    Tessellation,
    TessellationGeometry
};

struct ShaderStages {
    ShaderPath path;
    std::uint32_t registerValue;
    std::uint32_t vertexWaveSize;
    std::uint32_t fragmentWaveSize;
    std::optional<ShaderRecompiler::MeshConfiguration> mesh;
    std::optional<ShaderRecompiler::TessellationConfiguration> tessellation;
    float minTessellationLevel = 1.0f;
    float maxTessellationLevel = 64.0f;
    std::uint32_t hullWaveSize = 64;
    std::optional<ShaderRecompiler::MeshConfiguration> tessellationGeometry;
    bool legacyVertex = false;
    bool legacyTessellation = false;
    std::uint32_t instanceStepRate = 1;
    std::optional<ShaderRecompiler::GeometryConfiguration> legacyGeometry;
};

inline constexpr std::uint16_t UnclampedBlendMask = 0xffffu;

struct ColorTarget {
    std::uint64_t address;
    VkExtent2D extent;
    VkFormat format;
    std::size_t bytes;
    std::uint8_t componentMapping;
    ColorTileMode tileMode = ColorTileMode::Linear;
    std::uint32_t elementBytes = 4;
    ShaderRecompiler::ColorExportPacking packing = ShaderRecompiler::ColorExportPacking::None;
    ShaderRecompiler::ColorExportPacking truncation = ShaderRecompiler::ColorExportPacking::None;
    // DCC metadata of a compressed target (CB_COLOR_INFO DCC_ENABLE), or 0 (see DccMetadata.hpp).
    std::uint64_t dccAddress = 0;
    std::uint64_t chainDccAddress = 0;
    bool dccAlphaOnMsb = false;
    bool dccPipeAligned = false;
    std::uint64_t cmaskAddress = 0;
    std::size_t cmaskBytes = 0;
    std::uint32_t cmaskSlice = 0;
    std::size_t cmaskSliceBytes = 0;
    bool cmaskFastClear = false;
    bool cmaskLinear = false;
    bool fmaskCompression = false;
    std::uint32_t eqaaFragments = 0;
    std::uint64_t surfaceAddress = 0;
    VkExtent2D surfaceExtent{};
    std::uint32_t mipCount = 1;
    std::uint32_t mip = 0;
    bool mipTail = false;
    std::array<std::uint32_t, 2> clearWords{};
    std::uint32_t slot = 0;
    std::uint32_t depth = 1;
    std::uint32_t depthSlice = 0;
    std::uint64_t arrayAddress = 0;
    std::uint32_t arrayLastSlice = 0;
    std::uint32_t arraySlice = 0;
    std::uint32_t layers = 1;
    std::uint32_t exportIndex = 0;
    bool uintExport = false;
    bool volume = false;
    std::uint32_t pipeBankXor = 0;
    std::uint32_t gcnBaseSwizzle = 0;
    std::uint32_t samples = 1;
    std::uint32_t coverageSamples = 1;
    std::uint32_t dccControl = 0;
    std::uint64_t fmaskAddress = 0;
    std::uint32_t fmaskPipeBankXor = 0;
    std::uint32_t gcnFmaskBytes = 0;
    std::uint32_t partialWriteMask = 0;
    std::uint32_t mergeBlend = 0;
    bool staged = false;
    std::uint16_t stagedMask = 0;
    VkFormat stagedFormat = VK_FORMAT_UNDEFINED;

    bool UnclampedBlend() const {
        return packing == ShaderRecompiler::ColorExportPacking::None && partialWriteMask == UnclampedBlendMask;
    }

    bool operator==(const ColorTarget& other) const {
        return address == other.address && extent.width == other.extent.width && extent.height == other.extent.height && format == other.format &&
            bytes == other.bytes && componentMapping == other.componentMapping && tileMode == other.tileMode && elementBytes == other.elementBytes &&
            packing == other.packing && truncation == other.truncation && dccAddress == other.dccAddress && chainDccAddress == other.chainDccAddress &&
            dccAlphaOnMsb == other.dccAlphaOnMsb && dccPipeAligned == other.dccPipeAligned && cmaskAddress == other.cmaskAddress &&
            cmaskBytes == other.cmaskBytes && cmaskSlice == other.cmaskSlice && cmaskSliceBytes == other.cmaskSliceBytes && cmaskFastClear == other.cmaskFastClear && cmaskLinear == other.cmaskLinear && fmaskCompression == other.fmaskCompression && eqaaFragments == other.eqaaFragments &&
            surfaceAddress == other.surfaceAddress && surfaceExtent.width == other.surfaceExtent.width &&
            surfaceExtent.height == other.surfaceExtent.height && mipCount == other.mipCount && mip == other.mip && mipTail == other.mipTail &&
            clearWords == other.clearWords && slot == other.slot && depth == other.depth && depthSlice == other.depthSlice &&
            arrayAddress == other.arrayAddress && arrayLastSlice == other.arrayLastSlice && arraySlice == other.arraySlice && layers == other.layers &&
            exportIndex == other.exportIndex && uintExport == other.uintExport && volume == other.volume && pipeBankXor == other.pipeBankXor && gcnBaseSwizzle == other.gcnBaseSwizzle &&
            samples == other.samples && coverageSamples == other.coverageSamples && dccControl == other.dccControl &&
            fmaskAddress == other.fmaskAddress && fmaskPipeBankXor == other.fmaskPipeBankXor && gcnFmaskBytes == other.gcnFmaskBytes &&
            partialWriteMask == other.partialWriteMask && mergeBlend == other.mergeBlend && staged == other.staged && stagedMask == other.stagedMask && stagedFormat == other.stagedFormat;
    }

    std::uint64_t MemoryAddress() const {
        return volume && tileMode != ColorTileMode::Linear ? surfaceAddress : address;
    }
};

struct DepthTarget {
    std::uint64_t address;
    std::uint64_t stencilAddress;
    VkExtent2D extent;
    VkFormat format;
    float clearDepth;
    std::uint8_t clearStencil;
    std::uint64_t htileAddress = 0;
    bool htileStencil = false;
    std::uint32_t samples = 1;
    std::uint32_t depthSwizzle = 0;
    std::uint32_t pipeBankXor = 0;
    std::uint32_t firstSlice = 0;
    std::uint32_t lastSlice = 0;
    std::uint32_t layers = 1;
    std::uint32_t depthSlicePitch = 0;
    std::uint32_t stencilSlicePitch = 0;
    std::uint64_t htileSlicePitch = 0;
    bool iterate256 = false;
    bool htilePipeAligned = false;
    std::uint8_t gcnDepthTileIndex : 3 = 0;
    std::uint8_t gcnDepthTileSplit : 3 = 0;
    std::uint8_t gcnStencilTileIndex : 3 = 0;
    std::uint8_t gcnStencilTileSplit : 3 = 0;
    std::uint32_t htileVrsEncoding = 0;
    bool htileDepthOnly = false;
    bool gcn = false;
    bool depthPartiallyResident = false;
    bool stencilPartiallyResident = false;
    std::uint32_t gcnSliceTiles = 0;
    std::optional<TextureTileMode> gcnTileMode;

    bool operator==(const DepthTarget& other) const {
        return address == other.address && stencilAddress == other.stencilAddress && extent.width == other.extent.width &&
            extent.height == other.extent.height && format == other.format &&
            std::bit_cast<std::uint32_t>(clearDepth) == std::bit_cast<std::uint32_t>(other.clearDepth) && clearStencil == other.clearStencil &&
            htileAddress == other.htileAddress && htileStencil == other.htileStencil && samples == other.samples && depthSwizzle == other.depthSwizzle &&
            pipeBankXor == other.pipeBankXor && firstSlice == other.firstSlice && lastSlice == other.lastSlice && iterate256 == other.iterate256 &&
            htilePipeAligned == other.htilePipeAligned && htileVrsEncoding == other.htileVrsEncoding && htileDepthOnly == other.htileDepthOnly &&
            gcn == other.gcn && gcnTileMode == other.gcnTileMode && gcnSliceTiles == other.gcnSliceTiles && gcnDepthTileIndex == other.gcnDepthTileIndex && gcnStencilTileIndex == other.gcnStencilTileIndex && gcnDepthTileSplit == other.gcnDepthTileSplit && gcnStencilTileSplit == other.gcnStencilTileSplit && depthPartiallyResident == other.depthPartiallyResident && stencilPartiallyResident == other.stencilPartiallyResident &&
            layers == other.layers && depthSlicePitch == other.depthSlicePitch && stencilSlicePitch == other.stencilSlicePitch && htileSlicePitch == other.htileSlicePitch;
    }
};

enum class RasterDepthClamp : std::uint8_t { Disabled = 0, WithoutClip = 1, WithClip = 2 };

struct State {
    ShaderStages stages;
    std::optional<DepthTarget> depth;
    bool depthTest = false;
    bool depthWrite = false;
    bool depthCopySource = false;
    VkCompareOp depthCompare = VK_COMPARE_OP_ALWAYS;
    bool depthBoundsTest = false;
    float minDepthBounds = 0.0f;
    float maxDepthBounds = 1.0f;
    bool depthBias = false;
    float depthBiasConstant = 0.0f;
    DepthBiasUnits depthBiasUnits = DepthBiasUnits::Target;
    float depthBiasSlope = 0.0f;
    float depthBiasClamp = 0.0f;
    bool depthBiasPerFace = false;
    float backDepthBiasConstant = 0.0f;
    float backDepthBiasSlope = 0.0f;
    bool stencilTest = false;
    VkStencilOpState stencilFront{};
    VkStencilOpState stencilBack{};
    std::optional<std::uint32_t> stencilReplayReference;
    bool countsSamples = true;
    ColorTarget color;
    std::vector<ColorTarget> colors;
    std::vector<VkPipelineColorBlendAttachmentState> blends;
    bool hasColorTarget;
    bool rectList = false;
    bool quadList = false;
    bool rasterizerDiscard = false;
    std::shared_ptr<const TessellationCapture> tessellationCapture;
    bool dualSourceBlend = false;
    std::uint32_t reversedBlend = 0;
    VkExtent2D renderExtent;
    std::uint32_t renderLayers = 1;
    std::uint32_t meshLayerBase = 0;
    std::uint32_t meshLayerCount = 0xffffffffu;
    std::uint32_t layerExports = 0;
    std::uint32_t viewportExports = 0;
    std::uint32_t stereoViewport = 0;
    VkPrimitiveTopology topology;
    bool primitiveRestart = false;
    VkViewport viewport;
    std::vector<VkViewport> extraViewports;
    std::vector<VkRect2D> viewportScissors;
    bool negativeOneToOne;
    RasterDepthClamp depthClamp = RasterDepthClamp::Disabled;
    float depthScale = 1;
    float depthOffset = 0;
    float depthClampMin = 0;
    float depthClampMax = 1;
    struct DepthRemap {
        std::uint32_t mode = 0;
        float scale = 1;
        float offset = 0;
        bool operator==(const DepthRemap&) const = default;
    } depthRemap;
    bool alphaToCoverage = false;
    bool ditheredAlphaToCoverage = false;
    std::uint8_t ditheredAlphaSamples = 8;
    ShaderRecompiler::SingleSampleDither singleSampleDither = ShaderRecompiler::SingleSampleDither::None;
    bool perSampleShading = false;
    bool mergedCoverage = false;
    bool truncatedCoverage = false;
    bool leadingSamples = false;
    std::uint32_t depthAnchorSamples = 0;
    std::array<std::uint32_t, 4> depthAnchorMap{};
    VkConservativeRasterizationModeEXT conservativeRasterization = VK_CONSERVATIVE_RASTERIZATION_MODE_DISABLED_EXT;
    VkRect2D scissor;
    VkCullModeFlags cullMode;
    VkPolygonMode polygonMode = VK_POLYGON_MODE_FILL;
    float lineWidth = 1.0f;
    VkFrontFace frontFace;
    VkProvokingVertexModeEXT provokingVertexMode = VK_PROVOKING_VERTEX_MODE_FIRST_VERTEX_EXT;
    VkPipelineColorBlendAttachmentState blend;
    std::array<float, 4> blendConstants;
    std::uint8_t colorRop = 0xccu;
    std::uint32_t samples = 1;
    std::array<std::uint8_t, 32> sampleLocations{};
    bool customSampleLocations = false;
    bool sampleLocationGrid = false;
    std::uint32_t paClVsOutCntl = 0;
    bool vertexPoints = false;
    float pointSize = 1.0f;
    float pointSizeMin = 0.0f;
    float pointSizeMax = 0.0f;
    std::array<std::uint16_t, 4> quadSampleMask{0xffffu, 0xffffu, 0xffffu, 0xffffu};
    bool pixelEarlyZ = false;
    bool pixelKill = false;
};

// PA_CL_VS_OUT_CNTL bits that place position exports (clip and cull distances, the misc and the two
// distance vectors); a vertex program that exports pos1..pos3 depends on them.
inline constexpr std::uint32_t PositionExportLayoutBits = 0xffffu | (1u << 21u) | (1u << 22u) | (1u << 23u) | (1u << 24u);
inline constexpr std::uint32_t ViewportIndexExport = 1u << 19u;
inline constexpr std::uint32_t MaxViewports = 16;

inline constexpr std::uint8_t CopyRop = 0xccu;
VkLogicOp LogicOpFromRop(std::uint8_t rop);

ShaderStages DecodeShaderStages(const QueueState& queue, bool vertexWorkgroup = false);
void ApplyPointSize(const State& state, ShaderRecompiler::ShaderVertexStageInfo& vertex);
void ApplyInstanceStepRate(const State& state, ShaderRecompiler::ShaderVertexStageInfo& vertex);
State DecodeState(const QueueState& queue, bool vertexWorkgroup = false);
void ApplyNativeRasterDepthClamp(const Context& context, const Registers& registers, State& state, const ShaderRecompiler::ShaderPixelStageInfo& pixel);
void ApplyDepthRemap(const Context& context, State& state);
void ApplyViewportIndex(const Context& context, State& state);
inline std::uint32_t ViewportCount(const State& state) { return 1u + static_cast<std::uint32_t>(state.extraViewports.size()); }
void ApplyDepthBoundsEmulation(const Context& context, State& state, const ShaderRecompiler::ShaderPixelStageInfo& pixel);
void ApplyReadOnlyDepthBoundsComparison(State& state, const ShaderRecompiler::ShaderPixelStageInfo& pixel, bool enabled);
void NormalizeUnusedViewportDepth(State& state, const ShaderRecompiler::ShaderPixelStageInfo& pixel);
inline constexpr std::uint32_t GraphicsBorderColorBase = 0x20;
inline constexpr std::uint32_t ComputeBorderColorBase = 0x380;
std::optional<std::uint64_t> BorderColorTableBase(const Registers& registers, std::uint32_t low);
std::uint32_t StageWaveSize(const ShaderStages& stages, ShaderRecompiler::ShaderStage stage);
std::optional<ShaderRecompiler::MeshConfiguration> StageMeshConfiguration(const ShaderStages& stages, ShaderRecompiler::ShaderStage stage);
std::optional<ShaderRecompiler::GeometryConfiguration> StageGeometryConfiguration(const ShaderStages& stages, ShaderRecompiler::ShaderStage stage);
std::uint32_t StagePushLimit(const ShaderStages& stages, std::uint32_t pushOffset, bool depthRemap);
std::array<VkSampleLocationEXT, 32> SampleLocations(const State& state);
std::array<std::uint8_t, 32> PixelSampleLocations(const State& state, const ShaderRecompiler::ShaderPixelStageInfo& pixel);
VkExtent2D SampleLocationGrid(const State& state);
using SampleOrder = std::array<std::uint32_t, 4>;
inline constexpr std::uint32_t KeptSampleOrder = 0x76543210u;
std::optional<SampleOrder> SameSetSampleOrder(const State& state);
bool ReordersSamples(const SampleOrder& order);
std::uint32_t InvertSampleOrder(std::uint32_t order);
std::uint32_t HostSampleBits(std::uint32_t guestBits, std::uint32_t order);
bool SampleMaskFollowsOrder(const State& state, const SampleOrder& order);
bool SampleMaskInShader(const State& state, const SampleOrder& order, bool staticMaskStopsShading);
std::array<std::uint16_t, 4> QuadSampleMasks(const State& state, const SampleOrder& order, bool staticMaskStopsShading = true);
std::array<std::uint8_t, 8> ExportMappings(const State& state);
std::array<ShaderRecompiler::ColorExportPacking, 8> ExportPackings(const State& state);
std::uint32_t PackedWriteMask(std::uint8_t componentMapping, std::uint32_t exportedMask);
std::uint32_t PackedWriteMask(ShaderRecompiler::ColorExportPacking packing, std::uint8_t componentMapping, std::uint32_t exportedMask);
std::uint32_t PackedBlendControl(std::uint32_t blendControl);
std::uint32_t PackedBlendControl(ShaderRecompiler::ColorExportPacking packing, std::uint32_t blendControl);
GuestTextureResource TargetMergeSurface(const ColorTarget& color);
ColorTarget StagedMergeTarget(const ColorTarget& staged);
bool StencilWrites(const State& state);
bool DepthStencilWrites(const State& state);
bool DepthStencilTests(const State& state);
std::uint32_t LateTestMergeSplitTargets(const Registers& context, const State& state, const ShaderRecompiler::ShaderPixelStageInfo& pixel, std::span<const std::uint32_t> capabilities);
std::vector<ShaderRecompiler::TargetMerge> ExportTargetMerges(const State& state);
void DropUnwrittenExports(const State& state, ShaderRecompiler::ShaderPixelStageInfo& pixel);
ShaderRecompiler::RasterPrimitive RasterPrimitiveOf(const State& state);
bool RasterizesPointsOrLines(const State& state);
bool CollapsedViewportDrawsNothing(const State& state);
bool DrawsLinePrimitives(const State& state);
State TessellationCapturePass(const State& state);
bool PartialSampleMask(const State& state);
bool UniformSampleMask(const State& state);
VkSampleMask HostSampleMask(const State& state);
std::uint8_t QuadPixelMask(const State& state);
std::array<std::uint16_t, 4> QuadSampleMasks(const State& state);
ColorTarget DecodeColorBuffer(const Registers& context, std::uint32_t slot, bool allowMultisampleDcc = false);
struct ReversedBlend {
    VkPipelineColorBlendAttachmentState blend;
    std::uint32_t shaderCode;
    std::array<float, 4> constants{};
    std::uint32_t constantMask = 0;
};
ReversedBlend TranslateReversedBlend(std::uint32_t blendControl, std::uint8_t componentMapping, VkFormat format, bool forceDestinationAlphaOne, const std::array<float, 4>& constants);
std::size_t CmaskBytes(std::uint32_t width, std::uint32_t height);
std::uint32_t ColorWriteMask(const Registers& context);
VkFormat ColorTargetDccClearFormat(const ColorTarget& color);
GuestTextureResource SurfaceForTarget(const ColorTarget& color);
std::uint32_t ColorSliceXor(const ColorTarget& color, std::uint32_t slice);
std::uint64_t ColorSliceBytes(const ColorTarget& color);
GuestTextureResource ArraySurfaceForTarget(const ColorTarget& color);

struct ColorMetadataPass {
    enum class Mode { EliminateFastClear, DccDecompress, Resolve, FmaskDecompress };
    Mode mode;
    std::vector<ColorTarget> targets;
    std::optional<ColorTarget> source;
};
std::optional<ColorMetadataPass> DecodeColorMetadataPass(const QueueState& queue);
struct DepthExpandPass {
    DepthTarget source;
    std::uint64_t destination;
    std::uint64_t stencilDestination = 0;
};
std::optional<DepthExpandPass> DecodeDepthExpandPass(const QueueState& queue);
struct DepthCopyPass {
    DepthTarget source;
    std::uint32_t sample;
    ColorTarget color;
    bool stencil = false;
};
std::optional<DepthCopyPass> DecodeDepthCopyPass(const QueueState& queue);
std::string DepthMaintenanceRejection(const QueueState& queue);
bool DepthResummarizeDrawsNothing(const QueueState& queue);
struct DepthRenderControl {
    std::uint64_t address;
    std::uint32_t samples;
    std::uint32_t control;
};
std::optional<DepthRenderControl> DecodeDepthRenderControl(const QueueState& queue);
// The message DecodeState (or the pixel stage decode after it) would throw for the register rules
// this precheck covers, evaluated without exceptions before the draw is decoded; empty when they
// pass (DecodeState still checks everything). A register a rule needs that is absent is no verdict.
std::string DrawRejection(const QueueState& queue, bool indexed);
bool PixelProgramSkipped(const QueueState& queue);
std::string NullPixelProgramRejection(const QueueState& queue);

// The recording facade of the draw decoders (design_cpu_final M8, step 8a): every register read
// of DecodeShaderStages, DecodeState, DrawRejection, DecodePixelStageInfo and Driver::draw's
// program prepare goes through NoteRegisterRead, which appends the bank and offset to the calling
// thread's log while one is set (null in production; Driver::draw sets one on a miss under
// APS5_VERIFY_DRAW_RECIPE=1 and checks the log against DrawKeyRegisters).
enum class RegisterBank : std::uint8_t { Context, Shader, UserConfig, Count };
struct RegisterRead {
    RegisterBank bank;
    std::uint32_t offset;
};
std::vector<RegisterRead>*& RegisterReadLog();
std::atomic<std::uint32_t>& RegisterReadLogsOpen();
class RegisterReadLogScope {
public:
    explicit RegisterReadLogScope(std::vector<RegisterRead>* log) : active(log != nullptr) {
        if (!active) return;
        RegisterReadLogsOpen().fetch_add(1, std::memory_order_relaxed);
        RegisterReadLog() = log;
    }
    ~RegisterReadLogScope() {
        if (!active) return;
        RegisterReadLog() = nullptr;
        RegisterReadLogsOpen().fetch_sub(1, std::memory_order_relaxed);
    }
    RegisterReadLogScope(const RegisterReadLogScope&) = delete;
    RegisterReadLogScope& operator=(const RegisterReadLogScope&) = delete;

private:
    bool active;
};
inline void NoteRegisterRead(RegisterBank bank, std::uint32_t offset) {
    if (RegisterReadLogsOpen().load(std::memory_order_relaxed) == 0) return;
    if (auto* log = RegisterReadLog()) log->push_back({bank, offset});
}
inline const char* RegisterBankName(RegisterBank bank) {
    return bank == RegisterBank::Context ? "context" : bank == RegisterBank::Shader ? "shader" : "user-config";
}

// The frozen table of the registers the draw decoders read, as [first, first + count) per bank in
// bank and offset order: the draw key (Driver::draw) hashes every present register of these
// ranges with its offset, so the decoded state, pixel and program inputs are a pure function of
// the key. A range covers whole register groups (the eight CB_COLOR slots, the 32 user words of
// each bank, the interpolator controls) whether or not a draw's slot count or user count reaches
// them: a stricter key, never a wrong one. A register the decoders read that the table lacks would
// be a wrong hit, which the facade's log finds (DrawKeyCovers) on every verified miss.
struct DrawKeyRange {
    RegisterBank bank;
    std::uint32_t first;
    std::uint32_t count;
};
inline constexpr std::array<DrawKeyRange, 57> DrawKeyRegisters{{
    {RegisterBank::Context, 0x000, 2}, {RegisterBank::Context, 0x002, 2}, {RegisterBank::Context, 0x005, 1}, {RegisterBank::Context, 0x007, 7}, {RegisterBank::Context, 0x010, 8}, {RegisterBank::Context, 0x01a, 5},
    {RegisterBank::Context, 0x080, 4}, {RegisterBank::Context, 0x08c, 4}, {RegisterBank::Context, 0x090, 2}, {RegisterBank::Context, 0x094, 0x20}, {RegisterBank::Context, 0x0b4, 0x20}, {RegisterBank::Context, 0x105, 4}, {RegisterBank::Context, 0x10b, 3}, {RegisterBank::Context, 0x10f, 0x60},
    // SPI_PS_INPUT_CNTL_0..31, SPI_PS_INPUT_ENA/ADDR, SPI_PS_IN_CONTROL .. SPI_BARYC_CNTL, SPI_SHADER_POS/Z/COL_FORMAT,
    // CB_BLEND0..7_CONTROL, GE_MAX_OUTPUT_PER_SUBGROUP.
    {RegisterBank::Context, 0x191, 32}, {RegisterBank::Context, 0x1b3, 3}, {RegisterBank::Context, 0x1b6, 3}, {RegisterBank::Context, 0x1c3, 3}, {RegisterBank::Context, 0x1e0, 8}, {RegisterBank::Context, 0x1ff, 1},
    // DB_DEPTH_CONTROL .. PA_CL_VS_OUT_CNTL, PA_STEREO_CNTL, PA_SC_MODE_CNTL_0/1, VGT_GS_MODE, VGT_GS_VERT_ITEMSIZE,
    // PA_SU_VTX_CNTL, the sample masks, PA_SC_CONSERVATIVE_RASTERIZATION_CNTL.
    {RegisterBank::Context, 0x200, 8}, {RegisterBank::Context, 0x210, 1}, {RegisterBank::Context, 0x280, 3}, {RegisterBank::Context, 0x286, 2}, {RegisterBank::Context, 0x290, 1}, {RegisterBank::Context, 0x292, 2}, {RegisterBank::Context, 0x29b, 1}, {RegisterBank::Context, 0x2a8, 2}, {RegisterBank::Context, 0x2ab, 2}, {RegisterBank::Context, 0x2af, 1}, {RegisterBank::Context, 0x2ce, 1}, {RegisterBank::Context, 0x2d3, 1}, {RegisterBank::Context, 0x2d5, 6}, {RegisterBank::Context, 0x2db, 2}, {RegisterBank::Context, 0x2de, 6}, {RegisterBank::Context, 0x2e4, 2}, {RegisterBank::Context, 0x2f8, 2}, {RegisterBank::Context, 0x2fe, 16}, {RegisterBank::Context, 0x30e, 2}, {RegisterBank::Context, 0x313, 1},
    // CB_COLOR0..7_BASE .. DCC_BASE (15 words a slot), CB_COLOR0..7_BASE_EXT, DCC_BASE_EXT, ATTRIB2, ATTRIB3.
    {RegisterBank::Context, 0x318, 0x78}, {RegisterBank::Context, 0x390, 8}, {RegisterBank::Context, 0x398, 0x10}, {RegisterBank::Context, 0x3a8, 0x18},
    // The pixel program address, RSRC2 and user words; the geometry-back user pointer and program
    // address; the vertex/geometry-front RSRC1/RSRC2 and user words; the vertex program address;
    // the hull user pointer, program address, RSRC2 and user words; the local program address.
    {RegisterBank::Shader, 0x008, 0x24}, {RegisterBank::Shader, 0x048, 0x14}, {RegisterBank::Shader, 0x082, 2}, {RegisterBank::Shader, 0x088, 2}, {RegisterBank::Shader, 0x08a, 0x22}, {RegisterBank::Shader, 0x0c8, 0x24}, {RegisterBank::Shader, 0x102, 2}, {RegisterBank::Shader, 0x108, 2}, {RegisterBank::Shader, 0x10b, 0x21}, {RegisterBank::Shader, 0x148, 0x24},
    // GE_PRIM_TYPE, GE_MULTI_PRIM_IB_RESET_EN, the geometry subgroup sizes.
    {RegisterBank::UserConfig, 0x242, 1}, {RegisterBank::UserConfig, 0x24b, 1}, {RegisterBank::UserConfig, 0x25b, 1},
}};
bool SplitsAlternateAlpha(const State& state);
bool StencilOperationValueReplaces(const Registers& context);
bool StencilReferenceUnused(const State& state);
// Whether DrawKeyRegisters holds the read.
bool DrawKeyCovers(RegisterRead read);

}

#endif
