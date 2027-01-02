#include "prx/libSceAgcDriver/Execution/include/FragmentBarycentric.hpp"
#include <cstdio>

namespace {

struct Case {
    VkDriverId driver;
    bool reported;
    bool usable;
    bool hostInterpolation;
};

constexpr Case Cases[]{
    {VK_DRIVER_ID_MOLTENVK, true, false, false},
    {VK_DRIVER_ID_MOLTENVK, false, false, false},
    {VK_DRIVER_ID_MESA_RADV, true, true, true},
    {VK_DRIVER_ID_MESA_RADV, false, false, true},
    {VK_DRIVER_ID_NVIDIA_PROPRIETARY, true, true, false},
    {VK_DRIVER_ID_AMD_PROPRIETARY, true, true, true},
    {VK_DRIVER_ID_AMD_OPEN_SOURCE, true, true, true},
    {VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS, false, false, false},
};

}

int main() {
    int failures = 0;
    for (const auto& item : Cases) {
        if (AgcDriver::FragmentShaderBarycentricUsable(item.driver, item.reported) != item.usable) {
            std::fprintf(stderr, "driver %d reported %d: expected %s fragment barycentric\n", static_cast<int>(item.driver), item.reported ? 1 : 0, item.usable ? "usable" : "unusable");
            ++failures;
        }
        if (AgcDriver::HostInterpolationPreferred(item.driver) != item.hostInterpolation) {
            std::fprintf(stderr, "driver %d: expected %s first\n", static_cast<int>(item.driver), item.hostInterpolation ? "host interpolation" : "per-vertex inputs");
            ++failures;
        }
    }
    return failures == 0 ? 0 : 1;
}
