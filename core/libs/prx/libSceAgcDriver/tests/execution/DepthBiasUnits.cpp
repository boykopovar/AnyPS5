#include "DepthFastClearHarness.hpp"
#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <numeric>
#include <string>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::DepthBiasUnits;
using DepthFastClearHarness::Compile;
using DepthFastClearHarness::Covered;
using DepthFastClearHarness::Draw;
using DepthFastClearHarness::Require;
using DepthFastClearHarness::Shaders;
using DepthFastClearHarness::Surface;

alignas(4096) std::array<float, DepthFastClearHarness::Width * DepthFastClearHarness::Height * 2> Depth{};

constexpr float Units = 64.0f;

bool Stored(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Surface& surface, float depth) {
    return Draw(device, shaders, surface, {.depthTest = true, .depthWrite = false, .depthCompare = VK_COMPARE_OP_EQUAL, .minDepth = depth, .maxDepth = depth}) == Covered;
}

bool Check(AgcDriver::VulkanDevice& device, const Shaders& shaders, const Surface& surface, float minDepth, float maxDepth, float units = Units) {
    const float depth = std::midpoint(minDepth, maxDepth);
    const auto what = "16-bit bias units on a D32 target at depth " + std::to_string(depth);
    Require(Draw(device, shaders, surface, {.depthTest = true, .depthWrite = true, .depthCompare = VK_COMPARE_OP_ALWAYS, .minDepth = minDepth, .maxDepth = maxDepth, .depthBias = true, .depthBiasConstant = units, .depthBiasUnits = DepthBiasUnits::Unorm16}) == Covered, what + ": the biased draw did not cover the target");
    if (Stored(device, shaders, surface, depth + std::ldexp(units, -16))) {
        std::printf("DEPTH_BIAS_SAMPLE depth=%.8g status=match unit=2^-16\n", depth);
        return true;
    }
    for (int exponent = -24; exponent <= -4; ++exponent) {
        const float found = depth + std::ldexp(units, exponent);
        if (Stored(device, shaders, surface, found)) {
            std::printf("DEPTH_BIAS_SAMPLE depth=%.8g status=mismatch unit=2^%d expected=2^-16\n", depth, exponent);
            return false;
        }
    }
    std::printf("DEPTH_BIAS_SAMPLE depth=%.8g status=mismatch unit=unknown expected=2^-16\n", depth);
    return false;
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        const bool withoutControl = std::getenv("APS5_NO_DEPTH_BIAS_CONTROL") != nullptr;
        Require(!withoutControl || !context.depthBiasControl, "APS5_NO_DEPTH_BIAS_CONTROL left VK_EXT_depth_bias_control enabled");
        Require(std::getenv("APS5_NO_DEPTH_BIAS_FORCE_UNORM") == nullptr || !context.depthBiasForceUnorm, "APS5_NO_DEPTH_BIAS_FORCE_UNORM left the force-unorm representation in use");
        const auto shaders = Compile(*device);
        const Surface surface{reinterpret_cast<std::uintptr_t>(Depth.data()), 0, 0, false, VK_FORMAT_D32_SFLOAT};
        if (!Check(*device, shaders, surface, 0.75f, 0.75f)) return 1;
        if (!withoutControl && !context.depthBiasForceUnorm && !context.depthBiasFloat) {
            std::puts("skipped, the device has no exact depth bias representation for 16-bit units on a float depth target (VK_EXT_depth_bias_control force-unorm with depthBiasExact, or float)");
            return VulkanTestSkipped;
        }
        const bool eighth = Check(*device, shaders, surface, 0.125f, 0.125f);
        const bool oneTwentyEighth = Check(*device, shaders, surface, 0.0078125f, 0.0078125f);
        if (!eighth || !oneTwentyEighth) return 1;
        if (withoutControl) {
            const bool ranged = Check(*device, shaders, surface, 0.15625f, 0.21875f);
            const bool reversed = Check(*device, shaders, surface, 0.21875f, 0.125f, -32.0f);
            if (!ranged || !reversed) return 1;
            std::puts("depth bias units tests passed without VK_EXT_depth_bias_control");
        } else {
            std::printf("depth bias units tests passed through the %s representation\n", context.depthBiasForceUnorm ? "force-unorm" : "float");
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
