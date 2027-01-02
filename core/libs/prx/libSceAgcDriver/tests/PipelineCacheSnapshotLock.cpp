#include "prx/libSceAgcDriver/Execution/include/PipelineCacheSnapshotLock.hpp"
#include <cstdio>

namespace {

struct Case {
    VkDriverId driver;
    bool excludes;
};

constexpr Case Cases[]{
    {VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS, true},
    {VK_DRIVER_ID_INTEL_OPEN_SOURCE_MESA, false},
    {VK_DRIVER_ID_AMD_PROPRIETARY, false},
    {VK_DRIVER_ID_AMD_OPEN_SOURCE, false},
    {VK_DRIVER_ID_MESA_RADV, false},
    {VK_DRIVER_ID_NVIDIA_PROPRIETARY, false},
    {VK_DRIVER_ID_MOLTENVK, false},
    {VK_DRIVER_ID_MESA_LLVMPIPE, false},
};

}

int main() {
    int failures = 0;
    for (const auto& item : Cases) {
        if (AgcDriver::PipelineCacheSnapshotsExcludeCreation(item.driver) != item.excludes) {
            std::fprintf(stderr, "driver %d: expected pipeline cache snapshots %s pipeline creation\n", static_cast<int>(item.driver), item.excludes ? "to exclude" : "not to exclude");
            ++failures;
        }
    }
    return failures == 0 ? 0 : 1;
}
