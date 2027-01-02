#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 64;
constexpr std::uint32_t Layers = 2;
constexpr std::size_t LayerBytes = 65536;
constexpr std::size_t SurfaceBytes = LayerBytes * Layers;
constexpr std::uint32_t RenderTargetArrayAttrib3 = (Layers - 1u) | (0x1bu << 14u) | (1u << 24u) | (1u << 27u);
constexpr std::uint32_t LayerExport = (1u << 18u) | (1u << 21u);
constexpr std::uint32_t AncillaryInput = 1u << 13u;
constexpr std::uint32_t FirstValueRegister = 12;
constexpr std::uint32_t MaxValues = 16;
constexpr std::uint32_t TextureSide = 4;
constexpr std::array<std::uint32_t, 4> Sampler{2u | (2u << 3u) | (2u << 6u), 0u, 0u, 0u};
constexpr std::uint32_t NoLocation = ShaderRecompiler::BarycentricEmulationLayout::NoLocation;

struct Vertex {
    std::array<float, 4> position;
    std::array<float, 3> color;
    std::uint32_t layer;
};

alignas(256) std::array<std::uint8_t, 4096> Texels{};
alignas(256) constexpr std::array<Vertex, 6> Vertices{{
    {{-0.9f, -0.8f, 0, 1}, {1, 1, 1}, 1}, {{-0.1f, -0.8f, 0, 1}, {1, 1, 1}, 1}, {{-0.5f, 0.8f, 0, 1}, {1, 1, 1}, 1},
    {{0.1f, -0.8f, 0, 1}, {1, 1, 1}, 1}, {{0.9f, -0.8f, 0, 1}, {1, 1, 1}, 1}, {{0.5f, 0.8f, 0, 1}, {1, 1, 1}, 1}
}};
alignas(256) constexpr std::array<std::uint32_t, 8> Records{3u, 1u, 0u, 0u, 6u, 1u, 0u, 0u};

struct GeometryDescriptors {
    std::array<std::uint32_t, 4> vertices;
    std::array<std::uint32_t, 4> sampler;
    std::array<std::uint32_t, 8> texture;
};

alignas(64) GeometryDescriptors Descriptors{};

alignas(256) constexpr std::array<std::uint32_t, 121> GeometryCode{
    0xf4080604, 0xfa000010, 0xf40c0404, 0xfa000020, 0xf4080204, 0xfa000000, 0xbf8cc07f, 0x8f6a9003,
    0x94fe6ac1, 0xbf88000b, 0xd7650006, 0x000100c1, 0xd7660006, 0x00020cc1, 0x93ebff03, 0x00040018,
    0xd7460006, 0x04190c6b, 0x340c0c82, 0xd8340000, 0x00000506, 0xbf8cc07f, 0xbefe04c1, 0xbf8a0000,
    0x938dff02, 0x00090016, 0x9382ff03, 0x00040018, 0x938cff03, 0x00080008, 0xd7650009, 0x000100c1,
    0xd7660009, 0x000212c1, 0xd746000a, 0x04250c02, 0x7da8120c, 0xbf880036, 0x361600ff, 0x0000ffff,
    0x2c180090, 0x361a02ff, 0x0000ffff, 0xd8d80000, 0x0b00000b, 0xd8d80000, 0x0c00000c, 0xd8d80000,
    0x0d00000d, 0xbf8cc07f, 0xe0382000, 0x8002100b, 0xe0382010, 0x8002140b, 0xe0382000, 0x8002180c,
    0xe0382010, 0x80021c0c, 0xe0382000, 0x8002200d, 0xe0382010, 0x8002240d, 0x161c1483, 0x161e14ff,
    0x00000060, 0xbf8c3f70, 0x7e7802f0, 0x7e7a02f0, 0xf09c0f08, 0x00c4403c, 0xbf8c3f70, 0x06242540,
    0x06343540, 0x06444540, 0xdb7c0400, 0x0000100f, 0xdb7c0410, 0x0000140f, 0xdb7c0420, 0x0000180f,
    0xdb7c0430, 0x00001c0f, 0xdb7c0440, 0x0000200f, 0xdb7c0450, 0x0000240f, 0x4a501c81, 0x4a521c82,
    0x3450508a, 0x34525294, 0xd772002a, 0x04a6510e, 0xbf8cc07f, 0xbefe04c1, 0xbf8a0000, 0x930e830d,
    0xbf078002, 0xbf850003, 0x8f0f8c0d, 0x887c0f0e, 0xbf900009, 0x7da8140d, 0xbf880002, 0xf8000941,
    0x0000002a, 0xbefe04c1, 0x7da8140e, 0xbf88000c, 0x34561485, 0xdbfc0400, 0x2c00002b, 0xdbfc0410,
    0x3000002b, 0xbf8cc07f, 0xf80000cf, 0x2f2e2d2c, 0xf80008d4, 0x00330000, 0xf800020f, 0x33323130,
    0xbf810000,
};

using PixelProgram = std::array<std::uint32_t, 64>;
alignas(256) std::array<PixelProgram, MaxValues + 1u> PixelPrograms{};

struct Header {
    Shader shader{};
    ShaderUserData users{};
};

alignas(8) Header GeometryHeader{};
alignas(8) std::array<Header, MaxValues + 1u> PixelHeaders{};

struct Observed {
    bool lowerLimit = false;
    bool lowered = false;
    bool pixelSpills = false;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> locations;
};

Observed Seen;

std::uint64_t Address(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

std::size_t WritePixelProgram(PixelProgram& program, std::uint32_t values) {
    std::vector<std::uint32_t> code{0xc8120002u, 0x2c020090u, 0x7e020d01u, 0x100202f0u, 0x7e0402f0u, 0x7e0602f0u, 0xf09c0f08u, 0x00400802u, 0xbf8c3f70u};
    for (std::uint32_t value = 0; value < values; ++value) code.push_back(0x06101000u | (FirstValueRegister + value));
    code.insert(code.end(), {0x06141504u, 0x7e120301u, 0xf800180fu, 0x0b0a0908u, 0xbf810000u});
    std::copy(code.begin(), code.end(), program.begin());
    return code.size();
}

void Register(Header& header, const std::uint32_t* code, std::size_t bytes, std::uint8_t type) {
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18u;
    header.shader.header_size = sizeof(header);
    header.shader.shader_size = static_cast<std::uint32_t>(bytes);
    header.shader.code = code;
    header.shader.type = type;
    header.shader.user_data = &header.users;
    AgcDriverRegisterShader_nid_postfix(&header.shader);
}

void Write(std::vector<std::uint32_t>& commands, std::uint32_t opcode, std::uint32_t offset, std::uint32_t value) {
    commands.insert(commands.end(), {0xc0010000u | (opcode << 8u), offset, value});
}

std::array<std::uint32_t, 8> TextureDescriptor() {
    const auto texels = Address(Texels.data());
    return {
        static_cast<std::uint32_t>(texels >> 8u),
        static_cast<std::uint32_t>((texels >> 40u) & 0xffu) | (56u << 20u) | (((TextureSide - 1u) & 3u) << 30u),
        ((TextureSide - 1u) >> 2u) | ((TextureSide - 1u) << 14u),
        0xfacu | (9u << 28u), 0u, 0u, 0u, 0u
    };
}

std::vector<std::uint32_t> PixelUserData(std::uint32_t values) {
    const auto texture = TextureDescriptor();
    std::vector<std::uint32_t> words(texture.begin(), texture.end());
    words.insert(words.end(), Sampler.begin(), Sampler.end());
    for (std::uint32_t value = 0; value < values; ++value) words.push_back(std::bit_cast<std::uint32_t>(1.0f / 64.0f));
    return words;
}

std::byte* AllocateSurface() {
#ifdef _WIN32
    auto* block = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(SurfaceBytes, LayerBytes));
    Require(block != nullptr, "cannot allocate the two-layer color array");
    GuestArena::GuestArenaCommit_nid_postfix(block, SurfaceBytes, PAGE_READWRITE, SurfaceBytes);
#else
    void* raw = mmap(nullptr, SurfaceBytes + LayerBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (raw == MAP_FAILED) throw std::runtime_error("cannot map the two-layer color array");
    auto* block = reinterpret_cast<std::byte*>((reinterpret_cast<std::uintptr_t>(raw) + LayerBytes - 1u) & ~static_cast<std::uintptr_t>(LayerBytes - 1u));
    if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, SurfaceBytes);
#endif
    std::fill_n(block, SurfaceBytes, std::byte{0});
    GuestAllocations::Mutation().Add(block, SurfaceBytes, true, true, true);
    return block;
}

std::vector<std::byte> Draw(std::uint32_t values) {
    const auto color = Address(AllocateSurface());
    const auto geometry = Address(GeometryCode.data());
    const auto pixel = Address(PixelPrograms[values].data());
    const auto table = Address(&Descriptors);
    const auto records = Address(Records.data());
    const auto pixelWords = PixelUserData(values);
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> context{
        {0x2d5, 0x20}, {0x1ff, 12}, {0x2ce, 3}, {0x29b, 2}, {0x2ab, 4}, {0x260, 0},
        {0x1b6, 1}, {0x191, 0x400}, {0x1b3, AncillaryInput}, {0x1b4, AncillaryInput}, {0x207, LayerExport}, {0x200, 0}, {0x203, 0x800},
        {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
        {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa},
        {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
        {0x206, 0x43f}, {0x204, 0x80000}, {0x205, 0x240},
        {0x8e, 0xf}, {0x8f, 0xf}, {0x202, 0xcc0010},
        {0x1c4, 0}, {0x1c5, 9}, {0x1c3, 4}, {0x31c, 0x28028},
        {0x31b, (Layers - 1u) << 13u}, {0x31d, 0}, {0x3b0, ((Height - 1u) << 14u) | (Width - 1u)},
        {0x3b8, RenderTargetArrayAttrib3}, {0x1e0, 0}, {0xc, 0}, {0xd, (Height << 16u) | Width},
        {0x81, 0x80000000}, {0x82, (Height << 16u) | Width},
        {0x90, 0x80000000}, {0x91, (Height << 16u) | Width},
        {0x94, 0x80000000}, {0x95, (Height << 16u) | Width},
        {0x318, static_cast<std::uint32_t>(color >> 8u)}, {0x390, static_cast<std::uint32_t>(color >> 40u)},
        {0x10f, std::bit_cast<std::uint32_t>(32.0f)}, {0x110, std::bit_cast<std::uint32_t>(32.0f)},
        {0x111, std::bit_cast<std::uint32_t>(32.0f)}, {0x112, std::bit_cast<std::uint32_t>(32.0f)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0},
        {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)}
    };
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> shaders{
        {0xc8, static_cast<std::uint32_t>(geometry >> 8u)}, {0xc9, static_cast<std::uint32_t>(geometry >> 40u)},
        {0x8a, 0x600c0000u}, {0x8b, (8u << 19u) | (3u << 16u) | (2u << 1u)},
        {0x8c, static_cast<std::uint32_t>(table)}, {0x8d, static_cast<std::uint32_t>(table >> 32u)},
        {0x8, static_cast<std::uint32_t>(pixel >> 8u)}, {0x9, static_cast<std::uint32_t>(pixel >> 40u)}, {0xb, static_cast<std::uint32_t>(pixelWords.size()) << 1u}
    };
    std::vector<std::uint32_t> commands;
    Write(commands, 0x79, 0x242, 4);
    Write(commands, 0x79, 0x25b, (12u << 9u) | 4u);
    for (const auto& [offset, value] : context) Write(commands, 0x69, offset, value);
    for (const auto& [offset, value] : shaders) Write(commands, 0x76, offset, value);
    for (std::uint32_t word = 0; word < pixelWords.size(); ++word) Write(commands, 0x76, 0xc + word, pixelWords[word]);
    commands.insert(commands.end(), {0xc0021100u, 1u, static_cast<std::uint32_t>(records), static_cast<std::uint32_t>(records >> 32u)});
    commands.insert(commands.end(), {0xc0082c00u, 0u, 0x280u, 0x280u, 0x280u, 2u, 0u, 0u, 16u, 2u});
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "the mesh submission failed");
    AgcDriverWaitIdle_nid_postfix();
    std::vector<std::byte> pixels(SurfaceBytes);
    AgcDriver::GuestMemory::Read(color, pixels);
    return pixels;
}

void ObserveRecord(const AgcDriver::VulkanDevice& device, const AgcDriver::Graphics::State& graphics, std::span<const AgcDriver::Graphics::CompiledShader> stages, std::uint32_t record) {
    Require(stages.size() == 2u && stages[0].stage == ShaderStage::Mesh && stages[1].stage == ShaderStage::Fragment && stages[0].program != nullptr && stages[1].program != nullptr, "the draw is not one mesh stage and one pixel stage");
    Seen.locations.emplace_back(stages[0].program->meshLayerLocation, stages[1].program->meshLayerLocation);
    if (record != 0u) return;
    Seen.pixelSpills = std::ranges::any_of(stages[1].program->bindings, [](const ShaderRecompiler::DescriptorBinding& binding) { return binding.role == ShaderRecompiler::DescriptorRole::ShaderData; });
    if (!Seen.lowerLimit) return;
    for (std::uint32_t limit = 32u; limit != 0u && !Seen.lowered; --limit) {
        AgcDriver::VulkanDevice::ClampDescriptorLimitsForTest(0u, 0u, limit);
        Seen.lowered = !device.DrawDescriptorsFit(graphics, stages);
    }
}

void CheckPixels(std::span<const std::byte> pixels, const std::string& what) {
    std::size_t covered = 0;
    for (std::size_t at = 0; at < pixels.size(); at += 4u) {
        if (pixels[at + 3u] == std::byte{0}) continue;
        Require(at >= LayerBytes, what + ": the draw wrote layer 0");
        const auto value = std::to_integer<unsigned>(pixels[at + 1u]);
        Require(value == 127u || value == 128u, what + ": the pixel program read Layer 1 as " + std::to_string(value) + "/255, expected 127 or 128");
        ++covered;
    }
    Require(covered > 1024u, what + ": the two triangles cover " + std::to_string(covered) + " pixels");
}

std::string Location(std::uint32_t location) {
    return location == NoLocation ? "none" : std::to_string(location);
}

void CheckLocations(const std::string& what) {
    Require(Seen.locations.size() == 2u, what + ": " + std::to_string(Seen.locations.size()) + " records were drawn, expected 2");
    for (std::size_t record = 0; record < Seen.locations.size(); ++record) {
        const auto [mesh, pixel] = Seen.locations[record];
        Require(pixel != NoLocation && pixel != 0u, what + ": the pixel program takes Layer at location " + Location(pixel) + ", expected one behind its parameter at location 0");
        Require(mesh == pixel, what + ": record " + std::to_string(record) + " was drawn with a mesh program that passes Layer at location " + Location(mesh) + " and a pixel program that reads it at location " + Location(pixel));
    }
}

std::pair<std::uint32_t, std::vector<std::byte>> DrawThatSpills() {
    for (std::uint32_t values = 0; values <= MaxValues; ++values) {
        Seen = {};
        auto pixels = Draw(values);
        CheckLocations("within the limits");
        CheckPixels(pixels, "within the limits");
        if (Seen.pixelSpills) return {values, std::move(pixels)};
    }
    throw std::runtime_error("no pixel program spilled its shader data into a buffer");
}

}

int main() {
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            if (!TargetHasCapability(device->Target(), spv::CapabilityMeshShadingEXT)) {
                std::puts("skipped, the device has no VK_EXT_mesh_shader");
                return VulkanTestSkipped;
            }
            if (device->DeviceName().starts_with("llvmpipe")) {
                std::puts("skipped, the device has no mesh shader compiler that handles these programs (llvmpipe)");
                return VulkanTestSkipped;
            }
        }
        Texels.fill(0x40u);
        const auto vertices = Address(Vertices.data());
        Descriptors.sampler = Sampler;
        Descriptors.texture = TextureDescriptor();
        Descriptors.vertices = {static_cast<std::uint32_t>(vertices), static_cast<std::uint32_t>(vertices >> 32u) | (32u << 16u), static_cast<std::uint32_t>(Vertices.size()), 0x01016facu};
        Register(GeometryHeader, GeometryCode.data(), sizeof(GeometryCode), 2);
        for (std::uint32_t values = 0; values <= MaxValues; ++values) Register(PixelHeaders[values], PixelPrograms[values].data(), WritePixelProgram(PixelPrograms[values], values) * sizeof(std::uint32_t), 1);
        AgcDriver::DriverDetail::Driver::SetIndirectRecordHook(ObserveRecord);
        const auto [values, fitting] = DrawThatSpills();
        const auto before = AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
        Seen = {.lowerLimit = true};
        const auto rebuilt = Draw(values);
        const auto after = AgcDriver::DriverDetail::Driver::Get().DrawCacheCounters();
        AgcDriver::DriverDetail::Driver::SetIndirectRecordHook(nullptr);
        Require(Seen.lowered, "no storage buffer limit refused the first record's layout");
        Require(after.recordSelectorRebuilds - before.recordSelectorRebuilds == 1u && after.recordsOverLimit == before.recordsOverLimit, "the second record over the lowered limit was rebuilt " + std::to_string(after.recordSelectorRebuilds - before.recordSelectorRebuilds) + " times and refused " + std::to_string(after.recordsOverLimit - before.recordsOverLimit) + " times, expected one rebuild that fits");
        CheckLocations("rebuilt over the limit");
        CheckPixels(rebuilt, "rebuilt over the limit");
        Require(rebuilt == fitting, "the draw rebuilt over the limit wrote other pixels than the same draw within it");
        AgcDriverShutdown_nid_postfix();
        std::cout << "a mesh draw rebuilt over a descriptor limit passes Layer at the location its pixel program reads (" << values << " pixel values)\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
