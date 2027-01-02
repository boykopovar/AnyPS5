#include "AllocationCounter.hpp"
#include "GraphicsTests.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "RdnaDecoder/RdnaDescriptorFormat.hpp"
#include <algorithm>
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include <array>
#include <cmath>
#include <limits>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace AgcDriver::Graphics;

VkFormat unsampledFormats[2]{};

void unsampledFormatProperties(VkPhysicalDevice, VkFormat format, VkFormatProperties* properties) {
    *properties = {};
    if (format != unsampledFormats[0] && format != unsampledFormats[1]) properties->optimalTilingFeatures = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
}

std::uint32_t decodedWithout(VkFormat first = VK_FORMAT_UNDEFINED, VkFormat second = VK_FORMAT_UNDEFINED) {
    unsampledFormats[0] = first;
    unsampledFormats[1] = second;
    return SrgbDecodeFormats(unsampledFormatProperties, VK_NULL_HANDLE);
}

void srgbDecodeTests() {
    constexpr std::uint32_t srgb8 = 1u;
    constexpr std::uint32_t srgb8_8 = 2u;
    Require(decodedWithout() == 0u, "a device that samples every sRGB format needs no shader decode");
    Require(decodedWithout(VK_FORMAT_R8G8_SRGB) == srgb8_8, "a device without sampled R8G8_SRGB must decode 8_8_SRGB in the shader");
    Require(decodedWithout(VK_FORMAT_R8_SRGB) == srgb8, "a device without sampled R8_SRGB must decode 8_SRGB in the shader");
    Require(decodedWithout(VK_FORMAT_R8_SRGB, VK_FORMAT_R8G8_SRGB) == (srgb8 | srgb8_8), "a device without either 8-bit sRGB format must decode both in the shader");
    Require(decodedWithout(VK_FORMAT_R8G8_SRGB, VK_FORMAT_R8G8_UNORM) == 0u, "8_8_SRGB without a sampled UNORM view must not be decoded in the shader");
    Require(decodedWithout(VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_BC1_RGBA_SRGB_BLOCK) == 0u, "only the 8 and 8_8 sRGB formats may be decoded in the shader");
    Context context{};
    Require(SampledTextureFormat(context, 129) == VK_FORMAT_R8G8_SRGB && SampledTextureFormat(context, 128) == VK_FORMAT_R8_SRGB, "sRGB textures must keep their sRGB views without shader decode");
    context.srgbDecodeFormats = srgb8_8;
    Require(SampledTextureFormat(context, 129) == VK_FORMAT_R8G8_UNORM, "8_8_SRGB decoded in the shader must be viewed as R8G8_UNORM");
    Require(SampledTextureFormat(context, 128) == VK_FORMAT_R8_SRGB, "8_SRGB must keep its sRGB view when only 8_8_SRGB is decoded in the shader");
    context.srgbDecodeFormats = srgb8 | srgb8_8;
    Require(SampledTextureFormat(context, 128) == VK_FORMAT_R8_UNORM, "8_SRGB decoded in the shader must be viewed as R8_UNORM");
    Require(SampledTextureFormat(context, 130) == VK_FORMAT_R8G8B8A8_SRGB && SampledTextureFormat(context, 14) == VK_FORMAT_R8G8_UNORM && SampledTextureFormat(context, 170) == VK_FORMAT_BC1_RGBA_SRGB_BLOCK, "formats without a shader decode must keep their views");
}

void srgbTwinTests() {
    constexpr std::uint32_t srgb8 = 1u;
    constexpr std::uint32_t srgb8_8 = 2u;
    Context context{};
    Require(SrgbTwinFormat(context, VK_FORMAT_R8_UNORM) == VK_FORMAT_R8_SRGB && SrgbTwinFormat(context, VK_FORMAT_R8G8_UNORM) == VK_FORMAT_R8G8_SRGB, "a device that samples R8_SRGB and R8G8_SRGB must give R8 and R8G8 their sRGB twins");
    context.srgbDecodeFormats = srgb8_8;
    Require(SrgbTwinFormat(context, VK_FORMAT_R8G8_UNORM) == VK_FORMAT_UNDEFINED, "a device that decodes 8_8_SRGB in the shader must not give R8G8 an sRGB twin");
    Require(SrgbTwinFormat(context, VK_FORMAT_R8_UNORM) == VK_FORMAT_R8_SRGB, "R8 must keep its sRGB twin when only 8_8_SRGB is decoded in the shader");
    context.srgbDecodeFormats = srgb8 | srgb8_8;
    Require(SrgbTwinFormat(context, VK_FORMAT_R8_UNORM) == VK_FORMAT_UNDEFINED, "a device that decodes 8_SRGB in the shader must not give R8 an sRGB twin");
    Require(SrgbTwinFormat(context, VK_FORMAT_R8G8B8A8_UNORM) == VK_FORMAT_R8G8B8A8_SRGB && SrgbTwinFormat(context, VK_FORMAT_BC7_UNORM_BLOCK) == VK_FORMAT_BC7_SRGB_BLOCK, "formats without a shader decode must keep their sRGB twins");
    Require(SrgbTwinFormat(context, VK_FORMAT_R32_SFLOAT) == VK_FORMAT_UNDEFINED, "formats without an sRGB counterpart have no twin");
    Require(SrgbTwinFormat(context, VK_FORMAT_R8G8B8A8_SNORM) == VK_FORMAT_R8G8B8A8_SRGB, "8_8_8_8 SNORM must read its bytes through the sRGB twin");
}

template<typename TAction>
void reject(TAction action, std::string_view reason) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        Require(std::string_view(error.what()).find(reason) != std::string_view::npos, std::string("unexpected format test error: ") + error.what());
        return;
    }
    throw std::runtime_error(std::string("expected texture format rejection: ") + std::string(reason));
}

int channelLowBit(VkFormat format, VkComponentSwizzle channel) {
    const auto index = static_cast<std::size_t>(channel - VK_COMPONENT_SWIZZLE_R);
    switch (format) {
        case VK_FORMAT_R5G6B5_UNORM_PACK16: return std::array{11, 5, 0, -1}[index];
        case VK_FORMAT_R5G5B5A1_UNORM_PACK16: return std::array{11, 6, 1, 0}[index];
        case VK_FORMAT_A1R5G5B5_UNORM_PACK16: return std::array{10, 5, 0, 15}[index];
        case VK_FORMAT_B4G4R4A4_UNORM_PACK16: return std::array{4, 8, 12, 0}[index];
        case VK_FORMAT_R4G4_UNORM_PACK8: return std::array{4, 0, -1, -1}[index];
        default: throw std::runtime_error("no channel layout for packed format " + std::to_string(format));
    }
}

void sampledFormatProperties(VkPhysicalDevice, VkFormat, VkFormatProperties* properties) {
    *properties = {};
    properties->optimalTilingFeatures = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
}

void transferSampledFormatProperties(VkPhysicalDevice, VkFormat, VkFormatProperties* properties) {
    *properties = {};
    properties->optimalTilingFeatures = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
}

void noSampledFormatProperties(VkPhysicalDevice, VkFormat, VkFormatProperties* properties) {
    *properties = {};
}

void scaledFormatTests() {
    constexpr std::array<std::uint32_t, 14> formats{3u, 4u, 9u, 10u, 16u, 17u, 25u, 26u, 52u, 53u, 58u, 59u, 67u, 68u};
    Context context{};
    context.scaledSampledFormats = ScaledSampledFormats(sampledFormatProperties, VK_NULL_HANDLE);
    for (const auto format : formats) {
        Require(SampledTextureFormat(context, format) == ResolveTextureFormat(format), "scaled format " + std::to_string(format) + " must sample natively where the host supports it");
    }
    context.scaledSampledFormats = ScaledSampledFormats(noSampledFormatProperties, VK_NULL_HANDLE);
    for (const auto format : formats) {
        reject([&] { SampledTextureFormat(context, format); }, "unsupported guest texture format");
    }
    unsampledFormats[0] = VK_FORMAT_R8_USCALED;
    unsampledFormats[1] = VK_FORMAT_R16_SSCALED;
    context.scaledSampledFormats = ScaledSampledFormats(unsampledFormatProperties, VK_NULL_HANDLE);
    reject([&] { SampledTextureFormat(context, 3u); }, "unsupported guest texture format");
    reject([&] { SampledTextureFormat(context, 10u); }, "unsupported guest texture format");
    Require(SampledTextureFormat(context, 4u) == VK_FORMAT_R8_SSCALED && SampledTextureFormat(context, 9u) == VK_FORMAT_R16_USCALED, "scaled formats the host samples must resolve");
    Require(SampledTextureFormat(context, 128u) == VK_FORMAT_R8_SRGB, "a device without scaled-image support still samples sRGB");
}

void optionalFormatTests() {
    Context context{};
    context.optionalSampledFormats = OptionalSampledFormats(transferSampledFormatProperties, VK_NULL_HANDLE);
    Require(SampledTextureFormat(context, 51u) == VK_FORMAT_A2B10G10R10_SNORM_PACK32 && SampledTextureFormat(context, 55u) == VK_FORMAT_A2B10G10R10_SINT_PACK32, "10_10_10_2 SNORM and SINT must sample natively where the host supports them");
    Require(SampledTextureFormat(context, 137u) == VK_FORMAT_R4G4_UNORM_PACK8, "4_4 must sample natively where the host supports R4G4_UNORM_PACK8");
    context.optionalSampledFormats = OptionalSampledFormats(sampledFormatProperties, VK_NULL_HANDLE);
    for (const auto format : {51u, 55u, 137u}) reject([&] { SampledTextureFormat(context, format); }, "unsupported guest texture format " + std::to_string(format));
    context.optionalSampledFormats = OptionalSampledFormats(noSampledFormatProperties, VK_NULL_HANDLE);
    for (const auto format : {51u, 55u, 137u}) reject([&] { SampledTextureFormat(context, format); }, "unsupported guest texture format " + std::to_string(format));
    Require(SampledTextureFormat(context, 50u) == VK_FORMAT_A2B10G10R10_UNORM_PACK32 && SampledTextureFormat(context, 54u) == VK_FORMAT_A2B10G10R10_UINT_PACK32, "10_10_10_2 UNORM and UINT do not depend on the optional formats");
    unsampledFormats[0] = VK_FORMAT_A2B10G10R10_SINT_PACK32;
    unsampledFormats[1] = VK_FORMAT_A2B10G10R10_SINT_PACK32;
    context.optionalSampledFormats = OptionalSampledFormats(unsampledFormatProperties, VK_NULL_HANDLE);
    Require(SampledTextureFormat(context, 51u) == VK_FORMAT_A2B10G10R10_SNORM_PACK32, "10_10_10_2 SNORM must sample where only SINT is missing");
    reject([&] { SampledTextureFormat(context, 55u); }, "unsupported guest texture format 55");
}

void packedChannelTests() {
    constexpr std::array<std::pair<std::uint32_t, std::array<int, 4>>, 5> packed{{{133u, {0, 5, 11, 0}}, {134u, {0, 5, 10, 15}}, {135u, {0, 1, 6, 11}}, {136u, {0, 4, 8, 12}}, {137u, {0, 4, -1, -1}}}};
    constexpr std::array components{VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A};
    for (const auto& [format, lowBits] : packed) {
        for (std::size_t component = 0; component < components.size(); ++component) {
            const auto channel = TextureComponentChannel(format, components[component]);
            Require(channelLowBit(ResolveTextureFormat(format), channel) == lowBits[component], "format " + std::to_string(format) + " component " + std::to_string(component) + " is not read from bit " + std::to_string(lowBits[component]));
        }
    }
    constexpr std::array<std::pair<std::uint32_t, std::array<VkComponentSwizzle, 4>>, 11> repeated{{
        {7u, {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R}},
        {20u, {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R}},
        {18u, {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G}},
        {28u, {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G}},
        {62u, {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G}},
        {64u, {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G}},
        {1u, {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R}},
        {22u, {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R}},
        {14u, {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G}},
        {29u, {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G}},
        {56u, {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A}},
    }};
    for (const auto& [format, expected] : repeated) {
        for (std::size_t component = 0; component < components.size(); ++component) {
            Require(TextureComponentChannel(format, components[component]) == expected[component], "format " + std::to_string(format) + " component " + std::to_string(component) + " does not repeat the format's channels");
        }
        Require(TextureComponentChannel(format, VK_COMPONENT_SWIZZLE_ZERO) == VK_COMPONENT_SWIZZLE_ZERO && TextureComponentChannel(format, VK_COMPONENT_SWIZZLE_ONE) == VK_COMPONENT_SWIZZLE_ONE, "format " + std::to_string(format) + " changed a constant selector");
    }
    for (std::size_t component = 0; component < components.size(); ++component) {
        Require(TextureComponentChannel(36u, components[component]) == components[component], "converted format 36 component " + std::to_string(component) + " was remapped");
    }
    Require(TextureComponentChannel(133, VK_COMPONENT_SWIZZLE_ONE) == VK_COMPONENT_SWIZZLE_ONE && TextureComponentChannel(56, VK_COMPONENT_SWIZZLE_R) == VK_COMPONENT_SWIZZLE_R, "constant selectors and other formats must keep their channels");
}

float unsignedSmallFloat(std::uint32_t bits, std::uint32_t mantissaBits) {
    const auto exponent = bits >> mantissaBits;
    const auto mantissa = bits & ((1u << mantissaBits) - 1u);
    const auto scale = static_cast<float>(1u << mantissaBits);
    if (exponent == 31u) return mantissa == 0u ? std::numeric_limits<float>::infinity() : std::numeric_limits<float>::quiet_NaN();
    if (exponent == 0u) return std::ldexp(static_cast<float>(mantissa) / scale, -14);
    return std::ldexp(1.0f + static_cast<float>(mantissa) / scale, static_cast<int>(exponent) - 15);
}

bool sameValue(float left, float right) {
    return (std::isnan(left) && std::isnan(right)) || left == right;
}

void repackedFormatTests() {
    constexpr std::uint32_t guest = 43u;
    Require(IsRepackedTextureFormat(guest) && TextureRepackFor(guest) == TextureRepack::Float10_11_11 && !IsRepackedTextureFormat(36u) && !IsRepackedTextureFormat(20u), "texture format 43 must be sampled through a repacked copy and formats 36 and 20 must not");
    Context context{};
    Require(SampledTextureFormat(context, guest) == VK_FORMAT_B10G11R11_UFLOAT_PACK32 && ResolveTextureFormat(guest) == VK_FORMAT_R32_UINT, "format 43 must be sampled as B10G11R11_UFLOAT and stored as R32_UINT");
    Require(SampledTextureFormat(context, 36u) == VK_FORMAT_B10G11R11_UFLOAT_PACK32 && ResolveTextureFormat(36u) == VK_FORMAT_R32_UINT, "format 36 must be sampled as B10G11R11_UFLOAT and stored as R32_UINT");
    const auto field = [](std::uint32_t word, VkComponentSwizzle channel) -> std::pair<std::uint32_t, std::uint32_t> {
        switch (channel) {
            case VK_COMPONENT_SWIZZLE_R: return {word & 0x7ffu, 6u};
            case VK_COMPONENT_SWIZZLE_G: return {(word >> 11u) & 0x7ffu, 6u};
            case VK_COMPONENT_SWIZZLE_B: return {word >> 22u, 5u};
            default: throw std::runtime_error("B10G11R11 has no such channel");
        }
    };
    const auto check = [&](std::uint32_t red, std::uint32_t green, std::uint32_t blue) {
        const auto word = red | (green << 10u) | (blue << 21u);
        const auto repacked = RepackTextureWord(word);
        const std::array<std::pair<std::uint32_t, std::uint32_t>, 3> expected{{{red, 5u}, {green, 6u}, {blue, 6u}}};
        constexpr std::array components{VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B};
        for (std::size_t component = 0; component < components.size(); ++component) {
            const auto [bits, mantissaBits] = field(repacked, TextureComponentChannel(guest, components[component]));
            Require(bits == expected[component].first && mantissaBits == expected[component].second && sameValue(unsignedSmallFloat(bits, mantissaBits), unsignedSmallFloat(expected[component].first, expected[component].second)), "the repacked word " + std::to_string(repacked) + " does not read guest component " + std::to_string(component) + " of " + std::to_string(word));
        }
    };
    for (std::uint32_t red = 0; red < 1024u; ++red) check(red, 0x5a5u, 0x2c3u);
    for (std::uint32_t value = 0; value < 2048u; ++value) {
        check(0x155u, value, 0x7c0u);
        check(0x3e0u, 0x001u, value);
    }
    Require(std::isinf(unsignedSmallFloat(0x3e0u, 5u)) && std::isnan(unsignedSmallFloat(0x3e1u, 5u)) && unsignedSmallFloat(0x001u, 6u) == std::ldexp(1.0f, -20), "the reference decode misreads Inf, NaN or a denormal");
    Require(TextureComponentChannel(guest, VK_COMPONENT_SWIZZLE_A) == VK_COMPONENT_SWIZZLE_A && TextureComponentChannel(guest, VK_COMPONENT_SWIZZLE_ZERO) == VK_COMPONENT_SWIZZLE_ZERO, "format 43 keeps alpha and constant selectors");
}

VkFormat r5g5b5a1Copyable = VK_FORMAT_UNDEFINED;

void packedStorageFormatProperties(VkPhysicalDevice, VkFormat format, VkFormatProperties* properties) {
    *properties = {};
    constexpr VkFormatFeatureFlags copyable = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
    if (format == VK_FORMAT_R16_UINT) properties->optimalTilingFeatures = copyable | VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT;
    if (format == VK_FORMAT_A1R5G5B5_UNORM_PACK16 || format == r5g5b5a1Copyable) properties->optimalTilingFeatures = copyable;
}

void rotatedFormatTests() {
    constexpr std::uint32_t guest = 135u;
    Require(IsRepackedTextureFormat(guest) && TextureRepackFor(guest) == TextureRepack::Rotate1_5_5_5 && !IsRepackedTextureFormat(134u), "texture format 135 must be sampled through a rotated copy and format 134 must not");
    reject([] { TextureRepackFor(134u); }, "is not sampled through a repacked copy");
    Context context{};
    Require(SampledTextureFormat(context, guest) == VK_FORMAT_A1R5G5B5_UNORM_PACK16, "format 135 must be sampled as A1R5G5B5_UNORM, which every Vulkan device samples");
    Require(ResolveTextureFormat(guest) == VK_FORMAT_R5G5B5A1_UNORM_PACK16 && DccClearTextureFormat(guest) == VK_FORMAT_R5G5B5A1_UNORM_PACK16, "format 135 must keep its guest bit layout for storage images and DCC clear texels");
    constexpr std::array<int, 4> lowBits{0, 1, 6, 11};
    constexpr std::array<std::uint32_t, 4> widths{1u, 5u, 5u, 5u};
    constexpr std::array components{VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A};
    for (std::uint32_t texel = 0; texel < 0x10000u; ++texel) {
        const auto neighbour = texel ^ 0xb6d5u;
        const auto rotated = RotateTextureWord(texel | (neighbour << 16u));
        for (const auto& [half, original] : std::array{std::pair{rotated & 0xffffu, texel}, std::pair{rotated >> 16u, neighbour}}) {
            for (std::size_t component = 0; component < components.size(); ++component) {
                const auto mask = (1u << widths[component]) - 1u;
                const auto low = channelLowBit(VK_FORMAT_A1R5G5B5_UNORM_PACK16, TextureComponentChannel(guest, components[component]));
                Require(((half >> low) & mask) == ((original >> lowBits[component]) & mask), "the rotated texel " + std::to_string(half) + " does not read guest component " + std::to_string(component) + " of " + std::to_string(original));
            }
        }
    }
    context.formatProperties = packedStorageFormatProperties;
    context.physical = reinterpret_cast<VkPhysicalDevice>(std::uintptr_t{0x1350});
    Require(HostStorageFormat(context, VK_FORMAT_R5G5B5A1_UNORM_PACK16) == VK_FORMAT_R16_UINT, "a device that cannot copy R5G5B5A1_UNORM must keep 1_5_5_5 storage images in their R16_UINT form");
    Require(HostStorageFormat(context, VK_FORMAT_A1R5G5B5_UNORM_PACK16) == VK_FORMAT_A1R5G5B5_UNORM_PACK16, "a packed format the device copies must keep its own storage image format");
    r5g5b5a1Copyable = VK_FORMAT_R5G5B5A1_UNORM_PACK16;
    context.physical = reinterpret_cast<VkPhysicalDevice>(std::uintptr_t{0x1351});
    Require(HostStorageFormat(context, VK_FORMAT_R5G5B5A1_UNORM_PACK16) == VK_FORMAT_R5G5B5A1_UNORM_PACK16, "a device that copies R5G5B5A1_UNORM must keep it for 1_5_5_5 storage images");
}

void gcnBufferFormatTests() {
    using ShaderRecompiler::IrBufferFormat;
    const auto& formats = ShaderRecompiler::GcnBufferFormats();
    const auto gcn = [&](std::uint32_t data, std::uint32_t number) { return static_cast<IrBufferFormat>(formats[(data << 3u) | number]); };
    std::array<std::uint32_t, 78> seen{};
    for (const auto format : formats) ++seen[format];
    for (std::uint32_t format = 1; format < seen.size(); ++format) Require(seen[format] == 1u, "unified buffer format " + std::to_string(format) + " must come from exactly one GCN format pair");
    Require(gcn(0u, 4u) == IrBufferFormat::Invalid && gcn(15u, 7u) == IrBufferFormat::Invalid, "GCN DATA_FORMAT 0 and 15 have no buffer form");
    Require(gcn(1u, 7u) == IrBufferFormat::Invalid && gcn(4u, 0u) == IrBufferFormat::Invalid, "8-bit float and 32-bit UNORM have no buffer form");
    Require(gcn(1u, 0u) == IrBufferFormat::Format8UNorm && gcn(2u, 7u) == IrBufferFormat::Format16Float, "8 and 16-bit pairs must map");
    Require(gcn(4u, 4u) == IrBufferFormat::Format32UInt && gcn(4u, 7u) == IrBufferFormat::Format32Float, "32-bit pairs must map");
    Require(gcn(6u, 7u) == IrBufferFormat::Format11_11_10Float && gcn(7u, 7u) == IrBufferFormat::Format10_11_11Float, "GCN 10_11_11 and 11_11_10 must map by bit layout");
    Require(gcn(8u, 0u) == IrBufferFormat::Format2_10_10_10UNorm && gcn(9u, 0u) == IrBufferFormat::Format10_10_10_2UNorm, "GCN 10_10_10_2 and 2_10_10_10 must map by bit layout");
    Require(gcn(10u, 0u) == IrBufferFormat::Format8_8_8_8UNorm && gcn(14u, 7u) == IrBufferFormat::Format32_32_32_32Float, "four-channel pairs must map");
    const std::uint32_t word3 = 0x00000facu | (7u << 12u) | (14u << 15u) | (7u << 27u);
    Require(ShaderRecompiler::GcnBufferWord3(16u << 16u, word3) == (0x00000facu | (77u << 12u) | (1u << 28u)), "a strided GCN V# must check its index range");
    Require(ShaderRecompiler::GcnBufferWord3(0u, word3) == (0x00000facu | (77u << 12u) | (3u << 28u)), "a GCN V# without a stride must check its byte range");
    Require(ShaderRecompiler::GcnBufferWord3(16u << 16u, word3 | (3u << 19u)) == (0x00000facu | (77u << 12u) | (3u << 19u) | (1u << 28u)), "a GCN V# must keep its swizzle element size");
}

void convertedDccClearTests() {
    alignas(64) std::array<std::uint8_t, 16> keys{};
    GuestTextureResource resource{};
    resource.dccAddress = reinterpret_cast<std::uint64_t>(keys.data());
    const auto read = [&](std::uint32_t format, std::uint8_t key) {
        keys.fill(key);
        resource.format = format;
        return TextureClearKeys(resource, keys.size() * 256u);
    };
    reject([&] { read(131u, 0x40); }, "DCC clear code 0001 of converted texture format 131");
    reject([&] { read(131u, 0x80); }, "DCC clear code 1110 of converted texture format 131");
    reject([&] { read(131u, 0xc0); }, "DCC clear code 1111 of converted texture format 131");
    Require(read(131u, 0x00) == DccKeys::Clear0000, "format 131 must keep its 0000 DCC clear code");
    for (const std::uint32_t format : {30u, 34u, 37u, 41u, 44u, 48u}) {
        reject([&] { read(format, 0x40); }, "DCC clear code 0001 of converted texture format " + std::to_string(format));
        reject([&] { read(format, 0x80); }, "DCC clear code 1110 of converted texture format " + std::to_string(format));
        Require(read(format, 0x00) == DccKeys::Clear0000 && read(format, 0xc0) == DccKeys::Clear1111, "converted texture format " + std::to_string(format) + " must keep its 0000 and 1111 DCC clear codes");
    }
    for (const std::uint32_t format : {31u, 32u, 33u, 35u, 38u, 39u, 40u, 42u, 45u, 46u, 47u, 49u}) {
        reject([&] { read(format, 0x40); }, "DCC clear code 0001 of converted texture format " + std::to_string(format));
        reject([&] { read(format, 0x80); }, "DCC clear code 1110 of converted texture format " + std::to_string(format));
        reject([&] { read(format, 0xc0); }, "DCC clear code 1111 of converted texture format " + std::to_string(format));
        Require(read(format, 0x00) == DccKeys::Clear0000, "converted texture format " + std::to_string(format) + " must keep its 0000 DCC clear code");
    }
    Require(read(20, 0x40) == DccKeys::Clear0001 && read(20, 0x80) == DccKeys::Clear1110, "format 20 must keep its 0001 and 1110 DCC clear codes");
}

void singleDccKeysTests() {
    alignas(256) std::array<std::uint32_t, 256> texels{};
    for (std::size_t index = 0; index < texels.size(); ++index) texels[index] = 0x01000000u + static_cast<std::uint32_t>(index);
    alignas(64) std::array<std::uint8_t, sizeof(texels) / 256> keys{};
    keys.fill(0x10);
    GuestTextureResource resource{};
    resource.baseAddress = reinterpret_cast<std::uint64_t>(texels.data());
    resource.dccAddress = reinterpret_cast<std::uint64_t>(keys.data());
    const auto read = [&](std::uint32_t format) {
        resource.format = format;
        return TextureClearKeys(resource, sizeof(texels));
    };
    const auto* original = reinterpret_cast<const std::byte*>(texels.data());
    for (const std::uint32_t format : {1u, 56u, 77u}) {
        Require(read(format) == DccKeys::ClearSingle, "comp-to-single keys of format " + std::to_string(format) + " must read as single");
        const auto elementBytes = BytesPerElement(format);
        std::vector<std::byte> surface(sizeof(texels));
        ReadTextureSurface(resource, DccKeys::ClearSingle, surface);
        bool expanded = true;
        for (std::size_t offset = 0; offset < surface.size(); ++offset) expanded = expanded && surface[offset] == original[offset / 256 * 256 + offset % elementBytes];
        Require(expanded, "a read of format " + std::to_string(format) + " under comp-to-single keys must give every 256-byte block its first element");
    }
    Require(read(74) == DccKeys::Uncompressed, "comp-to-single keys of a format whose element does not divide 256 bytes must read as stored");
    keys[1] = 0xff;
    Require(read(56) == DccKeys::Uncompressed, "comp-to-single keys mixed with uncompressed ones must read as stored");
}

void htileDepthSampleKeysTests() {
    constexpr VkExtent2D extent{64, 64};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> words(bytes / 4u);
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    GuestTextureResource resource{};
    resource.width = extent.width;
    resource.height = extent.height;
    resource.mipCount = 1u;
    resource.format = 22;
    resource.dccAddress = address;
    DccKeyProof proofSlot;
    const auto forget = [&] {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(address), bytes);
    };
    const auto sample = [&](std::uint32_t word, bool filled) {
        std::fill(words.begin(), words.end(), word);
        if (filled) NoteHtileDepthClear(address, bytes);
        DccKeys keys;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            keys = TextureClearKeys(resource, extent.width * extent.height * BytesPerElement(resource.format));
        }
        forget();
        return keys;
    };
    const auto unlockedSample = [&](std::uint32_t word) {
        std::fill(words.begin(), words.end(), word);
        NoteHtileDepthClear(address, bytes);
        const auto keys = TextureClearKeys(resource, extent.width * extent.height * 4u);
        forget();
        return keys;
    };
    Require(sample(0xfffc0000u, true) == DccKeys::Clear1111, "an HTILE fill to the clear depth 1.0 (stencil in HTILE) must sample as 1.0");
    Require(sample(0xfffffff0u, true) == DccKeys::Clear1111, "an HTILE fill to the clear depth 1.0 (depth only) must sample as 1.0");
    Require(sample(0u, true) == DccKeys::Clear0000, "an HTILE fill to the clear depth 0.0 must sample as 0.0");
    Require(sample(0xfffc000fu, true) == DccKeys::Uncompressed, "an expanded HTILE word means the depth plane holds its texels: read as stored");
    Require(sample(0xfffc0000u, false) == DccKeys::Uncompressed, "HTILE words nothing filled are not read as a clear");
    Require(unlockedSample(0xfffc0000u) == DccKeys::Uncompressed, "a caller without the GPU lock reads a covered, proved HTILE clear as stored");
    Require(unlockedSample(0xfffc000fu) == DccKeys::Uncompressed, "a caller without the GPU lock still reads an expanded HTILE word as stored");
    std::fill(words.begin(), words.end(), 0xfffc0000u);
    words[words.size() / 2] = 0xfffc000fu;
    NoteHtileDepthClear(address, bytes);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(TextureClearKeys(resource, extent.width * extent.height * 4u) == DccKeys::Uncompressed, "one expanded tile among cleared ones must read the texels as stored");
    }
    forget();
    std::fill(words.begin(), words.begin() + words.size() / 2, 0xfffffff0u);
    std::fill(words.begin() + words.size() / 2, words.end(), 0xfffc0000u);
    NoteHtileDepthClear(address, bytes);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(TextureClearKeys(resource, extent.width * extent.height * 4u) == DccKeys::Uncompressed, "HTILE words of two layouts must not prove a clear");
        Require(ProvedClearKeys(resource, extent.width * extent.height * 4u, proofSlot) == DccKeys::Uncompressed, "a proved lookup of HTILE words of two layouts must read the texels as stored");
    }
    forget();
    resource.dimension = TextureDimension::k2DArray;
    resource.baseArray = 0u;
    resource.depthOrLastArray = 0u;
    Require(sample(0xfffc0000u, true) == DccKeys::Clear1111, "a single-layer array texture over an HTILE fill must sample as the clear depth");
    resource.depthOrLastArray = 3u;
    Require(sample(0xfffc0000u, true) == DccKeys::Uncompressed, "a layered texture over an HTILE fill must take the DCC key path, which reads the mixed HTILE words as stored");
    resource.baseArray = 2u;
    resource.depthOrLastArray = 2u;
    Require(sample(0xfffc0000u, true) == DccKeys::Uncompressed, "a single-layer view of a later layer over an HTILE fill must take the DCC key path, which reads the mixed HTILE words as stored");
    resource.baseArray = 0u;
    resource.depthOrLastArray = 3u;
    resource.dimension = TextureDimension::kCube;
    Require(sample(0xfffc0000u, true) == DccKeys::Uncompressed, "a cube texture over an HTILE fill must take the DCC key path, which reads the mixed HTILE words as stored");
    Require(sample(0u, true) == DccKeys::Clear0000, "a cube texture over an HTILE fill whose DCC bytes are uniform reads those keys, not a proof from layer 0");
    resource.dimension = TextureDimension::k1DArray;
    resource.baseArray = 0u;
    resource.depthOrLastArray = 0u;
    Require(sample(0xfffc0000u, true) == DccKeys::Clear1111, "a single-layer 1D array texture over an HTILE fill must sample as the clear depth");
    resource.depthOrLastArray = 3u;
    Require(sample(0xfffc0000u, true) == DccKeys::Uncompressed, "a layered 1D array texture over an HTILE fill must take the DCC key path, which reads the mixed HTILE words as stored");
    resource.baseArray = 2u;
    resource.depthOrLastArray = 2u;
    Require(sample(0xfffc0000u, true) == DccKeys::Uncompressed, "a single-layer 1D array view of a later layer over an HTILE fill must take the DCC key path, which reads the mixed HTILE words as stored");
    resource.baseArray = 0u;
    resource.depthOrLastArray = 3u;
    resource.dimension = TextureDimension::kCube;
    {
        alignas(64) std::array<std::uint8_t, 1024> clearKeys{};
        clearKeys.fill(0xc0);
        auto uncovered = resource;
        uncovered.dccAddress = reinterpret_cast<std::uint64_t>(clearKeys.data());
        Require(TextureClearKeys(uncovered, extent.width * extent.height * 4u) == DccKeys::Clear1111, "an uncovered cube texture with clear DCC keys must read as its clear value");
        uncovered.dimension = TextureDimension::k2DArray;
        uncovered.depthOrLastArray = 3u;
        Require(TextureClearKeys(uncovered, extent.width * extent.height * 4u) == DccKeys::Clear1111, "an uncovered layered texture with clear DCC keys must read as its clear value");
    }
    resource.dimension = TextureDimension::k2D;
    resource.depthOrLastArray = 0u;
    resource.baseArray = 2u;
    Require(sample(0xfffc0000u, true) == DccKeys::Uncompressed, "a 2D view of a later layer over an HTILE fill must take the DCC key path, which reads the mixed HTILE words as stored");
    resource.dimension = TextureDimension::k1D;
    Require(sample(0xfffc0000u, true) == DccKeys::Uncompressed, "a 1D view of a later layer over an HTILE fill must take the DCC key path, which reads the mixed HTILE words as stored");
    resource.dimension = TextureDimension::k2D;
    resource.baseArray = 0u;
    resource.samples = 4u;
    Require(sample(0xfffc0000u, true) == DccKeys::Uncompressed, "a multisampled texture over an HTILE fill must take the DCC key path, which reads the mixed HTILE words as stored");
    Require(sample(0u, true) == DccKeys::Clear0000, "a multisampled texture over an HTILE fill whose DCC bytes are uniform reads those keys, not a proof from the HTILE words");
    resource.samples = 1u;
    resource.mipCount = 3u;
    Require(sample(0xfffc0000u, true) == DccKeys::Uncompressed, "a multi-level texture over an HTILE fill must take the DCC key path, which reads the mixed HTILE words as stored");
    resource.mipCount = 1u;
    resource.lastLevel = 2u;
    Require(sample(0xfffc0000u, true) == DccKeys::Uncompressed, "a view exposing several levels over an HTILE fill must take the DCC key path, which reads the mixed HTILE words as stored");
    Require(sample(0u, true) == DccKeys::Clear0000, "a multi-level view over an HTILE fill whose DCC bytes are uniform reads those keys, not a proof from level 0");
    resource.lastLevel = 0u;
    std::fill(words.begin(), words.end(), 0xfffc0000u);
    NoteHtileDepthClear(address, bytes);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(ProvedClearKeys(resource, extent.width * extent.height * 4u, proofSlot) == DccKeys::Clear1111, "a proved lookup over an HTILE fill must give the clear depth");
    }
    forget();

    resource.format = 7u;
    resource.tileMode = TextureTileMode::kZ64KBX;
    resource.dccPipeAligned = true;
    resource.allocatedMipCount = 1u;
    Require(sample(0xfffffff0u, false) == DccKeys::Clear1111, "a pipe-aligned Z texture must sample the uniform D16 depth clear without a registered fill");
    Require(sample(0u, false) == DccKeys::Clear0000, "a pipe-aligned Z texture must sample a uniform clear to zero");
    NoteCopyDestination(address + bytes - sizeof(std::uint32_t), sizeof(std::uint32_t));
    Require(sample(0xfffffff0u, false) == DccKeys::Uncompressed,
            "an unregistered pipe-aligned Z texture must read copied HTILE words as stored");
    Require(sample(0xfffffff0u, true) == DccKeys::Clear1111,
            "an explicit HTILE clear after a copy must supply the clear depth");
    std::fill(words.begin(), words.end(), 0xfffffff0u);
    words.back() = 0xfffc000fu;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(TextureClearKeys(resource, extent.width * extent.height * 2u) == DccKeys::Uncompressed,
                "a word at the end of the HTILE allocation that is expanded prevents proving a clear");
    }
    resource.tileMode = TextureTileMode::kR64KBX;
    Require(sample(0xfffffff0u, false) == DccKeys::Uncompressed, "the same byte pattern on a render-target swizzle is not a depth clear");
}

void htileR16DepthSampleKeysTests() {
    constexpr VkExtent2D extent{64, 64};
    constexpr std::uint64_t guestBytes = extent.width * extent.height * 2u;
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> words(bytes / 4u);
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    GuestTextureResource resource{};
    resource.width = extent.width;
    resource.height = extent.height;
    resource.format = 7;
    resource.dccAddress = address;
    Require(ResolveTextureFormat(resource.format) == VK_FORMAT_R16_UNORM, "guest format 7 must be the R16 unorm depth view");
    DccKeyProof proofSlot;
    const auto forget = [&] {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(address), bytes);
    };
    const auto sample = [&](std::uint32_t word, bool filled, bool locked) {
        std::fill(words.begin(), words.end(), word);
        if (filled) NoteHtileDepthClear(address, bytes);
        DccKeys keys;
        if (locked) {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            keys = TextureClearKeys(resource, guestBytes);
        } else {
            keys = TextureClearKeys(resource, guestBytes);
        }
        forget();
        return keys;
    };
    Require(sample(0xfffc0000u, true, true) == DccKeys::Clear1111, "an R16 depth view over an HTILE fill to 1.0 (stencil in HTILE) must sample as 1.0");
    Require(sample(0xfffffff0u, true, true) == DccKeys::Clear1111, "an R16 depth view over an HTILE fill to 1.0 (depth only) must sample as 1.0");
    Require(sample(0u, true, true) == DccKeys::Clear0000, "an R16 depth view over an HTILE fill to 0.0 must sample as 0.0");
    Require(sample(0xfffc000fu, true, true) == DccKeys::Uncompressed, "an R16 depth view over expanded HTILE words must read its texels as stored");
    Require(sample(0xfffc0000u, false, true) == DccKeys::Uncompressed, "an R16 depth view over HTILE words nothing filled must not read as a clear");
    Require(sample(0xfffc0000u, true, false) == DccKeys::Uncompressed, "an R16 depth view read without the GPU lock must read a covered HTILE clear as stored");
    std::fill(words.begin(), words.end(), 0u);
    NoteHtileDepthClear(address, bytes);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(ProvedClearKeys(resource, guestBytes, proofSlot) == DccKeys::Clear0000, "a proved lookup of an R16 depth view over an HTILE fill must give the clear depth");
    }
    forget();
    resource.dimension = TextureDimension::k2DArray;
    resource.depthOrLastArray = 3u;
    Require(sample(0xfffc0000u, true, true) == DccKeys::Uncompressed, "a layered R16 depth view over an HTILE fill must take the DCC key path, which reads the mixed HTILE words as stored");
}

void htileFillDropTests() {
    constexpr VkExtent2D extent{64, 64};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> words(bytes / 4u, 0xfffc0000u);
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    GuestTextureResource resource{};
    resource.width = extent.width;
    resource.height = extent.height;
    resource.format = 22;
    resource.dccAddress = address;
    const auto keys = [&] {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        return TextureClearKeys(resource, extent.width * extent.height * 4u);
    };
    const auto forget = [&] {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(address), bytes);
    };
    const auto base = RegisteredHtileFillCount();
    {
        PendingHtileFill fill;
        NoteHtileDepthClear(address, bytes, 0u, fill.note);
        Require(RegisteredHtileFillCount() == base + 1u, "a fill noted in dispatch preparation must be registered");
        Require(keys() == DccKeys::Uncompressed, "a fill whose dispatch is not recorded yet must not prove a sampled clear");
    }
    Require(RegisteredHtileFillCount() == base, "a dispatch dropped after preparation must take its HTILE fill record back");
    Require(keys() == DccKeys::Uncompressed, "a dispatch dropped after preparation must not leave a sampled clear");
    {
        PendingHtileFill fill;
        NoteHtileDepthClear(address, bytes, 0u, fill.note);
        fill.Commit();
        Require(keys() == DccKeys::Clear1111, "a fill whose dispatch is recorded must prove the sampled clear");
    }
    Require(keys() == DccKeys::Clear1111, "a committed fill must stay registered after its dispatch returns");
    forget();
    NoteHtileDepthClear(address, bytes);
    {
        PendingHtileFill fill;
        NoteHtileDepthClear(address, bytes, 0u, fill.note);
        Require(keys() == DccKeys::Uncompressed, "a pending refill of a filled range must not prove a sampled clear");
    }
    Require(keys() == DccKeys::Clear1111, "a dropped refill must bring back the earlier recorded fill");
    Require(RegisteredHtileFillCount() == base + 1u, "a dropped refill must leave exactly the earlier record");
    forget();
    {
        PendingHtileFill outer;
        NoteHtileDepthClear(address, bytes, 0u, outer.note);
        {
            PendingHtileFill inner;
            NoteHtileDepthClear(address, bytes, 0u, inner.note);
        }
        Require(RegisteredHtileFillCount() == base + 1u && keys() == DccKeys::Uncompressed, "a dropped re-dispatch must leave the outer dispatch's fill pending");
        outer.Commit();
        Require(keys() == DccKeys::Clear1111, "the outer dispatch's fill must prove the clear once recorded");
    }
    forget();
    {
        PendingHtileFill outer;
        NoteHtileDepthClear(address, bytes, 0u, outer.note);
        {
            PendingHtileFill inner;
            NoteHtileDepthClear(address, bytes, 0u, inner.note);
            inner.Commit();
        }
    }
    Require(keys() == DccKeys::Clear1111, "an outer dispatch returning after its re-dispatch was recorded must keep the recorded fill");
    forget();
    {
        PendingHtileFill fill;
        NoteHtileDepthClear(address, bytes, 0u, fill.note);
        forget();
    }
    Require(RegisteredHtileFillCount() == base, "a drop after the range was retired must not bring the record back");
    {
        PendingHtileFill fill;
        NoteHtileDepthClear(address, bytes, 0u, fill.note);
        NoteHtileDepthClear(address, bytes);
    }
    Require(keys() == DccKeys::Clear1111, "a drop must leave a later fill noted outside a dispatch");
    forget();
    const auto forgetPart = [&](std::size_t begin, std::size_t size) {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(address + begin), size);
    };
    constexpr std::size_t parts = 4u;
    for (const bool recorded : {false, true}) {
        {
            PendingHtileFill fill;
            NoteHtileDepthClear(address - bytes, bytes * parts, 0u, fill.note);
            forgetPart(bytes, bytes);
            Require(RegisteredHtileFillCount() == base + 2u && keys() == DccKeys::Uncompressed, "a pending fill that lost its middle must keep both ends pending");
            if (recorded) fill.Commit();
        }
        Require(RegisteredHtileFillCount() == (recorded ? base + 2u : base), recorded ? "a recorded fill must keep the ends beside a replaced range" : "a dropped dispatch must take back every part of its fill that a replacement left");
        Require(keys() == (recorded ? DccKeys::Clear1111 : DccKeys::Uncompressed), recorded ? "a recorded fill must prove the clear of the part that was kept" : "a dropped dispatch must not leave a sampled clear in a part of its fill");
        forgetPart(0u - bytes, bytes * parts);
    }
    NoteHtileDepthClear(address, bytes);
    {
        PendingHtileFill fill;
        NoteHtileDepthClear(address, bytes, 0u, fill.note);
        forgetPart(bytes / 2u, bytes / 2u);
    }
    Require(keys() == DccKeys::Uncompressed, "a dropped refill must not bring back the replaced part of an earlier fill");
    Require(RegisteredHtileFillCount() == base + 1u, "a dropped refill must bring back the part of an earlier fill that was not replaced");
    forget();
    Require(RegisteredHtileFillCount() == base, "the fill drop tests must leave the registry as they found it");
}

void evictedCopyCapTests() {
    constexpr VkExtent2D extent{64, 64};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> storage(bytes / 4u + 16u);
    const std::span words(storage.data() + 8u, bytes / 4u);
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    GuestTextureResource descriptor{};
    descriptor.width = extent.width;
    descriptor.height = extent.height;
    descriptor.mipCount = 1u;
    descriptor.allocatedMipCount = 1u;
    descriptor.format = 7u;
    descriptor.dimension = TextureDimension::k2D;
    descriptor.tileMode = TextureTileMode::kZ64KBX;
    descriptor.dccPipeAligned = true;
    descriptor.dccAddress = address;
    const auto keys = [&] {
        std::fill(words.begin(), words.end(), 0xfffffff0u);
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        return TextureClearKeys(descriptor, extent.width * extent.height * BytesPerElement(descriptor.format));
    };
    Require(EvictedCopyRangeCount() == 0u, "the evicted copy cap test must start with no evicted copy range");
    const std::uint64_t first = address - 512u * bytes;
    const std::size_t span = 517u * bytes;
    const std::uint64_t spacing = std::max<std::uint64_t>(bytes * 8u, 0x1000u);
    NoteCopyDestination(first, span);
    for (std::uint64_t index = 0u; index < 256u + 63u; ++index) NoteCopyDestination(0xffd0000000000000ull + index * spacing, 16u);
    Require(keys() == DccKeys::Uncompressed, "a pipe-aligned Z descriptor under an evicted copy range must read the texels as stored");
    for (std::uint64_t index = 0u; index < 100u; ++index) NoteHtileDepthClear(first + (index + 1u) * 4u * bytes, 2u * bytes);
    Require(EvictedCopyRangeCount() <= 64u, "100 fills inside an evicted copy range must leave at most 64 evicted ranges, not " + std::to_string(EvictedCopyRangeCount()));
    Require(keys() == DccKeys::Uncompressed, "fills beside the metadata must not drop the evicted copy over it");
    NoteHtileDepthClear(address, bytes);
    Require(keys() == DccKeys::Clear1111, "a fill over the metadata must stay uncovered when the evicted ranges around it are compacted");
    for (std::uint64_t index = 0u; index < 256u; ++index) NoteCopyDestination(0xff90000000000000ull + index * spacing, 16u);
    Require(keys() == DccKeys::Clear1111, "an unrelated eviction after a fill must not merge the evicted pieces back over the filled metadata");
    NoteHtileDepthClear(first, span);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(first), span);
    }
}

void replacedCopyTests() {
    constexpr VkExtent2D extent{64, 64};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> storage(bytes / 4u + 48u);
    const std::span words(storage.data() + 24u, bytes / 4u);
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    GuestTextureResource descriptor{};
    descriptor.width = extent.width;
    descriptor.height = extent.height;
    descriptor.mipCount = 1u;
    descriptor.allocatedMipCount = 1u;
    descriptor.format = 7u;
    descriptor.dimension = TextureDimension::k2D;
    descriptor.tileMode = TextureTileMode::kZ64KBX;
    descriptor.dccPipeAligned = true;
    descriptor.dccAddress = address;
    const auto keys = [&] {
        std::fill(words.begin(), words.end(), 0xfffffff0u);
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        return TextureClearKeys(descriptor, extent.width * extent.height * BytesPerElement(descriptor.format));
    };
    const auto replace = [&](std::uint64_t first, std::size_t size) {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(first), size);
    };
    const auto evictAll = [&] {
        for (std::uint64_t index = 0u; index < 256u; ++index) NoteCopyDestination(0xffe0000000000000ull + index * 0x1000u, 16u);
    };
    const auto reset = [&] {
        NoteHtileDepthClear(address - 64u, bytes + 128u);
        replace(address - 64u, bytes + 128u);
    };
    reset();
    Require(keys() == DccKeys::Clear1111, "the replaced copy test must start from a descriptor that proves its clear");

    NoteCopyDestination(address - 32u, bytes + 64u);
    Require(keys() == DccKeys::Uncompressed, "a pipe-aligned Z descriptor under a copy must read the texels as stored");
    replace(address, bytes);
    Require(keys() == DccKeys::Clear1111, "replaced memory must not stay marked as copied by a copy range that covered it");
    reset();

    NoteCopyDestination(address - 32u, bytes + 64u);
    evictAll();
    Require(keys() == DccKeys::Uncompressed, "a pipe-aligned Z descriptor under an evicted copy must read the texels as stored");
    replace(address, bytes);
    Require(keys() == DccKeys::Clear1111, "replaced memory must not stay marked as copied by an evicted copy range that covered it");
    reset();

    for (const bool evicted : {false, true}) {
        const std::string which = evicted ? "an evicted" : "a";
        {
            PendingHtileFill fill;
            NoteHtileDepthClear(address, bytes, 0u, fill.note);
            NoteCopyDestination(address - 64u, bytes + 64u);
            if (evicted) evictAll();
            replace(address - 64u, 64u);
            fill.Commit();
        }
        Require(keys() == DccKeys::Uncompressed, "the part of " + which + " copy range left after a replace must keep its serial, so a fill noted before the copy does not forget it");
        reset();
    }

    for (std::uint64_t index = 0u; index < 400u; ++index) NoteCopyDestination(0xffc0000000000000ull + index * 0x100000u, 16u);
    Require(EvictedCopyRangeCount() == 64u, "400 copies far apart must fill the evicted copy ranges to 64, not " + std::to_string(EvictedCopyRangeCount()));
    NoteCopyDestination(address - 64u, bytes + 128u);
    evictAll();
    replace(address, bytes);
    Require(EvictedCopyRangeCount() <= 64u, "a replace inside a full evicted copy list must leave at most 64 evicted ranges, not " + std::to_string(EvictedCopyRangeCount()));
    Require(keys() == DccKeys::Clear1111, "a replace inside a full evicted copy list must leave the replaced span uncovered when the list is compacted");
    reset();

    replace(0u, std::numeric_limits<std::size_t>::max());
    Require(EvictedCopyRangeCount() == 0u, "replacing every address must leave no evicted copy range, not " + std::to_string(EvictedCopyRangeCount()));
    for (std::uint64_t index = 0u; index < 320u; ++index) NoteCopyDestination(0xff80000000000000ull + index * 0x100000u, 16u);
    NoteCopyDestination(address - 64u, bytes + 128u);
    for (std::uint64_t index = 0u; index < 256u; ++index) NoteCopyDestination(0xff60000000000000ull + index * 0x100000u, 16u);
    Require(keys() == DccKeys::Uncompressed, "a pipe-aligned Z descriptor under a copy pushed out to the evicted list must read the texels as stored");
    replace(address, bytes);
    Require(keys() == DccKeys::Clear1111, "replaced memory must not stay marked as copied by the pieces of an evicted copy range");
    for (std::uint64_t index = 0u; index < 256u; ++index) NoteCopyDestination(0xff40000000000000ull + index * 0x100000u, 16u);
    Require(EvictedCopyRangeCount() <= 64u, "an unrelated eviction after a replace must leave at most 64 evicted ranges, not " + std::to_string(EvictedCopyRangeCount()));
    Require(keys() == DccKeys::Clear1111, "an unrelated eviction after a replace must not merge the two pieces of an evicted copy range back over the replaced span");
    NoteCopyDestination(address, 16u);
    Require(keys() == DccKeys::Uncompressed, "a copy into the replaced span after the compaction must mark it again");
    reset();
}

void htileDescriptorProofTests() {
    constexpr VkExtent2D extent{64, 64};
    const auto bytes = static_cast<std::size_t>(HtileMetadataBytes(extent));
    std::vector<std::uint32_t> storage(bytes / 4u + 16u);
    const std::span words(storage.data() + 8u, bytes / 4u);
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words.data()));
    GuestTextureResource descriptor{};
    descriptor.width = extent.width;
    descriptor.height = extent.height;
    descriptor.mipCount = 1u;
    descriptor.allocatedMipCount = 1u;
    descriptor.format = 7u;
    descriptor.dimension = TextureDimension::k2D;
    descriptor.tileMode = TextureTileMode::kZ64KBX;
    descriptor.dccPipeAligned = true;
    descriptor.dccAddress = address;
    const auto forget = [&] {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(address - 32u), bytes + 64u);
    };
    const auto forgetCopies = [&] {
        NoteHtileDepthClear(address - 32u, bytes + 64u);
        forget();
    };
    const auto keysOf = [&](const GuestTextureResource& resource, std::uint32_t word) {
        std::fill(words.begin(), words.end(), word);
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        return TextureClearKeys(resource, extent.width * extent.height * BytesPerElement(resource.format));
    };
    const auto stored = [&](const GuestTextureResource& resource, const std::string& what) {
        Require(keysOf(resource, 0xfffffff0u) == DccKeys::Uncompressed, what + " must read the texels as stored, not the depth-only clear to 1.0");
        Require(keysOf(resource, 0xfffc0000u) == DccKeys::Uncompressed, what + " must read the texels as stored, not the stencil-layout clear to 1.0");
    };
    forgetCopies();
    for (const std::uint32_t format : {7u, 22u}) {
        auto resource = descriptor;
        resource.format = format;
        const auto name = std::string(format == 7u ? "an R16 unorm" : "an R32 float") + " pipe-aligned Z descriptor without a fill";
        Require(keysOf(resource, 0xfffffff0u) == DccKeys::Clear1111, name + " over depth-only words of a clear to 1.0 must sample 1.0");
        Require(keysOf(resource, 0xfffc0000u) == DccKeys::Clear1111, name + " over stencil-layout words of a clear to 1.0 must sample 1.0");
        Require(keysOf(resource, 0u) == DccKeys::Clear0000, name + " over words of a clear to 0.0 must sample 0.0");
        Require(keysOf(resource, 0xfffc000fu) == DccKeys::Uncompressed, name + " over expanded words must read the texels as stored");
        std::fill(words.begin(), words.end(), 0xfffffff0u);
        words[words.size() / 2u] = 0xfffc000fu;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            Require(TextureClearKeys(resource, extent.width * extent.height * BytesPerElement(format)) == DccKeys::Uncompressed, name + " with one expanded word must read the texels as stored");
        }
        std::fill(words.begin(), words.end(), 0xfffc0000u);
        Require(TextureClearKeys(resource, extent.width * extent.height * BytesPerElement(format)) == DccKeys::Uncompressed, name + " read without the GPU lock must read the texels as stored");
    }
    {
        auto resource = descriptor;
        resource.format = 56u;
        stored(resource, "a colour format on a pipe-aligned Z descriptor");
    }
    for (const auto mode : {TextureTileMode::kR64KBX, TextureTileMode::kD64KBX, TextureTileMode::kS64KBX, TextureTileMode::kStandard64KB, TextureTileMode::kLinear}) {
        auto resource = descriptor;
        resource.tileMode = mode;
        stored(resource, "a pipe-aligned descriptor of tile mode " + std::to_string(static_cast<int>(mode)));
    }
    {
        auto resource = descriptor;
        resource.dccPipeAligned = false;
        stored(resource, "a Z descriptor whose metadata is not pipe-aligned");
    }
    {
        auto resource = descriptor;
        resource.dimension = TextureDimension::k2DArray;
        resource.depthOrLastArray = 3u;
        stored(resource, "a layered pipe-aligned Z descriptor");
        resource.depthOrLastArray = 0u;
        stored(resource, "a single-layer array pipe-aligned Z descriptor");
        resource.dimension = TextureDimension::k2D;
        resource.depthOrLastArray = 3u;
        stored(resource, "a 2D pipe-aligned Z descriptor with a last-array field");
        resource.depthOrLastArray = 2u;
        resource.baseArray = 2u;
        stored(resource, "a pipe-aligned Z view of a later layer");
    }
    for (const auto dimension : {TextureDimension::kCube, TextureDimension::k3D, TextureDimension::k2DMsaa, TextureDimension::k1D}) {
        auto resource = descriptor;
        resource.dimension = dimension;
        stored(resource, "a pipe-aligned Z descriptor of dimension " + std::to_string(static_cast<int>(dimension)));
    }
    {
        auto resource = descriptor;
        resource.mipCount = 3u;
        resource.allocatedMipCount = 3u;
        stored(resource, "a multi-level pipe-aligned Z descriptor");
        resource.mipCount = 1u;
        stored(resource, "a one-level view of a multi-level pipe-aligned Z allocation");
        resource.allocatedMipCount = 1u;
        resource.lastLevel = 2u;
        stored(resource, "a pipe-aligned Z view exposing several levels");
        resource.lastLevel = 1u;
        resource.baseLevel = 1u;
        stored(resource, "a pipe-aligned Z view of a later level");
    }
    for (const std::uint32_t samples : {2u, 4u, 8u}) {
        auto resource = descriptor;
        resource.samples = samples;
        stored(resource, "a pipe-aligned Z descriptor of " + std::to_string(samples) + " samples");
    }

    NoteCopyDestination(address + bytes / 2u, 16u);
    stored(descriptor, "a pipe-aligned Z descriptor with copied metadata words in the middle");
    stored(descriptor, "a pipe-aligned Z descriptor read again after a copy and no clear");
    NoteHtileDepthClear(address, bytes / 2u);
    stored(descriptor, "a pipe-aligned Z descriptor whose copied words a later fill of the other half did not cover");
    NoteHtileDepthClear(address, bytes);
    Require(keysOf(descriptor, 0xfffffff0u) == DccKeys::Clear1111, "a fill over the whole metadata after a partial copy must give the descriptor its clear again");
    forget();
    NoteCopyDestination(address + bytes - 4u, 4u);
    stored(descriptor, "a copy into the metadata after a fill");
    forgetCopies();

    NoteCopyDestination(address - 16u, 32u);
    stored(descriptor, "a copy straddling the start of the metadata");
    NoteHtileDepthClear(address, bytes);
    stored(descriptor, "a copy straddling the start of the metadata that a fill of the metadata alone does not contain");
    forgetCopies();
    Require(keysOf(descriptor, 0xfffffff0u) == DccKeys::Clear1111, "a fill containing the straddling copy must give the descriptor its clear again");

    NoteCopyDestination(address + bytes / 2u, 16u);
    {
        PendingHtileFill fill;
        NoteHtileDepthClear(address, bytes, 0u, fill.note);
        stored(descriptor, "a copy into the metadata under a fill whose dispatch is not recorded yet");
    }
    stored(descriptor, "a copy into the metadata after a fill whose dispatch was dropped");
    {
        PendingHtileFill fill;
        NoteHtileDepthClear(address, bytes, 0u, fill.note);
        fill.Commit();
    }
    Require(keysOf(descriptor, 0xfffffff0u) == DccKeys::Clear1111, "a fill whose dispatch was recorded must give the descriptor its clear again after a copy");
    forget();
    {
        PendingHtileFill fill;
        NoteHtileDepthClear(address, bytes, 0u, fill.note);
        NoteCopyDestination(address + bytes / 2u, 16u);
        fill.Commit();
    }
    stored(descriptor, "a copy into the metadata made after a fill was noted and before its dispatch was recorded");
    forgetCopies();
    Require(keysOf(descriptor, 0xfffffff0u) == DccKeys::Clear1111, "a fill noted after that copy must give the descriptor its clear again");

    NoteCopyDestination(address - 32u, 16u);
    NoteCopyDestination(address + bytes + 16u, 16u);
    Require(keysOf(descriptor, 0xfffffff0u) == DccKeys::Clear1111, "copies next to the metadata but outside it must not stop the proof");
    forgetCopies();

    {
        PendingHtileFill fill;
        NoteHtileDepthClear(address, bytes, 0u, fill.note);
        stored(descriptor, "a pipe-aligned Z descriptor under a fill whose dispatch is not recorded yet, with no copy");
        fill.Commit();
        Require(keysOf(descriptor, 0xfffffff0u) == DccKeys::Clear1111, "a fill whose dispatch was recorded, with no copy, must give the descriptor its clear");
    }
    forget();
    {
        PendingHtileFill fill;
        NoteHtileDepthClear(address + bytes / 2u, bytes / 2u, 0u, fill.note);
        stored(descriptor, "a pipe-aligned Z descriptor under a pending fill of half its metadata, with no copy");
    }
    forget();
    Require(keysOf(descriptor, 0xfffffff0u) == DccKeys::Clear1111, "a dropped pending fill must leave the descriptor's proof as it was");
    const auto unlockedKeys = [&](std::uint32_t word) {
        std::fill(words.begin(), words.end(), word);
        return TextureClearKeys(descriptor, extent.width * extent.height * BytesPerElement(descriptor.format));
    };
    {
        PendingHtileFill fill;
        NoteHtileDepthClear(address, bytes, 0u, fill.note);
        Require(unlockedKeys(0u) == DccKeys::Uncompressed, "a pipe-aligned Z descriptor under a fill whose dispatch is not recorded yet, read without the GPU lock, must read the texels as stored, not uniform DCC keys");
    }
    forget();
    NoteCopyDestination(address + bytes / 2u, 16u);
    Require(unlockedKeys(0u) == DccKeys::Uncompressed, "a pipe-aligned Z descriptor over copied words, read without the GPU lock, must read the texels as stored, not uniform DCC keys");
    forgetCopies();

    for (const std::uint32_t format : {7u, 22u}) {
        auto resource = descriptor;
        resource.format = format;
        const auto name = std::string(format == 7u ? "an R16 unorm" : "an R32 float") + " pipe-aligned Z descriptor without a fill";
        Require(keysOf(resource, 0xc0c0c0c0u) == DccKeys::Clear1111, name + " over uniform DCC keys of a clear to 1111 must keep the DCC clear, not read the texels as stored");
        Require(keysOf(resource, 0xffffffffu) == DccKeys::Uncompressed, name + " over uncompressed DCC keys must read the texels as stored");
        NoteHtileDepthClear(address, bytes);
        Require(keysOf(resource, 0xc0c0c0c0u) == DccKeys::Uncompressed, name + " over a recorded fill must read words that prove no HTILE clear as stored");
        forget();
        NoteCopyDestination(address + bytes / 2u, 16u);
        Require(keysOf(resource, 0xc0c0c0c0u) == DccKeys::Clear1111, name + " over copied uniform DCC keys of a clear to 1111 must keep the DCC clear, not read the texels as stored");
        stored(resource, name + " over copied words that look like an HTILE clear");
        {
            PendingHtileFill fill;
            NoteHtileDepthClear(address, bytes, 0u, fill.note);
            Require(keysOf(resource, 0xc0c0c0c0u) == DccKeys::Uncompressed, name + " over copied words under a fill whose dispatch is not recorded yet must read the texels as stored");
        }
        forgetCopies();
    }

    NoteCopyDestination(address + bytes / 2u, 16u);
    for (std::uint64_t index = 0u; index < 400u; ++index) NoteCopyDestination(0xfff0000000000000ull + index * 0x100u, 16u);
    stored(descriptor, "a pipe-aligned Z descriptor whose copied words were pushed out of the newest 256 copy ranges");
    forgetCopies();
    Require(keysOf(descriptor, 0xfffffff0u) == DccKeys::Clear1111, "a fill containing an evicted copy must give the descriptor its clear again");

    const auto beyond = address + bytes;
    const std::size_t span = static_cast<std::size_t>(beyond - address) + 400u * 0x1000u + 64u;
    NoteCopyDestination(address + bytes - 16u, 16u);
    for (std::uint64_t index = 0u; index < 400u; ++index) NoteCopyDestination(beyond + index * 0x1000u, 16u);
    stored(descriptor, "a pipe-aligned Z descriptor whose evicted copy was merged with copies outside its metadata");
    forgetCopies();
    Require(keysOf(descriptor, 0xfffffff0u) == DccKeys::Clear1111, "a fill over the metadata must cut it out of an evicted copy range merged with copies outside it");
    NoteHtileDepthClear(address - 32u, span);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        RetireReplacedDepth_nid_no_patch(static_cast<std::uintptr_t>(address - 32u), span);
    }
}

void packedFloatDccClearTests() {
    for (const bool alphaOnMsb : {false, true}) {
        for (const auto keys : {DccKeys::Clear0000, DccKeys::Clear0001, DccKeys::Clear1110, DccKeys::Clear1111}) {
            std::array<std::uint32_t, 4> texels{};
            texels.fill(0xdeadbeefu);
            Require(FillDccClear(VK_FORMAT_B10G11R11_UFLOAT_PACK32, keys, alphaOnMsb, std::as_writable_bytes(std::span(texels))), "packed float fast clear was not encoded");
            const std::uint32_t expected = keys == DccKeys::Clear1110 || keys == DccKeys::Clear1111 ? 0x781e03c0u : 0u;
            for (const auto texel : texels) Require(texel == expected, "packed float DCC clear did not encode RGB zero or one");
        }
    }
    Require(DccClearTextureFormat(36u) == VK_FORMAT_B10G11R11_UFLOAT_PACK32 && DccClearTextureFormat(43u) == VK_FORMAT_B10G11R11_UFLOAT_PACK32, "formats 36 and 43 DCC clears must use native packed float layout");
    alignas(64) std::array<std::uint8_t, 4> keys{};
    GuestTextureResource resource{};
    resource.dccAddress = reinterpret_cast<std::uint64_t>(keys.data());
    for (const std::uint32_t format : {36u, 43u}) {
        resource.format = format;
        keys.fill(0xc0);
        Require(TextureClearKeys(resource, 1024) == DccKeys::Clear1111, "packed float texture format " + std::to_string(format) + " discarded its white fast-clear keys");
        keys.fill(0x80);
        Require(TextureClearKeys(resource, 1024) == DccKeys::Clear1110, "packed float texture format " + std::to_string(format) + " discarded its 1110 fast-clear keys");
        for (const auto [keysVal, expected] : {std::pair{DccKeys::Clear1111, 0x781e03c0u}, {DccKeys::Clear1110, 0x781e03c0u}, {DccKeys::Clear0000, 0u}}) {
            std::array<std::uint32_t, 4> surface{};
            ReadTextureSurface(resource, keysVal, std::as_writable_bytes(std::span(surface)));
            for (const auto texel : surface) Require(texel == expected, "packed float format " + std::to_string(format) + " DCC clear surface read produced unexpected texel value");
        }
    }
}

void color1555DccClearTests() {
    for (std::uint32_t swap = 0; swap < 4; ++swap) Require(DccAlphaOnMsb(VK_FORMAT_A1R5G5B5_UNORM_PACK16, swap) == (swap < 2u), "a 1_5_5_5 target with component swap " + std::to_string(swap) + " did not keep its DCC alpha in the field that holds the export alpha");
    struct Case {
        DccKeys keys;
        bool alphaOnMsb;
        std::uint16_t texel;
        std::array<float, 4> clear;
    };
    for (const auto& test : {Case{DccKeys::Clear0000, true, 0x0000u, {0, 0, 0, 0}}, Case{DccKeys::Clear0001, true, 0x8000u, {0, 0, 0, 1}}, Case{DccKeys::Clear1110, true, 0x7fffu, {1, 1, 1, 0}}, Case{DccKeys::Clear1111, true, 0xffffu, {1, 1, 1, 1}},
                             Case{DccKeys::Clear0000, false, 0x0000u, {0, 0, 0, 0}}, Case{DccKeys::Clear0001, false, 0x001fu, {0, 0, 1, 0}}, Case{DccKeys::Clear1110, false, 0xffe0u, {1, 1, 0, 1}}, Case{DccKeys::Clear1111, false, 0xffffu, {1, 1, 1, 1}}}) {
        const std::string what = std::string("the ") + DccKeysName(test.keys) + " DCC clear of an A1R5G5B5 target with its DCC alpha " + (test.alphaOnMsb ? "in bit 15" : "in bits 0-4");
        std::array<std::uint16_t, 8> texels{};
        texels.fill(0x5a5au);
        Require(FillDccClear(VK_FORMAT_A1R5G5B5_UNORM_PACK16, test.keys, test.alphaOnMsb, std::as_writable_bytes(std::span(texels))), what + " was not encoded");
        for (const auto texel : texels) Require(texel == test.texel, what + " stored the wrong halfword");
        std::array<std::uint32_t, 4> pattern{};
        std::memcpy(pattern.data(), texels.data(), sizeof(pattern));
        VkClearColorValue clear{};
        Require(ClearColorForTexel(VK_FORMAT_A1R5G5B5_UNORM_PACK16, 2, pattern, clear), what + " has no host clear value");
        for (std::uint32_t component = 0; component < 4; ++component) Require(clear.float32[component] == test.clear[component], what + " cleared the wrong A1R5G5B5 components");
    }
}

void dccClearChannelTests() {
    std::array<std::byte, 16> texels{};
    alignas(64) std::array<std::uint8_t, 16> keys{};
    GuestTextureResource resource{};
    resource.dccAddress = reinterpret_cast<std::uint64_t>(keys.data());
    const auto read = [&](std::uint32_t format, std::uint8_t key) {
        keys.fill(key);
        resource.format = format;
        return TextureClearKeys(resource, keys.size() * 256u);
    };
    for (const std::uint32_t format : {1u, 2u, 5u, 6u, 7u, 8u, 11u, 12u, 13u}) {
        const auto name = "guest format " + std::to_string(format);
        Require(read(format, 0x00) == DccKeys::Clear0000 && read(format, 0x40) == DccKeys::Clear0001 && read(format, 0x80) == DccKeys::Clear1110 && read(format, 0xc0) == DccKeys::Clear1111, name + " must keep its 0000, 0001, 1110 and 1111 DCC clear codes");
    }
    for (const auto format : {VK_FORMAT_R8_UNORM, VK_FORMAT_R8_SNORM, VK_FORMAT_R8_SINT, VK_FORMAT_R16_SFLOAT, VK_FORMAT_R32_SFLOAT}) {
        for (const bool alphaOnMsb : {false, true}) {
            for (const auto keys : {DccKeys::Clear0001, DccKeys::Clear1110, DccKeys::Clear1111}) Require(FillDccClear(format, keys, alphaOnMsb, texels), std::string("a one-channel ") + DccKeysName(keys) + " DCC clear was not encoded");
        }
    }
    for (const bool alphaOnMsb : {false, true}) {
        std::array<std::uint8_t, 16> pairs{};
        Require(FillDccClear(VK_FORMAT_R8G8_UNORM, DccKeys::Clear0001, alphaOnMsb, std::as_writable_bytes(std::span(pairs))), "a two-channel 0001 DCC clear was not encoded");
        for (std::size_t index = 0; index < pairs.size(); ++index) Require(pairs[index] == ((index % 2u == 1u) == alphaOnMsb ? 0xffu : 0u), "a two-channel 0001 DCC clear did not set the channel gfx8_get_dcc_clear_parameters takes as alpha");
    }
}

void packed16DccClearTests() {
    alignas(64) std::array<std::uint8_t, 4> keys{};
    GuestTextureResource resource{};
    resource.width = 16;
    resource.height = 16;
    resource.dccAddress = reinterpret_cast<std::uint64_t>(keys.data());
    const auto check = [&](std::uint32_t format, bool alphaOnMsb, std::uint8_t key, std::uint16_t expected) {
        resource.format = format;
        resource.dccAlphaOnMsb = alphaOnMsb;
        keys.fill(key);
        const auto name = "guest format " + std::to_string(format) + " under DCC key " + std::to_string(key) + (alphaOnMsb ? " with alpha on the MSB" : " with alpha on the LSB");
        const auto proved = TextureClearKeys(resource, 1024);
        Require(proved != DccKeys::Uncompressed, name + " is read as stored");
        std::array<std::uint16_t, 8> texels{};
        texels.fill(0x5a5au);
        ReadTextureSurface(resource, proved, std::as_writable_bytes(std::span(texels)));
        for (const auto texel : texels) Require(texel == expected, name + " read the wrong clear texel");
    };
    for (const auto alphaOnMsb : {false, true}) {
        for (const std::uint32_t format : {133u, 135u, 136u}) {
            check(format, alphaOnMsb, 0x00, 0x0000u);
            check(format, alphaOnMsb, 0xc0, 0xffffu);
        }
    }
    check(135u, false, 0x40, 0x0001u);
    check(135u, false, 0x80, 0xfffeu);
    check(135u, true, 0x40, 0xf800u);
    check(135u, true, 0x80, 0x07ffu);
    check(136u, false, 0x40, 0x000fu);
    check(136u, false, 0x80, 0xfff0u);
    check(136u, true, 0x40, 0xf000u);
    check(136u, true, 0x80, 0x0fffu);
    resource.format = 133u;
    for (const std::uint8_t key : {std::uint8_t{0x40}, std::uint8_t{0x80}}) {
        keys.fill(key);
        Require(TextureClearKeys(resource, 1024) == DccKeys::Uncompressed, "a 5_6_5 texture, which has no alpha channel, encoded a DCC clear code that sets alpha apart from color");
    }
}

void fillContractTests() {
    std::array<std::uint32_t, 4> texels;
    texels.fill(0xdeadbeefu);
    auto span = std::as_writable_bytes(std::span(texels));
    Require(!FillDccClear(VK_FORMAT_R8G8B8A8_UNORM, DccKeys::ClearRegister, false, span), "a register clear encoded a texel");
    for (const auto texel : texels) Require(texel == 0u, "a declined clear left its span untouched");
    texels.fill(0xdeadbeefu);
    Require(!FillDccClear(VK_FORMAT_R8G8B8A8_UNORM, DccKeys::Uncompressed, false, span), "an uncompressed code encoded a texel");
    for (const auto texel : texels) Require(texel == 0u, "a declined clear left its span untouched");
    std::array<std::byte, 10> partial;
    partial.fill(std::byte{0x5a});
    Require(FillDccClear(VK_FORMAT_B10G11R11_UFLOAT_PACK32, DccKeys::Clear1111, false, partial), "packed float fast clear was not encoded");
    const std::array<std::byte, 4> white{std::byte{0xc0}, std::byte{0x03}, std::byte{0x1e}, std::byte{0x78}};
    for (std::size_t index = 0; index < partial.size(); ++index) Require(partial[index] == (index < 8u ? white[index % 4u] : std::byte{0}), "a clear fill over a partial trailing element did not zero the tail");
    std::vector<std::byte> large(1003, std::byte{0x5a});
    Require(FillDccClear(VK_FORMAT_R16G16B16A16_SFLOAT, DccKeys::Clear1111, false, large), "half float fast clear was not encoded");
    const std::array<std::byte, 8> halfOne{std::byte{0x00}, std::byte{0x3c}, std::byte{0x00}, std::byte{0x3c}, std::byte{0x00}, std::byte{0x3c}, std::byte{0x00}, std::byte{0x3c}};
    for (std::size_t index = 0; index < large.size(); ++index) Require(large[index] == (index < 1000u ? halfOne[index % 8u] : std::byte{0}), "a clear fill over many elements did not repeat the element up to the last whole one");
}

void singleComponentDccClearTests() {
    std::array<std::byte, 16> texels{};
    struct Format {
        VkFormat vk;
        std::size_t bytes;
        std::uint32_t one;
    };
    const std::array formats{
        Format{VK_FORMAT_R8_UNORM, 1u, 0xffu},
        Format{VK_FORMAT_R8_SNORM, 1u, 0x7fu},
        Format{VK_FORMAT_R8_SINT, 1u, 0x7fu},
        Format{VK_FORMAT_R16_SNORM, 2u, 0x7fffu},
        Format{VK_FORMAT_R16_SINT, 2u, 0x7fffu},
        Format{VK_FORMAT_R16_SFLOAT, 2u, 0x3c00u},
        Format{VK_FORMAT_R32_SFLOAT, 4u, 0x3f800000u},
        Format{VK_FORMAT_R32_UINT, 4u, 0xffffffffu},
    };
    struct Clear {
        DccKeys keys;
        bool alphaOnMsb;
        bool one;
    };
    const std::array clears{
        Clear{DccKeys::Clear0000, false, false}, Clear{DccKeys::Clear0000, true, false},
        Clear{DccKeys::Clear0001, false, false}, Clear{DccKeys::Clear0001, true, true},
        Clear{DccKeys::Clear1110, false, true}, Clear{DccKeys::Clear1110, true, false},
        Clear{DccKeys::Clear1111, false, true}, Clear{DccKeys::Clear1111, true, true},
    };
    for (const auto& format : formats) {
        for (const auto& clear : clears) {
            texels.fill(std::byte{0x5a});
            Require(FillDccClear(format.vk, clear.keys, clear.alphaOnMsb, texels), "a single-channel DCC clear was not encoded");
            const auto expected = clear.one ? format.one : 0u;
            for (std::size_t i = 0; i < texels.size(); ++i) {
                const auto byte = static_cast<std::byte>((expected >> ((i % format.bytes) * 8u)) & 0xffu);
                Require(texels[i] == byte, "a single-channel DCC clear filled the wrong channel value");
            }
        }
    }
    for (const auto& [keys, texel] : {std::pair{DccKeys::Clear0000, 0u}, std::pair{DccKeys::Clear0001, 0x7f000000u}, std::pair{DccKeys::Clear1110, 0x007f7f7fu}, std::pair{DccKeys::Clear1111, 0x7f7f7f7fu}}) {
        std::array<std::uint32_t, 2> bgra{};
        Require(FillDccClear(VK_FORMAT_B8G8R8A8_SNORM, keys, true, std::as_writable_bytes(std::span(bgra))) && bgra == std::array{texel, texel}, "a BGRA8 snorm DCC clear filled the wrong texels");
    }
    std::array legacyTexels{0u, 0u};
    const bool previousProfile = ShaderRecompiler::GcnGuestShaders();
    ShaderRecompiler::SetGcnGuestShaders(true);
    const bool filled = FillDccClear(VK_FORMAT_R32_UINT, DccKeys::Clear0001, false, std::as_writable_bytes(std::span(legacyTexels)));
    ShaderRecompiler::SetGcnGuestShaders(previousProfile);
    Require(filled && legacyTexels == std::array{0xffffffffu, 0xffffffffu}, "the GCN single-channel DCC clear changed");
}

void guestFormatLookupTests() {
    Require(FindGuestTextureFormat(VK_FORMAT_R8_UNORM, 1) == 1u, "format 1 must look up from R8_UNORM");
    Require(FindGuestTextureFormat(VK_FORMAT_R8G8B8A8_UNORM, 4) == 56u, "format 56 must look up from R8G8B8A8_UNORM");
    Require(FindGuestTextureFormat(VK_FORMAT_R8G8B8A8_SNORM, 4) == 57u, "format 57 must look up from R8G8B8A8_SNORM");
    Require(FindGuestTextureFormat(VK_FORMAT_R16G16B16A16_SFLOAT, 8) == 71u, "format 71 must look up from R16G16B16A16_SFLOAT");
    Require(!FindGuestTextureFormat(VK_FORMAT_B8G8R8A8_UNORM, 4).has_value(), "B8G8R8A8_UNORM is not a native texture format");
    Require(!FindGuestTextureFormat(VK_FORMAT_B8G8R8A8_SNORM, 4).has_value(), "B8G8R8A8_SNORM is not a native texture format");
    Require(!FindGuestTextureFormat(VK_FORMAT_BC1_RGBA_UNORM_BLOCK, 8).has_value(), "block-compressed formats must not look up as texture formats");
    Require(!FindGuestTextureFormat(VK_FORMAT_R8_UNORM, 2).has_value(), "mismatched element bytes must reject texture format lookup");

    Require(FindGuestColorTargetFormat(VK_FORMAT_B8G8R8A8_UNORM, 4) == 56u, "B8G8R8A8_UNORM color target must map to guest format 56");
    Require(FindGuestColorTargetFormat(VK_FORMAT_B8G8R8A8_SNORM, 4) == 57u, "B8G8R8A8_SNORM color target must map to guest format 57");
    Require(FindGuestColorTargetFormat(VK_FORMAT_B8G8R8A8_SRGB, 4) == 130u, "B8G8R8A8_SRGB color target must map to guest format 130");
    Require(FindGuestColorTargetFormat(VK_FORMAT_A2R10G10B10_UNORM_PACK32, 4) == 50u, "A2R10G10B10_UNORM color target must map to guest format 50");
    Require(FindGuestColorTargetFormat(VK_FORMAT_A2B10G10R10_UNORM_PACK32, 4) == 50u, "A2B10G10R10_UNORM color target must map to guest format 50");
    Require(!FindGuestColorTargetFormat(VK_FORMAT_B8G8R8A8_SNORM, 8).has_value(), "mismatched element bytes must reject color target format lookup");
}

}

void RunSampledFormatMessageTests() {
#ifdef APS5_AGC_ALLOCATION_COUNT
    Context context{};
    static_cast<void>(SampledTextureFormat(context, 129));
    static_cast<void>(TextureRepackFor(43));
    BeginAllocationCount_nid_no_patch();
    for (int index = 0; index < 32; ++index) {
        static_cast<void>(SampledTextureFormat(context, 129));
        static_cast<void>(TextureRepackFor(43));
    }
    const auto allocations = EndAllocationCount_nid_no_patch();
    Require(allocations == 0, "a sampled texture format that resolves must build no failure message: 64 lookups allocated " + std::to_string(allocations) + " times");
#endif
}

void RunTextureFormatTests() {
    RunSampledFormatMessageTests();
    srgbDecodeTests();
    srgbTwinTests();
    scaledFormatTests();
    optionalFormatTests();
    packedChannelTests();
    repackedFormatTests();
    rotatedFormatTests();
    Require(ResolveTextureFormat(1) == VK_FORMAT_R8_UNORM, "format 1 must resolve to R8_UNORM");
    Require(ResolveTextureFormat(2) == VK_FORMAT_R8_SNORM, "format 2 must resolve to R8_SNORM");
    Require(BytesPerElement(1) == 1u, "format 1 must be one byte wide");
    Require(!IsBlockCompressed(1), "format 1 must not be block compressed");
    Require(BlockWidth(1) == 1u && BlockHeight(1) == 1u, "format 1 must have a one-texel block");

    Require(ResolveTextureFormat(50) == VK_FORMAT_A2B10G10R10_UNORM_PACK32, "format 50 must resolve to A2B10G10R10_UNORM");
    Require(ResolveTextureFormat(51) == VK_FORMAT_A2B10G10R10_SNORM_PACK32, "format 51 must resolve to A2B10G10R10_SNORM");
    Require(ResolveTextureFormat(54) == VK_FORMAT_A2B10G10R10_UINT_PACK32, "format 54 must resolve to A2B10G10R10_UINT");
    Require(ResolveTextureFormat(55) == VK_FORMAT_A2B10G10R10_SINT_PACK32, "format 55 must resolve to A2B10G10R10_SINT");
    for (const std::uint32_t format : {50u, 51u, 54u, 55u}) Require(BytesPerElement(format) == 4u && !IsBlockCompressed(format), "packed 10-bit format " + std::to_string(format) + " must be four bytes and not block compressed");
    Require(ShaderRecompiler::SampledTextureNumericClass(ShaderRecompiler::IrBufferFormat::Format10_10_10_2SNorm) == ShaderRecompiler::IrTextureNumericClass::Float, "format 51 must sample as float");
    Require(ShaderRecompiler::SampledTextureNumericClass(ShaderRecompiler::IrBufferFormat::Format10_10_10_2SInt) == ShaderRecompiler::IrTextureNumericClass::Sint, "format 55 must sample as signed integer");
    Require(ShaderRecompiler::SampledTextureNumericClass(ShaderRecompiler::IrBufferFormat::Format10_10_10_2UInt) == ShaderRecompiler::IrTextureNumericClass::Uint, "format 54 must sample as unsigned integer");

    Require(ResolveTextureFormat(56) == VK_FORMAT_R8G8B8A8_UNORM, "format 56 must resolve to R8G8B8A8_UNORM");
    Require(BytesPerElement(56) == 4u, "format 56 must be four bytes wide");

    const std::array<std::pair<std::uint32_t, VkFormat>, 14> scaled{{
        {3u, VK_FORMAT_R8_USCALED}, {4u, VK_FORMAT_R8_SSCALED},
        {9u, VK_FORMAT_R16_USCALED}, {10u, VK_FORMAT_R16_SSCALED},
        {16u, VK_FORMAT_R8G8_USCALED}, {17u, VK_FORMAT_R8G8_SSCALED},
        {25u, VK_FORMAT_R16G16_USCALED}, {26u, VK_FORMAT_R16G16_SSCALED},
        {52u, VK_FORMAT_A2B10G10R10_USCALED_PACK32}, {53u, VK_FORMAT_A2B10G10R10_SSCALED_PACK32},
        {58u, VK_FORMAT_R8G8B8A8_USCALED}, {59u, VK_FORMAT_R8G8B8A8_SSCALED},
        {67u, VK_FORMAT_R16G16B16A16_USCALED}, {68u, VK_FORMAT_R16G16B16A16_SSCALED},
    }};
    for (const auto [format, vkFormat] : scaled) {
        Require(ResolveTextureFormat(format) == vkFormat, "scaled format " + std::to_string(format) + " must resolve to its native Vulkan format");
        Require(FindGuestTextureFormat(vkFormat, BytesPerElement(format)) == format, "scaled format " + std::to_string(format) + " must look up from its Vulkan format");
        Require(ShaderRecompiler::SampledTextureNumericClass(static_cast<ShaderRecompiler::IrBufferFormat>(format)) == ShaderRecompiler::IrTextureNumericClass::Float, "scaled format " + std::to_string(format) + " must sample as float");
    }

    Require(ResolveTextureFormat(6) == VK_FORMAT_R8_SINT, "format 6 must resolve to R8_SINT");
    Require(BytesPerElement(6) == 1u, "format 6 must be one byte wide");

    Require(ResolveTextureFormat(22) == VK_FORMAT_R32_SFLOAT, "format 22 must resolve to R32_SFLOAT");
    Require(BytesPerElement(22) == 4u, "format 22 must be four bytes wide");

    Require(ResolveTextureFormat(141) == VK_FORMAT_D24_UNORM_S8_UINT, "format 141 must resolve to D24_UNORM_S8_UINT");
    Require(BytesPerElement(141) == 4u, "format 141 must be four bytes wide");
    Require(SampledTextureFormat(Context{}, 141) == VK_FORMAT_R32G32_SFLOAT, "format 141 must sample as its depth and stencil in two float channels");
    Require(TextureComponentChannel(141, VK_COMPONENT_SWIZZLE_R) == VK_COMPONENT_SWIZZLE_R && TextureComponentChannel(141, VK_COMPONENT_SWIZZLE_G) == VK_COMPONENT_SWIZZLE_G && TextureComponentChannel(141, VK_COMPONENT_SWIZZLE_B) == VK_COMPONENT_SWIZZLE_R && TextureComponentChannel(141, VK_COMPONENT_SWIZZLE_A) == VK_COMPONENT_SWIZZLE_G, "format 141 must repeat its two channels in z and w");
    Require(FindGuestTextureFormat(VK_FORMAT_D24_UNORM_S8_UINT, 4) == 141u, "format 141 must look up from D24_UNORM_S8_UINT");
    Require(ShaderRecompiler::SampledTextureNumericClass(ShaderRecompiler::IrBufferFormat::Format8_24UNorm) == ShaderRecompiler::IrTextureNumericClass::Float, "format 141 must sample as float");

    Require(ResolveTextureFormat(146) == VK_FORMAT_D32_SFLOAT_S8_UINT, "format 146 must resolve to D32_SFLOAT_S8_UINT");
    Require(BytesPerElement(146) == 8u, "format 146 must be eight bytes wide");
    Require(FindGuestTextureFormat(VK_FORMAT_D32_SFLOAT_S8_UINT, 8) == 146u, "format 146 must look up from D32_SFLOAT_S8_UINT");
    Require(ShaderRecompiler::SampledTextureNumericClass(ShaderRecompiler::IrBufferFormat::FormatX24_8_32Float) == ShaderRecompiler::IrTextureNumericClass::Float, "format 146 must sample as float");
    struct PackedDepthStencil { std::uint32_t format; std::uint32_t bytes; VkFormat sampled; VkComponentSwizzle second; TextureRepack repack; };
    for (const auto& packed : {
        PackedDepthStencil{142u, 4u, VK_FORMAT_R32G32_UINT, VK_COMPONENT_SWIZZLE_G, TextureRepack::DepthStencilToUint},
        PackedDepthStencil{143u, 4u, VK_FORMAT_R32G32_SFLOAT, VK_COMPONENT_SWIZZLE_G, TextureRepack::StencilDepthToFloat},
        PackedDepthStencil{144u, 4u, VK_FORMAT_R32G32_UINT, VK_COMPONENT_SWIZZLE_G, TextureRepack::StencilDepthToUint},
        PackedDepthStencil{145u, 8u, VK_FORMAT_R32_UINT, VK_COMPONENT_SWIZZLE_R, TextureRepack::Stencil32Stride},
        PackedDepthStencil{146u, 8u, VK_FORMAT_R32_SFLOAT, VK_COMPONENT_SWIZZLE_R, TextureRepack::Depth32Stride},
    }) {
        const auto name = "format " + std::to_string(packed.format);
        const bool integers = packed.sampled == VK_FORMAT_R32G32_UINT || packed.sampled == VK_FORMAT_R32_UINT;
        Require(BytesPerElement(packed.format) == packed.bytes && IsUnpackedDepthStencilFormat(packed.format) && DepthStencilUnpackFor(packed.format) == packed.repack, name + " must be unpacked from its guest texels");
        Require(SampledTextureFormat(Context{}, packed.format) == packed.sampled, name + " must sample through its unpacked host format");
        Require(ShaderRecompiler::SampledTextureNumericClass(static_cast<ShaderRecompiler::IrBufferFormat>(packed.format)) == (integers ? ShaderRecompiler::IrTextureNumericClass::Uint : ShaderRecompiler::IrTextureNumericClass::Float), name + " samples as the wrong numeric class");
        Require(TextureComponentChannel(packed.format, VK_COMPONENT_SWIZZLE_R) == VK_COMPONENT_SWIZZLE_R && TextureComponentChannel(packed.format, VK_COMPONENT_SWIZZLE_G) == packed.second && TextureComponentChannel(packed.format, VK_COMPONENT_SWIZZLE_B) == VK_COMPONENT_SWIZZLE_R && TextureComponentChannel(packed.format, VK_COMPONENT_SWIZZLE_A) == packed.second, name + " must repeat its channels");
    }

    Require(ResolveTextureFormat(77) == VK_FORMAT_R32G32B32A32_SFLOAT, "format 77 must resolve to R32G32B32A32_SFLOAT");
    Require(BytesPerElement(77) == 16u, "format 77 must be sixteen bytes wide");

    Require(ResolveTextureFormat(169) == VK_FORMAT_BC1_RGBA_UNORM_BLOCK, "format 169 must resolve to BC1_RGBA_UNORM_BLOCK");
    Require(IsBlockCompressed(169), "format 169 must be block compressed");
    Require(BytesPerElement(169) == 8u, "BC1 blocks must be eight bytes");
    Require(BlockWidth(169) == 4u && BlockHeight(169) == 4u, "BC1 blocks must be four by four texels");

    Require(ResolveTextureFormat(181) == VK_FORMAT_BC7_UNORM_BLOCK, "format 181 must resolve to BC7_UNORM_BLOCK");
    Require(BytesPerElement(181) == 16u, "BC7 blocks must be sixteen bytes");

    Require(ResolveTextureFormat(34) == ResolveTextureFormat(20), "format 34 must remap to format 20");
    Require(BytesPerElement(34) == BytesPerElement(20), "remapped format 34 must share the width of format 20");
    Require(ResolveTextureFormat(30) == ResolveTextureFormat(20), "format 30 must remap to format 20");
    Require(BytesPerElement(30) == 4u, "remapped format 30 must be four bytes wide");
    Require(ResolveTextureFormat(131) == VK_FORMAT_R32_UINT && BytesPerElement(131) == 4u && !IsBlockCompressed(131), "format 131 must be held in a four-byte R32_UINT image");
    Require(IsConvertedTextureFormat(131) && !IsRepackedTextureFormat(131), "format 131 must be converted in the shader and have no repacked copy");
    Require(ShaderRecompiler::SampledTextureNumericClass(ShaderRecompiler::IrBufferFormat::Format6E4Float) == ShaderRecompiler::IrTextureNumericClass::Uint, "format 131 must be read as unsigned integer words");
    Require(ShaderRecompiler::RemapTextureFormat(ShaderRecompiler::IrBufferFormat::Format6E4Float) == ShaderRecompiler::IrBufferFormat::Format32UInt && ShaderRecompiler::RemapStorageTextureFormat(ShaderRecompiler::IrBufferFormat::Format6E4Float) == ShaderRecompiler::IrBufferFormat::Format32UInt, "format 131 must remap to a 32-bit unsigned integer format");
    for (const auto format : {32u, 33u, 39u, 40u, 46u, 47u}) {
        Require(ResolveTextureFormat(format) == VK_FORMAT_R32_UINT && BytesPerElement(format) == 4u && !IsBlockCompressed(format), "packed scaled format " + std::to_string(format) + " must be held in a four-byte R32_UINT image");
        Require(IsConvertedTextureFormat(format) && !IsRepackedTextureFormat(format), "packed scaled format " + std::to_string(format) + " must be converted in the shader and have no repacked copy");
        Require(ShaderRecompiler::SampledTextureNumericClass(static_cast<ShaderRecompiler::IrBufferFormat>(format)) == ShaderRecompiler::IrTextureNumericClass::Float, "packed scaled format " + std::to_string(format) + " must be read as floating-point words");
        Require(ShaderRecompiler::RemapTextureFormat(static_cast<ShaderRecompiler::IrBufferFormat>(format)) == ShaderRecompiler::IrBufferFormat::Format32UInt, "packed scaled format " + std::to_string(format) + " must remap to a 32-bit unsigned integer format");
    }
    for (std::uint32_t format = 0; format < 512u; ++format) {
        const auto remapped = static_cast<std::uint32_t>(ShaderRecompiler::RemapTextureFormat(static_cast<ShaderRecompiler::IrBufferFormat>(format)));
        if (remapped == format) continue;
        Require(ResolveTextureFormat(format) == ResolveTextureFormat(remapped), "guest format " + std::to_string(format) + " must resolve like the format the recompiler remaps it to");
    }

    reject([] { ResolveTextureFormat(0); }, "unsupported guest texture format");
    reject([] { ResolveTextureFormat(183); }, "unsupported guest texture format");
    reject([] { ResolveTextureFormat(9999); }, "unsupported guest texture format");
    reject([] { BytesPerElement(78); }, "unsupported guest texture format");
    reject([] { IsBlockCompressed(200); }, "unsupported guest texture format");
    for (const std::uint32_t format : {128u, 129u, 130u, 170u, 172u, 174u, 182u}) Require(IsSrgbTextureFormat(format), "guest format " + std::to_string(format) + " must be an sRGB texture format");
    for (const std::uint32_t format : {1u, 14u, 56u, 71u, 169u, 171u, 173u, 181u}) Require(!IsSrgbTextureFormat(format), "guest format " + std::to_string(format) + " must not be an sRGB texture format");
    for (const std::uint32_t format : {7u, 11u, 13u, 20u, 22u, 28u, 36u, 50u, 51u, 55u, 62u, 70u, 74u, 75u, 77u, 132u, 133u, 135u, 141u, 142u, 143u, 144u, 145u, 146u, 175u, 179u}) Require(IgnoresForcedDegamma(format), "guest format " + std::to_string(format) + " must sample the same through FORCE_DEGAMMA");
    for (const std::uint32_t format : {1u, 2u, 5u, 6u, 14u, 15u, 18u, 19u, 56u, 57u, 60u, 61u, 128u, 130u, 169u, 171u, 173u, 181u}) Require(!IgnoresForcedDegamma(format), "guest format " + std::to_string(format) + " must not sample the same through FORCE_DEGAMMA");
    convertedDccClearTests();
    singleDccKeysTests();
    htileDepthSampleKeysTests();
    htileR16DepthSampleKeysTests();
    htileFillDropTests();
    evictedCopyCapTests();
    replacedCopyTests();
    htileDescriptorProofTests();
    packedFloatDccClearTests();
    color1555DccClearTests();
    dccClearChannelTests();
    packed16DccClearTests();
    fillContractTests();
    singleComponentDccClearTests();
    gcnBufferFormatTests();
    guestFormatLookupTests();
}
