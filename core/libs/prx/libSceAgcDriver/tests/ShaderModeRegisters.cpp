#include "ControlFlow/GraphBuilder.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "Recompiler.hpp"
#include "Translation/InstructionTranslator.hpp"
#include "BdaAbi.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace ShaderRecompiler;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

IrProgram translate(std::span<const std::uint32_t> code, std::optional<ShaderFloatMode> mode, std::uint32_t waveSize = 32, bool float64 = false) {
    const auto decoded = RdnaInstructionDecoder{}.Decode(code);
    const auto graph = GraphBuilder{}.Build(decoded);
    const ShaderComputeInputInfo compute{};
    TranslateOptions options;
    options.stage = ShaderStageKind::Compute;
    options.waveSize = waveSize;
    options.floatMode = mode;
    options.float64 = float64;
    options.inputInfo.compute = &compute;
    return InstructionTranslator{}.Translate(decoded, graph, options);
}

void expectRegister(const IrProgram& program, std::uint32_t index, std::uint32_t expected) {
    const IrValue* value = nullptr;
    for (const auto& block : program.Blocks()) {
        for (const auto* instruction : block->Instructions()) {
            if (instruction->Opcode() != IrOpcode::SetScalarRegister) continue;
            const auto reg = instruction->Argument(0)->Register();
            if (reg.bank == RegisterBank::Scalar && reg.index == index) value = instruction->Argument(1);
        }
    }
    require(value && value->HasImmediate() && value->ImmediateU32() == expected,
            "MODE read into s" + std::to_string(index) + " did not produce " + std::to_string(expected));
}

void expectRejected(std::span<const std::uint32_t> code, std::optional<ShaderFloatMode> mode, std::string_view diagnostic, std::uint32_t pc = 0) {
    try {
        static_cast<void>(translate(code, mode));
    } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        require(message.find(diagnostic) != std::string::npos && message.find("at pc " + std::to_string(pc) + " ") != std::string::npos,
                "unexpected MODE diagnostic: " + message);
        return;
    }
    throw std::runtime_error("unsupported MODE operation was accepted: " + std::string(diagnostic));
}

void verifyReads() {
    constexpr std::array<std::uint32_t, 16> code{
        0xb9140001, 0xb9150801, 0xb9161001, 0xb9171801, 0xb9180041,
        0xb9190841, 0xb91a1041, 0xb91b0081, 0xb91c0881, 0xb91d00c1,
        0xb91e1901, 0xb91f0901, 0xb9200981, 0xb9210141, 0xb92201c1, 0xbf810000
    };
    constexpr std::array<std::uint32_t, 15> offsets{0, 0, 0, 0, 1, 1, 1, 2, 2, 3, 4, 4, 6, 5, 7};
    constexpr std::array<std::uint32_t, 15> masks{1, 3, 7, 15, 1, 3, 7, 1, 3, 1, 15, 3, 3, 1, 1};
    for (const auto waveSize : {32u, 64u}) {
        for (std::uint32_t mode = 0; mode < 256; ++mode) {
            const auto program = translate(code, ShaderFloatMode{mode, true, true, true}, waveSize);
            for (std::uint32_t index = 0; index < offsets.size(); ++index) {
                expectRegister(program, 20 + index, (mode >> offsets[index]) & masks[index]);
            }
        }
        const auto legacy = translate(code, std::nullopt, waveSize);
        for (std::uint32_t index = 0; index < offsets.size(); ++index) expectRegister(legacy, 20 + index, (0xc0u >> offsets[index]) & masks[index]);
    }
}

std::vector<std::uint32_t> opcodeSequence(const IrProgram& program) {
    std::vector<std::uint32_t> sequence;
    for (const auto& block : program.Blocks()) {
        for (const auto* instruction : block->Instructions()) {
            if (instruction->Opcode() != IrOpcode::ControlNop) sequence.push_back(static_cast<std::uint32_t>(instruction->Opcode()));
        }
    }
    return sequence;
}

std::vector<std::uint32_t> interpolationModes(const IrProgram& program) {
    std::vector<std::uint32_t> modes;
    for (const auto& block : program.Blocks()) {
        for (const auto* instruction : block->Instructions()) {
            if (instruction->Opcode() != IrOpcode::FPInterpolateF32) continue;
            const auto* mode = instruction->Argument(3)->Resolve();
            if (mode->HasImmediate()) modes.push_back(mode->ImmediateU32());
        }
    }
    return modes;
}

constexpr std::uint32_t endProgram = 0xbf810000;
constexpr std::uint32_t getregMode = 0xb9141801;
constexpr std::uint32_t vAddF32 = 0x06000300;
constexpr std::uint32_t vMulF32 = 0x10000300;
constexpr std::uint32_t vFractF32 = 0x7e004000;
constexpr std::uint32_t vCvtF32I32 = 0x7e000b00;
constexpr std::uint32_t vCvtF32U32 = 0x7e000d00;
constexpr std::uint32_t vCvtF32F64 = 0x7e001f00;
constexpr std::uint32_t vCvtF16F32 = 0x7e001500;
constexpr std::uint32_t vAddF16 = 0x64000300;
constexpr std::array<std::uint32_t, 2> vDivFmasF32{0xd56f000a, 0x041a0b04};

std::uint32_t roundMode(std::uint32_t value) {
    return 0xbfa40000u | value;
}

std::uint32_t denormMode(std::uint32_t value) {
    return 0xbfa50000u | value;
}

void requireOpcode(std::uint32_t word, RdnaOpcode expected) {
    const std::array<std::uint32_t, 3> code{word, 0u, endProgram};
    const auto decoded = RdnaInstructionDecoder{}.Decode(code);
    require(!decoded.instructions.empty() && decoded.instructions.front().op == expected, "test encoding " + std::to_string(word) + " does not decode to the expected opcode");
}

void verifyEncodings() {
    for (const auto& [word, opcode] : {std::pair{vAddF32, RdnaOpcode::VAddF32}, {vCvtF32I32, RdnaOpcode::VCvtF32I32}, {vCvtF32U32, RdnaOpcode::VCvtF32U32},
                                       {vCvtF16F32, RdnaOpcode::VCvtF16F32}, {vAddF16, RdnaOpcode::VAddF16}, {vMulF32, RdnaOpcode::VMulF32},
                                       {vFractF32, RdnaOpcode::VFractF32}, {roundMode(8), RdnaOpcode::SRoundMode}}) {
        const std::array<std::uint32_t, 2> code{word, endProgram};
        const auto decoded = RdnaInstructionDecoder{}.Decode(code);
        require(decoded.instructions.front().op == opcode, "test encoding " + std::to_string(word) + " does not decode to the expected opcode");
    }
    requireOpcode(0xba801801, RdnaOpcode::SSetregImm32B32);
    const std::array<std::uint32_t, 3> fma{0xd54b000eu, 0x041a0b04u, endProgram};
    require(RdnaInstructionDecoder{}.Decode(fma).instructions.front().op == RdnaOpcode::VFmaF32, "v_fma_f32 encoding does not decode");
    for (const auto& [words, opcode] : {
             std::pair{std::vector<std::uint32_t>{0x0e000300u, endProgram}, RdnaOpcode::VMulLegacyF32},
             std::pair{std::vector<std::uint32_t>{0xd5500000u, 0x040a0300u, endProgram}, RdnaOpcode::VMullitF32},
             std::pair{std::vector<std::uint32_t>{0xd56d6a00u, 0x040a0300u, endProgram}, RdnaOpcode::VDivScaleF32},
             std::pair{std::vector<std::uint32_t>{0xc8000001u, endProgram}, RdnaOpcode::VInterpP1F32},
             std::pair{std::vector<std::uint32_t>{0xc8010002u, endProgram}, RdnaOpcode::VInterpP2F32},
             std::pair{std::vector<std::uint32_t>{0xd7420000u, 0x00020200u, endProgram}, RdnaOpcode::VInterpP1llF16},
             std::pair{std::vector<std::uint32_t>{0xd7430000u, 0x040a0200u, endProgram}, RdnaOpcode::VInterpP1lvF16},
             std::pair{std::vector<std::uint32_t>{0xb9810801u, endProgram}, RdnaOpcode::SSetregB32},
             std::pair{std::vector<std::uint32_t>{0xb9810901u, endProgram}, RdnaOpcode::SSetregB32},
             std::pair{std::vector<std::uint32_t>{0xb9813801u, endProgram}, RdnaOpcode::SSetregB32},
         }) {
        const auto decoded = RdnaInstructionDecoder{}.Decode(words);
        require(decoded.instructions.front().op == opcode, "remaining directed test encoding does not decode to expected opcode");
    }
    const std::array<std::uint32_t, 2> denorm{denormMode(12), endProgram};
    require(RdnaInstructionDecoder{}.Decode(denorm).instructions.front().op == RdnaOpcode::SDenormMode, "s_denorm_mode encoding does not decode");
    const std::array<std::uint32_t, 2> sgpr{0xb9800001, endProgram};
    require(RdnaInstructionDecoder{}.Decode(sgpr).instructions.front().op == RdnaOpcode::SSetregB32, "s_setreg_b32 encoding does not decode");
}

void verifyDynamicWrites() {
    for (const auto instruction : {0xb9800001u, 0xb9801801u, 0xb9800041u, 0xb9801881u}) {
        const ShaderFloatMode mode{0xc0};
        const std::array<std::uint32_t, 2> unused{instruction, endProgram};
        static_cast<void>(translate(unused, mode));
        expectRejected(unused, std::nullopt, "s_setreg_b32");
        const std::array<std::uint32_t, 3> read{instruction, getregMode, endProgram};
        expectRejected(read, mode, "s_getreg_b32", 4);
    }
    for (const auto instruction : {0xb9800101u, 0xb9800901u, 0xb9800981u, 0xb9801901u, 0xb9801881u}) {
        const ShaderFloatMode mode{0xc0};
        const std::array<std::uint32_t, 2> unused{instruction, endProgram};
        static_cast<void>(translate(unused, mode));
    }
    for (const auto instruction : {0xb9800001u, 0xb9800041u, 0xb9800101u, 0xb9800901u, 0xb9801801u, 0xb9801881u, 0xb9801901u}) {
        const std::array<std::uint32_t, 3> used{instruction, vAddF32, endProgram};
        expectRejected(used, ShaderFloatMode{0xc0}, "reads MODE bits", 4);
    }
    for (const auto instruction : {0xb980f801u, 0xb9800201u, 0xb9800241u, 0xb98005c1u}) {
        const std::array<std::uint32_t, 2> code{instruction, endProgram};
        expectRejected(code, std::nullopt, "s_setreg_b32");
        expectRejected(code, ShaderFloatMode{0xc0}, "s_setreg_b32");
    }
    const std::array<std::uint32_t, 2> nonModeSetreg{0xb9800004u, endProgram};
    static_cast<void>(translate(nonModeSetreg, ShaderFloatMode{0xc0}));
}

void verifyDynamicWriteSurvivesPartialOverwrite() {
    constexpr ShaderFloatMode mode{0xc0};
    const std::array<std::uint32_t, 6> code{0xb9801801, 0xba801801, 0, getregMode, vAddF32, endProgram};
    expectRegister(translate(code, mode), 20, 0);
    const std::array<std::uint32_t, 6> partial{0xb9801801, 0xba800801, 0, getregMode, vAddF32, endProgram};
    expectRejected(partial, mode, "s_getreg_b32", 12);
    const std::array<std::uint32_t, 6> split{0xb9801801, 0xba800801, 0, 0xba800881, 0, endProgram};
    static_cast<void>(translate(split, mode));
}

void verifyImmediateWrites() {
    constexpr std::array<std::uint32_t, 4> instructions{0xba801801, 0xba800801, 0xba800881, 0xba800841};
    constexpr std::array<std::uint32_t, 4> masks{15, 3, 12, 6};
    constexpr std::array<std::uint32_t, 4> offsets{0, 0, 2, 1};
    for (std::uint32_t rounding = 0; rounding < 16; ++rounding) {
        for (std::uint32_t value = 0; value < 16; ++value) {
            for (std::uint32_t field = 0; field < instructions.size(); ++field) {
                const std::array<std::uint32_t, 4> code{instructions[field], 0xfffffff0u | value, getregMode, endProgram};
                const ShaderFloatMode mode{0xc0u | rounding};
                const std::uint32_t expected = (rounding & ~masks[field]) | ((value << offsets[field]) & masks[field]);
                expectRegister(translate(code, mode), 20, expected);
            }
        }
    }
    constexpr std::array<std::uint32_t, 3> full{0xba801801, 0, endProgram};
    static_cast<void>(translate(full, std::nullopt));
    constexpr std::array<std::uint32_t, 3> nonzero{0xba801801, 15, endProgram};
    expectRejected(nonzero, std::nullopt, "s_setreg_imm32_b32");
    constexpr std::array<std::uint32_t, 3> otherRegister{0xba801802, 0, endProgram};
    expectRejected(otherRegister, ShaderFloatMode{0xc0}, "s_setreg_imm32_b32");
    for (const auto instruction : {0xba800201u, 0xba800241u, 0xba8005c1u, 0xba80f801u}) {
        const std::array<std::uint32_t, 3> statusWrite{instruction, 1u, endProgram};
        expectRejected(statusWrite, std::nullopt, "s_setreg_imm32_b32");
        expectRejected(statusWrite, ShaderFloatMode{0xc0}, "s_setreg_imm32_b32");
    }
}

void verifyDenormalImmediateWrites() {
    constexpr std::array<std::uint32_t, 3> instructions{0xba801901, 0xba800901, 0xba800981};
    constexpr std::array<std::uint32_t, 3> getregs{0xb91e1901, 0xb91f0901, 0xb9200981};
    constexpr std::array<std::uint32_t, 3> masks{15, 3, 3};
    for (std::uint32_t mode = 0; mode < 256; ++mode) {
        for (std::uint32_t value = 0; value < 16; ++value) {
            for (std::uint32_t field = 0; field < instructions.size(); ++field) {
                const std::array<std::uint32_t, 4> code{instructions[field], 0xfffffff0u | value, getregs[field], endProgram};
                expectRegister(translate(code, ShaderFloatMode{mode}), 30 + field, value & masks[field]);
            }
        }
    }
    constexpr std::array<std::uint32_t, 3> denorm{0xba801901, 12, endProgram};
    static_cast<void>(translate(denorm, std::nullopt));
    constexpr std::array<std::uint32_t, 4> denormThenRead{0xba801901, 12, 0xb9141901u, endProgram};
    expectRegister(translate(denormThenRead, std::nullopt), 20, 12);
    constexpr std::array<std::uint32_t, 2> undeclaredRead{0xb9141901u, endProgram};
    expectRegister(translate(undeclaredRead, std::nullopt), 20, 12);
    constexpr std::array<std::uint32_t, 2> undeclaredByte{0xb9143801u, endProgram};
    expectRegister(translate(undeclaredByte, std::nullopt), 20, 0xc0);
}

void verifyRoundInstruction() {
    for (std::uint32_t rounding = 0; rounding < 16; ++rounding) {
        for (std::uint32_t value = 0; value < 16; ++value) {
            for (const auto upper : {0u, 0x8000u}) {
                const std::array<std::uint32_t, 3> code{roundMode(upper | value), getregMode, endProgram};
                expectRegister(translate(code, ShaderFloatMode{0xc0u | rounding}), 20, value);
            }
        }
    }
    constexpr std::array<std::uint32_t, 2> code{0xbfa40000, endProgram};
    static_cast<void>(translate(code, std::nullopt));
    constexpr std::array<std::uint32_t, 2> nonzero{0xbfa40003, endProgram};
    expectRejected(nonzero, std::nullopt, "s_round_mode");
}

void verifyUnsupportedReads() {
    for (const auto instruction : {0xb9140002u, 0xb9140003u, 0xb9140004u, 0xb9140281u, 0xb91403c1u, 0xb9140401u, 0xb9140581u, 0xb9140dc1u, 0xb9143a01u, 0xb9147801u, 0xb914f801u}) {
        const std::array<std::uint32_t, 2> code{instruction, endProgram};
        expectRejected(code, ShaderFloatMode{0xc0}, "s_getreg_b32");
    }
}

void verifyStatusBitfieldReads() {
    constexpr std::array<std::uint32_t, 8> code{
        0xb9140201, 0xb9150241, 0xb9160a01, 0xb91705c1,
        0xb91809c1, 0xb9194801, 0xb91a11c1, 0xbf810000
    };
    for (const auto waveSize : {32u, 64u}) {
        for (const bool dx10Clamp : {false, true}) {
            for (const bool ieeeMode : {false, true}) {
                for (const bool fp16Overflow : {false, true}) {
                    for (const std::uint32_t mode : {0x00u, 0x55u, 0xc0u, 0xffu}) {
                        const ShaderFloatMode shaderMode{mode, dx10Clamp, ieeeMode, fp16Overflow};
                        const auto program = translate(code, shaderMode, waveSize);
                        const std::uint32_t fullMode = mode | (dx10Clamp ? (1u << 8) : 0u) | (ieeeMode ? (1u << 9) : 0u) | (fp16Overflow ? (1u << 23) : 0u);
                        expectRegister(program, 20, dx10Clamp ? 1u : 0u);
                        expectRegister(program, 21, ieeeMode ? 1u : 0u);
                        expectRegister(program, 22, (fullMode >> 8u) & 3u);
                        expectRegister(program, 23, fp16Overflow ? 1u : 0u);
                        expectRegister(program, 24, (fullMode >> 7u) & 3u);
                        expectRegister(program, 25, fullMode & 0x3ffu);
                        expectRegister(program, 26, (fullMode >> 7u) & 7u);
                    }
                }
            }
        }
        const auto legacy = translate(code, std::nullopt, waveSize);
        constexpr std::uint32_t legacyFullMode = 0xc0u | (1u << 8);
        expectRegister(legacy, 20, 1u);
        expectRegister(legacy, 21, 0u);
        expectRegister(legacy, 22, 1u);
        expectRegister(legacy, 23, 0u);
        expectRegister(legacy, 24, 3u);
        expectRegister(legacy, 25, legacyFullMode);
        expectRegister(legacy, 26, 3u);
    }
}

void verifyDenormalReadsAfterRoundingWrites() {
    constexpr std::array<std::uint32_t, 5> offsets{4, 6, 4, 0, 2};
    constexpr std::array<std::uint32_t, 5> masks{3, 3, 15, 255, 15};
    for (std::uint32_t mode = 0; mode < 256; ++mode) {
        const std::array<std::uint32_t, 5> dynamic{0xb9801801, 0xb9140901, 0xb9150981, 0xb9161901, endProgram};
        const auto unknownRounding = translate(dynamic, ShaderFloatMode{mode});
        for (std::uint32_t index = 0; index < 3; ++index) {
            expectRegister(unknownRounding, 20 + index, (mode >> offsets[index]) & masks[index]);
        }
        for (std::uint32_t rounding = 0; rounding < 16; ++rounding) {
            const std::array<std::uint32_t, 8> immediate{0xba801801, rounding, 0xb9140901, 0xb9150981, 0xb9161901, 0xb9173801, 0xb9181881, endProgram};
            const auto program = translate(immediate, ShaderFloatMode{mode});
            const std::array<std::uint32_t, 7> instruction{roundMode(rounding), 0xb9140901, 0xb9150981, 0xb9161901, 0xb9173801, 0xb9181881, endProgram};
            const auto rounded = translate(instruction, ShaderFloatMode{mode});
            const std::uint32_t expected = (mode & 0xf0u) | rounding;
            for (std::uint32_t index = 0; index < offsets.size(); ++index) {
                expectRegister(program, 20 + index, (expected >> offsets[index]) & masks[index]);
                expectRegister(rounded, 20 + index, (expected >> offsets[index]) & masks[index]);
            }
        }
    }
}

void verifyBranch() {
    for (std::uint32_t rounding = 0; rounding < 16; ++rounding) {
        const ShaderFloatMode mode{0xc0u | rounding};
        std::array<std::uint32_t, 5> code{0xbf840002, 0xba801801, rounding, getregMode, endProgram};
        expectRegister(translate(code, mode), 20, rounding);
        code[2] ^= 1u;
        expectRejected(code, mode, "s_getreg_b32", 12);
    }
}

void verifyDiamond() {
    for (std::uint32_t rounding = 0; rounding < 16; ++rounding) {
        const ShaderFloatMode mode{0xc0u | rounding};
        const std::uint32_t other = rounding ^ 8u;
        const std::array<std::uint32_t, 9> same{0xbf840003, 0xba801801, other, 0xbf820002, 0xba801801, other, getregMode, endProgram, endProgram};
        expectRegister(translate(same, mode), 20, other);
        const std::array<std::uint32_t, 9> differing{0xbf840003, 0xba801801, other, 0xbf820002, 0xba801801, rounding, getregMode, endProgram, endProgram};
        expectRejected(differing, mode, "s_getreg_b32", 24);
        const std::array<std::uint32_t, 9> differingUse{0xbf840003, 0xba801801, 3, 0xbf820002, 0xba801801, 0, vCvtF32I32, endProgram, endProgram};
        if (rounding == 0u) expectRejected(differingUse, mode, "reads MODE bits", 24);
    }
}

void verifyRoundingBeforeDirected32Use() {
    for (const auto instruction : {vCvtF32I32, vCvtF32U32, vCvtF32F64}) {
        for (std::uint32_t rounding = 1; rounding < 4; ++rounding) {
            const std::array<std::uint32_t, 3> runtime{roundMode(rounding), instruction, endProgram};
            const std::array<std::uint32_t, 2> declared{instruction, endProgram};
            const auto converted = opcodeSequence(translate(runtime, ShaderFloatMode{0xc0}));
            require(converted == opcodeSequence(translate(declared, ShaderFloatMode{0xc0u | rounding})), "runtime rounding does not match the declared rounding");
            require(converted != opcodeSequence(translate(declared, ShaderFloatMode{0xc0})), "runtime rounding did not change the conversion");
        }
    }
}

void verifyRoundingRestoredBeforeUse() {
    for (const auto instruction : {vAddF32, vAddF16}) {
        for (std::uint32_t directed = 1; directed < 16; ++directed) {
            const std::array<std::uint32_t, 5> restored{roundMode(directed), roundMode(0), instruction, roundMode(directed), endProgram};
            const std::array<std::uint32_t, 2> plain{instruction, endProgram};
            require(opcodeSequence(translate(restored, ShaderFloatMode{0xc0})) == opcodeSequence(translate(plain, ShaderFloatMode{0xc0})), "restored rounding changed the translation");
        }
    }
}

void verifyUntouchedFieldsStayAccepted() {
    const std::array<std::uint32_t, 4> f16Only{roundMode(8), vAddF32, roundMode(0), endProgram};
    const std::array<std::uint32_t, 2> plain{vAddF32, endProgram};
    require(opcodeSequence(translate(f16Only, ShaderFloatMode{0xc0})) == opcodeSequence(translate(plain, ShaderFloatMode{0xc0})), "f16 rounding changed an f32 operation");
    const std::array<std::uint32_t, 4> f32Only{roundMode(2), vAddF16, roundMode(0), endProgram};
    const std::array<std::uint32_t, 2> plain16{vAddF16, endProgram};
    require(opcodeSequence(translate(f32Only, ShaderFloatMode{0xc0})) == opcodeSequence(translate(plain16, ShaderFloatMode{0xc0})), "f32 rounding changed an f16 operation");
}

void verifyUnmodelledDirectedRounding() {
    for (std::uint32_t directed = 1; directed < 4; ++directed) {
        const std::array<std::uint32_t, 4> f32{roundMode(directed), 0xcc134000u, 0x1c0e0501u, endProgram};
        expectRejected(f32, ShaderFloatMode{0xc0}, "does not model directed rounding", 4);
    }
}

void verifyDirectedF32Arithmetic() {
    for (const auto instruction : {vAddF32, vMulF32}) {
        std::vector<std::vector<std::uint32_t>> modesByRounding;
        for (std::uint32_t rounding = 1; rounding < 4; ++rounding) {
            const std::array<std::uint32_t, 3> runtime{roundMode(rounding), instruction, endProgram};
            const std::array<std::uint32_t, 2> declared{instruction, endProgram};
            const auto lowered = translate(runtime, ShaderFloatMode{0xc0});
            const auto directed = translate(declared, ShaderFloatMode{0xc0u | rounding});
            require(opcodeSequence(lowered) == opcodeSequence(directed), "runtime f32 rounding does not match the declared rounding");
            require(interpolationModes(lowered) == interpolationModes(directed), "runtime f32 rounding emits different interpolation mode constants than the declared rounding");
            require(opcodeSequence(lowered) != opcodeSequence(translate(declared, ShaderFloatMode{0xc0})), "runtime f32 rounding did not change the arithmetic");
            require(!interpolationModes(directed).empty(), "declared directed f32 rounding emits no interpolation mode constant");
            modesByRounding.push_back(interpolationModes(directed));
        }
        require(modesByRounding[0] != modesByRounding[1] && modesByRounding[1] != modesByRounding[2] && modesByRounding[0] != modesByRounding[2],
                "the interpolation mode constants do not follow the declared f32 rounding");
    }
    std::vector<std::vector<std::uint32_t>> fmaModesByRounding;
    for (std::uint32_t rounding = 1; rounding < 4; ++rounding) {
        const std::array<std::uint32_t, 4> runtime{roundMode(rounding), 0xd54b000eu, 0x041a0b04u, endProgram};
        const std::array<std::uint32_t, 3> declared{0xd54b000eu, 0x041a0b04u, endProgram};
        const auto lowered = translate(runtime, ShaderFloatMode{0xc0});
        const auto directed = translate(declared, ShaderFloatMode{0xc0u | rounding});
        require(opcodeSequence(lowered) == opcodeSequence(directed), "runtime f32 fma rounding does not match the declared rounding");
        require(interpolationModes(lowered) == interpolationModes(directed), "runtime f32 fma rounding emits different interpolation mode constants than the declared rounding");
        require(opcodeSequence(lowered) != opcodeSequence(translate(declared, ShaderFloatMode{0xc0})), "runtime f32 fma rounding did not change the arithmetic");
        require(!interpolationModes(directed).empty(), "declared directed f32 fma rounding emits no interpolation mode constant");
        fmaModesByRounding.push_back(interpolationModes(directed));
    }
    require(fmaModesByRounding[0] != fmaModesByRounding[1] && fmaModesByRounding[1] != fmaModesByRounding[2] && fmaModesByRounding[0] != fmaModesByRounding[2],
            "the fma interpolation mode constants do not follow the declared f32 rounding");
}

IrProgram translateWithOptions(std::span<const std::uint32_t> code, const TranslateOptions& baseOptions) {
    const auto decoded = RdnaInstructionDecoder{}.Decode(code);
    const auto graph = GraphBuilder{}.Build(decoded);
    return InstructionTranslator{}.Translate(decoded, graph, baseOptions);
}

void expectRejectedWithOptions(std::span<const std::uint32_t> code, const TranslateOptions& options, std::string_view diagnostic) {
    try {
        static_cast<void>(translateWithOptions(code, options));
    } catch (const std::runtime_error& error) {
        require(std::string(error.what()).find(diagnostic) != std::string::npos, "unexpected diagnostic: " + std::string(error.what()));
        return;
    }
    throw std::runtime_error("expected rejection for diagnostic: " + std::string(diagnostic));
}

void verifyRemainingDirectedF32() {
    constexpr std::uint32_t setUnknownRound32 = 0xb9810801u;
    constexpr std::uint32_t setUnknownDenorm32 = 0xb9810901u;
    constexpr std::uint32_t setUnknownAll32 = 0xb9813801u;
    const auto computeOptions = [](std::optional<ShaderFloatMode> mode, bool denormPreserve = true) {
        static const ShaderComputeInputInfo compute{};
        TranslateOptions options;
        options.stage = ShaderStageKind::Compute;
        options.waveSize = 32;
        options.floatMode = mode;
        options.float32DenormPreserve = denormPreserve;
        options.float64 = true;
        options.inputInfo.compute = &compute;
        return options;
    };
    const auto overflowImmediates = [](const IrProgram& program) {
        std::vector<std::uint32_t> constants;
        for (const auto& block : program.Blocks()) {
            for (const auto* instruction : block->Instructions()) {
                for (std::size_t i = 0; i < instruction->ArgumentCount(); ++i) {
                    const auto* arg = instruction->Argument(i)->Resolve();
                    if (!arg->HasImmediate()) continue;
                    const std::uint32_t value = arg->ImmediateU32();
                    if (value == 0x7f7fffffu || value == 0x7f800000u || value == 0xff7fffffu || value == 0xff800000u) constants.push_back(value);
                }
            }
        }
        return constants;
    };
    for (const auto words : {std::vector<std::uint32_t>{0x0e000300u}, std::vector<std::uint32_t>{0xd5500000u, 0x040a0300u}}) {
        for (const std::uint32_t denorm : {0x00u, 0x10u, 0x20u, 0x30u}) {
            std::vector<std::vector<std::uint32_t>> modesByRounding;
            for (std::uint32_t rounding = 1u; rounding < 4u; ++rounding) {
                std::vector<std::uint32_t> runtime{roundMode(rounding)};
                runtime.insert(runtime.end(), words.begin(), words.end());
                runtime.push_back(endProgram);
                std::vector<std::uint32_t> declared(words.begin(), words.end());
                declared.push_back(endProgram);
                const auto lowered = translateWithOptions(runtime, computeOptions(ShaderFloatMode{denorm, true, true, false}));
                const auto directed = translateWithOptions(declared, computeOptions(ShaderFloatMode{denorm | rounding, true, true, false}));
                require(opcodeSequence(lowered) == opcodeSequence(directed), "runtime rounding disagrees with declared rounding for legacy/mullit f32");
                require(interpolationModes(lowered) == interpolationModes(directed), "runtime interpolation mode disagrees for legacy/mullit f32");
                require(!interpolationModes(directed).empty(), "missing interpolation mode constant for directed legacy/mullit f32");
                modesByRounding.push_back(interpolationModes(directed));
            }
            require(modesByRounding[0] != modesByRounding[1] && modesByRounding[1] != modesByRounding[2] && modesByRounding[0] != modesByRounding[2],
                    "legacy/mullit interpolation modes must distinguish rounding modes");
        }
        std::vector<std::uint32_t> unknownRound{setUnknownRound32};
        unknownRound.insert(unknownRound.end(), words.begin(), words.end());
        unknownRound.push_back(endProgram);
        expectRejectedWithOptions(unknownRound, computeOptions(ShaderFloatMode{0x00u, true, true, false}), "reads MODE bits");
        std::vector<std::uint32_t> unknownDenorm{setUnknownDenorm32};
        unknownDenorm.insert(unknownDenorm.end(), words.begin(), words.end());
        unknownDenorm.push_back(endProgram);
        expectRejectedWithOptions(unknownDenorm, computeOptions(ShaderFloatMode{0x00u, true, true, false}), "reads MODE bits");
        std::vector<std::uint32_t> declaredDenorm1(words.begin(), words.end());
        declaredDenorm1.push_back(endProgram);
        expectRejectedWithOptions(declaredDenorm1, computeOptions(ShaderFloatMode{0x11u, true, true, false}, false), "needs DenormPreserve 32");
    }
    {
        const std::array<std::uint32_t, 2> divScale{0xd56d6a00u, 0x040a0300u};
        for (const std::uint32_t denorm : {0x00u, 0x10u, 0x20u, 0x30u}) {
            std::vector<std::vector<std::uint32_t>> overflowByRounding;
            for (std::uint32_t rounding = 1u; rounding < 4u; ++rounding) {
                const std::array<std::uint32_t, 4> runtime{roundMode(rounding), divScale[0], divScale[1], endProgram};
                const std::array<std::uint32_t, 3> declared{divScale[0], divScale[1], endProgram};
                const auto lowered = translateWithOptions(runtime, computeOptions(ShaderFloatMode{denorm, true, true, false}));
                const auto directed = translateWithOptions(declared, computeOptions(ShaderFloatMode{denorm | rounding, true, true, false}));
                require(opcodeSequence(lowered) == opcodeSequence(directed), "runtime rounding disagrees with declared rounding for v_div_scale_f32");
                require(overflowImmediates(lowered) == overflowImmediates(directed), "runtime overflow constants disagree for v_div_scale_f32");
                overflowByRounding.push_back(overflowImmediates(directed));
            }
            require(overflowByRounding[0] != overflowByRounding[1] && overflowByRounding[1] != overflowByRounding[2] && overflowByRounding[0] != overflowByRounding[2],
                    "v_div_scale_f32 overflow constants must reflect directed rounding");
        }
        const std::array<std::uint32_t, 4> unknownRound{setUnknownRound32, divScale[0], divScale[1], endProgram};
        expectRejectedWithOptions(unknownRound, computeOptions(ShaderFloatMode{0x00u, true, true, false}), "reads MODE bits");
        const std::array<std::uint32_t, 4> declaredDenorm1{roundMode(1), divScale[0], divScale[1], endProgram};
        expectRejectedWithOptions(declaredDenorm1, computeOptions(ShaderFloatMode{0x10u, true, true, false}, false), "needs DenormPreserve 32");
    }
    {
        ShaderPixelInputInfo pixelInfo{};
        pixelInfo.inputNum = 1u;
        pixelInfo.interpolatorSettings[0] = 0x02u;
        const auto pixelOptions = [&](std::optional<ShaderFloatMode> mode, bool fp16 = false) {
            static ShaderPixelInputInfo fp16PixelInfo{};
            fp16PixelInfo.inputNum = 1u;
            fp16PixelInfo.interpolatorSettings[0] = fp16 ? 0x03080000u : 0x02u;
            TranslateOptions options;
            options.stage = ShaderStageKind::Pixel;
            options.waveSize = 32;
            options.floatMode = mode;
            options.float32DenormPreserve = true;
            options.float64 = true;
            options.fragmentShaderBarycentricEnabled = false;
            options.inputInfo.pixel = &fp16PixelInfo;
            return options;
        };
        const std::array<std::uint32_t, 3> p1p2Declared{0xc8000001u, 0xc8010002u, endProgram};
        const auto hostIr = opcodeSequence(translateWithOptions(p1p2Declared, pixelOptions(ShaderFloatMode{0x00u, true, true, false})));
        require(std::find(hostIr.begin(), hostIr.end(), static_cast<std::uint32_t>(IrOpcode::InterpolateHostP1)) != hostIr.end(),
                "round32=0 pixel interpolation should emit InterpolateHostP1");
        const auto perVertexNearest = [&](bool flushDeclared, bool flushToZero) {
            auto options = pixelOptions(ShaderFloatMode{0x00u, true, true, false});
            options.fragmentShaderBarycentricEnabled = true;
            options.float32FlushDeclared = flushDeclared;
            options.float32FlushToZero = flushToZero;
            return opcodeSequence(translateWithOptions(p1p2Declared, options));
        };
        const auto softwareFlush = perVertexNearest(false, false);
        require(perVertexNearest(true, false) == softwareFlush, "per-vertex p1/p2 f32 must flush when the device offers DenormFlushToZero 32 but the module does not declare it");
        require(perVertexNearest(true, true) != softwareFlush, "per-vertex p1/p2 f32 must leave the flush to a module that declares DenormFlushToZero 32");
        std::vector<std::vector<std::uint32_t>> interpModes;
        for (std::uint32_t rounding = 1u; rounding < 4u; ++rounding) {
            const std::array<std::uint32_t, 4> runtime{roundMode(rounding), 0xc8000001u, 0xc8010002u, endProgram};
            const auto lowered = translateWithOptions(runtime, pixelOptions(ShaderFloatMode{0x00u, true, true, false}));
            const auto declared = translateWithOptions(p1p2Declared, pixelOptions(ShaderFloatMode{rounding, true, true, false}));
            const auto loweredIr = opcodeSequence(lowered);
            const auto directedIr = opcodeSequence(declared);
            require(loweredIr == directedIr, "runtime directed p1/p2 f32 does not match declared rounding");
            require(interpolationModes(lowered) == interpolationModes(declared), "runtime directed p1/p2 f32 mode differs from declared rounding");
            require(std::find(directedIr.begin(), directedIr.end(), static_cast<std::uint32_t>(IrOpcode::InterpolateHostP1)) == directedIr.end(),
                    "directed p1/p2 f32 must not emit InterpolateHostP1");
            interpModes.push_back(interpolationModes(declared));
        }
        require(interpModes[0] != interpModes[1] && interpModes[1] != interpModes[2] && interpModes[0] != interpModes[2],
                "directed p1/p2 f32 interpolation modes must distinguish rounding modes");
        const std::array<std::uint32_t, 4> unknownRoundPixel{setUnknownRound32, 0xc8000001u, 0xc8010002u, endProgram};
        expectRejectedWithOptions(unknownRoundPixel, pixelOptions(ShaderFloatMode{0x00u, true, true, false}), "reads MODE bits");
        const std::array<std::uint32_t, 4> unknownDenormPixel{setUnknownDenorm32, 0xc8000001u, 0xc8010002u, endProgram};
        static_cast<void>(translateWithOptions(unknownDenormPixel, pixelOptions(ShaderFloatMode{0x01u, true, true, false})));
        for (const auto& [w0, w1] : {std::pair{0xd7420000u, 0x00020200u}, {0xd7430000u, 0x040a0200u}}) {
            std::vector<std::uint32_t> modesSeen;
            for (std::uint32_t rounding = 1u; rounding < 4u; ++rounding) {
                const std::array<std::uint32_t, 4> runtime{roundMode(rounding), w0, w1, endProgram};
                const std::array<std::uint32_t, 3> declared{w0, w1, endProgram};
                const auto lowered = translateWithOptions(runtime, pixelOptions(ShaderFloatMode{0xf0u, true, true, false}, true));
                const auto directed = translateWithOptions(declared, pixelOptions(ShaderFloatMode{0xf0u | rounding, true, true, false}, true));
                require(interpolationModes(lowered) == interpolationModes(directed) && interpolationModes(directed).size() == 1u,
                        "directed f16->f32 interpolation mode mismatch");
                modesSeen.push_back(interpolationModes(directed).front());
            }
            require(modesSeen[0] == ((1u << InterpolationRound32Shift) | 1u) && modesSeen[1] == ((2u << InterpolationRound32Shift) | 1u) &&
                    modesSeen[2] == ((3u << InterpolationRound32Shift) | 1u),
                    "directed f16->f32 interpolation mode did not encode InterpolationRound32Shift");
        }
        static constexpr std::array<std::uint32_t, 4> capabilities{
            static_cast<std::uint32_t>(spv::CapabilityShader),
            static_cast<std::uint32_t>(spv::CapabilityFloat64),
            static_cast<std::uint32_t>(spv::CapabilityInt64),
            static_cast<std::uint32_t>(spv::CapabilityFragmentBarycentricKHR),
        };
        static constexpr std::array<std::string_view, 1> extensions{"VK_KHR_fragment_shader_barycentric"};
        SpirvTarget target{};
        target.vulkanVersion = (1u << 22u) | (3u << 12u);
        target.spirvVersion = 0x00010500u;
        target.subgroupSize = 32;
        target.supportedCapabilities = capabilities;
        target.supportedExtensions = extensions;
        target.fragmentShaderBarycentricEnabled = true;
        target.hostInterpolationFirst = true;
        target.float32DenormPreserve = true;
        ShaderPixelStageInfo stagePixel{};
        stagePixel.interpolatorCount = 1u;
        stagePixel.interpolatorSettings[0] = 0x02u;
        stagePixel.wave32 = true;
        stagePixel.inputAddr = PixelInputBit(PixelInput::PerspectiveCenter);
        stagePixel.hasPerspectiveCenterVgpr = true;
        stagePixel.targetOutputMode[0] = 4u;
        stagePixel.targetExportMapping[0] = 0xfu;
        const std::array<std::uint32_t, 5> psDraw{0xc8080000u, 0xc8090001u, 0xf800180fu, 0x02020202u, endProgram};
        const std::array<std::uint32_t, 6> psDrawRuntime{roundMode(1), 0xc8080000u, 0xc8090001u, 0xf800180fu, 0x02020202u, endProgram};
        const auto loadsBarycentricBuiltin = [](const RecompileResult& compiled) {
            const auto words = compiled.spirv.Words();
            std::vector<std::uint32_t> barycentricPointers;
            for (std::size_t offset = 5; offset < words.size();) {
                const auto count = words[offset] >> 16u;
                require(count != 0u && count <= words.size() - offset, "invalid SPIR-V instruction size");
                const auto op = static_cast<spv::Op>(words[offset] & 0xffffu);
                if (op == spv::OpDecorate && count == 4u && words[offset + 2u] == spv::DecorationBuiltIn &&
                    (words[offset + 3u] == spv::BuiltInBaryCoordKHR || words[offset + 3u] == spv::BuiltInBaryCoordNoPerspKHR)) {
                    barycentricPointers.push_back(words[offset + 1u]);
                }
                const bool readsPointer = op == spv::OpLoad || op == spv::OpAccessChain || op == spv::OpInBoundsAccessChain;
                if (readsPointer && count >= 4u && std::ranges::find(barycentricPointers, words[offset + 3u]) != barycentricPointers.end()) {
                    if (op == spv::OpLoad) return true;
                    barycentricPointers.push_back(words[offset + 2u]);
                }
                offset += count;
            }
            return false;
        };
        const auto interpolationRounds = [](const RecompileResult& compiled) {
            const auto words = compiled.spirv.Words();
            const std::string_view bytes(reinterpret_cast<const char*>(words.data()), words.size_bytes());
            constexpr std::string_view prefix = "interpolate_f32_mode_";
            std::vector<std::uint32_t> rounds;
            for (auto at = bytes.find(prefix); at != std::string_view::npos; at = bytes.find(prefix, at + 1u)) {
                auto digit = at + prefix.size();
                if (digit >= bytes.size() || bytes[digit] < '0' || bytes[digit] > '9') continue;
                std::uint32_t mode = 0u;
                for (; digit < bytes.size() && bytes[digit] >= '0' && bytes[digit] <= '9'; ++digit) mode = mode * 10u + static_cast<std::uint32_t>(bytes[digit] - '0');
                rounds.push_back((mode >> InterpolationRound32Shift) & 3u);
            }
            return rounds;
        };
        const auto roundsUpOnly = [&](const RecompileResult& compiled) {
            const auto rounds = interpolationRounds(compiled);
            return !rounds.empty() && std::ranges::all_of(rounds, [](std::uint32_t rounding) { return rounding == 1u; });
        };
        RecompileRequest request{{ShaderStage::Fragment, 0x30000, psDraw, 0, {}}, {32, 0, {}, std::nullopt, stagePixel, std::nullopt, {}}, target, {0, 0, 0, 128}, {}, false};
        request.context.floatMode = ShaderFloatMode{0x00u, true, true, false};
        const auto compiledNearest = Recompile(request);
        require(!compiledNearest.barycentricEmulation.active && !loadsBarycentricBuiltin(compiledNearest) && interpolationRounds(compiledNearest).empty() &&
                    std::ranges::any_of(compiledNearest.fragmentParameters, [](const FragmentParameter& parameter) { return !parameter.perVertex; }),
                "round32=0 pixel shader must keep host interpolation");
        request.context.floatMode = ShaderFloatMode{0x01u, true, true, false};
        const auto compiledDirected = Recompile(request);
        require(!compiledDirected.barycentricEmulation.active && loadsBarycentricBuiltin(compiledDirected) && roundsUpOnly(compiledDirected),
                "directed p1/p2 f32 pixel shader must fall back to barycentric builtins on barycentric-capable target");
        request.shader = {ShaderStage::Fragment, 0x31000, psDrawRuntime, 0, {}};
        request.context.floatMode = ShaderFloatMode{0x00u, true, true, false};
        const auto compiledRuntime = Recompile(request);
        require(!compiledRuntime.barycentricEmulation.active && loadsBarycentricBuiltin(compiledRuntime) && roundsUpOnly(compiledRuntime),
                "runtime s_round_mode directed p1/p2 f32 pixel shader must fall back to barycentric builtins");
    }
}

void verifyDirectedF16Conversion() {
    for (const auto instruction : {vCvtF16F32, vAddF16}) {
        for (std::uint32_t rounding = 1; rounding < 4; ++rounding) {
            const std::array<std::uint32_t, 3> runtime{roundMode(rounding << 2u), instruction, endProgram};
            const std::array<std::uint32_t, 2> declared{instruction, endProgram};
            const auto converted = opcodeSequence(translate(runtime, ShaderFloatMode{0xc0}));
            require(converted == opcodeSequence(translate(declared, ShaderFloatMode{0xc0u | (rounding << 2u)})), "runtime f16 rounding does not match the declared rounding");
            require(converted != opcodeSequence(translate(declared, ShaderFloatMode{0xc0})), "runtime f16 rounding did not change the translation");
            const auto flushed = opcodeSequence(translate(runtime, ShaderFloatMode{0x00}));
            require(flushed == opcodeSequence(translate(declared, ShaderFloatMode{rounding << 2u})), "runtime f16 rounding with flushed denormals does not match the declared rounding");
        }
    }
}

void expectF64Rounding(const IrProgram& program, std::uint32_t expected) {
    std::uint32_t found = 0;
    for (const auto& block : program.Blocks()) {
        for (const auto* instruction : block->Instructions()) {
            const auto opcode = instruction->Opcode();
            if (opcode != IrOpcode::FPAddRound64 && opcode != IrOpcode::FPMulRound64 && opcode != IrOpcode::FPFmaRound64) continue;
            const auto* rounding = instruction->Argument(instruction->ArgumentCount() - 1u);
            require(rounding->HasImmediate() && rounding->ImmediateU32() == expected, "runtime f64 rounding did not reach the rounded operation as mode " + std::to_string(expected));
            ++found;
        }
    }
    require(found != 0u, "runtime f64 rounding did not emit a rounded operation");
}

void verifyDirectedF64Arithmetic() {
    struct Form {
        std::uint32_t first;
        std::uint32_t second;
        RdnaOpcode opcode;
    };
    for (const Form& form : {Form{0xd564000au, 0x00020d04u, RdnaOpcode::VAddF64}, Form{0xd565000au, 0x00020d04u, RdnaOpcode::VMulF64}, Form{0xd54c000au, 0x04220d04u, RdnaOpcode::VFmaF64}}) {
        requireOpcode(form.first, form.opcode);
        for (std::uint32_t rounding = 1; rounding < 4; ++rounding) {
            const std::array<std::uint32_t, 4> runtime{roundMode(rounding << 2u), form.first, form.second, endProgram};
            const std::array<std::uint32_t, 3> declared{form.first, form.second, endProgram};
            const auto program = translate(runtime, ShaderFloatMode{0xc0});
            expectF64Rounding(program, rounding);
            const auto rounded = opcodeSequence(program);
            require(rounded == opcodeSequence(translate(declared, ShaderFloatMode{0xc0u | (rounding << 2u)})), "runtime f64 rounding does not match the declared rounding");
            require(rounded != opcodeSequence(translate(declared, ShaderFloatMode{0xc0})), "runtime f64 rounding did not change the arithmetic");
        }
    }
}

void verifyDenormInstruction() {
    for (std::uint32_t mode = 0; mode < 256; ++mode) {
        for (std::uint32_t value = 0; value < 16; ++value) {
            const std::array<std::uint32_t, 3> code{denormMode(value), 0xb9141901, endProgram};
            expectRegister(translate(code, ShaderFloatMode{mode}), 20, value);
        }
    }
    constexpr std::array<std::uint32_t, 2> code{0xbfa5000c, endProgram};
    static_cast<void>(translate(code, std::nullopt));
}

void verifyDenormBeforeUse() {
    for (std::uint32_t denorm = 0; denorm < 16; ++denorm) {
        const std::array<std::uint32_t, 3> runtime{denormMode(denorm), vAddF16, endProgram};
        const std::array<std::uint32_t, 2> declared{vAddF16, endProgram};
        require(opcodeSequence(translate(runtime, ShaderFloatMode{0xc0})) == opcodeSequence(translate(declared, ShaderFloatMode{denorm << 4u})),
                "runtime denormal mode does not match the declared denormal mode");
    }
    const std::array<std::uint32_t, 3> flushAll{denormMode(0), vAddF32, endProgram};
    static_cast<void>(translate(flushAll, ShaderFloatMode{0xf0}));
    for (std::uint32_t denorm = 0; denorm < 4; ++denorm) {
        const std::array<std::uint32_t, 4> add{denormMode(denorm), 0xd8540400, 0x00000304, endProgram};
        static_cast<void>(translate(add, ShaderFloatMode{0xc0}));
        const std::array<std::uint32_t, 4> rtn{denormMode(denorm), 0xd9540400, 0x00000304, endProgram};
        static_cast<void>(translate(rtn, ShaderFloatMode{0xc0}));
    }
}

void verifyDenormDiamond() {
    for (std::uint32_t mode = 0; mode < 256; ++mode) {
        const ShaderFloatMode shaderMode{mode};
        const std::uint32_t other = (mode >> 4u) ^ 3u;
        const std::array<std::uint32_t, 7> same{0xbf840002, denormMode(other), 0xbf820001, denormMode(other), 0xb9141901, endProgram, endProgram};
        expectRegister(translate(same, shaderMode), 20, other);
    }
}

std::pair<std::uint32_t, std::uint32_t> divFmasModes(const IrProgram& program) {
    const IrValue* found = nullptr;
    for (const auto& block : program.Blocks()) {
        for (const auto* instruction : block->Instructions()) {
            if (instruction->Opcode() != IrOpcode::FPFmaScale32) continue;
            require(found == nullptr, "v_div_fmas_f32 emitted more than one FPFmaScale32");
            found = instruction;
        }
    }
    require(found != nullptr && found->ArgumentCount() == 6u && found->Argument(4)->HasImmediate() && found->Argument(5)->HasImmediate(), "v_div_fmas_f32 did not emit FPFmaScale32 with an immediate round mode and flush");
    return {found->Argument(4)->ImmediateU32(), found->Argument(5)->ImmediateU32()};
}

void verifyDivFmasModeFlow() {
    const std::array<std::uint32_t, 3> declared{vDivFmasF32[0], vDivFmasF32[1], endProgram};
    for (std::uint32_t denorm = 0; denorm < 4; ++denorm) {
        for (std::uint32_t rounding = 0; rounding < 4; ++rounding) {
            const std::pair<std::uint32_t, std::uint32_t> expected{rounding, (denorm & 2u) != 0u ? 0u : 1u};
            require(divFmasModes(translate(declared, ShaderFloatMode{(denorm << 4u) | rounding}, 32, true)) == expected, "declared FLOAT_MODE did not reach v_div_fmas_f32");
            const std::array<std::uint32_t, 5> runtime{denormMode(denorm), roundMode(rounding), vDivFmasF32[0], vDivFmasF32[1], endProgram};
            for (const std::uint32_t initial : {0x00u, 0xf3u}) {
                require(divFmasModes(translate(runtime, ShaderFloatMode{initial}, 32, true)) == expected, "s_denorm_mode and s_round_mode did not reach v_div_fmas_f32");
            }
            const std::array<std::uint32_t, 8> same{0xbf840002, denormMode(denorm), 0xbf820001, denormMode(denorm ^ 1u), vDivFmasF32[0], vDivFmasF32[1], endProgram, endProgram};
            require(divFmasModes(translate(same, ShaderFloatMode{0xc0u | rounding}, 32, true)) == expected, "paths that differ only in the f32 input flush changed v_div_fmas_f32");
            const std::array<std::uint32_t, 8> differing{0xbf840002, denormMode(denorm), 0xbf820001, denormMode(denorm ^ 2u), vDivFmasF32[0], vDivFmasF32[1], endProgram, endProgram};
            expectRejected(differing, ShaderFloatMode{0xc0u | rounding}, "reads MODE bits", 16);
        }
    }
    for (const auto instruction : {0xb9800101u, 0xb9800981u}) {
        const std::array<std::uint32_t, 4> unknown{instruction, vDivFmasF32[0], vDivFmasF32[1], endProgram};
        static_cast<void>(translate(unknown, ShaderFloatMode{0xc0}, 32, true));
    }
    for (const auto instruction : {0xb9800141u, 0xb9800901u, 0xb9800041u}) {
        const std::array<std::uint32_t, 4> unknown{instruction, vDivFmasF32[0], vDivFmasF32[1], endProgram};
        expectRejected(unknown, ShaderFloatMode{0xc0}, "reads MODE bits", 4);
    }
    for (std::uint32_t rounding = 1; rounding < 4; ++rounding) {
        expectRejected(declared, ShaderFloatMode{0xc0u | rounding}, "needs shaderFloat64", 0);
        const std::array<std::uint32_t, 4> runtime{roundMode(rounding), vDivFmasF32[0], vDivFmasF32[1], endProgram};
        expectRejected(runtime, ShaderFloatMode{0xc0}, "needs shaderFloat64", 4);
    }
    static_cast<void>(translate(declared, ShaderFloatMode{0xc0}));
}

void verifyRoundingInLoop() {
    const std::array<std::uint32_t, 6> stable{roundMode(0), vAddF32, 0xbf84fffd, roundMode(0), endProgram, endProgram};
    static_cast<void>(translate(stable, ShaderFloatMode{0xc0}));
    const std::array<std::uint32_t, 6> alternating{roundMode(0), vAddF32, 0xbf84fffd, roundMode(3), endProgram, endProgram};
    static_cast<void>(translate(alternating, ShaderFloatMode{0xc0}));
    const std::array<std::uint32_t, 6> carried{vAddF32, roundMode(3), 0xbf84fffd, getregMode, endProgram, endProgram};
    expectRejected(carried, ShaderFloatMode{0xc0}, "reads MODE bits", 0);
}

void verifyOutputModifierRounding() {
    struct Form {
        std::uint32_t opcode;
        RdnaOpcode op;
        std::uint32_t sources;
    };
    constexpr std::uint32_t unary = 0x00000101;
    constexpr std::uint32_t binary = 0x00020501;
    constexpr std::uint32_t ternary = 0x040c0501;
    constexpr std::array<Form, 9> tracked{{
        {0x13a, RdnaOpcode::VMinF16, binary}, {0x139, RdnaOpcode::VMaxF16, binary}, {0x351, RdnaOpcode::VMin3F16, ternary},
        {0x354, RdnaOpcode::VMax3F16, ternary}, {0x357, RdnaOpcode::VMed3F16, ternary}, {0x1db, RdnaOpcode::VFloorF16, unary},
        {0x1dc, RdnaOpcode::VCeilF16, unary}, {0x1dd, RdnaOpcode::VTruncF16, unary}, {0x1de, RdnaOpcode::VRndneF16, unary},
    }};
    constexpr std::array<Form, 8> untracked{{
        {0x1d4, RdnaOpcode::VRcpF16, unary}, {0x1d5, RdnaOpcode::VSqrtF16, unary}, {0x1d6, RdnaOpcode::VRsqF16, unary},
        {0x1d7, RdnaOpcode::VLogF16, unary}, {0x1d8, RdnaOpcode::VExpF16, unary}, {0x1e0, RdnaOpcode::VSinF16, unary},
        {0x1e1, RdnaOpcode::VCosF16, unary}, {0x1d9, RdnaOpcode::VFrexpMantF16, unary},
    }};
    const auto diamond = [](std::uint32_t first, std::uint32_t second, const Form& form, std::uint32_t omod) {
        return std::array<std::uint32_t, 8>{0xbf840002, roundMode(first), 0xbf820001, roundMode(second), 0xd4000000u | (form.opcode << 16u), (omod << 27u) | form.sources, endProgram, endProgram};
    };
    const ShaderFloatMode flushed{0x40u, true, false, false};
    for (const auto& form : tracked) {
        requireOpcode(0xd4000000u | (form.opcode << 16u), form.op);
        expectRejected(diamond(12, 0, form, 1), flushed, "reads MODE bits", 16);
        static_cast<void>(translate(diamond(12, 12, form, 1), flushed));
        static_cast<void>(translate(diamond(12, 0, form, 0), flushed));
        static_cast<void>(translate(diamond(12, 0, form, 1), ShaderFloatMode{0x40u, true, true, false}));
        static_cast<void>(translate(diamond(12, 0, form, 1), ShaderFloatMode{0xc0u, true, false, false}));
    }
    for (const auto& form : untracked) {
        requireOpcode(0xd4000000u | (form.opcode << 16u), form.op);
        static_cast<void>(translate(diamond(12, 0, form, 1), flushed));
    }
    constexpr std::array<Form, 6> tracked64{{
        {0x166, RdnaOpcode::VMinF64, binary}, {0x167, RdnaOpcode::VMaxF64, binary}, {0x19a, RdnaOpcode::VFloorF64, unary},
        {0x198, RdnaOpcode::VCeilF64, unary}, {0x197, RdnaOpcode::VTruncF64, unary}, {0x199, RdnaOpcode::VRndneF64, unary},
    }};
    for (const auto& form : tracked64) {
        requireOpcode(0xd4000000u | (form.opcode << 16u), form.op);
        expectRejected(diamond(12, 0, form, 1), flushed, "reads MODE bits", 16);
        expectRejected(diamond(12, 0, form, 2), flushed, "reads MODE bits", 16);
        static_cast<void>(translate(diamond(12, 0, form, 3), flushed));
        static_cast<void>(translate(diamond(12, 12, form, 1), flushed));
        static_cast<void>(translate(diamond(12, 0, form, 0), flushed));
        static_cast<void>(translate(diamond(12, 0, form, 1), ShaderFloatMode{0x40u, true, true, false}));
        static_cast<void>(translate(diamond(12, 0, form, 1), ShaderFloatMode{0xc0u, true, false, false}));
    }
    const Form divScale{0x16e, RdnaOpcode::VDivScaleF64, ternary};
    requireOpcode(0xd4000000u | (divScale.opcode << 16u), divScale.op);
    for (std::uint32_t omod = 0; omod < 4u; ++omod) {
        expectRejected(diamond(12, 0, divScale, omod), flushed, "reads MODE bits", 16);
        expectRejected(diamond(12, 0, divScale, omod), ShaderFloatMode{0x40u, true, true, false}, "reads MODE bits", 16);
        expectRejected(diamond(12, 0, divScale, omod), ShaderFloatMode{0xc0u, true, false, false}, "reads MODE bits", 16);
        static_cast<void>(translate(diamond(12, 12, divScale, omod), flushed));
    }
}

void verifyRecompilePropagation() {
    constexpr std::array<std::uint32_t, 2> code{0xbfa40005, 0xbf810000};
    constexpr std::array<std::uint32_t, 2> capabilities{1, 61};
    RecompileRequest request{};
    request.shader = {ShaderStage::Compute, 0x20000, code, 0, {}};
    request.context.waveSize = 64;
    request.context.compute = ShaderComputeStageInfo{{1, 1, 1}, 0, {false, false, false}, false, 0};
    request.context.floatMode = ShaderFloatMode{0xc5};
    request.target.vulkanVersion = 0x00403000;
    request.target.spirvVersion = 0x00010600;
    request.target.subgroupSize = 64;
    request.target.bdaAbiVersion = BdaAbi::Version;
    request.target.supportedCapabilities = capabilities;
    request.target.maxWorkgroupSize = {1024, 1024, 64};
    request.target.maxWorkgroupInvocations = 1024;
    request.layout = {0, 0, 0, 128};
    request.useCache = false;
    require(!Recompile(request).spirv.empty(), "declared MODE did not reach full recompilation");
    request.context.floatMode.reset();
    try {
        static_cast<void>(Recompile(request));
    } catch (const std::runtime_error& error) {
        require(std::string(error.what()).find("s_round_mode") != std::string::npos, "unexpected full recompilation failure");
        return;
    }
    throw std::runtime_error("full recompilation ignored a runtime MODE change");
}

}

void verifyDebugIdentityRegisters() {
    constexpr std::uint32_t endProgram = 0xbf810000u;
    const auto read = [](std::uint32_t hardwareRegister, std::uint32_t offset, std::uint32_t size) {
        return 0xb9140000u | ((size - 1u) << 11u) | (offset << 6u) | hardwareRegister;
    };
    for (const std::uint32_t hardwareRegister : {23u, 24u}) {
        const std::array<std::uint32_t, 2> code{read(hardwareRegister, 18u, 2u), endProgram};
        expectRegister(translate(code, std::nullopt), 20u, 0u);
        const std::array<std::uint32_t, 2> whole{read(hardwareRegister, 0u, 32u), endProgram};
        expectRegister(translate(whole, std::nullopt), 20u, 0u);
        const std::array<std::uint32_t, 2> pastRegister{read(hardwareRegister, 31u, 2u), endProgram};
        expectRejected(pastRegister, std::nullopt, "past the 32-bit register", 0);
    }
    const std::array<std::uint32_t, 2> other{read(4u, 0u, 8u), endProgram};
    expectRejected(other, std::nullopt, "only the MODE round, denormal and status fields are modeled", 0);
}

int main() {
    struct Check {
        const char* name;
        void (*run)();
    };
    constexpr std::array<Check, 28> checks{{
        {"encodings", verifyEncodings}, {"reads", verifyReads}, {"dynamicWrites", verifyDynamicWrites},
        {"partialOverwrite", verifyDynamicWriteSurvivesPartialOverwrite}, {"immediateWrites", verifyImmediateWrites},
        {"denormalImmediateWrites", verifyDenormalImmediateWrites}, {"roundInstruction", verifyRoundInstruction},
        {"denormInstruction", verifyDenormInstruction}, {"unsupportedReads", verifyUnsupportedReads}, {"branch", verifyBranch},
        {"diamond", verifyDiamond}, {"directed32", verifyRoundingBeforeDirected32Use}, {"restored", verifyRoundingRestoredBeforeUse},
        {"untouchedFields", verifyUntouchedFieldsStayAccepted}, {"unmodelled", verifyUnmodelledDirectedRounding}, {"directed64", verifyDirectedF64Arithmetic},
        {"directedF16", verifyDirectedF16Conversion}, {"directedF32", verifyDirectedF32Arithmetic}, {"remainingDirectedF32", verifyRemainingDirectedF32}, {"denormBeforeUse", verifyDenormBeforeUse}, {"denormDiamond", verifyDenormDiamond},
        {"loop", verifyRoundingInLoop}, {"propagation", verifyRecompilePropagation}, {"denormalAfterRounding", verifyDenormalReadsAfterRoundingWrites},
        {"outputModifierRounding", verifyOutputModifierRounding},
        {"statusBitfields", verifyStatusBitfieldReads},
        {"debugIdentityRegisters", verifyDebugIdentityRegisters},
        {"divFmasModeFlow", verifyDivFmasModeFlow},
    }};
    int failures = 0;
    for (const auto& check : checks) {
        try {
            check.run();
        } catch (const std::exception& error) {
            std::fprintf(stderr, "%s: %s\n", check.name, error.what());
            ++failures;
        }
    }
    if (failures != 0) return 1;
    std::puts("Shader MODE register tests passed");
    return 0;
}
