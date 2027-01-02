#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 64;
constexpr std::uint32_t InputWords = 16;
constexpr std::uint32_t Width = 32;
constexpr std::uint32_t Levels = 4;
constexpr std::uint32_t Format16UNorm = 7;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t Format8888UNorm = 56;
constexpr std::uint32_t Type1D = 8;
constexpr std::uint32_t Type1DArray = 12;
constexpr std::uint32_t PackedOffsets = 0x0039053eu;
constexpr int OffsetU = -2;
constexpr std::uint32_t Wrap = 0;
constexpr std::uint32_t Edge = 2;
constexpr std::uint32_t Border = 6;
constexpr std::uint32_t TargetHeight = 2;

alignas(256) std::array<std::uint32_t, Threads * InputWords> Input{};
alignas(256) std::array<float, Threads> Output{};
alignas(4096) std::array<std::uint8_t, 65536> Texels{};
alignas(256) std::array<std::byte, Threads * TargetHeight * 4> Pixels{};

constexpr std::array<std::uint32_t, 18> ComputeCode(std::uint32_t image, bool offsets) {
    return {
        0x34020086, 0xe0381000, 0x80000201, 0xe0381010, 0x80000601, 0xe0381020, 0x80000a01, 0xbf8c3f70,
        offsets ? 0x7e0402ffu : 0xbf800000u, offsets ? PackedOffsets : 0xbf800000u, image, 0x00821402,
        0xbf8c3f70, 0x34020082, 0xe0701000, 0x80011401, 0xbf810000, 0xbf810000,
    };
}

constexpr std::array<std::uint32_t, 20> PixelCode(std::uint32_t image, bool offsets) {
    const auto body = ComputeCode(image, offsets);
    std::array<std::uint32_t, 20> code{};
    code[0] = 0x7e000f00;
    for (std::uint32_t index = 0; index < 16u; ++index) code[index + 1u] = body[index];
    code[17] = 0xf800180f;
    code[18] = 0x14141414;
    code[19] = 0xbf810000;
    return code;
}

alignas(256) constexpr auto SampleC = ComputeCode(0xf0a00110, false);
alignas(256) constexpr auto SampleCLz = ComputeCode(0xf0bc0110, false);
alignas(256) constexpr auto SampleCL = ComputeCode(0xf0b00110, false);
alignas(256) constexpr auto SampleCB = ComputeCode(0xf0b40110, false);
alignas(256) constexpr auto SampleCD = ComputeCode(0xf0a80110, false);
alignas(256) constexpr auto SampleCCl = ComputeCode(0xf0a40110, false);
alignas(256) constexpr auto SampleCO = ComputeCode(0xf0e00110, true);
alignas(256) constexpr auto SampleCLzO = ComputeCode(0xf0fc0110, true);
alignas(256) constexpr auto SampleCLO = ComputeCode(0xf0f00110, true);
alignas(256) constexpr auto SampleCBO = ComputeCode(0xf0f40110, true);
alignas(256) constexpr auto SampleCDO = ComputeCode(0xf0e80110, true);
alignas(256) constexpr auto GatherCLz = ComputeCode(0xf13c0110, false);
alignas(256) constexpr auto PixelSampleC = PixelCode(0xf0a00110, false);
alignas(256) constexpr auto PixelSampleCLz = PixelCode(0xf0bc0110, false);
alignas(256) constexpr auto PixelSampleCLzO = PixelCode(0xf0fc0110, true);
alignas(256) constexpr auto PixelSampleCL = PixelCode(0xf0b00110, false);
alignas(256) constexpr auto PixelSampleCD = PixelCode(0xf0a80110, false);

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};
constexpr std::array<std::array<float, 4>, 3> Triangle{{{-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}}};

struct Operation {
    std::string_view name;
    std::span<const std::uint32_t> code;
    bool pixel = false;
    bool offset = false;
    bool bias = false;
    bool gradients = false;
    bool lod = false;
    bool clamp = false;
};

struct Variant {
    Operation operation;
    std::uint32_t format = Format16UNorm;
    std::uint32_t levels = 1;
    std::uint32_t address = Wrap;
    bool linear = false;
    std::uint32_t type = Type1D;
    std::uint32_t extent = 0;
};

std::string Name(const Variant& variant) {
    return std::string(variant.operation.pixel ? "pixel shader " : "") + std::string(variant.operation.name) + " 3d on a 1D texture, format " + std::to_string(variant.format) + ", address mode " + std::to_string(variant.address) + (variant.linear ? ", bilinear" : ", point");
}

std::array<std::uint32_t, 8> LineDescriptor(const Variant& variant) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Texels.data()));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (variant.format << 20u) | (((Width - 1u) & 3u) << 30u),
        ((Width - 1u) >> 2u) | (variant.extent << 14u),
        0xfacu | ((variant.levels - 1u) << 16u) | (variant.type << 28u),
        variant.extent,
        (variant.levels - 1u) << 4u,
        0u,
        0u,
    };
}

std::array<std::uint32_t, 4> SamplerDescriptor(const Variant& variant) {
    constexpr std::uint32_t CompareLess = 1;
    constexpr std::uint32_t BorderWhite = 2;
    const std::uint32_t filter = variant.linear ? 1u : 0u;
    return {variant.address | (CompareLess << 12u), 0xfffu << 12u, (filter << 20u) | (filter << 22u) | (1u << 26u), (variant.address == Border ? BorderWhite : 0u) << 30u};
}

std::uint32_t Code(std::uint32_t level, std::uint32_t x) {
    return 1u + (x * 5u + level * 3u) % 8u;
}

float Stored(std::uint32_t code) {
    return static_cast<float>(code * 6553u) / 65535.0f;
}

void FillTexels(const Variant& variant) {
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(LineDescriptor(variant)));
    Require(geometry.guestBytes <= Texels.size(), "image volume compare on a line: the texture does not fit the texel storage");
    Texels.fill(0u);
    for (std::uint32_t level = 0; level < variant.levels; ++level) {
        for (std::uint32_t x = 0; x < (Width >> level); ++x) {
            const auto code = Code(level, x);
            auto* texel = &Texels[geometry.GuestLayerOffset(0) + geometry.mips.at(level).tiledOffset + x * (variant.format == Format16UNorm ? 2u : 4u)];
            if (variant.format == Format16UNorm) {
                const auto value = static_cast<std::uint16_t>(code * 6553u);
                std::memcpy(texel, &value, sizeof(value));
            } else {
                const float value = Stored(code);
                std::memcpy(texel, &value, sizeof(value));
            }
        }
    }
}

std::uint32_t LevelOf(std::uint32_t tid, const Variant& variant) {
    return variant.operation.lod || variant.operation.gradients ? (tid / 3u) % variant.levels : 0u;
}

int TexelOf(std::uint32_t tid, std::uint32_t width) {
    return static_cast<int>((tid * 7u) % (width + 12u)) - 6;
}

bool Between(std::uint32_t tid, const Variant& variant) {
    return variant.linear && tid % 2u == 1u;
}

float ReferenceOf(std::uint32_t tid) {
    return (static_cast<float>(tid % 9u) + 0.5f) * 6553.0f / 65535.0f;
}

void FillInput(const Variant& variant) {
    constexpr std::array<float, 8> others{0.0f, 0.5f, 1.0f, 1.5f, -0.25f, 3.0f, 7.0f, -64.0f};
    constexpr std::array<float, 4> steep{8.0f, 0.5f, 2.0f, 0.0f};
    const auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value); };
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        auto* row = Input.data() + tid * InputWords;
        std::fill_n(row, InputWords, 0u);
        const auto level = LevelOf(tid, variant);
        const auto width = Width >> level;
        const auto& operation = variant.operation;
        std::uint32_t cursor = operation.offset ? 1u : 0u;
        if (operation.bias) row[cursor++] = 0u;
        row[cursor++] = bits(ReferenceOf(tid));
        if (operation.gradients) {
            const float gradient = static_cast<float>(1u << level) / static_cast<float>(Width);
            for (const float value : {gradient, steep[tid % 4u], steep[(tid + 1u) % 4u], tid % 2u == 0u ? 0.0f : gradient, steep[(tid + 2u) % 4u], steep[(tid + 3u) % 4u]}) row[cursor++] = bits(value);
        }
        const float center = Between(tid, variant) ? 1.0f : 0.5f;
        row[cursor++] = bits((static_cast<float>(TexelOf(tid, width)) + center) / static_cast<float>(width));
        row[cursor++] = bits(others[tid % others.size()]);
        row[cursor++] = bits(others[(tid / 8u) % others.size()]);
        if (operation.lod) row[cursor++] = bits(static_cast<float>(level));
        if (operation.clamp) row[cursor++] = 0u;
    }
}

float Compared(std::uint32_t tid, const Variant& variant, int x) {
    const auto level = LevelOf(tid, variant);
    const auto width = static_cast<int>(Width >> level);
    float texel = 1.0f;
    if (variant.address == Wrap) {
        texel = Stored(Code(level, static_cast<std::uint32_t>(((x % width) + width) % width)));
    } else if (variant.address == Edge) {
        texel = Stored(Code(level, static_cast<std::uint32_t>(std::clamp(x, 0, width - 1))));
    } else if (x >= 0 && x < width) {
        texel = Stored(Code(level, static_cast<std::uint32_t>(x)));
    }
    return ReferenceOf(tid) < texel ? 1.0f : 0.0f;
}

float Expected(std::uint32_t tid, const Variant& variant) {
    const int x = TexelOf(tid, Width >> LevelOf(tid, variant)) + (variant.operation.offset ? OffsetU : 0);
    return Between(tid, variant) ? 0.5f * (Compared(tid, variant, x) + Compared(tid, variant, x + 1)) : Compared(tid, variant, x);
}

std::vector<std::uint32_t> UserData(const Variant& variant) {
    std::vector<std::uint32_t> userData(20, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(sizeof(Input)));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    const auto texture = LineDescriptor(variant);
    const auto sampler = SamplerDescriptor(variant);
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 16);
    return userData;
}

ShaderRecompiler::RecompileResult Compile(AgcDriver::VulkanDevice& device, const Variant& variant) {
    const auto& code = variant.operation.code;
    const auto userData = UserData(variant);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void Draw(AgcDriver::VulkanDevice& device, const Variant& variant) {
    const auto target = device.Target();
    const auto address = reinterpret_cast<std::uintptr_t>(Triangle.data());
    const std::vector<std::uint32_t> vertexUserData{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (16u << 16u), static_cast<std::uint32_t>(Triangle.size()), 0x01016facu};
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertexRequest{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {32, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertexRequest.useCache = false;
    const auto vertex = ShaderRecompiler::Recompile(vertexRequest);
    const auto vertexPush = static_cast<std::uint32_t>(vertex.pushConstants.size());
    ShaderRecompiler::ShaderPixelStageInfo pixelInfo{};
    pixelInfo.wave32 = true;
    pixelInfo.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX);
    pixelInfo.posX = true;
    pixelInfo.targetOutputMode[0] = 9u;
    pixelInfo.targetExportMapping.fill(0xe4u);
    const auto& code = variant.operation.code;
    const auto userData = UserData(variant);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    ShaderRecompiler::RecompileRequest pixelRequest{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, std::nullopt, pixelInfo, std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    pixelRequest.useCache = false;
    const auto pixel = ShaderRecompiler::Recompile(pixelRequest);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{{ShaderStage::Vertex, &vertex, 0u}, {ShaderStage::Fragment, &pixel, PixelPushOffset(vertexPush, target)}}};
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 32u, 32u, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {Threads, TargetHeight}, VK_FORMAT_R8G8B8A8_UNORM, Pixels.size(), 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {Threads, TargetHeight};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0.0f, static_cast<float>(TargetHeight), static_cast<float>(Threads), -static_cast<float>(TargetHeight), 0.0f, 1.0f};
    state.scissor = {{0, 0}, {Threads, TargetHeight}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15u;
    state.blends = {state.blend};
    const AgcDriver::Pm4::DrawParameters draw{0u, static_cast<std::uint32_t>(Triangle.size()), 0u, 1u, 0u, false};
    device.Draw(state, draw, shaders);
}

void Run(AgcDriver::VulkanDevice& device, const Variant& variant) {
    FillTexels(variant);
    FillInput(variant);
    Output.fill(-1.0f);
    if (variant.operation.pixel) {
        Draw(device, variant);
    } else {
        device.Dispatch(Compile(device, variant), 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(variant.operation.code.data()));
    }
    device.WaitIdle();
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const float expected = Expected(tid, variant);
        Require(std::fabs(Output[tid] - expected) < 1.0f / 128.0f, Name(variant) + ": thread " + std::to_string(tid) + " is " + std::to_string(Output[tid]) + ", expected " + std::to_string(expected));
    }
}

void RequireRefused(AgcDriver::VulkanDevice& device, const Variant& variant, std::string_view reason) {
    FillInput(variant);
    try {
        static_cast<void>(Compile(device, variant));
    } catch (const std::exception& error) {
        Require(std::string_view(error.what()).find(reason) != std::string_view::npos, Name(variant) + " was refused for another reason: " + error.what());
        return;
    }
    throw std::runtime_error(Name(variant) + ", T# type " + std::to_string(variant.type) + ", was accepted");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const std::array<Operation, 11> operations{{
            {"image_sample_c", SampleC},
            {"image_sample_c_lz", SampleCLz},
            {"image_sample_c_l", SampleCL, false, false, false, false, true},
            {"image_sample_c_b", SampleCB, false, false, true},
            {"image_sample_c_d", SampleCD, false, false, false, true},
            {"image_sample_c_cl", SampleCCl, false, false, false, false, false, true},
            {"image_sample_c_o", SampleCO, false, true},
            {"image_sample_c_lz_o", SampleCLzO, false, true},
            {"image_sample_c_l_o", SampleCLO, false, true, false, false, true},
            {"image_sample_c_b_o", SampleCBO, false, true, true},
            {"image_sample_c_d_o", SampleCDO, false, true, false, true},
        }};
        const std::array<Operation, 5> pixelOperations{{
            {"image_sample_c", PixelSampleC, true},
            {"image_sample_c_lz", PixelSampleCLz, true},
            {"image_sample_c_lz_o", PixelSampleCLzO, true, true},
            {"image_sample_c_l", PixelSampleCL, true, false, false, false, true},
            {"image_sample_c_d", PixelSampleCD, true, false, false, true},
        }};
        const auto run = [&](const Operation& operation) {
            const std::uint32_t levels = operation.lod || operation.gradients ? Levels : 1u;
            for (const auto address : {Wrap, Edge, Border}) {
                for (const bool linear : {false, true}) {
                    const auto format = linear == (address == Edge) ? Format16UNorm : Format32Float;
                    Run(*device, {operation, format, levels, address, linear, Type1D, address == Edge ? 3u : 0u});
                }
            }
        };
        for (const auto& operation : operations) run(operation);
        for (const auto& operation : pixelOperations) run(operation);
        RequireRefused(*device, {operations[1], Format8888UNorm}, "incompatible with the static runtime image interface");
        RequireRefused(*device, {operations[1], Format16UNorm, 1u, Wrap, false, Type1DArray}, "incompatible with the static runtime image interface");
        RequireRefused(*device, {{"image_gather4_c_lz", GatherCLz}}, "incompatible with the static runtime image interface");
        std::puts("image volume compare on line tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
