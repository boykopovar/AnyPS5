#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <bit>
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
constexpr std::uint32_t LastProvokingVertex = 1u << 19u;
constexpr std::uint32_t PassThroughInput = 0x420u;
constexpr std::uint32_t FlatInput = 0x400u;
constexpr std::uint32_t OneClipDistance = (1u << 22u) | 1u;
constexpr std::uint32_t TriangleList = 4u;
constexpr std::uint32_t TriangleFan = 5u;
constexpr std::uint32_t TriangleStrip = 6u;
constexpr auto StripRefusal = "last provoking vertex with explicit per-vertex triangle-strip interpolation is unsupported";

using Image = std::array<std::byte, Width * Height * 4u>;
alignas(256) Image Pixels{};
alignas(64) volatile std::uint32_t EndOfPipe = 0;
alignas(256) std::array<std::uint32_t, 5> IndirectRecord{};

alignas(256) constexpr std::array<std::uint32_t, 12> VertexCode{
    0xe0382000, 0x80020005, 0xe0382010, 0x80020405, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xf800020f, 0x07060504, 0xf800021f, 0x07060504, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 14> ClipVertexCode{
    0xe0382000, 0x80020005, 0xe0382010, 0x80020405, 0xbf8c3f70, 0xf80000cf, 0x03020100, 0xf80008d1, 0x01010101, 0xf800020f, 0x07060504, 0xf800021f, 0x07060504, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 7> FirstVertexPixelCode{
    0xc8120002, 0xc8160102, 0xc81a0202, 0xc81e0302, 0xf800180f, 0x07060504, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 7> FirstVertexAndFlatPixelCode{
    0xc8120002, 0xc8160102, 0xc81a0402, 0xc81e0502, 0xf800180f, 0x07060504, 0xbf810000,
};

struct Vertex {
    std::array<float, 4> position;
    std::array<float, 4> color;
};

alignas(256) constexpr std::array<Vertex, 4> Vertices{{
    {{-0.9f, -0.8f, 0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
    {{-0.1f, -0.8f, 0.5f, 1.0f}, {0.0f, 1.0f, 0.0f, 1.0f}},
    {{-0.5f, 0.8f, 0.5f, 1.0f}, {0.0f, 0.0f, 1.0f, 1.0f}},
    {{0.3f, 0.8f, 0.5f, 1.0f}, {1.0f, 1.0f, 0.0f, 1.0f}},
}};
alignas(256) constexpr std::array<std::uint16_t, 3> ReversedIndices{2, 0, 1};

struct RegisteredShader {
    Shader shader{};
    ShaderUserData userData{};
};
RegisteredShader VertexShader{};
RegisteredShader ClipVertexShader{};
RegisteredShader FirstVertexPixelShader{};
RegisteredShader FirstVertexAndFlatPixelShader{};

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
    bool flat;
    bool last;
    Source source;
    std::array<unsigned, 4> expected;
    const char* refusal = nullptr;
    bool clip = false;
};

void Submit(const Case& item) {
    const auto address = [](const void* pointer) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)); };
    const auto color = address(Pixels.data());
    const auto vertex = address(item.clip ? ClipVertexCode.data() : VertexCode.data());
    const auto pixel = address(item.flat ? FirstVertexAndFlatPixelCode.data() : FirstVertexPixelCode.data());
    const auto extent = (Height << 16u) | Width;
    const auto half = std::bit_cast<std::uint32_t>(32.0f);
    const auto one = std::bit_cast<std::uint32_t>(1.0f);
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> context{
        {0x2d5, 0x2000}, {0x1b6, item.flat ? 2u : 1u}, {0x1b3, 2}, {0x1b4, 2}, {0x191, PassThroughInput}, {0x192, FlatInput | 1u},
        {0x207, item.clip ? OneClipDistance : 0u}, {0x200, 0}, {0x203, 0x800}, {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
        {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa}, {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
        {0x206, 0x43f}, {0x204, 0x80000}, {0x205, 0x240u | (item.last ? LastProvokingVertex : 0u)},
        {0x8e, 0xf}, {0x8f, 0xf}, {0x202, 0xcc0010}, {0x1c4, 0}, {0x1c5, 9}, {0x1c3, item.clip ? 0x44u : 4u}, {0x31c, 0x28028},
        {0x31b, 0}, {0x31d, 0}, {0x3b0, ((Height - 1u) << 14u) | (Width - 1u)}, {0x3b8, 0x9000000}, {0x1e0, 0}, {0xc, 0}, {0xd, extent},
        {0x81, 0x80000000}, {0x82, extent}, {0x90, 0x80000000}, {0x91, extent}, {0x94, 0x80000000}, {0x95, extent},
        {0x318, static_cast<std::uint32_t>(color >> 8u)}, {0x390, static_cast<std::uint32_t>(color >> 40u)},
        {0x10f, half}, {0x110, half}, {0x111, half}, {0x112, half}, {0x113, one}, {0x114, 0}, {0xb4, 0}, {0xb5, one},
    };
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

constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 5> Inside{{{12, 32}, {16, 32}, {20, 32}, {16, 28}, {16, 36}}};

std::string Run(const Case& item) {
    Pixels.fill(std::byte{0});
    EndOfPipe = 0;
    const auto what = std::string(item.name) + ", " + (item.last ? "last" : "first") + " provoking vertex";
    try {
        Submit(item);
    } catch (const std::exception& error) {
        if (item.refusal != nullptr && std::string(error.what()).find(item.refusal) != std::string::npos) return {};
        return what + ": " + error.what();
    }
    if (item.refusal != nullptr) return what + ": the draw was not refused with \"" + item.refusal + "\"";
    if (EndOfPipe != 1u) return what + ": the end-of-pipe label was not written";
    for (const auto& [x, y] : Inside) {
        for (std::uint32_t channel = 0; channel < 4u; ++channel) {
            const auto expected = item.clip && y < Height / 2u ? 0u : item.expected[channel];
            if (Channel(x, y, channel) != expected) return what + ": pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") channel " + std::to_string(channel) + " is " + std::to_string(Channel(x, y, channel)) + ", expected " + std::to_string(expected);
        }
    }
    if (Channel(48, 48, 3) != 0u) return what + ": the draw wrote outside its triangle";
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
        bool strips = false;
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            if (device->Target().fragmentShaderBarycentricEnabled) {
                std::puts("skipped, the device keeps native per-vertex inputs");
                return VulkanTestSkipped;
            }
            const bool patches = device->Target().tessellation.has_value();
            if (!device->ProvokingVertexLast() && !patches) {
                std::puts("skipped, the device has neither the last provoking vertex mode nor tessellation shaders");
                return VulkanTestSkipped;
            }
            if (!device->GeometryLimits().has_value() && !patches) {
                std::puts("skipped, the device has neither geometry nor tessellation shaders");
                return VulkanTestSkipped;
            }
            strips = device->ProvokingVertexLast() && device->GeometryLimits().has_value();
        }
        Register(VertexShader, VertexCode.data(), sizeof(VertexCode), 2);
        Register(ClipVertexShader, ClipVertexCode.data(), sizeof(ClipVertexCode), 2);
        Register(FirstVertexPixelShader, FirstVertexPixelCode.data(), sizeof(FirstVertexPixelCode), 1);
        Register(FirstVertexAndFlatPixelShader, FirstVertexAndFlatPixelCode.data(), sizeof(FirstVertexAndFlatPixelCode), 1);
        constexpr std::array<unsigned, 4> Red{255u, 0u, 0u, 255u};
        constexpr std::array<unsigned, 4> Blue{0u, 0u, 255u, 255u};
        constexpr std::array<unsigned, 4> RedThenFlatRed{255u, 0u, 255u, 0u};
        constexpr std::array<unsigned, 4> RedThenFlatBlue{255u, 0u, 0u, 0u};
        std::vector<Case> cases;
        for (const bool last : {false, true, false, true}) {
            cases.push_back({"a pass-through input read only at P0", TriangleList, 3u, false, last, Source::Auto, Red});
            cases.push_back({"a pass-through input read only at P0, indexed from vertex 2", TriangleList, 3u, false, last, Source::Indexed, Blue});
            cases.push_back({"a pass-through input read only at P0 beside a flat input", TriangleList, 3u, true, last, Source::Auto, last ? RedThenFlatBlue : RedThenFlatRed});
            cases.push_back({"a pass-through input read only at P0, drawn through DRAW_INDIRECT", TriangleList, 3u, false, last, Source::Indirect, Red});
            cases.push_back({"a pass-through input read only at P0, clipped by the vertex shader's clip distance", TriangleList, 3u, false, last, Source::Auto, Red, nullptr, true});
        }
        if (strips) cases.push_back({"a triangle fan with a pass-through input read only at P0", TriangleFan, 3u, false, true, Source::Auto, Red});
        if (strips) cases.push_back({"a triangle strip with a pass-through input read only at P0", TriangleStrip, 3u, false, true, Source::Auto, {}, StripRefusal});
        for (const auto& item : cases) {
            if (const auto error = Run(item); !error.empty()) throw std::runtime_error(error);
            std::printf("passed: %s, %s provoking vertex%s\n", item.name, item.last ? "last" : "first", item.refusal != nullptr ? ", refused by name" : "");
        }
        try {
            AgcDriverShutdown_nid_postfix();
        } catch (const std::exception& error) {
            if (!strips || std::string(error.what()).find(StripRefusal) == std::string::npos) throw;
        }
        std::puts("a pass-through input read only at P0 is the first vertex's in both provoking vertex modes");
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
