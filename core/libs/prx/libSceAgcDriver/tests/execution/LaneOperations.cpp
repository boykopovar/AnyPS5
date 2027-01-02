#include "prx/libSceAgcDriver/Execution/include/LaneOperationProbe.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "VulkanTestDevice.hpp"
#include <chrono>
#include <cstdio>
#include <exception>
#include <iostream>
#include <string>

using AgcDriver::Graphics::Require;

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto subgroupSize = device->Target().subgroupSize;
        const auto wave32 = device->ComputeTarget(32u);
        const auto wave64 = device->ComputeTarget(64u);
        const auto start = std::chrono::steady_clock::now();
        const auto probe = AgcDriver::ProbeLaneOperations(*device, wave32, wave64);
        const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        const auto text = AgcDriver::DescribeLaneOperations(probe);
        std::printf("subgroups of %u lanes, %.0f ms: %s\n", subgroupSize, elapsed, text.c_str());
        Require(probe.wrong.empty(), text);
        const bool lanesCrossBranches = subgroupSize >= 32u;
        Require(probe.compared == (lanesCrossBranches ? 40u : 30u) && probe.unchecked.empty() == lanesCrossBranches, "not every lane operation of a subgroup of this size was checked: " + text);
        if (subgroupSize < 32u) {
            auto half = wave32;
            auto whole = wave64;
            half.subgroupSize = 32u;
            whole.subgroupSize = 64u;
            const auto planted = AgcDriver::DescribeLaneOperations(AgcDriver::ProbeLaneOperations(*device, half, whole));
            std::printf("shaders for 32 and 64 lanes on subgroups of %u: %s\n", subgroupSize, planted.c_str());
            Require(planted.find("wave32 v_readfirstlane with the upper half (") != std::string::npos, "a shader for wider subgroups than the device has was not reported");
        }
        std::puts("lane operation tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
