#include "Optimization/DescriptorBindingBuilder.hpp"
#include "Optimization/ResourceMaterializer.hpp"
#include "RdnaDecoder/RdnaDescriptorFormat.hpp"
#include "SpirvBackend/SpirvEmitterHelpers.hpp"
#include "SpirvBackend/SpirvBufferFormat.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"

namespace ShaderRecompiler {

static_assert(PipelineSpecialization::CompareReferenceFormatBase + ShaderInfo::MaxImages <= PipelineSpecialization::GuestExtentBase);
static_assert(PipelineSpecialization::ImageBase + ShaderInfo::MaxImages * PipelineSpecialization::ImageWords <= PipelineSpecialization::VertexBase);
static_assert(PipelineSpecialization::MipCountBase + ShaderInfo::MaxImages <= PipelineSpecialization::StoreQuantizeBase);
static_assert(PipelineSpecialization::CubeFaceLimitBase + ShaderInfo::MaxImages <= PipelineSpecialization::DescriptorQueryBase);
static_assert(PipelineSpecialization::DescriptorQueryBase + 4u * ShaderInfo::MaxImages <= PipelineSpecialization::StoreQuantizeBase);
static_assert(PipelineSpecialization::StoreQuantizeBase + ShaderInfo::MaxImages * PipelineSpecialization::StoreQuantizeWords <= PipelineSpecialization::StoreChannelsBase);
static_assert(PipelineSpecialization::StoreChannelsBase + ShaderInfo::MaxImages <= PipelineSpecialization::DescriptorIndexBase);
static_assert(std::max({RuntimeAbi::SampledHeapCapacity, RuntimeAbi::StorageHeapCapacity, RuntimeAbi::SamplerHeapCapacity}) <= PipelineSpecialization::DescriptorIndexStride);
static_assert(PipelineSpecialization::DescriptorIndex(static_cast<std::uint32_t>(RuntimeAbi::Binding::Samplers) + 1u, 0u) <= PipelineSpecialization::CompareBase);
static_assert(PipelineSpecialization::CompareBase + ShaderInfo::MaxImages * PipelineSpecialization::CompareWords <= PipelineSpecialization::UnnormalizedBaseLevelBase);
static_assert(PipelineSpecialization::UnnormalizedBaseLevelBase + ShaderInfo::MaxSamplers <= PipelineSpecialization::MinLodBase);
static_assert(PipelineSpecialization::MinLodBase + ShaderInfo::MaxImages <= PipelineSpecialization::GatherLodBase);
static_assert(PipelineSpecialization::GatherLodBase + ShaderInfo::MaxSamplers <= PipelineSpecialization::GatherImageMinLodBase);
static_assert(PipelineSpecialization::GatherImageMinLodBase + ShaderInfo::MaxImages <= PipelineSpecialization::FmaskFormatBase);
static_assert(PipelineSpecialization::FmaskFormatBase + ShaderInfo::MaxImages <= PipelineSpecialization::VolumeGatherBase);
static_assert(PipelineSpecialization::VolumeGatherBase + ShaderInfo::MaxImages <= PipelineSpecialization::GatherImageShapeBase);
static_assert(PipelineSpecialization::GatherImageShapeBase + ShaderInfo::MaxImages <= PipelineSpecialization::StorageReadBase);
static_assert(PipelineSpecialization::StorageReadBase + ShaderInfo::MaxImages <= PipelineSpecialization::PointRoundCoordBase);
static_assert(PipelineSpecialization::PointRoundCoordBase + ShaderInfo::MaxSamplers <= PipelineSpecialization::ScaleUnnormalizedBase);
static_assert(PipelineSpecialization::ScaleUnnormalizedBase + ShaderInfo::MaxSamplers <= PipelineSpecialization::VolumeFilterBase);
static_assert(PipelineSpecialization::VolumeFilterBase + ShaderInfo::MaxSamplers <= PipelineSpecialization::GatherBorderBase);
static_assert(PipelineSpecialization::GatherBorderBase + ShaderInfo::MaxSamplers <= PipelineSpecialization::FoldOffsetBase);
static_assert(PipelineSpecialization::FoldOffsetBase + ShaderInfo::MaxSamplers <= PipelineSpecialization::MirrorUnnormalizedBase);
static_assert(PipelineSpecialization::MirrorUnnormalizedBase + ShaderInfo::MaxSamplers <= PipelineSpecialization::SamplerLodBiasBase);
static_assert(PipelineSpecialization::SamplerLodBiasBase + ShaderInfo::MaxSamplers <= PipelineSpecialization::GatherLodBiasBase);
static_assert(PipelineSpecialization::GatherLodBiasBase + ShaderInfo::MaxSamplers <= PipelineSpecialization::HalfBorderUnnormalizedBase);
static_assert(PipelineSpecialization::HalfBorderUnnormalizedBase + ShaderInfo::MaxSamplers <= PipelineSpecialization::UnnormalizedScaledBase);
static_assert(PipelineSpecialization::UnnormalizedScaledBase + ShaderInfo::MaxSamplers <= PipelineSpecialization::PackedGatherClampBase);
static_assert(PipelineSpecialization::PackedGatherClampBase + ShaderInfo::MaxSamplers <= PipelineSpecialization::RectListCullNan);
static_assert(PipelineSpecialization::ImageComponentBase + ShaderInfo::MaxImages <= PipelineSpecialization::NormalizedImageBase);
static_assert((PipelineSpecialization::ImageAtomicsIgnored << RuntimeAbi::SampledImageComponentShift) < (1u << RuntimeAbi::SampledImageFormatShift));
static_assert(RuntimeAbi::SampledImageFormatShift + 9u <= 32u);
static_assert(PipelineSpecialization::NormalizedImageBase + ShaderInfo::MaxImages <= PipelineSpecialization::CompareReferenceFormatBase);
static_assert(PipelineSpecialization::NormalizedImageBase + ShaderInfo::MaxImages <= PipelineSpecialization::D16TowardZeroBase);
static_assert(PipelineSpecialization::GatherImageShapeBase + ShaderInfo::MaxImages <= PipelineSpecialization::PackedStoreSwizzleModeBase);
static_assert(PipelineSpecialization::PackedStoreSwizzleModeBase + ShaderInfo::MaxImages <= PipelineSpecialization::ImageComponentBase);
static_assert(PipelineSpecialization::PointRoundCoordBase + ShaderInfo::MaxSamplers <= PipelineSpecialization::RectListCullNan);
static_assert(PipelineSpecialization::RectListCullNan < PipelineSpecialization::PackedStoreSwizzleModeBase);

namespace {

[[noreturn]] void fail(const std::string& message) {
    throw std::runtime_error(message);
}

std::uint32_t bufferReadExtent(const BufferResource& buffer, std::uint32_t word3, const ResourceSnapshot& snapshot) {
    if (!buffer.baseFormattedReads || !buffer.read || buffer.written || buffer.atomic || buffer.scalar || buffer.formattedReadMask == 0u) return 0u;
    if (!buffer.baseReadZeroMasks.empty() && snapshot.nullRootReads != 0u) return 0u;
    for (const auto& proof : buffer.baseReadZeroMasks) {
        if (proof.slot >= snapshot.flattenedSrt.size() || (snapshot.flattenedSrt[proof.slot] & proof.mask) != 0u) return 0u;
        if (std::ranges::any_of(snapshot.srtPoison, [&](const auto& poison) { return poison.slot == proof.slot; })) return 0u;
    }
    const auto format = (word3 >> 12u) & 0x7fu;
    if (format == 0u || format > static_cast<std::uint32_t>(IrBufferFormat::Format32_32_32_32Float)) return 0u;
    const auto info = GetFormatInfo(static_cast<IrBufferFormat>(format));
    if (info.packedBitfield || info.componentCount == 0u || info.componentCount > 4u) return 0u;
    for (std::uint32_t component = 0; component < info.componentCount; ++component) {
        if (info.componentBits[component] != 32u) return 0u;
    }
    std::uint32_t sources = 0u;
    for (std::uint32_t output = 0; output < 4u; ++output) {
        if ((buffer.formattedReadMask & (1u << output)) == 0u) continue;
        const auto selector = FormattedSelector(info.format, output, (word3 >> (output * 3u)) & 7u);
        if (selector <= 1u) continue;
        if (selector < 4u) return 0u;
        sources |= 1u << ResolveFormattedSource(info, selector).component;
    }
    return sources == (1u << info.componentCount) - 1u ? info.byteSize : 0u;
}

// Debug aid: APS5_TRACE_BUFFER_WRITTEN=1 prints, after every Populate, how many guest buffer
// elements the program may store to and how many it only loads (this call and cumulative), so the
// replay tool shows what a driver gains from DescriptorBinding::bufferWritten.
bool bufferWrittenTraceEnabled() {
    static const bool enabled = std::getenv("APS5_TRACE_BUFFER_WRITTEN") != nullptr;
    return enabled;
}
struct BufferWrittenCounts {
    std::atomic<unsigned long long> written{0};
    std::atomic<unsigned long long> readOnly{0};
};
BufferWrittenCounts bufferWrittenCounts;

bool NormalizedImageFormat(IrBufferFormat format) {
    if (format >= IrBufferFormat::Format8UNorm && format <= IrBufferFormat::Format32_32_32_32Float) {
        const auto type = GetFormatComponentType(format);
        return type == SpirvFormatComponentType::Unorm || type == SpirvFormatComponentType::Snorm;
    }
    switch (format) {
        case IrBufferFormat::Format8Srgb:
        case IrBufferFormat::Format8_8Srgb:
        case IrBufferFormat::Format8_8_8_8Srgb:
        case IrBufferFormat::Format5_6_5UNorm:
        case IrBufferFormat::Format5_5_5_1UNorm:
        case IrBufferFormat::Format1_5_5_5UNorm:
        case IrBufferFormat::Format4_4_4_4UNorm:
        case IrBufferFormat::Bc1UNorm:
        case IrBufferFormat::Bc1Srgb:
        case IrBufferFormat::Bc2UNorm:
        case IrBufferFormat::Bc2Srgb:
        case IrBufferFormat::Bc3UNorm:
        case IrBufferFormat::Bc3Srgb:
        case IrBufferFormat::Bc4UNorm:
        case IrBufferFormat::Bc4SNorm:
        case IrBufferFormat::Bc5UNorm:
        case IrBufferFormat::Bc5SNorm:
        case IrBufferFormat::Bc7UNorm:
        case IrBufferFormat::Bc7Srgb:
            return true;
        default:
            return false;
    }
}

std::uint32_t UnsetFormatImageOnes(const ImageResource& image, const DescriptorValue& descriptor) {
    const auto format = (descriptor.dwords[1] >> 20u) & 0x1ffu;
    const auto type = (descriptor.dwords[3] >> 28u) & 0xfu;
    if (image.depthCompare || (format != 0u && format != 0x1ffu) || type < 8u || !ResourceMaterializer::NullImageDescriptor(image, descriptor)) return 0u;
    std::uint32_t components = 0u;
    for (std::uint32_t component = 0u; component < 4u; ++component) {
        if (((descriptor.dwords[3] >> (component * 3u)) & 7u) == 1u) components |= static_cast<std::uint32_t>(PipelineSpecialization::ImageComponentConstant::IntegerOne) << (component * PipelineSpecialization::ImageComponentBits);
    }
    return components;
}

std::uint32_t SampledImageFlags(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::size_t index, const ImageResource& mode) {
    if (mode.resourceClass != ImageResourceClass::Sampled || mode.packed || mode.r128 || mode.depthCompare || mode.depthBits || mode.depthUnorm16 || mode.srgbDecode || (mode.emulatedCompare & EmulatedCompare::Enabled) != 0u || mode.byElements != 0u || mode.byComponents != 0u || mode.conversionFormat != IrBufferFormat::Invalid || mode.packedFormat != IrBufferFormat::Invalid) return 0u;
    if (mode.numericClass != IrTextureNumericClass::Float && mode.numericClass != IrTextureNumericClass::Uint && mode.numericClass != IrTextureNumericClass::Sint) return 0u;
    const auto& descriptor = snapshot.images.at(index);
    if (descriptor.dwords[0] == 0u && (descriptor.dwords[1] & 0xffu) == 0u) return 0u;
    using Component = PipelineSpecialization::ImageComponentConstant;
    std::uint32_t components = 0u;
    for (std::uint32_t component = 0u; component < 4u; ++component) {
        const auto selector = (descriptor.dwords[3] >> (component * 3u)) & 7u;
        const auto constant = selector == 0u ? Component::Zero : selector == 1u ? mode.numericClass == IrTextureNumericClass::Float ? Component::FloatOne : Component::IntegerOne : Component::None;
        components |= static_cast<std::uint32_t>(constant) << (component * PipelineSpecialization::ImageComponentBits);
    }
    const auto format = static_cast<IrBufferFormat>((descriptor.dwords[1] >> 20u) & 0x1ffu);
    if (mode.numericClass == IrTextureNumericClass::Float && NormalizedImageFormat(format)) components |= PipelineSpecialization::ImageNormalizedValues;
    if (components == 0u) return 0u;
    bool sampled = false;
    constexpr std::uint32_t ClampLastTexel = 2u;
    for (const auto& pair : info.sampledPairs) {
        if (pair.image != index) continue;
        sampled = true;
        if (info.samplers.at(pair.sampler).table != NoTable) return 0u;
        const auto sampler = snapshot.samplers.at(pair.sampler).dwords[0];
        if ((sampler & (1u << 15u)) != 0u) return 0u;
        for (std::uint32_t axis = 0u; axis < 3u; ++axis) {
            if (((sampler >> (axis * 3u)) & 7u) > ClampLastTexel) return 0u;
        }
    }
    return sampled ? components : 0u;
}


DescriptorRole RoleFor(DescriptorBindingKind kind) {
    if (kind == DescriptorBindingKind::Buffers) {
        return DescriptorRole::GuestBuffers;
    }
    if (kind == DescriptorBindingKind::Samplers) {
        return DescriptorRole::GuestSamplers;
    }
    if (kind == DescriptorBindingKind::Gds) {
        return DescriptorRole::Gds;
    }
    if (kind == DescriptorBindingKind::BdaPagetable) {
        return DescriptorRole::BdaPagetable;
    }
    if (kind == DescriptorBindingKind::FaultBuffer) {
        return DescriptorRole::FaultBuffer;
    }
    if (kind == DescriptorBindingKind::FlattenedSrt) {
        return DescriptorRole::FlattenedSrt;
    }
    if (kind == DescriptorBindingKind::ShaderData) {
        return DescriptorRole::ShaderData;
    }
    if (kind == DescriptorBindingKind::ImageTable) {
        return DescriptorRole::ImageTable;
    }
    if (kind == DescriptorBindingKind::SamplerTable) {
        return DescriptorRole::SamplerTable;
    }
    if (kind == DescriptorBindingKind::ImageTableMap) {
        return DescriptorRole::ImageTableMap;
    }
    if (kind == DescriptorBindingKind::ImageStorageTable) {
        return DescriptorRole::ImageStorageTable;
    }
    if (ImageBindingResourceClass(kind) != ImageResourceClass::None) {
        return DescriptorRole::GuestImages;
    }
    fail("DescriptorBindingBuilder::Populate binding kind has no descriptor role");
}

DescriptorImageShape ImageShapeForResource(const ImageResource& image) {
    const RdnaImageDimensionInfo& info = RdnaImageDimensionInfoFor(image.dimension);
    if (info.multisampled != 0u) {
        return info.arrayed != 0u ? DescriptorImageShape::Image2DMultisampleArray : DescriptorImageShape::Image2DMultisample;
    }
    if (info.spirvDimension == spv::Dim1D) {
        return info.arrayed != 0u ? DescriptorImageShape::Image1DArray : DescriptorImageShape::Image1D;
    }
    if (info.spirvDimension == spv::Dim3D) {
        return DescriptorImageShape::Image3D;
    }
    if (info.spirvDimension == spv::Dim2D) {
        // Cube images are declared and addressed as 2D arrays of faces (the backend converts
        // cube coordinates to face layers), so they bind as 2D arrays.
        if (image.cube && info.arrayed == 0u) {
            fail("DescriptorBindingBuilder::Populate cube image resource is not arrayed");
        }
        return info.arrayed != 0u ? DescriptorImageShape::Image2DArray : DescriptorImageShape::Image2D;
    }
    fail("DescriptorBindingBuilder::Populate image resource dimension has no descriptor image shape");
}

std::vector<std::uint32_t> GuestBuffersDescriptor(const std::vector<std::uint32_t>& resources, const ResourceSnapshot& snapshot) {
    std::vector<std::uint32_t> result;
    result.reserve(resources.size() * 4u);
    for (const std::uint32_t r : resources) {
        if (r >= snapshot.buffers.size()) {
            fail("DescriptorBindingBuilder::Populate guest buffer index is out of range");
        }
        const DescriptorValue& value = snapshot.buffers[r];
        if (value.dwordCount != 4u) {
            fail("DescriptorBindingBuilder::Populate guest buffer descriptor has an invalid width");
        }
        for (std::uint32_t dword = 0; dword < 4u; dword++) {
            result.push_back(value.dwords[dword]);
        }
    }
    return result;
}

std::vector<std::uint32_t> GuestSamplersDescriptor(const std::vector<std::uint32_t>& resources, const ResourceSnapshot& snapshot) {
    std::vector<std::uint32_t> result;
    result.reserve(resources.size() * 4u);
    std::uint32_t dwordCount = 0;
    for (std::size_t i = 0; i < resources.size(); i++) {
        const std::uint32_t r = resources[i];
        if (r >= snapshot.samplers.size()) {
            fail("DescriptorBindingBuilder::Populate guest sampler index is out of range");
        }
        const DescriptorValue& value = snapshot.samplers[r];
        if (value.dwordCount == 0u) {
            fail("DescriptorBindingBuilder::Populate guest sampler descriptor is empty");
        }
        if (i == 0u) {
            dwordCount = value.dwordCount;
        } else if (value.dwordCount != dwordCount) {
            fail("DescriptorBindingBuilder::Populate guest sampler descriptors have inconsistent widths");
        }
        for (std::uint32_t dword = 0; dword < value.dwordCount; dword++) {
            result.push_back(value.dwords[dword]);
        }
    }
    return result;
}

constexpr std::uint32_t ForceUnnormalizedBit = 1u << 15u;

[[noreturn]] void failUnnormalized(const char* reason) {
    fail(std::string("DescriptorBindingBuilder::Populate unnormalized guest sampler ") + reason + ", which is not implemented");
}

const char* UnnormalizedUseReason(std::uint32_t uses) {
    switch (uses & (~uses + 1u)) {
        case SamplerUseImplicitLod: return "is used by an implicit-LOD sample";
        case SamplerUseGradient: return "is used by a sample with derivatives";
        case SamplerUseCompare: return "is used with depth comparison";
        case SamplerUseGather: return "is used by a gather";
        case SamplerUseQueryLod: return "is used by image_get_lod";
        default: return "is used by an image_sample_*_a variant";
    }
}

std::uint32_t ScalableGuestExtent(std::span<const std::uint32_t> words) {
    const auto type = words[3] >> 28u;
    const auto levels = (words[3] >> 12u) & 0xffu;
    const bool layer = type == static_cast<std::uint32_t>(ImageType::Color2DArray) && (words[4] & 0x1fff1fffu) == 0u;
    if ((type != static_cast<std::uint32_t>(ImageType::Color2D) && !layer) || levels != 0u) return 0u;
    const auto width = (((words[2] & 0xfffu) << 2u) | (words[1] >> 30u)) + 1u;
    const auto height = ((words[2] >> 14u) & 0x3fffu) + 1u;
    return width >= PipelineSpecialization::ScaledImageMinWidth && height >= PipelineSpecialization::ScaledImageMinHeight ? width | (height << 16u) : 0u;
}

std::array<std::uint32_t, 2> RelativeMinLod(std::span<const std::uint32_t> words) {
    const auto minLod = (words[1] >> 8u) & 0xfffu;
    const auto baseLevel = (words[3] >> 12u) & 0xfu;
    const auto maxMip = (words[5] >> 4u) & 0xfu;
    const auto lastLevel = std::max(baseLevel <= maxMip ? std::min((words[3] >> 16u) & 0xfu, maxMip) : (words[3] >> 16u) & 0xfu, baseLevel);
    return {minLod > baseLevel * 256u ? std::min(minLod - baseLevel * 256u, (lastLevel - baseLevel) * 256u) : 0u, lastLevel - baseLevel};
}

void RequireShaderMinLod(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::uint32_t image, const ImageResource& mode, std::uint32_t clamp) {
    const auto prefix = "image " + std::to_string(image) + " applies its T#'s minimum LOD of " + std::to_string(clamp) + "/256 in the shader";
    if ((mode.emulatedCompare & EmulatedCompare::Enabled) != 0u || mode.conversionFormat == IrBufferFormat::Format11_11_10UNorm || mode.conversionFormat == IrBufferFormat::Format11_11_10UScaled || mode.conversionFormat == IrBufferFormat::Format11_11_10SScaled) fail(prefix + " to an emulated depth-compare or 11:11:10 sample, which is not implemented");
    for (const auto& pair : info.sampledPairs) {
        if (pair.image != image) continue;
        const auto& sampler = info.samplers.at(pair.sampler);
        const auto name = "S# " + std::to_string(pair.sampler);
        if (sampler.table != NoTable) fail(prefix + " and is sampled through " + name + " from a table, whose LOD range is unknown, which is not implemented");
        if ((sampler.uses & SamplerUseQueryLod) != 0u) fail(prefix + " and " + name + " is used by image_get_lod, which is not implemented");
        if ((sampler.uses & SamplerUseGather) != 0u && clamp >= 256u) fail(prefix + " and " + name + " is used by a gather, which reads below that level, which is not implemented");
        const auto& words = snapshot.samplers.at(pair.sampler).dwords;
        const bool unnormalized = (words[0] & ForceUnnormalizedBit) != 0u;
        const bool mipmapped = !unnormalized && ((words[2] >> 26u) & 3u) != 0u;
        const auto maxLod = mipmapped ? SamplerMaxLod(words[1]) : 0u;
        if (!unnormalized && maxLod == 0u) {
            if (((words[2] >> 20u) & 3u) != ((words[2] >> 22u) & 3u)) fail(prefix + " and " + name + ", which holds the LOD at 0, has different magnification and minification filters, between which the clamp moves the choice, which is not implemented");
            for (const auto& other : info.sampledPairs) {
                if (other.sampler != pair.sampler || other.image == image) continue;
                const auto otherName = "image " + std::to_string(other.image);
                if (info.images.at(other.image).table != NoTable) fail(prefix + " and " + name + ", which holds the LOD at 0, also samples " + otherName + " from a table, which is not implemented");
                const auto [otherClamp, otherLevels] = RelativeMinLod(snapshot.images.at(other.image).dwords);
                if (otherClamp != clamp && otherLevels != 0u) fail(prefix + " and " + name + ", which holds the LOD at 0, also samples " + otherName + " with another minimum LOD, which is not implemented");
            }
            continue;
        }
        if ((sampler.uses & (SamplerUseExplicitLod | SamplerUseImplicitLod | SamplerUseGradient)) == 0u) continue;
        if (maxLod < clamp) fail(prefix + " above the maximum LOD of " + std::to_string(maxLod) + "/256 of " + name + (mipmapped ? "" : unnormalized ? " (unnormalized)" : " (no mip filter)") + ", which is not implemented");
        if ((((words[2] >> 20u) ^ (words[2] >> 22u)) & 1u) != 0u) fail(prefix + " and " + name + " has different magnification and minification filters, between which the clamp moves the choice, which is not implemented");
        const auto bias = static_cast<std::int32_t>(((words[2] & 0x3fffu) ^ 0x2000u) - 0x2000u);
        if (bias != 0 && (sampler.uses & SamplerUseExplicitLod) != 0u) fail(prefix + " to an explicit LOD that " + name + " biases by " + std::to_string(bias) + "/256, which is not implemented");
    }
}

struct UnnormalizedProof {
    std::vector<bool> samplers;
    std::vector<bool> images;
    std::vector<bool> imagesAtBaseLevel;
    std::vector<bool> scaledSamplers;
    std::vector<bool> imagesScaled;
    std::vector<bool> samplersIgnoreCoordinates;
    std::vector<bool> anisotropicSamplers;
    std::vector<std::uint32_t> coordinateControl;
    std::vector<std::uint32_t> halfBorderAxes;
};

UnnormalizedProof ProveUnnormalized(const ShaderInfo& info, IrShaderStage stage, const ResourceSnapshot& snapshot, std::span<const std::uint32_t> imageModes) {
    UnnormalizedProof proof{std::vector<bool>(info.samplers.size()), std::vector<bool>(info.images.size()), std::vector<bool>(info.images.size()), std::vector<bool>(info.samplers.size()), std::vector<bool>(info.images.size()), std::vector<bool>(info.samplers.size()), std::vector<bool>(info.samplers.size()), std::vector<std::uint32_t>(info.samplers.size()), std::vector<std::uint32_t>(info.samplers.size())};
    const auto modeOf = [&](std::uint32_t image) { return info.images.at(image).table == NoTable ? imageModes[image] : ResourceMaterializer::RuntimeImageMode(info.images.at(image), snapshot.images.at(image), info.runtimeImageModes.at(image)); };
    for (std::uint32_t r = 0; r < info.samplers.size(); r++) {
        if (snapshot.samplers.at(r).dwordCount != 4u) fail("sampler descriptor must contain four dwords");
        const auto& sampler = info.samplers[r];
        if (sampler.table != NoTable) continue;
        const auto paired = [&](const auto& pair) { return pair.sampler == r; };
        const auto comparesColor = [&](const auto& pair) {
            const auto& image = info.images.at(pair.image);
            return !paired(pair) || (image.table == NoTable && image.depthCompare && EmulatedCompare::IsConstantColorCompare(image.dimension, info.runtimeImageModes.at(pair.image).at(imageModes[pair.image]).emulatedCompare));
        };
        if (std::ranges::any_of(info.sampledPairs, paired) && std::ranges::all_of(info.sampledPairs, comparesColor)) {
            proof.samplersIgnoreCoordinates[r] = true;
            continue;
        }
        for (const auto& pair : info.sampledPairs) {
            if (pair.sampler != r) continue;
            const auto& image = info.images.at(pair.image);
            if (!image.singleMipPlaneBiasCompatible || image.dimension != RdnaImageDimension::Dim2D) continue;
            const auto mode = modeOf(pair.image);
            if (info.runtimeImageModes.at(pair.image).at(mode).dimension != RdnaImageDimension::Dim3D) continue;
            const auto& words = snapshot.samplers.at(r).dwords;
            if ((words[0] & ForceUnnormalizedBit) != 0u || ((words[0] >> 29u) & 3u) > 2u || ((words[2] >> 20u) & 0xfu) != 0u || ((words[2] >> 26u) & 3u) > 1u) fail("2D biased sampling of a one-slice volume requires a normalized point sampler");
        }
        if ((snapshot.samplers[r].dwords[0] & ForceUnnormalizedBit) == 0u) {
            const auto cubeOnly = [&] {
                return std::ranges::all_of(info.sampledPairs, [&](const auto& pair) {
                    if (pair.sampler != r) return true;
                    return info.images.at(pair.image).table == NoTable && info.runtimeImageModes.at(pair.image).at(modeOf(pair.image)).cube;
                });
            };
            if (sampler.foldTexelOffsetsOnly && !cubeOnly()) {
                fail("DescriptorBindingBuilder::Populate normalized guest sampler is used with a texel offset that is not a constant, which image sampling takes only with VK_KHR_maintenance8 and shaderImageGatherExtended");
            }
            continue;
        }
        const auto& scaledWords = snapshot.samplers[r].dwords;
        const auto clampsLikeUnnormalized = [](std::uint32_t clamp) { return clamp <= 3u || clamp >= 6u; };
        if (((scaledWords[2] >> 20u) & 3u) >= 2u && clampsLikeUnnormalized(scaledWords[0] & 7u) && clampsLikeUnnormalized((scaledWords[0] >> 3u) & 7u) && ((scaledWords[0] >> 19u) & 1u) == 0u && ScalesIfUnnormalized(sampler)) {
            bool planar = true;
            for (const auto& pair : info.sampledPairs) {
                if (pair.sampler != r) continue;
                const auto& image = info.images.at(pair.image);
                const auto& mode = info.runtimeImageModes.at(pair.image).at(modeOf(pair.image));
                planar = planar && image.table == NoTable && !mode.cube && (mode.dimension == RdnaImageDimension::Dim1D || mode.dimension == RdnaImageDimension::Dim2D) &&
                         ResourceMaterializer::UnnormalizedSampleMismatch(mode) == nullptr;
            }
            const auto mirrorsAxis = [](std::uint32_t clamp) { return clamp == 1u || clamp == 3u || clamp == 7u; };
            const auto mirroredAxes = (mirrorsAxis(scaledWords[0] & 7u) ? 1u : 0u) | (mirrorsAxis((scaledWords[0] >> 3u) & 7u) ? 2u : 0u);
            const bool offsetAfterMirror = mirroredAxes != 0u && (sampler.uses & SamplerUseImplicitLod) != 0u && (sampler.uses & SamplerUseOffset) != 0u && !FoldsTexelOffsets(sampler);
            if (planar && !offsetAfterMirror) {
                proof.anisotropicSamplers[r] = true;
                proof.coordinateControl[r] = mirroredAxes;
                continue;
            }
        }
        const std::uint32_t unsupported = sampler.uses & ~static_cast<std::uint32_t>(SamplerUseExplicitLod | SamplerUseOffset | SamplerUseNonZeroLod);
        if (unsupported != 0u && !SamplesBaseLevelIfUnnormalized(sampler)) {
            failUnnormalized(UnnormalizedUseReason(unsupported));
        }
        if (sampler.depthCompare) {
            failUnnormalized("is used with depth comparison");
        }
        bool sampled = false;
        const char* nullMismatch = nullptr;
        for (const auto& pair : info.sampledPairs) {
            if (pair.sampler != r) {
                continue;
            }
            const auto& base = info.images.at(pair.image);
            if (base.table != NoTable) {
                failUnnormalized("samples an image selected at run time");
            }
            const auto& image = info.runtimeImageModes.at(pair.image).at(modeOf(pair.image));
            const auto* reason = ResourceMaterializer::UnnormalizedSampleMismatch(image);
            if (reason != nullptr && ResourceMaterializer::NullImageDescriptor(base, snapshot.images.at(pair.image))) {
                if (nullMismatch == nullptr) nullMismatch = reason;
                continue;
            }
            if (reason != nullptr) {
                failUnnormalized(reason);
            }
            if (image.constantSwizzle) continue;
            const auto& samplerWords = snapshot.samplers[r].dwords;
            if ((samplerWords[0] & (1u << 19u)) != 0u) {
                if ((sampler.uses & SamplerUseOffset) != 0u) failUnnormalized("uses MC_COORD_TRUNC with texel offsets");
                const auto supportedClamp = [](std::uint32_t clamp) { return clamp <= 3u || clamp == 6u; };
                if (!supportedClamp(samplerWords[0] & 7u) || (image.dimension == RdnaImageDimension::Dim2D && !supportedClamp((samplerWords[0] >> 3u) & 7u))) failUnnormalized("uses MC_COORD_TRUNC with an unimplemented clamp mode");
                if (sampler.forcePointFiltering || IsConvertedUnormTextureFormat(image.conversionFormat)) failUnnormalized("uses MC_COORD_TRUNC with shader-emulated texture filtering");
            }
            sampled = true;
            proof.images[pair.image] = true;
        }
        if (!sampled && nullMismatch != nullptr) {
            proof.samplersIgnoreCoordinates[r] = true;
            continue;
        }
        if (nullMismatch != nullptr) failUnnormalized(nullMismatch);
        proof.samplers[r] = true;
        const auto& filterWords = snapshot.samplers[r].dwords;
        const auto spatialFilter = (filterWords[2] >> 20u) & 3u;
        const auto clampX = snapshot.samplers[r].dwords[0] & 7u;
        const auto clampY = (snapshot.samplers[r].dwords[0] >> 3u) & 7u;
        const auto mirrors = [](std::uint32_t clamp) { return clamp == 1u || clamp == 3u || clamp == 5u || clamp == 7u; };
        proof.coordinateControl[r] = (mirrors(clampX) ? 1u : 0u) | (mirrors(clampY) ? 2u : 0u);
        const auto halfBorder = [](std::uint32_t clamp) { return clamp == 4u || clamp == 5u; };
        proof.halfBorderAxes[r] = (halfBorder(clampX) ? 1u : 0u) | (halfBorder(clampY) ? 2u : 0u);
        const auto& words = snapshot.samplers[r].dwords;
        const auto usedFilter = (words[2] >> (SamplerMinLod(words[1]) != 0u ? 22u : 20u)) & 3u;
        if ((words[0] & (1u << 19u)) != 0u) proof.coordinateControl[r] |= (1u | (((words[0] >> 27u) & 1u) << 1u) | ((usedFilter == 1u ? 1u : 0u) << 2u)) << 2u;
        proof.scaledSamplers[r] = proof.coordinateControl[r] == 0u && SamplesScaledIfUnnormalized(sampler, stage == IrShaderStage::Compute) && (filterWords[2] & 0x3fffu) == 0u && ((filterWords[2] >> 26u) & 3u) == 1u && spatialFilter == ((filterWords[2] >> 22u) & 3u) && spatialFilter <= 1u && ((filterWords[0] >> 29u) & 3u) == 0u;
    }
    for (std::uint32_t resource = 0; resource < info.images.size(); resource++) {
        bool exact = proof.images[resource];
        for (const auto& pair : info.sampledPairs) {
            if (!exact) break;
            if (pair.image != resource) continue;
            const auto& words = snapshot.samplers.at(pair.sampler).dwords;
            exact = proof.samplers[pair.sampler] && (((words[2] >> 26u) & 3u) == 0u || (info.samplers.at(pair.sampler).uses == SamplerUseExplicitLod && (words[1] & 0xfffu) == 0u && (words[2] & 0x3fffu) == 0u));
        }
        proof.imagesAtBaseLevel[resource] = exact;
        exact = proof.images[resource];
        for (const auto& pair : info.sampledPairs) {
            if (!exact) break;
            if (pair.image != resource) continue;
            exact = proof.scaledSamplers[pair.sampler];
        }
        proof.imagesScaled[resource] = exact;
    }
    return proof;
}

std::vector<std::uint32_t> ShaderDataDwordsFor(const IrBindingLayout& layout, std::uint32_t userDataBase, const ResourceSnapshot& snapshot, const std::array<std::uint32_t, 3>& partialThreads, const DescriptorBindingPlan& plan) {
    std::vector<std::uint32_t> result(layout.ShaderDataDwords(), 0u);
    for (std::size_t i = 0; i < layout.userDataRegisters.size(); ++i) {
        const auto reg = layout.userDataRegisters[i];
        if (reg < userDataBase || reg - userDataBase >= snapshot.userData.size()) fail("shader user-data register is out of range");
        result[i] = snapshot.userData[reg - userDataBase];
    }
    if (layout.dispatchThreadLimit) {
        if (partialThreads == std::array<std::uint32_t, 3>{}) fail("partial-group shader has no dispatch size");
        std::copy(partialThreads.begin(), partialThreads.end(), result.begin() + layout.DispatchThreadLimitDword());
    }
    for (const auto& entry : plan.imageMetadata) {
        auto metadata = entry.metadata;
        const auto& descriptor = snapshot.images.at(entry.resource);
        if (descriptor.dwordCount != metadata.descriptor.size()) fail("invalid runtime image descriptor width");
        std::copy_n(descriptor.dwords.begin(), metadata.descriptor.size(), metadata.descriptor.begin());
        std::memcpy(result.data() + entry.offset, &metadata, sizeof(metadata));
    }
    if (plan.runtimeState.size() != layout.runtimeStateDwords) fail("runtime state does not match its shader data layout");
    std::copy(plan.runtimeState.begin(), plan.runtimeState.end(), result.begin() + layout.RuntimeStateDword());
    if (plan.sampledImageState.size() != layout.sampledImageStateCount) fail("sampled image state does not match shader data layout");
    std::copy(plan.sampledImageState.begin(), plan.sampledImageState.end(), result.begin() + layout.SampledImageStateDword());
    return result;
}

bool StorageReadFormat(std::span<const std::uint64_t> formats, const DescriptorValue& descriptor) {
    const auto code = (descriptor.dwords[1] >> 20u) & 0x1ffu;
    return code / 64u < formats.size() && ((formats[code / 64u] >> (code % 64u)) & 1u) != 0u;
}

bool StorageReadAtomicFormat(const DescriptorValue& descriptor) {
    const auto code = (descriptor.dwords[1] >> 20u) & 0x1ffu;
    return code == static_cast<std::uint32_t>(IrBufferFormat::Format32UInt) || code == static_cast<std::uint32_t>(IrBufferFormat::Format32SInt) || code == static_cast<std::uint32_t>(IrBufferFormat::Format32Float);
}

const char* BufferFieldsRejection(const BufferResource& buffer, const BufferFields& fields) {
    if (!GcnGuestShaders() && ((fields.word3 >> 30u) & 0x3u) == 2u) return nullptr;
    const auto format = (fields.word3 >> 12u) & 0x7fu;
    if (buffer.descriptorFormatted && format > static_cast<std::uint32_t>(IrBufferFormat::Format32_32_32_32Float)) return "buffer specialization has an unsupported format";
    auto alignment = static_cast<std::uint32_t>(buffer.typedAlignment);
    if (buffer.descriptorFormatted && format != 0u) alignment = std::max(alignment, std::min(GetFormatInfo(static_cast<IrBufferFormat>(format)).byteSize, 4u));
    if (alignment == 0u || fields.misalignment % alignment != 0u) return "is a formatted buffer access through a V# whose base is not aligned to its element";
    for (std::uint32_t component = 0; component < 4u; ++component) {
        if ((buffer.formattedReadMask & (1u << component)) == 0u) continue;
        const auto selector = FormattedSelector(static_cast<IrBufferFormat>(format), component, (fields.word3 >> (component * 3u)) & 7u);
        if (selector == 2u || selector == 3u) return "buffer specialization has a reserved component selector";
    }
    return nullptr;
}

std::uint32_t DirectImageMode(const ImageResource& image, const DescriptorValue& descriptor, std::span<const ImageResource> modes, bool nullImageModes) {
    if (!nullImageModes || !ResourceMaterializer::NullImageDescriptor(image, descriptor)) return ResourceMaterializer::RuntimeImageMode(image, descriptor, modes);
    std::uint32_t mode = 0u;
    try {
        mode = ResourceMaterializer::TryRuntimeImageMode(image, descriptor, modes, true).mode.value_or(0u);
    } catch (const std::exception&) {
        return 0u;
    }
    const auto& selected = modes[mode];
    const bool descriptorState = (selected.emulatedCompare & EmulatedCompare::Enabled) != 0u || selected.conversionFormat != IrBufferFormat::Invalid || selected.packedFormat != IrBufferFormat::Invalid || selected.constantSwizzle;
    return descriptorState ? 0u : mode;
}

}

DescriptorKind DescriptorKindForBinding(DescriptorBindingKind kind) {
    if (kind == DescriptorBindingKind::Samplers || kind == DescriptorBindingKind::SamplerTable) {
        return DescriptorKind::Sampler;
    }
    if (kind == DescriptorBindingKind::ImageTable) {
        return DescriptorKind::SampledImage;
    }
    if (kind == DescriptorBindingKind::ImageStorageTable) {
        return DescriptorKind::StorageImage;
    }
    const ImageResourceClass imageClass = ImageBindingResourceClass(kind);
    if (imageClass == ImageResourceClass::Sampled) {
        return DescriptorKind::SampledImage;
    }
    if (imageClass == ImageResourceClass::Storage) {
        return DescriptorKind::StorageImage;
    }
    return DescriptorKind::StorageBuffer;
}

bool ReducesBetweenTexels(std::uint32_t word0, std::uint32_t filter) {
    const auto reduction = (word0 >> 29u) & 3u;
    return (reduction == 1u || reduction == 2u) && (((filter >> 20u) & 0xfu) != 0u || ((filter >> 26u) & 3u) == 2u);
}

bool PointRoundSampled(const SamplerResource& sampler) {
    return (sampler.uses & (SamplerUseExplicitLod | SamplerUseImplicitLod | SamplerUseGradient | SamplerUseCompare)) != 0u;
}

std::uint32_t PointRoundCoordState(const SamplerResource& sampler, const DescriptorValue& descriptor) {
    if (!PointRoundSampled(sampler) || sampler.table != NoTable || descriptor.dwordCount != 4u) return 0u;
    const auto& words = descriptor.dwords;
    if (((words[0] >> 27u) & 1u) != 0u) return 0u;
    if ((((words[2] >> 20u) & 3u) & 1u) != 0u || (((words[2] >> 22u) & 3u) & 1u) != 0u) return 0u;
    std::uint32_t state = PipelineSpecialization::PointRoundCoordSnap;
    if (((words[0] >> 15u) & 1u) != 0u) state |= PipelineSpecialization::PointRoundCoordUnnormalized;
    const auto biasRaw = static_cast<std::int32_t>(((words[2] & 0x3fffu) ^ 0x2000u) - 0x2000u);
    if (biasRaw != 0) {
        const auto bias = static_cast<float>(biasRaw) / 256.0f;
        if (bias < -PipelineSpecialization::SamplerLodBiasShaderThreshold || bias > PipelineSpecialization::SamplerLodBiasShaderThreshold) state |= PipelineSpecialization::PointRoundCoordGuestBiasBeyond;
    }
    const auto mipFilter = (words[2] >> 26u) & 3u;
    const auto minLodRaw = mipFilter == 0u ? std::min(ShaderRecompiler::SamplerMinLod(words[1]), 1u) : ShaderRecompiler::SamplerMinLod(words[1]);
    const auto maxLodRaw = mipFilter == 0u ? std::min(ShaderRecompiler::SamplerMaxLod(words[1]), 1u) : ShaderRecompiler::SamplerMaxLod(words[1]);
    state |= minLodRaw << PipelineSpecialization::PointRoundCoordMinLodShift;
    state |= maxLodRaw << PipelineSpecialization::PointRoundCoordMaxLodShift;
    return state;
}

bool PointRoundSingleLevel(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::uint32_t index) {
    const auto& words = snapshot.samplers.at(index).dwords;
    const auto mipFilter = (words[2] >> 26u) & 3u;
    if (mipFilter != 2u) return true;
    const auto minRaw = SamplerMinLod(words[1]);
    const auto maxRaw = SamplerMaxLod(words[1]);
    if (minRaw == maxRaw && (minRaw % 256u) == 0u) return true;
    bool used = false;
    for (const auto& pair : info.sampledPairs) {
        if (pair.sampler != index) continue;
        used = true;
        if (info.images.at(pair.image).table != NoTable) return false;
        if (pair.image >= snapshot.images.size() || snapshot.images.at(pair.image).dwordCount != 8u) return false;
        const auto& image = snapshot.images.at(pair.image).dwords;
        const auto baseLevel = (image[3] >> 12u) & 0xfu;
        const auto lastLevel = (image[3] >> 16u) & 0xfu;
        const auto maxMip = (image[5] >> 4u) & 0xfu;
        const auto viewLast = baseLevel <= maxMip ? std::min(lastLevel, maxMip) : lastLevel;
        const auto levels = viewLast >= baseLevel ? viewLast - baseLevel + 1u : 1u;
        if (levels > 1u) return false;
    }
    return used;
}

bool PointRoundFixedLevel(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::uint32_t index) {
    const auto& words = snapshot.samplers.at(index).dwords;
    const auto mipFilter = (words[2] >> 26u) & 3u;
    const auto minRaw = mipFilter == 0u ? std::min(SamplerMinLod(words[1]), 1u) : SamplerMinLod(words[1]);
    const auto maxRaw = mipFilter == 0u ? std::min(SamplerMaxLod(words[1]), 1u) : SamplerMaxLod(words[1]);
    if (minRaw == maxRaw && (minRaw % 256u) == 0u) return true;
    bool used = false;
    for (const auto& pair : info.sampledPairs) {
        if (pair.sampler != index) continue;
        used = true;
        if (info.images.at(pair.image).table != NoTable) return false;
        if (pair.image >= snapshot.images.size() || snapshot.images.at(pair.image).dwordCount != 8u) return false;
        const auto& image = snapshot.images.at(pair.image).dwords;
        const auto baseLevel = (image[3] >> 12u) & 0xfu;
        const auto lastLevel = (image[3] >> 16u) & 0xfu;
        const auto maxMip = (image[5] >> 4u) & 0xfu;
        const auto viewLast = baseLevel <= maxMip ? std::min(lastLevel, maxMip) : lastLevel;
        const auto levels = viewLast >= baseLevel ? viewLast - baseLevel + 1u : 1u;
        if (levels > 1u) return false;
    }
    return used;
}

namespace {

std::uint32_t LineSamplerWord(std::uint32_t word0) {
    constexpr std::uint32_t ClampToEdge = 2u;
    return (word0 & ~0x1f8u) | (ClampToEdge << 3u) | (ClampToEdge << 6u);
}

bool SamplesOnlyLines(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::uint32_t sampler) {
    bool paired = false;
    for (const auto& pair : info.sampledPairs) {
        if (pair.sampler != sampler) continue;
        const auto& descriptor = snapshot.images.at(pair.image);
        if (info.images.at(pair.image).table != NoTable || descriptor.dwordCount != 8u || (descriptor.dwords[3] >> 28u) != static_cast<std::uint32_t>(ImageType::Color1D)) return false;
        paired = true;
    }
    return paired;
}

}

std::uint32_t PointFilteredSamplerWord(std::uint32_t word0, std::uint32_t filter) {
    if (ReducesBetweenTexels(word0, filter)) {
        fail("DescriptorBindingBuilder: a min or max reduction sampler that filters between texels or mip levels samples an image that needs point filtering (sint, converted or depth-bits format), which is not implemented");
    }
    const bool mipmapped = ((filter >> 26u) & 3u) != 0u;
    return (filter & ~(0xffu << 20u)) | (1u << 24u) | (mipmapped ? 1u << 26u : 0u);
}

void DescriptorBindingBuilder::Populate(BindingAllocationResult& allocation, const IrProgram& program, const ResourceSnapshot& snapshot, const std::array<std::uint32_t, 3>& partialThreads, std::span<const std::uint8_t> exportMappings) const {
    Populate(allocation, program.Info(), program.Resources().stage, program.Resources().userDataBase, snapshot, partialThreads, exportMappings);
}

void DescriptorBindingBuilder::Populate(BindingAllocationResult& allocation, const ShaderInfo& info, IrShaderStage stage, std::uint32_t userDataBase, const ResourceSnapshot& snapshot, const std::array<std::uint32_t, 3>& partialThreads, std::span<const std::uint8_t> exportMappings) const {
    auto plan = Prepare(allocation.layout, info, stage, snapshot, exportMappings);
    const auto tables = ResourceMaterializer::ResolveImageTables(info, snapshot);
    Populate(allocation, allocation, plan, userDataBase, snapshot, partialThreads, &tables);
    allocation.specialization = std::move(plan.specialization);
}

bool BufferDescriptorPresent(const DescriptorValue& descriptor) {
    return descriptor.dwords[2] != 0u && (descriptor.dwords[0] != 0u || (descriptor.dwords[1] & 0xffffu) != 0u);
}

std::uint32_t BaseFormattedReadExtent(const BufferResource& buffer, std::uint32_t word3, const ResourceSnapshot& snapshot) {
    return bufferReadExtent(buffer, word3, snapshot);
}

BufferFields BufferSpecializationFields(const DescriptorValue& descriptor) {
    const auto stride = (descriptor.dwords[1] >> 16u) & 0x3fffu;
    const auto tail = (stride == 0u ? descriptor.dwords[2] : stride * descriptor.dwords[2]) & 3u;
    return {descriptor.dwords[1] & 0xffff0000u, descriptor.dwords[3], descriptor.dwords[0] & 3u, tail != 0u ? 1u : 0u, BufferDescriptorPresent(descriptor)};
}

namespace {

std::optional<std::uint32_t> volumeFilterState(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::uint32_t index) {
    bool samplesVolume = false;
    bool raisesLod = false;
    for (const auto& pair : info.sampledPairs) {
        if (pair.sampler != index) continue;
        const auto& image = info.images.at(pair.image);
        if (image.dimension != RdnaImageDimension::Dim3D) continue;
        samplesVolume = true;
        if (image.table != NoTable) {
            raisesLod = true;
            continue;
        }
        const auto& descriptor = snapshot.images.at(pair.image).dwords;
        raisesLod = raisesLod || ((descriptor[1] >> 8u) & 0xfffu) > ((descriptor[3] >> 12u) & 0xfu) * 256u;
    }
    if (!samplesVolume) return std::nullopt;
    const auto& words = snapshot.samplers.at(index).dwords;
    const auto magLinear = ((words[2] >> 20u) & 1u) != 0u;
    const auto minLinear = ((words[2] >> 22u) & 1u) != 0u;
    const auto sliceFilter = (words[2] >> 24u) & 3u;
    const bool nearest = sliceFilter == 1u && (magLinear || minLinear);
    const bool blend = sliceFilter == 2u && !(magLinear && minLinear);
    if (((words[0] >> 15u) & 1u) != 0u || (!nearest && !blend)) return 0u;
    const auto reduction = (words[0] >> 29u) & 3u;
    const auto mipFilter = (words[2] >> 26u) & 3u;
    auto state = nearest ? VolumeFilter::NearestSlice : VolumeFilter::BlendSlices;
    if (((words[0] >> 27u) & 1u) != 0u) state |= VolumeFilter::Truncate;
    if (((words[0] >> 6u) & 7u) <= 1u) state |= VolumeFilter::Periodic;
    if (reduction == 1u) state |= VolumeFilter::ReduceMin;
    if (reduction == 2u) state |= VolumeFilter::ReduceMax;
    if (raisesLod) return state;
    if (mipFilter == 0u || SamplerMaxLod(words[1]) == 0u) state |= VolumeFilter::HoldsBaseLevel;
    if (SamplerMinLod(words[1]) == 0u && (words[2] & 0x3fffu) == 0u) state |= VolumeFilter::LevelZeroReadsBaseLevel;
    return state;
}

}

DescriptorBindingPlan DescriptorBindingBuilder::Prepare(const IrBindingLayout& layout, const ShaderInfo& info, IrShaderStage stage, const ResourceSnapshot& snapshot, std::span<const std::uint8_t> exportMappings, bool registrationModules, bool fragmentDescriptorSet, bool shaderImageMinLod, std::span<const std::uint64_t> storageReadFormats, bool nullDescriptor, std::optional<std::uint8_t> quadPixelMask, bool renderScaled) const {
    try {
        auto plan = prepare(layout, info, stage, snapshot, exportMappings, registrationModules, fragmentDescriptorSet, shaderImageMinLod, storageReadFormats, true, registrationModules || nullDescriptor, quadPixelMask, renderScaled);
        for (const auto& binding : plan.bindings) {
            if (binding.descriptor.role != DescriptorRole::GuestSamplers) continue;
            for (const auto element : binding.samplerFilterElements) {
                const auto& words = snapshot.samplers.at(binding.resources.at(element)).dwords;
                static_cast<void>(PointFilteredSamplerWord(words[0], words[2]));
            }
        }
        return plan;
    } catch (const std::exception&) {
        return prepare(layout, info, stage, snapshot, exportMappings, registrationModules, fragmentDescriptorSet, shaderImageMinLod, storageReadFormats, false, false, quadPixelMask, renderScaled);
    }
}

DescriptorBindingPlan DescriptorBindingBuilder::prepare(const IrBindingLayout& layout, const ShaderInfo& info, IrShaderStage stage, const ResourceSnapshot& snapshot, std::span<const std::uint8_t> exportMappings, bool registrationModules, bool fragmentDescriptorSet, bool shaderImageMinLod, std::span<const std::uint64_t> storageReadFormats, bool nullFields, bool nullImageModes, std::optional<std::uint8_t> quadPixelMask, bool renderScaled) const {
    if (stage == IrShaderStage::Pixel && exportMappings.size() != 8u) fail("fragment runtime export mappings are missing");
    if (info.images.size() > ShaderInfo::MaxImages) fail("runtime image count exceeds the static capacity (" + std::to_string(info.images.size()) + " of " + std::to_string(ShaderInfo::MaxImages) + ")");
    DescriptorBindingPlan plan;
    const bool runtimeHeaps = registrationModules || (stage == IrShaderStage::Compute && layout.runtimeImageCount != 0u);
    if (layout.sampledImageStateCount > info.images.size()) fail("sampled image state does not match the resource plan");
    plan.sampledImageState.resize(layout.sampledImageStateCount);
    std::vector<std::uint32_t> imageModes(info.images.size());
    for (std::size_t index = 0; index < info.images.size(); ++index) {
        if (info.images[index].table == NoTable) imageModes[index] = DirectImageMode(info.images[index], snapshot.images.at(index), info.runtimeImageModes.at(index), nullImageModes);
    }
    const auto unnormalized = ProveUnnormalized(info, stage, snapshot, imageModes);
    std::vector<std::uint32_t> pointStates(info.samplers.size(), 0u);
    for (std::uint32_t index = 0; index < info.samplers.size(); ++index) {
        if (PointRoundSampled(info.samplers[index])) {
            const auto& sampler = info.samplers[index];
            auto state = sampler.table == NoTable ? PointRoundCoordState(sampler, snapshot.samplers.at(index)) : 0u;
            if (state != 0u && !PointRoundSingleLevel(info, snapshot, index)) state = 0u;
            if (state != 0u && PointRoundFixedLevel(info, snapshot, index)) state |= PipelineSpecialization::PointRoundCoordFixedLevel;
            pointStates[index] = state;
            plan.specialization.push_back({PipelineSpecialization::PointRoundCoordBase + index, state});
        }
        if (FoldsTexelOffsets(info.samplers[index])) plan.specialization.push_back({PipelineSpecialization::FoldOffsetBase + index, unnormalized.samplers[index] || unnormalized.anisotropicSamplers[index] ? 1u : 0u});
        if (SamplesBaseLevelIfUnnormalized(info.samplers[index])) plan.specialization.push_back({PipelineSpecialization::UnnormalizedBaseLevelBase + index, unnormalized.samplers[index] ? 1u : 0u});
        if (SamplesScaledIfUnnormalized(info.samplers[index], stage == IrShaderStage::Compute)) {
            const auto& words = snapshot.samplers[index].dwords;
            const auto mode = unnormalized.scaledSamplers[index] ? (((words[2] >> 20u) & 3u) == 0u ? 2u : 1u) : 0u;
            plan.specialization.push_back({PipelineSpecialization::UnnormalizedScaledBase + index, mode == 0u ? 0u : mode | ((words[1] & 0xfffu) << 2u) | (((words[1] >> 12u) & 0xfffu) << 14u)});
        }
        if (MirrorsIfUnnormalized(info.samplers[index])) {
            plan.specialization.push_back({PipelineSpecialization::MirrorUnnormalizedBase + index, unnormalized.coordinateControl[index] | (renderScaled && unnormalized.samplers[index] ? PipelineSpecialization::MirrorUnnormalizedNative : 0u)});
            plan.specialization.push_back({PipelineSpecialization::HalfBorderUnnormalizedBase + index, unnormalized.halfBorderAxes[index]});
        }
        if (ScalesIfUnnormalized(info.samplers[index])) plan.specialization.push_back({PipelineSpecialization::ScaleUnnormalizedBase + index, unnormalized.anisotropicSamplers[index] ? 1u : 0u});
        if (info.samplers[index].table != NoTable) continue;
        if (const auto filter = volumeFilterState(info, snapshot, index)) plan.specialization.push_back({PipelineSpecialization::VolumeFilterBase + index, *filter});
        if ((info.samplers[index].uses & SamplerUsePackedGather) != 0u) {
            const auto& words = snapshot.samplers.at(index).dwords;
            const bool border = std::ranges::any_of(info.sampledPairs, [&](const auto& pair) {
                if (pair.sampler != index || !pair.packedGather) return false;
                const auto dimension = info.images.at(pair.image).dimension;
                const bool rows = dimension != RdnaImageDimension::Dim1D && dimension != RdnaImageDimension::Dim1DArray;
                return (words[0] & 7u) == 6u || (rows && ((words[0] >> 3u) & 7u) == 6u) || (dimension == RdnaImageDimension::Dim3D && ((words[0] >> 6u) & 7u) >= 6u);
            });
            if (border && (words[3] >> 30u) == 3u) fail("a packed horizontal gather through a border color table is not implemented");
            plan.specialization.push_back({PipelineSpecialization::PackedGatherClampBase + index, words[0] & 0x1ffu});
        }
        const auto bias = unnormalized.samplers[index] || unnormalized.samplersIgnoreCoordinates[index] ? 0.0f : static_cast<float>(static_cast<std::int32_t>((snapshot.samplers.at(index).dwords[2] & 0x3fffu) ^ 0x2000u) - 0x2000) / 256.0f;
        const bool beyondThreshold = bias < -PipelineSpecialization::SamplerLodBiasShaderThreshold || bias > PipelineSpecialization::SamplerLodBiasShaderThreshold;
        if (beyondThreshold && (!AppliesLodBiasInShader(info.samplers[index]) || (info.samplers[index].uses & (SamplerUseQueryLod | SamplerUseAdjust)) != 0u)) fail("a guest sampler LOD bias beyond the sampler limit reaches a shader use that cannot apply it, which is not implemented");
        for (const auto& pair : info.sampledPairs) {
            if (beyondThreshold && pair.sampler == index && info.images.at(pair.image).cube) fail("a guest sampler LOD bias beyond the sampler limit on a cube image is not implemented");
        }
        if (AppliesLodBiasInShader(info.samplers[index])) plan.specialization.push_back({PipelineSpecialization::SamplerLodBiasBase + index, std::bit_cast<std::uint32_t>(bias)});
        if ((info.samplers[index].uses & (SamplerUseGatherLod | SamplerUseOffset)) != 0u && info.samplers[index].table == NoTable) {
            const auto& words = snapshot.samplers.at(index).dwords;
            const auto mipNone = ((words[2] >> 26u) & 3u) == 0u;
            const auto state = SamplerMinLod(words[1]) | (SamplerMaxLod(words[1]) << 12u) | ((words[0] & 0x3fu) << 24u) | (mipNone ? 1u << 30u : 0u);
            const auto bias = static_cast<float>(static_cast<std::int32_t>(((words[2] & 0x3fffu) ^ 0x2000u) - 0x2000u)) / 256.0f;
            plan.specialization.push_back({PipelineSpecialization::GatherLodBase + index, state});
            plan.specialization.push_back({PipelineSpecialization::GatherLodBiasBase + index, std::bit_cast<std::uint32_t>(bias)});
            const bool compared = std::ranges::any_of(info.sampledPairs, [&](const auto& pair) { return pair.sampler == index && info.images.at(pair.image).depthCompare; });
            plan.specialization.push_back({PipelineSpecialization::GatherBorderBase + index, (words[3] >> 30u) | (compared ? ((words[0] >> 12u) & 7u) << PipelineSpecialization::GatherCompareFunctionShift : 0u)});
        }
    }
    for (const auto& pair : info.sampledPairs) {
        if ((info.samplers.at(pair.sampler).uses & SamplerUseGatherLod) == 0u || info.images.at(pair.image).table != NoTable) continue;
        const auto& words = snapshot.images.at(pair.image).dwords;
        const auto minLod = (words[1] >> 8u) & 0xfffu;
        const auto base = ((words[3] >> 12u) & 0xfu) * 256u;
        const PipelineSpecializationConstant constant{PipelineSpecialization::GatherImageMinLodBase + pair.image, minLod > base ? minLod - base : 0u};
        if (std::ranges::find(plan.specialization, constant) == plan.specialization.end()) plan.specialization.push_back(constant);
        const auto width = (((words[1] >> 30u) & 0x3u) | ((words[2] & 0xfffu) << 2u)) + 1u;
        const auto height = ((words[2] >> 14u) & 0x3fffu) + 1u;
        const auto baseLevel = (words[3] >> 12u) & 0xfu;
        const auto lastLevel = (words[3] >> 16u) & 0xfu;
        const auto maxMip = (words[5] >> 4u) & 0xfu;
        const auto viewLast = baseLevel <= maxMip ? std::min(lastLevel, maxMip) : lastLevel;
        const auto levels = viewLast >= baseLevel ? viewLast - baseLevel + 1u : 1u;
        const auto baseWidth = std::max(width >> baseLevel, 1u);
        const auto baseHeight = std::max(height >> baseLevel, 1u);
        const PipelineSpecializationConstant shape{PipelineSpecialization::GatherImageShapeBase + pair.image, (levels - 1u) | ((baseWidth - 1u) << 4u) | ((baseHeight - 1u) << 18u)};
        if (std::ranges::find(plan.specialization, shape) == plan.specialization.end()) plan.specialization.push_back(shape);
    }
    std::vector<std::uint32_t> compareStates(info.images.size());
    for (std::uint32_t index = 0; index < info.images.size(); ++index) {
        const bool convertedSample = !info.images[index].srgbDecodeCompatible && index < info.runtimeImageModes.size() && std::ranges::any_of(info.runtimeImageModes.at(index), [](const ImageResource& mode) { return IsConvertedSampleTextureFormat(mode.conversionFormat); });
        if (info.images[index].volumeGather && !info.images[index].depthCompare) {
            if (convertedSample) fail("a 3D gather of a converted image is not implemented");
            compareStates[index] = ResourceMaterializer::VolumeGatherState(info, snapshot, index, info.runtimeImageModes.at(index).at(imageModes[index]));
            if (!registrationModules) plan.specialization.push_back({PipelineSpecialization::VolumeGatherBase + index, compareStates[index]});
            continue;
        }
        if (info.images[index].depthCompare && info.images[index].dimension == RdnaImageDimension::Dim3D) {
            compareStates[index] = ResourceMaterializer::VolumeCompareState(info, snapshot, index);
            if (!registrationModules) {
                plan.specialization.push_back({PipelineSpecialization::VolumeGatherBase + index, compareStates[index]});
                plan.specialization.push_back({PipelineSpecialization::CompareReferenceFormatBase + index, (snapshot.images.at(index).dwords[1] >> 20u) & 0x1ffu});
            }
            continue;
        }
        if (!info.images[index].depthCompare && !convertedSample) continue;
        const auto compare = compareStates[index] = ResourceMaterializer::EmulatedCompareState(info, snapshot, index);
        if (!registrationModules) {
            const auto format = (snapshot.images.at(index).dwords[1] >> 20u) & 0x1ffu;
            if (!plan.sampledImageState.empty() && info.images[index].table == NoTable) plan.sampledImageState.at(index) = format << RuntimeAbi::SampledImageFormatShift;
            else plan.specialization.push_back({PipelineSpecialization::CompareReferenceFormatBase + index, format});
        }
        const auto first = PipelineSpecialization::CompareBase + index * PipelineSpecialization::CompareWords;
        const std::array<std::uint32_t, 3> values{(compare & EmulatedCompare::Linear) != 0u, EmulatedCompare::AddressX(compare), EmulatedCompare::AddressY(compare)};
        for (std::uint32_t word = 0; word < values.size() && !registrationModules; ++word) plan.specialization.push_back({first + word, values[word]});
    }
    for (std::size_t index = 0; index < info.images.size(); ++index) {
        if (info.images[index].table != NoTable) continue;
        const auto& modes = info.runtimeImageModes.at(index);
        if (registrationModules && modes.size() > 1u) plan.specialization.push_back({PipelineSpecialization::ImageBase + static_cast<std::uint32_t>(index) * PipelineSpecialization::ImageWords, imageModes[index]});
    }
    for (std::uint32_t index = 0; index < info.buffers.size(); ++index) {
        const auto& descriptor = snapshot.buffers.at(index);
        if (descriptor.dwordCount != 4u) fail("buffer specialization requires four descriptor words");
        const auto& buffer = info.buffers[index];
        auto fields = BufferSpecializationFields(descriptor);
        if (!fields.present && (!nullFields || BufferFieldsRejection(buffer, fields) != nullptr)) fields = {};
        if (const auto* rejection = BufferFieldsRejection(buffer, fields)) fail(rejection);
        const auto misalignment = fields.misalignment;
        const bool compute = stage == IrShaderStage::Compute;
        const bool runtimeStride = PipelineSpecialization::RuntimeBufferStride(compute);
        const bool runtimeFormat = PipelineSpecialization::RuntimeBufferFormat(compute, buffer.descriptorFormatted || buffer.formattedReadMask != 0u, buffer.formatted, !buffer.written && !buffer.atomic);
        const bool runtimeAlignment = PipelineSpecialization::RuntimeBufferAlignment(compute, !buffer.written && !buffer.atomic);
        if (registrationModules && buffer.descriptorFormatted && !runtimeFormat) plan.specialization.push_back({PipelineSpecialization::BufferBase + index * PipelineSpecialization::BufferWords + 1u, fields.word3});
        if (registrationModules && !runtimeAlignment) plan.specialization.push_back({PipelineSpecialization::BufferBase + index * PipelineSpecialization::BufferWords + 2u, fields.tail});
        if (registrationModules && !runtimeAlignment) plan.specialization.push_back({PipelineSpecialization::BufferBase + index * PipelineSpecialization::BufferWords + 3u, misalignment});
        if (!registrationModules) {
            const auto first = PipelineSpecialization::BufferBase + index * PipelineSpecialization::BufferWords;
            if (!runtimeStride) plan.specialization.push_back({first, fields.word1});
            if (!runtimeFormat) plan.specialization.push_back({first + 1u, fields.word3});
            if (!runtimeAlignment) plan.specialization.push_back({first + 2u, fields.tail});
            if (!runtimeAlignment) plan.specialization.push_back({first + 3u, misalignment});
        }
    }
    for (std::uint32_t index = 0; index < info.images.size() && shaderImageMinLod; ++index) {
        if (info.images[index].table != NoTable) continue;
        const auto clamp = RelativeMinLod(snapshot.images.at(index).dwords)[0];
        const auto& mode = info.runtimeImageModes.at(index).at(imageModes[index]);
        const bool comparesColor = info.images[index].depthCompare && EmulatedCompare::IsConstantColorCompare(mode.dimension, mode.emulatedCompare);
        if (clamp != 0u && !comparesColor) RequireShaderMinLod(info, snapshot, index, mode, clamp);
    }
    for (std::uint32_t index = 0; index < info.images.size() && !registrationModules; ++index) {
        if (info.images[index].table != NoTable) continue;
        const auto& modes = info.runtimeImageModes.at(index);
        if (std::ranges::any_of(modes, [](const ImageResource& mode) { return mode.conversionFormat == FmaskExpansion; })) plan.specialization.push_back({PipelineSpecialization::FmaskFormatBase + index, modes.at(imageModes[index]).conversionFormat == FmaskExpansion ? (snapshot.images.at(index).dwords[1] >> 20u) & 0x1ffu : 0u});
        if (std::ranges::any_of(modes, [](const ImageResource& mode) { return mode.packed && mode.written && mode.byElements != 0u; })) plan.specialization.push_back({PipelineSpecialization::PackedStoreSwizzleModeBase + index, (snapshot.images.at(index).dwords[3] >> 20u) & 0x1fu});
        if (std::ranges::any_of(modes, ResourceMaterializer::DescriptorOnlyQuery)) {
            const auto words = ResourceMaterializer::DescriptorOnlyQuery(modes.at(imageModes[index])) ? snapshot.images.at(index).dwords : decltype(DescriptorValue::dwords){};
            const auto id = PipelineSpecialization::DescriptorQueryBase + 4u * index;
            plan.specialization.push_back({id, words[1] & 0xc00f0000u});
            plan.specialization.push_back({id + 1u, words[2] & 0x0fffcfffu});
            plan.specialization.push_back({id + 2u, words[4] & 0x1fff1fffu});
            plan.specialization.push_back({id + 3u, ResourceMaterializer::NullImageDescriptor(info.images[index], snapshot.images.at(index)) ? 0u : words[3] & 0xf00ff000u});
        }
        const auto first = PipelineSpecialization::ImageBase + index * PipelineSpecialization::ImageWords;
        if (!runtimeHeaps) plan.specialization.push_back({first, imageModes[index]});
        if (!runtimeHeaps && index >= plan.sampledImageState.size()) {
            for (std::uint32_t component = 0; component < 4u; ++component) plan.specialization.push_back({first + 1u + component, (snapshot.images.at(index).dwords[3] >> (component * 3u)) & 7u});
        }
        if (!info.images[index].depthBitsCompatible) {
            const auto texelFormat = (snapshot.images.at(index).dwords[1] >> 20u) & 0x1ffu;
            plan.specialization.push_back({PipelineSpecialization::D16TowardZeroBase + index, texelFormat == 22u || texelFormat == 64u || texelFormat == 74u || texelFormat == 77u ? 1u : 0u});
        }
        plan.specialization.push_back({PipelineSpecialization::CubeFaceLimitBase + index, ResourceMaterializer::ShortCubeFaceLimit(snapshot.images.at(index))});
        if (renderScaled) plan.specialization.push_back({PipelineSpecialization::GuestExtentBase + index, ScalableGuestExtent(snapshot.images.at(index).dwords)});
        const auto& words = snapshot.images.at(index).dwords;
        const auto clamp = RelativeMinLod(words)[0];
        bool pointRounded = false;
        for (const auto& pair : info.sampledPairs) {
            if (pair.image == index && pair.sampler < pointStates.size() && pointStates[pair.sampler] != 0u) {
                pointRounded = true;
                break;
            }
        }
        plan.specialization.push_back({PipelineSpecialization::MinLodBase + index,
                                       shaderImageMinLod || pointRounded ? std::bit_cast<std::uint32_t>(static_cast<float>(clamp) / 256.0f) : 0u});
        const auto storage = ResourceMaterializer::StorageReadImage(info, index);
        if (storage != NoTable) {
            const auto& descriptor = snapshot.images.at(index);
            const auto& written = info.runtimeImageModes.at(storage).at(imageModes[storage]);
            const bool enabled = ResourceMaterializer::StorageReadCandidate(written, modes.at(imageModes[index])) && descriptor == snapshot.images.at(storage) && (written.atomic64 ? (descriptor.dwords[3] & 0xfffu) == ShaderImageIdentitySwizzle : written.atomic ? StorageReadAtomicFormat(descriptor) : StorageReadFormat(storageReadFormats, descriptor));
            plan.specialization.push_back({PipelineSpecialization::StorageReadBase + index, enabled ? imageModes[storage] + 1u : 0u});
        }
        const auto& image = info.images[index];
        if (image.resourceClass != ImageResourceClass::Storage || !image.written) continue;
        const auto code = (snapshot.images.at(index).dwords[1] >> 20u) & 0x1ffu;
        plan.specialization.push_back({PipelineSpecialization::StoreChannelsBase + index, StoreChannelClass(code)});
        if (image.atomic) continue;
        const auto values = StoreQuantizeValues(code);
        const auto quantize = PipelineSpecialization::StoreQuantizeBase + index * PipelineSpecialization::StoreQuantizeWords;
        for (std::uint32_t word = 0; word < values.size(); ++word) plan.specialization.push_back({quantize + word, values[word]});
    }
    for (std::uint32_t target = 0; target < exportMappings.size() && !registrationModules; ++target) {
        for (std::uint32_t component = 0; component < 4u; ++component) plan.specialization.push_back({PipelineSpecialization::ExportBase + target * 4u + component, (exportMappings[target] >> (component * 2u)) & 3u});
    }
    std::vector<std::uint32_t> samplerModes(info.samplers.size(), 0u);
    std::vector<std::uint32_t> samplerIntegerModes(info.samplers.size(), 0u);
    std::vector<std::uint32_t> samplerFloatModes(info.samplers.size(), 0u);
    std::vector<std::uint32_t> directSamplerModes(info.samplers.size(), 0u);
    const auto samplerMode = [](const ImageResource& image) { return !image.constantSwizzle && (image.numericClass == IrTextureNumericClass::Uint || image.numericClass == IrTextureNumericClass::Sint || image.conversionFormat != IrBufferFormat::Invalid || image.depthBits) ? 2u : 1u; };
    const auto pairSampler = [&](std::uint32_t sampler, const ImageResource& image) {
        const auto mode = samplerMode(image);
        samplerModes.at(sampler) |= mode;
        (image.numericClass == IrTextureNumericClass::Uint || image.numericClass == IrTextureNumericClass::Sint ? samplerIntegerModes : samplerFloatModes).at(sampler) |= mode;
    };
    for (const auto& pair : info.sampledPairs) {
        const auto& image = info.images.at(pair.image);
        if (image.table == NoTable) {
            const auto mode = samplerMode(info.runtimeImageModes.at(pair.image).at(imageModes[pair.image]));
            pairSampler(pair.sampler, info.runtimeImageModes.at(pair.image).at(imageModes[pair.image]));
            directSamplerModes.at(pair.sampler) |= mode;
        } else {
            samplerModes.at(pair.sampler) |= 3u;
        }
    }
    for (std::uint32_t index = 0; index < info.images.size(); ++index) {
        if (info.images[index].table == NoTable) {
            const auto& mode = info.runtimeImageModes.at(index).at(imageModes[index]);
            const auto unset = UnsetFormatImageOnes(info.images[index], snapshot.images.at(index));
            const auto flags = unset != 0u ? unset : SampledImageFlags(info, snapshot, index, mode);
            auto overrides = flags & ~PipelineSpecialization::ImageNormalizedValues;
            if (ResourceMaterializer::IgnoresImageAtomics(info.images[index], snapshot.images.at(index)) || ResourceMaterializer::IgnoresImageReads(info.images[index], snapshot.images.at(index))) overrides |= PipelineSpecialization::ImageAtomicsIgnored;
            if (index >= plan.sampledImageState.size()) {
                plan.specialization.push_back({PipelineSpecialization::ImageComponentBase + index, overrides});
            } else {
                plan.sampledImageState.at(index) |= (snapshot.images.at(index).dwords[3] & 0xfffu) | (overrides << RuntimeAbi::SampledImageComponentShift);
            }
            plan.specialization.push_back({PipelineSpecialization::NormalizedImageBase + index, (flags & PipelineSpecialization::ImageNormalizedValues) != 0u ? 1u : 0u});
        }
        if (info.images[index].mipMode != ImageMipMode::DynamicStorage) continue;
        const auto word = snapshot.images.at(index).dwords[3];
        const auto first = (word >> 12u) & 0xfu;
        const auto last = (word >> 16u) & 0xfu;
        if (last < first || last - first >= RuntimeAbi::StorageMipSlots) fail("invalid dynamic storage mip range");
        if (!registrationModules) plan.specialization.push_back({PipelineSpecialization::MipCountBase + index, last - first + 1u});
    }
    plan.bindings.reserve(layout.descriptors.size());
    for (const auto& logical : layout.descriptors) {
        const bool imageHeap = ImageBindingResourceClass(logical.kind) != ImageResourceClass::None;
        const bool samplerHeap = logical.kind == DescriptorBindingKind::Samplers;
        IrDescriptorBinding compact{logical.kind, {}};
        std::vector<std::uint32_t> originals;
        std::vector<bool> inactive;
        std::uint32_t previous = UINT32_MAX;
        std::uint32_t mip = 0;
        for (std::uint32_t element = 0; element < logical.resources.size(); ++element) {
            const auto resource = logical.resources[element];
            bool active = true;
            if (imageHeap) {
                const auto& image = info.images.at(resource);
                if (image.table != NoTable) fail("an image table resource was placed in a typed heap");
                const auto& mode = info.runtimeImageModes.at(resource).at(imageModes[resource]);
                mip = previous == resource ? mip + 1u : 0u;
                previous = resource;
                {
                    const auto word = snapshot.images.at(resource).dwords[3];
                    active = DescriptorBindingForImage(mode) == logical.kind && !mode.constantSwizzle && !EmulatedCompare::IsConstantColorCompare(mode.dimension, mode.emulatedCompare) && !ResourceMaterializer::DescriptorOnlyQuery(mode) && (image.mipMode != ImageMipMode::DynamicStorage || mip <= ((word >> 16u) & 0xfu) - ((word >> 12u) & 0xfu));
                }
            } else if (samplerHeap) {
                active = (samplerModes.at(resource) & (1u << (element & 1u))) != 0u;
            }
            if ((imageHeap || samplerHeap) && !runtimeHeaps) plan.specialization.push_back({PipelineSpecialization::DescriptorIndex(static_cast<std::uint32_t>(logical.kind), element), active ? static_cast<std::uint32_t>(compact.resources.size()) : 0u});
            if (active || ((imageHeap || samplerHeap) && runtimeHeaps)) {
                compact.resources.push_back(resource);
                originals.push_back(element);
                inactive.push_back(!active);
            }
        }
        if ((imageHeap || samplerHeap) && !runtimeHeaps) plan.specialization.push_back({PipelineSpecialization::HeapCountBase + static_cast<std::uint32_t>(logical.kind), std::max(1u, static_cast<std::uint32_t>(compact.resources.size()))});
        if ((imageHeap || samplerHeap) && compact.resources.empty()) continue;
        PreparedDescriptorBinding entry{};
        auto& physical = entry.descriptor;
        physical.descriptorSet = fragmentDescriptorSet && stage == IrShaderStage::Pixel ? RuntimeAbi::FragmentDescriptorSet : RuntimeAbi::DescriptorSet;
        physical.binding = NativeBinding(stage, compact.kind);
        physical.count = compact.resources.empty() ? 1u : static_cast<std::uint32_t>(compact.resources.size());
        physical.kind = DescriptorKindForBinding(compact.kind);
        physical.role = RoleFor(compact.kind);
        if (physical.role == DescriptorRole::GuestBuffers) {
            for (const auto resource : compact.resources) {
                const auto& buffer = info.buffers.at(resource);
                const auto& descriptor = snapshot.buffers.at(resource);
                if (buffer.ignoresPrevious && !GcnGuestShaders() && ((descriptor.dwords[3] >> 30u) & 3u) == 2u) fail("buffer descriptor uses an unsupported type for a load that does not keep its destination");
                physical.bufferAtomic.push_back(buffer.atomic);
                physical.bufferWritten.push_back(buffer.written || buffer.atomic);
                physical.bufferRead.push_back(buffer.read);
                physical.bufferExtent.push_back(buffer.maxByteExtent);
                physical.bufferReadBound.push_back(buffer.dynamicAccess || buffer.written || buffer.atomic ? 0u : buffer.staticReadExtent);
                physical.bufferReadExtent.push_back(BaseFormattedReadExtent(buffer, BufferSpecializationFields(snapshot.buffers.at(resource)).word3, snapshot));
                if (buffer.written || buffer.atomic) ++entry.writtenBuffers;
                else ++entry.readOnlyBuffers;
            }
        } else if (physical.role == DescriptorRole::GuestImages) {
            const auto& modes = info.runtimeImageModes.at(compact.resources.front());
            const auto shape = std::ranges::find_if(modes, [&](const ImageResource& mode) { return DescriptorBindingForImage(mode) == compact.kind; });
            if (shape == modes.end()) fail("runtime image heap has no static image type");
            physical.imageShape = ImageShapeForResource(*shape);
            for (std::size_t element = 0; element < compact.resources.size(); ++element) {
                const auto resource = compact.resources[element];
                const auto& image = info.images.at(resource);
                const auto& mode = info.runtimeImageModes.at(resource).at(imageModes[resource]);
                entry.identityImageSwizzle.push_back(mode.conversionFormat != IrBufferFormat::Invalid || mode.depthBits || image.packed || image.byElements != 0u);
                physical.imageWritten.push_back(image.written || image.atomic);
                physical.imageDepthCompare.push_back(mode.depthCompare);
                physical.imageAtomic.push_back(image.atomic && NarrowImageAtomicBits(mode) == 0u);
                physical.imageUnnormalized.push_back(unnormalized.images.at(resource));
                physical.imageUnnormalizedBaseLevel.push_back(unnormalized.imagesAtBaseLevel.at(resource));
                physical.imageUnnormalizedScaled.push_back(unnormalized.imagesScaled.at(resource));
                physical.imageSamplers.push_back(0u);
                physical.imageAtomic64.push_back(image.atomic64);
                physical.imageOverwrites.push_back(image.overwrite);
                physical.imageMips.push_back(element != 0 && compact.resources[element - 1] == resource ? physical.imageMips.back() + 1u : 0u);
            }
        } else if (physical.role == DescriptorRole::GuestSamplers) {
            for (std::uint32_t element = 0; element < compact.resources.size(); ++element) {
                const auto resource = compact.resources[element];
                bool compare = false;
                for (const auto& pair : info.sampledPairs) if (pair.sampler == resource) compare |= info.images.at(pair.image).depthCompare && compareStates.at(pair.image) == 0u;
                const bool live = !inactive[element];
                physical.samplerDepthCompare.push_back(live && compare);
                physical.samplerUnnormalized.push_back(live && unnormalized.samplers.at(resource));
                physical.samplerScaledUnnormalized.push_back(live && unnormalized.scaledSamplers.at(resource));
                physical.samplerCoordinatesIgnored.push_back(live && unnormalized.samplersIgnoreCoordinates.at(resource));
                physical.samplerAnisotropyScaled.push_back(live && unnormalized.anisotropicSamplers.at(resource));
                const auto mode = 1u << (originals[element] & 1u);
                physical.samplerIntegerBorder.push_back(live && (samplerIntegerModes.at(resource) & mode) != 0u && (samplerFloatModes.at(resource) & mode) == 0u);
                if (live && (info.samplers.at(resource).uses & SamplerUseGather) != 0u) entry.samplerGatherElements.push_back(element);
                if (live && info.samplers.at(resource).table == NoTable && SamplesOnlyLines(info, snapshot, resource)) entry.samplerLineElements.push_back(element);
                const auto& words = snapshot.samplers.at(resource).dwords;
                const bool tablePointOnly = (directSamplerModes.at(resource) & 2u) == 0u;
                if ((originals[element] & 1u) != 0u && !inactive[element] && !(tablePointOnly && ReducesBetweenTexels(words[0], words[2]))) entry.samplerFilterElements.push_back(element);
            }
        } else if (physical.role == DescriptorRole::ShaderData && layout.UsesPushData()) {
            fail("DescriptorBindingBuilder::Populate shader-data binding must not exist when push data is used");
        }
        plan.storageData |= physical.role == DescriptorRole::ShaderData;
        entry.resources = std::move(compact.resources);
        if (runtimeHeaps && (imageHeap || samplerHeap)) entry.inactive = std::move(inactive);
        plan.bindings.push_back(std::move(entry));
    }
    for (std::uint32_t resource = 0; resource < info.images.size() && runtimeHeaps && layout.runtimeImageCount != 0u; ++resource) {
        if (info.images[resource].table != NoTable) continue;
        if (resource >= layout.runtimeImageCount) fail("runtime image metadata exceeds compact layout");
        const auto& descriptor = snapshot.images.at(resource);
        RuntimeAbi::ResourceMetadata metadata{};
        if (descriptor.dwordCount != metadata.descriptor.size()) fail("invalid runtime image descriptor width");
        metadata.elementCount = 1u;
        if (imageModes[resource] > RuntimeAbi::ImageModeMask) fail("runtime image mode exceeds its metadata field");
        metadata.flags = imageModes[resource] << 1u | (registrationModules ? (compareStates[resource] & RuntimeAbi::CompareStateMask) << RuntimeAbi::CompareStateShift : 0u);
        if (ResourceMaterializer::NullImageDescriptor(info.images[resource], descriptor)) metadata.flags |= 1u;
        plan.imageMetadata.push_back({resource, layout.ImageMetadataDword() + resource * static_cast<std::uint32_t>(sizeof(metadata) / sizeof(std::uint32_t)), metadata});
    }
    const auto maskDwords = quadPixelMask ? RuntimeAbi::StateQuadPixelMaskDwords : 0u;
    if (stage == IrShaderStage::Pixel && layout.runtimeStateDwords != maskDwords && layout.runtimeStateDwords != RuntimeAbi::StateDwords + maskDwords) fail("the quad pixel mask does not match its shader data layout");
    plan.runtimeState.assign(layout.runtimeStateDwords, 0u);
    if (layout.runtimeStateDwords >= RuntimeAbi::StateDwords) {
        for (std::uint32_t target = 0; target < exportMappings.size(); ++target) plan.runtimeState.at(RuntimeAbi::StateExportMappings + target / 4u) |= static_cast<std::uint32_t>(exportMappings[target]) << (target % 4u * 8u);
    }
    if (quadPixelMask) plan.runtimeState.back() = *quadPixelMask;
    std::vector<std::uint64_t> samplerMasks(info.samplers.size());
    for (const auto& binding : plan.bindings) {
        if (binding.descriptor.role != DescriptorRole::GuestSamplers) continue;
        if (binding.resources.size() > std::numeric_limits<std::uint64_t>::digits) fail("prepared sampler mask capacity exceeded");
        for (std::uint32_t element = 0; element < binding.resources.size(); ++element) {
            if (binding.inactive.empty() || !binding.inactive[element]) samplerMasks.at(binding.resources[element]) |= std::uint64_t{1} << element;
        }
    }
    for (auto& binding : plan.bindings) {
        if (binding.descriptor.role != DescriptorRole::GuestImages) continue;
        for (std::size_t element = 0; element < binding.resources.size(); ++element) {
            const auto resource = binding.resources[element];
            for (const auto& pair : info.sampledPairs) {
                if (pair.image == resource) binding.descriptor.imageSamplers[element] |= samplerMasks.at(pair.sampler);
            }
        }
    }
    for (auto& binding : plan.bindings) {
        if (binding.descriptor.role == DescriptorRole::ImageTable || binding.descriptor.role == DescriptorRole::ImageStorageTable) binding.tableSamplerMasks = samplerMasks;
    }
    return plan;
}

DescriptorBindingPlan DescriptorBindingBuilder::Select(const DescriptorBindingPlan& plan, std::span<const std::uint32_t> bindings) const {
    DescriptorBindingPlan selected;
    std::set<std::uint32_t> remaining(bindings.begin(), bindings.end());
    selected.bindings.reserve(remaining.size());
    for (const auto& binding : plan.bindings) {
        if (remaining.erase(binding.descriptor.binding) == 0u) continue;
        selected.storageData |= binding.descriptor.role == DescriptorRole::ShaderData;
        selected.bindings.push_back(binding);
    }
    if (!remaining.empty()) fail("specialized module bindings disagree with the prepared plan");
    const bool hasSamplers = std::any_of(selected.bindings.begin(), selected.bindings.end(), [](const auto& binding) { return binding.descriptor.role == DescriptorRole::GuestSamplers; });
    if (!hasSamplers) {
        for (auto& binding : selected.bindings) {
            std::fill(binding.descriptor.imageSamplers.begin(), binding.descriptor.imageSamplers.end(), 0u);
            binding.tableSamplerMasks.clear();
        }
    }
    selected.imageMetadata = plan.imageMetadata;
    selected.runtimeState = plan.runtimeState;
    selected.sampledImageState = plan.sampledImageState;
    return selected;
}

void DescriptorBindingBuilder::Populate(BindingAllocationResult& allocation, const CompiledBindingLayout& compiled, const DescriptorBindingPlan& plan, std::uint32_t userDataBase, const ResourceSnapshot& snapshot, const std::array<std::uint32_t, 3>& partialThreads, const ResolvedImageTables* tables) const {
    const auto& layout = compiled.layout;
    const bool needsShaderData = layout.UsesPushData() || plan.storageData;
    auto shaderData = needsShaderData ? ShaderDataDwordsFor(layout, userDataBase, snapshot, partialThreads, plan) : std::vector<std::uint32_t>{};
    allocation.shaderDataUserWords.clear();
    if (needsShaderData) {
        allocation.shaderDataUserWords.reserve(layout.userDataRegisters.size());
        for (const auto reg : layout.userDataRegisters) allocation.shaderDataUserWords.push_back(reg - userDataBase);
    }
    std::vector<DescriptorBinding> bindings;
    bindings.reserve(plan.bindings.size());
    std::size_t writtenHere = 0;
    std::size_t readOnlyHere = 0;
    for (const auto& entry : plan.bindings) {
        auto physical = entry.descriptor;
        switch (physical.role) {
        case DescriptorRole::GuestBuffers:
            physical.guestDescriptor = GuestBuffersDescriptor(entry.resources, snapshot);
            writtenHere += entry.writtenBuffers;
            readOnlyHere += entry.readOnlyBuffers;
            break;
        case DescriptorRole::GuestImages:
            physical.guestDescriptor.reserve(entry.resources.size() * 8u);
            for (std::size_t element = 0; element < entry.resources.size(); ++element) {
                const auto& descriptor = snapshot.images.at(entry.resources[element]);
                if (descriptor.dwordCount != 8u) fail("invalid runtime image descriptor width");
                if (!entry.inactive.empty() && entry.inactive[element]) {
                    physical.guestDescriptor.insert(physical.guestDescriptor.end(), 8u, 0u);
                    continue;
                }
                const auto offset = physical.guestDescriptor.size();
                physical.guestDescriptor.insert(physical.guestDescriptor.end(), descriptor.dwords.begin(), descriptor.dwords.begin() + 8);
                if (entry.identityImageSwizzle[element]) physical.guestDescriptor[offset + 3u] = (physical.guestDescriptor[offset + 3u] & ~0xfffu) | ShaderImageIdentitySwizzle;
            }
            break;
        case DescriptorRole::GuestSamplers:
            physical.guestDescriptor = GuestSamplersDescriptor(entry.resources, snapshot);
            for (std::size_t element = 0; element < entry.inactive.size(); ++element) {
                if (entry.inactive[element]) std::fill_n(physical.guestDescriptor.begin() + static_cast<std::ptrdiff_t>(element * 4u), 4u, 0u);
            }
            for (const auto element : entry.samplerLineElements) {
                auto& addressing = physical.guestDescriptor.at(element * 4u);
                addressing = LineSamplerWord(addressing);
            }
            for (const auto element : entry.samplerFilterElements) {
                auto& filter = physical.guestDescriptor.at(element * 4u + 2u);
                filter = PointFilteredSamplerWord(physical.guestDescriptor.at(element * 4u), filter);
            }
            for (const auto element : entry.samplerGatherElements) {
                auto& word = physical.guestDescriptor.at(element * 4u);
                word = BorderKeepingSamplerWord(word);
            }
            break;
        case DescriptorRole::ImageTable:
        case DescriptorRole::ImageStorageTable:
            if (tables == nullptr) fail("DescriptorBindingBuilder::Populate image table elements were not resolved");
            physical.guestDescriptor.reserve(tables->elements.size() * 8u);
            physical.imageShapes.reserve(physical.imageShapes.size() + tables->elements.size());
            physical.imageDepthCompare.reserve(physical.imageDepthCompare.size() + tables->elements.size());
            physical.imageWritten.reserve(physical.imageWritten.size() + tables->elements.size());
            physical.imageAtomic.reserve(physical.imageAtomic.size() + tables->elements.size());
            physical.imageAtomic64.reserve(physical.imageAtomic64.size() + tables->elements.size());
            physical.imageUintStorage.reserve(physical.imageUintStorage.size() + tables->elements.size());
            physical.imageSamplers.reserve(physical.imageSamplers.size() + tables->elements.size());
            for (const auto& element : tables->elements) {
                physical.guestDescriptor.insert(physical.guestDescriptor.end(), element.words.begin(), element.words.end());
                ImageResource shape;
                shape.dimension = element.dimension;
                physical.imageShapes.push_back(ImageShapeForResource(shape));
                physical.imageDepthCompare.push_back(element.depthCompare);
                physical.imageWritten.push_back(ImageBindingResourceClass(element.kind) == ImageResourceClass::Storage);
                physical.imageAtomic.push_back(element.atomic);
                physical.imageAtomic64.push_back(element.atomic64);
                physical.imageUintStorage.push_back(ImageBindingResourceClass(element.kind) == ImageResourceClass::Storage && RuntimeAbi::UintStorageImageBinding(static_cast<std::uint32_t>(element.kind)));
                std::uint64_t samplers = 0;
                element.samplers.ForEach([&](std::uint32_t sampler) {
                    if (sampler < entry.tableSamplerMasks.size()) samplers |= entry.tableSamplerMasks[sampler];
                });
                physical.imageSamplers.push_back(samplers);
            }
            physical.count = static_cast<std::uint32_t>(tables->elements.size());
            break;
        case DescriptorRole::SamplerTable:
            if (tables == nullptr) fail("DescriptorBindingBuilder::Populate sampler table elements were not resolved");
            physical.guestDescriptor.reserve(tables->samplers.size() * 4u);
            physical.samplerDepthCompare.reserve(physical.samplerDepthCompare.size() + tables->samplers.size());
            physical.samplerIntegerBorder.reserve(physical.samplerIntegerBorder.size() + tables->samplers.size());
            for (const auto& element : tables->samplers) {
                const auto first = physical.guestDescriptor.size();
                physical.guestDescriptor.insert(physical.guestDescriptor.end(), element.words.begin(), element.words.end());
                if (element.point) physical.guestDescriptor[first + 2u] = PointFilteredSamplerWord(physical.guestDescriptor[first], physical.guestDescriptor[first + 2u]);
                physical.samplerDepthCompare.push_back(element.compare);
                physical.samplerIntegerBorder.push_back(element.integerBorder);
            }
            physical.count = static_cast<std::uint32_t>(tables->samplers.size());
            break;
        case DescriptorRole::ImageTableMap:
            if (tables == nullptr || tables->map.empty()) fail("DescriptorBindingBuilder::Populate image table map was not resolved");
            physical.guestDescriptor = tables->map;
            break;
        case DescriptorRole::FlattenedSrt:
            if (snapshot.flattenedSrt.empty()) {
                fail("DescriptorBindingBuilder::Populate flattened SRT snapshot is empty");
            }
            physical.guestDescriptor = snapshot.flattenedSrt;
            break;
        case DescriptorRole::ShaderData:
            physical.guestDescriptor = std::move(shaderData);
            break;
        case DescriptorRole::Gds:
        case DescriptorRole::BdaPagetable:
        case DescriptorRole::FaultBuffer:
            break;
        }

        if (physical.role == DescriptorRole::GuestBuffers || physical.role == DescriptorRole::GuestImages || physical.role == DescriptorRole::GuestSamplers) {
            if (physical.count == 0u || physical.guestDescriptor.size() % physical.count != 0u) {
                fail("DescriptorBindingBuilder::Populate guest descriptor size is not a multiple of the binding count");
            }
        }

        bindings.push_back(std::move(physical));
    }

    if (bufferWrittenTraceEnabled()) {
        // Cumulative counts include every Populate of the process (the replay tool populates
        // each program twice), so the per-call counts are the ones to sum per program.
        const auto written = bufferWrittenCounts.written.fetch_add(writtenHere) + writtenHere;
        const auto readOnly = bufferWrittenCounts.readOnly.fetch_add(readOnlyHere) + readOnlyHere;
        std::fprintf(stderr, "[bindings] guest buffer elements: %zu written, %zu read-only (total so far: %llu / %llu)\n", writtenHere, readOnlyHere, written, readOnly);
    }
    allocation.bindings = std::move(bindings);
    allocation.pushConstants.clear();
    if (layout.UsesPushData()) {
        allocation.pushConstants.resize(static_cast<std::size_t>(shaderData.size()) * sizeof(std::uint32_t));
        std::memcpy(allocation.pushConstants.data(), shaderData.data(), allocation.pushConstants.size());
    }
}

}
