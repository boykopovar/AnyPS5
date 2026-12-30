#pragma once

#include "prx/libSceNKWebKit/src/NetworkLayout.hpp"
#include "prx/libSceNKWebKit/src/NetworkValueAbi.hpp"

#include <memory>
#include <stdexcept>
#include <type_traits>

namespace NKWebKit::NetworkAbi {

template<typename Operation>
void* ConstructProgramError(void* result, Operation operation) {
    if (!result) throw std::invalid_argument("null WebCore::ResourceError");
    WithNetworkLayout<LegacyResourceError, ResourceErrorSdk400, ResourceError, ResourceError616>([&]<typename Error>(std::type_identity<Error>) {
        operation(*std::construct_at(static_cast<Error*>(result)));
    });
    return result;
}

}  // namespace NKWebKit::NetworkAbi
