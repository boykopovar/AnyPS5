#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Sentinel = 0xdeadbeefu;
constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 32;
constexpr std::uint32_t ResultWords = 8;
constexpr std::uint32_t UserSgprs = 8;
constexpr std::uint32_t WaveOffsetSgpr = UserSgprs + 1;
constexpr std::uint32_t LaneDwords = 32;
alignas(256) std::array<std::byte, Width * Height * 4> Pixels{};
alignas(256) std::array<std::uint32_t, Width * Height * ResultWords> Results{};
alignas(256) std::array<std::uint32_t, 1024> GuestRing{};

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

enum class ScratchForm { Supported, NarrowStride, ComputedOffset, Atomic, Unswizzled };

std::vector<std::uint32_t> PixelCode(std::uint32_t waveSize, ScratchForm form) {
    std::vector<std::uint32_t> code{0x7e040f00, 0x7e060f01, 0xd5430006, 0x0409ff03, Width};
    const auto vop2 = [&](std::uint32_t opcode, std::uint32_t destination, std::uint32_t source, std::uint32_t vector) {
        code.push_back(opcode | (destination << 17u) | (vector << 9u) | source);
    };
    const auto scratch = [&](std::uint32_t opcode, std::uint32_t offset, std::uint32_t data, std::uint32_t address = 0) {
        code.push_back(0xe0000000u | (opcode << 18u) | offset);
        code.push_back((WaveOffsetSgpr << 24u) | (3u << 16u) | (data << 8u) | address);
    };
    const bool wideStride = waveSize == 64u && form != ScratchForm::NarrowStride;
    code.insert(code.end(), {0xbe8c0300, 0xbe8d0301, 0xbe8e03c1, 0xbe8f03ff, wideStride ? 0x31e16000u : 0x31c16000u});
    if (form == ScratchForm::Unswizzled) code.push_back(0xbe8d0380);
    if (form == ScratchForm::ComputedOffset) code.insert(code.end(), {0x80000000u | (WaveOffsetSgpr << 16u) | (0x90u << 8u) | WaveOffsetSgpr});
    vop2(0x34000000, 8, 0x82, 6);
    for (std::uint32_t word = 0; word < 4; ++word) vop2(0x4a000000, 10 + word, 0x80 + word, 8);
    vop2(0x36000000, 5, 0x87, 6);
    vop2(0x34000000, 5, 0x82, 5);
    vop2(0x4a000000, 5, 0xd0, 5);
    constexpr std::uint32_t offen = 0x1000;
    if (form == ScratchForm::Atomic) scratch(0x32, 16, 10);
    scratch(0x1e, 16, 10);
    scratch(0x1c, 64 | offen, 6, 5);
    scratch(0x18, 100, 6);
    scratch(0x0e, 16, 20);
    scratch(0x0c, 64 | offen, 24, 5);
    scratch(0x08, 100, 25);
    code.push_back(0xbf8c3f70);
    for (std::uint32_t word = 0; word < 6; ++word) {
        code.push_back(0xe0702000 | (word * 4u));
        code.push_back(0x80010006 | ((20u + word) << 8u));
    }
    code.insert(code.end(), {0x7e0e02f2, 0xf800180f, 0x07070707, 0xbf810000});
    return code;
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t stride, std::uint32_t count) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), count, 0x01016facu};
}

constexpr std::array<std::array<float, 4>, 3> Triangles{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}
}};

void Draw(AgcDriver::VulkanDevice& device, std::uint32_t waveSize, ScratchForm form = ScratchForm::Supported) {
    const auto& triangles = Triangles;
    const auto pixelCode = PixelCode(waveSize, form);
    Pixels.fill(std::byte{0});
    Results.fill(Sentinel);
    GuestRing.fill(Sentinel);
    const auto target = device.Target();

    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto vertexBuffer = BufferDescriptor(triangles.data(), 16u, static_cast<std::uint32_t>(triangles.size()));
    std::copy(vertexBuffer.begin(), vertexBuffer.end(), vertexUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {waveSize, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertex.useCache = false;
    const auto vertexResult = ShaderRecompiler::Recompile(vertex);
    const auto vertexPush = static_cast<std::uint32_t>(vertexResult.pushConstants.size());

    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.wave32 = waveSize == 32u;
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    pixel.posX = true;
    pixel.posY = true;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    pixel.scratchOffsetSgpr = WaveOffsetSgpr;
    pixel.scratchLaneDwords = LaneDwords;
    std::vector<std::uint32_t> pixelUserData(UserSgprs, 0u);
    const auto ring = reinterpret_cast<std::uintptr_t>(GuestRing.data());
    pixelUserData[0] = static_cast<std::uint32_t>(ring);
    pixelUserData[1] = static_cast<std::uint32_t>((ring >> 32u) & 0xffffu) | 0x80000000u;
    const auto results = BufferDescriptor(Results.data(), ResultWords * 4u, Width * Height);
    std::copy(results.begin(), results.end(), pixelUserData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(pixelCode.data()), std::as_bytes(std::span(pixelCode))}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(pixelCode.data()), pixelCode, 0, {}},
        {waveSize, 0, pixelUserData, std::nullopt, pixel, std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    fragment.useCache = false;
    const auto pixelResult = ShaderRecompiler::Recompile(fragment);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertexResult, 0},
        {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)}
    }};

    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, waveSize, waveSize, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, Pixels.size(), 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {Width, Height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(Height), static_cast<float>(Width), -static_cast<float>(Height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {Width, Height}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    state.blendConstants = {};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(triangles.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
    device.WaitIdle();
}

void Check(std::uint32_t waveSize) {
    const auto what = "pixel scratch wave" + std::to_string(waveSize);
    for (std::uint32_t pixel = 0; pixel < Width * Height; ++pixel) {
        for (std::uint32_t channel = 0; channel < 4; ++channel) {
            Require(Pixels[pixel * 4u + channel] == std::byte{255}, what + ": missing color at pixel " + std::to_string(pixel));
        }
        const std::array<std::uint32_t, ResultWords> expected{pixel * 4u, pixel * 4u + 1u, pixel * 4u + 2u, pixel * 4u + 3u, pixel, pixel & 0xffu, Sentinel, Sentinel};
        for (std::uint32_t word = 0; word < ResultWords; ++word) {
            const auto actual = Results[pixel * ResultWords + word];
            Require(actual == expected[word], what + ": pixel " + std::to_string(pixel) + " word " + std::to_string(word) + " expected " + std::to_string(expected[word]) + " got " + std::to_string(actual));
        }
    }
}

void CheckRejected(AgcDriver::VulkanDevice& device, ScratchForm form, const std::string& reason) {
    std::string message;
    try {
        Draw(device, 64u, form);
    } catch (const std::exception& error) {
        message = error.what();
    }
    Require(message.find(reason) != std::string::npos, "expected a rejection with \"" + reason + "\", got \"" + message + "\"");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (device->Target().subgroupSize < 32u) {
            std::printf("skipped, subgroup size %u cannot hold a wave32\n", device->Target().subgroupSize);
            return VulkanTestSkipped;
        }
        for (const auto waveSize : {64u, 32u}) {
            std::fprintf(stderr, "pixel scratch wave%u\n", waveSize);
            for (std::uint32_t pass = 0; pass < 3; ++pass) {
                Draw(*device, waveSize);
                Check(waveSize);
            }
        }
        CheckRejected(*device, ScratchForm::NarrowStride, "index stride 32 is below the wave size");
        CheckRejected(*device, ScratchForm::ComputedOffset, "SOFFSET is computed from the wave offset");
        CheckRejected(*device, ScratchForm::Atomic, "is not a raw load or store");
        CheckRejected(*device, ScratchForm::Unswizzled, "the V# is not swizzled");
        std::puts("pixel scratch tests passed: 6 draws, 12288 pixels, 73728 scratch results, 4 rejections");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
