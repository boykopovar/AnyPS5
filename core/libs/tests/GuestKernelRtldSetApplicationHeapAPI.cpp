#include "prx/libkernel/include/Api.hpp"
#include <array>
#include <cstddef>
#include <cstdlib>
#include <stdexcept>

namespace {

void Require(bool condition) {
    if (!condition) {
        std::abort();
    }
}

template <typename Exception, typename Fn>
void ExpectThrows(Fn&& fn) {
    try {
        fn();
        std::abort();
    } catch (const Exception&) {
    }
}

void* StubMallocA(std::size_t) {
    return nullptr;
}

void* StubMallocB(std::size_t) {
    return nullptr;
}

void StubFreeA(void*) {
}

void StubFreeB(void*) {
}

void* StubReallocA(void*, std::size_t) {
    return nullptr;
}

void* StubSlotTailA() {
    return nullptr;
}

void* StubSlotTailB() {
    return nullptr;
}

}

int main() {
    std::array<void*, 10> emptyApi{};
    std::array<void*, 10> missingMallocApi{};
    missingMallocApi[1] = reinterpret_cast<void*>(&StubFreeA);
    std::array<void*, 10> missingFreeApi{};
    missingFreeApi[0] = reinterpret_cast<void*>(&StubMallocA);

    ExpectThrows<std::invalid_argument>([] {
        sceKernelRtldSetApplicationHeapAPI(nullptr);
    });
    ExpectThrows<std::invalid_argument>([] {
        _sceKernelRtldSetApplicationHeapAPI_nid_postfix(nullptr);
    });
    ExpectThrows<std::invalid_argument>([&] {
        sceKernelRtldSetApplicationHeapAPI(emptyApi.data());
    });
    ExpectThrows<std::invalid_argument>([&] {
        _sceKernelRtldSetApplicationHeapAPI_nid_postfix(emptyApi.data());
    });
    ExpectThrows<std::invalid_argument>([&] {
        sceKernelRtldSetApplicationHeapAPI(missingMallocApi.data());
    });
    ExpectThrows<std::invalid_argument>([&] {
        sceKernelRtldSetApplicationHeapAPI(missingFreeApi.data());
    });

    std::array<void*, 10> primaryApi{};
    primaryApi[0] = reinterpret_cast<void*>(&StubMallocA);
    primaryApi[1] = reinterpret_cast<void*>(&StubFreeA);
    primaryApi[2] = reinterpret_cast<void*>(&StubReallocA);
    primaryApi[9] = reinterpret_cast<void*>(&StubSlotTailA);
    sceKernelRtldSetApplicationHeapAPI(primaryApi.data());

    std::array<void*, 10> duplicateApi = primaryApi;
    Require(duplicateApi.data() != primaryApi.data());
    sceKernelRtldSetApplicationHeapAPI(primaryApi.data());
    sceKernelRtldSetApplicationHeapAPI(duplicateApi.data());
    _sceKernelRtldSetApplicationHeapAPI_nid_postfix(duplicateApi.data());

    ExpectThrows<std::invalid_argument>([] {
        sceKernelRtldSetApplicationHeapAPI(nullptr);
    });
    ExpectThrows<std::invalid_argument>([] {
        _sceKernelRtldSetApplicationHeapAPI_nid_postfix(nullptr);
    });
    ExpectThrows<std::invalid_argument>([&] {
        sceKernelRtldSetApplicationHeapAPI(missingMallocApi.data());
    });
    ExpectThrows<std::invalid_argument>([&] {
        _sceKernelRtldSetApplicationHeapAPI_nid_postfix(missingFreeApi.data());
    });

    std::array<void*, 10> differentMallocApi = primaryApi;
    differentMallocApi[0] = reinterpret_cast<void*>(&StubMallocB);
    ExpectThrows<std::runtime_error>([&] {
        sceKernelRtldSetApplicationHeapAPI(differentMallocApi.data());
    });
    ExpectThrows<std::runtime_error>([&] {
        _sceKernelRtldSetApplicationHeapAPI_nid_postfix(differentMallocApi.data());
    });

    std::array<void*, 10> differentFreeApi = primaryApi;
    differentFreeApi[1] = reinterpret_cast<void*>(&StubFreeB);
    ExpectThrows<std::runtime_error>([&] {
        sceKernelRtldSetApplicationHeapAPI(differentFreeApi.data());
    });

    std::array<void*, 10> differentOptionalSlotApi = primaryApi;
    differentOptionalSlotApi[9] = reinterpret_cast<void*>(&StubSlotTailB);
    ExpectThrows<std::runtime_error>([&] {
        sceKernelRtldSetApplicationHeapAPI(differentOptionalSlotApi.data());
    });
    ExpectThrows<std::runtime_error>([&] {
        _sceKernelRtldSetApplicationHeapAPI_nid_postfix(differentOptionalSlotApi.data());
    });

    sceKernelRtldSetApplicationHeapAPI(primaryApi.data());
    return 0;
}
