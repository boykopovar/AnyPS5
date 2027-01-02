#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace AgcDriver {
struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};
}

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::Recorder;
using AgcDriver::Graphics::StorageTexture;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Side = 512;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t TileR64KBX = 0x1b;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Type2DArray = 13;
constexpr std::uint64_t SurfaceBytes = std::uint64_t{Side} * Side * 4u;
constexpr std::uint64_t Stride = 0x10000;
constexpr std::uint64_t FixedBudget = 16ull << 20u;
constexpr std::uint64_t TestBudget = 32ull << 20u;
constexpr std::uint32_t MaxSurfaces = 80;

alignas(256) constexpr std::array<std::uint32_t, 8> StoreCode{
    0x7e020280, 0x7e0402f2, 0x7e0602f2, 0x7e0802f2, 0x7e0a02f2, 0xf0201f08, 0x00010200, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 12> StoreTwoLayersCode{
    0x7e020280, 0x7e0602f2, 0x7e0802f2, 0x7e0a02f2, 0x7e0c02f2, 0x7e040280, 0xf0201f28, 0x00010300, 0x7e040281, 0xf0201f28, 0x00010300, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 10> StoreTwoImagesCode{
    0x7e020280, 0x7e0402f4, 0x7e0602f4, 0x7e0802f4, 0x7e0a02f4, 0xf0201f08, 0x00010200, 0xf0201f08, 0x00030200, 0xbf810000,
};

constexpr std::uint32_t DrawSide = 64;
constexpr std::size_t TiledTargetBytes = 0x10000;

constexpr std::array<std::array<float, 4>, 3> DrawVertices{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f},
}};

alignas(256) constexpr std::array<std::uint32_t, 6> DrawVertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 14> DrawTwoImagesCode{
    0x7e3c0f00, 0x7e3e0f01, 0x7e2802f4, 0x7e2a02f4, 0x7e2c02f4, 0x7e2e02f4, 0xf0201f08, 0x0001141e, 0xf0201f08, 0x0003141e, 0x7e0e02f2, 0xf800180f, 0x07070707, 0xbf810000,
};

std::uint32_t Marker(std::uint32_t surface) {
    return 0x5a000000u | surface;
}

std::array<std::uint32_t, 8> TextureDescriptor(std::uint64_t address, std::uint32_t layers) {
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32UInt << 20u) | (((Side - 1u) & 3u) << 30u),
        ((Side - 1u) >> 2u) | ((Side - 1u) << 14u),
        0xfacu | (TileR64KBX << 20u) | ((layers > 1u ? Type2DArray : Type2D) << 28u),
        layers - 1u,
        0u,
        0u,
        0u,
    };
}

void RecordCode(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData) {
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{32, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = true;
    const auto result = ShaderRecompiler::Recompile(request);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
}

void Record(AgcDriver::VulkanDevice& device, std::uint64_t address, std::uint32_t layers = 1) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto texture = TextureDescriptor(address, layers);
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    RecordCode(device, layers > 1u ? std::span<const std::uint32_t>(StoreTwoLayersCode) : std::span<const std::uint32_t>(StoreCode), userData);
}

std::vector<std::uint32_t> TwoImageUserData(std::uint64_t first, std::uint64_t second) {
    std::vector<std::uint32_t> userData(20, 0u);
    const auto firstTexture = TextureDescriptor(first, 1);
    const auto secondTexture = TextureDescriptor(second, 1);
    std::copy(firstTexture.begin(), firstTexture.end(), userData.begin() + 4);
    std::copy(secondTexture.begin(), secondTexture.end(), userData.begin() + 12);
    return userData;
}

void RecordTwoImages(AgcDriver::VulkanDevice& device, std::uint64_t first, std::uint64_t second) {
    RecordCode(device, StoreTwoImagesCode, TwoImageUserData(first, second));
}

std::shared_ptr<StorageTexture> Store(AgcDriver::VulkanDevice& device, std::uint64_t base, std::uint32_t surface, bool flush = true) {
    const auto address = base + surface * Stride;
    Record(device, address);
    device.WaitIdle();
    if (!flush) return StorageTexture::FindLive(address, SurfaceBytes);
    StorageTexture::FlushPending(address, static_cast<std::size_t>(SurfaceBytes), nullptr, "test");
    device.WaitIdle();
    return StorageTexture::FindLive(address, SurfaceBytes);
}

bool DrawTwoImages(AgcDriver::VulkanDevice& device, std::uint64_t first, std::uint64_t second, std::uint64_t pixels, bool tiled) {
    constexpr std::uint32_t waveSize = 64;
    const auto& target = device.Target();
    const auto vertices = reinterpret_cast<std::uintptr_t>(DrawVertices.data());
    const std::vector<std::uint32_t> vertexUserData{static_cast<std::uint32_t>(vertices), static_cast<std::uint32_t>((vertices >> 32u) & 0xffffu) | (16u << 16u), static_cast<std::uint32_t>(DrawVertices.size()), 0x01016facu};
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(DrawVertexCode.data()), std::as_bytes(std::span(DrawVertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(DrawVertexCode.data()), DrawVertexCode, 0, {}},
        {waveSize, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    const auto vertexResult = ShaderRecompiler::Recompile(vertex);
    const auto vertexPush = static_cast<std::uint32_t>(vertexResult.pushConstants.size());
    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    pixel.posX = true;
    pixel.posY = true;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    const auto pixelUserData = TwoImageUserData(first, second);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(DrawTwoImagesCode.data()), std::as_bytes(std::span(DrawTwoImagesCode))}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(DrawTwoImagesCode.data()), DrawTwoImagesCode, 0, {}},
        {waveSize, 0, pixelUserData, std::nullopt, pixel, std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    const auto pixelResult = ShaderRecompiler::Recompile(fragment);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertexResult, 0},
        {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)}
    }};
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, waveSize, waveSize, std::nullopt, std::nullopt};
    state.color = {pixels, {DrawSide, DrawSide}, VK_FORMAT_R8G8B8A8_UNORM, DrawSide * DrawSide * 4u, 0xe4u};
    if (tiled) {
        state.color.tileMode = AgcDriver::Graphics::ColorTileMode::RenderTarget;
        state.color.bytes = TiledTargetBytes;
    }
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {DrawSide, DrawSide};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(DrawSide), static_cast<float>(DrawSide), -static_cast<float>(DrawSide), 0, 1};
    state.scissor = {{0, 0}, {DrawSide, DrawSide}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(DrawVertices.size()), 0, 1, 0, false};
    const auto submissions = Recorder::Active() != nullptr ? Recorder::Active()->Submissions() : 0u;
    device.Draw(state, draw, shaders);
    return Recorder::Active() != nullptr && Recorder::Active()->Recording() && Recorder::Active()->Submissions() == submissions;
}

std::atomic<std::uint64_t> watchedStore{0};
std::atomic<bool> watchedStoreSeen{false};

enum class EvictedStoreCase { Dispatch, RecordedDraw, SynchronousDraw };

int EvictedImageStore(AgcDriver::VulkanDevice& device, std::uint64_t base, EvictedStoreCase mode, bool tiledTarget) {
    const bool draw = mode != EvictedStoreCase::Dispatch;
    const auto second = base + SurfaceBytes;
    const auto target = second + SurfaceBytes;
    const auto cached = [](std::uint64_t address) { return StorageTexture::FindLive(address, SurfaceBytes) != nullptr; };
    const auto holding = [](std::uint64_t address, std::uint32_t value) {
        return std::ranges::count(std::span(reinterpret_cast<const std::uint32_t*>(address), SurfaceBytes / 4u), value);
    };
    constexpr std::uint32_t FirstStore = 0x3f800000;
    constexpr std::uint32_t SecondStore = 0x40000000;
    const auto bytes = Store(device, base, 0)->BudgetBytes();
    const auto texels = draw ? static_cast<std::ptrdiff_t>(DrawSide * DrawSide) : holding(base, FirstStore);
    Require(holding(base, FirstStore) != 0 && holding(base, SecondStore) == 0, "the first dispatch did not store its value alone");
    if (draw) {
        watchedStore = target;
        StorageTexture::SetFlushingRangeHookForTest([](std::uint64_t address, std::size_t) {
            if (address == watchedStore) watchedStoreSeen = true;
        });
        const bool recorded = DrawTwoImages(device, base, second, target, tiledTarget);
        StorageTexture::SetFlushingRangeHookForTest(nullptr);
        if (mode == EvictedStoreCase::RecordedDraw && !recorded) {
            std::puts("skipped, the draw was not recorded");
            return VulkanTestSkipped;
        }
        Require(recorded == (mode == EvictedStoreCase::RecordedDraw), "the synchronous draw was recorded");
    } else {
        for (int present = 0; present < 4; ++present) Recorder::CountPresent();
        AgcDriver::Graphics::OverrideCacheBudgetForTest(bytes);
        RecordTwoImages(device, base, second);
    }
    Require(!cached(base) && cached(second), "the second image did not evict the first while the work was built, so the case tests nothing");
    Require(!tiledTarget || StorageTexture::FindLive(target, TiledTargetBytes) == nullptr, "the images did not evict the color target while the draw was built, so the case tests nothing");
    device.WaitIdle();
    if (tiledTarget) {
        StorageTexture::FlushPending(target, TiledTargetBytes, nullptr, "test");
        device.WaitIdle();
        Require(std::ranges::count(std::span(reinterpret_cast<const std::uint32_t*>(target), TiledTargetBytes / 4u), 0xffffffffu) == texels, "the color target evicted before the draw was recorded lost its results");
        Require(watchedStoreSeen, "the color target was not stored from the cache by its draw, so the case tests nothing");
    }
    for (const auto address : {base, second}) StorageTexture::FlushPending(address, static_cast<std::size_t>(SurfaceBytes), nullptr, "test");
    device.WaitIdle();
    Require(holding(second, SecondStore) == texels, "the image made last lost its results");
    Require(holding(base, SecondStore) == texels, "the image evicted before the work was recorded lost its results");
    return 0;
}

void RetainedImageBudget(AgcDriver::VulkanDevice& device, std::uint64_t base) {
    using AgcDriver::Graphics::OverrideCacheBudgetForTest;
    const auto cached = [&](std::uint32_t surface) {
        return StorageTexture::FindLive(base + surface * Stride, SurfaceBytes) != nullptr;
    };
    auto retained = Store(device, base, 0);
    Require(retained != nullptr, "the first image was not cached");
    OverrideCacheBudgetForTest(2u * retained->BudgetBytes());
    Require(Store(device, base, 1) != nullptr, "the second image was not cached");
    Require(Store(device, base, 2) != nullptr && !retained->Cached(), "the third image did not evict the retained image");
    Require(!cached(1), "the admission did not account for the retained image it evicted");
    Require(Store(device, base, 3) != nullptr && !cached(2), "the retained image was not charged against the storage budget");
    retained.reset();
    Require(Store(device, base, 4) != nullptr && cached(3), "the storage budget did not recover after the last reference dropped");
}

void CompletedDirtyImage(AgcDriver::VulkanDevice& device, std::uint64_t base, bool cachedResources) {
    const auto second = base + SurfaceBytes;
    const auto third = second + SurfaceBytes;
    const auto cached = [](std::uint64_t address) { return StorageTexture::FindLive(address, SurfaceBytes) != nullptr; };
    auto& resources = AgcDriver::Graphics::SharedResourceCache();
    const auto cacheSize = resources.Size();
    auto completed = Store(device, base, 0, false);
    Require(completed != nullptr && completed->Dirty(), "the completed writer did not leave dirty storage");
    if (cachedResources) Require(resources.Size() > cacheSize, "the completed dispatch did not retain its cached resources");
    const auto budget = 2u * completed->BudgetBytes();
    completed.reset();
    AgcDriver::Graphics::OverrideCacheBudgetForTest(budget);
    Record(device, second);
    Record(device, third);
    Require(cached(base) && cached(second) && cached(third) && StorageTexture::LiveBudgetBytes() > budget,
        "admission did not preserve the dirty and recorder-owned images over budget");
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(Recorder::Active() != nullptr && Recorder::Active()->Recording(), "the unrelated writes are not recording");
        device.SubmitRecorded(true);
    }
    const bool reclaimed = !cached(base);
    const bool kept = cached(second) && cached(third);
    device.WaitIdle();
    Require(reclaimed, "submission did not reclaim the completed dirty image");
    Require(kept, "submission reclaimed an image still used by the recorder");
    Require(*reinterpret_cast<const std::uint32_t*>(base) == 0x3f800000u, "reclaim lost the completed shader store");
}

void ReleaseWhileStoringLayer(AgcDriver::VulkanDevice& device, std::uint64_t base) {
    const auto second = base + SurfaceBytes;
    const auto stored = [](std::uint64_t layer) {
        const std::span<const std::uint32_t> texels(reinterpret_cast<const std::uint32_t*>(layer), SurfaceBytes / sizeof(std::uint32_t));
        return std::ranges::find(texels, 0x3f800000u) != texels.end();
    };
    Record(device, base, 2);
    device.WaitIdle();
    {
        const auto image = StorageTexture::FindLive(base, 2u * SurfaceBytes);
        Require(image != nullptr && image->Dirty(), "the dispatch did not leave both layers pending in a cached image");
    }
    static bool released = false;
    StorageTexture::SetFlushSelectedHookForTest([] {
        released = true;
        static_cast<void>(AgcDriver::Graphics::ReleaseTextureCaches(~std::uint64_t{0}));
    });
    StorageTexture::FlushPending(base, static_cast<std::size_t>(SurfaceBytes), nullptr, "test");
    StorageTexture::SetFlushSelectedHookForTest(nullptr);
    device.WaitIdle();
    Require(released, "the store of the first layer never reached the release");
    Require(stored(base), "the first layer was not stored");
    Require(!stored(second), "the store of the first layer stored the second one too");
    {
        const auto image = StorageTexture::FindLive(base, 2u * SurfaceBytes);
        Require(image != nullptr && image->Dirty(), "a release took the image whose first layer was being stored");
    }
    StorageTexture::FlushPending(second, static_cast<std::size_t>(SurfaceBytes), nullptr, "test");
    device.WaitIdle();
    Require(stored(second), "the second layer never reached guest memory");
    Require(AgcDriver::Graphics::ReleaseTextureCaches(~std::uint64_t{0}) != 0 && StorageTexture::FindLive(base, 2u * SurfaceBytes) == nullptr, "a release did not take the image once both layers were stored");
}

void SharedImageReclaim(AgcDriver::VulkanDevice& device, std::uint64_t base) {
    using AgcDriver::Graphics::ShaderResources;
    const auto second = base + SurfaceBytes;
    const auto third = second + SurfaceBytes;
    const auto cached = [](std::uint64_t address) { return StorageTexture::FindLive(address, SurfaceBytes) != nullptr; };
    auto& resources = AgcDriver::Graphics::SharedResourceCache();
    std::uint64_t budget = 0;
    const auto takeReader = [&] {
        const auto image = Store(device, base, 0, false);
        Require(image != nullptr && image->Dirty(), "the completed writer did not leave dirty storage");
        budget = 2u * image->BudgetBytes();
        std::vector<std::shared_ptr<ShaderResources>> taken;
        Require(resources.TryRemoveImage(image.get(), &taken) && taken.size() == 1u, "the dispatch did not leave one cached resource set reading its image");
        return std::move(taken.front());
    };
    auto used = takeReader();
    auto unused = takeReader();
    Require(used != unused, "the second dispatch reused the resource set taken out of the cache");
    const std::weak_ptr<ShaderResources> kept = unused;
    resources.Insert({0xffffffffu, 1u}, used);
    resources.Insert({0xffffffffu, 2u}, std::move(unused));
    unused.reset();
    Require(kept.use_count() == 1, "the unused resource set has an owner besides the cache");
    AgcDriver::Graphics::OverrideCacheBudgetForTest(budget);
    const auto submit = [&] {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(Recorder::Active() != nullptr && Recorder::Active()->Recording(), "the unrelated writes are not recording");
        device.SubmitRecorded(true);
    };
    Record(device, second);
    Record(device, third);
    Require(StorageTexture::LiveBudgetBytes() > budget, "the three images fit the storage budget");
    submit();
    const bool imageKept = cached(base);
    const bool setKept = !kept.expired();
    used.reset();
    Record(device, third);
    submit();
    const bool reclaimed = !cached(base);
    device.WaitIdle();
    Require(imageKept, "submission reclaimed an image that a resource set in use reads");
    Require(setKept, "submission dropped an unused resource set although another set in use keeps its image");
    Require(reclaimed && kept.expired(), "submission did not reclaim the image after its last user finished");
    Require(*reinterpret_cast<const std::uint32_t*>(base) == 0x3f800000u, "reclaim lost the completed shader store");
}

enum class RetainedBatchCase { Budget, ReleaseOpen, ReleaseSubmitted, EvictSubmitted, ClearSubmitted, WrapperSubmitted };

void CheckReleasedUpload(AgcDriver::VulkanDevice& device, Recorder& recorder, std::uint64_t address, RetainedBatchCase scenario) {
    const bool submitted = scenario != RetainedBatchCase::ReleaseOpen;
    std::weak_ptr<StorageTexture> uploaded;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto resource = AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(address, 1));
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
        auto image = AgcDriver::Graphics::CachedStorageSurface(context, resource);
        Require(image && image->Cached() && !image->Dirty() && Recorder::Presents() == 0, "expected a clean cached upload before the first present");
        const auto bytes = image->BudgetBytes();
        uploaded = image;
        image.reset();
        if (submitted) recorder.Submit();
        const auto retainedBytes = [&] { return submitted ? recorder.InFlightKeptBytes() : recorder.OpenKeptBytes(); };
        const auto before = retainedBytes();
        if (scenario == RetainedBatchCase::EvictSubmitted) {
            const auto replacement = AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(address - SurfaceBytes, 1));
            const auto next = AgcDriver::Graphics::CachedStorageSurface(context, replacement);
            Require(next && next->Cached(), "replacement upload was not cached");
        } else if (scenario == RetainedBatchCase::ClearSubmitted) {
            AgcDriver::Graphics::ClearCachedTextures(device.Device());
        } else {
            Require(AgcDriver::Graphics::ReleaseTextureCaches(bytes) == 0, "cache release physically freed an upload still held by a batch");
        }
        const auto held = uploaded.lock();
        Require(held && !held->Cached(), "cache release did not evict the batch's upload");
        const auto charged = retainedBytes();
        Require(scenario == RetainedBatchCase::ClearSubmitted ? charged >= before + bytes : charged == before + bytes, "cache release did not charge the evicted upload to its batch");
        Require((scenario != RetainedBatchCase::ReleaseSubmitted && scenario != RetainedBatchCase::ClearSubmitted) || !recorder.Recording(), "cache release opened a new batch for a submitted upload");
    }
    device.WaitIdle();
    Require(uploaded.expired(), "the evicted upload survived completion of its batch");
}

void CheckWrapperHeld(AgcDriver::VulkanDevice& device, Recorder& recorder, std::uint64_t base, std::uint32_t surface) {
    auto image = Store(device, base, surface);
    Require(image && image->Cached(), "the stored surface has no cached storage image");
    const auto bytes = image->BudgetBytes();
    const std::weak_ptr<StorageTexture> used = image;
    image.reset();
    Record(device, base + surface * Stride);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(recorder.Recording(), "the dispatch over the cached image was not left in an open batch");
        recorder.Submit();
        const auto before = recorder.InFlightKeptBytes();
        AgcDriver::Graphics::ClearCachedTextures(device.Device());
        const auto held = used.lock();
        Require(held && !held->Cached(), "clearing the cache did not evict the image the submitted dispatch uses");
        Require(recorder.InFlightKeptBytes() == before + bytes, "an evicted image held by a submitted batch only through its shader resources was not charged to that batch");
    }
    device.WaitIdle();
    Require(used.expired(), "the evicted image survived completion of its batch");
}

int RetainedBatch(RetainedBatchCase scenario) {
#ifdef _WIN32
    Require(_putenv_s("APS5_TEXTURE_CACHE_MIB", "32") == 0, "cannot set the test cache budget");
    Require(_putenv_s("APS5_NO_RESOURCE_CACHE", "1") == 0, "cannot disable the resource cache for the retained-batch test");
#else
    Require(setenv("APS5_TEXTURE_CACHE_MIB", "32", 1) == 0, "cannot set the test cache budget");
    Require(setenv("APS5_NO_RESOURCE_CACHE", "1", 1) == 0, "cannot disable the resource cache for the retained-batch test");
#endif
    const auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    std::vector<std::uint32_t> storage((SurfaceBytes + MaxSurfaces * Stride + Stride) / 4u, 0u);
    auto* texels = reinterpret_cast<std::uint32_t*>((reinterpret_cast<std::uintptr_t>(storage.data()) + Stride - 1u) & ~std::uintptr_t{Stride - 1u});
    const auto base = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    const auto blockBytes = static_cast<std::size_t>(SurfaceBytes + (MaxSurfaces - 1u) * Stride);
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(texels, blockBytes, true, true, true);
    }
    const auto release = [&] {
        device->WaitIdle();
        AgcDriver::Graphics::ClearCachedTextures(device->Device());
        GuestAllocations::Mutation mutation;
        mutation.Remove(texels);
    };
    try {
        Record(*device, base);
        auto retained = StorageTexture::FindLive(base, SurfaceBytes);
        Require(retained != nullptr, "surface 0 has no cached storage image");
        const auto retainedBytes = retained->BudgetBytes();
        auto* recorder = Recorder::Active();
        Require(recorder != nullptr && recorder->Recording(), "the surface dispatch was not left in an open batch");
        if (scenario == RetainedBatchCase::Budget) {
            const auto beforeEviction = recorder->OpenKeptBytes();
            {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                recorder->KeepBytes(retained.get(), retainedBytes);
                Require(recorder->OpenKeptBytes() == beforeEviction + retainedBytes, "the batch already counted the newly cached storage image");
                recorder->ForgetKeptBytes(retained.get());
            }
            const auto capacity = static_cast<std::uint32_t>(TestBudget / retainedBytes);
            Require(capacity + 1u < MaxSurfaces, "the eviction set exceeds the test storage");
            retained.reset();
            for (std::uint32_t surface = 1; surface <= capacity; ++surface) Record(*device, base + surface * Stride);
            Require(StorageTexture::FindLive(base, SurfaceBytes) != nullptr, "storage admission evicted an image held by an open batch");
            Require(StorageTexture::LiveBudgetBytes() > TestBudget, "storage admission did not count the open batch's images over budget");
            Require(recorder->Recording(), "the stores did not leave a batch open under storage pressure");
            device->WaitIdle();
            Require(Store(*device, base, capacity + 1u) != nullptr, "admission failed after the batch released its images");
            Require(StorageTexture::LiveBudgetBytes() <= TestBudget, "admission did not recover the budget after the batch completed");
        } else if (scenario == RetainedBatchCase::WrapperSubmitted) {
            retained.reset();
            device->WaitIdle();
            CheckWrapperHeld(*device, *recorder, base, MaxSurfaces - 1u);
        } else {
            CheckReleasedUpload(*device, *recorder, base + (MaxSurfaces - 1u) * Stride, scenario);
        }
    } catch (...) {
        release();
        throw;
    }
    release();
    return 0;
}

int Stalled(bool enabled) {
    constexpr std::uint64_t Submissions = 16;
    constexpr std::uint64_t Keep = 8;
#ifdef _WIN32
    Require(_putenv_s("APS5_TEXTURE_CACHE_MIB", "32") == 0, "cannot set the test cache budget");
    Require(_putenv_s("APS5_STORAGE_RELEASE_STALLED", enabled ? "16,8" : "") == 0, "cannot set the stalled release rule");
#else
    Require(setenv("APS5_TEXTURE_CACHE_MIB", "32", 1) == 0, "cannot set the test cache budget");
    Require((enabled ? setenv("APS5_STORAGE_RELEASE_STALLED", "16,8", 1) : unsetenv("APS5_STORAGE_RELEASE_STALLED")) == 0, "cannot set the stalled release rule");
#endif
    const auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    std::vector<std::uint32_t> storage((SurfaceBytes + MaxSurfaces * Stride + Stride) / 4u, 0u);
    auto* texels = reinterpret_cast<std::uint32_t*>((reinterpret_cast<std::uintptr_t>(storage.data()) + Stride - 1u) & ~std::uintptr_t{Stride - 1u});
    const auto base = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    const auto blockBytes = static_cast<std::size_t>(SurfaceBytes + (MaxSurfaces - 1u) * Stride);
    {
        GuestAllocations::Mutation mutation;
        mutation.Add(texels, blockBytes, true, true, true);
    }
    const auto release = [&] {
        device->WaitIdle();
        AgcDriver::Graphics::ClearCachedTextures(device->Device());
        GuestAllocations::Mutation mutation;
        mutation.Remove(texels);
    };
    const auto cached = [&](std::uint32_t surface) { return StorageTexture::FindLive(base + surface * Stride, SurfaceBytes) != nullptr; };
    try {
        Recorder::CountPresent();
        Recorder::CountPresent();
        const auto before = Recorder::SubmittedBatches();
        std::uint64_t allocated = 0;
        for (const std::uint32_t surface : {0u, 1u, 2u, 5u, 6u}) {
            const auto image = Store(*device, base, surface);
            Require(image != nullptr, "surface " + std::to_string(surface) + " has no cached storage image");
            allocated = image->AllocationBytes();
        }
        if (enabled) {
            const auto scansBefore = AgcDriver::Graphics::StorageReclaimScans();
            Require(AgcDriver::Graphics::ReleaseTextureCaches(~std::uint64_t{0}) == 0, "a release with every image used since the last present freed one");
            Require(AgcDriver::Graphics::ReleaseTextureCaches(~std::uint64_t{0}) == 0, "a repeated release with every image used since the last present freed one");
            Require(AgcDriver::Graphics::StorageReclaimScans() == scansBefore + 2u, "a repeated release in the same present did not scan the storage cache while the stalled rule is set");
        }
        {
            const auto dirty = Store(*device, base, 40, false);
            Require(dirty != nullptr && dirty->Dirty(), "a store without a flush left no pending results on surface 40");
        }
        Require(Recorder::BatchesSincePresent() < Submissions, "the first stores already submitted " + std::to_string(Recorder::BatchesSincePresent()) + " batches");
        Require(AgcDriver::Graphics::ReleaseTextureCaches(~std::uint64_t{0}) == 0, "a release before the stretch counts as stalled freed an image used since the last present");
        for (std::uint32_t round = 0; round < 64u && Recorder::BatchesSincePresent() < Submissions + Keep; ++round) Require(Store(*device, base, 2) != nullptr, "surface 2 is not cached");
        Require(Recorder::BatchesSincePresent() >= Submissions + Keep, "the stores submitted too few batches for the stalled rule");
        Require(Store(*device, base, 2) != nullptr, "surface 2 is not cached");
        const auto within = Recorder::SubmittedBatches();
        Require(Store(*device, base, 5) != nullptr, "surface 5 is not cached");
        Require(Recorder::SubmittedBatches() <= within + Keep / 2u, "one store submitted more batches than half the keep window of " + std::to_string(Keep));
        {
            const auto noted = StorageTexture::FindLive(base + 6u * Stride, SurfaceBytes);
            Require(noted != nullptr, "surface 6 left the cache before the stalled release");
            noted->NoteUsed(Recorder::SubmittedBatches());
        }
        const auto freed = AgcDriver::Graphics::ReleaseTextureCaches(~std::uint64_t{0});
        device->WaitIdle();
        if (enabled) {
            Require(freed == 2u * allocated, "a release in a stalled stretch counted " + std::to_string(freed) + " bytes, not the " + std::to_string(2u * allocated) + " bytes of the two images last used " + std::to_string(Submissions) + " batches ago");
            Require(!cached(0) && !cached(1), "a release in a stalled stretch kept an image last used " + std::to_string(Submissions) + " batches ago");
        } else {
            Require(freed == 0, "a release without the stalled rule freed " + std::to_string(freed) + " bytes in a stretch without a present");
            Require(cached(0) && cached(1), "a release without the stalled rule took an image used since the last present");
        }
        Require(cached(5), "a release in a stalled stretch took an image used within the last " + std::to_string(Keep) + " batches");
        Require(cached(6), "a release in a stalled stretch took an image a draw noted as used in the last batch");
        for (std::uint32_t round = 0; round < 64u && Recorder::SubmittedBatches() <= within + Keep; ++round) Require(Store(*device, base, 2) != nullptr, "surface 2 is not cached");
        Require(Recorder::SubmittedBatches() > within + Keep, "the stores submitted too few batches to age surface 5");
        {
            const auto noted = StorageTexture::FindLive(base + 6u * Stride, SurfaceBytes);
            Require(noted != nullptr, "surface 6 left the cache in the first stalled release");
            noted->NoteUsed(Recorder::SubmittedBatches());
        }
        const auto past = AgcDriver::Graphics::ReleaseTextureCaches(~std::uint64_t{0});
        device->WaitIdle();
        if (enabled) {
            Require(past == allocated && !cached(5), "a release in a stalled stretch counted " + std::to_string(past) + " bytes for the one image last used more than " + std::to_string(Keep) + " batches ago");
        } else {
            Require(past == 0 && cached(5), "a release without the stalled rule took an image used since the last present");
        }
        Require(cached(6), "a release in a stalled stretch took an image a draw noted as used within the keep window");
        Require(cached(2), "a release in a stalled stretch took the image used in the last batch");
        {
            const auto kept = StorageTexture::FindLive(base + 40u * Stride, SurfaceBytes);
            Require(kept != nullptr && kept->Dirty(), "a release in a stalled stretch took the image with pending results");
        }
        const auto stale = Recorder::SubmittedBatches() + 2u * Keep;
        for (std::uint32_t round = 0; round < 64u && Recorder::SubmittedBatches() < stale; ++round) Require(Store(*device, base, 60) != nullptr, "surface 60 is not cached");
        Require(Recorder::SubmittedBatches() >= stale, "the stores submitted too few batches to age surface 2");
        Recorder::CountPresent();
        Require(AgcDriver::Graphics::ReleaseTextureCaches(~std::uint64_t{0}) == 0, "a release right after a present did not go by the present rule again");
        Require(cached(2) && cached(60), "a release right after a present took an image used in the present before it");
        StorageTexture::FlushPending(base + 40u * Stride, static_cast<std::size_t>(SurfaceBytes), nullptr, "test");
    } catch (...) {
        release();
        throw;
    }
    release();
    std::puts(enabled ? "storage cache stalled release tests passed" : "storage cache stalled release (unset) tests passed");
    return 0;
}

}

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--retained-batch") return RetainedBatch(RetainedBatchCase::Budget);
        if (argc == 2 && std::string(argv[1]) == "--release-open") return RetainedBatch(RetainedBatchCase::ReleaseOpen);
        if (argc == 2 && std::string(argv[1]) == "--release-submitted") return RetainedBatch(RetainedBatchCase::ReleaseSubmitted);
        if (argc == 2 && std::string(argv[1]) == "--evict-submitted") return RetainedBatch(RetainedBatchCase::EvictSubmitted);
        if (argc == 2 && std::string(argv[1]) == "--clear-submitted") return RetainedBatch(RetainedBatchCase::ClearSubmitted);
        if (argc == 2 && std::string(argv[1]) == "--wrapper-submitted") return RetainedBatch(RetainedBatchCase::WrapperSubmitted);
        if (argc == 2 && std::string(argv[1]) == "--stalled") return Stalled(true);
        if (argc == 2 && std::string(argv[1]) == "--stalled-unset") return Stalled(false);
        const bool budgetOnly = argc == 2 && std::string(argv[1]) == "--budget-only";
        const bool retainedImageBudget = argc == 2 && std::string(argv[1]) == "--retained-image-budget";
        const bool evictedTargetDraw = argc == 2 && std::string(argv[1]) == "--evicted-target-store-draw";
        const bool evictedTargetSyncDraw = argc == 2 && std::string(argv[1]) == "--evicted-target-store-sync-draw";
        const bool evictedStoreDraw = evictedTargetDraw || (argc == 2 && std::string(argv[1]) == "--evicted-image-store-draw");
        const bool evictedStoreSyncDraw = evictedTargetSyncDraw || (argc == 2 && std::string(argv[1]) == "--evicted-image-store-sync-draw");
        const bool evictedStore = evictedStoreDraw || evictedStoreSyncDraw || (argc == 2 && std::string(argv[1]) == "--evicted-image-store");
        const bool cachedCompletedDirtyImage = argc == 2 && std::string(argv[1]) == "--completed-dirty-image-cached";
        const bool completedDirtyImage = argc == 2 && std::string(argv[1]) == "--completed-dirty-image";
        const bool sharedImageReclaim = argc == 2 && std::string(argv[1]) == "--shared-image-reclaim";
        const bool releaseWhileStoring = argc == 2 && std::string(argv[1]) == "--release-while-storing";
        Require(argc == 1 || budgetOnly || retainedImageBudget || evictedStore || completedDirtyImage || cachedCompletedDirtyImage || sharedImageReclaim || releaseWhileStoring, "storage cache budget: unknown arguments");
#ifdef _WIN32
        Require(_putenv_s("APS5_TEXTURE_CACHE_MIB", "32") == 0, "cannot set the test cache budget");
#else
        Require(setenv("APS5_TEXTURE_CACHE_MIB", "32", 1) == 0, "cannot set the test cache budget");
#endif
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto budget = TestBudget;
        std::vector<std::uint32_t> storage((SurfaceBytes + MaxSurfaces * Stride + Stride) / 4u, 0u);
        auto* texels = reinterpret_cast<std::uint32_t*>((reinterpret_cast<std::uintptr_t>(storage.data()) + Stride - 1u) & ~std::uintptr_t{Stride - 1u});
        for (std::uint32_t surface = 0; surface < MaxSurfaces; ++surface) texels[surface * Stride / 4u] = Marker(surface);
        const auto base = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
        const auto blockBytes = static_cast<std::size_t>(SurfaceBytes + (MaxSurfaces - 1u) * Stride);
        {
            GuestAllocations::Mutation mutation;
            mutation.Add(texels, blockBytes, true, true, true);
        }
        const auto release = [&] {
            AgcDriver::Graphics::ClearCachedTextures(device->Device());
            GuestAllocations::Mutation mutation;
            mutation.Remove(texels);
        };
        try {
            if (completedDirtyImage || cachedCompletedDirtyImage) {
                CompletedDirtyImage(*device, base, cachedCompletedDirtyImage);
                release();
                return 0;
            }
            if (sharedImageReclaim) {
                SharedImageReclaim(*device, base);
                release();
                return 0;
            }
            if (releaseWhileStoring) {
                ReleaseWhileStoringLayer(*device, base);
                release();
                return 0;
            }
            if (evictedStore) {
                const auto result = EvictedImageStore(*device, base, evictedStoreDraw ? EvictedStoreCase::RecordedDraw : evictedStoreSyncDraw ? EvictedStoreCase::SynchronousDraw : EvictedStoreCase::Dispatch, evictedTargetDraw || evictedTargetSyncDraw);
                release();
                return result;
            }
            if (retainedImageBudget) {
                RetainedImageBudget(*device, base);
                release();
                return 0;
            }
            auto first = Store(*device, base, 0);
            Require(first != nullptr, "surface 0 has no cached storage image");
            Require(AgcDriver::Graphics::SharedResourceCache().Size() != 0, "the storage cache workload did not populate the resource cache");
            const auto held = std::max<std::uint64_t>(first->AllocationBytes(), first->GuestBytes());
            const auto allocated = first->AllocationBytes();
            const auto reused = static_cast<std::uint32_t>(FixedBudget / held) + 1u;
            std::printf("texture cache budget %llu MiB; each 512x512 32_UINT surface holds %llu MiB; cyclic set of %u surfaces (%llu MiB)\n", static_cast<unsigned long long>(budget >> 20u), static_cast<unsigned long long>(held >> 20u), reused, static_cast<unsigned long long>((reused * held) >> 20u));
            Require(budget >= reused * held, "the cyclic set exceeds the test cache budget");
            std::vector<std::weak_ptr<StorageTexture>> images(MaxSurfaces);
            images[0] = first;
            first.reset();
            for (std::uint32_t surface = 1; surface < reused; ++surface) images[surface] = Store(*device, base, surface);
            std::uint32_t remade = 0;
            for (std::uint32_t surface = 0; surface < reused; ++surface) {
                const auto again = Store(*device, base, surface);
                if (again == nullptr || again != images[surface].lock()) ++remade;
            }
            Require(remade == 0, std::to_string(remade) + " of " + std::to_string(reused) + " storage images were made again on the second pass over a " + std::to_string((reused * held) >> 20u) + " MiB cyclic set under a " + std::to_string(budget >> 20u) + " MiB budget");
            const auto capacity = static_cast<std::uint32_t>(budget / held);
            Require(capacity + 2u <= MaxSurfaces, "the eviction set exceeds the test storage");
            for (std::uint32_t surface = reused; surface < capacity + 2u; ++surface) images[surface] = Store(*device, base, surface);
            for (std::uint32_t surface = 0; surface < capacity + 2u; ++surface) {
                const bool cached = StorageTexture::FindLive(base + surface * Stride, SurfaceBytes) != nullptr;
                Require(cached == (surface >= 2u), "surface " + std::to_string(surface) + (cached ? " is still cached" : " was evicted") + " after " + std::to_string(capacity + 2u) + " surfaces under a budget of " + std::to_string(capacity) + " of them");
                Require(cached == !images[surface].expired(), "surface " + std::to_string(surface) + (cached ? " is cached but its weak image expired" : " was evicted but its resource cache image is still alive"));
            }
            if (!budgetOnly) {
                const auto released = AgcDriver::Graphics::ReleaseTextureCaches(allocated);
                Require(released == allocated, "a release of one image's bytes counted " + std::to_string(released) + " bytes, not its " + std::to_string(allocated) + "-byte allocation");
                Require(StorageTexture::FindLive(base + 2u * Stride, SurfaceBytes) == nullptr && images[2].expired(), "the oldest cached storage image survived a release of its bytes");
                Require(StorageTexture::FindLive(base + 3u * Stride, SurfaceBytes) != nullptr && !images[3].expired(), "a release of one image's bytes evicted more than the oldest image");
                Require(StorageTexture::FindLive(base + (capacity + 1u) * Stride, SurfaceBytes) != nullptr, "a release of one image's bytes evicted the newest image");
                {
                    const auto dirty = Store(*device, base, 3, false);
                    Require(dirty != nullptr && dirty->Dirty(), "a store without a flush left no pending results on surface 3");
                    Require(Store(*device, base, 4) != nullptr, "surface 4 is not cached");
                    for (std::uint32_t surface = 5; surface < capacity + 2u; ++surface) Require(Store(*device, base, surface) != nullptr, "surface " + std::to_string(surface) + " is not cached");
                }
                Require(AgcDriver::Graphics::ReleaseTextureCaches(allocated) == allocated, "a release with a dirty oldest image did not free one clean allocation");
                Require(StorageTexture::FindLive(base + 3u * Stride, SurfaceBytes) != nullptr, "a release took the dirty oldest image before a clean one");
                Require(StorageTexture::FindLive(base + 4u * Stride, SurfaceBytes) == nullptr && images[4].expired(), "a release did not take the oldest clean image");
                images[5].lock()->NoteUsed(AgcDriver::Graphics::Recorder::SubmittedBatches());
                Require(AgcDriver::Graphics::ReleaseTextureCaches(allocated) == allocated, "a release past a repeated image did not free one clean allocation");
                Require(StorageTexture::FindLive(base + 5u * Stride, SurfaceBytes) != nullptr, "a release took an image used since eviction last reached it");
                Require(StorageTexture::FindLive(base + 6u * Stride, SurfaceBytes) == nullptr && images[6].expired(), "a release spared an unused image ahead of a repeated one");
                AgcDriver::Graphics::Recorder::CountPresent();
                AgcDriver::Graphics::Recorder::CountPresent();
                Require(Store(*device, base, 7) != nullptr, "surface 7 is not cached");
                const auto rest = AgcDriver::Graphics::ReleaseTextureCaches(~std::uint64_t{0});
                Require(rest == allocated * (capacity - 5u), "a release of everything counted " + std::to_string(rest) + " bytes, not the " + std::to_string(allocated * (capacity - 5u)) + " bytes of the images not used since the last present");
                device->WaitIdle();
                Require(StorageTexture::FindLive(base + 7u * Stride, SurfaceBytes) != nullptr, "a release of everything took an image used since the last present");
                for (std::uint32_t surface = 0; surface < capacity + 2u; ++surface) {
                    if (surface == 3u || surface == 7u) continue;
                    Require(StorageTexture::FindLive(base + surface * Stride, SurfaceBytes) == nullptr && images[surface].expired(), "surface " + std::to_string(surface) + " survived a release of everything");
                }
                AgcDriver::Graphics::Recorder::CountPresent();
                AgcDriver::Graphics::Recorder::CountPresent();
                Require(AgcDriver::Graphics::ReleaseTextureCaches(~std::uint64_t{0}) == allocated, "a release two presents later did not take the image last used before them");
                device->WaitIdle();
                Require(StorageTexture::FindLive(base + 7u * Stride, SurfaceBytes) == nullptr, "surface 7 survived a release two presents after its last use");
                {
                    const auto kept = StorageTexture::FindLive(base + 3u * Stride, SurfaceBytes);
                    Require(kept != nullptr && kept->Dirty(), "a release of everything took the image with pending results");
                }
                StorageTexture::FlushPending(base + 3u * Stride, static_cast<std::size_t>(SurfaceBytes), nullptr, "test");
                device->WaitIdle();
                Require(AgcDriver::Graphics::ReleaseTextureCaches(~std::uint64_t{0}) == allocated, "a release did not take the image once its results were stored");
                Require(StorageTexture::FindLive(base + 3u * Stride, SurfaceBytes) == nullptr, "surface 3 survived a release after its results were stored");
                Require(AgcDriver::Graphics::ReleaseTextureCaches(held) == 0, "a release from empty caches reported freed bytes");
                Require(Store(*device, base, 8) != nullptr, "surface 8 is not cached");
                const auto scansBefore = AgcDriver::Graphics::StorageReclaimScans();
                Require(AgcDriver::Graphics::ReleaseTextureCaches(~std::uint64_t{0}) == 0, "a release of a clean image used in the current present freed bytes");
                Require(AgcDriver::Graphics::StorageReclaimScans() == scansBefore + 1u, "the first release in the present did not scan the storage cache");
                Require(AgcDriver::Graphics::ReleaseTextureCaches(~std::uint64_t{0}) == 0, "a repeated release in the same present freed bytes");
                Require(AgcDriver::Graphics::StorageReclaimScans() == scansBefore + 1u, "a repeated release in the same present rescanned the all-recent storage cache");
                AgcDriver::Graphics::Recorder::CountPresent();
                AgcDriver::Graphics::Recorder::CountPresent();
                Require(AgcDriver::Graphics::ReleaseTextureCaches(~std::uint64_t{0}) == allocated, "a release two presents later did not evict surface 8");
                Require(AgcDriver::Graphics::StorageReclaimScans() == scansBefore + 2u, "advancing presents did not rescan the storage cache");
            }
        } catch (...) {
            release();
            throw;
        }
        release();
        std::puts("storage cache budget tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
