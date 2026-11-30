#ifndef CORE_SHADER_RECOMPILER_SPIRVBACKEND_SPIRVOPTIMIZER_HPP
#define CORE_SHADER_RECOMPILER_SPIRVBACKEND_SPIRVOPTIMIZER_HPP

#include <spirv/unified1/spirv.hpp>
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <span>
#include <vector>

namespace ShaderRecompiler {

[[nodiscard]] std::vector<std::uint32_t> ValidateAndOptimizeSpirv(std::span<const std::uint32_t> spirv, std::uint32_t vulkanVersion, std::uint32_t spirvVersion, bool allowOffsetTextureOperand = false, bool optimize = true, bool specialize = false);
[[nodiscard]] std::uint64_t OptimizerHostThreads();

[[nodiscard]] inline std::vector<std::uint32_t> DropUnusedDescriptors(std::span<const std::uint32_t> words) {
    std::map<std::uint32_t, std::uint32_t> descriptorVariables;
    std::set<std::uint32_t> usedDescriptors;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        const auto op = static_cast<spv::Op>(words[cursor] & 0xffffu);
        if (op == spv::OpDecorate && count == 4u && words[cursor + 2u] == spv::DecorationBinding) descriptorVariables.emplace(words[cursor + 1u], words[cursor + 3u]);
        if ((op == spv::OpAccessChain || op == spv::OpInBoundsAccessChain || op == spv::OpPtrAccessChain || op == spv::OpInBoundsPtrAccessChain || op == spv::OpLoad || op == spv::OpCopyObject || op == spv::OpArrayLength) && count >= 4u) usedDescriptors.insert(words[cursor + 3u]);
        cursor += count;
    }
    const auto unused = [&](std::uint32_t id) { return descriptorVariables.contains(id) && !usedDescriptors.contains(id); };
    std::vector<std::uint32_t> compact(words.begin(), words.begin() + 5);
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        const auto op = static_cast<spv::Op>(words[cursor] & 0xffffu);
        if (op == spv::OpEntryPoint) {
            const auto start = compact.size();
            std::size_t interfaceIndex = 3u;
            for (; interfaceIndex < count; ++interfaceIndex) {
                const auto word = words[cursor + interfaceIndex];
                if ((word & 0xffu) == 0u || (word & 0xff00u) == 0u || (word & 0xff0000u) == 0u || (word & 0xff000000u) == 0u) { ++interfaceIndex; break; }
            }
            compact.insert(compact.end(), words.begin() + cursor, words.begin() + cursor + interfaceIndex);
            for (auto index = interfaceIndex; index < count; ++index) if (!unused(words[cursor + index])) compact.push_back(words[cursor + index]);
            compact[start] = (static_cast<std::uint32_t>(compact.size() - start) << 16u) | spv::OpEntryPoint;
        } else if (!((op == spv::OpVariable && unused(words[cursor + 2u])) || ((op == spv::OpDecorate || op == spv::OpName) && unused(words[cursor + 1u])))) {
            compact.insert(compact.end(), words.begin() + cursor, words.begin() + cursor + count);
        }
        cursor += count;
    }
    return compact;
}

[[nodiscard]] inline std::vector<std::uint32_t> FinishSpecializedSpirv(std::span<const std::uint32_t> words, std::uint32_t vulkanVersion, std::uint32_t spirvVersion, bool allowOffsetTextureOperand, bool specialize) {
#if ANYPS5_ENABLE_SPIRV_TOOLS
    const auto optimized = ValidateAndOptimizeSpirv(words, vulkanVersion, spirvVersion, allowOffsetTextureOperand, true, specialize);
    return ValidateAndOptimizeSpirv(DropUnusedDescriptors(optimized), vulkanVersion, spirvVersion, allowOffsetTextureOperand, false);
#else
    static_cast<void>(vulkanVersion);
    static_cast<void>(spirvVersion);
    static_cast<void>(allowOffsetTextureOperand);
    static_cast<void>(specialize);
    return DropUnusedDescriptors(words);
#endif
}

}

#endif
