#pragma once

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace NKWebKit::NetworkAbi {

inline bool ProgramHasSdk400OrLater() {
    constexpr std::size_t prosperoSdkVersionOffset = 0x14;
    constexpr std::uint32_t sdk400 = 0x04000000;
    static const auto* const parameters = ProgramParameters();
    std::uint32_t sdkVersion;
    std::memcpy(&sdkVersion, parameters + prosperoSdkVersionOffset, sizeof(sdkVersion));
    return sdkVersion >= sdk400;
}

template<typename LayoutSdk300, typename LayoutSdk400, typename Layout613, typename Layout616, typename Operation>
decltype(auto) WithNetworkLayout(Operation operation) {
    if (ProgramWebKitVersion() == WebKitVersion::V610 && ProgramHasSdk400OrLater()) return operation(std::type_identity<LayoutSdk400>{});
    return WithProgramLayout<LayoutSdk300, Layout613, Layout616>(operation);
}

}  // namespace NKWebKit::NetworkAbi
