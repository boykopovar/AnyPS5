#include "prx/libkernel/include/Api.hpp"
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {

void Require(bool condition) {
    if (!condition) {
        std::abort();
    }
}

int APS5_VABI CountFirst(KernelModule) {
    return 1;
}

int APS5_VABI CountSecond(KernelModule) {
    return 2;
}

template<typename Fn>
bool ThrowsRuntimeError(Fn&& fn, const char* expectedMessage) {
    try {
        fn();
    } catch (const std::runtime_error& error) {
        return std::strcmp(error.what(), expectedMessage) == 0;
    }
    return false;
}

}

int main() {
    int stackValue = 1;
    std::vector<std::uint8_t> heap(16);
    Require(sceKernelRtldThreadAtexitIncrement(nullptr) == -1);
    Require(sceKernelRtldThreadAtexitIncrement(&stackValue) == -1);
    Require(sceKernelRtldThreadAtexitIncrement(heap.data()) == -1);
    Require(ThrowsRuntimeError([] { _sceKernelSetThreadAtexitCount_nid_postfix(nullptr); },
                               "Thread atexit count callback is null"));
    Require(ThrowsRuntimeError([] { sceKernelSetThreadAtexitCount(nullptr); },
                               "Thread atexit count callback is null"));
    _sceKernelSetThreadAtexitCount_nid_postfix(CountFirst);
    Require(ThrowsRuntimeError([] { _sceKernelSetThreadAtexitCount_nid_postfix(nullptr); },
                               "Thread atexit count callback is null"));
    Require(ThrowsRuntimeError([] { _sceKernelSetThreadAtexitCount_nid_postfix(CountFirst); },
                               "Thread atexit count callback is already registered"));
    Require(ThrowsRuntimeError([] { _sceKernelSetThreadAtexitCount_nid_postfix(CountSecond); },
                               "Thread atexit count callback is already registered"));
    Require(ThrowsRuntimeError([] { sceKernelSetThreadAtexitCount(CountSecond); },
                               "Thread atexit count callback is already registered"));

    Require(_sceKernelRtldThreadAtexitIncrement_nid_postfix(nullptr) == -1);
    Require(_sceKernelRtldThreadAtexitIncrement_nid_postfix(&stackValue) == -1);

    Require(sceKernelRtldThreadAtexitDecrement(nullptr) == 0);
    Require(sceKernelRtldThreadAtexitDecrement(&stackValue) == 0);
    Require(sceKernelRtldThreadAtexitDecrement(heap.data()) == 0);
    Require(_sceKernelRtldThreadAtexitDecrement_nid_postfix(nullptr) == 0);

    const void* moduleAddress = reinterpret_cast<const void*>(&sceKernelRtldThreadAtexitIncrement);
    Require(sceKernelRtldThreadAtexitIncrement(moduleAddress) == 0);
    Require(_sceKernelRtldThreadAtexitDecrement_nid_postfix(moduleAddress) == 0);
    Require(sceKernelRtldThreadAtexitDecrement(moduleAddress) == 0);
    return 0;
}
