#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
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
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 16;
constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t TargetBytes = std::size_t{Width} * Height * 16u;
constexpr std::size_t RowBytes = std::size_t{Width} * 16u;
constexpr std::uint32_t Drawn = Width / 2u;
constexpr std::uint32_t Rgba32FloatInfo = 0x8738u;
constexpr std::uint32_t Rgba8UnormInfo = 0x28028u;
constexpr std::uint32_t LinearAttrib3 = 0x09000000u;
constexpr std::uint32_t Float32AbgrExport = 9;

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

constexpr std::array<std::array<float, 4>, 3> Triangle{{
    {-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}
}};

alignas(256) std::array<std::array<std::uint32_t, 16>, 2> Programs{};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t stride, std::uint32_t count) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), count, 0x01016facu};
}

std::span<const std::uint32_t> Program(std::size_t index, bool blue) {
    auto& code = Programs.at(index);
    std::size_t at = 0;
    code[at++] = 0x36000000u | (20u << 17u) | 0xffu;
    code[at++] = 0x0000ffffu;
    code[at++] = 0x2c000000u | (21u << 17u) | 0x90u;
    code[at++] = 0x7e000c00u | (20u << 17u) | (256u + 20u);
    code[at++] = 0x7e000c00u | (21u << 17u) | (256u + 21u);
    code[at++] = (blue ? 0x7e0002f2u : 0x7e000280u) | (22u << 17u);
    code[at++] = 0x7e0002f2u | (23u << 17u);
    code[at++] = 0xf800180fu;
    code[at++] = 0x17161514u;
    code[at++] = 0xbf810000u;
    return std::span<const std::uint32_t>(code.data(), at);
}

struct Block {
    Block(std::size_t bytes, bool stayWatched) : bytes(bytes), arena(AgcDriver::GuestMemory::WriteWatched()) {
#ifdef _WIN32
        if (arena) {
            data = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, BlockBytes));
            GuestArena::GuestArenaCommit_nid_postfix(data, bytes, PAGE_READWRITE, bytes);
        } else {
            data = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        }
#else
        if (arena) {
            void* raw = mmap(nullptr, bytes + BlockBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            Require(raw != MAP_FAILED, "cannot map the color target");
            const auto begin = reinterpret_cast<std::uintptr_t>(raw);
            const auto aligned = (begin + BlockBytes - 1) & ~(static_cast<std::uintptr_t>(BlockBytes) - 1);
            if (aligned != begin) munmap(raw, aligned - begin);
            if (aligned + bytes != begin + bytes + BlockBytes) munmap(reinterpret_cast<void*>(aligned + bytes), begin + BlockBytes - aligned);
            data = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(data, bytes);
        } else {
            data = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, bytes));
        }
#endif
        Require(data != nullptr, "cannot allocate the color target");
        Require(!arena || AgcDriver::GuestMemory::Watched(Address(), bytes), "the color target is not write-watched");
        if (arena && !stayWatched) {
            AgcDriver::GuestMemory::Unwatch(Address(), bytes);
            Require(!AgcDriver::GuestMemory::Watched(Address(), bytes), "the color target is still write-watched");
        }
        GuestAllocations::Mutation mutation;
        mutation.Add(data, bytes, true, true, true);
    }
    ~Block() {
        AgcDriver::Graphics::StorageTexture::FlushPending(Address(), bytes, nullptr, "test release");
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(data);
        }
#ifdef _WIN32
        if (arena) {
            GuestArena::GuestArenaReset_nid_postfix(data, bytes);
            GuestArena::GuestArenaRelease_nid_postfix(data, bytes);
        } else {
            VirtualFree(data, 0, MEM_RELEASE);
        }
#else
        if (arena) {
            munmap(data, bytes);
            GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(data, bytes);
        } else {
            std::free(data);
        }
#endif
    }
    Block(const Block&) = delete;
    Block& operator=(const Block&) = delete;
    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(data); }
    std::size_t bytes;
    bool arena;
    std::uint8_t* data = nullptr;
};

AgcDriver::Graphics::ColorTarget DecodeTarget(const Block& block, std::size_t offset = 0, std::uint32_t info = Rgba32FloatInfo, std::uint32_t height = Height) {
    AgcDriver::Registers cx;
    cx[0x318] = static_cast<std::uint32_t>((block.Address() + offset) >> 8u);
    cx[0x31b] = 0;
    cx[0x31c] = info;
    cx[0x31d] = 0;
    cx[0x323] = 0;
    cx[0x324] = 0;
    cx[0x3b0] = ((Width - 1u) << 14u) | (height - 1u);
    cx[0x3b8] = LinearAttrib3;
    cx[0x390] = static_cast<std::uint32_t>((block.Address() + offset) >> 40u);
    auto color = AgcDriver::Graphics::DecodeColorBuffer(cx, 0);
    color.exportIndex = 0;
    return color;
}

void Draw(AgcDriver::VulkanDevice& device, const AgcDriver::Graphics::ColorTarget& color, std::span<const std::uint32_t> pixelCode, VkRect2D scissor, std::uint32_t height = Height) {
    const auto target = device.Target();
    constexpr std::uint32_t waveSize = 64;
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto vertexBuffer = BufferDescriptor(Triangle.data(), 16u, static_cast<std::uint32_t>(Triangle.size()));
    std::copy(vertexBuffer.begin(), vertexBuffer.end(), vertexUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {waveSize, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertex.useCache = false;
    const auto vertexResult = ShaderRecompiler::Recompile(vertex);
    const auto vertexPush = static_cast<std::uint32_t>(vertexResult.pushConstants.size());

    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionFixedPoint);
    pixel.targetOutputMode.at(0) = Float32AbgrExport;
    pixel.targetExportMapping.fill(0xe4u);
    const std::vector<std::uint32_t> pixelUserData(8, 0u);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(pixelCode.data()), std::as_bytes(pixelCode)}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(pixelCode.data()), pixelCode, 0, {}},
        {waveSize, 0, pixelUserData, std::nullopt, pixel, std::nullopt, pixelMemory},
        target,
        PixelPushLayout(vertexPush, target)
    };
    fragment.useCache = false;
    const auto pixelResult = ShaderRecompiler::Recompile(fragment);
    const std::array<AgcDriver::Graphics::CompiledShader, 2> shaders{{
        {ShaderStage::Vertex, &vertexResult, 0},
        {ShaderStage::Fragment, &pixelResult, PixelPushOffset(vertexPush, target)}
    }};

    VkPipelineColorBlendAttachmentState blend{};
    blend.blendEnable = VK_FALSE;
    blend.colorWriteMask = 0xf;
    AgcDriver::Graphics::State state{};
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, waveSize, waveSize, std::nullopt, std::nullopt};
    state.colors = {color};
    state.color = color;
    state.hasColorTarget = true;
    state.renderExtent = {Width, height};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, static_cast<float>(height), static_cast<float>(Width), -static_cast<float>(height), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = scissor;
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blends = {blend};
    state.blend = blend;
    state.blendConstants = {};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangle.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
}

std::array<float, 4> Texel(const std::uint8_t* target, std::uint32_t x, std::uint32_t y) {
    std::array<float, 4> texel{};
    std::memcpy(texel.data(), target + static_cast<std::size_t>(y) * RowBytes + static_cast<std::size_t>(x) * 16u, sizeof(texel));
    return texel;
}

enum class Outcome { Kept, Lost, Skipped };

Outcome Run(AgcDriver::VulkanDevice& device, bool watched, bool seeded, bool hookRead, bool leaveWatch = false) {
    const auto name = std::string(seeded ? "seeded" : "unseeded") + ", " + (watched ? "write-watched" : "unwatched") + " memory" + (hookRead ? ", driver read before the store" : "") + (leaveWatch ? ", left the watch while drawn" : "");
    Block block(watched ? std::size_t{16} * BlockBytes : BlockBytes, watched);
    std::fill(block.data, block.data + block.bytes, std::uint8_t{0xff});
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    if (AgcDriver::Graphics::HostImportFor(context, block.Address(), block.bytes) == nullptr) return Outcome::Skipped;
    const auto color = DecodeTarget(block);
    Require(color.tileMode == AgcDriver::Graphics::ColorTileMode::Linear && color.bytes == TargetBytes, "the target is not a linear R32G32B32A32 target");
    Draw(device, color, Program(0, false), {{0, 0}, {Width, Height}});
    const auto* recorder = AgcDriver::Graphics::Recorder::Active();
    Require(recorder != nullptr && !recorder->Idle(), "the draw into an imported linear target waited for the GPU instead of being recorded");
    device.WaitIdle();
    std::vector<std::uint8_t> stored(TargetBytes);
    std::memcpy(stored.data(), block.data, TargetBytes);
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const std::array<float, 4> expected{static_cast<float>(x), static_cast<float>(y), 0.0f, 1.0f};
            const auto texel = Texel(stored.data(), x, y);
            Require(texel == expected, name + ": after the first draw, raw guest read: pixel (" + std::to_string(x) + ", " + std::to_string(y) + ") holds (" + std::to_string(texel[0]) + ", " + std::to_string(texel[1]) + ", " + std::to_string(texel[2]) + ", " + std::to_string(texel[3]) + ")");
        }
    }
    if (seeded) {
        for (std::uint32_t y = 0; y < Height; ++y) std::memset(block.data + y * RowBytes, 0x5a, Drawn * 16u);
    }
    Draw(device, color, Program(1, true), {{0, 0}, {Drawn, Height}});
    if (leaveWatch) {
        AgcDriver::GuestMemory::Unwatch(block.Address(), block.bytes);
        Require(!AgcDriver::GuestMemory::Watched(block.Address(), TargetBytes), name + ": the drawn target's memory is still write-watched");
    }
    for (std::uint32_t y = 0; y < Height; ++y) std::memset(block.data + y * RowBytes + Drawn * 16u, 0x42, RowBytes - Drawn * 16u);
    const bool watchedAtStore = AgcDriver::GuestMemory::Watched(block.Address(), TargetBytes);
    if (hookRead) {
        std::vector<std::uint8_t> row(RowBytes);
        AgcDriver::GuestMemory::Read(block.Address(), std::as_writable_bytes(std::span(row)), 1);
        for (std::uint32_t x = 0; x < Drawn; ++x) {
            const std::array<float, 4> expected{static_cast<float>(x), 0.0f, 1.0f, 1.0f};
            const auto texel = Texel(row.data(), x, 0);
            Require(texel == expected, name + ": a driver read of row 0 before the store: pixel (" + std::to_string(x) + ", 0) holds (" + std::to_string(texel[0]) + ", " + std::to_string(texel[1]) + ", " + std::to_string(texel[2]) + ", " + std::to_string(texel[3]) + "), not the second draw's");
        }
    }
    device.WaitIdle();
    std::size_t wrongGpu = 0;
    std::size_t wrongCpu = 0;
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Drawn; ++x) {
            const std::array<float, 4> expected{static_cast<float>(x), static_cast<float>(y), 1.0f, 1.0f};
            if (Texel(block.data, x, y) != expected) ++wrongGpu;
        }
        auto* begin = block.data + y * RowBytes + Drawn * 16u;
        wrongCpu += static_cast<std::size_t>(std::count_if(begin, block.data + (y + 1u) * RowBytes, [](std::uint8_t byte) { return byte != 0x42u; }));
    }
    std::printf("linear target CPU writes, %s (watched at the store: %d): wrong GPU pixels %zu/%u, wrong CPU bytes %zu/%zu\n", name.c_str(), watchedAtStore ? 1 : 0, wrongGpu, Drawn * Height, wrongCpu, (RowBytes - Drawn * 16u) * Height);
    return wrongGpu == 0 && wrongCpu == 0 ? Outcome::Kept : Outcome::Lost;
}

constexpr std::size_t PageBytes = 4096;
constexpr std::size_t EdgeOffset = PageBytes / 2u;
constexpr std::size_t EdgePitch = std::size_t{Width} * 4u;
constexpr std::uint32_t EdgeHeight = 64;
constexpr std::size_t EdgeBytes = EdgePitch * EdgeHeight;
constexpr std::uint64_t OldPointer = 0x309764a70u;

struct EdgeWrite {
    const char* name;
    std::size_t offset;
    std::uint64_t value;
};
constexpr std::array<EdgeWrite, 3> EdgeWrites{{
    {"a pointer across the left edge", 3 * EdgePitch, 0x309880010u},
    {"a pointer across the right edge", 4 * EdgePitch - sizeof(std::uint64_t), 0x409764a70u},
    {"a pointer in one row", (EdgeHeight - 5u) * EdgePitch + 64u, 0x309880010u},
}};
std::uint8_t* edgeWord = nullptr;
std::uint64_t edgeValue = 0;

void GuestWritesAtEdge(std::uint64_t, std::size_t) {
    if (edgeWord != nullptr) *reinterpret_cast<volatile std::uint64_t*>(std::exchange(edgeWord, nullptr)) = edgeValue;
}

bool RunAtEdge(AgcDriver::VulkanDevice& device, const EdgeWrite& write) {
    using AgcDriver::Graphics::StorageTexture;
    Block block(std::size_t{16} * BlockBytes, true);
    std::fill(block.data, block.data + block.bytes, std::uint8_t{0});
    auto* target = block.data + EdgeOffset;
    std::memcpy(target + write.offset, &OldPointer, sizeof(OldPointer));
    if (AgcDriver::Graphics::HostImportFor(AgcDriver::VulkanDeviceTestAccess::ContextOf(device), block.Address(), block.bytes) == nullptr) return true;
    const auto color = DecodeTarget(block, EdgeOffset, Rgba8UnormInfo, EdgeHeight);
    Require(color.tileMode == AgcDriver::Graphics::ColorTileMode::Linear && color.bytes == EdgeBytes, "the target is not a linear R8G8B8A8 target");
    const auto page = (EdgeOffset + write.offset) / PageBytes;
    std::vector<std::uint8_t> expected(block.data, block.data + block.bytes);
    std::memcpy(expected.data() + EdgeOffset + write.offset, &write.value, sizeof(write.value));
    for (std::size_t at = 0; at < EdgeBytes; ++at) {
        const auto x = at % EdgePitch / 4u;
        const bool green = at % 4u == 1u;
        if ((EdgeOffset + at) / PageBytes != page && x >= 1u && x < Width - 1u && !(green && at < EdgePitch)) expected[EdgeOffset + at] = 0xff;
    }
    Draw(device, color, Program(0, true), {{1, 0}, {Width - 2u, EdgeHeight}}, EdgeHeight);
    edgeWord = target + write.offset;
    edgeValue = write.value;
    StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, &GuestWritesAtEdge);
    StorageTexture::FlushPending(color.address, EdgeBytes, nullptr, "idle");
    StorageTexture::SetStoreHookForTest(StorageTexture::StoreStep::RoundTrip, nullptr);
    if (std::exchange(edgeWord, nullptr) != nullptr) {
        std::printf("linear target CPU writes, %s: not run, the target was not stored from the CPU\n", write.name);
        return true;
    }
    std::array<std::size_t, 2> wrong{};
    for (std::size_t at = 0; at < expected.size(); ++at) wrong[at / PageBytes == page ? 0 : 1] += block.data[at] == expected[at] ? 0u : 1u;
    std::printf("linear target CPU writes, %s during the GPU copy of a store: %zu wrong bytes in its page, %zu in the others\n", write.name, wrong[0], wrong[1]);
    return wrong[0] == 0 && wrong[1] == 0;
}

std::uint8_t* clearedPage = nullptr;
std::uint64_t refusedRow = 0;

void GuestClearsPageAtRow(std::uint64_t address, std::size_t, bool stored) {
    if (stored || clearedPage == nullptr || address != refusedRow) return;
    auto* words = reinterpret_cast<volatile std::uint64_t*>(std::exchange(clearedPage, nullptr));
    for (std::size_t index = 0; index < PageBytes / sizeof(std::uint64_t); ++index) words[index] = 0;
    words[address % PageBytes / sizeof(std::uint64_t)] = OldPointer;
}

bool RunClearedBetweenRows(AgcDriver::VulkanDevice& device) {
    using AgcDriver::Graphics::StorageTexture;
    constexpr std::size_t page = 2;
    constexpr std::size_t rowOffset = page * PageBytes + EdgePitch + sizeof(std::uint64_t);
    const auto store = [&](Block& block) {
        std::fill(block.data, block.data + block.bytes, std::uint8_t{0});
        const auto color = DecodeTarget(block, 0, Rgba8UnormInfo, EdgeHeight);
        Draw(device, color, Program(0, false), {{2, 0}, {Width - 4u, EdgeHeight}}, EdgeHeight);
        StorageTexture::FlushPending(color.address, EdgeBytes, nullptr, "idle");
    };
    Block reference(std::size_t{16} * BlockBytes, true);
    store(reference);
    std::vector<std::uint8_t> expected(reference.data, reference.data + EdgeBytes);
    Require(std::any_of(expected.begin() + page * PageBytes + 2u * EdgePitch, expected.begin() + (page + 1u) * PageBytes, [](std::uint8_t byte) { return byte != 0u; }), "the drawn target has no results in the rows of the cleared page");
    std::fill_n(expected.begin() + page * PageBytes, PageBytes, std::uint8_t{0});
    std::memcpy(expected.data() + rowOffset, &OldPointer, sizeof(OldPointer));
    Block block(std::size_t{16} * BlockBytes, true);
    clearedPage = block.data + page * PageBytes;
    refusedRow = block.Address() + rowOffset;
    AgcDriver::GuestMemory::SetWriteChangedHookForTest(&GuestClearsPageAtRow);
    store(block);
    AgcDriver::GuestMemory::SetWriteChangedHookForTest(nullptr);
    if (std::exchange(clearedPage, nullptr) != nullptr) {
        std::puts("linear target CPU writes, a page cleared between two rows of a store: not run, the target was not stored row by row");
        return true;
    }
    std::array<std::size_t, 2> wrong{};
    for (std::size_t at = 0; at < EdgeBytes; ++at) wrong[at / PageBytes == page ? 0 : 1] += block.data[at] == expected[at] ? 0u : 1u;
    std::printf("linear target CPU writes, a page cleared between two rows of a store: %zu wrong bytes in its page, %zu in the others\n", wrong[0], wrong[1]);
    return wrong[0] == 0 && wrong[1] == 0;
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        bool kept = true;
        bool ran = false;
        for (const bool watched : {true, false}) {
            for (const bool seeded : {false, true}) {
                for (const bool hookRead : {false, true}) {
                    const auto outcome = Run(*device, watched, seeded, hookRead);
                    ran = ran || outcome != Outcome::Skipped;
                    kept = kept && outcome != Outcome::Lost;
                }
            }
        }
        for (const bool seeded : {false, true}) {
            const auto outcome = Run(*device, true, seeded, false, true);
            ran = ran || outcome != Outcome::Skipped;
            kept = kept && outcome != Outcome::Lost;
        }
        if (!ran) {
            std::puts("linear target CPU write test skipped: no host import on this device");
            return VulkanTestSkipped;
        }
        Require(kept, "a drawn linear target's store lost the drawn half or the CPU's later stores to the other half");
        if (AgcDriver::GuestMemory::WriteWatched()) {
            for (const auto& write : EdgeWrites) kept = RunAtEdge(*device, write) && kept;
        }
        Require(kept, "the store of a drawn rectangle kept image rows in a page the guest wrote during its GPU copy");
        Require(RunClearedBetweenRows(*device), "the store of a drawn rectangle put image rows into a page the guest had cleared after an earlier row");
        std::puts("linear target CPU write tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
