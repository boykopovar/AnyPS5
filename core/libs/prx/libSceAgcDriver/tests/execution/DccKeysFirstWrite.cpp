#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/BufferFill.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/QueueState.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccKeyLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/EpochProofCounters.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PlaceholderImages.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderInputState.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "ImageTableAbi.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "tests/TemporaryFile.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::DccKeys;
using AgcDriver::Graphics::LookupOutcomes;
using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::StorageTexture;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Side = 128;
constexpr std::uint32_t Format8888Unorm = 56;
constexpr std::uint32_t TileRenderTarget64KB = 0x1b;
constexpr std::uint32_t Type2D = 9;
constexpr std::size_t SurfaceBytes = 65536;
constexpr std::size_t KeyBytes = SurfaceBytes / 256;
constexpr std::size_t KeysOffset = SurfaceBytes;
constexpr std::size_t CopiedKeysOffset = SurfaceBytes + 4096;
constexpr std::size_t BlockBytes = 2 * 65536;

alignas(256) constexpr std::array<std::uint32_t, 8> WriteCode{
    0x7e020280, 0x7e0402f2, 0x7e0602f2, 0x7e0802f2, 0x7e0a02f2, 0xf0201f08, 0x00010200, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 8> WriteRowCode{
    0x7e020281, 0x7e0402f2, 0x7e0602f2, 0x7e0802f2, 0x7e0a02f2, 0xf0201f08, 0x00010200, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 7> CopyKeysCode{
    0x34020083, 0xe0341000, 0x80000201, 0xbf8c3f70, 0xe0741000, 0x80010201, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 6> ClearKeysCode{
    0x34020083, 0x7e040280, 0x7e060280, 0xe0741000, 0x80000201, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 11> SampleSecondTexelCode{
    0x34060084, 0x7e2802ff, 0x3c400000, 0x7e2a02ff, 0x3b800000, 0xf09c0f08, 0x00610a14, 0xbf8c3f70,
    0xe0781000, 0x80000a03, 0xbf810000,
};

constexpr std::array<std::uint32_t, 4> PointSampler{0x00000092u, 0x00fff000u, 0u, 0u};

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

class GuestBlock {
public:
    explicit GuestBlock(bool watch, bool shared = false, std::size_t bytes = BlockBytes, bool resident = false) : watched(watch), bytes(bytes) {
#ifdef _WIN32
        if (watched) {
            block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, 65536));
            if (resident) {
                Require(block != nullptr, "cannot reserve resident test memory");
                residentSection = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, bytes, nullptr);
                Require(residentSection != nullptr, "cannot create resident test memory");
                GuestArena::GuestArenaForgetSection_nid_postfix(residentSection);
                GuestArena::GuestArenaMapDirect_nid_postfix(block, bytes, residentSection, 0, PAGE_READWRITE);
            } else if (shared) {
                Require(block != nullptr, "cannot reserve shared test memory");
                const auto section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, bytes, nullptr);
                Require(section != nullptr, "cannot create shared test memory");
                GuestArena::GuestArenaMap_nid_postfix(block, bytes, section, 0, PAGE_READWRITE);
                twin = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, 65536));
                Require(twin != nullptr, "cannot reserve the second mapping of shared test memory");
                GuestArena::GuestArenaMap_nid_postfix(twin, bytes, section, 0, PAGE_READWRITE);
                CloseHandle(section);
            } else if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
        } else {
            block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        }
#else
        Require(!shared, "shared test memory requires Windows");
        if (watched) {
            constexpr std::uintptr_t alignment = 65536;
            void* mapped = mmap(nullptr, bytes + alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (mapped != MAP_FAILED) {
                const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
                const auto aligned = (begin + alignment - 1) & ~(alignment - 1);
                if (aligned != begin) munmap(mapped, aligned - begin);
                if (aligned + bytes != begin + bytes + alignment) munmap(reinterpret_cast<void*>(aligned + bytes), begin + alignment - aligned);
                block = reinterpret_cast<std::uint8_t*>(aligned);
                GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
            }
        } else {
            block = static_cast<std::uint8_t*>(std::aligned_alloc(65536, bytes));
        }
#endif
        Require(block != nullptr, "DCC keys first write: cannot allocate the guest block");
        Require(!watched || AgcDriver::GuestMemory::Watched(AddressOf(block), bytes), "DCC keys first write: the watched guest block is not write-watched");
        GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        if (twin != nullptr) {
            GuestArena::GuestArenaReset_nid_postfix(twin, bytes);
            GuestArena::GuestArenaRelease_nid_postfix(twin, bytes);
        }
        if (watched) {
            GuestArena::GuestArenaReset_nid_postfix(block, bytes);
            GuestArena::GuestArenaRelease_nid_postfix(block, bytes);
            if (residentSection != nullptr) {
                GuestArena::GuestArenaForgetSection_nid_postfix(residentSection);
                CloseHandle(residentSection);
            }
        } else {
            VirtualFree(block, 0, MEM_RELEASE);
        }
#else
        if (watched) {
            munmap(block, bytes);
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, bytes);
        } else {
            std::free(block);
        }
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* Data() { return block; }

private:
    bool watched;
    std::size_t bytes;
    std::uint8_t* block = nullptr;
    std::uint8_t* twin = nullptr;
#ifdef _WIN32
    HANDLE residentSection = nullptr;
#endif
};

std::array<std::uint32_t, 8> TextureDescriptor(const std::uint8_t* texels, const std::uint8_t* keys, std::uint32_t format = Format8888Unorm, bool alphaOnMsb = false) {
    const auto address = AddressOf(texels);
    const auto meta = keys != nullptr ? AddressOf(keys) >> 8u : 0u;
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((Side - 1u) & 3u) << 30u),
        ((Side - 1u) >> 2u) | ((Side - 1u) << 14u),
        0xfacu | (TileRenderTarget64KB << 20u) | (Type2D << 28u),
        0u,
        0u,
        keys != nullptr ? (1u << 20u) | (1u << 21u) | (std::uint32_t{alphaOnMsb} << 22u) | (static_cast<std::uint32_t>(meta & 0xffu) << 24u) : 0u,
        static_cast<std::uint32_t>(meta >> 8u),
    };
}

std::array<std::uint32_t, 8> RoundedExtentDescriptor(const std::uint8_t* texels, const std::uint8_t* keys, std::uint32_t format, std::uint32_t height) {
    const auto address = AddressOf(texels);
    const auto meta = keys != nullptr ? AddressOf(keys) >> 8u : 0u;
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((Side - 1u) & 3u) << 30u),
        ((Side - 1u) >> 2u) | ((height - 1u) << 14u),
        0xfacu | (TileRenderTarget64KB << 20u) | (Type2D << 28u),
        0u,
        0u,
        (1u << 19u) | (1u << 20u) | (1u << 21u) | (static_cast<std::uint32_t>(meta & 0xffu) << 24u),
        static_cast<std::uint32_t>(meta >> 8u),
    };
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = AddressOf(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

void Dispatch(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, bool wait = true) {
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
    if (wait) device.WaitIdle();
}

std::size_t Count(const std::uint8_t* bytes, std::size_t size, std::uint8_t value) {
    return static_cast<std::size_t>(std::count(bytes, bytes + size, value));
}

void RequireKeys(const std::uint8_t* keys, std::uint8_t expected, const std::string& what) {
    const auto found = Count(keys, KeyBytes, expected);
    char message[256];
    std::snprintf(message, sizeof(message), "%s: %zu of %zu key bytes are 0x%02x (key 0 is 0x%02x)", what.c_str(), found, KeyBytes, expected, keys[0]);
    Require(found == KeyBytes, message);
}

constexpr std::uint32_t Format16Unorm = 7;
struct StorageClearCase {
    std::uint32_t format;
    bool alphaOnMsb;
    std::uint8_t key;
    std::uint32_t expectedWord;
};

constexpr StorageClearCase storageClearCases[]{
    {Format16Unorm, false, 0x40, 0x00000000u}, {Format16Unorm, true, 0x40, 0xffffffffu},
    {Format16Unorm, false, 0x80, 0xffffffffu}, {Format16Unorm, true, 0x80, 0x00000000u},
    {Format8888Unorm, true, 0x40, 0xff000000u}, {Format8888Unorm, true, 0x80, 0x00ffffffu},
};

bool CheckStorageClearPixels(const AgcDriver::Graphics::Context& context, VkImage image, const StorageClearCase& test, const char* stage) {
    using namespace AgcDriver::Graphics;
    const auto bytes = Side * Side * (test.format == Format16Unorm ? 2u : 4u);
    Buffer readback(context, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    CommandBatch batch(context);
    const auto commands = batch.Handle();
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {Side, Side, 1};
    context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(commands, image, VK_IMAGE_LAYOUT_GENERAL, readback.Handle(), 1, &region);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
    batch.SubmitAndWait();
    readback.Invalidate();
    const auto pixels = readback.Bytes();
    const auto expected = test.expectedWord;
    for (std::size_t offset = 0; offset < bytes; offset += sizeof(expected)) {
        std::uint32_t actual;
        std::memcpy(&actual, pixels.data() + offset, sizeof(actual));
        if (actual != expected) {
            std::fprintf(stderr, "%s format %u alphaOnMsb %d key 0x%02x byte %zu: expected %08x, read %08x\n",
                         stage, test.format, test.alphaOnMsb, test.key, offset, expected, actual);
            return false;
        }
    }
    return true;
}

void RunStorageAlias(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    using namespace AgcDriver::Graphics;
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    auto* keys = block + KeysOffset;
    std::memset(block, 0x55, SurfaceBytes);
    std::memset(keys, 0xff, KeyBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto color = TextureDescriptor(block, keys, Format16Unorm, false);
    const auto alpha = TextureDescriptor(block, keys, Format16Unorm, true);
    ShaderRecompiler::DescriptorBinding binding{};
    binding.kind = ShaderRecompiler::DescriptorKind::StorageImage;
    binding.role = ShaderRecompiler::DescriptorRole::GuestImages;
    binding.binding = ShaderRecompiler::RuntimeAbi::FirstStorageImageBinding + PlaceholderDimensionsPerClass + 2u;
    binding.count = 2;
    binding.imageShape = ShaderRecompiler::DescriptorImageShape::Image2D;
    binding.imageWritten = {true, false};
    binding.imageSamplers = {0u, 0u};
    binding.guestDescriptor.assign(color.begin(), color.end());
    binding.guestDescriptor.insert(binding.guestDescriptor.end(), alpha.begin(), alpha.end());
    ShaderRecompiler::RecompileResult program;
    program.bindings.push_back(binding);
    const CompiledShader shader{ShaderStage::Compute, &program, 0};
    ShaderResources resources(context, shader);
    const auto images = resources.StorageImages();
    Require(images.size() == 2 && images[0].second && !images[1].second, "expected a writable and a read-only storage binding");
    Require(images[0].first != VK_NULL_HANDLE && images[0].first == images[1].first, "uncompressed R16 storage aliases were split by alpha placement");
    Require(resources.Revalidate(shader), "unchanged uncompressed storage aliases were not reusable");
    std::memset(keys, 0x40, KeyBytes);
    Require(StorageTexture::ClearByKeysFill(AddressOf(keys), KeyBytes, 0x40) == 1, "the DCC fill did not clear one shared image");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(!resources.Revalidate(shader), "a storage image DCC clear reused an incompatible alpha binding");
    const auto rebound = CachedStorageSurface(context, DecodeTextureResource(alpha));
    device.WaitIdle();
    Require(rebound && CheckStorageClearPixels(context, rebound->Image(), {Format16Unorm, true, 0x40, 0xffffffffu}, "alias"), "a storage image DCC clear selected color after an alpha rebind");
}

void RunStorageClear(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    unsigned failures = 0;
    for (auto test : storageClearCases) {
        auto* keys = block + KeysOffset;
        std::memset(block, 0x55, SurfaceBytes);
        std::memset(keys, test.key, KeyBytes);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        const auto resource = AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(block, keys, test.format, test.alphaOnMsb));
        auto image = AgcDriver::Graphics::CachedStorageSurface(context, resource);
        const auto initialKey = test.key == 0x40 ? DccKeys::Clear0001 : DccKeys::Clear1110;
        Require(image && image->UploadedKeys() == initialKey, "storage upload did not use the DCC clear");
        device.WaitIdle();
        if (!CheckStorageClearPixels(context, image->Image(), test, "upload")) ++failures;
        if (test.format == Format16Unorm) {
            test.alphaOnMsb = !test.alphaOnMsb;
            test.expectedWord = ~test.expectedWord;
            const auto rebound = AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(block, keys, test.format, test.alphaOnMsb));
            if (AgcDriver::Graphics::RepeatStorageSurface(context, rebound, image)) {
                std::fprintf(stderr, "repeat reused the old alpha placement for key 0x%02x, requested alphaOnMsb %d\n", test.key, test.alphaOnMsb);
                ++failures;
            }
            image = AgcDriver::Graphics::CachedStorageSurface(context, rebound);
            device.WaitIdle();
            if (!CheckStorageClearPixels(context, image->Image(), test, "rebind")) ++failures;
            Require(AgcDriver::Graphics::RepeatStorageSurface(context, rebound, image) == image, "unchanged DCC placement did not reuse the resident image");
        }
        test.key ^= 0xc0;
        test.expectedWord = ~test.expectedWord;
        std::memset(keys, test.key, KeyBytes);
        Require(StorageTexture::ClearByKeysFill(AddressOf(keys), KeyBytes, test.key) == 1, "the key fill did not clear the resident image");
        device.WaitIdle();
        if (!CheckStorageClearPixels(context, image->Image(), test, "refill")) ++failures;
        block += BlockBytes;
    }
    Require(failures == 0, "a storage image DCC clear selected the wrong component");
}

class StderrCapture {
public:
    StderrCapture() {
        std::fflush(stderr);
        file = TemporaryFile::Open();
        Require(file != nullptr, "DCC key writer trace: cannot open capture file");
#ifdef _WIN32
        saved = _dup(_fileno(stderr));
        const bool ok = saved >= 0 && _dup2(_fileno(file), _fileno(stderr)) == 0;
#else
        saved = dup(fileno(stderr));
        const bool ok = saved >= 0 && dup2(fileno(file), fileno(stderr)) >= 0;
#endif
        if (!ok) {
            if (saved >= 0) {
#ifdef _WIN32
                _close(saved);
#else
                close(saved);
#endif
                saved = -1;
            }
            std::fclose(file);
            file = nullptr;
            Require(false, "DCC key writer trace: cannot redirect stderr");
        }
    }

    ~StderrCapture() {
        restore();
        if (file == nullptr) return;
        std::rewind(file);
        std::array<char, 4096> buffer{};
        for (std::size_t read = 0; (read = std::fread(buffer.data(), 1, buffer.size(), file)) != 0;) std::fwrite(buffer.data(), 1, read, stderr);
        std::fflush(stderr);
        std::fclose(file);
    }

    StderrCapture(const StderrCapture&) = delete;
    StderrCapture& operator=(const StderrCapture&) = delete;

    std::string Finish() {
        restore();
        std::rewind(file);
        std::string text;
        std::array<char, 4096> buffer{};
        for (std::size_t read = 0; (read = std::fread(buffer.data(), 1, buffer.size(), file)) != 0;) text.append(buffer.data(), read);
        std::fclose(file);
        file = nullptr;
        std::fwrite(text.data(), 1, text.size(), stderr);
        std::fflush(stderr);
        return text;
    }

private:
    void restore() noexcept {
        if (saved < 0) return;
        std::fflush(stderr);
#ifdef _WIN32
        _dup2(saved, _fileno(stderr));
        _close(saved);
#else
        dup2(saved, fileno(stderr));
        close(saved);
#endif
        saved = -1;
    }

    std::FILE* file = nullptr;
    int saved = -1;
};

alignas(256) constexpr std::array<std::uint32_t, 16> StreamCopyCode{
    0xd7460008u, 0x04010e08u, 0x8f6a8708u, 0xd76d0009u, 0x0401806au, 0xe00c2000u, 0x80000008u, 0xe00c2000u,
    0x80000409u, 0xbf8c3f71u, 0xe01c2000u, 0x80010008u, 0xbf8c3f70u, 0xe01c2000u, 0x80010409u, 0xbf810000u,
};
alignas(256) constexpr auto FillCode = AgcDriver::DriverDetail::PatternFillKernel;

std::vector<std::uint32_t> CopyPacket(std::uint64_t source, std::uint64_t destination, std::uint32_t elements) {
    constexpr std::uint32_t format = 0x0004bfacu;
    std::vector<std::uint32_t> words;
    const auto registers = [&](std::uint32_t first, std::span<const std::uint32_t> values) {
        words.push_back(0xc0007600u | (static_cast<std::uint32_t>(values.size()) << 16u));
        words.push_back(first);
        words.insert(words.end(), values.begin(), values.end());
    };
    const std::array<std::uint32_t, 3> shape{64, 1, 1};
    registers(0x207, shape);
    const auto address = reinterpret_cast<std::uintptr_t>(StreamCopyCode.data());
    const std::array<std::uint32_t, 2> program{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u)};
    registers(0x20c, program);
    const std::array<std::uint32_t, 1> resource{(8u << 1u) | (1u << 7u)};
    registers(0x213, resource);
    const std::array<std::uint32_t, 8> data{
        static_cast<std::uint32_t>(source), static_cast<std::uint32_t>((source >> 32u) & 0xffffu) | (16u << 16u), elements, format,
        static_cast<std::uint32_t>(destination), static_cast<std::uint32_t>((destination >> 32u) & 0xffffu) | (16u << 16u), elements, format,
    };
    registers(0x240, data);
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, 0x41u});
    return words;
}

std::vector<std::uint32_t> FillPacket(std::uint64_t pattern, std::uint64_t destination, std::uint64_t control, std::uint32_t records) {
    std::vector<std::uint32_t> words;
    const auto registers = [&](std::uint32_t first, std::span<const std::uint32_t> values) {
        words.push_back(0xc0007600u | (static_cast<std::uint32_t>(values.size()) << 16u));
        words.push_back(first);
        words.insert(words.end(), values.begin(), values.end());
    };
    const std::array<std::uint32_t, 3> shape{64, 1, 1};
    registers(0x207, shape);
    const auto address = reinterpret_cast<std::uintptr_t>(FillCode.data());
    const std::array<std::uint32_t, 2> program{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u)};
    registers(0x20c, program);
    const std::array<std::uint32_t, 1> resource{(12u << 1u) | (1u << 7u)};
    registers(0x213, resource);
    const auto descriptor = [&](std::array<std::uint32_t, 12>& data, std::size_t first, std::uint64_t base, std::uint32_t stride, std::uint32_t count, std::uint32_t format) {
        data[first] = static_cast<std::uint32_t>(base);
        data[first + 1] = static_cast<std::uint32_t>((base >> 32u) & 0xffffu) | (stride << 16u);
        data[first + 2] = count;
        data[first + 3] = format;
    };
    std::array<std::uint32_t, 12> data{};
    descriptor(data, 0, pattern, 4, 4, 0x00014004u);
    descriptor(data, 4, destination, 4, records, 0x00014004u);
    descriptor(data, 8, control, 16, 1, 0x0004dfacu);
    registers(0x240, data);
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, 0x41u});
    return words;
}

std::string SubmitTraced(std::vector<std::uint32_t>& words) {
    StderrCapture capture;
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    AgcDriverWaitIdle_nid_postfix();
    return capture.Finish();
}

std::vector<std::string> PossibleWriterLines(std::string_view output) {
    constexpr std::string_view Marker = "[dcc-keys] possible writer";
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start <= output.size()) {
        const auto end = output.find('\n', start);
        auto line = end == std::string_view::npos ? output.substr(start) : output.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.starts_with(Marker)) lines.emplace_back(line);
        if (end == std::string_view::npos) break;
        start = end + 1;
    }
    return lines;
}

bool RunDccKeyWriterTrace(AgcDriver::VulkanDevice& device, std::uint8_t* block, std::uint8_t* releasedBlock) {
    const auto previousPacket = AgcDriver::GuestMemory::CurrentPacket();
    struct RestorePacket {
        AgcDriver::GuestMemory::PacketTag packet;
        ~RestorePacket() { AgcDriver::GuestMemory::SetCurrentPacket(packet.opcode, packet.queue); }
    } restorePacket{previousPacket};

    auto* texels = block;
    auto* keys = block + KeysOffset;
    auto* copied = block + CopiedKeysOffset;
    const auto surface = AddressOf(texels);
    const auto keysAddress = AddressOf(keys);
    std::memset(texels, 0x55, SurfaceBytes);
    std::memset(keys, 0x40, KeyBytes);
    std::memset(copied, 0xaa, KeyBytes);
    std::memset(keys - KeyBytes, 0xaa, KeyBytes);
    std::memset(keys + KeyBytes, 0xaa, KeyBytes);

    auto* releasedTexels = releasedBlock;
    auto* releasedKeys = releasedBlock + KeysOffset;
    std::memset(releasedTexels, 0x55, SurfaceBytes);
    std::memset(releasedKeys, 0x40, KeyBytes);

    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto resource = AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(texels, keys));
    const auto releasedResource = AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(releasedTexels, releasedKeys));
    std::shared_ptr<StorageTexture> image;
    std::shared_ptr<StorageTexture> releasedImage;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::GuestMemory::BumpCollectEpoch();
        image = AgcDriver::Graphics::CachedStorageSurface(context, resource);
        releasedImage = AgcDriver::Graphics::CachedStorageSurface(context, releasedResource);
        device.WaitIdle();
    }
    Require(image != nullptr && image->UploadedKeys() == DccKeys::Clear0001 && image->Descriptor().dccAddress == keysAddress, "DCC key writer trace: live image was not created under 0001 keys");
    Require(AgcDriver::Graphics::DccKeyCount(image->Descriptor(), image->GuestBytes()) == KeyBytes, "DCC key writer trace: live image key count mismatch");
    Require(releasedImage != nullptr && releasedImage->UploadedKeys() == DccKeys::Clear0001, "DCC key writer trace: released image was not created under 0001 keys");
    releasedImage->Flush("test released");

    const auto dispatchTraced = [&](std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& data, std::uint32_t queue) {
        AgcDriver::GuestMemory::SetCurrentPacket(0x15u, queue);
        StderrCapture capture;
        Dispatch(device, code, data);
        return capture.Finish();
    };
    const auto dispatchClear = [&](std::uint8_t* destination, std::uint32_t bytes, std::uint32_t queue) {
        std::vector<std::uint32_t> clearData(16, 0u);
        const auto target = BufferDescriptor(destination, bytes);
        std::copy(target.begin(), target.end(), clearData.begin());
        return dispatchTraced(ClearKeysCode, clearData, queue);
    };

    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());

    {
        std::vector<std::uint32_t> copyData(16, 0u);
        const auto source = BufferDescriptor(keys, KeyBytes);
        const auto destination = BufferDescriptor(copied, KeyBytes);
        std::copy(source.begin(), source.end(), copyData.begin());
        std::copy(destination.begin(), destination.end(), copyData.begin() + 4);
        const auto output = dispatchTraced(CopyKeysCode, copyData, 0x6u);
        RequireKeys(copied, 0x40, "DCC key writer trace: read-only copy did not copy keys");
        Require(PossibleWriterLines(output).empty(), "DCC key writer trace: read-only key buffer was logged as a possible writer");
    }

    {
        const auto output = dispatchClear(keys - KeyBytes, KeyBytes, 0x4u);
        Require(Count(keys - KeyBytes, KeyBytes, 0x00) == KeyBytes, "DCC key writer trace: adjacent-before clear did not write");
        RequireKeys(keys, 0x40, "DCC key writer trace: adjacent-before clear altered keys");
        Require(PossibleWriterLines(output).empty(), "DCC key writer trace: touching range before keys was logged as a hit");
    }

    {
        const auto output = dispatchClear(keys + KeyBytes, KeyBytes, 0x5u);
        Require(Count(keys + KeyBytes, KeyBytes, 0x00) == KeyBytes, "DCC key writer trace: adjacent-after clear did not write");
        RequireKeys(keys, 0x40, "DCC key writer trace: adjacent-after clear altered keys");
        Require(PossibleWriterLines(output).empty(), "DCC key writer trace: touching range after keys was logged as a hit");
    }

    {
        const auto output = dispatchClear(releasedKeys, KeyBytes, 0x7u);
        Require(Count(releasedKeys, KeyBytes, 0x00) == KeyBytes, "DCC key writer trace: released-image key clear did not write");
        Require(PossibleWriterLines(output).empty(), "DCC key writer trace: released storage image was logged as a hit");
    }

    Require(StorageTexture::FindLive(surface, SurfaceBytes) == image, "DCC key writer trace: live storage image was not retained");

    const auto overlapStart = keys + KeyBytes / 2;
    const auto overlapBytes = KeyBytes;
    const auto output = dispatchClear(overlapStart, overlapBytes, 0x3u);
    Require(Count(keys, KeyBytes / 2, 0x40) == KeyBytes / 2 && Count(overlapStart, overlapBytes, 0x00) == overlapBytes, "DCC key writer trace: overlapping clear did not write expected bytes");
    const auto lines = PossibleWriterLines(output);
    Require(lines.size() == 1, "DCC key writer trace: expected exactly one possible-writer line for overlapping dispatch");
    char expected[512];
    std::snprintf(expected, sizeof(expected),
        "[dcc-keys] possible writer compute 0x%llx surface 0x%llx+0x%llx (0001) keys 0x%llx+0x%llx buffer [0x%llx,0x%llx) hit [0x%llx,0x%llx) (packet 0x15 queue 0x3)",
        static_cast<unsigned long long>(AddressOf(ClearKeysCode.data())),
        static_cast<unsigned long long>(surface),
        static_cast<unsigned long long>(SurfaceBytes),
        static_cast<unsigned long long>(keysAddress),
        static_cast<unsigned long long>(KeyBytes),
        static_cast<unsigned long long>(AddressOf(overlapStart)),
        static_cast<unsigned long long>(AddressOf(overlapStart) + overlapBytes),
        static_cast<unsigned long long>(AddressOf(overlapStart)),
        static_cast<unsigned long long>(keysAddress + KeyBytes));
    Require(lines.front() == expected, "DCC key writer trace: unexpected possible-writer line: " + lines.front());
    gpu.unlock();

    bool skipped = false;
    if (std::getenv("APS5_NO_COPY_HLE") == nullptr) {
        const auto copySource = AddressOf(block + CopiedKeysOffset);
        const auto copyStart = keys + KeyBytes / 2;
        constexpr std::uint32_t copyBytes = 128u * 16u;
        auto words = CopyPacket(copySource, AddressOf(copyStart), 128u);
        const auto copyOutput = SubmitTraced(words);
        const auto copyLines = PossibleWriterLines(copyOutput);
        Require(copyLines.size() == 1, "DCC key writer trace: expected one possible-writer line for a copy overlapping keys, got " + std::to_string(copyLines.size()));
        std::snprintf(expected, sizeof(expected),
            "[dcc-keys] possible writer copy 0x%llx from 0x%llx surface 0x%llx+0x%llx (0001) keys 0x%llx+0x%llx buffer [0x%llx,0x%llx) hit [0x%llx,0x%llx) (packet 0x15 queue 0x0)",
            static_cast<unsigned long long>(AddressOf(StreamCopyCode.data())),
            static_cast<unsigned long long>(copySource),
            static_cast<unsigned long long>(surface),
            static_cast<unsigned long long>(SurfaceBytes),
            static_cast<unsigned long long>(keysAddress),
            static_cast<unsigned long long>(KeyBytes),
            static_cast<unsigned long long>(AddressOf(copyStart)),
            static_cast<unsigned long long>(AddressOf(copyStart) + copyBytes),
            static_cast<unsigned long long>(keysAddress + KeyBytes / 2),
            static_cast<unsigned long long>(keysAddress + KeyBytes));
        Require(copyLines.front() == expected, "DCC key writer trace: unexpected copy possible-writer line: " + copyLines.front());
        auto readWords = CopyPacket(AddressOf(keys), AddressOf(copied), 16u);
        const auto readOutput = SubmitTraced(readWords);
        Require(PossibleWriterLines(readOutput).empty(), "DCC key writer trace: a copy whose destination misses the keys was logged");
    } else {
        skipped = true;
        std::puts("DCC key writer trace: skipped copy HLE check (APS5_NO_COPY_HLE is set)");
    }

    if (std::getenv("APS5_NO_FILL_HLE") == nullptr && std::getenv("APS5_NO_PATTERN_FILL_HLE") == nullptr) {
        auto* control = block + 0x1f000;
        auto* pattern = block + 0x1f100;
        const std::array<std::uint32_t, 2> controlWords{32u, 0u};
        const std::uint32_t patternWord = 0u;
        std::memcpy(control, controlWords.data(), sizeof(controlWords));
        std::memcpy(pattern, &patternWord, sizeof(patternWord));
        const auto fillStart = keys - 32;
        auto words = FillPacket(AddressOf(pattern), AddressOf(fillStart), AddressOf(control), 32u);
        const auto fillOutput = SubmitTraced(words);
        const auto fillLines = PossibleWriterLines(fillOutput);
        Require(fillLines.size() == 1, "DCC key writer trace: expected one possible-writer line for a fill partially overlapping keys, got " + std::to_string(fillLines.size()));
        std::snprintf(expected, sizeof(expected),
            "[dcc-keys] possible writer fill 0x00000000 surface 0x%llx+0x%llx (0001) keys 0x%llx+0x%llx buffer [0x%llx,0x%llx) hit [0x%llx,0x%llx) (packet 0x15 queue 0x0)",
            static_cast<unsigned long long>(surface),
            static_cast<unsigned long long>(SurfaceBytes),
            static_cast<unsigned long long>(keysAddress),
            static_cast<unsigned long long>(KeyBytes),
            static_cast<unsigned long long>(AddressOf(fillStart)),
            static_cast<unsigned long long>(AddressOf(fillStart) + 128u),
            static_cast<unsigned long long>(keysAddress),
            static_cast<unsigned long long>(keysAddress + 96u));
        Require(fillLines.front() == expected, "DCC key writer trace: unexpected fill possible-writer line: " + fillLines.front());
    } else {
        skipped = true;
        std::puts("DCC key writer trace: skipped fill HLE check (APS5_NO_FILL_HLE or APS5_NO_PATTERN_FILL_HLE is set)");
    }
    return skipped;
}

void Run(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    bool watched = AgcDriver::GuestMemory::Watched(AddressOf(block), BlockBytes);
    auto* texels = block;
    auto* keys = block + KeysOffset;
    auto* copied = block + CopiedKeysOffset;
    const auto surface = AddressOf(texels);
    std::memset(texels, 0x55, SurfaceBytes);
    std::memset(keys, 0x00, KeyBytes);
    std::memset(copied, 0xaa, KeyBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto texture = TextureDescriptor(texels, keys);
    std::vector<std::uint32_t> writeData(16, 0u);
    std::copy(texture.begin(), texture.end(), writeData.begin() + 4);
    std::vector<std::uint32_t> copyData(16, 0u);
    const auto source = BufferDescriptor(keys, KeyBytes);
    const auto destination = BufferDescriptor(copied, KeyBytes);
    std::copy(source.begin(), source.end(), copyData.begin());
    std::copy(destination.begin(), destination.end(), copyData.begin() + 4);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Dispatch(device, WriteCode, writeData);
    Dispatch(device, CopyKeysCode, copyData);
    RequireKeys(copied, 0xff, "a kernel reading the keys after the first write of a 0000-cleared surface");
    Require(AgcDriver::Graphics::CurrentDccKeys(AddressOf(copied), SurfaceBytes) == DccKeys::Uncompressed, "the copied keys do not read uncompressed");
    const auto image = StorageTexture::FindPending(surface, SurfaceBytes);
    Require(image != nullptr && image->Descriptor().dccAddress == AddressOf(keys), "the written surface has no pending image under its keys");
    Require(AgcDriver::Graphics::StorageImageServesKeys(*image, {AddressOf(copied), image->Descriptor().dccAlphaOnMsb}), "the written image does not serve the copied keys");
    Require(image->UploadedKeys() == DccKeys::Uncompressed && image->FilledKeys() == DccKeys::Uncompressed, "the written image still holds the clear it was uploaded under");
    const bool stillWatched = AgcDriver::GuestMemory::Watched(surface, SurfaceBytes);
    Require(image->GuestSnapshotValid() == !stillWatched, stillWatched ? "a fast-cleared upload of write-watched memory read its guest bytes" : "a fast-cleared upload of untracked memory kept no guest bytes to compare");
    const auto pendingVersion = image->Version();
    for (int repeat = 0; repeat < 3; ++repeat) {
        Require(image->Refresh(), "an unchanged pending image was uploaded again");
        Require(image->Version() == pendingVersion, "an unchanged pending image changed version");
        Require(StorageTexture::FindPending(surface, SurfaceBytes) == image, "an unchanged refresh wrote the pending image back");
    }
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    RequireKeys(keys, 0xff, "the keys after the write-back");
    const auto requireTexels = [&](const char* what) {
        const auto written = Count(texels, SurfaceBytes, 0xff);
        const auto cleared = Count(texels, SurfaceBytes, 0x00);
        char text[320];
        std::snprintf(text, sizeof(text), "%s: the write-back stored %zu written and %zu cleared bytes of %zu, expected %u written", what, written, cleared, SurfaceBytes, Threads * 4u);
        Require(written == Threads * 4u && cleared == SurfaceBytes - written, text);
    };
    requireTexels("the first write");
    const auto fillKeys = [&](std::uint8_t key, DccKeys code) {
        const std::uint32_t word = key * 0x01010101u;
        const std::array<std::uint32_t, 4> pattern{word, word, word, word};
        Require(StorageTexture::NoteKeysFill(AddressOf(keys), KeyBytes, key) == 1, "the key fill did not cover the surface");
        if (!device.FillBuffer(AddressOf(keys), KeyBytes, pattern)) {
            device.WaitIdle();
            const std::vector<std::byte> filled(KeyBytes, std::byte{key});
            AgcDriver::GuestMemory::Write(AddressOf(keys), filled);
        }
        AgcDriver::Graphics::NoteKeysFillOnGpu(AddressOf(keys), KeyBytes, code);
        StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
        device.WaitIdle();
    };
    Dispatch(device, WriteCode, writeData);
    fillKeys(0x00, DccKeys::Clear0000);
    RequireKeys(keys, 0x00, "the keys of a fill made after a write, after the write-back of that write");
    Dispatch(device, WriteCode, writeData, false);
    Require(image->UploadedKeys() == DccKeys::Uncompressed, "the first write after a key fill did not store the keys uncompressed");
    fillKeys(0x00, DccKeys::Clear0000);
    RequireKeys(keys, 0x00, "the keys of a fill recorded right after a first write, after its write-back");
    Dispatch(device, WriteCode, writeData);
    std::vector<std::uint32_t> clearData(16, 0u);
    std::copy(source.begin(), source.end(), clearData.begin());
    Dispatch(device, ClearKeysCode, clearData, false);
    Dispatch(device, WriteRowCode, writeData);
    AgcDriver::GuestMemory::CollectWritesUncached(AddressOf(keys), KeyBytes);
    const auto proved = AgcDriver::Graphics::ProvedClearKeys(image->Descriptor(), image->GuestBytes(), image->KeyProof());
    char message[256];
    std::snprintf(message, sizeof(message), "a write after a kernel stored 0000 over written keys: the keys read %s against uploaded %s, so the next key read drops the write", AgcDriver::Graphics::DccKeysName(proved), AgcDriver::Graphics::DccKeysName(image->UploadedKeys()));
    Require(proved == image->UploadedKeys() && proved == DccKeys::Uncompressed, message);
    Require(StorageTexture::FindPending(surface, SurfaceBytes) == image, "the write after a kernel key clear is not pending");
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    RequireKeys(keys, 0xff, "the keys of a write after a kernel key clear, after its write-back");
    requireTexels("a write after a kernel key clear over an earlier write");
    auto* recorder = AgcDriver::Graphics::Recorder::Active();
    Require(recorder != nullptr, "DCC keys first write: no active recorder");
    const auto readPending = [&](DccKeys expected, bool wait, const char* what) {
        const auto read = image->ProvedKeys();
        const bool waited = !recorder->PendingWriteOverlaps(AddressOf(keys), KeyBytes);
        char text[320];
        std::snprintf(text, sizeof(text), "%s: the keys read %s (expected %s) and the read %s", what, AgcDriver::Graphics::DccKeysName(read), AgcDriver::Graphics::DccKeysName(expected), waited ? "waited for the GPU" : "did not wait");
        Require(read == expected && waited == wait, text);
        device.WaitIdle();
    };
    std::vector<std::uint32_t> clearTailData(16, 0u);
    const auto tail = BufferDescriptor(keys + KeyBytes / 2, KeyBytes / 2);
    std::copy(tail.begin(), tail.end(), clearTailData.begin());
    fillKeys(0x00, DccKeys::Clear0000);
    Dispatch(device, WriteCode, writeData, false);
    Dispatch(device, ClearKeysCode, clearTailData, false);
    readPending(DccKeys::Uncompressed, false, "a kernel's 0000 store over half the keys after the first write's uncompressed store");
    Require(AgcDriver::Graphics::CurrentDccKeys(AddressOf(keys), SurfaceBytes) == DccKeys::Mixed, "the keys after a kernel's 0000 store over half of them are not mixed");
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    requireTexels("a first write followed by a kernel's 0000 store over half the keys");
    fillKeys(0x00, DccKeys::Clear0000);
    image->Refresh();
    Require(image->UploadedKeys() == DccKeys::Clear0000 && image->FilledKeys() == DccKeys::Uncompressed, "the refresh after a 0000 key fill did not clear the image");
    fillKeys(0x40, DccKeys::Clear0001);
    Require(image->FilledKeys() == DccKeys::Clear0001, "the 0001 key fill over the cleared image was not noted on it");
    Dispatch(device, ClearKeysCode, clearData);
    const auto overFill = image->ProvedKeys();
    std::snprintf(message, sizeof(message), "a key read after a kernel's 0000 store over a 0001 key fill: the keys read %s and the image keeps a %s fill (expected 0000 and none)", AgcDriver::Graphics::DccKeysName(overFill), AgcDriver::Graphics::DccKeysName(image->FilledKeys()));
    Require(overFill == DccKeys::Clear0000 && image->FilledKeys() == DccKeys::Uncompressed, message);
    std::memset(copied, 0xaa, KeyBytes);
    fillKeys(0x40, DccKeys::Clear0001);
    Dispatch(device, ClearKeysCode, clearData);
    Dispatch(device, WriteCode, writeData);
    Dispatch(device, CopyKeysCode, copyData);
    RequireKeys(copied, 0xff, "a kernel reading the keys after a 0001 key fill, a kernel's 0000 store over them and a write");
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
    requireTexels("a write after a 0001 key fill and a kernel's 0000 store over the keys");
    const auto fill = [&](std::size_t offset, std::size_t bytes, std::uint8_t key) {
        const std::uint32_t word = key * 0x01010101u;
        const std::array<std::uint32_t, 4> pattern{word, word, word, word};
        return device.FillBuffer(AddressOf(keys + offset), bytes, pattern);
    };
    if (!fill(0, KeyBytes, 0x5a)) {
        std::puts("the key range has no host import: pending key fills are not tested");
        return;
    }
    if (watched && !AgcDriver::GuestMemory::Watched(AddressOf(block), BlockBytes)) {
        std::puts("host imports are compared, not watched: the write-watched block runs as unwatched");
        watched = false;
    }
    readPending(DccKeys::Uncompressed, false, "a pending fill of the keys with 0x5a, which is no clear code");
    Require(fill(0, KeyBytes, 0x10), "the comp-to-single fill of the keys was not recorded");
    readPending(DccKeys::ClearSingle, false, "a pending comp-to-single fill of the keys");
    RequireKeys(keys, 0x10, "the keys after a pending comp-to-single fill landed");
    Require(fill(0, KeyBytes / 2, 0x00) && fill(KeyBytes / 2, KeyBytes / 2, 0x00), "the 0000 fills of the key halves were not recorded");
    readPending(DccKeys::Clear0000, false, "pending 0000 fills over both halves of the keys");
    RequireKeys(keys, 0x00, "the keys after pending 0000 fills over both halves landed");
    Require(fill(0, KeyBytes / 2, 0x00) && fill(KeyBytes / 2, KeyBytes / 2, 0x40), "the 0000 and 0001 fills of the key halves were not recorded");
    readPending(DccKeys::Uncompressed, false, "a pending 0000 fill and a pending 0001 fill over the halves of the keys");
    Require(fill(0, KeyBytes / 2, 0x40), "the 0001 fill of the first key half was not recorded");
    Dispatch(device, ClearKeysCode, clearTailData, false);
    readPending(DccKeys::Uncompressed, true, "a pending 0001 fill over half the keys and a kernel's 0000 store over the other half");
    Require(fill(0, KeyBytes, 0x40), "the 0001 fill of the keys was not recorded");
    Dispatch(device, ClearKeysCode, clearTailData, false);
    Require(fill(0, KeyBytes / 2, 0x40), "the 0001 fill of the first key half over the kernel's store was not recorded");
    readPending(DccKeys::Uncompressed, true, "a pending 0001 fill over half the keys, whose other half a kernel stored over an earlier 0001 fill");
    Require(fill(0, KeyBytes, 0x10) && fill(0, KeyBytes, 0x00), "the 0x10 and 0000 fills of the keys were not recorded");
    readPending(DccKeys::Clear0000, false, "a pending 0x10 fill of the keys overwritten by a pending 0000 fill");
    RequireKeys(keys, 0x00, "the keys after a pending 0x10 fill and a pending 0000 fill landed");
    Require(fill(0, KeyBytes, 0x10), "the 0x10 fill of the keys under a kernel's store was not recorded");
    Dispatch(device, ClearKeysCode, clearData, false);
    Require(fill(0, KeyBytes, 0x40), "the 0001 fill over the kernel's store was not recorded");
    readPending(DccKeys::Clear0001, false, "a pending 0001 fill of the keys over a kernel's 0000 store over a pending 0x10 fill");
    RequireKeys(keys, 0x40, "the keys after a 0x10 fill, a kernel's 0000 store and a 0001 fill landed");
    Require(fill(KeyBytes / 2, KeyBytes / 2, 0x10), "the 0x10 fill of the second key half was not recorded");
    device.WaitIdle();
    Require(fill(0, KeyBytes / 2, 0x00), "the 0000 fill of the first key half was not recorded");
    readPending(DccKeys::Uncompressed, false, "a pending 0000 fill over half the keys whose other half holds 0x10");
    Require(fill(KeyBytes / 2, KeyBytes / 2, 0xc0), "the 1111 fill of the second key half was not recorded");
    device.WaitIdle();
    Require(fill(0, KeyBytes / 2, 0xc0), "the 1111 fill of the first key half was not recorded");
    readPending(DccKeys::Clear1111, false, "a pending 1111 fill over half the keys whose other half holds 1111");
    RequireKeys(keys, 0xc0, "the keys after a pending 1111 fill over a half that holds 1111 landed");
    Require(fill(0, KeyBytes, 0x10), "the 0x10 fill of the keys was not recorded");
    device.WaitIdle();
    Require(fill(0, KeyBytes / 2, 0x00) && fill(KeyBytes / 2, KeyBytes / 2, 0x00), "the 0000 fills of the key halves were not recorded");
    image->Refresh();
    std::snprintf(message, sizeof(message), "a refresh while 0000 fills over both halves of the keys are pending uploaded the image under %s keys (key 0 is 0x%02x)", AgcDriver::Graphics::DccKeysName(image->UploadedKeys()), keys[0]);
    Require(image->UploadedKeys() == DccKeys::Clear0000, message);
    if (watched) {
        const auto version = image->Version();
        image->Refresh();
        Require(image->Version() == version, "the refresh after the one that cleared the image uploaded it again");
    }
    device.WaitIdle();
    fillKeys(0x40, DccKeys::Clear0001);
    image->MarkDirty();
    device.WaitIdle();
    RequireKeys(keys, 0x40, "a write marked after a 0001 key fill over a cleared image, before a refresh saw the fill");
}

void RunReusedKeys(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    auto* texels = block;
    auto* keys = block + KeysOffset;
    const auto surface = AddressOf(texels);
    std::memset(texels, 0x55, SurfaceBytes);
    std::memset(keys, 0x00, KeyBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto texture = TextureDescriptor(texels, keys);
    std::vector<std::uint32_t> writeData(16, 0u);
    std::copy(texture.begin(), texture.end(), writeData.begin() + 4);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Dispatch(device, WriteCode, writeData);
    const auto image = StorageTexture::FindPending(surface, SurfaceBytes);
    Require(image != nullptr && image->UploadedKeys() == DccKeys::Uncompressed, "reused keys: the first write did not store the keys uncompressed");
    RequireKeys(keys, 0xff, "reused keys: the keys after the first write");
    std::memset(keys, 0x5a, KeyBytes);
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test reused keys");
    device.WaitIdle();
    RequireKeys(keys, 0x5a, "the key bytes the title reused after the first write, after the image's write-back");
    Require(Count(texels, SurfaceBytes, 0xff) == Threads * 4u, "reused keys: the write-back lost the image's results");
}

enum class KeyWrite { Rewrite, PartialRewrite, Beside, RegisterRewrite };

struct KeyWriteMode {
    std::string_view name;
    KeyWrite write;
    std::uint32_t lookupsBefore;
};

constexpr std::array<KeyWriteMode, 6> KeyWriteModes{{
    {"--rewrite-after-memo", KeyWrite::Rewrite, 0u},
    {"--rewrite-after-refresh-proof", KeyWrite::Rewrite, 1u},
    {"--rewrite-after-epoch-proof", KeyWrite::Rewrite, 2u},
    {"--partial-rewrite-keeps-store", KeyWrite::PartialRewrite, 0u},
    {"--write-beside-keys-keeps-store", KeyWrite::Beside, 0u},
    {"--rewrite-to-register-clear", KeyWrite::RegisterRewrite, 0u},
}};

int RunKeyWriteAfterMemo(AgcDriver::VulkanDevice& device, std::uint8_t* block, KeyWrite write, std::uint32_t lookupsBefore) {
    constexpr std::uint8_t Rewritten = 0xc0;
    constexpr std::uint8_t RegisterClear = 0x20;
    constexpr std::uint8_t BesideValue = 0x5a;
    constexpr std::size_t BesideBytes = 256;
    static_assert(KeysOffset % 4096 == 0 && KeyBytes + BesideBytes <= 4096 && KeysOffset + 4096 <= BlockBytes);
    auto* texels = block;
    auto* keys = block + KeysOffset;
    const auto surface = AddressOf(texels);
    std::memset(texels, 0x55, SurfaceBytes);
    std::memset(keys, 0x00, KeyBytes + BesideBytes);
    const auto resource = AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(texels, keys));
    const auto context = device.graphicsContext();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto image = AgcDriver::Graphics::CachedStorageSurface(context, resource);
    Require(image->Descriptor().dccAddress == AddressOf(keys) && image->UploadedKeys() == DccKeys::Clear0000, "keys written after a memoized collect: the image of a 0000-cleared surface was not cleared from its keys");
    Require(AgcDriver::Graphics::DccKeyCount(image->Descriptor(), image->GuestBytes()) == KeyBytes, "keys written after a memoized collect: the surface stores more keys than one per 256 bytes");
    if (!AgcDriver::GuestMemory::Watched(AddressOf(keys), KeyBytes)) {
        std::puts("keys written after a memoized collect: the keys are not write-watched after the upload: skipped");
        return VulkanTestSkipped;
    }
    const auto collected = AgcDriver::GuestMemory::CollectWrites(AddressOf(keys), KeyBytes);
    Require(collected != 0, "keys written after a memoized collect: the keys were not collected");
    for (std::uint32_t lookup = 0; lookup < lookupsBefore; ++lookup) Require(AgcDriver::Graphics::CachedStorageSurface(context, resource) == image, "keys written after a memoized collect: a lookup before the key write made another image");
    if (write == KeyWrite::Rewrite) std::memset(keys, Rewritten, KeyBytes);
    else if (write == KeyWrite::PartialRewrite) std::memset(keys + KeyBytes / 2, Rewritten, KeyBytes / 2);
    else if (write == KeyWrite::RegisterRewrite) std::memset(keys, RegisterClear, KeyBytes);
    else std::memset(keys + KeyBytes, BesideValue, BesideBytes);
    const auto provedBefore = StorageTexture::RefreshesProved();
    const auto ownBefore = AgcDriver::Graphics::ThreadLookupOutcomes().counts[LookupOutcomes::RefreshProved];
    Require(AgcDriver::Graphics::CachedStorageSurface(context, resource) == image, "keys written after a memoized collect: the lookup after the key write made another image");
    const auto proved = StorageTexture::RefreshesProved() - provedBefore;
    const auto own = AgcDriver::Graphics::ThreadLookupOutcomes().counts[LookupOutcomes::RefreshProved] - ownBefore;
    Require(lookupsBefore != 0u || (proved == 0u && own == 0u), "keys written after a memoized collect: the lookup after the key write was answered by a proof of the refresh instead of a refresh under the memoized collect");
    Require(lookupsBefore != 1u || (proved == 1u && own == 1u), "keys written after a memoized collect: the lookup after the key write was not answered by the refresh's own proof");
    Require(lookupsBefore != 2u || (proved == 1u && own == 0u), "keys written after a memoized collect: the lookup after the key write was not answered inside the epoch of the last proof");
    Require(image->UploadedKeys() == DccKeys::Clear0000, "keys written after a memoized collect: the lookup after the key write did not keep the image under its clear keys");
    if (write == KeyWrite::Beside) Require(!AgcDriver::GuestMemory::UnchangedSinceCollected(AddressOf(keys), KeyBytes, collected), "keys written after a memoized collect: the guest write beside the keys did not stamp the keys' page");
    image->MarkDirty();
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test keys written after a memoized collect");
    device.WaitIdle();
    const auto requireKeys = [&](std::size_t first, std::size_t count, std::uint8_t expected, const char* what) {
        const auto found = Count(keys + first, count, expected);
        char message[384];
        std::snprintf(message, sizeof(message), "%s: %zu of %zu key bytes are 0x%02x (key %zu is 0x%02x)", what, found, count, expected, first, keys[first]);
        Require(found == count, message);
    };
    if (write == KeyWrite::Rewrite) {
        requireKeys(0, KeyBytes, Rewritten, "a storage image's first write stored uncompressed keys over keys the guest had replaced by another clear code after a memoized collect");
        std::puts("keys the guest replaced by another clear code after a memoized collect survive a storage image's first write");
    } else if (write == KeyWrite::PartialRewrite) {
        requireKeys(0, KeyBytes / 2, 0xff, "a storage image's first write left clear keys the guest had not touched in place after a partial key rewrite");
        std::puts("a storage image's first write stores uncompressed keys over the keys a partial key rewrite left untouched");
    } else if (write == KeyWrite::RegisterRewrite) {
        requireKeys(0, KeyBytes, RegisterClear, "a storage image's first write stored uncompressed keys over keys the guest had replaced by the register clear code after a memoized collect");
        std::puts("keys the guest replaced by the register clear code after a memoized collect survive a storage image's first write");
    } else {
        requireKeys(0, KeyBytes, 0xff, "a storage image's first write left its clear keys in place for a guest write beside them");
        std::puts("a storage image's first write stores uncompressed keys beside a guest write in their page");
    }
    return 0;
}

int RunEpochProofGate(AgcDriver::VulkanDevice& device, std::uint8_t* block, bool expected) {
    auto* texels = block;
    auto* keys = block + KeysOffset;
    std::memset(texels, 0x55, SurfaceBytes);
    std::memset(keys, 0xff, KeyBytes);
    Require(AgcDriver::Graphics::ShaderResources::EpochProofs() == expected, expected ? "epoch proofs are off in a configuration with pipelined draws" : "epoch proofs are on in a configuration without pipelined draws or with APS5_NO_EPOCH_PROOFS");
    const auto resource = AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(texels, keys));
    const auto context = device.graphicsContext();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto image = AgcDriver::Graphics::CachedStorageSurface(context, resource);
    if (!AgcDriver::GuestMemory::Watched(AddressOf(texels), SurfaceBytes)) {
        std::puts("epoch proof gate: the surface is not write-watched after the upload: skipped");
        return VulkanTestSkipped;
    }
    for (int lookup = 0; lookup < 2; ++lookup) Require(AgcDriver::Graphics::CachedStorageSurface(context, resource) == image, "epoch proof gate: a repeated lookup made another image");
    const auto exited = AgcDriver::Graphics::EpochProofCounts().storageReuses.Sum();
    Require(AgcDriver::Graphics::CachedStorageSurface(context, resource) == image, "epoch proof gate: the measured lookup made another image");
    Require((AgcDriver::Graphics::EpochProofCounts().storageReuses.Sum() - exited == 1u) == expected, expected ? "epoch proof gate: an unchanged surface proved in this collect epoch was not answered by its epoch proof" : "epoch proof gate: a lookup took the epoch exit while epoch proofs are off");
    std::memset(texels, 0x66, 256);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto exitedBefore = AgcDriver::Graphics::EpochProofCounts().storageReuses.Sum();
    const auto provedBefore = StorageTexture::RefreshesProved();
    Require(AgcDriver::Graphics::CachedStorageSurface(context, resource) == image, "epoch proof gate: the lookup after a CPU write made another image");
    Require(AgcDriver::Graphics::EpochProofCounts().storageReuses.Sum() == exitedBefore && StorageTexture::RefreshesProved() == provedBefore, "epoch proof gate: a CPU write before a new collect epoch was answered by a proof instead of a refresh");
    std::printf("epoch proofs %s as expected\n", expected ? "on" : "off");
    return 0;
}

int RunRoundedExtentClearProof(AgcDriver::VulkanDevice& device, std::uint8_t* block, bool wide) {
    constexpr std::uint8_t Rewritten = 0xc0;
    constexpr std::uint8_t NotClear = 0x5a;
    constexpr std::uint32_t Format16161616Float = 71;
    constexpr std::uint32_t WideHeight = 64;
    auto* texels = block;
    auto* keys = block + KeysOffset;
    const auto surface = AddressOf(texels);
    const auto descriptor = RoundedExtentDescriptor(texels, keys, wide ? Format16161616Float : Format8888Unorm, wide ? WideHeight : Side);
    const auto resource = AgcDriver::Graphics::DecodeTextureResource(descriptor);
    const auto keyCount = AgcDriver::Graphics::DccKeyCount(resource, SurfaceBytes);
    const auto context = device.graphicsContext();
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Require(keyCount > KeyBytes, "rounded extent clear proof: the pipe-aligned DCC extent is not longer than one key per 256 guest bytes");
    Require(resource.dccPipeAligned && keyCount <= 4096 && KeysOffset + keyCount <= BlockBytes, "rounded extent clear proof: the pipe-aligned key extent is out of range");
    Require(AgcDriver::GuestMemory::Watched(AddressOf(keys), KeyBytes), "rounded extent clear proof: the keys are not write-watched");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::memset(texels, 0x55, SurfaceBytes);
    std::memset(keys, 0x00, keyCount);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto image = AgcDriver::Graphics::CachedStorageSurface(context, resource);
    Require(image->Descriptor().dccAddress == AddressOf(keys) && image->UploadedKeys() == DccKeys::Clear0000 && image->KeyProof().generation != 0, "rounded extent clear proof: the image was not cleared from its proved 0000 keys");
    const auto layout = AgcDriver::Graphics::DccKeyLayout::Find(resource, SurfaceBytes);
    Require(layout.has_value() && layout->KeyCount() == keyCount, "rounded extent clear proof: the surface has no key layout over its extent");
    std::vector<std::uint8_t> expectedKeys(keyCount, NotClear);
    layout->ForEachTile([&](std::uint64_t, std::size_t key) { expectedKeys[key] = Rewritten; });
    Require(Count(expectedKeys.data(), keyCount, Rewritten) == KeyBytes, "rounded extent clear proof: the surface does not take one key per 256 guest bytes of its extent");
    std::memcpy(keys, expectedKeys.data(), keyCount);
    Require(AgcDriver::GuestMemory::CpuWroteSince(AddressOf(keys), KeyBytes, image->KeyProof().generation), "rounded extent clear proof: the CPU clear rewrite was not watched");
    auto clearProof = image->KeyProof();
    Require(AgcDriver::Graphics::ProvedClearKeys(resource, SurfaceBytes, clearProof) == DccKeys::Clear1111, "rounded extent clear proof: the new clear code was not proved");
    image->MarkDirty();
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test rounded extent clear proof");
    device.WaitIdle();
    Require(std::memcmp(keys, expectedKeys.data(), keyCount) == 0, "rounded extent clear proof: the first write changed the CPU-written clear or the unused keys between its keys");
    std::memset(keys, 0x00, keyCount);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    static_cast<void>(image->Refresh());
    Require(image->UploadedKeys() == DccKeys::Clear0000 && image->KeyProof().generation != 0, "rounded extent clear proof: the refresh did not re-establish the 0000 clear proof");
    std::memset(keys, NotClear, keyCount);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(AgcDriver::GuestMemory::CpuWroteSince(AddressOf(keys), KeyBytes, image->KeyProof().generation), "rounded extent clear proof: the CPU non-clear rewrite was not watched");
    AgcDriver::Graphics::DccKeyProof mixedProof{};
    const auto mixedProved = AgcDriver::Graphics::ProvedClearKeys(resource, SurfaceBytes, mixedProof);
    Require(!AgcDriver::Graphics::IsDccClear(mixedProved), "rounded extent clear proof: a non-clear key was proved as a clear");
    image->MarkDirty();
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test rounded extent non-clear keys");
    device.WaitIdle();
    Require(Count(keys, keyCount, 0xff) == keyCount, "rounded extent clear proof: a non-clear key did not store the full rounded key extent uncompressed");
    std::puts("rounded extent clear proof: a CPU-written clear survives the first write and a non-clear key still stores the full key extent");
    return 0;
}

void RunSingleKeys(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    auto* texels = block;
    auto* keys = block + KeysOffset;
    const auto surface = AddressOf(texels);
    std::vector<std::uint32_t> original(SurfaceBytes / 4);
    for (std::size_t index = 0; index < original.size(); ++index) original[index] = 0x01000000u + static_cast<std::uint32_t>(index);
    std::memcpy(texels, original.data(), SurfaceBytes);
    std::memset(keys, 0x10, KeyBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto texture = TextureDescriptor(texels, keys);
    std::vector<std::uint32_t> writeData(16, 0u);
    std::copy(texture.begin(), texture.end(), writeData.begin() + 4);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Dispatch(device, WriteCode, writeData);
    const auto image = StorageTexture::FindPending(surface, SurfaceBytes);
    Require(image != nullptr && image->UploadedKeys() == DccKeys::Uncompressed, "comp-to-single keys: the first write did not store the keys uncompressed");
    RequireKeys(keys, 0xff, "comp-to-single keys: the keys after the first write");
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test comp-to-single keys");
    device.WaitIdle();
    const AgcDriver::Graphics::ColorTargetLayout layout(Side, Side, AgcDriver::Graphics::ColorTileMode::RenderTarget, 4);
    std::size_t wrong = 0;
    for (std::uint32_t y = 0; y < Side; ++y) {
        for (std::uint32_t x = 0; x < Side; ++x) {
            const auto offset = layout.Offset(x, y);
            std::uint32_t texel = 0;
            std::memcpy(&texel, texels + offset, 4);
            const auto expected = y == 0 && x < Threads ? 0xffffffffu : original[offset / 256 * 64];
            if (texel != expected) ++wrong;
        }
    }
    char message[256];
    std::snprintf(message, sizeof(message), "comp-to-single keys: %zu of %u written-back texels are neither the kernel's write nor the first texel of their 256-byte block", wrong, Side * Side);
    Require(wrong == 0, message);
}

void RunPartlyClearedFirstWrite(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    constexpr std::size_t ExtentKeys = 4096;
    constexpr std::array<std::uint8_t, 4> Codes{0xff, 0x00, 0xc0, 0xff};
    auto* texels = block;
    auto* keys = block + KeysOffset;
    const auto surface = AddressOf(texels);
    const auto keyOf = [](std::uint32_t x, std::uint32_t y) {
        const auto bit = [](std::uint32_t value, std::uint32_t index) { return value >> index & 1u; };
        return bit(x, 3) | bit(y, 4) << 1u | bit(x, 6) << 2u | bit(y, 6) << 3u | (bit(x, 3) ^ bit(y, 3)) << 8u | (bit(x, 4) ^ bit(y, 4)) << 9u | (bit(x, 6) ^ bit(y, 5)) << 10u | (bit(x, 5) ^ bit(y, 6)) << 11u;
    };
    std::vector<std::uint32_t> original(SurfaceBytes / 4);
    for (std::size_t index = 0; index < original.size(); ++index) original[index] = 0x01000000u + static_cast<std::uint32_t>(index);
    std::memcpy(texels, original.data(), SurfaceBytes);
    std::memset(keys, 0x5a, ExtentKeys);
    for (std::uint32_t y = 0; y < Side; y += 8) {
        for (std::uint32_t x = 0; x < Side; x += 8) keys[keyOf(x, y)] = Codes[keyOf(x, y) % 4u];
    }
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto texture = RoundedExtentDescriptor(texels, keys, Format8888Unorm, Side);
    std::vector<std::uint32_t> writeData(16, 0u);
    std::copy(texture.begin(), texture.end(), writeData.begin() + 4);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Require(AgcDriver::Graphics::IsDccPartlyCleared(AgcDriver::Graphics::TextureClearKeys(AgcDriver::Graphics::DecodeTextureResource(texture), SurfaceBytes)), "partly cleared keys: the surface does not read as partly cleared");
    Dispatch(device, WriteCode, writeData);
    const auto image = StorageTexture::FindPending(surface, SurfaceBytes);
    Require(image != nullptr && image->UploadedKeys() == DccKeys::Uncompressed, "partly cleared keys: the first write did not store the keys uncompressed");
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test partly cleared keys");
    device.WaitIdle();
    Require(Count(keys, ExtentKeys, 0xff) == ExtentKeys, "partly cleared keys: the first write left keys of the extent as they were");
    const AgcDriver::Graphics::ColorTargetLayout layout(Side, Side, AgcDriver::Graphics::ColorTileMode::RenderTarget, 4);
    std::size_t wrong = 0;
    for (std::uint32_t y = 0; y < Side; ++y) {
        for (std::uint32_t x = 0; x < Side; ++x) {
            const auto offset = layout.Offset(x, y);
            std::uint32_t texel = 0;
            std::memcpy(&texel, texels + offset, 4);
            const auto code = Codes[keyOf(x, y) % 4u];
            const auto expected = y == 0 && x < Threads ? 0xffffffffu : code == 0xff ? original[offset / 4] : code == 0x00 ? 0u : 0xffffffffu;
            if (texel != expected) ++wrong;
        }
    }
    Require(wrong == 0, "partly cleared keys: " + std::to_string(wrong) + " written-back texels are neither the kernel's write, their block's clear nor their stored bytes");
}

void RunUniformSingleClear(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    using AgcDriver::Graphics::RuntimeSwitch;
    namespace RuntimeSwitches = AgcDriver::Graphics::RuntimeSwitches;
    struct Restore {
        bool set;
        ~Restore() { RuntimeSwitches::Assign(RuntimeSwitch::NoGpuSingleKeys, set); }
    } restore{RuntimeSwitches::Set(RuntimeSwitch::NoGpuSingleKeys)};
    RuntimeSwitches::Assign(RuntimeSwitch::NoGpuSingleKeys, true);
    auto* texels = block;
    auto* keys = block + KeysOffset;
    const auto surface = AddressOf(texels);
    const std::uint32_t color = 0x11223344u;
    std::memset(texels, 0x55, SurfaceBytes);
    for (std::size_t offset = 0; offset < SurfaceBytes; offset += 256) std::memcpy(texels + offset, &color, 4);
    std::memset(keys, 0x10, KeyBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto texture = TextureDescriptor(texels, keys);
    std::vector<std::uint32_t> writeData(16, 0u);
    std::copy(texture.begin(), texture.end(), writeData.begin() + 4);
    const auto uploads = AgcDriver::Graphics::ThreadLookupOutcomes().counts;
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Dispatch(device, WriteCode, writeData);
    const auto image = StorageTexture::FindPending(surface, SurfaceBytes);
    Require(image != nullptr && image->UploadedKeys() == DccKeys::Uncompressed, "uniform single-key clear: the first write did not store the keys uncompressed");
    const auto& uploaded = AgcDriver::Graphics::ThreadLookupOutcomes().counts;
    Require(uploaded[LookupOutcomes::UploadClear] == uploads[LookupOutcomes::UploadClear] + 1 && uploaded[LookupOutcomes::UploadCpu] == uploads[LookupOutcomes::UploadCpu], "uniform single-key clear: the first write read the surface and uploaded it instead of clearing it on the GPU");
    const bool stillWatched = AgcDriver::GuestMemory::Watched(surface, SurfaceBytes);
    Require(image->GuestSnapshotValid() == !stillWatched, stillWatched ? "uniform single-key clear: the upload of write-watched memory kept a guest snapshot, so the surface was read rather than cleared" : "uniform single-key clear: the upload of untracked memory kept no guest bytes to compare");
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test uniform single-key clear");
    device.WaitIdle();
    RequireKeys(keys, 0xff, "uniform single-key clear: the keys after the write-back");
    const AgcDriver::Graphics::ColorTargetLayout layout(Side, Side, AgcDriver::Graphics::ColorTileMode::RenderTarget, 4);
    std::size_t wrong = 0;
    for (std::uint32_t y = 0; y < Side; ++y) {
        for (std::uint32_t x = 0; x < Side; ++x) {
            const auto offset = layout.Offset(x, y);
            std::uint32_t texel = 0;
            std::memcpy(&texel, texels + offset, 4);
            const auto expected = y == 0 && x < Threads ? 0xffffffffu : color;
            if (texel != expected) ++wrong;
        }
    }
    char message[256];
    std::snprintf(message, sizeof(message), "uniform single-key clear: %zu of %u written-back texels are neither the kernel's write nor the proved clear color 0x%08x", wrong, Side * Side, color);
    Require(wrong == 0, message);
}

void RunUniformFillClear(AgcDriver::VulkanDevice& device, std::uint8_t* block, bool uniform, bool residentFixture = false) {
    auto* texels = block;
    const auto surface = AddressOf(texels);
    const std::uint32_t color = 0x11223344u;
    const std::uint32_t other = 0x55667788u;
    for (std::size_t offset = 0; offset < SurfaceBytes; offset += 4) std::memcpy(texels + offset, &color, 4);
    if (!uniform) std::memcpy(texels + SurfaceBytes - 4, &other, 4);
    const bool imported = AgcDriver::Graphics::HostImportFor(device.graphicsContext(), surface, SurfaceBytes) != nullptr;
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto texture = TextureDescriptor(texels, nullptr);
    std::vector<std::uint32_t> writeData(16, 0u);
    std::copy(texture.begin(), texture.end(), writeData.begin() + 4);
    const auto uploads = AgcDriver::Graphics::ThreadLookupOutcomes().counts;
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Dispatch(device, WriteCode, writeData);
    const auto image = StorageTexture::FindPending(surface, SurfaceBytes);
    const std::string what = uniform ? "uniform fill" : "fill with one other texel";
    Require(image != nullptr, what + ": the write left no pending storage image");
    const auto& uploaded = AgcDriver::Graphics::ThreadLookupOutcomes().counts;
#ifdef _WIN32
    const bool mappedOnce = GuestArena::GuestArenaMappedOnce_nid_no_patch(static_cast<std::uintptr_t>(surface), SurfaceBytes);
#else
    const bool mappedOnce = false;
#endif
    Require(mappedOnce || !residentFixture, what + ": the resident fixture is not guest memory with a single mapping");
    Require(imported || !residentFixture, what + ": the resident fixture has no host import");
    const bool clearable = uniform && mappedOnce && imported;
    const bool cleared = uploaded[LookupOutcomes::UploadClear] == uploads[LookupOutcomes::UploadClear] + 1;
    Require(cleared == clearable, clearable ? what + ": the first write read the surface and uploaded it instead of clearing it on the GPU" : what + ": the surface was cleared on the GPU although it is not uniform guest memory with a single mapping");
    const auto fromMemory = [](const auto& counts) { return counts[LookupOutcomes::UploadDirect] + counts[LookupOutcomes::UploadCpu]; };
    Require(clearable || fromMemory(uploaded) == fromMemory(uploads) + 1, what + ": the first write did not upload the surface from guest memory");
    std::printf("%s: %s guest memory, %s\n", what.c_str(), mappedOnce ? "singly mapped" : "not singly mapped", cleared ? "cleared on the GPU" : "uploaded");
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test uniform fill");
    device.WaitIdle();
    const AgcDriver::Graphics::ColorTargetLayout layout(Side, Side, AgcDriver::Graphics::ColorTileMode::RenderTarget, 4);
    std::size_t wrong = 0;
    for (std::uint32_t y = 0; y < Side; ++y) {
        for (std::uint32_t x = 0; x < Side; ++x) {
            const auto offset = layout.Offset(x, y);
            std::uint32_t texel = 0;
            std::memcpy(&texel, texels + offset, 4);
            const auto expected = y == 0 && x < Threads ? 0xffffffffu : !uniform && offset == SurfaceBytes - 4 ? other : color;
            if (texel != expected) ++wrong;
        }
    }
    char message[256];
    std::snprintf(message, sizeof(message), "%s: %zu of %u written-back texels are neither the kernel's write nor the filled texel", what.c_str(), wrong, Side * Side);
    Require(wrong == 0, message);
}

void RunGpuSingleKeys(AgcDriver::VulkanDevice& device, std::uint8_t* block, bool uniform, bool gpu) {
    using AgcDriver::Graphics::RuntimeSwitch;
    namespace RuntimeSwitches = AgcDriver::Graphics::RuntimeSwitches;
    auto* texels = block;
    auto* keys = block + KeysOffset;
    const auto surface = AddressOf(texels);
    std::vector<std::uint32_t> original(SurfaceBytes / 4, 0x55555555u);
    for (std::size_t index = 0; index < original.size(); index += 64) original[index] = uniform ? 0x11223344u : 0x01000000u + static_cast<std::uint32_t>(index);
    std::memcpy(texels, original.data(), SurfaceBytes);
    std::memset(keys, 0x10, KeyBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto texture = TextureDescriptor(texels, keys);
    std::vector<std::uint32_t> writeData(16, 0u);
    std::copy(texture.begin(), texture.end(), writeData.begin() + 4);
    struct Restore {
        bool set;
        ~Restore() { RuntimeSwitches::Assign(RuntimeSwitch::NoGpuSingleKeys, set); }
    } restore{RuntimeSwitches::Set(RuntimeSwitch::NoGpuSingleKeys)};
    RuntimeSwitches::Assign(RuntimeSwitch::NoGpuSingleKeys, !gpu);
    std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
    const bool imported = AgcDriver::Graphics::HostImportFor(device.graphicsContext(), surface, SurfaceBytes) != nullptr && AgcDriver::GuestMemory::Watched(surface, SurfaceBytes);
    const auto uploads = AgcDriver::Graphics::ThreadLookupOutcomes().counts;
    Dispatch(device, WriteCode, writeData);
    const auto image = StorageTexture::FindPending(surface, SurfaceBytes);
    Require(image != nullptr && image->UploadedKeys() == DccKeys::Uncompressed, "comp-to-single keys expanded on the GPU: the first write did not store the keys uncompressed");
    RequireKeys(keys, 0xff, "comp-to-single keys expanded on the GPU: the keys after the first write");
    const auto& uploaded = AgcDriver::Graphics::ThreadLookupOutcomes().counts;
    const auto added = [&](LookupOutcomes::Kind kind) { return uploaded[kind] - uploads[kind]; };
    char outcome[256];
    std::snprintf(outcome, sizeof(outcome), "comp-to-single keys (%s, switch %s, %s): the first write uploaded %llu direct, %llu cleared and %llu read on the CPU", uniform ? "uniform" : "per block", gpu ? "on" : "off", imported ? "imported and watched" : "not imported or not watched", static_cast<unsigned long long>(added(LookupOutcomes::UploadDirect)), static_cast<unsigned long long>(added(LookupOutcomes::UploadClear)), static_cast<unsigned long long>(added(LookupOutcomes::UploadCpu)));
    if (gpu && imported && !uniform) Require(added(LookupOutcomes::UploadDirect) == 1 && added(LookupOutcomes::UploadClear) == 0 && added(LookupOutcomes::UploadCpu) == 0, outcome);
    else if (uniform) Require(added(LookupOutcomes::UploadClear) == 1 && added(LookupOutcomes::UploadCpu) == 0, outcome);
    else Require(added(LookupOutcomes::UploadCpu) == 1 && added(LookupOutcomes::UploadClear) == 0, outcome);
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test comp-to-single keys expanded on the GPU");
    device.WaitIdle();
    const AgcDriver::Graphics::ColorTargetLayout layout(Side, Side, AgcDriver::Graphics::ColorTileMode::RenderTarget, 4);
    std::size_t wrong = 0;
    for (std::uint32_t y = 0; y < Side; ++y) {
        for (std::uint32_t x = 0; x < Side; ++x) {
            const auto offset = layout.Offset(x, y);
            std::uint32_t texel = 0;
            std::memcpy(&texel, texels + offset, 4);
            const auto expected = y == 0 && x < Threads ? 0xffffffffu : original[offset / 256 * 64];
            if (texel != expected) ++wrong;
        }
    }
    char message[320];
    std::snprintf(message, sizeof(message), "comp-to-single keys (%s, switch %s): %zu of %u written-back texels are neither the kernel's write nor the first texel of their 256-byte block", uniform ? "uniform" : "per block", gpu ? "on" : "off", wrong, Side * Side);
    Require(wrong == 0, message);
}

void RunGpuSingleKeysBehindWriter(AgcDriver::VulkanDevice& device, std::uint8_t* block, bool submitted) {
    constexpr std::size_t CopyBytes = 256;
    constexpr std::array<std::size_t, 2> WrittenBlocks{5, 200};
    auto* texels = block;
    auto* keys = block + KeysOffset;
    auto* source = block + CopiedKeysOffset;
    const auto surface = AddressOf(texels);
    std::vector<std::uint32_t> original(SurfaceBytes / 4, 0x11223344u);
    std::memcpy(texels, original.data(), SurfaceBytes);
    std::memset(keys, 0x10, KeyBytes);
    for (std::uint32_t index = 0; index < CopyBytes / 4; ++index) {
        const auto value = 0xa0000000u + index;
        std::memcpy(source + index * 4, &value, 4);
    }
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto texture = TextureDescriptor(texels, keys);
    std::vector<std::uint32_t> writeData(16, 0u);
    std::copy(texture.begin(), texture.end(), writeData.begin() + 4);
    std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
    Require(AgcDriver::Graphics::HostImportFor(device.graphicsContext(), surface, SurfaceBytes) != nullptr, "comp-to-single keys behind a GPU writer: the surface is not imported");
    if (!AgcDriver::GuestMemory::Watched(surface, SurfaceBytes)) {
        std::puts("host imports are compared, not watched: comp-to-single keys behind a GPU writer are not tested");
        return;
    }
    device.WaitIdle();
    for (const auto written : WrittenBlocks) {
        std::vector<std::uint32_t> copyData(16, 0u);
        const auto from = BufferDescriptor(source, CopyBytes);
        const auto to = BufferDescriptor(texels + written * CopyBytes, CopyBytes);
        std::copy(from.begin(), from.end(), copyData.begin());
        std::copy(to.begin(), to.end(), copyData.begin() + 4);
        Dispatch(device, CopyKeysCode, copyData, false);
    }
    auto* recorder = AgcDriver::Graphics::Recorder::Active();
    Require(recorder != nullptr, "comp-to-single keys behind a GPU writer: no active recorder");
    if (submitted) recorder->Submit();
    const bool pendingBefore = recorder->PendingWriteOverlaps(surface, SurfaceBytes);
    Require(pendingBefore || submitted, "comp-to-single keys behind a GPU writer: the writer is not pending before the upload");
    const auto waits = AgcDriver::Graphics::Recorder::ThreadHookWaits();
    const auto uploads = AgcDriver::Graphics::ThreadLookupOutcomes().counts;
    Dispatch(device, WriteCode, writeData, false);
    const auto waited = AgcDriver::Graphics::Recorder::ThreadHookWaits() - waits;
    const auto& uploaded = AgcDriver::Graphics::ThreadLookupOutcomes().counts;
    const auto added = [&](LookupOutcomes::Kind kind) { return uploaded[kind] - uploads[kind]; };
    char outcome[320];
    std::snprintf(outcome, sizeof(outcome), "comp-to-single keys behind a GPU writer (%s batch): %llu hook waits, %llu direct, %llu cleared and %llu CPU uploads", submitted ? "submitted" : "open", static_cast<unsigned long long>(waited), static_cast<unsigned long long>(added(LookupOutcomes::UploadDirect)), static_cast<unsigned long long>(added(LookupOutcomes::UploadClear)), static_cast<unsigned long long>(added(LookupOutcomes::UploadCpu)));
    Require(waited == 0 && added(LookupOutcomes::UploadDirect) == 1 && added(LookupOutcomes::UploadClear) == 0 && added(LookupOutcomes::UploadCpu) == 0, outcome);
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test comp-to-single keys behind a GPU writer");
    device.WaitIdle();
    const AgcDriver::Graphics::ColorTargetLayout layout(Side, Side, AgcDriver::Graphics::ColorTileMode::RenderTarget, 4);
    std::size_t wrong = 0;
    for (std::uint32_t y = 0; y < Side; ++y) {
        for (std::uint32_t x = 0; x < Side; ++x) {
            const auto offset = layout.Offset(x, y);
            std::uint32_t texel = 0;
            std::memcpy(&texel, texels + offset, 4);
            const auto written = std::find(WrittenBlocks.begin(), WrittenBlocks.end(), offset / CopyBytes) != WrittenBlocks.end();
            const auto expected = y == 0 && x < Threads ? 0xffffffffu : written ? 0xa0000000u : 0x11223344u;
            if (texel != expected) ++wrong;
        }
    }
    char message[320];
    std::snprintf(message, sizeof(message), "comp-to-single keys behind a GPU writer (%s batch): %zu of %u written-back texels are wrong", submitted ? "submitted" : "open", wrong, Side * Side);
    Require(wrong == 0, message);
}

enum class SingleKeyPending {
    Writer,
    UnitShadow,
};

struct SingleKeyShape {
    std::uint32_t format;
    std::uint32_t elementBytes;
    std::uint32_t levels;
    SingleKeyPending pending;
};

constexpr std::size_t ShapeBlockBytes = 8 * 65536;
constexpr std::size_t ShapeKeysOffset = 5 * 65536;
constexpr std::size_t ShapeSourceOffset = 6 * 65536;

std::vector<std::uint8_t> RunSingleKeyShape(AgcDriver::VulkanDevice& device, std::uint8_t* block, const SingleKeyShape& shape, bool gpu) {
    using AgcDriver::Graphics::RuntimeSwitch;
    namespace RuntimeSwitches = AgcDriver::Graphics::RuntimeSwitches;
    constexpr std::size_t CopyBytes = 256;
    constexpr std::size_t UnitBytes = 65536;
    constexpr std::array<std::size_t, 2> WrittenBlocks{5, 200};
    const bool shadowed = shape.pending == SingleKeyPending::UnitShadow;
    char name[160];
    std::snprintf(name, sizeof(name), "comp-to-single keys, %u-byte elements, %u mips, %s, switch %s", shape.elementBytes, shape.levels, shadowed ? "unit shadow pending" : "GPU writer pending", gpu ? "on" : "off");
    const std::string what = name;
    auto* texels = block;
    auto* keys = block + ShapeKeysOffset;
    auto* source = block + ShapeSourceOffset;
    const auto surface = AddressOf(texels);
    auto texture = TextureDescriptor(texels, keys, shape.format);
    texture[3] |= (shape.levels - 1u) << 16u;
    texture[5] |= (shape.levels - 1u) << 4u;
    const auto geometry = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(texture));
    const auto bytes = static_cast<std::size_t>(geometry.layerBytes);
    Require(geometry.mips.size() == shape.levels && bytes >= UnitBytes && bytes <= ShapeKeysOffset, what + ": the surface does not fit the test block");
    std::vector<std::uint8_t> truth(bytes);
    for (std::size_t index = 0; index < bytes; ++index) truth[index] = static_cast<std::uint8_t>(index * 131u + (index >> 8u) * 29u + 7u);
    std::memcpy(texels, truth.data(), bytes);
    if (shadowed) std::memset(texels, 0x33, UnitBytes);
    std::memset(keys, 0x10, bytes / 256);
    for (std::size_t index = 0; index < CopyBytes; ++index) source[index] = static_cast<std::uint8_t>(0xc1u + index * 7u);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    std::vector<std::uint32_t> writeData(16, 0u);
    std::copy(texture.begin(), texture.end(), writeData.begin() + 4);
    struct Restore {
        bool set;
        ~Restore() { RuntimeSwitches::Assign(RuntimeSwitch::NoGpuSingleKeys, set); }
    } restore{RuntimeSwitches::Set(RuntimeSwitch::NoGpuSingleKeys)};
    RuntimeSwitches::Assign(RuntimeSwitch::NoGpuSingleKeys, !gpu);
    std::lock_guard gpuLock(AgcDriver::GuestMemory::GpuMutex());
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto* import = AgcDriver::Graphics::HostImportFor(context, surface, bytes);
    Require(import != nullptr, what + ": the surface is not imported");
    if (!AgcDriver::GuestMemory::Watched(surface, bytes)) {
        std::puts(("host imports are compared, not watched: " + what + " is not tested").c_str());
        return {};
    }
    device.WaitIdle();
    if (shadowed) {
        using namespace AgcDriver::Graphics;
        auto* recorder = Recorder::Active();
        Require(recorder != nullptr, what + ": no active recorder");
        AgcDriver::GuestMemory::CollectWritesUncached(surface, UnitBytes);
        const auto destination = ShadowDestinationFor(context, *import, surface, surface + UnitBytes);
        Require(destination.has_value(), what + ": no unit shadow for the surface");
        const auto commands = recorder->Commands();
        recorder->Keep(destination->slab);
        context.Function<PFN_vkCmdUpdateBuffer>("vkCmdUpdateBuffer")(commands, destination->buffer, destination->offset, UnitBytes, truth.data());
        RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        recorder->MarkCovered(VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        const ShadowedRange range{surface, surface + UnitBytes, destination->slab};
        MarkShadowed(*import, std::span(&range, 1), AgcDriver::GuestMemory::TrackerGeneration());
        recorder->Sync();
        Require(AnyShadowedOverlaps(surface, bytes) && !recorder->PendingWriteOverlaps(surface, bytes), what + ": the unit shadow is not the only pending result");
    } else {
        for (const auto written : WrittenBlocks) {
            std::vector<std::uint32_t> copyData(16, 0u);
            const auto from = BufferDescriptor(source, CopyBytes);
            const auto to = BufferDescriptor(texels + written * CopyBytes, CopyBytes);
            std::copy(from.begin(), from.end(), copyData.begin());
            std::copy(to.begin(), to.end(), copyData.begin() + 4);
            Dispatch(device, CopyKeysCode, copyData, false);
            std::memcpy(truth.data() + written * CopyBytes, source, CopyBytes);
        }
        auto* recorder = AgcDriver::Graphics::Recorder::Active();
        Require(recorder != nullptr && recorder->PendingWriteOverlaps(surface, bytes), what + ": the writer is not pending before the upload");
    }
    const auto waits = AgcDriver::Graphics::Recorder::ThreadHookWaits();
    const auto uploads = AgcDriver::Graphics::ThreadLookupOutcomes().counts;
    Dispatch(device, WriteCode, writeData, false);
    const auto waited = AgcDriver::Graphics::Recorder::ThreadHookWaits() - waits;
    const auto& uploaded = AgcDriver::Graphics::ThreadLookupOutcomes().counts;
    const auto added = [&](LookupOutcomes::Kind kind) { return uploaded[kind] - uploads[kind]; };
    char outcome[320];
    std::snprintf(outcome, sizeof(outcome), "%s: %llu hook waits, %llu direct, %llu cleared and %llu CPU uploads", name, static_cast<unsigned long long>(waited), static_cast<unsigned long long>(added(LookupOutcomes::UploadDirect)), static_cast<unsigned long long>(added(LookupOutcomes::UploadClear)), static_cast<unsigned long long>(added(LookupOutcomes::UploadCpu)));
    std::puts(outcome);
    if (gpu) Require(waited == 0 && added(LookupOutcomes::UploadDirect) == 1 && added(LookupOutcomes::UploadClear) == 0 && added(LookupOutcomes::UploadCpu) == 0, outcome);
    else Require(added(LookupOutcomes::UploadDirect) == 0 && added(LookupOutcomes::UploadClear) == 0 && added(LookupOutcomes::UploadCpu) == 1, outcome);
    StorageTexture::FlushPending(surface, bytes, nullptr, "test comp-to-single keys element sizes");
    device.WaitIdle();
    const std::vector<std::uint8_t> result(texels, texels + bytes);
    const AgcDriver::Graphics::ColorTargetLayout layout(Side, Side, AgcDriver::Graphics::ColorTileMode::RenderTarget, shape.elementBytes);
    const auto mipOffset = static_cast<std::size_t>(geometry.mips[0].tiledOffset);
    std::size_t wrong = 0;
    for (std::uint32_t y = 0; y < Side; ++y) {
        for (std::uint32_t x = 0; x < Side; ++x) {
            if (y == 0 && x < Threads) continue;
            const auto offset = mipOffset + layout.Offset(x, y);
            if (std::memcmp(result.data() + offset, truth.data() + offset / 256 * 256, shape.elementBytes) != 0) ++wrong;
        }
    }
    char message[320];
    std::snprintf(message, sizeof(message), "%s: %zu texels of mip 0 are not the first element of their 256-byte block", name, wrong);
    Require(wrong == 0, message);
    if (shape.levels > 1) {
        const auto mipEnd = mipOffset + static_cast<std::size_t>(geometry.mips[0].tiledSize);
        std::size_t changed = 0;
        for (std::size_t index = 0; index < bytes; ++index) changed += (index < mipOffset || index >= mipEnd) && result[index] != truth[index];
        Require(changed != 0, what + ": no byte of the smaller mips was expanded");
    }
    return result;
}

void RunSingleKeysUnalignedPitch(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    constexpr std::uint32_t Width = 32;
    constexpr std::uint32_t Pitch = 37;
    constexpr std::size_t Bytes = std::size_t{Pitch} * Width * 4;
    auto* texels = block;
    auto* keys = block + KeysOffset;
    const auto surface = AddressOf(texels);
    for (std::uint32_t index = 0; index < Bytes / 4; ++index) std::memcpy(texels + index * 4, &index, 4);
    std::memset(keys, 0x10, KeyBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    auto resource = AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(texels, keys));
    resource.tileMode = AgcDriver::Graphics::TextureTileMode::kLinear;
    resource.width = Width;
    resource.height = Width;
    resource.linearPitch = Pitch;
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    Require(AgcDriver::Graphics::HostImportFor(context, surface, Bytes) != nullptr, "comp-to-single keys over an unaligned row pitch: the surface is not imported");
    if (!AgcDriver::GuestMemory::Watched(surface, Bytes)) {
        std::puts("host imports are compared, not watched: comp-to-single keys over an unaligned row pitch are not tested");
        return;
    }
    const auto uploads = AgcDriver::Graphics::ThreadLookupOutcomes().counts;
    const auto image = AgcDriver::Graphics::CachedStorageSurface(context, resource);
    Require(image != nullptr && image->GuestBytes() == Bytes, "comp-to-single keys over an unaligned row pitch: the surface has no storage image of the expected size");
    const auto& uploaded = AgcDriver::Graphics::ThreadLookupOutcomes().counts;
    Require(uploaded[LookupOutcomes::UploadDirect] == uploads[LookupOutcomes::UploadDirect] && uploaded[LookupOutcomes::UploadCpu] == uploads[LookupOutcomes::UploadCpu] + 1, "comp-to-single keys over an unaligned row pitch: the surface was not expanded on the CPU");
    device.WaitIdle();
}

void RunSingleKeysOversizedMip(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    constexpr std::size_t CopyBytes = 256;
    constexpr std::size_t WrittenBlock = 5;
    constexpr std::uint32_t Range = 16384;
    auto* texels = block;
    auto* keys = block + KeysOffset;
    auto* source = block + CopiedKeysOffset;
    const auto surface = AddressOf(texels);
    std::memset(texels, 0xff, SurfaceBytes);
    std::memset(texels + WrittenBlock * CopyBytes, 0x33, CopyBytes);
    std::memset(source, 0xff, CopyBytes);
    std::memset(keys, 0x10, KeyBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    auto resource = AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(texels, keys));
    resource.tileMode = AgcDriver::Graphics::TextureTileMode::kGcnThin1D;
    resource.gcnPitch = Side;
    const auto geometry = AgcDriver::Graphics::DescribeSurface(resource);
    Require(geometry.guestBytes == SurfaceBytes && geometry.mips.front().tiledSize > Range, "comp-to-single keys over an oversized GCN mip: unexpected surface layout");
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    Require(AgcDriver::Graphics::HostImportFor(context, surface, SurfaceBytes) != nullptr, "comp-to-single keys over an oversized GCN mip: the surface is not imported");
    if (!AgcDriver::GuestMemory::Watched(surface, SurfaceBytes)) {
        std::puts("host imports are compared, not watched: comp-to-single keys over an oversized GCN mip are not tested");
        return;
    }
    context.limits.maxStorageBufferRange = Range;
    AgcDriver::Graphics::TextureDetiler detiler(context);
    device.WaitIdle();
    std::vector<std::uint32_t> copyData(16, 0u);
    const auto from = BufferDescriptor(source, CopyBytes);
    const auto to = BufferDescriptor(texels + WrittenBlock * CopyBytes, CopyBytes);
    std::copy(from.begin(), from.end(), copyData.begin());
    std::copy(to.begin(), to.end(), copyData.begin() + 4);
    Dispatch(device, CopyKeysCode, copyData, false);
    auto* recorder = AgcDriver::Graphics::Recorder::Active();
    Require(recorder != nullptr && recorder->PendingWriteOverlaps(surface, SurfaceBytes), "comp-to-single keys over an oversized GCN mip: the writer is not pending before the upload");
    const auto uploads = AgcDriver::Graphics::ThreadLookupOutcomes().counts;
    const auto image = StorageTexture::Create(context, detiler, resource, 0);
    const auto& uploaded = AgcDriver::Graphics::ThreadLookupOutcomes().counts;
    Require(uploaded[LookupOutcomes::UploadDirect] == uploads[LookupOutcomes::UploadDirect] && uploaded[LookupOutcomes::UploadCpu] == uploads[LookupOutcomes::UploadCpu] && uploaded[LookupOutcomes::UploadClear] == uploads[LookupOutcomes::UploadClear] + 1, "comp-to-single keys over an oversized GCN mip: the uniform surface was not fast-cleared");
    device.WaitIdle();
}

void RunSingleKeysOversizedSplittableMip(AgcDriver::VulkanDevice& device, std::uint8_t* block, SingleKeyPending pending) {
    constexpr std::size_t CopyBytes = 256;
    constexpr std::size_t UnitBytes = 65536;
    constexpr std::size_t Bytes = 2 * UnitBytes;
    constexpr std::size_t WrittenBlock = 5;
    constexpr std::uint32_t Range = 96 * 1024;
    const bool shadowed = pending == SingleKeyPending::UnitShadow;
    const std::string what = std::string("comp-to-single keys over an oversized splittable mip, ") + (shadowed ? "unit shadow pending" : "GPU writer pending");
    auto* texels = block;
    auto* keys = block + ShapeKeysOffset;
    auto* source = block + ShapeSourceOffset;
    const auto surface = AddressOf(texels);
    std::memset(texels, 0xff, Bytes);
    if (shadowed) std::memset(texels, 0x33, UnitBytes);
    else std::memset(texels + WrittenBlock * CopyBytes, 0x33, CopyBytes);
    std::memset(source, 0xff, CopyBytes);
    std::memset(keys, 0x10, Bytes / 256);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    auto resource = AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(texels, keys));
    resource.height = 2 * Side;
    const auto geometry = AgcDriver::Graphics::DescribeSurface(resource);
    Require(geometry.guestBytes == Bytes && geometry.mips.front().tiledSize > Range, what + ": unexpected surface layout");
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto deviceContext = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto* import = AgcDriver::Graphics::HostImportFor(deviceContext, surface, Bytes);
    Require(import != nullptr, what + ": the surface is not imported");
    if (!AgcDriver::GuestMemory::Watched(surface, Bytes)) {
        std::puts(("host imports are compared, not watched: " + what + " is not tested").c_str());
        return;
    }
    auto context = deviceContext;
    context.limits.maxStorageBufferRange = Range;
    AgcDriver::Graphics::TextureDetiler detiler(context);
    device.WaitIdle();
    auto* recorder = AgcDriver::Graphics::Recorder::Active();
    if (shadowed) {
        using namespace AgcDriver::Graphics;
        Require(recorder != nullptr, what + ": no active recorder");
        AgcDriver::GuestMemory::CollectWritesUncached(surface, UnitBytes);
        const auto destination = ShadowDestinationFor(deviceContext, *import, surface, surface + UnitBytes);
        Require(destination.has_value(), what + ": no unit shadow for the surface");
        const std::vector<std::uint8_t> published(UnitBytes, 0xff);
        const auto commands = recorder->Commands();
        recorder->Keep(destination->slab);
        deviceContext.Function<PFN_vkCmdUpdateBuffer>("vkCmdUpdateBuffer")(commands, destination->buffer, destination->offset, UnitBytes, published.data());
        RecordMemoryBarrier(deviceContext, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        recorder->MarkCovered(VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
        const ShadowedRange range{surface, surface + UnitBytes, destination->slab};
        MarkShadowed(*import, std::span(&range, 1), AgcDriver::GuestMemory::TrackerGeneration());
        recorder->Sync();
        Require(AnyShadowedOverlaps(surface, Bytes) && !recorder->PendingWriteOverlaps(surface, Bytes), what + ": the unit shadow is not the only pending result");
    } else {
        std::vector<std::uint32_t> copyData(16, 0u);
        const auto from = BufferDescriptor(source, CopyBytes);
        const auto to = BufferDescriptor(texels + WrittenBlock * CopyBytes, CopyBytes);
        std::copy(from.begin(), from.end(), copyData.begin());
        std::copy(to.begin(), to.end(), copyData.begin() + 4);
        Dispatch(device, CopyKeysCode, copyData, false);
        recorder = AgcDriver::Graphics::Recorder::Active();
        Require(recorder != nullptr && recorder->PendingWriteOverlaps(surface, Bytes), what + ": the writer is not pending before the upload");
    }
    const auto uploads = AgcDriver::Graphics::ThreadLookupOutcomes().counts;
    const auto image = StorageTexture::Create(context, detiler, resource, 0);
    const auto& uploaded = AgcDriver::Graphics::ThreadLookupOutcomes().counts;
    const auto added = [&](LookupOutcomes::Kind kind) { return uploaded[kind] - uploads[kind]; };
    Require(added(LookupOutcomes::UploadCpu) == 0 && added(LookupOutcomes::UploadDirect) == (shadowed ? 0u : 1u) && added(LookupOutcomes::UploadClear) == (shadowed ? 1u : 0u), what + (shadowed ? ": the uniform surface was not fast-cleared" : ": the surface was not expanded on the GPU in bands"));
    device.WaitIdle();
}

void RunSingleKeysSampled(AgcDriver::VulkanDevice& device, std::uint8_t* block, std::uint8_t* outputBlock, const char* memory) {
    auto* texels = block;
    auto* keys = block + KeysOffset;
    auto* output = reinterpret_cast<std::uint32_t*>(outputBlock);
    const bool watched = AgcDriver::GuestMemory::Watched(AddressOf(texels), SurfaceBytes);
    const AgcDriver::Graphics::ColorTargetLayout layout(Side, Side, AgcDriver::Graphics::ColorTileMode::RenderTarget, 4);
    const auto first = layout.Offset(1, 0) / 256 * 256;
    std::memset(texels, 0x00, SurfaceBytes);
    std::memset(texels + first, 0xff, 4);
    std::memset(keys, 0x10, KeyBytes);
    const auto texture = TextureDescriptor(texels, keys);
    const auto results = BufferDescriptor(output, Threads * 16u);
    std::vector<std::uint32_t> userData(24, 0u);
    std::copy(results.begin(), results.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    std::copy(PointSampler.begin(), PointSampler.end(), userData.begin() + 12);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto sample = [&](std::uint32_t expected, const char* when) {
        std::fill(output, output + Threads * 4u, 0xdeadbeefu);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        Dispatch(device, SampleSecondTexelCode, userData);
        for (std::uint32_t index = 0; index < Threads * 4u; ++index) {
            char message[256];
            std::snprintf(message, sizeof(message), "comp-to-single keys sampled %s from %s memory: component %u of thread %u is 0x%08x, expected 0x%08x", when, memory, index % 4u, index / 4u, output[index], expected);
            Require(output[index] == expected, message);
        }
    };
    sample(0x3f800000u, "before the first texel of the block changed");
    Require(!watched || AgcDriver::GuestMemory::Watched(AddressOf(texels), SurfaceBytes), "comp-to-single keys sampled from write-watched memory: the first sampling left the surface unwatched");
    std::memset(texels + first, 0x00, 4);
    sample(0u, "after the first texel of the block changed");
}

void RunSingleKeysOverPendingImage(AgcDriver::VulkanDevice& device, std::uint8_t* block, std::uint8_t* outputBlock) {
#ifndef _WIN32
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto decided = AgcDriver::Graphics::PrepareImportWatch(context);
    AgcDriver::Graphics::SetImportWatch(context, AgcDriver::Graphics::ImportWatch::Watch);
    struct Restore {
        const AgcDriver::Graphics::Context& context;
        AgcDriver::Graphics::ImportWatch decided;
        ~Restore() { AgcDriver::Graphics::SetImportWatch(context, decided); }
    } restore{context, decided};
#endif
    auto* texels = block;
    auto* keys = block + KeysOffset;
    auto* output = reinterpret_cast<std::uint32_t*>(outputBlock);
    const auto surface = AddressOf(texels);
    const AgcDriver::Graphics::ColorTargetLayout layout(Side, Side, AgcDriver::Graphics::ColorTileMode::RenderTarget, 4);
    std::memset(texels, 0x00, SurfaceBytes);
    std::memset(texels + layout.Offset(1, 0) / 256 * 256, 0xff, 4);
    std::memset(keys, 0xff, KeyBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto texture = TextureDescriptor(texels, keys);
    std::vector<std::uint32_t> writeData(16, 0u);
    std::copy(texture.begin(), texture.end(), writeData.begin() + 4);
    const auto results = BufferDescriptor(output, Threads * 16u);
    std::vector<std::uint32_t> sampleData(24, 0u);
    std::copy(results.begin(), results.end(), sampleData.begin());
    std::copy(texture.begin(), texture.end(), sampleData.begin() + 4);
    std::copy(PointSampler.begin(), PointSampler.end(), sampleData.begin() + 12);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Dispatch(device, WriteRowCode, writeData);
    const auto image = StorageTexture::FindPending(surface, SurfaceBytes);
    Require(image != nullptr && image->UploadedKeys() == DccKeys::Uncompressed, "comp-to-single keys over a pending storage image: the row write left no image pending under uncompressed keys");
    Require(AgcDriver::GuestMemory::Watched(surface, SurfaceBytes), "comp-to-single keys over a pending storage image: the image's host import left the surface unwatched");
    std::memset(keys, 0x10, KeyBytes);
    std::fill(output, output + Threads * 4u, 0xdeadbeefu);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Dispatch(device, SampleSecondTexelCode, sampleData);
    for (std::uint32_t index = 0; index < Threads * 4u; ++index) {
        char message[256];
        std::snprintf(message, sizeof(message), "comp-to-single keys stored over a pending storage image: component %u of thread %u is 0x%08x, expected 0x3f800000", index % 4u, index / 4u, output[index]);
        Require(output[index] == 0x3f800000u, message);
    }
}

void RunSampledKeysBehindKernel(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    auto* texels = block;
    auto* keys = block + KeysOffset;
    std::memset(texels, 0x55, SurfaceBytes);
    for (std::size_t i = 0; i < KeyBytes; i += 4) {
        keys[i] = 0x00;
        keys[i + 1] = 0x00;
        keys[i + 2] = 0x80;
        keys[i + 3] = 0x3f;
    }
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto texture = TextureDescriptor(texels, keys);
    const auto resource = AgcDriver::Graphics::DecodeTextureResource(texture);
    std::vector<std::uint32_t> clearData(16, 0u);
    const auto head = BufferDescriptor(keys, KeyBytes / 2);
    std::copy(head.begin(), head.end(), clearData.begin());
    std::vector<std::uint32_t> clearTailData(16, 0u);
    const auto tail = BufferDescriptor(keys + KeyBytes / 2, KeyBytes / 2);
    std::copy(tail.begin(), tail.end(), clearTailData.begin());
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Require(AgcDriver::Graphics::TextureClearKeys(resource, SurfaceBytes) == DccKeys::Uncompressed, "sampled keys behind a kernel: key bytes that are no keys were not read as stored");
    Dispatch(device, ClearKeysCode, clearData, false);
    Dispatch(device, ClearKeysCode, clearTailData, false);
    const auto read = AgcDriver::Graphics::TextureClearKeys(resource, SurfaceBytes);
    char message[256];
    std::snprintf(message, sizeof(message), "a sampled texture whose keys a recorded kernel stores 0000 over read %s before the kernel ran", AgcDriver::Graphics::DccKeysName(read));
    Require(read == DccKeys::Clear0000, message);
    device.WaitIdle();
    RequireKeys(keys, 0x00, "sampled keys behind a kernel: the keys after the kernel");
}

void RunUniformKeysBehindKernel(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    auto* texels = block;
    auto* keys = block + KeysOffset;
    std::memset(texels, 0x55, SurfaceBytes);
    std::memset(keys, 0xff, KeyBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto texture = TextureDescriptor(texels, keys);
    const auto resource = AgcDriver::Graphics::DecodeTextureResource(texture);
    std::vector<std::uint32_t> clearData(16, 0u);
    const auto head = BufferDescriptor(keys, KeyBytes / 2);
    std::copy(head.begin(), head.end(), clearData.begin());
    std::vector<std::uint32_t> clearTailData(16, 0u);
    const auto tail = BufferDescriptor(keys + KeyBytes / 2, KeyBytes / 2);
    std::copy(tail.begin(), tail.end(), clearTailData.begin());
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Require(AgcDriver::Graphics::TextureClearKeys(resource, SurfaceBytes) == DccKeys::Uncompressed, "uniform sampled keys behind a kernel: the keys before the kernel were not read uncompressed");
    Dispatch(device, ClearKeysCode, clearData, false);
    Dispatch(device, ClearKeysCode, clearTailData, false);
    const auto read = AgcDriver::Graphics::TextureClearKeys(resource, SurfaceBytes);
    char message[256];
    std::snprintf(message, sizeof(message), "a sampled texture whose uniform keys a recorded kernel stores 0000 over read %s before the kernel ran", AgcDriver::Graphics::DccKeysName(read));
    Require(read == DccKeys::Clear0000, message);
    device.WaitIdle();
    RequireKeys(keys, 0x00, "uniform sampled keys behind a kernel: the keys after the kernel");
}

void RunUntrackedReuse(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    const auto address = AddressOf(block);
    std::memset(block, 0x55, BlockBytes);
    auto descriptor = TextureDescriptor(block, nullptr);
    descriptor[2] = ((Side - 1u) >> 2u) | ((2 * Side - 1u) << 14u);
    descriptor[6] = 0;
    descriptor[7] = 0;
    std::vector<std::uint32_t> userData(16, 0u);
    std::copy(descriptor.begin(), descriptor.end(), userData.begin() + 4);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Dispatch(device, WriteCode, userData);
    const auto image = StorageTexture::FindPending(address, BlockBytes);
    Require(image != nullptr && image->GuestBytes() == BlockBytes, "the two-block image has no pending results");
    Require(!AgcDriver::GuestMemory::Watched(address, BlockBytes), "the imported test image is still write-watched");
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto version = image->Version();
    for (int repeat = 0; repeat < 3; ++repeat) {
        Require(image->Refresh() && image->Version() == version, "an unchanged untracked image was uploaded again");
        Require(Count(block, BlockBytes, 0x55) == BlockBytes, "refresh wrote GPU results into unchanged guest memory");
    }
    std::memset(block + SurfaceBytes, 0x33, SurfaceBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(!image->Refresh(), "an untracked CPU edit was missed");
    const auto editedVersion = image->Version();
    Require(image->Refresh() && image->Version() == editedVersion, "the CPU-edited image was uploaded twice");
    StorageTexture::FlushPending(address, BlockBytes, nullptr, "test untracked reuse");
    device.WaitIdle();
    Require(Count(block, SurfaceBytes, 0xff) == Threads * 4u, "refresh lost the unchanged block's GPU results");
    Require(Count(block, SurfaceBytes, 0x55) == SurfaceBytes - Threads * 4u, "refresh changed unrelated texels");
    Require(Count(block + SurfaceBytes, SurfaceBytes, 0x33) == SurfaceBytes, "write-back overwrote the CPU-edited block");

    Dispatch(device, WriteCode, userData);
    Require(image->Refresh(), "a freshly dispatched image did not retain its snapshot");
    std::memset(block, 0x77, SurfaceBytes);
    image->WriteBack();
    device.WaitIdle();
    Require(Count(block, SurfaceBytes, 0x77) == SurfaceBytes, "write-back without refresh overwrote a CPU edit");
    image->Refresh();
    Require(image->Refresh(), "the image did not stabilize after write-back");
    AgcDriver::GuestMemory::StoreOwnBytes(address, SurfaceBytes, [&] { std::memset(block, 0x22, SurfaceBytes); });
    Require(!image->Refresh(), "a driver store within the comparison epoch was missed");
    Require(image->Refresh(), "the driver-edited image was uploaded twice");
    const std::array<std::uint32_t, 4> pattern{0x44444444u, 0x44444444u, 0x44444444u, 0x44444444u};
    Require(device.FillBuffer(address, SurfaceBytes, pattern), "the imported GPU fill was not recorded");
    Require(!image->Refresh(), "a pending GPU store within the comparison epoch was missed");
    device.WaitIdle();
    Require(Count(block, SurfaceBytes, 0x44) == SurfaceBytes, "the GPU fill did not reach guest memory");
    Require(image->Refresh(), "the GPU-edited image was uploaded twice");
}

void RunClearKeepsSnapshot(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    auto* texels = block;
    auto* keys = block + KeysOffset;
    const auto surface = AddressOf(texels);
    std::memset(texels, 0x55, SurfaceBytes);
    std::memset(keys, 0x00, KeyBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto texture = TextureDescriptor(texels, keys);
    std::vector<std::uint32_t> writeData(16, 0u);
    std::copy(texture.begin(), texture.end(), writeData.begin() + 4);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Dispatch(device, WriteCode, writeData);
    const auto image = StorageTexture::FindPending(surface, SurfaceBytes);
    Require(image != nullptr, "clear snapshot: the written surface has no pending image");
    if (AgcDriver::GuestMemory::Watched(surface, SurfaceBytes)) {
        std::puts("the unwatched block is write-watched: the fast-clear snapshot is not tested");
        StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
        device.WaitIdle();
        return;
    }
    const auto writeAndSettle = [&] {
        Dispatch(device, WriteCode, writeData);
        StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test clear snapshot");
        device.WaitIdle();
        for (int settle = 0; settle < 2; ++settle) {
            AgcDriver::GuestMemory::BumpCollectEpoch();
            image->Refresh();
        }
    };
    const auto clear = [&](const char* what) {
        const std::array<std::uint32_t, 4> pattern{0u, 0u, 0u, 0u};
        Require(StorageTexture::NoteKeysFill(AddressOf(keys), KeyBytes, 0x00) == 1, "clear snapshot: the key fill did not cover the surface");
        if (!device.FillBuffer(AddressOf(keys), KeyBytes, pattern)) {
            device.WaitIdle();
            const std::vector<std::byte> filled(KeyBytes, std::byte{0});
            AgcDriver::GuestMemory::Write(AddressOf(keys), filled);
        }
        AgcDriver::Graphics::NoteKeysFillOnGpu(AddressOf(keys), KeyBytes, DccKeys::Clear0000);
        StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test clear snapshot");
        device.WaitIdle();
        const auto snapshots = StorageTexture::GuestSnapshots();
        image->Refresh();
        char message[256];
        std::snprintf(message, sizeof(message), "clear snapshot: %s: the image was uploaded under %s keys, not cleared", what, AgcDriver::Graphics::DccKeysName(image->UploadedKeys()));
        Require(image->UploadedKeys() == DccKeys::Clear0000, message);
        return StorageTexture::GuestSnapshots() - snapshots;
    };
    writeAndSettle();
    char message[192];
    const auto unchanged = clear("a clear over unchanged memory");
    std::snprintf(message, sizeof(message), "clear snapshot: a clear over unchanged unwatched memory copied its guest bytes %llu times", static_cast<unsigned long long>(unchanged));
    Require(unchanged == 0, message);
    Require(image->GuestSnapshotValid(), "clear snapshot: the cleared image kept no guest bytes to compare");
    writeAndSettle();
    texels[SurfaceBytes - 1] = 0x33;
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(clear("a clear after a CPU store") == 1, "clear snapshot: a clear after a CPU store did not copy the guest bytes once");
    Dispatch(device, WriteCode, writeData);
    const auto version = image->Version();
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(image->Refresh() && image->Version() == version, "clear snapshot: the copy taken by the clear missed the CPU store, so a refresh uploaded the image");
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test clear snapshot");
    device.WaitIdle();
}

#ifndef _WIN32
// An import window stamps the pages whose write protection it saw resolved as a possible CPU
// store. A driver that pins imported pages for writing (NVIDIA on Linux) resolves it without
// storing anything, which a store of the byte already there reproduces on any device.
void RunImportWindow(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    auto* texels = block;
    auto* keys = block + KeysOffset;
    const auto surface = AddressOf(texels);
    std::memset(texels, 0x55, SurfaceBytes);
    std::memset(keys, 0x00, KeyBytes);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto texture = TextureDescriptor(texels, keys);
    std::vector<std::uint32_t> writeData(16, 0u);
    std::copy(texture.begin(), texture.end(), writeData.begin() + 4);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Dispatch(device, WriteCode, writeData);
    const auto image = StorageTexture::FindPending(surface, SurfaceBytes);
    Require(image != nullptr, "import window: the written surface has no pending image");
    if (!AgcDriver::GuestMemory::Watched(surface, SurfaceBytes)) {
        std::puts("host imports are compared, not watched: the import window is not tested");
        StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
        device.WaitIdle();
        return;
    }
    const auto storeInWindow = [&](std::uint8_t value) {
        auto* page = reinterpret_cast<volatile std::uint8_t*>(texels);
        Require(AgcDriver::GuestMemory::ImportWatched(surface, SurfaceBytes, [&] {
            page[0] = value;
            return true;
        }), "import window: the import failed");
    };
    const auto pendingVersion = image->Version();
    storeInWindow(0x55);
    Require(image->Refresh(), "import window: a pending image was uploaded again after an import that stored nothing new");
    Require(image->Version() == pendingVersion && StorageTexture::FindPending(surface, SurfaceBytes) == image, "import window: an import that stored nothing new wrote the pending image back");
    storeInWindow(0x66);
    Require(!image->Refresh(), "import window: a CPU store within an import window was missed");
    StorageTexture::FlushPending(surface, SurfaceBytes, nullptr, "test");
    device.WaitIdle();
}
#endif

#ifdef _WIN32
void RunHintedImport(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    using namespace AgcDriver::GuestMemory;
    AgcDriver::Graphics::SetHostImportDeferredSettles(false);
    struct Restore {
        ~Restore() { AgcDriver::Graphics::SetHostImportDeferredSettles(true); }
    } restore;
    const auto address = AddressOf(block);
    std::memset(block, 0x55, BlockBytes);
    auto descriptor = TextureDescriptor(block, nullptr);
    descriptor[2] = ((Side - 1u) >> 2u) | ((2 * Side - 1u) << 14u);
    descriptor[6] = 0;
    descriptor[7] = 0;
    std::vector<std::uint32_t> userData(16, 0u);
    std::copy(descriptor.begin(), descriptor.end(), userData.begin() + 4);
    std::lock_guard gpu(GpuMutex());
    BumpCollectEpoch();
    Dispatch(device, WriteCode, userData);
    const auto image = StorageTexture::FindPending(address, BlockBytes);
    Require(image != nullptr && image->GuestBytes() == BlockBytes, "hinted import: the two-block image has no pending results");
    if (Watched(address, BlockBytes)) {
        std::puts("the write-watched image stayed watched: its untracked hint is not tested");
        StorageTexture::FlushPending(address, BlockBytes, nullptr, "test hinted import");
        device.WaitIdle();
        return;
    }
    StorageTexture::FlushPending(address, BlockBytes, nullptr, "test hinted import");
    device.WaitIdle();
    for (int settle = 0; settle < 2; ++settle) {
        BumpCollectEpoch();
        image->Refresh();
    }
    const auto version = image->Version();
    const auto compares = StorageTexture::UntrackedCompares();
    for (int epoch = 0; epoch < 50; ++epoch) {
        BumpCollectEpoch();
        Require(image->Refresh() && image->Version() == version, "hinted import: an unchanged image was uploaded again");
    }
    char message[192];
    std::snprintf(message, sizeof(message), "hinted import: 50 collect epochs without a store compared the image %llu times", static_cast<unsigned long long>(StorageTexture::UntrackedCompares() - compares));
    Require(StorageTexture::UntrackedCompares() == compares, message);
    block[SurfaceBytes + 0x100] = 0x33;
    BumpCollectEpoch();
    Require(!image->Refresh() && image->Version() != version, "hinted import: a CPU store into the imported image was missed");
    const auto stored = StorageTexture::UntrackedCompares();
    Require(stored > compares, "hinted import: the CPU store was found without a compare");
    BumpCollectEpoch();
    Require(image->Refresh() && StorageTexture::UntrackedCompares() - stored <= 1, "hinted import: the stored image did not settle");
    const auto settled = image->Version();
    block[SurfaceBytes + 0x200] = 0x44;
    std::array<void*, 1> marked{};
    std::size_t count = marked.size();
    Require(GuestArena::GuestArenaCollectWrites_nid_postfix(static_cast<std::uintptr_t>(address + SurfaceBytes), 4096, marked.data(), &count, true) && count == 1, "hinted import: the store to hide was not marked");
    MarkWritten(address + SurfaceBytes + 0x200, 1);
    BumpCollectEpoch();
    Require(!image->Refresh() && image->Version() != settled, "hinted import: a recorded store without a write-watch mark was missed");
    Dispatch(device, WriteCode, userData);
    Require(StorageTexture::FindPending(address, BlockBytes) == image, "hinted import: the second write left no pending results");
    BumpCollectEpoch();
    image->Refresh();
    const auto pendingVersion = image->Version();
    const auto beforeRewrite = StorageTexture::UntrackedCompares();
    auto* rewritten = reinterpret_cast<volatile std::uint8_t*>(block + SurfaceBytes + 0x2000);
    *rewritten = *rewritten;
    BumpCollectEpoch();
    Require(image->Refresh() && image->Version() == pendingVersion, "hinted import: a store of the bytes already there uploaded the image");
    Require(StorageTexture::UntrackedCompares() - beforeRewrite == 1, "hinted import: a store of the bytes already there did not cost exactly one compare");
    Require(StorageTexture::FindPending(address, BlockBytes) == image, "hinted import: a store of the bytes already there dropped the pending results");
    BumpCollectEpoch();
    Require(image->Refresh() && StorageTexture::UntrackedCompares() - beforeRewrite == 1, "hinted import: the image was compared again without a store");
    StorageTexture::FlushPending(address, BlockBytes, nullptr, "test hinted import");
    device.WaitIdle();
    Require(Count(block, SurfaceBytes, 0xff) == Threads * 4u, "hinted import: the pending results were lost");
    Require(block[SurfaceBytes + 0x100] == 0x33 && block[SurfaceBytes + 0x200] == 0x44, "hinted import: the write-back lost the CPU store");
}

void RunSharedImport(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    using namespace AgcDriver::GuestMemory;
    const auto address = AddressOf(block);
    std::lock_guard gpu(GpuMutex());
    std::memset(block, 0x11, BlockBytes);
    const std::array<std::uint32_t, 4> pattern{0x22222222u, 0x22222222u, 0x22222222u, 0x22222222u};
    Require(device.FillBuffer(address, SurfaceBytes, pattern), "shared memory was not imported");
    device.WaitIdle();
    Require(Watched(address, BlockBytes), "importing a separate alias disabled guest write tracking");
    auto* alias = static_cast<std::uint8_t*>(GuestArena::GuestArenaMapAlias_nid_postfix(address, BlockBytes));
    const auto beforeAliasWrite = CollectWritesUncached(address, BlockBytes);
    alias[SurfaceBytes] = 0x11;
    CollectWritesUncached(address, BlockBytes);
    Require(UnchangedSince(address + SurfaceBytes, SurfaceBytes, beforeAliasWrite), "a driver alias write dirtied the protected guest view");
    GuestArena::GuestArenaUnmapAlias_nid_postfix(alias);
    for (int repeat = 0; repeat < 8; ++repeat) {
        const auto before = CollectWritesUncached(address, BlockBytes);
        Require(device.FillBuffer(address, SurfaceBytes, pattern), "shared memory import was lost");
        device.WaitIdle();
        CollectWritesUncached(address, BlockBytes);
        Require(UnchangedSince(address + SurfaceBytes, SurfaceBytes, before), "GPU access dirtied untouched guest pages");
        const auto current = CollectWritesUncached(address, BlockBytes);
        block[SurfaceBytes] = static_cast<std::uint8_t>(repeat);
        CollectWritesUncached(address, BlockBytes);
        Require(!UnchangedSince(address + SurfaceBytes, SurfaceBytes, current), "CPU write after GPU completion was missed");
        block[SurfaceBytes] = 0x11;
    }
}
#endif

}

constexpr std::uint32_t MipDrawSide = 128;
constexpr std::uint32_t MipDrawLevels = 8;
constexpr std::uint32_t MipDrawScissor = 64;
constexpr std::size_t MipDrawMip0OffsetKeys = 4096u;
constexpr std::size_t MipDrawMip0Keys = 4096;
constexpr std::size_t MipDrawKeysOffset = 2 * 65536;
constexpr std::size_t MipDrawBlockBytes = 3 * 65536;
constexpr std::size_t LevelClearsKeysOffset = 6 * 65536;
constexpr std::size_t LevelClearsBlockBytes = 7 * 65536;

alignas(256) constexpr std::array<std::uint32_t, 6> MipDrawVertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

constexpr std::array<std::array<float, 4>, 3> MipDrawTriangle{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}
}};

alignas(256) constexpr std::array<std::uint32_t, 11> MipDrawPixelCode{
    0x7e0002ffu | (4u << 17u), 0x3f000000u,
    0x7e0002ffu | (5u << 17u), 0x3f000000u,
    0x7e0002ffu | (6u << 17u), 0x3f000000u,
    0x7e0002ffu | (7u << 17u), 0x3f000000u,
    0xf800180fu, 0x07060504u, 0xbf810000u,
};

std::array<std::uint32_t, 4> MipDrawBufferDescriptor(const void* data, std::uint32_t stride, std::uint32_t count) {
    const auto address = AddressOf(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (static_cast<std::uint32_t>(stride) << 16u), count, 0x01016facu};
}

void MipDrawBlended(AgcDriver::VulkanDevice& device, const AgcDriver::Graphics::ColorTarget& color) {
    const auto target = device.Target();
    constexpr std::uint32_t waveSize = 64;
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto vertexBuffer = MipDrawBufferDescriptor(MipDrawTriangle.data(), 16u, static_cast<std::uint32_t>(MipDrawTriangle.size()));
    std::copy(vertexBuffer.begin(), vertexBuffer.end(), vertexUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(MipDrawVertexCode.data()), std::as_bytes(std::span(MipDrawVertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(MipDrawVertexCode.data()), MipDrawVertexCode, 0, {}},
        {waveSize, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertex.useCache = false;
    const auto vertexResult = ShaderRecompiler::Recompile(vertex);
    const auto vertexPush = static_cast<std::uint32_t>(vertexResult.pushConstants.size());

    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, waveSize, waveSize, std::nullopt, std::nullopt};
    state.colors = {color};
    state.color = state.colors.front();
    state.hasColorTarget = true;
    state.renderExtent = {MipDrawSide, MipDrawSide};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(MipDrawSide), static_cast<float>(MipDrawSide), -static_cast<float>(MipDrawSide), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {MipDrawScissor, MipDrawSide}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    VkPipelineColorBlendAttachmentState blend{};
    blend.blendEnable = VK_TRUE;
    blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    blend.colorBlendOp = VK_BLEND_OP_ADD;
    blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    blend.alphaBlendOp = VK_BLEND_OP_ADD;
    blend.colorWriteMask = 0xf;
    state.blends = {blend};
    state.blend = blend;
    state.blendConstants = {};

    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(MipDrawPixelCode.data()), std::as_bytes(std::span(MipDrawPixelCode))}}};
    const AgcDriver::Registers pixelContext{{0x1b6, 0x8000}, {0x1b3, 0}, {0x1b4, 0}, {0x203, 0}, {0x1c5, 9}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(MipDrawPixelCode.data()), MipDrawPixelCode, 0, {}},
        {waveSize, 0, {}, std::nullopt, AgcDriver::Graphics::DecodePixelStageInfo(pixelContext, {}), std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    fragment.useCache = false;
    fragment.context.pixel = AgcDriver::Graphics::DecodePixelStageInfo(pixelContext, AgcDriver::Graphics::ExportMappings(state));
    const auto pixelResult = ShaderRecompiler::Recompile(fragment);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertexResult, 0},
        {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)}
    }};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(MipDrawTriangle.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
}

void RunMipmappedClearDraw(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    auto* texels = block;
    auto* keys = block + MipDrawKeysOffset;
    const auto meta = AddressOf(keys);
    std::memset(texels, 0x55, 2 * 65536);
    std::memset(keys, 0xff, std::size_t{MipDrawLevels} * 4096u);
    std::memset(keys + MipDrawMip0OffsetKeys, 0x00, MipDrawMip0Keys);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(AddressOf(texels) >> 8u);
    cx[0x390] = static_cast<std::uint32_t>(AddressOf(texels) >> 40u);
    cx[0x31b] = 0;
    cx[0x31c] = 0x10028028u;
    cx[0x31d] = 0;
    cx[0x3b0] = ((MipDrawLevels - 1u) << 28u) | ((MipDrawSide - 1u) << 14u) | (MipDrawSide - 1u);
    cx[0x3b8] = 0x9000000u | (TileRenderTarget64KB << 14u) | (1u << 30u);
    cx[0x325] = static_cast<std::uint32_t>(meta >> 8u);
    cx[0x3a8] = static_cast<std::uint32_t>(meta >> 40u);
    const auto color = AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    Require(color.mipCount == MipDrawLevels && color.dccAddress == meta + MipDrawMip0OffsetKeys,
            "the viewed mip of a mipmapped DCC target takes its key slice at the AMD addrlib offset");
    Require(AgcDriver::Graphics::SurfaceForTarget(color).dccAddress == meta, "the resident surface of a mipmapped DCC target lost the chain's key base");
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    MipDrawBlended(device, color);
    device.WaitIdle();
    const auto layout = AgcDriver::Graphics::ColorTargetLayout(MipDrawSide, MipDrawSide, AgcDriver::Graphics::ColorTileMode::RenderTarget, 4);
    Require(layout.Bytes() == color.bytes, "the viewed mip's layout differs from the target's bytes");
    {
        const auto* before = reinterpret_cast<const std::uint8_t*>(color.address);
        Require(std::all_of(before, before + color.bytes, [](std::uint8_t b) { return b == 0x55u; }),
                "the bind of a mipmapped DCC target wrote into guest memory (the clear must land on the image, the bytes through the write-back)");
    }
    AgcDriver::Graphics::StorageTexture::FlushPending(color.address, color.bytes, nullptr, "mipmapped clear draw read-back");
    device.WaitIdle();
    std::vector<std::byte> stored(color.bytes);
    AgcDriver::GuestMemory::Read(color.address, stored, 4);
    for (std::uint32_t y = 0; y < MipDrawSide; ++y) {
        for (std::uint32_t x = 0; x < MipDrawSide; ++x) {
            const auto offset = layout.Offset(x, y);
            const bool inside = x < MipDrawScissor;
            const int expected = inside ? 128 : 0;
            for (std::size_t channel = 0; channel < 4; ++channel) {
                const int actual = static_cast<int>(stored[offset + channel]);
                Require(std::abs(actual - expected) <= 1, "mipmapped fast clear: " + (inside ? std::string("inside") : std::string("outside")) + " the scissor at (" + std::to_string(x) + ", " + std::to_string(y) + ") holds " + std::to_string(actual) + ", expected " + std::to_string(expected) + " (a 0.5 premultiplied draw over the 0000 clear, not the stale 0x55 texels)");
            }
        }
    }
    std::vector<std::byte> keyBytes(MipDrawMip0Keys);
    AgcDriver::GuestMemory::Read(meta + MipDrawMip0OffsetKeys, keyBytes, 1);
    Require(std::ranges::all_of(keyBytes, [](std::byte key) { return key == std::byte{0xff}; }),
            "the drawn mip of a mipmapped DCC target kept its clear code in the viewed mip's keys");
}

void RunMipmappedClearPendingClearFill(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    auto* texels = block;
    auto* keys = block + MipDrawKeysOffset;
    const auto meta = AddressOf(keys);
    std::memset(texels, 0x55, 2 * 65536);
    std::memset(keys, 0xff, std::size_t{MipDrawLevels} * 4096u);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(AddressOf(texels) >> 8u);
    cx[0x390] = static_cast<std::uint32_t>(AddressOf(texels) >> 40u);
    cx[0x31b] = 0;
    cx[0x31c] = 0x10028028u;
    cx[0x31d] = 0;
    cx[0x3b0] = ((MipDrawLevels - 1u) << 28u) | ((MipDrawSide - 1u) << 14u) | (MipDrawSide - 1u);
    cx[0x3b8] = 0x9000000u | (TileRenderTarget64KB << 14u) | (1u << 30u);
    cx[0x325] = static_cast<std::uint32_t>(meta >> 8u);
    cx[0x3a8] = static_cast<std::uint32_t>(meta >> 40u);
    const auto color = AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    Require(color.mipCount == MipDrawLevels && color.dccAddress == meta + MipDrawMip0OffsetKeys,
            "the pending-fill target lost its key slice");
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto slice = meta + MipDrawMip0OffsetKeys;
    const std::array<std::uint32_t, 4> zeroPattern{0u, 0u, 0u, 0u};
    Require(device.FillBuffer(slice, MipDrawMip0Keys, zeroPattern), "the pending clear-code fill was not recorded");
    const std::array<std::uint32_t, 4> smallMipPattern{0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu};
    Require(device.FillBuffer(meta, 512, smallMipPattern), "the pending small-mip key fill was not recorded");
    MipDrawBlended(device, color);
    {
        const auto* keyBytes = reinterpret_cast<const std::uint8_t*>(slice);
        Require(std::all_of(keyBytes, keyBytes + MipDrawMip0Keys, [](std::uint8_t b) { return b == 0xffu; }),
                "the bind of a mipmapped DCC target with a pending clear-code key fill synced the fill (the guest keys changed before any wait)");
    }
    device.WaitIdle();
    {
        const auto* before = reinterpret_cast<const std::uint8_t*>(color.address);
        Require(std::all_of(before, before + color.bytes, [](std::uint8_t b) { return b == 0x55u; }),
                "the bind of a mipmapped DCC target with a pending clear-code key fill wrote into guest memory (it must take the GPU clear from the landed code)");
    }
    AgcDriver::Graphics::StorageTexture::FlushPending(color.address, color.bytes, nullptr, "pending-fill read-back");
    device.WaitIdle();
    const auto layout = AgcDriver::Graphics::ColorTargetLayout(MipDrawSide, MipDrawSide, AgcDriver::Graphics::ColorTileMode::RenderTarget, 4);
    std::vector<std::byte> stored(color.bytes);
    AgcDriver::GuestMemory::Read(color.address, stored, 4);
    for (std::uint32_t y = 0; y < MipDrawSide; ++y) {
        for (std::uint32_t x = 0; x < MipDrawSide; ++x) {
            const auto offset = layout.Offset(x, y);
            const bool inside = x < MipDrawScissor;
            const int expected = inside ? 128 : 0;
            for (std::size_t channel = 0; channel < 4; ++channel) {
                const int actual = static_cast<int>(stored[offset + channel]);
                Require(std::abs(actual - expected) <= 1, "pending-fill mipmapped clear: " + (inside ? std::string("inside") : std::string("outside")) + " the scissor at (" + std::to_string(x) + ", " + std::to_string(y) + ") holds " + std::to_string(actual) + ", expected " + std::to_string(expected) + " (a 0.5 premultiplied draw over the 0000 clear, not the stale 0x55 texels)");
            }
        }
    }
    std::vector<std::byte> keyBytes(MipDrawMip0Keys);
    AgcDriver::GuestMemory::Read(meta + MipDrawMip0OffsetKeys, keyBytes, 1);
    Require(std::ranges::all_of(keyBytes, [](std::byte key) { return key == std::byte{0xff}; }),
            "after a pending clear-code key fill and the GPU clear, the viewed mip's keys must be uncompressed");
}

void RunMipmappedClearPendingUncompressedFill(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    auto* texels = block;
    auto* keys = block + MipDrawKeysOffset;
    const auto meta = AddressOf(keys);
    std::memset(texels, 0x55, 2 * 65536);
    std::memset(keys, 0xff, std::size_t{MipDrawLevels} * 4096u);
    std::memset(keys + MipDrawMip0OffsetKeys, 0x00, MipDrawMip0Keys);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(AddressOf(texels) >> 8u);
    cx[0x390] = static_cast<std::uint32_t>(AddressOf(texels) >> 40u);
    cx[0x31b] = 0;
    cx[0x31c] = 0x10028028u;
    cx[0x31d] = 0;
    cx[0x3b0] = ((MipDrawLevels - 1u) << 28u) | ((MipDrawSide - 1u) << 14u) | (MipDrawSide - 1u);
    cx[0x3b8] = 0x9000000u | (TileRenderTarget64KB << 14u) | (1u << 30u);
    cx[0x325] = static_cast<std::uint32_t>(meta >> 8u);
    cx[0x3a8] = static_cast<std::uint32_t>(meta >> 40u);
    const auto color = AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto slice = meta + MipDrawMip0OffsetKeys;
    const std::array<std::uint32_t, 4> ffPattern{0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu};
    Require(device.FillBuffer(slice, MipDrawMip0Keys, ffPattern), "the pending 0xff fill was not recorded");
    MipDrawBlended(device, color);
    device.WaitIdle();
    AgcDriver::Graphics::StorageTexture::FlushPending(color.address, color.bytes, nullptr, "pending-uncompressed read-back");
    device.WaitIdle();
    const auto layout = AgcDriver::Graphics::ColorTargetLayout(MipDrawSide, MipDrawSide, AgcDriver::Graphics::ColorTileMode::RenderTarget, 4);
    std::vector<std::byte> stored(color.bytes);
    AgcDriver::GuestMemory::Read(color.address, stored, 4);
    for (std::uint32_t y = 0; y < MipDrawSide; ++y) {
        for (std::uint32_t x = 0; x < MipDrawSide; ++x) {
            const auto offset = layout.Offset(x, y);
            const int expected = x < MipDrawScissor ? 170 : 0x55;
            for (std::size_t channel = 0; channel < 4; ++channel) {
                const int actual = static_cast<int>(stored[offset + channel]);
                Require(std::abs(actual - expected) <= 1, "a pending 0xff key fill must not materialize a clear: (" + std::to_string(x) + ", " + std::to_string(y) + ") holds " + std::to_string(actual) + ", expected " + std::to_string(expected) + " (the stale 0x55 content under the 0.5 draw, not the clear)");
            }
        }
    }
}

void RunMipmappedClearPendingPartialFill(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    auto* texels = block;
    auto* keys = block + MipDrawKeysOffset;
    const auto meta = AddressOf(keys);
    std::memset(texels, 0x55, 2 * 65536);
    std::memset(keys, 0xff, std::size_t{MipDrawLevels} * 4096u);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(AddressOf(texels) >> 8u);
    cx[0x390] = static_cast<std::uint32_t>(AddressOf(texels) >> 40u);
    cx[0x31b] = 0;
    cx[0x31c] = 0x10028028u;
    cx[0x31d] = 0;
    cx[0x3b0] = ((MipDrawLevels - 1u) << 28u) | ((MipDrawSide - 1u) << 14u) | (MipDrawSide - 1u);
    cx[0x3b8] = 0x9000000u | (TileRenderTarget64KB << 14u) | (1u << 30u);
    cx[0x325] = static_cast<std::uint32_t>(meta >> 8u);
    cx[0x3a8] = static_cast<std::uint32_t>(meta >> 40u);
    const auto color = AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto slice = meta + MipDrawMip0OffsetKeys;
    const std::array<std::uint32_t, 4> zeroPattern{0u, 0u, 0u, 0u};
    Require(device.FillBuffer(slice, MipDrawMip0Keys / 2, zeroPattern), "the pending partial fill was not recorded");
    MipDrawBlended(device, color);
    device.WaitIdle();
    AgcDriver::Graphics::StorageTexture::FlushPending(color.address, color.bytes, nullptr, "pending-partial read-back");
    device.WaitIdle();
    const auto layout = AgcDriver::Graphics::ColorTargetLayout(MipDrawSide, MipDrawSide, AgcDriver::Graphics::ColorTileMode::RenderTarget, 4);
    std::vector<std::byte> stored(color.bytes);
    AgcDriver::GuestMemory::Read(color.address, stored, 4);
    for (std::uint32_t y = 0; y < MipDrawSide; ++y) {
        for (std::uint32_t x = 0; x < MipDrawSide; ++x) {
            const auto offset = layout.Offset(x, y);
            const bool cleared = ((x >> 5u ^ y >> 6u) & 1u) == 0;
            const int expected = x < MipDrawScissor ? (cleared ? 128 : 170) : cleared ? 0 : 0x55;
            for (std::size_t channel = 0; channel < 4; ++channel) {
                const int actual = static_cast<int>(stored[offset + channel]);
                Require(std::abs(actual - expected) <= 1, "a pending partial key fill must clear the 256-byte blocks of its keys only: (" + std::to_string(x) + ", " + std::to_string(y) + ") holds " + std::to_string(actual) + ", expected " + std::to_string(expected) + " (the stale 0x55 content under the 0.5 draw)");
            }
        }
    }
}

void RunMipmappedTarget(AgcDriver::VulkanDevice& device, std::uint8_t* block) {
    constexpr std::uint32_t ChainSide = 64;
    constexpr std::uint32_t ChainLevels = 7;
    auto* texels = block;
    auto* keys = block + KeysOffset;
    const auto surface = AddressOf(texels);
    const auto meta = AddressOf(keys);
    std::memset(texels, 0x55, SurfaceBytes);
    std::memset(keys, 0x00, AgcDriver::Graphics::DccKeyBlockKeys);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>(surface >> 8u);
    cx[0x390] = static_cast<std::uint32_t>(surface >> 40u);
    cx[0x31b] = 0;
    cx[0x31c] = 0x10028028u;
    cx[0x31d] = 0;
    cx[0x3b0] = ((ChainLevels - 1u) << 28u) | ((ChainSide - 1u) << 14u) | (ChainSide - 1u);
    cx[0x3b8] = 0x9000000u | (TileRenderTarget64KB << 14u) | (1u << 30u);
    cx[0x325] = static_cast<std::uint32_t>(meta >> 8u);
    cx[0x3a8] = static_cast<std::uint32_t>(meta >> 40u);
    const auto color = AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    const auto resource = AgcDriver::Graphics::SurfaceForTarget(color);
    Require(color.mipCount == ChainLevels && color.dccAddress != 0 && resource.dccAddress == meta, "the viewed mip of a mipmapped DCC color target takes its own key range and the resident surface keeps its keys");
    const auto bytes = AgcDriver::Graphics::DescribeSurface(resource).guestBytes;
    Require(bytes <= SurfaceBytes, "the mip chain does not fit the test surface");
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto image = AgcDriver::Graphics::CachedStorageSurface(context, resource);
    Require(image->UploadedKeys() == DccKeys::Clear0000, "the resident image of a 0000-cleared mipmapped target was not cleared from its keys");
    image->MarkDirty();
    Require(AgcDriver::Graphics::CurrentDccKeys(meta, bytes) == DccKeys::Uncompressed, "the first write into a mipmapped DCC target left its keys cleared");
    Require(AgcDriver::Graphics::TextureClearKeys(resource, bytes) == DccKeys::Uncompressed, "a sampled view of a rendered mipmapped DCC target still reads its clear");
}

void RunMipKeyOffsets() {
    using AgcDriver::Graphics::DccMipKeyOffset;
    Require(DccMipKeyOffset(3200, 1800, 8, 5, 5, 0) == std::optional<std::size_t>{90112}, "mip 0 of the 3200x1800 chain does not start at key 90112");
    Require(DccMipKeyOffset(3200, 1800, 8, 5, 5, 1) == std::optional<std::size_t>{6 * 4096}, "mip 1 of the 3200x1800 chain does not start after mips 4, 3 and 2");
    Require(DccMipKeyOffset(3200, 1800, 8, 5, 5, 4) == std::optional<std::size_t>{0}, "the smallest mip of a chain without a tail does not start at key 0");
    Require(DccMipKeyOffset(1024, 1024, 4, 11, 4, 0) == std::optional<std::size_t>{4 * 4096}, "mip 0 of a chain with a tail does not start after the tail block and mips 3 to 1");
    Require(DccMipKeyOffset(1024, 1024, 4, 11, 4, 3) == std::optional<std::size_t>{4096}, "the lowest mip above the tail does not start right after the tail block");
    Require(DccMipKeyOffset(1024, 1024, 4, 11, 4, 5) == std::optional<std::size_t>{0}, "a mip in the tail does not read the shared tail block at offset 0");
    Require(!DccMipKeyOffset(1024, 1024, 4, 11, 4, 11).has_value(), "a level past the chain was given a key offset");
    Require(DccMipKeyOffset(2048, 1024, 8, 12, 5, 0) == std::optional<std::size_t>{8 * 4096}, "mip 0 of the 2048x1024 8-byte chain does not start at 8 blocks");
}

enum class LevelKeys { BothCleared, BothEliminated, PartAndWhole, ClearedOverPendingDraw };

void RunMipmappedLevelClears(AgcDriver::VulkanDevice& device, std::uint8_t* block, LevelKeys scenario) {
    constexpr std::uint32_t Side = 2 * MipDrawSide;
    constexpr std::uint32_t Levels = MipDrawLevels + 1;
    auto* texels = block;
    auto* keys = block + LevelClearsKeysOffset;
    const auto meta = AddressOf(keys);
    std::memset(texels, 0x55, LevelClearsKeysOffset);
    std::memset(keys, 0xff, 3 * 4096u);
    std::memset(keys + 4096u, 0x00, 4096u);
    if (scenario != LevelKeys::ClearedOverPendingDraw) std::memset(keys + 2 * 4096u, 0x00, scenario == LevelKeys::PartAndWhole ? 2048u : 4096u);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const auto target = [&](std::uint32_t level) {
        AgcDriver::Registers cx;
        cx[0x318] = static_cast<std::uint32_t>(AddressOf(texels) >> 8u);
        cx[0x390] = static_cast<std::uint32_t>(AddressOf(texels) >> 40u);
        cx[0x31b] = level << 26u;
        cx[0x31c] = 0x10028028u;
        cx[0x31d] = 0;
        cx[0x3b0] = ((Levels - 1u) << 28u) | ((Side - 1u) << 14u) | (Side - 1u);
        cx[0x3b8] = 0x9000000u | (TileRenderTarget64KB << 14u) | (1u << 30u);
        cx[0x325] = static_cast<std::uint32_t>(meta >> 8u);
        cx[0x3a8] = static_cast<std::uint32_t>(meta >> 40u);
        return AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    };
    const auto first = target(0);
    const auto second = target(1);
    const auto resource = AgcDriver::Graphics::SurfaceForTarget(first);
    const auto bytes = AgcDriver::Graphics::DescribeSurface(resource).guestBytes;
    Require(bytes == LevelClearsKeysOffset && first.dccAddress == meta + 2 * 4096u && second.dccAddress == meta + 4096u, "the two viewed levels of a mipmapped DCC target lost their texels or keys");
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    if (scenario == LevelKeys::BothEliminated) {
        device.ColorMetadataPass({AgcDriver::Graphics::ColorMetadataPass::Mode::EliminateFastClear, {second}});
        device.ColorMetadataPass({AgcDriver::Graphics::ColorMetadataPass::Mode::EliminateFastClear, {first}});
    } else MipDrawBlended(device, second);
    if (scenario == LevelKeys::ClearedOverPendingDraw) {
        std::memset(keys + 2 * 4096u, 0x00, 4096u);
        AgcDriver::GuestMemory::MarkWritten(meta + 2 * 4096u, 4096u);
        AgcDriver::GuestMemory::BumpCollectEpoch();
        MipDrawBlended(device, second);
    }
    AgcDriver::Graphics::StorageTexture::FlushPending(resource.baseAddress, static_cast<std::size_t>(bytes), nullptr, "level clears read-back");
    device.WaitIdle();
    std::vector<std::byte> keyBytes(3 * 4096u);
    AgcDriver::GuestMemory::Read(meta, keyBytes, 1);
    Require(std::ranges::all_of(keyBytes, [](std::byte key) { return key == std::byte{0xff}; }), "level clears, scenario " + std::to_string(static_cast<int>(scenario)) + ": a stored level kept its clear code");
    std::vector<std::byte> read(static_cast<std::size_t>(bytes));
    AgcDriver::GuestMemory::Read(resource.baseAddress, read, 4);
    const auto expect = [&](const AgcDriver::Graphics::ColorTarget& color, std::uint32_t side, const auto& expected) {
        const AgcDriver::Graphics::ColorTargetLayout layout(side, side, AgcDriver::Graphics::ColorTileMode::RenderTarget, 4);
        const auto begin = static_cast<std::size_t>(color.address - resource.baseAddress);
        for (std::uint32_t y = 0; y < side; ++y) {
            for (std::uint32_t x = 0; x < side; ++x) {
                for (std::size_t channel = 0; channel < 4; ++channel) {
                    const int actual = static_cast<int>(read[begin + layout.Offset(x, y) + channel]);
                    Require(std::abs(actual - expected(x, y)) <= 1, "level clears, scenario " + std::to_string(static_cast<int>(scenario)) + ": (" + std::to_string(x) + ", " + std::to_string(y) + ") of level " + std::to_string(color.mip) + " holds " + std::to_string(actual) + ", expected " + std::to_string(expected(x, y)));
                }
            }
        }
    };
    const int drawn = scenario == LevelKeys::BothEliminated ? 0 : scenario == LevelKeys::ClearedOverPendingDraw ? 191 : 128;
    expect(second, MipDrawSide, [&](std::uint32_t x, std::uint32_t) { return x < MipDrawScissor ? drawn : 0; });
    expect(first, Side, [&](std::uint32_t x, std::uint32_t y) { return scenario != LevelKeys::PartAndWhole || ((x >> 5u ^ y >> 6u) & 1u) == 0 ? 0 : 0x55; });
}

int main(int argc, char** argv) {
    RunMipKeyOffsets();
    try {
#ifdef _WIN32
        _putenv_s("APS5_PROFILE_DRAW", "1");
#else
        setenv("APS5_PROFILE_DRAW", "1", 1);
#endif
        std::optional<GuestBlock> block;
        std::optional<GuestBlock> watched;
        std::optional<GuestBlock> untracked;
        std::optional<GuestBlock> shared;
        std::optional<GuestBlock> window;
        std::optional<GuestBlock> pendingSingle;
        std::optional<GuestBlock> hinted;
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (argc == 4 && std::string_view(argv[1]) == "--epoch-proof-gate") {
            const bool memo = std::string_view(argv[3]) == "memo-on";
            Require(AgcDriver::Graphics::PassAttachmentMemoEnabled() == memo, memo ? "the pass attachment memo is off where APS5_DRAW_PIPELINE and epoch proofs turn it on" : "the pass attachment memo is on where it stays off: it needs APS5_DRAW_PIPELINE as well as epoch proofs");
            std::printf("epoch proof gate: pass attachment memo %s\n", memo ? "on" : "off");
            if (!AgcDriver::GuestMemory::WriteWatched()) {
                std::puts("epoch proof gate: no write watching: skipped");
                return VulkanTestSkipped;
            }
            watched.emplace(true);
            return RunEpochProofGate(*device, watched->Data(), std::string_view(argv[2]) == "on");
        }
        if (argc == 2 && std::string_view(argv[1]) == "--trace-dcc-key-writers") {
            Require(std::getenv("APS5_TRACE_DCC_KEYS") != nullptr, "DCC key writer trace: run with APS5_TRACE_DCC_KEYS=1");
            block.emplace(false);
            std::optional<GuestBlock> releasedBlock;
            releasedBlock.emplace(false);
            const bool skipped = RunDccKeyWriterTrace(*device, block->Data(), releasedBlock->Data());
            AgcDriverShutdown_nid_postfix();
            return skipped ? VulkanTestSkipped : 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--storage-uncompressed-alias") {
            block.emplace(false);
            RunStorageAlias(*device, block->Data());
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--storage-single-component-clear") {
            block.emplace(false, false, std::size(storageClearCases) * BlockBytes);
            RunStorageClear(*device, block->Data());
            return 0;
        }
        if (argc == 2 && (std::string_view(argv[1]) == "--rounded-extent-clear-proof" || std::string_view(argv[1]) == "--rounded-extent-clear-proof-8-byte")) {
            const bool wide = std::string_view(argv[1]) == "--rounded-extent-clear-proof-8-byte";
            if (!AgcDriver::GuestMemory::WriteWatched()) {
                std::puts("rounded extent clear proof: no write watching: skipped");
                return VulkanTestSkipped;
            }
            watched.emplace(true);
            return RunRoundedExtentClearProof(*device, watched->Data(), wide);
        }
        if (argc == 2) {
            const auto mode = std::find_if(KeyWriteModes.begin(), KeyWriteModes.end(), [&](const KeyWriteMode& entry) { return entry.name == argv[1]; });
            Require(mode != KeyWriteModes.end(), std::string("DCC keys first write: unknown mode ") + argv[1]);
            if (!AgcDriver::GuestMemory::WriteWatched()) {
                std::puts("keys written after a memoized collect: no write watching: skipped");
                return VulkanTestSkipped;
            }
            Require(LookupOutcomes::Profiled(), "keys written after a memoized collect: the driver does not count lookup outcomes under APS5_PROFILE_DRAW");
            watched.emplace(true);
            return RunKeyWriteAfterMemo(*device, watched->Data(), mode->write, mode->lookupsBefore);
        }
        const auto releasesBefore = AgcDriver::Graphics::ThreadLookupOutcomes().counts[LookupOutcomes::Release];
        AgcDriver::Graphics::ReleaseTextureCaches(0);
        Require(AgcDriver::Graphics::ThreadLookupOutcomes().counts[LookupOutcomes::Release] == releasesBefore + 1, "a texture cache release was not counted in its lookup outcome row under APS5_PROFILE_DRAW");
        block.emplace(false);
        Run(*device, block->Data());
        untracked.emplace(false);
        RunUntrackedReuse(*device, untracked->Data());
        std::optional<GuestBlock> cleared;
        cleared.emplace(false);
        RunClearKeepsSnapshot(*device, cleared->Data());
        std::optional<GuestBlock> reused;
        reused.emplace(false);
        RunReusedKeys(*device, reused->Data());
        std::optional<GuestBlock> single;
        single.emplace(false);
        RunSingleKeys(*device, single->Data());
        std::optional<GuestBlock> partlyCleared;
        partlyCleared.emplace(false);
        RunPartlyClearedFirstWrite(*device, partlyCleared->Data());
        std::optional<GuestBlock> uniformClear;
        uniformClear.emplace(false);
        RunUniformSingleClear(*device, uniformClear->Data());
        std::optional<GuestBlock> uniformFill;
        uniformFill.emplace(false);
        RunUniformFillClear(*device, uniformFill->Data(), true);
        std::optional<GuestBlock> otherFill;
        otherFill.emplace(false);
        RunUniformFillClear(*device, otherFill->Data(), false);
        std::optional<GuestBlock> sampled;
        sampled.emplace(false);
        std::optional<GuestBlock> sampledOutput;
        sampledOutput.emplace(false);
        RunSingleKeysSampled(*device, sampled->Data(), sampledOutput->Data(), "unwatched");
        std::optional<GuestBlock> behind;
        behind.emplace(false);
        RunSampledKeysBehindKernel(*device, behind->Data());
        std::optional<GuestBlock> uniform;
        uniform.emplace(false);
        RunUniformKeysBehindKernel(*device, uniform->Data());
        std::optional<GuestBlock> chain;
        chain.emplace(false);
        RunMipmappedTarget(*device, chain->Data());
        std::optional<GuestBlock> clearChain;
        clearChain.emplace(false, false, MipDrawBlockBytes);
        RunMipmappedClearDraw(*device, clearChain->Data());
        std::optional<GuestBlock> pendingClear;
        pendingClear.emplace(false, false, MipDrawBlockBytes);
        RunMipmappedClearPendingClearFill(*device, pendingClear->Data());
        std::optional<GuestBlock> pendingUncompressed;
        pendingUncompressed.emplace(false, false, MipDrawBlockBytes);
        RunMipmappedClearPendingUncompressedFill(*device, pendingUncompressed->Data());
        std::optional<GuestBlock> pendingPartial;
        pendingPartial.emplace(false, false, MipDrawBlockBytes);
        RunMipmappedClearPendingPartialFill(*device, pendingPartial->Data());
        for (const auto scenario : {LevelKeys::BothCleared, LevelKeys::BothEliminated, LevelKeys::PartAndWhole, LevelKeys::ClearedOverPendingDraw}) {
            std::optional<GuestBlock> levelClears;
            levelClears.emplace(false, false, LevelClearsBlockBytes);
            RunMipmappedLevelClears(*device, levelClears->Data(), scenario);
        }
#ifdef _WIN32
        shared.emplace(true, true);
        RunSharedImport(*device, shared->Data());
        Run(*device, shared->Data());
#endif
        if (AgcDriver::GuestMemory::WriteWatched()) {
            watched.emplace(true);
            Run(*device, watched->Data());
            std::optional<GuestBlock> sampledWatched;
            sampledWatched.emplace(true);
            RunSingleKeysSampled(*device, sampledWatched->Data(), sampledOutput->Data(), "write-watched");
            std::optional<GuestBlock> uniformClearWatched;
            uniformClearWatched.emplace(true);
            RunUniformSingleClear(*device, uniformClearWatched->Data());
            std::optional<GuestBlock> uniformFillWatched;
            uniformFillWatched.emplace(true);
            RunUniformFillClear(*device, uniformFillWatched->Data(), true);
            std::optional<GuestBlock> otherFillWatched;
            otherFillWatched.emplace(true);
            RunUniformFillClear(*device, otherFillWatched->Data(), false);
#ifdef _WIN32
            std::optional<GuestBlock> uniformFillResident;
            uniformFillResident.emplace(true, false, BlockBytes, true);
            RunUniformFillClear(*device, uniformFillResident->Data(), true, true);
            std::optional<GuestBlock> otherFillResident;
            otherFillResident.emplace(true, false, BlockBytes, true);
            RunUniformFillClear(*device, otherFillResident->Data(), false, true);
            pendingSingle.emplace(true, true);
#else
            pendingSingle.emplace(true);
#endif
            RunSingleKeysOverPendingImage(*device, pendingSingle->Data(), sampledOutput->Data());
            for (const bool gpu : {false, true}) {
                for (const bool uniformSurface : {false, true}) {
                    std::optional<GuestBlock> gpuSingle;
#ifdef _WIN32
                    gpuSingle.emplace(true, true);
#else
                    gpuSingle.emplace(true);
#endif
                    RunGpuSingleKeys(*device, gpuSingle->Data(), uniformSurface, gpu);
                }
            }
            for (const bool submitted : {false, true}) {
                std::optional<GuestBlock> behindWriter;
#ifdef _WIN32
                behindWriter.emplace(true, true);
#else
                behindWriter.emplace(true);
#endif
                RunGpuSingleKeysBehindWriter(*device, behindWriter->Data(), submitted);
            }
            std::optional<GuestBlock> unalignedPitch;
#ifdef _WIN32
            unalignedPitch.emplace(true, true);
#else
            unalignedPitch.emplace(true);
#endif
            RunSingleKeysUnalignedPitch(*device, unalignedPitch->Data());
            std::optional<GuestBlock> oversizedMip;
#ifdef _WIN32
            oversizedMip.emplace(true, true);
#else
            oversizedMip.emplace(true);
#endif
            RunSingleKeysOversizedMip(*device, oversizedMip->Data());
            for (const auto pending : {SingleKeyPending::Writer, SingleKeyPending::UnitShadow}) {
                if (pending == SingleKeyPending::UnitShadow && !AgcDriver::Graphics::UnitShadowEnabled()) {
                    std::puts("unit shadows are off: the comp-to-single oversized unit shadow case is skipped");
                    continue;
                }
                std::optional<GuestBlock> oversizedSplittable;
#ifdef _WIN32
                oversizedSplittable.emplace(true, true, ShapeBlockBytes);
#else
                oversizedSplittable.emplace(true, false, ShapeBlockBytes);
#endif
                RunSingleKeysOversizedSplittableMip(*device, oversizedSplittable->Data(), pending);
            }
            constexpr std::array singleKeyShapes{
                SingleKeyShape{1, 1, 1, SingleKeyPending::Writer},
                SingleKeyShape{Format16Unorm, 2, 1, SingleKeyPending::Writer},
                SingleKeyShape{71, 8, 1, SingleKeyPending::Writer},
                SingleKeyShape{77, 16, 1, SingleKeyPending::Writer},
                SingleKeyShape{Format8888Unorm, 4, 8, SingleKeyPending::Writer},
                SingleKeyShape{Format8888Unorm, 4, 1, SingleKeyPending::UnitShadow},
            };
            for (const auto& shape : singleKeyShapes) {
                if (shape.pending == SingleKeyPending::UnitShadow && !AgcDriver::Graphics::UnitShadowEnabled()) {
                    std::puts("unit shadows are off: the comp-to-single unit shadow case is skipped");
                    continue;
                }
                std::array<std::vector<std::uint8_t>, 2> results;
                for (const bool gpu : {false, true}) {
                    std::optional<GuestBlock> shaped;
#ifdef _WIN32
                    shaped.emplace(true, true, ShapeBlockBytes);
#else
                    shaped.emplace(true, false, ShapeBlockBytes);
#endif
                    results[gpu] = RunSingleKeyShape(*device, shaped->Data(), shape, gpu);
                }
                Require(results[0] == results[1], "comp-to-single keys: the GPU expansion of a " + std::to_string(shape.elementBytes) + "-byte surface differs from the CPU expansion");
            }
#ifndef _WIN32
            window.emplace(true);
            RunImportWindow(*device, window->Data());
#else
            hinted.emplace(true);
            RunHintedImport(*device, hinted->Data());
#endif
        } else {
            std::puts("guest memory has no write watch: a write-watched surface is not tested");
        }
        std::puts("DCC keys first write tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
