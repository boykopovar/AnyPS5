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

constexpr std::uint32_t Sop1(std::uint32_t opcode, std::uint32_t sdst, std::uint32_t ssrc0) {
    return (0x17du << 23u) | (sdst << 16u) | (opcode << 8u) | ssrc0;
}

constexpr std::uint32_t Sopc(std::uint32_t opcode, std::uint32_t ssrc0, std::uint32_t ssrc1) {
    return (0x17eu << 23u) | (opcode << 16u) | (ssrc1 << 8u) | ssrc0;
}

constexpr std::uint32_t Sopp(std::uint32_t opcode, std::uint32_t simm16) {
    return (0x17fu << 23u) | (opcode << 16u) | simm16;
}

RdnaInstruction Decode(std::uint32_t word, std::uint32_t programCounter = 0u) {
    const std::array<std::uint32_t, 2> words{word, EndProgram};
    return DecodeGcnInstruction(programCounter, words, 0u);
}

RdnaInstruction DecodeWithLiteral(std::uint32_t word, std::uint32_t literal) {
    const std::array<std::uint32_t, 3> words{word, literal, EndProgram};
    return DecodeGcnInstruction(0u, words, 0u);
}

bool IsScalar(const RdnaOperand& operand, std::uint32_t reg) {
    return operand.kind == RdnaOperandKind::ScalarRegister && operand.reg == reg;
}

template <std::size_t N>
void NamedOpcodesDecode(const char* family, const std::array<std::pair<std::uint32_t, RdnaOpcode>, N>& named, std::uint32_t (*encode)(std::uint32_t)) {
    for (const auto& [op, expected] : named) {
        const auto instruction = Decode(encode(op));
        if (instruction.op != expected || instruction.wordCount != 1u) {
            const auto what = std::string("GCN ") + family + " opcode " + std::to_string(op) + " did not decode as its one-word RDNA opcode";
            Check(false, what.c_str());
        }
    }
}

void NamedSop1OpcodesDecode() {
    const std::array<std::pair<std::uint32_t, RdnaOpcode>, 17> named{{
        {0x03u, RdnaOpcode::SMovB32}, {0x04u, RdnaOpcode::SMovB64}, {0x07u, RdnaOpcode::SNotB32}, {0x0au, RdnaOpcode::SWqmB64},
        {0x0bu, RdnaOpcode::SBrevB32}, {0x0du, RdnaOpcode::SBcnt0I32B32}, {0x0fu, RdnaOpcode::SBcnt1I32B32}, {0x15u, RdnaOpcode::SFlbitI32B32},
        {0x19u, RdnaOpcode::SSextI32I8}, {0x1au, RdnaOpcode::SSextI32I16}, {0x1fu, RdnaOpcode::SGetpcB64}, {0x20u, RdnaOpcode::SSetpcB64},
        {0x21u, RdnaOpcode::SSwappcB64}, {0x24u, RdnaOpcode::SAndSaveexecB64}, {0x2eu, RdnaOpcode::SMovrelsB32}, {0x30u, RdnaOpcode::SMovreldB32},
        {0x34u, RdnaOpcode::SAbsI32},
    }};
    NamedOpcodesDecode("SOP1", named, [](std::uint32_t op) { return Sop1(op, 8u, 4u); });
}

void Sop1KeepsItsOperands() {
    const auto move = Decode(Sop1(0x03u, 5u, 7u));
    Check(IsScalar(move.destination, 5u) && IsScalar(move.source0, 7u), "s_mov_b32 lost its destination or source SGPR");
    const auto constant = DecodeWithLiteral(Sop1(0x03u, 5u, 0xffu), 0x12345678u);
    Check(constant.op == RdnaOpcode::SMovB32 && constant.wordCount == 2u, "s_mov_b32 with a literal is not two words");
    Check(constant.source0.kind == RdnaOperandKind::LiteralConstant && constant.source0.value == 0x12345678u, "s_mov_b32 lost its literal");
    const auto toExec = Decode(Sop1(0x04u, 126u, 4u));
    Check(toExec.destination.kind == RdnaOperandKind::ExecLo && IsScalar(toExec.source0, 4u), "s_mov_b64 into EXEC lost its destination or source pair");
    const auto save = Decode(Sop1(0x24u, 8u, 106u));
    Check(IsScalar(save.destination, 8u) && save.source0.kind == RdnaOperandKind::VccLo, "s_and_saveexec_b64 lost its destination pair or its VCC source");
}

void NamedSopcOpcodesDecode() {
    const std::array<std::pair<std::uint32_t, RdnaOpcode>, 16> named{{
        {0x00u, RdnaOpcode::SCmpEqI32}, {0x01u, RdnaOpcode::SCmpLgI32}, {0x02u, RdnaOpcode::SCmpGtI32}, {0x03u, RdnaOpcode::SCmpGeI32},
        {0x04u, RdnaOpcode::SCmpLtI32}, {0x05u, RdnaOpcode::SCmpLeI32}, {0x06u, RdnaOpcode::SCmpEqU32}, {0x07u, RdnaOpcode::SCmpLgU32},
        {0x08u, RdnaOpcode::SCmpGtU32}, {0x09u, RdnaOpcode::SCmpGeU32}, {0x0au, RdnaOpcode::SCmpLtU32}, {0x0bu, RdnaOpcode::SCmpLeU32},
        {0x0cu, RdnaOpcode::SBitcmp0B32}, {0x0du, RdnaOpcode::SBitcmp1B32}, {0x0eu, RdnaOpcode::SBitcmp0B64}, {0x0fu, RdnaOpcode::SBitcmp1B64},
    }};
    NamedOpcodesDecode("SOPC", named, [](std::uint32_t op) { return Sopc(op, 1u, 2u); });
}

void SopcKeepsItsOperands() {
    const auto compare = Decode(Sopc(0x0au, 9u, 11u));
    Check(compare.destination.kind == RdnaOperandKind::Scc, "s_cmp_lt_u32 did not write SCC");
    Check(IsScalar(compare.source0, 9u) && IsScalar(compare.source1, 11u), "s_cmp_lt_u32 lost a source SGPR");
    const auto constant = DecodeWithLiteral(Sopc(0x06u, 3u, 0xffu), 0x10000u);
    Check(constant.op == RdnaOpcode::SCmpEqU32 && constant.wordCount == 2u, "s_cmp_eq_u32 with a literal is not two words");
    Check(IsScalar(constant.source0, 3u) && constant.source1.kind == RdnaOperandKind::LiteralConstant && constant.source1.value == 0x10000u, "s_cmp_eq_u32 lost its SGPR or its literal");
}

void NamedSoppOpcodesDecode() {
    const std::array<std::pair<std::uint32_t, RdnaOpcode>, 22> named{{
        {0x00u, RdnaOpcode::SNop}, {0x01u, RdnaOpcode::SEndpgm}, {0x02u, RdnaOpcode::SBranch}, {0x04u, RdnaOpcode::SCbranchScc0},
        {0x05u, RdnaOpcode::SCbranchScc1}, {0x06u, RdnaOpcode::SCbranchVccz}, {0x07u, RdnaOpcode::SCbranchVccnz}, {0x08u, RdnaOpcode::SCbranchExecz},
        {0x09u, RdnaOpcode::SCbranchExecnz}, {0x0au, RdnaOpcode::SBarrier}, {0x0cu, RdnaOpcode::SWaitcnt}, {0x0du, RdnaOpcode::SSethalt},
        {0x0eu, RdnaOpcode::SSleep}, {0x0fu, RdnaOpcode::SSetprio}, {0x10u, RdnaOpcode::SSendmsg}, {0x11u, RdnaOpcode::SSendmsghalt},
        {0x12u, RdnaOpcode::STrap}, {0x13u, RdnaOpcode::SIcacheInv}, {0x14u, RdnaOpcode::SIncperflevel}, {0x15u, RdnaOpcode::SDecperflevel},
        {0x16u, RdnaOpcode::STtracedata}, {0x1fu, RdnaOpcode::SCodeEnd},
    }};
    NamedOpcodesDecode("SOPP", named, [](std::uint32_t op) { return Sopp(op, 0u); });
}

void SoppBranchesAndImmediates() {
    const auto back = Decode(Sopp(0x02u, 0xfffcu), 0x40u);
    Check(back.branchTarget == 0x34u, "s_branch with a negative offset did not target the instruction it names");
    const auto forward = Decode(Sopp(0x08u, 3u), 0x100u);
    Check(forward.branchTarget == 0x110u, "s_cbranch_execz with a positive offset did not target the instruction it names");
    const auto wait = Decode(Sopp(0x0cu, 0x0f70u));
    Check(wait.sourceCount == 1u && wait.source0.value == 0x0f70u, "s_waitcnt lost its counts");
    const auto sleep = Decode(Sopp(0x0eu, 2u));
    Check(sleep.sourceCount == 1u && sleep.source0.value == 2u, "s_sleep lost its duration");
    const auto message = Decode(Sopp(0x10u, 0x22u));
    Check(message.sourceCount == 1u && message.source0.value == 0x22u, "s_sendmsg lost its message");
}

}

int main() {
    try {
        NamedSop1OpcodesDecode();
        Sop1KeepsItsOperands();
        NamedSopcOpcodesDecode();
        SopcKeepsItsOperands();
        NamedSoppOpcodesDecode();
        SoppBranchesAndImmediates();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    if (failures == 0) std::puts("GCN scalar decode tests passed");
    return failures == 0 ? 0 : 1;
}
