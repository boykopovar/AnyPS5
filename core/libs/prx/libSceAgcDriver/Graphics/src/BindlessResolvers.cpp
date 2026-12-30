#include "prx/libSceAgcDriver/Graphics/include/BindlessResolvers.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ShaderMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestSamplerResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Sampler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureService.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "Optimization/DescriptorBindingBuilder.hpp"
#include "Optimization/ResourceMaterializer.hpp"
#include "Optimization/SrtWalker.hpp"
#include "RdnaDecoder/RdnaDescriptorFormat.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "BindlessImageAbi.hpp"
#include "DeviceImageTableAbi.hpp"
#include "ImageTableAbi.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>

namespace AgcDriver::Graphics {

namespace {

namespace Abi = ShaderRecompiler::DeviceImageTableAbi;
namespace Heap = ShaderRecompiler::BindlessImageAbi;

struct Prepared {
    std::array<std::uint32_t, Abi::DescriptorWords> words{};
    GuestTextureResource resource{};
    std::uint64_t guestBytes = 0;
    bool firstLayer = false;
    bool depthCompare = false;
    std::uint32_t mode = 0;
    std::uint32_t samplerClass = 0;
    std::uint32_t samplerVariant = 0;
    bool integerImage = false;
    std::array<std::uint32_t, Abi::SamplerWords> sampler{};
};

struct PreparedSampler {
    std::array<std::uint32_t, Abi::SamplerWords> words{};
    GuestSamplerResource descriptor{};
    bool integerBorder = false;
};

std::string Hex(std::uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(value));
    return text;
}

bool FourComponentFormat(VkFormat format) {
    switch (format) {
        case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_R8G8B8A8_SNORM: case VK_FORMAT_R8G8B8A8_USCALED: case VK_FORMAT_R8G8B8A8_SSCALED: case VK_FORMAT_R8G8B8A8_UINT: case VK_FORMAT_R8G8B8A8_SINT: case VK_FORMAT_R8G8B8A8_SRGB:
        case VK_FORMAT_B8G8R8A8_UNORM: case VK_FORMAT_B8G8R8A8_SRGB:
        case VK_FORMAT_A2B10G10R10_UNORM_PACK32: case VK_FORMAT_A2B10G10R10_SNORM_PACK32: case VK_FORMAT_A2B10G10R10_USCALED_PACK32: case VK_FORMAT_A2B10G10R10_SSCALED_PACK32: case VK_FORMAT_A2B10G10R10_UINT_PACK32: case VK_FORMAT_A2B10G10R10_SINT_PACK32:
        case VK_FORMAT_R16G16B16A16_UNORM: case VK_FORMAT_R16G16B16A16_SNORM: case VK_FORMAT_R16G16B16A16_USCALED: case VK_FORMAT_R16G16B16A16_SSCALED: case VK_FORMAT_R16G16B16A16_UINT: case VK_FORMAT_R16G16B16A16_SINT: case VK_FORMAT_R16G16B16A16_SFLOAT:
        case VK_FORMAT_R32G32B32A32_UINT: case VK_FORMAT_R32G32B32A32_SINT: case VK_FORMAT_R32G32B32A32_SFLOAT:
        case VK_FORMAT_A1R5G5B5_UNORM_PACK16: case VK_FORMAT_R5G5B5A1_UNORM_PACK16: case VK_FORMAT_B4G4R4A4_UNORM_PACK16:
        case VK_FORMAT_BC1_RGBA_UNORM_BLOCK: case VK_FORMAT_BC1_RGBA_SRGB_BLOCK: case VK_FORMAT_BC2_UNORM_BLOCK: case VK_FORMAT_BC2_SRGB_BLOCK: case VK_FORMAT_BC3_UNORM_BLOCK: case VK_FORMAT_BC3_SRGB_BLOCK: case VK_FORMAT_BC7_UNORM_BLOCK: case VK_FORMAT_BC7_SRGB_BLOCK:
            return true;
        default: return false;
    }
}

bool KeepsOpaqueWhite(const ShaderRecompiler::ImageResource& mode, const GuestTextureResource& resource) {
    const auto component = [](std::uint8_t dstSel) { return dstSel >= 4u && dstSel <= 7u; };
    const bool native = mode.conversionFormat == ShaderRecompiler::IrBufferFormat::Invalid && mode.packedFormat == ShaderRecompiler::IrBufferFormat::Invalid && !mode.depthBits;
    return native && FourComponentFormat(ResolveTextureFormat(resource.format)) && component(resource.dstSelX) && component(resource.dstSelY) && component(resource.dstSelZ) && component(resource.dstSelW);
}

constexpr const char* NumericMismatchRefusal = "a bindless entry's host view and its runtime mode disagree on whether its texels are integers, so the numeric class of its sampler's border color is unknown, which is not implemented";
constexpr const char* AnisoOverrideRefusal = "an image table entry paired with anisotropic ANISO_OVERRIDE needs dynamic texture mip-level pairing, which is not implemented";

std::string BorderTableRefusal(std::uint32_t entry) {
    return "a sampler that reads border color table entry " + std::to_string(entry) + " through the bindless heap is not implemented, because its key holds neither the table base nor the entry's color";
}

PreparedSampler PrepareTableSampler(const Context& context, const DeviceImageKeys::Key& key) {
    namespace Variant = Heap::SamplerVariant;
    const auto variant = key[Heap::SamplerVariantWord];
    PreparedSampler prepared;
    auto& words = prepared.words;
    std::copy_n(key.begin() + Abi::SamplerWord, Abi::SamplerWords, words.begin());
    if (const auto entry = BorderColorTableIndex(words); entry.has_value()) Require(false, BorderTableRefusal(*entry));
    if ((variant & Variant::PointFilter) != 0u) words[2] = ShaderRecompiler::PointFilteredSamplerWord(words[0], words[2]);
    Require((words[0] & (1u << 15u)) == 0u, "a sampler table entry with unnormalized coordinates is not implemented for table images");
    const auto reduction = (words[0] >> 29u) & 3u;
    Require(reduction != 1u && reduction != 2u, "a sampler table entry with a min or max reduction is not implemented for table images");
    auto& descriptor = prepared.descriptor;
    descriptor = DecodeSamplerResource(words, false, false, false);
    Require(!Sampler::ReadsOpaqueBlackBorder(descriptor), "a sampler table entry with an opaque black border needs dynamic texture BC-swizzle pairing, which is not implemented");
    const std::array<std::uint32_t, 3> clamps{words[0] & 7u, (words[0] >> 3u) & 7u, (words[0] >> 6u) & 7u};
    Require(std::none_of(clamps.begin(), clamps.end(), [](std::uint32_t clamp) { return clamp == 4u || clamp == 5u || clamp == 7u; }), "a sampler table entry using half-border or mirrored-border addressing needs guest border coordinate handling, which is not implemented");
    const bool border = std::ranges::find(clamps, 6u) != clamps.end();
    Require(!border || (words[3] >> 30u) != 2u || (variant & Variant::OpaqueWhite) != 0u, "a sampler table entry with an opaque white border needs texture-format-aware border conversion, which is not implemented");
    prepared.integerBorder = border && (variant & Variant::IntegerView) != 0u;
    if (prepared.integerBorder) descriptor.borderColor = DecodeSamplerResource(words, false, false, true).borderColor;
    descriptor.compareEnable = (variant & Variant::Compare) != 0u;
    Sampler::Validate(context, descriptor);
    Require(!Sampler::ShaderAppliesLodBias(descriptor), "a sampler table entry with a LOD bias beyond the sampler limit needs a per-entry shader bias, which is not implemented");
    Require(!border || (variant & Variant::NumericMismatch) == 0u, NumericMismatchRefusal);
    Require(!SingleLevelSamplerWords(words, true, false).has_value(), AnisoOverrideRefusal);
    Require(!descriptor.disableDegamma || (variant & Variant::Srgb) == 0u, "guest sampler descriptor disables degamma with an sRGB texture, which is not implemented");
    return prepared;
}

ShaderRecompiler::DescriptorImageShape ShapeOf(ShaderRecompiler::RdnaImageDimension dimension) {
    using Dimension = ShaderRecompiler::RdnaImageDimension;
    using Shape = ShaderRecompiler::DescriptorImageShape;
    switch (dimension) {
        case Dimension::Dim1D: return Shape::Image1D;
        case Dimension::Dim1DArray: return Shape::Image1DArray;
        case Dimension::Dim2D: return Shape::Image2D;
        case Dimension::Dim2DArray: return Shape::Image2DArray;
        case Dimension::Dim3D: return Shape::Image3D;
        case Dimension::Dim2DMsaa: return Shape::Image2DMultisample;
        default: break;
    }
    throw std::runtime_error("AGC graphics: a bindless image mode has no descriptor image shape");
}

bool MetadataMayBeHtile(const GuestTextureResource& resource) {
    const auto format = ResolveTextureFormat(resource.format);
    return format == VK_FORMAT_R32_SFLOAT || format == VK_FORMAT_R16_UNORM;
}

std::uint64_t SettledKeyGeneration(const Context& context, const Prepared& state) {
    const auto& resource = state.resource;
    const auto bytes = static_cast<std::size_t>(state.guestBytes);
    const auto keyBytes = DccKeyBytes(state.guestBytes);
    if (resource.dccAddress == 0u || keyBytes == 0u || RuntimeSwitches::Set(RuntimeSwitch::NoBindlessDccKeep)) return 0u;
    if (MetadataMayBeHtile(resource) || ShaderRecompiler::DepthBitsTextureWidth(state.words[1], state.words[3]) != 0u) return 0u;
    if (Recorder::SnapshotWriteOverlaps(resource.dccAddress, keyBytes) || Recorder::SnapshotWriteOverlaps(resource.baseAddress, bytes)) return 0u;
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 2> ranges{{{resource.baseAddress, resource.baseAddress + bytes}, {resource.dccAddress, resource.dccAddress + keyBytes}}};
    if (StorageTexture::AnyPendingOverlaps(ranges) || AnyShadowedOverlaps(ranges)) return 0u;
    if (std::ranges::any_of(ranges, [&](const auto& range) { return DepthSurfaceOverlaps(context.device, range.first, static_cast<std::size_t>(range.second - range.first)) || MultisampleColorTargetOverlaps(range.first, range.second - range.first); })) return 0u;
    return GuestMemory::CollectWrites(resource.dccAddress, keyBytes);
}

bool HoldsGuestContent(const Texture& texture, const Prepared& state) {
    const auto* source = texture.StorageSource();
    if (source == nullptr) return true;
    const auto& own = source->Descriptor();
    const auto& resource = state.resource;
    if (own.baseAddress != resource.baseAddress || own.dccAddress != resource.dccAddress || source->GuestBytes() != state.guestBytes || MetadataMayBeHtile(own)) return false;
    return source->ProvedKeys() == source->UploadedKeys() && GuestMemory::UnchangedSince(resource.baseAddress, static_cast<std::size_t>(state.guestBytes), source->GenerationFor(resource.baseAddress, state.guestBytes));
}

}

bool GuestBindlessMemory::Read(std::uint64_t address, std::span<std::uint32_t> words) {
    const auto bytes = words.size() * sizeof(std::uint32_t);
    std::unique_lock gpu(GuestMemory::GpuMutex(), std::defer_lock);
    if (!GuestMemory::GpuMutex().HeldByThisThread() && !gpu.try_lock())
        throw std::runtime_error("bindless descriptor read deferred while the GPU lock is busy");
    if (!GuestMemory::Accessible(reinterpret_cast<const void*>(address), bytes)) return false;
    GuestMemory::ReadCommittedUnsynced(address, std::as_writable_bytes(words));
    return true;
}

std::uint64_t GuestBindlessMemory::Collect(std::uint64_t address, std::size_t bytes) {
    return GuestMemory::CollectWrites(address, bytes);
}

std::uint64_t GuestBindlessMemory::CollectNow(std::uint64_t address, std::size_t bytes) {
    return GuestMemory::CollectWritesUncached(address, bytes);
}

bool GuestBindlessMemory::CollectForPresent(std::uint64_t address, std::size_t bytes) {
    return GuestMemory::CollectWritesUncached(address, bytes) != 0u;
}

bool GuestBindlessMemory::Unchanged(std::uint64_t address, std::size_t bytes, std::uint64_t generation) {
    return generation != 0 && GuestMemory::UnchangedSince(address, bytes, generation);
}

std::uint64_t GuestBindlessMemory::MappingSerial() {
    return GuestMemory::ForgetSerial();
}

bool GuestBindlessMemory::Mapped(std::uint64_t address, std::size_t bytes) {
    return GuestMemory::Accessible(reinterpret_cast<const void*>(address), bytes) || !GuestMemory::CommittedRanges(address, bytes).empty();
}

bool GuestBindlessMemory::Arm(std::uint64_t address, std::size_t bytes) {
    return pages.Arm(address, bytes);
}

bool GuestBindlessMemory::Armed(std::uint64_t address, std::size_t bytes) {
    return pages.Armed(address, bytes);
}

bool GuestBindlessMemory::ArmingHeld(std::uint64_t address, std::size_t bytes) {
    return pages.ArmingHeld(address, bytes);
}

std::uint64_t GuestBindlessMemory::ArmingReleases() {
    return pages.ArmingReleases();
}

bool GuestBindlessMemory::WritePending(std::uint64_t address, std::size_t bytes) {
    return Recorder::SnapshotWriteOverlaps(address, bytes);
}

DriverBindlessResolver::DriverBindlessResolver(const Context& context, InterfaceLookup lookup) : context(context), lookup(lookup != nullptr ? std::move(lookup) : InterfaceLookup(&ShaderRecompiler::ResourceMaterializer::FindBindlessInterface)) {
}

BindlessPrepared DriverBindlessResolver::Prepare(const DeviceImageKeys::Key& key) {
    using Materializer = ShaderRecompiler::ResourceMaterializer;
    const auto samplerClass = key[Abi::SamplerClassWord];
    if (samplerClass == Heap::TableSamplerKeyClass) {
        BindlessPrepared prepared;
        prepared.key = key;
        try {
            prepared.state = std::make_shared<PreparedSampler>(PrepareTableSampler(context, key));
        } catch (const std::runtime_error& error) {
            throw BindlessKeyRefusal(error.what());
        }
        return prepared;
    }
    const auto id = static_cast<std::uint64_t>(key[Abi::InterfaceWord]) | (static_cast<std::uint64_t>(key[Abi::InterfaceWord + 1u]) << 32u);
    const auto found = lookup(id);
    if (found == nullptr) throw std::runtime_error("AGC graphics: a bindless key names the image interface " + Hex(id) + ", which no compiled program registered");
    ShaderRecompiler::DescriptorValue descriptor;
    descriptor.dwordCount = Abi::DescriptorWords;
    std::copy_n(key.begin(), Abi::DescriptorWords, descriptor.dwords.begin());
    if (ShaderRecompiler::GcnGuestShaders()) descriptor.dwords = ShaderRecompiler::GcnImageWords(std::span<const std::uint32_t, 8>(descriptor.dwords.data(), 8u));
    if (!found->image.r128) {
        ShaderRecompiler::SrtImageViewIdentity identity;
        ShaderMemory::NormalizeImageView(nullptr, context.limits.maxImageArrayLayers, descriptor.dwords, identity);
    }
    const auto match = Materializer::TryRuntimeImageMode(found->image, descriptor, found->modes);
    if (!match.mode.has_value()) {
        const auto reason = ShaderRecompiler::ImageTableAbi::PoisonReasonName(match.reason);
        throw BindlessKeyRefusal("AGC graphics: the T# matches no runtime mode of its image interface (" + std::string(reason) + (match.detail.empty() ? std::string() : ": " + match.detail) + ")");
    }
    const auto& mode = found->modes.at(*match.mode);
    BindlessPrepared prepared;
    prepared.key = key;
    if (mode.constantSwizzle) {
        prepared.settled = DeviceImageValue{0u, *match.mode, 0u, samplerClass == Heap::TableImageKeyClass ? Heap::SamplerVariant::NoSampler : 0u};
        return prepared;
    }
    if (found->image.resourceClass == ShaderRecompiler::ImageResourceClass::Storage) throw BindlessKeyRefusal("AGC graphics: a storage image read or written through the bindless heap is not implemented (storage tables stay on their per-draw binding)");
    if (mode.dimension == ShaderRecompiler::RdnaImageDimension::Dim2DMsaa || mode.dimension == ShaderRecompiler::RdnaImageDimension::Dim2DMsaaArray) throw BindlessKeyRefusal("AGC graphics: a multisampled image read through the bindless heap is not implemented");
    if ((mode.emulatedCompare & ShaderRecompiler::EmulatedCompare::Enabled) != 0u) throw BindlessKeyRefusal("AGC graphics: comparison sampling of a color texture through the bindless heap is not implemented");
    auto state = std::make_shared<Prepared>();
    state->words = descriptor.dwords;
    if (found->image.r128) {
        state->words = R128TextureWords(state->words);
        static const bool stats = BindlessStatsRequested();
        static std::atomic<std::uint32_t> reports{0};
        if (stats && reports.fetch_add(1u, std::memory_order_relaxed) < 16u) {
            std::fprintf(stderr, "[bindless] 128-bit T# %08x %08x %08x %08x read as %08x %08x %08x %08x 0 %08x 0 0 (MAX_MIP from LAST_LEVEL%s)\n",
                key[0], key[1], key[2], key[3], state->words[0], state->words[1], state->words[2], state->words[3], state->words[5], state->words[3] != key[3] ? ", rebased to the view's base level" : "");
        }
    }
    state->resource = DecodeTextureResource(state->words);
    if (!context.imageViewMinLod && EffectiveMinLod(state->resource) != 0.0f)
        throw BindlessKeyRefusal("a sampled image table entry has a minimum LOD clamp, which needs VK_EXT_image_view_min_lod");
    const auto shape = ShapeOf(mode.dimension);
    const auto dimension = state->resource.dimension;
    state->firstLayer = (shape == ShaderRecompiler::DescriptorImageShape::Image2D && (dimension == TextureDimension::k2DArray || (mode.depthCompare && dimension == TextureDimension::k1DArray))) || (shape == ShaderRecompiler::DescriptorImageShape::Image1D && dimension == TextureDimension::k1DArray);
    const bool depth1D = mode.depthCompare && ((shape == ShaderRecompiler::DescriptorImageShape::Image2D && dimension == TextureDimension::k1D) || (shape == ShaderRecompiler::DescriptorImageShape::Image2DArray && dimension == TextureDimension::k1DArray));
    if (!state->firstLayer && !depth1D && !MatchesGuestDimension(shape, state->resource.dimension)) throw BindlessKeyRefusal("AGC graphics: guest texture dimension disagrees with the bindless mode's image shape (shape " + std::to_string(static_cast<int>(shape)) + ", dimension " + std::to_string(static_cast<int>(state->resource.dimension)) + ")");
    static_cast<void>(ResolveTextureFormat(state->resource.format));
    state->guestBytes = DescribeSurface(state->resource).guestBytes;
    const auto address = state->resource.baseAddress;
    if (!GuestMemory::Accessible(reinterpret_cast<const void*>(address), 1u)) throw std::runtime_error("AGC graphics: the bindless entry's surface at " + Hex(address) + " (" + Hex(state->guestBytes) + " bytes) is not mapped at its base address");
    state->depthCompare = mode.depthCompare;
    state->mode = *match.mode;
    state->samplerClass = samplerClass;
    const auto integer = [](const ShaderRecompiler::ImageResource& candidate) { return candidate.numericClass == ShaderRecompiler::IrTextureNumericClass::Uint || candidate.numericClass == ShaderRecompiler::IrTextureNumericClass::Sint; };
    state->integerImage = integer(mode);
    if (samplerClass == Heap::TableImageKeyClass) {
        namespace Variant = Heap::SamplerVariant;
        if (mode.depthCompare) state->samplerVariant |= Variant::Compare;
        if (Materializer::RequiresPointSampler(mode)) state->samplerVariant |= Variant::PointFilter;
        if (KeepsOpaqueWhite(mode, state->resource)) state->samplerVariant |= Variant::OpaqueWhite;
        if (IsSrgbTextureFormat(state->resource.format)) state->samplerVariant |= Variant::Srgb;
    } else if (samplerClass == Heap::DirectSamplerClass) {
        std::copy_n(key.begin() + Abi::SamplerWord, Abi::SamplerWords, state->sampler.begin());
        if (const auto entry = BorderColorTableIndex(state->sampler); entry.has_value()) throw BindlessKeyRefusal("AGC graphics: " + BorderTableRefusal(*entry));
        state->sampler[0] = ShaderRecompiler::BorderKeepingSamplerWord(state->sampler[0]);
        if (Materializer::RequiresPointSampler(mode)) state->sampler[2] = ShaderRecompiler::PointFilteredSamplerWord(state->sampler[0], state->sampler[2]);
    } else if (samplerClass != Heap::NoSamplerClass) {
        throw BindlessKeyRefusal("AGC graphics: a bindless key names the unknown sampler class " + Hex(samplerClass));
    }
    prepared.address = address;
    prepared.bytes = state->guestBytes;
    if (state->resource.dccAddress != 0u) {
        prepared.inputAddress = state->resource.dccAddress;
        prepared.inputBytes = DccKeyBytes(state->guestBytes);
        prepared.inputGeneration = GuestMemory::CollectWrites(prepared.inputAddress, static_cast<std::size_t>(prepared.inputBytes));
    }
    prepared.generation = GuestMemory::CollectWrites(address, static_cast<std::size_t>(state->guestBytes));
    prepared.state = std::move(state);
    return prepared;
}

BindlessResolution DriverBindlessResolver::Commit(const BindlessPrepared& prepared) {
    Require(prepared.state != nullptr, "a bindless entry reached commit without its prepared state");
    if (prepared.key[Abi::SamplerClassWord] == Heap::TableSamplerKeyClass) {
        const auto state = std::static_pointer_cast<PreparedSampler>(prepared.state);
        auto sampler = context.samplerCache != nullptr ? context.samplerCache->Get(context, state->words, state->descriptor.compareEnable, false, false, state->integerBorder) : std::make_shared<Sampler>(context, state->descriptor);
        BindlessResolution resolution;
        resolution.sampler = sampler->Handle();
        resolution.samplerOwner = std::move(sampler);
        return resolution;
    }
    const auto state = std::static_pointer_cast<Prepared>(prepared.state);
    const auto lookupSerial = LookupSerial();
    const auto keyGeneration = SettledKeyGeneration(context, *state);
    auto texture = CachedTableTexture(context, state->words, state->resource, state->guestBytes, state->depthCompare);
    Require(texture != nullptr, "the texture cache returned no texture for a bindless entry");
    BindlessResolution resolution;
    resolution.view = state->firstLayer ? texture->FirstLayerView() : texture->View();
    Require(resolution.view != VK_NULL_HANDLE, "a bindless entry's texture has no view of the shape its mode reads");
    resolution.layout = texture->Layout();
    Require(resolution.layout == VK_IMAGE_LAYOUT_GENERAL || resolution.layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, "a bindless entry's texture is in image layout " + std::to_string(static_cast<int>(resolution.layout)) + ", which the heap's sampled descriptors cannot read");
    resolution.value = DeviceImageValue{0u, state->mode, 0u, 0u};
    resolution.address = prepared.address;
    resolution.bytes = prepared.bytes;
    resolution.generation = prepared.generation;
    resolution.state = prepared.state;
    if (const auto* source = texture->StorageSource()) resolution.storageImage = source->Image();
    resolution.externalImage = texture->ViewsExternalImage();
    resolution.dcc = state->resource.dccAddress != 0u;
    resolution.inputAddress = prepared.inputAddress;
    resolution.inputBytes = prepared.inputBytes;
    resolution.inputGeneration = prepared.inputGeneration;
    const bool copied = texture->IsDepthCopy() || texture->RefreshedPerUse();
    resolution.perUse = copied || resolution.dcc;
    resolution.converted = resolution.perUse;
    resolution.follows = texture->ViewsStorageImage() && !resolution.perUse ? static_cast<const void*>(texture->StorageSource()) : nullptr;
    if (!copied && keyGeneration != 0u && HoldsGuestContent(*texture, *state)) {
        resolution.keyAddress = state->resource.dccAddress;
        resolution.keyBytes = DccKeyBytes(state->guestBytes);
        resolution.keyGeneration = keyGeneration;
        resolution.lookupSerial = *lookupSerial;
    }
    if (state->samplerClass == Heap::TableImageKeyClass) {
        namespace Variant = Heap::SamplerVariant;
        const bool integerView = IntegerFormat(texture->ViewFormat());
        auto variant = state->samplerVariant;
        if (integerView) variant |= Variant::IntegerView;
        if (integerView != state->integerImage) variant |= Variant::NumericMismatch;
        if (!FourComponentFormat(texture->ViewFormat())) variant &= ~Variant::OpaqueWhite;
        resolution.value.samplerSlot = variant;
    } else if (state->samplerClass == Heap::DirectSamplerClass) {
        auto descriptor = DecodeSamplerResource(state->sampler, false, true, false);
        const bool border = descriptor.addressModeU == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER || descriptor.addressModeV == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER || descriptor.addressModeW == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        const bool integerBorder = border && IntegerFormat(texture->ViewFormat());
        if (integerBorder) descriptor.borderColor = DecodeSamplerResource(state->sampler, false, true, true).borderColor;
        descriptor.compareEnable = state->depthCompare;
        Require(!border || integerBorder == state->integerImage, NumericMismatchRefusal);
        Require(!SingleLevelSamplerWords(state->sampler, true, false).has_value(), AnisoOverrideRefusal);
        std::shared_ptr<Sampler> sampler = context.samplerCache != nullptr ? context.samplerCache->Get(context, state->sampler, state->depthCompare, false, true, integerBorder) : std::make_shared<Sampler>(context, descriptor);
        const std::array<std::shared_ptr<Sampler>, 1> paired{sampler};
        RequireDisablesDegammaOn(state->resource.format, 1u, paired);
        const bool forcedSrgb = ForcesDegammaOn(state->resource.format, 1u, paired);
        if (forcedSrgb) {
            if (!texture->HasSrgbView()) throw BindlessKeyRefusal("a direct bindless sampler that forces sRGB decoding needs an sRGB texture view");
            resolution.view = texture->SrgbView(state->firstLayer, false);
        }
        const auto format = forcedSrgb ? SrgbTwinFormat(context, texture->ViewFormat()) : texture->ViewFormat();
        RequireFilterMinmax(context, format, 1u, paired);
        RequireBorderSwizzle(state->resource.bcSwizzle, 1u, paired);
        resolution.sampler = sampler->Handle();
        resolution.samplerOwner = std::move(sampler);
    }
    resolution.owner = std::move(texture);
    return resolution;
}

bool DriverBindlessResolver::RefreshGeneration(BindlessPrepared& prepared) {
    if (prepared.settled.has_value() || !prepared.refusal.empty()) return prepared.refusal.empty();
    if (prepared.state == nullptr || prepared.bytes == 0u) return false;
    prepared.generation = GuestMemory::CollectWrites(prepared.address, static_cast<std::size_t>(prepared.bytes));
    if (prepared.inputBytes != 0u) prepared.inputGeneration = GuestMemory::CollectWrites(prepared.inputAddress, static_cast<std::size_t>(prepared.inputBytes));
    return true;
}

void DriverBindlessResolver::ScanProducers(std::span<BindlessProducerQuery> queries) {
    if (queries.empty()) return;
    std::vector<StorageTexture::PendingQuery> pending;
    std::vector<DepthResultsQuery> depth;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    pending.reserve(queries.size());
    depth.reserve(queries.size());
    ranges.reserve(queries.size());
    for (const auto& query : queries) {
        const auto* texture = static_cast<const Texture*>(query.resolution->owner.get());
        pending.push_back({query.begin, query.end, texture != nullptr ? texture->StorageSource() : nullptr, nullptr, false});
        depth.push_back({query.begin, query.end, texture, false});
        ranges.emplace_back(query.begin, query.end);
    }
    static_cast<void>(StorageTexture::ScanPending(pending));
    std::vector<std::size_t> sourced;
    std::vector<std::shared_ptr<StorageTexture>> sources;
    std::vector<StorageTexture::PendingQuery> foreign;
    for (std::size_t index = 0; index < queries.size(); ++index) {
        if (queries[index].resolution->owner != nullptr || !pending[index].overlaps || pending[index].found == nullptr) continue;
        auto source = StorageTexture::FindPending(queries[index].begin, queries[index].end - queries[index].begin);
        if (source == nullptr) continue;
        const auto state = std::static_pointer_cast<Prepared>(queries[index].resolution->state);
        if (state == nullptr || state->resource.baseAddress != queries[index].begin || state->guestBytes != queries[index].end - queries[index].begin || !PendingSourceServesSample(context, *source, state->resource, state->guestBytes, state->depthCompare)) continue;
        sourced.push_back(index);
        foreign.push_back({queries[index].begin, queries[index].end, source.get(), nullptr, false});
        sources.push_back(std::move(source));
    }
    if (!foreign.empty()) {
        static_cast<void>(StorageTexture::ScanPending(foreign));
        for (std::size_t index = 0; index < sourced.size(); ++index) pending[sourced[index]].overlaps = foreign[index].overlaps;
    }
    for (std::size_t index = 0; index < queries.size(); ++index) {
        if (!pending[index].overlaps || std::ranges::find(sourced, index) != sourced.end()) continue;
        const auto* texture = static_cast<const Texture*>(queries[index].resolution->owner.get());
        const auto state = std::static_pointer_cast<Prepared>(queries[index].resolution->state);
        if (state == nullptr || state->resource.dccAddress != 0u) continue;
        const auto images = StorageTexture::PendingImagesOver(context, queries[index].begin, static_cast<std::size_t>(queries[index].end - queries[index].begin));
        if (!images.has_value() || images->empty()) continue;
        const bool held = texture != nullptr && texture->HoldsResultsOf(*images);
        if (!held && !PendingResultsConvertForSample(state->resource, state->guestBytes)) continue;
        pending[index].overlaps = false;
        queries[index].refresh = !held;
    }
    DepthSurfacesPendingResultsOverlap(depth);
    const auto guards = std::make_unique<bool[]>(queries.size());
    const auto samples = std::make_unique<bool[]>(queries.size());
    HostWrittenDepthGuardsOverlap(ranges, std::span<bool>(guards.get(), queries.size()));
    MultisampleTargetsHoldSamples(ranges, std::span<bool>(samples.get(), queries.size()));
    for (std::size_t index = 0; index < queries.size(); ++index) {
        queries[index].pending = pending[index].overlaps || depth[index].over || guards[index] || samples[index];
    }
}

std::optional<std::uint64_t> DriverBindlessResolver::ProducerSerial() {
    return StorageTexture::PendingSerial() + DepthProducerSerial() + MultisampleGuardSerial();
}

bool DriverBindlessResolver::Current(const BindlessResolution& resolution) {
    const auto texture = std::static_pointer_cast<Texture>(resolution.owner);
    return texture == nullptr || !texture->Released();
}

std::optional<std::uint64_t> DriverBindlessResolver::LookupSerial() {
    return StorageTexture::PendingSerial() + DepthSurfacesSerial() + MultisampleClaimSerial();
}

bool DriverBindlessResolver::Reuse(const BindlessResolution& resolution) {
    const auto* texture = static_cast<const Texture*>(resolution.owner.get());
    if (texture == nullptr || texture->Released()) return false;
    if (const auto* source = texture->StorageSource(); source != nullptr) {
        if (!source->Cached()) return false;
        source->NoteProved();
    }
    texture->NoteKept();
    return true;
}

}
