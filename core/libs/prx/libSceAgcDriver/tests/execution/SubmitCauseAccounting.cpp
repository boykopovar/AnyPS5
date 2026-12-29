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
    AgcDriver::PerformanceTraceTestAccess::AddGpuWriteWait(std::chrono::steady_clock::duration::zero());
    const auto positive = std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::nanoseconds{250});
    if (std::chrono::duration_cast<std::chrono::nanoseconds>(positive).count() != 250)
        throw std::runtime_error("submit accounting: the steady clock cannot represent the 250 ns test duration");
    AgcDriver::PerformanceTraceTestAccess::AddGpuWriteWait(positive);
    const auto counts = AgcDriver::SubmitWaitCountsSince(AgcDriver::PerformanceTrace::SubmitWaits(), before);
    if (counts.gpuWriteWaits != 3 || counts.gpuWriteWaitNs != 250 || counts.submits != decltype(counts.submits){})
        throw std::runtime_error("submit accounting: negative, zero and positive GPU write waits did not produce three events totaling 250 ns");
    std::cout << "submit accounting: negative, zero and positive GPU write waits produced three events totaling 250 ns\n";
}
