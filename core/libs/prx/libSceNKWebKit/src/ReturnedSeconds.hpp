#pragma once

#include "prx/libSceNKWebKit/src/BlobDataFileReferenceAbi.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/ReturnedPair.hpp"

#include <bit>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>

namespace NKWebKit::WebCoreAbi {

template<typename Read>
ReturnedPair ReturnSeconds(void* first, const void* second, Read read) {
    const bool usesResultPointer = ProgramWebKitVersion() == WebKitVersion::V610;
    const std::optional<double> seconds = read(usesResultPointer ? second : first);
    if (!usesResultPointer) return {std::bit_cast<std::uint64_t>(seconds.value_or(0)), seconds.has_value()};
    if (!first) throw std::invalid_argument("null result of an optional time");
    auto* const result = static_cast<OptionalWallTime*>(first);
    std::construct_at(result, seconds ? OptionalWallTime(*seconds) : OptionalWallTime());
    return {std::bit_cast<std::uint64_t>(first), 0};
}

}  // namespace NKWebKit::WebCoreAbi
