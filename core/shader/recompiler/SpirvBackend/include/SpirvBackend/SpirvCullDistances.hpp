#ifndef CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVCULLDISTANCES_HPP
#define CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVCULLDISTANCES_HPP

#include "SpirvBackend/SpirvClipDistances.hpp"
#include "SpirvBackend/SpirvModule.hpp"
#include "SpirvBackend/SpirvVertexLayer.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <spirv/unified1/spirv.hpp>
#include <stdexcept>
#include <vector>

namespace ShaderRecompiler {

struct VertexCullDistances {
    std::uint32_t count = 0u;
    std::uint32_t location = 0u;
    std::size_t decoration = 0u;

    [[nodiscard]] std::uint32_t LocationEnd() const { return location + count; }
};

[[nodiscard]] inline VertexCullDistances FindVertexCullDistances(std::span<const std::uint32_t> words) {
    const auto count = VertexDistanceCount(words, spv::BuiltInCullDistance, "gl_CullDistance");
    if (count == 0u) return {};
    std::size_t decoration = 5;
    while (words[decoration] != ((4u << 16u) | spv::OpDecorate) || words[decoration + 2] != spv::DecorationBuiltIn || words[decoration + 3] != spv::BuiltInCullDistance) decoration += words[decoration] >> 16u;
    auto used = UsedVertexOutputLocations(words);
    if (const auto layer = FindVertexLayerOutput(words)) used[layer->location] = true;
    const auto first = std::search_n(used.begin(), used.end(), count, false);
    if (first == used.end()) throw std::runtime_error("Cull distances: no free locations for the vertex gl_CullDistance");
    return {count, static_cast<std::uint32_t>(first - used.begin()), decoration};
}

[[nodiscard]] inline std::vector<std::uint32_t> RelocateVertexOutputs(std::span<const std::uint32_t> words) {
    const auto cull = FindVertexCullDistances(words);
    auto relocated = RelocateVertexLayerOutput(words);
    if (cull.count == 0u) return relocated;
    if (relocated.empty()) relocated.assign(words.begin(), words.end());
    relocated[cull.decoration + 2] = spv::DecorationLocation;
    relocated[cull.decoration + 3] = cull.location;
    return relocated;
}

class PrimitiveCullDistances {
public:
    PrimitiveCullDistances(SpirvModule& module, const VertexCullDistances& distances, std::vector<std::uint32_t>& interfaces) : module(module), count(distances.count) {
        if (count == 0u) return;
        uintType = module.Type(spv::OpTypeInt, 32u, 0u);
        floatType = module.Type(spv::OpTypeFloat, 32u);
        const auto vertexType = module.Type(spv::OpTypeArray, floatType, Index(count));
        const auto primitiveType = module.Type(spv::OpTypeArray, vertexType, Index(Vertices));
        variable = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassInput, primitiveType), spv::StorageClassInput);
        module.AddAnnotation(spv::OpDecorate, variable, spv::DecorationLocation, distances.location);
        interfaces.push_back(variable);
    }

    [[nodiscard]] bool Present() const { return count != 0u; }

    [[nodiscard]] std::uint32_t EmitDiscarded() {
        const auto boolType = module.Type(spv::OpTypeBool);
        const auto pointerType = module.Type(spv::OpTypePointer, spv::StorageClassInput, floatType);
        const auto zero = module.Constant(spv::OpConstant, floatType, 0u);
        std::uint32_t discarded = 0u;
        for (std::uint32_t distance = 0; distance < count; ++distance) {
            std::uint32_t outside = 0u;
            for (std::uint32_t vertex = 0; vertex < Vertices; ++vertex) {
                const auto value = Result(spv::OpLoad, floatType, Result(spv::OpAccessChain, pointerType, variable, Index(vertex), Index(distance)));
                const auto below = Result(spv::OpFOrdLessThan, boolType, value, zero);
                outside = outside == 0u ? below : Result(spv::OpLogicalAnd, boolType, outside, below);
            }
            discarded = discarded == 0u ? outside : Result(spv::OpLogicalOr, boolType, discarded, outside);
        }
        return discarded;
    }

private:
    static constexpr std::uint32_t Vertices = 3u;

    SpirvModule& module;
    std::uint32_t count;
    std::uint32_t uintType = 0u;
    std::uint32_t floatType = 0u;
    std::uint32_t variable = 0u;

    std::uint32_t Index(std::uint32_t value) { return module.Constant(spv::OpConstant, uintType, value); }

    template <typename... TArgs>
    std::uint32_t Result(spv::Op opcode, std::uint32_t type, TArgs... operands) {
        const auto id = module.AllocateId();
        module.AddFunction(opcode, type, id, operands...);
        return id;
    }
};

}

#endif
