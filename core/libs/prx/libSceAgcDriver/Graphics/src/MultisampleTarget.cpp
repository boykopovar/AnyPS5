#include "prx/libSceAgcDriver/Graphics/include/MemoryAccounting.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MapImportGate.hpp"
#include <shared_mutex>
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/FirstSampleCopy.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BufferPool.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuardSpans.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Pipeline.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/SampleOrder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTextureLayout.hpp"
#include "IntermediateRepresentation/IrMetadata/BufferFormat.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ResultWarnings.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libc/include/PrimedSharedMutex.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics {

static std::vector<const std::atomic<bool>*>& drawAttachments();

namespace {

bool singleSliceAtBase(const ColorTarget& target) {
    return target.layers == 1u && target.arraySlice == 0u && target.depth == 1u && target.depthSlice == 0u && target.mipCount == 1u && target.mip == 0u && !target.mipTail;
}

VkFormat uintStorageViewFormat(VkFormat format) {
    switch (format) {
        case VK_FORMAT_R8_SINT: return VK_FORMAT_R8_UINT;
        case VK_FORMAT_R8G8_SINT: return VK_FORMAT_R8G8_UINT;
        case VK_FORMAT_R8G8B8A8_SINT: return VK_FORMAT_R8G8B8A8_UINT;
        case VK_FORMAT_R16_SINT:
        case VK_FORMAT_R16_SFLOAT: return VK_FORMAT_R16_UINT;
        case VK_FORMAT_R16G16_SINT:
        case VK_FORMAT_R16G16_SFLOAT: return VK_FORMAT_R16G16_UINT;
        case VK_FORMAT_R16G16B16A16_SINT:
        case VK_FORMAT_R16G16B16A16_SFLOAT: return VK_FORMAT_R16G16B16A16_UINT;
        case VK_FORMAT_R32_SINT: return VK_FORMAT_R32_UINT;
        case VK_FORMAT_R32G32_SINT: return VK_FORMAT_R32G32_UINT;
        case VK_FORMAT_R32G32B32A32_SINT: return VK_FORMAT_R32G32B32A32_UINT;
        default: return VK_FORMAT_UNDEFINED;
    }
}

VkFormat guestStorageForm(const Context& context, VkFormat format) {
    return HostStorageFormat(context, format == VK_FORMAT_B10G11R11_UFLOAT_PACK32 && context.imageViewFormatReinterpretation ? VK_FORMAT_R32_UINT : format);
}

std::uint32_t MultisampledBlockLog2(ColorTileMode mode) {
    switch (mode) {
        case ColorTileMode::Standard4KB: return 12u;
        case ColorTileMode::Standard64KB: case ColorTileMode::Z64KBX: case ColorTileMode::D64KBX: case ColorTileMode::RenderTarget: return 16u;
        default: return 0u;
    }
}

std::uint64_t collectBlocks(std::uint64_t address, std::size_t bytes) {
    constexpr std::uint64_t block = 65536;
    const auto first = address & ~(block - 1);
    const auto stop = (address + bytes + block - 1) & ~(block - 1);
    const auto generation = GuestMemory::CollectWritesUncached(first, static_cast<std::size_t>(stop - first));
    return generation != 0 ? generation : GuestMemory::CollectWritesUncached(address, bytes);
}

std::uint32_t fmaskElementFormat(std::uint32_t samples) {
    return static_cast<std::uint32_t>(samples == 2u ? ShaderRecompiler::IrBufferFormat::Format8UInt : ShaderRecompiler::IrBufferFormat::Format32UInt);
}

bool nativeFmaskSamples(std::uint32_t samples) { return samples == 2u || samples == 8u; }

GuestTextureResource fmaskSnapshotResource(const GuestTextureResource& resource) {
    Require((resource.format == fmaskElementFormat(2u) || resource.format == fmaskElementFormat(8u)) && resource.fmaskCmaskAddress != 0u, "FMASK image format read semantics are not implemented");
    Require(resource.dimension == TextureDimension::k2D || resource.dimension == TextureDimension::k2DArray, "FMASK image dimension is not implemented");
    Require(resource.tileMode == TextureTileMode::kZ64KBX && (resource.pipeBankXor & ~0xcf00u) == 0u, "FMASK image swizzle or pipe/bank XOR is not implemented");
    Require(resource.width != 0u && resource.width <= 16384u && resource.height != 0u && resource.height <= 16384u && resource.depthOrLastArray < 8192u && resource.baseArray <= resource.depthOrLastArray, "invalid FMASK image extent or layer range");
    Require(resource.dimension == TextureDimension::k2DArray || (resource.depthOrLastArray == 0u && resource.baseArray == 0u), "FMASK 2D image has an array range");
    Require(resource.mipCount == 1u && resource.allocatedMipCount == 1u && resource.baseLevel == 0u && resource.lastLevel == 0u && resource.minLod == 0u, "FMASK image mip fields are not implemented");
    Require(resource.fmaskCmaskAddress == 0u || resource.dccPipeAligned, "FMASK image CMASK must be pipe aligned");
    const bool identity = resource.format == fmaskElementFormat(2u) && resource.dstSelX == 4u && resource.dstSelY == 5u && resource.dstSelZ == 6u && resource.dstSelW == 7u;
    for (const auto selector : {resource.dstSelX, resource.dstSelY, resource.dstSelZ, resource.dstSelW}) Require(identity || selector == 0u || selector == 1u || selector == 4u, "FMASK image selects an unverified channel");
    auto snapshot = resource;
    snapshot.format = static_cast<std::uint32_t>(ShaderRecompiler::IrBufferFormat::Format32UInt);
    snapshot.tileMode = TextureTileMode::kLinear;
    snapshot.pipeBankXor = 0u;
    snapshot.dccAddress = 0u;
    snapshot.fmaskCmaskAddress = 0u;
    snapshot.dccAlphaOnMsb = false;
    snapshot.dccPipeAligned = false;
    return snapshot;
}

GuestTextureResource fmaskResource(const ColorTarget& target) {
    GuestTextureResource resource{};
    resource.baseAddress = target.fmaskAddress;
    resource.width = target.extent.width;
    resource.height = target.extent.height;
    resource.mipCount = 1u;
    resource.allocatedMipCount = 1u;
    resource.tileMode = TextureTileMode::kZ64KBX;
    resource.dimension = TextureDimension::k2D;
    resource.format = fmaskElementFormat(target.samples);
    resource.dstSelX = 4u;
    resource.pipeBankXor = target.fmaskPipeBankXor;
    resource.fmaskCmaskAddress = target.cmaskAddress;
    resource.dccPipeAligned = true;
    return resource;
}

bool sameTarget(const ColorTarget& a, const ColorTarget& b) {
    return a.surfaceAddress == b.surfaceAddress && a.format == b.format && a.extent.width == b.extent.width && a.extent.height == b.extent.height && a.samples == b.samples && a.eqaaFragments == b.eqaaFragments;
}

std::uint32_t storedFragments(const ColorTarget& target) {
    return target.eqaaFragments != 0 ? target.eqaaFragments : target.samples;
}

constexpr char fmaskPlane[] = "the FMASK of EQAA color target";

std::uint64_t fmaskBytes(const ColorTarget& target) {
    if (ColorTileModeIsGcn(target.tileMode)) return target.gcnFmaskBytes;
    const auto bitsPerSample = std::bit_ceil(static_cast<std::uint32_t>(std::bit_width(target.eqaaFragments)));
    return ColorTargetLayout(target.extent.width, target.extent.height, ColorTileMode::Z64KBX, std::max(1u, target.samples * bitsPerSample / 8u)).Bytes();
}

std::string eqaaReadRefusal(const char* access, const ColorTarget& rendered, const GuestTextureResource& resource) {
    char text[288];
    std::snprintf(text, sizeof(text), "AGC graphics: %s EQAA color target 0x%llx (%ux%u, %u samples, %u fragments) through a %ux%u texture of %u samples is not implemented", access, static_cast<unsigned long long>(resource.baseAddress), rendered.extent.width, rendered.extent.height, rendered.samples, rendered.eqaaFragments, resource.width, resource.height, resource.samples);
    return text;
}

constexpr VkImageUsageFlags twinViewUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

VkFormat colorTwinFormat(const Context& context, VkFormat format) {
    if (const auto srgb = SrgbTwinFormat(context, format); srgb != VK_FORMAT_UNDEFINED) return srgb;
    for (const auto unorm : {VK_FORMAT_R8_UNORM, VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_A8B8G8R8_UNORM_PACK32}) {
        if (SrgbTwinFormat(context, unorm) == format) return unorm;
    }
    return VK_FORMAT_UNDEFINED;
}

bool recreated(const ColorTarget& resident, const ColorTarget& use) {
    return use.dccAddress != 0 && use.pipeBankXor != resident.pipeBankXor && use.address == resident.address && use.dccAddress == resident.dccAddress && use.dccControl == resident.dccControl && use.dccAlphaOnMsb == resident.dccAlphaOnMsb && use.dccPipeAligned == resident.dccPipeAligned && use.cmaskAddress == resident.cmaskAddress && use.cmaskBytes == resident.cmaskBytes && use.tileMode == resident.tileMode && use.elementBytes == resident.elementBytes;
}

VkClearColorValue fastClearColor(const ColorTarget& target) {
    Require(target.elementBytes != 0 && target.elementBytes <= sizeof(target.clearWords) && 16u % target.elementBytes == 0, "the fast clear of a multisampled target over 64-bit texels is not modeled");
    std::array<std::byte, 16> texels{};
    for (std::size_t offset = 0; offset < texels.size(); offset += target.elementBytes) std::memcpy(texels.data() + offset, target.clearWords.data(), target.elementBytes);
    std::array<std::uint32_t, 4> pattern{};
    std::memcpy(pattern.data(), texels.data(), texels.size());
    VkClearColorValue clear{};
    Require(ClearColorForTexel(target.format, target.elementBytes, pattern, clear), "the fast-clear color of a multisampled target has no exact clear value in its format");
    return clear;
}

std::uint64_t guardedColorBytes(const ColorTarget& target) {
    const auto fragments = storedFragments(target);
    auto bytes = std::max<std::uint64_t>(target.bytes * fragments, static_cast<std::uint64_t>(target.extent.width) * target.extent.height * target.elementBytes * fragments);
    if (MultisampledBlockLog2(target.tileMode) == 16u && target.tileMode != ColorTileMode::Standard64KB && std::has_single_bit(target.elementBytes) && std::has_single_bit(fragments)) {
        const auto log2Fragments = std::countr_zero(fragments);
        const auto log2Pixels = 16u - std::countr_zero(target.elementBytes) - log2Fragments;
        const auto log2Width = (log2Pixels + ((log2Fragments & 1u) == 0u ? 1u : 0u)) / 2u;
        const auto blockWidth = 1u << log2Width;
        const auto blockHeight = 1u << (log2Pixels - log2Width);
        const auto align = [](std::uint32_t extent, std::uint32_t block) { return (static_cast<std::uint64_t>(extent) + block - 1u) / block * block; };
        bytes = align(target.extent.width, blockWidth) * align(target.extent.height, blockHeight) * target.elementBytes * fragments;
    }
    return bytes;
}

std::atomic<void (*)()> dccPublishHookForTest{nullptr};
std::atomic<void (*)()> dccCopyHookForTest{nullptr};
std::atomic<void (*)()> dccMaterializeHookForTest{nullptr};
std::atomic<void (*)()> dccRecreateHookForTest{nullptr};

class DccPublication {
public:
    explicit DccPublication(const ColorTarget& target) {
        if (target.dccAddress == 0) return;
        StorageTexture::InstallUnwatchHook();
        auto begin = std::numeric_limits<std::uint64_t>::max();
        std::uint64_t end = 0;
        const auto include = [&](std::uint64_t address, std::uint64_t bytes) {
            Require(bytes <= std::numeric_limits<std::uint64_t>::max() - address, "a multisample publication range overflows");
            begin = std::min(begin, address);
            end = std::max(end, address + bytes);
        };
        include(target.address, guardedColorBytes(target));
        include(target.dccAddress, MultisampledDccBytes(target));
        if (target.cmaskAddress != 0) include(target.cmaskAddress, target.cmaskBytes);
        if (nativeFmaskSamples(target.samples) && target.fmaskAddress != 0u && target.cmaskAddress != 0u) include(target.fmaskAddress, SurfaceGuestBytes(fmaskResource(target)));
        hold.emplace(begin, end - begin);
        if (const auto hook = dccPublishHookForTest.load(std::memory_order_acquire)) hook();
    }

private:
    std::optional<MapImportGate::PublishHold> hold;
};

std::optional<std::uint8_t> texelByte(VkFormat format, const VkClearColorValue& value) {
    if (format == VK_FORMAT_R8_UINT) return value.uint32[0] <= 255u ? std::optional<std::uint8_t>(static_cast<std::uint8_t>(value.uint32[0])) : std::nullopt;
    if (format != VK_FORMAT_R8_UNORM) return std::nullopt;
    const auto code = std::lround(value.float32[0] * 255.0f);
    if (code < 0 || code > 255 || static_cast<float>(code) / 255.0f != value.float32[0]) return std::nullopt;
    return static_cast<std::uint8_t>(code);
}

template<typename Record>
void recordCommands(const Context& context, Record&& record) {
    auto* recorder = Recorder::Active();
    if (recorder != nullptr && recorder->Device() != context.device) recorder = nullptr;
    std::unique_ptr<CommandBatch> batch;
    if (recorder == nullptr) batch = std::make_unique<CommandBatch>(context);
    record(recorder != nullptr ? recorder->Commands() : batch->Handle(), recorder);
    if (batch) batch->SubmitAndWait();
}

struct TargetUse {
    std::atomic<bool> hostOnly{true};
    std::atomic<std::uint64_t> writes{0};
    std::atomic<bool> claimed{false};
};

std::shared_ptr<Buffer> stageGuestSamples(const Context& context, const MultisampleTextureLayout& layout, std::span<const std::byte> snapshot) {
    Require(snapshot.size() == layout.Bytes(), "the multisampled guest color snapshot and footprint differ");
    auto staging = std::make_shared<Buffer>(context, static_cast<std::size_t>((layout.LinearBytes() + 3u) & ~std::uint64_t{3}), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    layout.DetileHoisted(snapshot, staging->Bytes().first(static_cast<std::size_t>(layout.LinearBytes())));
    return staging;
}

class MultisampleTarget : public std::enable_shared_from_this<MultisampleTarget> {
public:
    MultisampleTarget(const Context& context, const ColorTarget& target, bool guestSamples = false, std::optional<VkClearColorValue> initialClear = std::nullopt, std::shared_ptr<Buffer> preparedUpload = {}, std::vector<std::byte> initialBaseline = {}, bool hasRegisterClear = true) : context(context), target(target), cmask(target.cmaskAddress, target.cmaskBytes), colorFill(target), guestColorBaseline(std::move(initialBaseline)) {
        this->context.bufferPool.reset();
        if (target.dccAddress != 0) metadataValid = std::make_shared<std::atomic<bool>>(true);
        const auto initial = initialClear ? *initialClear : initialDccClear(target, hasRegisterClear);
        if (target.dccAddress != 0) cleared = initial;
        const auto samples = static_cast<VkSampleCountFlagBits>(target.samples);
        Require((context.limits.framebufferColorSampleCounts & samples) != 0, "the device cannot render color with the target's sample count");
        VkFormatProperties properties{};
        context.formatProperties(context.physical, target.format, &properties);
        Require((properties.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) != 0, "multisampled render-target format cannot be a color attachment");
        usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        orderFormat = MayReorderSamples(context, target.samples) ? SampleOrderStorageFormat(context, target.format, target.elementBytes, target.samples) : VK_FORMAT_UNDEFINED;
        const VkImageCreateFlags orderFlags = orderFormat != VK_FORMAT_UNDEFINED ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT : 0u;
        if (orderFormat != VK_FORMAT_UNDEFINED) usage |= VK_IMAGE_USAGE_STORAGE_BIT;
        VkImageFormatProperties supported{};
        sampleable = (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0 && context.imageFormatProperties(context.physical, target.format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage | VK_IMAGE_USAGE_SAMPLED_BIT, orderFlags, &supported) == VK_SUCCESS && (supported.sampleCounts & samples) != 0;
        if (sampleable) usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
        Check(context.imageFormatProperties(context.physical, target.format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage, orderFlags, &supported), "vkGetPhysicalDeviceImageFormatProperties multisampled target");
        Require((supported.sampleCounts & samples) != 0 && target.extent.width <= supported.maxExtent.width && target.extent.height <= supported.maxExtent.height, "multisampled render target exceeds device image limits");
        storageFormat = guestStorageForm(context, target.format);
        const auto uintFormat = uintStorageViewFormat(storageFormat);
        storageFlags = storageFormat != target.format || (uintFormat != VK_FORMAT_UNDEFINED && uintFormat != target.format) ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT : 0u;
        const auto storageSupports = [&](VkFormat format, VkImageUsageFlags formatUsage, VkImageCreateFlags flags) {
            VkImageFormatProperties properties{};
            return context.imageFormatProperties(context.physical, format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, formatUsage, flags, &properties) == VK_SUCCESS && (properties.sampleCounts & samples) != 0;
        };
        const auto uintStorageSupported = [&] {
            if (uintFormat == VK_FORMAT_UNDEFINED) return true;
            VkFormatProperties uintProperties{};
            context.formatProperties(context.physical, uintFormat, &uintProperties);
            return (uintProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) != 0 && storageSupports(uintFormat, VK_IMAGE_USAGE_STORAGE_BIT, 0u);
        };
        if (storageFormat != VK_FORMAT_UNDEFINED && (!context.storageImageMultisample || !storageSupports(storageFormat, VK_IMAGE_USAGE_STORAGE_BIT, 0u) || !storageSupports(target.format, usage | VK_IMAGE_USAGE_STORAGE_BIT, storageFlags) || !uintStorageSupported())) storageFormat = VK_FORMAT_UNDEFINED;
        VkImageCreateFlags flags = orderFlags;
        auto upload = std::move(preparedUpload);
        const bool importSamples = guestSamples || upload != nullptr;
        const bool computeUpload = context.detiler != nullptr && context.storageImageMultisample && context.storageImageWriteWithoutFormat;
        const auto elementFormat = importSamples ? TextureDetiler::ImageElementFormat(target.elementBytes) : VK_FORMAT_UNDEFINED;
        const auto alignment = std::max<VkDeviceSize>({4u, target.elementBytes, context.limits.minStorageBufferOffsetAlignment});
        const auto stride = context.limits.maxStorageBufferRange / alignment * alignment;
        if (importSamples) {
            Require(stride != 0, "uploading multisampled guest color needs a storage range of at least one aligned element");
            flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
            if (computeUpload) {
                Require(storageSupports(elementFormat, VK_IMAGE_USAGE_STORAGE_BIT, 0u) && storageSupports(target.format, usage | VK_IMAGE_USAGE_STORAGE_BIT, flags), "the device cannot upload multisampled guest color through an unsigned storage view");
                usage |= VK_IMAGE_USAGE_STORAGE_BIT;
            } else {
                Require(context.sampleRateShading, "uploading multisampled guest color requires storage writes or sample rate shading");
                Require(storageSupports(elementFormat, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0u) && storageSupports(target.format, usage, flags), "the device cannot upload multisampled guest color through an unsigned color attachment");
            }
            if (upload == nullptr) upload = guestSampleUpload(target);
        }
        twinFormat = colorTwinFormat(context, target.format);
        if (twinFormat != VK_FORMAT_UNDEFINED) {
            VkFormatProperties twinProperties{};
            context.formatProperties(context.physical, twinFormat, &twinProperties);
            const VkImageCreateFlags twinFlags = flags | VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
            if ((twinProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) == 0 || !storageSupports(target.format, usage, twinFlags) || !storageSupports(twinFormat, twinViewUsage, twinFlags)) twinFormat = VK_FORMAT_UNDEFINED;
        }
        try {
            const auto created = allocate(usage, flags);
            image = created.image;
            memory = created.memory;
            view = created.view;
            allocationBytes = created.bytes;
            if (upload && computeUpload) {
                VkImageViewUsageCreateInfo storageUsage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
                storageUsage.usage = VK_IMAGE_USAGE_STORAGE_BIT;
                VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
                info.pNext = &storageUsage;
                info.image = image;
                info.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
                info.format = elementFormat;
                info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &info, nullptr, &uploadView), "vkCreateImageView multisampled guest color upload");
            }
            std::shared_ptr<void> colorUpload;
            recordCommands(context, [&](VkCommandBuffer commands, Recorder* recorder) {
                if (!upload) {
                    recordToGeneral(commands, image);
                    const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                    context.Resolved(&DeviceFunctions::cmdClearColorImage, "vkCmdClearColorImage")(commands, image, VK_IMAGE_LAYOUT_GENERAL, &initial, 1, &range);
                    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
                    if (recorder != nullptr) Recorder::CountBarriers(Recorder::CommandClass::Draw, 2);
                    return;
                }
                if (!computeUpload) {
                    if (recorder != nullptr) recorder->Keep(upload, upload->Bytes().size());
                    colorUpload = RecordMultisampleColorUpload(context, commands, image, elementFormat, target.extent, target.samples, target.elementBytes, *upload, stride, recorder);
                    if (recorder != nullptr) Recorder::CountBarriers(Recorder::CommandClass::Draw, 2);
                    return;
                }
                recordToGeneral(commands, image, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT);
                RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
                const auto bytes = static_cast<std::uint64_t>(target.extent.width) * target.extent.height * target.samples * target.elementBytes;
                for (std::uint64_t offset = 0; offset < bytes; offset += stride) {
                    const auto count = std::min<std::uint64_t>(stride, bytes - offset);
                    context.detiler->DispatchMultisampleImage(commands, target.elementBytes, upload->Handle(), offset, (count + 3u) & ~std::uint64_t{3}, uploadView, target.extent.width, target.extent.height, 1u, target.samples, static_cast<std::uint32_t>(offset / target.elementBytes), static_cast<std::uint32_t>(count / target.elementBytes));
                }
                RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
                if (recorder != nullptr) {
                    recorder->Keep(upload, upload->Bytes().size());
                    Recorder::CountBarriers(Recorder::CommandClass::Draw, 3);
                }
            });
        } catch (...) {
            release();
            throw;
        }
    }
    ~MultisampleTarget() { release(); }
    MultisampleTarget(const MultisampleTarget&) = delete;
    MultisampleTarget& operator=(const MultisampleTarget&) = delete;

    struct Allocation {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkDeviceSize bytes = 0;
    };

    Allocation allocate(VkImageUsageFlags imageUsage, VkImageCreateFlags flags, VkFormat sampleFormat = VK_FORMAT_UNDEFINED) {
        Allocation created;
        try {
            VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            info.flags = flags;
            const std::array<VkFormat, 2> viewFormats{target.format, twinFormat};
            VkImageFormatListCreateInfo formatList{VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO};
            if (twinFormat != VK_FORMAT_UNDEFINED) {
                if ((flags & VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT) == 0 && context.imageFormatList) {
                    formatList.viewFormatCount = static_cast<std::uint32_t>(viewFormats.size());
                    formatList.pViewFormats = viewFormats.data();
                    info.pNext = &formatList;
                }
                info.flags |= VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
            }
            info.imageType = VK_IMAGE_TYPE_2D;
            info.format = target.format;
            info.extent = {target.extent.width, target.extent.height, 1};
            info.mipLevels = 1;
            info.arrayLayers = 1;
            info.samples = static_cast<VkSampleCountFlagBits>(target.samples);
            info.tiling = VK_IMAGE_TILING_OPTIMAL;
            info.usage = imageUsage;
            info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &created.image), "vkCreateImage multisampled target");
            VkMemoryRequirements requirements{};
            context.Function<PFN_vkGetImageMemoryRequirements>("vkGetImageMemoryRequirements")(context.device, created.image, &requirements);
            VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            allocation.allocationSize = requirements.size;
            created.bytes = requirements.size;
            allocation.memoryTypeIndex = context.MemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            created.memory = AllocateImageMemory(context, allocation, requirements.memoryTypeBits, "vkAllocateMemory multisampled target");
            Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, created.image, created.memory, 0), "vkBindImageMemory multisampled target");
            VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            viewInfo.image = created.image;
            viewInfo.viewType = sampleFormat == VK_FORMAT_UNDEFINED ? VK_IMAGE_VIEW_TYPE_2D : VK_IMAGE_VIEW_TYPE_2D_ARRAY;
            viewInfo.format = sampleFormat == VK_FORMAT_UNDEFINED ? target.format : sampleFormat;
            viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            VkImageViewUsageCreateInfo viewUsage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
            viewUsage.usage = sampleFormat == VK_FORMAT_UNDEFINED ? imageUsage & ~VK_IMAGE_USAGE_STORAGE_BIT : VK_IMAGE_USAGE_SAMPLED_BIT;
            if (sampleFormat != VK_FORMAT_UNDEFINED || (imageUsage & VK_IMAGE_USAGE_STORAGE_BIT) != 0) viewInfo.pNext = &viewUsage;
            Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &created.view), "vkCreateImageView multisampled target");
        } catch (...) {
            destroy(created);
            throw;
        }
        return created;
    }

    Allocation allocateReinterpret(VkFormat format) {
        Allocation created;
        try {
            VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            info.imageType = VK_IMAGE_TYPE_2D;
            info.format = format;
            info.extent = {target.extent.width, target.extent.height, 1};
            info.mipLevels = 1;
            info.arrayLayers = 1;
            info.samples = static_cast<VkSampleCountFlagBits>(target.samples);
            info.tiling = VK_IMAGE_TILING_OPTIMAL;
            info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &created.image), "vkCreateImage multisampled reinterpretation");
            VkMemoryRequirements requirements{};
            context.Function<PFN_vkGetImageMemoryRequirements>("vkGetImageMemoryRequirements")(context.device, created.image, &requirements);
            VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            allocation.allocationSize = requirements.size;
            created.bytes = requirements.size;
            allocation.memoryTypeIndex = context.MemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            created.memory = AllocateImageMemory(context, allocation, requirements.memoryTypeBits, "vkAllocateMemory multisampled reinterpretation");
            Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, created.image, created.memory, 0), "vkBindImageMemory multisampled reinterpretation");
            recordCommands(context, [&](VkCommandBuffer commands, Recorder*) { recordToGeneral(commands, created.image); });
        } catch (...) {
            destroy(created);
            throw;
        }
        return created;
    }

    void destroy(const Allocation& allocation) noexcept {
        if (allocation.view) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, allocation.view, nullptr);
        if (allocation.image) context.Function<PFN_vkDestroyImage>("vkDestroyImage")(context.device, allocation.image, nullptr);
        if (allocation.memory) MemoryAccounting::Free(context, allocation.memory);
    }

    void recordToGeneral(VkCommandBuffer commands, VkImage destination, VkPipelineStageFlags destinationStage = VK_PIPELINE_STAGE_TRANSFER_BIT, VkAccessFlags destinationAccess = VK_ACCESS_TRANSFER_WRITE_BIT) {
        VkImageMemoryBarrier toGeneral{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        toGeneral.dstAccessMask = destinationAccess;
        toGeneral.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        toGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        toGeneral.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toGeneral.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toGeneral.image = destination;
        toGeneral.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        context.Resolved(&DeviceFunctions::cmdPipelineBarrier, "vkCmdPipelineBarrier")(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, destinationStage, 0, 0, nullptr, 0, nullptr, 1, &toGeneral);
    }

    void makeStorable(Recorder& recorder) {
        if ((usage & VK_IMAGE_USAGE_STORAGE_BIT) != 0) return;
        recorder.KeepBytes(this, chargedBytes);
        const auto storable = allocate(usage | VK_IMAGE_USAGE_STORAGE_BIT, storageFlags);
        const auto source = image;
        recordToGeneral(recorder.Commands(PassBreak::Copy), storable.image);
        RecordMemoryBarrier(context, recorder.Commands(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        VkImageCopy region{};
        region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.dstSubresource = region.srcSubresource;
        region.extent = {target.extent.width, target.extent.height, 1};
        context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage")(recorder.Commands(), source, VK_IMAGE_LAYOUT_GENERAL, storable.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
        RecordMemoryBarrier(context, recorder.Commands(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        Recorder::CountBarriers(Recorder::CommandClass::Draw, 3);
        for (auto& [key, texture] : textures) retiredTextures.push_back(std::move(texture));
        textures.clear();
        retired.push_back({VK_NULL_HANDLE, VK_NULL_HANDLE, std::exchange(twinView, VK_NULL_HANDLE)});
        retired.push_back({image, memory, view});
        image = storable.image;
        memory = storable.memory;
        view = storable.view;
        usage |= VK_IMAGE_USAGE_STORAGE_BIT;
        allocationBytes += storable.bytes;
        Keep();
    }

    std::shared_ptr<Texture> FmaskSampled(const GuestTextureResource& resource, VkComponentMapping components) {
        const auto snapshot = fmaskSnapshotResource(resource);
        Require(nativeFmaskSamples(target.samples) && target.dccAddress != 0u && fmaskRange.has_value(), "native FMASK sampling requires a tracked two- or eight-fragment DCC target");
        Require(resource.format == fmaskElementFormat(target.samples), "native FMASK format does not match its resident target's sample count");
        Require(target.tileMode == ColorTileMode::RenderTarget && target.depth == 1u && target.depthSlice == 0u && target.layers == 1u && target.arrayLastSlice == 0u && target.arraySlice == 0u && target.mip == 0u && target.mipCount == 1u, "native FMASK target layout is not implemented");
        Require(target.fmaskAddress == resource.baseAddress && target.fmaskPipeBankXor == resource.pipeBankXor && target.cmaskAddress == resource.fmaskCmaskAddress, "native FMASK descriptor does not match its resident target");
        Require(target.extent.width == resource.width && target.extent.height == resource.height && resource.baseArray == 0u && resource.depthOrLastArray == 0u, "native FMASK extent or subresource does not match its resident target");
        auto* recorder = Recorder::Active();
        Require(recorder != nullptr && recorder->Device() == context.device && !Recorder::InCompletion(), "native FMASK sampling requires its device's active recorder outside completion");
        ApplyFastClear(target);
        Keep();
        const std::array<std::uint32_t, 5> key{static_cast<std::uint32_t>(components.r), static_cast<std::uint32_t>(components.g), static_cast<std::uint32_t>(components.b), static_cast<std::uint32_t>(components.a), static_cast<std::uint32_t>(resource.dimension)};
        auto& texture = fmaskTextures[key];
        if (texture == nullptr) {
            const auto geometry = DescribeSurface(snapshot);
            std::vector<std::byte> bytes(geometry.guestBytes);
            const std::uint32_t stored = target.samples == 2u ? 0x02u : 0x76543210u;
            for (std::size_t offset = 0; offset < bytes.size(); offset += sizeof(stored)) std::memcpy(bytes.data() + offset, &stored, sizeof(stored));
            texture = std::make_unique<Texture>(context, *context.detiler, snapshot, components, bytes);
        }
        return {shared_from_this(), texture.get()};
    }

    void ChargeRetired(Recorder& recorder) {
        if (recorder.Device() != context.device) return;
        if (recorder.Recording()) recorder.KeepBytes(this, chargedBytes);
        recorder.CountRetainedBytes(this, chargedBytes);
    }

    void Keep() {
        if (auto* recorder = Recorder::Active(); recorder != nullptr && recorder->Device() == context.device) {
            recorder->Keep(shared_from_this());
            const auto bytes = static_cast<std::size_t>(allocationBytes) + guestColorBaseline.size();
            if (!active->load(std::memory_order_acquire) || chargedBytes != bytes) {
                recorder->KeepBytes(this, bytes);
                chargedBytes = bytes;
            }
        }
    }

    void RequireDccLayout(const ColorTarget& use) const {
        if (dccRanges.empty()) {
            Require(use.dccAddress == 0, "adding DCC to a resident multisampled color target is not implemented");
            return;
        }
        Require(metadataValid->load(std::memory_order_acquire), "multisampled DCC metadata was released while its color target remains resident");
        static_cast<void>(MultisampledDccBytes(use));
        Require(use.address == target.address && use.dccAddress == target.dccAddress && use.dccControl == target.dccControl && use.dccAlphaOnMsb == target.dccAlphaOnMsb && use.dccPipeAligned == target.dccPipeAligned && use.cmaskAddress == target.cmaskAddress && use.cmaskBytes == target.cmaskBytes && use.tileMode == target.tileMode && use.elementBytes == target.elementBytes && use.pipeBankXor == target.pipeBankXor, "multisampled DCC target layout or metadata changed");
    }

    bool ApplyFastClear(const ColorTarget& use, std::span<const std::pair<std::uint64_t, std::uint64_t>> kept = {}) {
        RequireDccLayout(use);
        VkClearColorValue clear{};
        const bool refilled = absorbDccFill(use, clear);
        checkDccCurrent(use, refilled);
        if (!refilled && !TakeMultisampledClear(cmask, colorFill, use, clear, kept)) return false;
        Keep();
        recordCommands(context, [&](VkCommandBuffer commands, Recorder* recorder) {
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
            const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            context.Resolved(&DeviceFunctions::cmdClearColorImage, "vkCmdClearColorImage")(commands, image, VK_IMAGE_LAYOUT_GENERAL, &clear, 1, &range);
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
            if (recorder != nullptr) Recorder::CountBarriers(Recorder::CommandClass::Draw, 2);
        });
        cleared = clear;
        drawn = false;
        ++contents;
        return true;
    }

    void Recreate(const ColorTarget& use) {
        SettleStorageWrites();
        target = use;
        cmask = MultisampledCmask(use.cmaskAddress, use.cmaskBytes);
        colorFill = MultisampledColorFill(use);
        fromTexture = false;
        dccRanges.clear();
        dccCopies.clear();
        fmaskRange.reset();
        fmaskCopy = {};
        metadataValid = std::make_shared<std::atomic<bool>>(true);
        const auto initial = initialDccClear(use, true);
        cleared = initial;
        drawn = false;
        ++contents;
        recordCommands(context, [&](VkCommandBuffer commands, Recorder* recorder) {
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
            const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            context.Resolved(&DeviceFunctions::cmdClearColorImage, "vkCmdClearColorImage")(commands, image, VK_IMAGE_LAYOUT_GENERAL, &initial, 1, &range);
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
            if (recorder != nullptr) Recorder::CountBarriers(Recorder::CommandClass::Draw, 2);
        });
    }

    void SettleStorageWrites() {
        if (!storageWritten) return;
        storageWritten = false;
        recordCommands(context, [&](VkCommandBuffer commands, Recorder* recorder) {
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
            if (recorder != nullptr) Recorder::CountBarriers(Recorder::CommandClass::Draw, 1);
        });
    }

    VkImageView Storage(VkFormat format, bool uintStorage) {
        Require(storageFormat != VK_FORMAT_UNDEFINED, "the device cannot write the multisampled color target's format as a storage image at its sample count");
        Require(format == storageFormat, "a storage image access to a multisampled color target in another format than the target's storage form is not implemented");
        Require(cmask.Refusal().empty(), cmask.Refusal());
        Require(htileRefusal.empty(), htileRefusal);
        Require(cmask.Keys() != DccKeys::Clear0000, "a storage image access to a multisampled color target whose CMASK fast clear no draw has applied is not implemented");
        auto* recording = Recorder::Active();
        Require(recording != nullptr && recording->Device() == context.device, "a multisampled color target is only written by recorded dispatches on its device");
        Keep();
        makeStorable(*recording);
        ApplyFastClear(target);
        const auto uintFormat = uintStorage ? uintStorageViewFormat(storageFormat) : VK_FORMAT_UNDEFINED;
        const bool useUintStorage = uintStorage && uintFormat != VK_FORMAT_UNDEFINED;
        auto& selectedView = useUintStorage ? uintStorageView : storageView;
        if (selectedView == VK_NULL_HANDLE) {
            VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            viewInfo.image = image;
            viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
            viewInfo.format = useUintStorage ? uintFormat : storageFormat;
            viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            VkImageViewUsageCreateInfo viewUsage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
            if (useUintStorage) {
                viewUsage.usage = VK_IMAGE_USAGE_STORAGE_BIT;
                viewInfo.pNext = &viewUsage;
            }
            Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &selectedView), "vkCreateImageView multisampled target storage");
        }
        recordCommands(context, [&](VkCommandBuffer commands, Recorder* recorder) {
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
            if (recorder != nullptr) Recorder::CountBarriers(Recorder::CommandClass::Draw, 1);
        });
        storageWritten = true;
        drawn = true;
        ++contents;
        return selectedView;
    }

    bool Storable() const {
        return (usage & VK_IMAGE_USAGE_STORAGE_BIT) != 0;
    }

    VkImageView OrderView() {
        Require(orderFormat != VK_FORMAT_UNDEFINED, "the multisampled color target has no storage view to put its samples in the guest's order");
        if (orderView != VK_NULL_HANDLE) return orderView;
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = orderFormat;
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageViewUsageCreateInfo viewUsage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
        viewUsage.usage = VK_IMAGE_USAGE_STORAGE_BIT;
        viewInfo.pNext = &viewUsage;
        Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &orderView), "vkCreateImageView multisampled target storage");
        return orderView;
    }

    std::vector<std::byte> ReadSamples(std::span<const std::pair<std::uint64_t, std::uint64_t>> kept = {}) {
        Require(context.detiler != nullptr, "multisample color sample readback requires a texture detiler");
        Require(target.samples == 2u || target.samples == 4u || target.samples == 8u, "unsupported multisample color readback fragment count");
        Require(target.eqaaFragments == 0u && singleSliceAtBase(target), "multisample color readback of EQAA, arrays, volumes or mips is not implemented");
        auto& recorder = readbackRecorder();
        Require(cmask.Refusal().empty(), cmask.Refusal());
        Require(cmask.Keys() != DccKeys::Clear0000, "reading a multisampled color target whose CMASK fast clear no draw has applied is not implemented");
        Require(FindGuestColorTargetFormat(target.format, target.elementBytes).has_value(), "multisample color readback source format or element size is unsupported");
        const auto format = TextureDetiler::ImageElementFormat(target.elementBytes);
        constexpr auto readUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        constexpr auto readFlags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
        const auto checkSupport = [&](VkFormat imageFormat, VkImageUsageFlags imageUsage, VkImageCreateFlags flags) {
            VkImageFormatProperties supported{};
            Check(context.imageFormatProperties(context.physical, imageFormat, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, imageUsage, flags, &supported), "vkGetPhysicalDeviceImageFormatProperties multisample color readback");
            Require((supported.sampleCounts & target.samples) != 0 && target.extent.width <= supported.maxExtent.width && target.extent.height <= supported.maxExtent.height && supported.maxArrayLayers != 0, "multisample color readback exceeds device image limits");
        };
        checkSupport(format, VK_IMAGE_USAGE_SAMPLED_BIT, 0u);
        checkSupport(target.format, readUsage, readFlags);
        const auto elements = static_cast<std::uint64_t>(target.extent.width) * target.extent.height * target.samples;
        Require(elements != 0 && elements <= std::numeric_limits<std::uint32_t>::max(), "multisample color readback element count is unsupported");
        const auto bytes = elements * target.elementBytes;
        const auto alignedBytes = (bytes + 3u) & ~std::uint64_t{3};
        Require(alignedBytes <= std::numeric_limits<std::size_t>::max(), "multisample color readback exceeds host address space");
        const auto alignment = std::max<VkDeviceSize>({4u, target.elementBytes, context.limits.minStorageBufferOffsetAlignment});
        const auto stride = context.limits.maxStorageBufferRange / alignment * alignment;
        Require(stride != 0, "multisample color readback storage range cannot hold an aligned element");
        recorder.Sync();
        Require(active->load(std::memory_order_acquire), "multisampled color target was retired before sample readback");
        SettleStorageWrites();
        ApplyFastClear(target, kept);
        recorder.Sync();
        Require(active->load(std::memory_order_acquire), "multisampled color target was retired during sample readback");
        RequireDccLayout(target);
        checkDccCurrent(target, false);
        const auto snapshot = allocate(readUsage, readFlags, format);
        try {
            DeviceBuffer samples(context, static_cast<std::size_t>(alignedBytes), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
            Buffer staging(context, static_cast<std::size_t>(alignedBytes), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
            context.detiler->BeginBatch();
            CommandBatch batch(context);
            const auto commands = batch.Handle();
            recordToGeneral(commands, snapshot.image);
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            VkImageCopy region{};
            region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.dstSubresource = region.srcSubresource;
            region.extent = {target.extent.width, target.extent.height, 1};
            context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage")(commands, image, VK_IMAGE_LAYOUT_GENERAL, snapshot.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
            for (VkDeviceSize offset = 0; offset < bytes; offset += stride) {
                const auto count = std::min<VkDeviceSize>(stride, bytes - offset);
                context.detiler->DispatchMultisampleReadback(commands, format, samples.Handle(), offset, (count + 3u) & ~VkDeviceSize{3}, snapshot.view, target.extent.width, target.extent.height, 1u, target.samples, static_cast<std::uint32_t>(offset / target.elementBytes), static_cast<std::uint32_t>(count / target.elementBytes));
            }
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            CopyBuffer(context, commands, samples.Handle(), 0u, staging.Handle(), 0u, alignedBytes);
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
            batch.SubmitAndWait();
            staging.Invalidate();
            std::vector<std::byte> result(static_cast<std::size_t>(bytes));
            std::memcpy(result.data(), staging.Bytes().data(), result.size());
            destroy(snapshot);
            return result;
        } catch (...) {
            destroy(snapshot);
            throw;
        }
    }

    void NoteFill(std::uint64_t address, std::size_t bytes, std::uint32_t pattern) {
        colorFill.NoteFill(address, bytes, pattern);
        if (address > target.address) return;
        const auto offset = target.address - address;
        const auto colorBytes = MultisampledColorBytes(target);
        if (colorBytes != 0 && offset <= bytes && colorBytes <= bytes - offset) paddingFill = pattern;
    }

    bool CanPublishColor() const {
        return target.tileMode == ColorTileMode::RenderTarget && target.dccAddress == 0u && target.cmaskAddress == 0u && !target.fmaskCompression && !guestColorBaseline.empty();
    }

    MultisampleColorSnapshot ColorSnapshot(const std::vector<std::pair<std::uint64_t, std::uint64_t>>& kept = {}) {
        Require(target.tileMode == ColorTileMode::RenderTarget && target.dccAddress == 0 && target.cmaskAddress == 0 && !target.fmaskCompression, "guest color snapshots with unsupported tiling or multisample metadata are not implemented");
        Require(!guestColorBaseline.empty(), "guest color snapshot has no initial footprint");
        readbackRecorder().Sync();
        Require(active->load(std::memory_order_acquire), "multisampled color target was retired before guest color snapshot");
        auto original = currentGuestColor(kept);
        const auto samples = ReadSamples(kept);
        Require(currentGuestColor(kept) == original, "guest color changed during native multisample snapshot");
        auto current = original;
        if (paddingFill) {
            for (std::size_t offset = 0; offset < current.size(); offset += sizeof(*paddingFill)) std::memcpy(current.data() + offset, &*paddingFill, sizeof(*paddingFill));
        }
        const MultisampleTextureLayout layout(TextureTileMode::kR64KBX, target.elementBytes, target.samples, target.extent.width, target.extent.height, 1u, target.pipeBankXor);
        Require(layout.Bytes() == current.size(), "guest color snapshot layout and footprint differ");
        layout.Tile(samples, current);
        keepStored(kept, original, current);
        return {std::move(original), std::move(current), kept};
    }

    void PublishColorSnapshot(const MultisampleColorSnapshot& snapshot) {
        Require(snapshot.original.size() == guestColorBaseline.size() && snapshot.current.size() == guestColorBaseline.size() && !guestColorBaseline.empty(), "guest color publication snapshot sizes differ");
        const auto bytes = snapshot.current.size();
        Require(bytes <= std::numeric_limits<std::uint64_t>::max() - target.address, "guest color publication range overflows");
        const auto end = target.address + bytes;
        const auto leases = pinGuestColor(true);
        GuestMemory::CheckRange(reinterpret_cast<const void*>(target.address), bytes, 1u, true);
        Require(!Recorder::SnapshotWriteOverlaps(target.address, bytes), "pending guest writes overlap native color publication");
        const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> ranges{{{target.address, end}}};
        Require(!StorageTexture::AnyPendingInside(ranges), "pending storage image results overlap native color publication");
        const auto used = use->writes.load(std::memory_order_acquire);
        Require(used == 0 || !GuestMemory::Watched(target.address, bytes) || (GuestMemory::UnchangedSinceCollected(target.address, bytes, used) && (snapshot.kept.empty() ? !GuestMemory::StoredOver(target.address, bytes, used) : GuestMemory::DriverStoredRanges_nid_no_patch(target.address, static_cast<std::size_t>(guardedColorBytes(target)), used) == snapshot.kept)), "guest color was written before native multisample publication");
        GuestMemory::StoreOwnBytes(target.address, bytes, [&] {
            Require(active->load(std::memory_order_acquire), "multisampled color target was retired before publication");
            Require(GuestMemory::CompareMapped(target.address, snapshot.original) == GuestMemory::Compare::Equal, "guest color changed before native multisample publication");
            auto* destination = reinterpret_cast<std::byte*>(target.address);
            for (std::size_t offset = 0; offset < bytes;) {
                if (snapshot.current[offset] == snapshot.original[offset]) {
                    ++offset;
                    continue;
                }
                const auto first = offset++;
                while (offset < bytes && snapshot.current[offset] != snapshot.original[offset]) ++offset;
                std::memcpy(destination + first, snapshot.current.data() + first, offset - first);
            }
        });
        active->store(false, std::memory_order_release);
    }

    void NoteMetadataFill(std::uint64_t fillAddress, std::size_t fillBytes, std::uint32_t pattern) {
        const auto note = [&](std::uint64_t address, std::uint64_t bytes, std::optional<std::uint32_t>& filled) {
            if (address == 0 || fillAddress >= address + bytes || address >= fillAddress + fillBytes) return;
            filled = fillAddress <= address && fillAddress + fillBytes >= address + bytes ? std::optional<std::uint32_t>(pattern) : std::nullopt;
        };
        note(target.dccAddress, MultisampledDccBytes(target), dccFill);
        note(target.cmaskAddress, target.cmaskBytes, cmaskFill);
    }

    std::shared_ptr<Texture> Sampled(VkComponentMapping components, VkImageViewType viewType = VK_IMAGE_VIEW_TYPE_2D) {
        Require(sampleable, "the device cannot sample the multisampled color target's format at its sample count");
        Require(cmask.Refusal().empty(), cmask.Refusal());
        Require(htileRefusal.empty(), htileRefusal);
        Require(cmask.Keys() != DccKeys::Clear0000, "sampling a multisampled color target whose CMASK fast clear no draw has applied is not implemented");
        auto* recording = Recorder::Active();
        Require(recording != nullptr && recording->Device() == context.device, "a multisampled color target is only sampled by recorded draws and dispatches on its device");
        Keep();
        SettleStorageWrites();
        ApplyFastClear(target);
        recordCommands(context, [&](VkCommandBuffer commands, Recorder*) {
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
            Recorder::CountBarriers(Recorder::CommandClass::Draw, 1);
        });
        const std::array<std::uint32_t, 5> key{static_cast<std::uint32_t>(components.r), static_cast<std::uint32_t>(components.g), static_cast<std::uint32_t>(components.b), static_cast<std::uint32_t>(components.a), static_cast<std::uint32_t>(viewType)};
        auto& texture = textures[key];
        if (texture == nullptr) texture = std::make_shared<Texture>(context, image, target.format, VK_IMAGE_ASPECT_COLOR_BIT, components, viewType, 0, std::shared_ptr<OwnedImage>{}, VK_IMAGE_USAGE_SAMPLED_BIT);
        return {shared_from_this(), texture.get()};
    }

    bool Reinterpretable(VkFormat format) {
        if (format == VK_FORMAT_UNDEFINED || !sampleable) return false;
        const auto known = reinterpretable.find(format);
        if (known != reinterpretable.end()) return known->second;
        VkImageFormatProperties supported{};
        const bool accepted = context.imageFormatProperties(context.physical, format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0, &supported) == VK_SUCCESS && (supported.sampleCounts & static_cast<VkSampleCountFlagBits>(target.samples)) != 0;
        reinterpretable.emplace(format, accepted);
        return accepted;
    }

    std::shared_ptr<Texture> SampledAs(VkFormat format, VkComponentMapping components, VkImageViewType viewType) {
        const auto source = Sampled({}, viewType);
        auto& copy = reinterpretCopies[format];
        if (copy.allocation.image == VK_NULL_HANDLE) copy.allocation = allocateReinterpret(format);
        recordCommands(context, [&](VkCommandBuffer commands, Recorder* recorder) {
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
            VkImageCopy region{};
            region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.dstSubresource = region.srcSubresource;
            region.extent = {target.extent.width, target.extent.height, 1};
            context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage")(commands, image, source->Layout(), copy.allocation.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
            if (recorder != nullptr) Recorder::CountBarriers(Recorder::CommandClass::Draw, 2);
        });
        const std::array<std::uint32_t, 5> key{static_cast<std::uint32_t>(components.r), static_cast<std::uint32_t>(components.g), static_cast<std::uint32_t>(components.b), static_cast<std::uint32_t>(components.a), static_cast<std::uint32_t>(viewType)};
        auto& texture = copy.textures[key];
        if (texture == nullptr) {
            texture = std::make_shared<Texture>(context, copy.allocation.image, format, VK_IMAGE_ASPECT_COLOR_BIT, components, viewType);
            texture->MarkRefreshedPerUse();
        }
        return {shared_from_this(), texture.get()};
    }

    std::shared_ptr<Texture> FirstSample(VkComponentMapping components) {
        const auto source = Sampled({});
        if (firstSampleCopy == nullptr) firstSampleCopy = std::make_unique<FirstSampleCopy>(context, target.format, target.extent);
        firstSampleCopy->Record(*Recorder::Active(), source->View(), source->Layout());
        const std::array<std::uint32_t, 4> key{static_cast<std::uint32_t>(components.r), static_cast<std::uint32_t>(components.g), static_cast<std::uint32_t>(components.b), static_cast<std::uint32_t>(components.a)};
        auto& texture = firstSampleTextures[key];
        if (texture == nullptr) {
            texture = std::make_shared<Texture>(context, firstSampleCopy->Image(), target.format, VK_IMAGE_ASPECT_COLOR_BIT, components);
            texture->MarkRefreshedPerUse();
        }
        return {shared_from_this(), texture.get()};
    }

    FirstSampleCopy& PackedResolve(PackedAverage average) {
        Require(sampleable, "the device cannot sample the multisampled packed color target a CB resolve averages");
        auto& resolve = packedResolves[static_cast<std::size_t>(average)];
        if (resolve == nullptr) resolve = std::make_unique<FirstSampleCopy>(context, target.format, target.extent, average);
        return *resolve;
    }

    const Allocation& ResolveCopy(VkFormat format) {
        auto& copy = resolveCopies[format];
        if (copy.image != VK_NULL_HANDLE) return copy;
        Allocation created;
        try {
            VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            info.imageType = VK_IMAGE_TYPE_2D;
            info.format = format;
            info.extent = {target.extent.width, target.extent.height, 1};
            info.mipLevels = 1;
            info.arrayLayers = 1;
            info.samples = VK_SAMPLE_COUNT_1_BIT;
            info.tiling = VK_IMAGE_TILING_OPTIMAL;
            info.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
            info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &created.image), "vkCreateImage multisampled resolve copy");
            VkMemoryRequirements requirements{};
            context.Function<PFN_vkGetImageMemoryRequirements>("vkGetImageMemoryRequirements")(context.device, created.image, &requirements);
            VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            allocation.allocationSize = requirements.size;
            created.bytes = requirements.size;
            allocation.memoryTypeIndex = context.MemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            created.memory = AllocateImageMemory(context, allocation, requirements.memoryTypeBits, "vkAllocateMemory multisampled resolve copy");
            Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, created.image, created.memory, 0), "vkBindImageMemory multisampled resolve copy");
            VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            viewInfo.image = created.image;
            viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
            viewInfo.format = format;
            viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &created.view), "vkCreateImageView multisampled resolve copy");
            recordCommands(context, [&](VkCommandBuffer commands, Recorder*) { recordToGeneral(commands, created.image, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT); });
        } catch (...) {
            destroy(created);
            throw;
        }
        copy = created;
        return copy;
    }

    VkImageView View(VkFormat format) {
        if (format == target.format) return view;
        Require(twinFormat != VK_FORMAT_UNDEFINED && format == twinFormat, "a multisampled color target is only viewed in its own format or its sRGB twin");
        if (twinView == VK_NULL_HANDLE) {
            VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            viewInfo.image = image;
            viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
            viewInfo.format = twinFormat;
            viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            VkImageViewUsageCreateInfo viewUsage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
            viewUsage.usage = twinViewUsage;
            viewInfo.pNext = &viewUsage;
            Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &viewInfo, nullptr, &twinView), "vkCreateImageView multisampled target twin");
        }
        return twinView;
    }

    bool TakesRegisterState(const ColorTarget& use) const {
        return fromTexture && !drawn && !storageWritten && dccRanges.size() == 2 && use.address == target.address && use.dccAddress == target.dccAddress && use.dccAlphaOnMsb == target.dccAlphaOnMsb && use.dccPipeAligned == target.dccPipeAligned && use.tileMode == target.tileMode && use.elementBytes == target.elementBytes && use.pipeBankXor == target.pipeBankXor && (use.dccControl != target.dccControl || use.cmaskAddress != target.cmaskAddress || use.cmaskBytes != target.cmaskBytes);
    }

    void CheckTextureImport() const {
        Require(metadataValid->load(std::memory_order_acquire), "multisampled DCC metadata was released while its color target remains resident");
        const auto keys = dccFill ? LandedUniformMetadataByte(dccRanges[1].address, dccRanges[1].bytes) : std::nullopt;
        checkDccWrites(keys && *dccFill == *keys * 0x01010101u ? std::size_t{1} : dccRanges.size());
    }

    bool Serves(const ColorTarget& use) const {
        if (use.format == target.format) return sameTarget(target, use);
        auto twin = use;
        twin.format = target.format;
        return twinFormat != VK_FORMAT_UNDEFINED && use.format == twinFormat && sameTarget(target, twin);
    }

    VkRenderPass ResolvePass(VkFormat format) {
        auto& resolvePass = resolvePasses[format];
        if (resolvePass != VK_NULL_HANDLE) return resolvePass;
        std::array<VkAttachmentDescription, 2> attachments{};
        attachments[0].format = format;
        attachments[0].samples = static_cast<VkSampleCountFlagBits>(target.samples);
        attachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        attachments[1].format = format;
        attachments[1].samples = VK_SAMPLE_COUNT_1_BIT;
        attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        for (auto& attachment : attachments) {
            attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            attachment.initialLayout = VK_IMAGE_LAYOUT_GENERAL;
            attachment.finalLayout = VK_IMAGE_LAYOUT_GENERAL;
        }
        const VkAttachmentReference color{0, VK_IMAGE_LAYOUT_GENERAL};
        const VkAttachmentReference resolve{1, VK_IMAGE_LAYOUT_GENERAL};
        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &color;
        subpass.pResolveAttachments = &resolve;
        VkRenderPassCreateInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        info.attachmentCount = static_cast<std::uint32_t>(attachments.size());
        info.pAttachments = attachments.data();
        info.subpassCount = 1;
        info.pSubpasses = &subpass;
        Check(context.Function<PFN_vkCreateRenderPass>("vkCreateRenderPass")(context.device, &info, nullptr, &resolvePass), "vkCreateRenderPass resolve");
        return resolvePass;
    }

    Context context;
    std::shared_ptr<std::atomic<bool>> active = std::make_shared<std::atomic<bool>>(true);
    std::shared_ptr<TargetUse> use = std::make_shared<TargetUse>();
    std::shared_ptr<std::atomic<bool>> metadataValid;
    ColorTarget target;
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    std::map<VkFormat, VkRenderPass> resolvePasses;
    MultisampledCmask cmask;
    MultisampledColorFill colorFill;
    bool fromTexture = false;
    VkFormat orderFormat = VK_FORMAT_UNDEFINED;
    VkImageView orderView = VK_NULL_HANDLE;
    std::uint64_t htileAddress = 0;
    std::uint64_t htileBytes = 0;
    std::string htileRefusal;
    std::optional<VkClearColorValue> cleared;
    bool drawn = false;
    std::uint64_t contents = 0;

    void SaveDccBeforeUnwatch(std::uint64_t address, std::size_t bytes) {
        if (!active->load(std::memory_order_acquire) || !metadataValid || !metadataValid->load(std::memory_order_acquire) || dccRanges.empty() || !GuestMemory::UnwatchWritesProven()) return;
        const auto lease = GuestAllocations::GuestAllocationsAcquireRegistered_nid_postfix();
        const auto save = [&](const GuestMemory::UnchangedQuery& range, DccCopy& saved) {
            if (saved.compared || address >= range.address + range.bytes || range.address >= address + bytes) return;
            auto mapped = range.address;
            for (const auto& held : lease) {
                if (held->address > mapped) break;
                if (held->readable && mapped < held->address + held->bytes) mapped = std::min<std::uint64_t>(range.address + range.bytes, held->address + held->bytes);
                if (mapped == range.address + range.bytes) break;
            }
            if (mapped != range.address + range.bytes) return;
            const auto unchanged = [&] {
                GuestMemory::CollectWritesUncached(range.address, range.bytes);
                return GuestMemory::UnchangedSince(range.address, range.bytes, range.generation);
            };
            if (!unchanged()) return;
            if (auto* recorder = Recorder::Active(); recorder != nullptr && recorder->PendingWriteOverlaps(range.address, range.bytes)) return;
            const auto stamp = GuestMemory::NewestStamp(range.address, range.bytes);
            std::vector<std::byte> copy(range.bytes);
            if (GuestMemory::CopyMapped(range.address, copy) != GuestMemory::Compare::Equal) return;
            if (const auto hook = dccCopyHookForTest.load(std::memory_order_acquire)) hook();
            if (!unchanged() || !active->load(std::memory_order_acquire) || !metadataValid->load(std::memory_order_acquire) || GuestMemory::NewestStamp(range.address, range.bytes) != stamp) return;
            saved = {true, std::move(copy), stamp, {}};
        };
        for (std::size_t index = 0; index < dccRanges.size(); ++index) save(dccRanges[index], dccCopies[index]);
        if (fmaskRange) save(*fmaskRange, fmaskCopy);
    }

    MultisampleColorAlias Alias(std::uint64_t begin, std::uint64_t end) const {
        MultisampleColorAlias alias{target.address, guardedColorBytes(target), target.format, target.samples};
        alias.active = active;
        alias.contents = contents;
        const auto first = std::max(begin, alias.address), last = std::min(end, alias.address + alias.bytes);
        alias.fills = colorFill.NotedOver(first, last);
        alias.unlikeFills = colorFill.UnlikeOver(first, last);
        alias.stored = colorFill.StoredOver(first, last);
        alias.drawn = drawn;
        const auto newest = [&](MultisampleColorContent content, std::optional<VkClearColorValue> value) {
            alias.newest = content;
            alias.value = value;
            alias.byte = value ? texelByte(target.format, *value) : std::nullopt;
            return alias;
        };
        if (!cmask.Refusal().empty() || colorFill.MixedOver(first, last) || !htileRefusal.empty() || dccFill || cmaskFill) return newest(MultisampleColorContent::Unknown, std::nullopt);
        if (cmask.Keys() == DccKeys::Clear0000) {
            try {
                return newest(MultisampleColorContent::FastClear, fastClearColor(target));
            } catch (const std::exception&) {
                return newest(MultisampleColorContent::Unknown, std::nullopt);
            }
        }
        if (const auto fill = colorFill.Pending()) {
            VkClearColorValue clear{};
            alias.filledBytes = MultisampledColorBytes(target);
            return MultisampledFillClearColor(target, *fill, clear) ? newest(MultisampleColorContent::Fill, clear) : newest(MultisampleColorContent::Unknown, std::nullopt);
        }
        if (drawn) return newest(MultisampleColorContent::Drawn, std::nullopt);
        return newest(cleared ? MultisampleColorContent::Clear : MultisampleColorContent::Unknown, cleared);
    }

private:
    bool sampleable = false;
    VkImageUsageFlags usage = 0;
    VkFormat storageFormat = VK_FORMAT_UNDEFINED;
    VkImageCreateFlags storageFlags = 0;
    VkFormat twinFormat = VK_FORMAT_UNDEFINED;
    VkImageView twinView = VK_NULL_HANDLE;
    std::vector<Allocation> retired;
    VkImageView storageView = VK_NULL_HANDLE;
    VkImageView uintStorageView = VK_NULL_HANDLE;
    bool storageWritten = false;
    VkDeviceSize allocationBytes = 0;
    std::size_t chargedBytes = 0;
    std::optional<GuestMemory::UnchangedQuery> fmaskRange;
    std::map<std::array<std::uint32_t, 5>, std::unique_ptr<Texture>> fmaskTextures;
    std::map<std::array<std::uint32_t, 5>, std::shared_ptr<Texture>> textures;
    std::vector<std::shared_ptr<Texture>> retiredTextures;
    std::unique_ptr<FirstSampleCopy> firstSampleCopy;
    std::array<std::unique_ptr<FirstSampleCopy>, 4> packedResolves;
    std::map<std::array<std::uint32_t, 4>, std::shared_ptr<Texture>> firstSampleTextures;
    struct ReinterpretCopy {
        Allocation allocation;
        std::map<std::array<std::uint32_t, 5>, std::shared_ptr<Texture>> textures;
    };
    std::map<VkFormat, ReinterpretCopy> reinterpretCopies;
    std::map<VkFormat, Allocation> resolveCopies;
    std::map<VkFormat, bool> reinterpretable;
    std::vector<GuestMemory::UnchangedQuery> dccRanges;
    struct DccCopy {
        bool compared = false;
        std::vector<std::byte> bytes;
        std::uint64_t stamp = 0;
        std::array<std::uint64_t, 2> checked{};
    };
    mutable std::vector<DccCopy> dccCopies;
    mutable DccCopy fmaskCopy;
    mutable std::vector<GuestMemory::GpuUseObservation> dccObservations;
    mutable GuestMemory::GpuUseObservation fmaskObservation;
    std::optional<std::uint32_t> dccFill;
    std::optional<std::uint32_t> cmaskFill;

    bool compared(std::size_t index) const {
        return index < dccCopies.size() && dccCopies[index].compared;
    }

    static DccCopy comparedCopy(const GuestMemory::UnchangedQuery& range, std::vector<std::byte> bytes) {
        return {true, std::move(bytes), GuestMemory::NewestStamp(range.address, range.bytes), {}};
    }

    static bool copyCurrent(const GuestMemory::UnchangedQuery& range, DccCopy& copy) {
        const auto stamp = GuestMemory::NewestStamp(range.address, range.bytes);
        if (stamp != copy.stamp && !GuestMemory::OnlyRewatchedSince(range.address, range.bytes, copy.stamp)) return false;
        const auto epoch = GuestMemory::CollectEpoch();
        const std::array<std::uint64_t, 2> seen{epoch, GuestMemory::ForgetSerial()};
        if (stamp == copy.stamp && epoch != 0 && (seen[1] & 1u) == 0 && copy.checked == seen) return true;
        if (!GuestMemory::EqualsCommittedUnsynced(range.address, copy.bytes)) return false;
        copy.stamp = stamp;
        copy.checked = seen;
        return true;
    }

    bool absorbDccFill(const ColorTarget& use, VkClearColorValue& clear) {
        const auto dcc = std::exchange(dccFill, std::nullopt);
        const auto cmaskPattern = std::exchange(cmaskFill, std::nullopt);
        if (dccRanges.size() < 2 || !dcc || use.dccAddress != target.dccAddress || use.cmaskAddress != target.cmaskAddress || use.cmaskBytes != target.cmaskBytes) return false;
        const auto keys = LandedUniformMetadataByte(dccRanges[1].address, dccRanges[1].bytes);
        if (!keys || *dcc != *keys * 0x01010101u) return false;
        std::uint8_t cmaskKeys = 0;
        if (dccRanges.size() > 2) {
            const auto& range = dccRanges[2];
            auto* recorder = Recorder::Active();
            const bool unchanged = compared(2) ? copyCurrent(range, dccCopies[2]) : GuestMemory::UnchangedSince(range.address, range.bytes, range.generation);
            const bool written = !unchanged || (recorder != nullptr && recorder->PendingWriteOverlaps(range.address, range.bytes));
            const auto landed = LandedUniformMetadataByte(range.address, range.bytes);
            if (!landed || (written && (!cmaskPattern || *cmaskPattern != *landed * 0x01010101u))) return false;
            cmaskKeys = *landed;
        }
        std::vector<GuestMemory::UnchangedQuery> metadata(dccRanges.begin() + 1, dccRanges.end());
        std::vector<bool> comparedMetadata(metadata.size(), false);
        for (std::size_t index = 0; index < metadata.size(); ++index) {
            auto& range = metadata[index];
            if (!GuestMemory::Watched(range.address, range.bytes)) {
                if (!compared(index + 1) && !ComparedHostImportCovers(context, range.address, range.bytes)) return false;
                comparedMetadata[index] = true;
                range.generation = 0;
                continue;
            }
            range.generation = collectBlocks(range.address, range.bytes);
            if (range.generation == 0) return false;
        }
        std::array<std::vector<std::byte>, 2> landedBytes{std::vector<std::byte>(dccRanges[1].bytes, std::byte{*keys}), std::vector<std::byte>(use.cmaskBytes, std::byte{cmaskKeys})};
        clear = MultisampledDccClear(use, landedBytes[0], landedBytes[1]);
        std::copy(metadata.begin(), metadata.end(), dccRanges.begin() + 1);
        dccCopies.resize(dccRanges.size());
        for (std::size_t index = 0; index < metadata.size(); ++index) dccCopies[index + 1] = comparedMetadata[index] ? comparedCopy(dccRanges[index + 1], std::move(landedBytes[index])) : DccCopy{};
        return true;
    }

    std::vector<std::byte> guestColorBaseline;
    std::optional<std::uint32_t> paddingFill;

    Recorder& readbackRecorder() const {
        Require(!Recorder::InCompletion(), "native color readback during a recorder completion is not implemented");
        auto* recorder = context.recorder != nullptr ? context.recorder : Recorder::Active();
        Require(recorder != nullptr && recorder->Device() == context.device, "multisample color sample readback requires a recorder for its device");
        const auto* recording = Recorder::Active();
        Require(recording == nullptr || recording->Device() != context.device || recording == recorder, "native color readback with another active recorder on the same device is not implemented");
        return *recorder;
    }

    GuestAllocations::Lease::Ranges pinGuestColor(bool writable) const {
        const auto bytes = guestColorBaseline.size();
        Require(bytes != 0u && bytes <= std::numeric_limits<std::uint64_t>::max() - target.address, "guest color mapping range overflows");
        const auto end = target.address + bytes;
        const auto available = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
        GuestAllocations::Lease::Ranges leases;
        auto cursor = target.address;
        for (const auto& range : available) {
            if (range->address > cursor) break;
            Require(range->bytes <= std::numeric_limits<std::uint64_t>::max() - range->address, "guest color mapping is invalid");
            const auto rangeEnd = range->address + range->bytes;
            if (rangeEnd <= cursor) continue;
            Require(!writable || range->HostWritable(), "guest color publication requires writable registered guest memory for its whole footprint");
            leases.push_back(range);
            cursor = std::min(end, rangeEnd);
            if (cursor == end) return leases;
        }
        Require(cursor == end, writable ? "guest color publication requires writable registered guest memory for its whole footprint" : "guest color snapshot requires readable registered guest memory for its whole footprint");
        return leases;
    }

    void keepStored(const std::vector<std::pair<std::uint64_t, std::uint64_t>>& kept, std::span<const std::byte> source, std::span<std::byte> destination) const {
        for (const auto& [first, stop] : kept) {
            const auto begin = std::max(first, target.address) - target.address;
            const auto end = std::min<std::uint64_t>(stop - target.address, destination.size());
            if (begin < end) std::memcpy(destination.data() + begin, source.data() + begin, static_cast<std::size_t>(end - begin));
        }
    }

    std::vector<std::byte> currentGuestColor(const std::vector<std::pair<std::uint64_t, std::uint64_t>>& kept = {}) const {
        const auto leases = pinGuestColor(false);
        const std::span guest(reinterpret_cast<const std::byte*>(target.address), guestColorBaseline.size());
        auto baseline = guestColorBaseline;
        keepStored(kept, guest, baseline);
        if (GuestMemory::CompareMapped(target.address, baseline) == GuestMemory::Compare::Equal) return baseline;
        if (paddingFill) {
            auto filled = guestColorBaseline;
            for (std::size_t offset = 0; offset < filled.size(); offset += sizeof(*paddingFill)) std::memcpy(filled.data() + offset, &*paddingFill, sizeof(*paddingFill));
            keepStored(kept, guest, filled);
            if (GuestMemory::CompareMapped(target.address, filled) == GuestMemory::Compare::Equal) return filled;
        }
        throw std::runtime_error("AGC graphics: guest color no longer matches its initial contents or a known full fill");
    }

    VkImageView uploadView = VK_NULL_HANDLE;

    std::shared_ptr<Buffer> guestSampleUpload(const ColorTarget& use) {
        Require(use.cmaskAddress == 0 && use.dccAddress == 0 && !use.fmaskCompression, "uploading multisampled guest color under compression metadata is not implemented");
        Require(singleSliceAtBase(use), "uploading multisampled guest color of arrays, volumes or mips is not implemented");
        Require(use.tileMode == ColorTileMode::RenderTarget || use.tileMode == ColorTileMode::Z64KBX, "non-uniform multisampled guest color tiling is not implemented");
        const MultisampleTextureLayout layout(use.tileMode == ColorTileMode::Z64KBX ? TextureTileMode::kZ64KBX : TextureTileMode::kR64KBX, use.elementBytes, use.samples, use.extent.width, use.extent.height, 1u, use.pipeBankXor);
        Require(layout.Bytes() == MultisampledColorBytes(use) && layout.Bytes() <= std::numeric_limits<std::size_t>::max(), "the multisampled guest color layout and footprint differ");
        Require(layout.LinearBytes() / use.elementBytes <= std::numeric_limits<std::uint32_t>::max(), "the multisampled guest color element count is unsupported");
        std::vector<std::byte> guest(static_cast<std::size_t>(layout.Bytes()));
        GuestMemory::Read(use.address, guest);
        auto upload = stageGuestSamples(context, layout, guest);
        guestColorBaseline = std::move(guest);
        return upload;
    }

    VkClearColorValue initialDccClear(const ColorTarget& use, bool hasRegisterClear) {
        if (use.dccAddress == 0) return {};
        const auto dccBytes = MultisampledDccBytes(use);
        Require((use.dccAddress & 4095u) == 0, "multisampled DCC metadata base alignment is not implemented");
        Require(use.cmaskAddress == 0 ? use.cmaskBytes == 0 : use.cmaskBytes == CmaskBytes(use.extent.width, use.extent.height), "multisampled DCC CMASK footprint is invalid");
        const auto colorBytes = MultisampledColorBytes(use);
        Require(colorBytes != 0, "multisampled DCC color footprint is not implemented");
        dccRanges.push_back({use.address, static_cast<std::size_t>(colorBytes), 0});
        dccRanges.push_back({use.dccAddress, dccBytes, 0});
        if (use.cmaskAddress != 0) dccRanges.push_back({use.cmaskAddress, use.cmaskBytes, 0});
        dccCopies.assign(dccRanges.size(), {});
        dccObservations.resize(dccRanges.size());
        std::vector<GuestMemory::UnchangedQuery> watched;
        for (std::size_t index = 0; index < dccRanges.size(); ++index) {
            auto& range = dccRanges[index];
            GuestMemory::CheckRange(reinterpret_cast<const void*>(range.address), range.bytes, 256);
            GuestMemory::FlushGpuWrites(range.address, range.bytes);
            if (!WatchedAfterSettle(context, range.address, range.bytes) && ComparedHostImportCovers(context, range.address, range.bytes)) {
                dccCopies[index].compared = true;
                continue;
            }
            Require(GuestMemory::Watched(range.address, range.bytes), "initial multisampled DCC contents require watched guest memory");
            GuestMemory::MaterializeKnownZero(range.address, range.bytes);
            if (index == 0) {
                if (const auto hook = dccMaterializeHookForTest.load(std::memory_order_acquire)) hook();
                GuestMemory::MaterializeCommitted_nid_no_patch(range.address, range.bytes);
            }
            range.generation = collectBlocks(range.address, range.bytes);
            Require(range.generation != 0, "initial multisampled DCC contents have no write generation");
            watched.push_back(range);
        }
        for (std::size_t first = 0; first < dccRanges.size(); ++first) {
            for (std::size_t second = first + 1; second < dccRanges.size(); ++second) {
                const auto& a = dccRanges[first];
                const auto& b = dccRanges[second];
                Require(a.address >= b.address + b.bytes || b.address >= a.address + a.bytes, "overlapping multisampled DCC color or metadata ranges are not implemented");
            }
        }
        if (nativeFmaskSamples(use.samples) && use.fmaskAddress != 0u && use.cmaskAddress != 0u) {
            const auto resource = fmaskResource(use);
            static_cast<void>(fmaskSnapshotResource(resource));
            fmaskRange = GuestMemory::UnchangedQuery{use.fmaskAddress, static_cast<std::size_t>(SurfaceGuestBytes(resource)), 0};
            auto& range = *fmaskRange;
            GuestMemory::CheckRange(reinterpret_cast<const void*>(range.address), range.bytes, 65536u);
            GuestMemory::FlushGpuWrites(range.address, range.bytes);
            fmaskCopy.compared = !WatchedAfterSettle(context, range.address, range.bytes) && ComparedHostImportCovers(context, range.address, range.bytes);
            Require(fmaskCopy.compared || GuestMemory::Watched(range.address, range.bytes), "native FMASK contents require watched guest memory");
            if (!fmaskCopy.compared) {
                GuestMemory::MaterializeKnownZero(range.address, range.bytes);
                range.generation = GuestMemory::CollectWritesUncached(range.address, range.bytes);
                Require(range.generation != 0, "native FMASK contents have no write generation");
            }
            for (const auto& other : dccRanges) Require(range.address >= other.address + other.bytes || other.address >= range.address + range.bytes, "native FMASK overlaps its color or metadata planes");
        }
        std::array<std::vector<std::byte>, 3> bytes{};
        for (std::size_t index = 0; index < dccRanges.size(); ++index) {
            if (index == 0 && !compared(0)) continue;
            bytes[index].resize(dccRanges[index].bytes);
            GuestMemory::Read(dccRanges[index].address, bytes[index]);
        }
        std::vector<std::byte> fmaskBytes(fmaskCopy.compared ? fmaskRange->bytes : 0u);
        if (fmaskCopy.compared) GuestMemory::Read(fmaskRange->address, fmaskBytes);
        Require(hasRegisterClear || bytes[1].front() != std::byte{0x20}, "multisampled texture DCC register clear requires a known render-target clear color");
        const auto clear = MultisampledDccClear(use, bytes[1], bytes[2]);
        Require((watched.empty() || GuestMemory::UnchangedSinceAll(watched)) && (!fmaskRange || fmaskCopy.compared || GuestMemory::UnchangedSinceAll(std::span(&*fmaskRange, 1u))), "initial multisampled DCC contents changed during import");
        for (std::size_t index = 0; index < dccRanges.size(); ++index) {
            if (compared(index)) dccCopies[index] = comparedCopy(dccRanges[index], std::move(bytes[index]));
        }
        if (fmaskCopy.compared) fmaskCopy = comparedCopy(*fmaskRange, std::move(fmaskBytes));
        return clear;
    }

    void requireDccRange(bool valid, const GuestMemory::UnchangedQuery& range, const char* reason) const {
        if (valid) return;
        const auto* plane = range.address == target.address ? "color" : range.address == target.dccAddress ? "DCC" : range.address == target.fmaskAddress ? "FMASK" : "CMASK";
        char text[384];
        std::snprintf(text, sizeof(text), "%s (%s range 0x%llx+0x%zx, %u samples)", reason, plane, static_cast<unsigned long long>(range.address), range.bytes, target.samples);
        Require(false, text);
    }

    void checkDccWrites(std::size_t ranges) const {
        for (std::size_t index = 0; index < ranges; ++index) requireDccRange(compared(index) || GuestMemory::Watched(dccRanges[index].address, dccRanges[index].bytes), dccRanges[index], "multisampled DCC target reuse requires watched guest memory");
        for (std::size_t index = 0; index < ranges; ++index) {
            const auto& range = dccRanges[index];
            if (compared(index)) {
                requireDccRange(copyCurrent(range, dccCopies[index]), range, "writes to a resident multisampled DCC target or its metadata are not implemented");
            } else {
                GuestMemory::CollectWritesForGpuUse(range, dccObservations[index]);
                requireDccRange(GuestMemory::UnchangedSince(range.address, range.bytes, range.generation) || !GuestMemory::StoredOver(range.address, range.bytes, range.generation), range, "writes to a resident multisampled DCC target or its metadata are not implemented");
            }
            if (auto* recorder = Recorder::Active(); recorder != nullptr) requireDccRange(!recorder->PendingWriteOverlaps(range.address, range.bytes), range, "pending writes to a resident multisampled DCC target or its metadata are not implemented");
        }
    }

    void checkDccCurrent(const ColorTarget& use, bool metadataRefilled) const {
        if (dccRanges.empty()) return;
        checkDccWrites(metadataRefilled ? std::size_t{1} : dccRanges.size());
        if (fmaskRange) {
            Require(use.fmaskAddress == target.fmaskAddress && use.fmaskPipeBankXor == target.fmaskPipeBankXor, "native FMASK target layout changed");
            const auto& range = *fmaskRange;
            requireDccRange(fmaskCopy.compared || WatchedAfterSettle(context, range.address, range.bytes), range, "native FMASK sampling requires watched guest memory");
            if (fmaskCopy.compared) {
                requireDccRange(copyCurrent(range, fmaskCopy), range, "writes to a resident native FMASK are not implemented");
            } else {
                GuestMemory::CollectWritesForGpuUse(range, fmaskObservation);
                requireDccRange(GuestMemory::UnchangedSince(range.address, range.bytes, range.generation) || !GuestMemory::StoredOver(range.address, range.bytes, range.generation), range, "writes to a resident native FMASK are not implemented");
            }
            if (auto* recorder = Recorder::Active(); recorder != nullptr) requireDccRange(!recorder->PendingWriteOverlaps(range.address, range.bytes), range, "pending writes to a resident native FMASK are not implemented");
        }
    }

    void release() noexcept {
        fmaskTextures.clear();
        textures.clear();
        retiredTextures.clear();
        firstSampleTextures.clear();
        firstSampleCopy.reset();
        for (auto& resolve : packedResolves) resolve.reset();
        for (auto& [format, copy] : reinterpretCopies) {
            copy.textures.clear();
            destroy(copy.allocation);
        }
        reinterpretCopies.clear();
        for (const auto& [format, copy] : resolveCopies) destroy(copy);
        resolveCopies.clear();
        for (const auto& [format, resolvePass] : resolvePasses) context.Function<PFN_vkDestroyRenderPass>("vkDestroyRenderPass")(context.device, resolvePass, nullptr);
        if (uploadView) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, uploadView, nullptr);
        if (orderView) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, orderView, nullptr);
        if (twinView) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, twinView, nullptr);
        if (storageView) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, storageView, nullptr);
        if (uintStorageView) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, uintStorageView, nullptr);
        destroy({image, memory, view});
        for (const auto& allocation : retired) destroy(allocation);
    }
};

struct GuardedRange {
    VkDevice device;
    std::uint64_t address;
    std::uint64_t bytes;
    std::uint32_t samples;
    std::shared_ptr<std::atomic<bool>> active;
    std::shared_ptr<std::atomic<bool>> metadataValid;
    std::shared_ptr<TargetUse> use;
    bool fmask = false;
    const char* plane = "multisampled color target";
    std::weak_ptr<MultisampleTarget> dccOwner;
};

PrimedSharedMutex& guardedMutex() {
    static PrimedSharedMutex mutex;
    return mutex;
}

std::vector<GuardedRange>& guarded() {
    static std::vector<GuardedRange> ranges;
    return ranges;
}

std::atomic<bool>& anyGuarded() {
    static std::atomic<bool> any{false};
    return any;
}

std::atomic<std::uint64_t>& guardedGeneration() {
    static std::atomic<std::uint64_t> generation{0};
    return generation;
}

std::atomic<std::uint64_t>& guardStateSerial() {
    static std::atomic<std::uint64_t> serial{0};
    return serial;
}

void holdOnHost(TargetUse& use, bool hostOnly) {
    use.hostOnly.store(hostOnly, std::memory_order_release);
    guardStateSerial().fetch_add(1, std::memory_order_acq_rel);
}

std::atomic<bool>& omitOwnersForTest() {
    static std::atomic<bool> omit{false};
    return omit;
}

std::atomic<std::uint64_t>& inventoryWalks() {
    static std::atomic<std::uint64_t> walks{0};
    return walks;
}

std::size_t retireTargetsOver(std::uint64_t address, std::size_t bytes);

std::atomic<std::uint64_t>& claimsReleased() {
    static std::atomic<std::uint64_t> released{0};
    return released;
}

std::atomic<std::uint64_t>& guardSpansGeneration() {
    static std::atomic<std::uint64_t> generation{0};
    return generation;
}

void moveGuardSpans() {
    guardSpansGeneration().fetch_add(1, std::memory_order_release);
}

bool mayOverlapGuarded(std::uint64_t address, std::uint64_t bytes) {
    if (RuntimeSwitches::Set(RuntimeSwitch::NoGuardSpans)) return true;
    struct SpansStorage {};
    auto& spans = HostThreadLocal<GuardSpans, SpansStorage>();
    if (spans.Generation() != guardSpansGeneration().load(std::memory_order_acquire)) {
        std::shared_lock lock(guardedMutex());
        spans.Fill(guardSpansGeneration().load(std::memory_order_relaxed), guarded());
        NoteGuardSpans(GuardSpanEvent::Refill);
    }
    if (spans.Overlaps(address, bytes)) {
        NoteGuardSpans(GuardSpanEvent::Overlap);
        return true;
    }
    NoteGuardSpans(GuardSpanEvent::Clear);
    if (!VerifyGuardSpans()) return false;
    std::shared_lock lock(guardedMutex());
    const bool overlapped = std::ranges::any_of(guarded(), [&](const auto& range) { return address < range.address + range.bytes && range.address < address + bytes; });
    const auto generation = guardSpansGeneration().load(std::memory_order_relaxed);
    if (overlapped && generation != spans.Generation()) spans.Fill(generation, guarded());
    if (overlapped && !spans.Overlaps(address, bytes)) ReportGuardSpanMiss("multisample", address, bytes);
    else NoteGuardSpans(GuardSpanEvent::Verified);
    return overlapped;
}

void guardReads(std::uint64_t address, std::size_t bytes) {
    SynchronizeMultisampleTargetRead_nid_no_patch(address, bytes);
}

void checkMultisampleColorRead(std::uint64_t address, std::size_t bytes, const char* access, bool retire);

void guardObservation(std::uint64_t address, std::size_t bytes) {
    RequireNoResidentDepthRead_nid_no_patch(address, bytes);
    checkMultisampleColorRead(address, bytes, "a depth baseline read", false);
}

struct RecordedSingleClear {
    std::uint64_t surface = 0;
    std::uint32_t pipeBankXor = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t samples = 0;
    std::array<std::uint32_t, 4> color{};
};

std::mutex& singleClearsMutex() {
    static std::mutex mutex;
    return mutex;
}

std::vector<RecordedSingleClear>& singleClears() {
    static std::vector<RecordedSingleClear> list;
    return list;
}

std::atomic<bool>& anySingleClears() {
    static std::atomic<bool> any{false};
    return any;
}

void forgetSingleClears(std::uintptr_t address, std::size_t bytes) {
    std::lock_guard lock(singleClearsMutex());
    std::erase_if(singleClears(), [&](const RecordedSingleClear& clear) { return clear.surface >= address && clear.surface - address < bytes; });
    anySingleClears().store(!singleClears().empty(), std::memory_order_release);
}

RetiredGpuOwners retireGuarded(std::uintptr_t address, std::size_t bytes, bool replaced) {
    RetiredGpuOwners owners;
    forgetSingleClears(address, bytes);
    if (replaced && omitOwnersForTest().load(std::memory_order_acquire)) return owners;
    if (replaced) {
        owners.color = retireTargetsOver(address, bytes);
        const auto depth = RetireReplacedDepth_nid_no_patch(address, bytes);
        owners.depthOwners = depth.owners;
        owners.depthSurfaces = depth.surfaces;
        owners.depthPlanes = depth.planes;
    } else {
        RetireUnmappedDepth_nid_no_patch(address, bytes);
    }
    std::vector<std::pair<std::uint64_t, std::uint64_t>> retired;
    {
        std::unique_lock lock(guardedMutex());
        bool metadataChanged = false;
        const auto invalidated = std::erase_if(guarded(), [&](const auto& range) {
            const bool overlaps = address < range.address + range.bytes && range.address < address + bytes;
            if (range.metadataValid && overlaps) {
                range.metadataValid->store(false, std::memory_order_release);
                metadataChanged = true;
            }
            if (replaced && overlaps) {
                range.active->store(false, std::memory_order_release);
                if (!range.metadataValid) retired.emplace_back(range.address, range.address + range.bytes);
                return true;
            }
            if (range.address < address || range.address - address > bytes || range.bytes > bytes - (range.address - address)) return false;
            if (!range.metadataValid) range.active->store(false, std::memory_order_release);
            return true;
        });
        const auto stale = std::erase_if(guarded(), [&](const auto& range) {
            if (range.active->load(std::memory_order_acquire)) return false;
            if (!range.metadataValid) retired.emplace_back(range.address, range.address + range.bytes);
            return true;
        });
        if (metadataChanged || invalidated != 0 || stale != 0) {
            guardedGeneration().fetch_add(1, std::memory_order_release);
            moveGuardSpans();
        }
        anyGuarded().store(!guarded().empty(), std::memory_order_release);
    }
    if (retired.empty()) return owners;
    std::lock_guard lock(singleClearsMutex());
    std::erase_if(singleClears(), [&](const RecordedSingleClear& clear) { return std::ranges::any_of(retired, [&](const auto& span) { return clear.surface >= span.first && clear.surface < span.second; }); });
    anySingleClears().store(!singleClears().empty(), std::memory_order_release);
    return owners;
}

void retireUnmapped(std::uintptr_t address, std::size_t bytes) {
    StorageTexture::NoteUnmapped(address, bytes);
    static_cast<void>(retireGuarded(address, bytes, false));
}

void storeEarlierStorageResults(const ColorTarget& target) {
    static_cast<void>(StorageTexture::FlushPending(target.address, static_cast<std::size_t>(guardedColorBytes(target)), nullptr, "multisampled color target", PublishScope::None));
}

void claimOverlapping(std::uint64_t address, std::uint64_t bytes, const TargetUse* claimant) {
    bool claimed = false;
    for (const auto& range : guarded()) {
        if (!range.fmask && range.use.get() != claimant && address < range.address + range.bytes && range.address < address + bytes && !range.use->claimed.exchange(true, std::memory_order_acq_rel)) claimed = true;
    }
    if (claimed) guardStateSerial().fetch_add(1, std::memory_order_acq_rel);
}

void stampUse(TargetUse& use, std::uint64_t address, std::uint64_t bytes) {
    if (use.claimed.load(std::memory_order_acquire)) {
        claimsReleased().fetch_add(1, std::memory_order_seq_cst);
        use.claimed.store(false, std::memory_order_seq_cst);
    }
    if (bytes != 0) {
        if (GuestMemory::Watched(address, static_cast<std::size_t>(bytes))) use.writes.store(GuestMemory::CollectWrites(address, static_cast<std::size_t>(bytes)), std::memory_order_release);
        std::shared_lock lock(guardedMutex());
        claimOverlapping(address, bytes, &use);
    }
    guardStateSerial().fetch_add(1, std::memory_order_acq_rel);
}

void collectFmaskWrites(const ColorTarget& target) {
    if (target.eqaaFragments == 0) return;
    const auto bytes = static_cast<std::size_t>(fmaskBytes(target));
    if (GuestMemory::Watched(target.fmaskAddress, bytes)) static_cast<void>(GuestMemory::CollectWrites(target.fmaskAddress, bytes));
}

void guard(const Context& context, const ColorTarget& target, const std::shared_ptr<std::atomic<bool>>& active, const std::shared_ptr<std::atomic<bool>>& metadataValid, const std::shared_ptr<TargetUse>& use, const std::shared_ptr<MultisampleTarget>& owner) {
    const auto bytes = guardedColorBytes(target);
    collectFmaskWrites(target);
    stampUse(*use, target.address, bytes);
    std::unique_lock lock(guardedMutex());
    guarded().push_back({context.device, target.address, bytes, target.samples, active, nullptr, use, false, "multisampled color target", target.dccAddress != 0 ? owner : std::weak_ptr<MultisampleTarget>{}});
    if (target.eqaaFragments != 0) guarded().push_back({context.device, target.fmaskAddress, fmaskBytes(target), target.samples, active, nullptr, use, false, fmaskPlane});
    if (target.dccAddress != 0) {
        guarded().push_back({context.device, target.dccAddress, MultisampledDccBytes(target), target.samples, active, metadataValid, use, false, "multisampled color target", owner});
        if (target.cmaskAddress != 0) guarded().push_back({context.device, target.cmaskAddress, target.cmaskBytes, target.samples, active, metadataValid, use, false, "multisampled color target", owner});
        if (nativeFmaskSamples(target.samples) && target.fmaskAddress != 0u && target.cmaskAddress != 0u) guarded().push_back({context.device, target.fmaskAddress, SurfaceGuestBytes(fmaskResource(target)), target.samples, active, metadataValid, use, false, "multisampled color target", owner});
    }
    guardedGeneration().fetch_add(1, std::memory_order_release);
    moveGuardSpans();
    anyGuarded().store(true, std::memory_order_release);
    InstallResidentImageReadGuard_nid_no_patch();
}

std::mutex& targetsMutex() {
    static std::mutex mutex;
    return mutex;
}

thread_local bool targetsMutexHeld = false;

struct TargetsLock {
    std::lock_guard<std::mutex> lock{targetsMutex()};
    TargetsLock() { targetsMutexHeld = true; }
    ~TargetsLock() { targetsMutexHeld = false; }
};

std::vector<std::shared_ptr<MultisampleTarget>>& targets() {
    static std::vector<std::shared_ptr<MultisampleTarget>> list;
    return list;
}

void discardRetiredTargets() {
    auto* recorder = GuestMemory::GpuMutex().HeldByThisThread() ? Recorder::Active() : nullptr;
    std::erase_if(targets(), [&](const auto& target) {
        if (target->active->load(std::memory_order_acquire)) return false;
        if (recorder != nullptr && target.use_count() > 1) target->ChargeRetired(*recorder);
        return true;
    });
}

template<class Visit>
void visitFootprint(const MultisampleTarget& owner, Visit visit) {
    const auto& target = owner.target;
    visit(target.address, guardedColorBytes(target));
    if (target.eqaaFragments != 0) visit(target.fmaskAddress, fmaskBytes(target));
    if (target.dccAddress != 0) visit(target.dccAddress, MultisampledDccBytes(target));
    if (owner.cmask.Address() != 0) visit(owner.cmask.Address(), owner.cmask.Bytes());
    if (target.samples == 8u && target.fmaskAddress != 0u && owner.cmask.Address() != 0u) visit(target.fmaskAddress, DescribeSurface(fmaskResource(target)).guestBytes);
    if (owner.htileAddress != 0u) visit(owner.htileAddress, owner.htileBytes);
}

bool footprintOverlaps(const MultisampleTarget& owner, std::uint64_t address, std::size_t bytes) {
    bool overlaps = false;
    visitFootprint(owner, [&](std::uint64_t begin, std::uint64_t length) { overlaps = overlaps || (begin < address + bytes && address < begin + length); });
    return overlaps;
}

std::size_t retireTargetsOver(std::uint64_t address, std::size_t bytes) {
    TargetsLock lock;
    inventoryWalks().fetch_add(1, std::memory_order_relaxed);
    std::size_t retired = 0;
    for (const auto& target : targets()) {
        if (!target->active->load(std::memory_order_acquire) || !footprintOverlaps(*target, address, bytes)) continue;
        target->active->store(false, std::memory_order_release);
        ++retired;
    }
    return retired;
}

bool holdHostOnly(const MultisampleTarget& target) {
    {
        std::unique_lock lock(guardedMutex());
        if (!target.active->load(std::memory_order_acquire)) return false;
        holdOnHost(*target.use, true);
    }
    collectFmaskWrites(target.target);
    stampUse(*target.use, target.target.address, guardedColorBytes(target.target));
    return true;
}

void requireNoTextureHost(const Context& context, const ColorTarget& target) {
    if (!ColorTileModeIsGcn(target.tileMode)) return;
    const auto bytes = guardedColorBytes(target);
    for (const auto& candidate : targets()) {
        if (!candidate->active->load(std::memory_order_acquire) || candidate->context.device != context.device || !candidate->fromTexture) continue;
        const auto& texture = candidate->target;
        if (target.address >= texture.address + guardedColorBytes(texture) || texture.address >= target.address + bytes) continue;
        char text[288];
        std::snprintf(text, sizeof(text), "AGC graphics: the %ux%u PS4 multisampled color target 0x%llx over the %ux%u host target a texture built at 0x%llx, which it does not match in size, format or samples, is not implemented", target.extent.width, target.extent.height, static_cast<unsigned long long>(target.address), texture.extent.width, texture.extent.height, static_cast<unsigned long long>(texture.address));
        throw std::runtime_error(text);
    }
}

bool guardRetires(const GuardedRange& range, std::uint64_t address, std::size_t bytes, bool collect = true) {
    if (!range.use->hostOnly.load(std::memory_order_acquire) || range.use->claimed.load(std::memory_order_acquire)) return true;
    if (range.metadataValid) return false;
    const auto used = range.use->writes.load(std::memory_order_acquire);
    const auto begin = std::max(address, range.address);
    const auto overlap = static_cast<std::size_t>(std::min(address + bytes, range.address + range.bytes) - begin);
    if (!collect) return used != 0 && GuestMemory::CpuWroteSinceLastCollect(begin, overlap, used);
    return used != 0 && GuestMemory::Watched(begin, overlap) && !GuestMemory::UnchangedSinceCollected(begin, overlap, used);
}

void retireReusedOwners(const Context& context, std::uint64_t address, std::size_t bytes, const std::shared_ptr<std::atomic<bool>>& serving) {
    if (!anyGuarded().load(std::memory_order_acquire) || !mayOverlapGuarded(address, bytes)) return;
    std::vector<std::shared_ptr<std::atomic<bool>>> reused;
    const auto& attachments = drawAttachments();
    {
        std::shared_lock lock(guardedMutex());
        for (const auto& range : guarded()) {
            if (range.fmask || range.active == serving || range.device != context.device || address >= range.address + range.bytes || range.address >= address + bytes) continue;
            if (std::ranges::find(attachments, range.active.get()) != attachments.end()) continue;
            if (guardRetires(range, address, bytes) || GuestMemory::OverwrittenAllSince_nid_no_patch(address, bytes, range.use->writes.load(std::memory_order_acquire))) reused.push_back(range.active);
        }
    }
    for (const auto& active : reused) RetireMultisampleColorTarget(active);
}

void retireOwnersUnderMetadata(const Context& context, const ColorTarget& target, const std::shared_ptr<std::atomic<bool>>& serving = nullptr) {
    if (target.dccAddress == 0u && !target.cmaskFastClear) return;
    if (target.dccAddress != 0u) retireReusedOwners(context, target.dccAddress, MultisampledDccBytes(target), serving);
    if (target.cmaskAddress != 0u) retireReusedOwners(context, target.cmaskAddress, static_cast<std::size_t>(target.cmaskBytes), serving);
}

MultisampleTarget* acquireExisting(const Context& context, const ColorTarget& requested, const MultisampleTarget* expected = nullptr, VkImage expectedImage = VK_NULL_HANDLE) {
    discardRetiredTargets();
    for (const auto& target : targets()) {
        if (!target->active->load(std::memory_order_acquire)) continue;
        if (target->context.device != context.device || !target->Serves(requested)) continue;
        auto use = requested;
        use.format = target->target.format;
        const bool takesRegisterState = target->TakesRegisterState(use);
        const bool recreate = takesRegisterState || recreated(target->target, use);
        if (expected != nullptr && (target.get() != expected || target->image != expectedImage || recreate)) return nullptr;
        if (recreate) {
            if (takesRegisterState) target->CheckTextureImport();
            retireOwnersUnderMetadata(context, use, target->active);
            {
                std::unique_lock lock(guardedMutex());
                if (!target->active->load(std::memory_order_acquire)) continue;
                if (std::erase_if(guarded(), [&](const auto& range) { return range.active == target->active; }) != 0u) {
                    guardedGeneration().fetch_add(1, std::memory_order_release);
                    moveGuardSpans();
                }
                anyGuarded().store(!guarded().empty(), std::memory_order_release);
            }
            try {
                target->Keep();
                target->Recreate(use);
                if (const auto hook = dccRecreateHookForTest.load(std::memory_order_acquire)) hook();
                holdOnHost(*target->use, true);
                guard(context, use, target->active, target->metadataValid, target->use, target);
                target->ApplyFastClear(use);
            } catch (...) {
                RetireMultisampleColorTarget(target->active);
                UpdateResidentImageUnmapObserver_nid_no_patch();
                throw;
            }
            return target.get();
        }
        target->RequireDccLayout(use);
        {
            std::unique_lock lock(guardedMutex());
            if (!target->active->load(std::memory_order_acquire)) continue;
            holdOnHost(*target->use, true);
            if (use.eqaaFragments != 0 && use.fmaskAddress != target->target.fmaskAddress) {
                std::erase_if(guarded(), [&](const auto& range) { return range.active == target->active && range.plane == fmaskPlane; });
                guarded().push_back({context.device, use.fmaskAddress, fmaskBytes(use), use.samples, target->active, nullptr, target->use, false, fmaskPlane});
                guardedGeneration().fetch_add(1, std::memory_order_release);
                moveGuardSpans();
                target->target.fmaskAddress = use.fmaskAddress;
                target->target.fmaskPipeBankXor = use.fmaskPipeBankXor;
                target->target.gcnFmaskBytes = use.gcnFmaskBytes;
            }
        }
        if (target->fromTexture && use.cmaskAddress != 0) {
            target->fromTexture = false;
            target->cmask = MultisampledCmask(use.cmaskAddress, use.cmaskBytes);
        }
        target->cmask.CheckAddress(use.cmaskAddress);
        target->target.fmaskCompression = target->target.fmaskCompression || use.fmaskCompression;
        target->Keep();
        target->SettleStorageWrites();
        if (target->ApplyFastClear(use)) retireOwnersUnderMetadata(context, use, target->active);
        collectFmaskWrites(target->target);
        stampUse(*target->use, target->target.address, guardedColorBytes(target->target));
        return target.get();
    }
    return nullptr;
}

MultisampleTarget& acquire(const Context& context, const ColorTarget& requested, std::optional<VkClearColorValue> initialClear = std::nullopt, std::shared_ptr<Buffer> initialUpload = {}, std::vector<std::byte> initialBaseline = {}) {
    if (auto* existing = acquireExisting(context, requested)) return *existing;
    const auto& use = requested;
    requireNoTextureHost(context, use);
    retireOwnersUnderMetadata(context, use);
    auto target = std::make_shared<MultisampleTarget>(context, use, false, initialClear, std::move(initialUpload), std::move(initialBaseline));
    target->Keep();
    targets().push_back(std::move(target));
    auto& created = *targets().back();
    guard(context, use, created.active, created.metadataValid, created.use, created.shared_from_this());
    if (use.cmaskFastClear && use.dccAddress == 0) created.cmask.SeedCode(CurrentUniformMetadataByte(use.cmaskAddress, static_cast<std::size_t>(use.cmaskBytes)));
    created.ApplyFastClear(use);
    created.Keep();
    return created;
}

void flushDepthPlanesUnder(const GuestTextureResource& resource) {
    if (!DepthPlanesStale()) return;
    const auto bytes = SurfaceGuestBytes(resource);
    if (bytes != 0u) static_cast<void>(FlushDepthPlanes(resource.baseAddress, static_cast<std::size_t>(bytes)));
}

enum class HtileRead { Stored, Zero, One };

std::optional<HtileRead> htileRead(std::uint32_t word, std::uint32_t elementBytes) {
    if ((word & 15u) == 15u) return HtileRead::Stored;
    if (word == 0u) return HtileRead::Zero;
    if ((word & 15u) != 0u || elementBytes == 1u) return std::nullopt;
    return (word >> 31u) != 0u ? HtileRead::One : HtileRead::Zero;
}

std::optional<std::uint32_t> htileClearFill(const ColorTarget& target, std::optional<HtileRead> read) {
    if (read == HtileRead::Zero) return 0u;
    if (read != HtileRead::One) return std::nullopt;
    std::array<std::uint32_t, 4> texels{};
    if (!FillDccClear(target.format, DccKeys::Clear1111, false, std::as_writable_bytes(std::span(texels)))) return std::nullopt;
    if (std::ranges::any_of(texels, [&](std::uint32_t word) { return word != texels.front(); })) return std::nullopt;
    return texels.front();
}

MultisampleTarget& createFilled(const Context& context, const GuestTextureResource& resource, VkFormat format, const char* access, bool written) {
    const auto refuse = [&](const std::string& reason) {
        char text[192];
        std::snprintf(text, sizeof(text), "AGC graphics: %s the %ux%u multisampled texture 0x%llx of %u samples, which no draw rendered to and ", access, resource.width, resource.height, static_cast<unsigned long long>(resource.baseAddress), resource.samples);
        throw std::runtime_error(text + reason + ", is not implemented");
    };
    ColorTarget use{};
    switch (resource.tileMode) {
        case TextureTileMode::kStandard4KB: use.tileMode = ColorTileMode::Standard4KB; break;
        case TextureTileMode::kStandard64KB: use.tileMode = ColorTileMode::Standard64KB; break;
        case TextureTileMode::kZ64KBX: use.tileMode = ColorTileMode::Z64KBX; break;
        case TextureTileMode::kD64KBX: use.tileMode = ColorTileMode::D64KBX; break;
        case TextureTileMode::kR64KBX: use.tileMode = ColorTileMode::RenderTarget; break;
        case TextureTileMode::kGcnDisplay2D: use.tileMode = ColorTileMode::GcnDisplay2D; break;
        case TextureTileMode::kGcnThin2D: use.tileMode = ColorTileMode::GcnThin2D; break;
        default: refuse("whose tile mode " + std::to_string(static_cast<int>(resource.tileMode)) + " has no modeled multisampled color footprint");
    }
    use.address = resource.baseAddress;
    use.surfaceAddress = resource.baseAddress;
    use.extent = {resource.width, resource.height};
    use.surfaceExtent = use.extent;
    use.format = format;
    use.elementBytes = BytesPerElement(resource.format);
    use.pipeBankXor = resource.pipeBankXor;
    use.samples = resource.samples;
    const bool gcn = ColorTileModeIsGcn(use.tileMode);
    if (gcn) {
        const auto surfaceBytes = DescribeSurface(resource).guestBytes;
        if (surfaceBytes % use.samples != 0) refuse("whose PS4 surface of " + std::to_string(surfaceBytes) + " bytes does not hold whole samples");
        use.bytes = static_cast<std::size_t>(surfaceBytes / use.samples);
    }
    const auto bytes = MultisampledColorBytes(use);
    if (bytes == 0) refuse("whose " + std::to_string(use.elementBytes) + "-byte elements have no modeled multisampled color footprint");
    if (!gcn) use.bytes = ColorTargetLayout(use.extent.width, use.extent.height, use.tileMode, use.elementBytes).Bytes();
    char range[64];
    std::snprintf(range, sizeof(range), "0x%llx+0x%llx", static_cast<unsigned long long>(use.address), static_cast<unsigned long long>(bytes));
    RequireNoResidentDepthRead_nid_no_patch(use.address, static_cast<std::size_t>(bytes), std::nullopt, false);
    RequireNoMultisampleColorTarget(use.address, static_cast<std::size_t>(bytes), "sampling a multisampled texture no draw rendered to");
    GuestMemory::FlushGpuWrites(use.address, static_cast<std::size_t>(bytes));
    if (!GuestMemory::Accessible(reinterpret_cast<const void*>(use.address), static_cast<std::size_t>(bytes))) refuse(std::string("whose color memory ") + range + " is not mapped");
    if (!written && resource.dccAddress != 0u && use.tileMode == ColorTileMode::RenderTarget) {
        use.dccAddress = resource.dccAddress;
        use.dccPipeAligned = resource.dccPipeAligned;
        use.dccAlphaOnMsb = resource.dccAlphaOnMsb;
        auto target = std::make_shared<MultisampleTarget>(context, use, false, std::nullopt, std::shared_ptr<Buffer>{}, std::vector<std::byte>{}, false);
        target->Keep();
        targets().push_back(std::move(target));
        auto& created = *targets().back();
        holdOnHost(*created.use, false);
        guard(context, use, created.active, created.metadataValid, created.use, created.shared_from_this());
        created.fromTexture = true;
        return created;
    }
    std::uint64_t htileBytes = 0;
    auto htile = HtileRead::Stored;
    if (resource.dccAddress != 0) {
        if (use.tileMode != ColorTileMode::Z64KBX) refuse("whose compression metadata over a tile mode " + std::to_string(static_cast<int>(resource.tileMode)) + " surface is not modeled");
        htileBytes = HtileMetadataBytes(use.extent, resource.dccPipeAligned);
        char htileRange[64];
        std::snprintf(htileRange, sizeof(htileRange), "0x%llx+0x%llx", static_cast<unsigned long long>(resource.dccAddress), static_cast<unsigned long long>(htileBytes));
        GuestMemory::FlushGpuWrites(resource.dccAddress, static_cast<std::size_t>(htileBytes));
        if (!GuestMemory::Accessible(reinterpret_cast<const void*>(resource.dccAddress), static_cast<std::size_t>(htileBytes))) refuse(std::string("whose HTILE ") + htileRange + " is not mapped");
        std::vector<std::uint32_t> words(static_cast<std::size_t>(htileBytes / sizeof(std::uint32_t)));
        std::memcpy(words.data(), reinterpret_cast<const void*>(resource.dccAddress), words.size() * sizeof(std::uint32_t));
        const auto first = htileRead(words.front(), use.elementBytes);
        const auto mixed = std::find_if(words.begin(), words.end(), [&](std::uint32_t word) { return !first || htileRead(word, use.elementBytes) != first; });
        if (mixed != words.end()) {
            char text[96];
            std::snprintf(text, sizeof(text), " holds 0x%08x at +0x%llx after 0x%08x", *mixed, static_cast<unsigned long long>((mixed - words.begin()) * sizeof(std::uint32_t)), words.front());
            refuse(std::string("whose HTILE ") + htileRange + text + ", which is neither all cleared to 0.0, all cleared to 1.0 nor all expanded");
        }
        htile = *first;
    }
    const auto* memory = reinterpret_cast<const std::byte*>(use.address);
    const bool htileCleared = htile != HtileRead::Stored;
    std::uint32_t value = 0;
    if (htileCleared) {
        const auto fill = htileClearFill(use, htile);
        if (!fill) refuse("whose HTILE is cleared to 1.0, which has no exact clear value in its format");
        value = *fill;
    } else {
        std::memcpy(&value, memory, sizeof(value));
    }
    char held[16];
    std::snprintf(held, sizeof(held), "0x%08x", value);
    const bool uniform = htileCleared || std::equal(memory + sizeof(value), memory + bytes, memory);
    if (gcn && !uniform) refuse(std::string("whose PS4 color memory ") + range + " does not repeat one 32-bit value");
    VkClearColorValue clear{};
    if (uniform && !MultisampledFillClearColor(use, value, clear)) refuse(std::string("whose color memory ") + range + " holds " + held + ", which has no exact clear value in its format");
    auto target = std::make_shared<MultisampleTarget>(context, use, !uniform);
    target->Keep();
    targets().push_back(std::move(target));
    auto& created = *targets().back();
    holdOnHost(*created.use, written);
    guard(context, use, created.active, created.metadataValid, created.use, created.shared_from_this());
    if (uniform) created.NoteFill(use.address, static_cast<std::size_t>(bytes), value);
    created.fromTexture = true;
    created.htileAddress = resource.dccAddress;
    created.htileBytes = htileBytes;
    return created;
}

std::shared_ptr<MultisampleTarget> snapshotTarget(const Context& context, const ColorTarget& use) {
    TargetsLock lock;
    for (const auto& candidate : targets()) {
        if (!candidate->active->load(std::memory_order_acquire) || candidate->context.device != context.device || !sameTarget(candidate->target, use)) continue;
        const auto& target = candidate->target;
        Require(target.address == use.address && target.mip == use.mip && target.mipCount == use.mipCount && target.mipTail == use.mipTail && target.layers == use.layers && target.depth == use.depth && target.arraySlice == use.arraySlice && target.arrayLastSlice == use.arrayLastSlice && target.depthSlice == use.depthSlice && target.elementBytes == use.elementBytes && target.tileMode == use.tileMode && target.pipeBankXor == use.pipeBankXor && target.dccAddress == use.dccAddress && target.cmaskAddress == use.cmaskAddress, "multisample color readback subresource does not match the resident target");
        return candidate;
    }
    throw std::runtime_error("AGC graphics: multisample color sample readback requires an existing resident target");
}

}

void InstallResidentImageReadGuard_nid_no_patch() {
    static std::once_flag installed;
    std::call_once(installed, [] { GuestMemory::SetReadGuards(&guardReads, &guardObservation); });
    UpdateResidentImageUnmapObserver_nid_no_patch();
}

void UpdateResidentImageUnmapObserver_nid_no_patch() {
    static std::mutex mutex;
    std::lock_guard lock(mutex);
    GuestAllocations::GuestAllocationsSetUnmapObserver_nid_postfix(anyGuarded().load(std::memory_order_acquire) || anySingleClears().load(std::memory_order_acquire) || HasResidentDepthGuards_nid_no_patch() || DepthPlanesStale() || StorageTexture::Created() ? &retireUnmapped : nullptr);
}

void RetireResidentImagesOver_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
    static_cast<void>(RetireGpuOwnersOver(address, bytes));
}

RetiredGpuOwners RetireGpuOwnersOver(std::uint64_t address, std::size_t bytes) {
    const auto owners = retireGuarded(static_cast<std::uintptr_t>(address), bytes, true);
    UpdateResidentImageUnmapObserver_nid_no_patch();
    return owners;
}

std::optional<DccKeys> MultisampledCmaskKeys(std::uint8_t code) {
    const auto tile = code & 0xfu;
    if ((code >> 4u) != tile) return std::nullopt;
    if (tile == 0u) return DccKeys::Clear0000;
    if ((tile >> 2u) == 3u) return DccKeys::Uncompressed;
    return std::nullopt;
}

void MultisampledCmask::NoteFill(std::uint64_t fillAddress, std::size_t fillBytes, std::uint32_t pattern) {
    if (address == 0 || fillAddress >= address + bytes || address >= fillAddress + fillBytes) return;
    if (fillAddress > address || fillAddress + fillBytes < address + bytes) {
        char text[192];
        std::snprintf(text, sizeof(text), "a fill of 0x%llx+0x%zx partly covers the CMASK 0x%llx+0x%llx of a multisampled color target, leaving its tiles mixed", static_cast<unsigned long long>(fillAddress), fillBytes, static_cast<unsigned long long>(address), static_cast<unsigned long long>(bytes));
        refusal = text;
        return;
    }
    refusal.clear();
    const auto code = static_cast<std::uint8_t>(pattern);
    if (const auto filled = MultisampledCmaskKeys(code); filled && pattern == code * 0x01010101u) {
        keys = *filled;
    } else {
        char text[224];
        std::snprintf(text, sizeof(text), "a fill of the CMASK 0x%llx+0x%llx of a multisampled color target with 0x%08x leaves its tiles mixed (neither a register color clear 0 nor a color-expanded code such as 0xcc or 0xff)", static_cast<unsigned long long>(address), static_cast<unsigned long long>(bytes), pattern);
        refusal = text;
    }
}

void MultisampledCmask::SeedCode(std::optional<std::uint8_t> code) {
    if (const auto seeded = code ? MultisampledCmaskKeys(*code) : std::nullopt) {
        keys = *seeded;
        return;
    }
    char text[192];
    if (code) std::snprintf(text, sizeof(text), "the CMASK 0x%llx of a multisampled color target reads as code 0x%02x, which is not modeled", static_cast<unsigned long long>(address), *code);
    else std::snprintf(text, sizeof(text), "the CMASK 0x%llx of a multisampled color target reads as mixed, which is not modeled", static_cast<unsigned long long>(address));
    refusal = text;
}

void MultisampledCmask::CheckAddress(std::uint64_t cmaskAddress) const {
    if (cmaskAddress == address) return;
    char text[192];
    std::snprintf(text, sizeof(text), "a multisampled color target used CMASK 0x%llx after its first use with CMASK 0x%llx, which is not modeled", static_cast<unsigned long long>(cmaskAddress), static_cast<unsigned long long>(address));
    Require(false, std::string(text));
}

bool MultisampledCmask::TakeClear() {
    Require(refusal.empty(), refusal);
    if (keys != DccKeys::Clear0000) return false;
    keys = DccKeys::Uncompressed;
    return true;
}

std::uint64_t MultisampledColorBytes(const ColorTarget& target) {
    if (target.tileMode == ColorTileMode::GcnThin2D || target.tileMode == ColorTileMode::GcnDisplay2D) return static_cast<std::uint64_t>(target.bytes) * storedFragments(target);
    const auto blockLog2 = MultisampledBlockLog2(target.tileMode);
    const auto fragments = storedFragments(target);
    if (blockLog2 == 0 || !std::has_single_bit(target.elementBytes) || !std::has_single_bit(fragments)) return 0;
    const auto fragmentsLog2 = static_cast<std::uint32_t>(std::countr_zero(fragments));
    const auto elementsLog2 = blockLog2 - static_cast<std::uint32_t>(std::countr_zero(target.elementBytes)) - fragmentsLog2;
    const auto widthLog2 = (elementsLog2 + ((fragmentsLog2 & 1u) == 0 ? 1u : 0u)) / 2u;
    const std::uint64_t blockWidth = std::uint64_t{1} << widthLog2;
    const std::uint64_t blockHeight = std::uint64_t{1} << (elementsLog2 - widthLog2);
    return ((target.extent.width + blockWidth - 1) / blockWidth) * ((target.extent.height + blockHeight - 1) / blockHeight) << blockLog2;
}

std::size_t MultisampledDccBytes(const ColorTarget& target) {
    Require(target.samples == 2 || target.samples == 4 || target.samples == 8, "unsupported multisampled DCC fragment count");
    Require(target.tileMode == ColorTileMode::RenderTarget && target.dccPipeAligned, "multisampled DCC requires pipe-aligned SW_64KB_R_X");
    Require(std::has_single_bit(target.elementBytes) && target.elementBytes <= 16, "unsupported multisampled DCC element size");
    Require(target.extent.width != 0 && target.extent.width <= 16384 && target.extent.height != 0 && target.extent.height <= 16384, "invalid multisampled DCC extent");
    Require(target.mipCount == 1 && target.mip == 0 && !target.mipTail && target.depth == 1 && target.depthSlice == 0 && target.arrayLastSlice == 0 && target.arraySlice == 0 && target.layers == 1, "multisampled DCC array, volume or mip contents are not implemented");
    const auto bits = 19u - static_cast<std::uint32_t>(std::countr_zero(target.elementBytes));
    const std::uint64_t width = std::uint64_t{1} << ((bits + 1u) / 2u);
    const std::uint64_t height = std::uint64_t{1} << (bits / 2u);
    return static_cast<std::size_t>(((target.extent.width + width - 1) / width) * ((target.extent.height + height - 1) / height) * 4096u);
}

namespace {

std::optional<std::array<std::uint32_t, 4>> recordedSingleClear(const ColorTarget& target) {
    std::lock_guard lock(singleClearsMutex());
    for (const auto& clear : singleClears()) {
        if (clear.surface == target.surfaceAddress && clear.pipeBankXor == target.pipeBankXor && clear.width == target.extent.width && clear.height == target.extent.height && clear.samples == target.samples) return clear.color;
    }
    return std::nullopt;
}

VkClearColorValue singleClearColor(const ColorTarget& target) {
    const auto color = recordedSingleClear(target);
    Require(color.has_value(), "multisampled DCC comp-to-single keys without a recorded clear color are not implemented");
    const auto elementBytes = static_cast<std::size_t>(target.elementBytes);
    Require(elementBytes == 1 || elementBytes == 2 || elementBytes == 4 || elementBytes == 8 || elementBytes == 16, "multisampled DCC comp-to-single clears of this texel size are not implemented");
    std::array<std::uint32_t, 4> pattern{};
    for (std::size_t offset = 0; offset < sizeof(pattern); offset += elementBytes) std::memcpy(reinterpret_cast<std::byte*>(pattern.data()) + offset, color->data(), elementBytes);
    VkClearColorValue clear{};
    Require(ClearColorForTexel(target.format, target.elementBytes, pattern, clear), "multisampled DCC comp-to-single clear has no exact host value");
    return clear;
}

}

std::optional<MultisampledSingleClear> MatchMultisampledSingleClear(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, const std::array<std::uint32_t, 3>& numThreads) {
    static constexpr std::array<std::uint32_t, 22> kernel{0xbe800303u, 0xbe830382u, 0xf40c0401u, 0xfa000000u, 0xd7460000u, 0x04010609u, 0xd7460001u, 0x0405060au, 0x7e060208u, 0x7e0c020bu, 0x7e0e0280u, 0xd5690004u, 0x02000100u, 0x7e000205u, 0xd5690005u, 0x02000901u, 0xd7000001u, 0x02000c80u, 0xbf8cc07fu, 0xf0201f38u, 0x00040004u, 0xbf810000u};
    if (userData.size() < 9 || numThreads != std::array<std::uint32_t, 3>{8u, 8u, 1u}) return std::nullopt;
    if (code.size() < kernel.size() || !std::equal(kernel.begin(), kernel.end(), code.begin())) return std::nullopt;
    if (userData[3] == 0 || userData[4] == 0) return std::nullopt;
    return MultisampledSingleClear{userData[2] | (std::uint64_t{2} << 32u), {userData[5], userData[6], userData[7], userData[8]}};
}

void NoteMultisampledSingleClear(const GuestTextureResource& resource, const std::array<std::uint32_t, 4>& color) {
    {
        std::lock_guard lock(singleClearsMutex());
        auto& list = singleClears();
        std::erase_if(list, [&](const RecordedSingleClear& clear) { return clear.surface == resource.baseAddress; });
        list.push_back({resource.baseAddress, resource.pipeBankXor, resource.width, resource.height, resource.samples, color});
        anySingleClears().store(true, std::memory_order_release);
    }
    UpdateResidentImageUnmapObserver_nid_no_patch();
}

bool TakeMultisampledSingleClear(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, const std::array<std::uint32_t, 3>& numThreads) {
    const auto clear = MatchMultisampledSingleClear(code, userData, numThreads);
    if (!clear) return false;
    std::array<std::uint32_t, 8> words{};
    if (!GuestMemory::Accessible(reinterpret_cast<const void*>(clear->descriptor), sizeof(words))) return false;
    GuestMemory::Read(clear->descriptor, std::as_writable_bytes(std::span(words)));
    const auto resource = DecodeTextureResource(words);
    if (resource.samples < 2) return false;
    NoteMultisampledSingleClear(resource, clear->color);
    return true;
}

VkClearColorValue MultisampledDccClear(const ColorTarget& target, std::span<const std::byte> dcc, std::span<const std::byte> cmask) {
    Require(target.dccAddress != 0 && (target.dccControl & 0x3ff80u) == 0 && (target.pipeBankXor & ~0xcf00u) == 0, "multisampled DCC address, color transform, lossy mode or XOR is not implemented");
    Require(dcc.size() == MultisampledDccBytes(target), "multisampled DCC metadata snapshot size mismatch");
    Require(std::ranges::all_of(dcc, [&](std::byte key) { return key == dcc.front(); }), "mixed multisampled DCC metadata is not implemented");
    Require(target.cmaskAddress == 0 ? cmask.empty() && target.cmaskBytes == 0 : cmask.size() == target.cmaskBytes && target.cmaskBytes == CmaskBytes(target.extent.width, target.extent.height), "multisampled DCC CMASK snapshot size mismatch");
    if (!cmask.empty() && target.cmaskFastClear) {
        const auto code = std::to_integer<std::uint32_t>(cmask.front());
        const auto expanded = target.samples == 2 ? 0xddu : target.samples == 4 ? 0xeeu : 0xffu;
        Require(std::ranges::all_of(cmask, [&](std::byte key) { return key == cmask.front(); }) && (code == 0xccu || code == expanded), "multisampled DCC CMASK compression or register clear is not implemented");
    }
    if (dcc.front() == std::byte{0x10}) return singleClearColor(target);
    DccKeys keys;
    switch (std::to_integer<std::uint32_t>(dcc.front())) {
        case 0x20u: return fastClearColor(target);
        case 0x00u: keys = DccKeys::Clear0000; break;
        case 0x40u: keys = DccKeys::Clear0001; break;
        case 0x80u: keys = DccKeys::Clear1110; break;
        case 0xc0u: keys = DccKeys::Clear1111; break;
        default: throw std::runtime_error("initial multisampled DCC contents are not a supported uniform fast clear");
    }
    std::array<std::byte, 16> texels{};
    Require(FillDccClear(target.format, keys, target.dccAlphaOnMsb, texels), "multisampled DCC clear format is not implemented");
    std::array<std::uint32_t, 4> pattern{};
    std::memcpy(pattern.data(), texels.data(), texels.size());
    VkClearColorValue clear{};
    const bool repeated = std::ranges::all_of(pattern, [&](std::uint32_t word) { return word == pattern.front(); });
    Require(ClearColorForTexel(target.format, target.elementBytes, pattern, clear) || (repeated && MultisampledFillClearColor(target, pattern.front(), clear)), "multisampled DCC fast clear has no exact host value");
    return clear;
}

bool MultisampledFillClearColor(const ColorTarget& target, std::uint32_t fill, VkClearColorValue& clear) {
    const std::array<std::uint32_t, 4> pattern{fill, fill, fill, fill};
    VkFormat unorm = VK_FORMAT_UNDEFINED;
    switch (target.format) {
        case VK_FORMAT_R8G8B8A8_SRGB: unorm = VK_FORMAT_R8G8B8A8_UNORM; break;
        case VK_FORMAT_B8G8R8A8_SRGB: unorm = VK_FORMAT_B8G8R8A8_UNORM; break;
        case VK_FORMAT_A8B8G8R8_SRGB_PACK32: unorm = VK_FORMAT_A8B8G8R8_UNORM_PACK32; break;
        default: return ClearColorForTexel(target.format, target.elementBytes, pattern, clear);
    }
    if (!ClearColorForTexel(unorm, target.elementBytes, pattern, clear)) return false;
    return std::all_of(clear.float32, clear.float32 + 3, [](float value) { return value == 0.0f || value == 1.0f; });
}

MultisampledColorFill::MultisampledColorFill(const ColorTarget& target) : address(target.address), bytes(MultisampledColorBytes(target)) {}

void MultisampledColorFill::NoteFill(std::uint64_t fillAddress, std::size_t fillBytes, std::uint32_t pattern) {
    if (bytes == 0 ? fillAddress > address || address >= fillAddress + fillBytes : fillAddress >= address + bytes || address >= fillAddress + fillBytes) return;
    ++noted;
    char text[192];
    if (bytes == 0) {
        std::snprintf(text, sizeof(text), "a fill of 0x%llx+0x%zx covers the color memory at 0x%llx of a multisampled target whose footprint is not modeled", static_cast<unsigned long long>(fillAddress), fillBytes, static_cast<unsigned long long>(address));
        refusal = text;
        whole = noted;
        return;
    }
    if (fillAddress > address || fillAddress + fillBytes < address + bytes) {
        std::snprintf(text, sizeof(text), "a fill of 0x%llx+0x%zx partly covers the color memory 0x%llx+0x%llx of a multisampled target, leaving its samples mixed", static_cast<unsigned long long>(fillAddress), fillBytes, static_cast<unsigned long long>(address), static_cast<unsigned long long>(bytes));
        refusal = text;
        Add(partial, {fillAddress, fillAddress + fillBytes, noted});
        return;
    }
    refusal.clear();
    if (filled != pattern) {
        unlikeWhole = whole;
        betweenWhole.clear();
    }
    for (const auto& fill : partial) Add(betweenWhole, fill);
    partial.clear();
    whole = noted;
    filled = pattern;
}

std::optional<std::uint32_t> MultisampledColorFill::TakeFill(std::span<const std::pair<std::uint64_t, std::uint64_t>> kept) {
    const bool held = !partial.empty() && std::ranges::all_of(partial, [&](const auto& fill) {
        return std::ranges::any_of(kept, [&](const auto& range) { return range.first <= std::max(fill.begin, address) && std::min(fill.end, address + bytes) <= range.second; });
    });
    Require(refusal.empty() || held, refusal);
    return std::exchange(filled, std::nullopt);
}

void MultisampledColorFill::Add(std::vector<Partial>& fills, const Partial& fill) {
    std::erase_if(fills, [&](const Partial& earlier) { return fill.begin <= earlier.begin && earlier.end <= fill.end; });
    fills.push_back(fill);
}

std::uint64_t MultisampledColorFill::NewestOver(std::span<const Partial> fills, std::uint64_t begin, std::uint64_t end) {
    std::uint64_t newest = 0u;
    for (const auto& fill : fills) {
        if (fill.Overlaps(begin, end)) newest = std::max(newest, fill.note);
    }
    return newest;
}

std::uint64_t MultisampledColorFill::NotedOver(std::uint64_t begin, std::uint64_t end) const {
    return std::max(whole, NewestOver(partial, begin, end));
}

std::uint64_t MultisampledColorFill::UnlikeOver(std::uint64_t begin, std::uint64_t end) const {
    return std::max({unlikeWhole, NewestOver(betweenWhole, begin, end), NewestOver(partial, begin, end)});
}

bool MultisampledColorFill::StoredOver(std::uint64_t begin, std::uint64_t end) const {
    return begin < end && std::ranges::any_of(partial, [&](const Partial& fill) { return fill.begin <= begin && end <= fill.end; });
}

bool MultisampledColorFill::MixedOver(std::uint64_t begin, std::uint64_t end) const {
    return !refusal.empty() && (partial.empty() || std::ranges::any_of(partial, [&](const Partial& fill) { return fill.Overlaps(begin, end); }));
}

void MultisampledColorFill::Discard() {
    refusal.clear();
    partial.clear();
    filled.reset();
}

bool TakeMultisampledClear(MultisampledCmask& cmask, MultisampledColorFill& colorFill, const ColorTarget& use, VkClearColorValue& clear, std::span<const std::pair<std::uint64_t, std::uint64_t>> kept) {
    if (cmask.TakeClear()) {
        colorFill.Discard();
        clear = fastClearColor(use);
        return true;
    }
    const auto fill = colorFill.TakeFill(kept);
    if (!fill) return false;
    Require(MultisampledFillClearColor(use, *fill, clear), "a fill over the color memory of a multisampled target has no exact clear value in its format");
    return true;
}

static void claimCompressedOwners(const Context& context, const ColorTarget& target, std::size_t bytes, MultisampleStoreClaims& claims) {
    const auto compressed = [](const ColorTarget& color) { return color.dccAddress != 0u || color.cmaskAddress != 0u || color.fmaskCompression; };
    if (compressed(target) || target.tileMode != ColorTileMode::RenderTarget) return;
    const auto& attachments = drawAttachments();
    TargetsLock lock;
    for (const auto& owner : targets()) {
        const auto& held = owner->target;
        if (!owner->active->load(std::memory_order_acquire) || owner->context.device != context.device || !compressed(held) || held.address == target.address) continue;
        if (!footprintOverlaps(*owner, target.address, bytes) || std::ranges::find(attachments, owner->active.get()) != attachments.end()) continue;
        if (!claims.ClaimOwner({owner->use, &owner->use->claimed})) continue;
        static std::atomic<int> reports{0};
        if (reports.fetch_add(1) < 8) std::fprintf(stderr, "[gpu] a new multisampled color target 0x%llx+0x%zx takes the memory of compressed multisampled color target 0x%llx+0x%llx (%u samples)\n", static_cast<unsigned long long>(target.address), bytes, static_cast<unsigned long long>(held.address), static_cast<unsigned long long>(guardedColorBytes(held)), held.samples);
    }
}

void PrepareMultisampleTargetForDraw_nid_no_patch(const Context& context, const ColorTarget& target, bool drawn) {
    std::lock_guard gpu(GuestMemory::GpuMutex());
    {
        TargetsLock lock;
        discardRetiredTargets();
        if (std::ranges::any_of(targets(), [&](const auto& candidate) { return candidate->context.device == context.device && candidate->Serves(target); })) return;
        requireNoTextureHost(context, target);
    }
    if (target.dccAddress != 0u || target.cmaskFastClear) return;
    Require(singleSliceAtBase(target), "initial multisample array, volume or mip contents are not implemented");
    Require(FindGuestColorTargetFormat(target.format, target.elementBytes).has_value(), "initial multisample color format or element size is unsupported");
    Require(target.elementBytes != 0u && target.elementBytes <= 16u && 16u % target.elementBytes == 0u, "initial multisample color texel size is not implemented");
    const auto bytes = MultisampledColorBytes(target);
    Require(bytes != 0u && bytes <= std::numeric_limits<std::size_t>::max() && target.address <= std::numeric_limits<std::uint64_t>::max() - bytes, "initial multisample color footprint is not implemented");
    const auto requireNoColorOwner = [&] {
        std::shared_lock guardLock(guardedMutex());
        Require(std::ranges::none_of(guarded(), [&](const GuardedRange& range) { return range.active->load(std::memory_order_acquire) && target.address < range.address + range.bytes && range.address < target.address + bytes; }), "initial multisample color contents overlap another native owner");
    };
    const auto requireUnowned = [&] {
        Require(!ResidentDepthGuardOverlaps_nid_no_patch(target.address, static_cast<std::size_t>(bytes)), "initial multisample color contents overlap resident native depth");
        requireNoColorOwner();
    };
    if (ResidentDepthGuardOverlaps_nid_no_patch(target.address, static_cast<std::size_t>(bytes))) requireNoColorOwner();
    Require(GuestMemory::Accessible(reinterpret_cast<const void*>(target.address), static_cast<std::size_t>(bytes)), "initial multisample color contents are not fully mapped");
    RequireNoResidentDepthRead_nid_no_patch(target.address, static_cast<std::size_t>(bytes), std::nullopt, true, DepthReadCause::Attachment);
    MultisampleStoreClaims claims;
    if (drawn) claimCompressedOwners(context, target, static_cast<std::size_t>(bytes), claims);
    SynchronizeMultisampleTargetRead_nid_no_patch(target.address, static_cast<std::size_t>(bytes));
    claims.Commit();
    requireUnowned();
    GuestMemory::MaterializeKnownZero(target.address, static_cast<std::size_t>(bytes));
    std::vector<std::byte> snapshot(static_cast<std::size_t>(bytes));
    GuestMemory::Read(target.address, snapshot);
    requireUnowned();
    Require(GuestMemory::CompareMapped(target.address, snapshot) == GuestMemory::Compare::Equal, "initial multisample color contents changed during capture");
    std::optional<VkClearColorValue> clear;
    if (std::equal(snapshot.begin() + target.elementBytes, snapshot.end(), snapshot.begin())) {
        std::array<std::uint32_t, 4> pattern{};
        auto texels = std::as_writable_bytes(std::span(pattern));
        for (std::size_t offset = 0u; offset < texels.size(); offset += target.elementBytes) std::memcpy(texels.data() + offset, snapshot.data(), target.elementBytes);
        VkClearColorValue value{};
        if (ClearColorForTexel(target.format, target.elementBytes, pattern, value)) clear = value;
    }
    std::shared_ptr<Buffer> upload;
    if (!clear) {
        Require(target.cmaskAddress == 0u, "initial multisample color contents with CMASK require a modeled metadata import");
        Require(!target.fmaskCompression, "nonuniform compressed multisample color import is not implemented");
        Require(target.tileMode == ColorTileMode::RenderTarget, "nonuniform initial multisample color tiling is not implemented");
        const MultisampleTextureLayout layout(TextureTileMode::kR64KBX, target.elementBytes, target.samples, target.extent.width, target.extent.height, 1u, target.pipeBankXor);
        Require(layout.Bytes() == bytes && layout.LinearBytes() / target.elementBytes <= std::numeric_limits<std::uint32_t>::max(), "initial multisample color layout and footprint differ");
        upload = stageGuestSamples(context, layout, snapshot);
    }
    TargetsLock lock;
    requireUnowned();
    Require(GuestMemory::CompareMapped(target.address, snapshot) == GuestMemory::Compare::Equal, "initial multisample color contents changed during upload preparation");
    acquire(context, target, clear, std::move(upload), std::move(snapshot));
}

SampleOrderTarget MultisampleTargetOrderTarget(const Context& context, const ColorTarget& target) {
    storeEarlierStorageResults(target);
    const DccPublication publication(target);
    TargetsLock lock;
    auto& found = acquire(context, target);
    found.drawn = true;
    ++found.contents;
    return {found.image, found.OrderView(), found.orderFormat, target.extent, target.samples, SampleOrderMethod::Storage, found.shared_from_this()};
}

VkImageView MultisampleTargetView(const Context& context, const ColorTarget& target, VkImage* image) {
    storeEarlierStorageResults(target);
    const DccPublication publication(target);
    TargetsLock lock;
    auto& acquired = acquire(context, target);
    acquired.drawn = true;
    ++acquired.contents;
    if (image != nullptr) *image = acquired.image;
    return acquired.View(target.format);
}

VkImageView MultisampleTargetView(const Context& context, const ColorTarget& target, std::shared_ptr<void>& owner, VkImage* image) {
    storeEarlierStorageResults(target);
    const DccPublication publication(target);
    TargetsLock lock;
    auto& acquired = acquire(context, target);
    acquired.drawn = true;
    ++acquired.contents;
    owner = acquired.shared_from_this();
    if (image != nullptr) *image = acquired.image;
    return acquired.View(target.format);
}

bool RepeatMultisampleTargetView(const Context& context, const ColorTarget& target, const std::shared_ptr<void>& owner, VkImage image, VkImageView view) {
    if (owner == nullptr || target.samples <= 1 || target.staged) return false;
    storeEarlierStorageResults(target);
    const DccPublication publication(target);
    TargetsLock lock;
    auto* existing = acquireExisting(context, target, static_cast<const MultisampleTarget*>(owner.get()), image);
    if (existing == nullptr || existing->View(target.format) != view) return false;
    existing->drawn = true;
    ++existing->contents;
    return true;
}

void KeepMultisampleTarget_nid_no_patch(const std::shared_ptr<void>& owner) {
    std::static_pointer_cast<MultisampleTarget>(owner)->Keep();
}

std::shared_ptr<void> ResidentMultisampleOwner(const Context& context, const ColorTarget& target) {
    TargetsLock lock;
    for (const auto& owner : targets()) {
        if (owner->active->load(std::memory_order_acquire) && owner->context.device == context.device && owner->Serves(target)) return owner;
    }
    return nullptr;
}

namespace {

bool redBlueSwapped(VkFormat rendered, VkFormat sampled) {
    const auto pair = [&](VkFormat a, VkFormat b) { return (rendered == a && sampled == b) || (rendered == b && sampled == a); };
    return pair(VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM) || pair(VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB) || pair(VK_FORMAT_B8G8R8A8_SNORM, VK_FORMAT_R8G8B8A8_SNORM) || pair(VK_FORMAT_B8G8R8A8_UINT, VK_FORMAT_R8G8B8A8_UINT) || pair(VK_FORMAT_B8G8R8A8_SINT, VK_FORMAT_R8G8B8A8_SINT);
}

VkComponentMapping swapRedBlue(VkComponentMapping components) {
    const auto swapped = [](VkComponentSwizzle swizzle, VkComponentSwizzle identity) {
        if (swizzle == VK_COMPONENT_SWIZZLE_IDENTITY) swizzle = identity;
        if (swizzle == VK_COMPONENT_SWIZZLE_R) return VK_COMPONENT_SWIZZLE_B;
        if (swizzle == VK_COMPONENT_SWIZZLE_B) return VK_COMPONENT_SWIZZLE_R;
        return swizzle;
    };
    return {swapped(components.r, VK_COMPONENT_SWIZZLE_R), swapped(components.g, VK_COMPONENT_SWIZZLE_G), swapped(components.b, VK_COMPONENT_SWIZZLE_B), swapped(components.a, VK_COMPONENT_SWIZZLE_A)};
}

bool sameStorageForm(const Context& context, VkFormat rendered, VkFormat requested) {
    if (rendered == requested) return true;
    const auto storage = guestStorageForm(context, rendered);
    return storage != VK_FORMAT_UNDEFINED && storage == guestStorageForm(context, requested);
}

VkFormat sampledFormat(const Context& context, std::uint32_t guestFormat) {
    Require(!IsUnpackedDepthStencilFormat(guestFormat), "sampling a multisampled texture of packed depth-stencil format " + std::to_string(guestFormat) + " is not implemented");
    return IsRepackedTextureFormat(guestFormat) ? ResolveTextureFormat(guestFormat) : SampledTextureFormat(context, guestFormat);
}

void requireDccAlphaPlacement(const ColorTarget& rendered, const GuestTextureResource& resource, const char* access) {
    if (rendered.dccAddress == 0 || resource.dccAddress != rendered.dccAddress || resource.dccAlphaOnMsb == rendered.dccAlphaOnMsb) return;
    char text[320];
    std::snprintf(text, sizeof(text), "AGC graphics: %s multisampled DCC color target 0x%llx through a T# whose DCC alpha placement (ALPHA_IS_ON_MSB %d) differs from the target's is not implemented", access, static_cast<unsigned long long>(resource.baseAddress), resource.dccAlphaOnMsb ? 1 : 0);
    throw std::runtime_error(text);
}

}

std::shared_ptr<Texture> MultisampleTargetTexture(const Context& context, const GuestTextureResource& resource, VkComponentMapping components, VkImageViewType viewType) {
    flushDepthPlanesUnder(resource);
    TargetsLock lock;
    discardRetiredTargets();
    const auto format = sampledFormat(context, resource.format);
    const MultisampleTarget* other = nullptr;
    for (const auto& target : targets()) {
        if (!target->active->load(std::memory_order_acquire)) continue;
        if (target->context.device != context.device || target->target.surfaceAddress != resource.baseAddress) continue;
        const auto& rendered = target->target;
        if (rendered.eqaaFragments != 0) throw std::runtime_error(eqaaReadRefusal("sampling", rendered, resource));
        requireDccAlphaPlacement(rendered, resource, "sampling");
        const bool sameShape = rendered.extent.width == resource.width && rendered.extent.height == resource.height && rendered.samples == resource.samples && rendered.mip == 0;
        if (sameShape && rendered.format == format) return target->Sampled(components, viewType);
        if (sameShape && redBlueSwapped(rendered.format, format)) return target->Sampled(swapRedBlue(components), viewType);
        if (sameShape && rendered.elementBytes == BytesPerElement(resource.format) && target->Reinterpretable(format)) return target->SampledAs(format, components, viewType);
        other = target.get();
    }
    if (other == nullptr) {
        Require(Recorder::Active() != nullptr, "a multisampled texture is only sampled by recorded draws and dispatches");
        return createFilled(context, resource, format, "sampling", false).Sampled(components, viewType);
    }
    char text[320];
    std::snprintf(text, sizeof(text), "AGC graphics: sampling multisampled color target 0x%llx (%ux%u, %u samples, vk format %d) as a %ux%u texture of %u samples and guest format %u (vk %d) is not implemented", static_cast<unsigned long long>(resource.baseAddress), other->target.extent.width, other->target.extent.height, other->target.samples, static_cast<int>(other->target.format), resource.width, resource.height, resource.samples, resource.format, static_cast<int>(format));
    throw std::runtime_error(text);
}

std::shared_ptr<Texture> MultisampleTargetFirstSample(const Context& context, const GuestTextureResource& resource, VkComponentMapping components) {
    flushDepthPlanesUnder(resource);
    TargetsLock lock;
    discardRetiredTargets();
    const auto format = sampledFormat(context, resource.format);
    const MultisampleTarget* other = nullptr;
    for (const auto& target : targets()) {
        if (!target->active->load(std::memory_order_acquire)) continue;
        if (target->context.device != context.device || target->target.surfaceAddress != resource.baseAddress) continue;
        const auto& rendered = target->target;
        requireDccAlphaPlacement(rendered, resource, "reading sample 0 of");
        const bool sameShape = rendered.extent.width == resource.width && rendered.extent.height == resource.height && rendered.samples == resource.samples && rendered.mip == 0;
        if (sameShape && rendered.format == format) return target->FirstSample(components);
        if (sameShape && redBlueSwapped(rendered.format, format)) return target->FirstSample(swapRedBlue(components));
        other = target.get();
    }
    if (other == nullptr) {
        Require(Recorder::Active() != nullptr, "a multisampled texture is only sampled by recorded draws and dispatches");
        return createFilled(context, resource, format, "sampling", false).FirstSample(components);
    }
    char text[320];
    std::snprintf(text, sizeof(text), "AGC graphics: reading sample 0 of multisampled color target 0x%llx (%ux%u, %u samples, vk format %d) as a %ux%u texture of %u samples and guest format %u (vk %d) is not implemented", static_cast<unsigned long long>(resource.baseAddress), other->target.extent.width, other->target.extent.height, other->target.samples, static_cast<int>(other->target.format), resource.width, resource.height, resource.samples, resource.format, static_cast<int>(format));
    throw std::runtime_error(text);
}

void MaterializeMultisampleTargetClear(const Context& context, const ColorTarget& target) {
    storeEarlierStorageResults(target);
    const DccPublication publication(target);
    TargetsLock lock;
    acquire(context, target);
}

std::vector<std::byte> ReadMultisampleTargetSamples_nid_no_patch(const Context& context, const ColorTarget& target) {
    std::lock_guard gpu(GuestMemory::GpuMutex());
    return snapshotTarget(context, target)->ReadSamples();
}

MultisampleColorSnapshot ReadMultisampleTargetColorSnapshot_nid_no_patch(const Context& context, const ColorTarget& target) {
    std::lock_guard gpu(GuestMemory::GpuMutex());
    return snapshotTarget(context, target)->ColorSnapshot();
}

static void publishTargetColor(const Context& context, const ColorTarget& target, bool retireChanged) {
    std::lock_guard gpu(GuestMemory::GpuMutex());
    const auto owner = snapshotTarget(context, target);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> kept;
    const auto retireReusedOwner = [&] {
        const auto colorBytes = guardedColorBytes(owner->target);
        Require(colorBytes <= std::numeric_limits<std::size_t>::max() && colorBytes <= std::numeric_limits<std::uint64_t>::max() - target.address, "reused color publication range overflows");
        const auto bytes = static_cast<std::size_t>(colorBytes);
        const auto used = owner->use->writes.load(std::memory_order_acquire);
        kept.clear();
        if (!owner->use->claimed.load(std::memory_order_acquire) && (used == 0 || !GuestMemory::Watched(target.address, bytes) || (GuestMemory::UnchangedSinceCollected(target.address, bytes, used) && !GuestMemory::StoredOver(target.address, bytes, used)))) return false;
        auto retire = retireChanged;
        if (!retireChanged && !owner->use->claimed.load(std::memory_order_acquire) && GuestMemory::UnchangedSinceCollected(target.address, bytes, used)) {
            auto stored = GuestMemory::DriverStoredRanges_nid_no_patch(target.address, bytes, used);
            const std::pair whole{target.address, target.address + bytes};
            const bool known = stored && !stored->empty();
            if (known && !(stored->size() == 1u && stored->front() == whole)) {
                kept = std::move(*stored);
                return false;
            }
            retire = known;
        }
        if (!retire) return true;
        {
            std::unique_lock lock(guardedMutex());
            owner->active->store(false, std::memory_order_release);
            std::erase_if(guarded(), [&](const auto& range) { return range.active == owner->active; });
            guardedGeneration().fetch_add(1, std::memory_order_release);
            anyGuarded().store(!guarded().empty(), std::memory_order_release);
        }
        UpdateResidentImageUnmapObserver_nid_no_patch();
        return true;
    };
    if (retireReusedOwner()) return;
    const auto snapshot = owner->ColorSnapshot(kept);
    if (retireReusedOwner()) return;
    Require(kept == snapshot.kept, "driver stores over guest color changed during native multisample snapshot");
    const auto bytes = snapshot.current.size();
    Require(bytes <= std::numeric_limits<std::uint64_t>::max() - target.address, "guest color publication range overflows");
    RequireNoResidentDepthRead_nid_no_patch(target.address, bytes);
    {
        std::shared_lock lock(guardedMutex());
        for (const auto& range : guarded()) {
            if (range.active == owner->active || !range.active->load(std::memory_order_acquire)) continue;
            Require(target.address >= range.address + range.bytes || range.address >= target.address + bytes, "another native color owner overlaps guest color publication");
        }
    }
    owner->PublishColorSnapshot(snapshot);
    {
        std::lock_guard lock(targetsMutex());
        discardRetiredTargets();
    }
    {
        std::unique_lock lock(guardedMutex());
        std::erase_if(guarded(), [&](const auto& range) { return range.active == owner->active; });
        guardedGeneration().fetch_add(1, std::memory_order_release);
        anyGuarded().store(!guarded().empty(), std::memory_order_release);
    }
    UpdateResidentImageUnmapObserver_nid_no_patch();
}

void PublishMultisampleTargetColor_nid_no_patch(const Context& context, const ColorTarget& target) {
    publishTargetColor(context, target, true);
}

static void publishColorOwners(const std::vector<std::shared_ptr<std::atomic<bool>>>& overlapping, bool retireChanged);

void SynchronizeMultisampleTargetRead_nid_no_patch(std::uint64_t address, std::size_t bytes) {
    if (bytes == 0u) return;
    Require(bytes <= std::numeric_limits<std::uint64_t>::max() - address, "native multisample read range overflows");
    RequireNoResidentDepthRead_nid_no_patch(address, bytes);
    if (!anyGuarded().load(std::memory_order_acquire)) return;
    std::vector<std::shared_ptr<std::atomic<bool>>> overlapping;
    {
        std::shared_lock lock(guardedMutex());
        for (const auto& range : guarded()) {
            if (!range.active->load(std::memory_order_acquire) || address >= range.address + range.bytes || range.address >= address + bytes) continue;
            overlapping.push_back(range.active);
        }
    }
    if (overlapping.empty()) return;
    Require(!targetsMutexHeld, "native multisample publication while holding the target list lock is not implemented");
    std::lock_guard gpu(GuestMemory::GpuMutex());
    Require(!Recorder::InCompletion(), "native multisample publication during a recorder completion is not implemented");
    publishColorOwners(overlapping, true);
    RequireNoMultisampleTarget(address, bytes, "a CPU read");
}

static void publishColorOwners(const std::vector<std::shared_ptr<std::atomic<bool>>>& overlapping, bool retireChanged) {
    std::vector<std::shared_ptr<MultisampleTarget>> owners;
    {
        std::lock_guard lock(targetsMutex());
        for (const auto& target : targets()) {
            if (!target->active->load(std::memory_order_acquire)) continue;
            if (std::find(overlapping.begin(), overlapping.end(), target->active) != overlapping.end()) owners.push_back(target);
        }
    }
    for (const auto& owner : owners) {
        if (owner->CanPublishColor()) publishTargetColor(owner->context, owner->target, retireChanged);
    }
}

static std::vector<const std::atomic<bool>*>& drawAttachments() {
    struct DrawAttachmentsStorage {};
    return HostThreadLocal<std::vector<const std::atomic<bool>*>, DrawAttachmentsStorage>();
}

DrawMultisampleAttachments::DrawMultisampleAttachments(std::span<const std::shared_ptr<void>> owners) : restore(drawAttachments().size()) {
    auto& attachments = drawAttachments();
    for (const auto& owner : owners) {
        if (owner != nullptr) attachments.push_back(static_cast<const MultisampleTarget*>(owner.get())->active.get());
    }
}

DrawMultisampleAttachments::~DrawMultisampleAttachments() {
    drawAttachments().resize(restore);
}

void PublishMultisampleColorUnderGpuRead_nid_no_patch(std::uint64_t address, std::size_t bytes) {
    if (bytes == 0 || !anyGuarded().load(std::memory_order_acquire) || !mayOverlapGuarded(address, bytes)) return;
    if (targetsMutexHeld || Recorder::InCompletion()) return;
    std::vector<std::shared_ptr<std::atomic<bool>>> overlapping;
    {
        const auto& attachments = drawAttachments();
        std::shared_lock lock(guardedMutex());
        for (const auto& range : guarded()) {
            if (range.fmask || !range.active->load(std::memory_order_acquire) || address >= range.address + range.bytes || range.address >= address + bytes) continue;
            if (!range.use->hostOnly.load(std::memory_order_acquire) || range.use->claimed.load(std::memory_order_acquire)) continue;
            if (std::find(attachments.begin(), attachments.end(), range.active.get()) != attachments.end()) continue;
            overlapping.push_back(range.active);
        }
    }
    if (overlapping.empty()) return;
    std::lock_guard gpu(GuestMemory::GpuMutex());
    try {
        publishColorOwners(overlapping, false);
    } catch (const std::runtime_error& error) {
        if (NoteResultWarning(ResultWarning::MultisampleTargetNotPublished) == 0) std::fprintf(stderr, "[gpu] a multisampled color target under a GPU read of 0x%llx+0x%zx was not published: %s\n", static_cast<unsigned long long>(address), bytes, error.what());
    }
}

VkImageView MultisampleTargetStorageView(const Context& context, const GuestTextureResource& resource, bool uintStorage) {
    flushDepthPlanesUnder(resource);
    TargetsLock lock;
    discardRetiredTargets();
    const auto format = ResolveTextureFormat(resource.format);
    const MultisampleTarget* other = nullptr;
    for (const auto& target : targets()) {
        if (!target->active->load(std::memory_order_acquire)) continue;
        if (target->context.device != context.device || target->target.surfaceAddress != resource.baseAddress) continue;
        const auto& rendered = target->target;
        if (rendered.eqaaFragments != 0) throw std::runtime_error(eqaaReadRefusal("storage image access to", rendered, resource));
        requireDccAlphaPlacement(rendered, resource, "storage image access to");
        if (sameStorageForm(context, rendered.format, format) && rendered.extent.width == resource.width && rendered.extent.height == resource.height && rendered.samples == resource.samples && rendered.mip == 0) {
            if (!holdHostOnly(*target)) continue;
            return target->Storage(StorageFormatForGuest(context, resource.format), uintStorage);
        }
        other = target.get();
    }
    if (other == nullptr) {
        Require(Recorder::Active() != nullptr, "a multisampled color target is only written by recorded dispatches");
        return createFilled(context, resource, format, "writing", true).Storage(StorageFormatForGuest(context, resource.format), uintStorage);
    }
    char text[320];
    std::snprintf(text, sizeof(text), "AGC graphics: storage image access to multisampled color target 0x%llx (%ux%u, %u samples, vk format %d) as a %ux%u texture of %u samples and guest format %u (vk %d) is not implemented", static_cast<unsigned long long>(resource.baseAddress), other->target.extent.width, other->target.extent.height, other->target.samples, static_cast<int>(other->target.format), resource.width, resource.height, resource.samples, resource.format, static_cast<int>(format));
    throw std::runtime_error(text);
}

bool MultisampleTargetStorable(const Context& context, const ColorTarget& target) {
    TargetsLock lock;
    return std::any_of(targets().begin(), targets().end(), [&](const auto& candidate) {
        return candidate->active->load(std::memory_order_acquire) && candidate->context.device == context.device && sameTarget(candidate->target, target) && candidate->Storable();
    });
}

namespace {

bool probeResolveFollowsView(const Context& context, VkFormat viewFormat, VkFormat imageFormat, std::uint32_t samples, std::uint32_t elementBytes, std::string& failure) {
    if (auto* recorder = Recorder::Active(); recorder != nullptr && recorder->Device() == context.device) recorder->Sync();
    bool follows = false;
    std::array<VkImageView, 2> sourceViews{};
    std::array<VkImageView, 2> resolveViews{};
    VkRenderPass pass = VK_NULL_HANDLE;
    std::array<VkFramebuffer, 2> framebuffers{};
    std::array<std::shared_ptr<OwnedImage>, 2> sources;
    std::array<std::shared_ptr<OwnedImage>, 2> resolved;
    try {
        constexpr VkExtent3D extent{8u, 8u, 1u};
        const auto make = [&](VkFormat format, std::uint32_t count, VkImageUsageFlags usage, VkImageCreateFlags flags) {
            VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            info.flags = flags;
            info.imageType = VK_IMAGE_TYPE_2D;
            info.format = format;
            info.extent = extent;
            info.mipLevels = 1;
            info.arrayLayers = 1;
            info.samples = static_cast<VkSampleCountFlagBits>(count);
            info.tiling = VK_IMAGE_TILING_OPTIMAL;
            info.usage = usage;
            info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            auto owned = std::make_shared<OwnedImage>(context, VK_NULL_HANDLE, VK_NULL_HANDLE);
            VkImage image = VK_NULL_HANDLE;
            Check(context.Function<PFN_vkCreateImage>("vkCreateImage")(context.device, &info, nullptr, &image), "vkCreateImage resolve view probe");
            owned->image = image;
            owned->Allocate(context, info, "vkAllocateMemory resolve view probe");
            Check(context.Function<PFN_vkBindImageMemory>("vkBindImageMemory")(context.device, image, owned->allocation.Memory(), owned->allocation.Offset()), "vkBindImageMemory resolve view probe");
            return owned;
        };
        const auto view = [&](VkImage image, VkImageView& created) {
            VkImageViewUsageCreateInfo usage{VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO};
            usage.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
            VkImageViewCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            info.pNext = &usage;
            info.image = image;
            info.viewType = VK_IMAGE_VIEW_TYPE_2D;
            info.format = viewFormat;
            info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            Check(context.Function<PFN_vkCreateImageView>("vkCreateImageView")(context.device, &info, nullptr, &created), "vkCreateImageView resolve view probe");
        };
        for (auto& source : sources) source = make(viewFormat, samples, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0);
        resolved[0] = make(imageFormat, 1u, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT);
        resolved[1] = make(viewFormat, 1u, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0);
        for (std::size_t index = 0; index < resolved.size(); ++index) {
            view(sources[index]->image, sourceViews[index]);
            view(resolved[index]->image, resolveViews[index]);
        }
        std::array<VkAttachmentDescription, 2> attachments{};
        attachments[0].format = viewFormat;
        attachments[0].samples = static_cast<VkSampleCountFlagBits>(samples);
        attachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        attachments[1].format = viewFormat;
        attachments[1].samples = VK_SAMPLE_COUNT_1_BIT;
        attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        for (auto& attachment : attachments) {
            attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            attachment.finalLayout = VK_IMAGE_LAYOUT_GENERAL;
        }
        const VkAttachmentReference color{0, VK_IMAGE_LAYOUT_GENERAL};
        const VkAttachmentReference resolve{1, VK_IMAGE_LAYOUT_GENERAL};
        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &color;
        subpass.pResolveAttachments = &resolve;
        VkRenderPassCreateInfo passInfo{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        passInfo.attachmentCount = static_cast<std::uint32_t>(attachments.size());
        passInfo.pAttachments = attachments.data();
        passInfo.subpassCount = 1;
        passInfo.pSubpasses = &subpass;
        Check(context.Function<PFN_vkCreateRenderPass>("vkCreateRenderPass")(context.device, &passInfo, nullptr, &pass), "vkCreateRenderPass resolve view probe");
        const auto texels = static_cast<std::size_t>(extent.width) * extent.height * elementBytes;
        Buffer linear(context, texels * resolved.size(), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        CommandBatch batch(context);
        const auto commands = batch.Handle();
        for (std::size_t index = 0; index < resolved.size(); ++index) {
            const std::array<VkImageView, 2> views{sourceViews[index], resolveViews[index]};
            VkFramebufferCreateInfo framebufferInfo{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            framebufferInfo.renderPass = pass;
            framebufferInfo.attachmentCount = static_cast<std::uint32_t>(views.size());
            framebufferInfo.pAttachments = views.data();
            framebufferInfo.width = extent.width;
            framebufferInfo.height = extent.height;
            framebufferInfo.layers = 1;
            Check(context.Function<PFN_vkCreateFramebuffer>("vkCreateFramebuffer")(context.device, &framebufferInfo, nullptr, &framebuffers[index]), "vkCreateFramebuffer resolve view probe");
            std::array<VkClearValue, 2> clears{};
            clears[0].color.float32[0] = 1.0f;
            clears[0].color.float32[3] = 1.0f;
            VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            begin.renderPass = pass;
            begin.framebuffer = framebuffers[index];
            begin.renderArea = {{0, 0}, {extent.width, extent.height}};
            begin.clearValueCount = static_cast<std::uint32_t>(clears.size());
            begin.pClearValues = clears.data();
            context.Function<PFN_vkCmdBeginRenderPass>("vkCmdBeginRenderPass")(commands, &begin, VK_SUBPASS_CONTENTS_INLINE);
            context.Function<PFN_vkCmdEndRenderPass>("vkCmdEndRenderPass")(commands);
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
            VkBufferImageCopy region{};
            region.bufferOffset = texels * index;
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = extent;
            context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, resolved[index]->image, VK_IMAGE_LAYOUT_GENERAL, linear.Handle(), 1, &region);
        }
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        batch.SubmitAndWait();
        linear.Invalidate();
        follows = std::memcmp(linear.Bytes().data(), linear.Bytes().data() + texels, texels) == 0;
    } catch (const std::exception& error) {
        failure = error.what();
        if (failure.empty()) failure = "no reason given";
    } catch (...) {
        failure = "not a standard exception";
    }
    if (!failure.empty()) follows = false;
    for (const auto framebuffer : framebuffers) {
        if (framebuffer != VK_NULL_HANDLE) context.Function<PFN_vkDestroyFramebuffer>("vkDestroyFramebuffer")(context.device, framebuffer, nullptr);
    }
    if (pass != VK_NULL_HANDLE) context.Function<PFN_vkDestroyRenderPass>("vkDestroyRenderPass")(context.device, pass, nullptr);
    for (const auto created : resolveViews) {
        if (created != VK_NULL_HANDLE) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, created, nullptr);
    }
    for (const auto created : sourceViews) {
        if (created != VK_NULL_HANDLE) context.Function<PFN_vkDestroyImageView>("vkDestroyImageView")(context.device, created, nullptr);
    }
    return follows;
}

bool resolveFollowsView(const Context& context, VkFormat viewFormat, VkFormat imageFormat, std::uint32_t samples, std::uint32_t elementBytes) {
    static const bool staged = std::getenv("APS5_STAGED_RESOLVE") != nullptr;
    if (staged) return false;
    static std::mutex mutex;
    static std::vector<std::pair<std::tuple<VkPhysicalDevice, VkFormat, VkFormat, std::uint32_t>, bool>> probes;
    const std::tuple key{context.physical, viewFormat, imageFormat, samples};
    {
        std::lock_guard lock(mutex);
        const auto cached = std::find_if(probes.begin(), probes.end(), [&](const auto& entry) { return entry.first == key; });
        if (cached != probes.end()) return cached->second;
    }
    std::string failure;
    const bool follows = probeResolveFollowsView(context, viewFormat, imageFormat, samples, elementBytes, failure);
    std::lock_guard lock(mutex);
    probes.emplace_back(key, follows);
    const std::string outcome = !failure.empty() ? "the probe failed (" + failure + "), resolved through a copy" : follows ? "follows the view, resolved directly" : "does not follow the view, resolved through a copy";
    std::fprintf(stderr, "[gpu] render-pass resolve of %u samples into a format %d view of a format %d image: %s\n", samples, static_cast<int>(viewFormat), static_cast<int>(imageFormat), outcome.c_str());
    return follows;
}

}

void ResolveMultisampleTarget(const Context& context, const ColorTarget& source, StorageTexture& destination, VkFormat format, std::uint32_t mip, std::uint32_t depthSlice) {
    storeEarlierStorageResults(source);
    const auto average = source.packing == ShaderRecompiler::ColorExportPacking::Float11_11_10 ? PackedAverage::Float11_11_10
        : source.packing == ShaderRecompiler::ColorExportPacking::Unorm4_4_4_4 ? PackedAverage::Unorm4_4_4_4
        : source.packing == ShaderRecompiler::ColorExportPacking::Unorm4_4_4_4Truncated ? PackedAverage::Unorm4_4_4_4Truncated
        : PackedAverage::None;
    const bool packed = average != PackedAverage::None;
    const auto imageFormat = destination.ImageFormat();
    const bool moltenVolume = context.driverId == VK_DRIVER_ID_MOLTENVK && destination.Descriptor().dimension == TextureDimension::k3D;
    const bool stage = !packed && (depthSlice != 0 || moltenVolume || (imageFormat != format && colorTwinFormat(context, imageFormat) != format && !resolveFollowsView(context, source.format, imageFormat, source.samples, source.elementBytes)));
    {
        const DccPublication publication(source);
        TargetsLock lock;
        auto& target = acquire(context, source);
        target.Keep();
        auto* averaging = packed ? &target.PackedResolve(average) : nullptr;
        const auto* staged = stage ? &target.ResolveCopy(source.format) : nullptr;
        const auto destinationView = staged != nullptr ? staged->view : destination.AttachmentView(format, mip, depthSlice);
        const std::array<VkImageView, 2> views{target.View(source.format), destinationView};
        auto framebuffer = averaging != nullptr ? nullptr : std::make_shared<Framebuffer>(context, target.ResolvePass(source.format), views, source.extent);
        std::shared_ptr<void> averaged;
        recordCommands(context, [&](VkCommandBuffer commands, Recorder* recorder) {
            RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT);
            if (averaging != nullptr) {
                averaged = averaging->RecordInto(commands, recorder, views[0], VK_IMAGE_LAYOUT_GENERAL, destinationView);
            } else {
                VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
                begin.renderPass = target.ResolvePass(source.format);
                begin.framebuffer = framebuffer->Handle();
                begin.renderArea = {{0, 0}, source.extent};
                context.Resolved(&DeviceFunctions::cmdBeginRenderPass, "vkCmdBeginRenderPass")(commands, &begin, VK_SUBPASS_CONTENTS_INLINE);
                context.Resolved(&DeviceFunctions::cmdEndRenderPass, "vkCmdEndRenderPass")(commands);
            }
            if (staged != nullptr) {
                RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
                const auto& descriptor = destination.Descriptor();
                VkImageCopy region{};
                region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, descriptor.dimension == TextureDimension::k3D ? 0u : descriptor.baseArray, 1};
                region.dstOffset.z = static_cast<std::int32_t>(depthSlice);
                region.extent = {source.extent.width, source.extent.height, 1};
                context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage")(commands, staged->image, VK_IMAGE_LAYOUT_GENERAL, destination.Image(), VK_IMAGE_LAYOUT_GENERAL, 1, &region);
            }
            RecordMemoryBarrier(context, commands, staged != nullptr ? VK_PIPELINE_STAGE_TRANSFER_BIT : VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, staged != nullptr ? VK_ACCESS_TRANSFER_WRITE_BIT : VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT);
            if (recorder != nullptr) {
                Recorder::CountBarriers(Recorder::CommandClass::Draw, staged != nullptr ? 3 : 2);
                if (framebuffer != nullptr) recorder->Keep(framebuffer);
            }
        });
    }
    destination.MarkDirty();
}

bool MultisampledColorFillAbsorbs(std::uint64_t address, std::size_t bytes, std::uint32_t pattern) {
    if (bytes == 0) return false;
    TargetsLock lock;
    bool absorbed = false;
    for (const auto& target : targets()) {
        VkClearColorValue clear{};
        if (!target->active->load(std::memory_order_acquire) || target->target.address != address || MultisampledColorBytes(target->target) != bytes || !MultisampledFillClearColor(target->target, pattern, clear)) continue;
        absorbed = holdHostOnly(*target) || absorbed;
    }
    return absorbed;
}

void NoteColorMetadataFill(std::uint64_t address, std::size_t bytes, std::uint32_t pattern) {
    TargetsLock lock;
    for (const auto& target : targets()) {
        if (!target->active->load(std::memory_order_acquire)) continue;
        target->NoteFill(address, bytes, pattern);
        if (target->htileBytes != 0 && address < target->htileAddress + target->htileBytes && target->htileAddress < address + bytes) {
            const auto clear = htileClearFill(target->target, htileRead(pattern, target->target.elementBytes));
            if (clear && address <= target->htileAddress && address + bytes >= target->htileAddress + target->htileBytes) {
                target->htileRefusal.clear();
                target->NoteFill(target->target.address, static_cast<std::size_t>(MultisampledColorBytes(target->target)), *clear);
            } else {
                char text[224];
                std::snprintf(text, sizeof(text), "a fill of 0x%llx+0x%zx with 0x%08x over the HTILE 0x%llx+0x%llx of a sampled multisampled depth-layout texture is not modeled", static_cast<unsigned long long>(address), bytes, pattern, static_cast<unsigned long long>(target->htileAddress), static_cast<unsigned long long>(target->htileBytes));
                target->htileRefusal = text;
            }
        }
        if (target->target.dccAddress != 0) {
            target->NoteMetadataFill(address, bytes, pattern);
            continue;
        }
        const auto before = target->cmask.Keys();
        target->cmask.NoteFill(address, bytes, pattern);
        if (before == DccKeys::Clear0000 || target->cmask.Keys() != DccKeys::Clear0000) continue;
        static std::atomic<int> reports{0};
        if (reports.fetch_add(1) < 8) std::fprintf(stderr, "[gpu] multisampled color target 0x%llx fast-cleared through its CMASK 0x%llx (fill 0x%llx+0x%zx)\n", static_cast<unsigned long long>(target->target.surfaceAddress), static_cast<unsigned long long>(target->target.cmaskAddress), static_cast<unsigned long long>(address), bytes);
    }
}

std::shared_ptr<Texture> MultisampleTargetFmaskTexture_nid_no_patch(const Context& context, const GuestTextureResource& resource, VkComponentMapping components) {
    TargetsLock lock;
    discardRetiredTargets();
    std::shared_ptr<MultisampleTarget> owner;
    for (const auto& candidate : targets()) {
        if (!candidate->active->load(std::memory_order_acquire) || candidate->context.device != context.device) continue;
        const auto& target = candidate->target;
        if (target.fmaskAddress != resource.baseAddress && (resource.fmaskCmaskAddress == 0u || target.cmaskAddress != resource.fmaskCmaskAddress)) continue;
        Require(owner == nullptr, "FMASK descriptor refers to more than one resident target");
        owner = candidate;
    }
    return owner != nullptr ? owner->FmaskSampled(resource, components) : nullptr;
}

void ClearMultisampleTargets(VkDevice device) {
    TargetsLock lock;
    std::erase_if(targets(), [&](const auto& target) { return target->context.device == device; });
    std::unique_lock guardLock(guardedMutex());
    const auto removed = std::erase_if(guarded(), [&](const auto& range) { return range.device == device; });
    if (removed != 0) {
        guardedGeneration().fetch_add(1, std::memory_order_release);
        moveGuardSpans();
    }
    anyGuarded().store(!guarded().empty(), std::memory_order_release);
    UpdateResidentImageUnmapObserver_nid_no_patch();
}

bool MultisampleDccUnwatchLocksGpu(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges) {
    if (!anyGuarded().load(std::memory_order_acquire)) return false;
    std::shared_lock lock(guardedMutex());
    for (const auto& [begin, end] : ranges) {
        if (end <= begin) continue;
        for (const auto& range : guarded()) {
            if (begin < range.address + range.bytes && range.address < end && range.active->load(std::memory_order_acquire) && !range.dccOwner.expired()) return true;
        }
    }
    return false;
}

void SaveMultisampleDccBeforeUnwatch(std::uint64_t address, std::size_t bytes) {
    if (bytes == 0 || bytes > std::numeric_limits<std::uint64_t>::max() - address || !anyGuarded().load(std::memory_order_acquire)) return;
    std::vector<std::shared_ptr<MultisampleTarget>> owners;
    {
        std::shared_lock lock(guardedMutex());
        for (const auto& range : guarded()) {
            if (address >= range.address + range.bytes || range.address >= address + bytes || !range.active->load(std::memory_order_acquire)) continue;
            if (auto owner = range.dccOwner.lock(); owner && std::find(owners.begin(), owners.end(), owner) == owners.end()) owners.push_back(std::move(owner));
        }
    }
    if (owners.empty()) return;
    RequireGpuLockBeforeImports("the multisample color unwatch hook");
    std::lock_guard gpu(GuestMemory::GpuMutex());
    for (const auto& owner : owners) owner->SaveDccBeforeUnwatch(address, bytes);
}

void SetMultisampleDccPublishHookForTest(void (*hook)()) {
    dccPublishHookForTest.store(hook, std::memory_order_release);
}

void SetMultisampleDccCopyHookForTest(void (*hook)()) {
    dccCopyHookForTest.store(hook, std::memory_order_release);
}

void SetMultisampleDccMaterializeHookForTest(void (*hook)()) {
    dccMaterializeHookForTest.store(hook, std::memory_order_release);
}

void SetMultisampleDccRecreateHookForTest(void (*hook)()) {
    dccRecreateHookForTest.store(hook, std::memory_order_release);
}

void ClaimMultisampleTargetMemory(std::uint64_t address, std::uint64_t bytes) {
    if (bytes == 0 || !anyGuarded().load(std::memory_order_acquire) || !mayOverlapGuarded(address, bytes)) return;
    const auto memoryBacked = [&](const auto& range) { return !range.fmask && address < range.address + range.bytes && range.address < address + bytes && !range.use->hostOnly.load(std::memory_order_acquire); };
    {
        std::shared_lock lock(guardedMutex());
        claimOverlapping(address, bytes, nullptr);
        if (std::none_of(guarded().begin(), guarded().end(), memoryBacked)) return;
    }
    std::unique_lock lock(guardedMutex());
    std::vector<std::shared_ptr<std::atomic<bool>>> retired;
    for (const auto& range : guarded()) {
        if (memoryBacked(range) && std::find(retired.begin(), retired.end(), range.active) == retired.end()) retired.push_back(range.active);
    }
    for (const auto& active : retired) active->store(false, std::memory_order_release);
    if (std::erase_if(guarded(), [&](const auto& range) { return std::find(retired.begin(), retired.end(), range.active) != retired.end(); }) != 0u) guardedGeneration().fetch_add(1, std::memory_order_release);
    anyGuarded().store(!guarded().empty(), std::memory_order_release);
}

bool MultisampleColorTargetOverlaps(std::uint64_t address, std::uint64_t bytes) {
    if (bytes == 0 || !anyGuarded().load(std::memory_order_acquire)) return false;
    std::shared_lock lock(guardedMutex());
    return std::ranges::any_of(guarded(), [&](const auto& range) { return !range.fmask && address < range.address + range.bytes && range.address < address + bytes; });
}

void ClaimMultisampleTargetStore(std::uint64_t address, std::uint64_t bytes, std::vector<std::shared_ptr<std::atomic<bool>>>* taken) {
    if (bytes == 0 || !anyGuarded().load(std::memory_order_acquire)) return;
    std::shared_lock lock(guardedMutex());
    bool claimed = false;
    for (const auto& range : guarded()) {
        if (range.fmask || address >= range.address + range.bytes || range.address >= address + bytes || range.use->claimed.exchange(true, std::memory_order_acq_rel)) continue;
        claimed = true;
        if (taken != nullptr) taken->emplace_back(range.use, &range.use->claimed);
        static std::atomic<int> reports{0};
        if (reports.fetch_add(1) < 8) std::fprintf(stderr, "[gpu] a single-sample storage image store to 0x%llx+0x%llx claims the memory of multisampled color target 0x%llx+0x%llx (%u samples)\n", static_cast<unsigned long long>(address), static_cast<unsigned long long>(bytes), static_cast<unsigned long long>(range.address), static_cast<unsigned long long>(range.bytes), range.samples);
    }
    if (claimed) guardStateSerial().fetch_add(1, std::memory_order_acq_rel);
}

bool MultisampleStoreClaims::ClaimOwner(std::shared_ptr<std::atomic<bool>> owner) {
    claims.push_back(owner);
    if (owner->exchange(true, std::memory_order_acq_rel)) {
        claims.pop_back();
        return false;
    }
    guardStateSerial().fetch_add(1, std::memory_order_acq_rel);
    return true;
}

void MultisampleStoreClaims::release() noexcept {
    for (const auto& claim : claims) {
        claimsReleased().fetch_add(1, std::memory_order_seq_cst);
        claim->store(false, std::memory_order_seq_cst);
    }
    guardStateSerial().fetch_add(1, std::memory_order_acq_rel);
}

void GuardOneFragmentFmask(const Context& context, const ColorTarget& target) {
    const auto bits = static_cast<std::uint64_t>(target.extent.width) * target.extent.height * target.coverageSamples;
    const auto bytes = ColorTileModeIsGcn(target.tileMode) ? target.gcnFmaskBytes : std::max<std::uint64_t>((bits / 8u + 0xffffu) & ~0xffffull, 0x10000u);
    std::unique_lock lock(guardedMutex());
    const bool known = std::ranges::any_of(guarded(), [&](const auto& range) { return range.fmask && range.device == context.device && range.address == target.fmaskAddress && range.bytes == bytes; });
    if (!known) {
        guarded().push_back({context.device, target.fmaskAddress, bytes, target.coverageSamples, std::make_shared<std::atomic<bool>>(true), nullptr, std::make_shared<TargetUse>(), true});
        guardedGeneration().fetch_add(1, std::memory_order_release);
        moveGuardSpans();
    }
    anyGuarded().store(true, std::memory_order_release);
    lock.unlock();
    InstallResidentImageReadGuard_nid_no_patch();
}

bool HoldsMultisampleTargetsLock() {
    return targetsMutexHeld;
}

std::uint64_t MultisampleTargetRangeGeneration() {
    std::shared_lock lock(guardedMutex());
    return guardedGeneration().load(std::memory_order_acquire);
}

std::uint64_t MultisampleClaimSerial() {
    return guardedGeneration().load(std::memory_order_acquire) + claimsReleased().load(std::memory_order_acquire);
}

std::optional<std::vector<ShaderRecompiler::BdaAbi::Range>> ExcludeMultisampleTargetRanges(
    VkDevice device, std::span<const ShaderRecompiler::BdaAbi::Range> ranges, std::uint64_t& generation) {
    if (ranges.empty()) {
        generation = MultisampleTargetRangeGeneration();
        return std::nullopt;
    }
    if (!anyGuarded().load(std::memory_order_acquire)) {
        generation = MultisampleTargetRangeGeneration();
        return std::nullopt;
    }
    std::vector<std::pair<std::uint64_t, std::uint64_t>> excluded;
    {
        std::shared_lock lock(guardedMutex());
        generation = guardedGeneration().load(std::memory_order_relaxed);
        for (const auto& range : guarded()) {
            if (range.device != device || !range.active->load(std::memory_order_acquire)) continue;
            excluded.emplace_back(range.address, range.address + range.bytes);
        }
    }
    if (excluded.empty()) return std::nullopt;
    std::sort(excluded.begin(), excluded.end());
    std::vector<std::pair<std::uint64_t, std::uint64_t>> merged;
    merged.reserve(excluded.size());
    for (const auto& range : excluded) {
        if (!merged.empty() && range.first <= merged.back().second) merged.back().second = std::max(merged.back().second, range.second);
        else merged.push_back(range);
    }
    std::vector<ShaderRecompiler::BdaAbi::Range> filtered;
    filtered.reserve(ranges.size() + merged.size());
    bool changed = false;
    for (const auto& range : ranges) {
        auto cursor = range.begin;
        for (const auto& [begin, end] : merged) {
            if (end <= cursor) continue;
            if (begin >= range.end) break;
            const auto cutBegin = std::max(cursor, begin);
            const auto cutEnd = std::min(range.end, end);
            if (cutBegin > cursor) {
                auto part = range;
                part.begin = cursor;
                part.end = cutBegin;
                part.deviceAddress += cursor - range.begin;
                filtered.push_back(part);
            }
            if (cutBegin < cutEnd) {
                changed = true;
                cursor = cutEnd;
            }
            if (cursor == range.end) break;
        }
        if (cursor < range.end) {
            auto part = range;
            part.begin = cursor;
            part.deviceAddress += cursor - range.begin;
            filtered.push_back(part);
        }
    }
    return changed ? std::optional(std::move(filtered)) : std::nullopt;
}

void RequireNoMultisampleTarget(std::uint64_t address, std::size_t bytes, const char* access, DepthReadCause cause) {
    RequireNoResidentDepthRead_nid_no_patch(address, bytes, std::nullopt, true, cause);
    RequireNoMultisampleColorTarget(address, bytes, access);
}

void NoteGuardSpans(GuardSpanEvent event) {
    static const bool stats = std::getenv("APS5_PROFILE_DRAW") != nullptr || VerifyGuardSpans();
    if (!stats) return;
    struct Tally {
        std::array<std::uint64_t, static_cast<std::size_t>(GuardSpanEvent::Count)> counts{};
        std::uint32_t events = 0;
    };
    struct TallyStorage {};
    auto& tally = HostThreadLocal<Tally, TallyStorage>();
    ++tally.counts[static_cast<std::size_t>(event)];
    if ((++tally.events & 0x3ffu) != 0 && event != GuardSpanEvent::Refill && event != GuardSpanEvent::Missed) return;
    static std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(GuardSpanEvent::Count)> counts{};
    static std::atomic<std::int64_t> reportedAt{0};
    for (std::size_t index = 0; index < counts.size(); ++index) {
        if (tally.counts[index] != 0) counts[index].fetch_add(tally.counts[index], std::memory_order_relaxed);
        tally.counts[index] = 0;
    }
    const auto tenSeconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count() / 10;
    if (reportedAt.exchange(tenSeconds, std::memory_order_relaxed) == tenSeconds) return;
    std::array<unsigned long long, static_cast<std::size_t>(GuardSpanEvent::Count)> taken{};
    for (std::size_t index = 0; index < taken.size(); ++index) taken[index] = counts[index].exchange(0, std::memory_order_relaxed);
    AgcDriver::ProfilePrint_nid_no_patch("[guard-spans] 10 s: %llu clear without the lock, %llu refills, %llu overlaps; verify %llu checked, %llu missed\n", taken[0], taken[1], taken[2], taken[3], taken[4]);
}

bool VerifyGuardSpans() {
    static const bool verify = std::getenv("APS5_VERIFY_GUARD_SPANS") != nullptr;
    return verify;
}

void ReportGuardSpanMiss(const char* list, std::uint64_t address, std::uint64_t bytes) {
    static std::atomic<unsigned> reports{0};
    if (reports.fetch_add(1, std::memory_order_relaxed) < 20) std::fprintf(stderr, "[guard-spans] verify: the %s copy answered no overlap for 0x%llx+0x%llx, but a listed guard overlaps it\n", list, static_cast<unsigned long long>(address), static_cast<unsigned long long>(bytes));
    NoteGuardSpans(GuardSpanEvent::Missed);
}

void MultisampleTargetsHoldSamples(std::span<const std::pair<std::uint64_t, std::uint64_t>> ranges, std::span<bool> over) {
    Require(over.size() == ranges.size(), "a batched multisample guard query has another number of answers than ranges");
    if (!anyGuarded().load(std::memory_order_acquire)) return;
    const auto may = [](const std::pair<std::uint64_t, std::uint64_t>& range) { return range.second > range.first && mayOverlapGuarded(range.first, range.second - range.first); };
    if (std::none_of(ranges.begin(), ranges.end(), may)) return;
    std::shared_lock lock(guardedMutex());
    for (const auto& range : guarded()) {
        for (std::size_t index = 0; index < ranges.size(); ++index) {
            const auto [begin, end] = ranges[index];
            if (over[index] || end <= begin || begin >= range.address + range.bytes || range.address >= end) continue;
            if (!guardRetires(range, begin, static_cast<std::size_t>(end - begin), false)) over[index] = true;
        }
    }
}

std::uint64_t MultisampleGuardSerial() {
    return guardedGeneration().load(std::memory_order_acquire) + guardStateSerial().load(std::memory_order_acquire);
}

namespace {

void checkMultisampleColorRead(std::uint64_t address, std::size_t bytes, const char* access, bool retire) {
    if (bytes == 0 || !anyGuarded().load(std::memory_order_acquire) || !mayOverlapGuarded(address, bytes)) return;
    const auto overlaps = [&](const GuardedRange& range) { return address < range.address + range.bytes && range.address < address + bytes; };
    const auto refuse = [&](const GuardedRange& range) {
        char text[320];
        if (range.fmask) {
            std::snprintf(text, sizeof(text), "AGC graphics: %s of 0x%llx+0x%zx overlaps the FMASK 0x%llx+0x%llx of a one-fragment color target of %u samples drawn on the host, which does not write it: guest access to it is not implemented", access, static_cast<unsigned long long>(address), bytes, static_cast<unsigned long long>(range.address), static_cast<unsigned long long>(range.bytes), range.samples);
            throw std::runtime_error(text);
        }
        std::snprintf(text, sizeof(text), "AGC graphics: %s of 0x%llx+0x%zx overlaps %s 0x%llx+0x%llx (%u samples), whose samples are only on the host: guest access to it is not implemented", access, static_cast<unsigned long long>(address), bytes, range.plane, static_cast<unsigned long long>(range.address), static_cast<unsigned long long>(range.bytes), range.samples);
        throw std::runtime_error(text);
    };
    const auto canRetire = [&](const GuardedRange& range) { return guardRetires(range, address, bytes); };
    {
        std::shared_lock lock(guardedMutex());
        bool retirable = false;
        for (const auto& range : guarded()) {
            if (!overlaps(range)) continue;
            if (!canRetire(range)) refuse(range);
            retirable = true;
        }
        if (!retirable || !retire) return;
    }
    std::unique_lock lock(guardedMutex());
    std::vector<std::shared_ptr<std::atomic<bool>>> retired;
    for (const auto& range : guarded()) {
        if (!overlaps(range)) continue;
        if (!canRetire(range)) refuse(range);
        retired.push_back(range.active);
    }
    for (const auto& active : retired) active->store(false, std::memory_order_release);
    if (std::erase_if(guarded(), [&](const auto& range) { return std::find(retired.begin(), retired.end(), range.active) != retired.end(); }) != 0) guardedGeneration().fetch_add(1, std::memory_order_release);
    if (!retired.empty()) moveGuardSpans();
    anyGuarded().store(!guarded().empty(), std::memory_order_release);
}

}

void RequireNoMultisampleColorTarget(std::uint64_t address, std::size_t bytes, const char* access) {
    checkMultisampleColorRead(address, bytes, access, true);
}

void RetireMultisampleColorTarget(const std::shared_ptr<std::atomic<bool>>& active) {
    std::unique_lock lock(guardedMutex());
    active->store(false, std::memory_order_release);
    if (std::erase_if(guarded(), [&](const auto& range) { return range.active == active; }) != 0u) guardedGeneration().fetch_add(1, std::memory_order_release);
    anyGuarded().store(!guarded().empty(), std::memory_order_release);
}

void RetireMultisampleColorTargetsOnFmaskWrite(std::uint64_t address, std::size_t bytes) {
    if (bytes == 0 || !anyGuarded().load(std::memory_order_acquire)) return;
    std::unique_lock lock(guardedMutex());
    std::vector<std::shared_ptr<std::atomic<bool>>> retired;
    for (const auto& range : guarded()) {
        if (!range.fmask && range.plane != fmaskPlane) continue;
        if (!range.use->hostOnly.load(std::memory_order_acquire) || range.use->claimed.load(std::memory_order_acquire)) continue;
        if (address > range.address || range.address + range.bytes > address + bytes) continue;
        if (std::find(retired.begin(), retired.end(), range.active) == retired.end()) retired.push_back(range.active);
    }
    if (retired.empty()) return;
    for (const auto& active : retired) active->store(false, std::memory_order_release);
    std::erase_if(guarded(), [&](const auto& range) {
        if (std::find(retired.begin(), retired.end(), range.active) == retired.end()) return false;
        if (range.metadataValid) range.metadataValid->store(false, std::memory_order_release);
        return true;
    });
    guardedGeneration().fetch_add(1, std::memory_order_release);
    anyGuarded().store(!guarded().empty(), std::memory_order_release);
}

void ClaimMultisampleColorTargetsUnderFill(std::uint64_t address, std::size_t bytes) {
    if (bytes == 0 || !anyGuarded().load(std::memory_order_acquire) || !mayOverlapGuarded(address, bytes)) return;
    TargetsLock lock;
    bool claimed = false;
    for (const auto& owner : targets()) {
        const auto& target = owner->target;
        if (!owner->active->load(std::memory_order_acquire) || !owner->use->hostOnly.load(std::memory_order_acquire) || owner->CanPublishColor()) continue;
        if (address >= target.address + guardedColorBytes(target) || target.address >= address + bytes || owner->use->claimed.exchange(true, std::memory_order_acq_rel)) continue;
        claimed = true;
        static std::atomic<int> reports{0};
        if (reports.fetch_add(1) < 8) std::fprintf(stderr, "[gpu] a fill of 0x%llx+0x%zx claims the memory of multisampled color target 0x%llx+0x%llx (%u samples)\n", static_cast<unsigned long long>(address), bytes, static_cast<unsigned long long>(target.address), static_cast<unsigned long long>(guardedColorBytes(target)), target.samples);
    }
    if (claimed) guardStateSerial().fetch_add(1, std::memory_order_acq_rel);
}

static bool overlapsSamplePlane(const ColorTarget& target, std::uint64_t address, std::size_t bytes) {
    const auto overlaps = [&](std::uint64_t plane, std::uint64_t planeBytes) { return address < plane + planeBytes && plane < address + bytes; };
    return overlaps(target.address, guardedColorBytes(target)) || (target.eqaaFragments != 0 && overlaps(target.fmaskAddress, fmaskBytes(target)));
}

bool StoreClaimsMultisampleTargets(std::uint64_t address, std::size_t bytes) {
    if (bytes == 0 || targetsMutexHeld || !anyGuarded().load(std::memory_order_acquire) || !mayOverlapGuarded(address, bytes)) return false;
    const auto& attachments = drawAttachments();
    bool claims = false;
    TargetsLock lock;
    std::shared_lock guardLock(guardedMutex());
    for (const auto& range : guarded()) {
        if (address >= range.address + range.bytes || range.address >= address + bytes || guardRetires(range, address, bytes)) continue;
        const auto owner = std::ranges::find_if(targets(), [&](const auto& target) { return target->active == range.active; });
        if (owner == targets().end() || std::ranges::find(attachments, range.active.get()) != attachments.end() || !overlapsSamplePlane((*owner)->target, address, bytes)) return false;
        claims = true;
    }
    return claims;
}

void ClaimMultisampleTargetsUnderStore(std::uint64_t address, std::size_t bytes) {
    if (bytes == 0 || !anyGuarded().load(std::memory_order_acquire) || !mayOverlapGuarded(address, bytes)) return;
    TargetsLock lock;
    bool claimed = false;
    for (const auto& owner : targets()) {
        const auto& target = owner->target;
        if (!owner->active->load(std::memory_order_acquire) || !owner->use->hostOnly.load(std::memory_order_acquire) || !overlapsSamplePlane(target, address, bytes) || owner->use->claimed.exchange(true, std::memory_order_acq_rel)) continue;
        claimed = true;
        static std::atomic<int> reports{0};
        if (reports.fetch_add(1) < 8) std::fprintf(stderr, "[gpu] a shader store to the buffer 0x%llx+0x%zx claims the memory of multisampled color target 0x%llx+0x%llx (%u samples)\n", static_cast<unsigned long long>(address), bytes, static_cast<unsigned long long>(target.address), static_cast<unsigned long long>(guardedColorBytes(target)), target.samples);
    }
    if (claimed) guardStateSerial().fetch_add(1, std::memory_order_acq_rel);
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> HostOnlySampleRanges(std::uint64_t address, std::size_t bytes) {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    AppendHostWrittenDepthRanges(address, bytes, ranges);
    if (bytes != 0 && anyGuarded().load(std::memory_order_acquire)) {
        std::shared_lock lock(guardedMutex());
        for (const auto& range : guarded()) {
            if (address < range.address + range.bytes && range.address < address + bytes && range.use->hostOnly.load(std::memory_order_acquire)) ranges.emplace_back(range.address, range.bytes);
        }
    }
    std::ranges::sort(ranges);
    return ranges;
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> GpuOwnedRanges(std::uint64_t address, std::size_t bytes) {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges;
    if (bytes == 0) return ranges;
    if (!omitOwnersForTest().load(std::memory_order_acquire)) {
        {
            TargetsLock lock;
            inventoryWalks().fetch_add(1, std::memory_order_relaxed);
            for (const auto& target : targets()) {
                if (!target->active->load(std::memory_order_acquire) || !target->use->hostOnly.load(std::memory_order_acquire)) continue;
                visitFootprint(*target, [&](std::uint64_t begin, std::uint64_t length) {
                    if (begin < address + bytes && address < begin + length) ranges.emplace_back(begin, length);
                });
            }
        }
        AppendHostWrittenDepthRanges(address, bytes, ranges);
    }
    AppendStaleDepthPlanes(address, bytes, ranges);
    StorageTexture::AppendPendingRanges(address, bytes, ranges);
    std::erase_if(ranges, [&](const auto& range) { return range.first >= address + bytes || range.first + range.second <= address; });
    std::ranges::sort(ranges);
    return ranges;
}

std::size_t ResidentOwnersOver(std::uint64_t address, std::size_t bytes, bool gpuOnly) {
    if (bytes == 0) return 0;
    std::size_t owners = 0;
    {
        TargetsLock lock;
        owners += static_cast<std::size_t>(std::ranges::count_if(targets(), [&](const auto& target) {
            return target->active->load(std::memory_order_acquire) && (!gpuOnly || target->use->hostOnly.load(std::memory_order_acquire)) && footprintOverlaps(*target, address, bytes);
        }));
    }
    owners += ResidentDepthOwnersOver(address, bytes, gpuOnly);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> pending;
    StorageTexture::AppendPendingRanges(address, bytes, pending);
    return owners + pending.size();
}

void OmitGpuOwnersForTest(bool omit) {
    omitOwnersForTest().store(omit, std::memory_order_release);
}

std::uint64_t GpuOwnerInventoryWalksForTest() {
    return inventoryWalks().load(std::memory_order_relaxed);
}

std::optional<MultisampleColorAlias> MultisampleColorTargetOver(std::uint64_t address, std::size_t bytes) {
    const auto aliases = MultisampleColorTargetsOver(address, bytes);
    if (aliases.empty()) return std::nullopt;
    return aliases.front();
}

std::vector<MultisampleColorAlias> MultisampleColorTargetsOver(std::uint64_t address, std::size_t bytes) {
    std::vector<MultisampleColorAlias> aliases;
    if (bytes == 0 || !anyGuarded().load(std::memory_order_acquire) || !mayOverlapGuarded(address, bytes)) return aliases;
    TargetsLock lock;
    std::shared_lock guardLock(guardedMutex());
    for (const auto& range : guarded()) {
        if (address >= range.address + range.bytes || range.address >= address + bytes) continue;
        if (!range.use->hostOnly.load(std::memory_order_acquire)) continue;
        if (std::any_of(aliases.begin(), aliases.end(), [&](const MultisampleColorAlias& alias) { return alias.active == range.active; })) continue;
        const auto target = std::find_if(targets().begin(), targets().end(), [&](const auto& candidate) { return candidate->active == range.active; });
        if (target != targets().end()) {
            aliases.push_back((*target)->Alias(address, address + bytes));
            continue;
        }
        MultisampleColorAlias alias{range.address, range.bytes, VK_FORMAT_UNDEFINED, range.samples};
        alias.active = range.active;
        aliases.push_back(alias);
    }
    return aliases;
}

void WithMultisampleTargetsLockForTest(const std::function<void()>& inside) {
    TargetsLock lock;
    inside();
}

}
