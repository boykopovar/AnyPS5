#include "../AllocationCounter.hpp"
#include "../WatchedBlock.hpp"
#include "BatchHold.hpp"
#include "DepthFastClearHarness.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <new>
#include <string>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using namespace AgcDriver::Graphics;
using DepthFastClearHarness::Covered;

constexpr std::size_t PlaneBytes = 65536;
constexpr std::size_t BlockBytes = 2 * PlaneBytes;

std::vector<std::string> failures;

void FillPlane(std::uint8_t* plane, float depth) {
    for (std::size_t offset = 0; offset < PlaneBytes; offset += sizeof(depth)) std::memcpy(plane + offset, &depth, sizeof(depth));
}

DepthFastClearHarness::Surface MirroredSurface(const std::uint8_t* plane) {
    return {reinterpret_cast<std::uintptr_t>(plane), 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, XorSwizzleMode(TextureTileMode::kZ64KBX)};
}

DepthTarget TargetOf(const DepthFastClearHarness::Surface& surface) {
    DepthTarget target{surface.depth, surface.stencil, {DepthFastClearHarness::Width, DepthFastClearHarness::Height}, surface.format, 1.0f, surface.clearStencil, surface.htile, surface.htileStencil};
    target.depthSwizzle = surface.swizzle;
    return target;
}

void Bind(const Context& context, const DepthTarget& target) {
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    DepthSurfaceView(context, target);
}

bool SyncFailureCase(AgcDriver::VulkanDevice& device, const Context& context, const DepthFastClearHarness::Shaders& shaders, std::uint8_t* plane) {
#ifdef APS5_AGC_ALLOCATION_COUNT
    const auto surface = MirroredSurface(plane);
    const auto target = TargetOf(surface);
    Bind(context, target);
    std::size_t aborted = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        Require(failAfter < 4096, "failed sync: the allocation sweep did not end");
        const bool farther = failAfter % 2 == 0;
        FillPlane(plane, farther ? 0.75f : 0.25f);
        FailAllocationsAfter_nid_no_patch(failAfter);
        try {
            Bind(context, target);
        } catch (const std::bad_alloc&) {
            ++aborted;
        }
        const bool reached = !AllocationFailurePending_nid_no_patch();
        StopAllocationFailures_nid_no_patch();
        const auto covered = DepthFastClearHarness::Draw(device, shaders, surface, {});
        const auto expected = farther ? Covered : 0u;
        if (covered != expected) failures.push_back("failed sync, allocation " + std::to_string(failAfter) + ": " + std::to_string(covered) + " pixels passed against the CPU's depth, expected " + std::to_string(expected));
        if (!reached) break;
    }
    if (aborted == 0) failures.push_back("failed sync: no failed allocation left the bind");
    std::printf("failed sync: %zu binds aborted\n", aborted);
    return true;
#else
    static_cast<void>(device);
    static_cast<void>(context);
    static_cast<void>(shaders);
    static_cast<void>(plane);
    std::puts("failed sync: skipped, the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds");
    return false;
#endif
}

void StagingKeepCase(AgcDriver::VulkanDevice& device, const Context& context, std::uint8_t* plane) {
    auto* recorder = Recorder::Active();
    Require(recorder != nullptr && recorder->HasTimeline(), "staging copy: no recorder with timeline semaphores is active");
    const auto target = TargetOf(MirroredSurface(plane));
    SetDirectDepthCopy(false);
    SetDepthTransferPasses(false);
    Bind(context, target);
    FillPlane(plane, 0.75f);
    long owners = 0;
    {
        BatchHold hold(context.device);
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        recorder->Sync();
        DepthSurfaceView(context, target);
        Require(recorder->Recording(), "staging copy: the bind recorded no copy");
        hold.Arm(*recorder);
        recorder->Submit();
        owners = DepthMirrorStagingForTest(context.device, target).use_count();
        Require(hold.Release() == VK_SUCCESS, "staging copy: the held batch was not released");
        recorder->Sync();
    }
    SetDirectDepthCopy(true);
    SetDepthTransferPasses(true);
    if (owners == 0) failures.push_back("staging copy: the mirror has no staging buffer");
    else if (owners == 1) failures.push_back("staging copy: the batch in flight does not keep the staging buffer it copies through");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        auto* block = static_cast<std::uint8_t*>(AllocateWatched(BlockBytes, PlaneBytes));
        if (block == nullptr) {
            std::puts("skipped: guest memory is not write-watched here");
            return VulkanTestSkipped;
        }
        std::memset(block, 0, BlockBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        const auto shaders = DepthFastClearHarness::Compile(*device);
        bool ran = SyncFailureCase(*device, context, shaders, block);
        if (const auto* recorder = Recorder::Active(); recorder != nullptr && !recorder->HasTimeline()) {
            std::puts("staging copy: skipped, the device has no timeline semaphores to hold a batch on the GPU");
        } else {
            StagingKeepCase(*device, context, block + PlaneBytes);
            ran = true;
        }
        device->WaitIdle();
        ClearDepthSurfaces(context.device);
        GuestAllocations::Mutation().Remove(block);
        ReleaseWatched(block, BlockBytes);
        for (const auto& failure : failures) std::cerr << failure << '\n';
        if (!failures.empty()) return 1;
        return ran ? 0 : VulkanTestSkipped;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
