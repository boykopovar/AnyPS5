#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 64;
constexpr std::uint32_t Inputs = 4;
constexpr std::uint32_t Results = 9;
constexpr std::uint32_t Stride = 16;
constexpr std::uint32_t Groups = 1024;
constexpr std::uint32_t Rows = Groups * Threads;
constexpr std::uint32_t Zero = 0x80u;
constexpr std::uint32_t Half = 0xf0u;
constexpr std::uint32_t One = 0xf2u;
constexpr std::uint32_t Product = 8;
std::vector<std::uint32_t> Input(Rows * Inputs);
std::vector<std::uint32_t> Output(Rows * Stride);

constexpr std::array<const char*, Results> Names{
    "v_min_f32 0.5", "v_max_f32 0", "v_max_f32 1.0", "v_min3_f32 v6, 0.5", "v_med3_f32 0.5, 1.0", "v_max3_f32 v6, 1.0", "low half of v_cvt_pkrtz_f16_f32", "high half of v_cvt_pkrtz_f16_f32", "v_cmp_eq_u32 1.0",
};

struct NanResult {
    std::uint32_t index;
    std::uint32_t bits;
};

constexpr std::array<NanResult, 6> NanResults{{{0u, 0x3f000000u}, {1u, 0u}, {2u, 0x3f800000u}, {4u, 0x3f000000u}, {6u, 0u}, {7u, 0u}}};

constexpr std::uint32_t Vgpr(std::uint32_t index) {
    return 0x100u | index;
}

constexpr std::uint32_t Unary(std::uint32_t opcode, std::uint32_t destination, std::uint32_t source) {
    return 0x7e000000u | (destination << 17u) | (opcode << 9u) | source;
}

constexpr std::uint32_t Binary(std::uint32_t opcode, std::uint32_t destination, std::uint32_t source0, std::uint32_t source1) {
    return (opcode << 25u) | (destination << 17u) | (source1 << 9u) | source0;
}

constexpr std::array<std::uint32_t, 64> MakeCode(bool storeProduct) {
    std::array<std::uint32_t, 64> code{};
    std::size_t size = 0;
    const auto add = [&](std::uint32_t word) { code[size++] = word; };
    const auto ternary = [&](std::uint32_t opcode, std::uint32_t destination, std::uint32_t source1, std::uint32_t source2) {
        add(0xd4000000u | (opcode << 16u) | destination);
        add(Vgpr(Product) | (source1 << 9u) | (source2 << 18u));
    };
    for (const std::uint32_t word : {0x34020084u, 0x34060086u, 0x8f098a08u, 0x8f0a8c08u, 0x4a020209u, 0x4a06060au, 0xe0381000u, 0x80000401u, 0xbf8c3f70u}) add(word);
    add(Binary(0x08u, Product, Vgpr(4u), 5u));
    add(Binary(0x0fu, 10u, Half, Product));
    add(Binary(0x10u, 11u, Zero, Product));
    add(Binary(0x10u, 12u, One, Product));
    ternary(0x151u, 13u, Vgpr(6u), Half);
    ternary(0x157u, 14u, Half, One);
    ternary(0x154u, 15u, Vgpr(6u), One);
    add(Binary(0x2fu, 16u, Vgpr(Product), 6u));
    add(Binary(0x2fu, 17u, Vgpr(6u), Product));
    add(Binary(0x16u, 17u, 0x90u, 17u));
    for (const std::uint32_t half : {16u, 17u}) {
        add(Unary(0x0bu, half, Vgpr(half)));
        add(0xd5038000u | half);
        add(Half | (Vgpr(half) << 9u));
    }
    add(0x7d840000u | (Product << 9u) | One);
    add(Binary(0x01u, 18u, Zero, 6u));
    add(Unary(0x01u, 19u, storeProduct ? Vgpr(Product) : Zero));
    add(Unary(0x01u, 20u, Zero));
    add(Unary(0x01u, 21u, Zero));
    for (std::uint32_t block = 0; block < 3u; ++block) {
        add(0xe0781000u | (block * 16u));
        add(0x80010003u | ((10u + block * 4u) << 8u));
    }
    add(0xbf810000u);
    return code;
}

alignas(256) constexpr std::array<std::uint32_t, 64> DroppedCode = MakeCode(false);
alignas(256) constexpr std::array<std::uint32_t, 64> ObservedCode = MakeCode(true);

struct Mode {
    const char* name;
    ShaderRecompiler::ShaderFloatMode floatMode;
};

constexpr std::array<Mode, 4> Modes{{
    {"f32 denormals flushed", {0xc0u, true, false, false}},
    {"f32 denormals flushed, ieee", {0xc0u, true, true, false}},
    {"f32 denormals kept", {0xf0u, true, false, false}},
    {"f32 denormals kept, ieee", {0xf0u, true, true, false}},
}};

constexpr std::array<std::uint32_t, 28> Specials{
    0x00000000u, 0x80000000u, 0x00000001u, 0x80000001u, 0x007fffffu, 0x00800000u, 0x3f800000u, 0xbf800000u, 0x3f000000u, 0xbf000000u, 0x3e800000u, 0x40000000u, 0x7f7fffffu, 0xff7fffffu,
    0x7f800000u, 0xff800000u, 0x7f800001u, 0xff800001u, 0x7fa00000u, 0xffbfffffu, 0x7fc00000u, 0xffc00000u, 0x7fc01234u, 0xffd55555u, 0x7fffffffu, 0xffffffffu, 0x38800000u, 0x477fe000u,
};

std::uint64_t Seed = 0x9e3779b97f4a7c15ull;

std::uint32_t Next() {
    Seed += 0x9e3779b97f4a7c15ull;
    std::uint64_t z = Seed;
    z = (z ^ (z >> 30u)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27u)) * 0x94d049bb133111ebull;
    return static_cast<std::uint32_t>(z ^ (z >> 31u));
}

std::uint32_t Operand() {
    const std::uint32_t choice = Next();
    if ((choice & 3u) == 0u) return Specials[(choice >> 2u) % Specials.size()];
    if ((choice & 3u) == 1u) return 0x7f800000u | Next();
    return (Next() & 0x80ffffffu) | ((0x3au + (choice >> 2u) % 9u) << 24u);
}

std::size_t NanTests(std::span<const std::uint32_t> words) {
    std::set<std::uint32_t> infinities;
    std::size_t tests = 0;
    for (std::size_t offset = 5; offset < words.size();) {
        const auto count = words[offset] >> spv::WordCountShift;
        Require(count != 0u && count <= words.size() - offset, "f32 unused NaN payloads: malformed SPIR-V");
        const auto opcode = words[offset] & spv::OpCodeMask;
        if (opcode == spv::OpConstant && count == 4u && words[offset + 3u] == 0x7f800000u) infinities.insert(words[offset + 2u]);
        if (opcode == spv::OpIsNan || (opcode == spv::OpFUnordNotEqual && words[offset + 3u] == words[offset + 4u]) || (opcode == spv::OpUGreaterThan && infinities.contains(words[offset + 4u]))) ++tests;
        offset += count;
    }
    return tests;
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        std::vector<std::uint32_t> userData(8, 0u);
        const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
        const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
        std::copy(input.begin(), input.end(), userData.begin());
        std::copy(output.begin(), output.end(), userData.begin() + 4);
        const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {true, false, false}, false, 1};
        const auto compile = [&](std::span<const std::uint32_t> code, const Mode& mode) {
            const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
            ShaderRecompiler::RecompileRequest request{
                {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
                {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
                device->Target(),
                {0, 0, 0, 128}
            };
            request.useCache = false;
            request.context.floatMode = mode.floatMode;
            return ShaderRecompiler::Recompile(request);
        };
        const auto run = [&](const auto& result, std::span<const std::uint32_t> code, std::uint32_t unwritten) {
            std::ranges::fill(Output, unwritten);
            device->Dispatch(result, Groups, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
            device->WaitIdle();
            return Output;
        };

        std::uint64_t nanProducts = 0u;
        for (const auto& mode : Modes) {
            const auto dropped = compile(DroppedCode, mode);
            const auto observed = compile(ObservedCode, mode);
            const auto droppedTests = NanTests(dropped.spirv.Words());
            const auto observedTests = NanTests(observed.spirv.Words());
            if (!mode.floatMode.ieeeMode) Require(droppedTests < observedTests, std::string("f32 unused NaN payloads: ") + mode.name + ": " + std::to_string(droppedTests) + " NaN tests are left when nothing stores the product, " + std::to_string(observedTests) + " when it is stored");
            for (std::uint32_t& word : Input) word = Operand();
            const auto droppedOutput = run(dropped, DroppedCode, 0xdeadbeefu);
            const auto observedOutput = run(observed, ObservedCode, 0xfeedfaceu);
            for (std::uint32_t row = 0; row < Rows; ++row) {
                const std::uint32_t* operands = &Input[row * Inputs];
                const bool nan = std::isnan(std::bit_cast<float>(observedOutput[row * Stride + Results]));
                nanProducts += nan ? 1u : 0u;
                if (nan && !mode.floatMode.ieeeMode) {
                    for (const auto& [index, bits] : NanResults) Require(observedOutput[row * Stride + index] == bits, std::string("f32 unused NaN payloads: ") + mode.name + ": " + Names[index] + " of a NaN is " + Hex(observedOutput[row * Stride + index]));
                }
                for (std::uint32_t index = 0; index < Results; ++index) {
                    const std::uint32_t actual = droppedOutput[row * Stride + index];
                    const std::uint32_t expected = observedOutput[row * Stride + index];
                    if (actual != expected) Require(false, std::string("f32 unused NaN payloads: ") + mode.name + ": " + Names[index] + " of " + Hex(operands[0]) + " * " + Hex(operands[1]) + " with v6=" + Hex(operands[2]) + " v7=" + Hex(operands[3]) + " is " + Hex(actual) + ", expected " + Hex(expected));
                }
            }
        }
        Require(nanProducts > Rows / 4u, "f32 unused NaN payloads: too few products were NaN");
        std::printf("f32 unused NaN payloads tests passed (%u results, %llu NaN products)\n", static_cast<unsigned>(Modes.size() * Rows * Results), static_cast<unsigned long long>(nanProducts));
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
