#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestTextureResource.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "DepthFastClearHarness.hpp"
#include "VulkanDeviceContext.hpp"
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
#include <atomic>
#include <chrono>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <semaphore>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

namespace Memory = AgcDriver::GuestMemory;
using AgcDriver::Graphics::TextureTileMode;
using DepthFastClearHarness::Draw;
using DepthFastClearHarness::Require;
using DepthFastClearHarness::Surface;

constexpr std::size_t Block = 65536;
constexpr VkExtent2D Whole{256, 256}, Shorter{256, 255}, Half{256, 128};
constexpr std::size_t Texels = 256u * 256u;
constexpr std::uint32_t RowTexels = 32;
constexpr std::size_t StoredTexel = 5000;
constexpr std::uint16_t Start = 3, FirstStore = 200;
alignas(256) constexpr std::array<std::uint32_t, 11> StoreOne{0x7e02020du, 0x7e04020cu, 0x7e0602f2u, 0xf0201108u, 0x00010300u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 11> StoreFour{0x7e02020du, 0x7e04020cu, 0x7e060284u, 0xf0201108u, 0x00010300u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u};

void* AllocateWatched(std::size_t bytes) {
#ifdef _WIN32
    void* block = GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block);
    GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
    void* raw = mmap(nullptr, bytes + Block, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(raw != MAP_FAILED, "cannot map a plane");
    void* block = reinterpret_cast<void*>((reinterpret_cast<std::uintptr_t>(raw) + Block - 1) & ~static_cast<std::uintptr_t>(Block - 1));
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
#endif
    GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    return block;
}

class QueuedRead {
public:
    QueuedRead(std::uint64_t address, std::size_t bytes, std::atomic<bool>& endedEarly) {
        Queue().Enqueue([this, &endedEarly] {
            running.release();
            if (!finish.try_acquire_for(std::chrono::seconds(30))) endedEarly = true;
        }, {});
        running.acquire();
        Queue().Enqueue([] {}, {}, 0, {}, {{address, address + bytes}});
    }
    ~QueuedRead() {
        finish.release();
        while (Queue().Outstanding() != 0u) std::this_thread::yield();
    }
    QueuedRead(const QueuedRead&) = delete;
    QueuedRead& operator=(const QueuedRead&) = delete;

private:
    static AgcDriver::DriverDetail::DrawPipeline& Queue() { return AgcDriver::DriverDetail::DrawPipeline::Queue0(); }
    std::binary_semaphore running{0}, finish{0};
};

struct Plane {
    std::byte* memory = nullptr;
    bool stencil = false;
    bool unorm16 = false;
    std::size_t Bytes() const { return Texels * (stencil ? 1u : unorm16 ? 2u : 4u); }
    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(memory); }
    static std::uint16_t Unorm(std::uint32_t value) { return static_cast<std::uint16_t>((value * 65535u + 128u) / 256u); }
    void Set(std::size_t texel, std::uint16_t value) const {
        const auto depth = static_cast<float>(value) / 256.0f;
        if (stencil) reinterpret_cast<volatile std::uint8_t*>(memory)[texel] = static_cast<std::uint8_t>(value);
        else if (unorm16) reinterpret_cast<volatile std::uint16_t*>(memory)[texel] = Unorm(value);
        else reinterpret_cast<volatile float*>(memory)[texel] = depth;
    }
    std::uint16_t Get(std::size_t texel) const {
        if (stencil) return std::to_integer<std::uint8_t>(memory[texel]);
        if (unorm16) {
            std::uint16_t held;
            std::memcpy(&held, memory + texel * 2u, 2u);
            const auto value = static_cast<std::uint32_t>((held * 256u + 32767u) / 65535u);
            return Unorm(value) == held ? static_cast<std::uint16_t>(value) : std::uint16_t{999};
        }
        float depth;
        std::memcpy(&depth, memory + texel * 4u, 4u);
        const auto scaled = depth * 256.0f;
        return scaled >= 0.0f && scaled <= 256.0f && scaled == static_cast<float>(static_cast<int>(scaled)) ? static_cast<std::uint16_t>(scaled) : std::uint16_t{999};
    }
};

constexpr std::array<std::string_view, 72> DepthOrders{
    "D0", "D1", "D2", "D3", "B0D0", "B0D1", "B0D2", "B0D3", "B0D4", "B3D0", "B3D1", "B3D2", "B3D3", "CD0", "CD1", "CD2", "CD3", "D0B0", "D0B3", "D0B4", "D0D0", "D0D1", "D0D2", "D0D3",
    "D0D4", "D0F", "D0S", "D1B0", "D1B3", "D1D0", "D1D1", "D1D2", "D1D3", "D1F", "D1S", "D2B0", "D2B3", "D2B4", "D2D0", "D2D1", "D2D2", "D2D3", "D2D4", "D2F", "D2S", "D3B0", "D3B3",
    "D3B4", "D3D0", "D3D1", "D3D2", "D3D3", "D3D4", "D3F", "D3S", "D4B0", "D4B2", "D4B3", "D4B4", "D4D0", "D4D2", "D4D3", "D4D4", "FD0", "FD1", "FD2", "FD3", "SD0", "SD1", "SD2", "SD3",
    "S(D2S)S",
};

constexpr std::array<std::string_view, 60> StencilOrders{
    "D0", "D1", "D2", "D3", "B0D0", "B0D1", "B0D3", "B3D0", "B3D1", "B3D3", "CD0", "CD1", "CD2", "CD3", "D0B0", "D0B3", "D0D0", "D0D1", "D0D2", "D0D3", "D0D4", "D0F", "D0S", "D1B0",
    "D1B3", "D1D0", "D1D1", "D1D2", "D1D3", "D1F", "D1S", "D2D0", "D2D1", "D2D2", "D2D3", "D2D4", "D2F", "D3B0", "D3B3", "D3D0", "D3D1", "D3D2", "D3D3", "D3D4", "D3F", "D3S", "D4B4",
    "D4D0", "D4D2", "D4D3", "D4D4", "FD0", "FD1", "FD2", "FD3", "SD0", "SD1", "SD2", "SD3", "S(D2S)S",
};

constexpr std::array<std::string_view, 14> StencilOrdersWrongWithHostImports{"D0D2", "D0D4", "D1D2", "D2D0", "D2D1", "D2D3", "D2D4", "D3D2", "D3D4", "D4D0", "D4D2", "D4D3", "SD2", "S(D2S)S"};

std::string Spelled(std::string_view events) {
    static const std::map<std::string_view, std::string_view> names{
        {"D0", "draw"}, {"D1", "draw with another second plane"}, {"D2", "draw of 255 rows"}, {"D3", "draw through another slice or tile mode"}, {"D4", "draw of 128 rows"},
        {"B0", "test"}, {"B2", "test of 255 rows"}, {"B3", "test through another slice or tile mode"}, {"B4", "test of 128 rows"}, {"S", "shader store of a row"}, {"C", "CPU store of a texel"},
        {"F", "flush of storage images"}, {"(", "queued read begins"}, {")", "queued read ends"}};
    std::string text;
    for (std::size_t at = 0; at < events.size();) {
        const std::size_t length = events[at] == 'D' || events[at] == 'B' ? 2 : 1;
        text += (text.empty() ? "" : ", ") + std::string(names.at(events.substr(at, length)));
        at += length;
    }
    return text;
}

class Runner {
public:
    Runner(AgcDriver::VulkanDevice& target, bool stencilPlane, char layoutKind) : device(target), shaders(DepthFastClearHarness::Compile(target)), reader(shaders), stencil(stencilPlane), layout(layoutKind) {
        elsewhere = {reinterpret_cast<std::uintptr_t>(AllocateWatched(Block)), 0, 0, false, VK_FORMAT_D32_SFLOAT, 0, 0, Swizzle};
        const auto fresh = [&](const auto& event) {
            begin();
            event();
            read();
            std::vector<std::size_t> changed;
            for (std::size_t texel = 0; texel < Texels; ++texel) if (plane.Get(texel) != Start) changed.push_back(texel);
            return changed;
        };
        row = fresh([&] { storeRow(); });
        shorter = fresh([&] { draw(2, 10u, true); });
        Require(row.size() == RowTexels && shorter.size() == 255u * 256u, "the texels of a stored row and of the shorter surface are not where they belong: " + std::to_string(row.size()) + " " + std::to_string(shorter.size()));
        inShorter.assign(Texels, false);
        for (const auto texel : shorter) inShorter[texel] = true;
        const auto half = fresh([&] { draw(4, 10u, true); });
        Require(half.size() == 128u * 256u, "the texels of the half surface are not where they belong: " + std::to_string(half.size()));
        inHalf.assign(Texels, false);
        for (const auto texel : half) inHalf[texel] = true;
    }

    std::string Run(std::string_view order) {
        begin();
        std::vector<std::uint16_t> model(Texels, Start);
        std::atomic<bool> endedEarly{false};
        std::unique_ptr<const QueuedRead> held;
        std::size_t last = 0;
        std::uint16_t value = 10, stored = FirstStore;
        for (std::size_t at = 0; at < order.size(); ++at) {
            const char event = order[at];
            const auto index = event == 'D' || event == 'B' ? static_cast<std::size_t>(order.at(++at) - '0') : 0u;
            if (event == '(') held = std::make_unique<const QueuedRead>(plane.Address(), plane.Bytes(), endedEarly);
            if (event == ')') held.reset();
            if (event == 'D') {
                draw(last = index, ++value, true);
                for (std::size_t texel = 0; texel < Texels; ++texel) if (covers(index, texel)) model[texel] = value;
            }
            if (event == 'B') draw(index, 251u, false);
            if (event == 'S') {
                storeRow();
                for (const auto texel : row) model[texel] = stencil ? 4u : 256u;
            }
            if (event == 'C') {
                plane.Set(StoredTexel, ++stored);
                Memory::BumpCollectEpoch();
                model[StoredTexel] = stored;
            }
            if (event == 'F') static_cast<void>(AgcDriver::Graphics::StorageTexture::FlushPending(plane.Address(), plane.Bytes()));
        }
        held.reset();
        std::string wrong = endedEarly ? ", the queued read did not last until its end" : "";
        std::map<std::uint16_t, std::size_t> want;
        for (std::size_t texel = 0; texel < Texels; ++texel) if (covers(last, texel)) ++want[model[texel]];
        for (const auto& [content, texels] : want) {
            const auto samples = draw(last, content, false);
            if (samples != texels) wrong += ", " + std::to_string(samples) + " of " + std::to_string(texels) + " samples of value " + std::to_string(content) + " pass";
        }
        read();
        std::map<std::pair<std::uint16_t, std::uint16_t>, std::size_t> bad;
        for (std::size_t texel = 0; texel < Texels; ++texel) {
            if (const auto found = plane.Get(texel); found != model[texel]) ++bad[{model[texel], found}];
        }
        for (const auto& [pair, count] : bad) wrong += ", " + std::to_string(count) + " texels in memory hold " + std::to_string(pair.second) + " for " + std::to_string(pair.first);
        return wrong;
    }

private:
    bool covers(std::size_t index, std::size_t texel) const { return index == 2u ? inShorter[texel] : index != 4u || inHalf[texel]; }

    void begin() {
        plane = {static_cast<std::byte*>(AllocateWatched(Texels * 4u)), stencil, layout == 'u'};
        for (std::size_t texel = 0; texel < Texels; ++texel) plane.Set(texel, Start);
        for (std::size_t index = 0; index < surfaces.size(); ++index) {
            const auto own = reinterpret_cast<std::uintptr_t>(AllocateWatched(Texels * 4u));
            auto& surface = surfaces[index];
            surface = {stencil ? own : plane.Address(), stencil ? plane.Address() : own, 0, false, VK_FORMAT_D32_SFLOAT_S8_UINT, 0, 0, Swizzle};
            if (layout == 'n' || layout == 'u') surface = {plane.Address(), 0, 0, false, layout == 'u' ? VK_FORMAT_D16_UNORM : VK_FORMAT_D32_SFLOAT, 0, 0, Swizzle};
            if (layout == 'g') surface.gcnTileMode = index == 3u ? TextureTileMode::kGcnDepth2D256 : TextureTileMode::kGcnDepth2D64;
            else surface.slice = index == 3u ? 2u : layout == 'n' || layout == 'u' ? 0u : static_cast<std::uint32_t>(layout - '0');
        }
        Memory::BumpCollectEpoch();
    }

    std::uint32_t draw(std::size_t index, std::uint16_t value, bool writes) {
        alignas(256) static std::array<std::byte, Texels * 4u> pixels{};
        const auto compare = writes ? VK_COMPARE_OP_ALWAYS : VK_COMPARE_OP_EQUAL;
        DepthFastClearHarness::DrawOptions options{.depthTest = !stencil, .depthWrite = !stencil && writes, .depthCompare = compare, .stencilTest = stencil};
        if (stencil) options.stencil = {VK_STENCIL_OP_KEEP, writes ? VK_STENCIL_OP_REPLACE : VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, compare, 0xffu, writes ? 0xffu : 0u, value};
        else options.minDepth = options.maxDepth = static_cast<float>(value) / 256.0f;
        const auto extent = index == 2u ? Shorter : index == 4u ? Half : Whole;
        return Draw(device, shaders, surfaces[index], options, extent, std::span(pixels).first(static_cast<std::size_t>(extent.width) * extent.height * 4u));
    }

    void storeRow() {
        const auto& code = stencil ? StoreFour : StoreOne;
        const auto address = plane.Address();
        std::vector<std::uint32_t> userData(16, 0u);
        const std::array<std::uint32_t, 8> texture{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | ((stencil ? 5u : layout == 'u' ? 7u : 22u) << 20u) | ((255u & 3u) << 30u), (255u >> 2u) | (255u << 14u), 0xfacu | (Swizzle << 20u) | (9u << 28u), 0u, 0u, 0u, 0u};
        std::copy(texture.begin(), texture.end(), userData.begin() + 4);
        const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(std::span(code))}}};
        const ShaderRecompiler::ShaderComputeStageInfo compute{{RowTexels, 1, 1}, 0, {false, false, false}, false, 1};
        ShaderRecompiler::RecompileRequest request{{ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}}, {32, 0, userData, compute, std::nullopt, std::nullopt, memory}, device.Target(), {0, 0, 0, 128}};
        request.useCache = false;
        device.Dispatch(ShaderRecompiler::Recompile(request), 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device.WaitIdle();
    }

    void read() {
        std::vector<std::uint32_t> userData(4, 0u);
        const auto buffer = DepthFastClearHarness::BufferDescriptor(plane.memory, 16u, static_cast<std::uint32_t>(plane.Bytes() / 16u));
        std::copy(buffer.begin(), buffer.end(), userData.begin());
        const auto& code = DepthFastClearHarness::VertexCode;
        const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(std::span(code))}}};
        ShaderRecompiler::RecompileRequest request{{ShaderRecompiler::ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}}, {32, 0, userData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, memory}, device.Target(), {0, 0, 0, 64}};
        request.useCache = false;
        reader.vertex = ShaderRecompiler::Recompile(request);
        Draw(device, reader, elsewhere, {.depthTest = false});
    }

    static constexpr std::uint32_t Swizzle = AgcDriver::Graphics::XorSwizzleMode(TextureTileMode::kZ64KBX);
    AgcDriver::VulkanDevice& device;
    DepthFastClearHarness::Shaders shaders, reader;
    Surface elsewhere{};
    bool stencil;
    char layout;
    Plane plane;
    std::array<Surface, 5> surfaces{};
    std::vector<std::size_t> row, shorter;
    std::vector<bool> inShorter, inHalf;
};

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        const bool imports = AgcDriver::VulkanDeviceTestAccess::ContextOf(*device).hostImportAlignment != 0u;
        std::string failures;
        for (const std::string_view plane : {"d0", "d1", "dg", "dn", "du", "s0", "s1"}) {
            Runner runner(*device, plane[0] == 's', plane[1]);
            for (const auto order : plane[0] == 's' ? std::span<const std::string_view>(StencilOrders) : std::span<const std::string_view>(DepthOrders)) {
                if (imports && plane[0] == 's' && std::ranges::find(StencilOrdersWrongWithHostImports, order) != StencilOrdersWrongWithHostImports.end()) continue;
                if (const auto wrong = runner.Run(order); !wrong.empty()) failures += "\n  " + std::string(plane) + ' ' + std::string(order) + " (" + Spelled(order) + ")" + wrong;
            }
        }
        Require(failures.empty(), "orders of events on a depth or stencil plane lose a draw or a store:" + failures);
        std::cout << "Depth plane order tests passed" << std::endl;
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
}
