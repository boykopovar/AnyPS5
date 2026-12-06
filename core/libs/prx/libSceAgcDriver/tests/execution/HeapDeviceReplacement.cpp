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
        const auto* firstService = first->BindlessService();
        if (firstService == nullptr) {
            const char* setting = std::getenv("APS5_BINDLESS_IMAGES");
            if (setting == nullptr || std::string_view(setting) != "1") {
                std::cout << "heap device replacement: skipped, APS5_BINDLESS_IMAGES=1 was not requested\n";
                return VulkanTestSkipped;
            }
            const auto reason = first->BindlessUnsupportedReason();
            Require(!reason.empty(), "the device did not start the requested bindless texture service");
            Require(std::getenv("ANYPS5_REQUIRE_VULKAN") == nullptr, "heap device replacement: the required heap is unavailable: " + std::string(reason));
            std::cout << "heap device replacement: skipped, " << reason << '\n';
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
