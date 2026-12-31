#ifndef CORE_SHADER_RECOMPILIER_TRANSLATION_INCLUDE_TRANSLATION_INSTRUCTIONTRANSLATOR_HPP
#define CORE_SHADER_RECOMPILIER_TRANSLATION_INCLUDE_TRANSLATION_INSTRUCTIONTRANSLATOR_HPP

#include "ControlFlow/ControlFlowGraph.hpp"
#include "RdnaDecoder/RdnaProgram.hpp"
#include "IntermediateRepresentation/IrBuilder.hpp"
#include "IntermediateRepresentation/IrProgram.hpp"
#include "Optimization/ShaderStageInputInfo.hpp"
#include "Translation/EmbeddedVertexFetch.hpp"
#include "SplitStateAbi.hpp"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace ShaderRecompiler {

enum class ShaderStageKind {
    Compute,
    Vertex,
    Pixel,
    Unknown,
    Fetch,
    Mesh,
    Local,
    TessellationControl,
    TessellationEvaluation
};

struct TranslateOptions {
    ShaderStageKind stage = ShaderStageKind::Unknown;
    std::uint32_t waveSize = 64;
    std::uint32_t userDataBaseRegister = 0;
    std::uint32_t userDataCount = 64;
    std::uint32_t scratchDwords = 0;
    std::uint32_t scratchOffsetSgpr = 0;
    std::uint32_t sharedVectorBase = 0;
    std::uint32_t sharedVectorCount = 0;
    std::uint32_t sharedMemoryBytes = 0;
    std::uint64_t shaderHash = 0;
    bool fragmentShaderBarycentricEnabled = false;
    std::uint32_t hostInterpolatedInputs = 0;
    bool interpolationFunctions = false;
    bool hostInterpolationOffsets = false;
    bool nativeFloat16 = false;
    bool float32FlushToZero = false;
    bool float32FlushDeclared = false;
    bool float32DenormPreserve = false;
    bool float64 = false;
    bool gcnLegacyVertexInputs = false;
    bool nativeFloat16Fma = false;
    bool float16HostNans = false;
    bool nativeInteger16 = false;
    bool bufferLoadsIgnorePrevious = false;
    std::optional<ShaderFloatMode> floatMode;
    ShaderStageInputInfo inputInfo;
    const EmbeddedFetchPlan* embeddedFetch = nullptr;
    const SplitStateAbi::Plan* splitState = nullptr;
    std::span<const std::uint32_t> liftedOffsets;
};

[[nodiscard]] bool NanSpeculationRestorable(const IrBlock& block, std::size_t firstInstruction);
[[nodiscard]] bool NanSpeculationLaneLocal(const IrBlock& block, std::size_t firstInstruction);

class InstructionTranslator {
public:
    [[nodiscard]] IrProgram Translate(const RdnaProgram& decoded, const ControlFlowGraph& cfg, const TranslateOptions& options) const;
};

}

#endif