#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "RdnaDecoder/include/RdnaDecoder/RdnaDescriptorFormat.hpp"
#include "prx/libc/include/RunReport.hpp"
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>

namespace AgcDriver::Graphics {

namespace {

struct FormatEntry {
    std::uint32_t guestFormat;
    VkFormat vkFormat;
    std::uint32_t bytesPerElement;
    bool blockCompressed;
};

constexpr FormatEntry kFormatLookup[] = {
    {1, VK_FORMAT_R8_UNORM, 1, false},
    {2, VK_FORMAT_R8_SNORM, 1, false},
    {3, VK_FORMAT_R8_USCALED, 1, false},
    {4, VK_FORMAT_R8_SSCALED, 1, false},
    {5, VK_FORMAT_R8_UINT, 1, false},
    {6, VK_FORMAT_R8_SINT, 1, false},
    {7, VK_FORMAT_R16_UNORM, 2, false},
    {8, VK_FORMAT_R16_SNORM, 2, false},
    {9, VK_FORMAT_R16_USCALED, 2, false},
    {10, VK_FORMAT_R16_SSCALED, 2, false},
    {11, VK_FORMAT_R16_UINT, 2, false},
    {12, VK_FORMAT_R16_SINT, 2, false},
    {13, VK_FORMAT_R16_SFLOAT, 2, false},
    {14, VK_FORMAT_R8G8_UNORM, 2, false},
    {15, VK_FORMAT_R8G8_SNORM, 2, false},
    {16, VK_FORMAT_R8G8_USCALED, 2, false},
    {17, VK_FORMAT_R8G8_SSCALED, 2, false},
    {18, VK_FORMAT_R8G8_UINT, 2, false},
    {19, VK_FORMAT_R8G8_SINT, 2, false},
    {20, VK_FORMAT_R32_UINT, 4, false},
    {21, VK_FORMAT_R32_SINT, 4, false},
    {22, VK_FORMAT_R32_SFLOAT, 4, false},
    {23, VK_FORMAT_R16G16_UNORM, 4, false},
    {24, VK_FORMAT_R16G16_SNORM, 4, false},
    {25, VK_FORMAT_R16G16_USCALED, 4, false},
    {26, VK_FORMAT_R16G16_SSCALED, 4, false},
    {27, VK_FORMAT_R16G16_UINT, 4, false},
    {28, VK_FORMAT_R16G16_SINT, 4, false},
    {29, VK_FORMAT_R16G16_SFLOAT, 4, false},
    {36, VK_FORMAT_B10G11R11_UFLOAT_PACK32, 4, false},
    {50, VK_FORMAT_A2B10G10R10_UNORM_PACK32, 4, false},
    {51, VK_FORMAT_A2B10G10R10_SNORM_PACK32, 4, false},
    {52, VK_FORMAT_A2B10G10R10_USCALED_PACK32, 4, false},
    {53, VK_FORMAT_A2B10G10R10_SSCALED_PACK32, 4, false},
    {54, VK_FORMAT_A2B10G10R10_UINT_PACK32, 4, false},
    {55, VK_FORMAT_A2B10G10R10_SINT_PACK32, 4, false},
    {56, VK_FORMAT_R8G8B8A8_UNORM, 4, false},
    {57, VK_FORMAT_R8G8B8A8_SNORM, 4, false},
    {58, VK_FORMAT_R8G8B8A8_USCALED, 4, false},
    {59, VK_FORMAT_R8G8B8A8_SSCALED, 4, false},
    {60, VK_FORMAT_R8G8B8A8_UINT, 4, false},
    {61, VK_FORMAT_R8G8B8A8_SINT, 4, false},
    {62, VK_FORMAT_R32G32_UINT, 8, false},
    {63, VK_FORMAT_R32G32_SINT, 8, false},
    {64, VK_FORMAT_R32G32_SFLOAT, 8, false},
    {65, VK_FORMAT_R16G16B16A16_UNORM, 8, false},
    {66, VK_FORMAT_R16G16B16A16_SNORM, 8, false},
    {67, VK_FORMAT_R16G16B16A16_USCALED, 8, false},
    {68, VK_FORMAT_R16G16B16A16_SSCALED, 8, false},
    {69, VK_FORMAT_R16G16B16A16_UINT, 8, false},
    {70, VK_FORMAT_R16G16B16A16_SINT, 8, false},
    {71, VK_FORMAT_R16G16B16A16_SFLOAT, 8, false},
    {72, VK_FORMAT_R32G32B32_UINT, 12, false},
    {73, VK_FORMAT_R32G32B32_SINT, 12, false},
    {74, VK_FORMAT_R32G32B32_SFLOAT, 12, false},
    {75, VK_FORMAT_R32G32B32A32_UINT, 16, false},
    {76, VK_FORMAT_R32G32B32A32_SINT, 16, false},
    {77, VK_FORMAT_R32G32B32A32_SFLOAT, 16, false},
    {128, VK_FORMAT_R8_SRGB, 1, false},
    {129, VK_FORMAT_R8G8_SRGB, 2, false},
    {130, VK_FORMAT_R8G8B8A8_SRGB, 4, false},
    {132, VK_FORMAT_E5B9G9R9_UFLOAT_PACK32, 4, false},
    {133, VK_FORMAT_R5G6B5_UNORM_PACK16, 2, false},
    {134, VK_FORMAT_A1R5G5B5_UNORM_PACK16, 2, false},
    {135, VK_FORMAT_R5G5B5A1_UNORM_PACK16, 2, false},
    {136, VK_FORMAT_B4G4R4A4_UNORM_PACK16, 2, false},
    {137, VK_FORMAT_R4G4_UNORM_PACK8, 1, false},
    {141, VK_FORMAT_D24_UNORM_S8_UINT, 4, false},
    {142, VK_FORMAT_D24_UNORM_S8_UINT, 4, false},
    {143, VK_FORMAT_D24_UNORM_S8_UINT, 4, false},
    {144, VK_FORMAT_D24_UNORM_S8_UINT, 4, false},
    {146, VK_FORMAT_D32_SFLOAT_S8_UINT, 8, false},
    {145, VK_FORMAT_D32_SFLOAT_S8_UINT, 8, false},
    {169, VK_FORMAT_BC1_RGBA_UNORM_BLOCK, 8, true},
    {170, VK_FORMAT_BC1_RGBA_SRGB_BLOCK, 8, true},
    {171, VK_FORMAT_BC2_UNORM_BLOCK, 16, true},
    {172, VK_FORMAT_BC2_SRGB_BLOCK, 16, true},
    {173, VK_FORMAT_BC3_UNORM_BLOCK, 16, true},
    {174, VK_FORMAT_BC3_SRGB_BLOCK, 16, true},
    {175, VK_FORMAT_BC4_UNORM_BLOCK, 8, true},
    {176, VK_FORMAT_BC4_SNORM_BLOCK, 8, true},
    {177, VK_FORMAT_BC5_UNORM_BLOCK, 16, true},
    {178, VK_FORMAT_BC5_SNORM_BLOCK, 16, true},
    {179, VK_FORMAT_BC6H_UFLOAT_BLOCK, 16, true},
    {180, VK_FORMAT_BC6H_SFLOAT_BLOCK, 16, true},
    {181, VK_FORMAT_BC7_UNORM_BLOCK, 16, true},
    {182, VK_FORMAT_BC7_SRGB_BLOCK, 16, true},
};

constexpr std::uint32_t kMaxGuestFormat = 182;

constexpr auto MakeFormatLookupTable() {
    std::array<const FormatEntry*, kMaxGuestFormat + 1> table{};
    for (const auto& entry : kFormatLookup) {
        table[entry.guestFormat] = &entry;
    }
    return table;
}

constexpr auto kFormatLookupTable = MakeFormatLookupTable();

std::uint32_t remapGuestFormat(std::uint32_t guestFormat) {
    return (guestFormat >= 30 && guestFormat <= 49) || guestFormat == 131 ? 20 : guestFormat;
}

std::atomic<unsigned long long> formatUse[kMaxGuestFormat + 1];
const bool formatCountersShared = (LibcRunReportSetFormatCounters_nid_no_patch(formatUse, kMaxGuestFormat + 1), true);

const FormatEntry* lookupFormatEntry(std::uint32_t guestFormat) {
    const auto remapped = remapGuestFormat(guestFormat);
    return remapped <= kMaxGuestFormat ? kFormatLookupTable[remapped] : nullptr;
}

const FormatEntry& findFormatEntry(std::uint32_t guestFormat) {
    const auto* entry = lookupFormatEntry(guestFormat);
    if (entry == nullptr) {
        LibcRunReportImageFormat_nid_no_patch(guestFormat, nullptr, 1, 5);
        Require(false, "unsupported guest texture format " + std::to_string(guestFormat));
    }
    static const bool reporting = LibcRunReportEnabled_nid_no_patch();
    if (reporting) formatUse[guestFormat].fetch_add(1, std::memory_order_relaxed);
    return *entry;
}

}

VkFormat ProbeTextureFormat(std::uint32_t guestFormat) {
    const auto* entry = lookupFormatEntry(guestFormat);
    return entry ? entry->vkFormat : VK_FORMAT_UNDEFINED;
}

VkFormat ResolveTextureFormat(std::uint32_t guestFormat) {
    return findFormatEntry(guestFormat).vkFormat;
}

VkFormat PackedStorageViewFormat(VkFormat format) {
    switch (format) {
        case VK_FORMAT_R5G6B5_UNORM_PACK16:
        case VK_FORMAT_A1R5G5B5_UNORM_PACK16:
        case VK_FORMAT_R5G5B5A1_UNORM_PACK16:
        case VK_FORMAT_B4G4R4A4_UNORM_PACK16:
            return VK_FORMAT_R16_UINT;
        default:
            return VK_FORMAT_UNDEFINED;
    }
}

VkFormat DccClearTextureFormat(std::uint32_t guestFormat) {
    if (guestFormat == static_cast<std::uint32_t>(ShaderRecompiler::IrBufferFormat::Format10_11_11Float) || guestFormat == static_cast<std::uint32_t>(ShaderRecompiler::IrBufferFormat::Format11_11_10Float)) return VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    return ResolveTextureFormat(guestFormat);
}

constexpr std::array<std::uint32_t, 14> kScaledTextureFormats{3u, 4u, 9u, 10u, 16u, 17u, 25u, 26u, 52u, 53u, 58u, 59u, 67u, 68u};

std::uint32_t ScaledSampledBit(std::uint32_t guestFormat) {
    for (std::uint32_t index = 0; index < kScaledTextureFormats.size(); ++index) {
        if (kScaledTextureFormats[index] == guestFormat) return 1u << index;
    }
    return 0u;
}

std::uint32_t ScaledSampledFormats(PFN_vkGetPhysicalDeviceFormatProperties formatProperties, VkPhysicalDevice physical) {
    std::uint32_t formats = 0;
    for (const auto format : kScaledTextureFormats) {
        VkFormatProperties properties{};
        formatProperties(physical, ProbeTextureFormat(format), &properties);
        if ((properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0) formats |= ScaledSampledBit(format);
    }
    return formats;
}

constexpr std::array<std::uint32_t, 3> kOptionalTextureFormats{51u, 55u, 137u};

std::uint32_t OptionalSampledBit(std::uint32_t guestFormat) {
    for (std::uint32_t index = 0; index < kOptionalTextureFormats.size(); ++index) {
        if (kOptionalTextureFormats[index] == guestFormat) return 1u << index;
    }
    return 0u;
}

std::uint32_t OptionalSampledFormats(PFN_vkGetPhysicalDeviceFormatProperties formatProperties, VkPhysicalDevice physical) {
    std::uint32_t formats = 0;
    for (const auto format : kOptionalTextureFormats) {
        VkFormatProperties properties{};
        formatProperties(physical, ProbeTextureFormat(format), &properties);
        constexpr VkFormatFeatureFlags required = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
        if ((properties.optimalTilingFeatures & required) == required) formats |= OptionalSampledBit(format);
    }
    return formats;
}

std::uint32_t SrgbDecodeFormats(PFN_vkGetPhysicalDeviceFormatProperties formatProperties, VkPhysicalDevice physical) {
    const char* forced = std::getenv("APS5_SRGB_SHADER_DECODE");
    const bool always = forced != nullptr && (std::strcmp(forced, "1") == 0 || std::strcmp(forced, "copy") == 0);
    const auto sampled = [&](ShaderRecompiler::IrBufferFormat format) {
        VkFormatProperties properties{};
        formatProperties(physical, ProbeTextureFormat(static_cast<std::uint32_t>(format)), &properties);
        return (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0;
    };
    std::uint32_t formats = 0;
    for (const auto format : {ShaderRecompiler::IrBufferFormat::Format8Srgb, ShaderRecompiler::IrBufferFormat::Format8_8Srgb}) {
        if ((always || !sampled(format)) && sampled(ShaderRecompiler::SrgbUnormFormat(format))) formats |= ShaderRecompiler::SrgbDecodeBit(format);
    }
    return formats;
}

bool SampledDepth24S8(const Context& context) {
    static AgcDriver::Mutex mutex;
    static std::map<VkPhysicalDevice, bool> supported;
    static const bool forcedOff = std::getenv("APS5_NO_D24S8") != nullptr;
    std::lock_guard lock(mutex);
    if (const auto found = supported.find(context.physical); found != supported.end()) return found->second;
    VkFormatProperties properties{};
    context.formatProperties(context.physical, VK_FORMAT_D24_UNORM_S8_UINT, &properties);
    constexpr auto required = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
    const bool ok = !forcedOff && (properties.optimalTilingFeatures & required) == required;
    supported.emplace(context.physical, ok);
    return ok;
}

bool SampledDepth32S8(const Context& context) {
    static AgcDriver::Mutex mutex;
    static std::map<VkPhysicalDevice, bool> supported;
    static const bool forcedOff = std::getenv("APS5_NO_D32S8") != nullptr;
    std::lock_guard lock(mutex);
    if (const auto found = supported.find(context.physical); found != supported.end()) return found->second;
    VkFormatProperties properties{};
    context.formatProperties(context.physical, VK_FORMAT_D32_SFLOAT_S8_UINT, &properties);
    constexpr auto required = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
    const bool ok = !forcedOff && (properties.optimalTilingFeatures & required) == required;
    supported.emplace(context.physical, ok);
    return ok;
}

VkFormat SampledTextureFormat(const Context& context, std::uint32_t guestFormat) {
    const auto scaled = ScaledSampledBit(guestFormat);
    if (scaled != 0u && (context.scaledSampledFormats & scaled) == 0u) Require(false, "unsupported guest texture format " + std::to_string(guestFormat));
    const auto optional = OptionalSampledBit(guestFormat);
    if (optional != 0u && (context.optionalSampledFormats & optional) == 0u) Require(false, "unsupported guest texture format " + std::to_string(guestFormat));
    if (guestFormat == static_cast<std::uint32_t>(ShaderRecompiler::IrBufferFormat::Format10_11_11Float) || guestFormat == static_cast<std::uint32_t>(ShaderRecompiler::IrBufferFormat::Format11_11_10Float)) return VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    if (guestFormat == static_cast<std::uint32_t>(ShaderRecompiler::IrBufferFormat::Format1_5_5_5UNorm)) return VK_FORMAT_A1R5G5B5_UNORM_PACK16;
    const auto format = static_cast<ShaderRecompiler::IrBufferFormat>(guestFormat);
    if (IsUnpackedDepthStencilFormat(guestFormat)) {
        const bool integers = ShaderRecompiler::SampledTextureNumericClass(format) == ShaderRecompiler::IrTextureNumericClass::Uint;
        if (BytesPerElement(guestFormat) == 8u) return integers ? VK_FORMAT_R32_UINT : VK_FORMAT_R32_SFLOAT;
        return integers ? VK_FORMAT_R32G32_UINT : VK_FORMAT_R32G32_SFLOAT;
    }
    if ((context.srgbDecodeFormats & ShaderRecompiler::SrgbDecodeBit(format)) == 0u) return ResolveTextureFormat(guestFormat);
    return ResolveTextureFormat(static_cast<std::uint32_t>(ShaderRecompiler::SrgbUnormFormat(format)));
}

VkFormat ComparedTextureFormat(const Context& context, std::uint32_t guestFormat) {
    const auto format = static_cast<ShaderRecompiler::IrBufferFormat>(guestFormat);
    if (format == ShaderRecompiler::IrBufferFormat::Format8_24UNorm) return SampledDepth24S8(context) ? VK_FORMAT_D24_UNORM_S8_UINT : VK_FORMAT_R32_SFLOAT;
    if (format == ShaderRecompiler::IrBufferFormat::FormatX24_8_32Float) return SampledDepth32S8(context) ? VK_FORMAT_D32_SFLOAT_S8_UINT : VK_FORMAT_R32_SFLOAT;
    Require(!IsUnpackedDepthStencilFormat(guestFormat), "comparison sampling of guest format " + std::to_string(guestFormat) + " is not implemented");
    return SampledTextureFormat(context, guestFormat);
}

std::uint32_t SrgbCopyFormats(PFN_vkGetPhysicalDeviceFormatProperties formatProperties, VkPhysicalDevice physical, std::uint32_t decodeFormats) {
    const char* forced = std::getenv("APS5_SRGB_SHADER_DECODE");
    if (forced != nullptr && std::strcmp(forced, "1") == 0) return 0u;
    VkFormatProperties target{};
    formatProperties(physical, VK_FORMAT_R8G8B8A8_UNORM, &target);
    if ((target.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT) == 0) return 0u;
    std::uint32_t formats = 0;
    for (const auto format : {ShaderRecompiler::IrBufferFormat::Format8Srgb, ShaderRecompiler::IrBufferFormat::Format8_8Srgb}) {
        if ((decodeFormats & ShaderRecompiler::SrgbDecodeBit(format)) == 0u) continue;
        VkFormatProperties source{};
        formatProperties(physical, ProbeTextureFormat(static_cast<std::uint32_t>(ShaderRecompiler::SrgbUnormFormat(format))), &source);
        if ((source.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) != 0) formats |= ShaderRecompiler::SrgbDecodeBit(format);
    }
    return formats;
}

bool SrgbExpandsToRgba8(const Context& context, std::uint32_t guestFormat) {
    return (context.srgbCopyFormats & ShaderRecompiler::SrgbDecodeBit(static_cast<ShaderRecompiler::IrBufferFormat>(guestFormat))) != 0u;
}

bool IsSrgbTextureFormat(std::uint32_t guestFormat) {
    switch (findFormatEntry(guestFormat).vkFormat) {
        case VK_FORMAT_R8_SRGB:
        case VK_FORMAT_R8G8_SRGB:
        case VK_FORMAT_R8G8B8A8_SRGB:
        case VK_FORMAT_BC1_RGBA_SRGB_BLOCK:
        case VK_FORMAT_BC2_SRGB_BLOCK:
        case VK_FORMAT_BC3_SRGB_BLOCK:
        case VK_FORMAT_BC7_SRGB_BLOCK: return true;
        default: return false;
    }
}

bool IsSrgbViewFormat(VkFormat format) {
    switch (format) {
        case VK_FORMAT_R8_SRGB:
        case VK_FORMAT_R8G8_SRGB:
        case VK_FORMAT_R8G8B8_SRGB:
        case VK_FORMAT_B8G8R8_SRGB:
        case VK_FORMAT_R8G8B8A8_SRGB:
        case VK_FORMAT_B8G8R8A8_SRGB:
        case VK_FORMAT_A8B8G8R8_SRGB_PACK32:
        case VK_FORMAT_BC1_RGB_SRGB_BLOCK:
        case VK_FORMAT_BC1_RGBA_SRGB_BLOCK:
        case VK_FORMAT_BC2_SRGB_BLOCK:
        case VK_FORMAT_BC3_SRGB_BLOCK:
        case VK_FORMAT_BC7_SRGB_BLOCK: return true;
        default: return false;
    }
}

bool IgnoresForcedDegamma(std::uint32_t guestFormat) {
    switch (guestFormat) {
        case 7u: case 8u: case 11u: case 12u: case 13u: case 20u: case 21u: case 22u: case 23u: case 24u: case 27u: case 28u: case 29u: case 36u: case 50u: case 51u: case 54u: case 55u:
        case 62u: case 63u: case 64u: case 65u: case 66u: case 69u: case 70u: case 71u: case 72u: case 73u: case 74u: case 75u: case 76u: case 77u:
        case 132u: case 133u: case 134u: case 135u: case 136u: case 141u: case 142u: case 143u: case 144u: case 145u: case 146u: case 175u: case 176u: case 177u: case 178u: case 179u: case 180u: return true;
        default: return false;
    }
}

std::optional<std::uint32_t> FindGuestTextureFormat(VkFormat format, std::uint32_t elementBytes) {
    for (const auto& entry : kFormatLookup) {
        if (!entry.blockCompressed && entry.vkFormat == format && entry.bytesPerElement == elementBytes) return entry.guestFormat;
    }
    return std::nullopt;
}

static std::uint32_t repeatedChannels(std::uint32_t guestFormat) {
    if (IsConvertedTextureFormat(guestFormat)) return 4u;
    switch (findFormatEntry(guestFormat).vkFormat) {
        case VK_FORMAT_R8_UNORM: case VK_FORMAT_R8_SNORM: case VK_FORMAT_R8_USCALED: case VK_FORMAT_R8_SSCALED: case VK_FORMAT_R8_UINT: case VK_FORMAT_R8_SINT: case VK_FORMAT_R8_SRGB:
        case VK_FORMAT_R16_UNORM: case VK_FORMAT_R16_SNORM: case VK_FORMAT_R16_USCALED: case VK_FORMAT_R16_SSCALED: case VK_FORMAT_R16_UINT: case VK_FORMAT_R16_SINT: case VK_FORMAT_R16_SFLOAT:
        case VK_FORMAT_R32_UINT: case VK_FORMAT_R32_SINT: case VK_FORMAT_R32_SFLOAT:
            return 1u;
        case VK_FORMAT_R8G8_UNORM: case VK_FORMAT_R8G8_SNORM: case VK_FORMAT_R8G8_USCALED: case VK_FORMAT_R8G8_SSCALED: case VK_FORMAT_R8G8_UINT: case VK_FORMAT_R8G8_SINT: case VK_FORMAT_R8G8_SRGB:
        case VK_FORMAT_R16G16_UNORM: case VK_FORMAT_R16G16_SNORM: case VK_FORMAT_R16G16_USCALED: case VK_FORMAT_R16G16_SSCALED: case VK_FORMAT_R16G16_UINT: case VK_FORMAT_R16G16_SINT: case VK_FORMAT_R16G16_SFLOAT:
        case VK_FORMAT_R32G32_UINT: case VK_FORMAT_R32G32_SINT: case VK_FORMAT_R32G32_SFLOAT:
            return 2u;
        default:
            return 4u;
    }
}

VkComponentSwizzle TextureComponentChannel(std::uint32_t guestFormat, VkComponentSwizzle component) {
    if (component < VK_COMPONENT_SWIZZLE_R || component > VK_COMPONENT_SWIZZLE_A) return component;
    const auto index = static_cast<std::size_t>(component - VK_COMPONENT_SWIZZLE_R);
    constexpr std::array<VkComponentSwizzle, 4> bgrb{VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_B};
    constexpr std::array<VkComponentSwizzle, 4> bgra{VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_A};
    constexpr std::array<VkComponentSwizzle, 4> abgr{VK_COMPONENT_SWIZZLE_A, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_R};
    constexpr std::array<VkComponentSwizzle, 4> argb{VK_COMPONENT_SWIZZLE_A, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B};
    constexpr std::array<VkComponentSwizzle, 4> rgrg{VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G};
    constexpr std::array<VkComponentSwizzle, 4> grba{VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A};
    switch (guestFormat) {
        case 133: return bgrb[index];
        case 134: return bgra[index];
        case 135: return abgr[index];
        case 136: return argb[index];
        case 137: return grba[index];
        case 141: case 142: case 143: case 144: return rgrg[index];
        case 145: case 146: return VK_COMPONENT_SWIZZLE_R;
        case 43: return bgra[index];
        default: {
            const auto channels = repeatedChannels(guestFormat);
            return index < channels ? component : static_cast<VkComponentSwizzle>(VK_COMPONENT_SWIZZLE_R + index % channels);
        }
    }
}

std::uint32_t BytesPerElement(std::uint32_t guestFormat) {
    return findFormatEntry(guestFormat).bytesPerElement;
}

bool IsConvertedTextureFormat(std::uint32_t guestFormat) {
    return remapGuestFormat(guestFormat) != guestFormat;
}

bool IsRepackedTextureFormat(std::uint32_t guestFormat) {
    return guestFormat == static_cast<std::uint32_t>(ShaderRecompiler::IrBufferFormat::Format10_11_11Float) || guestFormat == static_cast<std::uint32_t>(ShaderRecompiler::IrBufferFormat::Format1_5_5_5UNorm);
}

bool IsUnpackedDepthStencilFormat(std::uint32_t guestFormat) {
    return guestFormat >= static_cast<std::uint32_t>(ShaderRecompiler::IrBufferFormat::Format8_24UNorm) && guestFormat <= static_cast<std::uint32_t>(ShaderRecompiler::IrBufferFormat::FormatX24_8_32Float);
}

TextureRepack DepthStencilUnpackFor(std::uint32_t guestFormat) {
    switch (static_cast<ShaderRecompiler::IrBufferFormat>(guestFormat)) {
        case ShaderRecompiler::IrBufferFormat::Format8_24UNorm: return TextureRepack::DepthStencilToFloat;
        case ShaderRecompiler::IrBufferFormat::Format8_24UInt: return TextureRepack::DepthStencilToUint;
        case ShaderRecompiler::IrBufferFormat::Format24_8UNorm: return TextureRepack::StencilDepthToFloat;
        case ShaderRecompiler::IrBufferFormat::Format24_8UInt: return TextureRepack::StencilDepthToUint;
        case ShaderRecompiler::IrBufferFormat::FormatX24_8_32UInt: return TextureRepack::Stencil32Stride;
        case ShaderRecompiler::IrBufferFormat::FormatX24_8_32Float: return TextureRepack::Depth32Stride;
        default: throw std::runtime_error("guest texture format " + std::to_string(guestFormat) + " does not pack depth and stencil");
    }
}

std::uint32_t RepackSourceBytes(TextureRepack repack) {
    switch (repack) {
        case TextureRepack::Rotate1_5_5_5: return 2u;
        case TextureRepack::Depth32Stride: case TextureRepack::Stencil32Stride: return 8u;
        default: return 4u;
    }
}

std::uint32_t RepackDestinationBytes(TextureRepack repack) {
    switch (repack) {
        case TextureRepack::Rotate1_5_5_5: return 2u;
        case TextureRepack::DepthStencilToFloat: case TextureRepack::DepthStencilToUint: case TextureRepack::StencilDepthToFloat: case TextureRepack::StencilDepthToUint: return 8u;
        default: return 4u;
    }
}

TextureRepack TextureRepackFor(std::uint32_t guestFormat) {
    if (!IsRepackedTextureFormat(guestFormat)) Require(false, "guest texture format " + std::to_string(guestFormat) + " is not sampled through a repacked copy");
    return guestFormat == static_cast<std::uint32_t>(ShaderRecompiler::IrBufferFormat::Format1_5_5_5UNorm) ? TextureRepack::Rotate1_5_5_5 : TextureRepack::Float10_11_11;
}

std::uint32_t RepackTextureWord(std::uint32_t word) {
    return ((word >> 21u) & 0x7ffu) | (((word >> 10u) & 0x7ffu) << 11u) | ((word & 0x3ffu) << 22u);
}

std::uint32_t RotateTextureWord(std::uint32_t word) {
    return ((word >> 1u) & 0x7fff7fffu) | ((word & 0x00010001u) << 15u);
}

VkFormat Uint16ExportAlias(VkFormat format) {
    switch (format) {
        case VK_FORMAT_R16_UNORM:
        case VK_FORMAT_R16_SNORM:
        case VK_FORMAT_R16_SFLOAT: return VK_FORMAT_R16_UINT;
        case VK_FORMAT_R16G16_UNORM:
        case VK_FORMAT_R16G16_SNORM:
        case VK_FORMAT_R16G16_SFLOAT: return VK_FORMAT_R16G16_UINT;
        case VK_FORMAT_R16G16B16A16_UNORM:
        case VK_FORMAT_R16G16B16A16_SNORM:
        case VK_FORMAT_R16G16B16A16_SFLOAT: return VK_FORMAT_R16G16B16A16_UINT;
        default: return VK_FORMAT_UNDEFINED;
    }
}

std::optional<std::uint32_t> FindGuestColorTargetFormat(VkFormat format, std::uint32_t elementBytes) {
    switch (format) {
        case VK_FORMAT_B8G8R8A8_UNORM: format = VK_FORMAT_R8G8B8A8_UNORM; break;
        case VK_FORMAT_B8G8R8A8_SNORM: format = VK_FORMAT_R8G8B8A8_SNORM; break;
        case VK_FORMAT_B8G8R8A8_SRGB: format = VK_FORMAT_R8G8B8A8_SRGB; break;
        case VK_FORMAT_A2R10G10B10_UNORM_PACK32: format = VK_FORMAT_A2B10G10R10_UNORM_PACK32; break;
        default: break;
    }
    return FindGuestTextureFormat(format, elementBytes);
}

bool IsBlockCompressed(std::uint32_t guestFormat) {
    return findFormatEntry(guestFormat).blockCompressed;
}

std::uint32_t BlockWidth(std::uint32_t guestFormat) {
    return IsBlockCompressed(guestFormat) ? 4u : 1u;
}

std::uint32_t BlockHeight(std::uint32_t guestFormat) {
    return IsBlockCompressed(guestFormat) ? 4u : 1u;
}

}
