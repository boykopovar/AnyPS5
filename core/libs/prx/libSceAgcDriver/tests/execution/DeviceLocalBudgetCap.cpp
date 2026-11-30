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

bool Between(std::uint64_t value, std::uint64_t first, std::uint64_t second) {
    return value >= std::min(first, second) && value <= std::max(first, second);
}

std::uint64_t Granted(const VkPhysicalDeviceMemoryProperties& memory, const VkPhysicalDeviceMemoryBudgetPropertiesEXT& reported, std::uint32_t heap, std::uint64_t cap) {
    const bool capped = cap != 0 && (memory.memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0;
    if (!capped) return reported.heapBudget[heap];
    if (reported.heapBudget[heap] != 0) return std::min<std::uint64_t>(reported.heapBudget[heap], cap);
    return memory.memoryHeaps[heap].size > cap ? cap : 0;
}

bool ReportCapped(const Context& context, std::uint64_t cap) {
    const auto before = ReadMemoryBudget(context.memoryProperties2, context.physical, context.memory, 0);
    const auto capped = context.ReportedBudget();
    const auto vram = AgcDriver::ReadVramBudget(context);
    const auto after = ReadMemoryBudget(context.memoryProperties2, context.physical, context.memory, 0);
    for (std::uint32_t heap = 0; heap < context.memory.memoryHeapCount; ++heap) {
        if (!Between(capped.heapBudget[heap], Granted(context.memory, before, heap, cap), Granted(context.memory, after, heap, cap))) return false;
        if (!Between(capped.heapUsage[heap], before.heapUsage[heap], after.heapUsage[heap])) return false;
    }
    const auto heap = LargestDeviceLocalHeap(context.memory);
    if (!heap || !vram) return !heap || before.heapBudget[*heap] == 0;
    return Between(vram->budget, Granted(context.memory, before, *heap, cap), Granted(context.memory, after, *heap, cap)) && Between(vram->used, before.heapUsage[*heap], after.heapUsage[*heap]);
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
            bool capped = false;
            for (int attempt = 0; attempt < 5 && !capped; ++attempt) capped = ReportCapped(context, expected);
            Require(capped, "the budget the driver code reads is not the driver's VK_EXT_memory_budget report with the cap applied to its device-local heaps");
            if (expected != 0) {
                const auto heap = LargestDeviceLocalHeap(context.memory);
                const auto vram = AgcDriver::ReadVramBudget(context);
                Require(heap && vram && vram->budget <= expected, "the performance overlay shows a device-local budget above the cap");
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
