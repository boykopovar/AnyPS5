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

std::array<std::uint32_t, 2> EvaluateScratchCarryAdd(const IrValue* value, const std::array<std::uint32_t, 106>& scalars);

std::uint32_t EvaluateScratchWord(const IrValue* value, const std::array<std::uint32_t, 106>& scalars) {
    if (value->Opcode() == IrOpcode::GetScalarRegister) {
        return scalars[value->Argument(0)->Register().index];
    }
    if (value->HasImmediate()) {
        return value->ImmediateU32();
    }
    switch (value->Opcode()) {
    case IrOpcode::IAdd32:
        return EvaluateScratchWord(value->Argument(0), scalars) + EvaluateScratchWord(value->Argument(1), scalars);
    case IrOpcode::ShiftRightArithmetic32:
        return static_cast<std::uint32_t>(static_cast<std::int32_t>(EvaluateScratchWord(value->Argument(0), scalars)) >> EvaluateScratchWord(value->Argument(1), scalars));
    case IrOpcode::CompositeExtractU32x2: {
        const std::array<std::uint32_t, 2> pair = EvaluateScratchCarryAdd(value->Argument(0), scalars);
        return pair[EvaluateScratchWord(value->Argument(1), scalars)];
    }
    default:
        Require(false, "unexpected scratch address operand");
        return 0u;
    }
}

std::array<std::uint32_t, 2> EvaluateScratchCarryAdd(const IrValue* value, const std::array<std::uint32_t, 106>& scalars) {
    Require(value->Opcode() == IrOpcode::IAddCarry32, "scratch address low word is not a carry add");
    const std::uint32_t lhs = EvaluateScratchWord(value->Argument(0), scalars);
    const std::uint32_t rhs = EvaluateScratchWord(value->Argument(1), scalars);
    const std::uint32_t sum = lhs + rhs;
    return {sum, sum < lhs ? 1u : 0u};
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
        const auto scalarIndex = [](const IrValue* value, std::uint32_t index) {
            if (value == nullptr || value->Opcode() != IrOpcode::GetScalarRegister || value->ArgumentCount() != 1u) return false;
            const IrValue* reg = value->Argument(0);
            return reg != nullptr && reg->Register().bank == RegisterBank::Scalar && reg->Register().index == index;
        };
        const auto immediate = [](const IrValue* value, std::uint32_t expected) {
            return value != nullptr && value->HasImmediate() && value->ImmediateU32() == expected;
        };
        const IrValue* low = load->Argument(1);
        EXPECT_EQ(low != nullptr, true);
        if (low == nullptr) return;
        EXPECT_EQ(low->Opcode() == IrOpcode::CompositeExtractU32x2, true);
        if (low->Opcode() != IrOpcode::CompositeExtractU32x2) return;
        const IrValue* baseAdd = low->Argument(0);
        EXPECT_EQ(baseAdd != nullptr, true);
        if (baseAdd == nullptr) return;
        EXPECT_EQ(baseAdd->Opcode() == IrOpcode::IAddCarry32, true);
        if (baseAdd->Opcode() != IrOpcode::IAddCarry32) return;
        EXPECT_EQ(scalarIndex(baseAdd->Argument(0), 8u), true);
        EXPECT_EQ(scalarIndex(baseAdd->Argument(1), 0u), true);
        EXPECT_EQ(immediate(low->Argument(1), 0u), true);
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
        EXPECT_EQ(scalarIndex(carried->Argument(0), 9u), true);
        const IrValue* carry = carried->Argument(1);
        EXPECT_EQ(carry != nullptr, true);
        if (carry == nullptr) return;
        EXPECT_EQ(carry->Opcode() == IrOpcode::CompositeExtractU32x2, true);
        if (carry->Opcode() != IrOpcode::CompositeExtractU32x2) return;
        EXPECT_EQ(carry->Argument(0) == baseAdd, true);
        EXPECT_EQ(immediate(carry->Argument(1), 1u), true);
        const IrValue* sign = high->Argument(1);
        EXPECT_EQ(sign != nullptr, true);
        if (sign == nullptr) return;
        EXPECT_EQ(sign->Opcode() == IrOpcode::ShiftRightArithmetic32, true);
        if (sign->Opcode() != IrOpcode::ShiftRightArithmetic32) return;
        EXPECT_EQ(scalarIndex(sign->Argument(0), 0u), true);
        EXPECT_EQ(immediate(sign->Argument(1), 31u), true);
        std::uint32_t carryAdds = 0u;
        for (const auto* val : block.Instructions()) {
            if (val->Opcode() == IrOpcode::IAddCarry32) ++carryAdds;
        }
        EXPECT_EQ(carryAdds, 1u);
    }

    {
        const std::array<std::uint32_t, 2> words = {0xF4140075u, 0x00000000u};
        const RdnaInstruction inst = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
        EXPECT_EQ(inst.family, RdnaInstructionFamily::SMEM);
        EXPECT_EQ(inst.source0.kind, RdnaOperandKind::VccLo);
        EXPECT_EQ(inst.dataDwordCount, 1u);

        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(inst);

        const IrValue* load = nullptr;
        const IrValue* baseAdd = nullptr;
        std::uint32_t baseAdds = 0u;
        for (const auto* val : block.Instructions()) {
            if (val->Opcode() == IrOpcode::LoadAddressU32) load = val;
            if (val->Opcode() == IrOpcode::IAddCarry32) {
                baseAdd = val;
                ++baseAdds;
            }
        }
        EXPECT_EQ(load != nullptr, true);
        EXPECT_EQ(baseAdds, 1u);
        if (load == nullptr || baseAdd == nullptr) return;
        EXPECT_EQ(baseAdd->Argument(0)->Opcode() == IrOpcode::GetVccLo, true);
        const IrValue* low = load->Argument(1);
        EXPECT_EQ(low != nullptr, true);
        if (low == nullptr) return;
        EXPECT_EQ(low->Opcode() == IrOpcode::CompositeExtractU32x2, true);
        if (low->Opcode() != IrOpcode::CompositeExtractU32x2) return;
        EXPECT_EQ(low->Argument(0) == baseAdd, true);
        EXPECT_EQ(low->Argument(1)->HasImmediate(), true);
        if (low->Argument(1)->HasImmediate()) EXPECT_EQ(low->Argument(1)->ImmediateU32(), 0u);
        const IrValue* high = load->Argument(2);
        EXPECT_EQ(high != nullptr, true);
        if (high == nullptr) return;
        EXPECT_EQ(high->Opcode() == IrOpcode::IAdd32, true);
        if (high->Opcode() != IrOpcode::IAdd32) return;
        const IrValue* carried = high->Argument(0);
        EXPECT_EQ(carried != nullptr, true);
        if (carried == nullptr) return;
        EXPECT_EQ(carried->Opcode() == IrOpcode::IAdd32, true);
        if (carried->Opcode() != IrOpcode::IAdd32) return;
        EXPECT_EQ(carried->Argument(0)->Opcode() == IrOpcode::GetVccHi, true);
        const IrValue* carry = carried->Argument(1);
        EXPECT_EQ(carry != nullptr, true);
        if (carry == nullptr) return;
        EXPECT_EQ(carry->Opcode() == IrOpcode::CompositeExtractU32x2, true);
        if (carry->Opcode() != IrOpcode::CompositeExtractU32x2) return;
        EXPECT_EQ(carry->Argument(0) == baseAdd, true);
        EXPECT_EQ(carry->Argument(1)->HasImmediate(), true);
        if (carry->Argument(1)->HasImmediate()) EXPECT_EQ(carry->Argument(1)->ImmediateU32(), 1u);
        const MemoryInfo& memory = program.Resources().memoryInfo.at(load->Flags<MemoryFlags>().index);
        EXPECT_EQ(memory.kind == ResourceKind::Scratch, true);
    }
}

void TestScratchLoadAddressValues() {
    const std::array<std::array<std::uint32_t, 4>, 4> cases{{
        {0xfffffff0u, 0x00000007u, 0x00000020u, 0x00000010u},
        {0x00001000u, 0x00000002u, 0xfffffff0u, 0x00000000u},
        {0x00000008u, 0x00000000u, 0xfffffff0u, 0x00000000u},
        {0x7fffffffu, 0x00000001u, 0x00000001u, 0x000fffffu},
    }};
    for (const auto& values : cases) {
        const std::array<std::uint32_t, 2> words = {0xF4140044u, values[3] & 0x1FFFFFu};
        const RdnaInstruction inst = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
        EXPECT_EQ(inst.source1.kind, RdnaOperandKind::ScalarRegister);
        EXPECT_EQ(inst.source1.reg, 0u);
        EXPECT_EQ(inst.memoryOffset, values[3] & 0x1FFFFFu);

        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(inst);

        std::array<std::uint32_t, 106> scalars{};
        scalars[0] = values[2];
        scalars[8] = values[0];
        scalars[9] = values[1];
        const IrValue* load = nullptr;
        for (const auto* val : block.Instructions()) {
            if (val->Opcode() == IrOpcode::LoadAddressU32) load = val;
        }
        EXPECT_EQ(load != nullptr, true);
        if (load == nullptr) return;
        const std::uint64_t base = (static_cast<std::uint64_t>(values[1]) << 32u) | values[0];
        const std::uint64_t expected = base + static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int32_t>(values[2])));
        const std::uint64_t actual = (static_cast<std::uint64_t>(EvaluateScratchWord(load->Argument(2), scalars)) << 32u) | EvaluateScratchWord(load->Argument(1), scalars);
        EXPECT_EQ(actual, expected);
        const MemoryInfo& info = program.Resources().memoryInfo.back();
        EXPECT_EQ(info.kind == ResourceKind::Scratch, true);
        EXPECT_EQ(info.offset, static_cast<std::uint32_t>(inst.memoryOffset));
    }
}

void TestScratchLoadComponentOffsets() {
    const std::array<std::uint32_t, 2> words = {0xF41C0044u, 0x1FFFF0u};
    const RdnaInstruction inst = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
    EXPECT_EQ(inst.dataDwordCount, 4u);
    IrProgram program;
    auto& block = program.CreateBlock();
    program.SetEntryBlock(block);
    TranslationContext context(program, block, 256);
    context.TranslateInstruction(inst);
    const auto& infos = program.Resources().memoryInfo;
    EXPECT_EQ(infos.size(), 4u);
    for (std::uint32_t component = 0u; component < 4u; ++component) {
        const MemoryInfo& info = infos[component];
        EXPECT_EQ(info.kind == ResourceKind::Scratch, true);
        EXPECT_EQ(info.offset, static_cast<std::uint32_t>(inst.memoryOffset) + component * 4u);
        EXPECT_EQ(info.componentIndex, component);
        EXPECT_EQ(info.dataDwords, 1u);
    }
    std::uint32_t loads = 0u;
    for (const auto* val : block.Instructions()) {
        if (val->Opcode() == IrOpcode::LoadAddressU32) ++loads;
    }
    EXPECT_EQ(loads, 4u);
}

void TestDsSrc2AddressOffsetDecodeAndTranslate() {
    struct Src2Case {
        std::uint32_t encoding;
        RdnaOpcode rdnaOpcode;
        IrOpcode irOpcode;
    };
    constexpr std::array<Src2Case, 16> cases{{
        {0x80u, RdnaOpcode::DsAddSrc2U32, IrOpcode::SharedAtomicIAdd32},
        {0x81u, RdnaOpcode::DsSubSrc2U32, IrOpcode::SharedAtomicISub32},
        {0x82u, RdnaOpcode::DsRsubSrc2U32, IrOpcode::SharedAtomicRsub32},
        {0x83u, RdnaOpcode::DsIncSrc2U32, IrOpcode::SharedAtomicInc32},
        {0x84u, RdnaOpcode::DsDecSrc2U32, IrOpcode::SharedAtomicDec32},
        {0x85u, RdnaOpcode::DsMinSrc2I32, IrOpcode::SharedAtomicSMin32},
        {0x86u, RdnaOpcode::DsMaxSrc2I32, IrOpcode::SharedAtomicSMax32},
        {0x87u, RdnaOpcode::DsMinSrc2U32, IrOpcode::SharedAtomicUMin32},
        {0x88u, RdnaOpcode::DsMaxSrc2U32, IrOpcode::SharedAtomicUMax32},
        {0x89u, RdnaOpcode::DsAndSrc2B32, IrOpcode::SharedAtomicAnd32},
        {0x8au, RdnaOpcode::DsOrSrc2B32, IrOpcode::SharedAtomicOr32},
        {0x8bu, RdnaOpcode::DsXorSrc2B32, IrOpcode::SharedAtomicXor32},
        {0x8du, RdnaOpcode::DsWriteSrc2B32, IrOpcode::WriteSharedU32},
        {0x92u, RdnaOpcode::DsMinSrc2F32, IrOpcode::SharedAtomicFMin32},
        {0x93u, RdnaOpcode::DsMaxSrc2F32, IrOpcode::SharedAtomicFMax32},
        {0x95u, RdnaOpcode::DsAddSrc2F32, IrOpcode::SharedAtomicFAdd32},
    }};
    for (const auto& entry : cases) {
        for (const std::uint32_t offset : {0x8000u, 0x8001u, 0x80ffu, 0x8100u, 0xff00u, 0xffffu}) {
            const std::array<std::uint32_t, 2> words = {0xd8000000u | (entry.encoding << 18u) | offset, 7u};
            const RdnaInstruction inst = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
            EXPECT_EQ(inst.family, RdnaInstructionFamily::DS);
            EXPECT_EQ(inst.op, entry.rdnaOpcode);
            EXPECT_EQ(inst.offsetFromAddress, true);
            EXPECT_EQ(inst.memoryOffset, 0u);
            EXPECT_EQ(inst.secondaryOffset, 0u);
            EXPECT_EQ(inst.sourceCount, 1u);
            EXPECT_EQ(inst.dataDwordCount, 1u);
            EXPECT_EQ(inst.gds, false);
            EXPECT_EQ(inst.source0.kind, RdnaOperandKind::VectorRegister);
            EXPECT_EQ(inst.source0.reg, 7u);
        }
        for (const auto& plain : std::array<std::pair<std::uint32_t, std::uint32_t>, 4>{
                 {{0x0000u, 0u}, {0x0001u, 4u}, {0x3fffu, 0xfffcu}, {0x7fffu, 0xfffffffcu}}}) {
            const std::array<std::uint32_t, 2> words = {0xd8000000u | (entry.encoding << 18u) | plain.first, 7u};
            const RdnaInstruction inst = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
            EXPECT_EQ(inst.offsetFromAddress, false);
            EXPECT_EQ(inst.memoryOffset, 0u);
            EXPECT_EQ(inst.secondaryOffset, plain.second);
        }
    }
    const auto checkTranslate = [](std::uint32_t encoding, std::uint32_t offset, IrOpcode expectedOp, bool addressMode) {
        const std::array<std::uint32_t, 2> words = {0xd8000000u | (encoding << 18u) | offset, 7u};
        const RdnaInstruction inst = DecodeRdnaMemoryOp(std::span<const std::uint32_t>(words), 0u);
        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.TranslateInstruction(inst);
        bool foundMaskLow = false;
        bool foundValidMask = false;
        bool foundHighMask = false;
        bool foundCmp = false;
        bool foundSelect = false;
        bool foundLoad = false;
        bool foundTarget = false;
        for (const auto* val : block.Instructions()) {
            if (val->Opcode() == IrOpcode::BitwiseAnd32 && val->Argument(1u)->Resolve()->HasImmediate()) {
                const auto imm = val->Argument(1u)->Resolve()->ImmediateU32();
                if (imm == 0xffffu) foundMaskLow = true;
                if (imm == (addressMode ? 0x30003u : 3u)) foundValidMask = true;
                if (imm == 0xfff00000u) foundHighMask = true;
            }
            if (val->Opcode() == IrOpcode::UGreaterThan32) foundCmp = true;
            if (val->Opcode() == IrOpcode::SelectU32) foundSelect = true;
            if (val->Opcode() == IrOpcode::LoadSharedU32) {
                foundLoad = true;
                const auto& mem = program.Resources().memoryInfo.at(val->Flags<MemoryFlags>().index);
                EXPECT_EQ(mem.offset, addressMode ? 0u : (offset & 0x7fffu) * 4u);
                EXPECT_EQ(mem.secondaryOffset, 0u);
            }
            if (val->Opcode() == expectedOp) {
                foundTarget = true;
                const auto& mem = program.Resources().memoryInfo.at(val->Flags<MemoryFlags>().index);
                EXPECT_EQ(mem.offset, 0u);
                EXPECT_EQ(mem.secondaryOffset, 0u);
            }
        }
        EXPECT_EQ(foundValidMask, true);
        EXPECT_EQ(foundLoad, true);
        EXPECT_EQ(foundTarget, true);
        EXPECT_EQ(foundMaskLow, addressMode);
        EXPECT_EQ(foundHighMask, addressMode);
        EXPECT_EQ(foundCmp, addressMode);
        EXPECT_EQ(foundSelect, addressMode);
    };
    checkTranslate(0x80u, 0x8000u, IrOpcode::SharedAtomicIAdd32, true);
    checkTranslate(0x8du, 0xffffu, IrOpcode::WriteSharedU32, true);
    checkTranslate(0x95u, 0x8100u, IrOpcode::SharedAtomicFAdd32, true);
    checkTranslate(0x80u, 0x0001u, IrOpcode::SharedAtomicIAdd32, false);
}

}

int main() {
    TestScalarLoadCacheFlags();
    TestDsWriteAddtidTolerance();
    TestDsReadAddtidTolerance();
    Test64BitScalarDescriptorVccLoAndRefusals();
    TestScratchLoadAddressValues();
    TestScratchLoadComponentOffsets();
    TestScratchLoadTranslation();
    TestDsSrc2AddressOffsetDecodeAndTranslate();
    return 0;
}
