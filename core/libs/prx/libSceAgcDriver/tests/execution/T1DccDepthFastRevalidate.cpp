#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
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
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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

using AgcDriver::Graphics::CompiledShader;
using AgcDriver::Graphics::DepthSurfaceMayServeSampled;
using AgcDriver::Graphics::DepthSurfaceView;
using AgcDriver::Graphics::DepthTarget;
using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::ShaderResources;
using AgcDriver::Graphics::StorageTexture;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Side = 128;
constexpr std::uint32_t Format8888UNorm = 56;
constexpr std::uint32_t Format10_11_11Float = 43;
constexpr std::uint32_t Format32SInt = 21;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t TileR64KBX = 0x1b;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t ClampEdge = 2;
constexpr std::size_t BlockBytes = 2u << 20u;
constexpr std::size_t KeysOffset = 1u << 20u;

alignas(256) constexpr std::array<std::uint32_t, 5> StoreCode{
    0x7e020280, 0x7e04020c, 0xf0201108, 0x00010200, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 12> SampleCode{
    0x1614008c, 0xe03c1000, 0x8000010a, 0xbf8c3f70, 0xf09c0f08, 0x00820402, 0xbf8c3f70,
    0x34160084, 0xe0781000, 0x8001040b, 0xbf810000, 0xbf810000,
};

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, 65536));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, PAGE_READWRITE, BlockBytes);
#else
        constexpr std::uintptr_t alignment = 65536;
        void* mapped = mmap(nullptr, BlockBytes + alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + alignment - 1) & ~(alignment - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + BlockBytes != begin + BlockBytes + alignment) munmap(reinterpret_cast<void*>(aligned + BlockBytes), begin + alignment - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, BlockBytes);
        }
#endif
        Require(block != nullptr, "t1 dcc depth fast revalidate: cannot allocate a guest block");
        std::memset(block, 0, BlockBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
        AgcDriver::GuestMemory::CollectWritesUncached(AddressOf(block), BlockBytes);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(block, BlockBytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, BlockBytes);
#else
        munmap(block, BlockBytes);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, BlockBytes);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* Data() { return block; }

private:
    std::uint8_t* block = nullptr;
};

std::array<std::uint32_t, 8> TextureDescriptor(const std::uint8_t* texels, std::uint32_t format, std::uint32_t side, const std::uint8_t* keys = nullptr) {
    const auto address = AddressOf(texels);
    const auto meta = keys != nullptr ? AddressOf(keys) >> 8u : 0u;
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((side - 1u) & 3u) << 30u),
        ((side - 1u) >> 2u) | ((side - 1u) << 14u),
        0xfacu | (TileR64KBX << 20u) | (Type2D << 28u),
        0u,
        0u,
        keys != nullptr ? (1u << 20u) | (1u << 21u) | (static_cast<std::uint32_t>(meta & 0xffu) << 24u) : 0u,
        static_cast<std::uint32_t>(meta >> 8u),
    };
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = AddressOf(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

ShaderRecompiler::RecompileResult Compile(const AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData) {
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void Store(AgcDriver::VulkanDevice& device, const std::uint8_t* texels, std::uint32_t side, std::uint32_t value) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto texture = TextureDescriptor(texels, Format8888UNorm, side);
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    userData[12] = value;
    const auto result = Compile(device, StoreCode, userData);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(StoreCode.data()));
    device.WaitIdle();
}

std::vector<std::uint32_t> SampleUserData(const std::uint8_t* texels, std::uint8_t* buffers, std::uint32_t format, std::uint32_t side, const std::uint8_t* keys = nullptr) {
    std::vector<std::uint32_t> userData(24, 0u);
    const auto input = BufferDescriptor(buffers, Threads * 12u);
    const auto output = BufferDescriptor(buffers + 4096u, Threads * 16u);
    const auto texture = TextureDescriptor(texels, format, side, keys);
    const std::array<std::uint32_t, 4> sampler{ClampEdge | (ClampEdge << 3u) | (ClampEdge << 6u), 0u, 0u, 0u};
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 16);
    return userData;
}

std::string Path(const ShaderResources::ProofReport& report) {
    switch (report.path) {
        case ShaderResources::ProofPath::Fast: return "fast path";
        case ShaderResources::ProofPath::OwnRefreshed: return "own-object refresh";
        default: return "full walk";
    }
}

bool RunT1Dcc(AgcDriver::VulkanDevice& device) {
    GuestBlock block;
    GuestBlock buffers;
    auto* texels = block.Data();
    auto* keys = block.Data() + KeysOffset;
    const auto surface = AddressOf(texels);
    const auto descriptor = TextureDescriptor(texels, Format10_11_11Float, Side, keys);
    const auto decoded = AgcDriver::Graphics::DecodeTextureResource(descriptor);
    const auto bytes = static_cast<std::size_t>(AgcDriver::Graphics::DescribeSurface(decoded).guestBytes);
    const auto keyBytes = AgcDriver::Graphics::DccKeyBytes(bytes);
    std::memset(keys, 0xff, keyBytes);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    Store(device, texels, Side, 0x38003800u);
    StorageTexture::FlushPending(surface, bytes, nullptr, "test");
    device.WaitIdle();
    AgcDriver::GuestMemory::CollectWritesUncached(surface, bytes);
    AgcDriver::GuestMemory::CollectWritesUncached(AddressOf(keys), keyBytes);
    if (!AgcDriver::Graphics::HostImportCovers(context, surface, bytes)) {
        std::puts("t1 dcc: skipped, the device does not import guest memory");
        return false;
    }
    const bool compared = !AgcDriver::GuestMemory::Watched(surface, bytes);
    const auto userData = SampleUserData(texels, buffers.Data(), Format10_11_11Float, Side, keys);
    const auto program = Compile(device, SampleCode, userData);
    const CompiledShader shader{ShaderStage::Compute, &program, 0};
    auto resources = std::make_shared<ShaderResources>(context, shader);
    Require(resources->Reusable() && resources->SampledTextures().size() == 1, "t1 dcc: the set is not reusable over one texture");
    const auto view = resources->SampledTextures().front();
    const auto source = view->SharedStorageSource();
    Require(source != nullptr && source->Descriptor().dccAddress == AddressOf(keys), "t1 dcc: the view is not backed by its DCC storage image");
    Store(device, texels, Side, 0x3c003c00u);
    const auto alias = StorageTexture::FindPending(surface, bytes);
    Require(alias != nullptr && alias != source && alias->Descriptor().format == Format8888UNorm, "t1 dcc: the store left no foreign pending image over the surface");
    ShaderResources::ProofReport report;
    const bool current = resources->Revalidate(shader, &report);
    Require(current, "t1 dcc: uncompressed DCC view over foreign pending alias failed revalidation");
    if (!compared) Require(report.path == ShaderResources::ProofPath::OwnRefreshed, "t1 dcc: expected own-object refresh, took " + Path(report));
    Require(resources->SampledTextures().front() == view, "t1 dcc: revalidation replaced the view");
    StorageTexture::FlushPending(surface, bytes, nullptr, "test");
    device.WaitIdle();
    const std::vector<std::byte> clearKeys(keyBytes, std::byte{0});
    AgcDriver::GuestMemory::Write(AddressOf(keys), clearKeys);
    ShaderResources::ProofReport clearedReport;
    const bool clearedCurrent = resources->Revalidate(shader, &clearedReport);
    Require(!clearedCurrent || clearedReport.path != ShaderResources::ProofPath::OwnRefreshed, "t1 dcc: cleared keys wrongly kept uncompressed T1 acceptance");
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
    return true;
}

bool RunDepthMismatch(AgcDriver::VulkanDevice& device) {
    GuestBlock block;
    GuestBlock otherBlock;
    GuestBlock buffers;
    auto* texels = block.Data();
    auto* other = otherBlock.Data();
    const auto surface = AddressOf(texels);
    const auto otherAddress = AddressOf(other);
    const auto descriptor = TextureDescriptor(texels, Format8888UNorm, Side);
    const auto decoded = AgcDriver::Graphics::DecodeTextureResource(descriptor);
    const auto bytes = static_cast<std::size_t>(AgcDriver::Graphics::DescribeSurface(decoded).guestBytes);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
        AgcDriver::GuestMemory::CollectWritesUncached(surface, bytes);
        AgcDriver::Graphics::ClearDepthSurfaces(device.Device());
        Require(DepthSurfaceView(context, DepthTarget{surface, 0u, {64, 64}, VK_FORMAT_D32_SFLOAT, 1.0f, 0u, 0u}) != VK_NULL_HANDLE, "depth mismatch: failed to create mismatched depth surface");
        Require(!DepthSurfaceMayServeSampled(context, decoded, false), "depth mismatch: non-matching depth surface wrongly flagged as servable");
        const auto userData = SampleUserData(texels, buffers.Data(), Format8888UNorm, Side);
        const auto program = Compile(device, SampleCode, userData);
        const CompiledShader shader{ShaderStage::Compute, &program, 0};
        auto resources = std::make_shared<ShaderResources>(context, shader);
        Require(resources->Reusable() && resources->SampledTextures().size() == 1, "depth mismatch: the set is not reusable");
        Require(DepthSurfaceView(context, DepthTarget{otherAddress, 0u, {64, 64}, VK_FORMAT_D32_SFLOAT, 1.0f, 0u, 0u}) != VK_NULL_HANDLE, "depth mismatch: failed to bump depth serial");
        ShaderResources::ProofReport report;
        const bool current = resources->Revalidate(shader, &report);
        Require(current, "depth mismatch: revalidation failed");
        const bool watched = AgcDriver::GuestMemory::Watched(surface, bytes);
        if (watched) Require(report.path == ShaderResources::ProofPath::Fast, "depth mismatch: non-matching depth surface fell back to " + Path(report));

        const auto depthDescriptor = TextureDescriptor(other, Format32Float, Side);
        const auto depthDecoded = AgcDriver::Graphics::DecodeTextureResource(depthDescriptor);
        const auto depthBytes = static_cast<std::size_t>(AgcDriver::Graphics::DescribeSurface(depthDecoded).guestBytes);
        AgcDriver::GuestMemory::CollectWritesUncached(otherAddress, depthBytes);
        const auto matchData = SampleUserData(other, buffers.Data(), Format32Float, Side);
        const auto matchProgram = Compile(device, SampleCode, matchData);
        const CompiledShader matchShader{ShaderStage::Compute, &matchProgram, 0};
        auto matchResources = std::make_shared<ShaderResources>(context, matchShader);
        Require(matchResources->Reusable() && matchResources->SampledTextures().size() == 1, "depth match: the set is not reusable");
        Require(DepthSurfaceView(context, DepthTarget{otherAddress, 0u, {Side, Side}, VK_FORMAT_D32_SFLOAT, 1.0f, 0u, 0u}) != VK_NULL_HANDLE, "depth match: failed to create matching depth surface");
        Require(DepthSurfaceMayServeSampled(context, depthDecoded, matchResources->SampledTextures().front()->SharedStorageSource() != nullptr), "depth match: matching depth surface not flagged as servable");
        const auto depthSintDescriptor = TextureDescriptor(other, Format32SInt, Side);
        const auto depthSintDecoded = AgcDriver::Graphics::DecodeTextureResource(depthSintDescriptor);
        Require(DepthSurfaceMayServeSampled(context, depthSintDecoded, false), "depth match: signed 32-bit depth-bits view not flagged as servable");
        ShaderResources::ProofReport matchReport;
        const bool matchCurrent = matchResources->Revalidate(matchShader, &matchReport);
        Require(!matchCurrent && matchReport.path == ShaderResources::ProofPath::Full, "depth match: new matching depth surface did not invalidate cached guest texture");
    }
    device.WaitIdle();
    AgcDriver::Graphics::ClearDepthSurfaces(device.Device());
    AgcDriver::Graphics::ClearCachedTextures(device.Device());
    return true;
}

}

int main(int argc, char** argv) {
#ifdef _WIN32
    if (std::getenv("APS5_TEMPLATE_AUDIT_MS") == nullptr) _putenv_s("APS5_TEMPLATE_AUDIT_MS", "0");
#else
    setenv("APS5_TEMPLATE_AUDIT_MS", "0", 0);
#endif
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const std::string only = argc == 2 ? argv[1] : "";
        if (only.empty() || only == "t1_dcc") {
            if (!RunT1Dcc(*device)) return VulkanTestSkipped;
        }
        if (only.empty() || only == "depth_mismatch") {
            if (!RunDepthMismatch(*device)) return VulkanTestSkipped;
        }
        std::puts("t1 dcc and depth fast revalidate tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
