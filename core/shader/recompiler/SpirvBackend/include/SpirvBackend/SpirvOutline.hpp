#ifndef CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVOUTLINE_HPP
#define CORE_SHADER_RECOMPILIER_SPIRVBACKEND_INCLUDE_SPIRVBACKEND_SPIRVOUTLINE_HPP

#include "SpirvBackend/SpirvEmitterState.hpp"
#include <cstddef>
#include <cstdint>

namespace ShaderRecompiler {

class SpirvOutline {
public:
    explicit SpirvOutline(SpirvEmitterState& state);
    ~SpirvOutline();
    SpirvOutline(const SpirvOutline&) = delete;
    SpirvOutline& operator=(const SpirvOutline&) = delete;
    bool End(std::uint32_t resultType, std::uint32_t result);

private:
    SpirvEmitterState& state;
    std::uint32_t label = 0;
    std::size_t deferredPhis = 0;
    bool active = false;
};

}

#endif
