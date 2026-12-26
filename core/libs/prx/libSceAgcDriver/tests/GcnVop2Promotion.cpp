#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <span>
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

RdnaInstruction DecodeVop2(std::uint32_t op, std::uint32_t vdst, std::uint32_t source0, std::uint32_t vsrc1, std::uint32_t literal = 0u) {
    const std::array<std::uint32_t, 3> words{(op << 25u) | (vdst << 17u) | (vsrc1 << 9u) | source0, literal, 0xbf810000u};
    return DecodeGcnInstruction(0u, words, 0u);
}

bool Is(const RdnaOperand& operand, RdnaOperandKind kind, std::uint32_t reg) {
    return operand.kind == kind && operand.reg == reg;
}

void VectorOnlyVop3OpcodesDecode() {
    const std::array<std::pair<std::uint32_t, RdnaOpcode>, 9> promoted{{
        {0x1eu, RdnaOpcode::VBfmB32}, {0x22u, RdnaOpcode::VBcntU32B32}, {0x23u, RdnaOpcode::VMbcntLoU32B32},
        {0x24u, RdnaOpcode::VMbcntHiU32B32}, {0x2bu, RdnaOpcode::VLdexpF32}, {0x2du, RdnaOpcode::VCvtPknormI16F32},
        {0x2eu, RdnaOpcode::VCvtPknormU16F32}, {0x30u, RdnaOpcode::VCvtPkU16U32}, {0x31u, RdnaOpcode::VCvtPkI16I32},
    }};
    for (const auto& [op, expected] : promoted) {
        const auto instruction = DecodeVop2(op, 1u, 256u + 2u, 3u);
        if (instruction.op != expected || instruction.wordCount != 1u) {
            const auto what = "GCN VOP2 opcode " + std::to_string(op) + " did not decode as its one-word RDNA VOP3 opcode";
            Check(false, what.c_str());
        }
        Check(Is(instruction.destination, RdnaOperandKind::VectorRegister, 1u), "a promoted GCN VOP2 instruction lost its vector destination");
        Check(Is(instruction.source0, RdnaOperandKind::VectorRegister, 2u) && Is(instruction.source1, RdnaOperandKind::VectorRegister, 3u), "a promoted GCN VOP2 instruction lost a source");
    }
    const auto literal = DecodeVop2(0x1eu, 1u, 255u, 3u, 0x1fu);
    Check(literal.op == RdnaOpcode::VBfmB32 && literal.wordCount == 2u, "v_bfm_b32 with a literal is not two words");
    Check(literal.source0.kind == RdnaOperandKind::LiteralConstant && literal.source0.value == 0x1fu && Is(literal.source1, RdnaOperandKind::VectorRegister, 3u), "v_bfm_b32 with a literal lost its sources");
}

void CarryOutVop2OpcodesWriteVcc() {
    const std::array<std::pair<std::uint32_t, RdnaOpcode>, 3> carries{{
        {0x25u, RdnaOpcode::VAddI32}, {0x26u, RdnaOpcode::VSubI32}, {0x27u, RdnaOpcode::VSubrevI32},
    }};
    for (const auto& [op, expected] : carries) {
        const auto instruction = DecodeVop2(op, 1u, 256u + 2u, 3u);
        if (instruction.op != expected) {
            const auto what = "GCN VOP2 opcode " + std::to_string(op) + " did not decode as its RDNA carry-out opcode";
            Check(false, what.c_str());
        }
        Check(instruction.destination2.kind == RdnaOperandKind::VccLo, "a GCN VOP2 add or subtract does not write its carry to VCC");
        Check(Is(instruction.source0, RdnaOperandKind::VectorRegister, 2u) && Is(instruction.source1, RdnaOperandKind::VectorRegister, 3u), "a GCN VOP2 add or subtract lost a source");
    }
}

void LaneOpcodesKeepTheirScalarOperands() {
    const auto read = DecodeVop2(0x01u, 5u, 256u + 2u, 7u);
    Check(read.op == RdnaOpcode::VReadlaneB32, "GCN VOP2 v_readlane_b32 did not decode as its RDNA opcode");
    Check(Is(read.destination, RdnaOperandKind::ScalarRegister, 5u), "v_readlane_b32 lost its scalar destination");
    Check(Is(read.source0, RdnaOperandKind::VectorRegister, 2u) && Is(read.source1, RdnaOperandKind::ScalarRegister, 7u), "v_readlane_b32 lost its vector source or lane select");
    const auto write = DecodeVop2(0x02u, 1u, 4u, 7u);
    Check(write.op == RdnaOpcode::VWritelaneB32, "GCN VOP2 v_writelane_b32 did not decode as its RDNA opcode");
    Check(Is(write.destination, RdnaOperandKind::VectorRegister, 1u), "v_writelane_b32 lost its vector destination");
    Check(Is(write.source0, RdnaOperandKind::ScalarRegister, 4u) && Is(write.source1, RdnaOperandKind::ScalarRegister, 7u), "v_writelane_b32 lost its scalar value or lane select");
}

}

int main() {
    try {
        VectorOnlyVop3OpcodesDecode();
        CarryOutVop2OpcodesWriteVcc();
        LaneOpcodesKeepTheirScalarOperands();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    if (failures == 0) std::puts("GCN VOP2 promotion tests passed");
    return failures == 0 ? 0 : 1;
}
