#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTextureLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderInputState.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "../WatchedBlock.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using namespace AgcDriver::Graphics;
using ShaderRecompiler::ShaderStage;
using Words = std::vector<std::uint32_t>;

constexpr std::uint32_t Side = 256;
constexpr std::uint32_t Samples = 4;
constexpr std::size_t Tile = 65536;
constexpr std::size_t ArenaBytes = 64u * Tile;
constexpr std::uint32_t Float32Export = 9;
constexpr std::uint32_t Red = 0xff0000ffu;
constexpr std::uint32_t Green = 0xff00ff00u;
constexpr std::uint32_t Blue = 0xffff0000u;
constexpr char StillOwned[] = "is not implemented";

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000};

constexpr std::array<std::array<float, 4>, 3> Triangle{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}
}};

alignas(256) std::array<std::uint32_t, 64> pixelProgram{};

class Arena {
public:
    Arena() : data(AllocateWatched(ArenaBytes, Tile)) {
        if (data == nullptr) return;
        GuestAllocations::Mutation mutation;
        mutation.Add(data, ArenaBytes, true, true, true);
    }

    ~Arena() {
        if (data == nullptr) return;
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(data);
        }
        ReleaseWatched(data, ArenaBytes);
    }

    Arena(const Arena&) = delete;
    Arena& operator=(const Arena&) = delete;

    bool Usable() const { return data != nullptr; }
    std::uint64_t At(std::size_t offset) const { return reinterpret_cast<std::uintptr_t>(data) + offset; }
    std::uint32_t* WordsAt(std::size_t offset) const { return reinterpret_cast<std::uint32_t*>(static_cast<std::byte*>(data) + offset); }

private:
    void* data;
};

class Scene {
public:
    explicit Scene(AgcDriver::VulkanDevice& device) : device(device), context(AgcDriver::VulkanDeviceTestAccess::ContextOf(device)) {
        Require(arena.Usable(), "the guest memory of the test is not write-watched");
        auto* words = arena.WordsAt(0);
        for (std::size_t index = 0; index < ArenaBytes / 4u; ++index) words[index] = Pattern(index);
    }

    ~Scene() {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        device.SubmitRecorded(true);
        device.WaitIdle();
        ClearMultisampleTargets(device.Device());
        ClearCachedTextures(device.Device());
    }

    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    static std::uint32_t Pattern(std::size_t index) { return static_cast<std::uint32_t>(index * 2654435761u + 7u); }

    static std::size_t ColorBytes(const ColorTarget& target) { return std::size_t{target.extent.width} * target.extent.height * Samples * 4u; }

    ColorTarget Plain(std::size_t offset, std::uint32_t side = Side) const {
        ColorTarget target{};
        target.address = target.surfaceAddress = arena.At(offset);
        target.extent = target.surfaceExtent = {side, side};
        target.format = VK_FORMAT_R8G8B8A8_UNORM;
        target.componentMapping = 0xe4u;
        target.elementBytes = 4;
        target.samples = Samples;
        target.tileMode = ColorTileMode::RenderTarget;
        target.bytes = ColorTargetLayout(side, side, target.tileMode, target.elementBytes).Bytes();
        Require(MultisampledColorBytes(target) == ColorBytes(target), "the color footprint of the test target differs from its slot");
        return target;
    }

    ColorTarget Compressed(std::size_t offset, std::size_t keys, std::uint32_t side = Side) const {
        auto target = Plain(offset, side);
        target.dccAddress = arena.At(keys);
        target.dccPipeAligned = true;
        target.dccAlphaOnMsb = true;
        return target;
    }

    ColorTarget FastCleared(std::size_t offset, std::size_t cmask, std::uint32_t clearWord) const {
        auto target = Plain(offset);
        target.cmaskAddress = arena.At(cmask);
        target.cmaskBytes = CmaskBytes(Side, Side);
        target.cmaskFastClear = true;
        target.clearWords = {clearWord, 0u};
        return target;
    }

    ColorTarget Single(std::size_t offset) const {
        auto target = Plain(offset);
        target.samples = 1;
        return target;
    }

    void Fill(std::uint64_t address, std::size_t bytes, std::uint32_t value) {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        const std::array<std::uint32_t, 4> pattern{value, value, value, value};
        Require(device.FillBuffer(address, bytes, pattern), "a metadata fill was not recorded on the GPU");
        NoteColorMetadataFill(address, bytes, value);
    }

    void FillKeys(const ColorTarget& target, std::uint32_t code) { Fill(target.dccAddress, MultisampledDccBytes(target), code * 0x01010101u); }
    void FillCmask(const ColorTarget& target, std::uint32_t code) { Fill(target.cmaskAddress, target.cmaskBytes, code * 0x01010101u); }

    void Draw(std::initializer_list<std::pair<ColorTarget, std::uint32_t>> outputs) {
        VkPipelineColorBlendAttachmentState blend{};
        blend.colorWriteMask = 0xf;
        State state{};
        state.stages = {ShaderPath::Vertex, 0u, 64u, 64u, std::nullopt, std::nullopt};
        AgcDriver::Registers registers{{0x1b6, 0x8000}, {0x1b3, 0}, {0x1b4, 0}, {0x203, 0}, {0x1c5, 0}};
        std::size_t at = 0;
        std::uint32_t slot = 0;
        for (const auto& [target, color] : outputs) {
            state.colors.push_back(target);
            state.colors.back().slot = state.colors.back().exportIndex = slot;
            state.blends.push_back(blend);
            for (std::uint32_t channel = 0; channel < 4; ++channel) {
                pixelProgram[at++] = 0x7e0002ffu | (channel << 17u);
                pixelProgram[at++] = std::bit_cast<std::uint32_t>(static_cast<float>((color >> (channel * 8u)) & 0xffu) / 255.0f);
            }
            const bool last = slot + 1u == outputs.size();
            pixelProgram[at++] = 0xf800000fu | (slot << 4u) | (last ? 0x1800u : 0u);
            pixelProgram[at++] = 0x03020100u;
            registers[0x1c5] |= Float32Export << (slot * 4u);
            ++slot;
        }
        pixelProgram[at++] = 0xbf810000u;
        state.color = state.colors.front();
        state.hasColorTarget = true;
        state.renderExtent = state.color.extent;
        const auto [width, height] = state.renderExtent;
        state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        state.viewport = {0, static_cast<float>(height), static_cast<float>(width), -static_cast<float>(height), 0, 1};
        state.scissor = {{0, 0}, {width / 2u, height}};
        state.cullMode = VK_CULL_MODE_NONE;
        state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        state.blend = blend;
        state.samples = Samples;

        const auto target = device.Target();
        const auto address = reinterpret_cast<std::uintptr_t>(Triangle.data());
        const std::array<std::uint32_t, 4> vertexUserData{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (16u << 16u), static_cast<std::uint32_t>(Triangle.size()), 0x01016facu};
        const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
        ShaderRecompiler::RecompileRequest vertex{
            {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
            {64u, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
            target,
            {0, 0, 0, 64}
        };
        vertex.useCache = false;
        const auto vertexResult = ShaderRecompiler::Recompile(vertex);
        const auto vertexPush = static_cast<std::uint32_t>(vertexResult.pushConstants.size());
        const std::span<const std::uint32_t> pixelCode(pixelProgram.data(), at);
        const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(pixelCode.data()), std::as_bytes(pixelCode)}}};
        auto pixel = DecodePixelStageInfo(registers, ExportMappings(state));
        pixel.targetExportPacking = ExportPackings(state);
        ShaderRecompiler::RecompileRequest fragment{
            {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(pixelCode.data()), pixelCode, 0, {}},
            {64u, 0, {}, std::nullopt, pixel, std::nullopt, pixelMemory},
            target,
            PixelPushLayout(vertexPush, target)
        };
        fragment.useCache = false;
        const auto pixelResult = ShaderRecompiler::Recompile(fragment);
        const std::array<CompiledShader, 2> shaders{{
            {ShaderStage::Vertex, &vertexResult, 0},
            {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)}
        }};
        const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangle.size()), 0, 1, 0, false};
        device.Draw(state, draw, shaders);
    }

    void Bind(const ColorTarget& target) {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        static_cast<void>(MultisampleTargetView(context, target));
    }

    Words Held(const ColorTarget& target) {
        std::lock_guard lock(AgcDriver::GuestMemory::GpuMutex());
        const auto bytes = ReadMultisampleTargetSamples_nid_no_patch(context, target);
        Require(bytes.size() == ColorBytes(target), "the samples read back from a test target have another size");
        Words words(bytes.size() / 4u);
        std::memcpy(words.data(), bytes.data(), bytes.size());
        return words;
    }

    Words GuestSamples(const ColorTarget& target) const {
        const auto bytes = ColorBytes(target);
        const MultisampleTextureLayout layout(TextureTileMode::kR64KBX, 4u, Samples, target.extent.width, target.extent.height, 1u, target.pipeBankXor);
        Require(layout.Bytes() == bytes && layout.LinearBytes() == bytes, "the test layout differs from the color footprint");
        Words words(bytes / 4u);
        layout.Detile(std::span(reinterpret_cast<const std::byte*>(target.address), bytes), std::as_writable_bytes(std::span(words)));
        return words;
    }

    static void ExpectSamples(const ColorTarget& target, const Words& samples, std::uint32_t drawn, const Words& before, const std::string& what) {
        const std::size_t width = target.extent.width;
        for (std::size_t index = 0; index < samples.size(); ++index) {
            const auto x = index / Samples % width;
            const auto expected = x < width / 2u ? drawn : before[index];
            if (samples[index] == expected) continue;
            char text[256];
            std::snprintf(text, sizeof(text), "%s: sample %zu of pixel %zu,%zu holds 0x%08x, not 0x%08x", what.c_str(), index % Samples, x, index / Samples / width, samples[index], expected);
            Require(false, text);
        }
    }

    void ExpectDrawn(const ColorTarget& target, std::uint32_t drawn, const Words& before, const std::string& what) { ExpectSamples(target, Held(target), drawn, before, what); }

    void ExpectCleared(const ColorTarget& target, std::uint32_t drawn, std::uint32_t clear, const std::string& what) {
        ExpectDrawn(target, drawn, Words(ColorBytes(target) / 4u, clear), what);
    }

    bool Resident(const ColorTarget& target) {
        try {
            static_cast<void>(Held(target));
            return true;
        } catch (const std::runtime_error& error) {
            if (std::string(error.what()).find("requires an existing resident target") == std::string::npos) throw;
            return false;
        }
    }

    void ExpectRefused(const std::function<void()>& use, const std::string& what) {
        std::string refusal;
        try {
            use();
        } catch (const std::exception& error) {
            refusal = error.what();
        }
        Require(!refusal.empty(), what + " was accepted");
        Require(refusal.find(StillOwned) != std::string::npos || refusal.find("overlap another native owner") != std::string::npos, what + " failed with another error: " + refusal);
    }

    void ExpectKept(const ColorTarget& owner, std::uint32_t drawn, std::uint32_t clear, const std::function<void()>& use, const std::string& what) {
        ExpectRefused(use, what);
        Require(Resident(owner), what + " was refused but dropped the target whose samples it would lose");
        ExpectCleared(owner, drawn, clear, "the target kept when " + what + " was refused");
    }

    void ExpectKeptUnderWrite(const ColorTarget& owner, const std::function<void()>& use, const std::string& what) {
        ExpectRefused(use, what);
        std::string refusal;
        try {
            static_cast<void>(Held(owner));
        } catch (const std::runtime_error& error) {
            refusal = error.what();
        }
        Require(refusal.find("writes to a resident multisampled DCC target") != std::string::npos, what + " was refused but dropped the target whose samples it would lose");
    }

    bool Watched() const { return AgcDriver::GuestMemory::Watched(arena.At(0), ArenaBytes); }

    void Pass(const AgcDriver::Graphics::ColorMetadataPass& pass) { device.ColorMetadataPass(pass); }

private:
    Arena arena;
    AgcDriver::VulkanDevice& device;
    Context context;
};

void MetadataOverOwner(AgcDriver::VulkanDevice& device) {
    for (const bool dcc : {true, false}) {
        Scene scene(device);
        const std::string name = dcc ? "a DCC target" : "a CMASK target";
        const auto owner = scene.Compressed(0, 40u * Tile);
        const auto next = dcc ? scene.Compressed(20u * Tile, 3u * Tile) : scene.FastCleared(20u * Tile, 3u * Tile, Blue);
        scene.FillKeys(owner, 0x00u);
        scene.Draw({{owner, Red}});
        if (dcc) scene.FillKeys(next, 0xc0u);
        else scene.FillCmask(next, 0x00u);
        if (!scene.Watched()) {
            scene.ExpectKeptUnderWrite(owner, [&] { scene.Draw({{next, Green}}); }, "drawing " + name + " over refilled metadata in unwatched memory");
            continue;
        }
        scene.Draw({{next, Green}});
        Require(!scene.Resident(owner), "drawing " + name + " kept the samples of the owner its refilled metadata replaced");
        scene.ExpectCleared(next, Green, dcc ? 0xffffffffu : Blue, name + " over the samples of another target");
    }
}

void MetadataUnderNewerSamples(AgcDriver::VulkanDevice& device) {
    for (const bool dcc : {true, false}) {
        Scene scene(device);
        const std::string name = dcc ? "a DCC target" : "a CMASK target";
        const auto owner = scene.Compressed(0, 40u * Tile);
        const auto next = dcc ? scene.Compressed(20u * Tile, 3u * Tile) : scene.FastCleared(20u * Tile, 3u * Tile, Blue);
        if (dcc) scene.FillKeys(next, 0xc0u);
        else scene.FillCmask(next, 0x00u);
        scene.FillKeys(owner, 0x00u);
        scene.Draw({{owner, Red}});
        scene.ExpectKept(owner, Red, 0u, [&] { scene.Draw({{next, Green}}); }, "drawing " + name + " whose metadata lies under samples drawn after its last fill");
    }
}

void RefilledOverOwner(AgcDriver::VulkanDevice& device) {
    Scene scene(device);
    const auto kept = scene.Compressed(20u * Tile, 3u * Tile);
    const auto owner = scene.Compressed(0, 40u * Tile);
    scene.FillKeys(kept, 0x00u);
    scene.Draw({{kept, Green}});
    scene.FillKeys(owner, 0x00u);
    if (!scene.Watched()) {
        scene.ExpectKept(kept, Green, 0u, [&] { scene.Draw({{owner, Red}}); }, "drawing a DCC target over the keys of another one in unwatched memory");
        return;
    }
    scene.Draw({{owner, Red}});
    Require(scene.Resident(kept), "the owner over the keys of a DCC target dropped it, so no resident target is refilled");
    scene.FillKeys(kept, 0xc0u);
    scene.Draw({{kept, Blue}});
    Require(!scene.Resident(owner), "drawing a refilled DCC target kept the owner of the memory under its keys");
    scene.ExpectCleared(kept, Blue, 0xffffffffu, "a refilled DCC target");
}

void RefilledOutsideOfDraw(AgcDriver::VulkanDevice& device) {
    Scene scene(device);
    const auto target = scene.Compressed(0, 40u * Tile);
    scene.FillKeys(target, 0x00u);
    scene.Draw({{target, Green}});
    scene.FillKeys(target, 0xc0u);
    scene.Bind(target);
    Require(scene.Resident(target), "a refilled DCC target bound outside of a draw was dropped as the owner of its own keys");
    scene.ExpectCleared(target, 0xffffffffu, 0xffffffffu, "a refilled DCC target bound outside of a draw");
}

void RecreatedOverOwner(AgcDriver::VulkanDevice& device) {
    for (const bool refilled : {true, false}) {
        Scene scene(device);
        const auto first = scene.Compressed(20u * Tile, 3u * Tile);
        auto moved = first;
        moved.pipeBankXor = 0x100u;
        const auto owner = scene.Compressed(0, 40u * Tile);
        scene.FillKeys(first, 0x00u);
        scene.Draw({{first, Green}});
        scene.FillKeys(owner, 0x00u);
        if (!scene.Watched()) {
            scene.ExpectKept(first, Green, 0u, [&] { scene.Draw({{owner, Red}}); }, "drawing a DCC target over the keys of a target to recreate in unwatched memory");
            return;
        }
        scene.Draw({{owner, Red}});
        if (!refilled) {
            scene.ExpectKept(owner, Red, 0u, [&] { scene.Draw({{moved, Blue}}); }, "recreating a DCC target whose keys lie under samples drawn after their last fill");
            continue;
        }
        scene.FillKeys(moved, 0xc0u);
        scene.Draw({{moved, Blue}});
        Require(!scene.Resident(owner), "recreating a DCC target kept the owner of the memory under its refilled keys");
        scene.ExpectCleared(moved, Blue, 0xffffffffu, "a recreated DCC target");
    }
}

void PlainOverCompressed(AgcDriver::VulkanDevice& device) {
    for (const bool dcc : {true, false}) {
        Scene scene(device);
        const std::string name = dcc ? "DCC" : "CMASK";
        const auto owner = dcc ? scene.Compressed(4u * Tile, 40u * Tile) : scene.FastCleared(4u * Tile, 40u * Tile, Blue);
        const auto plain = scene.Plain(0);
        const auto before = scene.GuestSamples(plain);
        if (dcc) scene.FillKeys(owner, 0x00u);
        else scene.FillCmask(owner, 0x00u);
        scene.Draw({{owner, Red}});
        scene.Draw({{plain, Green}});
        Require(!scene.Resident(owner), "a plain target kept the samples of the " + name + " target under it");
        scene.ExpectDrawn(plain, Green, before, "a plain target over a " + name + " target");
    }
}

void PlainOverPlain(AgcDriver::VulkanDevice& device) {
    Scene scene(device);
    const auto owner = scene.Plain(4u * Tile);
    const auto plain = scene.Plain(0);
    const auto before = scene.GuestSamples(owner);
    scene.Draw({{owner, Red}});
    scene.Draw({{plain, Green}});
    Require(!scene.Resident(owner), "a plain target kept the samples of the plain target under it");
    Scene::ExpectSamples(owner, scene.GuestSamples(owner), Red, before, "the memory of a plain target under a new plain target");
    scene.ExpectDrawn(plain, Green, scene.GuestSamples(plain), "a plain target over a plain target");
}

void PlainOverSeveral(AgcDriver::VulkanDevice& device) {
    Scene scene(device);
    const auto base = scene.Compressed(0, 40u * Tile, Side / 2u);
    const auto inside = scene.Compressed(8u * Tile, 41u * Tile, Side / 2u);
    scene.FillKeys(base, 0x00u);
    scene.Draw({{base, Red}});
    scene.FillKeys(inside, 0x00u);
    scene.Draw({{inside, Blue}});
    scene.ExpectRefused([&] { scene.Draw({{scene.Plain(0), Green}}); }, "drawing a plain target over a DCC target at its base and another one");
    for (const auto& [owner, color] : {std::pair{base, Red}, std::pair{inside, Blue}}) {
        Require(scene.Resident(owner), "a refused plain draw dropped a DCC target under it");
        scene.ExpectCleared(owner, color, 0u, "a DCC target under a refused plain draw");
        scene.ExpectRefused([&] { RequireNoMultisampleTarget(owner.address, Scene::ColorBytes(owner), "a test read"); }, "a read of a DCC target under a refused plain draw");
    }
}

void PlainAtTheSameBase(AgcDriver::VulkanDevice& device) {
    Scene scene(device);
    const auto owner = scene.Compressed(0, 40u * Tile, 128u);
    const auto inside = scene.Compressed(8u * Tile, 42u * Tile, 128u);
    for (const auto& target : {owner, inside}) {
        scene.FillKeys(target, 0x00u);
        scene.Draw({{target, Red}});
    }
    auto plain = scene.Plain(0);
    plain.format = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    scene.ExpectRefused([&] { scene.Draw({{plain, Green}}); }, "drawing a plain target of another format at the base of a DCC target");
    for (const auto& target : {owner, inside}) {
        const std::string name = target.address == plain.address ? "the DCC target at the base" : "the DCC target inside the memory";
        Require(scene.Resident(target), "the refused plain draw dropped " + name + " of its target");
        scene.ExpectCleared(target, Red, 0u, name + " of a refused plain target");
    }
}

void ResolvedOverCompressed(AgcDriver::VulkanDevice& device) {
    Scene scene(device);
    const auto owner = scene.Compressed(4u * Tile, 40u * Tile);
    scene.FillKeys(owner, 0x00u);
    scene.Draw({{owner, Red}});
    ColorMetadataPass pass{};
    pass.mode = ColorMetadataPass::Mode::Resolve;
    pass.source = scene.Plain(0);
    pass.targets = {scene.Single(24u * Tile)};
    scene.ExpectRefused([&] { scene.Pass(pass); }, "resolving a plain target no draw rendered to over a DCC target");
    Require(scene.Resident(owner), "the refused resolve dropped the DCC target under its source");
    scene.ExpectCleared(owner, Red, 0u, "the DCC target under a refused resolve source");
}

void TargetsOfOneDraw(AgcDriver::VulkanDevice& device) {
    for (const bool dcc : {true, false}) {
        for (const bool plainFirst : {true, false}) {
            Scene scene(device);
            const std::string name = dcc ? "a DCC target" : "a CMASK target";
            const auto compressed = dcc ? scene.Compressed(4u * Tile, 40u * Tile) : scene.FastCleared(4u * Tile, 40u * Tile, Blue);
            const auto plain = scene.Plain(0);
            if (dcc) scene.FillKeys(compressed, 0x00u);
            else scene.FillCmask(compressed, 0x00u);
            scene.Draw({{compressed, Red}});
            const auto draw = [&] {
                if (plainFirst) scene.Draw({{plain, Green}, {compressed, Blue}});
                else scene.Draw({{compressed, Blue}, {plain, Green}});
            };
            scene.ExpectKept(compressed, Red, dcc ? 0u : Blue, draw, "drawing " + name + (plainFirst ? " after" : " before") + " a plain target over it");
        }
    }
    Scene scene(device);
    const auto compressed = scene.Compressed(4u * Tile, 40u * Tile);
    scene.FillKeys(compressed, 0x00u);
    const auto apart = scene.Plain(24u * Tile);
    const auto before = scene.GuestSamples(apart);
    scene.Draw({{compressed, Red}, {apart, Green}});
    scene.ExpectCleared(compressed, Red, 0u, "the DCC target of a draw to two targets");
    scene.ExpectDrawn(apart, Green, before, "the plain target of a draw to two targets");
}

void MetadataUnderTargetOfOneDraw(AgcDriver::VulkanDevice& device) {
    const auto refusal = [](const std::function<void()>& use) {
        try {
            use();
        } catch (const std::runtime_error& error) {
            return std::string(error.what());
        }
        return std::string();
    };
    const std::string written = "writes to a resident multisampled DCC target";
    for (const bool ownerFirst : {false, true}) {
        Scene scene(device);
        const auto owner = scene.Compressed(0, 40u * Tile);
        const auto next = scene.Compressed(20u * Tile, 3u * Tile);
        scene.FillKeys(owner, 0x00u);
        scene.Draw({{owner, Red}});
        scene.FillKeys(next, 0xc0u);
        const auto draw = [&] {
            if (ownerFirst) scene.Draw({{owner, Blue}, {next, Green}});
            else scene.Draw({{next, Green}, {owner, Blue}});
        };
        const auto what = std::string("drawing a DCC target ") + (ownerFirst ? "after" : "before") + " the target over its refilled keys";
        if (ownerFirst) Require(refusal(draw).find(written) != std::string::npos, what + " was accepted");
        else scene.ExpectRefused(draw, what);
        Require(refusal([&] { static_cast<void>(scene.Held(owner)); }).find(written) != std::string::npos, what + " was refused but dropped the target whose samples it would lose");
    }
}

struct NotTested {
    const char* reason;
};

void RepeatedFrames(AgcDriver::VulkanDevice& device) {
    Scene scene(device);
    const auto first = scene.Compressed(0, 18u * Tile);
    const auto last = scene.Plain(16u * Tile);
    const auto middle = scene.Compressed(20u * Tile, 36u * Tile);
    const auto early = scene.Compressed(22u * Tile, 40u * Tile);
    for (unsigned frame = 0; frame < 4; ++frame) {
        const auto name = " of frame " + std::to_string(frame);
        scene.FillKeys(first, 0x00u);
        if (!scene.Watched()) throw NotTested{"host imports are compared, not watched"};
        scene.FillKeys(early, 0x40u);
        scene.Draw({{early, Red}, {first, Green}});
        scene.ExpectCleared(first, Green, 0u, "the first target" + name);
        scene.ExpectCleared(early, Red, 0xff000000u, "the early target" + name);
        scene.FillKeys(middle, 0xc0u);
        scene.Draw({{middle, Blue}});
        scene.ExpectCleared(middle, Blue, 0xffffffffu, "the middle target" + name);
        Require(!scene.Resident(early) || frame != 0, "the middle target kept the early target over its keys" + name);
        const auto before = scene.GuestSamples(last);
        scene.Draw({{last, Red}});
        scene.ExpectDrawn(last, Red, before, "the last target" + name);
    }
}

constexpr std::array<std::pair<const char*, void (*)(AgcDriver::VulkanDevice&)>, 13> Cases{{
    {"refilled metadata of a new target over another target", MetadataOverOwner},
    {"metadata of a new target under newer samples", MetadataUnderNewerSamples},
    {"refilled metadata of a resident target under another target", RefilledOverOwner},
    {"refilled metadata of a target bound outside of a draw", RefilledOutsideOfDraw},
    {"metadata of a recreated target under another target", RecreatedOverOwner},
    {"plain target over a compressed target", PlainOverCompressed},
    {"plain target over a plain target", PlainOverPlain},
    {"plain target over two compressed targets, one at its base", PlainOverSeveral},
    {"plain target at the base of a compressed target", PlainAtTheSameBase},
    {"resolve of a plain target over a compressed target", ResolvedOverCompressed},
    {"compressed and plain target of one draw", TargetsOfOneDraw},
    {"metadata under another target of one draw", MetadataUnderTargetOfOneDraw},
    {"targets that reuse each other every frame", RepeatedFrames},
}};

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device);
        if ((context.limits.framebufferColorSampleCounts & VK_SAMPLE_COUNT_4_BIT) == 0) {
            std::puts("skipped, the device does not render color at 4 samples");
            return VulkanTestSkipped;
        }
        if (!AgcDriver::GuestMemory::WriteWatched()) {
            std::puts("skipped, guest memory is not write-watched");
            return VulkanTestSkipped;
        }
        unsigned failed = 0;
        unsigned notTested = 0;
        for (const auto& [name, run] : Cases) {
            try {
                run(*device);
            } catch (const NotTested& skip) {
                std::printf("%s: not tested, %s\n", name, skip.reason);
                ++notTested;
            } catch (const std::exception& error) {
                std::fprintf(stderr, "%s failed: %s\n", name, error.what());
                ++failed;
            }
        }
        std::printf("multisampled color targets over memory of other targets: %zu of %zu cases passed, %u not tested\n", Cases.size() - failed - notTested, Cases.size(), notTested);
        return failed == 0 ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
