#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "Recompiler.hpp"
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
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 48;
constexpr std::size_t SurfaceBytes = 65536;
constexpr std::size_t Alignment = 65536;
constexpr std::uint32_t Color32x4FloatInfo = (14u << 2u) | (7u << 8u);
constexpr std::uint32_t LinearAttrib3 = 0x9000000u;
constexpr std::uint32_t StereoExport = (1u << 21u) | (1u << 24u);
constexpr std::uint32_t StereoControl = 0x04080000u;
constexpr std::uint32_t SetContextReg = 0x69u;
constexpr std::uint32_t SetShReg = 0x76u;
constexpr std::uint32_t SetUconfigReg = 0x79u;
constexpr std::uint32_t DrawIndexAuto = 0x2du;
constexpr std::uint32_t TriangleList = 4u;
constexpr std::uint32_t Constants = 4u;
constexpr float Unwritten = -7.0f;

alignas(64) volatile std::uint32_t EndOfPipe = 0;

alignas(256) constexpr std::array<std::uint32_t, 12> VertexCode{
    0xe0382000, 0x80020005, 0xe0302010, 0x80020405, 0xbf8c3f70, 0xf800020f, 0x03020100, 0xf80000cf, 0x03020100, 0xf80008d8, 0x04000000, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 4> ConstantPixelCode{
    0x7e0e02f2, 0xf800180f, 0x07070707, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 6> BarycentricPixelCode{
    0xc80a0000, 0xc80e0001, 0xc8120002, 0xf800180f, 0x04040302, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 6> EyePixelCode{
    0xd5480007, 0x02050f02, 0x7e0e0d07, 0xf800180f, 0x07070707, 0xbf810000,
};

struct Vertex {
    std::array<float, 4> position;
    float secondX;
};

constexpr std::array<Vertex, 6> Quad{{
    {{-1.0f, -1.0f, 0.5f, 1.0f}, 0.0f}, {{0.0f, -1.0f, 0.5f, 1.0f}, 1.0f}, {{-1.0f, 1.0f, 0.5f, 1.0f}, 0.0f},
    {{0.0f, -1.0f, 0.5f, 1.0f}, 1.0f}, {{0.0f, 1.0f, 0.5f, 1.0f}, 1.0f}, {{-1.0f, 1.0f, 0.5f, 1.0f}, 0.0f},
}};
alignas(256) constexpr std::array<std::array<Vertex, 6>, Constants> Vertices{Quad, Quad, Quad, Quad};

struct RegisteredShader {
    Shader shader;
    ShaderUserData userData;
};
RegisteredShader VertexShader{};
RegisteredShader ConstantPixelShader{};
RegisteredShader BarycentricPixelShader{};
RegisteredShader EyePixelShader{};

const std::vector<std::pair<std::uint32_t, std::uint32_t>> ContextBaseline{
    {0x2d5, 0x2000},
    {0x1b6, 1}, {0x1b3, 2}, {0x1b4, 2}, {0x191, 0},
    {0x200, 0}, {0x203, 0x800},
    {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
    {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa},
    {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
    {0x206, 0x43f}, {0x204, 0x80000},
    {0x8e, 0xf}, {0x8f, 0xf}, {0x202, 0xcc0010},
    {0x1c4, 0}, {0x1c5, 9}, {0x1c3, 4},
    {0x1e0, 0},
    {0xc, 0},
    {0x81, 0x80000000}, {0x90, 0x80000000}, {0x94, 0x80000000},
    {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0}, {0x113, std::bit_cast<std::uint32_t>(1.0f)},
};

std::uint8_t* AllocateWatched() {
#ifdef _WIN32
    auto* block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(SurfaceBytes, Alignment));
    Require(block != nullptr, "cannot allocate the color target");
    GuestArena::GuestArenaCommit_nid_postfix(block, SurfaceBytes, PAGE_READWRITE, SurfaceBytes);
#else
    void* raw = mmap(nullptr, SurfaceBytes + Alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (raw == MAP_FAILED) throw std::runtime_error("cannot map the color target");
    const auto begin = reinterpret_cast<std::uintptr_t>(raw);
    const auto aligned = (begin + Alignment - 1) & ~static_cast<std::uintptr_t>(Alignment - 1);
    if (aligned != begin) munmap(raw, aligned - begin);
    if (aligned + SurfaceBytes != begin + SurfaceBytes + Alignment) munmap(reinterpret_cast<void*>(aligned + SurfaceBytes), begin + Alignment - aligned);
    auto* block = reinterpret_cast<std::uint8_t*>(aligned);
    if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, SurfaceBytes);
#endif
    GuestAllocations::Mutation().Add(block, SurfaceBytes, true, true, true);
    return block;
}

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

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t stride, std::uint32_t count) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), count, 0x01016facu};
}

void SetRegister(std::vector<std::uint32_t>& words, std::uint32_t opcode, std::uint32_t offset, std::uint32_t value) {
    words.push_back(0xc0010000u | (opcode << 8u));
    words.push_back(offset);
    words.push_back(value);
}

std::vector<std::uint32_t> Frame(const std::uint8_t* surface, const RegisteredShader& pixel, const std::array<Vertex, 6>& vertices) {
    const auto colorAddress = reinterpret_cast<std::uintptr_t>(surface);
    const auto vertexAddress = reinterpret_cast<std::uintptr_t>(VertexCode.data());
    const auto pixelAddress = reinterpret_cast<std::uintptr_t>(pixel.shader.code);
    std::vector<std::uint32_t> words;
    for (const auto& [offset, value] : ContextBaseline) SetRegister(words, SetContextReg, offset, value);
    if (&pixel == &EyePixelShader) {
        SetRegister(words, SetContextReg, 0x1b3, 0x2002u);
        SetRegister(words, SetContextReg, 0x1b4, 0x2002u);
    }
    SetRegister(words, SetContextReg, 0x205, 0x240u);
    SetRegister(words, SetContextReg, 0x207, StereoExport);
    SetRegister(words, SetContextReg, 0x210, StereoControl);
    SetRegister(words, SetContextReg, 0x318, static_cast<std::uint32_t>(colorAddress >> 8u));
    SetRegister(words, SetContextReg, 0x390, static_cast<std::uint32_t>(colorAddress >> 40u));
    SetRegister(words, SetContextReg, 0x31b, 0u);
    SetRegister(words, SetContextReg, 0x31c, Color32x4FloatInfo);
    SetRegister(words, SetContextReg, 0x31d, 0u);
    SetRegister(words, SetContextReg, 0x3b0, ((Width - 1u) << 14u) | (Height - 1u));
    SetRegister(words, SetContextReg, 0x3b8, LinearAttrib3);
    const auto extent = (Height << 16u) | Width;
    SetRegister(words, SetContextReg, 0xd, extent);
    SetRegister(words, SetContextReg, 0x82, extent);
    SetRegister(words, SetContextReg, 0x91, extent);
    for (std::uint32_t eye = 0; eye < 2u; ++eye) {
        const auto base = 0x10fu + 6u * eye;
        const std::array<float, 6> viewport{Width / 4.0f, Width / 4.0f + eye * (Width / 2.0f), -(Height / 2.0f), Height / 2.0f, 1.0f, 0.0f};
        for (std::uint32_t i = 0; i < viewport.size(); ++i) SetRegister(words, SetContextReg, base + i, std::bit_cast<std::uint32_t>(viewport[i]));
        SetRegister(words, SetContextReg, 0x94u + 2u * eye, 0x80000000u | (eye * (Width / 2u)));
        SetRegister(words, SetContextReg, 0x95u + 2u * eye, (Height << 16u) | ((eye + 1u) * (Width / 2u)));
    }
    SetRegister(words, SetUconfigReg, 0x242, TriangleList);
    SetRegister(words, SetShReg, 0x008, static_cast<std::uint32_t>(pixelAddress >> 8u));
    SetRegister(words, SetShReg, 0x009, static_cast<std::uint32_t>(pixelAddress >> 40u));
    SetRegister(words, SetShReg, 0x00b, 0u);
    SetRegister(words, SetShReg, 0x0c8, static_cast<std::uint32_t>(vertexAddress >> 8u));
    SetRegister(words, SetShReg, 0x0c9, static_cast<std::uint32_t>(vertexAddress >> 40u));
    SetRegister(words, SetShReg, 0x08b, 4u << 1u);
    const auto descriptor = BufferDescriptor(vertices.data(), sizeof(Vertex), static_cast<std::uint32_t>(vertices.size()));
    for (std::uint32_t i = 0; i < descriptor.size(); ++i) SetRegister(words, SetShReg, 0x08c + i, descriptor[i]);
    words.insert(words.end(), {0xc0000000u | (1u << 16u) | (DrawIndexAuto << 8u), static_cast<std::uint32_t>(vertices.size()), 2u});
    const auto labelAddress = reinterpret_cast<std::uintptr_t>(&EndOfPipe);
    words.insert(words.end(), {0xc0064900u, 0x514u, (1u << 29u) | (2u << 24u), static_cast<std::uint32_t>(labelAddress), static_cast<std::uint32_t>(static_cast<std::uint64_t>(labelAddress) >> 32u), 1u, 0u, 0u});
    return words;
}

void Run(const RegisteredShader& pixel, const std::array<Vertex, 6>& vertices, bool bothEyes, const std::string& what) {
    auto* surface = AllocateWatched();
    std::fill_n(reinterpret_cast<float*>(surface), SurfaceBytes / sizeof(float), Unwritten);
    EndOfPipe = 0;
    auto words = Frame(surface, pixel, vertices);
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, what + ": the DCB submission failed");
    AgcDriverWaitIdle_nid_postfix();
    Require(EndOfPipe == 1u, what + ": the end-of-pipe label was not written");
    std::vector<std::byte> stored(SurfaceBytes);
    AgcDriver::GuestMemory::Read(reinterpret_cast<std::uint64_t>(surface), stored);
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            float value = 0.0f;
            std::memcpy(&value, stored.data() + (y * Width + x) * 16u, sizeof(value));
            const bool expected = x < Width / 4u || (bothEyes && x >= 3u * Width / 4u);
            Require((value != Unwritten) == expected, what + ": texel (" + std::to_string(x) + ", " + std::to_string(y) + ") is " + (expected ? "not " : "") + "written");
            const float shaded = &pixel == &EyePixelShader && x < Width / 2u ? 0.0f : 1.0f;
            if (expected && bothEyes) Require(value == shaded, what + ": texel (" + std::to_string(x) + ", " + std::to_string(y) + ") is " + std::to_string(value) + ", expected " + std::to_string(shaded));
        }
    }
}

}

int main() {
#ifdef _WIN32
    if (_putenv_s("APS5_NO_FRAGMENT_SHADER_BARYCENTRIC", "1") != 0) return 1;
#else
    if (setenv("APS5_NO_FRAGMENT_SHADER_BARYCENTRIC", "1", 1) != 0) return 1;
#endif
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            const auto capabilities = device->Target().supportedCapabilities;
            if (!device->GeometryLimits().has_value() || std::ranges::find(capabilities, spv::CapabilityMultiViewport) == capabilities.end()) {
                std::puts("skipped, the device has no geometryShader or multiViewport");
                return VulkanTestSkipped;
            }
        }
        Register(VertexShader, VertexCode.data(), sizeof(VertexCode), 2);
        Register(ConstantPixelShader, ConstantPixelCode.data(), sizeof(ConstantPixelCode), 1);
        Register(EyePixelShader, EyePixelCode.data(), sizeof(EyePixelCode), 1);
        Register(BarycentricPixelShader, BarycentricPixelCode.data(), sizeof(BarycentricPixelCode), 1);
        for (const auto& vertices : Vertices) Run(ConstantPixelShader, vertices, true, "a stereo draw");
        const auto shaders = ShaderRecompiler::SharedStereoGeometryShaderCount();
        Require(shaders == 1u, "one vertex program drawn with " + std::to_string(Constants) + " sets of constants has " + std::to_string(shaders) + " stereo geometry shaders");
        Run(EyePixelShader, Vertices[0], true, "a stereo draw whose pixel shader reads the eye id");
        Run(BarycentricPixelShader, Vertices[0], false, "a stereo draw whose pixel shader reads emulated barycentrics");
        AgcDriverShutdown_nid_postfix();
        std::puts("stereo draws through the driver reached both eyes with one generated shader, each with its own eye id, and the first eye alone with emulated barycentrics");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
