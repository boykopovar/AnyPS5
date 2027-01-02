#include "SpirvBackend/SpirvSpecializedFinalStep.hpp"
#include <spirv-tools/libspirv.hpp>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <vector>

int main() {
    try {
        const std::string source = R"(OpCapability Shader
OpMemoryModel Logical GLSL450
OpEntryPoint GLCompute %main "main"
OpExecutionMode %main LocalSize 1 1 1
%void = OpTypeVoid
%fn = OpTypeFunction %void
%uint = OpTypeInt 32 0
%one = OpConstant %uint 1
%ptr = OpTypePointer Function %uint
%main = OpFunction %void None %fn
%entry = OpLabel
%local = OpVariable %ptr Function
OpStore %local %one
%value = OpLoad %uint %local
OpReturn
OpFunctionEnd
)";
        std::vector<std::uint32_t> words;
        spvtools::SpirvTools tools(SPV_ENV_VULKAN_1_1);
        if (!tools.Assemble(source, &words)) {
            std::fprintf(stderr, "cannot assemble the final step fixture\n");
            return EXIT_FAILURE;
        }
        const auto first = ShaderRecompiler::ValidateAndOptimizeSpirv(words, 0x00401000u, 0x00010300u);
        const auto second = ShaderRecompiler::ValidateAndOptimizeSpirv(words, 0x00401000u, 0x00010300u);
        const auto finished = ShaderRecompiler::FinishSpecializedSpirv(words, 0x00401000u, 0x00010300u, false, true);
        if (finished.empty() || finished != ShaderRecompiler::FinishSpecializedSpirv(words, 0x00401000u, 0x00010300u, false, true)) {
            std::fprintf(stderr, "the specialized module finish linked from the final step's sources alone is not deterministic\n");
            return EXIT_FAILURE;
        }
        if (first.empty() || first != second || first == words) {
            std::fprintf(stderr, "the final step linked from its own sources alone is not a deterministic optimisation (%zu words in, %zu and %zu out)\n", words.size(), first.size(), second.size());
            return EXIT_FAILURE;
        }
        std::printf("the final step links from shader_cache_final_step_sources alone and gives the same %zu words twice\n", first.size());
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return EXIT_FAILURE;
    }
}
