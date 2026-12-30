#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Recipe.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BdaResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/EpochProofCounters.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "Recompiler.hpp"
#include "HostImportWatch.hpp"
#include "VulkanTestDevice.hpp"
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
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iostream>
#include <memory>
#include <mutex>
#include <new>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::ColorTargetLayout;
using AgcDriver::Graphics::ColorTileMode;
using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 64;
constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t VertexCodeOffset = 0;
constexpr std::size_t PixelCodeOffset = 256;
constexpr std::size_t IndirectCodeOffset = 512;
constexpr std::size_t PointerSlots = 1024;
constexpr std::size_t MovedVerticesOffset = 32768;
constexpr std::size_t RingSlotBytes = 256;
constexpr std::size_t RingSlots = 8;
constexpr std::uint32_t PinWaitMs = 4000;

constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000u, 0x80000005u, 0xbf8c3f70u, 0xf80008cfu, 0x03020100u, 0xbf810000u,
};

constexpr std::array<std::uint32_t, 7> PixelCode{
    0x7e000280u,
    0xdc308000u, 0x01000000u,
    0xbf8c3f70u,
    0xf800180fu, 0x01010101u,
    0xbf810000u,
};

constexpr std::array<std::uint32_t, 10> IndirectPixelCode{
    0x7e000280u,
    0xdc348000u, 0x02000000u,
    0xbf8c3f70u,
    0xdc308000u, 0x017d0002u,
    0xbf8c3f70u,
    0xf800180fu, 0x01010101u,
    0xbf810000u,
};

constexpr std::array<std::uint32_t, 12> StoringPixelCode{
    0x7e000280u,
    0xdc308000u, 0x01000000u,
    0xbf8c3f70u,
    0xdc708008u, 0x00000100u,
    0xbf8c3f70u,
    0xf800180fu, 0x01010101u,
    0xbf810000u,
    0xbf810000u,
    0xbf810000u,
};

constexpr std::array<std::uint32_t, 17> SampledPixelCode{
    0xbe94047eu, 0xbefe0a7eu,
    0x100000ffu, 0x3c800000u,
    0x100202ffu, 0x3c800000u,
    0xf0800f08u, 0x00610200u,
    0x7e0c0280u,
    0xdc308000u, 0x07000006u,
    0xbf8c3f70u,
    0x87fe147eu,
    0x100e0f02u,
    0xf800180fu, 0x07070707u,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 13> TriangleStoreCode{
    0x7e1002ffu, 0x40400000u,
    0x7d840081u, 0x020810f3u,
    0x7d840082u, 0x020a10f3u,
    0x7e0c02f0u, 0x7e0e02f2u,
    0x7e3c0300u, 0x7e3e0280u,
    0xf0201f08u, 0x0000041eu,
    0xbf810000u,
};

constexpr std::size_t StoringCodeOffset = 768;
constexpr std::size_t SampledCodeOffset = 1024;
constexpr std::size_t MultisampleTargetOffset = 32768;
constexpr std::uint32_t TexelSide = 64;
constexpr std::uint32_t Format8888Unorm = 56;
constexpr std::uint32_t Format32x4Float = 77;
constexpr std::uint32_t Type2D = 9;

alignas(16) constexpr std::array<std::uint32_t, 4> OutsideWords{0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u};

constexpr std::array<std::array<float, 4>, 3> Triangle{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}
}};

const ColorTargetLayout TargetLayout(Width, Height, ColorTileMode::RenderTarget, 4);

std::uint64_t AddressOf(const void* data) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
}

std::array<std::uint32_t, 12> SampledResources(std::uint64_t texels) {
    return {
        static_cast<std::uint32_t>(texels >> 8u),
        static_cast<std::uint32_t>((texels >> 40u) & 0xffu) | (Format8888Unorm << 20u) | (((TexelSide - 1u) & 3u) << 30u),
        ((TexelSide - 1u) >> 2u) | ((TexelSide - 1u) << 14u),
        0xfacu | (Type2D << 28u),
        0u, 0u, 0u, 0u,
        0u, 0xfffu << 12u, 1u << 26u, 0u,
    };
}

class Pages {
public:
    explicit Pages(std::size_t bytes) : bytes(bytes) {
#ifdef _WIN32
        if (watched) {
            data = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, BlockBytes));
            if (data != nullptr) GuestArena::GuestArenaCommit_nid_postfix(data, bytes, PAGE_READWRITE, bytes);
        } else {
            data = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        }
#else
        if (watched) {
            void* mapped = mmap(nullptr, bytes + BlockBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            Require(mapped != MAP_FAILED, "address draw space reuse: cannot map guest pages");
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + BlockBytes - 1) & ~(static_cast<std::uintptr_t>(BlockBytes) - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + bytes != begin + bytes + BlockBytes) munmap(reinterpret_cast<void*>(aligned + bytes), begin + BlockBytes - aligned);
            data = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(data, bytes);
        } else {
            data = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, bytes));
        }
#endif
        Require(data != nullptr, "address draw space reuse: cannot allocate guest pages");
        std::memset(data, 0, bytes);
    }

    ~Pages() {
        AgcDriver::Graphics::StorageTexture::FlushPending(Address(), bytes, nullptr, "test release");
        if (registered) GuestAllocations::Mutation().Remove(data);
#ifdef _WIN32
        if (watched) {
            GuestArena::GuestArenaReset_nid_postfix(data, bytes);
            GuestArena::GuestArenaRelease_nid_postfix(data, bytes);
        } else {
            VirtualFree(data, 0, MEM_RELEASE);
        }
#else
        if (watched) {
            munmap(data, bytes);
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(data, bytes);
        } else {
            std::free(data);
        }
#endif
    }

    Pages(const Pages&) = delete;
    Pages& operator=(const Pages&) = delete;

    void Register(bool writable) {
        Register(writable, bytes);
    }

    void Register(bool writable, std::size_t length) {
        GuestAllocations::Mutation().Add(data, length, true, writable, true);
        registered = true;
    }

    void Unregister() {
        GuestAllocations::Mutation().Remove(data);
        registered = false;
    }

    std::uint64_t Address(std::size_t offset = 0) const { return AddressOf(data + offset); }
    std::uint8_t* Data() { return data; }

private:
    std::size_t bytes;
    bool watched = AgcDriver::GuestMemory::WriteWatched();
    std::uint8_t* data = nullptr;
    bool registered = false;
};

class StderrCapture {
public:
    StderrCapture() {
        std::fflush(stderr);
        file = std::tmpfile();
        Require(file != nullptr, "cannot open a temporary file for stderr");
#ifdef _WIN32
        saved = _dup(_fileno(stderr));
        _dup2(_fileno(file), _fileno(stderr));
#else
        saved = dup(fileno(stderr));
        dup2(fileno(file), fileno(stderr));
#endif
    }

    std::string Finish() {
        std::fflush(stderr);
#ifdef _WIN32
        _dup2(saved, _fileno(stderr));
        _close(saved);
#else
        dup2(saved, fileno(stderr));
        close(saved);
#endif
        std::rewind(file);
        std::string text;
        char buffer[4096];
        for (std::size_t read = 0; (read = std::fread(buffer, 1, sizeof(buffer), file)) != 0;) text.append(buffer, read);
        std::fclose(file);
        std::fwrite(text.data(), 1, text.size(), stderr);
        return text;
    }

private:
    std::FILE* file = nullptr;
    int saved = -1;
};

class Unmapped {
public:
    Unmapped() {
#ifdef _WIN32
        data = VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE, PAGE_NOACCESS);
#else
        data = mmap(nullptr, BlockBytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (data == MAP_FAILED) data = nullptr;
#endif
        Require(data != nullptr, "address draw space reuse: cannot reserve an inaccessible range");
    }

    ~Unmapped() {
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, BlockBytes);
#endif
    }

    Unmapped(const Unmapped&) = delete;
    Unmapped& operator=(const Unmapped&) = delete;

    std::uint64_t Address(std::size_t offset) const { return AddressOf(static_cast<const std::uint8_t*>(data) + offset); }

private:
    void* data = nullptr;
};

std::size_t Occurrences(const std::string& text, const std::string& what) {
    std::size_t count = 0;
    for (auto at = text.find(what); at != std::string::npos; at = text.find(what, at + what.size())) ++count;
    return count;
}

std::string FaultAt(std::uint64_t address) {
    char text[64];
    std::snprintf(text, sizeof(text), "address=0x%llx ", static_cast<unsigned long long>(address));
    return text;
}

class Outcomes {
public:
    std::uint64_t operator[](AgcDriver::Graphics::AddressDrawReuse outcome) const {
        return AgcDriver::Graphics::AddressDrawReuseCounters()[static_cast<std::size_t>(outcome)] - before[static_cast<std::size_t>(outcome)];
    }

    std::uint64_t Total() const {
        const auto now = AgcDriver::Graphics::AddressDrawReuseCounters();
        std::uint64_t total = 0;
        for (std::size_t index = 0; index < now.size(); ++index) total += now[index] - before[index];
        return total;
    }

    std::string Text() const {
        const auto now = AgcDriver::Graphics::AddressDrawReuseCounters();
        std::string text;
        for (std::size_t index = 0; index < now.size(); ++index) {
            if (now[index] == before[index]) continue;
            text += (text.empty() ? "" : ", ") + std::string(AgcDriver::Graphics::AddressDrawReuseName(static_cast<AgcDriver::Graphics::AddressDrawReuse>(index))) + " " + std::to_string(now[index] - before[index]);
        }
        return text.empty() ? "nothing" : text;
    }

private:
    AgcDriver::Graphics::AddressDrawReuseCounts before = AgcDriver::Graphics::AddressDrawReuseCounters();
};

bool Rebasing() {
    return std::getenv("APS5_NO_SPACE_REBASE") == nullptr;
}

bool Transitions() {
    return std::getenv("APS5_DRAW_TRANSITIONS") != nullptr;
}

std::uint64_t Builds() {
    const auto counters = AgcDriver::Graphics::BdaResources::TableCacheCounters();
    return counters.hits + counters.misses - AgcDriver::Graphics::AddressDrawReuseVerifications() - AgcDriver::Graphics::AddressDrawRebases();
}

float Level(std::uint8_t value) {
    return static_cast<float>(value) / 255.0f;
}

struct Scene {
    AgcDriver::VulkanDevice& device;
    Pages pixels{TargetLayout.Bytes()};
    Pages vertices{BlockBytes};
    Pages code{BlockBytes};
    Pages constants{BlockBytes};
    Pages spare{BlockBytes};
    Pages ring{BlockBytes};
    bool cachedVertex = false;
    std::deque<ShaderRecompiler::RecompileResult> vertexResults;
    std::uint32_t vertexPush = 0;
    std::deque<ShaderRecompiler::RecompileResult> pixelResults;
    std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{};
    std::vector<AgcDriver::Graphics::GuestMemorySnapshot> snapshots;
    AgcDriver::Graphics::State state{};

    explicit Scene(AgcDriver::VulkanDevice& device) : device(device) {
        pixels.Register(true);
        std::memcpy(vertices.Data(), Triangle.data(), sizeof(Triangle));
        std::memcpy(vertices.Data() + MovedVerticesOffset, Triangle.data(), sizeof(Triangle));
        vertices.Register(false);
        std::memcpy(code.Data() + VertexCodeOffset, VertexCode.data(), sizeof(VertexCode));
        std::memcpy(code.Data() + PixelCodeOffset, PixelCode.data(), sizeof(PixelCode));
        std::memcpy(code.Data() + IndirectCodeOffset, IndirectPixelCode.data(), sizeof(IndirectPixelCode));
        std::memcpy(code.Data() + StoringCodeOffset, StoringPixelCode.data(), sizeof(StoringPixelCode));
        std::memcpy(code.Data() + SampledCodeOffset, SampledPixelCode.data(), sizeof(SampledPixelCode));
        code.Register(false);
        constants.Register(true);
        spare.Register(true);
        ring.Register(true);
        Fetch(0);
        state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 64u, 64u, std::nullopt, std::nullopt};
        state.color = {pixels.Address(), {Width, Height}, VK_FORMAT_R8G8B8A8_UNORM, TargetLayout.Bytes(), 0xe4u, ColorTileMode::RenderTarget};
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
        Point(constants.Address());
    }

    void Fetch(std::size_t offset) {
        Fetch(vertices, offset);
    }

    void Fetch(Pages& source, std::size_t offset) {
        const auto address = source.Address(offset);
        const std::vector<std::uint32_t> userData{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (16u << 16u), static_cast<std::uint32_t>((BlockBytes - offset) / 16u), 0x01016facu};
        const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{code.Address(VertexCodeOffset), std::as_bytes(std::span(VertexCode))}}};
        ShaderRecompiler::RecompileRequest vertex{
            {ShaderStage::Vertex, code.Address(VertexCodeOffset), VertexCode, 0, {}},
            {64, 0, userData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
            device.Target(),
            {0, 0, 0, 64}
        };
        vertex.useCache = cachedVertex;
        vertexResults.push_back(ShaderRecompiler::Recompile(vertex));
        if (vertexResults.size() > 8) vertexResults.pop_front();
        vertexPush = static_cast<std::uint32_t>(vertexResults.back().pushConstants.size());
        shaders[0] = {ShaderStage::Vertex, &vertexResults.back(), 0};
    }

    void Point(std::uint64_t slot, std::span<const std::uint32_t> program = PixelCode, std::size_t offset = PixelCodeOffset, std::span<const std::uint32_t> resources = {}) {
        const auto target = device.Target();
        ShaderRecompiler::ShaderPixelStageInfo pixel{};
        pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
        pixel.posX = true;
        pixel.posY = true;
        pixel.targetOutputMode[0] = 9;
        pixel.targetExportMapping.fill(0xe4u);
        std::vector<std::uint32_t> userData{static_cast<std::uint32_t>(slot), static_cast<std::uint32_t>(slot >> 32u), 0u, 0u};
        userData.insert(userData.end(), resources.begin(), resources.end());
        const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{code.Address(offset), std::as_bytes(program)}}};
        ShaderRecompiler::RecompileRequest fragment{
            {ShaderStage::Fragment, code.Address(offset), program, 0, {}},
            {64, 0, userData, std::nullopt, pixel, std::nullopt, pixelMemory},
            target,
            PixelPushLayout(vertexPush, target)
        };
        fragment.useCache = true;
        pixelResults.push_back(ShaderRecompiler::Recompile(fragment));
        if (pixelResults.size() > 8) pixelResults.pop_front();
        const auto& pixelResult = pixelResults.back();
        Require(std::any_of(pixelResult.bindings.begin(), pixelResult.bindings.end(), [](const auto& binding) { return binding.role == ShaderRecompiler::DescriptorRole::BdaPagetable; }), "address draw space reuse: the pixel shader does not read guest memory through the BDA table");
        shaders[1] = {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)};
        snapshots = {
            {code.Address(VertexCodeOffset), std::as_bytes(std::span(reinterpret_cast<const std::uint32_t*>(code.Data() + VertexCodeOffset), VertexCode.size()))},
            {code.Address(offset), std::as_bytes(std::span(reinterpret_cast<const std::uint32_t*>(code.Data() + offset), program.size()))},
        };
    }

    void PointThrough(std::size_t slot, std::uint64_t address) {
        std::memcpy(constants.Data() + slot, &address, sizeof(address));
        Point(constants.Address(slot), IndirectPixelCode, IndirectCodeOffset);
    }

    void Store(Pages& pages, std::size_t offset, std::uint8_t value) {
        const auto level = Level(value);
        std::memcpy(pages.Data() + offset, &level, sizeof(level));
    }

    void Draw(std::shared_ptr<const AgcDriver::DrawRecipe>* recipe = nullptr) {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangle.size()), 0, 1, 0, false};
        device.Draw(state, draw, shaders, snapshots, recipe);
    }

    void Wait() {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        device.WaitIdle();
    }

    std::uint8_t Color() {
        AgcDriver::Graphics::StorageTexture::FlushPending(pixels.Address(), TargetLayout.Bytes(), nullptr, "test read-back");
        Wait();
        std::vector<std::uint8_t> texels(TargetLayout.Bytes());
        AgcDriver::GuestMemory::Read(pixels.Address(), std::as_writable_bytes(std::span(texels)), 1);
        const auto first = texels[TargetLayout.Offset(0, 0)];
        for (std::uint32_t y = 0; y < Height; ++y) {
            for (std::uint32_t x = 0; x < Width; ++x) {
                const auto offset = TargetLayout.Offset(x, y);
                for (std::size_t channel = 0; channel < 4; ++channel) Require(texels[offset + channel] == first, "address draw space reuse: the full-screen draw left texels of different values");
            }
        }
        return first;
    }

    std::uint8_t DrawnColor() {
        Draw();
        return Color();
    }
};

void StoreTriangleImage(Scene& scene, std::uint64_t address) {
    constexpr std::uint32_t Texels = 4;
    const std::vector<std::uint32_t> userData{
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32x4Float << 20u) | (((Texels - 1u) & 3u) << 30u),
        (Texels - 1u) >> 2u, 0xfacu | (Type2D << 28u), 0u, 0u, 0u, 0u,
    };
    const auto code = AddressOf(TriangleStoreCode.data());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{code, std::as_bytes(std::span(TriangleStoreCode))}}};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, code, TriangleStoreCode, 0, {}},
        {32, 0, userData, ShaderRecompiler::ShaderComputeStageInfo{{Texels, 1, 1}, 0u, {true, false, false}, false, 1}, std::nullopt, std::nullopt, memory},
        scene.device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    scene.device.Dispatch(ShaderRecompiler::Recompile(request), 1, 1, 1, {}, code);
}

bool Imported(Scene& scene) {
    scene.Store(scene.constants, 0, 255);
    const auto color = scene.DrawnColor();
    if (AgcDriver::Graphics::HostImportLiveBytes() == 0) return false;
    Require(color == 255, "address draw space reuse: the first draw did not read the guest constant through the BDA table (" + std::to_string(color) + ")");
    return true;
}

void UnchangedInputs(Scene& scene) {
    scene.Store(scene.constants, 0, 200);
    Require(scene.DrawnColor() == 200, "address draw space reuse: the draw before the repeat did not read the guest constant");
    const auto before = Builds();
    const auto color = scene.DrawnColor();
    Require(color == 200, "address draw space reuse: the repeated draw read " + std::to_string(color) + " instead of the guest constant 200");
    Require(Builds() == before, "address draw space reuse: a read-only address-based draw repeated with unchanged inputs over an imported allocation built its resources again (" + std::to_string(Builds() - before) + " builds)");
}

void CpuWrite(Scene& scene) {
    scene.Store(scene.constants, 0, 120);
    Require(scene.DrawnColor() == 120, "address draw space reuse: the draw before the CPU write did not read the guest constant");
    scene.Store(scene.constants, 0, 40);
    const auto before = Builds();
    const auto color = scene.DrawnColor();
    Require(color == 40, "address draw space reuse: a draw after a CPU write into its constant read " + std::to_string(color) + " instead of the written 40");
    Require(Builds() == before, "address draw space reuse: a CPU write into memory the draw reads in place made it build its resources again (" + std::to_string(Builds() - before) + " builds)");
}

void IdleFree(Scene& scene) {
    scene.Store(scene.constants, 0, 90);
    Require(scene.DrawnColor() == 90, "address draw space reuse: the draw before the free did not read the guest constant");
    const auto before = Builds();
    Require(scene.DrawnColor() == 90 && Builds() == before, "address draw space reuse: the draw before the free was not served by the cached build");
    const auto start = std::chrono::steady_clock::now();
    try {
        scene.spare.Unregister();
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string("address draw space reuse: a free inside the address space of an idle cached build failed: ") + error.what());
    }
    const auto waited = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    Require(waited < PinWaitMs / 4.0, "address draw space reuse: a free inside the address space of an idle cached build waited " + std::to_string(waited) + " ms");
    const auto rebuilt = Builds();
    Require(scene.DrawnColor() == 90, "address draw space reuse: the draw after the free did not read the guest constant");
    Require(Builds() == rebuilt + 1, "address draw space reuse: the draw after a free inside its address space did not build its resources again");
    scene.spare.Register(true);
}

void MappedRead(Scene& scene) {
    using AgcDriver::Graphics::AddressDrawReuse;
    constexpr std::size_t Slot = PointerSlots + 512;
    scene.Store(scene.constants, 0, 70);
    scene.PointThrough(Slot, scene.constants.Address());
    Require(scene.DrawnColor() == 70 && scene.DrawnColor() == 70, "address draw space reuse: the draws through a pointer before the mapping did not read the guest constant");
    const auto plainSets = AgcDriver::Graphics::ShaderResources::DrawSetWrites();
    Require(scene.DrawnColor() == 70 && scene.DrawnColor() == 70, "address draw space reuse: the repeated draws through a pointer before the mapping did not read the guest constant");
    const auto plainHits = AgcDriver::Graphics::ShaderResources::DrawSetWrites() - plainSets;
    scene.Point(scene.constants.Address());
    Require(scene.DrawnColor() == 70 && scene.DrawnColor() == 70, "address draw space reuse: the direct draws before the mapping did not read the guest constant");
    Pages mapped{BlockBytes};
    scene.Store(mapped, 0, 130);
    mapped.Register(false);
    {
        const Outcomes outcomes;
        const auto built = Builds();
        Require(scene.DrawnColor() == 70, "address draw space reuse: the first draw after the mapping did not read the guest constant");
        Require(outcomes[AddressDrawReuse::SpaceChanged] == 1 && outcomes.Total() == 1 && Builds() == built + 1, "address draw space reuse: the first draw after an allocation was mapped counted " + outcomes.Text() + " and " + std::to_string(Builds() - built) + " builds, expected one refusal for a space change and a build of the new address space");
    }
    scene.PointThrough(Slot, mapped.Address());
    const Outcomes outcomes;
    const auto built = Builds();
    const auto rebased = AgcDriver::Graphics::AddressDrawRebases();
    const auto color = scene.DrawnColor();
    Require(color == 130, "address draw space reuse: a cached draw reading through a pointer into an allocation mapped after its build read " + std::to_string(color) + " instead of 130");
    if (Rebasing() && Transitions()) {
        Require(outcomes[AddressDrawReuse::Reused] == 1 && outcomes.Total() == 1 && Builds() == built + 1 && AgcDriver::Graphics::AddressDrawRebases() == rebased + 1, "address draw space reuse: with APS5_DRAW_TRANSITIONS a cached draw after another draw built the new address space counted " + outcomes.Text() + ", " + std::to_string(Builds() - built) + " builds and " + std::to_string(AgcDriver::Graphics::AddressDrawRebases() - rebased) + " rebases, expected one reuse rebased onto that space and a build for the draw's own descriptor sets");
    } else if (Rebasing()) {
        Require(outcomes[AddressDrawReuse::Reused] == 1 && outcomes.Total() == 1 && Builds() == built && AgcDriver::Graphics::AddressDrawRebases() == rebased + 1, "address draw space reuse: a cached draw after another draw built the new address space counted " + outcomes.Text() + ", " + std::to_string(Builds() - built) + " builds and " + std::to_string(AgcDriver::Graphics::AddressDrawRebases() - rebased) + " rebases, expected one reuse rebased onto that space");
    } else {
        Require(outcomes[AddressDrawReuse::SpaceChanged] == 1 && outcomes.Total() == 1 && Builds() == built + 1, "address draw space reuse: with APS5_NO_SPACE_REBASE a cached draw after another draw built the new address space counted " + outcomes.Text() + ", expected one refusal for a space change and a build");
    }
    {
        const auto sets = AgcDriver::Graphics::ShaderResources::DrawSetWrites();
        const auto built = Builds();
        Require(scene.DrawnColor() == 130 && scene.DrawnColor() == 130, "address draw space reuse: the repeated draws through the pointer into the mapped allocation did not read it");
        const auto hits = AgcDriver::Graphics::ShaderResources::DrawSetWrites() - sets;
        if (Rebasing() && Transitions()) Require(Builds() == built + 1, "address draw space reuse: with APS5_DRAW_TRANSITIONS two repeated draws after the rebased hit made " + std::to_string(Builds() - built) + " builds, expected one: the template whose own descriptor sets point at the replaced address table is dropped after its first rebuild, and the next draw builds it again");
        if (Rebasing() && !Transitions()) Require(Builds() == built && hits <= plainHits, "address draw space reuse: two repeated draws rebased onto the new address space wrote " + std::to_string(hits) + " draw descriptor sets and " + std::to_string(Builds() - built) + " builds, expected no build and no more than the " + std::to_string(plainHits) + " sets of two repeated draws before the mapping");
    }
    scene.Point(scene.constants.Address());
    Require(scene.DrawnColor() == 70, "address draw space reuse: the direct draw after the mapped reads did not read the guest constant");
    scene.Wait();
}

void ReplacedRead(Scene& scene) {
    using AgcDriver::Graphics::AddressDrawReuse;
    constexpr std::size_t Slot = PointerSlots + 512;
    scene.Store(scene.constants, 0, 150);
    scene.PointThrough(Slot, scene.constants.Address());
    Require(scene.DrawnColor() == 150 && scene.DrawnColor() == 150, "address draw space reuse: the draws through a pointer before the vertex allocation was replaced did not read the guest constant");
    scene.Point(scene.constants.Address());
    Require(scene.DrawnColor() == 150 && scene.DrawnColor() == 150, "address draw space reuse: the direct draws before the vertex allocation was replaced did not read the guest constant");
    scene.Wait();
    scene.vertices.Unregister();
    scene.vertices.Register(false);
    Require(scene.DrawnColor() == 150, "address draw space reuse: the first draw after its vertex allocation was replaced did not read the guest constant");
    scene.PointThrough(Slot, scene.constants.Address());
    const Outcomes outcomes;
    const auto built = Builds();
    const auto rebased = AgcDriver::Graphics::AddressDrawRebases();
    const auto color = scene.DrawnColor();
    Require(color == 150, "address draw space reuse: the cached draw after its vertex allocation was replaced read " + std::to_string(color) + " instead of 150");
    Require(outcomes[AddressDrawReuse::SpaceChanged] == 1 && outcomes.Total() == 1 && Builds() == built + 1 && AgcDriver::Graphics::AddressDrawRebases() == rebased, "address draw space reuse: a cached draw whose vertex allocation was removed and registered again counted " + outcomes.Text() + ", " + std::to_string(Builds() - built) + " builds and " + std::to_string(AgcDriver::Graphics::AddressDrawRebases() - rebased) + " rebases, expected one refusal for a space change and a build");
    scene.Point(scene.constants.Address());
    scene.Wait();
}

void NoRecipe(Scene& scene) {
    scene.Store(scene.constants, 0, 150);
    std::shared_ptr<const AgcDriver::DrawRecipe> recipe;
    scene.Draw(&recipe);
    Require(scene.Color() == 150, "address draw space reuse: the draw asked for a recipe did not read the guest constant");
    const auto before = Builds();
    scene.Draw(&recipe);
    Require(scene.Color() == 150 && Builds() == before, "address draw space reuse: the repeated draw asked for a recipe was not served by the cached build");
    Require(recipe == nullptr, "address draw space reuse: a draw recipe was made from a build whose reuse must retake its address space and check its snapshots");
}

void MovedVertices(Scene& scene) {
    scene.Store(scene.constants, 0, 180);
    Require(scene.DrawnColor() == 180, "address draw space reuse: the draw before the vertex buffer moved did not read the guest constant");
    scene.Fetch(MovedVerticesOffset);
    const auto color = scene.DrawnColor();
    Require(color == 180, "address draw space reuse: the draw after its vertex buffer moved read " + std::to_string(color) + " instead of 180");
    const auto start = std::chrono::steady_clock::now();
    try {
        scene.spare.Unregister();
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string("address draw space reuse: a free after a draw whose vertex buffer moved failed: ") + error.what());
    }
    const auto waited = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    Require(waited < PinWaitMs / 4.0, "address draw space reuse: a free after a draw whose vertex buffer moved waited " + std::to_string(waited) + " ms");
    scene.spare.Register(true);
    scene.Fetch(0);
    Require(scene.DrawnColor() == 180, "address draw space reuse: the draw after the vertex buffer moved back did not read the guest constant");
}

void FaultPerUse(Scene& scene) {
    const Unmapped unmapped;
    const auto good = scene.constants.Address();
    scene.Store(scene.constants, 0, 210);
    std::size_t slot = PointerSlots;
    scene.PointThrough(slot, good);
    Require(scene.DrawnColor() == 210, "address draw space reuse: the draw before the faulting uses did not read the guest constant through its pointer");
    const auto batch = [&](std::uint64_t first, std::uint64_t second) {
        const auto before = Builds();
        StderrCapture log;
        try {
            scene.PointThrough(slot += 16, first);
            scene.Draw();
            scene.PointThrough(slot += 16, second);
            scene.Draw();
            scene.Wait();
        } catch (...) {
            static_cast<void>(log.Finish());
            throw;
        }
        const auto text = log.Finish();
        Require(Builds() == before, "address draw space reuse: two draws of one build in a batch built their resources again");
        return text;
    };
    const auto once = [](const std::string& text, std::span<const std::uint64_t> faults, const char* what) {
        for (const auto address : faults) Require(Occurrences(text, FaultAt(address)) == 1, std::string("address draw space reuse: ") + what + ": the fault at " + FaultAt(address) + "was not reported once:\n" + text);
        Require(Occurrences(text, "BDA access failed") == faults.size(), std::string("address draw space reuse: ") + what + ": " + std::to_string(Occurrences(text, "BDA access failed")) + " faults were reported for " + std::to_string(faults.size()) + " faulting uses:\n" + text);
    };
    const std::array<std::uint64_t, 4> faults{unmapped.Address(0x100), unmapped.Address(0x200), unmapped.Address(0x300), unmapped.Address(0x400)};
    once(batch(faults[0], good), std::span(faults).subspan(0, 1), "a faulting use before a clean one");
    once(batch(good, faults[1]), std::span(faults).subspan(1, 1), "a clean use before a faulting one");
    once(batch(faults[2], faults[3]), std::span(faults).subspan(2, 2), "two faulting uses");
    once(batch(good, good), {}, "two clean uses after the faults");
    scene.PointThrough(slot += 16, good);
    Require(scene.DrawnColor() == 210, "address draw space reuse: the draw after the faulting uses did not read the guest constant through its pointer");
    scene.Point(good);
}

bool drawSetsUnwatched = false;

void DrawSetsReused(Scene& scene) {
    constexpr std::size_t Slot = PointerSlots + 2048;
    constexpr std::size_t PerBatch = 3;
    scene.Store(scene.constants, 0, 165);
    scene.PointThrough(Slot, scene.constants.Address());
    Require(scene.DrawnColor() == 165, "address draw space reuse: the setup draw for reused draw sets did not read the guest constant");
    scene.Wait();
    const auto batch = [&] {
        const auto before = Builds();
        for (std::size_t draw = 0; draw < PerBatch; ++draw) scene.Draw();
        scene.Wait();
        Require(Builds() == before, "address draw space reuse: the reused draw-set draws built their address space again");
    };
    batch();
    if (AgcDriver::Graphics::ShaderResources::SpaceReuseDisabled()) return;
    const auto before = AgcDriver::Graphics::ShaderResources::DrawSetWrites();
    batch();
    batch();
    const auto writes = AgcDriver::Graphics::ShaderResources::DrawSetWrites() - before;
    drawSetsUnwatched = !AgcDriver::GuestMemory::Watched(scene.vertices.Address(), BlockBytes);
    Require(drawSetsUnwatched || writes == 0, "address draw space reuse: repeated batches of concurrent draws sharing one cached build wrote " + std::to_string(writes) + " draw descriptor sets, expected none");
    Require(scene.Color() == 165, "address draw space reuse: the reused draw-set draws did not read the guest constant");
}

void Counters(Scene& scene) {
    using AgcDriver::Graphics::AddressDrawReuse;
    const auto good = scene.constants.Address();
    scene.Store(scene.constants, 0, 60);
    scene.Point(good);
    Require(scene.DrawnColor() == 60, "address draw space reuse: the draw before the counted draws did not read the guest constant");
    const Outcomes all;
    std::uint64_t draws = 0;
    const auto counted = [&](AddressDrawReuse outcome, std::size_t repeats, const char* what) {
        const Outcomes step;
        for (std::size_t draw = 0; draw < repeats; ++draw) {
            scene.Draw();
            scene.Wait();
            ++draws;
        }
        Require(step[outcome] == repeats && step.Total() == repeats, std::string("address draw space reuse: ") + what + " counted " + step.Text() + " for " + std::to_string(repeats) + " draws, expected " + AgcDriver::Graphics::AddressDrawReuseName(outcome) + " " + std::to_string(repeats));
    };
    const auto settle = [&] {
        for (int draw = 0; draw < 2; ++draw) {
            scene.Draw();
            scene.Wait();
            ++draws;
        }
    };
    counted(AddressDrawReuse::Reused, 2, "draws with unchanged inputs");
    {
        Pages mapped{BlockBytes};
        mapped.Register(false);
        counted(AddressDrawReuse::SpaceChanged, 1, "a draw after an allocation was mapped");
        counted(AddressDrawReuse::Reused, 1, "the draw after it");
    }
    settle();
    const auto plain = scene.snapshots;
    scene.snapshots.push_back({AddressOf(OutsideWords.data()), std::as_bytes(std::span(OutsideWords))});
    counted(AddressDrawReuse::SnapshotOutside, 1, "a draw with a snapshot outside the address space");
    counted(AddressDrawReuse::NotSpaceOnly, 2, "draws whose build copies that snapshot");
    scene.snapshots = plain;
    counted(AddressDrawReuse::Built, 1, "the draw without it");
    Pages straddle{2 * BlockBytes};
    straddle.Register(false, BlockBytes);
    settle();
    const std::array<std::uint32_t, 4> across{};
    std::memcpy(straddle.Data() + BlockBytes - 8, across.data(), sizeof(across));
    scene.snapshots.push_back({straddle.Address(BlockBytes - 8), std::as_bytes(std::span(across))});
    counted(AddressDrawReuse::PartialOverlap, 1, "a draw with a snapshot across the end of an allocation");
    scene.snapshots = plain;
    settle();
    std::array<std::uint32_t, PixelCode.size()> changed = PixelCode;
    changed.back() ^= 1u;
    scene.snapshots.back() = {scene.code.Address(PixelCodeOffset), std::as_bytes(std::span(changed))};
    counted(AddressDrawReuse::SnapshotChanged, 2, "draws with a snapshot that differs from guest memory");
    scene.snapshots = plain;
    settle();
    scene.Point(good, StoringPixelCode, StoringCodeOffset);
    counted(AddressDrawReuse::NotReadOnly, 2, "draws whose pixel shader stores through addresses");
    scene.Point(good);
    settle();
    Require(all.Total() == draws, "address draw space reuse: " + std::to_string(draws) + " address-based draws counted " + std::to_string(all.Total()) + " outcomes (" + all.Text() + ")");
    Require(scene.DrawnColor() == 60, "address draw space reuse: the draw after the counted draws did not read the guest constant");
}

void PendingSnapshotWrite(Scene& scene) {
    using AgcDriver::Graphics::AddressDrawReuse;
    constexpr std::size_t Slot = PointerSlots + 512;
    constexpr std::size_t Cleared = 64;
    scene.Store(scene.constants, 0, 230);
    scene.Store(scene.constants, Cleared, 0);
    const auto value = scene.constants.Address();
    const std::array<std::uint64_t, 2> captured{value, 0};
    scene.PointThrough(Slot, value);
    const auto plain = scene.snapshots;
    scene.snapshots.push_back({scene.constants.Address(Slot), std::as_bytes(std::span(captured))});
    Require(scene.DrawnColor() == 230 && scene.DrawnColor() == 230, "address draw space reuse: the draws with a captured pointer did not read the guest constant");
    const auto cleared = scene.constants.Address(Cleared);
    const std::array<std::uint32_t, 4> pattern{static_cast<std::uint32_t>(cleared), static_cast<std::uint32_t>(cleared >> 32u), 0u, 0u};
    const Outcomes outcomes;
    const auto built = Builds();
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(scene.device.FillBuffer(scene.constants.Address(Slot), 16, pattern), "address draw space reuse: the fill over the captured pointer was not recorded on the GPU");
        const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangle.size()), 0, 1, 0, false};
        scene.device.Draw(scene.state, draw, scene.shaders, scene.snapshots);
    }
    const auto color = scene.Color();
    Require(color == 0, "address draw space reuse: a draw after a recorded fill rewrote its captured pointer read " + std::to_string(color) + " instead of the new pointer's 0");
    Require(outcomes[AddressDrawReuse::SnapshotChanged] == 1 && outcomes.Total() == 1 && Builds() == built + 1, "address draw space reuse: a draw whose captured snapshot a pending GPU write changed counted " + outcomes.Text() + " and " + std::to_string(Builds() - built) + " builds, expected one refusal for a changed snapshot and a build");
    scene.snapshots = plain;
    scene.Point(value);
}

void RequireReused(const Outcomes& outcomes, std::uint64_t draws, const std::string& what) {
    using AgcDriver::Graphics::AddressDrawReuse;
    if (AgcDriver::Graphics::ShaderResources::SpaceReuseDisabled()) return;
    Require(outcomes[AddressDrawReuse::Reused] == draws && outcomes.Total() == draws, "address draw space reuse: " + what + " counted " + outcomes.Text() + ", expected " + std::to_string(draws) + " reused");
}

void PendingImageVertices(Scene& scene) {
    constexpr std::uint8_t Before = 60;
    constexpr std::uint8_t Hidden = 130;
    constexpr std::uint8_t After = 220;
    const auto address = scene.spare.Address();
    const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> range{{{address, address + sizeof(Triangle)}}};
    scene.Point(scene.constants.Address());
    std::memcpy(scene.spare.Data(), Triangle.data(), sizeof(Triangle));
    scene.Fetch(scene.spare, 0);
    scene.Store(scene.constants, 0, Before);
    Require(scene.DrawnColor() == Before && scene.DrawnColor() == Before, "address draw space reuse: the draws before the image store did not read the guest constant");
    std::memset(scene.spare.Data(), 0, sizeof(Triangle));
    scene.Store(scene.constants, 0, Hidden);
    Require(scene.DrawnColor() == Before, "address draw space reuse: a draw whose three vertices are zero covered the target");
    scene.Store(scene.constants, 0, After);
    StoreTriangleImage(scene, address);
    Require(AgcDriver::Graphics::StorageTexture::AnyPendingOverlaps(range), "address draw space reuse: the image store over the vertex buffer left no pending result");
    const Outcomes outcomes;
    scene.Draw();
    const auto color = scene.Color();
    AgcDriver::Graphics::StorageTexture::FlushPending(address, sizeof(Triangle), nullptr, "test read-back");
    scene.Wait();
    std::array<std::array<float, 4>, 3> stored{};
    AgcDriver::GuestMemory::Read(address, std::as_writable_bytes(std::span(stored)), 1);
    Require(stored == Triangle, "address draw space reuse: the image store did not write the full-screen triangle");
    RequireReused(outcomes, 1, "a draw whose vertex buffer lies under a pending storage image");
    Require(color == After, "address draw space reuse: a draw whose vertex buffer lies under a pending storage image left " + std::to_string(color) + " instead of " + std::to_string(After) + ": it read the vertices from before the image was stored");
    scene.Fetch(0);
}

void PendingLabelConstant(Scene& scene) {
    using AgcDriver::Graphics::Recorder;
    constexpr std::uint8_t Before = 80;
    constexpr std::uint8_t After = 190;
    scene.Point(scene.constants.Address());
    scene.Store(scene.constants, 0, Before);
    Require(scene.DrawnColor() == Before && scene.DrawnColor() == Before, "address draw space reuse: the draws before the label did not read the guest constant");
    const auto level = Level(After);
    const Outcomes outcomes;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        scene.Draw();
        auto* recorder = Recorder::Active();
        Require(recorder != nullptr, "address draw space reuse: no active recorder");
        const auto pending = Recorder::PendingCompletionLabels();
        recorder->AfterCompletions(scene.constants.Address(), std::as_bytes(std::span(&level, 1)), 1, 0, false);
        Require(Recorder::PendingCompletionLabels() == pending + 1, "address draw space reuse: the label over the constant is not a pending completion store");
        scene.Draw();
    }
    const auto color = scene.Color();
    RequireReused(outcomes, 2, "the draws around a completion label over their constant");
    Require(color == After, "address draw space reuse: a draw after a label that a completion stores over its constant read " + std::to_string(color) + " instead of " + std::to_string(After));
}

void PendingDepthExpand(Scene& scene) {
    using namespace AgcDriver::Graphics;
    constexpr std::uint8_t Before = 70;
    constexpr std::uint8_t After = 200;
    Pages source{BlockBytes};
    const std::vector<float> depth(BlockBytes / sizeof(float), Level(After));
    std::memcpy(source.Data(), depth.data(), BlockBytes);
    source.Register(true);
    Pages plane{BlockBytes};
    plane.Register(true);
    scene.Store(plane, 0, Before);
    scene.Point(plane.Address());
    Require(scene.DrawnColor() == Before && scene.DrawnColor() == Before, "address draw space reuse: the draws before the depth expand did not read the guest constant");
    const auto stored = DepthExpandCounts().stored;
    const Outcomes outcomes;
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        scene.Draw();
        DepthExpandPass pass{};
        pass.source.address = source.Address();
        pass.source.extent = {Width, Height};
        pass.source.format = VK_FORMAT_D32_SFLOAT;
        pass.destination = plane.Address();
        RunDepthExpandPass(AgcDriver::VulkanDeviceTestAccess::ContextOf(scene.device), pass);
        Require(DepthExpandCounts().stored == stored, "address draw space reuse: the depth expand stored its plane itself");
        scene.Draw();
    }
    const auto color = scene.Color();
    RequireReused(outcomes, 2, "the draws around a depth expand over their constant");
    Require(color == After, "address draw space reuse: a draw after a depth expand into the memory of its constant read " + std::to_string(color) + " instead of " + std::to_string(After));
    Require(DepthExpandCounts().stored == stored + 1, "address draw space reuse: the draw after the depth expand stored " + std::to_string(DepthExpandCounts().stored - stored) + " expanded planes, expected 1");
    scene.Point(scene.constants.Address());
    scene.Wait();
}

void QueuedReadDepthExpand(Scene& scene) {
    using namespace AgcDriver::Graphics;
    using AgcDriver::DriverDetail::DrawPipeline;
    constexpr std::uint8_t Before = 70;
    constexpr std::uint8_t After = 200;
    Pages source{BlockBytes};
    const std::vector<float> depth(BlockBytes / sizeof(float), Level(After));
    std::memcpy(source.Data(), depth.data(), BlockBytes);
    source.Register(true);
    Pages plane{BlockBytes};
    plane.Register(true);
    scene.Store(plane, 0, Before);
    scene.Point(plane.Address());
    Require(scene.DrawnColor() == Before && scene.DrawnColor() == Before, "address draw space reuse: the draws before the queued read did not read the guest constant");
    const auto stored = DepthExpandCounts().stored;
    const Outcomes outcomes;
    const auto released = std::make_shared<std::atomic<bool>>(false);
    struct Release {
        std::shared_ptr<std::atomic<bool>> flag;
        ~Release() { flag->store(true, std::memory_order_release); }
    };
    {
        const Release release{released};
        DrawPipeline::Queue0().Enqueue([released] { while (!released->load(std::memory_order_acquire)) std::this_thread::yield(); }, {}, 0, {}, {{plane.Address(), plane.Address() + BlockBytes}}, true);
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        scene.Draw();
        DepthExpandPass pass{};
        pass.source.address = source.Address();
        pass.source.extent = {Width, Height};
        pass.source.format = VK_FORMAT_D32_SFLOAT;
        pass.destination = plane.Address();
        RunDepthExpandPass(AgcDriver::VulkanDeviceTestAccess::ContextOf(scene.device), pass);
        scene.Draw();
        Require(DepthExpandCounts().stored == stored, "address draw space reuse: a depth expand was stored into memory a queued draw still reads");
        RequireReused(outcomes, 2, "the draws around a depth expand into memory a queued draw reads");
    }
    DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet);
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        scene.Draw();
    }
    const auto color = scene.Color();
    Require(color == After, "address draw space reuse: a draw after a queued draw retired read " + std::to_string(color) + " instead of the expanded " + std::to_string(After));
    Require(DepthExpandCounts().stored == stored + 1, "address draw space reuse: the expanded plane held for a queued draw was stored " + std::to_string(DepthExpandCounts().stored - stored) + " times, expected 1");
    scene.Point(scene.constants.Address());
    scene.Wait();
}

struct Ring {
    Scene& scene;
    std::size_t next = 0;
    std::vector<AgcDriver::Graphics::GuestMemorySnapshot> plain;

    explicit Ring(Scene& scene) : scene(scene), plain(scene.snapshots) {}
    Ring(const Ring&) = delete;
    Ring& operator=(const Ring&) = delete;

    ~Ring() {
        scene.snapshots = plain;
        scene.Point(scene.constants.Address());
    }

    static std::size_t Slot(std::size_t index) { return (index % RingSlots) * RingSlotBytes; }

    void Write(std::size_t index, std::uint8_t value) {
        scene.Store(scene.ring, Slot(index), value);
    }

    void Point(std::size_t index) {
        scene.Point(scene.ring.Address(Slot(index)));
        scene.snapshots = plain;
        scene.snapshots.push_back({scene.ring.Address(Slot(index)), std::as_bytes(std::span(scene.ring.Data() + Slot(index), 16))});
    }

    std::uint8_t Draw(std::uint8_t value) {
        const auto index = next++;
        Write(index, value);
        Point(index);
        return scene.DrawnColor();
    }
};

void RingSameConstants(Scene& scene) {
    using AgcDriver::Graphics::AddressDrawReuse;
    Ring ring(scene);
    Require(ring.Draw(140) == 140, "address draw space reuse: the first draw of the ring did not read its slot");
    const Outcomes outcomes;
    const auto built = Builds();
    for (std::size_t draw = 1; draw < 2 * RingSlots; ++draw) {
        const auto color = ring.Draw(140);
        Require(color == 140, "address draw space reuse: ring draw " + std::to_string(draw) + " read " + std::to_string(color) + " instead of its slot's 140");
    }
    Require(Builds() == built && outcomes[AddressDrawReuse::Reused] == 2 * RingSlots - 1 && outcomes.Total() == 2 * RingSlots - 1, "address draw space reuse: draws of the same constants in successive ring slots counted " + outcomes.Text() + " and " + std::to_string(Builds() - built) + " builds, expected every one reused");
}

void RingOwnConstants(Scene& scene) {
    using AgcDriver::Graphics::AddressDrawReuse;
    Ring ring(scene);
    Require(ring.Draw(10) == 10, "address draw space reuse: the first draw of the ring did not read its slot");
    const Outcomes outcomes;
    const auto built = Builds();
    for (std::size_t draw = 1; draw < 2 * RingSlots; ++draw) {
        const auto value = static_cast<std::uint8_t>(10 + 15 * draw);
        const auto color = ring.Draw(value);
        Require(color == value, "address draw space reuse: ring draw " + std::to_string(draw) + " read " + std::to_string(color) + " instead of its own " + std::to_string(value));
    }
    Require(Builds() == built && outcomes[AddressDrawReuse::Reused] == 2 * RingSlots - 1 && outcomes.Total() == 2 * RingSlots - 1, "address draw space reuse: draws of different constants in successive ring slots counted " + outcomes.Text() + " and " + std::to_string(Builds() - built) + " builds, expected every one reused");
}

void RingOldSlotWrite(Scene& scene) {
    using AgcDriver::Graphics::AddressDrawReuse;
    Ring ring(scene);
    Require(ring.Draw(50) == 50, "address draw space reuse: the first draw of the ring did not read its slot");
    const Outcomes outcomes;
    for (std::size_t draw = 1; draw < RingSlots; ++draw) {
        const auto value = static_cast<std::uint8_t>(50 + 20 * draw);
        const auto index = ring.next++;
        ring.Write(index, value);
        ring.Point(index);
        scene.Draw();
        ring.Write(index - 1, 255);
        const auto color = scene.Color();
        Require(color == value, "address draw space reuse: ring draw " + std::to_string(draw) + " read " + std::to_string(color) + " after a CPU write to the previous slot, instead of its own " + std::to_string(value));
    }
    Require(outcomes[AddressDrawReuse::Reused] == RingSlots - 1 && outcomes.Total() == RingSlots - 1, "address draw space reuse: ring draws followed by a CPU write to the previous slot counted " + outcomes.Text() + ", expected every one reused");
}

void RingRefusals(Scene& scene) {
    using AgcDriver::Graphics::AddressDrawReuse;
    const bool inPlace = std::getenv("APS5_NO_MOVED_BUFFERS_IN_PLACE") == nullptr;
    {
        Ring ring(scene);
        Require(ring.Draw(90) == 90, "address draw space reuse: the first draw of the ring did not read its slot");
        const Outcomes outcomes;
        const auto index = ring.next++;
        ring.Write(index, 90);
        ring.Point(index);
        scene.snapshots.back() = {AddressOf(OutsideWords.data()), std::as_bytes(std::span(OutsideWords))};
        Require(scene.DrawnColor() == 90, "address draw space reuse: the draw whose moved snapshot lies outside the space did not read its slot");
        Require(outcomes[AddressDrawReuse::SnapshotOutside] == 1 && outcomes.Total() == 1, "address draw space reuse: a ring draw whose moved snapshot lies outside the space counted " + outcomes.Text() + ", expected one refusal for a snapshot outside the space");
    }
    scene.Store(scene.constants, 0, 170);
    scene.Point(scene.constants.Address());
    scene.cachedVertex = true;
    scene.Fetch(0);
    for (int warm = 0; warm < 2; ++warm) Require(scene.DrawnColor() == 170, "address draw space reuse: the draw before the vertex buffer moved did not read the guest constant");
    {
        const Outcomes outcomes;
        scene.Fetch(MovedVerticesOffset);
        const auto color = scene.DrawnColor();
        Require(color == 170, "address draw space reuse: the draw after its read-only vertex buffer moved read " + std::to_string(color) + " instead of 170");
        Require(outcomes[AddressDrawReuse::Reused] == 1 && outcomes.Total() == 1, "address draw space reuse: a draw whose read-only vertex buffer moved inside the space counted " + outcomes.Text() + ", expected one reuse with the buffer bound anew");
    }
    {
        std::memcpy(scene.spare.Data(), Triangle.data(), sizeof(Triangle));
        constexpr std::size_t Filled = 64;
        const std::array<std::uint32_t, 4> pattern{};
        const Outcomes outcomes;
        scene.Fetch(scene.spare, 0);
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            Require(scene.device.FillBuffer(scene.spare.Address(Filled), 16, pattern), "address draw space reuse: the fill inside the moved vertex buffer was not recorded on the GPU");
            const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangle.size()), 0, 1, 0, false};
            scene.device.Draw(scene.state, draw, scene.shaders, scene.snapshots);
        }
        const auto color = scene.Color();
        Require(color == 170, "address draw space reuse: the draw whose moved vertex buffer a pending fill overlaps read " + std::to_string(color) + " instead of 170");
        Require(outcomes[inPlace ? AddressDrawReuse::Reused : AddressDrawReuse::MovedBuffer] == 1 && outcomes.Total() == 1, "address draw space reuse: a draw whose moved read-only vertex buffer a pending GPU write overlaps counted " + outcomes.Text() + (inPlace ? ", expected one reuse with the buffer read in place" : ", expected one refusal for a moved GuestBuffers element"));
    }
    {
        constexpr std::size_t Offset = 4096;
        auto flat = Triangle;
        flat[2] = flat[0];
        std::memcpy(scene.spare.Data() + Offset, flat.data(), sizeof(flat));
        std::array<std::uint32_t, 4> third;
        std::memcpy(third.data(), Triangle[2].data(), sizeof(third));
        scene.Store(scene.constants, 0, 110);
        const Outcomes outcomes;
        scene.Fetch(scene.spare, Offset);
        {
            std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
            Require(scene.device.FillBuffer(scene.spare.Address(Offset + 2 * sizeof(Triangle[0])), sizeof(third), third), "address draw space reuse: the fill of the moved vertex buffer's third vertex was not recorded on the GPU");
            const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangle.size()), 0, 1, 0, false};
            scene.device.Draw(scene.state, draw, scene.shaders, scene.snapshots);
        }
        const auto color = scene.Color();
        Require(color == 110, "address draw space reuse: the draw whose moved vertex buffer a pending fill completes read " + std::to_string(color) + " instead of 110: it did not see the vertex the GPU wrote");
        Require(outcomes[inPlace ? AddressDrawReuse::Reused : AddressDrawReuse::MovedBuffer] == 1 && outcomes.Total() == 1, "address draw space reuse: a draw whose moved vertex buffer a pending fill completes counted " + outcomes.Text() + (inPlace ? ", expected one reuse with the buffer read in place" : ", expected one refusal for a moved GuestBuffers element"));
    }
    scene.Fetch(0);
    scene.cachedVertex = false;
}

bool MultisampleTargetsAvailable(Scene& scene) {
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(scene.device);
    if (AgcDriver::GuestMemory::WriteWatched() && (context.limits.framebufferColorSampleCounts & VK_SAMPLE_COUNT_4_BIT) != 0) return true;
    Require(std::getenv("ANYPS5_REQUIRE_VULKAN") == nullptr, "address draw space reuse: the multisample target cases require write tracking and 4x color targets");
    std::puts("skipped, the multisample target cases require write tracking and 4x color targets");
    return false;
}

void PlaceMultisampleTarget(Scene& scene, std::uint64_t address) {
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(scene.device);
    AgcDriver::Graphics::ColorTarget target{};
    target.address = address;
    target.surfaceAddress = address;
    target.extent = {Width, Height};
    target.surfaceExtent = target.extent;
    target.format = VK_FORMAT_R8G8B8A8_UNORM;
    target.tileMode = ColorTileMode::RenderTarget;
    target.elementBytes = 4;
    target.bytes = TargetLayout.Bytes();
    target.samples = 4;
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    Require(AgcDriver::Graphics::MultisampleTargetView(context, target) != VK_NULL_HANDLE, "address draw space reuse: the multisample target has no view");
    scene.device.SubmitRecorded(true);
    scene.device.WaitIdle();
}

void RetireMultisampleTargets(Scene& scene) {
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(scene.device);
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    scene.device.WaitIdle();
    AgcDriver::Graphics::ClearMultisampleTargets(context.device);
}

void MultisampleTargetInside(Scene& scene) {
    using AgcDriver::Graphics::AddressDrawReuse;
    if (!MultisampleTargetsAvailable(scene)) return;
    scene.Store(scene.constants, 0, 130);
    Require(scene.DrawnColor() == 130 && scene.DrawnColor() == 130, "address draw space reuse: the draws before the multisample target did not read the guest constant");
    const Outcomes outcomes;
    const auto built = Builds();
    PlaceMultisampleTarget(scene, scene.constants.Address(MultisampleTargetOffset));
    std::uint8_t color = 0;
    try {
        color = scene.DrawnColor();
    } catch (...) {
        RetireMultisampleTargets(scene);
        throw;
    }
    RetireMultisampleTargets(scene);
    Require(outcomes[AddressDrawReuse::SpaceChanged] == 1 && outcomes.Total() == 1 && Builds() == built + 1, "address draw space reuse: a draw after a resident multisample target appeared inside its address space counted " + outcomes.Text() + " and " + std::to_string(Builds() - built) + " builds, expected one refusal for a space change and a build");
    Require(color == 130, "address draw space reuse: the build after a resident multisample target appeared inside its address space read " + std::to_string(color) + " instead of 130");
}

void MultisampleTargetOutside(Scene& scene) {
    using AgcDriver::Graphics::AddressDrawReuse;
    if (!MultisampleTargetsAvailable(scene)) return;
    scene.Store(scene.constants, 0, 160);
    Require(scene.DrawnColor() == 160 && scene.DrawnColor() == 160, "address draw space reuse: the draws before the multisample target did not read the guest constant");
    Pages outside{BlockBytes};
    const Outcomes outcomes;
    const auto built = Builds();
    PlaceMultisampleTarget(scene, outside.Address());
    std::uint8_t color = 0;
    try {
        color = scene.DrawnColor();
    } catch (...) {
        RetireMultisampleTargets(scene);
        throw;
    }
    RetireMultisampleTargets(scene);
    Require(color == 160, "address draw space reuse: the draw after a resident multisample target appeared outside its space read " + std::to_string(color) + " instead of 160");
    Require(outcomes[AddressDrawReuse::Reused] == 1 && outcomes.Total() == 1 && Builds() == built, "address draw space reuse: a draw after a resident multisample target appeared outside its space counted " + outcomes.Text() + " and " + std::to_string(Builds() - built) + " builds, expected one reuse");
}

void SampledTexture(Scene& scene) {
    using AgcDriver::Graphics::AddressDrawReuse;
    using AgcDriver::Graphics::ShaderResources;
    const bool records = !AgcDriver::Graphics::RuntimeSwitches::Set(AgcDriver::Graphics::RuntimeSwitch::NoSpaceReuseRecords);
    const bool profiled = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    const bool watched = AgcDriver::GuestMemory::WriteWatched();
    Pages texels{BlockBytes};
    std::memset(texels.Data(), 255, BlockBytes);
    Require(!watched || AgcDriver::GuestMemory::Watched(texels.Address(), BlockBytes), "address draw space reuse: the texture's pages are not write-watched");
    const auto resources = SampledResources(texels.Address());
    scene.Store(scene.constants, 0, 150);
    scene.Point(scene.constants.Address(), SampledPixelCode, SampledCodeOffset, resources);
    Require(scene.DrawnColor() == 150 && scene.DrawnColor() == 150, "address draw space reuse: the draws that sample a texture did not read the guest constant");
    const Outcomes outcomes;
    const auto walks = ShaderResources::FullWalkNanoseconds();
    for (int draw = 0; draw < 2; ++draw) {
        const auto color = scene.DrawnColor();
        Require(color == 150, "address draw space reuse: a repeated draw that samples a texture read " + std::to_string(color) + " instead of 150");
    }
    const auto walked = ShaderResources::FullWalkNanoseconds();
    Require(outcomes[AddressDrawReuse::Reused] == 2 && outcomes.Total() == 2, "address draw space reuse: repeated draws that sample a texture counted " + outcomes.Text() + ", expected both reused");
    constexpr auto noRecord = static_cast<std::size_t>(ShaderResources::FastFail::NoRecord);
    if (profiled && records && watched) Require(walked == walks, "address draw space reuse: a reused build that samples a texture took the full walk instead of the fast proof of its validation records");
    if (profiled && !records) Require(walked[noRecord] > walks[noRecord], "address draw space reuse: with APS5_NO_SPACE_REUSE_RECORDS=1 a reused build that samples a texture did not take the full walk for want of a validation record");
    std::memset(texels.Data(), 128, BlockBytes);
    const auto color = scene.DrawnColor();
    Require(color == 75, "address draw space reuse: the draw after a CPU write into its texture read " + std::to_string(color) + " instead of 75");
    scene.Point(scene.constants.Address());
}

class InjectedFailures {
public:
    InjectedFailures(std::uint32_t keeps, AgcDriver::Graphics::DrawStopForTest stop, std::uint32_t spaceOwnerNotes = 0) {
        AgcDriver::Graphics::SetSpaceKeepFailuresForTest(keeps);
        AgcDriver::Graphics::SetDrawStopAfterResolveForTest(stop);
        AgcDriver::Graphics::SetSpaceOwnerNoteFailuresForTest(spaceOwnerNotes);
    }

    ~InjectedFailures() {
        AgcDriver::Graphics::SetSpaceKeepFailuresForTest(0);
        AgcDriver::Graphics::SetDrawStopAfterResolveForTest(AgcDriver::Graphics::DrawStopForTest::None);
        AgcDriver::Graphics::SetSpaceOwnerNoteFailuresForTest(0);
    }

    InjectedFailures(const InjectedFailures&) = delete;
    InjectedFailures& operator=(const InjectedFailures&) = delete;
};

struct KeepFailure {
    const char* what;
    std::uint32_t keeps;
    AgcDriver::Graphics::DrawStopForTest stop;
};

constexpr std::array<KeepFailure, 3> KeepFailures{{
    {"an unrecorded draw that returned early", 1, AgcDriver::Graphics::DrawStopForTest::ReturnAfterResolve},
    {"a draw whose preparation threw", 1, AgcDriver::Graphics::DrawStopForTest::ThrowAfterResolve},
    {"a recorded draw", 2, AgcDriver::Graphics::DrawStopForTest::None},
}};

std::size_t Retained() {
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    return AgcDriver::Graphics::RetainedSpaceCount();
}

std::string RetainedText(std::size_t now, std::size_t before) {
    return std::to_string(now) + " retained, " + std::to_string(before) + " before";
}

void FailKeep(Scene& scene, const KeepFailure& failure) {
    using AgcDriver::Graphics::AddressDrawReuse;
    const Outcomes outcomes;
    bool reported = false;
    {
        const InjectedFailures injected(failure.keeps, failure.stop);
        try {
            scene.Draw();
        } catch (const std::bad_alloc&) {
            reported = true;
        }
    }
    Require(reported, std::string("address draw space reuse: ") + failure.what + " whose space keep failed did not report the failure");
    Require(outcomes[AddressDrawReuse::Reused] == 1 && outcomes.Total() == 1, std::string("address draw space reuse: ") + failure.what + " whose space keep failed counted " + outcomes.Text() + ", expected one reuse");
}

void CompleteHeldBatch(Scene& scene) {
    static std::uint32_t completions = 0;  // a new pattern each time: main elides a repeated fill of the same pattern, which would record nothing
    const std::array<std::uint32_t, 4> pattern{++completions, 0, 0, 0};
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        Require(scene.device.FillBuffer(scene.spare.Address(), 16, pattern), "address draw space reuse: the fill that completes the held batch was not recorded on the GPU");
    }
    scene.Wait();
}

void HeldSpaceRetaken(Scene& scene) {
    using AgcDriver::Graphics::AddressDrawReuse;
    scene.Store(scene.constants, 0, 110);
    for (const auto& failure : KeepFailures) {
        Require(scene.DrawnColor() == 110 && scene.DrawnColor() == 110, std::string("address draw space reuse: the draws before ") + failure.what + " whose space keep failed did not read the guest constant");
        const auto retained = Retained();
        FailKeep(scene, failure);
        CompleteHeldBatch(scene);
        const Outcomes outcomes;
        const auto built = Builds();
        const auto color = scene.DrawnColor();
        Require(color == 110, std::string("address draw space reuse: the draw after ") + failure.what + " whose space keep failed read " + std::to_string(color) + " instead of 110");
        Require(outcomes[AddressDrawReuse::Reused] == 1 && outcomes.Total() == 1 && Builds() == built, std::string("address draw space reuse: a draw after the batch that held the space of ") + failure.what + " whose space keep failed completed counted " + outcomes.Text() + " and " + std::to_string(Builds() - built) + " builds, expected the held space retaken and reused");
        Require(Retained() == retained, std::string("address draw space reuse: a space held by its cached build after ") + failure.what + " whose space keep failed was retained (" + RetainedText(Retained(), retained) + ")");
    }
}

void HeldSpaceInvalid(Scene& scene) {
    using AgcDriver::Graphics::AddressDrawReuse;
    scene.Store(scene.constants, 0, 110);
    Require(scene.DrawnColor() == 110 && scene.DrawnColor() == 110, "address draw space reuse: the draws before the invalidated held space did not read the guest constant");
    const auto retained = Retained();
    FailKeep(scene, KeepFailures[0]);
    Require(Retained() == retained + 1, "address draw space reuse: the held space before its invalidation was not retained (" + RetainedText(Retained(), retained) + ")");
    Pages mapped{BlockBytes};
    mapped.Register(false);
    const Outcomes outcomes;
    const auto built = Builds();
    const auto color = scene.DrawnColor();
    Require(color == 110, "address draw space reuse: the draw after a held space was invalidated read " + std::to_string(color) + " instead of 110");
    Require(outcomes[AddressDrawReuse::SpaceChanged] == 1 && outcomes.Total() == 1 && Builds() == built + 1, "address draw space reuse: a draw whose held space was invalidated counted " + outcomes.Text() + " and " + std::to_string(Builds() - built) + " builds, expected one refusal for a space change and a build");
    Require(scene.DrawnColor() == 110, "address draw space reuse: the draw after the invalidated held space was rebuilt did not read the guest constant");
    Require(Retained() == retained, "address draw space reuse: the invalidated held space was not released once its batch completed (" + RetainedText(Retained(), retained) + ")");
}

void HeldSpaceShared(Scene& scene) {
    using AgcDriver::Graphics::AddressDrawReuse;
    scene.Store(scene.constants, 0, 100);
    for (const auto& failure : KeepFailures) {
        Require(scene.DrawnColor() == 100 && scene.DrawnColor() == 100, std::string("address draw space reuse: the draws before ") + failure.what + " whose space keep failed did not read the guest constant");
        const auto retained = Retained();
        FailKeep(scene, failure);
        const auto held = Retained();
        Require(held == retained + 1, std::string("address draw space reuse: the space held by ") + failure.what + " whose space keep failed was not shared through a batch retention (" + RetainedText(held, retained) + ")");
        {
            const Outcomes outcomes;
            const auto built = Builds();
            scene.Draw();
            Require(outcomes[AddressDrawReuse::Reused] == 1 && outcomes.Total() == 1 && Builds() == built, std::string("address draw space reuse: a draw in the same open batch after ") + failure.what + " whose space keep failed counted " + outcomes.Text() + " and " + std::to_string(Builds() - built) + " builds, expected one reuse of the shared space");
            Require(Retained() == held, std::string("address draw space reuse: the shared space of ") + failure.what + " was retained again or released while the open batch held it (" + RetainedText(Retained(), held) + ")");
        }
        const auto color = scene.Color();
        Require(color == 100, std::string("address draw space reuse: the draw in the open batch after ") + failure.what + " whose space keep failed read " + std::to_string(color) + " instead of 100");
        Require(scene.DrawnColor() == 100, std::string("address draw space reuse: the draw after the shared batch of ") + failure.what + " completed did not read the guest constant");
        Require(Retained() == retained, std::string("address draw space reuse: the shared space of ") + failure.what + " was not released once its batch completed (" + RetainedText(Retained(), retained) + ")");
    }
}

void HeldSpaceFresh(Scene& scene) {
    using AgcDriver::Graphics::AddressDrawReuse;
    Scene fresh(scene.device);
    fresh.Store(fresh.constants, 0, 130);
    const auto retained = Retained();
    bool reported = false;
    {
        const InjectedFailures injected(KeepFailures[2].keeps, KeepFailures[2].stop, 1);
        try {
            fresh.Draw();
        } catch (const std::bad_alloc&) {
            reported = true;
        }
    }
    Require(reported, "address draw space reuse: a fresh build whose space keep failed did not report the failure");
    Require(Retained() == retained + 1, "address draw space reuse: the space of a fresh build whose space keep failed was not retained (" + RetainedText(Retained(), retained) + ")");
    CompleteHeldBatch(fresh);
    Pages mapped{BlockBytes};
    mapped.Register(false);
    const Outcomes outcomes;
    const auto built = Builds();
    const auto color = fresh.DrawnColor();
    Require(color == 130, "address draw space reuse: the draw after a fresh build whose space keep failed read " + std::to_string(color) + " instead of 130");
    Require(outcomes[AddressDrawReuse::SpaceChanged] == 1 && outcomes.Total() == 1 && Builds() == built + 1, "address draw space reuse: a fresh build whose space keep failed counted " + outcomes.Text() + " and " + std::to_string(Builds() - built) + " builds, expected one space change refusal and a build");
    Require(Retained() == retained, "address draw space reuse: the retained space of a fresh build whose space keep failed was not released once its batch completed (" + RetainedText(Retained(), retained) + ")");
}

void Disabled(Scene& scene) {
    scene.Store(scene.constants, 0, 70);
    Require(scene.DrawnColor() == 70, "address draw space reuse: the first draw with reuse off did not read the guest constant");
    const auto before = Builds();
    Require(scene.DrawnColor() == 70, "address draw space reuse: the repeated draw with reuse off did not read the guest constant");
    Require(Builds() == before + 1, "address draw space reuse: with APS5_NO_ADDRESS_DRAW_REUSE=1 a repeated address-based draw did not build its resources again");
}

bool shadowCasesUnwatched = false;

void ShadowedConstants(Scene& scene, bool cpuOverwrite) {
    using namespace AgcDriver::Graphics;
    constexpr std::uint8_t Before = 40;
    constexpr std::uint8_t Shadow = 210;
    constexpr std::uint8_t Cpu = 90;
    scene.Store(scene.constants, 0, Before);
    scene.Point(scene.constants.Address());
    Require(scene.DrawnColor() == Before && scene.DrawnColor() == Before, "address draw space reuse: the shadow control draws read the wrong constant");
    if (!AgcDriver::GuestMemory::Watched(scene.constants.Address(), BlockBytes)) {
        shadowCasesUnwatched = true;
        return;
    }
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(scene.device);
        const auto address = scene.constants.Address();
        const auto* import = ExistingHostImportFor(context, address, BlockBytes);
        Require(import != nullptr, "address draw space reuse: the constant's host import is missing");
        static_cast<void>(AgcDriver::GuestMemory::CollectWritesUncached(address, BlockBytes));
        auto destination = ShadowDestinationFor(context, *import, address, address + BlockBytes);
        Require(destination.has_value() && destination->seedUnits.empty(), "address draw space reuse: cannot create a whole-unit shadow for the constant");
        CommandBatch batch(context);
        context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(batch.Handle(), destination->buffer, destination->offset, BlockBytes, std::bit_cast<std::uint32_t>(Level(Shadow)));
        const VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
        context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(batch.Handle(), VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
        batch.SubmitAndWait();
        const auto generation = AgcDriver::GuestMemory::MarkWritten(address, BlockBytes);
        const std::array<ShadowedRange, 1> ranges{{{address, address + BlockBytes, destination->slab}}};
        MarkShadowed(*import, ranges, generation);
        Require(!LiveShadowedRanges(address, BlockBytes, PublishScope::Whole).empty(), "address draw space reuse: the new GPU constant is not in a live unpublished shadow");
    }
    if (cpuOverwrite) scene.Store(scene.constants, 0, Cpu);
    const Outcomes outcomes;
    const auto color = scene.DrawnColor();
    const auto expected = cpuOverwrite ? Cpu : Shadow;
    if (!ShaderResources::SpaceReuseDisabled()) Require(outcomes[AddressDrawReuse::Reused] == 1, "address draw space reuse: the unit-shadow draw did not exercise a cached space hit: " + outcomes.Text());
    Require(color == expected, "address draw space reuse: a draw after a unit-shadow write read " + std::to_string(color) + " instead of " + std::to_string(expected));
}

void ShadowPublish(Scene& scene) { ShadowedConstants(scene, false); }
void ShadowCpuOverwrite(Scene& scene) { ShadowedConstants(scene, true); }

void LimitPinWait() {
    if (std::getenv("APS5_PIN_WAIT_MS") != nullptr) return;
    const auto wait = std::to_string(PinWaitMs);
#ifdef _WIN32
    _putenv_s("APS5_PIN_WAIT_MS", wait.c_str());
#else
    setenv("APS5_PIN_WAIT_MS", wait.c_str(), 1);
#endif
}

using Case = void (*)(Scene&);

void EpochMirrors(Scene& scene, bool expected) {
    Require(AgcDriver::Graphics::ShaderResources::EpochProofs() == expected, std::string("address draw space reuse: epoch proofs are ") + (expected ? "off" : "on") + " where the gate expects them " + (expected ? "on" : "off"));
    auto& counts = AgcDriver::Graphics::EpochProofCounts();
    scene.Store(scene.constants, 0, 70);
    Require(scene.DrawnColor() == 70, "address draw space reuse: the draw before the epoch did not read the guest constant");
    const auto builds = Builds();
    const auto reused = counts.mirrorReuses.Sum();
    const auto refreshed = counts.mirrorRefreshes.Sum();
    const auto seen = [&] { return std::to_string(counts.mirrorReuses.Sum() - reused) + " reused, " + std::to_string(counts.mirrorRefreshes.Sum() - refreshed) + " refreshed"; };
    {
        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
        AgcDriver::GuestMemory::BumpCollectEpoch();
        scene.Draw();
        scene.device.WaitIdle();
        const bool first = expected ? counts.mirrorRefreshes.Sum() - refreshed == 1 && counts.mirrorReuses.Sum() == reused : counts.mirrorRefreshes.Sum() == refreshed && counts.mirrorReuses.Sum() == reused;
        Require(first, std::string("address draw space reuse: the first retake of a cached space in a collect epoch ") + (expected ? "did not refresh it" : "was counted while epoch proofs are off") + " (" + seen() + ")");
        scene.Draw();
        scene.device.WaitIdle();
    }
    Require(scene.Color() == 70 && Builds() == builds, "address draw space reuse: the draws inside one collect epoch were not served by the cached build");
    const bool second = expected ? counts.mirrorRefreshes.Sum() - refreshed == 1 && counts.mirrorReuses.Sum() - reused == 1 : counts.mirrorRefreshes.Sum() == refreshed && counts.mirrorReuses.Sum() == reused;
    Require(second, std::string("address draw space reuse: ") + (expected ? "the second retake of a cached space in one collect epoch did not reuse the epoch's refresh" : "a cached space reused its epoch's refresh while epoch proofs are off") + " (" + seen() + ")");
    scene.Store(scene.constants, 0, 30);
    AgcDriver::GuestMemory::BumpCollectEpoch();
    Require(scene.DrawnColor() == 30, "address draw space reuse: a CPU write before a new collect epoch was not seen by the next draw");
}

struct NamedCase {
    const char* name;
    Case run;
};

constexpr std::array<NamedCase, 23> DefaultCases{{
    {"unchanged", UnchangedInputs},
    {"cpu-write", CpuWrite},
    {"idle-free", IdleFree},
    {"mapped-read", MappedRead},
    {"replaced-read", ReplacedRead},
    {"no-recipe", NoRecipe},
    {"moved-vertices", MovedVertices},
    {"fault-per-use", FaultPerUse},
    {"draw-sets-reused", DrawSetsReused},
    {"counters", Counters},
    {"pending-snapshot-write", PendingSnapshotWrite},
    {"pending-image-vertices", PendingImageVertices},
    {"pending-label-constant", PendingLabelConstant},
    {"pending-depth-expand", PendingDepthExpand},
    {"ring-same-constants", RingSameConstants},
    {"ring-own-constants", RingOwnConstants},
    {"ring-old-slot-write", RingOldSlotWrite},
    {"ring-refusals", RingRefusals},
    {"multisample-target-inside", MultisampleTargetInside},
    {"multisample-target-outside", MultisampleTargetOutside},
    {"sampled-texture", SampledTexture},
    {"shadow-publish", ShadowPublish},
    {"shadow-cpu-overwrite", ShadowCpuOverwrite},
}};

constexpr std::array<NamedCase, 4> HeldCases{{
    {"held-space-retaken", HeldSpaceRetaken},
    {"held-space-shared", HeldSpaceShared},
    {"held-space-invalid", HeldSpaceInvalid},
    {"held-space-fresh", HeldSpaceFresh},
}};

constexpr std::array<NamedCase, 1> QueuedCases{{
    {"queued-read-depth-expand", QueuedReadDepthExpand},
}};

constexpr std::array<NamedCase, 5> TransitionCases{{
    {"unchanged", UnchangedInputs},
    {"idle-free", IdleFree},
    {"mapped-read", MappedRead},
    {"moved-vertices", MovedVertices},
    {"draw-sets-reused", DrawSetsReused},
}};

}

int main(int argc, char** argv) {
    try {
        const std::string mode = argc > 1 ? argv[1] : "";
        const std::string only = mode == "--case" && argc > 2 ? argv[2] : "";
        if (mode == "--epoch-mirrors") AgcDriver::GuestMemory::MarkProofThread();
        const bool epochMirrors = mode == "--epoch-mirrors" && argc > 2 && (std::string(argv[2]) == "on" || std::string(argv[2]) == "off");
        Require(mode.empty() || epochMirrors || mode == "--off" || mode == "--transitions" || mode == "--verify" || mode == "--held" || mode == "--queued" || !only.empty(), "usage: [--off | --transitions | --verify | --held | --queued | --case <name> | --epoch-mirrors on|off]");
        Require(mode != "--verify" || std::getenv("APS5_VERIFY_ADDRESS_DRAW_REUSE") != nullptr, "address draw space reuse: --verify needs APS5_VERIFY_ADDRESS_DRAW_REUSE=1");
        Require(mode != "--held" || std::getenv("APS5_RELEASE_ON_UNLOCK") != nullptr, "address draw space reuse: --held needs APS5_RELEASE_ON_UNLOCK=1");
        LimitPinWait();
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        {
            Scene scene(*device);
            if (!Imported(scene)) {
                std::puts("skipped, host imports are unavailable: the cached address space needs one");
                return VulkanTestSkipped;
            }
            const Outcomes outcomes;
            const auto verifiedBefore = AgcDriver::Graphics::AddressDrawReuseVerifications();
            if (epochMirrors) {
                EpochMirrors(scene, std::string(argv[2]) == "on");
            } else if (mode == "--off") {
                Disabled(scene);
            } else {
                const std::span<const NamedCase> cases = mode == "--transitions" ? std::span<const NamedCase>(TransitionCases) : mode == "--held" ? std::span<const NamedCase>(HeldCases) : mode == "--queued" ? std::span<const NamedCase>(QueuedCases) : std::span<const NamedCase>(DefaultCases);
                bool ran = false;
                for (const auto& entry : cases) {
                    if (!only.empty() && only != entry.name) continue;
                    if (entry.run == ShadowPublish || entry.run == ShadowCpuOverwrite) {
                        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                        const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(scene.device);
                        if (!AgcDriver::Graphics::UnitShadowEnabled() || !AgcDriver::Graphics::WatchedAfterSettle(context, scene.constants.Address(), BlockBytes)) {
                            std::printf("skipped, %s needs a write-watched constant import for unit shadows\n", entry.name);
                            if (!only.empty()) return VulkanTestSkipped;
                            continue;
                        }
                        if (!only.empty() && !HostImportsKeepWriteWatch(context)) return VulkanTestSkipped;
                    }
                    if (entry.run == DrawSetsReused && !only.empty()) {
                        std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                        if (!HostImportsKeepWriteWatch(AgcDriver::VulkanDeviceTestAccess::ContextOf(scene.device))) return VulkanTestSkipped;
                    }
                    entry.run(scene);
                    ran = true;
                }
                Require(ran, "address draw space reuse: no case is named " + only);
                if (shadowCasesUnwatched && !only.empty()) {
                    std::puts("skipped, the constant's host import is compared, not write-watched: unit shadows cover write-watched imports only (on Linux APS5_WRITE_WATCH_IMPORTS=watch keeps imports watched)");
                    scene.Wait();
                    return VulkanTestSkipped;
                }
                if (drawSetsUnwatched && !only.empty()) {
                    std::puts("skipped, host imports are compared, not watched: draw descriptor set reuse not tested");
                    scene.Wait();
                    return VulkanTestSkipped;
                }
                if (drawSetsUnwatched) std::puts("host imports are compared, not watched: draw descriptor set reuse not tested");
                if (shadowCasesUnwatched) std::puts("address draw space reuse: shadow-publish and shadow-cpu-overwrite not run, the constant's host import is compared, not write-watched");
            }
            if (mode == "--verify") {
                const auto verified = AgcDriver::Graphics::AddressDrawReuseVerifications() - verifiedBefore;
                const auto reused = outcomes[AgcDriver::Graphics::AddressDrawReuse::Reused];
                Require(reused != 0 && verified == reused, "address draw space reuse: APS5_VERIFY_ADDRESS_DRAW_REUSE verified " + std::to_string(verified) + " of " + std::to_string(reused) + " served hits");
                std::puts(("address draw space reuse: APS5_VERIFY_ADDRESS_DRAW_REUSE verified " + std::to_string(verified) + " of " + std::to_string(reused) + " served hits").c_str());
            }
            scene.Wait();
        }
        std::printf("address draw space reuse tests passed%s%s%s%s\n", mode.empty() ? "" : " ", only.empty() ? mode.c_str() : only.c_str(), epochMirrors ? " " : "", epochMirrors ? argv[2] : "");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
