#pragma once

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <memory>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace NKWebKit::WebCoreAbi {

template<typename Value>
struct FlagFirstOptional {
    bool hasValue{false};
    Value value{};
};

template<typename Value>
struct FlagLastOptional {
    Value value{};
    bool hasValue{false};
};

template<typename Value, typename Operation>
decltype(auto) WithOptionalLayout(Operation operation) {
    return WithProgramLayout<FlagFirstOptional<Value>, FlagLastOptional<Value>, FlagLastOptional<Value>>(operation);
}

template<typename Value>
void* ReturnOptional(void* result, std::optional<Value> value) {
    if (!result) throw std::invalid_argument("null result of an optional value");
    WithOptionalLayout<Value>([&]<typename Layout>(std::type_identity<Layout>) {
        auto* const stored = std::construct_at(static_cast<Layout*>(result));
        if (!value) return;
        stored->value = std::move(*value);
        stored->hasValue = true;
    });
    return result;
}

}  // namespace NKWebKit::WebCoreAbi
