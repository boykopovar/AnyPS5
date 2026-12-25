#ifndef CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVCULLDISTANCES_HPP
#define CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVCULLDISTANCES_HPP

#include "SpirvBackend/SpirvModule.hpp"
#include <cstdint>
#include <spirv/unified1/spirv.hpp>
#include <vector>

namespace ShaderRecompiler {

class PrimitiveCullDistances {
public:
    PrimitiveCullDistances(SpirvModule& module, std::uint32_t count, std::vector<std::uint32_t>& interfaces) : module(module), count(count) {
        if (count == 0u) return;
        module.EmitCapability(spv::CapabilityCullDistance);
        uintType = module.Type(spv::OpTypeInt, 32u, 0u);
        floatType = module.Type(spv::OpTypeFloat, 32u);
        const auto vertexType = module.Type(spv::OpTypeArray, floatType, Index(count));
        const auto primitiveType = module.Type(spv::OpTypeArray, vertexType, Index(Vertices));
        variable = module.DefineGlobalVariable(module.Type(spv::OpTypePointer, spv::StorageClassInput, primitiveType), spv::StorageClassInput);
        module.AddAnnotation(spv::OpDecorate, variable, spv::DecorationBuiltIn, spv::BuiltInCullDistance);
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
