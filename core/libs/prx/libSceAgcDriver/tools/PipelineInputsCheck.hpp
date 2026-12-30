#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_TOOLS_PIPELINEINPUTSCHECK_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_TOOLS_PIPELINEINPUTSCHECK_HPP

#include "ControlFlow/RequestSerializer.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include <cstddef>
#include <filesystem>
#include <span>

namespace AgcDriver::Tools {

struct DecodedPipelineInput {
    ShaderRecompiler::DeserializedRequest decoded;
    bool gcnGuestShaders = false;
};

[[nodiscard]] DecodedPipelineInput DecodePipelineInput(const Graphics::PipelineInputRequest& input);
[[nodiscard]] ShaderRecompiler::RecompileResult RetranslatePrepared(const ShaderRecompiler::RecompileRequest& request, std::span<const Graphics::PipelineInputImageView> views);

struct PipelineInputsCheckOptions {
    std::filesystem::path inputs;
    std::filesystem::path journal;
};

struct PipelineInputsCheckReport {
    bool readable = false;
    std::size_t compute = 0;
    std::size_t matched = 0;
    std::size_t graphics = 0;
    std::size_t graphicsMatched = 0;
    std::size_t graphicsSubstituted = 0;
    std::size_t portable = 0;
};

[[nodiscard]] PipelineInputsCheckReport CheckPipelineInputs(const PipelineInputsCheckOptions& options);

}

#endif
