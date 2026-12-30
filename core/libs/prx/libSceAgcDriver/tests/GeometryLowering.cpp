#include "IntermediateRepresentation/IrBuilder.hpp"
#include "IntermediateRepresentation/IrProgram.hpp"
#include "Optimization/GeometryLowering.hpp"
#include "Optimization/ShaderStageInputInfo.hpp"
#include "Recompiler.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <initializer_list>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using namespace ShaderRecompiler;

namespace {

constexpr std::uint32_t RingMemory = 0u;
constexpr std::uint32_t OutputMemory = 1u;
constexpr std::uint32_t SharedSubtractions = 31u;
constexpr std::uint32_t MaxGeometryVertices = 1024u;
constexpr std::uint32_t MaxVertexDwords = 0x7fffu;
constexpr std::uint32_t WrappingGeometryVertices = 0x4000001u;
constexpr std::array<std::uint32_t, 7> CopySlotOne{0x34020082u, 0xe0305040u, 0x80400201u, 0xbf8c0000u, 0xf80008cfu, 0x02020202u, 0xbf810000u};
constexpr std::array<std::uint32_t, 7> CopySlotZero{0x34020082u, 0xe0305000u, 0x80400201u, 0xbf8c0000u, 0xf80008cfu, 0x02020202u, 0xbf810000u};

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

struct Geometry {
    IrProgram program;
    IrBuilder builder{program};

    Geometry() {
        program.Resources().stage = IrShaderStage::Geometry;
        program.Resources().memoryInfo.push_back(MemoryInfo{.kind = ResourceKind::Buffer, .offen = true});
        program.Resources().memoryInfo.push_back(MemoryInfo{.kind = ResourceKind::Buffer});
        auto& block = program.CreateBlock();
        program.BlockOrder().push_back(&block);
        BlockInfo info;
        info.id = block.Id();
        program.Metadata().blockInfo.push_back(info);
        program.SetEntryBlock(block);
        builder.SetInsertionPoint(block);
    }

    IrValue& resource() {
        return builder.Emit(IrOpcode::GetBufferResource, IrType::BufferResource, {&builder.Constant(0u), &builder.Constant(0u), &builder.Constant(0u), &builder.Constant(0u)});
    }
};

ShaderGeometryInputInfo Points() {
    ShaderGeometryInputInfo geometry;
    geometry.active = true;
    geometry.inputVertices = 1u;
    geometry.outputTopology = 2u;
    geometry.maxVertices = 4u;
    geometry.esgsItemDwords = 2u;
    geometry.vertexDwords = 5u;
    return geometry;
}

void RequireSharedAddressTermsEvaluatedOnce() {
    Geometry shader;
    auto& builder = shader.builder;
    auto& vertex = builder.Emit(IrOpcode::TessellationBase, IrType::U32, {&builder.Constant(static_cast<std::uint32_t>(TessellationBaseKind::GeometryVertex))});
    IrValue* zero = &builder.Constant(8u);
    for (std::uint32_t i = 0; i < SharedSubtractions; ++i) zero = &builder.Emit(IrOpcode::ISub32, IrType::U32, {zero, zero});
    auto& scaled = builder.Emit(IrOpcode::IMul32, IrType::U32, {&vertex, &builder.Constant(4u)});
    auto& offset = builder.Emit(IrOpcode::IAdd32, IrType::U32, {&scaled, zero});
    auto& loaded = builder.Emit(IrOpcode::LoadBufferU32, IrType::U32, {&shader.resource(), &builder.Constant(0u), &offset, &builder.Constant(256u), &builder.Constant(0u), &builder.ConstantBool(true)}, MemoryFlags{RingMemory, 0x40u});
    static_cast<void>(builder.Emit(IrOpcode::StoreBufferU32, IrType::Void, {&shader.resource(), &builder.Constant(0u), &builder.Constant(0u), &builder.Constant(0u), &loaded, &builder.ConstantBool(true)}, MemoryFlags{OutputMemory, 0x48u}));
    GeometryLowering{}.Lower(shader.program, Points());
    const IrValue* read = nullptr;
    for (IrBlock* block : shader.program.BlockOrder()) {
        for (IrValue* inst : block->Instructions()) {
            if (inst->Opcode() == IrOpcode::GetTessellationAttribute) read = inst;
            Require(inst->Opcode() != IrOpcode::LoadBufferU32, "the ESGS ring read was left as a buffer load");
        }
    }
    Require(read != nullptr && read->Argument(0)->Resolve()->ImmediateU32() == static_cast<std::uint32_t>(TessellationAttribute::GeometryInput) && read->Argument(1)->Resolve()->ImmediateU32() == 4u, "an ESGS ring read at the ES vertex offset times 4 plus 31 shared subtractions of 8 from itself, scalar offset 256, was not lowered to dword 1 of input vertex 0");
}

template <typename Function>
bool RefusedWith(Function&& function, const std::string& reason) {
    try {
        function();
    } catch (const std::exception& error) {
        return std::string(error.what()).find(reason) != std::string::npos;
    }
    return false;
}

ShaderGeometryInputInfo LargestRing() {
    auto geometry = Points();
    geometry.maxVertices = MaxGeometryVertices;
    geometry.vertexDwords = MaxVertexDwords;
    return geometry;
}

std::vector<std::uint32_t> LowerGsVsStore(const ShaderGeometryInputInfo& geometry, std::uint32_t bytes) {
    Geometry shader;
    auto& builder = shader.builder;
    auto& base = builder.Emit(IrOpcode::TessellationBase, IrType::U32, {&builder.Constant(static_cast<std::uint32_t>(TessellationBaseKind::GsVsOffset))});
    static_cast<void>(builder.Emit(IrOpcode::StoreBufferU32, IrType::Void, {&shader.resource(), &builder.Constant(0u), &builder.Constant(bytes), &base, &builder.Constant(7u), &builder.ConstantBool(true)}, MemoryFlags{RingMemory, 0x50u}));
    GeometryLowering{}.Lower(shader.program, geometry);
    std::vector<std::uint32_t> addresses;
    for (IrBlock* block : shader.program.BlockOrder()) {
        for (IrValue* inst : block->Instructions()) {
            if (inst->Opcode() == IrOpcode::SetTessellationAttribute && inst->Argument(0)->Resolve()->ImmediateU32() == static_cast<std::uint32_t>(TessellationAttribute::GeometryRing)) addresses.push_back(inst->Argument(1)->Resolve()->ImmediateU32());
        }
    }
    return addresses;
}

void RequireLargestRingAddressed() {
    const auto lastByte = (MaxGeometryVertices * MaxVertexDwords - 1u) * 4u;
    Require(LowerGsVsStore(LargestRing(), lastByte) == std::vector<std::uint32_t>{lastByte}, "a GSVS ring store at the last dword of a 1024-vertex, 32767-dword ring was not lowered to that dword");
    Require(RefusedWith([&] { static_cast<void>(LowerGsVsStore(LargestRing(), lastByte + 4u)); }, "a GSVS ring store outside VGT_GS_VERT_ITEMSIZE times VGT_GS_MAX_VERT_OUT dwords"), "a GSVS ring store one dword past a 1024-vertex, 32767-dword ring was accepted");
    const auto exports = ParseGeometryCopyProgram(CopySlotZero, MaxGeometryVertices, MaxVertexDwords, std::nullopt);
    Require(exports.size() == 1u && exports[0].values == std::array<std::uint32_t, 4>{0u, 0u, 0u, 0u}, "a copy program read of slot 0 of a 1024-vertex, 32767-dword ring was not parsed");
    Require(RefusedWith([&] { static_cast<void>(ParseGeometryCopyProgram(CopySlotOne, MaxGeometryVertices, MaxVertexDwords, std::nullopt)); }, "which is not one of the 32767 vertex dwords of 65536 bytes each"), "a copy program read at 64 bytes was accepted for a ring whose slots are 65536 bytes");
}

void RequireWrappingRingRefused() {
    const std::string reason = "do not fit in 32-bit ring addresses";
    Require(RefusedWith([] { static_cast<void>(ParseGeometryCopyProgram(CopySlotOne, WrappingGeometryVertices, 5u, std::nullopt)); }, reason), "a copy program was parsed for a VGT_GS_MAX_VERT_OUT whose 64-byte slot stride wraps 32 bits");
    auto geometry = Points();
    geometry.maxVertices = WrappingGeometryVertices;
    Require(RefusedWith([&] { static_cast<void>(LowerGsVsStore(geometry, 0u)); }, reason), "a geometry program was lowered for a VGT_GS_MAX_VERT_OUT whose ring size wraps 32 bits");
    Require(RefusedWith([] { static_cast<void>(GeometryRingDwords(0xffffffffu, 0xffffffffu)); }, reason), "a geometry ring of 2^32-1 vertices of 2^32-1 dwords was accepted");
}

using Words = std::vector<std::uint32_t>;

Words Join(std::initializer_list<Words> parts) {
    Words code;
    for (const auto& part : parts) code.insert(code.end(), part.begin(), part.end());
    return code;
}

Words GeometryCode(const Words& body) {
    return Join({{0x34100082u, 0xe0305000u, 0x80400908u, 0xbf8c0000u}, body, {0xbf8c0000u, 0x06121300u, 0xe0704000u, 0x0c410900u, 0xbf900022u, 0xbf900012u, 0xbf810000u}});
}

Words ExportCode(const Words& body) {
    return Join({{0x7e080208u}, body, {0xbf8c0000u, 0xe0704000u, 0x08400400u, 0xbf810000u}});
}

std::string CompileRefusal(ShaderStage stage, const Words& code, std::uint32_t inputVertices) {
    alignas(256) static constexpr std::array<std::uint32_t, 64> data{};
    const auto address = reinterpret_cast<std::uintptr_t>(data.data());
    const std::array<std::uint32_t, 4> descriptor{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 256u, 0x00077facu};
    const bool geometryStage = stage == ShaderStage::Geometry;
    Words userData(geometryStage ? 12u : 8u);
    userData[0] = 0x1000u;
    if (geometryStage) userData[4] = 0x2000u;
    std::copy(descriptor.begin(), descriptor.end(), userData.end() - 4);
    const std::array<MemoryRegion, 2> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(std::span(code))}, {address, std::as_bytes(std::span(data))}}};
    static constexpr std::array<std::uint32_t, 6> capabilities{spv::CapabilityGeometry, spv::CapabilityClipDistance, spv::CapabilityGroupNonUniform, spv::CapabilityGroupNonUniformBallot, spv::CapabilityGroupNonUniformShuffle, spv::CapabilityGroupNonUniformArithmetic};
    GeometryConfiguration geometry;
    geometry.inputVertices = inputVertices;
    geometry.outputTopology = 2u;
    geometry.maxVertices = 1u;
    geometry.instances = 1u;
    geometry.esgsItemDwords = 1u;
    geometry.vertexDwords = 1u;
    geometry.exports = ParseGeometryCopyProgram(CopySlotZero, geometry.maxVertices, geometry.vertexDwords, std::nullopt);
    RecompileRequest request{};
    request.shader = {stage, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}};
    request.context.waveSize = 64u;
    request.context.userData = userData;
    request.context.vertex = ShaderVertexStageInfo{};
    request.context.memory = memory;
    request.target.vulkanVersion = 0x00401000u;
    request.target.spirvVersion = 0x00010300u;
    request.target.subgroupSize = 32u;
    request.target.supportedCapabilities = capabilities;
    request.layout.pushConstantSizeBytes = 128u;
    request.graphics.emplace();
    request.graphics->draw = {0u, inputVertices, 2u, 1u};
    request.graphics->geometry = geometry;
    request.gcnGuestShaders = true;
    request.useCache = false;
    try {
        return Recompile(request).spirv.empty() ? "no SPIR-V was produced" : "";
    } catch (const std::exception& error) {
        const std::string reason = error.what();
        return reason.substr(0u, reason.find('\n'));
    }
}

void RequireOnlyRealUsesRefused() {
    struct Case {
        const char* name;
        ShaderStage stage;
        Words code;
        const char* refusal;
        std::uint32_t inputVertices = 1u;
    };
    constexpr const char* VertexRefusal = "an ES vertex offset is used other than as an ESGS ring read address";
    constexpr const char* RingRefusal = "a geometry ring offset is used other than as a ring access offset";
    constexpr auto GeometryStage = ShaderStage::Geometry;
    constexpr auto ExportStage = ShaderStage::Vertex;
    const std::vector<Case> cases{
        {"geometry ring read over the ES vertex offset", GeometryStage, GeometryCode({0xe0305000u, 0x80400008u}), nullptr},
        {"geometry dword load over the ES vertex offset", GeometryStage, GeometryCode({0xe0300000u, 0x80020000u}), nullptr},
        {"geometry two dword load over two ES vertex offsets", GeometryStage, GeometryCode({0xe0340000u, 0x80020000u}), nullptr, 3u},
        {"geometry four dword load over three ES vertex offsets", GeometryStage, GeometryCode({0xe0380000u, 0x80020000u}), nullptr, 3u},
        {"geometry formatted load over the ES vertex offset", GeometryStage, GeometryCode({0xe0000000u, 0x80020000u}), nullptr},
        {"geometry unsigned byte load over the ES vertex offset", GeometryStage, GeometryCode({0xe0200000u, 0x80020000u}), nullptr},
        {"geometry signed short load over the ES vertex offset", GeometryStage, GeometryCode({0xe02c0000u, 0x80020000u}), nullptr},
        {"export dword load over the ESGS ring offset", ExportStage, ExportCode({0xe0300000u, 0x80010400u}), nullptr},
        {"geometry use of the ES vertex offset", GeometryStage, GeometryCode({}), VertexRefusal},
        {"geometry load that keeps the ES vertex offset on inactive lanes", GeometryStage, GeometryCode({0xbe96047eu, 0x7c221280u, 0xe0300000u, 0x80020000u, 0xbefe0416u}), VertexRefusal},
        {"geometry four dword load beside a use of the ES vertex offset", GeometryStage, GeometryCode({0x06121300u, 0xe0380000u, 0x80020000u}), VertexRefusal, 3u},
        {"export use of the ESGS ring offset", ExportStage, ExportCode({}), RingRefusal},
        {"export load that keeps the ESGS ring offset on inactive lanes", ExportStage, ExportCode({0xbe96047eu, 0x7daa0080u, 0xe0300000u, 0x80010400u, 0xbefe0416u}), RingRefusal},
    };
    std::size_t failed = 0;
    for (const auto& test : cases) {
        const auto reason = CompileRefusal(test.stage, test.code, test.inputVertices);
        const bool passed = test.refusal == nullptr ? reason.empty() : reason.find(test.refusal) != std::string::npos;
        if (passed) continue;
        ++failed;
        std::fprintf(stderr, "%s: %s\n", test.name, reason.empty() ? "compiled instead of being refused" : reason.c_str());
    }
    std::fprintf(stderr, "%zu of %zu geometry ring offset cases passed\n", cases.size() - failed, cases.size());
    Require(failed == 0u, "the geometry lowering does not tell a load over a ring offset from a use of the offset");
}

}

int main() {
    try {
        RequireSharedAddressTermsEvaluatedOnce();
        RequireLargestRingAddressed();
        RequireWrappingRingRefused();
        RequireOnlyRealUsesRefused();
        std::puts("geometry lowering tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
