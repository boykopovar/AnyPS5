#include "prx/libkernel/include/Api.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "VulkanTestDevice.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace AgcDriver {
struct VulkanDeviceTestAccess { static Graphics::Context ContextOf(const VulkanDevice& d) { return d.graphicsContext(); } };
}

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::StorageTexture;
constexpr std::uint32_t Side = 128;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t TileR64KBX = 0x1b;
constexpr std::uint32_t Type2D = 9;
constexpr std::size_t Block = 0x10000;
constexpr std::size_t TexelCount = Block / sizeof(std::uint32_t);
constexpr std::uint32_t Untouched = 0xdeadbeefu;
constexpr std::uint32_t Stored = 0x12345678u;
constexpr std::uint32_t Written = 0x0badf00du;
constexpr int Skipped = 77;

alignas(256) constexpr std::array<std::uint32_t, 7> StoreCode{
    0x7e040300, 0x7e060280, 0x7e0202ff, Stored, 0xf0200108, 0x00020102, 0xbf810000,
};

alignas(256) std::uint32_t Labels[64]{};

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

std::array<std::uint32_t, 8> TextureDescriptor(const std::uint32_t* texels) {
    const auto address = AddressOf(texels);
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32UInt << 20u) | (((Side - 1u) & 3u) << 30u),
        ((Side - 1u) >> 2u) | ((Side - 1u) << 14u),
        0xfacu | (TileR64KBX << 20u) | (Type2D << 28u),
        0u,
        0u,
        0u,
        0u,
    };
}

void Store(std::vector<std::uint32_t>& words, const std::uint32_t* texels) {
    const auto registers = [&](const std::uint32_t first, const std::span<const std::uint32_t> values) {
        words.push_back(0xc0007600u | (static_cast<std::uint32_t>(values.size()) << 16u));
        words.push_back(first);
        words.insert(words.end(), values.begin(), values.end());
    };
    std::array<std::uint32_t, 16> userData{};
    const auto texture = TextureDescriptor(texels);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    const std::array<std::uint32_t, 3> shape{8, 1, 1};
    registers(0x207, shape);
    const auto address = AddressOf(StoreCode.data());
    const std::array<std::uint32_t, 2> program{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u)};
    registers(0x20c, program);
    const std::array<std::uint32_t, 1> layout{static_cast<std::uint32_t>(userData.size()) << 1u};
    registers(0x213, layout);
    registers(0x240, userData);
    words.insert(words.end(), {0xc0031500u, 1u, 1u, 1u, 0x41u});
}

void SubmitWithLabel(std::vector<std::uint32_t>& words, const char* what) {
    auto* label = &Labels[0];
    std::atomic_ref<std::uint32_t>(*label).store(0);
    const auto labelAddress = AddressOf(label);
    words.insert(words.end(), {0xc0064900u, 0x514u, (1u << 29u) | (2u << 24u), static_cast<std::uint32_t>(labelAddress), static_cast<std::uint32_t>(labelAddress >> 32u), 1u, 0, 0});
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::atomic_ref<std::uint32_t>(*label).load() == 0) {
        Require(std::chrono::steady_clock::now() < deadline, std::string(what) + ": the label never landed");
        std::this_thread::yield();
    }
}

void StoreThenLabel(const std::uint32_t* texels, const char* what) {
    std::vector<std::uint32_t> words;
    Store(words, texels);
    SubmitWithLabel(words, what);
}

void LabelOnly(const char* what) {
    std::vector<std::uint32_t> words;
    SubmitWithLabel(words, what);
}

bool PageInaccessible(const void* page) {
    MEMORY_BASIC_INFORMATION memory{};
    Require(VirtualQuery(page, &memory, sizeof(memory)) == sizeof(memory), "cannot read the protection of a page");
    return memory.State == MEM_COMMIT && (memory.Protect & 0xff) == PAGE_NOACCESS;
}

bool Pending(const std::uint32_t* texels) {
    return StorageTexture::FindPending(AddressOf(texels), Block) != nullptr;
}

bool Trapped(const std::uint32_t* texels) {
    return PageInaccessible(texels) && Pending(texels);
}

bool Untrapped(const std::uint32_t* texels) {
    return !PageInaccessible(texels) && !Pending(texels);
}

std::vector<std::uint32_t> Read(const std::uint32_t* texels) {
    std::vector<std::uint32_t> copy(TexelCount);
    std::memcpy(copy.data(), texels, Block);
    return copy;
}

std::vector<std::size_t> StoredAt(const std::vector<std::uint32_t>& texels) {
    std::vector<std::size_t> indices;
    for (std::size_t index = 0; index < texels.size(); ++index) {
        if (texels[index] == Stored) indices.push_back(index);
    }
    return indices;
}

class ArenaSurface {
public:
    ArenaSurface() {
        region = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Block, Block));
        Require(region != nullptr, "cannot allocate the guest surface");
        GuestArena::GuestArenaCommit_nid_postfix(region, Block, PAGE_READWRITE, Block);
        texels = reinterpret_cast<std::uint32_t*>(region);
        std::fill(texels, texels + TexelCount, Untouched);
        GuestAllocations::Mutation().Add(region, Block, true, true, true);
    }

    ~ArenaSurface() {
        GuestAllocations::Mutation().Remove(region);
        GuestArena::GuestArenaReset_nid_postfix(region, Block);
        GuestArena::GuestArenaRelease_nid_postfix(region, Block);
    }

    ArenaSurface(const ArenaSurface&) = delete;
    ArenaSurface& operator=(const ArenaSurface&) = delete;

    std::uint32_t* Texels() const { return texels; }

private:
    std::uint8_t* region = nullptr;
    std::uint32_t* texels = nullptr;
};

class DirectSurface {
public:
    DirectSurface(bool twice, bool compared) {
        Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, Block, Block, 0, &physical) == 0, "cannot allocate direct memory");
        Require(sceKernelMapDirectMemory(&first, Block, 0x33, 0, physical, Block) == 0, "cannot map the direct memory");
        if (twice) Require(sceKernelMapDirectMemory(&second, Block, 0x33, 0, physical, Block) == 0 && second != first, "cannot map the direct memory a second time");
        if (compared) GuestArena::GuestArenaCompareWhenShared_nid_no_patch(static_cast<std::uintptr_t>(AddressOf(first)), Block);
        std::fill(Texels(), Texels() + TexelCount, Untouched);
    }

    ~DirectSurface() {
        if (second != nullptr) sceKernelMunmap(AddressOf(second), Block);
        sceKernelMunmap(AddressOf(first), Block);
        sceKernelReleaseDirectMemory(physical, Block);
    }

    DirectSurface(const DirectSurface&) = delete;
    DirectSurface& operator=(const DirectSurface&) = delete;

    std::uint32_t* Texels() const { return static_cast<std::uint32_t*>(first); }
    std::uint32_t* Alias() const { return static_cast<std::uint32_t*>(second); }

private:
    std::int64_t physical = 0;
    void* first = nullptr;
    void* second = nullptr;
};

std::vector<std::size_t> FirstReadStores() {
    ArenaSurface surface;
    StoreThenLabel(surface.Texels(), "first read");
    Require(Trapped(surface.Texels()), "a label stored a lone small storage image a dispatch wrote instead of trapping its reads");
    const auto stored = StoredAt(Read(surface.Texels()));
    Require(stored.size() >= 8, "a CPU read of a trapped image did not see the dispatch's results: " + std::to_string(stored.size()) + " texels hold them");
    Require(Untrapped(surface.Texels()), "the first CPU read of a trapped image did not store it and give back its pages");
    return stored;
}

void UnreadStaysUnstored(std::size_t expected) {
    ArenaSurface surface;
    StoreThenLabel(surface.Texels(), "unread image");
    Require(Trapped(surface.Texels()), "a label did not trap a lone small storage image");
    for (int label = 0; label < 4; ++label) {
        LabelOnly("unread image");
        Require(Trapped(surface.Texels()), "a later label stored a trapped image the CPU never read (label " + std::to_string(label + 2) + ")");
    }
    Require(StoredAt(Read(surface.Texels())).size() == expected, "a read after labels that left an image trapped did not see the dispatch's results");
}

void CpuStoreKeepsItsBytes(const std::vector<std::size_t>& stored) {
    ArenaSurface surface;
    StoreThenLabel(surface.Texels(), "CPU store");
    Require(Trapped(surface.Texels()), "a label did not trap the image before the CPU store");
    const auto written = stored.front();
    const auto untouched = TexelCount - 1;
    Require(std::find(stored.begin(), stored.end(), untouched) == stored.end(), "the dispatch writes the texel the CPU store keeps for an untouched one");
    reinterpret_cast<volatile std::uint32_t*>(surface.Texels())[written] = Written;
    reinterpret_cast<volatile std::uint32_t*>(surface.Texels())[untouched] = Written;
    Require(Untrapped(surface.Texels()), "a CPU store into a trapped image did not store it and release its trap");
    auto after = Read(surface.Texels());
    Require(after[written] == Written && after[untouched] == Written, "a CPU store into a trapped image lost the CPU's bytes to the image's store");
    Require(StoredAt(after).size() == stored.size() - 1, "a CPU store into a trapped image lost the image's other results");
    LabelOnly("CPU store");
    after = Read(surface.Texels());
    Require(after[written] == Written && after[untouched] == Written, "a label after a CPU store into a trapped image stored the image's results over the CPU's bytes");
}

void DirectMemoryStoresAtLabel(std::size_t expected) {
    {
        DirectSurface once(false, true);
        StoreThenLabel(once.Texels(), "direct memory imported in place");
        Require(Trapped(once.Texels()), "a label did not trap a lone small storage image in direct memory imported in place");
        Require(StoredAt(Read(once.Texels())).size() == expected, "a read of a trapped image in direct memory did not see the dispatch's results");
    }
    {
        DirectSurface fenced(false, false);
        StoreThenLabel(fenced.Texels(), "direct memory imported through an alias");
        Require(Untrapped(fenced.Texels()), "a label trapped a small storage image in direct memory imported through an alias instead of storing it");
        Require(StoredAt(Read(fenced.Texels())).size() == expected, "the label store of an image in direct memory imported through an alias did not publish the dispatch's results");
    }
    DirectSurface twice(true, false);
    StoreThenLabel(twice.Texels(), "direct memory mapped twice");
    Require(Untrapped(twice.Texels()) && !PageInaccessible(twice.Alias()), "a label trapped a small storage image in direct memory mapped twice instead of storing it");
    Require(StoredAt(Read(twice.Alias())).size() == expected, "the label store of an image in direct memory mapped twice is not seen through its other mapping");
}

void SwitchedOffStoresAtLabel() {
    ArenaSurface surface;
    StoreThenLabel(surface.Texels(), "traps off");
    Require(Untrapped(surface.Texels()), "with APS5_NO_LABEL_READ_TRAP set a label left a small storage image a dispatch wrote unstored");
    Require(StoredAt(Read(surface.Texels())).size() >= 8, "with APS5_NO_LABEL_READ_TRAP set the label store did not publish the dispatch's results");
}

void BypassRearmsOnOutermostUnlock(std::size_t expected) {
    ArenaSurface surface;
    StoreThenLabel(surface.Texels(), "bypass rearm");
    Require(Trapped(surface.Texels()), "a label did not trap a small storage image before the bypass read");
    auto& gpu = AgcDriver::GuestMemory::GpuMutex();
    std::unique_lock outer(gpu);
    std::unique_lock inner(gpu);
    const auto first = static_cast<volatile std::uint32_t*>(surface.Texels())[0];
    static_cast<void>(first);
    Require(!PageInaccessible(surface.Texels()), "a read while holding GpuMutex did not bypass its read trap");
    Require(Pending(surface.Texels()), "a bypassing read resolved a trapped image instead of bypassing it");
    inner.unlock();
    Require(!PageInaccessible(surface.Texels()), "nested GpuMutex unlock rearmed a bypass-opened read trap before the outermost unlock");
    outer.unlock();
    Require(Trapped(surface.Texels()), "outermost GpuMutex unlock did not rearm a bypass-opened read trap");
    Require(StoredAt(Read(surface.Texels())).size() == expected, "a read after GpuMutex unlock rearm did not see the dispatch's results");
    Require(Untrapped(surface.Texels()), "reading a rearmed image did not store and untrap it");
}

}

int main() {
    try {
        _putenv_s("APS5_NO_IDLE_STORE", "1");
        bool trappable = false;
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
            trappable = context.hostImportAlignment != 0 && context.memoryPolicy.readTrapsOverHostPointerImports;
        }
        const bool off = std::getenv("APS5_NO_LABEL_READ_TRAP") != nullptr;
        if (!off && !trappable) {
            std::puts("skipped, this driver keeps label read traps off host pointer imports");
            return Skipped;
        }
        struct ShutdownGuard {
            ~ShutdownGuard() { try { AgcDriverShutdown_nid_postfix(); } catch (...) {} }
        } shutdown;
        {
            ArenaSurface probe;
            const auto described = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(probe.Texels()))).guestBytes;
            Require(described == Block && described <= StorageTexture::SmallStoreBytes, "the surface is not a small storage image");
        }
        GuestAllocations::Mutation().Add(Labels, sizeof(Labels), true, true, true);
        struct Unregister {
            ~Unregister() { GuestAllocations::Mutation().Remove(Labels); }
        } unregister;
        if (off) {
            SwitchedOffStoresAtLabel();
        } else {
            const auto stored = FirstReadStores();
            UnreadStaysUnstored(stored.size());
            CpuStoreKeepsItsBytes(stored);
            DirectMemoryStoresAtLabel(stored.size());
            BypassRearmsOnOutermostUnlock(stored.size());
        }
        AgcDriverShutdown_nid_postfix();
        std::puts(off ? "label read trap store tests passed with the traps off" : "label read trap store tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
