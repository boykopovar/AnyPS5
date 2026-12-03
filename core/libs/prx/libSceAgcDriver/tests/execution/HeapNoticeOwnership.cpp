#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureService.hpp"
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
    using AgcDriver::Graphics::TextureService;
    try {
        auto first = OpenVulkanTestDevice();
        if (!first) return VulkanTestSkipped;
        const auto* firstService = first->BindlessService();
        if (firstService == nullptr || !firstService->LateBinding()) {
            std::cout << "heap notice ownership: skipped, the bindless heap or late binding is off\n";
            return VulkanTestSkipped;
        }
        Require(TextureService::NoticeOwner() == firstService, "the first device's texture service does not own the write notices");
        Require(firstService->WorkerRunning(), "the first device's texture service has no worker to stop");
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            first->PrepareForReplacement();
        }
        Require(TextureService::NoticeOwner() == nullptr, "a device prepared for replacement kept the write notices");
        Require(!firstService->WorkerRunning(), "a device prepared for replacement kept its texture service's worker, which would commit into the replacement's recorder");
        auto second = OpenVulkanTestDevice();
        Require(second != nullptr && second->BindlessService() != nullptr, "the replacement device has no texture service");
        Require(TextureService::NoticeOwner() == second->BindlessService(), "the replacement device's texture service did not take the write notices over");
        first.reset();
        Require(TextureService::NoticeOwner() == second->BindlessService(), "tearing down the replaced device took the write notices from the replacement");
        std::cout << "heap notice ownership tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
