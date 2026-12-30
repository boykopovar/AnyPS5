#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DccMetadata.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureDetiler.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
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

using AgcDriver::Graphics::Recorder;
using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::StorageTexture;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 32;
constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t GuestReadWrite = 0x04u;
constexpr std::uint32_t Drawn = 0x13572468u;
constexpr std::uint32_t Stored = 0x2468ace0u;
constexpr std::uint32_t Before = 0x5a5a5a5au;
constexpr std::size_t GuestBytes = 3u * BlockBytes;
const AgcDriver::Graphics::ColorTargetLayout TargetLayout(Width, Height, AgcDriver::Graphics::ColorTileMode::RenderTarget, 4);

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 9> PixelCode{
    0x7e000f00, 0x7e0202ff, Drawn, 0xe0702000, 0x80010100, 0x7e0e02f2, 0xf800180f, 0x07070707, 0xbf810000,
};

void Skipped(const std::string& what) {
    const auto* watch = std::getenv("APS5_WRITE_WATCH_IMPORTS");
    Require(watch == nullptr || std::getenv("APS5_NO_HOST_IMPORT") != nullptr, what + ": the surfaces are not imported and watched");
    std::cout << what << ": skipped, the surfaces are not imported and watched\n";
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t stride, std::uint32_t count) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), count, 0x01016facu};
}

void Draw(AgcDriver::VulkanDevice& device, const void* output, const void* pixels) {
    static const std::vector<std::array<float, 4>> triangles{
        {-1.0f, -1.0f, 0.5f, 1.0f}, {1.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 1.0f, 0.5f, 1.0f},
        {1.0f, -1.0f, 0.5f, 1.0f}, {1.0f, 1.0f, 0.5f, 1.0f}, {-1.0f, 1.0f, 0.5f, 1.0f},
    };
    constexpr std::uint32_t WaveSize = 64u;
    const auto& target = device.Target();
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto vertexBuffer = BufferDescriptor(triangles.data(), 16u, static_cast<std::uint32_t>(triangles.size()));
    std::copy(vertexBuffer.begin(), vertexBuffer.end(), vertexUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {WaveSize, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertex.useCache = false;
    const auto vertexResult = ShaderRecompiler::Recompile(vertex);
    const auto vertexPush = static_cast<std::uint32_t>(vertexResult.pushConstants.size());
    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    pixel.posX = true;
    pixel.posY = true;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    std::vector<std::uint32_t> pixelUserData(16, 0u);
    const auto buffer = BufferDescriptor(output, 4u, Width);
    std::copy(buffer.begin(), buffer.end(), pixelUserData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(PixelCode.data()), std::as_bytes(std::span(PixelCode))}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(PixelCode.data()), PixelCode, 0, {}},
        {WaveSize, 0, pixelUserData, std::nullopt, pixel, std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    fragment.useCache = false;
    const auto pixelResult = ShaderRecompiler::Recompile(fragment);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertexResult, 0},
        {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)}
    }};
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, WaveSize, WaveSize, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(pixels), {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, TargetLayout.Bytes(), 0xe4u, AgcDriver::Graphics::ColorTileMode::RenderTarget};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {Width, Height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(Height), static_cast<float>(Width), -static_cast<float>(Height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {Width, Height}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    state.blendConstants = {};
    device.Draw(state, AgcDriver::Pm4::DrawParameters{0, static_cast<std::uint32_t>(triangles.size()), 0, 1, 0, false}, shaders);
}

void DrawTest(AgcDriver::VulkanDevice& device, std::uint32_t* words) {
    constexpr std::size_t BlockWords = BlockBytes / 4u;
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(words));
    std::fill_n(words, 2u * BlockWords, Before);
    auto* recorder = Recorder::Active();
    Require(recorder != nullptr, "composed draw output: the device has no recorder");
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if (!AgcDriver::GuestMemory::Watched(address, 2u * BlockBytes) || context.hostImportAlignment == 0u || AgcDriver::Graphics::HostImportFor(context, address, 2u * BlockBytes) == nullptr || !AgcDriver::GuestMemory::Watched(address, 2u * BlockBytes)) {
        Skipped("composed draw output");
        return;
    }
    const std::array<std::uint32_t, 8> descriptor{
        static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (20u << 20u) | (3u << 30u), 31u | (127u << 14u), 0xfacu | (0x1bu << 20u) | (9u << 28u), 0u, 0u, 0u, 0u,
    };
    const auto image = StorageTexture::Create(context, *context.detiler, AgcDriver::Graphics::DecodeTextureResource(descriptor), 0);
    const char* refusal = nullptr;
    Require(image != nullptr && image->FillClear(std::array<std::uint32_t, 4>{Stored, Stored, Stored, Stored}, StorageTexture::WholeImage, refusal), "composed draw output: the image could not be filled");
    Require(TargetLayout.Bytes() <= BlockBytes, "composed draw output: the color target does not fit its block");
    Draw(device, words + BlockWords, words + 2u * BlockWords);
    Require(Recorder::SnapshotWriteOverlaps(address + BlockBytes, BlockBytes), "composed draw output: the draw's buffer write is not pending");
    const auto images = StorageTexture::PendingImagesOver(context, address, 2u * BlockBytes);
    Require(images.has_value() && images->size() == 1u, "composed draw output: the pending image was not found");
    const auto copies = StorageTexture::ComposedImportCopies();
    const auto waits = Recorder::WorkSyncCount();
    const auto composed = StorageTexture::ComposeGuestBytes(context, *recorder, address, 2u * BlockBytes, *images);
    Require(composed != nullptr, "composed draw output: the bytes were not composed");
    Require(StorageTexture::ComposedImportCopies() - copies == 1u && Recorder::WorkSyncCount() == waits, "composed draw output: the draw's output was not copied from its import without a CPU wait");
    recorder->Sync();
    composed->Invalidate();
    const auto* read = reinterpret_cast<const std::uint32_t*>(composed->Bytes().data());
    for (std::size_t word = 0; word < 2u * BlockWords; ++word) {
        const auto expected = word < BlockWords ? Stored : word < BlockWords + Width ? Drawn : Before;
        Require(read[word] == expected, "composed draw output: word " + std::to_string(word) + " is " + std::to_string(read[word]) + ", expected " + std::to_string(expected));
    }
    static_cast<void>(StorageTexture::FlushPending(address, 2u * BlockBytes, nullptr, "composed draw output test"));
    recorder->Sync();
}

struct GuestBlock {
    static constexpr std::uint32_t SurfaceSide = 128u;
    static constexpr std::size_t SurfaceBytes = BlockBytes;
    static constexpr std::size_t Bytes = SurfaceBytes * 8u;

    GuestBlock() : memory(GuestArena::GuestArenaAllocate_nid_postfix(Bytes, BlockBytes)) {
        Require(memory != nullptr, "composed guest writes: cannot reserve guest memory");
        GuestArena::GuestArenaCommit_nid_postfix(memory, Bytes, GuestReadWrite, Bytes);
        auto* texels = static_cast<std::uint32_t*>(memory);
        for (std::size_t texel = 0; texel < Bytes / 4u; ++texel) texels[texel] = static_cast<std::uint32_t>(texel * 2654435761u);
        GuestAllocations::Mutation().Add(memory, Bytes, true, true, true);
    }
    ~GuestBlock() { GuestAllocations::Mutation().Remove(memory); }
    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;
    std::uint64_t Surface(std::uint32_t surface) const { return reinterpret_cast<std::uint64_t>(memory) + surface * SurfaceBytes; }

    void* memory = nullptr;
};

std::array<std::uint32_t, 8> GuestDescriptor(std::uint64_t address, std::uint32_t side) {
    return {
        static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (20u << 20u) | (((side - 1u) & 3u) << 30u), ((side - 1u) >> 2u) | ((side - 1u) << 14u), 0xfacu | (0x1bu << 20u) | (9u << 28u), 0u, 0u, 0u, 0u,
    };
}

Recorder* labelRecorder = nullptr;
std::uint64_t labelTarget = 0u;
const AgcDriver::Graphics::HostImport* labelImport = nullptr;
constexpr std::array<std::uint32_t, 2> QueuedLabel{0x51525354u, 0x61626364u};

void recordQueuedLabel() {
    Recorder::ForgetQueuedLabels();
    const auto bytes = std::as_bytes(std::span(QueuedLabel));
    static_cast<void>(labelRecorder->Commands());
    labelRecorder->RecordStore(labelImport->buffer, AgcDriver::Graphics::HostImportOffset(*labelImport, labelTarget), bytes, labelTarget);
    labelRecorder->NoteLabel(labelTarget, bytes, 4001u, 0u);
}

void WriteTests(AgcDriver::VulkanDevice& device) {
    using AgcDriver::Graphics::StorageTexture;
    using AgcDriver::Graphics::PublishScope;
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    auto& detiler = *context.detiler;
    GuestBlock block;
    constexpr auto Block = GuestBlock::SurfaceBytes;
    static_assert(Block == 65536u);
    const auto address = block.Surface(0u);
    const auto gap = block.Surface(1u);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    auto& recorder = *Recorder::Active();
    if (!AgcDriver::GuestMemory::Watched(address, GuestBlock::Bytes)) {
        Skipped("composed guest writes");
        return;
    }
    const auto imageOver = [&](std::uint64_t at, std::uint32_t side) {
        auto image = StorageTexture::Create(context, detiler, AgcDriver::Graphics::DecodeTextureResource(GuestDescriptor(at, side)), 0);
        Require(image != nullptr, "composed guest writes: no storage image");
        return image;
    };
    std::uint32_t value = 0x21000000u;
    const auto fill = [&](StorageTexture& image) {
        const char* refusal = nullptr;
        ++value;
        Require(image.FillClear(std::array<std::uint32_t, 4>{value, value, value, value}, StorageTexture::WholeImage, refusal), refusal != nullptr ? refusal : "composed guest writes: an image could not be filled");
        return value;
    };
    const auto first = imageOver(address, GuestBlock::SurfaceSide);
    const auto second = imageOver(gap, GuestBlock::SurfaceSide);
    const auto large = imageOver(block.Surface(4u), GuestBlock::SurfaceSide * 2u);
    recorder.Sync();
    const auto check = [&](const std::string& name, std::size_t bytes, std::uint64_t copies, std::uint64_t waits, auto&& writes) {
        const std::string what = "composed guest writes: " + name;
        const std::vector<std::byte> before(reinterpret_cast<const std::byte*>(gap), reinterpret_cast<const std::byte*>(address + bytes));
        const auto stored = fill(*first);
        writes();
        const auto images = StorageTexture::PendingImagesOver(context, address, bytes);
        Require(images.has_value() && images->size() == 1u && images->front() == first, what + ": the pending image was not found over the surface");
        const auto copied = StorageTexture::ComposedImportCopies();
        const auto waited = Recorder::WorkSyncCount();
        const auto ownWaits = StorageTexture::ComposingCpuWaits();
        const auto composed = StorageTexture::ComposeGuestBytes(context, recorder, address, bytes, *images);
        Require(composed != nullptr, what + ": the bytes were not composed");
        const auto newCopies = StorageTexture::ComposedImportCopies() - copied;
        const auto newWaits = Recorder::WorkSyncCount() - waited;
        Require(StorageTexture::ComposingCpuWaits() - ownWaits == waits, what + ": the waits counted for composing are not the waits it made");
        recorder.Sync();
        composed->Invalidate();
        const auto* words = reinterpret_cast<const std::uint32_t*>(composed->Bytes().data());
        Require(std::all_of(words, words + Block / 4u, [&](std::uint32_t word) { return word == stored; }), what + ": the pending image's bytes are wrong");
        const auto* guest = reinterpret_cast<const std::byte*>(gap);
        Require(std::memcmp(before.data(), guest, before.size()) != 0, what + ": the write did not reach guest memory");
        std::size_t wrong = 0;
        for (std::size_t at = Block; at < bytes; ++at) wrong += composed->Bytes()[at] != guest[at - Block] ? 1u : 0u;
        Require(wrong == 0u, what + ": " + std::to_string(wrong) + " composed bytes differ from guest memory after the write");
        Require(newCopies == copies && newWaits == waits, what + ": " + std::to_string(newCopies) + " copies from imports and " + std::to_string(newWaits) + " CPU waits, expected " + std::to_string(copies) + " and " + std::to_string(waits));
        static_cast<void>(StorageTexture::FlushPending(address, GuestBlock::Bytes, nullptr, "composed guest writes test"));
        recorder.Sync();
        std::cout << what << ": " << newCopies << " copies from imports, " << newWaits << " CPU waits\n";
    };
    const auto importOf = [&](std::uint64_t at, std::size_t bytes) { return AgcDriver::Graphics::HostImportFor(context, at, bytes); };
    const auto fillGuest = [&](std::uint64_t at, std::size_t bytes) {
        const auto* import = importOf(at, bytes);
        Require(import != nullptr, "composed guest writes: a filled range has no import");
        context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(recorder.Commands(), import->buffer, AgcDriver::Graphics::HostImportOffset(*import, at), bytes, ++value);
        recorder.NotePendingWrite(at, bytes);
    };
    const std::array<std::uint32_t, 2> label{0x31323334u, 0x41424344u};
    const auto labelBytes = std::as_bytes(std::span(label));
    check("a label the CPU stores when its batch completes", 2u * Block, 0u, 1u, [&] {
        static_cast<void>(recorder.Commands());
        recorder.AfterCompletions(gap + 128u, labelBytes, 4000u, 0u, false);
    });
    static_cast<void>(fill(*large));
    StorageTexture::FlushAllPending("idle");
    Require(!Recorder::SnapshotWriteOverlaps(block.Surface(4u), 4u * Block), "composed guest writes: an idle store returned before its bytes reached guest memory");
    check("a label beside the results of an idle store", 8u * Block, 0u, 1u, [&] {
        static_cast<void>(recorder.Commands());
        recorder.AfterCompletions(gap + 256u, labelBytes, 4002u, 0u, false);
    });
    if (context.hostImportAlignment == 0u || importOf(address, GuestBlock::Bytes) == nullptr || !AgcDriver::GuestMemory::Watched(address, GuestBlock::Bytes)) {
        Skipped("composed guest writes, the GPU's own");
        return;
    }
    check("a fill", 2u * Block, 1u, 0u, [&] { fillGuest(gap, Block); });
    check("a copy", 2u * Block, 1u, 0u, [&] {
        const auto* import = importOf(address, GuestBlock::Bytes);
        AgcDriver::Graphics::CopyBuffer(context, recorder.Commands(), import->buffer, AgcDriver::Graphics::HostImportOffset(*import, block.Surface(3u)), import->buffer, AgcDriver::Graphics::HostImportOffset(*import, gap), Block);
        recorder.NotePendingWrite(gap, Block);
    });
    check("a fill in an earlier batch that has not completed", 2u * Block, 1u, 0u, [&] {
        fillGuest(gap, Block);
        recorder.Submit();
        Require(recorder.InFlightBatches() != 0u, "composed guest writes: the earlier batch completed by itself");
    });
    check("another image's store-back", 2u * Block, 1u, 0u, [&] {
        static_cast<void>(fill(*second));
        Require(StorageTexture::FlushPending(gap, Block, nullptr, "composed guest writes test", PublishScope::None), "composed guest writes: the second image left nothing pending");
        Require(Recorder::SnapshotWriteOverlaps(gap, Block), "composed guest writes: the store-back was not recorded");
    });
    check("a queued store of compression keys", 2u * Block, 1u, 0u, [&] {
        AgcDriver::Graphics::MarkDccUncompressed(context, gap, 4096u * 256u, 4096u);
        Require(recorder.QueuedKeyStoreOverlaps(gap, 4096u), "composed guest writes: the key store was not queued");
    });
    check("a queued label store", 2u * Block, 1u, 0u, [&] {
        const auto* import = importOf(gap, Block);
        static_cast<void>(recorder.Commands());
        recorder.RecordStore(import->buffer, AgcDriver::Graphics::HostImportOffset(*import, gap + 384u), labelBytes, gap + 384u);
        recorder.NoteLabel(gap + 384u, labelBytes, 4003u, 0u);
    });
    check("a label its queue has not recorded yet", 2u * Block, 1u, 0u, [&] {
        labelRecorder = &recorder;
        labelTarget = gap + 512u;
        labelImport = importOf(gap, Block);
        Recorder::SetQueuedLabelRecorder(&recordQueuedLabel);
        Recorder::NoteQueuedLabel(labelTarget, std::as_bytes(std::span(QueuedLabel)), 4001u, 0u);
    });
    Recorder::SetQueuedLabelRecorder(nullptr);
    if (AgcDriver::Graphics::UnitShadowEnabled()) {
        static_cast<void>(fill(*large));
        static_cast<void>(StorageTexture::FlushPending(block.Surface(4u), 4u * Block, nullptr, "composed guest writes test", PublishScope::None));
        Require(AgcDriver::Graphics::AnyShadowedOverlaps(block.Surface(4u), 4u * Block), "composed guest writes: the large image's results did not go to the shadow");
        check("results in the shadow of the import", 8u * Block, 1u, 0u, [&] { fillGuest(gap, 256u); });
    }
    {
        static_cast<void>(fill(*first));
        const auto images = StorageTexture::PendingImagesOver(context, address, 2u * Block);
        Require(images.has_value() && !images->empty(), "composed guest writes: no pending image for the refusals");
        fillGuest(gap, Block);
        using Refusal = StorageTexture::ComposeRefusal;
        for (const auto refusal : {Refusal::Shadowed, Refusal::Unwatched, Refusal::NoImport}) {
            StorageTexture::RefuseComposingForTest(refusal);
            const auto composed = StorageTexture::ComposeGuestBytes(context, recorder, address, 2u * Block, *images);
            StorageTexture::RefuseComposingForTest(Refusal::None);
            Require(composed == nullptr, "composed guest writes: bytes were composed although their guest range could not be read on the GPU");
        }
        Recorder other(context, true);
        Require(StorageTexture::ComposeGuestBytes(context, other, address, 2u * Block, *images) == nullptr, "composed guest writes: bytes were composed on a recorder whose writes are not tracked");
        static_cast<void>(StorageTexture::FlushPending(address, 2u * Block, nullptr, "composed guest writes test"));
        recorder.Sync();
    }
}

void ImportSpanTests(AgcDriver::VulkanDevice& device) {
    using AgcDriver::Graphics::StorageTexture;
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    auto& detiler = *context.detiler;
    constexpr auto Block = GuestBlock::SurfaceBytes;
    GuestBlock block;
    struct Pieces {
        std::uint64_t base;
        Pieces(const GuestBlock& block) : base(block.Surface(0u)) {
            GuestAllocations::Mutation mutation;
            mutation.Remove(block.memory);
            mutation.Add(reinterpret_cast<void*>(base), 2u * Block, true, true, true);
            mutation.Add(reinterpret_cast<void*>(base + 2u * Block), Block, true, true, true);
        }
        ~Pieces() { GuestAllocations::Mutation().Remove(reinterpret_cast<void*>(base + 2u * Block)); }
    } pieces(block);
    const auto address = block.Surface(0u);
    std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
    auto& recorder = *Recorder::Active();
    if (context.hostImportAlignment == 0u || !AgcDriver::GuestMemory::Watched(address, 3u * Block) || AgcDriver::Graphics::HostImportFor(context, address, 2u * Block) == nullptr) {
        Skipped("composed import span");
        return;
    }
    const auto image = StorageTexture::Create(context, detiler, AgcDriver::Graphics::DecodeTextureResource(GuestDescriptor(address, GuestBlock::SurfaceSide)), 0);
    const char* refusal = nullptr;
    Require(image != nullptr && image->FillClear(std::array<std::uint32_t, 4>{7u, 7u, 7u, 7u}, StorageTexture::WholeImage, refusal), "composed import span: the image could not be filled");
    for (std::uint32_t piece = 1u; piece <= 2u; ++piece) {
        const auto at = block.Surface(piece);
        const auto* import = AgcDriver::Graphics::HostImportFor(context, at, Block);
        Require(import != nullptr, "composed import span: a block has no import");
        context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(recorder.Commands(), import->buffer, AgcDriver::Graphics::HostImportOffset(*import, at), Block, 0x100u + piece);
        recorder.NotePendingWrite(at, Block);
    }
    const auto sources = AgcDriver::Graphics::ExistingHostImportCopies(context, address + Block, 2u * Block);
    Require(sources.size() == 2u, "composed import span: the written range is in " + std::to_string(sources.size()) + " imports, not two");
    Require(AgcDriver::Graphics::WatchedAfterSettle(context, address, 3u * Block), "composed import span: the surfaces are not watched");
    const auto images = StorageTexture::PendingImagesOver(context, address, 3u * Block);
    Require(images.has_value() && images->size() == 1u, "composed import span: the pending image was not found");
    const auto copied = StorageTexture::ComposedImportCopies();
    const auto waited = Recorder::WorkSyncCount();
    const auto composed = StorageTexture::ComposeGuestBytes(context, recorder, address, 3u * Block, *images);
    Require(composed != nullptr && StorageTexture::ComposedImportCopies() - copied == 2u && Recorder::WorkSyncCount() == waited, "composed import span: the bytes were not copied from both imports without a wait");
    recorder.Sync();
    composed->Invalidate();
    const auto* words = reinterpret_cast<const std::uint32_t*>(composed->Bytes().data());
    for (std::uint32_t piece = 0u; piece < 3u; ++piece) {
        const auto expected = piece == 0u ? 7u : 0x100u + piece;
        Require(std::all_of(words + piece * Block / 4u, words + (piece + 1u) * Block / 4u, [&](std::uint32_t word) { return word == expected; }), "composed import span: block " + std::to_string(piece) + " holds other bytes");
    }
    static_cast<void>(StorageTexture::FlushPending(address, 3u * Block, nullptr, "composed import span test"));
    recorder.Sync();
    std::cout << "composed import span: a written range in two imports was read from both without a CPU wait\n";
}

}

int main() {
    try {
        std::unique_lock gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        auto* words = static_cast<std::uint32_t*>(GuestArena::GuestArenaAllocate_nid_postfix(GuestBytes, BlockBytes));
        Require(words != nullptr, "composed draw output: cannot reserve guest memory");
        GuestArena::GuestArenaCommit_nid_postfix(words, GuestBytes, GuestReadWrite, GuestBytes);
        GuestAllocations::Mutation().Add(words, GuestBytes, true, true, true);
        DrawTest(*device, words);
        WriteTests(*device);
        ImportSpanTests(*device);
        device->WaitIdle();
        GuestAllocations::Mutation().Remove(words);
        std::cout << "composed guest writes tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
