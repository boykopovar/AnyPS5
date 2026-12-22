#include "prx/libkernel/include/Api.hpp"

#include <array>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

void Require(bool condition) {
    if (!condition) std::abort();
}

template<typename TAction>
void RequireInvalidArgument(TAction action, const char* expectedMessage) {
    bool threw = false;
    try {
        action();
    } catch (const std::invalid_argument& error) {
        threw = std::strcmp(error.what(), expectedMessage) == 0;
    }
    Require(threw);
}

template<typename TAction>
void RequireRuntimeError(TAction action, const char* expectedMessage) {
    bool threw = false;
    try {
        action();
    } catch (const std::runtime_error& error) {
        threw = std::strcmp(error.what(), expectedMessage) == 0;
    }
    Require(threw);
}

}

int main() {
    constexpr const char* NullApi = "RTLD application heap: null allocator API";
    constexpr const char* MissingRequired = "RTLD application heap: malloc and free are required";
    constexpr const char* AlreadyActive = "RTLD application heap: cannot replace an active allocator";

    RequireInvalidArgument([] { sceKernelRtldSetApplicationHeapAPI(nullptr); }, NullApi);
    RequireInvalidArgument([] { _sceKernelRtldSetApplicationHeapAPI_nid_postfix(nullptr); }, NullApi);

    std::array<void*, 10> api{};
    RequireInvalidArgument([&] { sceKernelRtldSetApplicationHeapAPI(api.data()); }, MissingRequired);
    api[1] = &api;
    RequireInvalidArgument([&] { _sceKernelRtldSetApplicationHeapAPI_nid_postfix(api.data()); }, MissingRequired);

    api[0] = &api;
    sceKernelRtldSetApplicationHeapAPI(api.data());
    _sceKernelRtldSetApplicationHeapAPI_nid_postfix(api.data());

    std::array<void*, 10> replacement = api;
    replacement[2] = &replacement;
    RequireRuntimeError([&] { sceKernelRtldSetApplicationHeapAPI(replacement.data()); }, AlreadyActive);
    RequireRuntimeError([&] { _sceKernelRtldSetApplicationHeapAPI_nid_postfix(replacement.data()); }, AlreadyActive);
    RequireInvalidArgument([] { sceKernelRtldSetApplicationHeapAPI(nullptr); }, NullApi);
    return 0;
}
