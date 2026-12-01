#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <string>
#include <utility>

using namespace ShaderRecompiler;

namespace {

int failures = 0;

void Check(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", what);
    ++failures;
}

constexpr std::uint32_t EndProgram = 0xbf810000u;
constexpr std::uint32_t VectorSource = 256u;

constexpr std::uint32_t Vop1(std::uint32_t opcode, std::uint32_t vdst, std::uint32_t src0) {
    return (0x3fu << 25u) | (vdst << 17u) | (opcode << 9u) | src0;
}

RdnaInstruction Decode(std::uint32_t word) {
    const std::array<std::uint32_t, 2> words{word, EndProgram};
    return DecodeGcnInstruction(0u, words, 0u);
}

bool IsVector(const RdnaOperand& operand, std::uint32_t reg) {
    return operand.kind == RdnaOperandKind::VectorRegister && operand.reg == reg;
}

void NamedVop1OpcodesDecode() {
    const std::array<std::pair<std::uint32_t, RdnaOpcode>, 26> named{{
        {0x00u, RdnaOpcode::VNop}, {0x01u, RdnaOpcode::VMovB32}, {0x05u, RdnaOpcode::VCvtF32I32}, {0x07u, RdnaOpcode::VCvtU32F32},
        {0x0au, RdnaOpcode::VCvtF16F32}, {0x0bu, RdnaOpcode::VCvtF32F16}, {0x11u, RdnaOpcode::VCvtF32Ubyte0}, {0x14u, RdnaOpcode::VCvtF32Ubyte3},
        {0x17u, RdnaOpcode::VTruncF64}, {0x1au, RdnaOpcode::VFloorF64}, {0x20u, RdnaOpcode::VFractF32}, {0x24u, RdnaOpcode::VFloorF32},
        {0x25u, RdnaOpcode::VExpF32}, {0x27u, RdnaOpcode::VLogF32}, {0x2au, RdnaOpcode::VRcpF32}, {0x2eu, RdnaOpcode::VRsqF32},
        {0x33u, RdnaOpcode::VSqrtF32}, {0x35u, RdnaOpcode::VSinF32}, {0x36u, RdnaOpcode::VCosF32}, {0x37u, RdnaOpcode::VNotB32},
        {0x38u, RdnaOpcode::VBfrevB32}, {0x39u, RdnaOpcode::VFfbhU32}, {0x3au, RdnaOpcode::VFfblB32}, {0x3fu, RdnaOpcode::VFrexpExpI32F32},
        {0x42u, RdnaOpcode::VMovreldB32}, {0x43u, RdnaOpcode::VMovrelsB32},
    }};
    for (const auto& [op, expected] : named) {
        const auto instruction = Decode(Vop1(op, 3u, VectorSource + 7u));
        if (instruction.op != expected || instruction.wordCount != 1u) {
            const auto what = "GCN VOP1 opcode " + std::to_string(op) + " did not decode as its one-word RDNA opcode";
            Check(false, what.c_str());
        }
    }
}

void Vop1KeepsItsOperands() {
    const auto move = Decode(Vop1(0x01u, 3u, VectorSource + 7u));
    Check(IsVector(move.destination, 3u) && IsVector(move.source0, 7u), "v_mov_b32 lost its destination or source VGPR");
    const auto fed = Decode(Vop1(0x09u, 4u, VectorSource + 9u));
    Check(fed.op == RdnaOpcode::VMovB32 && IsVector(fed.destination, 4u) && IsVector(fed.source0, 9u), "v_mov_fed_b32 did not decode as v_mov_b32 with its registers");
    const std::array<std::uint32_t, 3> literal{Vop1(0x01u, 5u, 0xffu), 0x3f800000u, EndProgram};
    const auto constant = DecodeGcnInstruction(0u, literal, 0u);
    Check(constant.op == RdnaOpcode::VMovB32 && constant.wordCount == 2u, "v_mov_b32 with a literal is not two words");
    Check(constant.source0.kind == RdnaOperandKind::LiteralConstant && constant.source0.value == 0x3f800000u, "v_mov_b32 lost its literal");
    const auto first = Decode(Vop1(0x02u, 6u, VectorSource + 2u));
    Check(first.op == RdnaOpcode::VReadfirstlaneB32 && first.destination.kind == RdnaOperandKind::ScalarRegister && first.destination.reg == 6u, "v_readfirstlane_b32 did not write the SGPR its VDST field names");
    Check(IsVector(first.source0, 2u), "v_readfirstlane_b32 lost its source VGPR");
}

RdnaInstruction DecodeExport(std::uint32_t target, std::uint32_t enable, bool compressed, bool done, bool validMask) {
    const std::array<std::uint32_t, 3> words{
        (0x3eu << 26u) | ((validMask ? 1u : 0u) << 12u) | ((done ? 1u : 0u) << 11u) | ((compressed ? 1u : 0u) << 10u) | (target << 4u) | enable,
        (13u << 24u) | (12u << 16u) | (11u << 8u) | 10u,
        EndProgram,
    };
    return DecodeGcnInstruction(0u, words, 0u);
}

void ExportsKeepTheirFields() {
    const auto color = DecodeExport(0u, 0xfu, false, true, true);
    Check(color.op == RdnaOpcode::Exp && color.wordCount == 2u, "exp mrt0 did not decode as a two-word export");
    Check(color.exportTarget == 0u && color.exportEnableMask == 0xfu && color.exportIsLast && color.exportValidMask && !color.exportIsCompressed, "exp mrt0 done vm lost its target, enable mask, DONE or VM bit");
    Check(color.sourceCount == 4u && IsVector(color.source0, 10u) && IsVector(color.source1, 11u) && IsVector(color.source2, 12u) && IsVector(color.source3, 13u), "exp mrt0 did not read its four VGPRs");
    const auto packed = DecodeExport(1u, 0x3u, true, false, false);
    Check(packed.exportTarget == 1u && packed.exportIsCompressed && !packed.exportIsLast && packed.sourceCount == 2u, "a compressed exp mrt1 did not read two packed VGPRs");
    const auto position = DecodeExport(12u, 0xfu, false, true, false);
    Check(position.exportTarget == 12u && position.exportIsLast && !position.exportValidMask, "exp pos0 done lost its target or DONE bit");
    const auto parameter = DecodeExport(37u, 0x7u, false, false, false);
    Check(parameter.exportTarget == 37u && parameter.exportEnableMask == 0x7u && parameter.sourceCount == 4u, "exp param5 lost its target or enable mask");
}

}

int main() {
    try {
        NamedVop1OpcodesDecode();
        Vop1KeepsItsOperands();
        ExportsKeepTheirFields();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    if (failures == 0) std::puts("GCN VOP1 and export decode tests passed");
    return failures == 0 ? 0 : 1;
}
