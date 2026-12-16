#include "prx/libkernel/include/Api.hpp"
#include <cstdint>
#include <cstdlib>
#include <stdexcept>
#include <vector>

namespace {

void Require(bool condition) {
    if (!condition) {
        std::abort();
    }
}

template <typename TFunc>
bool ThrowsRuntimeError(TFunc func) {
    try {
        func();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void APS5_VABI ThreadAtexitReportPrimary(KernelModule) {
}

void APS5_VABI ThreadAtexitReportSecondary(KernelModule) {
}

}

int main() {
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

    Require(ThrowsRuntimeError([] { _sceKernelSetThreadAtexitReport_nid_postfix(nullptr); }));
    Require(ThrowsRuntimeError([] { sceKernelSetThreadAtexitReport(nullptr); }));
    Require(!ThrowsRuntimeError([] { _sceKernelSetThreadAtexitReport_nid_postfix(ThreadAtexitReportPrimary); }));
    Require(ThrowsRuntimeError([] { _sceKernelSetThreadAtexitReport_nid_postfix(ThreadAtexitReportPrimary); }));
    Require(ThrowsRuntimeError([] { _sceKernelSetThreadAtexitReport_nid_postfix(ThreadAtexitReportSecondary); }));
    Require(ThrowsRuntimeError([] { sceKernelSetThreadAtexitReport(ThreadAtexitReportPrimary); }));
    Require(ThrowsRuntimeError([] { sceKernelSetThreadAtexitReport(ThreadAtexitReportSecondary); }));
    Require(ThrowsRuntimeError([] { _sceKernelSetThreadAtexitReport_nid_postfix(nullptr); }));
    Require(ThrowsRuntimeError([] { sceKernelSetThreadAtexitReport(nullptr); }));
    return 0;
}
