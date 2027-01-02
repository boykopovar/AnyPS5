#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "../WatchedBlock.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;
using Path = AgcDriver::Graphics::IndirectDrawPath;
using Rule = AgcDriver::Pm4::DrawParameters::IndirectDraw::Rule;

constexpr std::uint32_t BaseVertexSgpr = 16;
constexpr std::uint32_t StartInstanceSgpr = 17;
constexpr std::uint32_t Vertices = 3;
constexpr std::uint32_t Instances = 2;
constexpr std::uint32_t Slots = Vertices * Instances;
constexpr std::uint32_t Unwritten = 0xdeadbeefu;
constexpr std::uint32_t NoLocation = 0x280u;

alignas(256) constexpr std::array<std::uint32_t, 30> VertexCode{
    0x7e020305, 0x7e040308,
    0xd70f6a05, 0x00020a10,
    0xd70f6a08, 0x00021011,
    0xf4080506, 0xfa000000,
    0xf4080606, 0xfa000010,
    0x02060b08,
    0xbf8cc07f,
    0xe0002000, 0x80050a03,
    0xe0002000, 0x80060b03,
    0xbf8c3f70,
    0x4a08170a, 0x34080884,
    0x7e180301, 0x7e1a0302, 0x7e1c0305, 0x7e1e0308,
    0xe0781000, 0x80020c04,
    0x7e200280, 0x7e2202f2,
    0xf80008cf, 0x11101010,
    0xbf810000,
};

alignas(256) constexpr auto RuntimeFetchCode = [] {
    std::array<std::uint32_t, 36> code{};
    std::copy_n(VertexCode.begin(), 23, code.begin());
    const std::array<std::uint32_t, 8> stores{
        0xe0c01000, 0x80020c04, 0xe0c01004, 0x80020d04,
        0xe0c01008, 0x80020e04, 0xe0c0100c, 0x80020f04
    };
    std::copy(stores.begin(), stores.end(), code.begin() + 23);
    std::copy(VertexCode.begin() + 25, VertexCode.end(), code.begin() + 31);
    return code;
}();

alignas(256) constexpr std::array<std::uint32_t, 30> PostAddCode{
    0x7e020280, 0x7e040280,
    0xd70f7d05, 0x00020a10,
    0xd70f7d08, 0x00021011,
    0xf4080506, 0xfa000000,
    0xf4080606, 0xfa000010,
    0x02060b08,
    0xbf8cc07f,
    0xe0002000, 0x80050a03,
    0xe0002000, 0x80060b03,
    0xbf8c3f70,
    0x4a08170a, 0x34080884,
    0x7e180301, 0x7e1a0302, 0x7e1c0305, 0x7e1e0308,
    0xe0781000, 0x80020c04,
    0x7e200280, 0x7e2202f2,
    0xf80008cf, 0x11101010,
    0xbf810000,
};

alignas(256) constexpr auto NoCarryCode = [] {
    auto code = PostAddCode;
    code[2] = 0x4a0a0a10u;
    code[3] = 0xbf800000u;
    code[4] = 0x4a101011u;
    code[5] = 0xbf800000u;
    return code;
}();

alignas(256) constexpr std::array<std::uint32_t, 30> CarryCode{
    0x7e020280, 0x7e040280,
    0xd70f7d05, 0x00020a10,
    0xd70f6a08, 0x00021011,
    0xf4080506, 0xfa000000,
    0xf4080606, 0xfa000010,
    0x02060b08,
    0xbf8cc07f,
    0xe0002000, 0x80050a03,
    0xe0002000, 0x80060b03,
    0xbf8c3f70,
    0x4a08170a, 0x34080884,
    0x7e180301, 0x7e1a0302, 0x7e1c0305, 0x7e1e0308,
    0xe0781000, 0x80020c04,
    0x7e200280, 0x7e2202f2,
    0xf80008cf, 0x11101010,
    0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 30> ClampCode{
    0x7e020280, 0x7e040280,
    0xd55d8005, 0x04150010,
    0xd70f7d08, 0x00021011,
    0xf4080506, 0xfa000000,
    0xf4080606, 0xfa000010,
    0x02060b08,
    0xbf8cc07f,
    0xe0002000, 0x80050a03,
    0xe0002000, 0x80060b03,
    0xbf8c3f70,
    0x4a08170a, 0x34080884,
    0x7e180301, 0x7e1a0302, 0x7e1c0305, 0x7e1e0308,
    0xe0781000, 0x80020c04,
    0x7e200280, 0x7e2202f2,
    0xf80008cf, 0x11101010,
    0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 32> TwiceCode{
    0x7e020280, 0x7e040280,
    0xd70f7d05, 0x00020a10,
    0xd70f7d05, 0x00020a10,
    0xd70f7d08, 0x00021011,
    0xf4080506, 0xfa000000,
    0xf4080606, 0xfa000010,
    0x02060b08,
    0xbf8cc07f,
    0xe0002000, 0x80050a03,
    0xe0002000, 0x80060b03,
    0xbf8c3f70,
    0x4a08170a, 0x34080884,
    0x7e180301, 0x7e1a0302, 0x7e1c0305, 0x7e1e0308,
    0xe0781000, 0x80020c04,
    0x7e200280, 0x7e2202f2,
    0xf80008cf, 0x11101010,
    0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 30> ExecCode{
    0xbefe03c1, 0x7e040280,
    0xd70f7d05, 0x00020a10,
    0xd70f7d08, 0x00021011,
    0xf4080506, 0xfa000000,
    0xf4080606, 0xfa000010,
    0x02060b08,
    0xbf8cc07f,
    0xe0002000, 0x80050a03,
    0xe0002000, 0x80060b03,
    0xbf8c3f70,
    0x4a08170a, 0x34080884,
    0x7e180301, 0x7e1a0302, 0x7e1c0305, 0x7e1e0308,
    0xe0781000, 0x80020c04,
    0x7e200280, 0x7e2202f2,
    0xf80008cf, 0x11101010,
    0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 30> CarryWriteCode{
    0xd70f1102, 0x00020100,
    0xd70f7d05, 0x00020a10,
    0xd70f7d08, 0x00021011,
    0xf4080506, 0xfa000000,
    0xf4080606, 0xfa000010,
    0x02060b08,
    0xbf8cc07f,
    0xe0002000, 0x80050a03,
    0xe0002000, 0x80060b03,
    0xbf8c3f70,
    0x4a08170a, 0x34080884,
    0x7e180301, 0x7e1a0302, 0x7e1c0305, 0x7e1e0308,
    0xe0781000, 0x80020c04,
    0x7e200280, 0x7e2202f2,
    0xf80008cf, 0x11101010,
    0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 30> WrittenOffsetCode{
    0xbe900385, 0xbeea03c1,
    0x7e020280, 0x7e040280,
    0x4a0a0a10, 0x4a101011,
    0xf4080506, 0xfa000000,
    0xf4080606, 0xfa000010,
    0x02060b08,
    0xbf8cc07f,
    0xe0002000, 0x80050a03,
    0xe0002000, 0x80060b03,
    0xbf8c3f70,
    0x4a08170a, 0x34080884,
    0x7e180301, 0x7e1a0302, 0x7e1c0305, 0x7e1e0308,
    0xe0781000, 0x80020c04,
    0x7e200280, 0x7e2202f2,
    0xf80008cf, 0x11101010,
    0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 30> OtherVgprCode{
    0x7e020280, 0x7e040280,
    0xd70f7d00, 0x00020010,
    0xd70f7d08, 0x00021011,
    0xf4080506, 0xfa000000,
    0xf4080606, 0xfa000010,
    0x02060b08,
    0xbf8cc07f,
    0xe0002000, 0x80050a03,
    0xe0002000, 0x80060b03,
    0xbf8c3f70,
    0x4a08170a, 0x34080884,
    0x7e180301, 0x7e1a0302, 0x7e1c0305, 0x7e1e0308,
    0xe0781000, 0x80020c04,
    0x7e200280, 0x7e2202f2,
    0xf80008cf, 0x11101010,
    0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 30> SadCode{
    0x7e020280, 0x7e040280,
    0xd55d0005, 0x04150010,
    0xd70f7d08, 0x00021011,
    0xf4080506, 0xfa000000,
    0xf4080606, 0xfa000010,
    0x02060b08,
    0xbf8cc07f,
    0xe0002000, 0x80050a03,
    0xe0002000, 0x80060b03,
    0xbf8c3f70,
    0x4a08170a, 0x34080884,
    0x7e180301, 0x7e1a0302, 0x7e1c0305, 0x7e1e0308,
    0xe0781000, 0x80020c04,
    0x7e200280, 0x7e2202f2,
    0xf80008cf, 0x11101010,
    0xbf810000,
};

alignas(256) constexpr auto StaleSadCode = [] {
    std::array<std::uint32_t, 33> code{};
    code[0] = PostAddCode[0];
    code[1] = PostAddCode[1];
    code[2] = 0xbe940380;
    code[3] = 0x89141481;
    code[4] = 0xd55d0005;
    code[5] = 0x04142810;
    std::copy(PostAddCode.begin() + 4, PostAddCode.end(), code.begin() + 6);
    return code;
}();

alignas(256) constexpr std::array<std::uint32_t, 30> ExecAllCode{
    0xbefe04c1, 0x7e040280,
    0xd70f7d05, 0x00020a10,
    0xd70f7d08, 0x00021011,
    0xf4080506, 0xfa000000,
    0xf4080606, 0xfa000010,
    0x02060b08,
    0xbf8cc07f,
    0xe0002000, 0x80050a03,
    0xe0002000, 0x80060b03,
    0xbf8c3f70,
    0x4a08170a, 0x34080884,
    0x7e180301, 0x7e1a0302, 0x7e1c0305, 0x7e1e0308,
    0xe0781000, 0x80020c04,
    0x7e200280, 0x7e2202f2,
    0xf80008cf, 0x11101010,
    0xbf810000,
};

alignas(256) constexpr auto PartialExecCode = [] {
    auto code = ExecCode;
    code[0] = 0x87fe027eu;
    return code;
}();

alignas(256) constexpr auto EntryLaneShiftCode = [] {
    auto code = ExecCode;
    code[0] = 0x907e02c1u;
    return code;
}();

alignas(256) constexpr auto EntryLaneBitfieldCode = [] {
    auto code = ExecCode;
    code[0] = 0x927e8002u;
    return code;
}();

alignas(256) constexpr auto WidenedMaskCode = [] {
    std::array<std::uint32_t, 34> code{};
    code[0] = 0xbe9403ffu;
    code[1] = 31u;
    code[2] = 0x907e02c1u;
    std::copy(PostAddCode.begin(), PostAddCode.begin() + 6, code.begin() + 3);
    code[9] = 0xbefe04c1u;
    std::copy(PostAddCode.begin() + 6, PostAddCode.end(), code.begin() + 10);
    return code;
}();

alignas(256) constexpr std::array<std::uint32_t, 34> ReloadCode{
    0x7e020280, 0x7e040280,
    0xd70f7d05, 0x00020a10,
    0xd70f7d08, 0x00021011,
    0xf4080506, 0xfa000000,
    0xf4080606, 0xfa000010,
    0x02060b08,
    0xbf8cc07f,
    0xe0002000, 0x80050a03,
    0xe0002000, 0x80060b03,
    0xbf8c3f70,
    0x4a08170a, 0x34080884,
    0x7e180301, 0x7e1a0302, 0x7e1c0305, 0x7e1e0308,
    0xe0781000, 0x80020c04,
    0x7e200280, 0x7e2202f2,
    0xf80008cf, 0x11101010,
    0xf4040407, 0xfa000000,
    0xbf8cc07f,
    0x80121110,
    0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 33> SkippedReloadCode{
    0x7e020280, 0x7e040280,
    0xd70f7d05, 0x00020a10,
    0xd70f7d08, 0x00021011,
    0xf4080506, 0xfa000000,
    0xf4080606, 0xfa000010,
    0x02060b08,
    0xbf8cc07f,
    0xe0002000, 0x80050a03,
    0xe0002000, 0x80060b03,
    0xbf8c3f70,
    0x4a08170a, 0x34080884,
    0x7e180301, 0x7e1a0302, 0x7e1c0305, 0x7e1e0308,
    0xe0781000, 0x80020c04,
    0x7e200280, 0x7e2202f2,
    0xf80008cf, 0x11101010,
    0xbf840001,
    0xbe900380,
    0x80121110,
    0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 5> PixelCode{0x7e0002f2u, 0x7e020280u, 0xf800180fu, 0x00010100u, 0xbf810000u};

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 32;
struct alignas(256) {
    std::array<std::uint32_t, 64> vertices{};
    std::array<std::byte, Width * Height * 4> pixels{};
} targetMemory;
alignas(256) std::array<std::uint32_t, 4 * Slots> Output{};
alignas(256) std::array<std::uint32_t, 65538> VertexSlots{};
alignas(256) std::array<std::uint32_t, 60000> InstanceSlots{};
alignas(256) std::array<std::uint32_t, 8> BufferTable{};
alignas(256) constexpr std::array<std::uint16_t, 4> Indices{2, 0, 1, 0};
alignas(256) constexpr std::array<std::uint16_t, 4> RaisedIndices{5, 3, 4, 0};
alignas(256) constexpr std::array<std::uint16_t, 4> RestartIndices{0xffff, 5, 3, 4};
alignas(256) constexpr std::array<std::uint16_t, 4> QuadIndices{0, 1, 2, 2};

constexpr std::size_t WatchedBytes = 65536;

std::array<std::uint32_t, 4> SlotDescriptor(const void* data, std::uint32_t records, std::uint32_t outOfBoundsSelect = 0u) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (4u << 16u), records, 0x01014facu | (outOfBoundsSelect << 28u)};
}

std::array<std::uint32_t, 4> OutputDescriptor() {
    const auto address = reinterpret_cast<std::uintptr_t>(Output.data());
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), static_cast<std::uint32_t>(sizeof(Output)), 0x31016facu};
}

struct Expected {
    std::uint32_t vertex;
    std::uint32_t instance;
    std::uint32_t vertexSum;
    std::uint32_t instanceSum;
};

class Fixture {
public:
    explicit Fixture(std::shared_ptr<AgcDriver::VulkanDevice> device) : device(std::move(device)) {
        const auto vertex = SlotDescriptor(VertexSlots.data(), static_cast<std::uint32_t>(VertexSlots.size()));
        const auto instance = SlotDescriptor(InstanceSlots.data(), static_cast<std::uint32_t>(InstanceSlots.size()));
        std::copy(vertex.begin(), vertex.end(), BufferTable.begin());
        std::copy(instance.begin(), instance.end(), BufferTable.begin() + 4);
        records = static_cast<std::uint32_t*>(::operator new(RecordBytes, std::align_val_t{65536}));
        GuestAllocations::Mutation mutation;
        mutation.Add(records, RecordBytes, true, true, true);
        indices = static_cast<std::uint16_t*>(::operator new(IndexBytes, std::align_val_t{65536}));
        mutation.Add(indices, IndexBytes, true, true, true);
    }

    std::uintptr_t GuestIndices(const std::array<std::uint16_t, 4>& source) {
        auto* slot = indices + IndexSlotElements * usedIndexSlots++;
        std::copy(source.begin(), source.end(), slot);
        return reinterpret_cast<std::uintptr_t>(slot);
    }

    bool MirrorsDrawInputs() const {
        return AgcDriver::Graphics::Recorder::DrawInputMirrors() && device->graphicsContext().HostMemoryType(~0u).has_value();
    }

    std::vector<std::uint32_t> UserData(std::uint32_t baseVertex, std::uint32_t startInstance) const {
        std::vector<std::uint32_t> userData(10, 0u);
        const auto output = OutputDescriptor();
        std::copy(output.begin(), output.end(), userData.begin());
        const auto table = reinterpret_cast<std::uintptr_t>(BufferTable.data());
        userData[4] = static_cast<std::uint32_t>(table);
        userData[5] = static_cast<std::uint32_t>(table >> 32u);
        userData[BaseVertexSgpr - 8u] = baseVertex;
        userData[StartInstanceSgpr - 8u] = startInstance;
        return userData;
    }

    ShaderRecompiler::RecompileResult Vertex(std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, bool runtimeFetch = false, bool folded = true, bool verifyPlan = true) const {
        ShaderRecompiler::ShaderVertexStageInfo info{};
        info.resourcesNum = 2;
        info.resources[0].fields = {BufferTable[0], BufferTable[1], BufferTable[2], BufferTable[3]};
        info.resources[1].fields = {BufferTable[4], BufferTable[5], BufferTable[6], BufferTable[7]};
        info.resourcesDst[0] = {10, 1, 0, 0};
        info.resourcesDst[1] = {11, 1, 1, 1};
        info.fetchAttribReg = 6;
        info.fetchBufferReg = 4;
        info.fetchEmbedded = !runtimeFetch;
        const std::array<ShaderRecompiler::MemoryRegion, 2> memory{{
            {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
            {reinterpret_cast<std::uintptr_t>(BufferTable.data()), std::as_bytes(std::span(BufferTable))}
        }};
        ShaderRecompiler::RecompileRequest request{
            {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
            {32, 8, userData, std::nullopt, std::nullopt, info, memory},
            device->Target(),
            {0, 0, 0, 64}
        };
        request.useCache = false;
        auto result = ShaderRecompiler::Recompile(request);
        if (verifyPlan && !runtimeFetch) {
            if (folded) {
                Require(result.vertexOffsetSgpr == static_cast<std::int32_t>(BaseVertexSgpr) && result.instanceOffsetSgpr == static_cast<std::int32_t>(StartInstanceSgpr), "the fetch adds of s16 and s17 were not folded into the draw (vertex " + std::to_string(result.vertexOffsetSgpr) + ", instance " + std::to_string(result.instanceOffsetSgpr) + ")");
            } else {
                Require(result.vertexOffsetSgpr == -1 && result.instanceOffsetSgpr == -1 && result.vertexInputs.empty() && result.vertexAttributes.empty(), "the unsupported fetch pattern did not retain runtime fetching");
            }
        }
        return result;
    }

    AgcDriver::Graphics::State State(bool rectList = false, bool restartStrip = false) const {
        AgcDriver::Graphics::State state{};
        state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 32u, 32u, std::nullopt, std::nullopt};
        state.color = {reinterpret_cast<std::uintptr_t>(targetMemory.pixels.data()), {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, targetMemory.pixels.size(), 0xe4u};
        state.colors = {state.color};
        state.hasColorTarget = true;
        state.renderExtent = {Width, Height};
        state.topology = rectList ? VK_PRIMITIVE_TOPOLOGY_PATCH_LIST : restartStrip ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        state.rectList = rectList;
        state.primitiveRestart = restartStrip;
        state.viewport = {0.0f, static_cast<float>(Height), static_cast<float>(Width), -static_cast<float>(Height), 0.0f, 1.0f};
        state.scissor = {{0, 0}, {Width, Height}};
        state.cullMode = VK_CULL_MODE_NONE;
        state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        state.blend.colorWriteMask = 15u;
        state.blends = {state.blend};
        return state;
    }

    AgcDriver::Graphics::DrawResult Draw(const ShaderRecompiler::RecompileResult& vertex, const AgcDriver::Pm4::DrawParameters& draw, bool restartStrip = false, bool compactRestart = false, bool quadList = false, std::optional<std::uint32_t> indexLimit = std::nullopt) {
        const auto vertexPush = static_cast<std::uint32_t>(vertex.pushConstants.size());
        ShaderRecompiler::ShaderPixelStageInfo pixelInfo{};
        pixelInfo.wave32 = true;
        pixelInfo.targetOutputMode[0] = 9u;
        pixelInfo.targetExportMapping.fill(0xe4u);
        ShaderRecompiler::RecompileRequest pixelRequest{{ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(PixelCode.data()), PixelCode, 0, {}}, {32u, 0u, {}, std::nullopt, pixelInfo, std::nullopt, {}}, device->Target(), PixelPushLayout(vertexPush, device->Target())};
        pixelRequest.useCache = false;
        const auto pixel = ShaderRecompiler::Recompile(pixelRequest);
        const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{{ShaderStage::Vertex, &vertex, 0u}, {ShaderStage::Fragment, &pixel, PixelPushOffset(vertexPush, device->Target())}}};
        Output.fill(Unwritten);
        AgcDriver::Graphics::DrawResult result;
        if (compactRestart || indexLimit) {
            auto context = device->graphicsContext();
            auto state = State();
            if (indexLimit) context.limits.maxDrawIndexedIndexValue = *indexLimit;
            if (compactRestart) {
                context.primitiveListRestart = false;
                state.primitiveRestart = true;
            }
            result = AgcDriver::Graphics::Draw(context, state, draw, shaders);
        } else {
            auto state = State(false, restartStrip);
            state.quadList = quadList;
            result = device->Draw(state, draw, shaders);
        }
        device->WaitIdle();
        return result;
    }

    void Place(std::uint32_t firstVertexFetch, std::span<const std::uint32_t> fetchedVertices, std::uint32_t firstInstanceFetch) {
        VertexSlots.fill(Unwritten);
        InstanceSlots.fill(Unwritten);
        for (std::uint32_t vertex = 0; vertex < fetchedVertices.size(); ++vertex) VertexSlots[firstVertexFetch + fetchedVertices[vertex]] = vertex;
        for (std::uint32_t instance = 0; instance < Instances; ++instance) InstanceSlots[firstInstanceFetch + instance] = instance * Vertices;
    }

    std::string Check(const std::string& what, std::span<const std::uint32_t> rawVertices, std::uint32_t baseVertex, std::uint32_t startInstance, bool checkRaw) const {
        std::string failures;
        for (std::uint32_t instance = 0; instance < Instances; ++instance) {
            for (std::uint32_t vertex = 0; vertex < Vertices; ++vertex) {
                const auto slot = instance * Vertices + vertex;
                const Expected expected{rawVertices[vertex], instance, rawVertices[vertex] + baseVertex, instance + startInstance};
                const auto* actual = Output.data() + slot * 4u;
                const bool same = actual[2] == expected.vertexSum && actual[3] == expected.instanceSum && (!checkRaw || (actual[0] == expected.vertex && actual[1] == expected.instance));
                char line[320];
                if (checkRaw) std::snprintf(line, sizeof(line), "%s, vertex %u instance %u: v5 %u v8 %u, after the fetch adds %u %u; expected %u %u, %u %u\n", what.c_str(), vertex, instance, actual[0], actual[1], actual[2], actual[3], expected.vertex, expected.instance, expected.vertexSum, expected.instanceSum);
                else std::snprintf(line, sizeof(line), "%s, vertex %u instance %u: after the fetch adds %u %u; expected %u %u\n", what.c_str(), vertex, instance, actual[2], actual[3], expected.vertexSum, expected.instanceSum);
                std::cout << line;
                if (!same) failures += line;
            }
        }
        return failures;
    }

    std::uint32_t* Records() const {
        return records;
    }

    std::shared_ptr<AgcDriver::VulkanDevice> device;

private:
    static constexpr std::size_t RecordBytes = 65536;
    static constexpr std::size_t IndexBytes = 65536;
    static constexpr std::size_t IndexSlotElements = 128;
    std::uint32_t* records = nullptr;
    std::uint16_t* indices = nullptr;
    std::size_t usedIndexSlots = 0;
};

AgcDriver::DriverDetail::DrawProgram Program(const std::vector<std::uint32_t>& userData) {
    AgcDriver::DriverDetail::DrawProgram program{};
    program.firstUserSgpr = 8;
    program.userData = userData;
    return program;
}

AgcDriver::Pm4::DrawParameters FoldedDraw(const ShaderRecompiler::RecompileResult& vertex, const std::vector<std::uint32_t>& userData, AgcDriver::Pm4::DrawParameters draw) {
    AgcDriver::DriverDetail::Driver::FoldDrawOffsets(vertex, Program(userData), draw);
    return draw;
}

std::string PathName(const std::optional<Path>& path) {
    return path ? "the CPU path (" + std::string(AgcDriver::Graphics::IndirectDrawPathName(*path)) + ")" : std::string("the GPU");
}

std::string Classified(Fixture& fixture, const std::string& what, const ShaderRecompiler::RecompileResult& vertex, const std::vector<std::uint32_t>& userData, AgcDriver::Pm4::DrawParameters& draw, std::optional<Path> expectedPath, Rule expectedRule, bool rectList = false, bool quadList = false) {
    auto state = fixture.State(rectList);
    state.quadList = quadList;
    const auto path = AgcDriver::DriverDetail::Driver::ClassifyIndirectDraw(vertex, state, Program(userData), fixture.device, draw, false);
    const auto& indirect = *draw.indirect;
    const bool rules = expectedPath || (indirect.vertexRule == expectedRule && indirect.instanceRule == expectedRule);
    std::cout << what << ": classified to " << PathName(path) << '\n';
    if (path == expectedPath && rules) return {};
    return what + ": classified to " + PathName(path) + ", expected " + PathName(expectedPath) + (expectedPath ? "" : expectedRule == Rule::InPlace ? " with both dimensions in place" : " with both dimensions constant") + "\n";
}

std::vector<std::uint32_t> FetchOriginCode(char test) {
    std::vector<std::uint32_t> code(NoCarryCode.begin(), NoCarryCode.begin() + 2);
    if (test == 'A') code.push_back(0xbe900382u);
    const auto snapshot = [&] {
        code.push_back(0xbeea03c1u);
        code.push_back(0x02060b08u);
    };
    if (test == 'B') snapshot();
    code.insert(code.end(), NoCarryCode.begin() + 2, NoCarryCode.begin() + 10);
    if (test != 'B') snapshot();
    code.insert(code.end(), NoCarryCode.begin() + 11, NoCarryCode.end());
    return code;
}

std::string RunFetchOrigin(Fixture& fixture, char test, bool verifyPlan = true) {
    constexpr std::uint32_t entryOffset = 16;
    const auto arithmeticOffset = test == 'A' ? 2u : entryOffset;
    const auto fetchOffset = test == 'B' ? 0u : arithmeticOffset;
    const auto poisonOffset = fetchOffset == entryOffset ? 0u : entryOffset;
    const std::array<std::uint32_t, Vertices> raw{Indices[0], Indices[1], Indices[2]};
    VertexSlots.fill(3u);
    InstanceSlots.fill(0u);
    for (std::uint32_t ordinal = 0; ordinal < Vertices; ++ordinal) {
        VertexSlots[fetchOffset + raw[ordinal]] = ordinal;
        VertexSlots[poisonOffset + raw[ordinal]] = Vertices + ordinal;
    }
    const auto code = FetchOriginCode(test);
    const auto userData = fixture.UserData(entryOffset, 0u);
    const auto vertex = fixture.Vertex(code, userData, false, test == 'C', verifyPlan);
    const auto draw = FoldedDraw(vertex, userData, {reinterpret_cast<std::uintptr_t>(Indices.data()), Vertices, 2u, 1u, 0u, true, 0u, 0u});
    std::cout << "fetch-origin case=" << test << " entry_s16=" << entryOffset << " arithmetic_offset=" << arithmeticOffset << " expected_fetch_offset=" << fetchOffset << " poison_fetch_offset=" << poisonOffset << " vertex_fold=" << vertex.vertexOffsetSgpr << " instance_fold=" << vertex.instanceOffsetSgpr << " attributes=" << vertex.vertexAttributes.size() << " draw_first_vertex=" << draw.firstVertex << '\n';
    fixture.Draw(vertex, draw);
    std::string failures;
    for (std::uint32_t slot = 0; slot < Slots; ++slot) {
        const std::array<std::uint32_t, 4> expected = slot < Vertices ? std::array<std::uint32_t, 4>{0u, 0u, raw[slot] + arithmeticOffset, 0u} : std::array<std::uint32_t, 4>{Unwritten, Unwritten, Unwritten, Unwritten};
        const auto* actual = Output.data() + slot * 4u;
        const bool same = std::equal(expected.begin(), expected.end(), actual);
        char line[384];
        std::snprintf(line, sizeof(line), "fetch-origin case=%c slot=%u actual=%08x,%08x,%08x,%08x expected=%08x,%08x,%08x,%08x match=%u\n", test, slot, actual[0], actual[1], actual[2], actual[3], expected[0], expected[1], expected[2], expected[3], same ? 1u : 0u);
        std::cout << line;
        if (!same) failures += line;
    }
    if (test == 'C' && (vertex.vertexOffsetSgpr != static_cast<std::int32_t>(BaseVertexSgpr) || vertex.vertexAttributes.empty())) failures += "the valid post-add snapshot lost its vertex lift\n";
    return failures;
}

std::string Analysis(Fixture& fixture) {
    struct Case {
        const char* what;
        std::span<const std::uint32_t> code;
        bool vertex;
        bool instance;
        bool folded = true;
    };
    const std::array<Case, 17> cases{{
        {"a program that copies v5 and v8 before its fetch adds", VertexCode, true, true},
        {"a program whose fetch adds are the only readers of v5, v8, s16 and s17", PostAddCode, false, false},
        {"a program that reads the instance add's carry", CarryCode, false, true},
        {"a program whose vertex add is a clamped v_sad_u32", ClampCode, false, false, false},
        {"a program that adds s16 twice", TwiceCode, false, false, false},
        {"a program that sets its wave32 entry lane mask with s_mov_b32 exec_lo before its fetch adds", ExecCode, false, false},
        {"a program that masks EXEC with s_and_b64 before its fetch adds", PartialExecCode, false, false, false},
        {"a program that sets its wave32 entry lane count with s_lshr_b32 exec_lo before its fetch adds", EntryLaneShiftCode, false, false},
        {"a program that sets its wave32 entry lane count with s_bfm_b32 exec_lo before its fetch adds", EntryLaneBitfieldCode, false, false},
        {"a program that widens EXEC after its wave32 fetch adds", WidenedMaskCode, false, false, false},
        {"a program that writes another add's carry to s17 before its fetch adds, so nothing is lifted or folded", CarryWriteCode, false, false, false},
        {"a program whose s16 add writes v0, not v5", OtherVgprCode, false, false, false},
        {"a program whose vertex add is an unclamped v_sad_u32", SadCode, false, false},
        {"a program whose vertex add is a v_sad_u32 with a zero register invalidated by an unmodelled scalar write", StaleSadCode, false, false, false},
        {"a program that sets every EXEC bit with s_mov_b64 before its fetch adds", ExecAllCode, false, false},
        {"a program that reloads s16 and s17 with s_load_dwordx2 from s[14:15] after its fetch adds and reads them", ReloadCode, false, false},
        {"a program that reads s16 and s17 after a branch that can skip the write of s16", SkippedReloadCode, true, true},
    }};
    const auto userData = fixture.UserData(0x51u, 0x62u);
    std::string failures;
    for (const auto& entry : cases) {
        const auto result = fixture.Vertex(entry.code, userData, false, entry.folded);
        char line[256];
        std::snprintf(line, sizeof(line), "%s: folded value observable outside the fetch add: vertex %d instance %d; expected %d %d\n", entry.what, result.vertexOffsetShared ? 1 : 0, result.instanceOffsetShared ? 1 : 0, entry.vertex ? 1 : 0, entry.instance ? 1 : 0);
        std::cout << line;
        if (result.vertexOffsetShared != entry.vertex || result.instanceOffsetShared != entry.instance) failures += line;
    }
    auto emptySelectOne = fixture.Vertex(PostAddCode, userData);
    Require(!emptySelectOne.vertexAttributes.empty(), "the zero-record OOB_SELECT 1 fixture has no fixed vertex descriptor");
    auto& emptyAttribute = emptySelectOne.vertexAttributes.front();
    emptyAttribute.resource.fields[2] = 0u;
    emptyAttribute.resource.fields[3] = (emptyAttribute.resource.fields[3] & ~(3u << 28u)) | (1u << 28u);
    AgcDriver::Pm4::DrawParameters indirectDraw{};
    indirectDraw.indexed = false;
    auto& indirect = indirectDraw.indirect.emplace();
    indirect.recordBytes = 16u;
    indirect.stride = 16u;
    indirect.count = 1u;
    indirect.baseVertexLocation = NoLocation;
    indirect.startInstanceLocation = NoLocation;
    const auto indirectPath = AgcDriver::DriverDetail::Driver::ClassifyIndirectDraw(emptySelectOne, fixture.State(), Program(userData), fixture.device, indirectDraw, false);
    Require(indirectPath == Path::VertexRange, "an indirect draw with a zero-record OOB_SELECT 1 descriptor did not resolve its indices on the CPU");
    std::cout << "zero-record OOB_SELECT 1 indirect draws resolve indices on the CPU\n";
    return failures;
}

std::string RuntimeFetch(Fixture& fixture, std::uint32_t index, bool compactRestart) {
    const auto userData = fixture.UserData(0, 0);
    const auto vertex = fixture.Vertex(RuntimeFetchCode, userData, true);
    Require(vertex.vertexAttributes.empty(), "runtime fetch must not become fixed vertex attributes");
    VertexSlots.fill(0);
    InstanceSlots.fill(0);
    alignas(256) static std::array<std::uint32_t, 5> indices{};
    indices = {0xffffffffu, index, index, index, 0xffffffffu};
    const auto first = compactRestart ? 0u : 1u;
    const auto count = compactRestart ? 5u : 3u;
    const AgcDriver::Pm4::DrawParameters draw{reinterpret_cast<std::uintptr_t>(indices.data() + first), count, 4, 1, 0, true, 0, 0};
    fixture.Draw(vertex, draw, false, compactRestart);
    std::cout << "runtime fetch, index " << index << ", compact restart " << compactRestart
              << ", attributes " << vertex.vertexAttributes.size() << ": atomic readback "
              << Output[0] << ' ' << Output[1] << ' ' << Output[2] << ' ' << Output[3] << '\n';
    const std::array<std::uint32_t, 4> expected{index, 0, index, 0};
    return std::equal(expected.begin(), expected.end(), Output.begin()) ? "" : "runtime-fetched VertexIndex was changed\n";
}

void CheckCapturedInputRanges(Fixture& fixture) {
    using AgcDriver::Graphics::DrawResult;
    using AgcDriver::Graphics::TakeVkDrawCounts;
    using AgcDriver::Pm4::DrawArguments;
    alignas(256) static constexpr auto code = [] {
        auto words = PostAddCode;
        words[23] = words[24] = 0xbf800000u;
        words[28] = 0x1110100au;
        return words;
    }();
    auto vertex = fixture.Vertex(code, fixture.UserData(0, 0));
    Require(!vertex.vertexAttributes.empty(), "expected a fixed vertex fetch");
    const AgcDriver::Pm4::DrawParameters direct{0, Vertices, 0, 1, 0, false};
    auto grouped = direct;
    auto& args = grouped.indirect.emplace();
    args.count = 2;
    args.capturedRecords = std::make_shared<const std::vector<DrawArguments>>(2, DrawArguments{Vertices, 1, 0, 0, 0});
    for (bool overlaps : {false, true}) {
        vertex.vertexAttributes.front().resource.fields = SlotDescriptor(targetMemory.vertices.data(), static_cast<std::uint32_t>(targetMemory.vertices.size()) + overlaps);
        TakeVkDrawCounts();
        const auto result = fixture.Draw(vertex, grouped);
        const auto emitted = TakeVkDrawCounts().direct;
        if (overlaps) {
            Require(result == DrawResult::NeedsIndividualRecords && emitted == 0, "an unused vertex tail overlapping the color target must fall back before either draw");
            fixture.Draw(vertex, direct);
            fixture.Draw(vertex, direct);
            Require(TakeVkDrawCounts().direct == 2, "both records must accept the disjoint vertex prefix");
        } else {
            Require(result == DrawResult::Handled && emitted == 2, "a disjoint vertex descriptor must still group both records");
        }
    }

    constexpr std::size_t block = 65536;
    auto* mapping = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * block, block));
    Require(mapping != nullptr, "could not reserve the vertex test allocation");
    constexpr std::uint32_t readWrite = 0x04u;
    GuestArena::GuestArenaCommit_nid_postfix(mapping, block, readWrite, block);
    auto* prefix = mapping + block - Vertices * sizeof(std::uint32_t);
    Require(AgcDriver::GuestMemory::Accessible(prefix, 12) && !AgcDriver::GuestMemory::Accessible(prefix, 16), "expected three readable vertex elements");
    vertex.vertexAttributes.front().resource.fields = SlotDescriptor(prefix, Vertices + 1);
    TakeVkDrawCounts();
    Require(fixture.Draw(vertex, grouped) == DrawResult::NeedsIndividualRecords && TakeVkDrawCounts().direct == 0, "the unreadable vertex tail must fall back before recording a draw");
    fixture.Draw(vertex, direct);
    Require(TakeVkDrawCounts().direct == 1, "the individual draw must accept the readable prefix");
    GuestArena::GuestArenaReset_nid_postfix(mapping, block);
    GuestArena::GuestArenaRelease_nid_postfix(mapping, 2 * block);

    vertex.vertexAttributes.front().resource.fields = SlotDescriptor(targetMemory.vertices.data(), Vertices);
    alignas(256) static constexpr std::array<std::uint32_t, 4> indices{0, 1, 2, 16};
    const auto address = reinterpret_cast<std::uintptr_t>(indices.data());
    const AgcDriver::Pm4::DrawParameters indexed{address, Vertices, 4, 1, 0, true};
    auto packet = indexed;
    packet.indexCount = static_cast<std::uint32_t>(indices.size());
    packet.indirect = args;
    packet.indirect->recordBytes = 20;
    const auto limited = [&](const auto& draw) { return fixture.Draw(vertex, draw, false, false, false, 15); };
    TakeVkDrawCounts();
    Require(limited(packet) == DrawResult::NeedsIndividualRecords && TakeVkDrawCounts().indexed == 0, "an excessive index outside the record must fall back");
    limited(indexed);
    Require(TakeVkDrawCounts().indexed == 1, "the selected three indices fit the device limit");
    auto invalid = indexed;
    invalid.indexCount = packet.indexCount;
    bool rejected = false;
    try {
        limited(invalid);
    } catch (const std::exception& error) {
        rejected = std::string_view(error.what()).find("indexed draw limit") != std::string_view::npos;
    }
    Require(rejected, "selecting the excessive index must still reject the draw");
}

#ifdef _WIN32
constexpr bool TransfersCounted = true;
#else
constexpr bool TransfersCounted = false;
#endif

struct TransferRecording {
    TransferRecording() { AgcDriver::PerformanceTrace::SetOverlayTotals(true); }
    ~TransferRecording() { AgcDriver::PerformanceTrace::SetOverlayTotals(false); }
    TransferRecording(const TransferRecording&) = delete;
    TransferRecording& operator=(const TransferRecording&) = delete;
};

std::uint64_t Moved(const AgcDriver::TransferBytes& before, AgcDriver::TransferReason reason) {
    const auto index = static_cast<std::size_t>(reason);
    return AgcDriver::PerformanceTrace::TransferredBytes()[index] - before[index];
}

std::string Run(Fixture& fixture) {
    const TransferRecording recording;
    std::optional<std::uint64_t> recordBytes;
    CheckCapturedInputRanges(fixture);
    std::string failures = Analysis(fixture);
    const std::array<std::uint32_t, Vertices> autoIndices{0, 1, 2};
    const std::array<std::uint32_t, Vertices> bufferIndices{Indices[0], Indices[1], Indices[2]};
    const auto indexAddress = fixture.GuestIndices(Indices);

    {
        const auto vertex = fixture.Vertex(RuntimeFetchCode, fixture.UserData(0, 0), true);
        Require(vertex.vertexAttributes.empty(), "the restart-only draw must use shader vertex pulling");
        const auto indices = fixture.GuestIndices({0xffffu, 0xffffu, 0xffffu, 0xffffu});
        AgcDriver::Graphics::TakeVkDrawCounts();
        fixture.Draw(vertex, {indices, 4, 2, 1, 0, true}, true);
        Require(AgcDriver::Graphics::TakeVkDrawCounts().indexed == 0, "an all-restart index buffer recorded a Vulkan indexed draw");
        Require(std::ranges::all_of(Output, [](auto value) { return value == Unwritten; }), "a restart-only draw ran the vertex shader");
    }

    {
        constexpr std::uint32_t written = 5;
        constexpr std::uint32_t startInstance = 40;
        const auto userData = fixture.UserData(1000, startInstance);
        const auto vertex = fixture.Vertex(WrittenOffsetCode, userData, false, false);
        VertexSlots.fill(Unwritten);
        InstanceSlots.fill(0);
        for (std::uint32_t index = 0; index < Vertices; ++index) VertexSlots[written + index] = index;
        fixture.Draw(vertex, FoldedDraw(vertex, userData, {0, Vertices, 0, 1, 0, false, 0, 0}));
        for (std::uint32_t index = 0; index < Vertices; ++index) {
            const auto* actual = Output.data() + index * 4u;
            char line[256];
            std::snprintf(line, sizeof(line), "direct auto draw whose shader sets s16 to 5 before its fetch add, user data s16 1000, vertex %u: fetch index %u, s17 sum %u; expected %u %u\n", index, actual[2], actual[3], written + index, startInstance);
            std::cout << line;
            if (actual[2] != written + index || actual[3] != startInstance) failures += line;
        }
    }
    {
        constexpr std::uint32_t indxOffset = 5;
        constexpr std::uint32_t baseVertex = 1000;
        constexpr std::uint32_t startInstance = 40;
        const auto userData = fixture.UserData(baseVertex, startInstance);
        const auto vertex = fixture.Vertex(VertexCode, userData);
        const auto draw = FoldedDraw(vertex, userData, {0, Vertices, 0, Instances, 0, false, indxOffset, 0});
        fixture.Place(indxOffset + baseVertex, autoIndices, startInstance);
        fixture.Draw(vertex, draw);
        const std::array<std::uint32_t, Vertices> raw{indxOffset, indxOffset + 1, indxOffset + 2};
        failures += fixture.Check("direct auto draw, GE_INDX_OFFSET 5, s16 1000, s17 40", raw, baseVertex, startInstance, true);
    }
    {
        constexpr std::uint32_t baseVertex = 1000;
        constexpr std::uint32_t startInstance = 40;
        const auto userData = fixture.UserData(baseVertex, startInstance);
        const auto vertex = fixture.Vertex(VertexCode, userData);
        const auto draw = FoldedDraw(vertex, userData, {indexAddress, Vertices, 2, Instances, 0, true, 0, 0});
        fixture.Place(baseVertex, bufferIndices, startInstance);
        fixture.Draw(vertex, draw);
        failures += fixture.Check("direct indexed draw, s16 1000, s17 40", bufferIndices, baseVertex, startInstance, true);
    }
    {
        constexpr std::uint32_t indxOffset = 3;
        constexpr std::uint32_t baseVertex = 0xfffffffdu;
        constexpr std::uint32_t startInstance = 40;
        const auto userData = fixture.UserData(baseVertex, startInstance);
        const auto vertex = fixture.Vertex(VertexCode, userData);
        const auto draw = FoldedDraw(vertex, userData, {indexAddress, Vertices, 2, Instances, 0, true, indxOffset, 0});
        fixture.Place(0, bufferIndices, startInstance);
        fixture.Draw(vertex, draw);
        const std::array<std::uint32_t, Vertices> raw{bufferIndices[0] + indxOffset, bufferIndices[1] + indxOffset, bufferIndices[2] + indxOffset};
        failures += fixture.Check("direct indexed draw, GE_INDX_OFFSET 3, s16 -3, s17 40", raw, baseVertex, startInstance, true);
    }
    {
        constexpr std::uint32_t indxOffset = 0xfffffffdu;
        constexpr std::uint32_t baseVertex = 3;
        constexpr std::uint32_t startInstance = 40;
        const auto userData = fixture.UserData(baseVertex, startInstance);
        const auto vertex = fixture.Vertex(VertexCode, userData);
        const auto draw = FoldedDraw(vertex, userData, {indexAddress, Vertices, 2, Instances, 0, true, indxOffset, 0});
        fixture.Place(0, bufferIndices, startInstance);
        fixture.Draw(vertex, draw);
        const std::array<std::uint32_t, Vertices> raw{bufferIndices[0] + indxOffset, bufferIndices[1] + indxOffset, bufferIndices[2] + indxOffset};
        failures += fixture.Check("direct indexed draw, GE_INDX_OFFSET -3, s16 3, s17 40", raw, baseVertex, startInstance, true);
    }
    for (const auto& [indxOffset, baseVertex] : {std::pair{0x7fffffffu, 1u}, std::pair{0x80000000u, 0xffffffffu}}) {
        const std::string what = "direct indexed draw, GE_INDX_OFFSET " + std::to_string(static_cast<std::int32_t>(indxOffset)) + ", s16 " + std::to_string(static_cast<std::int32_t>(baseVertex));
        const auto userData = fixture.UserData(baseVertex, 40);
        const auto vertex = fixture.Vertex(VertexCode, userData);
        try {
            static_cast<void>(FoldedDraw(vertex, userData, {indexAddress, Vertices, 2, Instances, 0, true, indxOffset, 0}));
            failures += what + ": a base vertex outside the signed 32-bit range was folded\n";
        } catch (const std::exception& error) {
            if (std::string(error.what()).find("draw vertex offset overflow") == std::string::npos) failures += what + ": rejected with " + error.what() + "\n";
        }
    }
    {
        constexpr std::uint32_t baseVertex = 1000;
        constexpr std::uint32_t startInstance = 40;
        const auto userData = fixture.UserData(baseVertex, startInstance);
        auto vertex = fixture.Vertex(VertexCode, userData);
        auto& emptySelectOne = vertex.vertexAttributes.front();
        emptySelectOne.resource.fields[2] = 0u;
        emptySelectOne.resource.fields[3] = (emptySelectOne.resource.fields[3] & ~(3u << 28u)) | (1u << 28u);
        const auto draw = FoldedDraw(vertex, userData, {indexAddress, Vertices, 2, Instances, 0, true, 0, 0});
        fixture.Place(baseVertex, bufferIndices, startInstance);
        Require(fixture.Draw(vertex, draw) == AgcDriver::Graphics::DrawResult::Handled, "a direct indexed draw with a zero-record OOB_SELECT 1 descriptor did not resolve its indices before sizing vertex input");
        failures += fixture.Check("direct indexed zero-record OOB_SELECT 1 draw", bufferIndices, baseVertex, startInstance, true);
    }
    {
        constexpr std::uint32_t baseVertex = 1000;
        constexpr std::uint32_t startInstance = 40;
        const auto userData = fixture.UserData(baseVertex, startInstance);
        const auto vertex = fixture.Vertex(VertexCode, userData);
        const std::array<std::uint32_t, Vertices> raised{RaisedIndices[0], RaisedIndices[1], RaisedIndices[2]};
        const auto draw = FoldedDraw(vertex, userData, {fixture.GuestIndices(RaisedIndices), Vertices, 2, Instances, 0, true, 0, 0});
        fixture.Place(baseVertex, raised, startInstance);
        fixture.Draw(vertex, draw);
        failures += fixture.Check("direct indexed draw whose lowest index is 3, s16 1000, s17 40", raised, baseVertex, startInstance, true);
    }
    {
        constexpr std::uint32_t baseVertex = 0xfffffffdu;
        constexpr std::uint32_t startInstance = 40;
        const auto userData = fixture.UserData(baseVertex, startInstance);
        const auto vertex = fixture.Vertex(VertexCode, userData);
        const std::array<std::uint32_t, Vertices> raised{RaisedIndices[0], RaisedIndices[1], RaisedIndices[2]};
        const auto draw = FoldedDraw(vertex, userData, {fixture.GuestIndices(RaisedIndices), Vertices, 2, Instances, 0, true, 0, 0});
        fixture.Place(baseVertex, raised, startInstance);
        fixture.Draw(vertex, draw);
        failures += fixture.Check("direct indexed draw with base vertex -3 and lowest index 3, s16 -3, s17 40", raised, baseVertex, startInstance, true);
    }
    {
        constexpr std::uint32_t baseVertex = 1000;
        constexpr std::uint32_t startInstance = 40;
        const auto userData = fixture.UserData(baseVertex, startInstance);
        const auto vertex = fixture.Vertex(VertexCode, userData);
        const std::array<std::uint32_t, Vertices> raised{RestartIndices[1], RestartIndices[2], RestartIndices[3]};
        const auto draw = FoldedDraw(vertex, userData, {fixture.GuestIndices(RestartIndices), static_cast<std::uint32_t>(RestartIndices.size()), 2, Instances, 0, true, 0, 0});
        fixture.Place(baseVertex, raised, startInstance);
        fixture.Draw(vertex, draw, true);
        failures += fixture.Check("direct indexed strip that starts with a restart index, lowest index 3, s16 1000, s17 40", raised, baseVertex, startInstance, true);
    }
    if (void* watched = AllocateWatched(WatchedBytes, WatchedBytes)) {
        struct Release {
            void* block;
            ~Release() { ReleaseWatched(block, WatchedBytes); }
        } release{watched};
        constexpr std::uint32_t baseVertex = 1000;
        constexpr std::uint32_t startInstance = 40;
        auto* guestIndices = static_cast<std::uint16_t*>(watched);
        std::copy(RaisedIndices.begin(), RaisedIndices.end(), guestIndices);
        const auto userData = fixture.UserData(baseVertex, startInstance);
        const auto vertex = fixture.Vertex(VertexCode, userData);
        const std::array<std::uint32_t, Vertices> raised{RaisedIndices[0], RaisedIndices[1], RaisedIndices[2]};
        const auto draw = FoldedDraw(vertex, userData, {reinterpret_cast<std::uintptr_t>(guestIndices), Vertices, 2, Instances, 0, true, 0, 0});
        std::array<AgcDriver::TransferBytes, 2> passes{};
        std::size_t passIndex = 0;
        for (const auto* pass : {"first", "second"}) {
            fixture.Place(baseVertex, raised, startInstance);
            const auto transfers = AgcDriver::PerformanceTrace::TransferredBytes();
            fixture.Draw(vertex, draw);
            passes[passIndex++] = AgcDriver::TransferBytesSince(AgcDriver::PerformanceTrace::TransferredBytes(), transfers);
            failures += fixture.Check(std::string("indexed draw from write-watched indices whose lowest index is 3, s16 1000, s17 40, ") + pass + " time", raised, baseVertex, startInstance, true);
        }
        const auto drawInput = static_cast<std::size_t>(AgcDriver::TransferReason::DrawInput);
        const auto mirrored = static_cast<std::size_t>(AgcDriver::TransferReason::DrawInputMirror);
        const std::uint64_t indexBytes = TransfersCounted ? Vertices * sizeof(std::uint16_t) : 0u;
        const std::uint64_t mirroredBytes = fixture.MirrorsDrawInputs() ? indexBytes : 0u;
        if (passes[0][drawInput] - passes[1][drawInput] != indexBytes || passes[0][mirrored] != 0 || passes[1][mirrored] != mirroredBytes) {
            failures += "indexed draw from write-watched indices: draw_input counted " + std::to_string(passes[0][drawInput]) + " then " + std::to_string(passes[1][drawInput]) + " bytes and draw_input_mirror " + std::to_string(passes[0][mirrored]) + " then " + std::to_string(passes[1][mirrored]) + "; the " + std::to_string(indexBytes) + " index bytes are copied by the first draw only and " + std::to_string(mirroredBytes) + " of them mirrored into device memory when the second reuses them\n";
        }
        recordBytes = passes[1][drawInput];
    } else {
        std::cout << "write watching unavailable: indices kept between draws not tested\n";
    }
    {
        constexpr std::uint32_t baseVertex = 1000;
        constexpr std::uint32_t startInstance = 40;
        const std::string what = "direct indexed quad-list draw, s16 1000, s17 40, vertex descriptor of exactly the fetched records";
        const auto wholeSlots = SlotDescriptor(VertexSlots.data(), static_cast<std::uint32_t>(VertexSlots.size()));
        const auto exactSlots = SlotDescriptor(VertexSlots.data(), baseVertex + Vertices, 3u);
        std::copy(exactSlots.begin(), exactSlots.end(), BufferTable.begin());
        const auto userData = fixture.UserData(baseVertex, startInstance);
        const auto vertex = fixture.Vertex(VertexCode, userData);
        const auto draw = FoldedDraw(vertex, userData, {reinterpret_cast<std::uintptr_t>(QuadIndices.data()), static_cast<std::uint32_t>(QuadIndices.size()), 2, Instances, 0, true, 0, 0});
        fixture.Place(baseVertex, autoIndices, startInstance);
        try {
            const auto transfers = AgcDriver::PerformanceTrace::TransferredBytes();
            fixture.Draw(vertex, draw, false, false, true);
            const auto counted = Moved(transfers, AgcDriver::TransferReason::DrawInput);
            const std::uint64_t expandedBytes = TransfersCounted ? 6u * sizeof(std::uint32_t) : 0u;
            if (recordBytes && counted != *recordBytes + expandedBytes) failures += what + ": draw_input counted " + std::to_string(counted) + " bytes, expected the " + std::to_string(*recordBytes) + " of the vertex and instance records and " + std::to_string(expandedBytes) + " of the quad's six expanded indices\n";
            failures += fixture.Check(what, autoIndices, baseVertex, startInstance, true);
        } catch (const std::exception& error) {
            failures += what + ": rejected: " + error.what() + "\n";
        }
        std::copy(wholeSlots.begin(), wholeSlots.end(), BufferTable.begin());
    }
    {
        const std::string what = "direct indexed quad-list draw with base vertex -3 and lowest index 0";
        const auto userData = fixture.UserData(0xfffffffdu, 40);
        const auto vertex = fixture.Vertex(VertexCode, userData);
        const auto draw = FoldedDraw(vertex, userData, {reinterpret_cast<std::uintptr_t>(QuadIndices.data()), static_cast<std::uint32_t>(QuadIndices.size()), 2, Instances, 0, true, 0, 0});
        try {
            fixture.Draw(vertex, draw, false, false, true);
            failures += what + ": accepted a draw that fetches below vertex 0\n";
        } catch (const std::exception& error) {
            if (std::string(error.what()).find("indexed draw vertex range overflow") == std::string::npos) failures += what + ": rejected with " + error.what() + "\n";
        }
    }

    const auto staleUserData = fixture.UserData(0x51u, 0x62u);
    const std::array<std::uint32_t, 5> indexedRecord{Vertices, Instances, 0, 700, 59455};
    std::copy(indexedRecord.begin(), indexedRecord.end(), fixture.Records());
    AgcDriver::Pm4::DrawParameters::IndirectDraw indexedIndirect{reinterpret_cast<std::uintptr_t>(fixture.Records()), 0x25u, 20u, 20u, 1u, false, 0u, 0x10u, 0x11u, NoLocation, false, 0u};
    indexedIndirect.baseVertexSgpr = static_cast<std::int32_t>(BaseVertexSgpr);
    indexedIndirect.startInstanceSgpr = static_cast<std::int32_t>(StartInstanceSgpr);
    {
        const std::string what = "indexed indirect record whose program copies v5/v8 before its fetch adds, vertex offset 700, start instance 59455";
        AgcDriver::Pm4::DrawParameters packet{indexAddress, static_cast<std::uint32_t>(Indices.size()), 2, 0, 0, true, 0, 0};
        packet.indirect = indexedIndirect;
        failures += Classified(fixture, what, fixture.Vertex(VertexCode, staleUserData), staleUserData, packet, Path::NotFolded, Rule::Constant);
        AgcDriver::Pm4::DrawParameters quadPacket{indexAddress, static_cast<std::uint32_t>(Indices.size()), 2, 0, 0, true, 0, 0};
        quadPacket.indirect = indexedIndirect;
        failures += Classified(fixture, what + ", as a quad list", fixture.Vertex(VertexCode, staleUserData), staleUserData, quadPacket, Path::NotFolded, Rule::Constant, false, true);
        const auto arguments = AgcDriver::Pm4::ReadDrawArguments(indexedIndirect, 0);
        const auto userData = fixture.UserData(arguments.vertexOffset, arguments.firstInstance);
        const auto vertex = fixture.Vertex(VertexCode, userData);
        const auto draw = FoldedDraw(vertex, userData, {indexAddress + arguments.firstVertexOrIndex * 2u, arguments.count, 2, arguments.instances, 0, true, 0, 0});
        fixture.Place(arguments.vertexOffset, bufferIndices, arguments.firstInstance);
        fixture.Draw(vertex, draw);
        failures += fixture.Check(what + ", on the CPU path", bufferIndices, arguments.vertexOffset, arguments.firstInstance, true);
    }
    {
        const std::string what = "indexed indirect record whose program reads no offset register";
        auto noReads = fixture.Vertex(VertexCode, staleUserData);
        noReads.vertexOffsetSgpr = -1;
        noReads.instanceOffsetSgpr = -1;
        noReads.vertexOffsetShared = false;
        noReads.instanceOffsetShared = false;
        noReads.vertexOffsetConflict = false;
        noReads.instanceOffsetConflict = false;
        noReads.userDataRegisterReads &= ~((std::uint64_t{1} << (BaseVertexSgpr - 8u)) | (std::uint64_t{1} << (StartInstanceSgpr - 8u)));
        AgcDriver::Pm4::DrawParameters packet{indexAddress, static_cast<std::uint32_t>(Indices.size()), 2, 0, 0, true, 0, 0};
        packet.indirect = indexedIndirect;
        failures += Classified(fixture, what, noReads, staleUserData, packet, std::nullopt, Rule::Constant);
        char line[256];
        std::snprintf(line, sizeof(line), "%s: constants vertex %u instance %u\n", what.c_str(), packet.indirect->vertexConstant, packet.indirect->instanceConstant);
        std::cout << line;
        if (packet.indirect->vertexConstant != 0 || packet.indirect->instanceConstant != 0) failures += line;
    }
    if (fixture.device->DrawIndirectSupport().multi) {
        const std::string what = "indexed indirect list of 300 records whose program reads no offset register";
        auto noReads = fixture.Vertex(VertexCode, staleUserData);
        noReads.vertexOffsetSgpr = -1;
        noReads.instanceOffsetSgpr = -1;
        noReads.vertexOffsetShared = false;
        noReads.instanceOffsetShared = false;
        noReads.vertexOffsetConflict = false;
        noReads.instanceOffsetConflict = false;
        noReads.userDataRegisterReads &= ~((std::uint64_t{1} << (BaseVertexSgpr - 8u)) | (std::uint64_t{1} << (StartInstanceSgpr - 8u)));
        auto longIndirect = indexedIndirect;
        longIndirect.count = 300;
        AgcDriver::Pm4::DrawParameters packet{indexAddress, static_cast<std::uint32_t>(Indices.size()), 2, 0, 0, true, 0, 0};
        packet.indirect = longIndirect;
        failures += Classified(fixture, what, noReads, staleUserData, packet, std::nullopt, Rule::Constant);
    }
    {
        const std::string what = "auto indirect record whose program copies v5/v8 before its fetch adds, start vertex 300, start instance 7";
        const std::array<std::uint32_t, 4> record{Vertices, Instances, 300, 7};
        std::copy(record.begin(), record.end(), fixture.Records() + 16);
        AgcDriver::Pm4::DrawParameters::IndirectDraw indirect{reinterpret_cast<std::uintptr_t>(fixture.Records() + 16), 0x24u, 16u, 16u, 1u, false, 0u, 0x10u, 0x11u, NoLocation, false, 0u};
        indirect.baseVertexSgpr = static_cast<std::int32_t>(BaseVertexSgpr);
        indirect.startInstanceSgpr = static_cast<std::int32_t>(StartInstanceSgpr);
        AgcDriver::Pm4::DrawParameters packet{0, 0, 0, 0, 0, false, 0, 0};
        packet.indirect = indirect;
        failures += Classified(fixture, what, fixture.Vertex(VertexCode, staleUserData), staleUserData, packet, Path::NotFolded, Rule::Constant);
        const auto arguments = AgcDriver::Pm4::ReadDrawArguments(indirect, 0);
        const auto userData = fixture.UserData(arguments.firstVertexOrIndex, arguments.firstInstance);
        const auto vertex = fixture.Vertex(VertexCode, userData);
        const auto draw = FoldedDraw(vertex, userData, {0, arguments.count, 0, arguments.instances, 0, false, indirect.indxOffset, 0});
        fixture.Place(arguments.firstVertexOrIndex, autoIndices, arguments.firstInstance);
        fixture.Draw(vertex, draw);
        failures += fixture.Check(what + ", on the CPU path", autoIndices, arguments.firstVertexOrIndex, arguments.firstInstance, true);
    }
    if (fixture.device->DrawIndirectSupport().firstInstance) {
        for (const auto* code : {&PostAddCode, &NoCarryCode}) {
            const std::string what = std::string(code == &NoCarryCode ? "no-carry " : "carry ") + "indexed indirect record whose fetch adds are the only readers of v5/v8, user data s16 0x51, s17 0x62";
            const auto vertex = fixture.Vertex(*code, staleUserData);
            AgcDriver::Pm4::DrawParameters draw{indexAddress, static_cast<std::uint32_t>(Indices.size()), 2, 0, 0, true, 0, 0};
            draw.indirect = indexedIndirect;
            failures += Classified(fixture, what, vertex, staleUserData, draw, std::nullopt, Rule::InPlace);
            fixture.Place(indexedRecord[3], bufferIndices, indexedRecord[4]);
            fixture.Draw(vertex, draw);
            failures += fixture.Check(what + ", drawn in place on the GPU", bufferIndices, indexedRecord[3], indexedRecord[4], false);
            if (code == &NoCarryCode) std::cout << "no-carry indexed indirect GPU readback checked\n";
        }
        {
            const std::string what = "indexed indirect record whose packet names no register for its offsets, user data s16 0x51, s17 0x62";
            const auto vertex = fixture.Vertex(VertexCode, staleUserData);
            AgcDriver::Pm4::DrawParameters draw{indexAddress, static_cast<std::uint32_t>(Indices.size()), 2, 0, 0, true, 0, 0};
            draw.indirect = indexedIndirect;
            draw.indirect->baseVertexLocation = NoLocation;
            draw.indirect->startInstanceLocation = NoLocation;
            draw.indirect->baseVertexSgpr = -1;
            draw.indirect->startInstanceSgpr = -1;
            failures += Classified(fixture, what, vertex, staleUserData, draw, std::nullopt, Rule::Constant);
            fixture.Place(0x51u, bufferIndices, 0x62u);
            fixture.Draw(vertex, draw);
            failures += fixture.Check(what + ", drawn on the GPU", bufferIndices, 0x51u, 0x62u, true);
        }
        {
            const std::string what = "auto indirect rect-list record whose packet names no register for its offsets, user data s16 0x51, s17 0x62";
            const std::array<std::uint32_t, 4> record{Vertices, Instances, 300, 7};
            std::copy(record.begin(), record.end(), fixture.Records() + 32);
            const auto vertex = fixture.Vertex(VertexCode, staleUserData);
            AgcDriver::Pm4::DrawParameters draw{0, 0, 0, 0, 0, false, 0, 0};
            draw.indirect = AgcDriver::Pm4::DrawParameters::IndirectDraw{reinterpret_cast<std::uintptr_t>(fixture.Records() + 32), 0x24u, 16u, 16u, 1u, false, 0u, NoLocation, NoLocation, NoLocation, false, 0u};
            failures += Classified(fixture, what, vertex, staleUserData, draw, std::nullopt, Rule::Constant, true);
        }
    }
    for (const auto test : {'A', 'B', 'C'}) failures += RunFetchOrigin(fixture, test);
    return failures;
}

}

int main(int argc, char** argv) {
    try {
        std::shared_ptr<AgcDriver::VulkanDevice> device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Fixture fixture(device);
        std::string failures;
        const bool originProbe = argc == 2 && (argv[1][0] == 'A' || argv[1][0] == 'B' || argv[1][0] == 'C') && argv[1][1] == '\0';
        if (argc == 1) failures = Run(fixture);
        else if (originProbe) failures = RunFetchOrigin(fixture, argv[1][0], false);
        else {
            Require(argc == 3 || argc == 4, "expected runtime-fetch INDEX [compact-restart] or one fetch-origin case: A, B or C");
            Require(std::string(argv[1]) == "runtime-fetch", "unknown case");
            const auto index = std::stoul(argv[2]);
            Require(index < VertexSlots.size(), "index exceeds the runtime input buffer");
            const bool compactRestart = argc == 4;
            if (compactRestart) Require(std::string(argv[3]) == "compact-restart", "unknown index path");
            failures = RuntimeFetch(fixture, static_cast<std::uint32_t>(index), compactRestart);
        }
        if (!failures.empty()) {
            std::cerr << "vertex and instance indices differ from the guest's:\n" << failures;
            return 1;
        }
        if (originProbe) std::cout << "fetch-origin case " << argv[1][0] << " GPU readback passed\n";
        else std::cout << "draw offset index tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
