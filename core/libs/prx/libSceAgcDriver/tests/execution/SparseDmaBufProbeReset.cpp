#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "VulkanTestDevice.hpp"
#include <cstdio>
#include <exception>
#include <iostream>

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto context = device->graphicsContext();
        if (!context.dmaBufImport || !context.sparseBinding) {
            std::puts("skipped, the device has no dma-buf imports or no sparse binding, so it never decides on sparse dma-buf binds");
            return VulkanTestSkipped;
        }
        if (!AgcDriver::Graphics::SparseDmaBufImportSelected(context)) {
            std::puts("skipped, the device does not bind dma-buf imports sparsely (no /dev/udmabuf, or its probe copy did not reach the memory), so no verdict of yes can be carried over");
            return VulkanTestSkipped;
        }
        auto recreated = context;
        recreated.dmaBufImport = false;
        AgcDriver::Graphics::Require(AgcDriver::Graphics::SparseDmaBufImportSelected(recreated), "sparse dma-buf probe reset: the verdict of a live device was decided again");
        static_cast<void>(AgcDriver::Graphics::PrepareImportWatch(recreated));
        AgcDriver::Graphics::Require(!AgcDriver::Graphics::SparseDmaBufImportSelected(recreated), "sparse dma-buf probe reset: a device set up with the handle of an earlier one, without dma-buf imports, reused the earlier device's sparse dma-buf verdict");
        std::puts("sparse dma-buf probe reset tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
