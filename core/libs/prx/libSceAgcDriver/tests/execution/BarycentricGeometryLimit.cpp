#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 64;
constexpr std::uint32_t SetContextReg = 0x69u;
constexpr std::uint32_t SetShReg = 0x76u;
constexpr std::uint32_t SetUconfigReg = 0x79u;
constexpr std::uint32_t Inputs = 17u;
constexpr std::uint32_t TriangleList = 4u;
constexpr std::uint32_t TriangleFan = 5u;
constexpr std::uint32_t TriangleStrip = 6u;
constexpr auto LimitRefusal = "exceeds the geometry stage's device limits";

using Image = std::array<std::byte, Width * Height * 4u>;
alignas(256) Image Pixels{};
alignas(64) volatile std::uint32_t EndOfPipe = 0;
alignas(256) std::array<std::uint32_t, 5> IndirectRecord{};

alignas(256) constexpr auto VertexCode = [] {
    std::array<std::uint32_t, 7 + 2 * Inputs + 1> code{0xe0382000, 0x80020005, 0xe0382010, 0x80020405, 0xbf8c3f70, 0xf80008cf, 0x03020100};
    std::size_t at = 7;
    for (std::uint32_t input = 0; input < Inputs; ++input) {
        code[at++] = 0xf800020fu | input << 4u;
        code[at++] = 0x07060504u | input % 4u;
    }
    code[at++] = 0xbf810000;
    return code;
}();

alignas(256) constexpr auto PixelCode = [] {
    std::array<std::uint32_t, 2 + 4 * Inputs + 4> code{0x7e080280, 0x7e0e02f2};
    std::size_t at = 2;
    for (std::uint32_t input = 0; input < Inputs; ++input) {
        code[at++] = 0x100808f0u;
        code[at++] = 0xc8180000u | input << 10u;
        code[at++] = 0xc8190001u | input << 10u;
        code[at++] = 0x06080906u;
    }
    code[at++] = 0x100808f0u;
    code[at++] = 0xf800180f;
    code[at++] = 0x07010004;
    code[at++] = 0xbf810000;
    return code;
}();

struct Vertex {
    std::array<float, 4> position;
    std::array<float, 4> color;
};

alignas(256) constexpr std::array<Vertex, 4> Vertices{{
    {{-0.9f, -0.8f, 0.5f, 1.0f}, {0.9f, 0.1f, 0.2f, 0.0f}},
    {{-0.1f, -0.8f, 0.5f, 1.0f}, {0.1f, 0.8f, 0.3f, 0.5f}},
    {{-0.5f, 0.8f, 0.5f, 1.0f}, {0.3f, 0.2f, 0.9f, 0.7f}},
    {{0.3f, 0.8f, 0.5f, 1.0f}, {0.6f, 0.4f, 0.0f, 0.9f}},
}};
alignas(256) constexpr std::array<std::uint16_t, 3> ReversedIndices{2, 0, 1};

struct RegisteredShader {
    Shader shader{};
    ShaderUserData userData{};
};
RegisteredShader VertexShader{};
RegisteredShader PixelShader{};

void Register(RegisteredShader& registered, const void* code, std::uint32_t bytes, std::uint8_t type) {
    registered.shader.file_header = 0x34333231u;
    registered.shader.version = 0x18u;
    registered.shader.user_data = &registered.userData;
    registered.shader.code = code;
    registered.shader.header_size = sizeof(RegisteredShader);
    registered.shader.shader_size = bytes;
    registered.shader.type = type;
    AgcDriverRegisterShader_nid_postfix(&registered.shader);
}

void SetRegister(std::vector<std::uint32_t>& words, std::uint32_t opcode, std::uint32_t offset, std::uint32_t value) {
    words.insert(words.end(), {0xc0010000u | (opcode << 8u), offset, value});
}

enum class Source { Auto, Indexed, Indirect };

struct Case {
    const char* name;
    std::uint32_t primitive;
    std::uint32_t vertices;
    Source source;
    std::array<std::uint32_t, 3> corners;
    const char* refusal = nullptr;
};

void Submit(const Case& item) {
    const auto address = [](const void* pointer) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)); };
    const auto color = address(Pixels.data());
    const auto vertex = address(VertexCode.data());
    const auto pixel = address(PixelCode.data());
    const auto extent = (Height << 16u) | Width;
    const auto half = std::bit_cast<std::uint32_t>(32.0f);
    const auto one = std::bit_cast<std::uint32_t>(1.0f);
    std::vector<std::pair<std::uint32_t, std::uint32_t>> context{
        {0x2d5, 0x2000}, {0x1b6, Inputs}, {0x1b3, 2}, {0x1b4, 2},
        {0x207, 0}, {0x200, 0}, {0x203, 0x800}, {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
        {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa}, {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
        {0x206, 0x43f}, {0x204, 0x80000}, {0x205, 0x240},
        {0x8e, 0xf}, {0x8f, 0xf}, {0x202, 0xcc0010}, {0x1c4, 0}, {0x1c5, 9}, {0x1c3, 4}, {0x31c, 0x28028},
        {0x31b, 0}, {0x31d, 0}, {0x3b0, ((Height - 1u) << 14u) | (Width - 1u)}, {0x3b8, 0x9000000}, {0x1e0, 0}, {0xc, 0}, {0xd, extent},
        {0x81, 0x80000000}, {0x82, extent}, {0x90, 0x80000000}, {0x91, extent}, {0x94, 0x80000000}, {0x95, extent},
        {0x318, static_cast<std::uint32_t>(color >> 8u)}, {0x390, static_cast<std::uint32_t>(color >> 40u)},
        {0x10f, half}, {0x110, half}, {0x111, half}, {0x112, half}, {0x113, one}, {0x114, 0}, {0xb4, 0}, {0xb5, one},
    };
    for (std::uint32_t input = 0; input < Inputs; ++input) context.emplace_back(0x191u + input, input);
    std::vector<std::uint32_t> words;
    for (const auto& [offset, value] : context) SetRegister(words, SetContextReg, offset, value);
    SetRegister(words, SetUconfigReg, 0x242, item.primitive);
    SetRegister(words, SetShReg, 0x008, static_cast<std::uint32_t>(pixel >> 8u));
    SetRegister(words, SetShReg, 0x009, static_cast<std::uint32_t>(pixel >> 40u));
    SetRegister(words, SetShReg, 0x00b, 0u);
    SetRegister(words, SetShReg, 0x0c8, static_cast<std::uint32_t>(vertex >> 8u));
    SetRegister(words, SetShReg, 0x0c9, static_cast<std::uint32_t>(vertex >> 40u));
    SetRegister(words, SetShReg, 0x08b, 4u << 1u);
    const auto data = address(Vertices.data());
    const std::array<std::uint32_t, 4> descriptor{static_cast<std::uint32_t>(data), static_cast<std::uint32_t>((data >> 32u) & 0xffffu) | (static_cast<std::uint32_t>(sizeof(Vertex)) << 16u), static_cast<std::uint32_t>(Vertices.size()), 0x01016facu};
    for (std::uint32_t i = 0; i < descriptor.size(); ++i) SetRegister(words, SetShReg, 0x08c + i, descriptor[i]);
    if (item.source == Source::Indirect) {
        IndirectRecord = {item.vertices, 1u, 0u, 0u, 0u};
        const auto record = address(IndirectRecord.data());
        words.insert(words.end(), {0xc0021100u, 1u, static_cast<std::uint32_t>(record), static_cast<std::uint32_t>(record >> 32u)});
        words.insert(words.end(), {0xc0032400u, 0u, 0u, 0u, 2u});
    } else if (item.source == Source::Indexed) {
        const auto indices = address(ReversedIndices.data());
        words.insert(words.end(), {0xc0002a00u, 0u});
        words.insert(words.end(), {0xc0042700u, item.vertices, static_cast<std::uint32_t>(indices), static_cast<std::uint32_t>(indices >> 32u), item.vertices, 0u});
    } else {
        words.insert(words.end(), {0xc0012d00u, item.vertices, 2u});
    }
    const auto label = address(const_cast<const std::uint32_t*>(&EndOfPipe));
    words.insert(words.end(), {0xc0064900u, 0x514u, (1u << 29u) | (2u << 24u), static_cast<std::uint32_t>(label), static_cast<std::uint32_t>(label >> 32u), 1u, 0u, 0u});
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "the DCB submission failed");
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(color, Pixels.size());
}

unsigned Channel(std::uint32_t x, std::uint32_t y, std::uint32_t channel) {
    return std::to_integer<unsigned>(Pixels[(y * Width + x) * 4u + channel]);
}

std::array<double, 3> Weights(const std::array<std::uint32_t, 3>& corners, double x, double y) {
    std::array<std::array<double, 2>, 3> window{};
    for (std::size_t i = 0; i < window.size(); ++i) window[i] = {(Vertices[corners[i]].position[0] + 1.0) * Width / 2.0, (Vertices[corners[i]].position[1] + 1.0) * Height / 2.0};
    const auto edge = [&](std::size_t a, std::size_t b) { return (window[b][0] - window[a][0]) * (y - window[a][1]) - (window[b][1] - window[a][1]) * (x - window[a][0]); };
    const auto area = (window[1][0] - window[0][0]) * (window[2][1] - window[0][1]) - (window[1][1] - window[0][1]) * (window[2][0] - window[0][0]);
    return {edge(1, 2) / area, edge(2, 0) / area, edge(0, 1) / area};
}

std::string Check(const Case& item, const std::array<std::uint32_t, 3>& corners, bool weightChannels) {
    std::uint32_t checked = 0;
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto weights = Weights(corners, x + 0.5, y + 0.5);
            if (std::ranges::any_of(weights, [](double weight) { return weight < 0.05; })) continue;
            double sum = 0.0;
            for (std::uint32_t input = 0; input < Inputs; ++input) {
                sum *= 0.5;
                for (std::size_t i = 0; i < corners.size(); ++i) sum += weights[i] * Vertices[corners[i]].color[input % 4u];
            }
            const std::array<double, 4> expected{sum * 0.5, weights[1], weights[2], 1.0};
            for (std::uint32_t channel = 0; channel < expected.size(); ++channel) {
                if (!weightChannels && (channel == 1u || channel == 2u)) continue;
                if (std::abs(Channel(x, y, channel) - expected[channel] * 255.0) > 3.0) return std::string(item.name) + ": pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") channel " + std::to_string(channel) + " is " + std::to_string(Channel(x, y, channel)) + ", expected " + std::to_string(expected[channel] * 255.0);
            }
            ++checked;
        }
    }
    return checked > 200u ? std::string{} : std::string(item.name) + ": only " + std::to_string(checked) + " pixels were checked";
}

std::string Run(const Case& item) {
    Pixels.fill(std::byte{0});
    EndOfPipe = 0;
    try {
        Submit(item);
    } catch (const std::exception& error) {
        if (item.refusal != nullptr && std::string(error.what()).find(item.refusal) != std::string::npos) return {};
        return std::string(item.name) + ": " + error.what();
    }
    if (item.refusal != nullptr) return std::string(item.name) + ": the draw was not refused with \"" + item.refusal + "\"";
    if (EndOfPipe != 1u) return std::string(item.name) + ": the end-of-pipe label was not written";
    if (auto error = Check(item, item.corners, true); !error.empty()) return error;
    if (item.vertices == 4u) return Check(item, {1u, 3u, 2u}, false);
    if (Channel(48, 48, 3) != 0u) return std::string(item.name) + ": the draw wrote outside its triangle";
    return {};
}

}

int main() {
#ifdef _WIN32
    if (_putenv_s("APS5_NO_FRAGMENT_SHADER_BARYCENTRIC", "1") != 0) return 1;
#else
    if (setenv("APS5_NO_FRAGMENT_SHADER_BARYCENTRIC", "1", 1) != 0) return 1;
#endif
    try {
        bool narrow = false;
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            if (device->Target().fragmentShaderBarycentricEnabled) {
                std::puts("skipped, the device keeps native per-vertex inputs");
                return VulkanTestSkipped;
            }
            const auto geometry = device->GeometryLimits();
            const auto& tessellation = device->Target().tessellation;
            narrow = geometry && geometry->maxGeometryInputComponents < 4u * Inputs + 8u;
            const bool patches = tessellation && std::min({tessellation->maxControlPerVertexInputComponents, tessellation->maxControlPerVertexOutputComponents, tessellation->maxEvaluationInputComponents}) >= 4u * Inputs + 8u;
            if ((!geometry || narrow) && !patches) {
                std::puts("skipped, neither the geometry nor the tessellation stages of the device take 17 inputs");
                return VulkanTestSkipped;
            }
            std::printf("geometry input components: %u\n", geometry ? geometry->maxGeometryInputComponents : 0u);
        }
        Register(VertexShader, VertexCode.data(), sizeof(VertexCode), 2);
        Register(PixelShader, PixelCode.data(), sizeof(PixelCode), 1);
        std::vector<Case> cases;
        for (std::uint32_t repeat = 0; repeat < 2u; ++repeat) {
            cases.push_back({"a triangle list", TriangleList, 3u, Source::Auto, {0u, 1u, 2u}});
            cases.push_back({"an indexed triangle list", TriangleList, 3u, Source::Indexed, {2u, 0u, 1u}});
            cases.push_back({"a triangle list drawn through DRAW_INDIRECT", TriangleList, 3u, Source::Indirect, {0u, 1u, 2u}});
            cases.push_back({"a triangle strip", TriangleStrip, 4u, Source::Auto, {0u, 1u, 2u}});
            cases.push_back({"a triangle strip drawn through DRAW_INDIRECT", TriangleStrip, 4u, Source::Indirect, {0u, 1u, 2u}});
        }
        if (narrow) cases.push_back({"a triangle fan", TriangleFan, 3u, Source::Auto, {0u, 1u, 2u}, LimitRefusal});
        for (const auto& item : cases) {
            if (const auto error = Run(item); !error.empty()) throw std::runtime_error(error);
            std::printf("passed: %s%s\n", item.name, item.refusal != nullptr ? ", refused by name" : "");
        }
        try {
            AgcDriverShutdown_nid_postfix();
        } catch (const std::exception& error) {
            if (!narrow || std::string(error.what()).find(LimitRefusal) == std::string::npos) throw;
        }
        std::printf("raw I/J beside %u interpolated inputs drew through the %s\n", Inputs, narrow ? "tessellation stages, as the geometry stage does not fit the device" : "generated stages");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try {
            AgcDriverShutdown_nid_postfix();
        } catch (const std::exception& failure) {
            std::cerr << "shutdown: " << failure.what() << '\n';
        }
        return 1;
    }
}
