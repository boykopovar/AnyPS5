#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PlaceholderImages.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "VulkanTestDevice.hpp"
#include "ImageTableAbi.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using namespace AgcDriver::Graphics;

constexpr std::uint32_t Side = 64;
constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t AllocationBytes = 2 * BlockBytes;

class GuestBlock {
public:
    explicit GuestBlock(std::size_t bytes = AllocationBytes) : bytes(bytes) {
#ifdef _WIN32
        data = GuestArena::GuestArenaAllocate_nid_postfix(bytes, BlockBytes);
        if (data != nullptr) GuestArena::GuestArenaCommit_nid_postfix(data, bytes, PAGE_READWRITE, bytes);
#else
        void* mapped = mmap(nullptr, bytes + BlockBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + BlockBytes - 1) & ~(static_cast<std::uintptr_t>(BlockBytes) - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + bytes != begin + bytes + BlockBytes) munmap(reinterpret_cast<void*>(aligned + bytes), begin + BlockBytes - aligned);
            data = reinterpret_cast<void*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(data, bytes);
        }
#endif
        Require(data != nullptr, "cannot allocate tracked image memory");
        std::memset(data, 0, bytes);
        GuestAllocations::Mutation().Add(data, bytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(data);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(data, bytes);
        GuestArena::GuestArenaRelease_nid_postfix(data, bytes);
#else
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(data, bytes);
        munmap(data, bytes);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;
    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(data); }

private:
    std::size_t bytes;
    void* data = nullptr;
};

template<typename TCall>
void RequireColorGuard(TCall&& call, const char* failure) {
    bool guarded = false;
    try {
        call();
    } catch (const std::runtime_error& error) {
        const std::string_view text(error.what());
        guarded = text.find("multisampled color target") != std::string_view::npos || text.find("the FMASK of EQAA color target") != std::string_view::npos;
        if (!guarded) throw;
    }
    Require(guarded, failure);
}

void CheckCachedImage(AgcDriver::VulkanDevice& device, bool sampled, bool draw) {
    std::printf("checking %s %s image reuse\n", draw ? "draw" : "compute", sampled ? "sampled" : "storage");
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    GuestBlock block;
    struct Cleanup {
        VkDevice device;
        ~Cleanup() {
            ClearMultisampleTargets(device);
            ClearCachedTextures(device);
        }
    } cleanup{context.device};
    const auto address = block.Address();
    ShaderRecompiler::DescriptorBinding binding{};
    binding.kind = sampled ? ShaderRecompiler::DescriptorKind::SampledImage : ShaderRecompiler::DescriptorKind::StorageImage;
    binding.role = ShaderRecompiler::DescriptorRole::GuestImages;
    binding.binding = (sampled ? ShaderRecompiler::RuntimeAbi::FirstImageBinding : ShaderRecompiler::RuntimeAbi::FirstStorageImageBinding) + PlaceholderDimensionsPerClass + 2u;
    binding.count = 1;
    binding.imageShape = ShaderRecompiler::DescriptorImageShape::Image2D;
    binding.imageWritten = {false};
    binding.imageSamplers = {0u};
    binding.guestDescriptor = {static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (20u << 20u) | (((Side - 1u) & 3u) << 30u), ((Side - 1u) >> 2u) | ((Side - 1u) << 14u), 0xfacu | (9u << 28u), 0u, 0u, 0u, 0u};
    ShaderRecompiler::RecompileResult vertex;
    ShaderRecompiler::RecompileResult program;
    program.bindings.push_back(binding);
    const CompiledShader shader{draw ? ShaderRecompiler::ShaderStage::Fragment : ShaderRecompiler::ShaderStage::Compute, &program, 0};
    const std::array<CompiledShader, 2> stages{{{ShaderRecompiler::ShaderStage::Vertex, &vertex, 0}, shader}};
    const auto build = [&] {
        if (draw) return std::make_unique<ShaderResources>(context, stages, ColorTarget{}, 0, 0, 0);
        return std::make_unique<ShaderResources>(context, shader);
    };
    auto resources = build();
    Require(resources->Reusable(), "the ordinary image resources are not reusable");
    const auto revalidate = [&](ShaderResources::ProofReport* report = nullptr) {
        return draw ? resources->Revalidate(stages, report) : resources->Revalidate(shader, report);
    };
    ShaderResources::ProofReport proof;
    const bool watchedBeforeProof = AgcDriver::GuestMemory::Watched(address, Side * Side * 4u);
    Require(revalidate(&proof), "the unchanged image resources failed their initial proof");
    if (std::getenv("APS5_NO_FAST_REVALIDATE") == nullptr) {
        if (watchedBeforeProof && AgcDriver::GuestMemory::Watched(address, Side * Side * 4u)) Require(proof.path == ShaderResources::ProofPath::Fast, "the fixture did not exercise the fast image proof");
        else std::puts("image memory is compared, not watched: fast image proof not tested; checking the image guards through the full proof");
    }
    ColorTarget target{};
    target.address = address + BlockBytes;
    target.surfaceAddress = target.address;
    target.extent = {Side, Side};
    target.surfaceExtent = target.extent;
    target.format = VK_FORMAT_R8G8B8A8_UNORM;
    target.tileMode = ColorTileMode::RenderTarget;
    target.elementBytes = 4;
    target.bytes = Side * Side * 4u;
    target.samples = 4;
    Require(MultisampleTargetView(context, target) != VK_NULL_HANDLE, "the disjoint multisample target has no view");
    device.SubmitRecorded(true);
    device.WaitIdle();
    Require(revalidate(), "a disjoint multisample target prevented image reuse");
    target.address = address;
    target.surfaceAddress = address;
    Require(MultisampleTargetView(context, target) != VK_NULL_HANDLE, "the overlapping multisample target has no view");
    device.SubmitRecorded(true);
    device.WaitIdle();
    RequireColorGuard([&] { revalidate(); }, "a cached image access accepted memory owned by a multisampled color target");
    RequireColorGuard([&] { build(); }, "a fresh image access accepted memory owned by a multisampled color target");
    ClearMultisampleTargets(context.device);
    Require(revalidate(), "retiring the multisample targets did not restore image reuse");
}

ColorTarget MultisampleTargetAt(std::uint64_t address) {
    ColorTarget target{};
    target.address = address;
    target.surfaceAddress = address;
    target.extent = {Side, Side};
    target.surfaceExtent = target.extent;
    target.format = VK_FORMAT_R8G8B8A8_UNORM;
    target.tileMode = ColorTileMode::RenderTarget;
    target.elementBytes = 4;
    target.bytes = Side * Side * 4u;
    target.samples = 4;
    return target;
}

bool HostOnly(std::uint64_t address) {
    return !HostOnlySampleRanges(address, BlockBytes).empty();
}

struct BufferUse {
    std::size_t offset;
    std::size_t bytes;
    ShaderRecompiler::ElementFlags written = {true};
    ShaderRecompiler::ElementFlags read = {false};
    ShaderRecompiler::ElementFlags atomic = {false};
};

void CheckStoredBuffers(AgcDriver::VulkanDevice& device, bool draw, const char* name, const std::vector<BufferUse>& uses, std::uint32_t drawn, bool claimed, bool eqaa = false) {
    std::printf("checking %s over %u %s 4x targets of a %s\n", name, drawn, eqaa ? "EQAA" : "compressed", draw ? "draw" : "dispatch");
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    GuestBlock block(6 * BlockBytes);
    struct Cleanup {
        VkDevice device;
        ~Cleanup() {
            ClearMultisampleTargets(device);
            ClearCachedTextures(device);
        }
    } cleanup{context.device};
    std::vector<ColorTarget> compressed;
    for (std::uint32_t index = 0; index < drawn; ++index) {
        auto target = MultisampleTargetAt(block.Address() + (1u + 2u * index) * BlockBytes);
        if (eqaa) {
            target.eqaaFragments = 2;
            target.fmaskAddress = target.address + BlockBytes;
        } else {
            target.dccAddress = target.address + BlockBytes;
            target.dccPipeAligned = true;
            std::memset(reinterpret_cast<void*>(target.dccAddress), 0xc0, MultisampledDccBytes(target));
        }
        compressed.push_back(target);
    }
    ShaderRecompiler::RecompileResult vertex;
    ShaderRecompiler::RecompileResult program;
    for (const auto& use : uses) {
        ShaderRecompiler::DescriptorBinding binding{};
        binding.kind = ShaderRecompiler::DescriptorKind::StorageBuffer;
        binding.role = ShaderRecompiler::DescriptorRole::GuestBuffers;
        binding.binding = static_cast<std::uint32_t>(program.bindings.size());
        binding.count = 1;
        binding.bufferWritten = use.written;
        binding.bufferRead = use.read;
        binding.bufferAtomic = use.atomic;
        const auto address = block.Address() + use.offset;
        binding.guestDescriptor = {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u) & 0xffffu, static_cast<std::uint32_t>(use.bytes), 0x31000000u};
        program.bindings.push_back(binding);
    }
    const CompiledShader shader{draw ? ShaderRecompiler::ShaderStage::Fragment : ShaderRecompiler::ShaderStage::Compute, &program, 0};
    const std::array<CompiledShader, 2> stages{{{ShaderRecompiler::ShaderStage::Vertex, &vertex, 0}, shader}};
    const auto build = [&] {
        if (draw) return std::make_unique<ShaderResources>(context, stages, ColorTarget{}, 0, 0, 0);
        return std::make_unique<ShaderResources>(context, shader);
    };
    const auto resources = build();
    std::vector<std::shared_ptr<void>> owners(compressed.size());
    const auto drawTargets = [&] {
        for (std::size_t index = 0; index < compressed.size(); ++index) Require(MultisampleTargetView(context, compressed[index], owners[index]) != VK_NULL_HANDLE, "a compressed multisample target under the buffers has no view");
        device.SubmitRecorded(true);
        device.WaitIdle();
    };
    const auto requireHeld = [&](bool held, const char* failure) {
        for (const auto& target : compressed) Require(HostOnly(target.address) == held && HostOnly(target.address + BlockBytes) == held, failure);
    };
    drawTargets();
    requireHeld(true, "a drawn compressed 4x target does not report host-only samples");
    {
        const DrawMultisampleAttachments attached(owners);
        RequireColorGuard([&] { resources->RequireGuestBuffers(); }, "buffers over the memory of the draw's own 4x targets were accepted");
        requireHeld(true, "a refused buffer access retired the draw's own 4x targets");
    }
    if (!claimed) {
        RequireColorGuard([&] { resources->RequireGuestBuffers(); }, "cached buffers that do not store over the color of every 4x target they reach were accepted");
        requireHeld(true, "a refused cached buffer access retired a 4x target");
        RequireColorGuard([&] { build(); }, "fresh buffers that do not store over the color of every 4x target they reach were accepted");
        requireHeld(true, "a refused fresh buffer access retired a 4x target");
        return;
    }
    resources->RequireGuestBuffers();
    requireHeld(false, "a 4x target that a cached buffer stores over is still guarded");
    drawTargets();
    requireHeld(true, "a 4x target drawn again after a store is not guarded");
    static_cast<void>(build());
    requireHeld(false, "a 4x target that a fresh buffer stores over is still guarded");
    if (draw) return;
    drawTargets();
    gpu.unlock();
    Require(!AgcDriver::GuestMemory::GpuMutex().HeldByThisThread(), "the first stage of a dispatch build was checked with the device lock held");
    ShaderResources deferred(context, shader, {}, true);
    gpu.lock();
    requireHeld(true, "the stage of a dispatch build that runs without the device lock retired a 4x target");
    deferred.Complete();
    requireHeld(false, "a 4x target that a completed dispatch build stores over is still guarded");
}

void CheckStoredImage(AgcDriver::VulkanDevice& device, bool draw, ShaderRecompiler::ElementFlags written, bool fmask) {
    const bool stores = written.empty() || written[0];
    std::printf("checking a %s storage image %s over %s\n", draw ? "draw" : "compute", written.empty() ? "of unknown use" : stores ? "store" : "read", fmask ? "a one-fragment target's FMASK" : "part of a 4x target");
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    GuestBlock block(3 * BlockBytes);
    struct Cleanup {
        VkDevice device;
        ~Cleanup() {
            ClearMultisampleTargets(device);
            ClearCachedTextures(device);
        }
    } cleanup{context.device};
    const auto target = MultisampleTargetAt(block.Address() + BlockBytes);
    const auto image = target.address - Side * Side * 2u;
    ShaderRecompiler::DescriptorBinding binding{};
    binding.kind = ShaderRecompiler::DescriptorKind::StorageImage;
    binding.role = ShaderRecompiler::DescriptorRole::GuestImages;
    binding.binding = ShaderRecompiler::RuntimeAbi::FirstStorageImageBinding + PlaceholderDimensionsPerClass + 2u;
    binding.count = 1;
    binding.imageShape = ShaderRecompiler::DescriptorImageShape::Image2D;
    binding.imageWritten = std::move(written);
    binding.imageSamplers = {0u};
    binding.guestDescriptor = {static_cast<std::uint32_t>(image >> 8u), static_cast<std::uint32_t>((image >> 40u) & 0xffu) | (20u << 20u) | (((Side - 1u) & 3u) << 30u), ((Side - 1u) >> 2u) | ((Side - 1u) << 14u), 0xfacu | (9u << 28u), 0u, 0u, 0u, 0u};
    ShaderRecompiler::RecompileResult vertex;
    ShaderRecompiler::RecompileResult program;
    program.bindings.push_back(binding);
    const CompiledShader shader{draw ? ShaderRecompiler::ShaderStage::Fragment : ShaderRecompiler::ShaderStage::Compute, &program, 0};
    const std::array<CompiledShader, 2> stages{{{ShaderRecompiler::ShaderStage::Vertex, &vertex, 0}, shader}};
    const auto build = [&] {
        if (draw) return std::make_unique<ShaderResources>(context, stages, ColorTarget{}, 0, 0, 0);
        return std::make_unique<ShaderResources>(context, shader);
    };
    auto resources = build();
    Require(resources->Reusable(), "the storage image resources are not reusable");
    const auto revalidate = [&] { return draw ? resources->Revalidate(stages) : resources->Revalidate(shader); };
    Require(revalidate(), "the unchanged storage image resources failed their initial proof");
    const auto drawTarget = [&] {
        if (fmask) {
            auto oneFragment = target;
            oneFragment.samples = 1;
            oneFragment.coverageSamples = 4;
            oneFragment.fmaskAddress = target.address;
            GuardOneFragmentFmask(context, oneFragment);
            return;
        }
        Require(MultisampleTargetView(context, target) != VK_NULL_HANDLE, "the overlapped multisample target has no view");
        device.SubmitRecorded(true);
        device.WaitIdle();
    };
    const auto requireGuarded = [&](const char* failure) {
        bool refused = false;
        try {
            RequireNoMultisampleColorTarget(target.address + BlockBytes / 2u, 4096u, "a CPU read");
        } catch (const std::runtime_error& error) {
            refused = std::string_view(error.what()).find(fmask ? "FMASK" : "multisampled color target") != std::string_view::npos;
            if (!refused) throw;
        }
        Require(refused, failure);
    };
    const auto requireRefused = [&](auto&& call, const char* failure) {
        bool refused = false;
        try {
            call();
        } catch (const std::runtime_error& error) {
            refused = std::string_view(error.what()).find(fmask ? "FMASK" : "multisampled color target") != std::string_view::npos;
            if (!refused) throw;
        }
        Require(refused, failure);
    };
    drawTarget();
    requireGuarded("the overlapped target is not guarded before the store");
    std::array<std::byte, 4> baseline{};
    requireRefused([&] { AgcDriver::GuestMemory::ReadCommittedCheckedUnsynced(target.address + BlockBytes / 2u, baseline); }, "depth baseline observation accepted an unclaimed multisample range");
    if (!stores || fmask) {
        requireRefused([&] { revalidate(); }, "a cached storage image that does not store over the guarded memory was accepted");
        requireRefused([&] { build(); }, "a fresh storage image that does not store over the guarded memory was accepted");
        requireGuarded("a refused storage image access retired the guard");
        return;
    }
    Require(HostOnly(target.address), "the drawn 4x target does not report host-only samples");
    Require(revalidate(), "a cached store over part of a 4x target's memory was refused");
    Require(!HostOnly(target.address), "a 4x target that a cached store claimed is still guarded");
    RequireNoMultisampleColorTarget(target.address + BlockBytes / 2u, 4096u, "a CPU read");
    drawTarget();
    requireGuarded("a 4x target drawn again after a store is not guarded");
    static_cast<void>(build());
    Require(!HostOnly(target.address), "a 4x target that a fresh store claimed is still guarded");
    drawTarget();
    requireGuarded("a 4x target drawn again after a fresh store is not guarded");
}

std::vector<std::uint32_t> LevelTexels(const Context& context, VkImage image, std::uint32_t level, std::uint32_t side) {
    std::vector<std::uint32_t> texels(std::size_t{side} * side);
    Buffer readback(context, texels.size() * sizeof(std::uint32_t), VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    CommandBatch batch(context);
    const auto barrier = [&](VkPipelineStageFlags source, VkAccessFlags written, VkPipelineStageFlags target, VkAccessFlags read) {
        const VkMemoryBarrier memory{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, written, read};
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(batch.Handle(), source, target, 0u, 1u, &memory, 0u, nullptr, 0u, nullptr);
    };
    barrier(VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0u, 1u};
    copy.imageExtent = {side, side, 1u};
    context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(batch.Handle(), image, VK_IMAGE_LAYOUT_GENERAL, readback.Handle(), 1u, &copy);
    barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
    batch.SubmitAndWait();
    std::memcpy(texels.data(), readback.Bytes().data(), texels.size() * sizeof(std::uint32_t));
    return texels;
}

void CheckStoredLevel(AgcDriver::VulkanDevice& device, bool draw, bool compressed) {
    std::printf("checking a %s store to level 0 of an image whose level 1 a %s 4x target covers\n", draw ? "draw" : "compute", compressed ? "compressed" : "plain");
    constexpr std::uint32_t side = 256u;
    constexpr std::uint32_t swizzle = 27u;
    constexpr std::uint32_t lastLevel = 2u;
    constexpr std::uint32_t blocks = 8u;
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    GuestBlock block(blocks * BlockBytes);
    struct Cleanup {
        VkDevice device;
        ~Cleanup() {
            ClearMultisampleTargets(device);
            ClearCachedTextures(device);
        }
    } cleanup{context.device};
    const auto image = block.Address();
    ShaderRecompiler::DescriptorBinding binding{};
    binding.kind = ShaderRecompiler::DescriptorKind::StorageImage;
    binding.role = ShaderRecompiler::DescriptorRole::GuestImages;
    binding.binding = ShaderRecompiler::RuntimeAbi::FirstStorageImageBinding + PlaceholderDimensionsPerClass + 2u;
    binding.count = 1;
    binding.imageShape = ShaderRecompiler::DescriptorImageShape::Image2D;
    binding.imageWritten = {true};
    binding.imageSamplers = {0u};
    binding.guestDescriptor = {static_cast<std::uint32_t>(image >> 8u), static_cast<std::uint32_t>((image >> 40u) & 0xffu) | (20u << 20u) | (((side - 1u) & 3u) << 30u), ((side - 1u) >> 2u) | ((side - 1u) << 14u), 0xfacu | (lastLevel << 16u) | (swizzle << 20u) | (9u << 28u), 0u, lastLevel << 4u, 0u, 0u};
    const auto geometry = DescribeSurface(DecodeTextureResource(binding.guestDescriptor));
    Require(geometry.mips.size() == lastLevel + 1u && geometry.guestBytes == 6u * BlockBytes && geometry.mips[1].tiledOffset == BlockBytes && geometry.mips[0].tiledOffset == 2u * BlockBytes, "the image does not hold its smaller levels in the two blocks before level 0");
    auto target = MultisampleTargetAt(image + geometry.mips[1].tiledOffset);
    if (compressed) {
        target.dccAddress = image + (blocks - 1u) * BlockBytes;
        target.dccPipeAligned = true;
    }
    ShaderRecompiler::RecompileResult vertex;
    ShaderRecompiler::RecompileResult program;
    program.bindings.push_back(binding);
    const CompiledShader shader{draw ? ShaderRecompiler::ShaderStage::Fragment : ShaderRecompiler::ShaderStage::Compute, &program, 0};
    const std::array<CompiledShader, 2> stages{{{ShaderRecompiler::ShaderStage::Vertex, &vertex, 0}, shader}};
    const auto build = [&] {
        if (draw) return std::make_unique<ShaderResources>(context, stages, ColorTarget{}, 0, 0, 0);
        return std::make_unique<ShaderResources>(context, shader);
    };
    const auto drawTarget = [&](std::uint32_t value) {
        if (!compressed) {
            PrepareMultisampleTargetForDraw_nid_no_patch(context, target);
            Require(MultisampledColorFillAbsorbs(target.address, BlockBytes, value), "a fill of the whole 4x target was not absorbed");
            NoteColorMetadataFill(target.address, BlockBytes, value);
        }
        Require(MultisampleTargetView(context, target) != VK_NULL_HANDLE, "the overlapped multisample target has no view");
        device.SubmitRecorded(true);
        device.WaitIdle();
        Require(HostOnly(target.address), "the 4x target under level 1 does not report host-only samples");
    };
    const auto requirePublished = [&](std::uint32_t value, const std::string& what) {
        Require(!HostOnly(target.address), what + " left the samples of the 4x target under level 1 unpublished");
        std::vector<std::uint32_t> words(BlockBytes / sizeof(std::uint32_t));
        AgcDriver::GuestMemory::Read(target.address, std::as_writable_bytes(std::span(words)));
        Require(std::ranges::all_of(words, [&](std::uint32_t word) { return word == value; }), what + " did not store the samples of the 4x target under level 1");
    };
    if (compressed) {
        drawTarget(0u);
        RequireColorGuard([&] { build(); }, "a fresh store to level 0 was accepted over a compressed 4x target under level 1");
        Require(HostOnly(target.address), "a refused store to level 0 retired the compressed 4x target under level 1");
        return;
    }
    drawTarget(0x40302010u);
    auto resources = build();
    requirePublished(0x40302010u, "a fresh store to level 0");
    Require(resources->Reusable(), "the storage image resources are not reusable");
    const auto stored = CachedStorageSurface(context, DecodeTextureResource(binding.guestDescriptor));
    Require(stored != nullptr, "the stored image is not cached");
    const auto requireLevel = [&](std::uint32_t value, const std::string& what) {
        device.SubmitRecorded(true);
        device.WaitIdle();
        const auto texels = LevelTexels(context, stored->Image(), 1u, side / 2u);
        Require(std::ranges::all_of(texels, [&](std::uint32_t texel) { return texel == value; }), what + " left level 1 of its image without the published samples");
    };
    requireLevel(0x40302010u, "a fresh store to level 0");
    drawTarget(0x80706050u);
    Require(draw ? resources->Revalidate(stages) : resources->Revalidate(shader), "a cached store to level 0 was refused over a published 4x target under level 1");
    requirePublished(0x80706050u, "a cached store to level 0");
    requireLevel(0x80706050u, "a cached store to level 0");
}

void CheckRepeatedSurface(AgcDriver::VulkanDevice& device) {
    std::puts("checking a repeated single-sample surface over a plain 4x target");
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    GuestBlock block;
    struct Cleanup {
        VkDevice device;
        ~Cleanup() {
            ClearMultisampleTargets(device);
            ClearCachedTextures(device);
        }
    } cleanup{context.device};
    const auto target = MultisampleTargetAt(block.Address());
    GuestTextureResource surface{};
    surface.baseAddress = block.Address();
    surface.width = surface.height = 2u * Side;
    surface.mipCount = surface.allocatedMipCount = 1u;
    surface.dimension = TextureDimension::k2D;
    surface.tileMode = TextureTileMode::kR64KBX;
    surface.format = 56u;
    const auto stored = CachedStorageSurface(context, surface);
    Require(stored != nullptr && RepeatStorageSurface(context, surface, stored) == stored, "the repeated surface was not found before the 4x target");
    constexpr std::uint32_t value = 0x40302010u;
    PrepareMultisampleTargetForDraw_nid_no_patch(context, target);
    Require(MultisampledColorFillAbsorbs(target.address, BlockBytes, value), "a fill of the whole 4x target was not absorbed");
    NoteColorMetadataFill(target.address, BlockBytes, value);
    Require(MultisampleTargetView(context, target) != VK_NULL_HANDLE && HostOnly(target.address), "the 4x target over the repeated surface does not report host-only samples");
    static_cast<void>(RepeatStorageSurface(context, surface, stored));
    Require(!HostOnly(target.address), "a repeated surface left the samples of the 4x target under it unpublished");
    device.SubmitRecorded(true);
    device.WaitIdle();
    const auto texels = LevelTexels(context, stored->Image(), 0u, surface.width);
    Require(std::ranges::all_of(texels, [](std::uint32_t texel) { return texel == value; }), "a repeated surface does not hold the published samples");
}

void CheckStoredVolume(AgcDriver::VulkanDevice& device, bool draw, std::uint32_t swizzle, const std::vector<std::uint32_t>& guardedBlocks, bool stores, bool claimed) {
    std::printf("checking a %s volume %s in swizzle mode %u over a 4x target in each of the blocks", draw ? "draw" : "compute", stores ? "store" : "read", swizzle);
    for (const auto guardedBlock : guardedBlocks) std::printf(" %u", guardedBlock);
    std::puts("");
    constexpr std::uint32_t height = 48u;
    constexpr std::uint32_t depth = 40u;
    constexpr std::uint32_t blocks = 12u;
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    GuestBlock block(blocks * BlockBytes);
    struct Cleanup {
        VkDevice device;
        ~Cleanup() {
            ClearMultisampleTargets(device);
            ClearCachedTextures(device);
        }
    } cleanup{context.device};
    const auto address = block.Address();
    ShaderRecompiler::DescriptorBinding binding{};
    binding.kind = ShaderRecompiler::DescriptorKind::StorageImage;
    binding.role = ShaderRecompiler::DescriptorRole::GuestImages;
    binding.binding = ShaderRecompiler::RuntimeAbi::FirstStorageImageBinding + PlaceholderDimensionsPerClass + 2u;
    binding.count = 1;
    binding.imageShape = ShaderRecompiler::DescriptorImageShape::Image3D;
    binding.imageWritten = {stores};
    binding.imageSamplers = {0u};
    binding.guestDescriptor = {static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (20u << 20u) | (((Side - 1u) & 3u) << 30u), ((Side - 1u) >> 2u) | ((height - 1u) << 14u), 0xfacu | (swizzle << 20u) | (10u << 28u), depth - 1u, 0u, 0u, 0u};
    const auto geometry = DescribeSurface(DecodeTextureResource(binding.guestDescriptor));
    Require(geometry.thick && geometry.blockDepth == 16u && geometry.mips[0].blocksPerRow == 2u && geometry.guestBytes == blocks * BlockBytes, "the volume does not span three slabs of 2x2 thick 64 KiB blocks");
    ShaderRecompiler::RecompileResult vertex;
    ShaderRecompiler::RecompileResult program;
    program.bindings.push_back(binding);
    const CompiledShader shader{draw ? ShaderRecompiler::ShaderStage::Fragment : ShaderRecompiler::ShaderStage::Compute, &program, 0};
    const std::array<CompiledShader, 2> stages{{{ShaderRecompiler::ShaderStage::Vertex, &vertex, 0}, shader}};
    const auto build = [&] {
        if (draw) return std::make_unique<ShaderResources>(context, stages, ColorTarget{}, 0, 0, 0);
        return std::make_unique<ShaderResources>(context, shader);
    };
    auto resources = build();
    Require(resources->Reusable(), "the volume resources are not reusable");
    const auto revalidate = [&] { return draw ? resources->Revalidate(stages) : resources->Revalidate(shader); };
    Require(revalidate(), "the unchanged volume resources failed their initial proof");
    std::vector<ColorTarget> targets;
    for (const auto guardedBlock : guardedBlocks) targets.push_back(MultisampleTargetAt(address + guardedBlock * BlockBytes));
    const auto drawTargets = [&] {
        for (const auto& target : targets) {
            Require(MultisampleTargetView(context, target) != VK_NULL_HANDLE, "the multisample target over the volume has no view");
            device.SubmitRecorded(true);
            device.WaitIdle();
            Require(HostOnly(target.address), "the 4x target drawn over the volume does not report host-only samples");
        }
    };
    const auto requireGuarded = [&](const char* failure) {
        for (const auto& target : targets) RequireColorGuard([&] { RequireNoMultisampleColorTarget(target.address, BlockBytes, "a CPU read"); }, failure);
    };
    const auto requireRetired = [&](const char* failure) {
        for (const auto& target : targets) Require(!HostOnly(target.address), failure);
    };
    drawTargets();
    if (!claimed) {
        RequireColorGuard([&] { revalidate(); }, "a cached volume that writes no whole block of a 4x target's memory was accepted");
        requireGuarded("a refused cached volume access left a 4x target claimed or retired");
        RequireColorGuard([&] { build(); }, "a fresh volume that writes no whole block of a 4x target's memory was accepted");
        requireGuarded("a refused fresh volume access left a 4x target claimed or retired");
        return;
    }
    Require(revalidate(), "a cached volume store over a 4x target's memory was refused");
    requireRetired("a 4x target that a cached volume store claimed is still guarded");
    drawTargets();
    static_cast<void>(build());
    requireRetired("a 4x target that a fresh volume store claimed is still guarded");
}

void CheckRefusedVolumeStore(AgcDriver::VulkanDevice& device, bool draw) {
    std::printf("checking a refused %s store to a block-compressed volume over a 4x target\n", draw ? "draw" : "compute");
    constexpr std::uint32_t side = 128u;
    constexpr std::uint32_t depth = 16u;
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    GuestBlock block(2 * BlockBytes);
    struct Cleanup {
        VkDevice device;
        ~Cleanup() {
            ClearMultisampleTargets(device);
            ClearCachedTextures(device);
        }
    } cleanup{context.device};
    const auto address = block.Address();
    ShaderRecompiler::DescriptorBinding binding{};
    binding.kind = ShaderRecompiler::DescriptorKind::StorageImage;
    binding.role = ShaderRecompiler::DescriptorRole::GuestImages;
    binding.binding = ShaderRecompiler::RuntimeAbi::FirstStorageImageBinding + PlaceholderDimensionsPerClass + 2u;
    binding.count = 1;
    binding.imageShape = ShaderRecompiler::DescriptorImageShape::Image3D;
    binding.imageWritten = {true};
    binding.imageSamplers = {0u};
    binding.guestDescriptor = {static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (169u << 20u) | (((side - 1u) & 3u) << 30u), ((side - 1u) >> 2u) | ((side - 1u) << 14u), 0xfacu | (9u << 20u) | (10u << 28u), depth - 1u, 0u, 0u, 0u};
    const auto resource = DecodeTextureResource(binding.guestDescriptor);
    const auto geometry = DescribeSurface(resource);
    Require(IsBlockCompressed(resource.format) && geometry.thick && geometry.guestBytes == 2u * BlockBytes, "the block-compressed volume does not span two thick 64 KiB blocks");
    ShaderRecompiler::RecompileResult vertex;
    ShaderRecompiler::RecompileResult program;
    program.bindings.push_back(binding);
    const CompiledShader shader{draw ? ShaderRecompiler::ShaderStage::Fragment : ShaderRecompiler::ShaderStage::Compute, &program, 0};
    const std::array<CompiledShader, 2> stages{{{ShaderRecompiler::ShaderStage::Vertex, &vertex, 0}, shader}};
    const auto target = MultisampleTargetAt(address);
    Require(MultisampleTargetView(context, target) != VK_NULL_HANDLE, "the multisample target over the block-compressed volume has no view");
    device.SubmitRecorded(true);
    device.WaitIdle();
    bool refused = false;
    try {
        if (draw) static_cast<void>(std::make_unique<ShaderResources>(context, stages, ColorTarget{}, 0, 0, 0));
        else static_cast<void>(std::make_unique<ShaderResources>(context, shader));
    } catch (const std::runtime_error& error) {
        refused = std::string_view(error.what()).find("storage image") != std::string_view::npos;
        if (!refused) throw;
    }
    Require(refused, "a store to a block-compressed volume was accepted");
    RequireColorGuard([&] { RequireNoMultisampleColorTarget(target.address, BlockBytes, "a CPU read"); }, "a refused store to a block-compressed volume left the 4x target under it claimed or retired");
}

struct PartialImage {
    std::uint32_t swizzle;
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t slices;
    std::uint32_t guardedBlock;
    ShaderRecompiler::DescriptorImageShape shape;
    std::uint32_t firstSlice = 0u;
};

void CheckPartlyStoredBlock(AgcDriver::VulkanDevice& device, bool draw, const PartialImage& stored, bool stores) {
    const bool volume = stored.shape == ShaderRecompiler::DescriptorImageShape::Image3D;
    const bool oneSlice = stored.shape == ShaderRecompiler::DescriptorImageShape::Image2D;
    std::printf("checking a %s %s of %s of a %ux%u %s of the slices %u to %u in swizzle mode %u over a compressed 4x target in block %u\n", draw ? "draw" : "compute", stores ? "store" : "read", oneSlice ? "the first slice" : "every slice", stored.width, stored.height, volume ? "volume" : "image", stored.firstSlice, stored.slices - 1u, stored.swizzle, stored.guardedBlock);
    constexpr std::uint32_t blocks = 4u;
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    GuestBlock block((blocks + 2u) * BlockBytes);
    struct Cleanup {
        VkDevice device;
        ~Cleanup() {
            ClearMultisampleTargets(device);
            ClearCachedTextures(device);
        }
    } cleanup{context.device};
    const auto address = block.Address();
    const auto width = stored.width - 1u;
    const auto height = stored.height - 1u;
    const bool slices = stored.slices > 1u;
    ShaderRecompiler::DescriptorBinding binding{};
    binding.kind = ShaderRecompiler::DescriptorKind::StorageImage;
    binding.role = ShaderRecompiler::DescriptorRole::GuestImages;
    binding.binding = ShaderRecompiler::RuntimeAbi::FirstStorageImageBinding + PlaceholderDimensionsPerClass + 2u;
    binding.count = 1;
    binding.imageShape = stored.shape;
    binding.imageWritten = {stores};
    binding.imageSamplers = {0u};
    binding.guestDescriptor = {static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (20u << 20u) | ((width & 3u) << 30u), (width >> 2u) | (height << 14u), 0xfacu | (stored.swizzle << 20u) | ((volume ? 10u : slices ? 13u : 9u) << 28u), (stored.slices - 1u) | (stored.firstSlice << 16u), 0u, 0u, 0u};
    const auto resource = DecodeTextureResource(binding.guestDescriptor);
    const auto geometry = DescribeSurface(resource);
    Require(!geometry.thick && geometry.layers == stored.slices && !geometry.mips[0].tail && geometry.guestBytes == blocks * BlockBytes, "the image does not span four thin 64 KiB blocks");
    for (const auto& [begin, end] : CoveredMipBytes(resource.tileMode, 4u, geometry.mips[0])) Require(slices || stored.guardedBlock < begin / BlockBytes || stored.guardedBlock >= end / BlockBytes, "the image fills the whole block the 4x target covers");
    ShaderRecompiler::RecompileResult vertex;
    ShaderRecompiler::RecompileResult program;
    program.bindings.push_back(binding);
    const CompiledShader shader{draw ? ShaderRecompiler::ShaderStage::Fragment : ShaderRecompiler::ShaderStage::Compute, &program, 0};
    const std::array<CompiledShader, 2> stages{{{ShaderRecompiler::ShaderStage::Vertex, &vertex, 0}, shader}};
    const auto build = [&] {
        if (draw) return std::make_unique<ShaderResources>(context, stages, ColorTarget{}, 0, 0, 0);
        return std::make_unique<ShaderResources>(context, shader);
    };
    auto resources = build();
    Require(resources->Reusable(), "the partly filling image resources are not reusable");
    const auto revalidate = [&] { return draw ? resources->Revalidate(stages) : resources->Revalidate(shader); };
    Require(revalidate(), "the unchanged partly filling image resources failed their initial proof");
    auto target = MultisampleTargetAt(address + stored.guardedBlock * BlockBytes);
    target.dccAddress = address + (blocks + 1u) * BlockBytes;
    target.dccPipeAligned = true;
    const auto drawTarget = [&] {
        Require(MultisampleTargetView(context, target) != VK_NULL_HANDLE, "the compressed 4x target under the image has no view");
        device.SubmitRecorded(true);
        device.WaitIdle();
        Require(HostOnly(target.address), "the compressed 4x target under the image does not report host-only samples");
    };
    const auto requireGuarded = [&](const char* failure) {
        RequireColorGuard([&] { RequireNoMultisampleColorTarget(target.address, BlockBytes, "a CPU read"); }, failure);
    };
    drawTarget();
    if (!stores) {
        RequireColorGuard([&] { revalidate(); }, "a cached image that only reads a compressed 4x target's memory was accepted");
        requireGuarded("a refused cached image access left the 4x target claimed or retired");
        RequireColorGuard([&] { build(); }, "a fresh image that only reads a compressed 4x target's memory was accepted");
        requireGuarded("a refused fresh image access left the 4x target claimed or retired");
        return;
    }
    if (volume || (slices && (stored.guardedBlock < stored.firstSlice || (oneSlice && stored.guardedBlock > stored.firstSlice)))) {
        const auto ignoreRefusal = [](const auto& use) {
            try {
                use();
            } catch (const std::runtime_error&) {
            }
        };
        ignoreRefusal([&] { revalidate(); });
        requireGuarded("a cached store to other slices or to a volume claimed or retired the 4x target");
        ignoreRefusal([&] { build(); });
        requireGuarded("a fresh store to other slices or to a volume claimed or retired the 4x target");
        return;
    }
    Require(revalidate(), "a cached store that fills part of a 4x target's block was refused");
    Require(!HostOnly(target.address), "a 4x target that a cached store to part of its block claimed is still guarded");
    drawTarget();
    static_cast<void>(build());
    Require(!HostOnly(target.address), "a 4x target that a fresh store to part of its block claimed is still guarded");
}

void CheckMultisampleTable(AgcDriver::VulkanDevice& device) {
    namespace Abi = ShaderRecompiler::ImageTableAbi;
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if (context.imageTableCapacity == 0) {
        std::puts("skipped, native multisample table check needs image table support");
        return;
    }
    GuestBlock block;
    struct Cleanup {
        VkDevice device;
        ~Cleanup() { ClearMultisampleTargets(device); }
    } cleanup{context.device};
    ColorTarget target{};
    target.address = block.Address();
    target.surfaceAddress = target.address;
    target.extent = {Side, Side};
    target.surfaceExtent = target.extent;
    target.format = VK_FORMAT_R8G8B8A8_UNORM;
    target.tileMode = ColorTileMode::RenderTarget;
    target.elementBytes = 4;
    target.bytes = Side * Side * 4u;
    target.samples = 4;
    Require(MultisampleTargetView(context, target) != VK_NULL_HANDLE, "the native multisample table target has no view");
    device.SubmitRecorded(true);
    device.WaitIdle();
    ShaderRecompiler::RecompileResult program;
    ShaderRecompiler::DescriptorBinding map{};
    map.kind = ShaderRecompiler::DescriptorKind::StorageBuffer;
    map.role = ShaderRecompiler::DescriptorRole::ImageTableMap;
    map.binding = static_cast<std::uint32_t>(ShaderRecompiler::RuntimeAbi::Binding::ImageTableMap);
    map.count = 1;
    map.guestDescriptor.resize(Abi::HeaderWords + 1u);
    map.guestDescriptor[Abi::HeaderVersion] = Abi::Version;
    map.guestDescriptor[Abi::HeaderElementCount] = 1u;
    map.guestDescriptor[Abi::HeaderElementFaults] = Abi::HeaderWords;
    map.guestDescriptor[Abi::HeaderSamplerFaults] = Abi::HeaderWords + 1u;
    program.bindings.push_back(map);
    ShaderRecompiler::DescriptorBinding image{};
    image.kind = ShaderRecompiler::DescriptorKind::SampledImage;
    image.role = ShaderRecompiler::DescriptorRole::ImageTable;
    image.binding = ShaderRecompiler::RuntimeAbi::ImageTableBinding;
    image.count = 1;
    image.imageShapes = {ShaderRecompiler::DescriptorImageShape::Image2DMultisample};
    image.imageDepthCompare = {false};
    image.imageWritten = {false};
    image.imageSamplers = {0u};
    const auto address = block.Address();
    image.guestDescriptor = {static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (56u << 20u) | (((Side - 1u) & 3u) << 30u), ((Side - 1u) >> 2u) | ((Side - 1u) << 14u), 0xfacu | (2u << 16u) | (0x1bu << 20u) | (14u << 28u), 0u, 2u << 4u, 0u, 0u};
    program.bindings.push_back(image);
    const CompiledShader shader{ShaderRecompiler::ShaderStage::Compute, &program, 0};
    ShaderResources resources(context, shader);
    Require(resources.SampledTextures().size() == 1u, "the native multisample table entry was rejected during construction");
    Require(resources.Reusable(), "the native multisample table did not reach resource validation");
    static_cast<void>(resources.Revalidate(shader));
    device.SubmitRecorded(true);
    device.WaitIdle();
    std::puts("native multisample table validation did not reject its color target");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        if (!AgcDriver::GuestMemory::WriteWatched() || (context.limits.framebufferColorSampleCounts & VK_SAMPLE_COUNT_4_BIT) == 0) {
            Require(std::getenv("ANYPS5_REQUIRE_VULKAN") == nullptr, "cached image guard tests require write tracking and 4x color targets");
            std::puts("skipped, cached image guard tests require write tracking and 4x color targets");
            return VulkanTestSkipped;
        }
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            for (const bool draw : {false, true}) {
                for (const bool sampled : {false, true}) CheckCachedImage(*device, sampled, draw);
            }
        }
        for (const bool draw : {false, true}) {
            CheckStoredBuffers(*device, draw, "a store", {{0u, 3u * BlockBytes}}, 1u, true);
            CheckStoredBuffers(*device, draw, "a store", {{0u, 6u * BlockBytes}}, 2u, true);
            CheckStoredBuffers(*device, draw, "two stores", {{BlockBytes, 2u * BlockBytes}, {3u * BlockBytes, 2u * BlockBytes}}, 2u, true);
            CheckStoredBuffers(*device, draw, "a store that leaves the keys", {{0u, 2u * BlockBytes}}, 1u, true);
            CheckStoredBuffers(*device, draw, "a store of 32 bytes", {{BlockBytes + 0x8000u, 0x20u}}, 1u, true);
            CheckStoredBuffers(*device, draw, "a store before a partial store", {{0u, 3u * BlockBytes}, {3u * BlockBytes, BlockBytes}}, 2u, true);
            CheckStoredBuffers(*device, draw, "a load and store", {{0u, 3u * BlockBytes, {true}, {true}}}, 1u, true);
            CheckStoredBuffers(*device, draw, "an atomic", {{0u, BlockBytes + 0x8000u, {true}, {false}, {true}}}, 1u, true);
            CheckStoredBuffers(*device, draw, "a load", {{0u, 3u * BlockBytes, {false}, {true}}}, 1u, false);
            CheckStoredBuffers(*device, draw, "an unclassified access", {{0u, 3u * BlockBytes, {}, {}, {}}}, 1u, false);
            CheckStoredBuffers(*device, draw, "a store to the keys", {{2u * BlockBytes, BlockBytes}}, 1u, false);
            CheckStoredBuffers(*device, draw, "a store to the keys of one target and the color of another", {{2u * BlockBytes, 2u * BlockBytes}}, 2u, false);
            CheckStoredBuffers(*device, draw, "a store before a load", {{0u, 3u * BlockBytes}, {BlockBytes, BlockBytes, {false}, {true}}}, 1u, false);
            CheckStoredBuffers(*device, draw, "a store after a load", {{BlockBytes, BlockBytes, {false}, {true}}, {0u, 3u * BlockBytes}}, 1u, false);
            CheckStoredBuffers(*device, draw, "a store to the FMASK", {{2u * BlockBytes, BlockBytes}}, 1u, true, true);
            CheckStoredBuffers(*device, draw, "a store from the end of the FMASK", {{3u * BlockBytes - 0x20u, BlockBytes}}, 1u, true, true);
            CheckStoredBuffers(*device, draw, "a store to the FMASK of one target and the color of another", {{2u * BlockBytes, 2u * BlockBytes}}, 2u, true, true);
            CheckStoredBuffers(*device, draw, "a load of the FMASK", {{2u * BlockBytes, BlockBytes, {false}, {true}}}, 1u, false, true);
            CheckStoredBuffers(*device, draw, "a store to the color before a load of the FMASK", {{BlockBytes, BlockBytes}, {2u * BlockBytes, BlockBytes, {false}, {true}}}, 1u, false, true);
        }
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        for (const bool draw : {false, true}) {
            CheckStoredImage(*device, draw, {true}, false);
            CheckStoredImage(*device, draw, {false}, false);
            CheckStoredImage(*device, draw, {}, false);
            CheckStoredImage(*device, draw, {true}, true);
            for (const auto swizzle : {9u, 25u}) {
                CheckStoredVolume(*device, draw, swizzle, {0u}, true, true);
                CheckStoredVolume(*device, draw, swizzle, {5u}, true, true);
                CheckStoredVolume(*device, draw, swizzle, {2u}, true, false);
                CheckStoredVolume(*device, draw, swizzle, {8u}, true, false);
                CheckStoredVolume(*device, draw, swizzle, {5u, 2u}, true, false);
                CheckStoredVolume(*device, draw, swizzle, {8u, 0u}, true, false);
                CheckStoredVolume(*device, draw, swizzle, {5u}, false, false);
            }
        }
        for (const bool draw : {false, true}) CheckRefusedVolumeStore(*device, draw);
        for (const bool draw : {false, true}) {
            using Shape = ShaderRecompiler::DescriptorImageShape;
            for (const auto swizzle : {9u, 25u, 27u}) {
                for (const bool stores : {true, false}) CheckPartlyStoredBlock(*device, draw, {swizzle, 80u, 68u, 4u, 2u, Shape::Image2DArray}, stores);
                CheckPartlyStoredBlock(*device, draw, {swizzle, 80u, 68u, 4u, 2u, Shape::Image2DArray, 3u}, true);
                for (const std::uint32_t firstSlice : {0u, 2u}) CheckPartlyStoredBlock(*device, draw, {swizzle, 80u, 68u, 4u, 2u, Shape::Image2D, firstSlice}, true);
                for (const std::uint32_t guardedBlock : {1u, 2u, 3u}) CheckPartlyStoredBlock(*device, draw, {swizzle, 200u, 150u, 1u, guardedBlock, Shape::Image2D}, true);
            }
            CheckPartlyStoredBlock(*device, draw, {27u, 80u, 68u, 4u, 2u, Shape::Image3D}, true);
            for (const bool compressed : {false, true}) CheckStoredLevel(*device, draw, compressed);
        }
        CheckRepeatedSurface(*device);
        CheckMultisampleTable(*device);
        std::puts("cached image multisample guard tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
