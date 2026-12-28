#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "Recompiler.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <iostream>
#include <span>
#include <string>
#include <vector>


namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 32u;
constexpr std::uint32_t Height = 32u;
constexpr std::uint32_t Wave = 64u;
constexpr std::uint32_t BufferBytes = 4096u;
constexpr std::uint32_t Stride = 16u;
constexpr std::uint32_t Index = 3u;
constexpr std::uint32_t ByteOffset = 16u;
constexpr std::uint32_t GcnFormat = 0x000a4facu;
constexpr std::uint32_t StructuredFormat = 0x01016facu;
constexpr std::uint32_t AddTid = 1u << 23u;
constexpr std::size_t LowBytes = 65536u;
alignas(256) std::array<float, Width * Height * 4u> Pixels{};
alignas(256) std::array<std::uint8_t, BufferBytes> Source{};
alignas(256) std::array<std::uint32_t, Wave * 2u> Result{};
alignas(256) std::array<std::uint32_t, 16> VertexCode{0x7e0202f6u, 0x7d840081u, 0x001002f3u, 0x7d840082u, 0x001202f3u, 0x7e140280u, 0x7e1602f2u, 0xf80008cfu, 0x0b0a0908u, 0xbf810000u};
alignas(256) std::array<std::uint32_t, 32> PixelCode{};
const std::span<const std::uint32_t> VertexWords(VertexCode.data(), 10u);

struct Case {
    bool idxen;
    bool offen;
};

std::array<std::uint32_t, 4> Descriptor(const void* bytes, std::uint32_t records, std::uint32_t stride, std::uint32_t format) {
    const auto address = reinterpret_cast<std::uintptr_t>(bytes);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), records, format};
}

std::uint8_t* LowBlock() {
    static const auto block = [] {
        const auto memory = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(LowBytes, LowBytes));
        Require(memory != nullptr, "pixel ADD_TID: cannot allocate the GCN buffer block in the guest arena");
        GuestArena::GuestArenaCommit_nid_postfix(memory, LowBytes, 0x04u, LowBytes);
        return memory;
    }();
    return block;
}

std::vector<std::uint32_t> Program(const Case& test, bool gcn) {
    std::vector<std::uint32_t> code{gcn ? 0xd2460001u : 0xd7650001u, 0x000100c1u, gcn ? 0x480202c1u : 0xd7660001u};
    if (!gcn) code.push_back(0x000202c1u);
    code.insert(code.end(), {0x7e0c0283u, 0x7e0e0290u, 0x340a0283u});
    code.push_back(0xe0300000u | (test.idxen ? 0x2000u : 0u) | (test.offen ? 0x1000u : 0u));
    code.push_back(0x80000200u | (test.idxen ? 6u : test.offen ? 7u : 0u));
    code.insert(code.end(), {0xbf8c0f70u, 0xe0701000u, 0x80010105u, 0xe0701004u, 0x80010205u, 0xbf8c0f70u, 0x7e0002f2u, 0xf800180fu, 0x00000000u, 0xbf810000u});
    return code;
}

std::uint32_t Word(std::uint32_t address) {
    std::uint32_t value = 0u;
    for (std::uint32_t byte = 0u; byte < 4u; ++byte) value |= static_cast<std::uint32_t>(Source[address + byte]) << (8u * byte);
    return value;
}

ShaderRecompiler::RecompileRequest PixelRequest(const std::vector<std::uint32_t>& userData, const ShaderRecompiler::SpirvTarget& target, std::uint32_t vertexPush) {
    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.executeOnNoop = true;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    const std::span<const std::uint32_t> words(PixelCode.data(), PixelCode.size());
    static std::array<ShaderRecompiler::MemoryRegion, 1> memory;
    memory = {{{reinterpret_cast<std::uintptr_t>(PixelCode.data()), std::as_bytes(words)}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(PixelCode.data()), words, 0, {}},
        {Wave, 0, userData, std::nullopt, pixel, std::nullopt, memory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    fragment.useCache = false;
    return fragment;
}

void Install(const std::vector<std::uint32_t>& program) {
    Require(program.size() <= PixelCode.size(), "pixel ADD_TID program is too long");
    PixelCode.fill(0u);
    std::copy(program.begin(), program.end(), PixelCode.begin());
}

void Draw(AgcDriver::VulkanDevice& device, const Case& test) {
    Install(Program(test, true));
    for (std::uint32_t index = 0u; index < BufferBytes / 4u; ++index) {
        const auto word = index * 0x9e3779b1u + 0x1234567u;
        for (std::uint32_t byte = 0u; byte < 4u; ++byte) Source[index * 4u + byte] = static_cast<std::uint8_t>(word >> (8u * byte));
    }
    std::copy(Source.begin(), Source.end(), LowBlock());
    std::fill_n(LowBlock() + BufferBytes, sizeof(Result), std::uint8_t{0xffu});
    const auto load = Descriptor(LowBlock(), BufferBytes / Stride, Stride, GcnFormat | AddTid);
    const auto output = Descriptor(LowBlock() + BufferBytes, sizeof(Result), 0u, GcnFormat);
    std::vector<std::uint32_t> pixelUserData(8, 0u);
    std::copy(load.begin(), load.end(), pixelUserData.begin());
    std::copy(output.begin(), output.end(), pixelUserData.begin() + 4);

    const auto target = device.Target();
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(VertexWords)}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexWords, 0, {}},
        {Wave, 0, std::vector<std::uint32_t>(16, 0u), std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertex.useCache = false;
    const ShaderRecompiler::ScopedGcnGuestShadersOverride guest(true);
    const auto vertexResult = ShaderRecompiler::Recompile(vertex);
    const auto vertexPush = static_cast<std::uint32_t>(vertexResult.pushConstants.size());
    const auto pixelResult = ShaderRecompiler::Recompile(PixelRequest(pixelUserData, target, vertexPush));
    const std::vector<AgcDriver::Graphics::CompiledShader> shaders{{ShaderStage::Vertex, &vertexResult, 0}, {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)}};

    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, Wave, Wave, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {Width, Height}, VK_FORMAT_R32G32B32A32_SFLOAT, sizeof(Pixels), 0xe4u, AgcDriver::Graphics::ColorTileMode::Linear, 16u};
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
    device.Draw(state, AgcDriver::Pm4::DrawParameters{0, 3, 0, 1, 0, false}, shaders);
    device.WaitIdle();
    AgcDriver::GuestMemory::Read(reinterpret_cast<std::uintptr_t>(LowBlock() + BufferBytes), std::as_writable_bytes(std::span(Result)), 4);
}

std::uint32_t Failures = 0u;

void Verify(const Case& test, std::uint32_t lanes) {
    std::uint32_t seen = 0u;
    for (std::uint32_t lane = 0u; lane < Wave; ++lane) {
        if (Result[lane * 2u] != lane) continue;
        ++seen;
        const auto address = ((test.idxen ? Index : 0u) + lane) * Stride + (test.offen ? ByteOffset : 0u);
        if (Result[lane * 2u + 1u] == Word(address)) continue;
        if (++Failures <= 16u) std::fprintf(stderr, "idxen=%d offen=%d lane=%u loaded %08x, expected %08x from address %u\n", test.idxen, test.offen, lane, Result[lane * 2u + 1u], Word(address), address);
    }
    if (seen != lanes) {
        ++Failures;
        std::fprintf(stderr, "idxen=%d offen=%d: %u of %u lanes ran\n", test.idxen, test.offen, seen, lanes);
    }
}

template <typename Function>
bool Throws(Function function, const char* what) {
    try {
        function();
    } catch (const std::exception& error) {
        return std::string_view(error.what()).find(what) != std::string_view::npos;
    }
    return false;
}

void CheckWithoutSubgroups(const AgcDriver::VulkanDevice& device) {
    auto target = device.Target();
    target.bindlessFragmentSubgroups = false;
    for (const bool gcn : {true, false}) {
        for (const bool idxen : {false, true}) {
            const Case test{idxen, false};
            Install(Program(test, gcn));
            std::vector<std::uint32_t> userData(8, 0u);
            const auto load = Descriptor(LowBlock(), BufferBytes / Stride, Stride, (gcn ? GcnFormat : StructuredFormat) | AddTid);
            const auto output = Descriptor(LowBlock() + BufferBytes, sizeof(Result), 0u, gcn ? GcnFormat : StructuredFormat);
            std::copy(load.begin(), load.end(), userData.begin());
            std::copy(output.begin(), output.end(), userData.begin() + 4);
            const ShaderRecompiler::ScopedGcnGuestShadersOverride guest(gcn);
            const bool throws = Throws([&] { static_cast<void>(ShaderRecompiler::Recompile(PixelRequest(userData, target, 0u))); }, "needs fragment-stage subgroups");
            const bool expected = gcn || !idxen;
            if (throws == expected) continue;
            ++Failures;
            std::fprintf(stderr, "no fragment subgroups: gcn=%d idxen=%d %s, expected %s\n", gcn, idxen, throws ? "throws" : "compiles", expected ? "a throw" : "to compile");
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        CheckWithoutSubgroups(*device);
        if (device->Target().bindlessFragmentSubgroups) {
            for (const Case& test : {Case{false, false}, Case{true, false}, Case{false, true}, Case{true, true}}) {
                Draw(*device, test);
                const auto subgroup = device->Target().subgroupSize;
                Verify(test, subgroup == 0u ? Wave : std::min(Wave, subgroup));
            }
        } else {
            std::puts("pixel ADD_TID: the device has no fragment-stage subgroups, draw cases skipped");
        }
        Require(Failures == 0u, "pixel buffer accesses with ADD_TID do not follow the guest's addressing rule");
        std::puts("pixel buffer ADD_TID: GCN adds the lane with and without IDXEN, and needs fragment subgroups");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
