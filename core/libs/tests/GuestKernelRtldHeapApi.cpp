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

void* DummyMalloc(std::size_t) {
    return nullptr;
}

void DummyFree(void*) {
}

void* DummyCalloc(std::size_t, std::size_t) {
    return nullptr;
}

void* DummyRealloc(void*, std::size_t) {
    return nullptr;
}

void* DummyAltMalloc(std::size_t) {
    return nullptr;
}

void DummyAltFree(void*) {
}

template <typename ExceptionType, typename Fn>
bool Throws(Fn&& fn) {
    try {
        fn();
        return false;
    } catch (const ExceptionType&) {
        return true;
    }
}

}

int main() {
    std::array<void*, 10> missingMalloc{
        nullptr,
        reinterpret_cast<void*>(&DummyFree),
    };
    std::array<void*, 10> missingFree{
        reinterpret_cast<void*>(&DummyMalloc),
        nullptr,
    };
    std::array<void*, 10> bothMissing{};

    Require(Throws<std::invalid_argument>([] {
        _sceKernelRtldSetApplicationHeapAPI_nid_postfix(nullptr);
    }));
    Require(Throws<std::invalid_argument>([] {
        sceKernelRtldSetApplicationHeapAPI(nullptr);
    }));
    Require(Throws<std::invalid_argument>([&] {
        _sceKernelRtldSetApplicationHeapAPI_nid_postfix(missingMalloc.data());
    }));
    Require(Throws<std::invalid_argument>([&] {
        sceKernelRtldSetApplicationHeapAPI(missingMalloc.data());
    }));
    Require(Throws<std::invalid_argument>([&] {
        _sceKernelRtldSetApplicationHeapAPI_nid_postfix(missingFree.data());
    }));
    Require(Throws<std::invalid_argument>([&] {
        sceKernelRtldSetApplicationHeapAPI(missingFree.data());
    }));
    Require(Throws<std::invalid_argument>([&] {
        _sceKernelRtldSetApplicationHeapAPI_nid_postfix(bothMissing.data());
    }));

    std::array<void*, 10> primaryApi{
        reinterpret_cast<void*>(&DummyMalloc),
        reinterpret_cast<void*>(&DummyFree),
        reinterpret_cast<void*>(&DummyCalloc),
        reinterpret_cast<void*>(&DummyRealloc),
    };
    std::array<void*, 10> identicalCopy = primaryApi;

    _sceKernelRtldSetApplicationHeapAPI_nid_postfix(primaryApi.data());
    _sceKernelRtldSetApplicationHeapAPI_nid_postfix(primaryApi.data());
    sceKernelRtldSetApplicationHeapAPI(identicalCopy.data());

    std::array<void*, 10> differentMalloc{
        reinterpret_cast<void*>(&DummyAltMalloc),
        reinterpret_cast<void*>(&DummyFree),
        reinterpret_cast<void*>(&DummyCalloc),
        reinterpret_cast<void*>(&DummyRealloc),
    };
    std::array<void*, 10> differentFree{
        reinterpret_cast<void*>(&DummyMalloc),
        reinterpret_cast<void*>(&DummyAltFree),
        reinterpret_cast<void*>(&DummyCalloc),
        reinterpret_cast<void*>(&DummyRealloc),
    };
    std::array<void*, 10> differentTrailingSlot = primaryApi;
    differentTrailingSlot[9] = reinterpret_cast<void*>(&DummyAltMalloc);

    Require(Throws<std::runtime_error>([&] {
        _sceKernelRtldSetApplicationHeapAPI_nid_postfix(differentMalloc.data());
    }));
    Require(Throws<std::runtime_error>([&] {
        sceKernelRtldSetApplicationHeapAPI(differentMalloc.data());
    }));
    Require(Throws<std::runtime_error>([&] {
        _sceKernelRtldSetApplicationHeapAPI_nid_postfix(differentFree.data());
    }));
    Require(Throws<std::runtime_error>([&] {
        _sceKernelRtldSetApplicationHeapAPI_nid_postfix(differentTrailingSlot.data());
    }));

    Require(Throws<std::invalid_argument>([] {
        _sceKernelRtldSetApplicationHeapAPI_nid_postfix(nullptr);
    }));
    Require(Throws<std::invalid_argument>([&] {
        _sceKernelRtldSetApplicationHeapAPI_nid_postfix(missingMalloc.data());
    }));
    Require(Throws<std::invalid_argument>([&] {
        _sceKernelRtldSetApplicationHeapAPI_nid_postfix(missingFree.data());
    }));

    _sceKernelRtldSetApplicationHeapAPI_nid_postfix(identicalCopy.data());
    return 0;
}
