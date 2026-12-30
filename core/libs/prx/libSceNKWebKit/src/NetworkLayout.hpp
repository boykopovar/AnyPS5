#pragma once

#include "prx/libSceNKWebKit/src/ProgramBuiltBefore.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <cstdint>
#include <type_traits>

namespace NKWebKit::NetworkAbi {

template<typename LayoutSdk300, typename LayoutSdk400, typename Layout613, typename Layout616, typename Operation>
decltype(auto) WithNetworkLayout(Operation operation) {
    constexpr std::uint32_t sdk400 = 0x04000000;
    if (ProgramWebKitVersion() == WebKitVersion::V610 && !ProgramBuiltBefore(sdk400)) return operation(std::type_identity<LayoutSdk400>{});
    return WithProgramLayout<LayoutSdk300, Layout613, Layout616>(operation);
}

}  // namespace NKWebKit::NetworkAbi
