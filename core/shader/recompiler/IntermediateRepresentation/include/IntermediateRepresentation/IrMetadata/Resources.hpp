#ifndef CORE_SHADER_RECOMPILIER_INTERMEDIATEREPRESENTATION_INCLUDE_INTERMEDIATEREPRESENTATION_IRMETADATA_RESOURCES_HPP
#define CORE_SHADER_RECOMPILIER_INTERMEDIATEREPRESENTATION_INCLUDE_INTERMEDIATEREPRESENTATION_IRMETADATA_RESOURCES_HPP

#include "IntermediateRepresentation/IrMetadata/BufferFormat.hpp"
#include "ImageOverwrite.hpp"
#include "IntermediateRepresentation/IrMetadata/ShaderStage.hpp"
#include "IntermediateRepresentation/IrOpcode.hpp"
#include "RdnaDecoder/RdnaInstruction.hpp"
#include <cstdint>
#include <limits>
#include <vector>

namespace ShaderRecompiler {

struct BufferReadZeroMask {
    std::uint32_t slot = 0;
    std::uint32_t mask = 0;

    bool operator==(const BufferReadZeroMask& other) const = default;
};

struct BufferResource {
    static constexpr std::uint32_t NoImageAlias = std::numeric_limits<std::uint32_t>::max();

    std::uint32_t source = 0;
    std::uint32_t firstUsePc = 0;
    std::uint32_t maxByteExtent = 0;
    std::uint32_t imageAlias = NoImageAlias;
    bool read = false;
    bool written = false;
    bool atomic = false;
    bool lds = false;
    bool formatted = false;
    bool descriptorFormatted = false;
    std::uint32_t formattedReadMask = 0;
    bool scalar = false;
    std::uint8_t typedAlignment = 1;
    bool dynamicAccess = false;
    std::uint32_t staticReadExtent = 0;
    bool baseFormattedReads = false;
    bool returnsData = false;
    std::vector<BufferReadZeroMask> baseReadZeroMasks;

    bool operator==(const BufferResource& other) const = default;
};

enum class ImageMipMode { None, DynamicStorage };

namespace EmulatedCompare {
inline constexpr std::uint32_t ConvertedSampleUnsupported = 1u << 27u;
inline constexpr std::uint32_t ConvertedSampleRequiresSingleLevel = 1u << 28u;
inline constexpr std::uint32_t NativeOffsetUnsupported = 1u << 29u;
inline constexpr std::uint32_t Unsupported = 1u << 31u;
inline constexpr std::uint32_t RequiresSingleLevel = 1u << 30u;
inline constexpr std::uint32_t Enabled = 1u << 0u;
inline constexpr std::uint32_t FunctionShift = 1u;
inline constexpr std::uint32_t Linear = 1u << 4u;
inline constexpr std::uint32_t ClampXShift = 5u;
inline constexpr std::uint32_t ClampYShift = 7u;
inline constexpr std::uint32_t ReferenceShift = 9u;
inline constexpr std::uint32_t SingleLevel = 1u << 11u;
inline constexpr std::uint32_t BorderWhite = 1u << 12u;
inline constexpr std::uint32_t AddressWrap = 0u;
inline constexpr std::uint32_t AddressEdge = 1u;
inline constexpr std::uint32_t AddressBorder = 2u;
inline constexpr std::uint32_t ReferenceFloat = 0u;
inline constexpr std::uint32_t ReferenceUnorm = 1u;
inline constexpr std::uint32_t ReferenceSnorm = 2u;
inline constexpr std::uint32_t ReferenceZero = 3u;
[[nodiscard]] inline std::uint32_t Function(std::uint32_t state) { return (state >> FunctionShift) & 0x7u; }
[[nodiscard]] inline std::uint32_t AddressX(std::uint32_t state) { return (state >> ClampXShift) & 0x3u; }
[[nodiscard]] inline std::uint32_t AddressY(std::uint32_t state) { return (state >> ClampYShift) & 0x3u; }
[[nodiscard]] inline std::uint32_t Reference(std::uint32_t state) { return (state >> ReferenceShift) & 0x3u; }
}

namespace VolumeFilter {

inline constexpr std::uint32_t NearestSlice = 1u << 0u;
inline constexpr std::uint32_t BlendSlices = 1u << 1u;
inline constexpr std::uint32_t Truncate = 1u << 2u;
inline constexpr std::uint32_t Periodic = 1u << 3u;
inline constexpr std::uint32_t ReduceMin = 1u << 4u;
inline constexpr std::uint32_t ReduceMax = 1u << 5u;
inline constexpr std::uint32_t HoldsBaseLevel = 1u << 6u;
inline constexpr std::uint32_t LevelZeroReadsBaseLevel = 1u << 7u;

}

namespace VolumeGather {
inline constexpr std::uint32_t ClampXShift = 0u;
inline constexpr std::uint32_t ClampYShift = 3u;
inline constexpr std::uint32_t ClampZShift = 6u;
inline constexpr std::uint32_t BorderShift = 9u;
inline constexpr std::uint32_t BorderTransparentBlack = 0u;
inline constexpr std::uint32_t BorderOpaqueBlack = 1u;
inline constexpr std::uint32_t BorderOpaqueWhite = 2u;
inline constexpr std::uint32_t FunctionShift = 11u;
inline constexpr std::uint32_t LinearXyShift = 14u;
inline constexpr std::uint32_t LinearZShift = 15u;
inline constexpr std::uint32_t UnormShift = 16u;
inline constexpr std::uint32_t Compared = 1u << 17u;
}

inline constexpr std::uint32_t NoTable = std::numeric_limits<std::uint32_t>::max();

enum class TableOperation : std::uint8_t { Supported, Unsupported };

struct ImageResource {
    std::uint32_t source = 0;
    std::uint32_t firstUsePc = 0;
    ImageResourceClass resourceClass = ImageResourceClass::None;
    IrTextureNumericClass numericClass = IrTextureNumericClass::Unsupported;
    RdnaImageDimension dimension = RdnaImageDimension::Unknown;
    ImageMipMode mipMode = ImageMipMode::None;
    std::uint32_t mipCount = 1;
    IrBufferFormat conversionFormat = IrBufferFormat::Invalid;
    std::uint32_t shaderSwizzle = ShaderImageIdentitySwizzle;
    bool read = false;
    bool written = false;
    bool atomic = false;
    bool atomic64 = false;
    bool narrowAtomicCompatible = false;
    bool depthCompare = false;
    bool cube = false;
    bool r128 = false;
    bool srgbDecode = false;
    bool srgbDecodeCompatible = true;
    std::uint32_t srgbDecodeFormats = 0u;
    bool depthBits = false;
    bool depthUnorm16 = false;
    bool packed = false;
    bool fmaskCompatible = true;
    bool depthBitsCompatible = true;
    bool constantSwizzle = false;
    bool constantSwizzleCompatible = true;
    bool cubeFaceCompatible = true;
    bool shortCubeCompatible = true;
    bool cubeViewCompatible = true;
    bool flatVolumeCompatible = true;
    bool singleMipPlaneBiasCompatible = false;
    bool volumeArraySampleCompatible = false;
    bool adjustedSample = false;
    bool flatLineCompatible = true;
    bool flatVolumeLineCompatible = true;
    bool dimensionQueryOnly = false;
    bool sampledOnly = true;
    bool foldTexelOffsetsOnly = false;
    bool cubeTexelOffsetsOnly = false;
    bool convertedSamples = false;
    bool remappedDepth1D = false;
    bool gathered = false;
    bool layerRowsCompatible = true;
    bool layerRows = false;
    std::uint32_t maxArrayLayers = 0u;
    bool optionalDescriptor = false;
    bool volumeGather = false;
    std::uint32_t byElements = 0;
    std::uint32_t byComponents = 0;
    std::uint32_t byTexelBytes = 0;
    IrBufferFormat packedFormat = IrBufferFormat::Invalid;
    std::uint32_t emulatedCompare = 0;
    std::uint32_t table = NoTable;
    TableOperation tableOperation = TableOperation::Supported;
    bool nestedTable = false;
    bool targetMerge = false;
    ImageOverwrite overwrite;

    bool operator==(const ImageResource& other) const = default;
};

[[nodiscard]] inline bool SamplesCubeView(const ImageResource& image) {
    return image.cube && image.cubeViewCompatible && image.table == NoTable && image.numericClass == IrTextureNumericClass::Float && image.conversionFormat == IrBufferFormat::Invalid && !image.depthCompare && !image.depthBits && !image.depthUnorm16;
}

[[nodiscard]] inline std::uint32_t NarrowImageAtomicBits(const ImageResource& image) {
    if (!image.atomic || image.atomic64 || image.resourceClass != ImageResourceClass::Storage) return 0u;
    switch (image.conversionFormat) {
        case IrBufferFormat::Format8UInt:
        case IrBufferFormat::Format8SInt: return 8u;
        case IrBufferFormat::Format16UInt:
        case IrBufferFormat::Format16SInt: return 16u;
        default: return 0u;
    }
}

[[nodiscard]] inline bool NarrowImageAtomicSigned(const ImageResource& image) {
    return NarrowImageAtomicBits(image) != 0u && (image.conversionFormat == IrBufferFormat::Format8SInt || image.conversionFormat == IrBufferFormat::Format16SInt);
}

enum SamplerUse : std::uint16_t {
    SamplerUseExplicitLod = 1u << 0u,
    SamplerUseImplicitLod = 1u << 1u,
    SamplerUseGradient = 1u << 2u,
    SamplerUseOffset = 1u << 3u,
    SamplerUseCompare = 1u << 4u,
    SamplerUseGather = 1u << 5u,
    SamplerUseQueryLod = 1u << 6u,
    SamplerUseAdjust = 1u << 7u,
    SamplerUseNonZeroLod = 1u << 8u,
    SamplerUseGatherLod = 1u << 9u,
    SamplerUsePackedGather = 1u << 10u,
};

inline bool ImageSampleExplicitLod(std::uint32_t flags, IrShaderStage stage) {
    return (flags & (RdnaImageSampleFlagDerivative | RdnaImageSampleFlagLod | RdnaImageSampleFlagLevelZero)) != 0u || (stage != IrShaderStage::Pixel && stage != IrShaderStage::Compute);
}

struct SamplerResource {
    static constexpr std::uint32_t NoCopy = std::numeric_limits<std::uint32_t>::max();

    std::uint32_t source = 0;
    std::uint32_t firstUsePc = 0;
    std::uint32_t copyOf = NoCopy;
    bool forcePointFiltering = false;
    bool depthCompare = false;
    std::uint16_t uses = 0;
    bool foldTexelOffsetsOnly = false;
    bool nestedTable = false;
    std::uint32_t table = NoTable;

    bool operator==(const SamplerResource& other) const = default;
};

inline bool FoldsTexelOffsets(const SamplerResource& sampler) {
    return sampler.table == NoTable && (sampler.uses & SamplerUseOffset) != 0u && (sampler.uses & ~static_cast<std::uint32_t>(SamplerUseExplicitLod | SamplerUseOffset | SamplerUseNonZeroLod)) == 0u && !sampler.depthCompare;
}

inline bool SamplesBaseLevelIfUnnormalized(const SamplerResource& sampler) {
    return (sampler.uses & (SamplerUseImplicitLod | SamplerUseGradient)) != 0u && (sampler.uses & ~static_cast<std::uint32_t>(SamplerUseExplicitLod | SamplerUseImplicitLod | SamplerUseGradient | SamplerUseNonZeroLod | SamplerUseOffset)) == 0u && !sampler.depthCompare;
}

// A compute sample without a LOD reads LOD 0 through an unnormalized S#, so it scales like an explicit one. Other stages keep refusing it.
inline bool SamplesScaledIfUnnormalized(const SamplerResource& sampler, bool compute) {
    const std::uint32_t implicitLod = compute ? SamplerUseImplicitLod : 0u;
    return sampler.table == NoTable && !sampler.depthCompare && (sampler.uses & (SamplerUseNonZeroLod | implicitLod)) != 0u && (sampler.uses & ~(SamplerUseExplicitLod | SamplerUseNonZeroLod | SamplerUseOffset | implicitLod)) == 0u;
}

inline bool MirrorsIfUnnormalized(const SamplerResource& sampler) {
    return sampler.table == NoTable && !sampler.depthCompare && sampler.uses != 0u && ((sampler.uses & ~static_cast<std::uint32_t>(SamplerUseExplicitLod | SamplerUseOffset | SamplerUseNonZeroLod)) == 0u || SamplesBaseLevelIfUnnormalized(sampler));
}

inline bool ScalesIfUnnormalized(const SamplerResource& sampler) {
    return sampler.table == NoTable && !sampler.depthCompare && sampler.uses != 0u && (sampler.uses & ~static_cast<std::uint32_t>(SamplerUseExplicitLod | SamplerUseImplicitLod | SamplerUseOffset | SamplerUseNonZeroLod)) == 0u;
}

inline bool AppliesLodBiasInShader(const SamplerResource& sampler) {
    return sampler.table == NoTable && (sampler.uses & (SamplerUseExplicitLod | SamplerUseImplicitLod | SamplerUseGradient)) != 0u;
}

struct SampledResourcePair {
    std::uint32_t image = 0;
    std::uint32_t sampler = 0;
    std::uint32_t firstUsePc = 0;
    bool volumeGather = false;
    bool packedGather = false;

    bool operator==(const SampledResourcePair& other) const = default;
};

}

#endif
