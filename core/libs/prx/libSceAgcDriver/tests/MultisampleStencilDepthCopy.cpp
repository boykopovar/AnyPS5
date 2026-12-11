#include "prx/libSceAgcDriver/Execution/include/MultisampleStencilDepthCopy.hpp"
#include <cstdint>
#include <cstdio>

namespace {

struct Case {
    VkDriverId driver;
    std::uint32_t version;
    bool usable;
};

constexpr Case Cases[]{
    {VK_DRIVER_ID_MESA_LLVMPIPE, VK_MAKE_API_VERSION(0, 25, 0, 0), false},
    {VK_DRIVER_ID_MESA_LLVMPIPE, VK_MAKE_API_VERSION(0, 26, 0, 8), false},
    {VK_DRIVER_ID_MESA_LLVMPIPE, VK_MAKE_API_VERSION(0, 26, 1, 8), false},
    {VK_DRIVER_ID_MESA_LLVMPIPE, VK_MAKE_API_VERSION(0, 26, 2, 4), false},
    {VK_DRIVER_ID_MESA_LLVMPIPE, VK_MAKE_API_VERSION(0, 26, 2, 5), false},
    {VK_DRIVER_ID_MESA_LLVMPIPE, VK_MAKE_API_VERSION(0, 26, 2, 6), true},
    {VK_DRIVER_ID_MESA_LLVMPIPE, VK_MAKE_API_VERSION(0, 26, 3, 0), true},
    {VK_DRIVER_ID_MESA_LLVMPIPE, VK_MAKE_API_VERSION(0, 27, 0, 0), true},
    {VK_DRIVER_ID_MESA_LLVMPIPE, 0u, false},
    {VK_DRIVER_ID_MESA_RADV, VK_MAKE_API_VERSION(0, 26, 2, 4), true},
    {VK_DRIVER_ID_MOLTENVK, VK_MAKE_API_VERSION(0, 1, 4, 0), true},
    {VK_DRIVER_ID_NVIDIA_PROPRIETARY, VK_MAKE_API_VERSION(0, 621, 1, 0), true},
    {VK_DRIVER_ID_AMD_PROPRIETARY, 0u, true},
    {VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS, 0u, true},
};

}

int main() {
    int failures = 0;
    for (const auto& item : Cases) {
        if (AgcDriver::MultisampleStencilDepthCopyUsable(item.driver, item.version) != item.usable) {
            std::fprintf(stderr, "driver %d version %u.%u.%u: expected multisampled depth-stencil depth copies %s\n", static_cast<int>(item.driver), VK_API_VERSION_MAJOR(item.version), VK_API_VERSION_MINOR(item.version), VK_API_VERSION_PATCH(item.version), item.usable ? "to be used" : "not to be used");
            ++failures;
        }
    }
    return failures == 0 ? 0 : 1;
}
