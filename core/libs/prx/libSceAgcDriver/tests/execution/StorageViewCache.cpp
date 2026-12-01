#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "VulkanTestDevice.hpp"
#ifdef APS5_AGC_ALLOCATION_COUNT
#include "../AllocationCounter.hpp"
#endif
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <vector>

namespace {

using AgcDriver::Graphics::Context;
using AgcDriver::Graphics::DescribeSurface;
using AgcDriver::Graphics::GuestTextureResource;
using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::StorageTexture;
using AgcDriver::Graphics::TextureDetiler;
using AgcDriver::Graphics::TextureDimension;
using AgcDriver::Graphics::TextureTileMode;

constexpr std::uint32_t Side = 64;
constexpr std::uint32_t MipCount = 2;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t Format16_16Float = 29;
constexpr std::uint32_t Format32_32Float = 64;
constexpr std::size_t UnitBytes = 65536;

std::vector<std::string> failures;

void Fail(std::string failure) {
    failures.push_back(std::move(failure));
}

PFN_vkGetDeviceProcAddr originalProc = nullptr;
PFN_vkCreateImageView originalCreateView = nullptr;
PFN_vkDestroyImageView originalDestroyView = nullptr;
std::atomic<long> liveViews{0};
std::atomic<bool> failNextView{false};
std::atomic<long> failViewAt{0};
std::atomic<long> elementViews{0};

VKAPI_ATTR VkResult VKAPI_CALL CreateView(VkDevice device, const VkImageViewCreateInfo* info, const VkAllocationCallbacks* callbacks, VkImageView* view) {
    if (failNextView.exchange(false)) return VK_ERROR_OUT_OF_HOST_MEMORY;
    if (failViewAt.load() > 0 && failViewAt.fetch_sub(1) == 1) return VK_ERROR_OUT_OF_HOST_MEMORY;
    const auto result = originalCreateView(device, info, callbacks, view);
    if (result == VK_SUCCESS) liveViews.fetch_add(1);
    if (result == VK_SUCCESS && info->format == TextureDetiler::ImageElementFormat(4)) elementViews.fetch_add(1);
    return result;
}

VKAPI_ATTR void VKAPI_CALL DestroyView(VkDevice device, VkImageView view, const VkAllocationCallbacks* callbacks) {
    if (view != VK_NULL_HANDLE) liveViews.fetch_sub(1);
    originalDestroyView(device, view, callbacks);
}

PFN_vkVoidFunction VKAPI_CALL Resolve(VkDevice device, const char* name) {
    if (std::strcmp(name, "vkCreateImageView") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&CreateView);
    if (std::strcmp(name, "vkDestroyImageView") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&DestroyView);
    return originalProc(device, name);
}

class GuestBlock {
public:
    explicit GuestBlock(std::size_t bytes) : bytes(bytes) {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, UnitBytes));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
        void* mapped = mmap(nullptr, bytes + UnitBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + UnitBytes - 1) & ~(static_cast<std::uintptr_t>(UnitBytes) - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + bytes != begin + bytes + UnitBytes) munmap(reinterpret_cast<void*>(aligned + bytes), begin + UnitBytes - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
        }
#endif
        Require(block != nullptr, "storage view cache: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, bytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, bytes);
#else
        munmap(block, bytes);
        if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, bytes);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* Data() { return block; }

private:
    std::uint8_t* block = nullptr;
    std::size_t bytes = 0;
};

struct Resource {
    const char* name;
    std::uint32_t format;
    TextureDimension dimension;
};

constexpr std::array<Resource, 4> Resources{{
    {"32-bit float", Format32Float, TextureDimension::k2D},
    {"32-bit float array", Format32Float, TextureDimension::k2DArray},
    {"16-bit float pair", Format16_16Float, TextureDimension::k2D},
    {"32-bit float pair", Format32_32Float, TextureDimension::k2D},
}};

struct ViewKind {
    const char* name;
    std::size_t resource;
    std::function<VkImageView(StorageTexture&)> get;
    std::function<const char*(const Context&)> missing;
};

struct Fixture {
    const Context& context;
    TextureDetiler& detiler;
    std::vector<GuestTextureResource> resources;
    AgcDriver::VulkanDevice& device;
    std::shared_ptr<StorageTexture> Make(std::size_t resource) const { return StorageTexture::Create(context, detiler, resources[resource], 0); }
};

long ViewsSince(long base) {
    return liveViews.load() - base;
}

long SettledViewsSince(long base) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (ViewsSince(base) != 0 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return ViewsSince(base);
}

void Balanced(const Fixture& fixture, long before, const std::string& at) {
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        fixture.device.WaitIdle();
    }
    if (const auto left = SettledViewsSince(before); left != 0) Fail(at + ": " + std::to_string(left) + " image views outlived the texture");
}

void RetryAfterFailure(const ViewKind& kind, StorageTexture& texture, long base, const std::string& at) {
    if (ViewsSince(base) != 0) Fail(at + ": " + std::to_string(ViewsSince(base)) + " image views outlived the failed request");
    VkImageView view = VK_NULL_HANDLE;
    try {
        view = kind.get(texture);
    } catch (const std::exception& error) {
        Fail(at + ": the retry threw: " + error.what());
        return;
    }
    if (view == VK_NULL_HANDLE) Fail(at + ": the retry returned no view");
    if (kind.get(texture) != view) Fail(at + ": the cache did not keep the retried view");
    if (ViewsSince(base) != 1) Fail(at + ": the texture owns " + std::to_string(ViewsSince(base)) + " image views after the retry instead of 1");
}

bool Exercise(const Fixture& fixture, const ViewKind& kind) {
    if (const auto* missing = kind.missing(fixture.context)) {
        std::printf("%s: not run, the device lacks %s\n", kind.name, missing);
        return false;
    }
    {
        const auto before = liveViews.load();
        try {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            const auto probe = fixture.Make(kind.resource);
            const auto base = liveViews.load();
            const auto view = kind.get(*probe);
            if (view == VK_NULL_HANDLE || kind.get(*probe) != view || ViewsSince(base) != 1) Fail(std::string(kind.name) + ": the first request did not create and cache one view");
        } catch (const std::exception& error) {
            Fail(std::string(kind.name) + ": the request threw on a device that supports it: " + error.what());
            return true;
        }
        Balanced(fixture, before, kind.name);
    }
    {
        const auto before = liveViews.load();
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            const auto texture = fixture.Make(kind.resource);
            const auto base = liveViews.load();
            failNextView = true;
            bool threw = false;
            try {
                kind.get(*texture);
            } catch (const std::exception&) {
                threw = true;
            }
            const bool reached = !failNextView.exchange(false);
            if (!reached || !threw) Fail(std::string(kind.name) + ": the failing vkCreateImageView was not reached or not reported");
            RetryAfterFailure(kind, *texture, base, std::string(kind.name) + ", failing vkCreateImageView");
        }
        Balanced(fixture, before, std::string(kind.name) + ", failing vkCreateImageView");
    }
    std::size_t cases = 0;
#ifdef APS5_AGC_ALLOCATION_COUNT
    for (std::size_t failAfter = 0;; ++failAfter) {
        Require(failAfter < 4096, std::string(kind.name) + ": the allocation sweep did not end");
        const auto at = std::string(kind.name) + ", failing allocation " + std::to_string(failAfter);
        const auto before = liveViews.load();
        bool failed = false;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            const auto texture = fixture.Make(kind.resource);
            const auto base = liveViews.load();
            FailAllocationsAfter_nid_no_patch(failAfter);
            bool threw = false;
            try {
                kind.get(*texture);
            } catch (const std::bad_alloc&) {
                threw = true;
            }
            failed = !AllocationFailurePending_nid_no_patch();
            StopAllocationFailures_nid_no_patch();
            if (failed) {
                ++cases;
                if (threw) RetryAfterFailure(kind, *texture, base, at);
                else Fail(at + ": the request did not report the failure");
            }
            if (!failed && threw) Fail(at + ": the request threw with no allocation failure taken");
        }
        Balanced(fixture, before, at);
        if (!failed) break;
    }
    if (cases == 0) Fail(std::string(kind.name) + ": the request made no allocation to fail");
#endif
    std::printf("%s: a failed vkCreateImageView and %zu failed allocations each left no view behind, the retry cached one, and every texture released its views\n", kind.name, cases);
    return true;
}

bool ExerciseUpload(const Fixture& fixture) {
    const char* name = "the element views of an upload";
    if (!fixture.context.singlePassStorage) {
        std::printf("%s: not run, the device has no single-pass storage uploads\n", name);
        return false;
    }
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto& resource = fixture.resources[0];
        if (AgcDriver::Graphics::HostImportFor(fixture.context, resource.baseAddress, static_cast<std::size_t>(DescribeSurface(resource).guestBytes)) == nullptr) {
            std::printf("%s: not run, the guest block has no host import, so the upload takes the CPU path\n", name);
            return false;
        }
    }
    elementViews = 0;
    {
        const auto before = liveViews.load();
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            fixture.Make(0);
        }
        Balanced(fixture, before, name);
    }
    if (elementViews.load() == 0) {
        Fail(std::string(name) + ": the upload created no element view");
        return true;
    }
    std::size_t views = 0;
    for (long failAt = 1;; ++failAt) {
        const auto before = liveViews.load();
        elementViews = 0;
        failViewAt = failAt;
        bool threw = false;
        try {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            fixture.Make(0);
        } catch (const std::exception&) {
            threw = true;
        }
        const bool reached = failViewAt.exchange(0) <= 0;
        Balanced(fixture, before, std::string(name) + ", failing view " + std::to_string(failAt));
        if (!reached) {
            if (threw) Fail(std::string(name) + ", failing view " + std::to_string(failAt) + ": the upload threw although no view creation failed");
            break;
        }
        ++views;
        if (!threw) Fail(std::string(name) + ", failing view " + std::to_string(failAt) + ": the failure was not reported");
    }
    std::size_t cases = 0;
#ifdef APS5_AGC_ALLOCATION_COUNT
    for (std::size_t failAfter = 0;; ++failAfter) {
        Require(failAfter < 4096, std::string(name) + ": the allocation sweep did not end");
        const auto before = liveViews.load();
        bool threw = false;
        bool failed = false;
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            FailAllocationsAfter_nid_no_patch(failAfter);
            try {
                fixture.Make(0);
            } catch (const std::bad_alloc&) {
                threw = true;
            }
            failed = !AllocationFailurePending_nid_no_patch();
            StopAllocationFailures_nid_no_patch();
        }
        if (!failed) {
            if (threw) Fail(std::string(name) + ", failing allocation " + std::to_string(failAfter) + ": the upload threw although no allocation failed");
            break;
        }
        ++cases;
        const auto at = std::string(name) + ", failing allocation " + std::to_string(failAfter);
        if (!threw) Fail(at + ": the upload did not report the failure");
        Balanced(fixture, before, at);
    }
#endif
    std::printf("%s: %zu failed vkCreateImageView calls and %zu failed allocations each left no view behind\n", name, views, cases);
    return true;
}

bool StorageFeature(const Context& context, VkFormat format) {
    VkFormatProperties properties{};
    context.formatProperties(context.physical, format, &properties);
    return (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) != 0;
}

void Run(AgcDriver::VulkanDevice& device) {
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex(), std::defer_lock);
    std::vector<GuestTextureResource> resources;
    std::uint64_t guestBytes = 0;
    for (const auto& kind : Resources) {
        GuestTextureResource resource{};
        resource.width = Side;
        resource.height = Side;
        resource.mipCount = MipCount;
        resource.tileMode = TextureTileMode::kStandard64KB;
        resource.dimension = kind.dimension;
        resource.depthOrLastArray = kind.dimension == TextureDimension::k2DArray ? 1u : 0u;
        resource.format = kind.format;
        resource.dstSelX = 4;
        resource.dstSelY = 5;
        resource.dstSelZ = 6;
        resource.dstSelW = 7;
        guestBytes = std::max(guestBytes, DescribeSurface(resource).guestBytes);
        resources.push_back(resource);
    }
    GuestBlock block(static_cast<std::size_t>((guestBytes + UnitBytes - 1) / UnitBytes * UnitBytes));
    for (auto& resource : resources) resource.baseAddress = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block.Data()));
    std::memset(block.Data(), 0, static_cast<std::size_t>(guestBytes));

    auto context = device.graphicsContext();
    gpu.lock();
    TextureDetiler detiler(context);
    gpu.unlock();
    originalProc = context.deviceProc;
    originalCreateView = context.Function<PFN_vkCreateImageView>("vkCreateImageView");
    originalDestroyView = context.Function<PFN_vkDestroyImageView>("vkDestroyImageView");
    context.functions = nullptr;
    context.deviceProc = &Resolve;
    context.detiler = &detiler;
    const Fixture fixture{context, detiler, resources, device};
    const auto always = [](const Context&) -> const char* { return nullptr; };
    const std::vector<ViewKind> kinds{
        {"a view of another mip", 0, [](StorageTexture& texture) { return texture.View(1); }, always},
        {"a first-layer view of a 2D array", 1, [](StorageTexture& texture) { return texture.FirstLayerView(0); }, always},
        {"a 2D array view of a 2D surface", 0, [](StorageTexture& texture) { return texture.StorageView(0, false, false, true); }, always},
        {"an atomic view", 0, [](StorageTexture& texture) { return texture.AtomicView(0, false); }, always},
        {"an attachment view", 0, [](StorageTexture& texture) { return texture.AttachmentView(VK_FORMAT_R32_SFLOAT); }, always},
        {"a UINT storage view", 2, [](StorageTexture& texture) { return texture.StorageView(0, false, true); }, [](const Context& context) { return StorageFeature(context, VK_FORMAT_R16G16_SFLOAT) && StorageFeature(context, VK_FORMAT_R16G16_UINT) ? nullptr : "storage images of R16G16_SFLOAT and R16G16_UINT"; }},
        {"a 64-bit atomic view", 3, [](StorageTexture& texture) { return texture.Atomic64View(0, false); }, [](const Context& context) { return StorageFeature(context, VK_FORMAT_R32G32_SFLOAT) && StorageFeature(context, context.imageInt64Atomics ? VK_FORMAT_R64_UINT : VK_FORMAT_R32G32_UINT) ? nullptr : "storage images of R32G32_SFLOAT and of its 64-bit atomic view format"; }},
    };
    std::size_t ran = 0;
    for (const auto& kind : kinds) ran += Exercise(fixture, kind) ? 1 : 0;
    const std::size_t total = kinds.size() + 1;
    ran += ExerciseUpload(fixture) ? 1 : 0;
    std::printf("%zu of %zu cases ran\n", ran, total);
    gpu.lock();
    device.WaitIdle();
}

}

int main() {
    try {
        const auto device = [] {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            return OpenVulkanTestDevice();
        }();
        if (!device) return VulkanTestSkipped;
        const auto views = liveViews.load();
        Run(*device);
        if (const auto left = SettledViewsSince(views); left != 0) Fail(std::to_string(left) + " image views outlived the test");
        for (const auto& failure : failures) std::cerr << failure << '\n';
        return failures.empty() ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
