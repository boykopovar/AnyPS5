#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "Optimization/ResourceProgram.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Words = 128;
constexpr std::uint32_t ResultWord = 10;
constexpr std::uint32_t Size = 16;
constexpr std::uint32_t Levels = 5;
constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Format8888UNorm = 56;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t Type2DArray = 13;
constexpr std::uint32_t Wrapped = 0;
constexpr std::uint32_t Mirrored = 1;
constexpr std::uint32_t LastTexel = 2;
constexpr std::uint32_t Border = 6;

using Offset = std::array<std::int32_t, 2>;
constexpr std::array<Offset, 8> Offsets{{{31, 0}, {-32, 0}, {8, 0}, {15, -16}, {5, 9}, {-9, -9}, {3, -2}, {-8, 7}}};
constexpr Offset FixedOffset{-12, 9};

constexpr std::uint32_t Packed(const Offset& offset) {
    return (static_cast<std::uint32_t>(offset[0]) & 0x3fu) | ((static_cast<std::uint32_t>(offset[1]) & 0x3fu) << 8u);
}

alignas(256) std::array<std::uint32_t, Threads * Words> Buffer{};
alignas(256) std::array<std::uint8_t, 16384> Texels{};
alignas(256) std::array<std::byte, Width * Size * 4> Pixels{};

alignas(256) constexpr std::array<std::uint32_t, 6> VertexCode{
    0xe0382000, 0x80000005, 0xbf8c3f70, 0xf80008cf, 0x03020100, 0xbf810000,
};

constexpr std::array<std::array<float, 4>, 3> Triangle{{{-1.0f, -1.0f, 0.5f, 1.0f}, {3.0f, -1.0f, 0.5f, 1.0f}, {-1.0f, 3.0f, 0.5f, 1.0f}}};

enum Opcode : std::uint32_t { SampleDO = 0x32, SampleDClO = 0x33, SampleO = 0x30, SampleClO = 0x31, SampleBO = 0x35, SampleLO = 0x34, SampleLzO = 0x37, Gather4LzO = 0x57 };

struct Assembler {
    std::vector<std::uint32_t> words;
    std::uint32_t result = ResultWord;

    void Load(std::uint32_t vgpr, std::uint32_t word) {
        words.insert(words.end(), {0xe0301000u | (word * 4u), 0x80000001u | (vgpr << 8u)});
    }

    void Move(std::uint32_t vgpr, std::uint32_t literal) {
        words.insert(words.end(), {0x7e0002ffu | (vgpr << 17u), literal});
    }

    void Image(Opcode opcode, std::uint32_t address, std::uint32_t data, std::uint32_t dmask = 0xfu, bool array = false) {
        words.insert(words.end(), {(array ? 0xf0000028u : 0xf0000008u) | (static_cast<std::uint32_t>(opcode) << 18u) | (dmask << 8u), 0x00610000u | (data << 8u) | address});
    }

    void Sample(Opcode opcode, std::uint32_t address, std::uint32_t dmask = 0xfu) {
        Image(opcode, address, 12u, dmask);
        for (std::uint32_t component = 0; component < 4u; ++component, ++result) {
            words.insert(words.end(), {0xe0701000u | (result * 4u), 0x80000001u | ((12u + component) << 8u)});
        }
    }
};

std::vector<std::uint32_t> ComputeCode() {
    Assembler code;
    code.words.push_back(0x34020089u);
    for (const auto& [vgpr, word] : std::initializer_list<std::pair<std::uint32_t, std::uint32_t>>{{21, 0}, {22, 1}, {30, 7}, {31, 0}, {32, 1}, {34, 7}, {35, 2}, {36, 3}, {37, 4}, {40, 7}, {41, 5}, {42, 6}, {43, 6}, {44, 5}, {45, 2}, {46, 3}, {51, 2}, {52, 3}, {53, 4}, {54, 7}, {55, 8}, {56, 9}}) code.Load(vgpr, word);
    code.words.push_back(0xbf8c3f70u);
    for (const auto& offset : Offsets) {
        code.Move(20u, Packed(offset));
        code.Sample(SampleLzO, 20u);
    }
    code.Sample(SampleLzO, 30u);
    code.Sample(SampleLO, 34u);
    code.Sample(SampleO, 54u);
    code.Sample(SampleDO, 40u);
    code.Move(50u, Packed(FixedOffset));
    code.Sample(SampleLO, 50u);
    code.Sample(Gather4LzO, 30u, 0x2u);
    code.Sample(Gather4LzO, 30u, 0x4u);
    code.words.push_back(0xbf810000u);
    return code.words;
}

std::vector<std::uint32_t> PixelCode(Opcode opcode, const std::optional<Offset>& offset, float bias, bool array, float shift) {
    Assembler code;
    code.words.insert(code.words.end(), {0xbefe0a7eu, 0x100a0010u, 0x100c0210u, 0x060a0affu, std::bit_cast<std::uint32_t>(shift)});
    if (offset) code.Move(4u, Packed(*offset));
    else code.words.insert(code.words.end(), {0x7e081100u, 0x36080881u, 0x4a080887u});
    if (opcode == SampleBO) {
        code.words.insert(code.words.end(), {0x7e0e0306u, 0x7e0c0305u});
        code.Move(5u, std::bit_cast<std::uint32_t>(bias));
    }
    if (opcode == SampleClO) code.Move(7u, std::bit_cast<std::uint32_t>(1.0f));
    if (opcode == SampleLO) code.Move(7u, std::bit_cast<std::uint32_t>(bias));
    if (array) code.Move(7u, 0u);
    if (opcode == SampleDClO) {
        code.words.insert(code.words.end(), {0x7e120305u, 0x7e140306u});
        const auto step = std::bit_cast<std::uint32_t>(1.0f / Size);
        for (const auto& [vgpr, value] : std::initializer_list<std::pair<std::uint32_t, std::uint32_t>>{{5u, step}, {6u, 0u}, {7u, 0u}, {8u, step}, {11u, std::bit_cast<std::uint32_t>(1.0f)}}) code.Move(vgpr, value);
    }
    code.Image(opcode, 4u, 9u, 0xfu, array);
    code.words.insert(code.words.end(), {0xbf8c3f70u, 0xf800180fu, 0x0c0b0a09u, 0xbf810000u});
    return code.words;
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t stride, std::uint32_t count) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), count, stride == 0u ? 0x31016facu : 0x01016facu};
}

std::array<std::uint32_t, 8> TextureDescriptor(std::uint32_t type = Type2D) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(Texels.data()));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format8888UNorm << 20u) | (((Size - 1u) & 3u) << 30u),
        ((Size - 1u) >> 2u) | ((Size - 1u) << 14u),
        0xfacu | ((Levels - 1u) << 16u) | (type << 28u),
        0u,
        (Levels - 1u) << 4u,
        0u,
        0u,
    };
}

std::array<std::uint32_t, 4> SamplerDescriptor(std::uint32_t clamp, float bias, std::uint32_t maxLod = 0xfffu) {
    const auto fixedBias = static_cast<std::uint32_t>(static_cast<std::int32_t>(bias * 256.0f)) & 0x3fffu;
    return {clamp | (clamp << 3u), maxLod << 12u, (1u << 26u) | fixedBias, 0u};
}

void FillTexture() {
    const auto mips = AgcDriver::Graphics::ComputeMipLayout(AgcDriver::Graphics::TextureTileMode::kLinear, Format8888UNorm, Size, Size, Levels);
    Require(AgcDriver::Graphics::ComputeSurfaceSize(mips, 1) <= Texels.size(), "image sample offset range: the mip chain does not fit the texel storage");
    Texels.fill(0xeeu);
    for (std::uint32_t level = 0; level < Levels; ++level) {
        const auto& mip = mips[level];
        for (std::uint32_t y = 0; y < mip.height; ++y) {
            for (std::uint32_t x = 0; x < mip.width; ++x) {
                auto* texel = &Texels[mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes + x * 4u];
                texel[0] = static_cast<std::uint8_t>(level + 1u);
                texel[1] = static_cast<std::uint8_t>(x + 1u);
                texel[2] = static_cast<std::uint8_t>(y + 1u);
                texel[3] = 255u;
            }
        }
    }
}

std::optional<std::int32_t> Address(std::int32_t index, std::int32_t extent, std::uint32_t clamp) {
    if (clamp == Wrapped) return ((index % extent) + extent) % extent;
    if (clamp == Mirrored) {
        const auto period = ((index % (2 * extent)) + 2 * extent) % (2 * extent);
        return period < extent ? period : 2 * extent - 1 - period;
    }
    if (clamp == Border && (index < 0 || index >= extent)) return std::nullopt;
    return std::clamp(index, 0, extent - 1);
}

std::array<std::uint32_t, 4> Texel(std::uint32_t level, std::int32_t x, std::int32_t y, const Offset& offset, std::uint32_t clamp) {
    const auto extent = static_cast<std::int32_t>(Size >> level);
    const auto column = Address(x + offset[0], extent, clamp);
    const auto row = Address(y + offset[1], extent, clamp);
    if (!column || !row) return {0u, 0u, 0u, 0u};
    return {level + 1u, static_cast<std::uint32_t>(*column) + 1u, static_cast<std::uint32_t>(*row) + 1u, 255u};
}

std::int32_t ThreadX(std::uint32_t tid, std::uint32_t level) {
    return static_cast<std::int32_t>((tid * 7u + 3u) % (Size >> level));
}

std::int32_t ThreadY(std::uint32_t tid, std::uint32_t level) {
    return static_cast<std::int32_t>((tid * 5u + 1u) % (Size >> level));
}

std::uint32_t ImplicitLevel(const ShaderRecompiler::SpirvTarget& target, float samplerBias) {
    return samplerBias == 0.0f && TargetHasCapability(target, spv::CapabilityComputeDerivativeGroupLinearKHR) ? 1u : 0u;
}

std::int32_t QuadX(std::uint32_t tid, std::uint32_t level) {
    return static_cast<std::int32_t>((tid / 4u) % ((Size >> level) - 1u) + (tid & 1u));
}

std::int32_t QuadY(std::uint32_t tid, std::uint32_t level) {
    return static_cast<std::int32_t>((tid / 4u * 2u + 1u) % ((Size >> level) - 1u) + ((tid >> 1u) & 1u));
}

void FillInput(float samplerBias, float overshoot, std::uint32_t implicitLevel) {
    Buffer.fill(0xdeadbeefu);
    const auto centre = [](std::int32_t texel, std::uint32_t level) { return std::bit_cast<std::uint32_t>((static_cast<float>(texel) + 0.5f) / static_cast<float>(Size >> level)); };
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const std::array<std::uint32_t, ResultWord> input{centre(ThreadX(tid, 0u), 0u), centre(ThreadY(tid, 0u), 0u), centre(ThreadX(tid, 1u), 1u), centre(ThreadY(tid, 1u), 1u), std::bit_cast<std::uint32_t>(1.0f - samplerBias + overshoot), std::bit_cast<std::uint32_t>(std::exp2(overshoot - samplerBias) * 2.0f / Size), 0u, Packed(Offsets[tid % Offsets.size()]), centre(QuadX(tid, implicitLevel), implicitLevel), centre(QuadY(tid, implicitLevel), implicitLevel)};
        std::copy(input.begin(), input.end(), Buffer.begin() + tid * Words);
    }
}

void RequireTexel(const std::string& label, const std::array<std::uint32_t, 4>& read, const std::array<std::uint32_t, 4>& expected) {
    if (read == expected) return;
    std::string text = label + " read";
    for (const auto value : read) text += " " + std::to_string(value);
    text += ", expected";
    for (const auto value : expected) text += " " + std::to_string(value);
    Require(false, text);
}

void RunCompute(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, std::uint32_t clamp, const std::string& label, std::vector<std::uint32_t>* spirv = nullptr, float samplerBias = 0.0f, float overshoot = 0.0f) {
    alignas(256) std::array<std::uint32_t, 256> code{};
    const auto words = ComputeCode();
    Require(words.size() <= code.size(), "image sample offset range: the compute program does not fit");
    std::copy(words.begin(), words.end(), code.begin());
    const auto program = std::span<const std::uint32_t>(code).first(words.size());
    const auto implicitLevel = ImplicitLevel(target, samplerBias);
    FillInput(samplerBias, overshoot, implicitLevel);
    std::vector<std::uint32_t> userData(16, 0u);
    const auto buffer = BufferDescriptor(Buffer.data(), 0u, static_cast<std::uint32_t>(Buffer.size() * 4u));
    const auto texture = TextureDescriptor();
    const auto sampler = SamplerDescriptor(clamp, samplerBias, overshoot == 0.0f ? 0xfffu : 0x100u);
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 12);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(program)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), program, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    if (spirv != nullptr) {
        const auto prepared = ShaderRecompiler::PrepareShader(request);
        const auto words = ShaderRecompiler::GetPreparedArtifact(*prepared).spirv.Words();
        spirv->assign(words.begin(), words.end());
        return;
    }
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();

    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        std::uint32_t word = tid * Words + ResultWord;
        const auto read = [&] {
            std::array<std::uint32_t, 4> values{};
            for (auto& value : values) value = static_cast<std::uint32_t>(std::lround(std::bit_cast<float>(Buffer[word++]) * 255.0f));
            return values;
        };
        const auto check = [&](const std::string& name, std::uint32_t level, const Offset& offset) {
            RequireTexel(label + " " + name + " (" + std::to_string(offset[0]) + ", " + std::to_string(offset[1]) + ") thread " + std::to_string(tid), read(), Texel(level, ThreadX(tid, level), ThreadY(tid, level), offset, clamp));
        };
        const auto computed = Offsets[tid % Offsets.size()];
        for (const auto& offset : Offsets) check("image_sample_lz_o constant", 0u, offset);
        check("image_sample_lz_o computed", 0u, computed);
        check("image_sample_l_o computed", 1u, computed);
        RequireTexel(label + " image_sample_o computed thread " + std::to_string(tid), read(), Texel(implicitLevel, QuadX(tid, implicitLevel), QuadY(tid, implicitLevel), computed, clamp));
        check("image_sample_d_o computed", 1u, computed);
        check("image_sample_l_o constant", 1u, FixedOffset);
        for (const std::uint32_t component : {1u, 2u}) {
            const auto x = ThreadX(tid, 0u);
            const auto y = ThreadY(tid, 0u);
            const std::array<std::array<std::int32_t, 2>, 4> footprint{{{x, y + 1}, {x + 1, y + 1}, {x + 1, y}, {x, y}}};
            std::array<std::uint32_t, 4> expected{};
            for (std::uint32_t index = 0; index < 4u; ++index) expected[index] = Texel(0u, footprint[index][0], footprint[index][1], computed, clamp)[component];
            RequireTexel(label + " image_gather4_lz_o component " + std::to_string(component) + " thread " + std::to_string(tid), read(), expected);
        }
    }
}

void Draw(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, std::span<const std::uint32_t> pixelCode, float scale, std::uint32_t clamp, float samplerBias, std::uint32_t maxLod, bool array) {
    Pixels.fill(std::byte{0xcd});
    std::vector<std::uint32_t> vertexUserData(4, 0u);
    const auto vertexBuffer = BufferDescriptor(Triangle.data(), 16u, static_cast<std::uint32_t>(Triangle.size()));
    std::copy(vertexBuffer.begin(), vertexBuffer.end(), vertexUserData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> vertexMemory{{{reinterpret_cast<std::uintptr_t>(VertexCode.data()), std::as_bytes(std::span(VertexCode))}}};
    ShaderRecompiler::RecompileRequest vertex{
        {ShaderStage::Vertex, reinterpret_cast<std::uintptr_t>(VertexCode.data()), VertexCode, 0, {}},
        {64, 0, vertexUserData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, vertexMemory},
        target,
        {0, 0, 0, 64}
    };
    vertex.useCache = false;
    const auto vertexResult = ShaderRecompiler::Recompile(vertex);
    const auto vertexPush = static_cast<std::uint32_t>(vertexResult.pushConstants.size());

    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.wave32 = false;
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    pixel.posX = true;
    pixel.posY = true;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    std::vector<std::uint32_t> pixelUserData(24, 0u);
    const auto texture = TextureDescriptor(array ? Type2DArray : Type2D);
    const auto sampler = SamplerDescriptor(clamp, samplerBias, maxLod);
    std::copy(texture.begin(), texture.end(), pixelUserData.begin() + 4);
    std::copy(sampler.begin(), sampler.end(), pixelUserData.begin() + 12);
    pixelUserData[16] = std::bit_cast<std::uint32_t>(scale);
    const std::array<ShaderRecompiler::MemoryRegion, 1> pixelMemory{{{reinterpret_cast<std::uintptr_t>(pixelCode.data()), std::as_bytes(pixelCode)}}};
    ShaderRecompiler::RecompileRequest fragment{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(pixelCode.data()), pixelCode, 0, {}},
        {64, 0, pixelUserData, std::nullopt, pixel, std::nullopt, pixelMemory},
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
    state.stages = {AgcDriver::Graphics::ShaderPath::Vertex, 0u, 64u, 64u, std::nullopt, std::nullopt};
    state.color = {reinterpret_cast<std::uintptr_t>(Pixels.data()), {Width, Size}, VK_FORMAT_R8G8B8A8_UNORM, Pixels.size(), 0xe4u};
    state.colors = {state.color};
    state.hasColorTarget = true;
    state.renderExtent = {Width, Size};
    state.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    state.viewport = {0, 0, static_cast<float>(Width), static_cast<float>(Size), 0, 1};
    state.negativeOneToOne = false;
    state.scissor = {{0, 0}, {Width, Size}};
    state.cullMode = VK_CULL_MODE_NONE;
    state.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    state.blend.colorWriteMask = 15;
    state.blends = {state.blend};
    state.blendConstants = {};
    const AgcDriver::Pm4::DrawParameters draw{0, static_cast<std::uint32_t>(Triangle.size()), 0, 1, 0, false};
    device.Draw(state, draw, shaders);
    device.WaitIdle();
}

struct PixelCase {
    Opcode opcode;
    const char* name;
    float scale;
    float bias;
    std::uint32_t level;
    float samplerBias = 0.0f;
    bool computed = false;
    std::uint32_t maxLod = 0xfffu;
    bool array = false;
    float shift = 0.0f;
};

void RunCases(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, std::uint32_t clamp, const std::string& label, const std::vector<PixelCase>& cases);

void RunBiasClamp(AgcDriver::VulkanDevice& device, ShaderRecompiler::SpirvTarget target) {
    target.texelOffsetLimits.maxLodBias = 4.0f;
    RunCases(device, target, LastTexel, "bias limit 4:", {
        {SampleBO, "image_sample_b_o computed bias 5", 0.0625f / Size, 5.0f, 0u, 0.0f, true},
        {SampleBO, "image_sample_b_o computed bias 3 sampler bias 2", 0.0625f / Size, 3.0f, 0u, 2.0f, true},
    });
    RunCases(device, target, Wrapped, "bias limit 4, wrapped:", {
        {SampleBO, "image_sample_b_o computed NaN bias", 2.0f / Size, std::numeric_limits<float>::quiet_NaN(), 1u, 0.0f, true},
        {SampleBO, "image_sample_b_o bias -20 sampler bias 17", 1.0f / Size, -20.0f, 1u, 17.0f},
        {SampleLO, "image_sample_l_o NaN LOD sampler bias 16 max LOD 1", 2.0f / Size, std::numeric_limits<float>::quiet_NaN(), 1u, 16.0f, false, 0x100u},
        {SampleO, "image_sample_o computed below a texel edge", 2.0f / Size * (1.0f - 1.0f / 65536.0f), 0.0f, 0u, 0.0f, true, 0u},
        {SampleO, "image_sample_o point rounded two texels apart", 1.25f / Size, 0.0f, 0u, 0.0f, false, 0xfffu, false, 0.125f / Size},
        {SampleO, "image_sample_o 2d array", 2.0f / Size, 0.0f, 1u, 0.0f, false, 0xfffu, true},
        {SampleO, "image_sample_o computed 2d array", 2.0f / Size, 0.0f, 1u, 0.0f, true, 0xfffu, true},
    });
}

void RunPixel(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, std::uint32_t clamp, const std::string& label) {
    std::vector<PixelCase> cases{
        {SampleO, "image_sample_o", 1.0f / Size, 0.0f, 0u},
        {SampleO, "image_sample_o", 2.0f / Size, 0.0f, 1u},
        {SampleBO, "image_sample_b_o", 1.0f / Size, 0.0f, 0u},
        {SampleBO, "image_sample_b_o", 2.0f / Size, 0.0f, 1u},
        {SampleBO, "image_sample_b_o bias 2 magnified", 0.125f / Size, 2.0f, 0u},
        {SampleBO, "image_sample_b_o bias -2 minified", 10.0f / Size, -2.0f, 1u},
        {SampleBO, "image_sample_b_o bias -2 minified max LOD 1", 10.0f / Size, -2.0f, 1u, 0.0f, false, 0x100u},
        {SampleBO, "image_sample_b_o computed bias -2 minified max LOD 1", 10.0f / Size, -2.0f, 1u, 0.0f, true, 0x100u},
        {SampleO, "image_sample_o sampler bias 16", 1.0f / (32768.0f * Size), 0.0f, 1u, 16.0f},
        {SampleBO, "image_sample_b_o sampler bias 16", 1.0f / (32768.0f * Size), 0.0f, 1u, 16.0f},
        {SampleO, "image_sample_o computed", 1.0f / Size, 0.0f, 0u, 0.0f, true},
        {SampleO, "image_sample_o computed", 2.0f / Size, 0.0f, 1u, 0.0f, true},
        {SampleBO, "image_sample_b_o computed bias 1", 0.5f / Size, 1.0f, 0u, 0.0f, true},
    };
    if (TargetHasCapability(target, spv::CapabilityMinLod)) {
        cases.push_back({SampleClO, "image_sample_cl_o clamp 1", 1.0f / Size, 0.0f, 1u});
        cases.push_back({SampleDClO, "image_sample_d_cl_o clamp 1", 1.0f / Size, 0.0f, 1u});
    }
    RunCases(device, target, clamp, label, cases);
}

void RunCases(AgcDriver::VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, std::uint32_t clamp, const std::string& label, const std::vector<PixelCase>& cases) {
    for (const auto& test : cases) {
        for (const auto& constant : {Offsets[0], Offsets[3], Offsets[6]}) {
            const auto words = PixelCode(test.opcode, test.computed ? std::nullopt : std::optional(constant), test.bias, test.array, test.shift);
            alignas(256) std::array<std::uint32_t, 64> code{};
            Require(words.size() <= code.size(), "image sample offset range: the pixel program does not fit");
            std::copy(words.begin(), words.end(), code.begin());
            Draw(device, target, std::span<const std::uint32_t>(code).first(words.size()), test.scale, clamp, test.samplerBias, test.maxLod, test.array);
            const auto texels = test.scale * static_cast<float>(Size >> test.level);
            const auto shift = test.shift * static_cast<float>(Size >> test.level);
            for (std::uint32_t pixel = 0; pixel < Width * Size; ++pixel) {
                const auto x = pixel % Width;
                const auto y = pixel / Width;
                const auto offset = test.computed ? Offset{7 + static_cast<std::int32_t>(x & 1u), 0} : constant;
                std::array<std::uint32_t, 4> read{};
                for (std::uint32_t component = 0; component < 4u; ++component) read[component] = std::to_integer<std::uint32_t>(Pixels[pixel * 4u + component]);
                const auto texelX = static_cast<std::int32_t>((static_cast<float>(x) + 0.5f) * texels + shift + 1.0f / 512.0f);
                const auto texelY = static_cast<std::int32_t>((static_cast<float>(y) + 0.5f) * texels + 1.0f / 512.0f);
                RequireTexel(label + " " + test.name + " (" + std::to_string(offset[0]) + ", " + std::to_string(offset[1]) + ") level " + std::to_string(test.level) + " pixel " + std::to_string(x) + "," + std::to_string(y), read, Texel(test.level, texelX, texelY, offset, clamp));
            }
        }
    }
}

}

int main(int argc, char** argv) {
    try {
        const std::string mode = argc == 2 ? argv[1] : "";
        Require(argc == 1 || mode == "--wrapped" || mode == "--mirrored" || mode == "--border", "expected no argument or --wrapped, --mirrored or --border");
        const auto clamp = mode == "--wrapped" ? Wrapped : mode == "--mirrored" ? Mirrored : mode == "--border" ? Border : LastTexel;
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!TargetHasCapability(device->Target(), spv::CapabilityImageGatherExtended) || !device->Target().nonConstantImageOffsets) {
            std::puts("skipped, the device has no VK_KHR_maintenance8 and shaderImageGatherExtended");
            return VulkanTestSkipped;
        }
        FillTexture();
        auto narrow = device->Target();
        narrow.texelOffsetLimits = {-8, 7, -8, 7};
        auto wide = device->Target();
        wide.texelOffsetLimits = {};
        if (clamp == LastTexel) {
            std::vector<std::uint32_t> wideSpirv;
            std::vector<std::uint32_t> narrowSpirv;
            RunCompute(*device, narrow, LastTexel, "cached narrow:", &narrowSpirv);
            RunCompute(*device, wide, LastTexel, "cached wide:", &wideSpirv);
            Require(wideSpirv != narrowSpirv, "image sample offset range: the cache returned the narrow module for a wide target");
        }
        for (const auto& [target, name] : {std::pair{device->Target(), std::string("device limits")}, std::pair{narrow, std::string("-8..7 limits")}}) {
            const auto label = name + ", clamp mode " + std::to_string(clamp) + ":";
            RunCompute(*device, target, clamp, label);
            RunPixel(*device, target, clamp, label);
            for (const float bias : {-16.0f, -1.0f}) RunCompute(*device, target, clamp, label + " sampler bias " + std::to_string(bias), nullptr, bias);
            RunCompute(*device, target, clamp, label + " sampler max LOD 1", nullptr, 0.0f, 2.0f);
        }
        if (clamp == LastTexel) RunBiasClamp(*device, narrow);
        std::puts("image sample offset range tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
