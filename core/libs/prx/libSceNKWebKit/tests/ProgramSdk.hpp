#pragma once

#include "tests/ProcessParametersFixture.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>

namespace ProgramSdk {

inline constexpr std::uint32_t Sdk300 = 0x03000000;
inline constexpr std::uint32_t Sdk800 = 0x08000000;
inline constexpr std::uint32_t Sdk900 = 0x09000000;

inline std::array<std::byte, 0x60> processParameters{};

inline void Use(std::uint32_t version) {
    std::memcpy(processParameters.data() + 0x14, &version, sizeof(version));
}

inline void Install() {
    if (!ProcessParametersFixture::Install(processParameters.data(), processParameters.size())) throw std::runtime_error("cannot install process parameters");
}

}  // namespace ProgramSdk
