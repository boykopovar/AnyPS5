#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::StorageTexture;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Side = 512;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t TileR64KBX = 0x1b;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint64_t SurfaceBytes = std::uint64_t{Side} * Side * 4u;
constexpr std::uint64_t Stride = 0x10000;
constexpr std::uint32_t Entries = 4;
constexpr std::uint32_t Surfaces = Entries + 2;

alignas(256) constexpr std::array<std::uint32_t, 8> StoreCode{
    0x7e020280, 0x7e0402f2, 0x7e0602f2, 0x7e0802f2, 0x7e0a02f2, 0xf0201f08, 0x00010200, 0xbf810000,
};

std::array<std::uint32_t, 8> TextureDescriptor(std::uint64_t address, std::uint32_t side = Side) {
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32UInt << 20u) | (((side - 1u) & 3u) << 30u),
        ((side - 1u) >> 2u) | ((side - 1u) << 14u),
        0xfacu | (TileR64KBX << 20u) | (Type2D << 28u),
        0u,
        0u,
        0u,
        0u,
    };
}

std::shared_ptr<StorageTexture> Store(AgcDriver::VulkanDevice& device, std::uint64_t base, std::uint32_t surface, std::uint64_t stride, bool flush) {
    const auto address = base + surface * stride;
    std::vector<std::uint32_t> userData(16, 0u);
    const auto texture = TextureDescriptor(address);
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    const std::span<const std::uint32_t> code(StoreCode);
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
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    if (flush) {
        StorageTexture::FlushPending(address, static_cast<std::size_t>(SurfaceBytes), nullptr, "test");
        device.WaitIdle();
    }
    return StorageTexture::FindLive(address, SurfaceBytes);
}

void SetVariable(const char* name, const char* value) {
#ifdef _WIN32
    Require(_putenv_s(name, value) == 0, std::string("cannot set ") + name);
#else
    Require(setenv(name, value, 1) == 0, std::string("cannot set ") + name);
#endif
}

int WorkingSet(bool shared, bool limited) {
    SetVariable("APS5_STORAGE_CACHE_ENTRIES", "");
    SetVariable("APS5_TEXTURE_CACHE_MIB", "1024");
    const auto device = OpenVulkanTestDevice();
    if (!device) return VulkanTestSkipped;
    auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
    context.limits.maxMemoryAllocationCount = limited ? 256u : 1u << 20u;
    const std::uint32_t count = limited ? 200u : 2600u;
    const auto bytes = static_cast<std::size_t>(count * Stride);
    std::vector<std::uint32_t> storage((bytes + Stride) / 4u, 0u);
    const auto base = (reinterpret_cast<std::uintptr_t>(storage.data()) + Stride - 1u) & ~std::uintptr_t{Stride - 1u};
    auto* texels = reinterpret_cast<void*>(base);
    { GuestAllocations::Mutation mutation; mutation.Add(texels, bytes, true, true, true); }
    const auto clear = [&] {
        AgcDriver::Graphics::ClearCachedTextures(device->Device());
        GuestAllocations::Mutation mutation;
        mutation.Remove(texels);
    };
    try {
        const auto store = [&](std::uint32_t index) {
            const auto resource = AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(base + index * Stride, 64));
            Require(AgcDriver::Graphics::SurfaceGuestBytes(resource) <= Stride, "the fixture surface is larger than its stride");
            return AgcDriver::Graphics::CachedStorageSurface(context, resource);
        };
        std::vector<std::weak_ptr<StorageTexture>> images(count);
        auto& gpu = AgcDriver::GuestMemory::GpuMutex();
        if (shared || limited) {
            std::lock_guard lock(gpu);
            for (std::uint32_t i = 0; i < count; ++i) images[i] = store(i);
        } else {
            for (std::uint32_t i = 0; i < count; ++i) {
                std::lock_guard lock(gpu);
                images[i] = store(i);
            }
        }
        const auto kept = limited ? 128u : shared ? count : 2048u;
        for (std::uint32_t i = 0; i < count; ++i) {
            const auto image = images[i].lock();
            const bool cached = image != nullptr && image->Cached();
            Require(cached == (i >= count - kept), "unexpected storage cache membership at surface " + std::to_string(i));
        }
        if (shared) {
            std::lock_guard lock(gpu);
            for (std::uint32_t i = 0; i < count; ++i) Require(store(i) == images[i].lock(), "the next GPU hold recreated an active storage surface");
        }
    } catch (...) {
        clear();
        throw;
    }
    clear();
    return 0;
}

void InUse(AgcDriver::VulkanDevice& device, std::uint64_t base, bool budget) {
    using AgcDriver::Graphics::Recorder;
    const auto cached = [&](std::uint32_t surface) { return StorageTexture::FindLive(base + surface * Stride, SurfaceBytes) != nullptr; };
    Recorder::CountPresent();
    std::vector<std::weak_ptr<StorageTexture>> images(Surfaces + 1u);
    for (std::uint32_t surface = 0; surface < Surfaces; ++surface) images[surface] = Store(device, base, surface, Stride, true);
    if (budget) {
        Require(!cached(0) && images[0].expired(), "the least recently used of " + std::to_string(Surfaces) + " surfaces of 1 MiB stayed cached under a 4 MiB budget because it was used in the current present");
        Require(cached(Surfaces - 1u), "the newest surface is not cached under a 4 MiB budget");
        return;
    }
    for (std::uint32_t surface = 0; surface < Surfaces; ++surface) {
        Require(cached(surface) && !images[surface].expired(), "surface " + std::to_string(surface) + " was evicted by a limit of " + std::to_string(Entries) + " entries in the present that used it");
    }
    Recorder::CountPresent();
    for (std::uint32_t surface = 0; surface < Surfaces; ++surface) {
        const auto again = Store(device, base, surface, Stride, true);
        Require(again != nullptr && again == images[surface].lock(), "surface " + std::to_string(surface) + " was made again one present after its last use, with " + std::to_string(Surfaces) + " surfaces in use under a limit of " + std::to_string(Entries));
    }
    for (std::uint64_t present = 0; present <= StorageTexture::CapIdlePresents; ++present) Recorder::CountPresent();
    for (std::uint32_t surface = 2; surface < Surfaces; ++surface) {
        const auto again = Store(device, base, surface, Stride, true);
        Require(again != nullptr && again == images[surface].lock(), "surface " + std::to_string(surface) + " was made again after idle presents although no new surface arrived");
    }
    images[Surfaces] = Store(device, base, Surfaces, Stride, true);
    for (std::uint32_t surface = 0; surface <= Surfaces; ++surface) {
        const bool idle = surface < 2u;
        Require(cached(surface) != idle, "surface " + std::to_string(surface) + (idle ? " stayed cached over the limit although it was not used for more than the idle presents" : " was evicted by the entry limit although it was used in the current present"));
        Require(images[surface].expired() == idle, "surface " + std::to_string(surface) + (idle ? " was evicted but its image is still alive" : " is cached but its weak image expired"));
    }
}

void ViewWindow(AgcDriver::VulkanDevice& device, std::uint64_t base, std::size_t blockBytes) {
    using AgcDriver::Graphics::CachedStorageSurface;
    constexpr std::uint32_t Slices = 6;
    constexpr std::uint32_t First = 4;
    const bool whole = std::getenv("APS5_NO_STORAGE_VIEW_WINDOW") != nullptr;
    std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    AgcDriver::Graphics::GuestTextureResource array{};
    array.baseAddress = base;
    array.width = 128;
    array.height = 128;
    array.mipCount = 1;
    array.depthOrLastArray = Slices - 1u;
    array.tileMode = AgcDriver::Graphics::TextureTileMode::kStandard64KB;
    array.dimension = AgcDriver::Graphics::TextureDimension::k2DArray;
    array.format = 71;
    array.dstSelX = 4;
    array.dstSelY = 5;
    array.dstSelZ = 6;
    array.dstSelW = 7;
    const auto geometry = AgcDriver::Graphics::DescribeSurface(array);
    Require(!geometry.thick && geometry.layers == Slices && geometry.guestBytes <= blockBytes && geometry.GuestLayerOffset(First) == First * geometry.layerBytes, "the test array is not a thin array of six slices inside the block");
    AgcDriver::Graphics::GuestTextureResource levels{};
    levels.baseAddress = base;
    levels.width = 16;
    levels.height = 16;
    levels.mipCount = 3;
    levels.lastLevel = 2;
    levels.depthOrLastArray = 2;
    levels.baseArray = 1;
    levels.tileMode = AgcDriver::Graphics::TextureTileMode::kGcnThin1D;
    levels.dimension = AgcDriver::Graphics::TextureDimension::k2DArray;
    levels.format = 20;
    levels.gcnPitch = 16;
    levels.dstSelX = 4;
    levels.dstSelY = 5;
    levels.dstSelZ = 6;
    levels.dstSelW = 7;
    const auto levelMajor = CachedStorageSurface(context, levels);
    Require(AgcDriver::Graphics::DescribeSurface(levels).levelMajor && levelMajor->Descriptor().baseAddress == base && levelMajor->Descriptor().baseArray == 1u && levelMajor->Descriptor().depthOrLastArray == 2u, "a storage view past slice 0 of a PS4 array stored level by level did not keep the whole array");
    auto tail = array;
    tail.baseArray = First;
    auto moved = array;
    moved.baseAddress = base + First * geometry.layerBytes;
    moved.depthOrLastArray = Slices - 1u - First;
    const auto viewed = CachedStorageSurface(context, tail);
    const auto described = "a storage view of slices 4..5 of six got an image at +" + std::to_string(viewed->Descriptor().baseAddress - base) + " of " + std::to_string(viewed->GuestBytes()) + " bytes, slices " + std::to_string(viewed->Descriptor().baseArray) + ".." + std::to_string(viewed->Descriptor().depthOrLastArray);
    if (whole) {
        Require(viewed->Descriptor().baseAddress == base && viewed->Descriptor().baseArray == First && viewed->GuestBytes() == Slices * geometry.layerBytes, described + " with APS5_NO_STORAGE_VIEW_WINDOW set, not the whole array");
        Require(CachedStorageSurface(context, moved) != viewed, "with APS5_NO_STORAGE_VIEW_WINDOW set the same slices described from their own address shared the whole array's image");
        return;
    }
    Require(viewed->Descriptor().baseAddress == moved.baseAddress && viewed->Descriptor().baseArray == 0 && viewed->Descriptor().depthOrLastArray == moved.depthOrLastArray && viewed->GuestBytes() == (Slices - First) * geometry.layerBytes, described + ", not one of its two slices");
    Require(CachedStorageSurface(context, moved) == viewed, "the same two slices described from their own address took another image");
    const auto all = CachedStorageSurface(context, array);
    Require(all != viewed && all->Descriptor().baseAddress == base && all->GuestBytes() == Slices * geometry.layerBytes, "a view from slice 0 did not keep the whole array's image");
    Require(CachedStorageSurface(context, tail) == viewed, "the view of slices 4..5 took another image after the whole array was looked up");
}

void ViewWindowWriteBack(AgcDriver::VulkanDevice& device, std::uint32_t* texels, std::size_t blockBytes) {
    constexpr std::uint32_t Size = 128;
    constexpr std::uint32_t Slices = 6;
    constexpr std::uint32_t First = 4;
    constexpr std::uint32_t Threads = 32;
    constexpr std::uint32_t Format32Float = 22;
    constexpr auto Tile = AgcDriver::Graphics::TextureTileMode::kStandard64KB;
    alignas(256) constexpr std::array<std::uint32_t, 10> StoreLayerCode{
        0x7e280d00u, 0x1028280eu, 0x7e3c0300u, 0x7e3e0280u, 0x7e40020cu,
        0x7e42020du, 0xf0241128u, 0x0001141eu, 0xbf810000u, 0xbf810000u,
    };
    const auto base = reinterpret_cast<std::uintptr_t>(texels);
    const auto descriptor = [](std::uint64_t address, std::uint32_t first, std::uint32_t layers) {
        AgcDriver::Graphics::GuestTextureResource resource{};
        resource.baseAddress = address;
        resource.width = Size;
        resource.height = Size;
        resource.mipCount = 1;
        resource.depthOrLastArray = layers - 1u;
        resource.baseArray = first;
        resource.tileMode = Tile;
        resource.dimension = AgcDriver::Graphics::TextureDimension::k2DArray;
        resource.format = Format32Float;
        resource.dstSelX = 4;
        resource.dstSelY = 5;
        resource.dstSelZ = 6;
        resource.dstSelW = 7;
        return AgcDriver::Graphics::EncodeTextureResource(resource);
    };
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(descriptor(base, 0, Slices)));
    Require(geometry.layers == Slices && geometry.layerBytes == Stride && geometry.guestBytes < blockBytes,
            "expected six 64 KiB slices and room for a guard word");
    const auto wordsPerLayer = static_cast<std::size_t>(geometry.layerBytes / sizeof(std::uint32_t));
    const auto data = std::span(texels, blockBytes / sizeof(std::uint32_t));
    constexpr std::uint32_t Guard = 0xabcdef12;
    const auto initial = [](std::uint32_t layer) { return std::bit_cast<std::uint32_t>(1.25f + static_cast<float>(layer)); };
    std::ranges::fill(data, Guard);
    for (std::uint32_t layer = 0; layer < Slices; ++layer) {
        std::ranges::fill(data.subspan(layer * wordsPerLayer, wordsPerLayer), initial(layer));
    }
    const auto dispatch = [&](const std::array<std::uint32_t, 8>& texture, std::uint32_t layer, float factor) {
        std::array<std::uint32_t, 16> userData{};
        std::copy(texture.begin(), texture.end(), userData.begin() + 4);
        userData[12] = layer;
        userData[14] = std::bit_cast<std::uint32_t>(factor);
        const std::span<const std::uint32_t> code(StoreLayerCode);
        const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
        const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
        ShaderRecompiler::RecompileRequest request{
            {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
            {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
            device.Target(),
            {0, 0, 0, 128}
        };
        request.useCache = false;
        const auto result = ShaderRecompiler::Recompile(request);
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device.WaitIdle();
        Require(StorageTexture::FlushPending(base, static_cast<std::size_t>(geometry.guestBytes), nullptr, "test"),
                "the array store left no pending image data");
        device.WaitIdle();
    };
    const auto check = [&](std::uint32_t layersWritten) {
        for (std::uint32_t layer = 0; layer < Slices; ++layer) {
            const auto slice = data.subspan(layer * wordsPerLayer, wordsPerLayer);
            const bool written = layer >= First && layer < First + layersWritten;
            const auto initialValue = initial(layer);
            const auto stillInitial = std::ranges::count(slice, initialValue);
            Require(static_cast<std::size_t>(stillInitial) == wordsPerLayer - (written ? Threads : 0u),
                    "unexpected number of modified words in guest slice " + std::to_string(layer));
            if (written) {
                const float factor = layer == First ? 1.0f / 128.0f : 1.0f / 64.0f;
                for (std::uint32_t lane = 0; lane < Threads; ++lane) {
                    Require(std::ranges::count(slice, std::bit_cast<std::uint32_t>(static_cast<float>(lane) * factor)) == 1,
                            "guest slice " + std::to_string(layer) + " lost lane " + std::to_string(lane));
                }
            }
        }
        Require(std::ranges::all_of(data.subspan(Slices * wordsPerLayer), [](std::uint32_t word) { return word == Guard; }),
                "the write-back changed bytes beyond the guest array");
    };
    dispatch(descriptor(base, First, Slices), 0, 1.0f / 128.0f);
    check(1);
    dispatch(descriptor(base + First * geometry.layerBytes, 0, Slices - First), 1, 1.0f / 64.0f);
    check(2);
}

}

void PendingRangeLog() {
    using AgcDriver::Graphics::StorageTexture;
    constexpr std::uint64_t Base = 0x100000;
    constexpr std::uint64_t Size = 0x10000;
    const auto start = StorageTexture::PendingSerial();
    Require(StorageTexture::PendingUnchangedOver(start, Base, Size), "pending ranges: an unmoved serial did not read as unchanged");
    StorageTexture::BumpPendingSerial(Base, Size);
    Require(StorageTexture::PendingSerial() == start + 1u, "pending ranges: a ranged move did not advance the serial by one");
    Require(StorageTexture::PendingUnchangedOver(start, Base + 0x100000, 0x1000), "pending ranges: a move far from the range changed it");
    Require(StorageTexture::PendingUnchangedOver(start, Base + Size, 0x1000), "pending ranges: a move ending where the range starts changed it");
    Require(StorageTexture::PendingUnchangedOver(start, Base - 0x1000, 0x1000), "pending ranges: a move starting where the range ends changed it");
    Require(!StorageTexture::PendingUnchangedOver(start, Base + 0x8000, 0x1000), "pending ranges: a move inside the range left it unchanged");
    Require(!StorageTexture::PendingUnchangedOver(start, Base - 0x1000, 0x2000), "pending ranges: a move overlapping the range start left it unchanged");
    Require(!StorageTexture::PendingUnchangedOver(start, Base + Size - 1u, 0x4000), "pending ranges: a move overlapping the range end left it unchanged");
    Require(!StorageTexture::PendingUnchangedOver(start, Base - 0x100000, 0x400000), "pending ranges: a move inside a larger range left it unchanged");
    const auto afterRanged = StorageTexture::PendingSerial();
    StorageTexture::BumpPendingSerial();
    Require(!StorageTexture::PendingUnchangedOver(afterRanged, Base + 0x100000, 0x1000), "pending ranges: an unranged move left a range unchanged");
    Require(!StorageTexture::PendingUnchangedOver(start, Base + 0x100000, 0x1000), "pending ranges: an unranged move was forgotten by an older reader");
    const auto afterUnranged = StorageTexture::PendingSerial();
    Require(StorageTexture::PendingUnchangedOver(afterUnranged, Base, Size), "pending ranges: the serial just read did not read as unchanged");
    for (std::uint64_t move = 0; move < 5000u; ++move) StorageTexture::BumpPendingSerial(Base + 0x200000, 0x1000);
    Require(!StorageTexture::PendingUnchangedOver(afterUnranged, Base, Size), "pending ranges: a distance past the log read as unchanged");
    const auto recent = StorageTexture::PendingSerial() - 8u;
    Require(StorageTexture::PendingUnchangedOver(recent, Base, Size), "pending ranges: recent moves away from the range changed it");
    Require(!StorageTexture::PendingUnchangedOver(recent, Base + 0x200000, 0x1000), "pending ranges: recent moves inside the range left it unchanged");
}

int main(int argc, char** argv) {
    try {
        const std::string mode = argc > 1 ? argv[1] : "";
        if (mode == "--pending-ranges") {
            PendingRangeLog();
            std::puts("pending range log tests passed");
            return 0;
        }
        if (mode == "--working-set") return WorkingSet(true, false);
        if (mode == "--one-off") return WorkingSet(false, false);
        if (mode == "--allocation-budget") return WorkingSet(false, true);
        const bool unlimited = mode == "--unlimited";
        const bool profile = mode == "--profile";
        const bool inUseBudget = mode == "--in-use-budget";
        const bool inUse = inUseBudget || mode == "--in-use";
        const std::string limit = unlimited ? "no entry limit" : "a limit of " + std::to_string(Entries) + " entries";
        const auto stride = profile ? SurfaceBytes : Stride;
        SetVariable("APS5_STORAGE_CACHE_ENTRIES", unlimited ? "0" : "4");
        SetVariable("APS5_TEXTURE_CACHE_MIB", inUseBudget ? "4" : "1024");
        if (profile) SetVariable("APS5_PROFILE_DRAW", "1");
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        std::vector<std::uint32_t> storage((SurfaceBytes + (Surfaces + 1u) * stride + Stride) / 4u, 0u);
        auto* texels = reinterpret_cast<std::uint32_t*>((reinterpret_cast<std::uintptr_t>(storage.data()) + Stride - 1u) & ~std::uintptr_t{Stride - 1u});
        const auto base = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
        const auto blockBytes = static_cast<std::size_t>(SurfaceBytes + Surfaces * stride);
        {
            GuestAllocations::Mutation mutation;
            mutation.Add(texels, blockBytes, true, true, true);
        }
        const auto release = [&] {
            AgcDriver::Graphics::ClearCachedTextures(device->Device());
            GuestAllocations::Mutation mutation;
            mutation.Remove(texels);
        };
        if (mode == "--view-window" || mode == "--view-window-write-back") {
            try {
                if (mode == "--view-window") ViewWindow(*device, base, blockBytes);
                else ViewWindowWriteBack(*device, texels, blockBytes);
            } catch (...) {
                release();
                throw;
            }
            release();
            std::puts("storage view window tests passed");
            return 0;
        }
        if (inUse) {
            try {
                InUse(*device, base, inUseBudget);
            } catch (...) {
                release();
                throw;
            }
            release();
            std::puts(inUseBudget ? "storage cache entry limit in-use budget tests passed" : "storage cache entry limit in-use tests passed");
            return 0;
        }
        try {
            std::vector<std::weak_ptr<StorageTexture>> images(Surfaces);
            for (std::uint32_t surface = 0; surface < Entries; ++surface) {
                images[surface] = Store(*device, base, surface, stride, !profile);
                Require(!images[surface].expired(), "surface " + std::to_string(surface) + " has no cached storage image");
            }
            for (std::uint32_t surface = 0; surface < Entries; ++surface) {
                const auto again = Store(*device, base, surface, stride, !profile);
                Require(again != nullptr && again == images[surface].lock(), "surface " + std::to_string(surface) + " was made again while the cache held " + std::to_string(Entries) + " of its " + std::to_string(Entries) + " entries");
            }
            for (std::uint32_t surface = Entries; surface < Surfaces; ++surface) images[surface] = Store(*device, base, surface, stride, !profile);
            for (std::uint32_t surface = 0; surface < Surfaces; ++surface) {
                const bool cached = StorageTexture::FindLive(base + surface * stride, SurfaceBytes) != nullptr;
                Require(cached == (unlimited || surface >= Surfaces - Entries), "surface " + std::to_string(surface) + (cached ? " is still cached" : " was evicted") + " after " + std::to_string(Surfaces) + " small surfaces under " + limit + " and a 1024 MiB budget");
                Require(cached == !images[surface].expired(), "surface " + std::to_string(surface) + (cached ? " is cached but its weak image expired" : " was evicted but its image is still alive"));
            }
            if (profile) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10500));
                StorageTexture::FlushPending(base + (Surfaces - 1u) * stride, static_cast<std::size_t>(SurfaceBytes), nullptr, "test");
                device->WaitIdle();
            }
        } catch (...) {
            release();
            throw;
        }
        release();
        std::puts(unlimited ? "storage cache without an entry limit tests passed" : profile ? "storage cache entry limit counter tests passed" : "storage cache entry limit tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "storage cache entry limit test failed: " << error.what() << '\n';
        return 1;
    }
}
