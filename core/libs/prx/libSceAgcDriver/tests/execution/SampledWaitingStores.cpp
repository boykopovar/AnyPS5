#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#include "../WatchedBlock.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

namespace Graphics = AgcDriver::Graphics;
using Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::size_t UnitBytes = 0x10000;
constexpr std::uint32_t Threads = 32;
constexpr std::size_t BlocksBytes = 8 * UnitBytes;
constexpr std::size_t PlanesBytes = 2 * UnitBytes;
constexpr std::uint32_t Side = 128;
constexpr std::uint32_t Bc1Unorm = 169;
constexpr std::uint32_t Uint32 = 20;
constexpr std::uint32_t Float32 = 22;
constexpr std::uint32_t DepthSwizzle = 24;
constexpr std::uint32_t SliceColumn = 32;

alignas(256) constexpr std::array<std::uint32_t, 9> LoadTexel{0x7e02020du, 0x7e04020cu, 0xf0001108u, 0x00010300u, 0xbf8c3f70u, 0x34080082u, 0xe0701000u, 0x80000304u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 9> LoadSlice{0x7e02020du, 0x7e04020cu, 0xf0001128u, 0x00010300u, 0xbf8c3f70u, 0x34080082u, 0xe0701000u, 0x80000304u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 6> StoreTexel{0x4a00000cu, 0x7e02020du, 0x7e06020eu, 0xf0201108u, 0x00010300u, 0xbf810000u};

using Row = std::array<std::uint32_t, Threads>;

Row Uniform(std::uint32_t value) {
    Row row;
    row.fill(value);
    return row;
}

class GuestBlock {
public:
    explicit GuestBlock(std::size_t bytes) : bytes(bytes), block(static_cast<std::uint32_t*>(AllocateWatched(bytes, UnitBytes))) {
        Require(block != nullptr, "waiting stores: cannot allocate guest memory");
        GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    }
    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
        ReleaseWatched(block, bytes);
    }
    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(block); }
    std::uint32_t* Words() const { return block; }
    std::size_t Bytes() const { return bytes; }

private:
    std::size_t bytes;
    std::uint32_t* block;
};

struct Surface {
    std::uint32_t format;
    std::uint32_t side;
    std::uint32_t slices = 1;
    std::uint32_t swizzle = 0;
};

class Work {
public:
    explicit Work(AgcDriver::VulkanDevice& device) : device(device), results(UnitBytes) {}
    ~Work() { device.WaitIdle(); }
    Work(const Work&) = delete;
    Work& operator=(const Work&) = delete;

    Row Load(const Surface& surface, std::uint64_t address, std::uint32_t slice) const {
        std::array<std::uint32_t, 16> data{};
        data[0] = static_cast<std::uint32_t>(results.Address());
        data[1] = static_cast<std::uint32_t>((results.Address() >> 32u) & 0xffffu);
        data[2] = Threads * 4;
        data[3] = 0x31016facu;
        describe(surface, address, std::span(data).subspan<4, 8>());
        data[12] = slice;
        dispatch(surface.slices == 1 ? LoadTexel : LoadSlice, data);
        device.WaitIdle();
        AgcDriver::GuestMemory::FlushGpuWrites(results.Address(), results.Bytes());
        Row row;
        std::copy_n(results.Words(), Threads, row.begin());
        return row;
    }

    void Store(const Surface& surface, std::uint64_t address, std::uint32_t column, std::uint32_t value) const {
        std::array<std::uint32_t, 16> data{};
        describe(surface, address, std::span(data).subspan<4, 8>());
        data[12] = column;
        data[14] = value;
        dispatch(StoreTexel, data);
    }

private:
    static void describe(const Surface& surface, std::uint64_t address, std::span<std::uint32_t, 8> words) {
        words[0] = static_cast<std::uint32_t>(address >> 8u);
        words[1] = static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (surface.format << 20u) | (((surface.side - 1u) & 3u) << 30u);
        words[2] = ((surface.side - 1u) >> 2u) | ((surface.side - 1u) << 14u);
        words[3] = 0xfacu | (surface.swizzle << 20u) | ((surface.slices == 1 ? 9u : 13u) << 28u);
        words[4] = surface.slices - 1u;
    }

    void dispatch(std::span<const std::uint32_t> code, std::span<const std::uint32_t> data) const {
        const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto address = reinterpret_cast<std::uintptr_t>(code.data());
        const std::array<ShaderRecompiler::MemoryRegion, 1> regions{{{address, std::as_bytes(code)}}};
        const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0, {false, false, false}, false, 1};
        ShaderRecompiler::RecompileRequest request{{ShaderStage::Compute, address, code, 0, {}}, {32, 0, data, compute, std::nullopt, std::nullopt, regions}, device.Target(), {0, 0, 0, 128}};
        request.useCache = false;
        device.Dispatch(ShaderRecompiler::Recompile(request), 1, 1, 1, {}, address);
    }

    AgcDriver::VulkanDevice& device;
    GuestBlock results;
};

float Red(std::uint32_t block) { return static_cast<float>((block >> 11u) & 31u) / 31.0f; }

void Expect(const Row& read, const Row& expected, bool compressed, const std::string& what) {
    for (std::uint32_t texel = 0; texel < Threads; ++texel) {
        if (compressed ? std::abs(std::bit_cast<float>(read[texel]) - Red(expected[texel])) < 0.015f : read[texel] == expected[texel]) continue;
        char text[96];
        std::snprintf(text, sizeof(text), ": texel %u read 0x%08x, stored 0x%08x", texel, read[texel], expected[texel]);
        throw std::runtime_error(what + text);
    }
}

void SamplesQueuedStores(AgcDriver::VulkanDevice& device) {
    constexpr Surface blocks{Bc1Unorm, 1024};
    constexpr std::uint32_t filled = 0x20002000u;
    constexpr std::uint32_t stored = 0x90009000u;
    constexpr std::array pattern{filled, filled, filled, filled};
    const Work work(device);
    const GuestBlock memory(BlocksBytes);
    std::array<std::uint32_t, 512> store;
    store.fill(stored);
    std::uint64_t stamp = 0;
    for (const std::size_t words : {std::size_t{1}, store.size()}) {
        const auto what = "a surface with a queued store of " + std::to_string(words * 4) + " bytes";
        auto expected = Uniform(filled);
        std::fill_n(expected.begin(), words == 1 ? 4u : Threads, stored);
        {
            const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            Require(Graphics::HostImportFor(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), memory.Address(), memory.Bytes()) != nullptr, what + ": its memory was not imported");
            Require(device.FillBuffer(memory.Address(), memory.Bytes(), pattern), what + ": its fill was not recorded");
            const auto reason = device.WriteLabelOnGpu(memory.Address(), std::as_bytes(std::span(store).first(words)), 4, ++stamp, 0);
            Require(reason == 0, what + ": the store was not recorded (" + std::to_string(reason) + ")");
        }
        Expect(work.Load(blocks, memory.Address(), 0), expected, true, what);
        Expect(work.Load(blocks, memory.Address(), 0), expected, true, what + ", read again");
    }
}

void SamplesImageResults(AgcDriver::VulkanDevice& device) {
    constexpr Surface planes{Float32, Side, 2, DepthSwizzle};
    constexpr Surface words{Uint32, Side, 1, DepthSwizzle};
    const Work work(device);
    const GuestBlock memory(PlanesBytes);
    const auto slice = memory.Address() + UnitBytes;
    {
        const std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Graphics::DepthTarget target{memory.Address(), 0, {Side, Side}, VK_FORMAT_D32_SFLOAT, 0.5f, 0};
        target.depthSwizzle = DepthSwizzle;
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
        Require(Graphics::DepthSurfaceView(context, target) != VK_NULL_HANDLE, "waiting stores: the depth surface was not created");
        static_cast<void>(Graphics::NoteDepthSurfaceWrite(context, target));
    }
    std::fill_n(memory.Words() + UnitBytes / 4, UnitBytes / 4, 0x3e000000u);
    Expect(work.Load(planes, memory.Address(), 1), Uniform(0x3e000000u), false, "a slice stored by the CPU");
    for (const std::uint32_t value : {0x3f000000u, 0x3f400000u}) {
        work.Store(words, slice, SliceColumn, value);
        Expect(work.Load(planes, memory.Address(), 1), Uniform(value), false, "a slice with image results waiting");
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!AgcDriver::GuestMemory::WriteWatched()) {
            std::puts("skipped, guest memory is not watched for writes");
            return VulkanTestSkipped;
        }
        const bool imports = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device).hostImportAlignment != 0;
        if (imports) SamplesQueuedStores(*device);
        SamplesImageResults(*device);
        std::printf("sampled textures hold the stores that waited, %s host imports: ok\n", imports ? "with" : "without");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "waiting stores: " << error.what() << '\n';
        return 1;
    }
}
