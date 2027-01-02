#include "prx/libSceAgcDriver/Execution/include/FragmentBarycentric.hpp"
#include <cstdio>

namespace {

struct Case {
    VkDriverId driver;
    bool reported;
    bool usable;
};

constexpr Case Cases[]{
    {VK_DRIVER_ID_MOLTENVK, true, false},
    {VK_DRIVER_ID_MOLTENVK, false, false},
    {VK_DRIVER_ID_MESA_RADV, true, true},
    {VK_DRIVER_ID_MESA_RADV, false, false},
    {VK_DRIVER_ID_NVIDIA_PROPRIETARY, true, true},
    {VK_DRIVER_ID_AMD_PROPRIETARY, true, true},
    {VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS, false, false},
};

}

int main() {
    int failures = 0;
    for (const auto& item : Cases) {
        if (AgcDriver::FragmentShaderBarycentricUsable(item.driver, item.reported) != item.usable) {
            std::fprintf(stderr, "driver %d reported %d: expected %s fragment barycentric\n", static_cast<int>(item.driver), item.reported ? 1 : 0, item.usable ? "usable" : "unusable");
            ++failures;
        }
    }
    if (!AgcDriver::HostInterpolationPreferred(VK_DRIVER_ID_MESA_RADV) || !AgcDriver::HostInterpolationPreferred(VK_DRIVER_ID_NVIDIA_PROPRIETARY) || AgcDriver::HostInterpolationPreferred(VK_DRIVER_ID_AMD_PROPRIETARY)) {
        std::fprintf(stderr, "host interpolation must be preferred on RADV and NVIDIA only\n");
        ++failures;
    }
    for (const auto& item : Cases) {
        const bool expected = item.driver == VK_DRIVER_ID_NVIDIA_PROPRIETARY;
        if (AgcDriver::HostInterpolationInexactConstants(item.driver) != expected) {
            std::fprintf(stderr, "driver %d: expected %s host interpolation constants\n", static_cast<int>(item.driver), expected ? "inexact" : "exact");
            ++failures;
        }
    }
    return failures == 0 ? 0 : 1;
}
