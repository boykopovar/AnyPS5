#pragma once

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <cstdint>

namespace NKWebKit::WtfAbi {

enum class UTF8ConversionError : std::uint32_t { None, OutOfMemory, IllegalSource, SourceExhausted };

inline std::uint32_t ProgramNumber(UTF8ConversionError error) {
    const auto number = static_cast<std::uint32_t>(error);
    return ProgramWebKitVersion() == WebKitVersion::V616 ? number - 1 : number;
}

}  // namespace NKWebKit::WtfAbi
