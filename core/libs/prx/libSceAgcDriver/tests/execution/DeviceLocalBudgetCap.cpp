#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceOverlay.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MemoryBudget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libc/include/general/LogMacros.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>

using namespace AgcDriver::Graphics;

namespace {

std::mutex logMutex;
std::string logged;

int CaptureLog(std::FILE* stream, const char* text, std::size_t length) {
    {
        std::lock_guard lock(logMutex);
        logged.append(text, length);
    }
    std::fwrite(text, 1, length, stream);
    return std::fflush(stream);
}

void RequireCappedBudget(const Context& context, std::uint64_t cap) {
    const auto reported = context.ReportedBudget();
    for (std::uint32_t heap = 0; heap < context.memory.memoryHeapCount; ++heap) {
        if (cap == 0 || (context.memory.memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) == 0) continue;
        Require(reported.heapBudget[heap] <= cap, "the budget the driver code reads for a device-local heap is above the cap");
        Require(reported.heapBudget[heap] != 0 || context.memory.memoryHeaps[heap].size <= cap, "the budget the driver code reads for a device-local heap larger than the cap is zero");
    }
}

}

int main() {
    try {
        const auto expected = ParseDeviceLocalBudgetCap(std::getenv("APS5_DEVICE_LOCAL_BUDGET_MIB")).bytes;
        const auto previous = LogSink().exchange(CaptureLog);
        auto device = OpenVulkanTestDevice();
        LogSink().store(previous);
        if (!device) return VulkanTestSkipped;
        Require(DeviceLocalBudgetCapBytes() == expected, "the cap the driver reads differs from APS5_DEVICE_LOCAL_BUDGET_MIB");
        {
            std::lock_guard lock(logMutex);
            const auto announced = logged.find("Device-local budget cap ");
            Require((announced != std::string::npos) == (expected != 0), expected != 0 ? "device setup did not log the device-local budget cap" : "device setup logged a device-local budget cap that is off");
            if (expected != 0) {
                Require(logged.find("Device-local budget cap ", announced + 1) == std::string::npos, "device setup logged the device-local budget cap more than once");
                Require(logged.find("Device-local budget cap " + std::to_string(expected >> 20u) + " MiB") != std::string::npos, "device setup logged a different cap");
            }
        }
        const auto context = device->graphicsContext();
        const auto budgetMemory = context.BudgetMemory();
        std::uint64_t largest = 0;
        for (std::uint32_t heap = 0; heap < context.memory.memoryHeapCount; ++heap) {
            const auto real = context.memory.memoryHeaps[heap].size;
            const bool deviceLocal = (context.memory.memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0;
            const auto want = deviceLocal && expected != 0 ? std::min<std::uint64_t>(real, expected) : real;
            Require(budgetMemory.memoryHeaps[heap].size == want, "the budget code reads a heap size other than the driver's, capped on device-local heaps");
            if (deviceLocal) largest = std::max<std::uint64_t>(largest, want);
        }
        Require(device->DeviceLocalBytes() == largest, "the split table call state default does not read the capped device-local heap size");
        if (context.memoryProperties2 != nullptr) {
            RequireCappedBudget(context, expected);
            if (expected != 0) {
                const auto heap = LargestDeviceLocalHeap(context.memory);
                const auto vram = AgcDriver::ReadVramBudget(context);
                Require(heap && (vram ? vram->budget <= expected : context.memory.memoryHeaps[*heap].size <= expected), "the performance overlay shows a device-local budget above the cap");
            }
            std::printf("device-local budget cap checked against VK_EXT_memory_budget on %u heaps\n", context.memory.memoryHeapCount);
        } else {
            std::puts("the device has no VK_EXT_memory_budget; only the capped heap sizes were checked");
        }
        std::puts("device-local budget cap on the test device passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAILED: %s\n", error.what());
        return 1;
    }
}
