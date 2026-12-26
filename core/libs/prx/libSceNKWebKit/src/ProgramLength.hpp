#pragma once

#include "prx/libSceNKWebKit/include/RegionExports.hpp"
#include "prx/libSceNKWebKit/src/LegacyLengthAbi.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <bit>

namespace WebCore {

inline Length FromProgramLength(const Length& stored) {
    if (NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V610) return stored;
    const auto legacy = std::bit_cast<LegacyLength>(stored);
    Length length(legacy.m_intValue, static_cast<LengthType>(legacy.m_type), legacy.m_hasQuirk);
    length.m_isFloat = legacy.m_isFloat;
    if (legacy.m_type == LegacyLengthType::Undefined) length.m_type = LengthType::Undefined;
    return length;
}

}  // namespace WebCore
