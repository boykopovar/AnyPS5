#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderInputState.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureFormat.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureSwizzleEquations.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "Recompiler.hpp"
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
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <optional>
#include <random>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using namespace AgcDriver::Graphics;

void SetProcessEnvVar(const char* name, const char* value) {
#ifdef _WIN32
    if (_putenv_s(name, value) != 0) throw std::runtime_error(std::string("cannot set ") + name);
#else
    if ((*value == '\0' ? unsetenv(name) : setenv(name, value, 1)) != 0) throw std::runtime_error(std::string("cannot set ") + name);
#endif
}

struct GuestBlock {
    std::vector<std::byte> storage;
    std::byte* registered;
    std::size_t bytes;
    GuestBlock(std::size_t surfaceBytes) : storage(surfaceBytes + 4u * 65536u, std::byte{0xa5}), bytes(((surfaceBytes + 65535u) & ~std::size_t{65535u}) + 2u * 65536u) {
        registered = reinterpret_cast<std::byte*>((reinterpret_cast<std::uintptr_t>(storage.data()) + 65535u) & ~std::uintptr_t{65535u});
        GuestAllocations::Mutation().Add(registered, bytes, true, true, true);
    }
    ~GuestBlock() { GuestAllocations::Mutation().Remove(registered); }
    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;
    std::byte* Surface() const { return registered + 65536u; }
};

std::size_t TexelOffset(const GuestTextureResource& descriptor, const SurfaceGeometry& geometry, ColorTileMode mode, std::uint32_t level, std::uint32_t layer) {
    const auto& mip = geometry.mips.at(level);
    std::uint64_t offset = geometry.GuestLayerOffset(layer) + mip.tiledOffset;
    if (descriptor.tileMode == TextureTileMode::kLinear) return static_cast<std::size_t>(offset);
    const auto bytes = BytesPerElement(descriptor.format);
    const auto blockBits = static_cast<std::uint32_t>(std::countr_zero(ColorTileModeBlockBytes(mode))) - static_cast<std::uint32_t>(std::countr_zero(bytes));
    const auto blockWidth = 1u << ((blockBits + 1u) / 2u);
    const auto blockHeight = 1u << (blockBits / 2u);
    ColorTargetLayout layout(mip.tail ? blockWidth : mip.width, mip.tail ? blockHeight : mip.height, mode, bytes);
    auto within = layout.Offset(mip.tail ? mip.tailX : 0u, mip.tail ? mip.tailY : 0u);
    if (ColorTileModeIsXor(mode)) {
        const auto equation = std::ranges::find_if(kTextureSwizzleEquations, [&](const auto& item) { return item.swizzleMode == XorSwizzleMode(descriptor.tileMode) && item.elementBytes == bytes; });
        Require(equation != std::end(kTextureSwizzleEquations), "extra mip fixture has no array-slice address equation");
        for (std::uint32_t bit = 0; bit < 16u; ++bit) within ^= static_cast<std::size_t>(std::popcount(equation->bits[bit] & (layer << 24u)) & 1u) << bit;
    }
    return static_cast<std::size_t>(offset) + within;
}

void ClearAttachment(const Context& context, VkImageView view, VkFormat format, const std::array<std::uint32_t, 4>& value, VkExtent2D extent = {1u, 1u}) {
    struct Objects {
        const Context& context;
        VkRenderPass pass = VK_NULL_HANDLE;
        VkFramebuffer framebuffer = VK_NULL_HANDLE;
        ~Objects() {
            if (framebuffer) context.Function<PFN_vkDestroyFramebuffer>("vkDestroyFramebuffer")(context.device, framebuffer, nullptr);
            if (pass) context.Function<PFN_vkDestroyRenderPass>("vkDestroyRenderPass")(context.device, pass, nullptr);
        }
    } objects{context};
    VkAttachmentDescription attachment{};
    attachment.format = format;
    attachment.samples = VK_SAMPLE_COUNT_1_BIT;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachment.initialLayout = VK_IMAGE_LAYOUT_GENERAL;
    attachment.finalLayout = VK_IMAGE_LAYOUT_GENERAL;
    const VkAttachmentReference color{0u, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &color;
    const std::array<VkSubpassDependency, 2> dependencies{{
        {VK_SUBPASS_EXTERNAL, 0u, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0u},
        {0u, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, 0u}
    }};
    VkRenderPassCreateInfo passInfo{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    passInfo.attachmentCount = 1;
    passInfo.pAttachments = &attachment;
    passInfo.subpassCount = 1;
    passInfo.pSubpasses = &subpass;
    passInfo.dependencyCount = static_cast<std::uint32_t>(dependencies.size());
    passInfo.pDependencies = dependencies.data();
    Check(context.Function<PFN_vkCreateRenderPass>("vkCreateRenderPass")(context.device, &passInfo, nullptr, &objects.pass), "create extra-mip render pass");
    VkFramebufferCreateInfo framebufferInfo{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    framebufferInfo.renderPass = objects.pass;
    framebufferInfo.attachmentCount = 1;
    framebufferInfo.pAttachments = &view;
    framebufferInfo.width = extent.width;
    framebufferInfo.height = extent.height;
    framebufferInfo.layers = 1;
    Check(context.Function<PFN_vkCreateFramebuffer>("vkCreateFramebuffer")(context.device, &framebufferInfo, nullptr, &objects.framebuffer), "create extra-mip framebuffer");
    VkClearValue clear{};
    std::copy(value.begin(), value.end(), clear.color.uint32);
    CommandBatch batch(context);
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass = objects.pass;
    begin.framebuffer = objects.framebuffer;
    begin.renderArea.extent = extent;
    begin.clearValueCount = 1;
    begin.pClearValues = &clear;
    context.Function<PFN_vkCmdBeginRenderPass>("vkCmdBeginRenderPass")(batch.Handle(), &begin, VK_SUBPASS_CONTENTS_INLINE);
    context.Function<PFN_vkCmdEndRenderPass>("vkCmdEndRenderPass")(batch.Handle());
    batch.SubmitAndWait();
}

enum class MipChain { ExtraLevels, PhysicalLevels };

void CheckCase(AgcDriver::VulkanDevice& device, std::uint32_t width, std::uint32_t height, std::uint32_t levels, std::uint32_t format, TextureTileMode tile, ColorTileMode colorTile, std::uint32_t layers, bool singlePass, MipChain chain = MipChain::ExtraLevels) {
    auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    context.singlePassStorage = context.singlePassStorage && singlePass;
    GuestTextureResource descriptor{};
    descriptor.width = width;
    descriptor.height = height;
    descriptor.mipCount = levels;
    descriptor.lastLevel = levels - 1u;
    descriptor.format = format;
    descriptor.tileMode = tile;
    descriptor.dimension = layers == 1 ? TextureDimension::k2D : TextureDimension::k2DArray;
    descriptor.depthOrLastArray = layers - 1u;
    const auto geometry = DescribeSurface(descriptor);
    const bool extraMips = chain == MipChain::ExtraLevels;
    Require(extraMips == (geometry.imageLevels < levels), "fixture does not have the expected physical and guest mip counts");
    GuestBlock block(static_cast<std::size_t>(geometry.guestBytes));
    descriptor.baseAddress = reinterpret_cast<std::uintptr_t>(block.Surface());
    std::vector<std::byte> expected(block.registered, block.registered + block.bytes);
    const std::array<std::uint32_t, 3> selected = extraMips ? std::array{geometry.imageLevels, geometry.imageLevels - 1u, levels - 1u} : std::array{levels - 3u, levels - 2u, levels - 1u};
    const auto layer = layers - 1u;
    std::array<std::size_t, 3> offsets{};
    for (std::size_t index = 0; index < selected.size(); ++index) {
        const auto mip = selected[index];
        Require(!extraMips || (geometry.mips[mip].width == 1u && geometry.mips[mip].height == 1u), "extra-mip fixture's selected level is not 1x1");
        offsets[index] = TexelOffset(descriptor, geometry, colorTile, mip, layer);
        Require(offsets[index] + BytesPerElement(format) <= geometry.guestBytes, "extra-mip fixture texel exceeds its guest surface");
    }
    Require(offsets[0] != offsets[1] && offsets[0] != offsets[2] && offsets[1] != offsets[2], "extra-mip fixture siblings alias the same guest texel");
    std::printf("extra-mip geometry: %ux%u levels=%u physical=%u tile=%u format=%u layer=%u offsets=0x%zx/0x%zx/0x%zx\n", width, height, levels, geometry.imageLevels, static_cast<unsigned>(tile), format, layer, offsets[0], offsets[1], offsets[2]);
    std::shared_ptr<StorageTexture> texture;
    const auto beforeCreate = StorageTexture::SinglePassMoves();
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        texture = StorageTexture::Create(context, *context.detiler, descriptor, 0u);
        if (auto* recorder = Recorder::Active()) recorder->Sync();
    }
    const auto directCreates = StorageTexture::SinglePassMoves() - beforeCreate;
    Require((directCreates != 0u) == singlePass, "extra-mip fixture used the wrong create upload path");
    std::uint64_t directRefreshes = 0;
    std::uint64_t directWriteBacks = 0;
    for (std::size_t index = 0; index < selected.size(); ++index) {
        const std::array<std::uint32_t, 4> value{0x71350000u + selected[index], 0x20304050u + selected[index], 0xabcdef01u, 0x98765432u};
        {
            std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
            ClearAttachment(context, texture->AttachmentView(StorageFormatForGuest(context, format), selected[index], 0u, 1u, layer), StorageFormatForGuest(context, format), value);
            texture->MarkDirty();
            const auto beforeWriteBack = StorageTexture::SinglePassMoves();
            texture->WriteBack();
            if (auto* recorder = Recorder::Active()) recorder->Sync();
            directWriteBacks += StorageTexture::SinglePassMoves() - beforeWriteBack;
        }
        std::memcpy(expected.data() + 65536u + offsets[index], value.data(), BytesPerElement(format));
        Require(std::equal(expected.begin(), expected.end(), block.registered), "extra-mip rendering changed a sibling, another layer, padding or an allocation boundary");
    }
    const std::array<std::uint32_t, 4> cpuValue{0x10293847u, 0x56473829u, 0xabcdef01u, 0x12345678u};
    AgcDriver::GuestMemory::Write(descriptor.baseAddress + offsets[0], std::as_bytes(std::span(cpuValue)).first(BytesPerElement(format)));
    std::memcpy(expected.data() + 65536u + offsets[0], cpuValue.data(), BytesPerElement(format));
    const std::array<std::uint32_t, 4> laterValue{0x78654321u, 0xfedcba98u, 0x83920123u, 0x45901234u};
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        const auto beforeRefresh = StorageTexture::SinglePassMoves();
        static_cast<void>(texture->Refresh());
        if (auto* recorder = Recorder::Active()) recorder->Sync();
        directRefreshes = StorageTexture::SinglePassMoves() - beforeRefresh;
        Require((directRefreshes != 0u) == singlePass, "extra-mip fixture used the wrong refresh upload path");
        ClearAttachment(context, texture->AttachmentView(StorageFormatForGuest(context, format), selected[2], 0u, 1u, layer), StorageFormatForGuest(context, format), laterValue);
        texture->MarkDirty();
        const auto beforeWriteBack = StorageTexture::SinglePassMoves();
        texture->WriteBack();
        if (auto* recorder = Recorder::Active()) recorder->Sync();
        directWriteBacks += StorageTexture::SinglePassMoves() - beforeWriteBack;
    }
    std::memcpy(expected.data() + 65536u + offsets[2], laterValue.data(), BytesPerElement(format));
    Require(std::equal(expected.begin(), expected.end(), block.registered), "extra-mip refresh or the next writeback lost a CPU-written sibling or changed guest bounds");
    std::printf("extra-mip transfer profile: direct-enabled=%u direct-creates=%llu direct-refreshes=%llu direct-write-backs=%llu\n", context.singlePassStorage ? 1u : 0u, static_cast<unsigned long long>(directCreates), static_cast<unsigned long long>(directRefreshes), static_cast<unsigned long long>(directWriteBacks));
    const bool expectDirectWriteBack = singlePass && !extraMips;
    Require((directWriteBacks != 0u) == expectDirectWriteBack, "extra-mip fixture used the wrong write-back path");
    {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        texture.reset();
    }
    std::puts("extra-mip color attachment writes and full guest bytes passed");
}

void DrawTarget(const Context& context, AgcDriver::VulkanDevice& device, const ColorTarget& color) {
    using ShaderRecompiler::ShaderStage;
    alignas(256) static constexpr std::array<std::uint32_t, 6> vertexCode{0xe0382000u, 0x80000005u, 0xbf8c3f70u, 0xf80008cfu, 0x03020100u, 0xbf810000u};
    alignas(256) static constexpr std::array<std::uint32_t, 4> pixelCode{0x7e0e02f2u, 0xf800180fu, 0x07070707u, 0xbf810000u};
    alignas(256) static constexpr std::array<std::array<float, 4>, 3> triangle{{{-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}}};
    const auto address = reinterpret_cast<std::uintptr_t>(triangle.data());
    const std::vector<std::uint32_t> vertexData{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (16u << 16u), 3u, 0x01016facu};
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(vertexCode.data()), std::as_bytes(std::span(vertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(vertexCode.data()), vertexCode, 0, {}},
        {64u, 0, vertexData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        device.Target(), {0, 0, 0, 64u}
    };
    vertex.useCache = false;
    const auto compiledVertex = ShaderRecompiler::Recompile(vertex);
    const auto push = static_cast<std::uint32_t>(compiledVertex.pushConstants.size());
    State state{};
    state.stages = {ShaderPath::Vertex, 0u, 64u, 64u, std::nullopt, std::nullopt};
    state.color = color;
    state.colors = {color};
    state.hasColorTarget = true;
    state.renderExtent = color.extent;
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(color.extent.height), static_cast<float>(color.extent.width), -static_cast<float>(color.extent.height), 0, 1};
    state.scissor = {{0, 0}, color.extent};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping = ExportMappings(state);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(pixelCode.data()), std::as_bytes(std::span(pixelCode))}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(pixelCode.data()), pixelCode, 0, {}},
        {64u, 0, {}, std::nullopt, pixel, std::nullopt, pixelMemory},
        device.Target(), PixelPushLayout(push, device.Target())
    };
    fragment.useCache = false;
    const auto compiledPixel = ShaderRecompiler::Recompile(fragment);
    const std::array<CompiledShader, 2> shaders{{{ShaderStage::Vertex, &compiledVertex, 0}, {ShaderStage::Fragment, &compiledPixel, PixelPushOffset(push, device.Target())}}};
    const AgcDriver::Pm4::DrawParameters draw{0, 3, 0, 1, 0, false};
    Draw(context, state, draw, shaders);
}

void CheckDraw(AgcDriver::VulkanDevice& device, bool recorded, std::uint32_t layers) {
    auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    GuestTextureResource descriptor{};
    descriptor.width = 32;
    descriptor.height = 16;
    descriptor.mipCount = 8;
    descriptor.lastLevel = 7;
    descriptor.format = 22;
    descriptor.tileMode = TextureTileMode::kR64KBX;
    descriptor.dimension = layers == 1 ? TextureDimension::k2D : TextureDimension::k2DArray;
    descriptor.depthOrLastArray = layers - 1u;
    const auto geometry = DescribeSurface(descriptor);
    GuestBlock block(static_cast<std::size_t>(geometry.guestBytes));
    descriptor.baseAddress = reinterpret_cast<std::uintptr_t>(block.Surface());
    auto expected = std::vector<std::byte>(block.registered, block.registered + block.bytes);
    const auto layer = layers - 1u;
    const auto mip = descriptor.lastLevel;
    const auto offset = TexelOffset(descriptor, geometry, ColorTileMode::RenderTarget, mip, layer);
    ColorTarget color{descriptor.baseAddress + offset, {1, 1}, VK_FORMAT_R32_SFLOAT, 65536, 0xe4u};
    color.tileMode = ColorTileMode::RenderTarget;
    color.surfaceAddress = descriptor.baseAddress + geometry.GuestLayerOffset(layer);
    color.surfaceExtent = {descriptor.width, descriptor.height};
    color.mipCount = descriptor.mipCount;
    color.mip = mip;
    color.mipTail = geometry.mips[mip].tail;
    if (layers > 1) {
        color.arrayAddress = descriptor.baseAddress;
        color.arrayLastSlice = layers - 1u;
        color.arraySlice = layer;
    }
    std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    std::optional<Recorder> recorder;
    if (recorded) {
        recorder.emplace(context);
        recorder->Activate();
    }
    const auto passBefore = DrawPassTotals();
    const auto recordedBefore = passBefore[0].draws + passBefore[1].draws;
    TakeVkDrawCounts();
    DrawTarget(context, device, color);
    const auto drawCounts = TakeVkDrawCounts();
    Require(drawCounts.direct == 1u, "extra-mip draw did not issue one direct Vulkan draw");
    const auto passAfter = DrawPassTotals();
    const auto recordedAfter = passAfter[0].draws + passAfter[1].draws;
    if (recorded) {
        Require(recorder->Recording(), "extra-mip draw did not leave recorded GPU work");
        Require(recordedAfter == recordedBefore + 1u, "extra-mip recorded mode did not take the recorded draw path");
        recorder->Sync();
    } else {
        Require(recordedAfter == recordedBefore, "extra-mip immediate mode fell back to the recorded draw path");
    }
    StorageTexture::FlushAllPending("idle");
    if (recorded) recorder->Sync();
    device.WaitIdle();
    const std::uint32_t value = std::bit_cast<std::uint32_t>(1.0f);
    std::memcpy(expected.data() + 65536u + offset, &value, sizeof(value));
    for (std::size_t index = 0; index < expected.size(); ++index) {
        if (expected[index] != block.registered[index]) Require(false, "extra-mip draw mismatch: layers=" + std::to_string(layers) + " offset=" + std::to_string(offset) + " byte=" + std::to_string(index) + " actual=" + std::to_string(std::to_integer<unsigned>(block.registered[index])) + " expected=" + std::to_string(std::to_integer<unsigned>(expected[index])));
    }
    ClearCachedTextures(context.device);
    std::printf("extra-mip actual draw passed: recorded=%u first-array-slice=%u mip=%u physical=%u\n", recorded ? 1u : 0u, layer, mip, geometry.imageLevels);
}

void CheckPartialMipClears(AgcDriver::VulkanDevice& device) {
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    for (const auto width : {4u, 1u}) {
        GuestTextureResource descriptor{};
        descriptor.width = width;
        descriptor.height = width == 4u ? 2u : 1u;
        descriptor.mipCount = width == 4u ? 5u : 3u;
        descriptor.lastLevel = descriptor.mipCount - 1u;
        descriptor.format = 20u;
        descriptor.tileMode = TextureTileMode::kLinear;
        descriptor.dimension = TextureDimension::k2D;
        const auto geometry = DescribeSurface(descriptor);
        Require(geometry.imageLevels < descriptor.mipCount, "mip clear fixture needs separate backing images");
        GuestBlock block(static_cast<std::size_t>(geometry.guestBytes));
        descriptor.baseAddress = reinterpret_cast<std::uintptr_t>(block.Surface());
        auto expected = std::vector<std::byte>(block.registered, block.registered + block.bytes);
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        Recorder recorder(context);
        recorder.Activate();
        auto texture = StorageTexture::Create(context, *context.detiler, descriptor, 0u);
        recorder.Sync();
        for (std::uint32_t level = 0; level < descriptor.mipCount; ++level) {
            const auto& mip = geometry.mips[level];
            Require(!mip.tail, "linear mip clear fixture unexpectedly has a packed tail");
            const auto sibling = (level + 1u) % descriptor.mipCount;
            const auto siblingOffset = geometry.GuestOffset(0u, geometry.mips[sibling]);
            const std::uint32_t cpuValue = 0x87654000u + level;
            AgcDriver::GuestMemory::Write(descriptor.baseAddress + siblingOffset, std::as_bytes(std::span(&cpuValue, 1)));
            std::memcpy(expected.data() + 65536u + siblingOffset, &cpuValue, sizeof(cpuValue));
            static_cast<void>(AgcDriver::GuestMemory::CollectWritesUncached(descriptor.baseAddress, static_cast<std::size_t>(geometry.guestBytes)));
            const std::uint32_t value = 0x71352000u + level;
            std::array<std::byte, 16> texel{};
            std::memcpy(texel.data(), &value, sizeof(value));
            const char* refusal = nullptr;
            Require(texture->ClearMip(texel, level, false, refusal), "a backed mip clear was refused");
            recorder.Sync();
            for (std::uint32_t y = 0; y < mip.height; ++y) {
                for (std::uint32_t x = 0; x < mip.width; ++x) {
                    const auto offset = 65536u + geometry.GuestOffset(0u, mip) + y * mip.pitchBytes + x * sizeof(value);
                    std::memcpy(expected.data() + offset, &value, sizeof(value));
                }
            }
            auto mirror = std::make_shared<Buffer>(context, block.bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
            std::copy_n(block.registered, block.bytes, mirror->Bytes().begin());
            const StorageTexture::MirrorTarget target{mirror->Handle(), reinterpret_cast<std::uintptr_t>(block.registered), 1u, 0u, mirror};
            const std::array ranges{std::pair{descriptor.baseAddress, descriptor.baseAddress + geometry.guestBytes}};
            Require(texture->PublishIntoMirror(target, ranges, ranges[0].first, ranges[0].second) == geometry.guestBytes, "partial mip clear mirror omitted requested bytes");
            RecordMemoryBarrier(context, recorder.Commands(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
            recorder.Sync();
            mirror->Invalidate();
            Require(std::equal(expected.begin(), expected.end(), mirror->Bytes().begin()), "partial mip clear left a pre-collected CPU-written sibling stale in the image");
            texture->WriteBack();
            recorder.Sync();
            Require(std::equal(expected.begin(), expected.end(), block.registered), "partial mip clear changed a sibling, padding or allocation boundary");
        }
        texture.reset();
        std::printf("partial mip clears passed: %ux%u guest=%u physical=%u; siblings and guard bytes preserved\n", descriptor.width, descriptor.height, descriptor.mipCount, geometry.imageLevels);
    }
}

void CheckMirrorPublication(AgcDriver::VulkanDevice& device) {
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    for (const auto tile : {TextureTileMode::kLinear, TextureTileMode::kD64KBX}) {
        GuestTextureResource descriptor{};
        descriptor.width = tile == TextureTileMode::kLinear ? 4u : 512u;
        descriptor.height = tile == TextureTileMode::kLinear ? 2u : 256u;
        descriptor.mipCount = tile == TextureTileMode::kLinear ? 5u : 12u;
        descriptor.lastLevel = descriptor.mipCount - 1u;
        descriptor.format = 20u;
        descriptor.tileMode = tile;
        descriptor.dimension = TextureDimension::k2D;
        const auto geometry = DescribeSurface(descriptor);
        GuestBlock block(static_cast<std::size_t>(geometry.guestBytes));
        descriptor.baseAddress = reinterpret_cast<std::uintptr_t>(block.Surface());
        auto expected = std::vector<std::byte>(block.registered, block.registered + block.bytes);
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        Recorder recorder(context);
        recorder.Activate();
        auto texture = StorageTexture::Create(context, *context.detiler, descriptor, 0u);
        recorder.Sync();
        for (std::uint32_t level = 0; level < descriptor.mipCount; ++level) {
            const std::uint32_t value = 0x71352000u + level;
            ClearAttachment(context, texture->AttachmentView(StorageFormatForGuest(context, descriptor.format), level, 0u, 1u, 0u), StorageFormatForGuest(context, descriptor.format), {value, 0u, 0u, 0u});
            const auto offset = 65536u + TexelOffset(descriptor, geometry, tile == TextureTileMode::kLinear ? ColorTileMode::Linear : ColorTileMode::D64KBX, level, 0u);
            std::memcpy(expected.data() + offset, &value, sizeof(value));
        }
        texture->MarkDirty();
        auto mirror = std::make_shared<Buffer>(context, block.bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        std::copy_n(block.registered, block.bytes, mirror->Bytes().begin());
        const StorageTexture::MirrorTarget target{mirror->Handle(), reinterpret_cast<std::uintptr_t>(block.registered), 1u, 0u, mirror};
        const std::array ranges{std::pair{descriptor.baseAddress, descriptor.baseAddress + geometry.guestBytes}};
        Require(texture->PublishIntoMirror(target, ranges, ranges[0].first, ranges[0].second) == geometry.guestBytes, "mirror publication omitted requested bytes");
        RecordMemoryBarrier(context, recorder.Commands(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
        recorder.Sync();
        mirror->Invalidate();
        Require(std::equal(expected.begin(), expected.end(), mirror->Bytes().begin()), "extra-mip mirror publication changed a texel, padding or guard byte");
        texture->WriteBack();
        recorder.Sync();
        texture.reset();
        std::printf("extra-mip mirror publication passed: %ux%u guest=%u physical=%u\n", descriptor.width, descriptor.height, descriptor.mipCount, geometry.imageLevels);
    }
}

struct WatchedGuestBlock {
    std::byte* registered = nullptr;
    std::size_t bytes;
    explicit WatchedGuestBlock(std::size_t surfaceBytes) : bytes(((surfaceBytes + 65535u) & ~std::size_t{65535u}) + 2u * 65536u) {
#ifdef _WIN32
        registered = static_cast<std::byte*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, 65536u));
        if (registered != nullptr) GuestArena::GuestArenaCommit_nid_postfix(registered, bytes, PAGE_READWRITE, bytes);
#else
        void* mapped = mmap(nullptr, bytes + 65536u, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + 65535u) & ~std::uintptr_t{65535u};
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + bytes != begin + bytes + 65536u) munmap(reinterpret_cast<void*>(aligned + bytes), begin + 65536u - aligned);
            registered = reinterpret_cast<std::byte*>(aligned);
            if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(registered, bytes);
        }
#endif
        Require(registered != nullptr, "extra-mip layer-borrow fixture cannot allocate watched guest memory");
        std::fill_n(registered, bytes, std::byte{0xa5});
        GuestAllocations::Mutation().Add(registered, bytes, true, true, true);
    }
    ~WatchedGuestBlock() {
        GuestAllocations::Mutation().Remove(registered);
#ifdef _WIN32
        GuestArena::GuestArenaReset_nid_postfix(registered, bytes);
        GuestArena::GuestArenaRelease_nid_postfix(registered, bytes);
#else
        if (AgcDriver::GuestMemory::WriteWatched()) GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(registered, bytes);
        munmap(registered, bytes);
#endif
    }
    WatchedGuestBlock(const WatchedGuestBlock&) = delete;
    WatchedGuestBlock& operator=(const WatchedGuestBlock&) = delete;
    std::byte* Surface() const { return registered + 65536u; }
};

struct BorrowCopy {
    VkImage source;
    VkImage destination;
    VkImageCopy region;
};

PFN_vkGetDeviceProcAddr borrowDeviceProc = nullptr;
PFN_vkCmdCopyImage borrowCopyImage = nullptr;
std::vector<std::pair<VkImage, std::uint32_t>> borrowImages;
std::vector<BorrowCopy> borrowCopies;
bool captureBorrow = false;

VKAPI_ATTR void VKAPI_CALL CaptureBorrowCopy(VkCommandBuffer commands, VkImage source, VkImageLayout sourceLayout, VkImage destination, VkImageLayout destinationLayout, std::uint32_t count, const VkImageCopy* regions) {
    if (captureBorrow) {
        const auto levels = [](VkImage image) {
            const auto found = std::ranges::find(borrowImages, image, &std::pair<VkImage, std::uint32_t>::first);
            Require(found != borrowImages.end(), "extra-mip layer borrow copied an unexpected backing image");
            return found->second;
        };
        for (std::uint32_t index = 0; index < count; ++index) {
            Require(regions[index].srcSubresource.mipLevel < levels(source) && regions[index].dstSubresource.mipLevel < levels(destination), "extra-mip layer borrow exceeds a physical image's mip chain");
            borrowCopies.push_back({source, destination, regions[index]});
        }
    }
    borrowCopyImage(commands, source, sourceLayout, destination, destinationLayout, count, regions);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL BorrowDeviceProc(VkDevice device, const char* name) {
    if (std::strcmp(name, "vkCmdCopyImage") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&CaptureBorrowCopy);
    return borrowDeviceProc(device, name);
}

bool CheckLayerBorrow(AgcDriver::VulkanDevice& device) {
    auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    borrowDeviceProc = context.deviceProc;
    borrowCopyImage = context.Function<PFN_vkCmdCopyImage>("vkCmdCopyImage");
    context.deviceProc = &BorrowDeviceProc;
    GuestTextureResource descriptor{};
    descriptor.width = 1u;
    descriptor.height = 124u;
    descriptor.mipCount = 16u;
    descriptor.lastLevel = 15u;
    descriptor.format = 20u;
    descriptor.tileMode = TextureTileMode::kLinear;
    descriptor.dimension = TextureDimension::k2DArray;
    descriptor.depthOrLastArray = 2u;
    const auto geometry = DescribeSurface(descriptor);
    Require(geometry.imageLevels < descriptor.mipCount && geometry.layerBytes % 65536u == 0u, "extra-mip layer-borrow fixture needs whole tracked layers and separate mip backings");
    WatchedGuestBlock block(static_cast<std::size_t>(geometry.guestBytes));
    descriptor.baseAddress = reinterpret_cast<std::uintptr_t>(block.Surface());
    AgcDriver::GuestMemory::CollectWrites(descriptor.baseAddress, block.bytes - 2u * 65536u);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    const std::uint32_t layer = 1u;
    auto single = descriptor;
    single.baseAddress += geometry.GuestLayerOffset(layer);
    single.dimension = TextureDimension::k2D;
    single.depthOrLastArray = 0u;
    std::vector<std::byte> expected(block.registered, block.registered + block.bytes);
    std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    Require(AgcDriver::GuestMemory::Watched(descriptor.baseAddress, static_cast<std::size_t>(geometry.guestBytes)), "extra-mip layer-borrow fixture needs write-watched layers");
    Require(HostImportFor(context, descriptor.baseAddress, static_cast<std::size_t>(geometry.guestBytes)) != nullptr, "extra-mip layer-borrow fixture needs a host import");
    if (!AgcDriver::GuestMemory::Watched(descriptor.baseAddress, static_cast<std::size_t>(geometry.guestBytes))) {
        std::puts("extra-mip layer-borrow fixture skipped: host import disabled write tracking on this device");
        return false;
    }
    auto array = StorageTexture::Create(context, *context.detiler, descriptor, 0u);
    auto source = StorageTexture::Create(context, *context.detiler, single, 0u);
    source->SetCached(true);
    struct Uncache {
        StorageTexture& source;
        ~Uncache() { source.SetCached(false); }
    } uncache{*source};
    borrowImages.clear();
    borrowCopies.clear();
    std::vector<bool> written(expected.size(), false);
    for (std::uint32_t level = 0; level < descriptor.mipCount; ++level) {
        const auto physicalLevels = level < geometry.imageLevels ? geometry.imageLevels : 1u;
        borrowImages.emplace_back(array->Image(level), physicalLevels);
        borrowImages.emplace_back(source->Image(level), physicalLevels);
        const std::array<std::uint32_t, 4> value{0x71350000u + level, 0u, 0u, 0u};
        ClearAttachment(context, source->AttachmentView(StorageFormatForGuest(context, single.format), level, 0u, 1u, 0u), StorageFormatForGuest(context, single.format), value, {geometry.mips[level].width, geometry.mips[level].height});
        const auto& mip = geometry.mips[level];
        for (std::uint32_t y = 0; y < mip.height; ++y) {
            for (std::uint32_t x = 0; x < mip.width; ++x) {
                const auto offset = 65536u + geometry.GuestLayerOffset(layer) + mip.tiledOffset + y * mip.pitchBytes + x * 4u;
                for (std::size_t byte = 0; byte < 4u; ++byte) {
                    Require(offset + byte < written.size() && !written[offset + byte], "extra-mip layer-borrow oracle overlaps guest texels");
                    written[offset + byte] = true;
                }
                std::memcpy(expected.data() + offset, value.data(), 4u);
            }
        }
    }
    source->MarkDirty();
    struct Capture {
        Capture() { captureBorrow = true; }
        ~Capture() { captureBorrow = false; }
    };
    {
        Capture capture;
        static_cast<void>(array->Refresh());
    }
    Require(source->Dirty(), "extra-mip layer borrow stored the source instead of retaining its GPU results");
    for (std::uint32_t level = 0; level < descriptor.mipCount; ++level) {
        Require(std::ranges::any_of(borrowCopies, [&](const BorrowCopy& copy) {
            return copy.source == source->Image(level) && copy.destination == array->Image(level) &&
                copy.region.srcSubresource.mipLevel == source->ImageMipLevel(level) && copy.region.dstSubresource.mipLevel == array->ImageMipLevel(level) &&
                copy.region.srcSubresource.baseArrayLayer == 0u && copy.region.dstSubresource.baseArrayLayer == layer;
        }), "extra-mip layer borrow omitted a backing image or copied another array layer");
    }
    array->MarkDirty();
    array->WriteBack();
    if (auto* recorder = Recorder::Active()) recorder->Sync();
    const auto mismatch = std::mismatch(expected.begin(), expected.end(), block.registered);
    if (mismatch.first != expected.end()) {
        const auto offset = static_cast<std::size_t>(mismatch.first - expected.begin());
        std::fprintf(stderr, "extra-mip borrow byte mismatch: offset=0x%zx expected=%02x actual=%02x layerBytes=0x%llx copies=%zu\n", offset, std::to_integer<unsigned>(*mismatch.first), std::to_integer<unsigned>(*mismatch.second), static_cast<unsigned long long>(geometry.layerBytes), borrowCopies.size());
    }
    Require(mismatch.first == expected.end(), "extra-mip layer borrow changed a texel, sibling, padding or guest allocation boundary");
    std::puts("extra-mip layer borrow copied every physical backing and preserved full guest bytes");
    return true;
}

struct ReadbackCopy {
    VkImage image;
    VkBufferImageCopy region;
};

PFN_vkGetDeviceProcAddr readbackDeviceProc = nullptr;
PFN_vkCmdCopyImageToBuffer readbackCopyImageToBuffer = nullptr;
std::array<VkImage, 3> readbackImages{};
std::array<std::uint32_t, 3> readbackImageLayers{};
std::vector<ReadbackCopy> readbackCopies;
bool captureReadback = false;

VKAPI_ATTR void VKAPI_CALL CaptureReadbackCopy(VkCommandBuffer commands, VkImage image, VkImageLayout layout, VkBuffer buffer, std::uint32_t count, const VkBufferImageCopy* regions) {
    if (captureReadback) {
        const auto found = std::find(readbackImages.begin(), readbackImages.end(), image);
        Require(found != readbackImages.end(), "extra-mip diagnostic readback copied an unexpected image");
        const auto levels = found == readbackImages.begin() ? 3u : 1u;
        const auto layers = readbackImageLayers[static_cast<std::size_t>(found - readbackImages.begin())];
        for (std::uint32_t index = 0; index < count; ++index) {
            const auto& subresource = regions[index].imageSubresource;
            Require(subresource.mipLevel < levels, "extra-mip diagnostic copy exceeds the physical mip chain");
            Require(subresource.baseArrayLayer < layers && subresource.layerCount != 0u && (subresource.layerCount == VK_REMAINING_ARRAY_LAYERS || subresource.layerCount <= layers - subresource.baseArrayLayer), "extra-mip diagnostic copy exceeds the backing image array layers");
            readbackCopies.push_back({image, regions[index]});
        }
    }
    readbackCopyImageToBuffer(commands, image, layout, buffer, count, regions);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL ReadbackDeviceProc(VkDevice device, const char* name) {
    if (std::strcmp(name, "vkCmdCopyImageToBuffer") == 0) return reinterpret_cast<PFN_vkVoidFunction>(&CaptureReadbackCopy);
    return readbackDeviceProc(device, name);
}

void CheckReadback(AgcDriver::VulkanDevice& device) {
    struct Directory {
        std::filesystem::path previous = std::filesystem::current_path();
        std::filesystem::path base = std::filesystem::canonical(std::filesystem::temp_directory_path());
        std::filesystem::path path = base / ("anyps5-extra-mip-readback-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" + std::to_string(std::random_device{}()));
        Directory() {
            Require(path.parent_path() == base && path != base, "extra-mip temporary directory escaped its base");
            Require(std::filesystem::create_directory(path), "cannot create a fresh extra-mip readback directory");
            try { std::filesystem::current_path(path); }
            catch (...) {
                std::error_code error;
                std::filesystem::remove_all(path, error);
                throw;
            }
        }
        ~Directory() {
            std::error_code error;
            std::filesystem::current_path(previous, error);
            std::filesystem::remove_all(path, error);
        }
    } directory;
    auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    readbackDeviceProc = context.deviceProc;
    readbackCopyImageToBuffer = context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer");
    context.deviceProc = &ReadbackDeviceProc;
    GuestTextureResource descriptor{};
    descriptor.width = 4;
    descriptor.height = 2;
    descriptor.mipCount = 5;
    descriptor.lastLevel = 4;
    descriptor.format = 20;
    descriptor.tileMode = TextureTileMode::kLinear;
    descriptor.dimension = TextureDimension::k2DArray;
    descriptor.depthOrLastArray = 1;
    const auto geometry = DescribeSurface(descriptor);
    GuestBlock block(static_cast<std::size_t>(geometry.guestBytes));
    descriptor.baseAddress = reinterpret_cast<std::uintptr_t>(block.Surface());
    Require(geometry.imageLevels == 3u && geometry.layers == 2u, "extra-mip diagnostic fixture does not have a three-level chain and two layers");
    const std::array baseValues{std::byte{0xa5}, std::byte{0x3c}};
    for (std::uint32_t layer = 0; layer < geometry.layers; ++layer) {
        for (std::uint32_t y = 0; y < descriptor.height; ++y) {
            const auto offset = geometry.GuestOffset(layer, geometry.mips[0]) + y * geometry.mips[0].pitchBytes;
            std::fill_n(block.Surface() + offset, descriptor.width * 4u, baseValues[layer]);
        }
    }
    std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
    auto texture = StorageTexture::Create(context, *context.detiler, descriptor, 0);
    if (auto* recorder = Recorder::Active()) recorder->Sync();
    char name[80];
    std::snprintf(name, sizeof(name), "storage_direct_%llx_0.raw", static_cast<unsigned long long>(descriptor.baseAddress));
    Require(!std::filesystem::exists(name), "extra-mip readback file already exists");
    StorageTexture::FlushDumpSelected("closed extra-mip fixture gate");
    Require(!std::filesystem::exists(name), "extra-mip readback ignored its closed gate");
    { std::ofstream gate("extra-mip-readback.ready"); Require(gate.good(), "cannot create extra-mip readback fixture gate"); }
    readbackImages = {texture->Image(), texture->Image(3), texture->Image(4)};
    readbackImageLayers.fill(geometry.imageLayers);
    Require(readbackImages[0] != readbackImages[1] && readbackImages[0] != readbackImages[2] && readbackImages[1] != readbackImages[2], "extra-mip diagnostic fixture does not have distinct tail images");
    readbackCopies.clear();
    captureReadback = true;
    StorageTexture::FlushDumpSelected("extra-mip fixture readback");
    captureReadback = false;
    for (const auto& copy : readbackCopies) {
        const auto& region = copy.region;
        const auto& subresource = region.imageSubresource;
        const auto image = std::find(readbackImages.begin(), readbackImages.end(), copy.image);
        Require(image != readbackImages.end(), "extra-mip diagnostic copy used an unexpected source image");
        const auto imageIndex = static_cast<std::size_t>(image - readbackImages.begin());
        const auto guestMip = imageIndex == 0u ? subresource.mipLevel : geometry.imageLevels + imageIndex - 1u;
        Require(guestMip < descriptor.mipCount, "extra-mip diagnostic copy used an unexpected source mip");
        const auto layers = subresource.layerCount == VK_REMAINING_ARRAY_LAYERS ? geometry.imageLayers - subresource.baseArrayLayer : subresource.layerCount;
        const auto rowLength = region.bufferRowLength == 0u ? region.imageExtent.width : region.bufferRowLength;
        const auto imageHeight = region.bufferImageHeight == 0u ? region.imageExtent.height : region.bufferImageHeight;
        const auto layerBytes = VkDeviceSize{rowLength} * imageHeight * region.imageExtent.depth * 4u;
        for (std::uint32_t index = 0; index < layers; ++index) {
            const auto layer = subresource.baseArrayLayer + index;
            const auto& mip = geometry.mips[guestMip];
            Require(region.imageOffset.x == 0 && region.imageOffset.y == 0 && region.imageOffset.z == geometry.CopyDepth(layer) &&
                region.imageExtent.width == mip.width && region.imageExtent.height == mip.height && region.imageExtent.depth == 1u,
                "extra-mip diagnostic copy does not cover the guest mip dimensions");
            Require(region.bufferOffset + index * layerBytes == geometry.LinearLayerOffset(layer) + geometry.mips[guestMip].linearOffset, "extra-mip diagnostic copy writes a mip or layer to another destination slot");
        }
    }
    for (std::uint32_t mip = 0; mip < descriptor.mipCount; ++mip) {
        const auto image = readbackImages[mip < 3u ? 0u : mip - 2u];
        const auto physicalMip = mip < 3u ? mip : 0u;
        for (std::uint32_t layer = 0; layer < geometry.layers; ++layer) {
            Require(std::any_of(readbackCopies.begin(), readbackCopies.end(), [&](const ReadbackCopy& copy) {
                const auto& subresource = copy.region.imageSubresource;
                return copy.image == image && subresource.mipLevel == physicalMip && subresource.baseArrayLayer <= layer && layer - subresource.baseArrayLayer < subresource.layerCount;
            }), "extra-mip diagnostic readback omitted a mip or array layer");
        }
    }
    std::filesystem::remove("extra-mip-readback.ready");
    std::ifstream file(name, std::ios::binary);
    std::array<std::uint32_t, 3> header{};
    file.read(reinterpret_cast<char*>(header.data()), sizeof(header));
    Require(file.good() && header[0] == geometry.mips[0].pitchBytes / 4u && header[1] == descriptor.height && header[2] == VK_FORMAT_R32_UINT, "extra-mip readback header mismatch");
    std::vector<std::byte> pixels(static_cast<std::size_t>(geometry.mips[0].linearSize * geometry.layers));
    file.read(reinterpret_cast<char*>(pixels.data()), static_cast<std::streamsize>(pixels.size()));
    Require(file.good() && file.peek() == std::char_traits<char>::eof(), "extra-mip readback file size mismatch");
    for (std::uint32_t layer = 0; layer < geometry.layers; ++layer) {
        for (std::uint32_t y = 0; y < descriptor.height; ++y) {
            for (std::uint32_t x = 0; x < descriptor.width * 4u; ++x) {
                const auto offset = layer * geometry.mips[0].linearSize + y * geometry.mips[0].pitchBytes + x;
                Require(pixels[offset] == baseValues[layer], "extra-mip diagnostic readback changed a base-level pixel or swapped array layers");
            }
        }
    }
    file.close();
    std::filesystem::remove(name);
    texture.reset();
    std::puts("extra-mip physical/extra-image diagnostic readback passed");
}

}

int main(int argc, char** argv) {
    try {
        const std::string mode = argc == 2 ? argv[1] : "";
        const bool singlePass = mode == "--single-pass";
        Require(argc == 1 || mode == "--recorded" || mode == "--immediate" || mode == "--readback" || mode == "--clearmip" || mode == "--mirror" || mode == "--layer-borrow" || singlePass, "unknown extra-mip fixture mode");
        if (mode == "--recorded" || mode == "--immediate") {
            SetProcessEnvVar("APS5_PROFILE_DRAW", "1");
            SetProcessEnvVar("APS5_SYNC_DRAWS", mode == "--immediate" ? "1" : "");
        }
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (mode == "--layer-borrow") return CheckLayerBorrow(*device) ? 0 : VulkanTestSkipped;
        if (mode == "--readback") { CheckReadback(*device); return 0; }
        if (mode == "--clearmip") { CheckPartialMipClears(*device); return 0; }
        if (mode == "--mirror") { CheckMirrorPublication(*device); return 0; }
        if (mode == "--recorded" || mode == "--immediate") {
            CheckDraw(*device, mode == "--recorded", 1u);
            CheckDraw(*device, mode == "--recorded", 3u);
            return 0;
        }
        if (singlePass) {
            const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
            if (!context.singlePassStorage || context.hostImportAlignment == 0) {
                std::puts("extra-mip single-pass transfer requires host imports and unformatted storage image reads and writes");
                return VulkanTestSkipped;
            }
        }
        CheckCase(*device, 512u, 256u, 12u, 75u, TextureTileMode::kD64KBX, ColorTileMode::D64KBX, 1u, singlePass);
        CheckCase(*device, 32u, 16u, 8u, 20u, TextureTileMode::kR64KBX, ColorTileMode::RenderTarget, 2u, singlePass);
        CheckCase(*device, 7u, 3u, 6u, 20u, TextureTileMode::kLinear, ColorTileMode::Linear, 2u, singlePass);
        CheckCase(*device, 1u, 1u, 16u, 20u, TextureTileMode::kLinear, ColorTileMode::Linear, 2u, singlePass);
        CheckCase(*device, 32u, 16u, 6u, 20u, TextureTileMode::kR64KBX, ColorTileMode::RenderTarget, 2u, singlePass, MipChain::PhysicalLevels);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
