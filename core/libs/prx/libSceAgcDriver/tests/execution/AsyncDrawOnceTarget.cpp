#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawTargetHistory.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/QueueState.hpp"
#include "prx/libSceAgcDriver/Execution/include/ResultWarnings.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "AcceptedFlips.hpp"
#include "HeldPrebuildPool.hpp"
#include "SceShaders.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::ColorTargetLayout;
using AgcDriver::Graphics::ColorTileMode;
using AgcDriver::Graphics::Require;

constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 16;
constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t Untouched = 0x01020304u;
constexpr std::uint32_t SetContextReg = 0x69u;
constexpr std::uint32_t SetShReg = 0x76u;
constexpr std::uint32_t SetUconfigReg = 0x79u;
constexpr std::uint32_t AlwaysWrite = 0x76u;
constexpr std::uint32_t GreaterEqual = 0x62u;
constexpr std::uint32_t GreaterEqualWrite = 0x66u;
constexpr std::uint32_t AlwaysTest = 0x72u;
constexpr std::uint32_t StencilAlways = 0x701u;
constexpr std::size_t Shaders = 13;

constexpr std::size_t BlockCount = 7;
using Block = std::array<std::uint32_t, BlockBytes / 4u>;
Block* Blocks = nullptr;
alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{0xe0382000, 0x80020005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000};
alignas(256) constexpr std::array<std::array<float, 4>, 3> Vertices{{{-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}}};
alignas(256) std::array<std::array<std::uint32_t, 64>, Shaders> Programs{};

struct RegisteredShader {
    Shader shader;
    ShaderUserData userData;
};
RegisteredShader VertexShader{};
std::array<RegisteredShader, Shaders> PixelShaders{};
std::size_t registeredPixels = 0;

void Register(RegisteredShader& registered, const void* code, std::uint32_t bytes, std::uint8_t type) {
    registered.shader.file_header = 0x34333231u;
    registered.shader.version = 0x18u;
    registered.shader.user_data = &registered.userData;
    registered.shader.code = code;
    registered.shader.header_size = sizeof(RegisteredShader);
    registered.shader.shader_size = bytes;
    registered.shader.type = type;
    AgcDriverRegisterShader_nid_postfix(&registered.shader);
}

struct PixelProgram {
    const std::uint32_t* code = nullptr;
    std::uint32_t texel = 0;
    const void* stored = nullptr;
    std::uint32_t word = 0;
};

PixelProgram NewPixelProgram(const void* stored = nullptr) {
    const auto index = registeredPixels++;
    Require(index < Shaders, "the test registers more pixel programs than it has room for");
    auto& code = Programs[index];
    const auto level = static_cast<std::uint32_t>(16u + index * 8u);
    std::size_t at = 0;
    for (std::uint32_t vgpr = 0; vgpr < 4u; ++vgpr) {
        code[at++] = 0x7e0002ffu | ((4u + vgpr) << 17u);
        code[at++] = std::bit_cast<std::uint32_t>(static_cast<float>(level) / 255.0f);
    }
    if (stored != nullptr) {
        code[at++] = 0xe0700000u;
        code[at++] = 0x80000400u;
    }
    code[at++] = 0xf800180fu;
    code[at++] = 0x07060504u;
    code[at++] = 0xbf810000u;
    Register(PixelShaders[index], code.data(), static_cast<std::uint32_t>(at * sizeof(std::uint32_t)), 1);
    return {code.data(), level * 0x01010101u, stored, code[1]};
}

void SetRegister(std::vector<std::uint32_t>& words, std::uint32_t opcode, std::uint32_t offset, std::uint32_t value) {
    words.insert(words.end(), {0xc0010000u | (opcode << 8u), offset, value});
}

std::uint64_t AddressOf(const void* data) {
    return reinterpret_cast<std::uintptr_t>(data);
}

void Submit(std::vector<std::uint32_t>& words) {
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "DCB submission failed");
    AgcDriverWaitIdle_nid_postfix();
}

void Draw(const PixelProgram& program, const void* colorMemory, const void* depthMemory = nullptr, std::uint32_t depthControl = AlwaysWrite, const void* stencilMemory = nullptr) {
    const auto color = AddressOf(colorMemory);
    const auto depth = AddressOf(depthMemory);
    const auto stencil = AddressOf(stencilMemory);
    const auto vertex = AddressOf(VertexCode.data());
    const auto pixel = AddressOf(program.code);
    const auto extent = (Height << 16u) | Width;
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> context{
        {0x2d5, 0x2000},
        {0x1b3, 0x300}, {0x1b4, 0x300}, {0x1b6, 0}, {0x207, 0}, {0x200, depthMemory != nullptr ? depthControl | (stencilMemory != nullptr ? StencilAlways : 0u) : 0u}, {0x203, program.stored != nullptr ? 0x400u : 0u},
        {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
        {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa},
        {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
        {0x206, 0x43f}, {0x204, 0x80000}, {0x205, 0x240},
        {0x8e, program.stored != nullptr ? 0u : 0xfu}, {0x8f, 0xf}, {0x202, 0xcc0010},
        {0x1c4, 0}, {0x1c5, 9}, {0x1c3, 4},
        {0x318, static_cast<std::uint32_t>(color >> 8u)}, {0x390, static_cast<std::uint32_t>(color >> 40u)},
        {0x31b, 0}, {0x31c, 0x8028}, {0x31d, 0}, {0x3b0, ((Width - 1u) << 14u) | (Height - 1u)}, {0x3b8, 0x4dc6c000},
        {0x1e0, 0}, {0x32b, 0},
        {0xc, 0}, {0xd, extent}, {0x81, 0x80000000}, {0x82, extent}, {0x90, 0x80000000}, {0x91, extent}, {0x94, 0x80000000}, {0x95, extent},
        {0x10f, std::bit_cast<std::uint32_t>(Width / 2.0f)}, {0x110, std::bit_cast<std::uint32_t>(Width / 2.0f)},
        {0x111, std::bit_cast<std::uint32_t>(-(Height / 2.0f))}, {0x112, std::bit_cast<std::uint32_t>(Height / 2.0f)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0}, {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)},
        {0x2fe, 0}, {0x302, 0}, {0x306, 0}, {0x30a, 0},
        {0x000, 0}, {0x001, 0}, {0x002, 0}, {0x007, ((Height - 1u) << 16u) | (Width - 1u)},
        {0x008, 0}, {0x009, std::bit_cast<std::uint32_t>(1.0f)}, {0x00a, 0}, {0x00b, 0},
        {0x010, depthMemory != nullptr ? 3u : 0u}, {0x011, stencilMemory != nullptr ? 1u : 0u},
        {0x012, static_cast<std::uint32_t>(depth >> 8u)}, {0x014, static_cast<std::uint32_t>(depth >> 8u)},
        {0x01a, static_cast<std::uint32_t>(depth >> 40u)}, {0x01c, static_cast<std::uint32_t>(depth >> 40u)},
        {0x013, static_cast<std::uint32_t>(stencil >> 8u)}, {0x015, static_cast<std::uint32_t>(stencil >> 8u)},
        {0x01b, static_cast<std::uint32_t>(stencil >> 40u)}, {0x01d, static_cast<std::uint32_t>(stencil >> 40u)},
        {0x10b, stencilMemory != nullptr ? 0x333u : 0u}, {0x10c, 0x00ffff01u}, {0x10d, 0x00ffff01u},
    };
    std::vector<std::uint32_t> words;
    SetRegister(words, SetUconfigReg, 0x242, 4u);
    for (const auto& [offset, value] : context) SetRegister(words, SetContextReg, offset, value);
    SetRegister(words, SetShReg, 0x008, static_cast<std::uint32_t>(pixel >> 8u));
    SetRegister(words, SetShReg, 0x009, static_cast<std::uint32_t>(pixel >> 40u));
    SetRegister(words, SetShReg, 0x00b, program.stored != nullptr ? 4u << 1u : 0u);
    if (program.stored != nullptr) {
        const auto stored = AddressOf(program.stored);
        const std::array<std::uint32_t, 4> buffer{static_cast<std::uint32_t>(stored), static_cast<std::uint32_t>((stored >> 32u) & 0xffffu), 16u, 0x31016facu};
        for (std::uint32_t i = 0; i < buffer.size(); ++i) SetRegister(words, SetShReg, 0x00c + i, buffer[i]);
    }
    SetRegister(words, SetShReg, 0x0c8, static_cast<std::uint32_t>(vertex >> 8u));
    SetRegister(words, SetShReg, 0x0c9, static_cast<std::uint32_t>(vertex >> 40u));
    SetRegister(words, SetShReg, 0x08b, 4u << 1u);
    const auto vertices = AddressOf(Vertices.data());
    const std::array<std::uint32_t, 4> descriptor{static_cast<std::uint32_t>(vertices), static_cast<std::uint32_t>((vertices >> 32u) & 0xffffu) | (16u << 16u), 3u, 0x01016facu};
    for (std::uint32_t i = 0; i < descriptor.size(); ++i) SetRegister(words, SetShReg, 0x08c + i, descriptor[i]);
    words.insert(words.end(), {0xc0012d00u, 3u, 2u});
    Submit(words);
}

void RequireFilled(const Block& memory, std::uint32_t texel, const std::string& what) {
    const ColorTargetLayout layout(Width, Height, ColorTileMode::RenderTarget, 4);
    AgcDriver::Graphics::StorageTexture::FlushPending(AddressOf(memory.data()), BlockBytes, nullptr, "test read-back");
    AgcDriverWaitIdle_nid_postfix();
    std::vector<std::uint32_t> stored(BlockBytes / 4u);
    AgcDriver::GuestMemory::Read(AddressOf(memory.data()), std::as_writable_bytes(std::span(stored)), 1);
    std::size_t wrong = 0;
    std::uint32_t first = texel;
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto value = stored[layout.Offset(x, y) / 4u];
            if (value != texel && wrong++ == 0) first = value;
        }
    }
    char detail[128];
    std::snprintf(detail, sizeof(detail), ": %zu of %u texels are wrong, the first holds 0x%08x, expected 0x%08x", wrong, Width * Height, first, texel);
    Require(wrong == 0, what + detail);
}

unsigned long long Skipped() {
    return AgcDriver::ResultWarningCount(AgcDriver::ResultWarning::DrawNotCompiled);
}

template<typename Work>
unsigned long long WhileShadersWait(Work&& work) {
    AgcDriver::DriverDetail::AwaitLibraryPrebuilds();
    const auto before = Skipped();
    HeldPrebuildPool held;
    held.WaitBlocked();
    work();
    return Skipped() - before;
}

void DrawUntilReady(const PixelProgram& program, const void* color) {
    for (int attempt = 0; attempt < 8; ++attempt) {
        AgcDriver::DriverDetail::AwaitLibraryPrebuilds();
        const auto before = Skipped();
        Draw(program, color);
        if (Skipped() == before) return;
    }
    Require(false, "a draw was still skipped after 8 rounds of background work had finished");
}

struct View {
    std::uint32_t first;
    std::uint32_t last;
};

enum class Surface { Array, PlainArray, Volume, Depth };

AgcDriver::Graphics::State LayerView(Surface surface, const View& view) {
    AgcDriver::Graphics::State state{};
    const auto address = AddressOf(Blocks);
    if (surface == Surface::Depth) {
        AgcDriver::Graphics::DepthTarget depth{};
        depth.extent = {Width, Height};
        depth.format = VK_FORMAT_D32_SFLOAT;
        depth.firstSlice = view.first;
        depth.lastSlice = view.last;
        depth.layers = view.last + 1u - view.first;
        depth.address = address + view.first * AgcDriver::Graphics::DepthPlaneBytes(depth, 4u);
        state.depth = depth;
        state.depthWrite = true;
        return state;
    }
    const std::uint32_t attrib3 = surface == Surface::Array ? 0x4dc6c003u : surface == Surface::Volume ? 0x4ec6c003u : 0x4dc6c000u;
    const AgcDriver::Registers context{
        {0x207, view.first != view.last ? 1u << 18u : 0u}, {0x318, static_cast<std::uint32_t>(address >> 8u)}, {0x390, static_cast<std::uint32_t>(address >> 40u)},
        {0x31b, view.first | (view.last << 13u)}, {0x31c, 0x8028}, {0x31d, 0}, {0x3b0, ((Width - 1u) << 14u) | (Height - 1u)}, {0x3b8, attrib3}, {0x323, 0}, {0x324, 0},
    };
    state.colors.push_back(AgcDriver::Graphics::DecodeColorBuffer(context, 0));
    return state;
}

bool RedrawnThrough(Surface surface, const std::array<View, 3>& views) {
    AgcDriver::DriverDetail::DrawTargetHistory history;
    bool redrawn = false;
    for (std::uint64_t flip = 0; flip < views.size(); ++flip) redrawn = history.Redrawn(LayerView(surface, views[flip]), flip);
    return redrawn;
}

void RunLayerViews() {
    for (const auto& [surface, name] : {std::pair{Surface::Array, "an array target"}, std::pair{Surface::PlainArray, "a target without an array size"}, std::pair{Surface::Volume, "a 3D target"}, std::pair{Surface::Depth, "a depth target"}}) {
        const std::string what = std::string("a layer of ") + name;
        Require(RedrawnThrough(surface, {{{0, 3}, {1, 2}, {2, 2}}}), what + " drawn in the two frames before through views with other first slices counts as a new target");
        Require(!RedrawnThrough(surface, {{{2, 2}, {1, 2}, {0, 3}}}), what + " counts as drawn in the two frames before, but layers beside it were not");
        Require(!RedrawnThrough(surface, {{{0, 1}, {0, 1}, {2, 2}}}), what + " that was never drawn counts as drawn in the two frames before");
    }
}

void Run() {
    auto& redrawn = Blocks[0];
    auto& once = Blocks[1];
    auto& twice = Blocks[2];
    auto& late = Blocks[3];
    auto& stored = Blocks[4];
    auto& depth = Blocks[5];
    auto& stencil = Blocks[6];
    const auto known = NewPixelProgram();
    for (int frame = 0; frame < 3; ++frame) {
        DrawUntilReady(known, redrawn.data());
        Flip();
    }
    RequireFilled(redrawn, known.texel, "a target drawn in every frame with a shader that is ready");

    PixelProgram program;
    const auto withoutTarget = WhileShadersWait([&] {
        program = NewPixelProgram(stored.data());
        Draw(program, redrawn.data(), depth.data(), GreaterEqual);
    });
    Require(withoutTarget == 0, "a draw that writes only a buffer was skipped while its shader was still being prepared");
    std::uint32_t word = 0;
    AgcDriver::GuestMemory::Read(AddressOf(stored.data()), std::as_writable_bytes(std::span(&word, 1u)), 1);
    Require(word == program.word, "a draw that writes only a buffer, whose shader was still being prepared, left " + std::to_string(word) + " there, expected " + std::to_string(program.word));
    RequireFilled(redrawn, known.texel, "a target whose color writes are masked off");
    Flip();

    WhileShadersWait([&] {
        program = NewPixelProgram();
        Draw(program, once.data(), depth.data(), GreaterEqual);
    });
    RequireFilled(once, program.texel, "a target drawn once, whose shader was still being prepared");
    Flip();

    PixelProgram second;
    WhileShadersWait([&] {
        Draw(known, twice.data(), depth.data(), GreaterEqual);
        second = NewPixelProgram();
        Draw(second, twice.data(), depth.data(), GreaterEqual);
    });
    RequireFilled(twice, second.texel, "a target whose second draw in its first frame had a shader that was still being prepared");
    Flip();
    WhileShadersWait([&] {
        second = NewPixelProgram();
        Draw(second, twice.data(), depth.data(), GreaterEqual);
    });
    RequireFilled(twice, second.texel, "a target whose second draw came after a flip and had a shader that was still being prepared");

    for (int frame = 0; frame < 2; ++frame) {
        Draw(known, redrawn.data());
        Flip();
    }
    for (const bool tested : {false, true}) {
        const auto waited = WhileShadersWait([&] {
            program = NewPixelProgram();
            Draw(program, redrawn.data(), tested ? depth.data() : nullptr, AlwaysTest);
        });
        const std::string what = std::string("a draw ") + (tested ? "whose depth test always passes" : "without a depth test") + " into a target drawn in the two frames before";
        Require(waited == 0, what + " was skipped while its shader was still being prepared");
        RequireFilled(redrawn, program.texel, what);
        Flip();
    }
    Draw(known, redrawn.data());
    const auto skipped = WhileShadersWait([&] {
        program = NewPixelProgram();
        Draw(program, redrawn.data(), depth.data(), GreaterEqual);
    });
    Require(skipped == 1, "a draw into a target drawn in the two frames before, whose shader was still being prepared, was not skipped (" + std::to_string(skipped) + " skipped draws)");
    RequireFilled(redrawn, known.texel, "a target drawn in the two frames before, whose new draw was skipped");
    DrawUntilReady(program, redrawn.data());
    RequireFilled(redrawn, program.texel, "a target drawn in the two frames before, once the shader was ready");

    WhileShadersWait([&] {
        program = NewPixelProgram();
        Draw(program, redrawn.data(), depth.data(), GreaterEqual, stencil.data());
    });
    RequireFilled(redrawn, program.texel, "a target drawn in the two frames before, beside a stencil plane that was never drawn");

    WhileShadersWait([&] {
        program = NewPixelProgram();
        Draw(program, redrawn.data(), depth.data(), GreaterEqualWrite);
    });
    RequireFilled(redrawn, program.texel, "a target drawn in the two frames before, beside a depth target that was never drawn");

    Draw(known, late.data());
    Flip();
    Draw(known, late.data());
    const auto lateAfter = [&](int flips) {
        for (int frame = 0; frame < flips; ++frame) Flip();
        return WhileShadersWait([&] {
            program = NewPixelProgram();
            Draw(program, late.data(), depth.data(), GreaterEqual);
        });
    };
    Require(lateAfter(8) == 1, "a draw into a target last drawn 8 flips ago, whose shader was still being prepared, was not skipped");
    RequireFilled(late, known.texel, "a target last drawn 8 flips ago, whose new draw was skipped");
    Require(lateAfter(9) == 0, "a draw into a target last drawn 9 flips ago was skipped");
    RequireFilled(late, program.texel, "a target last drawn 9 flips ago, whose shader was still being prepared");
    Require(lateAfter(1) == 0, "a draw into a target drawn in one frame after a pause of 9 flips was skipped");
    RequireFilled(late, program.texel, "a target drawn in one frame after a pause of 9 flips, whose shader was still being prepared");
}

}

int main() {
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        Require(AgcDriver::DriverDetail::AsyncDrawCompile(), "this test runs with APS5_ASYNC_DRAW_COMPILE=1");
        std::vector<std::byte> storage((BlockCount + 1u) * BlockBytes);
        Blocks = reinterpret_cast<Block*>((reinterpret_cast<std::uintptr_t>(storage.data()) + BlockBytes - 1u) & ~std::uintptr_t{BlockBytes - 1u});
        for (std::size_t index = 0; index < BlockCount; ++index) Blocks[index].fill(index + 1u < BlockCount ? Untouched : 0u);
        {
            GuestAllocations::Mutation mutation;
            mutation.Add(Blocks, BlockCount * BlockBytes, true, true, true);
        }
        RegisterAcceptedFlips();
        Register(VertexShader, VertexCode.data(), sizeof(VertexCode), 2);
        RunLayerViews();
        Run();
        try { AgcDriverShutdown_nid_postfix(); } catch (const std::exception&) {}
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
