#ifndef CORE_SHADER_RECOMPILIER_OPTIMIZATION_INCLUDE_OPTIMIZATION_PIXELSCRATCHLOWERER_HPP
#define CORE_SHADER_RECOMPILIER_OPTIMIZATION_INCLUDE_OPTIMIZATION_PIXELSCRATCHLOWERER_HPP

#include "IntermediateRepresentation/IrProgram.hpp"
#include <cstdint>

namespace ShaderRecompiler {

struct PixelScratchLayout {
    std::uint32_t offsetSgpr = 0;
    std::uint32_t waveSize = 64;
    std::uint32_t laneDwords = 0;
    std::uint32_t maxLaneDwords = 0;
};

struct PixelScratchLoweringStats {
    std::uint32_t loweredAccesses = 0;
    std::uint32_t zeroedOffsets = 0;
};

class PixelScratchLowerer {
public:
    [[nodiscard]] PixelScratchLoweringStats Lower(IrProgram& program, const PixelScratchLayout& layout) const;
};

}

#endif