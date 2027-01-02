#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 64;
constexpr std::uint32_t Selectors = 7;
constexpr std::uint32_t ModifierSets = 4;
constexpr std::uint32_t Placements = 19;
constexpr std::uint32_t MaxCases = Selectors * ModifierSets;
constexpr std::uint32_t Garbage = 0xa5c3960fu;
constexpr std::uint32_t KeepDenormals = 0xf0u;

enum class Operand { Bits32, Half, Pair };

struct Opcode {
    std::uint32_t id;
    Operand source;
    bool halfResult;
    bool modifiers;
    const char* name;
};

constexpr std::array Opcodes{
    Opcode{0x01u, Operand::Bits32, false, false, "v_mov_b32"},
    Opcode{0x05u, Operand::Bits32, false, true, "v_cvt_f32_i32"},
    Opcode{0x06u, Operand::Bits32, false, true, "v_cvt_f32_u32"},
    Opcode{0x07u, Operand::Bits32, false, true, "v_cvt_u32_f32"},
    Opcode{0x08u, Operand::Bits32, false, true, "v_cvt_i32_f32"},
    Opcode{0x0au, Operand::Bits32, true, true, "v_cvt_f16_f32"},
    Opcode{0x0bu, Operand::Half, false, true, "v_cvt_f32_f16"},
    Opcode{0x0cu, Operand::Bits32, false, true, "v_cvt_rpi_i32_f32"},
    Opcode{0x0du, Operand::Bits32, false, true, "v_cvt_flr_i32_f32"},
    Opcode{0x0eu, Operand::Bits32, false, true, "v_cvt_off_f32_i4"},
    Opcode{0x11u, Operand::Bits32, false, true, "v_cvt_f32_ubyte0"},
    Opcode{0x12u, Operand::Bits32, false, true, "v_cvt_f32_ubyte1"},
    Opcode{0x13u, Operand::Bits32, false, true, "v_cvt_f32_ubyte2"},
    Opcode{0x14u, Operand::Bits32, false, true, "v_cvt_f32_ubyte3"},
    Opcode{0x20u, Operand::Bits32, false, true, "v_fract_f32"},
    Opcode{0x21u, Operand::Bits32, false, true, "v_trunc_f32"},
    Opcode{0x22u, Operand::Bits32, false, true, "v_ceil_f32"},
    Opcode{0x23u, Operand::Bits32, false, true, "v_rndne_f32"},
    Opcode{0x24u, Operand::Bits32, false, true, "v_floor_f32"},
    Opcode{0x25u, Operand::Bits32, false, true, "v_exp_f32"},
    Opcode{0x27u, Operand::Bits32, false, true, "v_log_f32"},
    Opcode{0x2au, Operand::Bits32, false, true, "v_rcp_f32"},
    Opcode{0x2bu, Operand::Bits32, false, true, "v_rcp_iflag_f32"},
    Opcode{0x2eu, Operand::Bits32, false, true, "v_rsq_f32"},
    Opcode{0x33u, Operand::Bits32, false, true, "v_sqrt_f32"},
    Opcode{0x35u, Operand::Bits32, false, true, "v_sin_f32"},
    Opcode{0x36u, Operand::Bits32, false, true, "v_cos_f32"},
    Opcode{0x37u, Operand::Bits32, false, true, "v_not_b32"},
    Opcode{0x38u, Operand::Bits32, false, true, "v_bfrev_b32"},
    Opcode{0x39u, Operand::Bits32, false, true, "v_ffbh_u32"},
    Opcode{0x3au, Operand::Bits32, false, true, "v_ffbl_b32"},
    Opcode{0x3bu, Operand::Bits32, false, true, "v_ffbh_i32"},
    Opcode{0x3fu, Operand::Bits32, false, true, "v_frexp_exp_i32_f32"},
    Opcode{0x40u, Operand::Bits32, false, true, "v_frexp_mant_f32"},
    Opcode{0x50u, Operand::Half, true, true, "v_cvt_f16_u16"},
    Opcode{0x51u, Operand::Half, true, true, "v_cvt_f16_i16"},
    Opcode{0x52u, Operand::Half, true, true, "v_cvt_u16_f16"},
    Opcode{0x53u, Operand::Half, true, true, "v_cvt_i16_f16"},
    Opcode{0x54u, Operand::Half, true, true, "v_rcp_f16"},
    Opcode{0x55u, Operand::Half, true, true, "v_sqrt_f16"},
    Opcode{0x56u, Operand::Half, true, true, "v_rsq_f16"},
    Opcode{0x57u, Operand::Half, true, true, "v_log_f16"},
    Opcode{0x58u, Operand::Half, true, true, "v_exp_f16"},
    Opcode{0x59u, Operand::Half, true, true, "v_frexp_mant_f16"},
    Opcode{0x5au, Operand::Half, true, true, "v_frexp_exp_i16_f16"},
    Opcode{0x5bu, Operand::Half, true, true, "v_floor_f16"},
    Opcode{0x5cu, Operand::Half, true, true, "v_ceil_f16"},
    Opcode{0x5du, Operand::Half, true, true, "v_trunc_f16"},
    Opcode{0x5eu, Operand::Half, true, true, "v_rndne_f16"},
    Opcode{0x5fu, Operand::Half, true, true, "v_fract_f16"},
    Opcode{0x60u, Operand::Half, true, true, "v_sin_f16"},
    Opcode{0x61u, Operand::Half, true, true, "v_cos_f16"},
    Opcode{0x62u, Operand::Pair, true, false, "v_sat_pk_u8_i16"},
    Opcode{0x63u, Operand::Half, true, true, "v_cvt_norm_i16_f16"},
    Opcode{0x64u, Operand::Half, true, true, "v_cvt_norm_u16_f16"},
};

struct Case {
    std::uint32_t source;
    bool extend;
    bool negate;
    bool absolute;
    std::uint32_t destination;
    std::uint32_t unused;
};

alignas(256) std::array<std::uint32_t, Threads * (MaxCases + 1u)> Input{};
alignas(256) std::array<std::uint32_t, Threads * MaxCases * 2u> Output{};

std::uint32_t FieldWidth(std::uint32_t selector) {
    return selector < 4u ? 8u : selector < 6u ? 16u : 32u;
}

std::uint32_t FieldOffset(std::uint32_t selector) {
    return selector < 4u ? selector * 8u : selector == 5u ? 16u : 0u;
}

std::uint32_t FieldMask(std::uint32_t selector) {
    return 0xffffffffu >> (32u - FieldWidth(selector));
}

std::uint32_t Extended(std::uint32_t field, std::uint32_t selector) {
    return (field >> (FieldWidth(selector) - 1u)) != 0u ? field | ~FieldMask(selector) : field;
}

std::uint32_t Selected(std::uint32_t value, const Case& test, Operand operand) {
    const auto field = (value >> FieldOffset(test.source)) & FieldMask(test.source);
    auto result = test.extend ? Extended(field, test.source) : field;
    const auto sign = operand == Operand::Half ? 0x8000u : 0x80000000u;
    if (test.absolute) result &= ~sign;
    if (test.negate) result ^= sign;
    return result;
}

std::uint32_t Placed(std::uint32_t result, const Case& test) {
    if (test.destination == 6u) return result;
    const auto offset = FieldOffset(test.destination);
    const auto field = result & FieldMask(test.destination);
    if (test.unused == 1u) return Extended(field, test.destination) << offset;
    return (field << offset) | (test.unused == 2u ? Garbage & ~(FieldMask(test.destination) << offset) : 0u);
}

std::vector<Case> CasesFor(const Opcode& opcode, std::uint32_t seed) {
    std::vector<Case> cases;
    auto placement = seed;
    for (std::uint32_t source = 0; source < Selectors; ++source) {
        const auto signs = 1u + (seed + source) % 3u;
        for (std::uint32_t set = 0; set < (opcode.modifiers ? ModifierSets : 2u); ++set, ++placement) {
            const auto choice = placement % Placements;
            const auto modified = set < 2u ? 0u : signs;
            cases.push_back({source, (set & 1u) != 0u, (modified & 1u) != 0u, (modified & 2u) != 0u, choice / 3u, choice % 3u});
        }
    }
    return cases;
}

std::uint32_t LaneValue(std::uint32_t lane) {
    constexpr std::array<std::uint32_t, 20> special{
        0x00000000u, 0x80000000u, 0x3f800000u, 0xbf800000u, 0x7f800000u, 0xff800000u, 0x7fc00000u, 0x7f7fffffu, 0x00800000u, 0x3c00bc00u,
        0x7bff4248u, 0x7c00fc00u, 0x7e00fe01u, 0x04008400u, 0x80ff7f01u, 0xffffffffu, 0x40490fdbu, 0x3e80be80u, 0x02000100u, 0x4b7f4b80u,
    };
    if (lane < special.size()) return special[lane];
    auto value = lane * 0x9e3779b9u;
    value = (value ^ (value >> 15u)) * 0x85ebca6bu;
    return value ^ (value >> 13u);
}

void CheckDecode() {
    for (const auto& opcode : Opcodes) {
        const auto word = 0x7e0a00f9u | (opcode.id << 9u);
        const auto throws = [&](std::uint32_t modifier) {
            const std::array<std::uint32_t, 2> words{word, modifier};
            try {
                static_cast<void>(ShaderRecompiler::DecodeRdnaInstruction(0u, words, 0u));
            } catch (const std::invalid_argument&) {
                return true;
            }
            return false;
        };
        for (std::uint32_t source = 0; source < 8u; ++source) {
            for (std::uint32_t destination = 0; destination < 8u; ++destination) {
                for (std::uint32_t unused = 0; unused < 4u; ++unused) {
                    const bool reserved = source == 7u || destination == 7u || unused == 3u;
                    Require(throws(4u | (destination << 8u) | (unused << 11u) | (source << 16u)) == reserved,
                        std::string(opcode.name) + " src0_sel " + std::to_string(source) + " dst_sel " + std::to_string(destination) +
                        " dst_unused " + std::to_string(unused) + (reserved ? " must be refused" : " must decode"));
                }
            }
        }
    }
}

void Run(AgcDriver::VulkanDevice& device, const Opcode& opcode, std::uint32_t seed, std::uint32_t waveSize, std::uint32_t floatMode) {
    const auto cases = CasesFor(opcode, seed);
    const auto count = static_cast<std::uint32_t>(cases.size());
    Require(count <= MaxCases, "too many cases");
    const auto columns = count + 1u;
    for (std::uint32_t lane = 0; lane < Threads; ++lane) {
        const auto value = LaneValue(lane);
        Input[lane * columns] = value;
        for (std::uint32_t index = 0; index < count; ++index) Input[lane * columns + 1u + index] = Selected(value, cases[index], opcode.source);
    }
    Output.fill(0xdeadbeefu);

    constexpr std::uint32_t Garbled = 0x7e0002ffu;
    std::vector<std::uint32_t> words{0x160200ffu, columns * 4u, 0x160400ffu, count * 8u, 0xe0301000u, 0x80000401u};
    for (std::uint32_t index = 0; index < count; ++index) {
        const auto& test = cases[index];
        const auto modifier = 4u | (test.destination << 8u) | (test.unused << 11u) | (test.source << 16u) | (test.extend ? 1u << 19u : 0u) |
            (test.negate ? 1u << 20u : 0u) | (test.absolute ? 1u << 21u : 0u);
        words.insert(words.end(), {
            0xe0301000u | ((1u + index) * 4u), 0x80000601u, 0xbf8c0000u,
            Garbled | (5u << 17u), Garbage, 0x7e0000f9u | (5u << 17u) | (opcode.id << 9u), modifier,
            Garbled | (7u << 17u), Garbage, 0x7e000100u | (7u << 17u) | (opcode.id << 9u) | 6u,
            0xe0701000u | (index * 8u), 0x80010502u, 0xe0701000u | (index * 8u + 4u), 0x80010702u,
        });
    }
    words.push_back(0xbf810000u);

    std::vector<std::uint32_t> userData(8u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(sizeof(Input)));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const std::span<const std::uint32_t> code(words);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {waveSize, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(), {0, 0, 0, 128}
    };
    request.context.floatMode = ShaderRecompiler::ShaderFloatMode{floatMode, true, false, false};
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();

    for (std::uint32_t lane = 0; lane < Threads; ++lane) {
        for (std::uint32_t index = 0; index < count; ++index) {
            const auto& test = cases[index];
            const auto actual = Output[(lane * count + index) * 2u];
            const auto plain = Output[(lane * count + index) * 2u + 1u];
            const auto expected = Placed(opcode.halfResult ? plain & 0xffffu : plain, test);
            Require(actual == expected, std::string(opcode.name) + " wave" + std::to_string(waveSize) + " float mode " + Hex(floatMode) + " lane " +
                std::to_string(lane) + " source " + Hex(LaneValue(lane)) + " src0_sel " + std::to_string(test.source) + " sext " +
                std::to_string(test.extend) + " neg " + std::to_string(test.negate) + " abs " + std::to_string(test.absolute) + " dst_sel " +
                std::to_string(test.destination) + " dst_unused " + std::to_string(test.unused) + " is " + Hex(actual) + ", expected " + Hex(expected) +
                " from the plain result " + Hex(plain) + " of " + Hex(Selected(LaneValue(lane), test, opcode.source)));
        }
    }
}

}

int main(int argc, char** argv) {
    try {
        CheckDecode();
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Require(argc == 1 || (argc == 2 && std::string(argv[1]) == "wave64"), "expected no argument or wave64");
        const bool wave64 = argc == 2;
        std::uint32_t seed = wave64 ? 7u : 0u;
        for (const auto& opcode : Opcodes) {
            Run(*device, opcode, seed, wave64 ? 64u : 32u, wave64 ? 0u : KeepDenormals);
            seed += 5u;
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
