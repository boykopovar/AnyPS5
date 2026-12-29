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

struct DsFields {
    std::uint32_t offset0 = 0;
    std::uint32_t offset1 = 0;
    bool gds = false;
    std::uint32_t vdst = 8;
    std::uint32_t data1 = 3;
    std::uint32_t data0 = 2;
    std::uint32_t address = 1;
};

RdnaInstruction DecodeDs(std::uint32_t op, const DsFields& fields) {
    const std::array<std::uint32_t, 3> words{
        (0x36u << 26u) | (op << 18u) | ((fields.gds ? 1u : 0u) << 17u) | (fields.offset1 << 8u) | fields.offset0,
        (fields.vdst << 24u) | (fields.data1 << 16u) | (fields.data0 << 8u) | fields.address,
        0xbf810000u,
    };
    return DecodeGcnInstruction(0u, words, 0u);
}

bool IsVector(const RdnaOperand& operand, std::uint32_t reg) {
    return operand.kind == RdnaOperandKind::VectorRegister && operand.reg == reg;
}

void NamedDsOpcodesDecode() {
    const std::array<std::pair<std::uint32_t, RdnaOpcode>, 15> named{{
        {0x00u, RdnaOpcode::DsAddU32}, {0x0du, RdnaOpcode::DsWriteB32}, {0x0eu, RdnaOpcode::DsWrite2B32},
        {0x1eu, RdnaOpcode::DsWriteB8}, {0x35u, RdnaOpcode::DsSwizzleB32}, {0x36u, RdnaOpcode::DsReadB32},
        {0x37u, RdnaOpcode::DsRead2B32}, {0x3au, RdnaOpcode::DsReadU8}, {0x3cu, RdnaOpcode::DsReadU16},
        {0x3du, RdnaOpcode::DsConsume}, {0x3eu, RdnaOpcode::DsAppend}, {0x4du, RdnaOpcode::DsWriteB64},
        {0x76u, RdnaOpcode::DsReadB64}, {0xdfu, RdnaOpcode::DsWriteB128}, {0xffu, RdnaOpcode::DsReadB128},
    }};
    for (const auto& [op, expected] : named) {
        const auto instruction = DecodeDs(op, {});
        if (instruction.op != expected || instruction.wordCount != 2u) {
            const auto what = "GCN DS opcode " + std::to_string(op) + " did not decode as its two-word RDNA opcode";
            Check(false, what.c_str());
        }
    }
}

void DsKeepsItsOffsetsAndRegisters() {
    const auto pair = DecodeDs(0x0eu, {.offset0 = 4u, .offset1 = 9u});
    Check(pair.memoryOffset == 16u && pair.secondaryOffset == 36u, "ds_write2_b32 did not scale its two offsets by a dword");
    Check(IsVector(pair.source0, 1u) && IsVector(pair.source1, 2u) && IsVector(pair.source2, 3u), "ds_write2_b32 lost its address or data registers");
    Check(!pair.gds, "ds_write2_b32 without the GDS bit was decoded as GDS");
    const auto read = DecodeDs(0x36u, {.offset0 = 0x34u, .offset1 = 0x12u, .vdst = 5u});
    Check(read.memoryOffset == 0x1234u, "ds_read_b32 did not combine its two offset bytes");
    Check(IsVector(read.destination, 5u) && IsVector(read.source0, 1u), "ds_read_b32 lost its destination or address register");
    const auto global = DecodeDs(0x00u, {.offset0 = 0x10u, .gds = true});
    Check(global.gds && global.memoryOffset == 0x10u, "ds_add_u32 with the GDS bit lost it or its offset");
    Check(IsVector(global.source0, 1u) && IsVector(global.source1, 2u), "ds_add_u32 lost its address or data register");
}

}

int main() {
    try {
        NamedDsOpcodesDecode();
        DsKeepsItsOffsetsAndRegisters();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    if (failures == 0) std::puts("GCN DS decode tests passed");
    return failures == 0 ? 0 : 1;
}
