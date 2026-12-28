#pragma once

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace NKWebKit {

inline bool ProgramBuiltBefore(std::uint32_t sdkVersion) {
    constexpr std::size_t prosperoSdkVersionOffset = 0x14;
    static const auto* const parameters = ProgramParameters();
    std::uint32_t programSdkVersion;
    std::memcpy(&programSdkVersion, parameters + prosperoSdkVersionOffset, sizeof(programSdkVersion));
    return programSdkVersion && programSdkVersion < sdkVersion;
}

}  // namespace NKWebKit
