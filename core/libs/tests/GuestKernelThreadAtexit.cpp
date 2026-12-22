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

template <typename Fn>
void RequireThrowsRuntimeError(Fn&& fn, const char* expectedMessage) {
    bool threw = false;
    try {
        fn();
    } catch (const std::runtime_error& error) {
        threw = std::strcmp(error.what(), expectedMessage) == 0;
    }
    Require(threw);
}

int APS5_VABI primaryThreadAtexitCount(KernelModule) {
    return 0;
}

int APS5_VABI secondaryThreadAtexitCount(KernelModule) {
    return 1;
}

void APS5_VABI primaryThreadDtors() {}

void APS5_VABI secondaryThreadDtors() {}

void APS5_VABI primaryThreadAtexitReport(KernelModule) {}

void APS5_VABI secondaryThreadAtexitReport(KernelModule) {}

void testSetThreadAtexitCount() {
    RequireThrowsRuntimeError([] { sceKernelSetThreadAtexitCount(nullptr); }, "Thread atexit count callback is null");
    RequireThrowsRuntimeError([] { _sceKernelSetThreadAtexitCount_nid_postfix(nullptr); }, "Thread atexit count callback is null");

    sceKernelSetThreadAtexitCount(&primaryThreadAtexitCount);

    RequireThrowsRuntimeError([] { sceKernelSetThreadAtexitCount(&primaryThreadAtexitCount); }, "Thread atexit count callback is already registered");
    RequireThrowsRuntimeError([] { sceKernelSetThreadAtexitCount(&secondaryThreadAtexitCount); }, "Thread atexit count callback is already registered");
    RequireThrowsRuntimeError([] { _sceKernelSetThreadAtexitCount_nid_postfix(&secondaryThreadAtexitCount); }, "Thread atexit count callback is already registered");
    RequireThrowsRuntimeError([] { sceKernelSetThreadAtexitCount(nullptr); }, "Thread atexit count callback is null");
}

void testSetThreadAtexitReport() {
    RequireThrowsRuntimeError([] { sceKernelSetThreadAtexitReport(nullptr); }, "Thread atexit report callback is null");
    RequireThrowsRuntimeError([] { _sceKernelSetThreadAtexitReport_nid_postfix(nullptr); }, "Thread atexit report callback is null");

    _sceKernelSetThreadAtexitReport_nid_postfix(&primaryThreadAtexitReport);

    RequireThrowsRuntimeError([] { sceKernelSetThreadAtexitReport(&primaryThreadAtexitReport); }, "Thread atexit report callback is already registered");
    RequireThrowsRuntimeError([] { sceKernelSetThreadAtexitReport(&secondaryThreadAtexitReport); }, "Thread atexit report callback is already registered");
    RequireThrowsRuntimeError([] { _sceKernelSetThreadAtexitReport_nid_postfix(&secondaryThreadAtexitReport); }, "Thread atexit report callback is already registered");
    RequireThrowsRuntimeError([] { sceKernelSetThreadAtexitReport(nullptr); }, "Thread atexit report callback is null");
}

void testSetThreadDtors() {
    RequireThrowsRuntimeError([] { sceKernelSetThreadDtors(nullptr); }, "Thread destructor callback is null");
    RequireThrowsRuntimeError([] { _sceKernelSetThreadDtors_nid_postfix(nullptr); }, "Thread destructor callback is null");

    _sceKernelSetThreadDtors_nid_postfix(&primaryThreadDtors);

    RequireThrowsRuntimeError([] { sceKernelSetThreadDtors(&primaryThreadDtors); }, "Thread destructor callback is already registered");
    RequireThrowsRuntimeError([] { sceKernelSetThreadDtors(&secondaryThreadDtors); }, "Thread destructor callback is already registered");
    RequireThrowsRuntimeError([] { _sceKernelSetThreadDtors_nid_postfix(&secondaryThreadDtors); }, "Thread destructor callback is already registered");
    RequireThrowsRuntimeError([] { sceKernelSetThreadDtors(nullptr); }, "Thread destructor callback is null");
}

}

int main() {
    testSetThreadAtexitCount();
    testSetThreadAtexitReport();
    testSetThreadDtors();

    int stackValue = 1;
    std::vector<std::uint8_t> heap(16);
    Require(sceKernelRtldThreadAtexitIncrement(nullptr) == -1);
    Require(sceKernelRtldThreadAtexitIncrement(&stackValue) == -1);
    Require(sceKernelRtldThreadAtexitIncrement(heap.data()) == -1);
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
