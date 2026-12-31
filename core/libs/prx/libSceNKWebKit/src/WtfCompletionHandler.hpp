#pragma once

#include "SceTypes.hpp"

#include <cstddef>
#include <stdexcept>
#include <utility>

namespace NKWebKit::WtfAbi {

template<typename... TArguments>
struct CompletionHandler {
    struct Callable;

    struct Vtable {
        void(APS5_VABI* completeDestructor)(Callable*);
        void(APS5_VABI* deletingDestructor)(Callable*);
        void(APS5_VABI* call)(Callable*, TArguments...);
    };

    struct Callable {
        const Vtable* vtable;
    };

    Callable* callable;

    void Call(TArguments... arguments) {
        if (!callable) throw std::invalid_argument("null WTF::CompletionHandler");
        auto* const called = std::exchange(callable, nullptr);
        called->vtable->call(called, arguments...);
        called->vtable->deletingDestructor(called);
    }
};

static_assert(sizeof(CompletionHandler<bool>) == 8);
static_assert(offsetof(CompletionHandler<bool>::Vtable, deletingDestructor) == 8);
static_assert(offsetof(CompletionHandler<bool>::Vtable, call) == 16);

}  // namespace NKWebKit::WtfAbi
