#ifndef CORE_SHADER_RECOMPILIER_INCLUDE_SHADER_RECOMPILIER_TEXELOFFSETLIMITS_HPP
#define CORE_SHADER_RECOMPILIER_INCLUDE_SHADER_RECOMPILIER_TEXELOFFSETLIMITS_HPP

#include <cstdint>

namespace ShaderRecompiler {

struct TexelOffsetLimits {
    std::int32_t minSample = -32;
    std::int32_t maxSample = 31;
    std::int32_t minGather = -32;
    std::int32_t maxGather = 31;
    float maxLodBias = 15.0f;

    bool operator==(const TexelOffsetLimits& other) const = default;
};

}

#endif
