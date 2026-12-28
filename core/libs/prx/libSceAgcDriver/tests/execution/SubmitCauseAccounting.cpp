#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>

namespace AgcDriver {

struct PerformanceTraceTestAccess {
    static void AddGpuWriteWait(std::chrono::steady_clock::duration waited) {
        PerformanceTrace::AddGpuWriteWait(waited);
    }
};

}

int main() {
    const auto before = AgcDriver::PerformanceTrace::SubmitWaits();
    AgcDriver::PerformanceTraceTestAccess::AddGpuWriteWait(std::chrono::steady_clock::duration{-1});
    const auto counts = AgcDriver::SubmitWaitCountsSince(AgcDriver::PerformanceTrace::SubmitWaits(), before);
    if (counts.gpuWriteWaits != 1 || counts.gpuWriteWaitNs != 0 || counts.submits != decltype(counts.submits){})
        throw std::runtime_error("submit accounting: a negative GPU write wait was not counted with zero duration");
    std::cout << "submit accounting: a negative GPU write wait was counted with zero duration\n";
}
