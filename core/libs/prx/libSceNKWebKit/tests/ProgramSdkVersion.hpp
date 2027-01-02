#pragma once

#include "tests/ProcessParametersFixture.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ProgramSdkVersion {

inline std::array<std::byte, 0x60> processParameters{};

inline void Set(std::uint32_t version) {
    static const bool isInstalled = ProcessParametersFixture::Install(processParameters.data(), processParameters.size());
    if (!isInstalled) {
        std::fprintf(stderr, "Process parameters are not installed\n");
        std::abort();
    }
    std::memcpy(processParameters.data() + 0x14, &version, sizeof(version));
}

}  // namespace ProgramSdkVersion
