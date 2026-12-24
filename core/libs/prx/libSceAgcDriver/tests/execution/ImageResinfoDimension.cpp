#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Size = 8;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t Type1D = 8;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Type3D = 10;
constexpr std::uint32_t TypeCube = 11;
constexpr std::uint32_t Type1DArray = 12;
constexpr std::uint32_t Type2DArray = 13;
constexpr std::uint32_t Type2DMsaa = 14;
constexpr std::uint32_t Type2DMsaaArray = 15;
alignas(256) std::array<std::uint32_t, Threads * 4> Output{};
alignas(256) std::array<std::uint8_t, 262144> Texels{};

constexpr std::array<std::uint32_t, 8> Code(std::uint32_t dim) {
    return {0x34060084u, 0x7e020280u, 0xf0380f00u | (dim << 3u), 0x00010a01u, 0xbf8c3f70u, 0xe0781000u, 0x80000a03u, 0xbf810000u};
}

alignas(256) constexpr auto Query1D = Code(0u);
alignas(256) constexpr auto Query2D = Code(1u);
alignas(256) constexpr auto Query3D = Code(2u);
alignas(256) constexpr auto QueryCube = Code(3u);
alignas(256) constexpr auto Query2DArray = Code(5u);
alignas(256) constexpr auto Query2DMsaa = Code(6u);
alignas(256) constexpr auto Query2DMsaaArray = Code(7u);

std::array<std::uint32_t, 9> MipCode(std::uint32_t dim, std::uint32_t mip) {
    return {0x34060084u, 0x7e0202ffu, mip, 0xf0380f00u | (dim << 3u), 0x00010a01u, 0xbf8c3f70u, 0xe0781000u, 0x80000a03u, 0xbf810000u};
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::array<std::uint32_t, 8> Descriptor(std::uint32_t type, std::uint32_t depth, std::uint32_t lastLevel = 0u, std::uint32_t format = Format32Float, std::uint32_t width = Size, std::uint32_t height = Size) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Texels.data()));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((width - 1u) & 3u) << 30u),
        ((width - 1u) >> 2u) | ((height - 1u) << 14u),
        0xfacu | (lastLevel << 16u) | ((type == Type2DMsaa || type == Type2DMsaaArray || lastLevel != 0u ? 9u : 0u) << 20u) | (type << 28u),
        depth - 1u,
        lastLevel << 4u,
        0u,
        0u,
    };
}

using Result = std::array<std::uint32_t, 4>;

std::string Words(const std::array<std::uint32_t, 8>& texture) {
    char text[128];
    std::snprintf(text, sizeof(text), " (T# %08x %08x %08x %08x %08x %08x %08x %08x)", texture[0], texture[1], texture[2], texture[3], texture[4], texture[5], texture[6], texture[7]);
    return text;
}

void Run(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::array<std::uint32_t, 8>& texture) {
    Output.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(16, 0u);
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    std::copy(output.begin(), output.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

std::array<std::uint32_t, 4> Query(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::array<std::uint32_t, 8>& texture) {
    Run(device, code, texture);
    for (std::uint32_t tid = 1; tid < Threads; ++tid) {
        Require(std::equal(Output.begin(), Output.begin() + 4, Output.begin() + tid * 4u), "image_get_resinfo: lanes disagree" + Words(texture));
    }
    return {Output[0], Output[1], Output[2], Output[3]};
}

std::string Text(const std::array<std::uint32_t, 4>& value);

void CheckMips(AgcDriver::VulkanDevice& device, std::uint32_t dim, const std::array<std::uint32_t, 8>& texture, const char* what, std::uint32_t layers) {
    const auto levels = ((texture[3] >> 16u) & 0xfu) + 1u;
    for (const std::uint32_t mip : {0u, 1u, 2u, 3u, 4u, 5u, 15u, 0xffffffffu}) {
        alignas(256) const auto code = MipCode(dim, mip);
        const auto actual = Query(device, code, texture);
        const auto size = std::max(Size >> std::min(mip, 31u), 1u);
        const std::array<std::uint32_t, 4> expected = mip < levels ? std::array<std::uint32_t, 4>{size, size, layers, levels} : std::array<std::uint32_t, 4>{0u, 0u, 0u, levels};
        Require(actual == expected, std::string("image_get_resinfo: mip ") + std::to_string(mip) + " of a " + what + " T# with " + std::to_string(levels) + " levels returned " + Text(actual) + ", RDNA 2 returns " + Text(expected));
    }
}

std::string Text(const std::array<std::uint32_t, 4>& value) {
    return std::to_string(value[0]) + "x" + std::to_string(value[1]) + "x" + std::to_string(value[2]) + " levels " + std::to_string(value[3]);
}

void Check(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> native, const std::array<std::uint32_t, 8>& texture, const char* what, const Result& own, const Result& oneDimensional) {
    const auto nativeResult = Query(device, native, texture);
    Require(nativeResult == own, std::string("image_get_resinfo: the ") + what + " query returned " + Text(nativeResult) + ", RDNA 2 returns " + Text(own) + Words(texture));
    const auto lineResult = Query(device, Query1D, texture);
    Require(lineResult == oneDimensional, std::string("image_get_resinfo: DIM 1D on a ") + what + " T# returned " + Text(lineResult) + ", RDNA 2 returns " + Text(oneDimensional) + Words(texture));
}

struct View {
    const char* name;
    std::uint32_t type;
    std::uint32_t firstLevel;
    std::uint32_t lastLevel;
    std::uint32_t firstSlice;
    std::uint32_t lastSlice;
    std::uint32_t minLod = 0u;
};

std::uint32_t HeightOf(const View& view) {
    if (view.type == Type1D || view.type == Type1DArray) return 1u;
    return view.type == TypeCube ? Size : Size / 2u;
}

Result ExpectedSize(std::uint32_t dim, const View& view, std::uint32_t mip) {
    const bool multisampled = view.type == Type2DMsaa || view.type == Type2DMsaaArray;
    const auto firstLevel = multisampled ? 0u : view.firstLevel;
    const auto levels = multisampled ? 1u : view.lastLevel - view.firstLevel + 1u;
    if (mip >= levels || firstLevel + mip < view.minLod / 256u) return {0u, 0u, 0u, levels};
    const auto atLevel = [&](std::uint32_t size) { return std::max(size >> (firstLevel + mip), 1u); };
    const bool layeredDim = dim != 0u && dim != 1u && dim != 6u;
    const bool layeredType = view.type == TypeCube || view.type == Type1DArray || view.type == Type2DArray || view.type == Type2DMsaaArray;
    const auto layers = view.type == Type3D ? atLevel(view.lastSlice + 1u) : !layeredDim ? 0u : layeredType ? view.lastSlice - view.firstSlice + 1u : 1u;
    if (view.type == Type1D || view.type == Type1DArray) return {atLevel(Size), layers, 0u, levels};
    return {atLevel(Size), atLevel(HeightOf(view)), layers, levels};
}

void CheckEveryDimension(AgcDriver::VulkanDevice& device, const View& view) {
    auto texture = Descriptor(view.type, view.lastSlice + 1u, view.lastLevel, Format32Float, Size, HeightOf(view));
    texture[1] |= view.minLod << 8u;
    texture[3] |= view.firstLevel << 12u;
    texture[4] |= view.firstSlice << 16u;
    for (std::uint32_t dim = 0u; dim < 8u; ++dim) {
        alignas(256) const std::array<std::uint32_t, 8> code{0x34060084u, 0x7e020300u, 0xf0380f00u | (dim << 3u), 0x00010a01u, 0xbf8c3f70u, 0xe0781000u, 0x80000a03u, 0xbf810000u};
        const auto what = "image_get_resinfo: DIM " + std::to_string(dim) + " on a " + view.name + " T#";
        try {
            Run(device, code, texture);
        } catch (const std::exception& error) {
            throw std::runtime_error(what + " threw: " + error.what());
        }
        for (std::uint32_t mip = 0u; mip < Threads; ++mip) {
            const Result actual{Output[mip * 4u], Output[mip * 4u + 1u], Output[mip * 4u + 2u], Output[mip * 4u + 3u]};
            const auto expected = ExpectedSize(dim, view, mip);
            Require(actual == expected, what + " at mip " + std::to_string(mip) + " returned " + Text(actual) + ", RDNA 1 and RDNA 2 return " + Text(expected) + Words(texture));
        }
    }
    AgcDriver::Graphics::RetireResidentImagesOver_nid_no_patch(reinterpret_cast<std::uintptr_t>(Texels.data()), Texels.size());
}

void CheckMsaa(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> native, const std::array<std::uint32_t, 8>& texture, const std::string& what) {
    try {
        Check(device, native, texture, what.c_str(), {Size, Size, 0u, 1u}, {Size, Size, 0u, 1u});
    } catch (const std::runtime_error& error) {
        if (std::string_view(error.what()) != "AGC graphics: the device cannot render color with the target's sample count") throw;
        std::printf("%s resinfo skipped, the device lacks %s-sample color attachments\n", what.c_str(), what.substr(0u, what.find('-')).c_str());
    }
}

void CheckMsaaArray(AgcDriver::VulkanDevice& device, std::uint32_t base, std::uint32_t last, std::uint32_t log2Fragments, std::uint32_t format = Format32Float, std::uint32_t width = Size, std::uint32_t height = Size) {
    auto texture = Descriptor(Type2DMsaaArray, last + 1u, log2Fragments, format, width, height);
    texture[4] |= base << 16u;
    const auto actual = Query(device, Query2DMsaaArray, texture);
    const std::array<std::uint32_t, 4> expected{width, height, last - base + 1u, 1u};
    Require(actual == expected, "image_get_resinfo: MSAA array returned " + Text(actual) + ", expected " + Text(expected) + Words(texture));
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Check(*device, Query2D, Descriptor(Type2D, 1u), "2D", {Size, Size, 0u, 1u}, {Size, Size, 0u, 1u});
        Check(*device, QueryCube, Descriptor(TypeCube, 6u), "cube", {Size, Size, 6u, 1u}, {Size, Size, 0u, 1u});
        Check(*device, Query3D, Descriptor(Type3D, 4u), "3D", {Size, Size, 4u, 1u}, {Size, Size, 4u, 1u});
        Check(*device, Query2DArray, Descriptor(Type2DArray, 3u), "2D array", {Size, Size, 3u, 1u}, {Size, Size, 0u, 1u});
        CheckMips(*device, 1u, Descriptor(Type2D, 1u, 3u), "2D", 0u);
        CheckMips(*device, 1u, Descriptor(Type2D, 1u, 0u), "single-level 2D", 0u);
        CheckMips(*device, 5u, Descriptor(Type2DArray, 3u, 1u), "2D array", 3u);
        for (std::uint32_t log2Fragments = 1; log2Fragments <= 3; ++log2Fragments) {
            const auto fragments = std::to_string(1u << log2Fragments) + "-fragment 2D MSAA";
            const auto msaa = Descriptor(Type2DMsaa, 1u, log2Fragments);
            CheckMsaa(*device, Query2DMsaa, msaa, fragments);
            CheckMsaa(*device, Query2D, msaa, fragments + " under DIM 2D");
            AgcDriver::Graphics::RetireResidentImagesOver_nid_no_patch(reinterpret_cast<std::uintptr_t>(Texels.data()), Texels.size());
        }
        for (std::uint32_t log2Fragments = 1; log2Fragments <= 3; ++log2Fragments) {
            CheckMsaaArray(*device, 0u, 0u, log2Fragments);
            CheckMsaaArray(*device, 0u, 3u, log2Fragments);
            CheckMsaaArray(*device, 1u, 2u, log2Fragments, Format32UInt);
            CheckMsaaArray(*device, 3u, 3u, log2Fragments);
            CheckMsaaArray(*device, 0u, 0u, log2Fragments);
            CheckMsaaArray(*device, 1u, 3u, log2Fragments);
            CheckMsaaArray(*device, 0u, 3u, log2Fragments);
        }
        for (const auto& view : {
                 View{"1D", Type1D, 0u, 3u, 0u, 0u},
                 View{"1D", Type1D, 1u, 2u, 0u, 0u},
                 View{"2D", Type2D, 0u, 3u, 0u, 0u},
                 View{"2D", Type2D, 1u, 2u, 0u, 0u},
                 View{"3D", Type3D, 0u, 2u, 0u, 4u},
                 View{"3D", Type3D, 1u, 2u, 0u, 4u},
                 View{"cube", TypeCube, 0u, 2u, 0u, 5u},
                 View{"3-face cube", TypeCube, 0u, 2u, 0u, 2u},
                 View{"1D array", Type1DArray, 0u, 3u, 0u, 4u},
                 View{"1D array", Type1DArray, 1u, 2u, 2u, 4u},
                 View{"2D array", Type2DArray, 0u, 3u, 0u, 4u},
                 View{"2D array", Type2DArray, 1u, 2u, 2u, 4u},
                 View{"2D with MIN_LOD 0.99", Type2D, 0u, 3u, 0u, 0u, 255u},
                 View{"2D with MIN_LOD 2", Type2D, 0u, 3u, 0u, 0u, 512u},
                 View{"2D array with MIN_LOD 2.5", Type2DArray, 1u, 3u, 1u, 4u, 640u},
                 View{"3D with MIN_LOD past the last level", Type3D, 0u, 2u, 0u, 4u, 0xfffu},
                 View{"one-fragment 2D MSAA", Type2DMsaa, 0u, 0u, 0u, 0u},
                 View{"4-fragment 2D MSAA", Type2DMsaa, 0u, 2u, 0u, 0u},
                 View{"one-fragment 2D MSAA array", Type2DMsaaArray, 0u, 0u, 0u, 2u},
                 View{"4-fragment 2D MSAA array", Type2DMsaaArray, 0u, 2u, 0u, 2u},
                 View{"4-fragment 2D MSAA array", Type2DMsaaArray, 0u, 2u, 1u, 2u},
             }) CheckEveryDimension(*device, view);
        auto nullArray = Descriptor(Type2DMsaaArray, 4u, 2u);
        nullArray[0] = 0u;
        nullArray[1] &= ~0xffu;
        for (const auto& descriptor : {std::array<std::uint32_t, 8>{}, nullArray, Descriptor(0u, 4u, 2u), Descriptor(1u, 4u, 2u)}) {
            const auto actual = Query(*device, Query2DMsaaArray, descriptor);
            Require(actual == std::array<std::uint32_t, 4>{}, "image_get_resinfo: null MSAA array returned " + Text(actual) + Words(descriptor));
        }
        Texels[0] = 1u;
        CheckMsaaArray(*device, 0u, 3u, 2u);
        CheckMsaaArray(*device, 1u, 2u, 2u, Format32UInt, 13u, 7u);
        std::puts("image resinfo dimension tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
