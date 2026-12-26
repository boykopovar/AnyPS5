#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

using namespace AgcDriver::Graphics;
namespace Memory = AgcDriver::GuestMemory;

void Check(bool condition, const std::string& reason) {
    if (!condition) throw std::runtime_error("label uncover deadline: " + reason);
}

void Run(AgcDriver::VulkanDevice& device) {
    const auto context = device.graphicsContext();
    std::lock_guard gpu(Memory::GpuMutex());
    Recorder recorder(context);
    recorder.Activate();
    const std::array<std::byte, 4> value{std::byte{1}, std::byte{0}, std::byte{0}, std::byte{0}};
    recorder.NoteLabel(0x60000, value, 1, 0, true);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    recorder.NoteLabel(0x60040, value, 2, 0, false);
    const auto first = Recorder::PendingLabelSince();
    const auto uncovered = Recorder::PendingUncoveredLabelSince();
    Check(first.has_value() && uncovered.has_value() && *uncovered > *first, "the uncovered label was not noted after the covered one");
    Check(Recorder::UncoverPendingLabels(), "uncovering reported no pending label");
    const auto after = Recorder::PendingUncoveredLabelSince();
    Check(after.has_value() && *after == *first, "opening the trap of the oldest label left the uncovered age at a later label");
    recorder.Sync();
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Run(*device);
        std::puts("label uncover deadline tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
