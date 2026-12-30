#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "Recompiler.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Results = 16;
constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Format8UInt = 5;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Format32_32UInt = 62;
alignas(256) std::array<std::uint32_t, 64 * Results> Output{};
alignas(256) std::array<std::uint32_t, Width> Texels{};
alignas(256) std::array<std::uint32_t, Width * 2> WideTexels{};
std::vector<std::string> Mismatches;

struct Operation {
    const char* name;
    std::uint32_t word;
    std::uint32_t resource;
    std::uint32_t returned;
};

constexpr std::array<Operation, 7> Operations{{
    {"image_atomic_swap", 0xf03c2108u, 2u, 1u},
    {"image_atomic_cmpswap", 0xf0402308u, 2u, 1u},
    {"image_atomic_add", 0xf0442108u, 2u, 1u},
    {"image_atomic_umax", 0xf05c2108u, 2u, 1u},
    {"image_atomic_inc", 0xf06c2108u, 2u, 1u},
    {"image_atomic_add_x2", 0xf0442308u, 4u, 2u},
    {"image_atomic_cmpswap_x2", 0xf0402f08u, 4u, 2u},
}};

std::vector<std::uint32_t> Shader() {
    std::vector<std::uint32_t> code{0x7e100300u, 0x7e120280u, 0x34060086u};
    for (std::uint32_t index = 0; index < Operations.size(); ++index) {
        for (std::uint32_t reg = 0; reg < 4u; ++reg) code.insert(code.end(), {0x7e0002ffu | ((10u + reg) << 17u), 0x11110000u + reg});
        const auto& operation = Operations[index];
        code.insert(code.end(), {operation.word, 0x00000a08u | (operation.resource << 16u), 0xbf8c3f70u});
        for (std::uint32_t reg = 0; reg < 2u; ++reg) code.insert(code.end(), {0xe0701000u | (index * 8u + reg * 4u), 0x80010003u | ((10u + reg) << 8u)});
    }
    code.push_back(0xbf810000u);
    return code;
}

std::array<std::uint32_t, 8> Descriptor(const void* texels, std::uint32_t type, std::uint32_t format) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((Width - 1u) & 3u) << 30u),
        (Width - 1u) >> 2u,
        0xfacu | (type << 28u),
    };
}

struct Case {
    const char* name;
    std::array<std::uint32_t, 8> narrow;
    std::array<std::uint32_t, 8> wide;
    bool zeroes;
    bool writes;
};

std::vector<Case> Cases() {
    std::vector<Case> cases;
    for (const auto type : {0u, 1u}) {
        cases.push_back({type == 0u ? "TYPE 0" : "TYPE 1", Descriptor(Texels.data(), type, Format32UInt), Descriptor(WideTexels.data(), type, Format32_32UInt), false, false});
    }
    cases.push_back({"TYPE 0 8_UINT and 32_UINT", Descriptor(Texels.data(), 0u, Format8UInt), Descriptor(WideTexels.data(), 0u, Format32UInt), false, false});
    const std::array<std::uint32_t, 8> sized{0u, 0u, (Width - 1u) >> 2u};
    cases.push_back({"base 0 with a width", sized, sized, false, false});
    cases.push_back({"all zero", {}, {}, true, false});
    cases.push_back({"TYPE 9", Descriptor(Texels.data(), Type2D, Format32UInt), Descriptor(WideTexels.data(), Type2D, Format32_32UInt), false, true});
    return cases;
}

std::uint32_t Expected(const Case& test, const Operation& operation, std::uint32_t reg) {
    const auto input = 0x11110000u + reg;
    if (reg >= operation.returned) return input;
    if (test.zeroes) return 0u;
    if (!test.writes) return input;
    return operation.returned == 1u ? 0u : 0xffffffffu;
}

void Run(AgcDriver::VulkanDevice& device, std::uint32_t waveSize, const ShaderRecompiler::SpirvTarget& target, const Case& test, const std::string& run) {
    static const auto code = Shader();
    Texels.fill(7u);
    WideTexels.fill(7u);
    Output.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(24, 0u);
    const auto outputAddress = reinterpret_cast<std::uintptr_t>(Output.data());
    const std::array<std::uint32_t, 4> output{static_cast<std::uint32_t>(outputAddress), static_cast<std::uint32_t>((outputAddress >> 32u) & 0xffffu), waveSize * Results * 4u, 0x31016facu};
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    std::copy(test.narrow.begin(), test.narrow.end(), userData.begin() + 8);
    std::copy(test.wide.begin(), test.wide.end(), userData.begin() + 16);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(std::span{code})}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{waveSize, 1, 1}, 0u, {true, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {waveSize, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(Texels.data()), sizeof(Texels), nullptr, "test");
    AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(WideTexels.data()), sizeof(WideTexels), nullptr, "test");
    device.WaitIdle();
    const auto prefix = run + " " + test.name;
    if (!test.writes) {
        for (std::uint32_t lane = 0; lane < waveSize; ++lane) {
            for (std::uint32_t index = 0; index < Operations.size(); ++index) {
                for (std::uint32_t reg = 0; reg < 2u; ++reg) {
                    const auto actual = Output[lane * Results + index * 2u + reg];
                    const auto expected = Expected(test, Operations[index], reg);
                    if (actual != expected) Mismatches.push_back(prefix + " lane " + std::to_string(lane) + " " + Operations[index].name + " register " + std::to_string(reg) + " is " + std::to_string(actual) + ", expected " + std::to_string(expected));
                }
            }
        }
    }
    const auto untouched = [](std::uint32_t word) { return word == 7u; };
    const bool unchanged = std::all_of(Texels.begin(), Texels.end(), untouched) && std::all_of(WideTexels.begin(), WideTexels.end(), untouched);
    if (unchanged == test.writes) Mismatches.push_back(prefix + (test.writes ? " did not write" : " wrote texels"));
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!device->graphicsContext().nullDescriptors) {
            std::puts("the device has no VK_EXT_robustness2 nullDescriptor");
            return VulkanTestSkipped;
        }
        GuestAllocations::Mutation().Add(Texels.data(), sizeof(Texels), true, true, true);
        GuestAllocations::Mutation().Add(WideTexels.data(), sizeof(WideTexels), true, true, true);
        for (const auto& test : Cases()) {
            try {
                Run(*device, 32, device->Target(), test, "wave32");
                Run(*device, 64, device->Target(), test, "wave64");
                Run(*device, 64, device->ComputeTarget(32), test, "wave64 split");
            } catch (const std::exception& error) {
                Mismatches.push_back(std::string(test.name) + ": " + error.what());
            }
        }
        for (std::size_t index = 0; index < std::min<std::size_t>(Mismatches.size(), 40u); ++index) std::cerr << Mismatches[index] << '\n';
        Require(Mismatches.empty(), std::to_string(Mismatches.size()) + " null image atomic mismatches");
        std::puts("image null type atomic tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
