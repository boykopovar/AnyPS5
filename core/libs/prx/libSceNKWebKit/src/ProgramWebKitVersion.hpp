#pragma once

#include "prx/libc/include/ApplicationHeap.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <type_traits>

namespace NKWebKit {

enum class WebKitVersion { V610, V613, V616 };

inline const std::byte* ProgramParameters() {
    try {
        return static_cast<const std::byte*>(ApplicationProcessParameters_nid_no_patch());
    } catch (const std::runtime_error&) {
        return static_cast<const std::byte*>(ApplicationEmptyProcessParameters_nid_no_patch());
    }
}

inline WebKitVersion ProgramWebKitVersion() {
    constexpr std::size_t prosperoSdkVersionOffset = 0x14;
    constexpr std::uint32_t firstSdkVersionWithWebKit613 = 0x06000000;
    constexpr std::uint32_t firstSdkVersionWithWebKit616 = 0x09000000;
    static const auto* const parameters = ProgramParameters();
    std::uint32_t sdkVersion;
    std::memcpy(&sdkVersion, parameters + prosperoSdkVersionOffset, sizeof(sdkVersion));
    if (sdkVersion >= firstSdkVersionWithWebKit616) return WebKitVersion::V616;
    if (sdkVersion && sdkVersion < firstSdkVersionWithWebKit613) return WebKitVersion::V610;
    return WebKitVersion::V613;
}

template<typename Layout610, typename Layout613, typename Layout616, typename Operation>
decltype(auto) WithProgramLayout(Operation operation) {
    switch (ProgramWebKitVersion()) {
        case WebKitVersion::V610:
            return operation(std::type_identity<Layout610>{});
        case WebKitVersion::V616:
            return operation(std::type_identity<Layout616>{});
        default:
            return operation(std::type_identity<Layout613>{});
    }
}

}  // namespace NKWebKit
