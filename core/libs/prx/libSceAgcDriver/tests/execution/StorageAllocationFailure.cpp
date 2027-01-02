#include "../AllocationCounter.hpp"
#include "../WatchedBlock.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

namespace Graphics {

struct TextureDetilerTestAccess {
    static VkPipeline Pipeline(TextureDetiler& detiler, TextureTileMode tileMode, std::uint32_t elementBytes) { return detiler.pipeline(tileMode, elementBytes, false, false); }
};

}

}

namespace {

using namespace AgcDriver::Graphics;

constexpr std::size_t UnitBytes = 65536;
constexpr std::size_t BlockBytes = 4 * UnitBytes;
constexpr std::size_t MaxAllocations = 4096;

std::vector<std::string> failures;

PFN_vkGetDeviceProcAddr originalProc = nullptr;
PFN_vkCreateComputePipelines originalCreate = nullptr;
PFN_vkDestroyPipeline originalDestroy = nullptr;
std::atomic<long> livePipelines{0};

VKAPI_ATTR VkResult VKAPI_CALL CreatePipelines(VkDevice device, VkPipelineCache cache, std::uint32_t count, const VkComputePipelineCreateInfo* infos, const VkAllocationCallbacks* callbacks, VkPipeline* pipelines) {
    const auto result = originalCreate(device, cache, count, infos, callbacks, pipelines);
    if (result == VK_SUCCESS) livePipelines.fetch_add(count);
    return result;
}

VKAPI_ATTR void VKAPI_CALL DestroyPipeline(VkDevice device, VkPipeline pipeline, const VkAllocationCallbacks* callbacks) {
    if (pipeline != VK_NULL_HANDLE) livePipelines.fetch_sub(1);
    originalDestroy(device, pipeline, callbacks);
}

PFN_vkVoidFunction VKAPI_CALL Resolve(VkDevice device, const char* name) {
    if (std::strcmp(name, "vkCreateComputePipelines") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&CreatePipelines);
    if (std::strcmp(name, "vkDestroyPipeline") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&DestroyPipeline);
    return originalProc(device, name);
}

template <typename Call>
bool FailAllocation(std::size_t failAfter, bool& threw, Call&& call) {
    threw = false;
    FailAllocationsAfter_nid_no_patch(failAfter);
    try {
        call();
    } catch (const std::bad_alloc&) {
        threw = true;
    }
    const bool reached = !AllocationFailurePending_nid_no_patch();
    StopAllocationFailures_nid_no_patch();
    return reached;
}

void DetilePipelineCase(const Context& context) {
    originalProc = context.deviceProc;
    originalCreate = context.Function<PFN_vkCreateComputePipelines>("vkCreateComputePipelines");
    originalDestroy = context.Function<PFN_vkDestroyPipeline>("vkDestroyPipeline");
    auto probed = context;
    probed.functions = nullptr;
    probed.deviceProc = &Resolve;
    std::size_t aborted = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        Require(failAfter < MaxAllocations, "detile pipeline: the allocation sweep did not end");
        const auto at = "detile pipeline, failing allocation " + std::to_string(failAfter);
        const auto before = livePipelines.load();
        bool reached = false;
        {
            TextureDetiler detiler(probed);
            bool threw = false;
            reached = FailAllocation(failAfter, threw, [&] { TextureDetilerTestAccess::Pipeline(detiler, TextureTileMode::kZ64KBX, 4); });
            aborted += threw;
            const auto created = livePipelines.load();
            const auto pipeline = TextureDetilerTestAccess::Pipeline(detiler, TextureTileMode::kZ64KBX, 4);
            if (threw && livePipelines.load() != created + 1) failures.push_back(at + ": the next request did not create the pipeline");
            if (TextureDetilerTestAccess::Pipeline(detiler, TextureTileMode::kZ64KBX, 4) != pipeline) failures.push_back(at + ": the pipeline was not kept");
        }
        if (const auto left = livePipelines.load() - before; left != 0) failures.push_back(at + ": " + std::to_string(left) + " pipelines outlived the detiler");
        if (!reached) break;
    }
    if (aborted == 0) failures.push_back("detile pipeline: no failed allocation left the request");
    std::printf("detile pipeline: %zu requests aborted\n", aborted);
}

void ClearImage(const Context& context, const StorageTexture& texture, float value) {
    CommandBatch batch(context);
    const auto commands = batch.Handle();
    const auto barrier = context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier");
    VkMemoryBarrier all{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    all.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    all.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    barrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &all, 0, nullptr, 0, nullptr);
    VkClearColorValue color{};
    color.float32[0] = value;
    const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    context.Function<PFN_vkCmdClearColorImage>("vkCmdClearColorImage")(commands, texture.Image(), VK_IMAGE_LAYOUT_GENERAL, &color, 1, &range);
    barrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &all, 0, nullptr, 0, nullptr);
    batch.SubmitAndWait();
}

void GpuWriteFlagsCase(AgcDriver::VulkanDevice& device, const Context& context, std::uint8_t* block) {
    GuestTextureResource resource{};
    resource.baseAddress = reinterpret_cast<std::uintptr_t>(block);
    resource.width = 256;
    resource.height = 256;
    resource.mipCount = 1;
    resource.allocatedMipCount = 1;
    resource.tileMode = TextureTileMode::kZ64KBX;
    resource.dimension = TextureDimension::k2D;
    resource.format = 22;
    resource.dstSelX = 4;
    resource.dstSelY = 5;
    resource.dstSelZ = 6;
    resource.dstSelW = 7;
    std::size_t aborted = 0;
    for (std::size_t failAfter = 0;; ++failAfter) {
        Require(failAfter < MaxAllocations, "GPU write flags: the allocation sweep did not end");
        const auto at = "GPU write flags, failing allocation " + std::to_string(failAfter);
        const float value = failAfter % 2 == 0 ? 0.5f : 0.25f;
        std::memset(block, 0, BlockBytes);
        bool reached = false;
        bool threw = false;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            const auto texture = StorageTexture::Create(context, *context.detiler, resource, 0);
            Require(texture->TrackedUnits() == 4, "GPU write flags: the image is not tracked as four units");
            device.WaitIdle();
            ClearImage(context, *texture, value);
            reached = FailAllocation(failAfter, threw, [&] { texture->MarkWholeWritten(); });
            aborted += threw;
            texture->MarkWholeWritten();
            StorageTexture::FlushPending(resource.baseAddress, BlockBytes, nullptr, "test");
        }
        device.WaitIdle();
        AgcDriver::GuestMemory::FlushGpuWrites(resource.baseAddress, BlockBytes);
        std::size_t wrong = 0;
        for (std::size_t offset = 0; offset < BlockBytes; offset += sizeof(value)) wrong += std::memcmp(block + offset, &value, sizeof(value)) != 0;
        if (wrong != 0) failures.push_back(at + ": " + std::to_string(wrong) + " texels in guest memory do not hold the image's results");
        if (!reached) break;
    }
    if (aborted == 0) failures.push_back("GPU write flags: no failed allocation left the write");
    std::printf("GPU write flags: %zu writes aborted\n", aborted);
}

}

int main() {
#ifndef APS5_AGC_ALLOCATION_COUNT
    std::puts("skipped: the driver's allocator is wrapped only in MinGW and Linux x86-64 test builds");
    return VulkanTestSkipped;
#else
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        DetilePipelineCase(context);
        bool skipped = false;
        if (auto* block = static_cast<std::uint8_t*>(AllocateWatched(BlockBytes, UnitBytes))) {
            GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
            GpuWriteFlagsCase(*device, context, block);
            GuestAllocations::Mutation().Remove(block);
            ReleaseWatched(block, BlockBytes);
        } else {
            std::puts("GPU write flags: skipped, guest memory is not write-watched here");
            skipped = true;
        }
        for (const auto& failure : failures) std::cerr << failure << '\n';
        if (!failures.empty()) return 1;
        return skipped ? VulkanTestSkipped : 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
#endif
}
