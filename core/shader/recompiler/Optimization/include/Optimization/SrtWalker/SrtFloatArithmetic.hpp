#ifndef CORE_SHADER_RECOMPILIER_OPTIMIZATION_SRTWALKER_SRTFLOATARITHMETIC_HPP
#define CORE_SHADER_RECOMPILIER_OPTIMIZATION_SRTWALKER_SRTFLOATARITHMETIC_HPP

#include <algorithm>
#include <array>
#include <cstdint>

namespace ShaderRecompiler::Detail {

inline std::uint32_t PropagateNanF32(const std::array<std::uint64_t, 6>& arguments) {
    const auto isNan = [](std::uint32_t bits) { return (bits & 0x7fffffffu) > 0x7f800000u; };
    const auto flags = static_cast<std::uint32_t>(arguments[1]);
    const bool quiet = (flags & 1u) != 0u;
    const auto count = std::min<std::uint32_t>(flags >> 1u, 3u);
    auto bits = static_cast<std::uint32_t>(arguments[0]);
    if (isNan(bits)) bits = 0xffc00000u;
    for (auto index = count; index-- > 0u;) {
        const auto source = static_cast<std::uint32_t>(arguments[3u + index]);
        const bool invalid = index == 2u && count == 3u && arguments[2] != 0u;
        if (isNan(source) && !invalid) bits = quiet ? source | 0x400000u : source;
    }
    return bits;
}

}

#endif
