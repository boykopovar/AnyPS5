#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <span>

using namespace ShaderRecompiler;

namespace {

int failures = 0;

void Check(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", what);
    ++failures;
}

RdnaInstruction DecodeVopc(std::uint32_t op, std::uint32_t source0, std::uint32_t literal = 0u) {
    const std::array<std::uint32_t, 3> words{(0x3eu << 25u) | (op << 17u) | (3u << 9u) | source0, literal, 0xbf810000u};
    return DecodeGcnInstruction(0u, words, 0u);
}

RdnaInstruction DecodeVop3Compare(std::uint32_t op, std::uint32_t scalarDestination) {
    const std::array<std::uint32_t, 3> words{(0x34u << 26u) | (op << 17u) | scalarDestination, (256u + 2u) | ((256u + 3u) << 9u), 0xbf810000u};
    return DecodeGcnInstruction(0u, words, 0u);
}

bool IsVector(const RdnaOperand& operand, std::uint32_t reg) {
    return operand.kind == RdnaOperandKind::VectorRegister && operand.reg == reg;
}

void ComparesKeepTheirSources() {
    const auto equal = DecodeVopc(0xc2u, 256u + 2u);
    Check(equal.op == RdnaOpcode::VCmpEqU32 && equal.wordCount == 1u, "GCN VOPC v_cmp_eq_u32 did not decode as a one-word v_cmp_eq_u32");
    Check(IsVector(equal.source0, 2u) && IsVector(equal.source1, 3u), "v_cmp_eq_u32 lost a source");
    const auto literal = DecodeVopc(0xc2u, 255u, 0x12345678u);
    Check(literal.op == RdnaOpcode::VCmpEqU32 && literal.wordCount == 2u, "v_cmp_eq_u32 with a literal is not two words");
    Check(literal.source0.kind == RdnaOperandKind::LiteralConstant && literal.source0.value == 0x12345678u && IsVector(literal.source1, 3u), "v_cmp_eq_u32 with a literal lost its sources");
}

void ExecComparesAlsoWriteTheirGcnDestination() {
    const auto integer = DecodeVopc(0xd2u, 256u + 2u);
    Check(integer.op == RdnaOpcode::VCmpxEqU32, "GCN VOPC v_cmpx_eq_u32 did not decode as v_cmpx_eq_u32");
    Check(integer.destination2.kind == RdnaOperandKind::VccLo, "GCN VOPC v_cmpx_eq_u32 does not also write VCC");
    const auto floating = DecodeVopc(0x12u, 256u + 2u);
    Check(floating.op == RdnaOpcode::VCmpxEqF32, "GCN VOPC v_cmpx_eq_f32 did not decode as v_cmpx_eq_f32");
    Check(floating.destination2.kind == RdnaOperandKind::VccLo, "GCN VOPC v_cmpx_eq_f32 does not also write VCC");
    const auto scalar = DecodeVop3Compare(0xd2u, 4u);
    Check(scalar.op == RdnaOpcode::VCmpxEqU32 && scalar.wordCount == 2u, "GCN VOP3 v_cmpx_eq_u32 did not decode as a two-word v_cmpx_eq_u32");
    Check(scalar.destination2.kind == RdnaOperandKind::ScalarRegister && scalar.destination2.reg == 4u, "GCN VOP3 v_cmpx_eq_u32 does not also write its SGPR pair");
    Check(IsVector(scalar.source0, 2u) && IsVector(scalar.source1, 3u), "GCN VOP3 v_cmpx_eq_u32 lost a source");
}

}

int main() {
    try {
        ComparesKeepTheirSources();
        ExecComparesAlsoWriteTheirGcnDestination();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    if (failures == 0) std::puts("GCN VOPC decode tests passed");
    return failures == 0 ? 0 : 1;
}
