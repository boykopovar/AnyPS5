#pragma once

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace Jsc::WtfAbi {

enum class StringBuilderProgram { Unknown, Legacy, Current };

inline StringBuilderProgram GetStringBuilderProgram() {
    constexpr std::size_t prosperoSdkVersionOffset = 0x14;
    static const auto* const parameters = NKWebKit::ProgramParameters();
    std::uint32_t sdkVersion;
    std::memcpy(&sdkVersion, parameters + prosperoSdkVersionOffset, sizeof(sdkVersion));
    if (!sdkVersion) return StringBuilderProgram::Unknown;
    return NKWebKit::ProgramWebKitVersion() == NKWebKit::WebKitVersion::V610 ? StringBuilderProgram::Legacy : StringBuilderProgram::Current;
}

}  // namespace Jsc::WtfAbi
