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

RdnaInstruction DecodeVintrp(std::uint32_t op, std::uint32_t vdst, std::uint32_t attribute, std::uint32_t channel, std::uint32_t vsrc) {
    const std::array<std::uint32_t, 2> words{(0x32u << 26u) | (vdst << 18u) | (op << 16u) | (attribute << 10u) | (channel << 8u) | vsrc, 0xbf810000u};
    return DecodeGcnInstruction(0u, words, 0u);
}

bool IsConstant(const RdnaOperand& operand, std::uint32_t value) {
    return operand.kind == RdnaOperandKind::IntegerInlineConstant && operand.value == value;
}

bool IsVector(const RdnaOperand& operand, std::uint32_t reg) {
    return operand.kind == RdnaOperandKind::VectorRegister && operand.reg == reg;
}

void InterpolationDecodes() {
    const auto first = DecodeVintrp(0u, 4u, 5u, 1u, 2u);
    Check(first.op == RdnaOpcode::VInterpP1F32 && first.wordCount == 1u, "GCN v_interp_p1_f32 did not decode as a one-word v_interp_p1_f32");
    Check(IsVector(first.destination, 4u) && IsVector(first.source0, 2u), "v_interp_p1_f32 lost its destination or barycentric register");
    Check(IsConstant(first.source1, 5u) && IsConstant(first.source2, 1u), "v_interp_p1_f32 lost its attribute or channel");
    const auto second = DecodeVintrp(1u, 6u, 31u, 3u, 3u);
    Check(second.op == RdnaOpcode::VInterpP2F32 && second.wordCount == 1u, "GCN v_interp_p2_f32 did not decode as a one-word v_interp_p2_f32");
    Check(IsVector(second.destination, 6u) && IsVector(second.source0, 3u), "v_interp_p2_f32 lost its destination or barycentric register");
    Check(IsConstant(second.source1, 31u) && IsConstant(second.source2, 3u), "v_interp_p2_f32 lost its attribute or channel");
}

void InterpolationMoveKeepsItsParameter() {
    for (std::uint32_t parameter = 0u; parameter < 3u; ++parameter) {
        const auto move = DecodeVintrp(2u, 7u, 3u, 2u, parameter);
        Check(move.op == RdnaOpcode::VInterpMovF32 && move.wordCount == 1u, "GCN v_interp_mov_f32 did not decode as a one-word v_interp_mov_f32");
        Check(IsVector(move.destination, 7u) && IsConstant(move.source0, parameter), "v_interp_mov_f32 lost its destination or parameter select");
        Check(IsConstant(move.source1, 3u) && IsConstant(move.source2, 2u), "v_interp_mov_f32 lost its attribute or channel");
    }
}

}

int main() {
    try {
        InterpolationDecodes();
        InterpolationMoveKeepsItsParameter();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    if (failures == 0) std::puts("GCN VINTRP decode tests passed");
    return failures == 0 ? 0 : 1;
}
