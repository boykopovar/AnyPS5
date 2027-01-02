#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <mutex>
#include <string>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using namespace AgcDriver::Graphics;

constexpr std::uint32_t Side = 64;
constexpr std::uint32_t Format16x4Float = 71;
constexpr std::size_t Block = 65536;
constexpr std::size_t Bytes = std::size_t{Side} * Side * Side * 8u;
constexpr std::size_t SharedOffset = Bytes - Block;

class VolumeMemory {
public:
    VolumeMemory() {
        memory = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(Bytes + Block, Block));
        Require(memory != nullptr, "cannot reserve the volume's memory");
        section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, Bytes, nullptr);
        if (section == nullptr) {
            GuestArena::GuestArenaRelease_nid_postfix(memory, Bytes + Block);
            Require(false, "cannot create the volume's section");
        }
        GuestArena::GuestArenaForgetSection_nid_postfix(section);
        GuestArena::GuestArenaMapDirect_nid_postfix(memory, Bytes, section, 0, PAGE_READWRITE);
        GuestAllocations::Mutation mutation;
        mutation.Add(memory, Bytes, true, true, true);
        mutation.NoteGpuMapping(memory, Bytes);
    }

    ~VolumeMemory() {
        {
            GuestAllocations::Mutation mutation;
            if (shared) mutation.Remove(memory + Bytes);
            mutation.Remove(memory);
        }
        GuestArena::GuestArenaReset_nid_postfix(memory, Bytes + Block);
        GuestArena::GuestArenaRelease_nid_postfix(memory, Bytes + Block);
        GuestArena::GuestArenaForgetSection_nid_postfix(section);
        CloseHandle(section);
    }

    VolumeMemory(const VolumeMemory&) = delete;
    VolumeMemory& operator=(const VolumeMemory&) = delete;

    std::uint64_t Address() const { return reinterpret_cast<std::uint64_t>(memory); }

    void ShareLastBlock() {
        GuestAllocations::Mutation mutation;
        std::uintptr_t start = 0;
        std::uintptr_t end = 0;
        if (GuestArena::GuestArenaResidentSpan_nid_postfix(Address(), Bytes, &start, &end)) mutation.RequireUnpinned(reinterpret_cast<const void*>(start), end - start);
        GuestArena::GuestArenaMapDirect_nid_postfix(memory + Bytes, Block, section, SharedOffset, PAGE_READWRITE);
        mutation.Add(memory + Bytes, Block, true, true, true);
        mutation.NoteGpuMapping(memory + Bytes, Block);
        GuestArena::GuestArenaCompareWhenShared_nid_no_patch(static_cast<std::uintptr_t>(Address() + SharedOffset), Block);
        shared = true;
    }

    void Write(std::size_t offset, std::uint32_t value) {
        std::memcpy(memory + offset, &value, sizeof(value));
        AgcDriver::GuestMemory::BumpCollectEpoch();
    }

private:
    std::byte* memory = nullptr;
    HANDLE section = nullptr;
    bool shared = false;
};

GuestTextureResource Volume(std::uint64_t address) {
    GuestTextureResource resource{};
    resource.baseAddress = address;
    resource.width = Side;
    resource.height = Side;
    resource.depthOrLastArray = Side - 1u;
    resource.mipCount = 1;
    resource.tileMode = TextureTileMode::kLinear;
    resource.dimension = TextureDimension::k3D;
    resource.format = Format16x4Float;
    resource.dstSelX = 4;
    resource.dstSelY = 5;
    resource.dstSelZ = 6;
    resource.dstSelW = 7;
    return resource;
}

void Run(const Context& base, VolumeMemory& memory, bool shared) {
    const std::string name = shared ? "a volume with a compared shared block" : "a volume in resident memory";
    for (std::size_t offset = 0; offset < Bytes; offset += 4096) memory.Write(offset, static_cast<std::uint32_t>(offset / 4096 + 1));
    const auto resource = Volume(memory.Address());
    Require(DescribeSurface(resource).guestBytes == Bytes, "the volume has an unexpected size");
    const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Require(HostImportFor(base, memory.Address(), Bytes) != nullptr, name + ": the host import was refused");
    Require(AgcDriver::GuestMemory::Watched(memory.Address(), Bytes), name + ": not write-watched");
    Require(AgcDriver::GuestMemory::CollectWritesUncached(memory.Address(), Bytes) != 0, name + ": the write walk is refused before the second mapping");
    TextureDetiler detiler(base);
    auto context = base;
    context.detiler = &detiler;
    const auto image = StorageTexture::Create(context, detiler, resource, 0);
    const auto settled = [&](const std::string& when) {
        for (int use = 0; use < 3; ++use) {
            AgcDriver::GuestMemory::BumpCollectEpoch();
            Require(image->Refresh(), name + ": uploaded again without a write, " + when);
        }
    };
    const auto written = [&](std::size_t offset, std::uint32_t value, const std::string& where) {
        memory.Write(offset, value);
        Require(!image->Refresh(), name + ": a CPU store was missed, " + where);
        settled("after a store " + where);
    };
    settled("after its creation");
    if (shared) {
        memory.ShareLastBlock();
        Require(AgcDriver::GuestMemory::Watched(memory.Address(), Bytes), name + ": not write-watched after the second mapping");
        Require(AgcDriver::GuestMemory::CollectWritesUncached(memory.Address(), Bytes) == 0, name + ": the write walk is not refused");
        for (int use = 0; use < 2; ++use) {
            AgcDriver::GuestMemory::BumpCollectEpoch();
            image->Refresh();
        }
        settled("after the second mapping");
    }
    written(4, 0x1234u, "in its first block");
    written(SharedOffset + 4, 0x2345u, "in its last block");
    if (shared) written(Bytes + 8, 0x3456u, "through the second mapping");
}

}

int main() {
    try {
        if (!AgcDriver::GuestMemory::WriteWatched()) {
            std::puts("skipped, guest memory has no write watch");
            return VulkanTestSkipped;
        }
        VolumeMemory resident;
        VolumeMemory compared;
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        PrepareImportWatch(context);
        SetImportWatch(context, ImportWatch::Watch);
        Run(context, resident, false);
        Run(context, compared, true);
        std::puts("storage images over compared shared memory tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
