#include "Optimization/ResourceMaterializer.hpp"
#include "Optimization/SrtWalker/SrtFlatSlotClasses.hpp"
#include "Optimization/SrtWalker/SrtEvaluator.hpp"
#include "Optimization/SrtWalker/SrtInstructionPredicates.hpp"
#include "Optimization/ShaderStageInputInfo.hpp"
#include "RdnaDecoder/RdnaDescriptorFormat.hpp"
#include "RdnaDecoder/RdnaImageOpDecoder.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "RdnaDecoder/DiagnosticSink.hpp"
#include "SpirvBackend/SpirvBufferFormat.hpp"
#include "IntermediateRepresentation/IdMap.hpp"
#include "ThreadOwned.hpp"
#include "ImageTableAbi.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <memory_resource>
#include <mutex>
#include <optional>
#include <set>
#include <shared_mutex>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ShaderRecompiler {

namespace {

using ImageTableAbi::PoisonReason;

std::atomic<std::uint64_t> specializationNanoseconds{0};
std::atomic<std::uint64_t> evaluateNanoseconds{0};
std::atomic<std::uint64_t> materializeNanoseconds{0};

bool MaterializeProfiled() {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    return profile;
}

struct DecodedImage {
    IrTextureNumericClass numericClass = IrTextureNumericClass::Unsupported;
    RdnaImageDimension dimension = RdnaImageDimension::Unknown;
    std::uint32_t mipCount = 1;
    IrBufferFormat conversionFormat = IrBufferFormat::Invalid;
    std::uint32_t shaderSwizzle = ShaderImageIdentitySwizzle;
    bool cube = false;
    bool fmask = false;
    bool depthBits = false;
    bool depthUnorm16 = false;
    bool remappedDepth1D = false;
    IrBufferFormat packedFormat = IrBufferFormat::Invalid;
    bool srgbDecode = false;
    bool layerRows = false;
    std::uint32_t byTexelBytes = 0;
};

ShaderBufferResource decodeBufferDescriptor(const DescriptorValue& value) {
    if (value.dwordCount != 4u) {
        throw std::runtime_error("buffer descriptor has an invalid width");
    }
    ShaderBufferResource result;
    for (std::uint32_t i = 0; i < 4u; i++) {
        result.fields[i] = value.dwords[i];
    }
    if (GcnGuestShaders()) result.fields[1] &= GcnBufferWord1Mask;
    return result;
}

bool plainReadFlags(const ImageResource& mode) {
    const bool multisampled = mode.dimension == RdnaImageDimension::Dim2DMsaa || mode.dimension == RdnaImageDimension::Dim2DMsaaArray;
    return !multisampled && !mode.constantSwizzle && mode.packedFormat == IrBufferFormat::Invalid && !mode.depthBits && !mode.depthUnorm16 && !mode.srgbDecode && !mode.cube && !mode.layerRows && (mode.emulatedCompare & EmulatedCompare::Enabled) == 0u;
}

bool rawSintFormat(IrBufferFormat format) {
    switch (format) {
        case IrBufferFormat::Format8_8SInt: case IrBufferFormat::Format8_8_8_8SInt:
        case IrBufferFormat::Format16SInt: case IrBufferFormat::Format16_16SInt: case IrBufferFormat::Format16_16_16_16SInt:
        case IrBufferFormat::Format32SInt: case IrBufferFormat::Format32_32SInt: case IrBufferFormat::Format32_32_32_32SInt:
            return true;
        default:
            return false;
    }
}

bool rawFloat16Format(IrBufferFormat format) {
    return format == IrBufferFormat::Format16Float || format == IrBufferFormat::Format16_16Float || format == IrBufferFormat::Format16_16_16_16Float;
}

bool packedFloatFormat(IrBufferFormat format) {
    return format == IrBufferFormat::Format11_11_10Float || format == IrBufferFormat::Format10_11_11Float;
}

bool nullImageDescriptor(const DescriptorValue& descriptor) {
    return descriptor.dwords[0] == 0u && (descriptor.dwords[1] & 0xffu) == 0u;
}

bool imageFormatUnset(const DescriptorValue& descriptor) {
    const auto format = (descriptor.dwords[1] >> 20u) & 0x1ffu;
    return format == 0u || format == 0x1ffu;
}

ImageType rawImageType(const DescriptorValue& descriptor) {
    return static_cast<ImageType>((descriptor.dwords[3] >> 28u) & 0xfu);
}

bool unboundTableSlot(const ImageResource& image, const DescriptorValue& descriptor) {
    return image.table != NoTable && image.resourceClass == ImageResourceClass::Sampled && image.read && !image.written && !image.atomic && descriptor.dwordCount == 8u && (descriptor.availableDwordMask & 0xffu) == 0xffu && std::all_of(descriptor.dwords.begin(), descriptor.dwords.begin() + 8, [](std::uint32_t word) { return word == 0xffffffffu; });
}

bool nullImageDescriptor(const ImageResource& image, const DescriptorValue& descriptor) {
    if (nullImageDescriptor(descriptor) || unboundTableSlot(image, descriptor)) return true;
    const auto type = rawImageType(descriptor);
    if (image.table == NoTable && image.resourceClass == ImageResourceClass::Sampled && image.read && !image.written && !image.atomic && type >= ImageType::Color1D && type <= ImageType::Color2DMsaa && imageFormatUnset(descriptor)) return true;
    return static_cast<std::uint32_t>(type) <= 1u && image.table == NoTable && (image.read || image.written) && (!image.atomic || !GcnGuestShaders());
}

bool gcnUnboundSampledImage(const ImageResource& image, const DescriptorValue& descriptor) {
    if (image.resourceClass != ImageResourceClass::Sampled || !image.read || image.written || image.atomic) return false;
    if (((descriptor.dwords[1] >> 20u) & 0x3fu) != 0u) return false;
    for (std::uint32_t shift = 0u; shift < 12u; shift += 3u) {
        if (((descriptor.dwords[3] >> shift) & 7u) == 1u) return false;
    }
    return true;
}

IrBufferFormat rawImageFormat(const DescriptorValue& descriptor) {
    return static_cast<IrBufferFormat>((descriptor.dwords[1] >> 20u) & 0x1ffu);
}

std::uint32_t descriptorImageSwizzle(const DescriptorValue& descriptor) {
    return descriptor.dwords[3] & 0xfffu;
}

bool descriptorIsCube(const DescriptorValue& descriptor) {
    return rawImageType(descriptor) == ImageType::Cube;
}

bool descriptorIsShortCube(const DescriptorValue& descriptor) {
    const auto depth = descriptor.dwords[4] & 0x1fffu;
    const auto baseArray = (descriptor.dwords[4] >> 16u) & 0x1fffu;
    return descriptorIsCube(descriptor) && descriptor.dwordCount == 8u && baseArray < depth && depth - baseArray < 5u;
}

bool oneFragmentImage(const DescriptorValue& descriptor) {
    const auto type = rawImageType(descriptor);
    if (type != ImageType::Color2DMsaa && type != ImageType::Color2DMsaaArray) return false;
    const auto baseLevel = (descriptor.dwords[3] >> 12u) & 0xfu;
    const auto fragments = (descriptor.dwords[3] >> 16u) & 0xfu;
    const auto maxMip = descriptor.dwordCount == 8u ? (descriptor.dwords[5] >> 4u) & 0xfu : 0u;
    return baseLevel == 0u && fragments == 0u && maxMip == 0u;
}

bool multisampledImage(const DescriptorValue& descriptor) {
    const auto type = rawImageType(descriptor);
    return (type == ImageType::Color2DMsaa || type == ImageType::Color2DMsaaArray) && !oneFragmentImage(descriptor);
}

std::uint32_t alphaSelectsAsRed(std::uint32_t swizzle) {
    for (std::uint32_t shift = 0u; shift < 12u; shift += 3u) {
        if (((swizzle >> shift) & 7u) == 7u) swizzle ^= 3u << shift;
    }
    return swizzle;
}

bool multisampledDimension(RdnaImageDimension dimension) {
    return dimension == RdnaImageDimension::Dim2DMsaa || dimension == RdnaImageDimension::Dim2DMsaaArray;
}

RdnaImageDimension descriptorDimension(const DescriptorValue& descriptor, RdnaImageDimension requested) {
    const bool wantArray = requested == RdnaImageDimension::Dim1DArray || requested == RdnaImageDimension::Dim2DArray || requested == RdnaImageDimension::Dim2DMsaaArray;
    if (oneFragmentImage(descriptor) && !multisampledDimension(requested)) return rawImageType(descriptor) == ImageType::Color2DMsaaArray && wantArray ? RdnaImageDimension::Dim2DArray : RdnaImageDimension::Dim2D;
    switch (rawImageType(descriptor)) {
        case ImageType::Color1D:
            return RdnaImageDimension::Dim1D;
        case ImageType::Color1DArray:
            return wantArray ? RdnaImageDimension::Dim1DArray : RdnaImageDimension::Dim1D;
        case ImageType::Color3D:
            return RdnaImageDimension::Dim3D;
        case ImageType::Cube:
            return RdnaImageDimension::Dim2DArray;
        case ImageType::Color2DArray:
            return wantArray || requested == RdnaImageDimension::Dim3D ? RdnaImageDimension::Dim2DArray : RdnaImageDimension::Dim2D;
        case ImageType::Color2DMsaaArray:
            return wantArray ? RdnaImageDimension::Dim2DMsaaArray : RdnaImageDimension::Dim2DMsaa;
        case ImageType::Color2D:
            return RdnaImageDimension::Dim2D;
        case ImageType::Color2DMsaa:
            return RdnaImageDimension::Dim2DMsaa;
        default:
            throw std::runtime_error("image descriptor has an unsupported type");
    }
}

bool multisamplePlaneRead(const ImageResource& image) {
    return image.dimension == RdnaImageDimension::Dim2D && image.resourceClass == ImageResourceClass::Sampled && image.table == NoTable && !image.depthCompare && !image.r128 && image.cubeFaceCompatible && !image.gathered;
}

DescriptorValue gcnTableImageWords(DescriptorValue descriptor, bool gcn) {
    if (!gcn || (descriptor.availableDwordMask & (1u << 3u)) == 0u) return descriptor;
    if ((descriptor.availableDwordMask & 0x3eu) != 0x3eu) {
        descriptor.availableDwordMask = 0u;
        return descriptor;
    }
    const auto words = GcnImageWords(std::span<const std::uint32_t, 8>(descriptor.dwords.data(), 8u));
    std::copy(words.begin(), words.end(), descriptor.dwords.begin());
    return descriptor;
}

bool nativeLineCompareRemap(const ImageResource& image) {
    return image.depthCompare && !image.remappedDepth1D && image.dimension == RdnaImageDimension::Dim2D && image.resourceClass == ImageResourceClass::Sampled && image.table == NoTable && image.flatLineCompatible && image.depthBitsCompatible && !image.r128 && !image.packed && image.byElements == 0u;
}

bool volumeCompare(const ImageResource& image) {
    return image.depthCompare && image.dimension == RdnaImageDimension::Dim3D;
}

bool volumeLineCompareRemap(const ImageResource& image) {
    return volumeCompare(image) && image.table == NoTable && !image.gathered && (image.emulatedCompare & EmulatedCompare::NativeOffsetUnsupported) == 0u;
}

bool undefinedImageWords(const DescriptorValue& descriptor) {
    const auto type = static_cast<std::uint32_t>(rawImageType(descriptor));
    return !nullImageDescriptor(descriptor) && type >= 2u && (type < static_cast<std::uint32_t>(ImageType::Color1D) || !IsDefinedImageFormat(rawImageFormat(descriptor)));
}

bool validImageDescriptor(const DescriptorValue& descriptor, bool r128) {
    const auto type = rawImageType(descriptor);
    const auto format = rawImageFormat(descriptor);
    if (type < ImageType::Color1D || !IsDefinedImageFormat(format)) {
        return false;
    }
    if (r128 && type != ImageType::Color1D && type != ImageType::Color2D && type != ImageType::Color2DMsaa) {
        return false;
    }
    if (type == ImageType::Color2DMsaa || type == ImageType::Color2DMsaaArray) {
        const auto baseLevel = (descriptor.dwords[3] >> 12u) & 0xfu;
        const auto fragments = (descriptor.dwords[3] >> 16u) & 0xfu;
        const auto maxMip = (descriptor.dwords[5] >> 4u) & 0xfu;
        return oneFragmentImage(descriptor) || (baseLevel == 0u && fragments >= 1u && fragments <= 3u && (r128 || maxMip == fragments));
    }
    return true;
}

bool queryableImageDescriptor(const DescriptorValue& descriptor, bool r128) {
    if (!validImageDescriptor(descriptor, r128)) return false;
    const auto type = rawImageType(descriptor);
    const bool layered = type == ImageType::Cube || type == ImageType::Color1DArray || type == ImageType::Color2DArray || type == ImageType::Color2DMsaaArray;
    if (layered && (descriptor.dwords[4] & 0x1fffu) < ((descriptor.dwords[4] >> 16u) & 0x1fffu)) return false;
    return ((descriptor.dwords[3] >> 12u) & 0xfu) <= ((descriptor.dwords[3] >> 16u) & 0xfu);
}

bool minLodHidesLevel(const DescriptorValue& descriptor) {
    const auto type = rawImageType(descriptor);
    const auto firstLevel = type == ImageType::Color2DMsaa || type == ImageType::Color2DMsaaArray ? 0u : (descriptor.dwords[3] >> 12u) & 0xfu;
    return ((descriptor.dwords[1] >> 16u) & 0xfu) > firstLevel;
}

std::uint32_t storageMipCount(const ImageResource& base, const DescriptorValue& descriptor) {
    if (base.mipMode != ImageMipMode::DynamicStorage || nullImageDescriptor(base, descriptor)) {
        return 1u;
    }
    const auto mipBase = (descriptor.dwords[3] >> 12u) & 0xfu;
    const auto mipLast = (descriptor.dwords[3] >> 16u) & 0xfu;
    return mipBase <= mipLast ? mipLast - mipBase + 1u : 0u;
}

struct ImageDecode {
    DecodedImage decoded;
    std::optional<PoisonReason> reason;
    std::string detail;
};

PoisonReason invalidImageReason(const DescriptorValue& descriptor) {
    const auto type = rawImageType(descriptor);
    if (type < ImageType::Color1D) {
        return PoisonReason::NotImage;
    }
    if (!IsDefinedImageFormat(rawImageFormat(descriptor))) {
        return PoisonReason::InvalidFormat;
    }
    if (type == ImageType::Color2DMsaa || type == ImageType::Color2DMsaaArray) {
        return PoisonReason::Multisampled;
    }
    return PoisonReason::Dimension;
}

bool layerRowsCandidate(const ImageResource& image) {
    return image.dimension == RdnaImageDimension::Dim1DArray && image.layerRowsCompatible && image.resourceClass != ImageResourceClass::Storage && image.table == NoTable && !image.depthCompare;
}

bool registeredSampledArrayCandidate(const ImageResource& image) {
    return image.dimension == RdnaImageDimension::Dim1DArray && image.layerRowsCompatible && image.resourceClass == ImageResourceClass::Sampled && !image.depthCompare && !image.atomic && !image.written;
}

void normalizeRegisteredImageView(const ImageResource& image, const SrtRuntime& runtime, std::uint32_t maxArrayLayers, std::uint32_t resource, std::uint32_t record, DescriptorValue& descriptor, std::vector<RegisteredImageView>& views) {
    if (runtime.normalizeImageView == nullptr || !registeredSampledArrayCandidate(image) || descriptor.dwordCount != 8u || nullImageDescriptor(image, descriptor)) return;
    const auto provenance = descriptor;
    auto identity = SrtImageViewIdentity{};
    auto effective = descriptor.dwords;
    const bool normalized = runtime.normalizeImageView(runtime.userContext, maxArrayLayers, effective, identity);
    descriptor.dwords = effective;
    static_cast<void>(normalized);
    views.push_back({resource, record, provenance, descriptor, identity.generation, identity.address, identity.rangeAddress, identity.rangeBytes, identity.allocationAddress, identity.allocationBytes, identity.backingSerial, identity.hasRange, identity.readable, identity.writable, identity.gpu});
}

bool viewsPastLayerLimit(const DescriptorValue& descriptor, std::uint32_t limit) {
    const auto lastArray = descriptor.dwords[4] & 0x1fffu;
    const auto baseArray = (descriptor.dwords[4] >> 16u) & 0x1fffu;
    return limit != 0u && baseArray <= lastArray && lastArray - baseArray >= limit;
}

ImageDecode inspectImageDescriptor(const DescriptorValue& descriptor, const ImageResource& base, std::uint32_t srgbDecodeFormats, bool gcn, bool asBound, bool describeFailure) {
    const auto rejectImage = [describeFailure](PoisonReason reason, const auto& detail) {
        ImageDecode rejected;
        rejected.reason = reason;
        if (describeFailure) rejected.detail = detail;
        return rejected;
    };
    ImageDecode result;
    auto& decoded = result.decoded;
    decoded.remappedDepth1D = base.remappedDepth1D;
    decoded.mipCount = storageMipCount(base, descriptor);
    if (decoded.mipCount == 0u) {
        return rejectImage(PoisonReason::InvalidFormat, "storage image descriptor has an invalid mip range");
    }
    if (!asBound && nullImageDescriptor(base, descriptor)) {
        decoded.numericClass = base.atomic ? IrTextureNumericClass::Uint : IrTextureNumericClass::Float;
        decoded.dimension = RdnaImageDimension::Dim2D;
        decoded.cube = false;
        return result;
    }
    if (base.resourceClass == ImageResourceClass::None || (base.atomic && base.resourceClass != ImageResourceClass::Storage)) {
        throw std::runtime_error("image resource has an invalid class");
    }
    if (!validImageDescriptor(descriptor, base.r128)) {
        return rejectImage(invalidImageReason(descriptor), "image descriptor is invalid");
    }
    if (rawImageType(descriptor) == ImageType::Color2DMsaaArray && (descriptor.dwords[4] & 0x1fffu) < ((descriptor.dwords[4] >> 16u) & 0x1fffu)) {
        return rejectImage(PoisonReason::Dimension, "multisampled array base slice exceeds its last slice");
    }
    const bool queryLayers = base.dimension == RdnaImageDimension::Dim1D && base.dimensionQueryOnly && rawImageType(descriptor) == ImageType::Color2DArray;
    decoded.dimension = descriptorDimension(descriptor, queryLayers ? RdnaImageDimension::Dim2DArray : base.dimension);
    if (oneFragmentImage(descriptor) && multisampledDimension(decoded.dimension)) {
        return rejectImage(PoisonReason::Multisampled, "a multisample instruction reading a one-fragment multisampled descriptor is not implemented");
    }
    if (gcn && base.dimension == RdnaImageDimension::Dim2DArray && decoded.dimension == RdnaImageDimension::Dim3D) {
        return rejectImage(PoisonReason::Dimension, "a GCN image instruction with DA set through a 3D descriptor is not implemented: the ISA does not say whether an array index follows z");
    }
    if (gcn && base.depthCompare && (decoded.dimension == RdnaImageDimension::Dim1D || decoded.dimension == RdnaImageDimension::Dim1DArray)) {
        return rejectImage(PoisonReason::Dimension, "a GCN depth comparison through a 1D descriptor is not implemented: its address would be read as 2D");
    }
    if (base.depthCompare) {
        if ((decoded.dimension == RdnaImageDimension::Dim1D || decoded.dimension == RdnaImageDimension::Dim1DArray) && !base.remappedDepth1D) {
            const auto format = rawImageFormat(descriptor);
            decoded.remappedDepth1D = rawImageType(descriptor) == ImageType::Color1D && (nativeLineCompareRemap(base) || volumeLineCompareRemap(base)) && (format == IrBufferFormat::Format32Float || format == IrBufferFormat::Format16UNorm);
        }
        if (decoded.dimension == RdnaImageDimension::Dim1D) {
            decoded.dimension = RdnaImageDimension::Dim2D;
        } else if (decoded.dimension == RdnaImageDimension::Dim1DArray) {
            decoded.dimension = RdnaImageDimension::Dim2DArray;
        }
    }
    if (decoded.dimension == RdnaImageDimension::Dim1DArray && layerRowsCandidate(base) && viewsPastLayerLimit(descriptor, base.maxArrayLayers)) {
        decoded.dimension = RdnaImageDimension::Dim2D;
        decoded.layerRows = true;
    }
    decoded.cube = descriptorIsCube(descriptor);
    const auto format = rawImageFormat(descriptor);
    if (!gcn && decoded.dimension == RdnaImageDimension::Dim2DMsaa && rawImageType(descriptor) == ImageType::Color2DMsaa && multisamplePlaneRead(base) && !IsFmaskTextureFormat(format) && !IsDepthBitsTexture(descriptor.dwords[1], descriptor.dwords[3])) decoded.dimension = RdnaImageDimension::Dim2D;
    if (base.atomic64 && format != IrBufferFormat::Format32_32UInt && format != IrBufferFormat::Format32_32SInt && format != IrBufferFormat::Format32_32Float) {
        if (!describeFailure) return rejectImage(PoisonReason::InvalidFormat, "");
        return rejectImage(PoisonReason::InvalidFormat, "64-bit atomic image descriptor uses an unsupported format " + std::to_string(static_cast<std::uint32_t>(format)));
    }
    const bool narrowAtomic = base.atomic && !base.atomic64 && base.narrowAtomicCompatible && (format == IrBufferFormat::Format8UInt || format == IrBufferFormat::Format8SInt || format == IrBufferFormat::Format16UInt || format == IrBufferFormat::Format16SInt);
    if (base.atomic && !base.atomic64 && !narrowAtomic && format != IrBufferFormat::Format32UInt && format != IrBufferFormat::Format32SInt && format != IrBufferFormat::Format32Float) {
        if (!describeFailure) return rejectImage(PoisonReason::InvalidFormat, "");
        return rejectImage(PoisonReason::InvalidFormat, "atomic image descriptor uses an unsupported format " + std::to_string(static_cast<std::uint32_t>(format)));
    }
    const bool storage = base.resourceClass == ImageResourceClass::Storage;
    const bool table = base.table != NoTable;
    if (decoded.cube && (storage || !base.sampledOnly) && descriptorIsShortCube(descriptor) && (table || (gcn && storage) || !base.shortCubeCompatible)) {
        return rejectImage(PoisonReason::Dimension, "a cube descriptor with fewer than six slices is not implemented for BY2 and BY4 accesses, for loads, stores, atomics and dimension queries through an image table, or for GCN stores, atomics and loads at a mip level");
    }
    decoded.fmask = IsFmaskTextureFormat(format);
    if (decoded.fmask && !base.fmaskCompatible) return rejectImage(PoisonReason::Fmask, "FMASK requires a direct 32-bit image load");
    if (decoded.fmask && (storage || base.depthCompare || table)) {
        return rejectImage(PoisonReason::Fmask, "FMASK requires a direct sampled image load");
    }
    const auto fmaskLayout = FmaskLayoutOf(format);
    if (decoded.fmask && !fmaskLayout.has_value()) return rejectImage(PoisonReason::Fmask, "FMASK format is not implemented");
    if (decoded.fmask && ((descriptor.dwords[6] & (1u << 20u)) != 0u || ((descriptor.dwords[6] & (1u << 21u)) != 0u && (descriptor.dwords[6] >> 24u) == 0u && descriptor.dwords[7] == 0u))) return rejectImage(PoisonReason::Fmask, "FMASK CMASK compression is not implemented without readable metadata");
    if (decoded.fmask && (descriptor.dwords[6] & (1u << 21u)) != 0u && format != IrBufferFormat::Fmask32_S8_F8 && format != IrBufferFormat::Fmask8_S2_F2) return rejectImage(PoisonReason::Fmask, "FMASK CMASK compression is implemented only for 2-sample, 2-fragment and 8-sample, 8-fragment FMASK");
    if (decoded.fmask && (base.packed || base.byElements != 0u)) return rejectImage(PoisonReason::Fmask, "packed FMASK image reads are not implemented");
    const bool identityWideFmask = decoded.fmask && fmaskLayout->samples > 8u && descriptorImageSwizzle(descriptor) == ShaderImageIdentitySwizzle;
    for (std::uint32_t component = 0; decoded.fmask && !identityWideFmask && component < 4u; ++component) {
        const auto selector = (descriptorImageSwizzle(descriptor) >> (component * 3u)) & 7u;
        if (selector != 0u && selector != 1u && selector != 4u) return rejectImage(PoisonReason::Fmask, "FMASK destination channel selector is not implemented");
    }
    if (base.packed) {
        if (!storage && base.byElements == 0u && descriptorImageSwizzle(descriptor) != ShaderImageIdentitySwizzle) {
            return rejectImage(PoisonReason::InvalidFormat, "packed image access requires identity swizzle when sampled");
        }
        decoded.packedFormat = format;
    }
    if (base.byElements != 0u) {
        const bool eightBit = format == IrBufferFormat::Format8UNorm || format == IrBufferFormat::Format8SNorm || format == IrBufferFormat::Format8UInt || format == IrBufferFormat::Format8SInt;
        const bool sixteenBit = format == IrBufferFormat::Format16UNorm || format == IrBufferFormat::Format16SNorm || format == IrBufferFormat::Format16UInt || format == IrBufferFormat::Format16SInt || format == IrBufferFormat::Format16Float;
        const bool eightBitPair = format == IrBufferFormat::Format8_8UNorm || format == IrBufferFormat::Format8_8SNorm || format == IrBufferFormat::Format8_8UInt || format == IrBufferFormat::Format8_8SInt;
        const bool packedEight = format == IrBufferFormat::Format8UNorm || format == IrBufferFormat::Format8UInt || format == IrBufferFormat::Format8SInt;
        const bool packedSixteen = format == IrBufferFormat::Format16UNorm || format == IrBufferFormat::Format16UInt || format == IrBufferFormat::Format16SInt || format == IrBufferFormat::Format8_8UNorm || format == IrBufferFormat::Format8_8UInt || format == IrBufferFormat::Format8_8SInt;
        const bool packedWide = !storage && ((base.byElements == 4u && packedSixteen) || format == IrBufferFormat::Format32UInt || format == IrBufferFormat::Format32SInt || format == IrBufferFormat::Format16_16UNorm || format == IrBufferFormat::Format16_16UInt || format == IrBufferFormat::Format16_16SInt || format == IrBufferFormat::Format8_8_8_8UNorm || format == IrBufferFormat::Format8_8_8_8UInt || format == IrBufferFormat::Format8_8_8_8SInt);
        const bool measured = base.packed ? packedEight || packedWide || (base.byElements == 2u && packedSixteen)
                                          : base.byElements == 4u ? base.byComponents == 1u && eightBit : base.byElements == 2u && (base.byComponents == 1u ? eightBit || sixteenBit : base.byComponents == 2u && eightBitPair);
        const bool unfitting = !measured && !base.packed && !table && (eightBit || sixteenBit || eightBitPair || format == IrBufferFormat::Format32UInt || format == IrBufferFormat::Format8_8_8_8UInt);
        if ((!measured && !unfitting) || (storage && table) || (storage && base.packed && descriptorImageSwizzle(descriptor) != ShaderImageIdentitySwizzle) || rawImageType(descriptor) != ImageType::Color2D) {
            return rejectImage(PoisonReason::InvalidFormat, base.packed ? "MIMG PCK2/PCK4 requires a measured 2D UNORM, UINT or SINT format, and for stores elements that fill one dword: R8, R16 or RG8 for PCK2, R8 for PCK4"
                                                                     : storage ? "MIMG BY2/BY4 stores require a 2D image, not selected from a table, in a measured format: R8, R16, RG8, R32_UINT or RGBA8_UINT"
                                                                     : "MIMG BY2/BY4 loads require a 2D image in a measured format: R8, R16, RG8, R32_UINT or RGBA8_UINT, and from a table elements that fill one dword");
        }
        if (!base.packed) decoded.byTexelBytes = unfitting ? 0u : eightBit ? 1u : 2u;
    }
    const bool rawSamples = format == IrBufferFormat::Format10_11_11Float && multisampledImage(descriptor);
    const bool nativeRepacked = (format == IrBufferFormat::Format10_11_11Float || format == IrBufferFormat::Format11_11_10Float) && !storage && !base.packed && !rawSamples;
    const auto shaderSwizzle = rawSamples ? alphaSelectsAsRed(descriptorImageSwizzle(descriptor)) : descriptorImageSwizzle(descriptor);
    const auto remappedFormat = storage ? RemapStorageTextureFormat(format) : RemapTextureFormat(format);
    const bool alphaFloat = format == IrBufferFormat::Format6E4Float;
    decoded.conversionFormat = remappedFormat != format && !nativeRepacked ? format : IrBufferFormat::Invalid;
    if (IsConvertedSignedTextureFormat(format)) {
        if (!base.srgbDecodeCompatible || base.depthCompare || table || base.packed || base.byElements != 0u) return rejectImage(PoisonReason::Conversion, "converted signed images require direct unpacked image loads or stores");
        if (format != IrBufferFormat::Format2_10_10_10SNorm && format != IrBufferFormat::Format2_10_10_10SInt) {
            for (std::uint32_t component = 0u; component < 4u; ++component) {
                if (((descriptorImageSwizzle(descriptor) >> (component * 3u)) & 7u) == 7u) return rejectImage(PoisonReason::Conversion, "selects a channel the converted image format does not have");
            }
        }
    }
    if (IsConvertedScaledTextureFormat(format)) {
        if (base.written || base.packed) return rejectImage(PoisonReason::Conversion, "writes or packs a converted scaled image, which is not implemented");
        if (table) return rejectImage(PoisonReason::Conversion, "selects a converted scaled image through an image table, which is not implemented");
    }
    if (IsConvertedSampleTextureFormat(format) || ((format == IrBufferFormat::Format10_11_11Float || format == IrBufferFormat::Format11_11_10Float) && !nativeRepacked)) {
        const bool floating = alphaFloat || format == IrBufferFormat::Format10_11_11Float || format == IrBufferFormat::Format11_11_10Float;
        if (alphaFloat && (base.written || base.packed)) return rejectImage(PoisonReason::Conversion, "writes or packs a 10_10_10_2 float image, which is not implemented");
        if (!base.srgbDecodeCompatible) {
            if (floating && !alphaFloat) return rejectImage(PoisonReason::Conversion, "samples or gathers a converted float image, or queries its LOD, which is not implemented");
            if (storage || base.depthCompare || (base.emulatedCompare & EmulatedCompare::ConvertedSampleUnsupported) != 0u) return rejectImage(PoisonReason::Conversion, "storing, comparing, horizontally gathering or querying LOD of a converted image is not implemented");
            if (base.table != NoTable) return rejectImage(PoisonReason::Conversion, "samples a converted image selected through an image table, which is not implemented");
            if (decoded.cube || (decoded.dimension != RdnaImageDimension::Dim2D && decoded.dimension != RdnaImageDimension::Dim2DArray)) return rejectImage(PoisonReason::Conversion, "samples a converted image that is not a 2D or 2D array view, which is not implemented");
            if ((base.emulatedCompare & EmulatedCompare::ConvertedSampleRequiresSingleLevel) != 0u && ((descriptor.dwords[3] >> 12u) & 0xfu) != ((descriptor.dwords[3] >> 16u) & 0xfu)) return rejectImage(PoisonReason::Conversion, "samples a converted image with several mip levels at a LOD that is not 0, which is not implemented");
            if (!base.depthBitsCompatible) return rejectImage(PoisonReason::Conversion, "samples a converted image with 16-bit data, which is not implemented");
        }
        for (std::uint32_t component = 0; component < 4u; ++component) {
            if (format != IrBufferFormat::Format2_10_10_10UNorm && !IsConvertedScaledTextureFormat(format) && !alphaFloat && !(storage && component == 3u) && !(format == IrBufferFormat::Format10_11_11UNorm && shaderSwizzle == ShaderImageIdentitySwizzle && base.srgbDecodeCompatible) && ((shaderSwizzle >> (component * 3u)) & 7u) == 7u) return rejectImage(PoisonReason::Conversion, "selects a channel the converted image format does not have");
        }
    }
    if (decoded.fmask && format != IrBufferFormat::Fmask32_S8_F8) decoded.conversionFormat = FmaskExpansion;
    decoded.srgbDecode = !storage && !base.depthCompare && (srgbDecodeFormats & SrgbDecodeBit(format)) != 0u;
    if (decoded.srgbDecode && !base.srgbDecodeCompatible) {
        return rejectImage(PoisonReason::SrgbUnsupported, "samples or gathers an sRGB image the device cannot sample, which is not implemented");
    }
    if (storage || decoded.conversionFormat != IrBufferFormat::Invalid) {
        decoded.shaderSwizzle = shaderSwizzle;
    }
    const bool wideSint = format == IrBufferFormat::Format32SInt || format == IrBufferFormat::Format32_32SInt || format == IrBufferFormat::Format32_32_32_32SInt;
    const bool narrowSint = format == IrBufferFormat::Format8SInt || format == IrBufferFormat::Format16SInt || format == IrBufferFormat::Format8_8SInt || format == IrBufferFormat::Format16_16SInt || format == IrBufferFormat::Format8_8_8_8SInt || format == IrBufferFormat::Format16_16_16_16SInt;
    const bool packedNarrowSint = format == IrBufferFormat::Format16SInt || format == IrBufferFormat::Format8_8SInt || format == IrBufferFormat::Format16_16SInt || format == IrBufferFormat::Format8SInt || format == IrBufferFormat::Format8_8_8_8SInt || format == IrBufferFormat::Format16_16_16_16SInt;
    const bool rawSintStorage = storage && (wideSint || (narrowSint && (!base.packed || packedNarrowSint))) && base.written && !base.read && !base.atomic;
    const bool rawPackedStorage = storage && base.packed && base.written && !base.read && !base.atomic && (format == IrBufferFormat::Format8UNorm || format == IrBufferFormat::Format8SNorm || format == IrBufferFormat::Format16UNorm || format == IrBufferFormat::Format16SNorm || format == IrBufferFormat::Format16Float || format == IrBufferFormat::Format8_8UNorm || format == IrBufferFormat::Format8_8SNorm || format == IrBufferFormat::Format16_16UNorm || format == IrBufferFormat::Format16_16SNorm || format == IrBufferFormat::Format16_16Float || format == IrBufferFormat::Format8_8_8_8UNorm || format == IrBufferFormat::Format8_8_8_8SNorm || format == IrBufferFormat::Format16_16_16_16UNorm || format == IrBufferFormat::Format16_16_16_16SNorm || format == IrBufferFormat::Format16_16_16_16Float);
    const bool rawFloat16Storage = storage && base.written && !base.read && !base.atomic &&
        (remappedFormat == IrBufferFormat::Format16Float || remappedFormat == IrBufferFormat::Format16_16Float || remappedFormat == IrBufferFormat::Format16_16_16_16Float);
    decoded.numericClass = base.atomic || decoded.fmask ? IrTextureNumericClass::Uint : nativeRepacked ? IrTextureNumericClass::Float : SampledTextureNumericClass(remappedFormat);
    if (!storage && !base.depthCompare && IsDepthBitsTexture(descriptor.dwords[1], descriptor.dwords[3])) {
        decoded.depthBits = true;
        if (!base.depthBitsCompatible) return rejectImage(PoisonReason::DepthBits16, "runtime image reads depth bits as unsupported 16-bit results");
        decoded.depthUnorm16 = DepthBitsTextureWidth(descriptor.dwords[1], descriptor.dwords[3]) == 16u;
        decoded.numericClass = IrTextureNumericClass::Float;
        decoded.shaderSwizzle = descriptorImageSwizzle(descriptor);
    }
    if (storage) {
        if ((!rawSintStorage && decoded.numericClass == IrTextureNumericClass::Sint) || decoded.numericClass == IrTextureNumericClass::Unsupported) {
            return rejectImage(PoisonReason::NumericClass, "storage image descriptor uses an unsupported format");
        }
        if (rawSintStorage) {
            decoded.numericClass = IrTextureNumericClass::Uint;
        }
        if (rawFloat16Storage || rawPackedStorage) {
            decoded.numericClass = IrTextureNumericClass::Uint;
        }
        if ((rawSintStorage || rawFloat16Storage || (base.atomic && format == IrBufferFormat::Format32SInt)) && !base.packed) {
            decoded.conversionFormat = format;
        }
        if (narrowAtomic) decoded.conversionFormat = format;
    } else if (decoded.numericClass == IrTextureNumericClass::Unsupported || (base.depthCompare && decoded.numericClass != IrTextureNumericClass::Float)) {
        if (!describeFailure) return rejectImage(PoisonReason::NumericClass, "");
        char words[96];
        std::snprintf(words, sizeof(words), " (T# %08x %08x %08x %08x %08x %08x %08x %08x)", descriptor.dwords[0], descriptor.dwords[1], descriptor.dwords[2], descriptor.dwords[3], descriptor.dwords[4], descriptor.dwords[5], descriptor.dwords[6], descriptor.dwords[7]);
        return rejectImage(PoisonReason::NumericClass, std::string("sampled image descriptor uses an unsupported format") + words);
    }
    return result;
}

bool requiresPointSampler(const ImageResource& mode) {
    return mode.numericClass == IrTextureNumericClass::Uint || mode.numericClass == IrTextureNumericClass::Sint || mode.conversionFormat != IrBufferFormat::Invalid || mode.depthBits;
}

bool reducesBetweenTexels(std::uint32_t word0, std::uint32_t filter) {
    return ((word0 >> 29u) & 3u) != 0u && (((filter >> 20u) & 0xfu) != 0u || ((filter >> 26u) & 3u) == 2u);
}

std::string hexText(std::uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "%llx", static_cast<unsigned long long>(value));
    return text;
}

std::optional<std::uint32_t> TableKeyScanFixed() {
    static const std::optional<std::uint32_t> fixed = []() -> std::optional<std::uint32_t> {
        const char* text = std::getenv("APS5_IMAGE_TABLE_KEY_SCAN");
        if (text == nullptr) return std::nullopt;
        return static_cast<std::uint32_t>(std::strtoul(text, nullptr, 0));
    }();
    return fixed;
}

std::uint32_t TableKeyScanLimit(std::uint32_t records) {
    const auto fixed = TableKeyScanFixed();
    return fixed ? *fixed : std::max(256u, records / 16u);
}

bool TableStrict() {
    static const bool strict = [] {
        const char* text = std::getenv("APS5_IMAGE_TABLE_STRICT");
        return text != nullptr && std::strcmp(text, "0") != 0;
    }();
    return strict;
}

bool TableTraced() {
    static const bool traced = std::getenv("APS5_TRACE_IMAGE_TABLE") != nullptr;
    return traced;
}

constexpr std::size_t PoisonReasonCount = static_cast<std::size_t>(PoisonReason::Count);

enum class NarrowSkip : std::size_t { Value, NotBuffer, KeyScan, Pending, Unmapped, Count };
constexpr std::array<const char*, static_cast<std::size_t>(NarrowSkip::Count)> NarrowSkipNames{"value", "not-buffer", "key-scan", "pending-write", "unmapped"};

struct TableCounters {
    std::atomic<std::uint64_t> snapshots{0};
    std::atomic<std::uint64_t> tables{0};
    std::atomic<std::uint64_t> keys{0};
    std::array<std::atomic<std::uint64_t>, PoisonReasonCount> poison{};
    std::atomic<std::uint64_t> narrowed{0};
    std::atomic<std::uint64_t> narrowSkipped{0};
    std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(NarrowSkip::Count)> narrowSkips{};
    std::atomic<std::uint64_t> narrowPositions{0};
    std::atomic<std::uint64_t> selected{0};
    std::atomic<std::uint64_t> reusedUnwritten{0};
    std::atomic<std::uint64_t> reusedCompared{0};
    std::atomic<std::uint64_t> layoutOnly{0};
    std::atomic<std::uint64_t> layoutReused{0};
    std::atomic<std::uint64_t> nanoseconds{0};
    std::atomic<long long> lastReport{0};
};

TableCounters& tableCounters() {
    static TableCounters counters;
    return counters;
}

struct TableReuseTotals {
    std::atomic<std::uint64_t> unwritten{0};
    std::atomic<std::uint64_t> compared{0};
    std::atomic<std::uint64_t> wordsRead{0};
    std::atomic<std::uint64_t> shared{0};
    std::atomic<std::uint64_t> columns{0};
    std::atomic<std::uint64_t> resolutions{0};
    std::atomic<std::uint64_t> resolutionsShared{0};
    std::atomic<std::uint64_t> resolutionCalls{0};
    std::atomic<std::uint64_t> layoutShared{0};
    std::atomic<std::uint64_t> decodes{0};
    std::atomic<std::uint64_t> decodesShared{0};
    std::atomic<std::uint64_t> columnHits{0};
    std::atomic<std::uint64_t> columnInsertions{0};
};

TableReuseTotals& tableReuseTotals() {
    static TableReuseTotals totals;
    return totals;
}

void reportTables() {
    if (!MaterializeProfiled()) return;
    auto& counters = tableCounters();
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto last = counters.lastReport.load(std::memory_order_relaxed);
    if (last == 0) {
        counters.lastReport.compare_exchange_strong(last, now, std::memory_order_relaxed);
        return;
    }
    if (now - last < 10'000'000'000ll || !counters.lastReport.compare_exchange_strong(last, now, std::memory_order_relaxed)) return;
    const auto snapshots = counters.snapshots.exchange(0, std::memory_order_relaxed);
    if (snapshots == 0) return;
    std::string poison;
    for (std::size_t reason = 0; reason < PoisonReasonCount; reason++) {
        const auto count = counters.poison[reason].exchange(0, std::memory_order_relaxed);
        if (count == 0) continue;
        poison += " " + std::string(ImageTableAbi::PoisonReasonName(static_cast<PoisonReason>(reason))) + "=" + std::to_string(count);
    }
    std::string skips;
    for (std::size_t reason = 0; reason < counters.narrowSkips.size(); reason++) {
        const auto count = counters.narrowSkips[reason].exchange(0, std::memory_order_relaxed);
        if (count == 0) continue;
        skips += " " + std::string(NarrowSkipNames[reason]) + "=" + std::to_string(count);
        if (reason == static_cast<std::size_t>(NarrowSkip::KeyScan)) skips += " (up to " + std::to_string(counters.narrowPositions.exchange(0, std::memory_order_relaxed)) + " positions, APS5_IMAGE_TABLE_KEY_SCAN " + (TableKeyScanFixed() ? std::to_string(*TableKeyScanFixed()) : std::string("unset")) + ")";
    }
    ShaderRecompiler::ProfileLine("[image-table] (10 s): %llu snapshots, %llu tables, %llu keys, %llu selected records, structural poison:%s, narrowing %llu applied / %llu skipped%s%s, reused %llu unwritten / %llu compared, %llu layout-only bindless columns (%llu reused), %.1f ms\n",
        static_cast<unsigned long long>(snapshots), static_cast<unsigned long long>(counters.tables.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(counters.keys.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(counters.selected.exchange(0, std::memory_order_relaxed)), poison.empty() ? " none" : poison.c_str(),
        static_cast<unsigned long long>(counters.narrowed.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(counters.narrowSkipped.exchange(0, std::memory_order_relaxed)), skips.empty() ? "" : ":", skips.c_str(), static_cast<unsigned long long>(counters.reusedUnwritten.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(counters.reusedCompared.exchange(0, std::memory_order_relaxed)),
        static_cast<unsigned long long>(counters.layoutOnly.exchange(0, std::memory_order_relaxed)), static_cast<unsigned long long>(counters.layoutReused.exchange(0, std::memory_order_relaxed)), static_cast<double>(counters.nanoseconds.exchange(0, std::memory_order_relaxed)) / 1e6);
}

enum class RecordState : std::uint8_t { OutsideDomain, Read, Unmapped, Carried };

struct ColumnContents {
    SharedValues<std::uint32_t> codes;
    SharedValues<DescriptorValue> words;
    SharedValues<std::pair<std::uint64_t, std::uint64_t>> readRanges;
    std::uint32_t poisoned = 0;
    std::uint32_t unmapped = 0;
    std::uint32_t carried = 0;
};

struct ColumnRecords {
    std::uint64_t base = 0;
    std::uint64_t size = 0;
    std::uint32_t records = 0;
    std::uint32_t keys = 0;
    std::uint32_t fault = 0;
    bool narrowed = false;
    bool outside = false;
    bool nested = false;
    bool sealed = false;
    bool layoutOnly = false;
    bool lazyLinear = false;
    std::vector<RecordState> states;
    std::vector<std::uint32_t> words;
    std::vector<std::uint64_t> pointers;
    std::vector<DescriptorValue> distinct;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> readRanges;
    ColumnContents contents;
    std::vector<std::uint64_t> addresses;
};

struct TableTrace {
    std::uint64_t base = 0;
    std::uint64_t size = 0;
    std::uint32_t records = 0;
    std::uint32_t keys = 0;
    std::uint32_t poison = 0;
    bool narrowed = false;

    bool operator==(const TableTrace& other) const = default;
};

void traceTable(const IrResourcePlan& plan, std::uint32_t table, const TableColumn& column, const TableTrace& trace) {
    static std::mutex mutex;
    static std::map<std::pair<std::uint64_t, std::uint32_t>, TableTrace> seen;
    std::lock_guard lock(mutex);
    auto& last = seen[{plan.shaderHash, table}];
    if (last == trace) return;
    last = trace;
    std::fprintf(stderr, "[image-table] shader 0x%llx table %u (%s): base 0x%llx size 0x%llx stride 0x%x addend 0x%x offset 0x%x dwords %u, %u records, %u keys%s, %u structural poison\n", static_cast<unsigned long long>(plan.shaderHash), table, column.sampler ? "sampler" : "image", static_cast<unsigned long long>(trace.base), static_cast<unsigned long long>(trace.size), column.stride, column.addend, column.offset, column.dwordCount, trace.records, trace.keys, trace.narrowed ? " (narrowed)" : "", trace.poison);
}

bool TableSnapshotReuse() {
    static const bool enabled = std::getenv("APS5_NO_TABLE_SNAPSHOT_REUSE") == nullptr;
    return enabled;
}

struct ColumnKey {
    std::uint64_t base = 0;
    std::uint64_t size = 0;
    std::uint32_t records = 0;
    std::uint32_t keys = 0;
    std::uint32_t stride = 0;
    std::uint32_t addend = 0;
    std::uint32_t offset = 0;
    std::uint32_t dwordCount = 0;
    std::uint32_t maxKey = 0;
    std::uint32_t foldedAddend = 0;
    std::uint32_t foldedCarry = 0;
    bool address = false;
    bool sampler = false;
    bool narrowed = false;
    std::uint64_t domainHash = 0;

    bool operator==(const ColumnKey& other) const = default;
};

struct ColumnMemo {
    ColumnKey key;
    std::shared_ptr<const SrtGuestWords> read;
    ColumnContents contents;
    std::uint64_t low = 0;
    std::uint64_t high = 0;

    std::size_t Footprint() const {
        return read->words.size() + read->runs.size() * 3u + contents.codes.size() + contents.words.size() * 9u + contents.readRanges.size() * 4u;
    }
};

constexpr std::size_t ColumnMemoEntries = 16;
constexpr std::size_t ColumnMemoWords = std::size_t{1} << 22u;

std::vector<ColumnMemo>& ColumnMemos() {
    thread_local std::vector<ColumnMemo>* slot = nullptr;
    return ThreadOwned(slot);
}

bool BindlessLayoutOnly() {
    static const bool enabled = std::getenv("APS5_NO_BINDLESS_UNREAD_TABLES") == nullptr;
    return enabled;
}

bool BindlessLazy() {
    static const bool enabled = [] {
        const char* text = std::getenv("APS5_BINDLESS_LAZY");
        return text != nullptr && std::string_view(text) == "1";
    }();
    return enabled;
}

constexpr std::uint64_t LazyLinearPageLimit = 1024u;

struct LayoutMemo {
    ColumnKey key;
    std::vector<std::pair<std::uint64_t, bool>> pages;
    std::vector<std::pair<std::uint64_t, bool>> words;
    std::vector<std::uint64_t> outside;
    ColumnContents contents;
    std::uint64_t low = 0;
    std::uint64_t high = 0;
    bool lazyLinear = false;

    std::size_t Footprint() const {
        return (pages.size() + words.size() + outside.size()) * 3u + contents.codes.size() + contents.words.size() * 9u + contents.readRanges.size() * 4u;
    }
};

std::vector<LayoutMemo>& LayoutMemos() {
    thread_local std::vector<LayoutMemo>* slot = nullptr;
    return ThreadOwned(slot);
}

template <typename TSlot>
struct SlotScratch {
    std::vector<TSlot> slots;
    std::uint32_t stamp = 0;
    bool leased = false;
};

template <typename TSlot, typename TTag>
SlotScratch<TSlot>& threadScratch() {
    return HostThreadLocal<SlotScratch<TSlot>, TTag>();
}

constexpr std::size_t KeptScratchBytes = std::size_t{2} << 20u;

template <typename TSlot>
class SlotLease {
public:
    explicit SlotLease(SlotScratch<TSlot>& shared) : scratch(shared.leased ? own : shared) {
        scratch.leased = true;
        Clear();
    }

    SlotLease(const SlotLease&) = delete;
    SlotLease& operator=(const SlotLease&) = delete;

    ~SlotLease() {
        if (scratch.slots.size() * sizeof(TSlot) > KeptScratchBytes) std::vector<TSlot>().swap(scratch.slots);
        scratch.leased = false;
    }

    void Clear() {
        if (++scratch.stamp != 0u) return;
        std::fill(scratch.slots.begin(), scratch.slots.end(), TSlot{});
        scratch.stamp = 1u;
    }

    std::vector<TSlot>& Slots() {
        return scratch.slots;
    }

    const std::vector<TSlot>& Slots() const {
        return scratch.slots;
    }

    std::uint32_t Stamp() const {
        return scratch.stamp;
    }

private:
    SlotScratch<TSlot> own;
    SlotScratch<TSlot>& scratch;
};

struct DenseSlot {
    std::uint32_t stamp = 0;
    std::uint32_t value = 0;
};

class DenseScratchMap {
public:
    DenseScratchMap(SlotScratch<DenseSlot>& shared, std::size_t count) : lease(shared), keys(count) {
        if (lease.Slots().size() < keys) lease.Slots().resize(keys);
    }

    void Clear() {
        lease.Clear();
    }

    std::optional<std::uint32_t> Find(std::size_t key) const {
        if (key >= keys) throw std::out_of_range("dense scratch map key is out of range");
        const auto& slot = lease.Slots()[key];
        return slot.stamp == lease.Stamp() ? std::optional<std::uint32_t>(slot.value) : std::nullopt;
    }

    void Set(std::size_t key, std::uint32_t value) {
        if (key >= keys) throw std::out_of_range("dense scratch map key is out of range");
        lease.Slots()[key] = {lease.Stamp(), value};
    }

private:
    SlotLease<DenseSlot> lease;
    std::size_t keys;
};

struct HashSlot {
    std::uint64_t hash = 0;
    std::uint32_t stamp = 0;
    std::uint32_t value = 0;
};

std::uint64_t hashWords(std::span<const std::uint32_t> words, std::uint64_t seed) {
    std::uint64_t hash = 0xcbf29ce484222325ull ^ seed;
    for (const auto word : words) hash = (hash ^ word) * 0x100000001b3ull;
    hash ^= hash >> 33u;
    hash *= 0xff51afd7ed558ccdull;
    return hash ^ (hash >> 33u);
}

class HashScratchIndex {
public:
    explicit HashScratchIndex(SlotScratch<HashSlot>& shared) : lease(shared) {}

    template <typename TEqual>
    std::optional<std::uint32_t> Find(std::uint64_t hash, TEqual&& equal) const {
        const auto& slots = lease.Slots();
        if (slots.empty()) return std::nullopt;
        const auto mask = slots.size() - 1u;
        for (auto at = static_cast<std::size_t>(hash) & mask;; at = (at + 1u) & mask) {
            const auto& slot = slots[at];
            if (slot.stamp != lease.Stamp()) return std::nullopt;
            if (slot.hash == hash && equal(slot.value)) return slot.value;
        }
    }

    void Clear() {
        lease.Clear();
        entries = 0;
    }

    void Insert(std::uint64_t hash, std::uint32_t value) {
        if ((entries + 1u) * 2u > lease.Slots().size()) grow();
        place(lease.Slots(), hash, value);
        entries++;
    }

private:
    static constexpr std::size_t MinimumSlots = 64;

    void place(std::vector<HashSlot>& slots, std::uint64_t hash, std::uint32_t value) const {
        const auto mask = slots.size() - 1u;
        auto at = static_cast<std::size_t>(hash) & mask;
        while (slots[at].stamp == lease.Stamp()) at = (at + 1u) & mask;
        slots[at] = {hash, lease.Stamp(), value};
    }

    void grow() {
        std::vector<HashSlot> grown(std::max(MinimumSlots, lease.Slots().size() * 2u));
        for (const auto& slot : lease.Slots()) {
            if (slot.stamp == lease.Stamp()) place(grown, slot.hash, slot.value);
        }
        lease.Slots().swap(grown);
    }

    SlotLease<HashSlot> lease;
    std::size_t entries = 0;
};

struct WordsIndexTag {};
struct ElementIndexTag {};
struct SamplerIndexTag {};
struct PoisonIndexTag {};
struct TableRecordsTag {};
struct NestedRecordsTag {};

class TableSnapshotter {
public:
    TableSnapshotter(const IrResourcePlan& plan, const SrtRuntime& runtime, SrtWalker& walker, const std::vector<std::uint8_t>& activeSources, ImageTableSnapshot& tables) : plan(plan), runtime(runtime), walker(walker), activeSources(activeSources), tables(tables) {}

    void Run() {
        tables = ImageTableSnapshot{};
        std::uint32_t count = 0;
        bool hasIndirect = false;
        for (const auto& image : plan.info.images) {
            if (image.table != NoTable) {
                count = std::max(count, image.table + 1u);
                if (image.source < plan.descriptorSources.size() && plan.descriptorSources[image.source].tableColumn.has_value()) {
                    const auto& column = *plan.descriptorSources[image.source].tableColumn;
                    hasIndirect |= column.indirect || plan.descriptorSources.at(column.heapSource).tableColumn.has_value();
                }
            }
        }
        for (const auto& sampler : plan.info.samplers) {
            if (sampler.table != NoTable) {
                count = std::max(count, sampler.table + 1u);
                if (sampler.source < plan.descriptorSources.size() && plan.descriptorSources[sampler.source].tableColumn.has_value()) {
                    const auto& column = *plan.descriptorSources[sampler.source].tableColumn;
                    hasIndirect |= column.indirect || plan.descriptorSources.at(column.heapSource).tableColumn.has_value();
                }
            }
        }
        if (count == 0u) {
            return;
        }
        if (runtime.readMemory == nullptr) {
            throw std::runtime_error("image table snapshot requires runtime memory access");
        }
        const auto started = std::chrono::steady_clock::now();
        const bool checkEpoch = (count > 1u || hasIndirect) && runtime.descriptorScope != nullptr;
        bool completed = false;
        for (std::uint32_t attempt = 0; attempt < 3u; ++attempt) {
            parentKeysRemaining = ImageTableAbi::MaxParentKeys;
            nestedChildren.clear();
            parentScans.clear();
            if (attempt != 0u) {
                columns.clear();
                pages.clear();
                wholePages.clear();
                tables = {};
            }
            tables.shader = plan.shaderHash;
            tables.tables.resize(count);
            const SrtForceSyncScope forceSync(runtime, checkEpoch && attempt == 2u);
            const auto invalidationsBefore = checkEpoch ? runtime.descriptorScope(runtime.userContext, 0u) : 0u;
            for (const auto& image : plan.info.images) {
                if (image.table != NoTable) Snapshot(image.source, image.table);
            }
            for (const auto& sampler : plan.info.samplers) {
                if (sampler.table != NoTable) Snapshot(sampler.source, sampler.table);
            }
            ReadNestedChildren();
            if (!checkEpoch || runtime.descriptorScope(runtime.userContext, 0u) == invalidationsBefore) {
                completed = true;
                break;
            }
        }
        if (!completed) throw std::runtime_error("image table: multi-table snapshot did not stabilize");
        auto& counters = tableCounters();
        counters.snapshots.fetch_add(1, std::memory_order_relaxed);
        counters.tables.fetch_add(count, std::memory_order_relaxed);
        counters.nanoseconds.fetch_add(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count()), std::memory_order_relaxed);
        if (TableStrict()) {
            const auto check = [&](const ImageTableColumnSnapshot& column, std::uint32_t table) {
                const auto poisoned = std::find_if(column.codes.begin(), column.codes.end(), [](std::uint32_t code) { return (code & ImageTableAbi::PoisonFlag) != 0u && (code & ~ImageTableAbi::PoisonFlag) != static_cast<std::uint32_t>(PoisonReason::OutsideDomain); });
                if (column.fault != 0u || poisoned != column.codes.end()) {
                    const auto reason = static_cast<PoisonReason>((column.fault != 0u ? column.fault : *poisoned) & ~ImageTableAbi::PoisonFlag);
                    throw std::runtime_error("image table " + std::to_string(table) + " at 0x" + hexText(column.base) + " holds a record that cannot be read (" + std::string(ImageTableAbi::PoisonReasonName(reason)) + "), and APS5_IMAGE_TABLE_STRICT is set");
                }
            };
            for (std::uint32_t table = 0; table < tables.tables.size(); ++table) check(tables.tables[table], table);
            for (std::uint32_t table = 0; table < tables.nested.size(); ++table) check(tables.nested[table], table);
        }
    }

private:
    static constexpr std::uint64_t PageBytes = 4096u;
    static constexpr std::uint32_t NoRecord = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::pair<std::uint64_t, std::uint32_t>> pointerSlots;
    mutable std::uint32_t indirectDwords = 0;
    mutable std::uint32_t indirectDword = 0;
    mutable std::uint32_t accessibleChecks = 0;

    bool Accessible(std::uint64_t address, std::uint64_t bytes) const {
        return runtime.accessible == nullptr || runtime.accessible(runtime.userContext, address, bytes);
    }

    struct PageRangeKey {
        std::uint64_t page = 0;
        std::uint64_t first = 0;
        std::uint64_t last = 0;

        bool operator==(const PageRangeKey& other) const = default;
    };

    struct PageRangeKeyHash {
        std::size_t operator()(const PageRangeKey& key) const {
            std::uint64_t hash = key.page;
            hash ^= key.first + 0x9e3779b97f4a7c15ull + (hash << 6u) + (hash >> 2u);
            hash ^= key.last + 0x9e3779b97f4a7c15ull + (hash << 6u) + (hash >> 2u);
            return static_cast<std::size_t>(hash);
        }
    };

    bool PageAccessible(std::uint64_t address, std::uint64_t begin, std::uint64_t end) {
        indirectDword = 0u;
        accessibleChecks = 0u;
        const auto page = address & ~(PageBytes - 1u);
        const auto first = std::max(page, begin);
        const auto last = std::min(page + PageBytes, end);
        const PageRangeKey key{page, first, last};
        if (const auto found = pages.find(key); found != pages.end()) return found->second;
        const bool accessible = first < last && Accessible(first, last - first);
        pages.emplace(key, accessible);
        return accessible;
    }

    bool AddressAccessible(std::uint64_t address) {
        const auto page = address & ~(PageBytes - 1u);
        const auto [found, inserted] = wholePages.try_emplace(page, false);
        if (inserted) found->second = Accessible(page, PageBytes);
        const bool accessible = found->second || Accessible(address, sizeof(std::uint32_t));
        if (accessible) {
            ++accessibleChecks;
        } else {
            indirectDword = 0u;
            accessibleChecks = 0u;
        }
        return accessible;
    }

    std::uint32_t Read(std::uint64_t address) const {
        const bool scoped = runtime.descriptorScope != nullptr && indirectDwords > 1u && accessibleChecks == 1u;
        if (scoped) {
            static_cast<void>(runtime.descriptorScope(runtime.userContext, static_cast<std::size_t>(indirectDwords - indirectDword) * sizeof(std::uint32_t)));
            indirectDword = (indirectDword + 1u) % indirectDwords;
        } else {
            indirectDword = 0u;
        }
        accessibleChecks = 0u;
        std::uint32_t word = 0;
        const bool ok = runtime.readMemory(runtime.userContext, address, &word);
        if (scoped) static_cast<void>(runtime.descriptorScope(runtime.userContext, 0u));
        if (!ok) {
            throw std::runtime_error("image table: failed to read guest memory at 0x" + hexText(address));
        }
        return word;
    }

    ShaderBufferResource EvaluateBuffer(std::uint32_t source) const {
        DescriptorValue value;
        walker.EvaluateDescriptorSource(plan, source, runtime, value);
        return decodeBufferDescriptor(value);
    }

    void Narrow(const TableColumn& column, ColumnRecords& records) {
        const auto skip = [&](NarrowSkip reason) {
            auto& counters = tableCounters();
            counters.narrowSkipped.fetch_add(1, std::memory_order_relaxed);
            counters.narrowSkips[static_cast<std::size_t>(reason)].fetch_add(1, std::memory_order_relaxed);
        };
        std::vector<std::uint32_t> values{0u};
        std::vector<std::pair<std::uint64_t, std::uint64_t>> scanned;
        for (const auto& domain : column.keyDomains) {
            if (domain.value) {
                DescriptorValue key;
                try {
                    walker.EvaluateDescriptorSource(plan, domain.source, runtime, key);
                } catch (const std::exception&) {
                    skip(NarrowSkip::Value);
                    return;
                }
                values.push_back(key.dwords[0]);
                continue;
            }
            const auto keyBuffer = EvaluateBuffer(domain.source);
            if (keyBuffer.Type() != 0u) {
                skip(NarrowSkip::NotBuffer);
                return;
            }
            const auto base = keyBuffer.Base48();
            const auto size = keyBuffer.GetSize();
            const std::uint64_t first = domain.offset & ~3u;
            const std::uint64_t positions = size >= first + 4u ? (size - first - 4u) / domain.stride + 1u : 0u;
            if (positions > TableKeyScanLimit(records.keys) || first > 0xffffffffull) {
                auto& widest = tableCounters().narrowPositions;
                auto seen = widest.load(std::memory_order_relaxed);
                while (seen < positions && !widest.compare_exchange_weak(seen, positions, std::memory_order_relaxed)) {}
                skip(NarrowSkip::KeyScan);
                return;
            }
            if (positions != 0u && runtime.pendingWrite != nullptr && runtime.pendingWrite(runtime.userContext, base + first, size - first)) {
                skip(NarrowSkip::Pending);
                return;
            }
            if (runtime.readWords != nullptr && positions != 0u && domain.stride % 4u == 0u && domain.stride <= 64u) {
                const auto words = static_cast<std::size_t>(((positions - 1u) * domain.stride) / 4u + 1u);
                for (std::uint64_t page = (base + first) & ~(PageBytes - 1u); page < base + first + words * 4u; page += PageBytes) {
                    if (!PageAccessible(std::max(page, base + first), base, base + size)) {
                        skip(NarrowSkip::Unmapped);
                        return;
                    }
                }
                if (keyWords.size() < words) keyWords.resize(words);
                if (!runtime.readWords(runtime.userContext, base + first, keyWords.data(), words)) throw std::runtime_error("image table: failed to read guest memory at 0x" + hexText(base + first));
                const auto step = static_cast<std::size_t>(domain.stride / 4u);
                values.reserve(values.size() + positions);
                for (std::size_t index = 0; index < words; index += step) values.push_back(keyWords[index]);
            } else {
                for (std::uint64_t index = 0; index < positions; index++) {
                    const auto address = base + first + index * domain.stride;
                    if (!PageAccessible(address, base, base + size)) {
                        skip(NarrowSkip::Unmapped);
                        return;
                    }
                    values.push_back(Read(address));
                }
            }
            if (positions != 0u) scanned.emplace_back(base, size);
        }
        records.states.assign(records.keys, RecordState::OutsideDomain);
        records.outside = false;
        const std::uint32_t unwrapped = std::numeric_limits<std::uint32_t>::max() / column.stride;
        for (const auto value : values) {
            const std::uint32_t relative = value * column.stride;
            const auto record = value <= unwrapped ? value : relative % column.stride == 0u ? relative / column.stride : records.keys;
            if (record < records.keys) {
                records.states[record] = RecordState::Read;
                continue;
            }
            if (!records.outside && (column.address || ImageTableAbi::ScalarBufferDword(relative + column.addend, column.offset, records.size).has_value())) records.outside = true;
        }
        records.narrowed = true;
        for (const auto& [base, size] : scanned) tables.ranges.emplace_back(base, size);
        tableCounters().narrowed.fetch_add(1, std::memory_order_relaxed);
    }

    void Select(const TableColumn& column, ColumnRecords& records) {
        const auto base = records.base;
        const auto size = records.size;
        DescriptorValue selection;
        try {
            walker.EvaluateDescriptorSource(plan, column.selection, runtime, selection);
        } catch (const std::exception&) {
            records.fault = ImageTableAbi::PoisonCode(static_cast<std::uint32_t>(PoisonReason::Unmapped));
            return;
        }
        tableCounters().selected.fetch_add(1, std::memory_order_relaxed);
        const auto offset = selection.dwords[0];
        const auto entry = (column.addend & ~3u) + (column.offset & ~3u);
        records.base = base + ((offset & ~3u) + (column.offset & ~3u)) - entry;
        records.size = entry + static_cast<std::uint64_t>(column.dwordCount) * sizeof(std::uint32_t);
        records.records = 1u;
        records.keys = 1u;
        records.states.assign(1u, RecordState::Read);
        records.words.assign(1u, 0u);
        if (offset >= column.foldedAddend && offset > 0xffffffffu - column.foldedCarry) {
            records.states.front() = RecordState::Carried;
            return;
        }
        DescriptorValue value;
        std::uint64_t low = std::numeric_limits<std::uint64_t>::max();
        std::uint64_t high = 0;
        std::uint32_t inBoundDwords = 0;
        bool completed = false;
        for (std::uint32_t attempt = 0; attempt < 3u; ++attempt) {
            value = {};
            value.dwordCount = 8u;
            low = std::numeric_limits<std::uint64_t>::max();
            high = 0;
            inBoundDwords = 0;
            bool contiguousInBound = true;
            const SrtForceSyncScope forceSync(runtime, attempt == 2u);
            const auto invalidationsBefore = runtime.descriptorScope != nullptr ? runtime.descriptorScope(runtime.userContext, 0u) : 0u;
            for (std::uint32_t dword = 0; dword < column.dwordCount; dword++) {
                const auto position = ImageTableAbi::ScalarBufferDword(offset, column.offset + dword * 4u, size);
                if (!position.has_value()) {
                    contiguousInBound = false;
                    value.availableDwordMask |= static_cast<std::uint8_t>(1u << dword);
                    continue;
                }
                const auto address = base + *position;
                if (!PageAccessible(address, base, base + size)) {
                    records.states.front() = RecordState::Unmapped;
                    return;
                }
                if (runtime.descriptorScope != nullptr) static_cast<void>(runtime.descriptorScope(runtime.userContext, static_cast<std::size_t>(column.dwordCount - dword) * sizeof(std::uint32_t)));
                value.dwords[dword] = Read(address);
                if (runtime.descriptorScope != nullptr) static_cast<void>(runtime.descriptorScope(runtime.userContext, 0u));
                value.availableDwordMask |= static_cast<std::uint8_t>(1u << dword);
                if (contiguousInBound) ++inBoundDwords;
                low = std::min(low, address);
                high = std::max(high, address + sizeof(std::uint32_t));
                if (runtime.descriptorScope != nullptr && runtime.descriptorScope(runtime.userContext, 0u) != invalidationsBefore) break;
            }
            if (runtime.descriptorScope == nullptr || runtime.descriptorScope(runtime.userContext, 0u) == invalidationsBefore) {
                completed = true;
                break;
            }
        }
        if (!completed) throw std::runtime_error("image table: selected descriptor snapshot did not stabilize");
        records.size = entry + static_cast<std::uint64_t>(inBoundDwords) * sizeof(std::uint32_t);
        records.words.front() = WordsIndex(records, value);
        if (low < high) tables.ranges.emplace_back(low, high - low);
    }

    std::uint32_t WordsIndex(ColumnRecords& records, const DescriptorValue& value) {
        const auto hash = hashWords(value.dwords, (static_cast<std::uint64_t>(value.dwordCount) << 8u) | value.availableDwordMask);
        if (const auto found = wordsIndex.Find(hash, [&](std::uint32_t index) { return records.distinct[index] == value; })) return *found;
        const auto index = static_cast<std::uint32_t>(records.distinct.size());
        records.distinct.push_back(value);
        wordsIndex.Insert(hash, index);
        return index;
    }

    void Seal(ColumnRecords& records) {
        auto& contents = records.contents;
        std::vector<std::uint32_t> codes(records.keys, 0u);
        for (std::uint32_t key = 0; key < records.keys; key++) {
            switch (records.states[key]) {
                case RecordState::Read:
                    codes[key] = records.words[key];
                    continue;
                case RecordState::OutsideDomain:
                    codes[key] = ImageTableAbi::PoisonCode(static_cast<std::uint32_t>(PoisonReason::OutsideDomain));
                    break;
                case RecordState::Unmapped:
                    codes[key] = ImageTableAbi::PoisonCode(static_cast<std::uint32_t>(PoisonReason::Unmapped));
                    contents.unmapped++;
                    break;
                case RecordState::Carried:
                    codes[key] = ImageTableAbi::PoisonCode(static_cast<std::uint32_t>(PoisonReason::OffsetCarry));
                    contents.carried++;
                    break;
            }
            contents.poisoned++;
        }
        contents.codes = SharedValues<std::uint32_t>(std::move(codes));
        contents.words = SharedValues<DescriptorValue>(std::move(records.distinct));
        contents.readRanges = SharedValues<std::pair<std::uint64_t, std::uint64_t>>(std::move(records.readRanges));
        records.sealed = true;
        tableReuseTotals().columns.fetch_add(1, std::memory_order_relaxed);
    }

    ColumnRecords& Column(std::uint32_t source) {
        if (const auto found = columns.find(source); found != columns.end()) {
            return found->second;
        }
        auto& records = columns[source];
        const auto& column = *plan.descriptorSources.at(source).tableColumn;
        if (column.dynamic) return records;
        const auto previousIndirectDwords = indirectDwords;
        indirectDwords = column.indirect ? column.dwordCount : 0u;
        indirectDword = 0u;
        accessibleChecks = 0u;
        ReadColumn(column, source, records);
        indirectDwords = previousIndirectDwords;
        indirectDword = 0u;
        accessibleChecks = 0u;
        if (!records.sealed) Seal(records);
        return records;
    }

    void ReadColumn(const TableColumn& column, std::uint32_t source, ColumnRecords& records) {
        stamp = {};
        comparedRuns.clear();
        comparedWords.clear();
        wordsIndex.Clear();
        const bool active = source >= activeSources.size() || activeSources[source] != 0u;
        if (!active) {
            records.fault = ImageTableAbi::PoisonCode(static_cast<std::uint32_t>(PoisonReason::Inactive));
            return;
        }
        if (plan.descriptorSources.at(column.heapSource).tableColumn.has_value()) {
            const auto& parent = *plan.descriptorSources.at(column.heapSource).tableColumn;
            if (column.buffer || !parent.buffer || plan.descriptorSources.at(parent.heapSource).tableColumn.has_value()) throw std::runtime_error("image table has an unsupported nested descriptor");
            NestedColumn(column, records);
            return;
        }
        if (column.address) {
            DescriptorValue pointer;
            walker.EvaluateDescriptorSource(plan, column.heapSource, runtime, pointer);
            records.base = (static_cast<std::uint64_t>(pointer.dwords[1]) << 32u) | pointer.dwords[0];
            records.records = ImageTableAbi::ScalarAddressRecords(column.stride);
        } else {
            const auto heap = EvaluateBuffer(column.heapSource);
            if (heap.Type() != 0u) {
                records.fault = ImageTableAbi::PoisonCode(static_cast<std::uint32_t>(PoisonReason::NotBuffer));
                return;
            }
            records.base = ImageTableAbi::ScalarBufferBase(heap.Base48());
            records.size = heap.GetSize();
            if (column.selected) {
                Select(column, records);
                return;
            }
            records.records = ImageTableAbi::ScalarBufferRecords(column.addend, column.stride, column.offset + (column.indirect ? 4u : 0u), records.size);
            if (records.size != 0u) {
                tables.ranges.emplace_back(records.base, records.size);
                if (column.buffer) records.readRanges.emplace_back(records.base, records.size);
            }
        }
        if (!column.buffer) {
            ReadColumn(column, records, ImageTableAbi::MaxKeys, LayoutOnlyColumn(column, source));
            return;
        }
        auto scan = column;
        scan.indirectOffset = 0u;
        scan.indirectImmediate = 0u;
        const auto scanned = std::ranges::find_if(parentScans, [&](const ParentScan& known) {
            return known.base == records.base && known.size == records.size && known.column == scan && known.column.maxKey == scan.maxKey && known.column.unkeyed == scan.unkeyed && known.column.keyDomains == scan.keyDomains;
        });
        if (scanned != parentScans.end()) {
            ReadColumn(column, records, scanned->keys, false);
            return;
        }
        ReadColumn(column, records, parentKeysRemaining, false);
        parentKeysRemaining -= records.keys;
        parentScans.push_back({std::move(scan), records.base, records.size, records.keys});
    }

    std::optional<std::uint64_t> Chase(std::uint64_t pointer, const PointerChase& chase) {
        if (chase.direct) {
            const auto low = ImageTableAbi::ScalarAddressDword(pointer, chase.offset, chase.immediate);
            const auto high = ImageTableAbi::ScalarAddressDword(pointer, chase.offset, chase.readHighImmediate);
            if (!low.has_value() || !high.has_value() || (*low & 3u) != 0u || (*high & 3u) != 0u || !AddressAccessible(*low) || !AddressAccessible(*high)) return std::nullopt;
            tables.ranges.emplace_back(*low, sizeof(std::uint32_t));
            tables.ranges.emplace_back(*high, sizeof(std::uint32_t));
            return (static_cast<std::uint64_t>(Read(*high)) << 32u) | Read(*low);
        }
        DescriptorValue descriptor;
        descriptor.dwordCount = 4u;
        for (std::uint32_t dword = 0; dword < 4u; dword++) {
            const auto address = ImageTableAbi::ScalarAddressDword(pointer, chase.offset, chase.immediate + dword * 4u);
            if (!address.has_value() || (*address & 3u) != 0u || !AddressAccessible(*address)) return std::nullopt;
            descriptor.dwords[dword] = chase.edits[dword].Apply(Read(*address));
            descriptor.availableDwordMask |= static_cast<std::uint8_t>(1u << dword);
            tables.ranges.emplace_back(*address, sizeof(std::uint32_t));
        }
        const auto buffer = decodeBufferDescriptor(descriptor);
        if (buffer.Type() != 0u) return std::nullopt;
        const auto low = ImageTableAbi::ScalarBufferDword(chase.readOffset, chase.readImmediate, buffer.GetSize());
        const auto high = ImageTableAbi::ScalarBufferDword(chase.readOffset, chase.readHighImmediate, buffer.GetSize());
        if (!low.has_value() || !high.has_value()) return std::nullopt;
        if (((buffer.Base48() + *low) & 3u) != 0u || ((buffer.Base48() + *high) & 3u) != 0u) return std::nullopt;
        if (!AddressAccessible(buffer.Base48() + *low) || !AddressAccessible(buffer.Base48() + *high)) return std::nullopt;
        tables.ranges.emplace_back(buffer.Base48() + *low, sizeof(std::uint32_t));
        tables.ranges.emplace_back(buffer.Base48() + *high, sizeof(std::uint32_t));
        return (static_cast<std::uint64_t>(Read(buffer.Base48() + *high)) << 32u) | Read(buffer.Base48() + *low);
    }

    template <typename ReadEntry>
    void ChaseClosure(const TableColumn& column, ColumnRecords& records, std::uint32_t limit, const ReadEntry& readEntry) {
        std::unordered_set<std::uint64_t> known;
        std::vector<std::uint64_t> frontier;
        for (std::uint32_t record = 0; record < records.keys; record++) {
            const auto pointer = records.pointers[record];
            if (pointer != ImageTableAbi::UncapturedPointer && known.insert(pointer).second) frontier.push_back(pointer);
        }
        for (std::uint32_t depth = 0; depth < column.pointerChaseDepth && !frontier.empty(); depth++) {
            std::vector<std::uint64_t> reached;
            for (const auto pointer : frontier) {
                for (const auto& chase : column.pointerChases) {
                    const auto next = Chase(pointer, chase);
                    if (!next.has_value() || *next == 0u || known.contains(*next)) continue;
                    if (records.keys >= limit) {
                        records.outside = true;
                        continue;
                    }
                    known.insert(*next);
                    records.states.push_back(RecordState::Read);
                    records.words.push_back(0u);
                    records.pointers.push_back(*next);
                    records.addresses.push_back(0u);
                    readEntry(records.keys++, *next);
                    reached.push_back(*next);
                }
            }
            frontier = std::move(reached);
        }
    }

    bool LayoutOnlyColumn(const TableColumn& column, std::uint32_t source) const {
        if (!runtime.bindlessImages || !BindlessLayoutOnly() || column.buffer || column.dynamic || column.selected) return false;
        if (column.sampler) {
            if (!BindlessLazy()) return false;
            bool paired = false;
            for (std::uint32_t resource = 0; resource < plan.info.images.size(); ++resource) {
                if (plan.info.images[resource].source == source) return false;
            }
            for (std::uint32_t index = 0; index < plan.info.samplers.size(); ++index) {
                const auto& sampler = plan.info.samplers[index];
                if (sampler.source != source) continue;
                if (sampler.table == NoTable || sampler.nestedTable) return false;
                for (const auto& pair : plan.info.sampledPairs) {
                    if (pair.sampler != index) continue;
                    if (pair.image >= plan.info.images.size() || plan.info.images[pair.image].table == NoTable || !ResourceMaterializer::BindlessImage(plan.info, plan.stage, pair.image)) return false;
                    paired = true;
                }
            }
            return paired;
        }
        bool used = false;
        for (std::uint32_t resource = 0; resource < plan.info.images.size(); ++resource) {
            if (plan.info.images[resource].source != source) continue;
            const auto& image = plan.info.images[resource];
            if (image.table == NoTable || !ResourceMaterializer::BindlessImage(plan.info, plan.stage, resource)) return false;
            if (runtime.normalizeImageView != nullptr && registeredSampledArrayCandidate(image)) return false;
            used = true;
        }
        return used && std::ranges::none_of(plan.info.samplers, [&](const SamplerResource& sampler) { return sampler.source == source; });
    }

    bool ColumnWritePending(const TableColumn& column, const ColumnRecords& records) const {
        if (runtime.pendingWrite == nullptr || records.keys == 0u || column.dwordCount == 0u) return false;
        if (static_cast<std::uint64_t>(column.addend) + static_cast<std::uint64_t>(records.keys - 1u) * column.stride > 0xffffffffull) return true;
        const std::uint64_t span = static_cast<std::uint64_t>(records.keys - 1u) * column.stride + (column.dwordCount - 1u) * 4u + 4u;
        if (column.address) {
            const auto first = ImageTableAbi::ScalarAddressDword(records.base, column.addend, column.offset);
            if (!first.has_value() || *first > std::numeric_limits<std::uint64_t>::max() - span) return true;
            return runtime.pendingWrite(runtime.userContext, *first, span);
        }
        const auto first = ImageTableAbi::ScalarBufferDword(column.addend, column.offset, records.size);
        if (!first.has_value() || *first >= records.size) return false;
        return runtime.pendingWrite(runtime.userContext, records.base + *first, std::min<std::uint64_t>(span, records.size - *first));
    }

    void WaitColumnWrite(std::uint64_t address, std::uint64_t bytes) const {
        if (runtime.pendingWrite == nullptr || bytes == 0u || !runtime.pendingWrite(runtime.userContext, address, bytes)) return;
        if (runtime.readWords != nullptr) {
            std::array<std::uint32_t, 8> words{};
            for (std::uint64_t offset = 0; offset < bytes; offset += words.size() * sizeof(std::uint32_t)) {
                const auto count = static_cast<std::uint32_t>(std::min<std::uint64_t>(bytes - offset, words.size() * sizeof(std::uint32_t)) / sizeof(std::uint32_t));
                if (count == 0u) break;
                if (!runtime.readWords(runtime.userContext, address + offset, words.data(), count)) throw std::runtime_error("image table: failed to read guest memory at 0x" + hexText(address + offset));
            }
            return;
        }
        for (std::uint64_t offset = 0; offset < bytes; offset += sizeof(std::uint32_t)) static_cast<void>(Read(address + offset));
    }

    void ReadColumn(const TableColumn& column, ColumnRecords& records, std::uint32_t limit, bool layoutOnly) {
        stamp = {};
        comparedRuns.clear();
        comparedWords.clear();
        wordsIndex.Clear();
        records.records = std::min(records.records, ImageTableAbi::KeyRecords(column.maxKey, column.stride));
        records.keys = std::min(records.records, limit);
        records.outside = records.keys < records.records;
        if (!column.keyDomains.empty() && records.keys != 0u) {
            Narrow(column, records);
        }
        const auto unread = [&] {
            if (!records.narrowed) records.states.assign(records.keys, RecordState::Read);
            records.words.assign(records.keys, 0u);
        };
        const auto end = records.base + records.size;
        if (column.indirect) {
            unread();
            if (layoutOnly) {
                tableCounters().layoutOnly.fetch_add(1, std::memory_order_relaxed);
                tables.layoutOnly = true;
                records.layoutOnly = true;
                DescriptorValue value;
                value.dwordCount = column.sampler || column.buffer ? 4u : 8u;
                value.availableDwordMask = static_cast<std::uint8_t>((1u << column.dwordCount) - 1u);
                records.distinct.push_back(value);
            }
            if (column.buffer || column.pointerKeyed) records.pointers.assign(records.keys, ImageTableAbi::UncapturedPointer);
            std::size_t slotCount = 16u;
            while (slotCount < static_cast<std::size_t>(records.keys) * 2u) slotCount *= 2u;
            pointerSlots.assign(slotCount, {0u, NoRecord});
            records.addresses.assign(records.keys, 0u);
            const auto readEntry = [&](std::uint32_t entry, std::uint64_t pointer) {
                for (const auto& hop : column.pointerHops) {
                    const auto low = ImageTableAbi::ScalarAddressDword(pointer, hop.offset, hop.immediate);
                    const auto high = ImageTableAbi::ScalarAddressDword(pointer, hop.offset, hop.immediate + 4u);
                    if (!low.has_value() || !high.has_value() || (*low & 3u) != 0u || *high != *low + sizeof(std::uint32_t) || !AddressAccessible(*low) || !AddressAccessible(*high)) {
                        records.states[entry] = RecordState::Unmapped;
                        return;
                    }
                    pointer = (static_cast<std::uint64_t>(Read(*high)) << 32u) | Read(*low);
                    tables.ranges.emplace_back(*low, 2u * sizeof(std::uint32_t));
                }
                if (column.buffer) records.pointers[entry] = pointer;
                if (layoutOnly) {
                    if (column.dwordCount == 0u) {
                        records.states[entry] = RecordState::Unmapped;
                        return;
                    }
                    std::uint64_t first = std::numeric_limits<std::uint64_t>::max();
                    std::uint64_t past = 0;
                    std::array<std::uint64_t, 8> addresses{};
                    bool contiguous = column.dwordCount > 1u && column.dwordCount <= addresses.size();
                    for (std::uint32_t dword = 0; contiguous && dword < column.dwordCount; dword++) {
                        const auto address = ImageTableAbi::ScalarAddressDword(pointer, column.indirectOffset, column.indirectImmediate + dword * 4u);
                        contiguous = address.has_value() && (*address & 3u) == 0u && (dword == 0u || *address == addresses[0] + dword * 4u);
                        if (contiguous) addresses[dword] = *address;
                    }
                    if (contiguous) {
                        for (std::uint32_t dword = 0; dword < column.dwordCount; dword++) {
                            if (!AddressAccessible(addresses[dword])) {
                                records.states[entry] = RecordState::Unmapped;
                                return;
                            }
                        }
                        WaitColumnWrite(addresses[0], static_cast<std::uint64_t>(column.dwordCount) * sizeof(std::uint32_t));
                        first = addresses[0];
                        past = addresses[0] + column.dwordCount * sizeof(std::uint32_t);
                    } else {
                        for (std::uint32_t dword = 0; dword < column.dwordCount; dword++) {
                            auto address = ImageTableAbi::ScalarAddressDword(pointer, column.indirectOffset, column.indirectImmediate + dword * 4u);
                            if (address.has_value() && (*address & 3u) != 0u) address.reset();
                            if (!address.has_value() || !AddressAccessible(*address)) {
                                records.states[entry] = RecordState::Unmapped;
                                return;
                            }
                            WaitColumnWrite(*address, sizeof(std::uint32_t));
                            first = std::min(first, *address);
                            past = std::max(past, *address + sizeof(std::uint32_t));
                        }
                    }
                    if (records.states[entry] != RecordState::Read) return;
                    records.words[entry] = 0u;
                    records.addresses[entry] = first;
                    tables.ranges.emplace_back(first, past - first);
                    if (column.buffer) records.readRanges.emplace_back(first, past - first);
                    return;
                }
                DescriptorValue value;
                value.dwordCount = column.sampler || column.buffer ? 4u : 8u;
                std::uint64_t first = std::numeric_limits<std::uint64_t>::max();
                std::uint64_t past = 0;
                std::array<std::uint64_t, 8> addresses{};
                bool contiguous = runtime.readWords != nullptr && column.dwordCount > 1u && column.dwordCount <= addresses.size();
                for (std::uint32_t dword = 0; contiguous && dword < column.dwordCount; dword++) {
                    const auto address = ImageTableAbi::ScalarAddressDword(pointer, column.indirectOffset, column.indirectImmediate + dword * 4u);
                    contiguous = address.has_value() && (*address & 3u) == 0u && (dword == 0u || *address == addresses[0] + dword * 4u);
                    if (contiguous) addresses[dword] = *address;
                }
                if (contiguous) {
                    const auto firstPage = addresses[0] & ~(PageBytes - 1u);
                    const bool onePage = ((addresses[column.dwordCount - 1u] & ~(PageBytes - 1u)) == firstPage) && AddressAccessible(addresses[0]) && wholePages.find(firstPage)->second;
                    for (std::uint32_t dword = onePage ? column.dwordCount : 0u; dword < column.dwordCount; dword++) {
                        if (!AddressAccessible(addresses[dword])) {
                            records.states[entry] = RecordState::Unmapped;
                            break;
                        }
                    }
                    indirectDword = 0u;
                    accessibleChecks = 0u;
                    if (records.states[entry] == RecordState::Read) {
                        if (runtime.descriptorScope != nullptr) static_cast<void>(runtime.descriptorScope(runtime.userContext, static_cast<std::size_t>(column.dwordCount) * sizeof(std::uint32_t)));
                        const bool ok = runtime.readWords(runtime.userContext, addresses[0], value.dwords.data(), column.dwordCount);
                        if (runtime.descriptorScope != nullptr) static_cast<void>(runtime.descriptorScope(runtime.userContext, 0u));
                        if (!ok) throw std::runtime_error("image table: failed to read guest memory at 0x" + hexText(addresses[0]));
                        value.availableDwordMask = static_cast<std::uint8_t>((1u << column.dwordCount) - 1u);
                        first = addresses[0];
                        past = addresses[0] + column.dwordCount * sizeof(std::uint32_t);
                    }
                }
                for (std::uint32_t dword = 0; !contiguous && dword < column.dwordCount; dword++) {
                    auto address = ImageTableAbi::ScalarAddressDword(pointer, column.indirectOffset, column.indirectImmediate + dword * 4u);
                    if (address.has_value() && (*address & 3u) != 0u) address.reset();
                    if (!address.has_value() || !AddressAccessible(*address)) {
                        records.states[entry] = RecordState::Unmapped;
                        return;
                    }
                    value.dwords[dword] = Read(*address);
                    value.availableDwordMask |= static_cast<std::uint8_t>(1u << dword);
                    first = std::min(first, *address);
                    past = std::max(past, *address + sizeof(std::uint32_t));
                }
                if (records.states[entry] != RecordState::Read) return;
                records.words[entry] = WordsIndex(records, value);
                records.addresses[entry] = first;
                tables.ranges.emplace_back(first, past - first);
                if (column.buffer) records.readRanges.emplace_back(first, past - first);
            };
            for (std::uint32_t record = 0; record < records.keys; record++) {
                if (records.states[record] != RecordState::Read) continue;
                const auto offset = column.addend + record * column.stride;
                const auto lowWord = ImageTableAbi::ScalarBufferDword(offset, column.offset, records.size);
                const auto highWord = ImageTableAbi::ScalarBufferDword(offset, column.offset + 4u, records.size);
                if (!lowWord.has_value() || !highWord.has_value() || !PageAccessible(records.base + *lowWord, records.base, end) || !PageAccessible(records.base + *highWord, records.base, end)) {
                    records.states[record] = RecordState::Unmapped;
                    continue;
                }
                const std::uint64_t pointer = (static_cast<std::uint64_t>(Read(records.base + *highWord)) << 32u) | Read(records.base + *lowWord);
                auto slot = static_cast<std::size_t>((pointer * 0x9e3779b97f4a7c15ull) >> 32u) & (slotCount - 1u);
                while (pointerSlots[slot].second != NoRecord && pointerSlots[slot].first != pointer) slot = (slot + 1u) & (slotCount - 1u);
                if (const auto seen = pointerSlots[slot].second; seen != NoRecord) {
                    records.states[record] = records.states[seen];
                    records.words[record] = records.words[seen];
                    records.addresses[record] = records.addresses[seen];
                    if (column.buffer || column.pointerKeyed) records.pointers[record] = records.pointers[seen];
                    continue;
                }
                pointerSlots[slot] = {pointer, record};
                if (column.pointerKeyed) records.pointers[record] = pointer;
                readEntry(record, pointer);
            }
            if (column.pointerKeyed && column.pointerChaseDepth != 0u) ChaseClosure(column, records, limit, readEntry);
            return;
        }
        if (layoutOnly && !ColumnWritePending(column, records)) {
            ReadLayout(column, records);
            return;
        }
        const bool memoized = TableSnapshotReuse() && !records.narrowed && records.keys != 0u;
        const auto key = memoized ? KeyOf(column, records) : ColumnKey{};
        if (memoized && Reuse(key, column, records, false)) return;
        if (memoized && !column.address && records.size != 0u && runtime.stampWrites != nullptr) {
            const auto span = std::min<std::uint64_t>(records.size, static_cast<std::uint64_t>(column.addend) + column.offset + static_cast<std::uint64_t>(records.keys) * column.stride + column.dwordCount * 4u);
            stamp = runtime.stampWrites(runtime.userContext, records.base, span);
        } else if (memoized && column.address && runtime.stampWrites != nullptr) {
            const auto& memos = ColumnMemos();
            const auto found = std::find_if(memos.begin(), memos.end(), [&](const ColumnMemo& entry) { return entry.key == key; });
            if (found != memos.end() && found->read->low < found->read->high) stamp = runtime.stampWrites(runtime.userContext, found->read->low, found->read->high - found->read->low);
        }
        if (memoized && Reuse(key, column, records, true)) return;
        unread();
        auto walk = WalkColumn(column, records, nullptr);
        std::vector<std::uint32_t> read;
        if (!comparedWords.empty() && walk.runs == comparedRuns) {
            read = std::move(comparedWords);
        } else {
            read.resize(walk.total);
            ReadRuns(walk.runs, read, column.dwordCount);
        }
        IndexRecords(column, records, walk, &read);
        const bool ranged = column.address && walk.low < walk.high;
        if (ranged) tables.ranges.emplace_back(walk.low, walk.high - walk.low);
        ResourceMaterializer::MergeRanges(records.readRanges);
        Seal(records);
        if (memoized) Remember(key, records, std::move(walk.runs), std::move(read), ranged ? walk.low : 0u, ranged ? walk.high : 0u);
    }

    static constexpr auto Untaken = std::numeric_limits<std::uint32_t>::max();

    struct ColumnWalk {
        std::vector<std::uint32_t> whole;
        std::vector<std::pair<std::uint32_t, std::array<std::uint32_t, 8>>> split;
        std::vector<std::pair<std::uint64_t, std::uint32_t>> runs;
        std::uint32_t total = 0;
        std::uint64_t low = std::numeric_limits<std::uint64_t>::max();
        std::uint64_t high = 0;
    };

    struct LayoutChecks {
        std::vector<std::pair<std::uint64_t, bool>> pages;
        std::vector<std::pair<std::uint64_t, bool>> words;
    };

    static ColumnKey KeyOf(const TableColumn& column, const ColumnRecords& records) {
        std::uint64_t domainHash = 0;
        if (records.narrowed) {
            domainHash = 0xcbf29ce484222325ull;
            for (const auto state : records.states) domainHash = (domainHash ^ static_cast<std::uint8_t>(state)) * 0x100000001b3ull;
        }
        return {records.base, records.size, records.records, records.keys, column.stride, column.addend, column.offset, column.dwordCount, column.maxKey, column.foldedAddend, column.foldedCarry, column.address, column.sampler, records.narrowed, domainHash};
    }

    ColumnWalk WalkColumn(const TableColumn& column, ColumnRecords& records, LayoutChecks* checks) {
        ColumnWalk walk;
        walk.whole.assign(records.keys, Untaken);
        const auto end = records.base + records.size;
        std::uint64_t checkedPage = std::numeric_limits<std::uint64_t>::max();
        bool checkedAccessible = false;
        const auto accessible = [&](std::uint64_t address) {
            if (column.address) return checks != nullptr ? CheckedAddressAccessible(address, *checks) : AddressAccessible(address);
            const auto page = address & ~(PageBytes - 1u);
            if (page != checkedPage) {
                checkedPage = page;
                checkedAccessible = PageAccessible(address, records.base, end);
                if (checks != nullptr) checks->pages.emplace_back(page, checkedAccessible);
            }
            return checkedAccessible;
        };
        const auto wholeAccessible = [&](std::uint64_t address) {
            if (!column.address) return accessible(address);
            return checks != nullptr ? CheckedPageAccessible(address, *checks) : WholePageAccessible(address);
        };
        const auto locate = [&](std::uint32_t offset, std::uint32_t immediate) -> std::optional<std::uint64_t> {
            if (column.address) return ImageTableAbi::ScalarAddressDword(records.base, offset, immediate);
            const auto position = ImageTableAbi::ScalarBufferDword(offset, immediate, records.size);
            return position.has_value() ? std::optional<std::uint64_t>(records.base + *position) : std::nullopt;
        };
        const auto take = [&](std::uint64_t address, std::uint32_t words) {
            if (!walk.runs.empty() && address > walk.runs.back().first && address - walk.runs.back().first == static_cast<std::uint64_t>(walk.runs.back().second) * 4u) {
                walk.runs.back().second += words;
            } else {
                walk.runs.emplace_back(address, words);
            }
            if (column.address) records.readRanges.emplace_back(address, static_cast<std::uint64_t>(words) * sizeof(std::uint32_t));
            walk.low = std::min(walk.low, address);
            walk.high = std::max(walk.high, address + static_cast<std::uint64_t>(words) * sizeof(std::uint32_t));
            walk.total += words;
            return walk.total - words;
        };
        const auto last = (column.dwordCount - 1u) * 4u;
        for (std::uint32_t record = 0; record < records.keys; record++) {
            if (records.states[record] != RecordState::Read) continue;
            const auto offset = column.addend + record * column.stride;
            if (offset >= column.foldedAddend && offset > 0xffffffffu - column.foldedCarry) {
                records.states[record] = RecordState::Carried;
                continue;
            }
            const auto head = locate(offset, column.offset);
            const auto tail = locate(offset, column.offset + last);
            if (head.has_value() && tail.has_value() && (*head & 3u) == 0u && *tail > *head && *tail - *head == last && wholeAccessible(*head) && wholeAccessible(*tail)) {
                walk.whole[record] = take(*head, column.dwordCount);
                continue;
            }
            std::array<std::uint32_t, 8> slots;
            slots.fill(Untaken);
            for (std::uint32_t dword = 0; dword < column.dwordCount; dword++) {
                auto address = locate(offset, column.offset + dword * 4u);
                if (column.address && address.has_value() && (*address & 3u) != 0u) address.reset();
                if (!address.has_value() && !column.address) continue;
                if (!address.has_value() || !accessible(*address)) {
                    records.states[record] = RecordState::Unmapped;
                    break;
                }
                slots[dword] = take(*address, 1u);
            }
            if (records.states[record] == RecordState::Read) walk.split.emplace_back(record, slots);
        }
        return walk;
    }

    bool CheckedPageAccessible(std::uint64_t address, LayoutChecks& checks) {
        const auto page = address & ~(PageBytes - 1u);
        const bool accessible = WholePageAccessible(page);
        if (checks.pages.empty() || checks.pages.back().first != page) checks.pages.emplace_back(page, accessible);
        return accessible;
    }

    bool CheckedAddressAccessible(std::uint64_t address, LayoutChecks& checks) {
        if (CheckedPageAccessible(address, checks)) return true;
        const bool accessible = Accessible(address, sizeof(std::uint32_t));
        checks.words.emplace_back(address, accessible);
        return accessible;
    }

    void IndexRecords(const TableColumn& column, ColumnRecords& records, const ColumnWalk& walk, const std::vector<std::uint32_t>* read) {
        auto next = walk.split.begin();
        for (std::uint32_t record = 0; record < records.keys; record++) {
            if (records.states[record] != RecordState::Read) continue;
            DescriptorValue value;
            value.dwordCount = column.sampler || column.buffer ? 4u : 8u;
            if (walk.whole[record] != Untaken) {
                if (read != nullptr) std::copy_n(read->begin() + walk.whole[record], column.dwordCount, value.dwords.begin());
                value.availableDwordMask = static_cast<std::uint8_t>((1u << column.dwordCount) - 1u);
            } else {
                for (std::uint32_t dword = 0; dword < column.dwordCount; dword++) {
                    if (next->second[dword] == Untaken) continue;
                    if (read != nullptr) value.dwords[dword] = (*read)[next->second[dword]];
                    value.availableDwordMask |= static_cast<std::uint8_t>(1u << dword);
                }
                ++next;
            }
            records.words[record] = WordsIndex(records, value);
        }
    }

    bool LazyLinearColumn(const TableColumn& column, const ColumnRecords& records) const {
        if (!BindlessLazy() || !BindlessLayoutOnly() || column.address || column.indirect || column.selected || column.buffer || column.dynamic || column.pointerKeyed) return false;
        if (!column.pointerHops.empty() || !column.pointerChases.empty() || column.foldedCarry != 0u || records.nested) return false;
        if (records.narrowed && std::any_of(records.states.begin(), records.states.end(), [](RecordState state) { return state != RecordState::Read; })) return false;
        if (column.stride == 0u || (column.stride & 3u) != 0u || (column.addend & 3u) != 0u || (column.offset & 3u) != 0u) return false;
        if (column.dwordCount == 0u || column.dwordCount > 8u || column.stride < column.dwordCount * 4u) return false;
        if (records.keys == 0u || records.size == 0u || records.records < records.keys) return false;
        if (records.base > std::numeric_limits<std::uint64_t>::max() - records.size) return false;
        const auto lastOffset = static_cast<std::uint64_t>(column.addend) + column.offset + static_cast<std::uint64_t>(records.keys - 1u) * column.stride;
        const auto bytes = static_cast<std::uint64_t>(column.dwordCount) * sizeof(std::uint32_t);
        return lastOffset <= 0xffffffffull && lastOffset <= std::numeric_limits<std::uint64_t>::max() - bytes && lastOffset + bytes <= 0x100000000ull && lastOffset + bytes <= records.size;
    }

    bool ReadLayoutLinear(const TableColumn& column, ColumnRecords& records) {
        if (!LazyLinearColumn(column, records)) return false;
        const bool memoized = TableSnapshotReuse();
        const auto key = KeyOf(column, records);
        const std::vector<std::uint64_t> outside;
        if (memoized && ReuseLayout(key, records, outside, true)) return true;
        const auto firstOffset = static_cast<std::uint64_t>(column.addend) + column.offset;
        const auto lastOffset = firstOffset + static_cast<std::uint64_t>(records.keys - 1u) * column.stride + static_cast<std::uint64_t>(column.dwordCount) * sizeof(std::uint32_t);
        const auto first = records.base + firstOffset;
        const auto last = records.base + lastOffset;
        if (first > last) return false;
        const auto firstPage = first & ~(PageBytes - 1u);
        if ((last - 1u) / PageBytes - firstPage / PageBytes + 1u > LazyLinearPageLimit) return false;
        LayoutChecks checks;
        for (auto page = firstPage; page < last;) {
            const bool accessible = PageAccessible(page, records.base, records.base + records.size);
            checks.pages.emplace_back(page, accessible);
            if (!accessible) return false;
            if (page > std::numeric_limits<std::uint64_t>::max() - PageBytes) break;
            page += PageBytes;
        }
        records.contents = {};
        records.contents.codes = SharedValues<std::uint32_t>(std::vector<std::uint32_t>(records.keys, 0u));
        DescriptorValue value;
        value.dwordCount = column.sampler || column.buffer ? 4u : 8u;
        value.availableDwordMask = static_cast<std::uint8_t>((1u << column.dwordCount) - 1u);
        records.contents.words = SharedValues<DescriptorValue>(std::vector<DescriptorValue>{value});
        records.sealed = true;
        if (memoized) RememberLayout(key, records, true, std::move(checks), std::vector<std::uint64_t>{}, 0u, 0u);
        return true;
    }

    void ReadLayout(const TableColumn& column, ColumnRecords& records) {
        tableCounters().layoutOnly.fetch_add(1, std::memory_order_relaxed);
        tables.layoutOnly = true;
        records.layoutOnly = true;
        if (ReadLayoutLinear(column, records)) {
            records.lazyLinear = true;
            return;
        }
        if (!records.narrowed) {
            records.states.assign(records.keys, RecordState::Read);
        } else {
            for (auto& state : records.states) {
                if (state != RecordState::OutsideDomain) state = RecordState::Read;
            }
        }
        records.words.assign(records.keys, 0u);
        const bool memoized = TableSnapshotReuse() && records.keys != 0u;
        const auto key = memoized ? KeyOf(column, records) : ColumnKey{};
        std::vector<std::uint64_t> outside;
        if (memoized && records.narrowed) {
            outside.assign((records.keys + 63u) / 64u, 0u);
            for (std::uint32_t record = 0; record < records.keys; ++record) {
                if (records.states[record] == RecordState::OutsideDomain) outside[record / 64u] |= std::uint64_t{1} << (record % 64u);
            }
        }
        if (memoized && ReuseLayout(key, records, outside, false)) return;
        LayoutChecks checks;
        const auto walk = WalkColumn(column, records, &checks);
        IndexRecords(column, records, walk, nullptr);
        const bool ranged = column.address && walk.low < walk.high;
        if (ranged) tables.ranges.emplace_back(walk.low, walk.high - walk.low);
        ResourceMaterializer::MergeRanges(records.readRanges);
        Seal(records);
        if (memoized) RememberLayout(key, records, false, std::move(checks), std::move(outside), ranged ? walk.low : 0u, ranged ? walk.high : 0u);
    }

    bool LayoutHolds(const LayoutMemo& memo) {
        for (const auto& [page, accessible] : memo.pages) {
            bool current = false;
            if (memo.key.address) {
                current = WholePageAccessible(page);
            } else {
                const auto first = std::max(page, memo.key.base);
                const auto last = std::min(page + PageBytes, memo.key.base + memo.key.size);
                current = first < last && Accessible(first, last - first);
            }
            if (current != accessible) return false;
        }
        for (const auto& [address, accessible] : memo.words) {
            if (Accessible(address, sizeof(std::uint32_t)) != accessible) return false;
        }
        return true;
    }

    bool ReuseLayout(const ColumnKey& key, ColumnRecords& records, const std::vector<std::uint64_t>& outside, bool lazyLinear) {
        auto& memos = LayoutMemos();
        const auto found = std::find_if(memos.begin(), memos.end(), [&](const LayoutMemo& entry) { return entry.key == key && entry.outside == outside && entry.lazyLinear == lazyLinear; });
        if (found == memos.end() || !LayoutHolds(*found)) return false;
        records.contents = found->contents;
        records.lazyLinear = found->lazyLinear;
        records.sealed = true;
        if (found->low < found->high) tables.ranges.emplace_back(found->low, found->high - found->low);
        tableCounters().layoutReused.fetch_add(1, std::memory_order_relaxed);
        tableReuseTotals().layoutShared.fetch_add(1, std::memory_order_relaxed);
        std::rotate(memos.begin(), found, found + 1);
        return true;
    }

    void RememberLayout(const ColumnKey& key, const ColumnRecords& records, bool lazyLinear, LayoutChecks&& checks, std::vector<std::uint64_t>&& outside, std::uint64_t low, std::uint64_t high) {
        auto& memos = LayoutMemos();
        auto found = std::find_if(memos.begin(), memos.end(), [&](const LayoutMemo& entry) { return entry.key == key && entry.outside == outside && entry.lazyLinear == lazyLinear; });
        if (found == memos.end()) found = memos.emplace(memos.end());
        std::sort(checks.pages.begin(), checks.pages.end());
        checks.pages.erase(std::unique(checks.pages.begin(), checks.pages.end()), checks.pages.end());
        std::sort(checks.words.begin(), checks.words.end());
        checks.words.erase(std::unique(checks.words.begin(), checks.words.end()), checks.words.end());
        found->key = key;
        found->pages = std::move(checks.pages);
        found->words = std::move(checks.words);
        found->outside = std::move(outside);
        found->contents = records.contents;
        found->low = low;
        found->high = high;
        found->lazyLinear = lazyLinear;
        if (found->Footprint() > ColumnMemoWords) {
            memos.erase(found);
            return;
        }
        std::rotate(memos.begin(), found, found + 1);
        std::size_t kept = 0;
        std::size_t footprint = 0;
        while (kept < memos.size() && kept < ColumnMemoEntries && footprint + memos[kept].Footprint() <= ColumnMemoWords) footprint += memos[kept++].Footprint();
        memos.resize(kept);
    }

    void ReadRuns(const std::vector<std::pair<std::uint64_t, std::uint32_t>>& runs, std::vector<std::uint32_t>& read, std::uint32_t descriptorDwords) const {
        const auto scopeBytes = descriptorDwords > 1u ? static_cast<std::size_t>(descriptorDwords) * sizeof(std::uint32_t) : 0u;
        bool completed = false;
        for (std::uint32_t attempt = 0; attempt < 3u; ++attempt) {
            const SrtForceSyncScope forceSync(runtime, attempt == 2u);
            const auto invalidationsBefore = runtime.descriptorScope != nullptr ? runtime.descriptorScope(runtime.userContext, 0u) : 0u;
            std::size_t at = 0;
            for (const auto& [address, count] : runs) {
                if (runtime.readWords != nullptr) {
                    if (runtime.descriptorScope != nullptr) static_cast<void>(runtime.descriptorScope(runtime.userContext, scopeBytes));
                    const bool ok = runtime.readWords(runtime.userContext, address, read.data() + at, count);
                    if (runtime.descriptorScope != nullptr) static_cast<void>(runtime.descriptorScope(runtime.userContext, 0u));
                    if (!ok) throw std::runtime_error("image table: failed to read guest memory at 0x" + hexText(address));
                } else {
                    for (std::uint32_t word = 0; word < count; word++) {
                        if (runtime.descriptorScope != nullptr && descriptorDwords > 1u) {
                            const auto remaining = std::min<std::uint32_t>(descriptorDwords - (word % descriptorDwords), count - word);
                            static_cast<void>(runtime.descriptorScope(runtime.userContext, static_cast<std::size_t>(remaining) * sizeof(std::uint32_t)));
                        }
                        read[at + word] = Read(address + word * 4u);
                        if (runtime.descriptorScope != nullptr) static_cast<void>(runtime.descriptorScope(runtime.userContext, 0u));
                        if (runtime.descriptorScope != nullptr && runtime.descriptorScope(runtime.userContext, 0u) != invalidationsBefore) break;
                    }
                }
                if (runtime.descriptorScope != nullptr && runtime.descriptorScope(runtime.userContext, 0u) != invalidationsBefore) break;
                at += count;
            }
            if (runtime.descriptorScope == nullptr || runtime.descriptorScope(runtime.userContext, 0u) == invalidationsBefore) {
                completed = true;
                break;
            }
        }
        if (!completed) throw std::runtime_error("image table: descriptor snapshot did not stabilize");
        tableReuseTotals().wordsRead.fetch_add(read.size(), std::memory_order_relaxed);
    }

    bool WholePageAccessible(std::uint64_t address) {
        const auto [found, inserted] = wholePages.try_emplace(address & ~(PageBytes - 1u), false);
        if (inserted) found->second = Accessible(address & ~(PageBytes - 1u), PageBytes);
        return found->second;
    }

    bool Unwritten(const ColumnMemo& memo) const {
        if (runtime.unchangedSince == nullptr || runtime.supplyWords == nullptr || memo.read->low >= memo.read->high) return false;
        const auto vouched = LoadStamp(*memo.read);
        if (vouched.generation == 0u || !runtime.unchangedSince(runtime.userContext, memo.read->low, memo.read->high - memo.read->low, vouched)) return false;
        return runtime.supplyWords(runtime.userContext, memo.read);
    }

    bool Compared(const TableColumn& column, const ColumnRecords& records, ColumnMemo& memo) {
        const auto end = records.base + records.size;
        for (const auto& [address, count] : memo.read->runs) {
            const auto past = address + static_cast<std::uint64_t>(count) * sizeof(std::uint32_t);
            for (auto page = address & ~(PageBytes - 1u); page < past; page += PageBytes) {
                const auto first = std::max(page, address);
                if (column.address ? !WholePageAccessible(first) : !PageAccessible(first, records.base, end)) return false;
            }
        }
        std::vector<std::uint32_t> read(memo.read->words.size());
        ReadRuns(memo.read->runs, read, column.dwordCount);
        if (read != memo.read->words) {
            comparedRuns = memo.read->runs;
            comparedWords = std::move(read);
            return false;
        }
        StoreStamp(*memo.read, stamp);
        return true;
    }

    void Apply(const TableColumn& column, ColumnRecords& records, const ColumnMemo& memo) {
        records.contents = memo.contents;
        records.sealed = true;
        if (column.address && memo.low < memo.high) tables.ranges.emplace_back(memo.low, memo.high - memo.low);
    }

    bool Reuse(const ColumnKey& key, const TableColumn& column, ColumnRecords& records, bool compare) {
        auto& memos = ColumnMemos();
        const auto found = std::find_if(memos.begin(), memos.end(), [&](const ColumnMemo& entry) { return entry.key == key; });
        if (found == memos.end()) return false;
        auto& counters = tableCounters();
        auto& totals = tableReuseTotals();
        if (!compare && Unwritten(*found)) {
            counters.reusedUnwritten.fetch_add(1, std::memory_order_relaxed);
            totals.unwritten.fetch_add(1, std::memory_order_relaxed);
        } else if (compare && Compared(column, records, *found)) {
            counters.reusedCompared.fetch_add(1, std::memory_order_relaxed);
            totals.compared.fetch_add(1, std::memory_order_relaxed);
        } else {
            return false;
        }
        Apply(column, records, *found);
        totals.shared.fetch_add(1, std::memory_order_relaxed);
        std::rotate(memos.begin(), found, found + 1);
        return true;
    }

    void Remember(const ColumnKey& key, const ColumnRecords& records, std::vector<std::pair<std::uint64_t, std::uint32_t>>&& runs, std::vector<std::uint32_t>&& words, std::uint64_t low, std::uint64_t high) {
        if (records.contents.poisoned != records.contents.carried) return;
        auto& memos = ColumnMemos();
        auto found = std::find_if(memos.begin(), memos.end(), [&](const ColumnMemo& entry) { return entry.key == key; });
        if (found == memos.end()) found = memos.emplace(memos.end());
        auto& memo = *found;
        memo.key = key;
        std::uint64_t first = std::numeric_limits<std::uint64_t>::max();
        std::uint64_t past = 0;
        std::uint64_t total = 0;
        bool ordered = !runs.empty();
        for (const auto& [address, count] : runs) {
            const auto bytes = static_cast<std::uint64_t>(count) * sizeof(std::uint32_t);
            ordered = ordered && count != 0u && address % sizeof(std::uint32_t) == 0u && address >= past && address <= std::numeric_limits<std::uint64_t>::max() - bytes;
            first = std::min(first, address);
            past = std::max(past, address + bytes);
            total += count;
        }
        ordered = ordered && total == words.size();
        memo.read = std::make_shared<const SrtGuestWords>(SrtGuestWords{std::move(runs), std::move(words), std::make_shared<SrtStampCell>(), first < past ? first : 0u, first < past ? past : 0u, ordered});
        StoreStamp(*memo.read, stamp);
        memo.contents = records.contents;
        memo.low = low;
        memo.high = high;
        if (memo.Footprint() > ColumnMemoWords) {
            memos.erase(found);
            return;
        }
        std::rotate(memos.begin(), found, found + 1);
        std::size_t kept = 0;
        std::size_t footprint = 0;
        while (kept < memos.size() && kept < ColumnMemoEntries && footprint + memos[kept].Footprint() <= ColumnMemoWords) footprint += memos[kept++].Footprint();
        memos.resize(kept);
    }

    ImageTableColumnSnapshot CopyRecords(const ColumnRecords& records) {
        ImageTableColumnSnapshot out;
        out.base = records.base;
        out.size = records.size;
        out.records = records.records;
        out.keys = records.keys;
        out.fault = records.fault;
        out.outside = records.outside;
        out.nested = records.nested;
        out.layoutOnly = records.layoutOnly;
        out.lazyLinear = records.lazyLinear;
        if (!records.pointers.empty()) out.pointers = SharedValues<std::uint64_t>(records.pointers);
        out.codes = records.contents.codes;
        out.words = records.contents.words;
        out.readRanges = records.contents.readRanges;
        out.addresses = records.addresses;
        auto& counters = tableCounters();
        if (records.fault != 0u) counters.poison[records.fault & ~ImageTableAbi::PoisonFlag].fetch_add(1, std::memory_order_relaxed);
        if (records.contents.unmapped != 0u) counters.poison[static_cast<std::size_t>(PoisonReason::Unmapped)].fetch_add(records.contents.unmapped, std::memory_order_relaxed);
        if (records.contents.carried != 0u) counters.poison[static_cast<std::size_t>(PoisonReason::OffsetCarry)].fetch_add(records.contents.carried, std::memory_order_relaxed);
        return out;
    }

    void NestedColumn(const TableColumn& column, ColumnRecords& records) {
        const auto& parent = Column(column.heapSource);
        records = parent;
        records.readRanges = parent.contents.readRanges.Copy();
        records.contents = {};
        records.sealed = false;
        records.nested = true;
        std::map<std::array<std::uint32_t, 8>, std::uint32_t> children;
        for (std::uint32_t key = 0; key < records.keys; ++key) {
            if (records.states[key] != RecordState::Read) continue;
            const auto value = parent.contents.words.at(records.words[key]);
            if (value.dwordCount != 4u || value.availableDwordMask != 0x0fu) {
                records.states[key] = RecordState::Unmapped;
                continue;
            }
            if (const auto found = children.find(value.dwords); found != children.end()) {
                records.words[key] = found->second;
                continue;
            }
            NestedChild child;
            child.column = &column;
            const auto heap = decodeBufferDescriptor(value);
            if (heap.Type() != 0u) {
                child.fault = ImageTableAbi::PoisonCode(static_cast<std::uint32_t>(PoisonReason::NotBuffer));
            } else {
                child.base = ImageTableAbi::ScalarBufferBase(heap.Base48());
                child.size = heap.GetSize();
                child.records = std::min(ImageTableAbi::ScalarBufferRecords(column.addend, column.stride, column.offset, child.size), ImageTableAbi::KeyRecords(column.maxKey, column.stride));
                if (child.size != 0u) {
                    tables.ranges.emplace_back(child.base, child.size);
                    records.readRanges.emplace_back(child.base, child.size);
                }
            }
            const auto index = static_cast<std::uint32_t>(nestedChildren.size());
            nestedChildren.push_back(child);
            children.emplace(value.dwords, index);
            records.words[key] = index;
        }
    }

    std::vector<std::uint32_t> NestedKeyLimits() const {
        std::vector<std::uint32_t> limits;
        limits.reserve(nestedChildren.size());
        std::uint64_t wanted = 0;
        for (const auto& child : nestedChildren) {
            limits.push_back(child.records);
            wanted += child.records;
        }
        if (wanted <= ImageTableAbi::MaxNestedKeys) return limits;
        auto ascending = limits;
        std::sort(ascending.begin(), ascending.end());
        std::uint32_t remaining = ImageTableAbi::MaxNestedKeys;
        auto unserved = static_cast<std::uint32_t>(ascending.size());
        for (const auto records : ascending) {
            if (records > remaining / unserved) break;
            remaining -= records;
            --unserved;
        }
        const auto share = remaining / unserved;
        auto extra = remaining % unserved;
        for (auto& limit : limits) {
            if (limit <= share) continue;
            limit = share;
            if (extra != 0u) {
                ++limit;
                --extra;
            }
        }
        return limits;
    }

    void ReadNestedChildren() {
        const auto limits = NestedKeyLimits();
        tables.nested.reserve(nestedChildren.size());
        for (std::size_t index = 0; index < nestedChildren.size(); ++index) {
            const auto& child = nestedChildren[index];
            ColumnRecords records;
            records.base = child.base;
            records.size = child.size;
            records.records = child.records;
            records.fault = child.fault;
            if (records.fault == 0u) ReadColumn(*child.column, records, limits[index], false);
            if (!records.sealed) Seal(records);
            tables.nested.push_back(CopyRecords(records));
        }
    }

    void Snapshot(std::uint32_t source, std::uint32_t table) {
        const auto& column = *plan.descriptorSources.at(source).tableColumn;
        const auto& records = Column(source);
        auto& out = tables.tables.at(table);
        out = CopyRecords(records);
        out.pointerKeyed = column.pointerKeyed;
        out.pointer = column.address;
        out.indirect = column.indirect;
        out.addend = column.addend;
        out.stride = column.stride;
        out.offset = column.offset;
        out.dwords = column.dwordCount;
        const bool linear = !column.indirect && !column.selected && column.pointerHops.empty() && !records.nested && column.foldedCarry == 0u && column.stride != 0u && (column.stride & 3u) == 0u && (column.addend & 3u) == 0u;
        const auto span = static_cast<std::uint64_t>(column.addend) + static_cast<std::uint64_t>(records.keys) * column.stride;
        if (linear && column.address && span <= 0xffffffffull) {
            if (const auto start = ImageTableAbi::ScalarAddressDword(records.base, column.addend, column.offset)) {
                out.recordStart = *start;
                out.recordStride = column.stride;
                out.recordBytes = column.dwordCount * 4u;
            }
        } else if (linear && !column.address && records.size != 0u && (column.offset & 3u) == 0u && span + column.offset <= 0xffffffffull && static_cast<std::uint64_t>(column.offset) + static_cast<std::uint64_t>(column.dwordCount) * 4u <= 0xffffffffull) {
            out.recordStart = records.base + column.addend + column.offset;
            out.recordStride = column.stride;
            out.recordBytes = column.dwordCount * 4u;
        }
        for (std::uint32_t resource = 0; resource < plan.info.images.size(); ++resource) {
            const auto& image = plan.info.images[resource];
            if (image.table != table || !registeredSampledArrayCandidate(image) || runtime.normalizeImageView == nullptr) continue;
            auto effectiveWords = records.contents.words.Copy();
            std::vector<RegisteredImageView> identities;
            identities.reserve(effectiveWords.size());
            for (auto& words : effectiveWords) words = gcnTableImageWords(words, GcnGuestShaders());
            for (std::uint32_t record = 0; record < effectiveWords.size(); ++record) normalizeRegisteredImageView(image, runtime, plan.maxImageArrayLayers, resource, record, effectiveWords[record], identities);
            out.resourceViews.push_back({resource, SharedValues<DescriptorValue>(std::move(effectiveWords)), std::move(identities)});
        }
        tableCounters().keys.fetch_add(records.keys, std::memory_order_relaxed);
        if (TableTraced()) {
            const auto poison = static_cast<std::uint32_t>(std::count_if(out.codes.begin(), out.codes.end(), [](auto code) { return (code & ImageTableAbi::PoisonFlag) != 0u; }));
            traceTable(plan, table, column, {records.base, records.size, records.records, records.keys, poison, records.narrowed});
        }
    }

    struct ParentScan {
        TableColumn column;
        std::uint64_t base = 0;
        std::uint64_t size = 0;
        std::uint32_t keys = 0;
    };

    struct NestedChild {
        const TableColumn* column = nullptr;
        std::uint64_t base = 0;
        std::uint64_t size = 0;
        std::uint32_t records = 0;
        std::uint32_t fault = 0;
    };

    const IrResourcePlan& plan;
    const SrtRuntime& runtime;
    SrtWalker& walker;
    const std::vector<std::uint8_t>& activeSources;
    ImageTableSnapshot& tables;
    std::uint32_t parentKeysRemaining = ImageTableAbi::MaxParentKeys;
    std::vector<NestedChild> nestedChildren;
    std::vector<ParentScan> parentScans;
    std::map<std::uint32_t, ColumnRecords> columns;
    HashScratchIndex wordsIndex{threadScratch<HashSlot, WordsIndexTag>()};
    std::unordered_map<PageRangeKey, bool, PageRangeKeyHash> pages;
    std::unordered_map<std::uint64_t, bool> wholePages;
    SrtWriteStamp stamp;
    std::vector<std::pair<std::uint64_t, std::uint32_t>> comparedRuns;
    std::vector<std::uint32_t> comparedWords;
    std::vector<std::uint32_t> keyWords;
};

void materializeSnapshot(const IrResourcePlan& plan, const SrtRuntime& runtime, SrtWalker& walker, ResourceSnapshot& snapshot, std::vector<std::uint8_t>& activeSources) {
    snapshot = ResourceSnapshot{};
    snapshot.imageAllocationGeneration = runtime.imageViewGeneration != nullptr ? runtime.imageViewGeneration(runtime.userContext) : 0u;
    if (plan.uniformFill.fill.kind != UniformFillKind::None) {
        const auto words = plan.uniformFill.fill.words;
        if (words == 0u || words > plan.uniformFill.values.size()) {
            throw std::runtime_error("uniform fill plan has an invalid word count");
        }
        std::array<std::uint32_t, 4> stored{};
        walker.EvaluateUniformValues(plan, std::span(plan.uniformFill.values).first(words), runtime, std::span(stored).first(words));
        for (std::uint32_t i = 1; i < words; i++) {
            if (stored[i] != stored[0]) {
                throw std::runtime_error("uniform fill values diverge at runtime");
            }
        }
        snapshot.uniformFill = plan.uniformFill.fill;
        snapshot.uniformFill.value = stored[0];
    }
    if (runtime.userData.size() < plan.userDataCount) {
        throw std::runtime_error("runtime user data is smaller than the shader user data count");
    }
    snapshot.userData.assign(runtime.userData.begin(), runtime.userData.begin() + plan.userDataCount);

    struct ValuesStorage {};
    auto& values = HostThreadLocal<std::vector<DescriptorValue>, ValuesStorage>();
    values.clear();
    const auto evaluateStarted = MaterializeProfiled() ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    walker.EvaluateRuntimeSources(plan, plan.materializationSources, runtime, values, snapshot.flattenedSrt, plan.cleanFlatSlots, activeSources, &snapshot.srtPoison, &snapshot.nullRootReads);
    if (MaterializeProfiled()) evaluateNanoseconds.fetch_add(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - evaluateStarted).count()), std::memory_order_relaxed);

    std::size_t cursor = 0;
    if (values.size() < plan.info.buffers.size()) {
        throw std::runtime_error("materialization sources are missing buffer descriptors");
    }
    snapshot.buffers.assign(values.begin(), values.begin() + plan.info.buffers.size());
    if (GcnGuestShaders()) {
        for (auto& buffer : snapshot.buffers) {
            buffer.dwords[1] &= GcnBufferWord1Mask;
            buffer.dwords[3] = GcnBufferWord3(buffer.dwords[1], buffer.dwords[3]);
        }
    }
    cursor += plan.info.buffers.size();

    snapshot.images.resize(plan.info.images.size());
    for (std::uint32_t i = 0; i < plan.info.images.size(); i++) {
        const auto& image = plan.info.images[i];
        if (image.source >= plan.descriptorSources.size()) {
            throw std::runtime_error("image resource references an unknown descriptor source");
        }
        if (image.table != NoTable) {
            snapshot.images[i].dwordCount = 8u;
            continue;
        }
        if (cursor >= values.size()) {
            throw std::runtime_error("materialization sources are missing image descriptors");
        }
        auto descriptor = values[cursor];
        cursor++;
        if (descriptor.dwordCount != 8u) {
            throw std::runtime_error("image descriptor has an invalid width");
        }
        if (GcnGuestShaders() && gcnUnboundSampledImage(image, descriptor)) {
            descriptor = DescriptorValue{};
            descriptor.dwordCount = 8u;
        } else if (GcnGuestShaders()) {
            const auto words = GcnImageWords(std::span<const std::uint32_t, 8>(descriptor.dwords.data(), 8u));
            std::copy(words.begin(), words.end(), descriptor.dwords.begin());
        }
        const auto activity = plan.descriptorSources.size() + i;
        if (activity < activeSources.size() && activeSources[activity] == 0u) {
            descriptor = DescriptorValue{};
            descriptor.dwordCount = 8u;
        }
        if (!validImageDescriptor(descriptor, image.r128) && !nullImageDescriptor(image, descriptor)) {
            if (!image.optionalDescriptor || !undefinedImageWords(descriptor)) {
                char detail[256];
                std::snprintf(detail, sizeof(detail), ": image %u first used at pc 0x%x (%s, read %d, written %d, r128 %d), T# %08x %08x %08x %08x %08x %08x %08x %08x", i, image.firstUsePc, image.optionalDescriptor ? "optional" : "required", image.read ? 1 : 0, image.written ? 1 : 0, image.r128 ? 1 : 0, descriptor.dwords[0], descriptor.dwords[1], descriptor.dwords[2], descriptor.dwords[3], descriptor.dwords[4], descriptor.dwords[5], descriptor.dwords[6], descriptor.dwords[7]);
                throw std::runtime_error(std::string("runtime image descriptor is invalid") + detail);
            }
            descriptor = DescriptorValue{};
            descriptor.dwordCount = 8u;
        }
        const auto maxArrayLayers = image.maxArrayLayers != 0u ? image.maxArrayLayers : plan.maxImageArrayLayers;
        normalizeRegisteredImageView(image, runtime, maxArrayLayers, i, 0u, descriptor, snapshot.registeredImages);
        snapshot.images[i] = descriptor;
    }

    snapshot.samplers.resize(plan.info.samplers.size());
    for (std::uint32_t i = 0; i < plan.info.samplers.size(); i++) {
        if (plan.info.samplers[i].table != NoTable) {
            snapshot.samplers[i].dwordCount = 4u;
            continue;
        }
        if (cursor >= values.size()) {
            throw std::runtime_error("materialization sources are missing sampler descriptors");
        }
        snapshot.samplers[i] = values[cursor];
        cursor++;
    }
}

void materializeBlendingReductions(const IrResourcePlan& plan, ResourceSnapshot& snapshot) {
    for (std::uint32_t index = 0; index < plan.info.samplers.size() && index < snapshot.samplers.size(); ++index) {
        auto& sampler = snapshot.samplers[index];
        if (plan.info.samplers[index].table == NoTable && sampler.dwordCount == 4u && ((sampler.dwords[0] >> 29u) & 3u) == 3u) sampler.dwords[0] &= ~(3u << 29u);
    }
}

void materializeForcedDegamma(const IrResourcePlan& plan, ResourceSnapshot& snapshot) {
    for (std::uint32_t index = 0; index < plan.info.images.size(); ++index) {
        auto& descriptor = snapshot.images.at(index);
        if (((descriptor.dwords[1] >> 20u) & 0x1ffu) != static_cast<std::uint32_t>(IrBufferFormat::Format8_8_8_8UInt)) continue;
        bool forced = false;
        bool plain = false;
        for (const auto& pair : plan.info.sampledPairs) {
            if (pair.image != index) continue;
            const auto& sampler = snapshot.samplers.at(pair.sampler);
            if (sampler.dwordCount != 4u) throw std::runtime_error("FORCE_DEGAMMA requires four sampler descriptor words");
            const bool enabled = (sampler.dwords[0] & (1u << 20u)) != 0u;
            forced = forced || enabled;
            plain = plain || !enabled;
        }
        if (!forced) continue;
        const auto& image = plan.info.images.at(index);
        if (!image.singleMipPlaneBiasCompatible || image.dimension != RdnaImageDimension::Dim2D || image.table != NoTable || image.resourceClass != ImageResourceClass::Sampled || image.depthCompare || image.packed) throw std::runtime_error("FORCE_DEGAMMA on RGBA8_UINT requires a direct plain biased pixel sample");
        if (plain) throw std::runtime_error("FORCE_DEGAMMA on RGBA8_UINT with mixed sampler states is not implemented");
        if ((descriptor.dwords[3] >> 28u) != 10u || (descriptor.dwords[4] & 0x1fffu) != 0u || (descriptor.dwords[3] & 0xff000u) != 0u || (descriptor.dwords[5] & 0xf0u) != 0u) throw std::runtime_error("FORCE_DEGAMMA on RGBA8_UINT requires a one-slice volume at mip zero");
        descriptor.dwords[1] = (descriptor.dwords[1] & ~(0x1ffu << 20u)) | (static_cast<std::uint32_t>(IrBufferFormat::Format8_8_8_8Srgb) << 20u);
    }
}

std::uint32_t colorCompareReference(IrBufferFormat format) {
    const auto value = static_cast<std::uint32_t>(format);
    if (((value >= 1u && value <= 77u) || (value >= 128u && value <= 130u)) && (SampledTextureNumericClass(format) == IrTextureNumericClass::Float || format == IrBufferFormat::Format11_11_10Float) && !IsConvertedSampleTextureFormat(format) && format != IrBufferFormat::Format10_11_11Float) return EmulatedCompare::ReferenceZero;
    throw std::runtime_error("comparison sampling of a color texture is implemented only for floating-point, UNORM and SNORM formats (format " + std::to_string(value) + ")");
}

bool convertedSampleCompatible(const ImageResource& image) {
    return image.resourceClass != ImageResourceClass::Storage && !image.depthCompare && !image.atomic && !image.packed && image.table == NoTable && image.depthBitsCompatible && (image.emulatedCompare & EmulatedCompare::ConvertedSampleUnsupported) == 0u && (image.dimension == RdnaImageDimension::Dim2D || image.dimension == RdnaImageDimension::Dim2DArray);
}

bool scaledLoadCompatible(const ImageResource& image) {
    return image.resourceClass != ImageResourceClass::Storage && !image.depthCompare && !image.written && !image.packed && image.table == NoTable;
}

std::uint32_t convertedSampleState(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::uint32_t index) {
    const auto& image = info.images[index];
    if (image.srgbDecodeCompatible || image.depthCompare || image.resourceClass == ImageResourceClass::Storage || index >= snapshot.images.size()) return 0u;
    const auto& descriptor = snapshot.images[index];
    if (descriptor.dwordCount != 8u || nullImageDescriptor(image, descriptor)) return 0u;
    const auto format = rawImageFormat(descriptor);
    if (!IsConvertedSampleTextureFormat(format)) return 0u;
    std::optional<std::uint32_t> samplerState;
    for (const auto& pair : info.sampledPairs) {
        if (pair.image != index) continue;
        if (pair.sampler >= info.samplers.size() || info.samplers[pair.sampler].table != NoTable) throw std::runtime_error("sampling of a converted image through a sampler table is not implemented");
        if (pair.sampler >= snapshot.samplers.size() || snapshot.samplers[pair.sampler].dwordCount != 4u) throw std::runtime_error("sampling of a converted image has no sampler descriptor");
        const auto& words = snapshot.samplers[pair.sampler].dwords;
        if (((words[0] >> 29u) & 0x3u) != 0u) throw std::runtime_error("sampling of a converted image through a min or max reduction sampler is not implemented");
        if (((words[0] >> 15u) & 0x1u) != 0u) throw std::runtime_error("sampling of a converted image does not implement unnormalized coordinates");
        const auto magFilter = (words[2] >> 20u) & 0x3u;
        const auto minFilter = (words[2] >> 22u) & 0x3u;
        if (magFilter != minFilter || magFilter > 1u) throw std::runtime_error("sampling of a converted image is implemented only with equal point or bilinear minification and magnification filters");
        const auto addressMode = [](std::uint32_t clamp) {
            if (clamp == 0u) return EmulatedCompare::AddressWrap;
            if (clamp == 2u) return EmulatedCompare::AddressEdge;
            throw std::runtime_error("sampling of a converted image is implemented only with wrap or clamp-to-edge addressing");
        };
        const auto state = EmulatedCompare::Enabled | (magFilter == 1u ? EmulatedCompare::Linear : 0u) | (addressMode(words[0] & 0x7u) << EmulatedCompare::ClampXShift) | (addressMode((words[0] >> 3u) & 0x7u) << EmulatedCompare::ClampYShift);
        if (samplerState.has_value() && *samplerState != state) throw std::runtime_error("sampling of a converted image through samplers that disagree is not implemented");
        samplerState = state;
    }
    if (!samplerState.has_value()) throw std::runtime_error("sampling of a converted image has no paired sampler");
    return *samplerState;
}

std::uint32_t emulatedCompareState(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::uint32_t index) {
    const auto& image = info.images[index];
    const auto& descriptor = snapshot.images[index];
    if (!image.depthCompare) return convertedSampleState(info, snapshot, index);
    if (descriptor.dwordCount != 8u || nullImageDescriptor(image, descriptor)) return 0u;
    const auto format = rawImageFormat(descriptor);
    if (format == IrBufferFormat::Format32Float || format == IrBufferFormat::Format16UNorm || IsDepthBitsTexture(descriptor.dwords[1], descriptor.dwords[3])) return 0u;
    if (image.table != NoTable || (image.emulatedCompare & EmulatedCompare::Unsupported) != 0u) throw std::runtime_error("unsupported color comparison image instructions");
    if ((image.emulatedCompare & EmulatedCompare::RequiresSingleLevel) != 0u && ((descriptor.dwords[3] >> 12u) & 0xfu) != ((descriptor.dwords[3] >> 16u) & 0xfu)) throw std::runtime_error("color comparison requires a single mip level");
    const auto reference = colorCompareReference(format);
    const auto type = rawImageType(descriptor);
    if (type != ImageType::Color2D && type != ImageType::Color2DArray && type != ImageType::Cube) throw std::runtime_error("comparison sampling of a color texture is implemented only for 2D, 2D array and cube views");
    bool redChannel = false;
    bool compareChannel = false;
    for (std::uint32_t channel = 0u; channel < 4u; ++channel) {
        const auto select = (descriptorImageSwizzle(descriptor) >> (channel * 3u)) & 0x7u;
        if (select == 2u || select == 3u) throw std::runtime_error("comparison sampling of a color texture is implemented only when every view channel is a constant or a color channel");
        redChannel = redChannel || select == 4u;
        compareChannel = compareChannel || select >= 4u;
    }
    if (compareChannel && !redChannel) throw std::runtime_error("comparison sampling of a color texture is implemented only when a view channel selects red");
    std::optional<std::uint32_t> samplerState;
    for (const auto& pair : info.sampledPairs) {
        if (pair.image != index) continue;
        if (pair.sampler >= info.samplers.size() || info.samplers[pair.sampler].table != NoTable) throw std::runtime_error("comparison sampling of a color texture through a sampler table is not implemented");
        if (pair.sampler >= snapshot.samplers.size() || snapshot.samplers[pair.sampler].dwordCount != 4u) throw std::runtime_error("comparison sampling of a color texture has no sampler descriptor");
        const auto& words = snapshot.samplers[pair.sampler].dwords;
        const auto clampX = words[0] & 0x7u;
        const auto clampY = (words[0] >> 3u) & 0x7u;
        const auto function = (words[0] >> 12u) & 0x7u;
        const bool unnormalized = ((words[0] >> 15u) & 0x1u) != 0u;
        if (((words[0] >> 29u) & 0x3u) != 0u) throw std::runtime_error("comparison sampling of a color texture through a min or max reduction sampler is not implemented");
        const auto magFilter = (words[2] >> 20u) & 0x3u;
        const auto minFilter = (words[2] >> 22u) & 0x3u;
        const bool constantZero = reference == EmulatedCompare::ReferenceZero;
        if (type == ImageType::Cube && magFilter == 1u && ((words[0] >> 28u) & 1u) == 0u && !constantZero) {
            throw std::runtime_error("bilinear cube comparison requires DISABLE_CUBE_WRAP to avoid seamless face filtering");
        }
        const auto addressMode = [](std::uint32_t clamp) {
            if (clamp == 0u) return EmulatedCompare::AddressWrap;
            if (clamp == 2u) return EmulatedCompare::AddressEdge;
            if (clamp == 6u) return EmulatedCompare::AddressBorder;
            throw std::runtime_error("comparison sampling of a color texture is implemented only with wrap, clamp-to-edge or clamp-to-border addressing");
        };
        const auto addressX = addressMode(clampX);
        const auto addressY = addressMode(clampY);
        const auto borderType = (words[3] >> 30u) & 0x3u;
        const bool border = addressX == EmulatedCompare::AddressBorder || addressY == EmulatedCompare::AddressBorder;
        if (border && borderType == 3u) throw std::runtime_error("comparison sampling of a color texture with a border color table is not implemented");
        if (!constantZero && (magFilter != minFilter || magFilter > 1u)) throw std::runtime_error("comparison sampling of a color texture is implemented only with equal point or bilinear minification and magnification filters");
        if (unnormalized) throw std::runtime_error("comparison sampling of a color texture does not implement unnormalized coordinates");
        const auto state = EmulatedCompare::Enabled | (function << EmulatedCompare::FunctionShift) | (magFilter == 1u ? EmulatedCompare::Linear : 0u)
            | (addressX << EmulatedCompare::ClampXShift) | (addressY << EmulatedCompare::ClampYShift) | (border && borderType == 2u ? EmulatedCompare::BorderWhite : 0u);
        if (samplerState.has_value() && *samplerState != state) throw std::runtime_error("comparison sampling of a color texture through samplers that disagree is not implemented");
        samplerState = state;
    }
    if (!samplerState.has_value()) throw std::runtime_error("comparison sampling of a color texture has no paired sampler");
    const bool singleLevel = ((descriptor.dwords[3] >> 12u) & 0xfu) == ((descriptor.dwords[3] >> 16u) & 0xfu);
    return *samplerState | (reference << EmulatedCompare::ReferenceShift) | (singleLevel ? EmulatedCompare::SingleLevel : 0u);
}

bool disabledBufferDescriptor(const BufferResource& buffer, const DescriptorValue& descriptor) {
    const auto decoded = decodeBufferDescriptor(descriptor);
    const auto format = decoded.RawFormat();
    if (decoded.Type() == 0u) return format == 0u;
    return (decoded.Type() == 2u || decoded.Type() == 3u) && format <= static_cast<std::uint32_t>(IrBufferFormat::Format32_32_32_32Float) && !buffer.returnsData;
}

bool disabledBufferAccesses(const IrResourcePlan& plan, std::uint32_t index, const DescriptorValue& descriptor) {
    const auto& buffer = plan.info.buffers[index];
    const bool typeZero = decodeBufferDescriptor(descriptor).Type() == 0u;
    if (GcnGuestShaders() || (buffer.atomic && typeZero) || buffer.scalar || buffer.imageAlias != BufferResource::NoImageAlias || !disabledBufferDescriptor(buffer, descriptor)) return false;
    bool accessed = false;
    for (const auto& memory : plan.memoryInfo) {
        if (memory.kind != ResourceKind::Buffer || memory.resource != index) continue;
        if ((memory.typed && typeZero) || memory.gpuDescriptor) return false;
        accessed = true;
    }
    return accessed;
}

bool narrowAtomic64Image(const ImageResource& image, const DescriptorValue& descriptor) {
    if (!image.atomic64 || image.table != NoTable || descriptor.dwordCount != 8u || nullImageDescriptor(image, descriptor)) return false;
    const auto code = (descriptor.dwords[1] >> 20u) & 0x1ffu;
    if (code == 0u || code > static_cast<std::uint32_t>(IrBufferFormat::Format32_32_32_32Float)) return false;
    const auto bytes = GetImageFormatInfo(static_cast<IrBufferFormat>(code)).byteSize;
    return bytes != 0u && bytes < 8u;
}

void traceNullAtomic64(const IrResourcePlan& plan, std::uint32_t image, const DescriptorValue& descriptor) {
    static std::mutex mutex;
    static std::set<std::pair<std::uint64_t, std::uint32_t>> seen;
    std::lock_guard lock(mutex);
    if (!seen.insert({plan.shaderHash, image}).second) return;
    const auto& words = descriptor.dwords;
    std::fprintf(stderr, "[image] shader 0x%llx image %u: 64-bit atomics through a T# of format %u, %u bytes per texel, bound as null (T# %08x %08x %08x %08x)\n",
        static_cast<unsigned long long>(plan.shaderHash), image, (words[1] >> 20u) & 0x1ffu, GetImageFormatInfo(rawImageFormat(descriptor)).byteSize, words[0], words[1], words[2], words[3]);
}

void materializeTables(const IrResourcePlan& plan, ResourceSnapshot& snapshot) {
    for (std::uint32_t i = 0u; i < plan.info.buffers.size(); ++i) {
        const auto& buffer = plan.info.buffers[i];
        if (disabledBufferAccesses(plan, i, snapshot.buffers.at(i))) {
            auto& words = snapshot.buffers.at(i).dwords;
            std::fill(words.begin(), words.begin() + 4, 0u);
        }
        const bool scalarOnly = buffer.scalar && !buffer.formatted && buffer.imageAlias == BufferResource::NoImageAlias
            && std::none_of(plan.memoryInfo.begin(), plan.memoryInfo.end(), [i](const MemoryInfo& memory) { return memory.kind == ResourceKind::Buffer && memory.resource == i; });
        if (scalarOnly) {
            snapshot.buffers.at(i).dwords[1] &= ~0x40000000u;
            snapshot.buffers.at(i).dwords[3] = 0u;
        }
        const auto decoded = decodeBufferDescriptor(snapshot.buffers.at(i));
        if (decoded.Type() == 3u && (((snapshot.buffers.at(i).dwords[1] >> 31u) & 1u) != 0u || decoded.OutOfBounds() < 2u)) throw std::runtime_error("indexed shader buffer addressing is not implemented for this descriptor");
        if (decoded.Type() == 1u || (decoded.Type() == 2u && (GcnGuestShaders() || buffer.written || buffer.atomic || !buffer.read || buffer.scalar))) {
            const auto& words = snapshot.buffers.at(i).dwords;
            char detail[96];
            std::snprintf(detail, sizeof(detail), " (buffer %u V# %08x %08x %08x %08x) first used at pc 0x%x", i, words[0], words[1], words[2], words[3], buffer.firstUsePc);
            throw std::runtime_error(std::string("buffer descriptor uses an unsupported type") + detail);
        }
        if (plan.stage != IrShaderStage::Compute && decoded.AddTid()) throw std::runtime_error("buffer ADD_TID is only valid for compute shaders");
    }
    if (snapshot.flattenedSrt.size() != plan.srtReads.size()) throw std::runtime_error("runtime SRT size differs from the static interface");
    for (std::uint32_t i = 0u; i < plan.info.images.size(); ++i) {
        const auto& image = plan.info.images[i];
        if (image.table != NoTable) continue;
        if (narrowAtomic64Image(image, snapshot.images.at(i))) {
            traceNullAtomic64(plan, i, snapshot.images.at(i));
            std::fill(snapshot.images.at(i).dwords.begin(), snapshot.images.at(i).dwords.begin() + 8, 0u);
        }
        const auto& descriptor = snapshot.images.at(i);
        if (!image.convertedSamples && descriptor.dwordCount == 8u && !nullImageDescriptor(image, descriptor)) {
            const auto format = rawImageFormat(descriptor);
            const bool sample = IsConvertedSampleTextureFormat(format) && !image.srgbDecodeCompatible && convertedSampleCompatible(image);
            const bool scaledLoad = IsConvertedScaledTextureFormat(format) && image.srgbDecodeCompatible && scaledLoadCompatible(image);
            if (sample || scaledLoad) throw ConvertedSampleRequired("samples a converted image through a shader prepared without converted-sample modes");
        }
        if (image.maxArrayLayers == 0u && plan.maxImageArrayLayers != 0u && layerRowsCandidate(image) && descriptor.dwordCount == 8u && !nullImageDescriptor(image, descriptor)) {
            auto rows = image;
            rows.maxArrayLayers = plan.maxImageArrayLayers;
            if (inspectImageDescriptor(descriptor, rows, image.srgbDecodeFormats, GcnGuestShaders(), false, false).decoded.layerRows) throw LayerRowSamplesRequired("samples a 1D array past maxImageArrayLayers through a shader prepared without layer-row modes");
        }
        static_cast<void>(ResourceMaterializer::RuntimeImageMode(image, descriptor, plan.info.runtimeImageModes.at(i)));
    }
}

void materializeSrtGuards(const IrResourcePlan& plan, ResourceSnapshot& snapshot) {
    const auto& guarded = plan.guardedSrtSlots;
    const auto flags = snapshot.flattenedSrt.size();
    snapshot.flattenedSrt.resize(flags + guarded.size(), 0u);
    for (std::uint32_t record = 0u; record < snapshot.srtPoison.size(); ++record) {
        const auto& poison = snapshot.srtPoison[record];
        const auto found = std::lower_bound(guarded.begin(), guarded.end(), poison.slot);
        if (found == guarded.end() || *found != poison.slot) throw std::runtime_error("SRT read at flat offset " + std::to_string(poison.slot) + " reads inaccessible memory but has no guard");
        snapshot.flattenedSrt[flags + static_cast<std::size_t>(found - guarded.begin())] = record + 1u;
        snapshot.flattenedSrt.insert(snapshot.flattenedSrt.end(), {poison.pc, static_cast<std::uint32_t>(poison.address), static_cast<std::uint32_t>(poison.address >> 32u)});
    }
}

ImageResource decodeInterfaceImage(ImageResource image) {
    image.source = 0u;
    image.firstUsePc = 0u;
    image.table = image.table == NoTable ? NoTable : 0u;
    image.overwrite = {};
    return image;
}

template <typename Mix>
void mixImageFields(Mix& mix, const ImageResource& image) {
    mix(static_cast<std::uint64_t>(image.resourceClass) | static_cast<std::uint64_t>(image.numericClass) << 8u | static_cast<std::uint64_t>(image.dimension) << 16u | static_cast<std::uint64_t>(image.mipMode) << 24u | static_cast<std::uint64_t>(image.conversionFormat) << 32u | static_cast<std::uint64_t>(image.packedFormat) << 48u);
    mix(static_cast<std::uint64_t>(image.mipCount) | static_cast<std::uint64_t>(image.shaderSwizzle) << 32u);
    mix(static_cast<std::uint64_t>(image.srgbDecodeFormats) | static_cast<std::uint64_t>(image.maxArrayLayers) << 32u);
    mix(static_cast<std::uint64_t>(image.byElements) | static_cast<std::uint64_t>(image.byComponents) << 32u);
    mix(static_cast<std::uint64_t>(image.emulatedCompare) | static_cast<std::uint64_t>(image.table) << 32u);
    std::uint64_t flags = static_cast<std::uint64_t>(image.tableOperation);
    std::uint32_t bit = 8u;
    for (const bool value : {image.read, image.written, image.atomic, image.atomic64, image.depthCompare, image.cube, image.r128, image.srgbDecode, image.srgbDecodeCompatible, image.depthBits, image.depthUnorm16, image.packed, image.fmaskCompatible, image.depthBitsCompatible, image.constantSwizzle, image.constantSwizzleCompatible, image.cubeFaceCompatible, image.flatVolumeCompatible, image.singleMipPlaneBiasCompatible, image.volumeArraySampleCompatible, image.adjustedSample, image.flatLineCompatible, image.flatVolumeLineCompatible, image.dimensionQueryOnly, image.sampledOnly, image.foldTexelOffsetsOnly, image.cubeTexelOffsetsOnly, image.convertedSamples, image.remappedDepth1D, image.gathered, image.layerRowsCompatible, image.layerRows, image.optionalDescriptor, image.volumeGather, image.targetMerge, image.narrowAtomicCompatible, image.nestedTable}) flags |= static_cast<std::uint64_t>(value) << bit++;
    mix(flags);
}

void hashDecodeImage(std::uint64_t& hash, const ImageResource& image) {
    const auto mix = [&](std::uint64_t value) {
        hash ^= value;
        hash *= 0x100000001b3ull;
    };
    mixImageFields(mix, image);
}

struct DecodeInterface {
    ImageResource image;
    std::vector<ImageResource> modes;
    bool gcn = false;
    std::uint64_t id = 0;
    std::uint64_t hash = 0;
};

std::uint64_t decodeInterface(const ImageResource& source, std::span<const ImageResource> modes, bool gcn) try {
    constexpr std::size_t MaxEntries = 4096u;
    constexpr std::size_t MaxBytes = 4u << 20u;
    static std::mutex mutex;
    static std::list<DecodeInterface> interfaces;
    static std::uint64_t nextId = 1u;
    static std::size_t bytes = 0u;
    const auto image = decodeInterfaceImage(source);
    std::uint64_t hash = 0xcbf29ce484222325ull;
    hash ^= static_cast<std::uint64_t>(gcn);
    hash *= 0x100000001b3ull;
    hashDecodeImage(hash, image);
    hash ^= modes.size();
    hash *= 0x100000001b3ull;
    for (const auto& mode : modes) hashDecodeImage(hash, decodeInterfaceImage(mode));
    std::lock_guard lock(mutex);
    for (auto entry = interfaces.begin(); entry != interfaces.end(); ++entry) {
        const auto& known = *entry;
        if (known.hash == hash && known.gcn == gcn && known.image == image && std::ranges::equal(known.modes, modes, [](const ImageResource& left, const ImageResource& right) { return left == decodeInterfaceImage(right); })) {
            const auto id = known.id;
            interfaces.splice(interfaces.begin(), interfaces, entry);
            return id;
        }
    }
    if (modes.size() > (MaxBytes - sizeof(DecodeInterface)) / sizeof(ImageResource)) return 0u;
    if (nextId == std::numeric_limits<std::uint64_t>::max()) return 0u;
    std::list<DecodeInterface> pending;
    auto& added = pending.emplace_front(DecodeInterface{image, {}, gcn, nextId, hash});
    added.modes.reserve(modes.size());
    for (const auto& mode : modes) added.modes.push_back(decodeInterfaceImage(mode));
    const auto footprint = sizeof(DecodeInterface) + added.modes.capacity() * sizeof(ImageResource);
    if (footprint > MaxBytes) return 0u;
    while (!interfaces.empty() && (interfaces.size() >= MaxEntries || bytes > MaxBytes - footprint)) {
        bytes -= sizeof(DecodeInterface) + interfaces.back().modes.capacity() * sizeof(ImageResource);
        interfaces.pop_back();
    }
    interfaces.splice(interfaces.begin(), pending);
    ++nextId;
    bytes += footprint;
    return added.id;
} catch (const std::bad_alloc&) {
    return 0u;
}

struct SharedDecodeSlot {
    std::array<std::uint32_t, 8> words{};
    std::uint64_t interfaceId = 0;
    std::uint32_t value = 0;
};

constexpr std::size_t SharedDecodeSlots = std::size_t{1} << 20u;
constexpr std::size_t SharedDecodeLocks = 256u;

constexpr std::size_t SharedDecodePageSize = 64u;
using SharedDecodePage = std::array<SharedDecodeSlot, SharedDecodePageSize>;
using SharedDecodeStripe = std::array<std::unique_ptr<SharedDecodePage>, SharedDecodeSlots / SharedDecodeLocks / SharedDecodePageSize>;

struct SharedDecodes {
    std::array<SharedDecodeStripe, SharedDecodeLocks> pages;
    std::array<std::mutex, SharedDecodeLocks> locks;
};

SharedDecodes& sharedDecodes() {
    static SharedDecodes decodes;
    return decodes;
}

std::size_t sharedDecodeSlot(const std::array<std::uint32_t, 8>& words, std::uint64_t interfaceId) {
    std::uint64_t hash = interfaceId;
    for (std::size_t index = 0; index < words.size(); index += 2u) {
        hash = (hash ^ (static_cast<std::uint64_t>(words[index + 1u]) << 32u | words[index])) * 0x9e3779b97f4a7c15ull;
        hash ^= hash >> 32u;
    }
    return static_cast<std::size_t>(hash) & (SharedDecodeSlots - 1u);
}

constexpr std::uint32_t DecodeFailed = 0x80000000u;
constexpr std::uint32_t Undecoded = 0xffffffffu;
constexpr std::size_t ColumnDecodeMinimum = 64u;
constexpr std::size_t ColumnDecodeEntries = 256u;
constexpr std::size_t ColumnDecodeBytes = std::size_t{64} << 20u;
constexpr std::size_t ColumnDecodeEntryBytes = sizeof(DescriptorValue) + sizeof(std::atomic<std::uint32_t>);

struct ColumnDecode {
    ColumnDecode(const SharedValues<DescriptorValue>& words, std::uint64_t interfaceId) : words(words), interfaceId(interfaceId), values(words.size()) {
        for (auto& value : values) value.store(Undecoded, std::memory_order_relaxed);
    }

    const SharedValues<DescriptorValue> words;
    const std::uint64_t interfaceId;
    std::vector<std::atomic<std::uint32_t>> values;
};

std::shared_ptr<ColumnDecode> columnDecode(const SharedValues<DescriptorValue>& words, std::uint64_t interfaceId) {
    static std::mutex mutex;
    static std::vector<std::shared_ptr<ColumnDecode>> entries;
    if (interfaceId == 0u || words.size() > (ColumnDecodeBytes - sizeof(ColumnDecode)) / ColumnDecodeEntryBytes) return {};
    const auto hash = words.Hash();
    std::lock_guard lock(mutex);
    std::shared_ptr<ColumnDecode> chosen;
    const auto installed = std::ranges::find_if(entries, [&](const auto& entry) {
        return entry->interfaceId == interfaceId && entry->words.size() == words.size() && entry->words.Hash() == hash && entry->words == words;
    });
    if (installed != entries.end()) {
        chosen = *installed;
        entries.erase(installed);
        entries.insert(entries.begin(), chosen);
    } else {
        try {
            chosen = std::make_shared<ColumnDecode>(words, interfaceId);
            entries.insert(entries.begin(), chosen);
        } catch (const std::bad_alloc&) {
            return {};
        }
        tableReuseTotals().columnInsertions.fetch_add(1u, std::memory_order_relaxed);
    }
    std::size_t kept = 0;
    std::size_t total = 0;
    while (kept < entries.size() && kept < ColumnDecodeEntries) {
        const auto bytes = sizeof(ColumnDecode) + entries[kept]->words.size() * ColumnDecodeEntryBytes;
        if (bytes > ColumnDecodeBytes - total) break;
        total += bytes;
        ++kept;
    }
    entries.resize(kept);
    return chosen;
}

RuntimeImageModeMatch tryRuntimeImageMode(const ImageResource& image, const DescriptorValue& descriptor, std::span<const ImageResource> modes, bool gcn, bool asBound, bool describeFailure);

std::uint32_t decodeTableEntry(const ImageResource& image, std::span<const ImageResource> modes, const DescriptorValue& words, std::uint64_t interfaceId, bool gcn, std::uint64_t& decodes, std::uint64_t& decodesShared) {
    if (interfaceId != 0u && words.dwordCount == 8u) {
        auto& cache = sharedDecodes();
        const auto index = sharedDecodeSlot(words.dwords, interfaceId);
        const auto stripe = index & (SharedDecodeLocks - 1u);
        const auto stripeIndex = index / SharedDecodeLocks;
        auto& page = cache.pages[stripe][stripeIndex / SharedDecodePageSize];
        const auto offset = stripeIndex % SharedDecodePageSize;
        auto& mutex = cache.locks[stripe];
        {
            std::lock_guard lock(mutex);
            if (page) {
                const auto& slot = (*page)[offset];
                if (slot.interfaceId == interfaceId && slot.words == words.dwords) {
                    ++decodesShared;
                    return slot.value;
                }
            }
        }
        ++decodes;
        const auto match = tryRuntimeImageMode(image, words, modes, gcn, false, false);
        const auto value = match.mode.has_value() ? *match.mode : DecodeFailed | static_cast<std::uint32_t>(match.reason);
        std::lock_guard lock(mutex);
        try {
            if (!page) page = std::make_unique<SharedDecodePage>();
        } catch (const std::bad_alloc&) {
            return value;
        }
        (*page)[offset] = {words.dwords, interfaceId, value};
        return value;
    }
    ++decodes;
    const auto match = tryRuntimeImageMode(image, words, modes, gcn, false, false);
    return match.mode.has_value() ? *match.mode : DecodeFailed | static_cast<std::uint32_t>(match.reason);
}

ElementFlags reducingSamplers(const ShaderInfo& info, const ResourceSnapshot& snapshot) {
    ElementFlags reducing(info.images.size());
    for (const auto& pair : info.sampledPairs) {
        if (info.samplers.at(pair.sampler).table != NoTable) continue;
        const auto& words = snapshot.samplers.at(pair.sampler).dwords;
        if (reducesBetweenTexels(words[0], words[2])) {
            static_cast<void>(reducing.at(pair.image));
            reducing[pair.image] = true;
        }
    }
    return reducing;
}

bool TableResolutionReuse() {
    static const bool enabled = std::getenv("APS5_NO_TABLE_RESOLUTION_REUSE") == nullptr;
    return enabled;
}

bool VerifyTableResolutionReuse() {
    static const bool verify = std::getenv("APS5_VERIFY_TABLE_RESOLUTION_REUSE") != nullptr;
    return verify;
}

struct TableImageInput {
    std::uint32_t resource = 0;
    bool reducing = false;
    SamplerMask directSamplers;
    ImageResource image;
    std::vector<ImageResource> modes;

    bool operator==(const TableImageInput& other) const = default;
};

struct TableSamplerInput {
    std::uint32_t resource = 0;
    std::uint32_t table = 0;

    bool operator==(const TableSamplerInput& other) const = default;
};

struct ResolutionInputs {
    std::uint64_t hash = 0;
    bool gcn = false;
    std::vector<TableImageInput> images;
    std::vector<TableSamplerInput> samplers;

    bool operator==(const ResolutionInputs& other) const = default;
};

ImageResource resolutionView(ImageResource image) {
    image.source = 0u;
    image.firstUsePc = 0u;
    image.overwrite = {};
    return image;
}

SamplerMask directSamplerMask(const ShaderInfo& info, std::uint32_t resource) {
    SamplerMask mask;
    for (const auto& pair : info.sampledPairs) {
        if (pair.image == resource && info.samplers.at(pair.sampler).table == NoTable) mask.Set(pair.sampler);
    }
    return mask;
}

std::uint32_t imageTableCount(const ShaderInfo& info) {
    std::uint32_t count = 0;
    for (const auto& image : info.images) {
        if (image.table != NoTable) count = std::max(count, image.table + 1u);
    }
    for (const auto& sampler : info.samplers) {
        if (sampler.table != NoTable) count = std::max(count, sampler.table + 1u);
    }
    return count;
}

void checkImageTables(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::uint32_t count) {
    namespace Abi = ImageTableAbi;
    if (snapshot.tables.tables.size() != count) throw std::runtime_error("image table snapshot disagrees with the static tables");
    if (info.runtimeImageModes.size() != info.images.size()) throw std::runtime_error("prepared runtime image modes are missing");
    if (count > (Abi::MaxMapWords - Abi::HeaderWords) / Abi::TableWords) throw std::runtime_error("image table map exceeds its word budget");
    for (const auto& pair : info.sampledPairs) {
        if (info.samplers.at(pair.sampler).table == NoTable && pair.image >= info.images.size()) throw std::out_of_range("a sampled pair names an image outside the shader");
    }
}

std::uint64_t resolutionInputsHash(const ShaderInfo& info, const ElementFlags& reducing, bool gcn) {
    std::uint64_t hash = 0xcbf29ce484222325ull;
    const auto mix = [&](std::uint64_t value) {
        hash ^= value;
        hash *= 0x100000001b3ull;
    };
    mix(gcn ? 1u : 0u);
    for (std::uint32_t resource = 0; resource < info.images.size(); resource++) {
        const auto& image = info.images[resource];
        if (image.table == NoTable) continue;
        mix(resource);
        mix(reducing[resource] ? 1u : 0u);
        for (const auto word : directSamplerMask(info, resource).words) mix(word);
        mixImageFields(mix, image);
        const auto& modes = info.runtimeImageModes[resource];
        mix(modes.size());
        for (const auto& mode : modes) mixImageFields(mix, mode);
    }
    for (std::uint32_t resource = 0; resource < info.samplers.size(); resource++) {
        if (info.samplers[resource].table == NoTable) continue;
        mix((std::uint64_t{1} << 63u) | resource);
        mix(info.samplers[resource].table);
    }
    return hash;
}

ResolutionInputs resolutionInputs(const ShaderInfo& info, const ElementFlags& reducing, std::uint64_t hash, bool gcn) {
    ResolutionInputs inputs{hash, gcn, {}, {}};
    for (std::uint32_t resource = 0; resource < info.images.size(); resource++) {
        if (info.images[resource].table == NoTable) continue;
        auto& input = inputs.images.emplace_back(TableImageInput{resource, reducing[resource], directSamplerMask(info, resource), resolutionView(info.images[resource]), {}});
        for (const auto& mode : info.runtimeImageModes[resource]) input.modes.push_back(resolutionView(mode));
    }
    for (std::uint32_t resource = 0; resource < info.samplers.size(); resource++) {
        if (info.samplers[resource].table != NoTable) inputs.samplers.push_back({resource, info.samplers[resource].table});
    }
    return inputs;
}

bool sameInputs(const ResolutionInputs& held, std::uint64_t hash, bool gcn, const ShaderInfo& info, const ElementFlags& reducing) {
    if (held.hash != hash || held.gcn != gcn) return false;
    std::size_t next = 0;
    for (std::uint32_t resource = 0; resource < info.images.size(); resource++) {
        if (info.images[resource].table == NoTable) continue;
        if (next == held.images.size()) return false;
        const auto& input = held.images[next++];
        const auto& modes = info.runtimeImageModes[resource];
        if (input.resource != resource || input.reducing != reducing[resource] || input.directSamplers != directSamplerMask(info, resource) || input.modes.size() != modes.size() || input.image != resolutionView(info.images[resource])) return false;
        for (std::size_t mode = 0; mode < modes.size(); mode++) {
            if (input.modes[mode] != resolutionView(modes[mode])) return false;
        }
    }
    if (next != held.images.size()) return false;
    next = 0;
    for (std::uint32_t resource = 0; resource < info.samplers.size(); resource++) {
        if (info.samplers[resource].table == NoTable) continue;
        if (next == held.samplers.size() || held.samplers[next].resource != resource || held.samplers[next].table != info.samplers[resource].table) return false;
        next++;
    }
    return next == held.samplers.size();
}

template <typename T>
std::size_t heldWords(std::size_t capacity) {
    return (capacity * sizeof(T) + sizeof(std::uint32_t) - 1u) / sizeof(std::uint32_t);
}

template <typename T>
std::size_t heldWords(const std::vector<T>& values) {
    return heldWords<T>(values.capacity());
}

template <typename T>
std::size_t heldWords(const SharedValues<T>& values) {
    return heldWords<T>(values.capacity());
}

std::size_t inputsFootprint(const ResolutionInputs& inputs) {
    std::size_t footprint = heldWords(inputs.images) + heldWords(inputs.samplers);
    for (const auto& input : inputs.images) footprint += heldWords(input.modes);
    return footprint;
}

constexpr std::size_t ResolutionMemoEntries = 256;
constexpr std::size_t ResolutionMemoWords = std::size_t{1} << 23u;

std::uint64_t resolutionKey(std::uint64_t hash, const ImageTableSnapshot& snapshot) {
    for (const auto* columns : {&snapshot.tables, &snapshot.nested}) {
        for (const auto& column : *columns) {
            hash = (hash ^ column.base) * 0x100000001b3ull;
            hash = (hash ^ reinterpret_cast<std::uintptr_t>(column.codes.data())) * 0x100000001b3ull;
            hash = (hash ^ reinterpret_cast<std::uintptr_t>(column.words.data())) * 0x100000001b3ull;
            hash = (hash ^ reinterpret_cast<std::uintptr_t>(column.pointers.data())) * 0x100000001b3ull;
        }
    }
    return hash;
}

struct ResolutionColumn {
    std::uint64_t base;
    std::uint64_t size;
    std::uint32_t records;
    std::uint32_t keys;
    std::uint32_t fault;
    bool outside;
    bool nested;
    bool pointerKeyed;
    std::weak_ptr<const void> pointers;
    std::weak_ptr<const void> codes;
    std::weak_ptr<const void> words;
    std::vector<ImageTableColumnSnapshot::ResourceView> resourceViews;

    explicit ResolutionColumn(const ImageTableColumnSnapshot& column)
        : base(column.base), size(column.size), records(column.records), keys(column.keys), fault(column.fault),
          outside(column.outside), nested(column.nested), pointerKeyed(column.pointerKeyed), pointers(column.pointers.Identity()),
          codes(column.codes.Identity()), words(column.words.Identity()), resourceViews(column.resourceViews) {}

    bool Matches(const ImageTableColumnSnapshot& column) const {
        return base == column.base && size == column.size && records == column.records && keys == column.keys && fault == column.fault &&
               outside == column.outside && nested == column.nested && pointerKeyed == column.pointerKeyed && column.pointers.Shares(pointers) &&
               column.codes.Shares(codes) && column.words.Shares(words) && resourceViews == column.resourceViews;
    }
};

bool sameColumns(const std::vector<ResolutionColumn>& held, const std::vector<ImageTableColumnSnapshot>& columns) {
    return std::ranges::equal(held, columns, &ResolutionColumn::Matches);
}

struct ResolutionMemoEntry {
    struct Block {
        const void* data;
        std::size_t words;
    };

    ResolutionInputs inputs;
    std::vector<ResolutionColumn> tables;
    std::vector<ResolutionColumn> nested;
    std::shared_ptr<const ResolvedImageTables> resolved;
    std::vector<Block> blocks;
    std::size_t words = 0;
    std::atomic<std::uint64_t> used{0};

    bool MeasureFootprint() {
        words = inputsFootprint(inputs) + heldWords(resolved->map) + heldWords(resolved->elements) + heldWords(resolved->samplers) + heldWords(resolved->poison);
        for (const auto* columns : {&tables, &nested}) {
            words += heldWords(*columns);
            for (const auto& column : *columns) {
                words += heldWords(column.resourceViews);
                for (const auto& view : column.resourceViews) {
                    if (!view.words.empty()) blocks.push_back({view.words.data(), heldWords(view.words)});
                    words += heldWords(view.identities);
                }
            }
        }
        std::ranges::sort(blocks, {}, &Block::data);
        blocks.erase(std::ranges::unique(blocks, {}, &Block::data).begin(), blocks.end());
        words += heldWords(blocks);
        auto total = words;
        for (const auto& block : blocks) total += block.words;
        return total <= ResolutionMemoWords;
    }
};

struct ResolutionMemo {
    using Entries = std::unordered_multimap<std::uint64_t, std::unique_ptr<ResolutionMemoEntry>>;
    std::shared_mutex mutex;
    Entries entries;
    std::atomic<std::uint64_t> clock{1};
    std::unordered_map<const void*, std::size_t> owners;
    std::size_t words = 0;

    void Remove(Entries::iterator it) {
        const auto& entry = *it->second;
        words -= entry.words;
        for (const auto& block : entry.blocks) {
            const auto use = owners.find(block.data);
            if (--use->second == 0) {
                words -= block.words;
                owners.erase(use);
            }
        }
        entries.erase(it);
    }

    void Insert(std::uint64_t key, std::unique_ptr<ResolutionMemoEntry> added) {
        added->used.store(clock.fetch_add(1, std::memory_order_relaxed), std::memory_order_relaxed);
        const auto it = entries.emplace(key, std::move(added));
        auto& entry = *it->second;
        words += entry.words;
        std::size_t tracked = 0;
        try {
            for (const auto& block : entry.blocks) {
                if (owners[block.data]++ == 0u) words += block.words;
                ++tracked;
            }
        } catch (...) {
            entry.blocks.resize(tracked);
            Remove(it);
            throw;
        }
        while (entries.size() > ResolutionMemoEntries || words > ResolutionMemoWords) {
            Remove(std::ranges::min_element(entries, {}, [](const auto& item) { return item.second->used.load(std::memory_order_relaxed); }));
        }
    }
};

ResolutionMemo& resolutionMemo() {
    static ResolutionMemo memo;
    return memo;
}

ResolvedImageTables resolveImageTables(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::uint64_t memoKey, bool gcn) {
    namespace Abi = ImageTableAbi;
    ResolvedImageTables out;
    const auto count = imageTableCount(info);
    if (count == 0u) return out;
    checkImageTables(info, snapshot, count);
    const auto& tables = snapshot.tables;
    std::size_t mapWords = static_cast<std::size_t>(Abi::HeaderWords) + static_cast<std::size_t>(Abi::TableWords) * count;
    std::size_t distinctImages = 0;
    for (const auto& image : info.images) {
        if (image.table == NoTable) continue;
        const auto& column = tables.tables.at(image.table);
        const auto keys = std::min<std::size_t>(column.keys, column.codes.size());
        const auto distinct = std::min<std::size_t>(keys, column.words.size());
        mapWords += keys + static_cast<std::size_t>(Abi::ImageRecordWords) * distinct;
        distinctImages += distinct;
    }
    for (const auto& sampler : info.samplers) {
        if (sampler.table == NoTable) continue;
        const auto& column = tables.tables.at(sampler.table);
        const auto keys = std::min<std::size_t>(column.keys, column.codes.size());
        const auto distinct = std::min<std::size_t>(keys, column.words.size()) + 1u;
        mapWords += keys + static_cast<std::size_t>(Abi::SamplerRecordWords) * distinct + distinct;
    }
    out.map.reserve(std::min<std::size_t>(mapWords + distinctImages, Abi::MaxMapWords));
    out.elements.reserve(std::min<std::size_t>(distinctImages, Abi::ImageElementBudget));
    out.poison.reserve(4u);
    out.map.assign(Abi::HeaderWords + Abi::TableWords * count, 0u);
    const auto growMap = [&](std::size_t words) {
        if (out.map.size() > Abi::MaxMapWords || words > Abi::MaxMapWords - out.map.size()) throw std::runtime_error("image table map exceeds its word budget");
    };
    out.map[Abi::HeaderVersion] = Abi::Version;
    out.poison.push_back({{}, 0u, NoTable, PoisonReason::OutsideSnapshot});
    out.poison.push_back({{}, 0u, NoTable, PoisonReason::OutsideDomain});
    HashScratchIndex poisonIndex{threadScratch<HashSlot, PoisonIndexTag>()};
    std::vector<bool> expected;
    std::size_t expectedCount = 0;
    const auto poison = [&](std::uint32_t resource, PoisonReason reason, const DescriptorValue* words) {
        const auto value = words != nullptr ? *words : DescriptorValue{};
        const auto hash = hashWords(value.dwords, (static_cast<std::uint64_t>(resource) << 40u) ^ (static_cast<std::uint64_t>(reason) << 8u) ^ value.dwordCount);
        auto index = poisonIndex.Find(hash, [&](std::uint32_t known) {
            const auto& record = out.poison[known];
            return record.resource == resource && record.reason == reason && record.words == value.dwords && record.dwordCount == value.dwordCount;
        });
        if (!index.has_value()) {
            index = static_cast<std::uint32_t>(out.poison.size());
            out.poison.push_back({value.dwords, value.dwordCount, resource, reason});
            poisonIndex.Insert(hash, *index);
        }
        if (*index >= expected.size()) expected.resize(out.poison.size(), false);
        if (!expected[*index]) {
            expected[*index] = true;
            expectedCount++;
        }
        return Abi::PoisonCode(*index);
    };
    HashScratchIndex elementIndex{threadScratch<HashSlot, ElementIndexTag>()};
    HashScratchIndex samplerIndex{threadScratch<HashSlot, SamplerIndexTag>()};
    std::vector<SamplerMask> directSamplers(info.images.size());
    for (const auto& pair : info.sampledPairs) {
        if (info.samplers.at(pair.sampler).table == NoTable) directSamplers.at(pair.image).Set(pair.sampler);
    }
    const auto reducingSampler = reducingSamplers(info, snapshot);
    std::uint64_t decodes = 0;
    std::uint64_t decodesShared = 0;
    std::uint64_t columnHits = 0;
    std::vector<std::uint64_t> interfaces(memoKey != 0u ? info.images.size() : 0u, 0u);
    const auto interfaceOf = [&](std::uint32_t resource) {
        if (resource >= interfaces.size()) return std::uint64_t{0};
        if (interfaces[resource] == 0u) interfaces[resource] = decodeInterface(info.images[resource], info.runtimeImageModes[resource], gcn);
        return interfaces[resource];
    };
    const auto imageRecord = [&](std::uint32_t resource, const DescriptorValue& words, std::atomic<std::uint32_t>* known) {
        const auto& image = info.images[resource];
        const auto& modes = info.runtimeImageModes[resource];
        std::array<std::uint32_t, Abi::ImageRecordWords> record{0u, words.dwords[3], 0u};
        if ((words.availableDwordMask & (1u << 3u)) == 0u) {
            record[Abi::ImageRecordFlags] = poison(resource, PoisonReason::OutsideSnapshot, &words);
            const auto offset = static_cast<std::uint32_t>(out.map.size());
            growMap(record.size());
            out.map.insert(out.map.end(), record.begin(), record.end());
            return offset;
        }
        auto decoded = known != nullptr && words.dwordCount == 8u ? known->load(std::memory_order_relaxed) : Undecoded;
        if (decoded != Undecoded) {
            ++columnHits;
        } else {
            decoded = decodeTableEntry(image, modes, words, interfaceOf(resource), gcn, decodes, decodesShared);
            if (known != nullptr && words.dwordCount == 8u) known->store(decoded, std::memory_order_relaxed);
        }
        if ((decoded & DecodeFailed) != 0u) {
            record[Abi::ImageRecordFlags] = poison(resource, static_cast<PoisonReason>(decoded & ~DecodeFailed), &words);
        } else {
            const auto& mode = modes.at(decoded);
            if (mode.dimension == RdnaImageDimension::Dim2DMsaa || mode.dimension == RdnaImageDimension::Dim2DMsaaArray) {
                record[Abi::ImageRecordFlags] = poison(resource, PoisonReason::Multisampled, &words);
            } else if (requiresPointSampler(mode) && reducingSampler[resource]) {
                record[Abi::ImageRecordFlags] = poison(resource, PoisonReason::Reduction, &words);
            } else {
                auto element = words.dwords;
                if (image.packed && image.resourceClass == ImageResourceClass::Storage) {
                    auto viewFormat = mode.packedFormat;
                    switch (viewFormat) {
                        case IrBufferFormat::Format8UNorm:
                        case IrBufferFormat::Format8SNorm: viewFormat = IrBufferFormat::Format8UInt; break;
                        case IrBufferFormat::Format16UNorm:
                        case IrBufferFormat::Format16SNorm:
                        case IrBufferFormat::Format16Float: viewFormat = IrBufferFormat::Format16UInt; break;
                        case IrBufferFormat::Format8_8UNorm:
                        case IrBufferFormat::Format8_8SNorm: viewFormat = IrBufferFormat::Format8_8UInt; break;
                        case IrBufferFormat::Format16_16UNorm:
                        case IrBufferFormat::Format16_16SNorm:
                        case IrBufferFormat::Format16_16Float: viewFormat = IrBufferFormat::Format16_16UInt; break;
                        case IrBufferFormat::Format8_8_8_8UNorm:
                        case IrBufferFormat::Format8_8_8_8SNorm: viewFormat = IrBufferFormat::Format8_8_8_8UInt; break;
                        case IrBufferFormat::Format16_16_16_16UNorm:
                        case IrBufferFormat::Format16_16_16_16SNorm:
                        case IrBufferFormat::Format16_16_16_16Float: viewFormat = IrBufferFormat::Format16_16_16_16UInt; break;
                        case IrBufferFormat::Format16SInt: viewFormat = IrBufferFormat::Format16UInt; break;
                        case IrBufferFormat::Format8_8SInt: viewFormat = IrBufferFormat::Format8_8UInt; break;
                        case IrBufferFormat::Format16_16SInt: viewFormat = IrBufferFormat::Format16_16UInt; break;
                        case IrBufferFormat::Format8SInt: viewFormat = IrBufferFormat::Format8UInt; break;
                        case IrBufferFormat::Format8_8_8_8SInt: viewFormat = IrBufferFormat::Format8_8_8_8UInt; break;
                        case IrBufferFormat::Format16_16_16_16SInt: viewFormat = IrBufferFormat::Format16_16_16_16UInt; break;
                        case IrBufferFormat::Format32SInt: viewFormat = IrBufferFormat::Format32UInt; break;
                        case IrBufferFormat::Format32_32SInt: viewFormat = IrBufferFormat::Format32_32UInt; break;
                        case IrBufferFormat::Format32_32_32_32SInt: viewFormat = IrBufferFormat::Format32_32_32_32UInt; break;
                        default: break;
                    }
                    element[1] = (element[1] & ~(0x1ffu << 20u)) | (static_cast<std::uint32_t>(viewFormat) << 20u);
                }
                if (mode.conversionFormat != IrBufferFormat::Invalid || mode.depthBits || image.packed || image.byElements != 0u) element[3] = (element[3] & ~0xfffu) | ShaderImageIdentitySwizzle;
                const auto kind = DescriptorBindingForImage(mode);
                const auto hash = hashWords(element, (static_cast<std::uint64_t>(image.atomic64) << 25u) ^ (static_cast<std::uint64_t>(image.atomic) << 24u) ^ (static_cast<std::uint64_t>(mode.dimension) << 16u) ^ (static_cast<std::uint64_t>(mode.depthCompare) << 8u) ^ static_cast<std::uint64_t>(kind));
                auto index = elementIndex.Find(hash, [&](std::uint32_t known) {
                    const auto& entry = out.elements[known];
                    return entry.words == element && entry.dimension == mode.dimension && entry.depthCompare == mode.depthCompare && entry.kind == kind && entry.atomic == image.atomic && entry.atomic64 == image.atomic64;
                });
                if (!index.has_value() && out.elements.size() >= Abi::ImageElementBudget) {
                    record[Abi::ImageRecordFlags] = poison(resource, PoisonReason::Budget, &words);
                } else {
                    if (!index.has_value()) {
                        index = static_cast<std::uint32_t>(out.elements.size());
                        out.elements.push_back({element, mode.dimension, mode.depthCompare, kind, SamplerMask{}, image.atomic, image.atomic64});
                        elementIndex.Insert(hash, *index);
                    }
                    out.elements[*index].samplers |= directSamplers[resource];
                    record[Abi::ImageRecordFlags] = decoded << Abi::ModeShift;
                    record[Abi::ImageRecordElement] = *index;
                }
            }
        }
        const auto offset = static_cast<std::uint32_t>(out.map.size());
        growMap(record.size());
        out.map.insert(out.map.end(), record.begin(), record.end());
        return offset;
    };
    const auto samplerRecord = [&](std::uint32_t resource, const DescriptorValue& words) {
        std::array<std::uint32_t, Abi::SamplerRecordWords> record{0u, 0u};
        if ((words.dwords[0] & (1u << 15u)) != 0u) {
            record[Abi::SamplerRecordFlags] = poison(resource, PoisonReason::Unnormalized, &words);
        } else if (const auto reduction = (words.dwords[0] >> 29u) & 3u; reduction == 1u || reduction == 2u) {
            record[Abi::SamplerRecordFlags] = poison(resource, PoisonReason::Reduction, &words);
        } else {
            const bool hasBorder = Abi::SamplerClampsToBorder(words.dwords[0]);
            const std::uint32_t entryElements = hasBorder ? Abi::SamplerBorderEntryElements : Abi::SamplerEntryElements;
            const auto hash = hashWords(std::span(words.dwords.data(), 4u), 0);
            auto index = samplerIndex.Find(hash, [&](std::uint32_t known) {
                return std::equal(words.dwords.begin(), words.dwords.begin() + 4u, out.samplers[known].words.begin());
            });
            if (!index.has_value() && out.samplers.size() + entryElements > Abi::SamplerElementBudget) {
                record[Abi::SamplerRecordFlags] = poison(resource, PoisonReason::Budget, &words);
            } else {
                if (!index.has_value()) {
                    index = static_cast<std::uint32_t>(out.samplers.size());
                    for (std::uint32_t variant = 0; variant < 2u; variant++) {
                        const bool compare = variant == 1u;
                        for (std::uint32_t point = 0; point < 2u; point++) {
                            ImageTableSamplerElement element;
                            std::copy_n(words.dwords.begin(), 4u, element.words.begin());
                            element.compare = compare;
                            element.point = point != 0u;
                            out.samplers.push_back(element);
                        }
                    }
                    if (hasBorder) {
                        ImageTableSamplerElement integerElement;
                        std::copy_n(words.dwords.begin(), 4u, integerElement.words.begin());
                        integerElement.compare = false;
                        integerElement.point = true;
                        integerElement.integerBorder = true;
                        out.samplers.push_back(integerElement);
                    }
                    samplerIndex.Insert(hash, *index);
                }
                record[Abi::SamplerRecordFlags] = hasBorder ? Abi::SamplerHasIntegerBorderFlag : 0u;
                record[Abi::SamplerRecordElement] = *index;
            }
        }
        const auto offset = static_cast<std::uint32_t>(out.map.size());
        growMap(record.size());
        out.map.insert(out.map.end(), record.begin(), record.end());
        return offset;
    };
    std::vector<bool> outside(count, false);
    std::size_t recordCodes = 0;
    for (const auto& column : tables.tables) recordCodes = std::max(recordCodes, column.words.size());
    for (const auto& column : tables.nested) recordCodes = std::max(recordCodes, column.words.size());
    DenseScratchMap records(threadScratch<DenseSlot, TableRecordsTag>(), recordCodes);
    DenseScratchMap nestedRecords(threadScratch<DenseSlot, NestedRecordsTag>(), tables.nested.size());
    const auto fill = [&](auto&& self, std::uint32_t resource, std::uint32_t table, bool sampler, const ImageTableColumnSnapshot& column, std::uint32_t header) -> void {
        out.map[header + Abi::TableKeyCount] = column.keys;
        out.map[header + Abi::TableSizeLow] = static_cast<std::uint32_t>(column.size);
        out.map[header + Abi::TableSizeHigh] = static_cast<std::uint32_t>(column.size >> 32u);
        out.map[header + Abi::TableBaseLow] = static_cast<std::uint32_t>(column.base);
        out.map[header + Abi::TableBaseHigh] = static_cast<std::uint32_t>(column.base >> 32u);
        if (column.codes.size() != column.keys) throw std::runtime_error("image table snapshot has a truncated map");
        if (column.fault != 0u) {
            out.map[header + Abi::TableFault] = poison(resource, static_cast<PoisonReason>(column.fault & ~Abi::PoisonFlag), nullptr);
        } else if (!sampler && (info.images[resource].tableOperation == TableOperation::Unsupported || info.runtimeImageModes[resource].empty())) {
            out.map[header + Abi::TableFault] = poison(resource, PoisonReason::UnsupportedOperation, nullptr);
        }
        outside[table] = outside[table] || column.outside;
        const bool byPointer = column.nested || column.pointerKeyed;
        const auto mapStart = static_cast<std::uint32_t>(out.map.size());
        if (!byPointer) {
            growMap(column.keys);
            out.map[header + Abi::TableMapStart] = mapStart;
            out.map.resize(out.map.size() + column.keys, 0u);
        } else if (column.pointers.size() != column.keys) {
            throw std::runtime_error("pointer-keyed image table snapshot has no pointer for each record");
        }
        std::shared_ptr<ColumnDecode> columnDecodes;
        if (!sampler && !column.nested && memoKey != 0u && !GcnGuestShaders() && column.words.size() >= ColumnDecodeMinimum && out.map[header + Abi::TableFault] == 0u) {
            const auto view = std::find_if(column.resourceViews.begin(), column.resourceViews.end(), [resource](const auto& candidate) { return candidate.resource == resource; });
            columnDecodes = columnDecode(view != column.resourceViews.end() ? view->words : column.words, interfaceOf(resource));
        }
        std::map<std::uint64_t, std::uint32_t> pointers;
        if (column.nested) nestedRecords.Clear();
        else records.Clear();
        for (std::uint32_t key = 0; key < column.keys; key++) {
            const auto code = column.codes[key];
            if (byPointer && column.pointers[key] == Abi::UncapturedPointer) continue;
            std::uint32_t mapped = Abi::NullCode;
            if ((code & Abi::PoisonFlag) != 0u) {
                const auto reason = static_cast<PoisonReason>(code & ~Abi::PoisonFlag);
                mapped = reason == PoisonReason::OutsideDomain ? Abi::PoisonCode(Abi::OutsideDomainPoison) : poison(resource, reason, nullptr);
            } else if (column.nested && out.map[header + Abi::TableFault] == 0u) {
                if (const auto known = nestedRecords.Find(code)) {
                    mapped = *known;
                } else {
                    const auto& child = tables.nested.at(code);
                    if (child.nested) throw std::runtime_error("image table snapshot has unsupported recursive children");
                    mapped = static_cast<std::uint32_t>(out.map.size());
                    growMap(Abi::TableWords);
                    out.map.resize(out.map.size() + Abi::TableWords, 0u);
                    nestedRecords.Set(code, mapped);
                    self(self, resource, table, sampler, child, mapped);
                }
            } else if (out.map[header + Abi::TableFault] == 0u) {
                if (const auto known = records.Find(code)) {
                    mapped = *known;
                } else {
                    const auto& rawWords = column.words.at(code);
                    const auto view = sampler ? column.resourceViews.end() : std::find_if(column.resourceViews.begin(), column.resourceViews.end(), [resource](const auto& candidate) { return candidate.resource == resource; });
                    const auto words = sampler ? rawWords : view != column.resourceViews.end() ? view->words.at(code) : gcnTableImageWords(rawWords, gcn);
                    if (sampler || (words.availableDwordMask & (1u << 3u)) == 0u || !nullImageDescriptor(info.images[resource], words)) mapped = sampler ? samplerRecord(resource, words) : imageRecord(resource, words, columnDecodes != nullptr && code < columnDecodes->values.size() ? &columnDecodes->values[code] : nullptr);
                    records.Set(code, mapped);
                }
            }
            if (byPointer) {
                const auto [found, inserted] = pointers.try_emplace(column.pointers[key], mapped);
                if (!inserted && found->second != mapped) throw std::runtime_error("pointer-keyed image table captured conflicting values at one pointer");
            } else {
                out.map[mapStart + key] = mapped;
            }
        }
        if (byPointer) {
            if (pointers.size() > Abi::MaxParentKeys) throw std::runtime_error("pointer-keyed image table has too many pointers");
            growMap(pointers.size() * Abi::PointerRecordWords);
            out.map[header + Abi::TableKeyCount] = static_cast<std::uint32_t>(pointers.size());
            out.map[header + Abi::TableMapStart] = static_cast<std::uint32_t>(out.map.size());
            for (const auto& [pointer, code] : pointers) {
                out.map.push_back(static_cast<std::uint32_t>(pointer));
                out.map.push_back(static_cast<std::uint32_t>(pointer >> 32u));
                out.map.push_back(code);
            }
            out.map[header + Abi::TableOutsideCode] = poison(resource, PoisonReason::Unmapped, nullptr);
        } else if (sampler && out.map[header + Abi::TableFault] == 0u) {
            DescriptorValue zero;
            zero.dwordCount = 4u;
            out.map[header + Abi::TableOutsideCode] = samplerRecord(resource, zero);
        }
    };
    for (std::uint32_t resource = 0; resource < info.images.size(); resource++) {
        if (info.images[resource].table != NoTable) fill(fill, resource, info.images[resource].table, false, tables.tables.at(info.images[resource].table), Abi::TableHeader(info.images[resource].table));
    }
    for (std::uint32_t resource = 0; resource < info.samplers.size(); resource++) {
        if (info.samplers[resource].table != NoTable) fill(fill, resource, info.samplers[resource].table, true, tables.tables.at(info.samplers[resource].table), Abi::TableHeader(info.samplers[resource].table));
    }
    out.map[Abi::HeaderElementCount] = static_cast<std::uint32_t>(out.elements.size());
    out.map[Abi::HeaderSamplerCount] = static_cast<std::uint32_t>(out.samplers.size());
    out.map[Abi::HeaderPoisonCount] = static_cast<std::uint32_t>(out.poison.size());
    out.map[Abi::HeaderTableCount] = count;
    out.map[Abi::HeaderElementFaults] = static_cast<std::uint32_t>(out.map.size());
    growMap(out.elements.size());
    out.map.resize(out.map.size() + out.elements.size(), 0u);
    out.map[Abi::HeaderSamplerFaults] = static_cast<std::uint32_t>(out.map.size());
    growMap(out.samplers.size());
    out.map.resize(out.map.size() + out.samplers.size(), 0u);
    out.faults = static_cast<std::uint32_t>(expectedCount + static_cast<std::size_t>(std::count(outside.begin(), outside.end(), true)));
    if (decodes != 0u || decodesShared != 0u || columnHits != 0u) {
        auto& totals = tableReuseTotals();
        if (decodes != 0u) totals.decodes.fetch_add(decodes, std::memory_order_relaxed);
        if (decodesShared != 0u) totals.decodesShared.fetch_add(decodesShared, std::memory_order_relaxed);
        if (columnHits != 0u) totals.columnHits.fetch_add(columnHits, std::memory_order_relaxed);
    }
    return out;
}

}

ResolvedImageTables ResourceMaterializer::ResolveImageTables(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::uint64_t memoKey) {
    return resolveImageTables(info, snapshot, memoKey, GcnGuestShaders());
}

std::shared_ptr<const ResolvedImageTables> ResourceMaterializer::UnboundImageTables(const ShaderInfo& info, const ResourceSnapshot& snapshot) {
    namespace Abi = ImageTableAbi;
    const auto count = imageTableCount(info);
    if (count == 0u) return ResolveImageTablesShared(info, snapshot, 0u);
    checkImageTables(info, snapshot, count);
    const auto reasonBit = [](std::uint32_t code) {
        const auto reason = code & ~Abi::PoisonFlag;
        if (reason >= static_cast<std::uint32_t>(PoisonReason::Count)) throw std::runtime_error("image table snapshot has an unknown poison code");
        return std::uint64_t{1} << reason;
    };
    const auto captured = [&](const ImageTableColumnSnapshot& column) {
        if (column.codes.size() != column.keys) throw std::runtime_error("image table snapshot has a truncated map");
        const bool byPointer = column.nested || column.pointerKeyed;
        if (byPointer && column.pointers.size() != column.keys) throw std::runtime_error("pointer-keyed image table snapshot has no pointer for each record");
        std::uint64_t reasons = column.fault != 0u ? reasonBit(column.fault) : 0u;
        if (byPointer) reasons |= std::uint64_t{1} << static_cast<std::uint32_t>(PoisonReason::Unmapped);
        std::uint32_t flags = 0;
        for (const auto code : column.codes) flags |= code;
        if ((flags & Abi::PoisonFlag) == 0u) return reasons;
        for (std::uint32_t key = 0; key < column.keys; key++) {
            if ((column.codes[key] & Abi::PoisonFlag) != 0u && !(byPointer && column.pointers[key] == Abi::UncapturedPointer)) reasons |= reasonBit(column.codes[key]);
        }
        return reasons;
    };
    std::uint64_t nested = 0;
    for (const auto& column : snapshot.tables.nested) nested |= captured(column);
    auto out = std::make_shared<ResolvedImageTables>();
    out->poison.push_back({{}, 0u, NoTable, PoisonReason::OutsideSnapshot});
    out->poison.push_back({{}, 0u, NoTable, PoisonReason::OutsideDomain});
    const auto append = [&](std::uint32_t resource, std::uint32_t table) {
        const auto& column = snapshot.tables.tables.at(table);
        auto reasons = captured(column) | (column.nested && column.fault == 0u ? nested : 0u);
        reasons &= ~(std::uint64_t{1} << static_cast<std::uint32_t>(PoisonReason::OutsideDomain));
        for (; reasons != 0u; reasons &= reasons - 1u) out->poison.push_back({{}, 0u, resource, static_cast<PoisonReason>(std::countr_zero(reasons))});
    };
    for (std::uint32_t resource = 0; resource < info.images.size(); resource++) {
        if (info.images[resource].table != NoTable) append(resource, info.images[resource].table);
    }
    for (std::uint32_t resource = 0; resource < info.samplers.size(); resource++) {
        if (info.samplers[resource].table != NoTable) append(resource, info.samplers[resource].table);
    }
    if (VerifyTableResolutionReuse()) {
        const auto resolved = resolveImageTables(info, snapshot, 0u, GcnGuestShaders());
        for (const auto reason : {PoisonReason::Unmapped, PoisonReason::Inactive}) {
            const auto holds = [&](const ResolvedImageTables& tables) { return std::ranges::any_of(tables.poison, [&](const ImageTablePoisonRecord& record) { return record.reason == reason; }); };
            if (holds(resolved) != holds(*out)) throw std::runtime_error("an unbound image table reports other unmapped or inactive entries than resolving it");
        }
    }
    return out;
}

std::uint32_t ResourceMaterializer::ImageTableCount(const ShaderInfo& info) {
    return imageTableCount(info);
}

void ResourceMaterializer::MergeRanges(std::vector<std::pair<std::uint64_t, std::uint64_t>>& ranges) {
    std::sort(ranges.begin(), ranges.end());
    std::size_t merged = 0;
    for (const auto& range : ranges) {
        if (merged != 0u && ranges[merged - 1u].first != 0u && range.first - ranges[merged - 1u].first <= ranges[merged - 1u].second) {
            auto& previous = ranges[merged - 1u];
            previous.second = std::max(previous.second, range.first - previous.first + range.second);
        } else {
            ranges[merged++] = range;
        }
    }
    ranges.resize(merged);
}

std::shared_ptr<const ResolvedImageTables> ResourceMaterializer::ResolveImageTablesShared(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::uint64_t memoKey) {
    const auto count = imageTableCount(info);
    if (count == 0u) {
        struct EmptyTablesStorage {};
        auto& none = HostThreadLocal<std::shared_ptr<const ResolvedImageTables>, EmptyTablesStorage>();
        if (!none) none = std::make_shared<const ResolvedImageTables>();
        return none;
    }
    checkImageTables(info, snapshot, count);
    auto& totals = tableReuseTotals();
    if (MaterializeProfiled()) totals.resolutionCalls.fetch_add(1, std::memory_order_relaxed);
    const bool gcn = GcnGuestShaders();
    if (memoKey == 0u || !TableResolutionReuse()) {
        auto resolved = std::make_shared<const ResolvedImageTables>(resolveImageTables(info, snapshot, memoKey, gcn));
        totals.resolutions.fetch_add(1, std::memory_order_relaxed);
        return resolved;
    }
    const auto reducing = reducingSamplers(info, snapshot);
    const auto hash = resolutionInputsHash(info, reducing, gcn);
    const auto key = resolutionKey(hash, snapshot.tables);
    auto& memo = resolutionMemo();
    const auto find = [&]() -> std::shared_ptr<const ResolvedImageTables> {
        const auto [first, last] = std::as_const(memo.entries).equal_range(key);
        for (auto it = first; it != last; ++it) {
            auto& entry = *it->second;
            if (!sameInputs(entry.inputs, hash, gcn, info, reducing) || !sameColumns(entry.tables, snapshot.tables.tables) || !sameColumns(entry.nested, snapshot.tables.nested)) continue;
            auto used = entry.used.load(std::memory_order_relaxed);
            const auto stamp = memo.clock.fetch_add(1, std::memory_order_relaxed);
            while (used < stamp && !entry.used.compare_exchange_weak(used, stamp, std::memory_order_relaxed)) {}
            return entry.resolved;
        }
        return {};
    };
    std::shared_ptr<const ResolvedImageTables> shared;
    {
        std::shared_lock lock(memo.mutex);
        shared = find();
    }
    if (shared) {
        totals.resolutionsShared.fetch_add(1, std::memory_order_relaxed);
    } else {
        auto resolved = std::make_shared<const ResolvedImageTables>(resolveImageTables(info, snapshot, memoKey, gcn));
        totals.resolutions.fetch_add(1, std::memory_order_relaxed);
        auto added = std::make_unique<ResolutionMemoEntry>();
        added->inputs = resolutionInputs(info, reducing, hash, gcn);
        added->tables = std::vector<ResolutionColumn>(snapshot.tables.tables.begin(), snapshot.tables.tables.end());
        added->nested = std::vector<ResolutionColumn>(snapshot.tables.nested.begin(), snapshot.tables.nested.end());
        added->resolved = resolved;
        if (!added->MeasureFootprint()) return resolved;
        std::unique_lock lock(memo.mutex);
        shared = find();
        if (!shared) {
            memo.Insert(key, std::move(added));
            return resolved;
        }
    }
    if (VerifyTableResolutionReuse() && resolveImageTables(info, snapshot, 0u, gcn) != *shared) throw std::runtime_error("a shared image table resolution differs from resolving the table again");
    return shared;
}

namespace {

struct BindlessAnyField {
    template<typename TField>
    operator TField() const;
};

template<typename TStruct, std::size_t... Index>
constexpr bool bindlessBracedWith(std::index_sequence<Index...>) {
    return requires { TStruct{(static_cast<void>(Index), BindlessAnyField{})...}; };
}

template<typename TStruct, std::size_t Count = 0>
constexpr std::size_t bindlessFieldCount() {
    if constexpr (bindlessBracedWith<TStruct>(std::make_index_sequence<Count + 1>{})) return bindlessFieldCount<TStruct, Count + 1>();
    else return Count;
}

static_assert(bindlessFieldCount<ImageResource>() == 57, "ImageResource changed: update mixBindlessInterface");
static_assert(bindlessFieldCount<ImageOverwrite>() == 4, "ImageOverwrite changed: update mixBindlessInterface");
static_assert(bindlessFieldCount<ImageOverwriteAxis>() == 6, "ImageOverwriteAxis changed: update mixBindlessInterface");
static_assert(bindlessFieldCount<ImageOverwriteRange>() == 5, "ImageOverwriteRange changed: update mixBindlessInterface");

ImageResource bindlessInterfaceImage(const ImageResource& image) {
    auto normalized = image;
    normalized.source = 0u;
    normalized.firstUsePc = 0u;
    if (normalized.table != NoTable) normalized.table = 0u;
    return normalized;
}

std::uint64_t mixBindlessInterface(std::uint64_t hash, const ImageResource& image) {
    const auto mix = [&](std::uint64_t value) {
        hash ^= value;
        hash *= 0x100000001b3ull;
    };
    mix(image.source);
    mix(image.firstUsePc);
    mix(static_cast<std::uint64_t>(image.resourceClass));
    mix(static_cast<std::uint64_t>(image.numericClass));
    mix(static_cast<std::uint64_t>(image.dimension));
    mix(static_cast<std::uint64_t>(image.mipMode));
    mix(image.mipCount);
    mix(static_cast<std::uint64_t>(image.conversionFormat));
    mix(image.shaderSwizzle);
    mix((image.read ? 1u : 0u) | (image.written ? 2u : 0u) | (image.atomic ? 4u : 0u) | (image.atomic64 ? 8u : 0u) | (image.depthCompare ? 16u : 0u) | (image.cube ? 32u : 0u) | (image.r128 ? 64u : 0u) | (image.srgbDecode ? 128u : 0u) | (image.narrowAtomicCompatible ? 256u : 0u));
    mix((image.srgbDecodeCompatible ? 1u : 0u) | (image.depthBits ? 2u : 0u) | (image.depthUnorm16 ? 4u : 0u) | (image.packed ? 8u : 0u) | (image.fmaskCompatible ? 16u : 0u) | (image.depthBitsCompatible ? 32u : 0u) | (image.constantSwizzle ? 64u : 0u) | (image.constantSwizzleCompatible ? 128u : 0u));
    mix((image.flatVolumeCompatible ? 1u : 0u) | (image.flatLineCompatible ? 2u : 0u) | (image.foldTexelOffsetsOnly ? 4u : 0u) | (image.table != NoTable ? 8u : 0u) | (image.cubeFaceCompatible ? 16u : 0u) | (image.singleMipPlaneBiasCompatible ? 32u : 0u) | (image.flatVolumeLineCompatible ? 64u : 0u) | (image.volumeArraySampleCompatible ? 128u : 0u));
    mix((image.adjustedSample ? 1u : 0u) | (image.dimensionQueryOnly ? 2u : 0u) | (image.sampledOnly ? 4u : 0u) | (image.convertedSamples ? 8u : 0u) | (image.remappedDepth1D ? 16u : 0u) | (image.gathered ? 32u : 0u) | (image.layerRowsCompatible ? 64u : 0u) | (image.layerRows ? 128u : 0u) | (image.cubeTexelOffsetsOnly ? 256u : 0u));
    mix((image.optionalDescriptor ? 1u : 0u) | (image.volumeGather ? 2u : 0u) | (image.nestedTable ? 4u : 0u) | (image.targetMerge ? 8u : 0u) | (image.overwrite.proved ? 16u : 0u));
    mix(image.narrowAtomicCompatible ? 1u : 0u);
    mix(image.shortCubeCompatible ? 1u : 0u);
    mix(image.srgbDecodeFormats);
    mix(image.maxArrayLayers);
    mix(image.byElements);
    mix(image.byComponents);
    mix(image.byTexelBytes);
    mix(static_cast<std::uint64_t>(image.packedFormat));
    mix(image.emulatedCompare);
    mix(image.table);
    mix(static_cast<std::uint64_t>(image.tableOperation));
    mix(image.overwrite.fullGroups);
    for (const auto& axis : image.overwrite.axes) {
        mix(axis.groupAxis);
        mix(axis.tile);
        mix(axis.offsetRegister);
        mix(axis.boundRegister);
        mix(axis.boundImmediate);
        mix(axis.maxLane);
    }
    for (const auto& range : image.overwrite.ranges) {
        mix(range.groupAxis);
        mix(range.scale);
        mix(static_cast<std::uint32_t>(range.minLane));
        mix(static_cast<std::uint32_t>(range.maxLane));
        mix(range.bits);
    }
    return hash;
}

struct BindlessInterfaceRegistry {
    std::mutex mutex;
    std::unordered_map<std::uint64_t, std::shared_ptr<const BindlessInterface>> interfaces;
};

BindlessInterfaceRegistry& bindlessInterfaces() {
    static BindlessInterfaceRegistry registry;
    return registry;
}

}

bool ResourceMaterializer::BindlessCandidate(const ImageResource& image, IrShaderStage stage) {
    if (stage == IrShaderStage::Unknown || stage == IrShaderStage::Fetch) return false;
    return image.table != NoTable && !image.nestedTable && !image.packed && image.byElements == 0u && image.resourceClass == ImageResourceClass::Sampled && image.tableOperation == TableOperation::Supported;
}

bool ResourceMaterializer::BindlessImage(const ShaderInfo& info, IrShaderStage stage, std::uint32_t resource) {
    if (resource >= info.images.size() || resource >= info.runtimeImageModes.size() || !BindlessCandidate(info.images[resource], stage) || info.runtimeImageModes[resource].empty()) return false;
    for (const auto& pair : info.sampledPairs) {
        if (pair.image == resource && pair.sampler < info.samplers.size() && info.samplers[pair.sampler].nestedTable) return false;
    }
    return true;
}

bool ResourceMaterializer::UsesBindlessImages(const ShaderInfo& info, IrShaderStage stage) {
    for (std::uint32_t resource = 0; resource < info.images.size(); ++resource) {
        if (BindlessImage(info, stage, resource)) return true;
    }
    return false;
}

bool ResourceMaterializer::AllBindlessImageTables(const ShaderInfo& info, IrShaderStage stage) {
    bool tables = false;
    for (std::uint32_t resource = 0; resource < info.images.size(); ++resource) {
        if (info.images[resource].table == NoTable) continue;
        if (!BindlessImage(info, stage, resource)) return false;
        tables = true;
    }
    for (const auto& pair : info.sampledPairs) {
        if (pair.sampler >= info.samplers.size() || info.samplers[pair.sampler].table == NoTable) continue;
        if (!BindlessImage(info, stage, pair.image)) return false;
        tables = true;
    }
    return tables;
}

bool ResourceMaterializer::RequiresPointSampler(const ImageResource& mode) {
    return requiresPointSampler(mode);
}

std::uint64_t ResourceMaterializer::BindlessInterfaceId(const ImageResource& image, std::span<const ImageResource> modes) {
    auto hash = mixBindlessInterface(0xcbf29ce484222325ull, bindlessInterfaceImage(image));
    hash = (hash ^ modes.size()) * 0x100000001b3ull;
    for (const auto& mode : modes) hash = mixBindlessInterface(hash, bindlessInterfaceImage(mode));
    return hash;
}

std::uint64_t ResourceMaterializer::RegisterBindlessInterface(const ImageResource& source, std::span<const ImageResource> modes) {
    const auto image = bindlessInterfaceImage(source);
    const auto id = BindlessInterfaceId(image, modes);
    const auto same = [&](const BindlessInterface& entry) {
        if (entry.image != image || entry.modes.size() != modes.size()) return false;
        for (std::size_t index = 0; index < modes.size(); ++index) {
            if (entry.modes[index] != bindlessInterfaceImage(modes[index])) return false;
        }
        return true;
    };
    auto& registry = bindlessInterfaces();
    std::lock_guard lock(registry.mutex);
    if (const auto found = registry.interfaces.find(id); found != registry.interfaces.end()) {
        if (!same(*found->second)) throw std::runtime_error("bindless images: two image interfaces share the id 0x" + hexText(id));
        return id;
    }
    auto entry = std::make_shared<BindlessInterface>();
    entry->id = id;
    entry->image = image;
    for (const auto& mode : modes) entry->modes.push_back(bindlessInterfaceImage(mode));
    registry.interfaces.emplace(id, std::move(entry));
    return id;
}

void ResourceMaterializer::RegisterBindlessInterfaces(const ShaderInfo& info, IrShaderStage stage) {
    for (std::uint32_t resource = 0; resource < info.images.size(); ++resource) {
        if (BindlessImage(info, stage, resource)) static_cast<void>(RegisterBindlessInterface(info.images[resource], info.runtimeImageModes[resource]));
    }
}

std::shared_ptr<const BindlessInterface> ResourceMaterializer::FindBindlessInterface(std::uint64_t id) {
    auto& registry = bindlessInterfaces();
    std::lock_guard lock(registry.mutex);
    const auto found = registry.interfaces.find(id);
    return found != registry.interfaces.end() ? found->second : nullptr;
}

namespace {

namespace Bindless = BindlessImageAbi;

struct RegistrationRequest {
    std::uint32_t image;
    std::uint32_t sampler;
    Bindless::TableUse use;

    bool operator==(const RegistrationRequest&) const = default;
};

void registrationRequests(const ShaderInfo& info, IrShaderStage stage, const ResourceSnapshot& snapshot, std::pmr::vector<RegistrationRequest>& requests) {
    const auto& columns = snapshot.tables.tables;
    for (std::uint32_t resource = 0; resource < info.images.size(); ++resource) {
        if (!ResourceMaterializer::BindlessImage(info, stage, resource)) continue;
        const auto& image = info.images[resource];
        if (image.table >= columns.size() || columns[image.table].fault != 0u) continue;
        const auto id = ResourceMaterializer::BindlessInterfaceId(image, info.runtimeImageModes[resource]);
        for (const auto& pair : info.sampledPairs) {
            if (pair.image != resource) continue;
            const auto& sampler = info.samplers.at(pair.sampler);
            if (sampler.table == NoTable) {
                Bindless::TableUse use{id, Bindless::DirectSamplerClass, {}};
                std::copy_n(snapshot.samplers.at(pair.sampler).dwords.begin(), use.sampler.size(), use.sampler.begin());
                requests.push_back({image.table, NoTable, use});
            } else if (sampler.table < columns.size() && columns[sampler.table].fault == 0u) {
                requests.push_back({image.table, sampler.table, {id, Bindless::TableSamplerClass, {}}});
            }
        }
        if (!image.sampledOnly) requests.push_back({image.table, NoTable, {id, Bindless::NoSamplerClass, {}}});
    }
}

using RegistrationColumns = std::span<const ImageTableColumnSnapshot>;
using RegistrationRequests = std::span<const RegistrationRequest>;

std::vector<Bindless::TableRegistration> buildRegistrations(RegistrationRequests requests, RegistrationColumns columns, bool fast) {
    namespace Abi = ImageTableAbi;
    constexpr std::uint32_t DescriptorBytes = Bindless::Table::DescriptorWords * 4u;
    const auto readable = [&](const ImageTableColumnSnapshot& column, std::uint32_t key, std::uint32_t dwords) -> const DescriptorValue* {
        const auto code = column.codes[key];
        if ((code & Abi::PoisonFlag) != 0u || code >= column.words.size()) return nullptr;
        const auto& value = column.words[code];
        const auto mask = static_cast<std::uint8_t>((1u << dwords) - 1u);
        return (value.availableDwordMask & mask) == mask ? &value : nullptr;
    };
    const auto address = [fast](const ImageTableColumnSnapshot& column, std::uint32_t key, std::uint32_t dwords) -> std::optional<std::uint64_t> {
        if (column.indirect) return key < column.addresses.size() && column.addresses[key] != 0u ? std::optional<std::uint64_t>(column.addresses[key]) : std::nullopt;
        const std::uint32_t offset = column.addend + key * column.stride;
        if (column.pointer) {
            const auto found = Abi::ScalarAddressDword(column.base, offset, column.offset);
            return found.has_value() && (*found & 3u) == 0u ? found : std::nullopt;
        }
        const auto first = Abi::ScalarBufferDword(offset, column.offset, column.size);
        if (!first.has_value()) return std::nullopt;
        if (fast && column.offset <= std::numeric_limits<std::uint32_t>::max() - (dwords - 1u) * 4u) {
            const std::uint64_t end = static_cast<std::uint64_t>(*first) + dwords * 4u;
            if (end > column.size || end > (std::uint64_t{1} << 32u)) return std::nullopt;
            return column.base + *first;
        }
        for (std::uint32_t dword = 1u; dword < dwords; ++dword) {
            const auto next = Abi::ScalarBufferDword(offset, column.offset + dword * 4u, column.size);
            if (!next.has_value() || *next != *first + dword * 4u) return std::nullopt;
        }
        return column.base + *first;
    };
    std::map<std::uint32_t, std::set<Bindless::TableUse>> uses;
    for (const auto& request : requests) {
        auto& tableUses = uses[request.image];
        if (request.sampler == NoTable || columns[request.sampler].layoutOnly) {
            tableUses.insert(request.use);
            continue;
        }
        const auto& samplerColumn = columns[request.sampler];
        std::vector<bool> seen(fast ? samplerColumn.words.size() : 0u);
        for (std::uint32_t key = 0; key < samplerColumn.codes.size(); ++key) {
            const auto* words = readable(samplerColumn, key, Bindless::Table::SamplerWords);
            if (words == nullptr) continue;
            if (fast) {
                const auto code = samplerColumn.codes[key];
                if (seen[code]) continue;
                seen[code] = true;
            }
            auto use = request.use;
            std::copy_n(words->dwords.begin(), use.sampler.size(), use.sampler.begin());
            tableUses.insert(use);
        }
        if (!samplerColumn.pointerKeyed) tableUses.insert(request.use);
    }
    std::map<std::tuple<std::uint64_t, std::uint32_t, std::uint32_t, std::uint32_t>, Bindless::TableUses> runs;
    for (const auto& [table, tableUses] : uses) {
        if (tableUses.empty()) continue;
        const auto& column = columns[table];
        const auto dwords = column.dwords;
        if (dwords == 0u || dwords > Bindless::Table::DescriptorWords) continue;
        const bool linear = !column.indirect && column.stride >= dwords * 4u && column.stride % 4u == 0u;
        const auto stride = linear ? column.stride : DescriptorBytes;
        const Bindless::TableUses shared(std::vector<Bindless::TableUse>(tableUses.begin(), tableUses.end()));
        std::uint64_t first = 0;
        std::uint32_t count = 0;
        const auto addRun = [&](std::uint64_t runFirst, std::uint32_t runCount) {
            if (runCount == 0u) return;
            const auto [run, inserted] = runs.try_emplace({runFirst, runCount, stride, dwords}, shared);
            if (!inserted && run->second != shared) {
                std::vector<Bindless::TableUse> combined;
                std::ranges::set_union(run->second.Values(), shared.Values(), std::back_inserter(combined));
                run->second = Bindless::TableUses(std::move(combined));
            }
        };
        if (column.lazyLinear && linear && column.keys != 0u) {
            addRun(column.base + column.addend + column.offset, column.keys);
            continue;
        }
        const auto flush = [&] {
            addRun(first, count);
            count = 0;
        };
        for (std::uint32_t key = 0; key < column.codes.size(); ++key) {
            const auto at = readable(column, key, dwords) != nullptr ? address(column, key, dwords) : std::nullopt;
            if (!at.has_value()) {
                flush();
                continue;
            }
            if (count != 0u && *at == first + static_cast<std::uint64_t>(count) * stride) {
                ++count;
                continue;
            }
            flush();
            first = *at;
            count = 1;
        }
        flush();
    }
    std::vector<Bindless::TableRegistration> out;
    out.reserve(runs.size());
    for (const auto& [run, runUses] : runs) out.push_back({std::get<0>(run), std::get<1>(run), std::get<2>(run), runUses, std::get<3>(run)});
    return out;
}

struct RegistrationColumn {
    std::uint32_t index;
    std::uint64_t base;
    std::uint64_t size;
    std::uint32_t addend;
    std::uint32_t stride;
    std::uint32_t offset;
    std::uint32_t dwords;
    std::uint32_t keys;
    bool indirect;
    bool pointer;
    bool pointerKeyed;
    bool layoutOnly;
    bool lazyLinear;
    std::weak_ptr<const void> codes;
    std::weak_ptr<const void> words;
    std::vector<std::uint64_t> addresses;

    RegistrationColumn(std::uint32_t index, const ImageTableColumnSnapshot& column)
        : index(index), base(column.base), size(column.size), addend(column.addend), stride(column.stride), offset(column.offset),
          dwords(column.dwords), keys(column.keys), indirect(column.indirect), pointer(column.pointer), pointerKeyed(column.pointerKeyed),
          layoutOnly(column.layoutOnly), lazyLinear(column.lazyLinear), codes(column.codes.Identity()), words(column.words.Identity()) {
        if (indirect) addresses = column.addresses;
    }

    bool Matches(const ImageTableColumnSnapshot& column) const {
        return column.codes.Shares(codes) && column.words.Shares(words) && base == column.base && size == column.size &&
               addend == column.addend && stride == column.stride && offset == column.offset && dwords == column.dwords && keys == column.keys &&
               indirect == column.indirect && pointer == column.pointer && pointerKeyed == column.pointerKeyed &&
               layoutOnly == column.layoutOnly && lazyLinear == column.lazyLinear && (!indirect || addresses == column.addresses);
    }
};

std::uint64_t registrationKey(IrShaderStage stage, RegistrationRequests requests, RegistrationColumns columns) {
    std::uint64_t hash = 0xcbf29ce484222325ull;
    const auto mix = [&](std::uint64_t value) { hash = (hash ^ value) * 0x100000001b3ull; };
    mix(static_cast<std::uint32_t>(stage));
    for (const auto& request : requests) {
        mix(request.use.interfaceId);
        mix(request.use.samplerClass);
        for (const auto word : request.use.sampler) mix(word);
        for (const auto index : {request.image, request.sampler}) {
            if (index == NoTable) continue;
            const auto& column = columns[index];
            mix(index);
            mix(column.base);
            mix(reinterpret_cast<std::uintptr_t>(column.codes.data()));
            mix(reinterpret_cast<std::uintptr_t>(column.words.data()));
        }
    }
    return hash;
}

struct RegistrationMemoEntry {
    IrShaderStage stage;
    std::vector<RegistrationRequest> requests;
    std::vector<RegistrationColumn> held;
    Bindless::TableRegistrations result;
    std::size_t words;
    std::atomic<std::uint64_t> used{0};

    RegistrationMemoEntry(IrShaderStage stage, RegistrationRequests inputs, RegistrationColumns columns, const Bindless::TableRegistrations& result)
        : stage(stage), requests(inputs.begin(), inputs.end()), result(result), words(heldWords(requests) + heldWords<std::byte>(result.StorageBytes())) {
        std::vector<bool> added(columns.size());
        for (const auto& request : requests) {
            for (const auto index : {request.image, request.sampler}) {
                if (index == NoTable || added[index]) continue;
                added[index] = true;
                held.emplace_back(index, columns[index]);
                words += heldWords(held.back().addresses);
            }
        }
        words += heldWords(held);
    }

    bool Matches(IrShaderStage shaderStage, RegistrationRequests inputs, RegistrationColumns columns) const {
        if (stage != shaderStage || !std::ranges::equal(requests, inputs)) return false;
        return std::ranges::all_of(held, [&](const auto& key) { return key.Matches(columns[key.index]); });
    }
};

struct RegistrationMemo {
    std::shared_mutex mutex;
    std::unordered_multimap<std::uint64_t, std::unique_ptr<RegistrationMemoEntry>> entries;
    std::atomic<std::uint64_t> clock{1};
    std::size_t words = 0;

    void Touch(RegistrationMemoEntry& entry) {
        auto used = entry.used.load(std::memory_order_relaxed);
        const auto stamp = clock.fetch_add(1, std::memory_order_relaxed);
        while (used < stamp && !entry.used.compare_exchange_weak(used, stamp, std::memory_order_relaxed)) {}
    }

    void Insert(std::uint64_t key, std::unique_ptr<RegistrationMemoEntry> added) {
        Touch(*added);
        const auto it = entries.emplace(key, std::move(added));
        words += it->second->words;
        while (entries.size() > ResolutionMemoEntries || words > ResolutionMemoWords) {
            const auto oldest = std::ranges::min_element(entries, {}, [](const auto& item) { return item.second->used.load(std::memory_order_relaxed); });
            words -= oldest->second->words;
            entries.erase(oldest);
        }
    }
};

}

BindlessImageAbi::TableRegistrations ResourceMaterializer::BindlessTables(const ShaderInfo& info, IrShaderStage stage, const ResourceSnapshot& snapshot) {
    alignas(RegistrationRequest) std::array<std::byte, 16u * sizeof(RegistrationRequest)> local;
    std::pmr::monotonic_buffer_resource memory(local.data(), local.size());
    std::pmr::vector<RegistrationRequest> requests(&memory);
    requests.reserve(std::min<std::size_t>(16u, info.images.size() + info.sampledPairs.size()));
    registrationRequests(info, stage, snapshot, requests);
    if (requests.empty()) return {};
    const auto& columns = snapshot.tables.tables;
    if (!TableResolutionReuse()) return Bindless::TableRegistrations(buildRegistrations(requests, columns, false));
    static RegistrationMemo memo;
    const auto key = registrationKey(stage, requests, columns);
    const auto find = [&]() -> std::optional<Bindless::TableRegistrations> {
        const auto [first, last] = std::as_const(memo.entries).equal_range(key);
        for (auto it = first; it != last; ++it) {
            auto& entry = *it->second;
            if (!entry.Matches(stage, requests, columns)) continue;
            memo.Touch(entry);
            return entry.result;
        }
        return {};
    };
    std::optional<Bindless::TableRegistrations> shared;
    {
        std::shared_lock lock(memo.mutex);
        shared = find();
    }
    if (!shared) {
        Bindless::TableRegistrations result(buildRegistrations(requests, columns, true));
        if (VerifyTableResolutionReuse() && result.Values() != buildRegistrations(requests, columns, false)) throw std::runtime_error("bindless registrations differ from rebuilding the table runs");
        auto added = std::make_unique<RegistrationMemoEntry>(stage, requests, columns, result);
        if (added->words > ResolutionMemoWords) return result;
        std::unique_lock lock(memo.mutex);
        shared = find();
        if (!shared) {
            memo.Insert(key, std::move(added));
            return result;
        }
    }
    if (VerifyTableResolutionReuse() && shared->Values() != buildRegistrations(requests, columns, false)) throw std::runtime_error("shared bindless registrations differ from rebuilding the table runs");
    return *shared;
}

namespace {

std::vector<ImageResource> runtimeImageModes(const ImageResource& image, bool gcn) {
    if (image.targetMerge) return {image};
    const bool table = image.table != NoTable;
    if (table && image.tableOperation == TableOperation::Unsupported) return {};
    std::vector<ImageResource> modes;
    const bool storage = image.resourceClass == ImageResourceClass::Storage;
    const auto append = [&](IrTextureNumericClass numeric, IrBufferFormat conversion, IrBufferFormat packed, bool depth, bool unorm16) {
        auto mode = image;
        mode.numericClass = numeric;
        mode.conversionFormat = conversion;
        mode.packedFormat = packed;
        mode.depthBits = depth;
        mode.depthUnorm16 = unorm16;
        mode.cube = false;
        mode.mipCount = mode.mipMode == ImageMipMode::DynamicStorage ? RuntimeAbi::StorageMipSlots : 1u;
        mode.shaderSwizzle = ShaderImageIdentitySwizzle;
        if (conversion == IrBufferFormat::Format11_11_10UNorm || conversion == IrBufferFormat::Format10_11_11UNorm || conversion == IrBufferFormat::Format11_11_10Float || conversion == IrBufferFormat::Format10_11_11Float) mode.shaderSwizzle = 0x2acu;
        if (IsConvertedSignedTextureFormat(conversion) && conversion != IrBufferFormat::Format2_10_10_10SNorm && conversion != IrBufferFormat::Format2_10_10_10SInt) mode.shaderSwizzle = 0x2acu;
        modes.push_back(mode);
        if (gcn) {
            if (depth || conversion == FmaskExpansion || packed != IrBufferFormat::Invalid || image.byElements != 0u) return;
            const bool declaredArray = image.dimension == RdnaImageDimension::Dim2DArray;
            const auto offer = [&](RdnaImageDimension dimension) {
                auto other = mode;
                other.dimension = dimension;
                modes.push_back(other);
            };
            if (!image.gathered && !image.depthCompare) {
                offer(RdnaImageDimension::Dim1D);
                offer(declaredArray ? RdnaImageDimension::Dim1DArray : RdnaImageDimension::Dim3D);
            }
            if (declaredArray) offer(RdnaImageDimension::Dim2D);
            if (!declaredArray && !table && image.read && image.fmaskCompatible && image.cubeFaceCompatible && NarrowImageAtomicBits(mode) == 0u) offer(RdnaImageDimension::Dim2DMsaa);
            auto cube = mode;
            cube.dimension = RdnaImageDimension::Dim2DArray;
            cube.cube = true;
            modes.push_back(cube);
            return;
        }
        if (nativeLineCompareRemap(image) && numeric == IrTextureNumericClass::Float && conversion == IrBufferFormat::Invalid && packed == IrBufferFormat::Invalid && !depth) {
            auto line = mode;
            line.remappedDepth1D = true;
            modes.push_back(line);
        }
        const bool volumeLoad = (image.dimension == RdnaImageDimension::Dim2D || image.dimension == RdnaImageDimension::Dim2DArray) && image.fmaskCompatible && conversion != FmaskExpansion;
        const bool volumeStore = image.dimension == RdnaImageDimension::Dim2DArray && storage && image.written && !image.read && !image.atomic && image.mipMode != ImageMipMode::DynamicStorage;
        const bool volumePlaneBias = image.dimension == RdnaImageDimension::Dim2D && image.singleMipPlaneBiasCompatible && !storage && image.table == NoTable && conversion == IrBufferFormat::Invalid;
        const bool volumeArraySample = image.dimension == RdnaImageDimension::Dim2DArray && image.volumeArraySampleCompatible && !image.adjustedSample && !storage && image.table == NoTable && conversion == IrBufferFormat::Invalid;
        if ((volumeLoad || volumeStore || volumePlaneBias || volumeArraySample) && !depth && packed == IrBufferFormat::Invalid && image.byElements == 0u) {
            auto volume = mode;
            volume.dimension = RdnaImageDimension::Dim3D;
            modes.push_back(volume);
        }
        const bool arrayStore = image.dimension == RdnaImageDimension::Dim3D && storage && image.written && !image.read && !image.atomic && image.mipMode != ImageMipMode::DynamicStorage;
        if (arrayStore && !depth && packed == IrBufferFormat::Invalid && image.byElements == 0u) {
            auto array = mode;
            array.dimension = RdnaImageDimension::Dim2DArray;
            modes.push_back(array);
            auto plane = mode;
            plane.dimension = RdnaImageDimension::Dim2D;
            modes.push_back(plane);
        }
        if (image.dimension == RdnaImageDimension::Dim2DMsaa && image.fmaskCompatible && image.cubeFaceCompatible && !table && !storage && !depth && conversion == IrBufferFormat::Invalid && packed == IrBufferFormat::Invalid && image.byElements == 0u) {
            auto plane = mode;
            plane.dimension = RdnaImageDimension::Dim2D;
            modes.push_back(plane);
        }
        if (image.dimension == RdnaImageDimension::Dim3D && image.flatVolumeCompatible && !storage && !depth && conversion == IrBufferFormat::Invalid && packed == IrBufferFormat::Invalid) {
            for (const auto dimension : {RdnaImageDimension::Dim2D, RdnaImageDimension::Dim2DArray}) {
                auto plane = mode;
                plane.dimension = dimension;
                modes.push_back(plane);
            }
        }
        if (image.dimension == RdnaImageDimension::Dim3D && image.flatVolumeLineCompatible && !storage && !depth && conversion == IrBufferFormat::Invalid && packed == IrBufferFormat::Invalid) {
            auto line = mode;
            line.dimension = RdnaImageDimension::Dim1D;
            modes.push_back(line);
        }
        if ((image.dimension == RdnaImageDimension::Dim2D || image.dimension == RdnaImageDimension::Dim2DArray || (image.dimension == RdnaImageDimension::Dim3D && !image.atomic)) && storage && ((image.written && !image.read) || image.atomic) && image.mipMode != ImageMipMode::DynamicStorage && !depth && packed == IrBufferFormat::Invalid && image.byElements == 0u) {
            auto line = mode;
            line.dimension = RdnaImageDimension::Dim1D;
            modes.push_back(line);
        }
        const bool cubeFaceStorage = image.written && !image.read && !image.atomic && image.mipMode != ImageMipMode::DynamicStorage;
        if (image.dimension == RdnaImageDimension::Dim2D && image.cubeFaceCompatible && !image.adjustedSample && (!storage || cubeFaceStorage) && !depth && (conversion == IrBufferFormat::Invalid || (storage && cubeFaceStorage)) && packed == IrBufferFormat::Invalid) {
            auto face = mode;
            face.dimension = RdnaImageDimension::Dim2DArray;
            face.cube = true;
            modes.push_back(face);
        }
        if (image.dimension == RdnaImageDimension::Dim2D && image.dimensionQueryOnly && !image.sampledOnly && image.shortCubeCompatible && !table && !storage) {
            auto face = mode;
            face.dimension = RdnaImageDimension::Dim2DArray;
            face.cube = true;
            modes.push_back(face);
        }
        if ((image.dimension == RdnaImageDimension::Dim2D || image.dimension == RdnaImageDimension::Dim2DArray) && image.flatLineCompatible && !image.depthCompare && !storage && !depth && conversion == IrBufferFormat::Invalid && packed == IrBufferFormat::Invalid) {
            auto line = mode;
            line.dimension = RdnaImageDimension::Dim1D;
            modes.push_back(line);
        }
        const bool planeAdded = image.dimension == RdnaImageDimension::Dim1D && !storage && !depth && conversion == IrBufferFormat::Invalid && packed == IrBufferFormat::Invalid;
        if (planeAdded) {
            auto plane = mode;
            plane.dimension = RdnaImageDimension::Dim2D;
            modes.push_back(plane);
        }
        if (image.dimension == RdnaImageDimension::Dim1D && image.dimensionQueryOnly && !storage) {
            for (const auto dimension : {RdnaImageDimension::Dim2D, RdnaImageDimension::Dim2DArray, RdnaImageDimension::Dim3D}) {
                if (dimension == RdnaImageDimension::Dim2D && planeAdded) continue;
                auto view = mode;
                view.dimension = dimension;
                modes.push_back(view);
            }
            auto cube = mode;
            cube.dimension = RdnaImageDimension::Dim2DArray;
            cube.cube = true;
            modes.push_back(cube);
        }
        if (image.dimensionQueryOnly && !storage && !depth && conversion == IrBufferFormat::Invalid && packed == IrBufferFormat::Invalid && (image.dimension == RdnaImageDimension::Dim1D || image.dimension == RdnaImageDimension::Dim2D)) {
            auto view = mode;
            view.dimension = RdnaImageDimension::Dim2DMsaa;
            modes.push_back(view);
        }
        if (layerRowsCandidate(image) && image.maxArrayLayers != 0u && !depth && conversion == IrBufferFormat::Invalid && packed == IrBufferFormat::Invalid) {
            auto rows = mode;
            rows.dimension = RdnaImageDimension::Dim2D;
            rows.layerRows = true;
            modes.push_back(rows);
        }
        if (image.dimension == RdnaImageDimension::Dim1DArray || image.dimension == RdnaImageDimension::Dim2DArray || image.dimension == RdnaImageDimension::Dim2DMsaaArray) {
            auto plain = mode;
            plain.dimension = image.dimension == RdnaImageDimension::Dim1DArray ? RdnaImageDimension::Dim1D : image.dimension == RdnaImageDimension::Dim2DArray ? RdnaImageDimension::Dim2D : RdnaImageDimension::Dim2DMsaa;
            modes.push_back(plain);
        }
        if (image.dimension == RdnaImageDimension::Dim2DArray && !image.remappedDepth1D) {
            mode.cube = true;
            modes.push_back(mode);
        }
    };
    if (image.atomic) {
        append(IrTextureNumericClass::Uint, IrBufferFormat::Invalid, IrBufferFormat::Invalid, false, false);
    } else if (image.packed) {
        for (std::uint32_t value = 1u; value <= 77u; ++value) {
            const auto format = static_cast<IrBufferFormat>(value);
            const auto info = GetFormatInfo(format);
            if (info.packedBitfield || info.componentCount == 0u || (storage && info.byteSize == 12u)) continue;
            if (image.byElements != 0u && info.byteSize * 8u * image.byElements > 32u && (!image.packed || storage)) continue;
            const bool rawPacked = format == IrBufferFormat::Format8UNorm || format == IrBufferFormat::Format8SNorm || format == IrBufferFormat::Format16UNorm || format == IrBufferFormat::Format16SNorm || format == IrBufferFormat::Format16Float || format == IrBufferFormat::Format8_8UNorm || format == IrBufferFormat::Format8_8SNorm || format == IrBufferFormat::Format16_16UNorm || format == IrBufferFormat::Format16_16SNorm || format == IrBufferFormat::Format16_16Float || format == IrBufferFormat::Format8_8_8_8UNorm || format == IrBufferFormat::Format8_8_8_8SNorm || format == IrBufferFormat::Format16_16_16_16UNorm || format == IrBufferFormat::Format16_16_16_16SNorm || format == IrBufferFormat::Format16_16_16_16Float;
            const bool rawSint = format == IrBufferFormat::Format32SInt || format == IrBufferFormat::Format32_32SInt || format == IrBufferFormat::Format32_32_32_32SInt || format == IrBufferFormat::Format16SInt || format == IrBufferFormat::Format8_8SInt || format == IrBufferFormat::Format16_16SInt || format == IrBufferFormat::Format8SInt || format == IrBufferFormat::Format8_8_8_8SInt || format == IrBufferFormat::Format16_16_16_16SInt;
            const auto numeric = storage && (rawSint || rawPacked) ? IrTextureNumericClass::Uint : SampledTextureNumericClass(format);
            bool supported = numeric != IrTextureNumericClass::Unsupported && (!storage || numeric != IrTextureNumericClass::Sint);
            for (std::uint32_t component = 0u; component < info.componentCount; ++component) {
                const auto bits = info.componentBits[component];
                const bool exactRead = info.type == SpirvFormatComponentType::Uint || info.type == SpirvFormatComponentType::Sint || (info.type == SpirvFormatComponentType::Unorm && bits <= 16u) || (info.type == SpirvFormatComponentType::Float && bits == 32u);
                const bool exactWrite = info.type == SpirvFormatComponentType::Uint || rawPacked || (info.type == SpirvFormatComponentType::Sint && rawSint) || (bits == 32u && info.type == SpirvFormatComponentType::Float);
                supported &= storage ? exactWrite : exactRead;
            }
            if (supported) append(numeric, IrBufferFormat::Invalid, format, false, false);
        }
    } else if (table && image.byElements != 0u) {
        append(IrTextureNumericClass::Float, IrBufferFormat::Invalid, IrBufferFormat::Invalid, false, false);
        append(IrTextureNumericClass::Uint, IrBufferFormat::Invalid, IrBufferFormat::Invalid, false, false);
        if (!storage) append(IrTextureNumericClass::Sint, IrBufferFormat::Invalid, IrBufferFormat::Invalid, false, false);
    } else {
        if ((image.emulatedCompare & EmulatedCompare::NativeOffsetUnsupported) == 0u && !volumeCompare(image)) append(IrTextureNumericClass::Float, IrBufferFormat::Invalid, IrBufferFormat::Invalid, false, false);
        if (!image.depthCompare) {
            append(IrTextureNumericClass::Uint, IrBufferFormat::Invalid, IrBufferFormat::Invalid, false, false);
            if (!storage) append(IrTextureNumericClass::Sint, IrBufferFormat::Invalid, IrBufferFormat::Invalid, false, false);
            append(IrTextureNumericClass::Uint, IrBufferFormat::Format11_11_10UInt, IrBufferFormat::Invalid, false, false);
            append(IrTextureNumericClass::Uint, IrBufferFormat::Format10_11_11UInt, IrBufferFormat::Invalid, false, false);
            append(IrTextureNumericClass::Uint, IrBufferFormat::Format2_10_10_10UInt, IrBufferFormat::Invalid, false, false);
            if (image.convertedSamples && (image.srgbDecodeCompatible ? scaledLoadCompatible(image) : convertedSampleCompatible(image))) {
                for (const auto format : {IrBufferFormat::Format11_11_10UScaled, IrBufferFormat::Format11_11_10SScaled, IrBufferFormat::Format10_11_11UScaled, IrBufferFormat::Format10_11_11SScaled, IrBufferFormat::Format2_10_10_10UScaled, IrBufferFormat::Format2_10_10_10SScaled}) append(IrTextureNumericClass::Uint, format, IrBufferFormat::Invalid, false, false);
            }
            if (image.srgbDecodeCompatible || (image.convertedSamples && convertedSampleCompatible(image))) {
                for (const auto format : {IrBufferFormat::Format11_11_10UNorm, IrBufferFormat::Format10_11_11UNorm, IrBufferFormat::Format2_10_10_10UNorm}) append(IrTextureNumericClass::Uint, format, IrBufferFormat::Invalid, false, false);
            }
            if (image.srgbDecodeCompatible) {
                append(IrTextureNumericClass::Uint, IrBufferFormat::Format11_11_10Float, IrBufferFormat::Invalid, false, false);
                append(IrTextureNumericClass::Uint, IrBufferFormat::Format10_11_11Float, IrBufferFormat::Invalid, false, false);
                if (!image.written) append(IrTextureNumericClass::Uint, IrBufferFormat::Format6E4Float, IrBufferFormat::Invalid, false, false);
                if (!table && image.byElements == 0u) {
                    for (const auto format : {IrBufferFormat::Format11_11_10SNorm, IrBufferFormat::Format11_11_10SInt, IrBufferFormat::Format10_11_11SNorm, IrBufferFormat::Format10_11_11SInt, IrBufferFormat::Format2_10_10_10SNorm, IrBufferFormat::Format2_10_10_10SInt}) {
                        append(IrTextureNumericClass::Uint, format, IrBufferFormat::Invalid, false, false);
                    }
                }
            }
            if (!image.srgbDecodeCompatible && image.convertedSamples && convertedSampleCompatible(image)) append(IrTextureNumericClass::Uint, IrBufferFormat::Format6E4Float, IrBufferFormat::Invalid, false, false);
            if (storage) {
                for (const auto format : {IrBufferFormat::Format5_6_5UNorm, IrBufferFormat::Format5_5_5_1UNorm, IrBufferFormat::Format1_5_5_5UNorm, IrBufferFormat::Format4_4_4_4UNorm}) {
                    append(IrTextureNumericClass::Uint, format, IrBufferFormat::Invalid, false, false);
                }
            }
            if (!storage) {
                if (image.depthBitsCompatible) {
                    append(IrTextureNumericClass::Float, IrBufferFormat::Invalid, IrBufferFormat::Invalid, true, false);
                    append(IrTextureNumericClass::Float, IrBufferFormat::Invalid, IrBufferFormat::Invalid, true, true);
                }
                if (image.fmaskCompatible && !table) append(IrTextureNumericClass::Uint, FmaskExpansion, IrBufferFormat::Invalid, false, false);
            }
        }
    }
    if (storage && !image.packed && !image.atomic64 && ((image.written && !image.read) || image.atomic)) {
        constexpr std::array formats{IrBufferFormat::Format32SInt, IrBufferFormat::Format32_32SInt, IrBufferFormat::Format32_32_32_32SInt, IrBufferFormat::Format8SInt, IrBufferFormat::Format16SInt, IrBufferFormat::Format8_8SInt, IrBufferFormat::Format16_16SInt, IrBufferFormat::Format8_8_8_8SInt, IrBufferFormat::Format16_16_16_16SInt};
        for (const auto format : formats) {
            if (image.atomic && format != IrBufferFormat::Format32SInt) continue;
            append(IrTextureNumericClass::Uint, format, IrBufferFormat::Invalid, false, false);
        }
    }
    if (storage && image.narrowAtomicCompatible && image.atomic && !image.atomic64 && !table && !image.packed) {
        for (const auto format : {IrBufferFormat::Format8UInt, IrBufferFormat::Format8SInt, IrBufferFormat::Format16UInt, IrBufferFormat::Format16SInt}) {
            append(IrTextureNumericClass::Uint, format, IrBufferFormat::Invalid, false, false);
        }
    }
    if (storage && !image.packed && image.written && !image.read && !image.atomic) {
        constexpr std::array formats{IrBufferFormat::Format16Float, IrBufferFormat::Format16_16Float, IrBufferFormat::Format16_16_16_16Float};
        for (const auto format : formats) append(IrTextureNumericClass::Uint, format, IrBufferFormat::Invalid, false, false);
    }
    if (image.depthCompare && !table && (image.emulatedCompare & EmulatedCompare::Unsupported) == 0u && (image.dimension == RdnaImageDimension::Dim2D || image.dimension == RdnaImageDimension::Dim2DArray || (volumeCompare(image) && !image.gathered))) {
        auto mode = image;
        mode.numericClass = IrTextureNumericClass::Float;
        mode.depthCompare = false;
        mode.cube = false;
        mode.emulatedCompare |= EmulatedCompare::Enabled;
        mode.conversionFormat = IrBufferFormat::Invalid;
        mode.packedFormat = IrBufferFormat::Invalid;
        mode.shaderSwizzle = ShaderImageIdentitySwizzle;
        modes.push_back(mode);
        if (image.dimension == RdnaImageDimension::Dim2DArray && !image.remappedDepth1D) {
            auto plain = mode;
            plain.dimension = RdnaImageDimension::Dim2D;
            modes.push_back(plain);
            mode.cube = true;
            modes.push_back(mode);
        }
    }
    if (volumeLineCompareRemap(image)) {
        auto line = image;
        line.numericClass = IrTextureNumericClass::Float;
        line.dimension = RdnaImageDimension::Dim2D;
        line.remappedDepth1D = true;
        line.shaderSwizzle = ShaderImageIdentitySwizzle;
        modes.push_back(line);
    }
    if (image.srgbDecodeFormats != 0u && image.srgbDecodeCompatible && !image.depthCompare && !storage && !image.packed) {
        const auto count = modes.size();
        for (std::size_t index = 0; index < count; ++index) {
            const auto& base = modes[index];
            if (base.numericClass != IrTextureNumericClass::Float || base.conversionFormat != IrBufferFormat::Invalid || base.packedFormat != IrBufferFormat::Invalid || base.depthBits) continue;
            auto mode = base;
            mode.srgbDecode = true;
            modes.push_back(mode);
        }
    }
    if (image.constantSwizzleCompatible && !storage && !image.depthCompare && !image.packed && !table) {
        for (const auto numeric : {IrTextureNumericClass::Float, IrTextureNumericClass::Uint, IrTextureNumericClass::Sint}) {
            auto mode = image;
            mode.numericClass = numeric;
            mode.conversionFormat = IrBufferFormat::Invalid;
            mode.packedFormat = IrBufferFormat::Invalid;
            mode.depthBits = false;
            mode.depthUnorm16 = false;
            mode.cube = false;
            mode.mipCount = 1u;
            mode.shaderSwizzle = ShaderImageIdentitySwizzle;
            mode.constantSwizzle = true;
            modes.push_back(mode);
        }
    }
    if ((image.byElements == 2u || image.byElements == 4u) && !image.packed) {
        std::vector<ImageResource> split;
        for (const auto& mode : modes) {
            for (const auto bytes : {0u, 1u, 2u}) {
                if (bytes * image.byElements > 4u || (table && bytes == 0u)) continue;
                auto variant = mode;
                variant.byTexelBytes = bytes;
                split.push_back(variant);
            }
        }
        modes = std::move(split);
    }
    if (!gcn && image.dimension != RdnaImageDimension::Dim2DMsaaArray) {
        auto query = image;
        query.dimension = RdnaImageDimension::Dim2DMsaaArray;
        query.numericClass = IrTextureNumericClass::Float;
        query.mipCount = 1u;
        query.shaderSwizzle = ShaderImageIdentitySwizzle;
        if (ResourceMaterializer::DescriptorOnlyQuery(query)) modes.push_back(query);
    }
    if (modes.empty() && !table) throw std::runtime_error("image instruction has no supported runtime modes");
    const auto unnormalized = [](const ImageResource& mode) { return ResourceMaterializer::UnnormalizedSampleMismatch(mode) == nullptr; };
    const auto takesOffsets = [&](const ImageResource& mode) { return mode.cube || (!image.cubeTexelOffsetsOnly && unnormalized(mode)); };
    if (image.foldTexelOffsetsOnly && std::ranges::any_of(modes, takesOffsets)) {
        std::erase_if(modes, [&](const ImageResource& mode) { return !takesOffsets(mode); });
    } else if (image.foldTexelOffsetsOnly && std::ranges::any_of(modes, unnormalized)) {
        std::erase_if(modes, [&](const ImageResource& mode) { return !unnormalized(mode); });
    }
    return modes;
}

}

std::vector<ImageResource> ResourceMaterializer::RuntimeImageModes(const ImageResource& image) {
    return runtimeImageModes(image, GcnGuestShaders());
}

std::string ResourceMaterializer::RuntimeImageModeName(const ImageResource& mode) {
    const auto numeric = [](IrTextureNumericClass value) -> const char* {
        switch (value) {
            case IrTextureNumericClass::Unsupported: return "unsupported";
            case IrTextureNumericClass::Float: return "float";
            case IrTextureNumericClass::Uint: return "uint";
            case IrTextureNumericClass::Sint: return "sint";
        }
        throw std::invalid_argument("unsupported image numeric class for string conversion");
    };
    std::string name = std::string(numeric(mode.numericClass)) + " " + RdnaImageDimensionToString(mode.dimension);
    if (mode.conversionFormat != IrBufferFormat::Invalid) name += " conversion=" + std::to_string(static_cast<std::uint32_t>(mode.conversionFormat));
    if (mode.packedFormat != IrBufferFormat::Invalid) name += " packed=" + std::to_string(static_cast<std::uint32_t>(mode.packedFormat));
    if (mode.cube) name += " cube";
    if (mode.depthBits) name += " depth-bits";
    if (mode.depthUnorm16) name += " d16";
    if (mode.srgbDecode) name += " srgb";
    if (mode.layerRows) name += " layer-rows";
    if ((mode.emulatedCompare & EmulatedCompare::Enabled) != 0u) name += " emulated-compare";
    if (mode.constantSwizzle) name += " constant-swizzle";
    if (mode.byTexelBytes != 0u) name += " texel-bytes=" + std::to_string(mode.byTexelBytes);
    return name;
}

bool ResourceMaterializer::NullImageDescriptor(const ImageResource& image, const DescriptorValue& descriptor) {
    return nullImageDescriptor(image, descriptor);
}

bool ResourceMaterializer::IgnoresImageAtomics(const ImageResource& image, const DescriptorValue& descriptor) {
    if (!image.atomic || image.table != NoTable || GcnGuestShaders() || static_cast<std::uint32_t>(rawImageType(descriptor)) > 1u) return false;
    const auto& words = descriptor.dwords;
    return (words[0] | words[1] | (words[2] & 0x7fffffffu) | words[3]) != 0u;
}

const char* ResourceMaterializer::UnnormalizedSampleMismatch(const ImageResource& image) {
    if (image.table != NoTable) return "samples an image selected at run time";
    if (image.constantSwizzle) return nullptr;
    if (image.layerRows) return "samples a 1D array laid out as rows of a 2D image";
    if ((image.dimension != RdnaImageDimension::Dim1D && image.dimension != RdnaImageDimension::Dim2D) || image.cube) return "samples a 1D-array, 2D-array, 3D, cube or multisampled image";
    if (image.depthCompare) return "is used with depth comparison";
    if (image.conversionFormat != IrBufferFormat::Invalid || image.packed) return "samples an image that needs a format conversion or packed access";
    return nullptr;
}

RuntimeImageModeMatch ResourceMaterializer::TryRuntimeImageMode(const ImageResource& image, const DescriptorValue& descriptor, std::span<const ImageResource> modes, bool asBound) {
    return tryRuntimeImageMode(image, descriptor, modes, GcnGuestShaders(), asBound, true);
}

namespace {

RuntimeImageModeMatch tryRuntimeImageMode(const ImageResource& image, const DescriptorValue& descriptor, std::span<const ImageResource> modes, bool gcn, bool asBound, bool describeFailure) {
    RuntimeImageModeMatch result;
    const auto reject = [&](PoisonReason reason, const auto& detail) {
        result.reason = reason;
        if (describeFailure) result.detail = detail;
        return result;
    };
    if (descriptor.dwordCount != 8u) throw std::runtime_error("runtime image descriptor must contain eight dwords");
    if (modes.empty()) throw std::runtime_error("prepared runtime image modes are missing");
    if (!asBound && nullImageDescriptor(image, descriptor)) {
        result.mode = 0u;
        return result;
    }
    const auto inspected = inspectImageDescriptor(descriptor, image, image.srgbDecodeFormats, gcn, asBound, describeFailure);
    const auto query = std::ranges::find_if(modes, ResourceMaterializer::DescriptorOnlyQuery);
    const bool answerable = query != modes.end() && queryableImageDescriptor(descriptor, image.r128);
    const auto answerFromDescriptor = [&] {
        result.mode = static_cast<std::uint32_t>(query - modes.begin());
        return result;
    };
    if (answerable && (inspected.reason.has_value() || rawImageType(descriptor) == ImageType::Color2DMsaaArray || minLodHidesLevel(descriptor))) return answerFromDescriptor();
    if (inspected.reason.has_value()) return reject(*inspected.reason, inspected.detail);
    const auto& decoded = inspected.decoded;
    const auto format = rawImageFormat(descriptor);
    const bool emulated = (volumeCompare(image) && rawImageType(descriptor) != ImageType::Color1D) || (image.depthCompare && format != IrBufferFormat::Format32Float && format != IrBufferFormat::Format16UNorm && !IsDepthBitsTexture(descriptor.dwords[1], descriptor.dwords[3]));
    if (!emulated && (image.emulatedCompare & EmulatedCompare::NativeOffsetUnsupported) != 0u) return reject(PoisonReason::UnsupportedOperation, "native comparison with a nonconstant texel offset requires VK_KHR_maintenance8 and shaderImageGatherExtended");
    if (image.packed && decoded.packedFormat != IrBufferFormat::Invalid) {
        const auto packedFormat = GetImageFormatInfo(decoded.packedFormat);
        if (packedFormat.packedBitfield) return reject(PoisonReason::InvalidFormat, "runtime packed image accesses a bitfield format");
        const bool storage = image.resourceClass == ImageResourceClass::Storage;
        if (storage && packedFormat.byteSize == 12u) return reject(PoisonReason::InvalidFormat, "runtime packed image uses a format the hardware does not write");
        for (std::uint32_t component = 0u; component < packedFormat.componentCount; ++component) {
            const auto bits = packedFormat.componentBits[component];
            const bool exact = storage ? packedFormat.type == SpirvFormatComponentType::Uint || decoded.numericClass == IrTextureNumericClass::Uint || (packedFormat.type == SpirvFormatComponentType::Sint && (bits == 32u || decoded.packedFormat == IrBufferFormat::Format16SInt || decoded.packedFormat == IrBufferFormat::Format8_8SInt || decoded.packedFormat == IrBufferFormat::Format16_16SInt)) || (bits == 32u && packedFormat.type == SpirvFormatComponentType::Float) : packedFormat.type == SpirvFormatComponentType::Uint || packedFormat.type == SpirvFormatComponentType::Sint || (packedFormat.type == SpirvFormatComponentType::Unorm && bits <= 16u) || (packedFormat.type == SpirvFormatComponentType::Float && bits == 32u);
            if (!exact) return reject(PoisonReason::InvalidFormat, storage ? "runtime packed image bits are not reproducible through the view" : "runtime packed image bits are not recoverable from the view");
        }
    }
    if (decoded.mipCount > (image.mipMode == ImageMipMode::DynamicStorage ? RuntimeAbi::StorageMipSlots : 1u)) return reject(PoisonReason::InvalidFormat, "runtime storage image mip capacity exceeded");
    if ((descriptorImageSwizzle(descriptor) & 06666u) == 0u && !decoded.fmask && !decoded.depthBits && decoded.conversionFormat == IrBufferFormat::Invalid && !decoded.srgbDecode) {
        for (std::uint32_t index = 0u; index < modes.size(); ++index) {
            if (modes[index].constantSwizzle && modes[index].numericClass == decoded.numericClass && !image.cubeTexelOffsetsOnly) {
                result.mode = index;
                return result;
            }
        }
    }
    if (image.singleMipPlaneBiasCompatible && image.dimension == RdnaImageDimension::Dim2D && decoded.dimension == RdnaImageDimension::Dim3D) {
        if ((descriptor.dwords[4] & 0x1fffu) != 0u || (descriptor.dwords[3] & 0xff000u) != 0u || (descriptor.dwords[5] & 0xf0u) != 0u) return reject(PoisonReason::Dimension, "2D biased sampling of a volume requires one slice and mip level zero only");
    }
    for (std::uint32_t index = 0u; index < modes.size(); ++index) {
        const auto& mode = modes[index];
        if (mode.constantSwizzle || (image.cubeTexelOffsetsOnly && !mode.cube)) continue;
        if (((mode.emulatedCompare & EmulatedCompare::Enabled) != 0u) != emulated) continue;
        if (mode.numericClass == decoded.numericClass && mode.dimension == decoded.dimension && mode.conversionFormat == decoded.conversionFormat && mode.packedFormat == decoded.packedFormat && mode.cube == decoded.cube && mode.depthBits == decoded.depthBits && mode.depthUnorm16 == decoded.depthUnorm16 && mode.remappedDepth1D == decoded.remappedDepth1D && mode.srgbDecode == decoded.srgbDecode && mode.layerRows == decoded.layerRows && mode.byTexelBytes == decoded.byTexelBytes) {
            result.mode = index;
            return result;
        }
    }
    if (answerable) return answerFromDescriptor();
    if (image.dimension == RdnaImageDimension::Dim1D && decoded.dimension != RdnaImageDimension::Dim1D) return reject(PoisonReason::Dimension, "image address has too few coordinate components");
    if (image.cubeTexelOffsetsOnly) return reject(PoisonReason::UnsupportedOperation, "image sample or gather with a texel offset that is not a constant takes only cube images, whose texel offsets RDNA2 ignores, without VK_KHR_maintenance8 and shaderImageGatherExtended");
    if (image.foldTexelOffsetsOnly) return reject(PoisonReason::UnsupportedOperation, "image sample with a texel offset that is not a constant takes only images an unnormalized S# can sample or cube images without VK_KHR_maintenance8 and shaderImageGatherExtended");
    const auto reason = emulated ? PoisonReason::ColorCompare
        : decoded.fmask ? PoisonReason::Fmask
        : decoded.depthBits ? PoisonReason::DepthBits16
        : decoded.srgbDecode ? PoisonReason::SrgbUnsupported
        : decoded.conversionFormat != IrBufferFormat::Invalid ? PoisonReason::Conversion
        : decoded.dimension == RdnaImageDimension::Dim2DMsaa || decoded.dimension == RdnaImageDimension::Dim2DMsaaArray ? PoisonReason::Multisampled
        : std::none_of(modes.begin(), modes.end(), [&](const ImageResource& mode) { return mode.dimension == decoded.dimension && mode.cube == decoded.cube; }) ? PoisonReason::Dimension
        : PoisonReason::NumericClass;
    if (!describeFailure) return reject(reason, "");
    const auto describe = [](IrTextureNumericClass numeric, RdnaImageDimension dimension, IrBufferFormat conversion, IrBufferFormat packed, bool cube, bool depthBits, bool depthUnorm16, bool remappedDepth1D, bool srgb) {
        return "{class " + std::to_string(static_cast<int>(numeric)) + ", dim " + std::to_string(static_cast<int>(dimension)) + ", conversion " + std::to_string(static_cast<int>(conversion)) + ", packed " + std::to_string(static_cast<int>(packed)) + ", cube " + std::to_string(cube) + ", depthBits " + std::to_string(depthBits) + ", unorm16 " + std::to_string(depthUnorm16) + ", remappedDepth1D " + std::to_string(remappedDepth1D) + ", srgb " + std::to_string(srgb) + "}";
    };
    std::string message = "image descriptor is incompatible with the static runtime image interface: descriptor format " + std::to_string(static_cast<int>(format)) + " decodes to " + describe(decoded.numericClass, decoded.dimension, decoded.conversionFormat, decoded.packedFormat, decoded.cube, decoded.depthBits, decoded.depthUnorm16, decoded.remappedDepth1D, decoded.srgbDecode) + (emulated ? " (emulated compare)" : "") + "; modes:";
    for (const auto& mode : modes) message += " " + describe(mode.numericClass, mode.dimension, mode.conversionFormat, mode.packedFormat, mode.cube, mode.depthBits, mode.depthUnorm16, mode.remappedDepth1D, mode.srgbDecode);
    char words[96];
    std::snprintf(words, sizeof(words), "; T# %08x %08x %08x %08x %08x %08x %08x %08x", descriptor.dwords[0], descriptor.dwords[1], descriptor.dwords[2], descriptor.dwords[3], descriptor.dwords[4], descriptor.dwords[5], descriptor.dwords[6], descriptor.dwords[7]);
    return reject(reason, message + words);
}

}

std::uint32_t ResourceMaterializer::RuntimeImageMode(const ImageResource& image, const DescriptorValue& descriptor, std::span<const ImageResource> modes) {
    const auto match = TryRuntimeImageMode(image, descriptor, modes);
    if (!match.mode.has_value()) throw std::runtime_error(match.detail);
    return *match.mode;
}

std::uint32_t ResourceMaterializer::StorageReadImage(const ShaderInfo& info, std::uint32_t sampled) {
    const auto& read = info.images.at(sampled);
    if (read.resourceClass != ImageResourceClass::Sampled || read.table != NoTable || read.depthCompare || read.packed || read.byElements != 0u) return NoTable;
    for (std::uint32_t index = 0u; index < info.images.size(); ++index) {
        const auto& image = info.images[index];
        if (image.resourceClass != ImageResourceClass::Storage || image.source != read.source || image.dimension != read.dimension || image.r128 != read.r128) continue;
        if (image.written && !image.targetMerge && image.table == NoTable && image.mipMode == ImageMipMode::None && !image.packed && image.byElements == 0u) return index;
    }
    return NoTable;
}

bool ResourceMaterializer::StorageReadCandidate(const ImageResource& storage, const ImageResource& sampled) {
    if (!plainReadFlags(storage) || !plainReadFlags(sampled) || storage.dimension != sampled.dimension) return false;
    if (storage.atomic64) return sampled.numericClass == IrTextureNumericClass::Uint && sampled.conversionFormat == IrBufferFormat::Invalid && storage.conversionFormat == IrBufferFormat::Invalid;
    if (storage.atomic) return sampled.conversionFormat == IrBufferFormat::Invalid && storage.numericClass == IrTextureNumericClass::Uint && NarrowImageAtomicBits(storage) == 0u;
    if (sampled.conversionFormat != IrBufferFormat::Invalid) return storage.conversionFormat == sampled.conversionFormat && storage.numericClass == IrTextureNumericClass::Uint && sampled.numericClass == IrTextureNumericClass::Uint && GetImageFormatInfo(sampled.conversionFormat).packedBitfield;
    if (storage.conversionFormat == IrBufferFormat::Invalid) return storage.numericClass == sampled.numericClass && (sampled.numericClass == IrTextureNumericClass::Uint || sampled.numericClass == IrTextureNumericClass::Float);
    if (storage.numericClass != IrTextureNumericClass::Uint) return false;
    if (sampled.numericClass == IrTextureNumericClass::Sint) return rawSintFormat(storage.conversionFormat);
    return sampled.numericClass == IrTextureNumericClass::Float && (rawFloat16Format(storage.conversionFormat) || packedFloatFormat(storage.conversionFormat));
}

std::uint32_t ResourceMaterializer::VolumeGatherState(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::uint32_t index) {
    const auto& image = info.images[index];
    const auto& descriptor = snapshot.images[index];
    if (image.table != NoTable) throw std::runtime_error("a 3D gather of an image table entry is not implemented");
    if (descriptor.dwordCount != 8u) throw std::runtime_error("a 3D gather of an image without an 8-dword descriptor is not implemented");
    if (nullImageDescriptor(image, descriptor)) return 0u;
    std::optional<std::uint32_t> samplerState;
    for (const auto& pair : info.sampledPairs) {
        if (pair.image != index || !pair.volumeGather) continue;
        if (pair.sampler >= info.samplers.size() || info.samplers[pair.sampler].table != NoTable) throw std::runtime_error("a 3D gather through a sampler table is not implemented");
        if (pair.sampler >= snapshot.samplers.size() || snapshot.samplers[pair.sampler].dwordCount != 4u) throw std::runtime_error("a 3D gather has no sampler descriptor");
        const auto& words = snapshot.samplers[pair.sampler].dwords;
        if (((words[0] >> 15u) & 0x1u) != 0u) throw std::runtime_error("a 3D gather with unnormalized coordinates is not implemented");
        if (const auto type = rawImageType(descriptor); type == ImageType::Color1D || type == ImageType::Color2D || type == ImageType::Color2DArray) {
            samplerState = 0u;
            continue;
        }
        const auto clampX = words[0] & 0x7u;
        const auto clampY = (words[0] >> 3u) & 0x7u;
        const auto clampZ = (words[0] >> 6u) & 0x7u;
        const auto border = (words[3] >> 30u) & 0x3u;
        const bool bordered = clampX >= 4u || clampY >= 4u || clampZ >= 6u;
        if (bordered && border == 3u) throw std::runtime_error("a 3D gather with a border color table is not implemented");
        if (bordered && (image.numericClass == IrTextureNumericClass::Uint || image.numericClass == IrTextureNumericClass::Sint)) throw std::runtime_error("a 3D gather of an integer texture with border addressing is not implemented");
        if (bordered && descriptorImageSwizzle(descriptor) != ShaderImageIdentitySwizzle) throw std::runtime_error("a 3D gather of a swizzled texture with border addressing is not implemented");
        const auto state = (clampX << VolumeGather::ClampXShift) | (clampY << VolumeGather::ClampYShift) | (clampZ << VolumeGather::ClampZShift) | ((bordered ? border : 0u) << VolumeGather::BorderShift);
        if (samplerState.has_value() && *samplerState != state) throw std::runtime_error("a 3D gather through samplers that disagree is not implemented");
        samplerState = state;
    }
    if (!samplerState.has_value()) throw std::runtime_error("a 3D gather has no paired sampler");
    return *samplerState;
}

std::uint32_t ResourceMaterializer::VolumeCompareState(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::uint32_t index) {
    const auto& image = info.images[index];
    const auto& descriptor = snapshot.images[index];
    if (image.table != NoTable) throw std::runtime_error("a 3D depth comparison of an image table entry is not implemented");
    if (descriptor.dwordCount != 8u) throw std::runtime_error("a 3D depth comparison of an image without an 8-dword descriptor is not implemented");
    if (nullImageDescriptor(image, descriptor) || rawImageType(descriptor) == ImageType::Color1D) return 0u;
    if ((image.emulatedCompare & EmulatedCompare::RequiresSingleLevel) != 0u && ((descriptor.dwords[3] >> 12u) & 0xfu) != ((descriptor.dwords[3] >> 16u) & 0xfu)) throw std::runtime_error("a 3D depth comparison at a LOD that is not 0 requires a single mip level");
    const auto format = rawImageFormat(descriptor);
    const bool unorm = format == IrBufferFormat::Format16UNorm;
    const bool compared = unorm || format == IrBufferFormat::Format32Float;
    if (!compared) static_cast<void>(colorCompareReference(format));
    bool redChannel = false;
    bool compareChannel = false;
    for (std::uint32_t channel = 0u; channel < 4u; ++channel) {
        const auto select = (descriptorImageSwizzle(descriptor) >> (channel * 3u)) & 0x7u;
        if (select == 2u || select == 3u) throw std::runtime_error("a 3D depth comparison is implemented only when every view channel is a constant or a color channel");
        redChannel = redChannel || select == 4u;
        compareChannel = compareChannel || select >= 4u;
    }
    if (compareChannel && !redChannel) throw std::runtime_error("a 3D depth comparison is implemented only when a view channel selects red");
    std::optional<std::uint32_t> samplerState;
    for (const auto& pair : info.sampledPairs) {
        if (pair.image != index) continue;
        if (pair.sampler >= info.samplers.size() || info.samplers[pair.sampler].table != NoTable) throw std::runtime_error("a 3D depth comparison through a sampler table is not implemented");
        if (pair.sampler >= snapshot.samplers.size() || snapshot.samplers[pair.sampler].dwordCount != 4u) throw std::runtime_error("a 3D depth comparison has no sampler descriptor");
        const auto& words = snapshot.samplers[pair.sampler].dwords;
        if (((words[0] >> 15u) & 0x1u) != 0u) throw std::runtime_error("a 3D depth comparison with unnormalized coordinates is not implemented");
        if (((words[0] >> 29u) & 0x3u) != 0u) throw std::runtime_error("a 3D depth comparison through a min or max reduction sampler is not implemented");
        const auto magFilter = (words[2] >> 20u) & 0x3u;
        const auto minFilter = (words[2] >> 22u) & 0x3u;
        const auto zFilter = (words[2] >> 24u) & 0x3u;
        if (magFilter != minFilter || magFilter > 1u || zFilter > 2u) throw std::runtime_error("a 3D depth comparison is implemented only with equal point or bilinear minification and magnification filters");
        const bool linearXy = magFilter == 1u;
        const bool linearZ = zFilter == 2u || (zFilter == 0u && linearXy);
        const auto address = [&](std::uint32_t shift, bool linear) {
            const auto clamp = (words[0] >> shift) & 0x7u;
            return !linear && (clamp & 6u) == 4u ? (clamp & 1u) | 2u : clamp;
        };
        const auto clampX = address(0u, linearXy);
        const auto clampY = address(3u, linearXy);
        const auto clampZ = address(6u, linearZ);
        const bool bordered = clampX >= 4u || clampY >= 4u || clampZ >= 4u;
        const auto border = (words[3] >> 30u) & 0x3u;
        if (bordered && border == 3u) throw std::runtime_error("a 3D depth comparison with a border color table is not implemented");
        const auto state = VolumeGather::Compared | (clampX << VolumeGather::ClampXShift) | (clampY << VolumeGather::ClampYShift) | (clampZ << VolumeGather::ClampZShift) | ((bordered ? border : 0u) << VolumeGather::BorderShift)
            | (((words[0] >> 12u) & 0x7u) << VolumeGather::FunctionShift) | (static_cast<std::uint32_t>(linearXy) << VolumeGather::LinearXyShift) | (static_cast<std::uint32_t>(linearZ) << VolumeGather::LinearZShift) | (static_cast<std::uint32_t>(unorm) << VolumeGather::UnormShift);
        if (samplerState.has_value() && *samplerState != state) throw std::runtime_error("a 3D depth comparison through samplers that disagree is not implemented");
        samplerState = state;
    }
    if (!samplerState.has_value()) throw std::runtime_error("a 3D depth comparison has no paired sampler");
    return compared ? *samplerState : VolumeGather::Compared;
}

std::uint32_t ResourceMaterializer::EmulatedCompareState(const ShaderInfo& info, const ResourceSnapshot& snapshot, std::uint32_t index) {
    return emulatedCompareState(info, snapshot, index);
}

bool ResourceMaterializer::DescriptorOnlyQuery(const ImageResource& image) {
    return !GcnGuestShaders() && image.dimension == RdnaImageDimension::Dim2DMsaaArray && image.dimensionQueryOnly && image.table == NoTable && image.resourceClass == ImageResourceClass::Sampled && !image.written && !image.atomic && !image.depthCompare;
}

std::uint32_t ResourceMaterializer::ShortCubeFaceLimit(const DescriptorValue& descriptor) {
    if (!descriptorIsShortCube(descriptor)) return 0u;
    return (descriptor.dwords[4] & 0x1fffu) - ((descriptor.dwords[4] >> 16u) & 0x1fffu) + 1u;
}

void ResourceMaterializer::MarkNarrowImageAtomics(IrProgram& program, bool enabled) {
    auto& resources = program.Resources();
    auto& images = resources.info.images;
    std::vector<bool> blocked(images.size(), !enabled);
    for (const auto& block : program.Blocks()) {
        for (const auto* inst : block->Instructions()) {
            const auto opcode = inst->Opcode();
            if (ImageOpcodeInfoOf(opcode).access != ImageAccess::Atomic) continue;
            if (opcode != IrOpcode::ImageAtomicFCmpSwap32 && opcode != IrOpcode::ImageAtomicFMin32 && opcode != IrOpcode::ImageAtomicFMax32 && !IsImageAtomic64Opcode(opcode)) continue;
            const auto resource = resources.memoryInfo.at(inst->Flags<MemoryFlags>().index).resource;
            if (resource < blocked.size()) blocked[resource] = true;
        }
    }
    for (std::size_t index = 0; index < images.size(); ++index) {
        auto& image = images[index];
        image.narrowAtomicCompatible = !blocked[index] && image.atomic && !image.atomic64 && image.resourceClass == ImageResourceClass::Storage && image.table == NoTable && !image.packed && image.byElements == 0u && image.dimension != RdnaImageDimension::Dim2DMsaa && image.dimension != RdnaImageDimension::Dim2DMsaaArray;
    }
}

void ResourceMaterializer::ApplyStaticInterface(IrProgram& program, bool nativeSampleOffsets) const {
    auto& resources = program.Resources();
    if (!resources.resourceTrackingComplete || !resources.srtPlanComplete) throw std::runtime_error("static resource interface requires a completed resource plan");
    auto images = resources.info.images;
    if (!nativeSampleOffsets) {
        for (const auto& block : program.Blocks()) {
            for (const auto* inst : block->Instructions()) {
                if (inst->Opcode() != IrOpcode::ImageSampleRaw) continue;
                const auto& memory = resources.memoryInfo.at(inst->Flags<MemoryFlags>().index);
                if ((memory.imageSampleFlags & RdnaImageSampleFlagOffset) == 0u) continue;
                const auto* address = inst->Argument(2)->Resolve();
                const auto component = GetRdnaImageAddressComponentLayout(memory.imageSampleFlags, 0u);
                const auto argument = component.bitOffset / 32u;
                if (component.bitWidth == 32u && argument < address->ArgumentCount() && address->Argument(argument)->Resolve()->HasImmediate()) continue;
                if ((memory.imageSampleFlags & RdnaImageSampleFlagCompare) != 0u) {
                    images.at(memory.resource).emulatedCompare |= EmulatedCompare::NativeOffsetUnsupported;
                } else if (resources.info.samplers.at(memory.sampler).table == NoTable) {
                    images.at(memory.resource).foldTexelOffsetsOnly = true;
                    resources.info.samplers.at(memory.sampler).foldTexelOffsetsOnly = true;
                }
            }
        }
    }
    bool tables = false;
    for (auto& image : images) {
        image.srgbDecodeFormats = resources.srgbDecodeFormats;
        image.numericClass = image.atomic ? IrTextureNumericClass::Uint : IrTextureNumericClass::Float;
        image.mipCount = image.mipMode == ImageMipMode::DynamicStorage ? RuntimeAbi::StorageMipSlots : 1u;
        if (image.table == NoTable) continue;
        tables = true;
        const auto modes = RuntimeImageModes(image);
        const bool storage = image.resourceClass == ImageResourceClass::Storage;
        if (modes.empty() || modes.size() > ImageTableAbi::MaxModes || (storage && image.mipMode == ImageMipMode::DynamicStorage)) image.tableOperation = TableOperation::Unsupported;
    }
    for (const auto& pair : resources.info.sampledPairs) {
        if (pair.image >= images.size() || pair.sampler >= resources.info.samplers.size()) throw std::runtime_error("static sampled pair is out of range");
        auto& sampler = resources.info.samplers[pair.sampler];
        sampler.depthCompare = sampler.depthCompare || images[pair.image].depthCompare;
        tables = tables || sampler.table != NoTable;
    }
    resources.info.images = std::move(images);
    resources.guardedSrtSlots = Detail::ComputeGuardedFlatSlots(resources);
    resources.srtGuardOffset = static_cast<std::uint32_t>(resources.srtReads.size());
    if (tables || !resources.guardedSrtSlots.empty()) resources.info.usesFaultBuffer = true;
    PrepareImageModes(resources.info);
}

namespace {

struct ImageModeKey {
    ImageResource image;
    bool gcn = false;
    bool operator==(const ImageModeKey& other) const = default;
};

struct ImageModeKeyHash {
    std::size_t operator()(const ImageModeKey& key) const {
        const auto& image = key.image;
        std::uint64_t hash = key.gcn ? 0x9e3779b97f4a7c15ull : 0xcbf29ce484222325ull;
        const auto mix = [&hash](std::uint64_t value) { hash = (hash ^ value) * 0x100000001b3ull; };
        for (const std::uint64_t value : {std::uint64_t{image.source}, std::uint64_t{image.firstUsePc}, static_cast<std::uint64_t>(image.resourceClass), static_cast<std::uint64_t>(image.numericClass), static_cast<std::uint64_t>(image.dimension), static_cast<std::uint64_t>(image.mipMode), std::uint64_t{image.mipCount}, static_cast<std::uint64_t>(image.conversionFormat), std::uint64_t{image.shaderSwizzle}, static_cast<std::uint64_t>(image.packedFormat), std::uint64_t{image.srgbDecodeFormats}, std::uint64_t{image.table}, static_cast<std::uint64_t>(image.tableOperation), std::uint64_t{image.maxArrayLayers}, std::uint64_t{image.byElements}, std::uint64_t{image.byComponents}, std::uint64_t{image.emulatedCompare}}) {
            mix(value);
        }
        std::uint64_t flags = 0;
        for (const bool flag : {image.read, image.written, image.atomic, image.atomic64, image.narrowAtomicCompatible, image.depthCompare, image.cube, image.r128, image.srgbDecode, image.srgbDecodeCompatible, image.depthBits, image.depthUnorm16, image.packed, image.fmaskCompatible, image.depthBitsCompatible, image.constantSwizzle, image.constantSwizzleCompatible, image.cubeFaceCompatible, image.flatVolumeCompatible, image.singleMipPlaneBiasCompatible, image.volumeArraySampleCompatible, image.adjustedSample, image.flatLineCompatible, image.flatVolumeLineCompatible, image.dimensionQueryOnly, image.sampledOnly, image.foldTexelOffsetsOnly, image.convertedSamples, image.remappedDepth1D, image.gathered, image.layerRowsCompatible, image.layerRows, image.optionalDescriptor, image.volumeGather, image.nestedTable, image.targetMerge, image.overwrite.proved}) {
            flags = flags << 1u | (flag ? 1u : 0u);
        }
        mix(flags);
        mix(image.overwrite.fullGroups);
        for (const auto& axis : image.overwrite.axes) {
            for (const std::uint64_t value : {std::uint64_t{axis.groupAxis}, std::uint64_t{axis.tile}, std::uint64_t{axis.offsetRegister}, std::uint64_t{axis.boundRegister}, std::uint64_t{axis.boundImmediate}, std::uint64_t{axis.maxLane}}) mix(value);
        }
        for (const auto& range : image.overwrite.ranges) {
            for (const std::uint64_t value : {std::uint64_t{range.groupAxis}, std::uint64_t{range.scale}, static_cast<std::uint64_t>(static_cast<std::uint32_t>(range.minLane)), static_cast<std::uint64_t>(static_cast<std::uint32_t>(range.maxLane)), std::uint64_t{range.bits}}) mix(value);
        }
        return static_cast<std::size_t>(hash ^ (hash >> 32u));
    }
};

using ImageModes = std::vector<ImageResource>;

struct ImageModeCache {
    std::mutex mutex;
    std::unordered_map<ImageModeKey, std::weak_ptr<const ImageModes>, ImageModeKeyHash> interned;
};

ImageModeCache& imageModeCache() {
    static auto* const cache = new ImageModeCache;
    return *cache;
}

}

ImageModeList ResourceMaterializer::SharedRuntimeImageModes(const ImageResource& image) {
    auto& cache = imageModeCache();
    const ImageModeKey key{image, GcnGuestShaders()};
    {
        std::lock_guard lock(cache.mutex);
        if (const auto found = cache.interned.find(key); found != cache.interned.end()) {
            if (auto modes = found->second.lock()) return ImageModeList(std::move(modes));
        }
    }
    auto built = std::make_unique<const ImageModes>(runtimeImageModes(image, key.gcn));
    std::shared_ptr<const ImageModes> modes(built.release(), [key](const ImageModes* released) {
        {
            auto& owner = imageModeCache();
            std::lock_guard lock(owner.mutex);
            if (const auto found = owner.interned.find(key); found != owner.interned.end() && found->second.expired()) owner.interned.erase(found);
        }
        delete released;
    });
    std::lock_guard lock(cache.mutex);
    auto& slot = cache.interned[key];
    if (auto existing = slot.lock()) return ImageModeList(std::move(existing));
    slot = modes;
    return ImageModeList(std::move(modes));
}

void ResourceMaterializer::PrepareImageModes(ShaderInfo& info) {
    info.runtimeImageModes.clear();
    info.runtimeImageModes.reserve(info.images.size());
    for (const auto& image : info.images) info.runtimeImageModes.push_back(SharedRuntimeImageModes(image));
}

namespace {

std::vector<const IrValue*> pathToMemoryRead(const IrValue& handle) {
    std::unordered_map<const IrValue*, const IrValue*> parents;
    std::vector<const IrValue*> queue;
    const auto visit = [&](const IrValue* argument, const IrValue* parent) {
        if (argument == nullptr) return;
        argument = argument->Resolve();
        if (!argument->HasImmediate() && parents.emplace(argument, parent).second) queue.push_back(argument);
    };
    for (const auto* argument : handle.Arguments()) visit(argument, nullptr);
    for (std::size_t index = 0; index < queue.size(); ++index) {
        const auto* value = queue[index];
        if (Detail::IsMemoryRead(value->Opcode())) {
            std::vector<const IrValue*> path;
            for (const auto* step = parents.at(value); step != nullptr; step = parents.at(step)) path.push_back(step);
            return path;
        }
        for (const auto* argument : value->Arguments()) visit(argument, value);
    }
    return {};
}

struct PlanValueCopy {
    IrValue* clone = nullptr;
    bool copied = false;
    bool closed = false;
    bool opened = false;
};

void ownPlanValues(IrResourcePlan& plan) {
    std::vector<IrValue**> roots;
    for (auto& source : plan.descriptorSources) {
        for (auto& dword : source.dwords) roots.push_back(&dword);
    }
    for (auto& read : plan.srtReads) roots.push_back(&read.value);
    for (auto& value : plan.uniformFill.values) roots.push_back(&value);
    const auto closures = roots.size();
    for (auto& block : plan.controlFlow) roots.push_back(&block.condition);

    std::unordered_set<const IrValue*> whole;
    std::unordered_set<const IrValue*> linked;
    for (;;) {
        IdMap<IrValue, PlanValueCopy> copies;
        const auto copyOf = [&](const IrValue* value) -> PlanValueCopy& {
            copies.Emplace(value, {});
            return *copies.Find(value);
        };
        const auto cloneOf = [&](const IrValue* value) {
            const auto& copy = copies.At(value);
            if (!copy.copied) throw std::out_of_range("a resource plan value was not copied");
            return copy.clone;
        };
        std::unordered_set<const IrValue*> handles;
        std::vector<const IrValue*> phis;
        std::vector<const IrValue*> order;
        std::vector<std::pair<const IrValue*, bool>> pending;
        for (std::size_t index = 0; index < roots.size(); ++index) {
            if (*roots[index] != nullptr) pending.emplace_back(*roots[index], index < closures);
        }
        while (!pending.empty()) {
            const auto value = pending.back().first;
            const auto closure = pending.back().second || whole.contains(value);
            pending.pop_back();
            auto& copy = copyOf(value);
            if (!std::exchange(copy.copied, true)) order.push_back(value);
            auto reads = closure ? Detail::EvaluatorReads::Closure : Detail::Evaluator::Reads(plan, *value);
            if (reads == Detail::EvaluatorReads::Nothing && linked.contains(value)) reads = Detail::EvaluatorReads::Arguments;
            if (reads == Detail::EvaluatorReads::Nothing || copy.closed) continue;
            if (closure) {
                copy.closed = true;
            } else if (std::exchange(copy.opened, true)) {
                continue;
            } else if (value->IsPhi()) {
                phis.push_back(value);
            }
            for (const auto* argument : value->Arguments()) {
                if (argument != nullptr) pending.emplace_back(argument, closure);
            }
            if (!closure && reads == Detail::EvaluatorReads::Closure && value->ArgumentCount() != 0u && value->Argument(0) != nullptr) {
                const auto* handle = value->Argument(0)->Resolve();
                handles.insert(handle);
                if (!std::exchange(copyOf(handle).opened, true)) {
                    for (const auto* argument : handle->Arguments()) {
                        if (argument != nullptr) pending.emplace_back(argument, false);
                    }
                }
            }
        }
        IrValueArena storage;
        storage.Reserve(order.size());
        for (const auto* value : order) {
            auto* clone = storage.Create(value->Opcode(), value->Type(), static_cast<std::uint32_t>(storage.Size()));
            clone->SetFlags(value->Flags<std::uint64_t>());
            if (value->HasImmediate()) clone->SetImmediateU64(value->ImmediateU64());
            clone->SetRegister(value->Register());
            copies.Find(value)->clone = clone;
        }
        std::vector<std::unique_ptr<IrBlock>> blockStorage;
        std::unordered_map<const IrBlock*, IrBlock*> blocks;
        const auto blockFor = [&](const IrBlock* block) {
            auto& clone = blocks[block];
            if (clone == nullptr) {
                blockStorage.push_back(std::make_unique<IrBlock>(block->Id()));
                clone = blockStorage.back().get();
            }
            return clone;
        };
        for (const auto* value : order) {
            const auto& copy = copies.At(value);
            const auto count = copy.closed || copy.opened ? value->ArgumentCount() : 0u;
            std::vector<IrValue*> arguments;
            std::vector<IrBlock*> phiBlocks;
            arguments.reserve(count);
            if (value->IsPhi()) phiBlocks.reserve(count);
            for (std::size_t index = 0; index < count; index++) {
                const auto* argument = value->Argument(index);
                arguments.push_back(argument == nullptr ? nullptr : cloneOf(argument));
                if (value->IsPhi()) phiBlocks.push_back(blockFor(value->PhiBlock(index)));
            }
            copy.clone->SetDetachedOperands(std::move(arguments), std::move(phiBlocks));
        }
        const auto resolvesAlike = [&](const IrValue* phi) {
            try {
                const auto* expected = ResolveInvariantPhi(plan, const_cast<IrValue*>(phi));
                const auto* copied = ResolveInvariantPhi(plan, cloneOf(phi));
                if (expected == nullptr) return copied == nullptr;
                const auto* found = copies.Find(expected);
                return found != nullptr && found->copied && found->clone == copied;
            } catch (const std::exception&) {
                return false;
            }
        };
        bool grown = false;
        for (const auto* phi : phis) {
            if (!copies.At(phi).closed && !resolvesAlike(phi)) grown = whole.insert(phi).second || grown;
        }
        for (const auto* handle : handles) {
            if (copies.At(handle).closed || Detail::LoadedFromMemory(*cloneOf(handle))) continue;
            const auto path = pathToMemoryRead(*handle);
            bool linkedStep = false;
            for (const auto* step : path) linkedStep = linked.insert(step).second || linkedStep;
            if (!path.empty()) grown = (linkedStep || whole.insert(handle).second) || grown;
        }
        if (grown) continue;
        plan.valueStorage = std::move(storage);
        plan.blockStorage = std::move(blockStorage);
        for (auto* root : roots) {
            if (*root != nullptr) *root = cloneOf(*root);
        }
        plan.denseValueIds = true;
        return;
    }
}

void buildCompactPlan(IrResourcePlan& plan) {
    if (!plan.denseValueIds || plan.valueStorage.Size() >= CompactResourcePlan::NoValue) return;
    CompactResourcePlan compact;
    const auto idOf = [&](const IrValue* value, std::uint32_t& id) {
        if (value == nullptr) return false;
        const auto* resolved = value->Resolve();
        if (resolved != value) return false;
        id = resolved->Id();
        return id < plan.valueStorage.Size() && &plan.valueStorage[id] == resolved;
    };
    try {
        std::unordered_map<const IrBlock*, std::uint32_t> blockIndices;
        blockIndices.reserve(plan.blockStorage.size());
        compact.phiBlockIds.reserve(plan.blockStorage.size());
        for (std::size_t index = 0; index < plan.blockStorage.size(); ++index) {
            if (plan.blockStorage[index] == nullptr) return;
            blockIndices.emplace(plan.blockStorage[index].get(), static_cast<std::uint32_t>(index));
            compact.phiBlockIds.push_back(plan.blockStorage[index]->Id());
        }
        compact.values.reserve(plan.valueStorage.Size());
        for (std::size_t valueIndex = 0; valueIndex < plan.valueStorage.Size(); ++valueIndex) {
            const auto* value = &plan.valueStorage[valueIndex];
            if (value->Id() != valueIndex || value->IsIdentity() || value->ArgumentCount() > 0xffu) return;
            const auto bank = static_cast<std::uint32_t>(value->Register().bank);
            if (bank > 0xfu) return;
            CompactPlanValue entry;
            entry.immediate = value->ImmediateU64();
            entry.flags = value->Flags<std::uint64_t>();
            entry.firstArgument = static_cast<std::uint32_t>(compact.arguments.size());
            entry.registerIndex = value->Register().index;
            entry.type = value->Type();
            entry.opcode = value->Opcode();
            entry.argumentCount = static_cast<std::uint8_t>(value->ArgumentCount());
            entry.registerBank = static_cast<std::uint8_t>(bank);
            entry.hasImmediate = value->HasImmediate();
            for (std::size_t index = 0; index < value->ArgumentCount(); index++) {
                std::uint32_t id = 0;
                if (!idOf(value->Argument(index), id)) return;
                compact.arguments.push_back(id);
            }
            if (value->IsPhi()) {
                if (value->PhiBlockCount() != value->ArgumentCount()) return;
                entry.firstPhiBlock = static_cast<std::uint32_t>(compact.phiBlocks.size());
                for (std::size_t index = 0; index < value->ArgumentCount(); ++index) {
                    const auto found = blockIndices.find(value->PhiBlock(index));
                    if (found == blockIndices.end()) return;
                    compact.phiBlocks.push_back(found->second);
                }
            }
            compact.values.push_back(entry);
        }
        compact.sourceDwords.assign(plan.descriptorSources.size() * 8u, CompactResourcePlan::NoValue);
        for (std::size_t source = 0; source < plan.descriptorSources.size(); source++) {
            const auto& descriptor = plan.descriptorSources[source];
            if (descriptor.dwordCount > 8u) return;
            for (std::uint32_t dword = 0; dword < descriptor.dwordCount; dword++) {
                if (!idOf(descriptor.dwords[dword], compact.sourceDwords[source * 8u + dword])) return;
            }
        }
        compact.srtReads.resize(plan.srtReads.size());
        for (std::size_t slot = 0; slot < plan.srtReads.size(); slot++) {
            if (!idOf(plan.srtReads[slot].value, compact.srtReads[slot])) return;
        }
        compact.conditions.assign(plan.controlFlow.size(), CompactResourcePlan::NoValue);
        for (std::size_t block = 0; block < plan.controlFlow.size(); block++) {
            if (plan.controlFlow[block].condition != nullptr && !idOf(plan.controlFlow[block].condition, compact.conditions[block])) return;
        }
        compact.uniformFillValues.fill(CompactResourcePlan::NoValue);
        for (std::size_t index = 0; index < plan.uniformFill.values.size(); ++index) {
            if (plan.uniformFill.values[index] != nullptr && !idOf(plan.uniformFill.values[index], compact.uniformFillValues[index])) return;
        }
    } catch (const std::exception&) {
        return;
    }
    plan.compact = std::move(compact);
}

}

IrResourcePlan ResourceMaterializer::ExtractPlan(const IrProgram& program) const {
    const IrResourcePlan& source = program.Resources();
    if (!source.resourceTrackingComplete || !source.srtPlanComplete) {
        throw std::runtime_error("ResourceMaterializer::ExtractPlan requires a completed resource and SRT plan");
    }
    IrResourcePlan plan;
    plan.stage = source.stage;
    plan.shaderHash = source.shaderHash;
    plan.userDataBase = source.userDataBase;
    plan.userDataCount = source.userDataCount;
    plan.srgbDecodeFormats = source.srgbDecodeFormats;
    plan.maxImageArrayLayers = source.maxImageArrayLayers;
    plan.memoryInfo = source.memoryInfo;
    plan.descriptorSources = source.descriptorSources;
    plan.controlFlow = source.controlFlow;
    plan.srtReads = source.srtReads;
    plan.cleanFlatSlots = source.cleanFlatSlots;
    plan.requiresSpecializationMemory = source.requiresSpecializationMemory;
    plan.srtPlanComplete = source.srtPlanComplete;
    plan.resourceTrackingComplete = source.resourceTrackingComplete;
    plan.info = source.info;
    PrepareImageModes(plan.info);
    plan.uniformFill = source.uniformFill;
    std::unordered_map<const IrValue*, bool> decided;
    for (auto& block : plan.controlFlow) {
        if (block.condition != nullptr && !Detail::Evaluator::MayDecide(source, block.condition, decided)) block.condition = nullptr;
    }
    const auto addSource = [&plan](std::uint32_t index) {
        if (index >= plan.descriptorSources.size()) {
            throw std::runtime_error("ResourceMaterializer::ExtractPlan resource references an unknown descriptor source");
        }
        plan.materializationSources.push_back(index);
    };
    for (const auto& buffer : plan.info.buffers) addSource(buffer.source);
    for (const auto& image : plan.info.images) {
        if (image.source >= plan.descriptorSources.size()) {
            throw std::runtime_error("ResourceMaterializer::ExtractPlan image references an unknown descriptor source");
        }
        if (image.table != NoTable) {
            plan.requiresSpecializationMemory = true;
        } else {
            addSource(image.source);
        }
    }
    for (const auto& sampler : plan.info.samplers) {
        if (sampler.table != NoTable) {
            plan.requiresSpecializationMemory = true;
        } else {
            addSource(sampler.source);
        }
    }
    plan.pureFlatSlots = Detail::ComputePureFlatSlots(plan);
    plan.guardedSrtSlots = Detail::ComputeGuardedFlatSlots(plan);
    ownPlanValues(plan);
    buildCompactPlan(plan);
    return plan;
}

void ResourceMaterializer::CompactPlan(IrResourcePlan& plan) {
    plan.compact = {};
    buildCompactPlan(plan);
}

void ResourceMaterializer::DropIrStorage(IrResourcePlan& plan) {
    if (plan.compact.values.empty()) return;
    for (auto& source : plan.descriptorSources) source.dwords.fill(nullptr);
    for (auto& block : plan.controlFlow) block.condition = nullptr;
    for (auto& read : plan.srtReads) read.value = nullptr;
    plan.uniformFill.values.fill(nullptr);
    plan.valueStorage = {};
    plan.blockStorage.clear();
    plan.blockStorage.shrink_to_fit();
}

void ResourceMaterializer::Materialize(const IrResourcePlan& program, const SrtRuntime& runtime, ResourceSnapshot& snapshot) const {
    const IrResourcePlan& plan = program;
    if (!plan.resourceTrackingComplete) {
        throw std::runtime_error("ResourceMaterializer::Materialize requires a completed resource plan");
    }
    if (plan.requiresSpecializationMemory && runtime.readMemory == nullptr) {
        throw std::runtime_error("ResourceMaterializer::Materialize requires runtime memory access for image tables");
    }
    const auto materializeStarted = MaterializeProfiled() ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    SrtWalker walker;
    ResourceSnapshot nextSnapshot;
    struct ActiveSourcesStorage {};
    auto& activeSources = HostThreadLocal<std::vector<std::uint8_t>, ActiveSourcesStorage>();
    activeSources.clear();
    try {
        bool completed = false;
        for (std::uint32_t attempt = 0; attempt < 3u; ++attempt) {
            const SrtForceSyncScope forceSync(runtime, attempt == 2u);
            const auto beforeSnapshot = runtime.descriptorScope != nullptr ? runtime.descriptorScope(runtime.userContext, 0u) : 0u;
            const auto beforeImageGeneration = runtime.imageViewGeneration != nullptr ? runtime.imageViewGeneration(runtime.userContext) : 0u;
            activeSources.clear();
            try {
                materializeSnapshot(plan, runtime, walker, nextSnapshot, activeSources);
                const auto afterSnapshot = runtime.descriptorScope != nullptr ? runtime.descriptorScope(runtime.userContext, 0u) : 0u;
                TableSnapshotter(plan, runtime, walker, activeSources, nextSnapshot.tables).Run();
                const auto afterTables = runtime.descriptorScope != nullptr ? runtime.descriptorScope(runtime.userContext, 0u) : 0u;
                const auto afterImageGeneration = runtime.imageViewGeneration != nullptr ? runtime.imageViewGeneration(runtime.userContext) : 0u;
                for (const auto& table : nextSnapshot.tables.tables) {
                    for (const auto& view : table.resourceViews) nextSnapshot.registeredImages.insert(nextSnapshot.registeredImages.end(), view.identities.begin(), view.identities.end());
                }
                const bool allocationsMoved = afterImageGeneration != beforeImageGeneration &&
                                              (runtime.snapshotCurrent == nullptr || !runtime.snapshotCurrent(runtime.userContext, nextSnapshot.registeredImages));
                if ((runtime.descriptorScope != nullptr && (afterTables != afterSnapshot || (plan.uniformFill.fill.kind != UniformFillKind::None && afterSnapshot != beforeSnapshot))) || allocationsMoved) {
                    continue;
                }
                nextSnapshot.imageAllocationGeneration = nextSnapshot.registeredImages.empty() ? 0u : afterImageGeneration;
                const auto started = MaterializeProfiled() ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
                materializeBlendingReductions(plan, nextSnapshot);
                materializeForcedDegamma(plan, nextSnapshot);
                materializeTables(plan, nextSnapshot);
                materializeSrtGuards(plan, nextSnapshot);
                if (MaterializeProfiled()) specializationNanoseconds.fetch_add(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - started).count()), std::memory_order_relaxed);
                completed = true;
                break;
            } catch (const ConvertedSampleRequired&) {
                throw;
            } catch (const std::runtime_error&) {
                if (attempt == 2u) throw;
                const auto afterImageGeneration = runtime.imageViewGeneration != nullptr ? runtime.imageViewGeneration(runtime.userContext) : 0u;
                if (afterImageGeneration != beforeImageGeneration && runtime.snapshotCurrent != nullptr) {
                    static_cast<void>(runtime.snapshotCurrent(runtime.userContext, {}));
                }
                if (runtime.descriptorScope == nullptr) {
                    if (runtime.imageViewGeneration == nullptr || afterImageGeneration == beforeImageGeneration) throw;
                } else if (runtime.descriptorScope(runtime.userContext, 0u) == beforeSnapshot && (runtime.imageViewGeneration == nullptr || afterImageGeneration == beforeImageGeneration)) {
                    attempt = 1u;
                }
            }
        }
        if (!completed) throw std::runtime_error("runtime resource snapshot did not stabilize");
    } catch (...) {
        reportTables();
        throw;
    }
    snapshot = std::move(nextSnapshot);
    reportTables();
    if (MaterializeProfiled()) materializeNanoseconds.fetch_add(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - materializeStarted).count()), std::memory_order_relaxed);
}

std::uint64_t ResourceMaterializer::SpecializationNanoseconds() {
    return specializationNanoseconds.load(std::memory_order_relaxed);
}

ImageTableReuseCounts ResourceMaterializer::TableReuse() {
    auto& totals = tableReuseTotals();
    return {totals.unwritten.load(std::memory_order_relaxed), totals.compared.load(std::memory_order_relaxed), totals.wordsRead.load(std::memory_order_relaxed), totals.shared.load(std::memory_order_relaxed), totals.columns.load(std::memory_order_relaxed), totals.resolutions.load(std::memory_order_relaxed), totals.resolutionsShared.load(std::memory_order_relaxed), totals.resolutionCalls.load(std::memory_order_relaxed), totals.layoutShared.load(std::memory_order_relaxed), totals.decodes.load(std::memory_order_relaxed), totals.decodesShared.load(std::memory_order_relaxed), totals.columnHits.load(std::memory_order_relaxed), totals.columnInsertions.load(std::memory_order_relaxed)};
}

std::uint64_t ResourceMaterializer::EvaluateNanoseconds() {
    return evaluateNanoseconds.load(std::memory_order_relaxed);
}

std::uint64_t ResourceMaterializer::MaterializeNanoseconds() {
    return materializeNanoseconds.load(std::memory_order_relaxed);
}

}
