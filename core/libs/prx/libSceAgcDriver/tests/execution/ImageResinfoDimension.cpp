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
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Size = 8;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Type3D = 10;
constexpr std::uint32_t TypeCube = 11;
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

std::array<std::uint32_t, 8> Descriptor(std::uint32_t type, std::uint32_t depth, std::uint32_t lastLevel = 0u) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Texels.data()));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32Float << 20u) | (((Size - 1u) & 3u) << 30u),
        ((Size - 1u) >> 2u) | ((Size - 1u) << 14u),
        0xfacu | (lastLevel << 16u) | ((type == Type2DMsaa ? 9u : 0u) << 20u) | (type << 28u),
        depth - 1u,
        lastLevel << 4u,
        0u,
        0u,
    };
}

std::array<std::uint32_t, 8> MsaaArrayDescriptor(std::uint32_t lastSlice, std::uint32_t baseArray, std::uint32_t log2Fragments) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Texels.data()));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32Float << 20u) | (((Size - 1u) & 3u) << 30u),
        ((Size - 1u) >> 2u) | ((Size - 1u) << 14u),
        0xfacu | (log2Fragments << 16u) | (9u << 20u) | (Type2DMsaaArray << 28u),
        lastSlice | (baseArray << 16u),
        log2Fragments << 4u,
        0u,
        0u,
    };
}

std::string Words(const std::array<std::uint32_t, 8>& texture) {
    char text[128];
    std::snprintf(text, sizeof(text), " (T# %08x %08x %08x %08x %08x %08x %08x %08x)", texture[0], texture[1], texture[2], texture[3], texture[4], texture[5], texture[6], texture[7]);
    return text;
}

std::array<std::uint32_t, 4> Query(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::array<std::uint32_t, 8>& texture) {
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

using Result = std::array<std::uint32_t, 4>;

void Check(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> native, const std::array<std::uint32_t, 8>& texture, const char* what, const Result& own, const Result& oneDimensional) {
    const auto nativeResult = Query(device, native, texture);
    Require(nativeResult == own, std::string("image_get_resinfo: the ") + what + " query returned " + Text(nativeResult) + ", RDNA 2 returns " + Text(own) + Words(texture));
    const auto lineResult = Query(device, Query1D, texture);
    Require(lineResult == oneDimensional, std::string("image_get_resinfo: DIM 1D on a ") + what + " T# returned " + Text(lineResult) + ", RDNA 2 returns " + Text(oneDimensional) + Words(texture));
}

void CheckMsaa(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> native, const std::array<std::uint32_t, 8>& texture, const std::string& what) {
    try {
        Check(device, native, texture, what.c_str(), {Size, Size, 0u, 1u}, {Size, Size, 0u, 1u});
    } catch (const std::runtime_error& error) {
        if (std::string_view(error.what()) != "AGC graphics: the device cannot render color with the target's sample count") throw;
        std::printf("%s resinfo skipped, the device lacks %s-sample color attachments\n", what.c_str(), what.substr(0u, what.find('-')).c_str());
    }
}

void CheckMsaaArray(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> native, const std::array<std::uint32_t, 8>& texture, const std::string& what, std::uint32_t slices) {
    try {
        const auto actual = Query(device, native, texture);
        const std::array<std::uint32_t, 4> expected{Size, Size, slices, 1u};
        Require(actual == expected, std::string("image_get_resinfo: the ") + what + " query returned " + Text(actual) + ", RDNA 2 returns " + Text(expected) + Words(texture));
    } catch (const std::runtime_error& error) {
        if (std::string_view(error.what()) != "AGC graphics: the device cannot render color with the target's sample count") throw;
        std::printf("%s resinfo skipped, the device lacks %s-sample color attachments\n", what.c_str(), what.substr(0u, what.find('-')).c_str());
    }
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
        const std::array<std::pair<std::uint32_t, std::uint32_t>, 2> widenFromNarrow{{{0u, 0u}, {0u, 3u}}};
        for (const auto& [baseArray, lastSlice] : widenFromNarrow) {
            const auto slices = lastSlice - baseArray + 1u;
            const auto msaaArray = MsaaArrayDescriptor(lastSlice, baseArray, 2u);
            CheckMsaaArray(*device, Query2DMsaaArray, msaaArray, "4-fragment 2D MSAA array slices " + std::to_string(baseArray) + ".." + std::to_string(lastSlice), slices);
        }
        AgcDriver::Graphics::RetireResidentImagesOver_nid_no_patch(reinterpret_cast<std::uintptr_t>(Texels.data()), Texels.size());
        const std::array<std::pair<std::uint32_t, std::uint32_t>, 2> offsetThenWiden{{{1u, 3u}, {0u, 3u}}};
        for (const auto& [baseArray, lastSlice] : offsetThenWiden) {
            const auto slices = lastSlice - baseArray + 1u;
            const auto msaaArray = MsaaArrayDescriptor(lastSlice, baseArray, 2u);
            CheckMsaaArray(*device, Query2DMsaaArray, msaaArray, "4-fragment 2D MSAA array slices " + std::to_string(baseArray) + ".." + std::to_string(lastSlice), slices);
        }
        AgcDriver::Graphics::RetireResidentImagesOver_nid_no_patch(reinterpret_cast<std::uintptr_t>(Texels.data()), Texels.size());
        const std::array<std::pair<std::uint32_t, std::uint32_t>, 2> highThenLow{{{3u, 3u}, {0u, 0u}}};
        for (const auto& [baseArray, lastSlice] : highThenLow) {
            const auto slices = lastSlice - baseArray + 1u;
            const auto msaaArray = MsaaArrayDescriptor(lastSlice, baseArray, 2u);
            CheckMsaaArray(*device, Query2DMsaaArray, msaaArray, "4-fragment 2D MSAA array slices " + std::to_string(baseArray) + ".." + std::to_string(lastSlice), slices);
        }
        AgcDriver::Graphics::RetireResidentImagesOver_nid_no_patch(reinterpret_cast<std::uintptr_t>(Texels.data()), Texels.size());
        const std::array<std::pair<std::uint32_t, std::uint32_t>, 3> narrowWidenNarrow{{{0u, 3u}, {1u, 3u}, {0u, 3u}}};
        for (const auto& [baseArray, lastSlice] : narrowWidenNarrow) {
            const auto slices = lastSlice - baseArray + 1u;
            const auto msaaArray = MsaaArrayDescriptor(lastSlice, baseArray, 2u);
            CheckMsaaArray(*device, Query2DMsaaArray, msaaArray, "4-fragment 2D MSAA array slices " + std::to_string(baseArray) + ".." + std::to_string(lastSlice), slices);
        }
        AgcDriver::Graphics::RetireResidentImagesOver_nid_no_patch(reinterpret_cast<std::uintptr_t>(Texels.data()), Texels.size());
        const std::array<std::pair<std::uint32_t, std::uint32_t>, 2> containedWindow{{{0u, 3u}, {1u, 2u}}};
        for (const auto& [baseArray, lastSlice] : containedWindow) {
            const auto slices = lastSlice - baseArray + 1u;
            const auto msaaArray = MsaaArrayDescriptor(lastSlice, baseArray, 2u);
            CheckMsaaArray(*device, Query2DMsaaArray, msaaArray, "4-fragment 2D MSAA array slices " + std::to_string(baseArray) + ".." + std::to_string(lastSlice), slices);
        }
        AgcDriver::Graphics::RetireResidentImagesOver_nid_no_patch(reinterpret_cast<std::uintptr_t>(Texels.data()), Texels.size());
        for (std::uint32_t log2Fragments = 1; log2Fragments <= 3; ++log2Fragments) {
            const auto fragments = std::to_string(1u << log2Fragments) + "-fragment 2D MSAA array";
            const auto msaaArray = MsaaArrayDescriptor(3u, 0u, log2Fragments);
            CheckMsaaArray(*device, Query2DMsaaArray, msaaArray, fragments, 4u);
            AgcDriver::Graphics::RetireResidentImagesOver_nid_no_patch(reinterpret_cast<std::uintptr_t>(Texels.data()), Texels.size());
        }
        std::puts("image resinfo dimension tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
