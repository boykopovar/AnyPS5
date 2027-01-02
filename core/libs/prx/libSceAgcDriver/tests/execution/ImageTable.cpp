#include "Optimization/RequestMemoryView.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Dispatch/DispatchCache.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineLibrary.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "DepthFastClearHarness.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureService.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "tests/TemporaryFile.hpp"
#include "prx/libSceAgcDriver/tests/MeshGeometryFixture.hpp"
#include "Recompiler.hpp"
#include "BdaAbi.hpp"
#include "ImageTableAbi.hpp"
#include "Optimization/ResourceMaterializer.hpp"
#include "VulkanTestDevice.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <io.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 4;
constexpr std::uint32_t Stride = 48;
constexpr std::uint32_t Records = 12;
constexpr std::uint32_t Lanes = 64;
constexpr std::uint32_t MaxGroups = 8;
constexpr std::uint32_t Format16Unorm = 7;
constexpr std::uint32_t Format16Snorm = 8;
constexpr std::uint32_t Format16Uint = 11;
constexpr std::uint32_t Format16Sint = 12;
constexpr std::uint32_t Format16Sfloat = 13;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Format32SInt = 21;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t Format32_32UInt = 62;
constexpr std::uint32_t Format11_11_10UInt = 34;
constexpr std::uint32_t Format11_11_10Float = 36;
constexpr std::uint32_t Format8_8Srgb = 129;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Type3D = 10;
constexpr std::uint32_t DepthSwizzleMode = 0x18;

struct TableFormatFilter {
    VkPhysicalDevice real = VK_NULL_HANDLE;
    PFN_vkGetPhysicalDeviceFormatProperties format = nullptr;
    PFN_vkGetPhysicalDeviceImageFormatProperties image = nullptr;
    PFN_vkGetPhysicalDeviceImageFormatProperties2 image2 = nullptr;
    bool refuseSnorm = false;
};

TableFormatFilter tableFormatFilter;

VKAPI_ATTR void VKAPI_CALL TableFilteredFormat(VkPhysicalDevice, VkFormat format, VkFormatProperties* properties) {
    tableFormatFilter.format(tableFormatFilter.real, format, properties);
}

bool TableRefusesImageFormat(VkFormat format) {
    return tableFormatFilter.refuseSnorm && format == VK_FORMAT_R16_SNORM;
}

VKAPI_ATTR VkResult VKAPI_CALL TableForwardImageFormat(VkPhysicalDevice, VkFormat format, VkImageType type, VkImageTiling tiling, VkImageUsageFlags usage, VkImageCreateFlags flags, VkImageFormatProperties* properties) {
    if (TableRefusesImageFormat(format)) return VK_ERROR_FORMAT_NOT_SUPPORTED;
    return tableFormatFilter.image(tableFormatFilter.real, format, type, tiling, usage, flags, properties);
}

VKAPI_ATTR VkResult VKAPI_CALL TableForwardImageFormat2(VkPhysicalDevice, const VkPhysicalDeviceImageFormatInfo2* requested, VkImageFormatProperties2* properties) {
    if (TableRefusesImageFormat(requested->format)) return VK_ERROR_FORMAT_NOT_SUPPORTED;
    if (tableFormatFilter.refuseSnorm && requested->format == VK_FORMAT_R16_UINT && requested->pNext != nullptr) return VK_ERROR_FORMAT_NOT_SUPPORTED;
    return tableFormatFilter.image2(tableFormatFilter.real, requested, properties);
}

alignas(256) std::array<float, Width * Height> FloatTexels{};
alignas(256) std::array<float, Width * Height> OtherFloatTexels{};
constexpr std::uint32_t PlacedTexelStride = 512;
constexpr std::array<std::uint32_t, 2> PlacedTexelOffsets{0x100u, 0x300u};
alignas(1024) std::array<float, 2u * PlacedTexelStride> PlacedTexels{};
alignas(256) std::array<std::uint32_t, Width * Height> UintTexels{};
alignas(256) std::array<std::uint64_t, Width * Height> Uint64Texels{};
alignas(256) std::array<std::int32_t, Width * Height> SintTexels{};
constexpr std::uint32_t StoreHalfPitch = 256u / sizeof(std::uint16_t);
alignas(256) std::array<std::uint16_t, StoreHalfPitch * Height> StoreHalfTexels{};
alignas(4096) std::array<std::uint32_t, 49152> DepthStorage{};
alignas(256) std::array<std::uint8_t, 6 * 0x400> DepthTablePlanes{};
alignas(256) std::array<std::byte, Width * Height * 4> DepthTablePixels{};
alignas(256) std::array<std::uint32_t, Records * Stride / 4> Table{};
alignas(256) std::array<std::uint32_t, 64 * Stride / 4> WideTable{};
alignas(256) std::array<std::uint32_t, 64> Keys{};
alignas(256) std::array<std::uint32_t, MaxGroups * 128 * 4> Output{};
alignas(256) std::array<std::uint32_t, 32> Srt{};
constexpr std::uint32_t PaletteOffset = 0x40;
constexpr std::uint32_t PaletteBytes = PaletteOffset + 256u * 32u;
std::vector<std::uint32_t> Root(0x100000u);

alignas(256) constexpr std::array<std::uint32_t, 28> TableCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu,
    0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c8f08u, 0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u,
    0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 35> GuardedTableCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u,
    0xf4040a00u, 0xfa000070u, 0xbf8cc07fu, 0xf4000a94u, 0xfa000000u, 0xbf8cc07fu,
    0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u,
    0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu,
    0x3e000000u, 0xf09c8f08u, 0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u,
    0x34101084u, 0x7e08022au, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 30> TableDirectSamplerCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u, 0xf4280902u, 0x24000010u, 0x360200bfu, 0x7e020d01u,
    0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c8f08u, 0x01090401u, 0x7e120202u,
    0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 33> TableSeparateSamplerCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080a00u, 0xfa000040u,
    0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u, 0xf4280902u, 0x24000010u, 0x8f138411u, 0xf4280814u,
    0x26000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u,
    0xf09c8f08u, 0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 30> TableSamplerCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080900u, 0xfa000040u,
    0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u, 0xf4280802u, 0x24000000u, 0x360200bfu, 0x7e020d01u,
    0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c8f08u, 0x01090401u, 0x7e120202u,
    0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 30> TableCutCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu,
    0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0x7da400ffu, 0x00001000u, 0xf09c8f08u, 0x01090401u, 0x7e120202u,
    0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 32> TableWave32Code{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x7e200500u, 0x90108510u,
    0x8f118202u, 0x81101110u, 0x8f108210u, 0xf4200444u, 0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u,
    0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c8f08u,
    0x01090401u, 0x7e120202u, 0x34101287u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 29> SelectedTableCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4000400u, 0xfa000060u,
    0xf4200444u, 0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u,
    0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c8f08u, 0x01090401u, 0x7e120202u, 0x34101286u,
    0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 31> SelectedTableCutCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4000400u, 0xfa000060u,
    0xf4200444u, 0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u,
    0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0x7da400ffu, 0x00001000u, 0xf09c8f08u, 0x01090401u,
    0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 22> DirectCode{
    0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u, 0xf4080900u, 0xfa000040u, 0x360200bfu, 0x7e020d01u,
    0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c8f08u, 0x01090401u, 0x7e120202u,
    0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 23> ReadTableCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e040280u, 0xf0008f08u, 0x00090401u,
    0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 25> ReadTableCutCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e040280u, 0x7da400ffu, 0x00001000u,
    0xf0008f08u, 0x00090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 25> ReadTablePartialCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e040280u, 0x7da800ffu, 0x00000025u,
    0xf0008f08u, 0x00090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 26> ReadTableBarrierCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e040280u, 0xf0008f08u, 0x00090401u,
    0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf060100u, 0xbf850001u,
    0xbf8a0000u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 23> ReadTableD16Code{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e040280u, 0xf000a388u, 0x80090401u,
    0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0701000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 27> ReadTableWave32Code{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x7e200500u, 0x90108510u,
    0x8f118202u, 0x81101110u, 0x8f108210u, 0xf4200444u, 0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u,
    0x360200bfu, 0x7e040280u, 0xf0008f08u, 0x00090401u, 0x7e120202u, 0x34101287u, 0x4a101100u, 0x34101084u,
    0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 22> ReadTableCounterLoopCode{
    0xf4080100u, 0xfa000000u, 0xf4080700u, 0xfa000020u, 0x360200bfu, 0x7e040280u, 0xbea80380u, 0x9312b028u,
    0xf42c0802u, 0x24000000u, 0xf0008f08u, 0x00090401u, 0x7e120228u, 0x34101286u, 0x4a101100u, 0x34101084u,
    0xe0781000u, 0x80070408u, 0x80288128u, 0xbf0a8328u, 0xbf85fff2u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 28> ReadTableSetBitLoopCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4200a44u, 0xfa000000u,
    0x360200bfu, 0x7e040280u, 0xbea80380u, 0xbeaa1329u, 0x9312b02au, 0xf42c0802u, 0x24000000u, 0xf0008f08u,
    0x00090401u, 0x7e120228u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0x80288128u,
    0xbea91b2au, 0xbf078029u, 0xbf85fff0u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 28> StorageSetBitLoopCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4200a44u, 0xfa000000u,
    0x360200bfu, 0x7e040280u, 0xbea80380u, 0xbeaa1329u, 0x9312b02au, 0xf42c0802u, 0x24000000u, 0xf0208f08u,
    0x00090401u, 0x7e120228u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0x80288128u,
    0xbea91b2au, 0xbf078029u, 0xbf85fff0u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 23> ReadTable256Code{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e040280u, 0xf0000f08u, 0x00080401u,
    0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 17> ReadDirectCode{
    0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u, 0xf4080900u, 0xfa000040u, 0x360200bfu, 0x7e040280u,
    0xf0008f08u, 0x00090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 17> ReadDirectD16Code{
    0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u, 0xf4080900u, 0xfa000040u, 0x360200bfu, 0x7e040280u,
    0xf000a388u, 0x80090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0701000u, 0x80070408u,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 17> ReadDirect256Code{
    0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u, 0xf40c0900u, 0xfa000040u, 0x360200bfu, 0x7e040280u,
    0xf0000f08u, 0x00090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 15> StoreTableCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u,
    0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e040280u, 0xf0208f08u, 0x00090401u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 17> StoreHalfTableCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u,
    0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e040202u, 0x7e0802ffu, 0x00003e00u, 0xf0202108u, 0x80080401u,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 16> StoreLaneTableCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u,
    0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e040280u, 0x7e080301u, 0xf0208f08u, 0x00090401u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 16> AtomicAddLaneTableCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u,
    0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e040280u, 0x7e080301u, 0xf0448108u, 0x00090401u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 18> AtomicAdd64LaneTableCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u,
    0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e040280u, 0x7e080301u, 0x7e0a02ffu, 0x00000000u, 0xf0448308u,
    0x00090401u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 16> AtomicSwapLaneTableCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u,
    0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e040280u, 0x7e080301u, 0xf03c8108u, 0x00090401u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 18> AtomicCmpSwapLaneTableCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u,
    0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e040280u, 0x7e080301u, 0x7e0a0304u, 0x3a080881u, 0xf0408308u,
    0x00090401u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 17> StoreTableCutCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u,
    0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e040280u, 0x7da400ffu, 0x00001000u, 0xf0208f08u, 0x00090401u,
    0xbf810000u,
};

constexpr std::uint32_t SelectedStoreValue = 0xc0de5eedu;

alignas(256) constexpr std::array<std::uint32_t, 18> SelectedStoreCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4000400u, 0xfa000060u, 0xf4200444u, 0x20000000u,
    0x9312b011u, 0xf42c0802u, 0x24000000u, 0x360200bfu, 0x7e040280u, 0x7e0802ffu, SelectedStoreValue, 0xf0208f08u,
    0x00090401u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 30> PointerCode{
    0xf4080200u, 0xfa000000u, 0xf4080700u, 0xfa000010u, 0xf4080800u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x8711ff11u, 0x000000ffu, 0x8f128511u, 0xf40c0900u, 0x24000040u, 0x360200bfu, 0x7e020d01u,
    0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c0f08u, 0x01090401u, 0x7e120202u,
    0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 32> LoadedPointerCode{
    0xf4080200u, 0xfa000000u, 0xf4080700u, 0xfa000010u, 0xf4080800u, 0xfa000020u, 0xf4040500u, 0xfa000030u,
    0x8f108202u, 0xf4200444u, 0x20000000u, 0x8711ff11u, 0x000000ffu, 0x8f128511u, 0xf40c090au, 0x241fff00u,
    0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c0f08u,
    0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 38> PointerStorageWriteCode{
    0xf4080200u, 0xfa000000u, 0xf4080700u, 0xfa000010u, 0xf4080800u, 0xfa000020u, 0xf4040500u, 0xfa000030u,
    0x8f108202u, 0xf4200444u, 0x20000000u, 0x8711ff11u, 0x000000ffu, 0x8f128511u, 0xf40c090au, 0x241fff00u,
    0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c0f08u,
    0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u,
    0xf40c0b00u, 0xfa000040u, 0x7e3c0300u, 0x7e3e0280u, 0xf0201f08u, 0x000b041eu, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 52> PointerStorageIsolationCode{
    0xf4080200u, 0xfa000000u, 0xf4080700u, 0xfa000010u, 0xf4080800u, 0xfa000020u, 0xf4040500u, 0xfa000030u,
    0x8f108202u, 0xf4200444u, 0x20000000u, 0x8711ff11u, 0x000000ffu, 0x8f128511u, 0xf40c090au, 0x241fff00u,
    0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u,
    0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xf4000600u, 0xfa000060u, 0x7da80018u,
    0xf09c0f08u, 0x01090401u, 0xe0781000u, 0x80070408u, 0xbefe04c1u,
    0xf4040500u, 0xfa000038u, 0xf40c090au, 0x241fff00u, 0x7da60018u,
    0xf09c0f08u, 0x01090401u, 0xe0781000u, 0x80070408u, 0xbefe04c1u,
    0xf40c0b00u, 0xfa000040u, 0x7e3c0300u, 0x7e3e0280u, 0xf0201f08u, 0x000b041eu, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 28> UnboundedPointerCode{
    0xf4080200u, 0xfa000000u, 0xf4080700u, 0xfa000010u, 0xf4080800u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x8f128511u, 0xf40c0900u, 0x24000040u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu,
    0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c0f08u, 0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u,
    0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 25> ReadPointerCode{
    0xf4080200u, 0xfa000000u, 0xf4080700u, 0xfa000010u, 0xf4080800u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x8711ff11u, 0x000000ffu, 0x8f128511u, 0xf40c0900u, 0x24000040u, 0x360200bfu, 0x7e040280u,
    0xf0000f08u, 0x00090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 37> RuntimePointerCode{
    0xf4080200u, 0xfa000000u, 0xf4080700u, 0xfa000010u, 0xf4080800u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x8711ff11u, 0x000000ffu, 0x8f128511u, 0x361c0081u, 0x341c1c83u, 0xe03410f0u, 0x80020c0eu,
    0xbf8c0070u, 0x7e28050cu, 0x7e2a050du, 0xf40c090au, 0x24000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u,
    0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c0f08u, 0x01090401u, 0x7e120202u, 0x34101286u,
    0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

constexpr std::uint32_t RuntimeCaptureStorageTableOffset = PaletteOffset + 128u * 32u;
alignas(256) constexpr auto RuntimePointerWithStorageTableCode = [] {
    std::array<std::uint32_t, RuntimePointerCode.size() + StoreLaneTableCode.size() - 1u> code{};
    const auto storage = std::copy_n(RuntimePointerCode.begin(), RuntimePointerCode.size() - 1u, code.begin());
    std::copy(StoreLaneTableCode.begin(), StoreLaneTableCode.end(), storage);
    storage[1] = 0xfa000000u | RuntimeCaptureStorageTableOffset;
    storage[3] = 0xfa000000u;
    return code;
}();

alignas(256) constexpr std::array<std::uint32_t, 35> MaskedSetBitLoopCode{
    0xf4080200u, 0xfa000000u, 0xf4080700u, 0xfa000010u, 0xf4080800u, 0xfa000020u, 0xf4200b04u, 0xfa000000u,
    0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xbeae0380u,
    0xbead132cu, 0x8f12852du, 0x8712ff12u, 0x00001fe0u, 0xf40c0900u, 0x24000040u, 0xf09c0f08u, 0x01090401u, 0x7e12022eu, 0x34101286u,
    0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0x802e812eu, 0xbeac1b2du, 0xbf07802cu, 0xbf85ffeeu,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 30> SplitRecordCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0x8f108202u, 0xf4200444u,
    0x20000000u, 0x9312b011u, 0xf42c0802u, 0x24000000u, 0xf4280a02u, 0x24000020u, 0x360200bfu, 0x7e020d01u,
    0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c0f08u, 0x01090401u, 0x7e120202u,
    0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 32> IndirectRecordCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u, 0xf4240b02u, 0x24000008u, 0xf40c0916u, 0xfa000020u,
    0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c0f08u,
    0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 33> IndirectRecordUnalignedCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u, 0x81128312u, 0xf4240b02u, 0x24000009u, 0xf40c0916u,
    0xfa000020u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u,
    0xf09c0f08u, 0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 33> IndirectRecordUnalignedKeyCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108202u, 0x81108310u, 0xf4200444u, 0x20000001u, 0x9312b011u, 0xf4240b02u, 0x24000008u, 0xf40c0916u,
    0xfa000020u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u,
    0xf09c0f08u, 0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u,
    0xbf810000u,
};

alignas(256) constexpr auto IndirectRecordNegativeKeyCode = [] {
    auto code = IndirectRecordUnalignedKeyCode;
    code[9] = 0x8110c410u;
    code[11] = 0x20000000u;
    return code;
}();

alignas(256) constexpr std::array<std::uint32_t, 32> IndirectRecordBackCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u, 0xf4240b02u, 0x24000008u, 0xf40c0916u, 0xfa1fffe0u,
    0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c0f08u,
    0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 34> PointerChainRecordCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u, 0xf4240b02u, 0x24000008u, 0xf4040b96u, 0xfa000010u,
    0xf40c0917u, 0xfa000020u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu,
    0x3e000000u, 0xf09c0f08u, 0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u,
    0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 36> PointerChainRecordCutCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u, 0xf4240b02u, 0x24000008u, 0xf4040b96u, 0xfa000010u,
    0xf40c0917u, 0xfa000020u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu,
    0x3e000000u, 0x7da400ffu, 0x00001000u, 0xf09c0f08u, 0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u,
    0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) std::array<std::uint32_t, Records * 16> Indirect{};
alignas(256) std::array<std::uint32_t, Records * 8> Links{};

alignas(256) constexpr std::array<std::uint32_t, 37> NestedRecordCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108302u, 0xf4200444u, 0x20000000u, 0xf4200504u, 0x20000004u, 0x8f128411u, 0x8f148514u,
    0xf4240b02u, 0x24000008u, 0xf4080616u, 0xfa0000a0u, 0xf42c090cu, 0x28000000u,
    0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c0f08u,
    0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 38> NestedSamplerCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf40c0900u, 0xfa000030u,
    0x8f108302u, 0xf4200444u, 0x20000000u, 0xf4200504u, 0x20000004u, 0x8f128411u, 0x8f148414u,
    0xf4240b02u, 0x24000008u, 0xf4080616u, 0xfa0000a0u, 0xf428080cu, 0x28000000u,
    0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xf09c0f08u,
    0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 33> PointerSamplerCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf40c0900u, 0xfa000030u,
    0x8f108302u, 0xf4200444u, 0x20000000u, 0x8f128411u, 0xf4240b02u, 0x24000008u, 0xf4080816u, 0xfa000020u,
    0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xf09c0f08u,
    0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 33> PointerImageCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108302u, 0xf4200444u, 0x20000000u, 0x8f128411u, 0xf4240b02u, 0x24000008u, 0xf40c0916u, 0xfa000040u,
    0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xf09c0f08u,
    0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 63> PointerBallotCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108402u, 0xf4280404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u,
    0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0x7e140210u, 0x02061411u, 0xbeae047eu,
    0x7e280503u, 0xd4c20030u, 0x00020614u, 0xbeb22430u, 0x8f158414u, 0xf4240b02u, 0x2a000008u, 0xd4c50034u,
    0x00020680u, 0xbf8cc07fu, 0xbf068112u, 0xbf840003u, 0xbeac03ffu, 0x000000eau, 0xbf820009u, 0xbf068212u,
    0xbf840002u, 0xbeac0334u, 0xbf820004u, 0xbf068312u, 0xbf840001u, 0xbeac0390u, 0xbf800000u, 0xbf800000u,
    0xf40c0916u, 0xfa000040u, 0xbf8cc07fu, 0xf09c0f08u, 0x01090401u, 0x8afe3032u, 0xbf89ffe1u, 0xbefe042eu,
    0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 66> PointerCopiesCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108402u, 0xf4280404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u,
    0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0x7e140210u, 0x02061411u, 0xbeae047eu,
    0x7e280503u, 0xd4c20030u, 0x00020614u, 0xbeb22430u, 0x8f158414u, 0xf4240b02u, 0x2a000008u, 0xbf8cc07fu,
    0xbf068112u, 0xbf840003u, 0xbeac03ffu, 0x000000eau, 0xbf82000eu, 0xbf068212u, 0xbf840007u, 0x3a160613u,
    0x7e2c050bu, 0x8f178416u, 0xf4200b02u, 0x2e000008u, 0xbf8cc07fu, 0xbf820004u, 0xbf068312u, 0xbf840001u,
    0xbeac0390u, 0xbf800000u, 0xbf800000u, 0xf40c0916u, 0xfa000040u, 0xbf8cc07fu, 0xf09c0f08u, 0x01090401u,
    0x8afe3032u, 0xbf89ffdeu, 0xbefe042eu, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u,
    0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 74> PointerLaneAndCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0xf4040300u, 0xfa000040u, 0x8f108502u, 0xf42c0404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u,
    0x100202ffu, 0x3c800000u, 0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0x7e140210u,
    0x02061411u, 0xbeae047eu, 0x7e300503u, 0xd4c20030u, 0x00020618u, 0xbeb22430u, 0x8f198418u, 0xf4240b02u,
    0x32000008u, 0xd4c10034u, 0x00002900u, 0xd4c40036u, 0x00020014u, 0xbf8cc07fu, 0xbf068112u, 0xbf840003u,
    0xbeac03ffu, 0x000000eau, 0xbf820010u, 0xbf068212u, 0xbf840006u, 0xbebc0334u, 0xbf068115u, 0xbf840001u,
    0xbebc0336u, 0x872c343cu, 0xbf820007u, 0xbf068312u, 0xbf840004u, 0xbf068215u, 0xbf840001u, 0xbeac03a0u,
    0x872c342cu, 0xbf800000u, 0xbf800000u, 0xf40c0916u, 0xfa000040u, 0xbf8cc07fu, 0xf09c0f08u, 0x01090401u,
    0x8afe3032u, 0xbf89ffd8u, 0xbefe042eu, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u,
    0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 71> PointerHighCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0xf4040300u, 0xfa000040u, 0x8f108502u, 0xf42c0404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u,
    0x100202ffu, 0x3c800000u, 0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0x7e140210u,
    0x02061411u, 0xbeae047eu, 0x7e300503u, 0xd4c20030u, 0x00020618u, 0xbeb22430u, 0x8f198418u, 0xf4240b02u,
    0x32000008u, 0xd4c10034u, 0x00002900u, 0xd4c40036u, 0x00020014u, 0xbf8cc07fu, 0xbf068112u, 0xbf840002u,
    0xbeac03ffu, 0x000000eau, 0xbf068113u, 0xbf840003u, 0xbead03ffu, 0x00001234u, 0xbf820009u, 0xbf068213u,
    0xbf840006u, 0x3a160615u, 0x7e34050bu, 0x8f1b841au, 0xf4200b42u, 0x3600000cu, 0xbf8cc07fu, 0xbf800000u,
    0xf40c0916u, 0xfa000040u, 0xbf8cc07fu, 0xf09c0f08u, 0x01090401u, 0x8afe3032u, 0xbf89ffdbu, 0xbefe042eu,
    0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 80> PointerHighSecondCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0xf4040300u, 0xfa000040u, 0x8f108502u, 0xf42c0404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u,
    0x100202ffu, 0x3c800000u, 0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0x7e140210u,
    0x02061411u, 0xbeae047eu, 0x7e300503u, 0xd4c20030u, 0x00020618u, 0xbeb22430u, 0x8f198418u, 0xf4240b02u,
    0x32000008u, 0xd4c10034u, 0x00002900u, 0xd4c40036u, 0x00020014u, 0xbf8cc07fu, 0xbf068112u, 0xbf840002u,
    0xbeac03ffu, 0x000000eau, 0xbf068113u, 0xbf840003u, 0xbead03ffu, 0x00001234u, 0xbf820012u, 0xbf068313u,
    0xbf840007u, 0xf4080e06u, 0xfa000000u, 0xbf8cc07fu, 0xf4200b5cu, 0xfa000000u, 0xbf8cc07fu, 0xbf820009u,
    0xbf068213u, 0xbf840006u, 0x3a160615u, 0x7e34050bu, 0x8f1b841au, 0xf4200b42u, 0x3600000cu, 0xbf8cc07fu,
    0xbf800000u, 0xf40c0916u, 0xfa000040u, 0xbf8cc07fu, 0xf09c0f08u, 0x01090401u, 0x8afe3032u, 0xbf89ffd2u,
    0xbefe042eu, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 81> PointerHighSecondLaneCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0xf4040300u, 0xfa000040u, 0x8f108502u, 0xf42c0404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u,
    0x100202ffu, 0x3c800000u, 0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0x7e140210u,
    0x02061411u, 0xbeae047eu, 0x7e300503u, 0xd4c20030u, 0x00020618u, 0xbeb22430u, 0x8f198418u, 0xf4240b02u,
    0x32000008u, 0xd4c10034u, 0x00002900u, 0xd4c40036u, 0x00020014u, 0xbf8cc07fu, 0xbf068112u, 0xbf840002u,
    0xbeac03ffu, 0x000000eau, 0xbf068113u, 0xbf840003u, 0xbead03ffu, 0x00001234u, 0xbf820013u, 0xbf068313u,
    0xbf840008u, 0xf4080e06u, 0xfa000000u, 0xbf8cc07fu, 0xf4200b5cu, 0xfa000000u, 0xbf8cc07fu, 0xbeac037eu,
    0xbf820009u, 0xbf068213u, 0xbf840006u, 0x3a160615u, 0x7e34050bu, 0x8f1b841au, 0xf4200b42u, 0x3600000cu,
    0xbf8cc07fu, 0xbf800000u, 0xf40c0916u, 0xfa000040u, 0xbf8cc07fu, 0xf09c0f08u, 0x01090401u, 0x8afe3032u,
    0xbf89ffd1u, 0xbefe042eu, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 63> PointerLaneNotCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108502u, 0xf42c0404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u,
    0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0x7e140210u, 0x02061411u, 0xbeae047eu,
    0x7e300503u, 0xd4c20030u, 0x00020618u, 0xbeb22430u, 0x8f198418u, 0xf4240b02u, 0x32000000u, 0xd4c10034u,
    0x00002900u, 0xbf8cc07fu, 0xbf068112u, 0xbf840002u, 0xbeac0380u, 0xbf82000au, 0xbf068212u, 0xbf840008u,
    0xbebc1334u, 0x8f3d3c81u, 0xbf068115u, 0xbf840002u, 0x8a2c3d34u, 0xbf820002u, 0xbebd073du, 0x872c3d34u,
    0xf40c0916u, 0xfa000040u, 0xbf8cc07fu, 0xf09c0f08u, 0x01090401u, 0x8afe3032u, 0xbf89ffe1u, 0xbefe042eu,
    0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 63> PointerVsharpSelectCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108502u, 0xf42c0404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u,
    0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0xd4c40038u, 0x000200c0u, 0x87ea386au,
    0x7e120215u, 0x4a141210u, 0x7e080211u, 0xbf068116u, 0xbf840001u, 0x7e080217u, 0x02061504u, 0xbeae047eu,
    0xd4c5003eu, 0x000200c0u, 0x87bc3e38u, 0xbeba243cu, 0x7e300503u, 0xd4c20030u, 0x00020618u, 0xbeb22430u,
    0x8f198418u, 0xf4240b02u, 0x32000008u, 0xbf8cc07fu, 0xf4080d16u, 0xfa0000a0u, 0x8f1a8513u, 0xbf8cc07fu,
    0xf42c091au, 0x34000000u, 0xbf8cc07fu, 0xf09c0f08u, 0x01090401u, 0x8afe3032u, 0xbf89ffedu, 0xbefe042eu,
    0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 60> PointerHopCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108402u, 0xf4280404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u,
    0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0x7e140210u, 0x02061411u, 0xbeae047eu,
    0x7e280503u, 0xd4c20030u, 0x00020614u, 0xbeb22430u, 0x8f158414u, 0xf4240b02u, 0x2a000008u, 0xd4c50034u,
    0x00020680u, 0xbf8cc07fu, 0xbf068112u, 0xbf840003u, 0xbeac03ffu, 0x000000eau, 0xbf820003u, 0xbf068212u,
    0xbf840001u, 0xbeac0334u, 0xf4040e16u, 0xfa000000u, 0xbf8cc07fu, 0xf40c091cu, 0xfa000340u, 0xbf8cc07fu,
    0xf09c0f08u, 0x01090401u, 0x8afe3032u, 0xbf89ffe4u, 0xbefe042eu, 0x7e120202u, 0x34101286u, 0x4a101100u,
    0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 63> PointerChaseCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108402u, 0xf4280404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u,
    0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0x7e140210u, 0x02061411u, 0xbeae047eu,
    0x7e280503u, 0xd4c20030u, 0x00020614u, 0xbeb22430u, 0x8f158414u, 0xf4240b02u, 0x2a000008u, 0xbf8cc07fu,
    0xbf0d8012u, 0xbf840006u, 0xf4080f16u, 0xfa000060u, 0xbf8cc07fu, 0xf4240b1eu, 0xfa000000u, 0xbf8cc07fu,
    0xbf0d8112u, 0xbf840006u, 0xf4081016u, 0xfa000060u, 0xbf8cc07fu, 0xf4240b20u, 0xfa000000u, 0xbf8cc07fu,
    0xf40c0916u, 0xfa000000u, 0xbf8cc07fu, 0xf09c0f08u, 0x01090401u, 0x8afe3032u, 0xbf89ffe1u, 0xbefe042eu,
    0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 63> PointerChaseDirectCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108402u, 0xf4280404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u,
    0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0x7e140210u, 0x02061411u, 0xbeae047eu,
    0x7e280503u, 0xd4c20030u, 0x00020614u, 0xbeb22430u, 0x8f158414u, 0xf4240b02u, 0x2a000008u, 0xbf8cc07fu,
    0xbf0d8012u, 0xbf840006u, 0xf4000f16u, 0xfa000060u, 0xf4000f56u, 0xfa000068u, 0xbf8cc07fu, 0xbeac043cu,
    0xbf0d8112u, 0xbf840006u, 0xf4001016u, 0xfa000060u, 0xf4001056u, 0xfa000068u, 0xbf8cc07fu, 0xbeac0440u,
    0xf40c0916u, 0xfa000000u, 0xbf8cc07fu, 0xf09c0f08u, 0x01090401u, 0x8afe3032u, 0xbf89ffe1u, 0xbefe042eu,
    0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 77> PointerChaseDeepCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108402u, 0xf4280404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u,
    0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0x7e140210u, 0x02061411u, 0xbeae047eu,
    0x7e280503u, 0xd4c20030u, 0x00020614u, 0xbeb22430u, 0x8f158414u, 0xf4240b02u, 0x2a000008u, 0xbf8cc07fu,
    0xbf0d8012u, 0xbf840004u, 0xf4040f16u, 0xfa000060u, 0xbf8cc07fu, 0xbeac043cu, 0xbf0d8112u, 0xbf840004u,
    0xf4040f16u, 0xfa000060u, 0xbf8cc07fu, 0xbeac043cu, 0xbf0d8212u, 0xbf840004u, 0xf4040f16u, 0xfa000060u,
    0xbf8cc07fu, 0xbeac043cu, 0xbf0d8312u, 0xbf840004u, 0xf4040f16u, 0xfa000060u, 0xbf8cc07fu, 0xbeac043cu,
    0xbf0d8412u, 0xbf840004u, 0xf4040f16u, 0xfa000060u, 0xbf8cc07fu, 0xbeac043cu, 0xf40c0916u, 0xfa000000u,
    0xbf8cc07fu, 0xf09c0f08u, 0x01090401u, 0x8afe3032u, 0xbf89ffd3u, 0xbefe042eu, 0x7e120202u, 0x34101286u,
    0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 73> PointerChaseSplitCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108402u, 0xf4280404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u,
    0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0x7e140210u, 0x02061411u, 0xbeae047eu,
    0x7e280503u, 0xd4c20030u, 0x00020614u, 0xbeb22430u, 0x8f158414u, 0xf4240b02u, 0x2a000008u, 0xbf8cc07fu,
    0xbf0d8012u, 0xbf840006u, 0xf4080f16u, 0xfa000060u, 0xbf8cc07fu, 0xf4240b1eu, 0xfa000000u, 0xbf8cc07fu,
    0xbf0d8112u, 0xbf840006u, 0xf4081016u, 0xfa000060u, 0xbf8cc07fu, 0xf4240b20u, 0xfa000000u, 0xbf8cc07fu,
    0xbf0d8212u, 0xbf840008u, 0xf4081116u, 0xfa000110u, 0xbf8cc07fu, 0xf4301222u, 0xfa000040u, 0xbf8cc07fu,
    0xbeac034du, 0xbead0353u, 0xf40c0916u, 0xfa000000u, 0xbf8cc07fu, 0xf09c0f08u, 0x01090401u, 0x8afe3032u,
    0xbf89ffd7u, 0xbefe042eu, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u,
    0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 61> PointerChaseWordsCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108402u, 0xf4280404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u,
    0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0x7e140210u, 0x02061411u, 0xbeae047eu,
    0x7e280503u, 0xd4c20030u, 0x00020614u, 0xbeb22430u, 0x8f158414u, 0xf4240b02u, 0x2a000008u, 0xbf8cc07fu,
    0xf4080f16u, 0xfa000060u, 0xbf8cc07fu, 0xbf0d8012u, 0xbf840004u, 0xf4240b1eu, 0xfa000000u, 0xbf8cc07fu,
    0xbf820005u, 0xbf0d8112u, 0xbf840003u, 0xf4240b1eu, 0xfa000008u, 0xbf8cc07fu, 0xf40c0916u, 0xfa000000u,
    0xbf8cc07fu, 0xf09c0f08u, 0x01090401u, 0x8afe3032u, 0xbf89ffe3u, 0xbefe042eu, 0x7e120202u, 0x34101286u,
    0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 60> PointerChaseEditedCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108402u, 0xf4280404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u,
    0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0x7e140210u, 0x02061411u, 0xbeae047eu,
    0x7e280503u, 0xd4c20030u, 0x00020614u, 0xbeb22430u, 0x8f158414u, 0xf4240b02u, 0x2a000008u, 0xbf8cc07fu,
    0xbf0d8012u, 0xbf84000bu, 0xf4080f16u, 0xfa000030u, 0xbf8cc07fu, 0x873dff3du, 0x0000ffffu, 0x8f3e843eu,
    0x883fff3fu, 0x30000000u, 0xf4240b1eu, 0xfa000030u, 0xbf8cc07fu, 0xf40c0916u, 0xfa000000u, 0xbf8cc07fu,
    0xf09c0f08u, 0x01090401u, 0x8afe3032u, 0xbf89ffe4u, 0xbefe042eu, 0x7e120202u, 0x34101286u, 0x4a101100u,
    0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 50> PointerFixedVsharpCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108402u, 0xf4280404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u,
    0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0x7e140210u, 0x02061411u, 0xbeae047eu,
    0x7e280503u, 0xd4c20030u, 0x00020614u, 0xbeb22430u, 0x8f158414u, 0xf4240b02u, 0x2a000008u, 0xbf8cc07fu,
    0xf4080d16u, 0xfa0000a0u, 0xbf8cc07fu, 0xf42c091au, 0xfa000000u, 0xbf8cc07fu, 0xf09c0f08u, 0x01090401u,
    0x8afe3032u, 0xbf89ffeeu, 0xbefe042eu, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u,
    0x80070408u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 50> PointerFixedVsharpOffsetCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108402u, 0xf4280404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u,
    0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0x7e140210u, 0x02061411u, 0xbeae047eu,
    0x7e280503u, 0xd4c20030u, 0x00020614u, 0xbeb22430u, 0x8f158414u, 0xf4240b02u, 0x2a000008u, 0xbf8cc07fu,
    0xf4080d16u, 0xfa0000a0u, 0xbf8cc07fu, 0xf42c091au, 0xfa000040u, 0xbf8cc07fu, 0xf09c0f08u, 0x01090401u,
    0x8afe3032u, 0xbf89ffeeu, 0xbefe042eu, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u,
    0x80070408u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 60> PointerSharedVsharpCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108402u, 0xf4280404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u,
    0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0x7e140210u, 0x02061411u, 0xbeae047eu,
    0x7e280503u, 0xd4c20030u, 0x00020614u, 0xbeb22430u, 0x8f158414u, 0xf4240b02u, 0x2a000008u, 0xbf8cc07fu,
    0xbf068012u, 0xbf850002u, 0xbeac03ffu, 0x000000eau, 0xf4080d16u, 0xfa000000u, 0xbf8cc07fu, 0xf42c091au,
    0xfa000000u, 0xf42c0e1au, 0xfa0004c0u, 0xbf8cc07fu, 0xf09c0f08u, 0x01090401u, 0xf09c0f08u, 0x010e0b01u,
    0xbf8c3f70u, 0x7e0a030bu, 0x8afe3032u, 0xbf89ffe4u, 0xbefe042eu, 0x7e120202u, 0x34101286u, 0x4a101100u,
    0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 60> PointerSharedVsharpRawCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108402u, 0xf4280404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u,
    0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0x7e140210u, 0x02061411u, 0xbeae047eu,
    0x7e280503u, 0xd4c20030u, 0x00020614u, 0xbeb22430u, 0x8f158414u, 0xf4240b02u, 0x2a000008u, 0xbf8cc07fu,
    0xbf068012u, 0xbf850002u, 0xbeac03ffu, 0x000000eau, 0xf4080d16u, 0xfa000000u, 0xbf8cc07fu, 0xf42c091au,
    0xfa000000u, 0xf42c0e1au, 0x26000000u, 0xbf8cc07fu, 0xf09c0f08u, 0x01090401u, 0xf09c0f08u, 0x010e0b01u,
    0xbf8c3f70u, 0x7e0a030bu, 0x8afe3032u, 0xbf89ffe4u, 0xbefe042eu, 0x7e120202u, 0x34101286u, 0x4a101100u,
    0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 68> PointerSharedVsharpReuseCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108402u, 0xf4280404u, 0x20000000u, 0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u,
    0x060202f2u, 0x7e0402ffu, 0x3e000000u, 0xbf8cc07fu, 0x7d8800a0u, 0x7e140210u, 0x02061411u, 0xbeae047eu,
    0x7e280503u, 0xd4c20030u, 0x00020614u, 0xbeb22430u, 0x8f158414u, 0xf4240b02u, 0x2a000008u, 0xbf8cc07fu,
    0xbf068012u, 0xbf850002u, 0xbeac03ffu, 0x000000eau, 0xf4080d16u, 0xfa000000u, 0xbf8cc07fu, 0xf42c091au,
    0xfa000000u, 0xf42c0e1au, 0xfa0004c0u, 0xbf8cc07fu, 0xf09c0f08u, 0x01090401u, 0xf09c0f08u, 0x010e0b01u,
    0xbf8c3f70u, 0x7e0a030bu, 0xbf068013u, 0xbf850002u, 0xbeac0338u, 0xbead0339u, 0xf4001016u, 0xfa000010u,
    0xbf8cc07fu, 0x7e0c0240u, 0x8afe3032u, 0xbf89ffdcu, 0xbefe042eu, 0x7e120202u, 0x34101286u, 0x4a101100u,
    0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 44> NestedSiblingRecordCode{
    0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u,
    0x8f108302u, 0xf4200444u, 0x20000000u, 0xf4200504u, 0x20000004u, 0x8f128411u, 0x8f148514u,
    0xf4240b02u, 0x24000008u, 0xf4080616u, 0xfa0000a0u, 0xf4080c16u, 0xfa0000b0u, 0xf42c090cu, 0x28000000u, 0xf42c0d18u, 0x28000000u,
    0x360200bfu, 0x7e020d01u, 0x060202f0u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u, 0xf09c0f08u,
    0x01090401u, 0xf09c0f08u, 0x010d0a01u, 0x7e0a030au, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u, 0x80070408u, 0xbf810000u,
};

constexpr std::array<std::uint32_t, 4> PointClamp{0x92u, (4u * 256u) << 12u, 0u, 0u};
constexpr std::array<std::uint32_t, 4> LinearWrap{0u, (4u * 256u) << 12u, (1u << 20u) | (1u << 22u), 0u};
constexpr std::array<std::uint32_t, 4> PointWrap{0u, (4u * 256u) << 12u, 1u << 24u, 0u};

std::array<std::uint32_t, 4> Image(const void* texels, std::uint32_t format, std::uint32_t type = Type2D, std::uint32_t swizzleMode = 0u) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    return {static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((Width - 1u) & 3u) << 30u), ((Width - 1u) >> 2u) | ((Height - 1u) << 14u) | (1u << 31u), 0xfacu | (swizzleMode << 20u) | (type << 28u)};
}

std::array<std::uint32_t, 4> Buffer(const void* base, std::uint32_t bytes) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(base));
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

void SetRecord(std::uint32_t record, const std::array<std::uint32_t, 4>& sampler, const std::array<std::uint32_t, 4>& image) {
    auto* words = Table.data() + record * (Stride / 4u);
    std::fill(words, words + Stride / 4u, 0u);
    std::copy(sampler.begin(), sampler.end(), words);
    std::copy(image.begin(), image.end(), words + 4);
}

void SetWideRecord(std::uint32_t record, const std::array<std::uint32_t, 4>& image) {
    auto* words = Table.data() + record * (Stride / 4u);
    std::fill(words, words + Stride / 4u, 0u);
    std::copy(image.begin(), image.end(), words);
}

std::uint32_t Half(float value) {
    const auto bits = std::bit_cast<std::uint32_t>(value);
    return (((bits >> 23u) - 112u) << 10u) | ((bits >> 13u) & 0x3ffu);
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

class StderrCapture {
public:
    StderrCapture() {
        std::fflush(stderr);
        file = TemporaryFile::Open();
        Require(file != nullptr, "cannot open a temporary file for stderr");
#ifdef _WIN32
        saved = _dup(_fileno(stderr));
        _dup2(_fileno(file), _fileno(stderr));
#else
        saved = dup(fileno(stderr));
        dup2(fileno(file), fileno(stderr));
#endif
    }
    std::string Finish() {
        std::fflush(stderr);
#ifdef _WIN32
        _dup2(saved, _fileno(stderr));
        _close(saved);
#else
        dup2(saved, fileno(stderr));
        close(saved);
#endif
        std::rewind(file);
        std::string text;
        char buffer[4096];
        for (std::size_t read = 0; (read = std::fread(buffer, 1, sizeof(buffer), file)) != 0;) text.append(buffer, read);
        std::fclose(file);
        std::fwrite(text.data(), 1, text.size(), stderr);
        return text;
    }

private:
    std::FILE* file = nullptr;
    int saved = -1;
};

bool expectBindlessTables = true;
std::uint32_t tableLowBits = 0u;

template <typename Visit>
void ForEachSpirvInstruction(std::span<const std::uint32_t> words, Visit&& visit) {
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        Require(count != 0u && cursor + count <= words.size(), "the SPIR-V is malformed");
        visit(words[cursor] & 0xffffu, words.subspan(cursor, count));
        cursor += count;
    }
}

void RequireMissRingStoresExempt(std::span<const std::uint32_t> words) {
    std::set<std::uint32_t> pointerTypes;
    std::set<std::uint32_t> heapVariables;
    ForEachSpirvInstruction(words, [&](std::uint32_t opcode, std::span<const std::uint32_t> instruction) {
        if (opcode == spv::OpTypePointer && instruction.size() == 4u && instruction[2] == spv::StorageClassPhysicalStorageBuffer) pointerTypes.insert(instruction[1]);
        if (opcode == spv::OpDecorate && instruction.size() == 4u && instruction[2] == spv::DecorationDescriptorSet && instruction[3] == ShaderRecompiler::BindlessImageAbi::HeapDescriptorSet) heapVariables.insert(instruction[1]);
    });
    std::set<std::uint32_t> pointers;
    ForEachSpirvInstruction(words, [&](std::uint32_t opcode, std::span<const std::uint32_t> instruction) {
        if (opcode != spv::OpTypePointer && instruction.size() > 2u && pointerTypes.contains(instruction[1])) pointers.insert(instruction[2]);
    });
    std::uint32_t stores = 0;
    ForEachSpirvInstruction(words, [&](std::uint32_t opcode, std::span<const std::uint32_t> instruction) {
        const bool store = (opcode == spv::OpStore || opcode == spv::OpAtomicStore) && instruction.size() > 1u && pointers.contains(instruction[1]);
        const bool atomic = (opcode == spv::OpAtomicExchange || opcode == spv::OpAtomicCompareExchange || opcode == spv::OpAtomicIAdd || opcode == spv::OpAtomicOr) && instruction.size() > 3u && pointers.contains(instruction[3]);
        if (store || atomic) ++stores;
    });
    Require(stores != 0u, "bindless heap: the lowered module writes no miss ring or seen table through the heap header's addresses");
    Require(!AgcDriver::Graphics::SpirvStoresThroughAddresses(words), "bindless heap: the guest store scan counts the stores the emitter writes through the heap header's addresses");
    std::vector<std::uint32_t> moved(words.begin(), words.end());
    std::uint32_t rebound = 0;
    for (std::size_t cursor = 5; cursor < moved.size(); cursor += moved[cursor] >> 16u) {
        if ((moved[cursor] & 0xffffu) != spv::OpDecorate || (moved[cursor] >> 16u) != 4u || moved[cursor + 2u] != spv::DecorationBinding || moved[cursor + 3u] != ShaderRecompiler::BindlessImageAbi::HeaderBinding || !heapVariables.contains(moved[cursor + 1u])) continue;
        moved[cursor + 3u] = ShaderRecompiler::BindlessImageAbi::HeaderBinding + 1u;
        ++rebound;
    }
    Require(rebound == 1u, "bindless heap: the lowered module does not declare exactly one heap header binding");
    Require(AgcDriver::Graphics::SpirvStoresThroughAddresses(moved), "bindless heap: the guest store scan exempts stores through addresses that do not come from the heap header");
}

struct Outcome {
    std::vector<std::uint32_t> words;
    std::string log;
    std::uint64_t variantId = 0;
    std::uint64_t artifactId = 0;
    std::uint32_t imageTableCount = 0;
    std::uint32_t runtimeImageCount = 0;
    bool imageTableBinding = false;
    bool sampledTableBinding = false;
    bool storageTableBound = false;
    std::uint32_t imageTableFaults = 0;
    std::uint32_t poisonedSrtReads = 0;
    bool cacheable = false;
    bool fullSubgroups = false;
    bool bindlessHeap = false;
    std::vector<ShaderRecompiler::BindlessImageAbi::TableRegistration> bindlessTables;
    std::vector<std::array<std::uint32_t, 4>> samplers;
    std::vector<std::array<std::uint32_t, 4>> samplerTable;
    std::vector<std::uint32_t> tableMap;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> imageTableRanges;
    std::vector<std::vector<std::pair<std::uint64_t, std::uint64_t>>> imageTableReadRanges;
    std::vector<bool> tableUintStorage;
    std::uint32_t storageTableBinding = 0;
    std::uint32_t storageTableKind = 0;
};

std::vector<std::array<std::uint32_t, 4>> SamplerWords(const std::vector<std::uint32_t>& words) {
    std::vector<std::array<std::uint32_t, 4>> result;
    for (std::size_t first = 0; first + 4u <= words.size(); first += 4u) result.push_back({words[first], words[first + 1u], words[first + 2u], words[first + 3u]});
    return result;
}

Outcome Execute(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> span, const void* root, std::span<const ShaderRecompiler::MemoryRegion> memory, std::uint32_t groups, std::uint32_t threads, std::uint32_t waveSize, std::span<const AgcDriver::Graphics::GuestMemorySnapshot> snapshots = {}) {
    const auto rootAddress = reinterpret_cast<std::uintptr_t>(root);
    const std::array<std::uint32_t, 2> userData{static_cast<std::uint32_t>(rootAddress), static_cast<std::uint32_t>(rootAddress >> 32u)};
    std::fill(Output.begin(), Output.end(), 0xdeadbeefu);
    const ShaderRecompiler::ShaderComputeStageInfo compute{{threads, 1, 1}, 0u, {true, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(span.data()), span, 0, {}},
        {waveSize, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    const auto result = ShaderRecompiler::Recompile(request);
    Outcome outcome;
    outcome.variantId = result.PipelineVariantId();
    outcome.artifactId = result.variantId;
    outcome.imageTableFaults = result.imageTableFaults;
    outcome.runtimeImageCount = result.runtimeImageCount;
    outcome.poisonedSrtReads = result.poisonedSrtReads;
    outcome.cacheable = AgcDriver::DriverDetail::CacheableResult(result);
    outcome.fullSubgroups = result.fullSubgroups;
    outcome.imageTableRanges = result.imageTableRanges;
    outcome.imageTableReadRanges = result.imageTableReadRanges;
    outcome.bindlessHeap = result.bindlessHeap;
    outcome.bindlessTables = result.bindlessTables;
    if (result.bindlessHeap) {
        RequireMissRingStoresExempt(result.spirv.Words());
        std::set<std::uint32_t> recordingLookup;
        std::set<std::uint32_t> probeFunctions;
        std::set<std::uint32_t> trueIds;
        ForEachSpirvInstruction(result.spirv.Words(), [&](std::uint32_t opcode, std::span<const std::uint32_t> instruction) {
            if (opcode == spv::OpConstantTrue && instruction.size() == 3u) trueIds.insert(instruction[2]);
            if (opcode != spv::OpName || instruction.size() < 3u) return;
            const auto name = instruction.subspan(2);
            const std::string_view functionName(reinterpret_cast<const char*>(name.data()), name.size_bytes());
            if (functionName.starts_with("bindless_lookup")) recordingLookup.insert(instruction[1]);
            if (functionName.starts_with("bindless_probe")) probeFunctions.insert(instruction[1]);
        });
        Require(!recordingLookup.empty(), "bindless heap: the module has no recording lookup function");
        std::size_t recordingCalls = 0;
        ForEachSpirvInstruction(result.spirv.Words(), [&](std::uint32_t opcode, std::span<const std::uint32_t> instruction) {
            if (opcode != spv::OpFunctionCall || instruction.size() < 4u || !recordingLookup.contains(instruction[3])) return;
            Require(instruction.size() == 10u, "bindless heap: a recording lookup call has " + std::to_string(instruction.size()) + " words, expected 10");
            Require(trueIds.contains(instruction.back()), "bindless heap: a lane can drop its miss after reconvergence");
            ++recordingCalls;
        });
        Require(recordingCalls != 0u, "bindless heap: the module never calls its recording lookup function");
        std::map<std::uint32_t, std::uint32_t> constants;
        std::map<std::uint32_t, std::array<std::uint32_t, 2>> operands;
        ForEachSpirvInstruction(result.spirv.Words(), [&](std::uint32_t opcode, std::span<const std::uint32_t> instruction) {
            if (opcode == spv::OpConstant && instruction.size() == 4u) constants.emplace(instruction[2], instruction[3]);
            if ((opcode == spv::OpCompositeConstruct || opcode == spv::OpConstantComposite) && instruction.size() == 7u) {
                operands.emplace(instruction[2], std::array{instruction[3], instruction[4]});
            }
        });
        std::set<std::uint64_t> interfaces;
        ForEachSpirvInstruction(result.spirv.Words(), [&](std::uint32_t opcode, std::span<const std::uint32_t> instruction) {
            if (opcode != spv::OpFunctionCall || instruction.size() != 10u ||
                (!recordingLookup.contains(instruction[3]) && !probeFunctions.contains(instruction[3]))) return;
            const auto& words = operands.at(instruction[7]);
            interfaces.insert(static_cast<std::uint64_t>(constants.at(words[0])) | (static_cast<std::uint64_t>(constants.at(words[1])) << 32u));
        });
        Require(!expectBindlessTables || !result.bindlessTables.empty(), "bindless heap: the dispatch registered no table with the texture service");
        for (const auto& table : result.bindlessTables) {
            for (const auto& use : table.uses) {
                Require(ShaderRecompiler::ResourceMaterializer::FindBindlessInterface(use.interfaceId) != nullptr, "bindless heap: the driver registered an interface id that no compiled program registered");
                Require(interfaces.contains(use.interfaceId), "bindless heap: the shader does not embed the interface id the driver registers");
            }
        }
    }
    for (const auto& binding : result.bindings) {
        if (binding.role == ShaderRecompiler::DescriptorRole::ImageTable || binding.role == ShaderRecompiler::DescriptorRole::ImageStorageTable) {
            outcome.imageTableCount = binding.count;
            outcome.imageTableBinding = true;
            outcome.sampledTableBinding = outcome.sampledTableBinding || binding.kind == ShaderRecompiler::DescriptorKind::SampledImage;
            outcome.storageTableBound = outcome.storageTableBound || binding.kind == ShaderRecompiler::DescriptorKind::StorageImage || binding.role == ShaderRecompiler::DescriptorRole::ImageStorageTable;
        }
        if (binding.role == ShaderRecompiler::DescriptorRole::ImageStorageTable) {
            outcome.tableUintStorage.assign(binding.imageUintStorage.begin(), binding.imageUintStorage.end());
            outcome.storageTableBinding = binding.binding;
            outcome.storageTableKind = static_cast<std::uint32_t>(binding.kind);
        }
        if (binding.role == ShaderRecompiler::DescriptorRole::ImageTableMap) outcome.tableMap = binding.guestDescriptor;
        if (binding.role == ShaderRecompiler::DescriptorRole::GuestSamplers) outcome.samplers = SamplerWords(binding.guestDescriptor);
        if (binding.role == ShaderRecompiler::DescriptorRole::SamplerTable) outcome.samplerTable = SamplerWords(binding.guestDescriptor);
    }
    StderrCapture capture;
    try {
        device.Dispatch(result, groups, 1, 1, snapshots, reinterpret_cast<std::uintptr_t>(span.data()));
        device.WaitIdle();
    } catch (...) {
        static_cast<void>(capture.Finish());
        throw;
    }
    outcome.log = capture.Finish();
    outcome.words.assign(Output.begin(), Output.begin() + groups * threads * 4u);
    return outcome;
}

template <std::size_t CodeWords>
Outcome Run(AgcDriver::VulkanDevice& device, const std::array<std::uint32_t, CodeWords>& code, std::uint32_t groups, std::uint32_t threads, std::uint32_t waveSize, bool outputIntoTable = false) {
    auto table = Buffer(Table.data(), static_cast<std::uint32_t>(sizeof(Table)));
    table[0] |= tableLowBits;
    const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
    const auto output = outputIntoTable ? Buffer(Table.data(), static_cast<std::uint32_t>(sizeof(Table))) : Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    std::copy(table.begin(), table.end(), Srt.begin());
    std::copy(keys.begin(), keys.end(), Srt.begin() + 4);
    std::copy(output.begin(), output.end(), Srt.begin() + 8);
    const std::span<const std::uint32_t> span(code);
    const std::array<ShaderRecompiler::MemoryRegion, 4> memory{{
        {reinterpret_cast<std::uintptr_t>(span.data()), std::as_bytes(span)},
        {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
        {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
        {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
    }};
    return Execute(device, span, Srt.data(), memory, groups, threads, waveSize);
}

template <std::size_t CodeWords>
Outcome RunWide(AgcDriver::VulkanDevice& device, const std::array<std::uint32_t, CodeWords>& code, std::uint32_t groups, std::uint32_t outputRecord) {
    const auto table = Buffer(WideTable.data(), static_cast<std::uint32_t>(sizeof(WideTable)));
    const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
    auto* output = WideTable.data() + outputRecord * (Stride / 4u);
    const auto outputBuffer = Buffer(output, groups * Lanes * 16u);
    std::copy(table.begin(), table.end(), Srt.begin());
    std::copy(keys.begin(), keys.end(), Srt.begin() + 4);
    std::copy(outputBuffer.begin(), outputBuffer.end(), Srt.begin() + 8);
    const std::span<const std::uint32_t> span(code);
    const std::array<ShaderRecompiler::MemoryRegion, 4> memory{{
        {reinterpret_cast<std::uintptr_t>(span.data()), std::as_bytes(span)},
        {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
        {reinterpret_cast<std::uintptr_t>(WideTable.data()), std::as_bytes(std::span(WideTable))},
        {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
    }};
    auto outcome = Execute(device, span, Srt.data(), memory, groups, Lanes, 64);
    outcome.words.assign(output, output + groups * Lanes * 4u);
    return outcome;
}

template <std::size_t CodeWords>
Outcome RunPointer(AgcDriver::VulkanDevice& device, const std::array<std::uint32_t, CodeWords>& code, std::uint32_t groups, std::uint32_t mappedBytes = PaletteBytes, std::uint32_t outputWord = 0u, std::uint32_t lowBits = 0u) {
    auto* root = Root.data();
    const auto palette = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(root)) + PaletteOffset + 0x100u + lowBits;
    const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
    const auto output = outputWord != 0u ? Buffer(root + outputWord, groups * Lanes * 16u) : Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    std::copy(keys.begin(), keys.end(), root);
    std::copy(output.begin(), output.end(), root + 4);
    std::copy(PointClamp.begin(), PointClamp.end(), root + 8);
    root[12] = static_cast<std::uint32_t>(palette);
    root[13] = static_cast<std::uint32_t>(palette >> 32u);
    const std::span<const std::uint32_t> span(code);
    const std::array<ShaderRecompiler::MemoryRegion, 3> memory{{
        {reinterpret_cast<std::uintptr_t>(span.data()), std::as_bytes(span)},
        {reinterpret_cast<std::uintptr_t>(root), std::as_bytes(std::span(root, mappedBytes / 4u))},
        {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
    }};
    auto outcome = Execute(device, span, root, memory, groups, Lanes, 64);
    if (outputWord != 0u) outcome.words.assign(root + outputWord, root + outputWord + groups * Lanes * 4u);
    return outcome;
}

template <std::size_t CodeWords>
Outcome RunIndirectRecords(AgcDriver::VulkanDevice& device, const std::array<std::uint32_t, CodeWords>& code, std::uint32_t groups) {
    auto table = Buffer(Table.data(), static_cast<std::uint32_t>(sizeof(Table)));
    table[0] |= tableLowBits;
    const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
    const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    std::copy(table.begin(), table.end(), Srt.begin());
    std::copy(keys.begin(), keys.end(), Srt.begin() + 4);
    std::copy(output.begin(), output.end(), Srt.begin() + 8);
    std::copy(PointClamp.begin(), PointClamp.end(), Srt.begin() + 12);
    const std::span<const std::uint32_t> span(code);
    const std::array<ShaderRecompiler::MemoryRegion, 6> memory{{
        {reinterpret_cast<std::uintptr_t>(span.data()), std::as_bytes(span)},
        {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
        {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
        {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
        {reinterpret_cast<std::uintptr_t>(Indirect.data()), std::as_bytes(std::span(Indirect))},
        {reinterpret_cast<std::uintptr_t>(Links.data()), std::as_bytes(std::span(Links))},
    }};
    return Execute(device, span, Srt.data(), memory, groups, Lanes, 64);
}

void SetEntry(std::uint32_t entry, const std::array<std::uint32_t, 4>& image) {
    auto* words = Root.data() + (PaletteOffset + entry * 32u) / 4u;
    std::fill(words, words + 8, 0u);
    std::copy(image.begin(), image.end(), words);
}

template <std::size_t CodeWords>
Outcome RunDirectCode(AgcDriver::VulkanDevice& device, const std::array<std::uint32_t, CodeWords>& code, const std::array<std::uint32_t, 4>& sampler, std::span<const std::uint32_t> image) {
    std::copy(sampler.begin(), sampler.end(), Srt.begin() + 12);
    std::fill(Srt.begin() + 16, Srt.begin() + 24, 0u);
    std::copy(image.begin(), image.end(), Srt.begin() + 16);
    return Run(device, code, 1, Lanes, 64);
}

Outcome RunDirect(AgcDriver::VulkanDevice& device, const std::array<std::uint32_t, 4>& sampler, const std::array<std::uint32_t, 4>& image) {
    return RunDirectCode(device, DirectCode, sampler, image);
}

std::vector<std::uint32_t> Group(const Outcome& outcome, std::uint32_t group, std::uint32_t threads = Lanes) {
    return std::vector<std::uint32_t>(outcome.words.begin() + group * threads * 4u, outcome.words.begin() + (group + 1u) * threads * 4u);
}

bool Faulted(const Outcome& outcome) {
    return outcome.log.find("image table:") != std::string::npos;
}

bool BindlessHeap() {
    const char* value = std::getenv("APS5_BINDLESS_IMAGES");
    return value != nullptr && std::string_view(value) == "1";
}

bool UnmappedBdaFault(const Outcome& outcome, std::uint64_t address, std::uint32_t instruction) {
    char prefix[112];
    std::snprintf(prefix, sizeof(prefix), "BDA access failed: address=0x%llx instruction=0x%x ", static_cast<unsigned long long>(address), instruction);
    const auto start = outcome.log.find(prefix);
    if (start == std::string::npos) return false;
    const auto line = std::string_view(outcome.log).substr(start, outcome.log.find('\n', start) - start);
    const auto reason = " reason=" + std::to_string(static_cast<std::uint32_t>(ShaderRecompiler::BdaAbi::FaultReason::Unmapped));
    return line.ends_with(reason) || (line.ends_with('\r') && line.substr(0u, line.size() - 1u).ends_with(reason));
}

void RequireSnapshotFault(const Outcome& outcome, const char* reason, const std::string& what, std::uint64_t unmappedAddress = 0u, std::uint32_t imageInstruction = 0u) {
    if (!outcome.bindlessHeap) {
        Require(Faulted(outcome) && outcome.log.find(reason) != std::string::npos, what + ":\n" + outcome.log);
        return;
    }
    if (unmappedAddress != 0u) {
        Require(!Faulted(outcome) && UnmappedBdaFault(outcome, unmappedAddress, imageInstruction), what + " (bindless heap: the descriptor read did not fault as unmapped):\n" + outcome.log);
        return;
    }
    Require(!Faulted(outcome) && outcome.log.find("BDA access failed") == std::string::npos, what + " (bindless heap: the live descriptor read faulted):\n" + outcome.log);
}

bool AddressFaulted(const Outcome& outcome) {
    return outcome.log.find("BDA access failed") != std::string::npos;
}

bool DirectSamplerCopy(const Outcome& outcome, bool pointFiltered) {
    constexpr std::array<std::uint32_t, 4> inactive{};
    if (outcome.runtimeImageCount == 0u) return outcome.samplers == std::vector{pointFiltered ? PointWrap : LinearWrap};
    return outcome.samplers == (pointFiltered ? std::vector{inactive, PointWrap} : std::vector{LinearWrap, inactive});
}

bool Holds(const std::vector<std::array<std::uint32_t, 4>>& samplers, const std::array<std::uint32_t, 4>& sampler) {
    return std::find(samplers.begin(), samplers.end(), sampler) != samplers.end();
}

bool TablePointCopy(const Outcome& outcome, const std::array<std::uint32_t, 4>& sampler, const std::array<std::uint32_t, 4>& point) {
    bool found = false;
    for (std::size_t entry = 0; entry + ShaderRecompiler::ImageTableAbi::SamplerEntryElements <= outcome.samplerTable.size(); entry += ShaderRecompiler::ImageTableAbi::SamplerEntryElements) {
        if (outcome.samplerTable[entry] != sampler) continue;
        found = true;
        if (outcome.samplerTable[entry + 1u] != point) return false;
    }
    return found;
}

void Fill() {
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto index = y * Width + x;
            FloatTexels[index] = static_cast<float>(x) + 100.0f * static_cast<float>(y) + 0.25f;
            OtherFloatTexels[index] = -static_cast<float>(x) - 0.5f;
            UintTexels[index] = 0x1000u + x + 0x100u * y;
            SintTexels[index] = -3 * static_cast<std::int32_t>(x + 1u) - 1000 * static_cast<std::int32_t>(y);
        }
    }
    for (std::uint32_t index = 0; index < DepthStorage.size(); ++index) DepthStorage[index] = 0x3f000000u + index * 0x1234u;
}

void RequireRed(const Outcome& outcome, std::uint32_t group, std::uint32_t threads, const std::function<std::uint32_t(std::uint32_t)>& expected, const std::string& what) {
    for (std::uint32_t lane = 0; lane < threads; ++lane) {
        const auto actual = outcome.words[(group * threads + lane) * 4u];
        Require(actual == expected(lane % Width), what + ": lane " + std::to_string(lane) + " is " + Hex(actual) + ", expected " + Hex(expected(lane % Width)));
    }
}

bool Zeros(const Outcome& outcome) {
    return std::all_of(outcome.words.begin(), outcome.words.end(), [](std::uint32_t word) { return word == 0u || word == 0xdeadbeefu; });
}

template <std::size_t CodeWords>
void RunWaveKeys(AgcDriver::VulkanDevice& device, const std::array<std::uint32_t, CodeWords>& code, const std::string& what) {
    if (device.Target().subgroupSize != 32u) {
        std::printf("%s: per-wave key case skipped, subgroup size %u does not hold exactly one wave32\n", what.c_str(), device.Target().subgroupSize);
        return;
    }
    for (std::uint32_t wave = 0; wave < 8; ++wave) Keys[wave] = wave % 3u;
    const auto waves = Run(device, code, 2, 128, 32);
    Require(!Faulted(waves), what + ": per-wave keys faulted:\n" + waves.log);
    for (std::uint32_t group = 0; group < 2; ++group) {
        for (std::uint32_t wave = 0; wave < 4; ++wave) {
            const auto key = (group * 4u + wave) % 3u;
            for (std::uint32_t lane = 0; lane < 32; ++lane) {
                const auto thread = wave * 32u + lane;
                const auto actual = waves.words[(group * 128u + thread) * 4u];
                const auto x = thread % Width;
                const auto expected = key == 0u ? std::bit_cast<std::uint32_t>(FloatTexels[x]) : key == 1u ? UintTexels[x] : static_cast<std::uint32_t>(SintTexels[x]);
                Require(actual == expected, what + ": wave " + std::to_string(wave) + " of group " + std::to_string(group) + " read the wrong entry at lane " + std::to_string(lane));
            }
        }
    }
}

void SetClassRecords() {
    const auto floatImage = Image(FloatTexels.data(), Format32Float);
    const auto uintImage = Image(UintTexels.data(), Format32UInt);
    const auto sintImage = Image(SintTexels.data(), Format32SInt);
    SetRecord(0, PointClamp, floatImage);
    SetRecord(1, PointClamp, uintImage);
    SetRecord(2, PointClamp, sintImage);
    SetRecord(3, LinearWrap, floatImage);
    SetRecord(4, LinearWrap, uintImage);
    SetRecord(5, LinearWrap, sintImage);
    SetRecord(6, {0u, 0u, 0u, 0u}, {0u, 0u, 0u, 0u});
    SetRecord(7, PointClamp, {0x1234u, 0x5678u, 0x9abcu, 0x1000ffacu});
    for (std::uint32_t record = 8; record < Records; ++record) SetRecord(record, PointClamp, floatImage);
}

void RunRecordRangeTests() {
    using Keys = std::pair<std::uint64_t, std::uint64_t>;
    constexpr auto top = std::numeric_limits<std::uint64_t>::max();
    const ShaderRecompiler::ImageTableRecordLayout middle{0x1000u, Stride, 16u};
    Require(middle.KeysOverlapping(0x1000u + Stride * 5u + 8u, Stride * 2u, 64u) == Keys{5u, 8u}, "image table records: a store over records 5 to 7 did not select keys 5 to 7");
    const ShaderRecompiler::ImageTableRecordLayout high{top - Stride * 4u + 1u, Stride, 16u};
    Require(high.KeysOverlapping(high.start + Stride * 3u + 4u, 1000u, 4u) == Keys{3u, 4u}, "image table records: a store running past the top of the address space did not select the last record");
    Require(high.KeysOverlapping(high.start, Stride * 4u, 4u) == Keys{0u, 4u}, "image table records: a store ending at the top of the address space did not select all four records");
    const ShaderRecompiler::ImageTableRecordLayout last{top, Stride, 16u};
    Require(last.KeysOverlapping(top, 1u, 4u) == Keys{0u, 1u}, "image table records: a one-byte store at the last address did not select the record that starts there");
    Require(last.KeysOverlapping(top - 10u, 11u, 4u) == Keys{0u, 1u}, "image table records: a store ending at the last address did not select the record that starts there");
    const ShaderRecompiler::ImageTableRecordLayout empty{0x1000u, Stride, 0u};
    const auto [emptyFirst, emptyPast] = empty.KeysOverlapping(0x1000u + Stride * 2u, 10u, 64u);
    Require(emptyFirst == emptyPast, "image table records: a store over records of zero bytes selected keys");
    const auto [beyondFirst, beyondPast] = middle.KeysOverlapping(0x1000u + Stride * 64u + 8u, Stride, 64u);
    Require(beyondFirst == beyondPast && beyondPast == 64u, "image table records: a store past the last of 64 records selected keys");
}

void RunBorderSwizzleTests(AgcDriver::VulkanDevice& device) {
    constexpr std::array<std::uint32_t, 4> opaqueBlack{0x1b6u, (4u * 256u) << 12u, 0u, 1u << 30u};
    Fill();
    Table = {};
    Keys = {};
    Srt = {};
    const auto floatImage = Image(FloatTexels.data(), Format32Float);
    auto alphaImage = floatImage;
    alphaImage[3] |= 1u << 25u;
    const auto alphaControl = RunDirect(device, PointClamp, alphaImage);
    Require(!Faulted(alphaControl), "image table border: an alpha-moving BC swizzle without an opaque black border faulted");
    RequireRed(alphaControl, 0, Lanes, [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[x]); }, "alpha-moving BC swizzle without a border");
    std::string refusal;
    try {
        static_cast<void>(RunDirect(device, opaqueBlack, alphaImage));
    } catch (const std::exception& error) {
        refusal = error.what();
    }
    Require(refusal.find("moves the alpha channel is sampled through an opaque black border") != std::string::npos, "image table border: a direct T#/S# alpha-moving opaque-black pair was not refused: " + refusal);
    const auto requireFault = [](const Outcome& outcome, const std::string& reason, const std::string& what) {
        Require(Faulted(outcome) && outcome.log.find(reason) != std::string::npos, what + " did not report its entry rejection:\n" + outcome.log);
        if (!Zeros(outcome)) {
            const auto unexpected = std::find_if(outcome.words.begin(), outcome.words.end(), [](std::uint32_t word) { return word != 0u && word != 0xdeadbeefu; });
            Require(false, what + ": faulted output word " + std::to_string(unexpected - outcome.words.begin()) + " is " + Hex(*unexpected) + ", expected zero or untouched 0xdeadbeef");
        }
    };
    for (const auto clamp : {4u, 5u, 7u}) {
        auto sampler = PointClamp;
        sampler[0] = (sampler[0] & ~7u) | clamp;
        SetRecord(0, sampler, floatImage);
        Keys[0] = 0;
        Keys[1] = 0;
        const auto tested = RunDirectCode(device, TableCode, PointClamp, floatImage);
        requireFault(tested, "half-border or mirrored-border addressing", "unsupported table clamp " + std::to_string(clamp));
    }
    for (const auto bcSwizzle : {0u, 4u}) {
        auto image = floatImage;
        image[3] |= bcSwizzle << 25u;
        const auto name = "image table border BC" + std::to_string(bcSwizzle);
        const auto control = RunDirect(device, PointClamp, image);
        const auto directOpaque = RunDirect(device, opaqueBlack, image);
        Require(!Faulted(directOpaque) && Group(directOpaque, 0) == Group(control, 0), name + ": an allowed direct T#/S# opaque-black pair changed the result");
        RequireRed(directOpaque, 0, Lanes, [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[x]); }, name + " direct opaque-black texels");

        SetRecord(0, PointClamp, image);
        SetRecord(1, PointClamp, alphaImage);
        Keys[0] = 0;
        Keys[1] = 1;
        const auto inactiveImage = RunDirectCode(device, TableDirectSamplerCode, opaqueBlack, image);
        Require(inactiveImage.bindlessHeap || inactiveImage.imageTableCount == 2u, name + ": the inactive alpha-moving T# was not included in the snapshot");
        Require(!Faulted(inactiveImage) && Group(inactiveImage, 0) == Group(directOpaque, 0), name + ": an inactive rejected table T# poisoned the active T#/direct S# pair:\n" + inactiveImage.log);
        Keys[0] = 1;
        Keys[1] = 0;
        const auto activeImage = RunDirectCode(device, TableDirectSamplerCode, opaqueBlack, image);
        requireFault(activeImage, "moves the alpha channel is sampled through an opaque black border", name + " table T#/direct S#");

        SetRecord(0, PointClamp, image);
        SetRecord(1, opaqueBlack, image);
        for (const bool tableImage : {false, true}) {
            const auto pair = name + (tableImage ? " table T#/table S#" : " direct T#/table S#");
            Keys[0] = 0;
            Keys[1] = 1;
            const auto inactiveSampler = tableImage ? RunDirectCode(device, TableCode, PointClamp, image) : RunDirectCode(device, TableSamplerCode, PointClamp, image);
            Require(inactiveSampler.bindlessHeap || Holds(inactiveSampler.samplerTable, opaqueBlack), pair + ": the inactive opaque-black S# was not included in the snapshot");
            Require(!Faulted(inactiveSampler) && Group(inactiveSampler, 0) == Group(control, 0), pair + ": an inactive rejected S# poisoned the active pair:\n" + inactiveSampler.log);
            Keys[0] = 1;
            Keys[1] = 0;
            const auto activeSampler = tableImage ? RunDirectCode(device, TableCode, PointClamp, image) : RunDirectCode(device, TableSamplerCode, PointClamp, image);
            requireFault(activeSampler, "sampler table entry with an opaque black border", pair);
        }
        auto secondOpaqueBlack = opaqueBlack;
        secondOpaqueBlack[1] = (3u * 256u) << 12u;
        SetRecord(0, opaqueBlack, image);
        SetRecord(1, secondOpaqueBlack, image);
        for (const std::uint32_t record : {0u, 1u}) {
            Keys[0] = record;
            Keys[1] = record;
            requireFault(RunDirectCode(device, TableCode, PointClamp, image), "sampler table entry with an opaque black border", name + " rejected S# " + std::to_string(record) + " of two with the same reason");
        }
        SetRecord(0, PointClamp, image);
        SetRecord(1, opaqueBlack, image);
        Keys[0] = 1;
        Keys[1] = 0;
    }
    const auto cut = Run(device, TableCutCode, 1, Lanes, 64);
    Require(cut.bindlessHeap || Holds(cut.samplerTable, opaqueBlack), "image table border: the EXEC-clear opaque-black S# was not included in the snapshot");
    Require(!Faulted(cut), "image table border: an opaque-black S# selected with EXEC clear faulted:\n" + cut.log);
    Require(std::all_of(cut.words.begin(), cut.words.end(), [](std::uint32_t word) { return word == 0xdeadbeefu; }), "image table border: the EXEC-clear shader wrote output");
    for (const std::uint32_t border : {0u, 2u}) {
        auto sampler = opaqueBlack;
        sampler[3] = border << 30u;
        const auto name = "image table border numeric class " + std::to_string(border);
        const auto direct = RunDirect(device, sampler, floatImage);
        Require(!Faulted(direct), name + ": the direct float-border control faulted");
        RequireRed(direct, 0, Lanes, [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[x]); }, name + " direct float texels");
        SetRecord(0, PointClamp, floatImage);
        SetRecord(1, PointClamp, Image(UintTexels.data(), Format32UInt));
        Keys[0] = 0;
        Keys[1] = 1;
        const auto inactiveImage = RunDirectCode(device, TableDirectSamplerCode, sampler, floatImage);
        Require(inactiveImage.bindlessHeap || inactiveImage.imageTableCount == 2u, name + ": the inactive integer T# was not included in the snapshot");
        Require(!Faulted(inactiveImage) && Group(inactiveImage, 0) == Group(direct, 0), name + ": an inactive integer T# poisoned the float-border pair:\n" + inactiveImage.log);
        Keys[0] = 1;
        Keys[1] = 0;
        const auto activeImage = RunDirectCode(device, TableDirectSamplerCode, sampler, floatImage);
        Require(activeImage.bindlessHeap == BindlessHeap(), name + ": the integer table T# did not use the requested image path");
        if (activeImage.bindlessHeap) {
            Require(!Faulted(activeImage), name + ": the bindless heap failed to pair the direct border S# with the integer T#:\n" + activeImage.log);
            RequireRed(activeImage, 0, Lanes, [](std::uint32_t x) { return UintTexels[x]; }, name + " heap direct S#/integer table T# texels");
        } else {
            requireFault(activeImage, "border color numeric class disagrees", name + " active integer T#");
        }
        Keys[0] = 0;
        const auto packedImage = Image(UintTexels.data(), Format11_11_10Float);
        const auto packedDirect = RunDirect(device, sampler, packedImage);
        Require(!Faulted(packedDirect), name + ": the direct 11_11_10 float control faulted");
        SetRecord(0, PointClamp, packedImage);
        const auto packedFloat = RunDirectCode(device, TableDirectSamplerCode, sampler, floatImage);
        Require(!Faulted(packedFloat), name + ": an 11_11_10 float table T#, sampled through a float view, was classed as an integer image:\n" + packedFloat.log);
        Require(Group(packedFloat, 0) == Group(packedDirect, 0), name + ": the 11_11_10 float table T# disagrees with its direct control");
        const auto uintImage = Image(UintTexels.data(), Format32UInt);
        const auto sintImage = Image(SintTexels.data(), Format32SInt);
        const auto directUint = RunDirect(device, PointClamp, uintImage);
        Require(!Faulted(directUint), name + ": the direct uint control faulted");
        RequireRed(directUint, 0, Lanes, [](std::uint32_t x) { return UintTexels[x]; }, name + " direct uint texels");
        auto borderTableCode = TableCode;
        borderTableCode[18] = 0x40000000u;
        auto borderTableSamplerCode = TableSamplerCode;
        borderTableSamplerCode[20] = 0x40000000u;
        const std::uint32_t expectedFloatBorder = border == 2u ? 0x3f800000u : 0u;
        const std::uint32_t expectedIntBorder = border == 2u ? 1u : 0u;
        SetRecord(0, PointClamp, floatImage);
        SetRecord(1, sampler, floatImage);
        SetRecord(2, sampler, uintImage);
        SetRecord(3, sampler, sintImage);
        for (const bool tableImage : {false, true}) {
            const auto pair = name + (tableImage ? " table T#/table S#" : " direct T#/table S#");
            Keys[0] = 0;
            Keys[1] = 1;
            const auto inactiveSampler = tableImage ? RunDirectCode(device, TableCode, PointClamp, floatImage) : RunDirectCode(device, TableSamplerCode, PointClamp, floatImage);
            Require(inactiveSampler.bindlessHeap || Holds(inactiveSampler.samplerTable, sampler), pair + ": the border S# was not included in the snapshot");
            Require(!Faulted(inactiveSampler) && Group(inactiveSampler, 0) == Group(direct, 0), pair + ": an inactive border S# changed the active pair:\n" + inactiveSampler.log);
            Keys[0] = 1;
            Keys[1] = 0;
            const auto activeFloatSampler = tableImage ? RunDirectCode(device, TableCode, PointClamp, floatImage) : RunDirectCode(device, TableSamplerCode, PointClamp, floatImage);
            Require(activeFloatSampler.bindlessHeap == (tableImage && BindlessHeap()), pair + ": the border table pair did not use the requested image path");
            if (activeFloatSampler.bindlessHeap && border == 2u) {
                requireFault(activeFloatSampler, "opaque white border needs texture-format-aware border conversion", pair + " single-channel float border");
                continue;
            }
            Require(!Faulted(activeFloatSampler) && Group(activeFloatSampler, 0) == Group(direct, 0), pair + " float: active border S# faulted or returned wrong texels:\n" + activeFloatSampler.log);
            const auto borderFloat = tableImage ? RunDirectCode(device, borderTableCode, PointClamp, floatImage) : RunDirectCode(device, borderTableSamplerCode, PointClamp, floatImage);
            Require(!Faulted(borderFloat), pair + " float border: faulted:\n" + borderFloat.log);
            RequireRed(borderFloat, 0, Lanes, [&](std::uint32_t) { return expectedFloatBorder; }, pair + " float border value");
            Keys[0] = 2;
            Keys[1] = 0;
            const auto activeUintSampler = tableImage ? RunDirectCode(device, TableCode, PointClamp, uintImage) : RunDirectCode(device, TableSamplerCode, PointClamp, uintImage);
            Require(!Faulted(activeUintSampler) && Group(activeUintSampler, 0) == Group(directUint, 0), pair + " uint: active border S# faulted or returned wrong texels:\n" + activeUintSampler.log);
            const auto borderUint = tableImage ? RunDirectCode(device, borderTableCode, PointClamp, uintImage) : RunDirectCode(device, borderTableSamplerCode, PointClamp, uintImage);
            Require(!Faulted(borderUint), pair + " uint border: faulted:\n" + borderUint.log);
            RequireRed(borderUint, 0, Lanes, [&](std::uint32_t) { return expectedIntBorder; }, pair + " uint border value");
            Keys[0] = 3;
            Keys[1] = 0;
            const auto borderSint = tableImage ? RunDirectCode(device, borderTableCode, PointClamp, sintImage) : RunDirectCode(device, borderTableSamplerCode, PointClamp, sintImage);
            Require(!Faulted(borderSint), pair + " sint border: faulted:\n" + borderSint.log);
            RequireRed(borderSint, 0, Lanes, [&](std::uint32_t) { return expectedIntBorder; }, pair + " sint border value");
        }
        Keys[0] = 1;
        Keys[1] = 2;
        Keys[2] = 3;
        const auto mixedBorder = Run(device, borderTableCode, 3, Lanes, 64);
        if (mixedBorder.bindlessHeap && border == 2u) {
            requireFault(mixedBorder, "opaque white border needs texture-format-aware border conversion", name + " mixed-class single-channel table border");
        } else {
            Require(!Faulted(mixedBorder), name + " mixed-class table border: faulted:\n" + mixedBorder.log);
            RequireRed(mixedBorder, 0, Lanes, [&](std::uint32_t) { return expectedFloatBorder; }, name + " mixed-class float border value");
            RequireRed(mixedBorder, 1, Lanes, [&](std::uint32_t) { return expectedIntBorder; }, name + " mixed-class uint border value");
            RequireRed(mixedBorder, 2, Lanes, [&](std::uint32_t) { return expectedIntBorder; }, name + " mixed-class sint border value");
        }
        Keys[2] = 0;
        SetRecord(0, PointClamp, floatImage);
        SetRecord(1, sampler, floatImage);
        const auto inactiveExec = Run(device, TableCutCode, 1, Lanes, 64);
        Require(inactiveExec.bindlessHeap || Holds(inactiveExec.samplerTable, sampler), name + ": the EXEC-clear border S# was not included in the snapshot");
        Require(!Faulted(inactiveExec) && std::all_of(inactiveExec.words.begin(), inactiveExec.words.end(), [](std::uint32_t word) { return word == 0xdeadbeefu; }), name + ": the EXEC-clear border S# faulted or wrote output:\n" + inactiveExec.log);
    }
}

std::array<std::uint32_t, 8> FillMipMarks(std::span<std::uint8_t> bytes, std::uint32_t texture, const std::string& what);

void RunMipmappedImageTableAnisoOverride(AgcDriver::VulkanDevice& device) {
    if (BindlessHeap()) return;
    auto sampler = PointClamp;
    sampler[0] |= 2u << 9u;
    sampler[2] |= (1u << 29u) | (2u << 20u) | (2u << 22u);

    Table = {};
    Keys = {};
    Srt = {};
    alignas(4096) static std::array<std::uint8_t, 65536> texels{};
    const auto image = FillMipMarks(texels, 0u, "image table mipmapped ANISO_OVERRIDE");
    alignas(256) auto directCode = DirectCode;
    std::ranges::replace(directCode, 0xf4080900u, 0xf40c0900u);
    std::ranges::replace(directCode, 0xf09c8f08u, 0xf09c0f08u);
    const auto direct = RunDirectCode(device, directCode, sampler, image);
    Require(!Faulted(direct), "image table mipmapped ANISO_OVERRIDE: the direct pair faulted:\n" + direct.log);
    const auto expected = Group(direct, 0);
    Require(std::ranges::any_of(expected, [](std::uint32_t word) { return word != 0u && word != 0xdeadbeefu; }),
        "image table mipmapped ANISO_OVERRIDE: the direct pair did not sample any marked texels");

    std::copy(image.begin(), image.end(), Table.begin() + 4);
    alignas(256) auto tableCode = TableDirectSamplerCode;
    std::ranges::replace(tableCode, 0xf4280902u, 0xf42c0902u);
    std::ranges::replace(tableCode, 0xf09c8f08u, 0xf09c0f08u);
    const auto table = RunDirectCode(device, tableCode, sampler, image);
    Require(!Faulted(table) && Group(table, 0) == expected,
        "image table mipmapped ANISO_OVERRIDE: the table image and direct sampler did not match the direct pair:\n" + table.log);

    auto singleLevel = image;
    singleLevel[5] &= ~(0xfu << 4u);
    std::copy(singleLevel.begin(), singleLevel.end(), Table.begin() + 4);
    const auto clamped = RunDirectCode(device, tableCode, sampler, image);
    Require(Faulted(clamped) && Zeros(clamped) && clamped.log.find("anisotropic ANISO_OVERRIDE needs dynamic texture mip-level pairing") != std::string::npos,
        "image table mipmapped ANISO_OVERRIDE: MAX_MIP clamped the image to one level but the table pair was not refused:\n" + clamped.log);
}

void RunImplicitTableSamples(AgcDriver::VulkanDevice& device) {
    auto sampler = PointClamp;
    sampler[1] = 0xfffu << 12u;
    sampler[2] |= 1u << 26u;

    Table = {};
    Keys = {};
    Srt = {};
    alignas(4096) static std::array<std::uint8_t, 65536> texels{};
    const auto image = FillMipMarks(texels, 0u, "image table implicit LOD");
    const auto wide = [](auto code, std::uint32_t instruction) {
        std::ranges::replace(code, 0x3c800000u, 0x3e000000u);
        std::ranges::replace(code, 0xf4080900u, 0xf40c0900u);
        std::ranges::replace(code, 0xf4280902u, 0xf42c0902u);
        std::ranges::replace(code, 0xf09c8f08u, instruction);
        return code;
    };
    constexpr std::uint32_t LevelZero = 0xf09c0f08u;
    constexpr std::uint32_t Implicit = 0xf0800f08u;
    alignas(256) const auto directLevelZero = wide(DirectCode, LevelZero);
    alignas(256) const auto directImplicit = wide(DirectCode, Implicit);
    alignas(256) const auto tableImage = wide(TableDirectSamplerCode, Implicit);
    alignas(256) const auto tableSampler = wide(TableSamplerCode, Implicit);
    const auto levelZero = RunDirectCode(device, directLevelZero, sampler, image);
    Require(!Faulted(levelZero), "image table implicit LOD: the direct level-zero pair faulted:\n" + levelZero.log);
    const auto expected = Group(levelZero, 0);
    const auto direct = RunDirectCode(device, directImplicit, sampler, image);
    Require(!Faulted(direct), "image table implicit LOD: the direct pair faulted:\n" + direct.log);
    if (TargetHasCapability(device.Target(), spv::CapabilityComputeDerivativeGroupLinearKHR)) {
        Require(Group(direct, 0) != expected, "image table implicit LOD: the direct pair did not leave level zero, so the coordinates do not tell the levels apart");
    }

    std::copy(image.begin(), image.end(), Table.begin() + 4);
    const auto fromImageTable = RunDirectCode(device, tableImage, sampler, image);
    Require(!Faulted(fromImageTable) && Group(fromImageTable, 0) == expected, "image table implicit LOD: a table image did not sample level zero:\n" + fromImageTable.log);

    Table = {};
    std::copy(sampler.begin(), sampler.end(), Table.begin());
    const auto fromSamplerTable = RunDirectCode(device, tableSampler, sampler, image);
    Require(!Faulted(fromSamplerTable) && Group(fromSamplerTable, 0) == expected, "image table implicit LOD: a table sampler did not sample level zero:\n" + fromSamplerTable.log);
}

void RunAnisoOverrideTests(AgcDriver::VulkanDevice& device) {
    RunMipmappedImageTableAnisoOverride(device);
    constexpr std::uint32_t overrideBit = 1u << 29u;
    constexpr std::uint32_t anisoFilters = (2u << 20u) | (2u << 22u);
    Fill();
    Table = {};
    Keys = {};
    Srt = {};
    const auto image = Image(FloatTexels.data(), Format32Float);
    const auto control = RunDirect(device, PointClamp, image);
    const auto requireFault = [](const Outcome& outcome, const std::string& what) {
        Require(Faulted(outcome) && outcome.log.find("anisotropic ANISO_OVERRIDE needs dynamic texture mip-level pairing") != std::string::npos, what + " did not report its entry rejection:\n" + outcome.log);
        Require(Zeros(outcome), what + " returned values other than zero or the untouched sentinel");
    };
    for (const auto filters : {overrideBit, anisoFilters, overrideBit | anisoFilters}) {
        auto sampler = PointClamp;
        sampler[0] |= 2u << 9u;
        sampler[2] |= filters;
        const bool rejected = filters == (overrideBit | anisoFilters);
        const auto direct = RunDirect(device, sampler, image);
        Require(!Faulted(direct) && Group(direct, 0) == Group(control, 0), "image table ANISO_OVERRIDE: a direct pair changed its texels");
        SetRecord(0, PointClamp, image);
        SetRecord(1, sampler, image);
        Keys[0] = 0;
        Keys[1] = 1;
        const auto tableImage = RunDirectCode(device, TableDirectSamplerCode, sampler, image);
        if (rejected) requireFault(tableImage, "image table ANISO_OVERRIDE table T#/direct S#");
        else Require(!Faulted(tableImage) && Group(tableImage, 0) == Group(direct, 0), "image table ANISO_OVERRIDE: an unaffected direct sampler changed its table result");
        for (const bool tableImages : {false, true}) {
            const auto pair = std::string("image table ANISO_OVERRIDE ") + (tableImages ? "table T#/table S#" : "direct T#/table S#");
            Keys[0] = 0;
            Keys[1] = 1;
            const auto inactive = tableImages ? RunDirectCode(device, TableCode, PointClamp, image) : RunDirectCode(device, TableSamplerCode, PointClamp, image);
            Require(inactive.bindlessHeap || Holds(inactive.samplerTable, sampler), pair + ": the inactive sampler was not captured");
            Require(!Faulted(inactive) && Group(inactive, 0) == Group(control, 0), pair + ": the inactive entry changed the selected texels");
            Keys[0] = 1;
            Keys[1] = 0;
            const auto active = tableImages ? RunDirectCode(device, TableCode, PointClamp, image) : RunDirectCode(device, TableSamplerCode, PointClamp, image);
            if (rejected) requireFault(active, pair);
            else Require(!Faulted(active) && Group(active, 0) == Group(direct, 0), pair + ": an unaffected sampler changed its texels");
        }
        if (rejected) {
            alignas(256) std::array<std::uint32_t, TableDirectSamplerCode.size() + 2u> cutCode{};
            std::copy_n(TableDirectSamplerCode.begin(), 21u, cutCode.begin());
            cutCode[21] = 0x7da400ffu;
            cutCode[22] = 0x00001000u;
            std::copy(TableDirectSamplerCode.begin() + 21u, TableDirectSamplerCode.end(), cutCode.begin() + 23u);
            const auto cut = RunDirectCode(device, cutCode, sampler, image);
            Require((cut.bindlessHeap || cut.imageTableCount == 1u) && !Faulted(cut), "image table ANISO_OVERRIDE: an EXEC-clear table T#/direct S# access faulted");
            Require(std::all_of(cut.words.begin(), cut.words.end(), [](std::uint32_t word) { return word == 0xdeadbeefu; }), "image table ANISO_OVERRIDE: EXEC-clear sampling wrote output");
        }
    }
}

void RunTests(AgcDriver::VulkanDevice& device) {
    Fill();
    const auto floatImage = Image(FloatTexels.data(), Format32Float);
    const auto uintImage = Image(UintTexels.data(), Format32UInt);
    const auto sintImage = Image(SintTexels.data(), Format32SInt);
    SetClassRecords();

    Keys = {};
    for (std::uint32_t group = 0; group < 6; ++group) Keys[group] = group;
    const auto classes = Run(device, TableCode, 6, Lanes, 64);
    Require(!Faulted(classes), "image table: valid entries faulted:\n" + classes.log);
    Require(classes.bindlessHeap || classes.imageTableCount == 3u, "image table: the table binding does not hold one element per distinct T# (" + std::to_string(classes.imageTableCount) + ")");

    const auto adjustedCode = [] {
        constexpr std::size_t sample = 19u;
        static_assert(TableCode[sample] == 0xf09c8f08u);
        std::array<std::uint32_t, TableCode.size() + 2u> code{};
        std::copy_n(TableCode.begin(), sample, code.begin());
        code[sample] = 0x8823ff23u;
        code[sample + 1u] = 0x1000u;
        std::copy(TableCode.begin() + sample, TableCode.end(), code.begin() + sample + 2u);
        code[sample + 2u] = 0xf0808f09u;
        return code;
    }();
    const auto adjusted = Run(device, adjustedCode, 6, Lanes, 64);
    Require(!Faulted(adjusted), "adjusted sampler table: a valid record faulted:\n" + adjusted.log);
    Require(adjusted.words == classes.words, "adjusted sampler table: the reference texels changed");

    const auto invariantPhiCode = [] {
        std::array<std::uint32_t, 39> code{};
        std::copy_n(TableCode.begin(), 19, code.begin());
        code[19] = 0xbea80380u;
        std::copy_n(TableCode.begin() + 19, 8, code.begin() + 20);
        const std::array<std::uint32_t, 11> tail{0xbf068028u, 0xbf850003u, 0xf42c0802u, 0x24000000u, 0xbf820002u, 0xf42c0802u, 0x24000000u, 0x80288128u, 0xbf0a8228u, 0xbf85ffeeu, 0xbf810000u};
        std::copy(tail.begin(), tail.end(), code.begin() + 28);
        return code;
    }();
    const auto controlPhiCode = [&] {
        std::array<std::uint32_t, 32> code{};
        std::copy_n(invariantPhiCode.begin(), 28, code.begin());
        const std::array<std::uint32_t, 4> tail{0x80288128u, 0xbf0a8228u, 0xbf85fff5u, 0xbf810000u};
        std::copy(tail.begin(), tail.end(), code.begin() + 28);
        return code;
    }();
    const auto controlPhi = Run(device, controlPhiCode, 6, Lanes, 64);
    const auto invariantPhi = Run(device, invariantPhiCode, 6, Lanes, 64);
    Require(!Faulted(invariantPhi) && !Faulted(controlPhi), "image table: invariant descriptor Phis faulted");
    Require(invariantPhi.imageTableCount == classes.imageTableCount, "image table: invariant descriptor Phis changed the distinct table elements");
    Require(invariantPhi.words == controlPhi.words, "image table: invariant descriptor Phis changed GPU sample results");
    for (std::uint32_t group = 0; group < 6; ++group) {
        if (group == 4u) continue;
        const auto* words = Table.data() + group * (Stride / 4u);
        const auto control = RunDirect(device, {words[0], words[1], words[2], words[3]}, {words[4], words[5], words[6], words[7]});
        Require(Group(classes, group) == Group(control, 0), "image table: record " + std::to_string(group) + " differs from the direct binding of the same words");
    }
    RequireRed(classes, 0, Lanes, [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[x]); }, "float texels");
    RequireRed(classes, 1, Lanes, [](std::uint32_t x) { return UintTexels[x]; }, "uint texels");
    RequireRed(classes, 2, Lanes, [](std::uint32_t x) { return static_cast<std::uint32_t>(SintTexels[x]); }, "sint texels");
    RequireRed(classes, 4, Lanes, [](std::uint32_t x) { return UintTexels[x]; }, "uint texels through a linear sampler");
    for (tableLowBits = 1u; tableLowBits < 4u; ++tableLowBits) {
        const auto with = "image table: a table V# with a base " + std::to_string(tableLowBits) + " bytes past a dword";
        const auto unaligned = Run(device, TableCode, 6, Lanes, 64);
        Require(!Faulted(unaligned), with + " faulted:\n" + unaligned.log);
        Require(unaligned.words == classes.words, with + " was not read from the dword below");
    }
    tableLowBits = 0u;

    Keys[0] = 6;
    Keys[1] = 1000;
    Keys[2] = 0x10000000u;
    const auto zeros = Run(device, TableCode, 3, Lanes, 64);
    Require(!Faulted(zeros), "image table: a null entry or an out-of-range key faulted:\n" + zeros.log);
    for (std::size_t index = 0; index < 2 * Lanes * 4; ++index) {
        Require(zeros.words[index] == 0u, "image table: a null entry or an out-of-range key did not sample zeros (word " + std::to_string(index) + " is " + Hex(zeros.words[index]) + ")");
    }
    Require(Group(zeros, 2) == Group(classes, 0), "image table: a key that wraps onto record 0 did not sample record 0");
    Require(zeros.artifactId == classes.artifactId && zeros.variantId == classes.variantId, "image table: other keys changed the module");

    Keys[0] = 0x05555556u;
    const auto wrapped = Run(device, TableCode, 1, Lanes, 64);
    RequireSnapshotFault(wrapped, "outside the snapshot", "image table: a mid-record key did not fault as outside the snapshot");

    Keys = {};
    const auto unused = Run(device, TableCode, 1, Lanes, 64);
    Require(!Faulted(unused) && Group(unused, 0) == Group(classes, 0), "image table: an unreferenced invalid entry changed the result");
    Require(unused.bindlessHeap || unused.imageTableCount == 1u, "image table: a narrowed table bound records its keys cannot select");
    Keys[0] = 7;
    const auto cut = Run(device, TableCutCode, 1, Lanes, 64);
    Require(!Faulted(cut), "image table: an invalid entry selected with EXEC clear faulted:\n" + cut.log);
    const auto selected = Run(device, TableCode, 1, Lanes, 64);
    const auto tableAddress = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Table.data())) + 7u * Stride + 16u;
    char address[32];
    std::snprintf(address, sizeof(address), "0x%llx", static_cast<unsigned long long>(tableAddress));
    Require(Faulted(selected) && selected.log.find("not an image") != std::string::npos && selected.log.find(address) != std::string::npos && selected.log.find("00001234") != std::string::npos, "image table: an invalid entry selected with EXEC set did not report its address, words and reason:\n" + selected.log);
    Require(Zeros(selected), "image table: a faulting access did not sample zeros");

    void* reserved = nullptr;
#ifdef _WIN32
    reserved = VirtualAlloc(nullptr, 65536, MEM_RESERVE, PAGE_NOACCESS);
#else
    reserved = mmap(nullptr, 65536, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (reserved == MAP_FAILED) reserved = nullptr;
#endif
    Require(reserved != nullptr, "cannot reserve an inaccessible range");
    const auto unmappedImage = Image(reserved, Format32Float);
    SetRecord(8, PointClamp, unmappedImage);
    Keys[0] = 0;
    const auto unmappedUnused = Run(device, TableCode, 1, Lanes, 64);
    Require(!Faulted(unmappedUnused) && Group(unmappedUnused, 0) == Group(classes, 0), "image table: an unreferenced unmapped entry changed the result:\n" + unmappedUnused.log);
    Keys[0] = 8;
    const auto unmappedUsed = Run(device, TableCode, 1, Lanes, 64);
    Require(Faulted(unmappedUsed) && unmappedUsed.log.find("rejected by the driver") != std::string::npos && unmappedUsed.log.find("is not mapped") != std::string::npos && Zeros(unmappedUsed), "image table: an entry whose surface is not mapped was bound instead of faulting when selected:\n" + unmappedUsed.log);
    SetRecord(8, PointClamp, floatImage);
#ifdef _WIN32
    VirtualFree(reserved, 0, MEM_RELEASE);
#else
    munmap(reserved, 65536);
#endif

    void* tail = nullptr;
#ifdef _WIN32
    tail = VirtualAlloc(nullptr, 131072, MEM_RESERVE, PAGE_NOACCESS);
    Require(tail == nullptr || VirtualAlloc(static_cast<std::byte*>(tail) + 65536, 65536, MEM_COMMIT, PAGE_READWRITE) != nullptr, "cannot commit the second half of a reserved range");
#else
    tail = mmap(nullptr, 131072, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (tail == MAP_FAILED) tail = nullptr;
    Require(tail == nullptr || mprotect(static_cast<std::byte*>(tail) + 65536, 65536, PROT_READ | PROT_WRITE) == 0, "cannot commit the second half of a reserved range");
#endif
    Require(tail != nullptr, "cannot reserve a range with an inaccessible first half");
    auto baseUnmappedImage = Image(tail, Format32Float);
    baseUnmappedImage[2] = (baseUnmappedImage[2] & ~(0x3fffu << 14u)) | (511u << 14u);
    SetRecord(8, PointClamp, baseUnmappedImage);
    Keys[0] = 0;
    const auto baseUnmappedUnused = Run(device, TableCode, 1, Lanes, 64);
    Require(!Faulted(baseUnmappedUnused) && Group(baseUnmappedUnused, 0) == Group(classes, 0), "image table: an unreferenced entry whose base address is not mapped changed the result:\n" + baseUnmappedUnused.log);
    Keys[0] = 8;
    const auto baseUnmappedUsed = Run(device, TableCode, 1, Lanes, 64);
    Require(Faulted(baseUnmappedUsed) && baseUnmappedUsed.log.find("rejected by the driver") != std::string::npos && baseUnmappedUsed.log.find("is not mapped at its base address") != std::string::npos && Zeros(baseUnmappedUsed), "image table: an entry whose base address is not mapped, with a mapped page later in its surface, was bound instead of faulting when selected:\n" + baseUnmappedUsed.log);
    SetRecord(8, PointClamp, floatImage);
#ifdef _WIN32
    VirtualFree(tail, 0, MEM_RELEASE);
#else
    munmap(tail, 131072);
#endif

    const auto srgbImage = Image(UintTexels.data(), Format8_8Srgb);
    SetRecord(9, PointClamp, srgbImage);
    Keys[0] = 0;
    const auto srgbUnused = Run(device, TableCode, 1, Lanes, 64);
    Require(!Faulted(srgbUnused) && Group(srgbUnused, 0) == Group(classes, 0), "image table: an unreferenced 8_8_SRGB entry changed the result:\n" + srgbUnused.log);
    Keys[0] = 9;
    const auto srgbUsed = Run(device, TableCode, 1, Lanes, 64);
    Require(Faulted(srgbUsed) && srgbUsed.log.find("sRGB decode") != std::string::npos, "image table: an 8_8_SRGB entry sampled with shader decode did not fault as sRGB decode:\n" + srgbUsed.log);
    Require(Zeros(srgbUsed), "image table: a sampled 8_8_SRGB entry decoded in the shader did not sample zeros");
    std::string refusal;
    try {
        static_cast<void>(RunDirect(device, PointClamp, srgbImage));
    } catch (const std::exception& error) {
        refusal = error.what();
    }
    Require(refusal.find("samples or gathers an sRGB image the device cannot sample") != std::string::npos, "image table: the direct binding of the 8_8_SRGB entry was not refused: " + refusal);
    SetRecord(9, PointClamp, floatImage);

    Keys[0] = 0;
    const auto before = Run(device, TableCode, 1, Lanes, 64);
    SetRecord(0, PointClamp, Image(OtherFloatTexels.data(), Format32Float));
    const auto after = Run(device, TableCode, 1, Lanes, 64);
    Require(after.variantId == before.variantId && after.artifactId == before.artifactId, "image table: other table contents specialized another module");
    RequireRed(after, 0, Lanes, [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(OtherFloatTexels[x]); }, "changed table contents");
    OtherFloatTexels[5] = 1234.5f;
    const auto texels = Run(device, TableCode, 1, Lanes, 64);
    RequireRed(texels, 0, Lanes, [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(OtherFloatTexels[x]); }, "changed texels");
    SetRecord(0, PointClamp, floatImage);

    std::copy(LinearWrap.begin(), LinearWrap.end(), Srt.begin() + 12);
    Keys[0] = 2;
    Keys[1] = 0;
    Keys[2] = 1;
    const auto integerLinear = Run(device, TableDirectSamplerCode, 3, Lanes, 64);
    Require(!Faulted(integerLinear), "image table: a direct sampler with a table T# faulted:\n" + integerLinear.log);
    const auto sintControl = RunDirect(device, LinearWrap, sintImage);
    const auto floatControl = RunDirect(device, LinearWrap, floatImage);
    const auto uintControl = RunDirect(device, LinearWrap, uintImage);
    Require(DirectSamplerCopy(floatControl, false) && DirectSamplerCopy(uintControl, true) && DirectSamplerCopy(sintControl, true), "image table: the direct bindings under a linear S# changed their sampler copies");
    Require(Group(integerLinear, 0) == Group(sintControl, 0) && Group(integerLinear, 1) == Group(floatControl, 0), "image table: an entry under a linear direct S# differs from the direct binding");
    RequireRed(integerLinear, 0, Lanes, [](std::uint32_t x) { return static_cast<std::uint32_t>(SintTexels[x]); }, "sint texels through a linear direct sampler");
    RequireRed(integerLinear, 2, Lanes, [](std::uint32_t x) { return UintTexels[x]; }, "uint texels through a linear direct sampler");

    Keys = {};
    Keys[0] = 1;
    const auto uintLinear = Run(device, TableDirectSamplerCode, 2, Lanes, 64);
    Require(!Faulted(uintLinear), "image table: a direct sampler with float and uint table T#s faulted:\n" + uintLinear.log);
    Require(uintLinear.bindlessHeap || (Holds(uintLinear.samplers, LinearWrap) && Holds(uintLinear.samplers, PointWrap)), "image table: a linear direct S# with float and uint table T#s has no point-filtered copy");
    Require(Group(uintLinear, 1) == Group(floatControl, 0), "image table: a float entry under a linear direct S# differs from the direct binding");
    RequireRed(uintLinear, 0, Lanes, [](std::uint32_t x) { return UintTexels[x]; }, "uint texels beside float texels through a linear direct sampler");

    Keys[0] = 4;
    const auto uintTable = Run(device, TableCode, 1, Lanes, 64);
    Require(!Faulted(uintTable), "image table: a table S# with float and uint table T#s faulted:\n" + uintTable.log);
    Require(uintTable.bindlessHeap || TablePointCopy(uintTable, LinearWrap, PointWrap), "image table: a linear table S# has no point-filtered copy");
    RequireRed(uintTable, 0, Lanes, [](std::uint32_t x) { return UintTexels[x]; }, "uint texels through a linear table sampler");

    std::copy(uintImage.begin(), uintImage.end(), Srt.begin() + 16);
    Keys[0] = 4;
    Keys[1] = 1;
    const auto tableSampler = Run(device, TableSamplerCode, 2, Lanes, 64);
    Require(!Faulted(tableSampler), "image table: a table sampler with a direct T# faulted:\n" + tableSampler.log);
    Require(TablePointCopy(tableSampler, LinearWrap, PointWrap), "image table: a linear table S# with a direct uint T# has no point-filtered copy");
    RequireRed(tableSampler, 0, Lanes, [](std::uint32_t x) { return UintTexels[x]; }, "direct uint texels through a linear table sampler");
    RequireRed(tableSampler, 1, Lanes, [](std::uint32_t x) { return UintTexels[x]; }, "direct uint texels through a point table sampler");

    RunWaveKeys(device, TableWave32Code, "image table");

    Keys = {};
    const auto aliased = Run(device, TableCode, 1, Lanes, 64, true);
    RequireSnapshotFault(aliased, "is written by its own dispatch", "image table: a dispatch storing into its own table did not fault on use");
    SetClassRecords();
    if (BindlessHeap()) return;
    Keys = {};
    const auto plain = Run(device, TableCode, 1, Lanes, 64);
    Require(!Faulted(plain), "image table: the record before a wide table run faulted:\n" + plain.log);
    std::fill(WideTable.begin(), WideTable.end(), 0u);
    std::copy(Table.begin(), Table.end(), WideTable.begin());
    const auto beside = RunWide(device, TableCode, 1, 32u);
    Require(!Faulted(beside), "image table: a dispatch storing into records no key of it selects faulted:\n" + beside.log);
    Require(Group(beside, 0) == Group(plain, 0), "image table: a record beside a store into other records of its table differs from the run without the store");
    std::copy(Table.begin(), Table.end(), WideTable.begin());
    const auto over = RunWide(device, TableCode, 1, 0u);
    Require(Faulted(over) && over.log.find("is written by its own dispatch") != std::string::npos, "image table: a store over the selected record of a wide table did not fault:\n" + over.log);
}

void RunOutsideSamplerTests(AgcDriver::VulkanDevice& device) {
    Fill();
    const auto image = Image(FloatTexels.data(), Format32Float);
    SetRecord(0, PointClamp, image);
    SetRecord(1, PointClamp, image);
    alignas(256) static std::array<std::uint32_t, 8> samplers{};
    std::fill(samplers.begin(), samplers.end(), 0xffffffffu);
    std::copy(PointClamp.begin(), PointClamp.end(), samplers.begin());
    Keys = {};
    Keys[0] = 0u;
    Keys[1] = 1u;
    const auto table = Buffer(Table.data(), static_cast<std::uint32_t>(sizeof(Table)));
    const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
    const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    const auto samplerTable = Buffer(samplers.data(), 16u);
    std::copy(table.begin(), table.end(), Srt.begin());
    std::copy(keys.begin(), keys.end(), Srt.begin() + 4);
    std::copy(output.begin(), output.end(), Srt.begin() + 8);
    std::copy(samplerTable.begin(), samplerTable.end(), Srt.begin() + 16);
    const std::span<const std::uint32_t> span(TableSeparateSamplerCode);
    const std::array<ShaderRecompiler::MemoryRegion, 5> memory{{
        {reinterpret_cast<std::uintptr_t>(span.data()), std::as_bytes(span)},
        {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
        {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
        {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
        {reinterpret_cast<std::uintptr_t>(samplers.data()), std::as_bytes(std::span(samplers))},
    }};
    const auto outside = Execute(device, span, Srt.data(), memory, 2u, Lanes, 64u);
    Require(!Faulted(outside) && outside.log.find("BDA access failed") == std::string::npos, "image table: an S# read past its sampler buffer faulted:\n" + outside.log);
    Require(!BindlessHeap() || outside.bindlessHeap, "image table: a table T# with a separate sampler table did not use the bindless heap");
    Keys = {};
    const auto inRange = RunDirectCode(device, TableDirectSamplerCode, PointClamp, image);
    Require(!Faulted(inRange), "image table: the in-range sampler control faulted:\n" + inRange.log);
    Require(Group(outside, 0) == Group(inRange, 0), "image table: an S# inside its sampler buffer differs from the direct binding of the same words");
    const auto zero = RunDirectCode(device, TableDirectSamplerCode, std::array<std::uint32_t, 4>{}, image);
    Require(!Faulted(zero), "image table: the zero sampler control faulted:\n" + zero.log);
    Require(std::any_of(zero.words.begin(), zero.words.end(), [](std::uint32_t word) { return word != 0u && word != 0xdeadbeefu; }), "image table: the zero sampler control sampled nothing");
    Require(Group(outside, 1) == Group(zero, 0), "image table: an S# read past its sampler buffer did not sample with the zero S#");
    SetClassRecords();
    std::puts("image table: an S# read past its sampler buffer samples with the zero S#");
}

void RunReadTests(AgcDriver::VulkanDevice& device) {
    SetClassRecords();
    Keys = {};
    const std::array<std::uint32_t, 5> keys{0u, 1u, 2u, 3u, 6u};
    std::copy(keys.begin(), keys.end(), Keys.begin());
    const auto reads = Run(device, ReadTableCode, 5, Lanes, 64);
    Require(!Faulted(reads), "image table read: valid entries faulted:\n" + reads.log);
    for (std::uint32_t group = 0; group < 4; ++group) {
        const auto* words = Table.data() + keys[group] * (Stride / 4u);
        const auto control = RunDirectCode(device, ReadDirectCode, PointClamp, std::span<const std::uint32_t>(words + 4, 4));
        Require(Group(reads, group) == Group(control, 0), "image table read: record " + std::to_string(keys[group]) + " differs from the direct binding of the same words");
    }
    RequireRed(reads, 0, Lanes, [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[x]); }, "image table read: float texels");
    RequireRed(reads, 1, Lanes, [](std::uint32_t x) { return UintTexels[x]; }, "image table read: uint texels");
    RequireRed(reads, 2, Lanes, [](std::uint32_t x) { return static_cast<std::uint32_t>(SintTexels[x]); }, "image table read: sint texels");
    const auto nullGroup = Group(reads, 4);
    Require(std::all_of(nullGroup.begin(), nullGroup.end(), [](std::uint32_t word) { return word == 0u; }), "image table read: a null entry did not read zeros");

    Keys[0] = 7;
    const auto cut = Run(device, ReadTableCutCode, 1, Lanes, 64);
    Require(!Faulted(cut), "image table read: an invalid entry read with EXEC clear faulted:\n" + cut.log);
    const auto selected = Run(device, ReadTableCode, 1, Lanes, 64);
    Require(Faulted(selected) && selected.log.find("not an image") != std::string::npos && selected.log.find("00001234") != std::string::npos, "image table read: an invalid entry read with EXEC set did not report its words and reason:\n" + selected.log);

    Keys = {};
    Keys[1] = 1u;
    const auto halves = Run(device, ReadTableD16Code, 2, Lanes, 64);
    Require(!Faulted(halves), "image table d16 read: valid entries faulted:\n" + halves.log);
    for (std::uint32_t group = 0; group < 2; ++group) {
        const auto* words = Table.data() + group * (Stride / 4u);
        const auto control = RunDirectCode(device, ReadDirectD16Code, PointClamp, std::span<const std::uint32_t>(words + 4, 4));
        Require(Group(halves, group) == Group(control, 0), "image table d16 read: record " + std::to_string(group) + " differs from the direct binding of the same words");
    }
    RequireRed(halves, 0, Lanes, [](std::uint32_t x) { return Half(FloatTexels[x]); }, "image table d16 read: float texels");
    RequireRed(halves, 1, Lanes, [](std::uint32_t x) { return UintTexels[x] & 0xffffu; }, "image table d16 read: uint texels");

    RunWaveKeys(device, ReadTableWave32Code, "image table read");
}

void RequireIterations(const Outcome& outcome, std::span<const std::uint32_t> records, const std::string& what) {
    Require(!Faulted(outcome) && (outcome.bindlessHeap || outcome.imageTableCount != 0u), what + ": the loop did not read through the table:\n" + outcome.log);
    for (std::uint32_t iteration = 0; iteration < records.size(); ++iteration) {
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            const auto* texel = Output.data() + (iteration * Lanes + lane) * 4u;
            const auto record = records[iteration];
            const auto expected = record == 0u ? std::bit_cast<std::uint32_t>(FloatTexels[lane]) : record == 1u ? UintTexels[lane] : record == 2u ? static_cast<std::uint32_t>(SintTexels[lane]) : 0u;
            Require(texel[0] == expected && (record != 6u || std::all_of(texel, texel + 4, [](std::uint32_t word) { return word == 0u; })), what + ": iteration " + std::to_string(iteration) + " read " + Hex(texel[0]) + " at lane " + std::to_string(lane) + ", expected record " + std::to_string(record) + "'s " + Hex(expected));
        }
    }
}

void RunLoopKeyTests(AgcDriver::VulkanDevice& device) {
    SetClassRecords();
    Keys = {};
    const std::array<std::uint32_t, 3> counted{0u, 1u, 2u};
    RequireIterations(Run(device, ReadTableCounterLoopCode, 1, Lanes, 64), counted, "image table loop counter key");
    Keys[0] = 0x45u;
    const std::array<std::uint32_t, 3> setBits{0u, 2u, 6u};
    RequireIterations(Run(device, ReadTableSetBitLoopCode, 1, Lanes, 64), setBits, "image table set-bit key");
    Keys[0] = 0x6u;
    const std::array<std::uint32_t, 2> otherBits{1u, 2u};
    RequireIterations(Run(device, ReadTableSetBitLoopCode, 1, Lanes, 64), otherBits, "image table set-bit key after the mask changed");
}

void RunGuardedTableTests(AgcDriver::VulkanDevice& device) {
    Keys = {};
    const auto image = Image(FloatTexels.data(), Format32Float);
    for (std::uint32_t record = 0; record < Records; ++record) SetRecord(record, PointClamp, image);
    const auto pointer = reinterpret_cast<std::uintptr_t>(&Srt[30]);
    Srt[28] = static_cast<std::uint32_t>(pointer);
    Srt[29] = static_cast<std::uint32_t>(pointer >> 32u);
    Srt[30] = 0x12345678u;
    const auto mapped = Run(device, GuardedTableCode, 1, Lanes, 64);
    Require((mapped.bindlessHeap || mapped.imageTableCount != 0u) && mapped.imageTableFaults == 0u && mapped.poisonedSrtReads == 0u && mapped.cacheable && mapped.log.find("BDA access failed") == std::string::npos, "image table guard: a mapped nested read faulted or left the caches:\n" + mapped.log);
    RequireRed(mapped, 0, Lanes, [](std::uint32_t) { return 0x12345678u; }, "image table guard: mapped nested payload");
    Srt[28] = 0u;
    Srt[29] = 0u;
    const auto poisoned = Run(device, GuardedTableCode, 1, Lanes, 64);
    Require((poisoned.bindlessHeap || poisoned.imageTableCount != 0u) && poisoned.imageTableFaults == 0u && poisoned.poisonedSrtReads == 1u && !poisoned.cacheable, "image table guard: a poisoned nested read was not captured or stayed cacheable");
    Require(poisoned.artifactId == mapped.artifactId && poisoned.variantId == mapped.variantId, "image table guard: a poisoned nested read changed the pipeline");
    Require(poisoned.log.find("BDA access failed") != std::string::npos && poisoned.log.find("address=0x0 instruction=0x24 bytes=4") != std::string::npos, "image table guard: a valid table suppressed the nested read's completion fault:\n" + poisoned.log);
    SetClassRecords();
}

void RunSelectedRecordTests(AgcDriver::VulkanDevice& device) {
    Fill();
    SetClassRecords();
    Keys = {};
    Srt[24] = 12u;
    Outcome first;
    for (const auto record : {2u, 0u, 1u}) {
        Keys[3] = record;
        const auto selected = Run(device, SelectedTableCode, 1, Lanes, 64);
        Require(!Faulted(selected) && (selected.bindlessHeap || selected.imageTableCount == 1u), "image table selected record: record " + std::to_string(record) + " faulted or bound other entries:\n" + selected.log);
        const auto* words = Table.data() + record * (Stride / 4u);
        const auto control = RunDirect(device, {words[0], words[1], words[2], words[3]}, {words[4], words[5], words[6], words[7]});
        Require(Group(selected, 0) == Group(control, 0), "image table selected record: record " + std::to_string(record) + " differs from the direct binding of the same words");
        if (record == 2u) first = selected;
        Require(selected.artifactId == first.artifactId && selected.variantId == first.variantId, "image table selected record: another key changed the module");
    }

    Keys[3] = 1000u;
    const auto beyond = Run(device, SelectedTableCode, 1, Lanes, 64);
    Require(!Faulted(beyond) && Zeros(beyond), "image table selected record: a key past the table faulted or did not sample zeros:\n" + beyond.log);

    Keys[3] = 7u;
    const auto cut = Run(device, SelectedTableCutCode, 1, Lanes, 64);
    Require(!Faulted(cut), "image table selected record: an invalid record selected with EXEC clear faulted:\n" + cut.log);
    const auto invalid = Run(device, SelectedTableCode, 1, Lanes, 64);
    const auto tableAddress = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Table.data())) + 7u * Stride + 16u;
    char address[32];
    std::snprintf(address, sizeof(address), "0x%llx", static_cast<unsigned long long>(tableAddress));
    Require(Faulted(invalid) && invalid.log.find("not an image") != std::string::npos && invalid.log.find(address) != std::string::npos && invalid.log.find("00001234") != std::string::npos && Zeros(invalid), "image table selected record: an invalid record selected with EXEC set did not report its address, words and reason:\n" + invalid.log);

    Keys[3] = 0u;
    const auto aliased = Run(device, SelectedTableCode, 1, Lanes, 64, true);
    RequireSnapshotFault(aliased, "is written by its own dispatch", "image table selected record: a dispatch storing over its selected record did not fault on use");
    SetClassRecords();
    Srt[24] = 0u;
}

template <std::size_t TableWords, std::size_t DirectWords>
void RequireModeEntry(AgcDriver::VulkanDevice& device, const std::array<std::uint32_t, TableWords>& tableCode, const std::array<std::uint32_t, DirectWords>& directCode, std::uint32_t record, std::span<const std::uint32_t> image, const std::string& what) {
    Keys = {};
    Keys[0] = record;
    const auto table = Run(device, tableCode, 1, Lanes, 64);
    std::string refusal;
    Outcome control;
    try {
        control = RunDirectCode(device, directCode, PointClamp, image);
    } catch (const std::exception& error) {
        refusal = error.what();
    }
    if (!refusal.empty()) {
        Require(Faulted(table) && Zeros(table), what + ": the direct binding was refused (" + refusal + ") but the table entry did not fault:\n" + table.log);
        std::printf("%s: refused directly and faulted through the table: %s\n", what.c_str(), refusal.c_str());
        return;
    }
    Require(!Faulted(table), what + ": the table entry faulted:\n" + table.log);
    Require(Group(table, 0) == Group(control, 0), what + ": the table entry differs from the direct binding of the same words");
}

void RunModeTests(AgcDriver::VulkanDevice& device) {
    const auto rgb = Image(UintTexels.data(), Format11_11_10UInt);
    const auto depthBase = (reinterpret_cast<std::uintptr_t>(DepthStorage.data()) + 0xffffu) & ~std::uintptr_t{0xffffu};
    const auto depth = Image(reinterpret_cast<const void*>(depthBase), Format32UInt, Type2D, DepthSwizzleMode);
    const auto srgb = Image(UintTexels.data(), Format8_8Srgb);
    SetRecord(0, PointClamp, rgb);
    SetRecord(1, PointClamp, depth);
    SetRecord(2, PointClamp, srgb);
    SetRecord(3, PointClamp, Image(FloatTexels.data(), Format32Float));
    RequireModeEntry(device, ReadTableCode, ReadDirectCode, 0, rgb, "image table mode: 11_11_10 UINT image_load");
    RequireModeEntry(device, TableCode, DirectCode, 0, rgb, "image table mode: 11_11_10 UINT image_sample");
    RequireModeEntry(device, ReadTableCode, ReadDirectCode, 1, depth, "image table mode: depth bits image_load");
    RequireModeEntry(device, TableCode, DirectCode, 1, depth, "image table mode: depth bits image_sample");
    if (device.Target().srgbDecodeFormats != 0u) {
        RequireModeEntry(device, ReadTableCode, ReadDirectCode, 2, srgb, "image table mode: 8_8_SRGB image_load decoded in the shader");
    } else {
        std::printf("image table mode: the sRGB decode case skipped, the device samples 8_8_SRGB natively\n");
    }

    std::array<std::uint32_t, 8> volume{};
    const auto volumeWords = Image(FloatTexels.data(), Format32Float, Type3D);
    std::copy(volumeWords.begin(), volumeWords.end(), volume.begin());
    std::array<std::uint32_t, 8> plain{};
    const auto plainWords = Image(FloatTexels.data(), Format32Float);
    std::copy(plainWords.begin(), plainWords.end(), plain.begin());
    SetWideRecord(0, {volume[0], volume[1], volume[2], volume[3]});
    SetWideRecord(1, {plain[0], plain[1], plain[2], plain[3]});
    RequireModeEntry(device, ReadTable256Code, ReadDirect256Code, 0, volume, "image table mode: a 3D T# read by a 2D image_load");
    RequireModeEntry(device, ReadTable256Code, ReadDirect256Code, 1, plain, "image table mode: an r256 2D T#");
    std::fill_n(Table.data() + 2u * (Stride / 4u), 8u, 0xffffffffu);
    Keys = {};
    Keys[0] = 2u;
    const auto unbound = Run(device, ReadTable256Code, 1u, Lanes, 64u);
    Require(!Faulted(unbound) && unbound.log.find("BDA access failed") == std::string::npos, "image table mode: the fully unbound slot faulted:\n" + unbound.log);
    const auto written = std::find_if(unbound.words.begin(), unbound.words.end(), [](std::uint32_t word) { return word != 0u; });
    Require(written == unbound.words.end(), "image table mode: the fully unbound slot output word " + std::to_string(written - unbound.words.begin()) + " is " + (written == unbound.words.end() ? std::string() : Hex(*written)) + ", expected a written zero");
    SetClassRecords();
}

alignas(256) std::array<std::uint32_t, Width * Height> PackedTexels{};

void FillPackedTexels() {
    std::uint32_t seed = 0x12345678u;
    for (auto& texel : PackedTexels) {
        seed = seed * 1664525u + 1013904223u;
        texel = seed;
    }
    constexpr std::array<std::uint32_t, 16> edges{0u, 0xffffffffu, 0x7ff003ffu, 0x0007ffffu, 0x001fffe0u, 0xffc00000u, 0x3ff003ffu, 0x80000000u, 0x000007c0u, 0x003e07c0u, 0x00000001u, 0x7c1f07ffu, 0x0000003fu, 0x00000fc0u, 0xc0000000u, 0x3fffffffu};
    std::copy(edges.begin(), edges.end(), PackedTexels.begin());
}

std::array<std::uint32_t, 4> Swizzled(std::array<std::uint32_t, 4> image, std::uint32_t pattern) {
    constexpr std::array<std::uint32_t, 6> valid{0u, 1u, 4u, 5u, 6u, 7u};
    std::uint32_t selectors = 0u;
    for (std::uint32_t component = 0; component < 4u; ++component) selectors |= valid[(pattern + component) % valid.size()] << (component * 3u);
    image[3] = (image[3] & ~0xfffu) | selectors;
    return image;
}

void RunConversionModeTests(AgcDriver::VulkanDevice& device, std::uint32_t group) {
    FillPackedTexels();
    struct Conversion {
        std::uint32_t format;
        const char* name;
    };
    constexpr std::array<Conversion, 9> conversions{{{34u, "11_11_10 UINT"}, {41u, "10_11_11 UINT"}, {48u, "2_10_10_10 UINT"}, {30u, "11_11_10 UNORM"}, {37u, "10_11_11 UNORM"}, {44u, "2_10_10_10 UNORM"}, {36u, "11_11_10 FLOAT"}, {43u, "10_11_11 FLOAT"}, {131u, "6E4 FLOAT"}}};
    for (std::uint32_t index = group * 3u; index < group * 3u + 3u; ++index) {
        const auto& conversion = conversions.at(index);
        const std::string name = std::string("image table conversion: ") + conversion.name;
        for (std::uint32_t pattern = 0; pattern < 6u; ++pattern) {
            const auto image = Swizzled(Image(PackedTexels.data(), conversion.format), pattern);
            SetRecord(0, PointClamp, image);
            RequireModeEntry(device, ReadTableCode, ReadDirectCode, 0, image, name + " image_load with swizzle pattern " + std::to_string(pattern));
        }
        const auto image = Swizzled(Image(PackedTexels.data(), conversion.format), 3u);
        SetRecord(0, PointClamp, image);
        RequireModeEntry(device, ReadTableD16Code, ReadDirectD16Code, 0, image, name + " d16 image_load");
        Keys = {};
        const auto full = Run(device, ReadTableCode, 1, Lanes, 64);
        const auto cut = Run(device, ReadTablePartialCode, 1, Lanes, 64);
        const auto guarded = Run(device, ReadTableBarrierCode, 1, Lanes, 64);
        Require(guarded.fullSubgroups == full.fullSubgroups, name + ": a read followed by a barrier in a scalar branch " + (guarded.fullSubgroups ? "spans" : "does not span") + " host subgroups where the read alone " + (full.fullSubgroups ? "does" : "does not"));
        if (Faulted(full)) {
            Require(Zeros(cut), name + ": a refused entry read with part of EXEC clear returned texels:\n" + cut.log);
            Require(Zeros(guarded), name + ": a refused entry read followed by a barrier in a scalar branch returned texels:\n" + guarded.log);
            continue;
        }
        Require(!Faulted(guarded) && guarded.words == full.words, name + ": a read followed by a barrier in a scalar branch differs from the read alone:\n" + guarded.log);
        Require(!Faulted(cut), name + ": a read with part of EXEC clear faulted:\n" + cut.log);
        constexpr std::uint32_t ActiveLanes = 37u;
        for (std::size_t word = 0; word < full.words.size(); ++word) {
            const bool active = word / 4u < ActiveLanes;
            const auto expected = active ? full.words[word] : 0xdeadbeefu;
            Require(cut.words[word] == expected, name + ": word " + std::to_string(word) + " of a read with lanes " + std::to_string(ActiveLanes) + " to 63 clear in EXEC is " + Hex(cut.words[word]) + ", expected " + (active ? "the full read's " : "the untouched ") + Hex(expected));
        }
    }
    SetClassRecords();
}

void RunStoreTests(AgcDriver::VulkanDevice& device) {
    struct Registration {
        void* data;
        Registration(void* data, std::size_t bytes) : data(data) { GuestAllocations::Mutation().Add(data, bytes, true, true, true); }
        ~Registration() { GuestAllocations::Mutation().Remove(data); }
    } registeredUint(UintTexels.data(), sizeof(UintTexels)), registeredFloat(FloatTexels.data(), sizeof(FloatTexels)), registeredSint(SintTexels.data(), sizeof(SintTexels));
    SetClassRecords();
    const auto savedUint = UintTexels;
    const auto savedFloat = FloatTexels;
    const auto savedSint = SintTexels;
    const auto untouched = [&] { return UintTexels == savedUint && FloatTexels == savedFloat && SintTexels == savedSint; };
    Keys = {};
    Keys[0] = 1;
    const auto cut = Run(device, StoreTableCutCode, 1, Lanes, 64);
    AgcDriver::Graphics::StorageTexture::FlushAllPending("image table store test");
    Require(!Faulted(cut), "image table store: a store with EXEC clear faulted:\n" + cut.log);
    Require(untouched(), "image table store: a store with EXEC clear reached an image");
    const auto stored = Run(device, StoreLaneTableCode, 1, Lanes, 64);
    AgcDriver::Graphics::StorageTexture::FlushAllPending("image table store test");
    Require(!Faulted(stored), "image table store: a store through a table faulted:\n" + stored.log);
    Require(stored.imageTableCount == 2u, "image table store: the storage table does not hold one element per distinct T# (" + std::to_string(stored.imageTableCount) + ")");
    for (std::uint32_t x = 0; x < Width; ++x) Require(UintTexels[x] == x, "image table store: texel " + std::to_string(x) + " of the selected image is " + Hex(UintTexels[x]) + ", expected " + Hex(x));
    Require(std::equal(UintTexels.begin() + Width, UintTexels.end(), savedUint.begin() + Width), "image table store: a store to row 0 reached another row");
    Require(FloatTexels == savedFloat && SintTexels == savedSint, "image table store: a store through key 1 reached another entry's image");
    UintTexels = savedUint;
    const auto restored = Run(device, StoreTableCutCode, 1, Lanes, 64);
    AgcDriver::Graphics::StorageTexture::FlushAllPending("image table store test");
    Require(!Faulted(restored) && untouched(), "image table store: restoring the image failed:\n" + restored.log);
    Keys[0] = 6;
    const auto null = Run(device, StoreLaneTableCode, 1, Lanes, 64);
    AgcDriver::Graphics::StorageTexture::FlushAllPending("image table store test");
    Require(untouched(), "image table store: a store through a null entry reached an image:\n" + null.log);
}

void RunDepthStorageTableTests(AgcDriver::VulkanDevice& device) {
    struct Registration {
        void* data;
        Registration(void* data, std::size_t bytes) : data(data) { GuestAllocations::Mutation().Add(data, bytes, true, true, true); }
        ~Registration() { GuestAllocations::Mutation().Remove(data); }
    } registeredPlanes(DepthTablePlanes.data(), sizeof(DepthTablePlanes));
    const auto context = device.graphicsContext();
    const auto plane = [&](std::uint32_t index) { return reinterpret_cast<std::uintptr_t>(DepthTablePlanes.data() + index * 0x400u); };
    const auto stencil = [&](std::uint32_t index) { return plane(index) + 0x200u; };
    const auto shaders = DepthFastClearHarness::Compile(device);
    const auto draw = [&](std::uint32_t index) {
        return DepthFastClearHarness::Draw(device, shaders, {plane(index), stencil(index), 0u, false, VK_FORMAT_D16_UNORM_S8_UINT}, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS}, {Width, Height}, DepthTablePixels);
    };
    const std::array<std::uint32_t, 5> formats{Format16Unorm, Format16Snorm, Format16Uint, Format16Sint, Format16Sfloat};
    for (std::uint32_t record = 0; record < formats.size(); ++record) {
        Require(AgcDriver::Graphics::DepthSurfaceView(context, {plane(record), stencil(record), {Width, Height}, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0u}) != VK_NULL_HANDLE, "depth storage table: resident D16S8 surface " + std::to_string(record) + " was not created");
        Require(draw(record) == Width * Height, "depth storage table: the resident D16S8 producer did not cover surface " + std::to_string(record));
    }
    std::fill(Table.begin(), Table.end(), 0u);
    for (std::uint32_t record = 0; record < formats.size(); ++record) SetRecord(record, PointClamp, Image(reinterpret_cast<const void*>(plane(record)), formats[record]));
    Keys = {};
    for (std::uint32_t record = 0; record < formats.size(); ++record) {
        Keys[0] = record;
        const auto stored = Run(device, StoreTableCode, 1, Lanes, 64);
        AgcDriver::Graphics::StorageTexture::FlushAllPending("depth storage table test");
        device.WaitIdle();
        Require(!Faulted(stored), "depth storage table: record " + std::to_string(record) + " faulted:\n" + stored.log);
        Require(stored.storageTableBinding == ShaderRecompiler::RuntimeAbi::ImageStorageTableBinding, "depth storage table: record " + std::to_string(record) + " compiled binding " + std::to_string(stored.storageTableBinding) + ", expected the image storage table");
        Require(stored.storageTableKind == static_cast<std::uint32_t>(ShaderRecompiler::DescriptorKind::StorageImage), "depth storage table: record " + std::to_string(record) + " compiled a non-storage descriptor kind");
        Require(!stored.tableUintStorage.empty(), "depth storage table: record " + std::to_string(record) + " bound no storage element classes");
        const bool uintStorage = record == 2u || record == 3u || record == 4u;
        const bool anyUint = std::any_of(stored.tableUintStorage.begin(), stored.tableUintStorage.end(), [](bool value) { return value; });
        Require(uintStorage ? anyUint : !anyUint, "depth storage table: format " + std::to_string(formats[record]) + " selected the wrong storage kind");
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            std::uint16_t bits = 0;
            std::memcpy(&bits, reinterpret_cast<const void*>(plane(record) + lane * sizeof(std::uint16_t)), sizeof(bits));
            Require(bits == 0u, "depth storage table: record " + std::to_string(record) + " left depth bits " + Hex(bits) + " at texel " + std::to_string(lane) + " after a zero store");
        }
    }
    const std::array<std::uint16_t, 5> mixedCodes{0x2000u, 0x4000u, 0x6000u, 0x8000u, 0xa000u};
    for (std::uint32_t record = 0; record < formats.size(); ++record) {
        std::vector<std::uint16_t> restored(static_cast<std::size_t>(Width) * Height, mixedCodes[record]);
        std::memcpy(reinterpret_cast<void*>(plane(record)), restored.data(), restored.size() * sizeof(std::uint16_t));
        AgcDriver::GuestMemory::CollectWrites(plane(record), restored.size() * sizeof(std::uint16_t));
        const float depth = static_cast<float>(mixedCodes[record]) / 65535.0f;
        Require(DepthFastClearHarness::Draw(device, shaders, {plane(record), stencil(record), 0u, false, VK_FORMAT_D16_UNORM_S8_UINT}, {.depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = depth, .maxDepth = depth}, {Width, Height}, DepthTablePixels) == Width * Height, "depth storage table: restoring resident D16S8 surface " + std::to_string(record) + " did not cover it");
    }
    Keys[0] = 0x7u;
    const auto mixed = Run(device, StorageSetBitLoopCode, 1, Lanes, 64);
    AgcDriver::Graphics::StorageTexture::FlushAllPending("depth storage table mixed test");
    device.WaitIdle();
    Require(!Faulted(mixed), "depth storage table: the mixed-kind loop faulted:\n" + mixed.log);
    Require(mixed.storageTableBinding == ShaderRecompiler::RuntimeAbi::ImageStorageTableBinding && mixed.storageTableKind == static_cast<std::uint32_t>(ShaderRecompiler::DescriptorKind::StorageImage), "depth storage table: the mixed-kind loop did not compile the image storage table");
    Require(mixed.imageTableCount == formats.size(), "depth storage table: the mixed-kind storage table holds " + std::to_string(mixed.imageTableCount) + " elements, expected " + std::to_string(formats.size()));
    Require(mixed.tableUintStorage.size() == formats.size(), "depth storage table: the mixed-kind storage binding carries " + std::to_string(mixed.tableUintStorage.size()) + " element classes, expected " + std::to_string(formats.size()));
    const auto mixedUint = static_cast<std::size_t>(std::count(mixed.tableUintStorage.begin(), mixed.tableUintStorage.end(), true));
    Require(mixedUint == 3u, "depth storage table: the mixed-kind storage binding carries " + std::to_string(mixedUint) + " UINT elements, expected the three write-only UINT, SINT and SFLOAT records");
    for (std::uint32_t record = 0; record < formats.size(); ++record) {
        const std::uint16_t expected = record < 3u ? 0u : mixedCodes[record];
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            std::uint16_t bits = 0xdeadu;
            std::memcpy(&bits, reinterpret_cast<const void*>(plane(record) + lane * sizeof(std::uint16_t)), sizeof(bits));
            Require(bits == expected, "depth storage table: mixed-kind record " + std::to_string(record) + " holds " + Hex(bits) + " at texel " + std::to_string(lane) + ", expected " + Hex(expected));
        }
    }
    static std::uintptr_t maskedSerial = 0x9000u;
    auto masked = context;
    masked.physical = reinterpret_cast<VkPhysicalDevice>(maskedSerial);
    maskedSerial += 0x1000u;
    masked.formatProperties = TableFilteredFormat;
    masked.imageFormatProperties = TableForwardImageFormat;
    masked.imageFormatProperties2 = TableForwardImageFormat2;
    masked.memoryProperties2 = nullptr;
    tableFormatFilter.real = context.physical;
    tableFormatFilter.format = context.formatProperties;
    tableFormatFilter.image = context.imageFormatProperties;
    tableFormatFilter.image2 = context.imageFormatProperties2;
    tableFormatFilter.refuseSnorm = true;
    Require(AgcDriver::Graphics::DepthSurfaceView(masked, {plane(5), stencil(5), {Width, Height}, VK_FORMAT_D16_UNORM_S8_UINT, 1.0f, 0u}) != VK_NULL_HANDLE, "depth storage table: the image-query-refused SNORM surface was not created");
    std::vector<std::uint16_t> initial(static_cast<std::size_t>(Width) * Height, 0x8000u);
    std::memcpy(reinterpret_cast<void*>(plane(5)), initial.data(), initial.size() * sizeof(std::uint16_t));
    std::memcpy(reinterpret_cast<void*>(plane(1)), initial.data(), initial.size() * sizeof(std::uint16_t));
    Require(draw(5) == Width * Height, "depth storage table: the image-query-refused SNORM producer did not cover the surface");
    Require(draw(1) == Width * Height, "depth storage table: the valid mixed-kind surface did not cover");
    std::fill(Table.begin(), Table.end(), 0u);
    SetRecord(0, PointClamp, Image(reinterpret_cast<const void*>(plane(5)), Format16Snorm));
    SetRecord(1, PointClamp, Image(reinterpret_cast<const void*>(plane(1)), Format16Uint));
    Keys = {};
    Keys[0] = 0x3u;
    const auto poisoned = Run(device, StorageSetBitLoopCode, 1, Lanes, 64);
    AgcDriver::Graphics::StorageTexture::FlushAllPending("depth storage table poison test");
    device.WaitIdle();
    Require(poisoned.log.find("raw depth storage has no typed shader view") != std::string::npos, "depth storage table: the refused SNORM element did not report its missing typed view:\n" + poisoned.log);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        std::uint16_t valid = 0xdeadu, refused = 0;
        std::memcpy(&valid, reinterpret_cast<const void*>(plane(1) + lane * sizeof(std::uint16_t)), sizeof(valid));
        std::memcpy(&refused, reinterpret_cast<const void*>(plane(5) + lane * sizeof(std::uint16_t)), sizeof(refused));
        Require(valid == 0u, "depth storage table: the valid mixed-kind element did not store at texel " + std::to_string(lane));
        Require(refused == 0x8000u, "depth storage table: the refused SNORM element stored at texel " + std::to_string(lane));
    }
    tableFormatFilter.refuseSnorm = false;
    AgcDriver::Graphics::ClearDepthSurfaces(context.device);
    SetClassRecords();
}

void RunStoreUintViewTests(AgcDriver::VulkanDevice& device) {
    struct Registration {
        void* data;
        Registration(void* data, std::size_t bytes) : data(data) { GuestAllocations::Mutation().Add(data, bytes, true, true, true); }
        ~Registration() { GuestAllocations::Mutation().Remove(data); }
    } registeredHalf(StoreHalfTexels.data(), sizeof(StoreHalfTexels)), registeredSint(SintTexels.data(), sizeof(SintTexels));
    const auto storeHalf = [&](std::uint32_t format, const auto& code, std::uint32_t value, const std::string& what) {
        StoreHalfTexels.fill(0x3555u);
        auto image = Image(StoreHalfTexels.data(), format);
        image[3] = (image[3] & ~0xfffu) | 0x24cu;
        SetWideRecord(0u, image);
        Keys = {};
        Keys[0] = 0u;
        const auto outcome = Run(device, code, 1, Lanes, 64);
        AgcDriver::Graphics::StorageTexture::FlushAllPending("image table uint view test");
        device.WaitIdle();
        Require(!Faulted(outcome), what + " faulted:\n" + outcome.log);
        for (std::uint32_t index = 0; index < StoreHalfTexels.size(); ++index) {
            const auto row = index / StoreHalfPitch;
            const auto column = index % StoreHalfPitch;
            Require(StoreHalfTexels[index] == (row == 0u && column < Width ? value : 0x3555u), what + " wrote the wrong texel or padding " + std::to_string(index));
        }
    };
    storeHalf(13u, StoreHalfTableCode, 0x3e00u, "image table store: written-only R16_FLOAT descriptor");
    auto uintCode = StoreHalfTableCode;
    uintCode[13] = 0x89abcdefu;
    uintCode[15] &= 0x7fffffffu;
    storeHalf(12u, uintCode, 0x8000u, "image table store: R16_SINT descriptor stored as raw uint");
    SintTexels.fill(0x12345678);
    SetWideRecord(0u, Image(SintTexels.data(), Format32SInt));
    Keys = {};
    const auto sint = Run(device, uintCode, 1, Lanes, 64);
    AgcDriver::Graphics::StorageTexture::FlushAllPending("image table uint view test");
    device.WaitIdle();
    Require(!Faulted(sint), "image table store: R32_SINT descriptor stored as raw uint faulted:\n" + sint.log);
    for (std::uint32_t index = 0; index < SintTexels.size(); ++index) Require(SintTexels[index] == (index < Width ? static_cast<std::int32_t>(0x89abcdefu) : 0x12345678), "image table store: R32_SINT descriptor wrote the wrong texel " + std::to_string(index));
    SetClassRecords();
}

void RunAtomicTests(AgcDriver::VulkanDevice& device) {
    struct Registration {
        void* data;
        Registration(void* data, std::size_t bytes) : data(data) { GuestAllocations::Mutation().Add(data, bytes, true, true, true); }
        ~Registration() { GuestAllocations::Mutation().Remove(data); }
    } registeredUint(UintTexels.data(), sizeof(UintTexels)), registeredFloat(FloatTexels.data(), sizeof(FloatTexels)), registeredSint(SintTexels.data(), sizeof(SintTexels));
    SetClassRecords();
    for (std::uint32_t x = 0; x < Width; ++x) UintTexels[x] = 0x5000u + x;
    for (std::uint32_t x = 0; x < Width; ++x) FloatTexels[x] = 1.0f;
    Keys = {};
    Keys[0] = 1;
    const auto added = Run(device, AtomicAddLaneTableCode, 1, Lanes, 64);
    AgcDriver::Graphics::StorageTexture::FlushAllPending("image table atomic test");
    Require(!Faulted(added), "image table atomic: an add through a table faulted:\n" + added.log);
    Require(added.imageTableCount != 0u, "image table atomic: the add bound no storage table elements");
    for (std::uint32_t x = 0; x < Width; ++x) Require(UintTexels[x] == 0x5000u + x + x, "image table atomic: texel " + std::to_string(x) + " of the selected image is " + Hex(UintTexels[x]) + ", expected " + Hex(0x5000u + x + x));
    const auto swapped = Run(device, AtomicSwapLaneTableCode, 1, Lanes, 64);
    AgcDriver::Graphics::StorageTexture::FlushAllPending("image table atomic test");
    Require(!Faulted(swapped), "image table atomic: an exchange through a table faulted:\n" + swapped.log);
    for (std::uint32_t x = 0; x < Width; ++x) Require(UintTexels[x] == x, "image table atomic: texel " + std::to_string(x) + " of the selected image is " + Hex(UintTexels[x]) + ", expected " + Hex(x));
    const auto compared = Run(device, AtomicCmpSwapLaneTableCode, 1, Lanes, 64);
    AgcDriver::Graphics::StorageTexture::FlushAllPending("image table atomic test");
    Require(!Faulted(compared), "image table atomic: a compare exchange through a table faulted:\n" + compared.log);
    for (std::uint32_t x = 0; x < Width; ++x) Require(UintTexels[x] == (x ^ 1u), "image table atomic: texel " + std::to_string(x) + " of the selected image is " + Hex(UintTexels[x]) + ", expected " + Hex(x ^ 1u));
    Keys[0] = 8;
    const auto addedFloat = Run(device, AtomicAddLaneTableCode, 1, Lanes, 64);
    AgcDriver::Graphics::StorageTexture::FlushAllPending("image table atomic test");
    Require(!Faulted(addedFloat), "image table atomic: an add on a float record through a table faulted:\n" + addedFloat.log);
    for (std::uint32_t x = 0; x < Width; ++x) Require(std::bit_cast<std::uint32_t>(FloatTexels[x]) == 0x3f800000u + x, "image table atomic: float texel " + std::to_string(x) + " is " + Hex(std::bit_cast<std::uint32_t>(FloatTexels[x])) + ", expected " + Hex(0x3f800000u + x));
    Keys[0] = 6;
    const auto null = Run(device, AtomicAddLaneTableCode, 1, Lanes, 64);
    AgcDriver::Graphics::StorageTexture::FlushAllPending("image table atomic test");
    for (std::uint32_t x = 0; x < Width; ++x) Require(UintTexels[x] == (x ^ 1u) && std::bit_cast<std::uint32_t>(FloatTexels[x]) == 0x3f800000u + x, "image table atomic: an add through a null entry reached an image:\n" + null.log);
}

void RunAtomic64Tests(AgcDriver::VulkanDevice& device) {
    if (!TargetHasCapability(device.Target(), spv::CapabilityInt64ImageEXT)) {
        std::puts("skipped the 64-bit table atomic rows, the device has no shaderImageInt64Atomics");
        return;
    }
    struct Registration {
        void* data;
        Registration(void* data, std::size_t bytes) : data(data) { GuestAllocations::Mutation().Add(data, bytes, true, true, true); }
        ~Registration() { GuestAllocations::Mutation().Remove(data); }
    } registered(Uint64Texels.data(), sizeof(Uint64Texels));
    SetClassRecords();
    for (std::uint32_t x = 0; x < Width; ++x) Uint64Texels[x] = 0x5000000000000000ull + x;
    SetRecord(9, PointClamp, Image(Uint64Texels.data(), Format32_32UInt));
    Keys = {};
    Keys[0] = 9;
    const auto added = Run(device, AtomicAdd64LaneTableCode, 1, Lanes, 64);
    AgcDriver::Graphics::StorageTexture::FlushAllPending("image table atomic64 test");
    Require(!Faulted(added), "image table atomic64: an add through a table faulted:\n" + added.log);
    Require(added.imageTableCount != 0u, "image table atomic64: the add bound no storage table elements");
    for (std::uint32_t x = 0; x < Width; ++x) Require(Uint64Texels[x] == 0x5000000000000000ull + x + x, "image table atomic64: texel " + std::to_string(x) + " is wrong");
    Keys[0] = 6;
    const auto null = Run(device, AtomicAdd64LaneTableCode, 1, Lanes, 64);
    AgcDriver::Graphics::StorageTexture::FlushAllPending("image table atomic64 test");
    for (std::uint32_t x = 0; x < Width; ++x) Require(Uint64Texels[x] == 0x5000000000000000ull + x + x, "image table atomic64: an add through a null entry reached an image:\n" + null.log);
}

void RunSelectedStoreTests(AgcDriver::VulkanDevice& device) {
    alignas(256) static std::array<std::uint32_t, Width * Height> storeTexels{};
    struct Registration {
        void* data;
        Registration(void* data, std::size_t bytes) : data(data) { GuestAllocations::Mutation().Add(data, bytes, true, true, true); }
        ~Registration() { GuestAllocations::Mutation().Remove(data); }
    } registered(storeTexels.data(), sizeof(storeTexels));
    for (std::uint32_t texel = 0; texel < storeTexels.size(); ++texel) storeTexels[texel] = 0x5000u + texel;
    const auto saved = storeTexels;
    SetClassRecords();
    SetRecord(9, PointClamp, Image(storeTexels.data(), Format32UInt));
    Keys = {};
    Keys[3] = 9u;
    Srt[24] = 12u;
    const auto stored = Run(device, SelectedStoreCode, 1, Lanes, 64);
    AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(storeTexels.data()), sizeof(storeTexels), nullptr, "test");
    device.WaitIdle();
    Require(!Faulted(stored) && stored.imageTableCount == 0u, "image table selected store: an image_store through a T# whose record the CPU evaluates faulted or was bound through an image table:\n" + stored.log);
    for (std::uint32_t texel = 0; texel < storeTexels.size(); ++texel) {
        const auto expected = texel < Lanes ? SelectedStoreValue : saved[texel];
        Require(storeTexels[texel] == expected, "image table selected store: texel " + std::to_string(texel) + " holds " + std::to_string(storeTexels[texel]) + " after an image_store through a T# whose record the CPU evaluates, expected " + std::to_string(expected));
    }
}

void RunPointerTests(AgcDriver::VulkanDevice& device) {
    Fill();
    const auto floatImage = Image(FloatTexels.data(), Format32Float);
    const auto uintImage = Image(UintTexels.data(), Format32UInt);
    const auto sintImage = Image(SintTexels.data(), Format32SInt);
    const std::array<std::uint32_t, 4> invalid{0x1234u, 0x5678u, 0x9abcu, 0x1000ffacu};
    std::fill(Root.begin(), Root.end(), 0u);
    SetEntry(0, floatImage);
    SetEntry(1, uintImage);
    SetEntry(2, sintImage);
    SetEntry(7, invalid);
    SetEntry(255, uintImage);
    const std::array<std::uint32_t, 6> keys{0u, 1u, 2u, 3u, 0x1ffu, 0x102u};
    Keys = {};
    std::copy(keys.begin(), keys.end(), Keys.begin());
    const auto palette = RunPointer(device, PointerCode, 6);
    Require(!Faulted(palette), "pointer image table: valid entries faulted:\n" + palette.log);
    for (std::uint32_t group = 0; group < keys.size(); ++group) {
        const auto* words = Root.data() + (PaletteOffset + (keys[group] & 0xffu) * 32u) / 4u;
        if (std::all_of(words, words + 8, [](std::uint32_t word) { return word == 0u; })) {
            const auto zeros = Group(palette, group);
            Require(std::all_of(zeros.begin(), zeros.end(), [](std::uint32_t word) { return word == 0u; }), "pointer image table: a null entry did not sample zeros");
            continue;
        }
        if (keys[group] == 0x1ffu) continue;
        const auto control = RunDirect(device, PointClamp, {words[0], words[1], words[2], words[3]});
        Require(Group(palette, group) == Group(control, 0), "pointer image table: key " + Hex(keys[group]) + " differs from the direct binding of its masked entry");
    }
    RequireRed(palette, 0, Lanes, [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[x]); }, "pointer image table float texels");
    RequireRed(palette, 2, Lanes, [](std::uint32_t x) { return static_cast<std::uint32_t>(SintTexels[x]); }, "pointer image table sint texels");
    RequireRed(palette, 4, Lanes, [](std::uint32_t x) { return UintTexels[x]; }, "pointer image table key 0x1ff masked to entry 255");

    const auto loaded = RunPointer(device, LoadedPointerCode, 6);
    Require(!Faulted(loaded) && loaded.words == palette.words, "pointer image table: a base loaded from the SRT with a negative immediate differs:\n" + loaded.log);
    Require(loaded.artifactId != 0u && palette.artifactId != loaded.artifactId, "pointer image table: two programs share an artifact");
    for (std::uint32_t lowBits = 1u; lowBits < 4u; ++lowBits) {
        const auto unaligned = RunPointer(device, LoadedPointerCode, 6, PaletteBytes, 0u, lowBits);
        const auto with = "pointer image table: a pointer " + std::to_string(lowBits) + " bytes past a dword";
        Require(!BindlessHeap() || unaligned.bindlessHeap, with + " was not read through the bindless heap");
        Require(!Faulted(unaligned) && unaligned.words == loaded.words, with + " was not read from the dword below:\n" + unaligned.log);
    }

    Keys[0] = 7;
    const auto selected = RunPointer(device, PointerCode, 1);
    char address[32];
    std::snprintf(address, sizeof(address), "0x%llx", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(Root.data()) + PaletteOffset + 7u * 32u));
    Require(Faulted(selected) && selected.log.find("not an image") != std::string::npos && selected.log.find(address) != std::string::npos && selected.log.find("00001234") != std::string::npos, "pointer image table: an invalid entry did not report its address, words and reason:\n" + selected.log);
    Require(Zeros(selected), "pointer image table: a faulting access did not sample zeros");
    Require(selected.variantId == palette.variantId, "pointer image table: other keys specialized another module");

    Keys[0] = 2;
    Keys[1] = 0x08000000u;
    const auto unbounded = RunPointer(device, UnboundedPointerCode, 2);
    Require(!Faulted(unbounded) && Group(unbounded, 0) == Group(palette, 2) && Group(unbounded, 1) == Group(palette, 0), "pointer image table: an unmasked key, or one whose offset wraps to entry 0, sampled the wrong entry:\n" + unbounded.log);
    constexpr auto imageInstruction = 19u * sizeof(std::uint32_t);
    const auto paletteAddress = reinterpret_cast<std::uintptr_t>(Root.data()) + PaletteOffset;
    Keys[0] = 300;
    const auto past = RunPointer(device, UnboundedPointerCode, 1);
    RequireSnapshotFault(past, "unmapped", "pointer image table: an entry past the captured palette did not fault as unmapped", paletteAddress + Keys[0] * 32u, imageInstruction);
    Keys[0] = 0x10000u;
    const auto capped = RunPointer(device, UnboundedPointerCode, 1);
    RequireSnapshotFault(capped, "outside the snapshot", "pointer image table: a key past the key cap did not fault as outside the snapshot", paletteAddress + Keys[0] * 32u, imageInstruction);

    const std::array<std::uint32_t, 5> readKeys{0u, 1u, 2u, 3u, 0x1ffu};
    Keys = {};
    std::copy(readKeys.begin(), readKeys.end(), Keys.begin());
    const auto reads = RunPointer(device, ReadPointerCode, 5);
    Require(!Faulted(reads), "pointer image table read: valid entries faulted:\n" + reads.log);
    for (std::uint32_t group = 0; group < readKeys.size(); ++group) {
        const auto* words = Root.data() + (PaletteOffset + (readKeys[group] & 0xffu) * 32u) / 4u;
        if (std::all_of(words, words + 8, [](std::uint32_t word) { return word == 0u; })) {
            const auto zeros = Group(reads, group);
            Require(std::all_of(zeros.begin(), zeros.end(), [](std::uint32_t word) { return word == 0u; }), "pointer image table read: a null entry did not read zeros");
            continue;
        }
        const auto control = RunDirectCode(device, ReadDirectCode, PointClamp, std::span<const std::uint32_t>(words, 4));
        Require(Group(reads, group) == Group(control, 0), "pointer image table read: key " + Hex(readKeys[group]) + " differs from the direct binding of its masked entry");
    }
    RequireRed(reads, 4, Lanes, [](std::uint32_t x) { return UintTexels[x]; }, "pointer image table read: key 0x1ff masked to entry 255");

    if (BindlessHeap()) return;
    Keys = {};
    Keys[0] = 0u;
    Keys[1] = 1u;
    Keys[2] = 2u;
    constexpr std::uint32_t BesideOutput = (PaletteOffset + 128u * 32u) / 4u;
    const auto beside = RunPointer(device, PointerCode, 3, PaletteBytes, BesideOutput);
    Require(!Faulted(beside), "pointer image table: a store into entries no key of the dispatch selects faulted:\n" + beside.log);
    for (std::uint32_t group = 0; group < 3u; ++group) Require(Group(beside, group) == Group(palette, group), "pointer image table: key " + std::to_string(group) + " beside a store into other entries differs from the palette run");
    constexpr std::uint32_t OverOutput = (PaletteOffset + 2u * 32u) / 4u;
    const auto over = RunPointer(device, PointerCode, 3, PaletteBytes, OverOutput);
    Require(Faulted(over) && over.log.find("is written by its own dispatch") != std::string::npos, "pointer image table: a store over a selected entry did not fault:\n" + over.log);
}

void RunLayoutOnlyTests(AgcDriver::VulkanDevice& device) {
    const char* scan = std::getenv("APS5_IMAGE_TABLE_KEY_SCAN");
    Require(BindlessHeap() && scan != nullptr && std::string_view(scan) == "0", "layout-only table: needs APS5_BINDLESS_IMAGES=1 and APS5_IMAGE_TABLE_KEY_SCAN=0");
    const bool layoutOnly = std::getenv("APS5_NO_BINDLESS_UNREAD_TABLES") == nullptr;
    Fill();
    std::fill(Root.begin(), Root.end(), 0u);
    SetEntry(0, Image(FloatTexels.data(), Format32Float));
    SetEntry(1, Image(UintTexels.data(), Format32UInt));
    SetEntry(2, Image(SintTexels.data(), Format32SInt));
    Keys = {};
    Keys[0] = 2;
    Keys[1] = 0x08000000u;
    const auto before = ShaderRecompiler::ResourceMaterializer::TableReuse();
    const auto first = RunPointer(device, UnboundedPointerCode, 2);
    const auto afterFirst = ShaderRecompiler::ResourceMaterializer::TableReuse();
    Require(!Faulted(first), "layout-only table: valid entries faulted:\n" + first.log);
    const std::array<std::pair<std::uint32_t, std::uint32_t>, 2> expected{{{0u, 2u}, {1u, 0u}}};
    for (const auto& [group, entry] : expected) {
        const auto* words = Root.data() + (PaletteOffset + entry * 32u) / 4u;
        const auto control = RunDirect(device, PointClamp, {words[0], words[1], words[2], words[3]});
        Require(Group(first, group) == Group(control, 0), "layout-only table: key " + Hex(Keys[group]) + " differs from the direct binding of entry " + std::to_string(entry));
    }
    Require(layoutOnly == (afterFirst.wordsRead == before.wordsRead), layoutOnly ? "layout-only table: the capture read the words of an unbounded bindless pointer column" : "layout-only table: APS5_NO_BINDLESS_UNREAD_TABLES did not read the column words");
    Require(afterFirst.layoutShared == before.layoutShared, "layout-only table: the first capture reused a layout snapshot");
    const auto second = RunPointer(device, UnboundedPointerCode, 2);
    const auto afterSecond = ShaderRecompiler::ResourceMaterializer::TableReuse();
    Require(layoutOnly == (afterSecond.layoutShared > afterFirst.layoutShared), layoutOnly ? "layout-only table: a second capture of an unchanged column did not reuse its layout" : "layout-only table: APS5_NO_BINDLESS_UNREAD_TABLES reused a layout snapshot");
    Require(!Faulted(second) && second.words == first.words && second.variantId == first.variantId, "layout-only table: the reused layout read differently:\n" + second.log);
    constexpr auto imageInstruction = 19u * sizeof(std::uint32_t);
    const auto paletteAddress = reinterpret_cast<std::uintptr_t>(Root.data()) + PaletteOffset;
    Keys[0] = 300;
    const auto past = RunPointer(device, UnboundedPointerCode, 1);
    RequireSnapshotFault(past, "unmapped", "layout-only table: an entry past the captured palette did not fault as unmapped", paletteAddress + Keys[0] * 32u, imageInstruction);
    Keys[0] = 0x10000u;
    const auto capped = RunPointer(device, UnboundedPointerCode, 1);
    RequireSnapshotFault(capped, "outside the snapshot", "layout-only table: a key past the key cap did not fault as outside the snapshot", paletteAddress + Keys[0] * 32u, imageInstruction);
    SetEntry(300, Image(UintTexels.data(), Format32UInt));
    Keys[0] = 300;
    constexpr std::uint32_t ExpandedPaletteBytes = PaletteOffset + 301u * 32u;
    const auto beforeExpanded = ShaderRecompiler::ResourceMaterializer::TableReuse();
    const auto expanded = RunPointer(device, UnboundedPointerCode, 1, ExpandedPaletteBytes);
    const auto afterExpanded = ShaderRecompiler::ResourceMaterializer::TableReuse();
    Require(!Faulted(expanded), "layout-only table: a formerly unreadable entry that became readable at the same address faulted:\n" + expanded.log);
    const auto* expandedWords = Root.data() + (PaletteOffset + 300u * 32u) / 4u;
    const auto expandedControl = RunDirect(device, PointClamp, {expandedWords[0], expandedWords[1], expandedWords[2], expandedWords[3]});
    Require(Group(expanded, 0) == Group(expandedControl, 0), "layout-only table: newly readable entry 300 differs from its direct binding");
    Require(afterExpanded.layoutShared == beforeExpanded.layoutShared, "layout-only table: making an unreadable entry readable at the same address reused the stale layout");
    Require(layoutOnly == (afterExpanded.wordsRead == beforeExpanded.wordsRead), layoutOnly ? "layout-only table: the rewalked layout read the column words" : "layout-only table: APS5_NO_BINDLESS_UNREAD_TABLES did not read the expanded column words");
    const auto expandedAgain = RunPointer(device, UnboundedPointerCode, 1, ExpandedPaletteBytes);
    const auto afterExpandedAgain = ShaderRecompiler::ResourceMaterializer::TableReuse();
    Require(layoutOnly == (afterExpandedAgain.layoutShared > afterExpanded.layoutShared), layoutOnly ? "layout-only table: a second capture of the expanded column did not reuse its layout" : "layout-only table: APS5_NO_BINDLESS_UNREAD_TABLES reused a layout snapshot after expansion");
    Require(!Faulted(expandedAgain) && expandedAgain.words == expanded.words && expandedAgain.variantId == expanded.variantId, "layout-only table: the reused expanded layout read differently:\n" + expandedAgain.log);
    std::fill(Root.begin(), Root.end(), 0u);
    SetEntry(0, Image(FloatTexels.data(), Format32Float));
    SetEntry(1, Image(UintTexels.data(), Format32UInt));
    SetEntry(2, Image(SintTexels.data(), Format32SInt));
    Keys = {};
    Keys[0] = 2;
    Keys[1] = 0x08000000u;
    const auto beforeBounded = ShaderRecompiler::ResourceMaterializer::TableReuse();
    const auto bounded = RunPointer(device, PointerCode, 2);
    const auto afterBounded = ShaderRecompiler::ResourceMaterializer::TableReuse();
    Require(!Faulted(bounded), "layout-only table: bounded pointer entries faulted:\n" + bounded.log);
    for (const auto& [group, entry] : expected) {
        const auto* words = Root.data() + (PaletteOffset + entry * 32u) / 4u;
        const auto control = RunDirect(device, PointClamp, {words[0], words[1], words[2], words[3]});
        Require(Group(bounded, group) == Group(control, 0), "layout-only table: bounded pointer key " + Hex(Keys[group]) + " differs from the direct binding of entry " + std::to_string(entry));
    }
    Require(layoutOnly == (afterBounded.wordsRead == beforeBounded.wordsRead), layoutOnly ? "layout-only table: the capture read the words of a bounded bindless pointer column" : "layout-only table: APS5_NO_BINDLESS_UNREAD_TABLES did not read the bounded column words");
    Require(afterBounded.layoutShared == beforeBounded.layoutShared, "layout-only table: the first bounded pointer capture reused a layout snapshot");
    Require(bounded.bindlessHeap && bounded.bindlessTables.size() == 1u, "layout-only table: a bounded bindless pointer column registered no single table");
    const auto& boundedRegistration = bounded.bindlessTables[0];
    Require(boundedRegistration.base == paletteAddress && boundedRegistration.records == 256u && boundedRegistration.stride == 32u, "layout-only table: the bounded pointer registration is wrong");
    Require(bounded.imageTableRanges == std::vector<std::pair<std::uint64_t, std::uint64_t>>{{paletteAddress, 256u * 32u}}, "layout-only table: the bounded pointer range is wrong");
    const auto boundedSecond = RunPointer(device, PointerCode, 2);
    const auto afterBoundedSecond = ShaderRecompiler::ResourceMaterializer::TableReuse();
    Require(layoutOnly == (afterBoundedSecond.layoutShared > afterBounded.layoutShared), layoutOnly ? "layout-only table: a second capture of an unchanged bounded pointer column did not reuse its layout" : "layout-only table: APS5_NO_BINDLESS_UNREAD_TABLES reused a bounded layout snapshot");
    Require(layoutOnly == (afterBoundedSecond.wordsRead == afterBounded.wordsRead), layoutOnly ? "layout-only table: the reused bounded layout read the column words" : "layout-only table: APS5_NO_BINDLESS_UNREAD_TABLES did not read the reused bounded column words");
    Require(!Faulted(boundedSecond) && boundedSecond.words == bounded.words && boundedSecond.variantId == bounded.variantId && boundedSecond.bindlessTables == bounded.bindlessTables, "layout-only table: the reused bounded pointer layout read differently:\n" + boundedSecond.log);
    Fill();
    SetClassRecords();
    Keys = {};
    Keys[0] = 1u;
    const auto beforeLinear = ShaderRecompiler::ResourceMaterializer::TableReuse();
    const auto linear = RunDirectCode(device, TableDirectSamplerCode, PointClamp, Image(FloatTexels.data(), Format32Float));
    const auto afterLinear = ShaderRecompiler::ResourceMaterializer::TableReuse();
    Require(!Faulted(linear), "layout-only table: linear buffer-backed entries faulted:\n" + linear.log);
    RequireRed(linear, 0, Lanes, [](std::uint32_t x) { return UintTexels[x]; }, "layout-only table: linear buffer-backed uint texels");
    Require(layoutOnly == (afterLinear.wordsRead == beforeLinear.wordsRead), layoutOnly ? "layout-only table: the capture read the words of a linear bindless table" : "layout-only table: APS5_NO_BINDLESS_UNREAD_TABLES did not read the linear column words");
    Require(afterLinear.layoutShared == beforeLinear.layoutShared, "layout-only table: the first linear capture reused a layout snapshot");
    Require(linear.bindlessHeap && linear.bindlessTables.size() == 1u, "layout-only table: a linear bindless table registered no single table");
    const auto& linearRegistration = linear.bindlessTables[0];
    Require(linearRegistration.base == static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Table.data())) + 0x10u && linearRegistration.records == Records && linearRegistration.stride == Stride, "layout-only table: the linear table registration is wrong");
    Require(linear.imageTableRanges == std::vector<std::pair<std::uint64_t, std::uint64_t>>{{static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Table.data())), sizeof(Table)}}, "layout-only table: the linear table range is wrong");
    const auto linearSecond = RunDirectCode(device, TableDirectSamplerCode, PointClamp, Image(FloatTexels.data(), Format32Float));
    const auto afterLinearSecond = ShaderRecompiler::ResourceMaterializer::TableReuse();
    Require(layoutOnly == (afterLinearSecond.layoutShared > afterLinear.layoutShared), layoutOnly ? "layout-only table: a second capture of an unchanged linear table did not reuse its layout" : "layout-only table: APS5_NO_BINDLESS_UNREAD_TABLES reused a linear layout snapshot");
    Require(layoutOnly == (afterLinearSecond.wordsRead == afterLinear.wordsRead), layoutOnly ? "layout-only table: the reused linear layout read the column words" : "layout-only table: APS5_NO_BINDLESS_UNREAD_TABLES did not read the reused linear column words");
    Require(!Faulted(linearSecond) && linearSecond.words == linear.words && linearSecond.variantId == linear.variantId && linearSecond.bindlessTables == linear.bindlessTables, "layout-only table: the reused linear table layout read differently:\n" + linearSecond.log);
    std::puts(layoutOnly ? "layout-only table: bindless pointer and linear columns keep their layout, are reused, invalidate on readability changes and read the same entries" : "layout-only table: the column words are read with APS5_NO_BINDLESS_UNREAD_TABLES");
}

void RunPointerRecordTests(AgcDriver::VulkanDevice& device) {
    Fill();
    const auto floatImage = Image(FloatTexels.data(), Format32Float);
    const auto uintImage = Image(UintTexels.data(), Format32UInt);
    const auto sintImage = Image(SintTexels.data(), Format32SInt);
    const std::array<std::array<std::uint32_t, 4>, 3> images{floatImage, uintImage, sintImage};
    const std::array<std::function<std::uint32_t(std::uint32_t)>, 3> texels{
        [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[x]); },
        [](std::uint32_t x) { return UintTexels[x]; },
        [](std::uint32_t x) { return static_cast<std::uint32_t>(SintTexels[x]); },
    };
    const std::array<const char*, 3> names{"float", "uint", "sint"};

    Table = {};
    Indirect = {};
    Keys = {};
    for (std::uint32_t group = 0; group < 3; ++group) Keys[group] = 2u - group;
    for (std::uint32_t record = 0; record < 3; ++record) {
        const std::uint32_t entry = 2u - record;
        std::copy(images[record].begin(), images[record].end(), Indirect.data() + entry * 16u + 8u);
        const auto pointer = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Indirect.data() + entry * 16u));
        Table[record * (Stride / 4u) + 2u] = static_cast<std::uint32_t>(pointer);
        Table[record * (Stride / 4u) + 3u] = static_cast<std::uint32_t>(pointer >> 32u);
    }
    const auto indirect = RunIndirectRecords(device, IndirectRecordCode, 3);
    Require(!Faulted(indirect), "image table: a T# behind a pointer in its record faulted:\n" + indirect.log);
    Require(indirect.bindlessHeap || indirect.imageTableCount == 3u, "image table: T#s behind pointers in their records do not hold one element per distinct T# (" + std::to_string(indirect.imageTableCount) + ")");
    for (std::uint32_t group = 0; group < 3; ++group) RequireRed(indirect, group, Lanes, texels[2u - group], std::string(names[2u - group]) + " texels of a T# behind a pointer in its record");
    for (tableLowBits = 1u; tableLowBits < 4u; ++tableLowBits) {
        const auto with = "image table: a record V# with a base " + std::to_string(tableLowBits) + " bytes past a dword";
        const auto unaligned = RunIndirectRecords(device, IndirectRecordCode, 3);
        Require(!Faulted(unaligned), with + " faulted:\n" + unaligned.log);
        Require(unaligned.words == indirect.words, with + " was not read from the dword below");
    }
    tableLowBits = 0u;

    for (std::uint32_t lowBits = 1u; lowBits < 4u; ++lowBits) {
        for (std::uint32_t record = 0; record < 3; ++record) Table[record * (Stride / 4u) + 2u] |= lowBits;
        const auto unaligned = RunIndirectRecords(device, IndirectRecordCode, 3);
        for (std::uint32_t record = 0; record < 3; ++record) Table[record * (Stride / 4u) + 2u] &= ~3u;
        const auto with = "image table: a record pointer " + std::to_string(lowBits) + " bytes past a dword";
        Require(!BindlessHeap() || unaligned.bindlessHeap, with + " was not read through the bindless heap");
        Require(!Faulted(unaligned), with + " faulted:\n" + unaligned.log);
        for (std::uint32_t group = 0; group < 3; ++group) RequireRed(unaligned, group, Lanes, texels[2u - group], with + ": texels");
    }

    for (const auto& [code, what] : {std::pair{&IndirectRecordUnalignedCode, "a record pointer loaded"}, std::pair{&IndirectRecordUnalignedKeyCode, "a key loaded"}}) {
        const auto unaligned = RunIndirectRecords(device, *code, 3);
        Require(!Faulted(unaligned), std::string("image table: ") + what + " with an unaligned offset register and immediate faulted:\n" + unaligned.log);
        for (std::uint32_t group = 0; group < 3; ++group) RequireRed(unaligned, group, Lanes, texels[2u - group], std::string("texels behind ") + what + " with an unaligned offset register and immediate");
    }

    const auto negative = RunIndirectRecords(device, IndirectRecordNegativeKeyCode, 3);
    Require(!Faulted(negative), "image table: a key loaded through an offset register 4 bytes below its index faulted:\n" + negative.log);
    constexpr std::array<std::uint32_t, 3> negativeKeys{0u, 2u, 1u};
    for (std::uint32_t group = 0; group < 3; ++group) RequireRed(negative, group, Lanes, texels[negativeKeys[group]], "texels behind a key loaded through an offset register 4 bytes below its index");

    const auto entry = Indirect.data() + 16u;
    std::copy(floatImage.begin(), floatImage.end(), entry + 8u);
    const auto changed = RunIndirectRecords(device, IndirectRecordCode, 3);
    RequireRed(changed, 1, Lanes, texels[0], "float texels after the T# behind record 1's pointer changed");
}

void RunPointerRecordBackTests(AgcDriver::VulkanDevice& device) {
    Fill();
    const std::array<std::array<std::uint32_t, 4>, 3> images{Image(FloatTexels.data(), Format32Float), Image(UintTexels.data(), Format32UInt), Image(SintTexels.data(), Format32SInt)};
    const std::array<std::function<std::uint32_t(std::uint32_t)>, 3> texels{
        [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[x]); },
        [](std::uint32_t x) { return UintTexels[x]; },
        [](std::uint32_t x) { return static_cast<std::uint32_t>(SintTexels[x]); },
    };
    Table = {};
    Indirect = {};
    Keys = {};
    for (std::uint32_t group = 0; group < 3; ++group) Keys[group] = 2u - group;
    for (std::uint32_t record = 0; record < 3; ++record) {
        const std::uint32_t entry = 2u - record;
        std::copy(images[record].begin(), images[record].end(), Indirect.data() + entry * 16u + 8u);
        const auto pointer = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Indirect.data() + entry * 16u + 16u));
        Table[record * (Stride / 4u) + 2u] = static_cast<std::uint32_t>(pointer);
        Table[record * (Stride / 4u) + 3u] = static_cast<std::uint32_t>(pointer >> 32u);
    }
    const auto indirect = RunIndirectRecords(device, IndirectRecordBackCode, 3);
    Require(!BindlessHeap() || indirect.bindlessHeap, "image table: a T# below the pointer in its record was not read through the bindless heap");
    Require(!Faulted(indirect) && indirect.log.find("BDA access failed") == std::string::npos, "image table: a T# 0x20 bytes below the pointer in its record faulted:\n" + indirect.log);
    for (std::uint32_t group = 0; group < 3; ++group) RequireRed(indirect, group, Lanes, texels[2u - group], "texels of a T# 0x20 bytes below the pointer in its record");
    std::puts("image table: a T# read at a negative offset from the pointer in its record samples its image");
}

enum class NestedCase { Basic, Large, Budget, SharedScan };
constexpr std::uint32_t NestedParentLimit = 524288u;
constexpr std::uint32_t NestedKeyLimit = 1048576u;

void RunNestedRecordTests(AgcDriver::VulkanDevice& device, NestedCase selected) {
    Fill();
    alignas(512) std::array<std::array<std::uint32_t, 64>, 2> records{};
    alignas(256) std::array<std::array<std::uint32_t, 16>, 2> palettes{};
    std::vector<std::uint32_t> extra;
    std::vector<std::uint32_t> wideRoots;
    std::uint32_t rootBytes = 64u;
    std::uint32_t rootLowBits = 0u;
    std::uint32_t keyLowBits = 0u;
    const std::array images{Image(FloatTexels.data(), Format32Float), Image(UintTexels.data(), Format32UInt), Image(SintTexels.data(), Format32SInt)};
    const std::array<std::function<std::uint32_t(std::uint32_t)>, 3> texels{
        [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[x]); },
        [](std::uint32_t x) { return UintTexels[x]; },
        [](std::uint32_t x) { return static_cast<std::uint32_t>(SintTexels[x]); },
    };
    Table = {};
    Keys = {};
    for (std::uint32_t outer = 0; outer < 2u; ++outer) {
        auto descriptor = Buffer(palettes[outer].data(), 1u);
        descriptor[1] |= 64u << 16u;
        std::copy(descriptor.begin(), descriptor.end(), records[outer].begin() + 40u);
        for (std::uint32_t inner = 0; inner < 2u; ++inner) {
            const auto& image = images[outer + inner];
            std::copy(image.begin(), image.end(), palettes[outer].begin() + inner * 8u);
        }
    }
    for (std::uint32_t record = 0; record < 3u; ++record) {
        const auto pointer = reinterpret_cast<std::uintptr_t>(records[record % 2u].data());
        Table[record * 4u + 2u] = static_cast<std::uint32_t>(pointer);
        Table[record * 4u + 3u] = static_cast<std::uint32_t>(pointer >> 32u);
    }
    auto phi = std::vector<std::uint32_t>(NestedRecordCode.begin(), NestedRecordCode.end());
    phi.insert(phi.begin() + 17u, {0xbf068011u, 0xbf840002u, 0xbeac03ffu, 0x000000eau});
    const auto run = [&](std::span<const std::uint32_t> code = NestedRecordCode, std::uint32_t waveSize = 64u, std::span<const AgcDriver::Graphics::GuestMemorySnapshot> snapshots = {}) {
        auto table = Buffer(Table.data(), rootBytes);
        if (!wideRoots.empty()) {
            table = Buffer(wideRoots.data(), static_cast<std::uint32_t>(wideRoots.size() / 4u));
            table[1] |= 16u << 16u;
            table[3] = 0x00005204u;
        }
        auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
        const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
        table[0] |= rootLowBits;
        keys[0] |= keyLowBits;
        std::copy(table.begin(), table.end(), Srt.begin());
        std::copy(keys.begin(), keys.end(), Srt.begin() + 4u);
        std::copy(output.begin(), output.end(), Srt.begin() + 8u);
        std::copy(PointClamp.begin(), PointClamp.end(), Srt.begin() + 12u);
        std::vector<ShaderRecompiler::MemoryRegion> memory{
            {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
            {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
            {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
            {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
            {reinterpret_cast<std::uintptr_t>(records.data()), std::as_bytes(std::span(records))},
            {reinterpret_cast<std::uintptr_t>(palettes.data()), std::as_bytes(std::span(palettes))},
        };
        if (!extra.empty()) memory.push_back({reinterpret_cast<std::uintptr_t>(extra.data()), std::as_bytes(std::span(extra))});
        if (!wideRoots.empty()) memory.push_back({reinterpret_cast<std::uintptr_t>(wideRoots.data()), std::as_bytes(std::span(wideRoots))});
        const auto inputTable = Table;
        const auto inputKeys = Keys;
        const auto inputRecords = records;
        const auto inputPalettes = palettes;
        const auto inputExtra = extra;
        const auto inputRoots = wideRoots;
        auto result = Execute(device, code, Srt.data(), memory, 4u, Lanes, waveSize, snapshots);
        Require(Table == inputTable && Keys == inputKeys && records == inputRecords && palettes == inputPalettes && extra == inputExtra && wideRoots == inputRoots, "nested image table: dispatch modified its input memory");
        Require(std::all_of(Output.begin() + 4u * Lanes * 4u, Output.end(), [](auto word) { return word == 0xdeadbeefu; }), "nested image table: dispatch wrote past its output");
        return result;
    };
    const std::array<std::uint32_t, 8> keys{0u, 0u, 0u, 1u, 1u, 0u, 1u, 1u};
    std::copy(keys.begin(), keys.end(), Keys.begin());
    Keys[8] = 3u;
    if (selected != NestedCase::Basic) {
        const auto putRoot = [&](std::uint32_t index, const void* pointer) {
            const auto address = reinterpret_cast<std::uintptr_t>(pointer);
            wideRoots[index * 4u + 2u] = static_cast<std::uint32_t>(address);
            wideRoots[index * 4u + 3u] = static_cast<std::uint32_t>(address >> 32u);
        };
        if (selected == NestedCase::Large) {
            constexpr std::uint32_t Parents = 0x54ffcu;
            constexpr std::uint32_t Children = 0x20000u;
            wideRoots.resize(Parents * 4u, 0u);
            putRoot(0u, records[0].data());
            putRoot(Parents - 1u, records[1].data());
            extra.resize(Children * 8u, 0u);
            std::copy(images[0].begin(), images[0].end(), extra.begin());
            std::copy(images[2].begin(), images[2].end(), extra.end() - 8u);
            auto descriptor = Buffer(extra.data(), 0x10000u);
            descriptor[1] |= 64u << 16u;
            descriptor[3] = 0x00005204u;
            std::copy(descriptor.begin(), descriptor.end(), records[1].begin() + 40u);
            Keys = {};
            for (std::uint32_t group = 0; group < 4u; ++group) {
                Keys[group * 2u] = Parents - 1u;
                Keys[group * 2u + 1u] = group % 2u == 0u ? Children - 1u : 0u;
            }
            const auto direct = run();
            Require(!Faulted(direct), "nested image table: the reported parent and child domains were truncated");
            for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(direct, group, Lanes, texels[group % 2u == 0u ? 2u : 0u], "nested image table: first and last keys of the reported domains");
            const auto merged = run(phi);
            Require(!Faulted(merged) && merged.words == direct.words, "nested image table: pointer Phi changed the large-domain readback");
            Require(merged.tableMap.size() < Children + 1024u, "nested image table: a Cartesian product was allocated");
            std::puts("nested image table: 348156 parents, 131072 inner keys and pointer Phi checked");
            return;
        }
        if (selected == NestedCase::SharedScan) {
            constexpr std::uint32_t Parents = NestedParentLimit / 2u + 1u;
            wideRoots.resize(Parents * 4u, 0u);
            putRoot(0u, records[0].data());
            putRoot(Parents - 1u, records[1].data());
            auto second = Buffer(palettes[0].data(), 1u);
            second[1] |= 64u << 16u;
            std::copy(second.begin(), second.end(), records[1].begin() + 44u);
            Keys = {};
            for (std::uint32_t group = 0; group < 4u; ++group) {
                Keys[group * 2u] = Parents - 1u;
                Keys[group * 2u + 1u] = group % 2u;
            }
            const auto siblings = run(NestedSiblingRecordCode);
            Require(!Faulted(siblings), "nested image table: a second V# behind the same parent records was charged for them again:\n" + siblings.log);
            for (std::uint32_t group = 0; group < 4u; ++group) {
                RequireRed(siblings, group, Lanes, texels[1u + group % 2u], "nested image table: first V# behind the last shared parent record");
                for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
                    const auto actual = siblings.words[(group * Lanes + lane) * 4u + 1u];
                    const auto expected = texels[group % 2u](lane % Width);
                    Require(actual == expected, "nested image table: second V# behind the last shared parent record: group " + std::to_string(group) + " lane " + std::to_string(lane) + " is " + Hex(actual) + ", expected " + Hex(expected));
                }
            }
            std::puts("nested image table: two V#s behind the same parent records share one scan budget");
            return;
        }
        wideRoots.resize((NestedParentLimit + 1u) * 4u, 0u);
        putRoot(0u, records[0].data());
        putRoot(NestedParentLimit, records[1].data());
        Keys = {};
        Keys[0] = NestedParentLimit;
        const auto parentBound = run();
        Require(Faulted(parentBound) && parentBound.log.find("outside the snapshot") != std::string::npos, "nested image table: a parent beyond the scan budget did not fault");
        Require(std::all_of(parentBound.words.begin(), parentBound.words.end(), [](auto word) { return word == 0xdeadbeefu; }), "nested image table: an uncaptured parent published copied output");
        putRoot(NestedParentLimit, records[0].data());
        const auto knownAlias = run();
        Require(!Faulted(knownAlias), "nested image table: a pointer already captured at another index was refused");
        RequireRed(knownAlias, 0u, Lanes, texels[0], "nested image table: captured pointer reached past the scanned prefix");
        wideRoots.clear();
        std::copy(keys.begin(), keys.end(), Keys.begin());
        std::fprintf(stderr, "nested image table: checking snapshot budget\n");
        extra.resize((NestedKeyLimit + 1u) * 8u, 0u);
        std::copy(images[0].begin(), images[0].end(), extra.begin());
        const auto large = Buffer(extra.data(), static_cast<std::uint32_t>(extra.size() * sizeof(std::uint32_t)));
        std::copy(large.begin(), large.end(), records[0].begin() + 40u);
        Keys[0] = 0u;
        Keys[1] = 0u;
        const auto shared = run();
        Require(!Faulted(shared), "nested image table: a child past the key budget starved a smaller one:\n" + shared.log);
        RequireRed(shared, 0u, Lanes, texels[0], "nested image table: first key of a child past the key budget");
        RequireRed(shared, 2u, Lanes, texels[1], "nested image table: first key of a child behind one past the key budget");
        RequireRed(shared, 3u, Lanes, texels[2], "nested image table: last key of a child behind one past the key budget");
        Keys[1] = NestedKeyLimit;
        const auto bounded = run();
        Keys[1] = 0u;
        Require(Faulted(bounded) && bounded.log.find("outside the snapshot") != std::string::npos, "nested image table: a key past its child's share did not fault:\n" + bounded.log);
        Require(bounded.tableMap.size() < NestedKeyLimit + 1024u, "nested image table: the two levels produced an unbounded map");
        Require(std::all_of(bounded.words.begin(), bounded.words.end(), [](auto word) { return word == 0xdeadbeefu; }), "nested image table: a dispatch outside the snapshot published copied output");
        std::copy(large.begin(), large.end(), records[1].begin() + 40u);
        const auto sharedBudget = run();
        Require(!Faulted(sharedBudget) && sharedBudget.tableMap.size() < NestedKeyLimit + 1024u, "nested image table: equal V#s consumed the snapshot budget twice");
        RequireRed(sharedBudget, 2u, Lanes, texels[0], "nested image table: aliased parent at the snapshot budget");
        std::puts("nested image table parent and child budgets checked");
        return;
    }
    const auto original = run();
    Require(!Faulted(original), "nested image table: valid independent keys faulted:\n" + original.log);
    const auto wave32 = run(NestedRecordCode, 32u);
    Require(!Faulted(wave32) && wave32.words == original.words, "nested image table: wave32 and wave64 disagree");
    Require(original.imageTableCount == 3u, "nested image table: duplicate descriptors did not share one image");
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(original, group, Lanes, texels[keys[group * 2u] + keys[group * 2u + 1u]], "nested image table independent keys");
    Require(original.imageTableReadRanges.size() == 1u, "nested image table: missing read ranges");
    const auto covers = [&](const void* pointer, std::size_t bytes) {
        const auto address = reinterpret_cast<std::uintptr_t>(pointer);
        return std::ranges::any_of(original.imageTableReadRanges[0], [&](const auto& range) { return address >= range.first && address - range.first <= range.second && bytes <= range.second - (address - range.first); });
    };
    for (std::uint32_t parent = 0; parent < 2u; ++parent) {
        Require(covers(records[parent].data() + 40u, 16u) && covers(palettes[parent].data(), 64u), "nested image table: a V# or its palette is absent from the write-overlap ranges");
    }
    auto consumer = std::vector<std::uint32_t>(NestedRecordCode.begin(), NestedRecordCode.end());
    consumer.insert(consumer.begin() + 30u, 0x7e0e0225u);
    const std::array<AgcDriver::Graphics::GuestMemorySnapshot, 2> live{{
        {reinterpret_cast<std::uintptr_t>(records.data()), std::as_bytes(std::span(records))},
        {reinterpret_cast<std::uintptr_t>(palettes.data()), std::as_bytes(std::span(palettes))},
    }};
    const auto consumed = run(consumer, 64u, live);
    Require(!Faulted(consumed) && !AddressFaulted(consumed), "nested image table: a T# with another consumer faulted:\n" + consumed.log);
    Require(consumed.imageTableCount == original.imageTableCount, "nested image table: a T# with another consumer was not bound through the image table");
    for (std::uint32_t group = 0; group < 4u; ++group) {
        const auto words = Group(consumed, group);
        const auto expected = Group(original, group);
        const auto& image = images[keys[group * 2u] + keys[group * 2u + 1u]];
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            Require(std::equal(words.begin() + lane * 4u, words.begin() + lane * 4u + 3u, expected.begin() + lane * 4u) && words[lane * 4u + 3u] == image[1], "nested image table: a T# with another consumer: group " + std::to_string(group) + " lane " + std::to_string(lane) + " alpha is " + Hex(words[lane * 4u + 3u]) + ", expected the T#'s dword 1 " + Hex(image[1]));
        }
    }
    for (std::uint32_t lowBits = 1u; lowBits < 4u; ++lowBits) {
        const auto with = " with a base " + std::to_string(lowBits) + " bytes past a dword";
        const auto check = [&](const std::string& what) {
            const auto unaligned = run();
            Require(!Faulted(unaligned), "nested image table: " + what + with + " faulted:\n" + unaligned.log);
            Require(unaligned.words == original.words, "nested image table: " + what + with + " was not read from the dword below");
        };
        for (auto& record : records) record[40] |= lowBits;
        check("a nested V#");
        for (auto& record : records) record[40] &= ~3u;
        rootLowBits = lowBits;
        check("the record table");
        rootLowBits = 0u;
        keyLowBits = lowBits;
        check("the key buffer");
        keyLowBits = 0u;
        const auto mapped = records[0];
        records[0][40] = 0xfffff000u | lowBits;
        records[0][41] |= 0xffffu;
        for (std::uint32_t group = 0; group < 4u; ++group) Keys[group * 2u] = 1u;
        const auto unselected = run();
        Require(!Faulted(unselected), "nested image table: an unselected unmapped nested V#" + with + " faulted:\n" + unselected.log);
        for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(unselected, group, Lanes, texels[1u + Keys[group * 2u + 1u]], "nested image table: beside an unmapped nested V#" + with);
        std::copy(keys.begin(), keys.end(), Keys.begin());
        const auto selectedUnmapped = run();
        Require(Faulted(selectedUnmapped) && selectedUnmapped.log.find("unmapped") != std::string::npos, "nested image table: a selected unmapped nested V#" + with + " did not fault:\n" + selectedUnmapped.log);
        Require(std::all_of(selectedUnmapped.words.begin(), selectedUnmapped.words.end(), [](auto word) { return word == 0xdeadbeefu; }), "nested image table: a selected unmapped nested V#" + with + " published copied output");
        records[0] = mapped;
    }
    auto loop = std::vector<std::uint32_t>(NestedRecordCode.begin(), NestedRecordCode.end() - 1u);
    const auto secondLow = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(records[1].data()));
    loop.insert(loop.end(), {0xbf06ff2cu, secondLow, 0xbf850003u, 0xbeac03ffu, secondLow, 0xbf82ffe7u, 0xbf810000u});
    for (std::uint32_t group = 0; group < 4u; ++group) Keys[group * 2u] = 0u;
    const auto carried = run(loop);
    Require(!Faulted(carried), "nested image table: a valid pointer carried around a loop faulted");
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(carried, group, Lanes, texels[1u + Keys[group * 2u + 1u]], "nested image table: the pointer selected on the back edge");
    auto loopFault = loop;
    loopFault[37] = 0xeau;
    loopFault[40] = 0xeau;
    const auto rejectedLoop = run(loopFault);
    Require(Faulted(rejectedLoop) && std::all_of(rejectedLoop.words.begin(), rejectedLoop.words.end(), [](auto word) { return word == 0xdeadbeefu; }), "nested image table: an invalid back-edge pointer committed partial output");
    std::copy(keys.begin(), keys.end(), Keys.begin());
    std::copy(images[0].begin(), images[0].end(), palettes[1].begin());
    const auto edited = run();
    Require(!Faulted(edited) && Group(edited, 2) == Group(original, 0) && Group(edited, 3) == Group(original, 3), "nested image table: changing only a child map retained a stale invocation");
    Require(edited.artifactId == original.artifactId, "nested image table: editing a child map recompiled the shader");
    std::copy(images[1].begin(), images[1].end(), palettes[1].begin());
    Keys[0] = 2u;
    const auto alias = run();
    Require(!Faulted(alias) && Group(alias, 0) == Group(original, 0), "nested image table: an aliased parent changed the result");
    std::copy_n(records[0].begin() + 40u, 4u, records[1].begin() + 40u);
    const auto moved = run();
    Require(!Faulted(moved) && Group(moved, 2) == Group(original, 0) && Group(moved, 3) == Group(original, 1), "nested image table: replacing the nested V# retained stale texels");
    Require(moved.artifactId == original.artifactId, "nested image table: moving a descriptor recompiled the shader");
    Keys[0] = 3u;
    const auto unmapped = run();
    Require(Faulted(unmapped) && unmapped.log.find("unmapped") != std::string::npos, "nested image table: an unreadable parent did not fault:\n" + unmapped.log);
    Require(std::all_of(unmapped.words.begin(), unmapped.words.end(), [](auto word) { return word == 0xdeadbeefu; }), "nested image table: a faulting dispatch published copied output");
    Keys[0] = 0u;
    Keys[1] = 2u;
    const auto outside = run();
    const auto outsideWords = Group(outside, 0);
    Require(!Faulted(outside) && std::all_of(outsideWords.begin(), outsideWords.end(), [](auto word) { return word == 0u; }), "nested image table: a scalar load past the nested buffer did not read zeros");
    Keys[1] = 0x08000000u;
    const auto wrapped = run();
    Require(!Faulted(wrapped) && Group(wrapped, 0) == Group(original, 0), "nested image table: the inner offset did not wrap at 32 bits");
    Keys[1] = 0u;
    records[0][43] |= 1u << 30u;
    const auto notBuffer = run();
    Require(Faulted(notBuffer) && notBuffer.log.find("not a buffer") != std::string::npos, "nested image table: a non-buffer parent was accepted:\n" + notBuffer.log);
    records[0][43] &= ~(1u << 30u);
    rootBytes = 0u;
    const auto empty = run();
    Require(Faulted(empty) && empty.log.find("unmapped") != std::string::npos, "nested image table: an empty pointer dictionary did not fault");
    rootBytes = 64u;
    const auto originalHigh = Table[7];
    const auto originalLow = Table[6];
    Table[6] = Table[2];
    Table[7] = 0xffffffffu;
    Keys = {};
    Keys[8] = 1u;
    const auto highControl = run();
    Require(!Faulted(highControl), "nested image table: a different high pointer word rejected the valid pointer");
    RequireRed(highControl, 0u, Lanes, texels[0], "nested image table: low-word alias control");
    Keys[0] = 1u;
    const auto highFault = run();
    Require(Faulted(highFault) && highFault.log.find("unmapped") != std::string::npos, "nested image table: the high pointer word was ignored");
    Table[7] = 0xfffffffeu;
    const auto movedFault = run();
    Require(Faulted(movedFault) && movedFault.log.find("unmapped") != std::string::npos, "nested image table: a changed poison pointer reused a stale map");
    Table[6] = originalLow;
    Table[7] = originalHigh;
    std::copy(keys.begin(), keys.end(), Keys.begin());
    for (std::uint32_t group = 0; group < 4u; ++group) Keys[group * 2u] = 1u;
    const auto phiValid = run(phi);
    Require(!Faulted(phiValid), "nested image table: a captured pointer selected through Phi faulted");
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(phiValid, group, Lanes, texels[Keys[group * 2u + 1u]], "nested image table: Phi-selected pointer");
    Keys[0] = 0u;
    auto guardedPhi = phi;
    guardedPhi.insert(guardedPhi.begin() + 32u, {0xbf068011u, 0xbf850008u});
    const auto inactivePhi = run(guardedPhi);
    Require(!Faulted(inactivePhi), "nested image table: an inactive image access reported the uncaptured Phi arm");
    const auto inactiveWords = Group(inactivePhi, 0u);
    Require(std::all_of(inactiveWords.begin(), inactiveWords.end(), [](auto word) { return word == 0xdeadbeefu; }), "nested image table: the inactive image arm wrote output");
    for (std::uint32_t group = 1u; group < 4u; ++group) Require(Group(inactivePhi, group) == Group(phiValid, group), "nested image table: guarding the uncaptured arm changed active groups");
    const auto phiFault = run(phi);
    Require(Faulted(phiFault) && phiFault.log.find("outside the snapshot") != std::string::npos, "nested image table: the uncaptured Phi arm was assumed unreachable");
    Require(std::all_of(phiFault.words.begin(), phiFault.words.end(), [](auto word) { return word == 0xdeadbeefu; }), "nested image table: an uncaptured pointer published copied output");
    Require(phiFault.artifactId == phiValid.artifactId, "nested image table: the pointer choice was specialized on the CPU");
    std::puts("nested image table independent keys, alias, descriptor replacement, faults and budget checked");
}

void RunPointerChainRecordTests(AgcDriver::VulkanDevice& device) {
    Fill();
    const auto floatImage = Image(FloatTexels.data(), Format32Float);
    const auto uintImage = Image(UintTexels.data(), Format32UInt);
    const auto sintImage = Image(SintTexels.data(), Format32SInt);
    const std::array<std::array<std::uint32_t, 4>, 3> images{floatImage, uintImage, sintImage};
    const std::array<std::function<std::uint32_t(std::uint32_t)>, 3> texels{
        [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[x]); },
        [](std::uint32_t x) { return UintTexels[x]; },
        [](std::uint32_t x) { return static_cast<std::uint32_t>(SintTexels[x]); },
    };
    const std::array<const char*, 3> names{"float", "uint", "sint"};
    const auto store = [](std::uint32_t* at, const void* pointer) {
        const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer));
        at[0] = static_cast<std::uint32_t>(address);
        at[1] = static_cast<std::uint32_t>(address >> 32u);
    };

    Table = {};
    Indirect = {};
    Links = {};
    Keys = {};
    for (std::uint32_t group = 0; group < 3; ++group) Keys[group] = 2u - group;
    for (std::uint32_t record = 0; record < 3; ++record) {
        const std::uint32_t entry = 2u - record;
        std::copy(images[record].begin(), images[record].end(), Indirect.data() + entry * 16u + 8u);
        store(Links.data() + record * 8u + 4u, Indirect.data() + entry * 16u);
        store(Table.data() + record * (Stride / 4u) + 2u, Links.data() + record * 8u);
    }
    const auto chained = RunIndirectRecords(device, PointerChainRecordCode, 3);
    Require(!Faulted(chained), "image table: a T# behind two pointers from its record faulted:\n" + chained.log);
    Require(chained.bindlessHeap || chained.imageTableCount == 3u, "image table: T#s behind two pointers from their records do not hold one element per distinct T# (" + std::to_string(chained.imageTableCount) + ")");
    for (std::uint32_t group = 0; group < 3; ++group) RequireRed(chained, group, Lanes, texels[2u - group], std::string(names[2u - group]) + " texels of a T# behind two pointers from its record");

    for (const bool linked : {false, true}) {
        for (std::uint32_t lowBits = 1u; lowBits < 4u; ++lowBits) {
            const auto word = [&](std::uint32_t record) -> std::uint32_t& { return linked ? Links[record * 8u + 4u] : Table[record * (Stride / 4u) + 2u]; };
            for (std::uint32_t record = 0; record < 3; ++record) word(record) |= lowBits;
            const auto unaligned = RunIndirectRecords(device, PointerChainRecordCode, 3);
            for (std::uint32_t record = 0; record < 3; ++record) word(record) &= ~3u;
            const auto with = std::string("image table: the ") + (linked ? "second" : "first") + " pointer of a chain " + std::to_string(lowBits) + " bytes past a dword";
            Require(!BindlessHeap() || unaligned.bindlessHeap, with + " was not read through the bindless heap");
            Require(!Faulted(unaligned), with + " faulted:\n" + unaligned.log);
            for (std::uint32_t group = 0; group < 3; ++group) RequireRed(unaligned, group, Lanes, texels[2u - group], with + ": texels");
        }
    }

    store(Links.data() + 8u + 4u, Indirect.data() + 2u * 16u);
    const auto relinked = RunIndirectRecords(device, PointerChainRecordCode, 3);
    RequireRed(relinked, 1, Lanes, texels[0], "float texels after record 1's second pointer moved to another T#");

    void* reserved = nullptr;
#ifdef _WIN32
    reserved = VirtualAlloc(nullptr, 65536, MEM_RESERVE, PAGE_NOACCESS);
#else
    reserved = mmap(nullptr, 65536, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (reserved == MAP_FAILED) reserved = nullptr;
#endif
    Require(reserved != nullptr, "cannot reserve an inaccessible range");
    const auto kept = std::array{Table[Stride / 4u + 2u], Table[Stride / 4u + 3u]};
    const auto lost = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(reserved));
    Table[Stride / 4u + 2u] = static_cast<std::uint32_t>(lost);
    Table[Stride / 4u + 3u] = static_cast<std::uint32_t>(lost >> 32u);
    const auto cut = RunIndirectRecords(device, PointerChainRecordCutCode, 3);
    Require(!Faulted(cut) && cut.log.find("BDA access failed") == std::string::npos, "image table: an unmapped link in a record's pointer chain selected with EXEC clear faulted:\n" + cut.log);
    if (BindlessHeap()) {
        const auto active = RunIndirectRecords(device, PointerChainRecordCode, 3);
        Require(active.bindlessHeap && UnmappedBdaFault(active, lost + 16u, 25u * sizeof(std::uint32_t)), "image table (bindless heap): an unmapped link in a record's pointer chain selected with EXEC set did not fault:\n" + active.log);
    }
    Table[Stride / 4u + 2u] = kept[0];
    Table[Stride / 4u + 3u] = kept[1];
#ifdef _WIN32
    VirtualFree(reserved, 0, MEM_RELEASE);
#else
    munmap(reserved, 65536);
#endif
}

void RunNestedSamplerTests(AgcDriver::VulkanDevice& device) {
    Fill();
    alignas(512) std::array<std::array<std::uint32_t, 64>, 2> records{};
    alignas(256) std::array<std::array<std::uint32_t, 16>, 2> palettes{};
    std::vector<std::uint32_t> extra;
    const std::array<std::array<std::array<std::uint32_t, 4>, 2>, 2> samplers{{{PointWrap, PointClamp}, {PointClamp, PointWrap}}};
    Table = {};
    Keys = {};
    for (std::uint32_t outer = 0; outer < 2u; ++outer) {
        auto descriptor = Buffer(palettes[outer].data(), 1u);
        descriptor[1] |= 64u << 16u;
        std::copy(descriptor.begin(), descriptor.end(), records[outer].begin() + 40u);
        for (std::uint32_t inner = 0; inner < 2u; ++inner) std::copy(samplers[outer][inner].begin(), samplers[outer][inner].end(), palettes[outer].begin() + inner * 4u);
    }
    for (std::uint32_t record = 0; record < 3u; ++record) {
        const auto pointer = reinterpret_cast<std::uintptr_t>(records[record % 2u].data());
        Table[record * 4u + 2u] = static_cast<std::uint32_t>(pointer);
        Table[record * 4u + 3u] = static_cast<std::uint32_t>(pointer >> 32u);
    }
    const auto image = Image(FloatTexels.data(), Format32Float);
    const auto run = [&](std::span<const std::uint32_t> code = NestedSamplerCode, std::uint32_t waveSize = 64u, std::span<const AgcDriver::Graphics::GuestMemorySnapshot> snapshots = {}) {
        const auto table = Buffer(Table.data(), 64u);
        const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
        const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
        Srt = {};
        std::copy(table.begin(), table.end(), Srt.begin());
        std::copy(keys.begin(), keys.end(), Srt.begin() + 4u);
        std::copy(output.begin(), output.end(), Srt.begin() + 8u);
        std::copy(image.begin(), image.end(), Srt.begin() + 12u);
        std::vector<ShaderRecompiler::MemoryRegion> memory{
            {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
            {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
            {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
            {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
            {reinterpret_cast<std::uintptr_t>(records.data()), std::as_bytes(std::span(records))},
            {reinterpret_cast<std::uintptr_t>(palettes.data()), std::as_bytes(std::span(palettes))},
        };
        if (!extra.empty()) memory.push_back({reinterpret_cast<std::uintptr_t>(extra.data()), std::as_bytes(std::span(extra))});
        const auto inputTable = Table;
        const auto inputKeys = Keys;
        const auto inputRecords = records;
        const auto inputPalettes = palettes;
        const auto inputExtra = extra;
        auto result = Execute(device, code, Srt.data(), memory, 4u, Lanes, waveSize, snapshots);
        Require(Table == inputTable && Keys == inputKeys && records == inputRecords && palettes == inputPalettes && extra == inputExtra, "nested sampler table: dispatch modified its input memory");
        Require(std::all_of(Output.begin() + 4u * Lanes * 4u, Output.end(), [](auto word) { return word == 0xdeadbeefu; }), "nested sampler table: dispatch wrote past its output");
        return result;
    };
    const auto sampled = [&](std::uint32_t record, std::uint32_t child) {
        const bool wrap = samplers[record % 2u][child] == PointWrap;
        return std::function<std::uint32_t(std::uint32_t)>([wrap](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[wrap ? x : Width - 1u]); });
    };
    const auto untouched = [](const Outcome& outcome) { return std::all_of(outcome.words.begin(), outcome.words.end(), [](auto word) { return word == 0xdeadbeefu; }); };
    const std::array<std::uint32_t, 8> keys{0u, 0u, 0u, 1u, 1u, 0u, 1u, 1u};
    std::copy(keys.begin(), keys.end(), Keys.begin());
    const auto original = run();
    Require(!Faulted(original), "nested sampler table: valid independent keys faulted:\n" + original.log);
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(original, group, Lanes, sampled(keys[group * 2u], keys[group * 2u + 1u]), "nested sampler table: the sampler selected through record, pointer and V#");
    const auto wave32 = run(NestedSamplerCode, 32u);
    Require(!Faulted(wave32) && wave32.words == original.words, "nested sampler table: wave32 and wave64 disagree");
    auto adjusted = std::vector<std::uint32_t>(NestedSamplerCode.begin(), NestedSamplerCode.end());
    *std::find(adjusted.begin(), adjusted.end(), 0xf09c0f08u) = 0xf0800f09u;
    adjusted.insert(std::find(adjusted.begin(), adjusted.end(), 0xf428080cu) + 2, {0x7d8a0080u, 0x872eff6au, 0x000000ffu, 0x8f2e8c2eu, 0x88232e23u});
    const auto adjustedRun = run(adjusted);
    Require(!Faulted(adjustedRun) && adjustedRun.words == original.words, "nested sampler table: a reserved fourth-word adjustment changed the sample through a runtime V#: " + adjustedRun.log);
    std::copy(PointWrap.begin(), PointWrap.end(), palettes[1].begin());
    const auto edited = run();
    Require(!Faulted(edited) && Group(edited, 2) == Group(original, 0) && Group(edited, 3) == Group(original, 3), "nested sampler table: changing only a child S# retained a stale sampler");
    Require(edited.artifactId == original.artifactId, "nested sampler table: editing a child S# recompiled the shader");
    std::copy(PointClamp.begin(), PointClamp.end(), palettes[1].begin());
    Keys[0] = 3u;
    const auto unmapped = run();
    Require(Faulted(unmapped) && unmapped.log.find("unmapped") != std::string::npos, "nested sampler table: an unreadable parent did not fault:\n" + unmapped.log);
    Require(untouched(unmapped), "nested sampler table: a faulting dispatch published copied output");
    Keys[0] = 0u;
    records[0][43] |= 1u << 30u;
    const auto notBuffer = run();
    Require(Faulted(notBuffer) && notBuffer.log.find("not a buffer") != std::string::npos, "nested sampler table: a non-buffer parent was accepted:\n" + notBuffer.log);
    Require(untouched(notBuffer), "nested sampler table: a non-buffer parent published copied output");
    records[0][43] &= ~(1u << 30u);
    const auto savedRecords = records;
    std::copy_n(records[0].begin() + 40u, 4u, records[1].begin() + 40u);
    const auto moved = run();
    Require(!Faulted(moved) && Group(moved, 2) == Group(original, 0) && Group(moved, 3) == Group(original, 1), "nested sampler table: replacing the nested V# retained a stale sampler");
    Require(moved.artifactId == original.artifactId && moved.tableMap.size() < original.tableMap.size(), "nested sampler table: equal V#s did not share one child table");
    records = savedRecords;
    auto consumer = std::vector<std::uint32_t>(NestedSamplerCode.begin(), NestedSamplerCode.end());
    consumer.insert(consumer.begin() + 31u, 0x7e0e0221u);
    const std::array<AgcDriver::Graphics::GuestMemorySnapshot, 2> live{{
        {reinterpret_cast<std::uintptr_t>(records.data()), std::as_bytes(std::span(records))},
        {reinterpret_cast<std::uintptr_t>(palettes.data()), std::as_bytes(std::span(palettes))},
    }};
    const auto consumed = run(consumer, 64u, live);
    Require(!Faulted(consumed) && !AddressFaulted(consumed), "nested sampler table: an S# with another consumer faulted:\n" + consumed.log);
    auto adjustedConsumer = adjusted;
    adjustedConsumer.insert(std::find(adjustedConsumer.begin(), adjustedConsumer.end(), 0xf0800f09u) + 2, 0x7e0e0221u);
    const auto adjustedConsumed = run(adjustedConsumer, 64u, live);
    Require(!Faulted(adjustedConsumed) && !AddressFaulted(adjustedConsumed) && adjustedConsumed.words == consumed.words, "nested sampler table: an adjusted S# with another consumer changed the sample or the consumer: " + adjustedConsumed.log);
    for (std::uint32_t group = 0; group < 4u; ++group) {
        const auto words = Group(consumed, group);
        const auto expected = Group(original, group);
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            const auto sampler = samplers[keys[group * 2u] % 2u][keys[group * 2u + 1u]];
            Require(std::equal(words.begin() + lane * 4u, words.begin() + lane * 4u + 3u, expected.begin() + lane * 4u) && words[lane * 4u + 3u] == sampler[1], "nested sampler table: an S# with another consumer: group " + std::to_string(group) + " lane " + std::to_string(lane) + " alpha is " + Hex(words[lane * 4u + 3u]) + ", expected the S#'s dword 1 " + Hex(sampler[1]));
        }
    }
    auto phi = std::vector<std::uint32_t>(NestedSamplerCode.begin(), NestedSamplerCode.end());
    phi.insert(phi.begin() + 17u, {0xbf068011u, 0xbf840002u, 0xbeac03ffu, 0x000000eau});
    for (std::uint32_t group = 0; group < 4u; ++group) Keys[group * 2u] = 1u;
    const auto phiValid = run(phi);
    Require(!Faulted(phiValid), "nested sampler table: a captured pointer selected through Phi faulted:\n" + phiValid.log);
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(phiValid, group, Lanes, sampled(1u, Keys[group * 2u + 1u]), "nested sampler table: Phi-selected pointer");
    Keys[0] = 0u;
    const auto phiFault = run(phi);
    Require(Faulted(phiFault) && phiFault.log.find("outside the snapshot") != std::string::npos, "nested sampler table: an uncaptured pointer did not fault:\n" + phiFault.log);
    Require(untouched(phiFault), "nested sampler table: an uncaptured pointer published copied output");
    Require(phiFault.artifactId == phiValid.artifactId, "nested sampler table: the pointer choice was specialized on the CPU");
    std::copy(keys.begin(), keys.end(), Keys.begin());
    extra.assign(320u * 4u, 0u);
    for (std::uint32_t entry = 0; entry < 320u; ++entry) {
        std::copy(PointWrap.begin(), PointWrap.end(), extra.begin() + entry * 4u);
        extra[entry * 4u + 1u] |= entry;
        extra[entry * 4u + 2u] |= 1u << 26u;
    }
    const auto many = Buffer(extra.data(), static_cast<std::uint32_t>(extra.size() * sizeof(std::uint32_t)));
    std::copy(many.begin(), many.end(), records[0].begin() + 40u);
    Keys[1] = 319u;
    auto unkeyed = std::vector<std::uint32_t>(NestedSamplerCode.begin(), NestedSamplerCode.end());
    unkeyed.insert(unkeyed.begin() + 14u, {0x8714ff14u, 0x000001ffu});
    const auto overBudget = run(unkeyed);
    Require(Faulted(overBudget) && overBudget.log.find("over budget") != std::string::npos, "nested sampler table: an S# past the sampler budget did not fault:\n" + overBudget.log);
    Require(untouched(overBudget), "nested sampler table: an S# past the sampler budget published copied output");
    extra.assign((NestedKeyLimit + 1u) * 4u, 0u);
    std::copy(PointClamp.begin(), PointClamp.end(), extra.begin());
    const auto large = Buffer(extra.data(), static_cast<std::uint32_t>(extra.size() * sizeof(std::uint32_t)));
    std::copy(large.begin(), large.end(), records[0].begin() + 40u);
    Keys[1] = 0u;
    const auto shared = run();
    Require(!Faulted(shared), "nested sampler table: a child past the key budget starved a smaller one:\n" + shared.log);
    RequireRed(shared, 0u, Lanes, sampled(0u, 1u), "nested sampler table: first key of a child past the key budget");
    RequireRed(shared, 2u, Lanes, sampled(1u, 0u), "nested sampler table: first key of a child behind one past the key budget");
    RequireRed(shared, 3u, Lanes, sampled(1u, 1u), "nested sampler table: last key of a child behind one past the key budget");
    Keys[1] = NestedKeyLimit;
    const auto bounded = run();
    Keys[1] = 0u;
    Require(Faulted(bounded) && bounded.log.find("outside the snapshot") != std::string::npos, "nested sampler table: a key past its child's share did not fault:\n" + bounded.log);
    Require(bounded.tableMap.size() < NestedKeyLimit + 1024u, "nested sampler table: the two levels produced an unbounded map");
    Require(untouched(bounded), "nested sampler table: a dispatch outside the snapshot published copied output");
    std::copy(large.begin(), large.end(), records[1].begin() + 40u);
    const auto sharedBudget = run();
    Require(!Faulted(sharedBudget) && sharedBudget.tableMap.size() < NestedKeyLimit + 1024u, "nested sampler table: equal V#s consumed the snapshot budget twice");
    for (std::uint32_t group = 0; group < 4u; ++group) {
        const bool clamp = keys[group * 2u + 1u] == 0u;
        RequireRed(sharedBudget, group, Lanes, [clamp](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[clamp ? Width - 1u : x]); }, "nested sampler table: aliased parent at the snapshot budget");
    }
    std::puts("nested sampler table: S# through record, pointer and V# checked on wave64 and wave32, with sharing and budgets");
}

void RunPointerSamplerTests(AgcDriver::VulkanDevice& device) {
    Fill();
    alignas(256) std::array<std::array<std::uint32_t, 64>, 2> records{};
    const std::array<std::array<std::uint32_t, 4>, 2> samplers{PointWrap, PointClamp};
    Table = {};
    Keys = {};
    const std::array images{Image(FloatTexels.data(), Format32Float), Image(OtherFloatTexels.data(), Format32Float)};
    for (std::uint32_t record = 0; record < 2u; ++record) {
        std::copy(samplers[record].begin(), samplers[record].end(), records[record].begin() + 8u);
        std::copy(images[record].begin(), images[record].end(), records[record].begin() + 16u);
    }
    for (std::uint32_t record = 0; record < 3u; ++record) {
        const auto pointer = reinterpret_cast<std::uintptr_t>(records[record % 2u].data());
        Table[record * 4u + 2u] = static_cast<std::uint32_t>(pointer);
        Table[record * 4u + 3u] = static_cast<std::uint32_t>(pointer >> 32u);
    }
    auto root = images[0];
    std::uint32_t tableType = 0u;
    const auto run = [&](std::span<const std::uint32_t> code, std::uint32_t waveSize = 64u) {
        auto table = Buffer(Table.data(), 64u);
        table[3] |= tableType;
        const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
        const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
        Srt = {};
        std::copy(table.begin(), table.end(), Srt.begin());
        std::copy(keys.begin(), keys.end(), Srt.begin() + 4u);
        std::copy(output.begin(), output.end(), Srt.begin() + 8u);
        std::copy(root.begin(), root.end(), Srt.begin() + 12u);
        const std::vector<ShaderRecompiler::MemoryRegion> memory{
            {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
            {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
            {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
            {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
            {reinterpret_cast<std::uintptr_t>(records.data()), std::as_bytes(std::span(records))},
        };
        const auto inputTable = Table;
        const auto inputKeys = Keys;
        const auto inputRecords = records;
        auto result = Execute(device, code, Srt.data(), memory, 4u, Lanes, waveSize);
        Require(Table == inputTable && Keys == inputKeys && records == inputRecords, "pointer sampler table: dispatch modified its input memory");
        Require(std::all_of(Output.begin() + 4u * Lanes * 4u, Output.end(), [](auto word) { return word == 0xdeadbeefu; }), "pointer sampler table: dispatch wrote past its output");
        return result;
    };
    const auto sampled = [](bool wrap) {
        return std::function<std::uint32_t(std::uint32_t)>([wrap](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[wrap ? x : Width - 1u]); });
    };
    const auto untouched = [](const Outcome& outcome) { return std::all_of(outcome.words.begin(), outcome.words.end(), [](auto word) { return word == 0xdeadbeefu; }); };
    const std::array<std::uint32_t, 4> keys{1u, 2u, 1u, 2u};
    for (std::uint32_t group = 0; group < 4u; ++group) Keys[group * 2u] = keys[group];
    const auto direct = run(PointerSamplerCode);
    Require(!Faulted(direct), "pointer sampler table: an S# read through a record's pointer faulted:\n" + direct.log);
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(direct, group, Lanes, sampled(keys[group] % 2u == 0u), "pointer sampler table: the S# read through the record's pointer");
    auto phi = std::vector<std::uint32_t>(PointerSamplerCode.begin(), PointerSamplerCode.end());
    phi.insert(phi.begin() + 14u, {0xbf068011u, 0xbf840002u, 0xbeac03ffu, 0x000000eau});
    const auto original = run(phi);
    Require(!Faulted(original) && original.words == direct.words, "pointer sampler table: a captured pointer selected through Phi changed the result:\n" + original.log);
    const auto wave32 = run(phi, 32u);
    Require(!Faulted(wave32) && wave32.words == original.words, "pointer sampler table: wave32 and wave64 disagree");
    std::copy(PointWrap.begin(), PointWrap.end(), records[1].begin() + 8u);
    const auto edited = run(phi);
    Require(!Faulted(edited) && Group(edited, 0) == Group(original, 1) && Group(edited, 2) == Group(original, 3), "pointer sampler table: changing an S# retained a stale sampler");
    Require(edited.artifactId == original.artifactId, "pointer sampler table: editing an S# recompiled the shader");
    std::copy(PointClamp.begin(), PointClamp.end(), records[1].begin() + 8u);
    Keys[0] = 0u;
    const auto uncaptured = run(phi);
    Require(Faulted(uncaptured) && uncaptured.log.find("outside the snapshot") != std::string::npos, "pointer sampler table: an uncaptured pointer did not fault:\n" + uncaptured.log);
    Require(untouched(uncaptured), "pointer sampler table: an uncaptured pointer published copied output");
    Require(uncaptured.artifactId == original.artifactId, "pointer sampler table: the pointer choice was specialized on the CPU");
    auto alias = phi;
    alias[17] = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(records[1].data()));
    const auto aliased = run(alias);
    Require(!Faulted(aliased) && Group(aliased, 0) == Group(original, 0) && Group(aliased, 1) == Group(original, 1), "pointer sampler table: a Phi constant naming another captured pointer did not read that pointer's S#:\n" + aliased.log);
    Keys[0] = 3u;
    const auto unmapped = run(phi);
    Require(Faulted(unmapped) && unmapped.log.find("unmapped") != std::string::npos, "pointer sampler table: a null pointer did not fault:\n" + unmapped.log);
    Require(untouched(unmapped), "pointer sampler table: a null pointer published copied output");
    Keys[0] = 1u;
    tableType = 1u << 30u;
    const auto notBuffer = run(phi);
    Require(Faulted(notBuffer) && notBuffer.log.find("not a buffer") != std::string::npos, "pointer sampler table: a non-buffer record table was accepted:\n" + notBuffer.log);
    Require(untouched(notBuffer), "pointer sampler table: a non-buffer record table published copied output");
    tableType = 0u;
    struct Registration {
        void* data;
        Registration(void* data, std::size_t bytes) : data(data) { GuestAllocations::Mutation().Add(data, bytes, true, true, true); }
        ~Registration() { GuestAllocations::Mutation().Remove(data); }
    };
    {
        const Registration registered(records.data(), sizeof(records));
        auto consumer = phi;
        consumer.insert(consumer.begin() + 30u, 0x7e0e0221u);
        const auto shared = run(consumer);
        Require(!Faulted(shared), "pointer sampler table: an S# with another consumer faulted:\n" + shared.log);
        for (std::uint32_t group = 0; group < 4u; ++group) {
            auto expected = Group(original, group);
            for (std::uint32_t lane = 0; lane < Lanes; ++lane) expected[lane * 4u + 3u] = samplers[keys[group] % 2u][1];
            Require(Group(shared, group) == expected, "pointer sampler table: an S# with another consumer read the wrong words");
        }
    }
    root = PointWrap;
    auto imagePhi = std::vector<std::uint32_t>(PointerImageCode.begin(), PointerImageCode.end());
    imagePhi.insert(imagePhi.begin() + 14u, {0xbf068011u, 0xbf840002u, 0xbeac03ffu, 0x000000eau});
    const auto imageDirect = run(PointerImageCode);
    const auto imageMerged = run(imagePhi);
    Require(!Faulted(imageDirect) && !Faulted(imageMerged) && imageMerged.words == imageDirect.words, "pointer image table: a captured pointer selected through Phi changed the result:\n" + imageMerged.log);
    for (std::uint32_t group = 0; group < 4u; ++group) {
        const bool other = keys[group] % 2u != 0u;
        RequireRed(imageMerged, group, Lanes, [other](std::uint32_t x) { return std::bit_cast<std::uint32_t>(other ? OtherFloatTexels[x] : FloatTexels[x]); }, "pointer image table: the T# read through a Phi-selected pointer");
    }
    Keys[0] = 0u;
    const auto imageFault = run(imagePhi);
    Require(Faulted(imageFault) && imageFault.log.find("outside the snapshot") != std::string::npos && untouched(imageFault), "pointer image table: an uncaptured pointer did not fault:\n" + imageFault.log);
    std::puts("pointer sampler table: S# and T# through a record pointer whose low word passes a Phi checked on wave64 and wave32");
}

void RunPointerArmTests(AgcDriver::VulkanDevice& device, bool copies) {
    Fill();
    alignas(256) std::array<std::array<std::uint32_t, 64>, 2> records{};
    Table = {};
    Keys = {};
    const std::array images{Image(FloatTexels.data(), Format32Float), Image(OtherFloatTexels.data(), Format32Float)};
    for (std::uint32_t record = 0; record < 2u; ++record) std::copy(images[record].begin(), images[record].end(), records[record].begin() + 16u);
    for (std::uint32_t record = 0; record < 3u; ++record) {
        const auto pointer = reinterpret_cast<std::uintptr_t>(records[record % 2u].data());
        Table[record * 4u + 2u] = static_cast<std::uint32_t>(pointer);
        Table[record * 4u + 3u] = static_cast<std::uint32_t>(pointer >> 32u);
    }
    const std::span<const std::uint32_t> code = copies ? std::span<const std::uint32_t>(PointerCopiesCode) : std::span<const std::uint32_t>(PointerBallotCode);
    const std::string name = copies ? "pointer table with a second record read" : "pointer table with a lane-mask arm";
    const auto run = [&] {
        const auto table = Buffer(Table.data(), 64u);
        const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
        const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
        Srt = {};
        std::copy(table.begin(), table.end(), Srt.begin());
        std::copy(keys.begin(), keys.end(), Srt.begin() + 4u);
        std::copy(output.begin(), output.end(), Srt.begin() + 8u);
        std::copy(PointWrap.begin(), PointWrap.end(), Srt.begin() + 12u);
        const std::vector<ShaderRecompiler::MemoryRegion> memory{
            {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
            {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
            {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
            {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
            {reinterpret_cast<std::uintptr_t>(records.data()), std::as_bytes(std::span(records))},
        };
        const auto inputTable = Table;
        const auto inputRecords = records;
        auto result = Execute(device, code, Srt.data(), memory, 4u, Lanes, 64u);
        Require(Table == inputTable && records == inputRecords, name + ": dispatch modified its input memory");
        Require(std::all_of(Output.begin() + 4u * Lanes * 4u, Output.end(), [](auto word) { return word == 0xdeadbeefu; }), name + ": dispatch wrote past its output");
        return result;
    };
    const std::array<std::array<std::uint32_t, 2>, 4> keys{{{1u, 2u}, {2u, 1u}, {1u, 1u}, {2u, 2u}}};
    for (std::uint32_t group = 0; group < 4u; ++group) {
        Keys[group * 4u] = keys[group][0];
        Keys[group * 4u + 1u] = keys[group][1];
    }
    const auto sampled = [&keys](std::uint32_t group, std::uint32_t flip) {
        return std::function<std::uint32_t(std::uint32_t)>([&keys, group, flip](std::uint32_t x) {
            const auto key = keys[group][x < 32u ? 0u : 1u] ^ flip;
            return std::bit_cast<std::uint32_t>(key % 2u != 0u ? OtherFloatTexels[x] : FloatTexels[x]);
        });
    };
    const auto untouched = [](const Outcome& outcome) { return std::all_of(outcome.words.begin(), outcome.words.end(), [](auto word) { return word == 0xdeadbeefu; }); };
    const auto taken = run();
    Require(!Faulted(taken), name + ": the record's pointer faulted:\n" + taken.log);
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(taken, group, Lanes, sampled(group, 0u), name + ": the T# read through the record's pointer in a waterfall loop");
    const auto outside = [&](std::uint32_t arm, const std::string& what) {
        Keys[2] = arm;
        const auto faulted = run();
        Keys[2] = 0u;
        Require(Faulted(faulted) && faulted.log.find("outside the snapshot") != std::string::npos, name + ": " + what + " did not fault as outside the snapshot:\n" + faulted.log);
        Require(untouched(faulted), name + ": " + what + " published copied output");
        Require(faulted.artifactId == taken.artifactId, name + ": " + what + " recompiled the shader");
    };
    outside(1u, "a constant pointer word");
    outside(3u, "a second constant pointer word");
    if (!copies) {
        outside(2u, "a lane-mask pointer word");
        std::puts("pointer table with a lane-mask arm: a T# through a record pointer whose low word passes nested Phis with constants and a Ballot word checked, and the Ballot word faults outside the snapshot");
        return;
    }
    Keys[2] = 2u;
    const auto again = run();
    Require(!Faulted(again) && again.words == taken.words, name + ": a second read of the same record changed the result:\n" + again.log);
    Keys[3] = 3u;
    const auto flipped = run();
    Keys[2] = 0u;
    Keys[3] = 0u;
    Require(!Faulted(flipped) && flipped.artifactId == taken.artifactId, name + ": a second read of another record faulted or recompiled:\n" + flipped.log);
    RequireRed(flipped, 0u, Lanes, sampled(0u, 3u), name + ": the T# behind the other record's pointer word");
    for (std::uint32_t group = 1; group < 4u; ++group) Require(Group(flipped, group) == Group(taken, group), name + ": a group that kept its record changed its result");
    std::puts("pointer table with a second record read: a T# through a record pointer whose low word passes a second read keyed by another lane checked, by the pointer's value");
}

enum class PointerMask { LaneAnd, High, HighSecond, HighSecondLane, LaneNot };

void RunPointerMaskTests(AgcDriver::VulkanDevice& device, PointerMask shape) {
    Fill();
    alignas(256) std::array<std::array<std::uint32_t, 64>, 2> records{};
    alignas(256) std::array<std::uint32_t, 16> second{};
    Table = {};
    Keys = {};
    const std::array images{Image(FloatTexels.data(), Format32Float), Image(OtherFloatTexels.data(), Format32Float)};
    for (std::uint32_t record = 0; record < 2u; ++record) std::copy(images[record].begin(), images[record].end(), records[record].begin() + 16u);
    const std::uint32_t pointerWord = shape == PointerMask::LaneNot ? 0u : 2u;
    for (std::uint32_t record = 0; record < 3u; ++record) {
        const auto pointer = reinterpret_cast<std::uintptr_t>(records[record % 2u].data());
        Table[record * 4u + pointerWord] = static_cast<std::uint32_t>(pointer);
        Table[record * 4u + pointerWord + 1u] = static_cast<std::uint32_t>(pointer >> 32u);
    }
    const auto secondBuffer = Buffer(second.data() + 8u, 32u);
    std::copy(secondBuffer.begin(), secondBuffer.end(), second.begin());
    std::span<const std::uint32_t> code = shape == PointerMask::LaneAnd ? std::span<const std::uint32_t>(PointerLaneAndCode) : shape == PointerMask::High ? std::span<const std::uint32_t>(PointerHighCode) : shape == PointerMask::LaneNot ? std::span<const std::uint32_t>(PointerLaneNotCode) : shape == PointerMask::HighSecondLane ? std::span<const std::uint32_t>(PointerHighSecondLaneCode) : std::span<const std::uint32_t>(PointerHighSecondCode);
    const std::string name = shape == PointerMask::LaneAnd ? "pointer table with lane-mask ANDs" : shape == PointerMask::High ? "pointer table with a high-word Phi" : shape == PointerMask::LaneNot ? "pointer table with a lane bit cleared from a lane mask" : shape == PointerMask::HighSecondLane ? "pointer table with a second-buffer high word under a lane-mask low word" : "pointer table with a high word from a second buffer";
    const auto run = [&] {
        const auto table = Buffer(Table.data(), 64u);
        const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
        const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
        const auto secondAddress = reinterpret_cast<std::uintptr_t>(second.data());
        Srt = {};
        std::copy(table.begin(), table.end(), Srt.begin());
        std::copy(keys.begin(), keys.end(), Srt.begin() + 4u);
        std::copy(output.begin(), output.end(), Srt.begin() + 8u);
        std::copy(PointWrap.begin(), PointWrap.end(), Srt.begin() + 12u);
        Srt[16] = static_cast<std::uint32_t>(secondAddress);
        Srt[17] = static_cast<std::uint32_t>(secondAddress >> 32u);
        const std::vector<ShaderRecompiler::MemoryRegion> memory{
            {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
            {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
            {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
            {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
            {reinterpret_cast<std::uintptr_t>(records.data()), std::as_bytes(std::span(records))},
            {secondAddress, std::as_bytes(std::span(second))},
        };
        const auto inputTable = Table;
        const auto inputRecords = records;
        auto result = Execute(device, code, Srt.data(), memory, 4u, Lanes, 64u);
        Require(Table == inputTable && records == inputRecords, name + ": dispatch modified its input memory");
        Require(std::all_of(Output.begin() + 4u * Lanes * 4u, Output.end(), [](auto word) { return word == 0xdeadbeefu; }), name + ": dispatch wrote past its output");
        return result;
    };
    const std::array<std::array<std::uint32_t, 2>, 4> keys{{{1u, 2u}, {2u, 1u}, {1u, 1u}, {2u, 2u}}};
    for (std::uint32_t group = 0; group < 4u; ++group) {
        Keys[group * 8u] = keys[group][0];
        Keys[group * 8u + 1u] = keys[group][1];
    }
    const auto sampled = [&keys](std::uint32_t group) {
        return std::function<std::uint32_t(std::uint32_t)>([&keys, group](std::uint32_t x) {
            const auto key = keys[group][x < 32u ? 0u : 1u];
            return std::bit_cast<std::uint32_t>(key % 2u != 0u ? OtherFloatTexels[x] : FloatTexels[x]);
        });
    };
    const auto untouched = [](const Outcome& outcome) { return std::all_of(outcome.words.begin(), outcome.words.end(), [](auto word) { return word == 0xdeadbeefu; }); };
    const auto taken = run();
    Require(!Faulted(taken), name + ": the record's pointer faulted:\n" + taken.log);
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(taken, group, Lanes, sampled(group), name + ": the T# read through the record's pointer in a waterfall loop");
    const bool recordsBelow4GiB = (reinterpret_cast<std::uintptr_t>(records.data()) >> 32u) == 0u;
    const auto outside = [&](std::uint32_t selector, std::uint32_t arm, std::uint32_t variant, const std::string& what) {
        Keys[selector] = arm;
        Keys[5] = variant;
        const auto faulted = run();
        Keys[selector] = 0u;
        Keys[5] = 0u;
        const bool nullPointer = recordsBelow4GiB && faulted.log.find("selected the descriptor at 0x0: unmapped") != std::string::npos;
        Require(Faulted(faulted) && (faulted.log.find("outside the snapshot") != std::string::npos || nullPointer), name + ": " + what + " did not fault as outside the snapshot, or as unmapped at a null pointer:\n" + faulted.log);
        Require(untouched(faulted), name + ": " + what + " published copied output");
        Require(faulted.artifactId == taken.artifactId, name + ": " + what + " recompiled the shader");
    };
    outside(2u, 1u, 0u, "a constant low word");
    if (shape == PointerMask::LaneAnd) {
        outside(2u, 2u, 0u, "a lane-mask Phi ANDed with a lane mask");
        outside(2u, 2u, 1u, "the other lane-mask word ANDed with a lane mask");
        outside(2u, 3u, 0u, "a record word ANDed with a lane mask");
        std::puts("pointer table with lane-mask ANDs: a T# through a record pointer whose low word passes Phis of lane-mask ANDs checked, and every masked word faults outside the snapshot");
        return;
    }
    if (shape == PointerMask::LaneNot) {
        outside(2u, 2u, 0u, "a lane mask whose handled lane's bit s_not and s_and cleared");
        outside(2u, 2u, 1u, "a lane mask whose handled lane's bit s_andn2 cleared");
        std::puts("pointer table with a lane bit cleared from a lane mask: a T# through a record pointer whose low word passes Phis of a zero and of a lane mask without the handled lane's bit checked, and every masked word faults outside the snapshot");
        return;
    }
    outside(3u, 1u, 0u, "a constant high word");
    if (shape == PointerMask::HighSecondLane) outside(3u, 3u, 0u, "a lane-mask low word with a high word from the second buffer");
    Keys[3] = 2u;
    const auto again = run();
    Keys[5] = 3u;
    const auto flipped = run();
    Keys[3] = 0u;
    Keys[5] = 0u;
    Require(!Faulted(again) && again.words == taken.words && again.artifactId == taken.artifactId, name + ": a second read of the same record's high word changed the result:\n" + again.log);
    Require(!Faulted(flipped) && flipped.words == taken.words && flipped.artifactId == taken.artifactId, name + ": the high word of the neighbouring record changed the result:\n" + flipped.log);
    if (shape == PointerMask::HighSecondLane) {
        std::puts("pointer table with a second-buffer high word under a lane-mask low word: a T# through a record pointer whose high word reads a second buffer only on the edge whose low word is a lane mask checked, and that pair faults outside the snapshot");
        return;
    }
    std::puts("pointer table with a high-word Phi: a T# through a record pointer whose high word passes a Phi of reads under other keys and a constant checked, by the pointer's value");
}

void RunPointerVsharpTests(AgcDriver::VulkanDevice& device) {
    Fill();
    alignas(256) std::array<std::array<std::uint32_t, 64>, 2> records{};
    alignas(256) std::array<std::array<std::uint32_t, 16>, 2> palettes{};
    Table = {};
    Keys = {};
    const std::array images{Image(FloatTexels.data(), Format32Float), Image(OtherFloatTexels.data(), Format32Float), Image(UintTexels.data(), Format32UInt)};
    const std::array<std::function<std::uint32_t(std::uint32_t)>, 3> texels{
        [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[x]); },
        [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(OtherFloatTexels[x]); },
        [](std::uint32_t x) { return UintTexels[x]; },
    };
    for (std::uint32_t outer = 0; outer < 2u; ++outer) {
        auto descriptor = Buffer(palettes[outer].data(), 1u);
        descriptor[1] |= 64u << 16u;
        std::copy(descriptor.begin(), descriptor.end(), records[outer].begin() + 40u);
        for (std::uint32_t inner = 0; inner < 2u; ++inner) std::copy(images[outer + inner].begin(), images[outer + inner].end(), palettes[outer].begin() + inner * 8u);
    }
    const auto link = [&](std::uint32_t record, std::uint32_t target) {
        const auto pointer = reinterpret_cast<std::uintptr_t>(records[target].data());
        Table[record * 4u + 2u] = static_cast<std::uint32_t>(pointer);
        Table[record * 4u + 3u] = static_cast<std::uint32_t>(pointer >> 32u);
    };
    for (std::uint32_t record = 0; record < 3u; ++record) link(record, record % 2u);
    const auto run = [&] {
        const auto table = Buffer(Table.data(), 64u);
        const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
        const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
        Srt = {};
        std::copy(table.begin(), table.end(), Srt.begin());
        std::copy(keys.begin(), keys.end(), Srt.begin() + 4u);
        std::copy(output.begin(), output.end(), Srt.begin() + 8u);
        std::copy(PointWrap.begin(), PointWrap.end(), Srt.begin() + 12u);
        const std::span<const std::uint32_t> code(PointerVsharpSelectCode);
        const std::vector<ShaderRecompiler::MemoryRegion> memory{
            {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
            {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
            {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
            {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
            {reinterpret_cast<std::uintptr_t>(records.data()), std::as_bytes(std::span(records))},
            {reinterpret_cast<std::uintptr_t>(palettes.data()), std::as_bytes(std::span(palettes))},
        };
        const auto inputTable = Table;
        const auto inputRecords = records;
        const auto inputPalettes = palettes;
        auto result = Execute(device, code, Srt.data(), memory, 4u, Lanes, 64u);
        Require(Table == inputTable && records == inputRecords && palettes == inputPalettes, "pointer V# table: dispatch modified its input memory");
        Require(std::all_of(Output.begin() + 4u * Lanes * 4u, Output.end(), [](auto word) { return word == 0xdeadbeefu; }), "pointer V# table: dispatch wrote past its output");
        return result;
    };
    const std::array<std::array<std::uint32_t, 3>, 4> keys{{{1u, 2u, 0u}, {2u, 1u, 1u}, {1u, 1u, 1u}, {2u, 2u, 0u}}};
    for (std::uint32_t group = 0; group < 4u; ++group) {
        Keys[group * 8u] = keys[group][0];
        Keys[group * 8u + 1u] = keys[group][1];
        Keys[group * 8u + 3u] = keys[group][2];
    }
    std::array<std::uint32_t, 3> targets{0u, 1u, 0u};
    const auto sampled = [&](std::uint32_t group) {
        return std::function<std::uint32_t(std::uint32_t)>([&, group](std::uint32_t x) {
            const auto record = keys[group][x < 32u ? 0u : 1u];
            return texels[targets[record] + keys[group][2]](x);
        });
    };
    const auto taken = run();
    Require(!Faulted(taken), "pointer V# table: the T# read through the V# behind the record's pointer faulted:\n" + taken.log);
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(taken, group, Lanes, sampled(group), "pointer V# table: the T# read through the V# behind the record's pointer in a waterfall loop");
    link(1u, 0u);
    targets[1] = 0u;
    const auto moved = run();
    Require(!Faulted(moved), "pointer V# table: the T# behind a moved record pointer faulted:\n" + moved.log);
    Require(moved.artifactId == taken.artifactId, "pointer V# table: moving a record's pointer recompiled the shader");
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(moved, group, Lanes, sampled(group), "pointer V# table: the T# after record 1's pointer moved to the other V#");
    std::puts("pointer V# table: a T# read through a V# loaded through a record pointer keyed by a first-lane read of a select checked, by the records' values");
}

void RunPointerHopTests(AgcDriver::VulkanDevice& device) {
    Fill();
    alignas(256) std::array<std::array<std::uint32_t, 64>, 2> links{};
    alignas(256) std::array<std::array<std::uint32_t, 256>, 2> targets{};
    Table = {};
    Keys = {};
    const std::array images{Image(FloatTexels.data(), Format32Float), Image(OtherFloatTexels.data(), Format32Float)};
    const auto link = [&](std::uint32_t from, std::uint32_t to) {
        const auto pointer = reinterpret_cast<std::uintptr_t>(targets[to].data());
        links[from][0] = static_cast<std::uint32_t>(pointer);
        links[from][1] = static_cast<std::uint32_t>(pointer >> 32u);
    };
    for (std::uint32_t target = 0; target < 2u; ++target) {
        std::copy(images[target].begin(), images[target].end(), targets[target].begin() + 0x340u / 4u);
        link(target, target);
    }
    for (std::uint32_t record = 0; record < 3u; ++record) {
        const auto pointer = reinterpret_cast<std::uintptr_t>(links[record % 2u].data());
        Table[record * 4u + 2u] = static_cast<std::uint32_t>(pointer);
        Table[record * 4u + 3u] = static_cast<std::uint32_t>(pointer >> 32u);
    }
    const std::string name = "pointer table with a pointer hop";
    const auto run = [&] {
        const auto table = Buffer(Table.data(), 64u);
        const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
        const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
        Srt = {};
        std::copy(table.begin(), table.end(), Srt.begin());
        std::copy(keys.begin(), keys.end(), Srt.begin() + 4u);
        std::copy(output.begin(), output.end(), Srt.begin() + 8u);
        std::copy(PointWrap.begin(), PointWrap.end(), Srt.begin() + 12u);
        const std::span<const std::uint32_t> code(PointerHopCode);
        const std::vector<ShaderRecompiler::MemoryRegion> memory{
            {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
            {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
            {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
            {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
            {reinterpret_cast<std::uintptr_t>(links.data()), std::as_bytes(std::span(links))},
            {reinterpret_cast<std::uintptr_t>(targets.data()), std::as_bytes(std::span(targets))},
        };
        const auto inputTable = Table;
        const auto inputLinks = links;
        const auto inputTargets = targets;
        auto result = Execute(device, code, Srt.data(), memory, 4u, Lanes, 64u);
        Require(Table == inputTable && links == inputLinks && targets == inputTargets, name + ": dispatch modified its input memory");
        Require(std::all_of(Output.begin() + 4u * Lanes * 4u, Output.end(), [](auto word) { return word == 0xdeadbeefu; }), name + ": dispatch wrote past its output");
        return result;
    };
    const std::array<std::array<std::uint32_t, 2>, 4> keys{{{1u, 2u}, {2u, 1u}, {1u, 1u}, {2u, 2u}}};
    for (std::uint32_t group = 0; group < 4u; ++group) {
        Keys[group * 4u] = keys[group][0];
        Keys[group * 4u + 1u] = keys[group][1];
    }
    std::array<std::uint32_t, 2> targetOf{0u, 1u};
    const auto sampled = [&](std::uint32_t group) {
        return std::function<std::uint32_t(std::uint32_t)>([&, group](std::uint32_t x) {
            const auto record = keys[group][x < 32u ? 0u : 1u];
            return std::bit_cast<std::uint32_t>(targetOf[record % 2u] != 0u ? OtherFloatTexels[x] : FloatTexels[x]);
        });
    };
    const auto untouched = [](const Outcome& outcome) { return std::all_of(outcome.words.begin(), outcome.words.end(), [](auto word) { return word == 0xdeadbeefu; }); };
    const auto taken = run();
    Require(!Faulted(taken), name + ": the T# behind the record pointer's hop faulted:\n" + taken.log);
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(taken, group, Lanes, sampled(group), name + ": the T# read through the pointer loaded from the record's pointer in a waterfall loop");
    const auto outside = [&](std::uint32_t arm, const std::string& what) {
        Keys[2] = arm;
        const auto faulted = run();
        Keys[2] = 0u;
        Require(Faulted(faulted) && faulted.log.find("outside the snapshot") != std::string::npos, name + ": " + what + " did not fault as outside the snapshot:\n" + faulted.log);
        Require(untouched(faulted), name + ": " + what + " published copied output");
        Require(faulted.artifactId == taken.artifactId, name + ": " + what + " recompiled the shader");
    };
    outside(1u, "a constant pointer word");
    outside(2u, "a lane-mask pointer word");
    link(1u, 0u);
    targetOf[1] = 0u;
    const auto moved = run();
    Require(!Faulted(moved), name + ": the T# behind a moved hop faulted:\n" + moved.log);
    Require(moved.artifactId == taken.artifactId, name + ": moving the pointer behind a record's pointer recompiled the shader");
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(moved, group, Lanes, sampled(group), name + ": the T# after the pointer behind record 1's pointer moved to the other T#");
    std::puts("pointer table with a pointer hop: a T# read through a pointer loaded from a record pointer whose low word passes Phis with a constant and a Ballot word checked, by the records' values");
}

void RunPointerChaseTests(AgcDriver::VulkanDevice& device) {
    Fill();
    alignas(256) std::array<std::array<std::uint32_t, 64>, 4> nodes{};
    alignas(256) std::array<std::array<std::uint32_t, 64>, 4> links{};
    alignas(256) std::array<std::uint32_t, 64> unsnapshotted{};
    Table = {};
    Keys = {};
    const std::array images{Image(FloatTexels.data(), Format32Float), Image(OtherFloatTexels.data(), Format32Float)};
    const std::array<std::uint32_t, 4> imageOf{0u, 1u, 0u, 0u};
    std::array<std::uint32_t, 4> next{};
    const auto address = [](const void* data) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data)); };
    const auto chase = [&](std::uint32_t from, std::uint32_t to, std::uint32_t* link) {
        link[0] = static_cast<std::uint32_t>(address(nodes[to].data()));
        link[1] = static_cast<std::uint32_t>(address(nodes[to].data()) >> 32u);
        const auto descriptor = Buffer(link, 8u);
        std::copy(descriptor.begin(), descriptor.end(), nodes[from].begin() + 0x60u / 4u);
        next[from] = to;
    };
    for (std::uint32_t node = 0; node < 4u; ++node) {
        std::copy(images[imageOf[node]].begin(), images[imageOf[node]].end(), nodes[node].begin());
        chase(node, node == 3u ? 3u : (node + 1u) % 3u, links[node].data());
    }
    const std::array<std::uint32_t, 4> recordNode{2u, 0u, 1u, 2u};
    for (std::uint32_t record = 0; record < 4u; ++record) {
        Table[record * 4u + 2u] = static_cast<std::uint32_t>(address(nodes[recordNode[record]].data()));
        Table[record * 4u + 3u] = static_cast<std::uint32_t>(address(nodes[recordNode[record]].data()) >> 32u);
    }
    const std::string name = "pointer table with a conditional V# chase";
    struct Registration {
        void* data;
        Registration(void* data, std::size_t bytes) : data(data) { GuestAllocations::Mutation().Add(data, bytes, true, true, true); }
        ~Registration() { GuestAllocations::Mutation().Remove(data); }
    };
    const Registration registeredNodes(nodes.data(), sizeof(nodes));
    const Registration registeredLinks(links.data(), sizeof(links));
    const Registration registeredUnsnapshotted(unsnapshotted.data(), sizeof(unsnapshotted));
    const auto run = [&](std::span<const std::uint32_t> code) {
        const auto table = Buffer(Table.data(), 64u);
        const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
        const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
        Srt = {};
        std::copy(table.begin(), table.end(), Srt.begin());
        std::copy(keys.begin(), keys.end(), Srt.begin() + 4u);
        std::copy(output.begin(), output.end(), Srt.begin() + 8u);
        std::copy(PointWrap.begin(), PointWrap.end(), Srt.begin() + 12u);
        const std::vector<ShaderRecompiler::MemoryRegion> memory{
            {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
            {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
            {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
            {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
            {reinterpret_cast<std::uintptr_t>(nodes.data()), std::as_bytes(std::span(nodes))},
            {reinterpret_cast<std::uintptr_t>(links.data()), std::as_bytes(std::span(links))},
        };
        const auto inputTable = Table;
        const auto inputNodes = nodes;
        const auto inputLinks = links;
        auto result = Execute(device, code, Srt.data(), memory, 4u, Lanes, 64u);
        Require(Table == inputTable && nodes == inputNodes && links == inputLinks, name + ": dispatch modified its input memory");
        Require(std::all_of(Output.begin() + 4u * Lanes * 4u, Output.end(), [](auto word) { return word == 0xdeadbeefu; }), name + ": dispatch wrote past its output");
        return result;
    };
    const std::array<std::array<std::uint32_t, 2>, 4> keys{{{1u, 2u}, {2u, 1u}, {1u, 1u}, {2u, 2u}}};
    for (std::uint32_t group = 0; group < 4u; ++group) {
        Keys[group * 4u] = keys[group][0];
        Keys[group * 4u + 1u] = keys[group][1];
        Keys[group * 4u + 2u] = group;
    }
    const auto sampled = [&](std::uint32_t group) {
        return std::function<std::uint32_t(std::uint32_t)>([&, group](std::uint32_t x) {
            auto node = recordNode[keys[group][x < 32u ? 0u : 1u]];
            for (std::uint32_t step = 0; step < 2u; ++step) {
                if ((group >> step) & 1u) node = next[node];
            }
            return std::bit_cast<std::uint32_t>(imageOf[node] != 0u ? OtherFloatTexels[x] : FloatTexels[x]);
        });
    };
    const auto untouched = [](const Outcome& outcome) { return std::all_of(outcome.words.begin(), outcome.words.end(), [](auto word) { return word == 0xdeadbeefu; }); };
    const auto taken = run(PointerChaseCode);
    Require(!Faulted(taken), name + ": the T# at the end of the chase faulted:\n" + taken.log);
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(taken, group, Lanes, sampled(group), name + ": the T# at the pointer reached by the chase steps taken in group " + std::to_string(group));
    chase(0u, 3u, links[0].data());
    const auto moved = run(PointerChaseCode);
    Require(!Faulted(moved), name + ": the T# behind a moved chase link faulted:\n" + moved.log);
    Require(moved.artifactId == taken.artifactId, name + ": moving a chased link recompiled the shader");
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(moved, group, Lanes, sampled(group), name + ": the T# after node 0's link moved to node 3 in group " + std::to_string(group));
    for (std::uint32_t lowBits = 1u; lowBits < 4u; ++lowBits) {
        for (auto& node : nodes) node[0x60u / 4u] |= lowBits;
        const auto rounded = run(PointerChaseCode);
        for (auto& node : nodes) node[0x60u / 4u] &= ~3u;
        Require(!Faulted(rounded), name + ": V#s with a base " + std::to_string(lowBits) + " bytes past a dword on the steps taken faulted:\n" + rounded.log);
        Require(rounded.words == moved.words, name + ": V#s with a base " + std::to_string(lowBits) + " bytes past a dword were not read from the dword below");
    }
    chase(0u, 1u, links[0].data());
    chase(1u, 3u, unsnapshotted.data());
    const auto outside = run(PointerChaseCode);
    Require(Faulted(outside) && outside.log.find("outside the snapshot") != std::string::npos, name + ": a link outside the snapshot did not fault as outside the snapshot:\n" + outside.log);
    Require(untouched(outside), name + ": a link outside the snapshot published copied output");
    Require(outside.artifactId == taken.artifactId, name + ": a link outside the snapshot recompiled the shader");
    chase(1u, 2u, links[1].data());
    const std::array<std::array<std::uint32_t, 2>, 4> speculativeKeys{{{1u, 2u}, {2u, 1u}, {1u, 1u}, {1u, 1u}}};
    for (std::uint32_t group = 0; group < 4u; ++group) {
        Keys[group * 4u] = speculativeKeys[group][0];
        Keys[group * 4u + 1u] = speculativeKeys[group][1];
    }
    nodes[2][0x60u / 4u] += 1u;
    const auto unaligned = run(PointerChaseCode);
    Require(!Faulted(unaligned), name + ": a V# with an unaligned base on a step no group takes stopped the dispatch:\n" + unaligned.log);
    Require(std::ranges::none_of(unaligned.imageTableRanges, [](const auto& range) { return (range.first & 3u) != 0u; }), name + ": the snapshot read guest memory through a V# with an unaligned base on a step no group takes");
    for (std::uint32_t group = 0; group < 4u; ++group) {
        const auto expected = std::function<std::uint32_t(std::uint32_t)>([&, group](std::uint32_t x) {
            auto node = recordNode[speculativeKeys[group][x < 32u ? 0u : 1u]];
            for (std::uint32_t step = 0; step < 2u; ++step) {
                if ((group >> step) & 1u) node = next[node];
            }
            return std::bit_cast<std::uint32_t>(imageOf[node] != 0u ? OtherFloatTexels[x] : FloatTexels[x]);
        });
        RequireRed(unaligned, group, Lanes, expected, name + ": the T# beside a V# with an unaligned base on a step no group takes, in group " + std::to_string(group));
    }
    chase(2u, 0u, links[2].data());
    for (std::uint32_t group = 0; group < 4u; ++group) {
        Keys[group * 4u] = keys[group][0];
        Keys[group * 4u + 1u] = keys[group][1];
    }
    std::puts("pointer table with a conditional V# chase: a T# at a record pointer chased up to twice through a V# at the pointer plus 0x60 checked for every taken and skipped step, a moved link, a link outside the snapshot and a V# with an unaligned base on a step no group takes");
}

void RunPointerChaseDirectTests(AgcDriver::VulkanDevice& device) {
    Fill();
    alignas(256) std::array<std::array<std::uint32_t, 64>, 4> nodes{};
    alignas(256) std::array<std::uint32_t, 64> unsnapshotted{};
    Table = {};
    Keys = {};
    const std::array images{Image(FloatTexels.data(), Format32Float), Image(OtherFloatTexels.data(), Format32Float)};
    const std::array<std::uint32_t, 4> imageOf{0u, 1u, 0u, 0u};
    std::array<std::uint32_t, 4> next{};
    const auto address = [](const void* data) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data)); };
    const auto link = [&](std::uint32_t from, const void* to) {
        nodes[from][0x60u / 4u] = static_cast<std::uint32_t>(address(to));
        nodes[from][0x68u / 4u] = static_cast<std::uint32_t>(address(to) >> 32u);
    };
    const auto chase = [&](std::uint32_t from, std::uint32_t to) {
        link(from, nodes[to].data());
        next[from] = to;
    };
    for (std::uint32_t node = 0; node < 4u; ++node) {
        std::copy(images[imageOf[node]].begin(), images[imageOf[node]].end(), nodes[node].begin());
        chase(node, node == 3u ? 3u : (node + 1u) % 3u);
    }
    std::copy(images[1].begin(), images[1].end(), unsnapshotted.begin());
    const std::array<std::uint32_t, 4> recordNode{2u, 0u, 1u, 2u};
    for (std::uint32_t record = 0; record < 4u; ++record) {
        Table[record * 4u + 2u] = static_cast<std::uint32_t>(address(nodes[recordNode[record]].data()));
        Table[record * 4u + 3u] = static_cast<std::uint32_t>(address(nodes[recordNode[record]].data()) >> 32u);
    }
    const std::string name = "pointer table with a conditional direct pointer chase";
    struct Registration {
        void* data;
        Registration(void* data, std::size_t bytes) : data(data) { GuestAllocations::Mutation().Add(data, bytes, true, true, true); }
        ~Registration() { GuestAllocations::Mutation().Remove(data); }
    };
    const Registration registeredNodes(nodes.data(), sizeof(nodes));
    const Registration registeredUnsnapshotted(unsnapshotted.data(), sizeof(unsnapshotted));
    const auto run = [&](std::span<const std::uint32_t> code) {
        const auto table = Buffer(Table.data(), 64u);
        const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
        const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
        Srt = {};
        std::copy(table.begin(), table.end(), Srt.begin());
        std::copy(keys.begin(), keys.end(), Srt.begin() + 4u);
        std::copy(output.begin(), output.end(), Srt.begin() + 8u);
        std::copy(PointWrap.begin(), PointWrap.end(), Srt.begin() + 12u);
        const std::vector<ShaderRecompiler::MemoryRegion> memory{
            {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
            {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
            {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
            {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
            {reinterpret_cast<std::uintptr_t>(nodes.data()), std::as_bytes(std::span(nodes))},
        };
        const auto inputTable = Table;
        const auto inputNodes = nodes;
        auto result = Execute(device, code, Srt.data(), memory, 4u, Lanes, 64u);
        Require(Table == inputTable && nodes == inputNodes, name + ": dispatch modified its input memory");
        Require(std::all_of(Output.begin() + 4u * Lanes * 4u, Output.end(), [](auto word) { return word == 0xdeadbeefu; }), name + ": dispatch wrote past its output");
        return result;
    };
    const std::array<std::array<std::uint32_t, 2>, 4> keys{{{1u, 2u}, {2u, 1u}, {1u, 1u}, {2u, 2u}}};
    for (std::uint32_t group = 0; group < 4u; ++group) {
        Keys[group * 4u] = keys[group][0];
        Keys[group * 4u + 1u] = keys[group][1];
        Keys[group * 4u + 2u] = group;
    }
    const auto sampled = [&](std::uint32_t group) {
        return std::function<std::uint32_t(std::uint32_t)>([&, group](std::uint32_t x) {
            auto node = recordNode[keys[group][x < 32u ? 0u : 1u]];
            for (std::uint32_t step = 0; step < 2u; ++step) {
                if ((group >> step) & 1u) node = next[node];
            }
            return std::bit_cast<std::uint32_t>(imageOf[node] != 0u ? OtherFloatTexels[x] : FloatTexels[x]);
        });
    };
    const auto untouched = [](const Outcome& outcome) { return std::all_of(outcome.words.begin(), outcome.words.end(), [](auto word) { return word == 0xdeadbeefu; }); };
    const auto taken = run(PointerChaseDirectCode);
    Require(!Faulted(taken), name + ": the T# at the end of the chase faulted:\n" + taken.log);
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(taken, group, Lanes, sampled(group), name + ": the T# at the pointer reached by the chase steps taken in group " + std::to_string(group));
    chase(0u, 3u);
    const auto moved = run(PointerChaseDirectCode);
    Require(!Faulted(moved), name + ": the T# behind a moved chase link faulted:\n" + moved.log);
    Require(moved.artifactId == taken.artifactId, name + ": moving a chased link recompiled the shader");
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(moved, group, Lanes, sampled(group), name + ": the T# after node 0's link moved to node 3 in group " + std::to_string(group));
    chase(0u, 1u);
    link(1u, unsnapshotted.data());
    const auto outside = run(PointerChaseDirectCode);
    Require(Faulted(outside), name + ": a link to a node outside the snapshot did not fault:\n" + outside.log);
    Require(untouched(outside), name + ": a link to a node outside the snapshot published copied output");
    Require(outside.artifactId == taken.artifactId, name + ": a link to a node outside the snapshot recompiled the shader");
    std::puts("pointer table with a conditional direct pointer chase: a T# at a record pointer chased up to twice through the pointer whose low and high words are loaded at the pointer plus 0x60 and 0x68 checked for every taken and skipped step, a moved link and a link to a node outside the snapshot");
}

alignas(256) std::array<std::array<float, Width * Height>, 12> ChaseNodeTexels{};
alignas(256) std::array<std::uint32_t, 47u + 6u * 5u> PointerChaseFiveCode{};
alignas(256) std::array<std::uint32_t, 47u + 6u * 8u> PointerChaseEightCode{};
alignas(256) std::array<std::uint32_t, 47u + 6u * 9u> PointerChaseNineCode{};

// PointerChaseDeepCode with its step block (words 32-37: test bit `step` of s18, then load the next pointer
// at the pointer plus 0x60) repeated once per step, and the waterfall loop's branch moved back over the added blocks.
void BuildPointerChaseStepsCode(std::span<std::uint32_t> code, std::uint32_t steps) {
    constexpr std::uint32_t head = 32u;
    constexpr std::uint32_t block = 6u;
    constexpr std::uint32_t tail = 62u;
    constexpr std::uint32_t branch = 68u - tail;
    std::copy_n(PointerChaseDeepCode.begin(), head, code.begin());
    for (std::uint32_t step = 0; step < steps; ++step) {
        std::copy_n(PointerChaseDeepCode.begin() + head, block, code.begin() + head + step * block);
        code[head + step * block] = 0xbf0d0012u | ((0x80u + step) << 8u);
    }
    std::copy(PointerChaseDeepCode.begin() + tail, PointerChaseDeepCode.end(), code.begin() + head + steps * block);
    const auto offset = static_cast<std::int32_t>(-45) - static_cast<std::int32_t>(block) * (static_cast<std::int32_t>(steps) - 5);
    code[head + steps * block + branch] = 0xbf890000u | (static_cast<std::uint32_t>(offset) & 0xffffu);
}

void RunPointerChaseDeepTests(AgcDriver::VulkanDevice& device) {
    Fill();
    BuildPointerChaseStepsCode(PointerChaseFiveCode, 5u);
    BuildPointerChaseStepsCode(PointerChaseEightCode, 8u);
    BuildPointerChaseStepsCode(PointerChaseNineCode, 9u);
    Require(std::equal(PointerChaseFiveCode.begin(), PointerChaseFiveCode.end(), PointerChaseDeepCode.begin()), "pointer chase steps: the generated five-step shader differs from the written one");
    constexpr std::uint32_t Nodes = 12u;
    alignas(256) std::array<std::array<std::uint32_t, 64>, Nodes> nodes{};
    Table = {};
    Keys = {};
    // Every node holds its own image, so a chase that drops or repeats a step reads another node's texels.
    for (std::uint32_t node = 0; node < Nodes; ++node) {
        for (std::uint32_t index = 0; index < Width * Height; ++index) ChaseNodeTexels[node][index] = static_cast<float>(index % Width) + 1000.0f * static_cast<float>(node + 1u) + 0.25f;
    }
    std::array<std::uint32_t, Nodes> next{};
    const auto address = [](const void* data) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data)); };
    const auto chase = [&](std::uint32_t from, std::uint32_t to) {
        nodes[from][0x60u / 4u] = static_cast<std::uint32_t>(address(nodes[to].data()));
        nodes[from][0x64u / 4u] = static_cast<std::uint32_t>(address(nodes[to].data()) >> 32u);
        next[from] = to;
    };
    for (std::uint32_t node = 0; node < Nodes; ++node) {
        const auto image = Image(ChaseNodeTexels[node].data(), Format32Float);
        std::copy(image.begin(), image.end(), nodes[node].begin());
        chase(node, std::min(node + 1u, Nodes - 1u));
    }
    const std::array<std::uint32_t, 4> recordNode{2u, 0u, 1u, 2u};
    for (std::uint32_t record = 0; record < 4u; ++record) {
        Table[record * 4u + 2u] = static_cast<std::uint32_t>(address(nodes[recordNode[record]].data()));
        Table[record * 4u + 3u] = static_cast<std::uint32_t>(address(nodes[recordNode[record]].data()) >> 32u);
    }
    struct Registration {
        void* data;
        Registration(void* data, std::size_t bytes) : data(data) { GuestAllocations::Mutation().Add(data, bytes, true, true, true); }
        ~Registration() { GuestAllocations::Mutation().Remove(data); }
    };
    const Registration registeredNodes(nodes.data(), sizeof(nodes));
    const auto run = [&](std::span<const std::uint32_t> code, const std::string& name) {
        const auto table = Buffer(Table.data(), 64u);
        const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
        const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
        Srt = {};
        std::copy(table.begin(), table.end(), Srt.begin());
        std::copy(keys.begin(), keys.end(), Srt.begin() + 4u);
        std::copy(output.begin(), output.end(), Srt.begin() + 8u);
        std::copy(PointWrap.begin(), PointWrap.end(), Srt.begin() + 12u);
        const std::vector<ShaderRecompiler::MemoryRegion> memory{
            {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
            {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
            {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
            {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
            {reinterpret_cast<std::uintptr_t>(nodes.data()), std::as_bytes(std::span(nodes))},
        };
        const auto inputTable = Table;
        const auto inputNodes = nodes;
        auto result = Execute(device, code, Srt.data(), memory, 4u, Lanes, 64u);
        Require(Table == inputTable && nodes == inputNodes, name + ": dispatch modified its input memory");
        Require(std::all_of(Output.begin() + 4u * Lanes * 4u, Output.end(), [](auto word) { return word == 0xdeadbeefu; }), name + ": dispatch wrote past its output");
        return result;
    };
    const std::array<std::array<std::uint32_t, 2>, 4> keys{{{1u, 2u}, {2u, 1u}, {1u, 1u}, {2u, 2u}}};
    const auto check = [&](std::span<const std::uint32_t> code, std::uint32_t depth) {
        const std::string name = "pointer table with " + std::to_string(depth) + " conditional direct pointer chase steps";
        const std::uint32_t all = (1u << depth) - 1u;
        const std::array<std::uint32_t, 4> steps{all, 0x55555555u & all, 0u, 0xaaaaaaaau & all};
        for (std::uint32_t group = 0; group < 4u; ++group) {
            Keys[group * 4u] = keys[group][0];
            Keys[group * 4u + 1u] = keys[group][1];
            Keys[group * 4u + 2u] = steps[group];
        }
        const auto sampled = [&](std::uint32_t group) {
            return std::function<std::uint32_t(std::uint32_t)>([&, group, depth](std::uint32_t x) {
                auto node = recordNode[keys[group][x < 32u ? 0u : 1u]];
                for (std::uint32_t step = 0; step < depth; ++step) {
                    if ((steps[group] >> step) & 1u) node = next[node];
                }
                return std::bit_cast<std::uint32_t>(ChaseNodeTexels[node][x]);
            });
        };
        const auto taken = run(code, name);
        Require(!Faulted(taken), name + ": the T# at the end of the chase faulted:\n" + taken.log);
        for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(taken, group, Lanes, sampled(group), name + ": the T# at the pointer reached by the chase steps taken in group " + std::to_string(group));
        chase(3u, 5u);
        const auto moved = run(code, name);
        Require(!Faulted(moved), name + ": the T# behind a moved chase link faulted:\n" + moved.log);
        Require(moved.artifactId == taken.artifactId, name + ": moving a chased link recompiled the shader");
        for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(moved, group, Lanes, sampled(group), name + ": the T# after node 3's link moved to node 5 in group " + std::to_string(group));
        chase(3u, 4u);
    };
    check(PointerChaseFiveCode, 5u);
    check(PointerChaseEightCode, 8u);
    std::string refusal;
    try {
        static_cast<void>(run(PointerChaseNineCode, "pointer table with 9 conditional direct pointer chase steps"));
    } catch (const std::exception& error) {
        refusal = error.what();
    }
    Require(!refusal.empty(), "pointer table with 9 conditional direct pointer chase steps: a chase past the depth limit was not refused");
    std::printf("pointer table with 9 conditional direct pointer chase steps: refused: %s\n", refusal.substr(0, refusal.find('\n')).c_str());
    std::puts("pointer table with 5 and 8 conditional direct pointer chase steps: a T# at a record pointer chased through the pointer loaded at the pointer plus 0x60, every node holding its own image, checked for every taken and skipped step and a moved link; 9 steps are refused");
}

void RunPointerChaseSplitTests(AgcDriver::VulkanDevice& device) {
    Fill();
    alignas(256) std::array<std::array<std::uint32_t, 128>, 8> nodes{};
    alignas(256) std::array<std::array<std::uint32_t, 64>, 8> nearLinks{};
    alignas(256) std::array<std::array<std::uint32_t, 64>, 8> farLinks{};
    alignas(256) std::array<std::uint32_t, 64> unsnapshotted{};
    Table = {};
    Keys = {};
    const std::array images{Image(FloatTexels.data(), Format32Float), Image(OtherFloatTexels.data(), Format32Float)};
    const std::array<std::uint32_t, 8> imageOf{0u, 1u, 0u, 1u, 1u, 0u, 1u, 0u};
    std::array<std::uint32_t, 8> nearNext{};
    std::array<std::uint32_t, 8> farNext{};
    const auto address = [](const void* data) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data)); };
    const auto linkNear = [&](std::uint32_t from, std::uint32_t to, std::uint32_t* link) {
        link[0] = static_cast<std::uint32_t>(address(nodes[to].data()));
        link[1] = static_cast<std::uint32_t>(address(nodes[to].data()) >> 32u);
        const auto descriptor = Buffer(link, 8u);
        std::copy(descriptor.begin(), descriptor.end(), nodes[from].begin() + 0x60u / 4u);
        nearNext[from] = to;
    };
    const auto linkFar = [&](std::uint32_t from, std::uint32_t to, std::uint32_t* link) {
        link[0x54u / 4u] = static_cast<std::uint32_t>(address(nodes[to].data()));
        link[0x6cu / 4u] = static_cast<std::uint32_t>(address(nodes[to].data()) >> 32u);
        const auto descriptor = Buffer(link, 0x80u);
        std::copy(descriptor.begin(), descriptor.end(), nodes[from].begin() + 0x110u / 4u);
        farNext[from] = to;
    };
    const std::array<std::uint32_t, 8> nearTo{1u, 2u, 3u, 0u, 0u, 0u, 0u, 7u};
    const std::array<std::uint32_t, 8> farTo{4u, 5u, 6u, 0u, 0u, 0u, 0u, 7u};
    for (std::uint32_t node = 0; node < 8u; ++node) {
        std::copy(images[imageOf[node]].begin(), images[imageOf[node]].end(), nodes[node].begin());
        linkNear(node, nearTo[node], nearLinks[node].data());
        linkFar(node, farTo[node], farLinks[node].data());
    }
    const std::array<std::uint32_t, 4> recordNode{0u, 0u, 3u, 0u};
    for (std::uint32_t record = 0; record < 4u; ++record) {
        Table[record * 4u + 2u] = static_cast<std::uint32_t>(address(nodes[recordNode[record]].data()));
        Table[record * 4u + 3u] = static_cast<std::uint32_t>(address(nodes[recordNode[record]].data()) >> 32u);
    }
    const std::string name = "pointer table with a split-word V# chase";
    struct Registration {
        void* data;
        Registration(void* data, std::size_t bytes) : data(data) { GuestAllocations::Mutation().Add(data, bytes, true, true, true); }
        ~Registration() { GuestAllocations::Mutation().Remove(data); }
    };
    const Registration registeredNodes(nodes.data(), sizeof(nodes));
    const Registration registeredNearLinks(nearLinks.data(), sizeof(nearLinks));
    const Registration registeredFarLinks(farLinks.data(), sizeof(farLinks));
    const Registration registeredUnsnapshotted(unsnapshotted.data(), sizeof(unsnapshotted));
    const auto run = [&](std::span<const std::uint32_t> code) {
        const auto table = Buffer(Table.data(), 64u);
        const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
        const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
        Srt = {};
        std::copy(table.begin(), table.end(), Srt.begin());
        std::copy(keys.begin(), keys.end(), Srt.begin() + 4u);
        std::copy(output.begin(), output.end(), Srt.begin() + 8u);
        std::copy(PointWrap.begin(), PointWrap.end(), Srt.begin() + 12u);
        const std::vector<ShaderRecompiler::MemoryRegion> memory{
            {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
            {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
            {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
            {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
            {reinterpret_cast<std::uintptr_t>(nodes.data()), std::as_bytes(std::span(nodes))},
            {reinterpret_cast<std::uintptr_t>(nearLinks.data()), std::as_bytes(std::span(nearLinks))},
            {reinterpret_cast<std::uintptr_t>(farLinks.data()), std::as_bytes(std::span(farLinks))},
        };
        const auto inputTable = Table;
        const auto inputNodes = nodes;
        const auto inputNearLinks = nearLinks;
        const auto inputFarLinks = farLinks;
        auto result = Execute(device, code, Srt.data(), memory, 4u, Lanes, 64u);
        Require(Table == inputTable && nodes == inputNodes && nearLinks == inputNearLinks && farLinks == inputFarLinks, name + ": dispatch modified its input memory");
        Require(std::all_of(Output.begin() + 4u * Lanes * 4u, Output.end(), [](auto word) { return word == 0xdeadbeefu; }), name + ": dispatch wrote past its output");
        return result;
    };
    const std::array<std::array<std::uint32_t, 2>, 4> keys{{{1u, 2u}, {2u, 1u}, {1u, 1u}, {2u, 2u}}};
    const std::array<std::uint32_t, 4> steps{7u, 4u, 3u, 5u};
    for (std::uint32_t group = 0; group < 4u; ++group) {
        Keys[group * 4u] = keys[group][0];
        Keys[group * 4u + 1u] = keys[group][1];
        Keys[group * 4u + 2u] = steps[group];
    }
    const auto sampled = [&](std::uint32_t group) {
        return std::function<std::uint32_t(std::uint32_t)>([&, group](std::uint32_t x) {
            auto node = recordNode[keys[group][x < 32u ? 0u : 1u]];
            if ((steps[group] & 1u) != 0u) node = nearNext[node];
            if ((steps[group] & 2u) != 0u) node = nearNext[node];
            if ((steps[group] & 4u) != 0u) node = farNext[node];
            return std::bit_cast<std::uint32_t>(imageOf[node] != 0u ? OtherFloatTexels[x] : FloatTexels[x]);
        });
    };
    const auto untouched = [](const Outcome& outcome) { return std::all_of(outcome.words.begin(), outcome.words.end(), [](auto word) { return word == 0xdeadbeefu; }); };
    const auto taken = run(PointerChaseSplitCode);
    Require(!Faulted(taken), name + ": the T# at the end of the chase faulted:\n" + taken.log);
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(taken, group, Lanes, sampled(group), name + ": the T# at the pointer reached by the chase steps taken in group " + std::to_string(group));
    linkFar(0u, 2u, farLinks[0].data());
    const auto moved = run(PointerChaseSplitCode);
    Require(!Faulted(moved), name + ": the T# behind a moved split-word link faulted:\n" + moved.log);
    Require(moved.artifactId == taken.artifactId, name + ": moving a split-word link recompiled the shader");
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(moved, group, Lanes, sampled(group), name + ": the T# after node 0's split-word link moved to node 2 in group " + std::to_string(group));
    linkFar(0u, 4u, farLinks[0].data());
    linkFar(1u, 7u, unsnapshotted.data());
    const auto outside = run(PointerChaseSplitCode);
    Require(Faulted(outside) && outside.log.find("outside the snapshot") != std::string::npos, name + ": a split-word link outside the snapshot did not fault as outside the snapshot:\n" + outside.log);
    Require(untouched(outside), name + ": a split-word link outside the snapshot published copied output");
    Require(outside.artifactId == taken.artifactId, name + ": a split-word link outside the snapshot recompiled the shader");
    std::puts("pointer table with a split-word V# chase: a T# at a record pointer chased twice through a V# at the pointer plus 0x60 and once through a V# at the pointer plus 0x110 whose next pointer is dwords 5 and 11 of one 16-dword load from 0x40, checked for every taken and skipped step with a node only the third chase step reaches, a moved link and a link outside the snapshot");
}

void RunPointerChaseWordsTests(AgcDriver::VulkanDevice& device) {
    Fill();
    alignas(256) std::array<std::array<std::uint32_t, 64>, 6> nodes{};
    alignas(256) std::array<std::array<std::uint32_t, 64>, 2> links{};
    Table = {};
    Keys = {};
    const std::array images{Image(FloatTexels.data(), Format32Float), Image(OtherFloatTexels.data(), Format32Float)};
    const std::array<std::uint32_t, 6> imageOf{0u, 1u, 0u, 1u, 1u, 0u};
    std::array<std::uint32_t, 2> first{};
    std::array<std::uint32_t, 2> second{};
    const auto address = [](const void* data) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data)); };
    const auto link = [&](std::uint32_t from, std::uint32_t word, std::uint32_t to) {
        links[from][word] = static_cast<std::uint32_t>(address(nodes[to].data()));
        links[from][word + 1u] = static_cast<std::uint32_t>(address(nodes[to].data()) >> 32u);
        (word == 0u ? first : second)[from] = to;
    };
    for (std::uint32_t node = 0; node < 6u; ++node) std::copy(images[imageOf[node]].begin(), images[imageOf[node]].end(), nodes[node].begin());
    for (std::uint32_t node = 0; node < 2u; ++node) {
        const auto descriptor = Buffer(links[node].data(), 16u);
        std::copy(descriptor.begin(), descriptor.end(), nodes[node].begin() + 0x60u / 4u);
        link(node, 0u, node + 2u);
        link(node, 2u, node + 4u);
    }
    const std::array<std::uint32_t, 4> recordNode{0u, 0u, 1u, 0u};
    for (std::uint32_t record = 0; record < 4u; ++record) {
        Table[record * 4u + 2u] = static_cast<std::uint32_t>(address(nodes[recordNode[record]].data()));
        Table[record * 4u + 3u] = static_cast<std::uint32_t>(address(nodes[recordNode[record]].data()) >> 32u);
    }
    const std::string name = "pointer table with two chase links in one V#";
    struct Registration {
        void* data;
        Registration(void* data, std::size_t bytes) : data(data) { GuestAllocations::Mutation().Add(data, bytes, true, true, true); }
        ~Registration() { GuestAllocations::Mutation().Remove(data); }
    };
    const Registration registeredNodes(nodes.data(), sizeof(nodes));
    const Registration registeredLinks(links.data(), sizeof(links));
    const auto run = [&](std::span<const std::uint32_t> code) {
        const auto table = Buffer(Table.data(), 64u);
        const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
        const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
        Srt = {};
        std::copy(table.begin(), table.end(), Srt.begin());
        std::copy(keys.begin(), keys.end(), Srt.begin() + 4u);
        std::copy(output.begin(), output.end(), Srt.begin() + 8u);
        std::copy(PointWrap.begin(), PointWrap.end(), Srt.begin() + 12u);
        const std::vector<ShaderRecompiler::MemoryRegion> memory{
            {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
            {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
            {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
            {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
            {reinterpret_cast<std::uintptr_t>(nodes.data()), std::as_bytes(std::span(nodes))},
            {reinterpret_cast<std::uintptr_t>(links.data()), std::as_bytes(std::span(links))},
        };
        const auto inputTable = Table;
        const auto inputNodes = nodes;
        const auto inputLinks = links;
        auto result = Execute(device, code, Srt.data(), memory, 4u, Lanes, 64u);
        Require(Table == inputTable && nodes == inputNodes && links == inputLinks, name + ": dispatch modified its input memory");
        Require(std::all_of(Output.begin() + 4u * Lanes * 4u, Output.end(), [](auto word) { return word == 0xdeadbeefu; }), name + ": dispatch wrote past its output");
        return result;
    };
    const std::array<std::array<std::uint32_t, 2>, 4> keys{{{1u, 2u}, {2u, 1u}, {1u, 1u}, {2u, 2u}}};
    const std::array<std::uint32_t, 4> steps{1u, 2u, 0u, 2u};
    for (std::uint32_t group = 0; group < 4u; ++group) {
        Keys[group * 4u] = keys[group][0];
        Keys[group * 4u + 1u] = keys[group][1];
        Keys[group * 4u + 2u] = steps[group];
    }
    const auto sampled = [&](std::uint32_t group) {
        return std::function<std::uint32_t(std::uint32_t)>([&, group](std::uint32_t x) {
            auto node = recordNode[keys[group][x < 32u ? 0u : 1u]];
            if ((steps[group] & 1u) != 0u) node = first[node];
            else if ((steps[group] & 2u) != 0u) node = second[node];
            return std::bit_cast<std::uint32_t>(imageOf[node] != 0u ? OtherFloatTexels[x] : FloatTexels[x]);
        });
    };
    const auto taken = run(PointerChaseWordsCode);
    Require(!Faulted(taken), name + ": the T# behind one of the two links faulted:\n" + taken.log);
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(taken, group, Lanes, sampled(group), name + ": the T# at the pointer read from the link taken in group " + std::to_string(group));
    link(0u, 2u, 2u);
    const auto moved = run(PointerChaseWordsCode);
    Require(!Faulted(moved), name + ": the T# behind a moved second link faulted:\n" + moved.log);
    Require(moved.artifactId == taken.artifactId, name + ": moving the second link recompiled the shader");
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(moved, group, Lanes, sampled(group), name + ": the T# after node 0's second link moved to node 2 in group " + std::to_string(group));
    std::puts("pointer table with two chase links in one V#: a T# at a record pointer chased through words 0 and 1 or words 2 and 3 of one V# at the pointer plus 0x60, each taken in its own groups, checked with a moved second link");
}

void RunPointerChaseEditedTests(AgcDriver::VulkanDevice& device) {
    Fill();
    alignas(256) std::array<std::array<std::uint32_t, 64>, 4> nodes{};
    alignas(256) std::array<std::array<std::uint32_t, 64>, 4> links{};
    Table = {};
    Keys = {};
    const std::array images{Image(FloatTexels.data(), Format32Float), Image(OtherFloatTexels.data(), Format32Float)};
    const std::array<std::uint32_t, 4> imageOf{0u, 1u, 0u, 0u};
    std::array<std::uint32_t, 4> next{};
    const auto address = [](const void* data) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data)); };
    const auto chase = [&](std::uint32_t from, std::uint32_t to) {
        links[from][0x30u / 4u] = static_cast<std::uint32_t>(address(nodes[to].data()));
        links[from][0x34u / 4u] = static_cast<std::uint32_t>(address(nodes[to].data()) >> 32u);
        auto descriptor = Buffer(links[from].data(), 4u);
        descriptor[1] |= 4u << 16u;
        descriptor[3] &= ~0x30000000u;
        std::copy(descriptor.begin(), descriptor.end(), nodes[from].begin() + 0x30u / 4u);
        next[from] = to;
    };
    for (std::uint32_t node = 0; node < 4u; ++node) {
        std::copy(images[imageOf[node]].begin(), images[imageOf[node]].end(), nodes[node].begin());
        chase(node, node == 3u ? 3u : (node + 1u) % 3u);
    }
    const std::array<std::uint32_t, 4> recordNode{2u, 0u, 1u, 2u};
    for (std::uint32_t record = 0; record < 4u; ++record) {
        Table[record * 4u + 2u] = static_cast<std::uint32_t>(address(nodes[recordNode[record]].data()));
        Table[record * 4u + 3u] = static_cast<std::uint32_t>(address(nodes[recordNode[record]].data()) >> 32u);
    }
    const std::string name = "pointer table with an edited chase V#";
    struct Registration {
        void* data;
        Registration(void* data, std::size_t bytes) : data(data) { GuestAllocations::Mutation().Add(data, bytes, true, true, true); }
        ~Registration() { GuestAllocations::Mutation().Remove(data); }
    };
    const Registration registeredNodes(nodes.data(), sizeof(nodes));
    const Registration registeredLinks(links.data(), sizeof(links));
    const auto run = [&](std::span<const std::uint32_t> code) {
        const auto table = Buffer(Table.data(), 64u);
        const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
        const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
        Srt = {};
        std::copy(table.begin(), table.end(), Srt.begin());
        std::copy(keys.begin(), keys.end(), Srt.begin() + 4u);
        std::copy(output.begin(), output.end(), Srt.begin() + 8u);
        std::copy(PointWrap.begin(), PointWrap.end(), Srt.begin() + 12u);
        const std::vector<ShaderRecompiler::MemoryRegion> memory{
            {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
            {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
            {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
            {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
            {reinterpret_cast<std::uintptr_t>(nodes.data()), std::as_bytes(std::span(nodes))},
            {reinterpret_cast<std::uintptr_t>(links.data()), std::as_bytes(std::span(links))},
        };
        const auto inputTable = Table;
        const auto inputNodes = nodes;
        const auto inputLinks = links;
        auto result = Execute(device, code, Srt.data(), memory, 4u, Lanes, 64u);
        Require(Table == inputTable && nodes == inputNodes && links == inputLinks, name + ": dispatch modified its input memory");
        Require(std::all_of(Output.begin() + 4u * Lanes * 4u, Output.end(), [](auto word) { return word == 0xdeadbeefu; }), name + ": dispatch wrote past its output");
        return result;
    };
    const std::array<std::array<std::uint32_t, 2>, 4> keys{{{1u, 2u}, {2u, 1u}, {1u, 1u}, {2u, 2u}}};
    for (std::uint32_t group = 0; group < 4u; ++group) {
        Keys[group * 4u] = keys[group][0];
        Keys[group * 4u + 1u] = keys[group][1];
        Keys[group * 4u + 2u] = group;
    }
    const auto sampled = [&](std::uint32_t group) {
        return std::function<std::uint32_t(std::uint32_t)>([&, group](std::uint32_t x) {
            auto node = recordNode[keys[group][x < 32u ? 0u : 1u]];
            if ((group & 1u) != 0u) node = next[node];
            return std::bit_cast<std::uint32_t>(imageOf[node] != 0u ? OtherFloatTexels[x] : FloatTexels[x]);
        });
    };
    const auto taken = run(PointerChaseEditedCode);
    Require(!Faulted(taken), name + ": the T# behind the edited V# faulted:\n" + taken.log);
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(taken, group, Lanes, sampled(group), name + ": the T# at the record pointer or at the pointer read through the edited V# in group " + std::to_string(group));
    chase(0u, 3u);
    const auto moved = run(PointerChaseEditedCode);
    Require(!Faulted(moved), name + ": the T# behind a moved link faulted:\n" + moved.log);
    Require(moved.artifactId == taken.artifactId, name + ": moving a link behind the edited V# recompiled the shader");
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(moved, group, Lanes, sampled(group), name + ": the T# after node 0's link moved to node 3 in group " + std::to_string(group));
    std::puts("pointer table with an edited chase V#: a T# at a record pointer or at the pointer read at 0x30 through a V# from the record pointer plus 0x30 whose words 1, 2 and 3 the shader ANDs with 0xffff, shifts left by 4 and ORs with 0x30000000, a V# that covers the read only after those edits, checked for taken and skipped steps and a moved link");
}

void RunPointerFixedVsharpTests(AgcDriver::VulkanDevice& device, std::uint32_t descriptorOffset) {
    Fill();
    alignas(256) std::array<std::array<std::uint32_t, 64>, 2> records{};
    alignas(256) std::array<std::array<std::uint32_t, 32>, 2> palettes{};
    Table = {};
    Keys = {};
    const std::array images{Image(FloatTexels.data(), Format32Float), Image(OtherFloatTexels.data(), Format32Float)};
    const auto point = [&](std::uint32_t record, std::uint32_t palette) {
        const auto descriptor = Buffer(palettes[palette].data(), static_cast<std::uint32_t>(sizeof(palettes[palette])));
        std::copy(descriptor.begin(), descriptor.end(), records[record].begin() + 40u);
    };
    for (std::uint32_t palette = 0; palette < 2u; ++palette) {
        std::copy(images[palette].begin(), images[palette].end(), palettes[palette].begin() + descriptorOffset / 4u);
        point(palette, palette);
    }
    const auto link = [&](std::uint32_t record, std::uint32_t target) {
        const auto pointer = reinterpret_cast<std::uintptr_t>(records[target].data());
        Table[record * 4u + 2u] = static_cast<std::uint32_t>(pointer);
        Table[record * 4u + 3u] = static_cast<std::uint32_t>(pointer >> 32u);
    };
    for (std::uint32_t record = 0; record < 3u; ++record) link(record, record % 2u);
    const std::string name = std::string("pointer V# table with a T# at fixed offset ") + Hex(descriptorOffset);
    const auto run = [&] {
        const auto table = Buffer(Table.data(), 64u);
        const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
        const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
        Srt = {};
        std::copy(table.begin(), table.end(), Srt.begin());
        std::copy(keys.begin(), keys.end(), Srt.begin() + 4u);
        std::copy(output.begin(), output.end(), Srt.begin() + 8u);
        std::copy(PointWrap.begin(), PointWrap.end(), Srt.begin() + 12u);
        const std::span<const std::uint32_t> code = descriptorOffset == 0u ? std::span<const std::uint32_t>(PointerFixedVsharpCode) : std::span<const std::uint32_t>(PointerFixedVsharpOffsetCode);
        const std::vector<ShaderRecompiler::MemoryRegion> memory{
            {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
            {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
            {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
            {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
            {reinterpret_cast<std::uintptr_t>(records.data()), std::as_bytes(std::span(records))},
            {reinterpret_cast<std::uintptr_t>(palettes.data()), std::as_bytes(std::span(palettes))},
        };
        const auto inputTable = Table;
        const auto inputRecords = records;
        const auto inputPalettes = palettes;
        auto result = Execute(device, code, Srt.data(), memory, 4u, Lanes, 64u);
        Require(Table == inputTable && records == inputRecords && palettes == inputPalettes, name + ": dispatch modified its input memory");
        Require(std::all_of(Output.begin() + 4u * Lanes * 4u, Output.end(), [](auto word) { return word == 0xdeadbeefu; }), name + ": dispatch wrote past its output");
        return result;
    };
    const std::array<std::array<std::uint32_t, 2>, 4> keys{{{1u, 2u}, {2u, 1u}, {1u, 1u}, {2u, 2u}}};
    for (std::uint32_t group = 0; group < 4u; ++group) {
        Keys[group * 4u] = keys[group][0];
        Keys[group * 4u + 1u] = keys[group][1];
    }
    std::array<std::uint32_t, 3> paletteOf{0u, 1u, 0u};
    const auto sampled = [&](std::uint32_t group) {
        return std::function<std::uint32_t(std::uint32_t)>([&, group](std::uint32_t x) {
            const auto record = keys[group][x < 32u ? 0u : 1u];
            return std::bit_cast<std::uint32_t>(paletteOf[record] != 0u ? OtherFloatTexels[x] : FloatTexels[x]);
        });
    };
    const auto taken = run();
    Require(!Faulted(taken), name + ": the T# read through the V# behind the record's pointer faulted:\n" + taken.log);
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(taken, group, Lanes, sampled(group), name + ": the T# read at a fixed offset of the V# behind the record's pointer in a waterfall loop");
    link(1u, 0u);
    paletteOf[1] = 0u;
    const auto moved = run();
    Require(!Faulted(moved), name + ": the T# behind a moved record pointer faulted:\n" + moved.log);
    Require(moved.artifactId == taken.artifactId, name + ": moving a record's pointer recompiled the shader");
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(moved, group, Lanes, sampled(group), name + ": the T# after record 1's pointer moved to the other V#");
    point(0u, 1u);
    paletteOf = {1u, 1u, 1u};
    const auto repointed = run();
    Require(!Faulted(repointed), name + ": the T# behind a moved V# faulted:\n" + repointed.log);
    Require(repointed.artifactId == taken.artifactId, name + ": moving the V# behind a record's pointer recompiled the shader");
    for (std::uint32_t group = 0; group < 4u; ++group) RequireRed(repointed, group, Lanes, sampled(group), name + ": the T# after the V# behind records 0 and 1 moved to the other palette");
    std::puts((name + ": a T# read at a fixed offset of a V# loaded through a record pointer checked, by the records' values").c_str());
}

void RunPointerSharedVsharpTests(AgcDriver::VulkanDevice& device, bool reuse, bool raw = false, bool sampler = false) {
    Fill();
    alignas(256) std::array<std::array<std::uint32_t, 64>, 2> records{};
    alignas(256) std::array<std::array<std::uint32_t, 320>, 2> palettes{};
    Table = {};
    Keys = {};
    const auto placed = [](std::uint32_t image) { return PlacedTexels.data() + image * PlacedTexelStride + PlacedTexelOffsets[image] / sizeof(float); };
    std::copy(FloatTexels.begin(), FloatTexels.end(), placed(0u));
    std::copy(OtherFloatTexels.begin(), OtherFloatTexels.end(), placed(1u));
    const std::array images{Image(placed(0u), Format32Float), Image(placed(1u), Format32Float)};
    Require((images[0][0] & 3u) == 1u && (images[1][0] & 3u) == 3u, "pointer V# tables: the T#s' first words do not end in the bits 01 and 11");
    const auto point = [&](std::uint32_t record, std::uint32_t palette) {
        const auto descriptor = Buffer(palettes[palette].data(), static_cast<std::uint32_t>(sizeof(palettes[palette])));
        std::copy(descriptor.begin(), descriptor.end(), records[record].begin());
    };
    for (std::uint32_t palette = 0; palette < 2u; ++palette) {
        std::copy(images[palette].begin(), images[palette].end(), palettes[palette].begin());
        const auto& wrapping = palette != 0u ? PointClamp : PointWrap;
        if (sampler) std::copy(wrapping.begin(), wrapping.end(), palettes[palette].begin() + 0x4c0u / 4u);
        else std::copy(images[1u - palette].begin(), images[1u - palette].end(), palettes[palette].begin() + 0x4c0u / 4u);
        point(palette, palette);
        records[palette][4] = 0x51000000u + palette;
    }
    const auto link = [&](std::uint32_t record, std::uint32_t target) {
        const auto pointer = reinterpret_cast<std::uintptr_t>(records[target].data());
        Table[record * 4u + 2u] = static_cast<std::uint32_t>(pointer);
        Table[record * 4u + 3u] = static_cast<std::uint32_t>(pointer >> 32u);
    };
    for (std::uint32_t record = 0; record < 3u; ++record) link(record, record % 2u);
    std::array<std::array<std::uint32_t, 1>, 2> behind{{{0x7b000000u}, {0x7b000001u}}};
    const auto behindAddress = [&](std::uint32_t image) { return ((static_cast<std::uint64_t>(images[image][1]) << 32u | images[image][0]) & ~std::uint64_t{3}) + 0x10u; };
    const std::array<AgcDriver::Graphics::GuestMemorySnapshot, 4> live{{
        {reinterpret_cast<std::uintptr_t>(records.data()), std::as_bytes(std::span(records))},
        {reinterpret_cast<std::uintptr_t>(palettes.data()), std::as_bytes(std::span(palettes))},
        {behindAddress(0u), std::as_bytes(std::span(behind[0]))},
        {behindAddress(1u), std::as_bytes(std::span(behind[1]))},
    }};
    const std::string name = sampler ? "pointer V# table with a T# and an adjusted S# read through one V#" : reuse ? "pointer V# table with two T#s whose second T#'s words also reach the record pointer's registers" : raw ? "pointer V# table with two T#s read through one V#, the second at a byte offset read from memory" : "pointer V# table with two T#s read through one V#";
    auto adjusted = std::vector<std::uint32_t>(PointerSharedVsharpCode.begin(), PointerSharedVsharpCode.end());
    if (sampler) {
        const auto load = std::find(adjusted.begin(), adjusted.end(), 0xf42c0e1au);
        const auto sample = std::find(adjusted.begin(), adjusted.end(), 0x010e0b01u);
        const auto back = std::find(adjusted.begin(), adjusted.end(), 0xbf89ffe4u);
        Require(load != adjusted.end() && sample != adjusted.end() && back != adjusted.end(), "pointer V# tables: the shader lost its second T#");
        *load = 0xf4280e1au;
        sample[-1] = 0xf0800f09u;
        *sample = 0x01c90b01u;
        *back -= 5u;
        adjusted.insert(load + 2, {0x7d8a0080u, 0x873cff6au, 0x000000ffu, 0x8f3c8c3cu, 0x883b3c3bu});
    }
    const std::span<const std::uint32_t> shader = sampler ? std::span<const std::uint32_t>(adjusted) : reuse ? std::span<const std::uint32_t>(PointerSharedVsharpReuseCode) : raw ? std::span<const std::uint32_t>(PointerSharedVsharpRawCode) : std::span<const std::uint32_t>(PointerSharedVsharpCode);
    const auto run = [&](std::span<const std::uint32_t> code) {
        const auto table = Buffer(Table.data(), 64u);
        const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
        const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
        Srt = {};
        std::copy(table.begin(), table.end(), Srt.begin());
        std::copy(keys.begin(), keys.end(), Srt.begin() + 4u);
        std::copy(output.begin(), output.end(), Srt.begin() + 8u);
        std::copy(PointWrap.begin(), PointWrap.end(), Srt.begin() + 12u);
        const std::vector<ShaderRecompiler::MemoryRegion> memory{
            {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
            {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
            {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
            {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
            {reinterpret_cast<std::uintptr_t>(records.data()), std::as_bytes(std::span(records))},
            {reinterpret_cast<std::uintptr_t>(palettes.data()), std::as_bytes(std::span(palettes))},
        };
        const auto inputTable = Table;
        const auto inputKeys = Keys;
        const auto inputRecords = records;
        const auto inputPalettes = palettes;
        const auto inputBehind = behind;
        if (raw) {
            Require(BindlessHeap(), name + ": needs APS5_BINDLESS_IMAGES=1, as only the bindless heap reads a T# at a byte offset from memory");
            expectBindlessTables = false;
            static_cast<void>(Execute(device, code, Srt.data(), memory, 4u, Lanes, 64u));
        }
        auto result = Execute(device, code, Srt.data(), memory, 4u, Lanes, 64u, reuse ? std::span<const AgcDriver::Graphics::GuestMemorySnapshot>(live) : std::span<const AgcDriver::Graphics::GuestMemorySnapshot>());
        expectBindlessTables = true;
        Require(Table == inputTable && Keys == inputKeys && records == inputRecords && palettes == inputPalettes && behind == inputBehind, name + ": dispatch modified its input memory");
        Require(std::all_of(Output.begin() + 4u * Lanes * 4u, Output.end(), [](auto word) { return word == 0xdeadbeefu; }), name + ": dispatch wrote past its output");
        return result;
    };
    const std::array<std::array<std::uint32_t, 2>, 4> keys{{{1u, 2u}, {2u, 1u}, {1u, 1u}, {2u, 2u}}};
    for (std::uint32_t group = 0; group < 4u; ++group) {
        Keys[group * 4u] = keys[group][0];
        Keys[group * 4u + 1u] = keys[group][1];
        if (reuse) Keys[group * 4u + 3u] = group % 2u;
        if (raw) Keys[group * 4u + 3u] = 0x4c0u;
    }
    std::array<std::uint32_t, 3> paletteOf{0u, 1u, 0u};
    std::array<std::uint32_t, 3> targetOf{0u, 1u, 0u};
    const auto check = [&](const Outcome& outcome, const std::string& what) {
        for (std::uint32_t group = 0; group < 4u; ++group) {
            for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
                const auto record = keys[group][lane < 32u ? 0u : 1u];
                const auto palette = paletteOf[record];
                const auto x = lane % Width;
                const auto blue = !reuse ? 0u : Keys[group * 4u + 3u] != 0u ? behind[1u - palette][0] : records[targetOf[record]][4];
                const std::array<std::uint32_t, 4> expected{std::bit_cast<std::uint32_t>(palette != 0u ? OtherFloatTexels[x] : FloatTexels[x]), std::bit_cast<std::uint32_t>(sampler ? (palette != 0u ? OtherFloatTexels[Width - 1u] : FloatTexels[x]) : palette != 0u ? FloatTexels[x] : OtherFloatTexels[x]), blue, 0x3f800000u};
                const auto* actual = outcome.words.data() + (group * Lanes + lane) * 4u;
                Require(std::equal(expected.begin(), expected.end(), actual), name + ": " + what + ": group " + std::to_string(group) + " lane " + std::to_string(lane) + " is " + Hex(actual[0]) + " " + Hex(actual[1]) + " " + Hex(actual[2]) + " " + Hex(actual[3]) + ", expected " + Hex(expected[0]) + " " + Hex(expected[1]) + " " + Hex(expected[2]) + " 0x3f800000");
            }
        }
    };
    const auto taken = run(shader);
    Require(!Faulted(taken) && !AddressFaulted(taken), name + ": the T#s read through the V# behind the record's pointer faulted:\n" + taken.log);
    check(taken, "the T#s at offsets 0 and 0x4c0 of the V# behind the record's pointer in a waterfall loop");
    link(1u, 0u);
    paletteOf[1] = 0u;
    targetOf[1] = 0u;
    const auto moved = run(shader);
    Require(!Faulted(moved) && !AddressFaulted(moved), name + ": the T#s behind a moved record pointer faulted:\n" + moved.log);
    Require(moved.artifactId == taken.artifactId, name + ": moving a record's pointer recompiled the shader");
    check(moved, "the T#s after record 1's pointer moved to the other V#");
    point(0u, 1u);
    paletteOf = {1u, 1u, 1u};
    const auto repointed = run(shader);
    Require(!Faulted(repointed) && !AddressFaulted(repointed), name + ": the T#s behind a moved V# faulted:\n" + repointed.log);
    Require(repointed.artifactId == taken.artifactId, name + ": moving the V# behind a record's pointer recompiled the shader");
    check(repointed, "the T#s after the V# behind records 0 and 1 moved to the other palette");
    if (reuse) {
        std::puts((name + ": both T#s sampled at their own offsets, and T#2's dwords 0 and 1 re-read through the guest's V# as the later pointer, checked by the records' values").c_str());
        return;
    }
    if (raw) {
        std::puts((name + ": the T# at offset 0 and the T# at the byte offset 0x4c0 read from the keys buffer checked, by the records' values").c_str());
        return;
    }
    if (sampler) {
        std::puts((name + ": the T# and the S# with its reserved bits adjusted read at their own offsets of one V# loaded through a record pointer checked, by the sampled texels").c_str());
        return;
    }
    std::puts((name + ": both T#s read at their own offsets of one V# loaded through a record pointer checked, by the records' values").c_str());
}

void RunSplitRecordTests(AgcDriver::VulkanDevice& device) {
    Fill();
    const auto floatImage = Image(FloatTexels.data(), Format32Float);
    const auto uintImage = Image(UintTexels.data(), Format32UInt);
    const auto sintImage = Image(SintTexels.data(), Format32SInt);
    const std::array<std::array<std::uint32_t, 4>, 3> images{floatImage, uintImage, sintImage};
    const std::array<std::function<std::uint32_t(std::uint32_t)>, 3> texels{
        [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[x]); },
        [](std::uint32_t x) { return UintTexels[x]; },
        [](std::uint32_t x) { return static_cast<std::uint32_t>(SintTexels[x]); },
    };
    const std::array<const char*, 3> names{"float", "uint", "sint"};

    Table = {};
    for (std::uint32_t record = 0; record < 3; ++record) SetRecord(record, PointClamp, images[record]);
    Keys = {};
    for (std::uint32_t group = 0; group < 3; ++group) Keys[group] = 2u - group;
    const auto split = Run(device, SplitRecordCode, 3, Lanes, 64);
    Require(!Faulted(split), "image table: a T# read by two loads of its record faulted:\n" + split.log);
    Require(split.bindlessHeap || split.imageTableCount == 3u, "image table: a T# read by two loads of its record does not hold one element per distinct T# (" + std::to_string(split.imageTableCount) + ")");
    for (std::uint32_t group = 0; group < 3; ++group) RequireRed(split, group, Lanes, texels[2u - group], std::string(names[2u - group]) + " texels of a T# read by two loads of its record");
}

void RunPointerStorageWriteTests(AgcDriver::VulkanDevice& device) {
    alignas(256) static std::array<std::uint32_t, 256u * 8u> records{};
    alignas(256) static std::array<std::uint32_t, 256u * 8u> otherRecords{};
    alignas(256) static std::array<float, Width * Height> isolatedTexels{};
    struct Registration {
        void* data;
        Registration(void* data, std::size_t bytes) : data(data) { GuestAllocations::Mutation().Add(data, bytes, true, true, true); }
        ~Registration() { GuestAllocations::Mutation().Remove(data); }
    } registeredRecords(records.data(), sizeof(records)), registeredOtherTexels(OtherFloatTexels.data(), sizeof(OtherFloatTexels));
    for (std::uint32_t x = 0; x < isolatedTexels.size(); ++x) isolatedTexels[x] = 1024.0f + static_cast<float>(x);
    const auto run = [&](std::span<const std::uint32_t> code, bool alias, std::uint32_t waveSize = 64u, std::uint32_t selectedLanes = 0u) {
        records.fill(0u);
        otherRecords.fill(0u);
        const auto sampled = Image(FloatTexels.data(), Format32Float);
        std::copy(sampled.begin(), sampled.end(), records.begin());
        const auto isolated = Image(isolatedTexels.data(), Format32Float);
        std::copy(isolated.begin(), isolated.end(), otherRecords.begin());
        const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
        const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
        const auto* storageData = alias ? static_cast<const void*>(records.data()) : OtherFloatTexels.data();
        const auto storage = Image(storageData, Format32Float);
        Srt.fill(0u);
        std::copy(keys.begin(), keys.end(), Srt.begin());
        std::copy(output.begin(), output.end(), Srt.begin() + 4);
        std::copy(PointClamp.begin(), PointClamp.end(), Srt.begin() + 8);
        const auto pointer = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(records.data())) + 0x100u;
        Srt[12] = static_cast<std::uint32_t>(pointer);
        Srt[13] = static_cast<std::uint32_t>(pointer >> 32u);
        const auto otherPointer = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(otherRecords.data())) + 0x100u;
        Srt[14] = static_cast<std::uint32_t>(otherPointer);
        Srt[15] = static_cast<std::uint32_t>(otherPointer >> 32u);
        std::copy(storage.begin(), storage.end(), Srt.begin() + 16);
        Srt[24] = selectedLanes;
        Keys.fill(0u);
        const std::array<ShaderRecompiler::MemoryRegion, 5> memory{{
            {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
            {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
            {reinterpret_cast<std::uintptr_t>(records.data()), std::as_bytes(std::span(records))},
            {reinterpret_cast<std::uintptr_t>(otherRecords.data()), std::as_bytes(std::span(otherRecords))},
            {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
        }};
        const auto outcome = Execute(device, code, Srt.data(), memory, 1u, waveSize, waveSize);
        AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(storageData), sizeof(FloatTexels), nullptr, "test");
        device.WaitIdle();
        return outcome;
    };
    const auto separate = run(PointerStorageWriteCode, false);
    Require(!Faulted(separate), "pointer image table: a separate storage image write faulted:\n" + separate.log);
    RequireRed(separate, 0, Lanes, [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[x]); }, "pointer image table with a separate storage image write");
    const auto aliased = run(PointerStorageWriteCode, true);
    RequireSnapshotFault(aliased, "is written by its own dispatch", "pointer image table: an overlapping storage image write did not fault");
    if (aliased.bindlessHeap) {
        RequireRed(aliased, 0, Lanes, [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[x]); }, "bindless sample before the overlapping image write");
    } else {
        Require(Zeros(aliased), "pointer image table: an overlapping storage image write did not suppress the sampled value");
    }
    const auto isolated = run(PointerStorageIsolationCode, true, 32u);
    Require(isolated.imageTableReadRanges.size() == 2u && !isolated.imageTableReadRanges[0].empty() && !isolated.imageTableReadRanges[1].empty(), "pointer image table isolation: both tables were not captured");
    for (const auto& [first, firstBytes] : isolated.imageTableReadRanges[0]) {
        for (const auto& [second, secondBytes] : isolated.imageTableReadRanges[1]) {
            Require(first <= second ? second - first >= firstBytes : first - second >= secondBytes, "pointer image table isolation: captured table ranges overlap");
        }
    }
    Require(!Faulted(isolated), "pointer image table isolation: writing the table selected with EXEC clear faulted the other table:\n" + isolated.log);
    RequireRed(isolated, 0, 32u, [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(isolatedTexels[x]); }, "pointer image table isolation");
    for (std::uint32_t x = 0; x < 32u; ++x) {
        Require(records[x] == std::bit_cast<std::uint32_t>(isolatedTexels[x]), "pointer image table isolation: the storage image did not write the inactive table");
    }
    const auto selected = run(PointerStorageIsolationCode, true, 32u, 32u);
    Require(selected.imageTableReadRanges == isolated.imageTableReadRanges, "pointer image table isolation: selecting the written table changed the captured ranges");
    RequireSnapshotFault(selected, "is written by its own dispatch", "pointer image table isolation: selecting the written table did not fault");
    if (selected.bindlessHeap) {
        RequireRed(selected, 0, 32u, [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[x]); }, "bindless sample from the table before the overlapping image write");
    } else {
        Require(Zeros(selected), "pointer image table isolation: selecting the written table did not suppress the sampled value");
    }
}

std::array<std::uint32_t, 4> VertexBuffer(const void* data, std::uint32_t stride, std::uint32_t count) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), count, 0x01016facu};
}

alignas(256) constexpr std::array<std::uint32_t, 17> VertexTableCode{
    0x8f098408u, 0xf4280302u, 0x12000000u, 0x7e140280u, 0x7e160280u, 0xbf8cc07fu, 0xf0008f08u, 0x0003100au,
    0xbf8c3f70u, 0xe0702000u, 0x80041005u, 0xe0382000u, 0x80000005u, 0xbf8c3f70u, 0xf80008cfu, 0x03020100u,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 15> PixelTableCode{
    0x8f058404u, 0xf4280300u, 0x0a000000u, 0x7e140280u, 0x7e160280u, 0xbf8cc07fu, 0xf0008f08u, 0x0003100au,
    0xbf8c3f70u, 0xe0700000u, 0x80021000u, 0x7e0e02f2u, 0xf800180fu, 0x07070707u, 0xbf810000u,
};

constexpr std::uint32_t TargetWidth = 64;
constexpr std::uint32_t TargetHeight = 32;
alignas(256) std::array<std::byte, TargetWidth * TargetHeight * 4> Pixels{};
alignas(256) std::array<std::uint32_t, 4 * 4> VertexResults{};
alignas(256) std::array<std::uint32_t, 8> PixelResults{};
alignas(256) std::array<std::uint32_t, 4 * 4> GraphicsTable{};
constexpr std::array<std::array<float, 4>, 3> Triangle{{{-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}}};

alignas(256) constexpr std::array<std::uint32_t, 25> SharedSamplerCode{
    0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u, 0xf4080900u, 0xfa000040u, 0xf4080a00u, 0xfa000050u,
    0x7e0202ffu, 0x3c400000u, 0x7e0402ffu, 0x3e000000u,
    0xf09c8f08u, 0x01090401u, 0xf09c8f08u, 0x010a0c01u,
    0x7e100280u, 0xe0781000u, 0x80070408u, 0xe0781010u, 0x80070c08u,
    0x7e0e02f2u, 0xf800180fu, 0x07070707u, 0xbf810000u,
};

std::pair<std::uint64_t, std::uint64_t> DrawTables(AgcDriver::VulkanDevice& device, std::uint32_t vertexKey, std::uint32_t pixelKey, bool sharedSampler = false) {
    const auto target = device.Target();
    Pixels.fill(std::byte{0});
    VertexResults.fill(0xdeadbeefu);
    PixelResults.fill(0xdeadbeefu);
    const auto table = Buffer(GraphicsTable.data(), static_cast<std::uint32_t>(sizeof(GraphicsTable)));
    std::vector<std::uint32_t> vertexUserData(20, 0u);
    const auto vertices = VertexBuffer(Triangle.data(), 16u, static_cast<std::uint32_t>(Triangle.size()));
    const auto vertexOutput = VertexBuffer(VertexResults.data(), 16u, 4u);
    std::copy(vertices.begin(), vertices.end(), vertexUserData.begin());
    std::copy(table.begin(), table.end(), vertexUserData.begin() + 4);
    vertexUserData[8] = vertexKey;
    std::copy(vertexOutput.begin(), vertexOutput.end(), vertexUserData.begin() + 16);
    const std::array<ShaderRecompiler::MemoryRegion, 2> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexTableCode.data()), std::as_bytes(std::span(VertexTableCode))}, {reinterpret_cast<std::uintptr_t>(GraphicsTable.data()), std::as_bytes(std::span(GraphicsTable))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexTableCode.data()), VertexTableCode, 0, {}},
        {64, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    const auto vertexResult = ShaderRecompiler::Recompile(vertex);
    const auto vertexPush = static_cast<std::uint32_t>(vertexResult.pushConstants.size());

    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.wave32 = false;
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    pixel.posX = true;
    pixel.posY = true;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    std::vector<std::uint32_t> pixelUserData(12, 0u);
    const auto pixelOutput = Buffer(PixelResults.data(), static_cast<std::uint32_t>(sizeof(PixelResults)));
    std::copy(table.begin(), table.end(), pixelUserData.begin());
    pixelUserData[4] = pixelKey;
    std::copy(pixelOutput.begin(), pixelOutput.end(), pixelUserData.begin() + 8);
    const std::span<const std::uint32_t> pixelCode = sharedSampler ? std::span<const std::uint32_t>(SharedSamplerCode) : std::span<const std::uint32_t>(PixelTableCode);
    if (sharedSampler) {
        const auto root = reinterpret_cast<std::uintptr_t>(Srt.data());
        pixelUserData = {static_cast<std::uint32_t>(root), static_cast<std::uint32_t>(root >> 32u)};
        std::copy(pixelOutput.begin(), pixelOutput.end(), Srt.begin() + 8);
    }
    const std::array<ShaderRecompiler::MemoryRegion, 3> pixelMemory{{{reinterpret_cast<std::uintptr_t>(pixelCode.data()), std::as_bytes(pixelCode)}, {reinterpret_cast<std::uintptr_t>(GraphicsTable.data()), std::as_bytes(std::span(GraphicsTable))}, {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(pixelCode.data()), pixelCode, 0, {}},
        {64, 0, pixelUserData, std::nullopt, pixel, std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    const auto pixelResult = ShaderRecompiler::Recompile(fragment);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertexResult, 0},
        {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)}
    }};
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 64u, 64u, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {TargetWidth, TargetHeight}, VK_FORMAT_R8G8B8A8_UNORM, Pixels.size(), 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {TargetWidth, TargetHeight};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(TargetHeight), static_cast<float>(TargetWidth), -static_cast<float>(TargetHeight), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {TargetWidth, TargetHeight}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    state.blendConstants = {};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangle.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
    device.WaitIdle();
    return {vertexResult.PipelineVariantId(), pixelResult.PipelineVariantId()};
}

void RunSharedSamplerTests(AgcDriver::VulkanDevice& device, const std::string& mode, bool draw) {
    Require(mode == "uint" || mode == "sint" || mode == "point", "unknown shared sampler mode");
    Fill();
    const auto floatImage = Image(FloatTexels.data(), Format32Float);
    const auto integerImage = mode == "sint" ? Image(SintTexels.data(), Format32SInt) : Image(UintTexels.data(), Format32UInt);
    const auto& sampler = mode == "point" ? PointClamp : LinearWrap;
    std::array<std::uint32_t, 8> images{};
    std::copy(integerImage.begin(), integerImage.end(), images.begin());
    std::copy(floatImage.begin(), floatImage.end(), images.begin() + 4);
    std::copy(sampler.begin(), sampler.end(), Srt.begin() + 12);
    std::copy(images.begin(), images.end(), Srt.begin() + 16);
    const auto integer = mode == "sint" ? static_cast<std::uint32_t>(SintTexels[0]) : UintTexels[0];
    const auto filtered = std::bit_cast<std::uint32_t>(mode == "point" ? FloatTexels[0] : 0.5f);
    if (draw) {
        std::copy(floatImage.begin(), floatImage.end(), GraphicsTable.begin());
        DrawTables(device, 0u, 0u, true);
        Require(PixelResults[0] == integer, "shared sampler draw: integer texel changed");
        Require(PixelResults[4] == filtered, "shared sampler draw: float filtering changed");
    } else {
        alignas(256) constexpr std::array<std::uint32_t, 29> code{
            0xf4080700u, 0xfa000020u, 0xf4080800u, 0xfa000030u, 0xf4080900u, 0xfa000040u, 0xf4080a00u, 0xfa000050u,
            0x360200bfu, 0x7e020d01u, 0x060202ffu, 0x3f400000u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u,
            0xf09c8f08u, 0x01090401u, 0xf09c8f08u, 0x010a0c01u,
            0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u,
            0xe0781000u, 0x80070408u, 0xe0781400u, 0x80070c08u, 0xbf810000u,
        };
        const auto result = RunDirectCode(device, code, sampler, images);
        Require(Output[0] == integer, "shared sampler dispatch: integer texel changed");
        Require(Output[256] == filtered, "shared sampler dispatch: float filtering changed");
        Require(Holds(result.samplers, sampler), "shared sampler dispatch: original sampler missing");
        Require(Holds(result.samplers, mode == "point" ? PointClamp : PointWrap), "shared sampler dispatch: point sampler missing");
    }
    std::printf("shared sampler %s %s: integer=%u float_bits=%u passed\n", draw ? "draw" : "dispatch", mode.c_str(), integer, filtered);
}

void RunIndirectThreadDimensionTests(AgcDriver::VulkanDevice& device) {
    constexpr std::size_t ArgumentBytes = 1u << 20u;
#ifdef _WIN32
    auto* arguments = static_cast<std::uint32_t*>(VirtualAlloc(nullptr, ArgumentBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
    auto* arguments = static_cast<std::uint32_t*>(std::aligned_alloc(ArgumentBytes, ArgumentBytes));
#endif
    Require(arguments != nullptr, "image table thread dimensions: cannot allocate the argument block");
    struct Registration {
        void* data;
        Registration(void* data, std::size_t bytes) : data(data) { GuestAllocations::Mutation().Add(data, bytes, true, true, true); }
        ~Registration() {
            GuestAllocations::Mutation().Remove(data);
#ifdef _WIN32
            VirtualFree(data, 0, MEM_RELEASE);
#else
            std::free(data);
#endif
        }
    } registered(arguments, ArgumentBytes);
    SetClassRecords();
    Keys = {};
    Keys[1] = 1u;
    constexpr std::uint32_t Threads = Lanes + 10u;
    const auto control = Run(device, ReadTableCode, 2, Lanes, 64);
    Require(!Faulted(control), "image table thread dimensions: the direct dispatch faulted:\n" + control.log);
    const std::span<const std::uint32_t> span(ReadTableCode);
    const std::array<ShaderRecompiler::MemoryRegion, 4> memory{{
        {reinterpret_cast<std::uintptr_t>(span.data()), std::as_bytes(span)},
        {reinterpret_cast<std::uintptr_t>(Srt.data()), std::as_bytes(std::span(Srt))},
        {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
        {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
    }};
    const auto rootAddress = reinterpret_cast<std::uintptr_t>(Srt.data());
    const std::array<std::uint32_t, 2> userData{static_cast<std::uint32_t>(rootAddress), static_cast<std::uint32_t>(rootAddress >> 32u)};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {true, false, false}, false, 1, {~0u, ~0u, ~0u}};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(span.data()), span, 0, {}},
        {64, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 0}
    };
    const auto result = ShaderRecompiler::Recompile(request);
    const auto position = [&](auto matches) { return std::ranges::find_if(result.bindings, matches) - result.bindings.begin(); };
    const auto table = position([](const auto& binding) { return binding.role == ShaderRecompiler::DescriptorRole::ImageTable || binding.role == ShaderRecompiler::DescriptorRole::ImageStorageTable; });
    const auto data = position([](const auto& binding) { return binding.role == ShaderRecompiler::DescriptorRole::ShaderData; });
    const auto unbound = static_cast<std::ptrdiff_t>(result.bindings.size());
    Require(data < unbound, "image table thread dimensions: the shader does not bind its shader data");
    if (result.bindlessHeap) Require(table == unbound, "image table thread dimensions: the heap-lowered shader binds an image table");
    else Require(table < data, "image table thread dimensions: the shader does not bind its image table before its shader data");
    arguments[0] = Threads;
    arguments[1] = 1u;
    arguments[2] = 1u;
    std::fill(Output.begin(), Output.end(), 0xdeadbeefu);
    StderrCapture capture;
    AgcDriver::VulkanDevice::IndirectOutcome outcome{};
    try {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        outcome = device.DispatchIndirect(result, reinterpret_cast<std::uintptr_t>(arguments), {}, reinterpret_cast<std::uintptr_t>(span.data()), nullptr, nullptr, {Lanes, 1u, 1u});
    } catch (...) {
        static_cast<void>(capture.Finish());
        throw;
    }
    device.WaitIdle();
    const auto log = capture.Finish();
    Require(outcome.cpuReason == 0, "image table thread dimensions: the dispatch left the GPU argument path (reason " + std::to_string(outcome.cpuReason) + ")");
    Require(log.find("image table:") == std::string::npos, "image table thread dimensions: the dispatch faulted:\n" + log);
    for (std::uint32_t thread = 0; thread < 2u * Lanes; ++thread) {
        for (std::uint32_t word = 0; word < 4u; ++word) {
            const auto index = thread * 4u + word;
            const auto expected = thread < Threads ? control.words[index] : 0xdeadbeefu;
            Require(Output[index] == expected, "image table thread dimensions: thread " + std::to_string(thread) + " word " + std::to_string(word) + " is " + Hex(Output[index]) + ", expected " + Hex(expected));
        }
    }
}

alignas(256) constexpr std::array<std::uint32_t, 6> PlainVertexCode{
    0xe0382000u, 0x80000005u, 0xbf8c3f70u, 0xf80008cfu, 0x03020100u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 13> PixelSampleTableCode{
    0xbefe0a7eu, 0x8f058504u, 0xf42c0600u, 0x0a000000u, 0x10040010u, 0x10060211u, 0xbf8cc07fu,
    0xf0800f08u, 0x00660402u, 0xbf8c3f70u, 0xf800180fu, 0x07060504u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 24> PixelSampleWaterfallCode{
    0xbefe0a7eu, 0x7e100f00u, 0x2c101082u, 0x36101081u, 0x4a101004u, 0x10040010u, 0x10060211u, 0xbea8047eu,
    0x7e280508u, 0x7d841014u, 0xbeaa246au, 0x8f158514u, 0xf42c0600u, 0x2a000000u, 0xbf8cc07fu, 0xf0800f08u,
    0x00660402u, 0x8afe6a2au, 0xbf89fff5u, 0xbefe0428u, 0xbf8c3f70u, 0xf800180fu, 0x07060504u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 31> PixelRuntimePointerCode{
    0xbefe0a7eu, 0x7e100f00u, 0x2c101082u, 0x36101081u, 0x4a101004u, 0x10040010u, 0x10060211u, 0x361c1081u,
    0x341c1c83u, 0xe0341000u, 0x80000c0eu, 0xbf8c0070u, 0xbea8047eu, 0x7e280508u, 0x7e2c050cu, 0x7e2e050du,
    0x7d841014u, 0xbeaa246au, 0x8f158514u, 0xf40c060bu, 0x2a000000u, 0xbf8cc07fu, 0xf0800f08u, 0x00660402u,
    0x8afe6a2au, 0xbf89fff3u, 0xbefe0428u, 0xbf8c3f70u, 0xf800180fu, 0x07060504u, 0xbf810000u,
};

alignas(256) constexpr auto PixelRuntimeSamplerCode = [] {
    std::array<std::uint32_t, PixelRuntimePointerCode.size() + 3u> code{};
    std::copy_n(PixelRuntimePointerCode.begin(), 19u, code.begin());
    code[19] = 0xf40c030bu;
    code[20] = PixelRuntimePointerCode[20];
    code[21] = PixelSampleTableCode[1];
    code[22] = PixelSampleTableCode[2];
    code[23] = PixelSampleTableCode[3];
    std::copy(PixelRuntimePointerCode.begin() + 21u, PixelRuntimePointerCode.end(), code.begin() + 24u);
    code[28] = 0xbf89fff0u;
    return code;
}();

constexpr std::uint32_t SpirvGroupNonUniformQuad = 68u;
constexpr std::uint32_t SpirvQuadBroadcast = 365u;
constexpr std::uint32_t SampleSize = 64;
constexpr std::uint32_t SampleMips = 4;
constexpr std::uint32_t SampleTextures = 3;
constexpr std::uint32_t Format8888UNorm = 56;
alignas(4096) std::array<std::array<std::uint8_t, 65536>, SampleTextures> SampleTexels{};
alignas(256) std::array<std::uint32_t, SampleTextures * 8> SampleTable{};
constexpr std::array<std::uint32_t, 4> SamplePointSampler{0u, 0xfffu << 12u, 1u << 26u, 0u};

std::uint8_t SampleLevelMark(std::uint32_t level) {
    return static_cast<std::uint8_t>(10u + 40u * level);
}

std::uint8_t SampleTextureMark(std::uint32_t texture) {
    return static_cast<std::uint8_t>(40u + 50u * texture);
}

std::array<std::uint32_t, 8> SampleDescriptor(const void* texels) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format8888UNorm << 20u) | (((SampleSize - 1u) & 3u) << 30u),
        ((SampleSize - 1u) >> 2u) | ((SampleSize - 1u) << 14u),
        0xfacu | ((SampleMips - 1u) << 16u) | (Type2D << 28u),
        0u,
        (SampleMips - 1u) << 4u,
        0u,
        0u,
    };
}

std::array<std::uint32_t, 8> FillMipMarks(std::span<std::uint8_t> bytes, std::uint32_t texture, const std::string& what) {
    const auto descriptor = SampleDescriptor(bytes.data());
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(descriptor));
    Require(geometry.guestBytes <= bytes.size() && geometry.mips.size() == SampleMips, what + ": the mipped texture does not fit its storage");
    std::fill(bytes.begin(), bytes.end(), std::uint8_t{0xee});
    for (std::uint32_t level = 0; level < SampleMips; ++level) {
        const auto& mip = geometry.mips[level];
        for (std::uint64_t offset = 0; offset + 4u <= mip.tiledSize; offset += 4u) {
            auto* texel = &bytes[geometry.GuestLayerOffset(0) + mip.tiledOffset + offset];
            texel[0] = SampleLevelMark(level);
            texel[1] = SampleTextureMark(texture);
            texel[2] = 7u;
            texel[3] = 255u;
        }
    }
    return descriptor;
}

void FillSampleTextures() {
    for (std::uint32_t texture = 0; texture < SampleTextures; ++texture) {
        const auto descriptor = FillMipMarks(SampleTexels[texture], texture, "image table pixel sampling");
        std::copy(descriptor.begin(), descriptor.end(), SampleTable.begin() + texture * 8u);
    }
}

struct PixelDraw {
    bool vertexHeap = false;
    bool pixelHeap = false;
    bool pixelTableBinding = false;
    std::size_t pixelTableRegistrations = 0;
    std::vector<ShaderRecompiler::BindlessImageAbi::TableRegistration> pixelTables;
    std::uint32_t quadBroadcasts = 0;
};

PixelDraw DrawPixelTable(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> pixelCode, std::span<const std::uint32_t> table, std::uint32_t key, const std::array<std::uint32_t, 4>& sampler, float scaleU, float scaleV, bool noFragmentQuad = false, std::optional<std::uint64_t> borderTable = std::nullopt, bool prepared = false, std::span<const std::uint32_t> samplerTable = {}) {
    auto target = device.Target();
    if (noFragmentQuad) target.bindlessFragmentSubgroups = false;
    std::fill(Pixels.begin(), Pixels.end(), std::byte{0xa5});
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto vertices = VertexBuffer(Triangle.data(), 16u, static_cast<std::uint32_t>(Triangle.size()));
    std::copy(vertices.begin(), vertices.end(), vertexUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(PlainVertexCode.data()), std::as_bytes(std::span(PlainVertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(PlainVertexCode.data()), PlainVertexCode, 0, {}},
        {64, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    const auto vertexResult = ShaderRecompiler::Recompile(vertex);
    const auto vertexPush = static_cast<std::uint32_t>(vertexResult.pushConstants.size());
    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.wave32 = false;
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    pixel.posX = true;
    pixel.posY = true;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    std::vector<std::uint32_t> pixelUserData(18, 0u);
    const auto tableBuffer = Buffer(table.data(), static_cast<std::uint32_t>(table.size_bytes()));
    std::copy(tableBuffer.begin(), tableBuffer.end(), pixelUserData.begin());
    pixelUserData[4] = key;
    std::copy(sampler.begin(), sampler.end(), pixelUserData.begin() + 12);
    pixelUserData[16] = std::bit_cast<std::uint32_t>(scaleU);
    pixelUserData[17] = std::bit_cast<std::uint32_t>(scaleV);
    std::vector<ShaderRecompiler::MemoryRegion> pixelMemory{{reinterpret_cast<std::uintptr_t>(pixelCode.data()), std::as_bytes(pixelCode)}, {reinterpret_cast<std::uintptr_t>(table.data()), std::as_bytes(table)}};
    if (!samplerTable.empty()) pixelMemory.push_back({reinterpret_cast<std::uintptr_t>(samplerTable.data()), std::as_bytes(samplerTable)});
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(pixelCode.data()), pixelCode, 0, {}},
        {64, 0, pixelUserData, std::nullopt, pixel, std::nullopt, std::span<const ShaderRecompiler::MemoryRegion>(pixelMemory)},
        target,
        PixelPushLayout(vertexPush, target)
    };
    const auto pixelResult = [&]() -> ShaderRecompiler::RecompileResult {
        if (!prepared) return ShaderRecompiler::Recompile(fragment);
        ShaderRecompiler::RequestMemoryView view(fragment.context.memory);
        const auto runtime = view.MakeRuntime(fragment.context.userData, fragment.shader.codeAddress);
        const auto invocation = ShaderRecompiler::PreparedShaderInvocation::TryCreate(fragment, ShaderRecompiler::PrepareShader(fragment));
        Require(invocation.has_value(), "prepared pixel shader did not match the draw");
        return *invocation->Materialize(*invocation->Capture(runtime));
    }();
    static std::set<const std::uint32_t*> reported;
    if (reported.insert(pixelCode.data()).second) std::printf("image table pixel shader of %zu code words: %zu SPIR-V words (%s)\n", pixelCode.size(), pixelResult.spirv.size(), pixelResult.bindlessHeap ? "bindless heap" : "old table path");
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertexResult, 0},
        {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)}
    }};
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 64u, 64u, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {TargetWidth, TargetHeight}, VK_FORMAT_R8G8B8A8_UNORM, Pixels.size(), 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {TargetWidth, TargetHeight};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(TargetHeight), static_cast<float>(TargetWidth), -static_cast<float>(TargetHeight), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {TargetWidth, TargetHeight}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    state.blendConstants = {};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangle.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders, {}, nullptr, nullptr, 0u, nullptr, borderTable);
    device.WaitIdle();
    PixelDraw result;
    result.vertexHeap = vertexResult.bindlessHeap;
    result.pixelHeap = pixelResult.bindlessHeap;
    result.pixelTableRegistrations = pixelResult.bindlessTables.size();
    result.pixelTables = pixelResult.bindlessTables;
    ForEachSpirvInstruction(pixelResult.spirv.Words(), [&](std::uint32_t opcode, std::span<const std::uint32_t>) {
        if (opcode == SpirvQuadBroadcast) ++result.quadBroadcasts;
    });
    result.pixelTableBinding = std::any_of(pixelResult.bindings.begin(), pixelResult.bindings.end(), [](const auto& binding) { return binding.role == ShaderRecompiler::DescriptorRole::ImageTable; });
    return result;
}

bool FragmentHeap(const ShaderRecompiler::SpirvTarget& target) {
    constexpr std::uint32_t ballot = 64u;
    return target.bindlessImages && target.bindlessFragmentSubgroups && target.subgroupSize >= 4u &&
           std::ranges::find(target.supportedCapabilities, SpirvGroupNonUniformQuad) != target.supportedCapabilities.end() &&
           std::ranges::find(target.supportedCapabilities, ballot) != target.supportedCapabilities.end();
}

void RequirePixelHeap(const PixelDraw& drawn, const std::string& what, AgcDriver::VulkanDevice& device, bool noFragmentQuad = false) {
    const bool heap = !noFragmentQuad && FragmentHeap(device.Target());
    Require((drawn.quadBroadcasts != 0u) == heap, what + ": the implicit-LOD heap sample has " + std::to_string(drawn.quadBroadcasts) + " quad broadcasts");
    Require(drawn.quadBroadcasts == 0u || (drawn.quadBroadcasts >= 8u && drawn.quadBroadcasts % 4u == 0u), what + ": the quad fallback broadcasts " + std::to_string(drawn.quadBroadcasts) + " values, not the mode and the image slot (and the sampler slot) of the chosen lane from each of the 4 lanes");
    Require(drawn.pixelHeap == heap, what + ": the pixel shader was " + (drawn.pixelHeap ? "" : "not ") + "lowered to the descriptor heap");
    Require(!drawn.vertexHeap, what + ": the table-free vertex shader was lowered to the descriptor heap");
    Require(!heap || !drawn.pixelTableBinding, what + ": the heap-served pixel table kept its image table binding");
}

std::array<std::uint32_t, 4> PixelAt(std::uint32_t x, std::uint32_t y) {
    std::array<std::uint32_t, 4> value{};
    for (std::uint32_t component = 0; component < 4u; ++component) value[component] = std::to_integer<std::uint32_t>(Pixels[(y * TargetWidth + x) * 4u + component]);
    return value;
}

void RequirePixels(const std::function<std::array<std::uint32_t, 4>(std::uint32_t, std::uint32_t)>& expected, const std::string& what) {
    for (std::uint32_t y = 0; y < TargetHeight; ++y) {
        for (std::uint32_t x = 0; x < TargetWidth; ++x) {
            const auto value = PixelAt(x, y);
            const auto wanted = expected(x, y);
            if (value == wanted) continue;
            Require(false, what + ": pixel " + std::to_string(x) + "," + std::to_string(y) + " is (" + std::to_string(value[0]) + ", " + std::to_string(value[1]) + ", " + std::to_string(value[2]) + ", " + std::to_string(value[3]) + "), expected (" + std::to_string(wanted[0]) + ", " + std::to_string(wanted[1]) + ", " + std::to_string(wanted[2]) + ", " + std::to_string(wanted[3]) + ")");
        }
    }
}

struct PixelRegistration {
    void* data;
    PixelRegistration(void* data, std::size_t bytes) : data(data) { GuestAllocations::Mutation().Add(data, bytes, true, true, true); }
    ~PixelRegistration() { GuestAllocations::Mutation().Remove(data); }
};

Outcome RunRuntimePointer(AgcDriver::VulkanDevice& device, std::uint32_t groups, std::uint64_t palette) {
    for (std::uint32_t copy = 0; copy < 2u; ++copy) {
        Keys[60u + copy * 2u] = static_cast<std::uint32_t>(palette);
        Keys[61u + copy * 2u] = static_cast<std::uint32_t>(palette >> 32u);
    }
    return RunPointer(device, RuntimePointerCode, groups);
}

void RunRuntimeCaptureStorageTableTest(AgcDriver::VulkanDevice& device) {
    alignas(256) static std::array<std::array<std::uint32_t, Width * Height>, 2> storage{};
    Fill();
    std::fill(Root.begin(), Root.end(), 0u);
    Keys.fill(0u);
    Table.fill(0u);
    SetEntry(0, Image(FloatTexels.data(), Format32Float));
    SetRecord(0, PointClamp, Image(storage[0].data(), Format32UInt));
    SetRecord(1, PointClamp, Image(storage[1].data(), Format32UInt));
    const auto keys = Buffer(Keys.data(), static_cast<std::uint32_t>(sizeof(Keys)));
    const auto output = Buffer(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    const auto storageTable = Buffer(Table.data(), static_cast<std::uint32_t>(sizeof(Table)));
    std::copy(keys.begin(), keys.end(), Root.begin());
    std::copy(output.begin(), output.end(), Root.begin() + 4);
    std::copy(PointClamp.begin(), PointClamp.end(), Root.begin() + 8);
    std::copy(storageTable.begin(), storageTable.end(), Root.begin() + RuntimeCaptureStorageTableOffset / 4u);
    const auto palette = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Root.data())) + PaletteOffset;
    for (std::size_t index = 60; index < 64; index += 2) {
        Keys[index] = static_cast<std::uint32_t>(palette);
        Keys[index + 1u] = static_cast<std::uint32_t>(palette >> 32u);
    }
    const std::span<const std::uint32_t> code(RuntimePointerWithStorageTableCode);
    const std::array<ShaderRecompiler::MemoryRegion, 4> memory{{
        {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
        {reinterpret_cast<std::uintptr_t>(Root.data()), std::as_bytes(std::span(Root.data(), PaletteBytes / 4u))},
        {reinterpret_cast<std::uintptr_t>(Keys.data()), std::as_bytes(std::span(Keys))},
        {reinterpret_cast<std::uintptr_t>(Table.data()), std::as_bytes(std::span(Table))},
    }};
    PixelRegistration registeredRoot(Root.data(), Root.size() * sizeof(Root[0])), registeredKeys(Keys.data(), sizeof(Keys));
    PixelRegistration registeredFirst(storage[0].data(), sizeof(storage[0])), registeredSecond(storage[1].data(), sizeof(storage[1]));
    expectBindlessTables = false;
    const auto result = Execute(device, code, Root.data(), memory, 1, Lanes, 64);
    Require(result.bindlessHeap && result.storageTableBound && !Faulted(result), "runtime capture: dispatch did not use both the heap and the legacy storage table:\n" + result.log);
    AgcDriver::Graphics::StorageTexture::FlushAllPending("runtime capture storage table test");
    for (std::uint32_t lane = 0; lane < Width; ++lane) Require(storage[0][lane] == lane, "runtime capture: the legacy storage table did not write the expected texel");
}

void RunRuntimeAddressTests(AgcDriver::VulkanDevice& device) {
    Fill();
    const auto floatImage = Image(FloatTexels.data(), Format32Float);
    const auto uintImage = Image(UintTexels.data(), Format32UInt);
    const auto sintImage = Image(SintTexels.data(), Format32SInt);
    const std::array<std::uint32_t, 4> invalid{0x1234u, 0x5678u, 0x9abcu, 0x1000ffacu};
    const std::array<std::function<std::uint32_t(std::uint32_t)>, 3> texels{
        [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[x]); },
        [](std::uint32_t x) { return UintTexels[x]; },
        [](std::uint32_t x) { return static_cast<std::uint32_t>(SintTexels[x]); },
    };
    std::fill(Root.begin(), Root.end(), 0u);
    SetEntry(0, floatImage);
    SetEntry(1, uintImage);
    SetEntry(2, sintImage);
    SetEntry(7, invalid);
    SetEntry(8, sintImage);
    SetEntry(9, floatImage);
    SetEntry(10, uintImage);
    Keys = {};
    for (std::uint32_t group = 0; group < 3u; ++group) Keys[group] = group;
    const auto palette = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Root.data())) + PaletteOffset;
    PixelRegistration registeredRoot(Root.data(), Root.size() * sizeof(std::uint32_t)), registeredKeys(Keys.data(), sizeof(Keys));
    Require(device.BindlessService() != nullptr, "runtime image address: the device has no texture service");
    const auto& service = *device.BindlessService();
    expectBindlessTables = false;
    const auto before = service.Totals();
    const auto first = RunRuntimePointer(device, 3, palette);
    Require(first.bindlessHeap && first.bindlessTables.empty() && !first.imageTableBinding, "runtime image address: the T# behind a runtime pointer was not read through the bindless heap without a table");
    Require(!Faulted(first), "runtime image address: the first dispatch faulted:\n" + first.log);
    const auto served = RunRuntimePointer(device, 3, palette);
    Require(!Faulted(served), "runtime image address: the served dispatch faulted:\n" + served.log);
    for (std::uint32_t group = 0; group < 3u; ++group) RequireRed(served, group, Lanes, texels[group], "runtime image address: entry " + std::to_string(group));
    Require(service.Totals().misses - before.misses == 3u, "runtime image address: expected the 3 T#s to arrive through the miss ring, got " + std::to_string(service.Totals().misses - before.misses));

    const auto moved = palette + 8u * 32u;
    static_cast<void>(RunRuntimePointer(device, 3, moved));
    const auto movedServed = RunRuntimePointer(device, 3, moved);
    Require(!Faulted(movedServed) && movedServed.variantId == served.variantId, "runtime image address: a moved pointer faulted or specialized another module:\n" + movedServed.log);
    for (std::uint32_t group = 0; group < 3u; ++group) RequireRed(movedServed, group, Lanes, texels[(group + 2u) % 3u], "runtime image address: moved pointer, entry " + std::to_string(group));

    Keys[0] = 7;
    static_cast<void>(RunRuntimePointer(device, 1, palette));
    const auto selected = RunRuntimePointer(device, 1, palette);
    char address[32];
    std::snprintf(address, sizeof(address), "0x%llx", static_cast<unsigned long long>(palette + 7u * 32u));
    Require(Faulted(selected) && selected.log.find("not an image") != std::string::npos && selected.log.find(address) != std::string::npos && selected.log.find("00001234") != std::string::npos, "runtime image address: an invalid T# did not report its address, words and reason:\n" + selected.log);
    Require(Zeros(selected), "runtime image address: a refused T# did not sample zeros");

    Keys[0] = 1;
    const auto wrapping = ~std::uint64_t{0} - 31u;
    static_cast<void>(RunRuntimePointer(device, 1, wrapping));
    const auto wrapped = RunRuntimePointer(device, 1, wrapping);
    Require(wrapped.log.find("BDA access failed") != std::string::npos && wrapped.log.find("reason=" + std::to_string(static_cast<std::uint32_t>(ShaderRecompiler::BdaAbi::FaultReason::InvalidDescriptor))) != std::string::npos && wrapped.log.find("reason=" + std::to_string(static_cast<std::uint32_t>(ShaderRecompiler::BdaAbi::FaultReason::Unmapped))) == std::string::npos, "runtime image address: a pointer whose record offset wraps past 64 bits was read instead of rejected as an invalid descriptor:\n" + wrapped.log);
    Require(Zeros(wrapped), "runtime image address: a pointer whose record offset wraps past 64 bits did not sample zeros");
    expectBindlessTables = true;
    std::puts("runtime image address: T#s behind a runtime pointer are served through the miss ring");
}

void RunPixelSampleTests(AgcDriver::VulkanDevice& device) {
    FillSampleTextures();
    for (std::uint32_t texture = 0; texture < SampleTextures; ++texture) {
        for (std::uint32_t level = 0; level < 3u; ++level) {
            const auto scale = static_cast<float>(1u << level) / static_cast<float>(SampleSize);
            const auto what = "image table pixel sampling: texture " + std::to_string(texture) + " at implicit level " + std::to_string(level);
            const auto drawn = DrawPixelTable(device, PixelSampleTableCode, SampleTable, texture, SamplePointSampler, scale, scale);
            RequirePixelHeap(drawn, what, device);
            RequirePixels([&](std::uint32_t, std::uint32_t) { return std::array<std::uint32_t, 4>{SampleLevelMark(level), SampleTextureMark(texture), 7u, 255u}; }, what);
        }
    }
    for (std::uint32_t base = 0; base + 1u < SampleTextures; ++base) {
        for (std::uint32_t level = 0; level < 2u; ++level) {
            const auto scale = static_cast<float>(1u << level) / static_cast<float>(SampleSize);
            const auto what = "image table pixel sampling: per-pixel texture " + std::to_string(base) + " or " + std::to_string(base + 1u) + " at implicit level " + std::to_string(level);
            const auto drawn = DrawPixelTable(device, PixelSampleWaterfallCode, SampleTable, base, SamplePointSampler, scale, scale);
            RequirePixelHeap(drawn, what, device);
            RequirePixels([&](std::uint32_t x, std::uint32_t) { return std::array<std::uint32_t, 4>{SampleLevelMark(level), SampleTextureMark(base + ((x >> 2u) & 1u)), 7u, 255u}; }, what);
        }
    }
    if (BindlessHeap()) {
        const auto scale = 1.0f / static_cast<float>(SampleSize);
        const auto fallback = DrawPixelTable(device, PixelSampleTableCode, SampleTable, 0u, SamplePointSampler, scale, scale, true);
        Require(!fallback.pixelHeap && fallback.pixelTableBinding, "a fragment target without quad operations did not use conventional images");
        RequirePixels([](std::uint32_t, std::uint32_t) { return std::array<std::uint32_t, 4>{SampleLevelMark(0u), SampleTextureMark(0u), 7u, 255u}; }, "conventional implicit LOD after bindless fallback");
    }
    std::puts("image table pixel sampling: implicit LOD and per-pixel textures passed");
}

void RunLazyAliasWrite(AgcDriver::VulkanDevice& device) {
    constexpr std::size_t Bytes = 65536;
    struct Backing {
        std::int64_t physical = -1;
        ~Backing() {
            if (physical >= 0) sceKernelReleaseDirectMemory(physical, Bytes);
        }
    } backing;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, Bytes, Bytes, 0, &backing.physical) == 0,
        "lazy alias write: cannot allocate direct memory");
    void* first = nullptr;
    void* second = nullptr;
    Require(sceKernelMapDirectMemory(&first, Bytes, 0x33, 0, backing.physical, Bytes) == 0,
        "lazy alias write: cannot map the sampled view");
    Require(sceKernelMapDirectMemory(&second, Bytes, 0x33, 0, backing.physical, Bytes) == 0 && second != first,
        "lazy alias write: cannot map a second guest view of the same backing");
    const auto write = [&](void* view, std::uint32_t mark) {
        const GuestArena::HostWrite notify(view, Bytes);
        return FillMipMarks(std::span(static_cast<std::uint8_t*>(view), Bytes), mark, "lazy alias write");
    };
    alignas(256) static std::array<std::uint32_t, 8> table{};
    table = write(first, 0u);
    PixelRegistration registeredTable(table.data(), sizeof(table));

    const auto* service = device.BindlessService();
    Require(service != nullptr, "lazy alias write: the device has no texture service");
    const auto draw = [&] {
        constexpr auto Scale = 1.0f / static_cast<float>(SampleSize);
        const auto drawn = DrawPixelTable(device, PixelSampleTableCode, table, 0u, SamplePointSampler, Scale, Scale);
        RequirePixelHeap(drawn, "lazy alias write", device);
    };
    const auto check = [&](std::uint32_t mark, const char* what) {
        RequirePixels([&](std::uint32_t, std::uint32_t) {
            return std::array<std::uint32_t, 4>{SampleLevelMark(0u), SampleTextureMark(mark), 7u, 255u};
        }, what);
    };

    const auto cold = service->Totals();
    draw();
    Require(service->Totals().primedRecords == cold.primedRecords, "lazy alias write: the first draw decoded table records");
    draw();
    check(0u, "lazy alias write: warm draw N");
    const auto warm = service->Totals();
    Require(warm.serves > cold.serves && warm.missesResolved > cold.missesResolved && warm.created > cold.created,
        "lazy alias write: draw N did not sample a key resolved from a GPU miss");

    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto observed = AgcDriver::GuestMemory::ThreadCollectEpoch();
    static_cast<void>(AgcDriver::GuestMemory::CollectWrites(reinterpret_cast<std::uint64_t>(first), Bytes));
    static_cast<void>(write(second, 1u));
    Require(std::memcmp(first, second, Bytes) == 0, "lazy alias write: the write did not reach the sampled guest view");
    draw();
    check(0u, "lazy alias write: draw N+1 before present");
    const auto beforePresent = service->Totals();
    Require(beforePresent.revalidated == warm.revalidated && beforePresent.created == warm.created &&
            beforePresent.missesResolved == warm.missesResolved,
        "lazy alias write: draw N+1 did not reuse the warm key within the frame");

    Require(AgcDriver::GuestMemory::ThreadCollectEpoch() == observed, "lazy alias write: the collection of the sampled view made before the alias write left the presenting thread's collect epoch");
    device.BindlessPresentWait();
    Require(service->Totals().stale > beforePresent.stale, "lazy alias write: present did not revalidate the changed texture");
    draw();
    check(1u, "lazy alias write: first draw after present");
    Require(service->Totals().missesResolved == warm.missesResolved,
        "lazy alias write: the first draw after present resolved a new key");
    std::puts("lazy alias write: draw N+1 sampled the old data, and the first draw after present sampled the alias write");
}

void RunPixelCustomBorderTests(AgcDriver::VulkanDevice& device) {
    struct alignas(256) BorderTable {
        std::array<float, 4> color;
    };
    static std::array<BorderTable, 2> colors{{{{1.0f, 0.0f, 0.0f, 1.0f}}, {{0.0f, 1.0f, 0.0f, 1.0f}}}};
    PixelRegistration registeredColors(colors.data(), sizeof(colors));
    auto sampler = SamplePointSampler;
    sampler[0] |= 6u;
    sampler[3] = 3u << 30u;
    for (std::size_t index = 0u; index < colors.size(); ++index) {
        const auto base = reinterpret_cast<std::uintptr_t>(colors[index].color.data());
        const auto sampled = DrawPixelTable(device, PixelSampleTableCode, SampleTable, 0u, sampler, 2.0f, 2.0f, false, base, index != 0u);
        Require(!sampled.pixelHeap, "a direct custom-border sampler reached the bindless heap");
        RequirePixels([&](std::uint32_t, std::uint32_t) {
            return std::array<std::uint32_t, 4>{index == 0u ? 255u : 0u, index == 0u ? 0u : 255u, 0u, 255u};
        }, "direct sampler uses the current draw's custom border");
    }
    std::puts("direct custom-border sampler fallback passed");
}

void RunPixelRuntimeAddressTests(AgcDriver::VulkanDevice& device) {
    alignas(256) static std::array<std::uint32_t, 8> pointers{};
    FillSampleTextures();
    const auto table = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(SampleTable.data()));
    for (std::uint32_t copy = 0; copy < 2u; ++copy) {
        pointers[copy * 2u] = static_cast<std::uint32_t>(table);
        pointers[copy * 2u + 1u] = static_cast<std::uint32_t>(table >> 32u);
    }
    const auto scale = 1.0f / static_cast<float>(SampleSize);
    PixelRegistration registeredTable(SampleTable.data(), sizeof(SampleTable));
    Require(device.BindlessService() != nullptr, "runtime image address pixel: the device has no texture service");
    const auto& service = *device.BindlessService();
    for (std::uint32_t base = 0; base + 1u < SampleTextures; ++base) {
        const auto what = "runtime image address pixel: per-pixel texture " + std::to_string(base) + " or " + std::to_string(base + 1u) + " behind a waterfall pointer";
        const auto before = service.Totals();
        const auto first = DrawPixelTable(device, PixelRuntimePointerCode, pointers, base, SamplePointSampler, scale, scale);
        RequirePixelHeap(first, what, device);
        Require(first.pixelTableRegistrations == 0u, what + ": the runtime pointer registered a static table");
        static_cast<void>(DrawPixelTable(device, PixelRuntimePointerCode, pointers, base, SamplePointSampler, scale, scale));
        RequirePixels([&](std::uint32_t x, std::uint32_t) { return std::array<std::uint32_t, 4>{SampleLevelMark(0), SampleTextureMark(base + ((x >> 2u) & 1u)), 7u, 255u}; }, what);
        const auto misses = service.Totals().misses - before.misses;
        if (base == 0u) Require(misses == 2u, what + ": the cold pair did not produce both descriptor misses");
        else Require(misses <= 2u, what + ": more than its 2 T#s missed");
    }
    alignas(256) static constexpr auto mixedQuadCode = [] {
        auto code = PixelRuntimePointerCode;
        code[2] = 0x2c101080u;
        return code;
    }();
    const auto mixed = DrawPixelTable(device, mixedQuadCode, pointers, 0u, SamplePointSampler, 2.0f * scale, 2.0f * scale);
    RequirePixelHeap(mixed, "runtime image address mixed quad", device);
    Require(mixed.quadBroadcasts == 0u || mixed.quadBroadcasts >= 20u,
        "runtime image address mixed quad: implicit samples share a lane-divergent mode switch");
    RequirePixels([](std::uint32_t x, std::uint32_t) { return std::array<std::uint32_t, 4>{SampleLevelMark(1u), SampleTextureMark(x & 1u), 7u, 255u}; }, "runtime image address mixed quad");

    alignas(256) static std::array<std::uint32_t, 24> runtimeSamplers{};
    alignas(256) static std::array<std::uint32_t, 16> samplerRoots{};
    for (std::size_t record = 0u; record < runtimeSamplers.size(); record += 8u) {
        std::copy(SamplePointSampler.begin(), SamplePointSampler.end(), runtimeSamplers.begin() + static_cast<std::ptrdiff_t>(record));
    }
    PixelRegistration registeredSamplers(runtimeSamplers.data(), sizeof(runtimeSamplers));
    const auto samplerAddress = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(runtimeSamplers.data()));
    for (std::size_t slot = 0u; slot < 2u; ++slot) {
        samplerRoots[slot * 2u] = static_cast<std::uint32_t>(samplerAddress);
        samplerRoots[slot * 2u + 1u] = static_cast<std::uint32_t>(samplerAddress >> 32u);
    }
    std::copy_n(SampleTable.begin(), 8u, samplerRoots.begin() + 8u);
    const auto drawRuntimeSampler = [&](const std::string& what) {
        StderrCapture capture;
        std::string log;
        PixelDraw drawn;
        try {
            drawn = DrawPixelTable(device, PixelRuntimeSamplerCode, samplerRoots, 1u, SamplePointSampler, scale, scale);
        } catch (const std::exception& error) {
            log = error.what();
        }
        log += capture.Finish();
        Require(log.find("bindless images: shader") == std::string::npos && log.find("through the bindless heap") == std::string::npos && log.find("BDA access failed") == std::string::npos, what + " reported a shader fault:\n" + log);
        RequirePixelHeap(drawn, what, device);
    };
    const auto beforeSampler = service.Totals();
    drawRuntimeSampler("runtime sampler address pixel: the first draw");
    device.BindlessPresentWait();
    drawRuntimeSampler("runtime sampler address pixel: the second draw");
    Require(service.Totals().misses > beforeSampler.misses, "runtime sampler address pixel: the first draw did not report its unseen sampler key");
    RequirePixels([](std::uint32_t, std::uint32_t) { return std::array<std::uint32_t, 4>{SampleLevelMark(0u), SampleTextureMark(0u), 7u, 255u}; }, "runtime sampler address pixel: the second draw");
    std::puts("runtime image address pixel: T#s and S#s behind a waterfall pointer are served through the miss ring");
}

void RunPixelRefusalTests(AgcDriver::VulkanDevice& device) {
    using Kind = AgcDriver::Graphics::BindlessRefusalKind;
    const auto& service = *device.BindlessService();
    FillSampleTextures();
    auto invalid = SampleDescriptor(SampleTexels[2].data());
    invalid[3] = (invalid[3] & ~(0xfu << 28u)) | (1u << 28u);
    std::copy(invalid.begin(), invalid.end(), SampleTable.begin() + 2u * 8u);
    const auto scale = 1.0f / static_cast<float>(SampleSize);
    const auto kinds = [](const auto& totals) {
        std::uint64_t sum = 0;
        for (const auto count : totals.refusals) sum += count;
        return sum;
    };
    const auto refusedDraw = [&] {
        StderrCapture capture;
        std::string reason;
        try {
            static_cast<void>(DrawPixelTable(device, PixelSampleTableCode, SampleTable, 2u, SamplePointSampler, scale, scale));
        } catch (const std::exception& error) {
            reason = error.what();
        }
        reason += capture.Finish();
        return reason;
    };
    const auto noMode = static_cast<std::size_t>(Kind::NoMode);
    const auto before = service.Totals();
    const auto first = refusedDraw();
    Require(first.find("through the bindless heap") != std::string::npos && first.find("rejected by the driver") != std::string::npos && first.find("matches no runtime mode") != std::string::npos, "bindless pixel refusal: a pixel draw that selected a refused entry did not fault with its reason: " + first);
    const auto after = service.Totals();
    Require(after.refused - before.refused == 1u && after.refusals[noMode] - before.refusals[noMode] == 1u && kinds(after) - kinds(before) == 1u, "bindless pixel refusal: the draw's refusal was not counted once as no-mode: refused " + std::to_string(after.refused - before.refused) + ", by kind " + std::to_string(kinds(after) - kinds(before)) + ", no-mode " + std::to_string(after.refusals[noMode] - before.refusals[noMode]));
    const auto second = refusedDraw();
    const auto again = service.Totals();
    Require(second.find("matches no runtime mode") != std::string::npos && again.refused == after.refused && kinds(again) == kinds(after) && again.created == after.created, "bindless pixel refusal: a second draw did not fault on the cached refusal, or refused the key again: " + second);
    FillSampleTextures();
    std::puts("bindless pixel refusal: a pixel draw that selected a key-determined refusal faulted with its reason, counted once as no-mode, then cached");
}

void RunForcedDegammaTests(AgcDriver::VulkanDevice& device) {
    alignas(256) static std::array<std::uint32_t, Width * Height> texels{};
    texels.fill(0x80808080u);
    const auto image = Image(texels.data(), Format8888UNorm);
    auto forced = PointClamp;
    forced[0] |= 1u << 20u;
    Keys = {};
    SetRecord(0, PointClamp, image);
    const auto requireRed = [](const Outcome& outcome, float expected, const std::string& what) {
        const auto red = std::bit_cast<float>(outcome.words[0]);
        Require(red > expected - 0.005f && red < expected + 0.005f, "image table: " + what + " read red " + std::to_string(red) + ", expected " + std::to_string(expected));
    };
    const auto runTable = [&](const std::array<std::uint32_t, 4>& sampler) {
        auto outcome = RunDirectCode(device, TableDirectSamplerCode, sampler, image);
        Require(!Faulted(outcome) && outcome.bindlessHeap == BindlessHeap() && (outcome.bindlessHeap || outcome.sampledTableBinding), "image table: a forced degamma case did not sample through the requested table path:\n" + outcome.log);
        return outcome;
    };
    requireRed(runTable(PointClamp), 0.501961f, "an entry without FORCE_DEGAMMA");
    const auto table = runTable(forced);
    const auto direct = RunDirect(device, forced, image);
    requireRed(direct, 0.215861f, "the direct control with FORCE_DEGAMMA");
    requireRed(table, 0.215861f, "an entry with FORCE_DEGAMMA");
    Require(Group(table, 0) == Group(direct, 0), "image table: an entry with FORCE_DEGAMMA differs from the direct binding of the same words");
    requireRed(runTable(PointClamp), 0.501961f, "an entry sampled without FORCE_DEGAMMA again");
    SetClassRecords();
    std::puts("image table: a sampler that forces degamma decodes a UNORM entry as sRGB");
}

void RunDynamicStorageMipTableTests(AgcDriver::VulkanDevice& device) {
    alignas(256) constexpr std::array<std::uint32_t, 19> code{
        0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u,
        0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u,
        0xf42c0902u, 0x24000010u,
        0x36020083u, 0x2c040084u, 0x2c060082u, 0x36060683u,
        0x7e080300u, 0xf0240108u, 0x00090401u, 0xbf810000u,
        0xbf810000u,
    };
    alignas(256) constexpr std::array<std::uint32_t, 28> readCode{
        0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u,
        0xf4080700u, 0xfa000020u,
        0x8f108202u, 0xf4200444u, 0x20000000u, 0x9312b011u,
        0xf42c0902u, 0x24000010u,
        0x36020083u, 0x2c040084u, 0x36040481u, 0x2c060082u, 0x36060683u,
        0xf0040f08u, 0x00090401u,
        0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u,
        0xe0781000u, 0x80070408u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
    };
    constexpr std::uint32_t texWidth = 256u;
    constexpr std::uint32_t texHeight = 256u;
    constexpr std::size_t backingBytes = 2u * 1024u * 1024u;
    alignas(4096) static std::array<std::uint8_t, backingBytes + 65536u> storageA{};
    alignas(4096) static std::array<std::uint8_t, backingBytes + 65536u> storageB{};
    auto* const bytesA = reinterpret_cast<std::uint8_t*>((reinterpret_cast<std::uintptr_t>(storageA.data()) + 0xffffu) & ~std::uintptr_t{0xffffu});
    auto* const bytesB = reinterpret_cast<std::uint8_t*>((reinterpret_cast<std::uintptr_t>(storageB.data()) + 0xffffu) & ~std::uintptr_t{0xffffu});
    const auto makeDescriptor = [&](void* base, std::uint32_t mipCount) {
        AgcDriver::Graphics::GuestTextureResource resource{};
        resource.baseAddress = reinterpret_cast<std::uintptr_t>(base);
        resource.width = texWidth;
        resource.height = texHeight;
        resource.mipCount = mipCount;
        resource.lastLevel = mipCount - 1u;
        resource.tileMode = AgcDriver::Graphics::TextureTileMode::kZ64KBX;
        resource.dimension = AgcDriver::Graphics::TextureDimension::k2D;
        resource.format = Format32UInt;
        resource.dstSelX = 4;
        resource.dstSelY = 5;
        resource.dstSelZ = 6;
        resource.dstSelW = 7;
        return AgcDriver::Graphics::EncodeTextureResource(resource);
    };
    const auto wordsA = makeDescriptor(bytesA, 3u);
    const auto wordsB = makeDescriptor(bytesB, 1u);
    const auto geomA = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(wordsA));
    const auto geomB = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(wordsB));
    Require(geomA.guestBytes <= backingBytes && geomB.guestBytes <= backingBytes, "dynamic storage mip table: test surface exceeds backing storage");
    struct Registration {
        void* data;
        Registration(void* data, std::size_t bytes) : data(data) { GuestAllocations::Mutation().Add(data, bytes, true, true, true); }
        ~Registration() { GuestAllocations::Mutation().Remove(data); }
    } regA(bytesA, static_cast<std::size_t>(geomA.guestBytes)), regB(bytesB, static_cast<std::size_t>(geomB.guestBytes));
    const auto fillSentinel = [&](std::uint8_t* ptr, std::uint64_t bytes) {
        std::memset(ptr, 0xaa, static_cast<std::size_t>(bytes));
        AgcDriver::GuestMemory::CollectWrites(reinterpret_cast<std::uintptr_t>(ptr), static_cast<std::size_t>(bytes));
    };
    fillSentinel(bytesA, geomA.guestBytes);
    fillSentinel(bytesB, geomB.guestBytes);
    Table = {};
    const auto recordWords = Stride / 4u;
    std::copy_n(wordsA.begin(), 4u, Table.begin() + 4u);
    std::copy_n(wordsA.begin() + 4u, 4u, Table.begin() + 8u);
    std::copy_n(wordsB.begin(), 4u, Table.begin() + recordWords + 4u);
    std::copy_n(wordsB.begin() + 4u, 4u, Table.begin() + recordWords + 8u);
    Keys = {};
    Keys[0] = 0u;
    Keys[1] = 1u;
    const auto outcome = Run(device, code, 2, Lanes, 64);
    AgcDriver::Graphics::StorageTexture::FlushAllPending("dynamic storage mip table test");
    device.WaitIdle();
    Require(!Faulted(outcome), "dynamic storage mip table: image_store_mip through an image table faulted:\n" + outcome.log);
    Require(outcome.imageTableCount == 4u, "dynamic storage mip table: expected 4 consecutive storage slots (3 + 1), got " + std::to_string(outcome.imageTableCount));
    const auto read = Run(device, readCode, 2, Lanes, 64);
    Require(!Faulted(read), "dynamic storage mip table: image_load_mip readback faulted:\n" + read.log);
    for (std::uint32_t mip = 0u; mip < 3u; ++mip) {
        for (std::uint32_t x = 0u; x < 4u; ++x) {
            const auto expected = mip * 4u + x;
            const auto actual = read.words[(mip * 4u + x) * 4u];
            Require(actual == expected, "dynamic storage mip table: A mip " + std::to_string(mip) + " x " + std::to_string(x) + " got " + Hex(actual) + ", expected " + Hex(expected));
            const auto row1Expected = 16u + mip * 4u + x;
            const auto row1 = read.words[(16u + mip * 4u + x) * 4u];
            Require(row1 == row1Expected, "dynamic storage mip table: A mip " + std::to_string(mip) + " row 1 x " + std::to_string(x) + " got " + Hex(row1) + ", expected " + Hex(row1Expected));
        }
    }
    for (std::uint32_t mip = 0u; mip < 1u; ++mip) {
        for (std::uint32_t x = 0u; x < 4u; ++x) {
            const auto expected = mip * 4u + x;
            const auto actual = read.words[(Lanes + mip * 4u + x) * 4u];
            Require(actual == expected, "dynamic storage mip table: B mip " + std::to_string(mip) + " x " + std::to_string(x) + " got " + Hex(actual) + ", expected " + Hex(expected));
            const auto row1Expected = 16u + mip * 4u + x;
            const auto row1 = read.words[(Lanes + 16u + mip * 4u + x) * 4u];
            Require(row1 == row1Expected, "dynamic storage mip table: B mip " + std::to_string(mip) + " row 1 x " + std::to_string(x) + " got " + Hex(row1) + ", expected " + Hex(row1Expected));
        }
    }
    fillSentinel(bytesA, geomA.guestBytes);
    Keys[0] = 6u;
    const auto nullOutcome = Run(device, code, 1, Lanes, 64);
    AgcDriver::Graphics::StorageTexture::FlushAllPending("dynamic storage mip table null test");
    device.WaitIdle();
    Require(!Faulted(nullOutcome), "dynamic storage mip table: null entry faulted:\n" + nullOutcome.log);
    Keys[0] = 0u;
    const auto nullRead = Run(device, readCode, 1, Lanes, 64);
    Require(!Faulted(nullRead) && nullRead.words[0] == 0xaaaaaaaau, "dynamic storage mip table: null entry modified surface A");
    SetClassRecords();
    std::puts("image table: dynamic storage mip stores write each entry's own mip range");
}

void RunPackedGatherImageTableTests(AgcDriver::VulkanDevice& device) {
    constexpr std::uint32_t Format8UNorm = 1;
    constexpr std::uint32_t Format8888UNorm = 56;
    constexpr std::uint32_t TypeCube = 12;
    alignas(256) static std::array<std::uint32_t, Width * Height> texelsA{};
    alignas(256) static std::array<std::uint32_t, Width * Height> texelsB{};
    alignas(256) static std::array<std::uint8_t, Width * Height> bytesA{};
    alignas(256) static std::array<std::uint8_t, Width * Height> bytesB{};
    for (std::uint32_t index = 0; index < texelsA.size(); ++index) {
        texelsA[index] = 0x80402001u + index;
        texelsB[index] = 0x10203041u + index;
    }
    for (std::uint32_t index = 0; index < bytesA.size(); ++index) {
        bytesA[index] = static_cast<std::uint8_t>(0x11u + index);
        bytesB[index] = static_cast<std::uint8_t>(0x91u + index);
    }
    const auto imageA = Image(texelsA.data(), Format8888UNorm);
    const auto imageB = Image(texelsB.data(), Format8888UNorm);
    const std::array<std::uint32_t, 4> borderSampler{6u, (2u * 256u) << 12u, 0u, 0u};

    auto directCode = TableDirectSamplerCode;
    directCode[21] = 0xf1888f08u;
    Table = {};
    SetRecord(0, PointClamp, imageA);
    SetRecord(1, PointClamp, imageB);
    Keys = {};
    Keys[1] = 1u;
    std::copy_n(PointClamp.begin(), 4u, Srt.begin() + 12);
    const auto edge = Run(device, directCode, 2, Lanes, 64);
    Require(!Faulted(edge), "image table: image_gather4h_pck through an image table faulted:\n" + edge.log);
    for (std::uint32_t group = 0; group < 2u; ++group) {
        const auto& src = group == 0u ? texelsA : texelsB;
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            for (std::uint32_t word = 0; word < 4u; ++word) {
                const auto column = std::clamp(static_cast<std::int32_t>(lane) + static_cast<std::int32_t>(word) - 1, 0, static_cast<std::int32_t>(Width) - 1);
                const auto got = edge.words[(group * Lanes + lane) * 4u + word];
                Require(got == src[column], "image table: image_gather4h_pck edge clamp group " + std::to_string(group) + " lane " + std::to_string(lane) + " word " + std::to_string(word) + " got " + Hex(got) + ", expected " + Hex(src[column]));
            }
        }
    }

    std::copy_n(borderSampler.begin(), 4u, Srt.begin() + 12);
    const auto border = Run(device, directCode, 2, Lanes, 64);
    Require(!Faulted(border), "image table: image_gather4h_pck with a direct border sampler faulted:\n" + border.log);
    for (std::uint32_t group = 0; group < 2u; ++group) {
        const auto& src = group == 0u ? texelsA : texelsB;
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            for (std::uint32_t word = 0; word < 4u; ++word) {
                const auto raw = static_cast<std::int32_t>(lane) + static_cast<std::int32_t>(word) - 1;
                const auto expected = raw < 0 || raw >= static_cast<std::int32_t>(Width) ? 0u : src[raw];
                const auto got = border.words[(group * Lanes + lane) * 4u + word];
                Require(got == expected, "image table: image_gather4h_pck border clamp group " + std::to_string(group) + " lane " + std::to_string(lane) + " word " + std::to_string(word) + " got " + Hex(got) + ", expected " + Hex(expected));
            }
        }
    }

    auto bothCode = TableCode;
    bothCode[19] = 0xf1888f08u;
    SetRecord(0, borderSampler, imageA);
    SetRecord(1, PointClamp, imageB);
    const auto both = Run(device, bothCode, 2, Lanes, 64);
    Require(!Faulted(both), "image table: image_gather4h_pck through image and sampler tables faulted:\n" + both.log);
    for (std::uint32_t group = 0; group < 2u; ++group) {
        const auto& src = group == 0u ? texelsA : texelsB;
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            for (std::uint32_t word = 0; word < 4u; ++word) {
                const auto column = std::clamp(static_cast<std::int32_t>(lane) + static_cast<std::int32_t>(word) - 1, 0, static_cast<std::int32_t>(Width) - 1);
                const auto got = both.words[(group * Lanes + lane) * 4u + word];
                Require(got == src[column], "image table: image_gather4h_pck both tables group " + std::to_string(group) + " lane " + std::to_string(lane) + " word " + std::to_string(word) + " got " + Hex(got) + ", expected " + Hex(src[column]));
            }
        }
    }

    auto gather8Code = TableDirectSamplerCode;
    gather8Code[21] = 0xf18c8f08u;
    Table = {};
    SetRecord(0, PointClamp, Image(bytesA.data(), Format8UNorm));
    SetRecord(1, PointClamp, Image(bytesB.data(), Format8UNorm));
    Keys = {};
    Keys[1] = 1u;
    std::copy_n(PointClamp.begin(), 4u, Srt.begin() + 12);
    const auto gather8 = Run(device, gather8Code, 2, Lanes, 64);
    Require(!Faulted(gather8), "image table: image_gather8h_pck through an image table faulted:\n" + gather8.log);
    for (std::uint32_t group = 0; group < 2u; ++group) {
        const auto& src = group == 0u ? bytesA : bytesB;
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            std::uint64_t expected = 0u;
            for (std::uint32_t element = 0u; element < 8u; ++element) {
                const auto column = std::clamp(static_cast<std::int32_t>(lane) + static_cast<std::int32_t>(element) - 3, 0, static_cast<std::int32_t>(Width) - 1);
                expected |= static_cast<std::uint64_t>(src[column]) << (element * 8u);
            }
            const auto base = (group * Lanes + lane) * 4u;
            Require(gather8.words[base] == static_cast<std::uint32_t>(expected) && gather8.words[base + 1u] == static_cast<std::uint32_t>(expected >> 32u) && gather8.words[base + 2u] == 0u && gather8.words[base + 3u] == 0u,
                "image table: image_gather8h_pck group " + std::to_string(group) + " lane " + std::to_string(lane) + " returned wrong packed words");
        }
    }

    auto swizzled = imageB;
    swizzled[3] = (swizzled[3] & ~0xfffu) | 0xfa5u;
    Table = {};
    SetRecord(0, PointClamp, imageA);
    SetRecord(1, PointClamp, swizzled);
    Keys = {};
    Keys[1] = 1u;
    const auto badSwizzle = Run(device, directCode, 2, Lanes, 64);
    Require(Faulted(badSwizzle), "image table: image_gather4h_pck accepted a non-identity swizzled table entry");

    auto cube = Image(texelsB.data(), Format8888UNorm, TypeCube);
    Table = {};
    SetRecord(0, PointClamp, imageA);
    SetRecord(1, PointClamp, cube);
    const auto badCube = Run(device, directCode, 2, Lanes, 64);
    Require(Faulted(badCube), "image table: image_gather4h_pck accepted a cube table entry");

    SetClassRecords();
    std::puts("image table: image_gather4h_pck and image_gather8h_pck read image tables and reject invalid entries");
}

void RunPackedGatherTableSamplerTests(AgcDriver::VulkanDevice& device) {
    constexpr std::uint32_t Format8888UNorm = 56;
    alignas(256) static std::array<std::uint32_t, Width * Height> texels{};
    for (std::uint32_t index = 0; index < texels.size(); ++index) texels[index] = 0x80402001u + index;
    auto code = TableSamplerCode;
    code[21] = 0xf1888f08u;
    Table = {};
    SetRecord(0, PointClamp, {});
    SetRecord(1, LinearWrap, {});
    Keys = {};
    Keys[1] = 1u;
    std::copy_n(Image(texels.data(), Format8888UNorm).begin(), 4u, Srt.begin() + 16);
    const auto outcome = Run(device, code, 2, Lanes, 64);
    Require(!Faulted(outcome), "image table: a packed gather through a table sampler faulted:\n" + outcome.log);
    for (std::uint32_t word = 0; word < outcome.words.size(); ++word) {
        const auto column = std::clamp(static_cast<std::int32_t>(word / 4u % Lanes) + static_cast<std::int32_t>(word % 4u) - 1, 0, static_cast<std::int32_t>(Width) - 1);
        Require(outcome.words[word] == texels[column], "image table: a packed gather through a table sampler read " + Hex(outcome.words[word]) + " in word " + std::to_string(word) + ", expected " + Hex(texels[column]));
    }
    SetClassRecords();
    std::puts("image table: a packed gather through a table sampler reads its four texels");
}

void RunBindlessTableSamplerTests(AgcDriver::VulkanDevice& device) {
    alignas(256) static std::array<float, Width * Height> samplerTexels{};
    alignas(256) static std::array<float, Width * Height> secondSamplerTexels{};
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            samplerTexels[y * Width + x] = static_cast<float>(x);
            secondSamplerTexels[y * Width + x] = static_cast<float>(x) + 100.0f;
        }
    }
    const auto floatImage = Image(samplerTexels.data(), Format32Float);
    const auto secondImage = Image(secondSamplerTexels.data(), Format32Float);
    const std::array<std::uint32_t, 4> pointSampler{0u, (2u * 256u) << 12u, 0u, 0u};
    const std::array<std::uint32_t, 4> linearSampler{0u, (2u * 256u) << 12u, (1u << 20u) | (1u << 22u), 0u};
    auto boundaryCode = TableCode;
    boundaryCode[14] = 0x060202f2u;
    const auto close = [](float value, float expected) {
        return (value > expected ? value - expected : expected - value) < 0.02f;
    };

    const auto* service = BindlessHeap() ? device.BindlessService() : nullptr;
    Require(!BindlessHeap() || service != nullptr, "bindless table sampler: the device has no texture service");
    Keys = {};
    Keys[0] = 0u;
    Keys[1] = 1u;
    if (service != nullptr) {
        const std::array<std::uint32_t, 4> zeroSampler{};
        Table = {};
        SetRecord(0, zeroSampler, secondImage);
        SetRecord(1, zeroSampler, secondImage);
        const auto zeroWords = Run(device, boundaryCode, 2, Lanes, 64);
        Require(!Faulted(zeroWords), "bindless table sampler: the zero S# table faulted:\n" + zeroWords.log);
    }
    Table = {};
    SetRecord(0, pointSampler, floatImage);
    SetRecord(1, linearSampler, floatImage);
    const auto beforeFilter = service != nullptr ? service->Totals() : decltype(service->Totals()){};
    const auto filtered = Run(device, boundaryCode, 2, Lanes, 64);
    Require(!Faulted(filtered), "bindless table sampler: filter-only distinction faulted:\n" + filtered.log);
    for (std::uint32_t x = 0; x + 1u < Width; ++x) {
        const auto pointSample = std::bit_cast<float>(filtered.words[x * 4u]);
        const auto linearSample = std::bit_cast<float>(filtered.words[(Lanes + x) * 4u]);
        Require(close(pointSample, static_cast<float>(x + 1u)), "bindless table sampler: point record sampled " + std::to_string(pointSample) + " at x=" + std::to_string(x));
        Require(close(linearSample, static_cast<float>(x) + 0.5f), "bindless table sampler: linear record sampled " + std::to_string(linearSample) + " at x=" + std::to_string(x));
    }
    if (service != nullptr) {
        const auto afterFilter = service->Totals();
        Require(afterFilter.imageSlots - beforeFilter.imageSlots == 1u && afterFilter.samplerSlots - beforeFilter.samplerSlots == 2u,
            "bindless table sampler: filter-only S# difference expected 1 image slot and 2 sampler slots, got " +
                std::to_string(afterFilter.imageSlots - beforeFilter.imageSlots) + " and " +
                std::to_string(afterFilter.samplerSlots - beforeFilter.samplerSlots));
    }
    SetRecord(0, linearSampler, floatImage);
    SetRecord(1, pointSampler, floatImage);
    const auto beforeSwap = service != nullptr ? service->Totals() : decltype(service->Totals()){};
    const auto swapped = Run(device, boundaryCode, 2, Lanes, 64);
    Require(!Faulted(swapped), "bindless table sampler: swapped S# words faulted:\n" + swapped.log);
    Require(swapped.variantId == filtered.variantId && swapped.artifactId == filtered.artifactId, "bindless table sampler: changing only the S# words specialized another module");
    for (std::uint32_t x = 0; x + 1u < Width; ++x) {
        const auto linearSample = std::bit_cast<float>(swapped.words[x * 4u]);
        const auto pointSample = std::bit_cast<float>(swapped.words[(Lanes + x) * 4u]);
        Require(close(linearSample, static_cast<float>(x) + 0.5f), "bindless table sampler: swapped linear record sampled " + std::to_string(linearSample) + " at x=" + std::to_string(x));
        Require(close(pointSample, static_cast<float>(x + 1u)), "bindless table sampler: swapped point record sampled " + std::to_string(pointSample) + " at x=" + std::to_string(x));
    }
    if (service != nullptr) {
        const auto afterSwap = service->Totals();
        Require(afterSwap.imageSlots == beforeSwap.imageSlots && afterSwap.samplerSlots == beforeSwap.samplerSlots, "bindless table sampler: swapping the S# words of two records allocated new heap slots");
    }

    alignas(256) constexpr std::array<std::uint32_t, 13> pixelRecordCode{
        0xbefe0a7eu, 0x9305b004u, 0xf4300800u, 0x0a000000u, 0x10040010u, 0x10060211u, 0xbf8cc07fu,
        0xf0800f08u, 0x01090402u, 0xbf8c3f70u, 0xf800180fu, 0x07060504u, 0xbf810000u,
    };
    alignas(4096) static std::array<std::uint8_t, 65536> lodTexels{};
    const auto lodDescriptor = FillMipMarks(lodTexels, 0u, "bindless table sampler");
    alignas(256) static std::array<std::uint32_t, 4 * 12> lodRecords{};
    lodRecords.fill(0u);
    const std::array<std::uint32_t, 4> zeroBiasSampler{0u, (3u * 256u) << 12u, 1u << 26u, 0u};
    const std::array<std::uint32_t, 4> plusOneBiasSampler{0u, (3u * 256u) << 12u, (1u << 26u) | 256u, 0u};
    std::copy(zeroBiasSampler.begin(), zeroBiasSampler.end(), lodRecords.begin());
    std::copy(lodDescriptor.begin(), lodDescriptor.end(), lodRecords.begin() + 4);
    std::copy(plusOneBiasSampler.begin(), plusOneBiasSampler.end(), lodRecords.begin() + 12);
    std::copy(lodDescriptor.begin(), lodDescriptor.end(), lodRecords.begin() + 16);
    const auto lodScale = 1.0f / static_cast<float>(SampleSize);
    const auto checkLodBias = [&](bool noFragmentQuad) {
        const auto beforeLod = service != nullptr ? service->Totals() : decltype(service->Totals()){};
        const auto baseLod = DrawPixelTable(device, pixelRecordCode, lodRecords, 0u, SamplePointSampler, lodScale, lodScale, noFragmentQuad);
        RequirePixelHeap(baseLod, "bindless table sampler: LOD bias 0", device, noFragmentQuad);
        RequirePixels([](std::uint32_t, std::uint32_t) { return std::array<std::uint32_t, 4>{SampleLevelMark(0u), SampleTextureMark(0u), 7u, 255u}; }, "bindless table sampler: LOD bias 0 did not sample level 0");
        const auto biasedLod = DrawPixelTable(device, pixelRecordCode, lodRecords, 1u, SamplePointSampler, lodScale, lodScale, noFragmentQuad);
        RequirePixelHeap(biasedLod, "bindless table sampler: LOD bias +1", device, noFragmentQuad);
        RequirePixels([](std::uint32_t, std::uint32_t) { return std::array<std::uint32_t, 4>{SampleLevelMark(1u), SampleTextureMark(0u), 7u, 255u}; }, "bindless table sampler: LOD bias +1 did not sample level 1");
        if (baseLod.pixelHeap && biasedLod.pixelHeap) {
            const auto afterLod = service->Totals();
            Require(afterLod.imageSlots - beforeLod.imageSlots == 1u && afterLod.samplerSlots - beforeLod.samplerSlots == 2u,
                "bindless table sampler: LOD-bias-only S# difference expected 1 image slot and 2 sampler slots, got " +
                    std::to_string(afterLod.imageSlots - beforeLod.imageSlots) + " and " +
                    std::to_string(afterLod.samplerSlots - beforeLod.samplerSlots));
        }
    };
    checkLodBias(false);
    if (FragmentHeap(device.Target())) checkLodBias(true);

    alignas(256) constexpr std::array<std::uint32_t, 33> pairCode{
        0xf4080100u, 0xfa000000u, 0xf4080200u, 0xfa000010u, 0xf4080700u, 0xfa000020u,
        0x8f108302u, 0xf4240484u, 0x20000000u, 0xbf8cc07fu,
        0x9314b012u, 0x9315b013u,
        0xf4280902u, 0x28000010u, 0xf4280802u, 0x2a000000u, 0xbf8cc07fu,
        0x360200bfu, 0x7e020d01u, 0x060202f2u, 0x100202ffu, 0x3c800000u, 0x7e0402ffu, 0x3e000000u,
        0xf09c8f08u, 0x01090401u, 0x7e120202u, 0x34101286u, 0x4a101100u, 0x34101084u, 0xe0781000u,
        0x80070408u, 0xbf810000u,
    };
    Table = {};
    SetRecord(0, pointSampler, floatImage);
    SetRecord(1, linearSampler, secondImage);
    Keys = {};
    Keys[0] = 0u;
    Keys[1] = 0u;
    Keys[2] = 1u;
    Keys[3] = 1u;
    Keys[4] = 0u;
    Keys[5] = 1u;
    Keys[6] = 1u;
    Keys[7] = 0u;
    const auto paired = Run(device, pairCode, 4, Lanes, 64);
    Require(paired.bindlessHeap == BindlessHeap(), "independent sampler pairs used the wrong image lowering");
    Require(!Faulted(paired), "bindless table sampler: correlated and independent pairs faulted:\n" + paired.log);
    for (std::uint32_t x = 0; x + 1u < Width; ++x) {
        const auto p00 = std::bit_cast<float>(paired.words[x * 4u]);
        const auto p11 = std::bit_cast<float>(paired.words[(Lanes + x) * 4u]);
        const auto p01 = std::bit_cast<float>(paired.words[(2u * Lanes + x) * 4u]);
        const auto p10 = std::bit_cast<float>(paired.words[(3u * Lanes + x) * 4u]);
        Require(close(p00, static_cast<float>(x + 1u)), "bindless table sampler: pair (0,0) sampled " + std::to_string(p00));
        Require(close(p11, static_cast<float>(x) + 100.5f), "bindless table sampler: pair (1,1) sampled " + std::to_string(p11));
        Require(close(p01, static_cast<float>(x) + 0.5f), "bindless table sampler: pair (0,1) sampled " + std::to_string(p01));
        Require(close(p10, static_cast<float>(x) + 101.0f), "bindless table sampler: pair (1,0) sampled " + std::to_string(p10));
    }

    if (service != nullptr) {
        const std::array<std::uint32_t, 4> unnormSampler{PointClamp[0] | (1u << 15u), PointClamp[1], PointClamp[2], PointClamp[3]};
        const std::array<std::uint32_t, 4> reductionSampler{PointClamp[0] | (1u << 29u), PointClamp[1], PointClamp[2], PointClamp[3]};
        Table = {};
        SetRecord(0, unnormSampler, floatImage);
        SetRecord(1, reductionSampler, floatImage);
        const auto beforeRefusal = service->Totals();
        Keys = {};
        Keys[0] = 0u;
        const auto unnorm = Run(device, TableCode, 1, Lanes, 64);
        Require(Faulted(unnorm) && unnorm.log.find("unnormalized coordinates") != std::string::npos, "bindless table sampler: unnormalized table S# did not fault with its reason:\n" + unnorm.log);
        Require(Zeros(unnorm), "bindless table sampler: unnormalized table S# did not sample zeros");
        Keys[0] = 1u;
        const auto reduction = Run(device, TableCode, 1, Lanes, 64);
        Require(Faulted(reduction) && reduction.log.find("min or max reduction") != std::string::npos, "bindless table sampler: reduction table S# did not fault with its reason:\n" + reduction.log);
        Require(Zeros(reduction), "bindless table sampler: reduction table S# did not sample zeros");
        Require(service->Totals().refused - beforeRefusal.refused >= 2u, "bindless table sampler: refused table S# entries were not counted");
    }
    std::puts("bindless table sampler: filter, LOD bias, paired keys and refusals passed");
}

constexpr ShaderRecompiler::MeshConfiguration MeshTableSubgroup{4u, 4u, 12u, 12u, 4u, 64u, 1024u, 0u, 4u};
alignas(256) constexpr std::array<std::array<float, 8>, 3> MeshTriangle{{{-1.0f, -1.0f, 0.5f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f}}};

bool LazyHeap() {
    const char* value = std::getenv("APS5_BINDLESS_LAZY");
    return BindlessHeap() && value != nullptr && std::string_view(value) == "1";
}

bool NullRead() {
    return std::all_of(Pixels.begin(), Pixels.end(), [](std::byte value) { return value == std::byte{0}; });
}

alignas(256) constexpr std::array<std::uint32_t, 27> PixelLinearTablesCode{
    0xbefe0a7eu, 0x7e100f00u, 0x2c101087u, 0x36101081u, 0x4a101004u, 0x10040010u, 0x10060211u, 0xbea8047eu,
    0x7e280508u, 0x7d841014u, 0xbeaa246au, 0x8f158514u, 0xf42c0600u, 0x2a000000u, 0x8f168414u, 0xf4280206u,
    0x2c000000u, 0xbf8cc07fu, 0xf0800f08u, 0x00460402u, 0x8afe6a2au, 0xbf89fff2u, 0xbefe0428u, 0xbf8c3f70u,
    0xf800180fu, 0x07060504u, 0xbf810000u,
};
static_assert(TargetWidth <= 128u);

alignas(256) constexpr std::array<std::uint32_t, 7> StoreFourWordsCode{
    0x7e000204u, 0x7e020205u, 0x7e040206u, 0x7e060207u, 0xe0780000u, 0x80000000u, 0xbf810000u,
};

void RunLazySamplerTable(AgcDriver::VulkanDevice& device) {
    using SamplerDescriptor = std::array<std::uint32_t, 4>;
    constexpr std::uint32_t Key = 1u;
    constexpr std::uint8_t EvenColumn = 40u;
    constexpr std::uint8_t OddColumn = 200u;
    constexpr std::uint8_t BetweenColumns = (EvenColumn + OddColumn) / 2u;
    constexpr SamplerDescriptor PointSampler{0u, 0u, 1u << 26u, 0u};
    constexpr SamplerDescriptor LinearSampler{0u, 0u, (1u << 20u) | (1u << 22u) | (1u << 26u), 0u};
    constexpr SamplerDescriptor SecondLevelSampler{0u, 256u | (256u << 12u), 1u << 26u, 0u};
    FillSampleTextures();
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(SampleDescriptor(SampleTexels[Key].data())));
    auto* level = SampleTexels[Key].data() + geometry.GuestLayerOffset(0) + geometry.mips[0].tiledOffset;
    for (std::uint32_t texel = 0; texel < SampleSize * SampleSize; ++texel) level[texel * 4u] = (texel & 1u) != 0u ? OddColumn : EvenColumn;
    alignas(256) static std::array<std::uint32_t, 8> samplers{};
    const auto setSampler = [&](std::uint32_t record, const SamplerDescriptor& words) { std::copy(words.begin(), words.end(), samplers.begin() + record * words.size()); };
    setSampler(0u, LinearSampler);
    setSampler(Key, PointSampler);
    PixelRegistration registeredImages(SampleTable.data(), sizeof(SampleTable)), registeredSamplers(samplers.data(), sizeof(samplers));

    const auto* service = device.BindlessService();
    Require(service != nullptr, "lazy sampler table: the device has no texture service");
    const auto draw = [&](const std::string& what) {
        constexpr auto Scale = 2.0f / static_cast<float>(SampleSize);
        const auto drawn = DrawPixelTable(device, PixelLinearTablesCode, SampleTable, Key, Buffer(samplers.data(), static_cast<std::uint32_t>(sizeof(samplers))), Scale, Scale, false, std::nullopt, false, samplers);
        RequirePixelHeap(drawn, what, device);
        Require(drawn.pixelTables.size() == 1u, what + ": the pixel shader registered " + std::to_string(drawn.pixelTables.size()) + " tables, expected 1");
        const auto& uses = drawn.pixelTables[0].uses;
        Require(uses.size() == 1u && uses.data()->samplerClass == ShaderRecompiler::BindlessImageAbi::TableSamplerClass && uses.data()->sampler == SamplerDescriptor{}, what + ": the registration does not hold the zero S# as its only table sampler use (" + std::to_string(uses.size()) + " uses, first of sampler class " + (uses.empty() ? std::string("none") : Hex(uses.data()->samplerClass) + " with S# word 2 " + Hex(uses.data()->sampler[2])) + ")");
    };
    const auto check = [&](std::uint8_t red, const std::string& what) {
        RequirePixels([&](std::uint32_t, std::uint32_t) { return std::array<std::uint32_t, 4>{red, SampleTextureMark(Key), 7u, 255u}; }, what);
    };
    const auto checkCreated = [&](const auto& before, std::uint64_t images, const std::string& what) {
        const auto after = service->Totals();
        const auto created = after.created - before.created;
        const auto imageSlots = after.imageSlots - before.imageSlots;
        const auto samplerSlots = after.samplerSlots - before.samplerSlots;
        Require(created == images + 1u && imageSlots == images && samplerSlots == 1u, what + ": created " + std::to_string(created) + " entries, " + std::to_string(imageSlots) + " image slots and " + std::to_string(samplerSlots) + " sampler slots, expected " + std::to_string(images) + " new image and 1 new sampler entries");
    };

    auto before = service->Totals();
    draw("lazy sampler table: first draw");
    Require(NullRead(), "lazy sampler table: the first draw did not read null");
    Require(service->Totals().primedRecords == before.primedRecords, "lazy sampler table: the first draw decoded table records");
    draw("lazy sampler table: second draw");
    check(OddColumn, "lazy sampler table: second draw");
    checkCreated(before, 1u, "lazy sampler table: second draw");

    before = service->Totals();
    setSampler(Key, LinearSampler);
    draw("lazy sampler table: first draw after the CPU write");
    const bool nullCpu = NullRead();
    if (!nullCpu) check(BetweenColumns, "lazy sampler table: first draw after the CPU write");
    draw("lazy sampler table: second draw after the CPU write");
    check(BetweenColumns, "lazy sampler table: second draw after the CPU write");
    checkCreated(before, 0u, "lazy sampler table: second draw after the CPU write");

    before = service->Totals();
    auto* target = samplers.data() + Key * std::tuple_size_v<SamplerDescriptor>;
    std::array<std::uint32_t, 8> userData{};
    std::ranges::copy(Buffer(target, sizeof(SamplerDescriptor)), userData.begin());
    std::ranges::copy(SecondLevelSampler, userData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(StoreFourWordsCode.data()), std::as_bytes(std::span(StoreFourWordsCode))}}};
    ShaderRecompiler::RecompileRequest store{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(StoreFourWordsCode.data()), StoreFourWordsCode, 0, {}},
        {64, 0, userData, ShaderRecompiler::ShaderComputeStageInfo{{1, 1, 1}, 0u, {false, false, false}, false, 1}, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    device.Dispatch(ShaderRecompiler::Recompile(store), 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(StoreFourWordsCode.data()));
    Require(device.OpenWriteOverlaps(reinterpret_cast<std::uintptr_t>(target), sizeof(SamplerDescriptor)), "lazy sampler table: the S# write is not pending in the open batch");
    draw("lazy sampler table: first draw after the GPU write");
    const bool nullGpu = NullRead();
    if (!nullGpu) check(SampleLevelMark(1u), "lazy sampler table: first draw after the GPU write");
    draw("lazy sampler table: second draw after the GPU write");
    check(SampleLevelMark(1u), "lazy sampler table: second draw after the GPU write");
    checkCreated(before, 0u, "lazy sampler table: second draw after the GPU write");
    std::printf("lazy sampler table: an S# read through a zero S# registration samples exactly after its miss; the first draw read %s after the CPU write and %s after the pending dispatch's write\n", nullCpu ? "null" : "the new S#", nullGpu ? "null" : "the new S#");
}

constexpr std::array<std::uint32_t, 9> MeshStageTableSample{0x8f158514u, 0xf42c0708u, 0x2a000000u, 0xbf8cc07fu, 0x7e7802f0u, 0x7e7a02f0u, 0xf09c0f08u, 0x00c7303cu, 0xbf8c3f70u};
constexpr std::size_t MeshExportWord = 99;
constexpr std::size_t MeshExportBranchWord = 92;
static_assert(AgcDriver::Test::MeshGeometryCode[MeshExportWord] == 0xf80008cfu && AgcDriver::Test::MeshGeometryCode[MeshExportBranchWord] == 0xbf88000au);
alignas(256) constexpr auto MeshStageTableCode = [] {
    const auto& geometry = AgcDriver::Test::MeshGeometryCode;
    std::array<std::uint32_t, AgcDriver::Test::MeshGeometryCode.size() + MeshStageTableSample.size()> code{};
    std::copy(geometry.begin(), geometry.begin() + MeshExportWord, code.begin());
    std::copy(MeshStageTableSample.begin(), MeshStageTableSample.end(), code.begin() + MeshExportWord);
    std::copy(geometry.begin() + MeshExportWord, geometry.end(), code.begin() + MeshExportWord + MeshStageTableSample.size());
    code[MeshExportBranchWord] += static_cast<std::uint32_t>(MeshStageTableSample.size());
    return code;
}();
alignas(256) constexpr std::array<std::uint32_t, 7> MeshFlatPixelCode{0xc8120002u, 0xc8160102u, 0xc81a0202u, 0xc81e0302u, 0xf800180fu, 0x07060504u, 0xbf810000u};
constexpr std::uint32_t MeshStageTableWord = 16;
constexpr std::uint32_t MeshStageKeyWord = 20;
constexpr std::uint32_t MeshStageSamplerWord = 24;

struct MeshPixelDraw {
    PixelDraw pixel;
    bool meshWindow = false;
    bool meshTableBinding = false;
};

MeshPixelDraw DrawMeshTable(AgcDriver::VulkanDevice& device, bool heap, bool meshStage, std::span<const std::uint32_t> pixelCode, std::span<const std::uint32_t> table, std::uint32_t key, const std::array<std::uint32_t, 4>& sampler, float scaleU, float scaleV) {
    auto target = device.Target();
    target.bindlessImages = heap;
    std::fill(Pixels.begin(), Pixels.end(), std::byte{0xa5});
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(MeshTriangle.size()), 0, 1, 0, false};
    const ShaderRecompiler::GraphicsCompileContext graphics{0, {}, MeshTableSubgroup, std::nullopt, {draw.indexAddress, draw.indexCount, draw.indexSize, draw.instanceCount}};
    std::vector<std::uint32_t> meshUserData(meshStage ? 28u : 12u, 0u);
    const auto index = AgcDriver::Graphics::MeshIndexBufferDescriptor(draw);
    std::copy(index.begin(), index.end(), meshUserData.begin() + ShaderRecompiler::MeshIndexBufferUserWord);
    const auto vertices = VertexBuffer(MeshTriangle.data(), 32u, static_cast<std::uint32_t>(MeshTriangle.size()));
    std::copy(vertices.begin(), vertices.end(), meshUserData.begin() + 8);
    const auto tableBuffer = Buffer(table.data(), static_cast<std::uint32_t>(table.size_bytes()));
    const std::span<const std::uint32_t> meshCode = meshStage ? std::span<const std::uint32_t>(MeshStageTableCode) : std::span<const std::uint32_t>(AgcDriver::Test::MeshGeometryCode);
    std::vector<ShaderRecompiler::MemoryRegion> meshMemory{{reinterpret_cast<std::uintptr_t>(meshCode.data()), std::as_bytes(meshCode)}};
    if (meshStage) {
        std::copy(tableBuffer.begin(), tableBuffer.end(), meshUserData.begin() + MeshStageTableWord);
        meshUserData[MeshStageKeyWord] = key;
        std::copy(sampler.begin(), sampler.end(), meshUserData.begin() + MeshStageSamplerWord);
        meshMemory.push_back({reinterpret_cast<std::uintptr_t>(table.data()), std::as_bytes(table)});
        pixelCode = MeshFlatPixelCode;
    }
    ShaderRecompiler::RecompileRequest mesh{
        {ShaderStage::Mesh, reinterpret_cast<std::uintptr_t>(meshCode.data()), meshCode, 0, {}},
        {64, 0, meshUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, std::span<const ShaderRecompiler::MemoryRegion>(meshMemory)},
        target,
        {0, 0, 0, ShaderRecompiler::MeshDrawPushOffsetBytes},
        graphics
    };
    const auto meshResult = ShaderRecompiler::Recompile(mesh);
    const auto meshPush = static_cast<std::uint32_t>(meshResult.pushConstants.size());
    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.wave32 = false;
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    pixel.posX = true;
    pixel.posY = true;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    if (meshStage) {
        pixel.interpolatorCount = 1;
        pixel.interpolatorSettings[0] = 0x400u;
    }
    std::vector<std::uint32_t> pixelUserData(18, 0u);
    std::copy(tableBuffer.begin(), tableBuffer.end(), pixelUserData.begin());
    pixelUserData[4] = key;
    std::copy(sampler.begin(), sampler.end(), pixelUserData.begin() + 12);
    pixelUserData[16] = std::bit_cast<std::uint32_t>(scaleU);
    pixelUserData[17] = std::bit_cast<std::uint32_t>(scaleV);
    const std::array<ShaderRecompiler::MemoryRegion, 2> pixelMemory{{{reinterpret_cast<std::uintptr_t>(pixelCode.data()), std::as_bytes(pixelCode)}, {reinterpret_cast<std::uintptr_t>(table.data()), std::as_bytes(table)}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(pixelCode.data()), pixelCode, 0, {}},
        {64, 0, pixelUserData, std::nullopt, pixel, std::nullopt, pixelMemory},
        target,
        target.fixedPushSlots ? PixelPushLayout(meshPush, target) : ShaderRecompiler::BindingLayout{0, 0, meshPush, ShaderRecompiler::MeshDrawPushOffsetBytes - meshPush},
        graphics
    };
    const auto pixelResult = ShaderRecompiler::Recompile(fragment);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Mesh, &meshResult, 0},
        {ShaderStage::Fragment, &pixelResult, PixelPushOffset(meshPush, target)}
    }};
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Geometry, 0x20u, 64u, 64u, MeshTableSubgroup, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {TargetWidth, TargetHeight}, VK_FORMAT_R8G8B8A8_UNORM, Pixels.size(), 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {TargetWidth, TargetHeight};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(TargetHeight), static_cast<float>(TargetWidth), -static_cast<float>(TargetHeight), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {TargetWidth, TargetHeight}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    state.blendConstants = {};
    device.Draw(state, draw, shaders);
    device.WaitIdle();
    MeshPixelDraw result;
    result.pixel.vertexHeap = meshResult.bindlessHeap;
    result.pixel.pixelHeap = pixelResult.bindlessHeap;
    ForEachSpirvInstruction(pixelResult.spirv.Words(), [&](std::uint32_t opcode, std::span<const std::uint32_t>) {
        if (opcode == SpirvQuadBroadcast) ++result.pixel.quadBroadcasts;
    });
    result.pixel.pixelTableBinding = std::any_of(pixelResult.bindings.begin(), pixelResult.bindings.end(), [](const auto& binding) { return binding.role == ShaderRecompiler::DescriptorRole::ImageTable; });
    result.meshTableBinding = std::any_of(meshResult.bindings.begin(), meshResult.bindings.end(), [](const auto& binding) { return binding.role == ShaderRecompiler::DescriptorRole::ImageTable; });
    result.meshWindow = AgcDriver::Graphics::UsesMeshWindow(shaders);
    return result;
}

MeshPixelDraw DrawMeshPixelTable(AgcDriver::VulkanDevice& device, bool heap, std::span<const std::uint32_t> pixelCode, std::span<const std::uint32_t> table, std::uint32_t key, const std::array<std::uint32_t, 4>& sampler, float scaleU, float scaleV) {
    return DrawMeshTable(device, heap, false, pixelCode, table, key, sampler, scaleU, scaleV);
}

MeshPixelDraw DrawMeshStageTable(AgcDriver::VulkanDevice& device, bool heap, std::uint32_t key) {
    return DrawMeshTable(device, heap, true, {}, SampleTable, key, SamplePointSampler, 1.0f, 1.0f);
}

void RequireMeshPixelPath(const MeshPixelDraw& drawn, bool heap, const std::string& what) {
    Require(drawn.pixel.pixelHeap == heap, what + ": the mesh pipeline's pixel shader was " + (drawn.pixel.pixelHeap ? "" : "not ") + "lowered to the descriptor heap");
    Require(!drawn.pixel.vertexHeap, what + ": the table-free mesh program was lowered to the descriptor heap");
    Require(!heap || !drawn.pixel.pixelTableBinding, what + ": the heap-served pixel table of a mesh pipeline kept its image table binding");
    Require(heap || drawn.pixel.pixelTableBinding, what + ": the per-draw pixel table of a mesh pipeline has no image table binding");
}

std::vector<std::byte> DrawMeshBothWays(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> pixelCode, std::span<const std::uint32_t> table, std::uint32_t key, float scale, const std::string& what) {
    const auto old = DrawMeshPixelTable(device, false, pixelCode, table, key, SamplePointSampler, scale, scale);
    RequireMeshPixelPath(old, false, what + " (per-draw tables)");
    std::vector<std::byte> reference(Pixels.begin(), Pixels.end());
    if (!BindlessHeap()) return reference;
    auto heap = DrawMeshPixelTable(device, true, pixelCode, table, key, SamplePointSampler, scale, scale);
    if (LazyHeap() && !std::equal(reference.begin(), reference.end(), Pixels.begin())) {
        Require(NullRead(), what + ": the first lazy heap draw neither matched the per-draw draw nor read null");
        heap = DrawMeshPixelTable(device, true, pixelCode, table, key, SamplePointSampler, scale, scale);
    }
    RequireMeshPixelPath(heap, true, what + " (bindless heap)");
    Require(heap.meshWindow == old.meshWindow, what + ": the heap and per-draw pipelines disagree on the mesh window");
    for (std::size_t byte = 0; byte < reference.size(); ++byte) {
        if (reference[byte] == Pixels[byte]) continue;
        const auto pixelIndex = static_cast<std::uint32_t>(byte / 4u);
        Require(false, what + ": the heap draw differs from the per-draw table draw at pixel " + std::to_string(pixelIndex % TargetWidth) + "," + std::to_string(pixelIndex / TargetWidth) + " component " + std::to_string(byte % 4u) + " (" + std::to_string(std::to_integer<unsigned>(Pixels[byte])) + " against " + std::to_string(std::to_integer<unsigned>(reference[byte])) + ")");
    }
    return reference;
}

std::string MeshFault(AgcDriver::VulkanDevice& device, bool heap, std::uint32_t key, const std::function<bool(const std::string&)>& expected) {
    StderrCapture capture;
    std::string reason;
    try {
        static_cast<void>(DrawMeshPixelTable(device, heap, PixelSampleTableCode, SampleTable, key, SamplePointSampler, 1.0f / static_cast<float>(SampleSize), 1.0f / static_cast<float>(SampleSize)));
    } catch (const std::exception& error) {
        reason = error.what();
    }
    reason += capture.Finish();
    if (!heap || !LazyHeap() || expected(reason)) return reason;
    Require(NullRead(), "mesh image table: the first lazy heap draw neither faulted as expected nor read null: " + reason);
    return MeshFault(device, heap, key, [](const std::string&) { return true; });
}

MeshPixelDraw DrawMeshHeapSettled(AgcDriver::VulkanDevice& device, std::uint32_t key) {
    const auto scale = 1.0f / static_cast<float>(SampleSize);
    auto drawn = DrawMeshPixelTable(device, true, PixelSampleTableCode, SampleTable, key, SamplePointSampler, scale, scale);
    if (LazyHeap() && NullRead()) drawn = DrawMeshPixelTable(device, true, PixelSampleTableCode, SampleTable, key, SamplePointSampler, scale, scale);
    return drawn;
}

void RunMeshPixelTests(AgcDriver::VulkanDevice& device) {
    FillSampleTextures();
    for (std::uint32_t texture = 0; texture < SampleTextures; ++texture) {
        for (std::uint32_t level = 0; level < 3u; ++level) {
            const auto scale = static_cast<float>(1u << level) / static_cast<float>(SampleSize);
            const auto what = "mesh image table: texture " + std::to_string(texture) + " at implicit level " + std::to_string(level);
            static_cast<void>(DrawMeshBothWays(device, PixelSampleTableCode, SampleTable, texture, scale, what));
            RequirePixels([&](std::uint32_t, std::uint32_t) { return std::array<std::uint32_t, 4>{SampleLevelMark(level), SampleTextureMark(texture), 7u, 255u}; }, what);
        }
    }
    for (std::uint32_t base = 0; base + 1u < SampleTextures; ++base) {
        const auto what = "mesh image table: per-pixel texture " + std::to_string(base) + " or " + std::to_string(base + 1u);
        static_cast<void>(DrawMeshBothWays(device, PixelSampleWaterfallCode, SampleTable, base, 1.0f / static_cast<float>(SampleSize), what));
        RequirePixels([&](std::uint32_t x, std::uint32_t) { return std::array<std::uint32_t, 4>{SampleLevelMark(0), SampleTextureMark(base + ((x >> 2u) & 1u)), 7u, 255u}; }, what);
    }
    const auto scale = 1.0f / static_cast<float>(SampleSize);
    static_cast<void>(DrawMeshBothWays(device, PixelSampleTableCode, SampleTable, 0u, scale, "mesh image table: entry 0 before it changes"));
    const auto moved = SampleDescriptor(SampleTexels[2].data());
    std::copy(moved.begin(), moved.end(), SampleTable.begin());
    static_cast<void>(DrawMeshBothWays(device, PixelSampleTableCode, SampleTable, 0u, scale, "mesh image table: entry 0 after it changed"));
    RequirePixels([&](std::uint32_t, std::uint32_t) { return std::array<std::uint32_t, 4>{SampleLevelMark(0), SampleTextureMark(2u), 7u, 255u}; }, "mesh image table: entry 0 after it changed between draws");
    FillSampleTextures();
    static_cast<void>(DrawMeshBothWays(device, PixelSampleTableCode, SampleTable, 0u, scale, "mesh image table: entry 0 after it changed back"));
    RequirePixels([&](std::uint32_t, std::uint32_t) { return std::array<std::uint32_t, 4>{SampleLevelMark(0), SampleTextureMark(0u), 7u, 255u}; }, "mesh image table: entry 0 after it changed back between draws");
    std::puts("mesh image table: a mesh pipeline's pixel table samples the same through both paths, including an entry changed between draws");
}

void RequireMeshStagePath(const MeshPixelDraw& drawn, bool heap, const std::string& what) {
    Require(drawn.pixel.vertexHeap == heap, what + ": the mesh program that samples a table was " + (drawn.pixel.vertexHeap ? "" : "not ") + "lowered to the descriptor heap");
    Require(!drawn.pixel.pixelHeap, what + ": the table-free pixel program was lowered to the descriptor heap");
    Require(!heap || !drawn.meshTableBinding, what + ": the heap-served table of a mesh program kept its image table binding");
    Require(heap || drawn.meshTableBinding, what + ": the per-draw table of a mesh program has no image table binding");
}

void DrawMeshStageBothWays(AgcDriver::VulkanDevice& device, std::uint32_t key, const std::string& what) {
    const auto old = DrawMeshStageTable(device, false, key);
    RequireMeshStagePath(old, false, what + " (per-draw tables)");
    const std::vector<std::byte> reference(Pixels.begin(), Pixels.end());
    if (!BindlessHeap()) return;
    auto heap = DrawMeshStageTable(device, true, key);
    if (LazyHeap() && !std::equal(reference.begin(), reference.end(), Pixels.begin())) {
        Require(NullRead(), what + ": the first lazy heap draw neither matched the per-draw draw nor read null");
        heap = DrawMeshStageTable(device, true, key);
    }
    RequireMeshStagePath(heap, true, what + " (bindless heap)");
    for (std::size_t byte = 0; byte < reference.size(); ++byte) {
        if (reference[byte] == Pixels[byte]) continue;
        const auto pixelIndex = static_cast<std::uint32_t>(byte / 4u);
        Require(false, what + ": the heap draw differs from the per-draw table draw at pixel " + std::to_string(pixelIndex % TargetWidth) + "," + std::to_string(pixelIndex / TargetWidth) + " component " + std::to_string(byte % 4u) + " (" + std::to_string(std::to_integer<unsigned>(Pixels[byte])) + " against " + std::to_string(std::to_integer<unsigned>(reference[byte])) + ")");
    }
}

void RunMeshStageTableTests(AgcDriver::VulkanDevice& device) {
    FillSampleTextures();
    for (std::uint32_t texture = 0; texture < SampleTextures; ++texture) {
        const auto what = "mesh stage image table: texture " + std::to_string(texture);
        DrawMeshStageBothWays(device, texture, what);
        RequirePixels([&](std::uint32_t, std::uint32_t) { return std::array<std::uint32_t, 4>{SampleLevelMark(0), SampleTextureMark(texture), 7u, 255u}; }, what);
    }
    const auto moved = SampleDescriptor(SampleTexels[2].data());
    std::copy(moved.begin(), moved.end(), SampleTable.begin());
    DrawMeshStageBothWays(device, 0u, "mesh stage image table: entry 0 after it changed");
    RequirePixels([&](std::uint32_t, std::uint32_t) { return std::array<std::uint32_t, 4>{SampleLevelMark(0), SampleTextureMark(2u), 7u, 255u}; }, "mesh stage image table: entry 0 after it changed between draws");
    FillSampleTextures();
    std::puts("mesh stage image table: a mesh program that samples a table T# draws the same through both paths, including an entry changed between draws");
}

void RunMeshPixelFaultTests(AgcDriver::VulkanDevice& device) {
    using Kind = AgcDriver::Graphics::BindlessRefusalKind;
    FillSampleTextures();
    auto invalid = SampleDescriptor(SampleTexels[2].data());
    invalid[3] = (invalid[3] & ~(0xfu << 28u)) | (1u << 28u);
    std::copy(invalid.begin(), invalid.end(), SampleTable.begin() + 2u * 8u);
    const auto& service = *device.BindlessService();
    const auto noMode = static_cast<std::size_t>(Kind::NoMode);
    const auto before = service.Totals();
    const auto refusedReason = [](const std::string& reason) { return reason.find("through the bindless heap") != std::string::npos && reason.find("rejected by the driver") != std::string::npos && reason.find("matches no runtime mode") != std::string::npos; };
    const auto refused = MeshFault(device, true, 2u, refusedReason);
    Require(refusedReason(refused), "mesh image table refusal: a mesh draw that selected a refused entry did not fault with its reason: " + refused);
    Require(service.Totals().refusals[noMode] > before.refusals[noMode], "mesh image table refusal: the mesh draw's refusal was not counted as no-mode");
    const auto valid = DrawMeshHeapSettled(device, 1u);
    RequireMeshPixelPath(valid, true, "mesh image table refusal: a valid key beside the refused entry");
    RequirePixels([&](std::uint32_t, std::uint32_t) { return std::array<std::uint32_t, 4>{SampleLevelMark(0), SampleTextureMark(1u), 7u, 255u}; }, "mesh image table refusal: a valid key beside the refused entry");
    void* reserved = nullptr;
#ifdef _WIN32
    reserved = VirtualAlloc(nullptr, 1u << 20u, MEM_RESERVE, PAGE_NOACCESS);
#else
    reserved = mmap(nullptr, 1u << 20u, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (reserved == MAP_FAILED) reserved = nullptr;
#endif
    Require(reserved != nullptr, "mesh image table: cannot reserve an inaccessible range");
    const auto unmapped = SampleDescriptor(reserved);
    std::copy(unmapped.begin(), unmapped.end(), SampleTable.begin() + 2u * 8u);
    const auto unmappedReason = [](const std::string& reason) { return reason.find("rejected by the driver") != std::string::npos && reason.find("is not mapped") != std::string::npos; };
    const auto heapUnmapped = MeshFault(device, true, 2u, unmappedReason);
    Require(unmappedReason(heapUnmapped), "mesh image table: a heap mesh draw that selected an unmapped surface did not fault with its reason: " + heapUnmapped);
    const auto oldUnmapped = MeshFault(device, false, 2u, [](const std::string&) { return true; });
    Require(oldUnmapped.find("is not mapped") != std::string::npos, "mesh image table: a per-draw mesh draw that selected an unmapped surface did not fault with its reason: " + oldUnmapped);
#ifdef _WIN32
    VirtualFree(reserved, 0, MEM_RELEASE);
#else
    munmap(reserved, 1u << 20u);
#endif
    FillSampleTextures();
    std::puts("mesh image table: refused and unmapped entries of a mesh pipeline's heap table fault with their reasons");
}

void RunPixelTests(AgcDriver::VulkanDevice& device) {
    RunPixelSampleTests(device);
    if (FragmentHeap(device.Target())) {
        try {
            RunPixelCustomBorderTests(device);
        } catch (const std::runtime_error& error) {
            if (std::string_view(error.what()).find("VK_EXT_custom_border_color") == std::string_view::npos) throw;
            std::puts("custom-border fixture needs VK_EXT_custom_border_color");
        }
        RunPixelRefusalTests(device);
    }
}

void RunGraphicsTests(AgcDriver::VulkanDevice& device) {
    RunBindlessTableSamplerTests(device);
    const auto floatImage = Image(FloatTexels.data(), Format32Float);
    const auto uintImage = Image(UintTexels.data(), Format32UInt);
    const auto sintImage = Image(SintTexels.data(), Format32SInt);
    GraphicsTable = {};
    std::copy(floatImage.begin(), floatImage.end(), GraphicsTable.begin());
    std::copy(uintImage.begin(), uintImage.end(), GraphicsTable.begin() + 4);
    std::copy(sintImage.begin(), sintImage.end(), GraphicsTable.begin() + 8);
    const auto linked = AgcDriver::Graphics::PipelineLibraryCountersOf(device.Device()).linked;
    const auto first = DrawTables(device, 1u, 2u);
    Require(!device.GraphicsPipelineLibraries() || AgcDriver::Graphics::PipelineLibraryCountersOf(device.Device()).linked > linked, "image table graphics: the table draw was not linked from pipeline libraries");
    for (std::uint32_t vertex = 0; vertex < 3u; ++vertex) Require(VertexResults[vertex * 4u] == UintTexels[0], "image table graphics: the vertex stage read the wrong entry (" + Hex(VertexResults[vertex * 4u]) + ")");
    Require(PixelResults[0] == static_cast<std::uint32_t>(SintTexels[0]), "image table graphics: the pixel stage read the wrong entry (" + Hex(PixelResults[0]) + ")");
    const auto second = DrawTables(device, 2u, 0u);
    for (std::uint32_t vertex = 0; vertex < 3u; ++vertex) Require(VertexResults[vertex * 4u] == static_cast<std::uint32_t>(SintTexels[0]), "image table graphics: the vertex stage read the wrong entry after the keys changed");
    Require(PixelResults[0] == std::bit_cast<std::uint32_t>(FloatTexels[0]), "image table graphics: the pixel stage read the wrong entry after the keys changed");
    Require(first == second, "image table graphics: other table keys built another pipeline");
    for (const auto* mode : {"uint", "sint", "point"}) {
        for (const bool draw : {false, true}) RunSharedSamplerTests(device, mode, draw);
    }
}

}

void RunMaskedSetBitTests(AgcDriver::VulkanDevice& device) {
    Fill();
    std::fill(Root.begin(), Root.end(), 0u);
    SetEntry(31, Image(FloatTexels.data(), Format32Float));
    SetEntry(255, Image(UintTexels.data(), Format32UInt));
    Keys = {};
    for (const std::uint32_t set : {0x80000000u, 0u}) {
        Keys[0] = set;
        const auto run = RunPointer(device, MaskedSetBitLoopCode, 1);
        Require(!Faulted(run), "masked set-bit key: the selected entry faulted for the set " + Hex(set) + ":\n" + run.log);
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            const auto expected = set != 0u ? std::bit_cast<std::uint32_t>(FloatTexels[lane]) : UintTexels[lane];
            Require(Output[lane * 4u] == expected, "masked set-bit key: the set " + Hex(set) + " read " + Hex(Output[lane * 4u]) + " at lane " + std::to_string(lane) + ", expected " + Hex(expected));
        }
    }
}

int main(int argc, char** argv) {
    try {
#ifdef _WIN32
        _putenv_s("APS5_SRGB_SHADER_DECODE", "1");
#else
        setenv("APS5_SRGB_SHADER_DECODE", "1", 1);
#endif
        RunRecordRangeTests();
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (BindlessHeap() && !device->BindlessImagesEnabled()) {
            std::puts("image table: skipped, the device lacks the descriptor indexing features for the bindless descriptor heap");
            return VulkanTestSkipped;
        }
        if (argc == 2 && std::strcmp(argv[1], "--lazy-alias") == 0) {
            if (!FragmentHeap(device->Target())) {
                std::puts("image table: lazy alias coverage needs fragment ballot and quad support");
                return VulkanTestSkipped;
            }
            if (SkipOnLlvmpipe(*device, "the texture service refreshes the sampled texture before present, so no draw samples the old data")) return VulkanTestSkipped;
            RunLazyAliasWrite(*device);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--lazy-sampler-table") == 0) {
            if (!FragmentHeap(device->Target())) {
                std::puts("image table: lazy sampler table coverage needs fragment ballot and quad support");
                return VulkanTestSkipped;
            }
            RunLazySamplerTable(*device);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--nested") == 0) {
            RunNestedRecordTests(*device, NestedCase::Basic);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--nested-large") == 0) {
            RunNestedRecordTests(*device, NestedCase::Large);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--nested-budget") == 0) {
            RunNestedRecordTests(*device, NestedCase::Budget);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--nested-sampler") == 0) {
            RunNestedSamplerTests(*device);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-phi-sampler") == 0) {
            RunPointerSamplerTests(*device);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-phi-ballot") == 0) {
            RunPointerArmTests(*device, false);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-phi-copies") == 0) {
            RunPointerArmTests(*device, true);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-phi-lane-and") == 0) {
            RunPointerMaskTests(*device, PointerMask::LaneAnd);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-phi-high") == 0) {
            RunPointerMaskTests(*device, PointerMask::High);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-phi-high-second-lane") == 0) {
            RunPointerMaskTests(*device, PointerMask::HighSecondLane);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-phi-lane-not") == 0) {
            RunPointerMaskTests(*device, PointerMask::LaneNot);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-vsharp-select") == 0) {
            RunPointerVsharpTests(*device);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-hop") == 0) {
            RunPointerHopTests(*device);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-chase") == 0) {
            RunPointerChaseTests(*device);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-chase-direct") == 0) {
            RunPointerChaseDirectTests(*device);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-chase-deep") == 0) {
            RunPointerChaseDeepTests(*device);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-chase-split") == 0) {
            RunPointerChaseSplitTests(*device);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-chase-words") == 0) {
            RunPointerChaseWordsTests(*device);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-chase-edited") == 0) {
            RunPointerChaseEditedTests(*device);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-vsharp-fixed") == 0) {
            RunPointerFixedVsharpTests(*device, 0u);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-vsharp-fixed-offset") == 0) {
            RunPointerFixedVsharpTests(*device, 0x40u);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-vsharp-shared") == 0) {
            RunPointerSharedVsharpTests(*device, false);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-vsharp-shared-sampler") == 0) {
            RunPointerSharedVsharpTests(*device, false, false, true);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-vsharp-shared-reuse") == 0) {
            RunPointerSharedVsharpTests(*device, true);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-vsharp-shared-raw") == 0) {
            RunPointerSharedVsharpTests(*device, false, true);
            return 0;
        }
        for (const auto& [option, group] : {std::pair{"--conversion-uint", 0u}, std::pair{"--conversion-unorm", 1u}, std::pair{"--conversion-float", 2u}}) {
            if (argc == 2 && std::strcmp(argv[1], option) == 0) {
                RunConversionModeTests(*device, group);
                return 0;
            }
        }
        if (argc == 2 && std::strcmp(argv[1], "--nested-shared-scan") == 0) {
            RunNestedRecordTests(*device, NestedCase::SharedScan);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--direct-runtime-fields") == 0) {
            Fill();
            const auto outcome = RunDirect(*device, PointClamp, Image(FloatTexels.data(), Format32Float));
            Require(outcome.runtimeImageCount != 0u && !Faulted(outcome), "direct sampled image did not lower to runtime descriptor fields");
            RequireRed(outcome, 0u, Lanes, [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(FloatTexels[x]); }, "direct sampled image with runtime descriptor fields");
            const auto other = RunDirect(*device, PointClamp, Image(OtherFloatTexels.data(), Format32Float));
            Require(other.runtimeImageCount != 0u && !Faulted(other), "a second direct T# did not lower to runtime descriptor fields");
            RequireRed(other, 0u, Lanes, [](std::uint32_t x) { return std::bit_cast<std::uint32_t>(OtherFloatTexels[x]); }, "second direct T# with runtime descriptor fields");
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--mesh-pixel") == 0) {
            if (!device->Target().mesh.has_value()) {
                std::puts("mesh image table: skipped, the device has no mesh shader path for these programs");
                return VulkanTestSkipped;
            }
            RunMeshPixelTests(*device);
            RunMeshStageTableTests(*device);
            if (BindlessHeap()) RunMeshPixelFaultTests(*device);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--runtime-capture") == 0) {
            RunRuntimeAddressTests(*device);
            RunRuntimeCaptureStorageTableTest(*device);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pointer-record-back") == 0) {
            RunPointerRecordBackTests(*device);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--layout-only") == 0) {
            RunLayoutOnlyTests(*device);
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--runtime-address") == 0) {
            RunRuntimeAddressTests(*device);
            if (FragmentHeap(device->Target())) RunPixelRuntimeAddressTests(*device);
            else std::cout << "runtime image address pixel coverage needs fragment ballot and quad support\n";
            return 0;
        }
        const std::string_view only = argc == 2 ? std::string_view(argv[1]) : std::string_view();
        constexpr std::array<std::string_view, 7> Groups{"--table-reads", "--table-stores", "--table-pointers", "--table-graphics", "--table-keys", "--table-pixels", "--table-pointer-chains"};
        if (!only.empty() && std::ranges::find(Groups, only) == Groups.end()) throw std::invalid_argument("image table: unknown option " + std::string(only));
        const auto runs = [&](std::string_view group) { return only.empty() || only == group; };
        if (runs(Groups[0])) {
            RunTests(*device);
            RunBorderSwizzleTests(*device);
            RunAnisoOverrideTests(*device);
            RunImplicitTableSamples(*device);
            RunReadTests(*device);
        }
        if (runs(Groups[4])) {
            RunOutsideSamplerTests(*device);
            RunIndirectThreadDimensionTests(*device);
            RunLoopKeyTests(*device);
            RunGuardedTableTests(*device);
            RunSelectedRecordTests(*device);
            RunModeTests(*device);
            RunForcedDegammaTests(*device);
            RunPackedGatherTableSamplerTests(*device);
            RunPackedGatherImageTableTests(*device);
        }
        if (runs(Groups[0]) || runs(Groups[4])) {
            if (BindlessHeap()) Require(device->BindlessService() != nullptr && device->BindlessService()->Totals().entries != 0u, "image table: the bindless run put no entry into the texture service");
        }
        if (runs(Groups[1])) {
            RunStoreTests(*device);
            RunDynamicStorageMipTableTests(*device);
            RunStoreUintViewTests(*device);
            RunDepthStorageTableTests(*device);
            RunAtomicTests(*device);
            RunAtomic64Tests(*device);
            RunSelectedStoreTests(*device);
            RunPointerStorageWriteTests(*device);
        }
        if (runs(Groups[2])) {
            RunPointerTests(*device);
            RunMaskedSetBitTests(*device);
            RunPointerRecordTests(*device);
            RunSplitRecordTests(*device);
        }
        if (runs(Groups[3])) RunGraphicsTests(*device);
        if (runs(Groups[5])) RunPixelTests(*device);
        if (runs(Groups[6])) {
            if (BindlessHeap() && SkipOnLlvmpipe(*device, "bindless pointer chain records fault on a raw-address load that no invocation takes (issue #29543)")) return VulkanTestSkipped;
            RunPointerChainRecordTests(*device);
        }
        std::puts("image table tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
