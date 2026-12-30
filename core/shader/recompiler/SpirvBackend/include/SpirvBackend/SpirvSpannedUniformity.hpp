#ifndef CORE_SHADER_RECOMPILER_SPIRVSPANNEDUNIFORMITY_HPP
#define CORE_SHADER_RECOMPILER_SPIRVSPANNEDUNIFORMITY_HPP

#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace ShaderRecompiler {

[[nodiscard]] bool SpannedSnapshotLoadsEnabled(const char* optOut);

[[nodiscard]] std::optional<std::string> SpannedBarrierInDivergentFlow(std::span<const std::uint32_t> words, std::span<const std::uint32_t> snapshotVariables = {}, bool unreachableExits = true, std::span<const std::uint32_t> inlinedFunctions = {});
[[nodiscard]] std::optional<std::string> SubgroupBarrierInDivergentFlow(std::span<const std::uint32_t> words, std::uint32_t barrierScope, std::span<const std::uint32_t> snapshotVariables = {}, std::span<const std::uint32_t> inlinedFunctions = {});

[[nodiscard]] std::optional<std::string> SpannedUnreachableOutsideSpecializedSwitch(std::span<const std::uint32_t> words);

}

#endif
