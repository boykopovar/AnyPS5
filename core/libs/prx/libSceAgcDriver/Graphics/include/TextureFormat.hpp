#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_TEXTUREFORMAT_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_TEXTUREFORMAT_HPP

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>
#include <cstdint>
#include <optional>

namespace AgcDriver::Graphics {

struct Context;

enum class TextureRepack : std::uint32_t { Float10_11_11, DepthToFloat, Rotate1_5_5_5, Depth32Stride, DepthStencilToFloat, DepthStencilToUint, StencilDepthToFloat, StencilDepthToUint, Stencil32Stride, StencilAddClamp, StencilSubtractClamp, StencilAddWrap, StencilSubtractWrap };

VkFormat ProbeTextureFormat(std::uint32_t guestFormat);
VkFormat ResolveTextureFormat(std::uint32_t guestFormat);
VkFormat DccClearTextureFormat(std::uint32_t guestFormat);
VkFormat PackedStorageViewFormat(VkFormat format);
VkComponentSwizzle TextureComponentChannel(std::uint32_t guestFormat, VkComponentSwizzle component);
std::uint32_t SrgbDecodeFormats(PFN_vkGetPhysicalDeviceFormatProperties formatProperties, VkPhysicalDevice physical);
std::uint32_t ScaledSampledFormats(PFN_vkGetPhysicalDeviceFormatProperties formatProperties, VkPhysicalDevice physical);
std::uint32_t OptionalSampledFormats(PFN_vkGetPhysicalDeviceFormatProperties formatProperties, VkPhysicalDevice physical);
VkFormat SampledTextureFormat(const Context& context, std::uint32_t guestFormat);
VkFormat ComparedTextureFormat(const Context& context, std::uint32_t guestFormat);
std::uint32_t SrgbCopyFormats(PFN_vkGetPhysicalDeviceFormatProperties formatProperties, VkPhysicalDevice physical, std::uint32_t decodeFormats);
bool SrgbExpandsToRgba8(const Context& context, std::uint32_t guestFormat);
bool IsSrgbTextureFormat(std::uint32_t guestFormat);
bool IsSrgbViewFormat(VkFormat format);
bool IgnoresForcedDegamma(std::uint32_t guestFormat);
std::optional<std::uint32_t> FindGuestTextureFormat(VkFormat format, std::uint32_t elementBytes);
std::optional<std::uint32_t> FindGuestColorTargetFormat(VkFormat format, std::uint32_t elementBytes);
VkFormat Uint16ExportAlias(VkFormat format);
std::uint32_t BytesPerElement(std::uint32_t guestFormat);
bool IsConvertedTextureFormat(std::uint32_t guestFormat);
bool IsRepackedTextureFormat(std::uint32_t guestFormat);
bool IsUnpackedDepthStencilFormat(std::uint32_t guestFormat);
TextureRepack DepthStencilUnpackFor(std::uint32_t guestFormat);
std::uint32_t RepackSourceBytes(TextureRepack repack);
std::uint32_t RepackDestinationBytes(TextureRepack repack);
TextureRepack TextureRepackFor(std::uint32_t guestFormat);
std::uint32_t RepackTextureWord(std::uint32_t word);
std::uint32_t RotateTextureWord(std::uint32_t word);
bool IsBlockCompressed(std::uint32_t guestFormat);
std::uint32_t BlockWidth(std::uint32_t guestFormat);
std::uint32_t BlockHeight(std::uint32_t guestFormat);

}

#endif
