#ifndef CORE_SHADER_RECOMPILER_OPTIMIZATION_TESSELLATIONREFUSAL_HPP
#define CORE_SHADER_RECOMPILER_OPTIMIZATION_TESSELLATIONREFUSAL_HPP

#include <stdexcept>

namespace ShaderRecompiler {

class TessellationRefusal : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

} // namespace ShaderRecompiler

#endif
