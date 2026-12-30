#include "BatchHold.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

namespace Graphics {

struct TextureDetilerTestAccess {
    static std::size_t DescriptorPoolCount(const TextureDetiler& detiler) { return detiler.descriptorSets.pools.size(); }
};

}

}

namespace {

using namespace AgcDriver::Graphics;

constexpr std::size_t MaxPools = 64;
constexpr std::uint32_t SetsPerPool = 64;

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        auto* recorder = Recorder::Active();
        Require(recorder != nullptr, "detiler pool bound: no active recorder");

        const auto mip = ComputeGcnMipLayout(TextureTileMode::kGcnThin1D, 1u, 32u, 8u, 32u, false, 1u).front();
        Buffer tiled(context, static_cast<std::size_t>(mip.tiledSize), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        Buffer linear(context, static_cast<std::size_t>(mip.linearSize), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        std::memset(tiled.Bytes().data(), 0, tiled.Bytes().size());
        std::memset(linear.Bytes().data(), 0, linear.Bytes().size());

        {
            TextureDetiler detiler(context);
            const auto completedBefore = recorder->CompletedThrough();
            BatchHold holdFirst(recorder->Device());
            BatchHold holdRest(recorder->Device());

            {
                std::unique_lock gpuLock(AgcDriver::GuestMemory::GpuMutex());
                for (std::size_t batch = 0; batch < MaxPools; ++batch) {
                    if (batch == 0) holdFirst.Arm(*recorder);
                    if (batch == 1) holdRest.Arm(*recorder);
                    detiler.BeginBatch();
                    auto commands = recorder->Commands();
                    for (std::uint32_t set = 0; set < SetsPerPool; ++set) {
                        detiler.Dispatch(commands, TextureTileMode::kGcnThin1D, 1u, tiled.Handle(), 0, linear.Handle(), 0, mip);
                    }
                    recorder->Submit();
                }

                const auto poolsBefore = AgcDriver::Graphics::TextureDetilerTestAccess::DescriptorPoolCount(detiler);
                Require(poolsBefore == MaxPools, "detiler pool bound: expected " + std::to_string(MaxPools) + " pools before overflow, got " + std::to_string(poolsBefore));
                Require(recorder->CompletedThrough() == completedBefore, "detiler pool bound: expected held batch to keep CompletedThrough at " + std::to_string(completedBefore) + ", got " + std::to_string(recorder->CompletedThrough()));

                std::atomic<bool> ready{false};
                std::thread releaser([&] {
                    while (!ready.load(std::memory_order_acquire)) std::this_thread::yield();
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                    static_cast<void>(holdFirst.Release());
                    std::this_thread::sleep_for(std::chrono::milliseconds(200));
                    static_cast<void>(holdRest.Release());
                });

                detiler.BeginBatch();
                auto commands = recorder->Commands();
                ready.store(true, std::memory_order_release);
                detiler.Dispatch(commands, TextureTileMode::kGcnThin1D, 1u, tiled.Handle(), 0, linear.Handle(), 0, mip);

                const auto completedAfter = recorder->CompletedThrough();
                Require(completedAfter == completedBefore + 1, "detiler pool bound: expected FinishUpTo on oldest pool to advance CompletedThrough to " + std::to_string(completedBefore + 1) + ", got " + std::to_string(completedAfter));

                recorder->Submit();
                gpuLock.unlock();
                releaser.join();
            }

            device->WaitIdle();
            const auto poolsAfter = AgcDriver::Graphics::TextureDetilerTestAccess::DescriptorPoolCount(detiler);
            Require(poolsAfter == MaxPools, "detiler pool bound: expected pools to stay bounded at " + std::to_string(MaxPools) + ", got " + std::to_string(poolsAfter));
        }

        {
            TextureDetiler unsubmittedDetiler(context);
            std::unique_lock gpuLock(AgcDriver::GuestMemory::GpuMutex());
            unsubmittedDetiler.BeginBatch();
            auto commands = recorder->Commands();
            for (std::uint32_t index = 0; index < MaxPools * SetsPerPool + 1; ++index) {
                unsubmittedDetiler.Dispatch(commands, TextureTileMode::kGcnThin1D, 1u, tiled.Handle(), 0, linear.Handle(), 0, mip);
            }
            const auto unsubmittedPools = AgcDriver::Graphics::TextureDetilerTestAccess::DescriptorPoolCount(unsubmittedDetiler);
            Require(unsubmittedPools == MaxPools + 1, "detiler pool bound: expected single unsubmitted batch to allocate " + std::to_string(MaxPools + 1) + " pools, got " + std::to_string(unsubmittedPools));
            recorder->Submit();
            gpuLock.unlock();
            device->WaitIdle();
        }

        {
            TextureDetiler detiler(context);
            auto standalone = context;
            standalone.detiler = &detiler;
            constexpr auto sets = 2u * SetsPerPool + 1u;
            Buffer output(context, sets * mip.linearSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            for (std::uint8_t value = 1; value <= 4; ++value) {
                std::memset(tiled.Bytes().data(), value, tiled.Bytes().size());
                detiler.BeginBatch();
                CommandBatch batch(standalone);
                for (std::uint32_t i = 0; i < sets; ++i) {
                    detiler.Dispatch(batch.Handle(), TextureTileMode::kGcnThin1D, 1u, tiled.Handle(), 0, output.Handle(), i * mip.linearSize, mip);
                }
                RecordMemoryBarrier(context, batch.Handle(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
                batch.SubmitAndWait();
                output.Invalidate();
                Require(std::ranges::all_of(output.Bytes(), [&](std::byte b) { return b == std::byte{value}; }), "detiler pool bound: wrong output after a standalone batch");
                const auto pools = AgcDriver::Graphics::TextureDetilerTestAccess::DescriptorPoolCount(detiler);
                Require(pools == 3u, "detiler pool bound: expected 3 pools after standalone batch " + std::to_string(value) + ", got " + std::to_string(pools));
            }
        }

        std::puts("detiler pool bound: passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
