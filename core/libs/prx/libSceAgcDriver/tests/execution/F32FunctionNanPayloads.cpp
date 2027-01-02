#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include <algorithm>
#include <array>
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
constexpr std::uint32_t Stride = 16;
constexpr std::uint32_t Groups = 128;
constexpr std::uint32_t Rows = Groups * Threads;
constexpr std::uint32_t Zero = 0x80u;
constexpr std::uint32_t Half = 0xf0u;
constexpr std::uint32_t One = 0xf2u;
constexpr std::uint32_t Product = 8;
constexpr std::uint32_t OfProduct = 9;
constexpr std::uint32_t OfInput = 22;
constexpr std::uint32_t StoredOfProduct = 6;
constexpr std::uint32_t StoredOfInput = 7;
std::vector<std::uint32_t> Input(Rows * Inputs);
std::vector<std::uint32_t> Output(Rows * Stride);

struct Sink {
    const char* name;
    std::uint32_t nanBits;
};

constexpr std::array<Sink, 3> Sinks{{{"v_min_f32 0.5", 0x3f000000u}, {"v_max_f32 0", 0u}, {"v_max_f32 1.0", 0x3f800000u}}};
constexpr std::uint32_t Results = 2u * Sinks.size();

struct Function {
    const char* name;
    std::uint32_t opcode;
    bool eliminated = true;
};

constexpr std::array<Function, 13> Functions{{
    {"v_fract_f32", 0x20u}, {"v_trunc_f32", 0x21u}, {"v_ceil_f32", 0x22u}, {"v_rndne_f32", 0x23u}, {"v_floor_f32", 0x24u}, {"v_exp_f32", 0x25u, false}, {"v_log_f32", 0x27u},
    {"v_rcp_f32", 0x2au}, {"v_rcp_iflag_f32", 0x2bu}, {"v_rsq_f32", 0x2eu}, {"v_sqrt_f32", 0x33u}, {"v_sin_f32", 0x35u}, {"v_cos_f32", 0x36u},
}};

constexpr std::uint32_t Vgpr(std::uint32_t index) {
    return 0x100u | index;
}

constexpr std::uint32_t Unary(std::uint32_t opcode, std::uint32_t destination, std::uint32_t source) {
    return 0x7e000000u | (destination << 17u) | (opcode << 9u) | source;
}

constexpr std::uint32_t Binary(std::uint32_t opcode, std::uint32_t destination, std::uint32_t source0, std::uint32_t source1) {
    return (opcode << 25u) | (destination << 17u) | (source1 << 9u) | source0;
}

struct alignas(256) Program {
    std::array<std::uint32_t, 64> words{};
};

Program MakeProgram(std::uint32_t function, bool storeFunction) {
    Program program;
    std::size_t size = 0;
    const auto add = [&](std::uint32_t word) { program.words.at(size++) = word; };
    for (const std::uint32_t word : {0x34020084u, 0x34060086u, 0x8f098a08u, 0x8f0a8c08u, 0x4a020209u, 0x4a06060au, 0xe0381000u, 0x80000401u, 0xbf8c3f70u}) add(word);
    add(Binary(0x08u, Product, Vgpr(4u), 5u));
    add(Unary(function, OfProduct, Vgpr(Product)));
    add(Unary(function, OfInput, Vgpr(6u)));
    std::uint32_t destination = 10u;
    for (const auto value : {OfProduct, OfInput}) {
        add(Binary(0x0fu, destination++, Half, value));
        add(Binary(0x10u, destination++, Zero, value));
        add(Binary(0x10u, destination++, One, value));
    }
    add(Unary(0x01u, 10u + StoredOfProduct, storeFunction ? Vgpr(OfProduct) : Zero));
    add(Unary(0x01u, 10u + StoredOfInput, storeFunction ? Vgpr(OfInput) : Zero));
    for (std::uint32_t block = 0; block < 2u; ++block) {
        add(0xe0781000u | (block * 16u));
        add(0x80010003u | ((10u + block * 4u) << 8u));
    }
    add(0xbf810000u);
    return program;
}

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

bool IsNan(std::uint32_t bits) {
    return (bits & 0x7fffffffu) > 0x7f800000u;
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
        Require(count != 0u && count <= words.size() - offset, "f32 function NaN payloads: malformed SPIR-V");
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

        std::uint64_t nans = 0u;
        std::vector<std::string> failures;
        for (const auto& function : Functions) {
            const auto droppedProgram = MakeProgram(function.opcode, false);
            const auto observedProgram = MakeProgram(function.opcode, true);
            for (const auto& mode : Modes) {
                const std::string where = std::string(function.name) + ", " + mode.name + ": ";
                const auto fail = [&] {
                    const auto dropped = compile(droppedProgram.words, mode);
                    const auto observed = compile(observedProgram.words, mode);
                    const auto droppedTests = NanTests(dropped.spirv.Words());
                    const auto observedTests = NanTests(observed.spirv.Words());
                    if (function.eliminated && !mode.floatMode.ieeeMode && droppedTests >= observedTests) return std::to_string(droppedTests) + " NaN tests are left when nothing stores the results, " + std::to_string(observedTests) + " when they are stored";
                    for (std::uint32_t& word : Input) word = Operand();
                    const auto droppedOutput = run(dropped, droppedProgram.words, 0xdeadbeefu);
                    const auto observedOutput = run(observed, observedProgram.words, 0xfeedfaceu);
                    for (std::uint32_t row = 0; row < Rows; ++row) {
                        const std::uint32_t* operands = &Input[row * Inputs];
                        const std::array<bool, 2> nan{IsNan(observedOutput[row * Stride + StoredOfProduct]), IsNan(observedOutput[row * Stride + StoredOfInput])};
                        if (IsNan(operands[2]) && !nan[1]) return "of " + Hex(operands[2]) + " is " + Hex(observedOutput[row * Stride + StoredOfInput]);
                        if ((IsNan(operands[0]) || IsNan(operands[1])) && !nan[0]) return "of the product " + Hex(operands[0]) + " * " + Hex(operands[1]) + " is " + Hex(observedOutput[row * Stride + StoredOfProduct]);
                        nans += (nan[0] ? 1u : 0u) + (nan[1] ? 1u : 0u);
                        for (std::uint32_t index = 0; index < Results; ++index) {
                            const auto& sink = Sinks[index % Sinks.size()];
                            const bool ofInput = index >= Sinks.size();
                            const std::string source = ofInput ? Hex(operands[2]) : Hex(operands[0]) + " * " + Hex(operands[1]);
                            const std::uint32_t actual = droppedOutput[row * Stride + index];
                            const std::uint32_t expected = observedOutput[row * Stride + index];
                            if (nan[ofInput ? 1u : 0u] && !mode.floatMode.ieeeMode && expected != sink.nanBits) return std::string(sink.name) + " of the NaN from " + source + " is " + Hex(expected);
                            if (actual != expected) return std::string(sink.name) + " after " + source + " is " + Hex(actual) + " when nothing stores the results, " + Hex(expected) + " when they are stored";
                        }
                    }
                    return std::string{};
                };
                const auto failure = fail();
                if (!failure.empty()) failures.push_back(where + failure);
            }
        }
        for (const auto& failure : failures) std::cerr << failure << '\n';
        Require(failures.empty(), "f32 function NaN payloads: " + std::to_string(failures.size()) + " cases failed");
        Require(nans > Rows * Functions.size(), "f32 function NaN payloads: too few results were NaN");
        std::printf("f32 function NaN payloads tests passed (%u results, %llu NaNs)\n", static_cast<unsigned>(Functions.size() * Modes.size() * Rows * Results), static_cast<unsigned long long>(nans));
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
