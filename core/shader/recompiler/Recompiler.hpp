#ifndef CORE_SHADER_RECOMPILIER_INCLUDE_SHADER_RECOMPILIER_RECOMPILER_HPP
#define CORE_SHADER_RECOMPILIER_INCLUDE_SHADER_RECOMPILIER_RECOMPILER_HPP

#include "RuntimeAbi.hpp"
#include "BindlessImageAbi.hpp"
#include "TexelOffsetLimits.hpp"
#include "PipelineSpecialization.hpp"
#include "ImageOverwrite.hpp"
#include "SharedList.hpp"
#include "prx/libc/include/general/AtomicSharedPtr.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <ranges>
#include <stdexcept>
#include <functional>
#include <utility>
#include <string>
#include <string_view>
#include <vector>

namespace ShaderRecompiler {

enum class ShaderStage {
    Compute,
    Vertex,
    TessellationControl,
    TessellationEvaluation,
    Geometry,
    Fragment,
    Local,
    Mesh
};

struct MemoryRegion {
    std::uint64_t guestAddress;
    std::span<const std::byte> bytes;
};

class MemoryRegionView : public std::span<const MemoryRegion> {
    using Base = std::span<const MemoryRegion>;
public:
    using Base::Base;
    constexpr MemoryRegionView() noexcept = default;
    constexpr MemoryRegionView(Base value) noexcept : Base(value) {}
    template <std::ranges::contiguous_range TRange>
        requires (!std::ranges::borrowed_range<TRange>)
    MemoryRegionView(TRange&&) = delete;
};

struct ShaderBinary {
    ShaderStage stage;
    std::uint64_t codeAddress;
    std::span<const std::uint32_t> code;
    std::uint64_t headerAddress;
    std::span<const std::byte> header;
};

struct ShaderComputeStageInfo {
    std::array<std::uint32_t, 3> numThreads;
    std::uint32_t ldsSizeDwords;
    std::array<bool, 3> groupIdEnable;
    bool tgSizeEnable;
    std::uint32_t threadIdComponentCount;
    std::array<std::uint32_t, 3> partialThreads;
    std::uint32_t scratchDwords = 0;
    std::uint32_t granulatedVgprCount = 0;
    std::uint32_t sharedVgprBlocks = 0;

    [[nodiscard]] bool PartialGroups() const {
        return partialThreads != std::array<std::uint32_t, 3>{};
    }
};

enum class PixelInput : std::uint32_t {
    PerspectiveSample,
    PerspectiveCenter,
    PerspectiveCentroid,
    PerspectivePullModel,
    LinearSample,
    LinearCenter,
    LinearCentroid,
    LineStipple,
    PositionX,
    PositionY,
    PositionZ,
    PositionW,
    FrontFace,
    Ancillary,
    SampleCoverage,
    PositionFixedPoint,
    Count
};

constexpr std::uint32_t PixelInputBit(PixelInput input) {
    return 1u << static_cast<std::uint32_t>(input);
}

constexpr std::uint32_t PixelInputVgprCount(PixelInput input) {
    switch (input) {
    case PixelInput::PerspectiveSample:
    case PixelInput::PerspectiveCenter:
    case PixelInput::PerspectiveCentroid:
    case PixelInput::LinearSample:
    case PixelInput::LinearCenter:
    case PixelInput::LinearCentroid:
        return 2u;
    case PixelInput::PerspectivePullModel:
        return 3u;
    default:
        return 1u;
    }
}

constexpr std::uint32_t PixelInputVgpr(std::uint32_t inputAddr, PixelInput input) {
    std::uint32_t vgpr = 0;
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(input); ++i) {
        if ((inputAddr & (1u << i)) != 0u) vgpr += PixelInputVgprCount(static_cast<PixelInput>(i));
    }
    return vgpr;
}

enum class ConservativeZExport : std::uint8_t {
    AnyZ,
    LessThanZ,
    GreaterThanZ
};

enum class ColorExportPacking : std::uint8_t {
    None,
    Unorm10_11_11,
    Float11_11_10,
    Unorm4_4_4_4,
    Uint,
    UintClamp8,
    UintClamp16,
    UintMask8,
    UintMask16,
    UintClamp10_10_10_2,
    UintMask10_10_10_2,
    Sint,
    Unorm4_4_4_4Truncated,
    Unorm10_11_11Truncated,
    UnormTruncated8,
    UnormTruncated16,
    UnormTruncated10_10_10_2,
    UnormTruncated5_6_5,
    UnormTruncated5_5_5_1,
    Unorm10_10_10_2
};

inline constexpr auto LastColorExportPacking = ColorExportPacking::Unorm10_10_10_2;

constexpr bool TruncatesUnorm(ColorExportPacking packing) {
    return packing >= ColorExportPacking::UnormTruncated8 && packing <= ColorExportPacking::UnormTruncated5_5_5_1;
}

enum class RasterPrimitive : std::uint8_t {
    Point,
    Line,
    Triangle,
    Rectangle
};

enum class PixelPositionLocation : std::uint8_t {
    Center,
    Centroid,
    Sample,
    UpperLeft
};

constexpr float SampleLocationOffset(std::uint8_t location, std::uint32_t axis) {
    const auto nibble = (static_cast<std::uint32_t>(location) >> (4u * axis)) & 0xfu;
    return static_cast<float>(static_cast<std::int32_t>(nibble & 7u) - static_cast<std::int32_t>(nibble & 8u)) / 16.0f;
}

namespace ReversedBlendCode {

inline constexpr std::uint32_t Enable = 1u;
inline constexpr std::uint32_t ColorShift = 8u;
inline constexpr std::uint32_t SecondShift = 16u;
inline constexpr std::uint32_t RouteBits = 2u;
inline constexpr std::uint32_t RouteMask = 3u;
inline constexpr std::uint32_t Routes = 0xffu;
inline constexpr std::uint32_t Own = 0u;
inline constexpr std::uint32_t Component0 = 1u;
inline constexpr std::uint32_t Zero = 2u;
inline constexpr std::uint32_t One = 3u;

}

namespace Packed4444Blend {

inline constexpr std::uint32_t Enabled = 1u << 30u;
inline constexpr std::uint32_t EquationMask = 0x7ffu;
inline constexpr std::uint32_t AlphaShift = 11u;
inline constexpr std::uint32_t MappingShift = 22u;

constexpr std::uint32_t EncodeEquation(std::uint32_t source, std::uint32_t destination, std::uint32_t operation) {
    return source | (destination << 4u) | (operation << 8u);
}

constexpr std::uint32_t Encode(std::uint32_t mapping, std::uint32_t color, std::uint32_t alpha) {
    return Enabled | (mapping << MappingShift) | (alpha << AlphaShift) | color;
}

constexpr bool SupportsFactor(std::uint32_t factor) {
    return factor <= 9u || factor == 14u;
}

constexpr bool ValidEquation(std::uint32_t equation) {
    return SupportsFactor(equation & 0xfu) && SupportsFactor((equation >> 4u) & 0xfu) && (equation >> 8u) <= 4u;
}

}

struct TargetBlend {
    bool enabled = false;
    bool snorm = false;
    std::uint8_t colorSource = 0;
    std::uint8_t colorDestination = 0;
    std::uint8_t colorOperation = 0;
    std::uint8_t alphaSource = 0;
    std::uint8_t alphaDestination = 0;
    std::uint8_t alphaOperation = 0;
    std::uint8_t writeMask = 0;
    std::array<std::uint32_t, 4> constants{};

    bool operator==(const TargetBlend&) const = default;
};

struct TargetMerge {
    std::uint8_t target = 0;
    std::uint32_t mask = 0;
    std::uint8_t samples = 1;
    ColorExportPacking packing = ColorExportPacking::None;
    std::uint32_t blendControl = 0;
    bool layered = false;
    std::uint32_t firstSlice = 0;
    std::uint32_t lastSlice = 0;
    std::array<std::uint32_t, 8> descriptor{};
    bool depthStencilWrites = false;
    bool depthStencilTests = false;
    TargetBlend blend{};

    bool operator==(const TargetMerge&) const = default;
};

enum class SingleSampleDither : std::uint8_t {
    None,
    E701,
    Rounded18701
};

struct ShaderPixelStageInfo {
    std::uint32_t interpolatorCount;
    std::array<std::uint32_t, 32> interpolatorSettings;
    bool wave32;
    std::uint32_t inputAddr;
    bool hasPerspectiveCenterVgpr;
    bool perspectiveCentroid;
    bool posX;
    bool posY;
    bool posZ;
    bool posW;
    bool frontFace;
    bool frontFaceAllBits;
    bool ancillary;
    bool sampleShading;
    bool noPerspective;
    bool linearCentroid;
    bool pixelKillEnable;
    bool depthExportEnable;
    float depthExportMin = 0.0f;
    float depthExportMax = 1.0f;
    bool sampleMaskExportEnable;
    bool earlyZ;
    bool executeOnNoop;
    ConservativeZExport conservativeZExport;
    bool orderedPixelShader;
    std::array<std::uint8_t, 8> targetOutputMode;
    std::array<std::uint8_t, 8> targetExportMapping;
    std::array<ColorExportPacking, 8> targetExportPacking;
    bool dualSourceBlend;
    bool alphaToCoverage;
    bool stencilRefExportEnable;
    bool stencilOperationValueExport = false;
    RasterPrimitive rasterPrimitive = RasterPrimitive::Triangle;
    bool layerExported = false;
    bool ditheredAlphaToCoverage = false;
    std::uint8_t ditheredAlphaSamples = 8;
    SingleSampleDither singleSampleDither = SingleSampleDither::None;
    std::uint8_t quadPixelMask = 0xf;
    std::array<std::uint16_t, 4> quadSampleMask{0xffffu, 0xffffu, 0xffffu, 0xffffu};
    std::uint32_t reversedBlend = 0;
    bool iteratesSamples = false;
    PixelPositionLocation positionLocation = PixelPositionLocation::Center;
    std::array<std::uint8_t, 32> sampleLocations{};
    std::vector<TargetMerge> targetMerges{};
    std::array<std::uint32_t, 4> sampleOrder{};

    [[nodiscard]] std::optional<std::uint8_t> RuntimeQuadPixelMask() const {
        if (quadPixelMask == 0xfu || quadSampleMask != std::array<std::uint16_t, 4>{0xffffu, 0xffffu, 0xffffu, 0xffffu}) return std::nullopt;
        return quadPixelMask;
    }
};

struct ShaderVertexBufferResource {
    std::array<std::uint32_t, 4> fields;
};

struct ShaderVertexResourceDestination {
    std::int32_t registerStart;
    std::int32_t registersNum;
    std::int32_t attrId;
    std::uint32_t fetchIndex;
};

struct ShaderVertexStageInfo {
    static constexpr std::uint32_t MaxResources = 32;
    std::array<ShaderVertexBufferResource, MaxResources> resources;
    std::array<ShaderVertexResourceDestination, MaxResources> resourcesDst;
    std::uint32_t resourcesNum;
    std::uint32_t fetchAttribReg;
    std::uint32_t fetchBufferReg;
    bool fetchEmbedded;
    std::uint32_t paClVsOutCntl = 0;
    std::uint32_t depthRemapMode = 0;
    bool pointList = false;
    float pointSize = 1.0f;
    float pointSizeMin = 0.0f;
    float pointSizeMax = 0.0f;
    std::uint32_t instanceStepRate = 1;
};

struct ShaderFloatMode {
    std::uint32_t floatMode = 0;
    bool dx10Clamp = false;
    bool ieeeMode = false;
    bool fp16Overflow = false;

    bool operator==(const ShaderFloatMode&) const = default;
};

inline constexpr std::uint32_t InterpolationFlushResult32 = 0x80u;
inline constexpr std::uint32_t InterpolationFlushResult16 = 0x100u;
inline constexpr std::uint32_t InterpolationQuiet = 1u;
inline constexpr std::uint32_t InterpolationFlush32 = 2u;
inline constexpr std::uint32_t InterpolationFlush16 = 4u;
inline constexpr std::uint32_t InterpolationRound16Shift = 3u;
inline constexpr std::uint32_t InterpolationRound32Shift = 5u;

struct GuestContext {
    std::uint32_t waveSize;
    std::uint32_t userDataBaseRegister;
    std::span<const std::uint32_t> userData;
    std::optional<ShaderComputeStageInfo> compute;
    std::optional<ShaderPixelStageInfo> pixel;
    std::optional<ShaderVertexStageInfo> vertex;
    MemoryRegionView memory;
    std::optional<ShaderFloatMode> floatMode;
    std::span<const std::uint32_t> linkedCallFallbacks;
    std::span<const std::uint32_t> splitState;
    std::span<const std::uint32_t> liftedOffsets;
    bool convertedSamples = false;
    bool layerRowSamples = false;
};

struct SharedVectorRegisters {
    std::uint32_t base = 0;
    std::uint32_t count = 0;
};

[[nodiscard]] SharedVectorRegisters GuestSharedVectorRegisters(const GuestContext& context);

struct MeshTargetLimits {
    std::array<std::uint32_t, 3> maxWorkgroupSize;
    std::uint32_t maxWorkgroupInvocations;
    std::uint32_t maxSharedMemoryBytes;
    std::uint32_t maxOutputVertices;
    std::uint32_t maxOutputPrimitives;
    std::uint32_t maxOutputComponents;
    std::uint32_t maxOutputMemoryBytes;
    std::uint32_t outputPerVertexGranularity;
    std::uint32_t outputPerPrimitiveGranularity;
};

struct TessellationTargetLimits {
    std::uint32_t maxPatchSize;
    std::uint32_t maxControlPerVertexInputComponents;
    std::uint32_t maxControlPerVertexOutputComponents;
    std::uint32_t maxControlPerPatchOutputComponents;
    std::uint32_t maxControlTotalOutputComponents;
    std::uint32_t maxEvaluationInputComponents;
    std::uint32_t maxEvaluationOutputComponents;
};

struct DescriptorTargetLimits {
    std::uint32_t stageResources = 0;
    std::uint32_t stageStorageBuffers = 0;
    std::uint32_t stageSampledImages = 0;
    std::uint32_t stageStorageImages = 0;
    std::uint32_t stageSamplers = 0;
    std::uint32_t setStorageBuffers = 0;
    std::uint32_t setSampledImages = 0;
    std::uint32_t setStorageImages = 0;
    std::uint32_t setSamplers = 0;
    std::uint32_t imageTable = 0;
    std::uint32_t storageTable = 0;
    std::uint32_t samplerTable = 0;
    std::uint32_t heapSamplers = 0;
    std::uint32_t heapSampledImages = 0;
    std::uint32_t heapStorageImages = 0;
    std::uint32_t afterBindStageResources = 0;
    std::uint32_t afterBindStageStorageBuffers = 0;
    std::uint32_t afterBindStageSampledImages = 0;
    std::uint32_t afterBindStageStorageImages = 0;
    std::uint32_t afterBindStageSamplers = 0;
    std::uint32_t afterBindSetStorageBuffers = 0;
    std::uint32_t afterBindSetSampledImages = 0;
    std::uint32_t afterBindSetStorageImages = 0;
    std::uint32_t afterBindSetSamplers = 0;
    std::uint64_t missingPlaceholderHeaps = 0;

    bool operator==(const DescriptorTargetLimits& other) const = default;
};

struct SpirvTarget {
    std::uint32_t vulkanVersion;
    std::uint32_t spirvVersion;
    std::uint32_t subgroupSize;
    std::uint32_t bdaAbiVersion;
    std::span<const std::uint32_t> supportedCapabilities;
    std::span<const std::string_view> supportedExtensions;
    bool fragmentShaderBarycentricEnabled;
    std::array<std::uint32_t, 3> maxWorkgroupSize;
    std::uint32_t maxWorkgroupInvocations;
    std::uint32_t maxWorkgroupSharedMemoryBytes;
    std::optional<MeshTargetLimits> mesh;
    std::optional<TessellationTargetLimits> tessellation;
    std::array<std::uint64_t, 2> featureDigest{};
    std::array<std::uintptr_t, 4> featureDigestSpans{};
    bool featureDigestSealed = false;
    bool nonConstantImageOffsets = false;
    std::uint32_t srgbDecodeFormats = 0;
    std::array<std::uint64_t, 2> storageReadFormats{};
    std::uint32_t maxImageArrayLayers = 0;
    bool narrowSubgroupClock = false;
    bool fixedPushSlots = false;
    bool float64DenormPreserve = false;
    bool registrationModules = false;
    std::uint32_t registrationWordLimit = 200000u;
    bool vertexSubgroups = true;
    bool tessellationEvaluationSubgroups = true;
    bool pixelWave32Subgroups = false;
    bool float16DenormPreserve = false;
    bool coupledF16F64Denorms = false;
    bool spannedWaves = false;
    bool spannedAnySubgroup = false;
    bool windowSelects = false;
    bool splitWaveGroups = false;
    bool robustBufferAccess2 = false;
    bool exactRobustLoads = false;
    bool depthRangeRemap = false;
    bool float32FlushToZero = false;
    bool waveLdsMemoryBarriers = false;
    bool float32DenormPreserve = false;
    bool fusedExactArithmetic = false;
    bool fmaFloat16 = false;
    bool fmaFloat32 = false;
    bool largePixelFunctionLdsBuffer = false;
    std::uint32_t pixelFunctionStorageDwords = 4096u;
    bool deviceScopeLdsMemoryBarriers = false;
    bool ldsLockFences = false;
    bool deviceAtomicWorkgroupMemoryBarriers = false;
    bool coherentLoopLoadBarriers = false;
    bool fragmentBarycentricBuiltins = false;
    bool barycentricBuiltinsReadFragCoord = false;
    bool meshWindowBuffer = false;
    bool hostInterpolationFirst = false;
    bool shaderImageMinLod = false;
    bool nullDescriptor = false;
    bool float16WidenNans = false;
    bool float16NarrowNans = false;
    bool float16HostNans = false;
    bool float16FusedFma = false;
    bool meshInlineFunctions = false;
    bool spannedShuffleThroughMemory = false;
    bool spannedUnreachableStays = false;
    bool spannedUnreachableVerify = false;
    bool bindlessImages = false;
    bool bindlessFragmentSubgroups = true;
    bool twoLaneSpanReadInline = false;
    std::optional<DescriptorTargetLimits> descriptorLimits;
    bool laneReadShuffle = false;
    bool runtimeBufferDescriptors = false;
    bool allowBdaLookupUnroll = false;
    bool inlineNanRepairs = false;
    bool sharedInt64Atomics = false;
    TexelOffsetLimits texelOffsetLimits{};
};

struct BindingLayout {
    std::uint32_t descriptorSet = 0u;
    std::uint32_t firstBinding = 0u;
    std::uint32_t pushConstantOffsetBytes = 0u;
    std::uint32_t pushConstantSizeBytes = 0u;
};

enum class ProgramRole {
    Main,
    GeometryBack,
    Local,
    Hull,
    Domain,
    Fragment
};

struct LinkedProgram {
    ProgramRole role;
    ShaderBinary binary;
    std::uint32_t userDataBaseRegister;
    std::uint32_t firstUserSgpr;
    std::span<const std::uint32_t> userData;
};

struct MeshConfiguration {
    std::uint32_t inputPrimitive;
    std::uint32_t primitivesPerGroup;
    std::uint32_t verticesPerGroup;
    std::uint32_t maxVertices;
    std::uint32_t maxPrimitives;
    std::uint32_t threadsPerGroup;
    std::uint32_t ldsSizeDwords;
    std::uint32_t provokingVertex;
    std::uint32_t esgsItemSize = 0;
    std::uint32_t outputPrimitiveSize = 3;
    std::uint32_t verticesPerPrimitive = 0;
};

struct TessellationConfiguration {
    std::uint32_t inputControlPoints;
    std::uint32_t outputControlPoints;
    std::uint32_t domain;
    std::uint32_t partitioning;
    std::uint32_t outputTopology;
    std::uint32_t patchesPerGroup = 256;
    std::uint32_t primitiveGroupSize = 0;
    bool breakAtInstance = false;
    std::uint32_t instancePatches = 0;
    bool drawParameters = false;
    bool mergedHull = false;
};

inline constexpr std::uint32_t MeshDrawPushOffsetBytes = 104;
inline constexpr std::uint32_t MeshDrawPushBytes = 24;
inline constexpr std::uint32_t TessellationLevelPushOffsetBytes = 120;
inline constexpr std::uint32_t TessellationLevelPushBytes = 8;
inline constexpr std::uint32_t DepthRemapPushOffsetBytes = 104;
inline constexpr std::uint32_t DepthRemapPushBytes = 8;
inline constexpr std::uint32_t MeshArgumentAddressDword = 4;
inline constexpr std::uint32_t MeshArgumentIndexCountDword = 3;
inline constexpr std::uint32_t MeshArgumentFirstIndexDword = 4;
inline constexpr std::uint32_t MeshArgumentBytes = 20;
inline constexpr std::uint32_t MeshIndexRestartTable = 0x100;
inline constexpr std::uint32_t MeshLayerStrideShift = 16;
inline constexpr std::uint32_t MeshLayerStrideLimit = 0xffff;
inline constexpr std::uint32_t MeshRestartLengthDword = MeshArgumentBytes / 4;
inline constexpr std::uint32_t MeshRestartTableDword = MeshRestartLengthDword + 1;
inline constexpr std::uint32_t MeshCapturedCounterDword = MeshArgumentBytes / 4;
inline constexpr std::uint32_t MeshCapturedCapacityDword = MeshCapturedCounterDword + 1;
inline constexpr std::uint32_t MeshCapturedHeaderBytes = 4 * (MeshCapturedCapacityDword + 1);
inline constexpr std::uint32_t MeshCapturedItemAddressDword = 0;
inline constexpr std::uint32_t TessellationCaptureArgumentAddressDword = 2;
inline constexpr std::uint32_t MeshIndexBufferUserWord = 4;
inline constexpr std::uint32_t WorkgroupMemoryDescriptorSet = 1;
inline constexpr std::uint32_t ScratchPoolDescriptorSet = 2;

struct GraphicsDrawParameters {
    std::uint64_t indexAddress;
    std::uint32_t indexCount;
    std::uint32_t indexElementBytes;
    std::uint32_t instanceCount;
};

struct FragmentParameter {
    std::uint32_t location;
    std::uint32_t sourceLocation;
    bool flat;
    bool perVertex;
    bool custom = false;
    bool flatP10 = false;
    bool vertexOrder = false;
    bool flatP20 = false;
    bool operator==(const FragmentParameter&) const = default;
};

struct BarycentricEmulation {
    bool active = false;
    bool smooth = false;
    bool linear = false;
    bool smoothOffset = false;
    bool operator==(const BarycentricEmulation&) const = default;
};

struct MeshBarycentricLayout {
    BarycentricEmulation emulation;
    std::vector<FragmentParameter> parameters;
    bool operator==(const MeshBarycentricLayout&) const = default;
};

struct GraphicsCompileContext {
    std::uint32_t firstUserSgpr;
    std::span<const LinkedProgram> linkedPrograms;
    std::optional<MeshConfiguration> mesh;
    std::optional<TessellationConfiguration> tessellation;
    GraphicsDrawParameters draw;
    std::optional<MeshBarycentricLayout> meshBarycentrics;
    bool emulateBarycentrics = false;
    std::uint32_t meshLayerLocation = 0xffffffffu;
    bool specializedImageSelectors = false;
};

struct RecompileRequest {
    ShaderBinary shader;
    GuestContext context;
    SpirvTarget target;
    BindingLayout layout;
    std::optional<GraphicsCompileContext> graphics;
    bool useCache = true;
    std::optional<bool> gcnGuestShaders;
};

inline std::uint32_t TessellationInstancePatches(const RecompileRequest& request) {
    if (!request.graphics || !request.graphics->tessellation || request.graphics->draw.instanceCount <= 1u || request.graphics->tessellation->breakAtInstance || request.graphics->tessellation->inputControlPoints == 0u) return 0u;
    return request.graphics->draw.indexCount / request.graphics->tessellation->inputControlPoints;
}

enum class DescriptorKind {
    UniformBuffer,
    StorageBuffer,
    UniformTexelBuffer,
    StorageTexelBuffer,
    SampledImage,
    StorageImage,
    Sampler
};

enum class DescriptorImageShape {
    Image1D,
    Image2D,
    Image2DArray,
    ImageCube,
    Image3D,
    Image1DArray,
    Image2DMultisample,
    Image2DMultisampleArray
};

enum class DescriptorRole {
    GuestBuffers,
    GuestImages,
    GuestSamplers,
    Gds,
    BdaPagetable,
    FaultBuffer,
    FlattenedSrt,
    ShaderData,
    ImageTable,
    SamplerTable,
    ImageTableMap,
    ImageStorageTable
};

class ElementFlags {
public:
    class reference {
    public:
        reference(ElementFlags& flags, std::size_t index) : flags(flags), index(index) {}
        operator bool() const { return static_cast<const ElementFlags&>(flags)[index]; }
        reference& operator=(bool flag) {
            flags.set(index, flag);
            return *this;
        }
        reference& operator=(const reference& other) { return *this = static_cast<bool>(other); }
        void flip() { flags.set(index, !static_cast<bool>(*this)); }

    private:
        ElementFlags& flags;
        std::size_t index;
    };

    class const_iterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = bool;
        using difference_type = std::ptrdiff_t;
        using pointer = void;
        using reference = bool;
        const_iterator() = default;
        const_iterator(const ElementFlags* flags, std::size_t index) : flags(flags), index(index) {}
        bool operator*() const { return (*flags)[index]; }
        const_iterator& operator++() {
            ++index;
            return *this;
        }
        const_iterator operator++(int) {
            auto previous = *this;
            ++index;
            return previous;
        }
        bool operator==(const const_iterator& other) const { return index == other.index; }
        bool operator!=(const const_iterator& other) const { return index != other.index; }

    private:
        const ElementFlags* flags = nullptr;
        std::size_t index = 0;
    };

    ElementFlags() = default;
    explicit ElementFlags(std::size_t size) { grow(size); }
    ElementFlags(std::initializer_list<bool> flags) {
        grow(flags.size());
        std::size_t index = 0;
        for (const bool flag : flags) set(index++, flag);
    }
    ElementFlags(const ElementFlags& other) : count(other.count) {
        if (Words(count) > 1) {
            heapWords = static_cast<std::uint32_t>(Words(count));
            heap = new std::uint64_t[heapWords];
            std::copy_n(other.data(), heapWords, heap);
        } else {
            bits = Words(count) == 0 ? 0 : other.data()[0];
        }
    }
    ElementFlags(ElementFlags&& other) noexcept : count(other.count), heapWords(other.heapWords) {
        if (heapWords != 0) {
            heap = other.heap;
        } else {
            bits = other.bits;
        }
        other.bits = 0;
        other.count = 0;
        other.heapWords = 0;
    }
    ElementFlags& operator=(const ElementFlags& other) {
        if (this != &other) *this = ElementFlags(other);
        return *this;
    }
    ElementFlags& operator=(ElementFlags&& other) noexcept {
        if (this != &other) {
            release();
            count = other.count;
            heapWords = other.heapWords;
            if (heapWords != 0) {
                heap = other.heap;
            } else {
                bits = other.bits;
            }
            other.bits = 0;
            other.count = 0;
            other.heapWords = 0;
        }
        return *this;
    }
    ~ElementFlags() { release(); }
    std::size_t size() const { return count; }
    bool empty() const { return count == 0; }
    void reserve(std::size_t size) {
        if (Words(size) > std::max<std::size_t>(heapWords, 1)) reallocate(Words(size));
    }
    std::size_t SpillBytes() const { return static_cast<std::size_t>(heapWords) * sizeof(std::uint64_t); }
    bool operator[](std::size_t index) const { return ((data()[index / WordFlags] >> (index % WordFlags)) & 1u) != 0; }
    reference operator[](std::size_t index) { return {*this, index}; }
    bool back() const { return (*this)[count - 1]; }
    reference back() { return {*this, count - 1}; }
    bool at(std::size_t index) const {
        if (index >= count) throw std::out_of_range("ElementFlags::at");
        return (*this)[index];
    }
    void push_back(bool flag) {
        grow(static_cast<std::size_t>(count) + 1u);
        if (flag) set(count - 1u, true);
    }
    void clear() {
        std::fill_n(data(), std::max<std::size_t>(heapWords, 1), std::uint64_t{0});
        count = 0;
    }
    void assign(std::size_t size, bool flag) {
        clear();
        resize(size, flag);
    }
    void resize(std::size_t size, bool flag = false) {
        if (size < count) {
            auto* words = data();
            const auto kept = Words(size);
            if (size % WordFlags != 0) words[kept - 1] &= (std::uint64_t{1} << (size % WordFlags)) - 1u;
            std::fill(words + kept, words + Words(count), std::uint64_t{0});
            count = static_cast<std::uint32_t>(size);
            return;
        }
        const std::size_t first = count;
        grow(size);
        if (flag) {
            for (std::size_t index = first; index < size; ++index) set(index, true);
        }
    }
    const_iterator begin() const { return {this, 0}; }
    const_iterator end() const { return {this, count}; }
    bool operator==(const ElementFlags& other) const {
        return count == other.count && std::equal(data(), data() + Words(count), other.data());
    }
    bool operator==(const std::vector<bool>& other) const {
        if (count != other.size()) return false;
        for (std::size_t index = 0; index < count; ++index) {
            if ((*this)[index] != other[index]) return false;
        }
        return true;
    }
    template<typename TVisit>
    void ForEachSet(TVisit&& visit) const {
        const auto* words = data();
        for (std::size_t i = 0; i < Words(count); ++i) {
            for (auto word = words[i]; word != 0; word &= word - 1) visit(i * WordFlags + static_cast<std::size_t>(std::countr_zero(word)));
        }
    }

private:
    static constexpr std::size_t WordFlags = 64;
    static constexpr std::size_t Words(std::size_t size) { return (size + WordFlags - 1u) / WordFlags; }
    std::uint64_t* data() { return heapWords != 0 ? heap : &bits; }
    const std::uint64_t* data() const { return heapWords != 0 ? heap : &bits; }
    void set(std::size_t index, bool flag) {
        auto& word = data()[index / WordFlags];
        const auto bit = std::uint64_t{1} << (index % WordFlags);
        word = flag ? word | bit : word & ~bit;
    }
    void reallocate(std::size_t words) {
        if (words > std::numeric_limits<std::uint32_t>::max()) throw std::length_error("ElementFlags");
        auto* grown = new std::uint64_t[words]();
        std::copy_n(data(), Words(count), grown);
        release();
        heap = grown;
        heapWords = static_cast<std::uint32_t>(words);
    }
    void grow(std::size_t size) {
        if (size > std::numeric_limits<std::uint32_t>::max()) throw std::length_error("ElementFlags");
        if (Words(size) > std::max<std::size_t>(heapWords, 1)) reallocate(std::max<std::size_t>(Words(size), std::size_t{heapWords} * 2u));
        count = static_cast<std::uint32_t>(size);
    }
    void release() {
        if (heapWords != 0) delete[] heap;
        heapWords = 0;
        bits = 0;
    }

    union {
        std::uint64_t bits = 0;
        std::uint64_t* heap;
    };
    std::uint32_t count = 0;
    std::uint32_t heapWords = 0;
};

struct DescriptorBinding {
    DescriptorKind kind;
    DescriptorRole role;
    std::uint32_t descriptorSet;
    std::uint32_t binding;
    std::uint32_t count;
    std::vector<std::uint32_t> guestDescriptor;
    bool readOnly = false;
    std::optional<DescriptorImageShape> imageShape;
    ElementFlags samplerDepthCompare;
    // Guest image elements the shader stores to (or updates atomically); the others are only read.
    ElementFlags imageWritten;
    ElementFlags imageDepthCompare;
    ElementFlags imageAtomic;
    ElementFlags imageAtomic64;
    ElementFlags imageUintStorage;
    std::vector<DescriptorImageShape> imageShapes;
    // Guest buffer elements the shader updates atomically (one entry per element of a GuestBuffers
    // binding, empty otherwise). An atomic on a host-imported range is a serialized PCIe round trip
    // (~0.4-0.5 us each on NVIDIA), so a driver may keep these elements in device-local memory.
    ElementFlags bufferAtomic;
    // Guest buffer elements the shader may store to through this V# (any store or atomic in the
    // program, whatever its offset), one entry per element of a GuestBuffers binding, empty
    // otherwise. A false entry is proved: every access of that element is a load. A driver may then
    // skip the write-back and the pending-write note for the element; an element beyond the vector
    // (a producer that does not fill it) must be treated as written.
    ElementFlags bufferWritten;
    ElementFlags samplerUnnormalized;
    ElementFlags samplerScaledUnnormalized;
    ElementFlags samplerIntegerBorder;
    ElementFlags samplerCoordinatesIgnored;
    ElementFlags samplerAnisotropyScaled;
    ElementFlags imageUnnormalized;
    ElementFlags imageUnnormalizedBaseLevel;
    ElementFlags imageUnnormalizedScaled;
    std::vector<std::uint64_t> imageSamplers;
    ElementFlags bufferRead;
    std::vector<std::uint32_t> bufferExtent;
    std::vector<std::uint32_t> bufferReadBound;
    std::vector<std::uint32_t> bufferReadExtent;
    std::vector<ImageOverwrite> imageOverwrites;
    std::vector<std::uint32_t> imageMips;
};

struct ImageTableEntryPoison {
    std::array<std::uint32_t, 8> words{};
    std::uint32_t dwordCount = 0;
    std::uint32_t resource = 0;
    std::uint32_t reason = 0;
};

struct VertexAttribute {
    std::uint32_t location;
    std::uint32_t components;
    ShaderVertexBufferResource resource;
    std::uint32_t fetchIndex;
    std::uint32_t formatComponents = 0;
};

struct BarycentricEmulationLayout {
    static constexpr std::uint32_t NoLocation = 0xffffffffu;
    std::uint32_t smoothLocation = NoLocation;
    std::uint32_t linearLocation = NoLocation;
    std::uint32_t positionsLocation = NoLocation;
    std::uint32_t reciprocalWLocation = NoLocation;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> perVertexLocations;
};

[[nodiscard]] BarycentricEmulationLayout LayoutBarycentricEmulation(std::span<const FragmentParameter> parameters, const BarycentricEmulation& emulation, bool meshPositions = false);

struct EmulatedPerVertexParameter {
    std::uint32_t sourceLocation;
    std::uint32_t location;
};

struct EmulatedInterface {
    std::vector<std::uint32_t> passed;
    std::vector<bool> passedFlat;
    std::vector<EmulatedPerVertexParameter> perVertex;
    BarycentricEmulationLayout layout;
    std::uint32_t barycentrics = 0;
    std::uint32_t sources = 0;
};

[[nodiscard]] EmulatedInterface DescribeEmulatedInterface(std::span<const FragmentParameter> parameters, const BarycentricEmulation& emulation, bool meshPositions = false);

// A 128-bit hash of a module's words (SharedSpirv::ContentHash), zero for an empty module. The
// mixing is pure integer arithmetic over the words in order, so the value is the same on every run,
// platform and compiler: a pipeline journal names modules by it across runs.
struct SpirvContentHash {
    std::uint64_t low = 0;
    std::uint64_t high = 0;
    bool operator==(const SpirvContentHash&) const = default;
};

inline std::uint64_t HashSpirvWords(std::span<const std::uint32_t> words, std::uint64_t seed) {
    constexpr std::uint64_t multiplier = 0x9e3779b97f4a7c15ull;
    std::uint64_t hash = seed ^ (static_cast<std::uint64_t>(words.size()) * multiplier);
    const auto mix = [&](std::uint64_t chunk) {
        chunk *= 0xff51afd7ed558ccdull;
        chunk ^= chunk >> 32u;
        hash = (hash ^ chunk) * multiplier;
        hash = (hash << 27u) | (hash >> 37u);
    };
    std::size_t index = 0;
    for (; index + 2 <= words.size(); index += 2) mix(words[index] | (static_cast<std::uint64_t>(words[index + 1]) << 32u));
    if (index < words.size()) mix(words[index] ^ 0x8000000000000000ull);
    hash ^= hash >> 33u;
    hash *= 0xff51afd7ed558ccdull;
    hash ^= hash >> 33u;
    hash *= 0xc4ceb9fe1a85ec53ull;
    hash ^= hash >> 33u;
    return hash;
}

inline SpirvContentHash HashSpirvContent(std::span<const std::uint32_t> words) {
    constexpr std::uint64_t multiplier = 0x9e3779b97f4a7c15ull;
    const std::uint64_t lengthMix = static_cast<std::uint64_t>(words.size()) * multiplier;
    std::uint64_t low = 0x5eed5a1d00000001ull ^ lengthMix;
    std::uint64_t high = 0x5eed5a1d00000002ull ^ lengthMix;
    const auto mix = [&](std::uint64_t chunk) {
        chunk *= 0xff51afd7ed558ccdull;
        chunk ^= chunk >> 32u;
        low = (low ^ chunk) * multiplier;
        low = (low << 27u) | (low >> 37u);
        high = (high ^ chunk) * multiplier;
        high = (high << 27u) | (high >> 37u);
    };
    std::size_t index = 0;
    for (; index + 2 <= words.size(); index += 2) mix(words[index] | (static_cast<std::uint64_t>(words[index + 1]) << 32u));
    if (index < words.size()) mix(words[index] ^ 0x8000000000000000ull);
    const auto finish = [](std::uint64_t hash) {
        hash ^= hash >> 33u;
        hash *= 0xff51afd7ed558ccdull;
        hash ^= hash >> 33u;
        hash *= 0xc4ceb9fe1a85ec53ull;
        hash ^= hash >> 33u;
        return hash;
    };
    return {finish(low), finish(high)};
}

// Compiled SPIR-V shared between a cached variant and every result materialized from it: results
// are copied per dispatch and draw, so the words are reference counted and only duplicated when a
// holder writes to them (tests and tools patch modules in place). Reads look like a vector.
// The non-const data(), operator[], begin() and end() count as writes: on a shared holder (every
// cached result) they clone the module, so a consumer that only reads takes the result by const
// reference, or the per-dispatch copy this class removes comes back without a compiler hint.
// ContentHash is computed once per shared holder, on first use, and dropped by a write.
class SharedSpirv {
    struct Holder;

public:
    struct Buffer {
        std::unique_ptr<std::uint32_t[]> words;
        std::size_t count = 0;
        [[nodiscard]] std::span<const std::uint32_t> Span() const { return {words.get(), count}; }
    };

    using Materialize = std::shared_ptr<const Buffer> (*)(std::span<const std::byte>, std::size_t, SpirvContentHash, std::array<std::uint32_t, 2>, bool);
    using Touch = void (*)(const std::shared_ptr<const Buffer>&);

    class Lease {
    public:
        using iterator = std::span<const std::uint32_t>::iterator;

        Lease() = default;
        Lease(std::span<const std::uint32_t> words, std::shared_ptr<const void> owner = nullptr) : words(words), owner(std::move(owner)) {}
        [[nodiscard]] const std::uint32_t* data() const { return words.data(); }
        [[nodiscard]] std::size_t size() const { return words.size(); }
        [[nodiscard]] std::size_t size_bytes() const { return words.size_bytes(); }
        [[nodiscard]] bool empty() const { return words.empty(); }
        [[nodiscard]] const std::uint32_t& front() const { return words.front(); }
        [[nodiscard]] const std::uint32_t& back() const { return words.back(); }
        [[nodiscard]] const std::uint32_t& operator[](std::size_t index) const { return words[index]; }
        [[nodiscard]] iterator begin() const { return words.begin(); }
        [[nodiscard]] iterator end() const { return words.end(); }
        [[nodiscard]] operator std::span<const std::uint32_t>() const { return words; }
        friend bool operator==(const Lease& left, const Lease& right) { return std::ranges::equal(left.words, right.words); }

    private:
        std::span<const std::uint32_t> words;
        std::shared_ptr<const void> owner;
    };

    SharedSpirv() = default;
    SharedSpirv(std::vector<std::uint32_t> words) : holder(std::make_shared<Holder>(std::move(words), nullptr, std::span<const std::uint32_t>{})) {}
    SharedSpirv(std::shared_ptr<const void> owner, std::span<const std::uint32_t> view) : holder(std::make_shared<Holder>(std::vector<std::uint32_t>{}, std::move(owner), view)) {}
    SharedSpirv(std::shared_ptr<const void> owner, std::span<const std::byte> bytes, std::size_t wordCount, SpirvContentHash hash, std::array<std::uint32_t, 2> header, bool mapped, Materialize materialize, Touch touch = nullptr) : holder(std::make_shared<Holder>(std::move(owner), bytes, wordCount, hash, header, mapped, std::move(materialize), touch)) {}
    SharedSpirv& operator=(std::vector<std::uint32_t> other) {
        holder = std::make_shared<Holder>(std::move(other), nullptr, std::span<const std::uint32_t>{});
        return *this;
    }

    [[nodiscard]] Lease Words() const { return holder ? holder->Words(holder) : Lease{}; }
    [[nodiscard]] bool Mapped() const { return holder != nullptr && holder->mapped; }
    [[nodiscard]] bool Compressed() const { return holder != nullptr && holder->compressed; }
    [[nodiscard]] bool Materialized() const { return holder != nullptr && holder->Materialized(); }
    [[nodiscard]] std::span<const std::byte> MappedBytes() const { return holder ? holder->MappedBytes() : std::span<const std::byte>{}; }
    [[nodiscard]] SpirvContentHash ContentHash() const {
        if (holder == nullptr) return {};
        if (holder->hashed.load(std::memory_order_acquire)) return {holder->hashLow.load(std::memory_order_relaxed), holder->hashHigh.load(std::memory_order_relaxed)};
        const auto words = holder->Words(holder);
        if (words.empty()) return {};
        const auto hash = HashSpirvContent(words);
        holder->hashLow.store(hash.low, std::memory_order_relaxed);
        holder->hashHigh.store(hash.high, std::memory_order_relaxed);
        holder->hashed.store(true, std::memory_order_release);
        return hash;
    }
    [[nodiscard]] std::vector<std::uint32_t> Copy() const {
        const auto words = Words();
        return {words.begin(), words.end()};
    }
    [[nodiscard]] std::size_t size() const { return holder ? holder->Size() : 0u; }
    [[nodiscard]] bool empty() const { return size() == 0u; }
    [[nodiscard]] std::uint32_t Magic() const { return holder ? holder->HeaderWord(0u) : 0u; }
    [[nodiscard]] std::uint32_t Version() const { return holder ? holder->HeaderWord(1u) : 0u; }
    [[nodiscard]] std::uint32_t* data() { return Mutable().data(); }
    [[nodiscard]] std::uint32_t& operator[](std::size_t index) { return Mutable()[index]; }
    [[nodiscard]] std::vector<std::uint32_t>::iterator begin() { return Mutable().begin(); }
    [[nodiscard]] std::vector<std::uint32_t>::iterator end() { return Mutable().end(); }
    void resize(std::size_t count) { Mutable().resize(count); }
    std::vector<std::uint32_t>::iterator insert(std::vector<std::uint32_t>::const_iterator where, std::initializer_list<std::uint32_t> values) { return Mutable().insert(where, values); }
    friend bool operator==(const SharedSpirv& left, const SharedSpirv& right) {
        if (left.holder == right.holder) return true;
        if (left.size() != right.size()) return false;
        const auto leftWords = left.Words();
        const auto rightWords = right.Words();
        return std::ranges::equal(leftWords, rightWords);
    }
    friend bool operator==(const SharedSpirv& left, const Lease& right) { return left.Words() == right; }
    friend bool operator==(const Lease& left, const SharedSpirv& right) { return left == right.Words(); }

    class Weak {
    public:
        [[nodiscard]] SharedSpirv Lock() const {
            SharedSpirv spirv;
            spirv.holder = holder.lock();
            return spirv;
        }
        [[nodiscard]] bool Expired() const { return holder.expired(); }

    private:
        friend class SharedSpirv;
        std::weak_ptr<Holder> holder;
    };
    [[nodiscard]] Weak Weaken() const {
        Weak weak;
        weak.holder = holder;
        return weak;
    }

private:
    struct Holder {
        Holder(std::vector<std::uint32_t> words, std::shared_ptr<const void> owner, std::span<const std::uint32_t> view) : words(std::move(words)), owner(std::move(owner)), view(view), mapped(this->owner != nullptr) {}
        Holder(std::shared_ptr<const void> owner, std::span<const std::byte> bytes, std::size_t wordCount, SpirvContentHash hash, std::array<std::uint32_t, 2> header, bool mapped, Materialize materialize, Touch touch) : owner(std::move(owner)), mapped(mapped), compressed(true), compressedBytes(bytes), wordCount(wordCount), header(header), materialize(std::move(materialize)), touch(touch) {
            hashLow.store(hash.low, std::memory_order_relaxed);
            hashHigh.store(hash.high, std::memory_order_relaxed);
            hashed.store(true, std::memory_order_release);
        }
        [[nodiscard]] Lease Words(const std::shared_ptr<Holder>& self) const {
            if (!compressed) return owner ? Lease(view, self) : Lease(words, self);
            std::lock_guard lock(mutex);
            auto current = materialized.lock();
            if (current == nullptr) {
                current = materialize(compressedBytes, wordCount, {hashLow.load(std::memory_order_relaxed), hashHigh.load(std::memory_order_relaxed)}, header, !verified);
                verified = true;
                materialized = current;
            } else if (touch != nullptr) {
                touch(current);
            }
            const auto span = current->Span();
            return Lease(span, std::move(current));
        }
        [[nodiscard]] bool Materialized() const {
            if (!compressed) return false;
            std::lock_guard lock(mutex);
            return !materialized.expired();
        }
        [[nodiscard]] std::size_t Size() const { return compressed ? wordCount : owner ? view.size() : words.size(); }
        [[nodiscard]] std::uint32_t HeaderWord(std::size_t index) const {
            if (index >= Size()) return 0u;
            if (compressed) return header[index];
            return owner ? view[index] : words[index];
        }
        [[nodiscard]] std::span<const std::byte> MappedBytes() const {
            if (!mapped) return {};
            return compressed ? compressedBytes : std::as_bytes(view);
        }
        std::vector<std::uint32_t> words;
        std::shared_ptr<const void> owner;
        std::span<const std::uint32_t> view;
        bool mapped = false;
        bool compressed = false;
        std::span<const std::byte> compressedBytes;
        std::size_t wordCount = 0;
        std::array<std::uint32_t, 2> header{0u, 0u};
        Materialize materialize;
        Touch touch = nullptr;
        mutable std::mutex mutex;
        mutable std::weak_ptr<const Buffer> materialized;
        mutable bool verified = false;
        mutable std::atomic<std::uint64_t> hashLow{0};
        mutable std::atomic<std::uint64_t> hashHigh{0};
        mutable std::atomic<bool> hashed{false};
    };

    std::vector<std::uint32_t>& Mutable() {
        if (holder == nullptr || holder.use_count() != 1 || holder->owner != nullptr || holder->compressed) {
            holder = std::make_shared<Holder>(Copy(), nullptr, std::span<const std::uint32_t>{});
        } else {
            holder->hashed.store(false, std::memory_order_relaxed);
        }
        return holder->words;
    }

    std::shared_ptr<Holder> holder;
};

[[nodiscard]] SharedSpirv InternSpirv(std::vector<std::uint32_t> words);

struct VertexInput {
    std::uint32_t location;
    std::uint32_t components;
    std::uint32_t fetchIndex;
    std::uint32_t outputMask = 0;

    bool operator==(const VertexInput& other) const = default;
};

struct VertexInputPatch {
    std::uint32_t location;
    std::uint32_t word;
    std::array<std::uint32_t, 3> values;

    bool operator==(const VertexInputPatch& other) const = default;
};

struct CompiledShaderArtifact {
    std::vector<VertexInputPatch> vertexInputPatches;
    SharedSpirv spirv;
    std::uint32_t memoryOffsetDword = 0;
    std::uint32_t shaderDataDwords = 0;
    std::uint32_t imageMetadataDword = 0;
    std::uint32_t runtimeImageCount = 0;
    std::vector<std::uint32_t> runtimeImageResources;
    bool registrationModule = false;
    bool observesVertexIndex = false;
    std::uint32_t bdaAbiVersion = 0;
    std::uint32_t windowLaneGuards = 0;
    std::uint32_t descriptorFaults = 0;
    std::uint32_t runtimeAbiVersion = RuntimeAbi::Version;
    std::vector<VertexInput> vertexInputs;
    std::int32_t vertexOffsetSgpr = -1;
    std::int32_t instanceOffsetSgpr = -1;
    bool vertexOffsetShared = false;
    bool instanceOffsetShared = false;
    bool vertexOffsetConflict = false;
    bool instanceOffsetConflict = false;
    std::uint32_t hostSubgroupSize = 0;
    bool fullSubgroups = false;
    bool windowSelects = false;
    std::uint32_t groupMultiplier = 1;
    bool functionLdsBuffer = false;
    bool meshWindowBuffer = false;
    bool orderedAppend = false;
    bool dispatchThreadLimit = false;
    std::uint32_t splitStateLanes = 0;
    std::uint32_t scratchPoolSlotDwords = 0;
    std::uint32_t geometryItemDwords = 0;
    std::vector<std::uint32_t> parameterExports;
    std::vector<FragmentParameter> fragmentParameters;
    BarycentricEmulation barycentricEmulation;
    std::optional<MeshBarycentricLayout> meshBarycentrics;
    std::uint32_t meshLayerLocation = 0xffffffffu;
    std::vector<std::uint32_t> stencilReferences;
    bool stencilReplaySafe = false;
    bool stencilAttachmentExport = false;
    bool bdaWrites = false;
    bool layerReplaySafe = false;
    std::uint32_t stencilReferenceDword = 0xffffffffu;
    bool bindlessHeap = false;
    std::uint64_t variantId = 0;
    std::vector<std::uint32_t> liftedOffsetValues;
};

struct ImageTableRecordLayout {
    std::uint64_t start = 0;
    std::uint32_t stride = 0;
    std::uint32_t bytes = 0;

    bool operator==(const ImageTableRecordLayout& other) const = default;

    [[nodiscard]] std::pair<std::uint64_t, std::uint64_t> KeysOverlapping(std::uint64_t address, std::uint64_t length, std::uint64_t keys) const {
        constexpr auto top = std::numeric_limits<std::uint64_t>::max();
        if (length == 0u || bytes == 0u || stride == 0u || keys == 0u) return {0u, 0u};
        const auto last = address + std::min<std::uint64_t>(length - 1u, top - address);
        if (last < start) return {0u, 0u};
        const auto firstLast = start + std::min<std::uint64_t>(bytes - 1u, top - start);
        const auto lastKey = (last - start) / stride;
        const auto past = lastKey >= keys ? keys : lastKey + 1u;
        const auto missed = address <= firstLast ? 0u : (address - firstLast - 1u) / stride + 1u;
        return {std::min(missed, past), past};
    }
};

struct ShaderInvocation {
    std::vector<PipelineSpecializationConstant> specialization;
    std::uint64_t specializationId = 0;
    SharedList<DescriptorBinding> bindings;
    std::vector<std::byte> pushConstants;
    bool readsDepthRemapPush = false;
    std::vector<VertexAttribute> vertexAttributes;
    std::uint64_t userDataRegisterReads = 0;
    std::uint32_t poisonedSrtReads = 0;
    std::vector<ImageTableEntryPoison> imageTablePoison;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> imageTableRanges;
    std::vector<std::vector<std::pair<std::uint64_t, std::uint64_t>>> imageTableReadRanges;
    std::vector<ImageTableRecordLayout> imageTableRecords;
    std::uint64_t imageTableShader = 0;
    std::uint32_t imageTableFaults = 0;
    std::vector<BindlessImageAbi::TableRegistration> bindlessTables;
};

struct SpecializationTraceImage {
    std::uint32_t image = 0;
    std::uint32_t modes = 0;
    std::string modeName;
    std::uint32_t sites = 0;
    std::uint32_t bodies = 0;
    std::size_t switchWords = 0;
};

struct SpecializationTraceDescriptor {
    bool image = false;
    std::uint32_t slot = 0;
    bool null = false;
    std::uint32_t dwordCount = 0;
    std::array<std::uint32_t, 8> dwords{};
};

struct SpecializationTrace {
    std::vector<PipelineSpecializationConstant> constants;
    std::size_t unfoldedWords = 0;
    std::vector<SpecializationTraceImage> images;
    std::vector<SpecializationTraceDescriptor> descriptors;
};

// What a Vulkan pipeline built from a result depends on besides the fixed-function state and the
// descriptor set layouts: the module words, the specialization constants handed to the driver, the
// subgroup width the module was laid out for, the workgroup memory slice and the bindings' shape.
// Two results with equal identities build equal pipelines, in this run or another: unlike the
// process-lifetime variant ids, the identity is the same on every run, so the pipeline stores key on
// it and a pipeline journal can name a stage across runs. Empty for a result without a module.
struct PipelineIdentity {
    std::uint64_t low = 0;
    std::uint64_t high = 0;
    [[nodiscard]] bool Empty() const { return low == 0 && high == 0; }
    bool operator==(const PipelineIdentity&) const = default;
    auto operator<=>(const PipelineIdentity&) const = default;
};

struct ResultKeyMemo {
    mutable AtomicSharedPtr<const std::vector<std::uint32_t>> words;
    mutable std::atomic<const std::vector<std::uint32_t>*> raw{nullptr};
    ResultKeyMemo() = default;
    ResultKeyMemo(const ResultKeyMemo&) {}
    ResultKeyMemo& operator=(const ResultKeyMemo&) {
        words.store(nullptr, std::memory_order_relaxed);
        raw.store(nullptr, std::memory_order_relaxed);
        return *this;
    }
};

struct RecompileResult : CompiledShaderArtifact, ShaderInvocation {
    ResultKeyMemo drawKeyMemo;
    bool cacheHit = false;
    std::uint32_t workgroupMemoryDwords = 0;
    std::vector<std::uint32_t> shaderDataUserWords;
    std::shared_ptr<const SpecializationTrace> specializationTrace;
    [[nodiscard]] std::uint64_t PipelineVariantId() const { return specializationId != 0 ? specializationId : variantId; }
    [[nodiscard]] PipelineIdentity Identity() const {
        const auto hash = spirv.ContentHash();
        if (hash == SpirvContentHash{}) return {};
        PipelineIdentity identity{hash.low, hash.high};
        const auto mix = [&](std::uint64_t value) {
            identity.low = (identity.low ^ value) * 0x9e3779b97f4a7c15ull;
            identity.low ^= identity.low >> 29u;
            identity.high = (identity.high ^ (value + 0x7f4a7c159e3779b9ull)) * 0xc2b2ae3d27d4eb4full;
            identity.high ^= identity.high >> 31u;
        };
        mix(specialization.size());
        for (const auto& constant : specialization) mix(constant.id | (static_cast<std::uint64_t>(constant.value) << 32u));
        mix(hostSubgroupSize | (fullSubgroups ? 0x10000u : 0u) | (functionLdsBuffer ? 0x20000u : 0u) | (meshWindowBuffer ? 0x40000u : 0u) | (splitStateLanes != 0u ? 0x80000u : 0u) | (static_cast<std::uint64_t>(workgroupMemoryDwords) << 32u));
        mix(bindings.size());
        for (const auto& binding : bindings) mix(binding.descriptorSet | (static_cast<std::uint64_t>(binding.binding) << 16u) | (static_cast<std::uint64_t>(binding.kind) << 40u) | (static_cast<std::uint64_t>(binding.count) << 48u));
        if (identity.Empty()) identity.low = 1;
        return identity;
    }
};

[[nodiscard]] std::uint64_t MetadataBytes(const RecompileResult& result);

[[nodiscard]] std::optional<MeshBarycentricLayout> MeshBarycentricLayoutOf(const RecompileResult& fragment);

struct MeshOutputUse {
    std::uint32_t flatParameters = 0;
    std::uint32_t perVertexParameters = 0;
    std::uint32_t clipVaryings = 0;
    std::uint32_t clipDistances = 0;
    std::uint32_t cullDistances = 0;
    bool layer = false;
    bool layerLocation = false;
    bool pointSize = false;
    bool viewportIndex = false;
};

struct MeshOutputBudget {
    std::uint32_t vertexLocations = 0;
    std::uint32_t primitiveLocations = 0;
    std::uint64_t components = 0;
    std::uint64_t bytes = 0;
};

[[nodiscard]] MeshOutputBudget MeshBarycentricOutputBudget(const MeshConfiguration& mesh, const MeshTargetLimits& limits, const MeshOutputUse& use);

[[nodiscard]] RecompileResult Recompile(const RecompileRequest& request);
[[nodiscard]] std::string SpecializationConstantName(std::uint32_t id);
[[nodiscard]] std::vector<std::uint64_t> SpecializedModuleKey(const CompiledShaderArtifact& artifact, std::span<const std::uint32_t> classes, std::span<const PipelineSpecializationConstant> constants);

struct ResourceCapture;
[[nodiscard]] std::shared_ptr<const RecompileResult> Recompile(const RecompileRequest& request, const ResourceCapture& capture, bool* memoHit = nullptr);
void SetResultMemoBudget(std::uint64_t bytes);
[[nodiscard]] std::uint64_t ResultMemoBytes();
[[nodiscard]] std::uint64_t ResultMemoTableBytes();
[[nodiscard]] std::uint64_t ResultMemoBudget();
void SetResultMemoGrowth(bool enabled);
void SetResultMemoGrowthCap(std::uint64_t bytes);
void SetResultMemoTrimHook(std::function<void()> hook);
struct ResourcePlanCounters {
    std::uint64_t heldBytes = 0;
    std::uint64_t heldPlans = 0;
    std::uint64_t evictions = 0;
    std::uint64_t reloads = 0;
};
void SetResourcePlanBudget(std::uint64_t bytes);
[[nodiscard]] ResourcePlanCounters ResourcePlanTotals();
struct ResourcePlanInterval {
    std::uint64_t reloads = 0;
    std::uint64_t evictions = 0;
};
[[nodiscard]] ResourcePlanInterval TakeResourcePlanInterval();
struct SpecializedWordsCounters {
    std::uint64_t rebuilt = 0;
    std::uint64_t reloaded = 0;
    std::uint64_t reloadedBytes = 0;
    std::uint64_t reloadedPending = 0;
    std::uint64_t diskMisses = 0;
    std::uint64_t mismatches = 0;
};
[[nodiscard]] SpecializedWordsCounters SpecializedWordsTotals();
void SetResourcePlanReportHook(std::function<void()> hook);

// Debug aid (see DebugProbe in Translation/TranslationContext.hpp): the APS5_PROBE register probe is
// only applied while a driver has it active, so it can be limited to one dispatch; the recompile
// cache keys on it.
void SetDebugProbeActive(bool active);
[[nodiscard]] bool DebugProbeActive();
[[nodiscard]] bool RayTracingStrict();
[[nodiscard]] bool RayTracingMiss();
[[nodiscard]] bool ExactF32Arithmetic();
struct NanSpeculationConfig {
    bool enabled = false;
    std::uint32_t stageMask = 0x7u;
    std::uint32_t minimumVectorInstructions = 8u;
    std::uint32_t maximumVectorInstructions = 256u;
    std::array<std::uint32_t, 9> stageMinimum{32u, 8u, 8u, 32u, 32u, 32u, 32u, 32u, 32u};
    std::uint32_t minimumFastOps = 32u;
    std::uint32_t minimumDensityPercent = 0u;
};
[[nodiscard]] const NanSpeculationConfig& NanSpeculation();
[[nodiscard]] bool NanSpeculationSuppressed(std::uint64_t address);
bool SuppressNanSpeculation(std::uint64_t address);
void RestoreNanSpeculation(std::uint64_t address);
void MarkNanSpeculationApplied(std::uint64_t address);
[[nodiscard]] bool NanSpeculationApplied(std::uint64_t address);
[[nodiscard]] std::uint32_t NanSpeculationFallbacks();
constexpr std::uint32_t NanSpeculationStageCount = 8u;
struct NanSpeculationStageStats {
    std::uint32_t programs = 0;
    std::uint32_t speculated = 0;
    std::uint32_t declined = 0;
    std::uint32_t fellBack = 0;
};
void NoteNanSpeculationProgram(std::uint32_t stage, bool speculated, bool declined);
void NoteNanSpeculationFallback(std::uint32_t stage);
void InjectNanSpeculationFailures(std::uint32_t count, bool includingExact);
void InjectSpecializedModuleFault();

class NanSpeculationRetryScope {
public:
    NanSpeculationRetryScope(std::uint64_t address, std::uint32_t stage) : address(address), stage(stage) {}
    NanSpeculationRetryScope(const NanSpeculationRetryScope&) = delete;
    NanSpeculationRetryScope& operator=(const NanSpeculationRetryScope&) = delete;
    void Retried() { retried = true; }
    void Succeeded() {
        if (retried) NoteNanSpeculationFallback(stage);
        retried = false;
    }
    void Abandoned() {
        if (retried) RestoreNanSpeculation(address);
        retried = false;
    }

private:
    std::uint64_t address = 0;
    std::uint32_t stage = 0;
    bool retried = false;
};
[[nodiscard]] NanSpeculationStageStats NanSpeculationStats(std::uint32_t stage);

class NanSpeculationRetry : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct RectListShaders {
    RecompileResult control;
    RecompileResult evaluation;
    RecompileResult lastVertexControl;
};

[[nodiscard]] RectListShaders BuildRectListShaders(const RecompileResult& vertex, const RecompileResult& fragment, const SpirvTarget& target);

struct GeometryStageLimits {
    std::uint32_t maxGeometryInputComponents;
    std::uint32_t maxGeometryOutputComponents;
    std::uint32_t maxGeometryOutputVertices;
    std::uint32_t maxGeometryTotalOutputComponents;
    std::uint32_t maxFragmentInputComponents;
};

[[nodiscard]] RecompileResult BuildBarycentricGeometryShader(const RecompileResult& vertex, const RecompileResult& fragment, const SpirvTarget& target, const std::optional<GeometryStageLimits>& limits);
[[nodiscard]] std::optional<RecompileResult> TryBuildBarycentricGeometryShader(const RecompileResult& vertex, const RecompileResult& fragment, const SpirvTarget& target, const std::optional<GeometryStageLimits>& limits);
[[nodiscard]] bool StereoGeometryRoute(const RecompileResult& vertex, const SpirvTarget& target, const std::optional<GeometryStageLimits>& limits);
[[nodiscard]] RecompileResult BuildStereoGeometryShader(const RecompileResult& vertex, std::uint32_t viewportOffset, const SpirvTarget& target, const std::optional<GeometryStageLimits>& limits);
[[nodiscard]] std::shared_ptr<const RecompileResult> SharedStereoGeometryShader(const RecompileResult& vertex, std::uint32_t viewportOffset, const SpirvTarget& target, const std::optional<GeometryStageLimits>& limits);
[[nodiscard]] std::size_t SharedStereoGeometryShaderCount();
[[nodiscard]] RecompileResult BuildTessellationCaptureGeometryShader(const MeshConfiguration& geometry, const SpirvTarget& target, const std::optional<GeometryStageLimits>& limits);

struct BarycentricTessellationShaders {
    RecompileResult control;
    RecompileResult evaluation;
};

[[nodiscard]] BarycentricTessellationShaders BuildBarycentricTessellationShaders(const RecompileResult& vertex, const RecompileResult& fragment, const SpirvTarget& target, std::uint32_t maxFragmentInputComponents, std::uint32_t provokingVertex);

}

#endif
