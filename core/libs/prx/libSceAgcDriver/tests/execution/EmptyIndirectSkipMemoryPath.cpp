#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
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
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using Path = AgcDriver::Graphics::IndirectDrawPath;

constexpr std::uint32_t Width = 192;
constexpr std::uint32_t Height = 128;
constexpr std::uint32_t DistanceVector = 0x00400000u;
constexpr std::uint32_t SetContextReg = 0x69u;
constexpr std::uint32_t SetShReg = 0x76u;
constexpr std::uint32_t SetUconfigReg = 0x79u;

constexpr std::size_t Block = 65536;
constexpr std::size_t PoolBytes = Block;
constexpr std::size_t ColorBytes = Width * Height * 4;
constexpr std::size_t VertexOffset = 0x2000;
constexpr std::size_t RecordOffset = 0x3000;
constexpr std::size_t RecordBytes = 16;
constexpr std::size_t Targets = 4;

std::array<std::byte*, Targets> ColorMemory{};
std::byte* Pool = nullptr;

alignas(256) constexpr std::array<std::uint32_t, 10> VertexCode{
    0xe0382000, 0x80020005, 0xe0382010, 0x80020405, 0xbf8c3f70,
    0xf80000cf, 0x03020100, 0xf80008df, 0x07060504, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 7> PixelCode{
    0x7e0002f2, 0x7e0202f2, 0x7e0402f2, 0x7e0602f2, 0xf800080f, 0x03020100, 0xbf810000,
};

struct Vertex {
    std::array<float, 4> position;
    std::array<float, 4> distances;
};

std::array<Vertex, 3> Vertices{};

constexpr std::array<float, 3> PositionX{-3.0f, 1.0f, 1.0f};
constexpr std::array<float, 3> PositionY{-1.0f, -1.0f, 3.0f};

constexpr std::array<std::array<std::uint32_t, 4>, Targets> Records{{
    {3u, 1u, 0u, 0u},
    {3u, 0u, 0u, 0u},
    {0u, 1u, 0u, 0u},
    {3u, 1u, 0u, 0u},
}};

struct RegisteredShader {
    Shader shader;
    ShaderUserData userData;
};
RegisteredShader VertexShader{};
RegisteredShader PixelShader{};

const std::vector<std::pair<std::uint32_t, std::uint32_t>> ContextBaseline{
    {0x2d5, 0x2000},
    {0x1b6, 0}, {0x200, 0}, {0x203, 0x800},
    {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
    {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa},
    {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
    {0x206, 0x43f}, {0x204, 0x80000}, {0x205, 0x240},
    {0x8e, 0xf}, {0x8f, 0xf}, {0x202, 0xcc0010},
    {0x1c4, 0}, {0x1c5, 9}, {0x1c3, 4}, {0x31c, 0x28028},
    {0x31b, 0}, {0x31d, 0}, {0x3b8, 0x9000000}, {0x1e0, 0},
    {0xc, 0},
    {0x81, 0x80000000}, {0x90, 0x80000000}, {0x94, 0x80000000},
    {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0}, {0x113, std::bit_cast<std::uint32_t>(1.0f)},
};

std::byte* AllocateWatched(std::size_t bytes) {
#ifdef _WIN32
    void* block = GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block);
    GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
    void* raw = mmap(nullptr, bytes + Block, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (raw == MAP_FAILED) throw std::runtime_error("empty indirect skip memory path: cannot map the watched block");
    const auto begin = reinterpret_cast<std::uintptr_t>(raw);
    const auto aligned = (begin + Block - 1) & ~static_cast<std::uintptr_t>(Block - 1);
    if (aligned != begin) munmap(raw, aligned - begin);
    if (aligned + bytes != begin + bytes + Block) munmap(reinterpret_cast<void*>(aligned + bytes), begin + Block - aligned);
    void* block = reinterpret_cast<void*>(aligned);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
#endif
    return static_cast<std::byte*>(block);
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

std::uint32_t Low(std::uintptr_t address) {
    return static_cast<std::uint32_t>(address);
}

std::uint32_t High(std::uintptr_t address) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(address) >> 32u);
}

std::uintptr_t PoolAt(std::size_t offset) {
    return reinterpret_cast<std::uintptr_t>(Pool + offset);
}

void SetRegister(std::vector<std::uint32_t>& words, std::uint32_t opcode, std::uint32_t offset, std::uint32_t value) {
    words.push_back(0xc0010000u | (opcode << 8u));
    words.push_back(offset);
    words.push_back(value);
}

void AppendDraw(std::vector<std::uint32_t>& words, std::size_t target) {
    const auto colorAddress = reinterpret_cast<std::uintptr_t>(ColorMemory[target]);
    const auto vertexAddress = reinterpret_cast<std::uintptr_t>(VertexCode.data());
    const auto pixelAddress = reinterpret_cast<std::uintptr_t>(PixelCode.data());
    for (const auto& [offset, value] : ContextBaseline) SetRegister(words, SetContextReg, offset, value);
    SetRegister(words, SetContextReg, 0x207, DistanceVector);
    SetRegister(words, SetContextReg, 0x318, static_cast<std::uint32_t>(colorAddress >> 8u));
    SetRegister(words, SetContextReg, 0x390, static_cast<std::uint32_t>(static_cast<std::uint64_t>(colorAddress) >> 40u));
    SetRegister(words, SetContextReg, 0x3b0, ((Width - 1u) << 14u) | (Height - 1u));
    SetRegister(words, SetContextReg, 0x10f, std::bit_cast<std::uint32_t>(Width / 2.0f));
    SetRegister(words, SetContextReg, 0x110, std::bit_cast<std::uint32_t>(Width / 2.0f));
    SetRegister(words, SetContextReg, 0x111, std::bit_cast<std::uint32_t>(-(Height / 2.0f)));
    SetRegister(words, SetContextReg, 0x112, std::bit_cast<std::uint32_t>(Height / 2.0f));
    const auto extent = (Height << 16u) | Width;
    SetRegister(words, SetContextReg, 0xd, extent);
    SetRegister(words, SetContextReg, 0x82, extent);
    SetRegister(words, SetContextReg, 0x91, extent);
    SetRegister(words, SetContextReg, 0x95, extent);
    SetRegister(words, SetUconfigReg, 0x242, 4u);
    SetRegister(words, SetShReg, 0x008, static_cast<std::uint32_t>(pixelAddress >> 8u));
    SetRegister(words, SetShReg, 0x009, static_cast<std::uint32_t>(static_cast<std::uint64_t>(pixelAddress) >> 40u));
    SetRegister(words, SetShReg, 0x00b, 0u);
    SetRegister(words, SetShReg, 0x0c8, static_cast<std::uint32_t>(vertexAddress >> 8u));
    SetRegister(words, SetShReg, 0x0c9, static_cast<std::uint32_t>(static_cast<std::uint64_t>(vertexAddress) >> 40u));
    SetRegister(words, SetShReg, 0x08b, 4u << 1u);
    const auto vertices = PoolAt(VertexOffset);
    const std::array<std::uint32_t, 4> descriptor{Low(vertices), (High(vertices) & 0xffffu) | (static_cast<std::uint32_t>(sizeof(Vertex)) << 16u), static_cast<std::uint32_t>(Vertices.size()), 0x01016facu};
    for (std::uint32_t i = 0; i < descriptor.size(); ++i) SetRegister(words, SetShReg, 0x08c + i, descriptor[i]);
    words.insert(words.end(), {0xc0021100u, 1u, Low(PoolAt(0)), High(PoolAt(0))});
    SetRegister(words, SetUconfigReg, 0x24a, 0u);
    words.insert(words.end(), {0xc0032400u, static_cast<std::uint32_t>(RecordOffset + target * RecordBytes), 0u, 0u, 2u});
}

void Submit(std::initializer_list<std::size_t> targets) {
    std::vector<std::uint32_t> words;
    for (const auto target : targets) AppendDraw(words, target);
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "empty indirect skip memory path: the submission failed");
    AgcDriverWaitIdle_nid_postfix();
}

std::size_t WrittenPixels(std::size_t target) {
    std::vector<std::byte> colors(ColorBytes);
    AgcDriver::GuestMemory::Read(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(ColorMemory[target])), colors);
    std::size_t written = 0;
    for (std::uint32_t pixel = 0; pixel < Width * Height; ++pixel) {
        const auto value = std::to_integer<std::uint8_t>(colors[pixel * 4u]);
        Require(value == 0u || value == 255u, "empty indirect skip memory path: pixel " + std::to_string(pixel) + " of target " + std::to_string(target) + " stored " + std::to_string(value));
        written += value == 255u ? 1u : 0u;
    }
    return written;
}

void EmptyIndirectDrawsAfterAMemoryPathReadSkipTheirStages() {
    std::memset(Pool, 0, PoolBytes);
    std::memcpy(Pool + VertexOffset, Vertices.data(), sizeof(Vertex) * Vertices.size());
    for (std::size_t target = 0; target < Targets; ++target) {
        std::memcpy(Pool + RecordOffset + target * RecordBytes, Records[target].data(), RecordBytes);
        std::memset(ColorMemory[target], 0, ColorBytes);
    }
    const auto paths = AgcDriver::Graphics::IndirectDrawCounts();
    Submit({0});
    const auto disabled = AgcDriver::Graphics::IndirectDrawCounts()[static_cast<std::size_t>(Path::Disabled)] - paths[static_cast<std::size_t>(Path::Disabled)];
    Require(disabled == 1 && WrittenPixels(0) == Width * Height, "the first indirect draw did not read its record on the CPU under APS5_NO_GPU_INDIRECT_DRAW and draw its triangle (" + std::to_string(disabled) + " CPU reads, " + std::to_string(WrittenPixels(0)) + " pixels)");
    const auto empty = AgcDriver::Graphics::EmptyIndirectDrawCount();
    Submit({1});
    const auto afterNoInstances = AgcDriver::Graphics::EmptyIndirectDrawCount();
    Require(afterNoInstances - empty == 1, "the first empty indirect draw after a draw whose records the memory-state decision read on the CPU was skipped before its stages " + std::to_string(afterNoInstances - empty) + " times, expected once");
    Require(WrittenPixels(1) == 0, "the indirect draw whose record has no instances wrote " + std::to_string(WrittenPixels(1)) + " pixels, expected none");
    Submit({2});
    const auto afterNoVertices = AgcDriver::Graphics::EmptyIndirectDrawCount();
    Require(afterNoVertices - afterNoInstances == 1, "the second empty indirect draw was skipped before its stages " + std::to_string(afterNoVertices - afterNoInstances) + " times, expected once");
    Require(WrittenPixels(2) == 0, "the indirect draw whose record has no vertices wrote " + std::to_string(WrittenPixels(2)) + " pixels, expected none");
    Submit({3});
    Require(AgcDriver::Graphics::EmptyIndirectDrawCount() == afterNoVertices, "the indirect draw whose record draws was skipped as empty");
    Require(WrittenPixels(3) == Width * Height, "the indirect draw after the empty ones wrote " + std::to_string(WrittenPixels(3)) + " of " + std::to_string(Width * Height) + " pixels");
}

}

int main() {
#ifdef _WIN32
    _putenv_s("APS5_PROFILE_DRAW", "1");
    _putenv_s("APS5_NO_GPU_INDIRECT_DRAW", "1");
#else
    setenv("APS5_PROFILE_DRAW", "1", 1);
    setenv("APS5_NO_GPU_INDIRECT_DRAW", "1", 1);
#endif
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        for (auto& target : ColorMemory) target = AllocateWatched(2 * Block);
        Pool = AllocateWatched(PoolBytes);
        GuestAllocations::Mutation().Add(Pool, PoolBytes, true, true, true);
        Register(VertexShader, VertexCode.data(), sizeof(VertexCode), 2);
        Register(PixelShader, PixelCode.data(), sizeof(PixelCode), 1);
        for (std::size_t i = 0; i < Vertices.size(); ++i) Vertices[i] = {{PositionX[i], PositionY[i], 0.5f, 1.0f}, {-1.0f, -1.0f, -1.0f, 0.0f}};
        EmptyIndirectDrawsAfterAMemoryPathReadSkipTheirStages();
        AgcDriverShutdown_nid_postfix();
        std::puts("empty indirect draws of a program read on the CPU by the memory-state decision were skipped before their stages were built");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
