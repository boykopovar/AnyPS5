#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <new>
#include <thread>

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static void UseDevice(std::shared_ptr<VulkanDevice> device) { Driver::Get().device = std::move(device); }
    static void WaitFlipWork(std::uint64_t serial) { Driver::Get().waitFlipWork(serial); }
    static void Stop() { Driver::Get().stop(); }
};

}

namespace {

using AgcDriver::DriverDetail::DriverTestAccess;
using AgcDriver::Graphics::Recorder;
using AgcDriver::Graphics::Require;

constexpr std::size_t BlockBytes = 65536;
constexpr auto Limit = std::chrono::seconds(10);

void CheckFlipWait(AgcDriver::VulkanDevice& device, std::uint8_t* block, bool locked) {
    const std::array<std::uint32_t, 4> zero{};
    const auto address = reinterpret_cast<std::uintptr_t>(block);
    Require(device.FillBuffer(address, BlockBytes, zero), "flip wait: the device must import the test block");
    device.WaitIdle();
    Require(device.FillBuffer(address, 16, zero), "flip wait: the fill was not recorded");
    std::uint64_t serial = 0;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        serial = device.SubmitAndEpoch();
    }
    Require(serial != 0, "flip wait: the recorded fill was not submitted");

    std::promise<void> held;
    std::promise<void> release;
    std::thread holder([&] {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        held.set_value();
        release.get_future().wait();
    });
    held.get_future().wait();
    auto waited = std::async(std::launch::async, [serial] { DriverTestAccess::WaitFlipWork(serial); });
    const auto within = locked ? std::chrono::milliseconds(500) : std::chrono::duration_cast<std::chrono::milliseconds>(Limit);
    const bool returned = waited.wait_for(within) == std::future_status::ready;
    release.set_value();
    holder.join();
    waited.get();
    Require(returned != locked, locked ? "flip wait: the wait behind a flip skipped a GPU mutex another thread holds, without APS5_UNLOCKED_FLIP_SETTLE"
                                       : "flip wait: the wait behind a flip blocked on a GPU mutex another thread holds, with no CPU work owed");
    DriverTestAccess::WaitFlipWork(serial);
    device.WaitIdle();
}

}

int main(int argc, char** argv) {
    const bool locked = argc == 2 && std::strcmp(argv[1], "--locked") == 0;
    std::shared_ptr<AgcDriver::VulkanDevice> device;
#ifndef _WIN32
    std::cout << "skipped, the wait behind a flip releases the GPU mutex on Windows only\n";
    return VulkanTestSkipped;
#endif
    try {
        device = OpenVulkanTestDevice();
        if (device == nullptr) return VulkanTestSkipped;
        if (!device->CanWaitUnlocked()) {
            std::cout << "skipped, the device has no timeline semaphore\n";
            return VulkanTestSkipped;
        }
        DriverTestAccess::UseDevice(device);
        auto* block = static_cast<std::uint8_t*>(::operator new(BlockBytes, std::align_val_t{BlockBytes}));
        std::memset(block, 0, BlockBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
        CheckFlipWait(*device, block, locked);
        GuestAllocations::Mutation().Remove(block);
        ::operator delete(block, std::align_val_t{BlockBytes});
        device.reset();
        DriverTestAccess::Stop();
        std::cout << "flip wait tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
