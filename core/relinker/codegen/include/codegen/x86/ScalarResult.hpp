#ifndef CODEGEN_X86_SCALARRESULT_HPP
#define CODEGEN_X86_SCALARRESULT_HPP

#include <cstdint>
#include <span>

namespace Codegen {

[[nodiscard]] bool IsScalarResult(std::span<const std::uint8_t> instruction);
[[nodiscard]] bool ReloadFollowsScalarResult(std::span<const std::uint8_t> instruction, std::span<const std::uint8_t> following);

}

#endif
