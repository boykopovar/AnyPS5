#include "IntermediateRepresentation/IrBuilder.hpp"
#include "IntermediateRepresentation/IrOpcode.hpp"
#include "IntermediateRepresentation/IrProgram.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "RdnaDecoder/RdnaMemoryOpDecoder.hpp"
#include "Translation/TranslationContext.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>

using namespace ShaderRecompiler;

namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "Requirement failed: %s\n", message);
        std::abort();
    }
}

template <typename T, typename U>
void ExpectEq(const T& actual, const U& expected, const char* message) {
    if (actual != expected) {
        std::fprintf(stderr, "ExpectEq failed: %s\n", message);
        std::abort();
    }
}
#define EXPECT_EQ(a, b) ExpectEq((a), (b), #a " == " #b)

void ExpectThrows(const std::array<std::uint32_t, 2>& words, const char* expectedMessage) {
    bool threw = false;
    try {
        (void)DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
    } catch (const std::runtime_error& e) {
        threw = true;
        EXPECT_EQ(std::string_view(e.what()), std::string_view(expectedMessage));
    }
    EXPECT_EQ(threw, true);
}

void TestScalarLoadCacheFlags() {
    for (std::uint32_t opcode = 0; opcode <= 0x0cu; ++opcode) {
        for (const bool dlc : {false, true}) {
            for (const bool glc : {false, true}) {
                const auto word0 = 0xf4000404u | (opcode << 18u) | (dlc ? 0x4000u : 0u) | (glc ? 0x10000u : 0u);
                const std::array words{word0, 0x18000124u};
                const auto inst = DecodeRdnaInstruction(0u, words, 0u);
                EXPECT_EQ(inst.dlc, dlc);
                EXPECT_EQ(inst.glc, glc);
            }
        }
    }
}

void TestDsWriteAddtidTolerance() {
    constexpr std::array<std::uint32_t, 3> data1Values = {0u, 42u, 255u};
    for (const std::uint32_t data1 : data1Values) {
        const std::uint32_t word0 = 0xDAC00000u;
        const std::uint32_t word1 = (data1 << 16) | (5u << 8);
        const std::array<std::uint32_t, 2> words = {word0, word1};
        const RdnaInstruction inst = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);

        EXPECT_EQ(inst.family, RdnaInstructionFamily::DS);
        EXPECT_EQ(inst.op, RdnaOpcode::DsWriteAddtidB32);
        EXPECT_EQ(inst.sourceCount, 1u);
        EXPECT_EQ(inst.source1.kind, RdnaOperandKind::VectorRegister);
        EXPECT_EQ(inst.source1.reg, 5u);
        EXPECT_EQ(inst.source2.kind, RdnaOperandKind::VectorRegister);
        EXPECT_EQ(inst.source2.reg, data1);

        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(inst);

        bool foundLaneId = false;
        bool foundWriteShared = false;
        for (const auto* val : block.Instructions()) {
            if (val->Opcode() == IrOpcode::LaneId) {
                foundLaneId = true;
            }
            if (val->Opcode() == IrOpcode::WriteSharedU32) {
                foundWriteShared = true;
            }
        }
        EXPECT_EQ(foundLaneId, true);
        EXPECT_EQ(foundWriteShared, true);
    }
}

void TestDsReadAddtidTolerance() {
    constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 4> dataPairs = {{
        {0u, 0u},
        {17u, 0u},
        {0u, 88u},
        {255u, 255u}
    }};

    for (const auto& [data0, data1] : dataPairs) {
        const std::uint32_t word0 = 0xDAC40000u;
        const std::uint32_t word1 = (7u << 24) | (data1 << 16) | (data0 << 8);
        const std::array<std::uint32_t, 2> words = {word0, word1};
        const RdnaInstruction inst = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);

        EXPECT_EQ(inst.family, RdnaInstructionFamily::DS);
        EXPECT_EQ(inst.op, RdnaOpcode::DsReadAddtidB32);
        EXPECT_EQ(inst.sourceCount, 0u);
        EXPECT_EQ(inst.destination.kind, RdnaOperandKind::VectorRegister);
        EXPECT_EQ(inst.destination.reg, 7u);

        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(inst);

        bool foundLaneId = false;
        bool foundLoadShared = false;
        bool foundSetDest = false;
        for (const auto* val : block.Instructions()) {
            if (val->Opcode() == IrOpcode::LaneId) {
                foundLaneId = true;
            }
            if (val->Opcode() == IrOpcode::LoadSharedU32) {
                foundLoadShared = true;
            }
            if (val->Opcode() == IrOpcode::SetVectorRegister && val->Argument(0)->Register().index == 7u) {
                foundSetDest = true;
            }
        }
        EXPECT_EQ(foundLaneId, true);
        EXPECT_EQ(foundLoadShared, true);
        EXPECT_EQ(foundSetDest, true);
    }
}

void Test64BitScalarDescriptorVccLoAndRefusals() {
    {
        const std::uint32_t word0 = 0xDC308000u;
        const std::uint32_t word1 = (1u << 24) | (106u << 16);
        const std::array<std::uint32_t, 2> words = {word0, word1};
        const RdnaInstruction inst = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);

        EXPECT_EQ(inst.family, RdnaInstructionFamily::FLAT);
        EXPECT_EQ(inst.op, RdnaOpcode::FlatLoadDword);
        EXPECT_EQ(inst.source0.kind, RdnaOperandKind::VectorRegister);
        EXPECT_EQ(inst.source0.reg, 0u);
        EXPECT_EQ(inst.source1.kind, RdnaOperandKind::VccLo);

        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(inst);

        bool foundAddressResource = false;
        bool foundLoadAddress = false;
        for (const auto* val : block.Instructions()) {
            if (val->Opcode() == IrOpcode::GetAddressResource) {
                foundAddressResource = true;
            }
            if (val->Opcode() == IrOpcode::LoadAddressU32) {
                foundLoadAddress = true;
            }
        }
        EXPECT_EQ(foundAddressResource, true);
        EXPECT_EQ(foundLoadAddress, true);
    }

    {
        const std::uint32_t word0 = 0xDC708000u;
        const std::uint32_t word1 = (106u << 16) | (4u << 8);
        const std::array<std::uint32_t, 2> words = {word0, word1};
        const RdnaInstruction inst = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);

        EXPECT_EQ(inst.family, RdnaInstructionFamily::FLAT);
        EXPECT_EQ(inst.op, RdnaOpcode::FlatStoreDword);
        EXPECT_EQ(inst.destination.kind, RdnaOperandKind::VectorRegister);
        EXPECT_EQ(inst.destination.reg, 4u);
        EXPECT_EQ(inst.source0.kind, RdnaOperandKind::VectorRegister);
        EXPECT_EQ(inst.source0.reg, 0u);
        EXPECT_EQ(inst.source1.kind, RdnaOperandKind::VccLo);

        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(inst);

        bool foundAddressResource = false;
        bool foundStoreAddress = false;
        for (const auto* val : block.Instructions()) {
            if (val->Opcode() == IrOpcode::GetAddressResource) {
                foundAddressResource = true;
            }
            if (val->Opcode() == IrOpcode::StoreAddressU32) {
                foundStoreAddress = true;
            }
        }
        EXPECT_EQ(foundAddressResource, true);
        EXPECT_EQ(foundStoreAddress, true);
    }

    ExpectThrows({0xDC588000u, 0x056B0000u}, "global_load_dword_addtid supports only an SGPR pair as base address");
    ExpectThrows({0xDC588000u, 0x007E0000u}, "global_load_dword_addtid supports only an SGPR pair as base address");
    ExpectThrows({0xDC588000u, 0x00690000u}, "global_load_dword_addtid supports only an SGPR pair as base address");

    ExpectThrows({0xDC708000u, 0x007E0201u}, "FLAT scalar address register range overflow");
    ExpectThrows({0xDC308000u, 0x046B0001u}, "FLAT scalar address register range overflow");
    ExpectThrows({0xDCC88000u, 0x007C0201u}, "FLAT scalar address register range overflow");
    ExpectThrows({0xDC308000u, 0x00690001u}, "FLAT scalar address register range overflow");
}

void TestScratchLoadTranslation() {
    const std::array<std::array<std::uint32_t, 2>, 3> forms = {{
        {0xF4140040u, 0x00000000u},
        {0xF4180040u, 0x00000000u},
        {0xF41C0040u, 0x00000000u},
    }};
    const std::array<std::uint32_t, 3> counts = {1u, 2u, 4u};
    for (std::size_t form = 0u; form < forms.size(); ++form) {
        const RdnaInstruction inst = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(forms[form]), 0u);
        EXPECT_EQ(inst.family, RdnaInstructionFamily::SMEM);
        EXPECT_EQ(inst.source0.kind, RdnaOperandKind::ScalarRegister);
        EXPECT_EQ(inst.dataDwordCount, counts[form]);

        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(inst);

        std::uint32_t loads = 0u;
        bool foundScratchResource = false;
        for (const auto* val : block.Instructions()) {
            if (val->Opcode() == IrOpcode::GetScratchResource) foundScratchResource = true;
            if (val->Opcode() == IrOpcode::LoadAddressU32) ++loads;
        }
        EXPECT_EQ(foundScratchResource, true);
        EXPECT_EQ(loads, counts[form]);
    }

    {
        const std::array<std::uint32_t, 2> words = {0xF4140042u, 0x00000000u};
        const RdnaInstruction inst = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
        EXPECT_EQ(inst.family, RdnaInstructionFamily::SMEM);
        EXPECT_EQ(inst.source0.kind, RdnaOperandKind::ScalarRegister);
        EXPECT_EQ(inst.source0.reg, 4u);

        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(inst);

        bool foundBaseAdd = false;
        for (const auto* val : block.Instructions()) {
            if (val->Opcode() == IrOpcode::IAdd32) foundBaseAdd = true;
        }
        EXPECT_EQ(foundBaseAdd, true);
    }

    {
        const std::array<std::uint32_t, 2> words = {0xF4140044u, 0x00000000u};
        const RdnaInstruction inst = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
        EXPECT_EQ(inst.family, RdnaInstructionFamily::SMEM);
        EXPECT_EQ(inst.source0.kind, RdnaOperandKind::ScalarRegister);
        EXPECT_EQ(inst.source0.reg, 8u);

        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(inst);

        const IrValue* load = nullptr;
        for (const auto* val : block.Instructions()) {
            if (val->Opcode() == IrOpcode::LoadAddressU32) load = val;
        }
        EXPECT_EQ(load != nullptr, true);
        if (load == nullptr) return;
        EXPECT_EQ(load->ArgumentCount(), 4u);
        const IrValue* low = load->Argument(1);
        EXPECT_EQ(low != nullptr, true);
        if (low == nullptr) return;
        EXPECT_EQ(low->Opcode() == IrOpcode::CompositeExtractU32x2, true);
        const IrValue* high = load->Argument(2);
        EXPECT_EQ(high != nullptr, true);
        if (high == nullptr) return;
        EXPECT_EQ(high->HasImmediate(), false);
        EXPECT_EQ(high->Opcode() == IrOpcode::IAdd32, true);
        if (high->Opcode() != IrOpcode::IAdd32) return;
        const IrValue* carried = high->Argument(0);
        EXPECT_EQ(carried != nullptr, true);
        if (carried == nullptr) return;
        EXPECT_EQ(carried->Opcode() == IrOpcode::IAdd32, true);
        if (carried->Opcode() != IrOpcode::IAdd32) return;
        const IrValue* baseHigh = carried->Argument(0);
        EXPECT_EQ(baseHigh != nullptr, true);
        if (baseHigh != nullptr) EXPECT_EQ(baseHigh->Opcode() == IrOpcode::GetScalarRegister, true);
        const IrValue* carry = carried->Argument(1);
        EXPECT_EQ(carry != nullptr, true);
        if (carry == nullptr) return;
        EXPECT_EQ(carry->Opcode() == IrOpcode::CompositeExtractU32x2, true);
        const IrValue* sign = high->Argument(1);
        EXPECT_EQ(sign != nullptr, true);
        if (sign != nullptr) EXPECT_EQ(sign->Opcode() == IrOpcode::ShiftRightArithmetic32, true);
        std::uint32_t carryAdds = 0u;
        for (const auto* val : block.Instructions()) {
            if (val->Opcode() == IrOpcode::IAddCarry32) ++carryAdds;
        }
        EXPECT_EQ(carryAdds, 1u);
    }
}

}

int main() {
    TestScalarLoadCacheFlags();
    TestDsWriteAddtidTolerance();
    TestDsReadAddtidTolerance();
    Test64BitScalarDescriptorVccLoAndRefusals();
    TestScratchLoadTranslation();
    return 0;
}
