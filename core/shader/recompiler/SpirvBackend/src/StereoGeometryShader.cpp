#include "Recompiler.hpp"
#include "IntermediateRepresentation/IrMetadata/StageIO.hpp"
#include "SpirvBackend/SpirvClipDistances.hpp"
#include "SpirvBackend/SpirvModule.hpp"
#include "SpirvBackend/SpirvVertexLayer.hpp"
#if ANYPS5_ENABLE_SPIRV_TOOLS
#include "SpirvBackend/SpirvOptimizer.hpp"
#endif
#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

namespace ShaderRecompiler {
namespace {

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error("Stereo geometry SPIR-V: " + message);
}

bool HasCapability(const SpirvTarget& target, spv::Capability capability) {
    return std::find(target.supportedCapabilities.begin(), target.supportedCapabilities.end(), capability) != target.supportedCapabilities.end();
}

std::uint32_t StereoXLocation(const RecompileResult& vertex) {
    std::uint32_t location = 0u;
    for (const auto parameter : vertex.parameterExports) location = std::max(location, parameter + 1u);
    return location;
}

bool WritesLocation(std::span<const std::uint32_t> words, std::uint32_t location) {
    std::vector<std::uint32_t> decorated;
    for (std::size_t offset = 5; offset < words.size();) {
        const auto count = words[offset] >> 16u;
        if (count == 0u || offset + count > words.size()) break;
        const auto opcode = words[offset] & 0xffffu;
        if (opcode == spv::OpDecorate && count == 4u && words[offset + 2] == spv::DecorationLocation && words[offset + 3] == location) decorated.push_back(words[offset + 1]);
        if (opcode == spv::OpVariable && count >= 4u && words[offset + 3] == spv::StorageClassOutput && std::find(decorated.begin(), decorated.end(), words[offset + 2]) != decorated.end()) return true;
        offset += count;
    }
    return false;
}

bool DeclaresCapability(std::span<const std::uint32_t> words, spv::Capability capability) {
    for (std::size_t offset = 5; offset + 1u < words.size() && words[offset] == ((2u << 16u) | spv::OpCapability); offset += 2u) {
        if (words[offset + 1u] == capability) return true;
    }
    return false;
}

class StereoGeometryEmitter {
public:
    StereoGeometryEmitter(std::uint32_t version, std::uint32_t clipDistances) : builder(version), clipDistances(clipDistances) {
        builder.AddMemoryModel(spv::AddressingModelLogical, spv::MemoryModelGLSL450);
        voidType = builder.Type(spv::OpTypeVoid);
        boolType = builder.Type(spv::OpTypeBool);
        uintType = builder.Type(spv::OpTypeInt, 32u, 0u);
        intType = builder.Type(spv::OpTypeInt, 32u, 1u);
        floatType = builder.Type(spv::OpTypeFloat, 32u);
        vec4FloatType = builder.Type(spv::OpTypeVector, floatType, 4u);
        vertexArrayType = builder.Type(spv::OpTypeArray, vec4FloatType, constant(uintType, 3u));
        floatArrayType = builder.Type(spv::OpTypeArray, floatType, constant(uintType, 3u));
        functionType = builder.Type(spv::OpTypeFunction, voidType);
        perVertexType = builder.DecoratedType(spv::OpTypeStruct, {{spv::OpMemberDecorate, {0u, spv::DecorationBuiltIn, spv::BuiltInPosition}}, {spv::OpDecorate, {spv::DecorationBlock}}}, vec4FloatType);
        if (clipDistances != 0u) clipArrayType = builder.Type(spv::OpTypeArray, floatType, constant(uintType, clipDistances));
    }

    std::vector<std::uint32_t> Emit(const std::vector<std::uint32_t>& parameters, std::uint32_t stereoXLocation, std::uint32_t viewportOffset) {
        builder.EmitCapability(spv::CapabilityShader);
        builder.EmitCapability(spv::CapabilityGeometry);
        builder.EmitCapability(spv::CapabilityMultiViewport);
        if (clipDistances != 0u) builder.EmitCapability(spv::CapabilityClipDistance);
        main = result(spv::OpFunction, voidType, spv::FunctionControlMaskNone, functionType);
        builder.AddExecutionMode(main, spv::ExecutionModeTriangles);
        builder.AddExecutionMode(main, spv::ExecutionModeInvocations, 2u);
        builder.AddExecutionMode(main, spv::ExecutionModeOutputTriangleStrip);
        builder.AddExecutionMode(main, spv::ExecutionModeOutputVertices, 3u);

        const auto glIn = addInterface(spv::StorageClassInput, builder.Type(spv::OpTypeArray, perVertexType, constant(uintType, 3u)));
        const auto invocationId = addInterface(spv::StorageClassInput, intType);
        decorate(invocationId, spv::DecorationBuiltIn, spv::BuiltInInvocationId);
        const auto stereoX = addInterface(spv::StorageClassInput, floatArrayType);
        decorate(stereoX, spv::DecorationLocation, stereoXLocation);
        std::vector<std::uint32_t> inputs;
        std::vector<std::uint32_t> outputs;
        for (const auto location : parameters) {
            inputs.push_back(addInterface(spv::StorageClassInput, vertexArrayType));
            decorate(inputs.back(), spv::DecorationLocation, location);
            outputs.push_back(addInterface(spv::StorageClassOutput, vec4FloatType));
            decorate(outputs.back(), spv::DecorationLocation, location);
        }
        const auto position = addInterface(spv::StorageClassOutput, vec4FloatType);
        decorate(position, spv::DecorationBuiltIn, spv::BuiltInPosition);
        const auto viewport = addInterface(spv::StorageClassOutput, uintType);
        decorate(viewport, spv::DecorationBuiltIn, spv::BuiltInViewportIndex);
        std::uint32_t clipIn = 0u;
        std::uint32_t clipOut = 0u;
        if (clipDistances != 0u) {
            clipIn = addInterface(spv::StorageClassInput, builder.Type(spv::OpTypeArray, clipArrayType, constant(uintType, 3u)));
            decorate(clipIn, spv::DecorationBuiltIn, spv::BuiltInClipDistance);
            clipOut = addInterface(spv::StorageClassOutput, clipArrayType);
            decorate(clipOut, spv::DecorationBuiltIn, spv::BuiltInClipDistance);
        }
        builder.EmitEntryPoint(spv::ExecutionModelGeometry, main, "main", interfaces);
        builder.AddFunction(spv::OpLabel, builder.AllocateId());

        const auto ptrInputVec4 = builder.Type(spv::OpTypePointer, spv::StorageClassInput, vec4FloatType);
        const auto ptrInputFloat = builder.Type(spv::OpTypePointer, spv::StorageClassInput, floatType);
        const auto ptrInputClip = clipDistances != 0u ? builder.Type(spv::OpTypePointer, spv::StorageClassInput, clipArrayType) : 0u;
        const auto secondEye = result(spv::OpINotEqual, boolType, load(intType, invocationId), constant(intType, 0u));
        const auto viewportIndex = result(spv::OpSelect, uintType, secondEye, constant(uintType, viewportOffset), constant(uintType, 0u));
        for (std::uint32_t vertex = 0; vertex < 3u; ++vertex) {
            const auto clipPosition = load(vec4FloatType, result(spv::OpAccessChain, ptrInputVec4, glIn, constant(intType, vertex), constant(intType, 0u)));
            const auto firstX = result(spv::OpCompositeExtract, floatType, clipPosition, 0u);
            const auto secondX = load(floatType, result(spv::OpAccessChain, ptrInputFloat, stereoX, constant(intType, vertex)));
            const auto x = result(spv::OpSelect, floatType, secondEye, secondX, firstX);
            store(position, result(spv::OpCompositeInsert, vec4FloatType, x, clipPosition, 0u));
            store(viewport, viewportIndex);
            if (clipDistances != 0u) store(clipOut, load(clipArrayType, result(spv::OpAccessChain, ptrInputClip, clipIn, constant(intType, vertex))));
            for (std::size_t i = 0; i < inputs.size(); ++i) store(outputs[i], load(vec4FloatType, result(spv::OpAccessChain, ptrInputVec4, inputs[i], constant(intType, vertex))));
            builder.AddFunction(spv::OpEmitVertex);
        }
        builder.AddFunction(spv::OpEndPrimitive);
        builder.AddFunction(spv::OpReturn);
        builder.AddFunction(spv::OpFunctionEnd);
        return builder.Finalize();
    }

private:
    SpirvModule builder;
    std::vector<std::uint32_t> interfaces;
    std::uint32_t main = 0;
    std::uint32_t voidType = 0;
    std::uint32_t boolType = 0;
    std::uint32_t uintType = 0;
    std::uint32_t intType = 0;
    std::uint32_t floatType = 0;
    std::uint32_t vec4FloatType = 0;
    std::uint32_t vertexArrayType = 0;
    std::uint32_t floatArrayType = 0;
    std::uint32_t functionType = 0;
    std::uint32_t perVertexType = 0;
    std::uint32_t clipDistances = 0;
    std::uint32_t clipArrayType = 0;

    std::uint32_t constant(std::uint32_t type, std::uint32_t value) { return builder.Constant(spv::OpConstant, type, value); }

    template <typename... TArgs>
    std::uint32_t result(spv::Op opcode, std::uint32_t type, TArgs... operands) {
        const auto id = builder.AllocateId();
        builder.AddFunction(opcode, type, id, operands...);
        return id;
    }

    std::uint32_t load(std::uint32_t type, std::uint32_t pointer) { return result(spv::OpLoad, type, pointer); }

    void store(std::uint32_t pointer, std::uint32_t value) { builder.AddFunction(spv::OpStore, pointer, value); }

    void decorate(std::uint32_t target, spv::Decoration decoration, std::uint32_t value) { builder.AddAnnotation(spv::OpDecorate, target, decoration, value); }

    std::uint32_t addInterface(spv::StorageClass storage, std::uint32_t type) {
        const auto variable = builder.DefineGlobalVariable(builder.Type(spv::OpTypePointer, storage, type), storage);
        interfaces.push_back(variable);
        return variable;
    }
};

struct SharedStereoGeometryShaders {
    std::mutex mutex;
    std::map<std::tuple<std::uint64_t, std::uint64_t, std::uint64_t, std::uint32_t>, std::shared_ptr<const RecompileResult>> shaders;
};

SharedStereoGeometryShaders& sharedStereoGeometryShaders() {
    static auto& shared = *new SharedStereoGeometryShaders;
    return shared;
}

}

bool StereoGeometryRoute(const RecompileResult& vertex, const SpirvTarget& target, const std::optional<GeometryStageLimits>& limits) {
    if (!limits || !HasCapability(target, spv::CapabilityGeometry) || !HasCapability(target, spv::CapabilityMultiViewport)) return false;
    if (target.spirvVersion < 0x00010300u || target.spirvVersion > 0x00010500u) return false;
    const auto words = vertex.spirv.Words();
    const auto stereoXLocation = StereoXLocation(vertex);
    if (stereoXLocation > MaxStereoXLocation || !WritesLocation(words, stereoXLocation)) return false;
    if (DeclaresCapability(words, spv::CapabilityCullDistance)) return false;
    std::uint32_t clipDistances = 0u;
    try {
        clipDistances = VertexClipDistanceCount(words);
    } catch (const std::runtime_error&) {
        return false;
    }
    if (clipDistances != 0u && !HasCapability(target, spv::CapabilityClipDistance)) return false;
    try {
        if (FindVertexLayerOutput(words)) return false;
    } catch (const std::runtime_error&) {
        return false;
    }
    const auto components = 4u + clipDistances + 4u * static_cast<std::uint32_t>(vertex.parameterExports.size());
    return limits->maxGeometryOutputVertices >= 3u && components + 1u <= limits->maxGeometryOutputComponents && 3u * (components + 1u) <= limits->maxGeometryTotalOutputComponents && 4u * (stereoXLocation + 1u) + clipDistances + 6u <= limits->maxGeometryInputComponents;
}

RecompileResult BuildStereoGeometryShader(const RecompileResult& vertex, std::uint32_t viewportOffset, const SpirvTarget& target, const std::optional<GeometryStageLimits>& limits) {
    require(StereoGeometryRoute(vertex, target, limits), "the vertex shader or the device cannot draw the second eye through a geometry stage");
    require(viewportOffset > 0u && viewportOffset < 16u, "the second eye's viewport offset is out of range");
    std::vector<std::uint32_t> parameters(vertex.parameterExports.begin(), vertex.parameterExports.end());
    std::sort(parameters.begin(), parameters.end());
    parameters.erase(std::unique(parameters.begin(), parameters.end()), parameters.end());
    RecompileResult result;
    result.spirv = StereoGeometryEmitter(target.spirvVersion, VertexClipDistanceCount(vertex.spirv.Words())).Emit(parameters, StereoXLocation(vertex), viewportOffset);
#if ANYPS5_ENABLE_SPIRV_TOOLS
    result.spirv = ValidateAndOptimizeSpirv(result.spirv, target.vulkanVersion, target.spirvVersion);
#endif
    return result;
}

std::shared_ptr<const RecompileResult> SharedStereoGeometryShader(const RecompileResult& vertex, std::uint32_t viewportOffset, const SpirvTarget& target, const std::optional<GeometryStageLimits>& limits) {
    const auto hash = vertex.spirv.ContentHash();
    auto& shared = sharedStereoGeometryShaders();
    std::lock_guard lock(shared.mutex);
    const std::tuple key{vertex.variantId, hash.low, hash.high, viewportOffset};
    if (const auto found = shared.shaders.find(key); found != shared.shaders.end()) return found->second;
    std::shared_ptr<RecompileResult> shader;
    if (StereoGeometryRoute(vertex, target, limits)) {
        shader = std::make_shared<RecompileResult>(BuildStereoGeometryShader(vertex, viewportOffset, target, limits));
        shader->variantId = NextVariantId();
    }
    return shared.shaders.emplace(key, std::move(shader)).first->second;
}

std::size_t SharedStereoGeometryShaderCount() {
    auto& shared = sharedStereoGeometryShaders();
    std::lock_guard lock(shared.mutex);
    return shared.shaders.size();
}

}
