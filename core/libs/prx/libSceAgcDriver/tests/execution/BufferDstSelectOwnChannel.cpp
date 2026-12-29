#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t Fill = 0xdeadbeefu;
constexpr std::uint32_t Marker = 0x600d600du;

constexpr std::array<std::uint32_t, 64> Payload{
    0x80ff7f00u, 0x81017f80u, 0x7e00fc00u, 0x80010001u, 0x7fff8000u, 0xffff0000u, 0x7f800001u, 0x00000001u,
    0xffffffffu, 0x00000000u, 0x55555555u, 0xaaaaaaaau, 0x33323130u, 0x37363534u, 0x3b3a3938u, 0x3f3e3d3cu,
    0x43424140u, 0x47464544u, 0x4b4a4948u, 0x4f4e4d4cu, 0x53525150u, 0x57565554u, 0x5b5a5958u, 0x5f5e5d5cu,
    0x63626160u, 0x67666564u, 0x6b6a6968u, 0x6f6e6d6cu, 0x73727170u, 0x77767574u, 0x7b7a7978u, 0x7f7e7d7cu,
    0x83828180u, 0x87868584u, 0x8b8a8988u, 0x8f8e8d8cu, 0x93929190u, 0x97969594u, 0x9b9a9998u, 0x9f9e9d9cu,
    0xa3a2a1a0u, 0xa7a6a5a4u, 0xabaaa9a8u, 0xafaeadacu, 0xb3b2b1b0u, 0xb7b6b5b4u, 0xbbbab9b8u, 0xbfbebdbcu,
    0xc3c2c1c0u, 0xc7c6c5c4u, 0xcbcac9c8u, 0xcfcecdccu, 0xd3d2d1d0u, 0xd7d6d5d4u, 0xdbdad9d8u, 0xdfdedddcu,
    0xe3e2e1e0u, 0xe7e6e5e4u, 0xebeae9e8u, 0xefeeedecu, 0xf3f2f1f0u, 0xf7f6f5f4u, 0xfbfaf9f8u, 0xfffefdfcu,
};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "buffer dst_sel own channel: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
        std::copy(Payload.begin(), Payload.end(), Data().begin());
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        std::free(block);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::span<std::uint32_t> Control() { return Words(0u, 8u); }
    std::span<std::uint32_t> Data() { return Words(256u, Payload.size()); }
    std::span<std::uint32_t> Output() { return Words(768u, 8u); }

private:
    std::span<std::uint32_t> Words(std::size_t offset, std::size_t count) { return {reinterpret_cast<std::uint32_t*>(block + offset), count}; }

    std::uint8_t* block = nullptr;
};

alignas(256) constexpr std::array<std::uint32_t, 28> RuntimeLoad{
    0xe0380000u, 0x80000200u, 0xe03c0010u, 0x80000600u, 0xbf8c3f70u, 0x7e100502u, 0x7e120503u, 0x7e140504u,
    0x7e160505u, 0x7e180508u, 0x7e1402ffu, 0xdeadbeefu, 0x7e1602ffu, 0xdeadbeefu, 0x7e1802ffu, 0xdeadbeefu,
    0x7e1a02ffu, 0xdeadbeefu, 0xe00c3000u, 0x0c020a06u, 0xbf8c3f70u, 0xe0780000u, 0x80010a00u, 0x7e1c02ffu,
    0x600d600du, 0xe0700010u, 0x80010e00u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 22> UserLoad{
    0xe03c0010u, 0x80000600u, 0xbf8c3f70u, 0x7e180508u, 0x7e1402ffu, 0xdeadbeefu, 0x7e1602ffu, 0xdeadbeefu,
    0x7e1802ffu, 0xdeadbeefu, 0x7e1a02ffu, 0xdeadbeefu, 0xe00c3000u, 0x0c020a06u, 0xbf8c3f70u, 0xe0780000u,
    0x80010a00u, 0x7e1c02ffu, 0x600d600du, 0xe0700010u, 0x80010e00u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 33> MaskedLoad{
    0xbf800000u, 0xe0380000u, 0x80000200u, 0xe03c0010u, 0x80000600u, 0xbf8c3f70u, 0x7e100502u, 0x7e120503u,
    0x7e140504u, 0x7e160505u, 0x7e180508u, 0x7e1402ffu, 0xdeadbeefu, 0x7e1602ffu, 0xdeadbeefu, 0xbefe0381u,
    0xe0043000u, 0x0c020a06u, 0xbf8c3f70u, 0xbefe03c1u, 0xd760000du, 0x0001010au, 0xd760000eu, 0x0001010bu,
    0xbefe0382u, 0x7e14020du, 0x7e16020eu, 0x7e1802ffu, 0x600d600du, 0xbf8c3f70u, 0xe07c0000u, 0x80010a00u, 0xbf810000u,
};

constexpr std::uint32_t Barrier = 0xbf8a0000u;
constexpr std::size_t MaskedWord3Read = 9;
constexpr std::uint32_t MaskedThreads = 32;
constexpr std::uint32_t OneChannelBothOwn = 0x31014012u;

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000u, 0x80000005u, 0xbf8c3f70u, 0xf80008cfu, 0x03020100u, 0xbf810000u,
};

constexpr std::array<std::uint32_t, 3> PixelExport{0x7e0e02f2u, 0xf800180fu, 0x07070707u};

alignas(256) constexpr std::array<std::array<float, 4>, 3> Triangle{{{-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}}};

constexpr std::uint32_t TargetWidth = 64;
constexpr std::uint32_t TargetHeight = 16;
alignas(256) std::array<std::byte, TargetWidth * TargetHeight * 4> Pixels{};

constexpr std::size_t Word3Read = 8;
constexpr std::uint32_t MoveWord3 = 0xbe8b03ffu;

struct Row {
    const char* name;
    std::array<std::uint32_t, 4> input;
    std::optional<std::array<std::uint32_t, 4>> expected;
};

constexpr std::array<Row, 8> Rows{{
    {"buffer-load-format-xyzw-dst-sel/8-8-8-8unorm-all-r2", {0x00000000u, 0x00000100u, 0x31038492u, 0x00000000u}, std::array<std::uint32_t, 4>{0x00000000u, 0x3efefeffu, 0x3f800000u, 0x3f008081u}},
    {"buffer-load-format-xyzw-dst-sel/8-8-8-8uint-all-r2", {0x00000000u, 0x00000100u, 0x3103c492u, 0x00000000u}, std::array<std::uint32_t, 4>{0x00000000u, 0x0000007fu, 0x000000ffu, 0x00000080u}},
    {"buffer-load-format-xyzw-dst-sel/32-32-32-32float-all-r2", {0x00000000u, 0x00000100u, 0x3104d492u, 0x00000020u}, std::array<std::uint32_t, 4>{0xffffffffu, 0x00000000u, 0x55555555u, 0xaaaaaaaau}},
    {"buffer-load-format-xyzw-dst-sel/8-8-8-8unorm-wzyx", {0x00000000u, 0x00000100u, 0x31038977u, 0x00000000u}, std::array<std::uint32_t, 4>{0x3f008081u, 0x3f800000u, 0x3efefeffu, 0x00000000u}},
    {"buffer-load-format-xyzw-dst-sel/32-32-32-32float-xxyy", {0x00000000u, 0x00000100u, 0x3104db64u, 0x00000020u}, std::array<std::uint32_t, 4>{0xffffffffu, 0xffffffffu, 0x00000000u, 0x00000000u}},
    {"buffer-load-format-xyzw-dst-sel/32-32-32-32float-r2r3 (selector 3 is refused)", {0x00000000u, 0x00000100u, 0x3104d69au, 0x00000020u}, std::nullopt},
    {"buffer-load-format-xyzw-dst-sel/8-8-8-8unorm-all-r3 (selector 3 is refused)", {0x00000000u, 0x00000100u, 0x310386dbu, 0x00000000u}, std::nullopt},
    {"8_8_UNORM, selectors X 2 2 1 (selector 2 past the format's two components is refused)", {0x00000000u, 0x00000100u, 0x3100e294u, 0x00000000u}, std::nullopt},
}};

enum class Path { Runtime, ConstantWord3, Specialized, Registration };

const char* Name(Path path) {
    switch (path) {
        case Path::Runtime: return "run-time V#";
        case Path::ConstantWord3: return "run-time V# with a constant word 3";
        case Path::Specialized: return "specialized V#";
        case Path::Registration: return "registration-module V# in a pixel shader";
    }
    return "";
}

std::array<std::uint32_t, 4> Descriptor(const void* pointer, std::uint32_t word1, std::uint32_t records, std::uint32_t word3) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return {static_cast<std::uint32_t>(address), (word1 & 0xffff0000u) | static_cast<std::uint32_t>((address >> 32u) & 0xffffu), records, word3};
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

struct VertexStage {
    ShaderRecompiler::RecompileResult result;
    std::uint32_t push = 0;
};

VertexStage CompileVertex(AgcDriver::VulkanDevice& device) {
    const auto address = reinterpret_cast<std::uintptr_t>(Triangle.data());
    const std::vector<std::uint32_t> userData{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (16u << 16u), static_cast<std::uint32_t>(Triangle.size()), 0x01016facu};
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {64, 0, userData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, memory},
        device.Target(),
        {0, 0, 0, 64}
    };
    request.useCache = false;
    VertexStage stage{ShaderRecompiler::Recompile(request)};
    stage.push = static_cast<std::uint32_t>(stage.result.pushConstants.size());
    return stage;
}

void Draw(AgcDriver::VulkanDevice& device, const VertexStage& vertex, const ShaderRecompiler::RecompileResult& pixel) {
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertex.result, 0},
        {ShaderStage::Fragment, &pixel, PixelPushOffset(vertex.push, device.Target())}
    }};
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 64u, 64u, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {TargetWidth, TargetHeight}, VK_FORMAT_R8G8B8A8_UNORM, Pixels.size(), 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {TargetWidth, TargetHeight};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(TargetHeight), static_cast<float>(TargetWidth), -static_cast<float>(TargetHeight), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {1u, 1u}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    state.blendConstants = {};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangle.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
    device.WaitIdle();
}

ShaderRecompiler::RecompileResult Compile(AgcDriver::VulkanDevice& device, GuestBlock& guest, std::span<const std::uint32_t> code, Path path, const std::array<std::uint32_t, 4>& descriptor, std::uint32_t vertexPush, std::uint32_t threads = 1u) {
    const auto control = Descriptor(guest.Control().data(), 0u, static_cast<std::uint32_t>(guest.Control().size_bytes()), 0x31016facu);
    const auto output = Descriptor(guest.Output().data(), 0u, static_cast<std::uint32_t>(guest.Output().size_bytes()), 0x31016facu);
    std::array<std::uint32_t, 12> userData{};
    std::copy(control.begin(), control.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    if (path == Path::Specialized || path == Path::Registration) std::copy(descriptor.begin(), descriptor.end(), userData.begin() + 8);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    if (path == Path::Registration) {
        ShaderRecompiler::ShaderPixelStageInfo pixel{};
        pixel.wave32 = false;
        pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
        pixel.posX = true;
        pixel.posY = true;
        pixel.targetOutputMode[0] = 9;
        pixel.targetExportMapping.fill(0xe4u);
        auto target = device.Target();
        target.registrationModules = true;
        ShaderRecompiler::RecompileRequest request{
            {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
            {64, 0, userData, std::nullopt, pixel, std::nullopt, memory},
            target,
            PixelPushLayout(vertexPush, target)
        };
        request.useCache = false;
        return ShaderRecompiler::Recompile(request);
    }
    const ShaderRecompiler::ShaderComputeStageInfo compute{{threads, 1, 1}, 0u, {false, false, false}, false, 1};
    auto target = device.ComputeTarget(32);
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void Loads(AgcDriver::VulkanDevice& device, GuestBlock& guest, Path path) {
    std::optional<VertexStage> vertex;
    if (path == Path::Registration) vertex = CompileVertex(device);
    for (const auto& row : Rows) {
        const auto descriptor = Descriptor(guest.Data().data(), row.input[0], row.input[1], row.input[2]);
        std::copy(descriptor.begin(), descriptor.end(), guest.Control().begin());
        guest.Control()[4] = (row.input[3] >> 12u) & 0xfffu;
        guest.Control()[5] = row.input[3] & 0xfffu;
        guest.Control()[6] = row.input[3] >> 24u;
        std::vector<std::uint32_t> words(RuntimeLoad.begin(), RuntimeLoad.end());
        if (path == Path::ConstantWord3) {
            words.erase(words.begin() + Word3Read);
            words.insert(words.begin() + Word3Read, {MoveWord3, row.input[2]});
        }
        if (path == Path::Specialized || path == Path::Registration) words.assign(UserLoad.begin(), UserLoad.end());
        if (path == Path::Registration) words.insert(words.end() - 1, PixelExport.begin(), PixelExport.end());
        alignas(256) std::array<std::uint32_t, 32> code{};
        std::copy(words.begin(), words.end(), code.begin());
        const std::span<const std::uint32_t> program(code.data(), words.size());
        const std::string context = std::string("buffer dst_sel own channel, ") + Name(path) + ", " + row.name;
        const bool specialized = path == Path::Specialized || path == Path::Registration;
        std::optional<ShaderRecompiler::RecompileResult> shader;
        try {
            shader = Compile(device, guest, program, path, descriptor, vertex ? vertex->push : 0u);
        } catch (const std::runtime_error& error) {
            const std::string message(error.what());
            Require(!row.expected && specialized && message.find("buffer specialization has a reserved component selector") != std::string::npos, context + ": the compile failed: " + message);
            continue;
        }
        Require(row.expected || !specialized, context + ": a reserved selector was specialized");
        Require(path != Path::Registration || shader->registrationModule, context + ": the pixel shader was not emitted in registration form");
        std::fill(guest.Output().begin(), guest.Output().end(), Fill);
        if (vertex) {
            Draw(device, *vertex, *shader);
        } else {
            device.Dispatch(*shader, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(program.data()));
            device.WaitIdle();
        }
        if (!row.expected) {
            Require(std::all_of(guest.Output().begin(), guest.Output().end(), [](std::uint32_t word) { return word == Fill; }), context + ": a reserved selector did not stop the invocation before its stores");
            continue;
        }
        Require(guest.Output()[4] == Marker, context + ": the invocation stopped at the load");
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto actual = guest.Output()[component];
            Require(actual == (*row.expected)[component], context + " component " + std::to_string(component) + " is " + Hex(actual) + ", measured " + Hex((*row.expected)[component]));
        }
    }
}

void MaskedLoads(AgcDriver::VulkanDevice& device, GuestBlock& guest, Path path, bool barrier) {
    const auto descriptor = Descriptor(guest.Data().data(), 0u, static_cast<std::uint32_t>(guest.Data().size_bytes()), OneChannelBothOwn);
    std::fill(guest.Control().begin(), guest.Control().end(), 0u);
    std::copy(descriptor.begin(), descriptor.end(), guest.Control().begin());
    std::vector<std::uint32_t> words(MaskedLoad.begin(), MaskedLoad.end());
    if (path == Path::ConstantWord3) {
        words.erase(words.begin() + MaskedWord3Read);
        words.insert(words.begin() + MaskedWord3Read, {MoveWord3, OneChannelBothOwn});
    }
    if (barrier) words.front() = Barrier;
    alignas(256) std::array<std::uint32_t, 40> code{};
    std::copy(words.begin(), words.end(), code.begin());
    const std::span<const std::uint32_t> program(code.data(), words.size());
    const std::string context = std::string("buffer dst_sel own channel, ") + Name(path) + ", 32_UINT, selectors 2 2, faults mask writes" + (barrier ? " with a barrier" : "");
    const auto shader = Compile(device, guest, program, path, descriptor, 0u, MaskedThreads);
    std::fill(guest.Output().begin(), guest.Output().end(), Fill);
    device.Dispatch(shader, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(program.data()));
    device.WaitIdle();
    Require(guest.Output()[2] == Marker, context + ": the lane without a fault did not store");
    Require(guest.Output()[0] == Payload[0], context + ": output 0 has a channel and is " + Hex(guest.Output()[0]) + ", expected " + Hex(Payload[0]));
    Require(guest.Output()[1] == 0u, context + ": output 1 has no channel and is " + Hex(guest.Output()[1]) + ", expected 0");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        GuestBlock guest;
        for (const auto path : {Path::Runtime, Path::ConstantWord3, Path::Specialized, Path::Registration}) Loads(*device, guest, path);
        if (const auto subgroupSize = device->ComputeTarget(32).subgroupSize; subgroupSize >= 32u) {
            for (const auto path : {Path::Runtime, Path::ConstantWord3}) {
                for (const bool barrier : {false, true}) MaskedLoads(*device, guest, path, barrier);
            }
        } else {
            std::printf("skipped, the masked fault case reads one lane from another and needs subgroup size 32 or more, device reports %u\n", subgroupSize);
        }
        std::puts("buffer dst_sel own channel tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
