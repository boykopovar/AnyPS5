#include <spirv/unified1/spirv.hpp>
#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderInputState.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace ShaderRecompiler;
using AgcDriver::Graphics::Require;

constexpr std::uint32_t Extent = 16;
constexpr std::uint32_t RowWords = 64;
constexpr std::uint32_t Words = Extent * RowWords;
constexpr std::uint32_t Background = 0x40302010u;
alignas(256) std::array<std::uint32_t, Words> pixels{};
constexpr std::array<std::array<float, 4>, 3> positions{{{-1, -1, 0, 1}, {3, -1, 0, 1}, {-1, 3, 0, 1}}};
constexpr std::array<std::uint32_t, 6> vertexCode{0xe0382000u, 0x80000005u, 0xbf8c3f70u, 0xf80008cfu, 0x03020100u, 0xbf810000u};
constexpr std::uint32_t One = 0x3f800000u;
constexpr std::uint32_t Half = 0x3f000000u;
constexpr std::uint32_t Zero = 0u;
alignas(256) constexpr std::array<std::array<std::uint32_t, 4>, Extent> inputs{{
    {0x7fa56789u, One, Half, Half},
    {0xffa56789u, One, 0xffc12345u, Zero},
    {One, 0x7fc00001u, 0x7f800000u, 0xff800000u},
    {0x7f800000u, Zero, One, Zero},
    {Half, One, Half, Zero},
    {One, One, Zero, Zero},
    {0xbf800000u, One, 0x7f800001u, One},
    {0x7f800000u, One, 0xff800000u, One},
    {0x7fffffffu, One, 0xffffffffu, Zero},
    {0xffffffffu, One, 0x7fffffffu, Zero},
    {0x7f800001u, One, 0xff800001u, Zero},
    {0xff800001u, One, 0x7f800001u, Zero},
    {0x7fc00000u, One, 0xffc00000u, Zero},
    {0xffc00000u, One, 0x7fc00000u, Zero},
    {0x7fbfffffu, One, 0xffbfffffu, Zero},
    {0xffbfffffu, One, 0x7fbfffffu, Zero},
}};
constexpr std::array<bool, Extent> redIsNan{true, true, true, true, false, false, false, false, true, true, true, true, true, true, true, true};

struct Target {
    const char* name;
    VkFormat format;
    std::uint32_t texelWords;
    bool normalized;
    bool blends;
};

constexpr std::array<Target, 5> targets{{
    {"R8G8B8A8_UNORM", VK_FORMAT_R8G8B8A8_UNORM, 1, true, true},
    {"R8G8B8A8_SRGB", VK_FORMAT_R8G8B8A8_SRGB, 1, true, true},
    {"R8G8B8A8_SNORM", VK_FORMAT_R8G8B8A8_SNORM, 1, true, false},
    {"A2B10G10R10_UNORM", VK_FORMAT_A2B10G10R10_UNORM_PACK32, 1, true, true},
    {"R32G32B32A32_SFLOAT", VK_FORMAT_R32G32B32A32_SFLOAT, 4, false, false},
}};

std::size_t NanTests(std::span<const std::uint32_t> words) {
    std::uint32_t infinity = 0;
    std::size_t tests = 0;
    for (std::size_t offset = 5; offset < words.size(); offset += words[offset] >> spv::WordCountShift) {
        const auto opcode = words[offset] & spv::OpCodeMask;
        if (opcode == spv::OpConstant && words[offset + 3] == 0x7f800000u) infinity = words[offset + 2];
        if (opcode == spv::OpUGreaterThan && infinity != 0u && words[offset + 4] == infinity) ++tests;
    }
    return tests;
}

void Check(AgcDriver::VulkanDevice& device, const RecompileResult& vertex, const Target& target, bool packed, bool blend) {
    const auto where = std::string(target.name) + (packed ? ", packed halves" : ", 32-bit words") + (blend ? ", blended" : "");
    const auto vertexPush = static_cast<std::uint32_t>(vertex.pushConstants.size());
    const auto address = reinterpret_cast<std::uintptr_t>(inputs.data());
    const std::array<std::uint32_t, 4> descriptor{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), sizeof(inputs), 0x31016facu};
    std::vector<std::uint32_t> code{0x7e000f00u, 0x34020084u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u, 0x10000b04u, 0x06020f06u};
    if (packed) code.insert(code.end(), {0x5e040300u, 0xf8001c0fu, 0x00000202u, 0xbf810000u});
    else code.insert(code.end(), {0xf800180fu, 0x01000100u, 0xbf810000u});
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0, 32, 32, {}, {}};
    state.color = {reinterpret_cast<std::uintptr_t>(pixels.data()), {Extent, Extent}, target.format, sizeof(pixels), 0xe4u};
    state.color.elementBytes = target.texelWords * 4u;
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {Extent, Extent};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(Extent), static_cast<float>(Extent), -static_cast<float>(Extent), 0, 1};
    state.scissor = {{0, 0}, {Extent, Extent}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    if (blend) {
        state.blend.blendEnable = VK_TRUE;
        state.blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        state.blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        state.blend.colorBlendOp = VK_BLEND_OP_ADD;
        state.blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        state.blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        state.blend.alphaBlendOp = VK_BLEND_OP_MAX;
    }
    state.blends = {state.blend};
    const AgcDriver::Registers registers{{0x1b6, 0x8000}, {0x1b3, 0x100u}, {0x1b4, 0x100u}, {0x203, 0}, {0x1c5, packed ? 0x4u : 0x9u}};
    const auto exact = AgcDriver::Graphics::DecodePixelStageInfo(registers, AgcDriver::Graphics::ExportMappings(state));
    auto marked = exact;
    AgcDriver::Graphics::MarkNormalizedExports(state, marked);
    Require(marked.targetExportPacking[0] == (target.normalized ? ColorExportPacking::Normalized : ColorExportPacking::None), where + ": the export was " + (target.normalized ? "not " : "") + "marked as normalized");
    const AgcDriver::Pm4::DrawParameters draw{0, 3, 0, 1, 0, false};
    const auto render = [&](const ShaderPixelStageInfo& pixel, std::size_t& tests) {
        RecompileRequest request{{ShaderStage::Fragment, 0x30000, code, 0, {}}, {32, 0, descriptor, {}, pixel, {}, {}}, device.Target(), PixelPushLayout(vertexPush, device.Target())};
        request.useCache = false;
        request.context.floatMode = ShaderFloatMode{0xf0u, true, false, false};
        const auto fragment = Recompile(request);
        tests = NanTests(fragment.spirv.Words());
        const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{{ShaderStage::Vertex, &vertex, 0}, {ShaderStage::Fragment, &fragment, PixelPushOffset(vertexPush, device.Target())}}};
        pixels.fill(Background);
        device.Draw(state, draw, shaders);
        device.WaitIdle();
        return pixels;
    };
    std::size_t exactTests = 0;
    std::size_t markedTests = 0;
    const auto expected = render(exact, exactTests);
    const auto got = render(marked, markedTests);
    Require(exactTests != 0u, where + ": the exact shader has no NaN repair to drop");
    if (target.normalized) Require(markedTests < exactTests, where + ": the shader kept all " + std::to_string(exactTests) + " NaN tests");
    else Require(markedTests == exactTests, where + ": the shader lost NaN tests a float target shows");
    for (std::uint32_t i = 0; i < Words; ++i) {
        if (got[i] == expected[i]) continue;
        char text[96];
        std::snprintf(text, sizeof(text), ": word %u is 0x%08x, 0x%08x with every repair", i, got[i], expected[i]);
        throw std::runtime_error(where + text);
    }
    for (std::uint32_t x = 0; x < Extent; ++x) {
        const auto red = got[x * target.texelWords];
        const std::uint32_t redBits = target.format == VK_FORMAT_A2B10G10R10_UNORM_PACK32 ? 0x3ffu : 0xffu;
        if (target.normalized && !blend && redIsNan[x]) Require((red & redBits) == (got[0] & redBits), where + ": the NaN of column " + std::to_string(x) + " gives another red value than the NaN of column 0");
        if (target.normalized && !blend && target.format != VK_FORMAT_R8G8B8A8_SNORM) Require(((red & redBits) == 0u) == (redIsNan[x] || x == 6u), where + ": column " + std::to_string(x) + " has the wrong red value");
        if (!target.normalized && !packed && x < 3u) {
            constexpr std::array<std::uint32_t, 3> payloads{0x7fa56789u, 0xffa56789u, 0x7fc00001u};
            char text[96];
            std::snprintf(text, sizeof(text), ": red of column %u is 0x%08x, expected 0x%08x", x, red, payloads[x]);
            Require(red == payloads[x], where + text);
        }
    }
}

void Run(AgcDriver::VulkanDevice& device) {
    const auto address = reinterpret_cast<std::uintptr_t>(positions.data());
    const std::array<std::uint32_t, 4> users{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u) | (16u << 16u), 3, 0x01016facu};
    const RecompileRequest vertexRequest{{ShaderStage::Vertex, 0x10000, vertexCode, 0, {}}, {32, 0, users, {}, {}, ShaderVertexStageInfo{}, {}}, device.Target(), {0, 0, 0, 128}};
    const auto vertex = Recompile(vertexRequest);
    for (const auto& target : targets) {
        for (const bool packed : {false, true}) {
            Check(device, vertex, target, packed, false);
            if (target.blends) Check(device, vertex, target, packed, true);
        }
    }
}

}

int main() {
    try {
        auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Run(*device);
        std::cout << "normalized NaN export tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
