#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BindlessTable.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureService.hpp"
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>

namespace {

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

}

int main() {
    try {
        auto first = OpenVulkanTestDevice();
        if (!first) return VulkanTestSkipped;
        Require(AgcDriver::Graphics::BindlessImagesRequested(), "APS5_BINDLESS_IMAGES=1 is required");
        if (!first->BindlessImagesEnabled() && !first->BindlessUnsupportedReason().empty()) {
            if (std::getenv("ANYPS5_REQUIRE_VULKAN") != nullptr)
                throw std::runtime_error("the device lacks " + first->BindlessUnsupportedReason() + " for the bindless heap");
            std::cout << "heap device replacement: skipped, the device lacks " << first->BindlessUnsupportedReason() << " for the bindless heap\n";
            return VulkanTestSkipped;
        }
        const auto* firstService = first->BindlessService();
        Require(firstService != nullptr && firstService->WorkerRunning(), "the first device's texture service has no worker to stop");
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            first->PrepareForReplacement();
        }
        Require(!firstService->WorkerRunning(), "a device prepared for replacement kept its texture service's worker, which would commit into the replacement's recorder");
        auto second = OpenVulkanTestDevice();
        Require(second != nullptr && second->BindlessService() != nullptr && second->BindlessService()->WorkerRunning(), "the replacement device's texture service has no running worker");
        first.reset();
        Require(second->BindlessService()->WorkerRunning(), "tearing down the replaced device stopped the replacement's worker");
        std::cout << "heap device replacement tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
